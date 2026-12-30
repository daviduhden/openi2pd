/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: desktop mail worker tests with a synthetic local provider.
 */

#include "mail/OpenPgpWorker.h"
#include "mail/Mime.h"
#include "capability-skip.h"
#include <array>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace
{
using namespace i2p::mail;
using namespace i2p::mail::pgp;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr std::string_view Root = "/synthetic-mail-worker";
constexpr std::string_view Public = "-----BEGIN PGP PUBLIC KEY BLOCK-----\n\nQUJD\n-----END PGP PUBLIC KEY BLOCK-----\n";
constexpr std::string_view DetachedBlock = "-----BEGIN PGP SIGNATURE-----\n\nQUJD\n-----END PGP SIGNATURE-----\n";
constexpr std::string_view Cipher = "-----BEGIN PGP MESSAGE-----\n\nQUJD\n-----END PGP MESSAGE-----\n";
const Binding Author { "Writer", std::string (40, 'A') }, Reader { "Reader", std::string (64, 'B') };

// Only counters and synchronization flags are shared. They let a
// cancellation wait for actual provider entry without a timing guess.
struct Counters
{
	std::atomic_int child { 0 }, calls { 0 }, imports { 0 }, packet { 0 }, busy { 0 }, cancelled { 0 };
};
static_assert (std::atomic_int::is_always_lock_free);
Counters * seen;
pid_t parent;
int inherited;

bool Refused (auto operation)
{
	try { operation (); }
	catch (const Failure & failure) { return failure.reason == Reason::Protection && !failure.smtpCode; }
	return false;
}

void Reaped ()
{
	int status = 0;
	const auto child = seen->child.load ();
	assert (child > 0 && child != parent);
	assert (::waitpid (child, &status, WNOHANG) == -1 && errno == ECHILD);
}

std::string Entity ()
{
	std::string entity = "Content-Type: text/plain\r\n\r\n";
	const auto line = std::string (64, 'a') + "\r\n";
	while (line.size () <= MaxMessage - entity.size ()) entity += line;
	entity.append (MaxMessage - entity.size (), 'z');
	return entity;
}

void Identity ()
{
	Require (::getpid () != parent && ::getppid () == parent && ::getsid (0) == ::getpid ());
	Require (!std::getenv ("GPGME_DEBUG") && !std::getenv ("GNUPGHOME") && !std::getenv ("GPG_TTY"));
	Require (::fcntl (inherited, F_GETFD) < 0 && errno == EBADF);
	Require (::fcntl (3, F_GETFD) == FD_CLOEXEC);
	struct stat expected { };
	Require (::stat ("/dev/null", &expected) == 0);
	for (int stream = 0; stream < 3; ++stream)
	{
		struct stat actual { };
		Require (::fstat (stream, &actual) == 0 && S_ISCHR (actual.st_mode) && actual.st_rdev == expected.st_rdev);
	}
	rlimit limit { };
	Require (::getrlimit (RLIMIT_CORE, &limit) == 0 && !limit.rlim_cur && !limit.rlim_max);
#ifdef __linux__
	Require (::prctl (PR_GET_DUMPABLE, 0L, 0L, 0L, 0L) == 0);
	Require (::prctl (PR_GET_NO_NEW_PRIVS, 0L, 0L, 0L, 0L) == 1);
	// Socket creation only. Never bind, connect or send any traffic.
	for (const int family : { AF_INET, AF_INET6 })
	{
		const int blocked = ::socket (family, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (blocked >= 0) ::close (blocked);
		Require (blocked == -1 && errno == EACCES);
	}
	const int local = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	Require (local >= 0);
	::close (local);
#endif
}

// Start with an otherwise valid zero-key reply for the first Keys
// request. Change one contract field, or attach a forbidden descriptor.
void WrongPacket (std::string_view fault)
{
	std::array<uint32_t, 8> frame { 0x50475001, 2, 1, 1, 4, 0, 0, 0 };
	if (fault == "version") frame[0] = 0x50475000;
	if (fault == "direction") frame[1] = 1;
	if (fault == "refusal") frame[1] = 3;
	if (fault == "action") frame[2] = 4;
	if (fault == "replay") frame[3] = 0;
	if (fault == "future") frame[3] = 2;
	if (fault == "length") frame[4] = 0xffffffff;
	if (fault == "trailing") frame[4] = 8;
	if (fault == "offset") frame[5] = 1;
	if (fault == "keys") frame[6] = MaxKeys + 1;
	for (auto & word : frame) word = htonl (word);
	iovec bytes { frame.data (), sizeof (frame) };
	if (fault != "trailing") bytes.iov_len -= sizeof (uint32_t);
	if (fault == "truncated") --bytes.iov_len;
	msghdr message { };
	message.msg_iov = &bytes;
	message.msg_iovlen = 1;
	alignas (cmsghdr) unsigned char control[CMSG_SPACE (sizeof (int))] { };
	if (fault == "descriptor")
	{
		message.msg_control = control;
		message.msg_controllen = sizeof (control);
		auto * header = CMSG_FIRSTHDR (&message);
		header->cmsg_level = SOL_SOCKET;
		header->cmsg_type = SCM_RIGHTS;
		header->cmsg_len = CMSG_LEN (sizeof (int));
		const int fd = STDIN_FILENO;
		std::memcpy (CMSG_DATA (header), &fd, sizeof (fd));
	}
	Require (::sendmsg (3, &message, MSG_NOSIGNAL) == static_cast<ssize_t> (bytes.iov_len));
	++seen->packet;
}

struct Fake final : Provider
{
	std::string account;
	std::stop_token stop;

	Fake (std::string_view owner, std::stop_token token) : account (owner), stop (std::move (token)) { }

	std::vector<Key> Keys (std::string_view filter) override
	{
		if (account == "Wire")
		{
			WrongPacket (filter);
			return { };
		}
		if (filter == "crash") ::_exit (1);
		if (filter == "provider") throw Failure { Reason::Rejected, 451 };
		if (filter == "unexpected") throw 1;
		if (filter == "overflow") return std::vector<Key> (MaxKeys + 1);
		if (filter == "malformed") return { Key { "short" } };
		if (filter == "excess") return { Key { Author.fingerprint, true, true, true } };
		if (filter == "cancel" || filter == "hang" || filter == "deadline")
		{
			// Delay the child's fallback so the deadline case can
			// only pass when the parent enforces its own budget.
			if (filter == "deadline") Require (::alarm (60) > 0);
			seen->busy = 1;
			while (filter != "cancel" || !stop.stop_requested ()) (void)::poll (nullptr, 0, 1);
			seen->cancelled = 1;
			throw Failure { };
		}
		if (filter.empty ())
			return { Key { Author.fingerprint, false, false, false, true, true, true, true } };
		const auto & identity = account == Author.account ? Author : Reader;
		return { Key { identity.fingerprint, filter == account, true, true } };
	}

	Key Inspect (std::string_view armor) override
	{
		Require (armor == Public);
		return { Reader.fingerprint };
	}

	void Import (std::string_view armor, std::string_view fingerprint) override
	{
		Require (armor == Public && fingerprint == Reader.fingerprint);
		++seen->imports;
		if (account == "Ambiguous") ::_exit (1);
	}

	std::string Export (std::string_view fingerprint) override
	{
		Require (fingerprint == Reader.fingerprint);
		return std::string (Public);
	}

	Detached Sign (std::string_view entity, const Binding & signer) override
	{
		Require (entity == Entity () && signer.account == account && signer.fingerprint == Author.fingerprint);
		return { std::string (DetachedBlock), "pgp-sha256" };
	}

	std::string Encrypt (std::string_view entity, std::span<const Binding> recipients,
		const Binding * signer) override
	{
		Require (entity == Entity () && recipients.size () == 1 && recipients.front ().account == Reader.account
			&& recipients.front ().fingerprint == Reader.fingerprint);
		if (signer) Require (signer->account == account && signer->fingerprint == Author.fingerprint);
		return std::string (Cipher);
	}

	Signature Verify (std::string_view entity, std::string_view signature) override
	{
		Require (entity == Entity () && signature == DetachedBlock);
		return { Author.fingerprint, "pgp-sha256", true };
	}

	Opened Decrypt (std::string_view ciphertext) override
	{
		Require (ciphertext == Cipher);
		if (account == Reader.account) return { Entity (), { } };
		return { Entity (), { Author.fingerprint, "pgp-sha512", false } };
	}
};
}

namespace i2p::mail::pgp
{
// The worker test links this implementation instead of GPGME.
std::unique_ptr<Provider> LocalProvider (std::string_view root, std::string_view account, std::stop_token stop)
{
	Require (root == Root && Account (account) && stop.stop_possible ());
	Identity ();
	seen->child = ::getpid ();
	++seen->calls;
	if (account == "Disconnect") Require (::shutdown (3, SHUT_RDWR) == 0);
	return std::make_unique<Fake> (account, std::move (stop));
}
}

namespace
{
void Transactions ()
{
	std::unique_ptr<Provider> late;
	{
		ProviderWorker worker (Root);
		std::stop_source cancelled;
		cancelled.request_stop ();
		assert (Refused ([&] { (void)worker.For (Author.account, cancelled.get_token ()); }));
		assert (Refused ([&] { (void)worker.For ("../other", { }); }));
		// Revocation before the first send leaves the channel usable.
		{
			std::stop_source stop;
			auto unused = worker.For (Author.account, stop.get_token ());
			stop.request_stop ();
			assert (Refused ([&] { (void)unused->Keys (Author.account); }));
			assert (!seen->calls);
		}
		auto provider = worker.For (Author.account, { });
		assert (Refused ([&] { (void)worker.For (Reader.account, { }); }));
		const auto own = provider->Keys (Author.account);
		assert (own.size () == 1 && own[0].fingerprint == Author.fingerprint && own[0].sign
			&& own[0].encrypt && own[0].trusted && !own[0].invalid);
		assert (!provider->Keys ("writer").at (0).sign);
		const auto summary = provider->Keys ({ }).at (0);
		assert (summary.revoked && summary.expired && summary.disabled && summary.invalid && !summary.sign
			&& !summary.encrypt && !summary.trusted);
		assert (provider->Inspect (Public).fingerprint == Reader.fingerprint);
		provider->Import (Public, Reader.fingerprint);
		assert (seen->imports == 1 && provider->Export (Reader.fingerprint) == Public);
		const auto entity = Entity ();
		const auto detached = provider->Sign (entity, Author);
		assert (detached.armor == DetachedBlock && detached.micalg == "pgp-sha256");
		const auto verified = provider->Verify (entity, detached.armor);
		assert (verified.trusted && verified.fingerprint == Author.fingerprint && verified.micalg == detached.micalg);
		const std::array recipients { Reader };
		assert (provider->Encrypt (entity, recipients, nullptr) == Cipher);
		assert (provider->Encrypt (entity, recipients, &Author) == Cipher);
		const auto opened = provider->Decrypt (Cipher);
		assert (opened.entity == entity && opened.signature.fingerprint == Author.fingerprint
			&& !opened.signature.trusted && opened.signature.micalg == "pgp-sha512");

		// Reject bad operands before entering the provider. The
		// request sequence must remain usable after each local refusal.
		const auto entries = seen->calls.load ();
		assert (Refused ([&] { (void)provider->Keys ("foreign@invalid"); }));
		assert (Refused ([&] { provider->Import (Public, "1234"); }));
		assert (Refused ([&] { (void)provider->Inspect ("-----BEGIN PGP PRIVATE KEY BLOCK-----"); }));
		assert (Refused ([&] { (void)provider->Inspect (std::string (MaxKeyBytes + 1, 'X')); }));
		assert (Refused ([&] { (void)provider->Export (std::string (40, 'a')); }));
		assert (Refused ([&] { (void)provider->Sign (entity, Reader); }));
		assert (Refused ([&] { (void)provider->Sign (entity + "x", Author); }));
		assert (Refused ([&] { (void)provider->Sign ("arbitrary", Author); }));
		assert (Refused ([&] { (void)provider->Encrypt (entity, recipients, &Reader); }));
		assert (Refused ([&] { (void)provider->Encrypt (entity, { }, nullptr); }));
		const std::array repeated { Reader, Binding { "reader", Author.fingerprint } };
		assert (Refused ([&] { (void)provider->Encrypt (entity, repeated, nullptr); }));
		const std::vector<Binding> excess (MaxRecipients + 1, Reader);
		assert (Refused ([&] { (void)provider->Encrypt (entity, excess, nullptr); }));
		assert (Refused ([&] { (void)provider->Verify (entity, Cipher); }));
		assert (Refused ([&] { (void)provider->Decrypt (DetachedBlock); }));
		assert (seen->calls == entries);
		for (const auto * error : { "provider", "unexpected", "overflow", "malformed", "excess" })
			assert (Refused ([&] { (void)provider->Keys (error); }));
		assert (provider->Keys (Author.account).at (0).sign);
		provider.reset ();
		late = worker.For (Reader.account, { });
		const auto changed = late->Keys (Reader.account).at (0);
		assert (changed.fingerprint == Reader.fingerprint && changed.sign);
		const auto unsignedMessage = late->Decrypt (Cipher);
		assert (unsignedMessage.entity == entity && unsignedMessage.signature.fingerprint.empty ()
			&& unsignedMessage.signature.micalg.empty () && !unsignedMessage.signature.trusted);
	}
	Reaped ();
	// A stale proxy cannot block a fresh owner after a confirmed
	// reap. Releasing it must leave the new reservation intact.
	{
		ProviderWorker next (Root);
		auto live = next.For (Author.account, { });
		assert (Refused ([&] { (void)late->Keys ({ }); }));
		late.reset ();
		assert (Refused ([] { ProviderWorker duplicate (Root); }));
		assert (live->Keys (Author.account).at (0).sign);
	}
	Reaped ();
}

void BadResponses ()
{
	for (const auto * error : { "version", "direction", "refusal", "action", "replay", "future", "length",
			"offset", "keys", "truncated", "trailing", "descriptor" })
	{
		ProviderWorker worker (Root);
		auto provider = worker.For ("Wire", { });
		const auto packet = seen->packet.load ();
		// recvmsg assigns the first available descriptor. A rejected
		// SCM_RIGHTS record must leave that slot closed.
		const int unused = ::open ("/dev/null", O_RDONLY | O_CLOEXEC);
		assert (unused >= 0);
		::close (unused);
		assert (Refused ([&] { (void)provider->Keys (error); }));
		assert (::fcntl (unused, F_GETFD) == -1 && errno == EBADF);
		assert (seen->packet == packet + 1);
		assert (Refused ([&] { (void)provider->Keys (Author.account); }));
		provider.reset ();
		assert (Refused ([&] { (void)worker.For (Author.account, { }); }));
		Reaped ();
	}
}

void InterruptedImport (std::string_view account, int applied)
{
	ProviderWorker worker (Root);
	auto provider = worker.For (account, { });
	const auto imports = seen->imports.load ();
	assert (Refused ([&] { provider->Import (Public, Reader.fingerprint); }));
	assert (Refused ([&] { provider->Import (Public, Reader.fingerprint); }));
	assert (seen->imports == imports + applied);
	Reaped ();
}

void Cancel (std::string_view operation, bool destroyOwner = false)
{
	seen->busy = 0;
	seen->cancelled = 0;
	auto worker = std::make_unique<ProviderWorker> (Root);
	std::stop_source stop;
	auto provider = worker->For (Author.account, stop.get_token ());
	bool failed = false;
	std::jthread pending ([&] { failed = Refused ([&] { (void)provider->Keys (operation); }); });
	const auto deadline = Clock::now () + 5s;
	while (!seen->busy && Clock::now () < deadline) (void)::poll (nullptr, 0, 1);
	assert (seen->busy);
	assert (Refused ([&] { (void)provider->Keys (Author.account); }));
	const auto start = Clock::now ();
	if (destroyOwner) worker.reset ();
	else stop.request_stop ();
	pending.join ();
	assert (failed && Clock::now () - start < 5s);
	assert (seen->cancelled == (operation == "cancel" ? 1 : 0));
	assert (Refused ([&] { (void)provider->Keys (Author.account); }));
	provider.reset ();
	if (worker) assert (Refused ([&] { (void)worker->For (Reader.account, { }); }));
	Reaped ();
}

void Deadline ()
{
	seen->busy = 0;
	ProviderWorker worker (Root);
	auto provider = worker.For (Author.account, { });
	const auto calls = seen->calls.load ();
	const auto start = Clock::now ();
	const bool failed = Refused ([&] { (void)provider->Keys ("deadline"); });
	const auto elapsed = Clock::now () - start;
	Reaped ();
	assert (failed && seen->busy && elapsed >= 30s && elapsed < 45s);
	assert (Refused ([&] { (void)provider->Keys (Author.account); }));
	assert (seen->calls == calls + 1);
}
}

int main ()
{
	if (!::getuid () || !::getgid ())
	{
		assert (Refused ([] { ProviderWorker worker (Root); }));
		return i2p::test::SkipCapability ("Mail worker requires a non-root user and group");
	}
	for (const auto * path : { "", "/", "relative", "/unsafe//path", "/a/..", "/a/./b" })
		assert (Refused ([&] { ProviderWorker worker (path); }));
	const auto saved = std::signal (SIGCHLD, SIG_IGN);
	assert (saved != SIG_ERR);
	assert (Refused ([] { ProviderWorker worker (Root); }));
	assert (std::signal (SIGCHLD, saved) != SIG_ERR);

	parent = ::getpid ();
	const int local = ::open ("/dev/null", O_RDONLY | O_CLOEXEC);
	assert (local >= 0);
	inherited = ::fcntl (local, F_DUPFD, 32);
	::close (local);
	assert (inherited >= 32);
	for (const auto * name : { "GPGME_DEBUG", "GNUPGHOME", "GPG_TTY" })
		assert (::setenv (name, "synthetic", 1) == 0);
	auto * storage = ::mmap (nullptr, sizeof (Counters), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
	assert (storage != MAP_FAILED);
	seen = std::construct_at (static_cast<Counters *> (storage));
	Transactions ();
	BadResponses ();
	InterruptedImport ("Disconnect", 0);
	InterruptedImport ("Ambiguous", 1);
	Cancel ("cancel");
	Cancel ("hang");
	Cancel ("cancel", true);
	Deadline ();
	assert (::fcntl (inherited, F_GETFD) != -1);
	::close (inherited);
	std::destroy_at (seen);
	assert (::munmap (storage, sizeof (Counters)) == 0);
}

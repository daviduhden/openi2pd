/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: optional desktop mail OpenPGP worker and private channel.
 */

#include "OpenPgpWorker.h"
#include "PgpMime.h"
#include "../libi2pd/Modern.h"
#include "../libi2pd/UnixPeer.h"
#include "../privsep/Worker.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include "../privsep/LinuxSandbox.h"
#include <sys/auxv.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

extern char ** environ;

namespace i2p::mail::pgp
{
namespace
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	constexpr auto Timeout = 30s;
	constexpr int ChildSocket = 3;
	constexpr size_t Chunk = 4096;
	// Verify can carry both an entity and a detached signature. All
	// other fields, including 32 bindings or 64 key summaries, fit in
	// the remaining space. Each socket record carries at most one chunk.
	constexpr size_t Limit = 2 * MaxMessage + 8192;
	constexpr uint32_t Magic = 0x50475001; // PGP, version 1
	enum class Action : uint32_t { Ready, Keys, Inspect, Import, Export, Sign, Encrypt, Verify, Decrypt };
	enum class Kind : uint32_t { Request = 1, Success, Refused };

	void Check (bool allowed) { Require (allowed, Reason::Protection); }

	// Reserve before appending any message bytes. No reallocations,
	// moved-from plaintext or partially decoded responses survive a call.
	struct Buffer final
	{
		std::string bytes;
		size_t position = 0;

		Buffer () { bytes.reserve (Limit); }
		Buffer (const Buffer &) = delete;
		Buffer & operator= (const Buffer &) = delete;
		~Buffer () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }

		void Put (size_t value)
		{
			Check (value <= std::numeric_limits<uint32_t>::max () && bytes.size () <= Limit - 4);
			const uint32_t encoded = htonl (static_cast<uint32_t> (value));
			bytes.append (reinterpret_cast<const char *> (&encoded), sizeof (encoded));
		}

		void Put (std::string_view field)
		{
			Check (field.size () <= MaxMessage && field.find ('\0') == field.npos);
			Put (field.size ());
			Check (field.size () <= Limit - bytes.size ());
			bytes.append (field);
		}

		uint32_t Number (size_t maximum)
		{
			uint32_t value;
			Check (sizeof (value) <= bytes.size () - position);
			std::memcpy (&value, bytes.data () + position, sizeof (value));
			position += sizeof (value);
			value = ntohl (value);
			Check (value <= maximum);
			return value;
		}

		std::string_view Field (size_t maximum = MaxMessage)
		{
			const auto length = Number (maximum);
			Check (length <= bytes.size () - position);
			const auto field = std::string_view (bytes).substr (position, length);
			Check (field.find ('\0') == field.npos);
			position += length;
			return field;
		}

		void Finish () const { Check (position == bytes.size ()); }
	};

	struct Budget
	{
		Clock::time_point deadline;
		std::stop_token stop { };
		const std::atomic_bool * closing = nullptr;

		void CheckTime () const
		{
			Check (!stop.stop_requested () && (!closing || !closing->load ()) && Clock::now () < deadline);
		}

		// During a send or provider call the peer may only wait.
		// Check for a queued record or closure without consuming it.
		void CheckIdle (int fd) const
		{
			pollfd socket { fd, POLLIN, 0 };
			for (;;)
			{
				CheckTime ();
				const auto result = ::poll (&socket, 1, 0);
				if (result < 0 && errno == EINTR) continue;
				Check (result == 0);
				CheckTime ();
				return;
			}
		}

		void Wait (int fd, short events) const
		{
			for (;;)
			{
				CheckTime ();
				pollfd socket { fd, static_cast<short> (events | POLLIN), 0 };
				int delay = -1;
				if (deadline != Clock::time_point::max ())
				{
					const auto left = std::chrono::ceil<std::chrono::milliseconds> (deadline - Clock::now ());
					delay = static_cast<int> (std::clamp (left, 1ms, 20ms).count ());
				}
				const auto result = ::poll (&socket, 1, delay);
				if (result == 0 || (result < 0 && errno == EINTR)) continue;
				Check (result == 1 && (socket.revents & events) && (events == POLLIN || !(socket.revents & POLLIN))
					&& !(socket.revents & (POLLERR | POLLHUP | POLLNVAL)));
				CheckTime ();
				return;
			}
		}
	};

	// The socketpair never has a pathname, an adoption path or a
	// descriptor operation. Linux additionally authenticates each
	// sending PID, since SO_PEERCRED on a socketpair names the creator.
	struct Channel
	{
		int fd;
		pid_t peer;

		void Authenticate (msghdr & message) const
		{
#ifdef __linux__
			bool matched = false;
#else
			const auto identity = i2p::ipc::UnixPeerCredentials (fd);
			const bool matched = identity && identity->uid == ::geteuid () && identity->gid == ::getegid ();
#endif
			bool unexpected = false;
			for (auto * item = CMSG_FIRSTHDR (&message); item; item = CMSG_NXTHDR (&message, item))
			{
#ifdef __linux__
				if (!matched && item->cmsg_level == SOL_SOCKET && item->cmsg_type == SCM_CREDENTIALS
					&& item->cmsg_len == CMSG_LEN (sizeof (ucred)))
				{
					ucred credentials { };
					std::memcpy (&credentials, CMSG_DATA (item), sizeof (credentials));
					matched = credentials.pid == peer && credentials.uid == ::geteuid ()
						&& credentials.gid == ::getegid ();
					if (matched) continue;
				}
#endif
				unexpected = true;
				if (item->cmsg_level == SOL_SOCKET && item->cmsg_type == SCM_RIGHTS)
				{
					for (size_t i = 0; CMSG_LEN (i + sizeof (int)) <= item->cmsg_len; i += sizeof (int))
					{
						int received;
						std::memcpy (&received, CMSG_DATA (item) + i, sizeof (received));
						::close (received);
					}
				}
			}
			Check (matched && !unexpected);
			Check (!(message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)));
		}

		// Network-order words: versioned magic, direction/status,
		// operation, sequence, total body bytes and exact chunk offset.
		using Header = std::array<uint32_t, 6>;

		void Send (const Budget & budget, uint32_t sequence, Action action, Kind kind, Buffer & body) const
		{
			size_t offset = 0;
			for (;;)
			{
				const auto count = std::min (Chunk, body.bytes.size () - offset);
				Header header { htonl (Magic), htonl (static_cast<uint32_t> (kind)),
					htonl (static_cast<uint32_t> (action)), htonl (sequence),
					htonl (static_cast<uint32_t> (body.bytes.size ())), htonl (static_cast<uint32_t> (offset)) };
				iovec parts[] { { header.data (), sizeof (header) }, { body.bytes.data () + offset, count } };
				msghdr message { };
				message.msg_iov = parts;
				message.msg_iovlen = count ? 2 : 1;
				// A small record can fit below the POLLOUT threshold.
				budget.CheckIdle (fd);
				const auto sent = ::sendmsg (fd, &message, MSG_NOSIGNAL | MSG_DONTWAIT);
				if (sent < 0 && errno == EINTR) continue;
				if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
				{
					budget.Wait (fd, POLLOUT);
					continue;
				}
				Check (sent == static_cast<ssize_t> (sizeof (header) + count));
				offset += count;
				if (offset == body.bytes.size ()) return;
			}
		}

		std::pair<Action, Kind> Receive (const Budget & budget, uint32_t sequence, Buffer & body) const
		{
			Header header { }, first { };
			std::array<char, Chunk> data;
			const auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (data.data (), data.size ()); });
			for (;;)
			{
				iovec parts[] { { header.data (), sizeof (header) }, { data.data (), data.size () } };
				msghdr message { };
				message.msg_iov = parts;
				message.msg_iovlen = 2;
				alignas (cmsghdr) unsigned char control[128] { };
				message.msg_control = control;
				message.msg_controllen = sizeof (control);
				constexpr int flags = MSG_DONTWAIT | MSG_CMSG_CLOEXEC;
				budget.Wait (fd, POLLIN);
				const auto received = ::recvmsg (fd, &message, flags);
				if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) continue;
				Check (received >= 0);
				Authenticate (message);
				Check (received >= static_cast<ssize_t> (sizeof (header)));
				for (auto & word : header) word = ntohl (word);
				const auto [magic, kind, action, id, total, offset] = header;
				Check (magic == Magic && id == sequence && total <= Limit && offset == body.bytes.size ()
					&& offset <= total && action <= static_cast<uint32_t> (Action::Decrypt)
					&& kind >= 1 && kind <= static_cast<uint32_t> (Kind::Refused));
				// Refusals carry no diagnostic bytes. Reject them before
				// copying any purported error body into the reply.
				if (kind == static_cast<uint32_t> (Kind::Refused)) Check (!total);
				if (!offset) first = header;
				else Check (kind == first[1] && action == first[2] && total == first[4]);
				const auto count = std::min<size_t> (Chunk, total - offset);
				Check (received == static_cast<ssize_t> (sizeof (header) + count));
				body.bytes.append (data.data (), count);
				if (body.bytes.size () == total)
				{
					budget.CheckTime ();
					return { static_cast<Action> (action), static_cast<Kind> (kind) };
				}
			}
		}
	};

	void CheckEntity (std::string_view entity, bool signedData)
	{
		mime::CheckLines (entity, signedData);
		const auto headers = mime::ReadHeaders (entity);
		Check (!detail::PgpEnvelope (headers));
	}

	// All operands borrow the request or the caller for one synchronous
	// transaction. Validate the same grammar at both ends, including the
	// distinction between the local account and a key lookup filter.
	struct Request
	{
		Action action;
		std::string_view data, extra;
		const Binding * signer = nullptr;
		std::span<const Binding> recipients { };

		Request (Action operation, std::string_view first, std::string_view second = { })
			: action (operation), data (first), extra (second) { }

		void Validate (std::string_view owner) const
		{
			Check (Account (owner) && data.size () <= MaxMessage && extra.size () <= MaxMessage);
			Check (extra.empty () || action == Action::Import || action == Action::Verify);
			if (signer)
				Check ((action == Action::Sign || action == Action::Encrypt)
					&& signer->account == owner && Fingerprint (signer->fingerprint));
			Check (recipients.size () <= MaxRecipients && (recipients.empty () == (action != Action::Encrypt)));
			for (size_t i = 0; i < recipients.size (); ++i)
			{
				const auto & item = recipients[i];
				Check (Account (item.account) && Fingerprint (item.fingerprint));
				for (const auto & earlier : recipients.first (i))
					Check (detail::Lower (earlier.account) != detail::Lower (item.account));
			}
			switch (action)
			{
			case Action::Keys: Check (data.empty () || Account (data)); break;
			case Action::Inspect: Check (PublicArmor (data)); break;
			case Action::Import: Check (PublicArmor (data) && Fingerprint (extra)); break;
			case Action::Export: Check (Fingerprint (data)); break;
			case Action::Sign:
				Check (signer != nullptr);
				[[fallthrough]];
			case Action::Encrypt: CheckEntity (data, true); break;
			case Action::Verify:
				CheckEntity (data, true);
				(void)mime::Armor (extra, true);
				break;
			case Action::Decrypt: (void)mime::Armor (data, false); break;
			case Action::Ready: throw Failure { Reason::Protection };
			}
		}

		void Encode (Buffer & request, std::string_view owner) const
		{
			Validate (owner);
			request.Put (owner);
			request.Put (data);
			request.Put (extra);
			const auto binding = [&] (const Binding & item)
			{
				request.Put (item.account);
				request.Put (item.fingerprint);
			};
			request.Put (signer != nullptr);
			if (signer) binding (*signer);
			request.Put (recipients.size ());
			for (const auto & item : recipients) binding (item);
		}
	};

	void CheckKey (const Key & key, bool signing)
	{
		Check (Fingerprint (key.fingerprint) && (!key.sign || (signing && key.Usable (true)))
			&& (!key.encrypt || key.Usable (false)));
	}

	void PutKey (Buffer & reply, const Key & key, bool signing)
	{
		CheckKey (key, signing);
		reply.Put (key.fingerprint);
		reply.Put ((key.sign ? 1u : 0u) | (key.encrypt ? 2u : 0u) | (key.trusted ? 4u : 0u)
			| (key.revoked ? 8u : 0u) | (key.expired ? 16u : 0u) | (key.disabled ? 32u : 0u)
			| (key.invalid ? 64u : 0u));
	}

	Key ReadKey (Buffer & reply, bool signing)
	{
		const auto fingerprint = reply.Field (64);
		const auto flags = reply.Number (127);
		Key key { std::string (fingerprint), bool (flags & 1), bool (flags & 2), bool (flags & 4),
			bool (flags & 8), bool (flags & 16), bool (flags & 32), bool (flags & 64) };
		CheckKey (key, signing);
		return key;
	}

	void CheckSignature (const Signature & value, bool required)
	{
		if (value.fingerprint.empty ()) Check (!required && value.micalg.empty () && !value.trusted);
		else Check (Fingerprint (value.fingerprint) && mime::Digest (value.micalg));
	}

	void PutSignature (Buffer & reply, const Signature & value, bool required)
	{
		CheckSignature (value, required);
		reply.Put (value.fingerprint);
		reply.Put (value.micalg);
		reply.Put (value.trusted);
	}

	Signature ReadSignature (Buffer & reply, bool required)
	{
		Signature value { std::string (reply.Field (64)), std::string (reply.Field (10)), reply.Number (1) != 0 };
		CheckSignature (value, required);
		return value;
	}

	void Invoke (Provider & provider, std::string_view owner, const Request & call, Buffer & reply)
	{
		switch (call.action)
		{
		case Action::Keys:
		{
			const auto keys = provider.Keys (call.data);
			Check (keys.size () <= MaxKeys);
			reply.Put (keys.size ());
			for (const auto & key : keys) PutKey (reply, key, owner == call.data);
			break;
		}
		case Action::Inspect: PutKey (reply, provider.Inspect (call.data), false); break;
		case Action::Import: provider.Import (call.data, call.extra); break;
		case Action::Export:
		{
			const auto armor = provider.Export (call.data);
			Check (PublicArmor (armor));
			reply.Put (armor);
			break;
		}
		case Action::Sign:
		{
			const auto signature = provider.Sign (call.data, *call.signer);
			Check (mime::Digest (signature.micalg));
			(void)mime::Armor (signature.armor, true);
			reply.Put (signature.armor);
			reply.Put (signature.micalg);
			break;
		}
		case Action::Encrypt:
		{
			const auto armor = provider.Encrypt (call.data, call.recipients, call.signer);
			(void)mime::Armor (armor, false);
			reply.Put (armor);
			break;
		}
		case Action::Verify: PutSignature (reply, provider.Verify (call.data, call.extra), true); break;
		case Action::Decrypt:
		{
			auto opened = provider.Decrypt (call.data);
			const auto wipe = i2p::modern::ScopeExit (
				[&] { OPENSSL_cleanse (opened.entity.data (), opened.entity.size ()); });
			CheckEntity (opened.entity, !opened.signature.fingerprint.empty ());
			PutSignature (reply, opened.signature, false);
			reply.Put (opened.entity);
			break;
		}
		case Action::Ready: throw Failure { Reason::Protection };
		}
	}

	bool Dispatch (const Channel & channel, const Budget & budget, std::string_view root,
		Action action, Buffer & input, Buffer & reply)
	{
		const auto owner = input.Field (64);
		const auto first = input.Field ();
		Request call (action, first, input.Field ());
		const auto binding = [&] { return Binding { std::string (input.Field (64)), std::string (input.Field (64)) }; };
		std::optional<Binding> signer;
		if (input.Number (1)) call.signer = &signer.emplace (binding ());
		std::vector<Binding> recipients;
		for (auto count = input.Number (MaxRecipients); count; --count) recipients.push_back (binding ());
		call.recipients = recipients;
		input.Finish ();
		call.Validate (owner);
		budget.CheckIdle (channel.fd);

		// During a synchronous provider call the parent may only wait
		// or close. Wake the provider's cancellation callback on EOF,
		// unsolicited data or timeout. Join before sending a reply.
		std::stop_source cancel;
		std::jthread monitor ([fd = channel.fd, deadline = budget.deadline, cancel] (std::stop_token stop) mutable
		{
			pollfd socket { fd, POLLIN, 0 };
			while (!stop.stop_requested () && Clock::now () < deadline)
			{
				const auto ready = ::poll (&socket, 1, 10);
				if (ready > 0 || (ready < 0 && errno != EINTR)) break;
			}
			if (!stop.stop_requested ()) cancel.request_stop ();
		});
		bool success = false;
		try
		{
			auto provider = LocalProvider (root, owner, cancel.get_token ());
			// Setup may outlast the deadline or lose the peer before
			// the monitor runs. Recheck before any provider operation.
			budget.CheckIdle (channel.fd);
			Check (provider && !cancel.stop_requested ());
			Invoke (*provider, owner, call, reply);
			success = true;
		}
		catch (...)
		{
			// A provider rejection carries neither data nor diagnostics.
		}
		monitor.request_stop ();
		monitor.join ();
		Check (!cancel.stop_requested ());
		return success;
	}

	void CheckUser ()
	{
		Check (::getuid () != 0 && ::getgid () != 0 && ::getuid () == ::geteuid () && ::getgid () == ::getegid ());
#ifdef __linux__
		errno = 0;
		Check (::getauxval (AT_SECURE) == 0 && !errno);
#elif defined(__OpenBSD__)
		Check (!::issetugid ());
#else
		Check (false);
#endif
	}

	// Only installed in the new session. Target foreground helpers
	// in that private group, never an independent GnuPG agent.
	void Expired (int) noexcept
	{
		::kill (0, SIGKILL);
		::_exit (1);
	}

	void Confine (int fd, pid_t parent)
	{
		CheckUser ();
		Check (::setsid () == ::getpid ());
		struct sigaction disposition { };
		Check (::sigemptyset (&disposition.sa_mask) == 0);
		disposition.sa_handler = SIG_DFL;
		for (const int signal : { SIGHUP, SIGINT, SIGTERM, SIGCHLD })
			Check (::sigaction (signal, &disposition, nullptr) == 0);
		disposition.sa_handler = SIG_IGN;
		Check (::sigaction (SIGPIPE, &disposition, nullptr) == 0);
		disposition.sa_handler = Expired;
		Check (::sigaction (SIGALRM, &disposition, nullptr) == 0);
		Check (::sigprocmask (SIG_SETMASK, &disposition.sa_mask, nullptr) == 0);
		rlimit disabled { 0, 0 };
		Check (::setrlimit (RLIMIT_CORE, &disabled) == 0 && ::chdir ("/") == 0);
		::umask (0077);
		if (fd != ChildSocket) Check (::dup2 (fd, ChildSocket) == ChildSocket);
		Check (::fcntl (ChildSocket, F_SETFD, FD_CLOEXEC) == 0);
		const int null = ::open ("/dev/null", O_RDWR | O_NOFOLLOW);
		struct stat status { };
		Check (null >= 0 && ::fstat (null, &status) == 0 && S_ISCHR (status.st_mode));
		for (int stream = 0; stream < ChildSocket; ++stream) Check (::dup2 (null, stream) == stream);
#if defined(__linux__) && defined(SYS_close_range)
		// A lowered RLIMIT_NOFILE need not cover inherited descriptors.
		Check (::syscall (SYS_close_range, 4U, ~0U, 0U) == 0);
#elif defined(__OpenBSD__)
		for (;;)
		{
			if (::closefrom (4) == 0 || errno == EBADF) break;
			Check (errno == EINTR);
		}
#else
		Check (false);
#endif
		// Do not forward debug, proxy, loader, keyring or pinentry
		// overrides from the desktop to GPGME and its helpers.
		static char path[] = "PATH=/usr/bin:/bin:/usr/local/bin", home[] = "HOME=/";
		static char * environment[] { path, home, nullptr };
		::environ = environment;
#ifdef __linux__
		Check (i2p::privsep::ApplyLinuxSupervisorSandbox ().has_value ());
		Check (::prctl (PR_SET_DUMPABLE, 0L, 0L, 0L, 0L) == 0);
		Check (::prctl (PR_SET_PDEATHSIG, static_cast<long> (SIGALRM), 0L, 0L, 0L) == 0);
#endif
		Check (::getppid () == parent);
	}

	[[noreturn]] void Serve (int fd, pid_t parent, std::string_view root, const Budget & startup) noexcept
	{
		try
		{
			Confine (fd, parent);
			const Channel channel { ChildSocket, parent };
			Buffer empty;
			channel.Send (startup, 0, Action::Ready, Kind::Success, empty);
			for (uint32_t sequence = 1; sequence != 0; ++sequence)
			{
				// Idle waits end on channel closure. Bound even an
				// unresponsive provider after an OpenBSD parent exits.
				Budget { Clock::time_point::max () }.Wait (channel.fd, POLLIN);
				const Budget budget { Clock::now () + Timeout };
				::alarm (static_cast<unsigned> (Timeout.count () + 1));
				Buffer request, reply;
				const auto [action, kind] = channel.Receive (budget, sequence, request);
				Check (kind == Kind::Request && action != Action::Ready && ::getppid () == parent);
				const bool success = Dispatch (channel, budget, root, action, request, reply);
				channel.Send (budget, sequence, action, success ? Kind::Success : Kind::Refused,
					success ? reply : empty);
				::alarm (0);
			}
		}
		catch (...)
		{
			// Never unwind into the inherited terminal owner.
		}
		::_exit (1);
	}
}

struct ProviderWorker::State final
{
	class Proxy;
	using Registry = i2p::privsep::detail::ChildRetirementRegistry<1>;
	inline static Registry children;
	size_t slot = Registry::NO_SLOT;
	const pid_t owner = ::getpid ();
	std::atomic_bool leased { false }, closing { false };
	std::mutex transaction;
	int socket = -1, pidFd = -1;
	pid_t child = -1;
	bool ready = false, signaled = false, lostWait = false;
	uint32_t sequence = 0;

	~State () { Stop (); }

	using Wait = i2p::privsep::ChildWaitResult;
	void ReserveChild ()
	{
		// Never replace an unreaped process, including one still
		// waiting for the kernel after a bounded SIGKILL attempt.
		children.Drain ([] (pid_t pid, int handle, bool & lost) noexcept
		{
			const auto result = i2p::privsep::WaitForChildExitResult (pid, handle, Clock::now (), lost);
			lost = result == Wait::WaitAuthorityLost;
			return result == Wait::Reaped;
		}, [] (int fd) noexcept { ::close (fd); });
		const auto admission = children.Reserve ();
		Check (admission.has_value ());
		slot = *admission;
	}

	void Start (std::string_view root)
	{
		const Budget startup { Clock::now () + 5s };
		CheckUser ();
		Check (root.size () <= 4096 && root.starts_with ('/') && !root.ends_with ('/')
			&& root.find ('\0') == root.npos && !root.ends_with ("/.") && !root.ends_with ("/..")
			&& root.find ("//") == root.npos && root.find ("/./") == root.npos && root.find ("/../") == root.npos);
		// The application keeps sole wait authority over this child.
		struct sigaction disposition { };
		Check (::sigaction (SIGCHLD, nullptr, &disposition) == 0 && disposition.sa_handler == SIG_DFL
			&& !(disposition.sa_flags & SA_NOCLDWAIT));
		ReserveChild ();
		int pair[2];
		Check (::socketpair (AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, pair) == 0);
		auto cleanup = i2p::modern::ScopeExit ([&]
		{
			for (const int fd : pair) if (fd >= 0) ::close (fd);
		});
		for (auto & fd : pair)
		{
			if (fd < ChildSocket)
			{
				const int moved = ::fcntl (fd, F_DUPFD_CLOEXEC, ChildSocket);
				Check (moved >= ChildSocket);
				::close (std::exchange (fd, moved));
			}
#ifdef __linux__
			const int enable = 1;
			Check (::setsockopt (fd, SOL_SOCKET, SO_PASSCRED, &enable, sizeof (enable)) == 0);
#endif
		}
		startup.CheckTime ();
		child = ::fork ();
		if (child == 0)
		{
			::close (pair[0]);
			Serve (pair[1], owner, root, startup);
		}
		Check (child > 0);
		socket = std::exchange (pair[0], -1);
		::close (std::exchange (pair[1], -1));
#if defined(__linux__) && defined(SYS_pidfd_open)
		pidFd = static_cast<int> (::syscall (SYS_pidfd_open, child, 0U));
#endif
		Buffer hello;
		const auto [action, kind] = Channel { socket, child }.Receive (startup, 0, hello);
		Check (action == Action::Ready && kind == Kind::Success);
		hello.Finish ();
		startup.CheckTime ();
		ready = true;
	}

	void Retire () noexcept
	{
		const auto start = Clock::now ();
		closing = true;
		if (socket >= 0)
		{
			::shutdown (socket, SHUT_RDWR);
			::close (std::exchange (socket, -1));
		}
		if (child <= 0) return;
		auto result = i2p::privsep::WaitForChildExitResult (child, pidFd,
			start + (signaled ? 0ms : 150ms), lostWait);
		if (result == Wait::TimedOut && !signaled)
		{
			// The ready record follows setsid(). Only then can this
			// worker have started helpers in its private process group.
			::kill (ready ? -child : child, SIGKILL);
			signaled = true;
			result = i2p::privsep::WaitForChildExitResult (child, pidFd, start + 150ms + 1s);
		}
		lostWait = result == Wait::WaitAuthorityLost;
		if (result == Wait::Reaped)
		{
			child = -1;
			if (pidFd >= 0) ::close (std::exchange (pidFd, -1));
		}
	}

	void Stop () noexcept
	{
		if (owner != ::getpid ())
		{
			// An unrelated fork may drop its own descriptors only.
			if (socket >= 0) ::close (std::exchange (socket, -1));
			if (pidFd >= 0) ::close (std::exchange (pidFd, -1));
			return;
		}
		closing = true;
		std::lock_guard lock (transaction);
		if (slot == Registry::NO_SLOT) return;
		Retire ();
		// The owner ends the reservation even when a revoked proxy
		// retains this state. Transfer an unconfirmed exit exactly
		// once, before a later owner can try to reserve a slot.
		const auto held = std::exchange (slot, Registry::NO_SLOT);
		if (child > 0)
			children.Retire (held, std::exchange (child, -1), std::exchange (pidFd, -1), lostWait);
		else
			children.Release (held);
	}
};

class ProviderWorker::State::Proxy final : public Provider
{
	std::shared_ptr<State> m_State;
	const std::string m_Account;
	const std::stop_token m_Stop;

	template <class Decode> auto Call (const Request & call, Decode decode) try
	{
		Check (m_State->owner == ::getpid ());
		const Budget budget { Clock::now () + Timeout, m_Stop, &m_State->closing };
		budget.CheckTime ();
		std::unique_lock lock (m_State->transaction, std::try_to_lock);
		Check (lock.owns_lock () && m_State->socket >= 0);
		Buffer request, reply;
		call.Encode (request, m_Account);
		budget.CheckTime ();
		// Once a request owns a sequence number, any ambiguity
		// retires the channel while the transaction lock is held.
		auto retire = i2p::modern::ScopeExit ([&] { m_State->Retire (); });
		Check (m_State->sequence < std::numeric_limits<uint32_t>::max ());
		const auto sequence = ++m_State->sequence;
		const Channel channel { m_State->socket, m_State->child };
		channel.Send (budget, sequence, call.action, Kind::Request, request);
		const auto [action, kind] = channel.Receive (budget, sequence, reply);
		Check (action == call.action);
		if (kind == Kind::Refused)
		{
			// A complete, empty refusal is the only recoverable
			// failure once the request is on the wire.
			reply.Finish ();
			budget.CheckTime ();
			retire.dismiss ();
			throw Failure { Reason::Protection };
		}
		Check (kind == Kind::Success);
		auto result = decode (reply);
		auto wipe = i2p::modern::ScopeExit ([&]
		{
			if constexpr (std::is_same_v<decltype (result), Opened>)
				OPENSSL_cleanse (result.entity.data (), result.entity.size ());
		});
		reply.Finish ();
		budget.CheckTime ();
		wipe.dismiss ();
		retire.dismiss ();
		return result;
	}
	catch (...)
	{
		// Local preparation and decoding share the provider's closed
		// error vocabulary. No SMTP status or diagnostic crosses it.
		throw Failure { Reason::Protection };
	}

public:
	Proxy (std::shared_ptr<State> state, std::string_view owner, std::stop_token stop)
		: m_State (std::move (state)), m_Account (owner), m_Stop (std::move (stop))
	{
		Check (m_State->owner == ::getpid () && !m_State->closing && !m_Stop.stop_requested ()
			&& !m_State->leased.exchange (true));
	}

	~Proxy () override { m_State->leased = false; }

	std::vector<Key> Keys (std::string_view account) override
	{
		return Call ({ Action::Keys, account }, [&] (Buffer & reply)
		{
			std::vector<Key> keys;
			for (auto count = reply.Number (MaxKeys); count; --count)
				keys.push_back (ReadKey (reply, account == m_Account));
			return keys;
		});
	}

	Key Inspect (std::string_view publicArmor) override
	{
		return Call ({ Action::Inspect, publicArmor }, [] (Buffer & reply) { return ReadKey (reply, false); });
	}

	void Import (std::string_view publicArmor, std::string_view fingerprint) override
	{
		(void)Call ({ Action::Import, publicArmor, fingerprint }, [] (Buffer &) { return true; });
	}

	std::string Export (std::string_view fingerprint) override
	{
		return Call ({ Action::Export, fingerprint }, [] (Buffer & reply)
		{
			const auto armor = reply.Field (MaxKeyBytes);
			Check (PublicArmor (armor));
			return std::string (armor);
		});
	}

	Detached Sign (std::string_view entity, const Binding & signer) override
	{
		Request call (Action::Sign, entity);
		call.signer = &signer;
		return Call (call, [] (Buffer & reply)
		{
			const auto armor = reply.Field ();
			const auto digest = reply.Field (10);
			Check (mime::Digest (digest));
			(void)mime::Armor (armor, true);
			return Detached { std::string (armor), std::string (digest) };
		});
	}

	std::string Encrypt (std::string_view entity, std::span<const Binding> recipients,
		const Binding * signer) override
	{
		Request call (Action::Encrypt, entity);
		call.recipients = recipients;
		call.signer = signer;
		return Call (call, [] (Buffer & reply)
		{
			const auto armor = reply.Field ();
			(void)mime::Armor (armor, false);
			return std::string (armor);
		});
	}

	Signature Verify (std::string_view entity, std::string_view signature) override
	{
		return Call ({ Action::Verify, entity, signature },
			[] (Buffer & reply) { return ReadSignature (reply, true); });
	}

	Opened Decrypt (std::string_view ciphertext) override
	{
		return Call ({ Action::Decrypt, ciphertext }, [] (Buffer & reply)
		{
			auto signature = ReadSignature (reply, false);
			const auto entity = reply.Field ();
			CheckEntity (entity, !signature.fingerprint.empty ());
			return Opened { std::string (entity), std::move (signature) };
		});
	}
};

ProviderWorker::ProviderWorker (std::string_view root) try : m_State (std::make_shared<State> ())
{
	m_State->Start (root);
}
catch (...)
{
	throw Failure { Reason::Protection };
}

ProviderWorker::~ProviderWorker () { m_State->Stop (); }

std::unique_ptr<Provider> ProviderWorker::For (std::string_view account, std::stop_token stop)
{
	Check (Account (account));
	return mime::Invoke ([&] { return std::make_unique<State::Proxy> (m_State, account, std::move (stop)); });
}
}

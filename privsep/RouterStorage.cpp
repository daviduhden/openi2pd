/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: atomic router-key and RouterInfo storage process.
 *
 * Only four fixed filenames are readable or writable (router.keys,
 * router.info, ntcp2.keys, ssu2.keys); a request carries no path field,
 * so the worker cannot be pointed at another object. The worker has no
 * network capability. Each write stages into one fixed same-directory
 * slot, fsyncs it, renames it over the target and fsyncs the directory,
 * and refuses a symlink, hardlink, directory or foreign-owned target at
 * every step. A read validates the opened leaf as a regular, single-link
 * file owned by the worker and within the bounded fixed file size before
 * returning bounded bytes; no key material is ever logged.
 * The client is single-flight and generation-fenced: a reply is applied
 * only when both its generation and its request id match the
 * outstanding request, so a reply from a replaced worker cannot be
 * mistaken for the current one. A lost reply leaves a write's outcome
 * unknown and a read unresolved; it is reported as a failure and is
 * never replayed. Restarts use the shared bounded ladder and fail closed
 * without a core-side filesystem fallback. On OpenBSD the worker cannot
 * be re-exec'ed after the runtime pledge, so a lost worker stays
 * terminal until the daemon restarts.
 */
#include "RouterStorage.h"
#include "Credentials.h"
#include "DataStorage.h"
#include "FS.h"
#include "Modern.h"
#include "Protocol.h"
#include "Worker.h"
#include "LinuxSandbox.h"
#include "OpenBSDSandbox.h"
#if defined(__FreeBSD__)
#include "FreeBSDSandbox.h"
#include "PrivateFilePublication.h"
#endif
#include <openssl/crypto.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <limits>
#include <utility>
#include <cerrno>
#include <cstdio>
#include <stdio.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace i2p::privsep
{
namespace
{
	struct Fd
	{
		int value;
		~Fd ()
		{
			if (value >= 0) ::close (value);
		}
		int Release () noexcept { return std::exchange (value, -1); }
	};
	const char * FileName (uint8_t id)
	{
		switch (static_cast<i2p::data::RouterPersistentFile> (id))
		{
		case i2p::data::RouterPersistentFile::RouterKeys: return "router.keys";
		case i2p::data::RouterPersistentFile::RouterInfo: return "router.info";
		case i2p::data::RouterPersistentFile::NTCP2Keys: return "ntcp2.keys";
		case i2p::data::RouterPersistentFile::SSU2Keys: return "ssu2.keys";
		}
		return nullptr;
	}
	bool AtomicWrite (int root, uint8_t id, std::string_view bytes)
	{
		const char * name = FileName (id);
		if (!name || bytes.empty () || bytes.size () > 32768) return false;
		const std::string temporary = std::string (".openi2pd-") + name + ".new";
		struct stat current { };
		if (::fstatat (root, name, &current, AT_SYMLINK_NOFOLLOW) == 0)
		{
			if (!S_ISREG (current.st_mode) || current.st_uid != ::geteuid () || current.st_nlink != 1) return false;
		}
		else if (errno != ENOENT)
			return false;
		// A fixed staging slot bounds leftovers. Only remove an owned regular
		// slot; never open/truncate an existing inode that might have gained
		// another link.
		if (::fstatat (root, temporary.c_str (), &current, AT_SYMLINK_NOFOLLOW) == 0)
		{
			if (!S_ISREG (current.st_mode) || current.st_uid != ::geteuid () || current.st_nlink != 1
				|| ::unlinkat (root, temporary.c_str (), 0))
				return false;
		}
		else if (errno != ENOENT)
			return false;
#if defined(__FreeBSD__)
		constexpr int flags = FREEBSD_STORAGE_STAGE_FLAGS;
#else
		constexpr int flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC;
#endif
		Fd output { ::openat (root, temporary.c_str (), flags, 0600) };
		if (output.value < 0) return false;
#if defined(__FreeBSD__)
		if (!LimitFreeBSDStorageAccess (output.value, FreeBSDStorageAccess::StageFile))
		{
			::unlinkat (root, temporary.c_str (), 0);
			return false;
		}
#endif
		size_t done = 0;
		while (done < bytes.size ())
		{
			ssize_t count = ::write (output.value, bytes.data () + done, bytes.size () - done);
			if (count < 0 && errno == EINTR) continue;
			if (count <= 0)
			{
				::unlinkat (root, temporary.c_str (), 0);
				return false;
			}
			done += static_cast<size_t> (count);
		}
		// Regular-file durability remains strict; only the directory sync
		// after publication applies the portability policy.
		bool durable = ::fsync (output.value) == 0;
#if defined(__FreeBSD__)
		durable = durable && i2p::fs::PrivateStagingMatches (root, temporary.c_str (), output.value, bytes.size ());
		if (::close (output.Release ()) != 0) durable = false;
#endif
		if (!durable || ::renameat (root, temporary.c_str (), root, name))
		{
			::unlinkat (root, temporary.c_str (), 0);
			return false;
		}
		return i2p::fs::SyncDirectory (root);
	}
	void ReadFixedFile (
		int root, uint8_t id, uint32_t limit, RouterStorageReadStatus & status, uint32_t & length, std::string & data)
	{
		status = RouterStorageReadStatus::Rejected;
		length = 0;
		data.clear ();
		const char * name = FileName (id);
		if (!name || limit > MAX_ROUTER_STORAGE_FILE_SIZE) return;
		// Validate the leaf without following links before opening it, then
		// revalidate the opened object so a concurrent replacement fails.
		struct stat initial { };
		if (::fstatat (root, name, &initial, AT_SYMLINK_NOFOLLOW) != 0)
		{
			if (errno == ENOENT) status = RouterStorageReadStatus::Missing;
			return;
		}
		if (!S_ISREG (initial.st_mode) || initial.st_uid != ::geteuid () || initial.st_nlink != 1
			|| initial.st_size <= 0 || static_cast<uintmax_t> (initial.st_size) > MAX_ROUTER_STORAGE_FILE_SIZE)
			return;
		Fd input { ::openat (root, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY) };
		if (input.value < 0) return;
#if defined(__FreeBSD__)
		if (!LimitFreeBSDStorageAccess (input.value, FreeBSDStorageAccess::ReadFile)) return;
#endif
		struct stat info { };
		if (::fstat (input.value, &info) || !S_ISREG (info.st_mode) || info.st_uid != ::geteuid () || info.st_nlink != 1
			|| info.st_size <= 0 || static_cast<uintmax_t> (info.st_size) > MAX_ROUTER_STORAGE_FILE_SIZE
			|| info.st_dev != initial.st_dev || info.st_ino != initial.st_ino)
			return;
		const auto size = static_cast<uint32_t> (info.st_size);
		if (limit && size > limit) return;
		if (!limit)
		{
			length = size;
			status = RouterStorageReadStatus::Ok;
			return;
		}
		std::string bytes (size, '\0');
		auto wipe = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (!bytes.empty ()) OPENSSL_cleanse (bytes.data (), bytes.size ());
			});
		size_t offset = 0;
		while (offset < size)
		{
			const ssize_t count = ::read (input.value, bytes.data () + offset, size - offset);
			if (count < 0 && errno == EINTR) continue;
			if (count <= 0) return;
			offset += static_cast<size_t> (count);
		}
		struct stat after { };
		if (::fstat (input.value, &after) || !S_ISREG (after.st_mode) || after.st_uid != ::geteuid ()
			|| after.st_nlink != 1 || after.st_size != info.st_size)
			return;
		data = std::move (bytes);
		wipe.dismiss ();
		length = size;
		status = RouterStorageReadStatus::Ok;
	}
}
struct RouterStorageClient::Impl
{
	enum class State : uint8_t
	{
		Stopped,
		Ready,
		Restarting,
		Failed
	};

	std::mutex mutex;
	ChildProcess child;
	/* Validated root capability retained so a restart reuses the same
	 * directory object instead of re-resolving an attacker-controlled
	 * path. */
	std::string rootPath;
	uint64_t device = 0;
	uint64_t inode = 0;
	int rootFd = -1;
	uint32_t next = 0;
	/*
	 * Bumped by every successful Start/configuration. Request ids are
	 * fenced per generation so a reply from a replaced worker can never
	 * be applied. */
	uint32_t generation = 0;
	State state = State::Stopped;
	StorageClientRestart restart;
	bool restartPermitted = true;
	bool idExhausted = false;

	Impl ()
	{
#if defined(__OpenBSD__)
		// The core has no fork/exec authority after the runtime pledge, and
		// no broker path exists for this role yet. A lost worker is terminal
		// until the daemon restarts; writes fail closed instead of falling
		// back to a local key/RouterInfo file.
		restartPermitted = false;
#endif
	}

	void CloseWorker (bool waitForExit = true)
	{
		child.ChannelFd ().Close ();
		// Expired RPCs revoke access without a fresh reap budget.
		// The child remains owned until later lifecycle cleanup.
		if (!waitForExit) return;
#if !defined(__OpenBSD__)
		child.Stop (500);
#else
		child.Disown ();
#endif
	}

	// Explicit stop and failed initial configuration revoke the root.
	// Automatic backoff keeps it for the next generation.
	void StopSession () noexcept
	{
		state = State::Stopped;
		CloseWorker ();
		if (rootFd >= 0) ::close (std::exchange (rootFd, -1));
		rootPath.clear ();
		device = inode = 0;
	}

	bool Configure (std::string & error)
	{
		CloseWorker ();
		if (rootFd < 0)
		{
			error = "router storage root capability is closed";
			return false;
		}
		// Configuration itself consumes a request ID on restart.
		if (next == std::numeric_limits<uint32_t>::max () || generation == std::numeric_limits<uint32_t>::max ())
		{
			error = "router storage sequence exhausted";
			return false;
		}
		const uint32_t nextGeneration = generation + 1;
#if defined(__OpenBSD__)
		auto worker = SpawnDetachedWorkerWithRoot ("router-storage-inherited", rootFd);
		if (!worker)
		{
			error = worker.error ();
			return false;
		}
		child = ChildProcess::AdoptChannel (std::move (*worker));
		const int passed = -1;
#else
#if defined(__FreeBSD__)
		auto worker = SpawnWorkerWithRoot ("router-storage-inherited", { }, rootFd);
		const int passed = -1;
#else
		auto worker = SpawnWorker ("router-storage", { });
		const int passed = rootFd;
#endif
		if (!worker)
		{
			error = worker.error ();
			return false;
		}
		child = std::move (*worker);
#endif
		PayloadWriter setup;
		if (!setup.WritePath (rootPath))
		{
			error = "router storage root path exceeds the IPC bound";
			return false;
		}
		setup.WriteU64BE (device);
		setup.WriteU64BE (inode);
		auto & channel = child.ChannelFd ();
		channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		const auto id = ++next;
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		if (!channel.SendWithFdUntil ({ MessageType::ConfigureRouterStorage, id, setup.Data () }, passed, deadline))
		{
			error = "router storage worker is unreachable";
			return false;
		}
		auto reply = channel.ReceiveWithFdUntil (deadline);
		if (!reply || !*reply)
		{
			error = "router storage worker did not answer";
			return false;
		}
		auto & frame = **reply;
		const bool hasDescriptor = frame.fd >= 0;
		if (hasDescriptor)
		{
			::close (frame.fd);
			frame.fd = -1;
		}
		if (std::chrono::steady_clock::now () >= deadline)
		{
			channel.Close ();
			error = "router storage configuration deadline exceeded";
			return false;
		}
		const bool accepted = !hasDescriptor && frame.message.requestId == id
			&& (frame.message.type == MessageType::RouterStorageReply || frame.message.type == MessageType::Error)
			&& (frame.message.type == MessageType::Error || frame.message.payload == std::string (1, '\0'));
		if (!accepted)
		{
			error = "router storage sandbox/setup failed";
			return false;
		}
		if (frame.message.type == MessageType::Error)
		{
			error = "router storage worker refused the configuration";
			return false;
		}
		generation = nextGeneration;
		// A successful worker handshake is not a stability period: repeated
		// crash/restart cycles must keep consuming the bounded retry budget.
		restart.NoteReady (std::chrono::steady_clock::now ());
		return true;
	}

	void MarkRestart (std::string_view reason, bool waitForExit = true)
	{
		CloseWorker (waitForExit);
		if (restartPermitted && restart.RecordFailure (std::chrono::steady_clock::now ()))
		{
			state = State::Restarting;
			return;
		}
		state = State::Failed;
		// A bounded diagnostic without any key material or artifact name.
		std::fprintf (stderr, "privsep router storage: client disabled (%.*s)\n", static_cast<int> (reason.size ()),
			reason.data ());
	}

	bool EnsureReady ()
	{
		if (state == State::Ready) return true;
		if (!restartPermitted || state != State::Restarting || !restart.CanAttempt (std::chrono::steady_clock::now ()))
			return false;
		// Keep the authorized root across a failed automatic restart,
		// including an exception after the new child was adopted.
		auto rollback = i2p::modern::ScopeExit (
			[this] () noexcept { MarkRestart ("worker reconfiguration failed"); });
		std::string error;
		if (!Configure (error)) return false;
		state = State::Ready;
		rollback.dismiss ();
		return true;
	}

	bool Exchange (MessageType type, std::string payload)
	{
		auto & channel = child.ChannelFd ();
		// Request ids are fenced per generation: a reply is accepted only for
		// the generation that issued it and for the request still in flight.
		// Ids are monotonic across restarts, so an abandoned request can
		// never collide with a newer one.
		const auto requestGeneration = generation;
		const auto id = ++next;
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		if (!channel.SendUntil ({ type, id, std::move (payload) }, deadline))
		{
			MarkRestart ("send failed", false);
			return false;
		}
		auto result = channel.ReceiveWithFdUntil (deadline);
		if (!result || !*result)
		{
			MarkRestart ("worker did not answer", false);
			return false;
		}
		auto & reply = **result;
		const bool hasDescriptor = reply.fd >= 0;
		if (hasDescriptor)
		{
			::close (reply.fd);
			reply.fd = -1;
		}
		// A worker-level write rejection (status '\1', for example ENOSPC or
		// a symlink/ownership check) is a failed operation, not a broken
		// channel.
		const bool valid = std::chrono::steady_clock::now () < deadline && !hasDescriptor
			&& reply.message.type == MessageType::RouterStorageReply && reply.message.requestId == id
			&& requestGeneration == generation
			&& (reply.message.payload == std::string (1, '\0') || reply.message.payload == std::string (1, '\1'));
		if (!valid)
		{
			// A malformed frame cannot be attributed to a request: the worker
			// is replaced rather than trusted for a second answer.
			MarkRestart ("malformed reply", false);
			return false;
		}
		restart.NoteStable (std::chrono::steady_clock::now ());
		return reply.message.payload == std::string (1, '\0');
	}

	std::optional<size_t> Read (i2p::data::RouterPersistentFile file, std::span<uint8_t> output)
	{
		std::lock_guard lock (mutex);
		bool complete = false;
		auto wipe = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (!complete && !output.empty ()) OPENSSL_cleanse (output.data (), output.size ());
			});
		const uint8_t fileId = static_cast<uint8_t> (file);
		if (!FileName (fileId) || state == State::Stopped || state == State::Failed) return std::nullopt;
		if (!EnsureReady ()) return std::nullopt;
		if (next == std::numeric_limits<uint32_t>::max ())
		{
			if (!idExhausted)
			{
				idExhausted = true;
				std::fprintf (stderr, "privsep router storage: request id space exhausted\n");
			}
			return std::nullopt;
		}
		const uint32_t limit
			= output.empty () ? 0u : static_cast<uint32_t> (std::min (output.size (), MAX_ROUTER_STORAGE_FILE_SIZE));
		const uint32_t requestGeneration = generation;
		auto encoded = EncodeRouterStorageReadRequest (requestGeneration, fileId, limit);
		if (!encoded) return std::nullopt;
		const auto id = ++next;
		auto & channel = child.ChannelFd ();
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		if (!channel.SendUntil ({ MessageType::RouterStorageReadRequest, id, *encoded }, deadline))
		{
			MarkRestart ("send failed", false);
			return std::nullopt;
		}
		auto result = channel.ReceiveWithFdUntil (deadline);
		if (!result || !*result)
		{
			MarkRestart ("worker did not answer", false);
			return std::nullopt;
		}
		auto & frame = **result;
		const bool hasDescriptor = frame.fd >= 0;
		if (hasDescriptor)
		{
			::close (frame.fd);
			frame.fd = -1;
		}
		auto & message = frame.message;
		auto scrub = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (!message.payload.empty ()) OPENSSL_cleanse (message.payload.data (), message.payload.size ());
			});
		if (std::chrono::steady_clock::now () >= deadline || hasDescriptor || requestGeneration != generation)
		{
			MarkRestart ("malformed reply", false);
			return std::nullopt;
		}
		if (message.type == MessageType::Error)
		{
			// A refusal or version mismatch cannot satisfy the read. Retire
			// the channel instead of leaving a real reply queued behind it.
			MarkRestart (IsCorrelatedError (message, MessageType::RouterStorageReadRequest, id) ? "read refused"
																								: "malformed reply",
				false);
			return std::nullopt;
		}
		if (message.type != MessageType::RouterStorageReadReply || message.requestId != id)
		{
			MarkRestart ("malformed reply", false);
			return std::nullopt;
		}
		auto decoded = DecodeRouterStorageReadReply (message.payload);
		if (!decoded || decoded->file != fileId || decoded->generation != requestGeneration)
		{
			MarkRestart ("malformed reply", false);
			return std::nullopt;
		}
		if (decoded->status == RouterStorageReadStatus::Missing)
		{
			if (decoded->length || !decoded->data.empty ())
			{
				MarkRestart ("malformed reply", false);
				return std::nullopt;
			}
			restart.NoteStable (std::chrono::steady_clock::now ());
			return 0;
		}
		if (decoded->status == RouterStorageReadStatus::Rejected)
		{
			if (decoded->length || !decoded->data.empty ())
			{
				MarkRestart ("malformed reply", false);
				return std::nullopt;
			}
			restart.NoteStable (std::chrono::steady_clock::now ());
			return std::nullopt;
		}
		if (decoded->length == 0 || decoded->length > MAX_ROUTER_STORAGE_FILE_SIZE)
		{
			MarkRestart ("malformed reply", false);
			return std::nullopt;
		}
		if (output.empty ())
		{
			if (!decoded->data.empty ())
			{
				MarkRestart ("malformed reply", false);
				return std::nullopt;
			}
			restart.NoteStable (std::chrono::steady_clock::now ());
			complete = true;
			return decoded->length;
		}
		if (decoded->data.size () != decoded->length || decoded->length > output.size ()
			|| (limit && decoded->length > limit))
		{
			MarkRestart ("malformed reply", false);
			return std::nullopt;
		}
		std::memcpy (output.data (), decoded->data.data (), decoded->length);
		restart.NoteStable (std::chrono::steady_clock::now ());
		complete = true;
		return decoded->length;
	}
};
RouterStorageClient::RouterStorageClient ()
	: m_Impl (std::make_unique<Impl> ())
{
}
RouterStorageClient::~RouterStorageClient ()
{
	Stop ();
}
void RouterStorageClient::Stop ()
{
	std::lock_guard lock (m_Impl->mutex);
	// Detached OpenBSD workers are owned only through channel EOF: no kill
	// or waitpid after runtime pledge. Linux and FreeBSD reap their children.
	m_Impl->StopSession ();
	m_Impl->restart.Reset (std::chrono::steady_clock::now ());
}
bool RouterStorageClient::Start (const std::filesystem::path & root, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
	const uint32_t workerUid = WorkerUid ();
	if (m_Impl->state == Impl::State::Ready || workerUid == 0)
	{
		error = "router storage requires an unprivileged worker identity";
		return false;
	}
	if (root.empty () || root.native ().find ('\0') != std::string::npos)
	{
		error = "invalid router storage root";
		return false;
	}
	std::error_code ec;
	auto absolute = std::filesystem::canonical (root, ec);
	auto rootPath = absolute.string ();
	if (ec || rootPath.size () > 4096)
	{
		error = "invalid router storage root";
		return false;
	}
	// Keep O_RDONLY rather than O_PATH: AtomicWrite performs fsync() on
	// the directory descriptor, which an O_PATH descriptor cannot satisfy.
	Fd directory { ::open (absolute.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) };
	struct stat status { };
	if (directory.value < 0 || ::fstat (directory.value, &status) || status.st_uid != workerUid
		|| (status.st_mode & 0022))
	{
		error = "unsafe router storage root";
		return false;
	}
	if (m_Impl->rootFd >= 0) ::close (m_Impl->rootFd);
	m_Impl->rootFd = directory.Release ();
	auto rollback = i2p::modern::ScopeExit ([this] () noexcept { m_Impl->StopSession (); });
	// All allocating root conversion precedes capability publication.
	// Swap commits its matching path without an intervening allocation.
	m_Impl->rootPath.swap (rootPath);
	m_Impl->device = static_cast<uint64_t> (status.st_dev);
	m_Impl->inode = static_cast<uint64_t> (status.st_ino);
	m_Impl->restart.Reset (std::chrono::steady_clock::now ());
	if (!m_Impl->Configure (error)) return false;
	m_Impl->state = Impl::State::Ready;
	rollback.dismiss ();
	return true;
}
bool RouterStorageClient::Write (i2p::data::RouterPersistentFile file, std::span<const uint8_t> bytes)
{
	std::lock_guard lock (m_Impl->mutex);
	if (!FileName (static_cast<uint8_t> (file)) || bytes.empty () || bytes.size () > 32768) return false;
	if (m_Impl->state == Impl::State::Stopped || m_Impl->state == Impl::State::Failed) return false;
	// A backoff delay or a failed respawn is a Busy refusal. It must not
	// be reported as a completed write and must not fall back to a local
	// file.
	if (!m_Impl->EnsureReady ()) return false;
	if (m_Impl->next == std::numeric_limits<uint32_t>::max ())
	{
		// Exhaustion disables new requests but keeps the live channel usable;
		// the alternative (killing the client) would also strand later reads.
		if (!m_Impl->idExhausted)
		{
			m_Impl->idExhausted = true;
			std::fprintf (stderr, "privsep router storage: request id space exhausted\n");
		}
		return false;
	}
	std::string request (1, static_cast<char> (file));
	request.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	return m_Impl->Exchange (MessageType::RouterStorageRequest, std::move (request));
}
std::optional<size_t> RouterStorageClient::Read (i2p::data::RouterPersistentFile file, std::span<uint8_t> output)
{
	return m_Impl->Read (file, output);
}
long RouterStorageClient::WorkerPid () const
{
	std::lock_guard lock (m_Impl->mutex);
	return static_cast<long> (m_Impl->child.Pid ());
}
int RunRouterStorageWorker (int fd, int inheritedRoot)
{
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
#if defined(__linux__)
	// The socket/capability boundary does not need the delegated root and
	// is installed before the first Configure frame is parsed. This runs
	// in the worker, never in the socket-owning core.
	if (auto lockdown = ApplyLinuxIpcLockdown (GetLinuxSandboxProfile (WorkerClass::Storage)); !lockdown) return 1;
#elif defined(__FreeBSD__)
	if (!EnterFreeBSDStorageSandbox (WorkerRole::RouterStorageInherited, fd, inheritedRoot)) return 1;
#endif
	auto first = channel.ReceiveWithFd (5000);
	if (!first || !*first) return 1;
	auto & config = **first;
	Fd root { inheritedRoot >= 0 ? inheritedRoot : config.fd };
	if (inheritedRoot >= 0 && config.fd >= 0)
	{
		::close (config.fd);
		return 1;
	}
#if defined(__OpenBSD__) || defined(__FreeBSD__)
	if (inheritedRoot != 4 || config.fd >= 0) return 1;
#endif
	auto peer = channel.PeerUid ();
	struct stat status { };
	if (config.message.type != MessageType::ConfigureRouterStorage || !config.message.requestId || !peer
		|| !IsAllowedParentUid (*peer) || ::geteuid () == 0 || root.value < 0 || ::fstat (root.value, &status)
		|| !S_ISDIR (status.st_mode) || status.st_uid != ::geteuid () || (status.st_mode & 0022))
		return 1;
	PayloadReader setup (config.message.payload);
	auto path = setup.ReadString ();
	auto expectedDevice = setup.ReadU64BE ();
	auto expectedInode = setup.ReadU64BE ();
	if (!path || !expectedDevice || !expectedInode || !setup.Done () || path->empty () || path->front () != '/'
		|| path->size () > MAX_PATH_SIZE || path->find ('\0') != std::string_view::npos
		|| static_cast<uint64_t> (status.st_dev) != *expectedDevice
		|| static_cast<uint64_t> (status.st_ino) != *expectedInode)
		return 1;
	if (root.value <= 3)
	{
		int replacement = ::fcntl (root.value, F_DUPFD_CLOEXEC, 4);
		if (replacement < 0) return 1;
		::close (root.value);
		root.value = replacement;
	}
#if defined(__OpenBSD__)
	// The pathname used for unveil must still name the inherited root
	// capability; a replaced pathname fails closed before the policy is
	// installed. The helper error never includes the path.
	if (!VerifyOpenBSDStorageRootPath (root.value, *path)) return 1;
#endif
#if !defined(__FreeBSD__)
	::close (0);
	::close (1);
	::close (2);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
	auto profile = GetLinuxSandboxProfile (WorkerClass::Storage);
	profile.restrictFilesystemReads = true;
	profile.writablePaths = { "/proc/self/fd/" + std::to_string (root.value) };
	if (!ApplyLinuxSandbox (profile)) return 1;
#elif defined(__OpenBSD__)
	OpenBSDPolicyConfig policyConfig;
	policyConfig.preopenedStorageIpc = true;
	policyConfig.dataDir = std::string (*path);
	auto policy = BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, policyConfig);
	if (!policy || !ApplyOpenBSDPolicy (*policy)) return 1;
#elif defined(__FreeBSD__)
	if (!VerifyFreeBSDStorageSandbox (WorkerRole::RouterStorageInherited, fd, root.value)) return 1;
#else
	return 1;
#endif
	if (!channel.Send ({ MessageType::RouterStorageReply, config.message.requestId, std::string (1, '\0') }, 5000))
		return 1;
	StorageRequestSequence sequence (config.message.requestId);
	while (true)
	{
		auto incoming = channel.ReceiveWithFd (30000);
		if (!incoming) return 1;
		if (!*incoming) continue;
		auto & frame = **incoming;
		if (frame.fd >= 0)
		{
			::close (frame.fd);
			return 1;
		}
		const auto & request = frame.message;
		auto reject = [&] (ErrorCode code, std::string_view detail)
		{
			// A known type this endpoint may not receive, or a malformed
			// request, is answered once and then bounded: the channel stays
			// usable for a legitimate retry but a flooding peer is dropped.
			// The refusal shares the channel's framing-violation budget.
			if (!channel.ChargeProtocolViolation ()) return false;
			return channel
				.Send ({ MessageType::Error, request.requestId, EncodeError (request.type, code, detail) }, 5000)
				.has_value ();
		};
		if (!AllowsOperation (EndpointRole::RouterStorage, request.type))
		{
			if (!reject (ErrorCode::NotAuthorized, "operation is not allowed on the router storage endpoint")) return 1;
			continue;
		}
		if (request.type == MessageType::Ping)
		{
			if (!request.payload.empty ()) return 1;
			if (!channel.Send ({ MessageType::Pong, request.requestId, { } }, 5000)) return 1;
			continue;
		}
		if (request.type == MessageType::Shutdown)
		{
			if (!request.payload.empty ()) return 1;
			return 0;
		}
		if (request.type == MessageType::Cancel)
		{
			auto cancelled = DecodeCancel (request.payload);
			if (!cancelled)
			{
				if (!reject (ErrorCode::BadField, "invalid cancel request")) return 1;
				continue;
			}
			sequence.Cancel (*cancelled);
			continue;
		}
		if (request.type == MessageType::RouterStorageReadRequest)
		{
			if (!request.requestId)
			{
				if (!reject (ErrorCode::BadField, "invalid router storage read request")) return 1;
				continue;
			}
			auto decoded = DecodeRouterStorageReadRequest (request.payload);
			if (!decoded)
			{
				if (!reject (ErrorCode::BadField, "invalid router storage read request")) return 1;
				continue;
			}
			const auto admission = sequence.Admit (request.requestId);
			if (admission != StorageRequestSequence::Result::Admitted)
			{
				if (admission == StorageRequestSequence::Result::Stale && !channel.ChargeProtocolViolation ()) return 1;
				auto reply = EncodeRouterStorageReadReply (RouterStorageReadStatus::Rejected, decoded->file,
					decoded->generation, 0, std::span<const uint8_t> { });
				if (!reply || !channel.Send ({ MessageType::RouterStorageReadReply, request.requestId, *reply }, 5000))
					return 1;
				continue;
			}
			RouterStorageReadStatus status = RouterStorageReadStatus::Rejected;
			uint32_t length = 0;
			std::string data;
			auto wipe = i2p::modern::ScopeExit (
				[&] () noexcept
				{
					if (!data.empty ()) OPENSSL_cleanse (data.data (), data.size ());
				});
			ReadFixedFile (root.value, decoded->file, decoded->limit, status, length, data);
			auto encoded = EncodeRouterStorageReadReply (status, decoded->file, decoded->generation, length,
				std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (data.data ()), data.size ()));
			if (!encoded) return 1;
			auto scrubReply = i2p::modern::ScopeExit (
				[&] () noexcept
				{
					if (!encoded->empty ()) OPENSSL_cleanse (encoded->data (), encoded->size ());
				});
			if (!channel.Send ({ MessageType::RouterStorageReadReply, request.requestId, *encoded }, 5000)) return 1;
			continue;
		}
		if (request.type != MessageType::RouterStorageRequest || !request.requestId || request.payload.size () < 2
			|| request.payload.size () > 32769)
		{
			if (!reject (ErrorCode::BadField, "invalid router storage request")) return 1;
			continue;
		}
		const auto admission = sequence.Admit (request.requestId);
		if (admission != StorageRequestSequence::Result::Admitted)
		{
			if (admission == StorageRequestSequence::Result::Stale && !channel.ChargeProtocolViolation ()) return 1;
			if (!channel.Send ({ MessageType::RouterStorageReply, request.requestId, std::string (1, '\1') }, 5000))
				return 1;
			continue;
		}
		bool success = AtomicWrite (
			root.value, static_cast<uint8_t> (request.payload.front ()), std::string_view (request.payload).substr (1));
		if (!channel.Send (
				{ MessageType::RouterStorageReply, request.requestId, std::string (1, success ? '\0' : '\1') }, 5000))
			return 1;
	}
}
}

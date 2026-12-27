/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: torrent storage RPC client. Serializes one bounded
 * transaction; a timeout poisons the channel so late replies cannot be
 * mistaken for later requests. Unsupported platforms fail closed.
 */
#include "TorrentStorageWorker.h"
#include "TorrentsControl.h"
#include <algorithm>
#include <chrono>
#include <exception>
#include <limits>
#include <mutex>
#include <string_view>
#if (defined(__linux__) || defined(__OpenBSD__)) && !defined(__ANDROID__) && !defined(I2PD_NO_PRIVSEP)
#include "../privsep/Worker.h"
#include "../privsep/Credentials.h"
#include "../privsep/Supervisor.h"
#include "../privsep/TorrentStorage.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#define I2PD_HAS_TORRENT_STORAGE_WORKER 1
#endif
namespace i2p::torrents
{
struct TorrentStorageWorker::Impl
{
	std::mutex mutex;
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	i2p::privsep::ChildProcess process;
	uint32_t next = 0;
	bool ready = false;
	// Call only while mutex is held. Closing first avoids allocating a
	// Shutdown frame during unwind. EOF also retires broker-owned workers.
	void RetireAfterException () noexcept
	{
		ready = false;
		process.ChannelFd ().Close ();
		try
		{
			process.Stop (100);
		}
		catch (...)
		{
			// Preserve the original exception. The channel remains closed;
			// ordinary Stop/destruction can retry child reaping afterward.
		}
	}
	// Expiry grants no new child-stop wait. Keep child ownership for
	// explicit Stop/destruction; channel EOF revokes access.
	void RetireExpired () noexcept
	{
		ready = false;
		process.ChannelFd ().Close ();
	}
	// A failed Start is synchronous, not unwind: close the channel and reap
	// the partial child so a retry cannot leave a second worker running.
	void RetireFailedStart () noexcept
	{
		ready = false;
		process.ChannelFd ().Close ();
		try
		{
			process.Stop (1000);
		}
		catch (...)
		{
			try
			{
				process.Disown ();
			}
			catch (...)
			{
			}
		}
	}
	// A malformed per-operation result violates the reply contract. Retire
	// the channel instead of reusing a worker whose framing may be suspect.
	void RetireMalformedReply (std::string_view detail, std::string & error)
	{
		ready = false;
		process.ChannelFd ().Close ();
		try
		{
			process.Stop (100);
		}
		catch (...)
		{
		}
		error.assign (detail.data (), detail.size ());
	}
	// Every acknowledgement operation requires exactly the status byte
	// already stripped by Exchange. Extra bytes mean a protocol violation,
	// not a successful mutation, and retire the worker channel.
	bool ExpectEmptyReply (const std::string & reply, std::string & error)
	{
		if (reply.empty ()) return true;
		RetireMalformedReply ("invalid storage response", error);
		return false;
	}
	struct ExceptionRetirement
	{
		Impl & owner;
		const int exceptions = std::uncaught_exceptions ();
		~ExceptionRetirement () noexcept
		{
			if (std::uncaught_exceptions () > exceptions) owner.RetireAfterException ();
		}
	};
	// One request/response transaction on the storage channel. Callers
	// serialize through `mutex`, so at most one frame is in flight. Both
	// the send and receive share a capped 5 s deadline; a failure
	// retires the worker instead of leaving a late reply that could be
	// matched to the next request. A typed Error reply for the same
	// request ID and operation keeps the channel usable,
	// while a reply with a descriptor, a foreign id or an unrecognized
	// shape is treated as corruption and retires the worker.
	bool Exchange (i2p::privsep::MessageType type, std::string payload, int fd, std::string & result,
		std::string & error,
		std::chrono::steady_clock::time_point transactionDeadline = std::chrono::steady_clock::time_point::max ())
	{
		using namespace i2p::privsep;
		const ExceptionRetirement retireOnException { *this };
		error.clear ();
		if (next == std::numeric_limits<uint32_t>::max ())
		{
			error = "storage request IDs exhausted";
			return false;
		}
		const auto now = std::chrono::steady_clock::now ();
		const auto deadline = std::min (transactionDeadline, now + std::chrono::seconds (5));
		if (now >= deadline)
		{
			RetireExpired ();
			error = "storage transaction deadline exceeded";
			return false;
		}
		const auto id = ++next;
		auto sent = process.ChannelFd ().SendWithFdUntil ({ type, id, std::move (payload) }, fd, deadline);
		if (!sent)
		{
			RetireExpired ();
			error = sent.error ();
			return false;
		}
		auto received = process.ChannelFd ().ReceiveWithFdUntil (deadline);
		if (!received || !*received)
		{
			RetireExpired ();
			error = "storage worker disconnected or timed out";
			return false;
		}
		auto & reply = **received;
		const bool hasDescriptor = reply.fd >= 0;
		if (hasDescriptor)
		{
			::close (reply.fd);
			reply.fd = -1;
		}
		if (std::chrono::steady_clock::now () >= deadline)
		{
			RetireExpired ();
			error = "storage transaction deadline exceeded";
			return false;
		}
		if (reply.message.type == MessageType::Error && reply.message.requestId == id && !hasDescriptor)
		{
			if (!IsCorrelatedError (reply.message, type, id))
			{
				RetireMalformedReply ("invalid storage error response", error);
				return false;
			}
			// A typed operation rejection is not a broken channel.
			error = "storage operation rejected";
			return false;
		}
		if (hasDescriptor || reply.message.type != MessageType::TorrentStorageReply || reply.message.requestId != id
			|| reply.message.payload.empty ()
			|| (reply.message.payload.front () != 0 && reply.message.payload.front () != 1))
		{
			RetireMalformedReply ("invalid storage response", error);
			return false;
		}
		if (reply.message.payload.front ())
		{
			error = "storage operation rejected";
			return false;
		}
		result = reply.message.payload.substr (1);
		return true;
	}
#endif
};
TorrentStorageWorker::TorrentStorageWorker ()
	: m_Impl (std::make_unique<Impl> ())
{
}
TorrentStorageWorker::~TorrentStorageWorker ()
{
	Stop ();
}
void TorrentStorageWorker::Stop ()
{
	std::lock_guard lock (m_Impl->mutex);
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	m_Impl->ready = false;
	m_Impl->process.Stop (1000);
#endif
}
bool TorrentStorageWorker::Start (const std::filesystem::path & root, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#if defined(I2PD_HAS_TORRENT_STORAGE_WORKER)
	using namespace i2p::privsep;
	if (m_Impl->ready)
	{
		error = "storage worker already running";
		return false;
	}
	// Startup can allocate after opening the root or adopting a child.
	// Retire partial worker authority if any of those operations throws.
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	const uint32_t workerUid = WorkerUid ();
	if (workerUid == 0)
	{
		error = "storage worker requires an unprivileged worker identity";
		return false;
	}
	std::error_code ec;
	auto absolute = std::filesystem::canonical (root, ec);
	if (ec || absolute.native ().size () > 4096)
	{
		error = "invalid authorized storage root";
		return false;
	}
	// O_RDONLY rather than O_PATH: the worker fsyncs parent directories
	// after metadata/promote operations, which an O_PATH descriptor cannot
	// satisfy.
	struct RootDescriptor
	{
		explicit RootDescriptor (int value)
			: fd (value)
		{
		}
		~RootDescriptor () noexcept
		{
			if (fd >= 0) ::close (fd);
		}
		RootDescriptor (const RootDescriptor &) = delete;
		RootDescriptor & operator= (const RootDescriptor &) = delete;
		const int fd;
	};
	// IPC borrows this capability; the worker receives its own descriptor.
	// Stack ownership closes the local root before exception retirement.
	const RootDescriptor rootFd (::open (absolute.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
	if (rootFd.fd < 0)
	{
		error = "cannot open authorized storage root";
		return false;
	}
	struct stat rootStatus { };
	if (::fstat (rootFd.fd, &rootStatus) || !S_ISDIR (rootStatus.st_mode) || rootStatus.st_uid != workerUid
		|| (rootStatus.st_mode & 0022))
	{
		error = "unsafe authorized storage root";
		return false;
	}
	// A prior failed operation may have closed the channel while its child
	// was still exiting; reap it before adopting or spawning another.
	m_Impl->RetireFailedStart ();
#if defined(__OpenBSD__)
	// OpenBSD adopts a pre-created supervised broker channel instead of
	// spawning after the core has pledged. A slot is tied to one
	// canonical path and directory identity, so refuse aliases before
	// consuming a one-shot reservation.
	if (root.lexically_normal () != absolute)
	{
		error = "storage requires a canonical reserved root";
		return false;
	}
	auto channel = SpawnSupervisedTorrentStorage (rootFd.fd, absolute.string ());
	if (!channel)
	{
		error = channel.error ();
		return false;
	}
	m_Impl->process = ChildProcess::AdoptChannel (std::move (*channel));
	m_Impl->next = 2; // setup and liveness requests
	m_Impl->process.ChannelFd ().SetEnforcementPolicy (EnforcementPolicy::Endpoint);
	m_Impl->ready = true;
	return true;
#else
	auto child = SpawnWorker ("torrent-storage", { });
	if (!child)
	{
		error = child.error ();
		return false;
	}
	// Linux/other POSIX spawns the worker and passes the authorized root
	// descriptor with ConfigureTorrentStorage. The payload carries the
	// canonical path and the root device/inode so the worker verifies it
	// received the same directory the parent inspected.
	m_Impl->process = std::move (*child);
	PayloadWriter setup;
	if (!setup.WritePath (absolute.string ()))
	{
		error = "storage root path exceeds the IPC bound";
		m_Impl->RetireFailedStart ();
		return false;
	}
	setup.WriteU64BE (static_cast<uint64_t> (rootStatus.st_dev));
	setup.WriteU64BE (static_cast<uint64_t> (rootStatus.st_ino));
	std::string result;
	if (!m_Impl->Exchange (MessageType::ConfigureTorrentStorage, setup.Data (), rootFd.fd, result, error)
		|| !m_Impl->ExpectEmptyReply (result, error))
	{
		// Configure refusal or timeout must not leave the spawned worker
		// alive for a later Start() to replace.
		m_Impl->RetireFailedStart ();
		return false;
	}
	m_Impl->ready = true;
	return true;
#endif
#else
	(void)root;
	error = "isolated torrent storage backend unavailable on this platform";
	return false;
#endif
}
std::optional<uint64_t> TorrentStorageWorker::AvailableBytes ()
{
	std::lock_guard lock (m_Impl->mutex);
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	if (!m_Impl->ready) return { };
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Capacity));
	std::string reply, error;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return { };
	PayloadReader reader (reply);
	auto amount = reader.ReadU64BE ();
	if (amount && reader.Done () && *amount <= (std::numeric_limits<uint64_t>::max () >> 20)) return *amount << 20;
	m_Impl->RetireMalformedReply ("invalid storage capacity", error);
#endif
	return { };
}

uint32_t TorrentStorageWorker::OpenScratch (std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	if (!m_Impl->ready) return 0;
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Scratch));
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return 0;
	PayloadReader reader (reply);
	auto id = reader.ReadU32 ();
	if (id && *id && reader.Done ()) return *id;
	m_Impl->RetireMalformedReply ("invalid scratch handle", error);
#else
	error = "isolated torrent storage unavailable";
#endif
	return 0;
}

uint32_t TorrentStorageWorker::Register (
	const std::filesystem::path & relative, uint64_t length, std::string & error, bool create)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path) || length > TorrentStorageFileLimit)
	{
		error = "invalid storage registration or worker unavailable";
		return 0;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Register));
	if (!request.WritePath (path))
	{
		error = "storage path exceeds the IPC bound";
		return 0;
	}
	request.WriteU64BE (length);
	request.WriteU8 (create ? 1 : 0);
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return 0;
	PayloadReader reader (reply);
	auto id = reader.ReadU32 ();
	if (!id || !*id || !reader.Done ())
	{
		m_Impl->RetireMalformedReply ("invalid storage handle", error);
		return 0;
	}
	return *id;
#else
	(void)relative;
	(void)length;
	(void)create;
	error = "isolated torrent storage unavailable";
	return 0;
#endif
}
bool TorrentStorageWorker::Read (uint32_t handle, uint64_t offset, std::span<uint8_t> bytes, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	if (!m_Impl->ready || !handle || bytes.size () > MaxTransfer)
	{
		error = "invalid storage read";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Read));
	request.WriteU32 (handle);
	request.WriteU64BE (offset);
	request.WriteU32 (bytes.size ());
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	if (reply.size () != bytes.size ())
	{
		m_Impl->RetireMalformedReply ("invalid storage read length", error);
		return false;
	}
	std::copy (reply.begin (), reply.end (), bytes.begin ());
	return true;
#else
	(void)handle;
	(void)offset;
	(void)bytes;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::Write (uint32_t handle, uint64_t offset, std::span<const uint8_t> bytes, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	if (!m_Impl->ready || !handle || bytes.size () > MaxTransfer)
	{
		error = "invalid storage write";
		return false;
	}
	PayloadWriter header;
	header.WriteU8 (static_cast<uint8_t> (StorageOperation::Write));
	header.WriteU32 (handle);
	header.WriteU64BE (offset);
	header.WriteU32 (bytes.size ());
	std::string request = header.Data ();
	if (!bytes.empty ()) request.append (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, std::move (request), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)handle;
	(void)offset;
	(void)bytes;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::Release (uint32_t handle, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	if (!m_Impl->ready || !handle)
	{
		error = "invalid storage handle";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Release));
	request.WriteU32 (handle);
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)handle;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
// The client only checks relative path shape and the file-length limit.
// The worker is the authority that verifies source/target are exact
// siblings and performs the no-replace promotion; recoverOnly asks it
// to finish or validate a prior interrupted promotion without creating
// a new link.
bool TorrentStorageWorker::Promote (const std::filesystem::path & source, const std::filesystem::path & target,
	uint64_t length, std::string & error, bool recoverOnly)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	auto from = source.generic_string (), to = target.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (from) || !SafeStoragePath (to) || length > TorrentStorageFileLimit)
	{
		error = "invalid storage promotion";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (
		static_cast<uint8_t> (recoverOnly ? StorageOperation::RecoverPromotion : StorageOperation::Promote));
	if (!request.WritePath (from) || !request.WritePath (to))
	{
		error = "storage path exceeds the IPC bound";
		return false;
	}
	request.WriteU64BE (length);
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)source;
	(void)target;
	(void)length;
	(void)recoverOnly;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::Remove (const std::filesystem::path & relative, uint64_t length, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path) || length > TorrentStorageFileLimit)
	{
		error = "invalid storage removal";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::Remove));
	if (!request.WritePath (path))
	{
		error = "storage path exceeds the IPC bound";
		return false;
	}
	request.WriteU64BE (length);
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)relative;
	(void)length;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::RemoveEmptyDirectory (const std::filesystem::path & relative, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path))
	{
		error = "invalid storage directory removal";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::RemoveDirectory));
	if (!request.WritePath (path))
	{
		error = "storage path exceeds the IPC bound";
		return false;
	}
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)relative;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}

// DHT state uses a legacy flat filename in the torrents directory.
// Only a single safe component is accepted here: separators and the
// reserved .openi2pd/.i2pd prefixes are refused so metadata authority
// can never reach payload or internal staging names.
bool TorrentStorageWorker::AuthorizeDHTMetadata (const std::filesystem::path & relative, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	const auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path) || path.find ('/') != std::string::npos
		|| path.starts_with (".openi2pd") || path.starts_with (".i2pd"))
	{
		error = "invalid DHT metadata authority";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::AuthorizeDHTMetadata));
	if (!request.WritePath (path))
	{
		error = "storage path exceeds the IPC bound";
		return false;
	}
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)relative;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::ReadMetadata (
	const std::filesystem::path & relative, std::vector<uint8_t> & bytes, std::string & error)
{
	return ReadRegistered (relative, bytes, error, Scan::None);
}
bool TorrentStorageWorker::ReadInbox (bool visit, std::vector<uint8_t> & bytes, std::string & error)
{
	return ReadRegistered ({ }, bytes, error, visit ? Scan::Visit : Scan::Close);
}
// Open metadata or advance the inbox cursor, then read the announced
// size in MaxTransfer chunks under one 30 s total deadline and release
// the transient handle before returning. Output is swapped into bytes
// only after every chunk and the release succeed; a malformed size or
// handle retires the worker. An inbox visit with zero handle and size
// means no candidate. Scan::Close sends the worker's cursor-reset
// request.
bool TorrentStorageWorker::ReadRegistered (
	const std::filesystem::path & relative, std::vector<uint8_t> & bytes, std::string & error, Scan scan)
{
	(void)scan; // Also built on platforms without delegated storage.
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
	bytes.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	// A registered handle must not survive allocation or parsing failure
	// between exchanges. Retire instead of allocating a Release on unwind.
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
	const auto path = relative.generic_string ();
	if (!m_Impl->ready || (scan == Scan::None && !SafeStoragePath (path)))
	{
		error = "invalid metadata read";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (
		static_cast<uint8_t> (scan == Scan::None ? StorageOperation::MetadataOpen : StorageOperation::InboxNext));
	if (scan != Scan::None)
		request.WriteU8 (scan == Scan::Visit ? 1 : 0);
	else if (!request.WritePath (path))
	{
		error = "storage path exceeds the IPC bound";
		return false;
	}
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error, deadline))
		return false;
	PayloadReader reader (reply);
	const auto handle = reader.ReadU32 ();
	const auto size = reader.ReadU64BE ();
	if (scan != Scan::None && handle && !*handle && size && !*size && reader.Done ()) return true;
	if (scan == Scan::Close || !handle || !*handle || !size || *size > MAX_TORRENT_METADATA_SIZE || !reader.Done ())
	{
		m_Impl->ready = false;
		m_Impl->process.Stop (100);
		error = "invalid metadata registration";
		return false;
	}
	std::vector<uint8_t> result (static_cast<size_t> (*size));
	bool ok = true;
	for (size_t offset = 0; ok && offset < result.size ();)
	{
		if (std::chrono::steady_clock::now () >= deadline)
		{
			m_Impl->RetireExpired ();
			error = "metadata read deadline exceeded";
			ok = false;
			break;
		}
		const auto count = std::min (MaxTransfer, result.size () - offset);
		PayloadWriter read;
		read.WriteU8 (static_cast<uint8_t> (StorageOperation::Read));
		read.WriteU32 (*handle);
		read.WriteU64BE (offset);
		read.WriteU32 (static_cast<uint32_t> (count));
		ok = m_Impl->Exchange (MessageType::TorrentStorageRequest, read.Data (), -1, reply, error, deadline);
		if (ok && reply.size () != count)
		{
			error = "invalid metadata read length";
			ok = false;
		}
		if (ok) std::copy (reply.begin (), reply.end (), result.begin () + offset);
		offset += count;
	}
	if (m_Impl->ready)
	{
		const auto original = error;
		PayloadWriter release;
		release.WriteU8 (static_cast<uint8_t> (StorageOperation::Release));
		release.WriteU32 (*handle);
		const bool acknowledged
			= m_Impl->Exchange (MessageType::TorrentStorageRequest, release.Data (), -1, reply, error, deadline);
		const bool released = acknowledged && m_Impl->ExpectEmptyReply (reply, error);
		if (!ok) error = original;
		ok = ok && released;
	}
	if (ok) bytes = std::move (result);
	return ok;
#else
	(void)relative;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
// Begin/Chunk/Commit transaction. A successful commit is the only
// publication point. If a chunk or commit acknowledgment is missing the
// channel is retired and an abort is attempted only while the channel
// remains usable; a lost commit reply may already have published, so
// the caller must not treat failure as rollback proof.
bool TorrentStorageWorker::ReplaceMetadata (
	const std::filesystem::path & relative, std::span<const uint8_t> bytes, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	// A begun replacement owns a temporary worker file until commit/abort.
	// Exceptions between exchanges must revoke that transaction as well.
	const Impl::ExceptionRetirement retireOnException { *m_Impl };
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
	auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path) || bytes.size () > MAX_TORRENT_METADATA_SIZE)
	{
		error = "invalid metadata replacement";
		return false;
	}
	std::string reply;
	auto exchange = [&] (std::string payload)
	{
		if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, std::move (payload), -1, reply, error, deadline))
			return false;
		return m_Impl->ExpectEmptyReply (reply, error);
	};
	PayloadWriter begin;
	begin.WriteU8 (static_cast<uint8_t> (StorageOperation::MetadataBegin));
	if (!begin.WritePath (path))
	{
		error = "metadata path exceeds the IPC bound";
		return false;
	}
	begin.WriteU64BE (bytes.size ());
	if (!exchange (begin.Data ())) return false;
	bool ok = true;
	for (size_t offset = 0; ok && offset < bytes.size ();)
	{
		if (std::chrono::steady_clock::now () >= deadline)
		{
			m_Impl->RetireExpired ();
			error = "metadata transaction deadline exceeded";
			ok = false;
			break;
		}
		auto length = std::min (MaxTransfer, bytes.size () - offset);
		PayloadWriter chunk;
		chunk.WriteU8 (static_cast<uint8_t> (StorageOperation::MetadataChunk));
		chunk.WriteU64BE (offset);
		std::string payload = chunk.Data ();
		payload.append (reinterpret_cast<const char *> (bytes.data () + offset), length);
		ok = exchange (std::move (payload));
		offset += length;
	}
	if (ok && std::chrono::steady_clock::now () >= deadline)
	{
		m_Impl->RetireExpired ();
		error = "metadata transaction deadline exceeded";
		ok = false;
	}
	if (ok)
	{
		// A missing acknowledgement leaves publication uncertain.
		// Exchange retires the channel; abort cannot imply rollback.
		PayloadWriter commit;
		commit.WriteU8 (static_cast<uint8_t> (StorageOperation::MetadataCommit));
		ok = exchange (commit.Data ());
	}
	if (!ok && m_Impl->ready)
	{
		auto original = error;
		PayloadWriter abort;
		abort.WriteU8 (static_cast<uint8_t> (StorageOperation::MetadataAbort));
		exchange (abort.Data ());
		error = std::move (original);
	}
	return ok;
#else
	(void)relative;
	(void)bytes;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}
bool TorrentStorageWorker::RemoveMetadata (const std::filesystem::path & relative, std::string & error)
{
	std::lock_guard lock (m_Impl->mutex);
	error.clear ();
#ifdef I2PD_HAS_TORRENT_STORAGE_WORKER
	using namespace i2p::privsep;
	auto path = relative.generic_string ();
	if (!m_Impl->ready || !SafeStoragePath (path))
	{
		error = "invalid metadata removal";
		return false;
	}
	PayloadWriter request;
	request.WriteU8 (static_cast<uint8_t> (StorageOperation::MetadataRemove));
	if (!request.WritePath (path))
	{
		error = "metadata path exceeds the IPC bound";
		return false;
	}
	std::string reply;
	if (!m_Impl->Exchange (MessageType::TorrentStorageRequest, request.Data (), -1, reply, error)) return false;
	return m_Impl->ExpectEmptyReply (reply, error);
#else
	(void)relative;
	error = "isolated torrent storage unavailable";
	return false;
#endif
}

}

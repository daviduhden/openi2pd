/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LogWorker.
 *
 * Implements LogSink configuration and reattachment plus the log
 * worker: the sink sends configuration (optionally with a pre-opened
 * descriptor) and records, while the worker applies its role sandbox,
 * redacts secrets, sanitizes records and writes to validated files
 * or syslog. Linux file logging uses the validated descriptors and
 * permits only optional /etc/localtime for new reads. Control characters are
 * neutralized so a record cannot forge extra physical log lines and
 * the file sink stops appending at a fixed byte budget.
 */

#include "LogWorker.h"
#include <algorithm>
#ifndef _WIN32
#include "Credentials.h"
#include "Worker.h"
#include "LinuxSandbox.h"
#include "Modern.h"
#include "OpenBSDSandbox.h"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>
#include <sys/stat.h>

#include <syslog.h>
#endif

namespace i2p::privsep
{
std::string SanitizeLogText (std::string_view text)
{
	return i2p::log::text::Flatten (text, MAX_TEXT_SIZE, true, LOG_TRUNCATION_MARKER);
}

std::string RedactLogSecrets (std::string_view text)
{
	static_assert (MAX_TEXT_SIZE == i2p::log::text::MaxInput);
	return i2p::log::text::Redact (text, MAX_LOG_REDACTIONS);
}

#ifndef _WIN32
namespace
{
	struct LogConfig
	{
		bool syslog = false;
		std::string path;
		std::string tag;
		bool configured = false;
	};

	// A tag is also a syslog prefix. Reject unsafe prefixes at both
	// ends, before sending a configuration or opening either file.
	bool SafeLogTag (std::string_view tag)
	{
		return tag.size () <= MAX_TEXT_SIZE
			&& i2p::log::text::Flatten (RedactLogSecrets (tag), MAX_TEXT_SIZE, false) == tag;
	}

	// O_NOFOLLOW protects only the final component of one operation.
	// Walk each directory before creating or comparing the named file.
	template <typename Action> int WithLogLeaf (std::string_view path, Action action)
	{
		const std::filesystem::path target (path);
		const auto leaf = target.filename ();
		if (leaf.empty () || leaf == "." || leaf == ".." || path.find ('\0') != path.npos)
		{
			errno = EINVAL;
			return -1;
		}
		const auto parentPath = target.parent_path ().relative_path ();
		// Reject traversal components before opening any directory.
		for (const auto & component : parentPath)
		{
			if (component.empty () || component == ".") continue;
			if (component == "..")
			{
				errno = EINVAL;
				return -1;
			}
		}
		constexpr int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
		int parent = ::open (target.is_absolute () ? "/" : ".", flags);
		if (parent < 0) return -1;
		auto cleanup = i2p::modern::ScopeExit ([&]
		{
			const int saved = errno;
			::close (parent);
			errno = saved;
		});
		for (const auto & component : parentPath)
		{
			if (component.empty () || component == ".") continue;
			const int next = ::openat (parent, component.c_str (), flags);
			if (next < 0) return -1;
			::close (parent);
			parent = next;
		}
		return action (parent, leaf.c_str ());
	}

	bool IsAppendOnly (int fd)
	{
		const int flags = ::fcntl (fd, F_GETFL);
		return flags >= 0 && (flags & O_ACCMODE) == O_WRONLY && (flags & O_APPEND);
	}

	/*
	 * Bind a pre-opened log descriptor to the configured path. Without
	 * this check the sender could hand over any same-UID writable regular
	 * file and turn the log worker into a write primitive for it. The
	 * comparison is dev/inode identity plus owner and link count, so a
	 * replaced path, a symlink or a hard link is rejected before the
	 * sandbox is applied.
	 */
	i2p::expected<void, std::string> ValidateLogDescriptorIdentity (int fd, const std::string & path)
	{
		// fdopen("a") can enable append on a shared open file description.
		// Require the intended access before changing mode or attaching it.
		if (!IsAppendOnly (fd)) return i2p::unexpected ("log descriptor must be write-only with append enabled");
		struct stat descriptor { };
		struct stat named { };
		if (::fstat (fd, &descriptor) != 0)
			return i2p::unexpected ("fstat log descriptor: " + std::string (strerror (errno)));
		if (WithLogLeaf (path, [&] (int directory, const char * leaf)
			{ return ::fstatat (directory, leaf, &named, AT_SYMLINK_NOFOLLOW); }) != 0)
			return i2p::unexpected ("stat configured log path: " + std::string (strerror (errno)));
		if (!S_ISREG (named.st_mode) || !S_ISREG (descriptor.st_mode))
			return i2p::unexpected ("configured log path is not a regular file");
		if (descriptor.st_dev != named.st_dev || descriptor.st_ino != named.st_ino)
			return i2p::unexpected ("pre-opened descriptor is not the configured log file");
		if (descriptor.st_uid != ::geteuid () || descriptor.st_nlink != 1
			|| named.st_uid != descriptor.st_uid || named.st_nlink != 1)
			return i2p::unexpected ("pre-opened log descriptor has an unexpected owner or link count");
		return { };
	}

	int OpenLogFile (std::string_view path)
	{
		return WithLogLeaf (path, [] (int directory, const char * leaf)
		{
			constexpr int flags = O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW | O_NOCTTY;
			return ::openat (directory, leaf, flags, 0600);
		});
	}

#ifdef __OpenBSD__
	bool ApplyIsolation (const LogConfig & config, bool preopenedFile)
	{
		OpenBSDPolicyConfig policyConfig;
		policyConfig.logPath = config.path;
		policyConfig.logToSyslog = config.syslog;
		policyConfig.preopenedLog = preopenedFile;
		auto policy = BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, policyConfig);
		if (!policy)
		{
			std::cerr << "privsep log: invalid OpenBSD policy: " << policy.error () << std::endl;
			return false;
		}
		auto applied = ApplyOpenBSDPolicy (*policy);
		if (!applied)
		{
			std::cerr << "privsep log: OpenBSD sandbox: " << applied.error () << std::endl;
			return false;
		}
		return true;
	}
#else
	bool ApplyIsolation (const LogConfig & config, bool preopenedFile)
	{
#if defined(__linux__)
		if (!config.syslog && !preopenedFile) return false;
		// Both file descriptors are ready before Landlock. Writing them
		// requires no new pathname access, even when rotating. Never reopen
		// a replaceable log path to grant a filesystem rule.
		auto profile = GetLinuxSandboxProfile (config.syslog ? WorkerClass::Log : WorkerClass::FileLog);
		struct stat localtimeStatus { };
		if (::stat ("/etc/localtime", &localtimeStatus) == 0)
		{
			if (!S_ISREG (localtimeStatus.st_mode))
			{
				std::cerr << "privsep log: /etc/localtime is not a regular file" << std::endl;
				return false;
			}
			profile.readablePaths.push_back ("/etc/localtime");
		}
		else if (errno != ENOENT && errno != ENOTDIR)
		{
			std::cerr << "privsep log: cannot inspect /etc/localtime: " << strerror (errno) << std::endl;
			return false;
		}
		// Read confinement is part of the log role
		// policy; a kernel or build without usable
		// Landlock must fail closed.
		profile.requireLandlock = true;
		auto applied = ApplyLinuxSandbox (profile);
		if (!applied)
		{
			std::cerr << "privsep log: Linux sandbox: " << applied.error () << std::endl;
			return false;
		}
#endif
		(void)config;
		(void)preopenedFile;
		return true;
	}
#endif

	/*
	 * The single text pipeline: redact first (it can grow the text) and
	 * sanitize last, so the fragment written to the sink is bounded and
	 * never ends inside a multi-byte sequence.
	 */
	std::string PrepareRecordText (std::string_view text)
	{
		return SanitizeLogText (RedactLogSecrets (text));
	}

	/// Render one sink line. The level is clamped to the documented table
	/// so an out-of-range transport value can never index past it, and the
	/// text runs through the single redaction/sanitization pipeline, which
	/// is what keeps a terminal escape or a secret operand out of the file
	/// and syslog sinks.
	std::string FormatRecord (uint8_t level, std::time_t timestamp, std::string_view text)
	{
		static constexpr const char * levels[] = { "none", "critical", "error", "warn", "info", "debug" };
		std::tm tm { };
		char date[32] { };
		std::string line = localtime_r (&timestamp, &tm) && strftime (date, sizeof (date), "%Y-%m-%d %H:%M:%S", &tm)
			? date : "??:??:??";
		line += " [";
		line += levels[IsValidLogLevel (level) ? level : 0];
		line += "] ";
		line += PrepareRecordText (text);
		return line;
	}

	// A descriptor that lost its write authority counts as full.
	uint64_t CurrentSinkSize (FILE * file)
	{
		struct stat info { };
		const int fd = file ? fileno (file) : -1;
		if (fd < 0 || !IsAppendOnly (fd) || fstat (fd, &info) != 0 || info.st_size < 0 || !S_ISREG (info.st_mode)
			|| info.st_uid != geteuid () || info.st_nlink != 1 || (info.st_mode & 0077))
			return MAX_LOG_SINK_BYTES;
		return static_cast<uint64_t> (info.st_size);
	}
}

/// Wait for the `Pong` that proves a freshly configured worker is
/// alive. A stale pong for an earlier request id is ignored (the worker
/// answers in order, but a reattach may race a late reply), any other
/// frame is a protocol fault, and the deadline is absolute across the
/// whole wait rather than restarted per poll.
i2p::expected<void, std::string> LogSink::WaitForPong (
	Channel & channel, uint32_t expected, std::chrono::steady_clock::time_point deadline)
{
	while (std::chrono::steady_clock::now () < deadline)
	{
		auto received = channel.ReceiveUntil (deadline);
		if (!received) return i2p::unexpected (received.error ());
		if (!*received) continue;
		if (std::chrono::steady_clock::now () >= deadline) break;
		const auto & message = **received;
		if (message.type != MessageType::Pong || !message.payload.empty ())
			return i2p::unexpected ("unexpected response while waiting for log worker readiness");
		if (message.requestId == expected) return { };
	}
	return i2p::unexpected ("log worker did not acknowledge configuration");
}

i2p::expected<void, std::string> LogSink::ConfigureChannel (
	Channel & channel, bool useSyslog, std::string_view path, std::string_view tag, Setup setup)
{
	// Validate both fields before O_CREAT. A NUL in a string_view would
	// otherwise create the prefix of a path rejected by the encoder.
	auto encoded = EncodeLogConfig (useSyslog, path, tag);
	if (!encoded)
		return i2p::unexpected (std::string ("invalid log configuration: ") + std::string (encoded.error ().text));
	if (!SafeLogTag (tag)) return i2p::unexpected ("invalid log tag");
	if (setup == Setup::RotatingProxy && !IsValidRotatingLog (useSyslog, path))
		return i2p::unexpected ("invalid rotating log destination");
	const bool passFile = setup == Setup::Direct && !useSyslog;
	const MessageType type = setup == Setup::RotatingProxy ? MessageType::ConfigureRotatingLog
										: (passFile ? MessageType::ConfigureLogFd : MessageType::ConfigureLog);
	// Only a fresh channel may restart the request sequence. A failed
	// candidate must not consume IDs from a still active channel.
	const uint32_t configureId = m_NextRequest > UINT32_MAX - 2 ? 1 : m_NextRequest + 1;
	Message message { type, configureId, std::move (*encoded) };
	const auto deadline = std::chrono::steady_clock::now () + LOG_CONFIGURATION_TIMEOUT;
	if (passFile)
	{
		const int fd = OpenLogFile (path);
		if (fd < 0) return i2p::unexpected (std::string ("open log file: ") + strerror (errno));
		auto cleanup = i2p::modern::ScopeExit ([fd] { ::close (fd); });
		// Transfer only an ordinary single-link file. The receiving
		// worker checks ownership against its own effective user.
		struct stat info { };
		if (::fstat (fd, &info) != 0 || !S_ISREG (info.st_mode) || info.st_nlink != 1)
			return i2p::unexpected ("invalid log descriptor");
		if (std::chrono::steady_clock::now () >= deadline) return i2p::unexpected ("log configuration timed out");
		if (auto sent = channel.SendWithFdUntil (message, fd, deadline); !sent) return sent;
	}
	else if (auto sent = channel.SendUntil (message, deadline); !sent)
		return sent;
	// Configure is ordered before Ping on SOCK_SEQPACKET/message pipes.
	// The matching Pong therefore proves that the worker decoded and
	// attached the configuration before startup reports success.
	const uint32_t pingId = configureId + 1;
	if (std::chrono::steady_clock::now () >= deadline
		|| !channel.SendUntil (Message { MessageType::Ping, pingId, { } }, deadline))
		return i2p::unexpected ("cannot probe configured log worker");
	auto ready = WaitForPong (channel, pingId, deadline);
	if (ready) m_NextRequest = pingId;
	return ready;
}

i2p::expected<void, std::string> LogSink::Configure (bool useSyslog, std::string_view path, std::string_view tag)
{
	return ConfigureOnce (useSyslog, path, tag, Setup::Direct);
}

i2p::expected<void, std::string> LogSink::ConfigureProxy (
	bool useSyslog, std::string_view path, std::string_view tag, bool rotate)
{
	return ConfigureOnce (useSyslog, path, tag, rotate ? Setup::RotatingProxy : Setup::Proxy);
}

i2p::expected<void, std::string> LogSink::ConfigureOnce (
	bool useSyslog, std::string_view path, std::string_view tag, Setup setup)
{
	std::lock_guard delivery (m_Delivery);
	std::shared_ptr<Channel> candidate;
	{
		std::lock_guard lock (m_Mutex);
		if (m_Configured) return i2p::unexpected ("log sink already configured");
		if (m_Shutdown || !m_Channel || !m_Channel->IsOpen ()) return i2p::unexpected ("log sink channel is not open");
		// The initial channel closes on every failed configuration,
		// including allocation failure after the readiness reply.
		candidate = std::move (m_Channel);
	}
	if (!useSyslog && path.empty ()) return i2p::unexpected ("isolated log worker requires syslog or a file path");
	auto configured = ConfigureChannel (*candidate, useSyslog, path, tag, setup);
	if (!configured) return configured;
	m_Setup = setup;
	m_Syslog = useSyslog;
	m_Path.assign (path);
	m_Tag.assign (tag);
	std::lock_guard lock (m_Mutex);
	m_Channel = std::move (candidate);
	m_Configured = true;
	return { };
}

i2p::expected<void, std::string> LogSink::Reattach (Channel channel)
{
	return ReplaceChannel (std::move (channel), false);
}

i2p::expected<void, std::string> LogSink::ReattachProxy (Channel channel)
{
	return ReplaceChannel (std::move (channel), true);
}

i2p::expected<void, std::string> LogSink::ReplaceChannel (Channel channel, bool proxy)
{
	std::lock_guard delivery (m_Delivery);
	{
		std::lock_guard lock (m_Mutex);
		if (!m_Configured) return i2p::unexpected ("log sink is not configured");
		if (m_Shutdown) return i2p::unexpected ("log sink is shut down");
	}
	if (proxy != (m_Setup != Setup::Direct)) return i2p::unexpected ("log reattachment mode mismatch");
	if (!channel.IsOpen ()) return i2p::unexpected ("invalid replacement channel");
	// Keep the old channel until its replacement has acknowledged.
	auto candidate = std::make_shared<Channel> (std::move (channel));
	auto configured = ConfigureChannel (*candidate, m_Syslog, m_Path, m_Tag, m_Setup);
	if (!configured) return configured;
	std::lock_guard lock (m_Mutex);
	m_Channel.swap (candidate);
	return { };
}

void LogSink::CountDroppedLocked (bool workerUnavailable)
{
	if (m_Dropped < UINT64_MAX) ++m_Dropped;
	if (workerUnavailable && m_WorkerDropped < UINT64_MAX) ++m_WorkerDropped;
}

uint8_t LogSink::Write (uint8_t level, std::time_t timestamp, std::string_view text)
{
	std::unique_lock delivery (m_Delivery, std::try_to_lock);
	uint32_t id = 0;
	std::shared_ptr<Channel> channel;
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!IsValidLogLevel (level) || m_Shutdown || !delivery)
		{
			CountDroppedLocked (false);
			return 0;
		}
		if (!m_Configured)
		{
			CountDroppedLocked (true);
			return 0;
		}
		channel = m_Channel;
		if (!channel || !channel->IsOpen ())
		{
			CountDroppedLocked (true);
			return 0;
		}
		if (m_Setup == Setup::RotatingProxy)
		{
			if (m_NextRequest == UINT32_MAX)
			{
				m_Channel.reset ();
				CountDroppedLocked (true);
				return 0;
			}
			id = ++m_NextRequest;
		}
	}
	// Protect each hop, including the core-to-supervisor channel. Keep the
	// receiver check for a peer that bypasses LogSink.
	bool attempted = false;
	try
	{
		const auto prepared = PrepareRecordText (text);
		Message message { MessageType::LogRecord, id,
			EncodeLogRecord (level, static_cast<int64_t> (timestamp), prepared) };
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (1000);
		attempted = true;
		if (channel->SendUntil (message, deadline))
		{
			if (!id) return 3;
			auto reply = channel->ReceiveUntil (deadline);
			if (reply && *reply && std::chrono::steady_clock::now () < deadline
				&& (**reply).type == MessageType::LogDelivery && (**reply).requestId == id
				&& (**reply).payload.size () == 1)
			{
				const auto slot = static_cast<uint8_t> ((**reply).payload.front ());
				if (slot == 1 || slot == 2) return slot;
				if (!slot)
				{
					std::lock_guard lock (m_Mutex);
					CountDroppedLocked (true);
					return 0;
				}
			}
		}
	}
	catch (...)
	{
		// Once a send has started, even allocation failure can leave
		// an outstanding reply. Retire that channel without replay.
	}
	std::lock_guard lock (m_Mutex);
	CountDroppedLocked (attempted);
	if (attempted) m_Channel.reset ();
	return 0;
}

uint64_t LogSink::DroppedCount () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	return m_Dropped;
}

uint64_t LogSink::GetWorkerDroppedCount () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	return m_WorkerDropped;
}

// Shutdown() is a single advisory frame plus a local close: it never
// waits for or reaps the worker process, because the spawn owner owns
// the child. The sink is marked shut down first so a concurrent Write
// counts a drop instead of racing a half-closed channel, and a failed
// send is still returned to the caller while the descriptor is closed
// regardless.
i2p::expected<void, std::string> LogSink::Shutdown ()
{
	std::lock_guard delivery (m_Delivery);
	std::shared_ptr<Channel> channel;
	{
		std::lock_guard lock (m_Mutex);
		m_Shutdown = true;
		channel = std::move (m_Channel);
	}
	if (!channel || !channel->IsOpen ()) return { };
	return channel->Send ({ MessageType::Shutdown, 0, { } }, 1000);
}

bool LogSink::IsOpen () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	// Only the delivery owner touches the live descriptor. It withdraws
	// the published channel after an unsuccessful exchange.
	return m_Configured && !m_Shutdown && m_Channel;
}

bool LogSink::IsShutdown () const
{
	std::lock_guard<std::mutex> lock (m_Mutex);
	return m_Shutdown;
}

/*
 * Log-worker body.
 *
 * Ordering and failure classification: on Linux the role sandbox for
 * the socket and capability boundary is applied before the first frame,
 * the peer uid is checked against `IsAllowedParentUid`, exactly one
 * configuration frame is accepted (a duplicate is a bounded refusal
 * that keeps the original sink), a pre-opened file descriptor is
 * validated against the configured path before the mode is restricted,
 * and the storage/log sandbox (including read confinement) is installed
 * only after that descriptor is known good and before any record is
 * accepted. A malformed record, an unexpected descriptor or an
 * unconsumed descriptor exits non-zero so the parent's restart policy
 * sees a real failure; `Shutdown` flushes and exits 0. Records keep
 * being drained after the sink byte budget is reached, so a capped sink
 * never wedges the channel.
 */
int RunLogWorker (int fd) try
{
	SanitizeInheritedStdio ();
	Channel channel = Channel::Adopt (fd);
	channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
#if defined(__linux__)
	// Restrict the log role before it reads its configuration frame.
	if (auto lockdown = ApplyLinuxIpcLockdown (GetLinuxSandboxProfile (WorkerClass::Log)); !lockdown) return 1;
#endif
	auto peer = channel.PeerUid ();
	if (!peer || !IsAllowedParentUid (*peer))
	{
		std::cerr << "privsep log: rejecting peer with unexpected uid" << std::endl;
		return 1;
	}

	LogConfig config;
	using File = std::unique_ptr<FILE, int (*) (FILE *)>;
	File file (nullptr, &fclose), reserve (nullptr, &fclose);
	bool syslogOpen = false;
	const auto closeSyslog = i2p::modern::ScopeExit ([&] { if (syslogOpen) closelog (); });
	bool rotate = false, secondary = false;
	bool sinkCapped = false;
	// Probes before configuration cannot keep an unconfined worker alive.
	const auto configureBy = std::chrono::steady_clock::now () + LOG_CONFIGURATION_TIMEOUT;
	while (true)
	{
		auto received = config.configured ? channel.ReceiveWithFd (1000) : channel.ReceiveWithFdUntil (configureBy);
		if (!received)
		{
			// Includes EOF: the parent closed the channel or died. Exit
			// instead of polling a closed socket forever.
			std::cerr << "privsep log: " << received.error () << std::endl;
			return 1;
		}
		if (!config.configured && std::chrono::steady_clock::now () >= configureBy)
		{
			if (*received && (*received)->fd >= 0) close ((*received)->fd);
			return 1;
		}
		if (!received->has_value ()) continue;
		const Message & message = (*received)->message;
		// Descriptor ownership for one iteration: the receiver hands over at
		// most one optional descriptor, which must either be consumed into
		// the sink stream or closed explicitly. The end-of-loop check below
		// turns a forgotten close into a protocol error instead of a leaked
		// descriptor.
		int messageFd = (*received)->fd;
		auto closeMessageFd = [&messageFd] ()
		{
			if (messageFd >= 0)
			{
				close (messageFd);
				messageFd = -1;
			}
		};
		const auto releaseDescriptor = i2p::modern::ScopeExit ([&] { closeMessageFd (); });

		if (!AllowsOperation (EndpointRole::Log, message.type))
		{
			closeMessageFd ();
			if (!channel.ChargeProtocolViolation ()) return 1;
			const auto replyBy = std::chrono::steady_clock::now () + std::chrono::milliseconds (250);
			if (!channel.SendUntil ({ MessageType::Error, message.requestId,
									   EncodeError (message.type, ErrorCode::NotAuthorized,
										   "operation is not allowed on the log endpoint") },
					config.configured ? replyBy : std::min (replyBy, configureBy)))
				return 1;
			continue;
		}
		switch (message.type)
		{
		case MessageType::ConfigureRotatingLog:
		case MessageType::ConfigureLog:
		case MessageType::ConfigureLogFd:
		{
			if (config.configured)
			{
				// A second configure is a bounded refusal, not a teardown:
				// the original sink stays valid for the peer that owns it.
				closeMessageFd ();
				if (!channel.ChargeProtocolViolation ()) return 1;
				if (!channel.Send ({ MessageType::Error, message.requestId,
									   EncodeError (message.type, ErrorCode::BadField, "duplicate log configuration") },
						250))
					return 1;
				continue;
			}
			auto parsed = DecodeLogConfig (message.payload);
			if (!parsed)
			{
				std::cerr << "privsep log: invalid configuration" << std::endl;
				closeMessageFd ();
				return 1;
			}
			auto [useSyslog, path, tag] = *parsed;
			// DecodeLogConfig already rejects NUL; repeat the check so
			// a future codec change cannot turn it into path truncation.
			if (path.find ('\0') != std::string::npos || !SafeLogTag (tag))
			{
				std::cerr << "privsep log: unsafe configuration" << std::endl;
				closeMessageFd ();
				return 1;
			}
			// The worker's standard descriptors are pinned to /dev/null, so
			// the historical stdout sink would silently discard records.
			// Only syslog and an explicit file path are valid isolated sinks.
			if (!useSyslog && path.empty ())
			{
				std::cerr << "privsep log: isolated log worker requires syslog or a file path" << std::endl;
				closeMessageFd ();
				return 1;
			}
			rotate = message.type == MessageType::ConfigureRotatingLog;
			if (rotate && !IsValidRotatingLog (useSyslog, path)) return 1;
			const bool fdMode = message.type == MessageType::ConfigureLogFd;
			if (fdMode != (messageFd >= 0) || (fdMode && useSyslog)) return 1;
			if (!useSyslog)
			{
				if (fdMode && !ValidatePreopenedDescriptor (messageFd, false)) return 1;
				// Bind both received and locally opened descriptors before
				// changing their mode. OpenBSD drops fattr at confinement.
				// The iteration guard owns each new descriptor until fdopen.
				auto attach = [&] (const std::string & name, File & stream)
				{
					if (messageFd < 0) messageFd = OpenLogFile (name);
					if (messageFd < 0 || !ValidateLogDescriptorIdentity (messageFd, name)
						|| fchmod (messageFd, S_IRUSR | S_IWUSR) != 0)
						return false;
					stream.reset (fdopen (messageFd, "a"));
					if (!stream) return false;
					messageFd = -1;
					// Never replay buffered data on close after a write error.
					return setvbuf (stream.get (), nullptr, _IONBF, 0) == 0;
				};
				if (!attach (path, file) || (rotate && !attach (path + ".next", reserve)))
				{
					std::cerr << "privsep log: cannot attach private log file" << std::endl;
					return 1;
				}
			}
			config = { useSyslog, std::move (path), std::move (tag), true };
			if (!ApplyIsolation (config, static_cast<bool> (file))) return 1;
			if (config.syslog)
			{
				openlog (config.tag.c_str (), LOG_PID, LOG_DAEMON);
				syslogOpen = true;
			}
			break;
		}
		case MessageType::LogRecord:
		{
			if (messageFd >= 0)
			{
				std::cerr << "privsep log: unexpected descriptor on log record" << std::endl;
				closeMessageFd ();
				return 1;
			}
			if (!config.configured)
			{
				std::cerr << "privsep log: configuration required first" << std::endl;
				return 1;
			}
			auto parsed = DecodeLogRecord (message.payload);
			if (!parsed)
			{
				std::cerr << "privsep log: malformed record" << std::endl;
				return 1;
			}
			auto [level, timestamp, text] = *parsed;
			if (!IsValidLogLevel (level))
			{
				std::cerr << "privsep log: invalid level" << std::endl;
				return 1;
			}
			if (config.syslog)
			{
				// syslog(3) does not neutralize embedded newlines or terminal
				// escapes; a malicious/compromised router thread could forge
				// extra log entries. Apply exactly the file-sink pipeline
				// (redaction and sanitization) so both sinks agree.
				const std::string sanitized = PrepareRecordText (text);
				syslog (level == 1	 ? LOG_CRIT
						: level == 2 ? LOG_ERR
						: level == 3 ? LOG_WARNING
						: level == 4 ? LOG_INFO
									 : LOG_DEBUG,
					"%s", sanitized.c_str ());
				break;
			}
			auto line = FormatRecord (level, static_cast<std::time_t> (timestamp), text);
			if (file)
			{
				const std::string record = line + '\n';
				// A pre-created OpenBSD standby shares the active sink
				// even without rotation. Recheck its descriptor at use
				// time so promotion cannot renew the byte budget.
				auto sinkBytes = CurrentSinkSize (file.get ());
				if (reserve && (CurrentSinkSize (reserve.get ()) || !FitsLogSinkBudget (sinkBytes, record.size ())))
				{
					if (fclose (file.release ()) != 0) return 1;
					file = std::move (reserve);
					secondary = true;
					sinkBytes = CurrentSinkSize (file.get ());
				}
				auto acknowledge = [&] (char slot)
				{
					return !rotate
						|| channel.Send ({ MessageType::LogDelivery, message.requestId, std::string (1, slot) }, 500)
							   .has_value ();
				};
				if (!FitsLogSinkBudget (sinkBytes, record.size ()))
				{
					// The sink reached its byte budget. Stop appending and say so
					// once, on stderr: the worker keeps draining records so the
					// channel never wedges, and nothing rotates, truncates or
					// rewrites the existing content behind the operator's back.
					if (!acknowledge (0)) return 1;
					if (!sinkCapped)
					{
						sinkCapped = true;
						std::cerr << "privsep log: log sink byte budget reached; further records are discarded"
								  << std::endl;
					}
					break;
				}
				if (fwrite (record.data (), 1, record.size (), file.get ()) != record.size () || fflush (file.get ()) != 0
					|| ferror (file.get ()))
				{
					// Disk full/EIO must be observable to the parent's
					// restart policy, not silently dropped forever.
					std::cerr << "privsep log: write failed" << std::endl;
					return 1;
				}
				if (!acknowledge (secondary ? 2 : 1)) return 1;
			}
			else
			{
				// Configuration accepts only syslog or a file path, so a
				// record without an attached stream is a protocol/state error
				// rather than a silently discarded stdout write.
				std::cerr << "privsep log: file sink is not attached" << std::endl;
				return 1;
			}
			break;
		}
		case MessageType::Ping:
		{
			if (messageFd >= 0 || !message.payload.empty ())
			{
				closeMessageFd ();
				std::cerr << "privsep log: invalid ping" << std::endl;
				return 1;
			}
			// Control messages are safe before configuration; this lets
			// a supervisor prove that a freshly configured worker is live.
			Message pong { MessageType::Pong, message.requestId, { } };
			const auto replyBy = std::chrono::steady_clock::now () + std::chrono::milliseconds (500);
			if (!channel.SendUntil (pong, config.configured ? replyBy : std::min (replyBy, configureBy))) return 1;
			break;
		}
		case MessageType::Shutdown:
			if (messageFd >= 0 || !message.payload.empty ())
			{
				closeMessageFd ();
				std::cerr << "privsep log: invalid shutdown" << std::endl;
				return 1;
			}
			if (file && fclose (file.release ()) != 0)
			{
				std::cerr << "privsep log: final flush failed" << std::endl;
				return 1;
			}
			return 0;
		default:
			closeMessageFd ();
			std::cerr << "privsep log: unexpected message" << std::endl;
			return 1;
		}
		// Any descriptor not explicitly consumed above is a protocol error.
		if (messageFd >= 0)
		{
			closeMessageFd ();
			std::cerr << "privsep log: unconsumed descriptor" << std::endl;
			return 1;
		}
	}
}
catch (...)
{
	// All adopted resources unwind before the supervisor sees failure.
	return 1;
}
#endif
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Log.
 *
 * Asynchronous logger with a bounded message queue, level filtering,
 * configurable file, stream or syslog destinations and type-safe
 * variadic LogPrint helpers. A pluggable sink forwards records to the
 * privilege-separated log worker, and a bounded sanitized recent ring
 * serves the TUI; mutexes keep Reopen() from waiting on slow disk
 * writes.
 *
 */

#ifndef LOG_H__
#define LOG_H__

#include <array>
#include <atomic>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <deque>
#include <string>
#include <string_view>
#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <functional>
#include <utility>
#include <vector>
#include "AddressFormat.h"
#include "Queue.h"

#ifndef _WIN32
#include <syslog.h>
#endif

enum LogLevel
{
	eLogNone = 0,
	eLogCritical,
	eLogError,
	eLogWarning,
	eLogInfo,
	eLogDebug,
	eNumLogLevels
};

enum LogType
{
	eLogStdout = 0,
	eLogStream,
	eLogFile,
#ifndef _WIN32
	eLogSyslog,
#endif
};

namespace i2p
{
namespace log
{

	struct LogMsg; /* forward declaration */

	/*
	 * A bounded, sanitized copy of a recent log message. Exposed to local
	 * administrative interfaces (the TUI); it never contains more than
	 * LOG_RECENT_TEXT_LIMIT bytes of the original message.
	 */
	struct LogRecord
	{
		uint64_t sequence;
		std::time_t timestamp;
		LogLevel level;
		std::string text;
	};

	inline constexpr size_t LOG_RECENT_CAPACITY = 512;
	inline constexpr size_t LOG_RECENT_TEXT_LIMIT = 512;
	// Bound the writer queue even when a sink (for example the optional
	// log worker) stalls. Records beyond this limit are dropped and
	// counted.
	inline constexpr size_t LOG_QUEUE_MAX_RECORDS = 8192;
	inline constexpr size_t LOG_QUEUE_MAX_TEXT = 8192;

	using SinkFunction = std::function<void (LogLevel, std::time_t, std::string_view)>;

	class Log
	{
	private:
		enum LogType m_Destination;
		std::atomic<LogLevel> m_MinLevel;
		// One atomic snapshot per component. Low byte is the level.
		std::array<std::atomic<uint64_t>, 8> m_Overrides { };
		std::shared_ptr<std::ostream> m_LogStream;
		std::string m_Logfile;
		std::time_t m_LastTimestamp;
		char m_LastDateTime[64];
		i2p::util::Queue<std::shared_ptr<LogMsg>, LOG_QUEUE_MAX_RECORDS> m_Queue;
		bool m_HasColors;
		std::string m_TimeFormat;
		std::atomic<bool> m_IsRunning;
		std::unique_ptr<std::thread> m_Thread;
		// Serializes Start()/Stop() and lets Run() wait for Start() to
		// publish m_IsRunning only after the thread object exists.
		std::mutex m_LifecycleMutex;
		std::mutex m_StartMutex;
		// Reset before each worker is created; true until that run joins.
		bool m_StartRequested;
		std::condition_variable m_StartCondition;

		// Administrative snapshot ring. Append() is called from arbitrary
		// router threads, so it is protected by its own mutex and does not
		// depend on the logging thread making progress.
		mutable std::mutex m_RecentMutex;
		std::deque<LogRecord> m_Recent;
		uint64_t m_RecentSequence;
		std::atomic<uint64_t> m_QueuedDropped { 0 };
		std::atomic<unsigned> m_WorkerSlot { 0 };
		std::atomic<uint64_t> m_WorkerDropped { 0 };
		std::atomic<uint64_t> m_WorkerConfirmed { 0 }, m_WorkerUnconfirmed { 0 };

		// Guards destination, stream, path, color and sink replacement.
		// Formatting and flushing copy the stream under the lock and perform
		// the blocking I/O after unlocking, so Reopen() on the signal thread
		// never waits for a slow disk write.
		mutable std::mutex m_LogMutex;
		const char * m_FileStatus = "pending";
		SinkFunction m_Sink;
		// Diagnostic duplicate of each record, invoked synchronously on
		// the logging thread before the record is queued. Test executables
		// install one so a failing assertion still leaves the product's
		// own diagnostics in the CI log; production never sets it. The
		// atomic flag keeps the production path from taking m_LogMutex for
		// every record just to discover an empty callback.
		SinkFunction m_SynchronousSink;
		std::atomic<bool> m_HasSynchronousSink { false };

	private:
		/* prevent making copies */
		Log (const Log &);
		const Log & operator= (const Log &);

		void Run ();
		void Process (std::shared_ptr<LogMsg> msg);
		void FlushStream ();
		bool InstallFileStream (const std::string & path, std::shared_ptr<std::ostream> stream,
			const std::shared_ptr<std::ostream> & expected);

		/*
		 * @brief Format a Unix timestamp with the configured strftime
		 *        pattern into writer-thread storage
		 * @param ts Seconds since epoch
		 *
		 * The returned pointer is valid only until the next call. It
		 * runs on the logger thread and is not thread-safe.
		 */
		const char * TimeAsString (std::time_t ts);

	public:
		Log ();
		~Log ();

		LogType GetLogType () const
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			return m_Destination;
		};
		LogLevel GetLogLevel () const { return m_MinLevel.load (std::memory_order_relaxed); };
		using Clock = std::chrono::steady_clock;
		/// Give one component an effective level of warning..debug for
		/// at most 900 seconds. Zero seconds clears it; invalid input
		/// fails. Start() and Stop() clear all overrides. ComponentEvent()
		/// still suppresses events when the global level is eLogNone.
		bool SetOverride (
			size_t component, LogLevel level, unsigned seconds, Clock::time_point now = Clock::now ()) noexcept;
		/// Remaining seconds round up and cap at 900. Returns the global
		/// level with zero seconds when no override is active.
		std::pair<LogLevel, unsigned> Override (size_t component, Clock::time_point now = Clock::now ()) const noexcept;

		void Start ();
		void Stop ();
		/*
		 * Restore stdout as the destination after a stopped logger's failed
		 * initialization attempt. Returns false while the writer is active.
		 */
		bool ResetDestination ();

		/*
			 * @brief Sets minimal allowed level for log messages
			 * @param level String with wanted minimal msg level
			 */
		void SetLogLevel (const std::string & level);

		/*
			 * @brief Sets log destination to logfile
			 * @param path Path to logfile
			 */
		void SendTo (const std::string & path);
		/// Leave the destination unchanged if the private file cannot be opened.
		[[nodiscard]] bool TrySendTo (const std::string & path);

		/*
			 * @brief Sets log destination to given output stream
			 * @param os Output stream
			 */
		void SendTo (std::shared_ptr<std::ostream> os);

		/*
			 * @brief Sets format for timestamps in log
			 * @param format String with timestamp format
			 */
		void SetTimeFormat (std::string format)
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			m_TimeFormat = std::move (format);
		};

#ifndef _WIN32
		/*
			 * @brief Sets log destination to syslog
			 * @param name Wanted program name
			 * @param facility Wanted log category
			 */
		void SendTo (const char * name, int facility);
#endif

		/*
		 * @brief Enqueue a formatted record and update the recent ring
		 *
		 * Text is truncated to LOG_QUEUE_MAX_TEXT bytes; the ring copy is
		 * limited to LOG_RECENT_TEXT_LIMIT bytes and bytes below 0x20
		 * (except TAB) are flattened. A full queue drops the record and
		 * increments GetDroppedCount() without blocking the producer.
		 * The synchronous test sink sees the record before enqueueing.
		 * The caller keeps the shared message; any router thread may
		 * call this.
		 */
		void Append (std::shared_ptr<i2p::log::LogMsg> &);

		/// Adopt a replacement only for the current direct file sink.
		/// Success means open. Only a completed write proves recovery.
		bool Reopen ();
		static constexpr uint64_t FileLimit = 64ULL * 1024 * 1024;
		/// Direct file state, independent of queue admission drops.
		const char * FileStatus () const
		{
			std::lock_guard<std::mutex> lock (m_LogMutex);
			if (m_Sink) return "delegated";
			if (m_Destination != eLogFile) return "inactive";
			return m_FileStatus;
		}

		/*
		 * Route processed records to an external sink (privilege-
		 * separated log worker) instead of the local destination. The
		 * writer skips local file writes for processed records and
		 * Reopen() refuses while a sink is set. The sink receives each
		 * record verbatim without timestamp or level prefix. Configure
		 * before Start().
		 */
		void SetSink (SinkFunction sink)
		{
			std::lock_guard<std::mutex> l (m_LogMutex);
			m_Sink = std::move (sink);
		}

		/*
		 * Route every record to @a sink synchronously, on the thread that
		 * called LogPrint(), in addition to the normal destination/queue.
		 *
		 * A test process that never calls Start() would otherwise keep
		 * its diagnostics only in the recent ring, so an assertion abort
		 * would leave nothing in the CI log. The test support translation
		 * unit installs a bounded stderr sink; the callback must not
		 * throw, must not call LogPrint() and must not retain the
		 * string_view. Passing an empty function removes it. Production
		 * code never installs one.
		 *
		 * @param sink Callback receiving the level, timestamp and
		 *        sanitized text, or empty to remove.
		 */
		void SetSynchronousSink (SinkFunction sink);

		/*
			 * @brief Copy up to @a max records with sequence greater than @a
			 *        after
			 * @note Thread-safe. Intended for the local TUI IPC service.
			 */
		std::vector<LogRecord> GetRecent (uint64_t after, size_t max) const;
		uint64_t GetDroppedCount () const { return m_QueuedDropped.load (std::memory_order_relaxed); };
		/// Count failed IPC submissions separately from queue overflow.
		void RecordWorkerDelivery (bool confirmed) noexcept
		{
			(confirmed ? m_WorkerConfirmed : m_WorkerUnconfirmed).fetch_add (1, std::memory_order_relaxed);
		}
		uint64_t WorkerConfirmed () const noexcept { return m_WorkerConfirmed.load (std::memory_order_relaxed); }
		uint64_t WorkerUnconfirmed () const noexcept { return m_WorkerUnconfirmed.load (std::memory_order_relaxed); }
		/// Last file slot acknowledged in this process, zero before delivery.
		unsigned WorkerSlot () const noexcept { return m_WorkerSlot.load (std::memory_order_relaxed); }
		void RecordWorkerSlot (unsigned slot) noexcept { m_WorkerSlot.store (slot, std::memory_order_relaxed); }
		void RecordWorkerDrop () noexcept { m_WorkerDropped.fetch_add (1, std::memory_order_relaxed); }
		/// Process lifetime total, retained across worker replacements.
		uint64_t GetWorkerDrops () const noexcept { return m_WorkerDropped.load (std::memory_order_relaxed); }
		/// Best-effort aggregate queue metrics without log operands.
		auto GetQueueHealth () const { return m_Queue.Health (); }
	};

	/*
	 * @struct LogMsg
	 * @brief Log message container
	 *
	 * We creating it somewhere with LogPrint(),
	 * then put in MsgQueue for later processing.
	 */
	struct LogMsg
	{
		std::time_t timestamp;
		std::string text; /**< message text as single string */
		LogLevel level; /**< message level */
		std::thread::id tid; /**< id of thread that generated message */

		LogMsg (LogLevel lvl, std::time_t ts, std::string && txt)
			: timestamp (ts)
			, text (std::move (txt))
			, level (lvl)
		{
		}
	};

	Log & Logger ();

	typedef std::function<void (const std::string &)> ThrowFunction;
	ThrowFunction GetThrowFunction ();
	void SetThrowFunction (ThrowFunction f);
} // log
} // i2p

inline bool CheckLogLevel (LogLevel level) noexcept
{
	return level <= i2p::log::Logger ().GetLogLevel ();
}

// Format Asio addresses without instantiating Asio's scope-ID
// formatter, which uses unsafe sprintf/strcat on POSIX platforms. These
// overloads are declared before the generic fold so existing LogPrint
// call sites use them.
inline void LogPrint (std::stringstream & s, const boost::asio::ip::address & value) noexcept
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::stringstream & s, const boost::asio::ip::address_v4 & value) noexcept
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::stringstream & s, const boost::asio::ip::address_v6 & value) noexcept
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::stringstream & s, const boost::asio::ip::tcp::endpoint & value) noexcept
{
	s << i2p::util::net::FormatEndpoint (value);
}

inline void LogPrint (std::stringstream & s, const boost::asio::ip::udp::endpoint & value) noexcept
{
	s << i2p::util::net::FormatEndpoint (value);
}

/* internal usage only -- folding args array to single string */
// Exclude Asio address/endpoint types so an rvalue/lvalue does not
// prefer this forwarding overload over the safe
// FormatAddress/FormatEndpoint overloads above (Boost's POSIX formatter
// uses sprintf/strcat for scope IDs).
template <typename TValue>
	requires (!std::is_same_v<std::remove_cvref_t<TValue>, boost::asio::ip::address>
		&& !std::is_same_v<std::remove_cvref_t<TValue>, boost::asio::ip::address_v4>
		&& !std::is_same_v<std::remove_cvref_t<TValue>, boost::asio::ip::address_v6>
		&& !std::is_same_v<std::remove_cvref_t<TValue>, boost::asio::ip::tcp::endpoint>
		&& !std::is_same_v<std::remove_cvref_t<TValue>, boost::asio::ip::udp::endpoint>)
void LogPrint (std::stringstream & s, TValue && arg) noexcept
{
	s << std::forward<TValue> (arg);
}

/*
 * @brief Create log message and send it to queue
 * @param level Message level (eLogError, eLogInfo, ...)
 * @param args Array of message parts
 *
 * The formatted text is a persistence boundary: it reaches a file,
 * syslog, the privilege-separated log worker and the TUI ring. Never
 * pass a password, private key, seed, token, PSK or a complete
 * credential-bearing operand; log only the operation and a non-secret
 * outcome. The log worker additionally redacts known secret labels and
 * control characters, which is a safety net for untrusted text, not a
 * licence to pass a secret.
 */
template <typename... TArgs> void LogPrint (LogLevel level, TArgs &&... args) noexcept
{
	if (!CheckLogLevel (level)) return;

	// fold message to single string
	std::stringstream ss;
	(LogPrint (ss, std::forward<TArgs> (args)), ...);
	auto msg = std::make_shared<i2p::log::LogMsg> (level, std::time (nullptr), std::move (ss).str ());
	msg->tid = std::this_thread::get_id ();
	i2p::log::Logger ().Append (msg);
}

/*
 * @brief Throw fatal error message with the list of arguments
 * @param args Array of message parts
 */
template <typename... TArgs> void ThrowFatal (TArgs &&... args) noexcept
{
	auto f = i2p::log::GetThrowFunction ();
	if (!f) return;
	// fold message to single string
	std::stringstream ss ("");
	(LogPrint (ss, std::forward<TArgs> (args)), ...);
	f (ss.str ());
}

enum class DiagnosticComponent : uint8_t
{
	NTCP2,
	SSU2,
	NetDb,
	Tunnel,
	Torrent,
	SAM,
	I2CP,
	Streaming
};

/// Only fixed producer events can be made more verbose at runtime.
/// Operand-bearing diagnostics always remain under the global level.
template <size_t N> void ComponentEvent (DiagnosticComponent component, LogLevel level, const char (&event)[N]) noexcept
{
	auto & logger = i2p::log::Logger ();
	const auto threshold = logger.Override (static_cast<size_t> (component)).first;
	if (level > threshold || logger.GetLogLevel () == eLogNone) return;
	try
	{
		auto msg = std::make_shared<i2p::log::LogMsg> (level, std::time (nullptr), std::string (event, N - 1));
		msg->tid = std::this_thread::get_id ();
		logger.Append (msg);
	}
	catch (...)
	{ /* Diagnostics cannot unwind the network executor. */
	}
}

#endif // LOG_H__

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

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <deque>
#include <string>
#include <string_view>
#include <iostream>
#include <fstream>
#include <sstream>
#include <streambuf>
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
		i2p::util::Queue<std::shared_ptr<LogMsg>, LOG_QUEUE_MAX_RECORDS> m_Queue;
		std::string m_TimeFormat;
		std::atomic<bool> m_IsRunning;
		std::unique_ptr<std::thread> m_Thread;
		// Serializes Start()/Stop() and lets Run() wait for Start() to
		// publish m_IsRunning only after the thread object exists.
		std::mutex m_LifecycleMutex;
		std::mutex m_StartMutex;
		// Stop closes admission under m_StartMutex before the drain.
		// An odd epoch is closed. A new even epoch accepts records
		// before the next Start without admitting delayed producers.
		std::atomic<uint64_t> m_AdmissionEpoch { 0 };
		// Reset before each worker is created; true until that run joins.
		bool m_StartRequested;
		std::condition_variable m_StartCondition;

		// Administrative snapshot ring. Append() is called from arbitrary
		// router threads, so it is protected by its own mutex and does not
		// depend on the logging thread making progress.
		mutable std::mutex m_RecentMutex;
		std::deque<LogRecord> m_Recent;
		uint64_t m_RecentSequence;
		std::atomic<uint64_t> m_LocalDropped { 0 };
		std::atomic<uint64_t> m_QueueDropped { 0 };
		std::atomic<unsigned> m_WorkerSlot { 0 };
		std::atomic<uint64_t> m_WorkerDropped { 0 };
		std::atomic<uint64_t> m_WorkerConfirmed { 0 }, m_WorkerUnconfirmed { 0 };

		// Guards destination, stream, path, time format and sink replacement.
		// Formatting and flushing copy the stream under the lock and perform
		// the blocking I/O after unlocking, so Reopen() on the signal thread
		// never waits for a slow disk write.
		mutable std::mutex m_LogMutex;
		const char * m_FileStatus = "pending";
		using SinkSnapshot = std::shared_ptr<const SinkFunction>;
		SinkSnapshot m_Sink;
		// Diagnostic duplicate of each record, invoked synchronously on
		// the logging thread before the record is queued. Test executables
		// install one so a failing assertion still leaves the product's
		// own diagnostics in the CI log; production never sets it. The
		// atomic flag keeps the production path from taking m_LogMutex for
		// every record just to discover an empty callback.
		SinkSnapshot m_SynchronousSink;
		std::atomic<bool> m_HasSynchronousSink { false };

	private:
		/* prevent making copies */
		Log (const Log &);
		const Log & operator= (const Log &);

		void Run ();
		void RecordLocalDrop () noexcept { m_LocalDropped.fetch_add (1, std::memory_order_relaxed); }
		void AppendSnapshot (const LogMsg * source, uint64_t epoch) noexcept;
		void Process (std::shared_ptr<LogMsg> msg) noexcept;
		void FlushStream () noexcept;
		bool InstallFileStream (const std::string & path, std::shared_ptr<std::ostream> stream,
			const std::shared_ptr<std::ostream> & expected);

		/// Bound the rendered timestamp and keep the prefix on one line.
		std::string TimeAsString (std::time_t ts);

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
		/// Drain admitted records and join the writer. Calls to Append
		/// overlapping shutdown may reach the recent ring but cannot
		/// publish late work to the next writer. Call from the owner.
		void Stop ();
		/*
		 * Restore stdout as the destination after a stopped logger's failed
		 * initialization attempt. Discard its pre-start queue and recent
		 * records without reusing sequence numbers. Returns false while
		 * the writer is active.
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
		/// Select a private file and retain its absolute path for
		/// reopen. Refuse while delegated. Preserve the prior sink on
		/// failure. Serialize setup with SetSink before starting.
		[[nodiscard]] bool TrySendTo (const std::string & path) noexcept;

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
		 * Redact known secret fields, replace unsafe controls and cap each
		 * record at LOG_QUEUE_MAX_TEXT bytes. The ring and synchronous
		 * sink share the shorter LOG_RECENT_TEXT_LIMIT. A full queue
		 * drops the record and increments GetDroppedCount().
		 * The synchronous test sink sees the record before enqueueing.
		 * The caller keeps the original message and must not mutate it
		 * during the call. The writer owns a separate snapshot.
		 */
		void Append (std::shared_ptr<i2p::log::LogMsg> &) noexcept;
		/// Capture admission before formatting an operand that might block.
		/// The caller checks the global or component level first.
		template <typename... TArgs> void AppendFormatted (LogLevel level, TArgs &&... args) noexcept;

		/// Adopt a replacement only for the current direct file sink.
		/// Success means open. Only a completed write proves recovery.
		bool Reopen () noexcept;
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
		 * Reopen() refuses while a sink is set. The sink receives the
		 * filtered snapshot without timestamp or level prefix. A failed
		 * delivery never falls back to local disk. The callback borrows
		 * the text during the call. It must not call Start or Stop.
		 * Configure before Start and release borrowed state after Stop.
		 */
		void SetSink (SinkFunction sink);

		/*
		 * Route every record to @a sink synchronously, on the thread that
		 * called LogPrint(), in addition to the normal destination/queue.
		 *
		 * A test process that never calls Start() would otherwise keep
		 * its diagnostics only in the recent ring, so an assertion abort
		 * would leave nothing in the CI log. The test support translation
		 * unit installs a bounded stderr sink; the callback must not
		 * throw, must not call LogPrint() and must not retain the
		 * string_view. Passing an empty function removes it for future
		 * snapshots. Concurrent callers may still hold the previous
		 * snapshot. Production code never installs one.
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
		/// Count local formatting, admission and delivery failures.
		uint64_t GetDroppedCount () const noexcept { return m_LocalDropped.load (std::memory_order_relaxed); }
		/// Subset of local drops caused by queue overflow.
		uint64_t GetQueueDrops () const noexcept { return m_QueueDropped.load (std::memory_order_relaxed); }
		/// Count failed IPC confirmations separately from local drops.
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
	 * Producers assemble the record with LogPrint. Append validates the
	 * level before publishing an independent snapshot to the writer.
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

	namespace detail
	{
		// Keep one extra byte to distinguish oversized input from a
		// record that fits exactly. Discard excess bytes during stream
		// insertion, before a large operand can grow the formatter.
		class MessageBuffer final : public std::streambuf
		{
		public:
			std::string Take () && { return std::move (m_Text); }

		protected:
			std::streamsize xsputn (const char * data, std::streamsize count) override
			{
				if (count <= 0) return 0;
				const auto room = static_cast<std::streamsize> (LOG_QUEUE_MAX_TEXT + 1 - m_Text.size ());
				if (room) m_Text.append (data, static_cast<size_t> ((std::min) (room, count)));
				return count;
			}

			int_type overflow (int_type ch) override
			{
				if (!traits_type::eq_int_type (ch, traits_type::eof ()) && m_Text.size () <= LOG_QUEUE_MAX_TEXT)
					m_Text.push_back (traits_type::to_char_type (ch));
				return traits_type::not_eof (ch);
			}

		private:
			std::string m_Text;
		};

		/// Apply the same policy to direct fatal messages and records.
		std::string FilterMessage (std::string_view text);
	}

	typedef std::function<void (const std::string &)> ThrowFunction;
	ThrowFunction GetThrowFunction ();
	void SetThrowFunction (ThrowFunction f);
} // log
} // i2p

inline bool CheckLogLevel (LogLevel level) noexcept
{
	try
	{
		return level <= i2p::log::Logger ().GetLogLevel ();
	}
	catch (...)
	{
		return false;
	}
}

// Format Asio addresses without instantiating Asio's scope-ID
// formatter, which uses unsafe sprintf/strcat on POSIX platforms. These
// overloads are declared before the generic fold so existing LogPrint
// call sites use them.
inline void LogPrint (std::ostream & s, const boost::asio::ip::address & value)
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::ostream & s, const boost::asio::ip::address_v4 & value)
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::ostream & s, const boost::asio::ip::address_v6 & value)
{
	s << i2p::util::net::FormatAddress (value);
}

inline void LogPrint (std::ostream & s, const boost::asio::ip::tcp::endpoint & value)
{
	s << i2p::util::net::FormatEndpoint (value);
}

inline void LogPrint (std::ostream & s, const boost::asio::ip::udp::endpoint & value)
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
void LogPrint (std::ostream & s, TValue && arg)
{
	s << std::forward<TValue> (arg);
}

namespace i2p::log::detail
{
	// Escalate failed insertions to the outer diagnostic boundary.
	// An incomplete message can be missing part of a field name.
	template <typename... TArgs> std::string FormatLogMessage (TArgs &&... args)
	{
		MessageBuffer buffer;
		std::ostream stream (&buffer);
		stream.exceptions (std::ios::failbit | std::ios::badbit);
		(LogPrint (stream, std::forward<TArgs> (args)), ...);
		// A user-defined inserter can change the exception mask.
		if (!stream) throw std::ios_base::failure ("incomplete diagnostic");
		return std::move (buffer).Take ();
	}
}

template <typename... TArgs> void i2p::log::Log::AppendFormatted (LogLevel level, TArgs &&... args) noexcept
{
	const auto epoch = m_AdmissionEpoch.load (std::memory_order_acquire);
	try
	{
		LogMsg source (level, std::time (nullptr), detail::FormatLogMessage (std::forward<TArgs> (args)...));
		source.tid = std::this_thread::get_id ();
		AppendSnapshot (&source, epoch);
	}
	catch (...)
	{
		RecordLocalDrop ();
	}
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
 * outcome. The logger and isolated worker independently redact known
 * fields. They cannot detect arbitrary secrets in free-form text.
 */
template <typename... TArgs> void LogPrint (LogLevel level, TArgs &&... args) noexcept
{
	if (!CheckLogLevel (level)) return;
	i2p::log::Logger ().AppendFormatted (level, std::forward<TArgs> (args)...);
}

/*
 * @brief Throw fatal error message with the list of arguments
 * @param args Array of message parts
 */
template <typename... TArgs> void ThrowFatal (TArgs &&... args) noexcept
{
	try
	{
		auto f = i2p::log::GetThrowFunction ();
		if (!f) return;
		f (i2p::log::detail::FilterMessage (i2p::log::detail::FormatLogMessage (std::forward<TArgs> (args)...)));
	}
	catch (...)
	{
		// A diagnostic failure cannot replace the original error.
	}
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
	try
	{
		auto & logger = i2p::log::Logger ();
		const auto threshold = logger.Override (static_cast<size_t> (component)).first;
		if (level > threshold || logger.GetLogLevel () == eLogNone) return;
		logger.AppendFormatted (level, std::string_view (event, N - 1));
	}
	catch (...)
	{ /* Diagnostics cannot unwind the network executor. */
	}
}

#endif // LOG_H__

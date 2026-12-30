/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LogWorker.
 *
 * Declares the parent-side LogSink and the isolated log-worker entry
 * point. The sink serializes bounded records and supports reattachment
 * after a restart, while the worker owns log-file or syslog output,
 * secret redaction, text sanitization and the sink byte budget.
 *
 */

#ifndef I2PD_PRIVSEP_LOG_WORKER_H__
#define I2PD_PRIVSEP_LOG_WORKER_H__

#include <chrono>
#include <cstdint>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "Channel.h"
#include "../libi2pd/LogText.h"

namespace i2p::privsep
{
/*
 * Appended to a log fragment that had to be cut at the text bound. The
 * marker lives inside the bound, so one sanitized record never exceeds
 * MAX_TEXT_SIZE.
 */
inline constexpr auto LOG_TRUNCATION_MARKER = i2p::log::text::Truncated;
/*
 * Replacement for the value of a sensitive
 * `&lt;key&gt;=&lt;value&gt;` pair. */
inline constexpr auto LOG_REDACTED_VALUE = i2p::log::text::Redacted;
/*
 * Bound on redactions per record; keeps the pass cheap for hostile
 * input. */
inline constexpr size_t MAX_LOG_REDACTIONS = i2p::log::text::MaxFields;

/*
 * Each file has a fixed byte budget. ConfigureRotatingLog permits
 * one switch to a pre-opened second file. The worker never truncates
 * or rewrites existing content.
 */
inline constexpr uint64_t MAX_LOG_SINK_BYTES = 64 * 1024 * 1024;
/// Bound each channel handshake, including probes before configuration.
inline constexpr auto LOG_CONFIGURATION_TIMEOUT = std::chrono::seconds (5);

/// LogRecord carries eLogNone through eLogDebug.
constexpr bool IsValidLogLevel (uint8_t level)
{
	return level <= 5;
}

/// A rotating pair needs room for the second file in the same path bound.
constexpr bool IsValidRotatingLog (bool useSyslog, std::string_view path)
{
	return !useSyslog && !path.empty () && path.size () <= MAX_PATH_SIZE - std::string_view (".next").size ();
}

/*
 * Whether one more record still fits the file-sink budget. Pure so the
 * bound can be tested without writing 64 MiB. The worker supplies the
 * current descriptor size.
 */
constexpr bool FitsLogSinkBudget (uint64_t currentBytes, uint64_t recordBytes, uint64_t cap = MAX_LOG_SINK_BYTES)
{
	return currentBytes <= cap && recordBytes <= cap - currentBytes;
}

/*
 * Parent-side log sink. The daemon uses proxy mode so that only the
 * log worker opens the file. Direct mode passes one open descriptor.
 * The sink object stays alive for the router lifetime so the logger's
 * sink callback never points at a replaced object. The in-process
 * restart monitor swaps the underlying channel with ReattachProxy().
 *
 * The delivery mutex serializes configuration, records and shutdown
 * even on a send-only channel. A concurrent Write drops its record
 * without waiting for IPC. The status mutex may nest inside delivery.
 * Release it before sending, receiving or opening files.
 */
class LogSink
{
public:
	explicit LogSink (Channel channel)
		: m_Channel (std::make_shared<Channel> (std::move (channel)))
	{
	}

	/*
	 * Send the one-time configuration and remember it for restarts.
	 *
	 * A real log file is opened here and transferred as one descriptor
	 * (`ConfigureLogFd`); a syslog sink has no file capability to hand over
	 * and uses the descriptor-free `ConfigureLog` frame. Isolated workers
	 * require syslog or a file path: their stdio is pinned to /dev/null, so
	 * a foreground/stdout sink is refused at startup and configuration.
	 */
	i2p::expected<void, std::string> Configure (bool useSyslog, std::string_view path, std::string_view tag);
	/*
	 * Configure the next process without opening the path locally. Used by
	 * the supervisor when the log worker itself owns the filesystem
	 * capability; the supervisor never opens the log file.
	 */
	i2p::expected<void, std::string> ConfigureProxy (
		bool useSyslog, std::string_view path, std::string_view tag, bool rotate = false);
	/*
	 * Attach a freshly spawned worker after re-sending the configuration.
	 *
	 * The replacement is proven before it is adopted: the old channel is
	 * closed only after the new one answered the configuration probe. A
	 * failed reattach closes the candidate and leaves the previous channel
	 * and its failed state untouched, so the caller may retry or accept
	 * the documented record drops; it never leaves two sinks attached.
	 */
	i2p::expected<void, std::string> Reattach (Channel channel);
	/*
	 * Reattach a proxy-owned worker without opening the log file
	 * locally. */
	i2p::expected<void, std::string> ReattachProxy (Channel channel);
	/// Returns the acknowledged file slot, 0 on loss or 3 for send-only.
	uint8_t Write (uint8_t level, std::time_t timestamp, std::string_view text);
	i2p::expected<void, std::string> Shutdown ();
	bool IsOpen () const;
	bool IsShutdown () const;
	/// All records rejected locally or lost during delivery.
	uint64_t DroppedCount () const;
	/*
	 * Documented alias of DroppedCount(); records this process
	 * discarded. */
	uint64_t GetDroppedCount () const { return DroppedCount (); }
	/*
	 * Drops attributed to worker unavailability by the client. A
	 * rotating sink also reports its delivery slot per record.
	 */
	uint64_t GetWorkerDroppedCount () const;

private:
	enum class Setup : uint8_t { Direct, Proxy, RotatingProxy };
	i2p::expected<void, std::string> ConfigureOnce (
		bool useSyslog, std::string_view path, std::string_view tag, Setup setup);
	i2p::expected<void, std::string> ReplaceChannel (Channel channel, bool proxy);
	/*
	 * Validate configuration before opening a file. Only a direct file
	 * sink may send ConfigureLogFd. Replacements retain the original
	 * setup and must answer the readiness probe before adoption. The
	 * configure send, probe and reply share one IPC deadline.
	 */
	i2p::expected<void, std::string> ConfigureChannel (
		Channel & channel, bool useSyslog, std::string_view path, std::string_view tag, Setup setup);
	i2p::expected<void, std::string> WaitForPong (
		Channel & channel, uint32_t expected, std::chrono::steady_clock::time_point deadline);
	void CountDroppedLocked (bool workerUnavailable);
	mutable std::mutex m_Mutex;
	// Published status. Hold m_Mutex for snapshots and replacement.
	std::shared_ptr<Channel> m_Channel;
	uint64_t m_Dropped = 0;
	uint64_t m_WorkerDropped = 0;
	bool m_Configured = false;
	bool m_Shutdown = false;
	// Configuration and request IDs are private to the delivery lock.
	std::mutex m_Delivery;
	uint32_t m_NextRequest = 0;
	bool m_Syslog = false;
	Setup m_Setup = Setup::Direct;
	std::string m_Path;
	std::string m_Tag;
};

/*
 * Entry point for the isolated log worker process.
 *
 * @param fd Channel descriptor adopted as descriptor 3; the worker
 * takes ownership and closes it on every exit path.
 * @return 0 only after a `Shutdown` frame flushed the sink. 1 is
 * returned for a role/sandbox failure, a peer uid that is not an
 * allowed parent, a malformed or out-of-order frame, an unusable log
 * descriptor and a write/flush error, so the parent's restart policy
 * sees a real failure instead of a silent stop.
 */
int RunLogWorker (int fd);

/*
 * Bound one log text fragment and neutralize anything that could forge
 * a physical line or drive a terminal. C0 controls other than tab, DEL
 * and C1 controls become spaces, as do bidi controls and line separators.
 * Invalid UTF-8 becomes '?'. Oversized text is cut at a scalar boundary
 * and marked with LOG_TRUNCATION_MARKER.
 */
std::string SanitizeLogText (std::string_view text);

/*
 * Replace the value of a `&lt;sensitive
 * key&gt;&lt;separator&gt;&lt;value&gt;` pair with LOG_REDACTED_VALUE.
 * LogText.h defines the key set shared with the router. Keys match
 * case-insensitively at an identifier boundary, with '=' or ':' as
 * separator. Authorization, Cookie, compound and unterminated quoted
 * values consume the tail. Quotes around a field name are optional.
 * A backslash escapes the next byte even without surrounding quotes.
 * After MAX_LOG_REDACTIONS the unexamined tail is replaced
 * with LOG_TRUNCATION_MARKER to avoid copying further secrets.
 */
std::string RedactLogSecrets (std::string_view text);
}

#endif

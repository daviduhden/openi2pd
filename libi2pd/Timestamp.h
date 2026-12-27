/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Timestamp.
 *
 * Declares epoch and monotonic clock accessors, UTC date formatting,
 * the router-wide clock offset and NTPTimeSync, which periodically
 * queries the configured NTP servers from a background thread.
 *
 */

#ifndef TIMESTAMP_H__
#define TIMESTAMP_H__

#include <array>
#include <memory>
#include <atomic>
#include <mutex>
#include <optional>
#include <span>
#include <inttypes.h>
#include <thread>
#include <vector>
#include <string>
#include <utility>
#include <boost/asio.hpp>
#include <boost/asio/steady_timer.hpp> // for boost 1.89

namespace i2p
{
namespace util
{
	/// Router time only. Local deadlines always use steady time.
	struct ClockStatus
	{
		int64_t appliedMs = 0, targetMs = 0;
		bool synchronized = false;
		/// Steady time of accepted system or peer consensus.
		/// Relative operator adjustments cannot refresh this.
		std::optional<uint64_t> consensusMs;

		/// Cover the default 72-hour NTP polling interval.
		constexpr bool HasRecentConsensus (uint64_t nowMs) const noexcept
		{
			return consensusMs && nowMs >= *consensusMs && nowMs - *consensusMs < 96 * 3600000ULL;
		}
	};

	/// Deterministic clock model. The caller serializes access and
	/// supplies Unix and steady timestamps in milliseconds.
	class ProtocolClock
	{
	public:
		static constexpr int64_t MaxSeconds = 3 * 24 * 3600;
		enum class Reference
		{
			System,
			Applied,
			Target
		};
		/// Allow one initial absolute NTP step before transport start.
		/// Live corrections slew by at most 1 ms per 25 ms.
		/// Refuse excessive offsets without replacing the target.
		bool Set (Reference reference, int64_t seconds, uint64_t wall, uint64_t steady);
		/// Permanently disable initial steps, including across restart.
		void Seal () { m_Sealed = true; }
		/// Apply elapsed progress. A system clock jump is external
		/// to this correction and receives no extra slew credit.
		uint64_t Read (uint64_t wall, uint64_t steady);
		/// Last observed values without advancing either clock.
		ClockStatus Status () const { return m_State; }

	private:
		ClockStatus m_State;
		uint64_t m_Wall = 0, m_Steady = 0, m_LastWall = 0, m_LastSteady = 0;
		bool m_Sealed = false;
	};

	/// Bounded presentation snapshot derived from ClockStatus.
	/// Unknown or unsynchronized state has synchronized=false and zero
	/// offsets. Offsets clamp to the ProtocolClock range and the
	/// monotonic consensus age saturates at MaxConsensusAgeSeconds.
	/// Never carries NTP servers, addresses or credentials.
	struct ClockDiagnostics
	{
		static constexpr int64_t MaxOffsetMs = ProtocolClock::MaxSeconds * 1000;
		static constexpr uint64_t MaxConsensusAgeSeconds = 96 * 3600;
		bool synchronized = false;
		int64_t appliedMs = 0, targetMs = 0;
		bool consensus = false;
		uint64_t consensusAgeSeconds = 0;
	};

	/// Convert a status sample to bounded display diagnostics.
	/// A future or absent consensus timestamp is unknown.
	ClockDiagnostics SnapshotClockDiagnostics (const ClockStatus & status, uint64_t nowMs);

	/// Thread-safe, process-wide cutoff before opening transports.
	void SealInitialClock ();
	/// Bounded diagnostic snapshot. Does not expose NTP servers.
	ClockStatus GetClockStatus ();
	/// Submit an agreed peer delta measured against applied time.
	/// Returns false when outside the live correction bounds.
	bool ObservePeerOffset (int64_t seconds);

	uint64_t GetMillisecondsSinceEpoch ();
	uint64_t GetSecondsSinceEpoch ();
	uint32_t GetMinutesSinceEpoch ();
	uint32_t GetHoursSinceEpoch ();

	uint64_t GetMonotonicMicroseconds ();
	uint64_t GetMonotonicMilliseconds ();
	uint64_t GetMonotonicSeconds ();

	void GetCurrentDate (char * date); // returns UTC date as YYYYMMDD string, 9 bytes
	void GetNextDayDate (char * date); // returns next UTC day as YYYYMMDD string, 9 bytes
	void GetDateString (
		uint64_t timestamp, char * date); // timestamp is seconds since epoch, returns date as YYYYMMDD string, 9 bytes
	/// Add a relative adjustment to the target, in seconds.
	/// Requests outside the live bounds are ignored.
	void AdjustTimeOffset (int64_t offset);

	/*
	 * SNTP request/reply validation.
	 *
	 * An unauthenticated UDP reply must never move the router clock on its
	 * own: the source endpoint, mode, version, leap indicator, stratum,
	 * root delay/dispersion and the echoed origin timestamp are all
	 * checked before the transmit timestamp is trusted.
	 */
	constexpr size_t NTP_PACKET_SIZE = 48;
	constexpr uint32_t NTP_UNIX_EPOCH_DELTA = 2208988800U; // 1900-01-01 .. 1970-01-01
	constexpr uint8_t NTP_MIN_VERSION = 3;
	constexpr uint8_t NTP_MAX_VERSION = 4;
	// Java NtpClient rejects absolute root delay/dispersion above one
	// second. The fields are signed 16.16 fixed-point values.
	constexpr uint32_t NTP_MAX_ROOT_DELAY_SECONDS = 1;
	constexpr uint32_t NTP_MAX_ROOT_DISPERSION_SECONDS = 1;
	constexpr int32_t NTP_MAX_ROOT_FIXED_ABS = 1 << 16;
	// An offset this small is applied from one validated reply.
	constexpr int64_t NTP_MAX_SINGLE_PACKET_OFFSET = 1; // seconds
	// A larger offset needs this many replies that agree within the
	// window.
	constexpr int64_t NTP_AGREEMENT_WINDOW = 2; // seconds
	constexpr size_t NTP_AGREEMENT_SAMPLES = 3;
	constexpr uint64_t NTP_AGREEMENT_SAMPLE_LIFETIME = 300; // seconds

	// Encodes the client transmit timestamp (seconds since 1900, 32-bit
	// fraction).
	uint64_t MakeNTPTransmitTimestamp (uint64_t unixSeconds, uint32_t fraction);
	// Fills a 48-byte client request (LI 0, VN 3, mode 3, origin in
	// transmit).
	void BuildNTPRequest (std::span<uint8_t> packet, uint64_t transmitTimestamp);

	enum class NTPReplyError
	{
		None = 0,
		Size,
		Mode,
		Version,
		Leap,
		Stratum,
		RootDelay,
		RootDispersion,
		Origin,
		TransmitTime,
		ReceiveTime
	};

	/// Parsed server timestamps from an NTP reply (NTP 64-bit format).
	struct NTPReplyTimestamps
	{
		uint64_t originate = 0;
		uint64_t receive = 0;
		uint64_t transmit = 0;
	};

	// Validates one reply and extracts the server transmit time as Unix
	// seconds. The legacy overload discards the server receive timestamp.
	NTPReplyError ValidateNTPReply (std::span<const uint8_t> packet, uint64_t expectedOrigin, uint32_t & serverSeconds);
	NTPReplyError ValidateNTPReply (std::span<const uint8_t> packet, uint64_t expectedOrigin, uint32_t & serverSeconds,
		NTPReplyTimestamps & timestamps);
	// RFC 4330/2030 offset in milliseconds:
	// ((T2 - T1) + (T3 - T4)) / 2 where T1/T4 are local Unix milliseconds
	// at request transmission and reply reception and T2/T3 are the server
	// receive/transmit NTP timestamps. Uses a wrap-safe era conversion
	// relative to T4 and rejects impossible values by returning 0.
	std::optional<int64_t> ComputeNTPOffsetMilliseconds (
		uint64_t clientSendUnixMs, uint64_t serverReceiveNtp, uint64_t serverTransmitNtp, uint64_t clientReceiveUnixMs);

	/*
	 * Agreement threshold for clock offsets. Small offsets are returned
	 * from a single sample; a larger jump requires NTP_AGREEMENT_SAMPLES
	 * samples whose spread is inside NTP_AGREEMENT_WINDOW. Samples older
	 * than NTP_AGREEMENT_SAMPLE_LIFETIME are discarded, and a split
	 * window retains only its newest sample for the next attempt.
	 */
	class NTPOffsetAgreement
	{
	public:
		void Reset ();
		std::optional<int64_t> Add (int64_t offsetSeconds, uint64_t nowSeconds);
		size_t GetSampleCount () const { return m_Count; }

	private:
		struct Sample
		{
			int64_t offset;
			uint64_t at;
		};

		std::array<Sample, NTP_AGREEMENT_SAMPLES> m_Samples { };
		size_t m_Count { 0 };
	};

	class NTPTimeSync
	{
	public:
		NTPTimeSync ();
		~NTPTimeSync ();

		void Start ();
		void Stop ();

	private:
		friend struct NTPTimeSyncTestAccess;

		void Run ();
		void Sync ();

	private:
		std::atomic<bool> m_IsRunning;
		std::mutex m_LifecycleMutex;
		std::unique_ptr<std::thread> m_Thread;
		boost::asio::io_context m_Service;
		boost::asio::steady_timer m_Timer;
		int m_SyncInterval = 1;
		std::vector<std::string> m_NTPServersList;
		// Samples collected within one sync cycle; reset before each cycle.
		NTPOffsetAgreement m_Agreement;
	};
}
}

#endif

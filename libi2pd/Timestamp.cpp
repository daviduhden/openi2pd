/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Timestamp.
 *
 * Implements wall-clock and monotonic time accessors, offset-adjusted
 * UTC date formatting, and the NTP client loop that resolves the
 * configured servers and updates the shared offset atomically.
 *
 */

#include <time.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <inttypes.h>
#include <string.h>
#include <chrono>
#include <limits>
#include <future>
#include <span>
#include <utility>
#include <boost/asio.hpp>
#include <boost/algorithm/string.hpp>
#include "Config.h"
#include "Log.h"
#include "Random.h"
#include "RouterContext.h"
#include "I2PEndian.h"
#include "Timestamp.h"
#include "util.h"

namespace i2p
{
namespace util
{
	static uint64_t GetLocalMillisecondsSinceEpoch ()
	{
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds> (
			std::chrono::system_clock::now ().time_since_epoch ())
							.count ();
		return ms > 0 ? static_cast<uint64_t> (ms) : 0;
	}

	static uint64_t GetLocalSecondsSinceEpoch ()
	{
		return GetLocalMillisecondsSinceEpoch () / 1000;
	}

	// Terminal lock. Never call a logger, provider or service here.
	static std::mutex g_ClockMutex;
	static ProtocolClock g_Clock;
	// Avoid serializing packet timestamps once the offset settles.
	constexpr int64_t SLEWING = std::numeric_limits<int64_t>::min ();
	static std::atomic<int64_t> g_StableOffset { 0 };

	static void PublishOffsetLocked ()
	{
		const auto state = g_Clock.Status ();
		g_StableOffset.store (state.appliedMs == state.targetMs ? state.appliedMs : SLEWING, std::memory_order_release);
	}

	static uint64_t ShiftEpoch (uint64_t wall, int64_t correction)
	{
		if (correction < 0)
		{
			const auto adjustment = static_cast<uint64_t> (-correction);
			return wall > adjustment ? wall - adjustment : 0;
		}
		const auto offset = static_cast<uint64_t> (correction);
		const auto maximum = std::numeric_limits<uint64_t>::max ();
		return wall > maximum - offset ? maximum : wall + offset;
	}

	uint64_t ProtocolClock::Read (uint64_t wall, uint64_t steady)
	{
		// Stable or discontinuous samples reset the slew baseline;
		// otherwise move the applied offset at most 1 ms per 25 ms of
		// both wall and steady progress, so a wall-clock jump cannot
		// earn slew credit beyond steady progress.
		const auto gap = uint64_t { 150000 };
		if (wall < m_LastWall || steady < m_LastSteady || wall - m_LastWall >= gap || steady - m_LastSteady >= gap
			|| m_State.appliedMs == m_State.targetMs)
		{
			m_Wall = wall;
			m_Steady = steady;
		}
		else
		{
			// A correction must not consume time twice or move the
			// result backward when only the steady tick advanced.
			const auto steps = std::min (std::min (wall - m_Wall, steady - m_Steady) / 25, wall - m_LastWall);
			const auto delta = m_State.targetMs - m_State.appliedMs;
			const auto limit = static_cast<int64_t> (steps);
			m_State.appliedMs += std::clamp (delta, -limit, limit);
			m_Wall += steps * 25;
			m_Steady += steps * 25;
		}
		m_LastWall = wall;
		m_LastSteady = steady;
		return ShiftEpoch (wall, m_State.appliedMs);
	}

	bool ProtocolClock::Set (Reference reference, int64_t seconds, uint64_t wall, uint64_t steady)
	{
		constexpr int64_t maximum = MaxSeconds;
		if (seconds < -maximum || seconds > maximum) return false;
		Read (wall, steady);
		const bool initial = reference == Reference::System && !m_Sealed && !m_State.synchronized;
		const auto base = reference == Reference::System ? 0
			: reference == Reference::Applied			 ? m_State.appliedMs
														 : m_State.targetMs;
		const auto target = base + seconds * 1000;
		const auto delta = target - m_State.appliedMs;
		if (target < -maximum * 1000 || target > maximum * 1000 || (!initial && (delta < -600000 || delta > 600000)))
			return false;
		if (initial) m_State.appliedMs = target;
		m_State.targetMs = target;
		m_State.synchronized = true;
		if (reference != Reference::Target) m_State.consensusMs = steady;
		return true;
	}

	static bool SubmitOffset (ProtocolClock::Reference reference, int64_t seconds)
	{
		std::lock_guard lock (g_ClockMutex);
		const bool accepted
			= g_Clock.Set (reference, seconds, GetLocalMillisecondsSinceEpoch (), GetMonotonicMilliseconds ());
		PublishOffsetLocked ();
		return accepted;
	}

	void SealInitialClock ()
	{
		std::lock_guard lock (g_ClockMutex);
		g_Clock.Seal ();
	}

	bool ObservePeerOffset (int64_t seconds)
	{
		return SubmitOffset (ProtocolClock::Reference::Applied, seconds);
	}

	ClockDiagnostics SnapshotClockDiagnostics (const ClockStatus & status, uint64_t nowMs)
	{
		ClockDiagnostics result;
		if (!status.synchronized) return result;
		result.synchronized = true;
		result.appliedMs = std::clamp (status.appliedMs, -ClockDiagnostics::MaxOffsetMs, ClockDiagnostics::MaxOffsetMs);
		result.targetMs = std::clamp (status.targetMs, -ClockDiagnostics::MaxOffsetMs, ClockDiagnostics::MaxOffsetMs);
		if (status.consensusMs && nowMs >= *status.consensusMs)
		{
			result.consensus = true;
			result.consensusAgeSeconds
				= std::min<uint64_t> ((nowMs - *status.consensusMs) / 1000, ClockDiagnostics::MaxConsensusAgeSeconds);
		}
		return result;
	}

	ClockStatus GetClockStatus ()
	{
		std::lock_guard lock (g_ClockMutex);
		g_Clock.Read (GetLocalMillisecondsSinceEpoch (), GetMonotonicMilliseconds ());
		PublishOffsetLocked ();
		return g_Clock.Status ();
	}

	uint64_t MakeNTPTransmitTimestamp (uint64_t unixSeconds, uint32_t fraction)
	{
		return ((unixSeconds + NTP_UNIX_EPOCH_DELTA) << 32) | static_cast<uint64_t> (fraction);
	}

	void BuildNTPRequest (std::span<uint8_t> packet, uint64_t transmitTimestamp)
	{
		if (packet.size () < NTP_PACKET_SIZE) return;
		std::fill (packet.begin (), packet.begin () + NTP_PACKET_SIZE, static_cast<uint8_t> (0));
		// LI 0 (no warning), VN 3 (RFC 4330), mode 3 (client).
		packet[0] = static_cast<uint8_t> ((0 << 6) | (NTP_MIN_VERSION << 3) | 3);
		htobe64buf (packet.data () + 40, transmitTimestamp);
	}

	namespace
	{
		bool NtpTimestampToUnixMilliseconds (uint64_t timestamp, int64_t referenceUnixMs, int64_t & result)
		{
			const uint64_t ntpSeconds = timestamp >> 32;
			const uint64_t fraction = timestamp & 0xFFFFFFFFULL;
			const uint64_t unixSeconds = ntpSeconds >= NTP_UNIX_EPOCH_DELTA
				? ntpSeconds - NTP_UNIX_EPOCH_DELTA
				: ntpSeconds + (uint64_t { 1 } << 32) - NTP_UNIX_EPOCH_DELTA;
			const uint64_t fractionMs = (fraction * 1000ULL + (uint64_t { 1 } << 31)) >> 32;
			// Keep the result near the local reference so a 32-bit second
			// wrap at 2036 selects the correct era for every field.
			int64_t ms = static_cast<int64_t> (unixSeconds * 1000ULL + fractionMs);
			constexpr int64_t wrapMs = (int64_t { 1 } << 32) * 1000;
			constexpr int64_t halfWrapMs = (int64_t { 1 } << 31) * 1000;
			while (ms - referenceUnixMs > halfWrapMs) ms -= wrapMs;
			while (referenceUnixMs - ms > halfWrapMs) ms += wrapMs;
			if (ms < 0) return false;
			result = ms;
			return true;
		}
	}

	NTPReplyError ValidateNTPReply (std::span<const uint8_t> packet, uint64_t expectedOrigin,
		uint32_t & serverSeconds, NTPReplyTimestamps & timestamps)
	{
		serverSeconds = 0;
		timestamps = { };
		if (packet.size () < NTP_PACKET_SIZE) return NTPReplyError::Size;
		const auto leap = static_cast<uint8_t> ((packet[0] >> 6) & 0x03);
		const auto version = static_cast<uint8_t> ((packet[0] >> 3) & 0x07);
		const auto mode = static_cast<uint8_t> (packet[0] & 0x07);
		if (mode != 4) return NTPReplyError::Mode; // server reply, never a request
		if (version < NTP_MIN_VERSION || version > NTP_MAX_VERSION) return NTPReplyError::Version;
		// Leap 3 means the server itself is unsynchronized: the reply carries
		// no authoritative time and must not be applied.
		if (leap > 2) return NTPReplyError::Leap;
		// Stratum 0 is a kiss-o'-death or unspecified clock; 16..255 is
		// reserved or unsynchronized.
		if (packet[1] == 0 || packet[1] > 15) return NTPReplyError::Stratum;
		const int32_t rootDelay = static_cast<int32_t> (bufbe32toh (packet.data () + 4));
		if (rootDelay > NTP_MAX_ROOT_FIXED_ABS || rootDelay < -NTP_MAX_ROOT_FIXED_ABS)
			return NTPReplyError::RootDelay;
		const int32_t rootDispersion = static_cast<int32_t> (bufbe32toh (packet.data () + 8));
		if (rootDispersion > NTP_MAX_ROOT_FIXED_ABS || rootDispersion < -NTP_MAX_ROOT_FIXED_ABS)
			return NTPReplyError::RootDispersion;
		// The origin field must echo the transmit timestamp of our request,
		// so an off-path or delayed reply is not accepted as an answer to it.
		const uint64_t origin = bufbe64toh (packet.data () + 24);
		if (origin != expectedOrigin) return NTPReplyError::Origin;
		const uint64_t receive = bufbe64toh (packet.data () + 32);
		const uint64_t transmit = bufbe64toh (packet.data () + 40);
		if ((transmit >> 32) == 0) return NTPReplyError::TransmitTime;
		if ((receive >> 32) == 0) return NTPReplyError::ReceiveTime;
		// The server receive time is normally not later than its transmit
		// time; tolerate a small step but reject clearly inconsistent replies.
		const int32_t receiveDeltaSeconds = static_cast<int32_t> (
			static_cast<uint32_t> (receive >> 32) - static_cast<uint32_t> (transmit >> 32));
		if (receiveDeltaSeconds > 2)
			return NTPReplyError::ReceiveTime;
		const uint64_t ntpSeconds = transmit >> 32;
		// NTP counts from 1900 in a 32-bit second field: values below the
		// Unix epoch delta belong to era 1 (after 2036).
		const uint64_t unixSeconds = ntpSeconds >= NTP_UNIX_EPOCH_DELTA
			? ntpSeconds - NTP_UNIX_EPOCH_DELTA
			: ntpSeconds + (uint64_t { 1 } << 32) - NTP_UNIX_EPOCH_DELTA;
		if (unixSeconds > 0xFFFFFFFFULL) return NTPReplyError::TransmitTime;
		timestamps = { origin, receive, transmit };
		serverSeconds = static_cast<uint32_t> (unixSeconds);
		return NTPReplyError::None;
	}

	NTPReplyError ValidateNTPReply (std::span<const uint8_t> packet, uint64_t expectedOrigin, uint32_t & serverSeconds)
	{
		NTPReplyTimestamps timestamps;
		return ValidateNTPReply (packet, expectedOrigin, serverSeconds, timestamps);
	}

	std::optional<int64_t> ComputeNTPOffsetMilliseconds (uint64_t clientSendUnixMs,
		uint64_t serverReceiveNtp, uint64_t serverTransmitNtp, uint64_t clientReceiveUnixMs)
	{
		int64_t receiveMs = 0, transmitMs = 0;
		const int64_t reference = static_cast<int64_t> (clientReceiveUnixMs);
		if (!NtpTimestampToUnixMilliseconds (serverReceiveNtp, reference, receiveMs)
			|| !NtpTimestampToUnixMilliseconds (serverTransmitNtp, reference, transmitMs))
			return std::nullopt;
		const int64_t t1 = static_cast<int64_t> (clientSendUnixMs);
		const int64_t t4 = reference;
		const int64_t first = receiveMs - t1;
		const int64_t second = transmitMs - t4;
		const int64_t limitMs = ProtocolClock::MaxSeconds * 1000;
		if (first < -limitMs || first > limitMs || second < -limitMs || second > limitMs)
			return std::nullopt;
		return (first + second) / 2;
	}

	void NTPOffsetAgreement::Reset ()
	{
		m_Samples = { };
		m_Count = 0;
	}

	std::optional<int64_t> NTPOffsetAgreement::Add (int64_t offsetSeconds, uint64_t nowSeconds)
	{
		// Refuse impossible samples before signed sum and spread.
		if (offsetSeconds < -ProtocolClock::MaxSeconds || offsetSeconds > ProtocolClock::MaxSeconds)
			return std::nullopt;
		if (offsetSeconds <= NTP_MAX_SINGLE_PACKET_OFFSET && offsetSeconds >= -NTP_MAX_SINGLE_PACKET_OFFSET)
			return offsetSeconds;
		// Drop expired samples: they cannot corroborate a current offset.
		size_t kept = 0;
		for (size_t i = 0; i < m_Count; ++i)
		{
			if (nowSeconds > m_Samples[i].at && nowSeconds - m_Samples[i].at > NTP_AGREEMENT_SAMPLE_LIFETIME) continue;
			m_Samples[kept++] = m_Samples[i];
		}
		m_Count = kept;
		if (m_Count < m_Samples.size ()) m_Samples[m_Count++] = { offsetSeconds, nowSeconds };
		if (m_Count < NTP_AGREEMENT_SAMPLES) return std::nullopt;
		int64_t lowest = m_Samples[0].offset;
		int64_t highest = m_Samples[0].offset;
		int64_t sum = 0;
		for (size_t i = 0; i < m_Count; ++i)
		{
			lowest = std::min (lowest, m_Samples[i].offset);
			highest = std::max (highest, m_Samples[i].offset);
			sum += m_Samples[i].offset;
		}
		if (highest - lowest > NTP_AGREEMENT_WINDOW)
		{
			// Keep collecting samples but never apply a split window:
			// discard the disagreeing set and retain only the newest
			// sample so an old outlier cannot pin or poison the next
			// decision.
			m_Samples[0] = m_Samples[m_Count - 1];
			m_Count = 1;
			return std::nullopt;
		}
		// Apply the mean of the agreeing samples (rounded towards zero).
		return sum / static_cast<int64_t> (m_Count);
	}

	// Returns true when an offset was applied to the shared clock.
	static bool SyncTimeWithNTP (
		const std::string & address, const std::atomic<bool> & isRunning, NTPOffsetAgreement & agreement)
	{
		LogPrint (eLogInfo, "Timestamp: NTP request to ", address);
		boost::asio::io_context service;
		boost::system::error_code ec;
		auto endpoints = boost::asio::ip::udp::resolver (service).resolve (address, "ntp", ec);
		if (!ec)
		{
			bool found = false;
			boost::asio::ip::udp::endpoint ep;
			for (const auto & it : endpoints)
			{
				ep = it;
				if (!ep.address ().is_unspecified ())
				{
					if (ep.address ().is_v4 ())
					{
						if (i2p::context.SupportsV4 ()) found = true;
					}
					else if (ep.address ().is_v6 ())
					{
						if (i2p::util::net::IsYggdrasilAddress (ep.address ()))
						{
							if (i2p::context.SupportsMesh ()) found = true;
						}
						else if (i2p::context.SupportsV6 ())
							found = true;
					}
				}
				if (found) break;
			}
			if (!found)
			{
				LogPrint (eLogError, "Timestamp: can't find compatible address for ", address);
				return false;
			}

			boost::asio::ip::udp::socket socket (service);
			socket.open (ep.protocol (), ec);
			if (!ec)
			{
				std::array<uint8_t, NTP_PACKET_SIZE> request { };
				// Keep a random fraction in the echoed origin timestamp as an
				// unpredictable nonce, while measuring T1 from the actual
				// local send time so the offset formula is not biased.
				const uint64_t sendLocalMs = GetLocalMillisecondsSinceEpoch ();
				const uint64_t transmit
					= MakeNTPTransmitTimestamp (sendLocalMs / 1000, i2p::crypto::RandomUInt32 ());
				BuildNTPRequest (request, transmit);
				std::array<uint8_t, NTP_PACKET_SIZE> buf { };
				size_t len = 0;
				uint64_t receiveLocalMs = 0;
				boost::asio::ip::udp::endpoint sender;
				try
				{
					socket.send_to (boost::asio::buffer (request), ep);
					// Poll in short slices so Stop() is not delayed by the full
					// ten-second NTP timeout. 100 * 100 ms == 10 s.
					int i = 0;
					while (!socket.available () && i < 100 && isRunning.load (std::memory_order_relaxed))
					{
						std::this_thread::sleep_for (std::chrono::milliseconds (100));
						i++;
					}
					if (isRunning.load (std::memory_order_relaxed) && socket.available ())
					{
						len = socket.receive_from (boost::asio::buffer (buf), sender);
						receiveLocalMs = GetLocalMillisecondsSinceEpoch ();
						// The reply must come from the server this request was
						// sent to; receive_from() rewrites its endpoint argument.
						if (sender.address () != ep.address () || sender.port () != ep.port ())
						{
							LogPrint (eLogWarning, "Timestamp: Ignoring an NTP reply from an unexpected source");
							return false;
						}
					}
				}
				catch (std::exception & e)
				{
					LogPrint (eLogError, "Timestamp: NTP error: ", e.what ());
				}
				if (len)
				{
					uint32_t serverSeconds = 0;
					NTPReplyTimestamps timestamps;
					const auto validation = ValidateNTPReply (
						std::span<const uint8_t> (buf.data (), len), transmit, serverSeconds, timestamps);
					if (validation != NTPReplyError::None)
					{
						LogPrint (eLogWarning, "Timestamp: Ignoring an invalid NTP reply (reason ",
							static_cast<int> (validation), ")");
						return false;
					}
					const auto offsetMs = ComputeNTPOffsetMilliseconds (
						sendLocalMs, timestamps.receive, timestamps.transmit, receiveLocalMs);
					if (!offsetMs)
					{
						LogPrint (eLogWarning, "Timestamp: Ignoring an NTP reply with an invalid offset");
						return false;
					}
					const int64_t offset = *offsetMs >= 0 ? (*offsetMs + 500) / 1000 : (*offsetMs - 500) / 1000;
					const auto agreed = agreement.Add (offset, GetMonotonicSeconds ());
					if (!agreed)
					{
						LogPrint (
							eLogInfo, "Timestamp: NTP reply from ", address, " not applied; waiting for agreement");
						return false;
					}
					// The clock is never moved from a single unauthenticated
					// packet when the difference is large.
					if (!SubmitOffset (ProtocolClock::Reference::System, *agreed)) return false;
					LogPrint (eLogInfo, "Timestamp: Accepted NTP correction");
					return true;
				}
			}
			else
				LogPrint (eLogError, "Timestamp: Couldn't open UDP socket");
		}
		else
			LogPrint (eLogError, "Timestamp: Couldn't resolve address ", address);
		return false;
	}

	NTPTimeSync::NTPTimeSync ()
		: m_IsRunning (false)
		, m_Timer (m_Service)
	{
		i2p::config::GetOption ("nettime.ntpsyncinterval", m_SyncInterval);
		std::string ntpservers;
		i2p::config::GetOption ("nettime.ntpservers", ntpservers);
		boost::split (m_NTPServersList, ntpservers, boost::is_any_of (","), boost::token_compress_on);
	}

	NTPTimeSync::~NTPTimeSync ()
	{
		Stop ();
	}

	void NTPTimeSync::Start ()
	{
		std::lock_guard<std::mutex> l (m_LifecycleMutex);
		bool expected = false;
		if (!m_IsRunning.compare_exchange_strong (expected, true))
		{
			LogPrint (eLogDebug, "Timestamp: NTP time sync already running");
			return; // no-op if already running
		}
		if (m_NTPServersList.empty ())
		{
			m_IsRunning.store (false, std::memory_order_relaxed);
			LogPrint (eLogWarning, "Timestamp: No NTP server found");
			return;
		}
		// A previous Stop() left the io_context stopped. Restart it before
		// posting work or starting a new thread.
		m_Service.restart ();
		try
		{
			// Publish initial work before run() can observe an empty queue.
			// A stopped empty context does not resume when work is posted.
			boost::asio::post (m_Service, std::bind (&NTPTimeSync::Sync, this));
			m_Thread = std::make_unique<std::thread> (std::bind (&NTPTimeSync::Run, this));
		}
		catch (...)
		{
			m_IsRunning.store (false, std::memory_order_relaxed);
			// No thread was created. Consume the queued initial Sync while
			// stopped authority makes it inert; a retry must not run it.
			m_Service.poll ();
			m_Service.stop ();
			throw;
		}
		LogPrint (eLogInfo, "Timestamp: NTP time sync starting");
	}

	void NTPTimeSync::Stop ()
	{
		std::lock_guard<std::mutex> l (m_LifecycleMutex);
		const bool wasRunning = m_IsRunning.exchange (false, std::memory_order_relaxed);
		if (!wasRunning && !m_Thread) return;
		LogPrint (eLogInfo, "Timestamp: NTP time sync stopping");
		// Cancel the timer on its own io_context. Cross-thread cancel() is
		// not used: the handler and the timer belong to that executor.
		boost::asio::post (m_Service, [this] () { m_Timer.cancel (); });
		// Also stop the service so Run() returns even if the cancellation
		// handler cannot be dispatched first.
		m_Service.stop ();
		if (m_Thread)
		{
			if (m_Thread->joinable ()) m_Thread->join ();
			m_Thread.reset ();
		}
		// Fallback: no handler can run now, so cancelling the pending wait
		// here cannot race. This prevents a stale one-hour wait from firing
		// after a later Start().
		m_Timer.cancel ();
		// stop() does not discard queued handlers. Drain after join while
		// running authority is false so a later Start cannot revive an old
		// Sync or cancellation and create duplicate timer chains.
		m_Service.restart ();
		m_Service.poll ();
		m_Service.stop ();
	}

	void NTPTimeSync::Run ()
	{
		i2p::util::SetThreadName ("Timesync");

		while (m_IsRunning.load (std::memory_order_relaxed))
		{
			try
			{
				m_Service.run ();
				// Normal exhaustion is terminal; only a thrown handler may
				// re-enter run(). Repeating run() on a stopped context spins.
				break;
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "Timestamp: NTP time sync exception: ", ex.what ());
			}
		}
	}

	void NTPTimeSync::Sync ()
	{
		if (!m_IsRunning.load (std::memory_order_relaxed)) return;
		if (m_NTPServersList.size () > 0)
		{
			// A large correction needs several independent replies that agree.
			// Query a random, distinct subset and stop as soon as a reply has
			// been applied, so one cycle never re-uses one server's answer.
			m_Agreement.Reset ();
			const size_t attempts = std::min (m_NTPServersList.size (), NTP_AGREEMENT_SAMPLES);
			const size_t start = m_NTPServersList.size () > 1
				? i2p::crypto::RandomBelow (static_cast<uint32_t> (m_NTPServersList.size ()))
				: 0;
			for (size_t i = 0; i < attempts && m_IsRunning.load (std::memory_order_relaxed); ++i)
			{
				const auto & server = m_NTPServersList[(start + i) % m_NTPServersList.size ()];
				if (SyncTimeWithNTP (server, m_IsRunning, m_Agreement)) break;
			}
		}
		else
			m_IsRunning.store (false, std::memory_order_relaxed);

		if (m_IsRunning.load (std::memory_order_relaxed))
		{
			m_Timer.expires_after (std::chrono::hours (m_SyncInterval));
			m_Timer.async_wait (
				[this] (const boost::system::error_code & ecode)
				{
					if (ecode != boost::asio::error::operation_aborted) Sync ();
				});
		}
	}

	uint64_t GetMillisecondsSinceEpoch ()
	{
		const auto correction = g_StableOffset.load (std::memory_order_acquire);
		if (correction != SLEWING)
		{
			const auto wall = GetLocalMillisecondsSinceEpoch ();
			if (correction == g_StableOffset.load (std::memory_order_acquire)) return ShiftEpoch (wall, correction);
		}
		std::lock_guard lock (g_ClockMutex);
		const auto result = g_Clock.Read (GetLocalMillisecondsSinceEpoch (), GetMonotonicMilliseconds ());
		PublishOffsetLocked ();
		return result;
	}

	uint64_t GetSecondsSinceEpoch ()
	{
		return GetMillisecondsSinceEpoch () / 1000;
	}

	uint32_t GetMinutesSinceEpoch ()
	{
		// Epoch minutes fit uint32_t until well beyond the protocol lifetime.
		return static_cast<uint32_t> (GetMillisecondsSinceEpoch () / 60000);
	}

	uint32_t GetHoursSinceEpoch ()
	{
		return static_cast<uint32_t> (GetMillisecondsSinceEpoch () / 3600000);
	}

	uint64_t GetMonotonicMicroseconds ()
	{
		return std::chrono::duration_cast<std::chrono::microseconds> (
			std::chrono::steady_clock::now ().time_since_epoch ())
			.count ();
	}

	uint64_t GetMonotonicMilliseconds ()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds> (
			std::chrono::steady_clock::now ().time_since_epoch ())
			.count ();
	}

	uint64_t GetMonotonicSeconds ()
	{
		return std::chrono::duration_cast<std::chrono::seconds> (std::chrono::steady_clock::now ().time_since_epoch ())
			.count ();
	}

	void GetCurrentDate (char * date)
	{
		GetDateString (GetSecondsSinceEpoch (), date);
	}

	void GetNextDayDate (char * date)
	{
		GetDateString (GetSecondsSinceEpoch () + 24 * 60 * 60, date);
	}

	void GetDateString (uint64_t timestamp, char * date)
	{
		using clock = std::chrono::system_clock;
		auto t = clock::to_time_t (clock::time_point (std::chrono::seconds (timestamp)));
		struct tm tm;
#ifdef _WIN32
		if (gmtime_s (&tm, &t) != 0)
		{
			date[0] = 0;
			return;
		}
#else
		if (!gmtime_r (&t, &tm))
		{
			date[0] = 0;
			return;
		}
#endif
		int year = tm.tm_year + 1900;
		if (year < 0 || year > 9999) year = 0;
		date[0] = static_cast<char> ('0' + year / 1000);
		date[1] = static_cast<char> ('0' + (year / 100) % 10);
		date[2] = static_cast<char> ('0' + (year / 10) % 10);
		date[3] = static_cast<char> ('0' + year % 10);
		date[4] = static_cast<char> ('0' + (tm.tm_mon + 1) / 10);
		date[5] = static_cast<char> ('0' + (tm.tm_mon + 1) % 10);
		date[6] = static_cast<char> ('0' + tm.tm_mday / 10);
		date[7] = static_cast<char> ('0' + tm.tm_mday % 10);
		date[8] = 0;
	}

	void AdjustTimeOffset (int64_t offset)
	{
		SubmitOffset (ProtocolClock::Reference::Target, offset);
	}
}
}

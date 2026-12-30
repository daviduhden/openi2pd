/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Profiling.
 *
 * Implements peer profiles that record tunnel participation, decline,
 * non-reply and usage history and derive bad, unreachable and useful
 * classifications. Profiles are loaded from and saved to per-peer INI
 * files in hashed storage through asynchronous persistence, with
 * expiry-based cleanup.
 *
 */

#include <chrono>
#include <ctime>
#include <unordered_map>
#include <list>
#include <thread>
#include <random>
#include <sstream>
#include <charconv>
#include <system_error>
#include <limits>
#include <span>
#include <string_view>
#include <vector>
#include <stdexcept>
#include <iomanip>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/ini_parser.hpp>
#include "Base.h"
#include "FS.h"
#include "Log.h"
#include "Modern.h"
#include "Timestamp.h"
#include "util.h"
#include "NetDb.hpp"
#include "Tunnel.h"
#include "Profiling.h"
#include "Blocklist.h"
#include "PersistentStorage.h"

namespace i2p
{
namespace data
{
	// The runtime is constructed before each NetDb completes construction.
	// Its destructor therefore runs after NetDb::Stop(), regardless of
	// translation-unit initialization order. Save and Load take
	// the profile I/O lock before the storage lock. Neither the
	// profile state lock nor the map lock spans filesystem I/O.
	struct ProfilingRuntime
	{
		i2p::fs::HashedStorage storage { "peerProfiles", "p", "profile-", "txt" };
		std::mutex storageMutex;
		bool storageInitialized = false;
		std::string storagePlace;
		std::mutex rngMutex;
		std::mt19937 rng { i2p::util::GetRngSeed () };
		std::mutex profilesMutex;
		std::unordered_map<IdentHash, std::shared_ptr<RouterProfile>> profiles;
		std::mutex loadObserverMutex;
		std::function<void (const IdentHash &)> loadObserver;
		// The callback queue is destroyed before the cache and storage.
		// NetDb has already quiesced producers and discarded or applied it.
		std::mutex postponedMutex;
		std::list<std::pair<IdentHash, std::function<void (std::shared_ptr<RouterProfile>)>>> postponed;
	};

	static ProfilingRuntime & GetProfilingRuntime ()
	{
		static ProfilingRuntime runtime;
		return runtime;
	}

	namespace
	{
		uint32_t SaturatingAdd32 (uint32_t left, uint32_t right) noexcept
		{
			if (left >= std::numeric_limits<uint32_t>::max () - right) return std::numeric_limits<uint32_t>::max ();
			return left + right;
		}

		// Rotate a two-bucket 24-hour accumulator forward to nowMs.
		// Elapsed time under one bucket stays in the current bucket;
		// exactly one busy bucket becomes previous; two or more drop
		// both. A backwards wall-clock step never moves buckets
		// backwards or duplicates events.
		void RotateLookupBuckets (uint64_t nowMs, uint64_t & start, uint32_t & currentFailures,
			uint32_t & currentEvents, uint32_t & previousFailures, uint32_t & previousEvents) noexcept
		{
			if (!start || nowMs < start) return;
			const uint64_t elapsed = nowMs - start;
			if (elapsed < PEER_PROFILE_LOOKUP_BUCKET_MS) return;
			const uint64_t buckets = elapsed / PEER_PROFILE_LOOKUP_BUCKET_MS;
			if (buckets == 1)
			{
				previousFailures = currentFailures;
				previousEvents = currentEvents;
				currentFailures = 0;
				currentEvents = 0;
				start += PEER_PROFILE_LOOKUP_BUCKET_MS;
			}
			else
			{
				previousFailures = 0;
				previousEvents = 0;
				currentFailures = 0;
				currentEvents = 0;
				// buckets * bucketMs <= elapsed, so this cannot overflow.
				start += buckets * PEER_PROFILE_LOOKUP_BUCKET_MS;
			}
		}

		// Strict unsigned decimal parser for scalar INI fields. Missing
		// keys leave `value` unchanged and return true; present keys must
		// be non-empty ASCII digits within maxValue.
		bool ParseBoundedUnsigned (const boost::property_tree::ptree & pt, const char * key, uint64_t maxValue,
			uint64_t & value, bool & present)
		{
			present = false;
			const auto text = pt.get_optional<std::string> (key);
			if (!text) return true;
			present = true;
			if (text->empty () || text->size () > 20) return false;
			for (const char ch : *text)
				if (ch < '0' || ch > '9') return false;
			uint64_t parsed = 0;
			const auto [end, ec] = std::from_chars (text->data (), text->data () + text->size (), parsed);
			if (ec != std::errc () || end != text->data () + text->size () || parsed > maxValue) return false;
			value = parsed;
			return true;
		}
	}

	void PrepareProfilesRuntime ()
	{
		(void)GetProfilingRuntime ();
	}

	RouterProfile::RouterProfile ()
		: m_IsUpdated (false)
		, m_LastDeclineTime (0)
		, m_LastUnreachableTime (0)
		, m_LastUpdateTime (i2p::util::GetSecondsSinceEpoch ())
		, m_LastAccessTime (0)
		, m_LastPersistTime (0)
		, m_FirstHeardAtMs (i2p::util::GetMillisecondsSinceEpoch ())
		, m_LookupBucketInitialized (false)
		, m_LookupBucketStartMs (0)
		, m_LookupFailures (0)
		, m_LookupEvents (0)
		, m_PreviousLookupFailures (0)
		, m_PreviousLookupEvents (0)
		, m_NumTunnelsAgreed (0)
		, m_NumTunnelsDeclined (0)
		, m_NumTunnelsNonReplied (0)
		, m_NumTimesTaken (0)
		, m_NumTimesRejected (0)
		, m_HasConnected (false)
		, m_IsDuplicated (false)
	{
	}

	void RouterProfile::UpdateTime ()
	{
		m_LastUpdateTime = i2p::util::GetSecondsSinceEpoch ();
		m_IsUpdated = true;
	}

	bool RouterProfile::Save (const IdentHash & identHash)
	{
		std::lock_guard ioLock (m_IoMutex);
		uint64_t lastUpdateTime = 0;
		uint64_t lastUnreachableTime = 0;
		uint32_t numTunnelsAgreed = 0;
		uint32_t numTunnelsDeclined = 0;
		float numTunnelsNonReplied = 0;
		uint32_t numTimesTaken = 0;
		uint32_t numTimesRejected = 0;
		bool hasConnected = false;
		bool isDuplicated = false;
		uint64_t firstHeardAtMs = 0;
		uint64_t lookupBucketStartMs = 0;
		uint32_t lookupFailures = 0;
		uint32_t lookupEvents = 0;
		uint32_t previousLookupFailures = 0;
		uint32_t previousLookupEvents = 0;
		{
			std::lock_guard lock (m_Mutex);
			if (m_PersistenceBlocked) return false;
			lastUpdateTime = m_LastUpdateTime;
			lastUnreachableTime = m_LastUnreachableTime;
			numTunnelsAgreed = m_NumTunnelsAgreed;
			numTunnelsDeclined = m_NumTunnelsDeclined;
			numTunnelsNonReplied = m_NumTunnelsNonReplied;
			numTimesTaken = m_NumTimesTaken;
			numTimesRejected = m_NumTimesRejected;
			hasConnected = m_HasConnected;
			isDuplicated = m_IsDuplicated;
			firstHeardAtMs = m_FirstHeardAtMs;
			lookupBucketStartMs = m_LookupBucketStartMs;
			lookupFailures = m_LookupFailures;
			lookupEvents = m_LookupEvents;
			previousLookupFailures = m_PreviousLookupFailures;
			previousLookupEvents = m_PreviousLookupEvents;
		}
		// fill sections
		boost::property_tree::ptree participation;
		participation.put (PEER_PROFILE_PARTICIPATION_AGREED, numTunnelsAgreed);
		participation.put (PEER_PROFILE_PARTICIPATION_DECLINED, numTunnelsDeclined);
		participation.put (PEER_PROFILE_PARTICIPATION_NON_REPLIED, numTunnelsNonReplied);
		boost::property_tree::ptree usage;
		usage.put (PEER_PROFILE_USAGE_TAKEN, numTimesTaken);
		usage.put (PEER_PROFILE_USAGE_REJECTED, numTimesRejected);
		usage.put (PEER_PROFILE_USAGE_CONNECTED, hasConnected);
		if (isDuplicated) usage.put (PEER_PROFILE_USAGE_DUPLICATED, true);
		// fill property tree
		boost::property_tree::ptree pt;
		pt.put (PEER_PROFILE_LAST_UPDATE_TIMESTAMP, lastUpdateTime);
		if (lastUnreachableTime) pt.put (PEER_PROFILE_LAST_UNREACHABLE_TIME, lastUnreachableTime);
		if (firstHeardAtMs) pt.put (PEER_PROFILE_FIRST_HEARD_AT_MS, firstHeardAtMs);
		pt.put (PEER_PROFILE_LOOKUP_BUCKET_START_MS, lookupBucketStartMs);
		pt.put (PEER_PROFILE_LOOKUP_FAILURES, lookupFailures);
		pt.put (PEER_PROFILE_LOOKUP_EVENTS, lookupEvents);
		pt.put (PEER_PROFILE_PREVIOUS_LOOKUP_FAILURES, previousLookupFailures);
		pt.put (PEER_PROFILE_PREVIOUS_LOOKUP_EVENTS, previousLookupEvents);
		pt.put_child (PEER_PROFILE_SECTION_PARTICIPATION, participation);
		pt.put_child (PEER_PROFILE_SECTION_USAGE, usage);

		// save to file
		try
		{
			std::ostringstream serialized;
			serialized.imbue (std::locale::classic ());
			boost::property_tree::write_ini (serialized, pt);
			if (!serialized) return false;
			std::lock_guard storageLock (GetProfilingRuntime ().storageMutex);
			if (!GetProfilingRuntime ().storageInitialized)
			{
				LogPrint (eLogError, "Profiling: Storage is not initialized; refusing profile write");
				return false;
			}
			// Direct artifact writes resolve the process data root.
			// It must still match the immutable profile authority.
			const auto & root = i2p::fs::GetDataDir ();
			if (!RequiresArtifactStorage () && root != GetProfilingRuntime ().storagePlace
				&& std::filesystem::weakly_canonical (root).string () != GetProfilingRuntime ().storagePlace)
				return false;
			// An uncertain outcome keeps this snapshot due for retry.
			const auto ident = identHash.ToBase64 ();
			const auto text = serialized.str ();
			const std::span<const uint8_t> bytes (reinterpret_cast<const uint8_t *> (text.data ()), text.size ());
			if (!i2p::data::WriteArtifact (i2p::data::StorageArtifact::PeerProfile, ident, bytes)) return false;
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Profiling: Failed to save profile");
			return false;
		}
		return true;
	}

	void RouterProfile::Load (const IdentHash & identHash)
	{
		std::lock_guard ioLock (m_IoMutex);
		{
			// A fresh in-memory profile is still useful for routing
			// when its on-disk history could not be established.
			std::lock_guard lock (m_Mutex);
			m_PersistenceBlocked = true;
		}
		const auto ident = identHash.ToBase64 ();
		boost::property_tree::ptree pt;

		try
		{
			std::lock_guard storageLock (GetProfilingRuntime ().storageMutex);
			if (!GetProfilingRuntime ().storageInitialized)
			{
				LogPrint (eLogWarning, "Profiling: Storage is not initialized; skipping profile load");
				return;
			}
			// Parse one bounded snapshot under the same storage guard as
			// replacement and expiry. Never retry a refused worker read on disk.
			std::string bytes (PROFILE_CACHE_LIMIT, '\0');
			const bool delegated = RequiresArtifactStorage ();
			const auto size = delegated
				? ReadDelegatedInput (std::string (PROFILE_CACHE_INPUT) + ident, bytes)
				: i2p::fs::ReadCacheFile (GetProfilingRuntime ().storage.Path (ident),
					std::span<uint8_t> (reinterpret_cast<uint8_t *> (bytes.data ()), bytes.size ()));
			if (!size || delegated != RequiresArtifactStorage () || (delegated && !*size))
			{
				LogPrint (eLogWarning, "Profiling: Profile file unavailable");
				return;
			}
			bytes.resize (*size);
			// Only the worker can synthesize its absence marker.
			if (delegated ? bytes == PROFILE_CACHE_ABSENT : bytes.empty ())
			{
				std::lock_guard lock (m_Mutex);
				m_PersistenceBlocked = false;
				return;
			}
			if (bytes.find ('\0') != bytes.npos) return;
			std::istringstream input (std::move (bytes));
			input.imbue (std::locale::classic ());
			boost::property_tree::read_ini (input, pt);
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Profiling: Failed to read profile");
			return;
		}

		uint64_t lastUpdateTime = 0;
		uint64_t lastUnreachableTime = 0;
		uint32_t numTunnelsAgreed = 0;
		uint32_t numTunnelsDeclined = 0;
		float numTunnelsNonReplied = 0;
		uint32_t numTimesTaken = 0;
		uint32_t numTimesRejected = 0;
		bool hasConnected = false;
		bool isDuplicated = false;
		uint64_t firstHeardFromDisk = 0;
		uint64_t lookupBucketStartMs = 0;
		uint32_t lookupFailures = 0;
		uint32_t lookupEvents = 0;
		uint32_t previousLookupFailures = 0;
		uint32_t previousLookupEvents = 0;
		bool profileExpired = false;
		bool lookupBucketInitialized = false;
		try
		{
			bool timestampPresent = false;
			if (!ParseBoundedUnsigned (pt, PEER_PROFILE_LAST_UPDATE_TIMESTAMP, std::numeric_limits<uint64_t>::max (),
					lastUpdateTime, timestampPresent))
				return;
			if (!timestampPresent || !lastUpdateTime)
			{
				// Legacy profiles used local time.
				std::istringstream ss (pt.get (PEER_PROFILE_LAST_UPDATE_TIME, ""));
				ss.imbue (std::locale::classic ());
				std::tm t { };
				if (!(ss >> std::get_time (&t, "%Y-%b-%d %H:%M:%S"))) return;
				ss >> std::ws;
				if (!ss.eof ()) return;
				const auto seconds = std::mktime (&t);
				if (seconds <= 0) return;
				lastUpdateTime = static_cast<uint64_t> (seconds);
			}
			const auto now = i2p::util::GetSecondsSinceEpoch ();
			if (lastUpdateTime <= now && now - lastUpdateTime < PEER_PROFILE_EXPIRATION_TIMEOUT)
			{
				lastUnreachableTime = pt.get (PEER_PROFILE_LAST_UNREACHABLE_TIME, 0);
				try
				{
					// read participations
					auto participations = pt.get_child (PEER_PROFILE_SECTION_PARTICIPATION);
					numTunnelsAgreed = participations.get (PEER_PROFILE_PARTICIPATION_AGREED, 0);
					numTunnelsDeclined = participations.get (PEER_PROFILE_PARTICIPATION_DECLINED, 0);
					numTunnelsNonReplied = participations.get (PEER_PROFILE_PARTICIPATION_NON_REPLIED, 0.0f);
				}
				catch (boost::property_tree::ptree_bad_path &)
				{
					LogPrint (eLogWarning, "Profiling: Missing section ", PEER_PROFILE_SECTION_PARTICIPATION);
				}
				try
				{
					// read usage
					auto usage = pt.get_child (PEER_PROFILE_SECTION_USAGE);
					numTimesTaken = usage.get (PEER_PROFILE_USAGE_TAKEN, 0);
					numTimesRejected = usage.get (PEER_PROFILE_USAGE_REJECTED, 0);
					hasConnected = usage.get (PEER_PROFILE_USAGE_CONNECTED, false);
					isDuplicated = usage.get (PEER_PROFILE_USAGE_DUPLICATED, false);
				}
				catch (boost::property_tree::ptree_bad_path &)
				{
					LogPrint (eLogWarning, "Profiling: Missing section ", PEER_PROFILE_SECTION_USAGE);
				}
			}
			else
			{
				lastUpdateTime = i2p::util::GetSecondsSinceEpoch ();
				lastUnreachableTime = 0;
				numTunnelsAgreed = 0;
				numTunnelsDeclined = 0;
				numTunnelsNonReplied = 0;
				numTimesTaken = 0;
				numTimesRejected = 0;
				hasConnected = false;
				isDuplicated = false;
				profileExpired = true;
			}

			// Parse the scalar Sybil inputs even when the profile is
			// expired: first-heard is a lifetime fact and still affects
			// the two-day analyzer window. Malformed values are ignored
			// rather than trusted; absent fields keep safe defaults.
			bool present = false;
			uint64_t parsed = 0;
			if (ParseBoundedUnsigned (
					pt, PEER_PROFILE_FIRST_HEARD_AT_MS, std::numeric_limits<uint64_t>::max (), parsed, present)
				&& present && parsed)
				firstHeardFromDisk = parsed;

			uint64_t bucketStart = 0;
			uint64_t currentFailures = 0, currentEvents = 0;
			uint64_t priorFailures = 0, priorEvents = 0;
			bool startPresent = false;
			const bool valid = ParseBoundedUnsigned (pt, PEER_PROFILE_LOOKUP_BUCKET_START_MS,
								   std::numeric_limits<uint64_t>::max (), bucketStart, startPresent)
				&& ParseBoundedUnsigned (
					pt, PEER_PROFILE_LOOKUP_FAILURES, std::numeric_limits<uint32_t>::max (), currentFailures, present)
				&& ParseBoundedUnsigned (
					pt, PEER_PROFILE_LOOKUP_EVENTS, std::numeric_limits<uint32_t>::max (), currentEvents, present)
				&& ParseBoundedUnsigned (pt, PEER_PROFILE_PREVIOUS_LOOKUP_FAILURES,
					std::numeric_limits<uint32_t>::max (), priorFailures, present)
				&& ParseBoundedUnsigned (pt, PEER_PROFILE_PREVIOUS_LOOKUP_EVENTS, std::numeric_limits<uint32_t>::max (),
					priorEvents, present);
			if (valid && startPresent && bucketStart && !profileExpired && currentFailures <= currentEvents
				&& priorFailures <= priorEvents)
			{
				lookupBucketInitialized = true;
				lookupBucketStartMs = bucketStart;
				lookupFailures = static_cast<uint32_t> (currentFailures);
				lookupEvents = static_cast<uint32_t> (currentEvents);
				previousLookupFailures = static_cast<uint32_t> (priorFailures);
				previousLookupEvents = static_cast<uint32_t> (priorEvents);
			}
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Profiling: Could not parse profile fields");
			return;
		}

		{
			std::lock_guard lock (m_Mutex);
			if (m_IsUpdated) return;
			m_PersistenceBlocked = false;
			m_LastDeclineTime = 0;
			m_LastUnreachableTime = lastUnreachableTime;
			m_LastUpdateTime = lastUpdateTime;
			m_LastAccessTime = 0;
			m_LastPersistTime = 0;
			m_IsUpdated = false;
			// Never move first-heard forward: only accept an older
			// persisted timestamp over the construction-time value.
			if (firstHeardFromDisk && (!m_FirstHeardAtMs || firstHeardFromDisk < m_FirstHeardAtMs))
				m_FirstHeardAtMs = firstHeardFromDisk;
			m_LookupBucketInitialized = lookupBucketInitialized;
			m_LookupBucketStartMs = lookupBucketStartMs;
			m_LookupFailures = lookupFailures;
			m_LookupEvents = lookupEvents;
			m_PreviousLookupFailures = previousLookupFailures;
			m_PreviousLookupEvents = previousLookupEvents;
			m_NumTunnelsAgreed = numTunnelsAgreed;
			m_NumTunnelsDeclined = numTunnelsDeclined;
			m_NumTunnelsNonReplied = numTunnelsNonReplied;
			m_NumTimesTaken = numTimesTaken;
			m_NumTimesRejected = numTimesRejected;
			m_HasConnected = hasConnected;
			m_IsDuplicated = isDuplicated;
			m_LastEndpoint = { };
		}
	}

	void TunnelPerformance::Signal::Add (uint32_t sample, uint64_t now)
	{
		if (count && now < last) return;
		if (!Fresh (now)) count = 0;
		mean = count ? (3 * mean + sample + 2) / 4 : sample;
		count = std::min (count + 1U, 8U);
		last = now;
	}

	void TunnelPerformance::Build (bool accepted, uint64_t now)
	{
		m_Build.Add (accepted ? 100 : 0, now);
	}

	void TunnelPerformance::Path (uint32_t latencyMs, uint32_t cellsPerSecond, uint64_t now)
	{
		if (latencyMs) m_Latency.Add (std::min (latencyMs, 15000U), now);
		if (cellsPerSecond) m_Rate.Add (std::min (cellsPerSecond, 4096U), now);
	}

	TunnelPerformance::Tier TunnelPerformance::Snapshot (uint64_t now) const
	{
		if (now / Epoch == m_Epoch) return m_Tier;
		m_Epoch = now / Epoch;
		// A path observation cannot by itself promote a router.
		// Idle tunnels carry no negative throughput evidence.
		if (!m_Build.Fresh (now) || m_Build.count < 2) return m_Tier = Tier::Unknown;
		const bool timed = m_Latency.Fresh (now) && m_Latency.count >= 2;
		if (m_Build.mean < 50 || (timed && m_Latency.mean > 500)) return m_Tier = Tier::Slow;
		if (m_Build.mean < 75) return m_Tier = Tier::Unknown;
		if (m_Rate.Fresh (now) && m_Rate.count >= 2 && m_Rate.mean >= 32 && (!timed || m_Latency.mean <= 250))
			return m_Tier = Tier::Fast;
		return m_Tier = Tier::Reliable;
	}

	void RouterProfile::ObserveTunnel (uint32_t latencyMs, uint32_t cellsPerSecond, uint64_t now)
	{
		std::lock_guard lock (m_Mutex);
		m_Performance.Path (latencyMs, cellsPerSecond, now);
	}

	TunnelPerformance::Tier RouterProfile::Performance (uint64_t now) const
	{
		std::lock_guard lock (m_Mutex);
		return m_Performance.Snapshot (now);
	}

	void RouterProfile::RotateLookupBucketsLocked (uint64_t nowMs)
	{
		if (!m_LookupBucketInitialized || !m_LookupBucketStartMs)
		{
			// First observation establishes the current 24-hour bucket.
			m_LookupBucketInitialized = true;
			m_LookupBucketStartMs = nowMs;
			m_LookupFailures = m_LookupEvents = 0;
			m_PreviousLookupFailures = m_PreviousLookupEvents = 0;
			return;
		}
		RotateLookupBuckets (nowMs, m_LookupBucketStartMs, m_LookupFailures, m_LookupEvents, m_PreviousLookupFailures,
			m_PreviousLookupEvents);
	}

	void RouterProfile::RecordLookupOutcomeLocked (uint64_t nowMs, bool failure)
	{
		RotateLookupBucketsLocked (nowMs);
		// Keep failures <= events even when one counter reaches the
		// saturation ceiling: a full event bucket stops accepting new
		// outcomes rather than widening the ratio.
		if (m_LookupEvents < std::numeric_limits<uint32_t>::max ())
		{
			++m_LookupEvents;
			if (failure && m_LookupFailures < std::numeric_limits<uint32_t>::max ()) ++m_LookupFailures;
		}
		UpdateTime ();
	}

	void RouterProfile::RecordLookupSuccess (uint64_t nowMs)
	{
		std::lock_guard lock (m_Mutex);
		RecordLookupOutcomeLocked (nowMs, false);
	}

	void RouterProfile::RecordLookupFailure (uint64_t nowMs)
	{
		std::lock_guard lock (m_Mutex);
		RecordLookupOutcomeLocked (nowMs, true);
	}

	RouterProfile::SybilSnapshot RouterProfile::Snapshot (uint64_t nowMs) const
	{
		std::lock_guard lock (m_Mutex);
		SybilSnapshot result;
		result.firstHeardAtMs = m_FirstHeardAtMs;
		uint64_t start = m_LookupBucketStartMs;
		uint32_t currentFailures = m_LookupFailures;
		uint32_t currentEvents = m_LookupEvents;
		uint32_t previousFailures = m_PreviousLookupFailures;
		uint32_t previousEvents = m_PreviousLookupEvents;
		if (m_LookupBucketInitialized)
		{
			RotateLookupBuckets (nowMs, start, currentFailures, currentEvents, previousFailures, previousEvents);
			result.lookupFailures = SaturatingAdd32 (currentFailures, previousFailures);
			result.lookupEvents = SaturatingAdd32 (currentEvents, previousEvents);
		}
		return result;
	}

	void RouterProfile::TunnelBuildResponse (uint8_t ret)
	{
		std::lock_guard lock (m_Mutex);
		m_Performance.Build (!ret, i2p::util::GetMonotonicSeconds ());
		UpdateTime ();
		if (ret > 0)
		{
			m_NumTunnelsDeclined++;
			m_LastDeclineTime = i2p::util::GetSecondsSinceEpoch ();
		}
		else
		{
			m_NumTunnelsAgreed++;
			m_LastDeclineTime = 0;
		}
	}

	void RouterProfile::TunnelNonReplied (int tunnelLength)
	{
		if (!tunnelLength) return;
		std::lock_guard lock (m_Mutex);
		if (tunnelLength == 1)
			m_NumTunnelsNonReplied++;
		else
			m_NumTunnelsNonReplied += 1.0f / tunnelLength;
		UpdateTime ();
		if (m_NumTunnelsNonReplied > m_NumTunnelsAgreed + m_NumTunnelsDeclined && m_NumTunnelsNonReplied > 3)
		{
			m_LastDeclineTime = i2p::util::GetSecondsSinceEpoch ();
		}
	}

	void RouterProfile::Unreachable (bool unreachable)
	{
		std::lock_guard lock (m_Mutex);
		m_LastUnreachableTime = unreachable ? i2p::util::GetSecondsSinceEpoch () : 0;
		UpdateTime ();
	}

	void RouterProfile::Connected ()
	{
		std::lock_guard lock (m_Mutex);
		m_HasConnected = true;
		UpdateTime ();
	}

	void RouterProfile::Duplicated ()
	{
		std::lock_guard lock (m_Mutex);
		m_IsDuplicated = true;
	}

	bool RouterProfile::IsDeclinedRecentlyLocked (uint64_t ts)
	{
		if (!m_LastDeclineTime) return false;
		if (ts > m_LastDeclineTime + PEER_PROFILE_DECLINED_RECENTLY_INTERVAL
			|| ts + PEER_PROFILE_DECLINED_RECENTLY_INTERVAL < m_LastDeclineTime)
			m_LastDeclineTime = 0;
		return (bool)m_LastDeclineTime;
	}

	RouterProfile::Facts RouterProfile::Inspect (uint64_t now) const
	{
		std::lock_guard lock (m_Mutex);
		const auto recent = [now] (uint64_t then, uint64_t window)
		{ return then && (now > then ? now - then : then - now) <= window; };
		return { true, recent (m_LastUnreachableTime, PEER_PROFILE_UNREACHABLE_INTERVAL), m_IsDuplicated,
			recent (m_LastDeclineTime, PEER_PROFILE_DECLINED_RECENTLY_INTERVAL), m_HasConnected, m_NumTunnelsAgreed,
			m_NumTunnelsDeclined };
	}

	RouterProfile::Facts InspectProfile (const IdentHash & hash)
	{
		std::shared_ptr<RouterProfile> profile;
		{
			auto & runtime = GetProfilingRuntime ();
			std::lock_guard lock (runtime.profilesMutex);
			const auto it = runtime.profiles.find (hash);
			if (it == runtime.profiles.end ()) return { };
			profile = it->second;
		}
		return profile->Inspect (i2p::util::GetSecondsSinceEpoch ());
	}

	bool RouterProfile::IsBad ()
	{
		uint32_t randomValues[3];
		{
			std::lock_guard lock (GetProfilingRuntime ().rngMutex);
			for (auto & value : randomValues) value = GetProfilingRuntime ().rng ();
		}
		const auto successRate = i2p::tunnel::tunnels.GetPreciseTunnelCreationSuccessRate ();
		std::lock_guard lock (m_Mutex);
		const auto ts = i2p::util::GetSecondsSinceEpoch ();
		using Reason = SelectionDecisions::Profile;
		auto reject = [] (Reason reason)
		{
			SelectionDecisions::Record (reason);
			return true;
		};
		if (IsUnreachableLocked (ts)) return reject (Reason::Unreachable);
		if (m_IsDuplicated) return reject (Reason::Duplicate);
		if (IsDeclinedRecentlyLocked (ts)) return reject (Reason::Declined);
		bool checkIsKnown = successRate < (randomValues[0] % 100);
		if (checkIsKnown)
		{
			if (!m_NumTunnelsAgreed && !m_NumTunnelsDeclined) return reject (Reason::Unproven);
		}
		bool isBad = false;
		auto total = m_NumTunnelsAgreed + m_NumTunnelsDeclined;
		if (total)
			isBad = m_NumTunnelsAgreed < randomValues[1] % total;
		else if ((int)m_NumTunnelsNonReplied)
			isBad = randomValues[2] % (int)m_NumTunnelsNonReplied;
		if (isBad)
			m_NumTimesRejected++;
		else
			m_NumTimesTaken++;
		SelectionDecisions::Record (isBad ? (total ? Reason::Ratio : Reason::Timeout) : Reason::Accepted);
		return isBad;
	}

	bool RouterProfile::IsUnreachable ()
	{
		std::lock_guard lock (m_Mutex);
		return IsUnreachableLocked (i2p::util::GetSecondsSinceEpoch ());
	}

	bool RouterProfile::IsUnreachableLocked (uint64_t ts)
	{
		if (!m_LastUnreachableTime) return false;
		if (ts > m_LastUnreachableTime + PEER_PROFILE_UNREACHABLE_INTERVAL
			|| ts + PEER_PROFILE_UNREACHABLE_INTERVAL < m_LastUnreachableTime)
			m_LastUnreachableTime = 0;
		return (bool)m_LastUnreachableTime;
	}

	bool RouterProfile::IsUseful () const
	{
		std::lock_guard lock (m_Mutex);
		return IsRealLocked () || m_NumTunnelsNonReplied >= PEER_PROFILE_USEFUL_THRESHOLD;
	}

	bool RouterProfile::IsReal () const
	{
		std::lock_guard lock (m_Mutex);
		return IsRealLocked ();
	}

	bool RouterProfile::IsRealLocked () const
	{
		return m_HasConnected || m_NumTunnelsAgreed > 0 || m_NumTunnelsDeclined > 0;
	}

	uint64_t RouterProfile::GetLastUpdateTime () const
	{
		std::lock_guard lock (m_Mutex);
		return m_LastUpdateTime;
	}

	bool RouterProfile::IsUpdated () const
	{
		std::lock_guard lock (m_Mutex);
		return m_IsUpdated;
	}

	void RouterProfile::SetUpdated (bool updated)
	{
		std::lock_guard lock (m_Mutex);
		m_IsUpdated = updated;
	}

	bool RouterProfile::MarkPersistenceDue (uint64_t ts)
	{
		std::lock_guard lock (m_Mutex);
		if (m_PersistenceBlocked || !m_IsUpdated || ts <= m_LastPersistTime + PEER_PROFILE_PERSIST_INTERVAL)
			return false;
		m_LastPersistTime = ts;
		m_IsUpdated = false;
		return true;
	}

	void RouterProfile::MarkPersistenceFailed ()
	{
		std::lock_guard lock (m_Mutex);
		m_IsUpdated = true;
		m_LastPersistTime = 0;
	}

	bool RouterProfile::IsExpiredFromCache (uint64_t ts) const
	{
		std::lock_guard lock (m_Mutex);
		return (!m_IsUpdated || m_PersistenceBlocked)
			&& ts > std::max (m_LastUpdateTime, m_LastAccessTime) + PEER_PROFILE_PERSIST_INTERVAL;
	}

	bool RouterProfile::IsExpiredByLifetime (uint64_t ts) const
	{
		std::lock_guard lock (m_Mutex);
		return (!m_IsUpdated || m_PersistenceBlocked) && ts >= m_LastUpdateTime
			&& ts - m_LastUpdateTime >= PEER_PROFILE_EXPIRATION_TIMEOUT;
	}

	bool RouterProfile::ShouldSaveOnShutdown (uint64_t ts) const
	{
		std::lock_guard lock (m_Mutex);
		return !m_PersistenceBlocked && (IsRealLocked () || m_NumTunnelsNonReplied >= PEER_PROFILE_USEFUL_THRESHOLD)
			&& (m_IsUpdated || ts - m_LastUpdateTime < PEER_PROFILE_EXPIRATION_TIMEOUT);
	}

	uint64_t RouterProfile::GetLastAccessTime () const
	{
		std::lock_guard lock (m_Mutex);
		return m_LastAccessTime;
	}

	void RouterProfile::SetLastAccessTime (uint64_t ts)
	{
		std::lock_guard lock (m_Mutex);
		m_LastAccessTime = ts;
	}

	uint64_t RouterProfile::GetLastPersistTime () const
	{
		std::lock_guard lock (m_Mutex);
		return m_LastPersistTime;
	}

	void RouterProfile::SetLastPersistTime (uint64_t ts)
	{
		std::lock_guard lock (m_Mutex);
		m_LastPersistTime = ts;
	}

	bool RouterProfile::IsDuplicated () const
	{
		std::lock_guard lock (m_Mutex);
		return m_IsDuplicated;
	}

	boost::asio::ip::udp::endpoint RouterProfile::GetLastEndpoint () const
	{
		std::lock_guard lock (m_Mutex);
		return m_LastEndpoint;
	}

	void RouterProfile::SetLastEndpoint (const boost::asio::ip::udp::endpoint & ep)
	{
		std::lock_guard lock (m_Mutex);
		m_LastEndpoint = ep;
	}

	bool RouterProfile::HasLastEndpoint (bool v4) const
	{
		std::lock_guard lock (m_Mutex);
		return !m_LastEndpoint.address ().is_unspecified () && m_LastEndpoint.port ()
			&& ((v4 && m_LastEndpoint.address ().is_v4 ()) || (!v4 && m_LastEndpoint.address ().is_v6 ()));
	}

	/*
	 * @brief Return the canonical profile for a peer, creating and loading
	 *        it once.
	 *
	 * The cache lookup is done under its mutex; a miss then loads from
	 * disk outside every lock and inserts under the lock again. Two
	 * threads that race on the same new peer may therefore both parse the
	 * file, but emplace keeps the first instance and both callers receive
	 * that same canonical object, so accounting is never split across two
	 * profiles. The returned shared_ptr extends the object's lifetime past
	 * map eviction; callers must keep it for the whole time they read or
	 * mutate the profile.
	 *
	 * The optional load observer runs on the miss path only (used by tests
	 * and by the deferred-update flush), outside the map lock, so it may
	 * allocate and perform IO.
	 */
	std::shared_ptr<RouterProfile> GetRouterProfile (const IdentHash & identHash)
	{
		{
			std::unique_lock<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			auto it = GetProfilingRuntime ().profiles.find (identHash);
			if (it != GetProfilingRuntime ().profiles.end ())
			{
				it->second->SetLastAccessTime (i2p::util::GetSecondsSinceEpoch ());
				return it->second;
			}
		}
		{
			std::function<void (const IdentHash &)> observer;
			{
				std::lock_guard<std::mutex> l (GetProfilingRuntime ().loadObserverMutex);
				observer = GetProfilingRuntime ().loadObserver;
			}
			if (observer) observer (identHash);
		}
		auto profile = netdb.NewRouterProfile ();
		profile->Load (identHash); // if possible
		{
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			auto it = GetProfilingRuntime ().profiles.emplace (identHash, profile).first;
			profile = it->second;
		}
		profile->SetLastAccessTime (i2p::util::GetSecondsSinceEpoch ());
		return profile;
	}

	std::shared_ptr<RouterProfile> GetRouterProfileIfExists (const IdentHash & identHash)
	{
		std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
		auto it = GetProfilingRuntime ().profiles.find (identHash);
		if (it == GetProfilingRuntime ().profiles.end ()) return nullptr;
		it->second->SetLastAccessTime (i2p::util::GetSecondsSinceEpoch ());
		return it->second;
	}

	void SetRouterProfileLoadObserverForTesting (std::function<void (const IdentHash &)> observer)
	{
		std::lock_guard<std::mutex> l (GetProfilingRuntime ().loadObserverMutex);
		GetProfilingRuntime ().loadObserver = std::move (observer);
	}

	bool IsRouterBanned (const IdentHash & identHash)
	{
		// Operator policy comes first: a blocklisted or runtime-banned router
		// is never a valid peer, regardless of its historical profile. Both
		// checks are cheap and the runtime-ban path is lock-free while the
		// set is empty.
		if (IsOperatorBlockedRouter (identHash) || IsRuntimeRouterBanned (identHash)) return true;
		std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
		auto it = GetProfilingRuntime ().profiles.find (identHash);
		if (it != GetProfilingRuntime ().profiles.end ()) return it->second->IsUnreachable ();
		return false;
	}

	bool IsRouterDuplicated (const IdentHash & identHash)
	{
		std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
		auto it = GetProfilingRuntime ().profiles.find (identHash);
		if (it != GetProfilingRuntime ().profiles.end ()) return it->second->IsDuplicated ();
		return false;
	}

	void InitProfilesStorage ()
	{
		InitProfilesStorage (i2p::fs::GetDataDir ());
	}

	void InitProfilesStorage (const std::string & place)
	{
		if (place.empty () || place.find ('\0') != place.npos)
			throw std::runtime_error ("Profiling: Refusing invalid storage root");
		const auto requested = std::filesystem::weakly_canonical (place).string ();
		auto & runtime = GetProfilingRuntime ();
		std::lock_guard storageLock (runtime.storageMutex);
		if (runtime.storageInitialized && requested != runtime.storagePlace)
			throw std::runtime_error ("Profiling: Storage root is immutable after initialization");
		if (!runtime.storageInitialized) runtime.storage.SetPlace (requested);
		// Recheck direct storage on restart without creating worker-owned
		// directories when a delegated backend is installed.
		const auto alphabet = i2p::data::GetBase64SubstitutionTable ();
		if (RequiresArtifactStorage ())
		{
			using Type = std::filesystem::file_type;
			// The worker provisions the root and creates shards on
			// demand. A blocked shard cannot count as first use.
			if (i2p::fs::StorageEntryType (runtime.storage.GetRoot ()) != Type::directory)
				throw std::runtime_error ("Profiling: Invalid worker storage root");
			for (const auto letter : alphabet)
			{
				const auto path = i2p::fs::StorageRootPath (runtime.storage, "p" + std::string (1, letter));
				const auto type = i2p::fs::StorageEntryType (path);
				if (type != Type::directory && type != Type::not_found)
					throw std::runtime_error ("Profiling: Invalid worker storage shard");
			}
		}
		else if (!runtime.storage.Init (alphabet))
			throw std::runtime_error ("Profiling: Failed to initialize storage root");
		runtime.storagePlace = requested;
		runtime.storageInitialized = true;
	}

	namespace
	{
		// Retain the claim through allocation, async launch and I/O.
		// Only a confirmed write releases it without requesting retry.
		struct ProfileWrite
		{
			ProfileWrite (const IdentHash & key, const std::shared_ptr<RouterProfile> & source)
				: ident (key), pending (source) { }
			ProfileWrite (const ProfileWrite &) = delete;
			ProfileWrite & operator= (const ProfileWrite &) = delete;
			~ProfileWrite ()
			{
				if (pending) pending->MarkPersistenceFailed ();
			}
			IdentHash ident;
			std::shared_ptr<RouterProfile> pending;
		};

		void SaveProfilesToDisk (std::list<ProfileWrite> profiles)
		{
			for (auto & item : profiles)
				if (item.pending->Save (item.ident)) item.pending.reset ();
		}
	}

	/*
	 * @brief Snapshot the profiles that are due and start an asynchronous
	 *        save.
	 * @return future of the save; an invalid future when nothing is due.
	 *
	 * MarkPersistenceDue() both selects a profile and clears its dirty
	 * flag, so the snapshot cannot contain the same update twice; a failed
	 * write is reported back through MarkPersistenceFailed() and the flag
	 * is restored. Eviction requires use_count() == 1: any thread still
	 * holding the profile may mutate it outside the map lock, so dropping
	 * the canonical reference early would let a later lookup create a
	 * second object for the same peer.
	 *
	 * The future is not detached: destroying it blocks until the save
	 * finished, which is what keeps the storage root and the worker
	 * channel alive across shutdown. Callers that start a save must
	 * therefore wait for the future before reconfiguring or releasing the
	 * storage backend.
	 */
	std::future<void> PersistProfiles ()
	{
		{
			std::lock_guard storageLock (GetProfilingRuntime ().storageMutex);
			if (!GetProfilingRuntime ().storageInitialized)
			{
				LogPrint (eLogWarning, "Profiling: Storage is not initialized; skipping persistence");
				return std::future<void> ();
			}
		}
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		std::list<ProfileWrite> tmp;
		{
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			for (auto it = GetProfilingRuntime ().profiles.begin (); it != GetProfilingRuntime ().profiles.end ();)
			{
				if (it->second->MarkPersistenceDue (ts))
				{
					auto retry = modern::ScopeExit ([&it] { it->second->MarkPersistenceFailed (); });
					tmp.emplace_back (it->first, it->second);
					retry.dismiss ();
					++it;
					continue;
				}
				// A shared owner may still mutate this profile outside the map
				// lock. Keep it canonical until the map is its only remaining
				// owner.
				if (it->second.use_count () == 1 && it->second->IsExpiredFromCache (ts))
					it = GetProfilingRuntime ().profiles.erase (it);
				else
					it++;
			}
		}
		if (!tmp.empty ()) return std::async (std::launch::async, SaveProfilesToDisk, std::move (tmp));
		return std::future<void> ();
	}

	void SaveProfiles ()
	{
		std::unordered_map<i2p::data::IdentHash, std::shared_ptr<RouterProfile>> tmp;
		{
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			std::swap (tmp, GetProfilingRuntime ().profiles);
		}
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		for (auto & it : tmp)
			if (it.second->ShouldSaveOnShutdown (ts))
				if (!it.second->Save (it.first)) it.second->MarkPersistenceFailed ();
	}

	/*
	 * @brief Remove expired profile files from the shared hashed storage.
	 *
	 * Traverse() yields regular files in the store and its shards, including
	 * files that belong to a different store or to a future format. Each
	 * candidate is therefore re-encoded and compared with the canonical
	 * path for that hash, which accepts only a
	 * "profile-&lt;base64&gt;.txt" leaf in its own shard; staging files,
	 * backups, symlink leaves and unrelated regular files are skipped.
	 * Deletion goes through the installed artifact authority, so a
	 * delegated worker owns the removal (direct unlink is only used when
	 * no worker is installed). The whole sweep runs under the storage lock
	 * and is executed on a caller-owned async task.
	 */
	static void DeleteFilesFromDisk ()
	{
		std::lock_guard storageLock (GetProfilingRuntime ().storageMutex);
		if (!GetProfilingRuntime ().storageInitialized)
		{
			LogPrint (eLogWarning, "Profiling: Storage is not initialized; skipping cleanup");
			return;
		}
		std::vector<std::string> files;
		if (!GetProfilingRuntime ().storage.Traverse (files))
		{
			LogPrint (eLogWarning, "Profiling: Profile enumeration failed, skipping cleanup");
			return;
		}

		// Inspect every candidate before deleting anything. Use the same
		// native clock and path representation as the directory walk.
		const auto cutoff = std::filesystem::file_time_type::clock::now ()
			- std::chrono::seconds (PEER_PROFILE_EXPIRATION_TIMEOUT);
		const bool delegated = RequiresArtifactStorage ();
		std::vector<std::string> expired;
		for (const auto & path : files)
		{
			// Traverse is shared with other hashed stores and includes unrelated
			// regular files. Expiry owns only canonical profile leaves in their
			// expected shard, never staging files, backups or symlink leaves.
			const std::filesystem::path candidate (path);
			const auto filename = candidate.filename ().string ();
			constexpr std::string_view prefix = "profile-", suffix = ".txt";
			constexpr size_t encodedHashLength = 4 * ((IdentHash::len + 2) / 3);
			if (filename.size () != prefix.size () + encodedHashLength + suffix.size ()
				|| !filename.starts_with (prefix) || !filename.ends_with (suffix))
				continue;
			const auto encoded = std::string_view (filename).substr (prefix.size (), encodedHashLength);
			IdentHash hash;
			if (hash.FromBase64 (encoded) != IdentHash::len || hash.ToBase64 () != encoded
				|| !GetProfilingRuntime ().storage.MatchesPath (candidate, std::string (encoded)))
				continue;
			if (i2p::fs::StorageEntryType (candidate) != std::filesystem::file_type::regular)
			{
				LogPrint (eLogWarning, "Profiling: Profile changed during enumeration, skipping cleanup");
				return;
			}
			std::error_code error;
			const auto modified = std::filesystem::last_write_time (candidate, error);
			if (error)
			{
				LogPrint (eLogWarning, "Profiling: Could not inspect profile age, skipping cleanup");
				return;
			}
			if (modified <= cutoff) expired.push_back (delegated ? std::string (encoded) : path);
		}
		for (const auto & name : expired)
		{
			if (delegated != RequiresArtifactStorage ()) return;
			if (delegated)
			{
				if (!RemoveArtifact (StorageArtifact::PeerProfile, name))
					LogPrint (eLogWarning, "Profiling: Could not remove expired peer profile");
			}
			else
				i2p::fs::Remove (name);
		}
	}

	std::future<void> DeleteObsoleteProfiles ()
	{
		{
			std::lock_guard storageLock (GetProfilingRuntime ().storageMutex);
			if (!GetProfilingRuntime ().storageInitialized)
			{
				LogPrint (eLogWarning, "Profiling: Storage is not initialized; skipping cleanup");
				return std::future<void> ();
			}
		}
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			for (auto it = GetProfilingRuntime ().profiles.begin (); it != GetProfilingRuntime ().profiles.end ();)
			{
				// The map lock prevents new lookups; an existing owner keeps the
				// profile canonical until it can no longer be mutated externally.
				if (it->second.use_count () == 1 && it->second->IsExpiredByLifetime (ts))
					it = GetProfilingRuntime ().profiles.erase (it);
				else
					it++;
			}
		}

		return std::async (std::launch::async, DeleteFilesFromDisk);
	}

	bool UpdateRouterProfile (const IdentHash & identHash, std::function<void (std::shared_ptr<RouterProfile>)> update)
	{
		if (!update) return true;
		std::shared_ptr<RouterProfile> profile;
		{
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().profilesMutex);
			auto it = GetProfilingRuntime ().profiles.find (identHash);
			if (it != GetProfilingRuntime ().profiles.end ()) profile = it->second;
		}
		if (profile)
		{
			update (profile);
			return true;
		}
		// postpone
		std::lock_guard<std::mutex> l (GetProfilingRuntime ().postponedMutex);
		GetProfilingRuntime ().postponed.emplace_back (identHash, update);
		return false;
	}

	static void ApplyPostponedUpdates (
		std::list<std::pair<i2p::data::IdentHash, std::function<void (std::shared_ptr<RouterProfile>)>>> && updates)
	{
		for (const auto & [ident, update] : updates)
		{
			auto profile = GetRouterProfile (ident);
			update (profile);
		}
	}

	/*
	 * @brief Apply and clear all postponed profile updates,
	 *        asynchronously.
	 * @return future of the flush; invalid when the queue was empty.
	 *
	 * The queue is swapped out under its own mutex before any work starts,
	 * so new submissions are accepted while the flush runs and are handled
	 * by the next call. The future must be waited for before the profile
	 * store is released, because the task creates profiles and therefore
	 * touches the storage root.
	 */
	std::future<void> FlushPostponedRouterProfileUpdates ()
	{
		std::list<std::pair<i2p::data::IdentHash, std::function<void (std::shared_ptr<RouterProfile>)>>> updates;
		{
			std::lock_guard<std::mutex> l (GetProfilingRuntime ().postponedMutex);
			if (GetProfilingRuntime ().postponed.empty ()) return std::future<void> ();
			GetProfilingRuntime ().postponed.swap (updates);
		}
		return std::async (std::launch::async, ApplyPostponedUpdates, std::move (updates));
	}

	void DiscardPostponedRouterProfileUpdates ()
	{
		std::list<std::pair<i2p::data::IdentHash, std::function<void (std::shared_ptr<RouterProfile>)>>> discarded;
		{
			std::lock_guard lock (GetProfilingRuntime ().postponedMutex);
			discarded.swap (GetProfilingRuntime ().postponed);
		}
	}
}
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Profiling.
 *
 * Peer profiles used for tunnel and routing decisions: participation,
 * usage, reachability and last-endpoint history with decline and
 * usefulness thresholds. Profiles also retain the bounded first-heard
 * and rolling 24-hour lookup-failure inputs read by the Sybil analyzer.
 * Profiles persist to disk, expire after 1.5 days, and are updated
 * through a coalesced path so the router thread is not blocked by
 * storage.
 *
 */

#ifndef PROFILING_H__
#define PROFILING_H__

#include <cstdint>
#include <array>
#include <atomic>
#include <memory>
#include <future>
#include <functional>
#include <mutex>
#include <string>
#include <boost/asio.hpp>
#include "Identity.h"

namespace i2p
{
namespace data
{
	/// Process-wide counters at actual selection predicates.
	/// A candidate can be considered repeatedly by different
	/// stages. Rows do not represent unique routers or paths.
	class SelectionDecisions
	{
	public:
		enum class Profile
		{
			Missing,
			Unreachable,
			Duplicate,
			Declined,
			Unproven,
			Ratio,
			Timeout,
			Accepted
		};
		enum class Tunnel
		{
			Identity,
			Blocked,
			Banned,
			Policy,
			Version,
			Congestion,
			Incompatible,
			Diversity
		};
		enum class Transport
		{
			Disconnected,
			Ineligible,
			Bandwidth,
			Queue,
			Slow,
			Quota,
			Subnet,
			Accepted
		};
		using Rows = std::array<std::array<uint64_t, 8>, 3>;

		static void Record (Profile reason) noexcept { Add (0, static_cast<size_t> (reason)); }
		static void Record (Tunnel reason) noexcept { Add (1, static_cast<size_t> (reason)); }
		static void Record (Transport reason) noexcept { Add (2, static_cast<size_t> (reason)); }
		/// Independent samples without profile lookup or mutation.
		static Rows Read () noexcept
		{
			Rows rows { };
			for (size_t i = 0; i < rows.size (); ++i)
				for (size_t j = 0; j < rows[i].size (); ++j) rows[i][j] = s_Rows[i][j].load (std::memory_order_relaxed);
			return rows;
		}

	private:
		static void Add (size_t row, size_t index) noexcept
		{
			if (index < s_Rows[row].size ()) s_Rows[row][index].fetch_add (1, std::memory_order_relaxed);
		}
		inline static std::array<std::array<std::atomic<uint64_t>, 8>, 3> s_Rows { };
	};

	// sections
	const char PEER_PROFILE_SECTION_PARTICIPATION[] = "participation";
	const char PEER_PROFILE_SECTION_USAGE[] = "usage";
	// params
	const char PEER_PROFILE_LAST_UPDATE_TIME[] = "lastupdatetime"; // deprecated
	const char PEER_PROFILE_LAST_UPDATE_TIMESTAMP[] = "lastupdatetimestamp";
	const char PEER_PROFILE_LAST_UNREACHABLE_TIME[] = "lastunreachabletime";
	// Sybil profile score inputs. All values are scalar, strictly
	// bounded on load and persisted in the existing profile INI.
	const char PEER_PROFILE_FIRST_HEARD_AT_MS[] = "firstheardatms";
	const char PEER_PROFILE_LOOKUP_BUCKET_START_MS[] = "lookupbucketstartms";
	const char PEER_PROFILE_LOOKUP_FAILURES[] = "lookupfailures";
	const char PEER_PROFILE_LOOKUP_EVENTS[] = "lookupevents";
	const char PEER_PROFILE_PREVIOUS_LOOKUP_FAILURES[] = "previouslookupfailures";
	const char PEER_PROFILE_PREVIOUS_LOOKUP_EVENTS[] = "previouslookupevents";
	const char PEER_PROFILE_PARTICIPATION_AGREED[] = "agreed";
	const char PEER_PROFILE_PARTICIPATION_DECLINED[] = "declined";
	const char PEER_PROFILE_PARTICIPATION_NON_REPLIED[] = "nonreplied";
	const char PEER_PROFILE_USAGE_TAKEN[] = "taken";
	const char PEER_PROFILE_USAGE_REJECTED[] = "rejected";
	const char PEER_PROFILE_USAGE_CONNECTED[] = "connected";
	const char PEER_PROFILE_USAGE_DUPLICATED[] = "duplicated";

	const int PEER_PROFILE_EXPIRATION_TIMEOUT = 36 * 60 * 60; // in seconds (1.5 days)
	const int PEER_PROFILE_AUTOCLEAN_TIMEOUT = 1500; // in seconds (25 minutes)
	const int PEER_PROFILE_AUTOCLEAN_VARIANCE = 900; // in seconds (15 minutes)
	const int PEER_PROFILE_OBSOLETE_PROFILES_CLEAN_TIMEOUT = 5400; // in seconds (1.5 hours)
	const int PEER_PROFILE_OBSOLETE_PROFILES_CLEAN_VARIANCE = 2400; // in seconds (40 minutes)
	const int PEER_PROFILE_DECLINED_RECENTLY_INTERVAL = 330; // in seconds (5.5 minutes)
	const int PEER_PROFILE_MAX_DECLINED_INTERVAL = 4400; // in second (1.5 hours)
	const int PEER_PROFILE_PERSIST_INTERVAL = 1320; // in seconds (22 minutes)
	const int PEER_PROFILE_UNREACHABLE_INTERVAL = 480; // in seconds (8 minutes)
	const int PEER_PROFILE_USEFUL_THRESHOLD = 3;
	const int PEER_PROFILE_ALWAYS_DECLINING_NUM = 5; // num declines in row to consider always declined
	const int PEER_PROFILE_APPLY_POSTPONED_TIMEOUT = 2100; // in milliseconds
	const int PEER_PROFILE_APPLY_POSTPONED_TIMEOUT_VARIANCE = 500; // in milliseconds
	// Rolling two-bucket lookup failure window (24 hours per bucket).
	// current plus previous matches Java's 24-hour Rate averaging.
	constexpr uint64_t PEER_PROFILE_LOOKUP_BUCKET_MS = 24ULL * 60 * 60 * 1000;

	/// Local, nonpersistent observations. The owning profile
	/// serializes all access. Times are monotonic seconds.
	class TunnelPerformance
	{
	public:
		enum class Tier : uint8_t
		{
			Slow,
			Unknown,
			Reliable,
			Fast
		};
		static constexpr uint64_t Epoch = 60, Lifetime = 20 * Epoch;

		/// Reserve one in four client draws for ordinary selection.
		/// Exploratory pools always retain their original draw.
		static constexpr bool Compare (bool client, uint32_t draw) { return client && (draw & 3U) != 0; }
		void Build (bool accepted, uint64_t now);
		void Path (uint32_t latencyMs, uint32_t cellsPerSecond, uint64_t now);
		/// Freeze the classification on first access each minute.
		/// Readers receive a value independent of later updates.
		Tier Snapshot (uint64_t now) const;

	private:
		struct Signal
		{
			void Add (uint32_t sample, uint64_t now);
			bool Fresh (uint64_t now) const { return count && now >= last && now - last < Lifetime; }
			uint64_t last = 0;
			uint32_t mean = 0, count = 0;
		};
		Signal m_Build, m_Latency, m_Rate;
		mutable uint64_t m_Epoch = UINT64_MAX;
		mutable Tier m_Tier = Tier::Unknown;
	};

	/// Mutable per-peer observations used in tunnel selection and
	/// reachability. State is protected by m_Mutex; persistence takes
	/// m_IoMutex first and snapshots state briefly, so disk I/O does not
	/// hold the state lock.
	class RouterProfile
	{
	public:
		RouterProfile ();

		/// Write a snapshot through the selected backend. A failed
		/// read or parse keeps this profile in memory only. A failed
		/// save can leave the outcome of publication uncertain.
		bool Save (const IdentHash & identHash);
		/// Load before publication. Only a complete profile or
		/// confirmed absence authorizes subsequent persistence.
		void Load (const IdentHash & identHash);

		bool IsBad ();
		bool IsUnreachable ();
		/// Deterministic facts for operator inspection. No RNG,
		/// expiry mutation or selection counter changes.
		struct Facts
		{
			bool resident = false, unreachable = false, duplicate = false, declined = false, connected = false;
			uint32_t agreed = 0, rejected = 0;
		};
		Facts Inspect (uint64_t now) const;
		bool IsReal () const;

		/// Bounded Sybil scoring inputs. firstHeardAtMs is epoch
		/// milliseconds and never moves forward; lookup counts are the
		/// saturated sum of the current and previous 24-hour buckets.
		struct SybilSnapshot
		{
			uint64_t firstHeardAtMs = 0;
			uint32_t lookupFailures = 0;
			uint32_t lookupEvents = 0;
		};
		/// Locked, lazily rotated read for the Sybil analyzer. It does
		/// not create profiles, perform I/O or sleep.
		SybilSnapshot Snapshot (uint64_t nowMs) const;
		/// Record one terminal lookup outcome. nowMs is epoch
		/// milliseconds; counters rotate lazily and saturate at
		/// UINT32_MAX without unbounded storage.
		void RecordLookupSuccess (uint64_t nowMs);
		void RecordLookupFailure (uint64_t nowMs);

		void TunnelBuildResponse (uint8_t ret);
		void TunnelNonReplied (int tunnelLength);
		/// Path-wide hints only. Zero denotes an absent measurement.
		/// Samples never dirty the persistent profile.
		void ObserveTunnel (uint32_t latencyMs, uint32_t cellsPerSecond, uint64_t now);
		TunnelPerformance::Tier Performance (uint64_t now) const;

		void Unreachable (bool unreachable);
		void Connected ();
		void Duplicated ();

		uint64_t GetLastUpdateTime () const;
		bool IsUpdated () const;
		void SetUpdated (bool updated);
		bool MarkPersistenceDue (uint64_t ts);
		void MarkPersistenceFailed ();
		bool IsExpiredFromCache (uint64_t ts) const;
		bool IsExpiredByLifetime (uint64_t ts) const;
		bool ShouldSaveOnShutdown (uint64_t ts) const;
		uint64_t GetLastAccessTime () const;
		void SetLastAccessTime (uint64_t ts);
		uint64_t GetLastPersistTime () const;
		void SetLastPersistTime (uint64_t ts);

		bool IsUseful () const;
		bool IsDuplicated () const;

		boost::asio::ip::udp::endpoint GetLastEndpoint () const;
		void SetLastEndpoint (const boost::asio::ip::udp::endpoint & ep);
		bool HasLastEndpoint (bool v4) const;

	private:
		void UpdateTime ();
		void RotateLookupBucketsLocked (uint64_t nowMs);
		void RecordLookupOutcomeLocked (uint64_t nowMs, bool failure);

		bool IsRealLocked () const;
		bool IsUnreachableLocked (uint64_t ts);
		bool IsDeclinedRecentlyLocked (uint64_t ts);

	private:
		mutable std::mutex m_Mutex;
		mutable std::mutex m_IoMutex;
		TunnelPerformance m_Performance;
		bool m_IsUpdated;
		bool m_PersistenceBlocked = false;
		uint64_t m_LastDeclineTime, m_LastUnreachableTime, m_LastUpdateTime, m_LastAccessTime,
			m_LastPersistTime; // in seconds
		// Epoch milliseconds. Initialized once at construction and only
		// replaced by an older persisted value.
		uint64_t m_FirstHeardAtMs;
		// Two 24-hour lookup buckets, lazily rotated under m_Mutex.
		bool m_LookupBucketInitialized;
		uint64_t m_LookupBucketStartMs;
		uint32_t m_LookupFailures, m_LookupEvents;
		uint32_t m_PreviousLookupFailures, m_PreviousLookupEvents;
		// participation
		uint32_t m_NumTunnelsAgreed;
		uint32_t m_NumTunnelsDeclined;
		float m_NumTunnelsNonReplied; // per one hop tunnel, 2 hops tunnel adds 0.5
		// usage
		uint32_t m_NumTimesTaken;
		uint32_t m_NumTimesRejected;
		bool m_HasConnected; // successful trusted(incoming or NTCP2) connection
		bool m_IsDuplicated;
		// connectivity
		boost::asio::ip::udp::endpoint m_LastEndpoint; // SSU2 for non-published addresses
	};

	std::shared_ptr<RouterProfile> GetRouterProfile (const IdentHash & identHash);
	/// Observe only resident state without refreshing cache residency.
	RouterProfile::Facts InspectProfile (const IdentHash & hash);

	// Non-creating lookup: returns an existing in-memory profile, or null.
	// It never creates a profile and never reads from disk, so it is safe
	// for callers that hold a netDb container lock (selection filters).
	std::shared_ptr<RouterProfile> GetRouterProfileIfExists (const IdentHash & identHash);
	// Deterministic test seam: observes every profile created by
	// GetRouterProfile() that has to load its persisted state. The
	// observer runs before the load; nullptr restores the default (no
	// observer).
	void SetRouterProfileLoadObserverForTesting (std::function<void (const IdentHash &)> observer);
	// Operator blocklist or runtime ban first, then the existing
	// profile-tier unreachable check. Cheap and lock-free while the
	// blocklist/runtime sets are empty; callers may use it on the
	// transport hot path.
	bool IsRouterBanned (const IdentHash & identHash);
	bool IsRouterDuplicated (const IdentHash & identHash); // check only existing profiles
	void InitProfilesStorage ();
	/// Keep the profile runtime alive through owner destruction.
	/// Owners whose teardown accesses profiles call this before their
	/// constructors complete. It performs no disk I/O or store setup.
	void PrepareProfilesRuntime ();
	// The selected root is immutable for the process lifetime; changing
	// datadir requires a process restart. Calls are coordinated within
	// this process and require exclusive ownership of the data directory.
	// The overload accepts a test root.
	void InitProfilesStorage (const std::string & place);
	std::future<void> DeleteObsoleteProfiles ();
	// Caller must stop profile producers and drain NetDb-owned async
	// profile work first.
	void SaveProfiles ();
	std::future<void> PersistProfiles ();
	bool UpdateRouterProfile (const IdentHash & identHash,
		std::function<void (std::shared_ptr<RouterProfile>)>
			update); // return true if updated immediately, and false if postponed
	std::future<void> FlushPostponedRouterProfileUpdates ();
	void DiscardPostponedRouterProfileUpdates ();
}
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsTunnel.
 *
 * Declares the torrent tunnel service that owns torrents, trackers,
 * peer connections and the optional DHT, plus its bounded control
 * snapshot/command interface and background timers. It also coordinates
 * a separate disk I/O service and enforces root-confined paths.
 *
 */

#ifndef NO_TORRENTS

#ifndef TORRENTS_TUNNEL_H__
#define TORRENTS_TUNNEL_H__

#include <string>
#include <string_view>
#include <memory>
#include <filesystem>
#include <array>
#include <vector>
#include <list>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <unordered_set>
#include <mutex>
#include <condition_variable>
#include <future>
#include <chrono>
#include <atomic>
#include <optional>
#include <functional>
#include <algorithm>
#include <compare>
#include <cstdint>
#include <tuple>
#include <span>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include "HTTP.h"
#include "Datagram.h"
#include "Streaming.h"
#include "I2PService.h"
#include "util.h"
#include "BoostStream.h"
#include "Torrents.h"
#include "TorrentsControl.h"
#include "TorrentsDHT.h"
#include "TorrentsTrackerPolicy.h"
#include "TorrentsState.h"
#include "TorrentsHttp.h"
#include "TunnelPool.h"

namespace i2p
{
namespace torrents
{
	class TorrentGrant;

	/// Service-thread hysteresis fed by the status timer in monotonic
	/// seconds. Ineligible or busy activity resets both windows. After
	/// 4*63 s idle an eligible tunnel reduces its pool demand; suspending
	/// additionally requires 20*63 s with no running torrent. A clock
	/// regression restarts the affected window.
	class TorrentIdlePolicy
	{
	public:
		using Demand = i2p::tunnel::PoolDemand;
		Demand Observe (uint64_t now, bool eligible, bool busy, bool running)
		{
			if (!eligible || busy)
			{
				m_Idle.reset ();
				m_Empty.reset ();
				return Demand::Active;
			}
			if (!m_Idle || now < *m_Idle) m_Idle = now;
			if (running)
				m_Empty.reset ();
			else
			{
				if (!m_Empty || now < *m_Empty) m_Empty = now;
				if (now - *m_Empty >= 20 * 63) return Demand::Suspended;
			}
			return now - *m_Idle >= 4 * 63 ? Demand::Reduced : Demand::Active;
		}

	private:
		std::optional<uint64_t> m_Idle, m_Empty;
	};

	// Administrative registration before service startup. A selected but
	// unavailable backend must return an erroring capability, never
	// nullptr/native fallback.
	using TorrentPayloadStorageFactory = std::function<std::shared_ptr<TorrentPayloadStorage> (
		const std::string & tunnelName, const std::string & infoHash)>;
	void SetTorrentPayloadStorageFactory (TorrentPayloadStorageFactory factory);

	// HTTP tracker request phases follow Java EepGet: a bounded
	// connect/header timeout, then a body inactivity timeout reset by
	// every received chunk and never a fixed total-body deadline. A fast
	// stopped announce uses the short connect/header timeout.
	constexpr int TRACKER_HTTP_CONNECT_TIMEOUT = 45; // in seconds
	constexpr int TRACKER_HTTP_INACTIVITY_TIMEOUT = 60; // in seconds
	constexpr int TRACKER_HTTP_FAST_STOPPED_TIMEOUT = 5; // in seconds
	constexpr size_t TRACKER_HTTP_READ_BUFFER_SIZE = 8192;
	enum class TrackerHttpPhase
	{
		Connect = 0,
		Body
	};
	inline int TrackerHttpPhaseTimeoutSeconds (TrackerHttpPhase phase, bool fastStopped)
	{
		if (phase == TrackerHttpPhase::Connect)
			return fastStopped ? TRACKER_HTTP_FAST_STOPPED_TIMEOUT : TRACKER_HTTP_CONNECT_TIMEOUT;
		return TRACKER_HTTP_INACTIVITY_TIMEOUT;
	}
	/// Remaining milliseconds of the active phase budget; zero means the
	/// phase has expired. A monotonic clock regression grants one full
	/// phase budget instead of underflowing.
	inline uint64_t TrackerHttpRemainingWaitMs (
		TrackerHttpPhase phase, bool fastStopped, uint64_t started, uint64_t lastActivity, uint64_t now)
	{
		const uint64_t timeout = static_cast<uint64_t> (TrackerHttpPhaseTimeoutSeconds (phase, fastStopped)) * 1000ULL;
		const uint64_t base = phase == TrackerHttpPhase::Connect ? started : lastActivity;
		if (now <= base) return timeout;
		const uint64_t elapsed = now - base;
		return elapsed >= timeout ? 0 : timeout - elapsed;
	}
	// Hard cap on announces that may be airborne at the same time across
	// every torrent of this tunnel. A hostile or silent tracker must never
	// accumulate parallel requests from the retry ladder.
	constexpr size_t MAX_INFLIGHT_TRACKER_REQUESTS = 16;
	// Raw torrent datagrams arrive on the inbound datagram thread without
	// an authenticated sender. Admission caps the copied frames pending on
	// the tunnel service so a flood cannot grow the service queue before the
	// service-thread DHT limiter runs.
	constexpr size_t MAX_TORRENT_RAW_DATAGRAM_SIZE = 32768;
	constexpr size_t MAX_PENDING_RAW_DATAGRAMS = 64;
	constexpr size_t MAX_PENDING_RAW_DATAGRAM_BYTES = 1024 * 1024;
	struct TorrentRawDatagramStats
	{
		size_t pendingFrames = 0;
		size_t pendingBytes = 0;
		uint64_t accepted = 0;
		uint64_t dropped = 0;
		uint64_t failed = 0;
		uint64_t dispatched = 0;
	};
	class RawDatagramAdmission;
	constexpr uint16_t DATAGRAM_TRACKER_DEFAULT_PORT = 6969; // BEP 15
	inline constexpr uint16_t HTTP_TRACKER_DEFAULT_PORT = 80;
	// Java TCTracker defaults HTTP to port 80 and UDP to BEP 15's 6969 at
	// the connection site without rewriting the stored announce URL.
	inline uint16_t TrackerConnectionPort (const i2p::http::URL & url)
	{
		if (url.port) return url.port;
		return url.schema == "udp" ? DATAGRAM_TRACKER_DEFAULT_PORT : HTTP_TRACKER_DEFAULT_PORT;
	}
	// Java EepGet includes an explicit URL port in Host, not only when it
	// differs from the default.
	inline std::string TrackerHostHeader (const i2p::http::URL & url)
	{
		if (!url.port) return url.host;
		return url.host + ":" + std::to_string (url.port);
	}
	// BEP 15 transaction timing follows Java UDPTrackerClient: a 15 s
	// default retransmission timeout doubled per consecutive failure up to
	// 2 minutes, a 60 s total announce budget whose connect phase reserves
	// three quarters, and a 5 s budget for a fast stopped announce.
	constexpr int DATAGRAM_TRACKER_TRANSACTION_TIMEOUT = 15 * 1000; // in milliseconds
	constexpr int DATAGRAM_TRACKER_MAX_WAIT = 60 * 1000; // in milliseconds
	constexpr int DATAGRAM_TRACKER_FAST_MAX_WAIT = 5 * 1000; // in milliseconds
	constexpr int DATAGRAM_TRACKER_MAX_RESEND_TIMEOUT = 120 * 1000; // in milliseconds
	constexpr uint64_t DATAGRAM_TRACKER_MIN_WAIT = 1000; // in milliseconds
	constexpr uint32_t DATAGRAM_TRACKER_MAX_RESENDS = 3;
	constexpr int DATAGRAM_TRACKER_CONNECTION_EXPIRATION = 60000; // in milliseconds
	inline int DatagramTrackerResendTimeout (uint32_t consecutiveFailures)
	{
		const uint32_t exponent = std::min<uint32_t> (consecutiveFailures, 3);
		return std::min<int> (DATAGRAM_TRACKER_TRANSACTION_TIMEOUT << exponent, DATAGRAM_TRACKER_MAX_RESEND_TIMEOUT);
	}
	inline int DatagramTrackerConnectWait (bool fast)
	{
		return fast ? DATAGRAM_TRACKER_FAST_MAX_WAIT : DATAGRAM_TRACKER_MAX_WAIT * 3 / 4;
	}
	inline int DatagramTrackerAnnounceWait (bool fast)
	{
		return fast ? DATAGRAM_TRACKER_FAST_MAX_WAIT : DATAGRAM_TRACKER_MAX_WAIT;
	}
	inline uint64_t DatagramTrackerRemainingWait (uint64_t deadline, uint64_t now)
	{
		return deadline > now ? deadline - now : 0;
	}
	constexpr int TRACKER_REQUESTS_CHECK_TIMEOUT = 1900; // in milliseconds
	constexpr int RECONNECT_INTERVAL = 45; // in seconds
	constexpr int RECONNECT_INTERVAL_VARIANCE = 30; // in seconds
	constexpr int RECONNECT_CHECK_INTERVAL = 30; // in seconds
	constexpr int TRACKER_REQUESTS_INTERVAL_VARIANCE = 3000; // in milliseconds
	constexpr int TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE = 31000; // in milliseconds
	constexpr size_t TRACKER_INITIAL_REQUEST_BATCH_SIZE = 50;
	// Spread initial announces by 50-torrent batches so a large torrent
	// collection does not burst every tracker at startup.
	inline uint64_t TrackerInitialRequestVariance (uint64_t randomValue, size_t torrentCount)
	{
		const uint64_t range = static_cast<uint64_t> (TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE)
			* (static_cast<uint64_t> (torrentCount) / TRACKER_INITIAL_REQUEST_BATCH_SIZE + 1);
		return range ? randomValue % range : 0;
	}
	constexpr int PEER_KEEP_ALIVE_CHECK_INTERVAL = 15; // in seconds
	constexpr int TORRENTS_STATUS_UPDATE_INTERVAL = 9; // in seconds
	constexpr int TORRENTS_STATUS_UPDATE_INTERVAL_VARIANCE = 7; // in seconds
	constexpr int TORRENTS_STATUS_UPDATE_CHECK_INTERVAL = 8; // in seconds
	constexpr int TRACKER_MAX_NUM_WANT = 25;
	// Upper bound for marshalling the shutdown sequence to the tunnel
	// service thread. A timed-out teardown is left on the service thread
	// and logged; the object is kept alive by the posted closure, so it is
	// never destroyed while that closure is pending.
	constexpr std::chrono::milliseconds TORRENTS_STOP_TIMEOUT { 5000 };

	enum DatagramTrackerAction
	{
		eDatagramTrackerActionConnect = 0,
		eDatagramTrackerActionAnnounce = 1,
		eDatagramTrackerActionError = 3
	};

	enum TrackerAnnounceEvent
	{
		eTrackerAnnounceEventNone = 0,
		eTrackerAnnounceEventCompleted = 1,
		eTrackerAnnounceEventStarted = 2,
		eTrackerAnnounceEventStopped = 3,
		eTrackerNumAnnounceEvents
	};

	constexpr std::array<std::string_view, eTrackerNumAnnounceEvents> TrackerAnnounceEventStr { "", "completed",
		"started", "stopped" };

	// A stopped announce may be sent while the router is shutting down, so
	// both transports bound its connect/header phase with the Java short
	// timeout instead of the normal request budget.
	inline bool IsFastTrackerAnnounce (TrackerAnnounceEvent event)
	{
		return event == eTrackerAnnounceEventStopped;
	}

	// Identity of one outstanding tracker announce. Torrent-side tracker
	// statistics are keyed by registry slot, so (torrent, slot) is the
	// single-flight key: two torrents may legitimately announce to one
	// slot at the same time, but one torrent must not have two announces
	// in flight for the same slot.
	struct TrackerRequestKey
	{
		Torrent::InfoHash infoHash { };
		size_t trackerID = 0;
		auto operator<=> (const TrackerRequestKey &) const = default;
	};

	// One bounded read chunk plus the unconsumed parser tail. The tail is
	// at most one fragmented header/chunk line; headers and bodies are
	// bounded by the response parser.
	struct TrackerHttpReadBuffer
	{
		std::array<uint8_t, TRACKER_HTTP_READ_BUFFER_SIZE> bytes { };
		std::string pending;
	};

	// Bounded, service-thread-only single-flight admission for tracker
	// announces. The payload is opaque, so the policy can be exercised
	// without a service, a socket or a timer. `TryAcquire` never evicts an
	// admitted request: a duplicate is refused and the cap is enforced
	// exactly.
	template <typename Payload> class TrackerInflightRegistry
	{
	public:
		enum class Admission
		{
			Accepted = 0,
			Duplicate,
			Full
		};

		Admission TryAcquire (const TrackerRequestKey & key, Payload payload = { })
		{
			if (m_Entries.contains (key)) return Admission::Duplicate;
			if (m_Entries.size () >= MAX_INFLIGHT_TRACKER_REQUESTS) return Admission::Full;
			if (!m_NextAuthority) return Admission::Full;
			m_Entries.emplace (key, Entry { std::move (payload), m_NextAuthority++ });
			return Admission::Accepted;
		}
		bool Release (const TrackerRequestKey & key) { return m_Entries.erase (key) > 0; }
		bool Contains (const TrackerRequestKey & key) const { return m_Entries.contains (key); }
		Payload * Find (const TrackerRequestKey & key)
		{
			auto it = m_Entries.find (key);
			return it == m_Entries.end () ? nullptr : &it->second.payload;
		}
		/// Return this admission's authority, or zero if absent.
		/// Values survive retirement/restart without reuse. Exhaustion
		/// refuses admission; all access remains service-thread only.
		uint64_t Authority (const TrackerRequestKey & key) const
		{
			auto it = m_Entries.find (key);
			return it == m_Entries.end () ? 0 : it->second.authority;
		}
		/// Borrow the current payload only for its original admission.
		/// The pointer expires when that admission is retired.
		Payload * Find (const TrackerRequestKey & key, uint64_t authority)
		{
			return authority && Authority (key) == authority ? Find (key) : nullptr;
		}
		/// Retire a matching admission; stale or zero authority is a no-op.
		bool Release (const TrackerRequestKey & key, uint64_t authority)
		{
			return Find (key, authority) && Release (key);
		}
		// Drops every outstanding announce of one torrent and returns the
		// removed keys so the caller can retire its own per-request state.
		// The map is ordered by (info hash, slot), so all keys of one torrent
		// are contiguous.
		std::vector<TrackerRequestKey> ReleaseTorrent (const Torrent::InfoHash & infoHash)
		{
			std::vector<TrackerRequestKey> released;
			// No allocation after the first slot owner is detached.
			released.reserve (m_Entries.size ());
			for (auto it = m_Entries.lower_bound (TrackerRequestKey { infoHash, 0 });
				it != m_Entries.end () && it->first.infoHash == infoHash; it = m_Entries.erase (it))
				released.push_back (it->first);
			return released;
		}
		std::vector<TrackerRequestKey> ReleaseAll ()
		{
			std::vector<TrackerRequestKey> released;
			released.reserve (m_Entries.size ());
			for (const auto & entry : m_Entries) released.push_back (entry.first);
			m_Entries.clear ();
			return released;
		}
		// Read-only traversal used to retire per-request state (a stream
		// handle) before the entries are dropped. The visitor must not insert
		// or erase.
		template <typename Visitor> void ForEachTorrent (const Torrent::InfoHash & infoHash, Visitor visitor)
		{
			for (auto it = m_Entries.lower_bound (TrackerRequestKey { infoHash, 0 });
				it != m_Entries.end () && it->first.infoHash == infoHash; ++it)
				visitor (it->first, it->second.payload);
		}
		template <typename Visitor> void ForEach (Visitor visitor)
		{
			for (auto & entry : m_Entries) visitor (entry.first, entry.second.payload);
		}
		size_t Size () const { return m_Entries.size (); }

	private:
		struct Entry
		{
			Payload payload;
			uint64_t authority;
		};
		std::map<TrackerRequestKey, Entry> m_Entries;
		uint64_t m_NextAuthority = 1;
	};

	// Registry slot state, parallel to the announce URL table.
	// Torrent-side tracker statistics are index-keyed, so a slot keeps its
	// index for the lifetime of the tunnel process. A slot is reusable
	// only after the catalog, memberships and pending requests have
	// all released it. Common slots are permanent. A membership edit
	// retires the old endpoint's stats and opaque tracker ID before
	// releasing its reference.
	struct TrackerSlotState
	{
		uint32_t references = 0;
		bool isCommon = false;
		// Nonzero authority for one URL incarnation. Datagram tracker
		// transactions validate it before mutating slot connection state.
		uint64_t generation = 0;
	};
	using TrackerSlots = std::vector<TrackerSlotState>;

	// A common tracker slot (or one still referenced by a torrent) is live
	// and may be matched; a released, non-common slot is free and must be
	// ignored by every membership, snapshot and announce path.
	inline bool IsTrackerSlotLive (const TrackerSlots & slots, size_t trackerID)
	{
		return trackerID < slots.size () && (slots[trackerID].isCommon || slots[trackerID].references > 0);
	}

	// Lowest slot a *new* announce URL may take. Returns nullopt when
	// every slot is live, so the caller must append or refuse at
	// MAX_NUM_TRACKERS.
	inline std::optional<size_t> FindReusableTrackerSlot (const TrackerSlots & slots)
	{
		for (size_t i = 0; i < slots.size (); i++)
			if (!slots[i].isCommon && !slots[i].references) return i;
		return std::nullopt;
	}

	// Pure admission decision for one announce URL. `existing` is the slot
	// that already holds the same URL (the caller compares normalized URLs
	// because it owns URL parsing); `trackerID` is the slot to use or
	// nullopt when the table is full. `existing` distinguishes a plain
	// reference increment from a slot that must be initialised first.
	struct TrackerSlotAdmission
	{
		std::optional<size_t> trackerID;
		bool existing = false;
	};

	inline TrackerSlotAdmission AdmitTrackerSlot (const TrackerSlots & slots, std::optional<size_t> existing)
	{
		// A live registration is never duplicated and never evicted.
		if (existing) return { *existing, true };
		// Reuse the lowest free slot so the slot count stays as small as
		// possible without ever renumbering a live entry.
		if (const auto reusable = FindReusableTrackerSlot (slots)) return { reusable, false };
		if (slots.size () < MAX_NUM_TRACKERS) return { slots.size (), false };
		return { std::nullopt, false };
	}

	inline void AcquireTrackerSlotReference (TrackerSlots & slots, size_t trackerID)
	{
		if (trackerID < slots.size ()) slots[trackerID].references++;
	}

	enum class TrackerSlotRelease
	{
		Invalid = 0, // no such slot, or its count is already zero
		Retained, // another holder (or the common flag) keeps the slot live
		Freed // the caller must clear the slot's announce URL
	};

	inline TrackerSlotRelease ReleaseTrackerSlotReference (TrackerSlots & slots, size_t trackerID)
	{
		if (trackerID >= slots.size ()) return TrackerSlotRelease::Invalid;
		auto & slot = slots[trackerID];
		if (!slot.references) return TrackerSlotRelease::Invalid;
		--slot.references;
		return (!slot.isCommon && !slot.references) ? TrackerSlotRelease::Freed : TrackerSlotRelease::Retained;
	}

	// Next announce time in monotonic milliseconds for one (torrent,
	// tracker).
	//
	// Dispatching a request is not a success: while `failurePending` is
	// set the bounded failure ladder (written by
	// Torrent::ReportTrackerFailure) owns the next attempt and must never
	// be overwritten by the tracker-advertised interval, which is floored
	// at MIN_TRACKER_ANNOUNCE_INTERVAL (15 minutes).
	// `scheduledFailureTime` is the retry time Torrent already holds; it
	// is honoured while it is still ahead of `now` and the ladder floor
	// applies otherwise. Jitter is bounded by the failure cap, so no
	// result exceeds MAX_TRACKER_FAILURE_BACKOFF (or a larger advertised
	// minimum).
	inline uint64_t NextTrackerDispatchTime (uint64_t now, bool failurePending, uint64_t scheduledFailureTime,
		int advertisedInterval, int minInterval, uint32_t jitter)
	{
		if (failurePending)
		{
			const int64_t floorMs = TrackerSchedule::FailureInterval (0, minInterval);
			const int64_t capMs = std::max<int64_t> (MAX_TRACKER_FAILURE_BACKOFF * 1000LL, minInterval);
			const int64_t remaining = scheduledFailureTime > now
				? static_cast<int64_t> (std::min<uint64_t> (scheduledFailureTime - now, static_cast<uint64_t> (capMs)))
				: floorMs;
			const int64_t wait = std::clamp<int64_t> (remaining + static_cast<int64_t> (jitter), floorMs, capMs);
			return now + static_cast<uint64_t> (wait);
		}
		const int64_t interval = std::max<int64_t> (advertisedInterval, MIN_TRACKER_ANNOUNCE_INTERVAL * 1000LL);
		return now + static_cast<uint64_t> (interval) + jitter;
	}

	/// Owns one I2P torrent session, its service-thread state and a
	/// separate disk service. Administrative snapshots and commands are
	/// posted to the tunnel service, which also owns a separate executor
	/// for payload IO.
	class TorrentsTunnel final : public i2p::client::I2PService
	{
	private:
		class DiskIOService : private i2p::util::RunnableServiceWithWork
		{
		public:
			DiskIOService ()
				: RunnableServiceWithWork ("TDiskIO")
			{
			}
			auto & GetService () { return GetIOService (); }
			void Start () { StartIOService (); }
			void Stop () { StopWorkAndFinishTasks (); }
		};

		using TrackerInfo = std::tuple<i2p::http::URL, bool, uint64_t, uint64_t, uint16_t, uint32_t>;
		// (announce url, common, connection_id, connection expiration time in
		// monotonic milliseconds, connection from_port, consecutive datagram
		// transaction failures)

	public:
		TorrentsTunnel (std::string_view name, std::shared_ptr<i2p::client::ClientDestination> localDestination,
			std::string_view torrentsDir, std::string_view trackers = "", bool dht = true,
			std::string_view dhtFileName = "", bool isolatedStorage = false, TransferLimits limits = { },
			bool dedicatedTransient = false, LayeredTransferLimits layeredLimits = { },
			TrackerPolicyMode trackerPolicy = TrackerPolicyMode::Flat, bool openTrackers = false);
		~TorrentsTunnel () override;

		/// Start the tunnel service: load persisted DHT state, begin
		/// accepting inbound peer streams, enumerate the torrents directory
		/// on the disk service and arm transfer, tracker, keep-alive,
		/// reconnect and status timers. The service thread never
		/// walks the directory or opens a torrent file.
		/// @pre Serialize lifecycle calls; a restart follows completed
		///      service teardown, not merely a timed-out Stop() return.
		void Start () override;
		// Revokes inbound admission before queuing service teardown. Stop()
		// waits on an explicit per-run completion handshake for up to
		// TORRENTS_STOP_TIMEOUT, including when another caller already
		// requested teardown. The posted closure owns a shared reference and
		// completes the teardown on the service thread; Stop() never mutates
		// DHT, timers, accepted streams or torrent state from the caller's
		// thread. When the service is already stopped, teardown completes
		// synchronously because no service-domain owner can run. A false
		// IsStopComplete() result means the teardown is unjoined (pending,
		// failed, or refused by the service) and a restart must not follow.
		void Stop () override;
		/// True only when the current run is not running and has either no
		/// requested teardown or a successfully completed teardown handshake.
		bool IsStopComplete () const;
		auto & GetDiskIOService () { return m_DiskIOService.GetService (); };

		/// Obtain a bounded snapshot on the tunnel's Asio service thread.
		/// @pre Call from another thread: this method posts to the service
		///      and waits.
		/// @return nullopt if posting, execution or the bounded wait fails.
		std::optional<TorrentsSnapshot> GetControlSnapshot (std::chrono::milliseconds timeout, ControlPage page = { });
		/// Post an administrative command and wait at most @a timeout for
		/// its result. Expiry cancels a queued operation. If the service
		/// already admitted it, the outcome is unknown until refreshed.
		/// @pre Call from another thread to avoid blocking the service
		///      executor.
		TorrentCommandResult ExecuteControlCommand (const TorrentCommand & command, std::chrono::milliseconds timeout);
		/// Reserve a paused row for the current Android picker ticket.
		/// Call off the service thread, before requesting a provider grant.
		bool PreparePayloadMapping (uint64_t ticket, int id, uint64_t revision);
		/// Pin queued RPC work to the tunnel run as well as the listener.
		/// Generation zero is valid before the first start.
		std::optional<uint64_t> ControlGeneration () const
		{
			const auto generation = m_TransferGeneration.load ();
			if (m_Stopping) return std::nullopt;
			return generation;
		}

		const std::filesystem::path & GetTorrentsDir () const { return m_TorrentsDir; }
		/// Operator ceiling. Per-torrent snapshots carry the
		/// effective peer limit including geometry and rate.
		size_t PeerCeiling () const { return m_PeerCeiling.load (); }
		/// Presentation only. Never return credentials, query
		/// parameters or arbitrary paths from an announce URL.
		static std::string TrackerLabel (std::string_view address);
		/// Copy the complete URL under the registry mutex or
		/// return empty for a retired slot. Apply TrackerLabel
		/// before exposing the copy through an interface.
		std::string GetTrackerAnnounce (size_t id) const
		{
			std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
			return (IsTrackerSlotLive (m_TrackerSlots, id)) ? std::get<0> (m_Trackers[id]).to_string () : "";
		}
		// Registry slots are never renumbered, so this is the high-water mark
		// and may include free slots; callers must skip ids without an
		// announce.
		size_t GetNumTrackers () const
		{
			std::lock_guard<std::mutex> lock (m_TrackerRegistryMutex);
			return m_Trackers.size ();
		}
		/// Report whether a live tracker slot belongs to @a torrent and
		/// which announce-list tier it occupies. Returns nullopt when the
		/// slot is not this torrent's tracker, -1 for a configured/common
		/// endpoint or a primary announce outside the tier list, and the
		/// zero-based tier index otherwise. A private swarm reports only
		/// its primary tracker; an unannounced/paused torrent still reports
		/// its explicit membership.
		/// @pre Service-thread only: membership is service-owned state.
		///      The slot table and announce URL are read under one
		///      registry lock.
		std::optional<int> GetTorrentTrackerTier (size_t trackerID, const Torrent & torrent) const;
		// Resolves/creates the slot and increments its reference count;
		// returns the tracker id or -1 if not inserted.
		int AddTracker (std::string_view announce, bool isCommon);
		/// Admit common trackers on the service thread as one registry
		/// update. Invalid URLs, capacity refusal and exceptions leave
		/// the published registry and all stable slot IDs unchanged.
		bool AddCommonTrackers (std::span<const std::string_view> announces);
		std::shared_ptr<Torrent> FindTorrent (const Torrent::InfoHash & infoHash) const;
		std::shared_ptr<Torrent> FindTorrentByID (int id) const;
		std::vector<int> GetTorrentIDs () const;
		std::list<std::shared_ptr<Torrent>> GetTorrents () const;
		/// Parse, validate and insert a .torrent, or reject it without side
		/// effects. Trackers must be explicit I2P endpoints and a private
		/// torrent needs at least one; the download root is confined beneath
		/// the torrents directory before the session map is touched.
		/// The optional location failure and duplicate flags are borrowed
		/// synchronously. A duplicate reports the incumbent ID.
		/// @return (torrent, id > 0) on success, (nullptr, 0) on rejection.
		std::pair<std::shared_ptr<Torrent>, int> AddTorrent (
			std::string_view torrentFileContent, bool * locationFailure = nullptr, bool * duplicate = nullptr);
		/// Insert a BEP 9 magnet. Without metadata it yields a metadata-less
		/// stub whose files, trackers and privacy are validated only when the
		/// info dictionary arrives (UpdateTorrentInfo).
		std::pair<std::shared_ptr<Torrent>, int> AddMagnet (
			std::string_view magnet, bool * duplicate = nullptr); // return (torrent, id)
		// These import entry points marshal to the tunnel service thread.
		// A timed-out magnet import returns an empty pair.
		TorrentCommandResult AddTorrentFromRpc (std::string_view torrentFileContent);
		std::pair<std::shared_ptr<Torrent>, int> AddMagnetFromRpc (std::string_view magnet);
		/// Resolve one magnet on the service thread. Keep its original
		/// hash and expire list reviews before reserving payload paths.
		void UpdateTorrentInfo (std::shared_ptr<Torrent> torrent, std::string_view info);
		/// Remove one torrent. The instance is tombstoned immediately, its
		/// trackers/dials/candidates are retired and payload deletion (when
		/// requested) is delegated to the storage service. The infohash stays
		/// reserved until serialized cleanup succeeds, so a re-add before
		/// that point is refused rather than racing the old files.
		bool RemoveTorrent (int id, bool deleteFiles);
		void RemoveAllTorrents (bool deleteFiles);
		/// Transmission RPC already runs on the service. Missing IDs are
		/// ignored, and only an omitted ID selection means all torrents.
		bool RemoveTorrentsFromRpc (std::span<const int> ids, bool all, bool deleteFiles);
		bool StopTorrent (int id);
		void StopAllTorrents ();
		bool StartTorrent (int id);
		void StartAllTorrents ();
		bool ReannounceTorrent (int id);
		void ReannounceAllTorrents ();
		void ConnectToNewPeers (std::shared_ptr<Torrent> torrent, std::unordered_set<i2p::data::IdentHash> & newPeers,
			PeerConnectionOrigin origin);
		// Dial candidates admitted by PEX/DHT. Service-thread only: the table
		// owns dedupe/expiry/backoff, so a hostile peer cannot restart a dial
		// storm by re-advertising the same destinations.
		void DrainPeerCandidates (std::shared_ptr<Torrent> torrent, uint64_t now);
		// Network-thread entry point: copy a bounded raw datagram and post it
		// to the service thread. The service variant is the only one that
		// mutates DHT/tracker state.
		void HandleRecvFromI2PRawOnService (
			uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len);
		/// Safe raw datagram admission counters. They expose counts only,
		/// never frame bytes, endpoints or transaction identifiers.
		TorrentRawDatagramStats GetRawDatagramStats () const;
		void SendDHTPingQuery (const i2p::data::IdentHash & toIdent, uint16_t toPort);
		std::pair<uint16_t, uint16_t> GetDHTPorts () const
		{
			return { m_DHT ? m_DHT->GetPort () : 0, m_DHT ? m_DHT->GetRPort () : 0 };
		}
		bool SupportsDHT () const { return m_DHT && m_DHT->IsListening (); }
		const std::unique_ptr<TorrentsDHT> & GetDHT () const { return m_DHT; }

		const char * GetName () const override { return m_Name.c_str (); }

	private:
		friend class PeerConnection;
		friend class TorrentsDHT;
		void ScheduleTransfers (bool limited);
		void RunTransfers ();
		// One completion handshake belongs to one stop request of one run.
		// The service-thread closure and any concurrent Stop() caller share
		// this owner; a later Start() installs a fresh handshake.
		struct StopCompletion
		{
			std::mutex mutex;
			std::condition_variable changed;
			bool requested = false;
			bool completed = false;
			bool failed = false;
		};
		enum class StopWaitResult
		{
			Completed,
			Failed,
			Pending
		};
		bool ClaimStopCompletion (std::shared_ptr<StopCompletion> & completion);
		StopWaitResult WaitForStopCompletion (
			const std::shared_ptr<StopCompletion> & completion, std::chrono::milliseconds timeout);
		void CompleteStop (const std::shared_ptr<StopCompletion> & completion, bool success);
		void StopOnService ();
		std::optional<TorrentsSnapshot> BuildControlSnapshot (ControlPage page);
		// Service-only. Retain the order of IDs, never the filter,
		// names or transfer owners. Membership follows m_ListRevision.
		struct OrderedList
		{
			uint64_t cursor = 0, revision = 0, created = 0;
			bool descending = false;
			std::string order;
			std::vector<int> ids;
		};
		std::array<OrderedList, 4> m_OrderedLists { };
		size_t m_NextList = 0;
		uint64_t m_ListBudgetStart = 0;
		unsigned m_ListQueries = 0;
		bool SelectOrdered (const ControlPage & page, ControlSlice & slice,
			std::vector<std::pair<int, std::shared_ptr<Torrent>>> & selected);
		TorrentCommandResult ExecuteControlCommandOnService (const TorrentCommand & command);
		bool PreparePayloadMappingOnService (uint64_t ticket, int id, uint64_t revision);
		bool QueuePayloadRecheck (const std::shared_ptr<Torrent> & torrent);
		TorrentCommandResult QueueTorrentCreation (const TorrentCommand & command);
		void LoadTorrentAdminState (const std::shared_ptr<Torrent> & torrent);
		void SaveTorrentAdminState (const std::shared_ptr<Torrent> & torrent, bool final = false);
		// Service-thread discovery waits for durable recovery authority and
		// payload verification. Injected actions run synchronously, letting
		// policy regressions exercise the production gate without sockets.
		bool CanDiscoverTorrent (const std::shared_ptr<Torrent> & torrent, bool initialDiscovery = false) const;
		bool DispatchInitialDiscovery (const std::shared_ptr<Torrent> & torrent,
			const std::function<void ()> & trackers, const std::function<void ()> & dht);
		void DiscoverAddedTorrent (const std::shared_ptr<Torrent> & torrent);
		std::pair<std::shared_ptr<Torrent>, int> AddMagnetState (
			const TorrentMagnetState & state, bool restoring, bool * duplicate = nullptr);

		// True when path is lexically inside m_TorrentsDir and neither the
		// root nor any component in between is a symlink. Existing leaves
		// must be regular files, or directories when allowDirectoryLeaf is
		// set. Missing components are allowed for files that will be
		// created, but are rechecked before use.
		bool IsContainedPath (const std::filesystem::path & path, bool allowDirectoryLeaf) const;
		// Set the download root from the torrent's sanitized name only after
		// proving that it remains under m_TorrentsDir. This rejects a
		// malicious/legacy name before it can enter the session map.
		bool SetTorrentPathWithinRoot (const std::shared_ptr<Torrent> & torrent) const;
		std::string GetDisplayFilePath (const std::filesystem::path & path) const;

		void Accept ();

		// Service-only, per-run admission. Saturation ignores
		// untracked senders without evicting active penalties.
		struct ProtocolBackoff
		{
			static constexpr uint64_t Window = 900;
			struct Fault
			{
				i2p::data::IdentHash peer;
				uint64_t first = 0, last = 0;
				unsigned strikes = 0;
			};
			std::array<Fault, 256> faults { };
			uint64_t rejected = 0;
			void Expire (uint64_t now);
			void Record (const i2p::data::IdentHash & peer, uint64_t now);
			bool Reject (const i2p::data::IdentHash & peer, uint64_t now);
		};
		ProtocolBackoff m_ProtocolBackoff;
		// Each registration owns a distinct generation. Registration runs
		// in the destination service domain after startup. Revocation shares
		// the mutex held across handler publication and initial receive.
		struct InboundAcceptGeneration
		{
			std::mutex mutex;
			bool active = true;
		};
		i2p::stream::StreamingDestination::Acceptor CreateInboundAcceptor ();
		void RevokeInboundAccepts ();
		std::mutex m_InboundAcceptMutex;
		// Registration closes synchronously, before service teardown runs.
		bool m_InboundAcceptStopped = true;
		std::shared_ptr<InboundAcceptGeneration> m_InboundAcceptGeneration;
		// Outbound authority spans a run, independently of acceptor changes.
		// Lock order is publication mutex, then generation admission mutex.
		std::shared_ptr<InboundAcceptGeneration> m_PeerDialGeneration;
		void StartPeerDials ();
		// Dispatch rollback retires only its exact run and torrent instance.
		struct PeerDialReservation
		{
			std::shared_ptr<InboundAcceptGeneration> generation;
			std::weak_ptr<Torrent> torrent;
			uint64_t dial = 0;
		};
		void RetireUnsubmittedDial (const PeerDialReservation & reservation);
		void DispatchPeerDial (
			std::shared_ptr<Torrent> torrent, const i2p::data::IdentHash & peer, PeerConnectionOrigin origin);
		i2p::client::StreamRequestComplete CreatePeerDialCompletion (std::shared_ptr<Torrent> torrent,
			const i2p::data::IdentHash & peer, PeerConnectionOrigin origin,
			PeerDialReservation * reservation = nullptr);
		// Enumerate and read the configured torrent directory on the storage
		// service. Parsing/insertion is posted back to the network service;
		// the network thread never walks the directory or opens a file.
		void LoadInitialTorrents ();
		// Compile-time fixture access without starting listeners or workers.
		friend struct TorrentRecoveryTestAccess;
		friend struct TorrentInboundAcceptTestAccess;
		friend struct TorrentDiscoveryTestAccess;
		bool ReadTorrentFileForControl (
			const std::filesystem::path & path, std::vector<uint8_t> & content, std::string & error);
		bool SaveTorrentFile (std::shared_ptr<Torrent> torrent, const std::string & content);
		// Disk-domain durability, never inferred from a successful read.
		void RecordResolvedPersistence (const std::shared_ptr<Torrent> & torrent, bool metainfo);
		// Disk-phase observation plan for one torrent initialization.
		// Built without mutating Torrent, TorrentFile or Piece state; the
		// service commit applies the complete plan after authority checks.
		struct TorrentInitFilePlan
		{
			std::shared_ptr<TorrentFile> file;
			std::filesystem::path fullPath;
			std::filesystem::path rootDir;
			bool padding = false;
			bool present = false;
			bool isPart = false;
			bool setPart = false;
			bool setRootDir = false;
			bool clearPath = false;
		};
		struct TorrentInitPlan
		{
			Torrent::InfoHash hash { };
			std::weak_ptr<Torrent> instance;
			uint64_t generation = 0;
			bool malformed = false;
			bool error = false;
			bool documentStorage = false;
			bool manageCapacity = false;
			bool announceAllowed = false;
			bool installResumePersistence = false;
			bool scratchRequested = false;
			bool scratchCreated = false;
			bool resumeComplete = false;
			bool resumeInvalid = false;
			bool removeResume = false;
			std::shared_ptr<TorrentPayloadStorage> payload;
			std::shared_ptr<TorrentStorageWorker> storageWorker;
			std::shared_ptr<PieceScratch> scratch;
			std::filesystem::path relativeResumePath;
			std::vector<TorrentInitFilePlan> files;
			std::optional<std::vector<uint8_t>> resumeBitfield;
		};
		enum class TorrentInitCheckpoint
		{
			ResumeInstalled,
			FilesApplied,
			ScratchInstalled
		};
		void (*m_TorrentInitCheckpointForTesting) (TorrentInitCheckpoint, const Torrent &) = nullptr;
		/// Disk phase: inspect paths, existing payload files and resume
		/// state without mutating the live torrent or its files. Probe
		/// operations are read-only observation; POSIX two-link recovery
		/// is the only storage mutation and keeps the storage owner.
		TorrentInitPlan BuildTorrentInitPlan (const std::shared_ptr<Torrent> & torrent);
		/// Service phase: validate the generation and exact live instance,
		/// install resume persistence and capabilities, apply all planned
		/// file/part/path state, then clear the capacity gate in one place.
		/// @pre Call on the tunnel service thread, never on a disk worker.
		void CommitTorrentInitPlan (std::shared_ptr<Torrent> torrent, TorrentInitPlan plan);
		/// Single assignment point for the initialization admission gate.
		void SetTorrentInitCapacity (Torrent & torrent, bool managed);
		/// Disk entry point: build the observation plan on the calling disk
		/// service and post the live-checked commit to the service thread.
		/// All failure, malformed, containment and stale paths resolve the
		/// capacity gate through CommitTorrentInitPlan.
		void InitTorrentFiles (std::shared_ptr<Torrent> torrent);
		void QueueCapacityCheck (const std::shared_ptr<Torrent> & torrent);
		void ResumeWithCapacity (const std::shared_ptr<Torrent> & torrent);
		std::pair<int, bool> InsertTorrent (std::shared_ptr<Torrent> torrent, bool * locationFailure = nullptr);
		TorrentCommandResult ImportOnService (std::string_view content);
		void RefreshGrantEpochLocked ();
		enum class RemovalResult
		{
			Queued,
			Missing,
			Stale,
			Busy
		};
		struct Removal
		{
			int id;
			std::shared_ptr<Torrent> torrent;
			std::shared_ptr<TorrentGrant> grant;
			bool deleteFiles;
		};
		// Compare under the membership lock that also tombstones the
		// selected owners. A zero revision is reserved for legacy calls.
		RemovalResult RemoveAtRevision (std::span<const int> ids, bool all, bool deleteFiles, uint64_t revision);
		void DispatchRemovals ();
		void AbandonRemovals ();
		void RemoveOnService (const std::shared_ptr<Removal> & removal);
		bool RemoveOnDisk (const Removal & removal, bool hasMetadata);
		bool QueueTransferAction (std::optional<int> id, TorrentCommandKind action);
		int FindTorrentID (std::shared_ptr<Torrent> torrent) const; // 0 if not found
		bool CreateAndReserveFile (const std::filesystem::path & filePath, size_t reserve);
		void CompleteTorrent (std::shared_ptr<Torrent> torrent);
		void StopTorrent (std::shared_ptr<Torrent> torrent);
		bool IsTorrentTracker (size_t trackerID, const Torrent & torrent) const;
		bool IsOpenTrackerSlot (size_t trackerID) const;
		bool RequestTracker (size_t trackerID, std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event);
		void RequestTorrentTrackers (std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event);
		// Ordered policy is an opt-in BEP 12 extension. Flat is the default
		// and keeps announce-all behavior. Policy state is service-thread
		// only and is reset by tracker edit, removal, stop and restart.
		void EnsureOrderedTrackerPolicy (const std::shared_ptr<Torrent> & torrent);
		std::vector<std::vector<size_t>> BuildOrderedTrackerTiers (const Torrent & torrent) const;
		bool TrackerAllowedByPolicy (
			const std::shared_ptr<Torrent> & torrent, size_t trackerID, TrackerAnnounceEvent event);
		void NoteTrackerSuccess (const std::shared_ptr<Torrent> & torrent, size_t trackerID);
		void NoteTrackerPolicyFailure (const std::shared_ptr<Torrent> & torrent, size_t trackerID);
		void NoteTrackerFailure (const std::shared_ptr<Torrent> & torrent, size_t trackerID, std::string_view reason);
		void ResetTrackerPolicy (const Torrent::InfoHash & infoHash);
		void ResetAllTrackerPolicies ();
		uint64_t NextTrackerPolicySeed (const Torrent & torrent);
		// Service-thread propagation of validated public tracker peers into
		// the local I2P DHT swarm record (bounded, never network-thread).
		void AdmitTrackerPeersToDHT (const std::shared_ptr<Torrent> & torrent, size_t trackerID);
		void ProcessTrackerRequestsForTorrent (
			const std::shared_ptr<Torrent> & torrent, uint64_t ts, uint64_t nowEpoch);
		void TrackerRequestSent (const boost::beast::error_code & ecode, size_t bytes_transferred,
			std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
			std::shared_ptr<boost::beast::http::request<boost::beast::http::string_body>> req,
			const TrackerRequestKey & key, uint64_t authority);

		// Tracker registry and single-flight bookkeeping. Every helper below
		// is service-thread only; the announce URL table, the slot table, the
		// membership map and the in-flight registry move together. The first
		// three also take m_TrackerRegistryMutex because the RPC-facing
		// getters read the same slot table from another thread. Validates an
		// announce URL and resolves it to its slot. `create` may admit the
		// URL into the lowest free slot (or append) without changing any
		// reference count. Hold a reference across asynchronous use.
		std::optional<size_t> ResolveTrackerSlot (std::string_view announce, bool isCommon, bool create);
		// Resolve against the supplied tables with the registry lock held.
		std::optional<size_t> ResolveTrackerSlotLocked (std::string_view announce, bool isCommon, bool create,
			std::vector<TrackerInfo> & trackers, TrackerSlots & slots);
		void AcquireTrackerSlot (size_t trackerID);
		// Each in-flight request holds one additional live slot.
		bool PinTrackerSlot (size_t trackerID);
		// Decrements one membership. A non-common slot whose count reaches
		// zero becomes free (its announce is cleared) and may be reused
		// later.
		bool ReleaseTrackerSlot (size_t trackerID);
		// Releases every slot this torrent's membership holds, exactly once.
		void ReleaseTorrentTrackers (const Torrent::InfoHash & infoHash);
		// Recomputes the membership of one torrent from its current announce
		// and tier list. Retained slots keep their index, so torrent-side
		// tracker statistics stay bound to the same URL; dropped slots are
		// released.
		void RegisterTorrentTrackers (Torrent & torrent, bool initial = false);
		// The catalog owns one reference per slot. Each admitted
		// torrent pins its own copy until its membership is released.
		using Catalog = std::vector<TrackerCatalogEntry>;
		// Resolve a revision-bound selection or check a literal URL.
		bool ResolveCatalogTracker (std::string & endpoint, bool privateTorrent) const;
		std::optional<Catalog> ReserveCatalog (std::string_view input);
		void PublishCatalog (Catalog slots, bool saved);
		TorrentCommandResult EditCatalog (const TorrentCommand & command);
		Catalog m_Catalog;
		uint64_t m_CatalogRevision = NextPageRevision ();
		bool m_CatalogError = false;
		Catalog m_ReservedCatalog;
		std::shared_ptr<std::atomic<int>> m_CatalogWrite;

		// Paused previews retain the exact bytes that were parsed.
		// No network or payload membership exists until approval.
		struct InboxCursor;
		struct InboxJob;
		struct InboxItem
		{
			Torrent::InfoHash hash;
			InboxPreview preview;
			std::vector<uint8_t> bytes;
		};
		TorrentCommandResult EditInbox (const TorrentCommand & command);
		void PollInbox ();
		bool InboxFull () const;
		void StageInbox (std::vector<uint8_t> bytes);
		std::vector<InboxItem> m_Inbox;
		std::set<Torrent::InfoHash> m_InboxSeen;
		std::shared_ptr<InboxCursor> m_InboxCursor;
		std::shared_ptr<InboxJob> m_InboxJob;
		uint64_t m_InboxRevision = NextPageRevision (), m_InboxNext = 0;
		bool m_InboxEnabled = false, m_InboxError = false, m_InboxClose = false;

		// Admit one HTTP announce. Returns false when the same (torrent,
		// slot) already has a request in flight or the tunnel cap is reached.
		bool AcquireTrackerRequest (const TrackerRequestKey & key, const std::shared_ptr<Torrent> & torrent);
		void ReleaseTrackerRequest (const TrackerRequestKey & key, uint64_t authority);
		void CancelTrackerRequests (const Torrent::InfoHash & infoHash);
		void CancelAllTrackerRequests ();
		void ScheduleTrackerRequestDeadline (const TrackerRequestKey & key, uint64_t authority);
		void MarkTrackerRequestFastStopped (const TrackerRequestKey & key, uint64_t authority);
		void HandleTrackerRequestTimeout (const TrackerRequestKey & key, uint64_t authority);
		using TrackerResponseParser = boost::beast::http::response_parser<boost::beast::http::string_body>;
		void ReadTrackerResponse (const TrackerRequestKey & key, uint64_t authority,
			std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
			std::shared_ptr<TrackerResponseParser> parser, std::shared_ptr<TrackerHttpReadBuffer> buf);
		void HandleTrackerResponseRead (const boost::system::error_code & ecode, size_t bytesRead,
			std::shared_ptr<i2p::client::BoostAsyncStream> httpStream, std::shared_ptr<Torrent> torrent,
			std::shared_ptr<TrackerResponseParser> parser, std::shared_ptr<TrackerHttpReadBuffer> buf,
			const TrackerRequestKey & key, uint64_t authority);
		void FinishTrackerResponse (const TrackerRequestKey & key, uint64_t authority,
			const std::shared_ptr<i2p::client::BoostAsyncStream> & httpStream, const std::shared_ptr<Torrent> & torrent,
			const TrackerResponseParser & parser, bool accepted);

		enum class TimerSlot : size_t
		{
			TrackerCheck,
			KeepAlive,
			Reconnect,
			StatusUpdate,
			Count
		};
		using TimerAction = std::function<void (TorrentsTunnel &, const boost::system::error_code &)>;
		using TimerCallback = std::function<void (const boost::system::error_code &)>;
		TimerCallback MakeTimerCallback (TimerSlot slot, TimerAction action);
		void ScheduleTimer (
			boost::asio::steady_timer & timer, std::chrono::milliseconds delay, TimerSlot slot, TimerAction action);

		void ScheduleTrackerRequestsCheck ();
		void HandleTrackerRequestsCheckTimer (const boost::system::error_code & ecode);

		void ScheduleKeepAliveCheck ();
		void HandleKeepAliveCheckTimer (const boost::system::error_code & ecode);

		void ScheduleReconnectCheck ();
		void HandleReconnectCheckTimer (const boost::system::error_code & ecode);

		void ScheduleStatusUpdate ();
		void HandleTorrentsStatusUpdateTimer (const boost::system::error_code & ecode);

		void ConnectToPeer (
			std::shared_ptr<Torrent> torrent, const i2p::data::IdentHash & peer, PeerConnectionOrigin origin);
		size_t ConnectToPeers (std::shared_ptr<Torrent> torrent);
		size_t ConnectToPeers (std::shared_ptr<Torrent> torrent, size_t trackerID);
		void UpdatePeersPerPiece (std::shared_ptr<Torrent> torrent);

		// Peer accounting on the service thread. CountPeerHandlers() covers
		// every PeerConnection, including inbound streams that have not
		// completed a handshake yet, so the global bound cannot be bypassed
		// by opening streams without announcing a torrent.
		size_t CountPeerHandlers ();
		size_t PendingFor (const Torrent & torrent) const;
		size_t PeerRoom (Torrent & torrent) const;
		void ApplyPeerLimit (Torrent & torrent) const;
		// Service-thread layered shaping wiring. Config-only rates are
		// fixed at tunnel construction; per-torrent and per-peer buckets
		// stay on their owning service objects and are never persisted.
		void ConfigureTorrentLayeredLimits (Torrent & torrent) const;
		void ConfigurePeerLayeredLimits (PeerConnection & peer) const;
		bool CanDial (Torrent & torrent);
		void FinishDial (uint64_t dial);
		void ExpireDials (uint64_t now);
		// One piece per storage-service job, chained through the service
		// thread so tracker, control and peer work keeps running in between.
		void ScheduleLocalVerification (const std::shared_ptr<Torrent> & torrent);
		void VerifyNextLocalPiece (const std::shared_ptr<Torrent> & torrent);

		// Exact RAW ports share admission and executor limits.
		// A DHT restart revokes its own posts even while this tunnel
		// and its tracker listener remain active.
		i2p::datagram::DatagramDestination::ReceiverRegistration ClaimRawDatagramReceiver (
			const std::shared_ptr<i2p::datagram::DatagramDestination> & destination, uint16_t port,
			const std::shared_ptr<DHTServiceState> & dht = { });
		void RegisterRawDatagramReceiver (const std::shared_ptr<i2p::datagram::DatagramDestination> & destination);
		void ResetTrackerReceiver ();
		std::shared_ptr<i2p::datagram::DatagramDestination> TrackerDatagrams (uint16_t fromPort) const;
		void HandleRecvFromI2PRaw (uint8_t protocol, uint16_t fromPort, uint16_t toPort,
			const uint8_t * buf, size_t len, uint64_t generation, const std::shared_ptr<DHTServiceState> & dht = { });
		void ConnectToDatagramTracker (size_t trackerID, std::string_view dest, uint16_t port,
			std::shared_ptr<Torrent> torrent = nullptr, TrackerAnnounceEvent event = eTrackerAnnounceEventNone);
		void HandleConnectResponse (const uint8_t * buf, size_t len, uint16_t fromPort, uint16_t toPort);
		void HandleErrorResponse (const uint8_t * buf, size_t len, uint16_t fromPort, uint16_t toPort);
		void HandleAnnounceResponse (const uint8_t * buf, size_t len, uint16_t fromPort, uint16_t toPort);
		bool SendAnnounceToDatagramTracker (size_t trackerID, uint64_t connectionID, std::shared_ptr<Torrent> torrent,
			std::string_view dest, uint16_t port, uint16_t fromPort, TrackerAnnounceEvent event,
			uint64_t requestDeadline = 0);

	private:
		std::string m_Name;
		std::filesystem::path m_TorrentsDir;
		// Resolved at initialization for reservation comparisons only.
		std::shared_ptr<const std::filesystem::path> m_ReservationRoot;
		// Flat is the default; ordered is an explicit BEP 12 opt-in.
		// Open trackers default false so explicit-tracker audiences are
		// never broadened silently, and private torrents never use them.
		TrackerPolicyMode m_TrackerPolicyMode = TrackerPolicyMode::Flat;
		bool m_OpenTrackers = false;
		std::vector<TrackerInfo> m_Trackers;
		// Slot state parallel to m_Trackers; both vectors always have the
		// same size and index i in one describes index i in the other. The
		// mutex serializes the public RPC-facing getters against
		// service-thread slot creation, recycling and release; it is never
		// held across a stream, timer or torrent operation.
		mutable std::mutex m_TrackerRegistryMutex;
		TrackerSlots m_TrackerSlots;
		uint64_t m_NextTrackerGeneration = 1;
		// Service-thread ordered-mode state keyed by torrent info hash.
		struct TrackerPolicyEntry
		{
			TrackerTierPolicy policy;
			uint64_t revision = 0;
		};
		std::map<Torrent::InfoHash, TrackerPolicyEntry> m_TrackerPolicies;
		// Bumped by common/catalog tracker edits on any thread; service-
		// thread policy entries rebuild lazily when it changes.
		std::atomic<uint64_t> m_TrackerPolicyRevision { 0 };
		// Test seam: deterministic seed source instead of destination RNG.
		uint64_t (*m_TrackerPolicySeedForTesting) () = nullptr;
		void (*m_TrackerAppendCheckpointForTesting) () = nullptr;
		// Test seam: observe a pending UDP tracker announce without a
		// datagram destination or address-book lookup.
		void (*m_DatagramAnnounceForTesting) (size_t, uint64_t, const Torrent *, uint16_t, TrackerAnnounceEvent)
			= nullptr;
		// Test seam: accept and observe each serialized UDP tracker datagram
		// (including retransmissions) without a live destination. Returning
		// false simulates a synchronous send failure.
		bool (*m_DatagramSendForTesting) (size_t, bool, uint32_t, const uint8_t *, size_t, uint16_t, uint16_t)
			= nullptr;
		enum class RegistryCheckpoint
		{
			WantedNode,
			MembershipVector,
			MembershipNode,
			TorrentID,
			TrackersReady,
			PeerDialCompletion,
			PeerDialAddress,
			PeerDialDispatch,
			TrackerTimer,
			TrackerWait,
			TrackerParameters,
			TrackerDispatch,
			Removal,
			StartupRestoreLimits
		};
		void (*m_RegistryCheckpointForTesting) (RegistryCheckpoint) = nullptr;
		friend struct TorrentAdmissionTestAccess;
		friend struct TrackerPolicyTestAccess;
		// Registry slots referenced by one torrent membership. Indexed by
		// info hash so removal releases exactly one reference per membership
		// even when the torrent's tier list or instance is already gone.
		std::map<Torrent::InfoHash, std::vector<size_t>> m_TrackerMemberships;
		// One staged metainfo write per session. The candidate owns
		// one extra reference per slot until publication or abort.
		struct TrackerEdit
		{
			std::shared_ptr<Torrent> owner;
			Torrent::TrackerTiers tiers;
			std::string primary;
			int primaryID = -1;
			std::vector<size_t> slots;
			std::atomic<int> outcome { 0 };
		};
		std::shared_ptr<TrackerEdit> m_TrackerEdit;
		TorrentCommandResult EditTracker (const TorrentCommand & command);
		void PublishTrackerEdit (bool abort = false);
		bool EditingTrackers (const std::shared_ptr<Torrent> & torrent) const
		{
			return m_TrackerEdit && m_TrackerEdit->owner == torrent;
		}
		std::map<Torrent::InfoHash, std::shared_ptr<Torrent>> m_Torrents;
		std::map<int, std::weak_ptr<Torrent>> m_TorrentsByID;
		uint64_t m_ListRevision = NextPageRevision (); // m_TorrentsMutex
		uint64_t m_GrantEpoch = 0; // m_TorrentsMutex
		mutable std::mutex m_TorrentsMutex;
		// The disk queue borrows the admitted job. A null value retains
		// the hash quarantine after abandoned or failed cleanup.
		std::map<Torrent::InfoHash, std::shared_ptr<Removal>> m_RemovingTorrents; // m_TorrentsMutex
		// Held under m_TorrentsMutex through serialized removal. The
		// process registry is a leaf lock shared across tunnel roots.
		struct PathLease;
		struct PathClaims
		{
			std::shared_ptr<PathLease> state, payload;
		};
		std::map<Torrent::InfoHash, PathClaims> m_PathLeases;
		// Native callers may revoke an owner outside the service thread.
		// Shutdown takes these jobs before stopping the disk worker.
		std::list<std::shared_ptr<Removal>> m_PendingRemovals; // m_TorrentsMutex
		bool ReservePayloadLocked (const std::shared_ptr<Torrent> & torrent);
		boost::asio::steady_timer m_TrackerRequestsCheckTimer, m_KeepAliveCheckTimer, m_ReconnectCheckTimer,
			m_TorrentsStatusUpdateTimer, m_TransferTimer;
		std::array<uint64_t, static_cast<size_t> (TimerSlot::Count)> m_TimerWaits { };
		friend struct TorrentTimerTestAccess;
		void UpdatePoolDemand (uint64_t now);
		bool WakePool ();
		TorrentIdlePolicy m_IdlePolicy;
		uint64_t m_IdleRevision = NextPageRevision ();
		bool m_IdleCapable = false, m_IdleEnabled = false, m_Waking = false;
		void ApplyLimits (TransferLimits limits, bool persisted, bool clamped);
		void RestoreLimits (const std::optional<std::string> & record);
		const TransferLimits m_ConfiguredLimits;
		const LayeredTransferLimits m_ConfiguredLayeredLimits;
		TransferLimits m_TransferLimits, m_ProposedLimits;
		std::shared_ptr<std::atomic<int>> m_LimitsWrite;
		bool m_LimitsError = false, m_LimitsPersisted = false, m_LimitsClamped = false;
		bool m_ProposedClamped = false, m_LimitsConfigured = true;
		std::atomic<size_t> m_PeerCeiling { MAX_PEERS_PER_TORRENT };
		uint64_t m_LimitsRevision = NextPageRevision ();
		TransferBudget m_DownloadBudget, m_UploadBudget;
		TransferOrder m_DownloadOrder, m_UploadOrder, m_SlotOrder;
		uint64_t m_TransferTurn = 0;
		uint32_t m_ActiveUploadSlots = 0;
		std::atomic<uint64_t> m_TransferGeneration { 0 };
		uint64_t m_TransferWait = 0; // service-thread timer identity
		DiskIOService m_DiskIOService;
		bool m_UseIsolatedStorage = false;
		std::shared_ptr<TorrentStorageWorker> m_StorageWorker;
		// Guard scratch publication between disk planning and service
		// commit/stop. Piece pointers are still installed under Piece locks.
		std::mutex m_PieceScratchMutex;
		std::shared_ptr<PieceScratch> m_PieceScratch;
		std::shared_ptr<TorrentStorageWorker> m_DHTStorageWorker;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_RawDatagramReceiver;
		std::weak_ptr<i2p::datagram::DatagramDestination> m_TrackerDatagrams;
		uint16_t m_TrackerReplyPort = 0;
		std::shared_ptr<RawDatagramAdmission> m_RawDatagramAdmission;
		struct DatagramTrackerRequest
		{
			size_t trackerID = 0;
			uint16_t fromPort = 0;
			std::weak_ptr<Torrent> torrent;
			uint64_t started = 0;
			bool connect = false;
			TrackerAnnounceEvent event = eTrackerAnnounceEventNone;
			uint64_t trackerGeneration = 0;
			// Additional announce events queued behind a connect handshake.
			std::vector<std::pair<std::weak_ptr<Torrent>, TrackerAnnounceEvent>> pending;
			// Exact serialized request bytes and correlation fields so a
			// retransmission repeats the same transaction ID and payload.
			std::vector<uint8_t> payload;
			uint32_t transactionID = 0;
			uint64_t connectionID = 0;
			i2p::data::IdentHash destination { };
			uint16_t toPort = 0;
			uint64_t deadline = 0; // phase expiry in monotonic milliseconds
			uint64_t requestDeadline = 0; // overall connect+announce budget
			uint64_t nextResend = 0;
			uint32_t resends = 0;
			// A replacement attempt revokes a queued copy still awaiting a route.
			std::shared_ptr<std::atomic<bool>> cancellation;
		};
		// Keep the transaction type even after the owner expires.
		// Every entry pins its tracker until response or retirement.
		using DatagramRequests = std::unordered_map<uint32_t, DatagramTrackerRequest>;
		DatagramRequests m_DatagramTrackerTransactions;
		bool AdmitDatagramRequest (uint32_t id, size_t trackerID, uint16_t fromPort,
			const std::shared_ptr<Torrent> & torrent, bool connect = false,
			TrackerAnnounceEvent event = eTrackerAnnounceEventNone);
		uint32_t NewTrackerTransactionID () const;
		bool SendDatagramTrackerTransaction (DatagramTrackerRequest & request);
		DatagramRequests::iterator RetireDatagramRequest (DatagramRequests::iterator it);
		DatagramRequests::iterator FailDatagramTrackerRequest (
			DatagramRequests::iterator it, bool incrementFailure, bool clearConnection, std::string_view reason);
		void ClearDatagramTrackerConnection (size_t trackerID);
		bool IsDatagramTrackerGeneration (size_t trackerID, uint64_t generation) const;
		uint32_t DatagramTrackerFailureCount (size_t trackerID) const;
		void IncrementDatagramTrackerFailure (size_t trackerID);
		void ResetDatagramTrackerFailure (size_t trackerID);
		void ExpireDatagramRequests (uint64_t now);
		// Per-request state of an HTTP announce that is still
		// airborne. The deadline timer is owned here; the stream is weak
		// because the tunnel service thread owns it until the write/read
		// completes.
		struct TrackerRequestState
		{
			std::shared_ptr<boost::asio::steady_timer> deadline;
			std::weak_ptr<i2p::stream::Stream> stream;
			std::weak_ptr<Torrent> torrent;
			uint64_t started = 0; // monotonic milliseconds
			uint64_t lastActivity = 0; // header/body progress clock
			TrackerHttpPhase phase = TrackerHttpPhase::Connect;
			bool fastStopped = false;
		};
		TrackerInflightRegistry<TrackerRequestState> m_TrackerRequests;
		std::unique_ptr<TorrentsDHT> m_DHT;
		std::atomic<bool> m_Stopping { false };
		std::atomic<bool> m_StartupRecoveryPending { false };
		mutable std::mutex m_StopCompletionMutex;
		std::shared_ptr<StopCompletion> m_StopCompletion = std::make_shared<StopCompletion> ();
		enum class SessionFile
		{
			Startup,
			Limits
		};
		static std::filesystem::path SessionPath (SessionFile file);
		std::optional<std::string> ReadSessionFile (SessionFile file);
		std::shared_ptr<std::atomic<int>> SaveSessionFile (SessionFile file, std::string content);
		TorrentStartupPolicy m_StartupPolicy, m_ProposedStartup;
		std::shared_ptr<std::atomic<int>> m_StartupWrite;
		uint64_t m_StartupRevision = NextPageRevision (), m_StartupAt = 0;
		bool m_ApplyingRecovery = false, m_StartupError = false, m_RecoveryOutstanding = false;
		bool m_HistoryDefault = false;
		void RestoreIntent (Torrent & torrent, bool stopped, bool restoring);
		void PumpRecovery (uint64_t now);
		std::map<Torrent::InfoHash, bool> m_MagnetRecoveryPause; // service domain
		struct ResolvedPersistence
		{
			std::weak_ptr<Torrent> owner;
			bool metainfo = false, settings = false;
		};
		std::map<Torrent::InfoHash, ResolvedPersistence> m_ResolvedPersistence; // disk domain
		// Outbound dials whose stream is still being established. Each entry
		// expires so a lost completion callback cannot leak a slot, and the
		// map is bounded by MAX_TOTAL_DIALS before a dial starts.
		struct PendingDial
		{
			std::weak_ptr<Torrent> torrent;
			uint64_t started = 0; // monotonic seconds
			i2p::data::IdentHash peer { }; // service-thread admission filter
		};
		std::unordered_map<uint64_t, PendingDial> m_PendingDials;
		uint64_t m_NextDialID = 1;
		struct AdminStateStatus
		{
			bool loaded = false;
			bool pending = false;
			bool dirty = false;
			// Meaningful only after a successful load or completed write.
			bool savedStopped = false;
			bool initialDiscoveryPending = false;
			bool initialDiscoveryReady = false;
			std::weak_ptr<Torrent> initialDiscoveryOwner;
			uint64_t generation = 0;
			uint64_t commentRevision = 0;
			TorrentHistory history;
			bool announceOnWake = false;
			uint64_t historySavedAt = 0;
			std::string error;
		};
		std::map<Torrent::InfoHash, AdminStateStatus> m_AdminState;

		struct CreationProgress
		{
			std::atomic<bool> cancelled { false };
			std::atomic<uint64_t> bytesDone { 0 }, totalBytes { 0 }, filesDone { 0 }, totalFiles { 0 };
		};
		std::shared_ptr<CreationProgress> m_CreationProgress;

		// One HTTP block per session, including all file fragments.
		struct WebBlock
		{
			std::shared_ptr<Torrent> torrent;
			RequestedBlockLease lease;
			size_t sourceIndex = 0;
			TorrentHttpReader::Clock::time_point deadline
				= TorrentHttpReader::Clock::now () + TorrentHttpReader::Timeout;
			std::vector<TorrentWebPart> parts;
			size_t next = 0;
			size_t networkBytes = 0;
			std::string bytes;
			std::shared_ptr<TorrentHttpReader> reader;
		};
		std::shared_ptr<Torrent> NextWebTorrent ();
		void ScheduleWebBlock (const std::shared_ptr<Torrent> & torrent);
		void ReadWebPart ();
		void FinishWebPart (std::shared_ptr<WebBlock> job, std::string bytes);
		void CancelWebBlock (bool failed);
		std::shared_ptr<WebBlock> m_WebBlock;
		std::vector<std::weak_ptr<Torrent>> m_WebQueue;
		uint64_t m_WebNext = 0;
		void MarkWebSourceUnusable (const std::shared_ptr<Torrent> & torrent, size_t index);

		// Complete public seeds keep one torrent-level comment discovery
		// state so outbound tracker/PEX/DHT dialing is allowed only while
		// the request interval has elapsed and peer/store headroom exists.
		struct CommentDiscoveryState
		{
			uint64_t lastRequested = 0; // monotonic seconds
			uint32_t unsupported = 0;
		};
		std::map<Torrent::InfoHash, CommentDiscoveryState> m_CommentDiscovery;
		bool NeedsCommentDiscovery (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds);
		void MarkCommentDiscoveryRequested (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds);
		void NoteCommentDiscoveryUnsupported (const std::shared_ptr<Torrent> & torrent, uint64_t nowSeconds);
		void ClearCommentDiscovery (const Torrent::InfoHash & infoHash);
		TorrentCommandResult FetchMetadata (const TorrentCommand & command);
		void PreviewMetadata (uint64_t job, std::string bytes);
		void ClearFetch ();
		std::shared_ptr<TorrentHttpReader> m_FetchReader;
		TorrentImportInfo m_Fetch { NextPageRevision (), 0, 0, "idle", { }, { } };
		uint64_t m_FetchNext = 0, m_FetchExpiry = 0;
		std::string m_FetchBytes;
		TorrentCreationInfo m_Creation;
	};

}
}

#endif

#endif // NO_TORRENTS

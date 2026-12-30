/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NetDbRequests.
 *
 * Tracks outstanding network-database lookups: retry limits, excluded
 * peers, exploratory and direct requests, completion callbacks, and
 * rejection of spoofed or replayed DatabaseSearchReply messages by
 * matching them to queried peers. Runs on a dedicated asio service with
 * randomized timers and a bounded pending-request map.
 *
 */

#ifndef NETDB_REQUESTS_H__
#define NETDB_REQUESTS_H__

#include <inttypes.h>
#include <atomic>
#include <mutex>
#include <optional>
#include <chrono>
#include <memory>
#include <random>
#include <functional>
#include <unordered_set>
#include <unordered_map>
#include <list>
#include <vector>
#include "Identity.h"
#include "RouterInfo.h"
#include "util.h"

namespace i2p
{
struct I2NPMessage;
struct DatabaseSearchReply;
namespace tunnel
{
	class InboundTunnel;
	struct TunnelMessageBlock;
}
namespace data
{
	const int MAX_NUM_REQUEST_ATTEMPTS = 5;
	const uint64_t MANAGE_REQUESTS_INTERVAL = 400; // in milliseconds
	const uint64_t MANAGE_REQUESTS_INTERVAL_VARIANCE = 300; // in milliseconds
	const uint64_t MIN_REQUEST_TIME = 1200; // in milliseconds
	const uint64_t MAX_REQUEST_TIME
		= MAX_NUM_REQUEST_ATTEMPTS * (MIN_REQUEST_TIME + MANAGE_REQUESTS_INTERVAL + MANAGE_REQUESTS_INTERVAL_VARIANCE);
	const uint64_t MIN_DIRECT_REQUEST_TIME = 600; // in milliseconds
	const uint64_t EXPLORATORY_REQUEST_INTERVAL = 55; // in seconds
	const uint64_t EXPLORATORY_REQUEST_INTERVAL_VARIANCE = 170; // in seconds
	const uint64_t DISCOVERED_REQUEST_INTERVAL = 360; // in milliseconds
	const uint64_t DISCOVERED_REQUEST_INTERVAL_VARIANCE = 540; // in milliseconds
	const uint64_t MAX_EXPLORATORY_REQUEST_TIME = 30000; // in milliseconds
	const uint64_t REQUESTED_DESTINATIONS_POOL_CLEANUP_INTERVAL = 191; // in seconds
	// Defensive bound on the request map. Java bounds each search to
	// MAX_PEERS_QUERIED = 40 and follows at most 2 *
	// SingleLookupJob.MAX_TO_FOLLOW = 16 hashes per DatabaseSearchReply,
	// but lookups are independent here. This cap keeps a floodfill
	// returning fabricated hashes from growing the map without limit while
	// still allowing far more concurrent lookups than a healthy router
	// needs.
	const size_t MAX_NUM_PENDING_REQUESTS = 4096;
	// Bounded exploratory referral queue. Java SearchJob deduplicates
	// followed peer hashes inside each search; this executor has one
	// shared queue for all exploratory replies, so an authenticated
	// queried peer must not be able to grow it or make the timer re-query
	// the same identity indefinitely.
	const size_t MAX_DISCOVERED_ROUTER_HASHES = 1024;
	// Search replies bypass the main netDb queue. Reserve space
	// independently of local callbacks and lookup completions.
	constexpr size_t MAX_QUEUED_SEARCH_REPLIES = 1024;
	// Bound per-request queried-peer bookkeeping used for reply
	// correlation and conservative profile lookup accounting. A normal
	// lookup makes at most MAX_NUM_REQUEST_ATTEMPTS attempts; the cap
	// also limits externally constructed RequestedDestination objects.
	const size_t MAX_TRACKED_REQUESTED_PEERS = 16;

	/// Wrap a netDb message once for a selected floodfill. The caller
	/// supplies an eligible target and must discard the send on failure.
	std::shared_ptr<I2NPMessage> WrapForFloodfill (
		const std::shared_ptr<const RouterInfo> & router, std::shared_ptr<I2NPMessage> message);

	/// Per-run RI history owned by the request executor. The
	/// first miss starts a fixed window. Hits never extend it.
	class RouterMissHistory
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr size_t Capacity = 1024;
		static constexpr auto Window = std::chrono::minutes (2);
		/// Best-effort bookkeeping. Allocation failure cannot
		/// suppress the lookup's completion callback.
		void Miss (const IdentHash & key, Clock::time_point now) noexcept;
		bool Suppressed (const IdentHash & key, Clock::time_point now);
		void Success (const IdentHash & key);
		void Trim (Clock::time_point now);
		void Clear ();
		/// Concurrent readers see only aggregate statistics.
		size_t Size () const { return m_Size.load (std::memory_order_relaxed); }
		uint64_t Hits () const { return m_Hits.load (std::memory_order_relaxed); }

	private:
		struct Entry
		{
			Clock::time_point until;
			unsigned misses;
		};
		std::unordered_map<IdentHash, Entry> m_Entries;
		std::atomic<size_t> m_Size { 0 };
		std::atomic<uint64_t> m_Hits { 0 };
	};

	class RequestedDestination
	{
	public:
		typedef std::function<void (std::shared_ptr<RouterInfo>)> RequestComplete;

		RequestedDestination (const IdentHash & destination, bool isExploratory = false, bool direct = true);
		~RequestedDestination ();

		const IdentHash & GetDestination () const { return m_Destination; };
		const std::unordered_set<IdentHash> & GetExcludedPeers () const { return m_ExcludedPeers; };
		int GetNumAttempts () const { return m_NumAttempts; };
		void ClearExcludedPeers ();
		bool IsExploratory () const { return m_IsExploratory; };
		// Permission for future attempts. A coalesced lookup can only
		// narrow it, independently of how the last attempt was sent.
		bool IsDirect () const { return m_IsDirect; };
		bool IsActive () const { return m_IsActive; };
		bool IsSentDirectly () const { return m_IsSentDirectly; };
		bool IsExcluded (const IdentHash & ident) const;
		// Peers this destination's lookup was actually sent to.
		// DatabaseSearchReply bodies carry a self-claimed sender hash; use
		// this to reject spoofed replies when the request tracker still knows
		// the queried sender.
		bool IsRequestedPeer (const IdentHash & ident) const { return m_RequestedPeers.count (ident) > 0; };
		bool HasRequestedPeers () const { return !m_RequestedPeers.empty (); };
		// Record the first DatabaseSearchReply accepted from a queried peer.
		// Returns false for a repeat so a replayed reply cannot consume every
		// retry slot of the same lookup.
		bool MarkReplyFromPeer (const IdentHash & ident)
		{
			return IsRequestedPeer (ident) && m_RepliedPeers.insert (ident).second;
		}
		uint64_t GetCreationTime () const { return m_CreationTime; };
		uint64_t GetLastRequestTime () const { return m_LastRequestTime; };
		/// The tunnel form returns a wrapped router message. Failure
		/// never consumes an attempt or switches to direct delivery.
		std::shared_ptr<I2NPMessage> CreateRequestMessage (
			std::shared_ptr<const RouterInfo>, std::shared_ptr<const i2p::tunnel::InboundTunnel> replyTunnel);
		std::shared_ptr<I2NPMessage> CreateRequestMessage (const IdentHash & floodfill);

		void AddRequestComplete (const RequestComplete & requestComplete)
		{
			m_RequestComplete.push_back (requestComplete);
		};
		void ResetRequestComplete () { m_RequestComplete.clear (); };
		void Success (std::shared_ptr<RouterInfo> r);
		void Fail ();

	private:
		friend class NetDbRequests;
		friend struct NetDbRequestTestAccess;
		bool TrackAttempt (const IdentHash & peer, const std::shared_ptr<const i2p::tunnel::InboundTunnel> & inbound);
		std::shared_ptr<I2NPMessage> BuildTunneledLookup (const i2p::tunnel::InboundTunnel & replyTunnel);
		bool AppendExploration (const std::shared_ptr<const RouterInfo> & floodfill,
			const std::shared_ptr<const i2p::tunnel::InboundTunnel> & inbound,
			std::vector<i2p::tunnel::TunnelMessageBlock> & messages);
		void InvokeRequestComplete (std::shared_ptr<RouterInfo> r);

	private:
		IdentHash m_Destination;
		bool m_IsExploratory, m_IsDirect, m_IsActive, m_IsSentDirectly;
		bool m_HadLocalDrop = false;
		// RI discovery may use direct bootstrap only until a pair
		// becomes available, including on retries and local drops.
		bool m_FromExploration = false;
		// Each queried peer keeps its own return route across retries.
		// An empty owner means direct. A retired tunnel retains its
		// owner identity and can never become a direct route.
		using ReplyTunnel = std::weak_ptr<const i2p::tunnel::InboundTunnel>;
		struct ReplyRoute
		{
			ReplyTunnel inbound;
			uint64_t registration;
		};
		std::unordered_map<IdentHash, ReplyRoute> m_RequestedPeers;
		std::unordered_set<IdentHash> m_ExcludedPeers, m_RepliedPeers;
		std::optional<IdentHash> m_LastPeer;
		// Indexed requests share only the executor's sequence counter,
		// without extending the service lifetime.
		std::shared_ptr<std::atomic<uint64_t>> m_ReplySequence;
		uint64_t m_Registration = 0;
		// Request-local hints only. Resolve against the live floodfill
		// index on each attempt, so verified replacements can qualify.
		std::vector<IdentHash> m_Referrals;
		size_t m_DiscoveryBudget = 2;
		std::chrono::steady_clock::time_point m_Deadline
			= std::chrono::steady_clock::now () + std::chrono::milliseconds (MAX_REQUEST_TIME);
		uint64_t m_CreationTime, m_LastRequestTime; // in milliseconds
		std::list<RequestComplete> m_RequestComplete;
		int m_NumAttempts;
	};

	/// Runs router lookups and exploratory requests on a dedicated
	/// executor. Submission, search replies and completion notifications
	/// are queued there so request state is managed in one place.
	class NetDbRequests : public std::enable_shared_from_this<NetDbRequests>, private i2p::util::RunnableServiceWithWork
	{
	public:
		NetDbRequests ();
		~NetDbRequests ();

		/// The shared service's lifecycle owner serializes Start and
		/// Stop outside the request thread and completion callbacks.
		void Start ();
		/// Close admission, join before timer cancellation and drain
		/// rejected work before releasing the request pool.
		void Stop ();
		/// Whole optional refresh passes skipped in this run.
		uint64_t GetSkippedRefreshes () const { return m_SkippedRefreshes.load (std::memory_order_relaxed); }
		/// Aggregate RI miss history. Do not expose keys.
		const RouterMissHistory & GetMissHistory () const { return m_Misses; }

		/// Notify a successful store. Null or mismatched results
		/// have no authority over the current lookup attempt.
		/// `responder` is the authenticated direct Store sender when
		/// known; unknown/ambiguous multi-peer completions never guess
		/// a peer for profile accounting.
		void RequestComplete (
			const IdentHash & ident, std::shared_ptr<RouterInfo> r, std::optional<IdentHash> responder = std::nullopt);
		/// Thread-safe snapshot used by DatabaseStore source classification.
		/// An active RouterInfo lookup makes a matching store a reply.
		bool IsPendingRouterInfoLookup (const IdentHash & ident) const;
		/// Copy bounded referrals into the request executor. Bind a
		/// plain direct reply to its transport before releasing it.
		/// Malformed or excess replies consume no lookup attempt.
		void PostDatabaseSearchReplyMsg (std::shared_ptr<const I2NPMessage> msg);
		void PostRequestDestination (
			const IdentHash & destination, const RequestedDestination::RequestComplete & requestComplete, bool direct);

	private:
		friend struct NetDbRequestTestAccess;
		// Posts receive null if retirement wins before dispatch.
		void Submit (std::function<void (NetDbRequests *)> task, bool searchReply = false);
		using TimerHandler = void (NetDbRequests::*) (const boost::system::error_code &);
		void Wait (boost::asio::steady_timer & timer, TimerHandler handler);
		std::function<void ()> MakeDrop (const std::shared_ptr<RequestedDestination> & request);
		std::shared_ptr<RequestedDestination> CreateRequest (const IdentHash & destination, bool isExploratory,
			bool direct = false, RequestedDestination::RequestComplete requestComplete = nullptr);
		std::shared_ptr<RequestedDestination> FindRequest (const IdentHash & ident) const;
		void IndexRequest (const IdentHash & ident);
		void UnindexRequest (const IdentHash & ident);
		void ClearRequestIndex ();
		/// True keeps the request active, including when a tunnel gap
		/// defers a discovery retry until the next management pass.
		bool SendNextRequest (std::shared_ptr<RequestedDestination> dest);
		// The exploratory request retires before deferred RI discovery.
		// Copy its routing policy without retaining the parent request.
		struct DiscoveredRouter
		{
			IdentHash hash;
			bool allowDirect;
		};
		bool QueueDiscoveredRouter (const IdentHash & router, bool allowDirect);

		void HandleDatabaseSearchReplyMsg (const DatabaseSearchReply & reply, uint64_t admittedThrough,
			const RequestedDestination::ReplyTunnel & inbound);
		void RequestRouter (const DiscoveredRouter & referral);
		void RequestDestination (
			const IdentHash & destination, const RequestedDestination::RequestComplete & requestComplete, bool direct);
		enum class ExplorationPath : uint8_t
		{
			Defer,
			Bootstrap,
			Tunnels
		};
		ExplorationPath SelectExplorationPath (bool inbound, bool outbound, bool allowDirect);
		ExplorationPath DiscoveryPath (bool allowDirect);
		void Explore (int numDestinations);
		void ManageRequests ();
		void FinishMiss (const std::shared_ptr<RequestedDestination> & request, bool remote);
		void RefreshOneRouter ();
		// Test sufficiency only at a new pass. Hidden or offline
		// intervals must not consume the initial refresh.
		template <typename Predicate> bool RefreshDue (uint64_t now, bool online, bool hidden, Predicate sufficient)
		{
			if (!online || hidden || now < m_NextRefreshMs) return false;
			if (!m_RefreshQueue.empty () || !m_Refreshed || !sufficient ()) return true;
			m_SkippedRefreshes.fetch_add (1, std::memory_order_relaxed);
			m_NextRefreshMs = now + RefreshDelayMs;
			return false;
		}
		// timer
		void ScheduleManageRequests ();
		void HandleManageRequestsTimer (const boost::system::error_code & ecode);
		void ScheduleExploratory (uint64_t interval);
		void HandleExploratoryTimer (const boost::system::error_code & ecode);
		void ScheduleCleanup ();
		void HandleCleanupTimer (const boost::system::error_code & ecode);
		void ScheduleDiscoveredRoutersRequest ();
		void HandleDiscoveredRoutersTimer (const boost::system::error_code & ecode);

	private:
		std::mutex m_SubmissionMutex;
		size_t m_QueuedSearchReplies = 0; // guarded by m_SubmissionMutex
		std::atomic<bool> m_Accepting { false };
		// Only the request executor registers lookups and their attempts.
		// Ingress snapshots the latest sequence without touching the map.
		const std::shared_ptr<std::atomic<uint64_t>> m_ReplySequence = std::make_shared<std::atomic<uint64_t>> (0);
		uint64_t m_DiscoveryEpoch = 0;
		i2p::util::MemoryPoolMt<RequestedDestination> m_RequestedDestinationsPool;
		std::unordered_map<IdentHash, std::shared_ptr<RequestedDestination>> m_RequestedDestinations;
		// Service-thread map plus a small mutex-guarded key index for
		// cross-thread store classification.
		mutable std::mutex m_LookupIndexMutex;
		std::unordered_set<IdentHash> m_PendingRouterInfoLookups;
		RouterMissHistory m_Misses;
		std::list<DiscoveredRouter> m_DiscoveredRouterHashes;
		// Executor-owned. Losing a tunnel pair cannot reopen direct
		// bootstrap discovery during the same run.
		bool m_HadExploratoryPair = false;
		// Service-thread cursor. Keep hashes only, so replacement
		// never refreshes a superseded RouterInfo snapshot.
		std::vector<IdentHash> m_RefreshQueue;
		static constexpr uint64_t RefreshDelayMs = 37 * 60 * 1000;
		std::atomic<uint64_t> m_SkippedRefreshes { 0 };
		bool m_Refreshed = false;
		uint64_t m_NextRefreshMs = 0;
		boost::asio::steady_timer m_ManageRequestsTimer, m_ExploratoryTimer, m_CleanupTimer, m_DiscoveredRoutersTimer;
		std::mt19937 m_Rng;
	};
}
}

#endif

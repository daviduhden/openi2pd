/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NetDbRequests.
 *
 * Implements requested-destination lookups: request coalescing,
 * tunneled and direct DatabaseLookup dispatch, excluded-peer tracking,
 * retries and timeouts, search-reply processing and exploratory
 * sampling. Requests run on the service executor. Shutdown refuses
 * queued submissions after joining the worker.
 *
 */

#include <algorithm>
#include <new>
#include <span>
#include <utility>
#include "Log.h"
#include "Profiling.h"
#include "I2NPProtocol.h"
#include "Transports.h"
#include "NetDb.hpp"
#include "Garlic.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "RouterContext.h"
#include "Timestamp.h"
#include "MemoryPressure.h"
#include "util.h"
#include "NetDbRequests.h"
#include "Random.h"

namespace i2p
{
namespace data
{
	namespace
	{
		// Deferred work and retries bypass NetDb::RequestDestination.
		// Recheck its live restrictions before choosing a carrier.
		bool MayOpenDirectLookup ()
		{
			return !i2p::transport::transports.RoutesRestricted () && !i2p::context.IsLimitedConnectivity ();
		}

		bool MayExploreDirectly ()
		{
			// Java and native floodfills drop direct EXPL from known floodfills.
			return !i2p::context.IsFloodfill () && MayOpenDirectLookup ();
		}
	}

	std::shared_ptr<I2NPMessage> WrapForFloodfill (
		const std::shared_ptr<const RouterInfo> & router, std::shared_ptr<I2NPMessage> message)
	{
		if (!message || !router) return nullptr;
		const auto identity = router->GetIdentity ();
		if (!identity || !identity->IsValid () || identity->GetIdentHash ().IsZero ()) return nullptr;
		// Java MessageWrapper.wrap(ctx, message, router) uses a
		// one-shot envelope. Do not share tags or attach a status
		// clove with an unrelated return path to a netDb request.
		switch (identity->GetCryptoKeyType ())
		{
		case CRYPTO_KEY_TYPE_ECIES_X25519_AEAD:
			return i2p::garlic::WrapECIESX25519MessageForRouter (
				std::move (message), identity->GetEncryptionPublicKey ());
		case CRYPTO_KEY_TYPE_ELGAMAL:
		{
			i2p::garlic::ElGamalAESSession session (nullptr, router, 0, false);
			return session.WrapSingleMessage (std::move (message));
		}
		default: return nullptr;
		}
	}

	void RouterMissHistory::Miss (const IdentHash & key, Clock::time_point now) noexcept
	{
		try
		{
			auto it = m_Entries.find (key);
			if (it == m_Entries.end ())
			{
				// Do not evict other keys or scan on attacker input.
				if (m_Entries.size () >= Capacity) return;
				m_Entries.emplace (key, Entry { now + Window, 1 });
				m_Size.store (m_Entries.size (), std::memory_order_relaxed);
			}
			else if (now >= it->second.until)
				it->second = { now + Window, 1 };
			else if (it->second.misses < 3)
				++it->second.misses;
		}
		catch (const std::bad_alloc &)
		{
		}
	}

	bool RouterMissHistory::Suppressed (const IdentHash & key, Clock::time_point now)
	{
		auto it = m_Entries.find (key);
		if (it == m_Entries.end ()) return false;
		if (now >= it->second.until)
		{
			Success (key);
			return false;
		}
		if (it->second.misses < 3) return false;
		m_Hits.fetch_add (1, std::memory_order_relaxed);
		return true;
	}

	void RouterMissHistory::Success (const IdentHash & key)
	{
		if (m_Entries.erase (key)) m_Size.store (m_Entries.size (), std::memory_order_relaxed);
	}

	void RouterMissHistory::Trim (Clock::time_point now)
	{
		std::erase_if (m_Entries, [now] (const auto & item) { return now >= item.second.until; });
		m_Size.store (m_Entries.size (), std::memory_order_relaxed);
	}

	void RouterMissHistory::Clear ()
	{
		m_Entries.clear ();
		m_Size.store (0, std::memory_order_relaxed);
		m_Hits.store (0, std::memory_order_relaxed);
	}

	RequestedDestination::RequestedDestination (const IdentHash & destination, bool isExploratory, bool direct)
		: m_Destination (destination)
		, m_IsExploratory (isExploratory)
		, m_IsDirect (direct)
		, m_IsActive (true)
		, m_IsSentDirectly (false)
		, m_CreationTime (i2p::util::GetMonotonicMilliseconds ())
		, m_LastRequestTime (0)
		, m_NumAttempts (0)
	{
		if (i2p::context.IsFloodfill ())
		{
			if (auto local = i2p::context.GetIdentity ()) m_ExcludedPeers.insert (local->GetIdentHash ());
		}
	}

	RequestedDestination::~RequestedDestination ()
	{
		InvokeRequestComplete (nullptr);
	}

	std::shared_ptr<I2NPMessage> RequestedDestination::BuildTunneledLookup (
		const i2p::tunnel::InboundTunnel & replyTunnel)
	{
		const auto local = i2p::context.GetIdentity ();
		const auto id = replyTunnel.GetNextTunnelID ();
		const auto & gateway = replyTunnel.GetNextIdentHash ();
		if (!local || !id || gateway.IsZero ()) return nullptr;
		// Java ExploreJob keeps our identity out of the wire exclusions.
		// Retain the local exclusion for subsequent floodfill selection.
		if (m_ExcludedPeers.contains (local->GetIdentHash ()))
		{
			auto excluded = m_ExcludedPeers;
			excluded.erase (local->GetIdentHash ());
			return i2p::CreateRouterInfoDatabaseLookupMsg (m_Destination, gateway, id, m_IsExploratory, &excluded);
		}
		return i2p::CreateRouterInfoDatabaseLookupMsg (m_Destination, gateway, id, m_IsExploratory, &m_ExcludedPeers);
	}

	std::shared_ptr<I2NPMessage> RequestedDestination::CreateRequestMessage (
		std::shared_ptr<const RouterInfo> router, std::shared_ptr<const i2p::tunnel::InboundTunnel> replyTunnel)
	{
		if (!replyTunnel) return nullptr;
		auto msg = WrapForFloodfill (router, BuildTunneledLookup (*replyTunnel));
		if (!msg) return nullptr;
		if (m_ExcludedPeers.size () < MAX_TRACKED_REQUESTED_PEERS) m_ExcludedPeers.insert (router->GetIdentHash ());
		if (m_RequestedPeers.size () < MAX_TRACKED_REQUESTED_PEERS) m_RequestedPeers.insert (router->GetIdentHash ());
		m_LastPeer = router->GetIdentHash ();
		m_LastRequestTime = i2p::util::GetMonotonicMilliseconds ();
		m_NumAttempts++;
		m_IsSentDirectly = false;
		return msg;
	}

	bool RequestedDestination::AppendExploration (const std::shared_ptr<const RouterInfo> & floodfill,
		const std::shared_ptr<const i2p::tunnel::InboundTunnel> & inbound,
		std::vector<i2p::tunnel::TunnelMessageBlock> & messages)
	{
		const auto local = i2p::context.GetIdentity ();
		if (!local || !inbound || !inbound->GetNextTunnelID ()) return false;
		std::shared_ptr<I2NPMessage> store;
		// Both implementations send the answer to the inbound gateway.
		// Only a zero-hop gateway may need our RI. Never associate it
		// with a remote exploratory gateway.
		if (inbound->GetNextIdentHash () == local->GetIdentHash ())
		{
			const auto published = i2p::context.GetRouterInfo ().GetIdentity ();
			if (!published || published->GetIdentHash () != local->GetIdentHash ()) return false;
			store = WrapForFloodfill (floodfill, CreateDatabaseStoreMsg ());
			if (!store) return false;
		}
		auto lookup = CreateRequestMessage (floodfill, inbound);
		if (!lookup) return false;
		const auto & peer = floodfill->GetIdentHash ();
		if (store) messages.push_back ({ i2p::tunnel::eDeliveryTypeRouter, peer, 0, std::move (store) });
		messages.push_back ({ i2p::tunnel::eDeliveryTypeRouter, peer, 0, std::move (lookup) });
		return true;
	}

	std::shared_ptr<I2NPMessage> RequestedDestination::CreateRequestMessage (const IdentHash & floodfill)
	{
		if (!m_IsDirect || !(m_IsExploratory ? MayExploreDirectly () : MayOpenDirectLookup ())) return nullptr;
		// The direct form must keep the lookup type too. Java ExploreJob sets
		// Type.EXPL for a real exploration regardless of whether the lookup
		// is sent directly or through tunnels (I2NP flags bits 3-2: 11 =
		// exploration, 10 = RouterInfo).
		const auto local = i2p::context.GetIdentity ();
		const auto published = i2p::context.GetRouterInfo ().GetIdentity ();
		if (!local || !published || local->GetIdentHash () != published->GetIdentHash ()) return nullptr;
		auto msg = i2p::CreateRouterInfoDatabaseLookupMsg (
			m_Destination, local->GetIdentHash (), 0, m_IsExploratory, &m_ExcludedPeers);
		if (!msg) return nullptr;
		if (m_ExcludedPeers.size () < MAX_TRACKED_REQUESTED_PEERS) m_ExcludedPeers.insert (floodfill);
		if (m_RequestedPeers.size () < MAX_TRACKED_REQUESTED_PEERS) m_RequestedPeers.insert (floodfill);
		m_LastPeer = floodfill;
		m_NumAttempts++;
		m_LastRequestTime = i2p::util::GetMonotonicMilliseconds ();
		m_IsSentDirectly = true;
		return msg;
	}

	bool RequestedDestination::IsExcluded (const IdentHash & ident) const
	{
		return m_ExcludedPeers.count (ident);
	}

	void RequestedDestination::ClearExcludedPeers ()
	{
		m_ExcludedPeers.clear ();
	}

	void RequestedDestination::InvokeRequestComplete (std::shared_ptr<RouterInfo> r)
	{
		// Detach before invoking external code. A throwing observer
		// must not cause another observer to miss its only completion
		// or cause the destructor to deliver an already sent result.
		decltype (m_RequestComplete) callbacks;
		callbacks.swap (m_RequestComplete);
		for (auto & callback : callbacks)
		{
			if (!callback) continue;
			try
			{
				callback (r);
			}
			catch (...)
			{
				LogPrint (eLogError, "NetDbReq: Completion callback failed");
			}
		}
	}

	void RequestedDestination::Success (std::shared_ptr<RouterInfo> r)
	{
		if (m_IsActive)
		{
			m_IsActive = false;
			InvokeRequestComplete (r);
		}
	}

	void RequestedDestination::Fail ()
	{
		if (m_IsActive)
		{
			m_IsActive = false;
			InvokeRequestComplete (nullptr);
		}
	}

	NetDbRequests::NetDbRequests ()
		: RunnableServiceWithWork ("NetDbReq")
		, m_ManageRequestsTimer (GetIOService ())
		, m_ExploratoryTimer (GetIOService ())
		, m_CleanupTimer (GetIOService ())
		, m_DiscoveredRoutersTimer (GetIOService ())
		, m_Rng (i2p::util::GetRngSeed ())
	{
	}

	NetDbRequests::~NetDbRequests ()
	{
		Stop ();
	}

	void NetDbRequests::Start ()
	{
		if (IsRunning ()) return;
		m_Accepting.store (true);
		try
		{
			ScheduleManageRequests ();
			ScheduleCleanup ();
			if (!i2p::context.IsHidden ()) ScheduleExploratory (EXPLORATORY_REQUEST_INTERVAL);
			StartIOService ();
		}
		catch (...)
		{
			Stop ();
			throw;
		}
	}

	void NetDbRequests::Stop ()
	{
		{
			std::lock_guard lock (m_SubmissionMutex);
			if (!m_Accepting.exchange (false)) return;
		}
		// Join before touching any timer. An admitted callback may
		// still be rearming it while the stop request is in flight.
		StopIOService ();
		m_ManageRequestsTimer.cancel ();
		m_ExploratoryTimer.cancel ();
		m_CleanupTimer.cancel ();
		m_DiscoveredRoutersTimer.cancel ();
		// No more posts can enter this executor. Consume the closed
		// handlers so retained callbacks do not survive a restart.
		auto & io = GetIOService ();
		if (io.stopped ()) io.restart ();
		io.poll ();
		io.stop ();
		// Do not run client callbacks in the pool's locked deleter.
		for (auto & entry : m_RequestedDestinations) entry.second->Fail ();
		m_RequestedDestinations.clear ();
		ClearRequestIndex ();
		m_Misses.Clear ();
		m_DiscoveredRouterHashes.clear ();
		m_HadExploratoryPair = false;
		m_RefreshQueue.clear ();
		m_SkippedRefreshes.store (0, std::memory_order_relaxed);
		m_Refreshed = false;
		m_NextRefreshMs = 0;
		m_RequestedDestinationsPool.CleanUpMt ();
	}

	void NetDbRequests::Submit (std::function<void (NetDbRequests *)> task)
	{
		{
			std::lock_guard lock (m_SubmissionMutex);
			if (m_Accepting.load ())
			{
				boost::asio::post (GetIOService (),
					[weak = weak_from_this (), task = std::move (task)]
					{
						auto service = weak.lock ();
						task (service && service->m_Accepting.load () ? service.get () : nullptr);
					});
				return;
			}
		}
		task (nullptr);
	}

	void NetDbRequests::Wait (boost::asio::steady_timer & timer, TimerHandler handler)
	{
		timer.async_wait (
			[weak = weak_from_this (), handler, epoch = m_DiscoveryEpoch] (const boost::system::error_code & error)
			{
				auto service = weak.lock ();
				if (!service || !service->m_Accepting.load () || error) return;
				if (handler == &NetDbRequests::HandleDiscoveredRoutersTimer && epoch != service->m_DiscoveryEpoch)
					return;
				(service.get ()->*handler) (error);
			});
	}

	void NetDbRequests::ScheduleCleanup ()
	{
		m_CleanupTimer.expires_after (std::chrono::seconds (REQUESTED_DESTINATIONS_POOL_CLEANUP_INTERVAL));
		Wait (m_CleanupTimer, &NetDbRequests::HandleCleanupTimer);
	}

	void NetDbRequests::HandleCleanupTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			m_RequestedDestinationsPool.CleanUpMt ();
			ScheduleCleanup ();
		}
	}

	std::shared_ptr<RequestedDestination> NetDbRequests::CreateRequest (const IdentHash & destination,
		bool isExploratory, bool direct, RequestedDestination::RequestComplete requestComplete)
	{
		// Coalesce only active registrations. Completed lookups
		// have no authority over a subsequent caller.
		auto it = m_RequestedDestinations.find (destination);
		if (it != m_RequestedDestinations.end ())
		{
			auto dest = it->second;
			if (dest->IsActive ())
			{
				if (requestComplete) dest->AddRequestComplete (requestComplete);
				// One registration owns the remaining attempts and deadline.
				// A new waiter cannot grant direct access for existing waiters.
				if (!isExploratory && !dest->IsExploratory ()) dest->m_IsDirect = dest->m_IsDirect && direct;
				return nullptr;
			}
			m_RequestedDestinations.erase (it);
			UnindexRequest (destination);
		}
		if (!isExploratory && m_Misses.Suppressed (destination, RouterMissHistory::Clock::now ()))
		{
			if (requestComplete) requestComplete (nullptr);
			return nullptr;
		}
		if (m_RequestedDestinations.size () >= MAX_NUM_PENDING_REQUESTS || m_LastRegistration.load () == UINT64_MAX)
		{
			LogPrint (eLogWarning, "NetDbReq: Too many pending requests");
			if (requestComplete) requestComplete (nullptr);
			return nullptr;
		}
		// request RouterInfo directly
		auto dest = m_RequestedDestinationsPool.AcquireSharedMt (destination, isExploratory, direct);
		auto [position, inserted] = m_RequestedDestinations.emplace (destination, dest);
		if (!inserted) return nullptr;
		IndexRequest (destination);
		try
		{
			if (requestComplete) dest->AddRequestComplete (requestComplete);
		}
		catch (...)
		{
			m_RequestedDestinations.erase (position);
			UnindexRequest (destination);
			throw;
		}
		dest->m_Registration = ++m_LastRegistration;
		return dest;
	}

	void NetDbRequests::RequestComplete (
		const IdentHash & ident, std::shared_ptr<RouterInfo> r, std::optional<IdentHash> responder)
	{
		// A rejected store carries no attempt identifier. It cannot
		// terminate a lookup. Local failures retire the exact request
		// at the caller, while a valid store can satisfy any waiter.
		if (!r || !r->GetIdentity () || r->GetIdentHash () != ident) return;
		Submit (
			[ident, responder = std::move (responder)] (NetDbRequests * self)
			{
				if (!self) return;
				// A replacement or expiry can win before dispatch.
				auto current = netdb.FindRouter (ident);
				if (!current) return;
				self->m_Misses.Success (ident);
				auto request = self->FindRequest (ident);
				if (!request || !request->IsActive ()) return;
				// Conservative lookup-success attribution: an authenticated
				// direct sender must match a queried peer. Without a known
				// responder only a single queried peer is unambiguous; a
				// multi-peer lookup never guesses. Existing profiles only:
				// completion paths never create or load profiles.
				std::optional<IdentHash> authoritative;
				if (responder)
				{
					if (request->IsRequestedPeer (*responder)) authoritative = *responder;
				}
				else if (!request->m_HadLocalDrop && request->m_RequestedPeers.size () == 1)
				{
					authoritative = *request->m_RequestedPeers.begin ();
				}
				if (authoritative)
				{
					if (auto profile = GetRouterProfileIfExists (*authoritative))
						profile->RecordLookupSuccess (i2p::util::GetMillisecondsSinceEpoch ());
				}
				self->m_RequestedDestinations.erase (ident);
				self->UnindexRequest (ident);
				request->Success (current);
			});
	}

	bool NetDbRequests::IsPendingRouterInfoLookup (const IdentHash & ident) const
	{
		std::lock_guard lock (m_LookupIndexMutex);
		return m_PendingRouterInfoLookups.contains (ident);
	}

	void NetDbRequests::IndexRequest (const IdentHash & ident)
	{
		std::lock_guard lock (m_LookupIndexMutex);
		m_PendingRouterInfoLookups.insert (ident);
	}

	void NetDbRequests::UnindexRequest (const IdentHash & ident)
	{
		std::lock_guard lock (m_LookupIndexMutex);
		m_PendingRouterInfoLookups.erase (ident);
	}

	void NetDbRequests::ClearRequestIndex ()
	{
		std::lock_guard lock (m_LookupIndexMutex);
		m_PendingRouterInfoLookups.clear ();
	}

	std::shared_ptr<RequestedDestination> NetDbRequests::FindRequest (const IdentHash & ident) const
	{
		auto it = m_RequestedDestinations.find (ident);
		if (it != m_RequestedDestinations.end ()) return it->second;
		return nullptr;
	}

	bool NetDbRequests::QueueDiscoveredRouter (const IdentHash & router, bool allowDirect)
	{
		if (router.IsZero ()) return false;
		auto queued = std::ranges::find (m_DiscoveredRouterHashes, router, &DiscoveredRouter::hash);
		if (queued != m_DiscoveredRouterHashes.end ())
		{
			queued->allowDirect = queued->allowDirect && allowDirect;
			return false;
		}
		if (m_DiscoveredRouterHashes.size () >= MAX_DISCOVERED_ROUTER_HASHES) return false;
		m_DiscoveredRouterHashes.push_back ({ router, allowDirect });
		return true;
	}

	void NetDbRequests::FinishMiss (const std::shared_ptr<RequestedDestination> & request, bool remote)
	{
		const auto & key = request->GetDestination ();
		if (!request->IsActive () || FindRequest (key) != request) return;
		m_RequestedDestinations.erase (key);
		UnindexRequest (key);
		if (remote && !request->m_HadLocalDrop && m_Accepting.load ())
		{
			// Charge a remote terminal failure only to peers this lookup
			// actually queried, excluding local transport drops and
			// offline/local send failures (which pass remote=false).
			// Peers that replied with a DatabaseSearchReply responded and
			// are not failed; unsolicited peers never enter the set.
			// Updates use existing profiles only, with no disk I/O and no
			// lock held across profile work.
			const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
			for (const auto & peer : request->m_RequestedPeers)
			{
				if (request->m_RepliedPeers.contains (peer)) continue;
				if (auto profile = GetRouterProfileIfExists (peer)) profile->RecordLookupFailure (nowMs);
			}
		}
		if (remote && !request->IsExploratory () && !request->m_HadLocalDrop && request->m_RequestedPeers.size () >= 3
			&& m_Accepting.load ())
			m_Misses.Miss (key, RouterMissHistory::Clock::now ());
		request->Fail ();
	}

	void NetDbRequests::ManageRequests ()
	{
		const auto now = RouterMissHistory::Clock::now ();
		const auto ts = i2p::util::GetMonotonicMilliseconds ();
		m_Misses.Trim (now);
		for (auto it = m_RequestedDestinations.begin (); it != m_RequestedDestinations.end ();)
		{
			auto dest = (it++)->second;
			if (!dest->IsActive ())
			{
				m_RequestedDestinations.erase (dest->GetDestination ());
				UnindexRequest (dest->GetDestination ());
				continue;
			}
			if (dest->IsExploratory ())
			{
				if (ts >= dest->GetCreationTime () + MAX_EXPLORATORY_REQUEST_TIME) FinishMiss (dest, false);
				continue;
			}
			const bool expired = now >= dest->m_Deadline;
			if (!expired
				&& ts <= dest->GetLastRequestTime ()
						+ (dest->IsSentDirectly () ? MIN_DIRECT_REQUEST_TIME : MIN_REQUEST_TIME))
				continue;
			const bool exhausted = dest->GetNumAttempts () >= MAX_NUM_REQUEST_ATTEMPTS;
			if (expired || exhausted)
			{
				auto pool = i2p::tunnel::tunnels.GetExploratoryPool ();
				const bool online = i2p::transport::transports.IsOnline () && i2p::transport::transports.IsRunning ();
				FinishMiss (dest,
					online
						&& (dest->IsSentDirectly ()
							|| (pool && pool->HasInboundTunnels () && pool->HasOutboundTunnels ())));
			}
			else if (!SendNextRequest (dest))
				FinishMiss (dest, false);
		}
	}

	std::function<void ()> NetDbRequests::MakeDrop (const std::shared_ptr<RequestedDestination> & request)
	{
		// Capture only after construction has assigned this attempt.
		// The pooled destination must never be pinned on a transport
		// thread or retained by an undelivered executor callback.
		const std::weak_ptr<RequestedDestination> pending = request;
		return [weak = weak_from_this (), pending, attempt = request->GetNumAttempts ()]
		{
			if (auto service = weak.lock (); service && !pending.expired ())
				service->Submit (
					[pending, attempt] (NetDbRequests * self)
					{
						if (!self) return;
						auto dest = pending.lock ();
						if (!dest || !dest->IsActive () || dest->GetNumAttempts () != attempt
							|| self->FindRequest (dest->GetDestination ()) != dest)
							return;
						dest->m_HadLocalDrop = true;
						if (!self->SendNextRequest (dest)) self->FinishMiss (dest, false);
					});
		};
	}

	bool NetDbRequests::SendNextRequest (std::shared_ptr<RequestedDestination> dest)
	{
		if (!dest || !dest->IsActive () || std::chrono::steady_clock::now () >= dest->m_Deadline) return false;
		bool ret = true;
		auto count = dest->GetNumAttempts ();
		if (!dest->IsExploratory () && count < MAX_NUM_REQUEST_ATTEMPTS)
		{
			if (dest->m_FromExploration)
			{
				const auto path = DiscoveryPath (dest->IsDirect ());
				dest->m_IsDirect = path == ExplorationPath::Bootstrap;
				// ManageRequests owns the unchanged deadline. A gap
				// consumes neither an attempt nor the in-flight answer.
				if (path == ExplorationPath::Defer) return true;
			}
			// A transport peer may still be connecting or disconnect
			// before dispatch. Only tunneled selections may use hints.
			bool direct = dest->IsDirect () && MayOpenDirectLookup ();
			std::span<const IdentHash> referrals;
			if (!direct) referrals = dest->m_Referrals;
			auto nextFloodfill = netdb.SelectFloodfill (
				dest->GetDestination (), dest->GetExcludedPeers (), false, referrals, StoreTargetKind::RouterInfo);
			if (nextFloodfill)
			{
				if (direct && !nextFloodfill->IsReachableFrom (i2p::context.GetRouterInfo ()))
					direct = false; // floodfill can't be reached directly
				if (direct)
				{
					if (CheckLogLevel (eLogDebug))
						LogPrint (eLogDebug, "NetDbReq: Try ", dest->GetDestination ().ToBase64 (), " at ", count,
							" floodfill ", nextFloodfill->GetIdentHash ().ToBase64 (), " directly");
					auto msg = dest->CreateRequestMessage (nextFloodfill->GetIdentHash ());
					if (!msg) return false;
					msg->onDrop = MakeDrop (dest);
					if (!i2p::transport::transports.SendMessage (nextFloodfill->GetIdentHash (), msg).valid ())
						return false;
				}
				else
				{
					auto pool = i2p::tunnel::tunnels.GetExploratoryPool ();
					if (pool)
					{
						auto outbound = pool->GetNextOutboundTunnel ();
						auto inbound = pool->GetNextInboundTunnel ();
						if (outbound && inbound)
						{
							if (CheckLogLevel (eLogDebug))
								LogPrint (eLogDebug, "NetDbReq: Try ", dest->GetDestination ().ToBase64 (), " at ",
									count, " floodfill ", nextFloodfill->GetIdentHash ().ToBase64 (),
									" through tunnels");
							auto msg = dest->CreateRequestMessage (nextFloodfill, inbound);
							if (!msg) return false;
							msg->onDrop = MakeDrop (dest);
							outbound->SendTunnelDataMsgTo (nextFloodfill->GetIdentHash (), 0, msg);
						}
						else
						{
							ret = dest->m_FromExploration;
							if (!inbound) LogPrint (eLogWarning, "NetDbReq: No inbound tunnels");
							if (!outbound) LogPrint (eLogWarning, "NetDbReq: No outbound tunnels");
						}
					}
					else
					{
						ret = dest->m_FromExploration;
						LogPrint (eLogWarning, "NetDbReq: Exploratory pool is not ready");
					}
				}
			}
			else
			{
				ret = false;
				LogPrint (eLogWarning, "NetDbReq: No more floodfills for ", dest->GetDestination ().ToBase64 (),
					" after ", count, "attempts");
			}
		}
		else
		{
			if (!dest->IsExploratory ())
				LogPrint (eLogWarning, "NetDbReq: ", dest->GetDestination ().ToBase64 (), " not found after ",
					MAX_NUM_REQUEST_ATTEMPTS, " attempts");
			ret = false;
		}
		return ret;
	}

	void NetDbRequests::ScheduleManageRequests ()
	{
		m_ManageRequestsTimer.expires_after (
			std::chrono::milliseconds (MANAGE_REQUESTS_INTERVAL + m_Rng () % MANAGE_REQUESTS_INTERVAL_VARIANCE));
		Wait (m_ManageRequestsTimer, &NetDbRequests::HandleManageRequestsTimer);
	}

	void NetDbRequests::HandleManageRequestsTimer (const boost::system::error_code & ecode)
	{
		if (!ecode && IsRunning ())
		{
			ScheduleManageRequests ();
			ManageRequests ();
			if (auto pool = i2p::tunnel::tunnels.GetExploratoryPool ())
			{
				if (pool->HasInboundTunnels () && pool->HasOutboundTunnels ())
				{
					m_HadExploratoryPair = true;
					RefreshOneRouter ();
				}
			}
		}
	}

	void NetDbRequests::RefreshOneRouter ()
	{
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (netdb.IsBootstrapping () || now < m_NextRefreshMs || netdb.PauseDiscovery ()
			|| m_RequestedDestinations.size () >= MAX_NUM_PENDING_REQUESTS / 2)
			return;
		const auto policy = netdb.GetRouterUsePolicy ();
		if (!RefreshDue (now, i2p::transport::transports.IsOnline (), i2p::context.IsHidden (),
				[&]
				{
					// Java uses 3 * LOW_FFS (1500). The ordinary native
					// table caps unsolicited admissions at 1000, so cap
					// the target at half the applicable admission limit.
					const auto limit = policy.floodfill ? NETDB_MAX_ROUTER_INFOS_FLOODFILL : NETDB_MAX_ROUTER_INFOS;
					return netdb.HasUsableFloodfills (policy, std::min<size_t> (1500, limit / 2));
				}))
			return;
		// RefreshRoutersJob cadence. Use the existing service timer,
		// with at most one tunneled request per interval. Never turn
		// a rejected peer-selection candidate into a direct lookup.
		m_NextRefreshMs = now + 2500 + m_Rng () % 1024;
		if (m_RefreshQueue.empty ())
		{
			const auto snapshot = netdb.GetRouterInfosSnapshot (NETDB_MAX_ROUTER_INFOS_FLOODFILL);
			// Pop from the back so floodfills are examined first.
			std::vector<IdentHash> floodfills;
			for (const auto & router : snapshot)
				if (router.get () != &i2p::context.GetRouterInfo () && policy.NeedsRefresh (*router))
					(router->IsFloodfill () ? floodfills : m_RefreshQueue).push_back (router->GetIdentHash ());
			m_RefreshQueue.insert (m_RefreshQueue.end (), floodfills.begin (), floodfills.end ());
			m_Refreshed = true;
		}
		for (size_t i = 0; i < 32 && !m_RefreshQueue.empty (); ++i)
		{
			const auto key = m_RefreshQueue.back ();
			m_RefreshQueue.pop_back ();
			if (FindRequest (key) || IsRouterBanned (key)) continue;
			const auto router = netdb.FindStoredRouter (key);
			if (!router || !policy.NeedsRefresh (*router)) continue;
			RequestDestination (key, nullptr, false);
			break;
		}
		if (m_RefreshQueue.empty ()) m_NextRefreshMs = now + RefreshDelayMs;
	}

	void NetDbRequests::PostDatabaseSearchReplyMsg (std::shared_ptr<const I2NPMessage> msg)
	{
		Submit (
			[msg = std::move (msg), through = m_LastRegistration.load ()] (NetDbRequests * self)
			{
				if (self) self->HandleDatabaseSearchReplyMsg (msg, through);
			});
	}

	void NetDbRequests::HandleDatabaseSearchReplyMsg (std::shared_ptr<const I2NPMessage> msg, uint64_t admittedThrough)
	{
		if (!msg) return;
		DatabaseSearchReply reply;
		if (!ParseDatabaseSearchReply (msg->GetPayload (), msg->GetPayloadLength (), reply))
		{
			// Truncated key/count/peer list/from, or a declared count that
			// does not fit the payload. Never treat trailing bytes as peers.
			LogPrint (eLogWarning, "NetDbReq: Malformed database search reply, ", msg->GetPayloadLength (), " bytes");
			return;
		}
		LogPrint (eLogDebug, "NetDbReq: DatabaseSearchReply for ", reply.key.ToBase64 (), " num=", reply.peers.size ());
		if (reply.key.IsZero ())
		{
			LogPrint (eLogWarning, "NetDbReq: Database search reply has zero search key");
			return;
		}
		if (reply.from.IsZero ())
		{
			LogPrint (eLogWarning, "NetDbReq: Database search reply has zero sender hash");
			return;
		}

		auto dest = FindRequest (reply.key);
		if (!dest || !dest->IsActive () || dest->m_Registration > admittedThrough)
		{
			LogPrint (eLogInfo, "NetDbReq: Unsolicited or late database search reply for ", reply.key.ToBase64 ());
			return;
		}
		// The DatabaseSearchReply "from" hash is unauthenticated (I2NP spec
		// note), so bind it to the peers this lookup was actually sent to.
		// A request that has not been sent yet has no valid responder.
		if (!dest->IsRequestedPeer (reply.from))
		{
			LogPrint (eLogWarning, "NetDbReq: Database search reply for ", reply.key.ToBase64 (),
				" from unexpected sender ", reply.from.ToBase64 ());
			return;
		}
		const bool isExploratory = dest->IsExploratory ();
		// Late answers are not correlated with an expired request. For an
		// exploratory search Java's selector expires at MAX_EXPLORE_TIME
		// (30 s); do not let a late reply consume the lookup or enqueue
		// referrals for a successor.
		const auto monotonicMs = i2p::util::GetMonotonicMilliseconds ();
		if (isExploratory)
		{
			if (monotonicMs >= dest->GetCreationTime () + MAX_EXPLORATORY_REQUEST_TIME)
			{
				FinishMiss (dest, false);
				return;
			}
		}
		else if (std::chrono::steady_clock::now () >= dest->m_Deadline)
		{
			FinishMiss (dest, true);
			return;
		}
		// The local RouterInfo can exist before the destination
		// keys. Without the latter we cannot filter self-referrals.
		// Reject before spending the sender's one reply.
		const auto local = i2p::context.GetIdentity ();
		if (!local) return;
		// One queried peer gets one answer per request. Replayed or duplicate
		// replies must not consume the remaining retry slots.
		if (!dest->MarkReplyFromPeer (reply.from))
		{
			LogPrint (eLogWarning, "NetDbReq: Duplicate database search reply for ", reply.key.ToBase64 (), " from ",
				reply.from.ToBase64 ());
			return;
		}

		if (isExploratory)
		{
			m_RequestedDestinations.erase (reply.key);
			UnindexRequest (reply.key);
			dest->Fail ();
		}

		// try responses
		// I2NP recommends at most 16 returned hashes; follow that receiver
		// policy even though the wire count is 0-255.
		size_t num = std::min (reply.peers.size (), NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES);
		if (reply.peers.size () > num)
			LogPrint (eLogWarning, "NetDbReq: Too many peer hashes ", reply.peers.size (),
				" in database search reply, reduced to ", num);
		// Merge overlaps before dispatch. The old prefix keeps its FIFO
		// position and inherits the stricter permission from either reply.
		const auto pending = m_DiscoveredRouterHashes.size ();
		const auto & ourIdent = local->GetIdentHash ();
		std::unordered_set<IdentHash> seenPeers;
		seenPeers.reserve (num);
		for (size_t i = 0; i < num; i++)
		{
			const auto & router = reply.peers[i];
			// Java SingleLookupJob skips our own hash, the sender and the
			// searched key; a zero hash is not a router identity.
			// Deduplicate within one reply so repeated entries cannot
			// multiply lookup work.
			if (router.IsZero () || router == reply.from || router == ourIdent || router == reply.key) continue;
			if (!seenPeers.insert (router).second) continue;
			if (CheckLogLevel (eLogDebug)) LogPrint (eLogDebug, "NetDbReq: ", i, ": ", router.ToBase64 ());

			if (isExploratory)
			{
				// Carry the parent's permission until the executor checks
				// the live route again when draining this referral.
				QueueDiscoveredRouter (router, dest->IsDirect ());
			}
			else if (!dest->IsRequestedPeer (router)
				&& dest->m_Referrals.size () < NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES
				&& std::ranges::find (dest->m_Referrals, router) == dest->m_Referrals.end ()
				&& !IsRouterBanned (router))
			{
				dest->m_Referrals.push_back (router);
				// Discover unknown RIs through tunnels only. Independent
				// bounded requests cannot recursively spawn more lookups
				// or retain a pointer to a completed parent operation.
				if (dest->m_DiscoveryBudget && !netdb.PauseDiscovery () && !netdb.FindRouter (router)
					&& !FindRequest (router) && dest->GetNumAttempts () < MAX_NUM_REQUEST_ATTEMPTS)
				{
					auto pool = i2p::tunnel::tunnels.GetExploratoryPool ();
					if (!pool || !pool->HasInboundTunnels () || !pool->HasOutboundTunnels ()) continue;
					if (auto discovery = CreateRequest (router, false, false))
					{
						--dest->m_DiscoveryBudget;
						discovery->m_DiscoveryBudget = 0;
						if (!SendNextRequest (discovery)) FinishMiss (discovery, false);
					}
				}
			}
		}
		if (isExploratory)
		{
			if (pending)
			{
				++m_DiscoveryEpoch;
				m_DiscoveredRoutersTimer.cancel ();
				for (size_t i = 0; i < pending; ++i)
				{
					RequestRouter (m_DiscoveredRouterHashes.front ());
					m_DiscoveredRouterHashes.pop_front ();
				}
			}
			if (!m_DiscoveredRouterHashes.empty ()) ScheduleDiscoveredRoutersRequest ();
			return;
		}
		// A late answer may improve the shortlist, but cannot spend
		// the next attempt while another peer is still answering.
		if (dest->m_LastPeer != reply.from) return;
		if ((reply.peers.empty () && dest->m_Referrals.empty () && dest->GetNumAttempts () >= 3)
			|| dest->GetNumAttempts () >= MAX_NUM_REQUEST_ATTEMPTS)
			FinishMiss (dest, true);
		else if (!SendNextRequest (dest))
			FinishMiss (dest, false);
	}

	void NetDbRequests::RequestRouter (const DiscoveredRouter & referral)
	{
		if (netdb.PauseDiscovery ()) return;
		const auto & router = referral.hash;
		auto r = netdb.FindRouter (router);
		if (!r || i2p::util::GetMillisecondsSinceEpoch () > r->GetTimestamp () + 3600 * 1000LL)
		{
			// router with ident not found or too old (1 hour)
			LogPrint (eLogDebug, "NetDbReq: Found new/outdated router. Requesting RouterInfo...");
			if (IsRouterBanned (router))
			{
				LogPrint (eLogDebug, "NetDbReq: Router ", router.ToBase64 (), " is banned. Skipped");
				return;
			}
			const auto path = DiscoveryPath (referral.allowDirect);
			// Narrow a coalesced lookup even during a gap. It keeps its
			// current responder and deadline, but cannot retry directly.
			if (auto pending = FindRequest (router); pending && pending->IsActive ())
			{
				if (!pending->IsExploratory ())
				{
					pending->m_FromExploration = true;
					pending->m_IsDirect = pending->IsDirect () && path == ExplorationPath::Bootstrap;
				}
				return;
			}
			if (path == ExplorationPath::Defer) return;
			if (auto request = CreateRequest (router, false, path == ExplorationPath::Bootstrap))
			{
				request->m_FromExploration = true;
				if (!SendNextRequest (request)) FinishMiss (request, false);
			}
		}
		else
			LogPrint (eLogDebug, "NetDbReq: [:|||:]");
	}

	void NetDbRequests::PostRequestDestination (
		const IdentHash & destination, const RequestedDestination::RequestComplete & requestComplete, bool direct)
	{
		Submit (
			[destination, requestComplete, direct] (NetDbRequests * self)
			{
				if (self)
					self->RequestDestination (destination, requestComplete, direct);
				else if (requestComplete)
				{
					try
					{
						requestComplete (nullptr);
					}
					catch (...)
					{
						LogPrint (eLogError, "NetDbReq: Refusal callback failed");
					}
				}
			});
	}

	void NetDbRequests::RequestDestination (
		const IdentHash & destination, const RequestedDestination::RequestComplete & requestComplete, bool direct)
	{
		auto dest = CreateRequest (destination, false, direct, requestComplete); // non-exploratory
		if (dest)
		{
			if (!SendNextRequest (dest)) FinishMiss (dest, false);
		}
	}

	NetDbRequests::ExplorationPath NetDbRequests::SelectExplorationPath (bool inbound, bool outbound, bool allowDirect)
	{
		if (inbound && outbound)
		{
			m_HadExploratoryPair = true;
			return ExplorationPath::Tunnels;
		}
		if (!inbound && !outbound && !m_HadExploratoryPair && allowDirect) return ExplorationPath::Bootstrap;
		return ExplorationPath::Defer;
	}

	NetDbRequests::ExplorationPath NetDbRequests::DiscoveryPath (bool allowDirect)
	{
		const auto pool = i2p::tunnel::tunnels.GetExploratoryPool ();
		return SelectExplorationPath (pool && pool->HasInboundTunnels (), pool && pool->HasOutboundTunnels (),
			allowDirect && MayExploreDirectly ());
	}

	void NetDbRequests::Explore (int numDestinations)
	{
		// new requests
		auto exploratoryPool = i2p::tunnel::tunnels.GetExploratoryPool ();
		auto outbound = exploratoryPool ? exploratoryPool->GetNextOutboundTunnel () : nullptr;
		auto inbound = exploratoryPool ? exploratoryPool->GetNextInboundTunnel () : nullptr;
		// A peer-table entry cannot guarantee a session at dispatch.
		// Always use the pair when available and reserve direct delivery
		// for unrestricted startup with no tunnels in either direction.
		const bool allowDirect = MayExploreDirectly ();
		const auto path = SelectExplorationPath (inbound != nullptr, outbound != nullptr, allowDirect);
		if (path == ExplorationPath::Defer) return;
		// A pool may still hold tunnels that are no longer selectable.
		// Treat that interval as a gap.
		if (path == ExplorationPath::Bootstrap && DiscoveryPath (allowDirect) != ExplorationPath::Bootstrap) return;

		uint8_t randomHash[32];
		std::vector<i2p::tunnel::TunnelMessageBlock> msgs;
		LogPrint (eLogInfo, "NetDbReq: Exploring new ", numDestinations, " routers ...");
		for (int i = 0; i < numDestinations; i++)
		{
			i2p::crypto::FillRandomBytes (randomHash);
			auto dest = CreateRequest (randomHash, true, path == ExplorationPath::Bootstrap);
			if (!dest)
			{
				LogPrint (eLogWarning, "NetDbReq: Exploratory destination is requested already");
				break; // still flush the preceding batch
			}
			auto floodfill
				= netdb.GetClosestFloodfill (randomHash, dest->GetExcludedPeers (), false, StoreTargetKind::RouterInfo);
			if (floodfill)
			{
				if (path == ExplorationPath::Tunnels)
				{
					if (!dest->AppendExploration (floodfill, inbound, msgs)) FinishMiss (dest, false);
				}
				else if (auto lookup = dest->CreateRequestMessage (floodfill->GetIdentHash ()))
				{
					if (!i2p::transport::transports.SendMessage (floodfill->GetIdentHash (), std::move (lookup)).valid ())
						FinishMiss (dest, false);
				}
				else
					FinishMiss (dest, false);
			}
			else
				FinishMiss (dest, false);
		}
		if (!msgs.empty ()) outbound->SendTunnelDataMsgs (msgs);
	}

	void NetDbRequests::ScheduleExploratory (uint64_t interval)
	{
		m_ExploratoryTimer.expires_after (std::chrono::seconds (interval));
		Wait (m_ExploratoryTimer, &NetDbRequests::HandleExploratoryTimer);
	}

	void NetDbRequests::HandleExploratoryTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto numRouters = netdb.GetNumRouters ();
			auto nextExploratoryInterval = numRouters < 2500
				? (EXPLORATORY_REQUEST_INTERVAL + m_Rng () % EXPLORATORY_REQUEST_INTERVAL) / 2
				: EXPLORATORY_REQUEST_INTERVAL + m_Rng () % EXPLORATORY_REQUEST_INTERVAL_VARIANCE;
			if (numRouters && !netdb.IsBootstrapping ())
			{
				if (!netdb.PauseDiscovery () && i2p::transport::transports.IsOnline ()
					&& i2p::transport::transports.IsRunning ())
				{
					// explore only if online
					numRouters = 800 / numRouters;
					if (numRouters < 1) numRouters = 1;
					if (numRouters > 9) numRouters = 9;
					const auto pressure = i2p::util::RouterMemoryPressure ().Current ();
					if (pressure < i2p::util::MemoryPressure::Critical)
						Explore (pressure == i2p::util::MemoryPressure::Normal ? numRouters : 1);
				}
			}
			else
				LogPrint (eLogError, "NetDbReq: No known routers, reseed seems to be totally failed");
			ScheduleExploratory (nextExploratoryInterval);
		}
	}

	void NetDbRequests::ScheduleDiscoveredRoutersRequest ()
	{
		m_DiscoveredRoutersTimer.expires_after (
			std::chrono::milliseconds (DISCOVERED_REQUEST_INTERVAL + m_Rng () % DISCOVERED_REQUEST_INTERVAL_VARIANCE));
		++m_DiscoveryEpoch;
		Wait (m_DiscoveredRoutersTimer, &NetDbRequests::HandleDiscoveredRoutersTimer);
	}

	void NetDbRequests::HandleDiscoveredRoutersTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			if (!m_DiscoveredRouterHashes.empty ())
			{
				RequestRouter (m_DiscoveredRouterHashes.front ());
				m_DiscoveredRouterHashes.pop_front ();
				if (!m_DiscoveredRouterHashes.empty ()) // more hashes to request
					ScheduleDiscoveredRoutersRequest ();
			}
		}
	}
}
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TunnelPool.
 *
 * Implements tunnel creation, selection and expiration, peer selection
 * including custom selectors and peer ordering, tunnel testing, garlic
 * and delivery-status handling, and pool reconfiguration.
 *
 */

#include <algorithm>
#include <span>
#include <stdexcept>
#include "I2PEndian.h"
#include "Blocklist.h"
#include "Crypto.h"
#include "Random.h"
#include "Modern.h"
#include <openssl/crypto.h>
#include "Tunnel.h"
#include "NetDb.hpp"
#include "Profiling.h"
#include "Timestamp.h"
#include "util.h"
#include "Garlic.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Transports.h"
#include "Log.h"
#include "TunnelPool.h"
#include "Destination.h"

namespace i2p
{
namespace tunnel
{
	namespace
	{
		using Decisions = i2p::data::SelectionDecisions;
		using TunnelExclusion = Decisions::Tunnel;

		using RouterList = std::vector<i2p::data::IdentHash>;

		bool AllowsAdjacentPeer (const RouterList & trusted, const i2p::data::IdentHash & peer)
		{
			return trusted.empty () || std::ranges::find (trusted, peer) != trusted.end ();
		}

		bool AllowsDirectTransport (const i2p::data::IdentHash & peer)
		{
			const auto & transports = i2p::transport::transports;
			return !transports.RoutesRestricted () || transports.IsRestrictedPeer (peer);
		}

		struct DestinationPeerLists
		{
			std::optional<RouterList> peers, routers;
			bool Valid () const
			{
				return peers && routers && (peers->empty () || AllowsAdjacentPeer (*routers, peers->front ()));
			}
		};

		DestinationPeerLists ParsePeerLists (std::string_view peers, std::string_view routers)
		{
			return { i2p::data::ParseIdentHashes (peers), i2p::data::ParseIdentHashes (routers) };
		}

		bool RejectHop (TunnelExclusion reason)
		{
			Decisions::Record (reason);
			return false;
		}

		bool ProfileAllowsHop (const std::shared_ptr<i2p::data::RouterProfile> & profile)
		{
			if (profile) return !profile->IsBad ();
			Decisions::Record (Decisions::Profile::Missing);
			return true;
		}
	}

	bool TunnelPathDiversity::Admit (const std::shared_ptr<const i2p::data::RouterInfo> & candidate)
	{
		if (!candidate || !candidate->GetIdentity () || m_Count >= m_Hops.size ()) return false;
		const auto local = i2p::context.GetRouterInfo ().GetIdentity ();
		const bool checkNetworks = i2p::transport::transports.RequiresTunnelDiversity ();
		auto conflicts = [&] (const auto & hop)
		{
			return candidate->GetIdentHash () == hop->GetIdentHash ()
				|| (checkNetworks && (candidate->IsSameFamily (*hop) || candidate->IsSameSubnet (*hop)));
		};
		if ((local && local->GetIdentHash () == candidate->GetIdentHash ())
			|| std::ranges::any_of (std::span (m_Hops).first (m_Count), conflicts))
		{
			m_Rejected.fetch_add (1, std::memory_order_relaxed);
			LogPrint (eLogDebug, "Tunnels: Path diversity conflict");
			return RejectHop (TunnelExclusion::Diversity);
		}
		m_Hops[m_Count++] = candidate;
		return true;
	}

	void Path::Add (std::shared_ptr<const i2p::data::RouterInfo> r)
	{
		if (r) peers.push_back (r->GetRouterIdentity ());
	}

	void Path::Reverse ()
	{
		std::reverse (peers.begin (), peers.end ());
	}

	void ClampTunnelLength (int & hops, int & variance, bool inbound)
	{
		// One record is reserved for the phony record of an inbound tunnel.
		const int maxHops = inbound ? MAX_INBOUND_HOPS : MAX_NUM_RECORDS;
		if (hops < 0) hops = 0;
		if (hops > maxHops) hops = maxHops;
		// A negative variance may shorten a path but never to zero hops: an
		// empty path is not a tunnel. A positive variance must not push the
		// longest path past the record table.
		if (variance < 0)
		{
			if (hops + variance <= 0) variance = hops ? -hops + 1 : 0;
		}
		else if (variance > maxHops - hops)
			variance = (hops < maxHops) ? maxHops - hops : 0;
	}

	int ComputeBuildRequestCount (int configured, int established, int pending, int consecutiveFailures)
	{
		if (configured <= 0) return 0;
		// Builds already waiting for a reply count against the target, so a
		// slow build round cannot be oversubscribed by the next tick.
		int requested = configured - established - pending;
		if (requested <= 0) return 0;
		// Java-like ladder: the first failure threshold halves the round, the
		// second reduces it to a single request. The count never reaches
		// zero, so a recovering network is always given another chance.
		int maximum = TUNNEL_POOL_MAX_NUM_BUILD_REQUESTS;
		if (consecutiveFailures >= 2 * TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE)
			maximum = 1;
		else if (consecutiveFailures >= TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE)
			maximum = 2;
		return std::min (requested, maximum);
	}

	int GetTunnelBuildBackoff (int consecutiveFailures)
	{
		if (consecutiveFailures < TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE) return TUNNEL_POOL_BUILD_BACKOFF_BASE;
		int steps = consecutiveFailures / TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE;
		// Five doublings from the 10 s base reach the cap; clamping the step
		// count there keeps the ladder monotonic and bounded.
		if (steps > 5) steps = 5;
		int delay = TUNNEL_POOL_BUILD_BACKOFF_BASE << steps;
		return std::min (delay, TUNNEL_POOL_BUILD_BACKOFF_MAX);
	}

	// Per-path test deadline. A test leaves through the outbound tunnel
	// and returns through the inbound one, so the budget is twice the
	// one-way estimate: TUNNEL_POOL_TEST_TIMEOUT_PER_HOP (2.5 s) per hop
	// plus the locally measured transport delay. The result is clamped to
	// 7.5..15 s so a zero-hop pair still gets a usable deadline and a long
	// path cannot hold a test entry open for minutes. Units: milliseconds.
	uint64_t GetTunnelTestTimeout (int numHops, int localDelayMs)
	{
		if (numHops < 0) numHops = 0;
		if (localDelayMs < 0) localDelayMs = 0;
		const int64_t perHop = static_cast<int64_t> (numHops) * TUNNEL_POOL_TEST_TIMEOUT_PER_HOP;
		int64_t timeout = 2 * (perHop + localDelayMs);
		if (timeout < TUNNEL_POOL_TEST_TIMEOUT_MIN) timeout = TUNNEL_POOL_TEST_TIMEOUT_MIN;
		if (timeout > TUNNEL_POOL_TEST_TIMEOUT_MAX) timeout = TUNNEL_POOL_TEST_TIMEOUT_MAX;
		return static_cast<uint64_t> (timeout);
	}

	bool ShouldSkipTunnelTest (uint64_t nowMs, uint64_t lastReceiveMs)
	{
		if (!lastReceiveMs || nowMs < lastReceiveMs) return false;
		return nowMs - lastReceiveMs < static_cast<uint64_t> (TUNNEL_POOL_INBOUND_ACTIVITY_SKIP_TEST) * 1000;
	}

	TunnelPeerRole GetTunnelPeerRole (int index, int numPeers, bool inbound)
	{
		if (index <= 0 && inbound) return TunnelPeerRole::Gateway;
		if (index == numPeers - 1) return TunnelPeerRole::Endpoint;
		return TunnelPeerRole::Middle;
	}

	bool IsRouterUsableForTunnel (const i2p::data::RouterInfo & router, const i2p::data::RouterInfo * compatibleWith,
		TunnelPeerRole role, bool inbound, bool clientTunnel)
	{
		const auto & hash = router.GetIdentHash ();
		if (router.IsHidden () || !router.IsECIES ()) return RejectHop (TunnelExclusion::Identity);
		// Operator blocklist and in-memory runtime bans: a reused identity
		// must not bypass an entry that arrived after the tunnel was built.
		if (i2p::data::IsOperatorBlockedRouter (hash)) return RejectHop (TunnelExclusion::Blocked);
		if (i2p::data::IsRuntimeRouterBanned (hash)) return RejectHop (TunnelExclusion::Banned);
		if (!i2p::data::netdb.GetRouterUsePolicy ().CanSelect (router)) return RejectHop (TunnelExclusion::Policy);
		// IsBad records the actual decision, including random draws.
		// Never create a profile to explain an absent observation.
		if (!ProfileAllowsHop (router.GetProfileIfExists ())) return false;
		// General version floor identical to NetDb random selection; a
		// high-bandwidth peer is exempt, exactly as in
		// NetDb::ManageRouterInfos.
		if (router.GetVersion () < i2p::data::NETDB_MIN_ALLOWED_VERSION && !router.IsHighBandwidth ())
			return RejectHop (TunnelExclusion::Version);
		if (router.IsHighCongestion (clientTunnel)) return RejectHop (TunnelExclusion::Congestion);
		switch (role)
		{
		case TunnelPeerRole::Endpoint:
			// The endpoint of an outbound tunnel must be reachable by IPv4,
			// matching the NetDb endpoint filter.
			if (!router.IsV4 ()) return RejectHop (TunnelExclusion::Incompatible);
			break;
		case TunnelPeerRole::Gateway:
			// An inbound gateway is reached directly and must publish an IPv4
			// transport, matching the first-hop rule of StandardSelectPeers.
			if (inbound && !(router.IsV4 () && router.IsPublished (true)))
				return RejectHop (TunnelExclusion::Incompatible);
			break;
		default: break;
		}
		if (compatibleWith)
		{
			// The local RouterInfo exists before its identity does, so never
			// dereference a missing identity while comparing peers.
			auto compatibleIdentity = compatibleWith->GetIdentity ();
			if (compatibleIdentity && router.GetIdentHash () == compatibleIdentity->GetIdentHash ())
				return RejectHop (TunnelExclusion::Diversity);
			if (router.IsNAT2NATOnly (*compatibleWith)) return RejectHop (TunnelExclusion::Incompatible);
			if (inbound ? (!compatibleWith->IsReachableFrom (router) || !router.GetCompatibleTransports (true))
						: !router.IsReachableFrom (*compatibleWith))
				return RejectHop (TunnelExclusion::Incompatible);
			if (i2p::transport::transports.RequiresTunnelDiversity ()
				&& (router.IsSameFamily (*compatibleWith) || router.IsSameSubnet (*compatibleWith)))
				return RejectHop (TunnelExclusion::Diversity);
		}
		return true;
	}

	namespace
	{
		/*
		 * Validate a complete tunnel path in TunnelConfig hop order.
		 * CreateInboundTunnel() reverses the selected path before
		 * constructing TunnelConfig, so inbound config hops are walked
		 * from the local end outward to keep each hop adjacent to the
		 * previously admitted RouterInfo. Roles stay indexed by path
		 * selection order, matching StandardSelectPeers().
		 */
		bool ValidateTunnelPath (const std::vector<std::shared_ptr<const i2p::data::RouterInfo>> & hops, bool inbound,
			bool clientTunnel, TunnelPathDiversity & diversity)
		{
			const auto ourRouter = i2p::context.GetRouterInfoSnapshot ();
			if (!ourRouter || !ourRouter->GetIdentity ()) return false;
			const int numPeers = static_cast<int> (hops.size ());
			std::shared_ptr<const i2p::data::RouterInfo> prevHop = ourRouter;
			for (int step = 0; step < numPeers; step++)
			{
				const int configIndex = inbound ? numPeers - 1 - step : step;
				const auto & hop = hops[static_cast<size_t> (configIndex)];
				if (!hop) return false;
				const auto role = GetTunnelPeerRole (step, numPeers, inbound);
				if (!IsRouterUsableForTunnel (*hop, prevHop.get (), role, inbound, clientTunnel)) return false;
				if (!diversity.Admit (hop)) return false;
				prevHop = hop;
			}
			return true;
		}
	}

	TunnelPeerSelectorHandle::TunnelPeerSelectorHandle (ITunnelPeerSelector * selector, std::shared_ptr<void> owner)
		: m_Selector (selector)
		, m_Owner (owner)
		, m_HasOwner (static_cast<bool> (owner))
	{
	}

	TunnelPeerSelectorHandle::Result TunnelPeerSelectorHandle::TrySelectPeers (
		Path & path, int hops, bool inbound) const
	{
		if (!m_Selector) return Result::NoSelector;
		if (!m_HasOwner) return m_Selector->SelectPeers (path, hops, inbound) ? Result::Accepted : Result::Rejected;
		// Pin the owner for the whole call. A plain expired()/lock() test
		// before the call would still race with the last owner release and
		// leave the selector dangling while SelectPeers() runs.
		auto owner = m_Owner.lock ();
		if (!owner) return Result::OwnerGone;
		return m_Selector->SelectPeers (path, hops, inbound) ? Result::Accepted : Result::Rejected;
	}

	TunnelPool::TunnelPool (int numInboundHops, int numOutboundHops, int numInboundTunnels, int numOutboundTunnels,
		int inboundVariance, int outboundVariance, bool isHighBandwidth)
		: TunnelPool (numInboundHops, numOutboundHops, numInboundTunnels, numOutboundTunnels, inboundVariance,
			  outboundVariance, isHighBandwidth, { }, { })
	{
	}

	TunnelPool::TunnelPool (int numInboundHops, int numOutboundHops, int numInboundTunnels, int numOutboundTunnels,
		int inboundVariance, int outboundVariance, bool isHighBandwidth, std::string_view explicitPeers,
		std::string_view trustedRouters)
		: m_NumInboundHops (numInboundHops)
		, m_NumOutboundHops (numOutboundHops)
		, m_NumInboundTunnels (numInboundTunnels)
		, m_NumOutboundTunnels (numOutboundTunnels)
		, m_InboundVariance (inboundVariance)
		, m_OutboundVariance (outboundVariance)
		, m_IsActive (true)
		, m_IsHighBandwidth (isHighBandwidth)
		, m_ConsecutiveBuildFailures (0)
		, m_NextBuildTime (0)
		, m_Rng (i2p::util::GetRngSeed ())
	{
		int inbound = m_NumInboundHops.load ();
		int inboundVarianceValue = m_InboundVariance.load ();
		ClampTunnelLength (inbound, inboundVarianceValue, true);
		m_NumInboundHops = inbound;
		m_InboundVariance = inboundVarianceValue;
		int outbound = m_NumOutboundHops.load ();
		int outboundVarianceValue = m_OutboundVariance.load ();
		ClampTunnelLength (outbound, outboundVarianceValue, false);
		m_NumOutboundHops = outbound;
		m_OutboundVariance = outboundVarianceValue;
		// Match Java TunnelPoolSettings: a configured quantity is always
		// within 1..16, including when a constructor caller passes zero or
		// a negative value. Reconfigure() rejects non-positive input instead
		// of silently changing an existing pool.
		if (m_NumInboundTunnels < 1) m_NumInboundTunnels = 1;
		if (m_NumOutboundTunnels < 1) m_NumOutboundTunnels = 1;
		if (m_NumInboundTunnels > TUNNEL_POOL_MAX_INBOUND_TUNNELS_QUANTITY)
			m_NumInboundTunnels = TUNNEL_POOL_MAX_INBOUND_TUNNELS_QUANTITY;
		if (m_NumOutboundTunnels > TUNNEL_POOL_MAX_OUTBOUND_TUNNELS_QUANTITY)
			m_NumOutboundTunnels = TUNNEL_POOL_MAX_OUTBOUND_TUNNELS_QUANTITY;
		m_NextManageTime = i2p::util::GetSecondsSinceEpoch () + m_Rng () % TUNNEL_POOL_MANAGE_INTERVAL;
		// Validate the full policy before applying either list. Destinations
		// retain a pool object for shutdown even when no build can be admitted.
		auto lists = ParsePeerLists (explicitPeers, trustedRouters);
		if (!lists.Valid ())
		{
			m_PeerListsValid = false;
			m_IsActive = false;
			LogPrint (eLogError, "Tunnels: Invalid destination peer list, tunnel pool disabled");
			return;
		}
		if (!lists.peers->empty ()) SetExplicitPeers (std::move (*lists.peers));
		if (!lists.routers->empty ()) SetTrustedRouters (std::move (*lists.routers));
	}

	bool TunnelPool::ValidPeerLists (std::string_view explicitPeers, std::string_view trustedRouters)
	{
		return ParsePeerLists (explicitPeers, trustedRouters).Valid ();
	}

	TunnelPool::~TunnelPool ()
	{
		DetachTunnels ();
	}

	std::shared_ptr<i2p::garlic::GarlicDestination> TunnelPool::GetLocalDestination () const
	{
		std::lock_guard<std::mutex> l (m_LocalDestinationMutex);
		return m_LocalDestination;
	}

	void TunnelPool::SetLocalDestination (std::shared_ptr<i2p::garlic::GarlicDestination> destination)
	{
		std::scoped_lock lock (m_PeersConfigMutex, m_LocalDestinationMutex);
		++m_ConfigGeneration;
		m_LocalDestination.swap (destination);
	}

	uint32_t TunnelPool::NextRng ()
	{
		std::lock_guard<std::mutex> l (m_RngMutex);
		return m_Rng ();
	}

	void TunnelPool::SetExplicitPeers (std::vector<i2p::data::IdentHash> explicitPeers)
	{
		std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
		m_ExplicitPeers.swap (explicitPeers);
		++m_ConfigGeneration;
		const int size = static_cast<int> (std::min<size_t> (m_ExplicitPeers.size (), MAX_NUM_RECORDS));
		if (size > 0)
		{
			if (m_NumInboundHops > size)
			{
				m_NumInboundHops = size;
				LogPrint (
					eLogInfo, "Tunnels: Inbound tunnel length has been adjusted to ", size, " for explicit peers");
			}
			if (m_NumOutboundHops > size)
			{
				m_NumOutboundHops = size;
				LogPrint (
					eLogInfo, "Tunnels: Outbound tunnel length has been adjusted to ", size, " for explicit peers");
			}
			m_NumInboundTunnels = 1;
			m_NumOutboundTunnels = 1;
			m_InboundVariance = 0;
			m_OutboundVariance = 0;
		}
	}

	void TunnelPool::SetTrustedRouters (std::vector<i2p::data::IdentHash> routers)
	{
		std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
		m_TrustedRouters.swap (routers);
		++m_ConfigGeneration;
	}

	void TunnelPool::SetInboundPeerOrderingKey (const uint8_t * key)
	{
		m_InboundPeerOrdering.SetKey (key);
	}

	void TunnelPool::SetOutboundPeerOrderingKey (const uint8_t * key)
	{
		m_OutboundPeerOrdering.SetKey (key);
	}

	void TunnelPool::DetachTunnels ()
	{
		{
			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			for (auto & it : m_InboundTunnels) it->SetTunnelPool (nullptr);
			m_InboundTunnels.clear ();
		}
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			for (auto & it : m_OutboundTunnels) it->SetTunnelPool (nullptr);
			m_OutboundTunnels.clear ();
		}
		{
			std::unique_lock<std::mutex> l (m_TestsMutex);
			m_Tests.clear ();
		}
		// A lifecycle detach starts from a clean build state: a pool that was
		// backing off when the worker stopped must not inherit the delay (or
		// the failure ladder) on the next Start().
		m_ConsecutiveBuildFailures.store (0, std::memory_order_relaxed);
		m_NextBuildTime.store (0, std::memory_order_relaxed);
	}

	PoolReview TunnelPool::ReviewLocked (const i2p::garlic::GarlicDestination & owner) const
	{
		const PoolShape shape { GetNumInboundHops (), GetNumOutboundHops (), m_InboundVariance.load (),
			m_OutboundVariance.load (), GetNumInboundTunnels (), GetNumOutboundTunnels () };
		const bool active = IsActive ();
		const bool editable = active && m_LocalDestination.get () == &owner && shape.Valid ()
			&& GetDemand () == PoolDemand::Active && m_ExplicitPeers.empty () && m_TrustedRouters.empty ()
			&& !m_CustomPeerSelector.HasSelector ();
		return { shape, m_ConfigGeneration, active, editable };
	}

	PoolReview TunnelPool::Review (const i2p::garlic::GarlicDestination & owner) const
	{
		std::scoped_lock lock (m_PeersConfigMutex, m_LocalDestinationMutex, m_CustomPeerSelectorMutex);
		return ReviewLocked (owner);
	}

	bool TunnelPool::ApplyShape (
		const i2p::garlic::GarlicDestination & owner, uint64_t generation, const PoolShape & shape)
	{
		if (!shape.Valid ()) return false;
		std::scoped_lock lock (m_PeersConfigMutex, m_LocalDestinationMutex, m_CustomPeerSelectorMutex);
		const auto current = ReviewLocked (owner);
		if (!current.editable || current.generation != generation || shape == current.shape) return false;
		m_NumInboundHops = shape.inboundHops;
		m_NumOutboundHops = shape.outboundHops;
		m_InboundVariance = shape.inboundVariance;
		m_OutboundVariance = shape.outboundVariance;
		m_NumInboundTunnels = shape.inboundQuantity;
		m_NumOutboundTunnels = shape.outboundQuantity;
		++m_ConfigGeneration;
		return true;
	}

	bool TunnelPool::MatchesPeerLists (std::optional<std::string_view> explicitPeers,
		std::optional<std::string_view> trustedRouters) const
	{
		if (!m_PeerListsValid) return false;
		if (!explicitPeers && !trustedRouters) return true;
		auto peers = i2p::data::ParseIdentHashes (explicitPeers.value_or (""));
		auto routers = i2p::data::ParseIdentHashes (trustedRouters.value_or (""));
		if (!peers || !routers) return false;
		std::lock_guard lock (m_PeersConfigMutex);
		return (!explicitPeers || *peers == m_ExplicitPeers) && (!trustedRouters || *routers == m_TrustedRouters);
	}

	bool TunnelPool::Reconfigure (int inHops, int outHops, int inQuant, int outQuant)
	{
		if (!m_PeerListsValid) return false;
		if (inHops >= 0 && outHops >= 0 && inQuant > 0 && outQuant > 0)
		{
			std::lock_guard lock (m_PeersConfigMutex);
			++m_ConfigGeneration;
			// Re-clamp the stored variance too: a length change must not let the
			// next selection exceed the record table (inbound also reserves the
			// phony record slot).
			int inboundVariance = m_InboundVariance.load (std::memory_order_relaxed);
			int outboundVariance = m_OutboundVariance.load (std::memory_order_relaxed);
			ClampTunnelLength (inHops, inboundVariance, true);
			ClampTunnelLength (outHops, outboundVariance, false);
			if (!m_ExplicitPeers.empty ())
			{
				const int limit = static_cast<int> (std::min<size_t> (m_ExplicitPeers.size (), MAX_NUM_RECORDS));
				inHops = std::min (inHops, limit);
				outHops = std::min (outHops, limit);
				inQuant = outQuant = 1;
				inboundVariance = outboundVariance = 0;
			}
			m_NumInboundHops = inHops;
			m_NumOutboundHops = outHops;
			m_InboundVariance = inboundVariance;
			m_OutboundVariance = outboundVariance;
			m_NumInboundTunnels = inQuant > TUNNEL_POOL_MAX_INBOUND_TUNNELS_QUANTITY
				? TUNNEL_POOL_MAX_INBOUND_TUNNELS_QUANTITY
				: inQuant;
			m_NumOutboundTunnels = outQuant > TUNNEL_POOL_MAX_OUTBOUND_TUNNELS_QUANTITY
				? TUNNEL_POOL_MAX_OUTBOUND_TUNNELS_QUANTITY
				: outQuant;
			return true;
		}
		return false;
	}

	void TunnelPool::TunnelCreated (std::shared_ptr<InboundTunnel> createdTunnel)
	{
		if (!m_IsActive) return;
		{
			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			if (createdTunnel->IsRecreated ())
			{
				// A recreated tunnel replaces the path it was built from.
				// RecreateInboundTunnel() marks the new tunnel, and creating it
				// clears the flag here while the first still-marked member with
				// the same next hop moves to Expiring instead of being erased:
				// the expiry path owns removal, so in-flight traffic is not cut
				// at the moment the replacement is published. Only one
				// predecessor is matched per creation, so a pool full of
				// recreated tunnels converges instead of expiring everything at
				// once.
				createdTunnel->SetRecreated (false);
				for (auto & it : m_InboundTunnels)
					if (it->IsRecreated () && it->GetNextIdentHash () == createdTunnel->GetNextIdentHash ())
					{
						it->SetState (eTunnelStateExpiring);
						break;
					}
			}
			m_InboundTunnels.insert (createdTunnel);
		}
		if (auto destination = GetLocalDestination ()) destination->SetLeaseSetUpdated (true);
	}

	void TunnelPool::TunnelExpired (std::shared_ptr<InboundTunnel> expiredTunnel)
	{
		if (expiredTunnel)
		{
			expiredTunnel->SetTunnelPool (std::shared_ptr<TunnelPool> { });
			{
				std::unique_lock<std::mutex> l (m_TestsMutex);
				for (auto & it : m_Tests)
					if (it.second.inbound == expiredTunnel) it.second.inbound = nullptr;
			}

			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			m_InboundTunnels.erase (expiredTunnel);
		}
	}

	void TunnelPool::TunnelCreated (std::shared_ptr<OutboundTunnel> createdTunnel)
	{
		if (!m_IsActive) return;
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			m_OutboundTunnels.insert (createdTunnel);
		}
	}

	void TunnelPool::TunnelExpired (std::shared_ptr<OutboundTunnel> expiredTunnel)
	{
		if (expiredTunnel)
		{
			expiredTunnel->SetTunnelPool (nullptr);
			{
				std::unique_lock<std::mutex> l (m_TestsMutex);
				for (auto & it : m_Tests)
					if (it.second.outbound == expiredTunnel) it.second.outbound = nullptr;
			}

			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			m_OutboundTunnels.erase (expiredTunnel);
		}
	}

	std::vector<std::shared_ptr<InboundTunnel>> TunnelPool::GetInboundTunnels (int num) const
	{
		std::vector<std::shared_ptr<InboundTunnel>> v;
		int i = 0;
		std::shared_ptr<InboundTunnel> slowTunnel;
		std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
		for (const auto & it : m_InboundTunnels)
		{
			if (i >= num) break;
			// A tunnel the pool marked test-failed must never be advertised in
			// a LeaseSet: leases are a commitment that the path works.
			if (it->GetState () == eTunnelStateTestFailed) continue;
			if (it->IsEstablished ())
			{
				if (it->IsSlow () && !slowTunnel)
					slowTunnel = it;
				else
				{
					v.push_back (it);
					i++;
				}
			}
		}
		if (slowTunnel && (int)v.size () < (num / 2 + 1)) v.push_back (slowTunnel);
		return v;
	}

	std::shared_ptr<OutboundTunnel> TunnelPool::GetNextOutboundTunnel (
		std::shared_ptr<OutboundTunnel> excluded, i2p::data::RouterInfo::CompatibleTransports compatible)
	{
		std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
		return GetNextTunnel (m_OutboundTunnels, excluded, compatible);
	}

	std::shared_ptr<InboundTunnel> TunnelPool::GetNextInboundTunnel (
		std::shared_ptr<InboundTunnel> excluded, i2p::data::RouterInfo::CompatibleTransports compatible)
	{
		std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
		return GetNextTunnel (m_InboundTunnels, excluded, compatible);
	}

	template <class TTunnels>
	typename TTunnels::value_type TunnelPool::GetNextTunnel (TTunnels & tunnels, typename TTunnels::value_type excluded,
		i2p::data::RouterInfo::CompatibleTransports compatible)
	{
		if (tunnels.empty ()) return nullptr;
		uint32_t ind = static_cast<uint32_t> (NextRng () % (tunnels.size () / 2 + 1)), i = 0;
		bool skipped = false;
		typename TTunnels::value_type tunnel = nullptr;
		for (const auto & it : tunnels)
		{
			if (it->IsEstablished () && it != excluded && (compatible & it->GetFarEndTransports ()))
			{
				if (it->IsSlow ()
					|| (HasLatencyRequirement () && it->LatencyIsKnown ()
						&& !it->LatencyFitsRange (m_MinLatency, m_MaxLatency)))
				{
					i++;
					skipped = true;
					continue;
				}
				tunnel = it;
				i++;
			}
			if (i > ind && tunnel) break;
		}
		if (!tunnel && skipped)
		{
			ind = NextRng () % (tunnels.size () / 2 + 1), i = 0;
			for (const auto & it : tunnels)
			{
				if (it->IsEstablished () && it != excluded)
				{
					tunnel = it;
					i++;
				}
				if (i > ind && tunnel) break;
			}
		}
		if (!tunnel && excluded && excluded->IsEstablished ()) tunnel = excluded;
		return tunnel;
	}

	std::pair<std::shared_ptr<OutboundTunnel>, bool> TunnelPool::GetNewOutboundTunnel (
		std::shared_ptr<OutboundTunnel> old)
	{
		if (old && old->IsEstablished ()) return std::make_pair (old, false);
		std::shared_ptr<OutboundTunnel> tunnel;
		bool freshTunnel = false;
		if (old)
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			for (const auto & it : m_OutboundTunnels)
				if (it->IsEstablished () && old->GetEndpointIdentHash () == it->GetEndpointIdentHash ())
				{
					tunnel = it;
					break;
				}
		}

		if (!tunnel)
		{
			tunnel = GetNextOutboundTunnel ();
			freshTunnel = true;
		}
		return std::make_pair (tunnel, freshTunnel);
	}

	void TunnelPool::CreateTunnels ()
	{
		CreateTunnels (i2p::util::GetSecondsSinceEpoch ());
	}

	void TunnelPool::CreateTunnels (uint64_t ts)
	{
		if (!IsActive ()) return;
		const int failures = m_ConsecutiveBuildFailures.load (std::memory_order_relaxed);
		// The ladder is also the minimum delay between build rounds: a pool
		// that keeps failing must not start a new round on every tick.
		if (ts < m_NextBuildTime.load (std::memory_order_relaxed)) return;
		bool attempted = false;
		int num = 0;
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			for (const auto & it : m_OutboundTunnels)
				if (it->IsEstablished ()) num++;
		}
		const int pendingOutbound = static_cast<int> (tunnels.GetNumPendingTunnels (this, false));
		num = ComputeBuildRequestCount (
			PoolBuildTarget (GetDemand (), GetNumOutboundTunnels ()), num, pendingOutbound, failures);
		if (num > 0)
		{
			// CreateOutboundTunnel() must run without any pool mutex: it can
			// publish a zero-hop tunnel synchronously through TunnelCreated().
			attempted = true;
			for (int i = 0; i < num; i++) CreateOutboundTunnel (ts);
		}

		num = 0;
		{
			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			for (const auto & it : m_InboundTunnels)
				if (it->IsEstablished ()) num++;
		}
		const int pendingInbound = static_cast<int> (tunnels.GetNumPendingTunnels (this, true));
		num = ComputeBuildRequestCount (
			PoolBuildTarget (GetDemand (), GetNumInboundTunnels ()), num, pendingInbound, failures);
		bool createdInbound = false;
		if (num > 0)
		{
			attempted = true;
			createdInbound = true;
			for (int i = 0; i < num; i++) CreateInboundTunnel (ts);
		}

		if (attempted) m_NextBuildTime.store (ts + GetTunnelBuildBackoff (failures), std::memory_order_relaxed);

		if (createdInbound && m_NumInboundHops.load (std::memory_order_relaxed) <= 0)
		{
			if (auto destination = GetLocalDestination ()) // zero hops IB
				destination->SetLeaseSetUpdated (true); // update LeaseSet immediately
		}
	}

	void TunnelPool::TestTunnels (uint64_t ts)
	{
		const uint64_t nowMs = i2p::util::GetMillisecondsSinceEpoch ();
		const uint64_t nowUs = i2p::util::GetMonotonicMicroseconds ();
		// Tests are kept across ticks: a reply may legitimately arrive after
		// this call. Only a test whose own deadline has passed counts as a
		// failed test.
		std::vector<TunnelTest> expiredTests;
		{
			std::unique_lock<std::mutex> l (m_TestsMutex);
			for (auto it = m_Tests.begin (); it != m_Tests.end ();)
			{
				if (it->second.expiration <= nowUs)
				{
					expiredTests.push_back (it->second);
					it = m_Tests.erase (it);
				}
				else
					++it;
			}
		}

		// Phase one: decide under the pool locks, without ever creating a
		// tunnel. CreateInboundTunnel()/CreateOutboundTunnel() publish
		// zero-hop tunnels synchronously through TunnelCreated(), which takes
		// the same container mutex, so calling them here would self-deadlock.
		bool createOutbound = false, createInbound = false, inboundRemoved = false;
		for (auto & test : expiredTests)
		{
			if (!IsCurrentTunnelTest (test)) continue;
			if (test.outbound && !test.outbound->IsFailed () && test.outbound->GetState () != eTunnelStateExpiring)
			{
				const int strikes = test.outbound->AddTestStrike ();
				LogPrint (eLogWarning, "Tunnels: Test of outbound tunnel ", test.outbound->GetTunnelID (),
					" failed, strike ", strikes, " of ", TUNNEL_POOL_TEST_STRIKES);
				if (strikes >= TUNNEL_POOL_TEST_STRIKES)
				{
					test.outbound->SetState (eTunnelStateFailed);
					std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
					if (m_OutboundTunnels.erase (test.outbound))
					{
						createOutbound = true;
						LogPrint (
							eLogDebug, "Tunnels: Outbound tunnel ", test.outbound->GetTunnelID (), " failed its tests");
					}
				}
			}
			if (test.inbound && !test.inbound->IsFailed () && test.inbound->GetState () != eTunnelStateExpiring)
			{
				const int strikes = test.inbound->AddTestStrike ();
				LogPrint (eLogWarning, "Tunnels: Test of inbound tunnel ", test.inbound->GetTunnelID (),
					" failed, strike ", strikes, " of ", TUNNEL_POOL_TEST_STRIKES);
				if (strikes >= TUNNEL_POOL_TEST_STRIKES)
				{
					test.inbound->SetState (eTunnelStateFailed);
					{
						std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
						if (m_InboundTunnels.erase (test.inbound))
						{
							createInbound = true;
							inboundRemoved = true;
							LogPrint (eLogDebug, "Tunnels: Inbound tunnel ", test.inbound->GetTunnelID (),
								" failed its tests");
						}
					}
				}
			}
		}

		// A tunnel that the build path already failed while a test was in
		// flight is dead too; keep the pool consistent with the container.
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			for (auto it = m_OutboundTunnels.begin (); it != m_OutboundTunnels.end ();)
			{
				if ((*it)->IsFailed ())
				{
					it = m_OutboundTunnels.erase (it);
					createOutbound = true;
				}
				else
					++it;
			}
		}
		{
			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			for (auto it = m_InboundTunnels.begin (); it != m_InboundTunnels.end ();)
			{
				if ((*it)->IsFailed ())
				{
					it = m_InboundTunnels.erase (it);
					createInbound = true;
					inboundRemoved = true;
				}
				else
					++it;
			}
		}

		// Phase two: create and publish outside every pool lock.
		if (createOutbound) CreateOutboundTunnel (ts);
		if (createInbound) CreateInboundTunnel (ts);
		if (inboundRemoved || createInbound)
		{
			if (auto destination = GetLocalDestination ()) destination->SetLeaseSetUpdated (true);
		}

		// new tests
		auto destination = GetLocalDestination ();
		if (!destination) return;
		const auto run = destination->ReplyKeyGeneration ();
		if (!run) return;
		std::vector<std::pair<std::shared_ptr<OutboundTunnel>, std::shared_ptr<InboundTunnel>>> newTests;
		// Snapshots: the containers can be mutated by tunnel build replies
		// and by DetachTunnels() while this thread works.
		std::vector<std::shared_ptr<OutboundTunnel>> outboundTunnels;
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			for (auto & it : m_OutboundTunnels)
				if (it->IsEstablished ()) outboundTunnels.push_back (it);
		}
		if (outboundTunnels.empty ()) return;
		{
			std::lock_guard<std::mutex> l (m_RngMutex);
			std::shuffle (outboundTunnels.begin (), outboundTunnels.end (), m_Rng);
		}
		std::vector<std::shared_ptr<InboundTunnel>> inboundTunnels;
		{
			std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
			for (auto & it : m_InboundTunnels)
				if (it->IsEstablished ()) inboundTunnels.push_back (it);
		}
		// Record traffic before skipping tests of active paths.
		// Profile locks stay outside both tunnel list locks.
		const auto sampledAt = i2p::util::GetMonotonicSeconds ();
		for (const auto & inbound : inboundTunnels) inbound->SampleThroughput (sampledAt);
		std::erase_if (inboundTunnels,
			[nowMs] (const auto & inbound) { return ShouldSkipTunnelTest (nowMs, inbound->GetLastReceiveTimeMs ()); });
		if (inboundTunnels.empty ()) return;
		{
			std::lock_guard<std::mutex> l (m_RngMutex);
			std::shuffle (inboundTunnels.begin (), inboundTunnels.end (), m_Rng);
		}
		auto it1 = outboundTunnels.begin ();
		auto it2 = inboundTunnels.begin ();
		while (it1 != outboundTunnels.end () && it2 != inboundTunnels.end ())
		{
			newTests.push_back (std::make_pair (*it1, *it2));
			++it1;
			++it2;
		}
		for (auto & it : newTests)
		{
			uint32_t msgID;
			uint8_t key[32] { };
			uint64_t tag = 0;
			auto clearSecrets = i2p::modern::ScopeExit (
				[&]
				{
					OPENSSL_cleanse (key, sizeof (key));
					OPENSSL_cleanse (&tag, sizeof (tag));
				});
			// Generate every secret before publishing test/key correlation.
			// The guard also cleans the key if tag generation throws. Cover
			// the complete test construction because message-header helpers
			// may draw their own random IDs through the same provider.
			try
			{
				i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (&msgID), sizeof (msgID) });
				i2p::crypto::FillRandomBytes (key);
				i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (&tag), sizeof (tag) });
				auto msg = CreateTunnelTestMsg (msgID);
				if (!msg) continue;
				const auto sentTime = bufbe64toh (msg->GetPayload () + TUNNEL_TEST_TIMESTAMP_OFFSET);
				msg = i2p::garlic::WrapECIESX25519Message (msg, key, tag);
				if (!msg)
				{
					LogPrint (eLogWarning, "TunnelPool: Cannot encrypt tunnel test");
					continue;
				}
				// Reserve the local test id before admitting reply material.
				// A duplicate cannot occupy an otherwise unused receive tag.
				TunnelTest test;
				test.authority = std::make_shared<const TunnelTestAuthority> ();
				test.reply.emplace (run);
				test.outbound = it.first;
				test.inbound = it.second;
				test.sentTime = sentTime;
				test.expiration = sentTime
					+ 1000ULL * GetTunnelTestTimeout (
						it.first->GetNumHops () + it.second->GetNumHops (), i2p::transport::transports.GetLocalDelay ());
				{
					std::unique_lock<std::mutex> l (m_TestsMutex);
					// A random ID collision must not replace another live attempt.
					if (!m_Tests.emplace (msgID, test).second) continue;
				}
				bool submitted = false;
				auto retireUnsentTest = i2p::modern::ScopeExit (
					[&]
					{
						if (submitted) return;
						(void)RetireTunnelTest (msgID, test.authority);
					});
				auto s = shared_from_this ();
				msg->onDrop = [msgID, authority = test.authority, s] () { s->HandleTunnelTestDrop (msgID, authority); };
				// A failed local registration says nothing about either peer.
				// The guard retires only this test, without scoring the route.
				if (!IsCurrentTunnelTest (test) || destination != GetLocalDestination ()
					|| !destination->AddECIESx25519Key (key, tag, run)) continue;
				it.first->SendTunnelDataMsgTo (it.second->GetNextIdentHash (), it.second->GetNextTunnelID (), msg);
				submitted = true;
			}
			catch (const std::exception &)
			{
				LogPrint (eLogError, "TunnelPool: Tunnel test preparation failed");
				break;
			}
			catch (...)
			{
				LogPrint (eLogError, "TunnelPool: Tunnel test preparation failed");
				break;
			}
		}
	}

	std::optional<TunnelPool::TunnelTest> TunnelPool::RetireTunnelTest (
		uint32_t msgID, const std::shared_ptr<const TunnelTestAuthority> & authority)
	{
		std::optional<TunnelTest> retired;
		{
			std::unique_lock<std::mutex> l (m_TestsMutex);
			auto entry = m_Tests.find (msgID);
			if (authority && entry != m_Tests.end () && entry->second.authority == authority)
			{
				retired.emplace (std::move (entry->second));
				m_Tests.erase (entry);
			}
		}
		return retired;
	}

	bool TunnelPool::IsCurrentTunnelTest (const TunnelTest & test) const
	{
		const auto destination = GetLocalDestination ();
		if (!test.reply) return !destination;
		return IsActive () && destination && test.reply->IsCurrent (*destination)
			&& (!test.inbound || test.inbound->GetTunnelPool ().get () == this)
			&& (!test.outbound || test.outbound->GetTunnelPool ().get () == this);
	}

	void TunnelPool::HandleTunnelTestDrop (uint32_t msgID, const std::shared_ptr<const TunnelTestAuthority> & authority)
	{
		auto retired = RetireTunnelTest (msgID, authority);
		// A reply, detach or replacement revokes the old drop callback's
		// authority to remove or penalize any tunnel, even the same pair.
		if (!retired || !retired->outbound) return;
		if (!IsCurrentTunnelTest (*retired)) return;
		retired->outbound->SetState (eTunnelStateFailed);
		{
			std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
			m_OutboundTunnels.erase (retired->outbound);
		}
	}

	void TunnelPool::ManageTunnels (uint64_t ts)
	{
		if (!IsActive ()) return;
		if (ts > m_NextManageTime
			|| ts + 2 * TUNNEL_POOL_MANAGE_INTERVAL < m_NextManageTime) // in case if clock was adjusted
		{
			auto destination = GetLocalDestination ();
			if (!destination || !destination->IsIdling ())
			{
				CreateTunnels (ts);
				TestTunnels (ts);
				m_InboundPeerOrdering.CleanUp (ts);
				m_OutboundPeerOrdering.CleanUp (ts);
			}
			m_NextManageTime = ts + TUNNEL_POOL_MANAGE_INTERVAL + (tunnels.GetRng () % TUNNEL_POOL_MANAGE_INTERVAL) / 2;
		}
	}

	void TunnelPool::ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg)
	{
		auto destination = GetLocalDestination ();
		if (destination)
			destination->ProcessGarlicMessage (msg);
		else
			LogPrint (eLogWarning, "Tunnels: Local destination doesn't exist, dropped");
	}

	void TunnelPool::ProcessDeliveryStatus (std::shared_ptr<I2NPMessage> msg)
	{
		auto destination = GetLocalDestination ();
		if (destination)
			destination->ProcessDeliveryStatusMessage (msg);
		else
			LogPrint (eLogWarning, "Tunnels: Local destination doesn't exist, dropped");
	}

	void TunnelPool::ProcessTunnelTest (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg || !msg->HasHeader () || msg->GetTypeID () != eI2NPTunnelTest
			|| msg->GetSize () != TUNNEL_TEST_SIZE || msg->GetPayloadLength () != TUNNEL_TEST_SIZE || !msg->from)
			return;
		const uint8_t * buf = msg->GetPayload ();
		ProcessTunnelTestEcho (bufbe32toh (buf + TUNNEL_TEST_MSGID_OFFSET),
			bufbe64toh (buf + TUNNEL_TEST_TIMESTAMP_OFFSET), msg->from.get ());
	}

	bool TunnelPool::ProcessTunnelTest (uint32_t msgID, uint64_t timestamp)
	{
		return ProcessTunnelTestEcho (msgID, timestamp, nullptr);
	}

	bool TunnelPool::ProcessTunnelTestEcho (uint32_t msgID, uint64_t timestamp, const InboundTunnel * inbound)
	{
		uint64_t now;
		TunnelTest test;
		{
			std::unique_lock<std::mutex> l (m_TestsMutex);
			now = i2p::util::GetMonotonicMicroseconds ();
			auto it = m_Tests.find (msgID);
			// A delayed echo must not claim a reused ID. Leave a late
			// test for its own timeout, even before the next pool tick.
			if (it == m_Tests.end () || it->second.sentTime != timestamp || timestamp > now
				|| now - timestamp > TUNNEL_POOL_TEST_TIMEOUT_MAX * 1000U || now >= it->second.expiration
				|| (inbound && it->second.inbound.get () != inbound)) return false;
			test = std::move (it->second);
			m_Tests.erase (it);
		}
		if (!IsCurrentTunnelTest (test)) return false;
		{
			const auto dlt = static_cast<int> (now - timestamp);
			LogPrint (eLogDebug, "Tunnels: Test of ", msgID, " successful. ", dlt, " microseconds");
			i2p::transport::transports.ObserveTunnelTest (static_cast<uint64_t> (dlt));
			int numHops = 0;
			if (test.outbound) numHops += test.outbound->GetNumHops ();
			if (test.inbound) numHops += test.inbound->GetNumHops ();
			if (numHops && dlt)
			{
				const auto delay = static_cast<uint32_t> (std::max (1, dlt / numHops / 1000));
				const auto sampledAt = i2p::util::GetMonotonicSeconds ();
				auto observe = [delay, sampledAt] (const auto & peer)
				{
					if (!peer) return;
					if (auto profile = i2p::data::GetRouterProfileIfExists (peer->GetIdentHash ()))
						profile->ObserveTunnel (delay, 0, sampledAt);
				};
				if (test.outbound) test.outbound->VisitTunnelHops (observe);
				if (test.inbound) test.inbound->VisitTunnelHops (observe);
			}
			// The round trip covers both paths, so each tunnel is charged only
			// its share of the measured time (hops of that tunnel over the total
			// hops). A zero-hop tunnel has no share, hence the dlt/2 fallback,
			// and the sample is added to the tunnel's mean rather than replacing
			// it. A successful test clears the strike ladder and restores a
			// tunnel that an earlier test had demoted.
			if (test.outbound)
			{
				test.outbound->ResetTestStrikes ();
				if (test.outbound->GetState () != eTunnelStateExpiring)
					test.outbound->SetState (eTunnelStateEstablished);
				// update latency
				int latency = 0;
				if (numHops) latency = dlt * test.outbound->GetNumHops () / numHops;
				if (!latency) latency = dlt / 2;
				test.outbound->AddLatencySample (latency);
			}
			if (test.inbound)
			{
				test.inbound->ResetTestStrikes ();
				if (test.inbound->GetState () != eTunnelStateExpiring) test.inbound->SetState (eTunnelStateEstablished);
				// update latency
				int latency = 0;
				if (numHops) latency = dlt * test.inbound->GetNumHops () / numHops;
				if (!latency) latency = dlt / 2;
				test.inbound->AddLatencySample (latency);
			}
		}
		return true;
	}

	bool TunnelPool::IsExploratory () const
	{
		return i2p::tunnel::tunnels.GetExploratoryPool () == shared_from_this ();
	}

	// Hop selection first tries the client-tunnel candidate set (the
	// high-bandwidth variant when this pool serves a high-bandwidth
	// router), then falls back once to the general random set, so one
	// exhausted filter cannot fail an entire path build. The pool's peer
	// ordering key keeps the per-pool peer order stable across builds
	// without pinning the same peers forever. When the previous hop is
	// this router - the first hop of the path - a peer whose subnet
	// already has too many established connections is refused; only the
	// transport layer can decide that.
	std::shared_ptr<const i2p::data::RouterInfo> TunnelPool::SelectNextHop (
		std::shared_ptr<const i2p::data::RouterInfo> prevHop, bool reverse, bool endpoint)
	{
		bool tryClient = !IsExploratory () && !i2p::context.IsLimitedConnectivity ();
		const auto local = i2p::context.GetRouterInfo ().GetIdentity ();
		const bool first
			= local && prevHop && prevHop->GetIdentity () && prevHop->GetIdentHash () == local->GetIdentHash ();
		const bool compare = tryClient && i2p::data::TunnelPerformance::Compare (true, tunnels.GetRng ());
		const auto now = i2p::util::GetMonotonicSeconds ();
		std::shared_ptr<const i2p::data::RouterInfo> preferred, hop;
		auto tier = i2p::data::TunnelPerformance::Tier::Unknown;
		for (int i = 0; i < TUNNEL_POOL_MAX_HOP_SELECTION_ATTEMPTS; i++)
		{
			hop = tryClient
				? (m_IsHighBandwidth ? i2p::data::netdb.GetHighBandwidthRandomRouter (prevHop, reverse, endpoint,
										   reverse ? &m_InboundPeerOrdering : &m_OutboundPeerOrdering)
									 : i2p::data::netdb.GetRandomRouter (prevHop, reverse, endpoint, true,
										   reverse ? &m_InboundPeerOrdering : &m_OutboundPeerOrdering))
				: i2p::data::netdb.GetRandomRouter (prevHop, reverse, endpoint, false);
			if (hop)
			{
				const auto profile = hop->GetProfileIfExists ();
				if (!ProfileAllowsHop (profile)) continue;
				if (first && i2p::transport::transports.IsTooManyConnectionsFromSubnet (hop))
				{
					Decisions::Record (Decisions::Transport::Subnet);
					continue;
				}
				if (!compare || !tryClient) return hop;
				const auto candidate
					= profile ? profile->Performance (now) : i2p::data::TunnelPerformance::Tier::Unknown;
				// Compare at most two random candidates. Ties
				// retain the first draw. Admission and path
				// diversity remain mandatory after selection.
				if (preferred) return candidate > tier ? hop : preferred;
				preferred = hop;
				tier = candidate;
			}
			else if (preferred)
				break;
			else if (tryClient)
				tryClient = false;
			else
				return nullptr;
		}
		return preferred;
	}

	bool TunnelPool::StandardSelectPeers (Path & path, int numHops, bool inbound, SelectHopFunc nextHop)
	{
		if (!m_PeerListsValid) return false;
		if (!path.peers.empty () || numHops <= 0 || numHops > (inbound ? MAX_INBOUND_HOPS : MAX_NUM_RECORDS))
			return false;
		TunnelPathDiversity diversity (m_DiversityRejections);
		const bool clientTunnel = !IsExploratory ();
		int start = 0;
		auto prevHop = i2p::context.GetRouterInfoSnapshot ();
		if (!prevHop || !prevHop->GetIdentity ()) return false;
		bool hasTrustedRouters;
		{
			std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
			hasTrustedRouters = !m_TrustedRouters.empty ();
		}
		const auto firstRole = GetTunnelPeerRole (start, numHops, inbound);
		if (i2p::transport::transports.RoutesRestricted () || hasTrustedRouters)
		{
			/* if routes are restricted or trusted prepend trusted first hop */
			auto hop
				= hasTrustedRouters ? SelectTrustedRouter (inbound) : i2p::transport::transports.GetRestrictedPeer ();
			if (!hop || !IsRouterUsableForTunnel (*hop, prevHop.get (), firstRole, inbound, clientTunnel)
				|| !diversity.Admit (hop))
				return false;
			path.Add (hop);
			prevHop = hop;
			start++;
		}
		else if (i2p::transport::transports.GetNumPeers () > 100
			|| (inbound
				&& (i2p::transport::transports.GetNumPeers () > 25
					|| (i2p::context.IsLimitedConnectivity () && i2p::transport::transports.GetNumPeers () > 0))))
		{
			auto r
				= i2p::transport::transports.GetRandomPeer (m_IsHighBandwidth && !i2p::context.IsLimitedConnectivity (),
					inbound ? &m_InboundPeerOrdering : &m_OutboundPeerOrdering, clientTunnel);
			// A connected peer is only a candidate source. It must pass
			// the same admission predicate and diversity check as any
			// other first hop.
			if (r && IsRouterUsableForTunnel (*r, prevHop.get (), firstRole, inbound, clientTunnel)
				&& diversity.Admit (r))
			{
				prevHop = r;
				path.Add (r);
				start++;
			}
		}

		for (int i = start; i < numHops; i++)
		{
			const auto role = GetTunnelPeerRole (i, numHops, inbound);
			std::shared_ptr<const i2p::data::RouterInfo> hop;
			for (int attempt = 0; attempt < TUNNEL_POOL_MAX_HOP_SELECTION_ATTEMPTS; ++attempt)
			{
				hop = nextHop (prevHop, inbound, i == numHops - 1);
				if (!hop) break;
				// The same admission predicate the reuse path uses; NetDb has
				// usually applied it already, this keeps the two paths equal.
				if (!IsRouterUsableForTunnel (*hop, prevHop.get (), role, inbound, clientTunnel))
				{
					LogPrint (eLogDebug, "Tunnels: Rejecting peer ",
						i2p::data::GetIdentHashAbbreviation (hop->GetIdentHash ()), " for the tunnel path");
					hop = nullptr;
					continue;
				}
				if (diversity.Admit (hop)) break;
				hop = nullptr;
			}
			if (!hop && i == start) // if no suitable peer found for the first hop, try already connected
			{
				LogPrint (eLogInfo, "Tunnels: Can't select next hop for a tunnel. Trying already connected");
				hop = i2p::transport::transports.GetRandomPeer (
					false, inbound ? &m_InboundPeerOrdering : &m_OutboundPeerOrdering, clientTunnel);
				// Compare against the hop this peer would actually connect to,
				// not against our own RouterInfo, which is only a stand-in at
				// the start of a path.
				if (hop
					&& (!hop->IsECIES () || !IsRouterUsableForTunnel (*hop, prevHop.get (), role, inbound, clientTunnel)
						|| !diversity.Admit (hop)))
					hop = nullptr;
			}
			if (!hop)
			{
				LogPrint (eLogError, "Tunnels: Can't select a compatible next hop");
				return false;
			}
			prevHop = hop;
			path.Add (hop);
		}
		path.farEndTransports = prevHop->GetCompatibleTransports (inbound); // last hop
		return true;
	}

	bool TunnelPool::SelectPeers (Path & path, bool isInbound)
	{
		if (!m_PeerListsValid) return false;
		// explicit peers in use
		bool hasExplicitPeers;
		int numHops, variance;
		{
			std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
			hasExplicitPeers = !m_ExplicitPeers.empty ();
			numHops = isInbound ? GetNumInboundHops () : GetNumOutboundHops ();
			variance = isInbound ? m_InboundVariance.load () : m_OutboundVariance.load ();
		}
		if (hasExplicitPeers) return SelectExplicitPeers (path, isInbound);
		// Draw from a coherent pair, even during reconfiguration.
		if (variance)
		{
			const int offset = static_cast<int> (tunnels.GetRng () % (std::abs (variance) + 1));
			numHops += variance < 0 ? -offset : offset;
		}
		// Defense in depth: even a stale or misconfigured variance must never
		// produce a path longer than the build record table can describe.
		const int maxHops = isInbound ? MAX_INBOUND_HOPS : MAX_NUM_RECORDS;
		if (numHops > maxHops) numHops = maxHops;
		// peers is empty
		if (numHops <= 0) return true;
		// custom peer selector in use? Copy the registration under the lock
		// and call it outside: a selector is allowed to call back into the
		// pool without self-deadlocking on m_CustomPeerSelectorMutex, and the
		// handle pins its owner for the duration of the call.
		const auto selector = GetCustomPeerSelector ();
		switch (selector.TrySelectPeers (path, numHops, isInbound))
		{
		case TunnelPeerSelectorHandle::Result::Accepted:
		{
			// A matched destination may append a gateway. Check
			// the complete path, including any custom suffix, in
			// TunnelConfig hop order.
			if (path.peers.size () < static_cast<size_t> (numHops)
				|| path.peers.size () > static_cast<size_t> (maxHops))
				return false;
			if (!isInbound) return ValidatePeers (path.peers, false);
			std::reverse (path.peers.begin (), path.peers.end ());
			const bool valid = ValidatePeers (path.peers, true);
			std::reverse (path.peers.begin (), path.peers.end ());
			return valid;
		}
		case TunnelPeerSelectorHandle::Result::Rejected: return false;
		case TunnelPeerSelectorHandle::Result::OwnerGone:
			// The selector's owner was released: drop any partial path and fall
			// back to the standard algorithm instead of using half a tunnel.
			path.peers.clear ();
			path.farEndTransports = i2p::data::RouterInfo::eAllTransports;
			break;
		case TunnelPeerSelectorHandle::Result::NoSelector:
		default: break;
		}
		return StandardSelectPeers (path, numHops, isInbound,
			std::bind (
				&TunnelPool::SelectNextHop, this, std::placeholders::_1, std::placeholders::_2, std::placeholders::_3));
	}

	bool TunnelPool::SelectExplicitPeers (Path & path, bool isInbound)
	{
		if (!m_PeerListsValid) return false;
		std::vector<i2p::data::IdentHash> explicitPeers;
		{
			std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
			explicitPeers = m_ExplicitPeers;
			if (explicitPeers.empty () || !AllowsAdjacentPeer (m_TrustedRouters, explicitPeers.front ())) return false;
		}
		if (!AllowsDirectTransport (explicitPeers.front ())) return false;
		int numHops = isInbound ? m_NumInboundHops.load (std::memory_order_relaxed)
								: m_NumOutboundHops.load (std::memory_order_relaxed);
		const int maxHops = isInbound ? MAX_INBOUND_HOPS : MAX_NUM_RECORDS;
		if (numHops > maxHops) numHops = maxHops;
		if (static_cast<size_t> (numHops) > explicitPeers.size ()) return false;
		std::vector<std::shared_ptr<const i2p::data::RouterInfo>> selected;
		selected.reserve (static_cast<size_t> (numHops));
		for (int i = 0; i < numHops; i++)
		{
			const auto & ident = explicitPeers[static_cast<size_t> (i)];
			auto r = i2p::data::netdb.FindRouter (ident);
			if (!r)
			{
				LogPrint (eLogInfo, "Tunnels: Can't find router for ", ident.ToBase64 ());
				i2p::data::netdb.RequestDestination (ident);
				return false;
			}
			selected.push_back (std::move (r));
		}
		std::vector<std::shared_ptr<const i2p::data::RouterInfo>> configOrder (selected);
		if (isInbound) std::reverse (configOrder.begin (), configOrder.end ());
		TunnelPathDiversity diversity (m_DiversityRejections);
		if (!ValidateTunnelPath (configOrder, isInbound, m_IsHighBandwidth, diversity))
		{
			LogPrint (eLogError, "Tunnels: Explicit peer path is not usable for a tunnel");
			return false;
		}
		for (int i = 0; i < numHops; i++)
		{
			const auto & r = selected[static_cast<size_t> (i)];
			path.Add (r);
			if (i == numHops - 1) path.farEndTransports = r->GetCompatibleTransports (isInbound);
		}
		return true;
	}

	std::shared_ptr<const i2p::data::RouterInfo> TunnelPool::SelectTrustedRouter (bool inbound) const
	{
		std::vector<i2p::data::IdentHash> trustedRouters;
		{
			std::lock_guard<std::mutex> lock (m_PeersConfigMutex);
			trustedRouters = m_TrustedRouters;
		}
		size_t count = trustedRouters.size ();
		if (!count) return nullptr;
		std::shared_ptr<const i2p::data::RouterInfo> r;
		const size_t ind = tunnels.GetRng () % count;
		for (size_t i = 0; i < count; i++)
		{
			auto & ident = trustedRouters[(ind + i) % count];
			if (!AllowsDirectTransport (ident)) continue;
			if (inbound)
			{
				if (i2p::transport::transports.IsConnected (ident))
				{
					r = i2p::data::netdb.FindRouter (ident);
					break;
				}
			}
			else
			{
				auto r1 = i2p::data::netdb.FindRouter (ident);
				if (!r1) i2p::data::netdb.RequestDestination (ident, nullptr); // request one if not in NetDB
				if (r1 && !r1->IsUnreachable () && r1->IsReachableFrom (i2p::context.GetRouterInfo ()))
				{
					r = r1;
					break;
				}
			}
		}
		return r;
	}

	void TunnelPool::CreateInboundTunnel (uint64_t ts)
	{
		if (GetNumInboundHops () > 0 && !tunnels.CanStartBuild (this)) return;
		LogPrint (eLogDebug, "Tunnels: Creating destination inbound tunnel...");
		Path path;
		if (SelectPeers (path, true))
		{
			// if we are out of inbound tunnels and last outbound was not create
			// recently most like it's dead
			bool hasInbound = false, recentOutbound = false;
			{
				std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
				hasInbound = !m_InboundTunnels.empty ();
			}
			if (!hasInbound)
			{
				std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
				recentOutbound = !m_OutboundTunnels.empty ()
					&& ts < (*m_OutboundTunnels.begin ())->GetCreationTime ()
							+ TUNNEL_POOL_TUNNEL_CREATED_RECENTLY_INTERVAL;
			}
			auto outboundTunnel
				= (hasInbound || recentOutbound) ? GetNextOutboundTunnel (nullptr, path.farEndTransports) : nullptr;
			if (!outboundTunnel) outboundTunnel = tunnels.GetNextOutboundTunnel ();
			std::shared_ptr<TunnelConfig> config;
			if (!path.peers.empty ())
			{
				path.Reverse ();
				config = std::make_shared<TunnelConfig> (path.peers, path.farEndTransports);
			}
			auto tunnel = tunnels.CreateInboundTunnel (config, shared_from_this (), outboundTunnel);
			if (tunnel && tunnel->IsEstablished ()) // zero hops
				TunnelCreated (tunnel);
		}
		else
			LogPrint (eLogError, "Tunnels: Can't create inbound tunnel, no peers available");
	}

	void TunnelPool::RecreateInboundTunnel (std::shared_ptr<InboundTunnel> tunnel)
	{
		// Avoid replacing every expiring path after a reduction.
		// The normal build round will refill the reduced target.
		if (GetDemand () != PoolDemand::Active) return;
		if (!AcceptsInboundLength (tunnel->GetNumHops ()) || IsExploratory () || tunnel->IsSlow ()
			|| !CanReuseTunnelPeers (*tunnel))
		{
			CreateInboundTunnel (i2p::util::GetSecondsSinceEpoch ());
			return;
		}
		auto outboundTunnel = GetNextOutboundTunnel (nullptr, tunnel->GetFarEndTransports ());
		if (!outboundTunnel) outboundTunnel = tunnels.GetNextOutboundTunnel ();
		LogPrint (eLogDebug, "Tunnels: Re-creating destination inbound tunnel...");
		std::shared_ptr<TunnelConfig> config;
		auto peers = tunnel->GetPeers ();
		if (!peers.empty () && !ValidatePeers (peers, true))
		{
			CreateInboundTunnel (i2p::util::GetSecondsSinceEpoch ());
			return;
		}
		if (!peers.empty ()) config = std::make_shared<TunnelConfig> (peers, tunnel->GetFarEndTransports ());
		if (peers.empty () || config)
		{
			auto newTunnel = tunnels.CreateInboundTunnel (config, shared_from_this (), outboundTunnel);
			if (!newTunnel) return;
			if (newTunnel->IsEstablished ()) // zero hops
				TunnelCreated (newTunnel);
			else
				newTunnel->SetRecreated (true);
		}
	}

	void TunnelPool::CreateOutboundTunnel (uint64_t ts)
	{
		if (GetNumOutboundHops () > 0 && !tunnels.CanStartBuild (this)) return;
		LogPrint (eLogDebug, "Tunnels: Creating destination outbound tunnel...");
		Path path;
		if (SelectPeers (path, false))
		{
			// A zero-hop outbound path delivers locally and configures no
			// reply hop, so it does not need an inbound tunnel. Requiring one
			// kept a zero-hop pool empty after its last inbound tunnel failed
			// its tests, even though nothing was missing to build the path.
			if (!OutboundPathNeedsInboundTunnel (path.peers.size ()))
			{
				auto tunnel = tunnels.CreateOutboundTunnel (nullptr, shared_from_this ());
				if (tunnel && tunnel->IsEstablished ()) // zero hops
					TunnelCreated (tunnel);
				return;
			}
			// if we are out of outbound tunnels and last inbound was not create
			// recently most like it's dead
			bool hasOutbound = false, recentInbound = false;
			{
				std::unique_lock<std::mutex> l (m_OutboundTunnelsMutex);
				hasOutbound = !m_OutboundTunnels.empty ();
			}
			if (!hasOutbound)
			{
				std::unique_lock<std::mutex> l (m_InboundTunnelsMutex);
				recentInbound = !m_InboundTunnels.empty ()
					&& ts < (*m_InboundTunnels.begin ())->GetCreationTime ()
							+ TUNNEL_POOL_TUNNEL_CREATED_RECENTLY_INTERVAL;
			}
			auto inboundTunnel
				= (hasOutbound || recentInbound) ? GetNextInboundTunnel (nullptr, path.farEndTransports) : nullptr;
			if (!inboundTunnel) inboundTunnel = tunnels.GetNextInboundTunnel ();
			if (!inboundTunnel)
			{
				LogPrint (eLogError, "Tunnels: Can't create outbound tunnel, no inbound tunnels found");
				return;
			}

			// The early zero-hop branch above guarantees a non-empty path
			// here: only a real outbound path configures a reply hop.
			auto config = std::make_shared<TunnelConfig> (path.peers, inboundTunnel->GetNextTunnelID (),
				inboundTunnel->GetNextIdentHash (), path.farEndTransports);

			tunnels.CreateOutboundTunnel (config, inboundTunnel->GetTunnelPool (), shared_from_this ());
		}
		else
			LogPrint (eLogError, "Tunnels: Can't create outbound tunnel, no peers available");
	}

	void TunnelPool::RecreateOutboundTunnel (std::shared_ptr<OutboundTunnel> tunnel)
	{
		// Avoid replacing every expiring path after a reduction.
		// The normal build round will refill the reduced target.
		if (GetDemand () != PoolDemand::Active) return;
		if (!AcceptsOutboundLength (tunnel->GetNumHops ()) || IsExploratory () || tunnel->IsSlow ()
			|| !CanReuseTunnelPeers (*tunnel))
		{
			CreateOutboundTunnel (i2p::util::GetSecondsSinceEpoch ());
			return;
		}
		auto peers = tunnel->GetPeers ();
		// Same rule as CreateOutboundTunnel(): a zero-hop outbound path has
		// no reply hop to configure, so it is replaced even when no inbound
		// tunnel exists. Otherwise a zero-hop pool loses its outbound tunnel
		// for good once the inbound replacement is not yet published.
		if (!OutboundPathNeedsInboundTunnel (peers.size ()))
		{
			auto newTunnel = tunnels.CreateOutboundTunnel (nullptr, shared_from_this ());
			if (newTunnel)
			{
				newTunnel->SetTunnelPool (shared_from_this ());
				if (newTunnel->IsEstablished ()) // zero hops
					TunnelCreated (newTunnel);
			}
			return;
		}
		auto inboundTunnel = GetNextInboundTunnel (nullptr, tunnel->GetFarEndTransports ());
		if (!inboundTunnel) inboundTunnel = tunnels.GetNextInboundTunnel ();
		if (inboundTunnel)
		{
			LogPrint (eLogDebug, "Tunnels: Re-creating destination outbound tunnel...");
			if (!ValidatePeers (peers, false))
			{
				CreateOutboundTunnel (i2p::util::GetSecondsSinceEpoch ());
				return;
			}
			auto config = std::make_shared<TunnelConfig> (peers, inboundTunnel->GetNextTunnelID (),
				inboundTunnel->GetNextIdentHash (), tunnel->GetFarEndTransports ());
			tunnels.CreateOutboundTunnel (config, inboundTunnel->GetTunnelPool (), shared_from_this ());
		}
		else
			LogPrint (eLogDebug, "Tunnels: Can't re-create outbound tunnel, no inbound tunnels found");
	}

	void TunnelPool::SetCustomPeerSelector (ITunnelPeerSelector * selector, std::shared_ptr<void> owner)
	{
		TunnelPeerSelectorHandle handle (selector, std::move (owner));
		std::scoped_lock lock (m_PeersConfigMutex, m_CustomPeerSelectorMutex);
		++m_ConfigGeneration;
		m_CustomPeerSelector = handle;
	}

	void TunnelPool::UnsetCustomPeerSelector ()
	{
		SetCustomPeerSelector (nullptr);
	}

	bool TunnelPool::HasCustomPeerSelector ()
	{
		std::lock_guard<std::mutex> lock (m_CustomPeerSelectorMutex);
		return m_CustomPeerSelector.HasSelector ();
	}

	bool TunnelPool::CanReuseTunnelPeers (const Tunnel & tunnel) const
	{
		if (!m_PeerListsValid) return false;
		// Reusing the peers of a tunnel that already failed would rebuild the
		// same broken path; the test strikes are evidence that the path does
		// not pass traffic even though the build succeeded.
		if (tunnel.IsFailed () || tunnel.GetTestStrikes () > 0) return false;
		return true;
	}

	bool TunnelPool::ValidatePeers (
		std::vector<std::shared_ptr<const i2p::data::IdentityEx>> & peers, bool inbound) const
	{
		if (!m_PeerListsValid) return false;
		// Inbound TunnelConfig stores the local neighbor last. Custom
		// selectors and renewals must keep the original local-outward order.
		if (!peers.empty ())
		{
			const auto & adjacent = inbound ? peers.back () : peers.front ();
			if (!adjacent || !AllowsDirectTransport (adjacent->GetIdentHash ())) return false;
			std::lock_guard lock (m_PeersConfigMutex);
			if (!AllowsAdjacentPeer (m_TrustedRouters, adjacent->GetIdentHash ())) return false;
			if (!m_ExplicitPeers.empty ())
			{
				if (peers.size () > m_ExplicitPeers.size ()) return false;
				for (size_t i = 0; i < peers.size (); ++i)
				{
					const auto & peer = peers[inbound ? peers.size () - 1 - i : i];
					if (!peer || peer->GetIdentHash () != m_ExplicitPeers[i]) return false;
				}
			}
		}
		const bool clientTunnel = !IsExploratory ();
		std::vector<std::shared_ptr<const i2p::data::RouterInfo>> hops;
		hops.reserve (peers.size ());
		for (const auto & it : peers)
		{
			if (!it) return false;
			auto r = i2p::data::netdb.FindRouter (it->GetIdentHash ());
			if (!r) return false;
			hops.push_back (std::move (r));
		}
		TunnelPathDiversity diversity (m_DiversityRejections);
		// Reuse must pass exactly the same admission rules as fresh
		// selection: blocklist, runtime ban, adjacent reachability,
		// version floor, congestion, ECIES requirement and endpoint
		// families.
		if (!ValidateTunnelPath (hops, inbound, clientTunnel, diversity)) return false;
		for (size_t i = 0; i < peers.size (); i++) peers[i] = hops[i]->GetIdentity (); // updated RouterInfo
		return true;
	}

	std::shared_ptr<InboundTunnel> TunnelPool::GetLowestLatencyInboundTunnel (
		std::shared_ptr<InboundTunnel> exclude) const
	{
		std::shared_ptr<InboundTunnel> tun = nullptr;
		std::unique_lock<std::mutex> lock (m_InboundTunnelsMutex);
		int min = 1000000;
		for (const auto & itr : m_InboundTunnels)
		{
			// The excluded tunnel takes no part in the comparison: selecting it
			// as the "lowest latency alternative" is exactly what the caller
			// asked to avoid.
			if (itr == exclude || !itr->LatencyIsKnown ()) continue;
			auto l = itr->GetMeanLatency ();
			if (l >= min) continue;
			min = l;
			tun = itr;
		}
		return tun;
	}

	std::shared_ptr<OutboundTunnel> TunnelPool::GetLowestLatencyOutboundTunnel (
		std::shared_ptr<OutboundTunnel> exclude) const
	{
		std::shared_ptr<OutboundTunnel> tun = nullptr;
		std::unique_lock<std::mutex> lock (m_OutboundTunnelsMutex);
		int min = 1000000;
		for (const auto & itr : m_OutboundTunnels)
		{
			if (itr == exclude || !itr->LatencyIsKnown ()) continue;
			auto l = itr->GetMeanLatency ();
			if (l >= min) continue;
			min = l;
			tun = itr;
		}
		return tun;
	}
}
}

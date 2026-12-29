/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test netdb dsrm correlation.
 *
 * Checks RequestedDestination correlation for direct and exploratory
 * lookups, recording reply senders once, rejecting DatabaseSearchReply
 * senders outside the requested set and conservative profile lookup
 * failure/success attribution.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "NetDb.hpp"
#include "NetDbRequests.h"
#include "Profiling.h"
#include "RouterContext.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelConfig.h"

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void Initialize (const data::PrivateKeys & keys)
	{
		// DSRM creation reads the local RI. Correlation checks
		// the router context's separate LocalDestination keys.
		assert (keys.GetPublic ());
		context.m_Keys = keys;
		context.GetRouterInfo ().SetRouterIdentity (context.m_Keys.GetPublic ());
		assert (context.GetIdentity () && context.GetRouterInfo ().GetIdentity ());
		assert (context.GetIdentHash () == context.GetRouterInfo ().GetIdentHash ());
	}

	static void WithdrawKeys ()
	{
		context.m_Keys = data::PrivateKeys { };
		assert (!context.GetIdentity () && context.GetRouterInfo ().GetIdentity ());
	}
};
}

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static void CheckStoppedReplies (const IdentHash & target)
	{
		// With no transport service, even a well-formed acknowledgement
		// cannot authorize a follow-up correction or a go-away.
		for (const uint32_t tunnelID : { 0U, 1U })
		{
			auto status = CreateDeliveryStatusMsg (99);
			assert (status && !netdb.SendDatabaseStoreReply (target, tunnelID, std::move (status)));
		}
	}

	static void PublishLocal (bool present)
	{
		std::lock_guard lock (netdb.m_RouterInfosMutex);
		if (present)
			netdb.m_RouterInfos.emplace (context.GetIdentHash (), context.GetSharedRouterInfo ());
		else
			netdb.m_RouterInfos.erase (context.GetIdentHash ());
	}
};

struct NetDbRequestTestAccess
{
	static void CheckMisses (const IdentHash & key, const std::array<IdentHash, 3> & peers)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		unsigned failures = 0;
		auto fail = [&] (auto router)
		{
			assert (!router);
			++failures;
		};
		for (unsigned attempt = 0; attempt < 4; ++attempt)
		{
			auto request = service->CreateRequest (key, false, true, fail);
			assert (request);
			for (const auto & peer : peers) assert (request->CreateRequestMessage (peer));
			if (!attempt)
			{
				service->FinishMiss (request, false);
				assert (!service->GetMissHistory ().Size ());
				continue;
			}
			auto reply = CreateDatabaseSearchReply (key, { });
			assert (reply && reply->GetPayloadLength () >= IdentHash::len);
			std::memcpy (reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, peers.back ().data (),
				IdentHash::len);
			reply->UpdateChks ();
			service->PostDatabaseSearchReplyMsg (std::move (reply));
			assert (io.poll () == 1 && !request->IsActive () && !service->FindRequest (key));
		}
		assert (failures == 4 && service->GetMissHistory ().Size () == 1);
		assert (!service->CreateRequest (key, false, false, fail));
		assert (failures == 5 && service->GetMissHistory ().Hits () == 1);
		NetDbLifecycleTestAccess::PublishLocal (true);
		service->RequestComplete (key, context.GetSharedRouterInfo ());
		assert (io.poll () == 1 && !service->GetMissHistory ().Size ());
		NetDbLifecycleTestAccess::PublishLocal (false);
		assert (service->CreateRequest (key, false, true, fail));
		service->Stop ();
		assert (failures == 6 && !service->GetMissHistory ().Size () && !service->GetMissHistory ().Hits ());
	}

	static void CheckRefresh ()
	{
		NetDbRequests service;
		service.m_Accepting.store (true);
		int probes = 0;
		auto enough = [&]
		{
			++probes;
			return true;
		};
		assert (!service.RefreshDue (10, false, false, enough));
		assert (!service.RefreshDue (10, true, true, enough));
		assert (service.RefreshDue (10, true, false, enough));
		service.m_Refreshed = true;
		service.m_RefreshQueue.emplace_back ();
		assert (service.RefreshDue (10, true, false, enough));
		assert (!probes);
		service.m_RefreshQueue.clear ();
		assert (!service.RefreshDue (10, true, false, enough));
		const auto next = 10 + NetDbRequests::RefreshDelayMs;
		assert (!service.RefreshDue (next - 1, true, false, enough));
		assert (probes == 1 && service.GetSkippedRefreshes () == 1);
		assert (service.RefreshDue (next, true, false, [] { return false; }));
		service.Stop ();
		assert (service.RefreshDue (10, true, false, enough));
		assert (probes == 1 && !service.GetSkippedRefreshes ());
	}

	static void CheckReferrals (
		const IdentHash & key, const IdentHash & first, const IdentHash & second, const IdentHash & hint)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		const auto post = [&] (const IdentHash & from, std::vector<IdentHash> peers)
		{
			auto reply = CreateDatabaseSearchReply (key, std::move (peers));
			assert (reply && reply->GetPayloadLength () >= IdentHash::len);
			std::memcpy (
				reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, from.data (), IdentHash::len);
			reply->UpdateChks ();
			service->PostDatabaseSearchReplyMsg (std::move (reply));
		};
		auto request = service->CreateRequest (key, false, true);
		assert (request->CreateRequestMessage (first));
		assert (request->CreateRequestMessage (second));
		request->m_DiscoveryBudget = 0;
		// A populated RouterInfo does not imply a usable
		// LocalDestination. Neither a queued answer nor a new
		// lookup may spend correlation state without local keys.
		const auto keys = context.GetPrivateKeys ();
		const auto inbound = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		post (first, { hint });
		RouterPublicationTestAccess::WithdrawKeys ();
		assert (!request->CreateRequestMessage (hint));
		assert (!request->CreateRequestMessage (context.GetSharedRouterInfo (), inbound));
		assert (io.poll () == 1 && request->IsActive () && request->GetNumAttempts () == 2);
		assert (!request->IsRequestedPeer (hint) && request->m_RepliedPeers.empty () && request->m_Referrals.empty ());
		RouterPublicationTestAccess::Initialize (keys);
		assert (!service->CreateRequest (key, false, false));
		assert (!request->IsDirect () && !request->CreateRequestMessage (hint));
		assert (request->IsSentDirectly () && request->GetNumAttempts () == 2);
		post (hint, { first });
		post (first, { key, first, second, context.GetIdentHash (), hint, hint });
		post (first, { key });
		assert (io.poll () == 3);
		// The late valid answer improves the next choice without
		// disturbing the second attempt. A replay has no effect.
		assert (request->m_Referrals.size () == 1 && request->m_Referrals.front () == hint);
		assert (request->IsActive () && request->GetNumAttempts () == 2);
		assert (request->m_RepliedPeers.size () == 1 && request->m_RepliedPeers.contains (first));
		post (second, { hint });
		service->m_RequestedDestinations.erase (key);
		request.reset ();
		unsigned failures = 0;
		auto replacement = service->CreateRequest (key, false, true,
			[&] (auto router)
			{
				assert (!router);
				++failures;
			});
		assert (replacement->CreateRequestMessage (second));
		assert (!service->CreateRequest (key, false, false) && !replacement->IsDirect ());
		assert (io.poll () == 1);
		assert (replacement->m_RepliedPeers.empty () && replacement->m_Referrals.empty ());
		replacement->m_Deadline = std::chrono::steady_clock::now ();
		post (second, { hint });
		post (second, { hint });
		assert (io.poll () == 2);
		assert (failures == 1 && !replacement->IsActive () && replacement->GetNumAttempts () == 1);
		replacement.reset ();
		service->Stop ();
	}

	static IdentHash PrepareExploration (const std::shared_ptr<RequestedDestination> & request,
		const IdentHash & directPeer)
	{
		assert (request && request->IsExploratory ());
		if (request->IsDirect ())
		{
			assert (request->CreateRequestMessage (directPeer) && request->IsSentDirectly ());
			return directPeer;
		}
		assert (!request->CreateRequestMessage (directPeer) && !request->GetNumAttempts ());
		const auto peer = std::make_shared<LocalRouterInfo> ();
		peer->SetRouterIdentity (PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false).GetPublic ());
		const auto message = request->CreateRequestMessage (peer, std::make_shared<tunnel::ZeroHopsInboundTunnel> ());
		assert (message && message->GetTypeID () == eI2NPGarlic && !request->IsSentDirectly ());
		return peer->GetIdentHash ();
	}

	static void CheckDiscoveredBounds (const IdentHash & key, const IdentHash & directPeer, bool allowDirect)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		auto request = service->CreateRequest (key, true, allowDirect);
		const auto peer = PrepareExploration (request, directPeer);

		std::vector<IdentHash> peers;
		IdentHash zero;
		zero.Fill (0);
		peers.push_back (key);
		peers.push_back (peer);
		peers.push_back (context.GetIdentHash ());
		peers.push_back (zero);
		std::array<IdentHash, 16> unique;
		for (size_t i = 0; i < unique.size (); ++i)
		{
			unique[i].Fill (0);
			htobe32buf (unique[i], static_cast<uint32_t> (0x7000 + i));
		}
		// The receiver caps the wire list at 16 entries before filtering.
		// Put four junk entries, eleven distinct hashes and one duplicate in
		// that first window; the remaining five distinct hashes are past the
		// cap and must never be considered.
		static_assert (NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES == 16);
		constexpr size_t firstWindowUnique = 11;
		for (size_t i = 0; i < firstWindowUnique; ++i) peers.push_back (unique[i]);
		peers.push_back (unique.front ());
		for (size_t i = firstWindowUnique; i < unique.size (); ++i) peers.push_back (unique[i]);
		auto reply = CreateDatabaseSearchReply (key, std::move (peers));
		assert (reply && reply->GetPayloadLength () >= IdentHash::len);
		std::memcpy (reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, peer.data (), IdentHash::len);
		reply->UpdateChks ();
		service->PostDatabaseSearchReplyMsg (std::move (reply));
		assert (io.poll () == 1);
		assert (!request->IsActive () && !service->FindRequest (key));
		// Four junk entries, one duplicate and eleven distinct hashes in the
		// first 16 entries produce eleven discovered hashes; hashes past the
		// receiver cap are ignored.
		assert (service->m_DiscoveredRouterHashes.size () == firstWindowUnique);
		const auto & queue = service->m_DiscoveredRouterHashes;
		for (size_t i = 0; i < firstWindowUnique; ++i)
		{
			auto entry = std::ranges::find (queue, unique[i], &NetDbRequests::DiscoveredRouter::hash);
			assert (entry != queue.end () && entry->allowDirect == allowDirect);
		}
		for (size_t i = firstWindowUnique; i < unique.size (); ++i)
			assert (std::ranges::find (queue, unique[i], &NetDbRequests::DiscoveredRouter::hash) == queue.end ());

		uint32_t next = 0x10000;
		while (service->m_DiscoveredRouterHashes.size () < MAX_DISCOVERED_ROUTER_HASHES)
		{
			IdentHash hash;
			hash.Fill (0);
			htobe32buf (hash, next++);
			assert (service->QueueDiscoveredRouter (hash, true));
		}
		IdentHash overflow;
		overflow.Fill (0xff);
		assert (!service->QueueDiscoveredRouter (overflow, false));
		assert (!service->QueueDiscoveredRouter (unique.front (), false));
		assert (!service->QueueDiscoveredRouter (unique.front (), true));
		assert (queue.front ().hash == unique.front () && !queue.front ().allowDirect);
		assert (queue.back ().allowDirect);
		assert (service->m_DiscoveredRouterHashes.size () == MAX_DISCOVERED_ROUTER_HASHES);
		request.reset ();
		service->Stop ();
		assert (service->m_DiscoveredRouterHashes.empty ());
	}

	static void CheckExplorationPaths ()
	{
		using Path = NetDbRequests::ExplorationPath;
		NetDbRequests service;
		service.m_Accepting.store (true);
		assert (service.SelectExplorationPath (false, false, false) == Path::Defer);
		assert (service.SelectExplorationPath (false, false, true) == Path::Bootstrap);
		assert (service.SelectExplorationPath (true, false, true) == Path::Defer);
		assert (service.SelectExplorationPath (false, true, true) == Path::Defer);
		assert (service.SelectExplorationPath (true, true, false) == Path::Tunnels);
		assert (service.SelectExplorationPath (true, false, true) == Path::Defer);
		assert (service.SelectExplorationPath (false, true, true) == Path::Defer);
		assert (service.SelectExplorationPath (false, false, true) == Path::Defer);
		assert (service.SelectExplorationPath (true, true, true) == Path::Tunnels);
		// No tunnel service runs in this fixture. A complete loss
		// after the first pair must not allocate a direct registration.
		service.Explore (1);
		assert (service.m_LastRegistration.load () == 0 && service.m_RequestedDestinations.empty ());
		service.Stop ();
		assert (service.SelectExplorationPath (false, false, true) == Path::Bootstrap);
	}

	static void CheckTunneledLookups (const IdentHash & key, const IdentHash & gateway, const IdentHash & prior)
	{
		struct ReplyPath final : tunnel::ZeroHopsTunnelConfig
		{
			ReplyPath (const IdentHash & hash, uint32_t id)
				: peer (hash)
				, replyID (id) { }
			const IdentHash & GetNextIdentHash () const override { return peer; }
			uint32_t GetNextTunnelID () const override { return replyID; }
			IdentHash peer;
			uint32_t replyID;
		};
		const auto path = [] (const IdentHash & hash, uint32_t id)
		{ return std::make_shared<tunnel::InboundTunnel> (std::make_shared<ReplyPath> (hash, id)); };
		const auto remote = path (gateway, 1234);
		const auto peer = std::make_shared<LocalRouterInfo> ();
		const auto identity = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false).GetPublic ();
		assert (identity);
		const auto invalid = std::make_shared<IdentityEx> (*identity);
		std::fill_n (invalid->GetEncryptionPublicKeyBuffer (), 32, 0);
		const auto badPeer = std::make_shared<LocalRouterInfo> ();
		badPeer->SetRouterIdentity (invalid);
		RequestedDestination explore (key, true, false);
		std::vector<tunnel::TunnelMessageBlock> blocks;
		assert (!explore.AppendExploration (peer, remote, blocks)); // missing identity
		peer->SetRouterIdentity (identity);
		assert (!explore.CreateRequestMessage (peer, nullptr));
		assert (!explore.AppendExploration (peer, path (gateway, 0), blocks));
		IdentHash zero;
		zero.Fill (0);
		assert (!explore.AppendExploration (peer, path (zero, 1234), blocks));
		// A rejected envelope must not escape as a plaintext DLM or
		// give a peer authority to answer a request we could not send.
		assert (!explore.AppendExploration (badPeer, remote, blocks));
		assert (!explore.CreateRequestMessage (peer->GetIdentHash ()));
		assert (blocks.empty () && explore.GetNumAttempts () == 0 && !explore.GetLastRequestTime ());
		assert (!explore.HasRequestedPeers () && !explore.m_LastPeer && !explore.IsExcluded (peer->GetIdentHash ()));
		explore.m_ExcludedPeers.insert (context.GetIdentHash ());
		explore.m_ExcludedPeers.insert (prior);
		const auto lookup = explore.BuildTunneledLookup (*remote);
		assert (lookup && lookup->GetTypeID () == eI2NPDatabaseLookup && lookup->GetPayloadLength () == 103);
		const auto * body = lookup->GetPayload ();
		assert (!std::memcmp (body, key.data (), IdentHash::len));
		assert (!std::memcmp (body + 32, gateway.data (), IdentHash::len));
		assert (body[64] == (DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP | DATABASE_LOOKUP_DELIVERY_FLAG));
		assert (bufbe32toh (body + 65) == 1234 && bufbe16toh (body + 69) == 1);
		assert (!std::memcmp (body + 71, prior.data (), IdentHash::len));
		assert (explore.IsExcluded (context.GetIdentHash ()) && !explore.HasRequestedPeers ());
		// A remote gateway needs exactly one wrapped lookup, even
		// when the floodfill has no connection to the initiator.
		assert (explore.AppendExploration (peer, remote, blocks));
		assert (blocks.size () == 1 && explore.GetNumAttempts () == 1 && !explore.IsSentDirectly ());
		assert (explore.IsRequestedPeer (peer->GetIdentHash ()) && explore.IsExcluded (context.GetIdentHash ()));
		RequestedDestination regular (key, false, false);
		assert (!regular.CreateRequestMessage (badPeer, remote) && !regular.GetNumAttempts ());
		const auto wrapped = regular.CreateRequestMessage (peer, remote);
		assert (wrapped && wrapped->GetTypeID () == eI2NPGarlic && regular.GetNumAttempts () == 1);
		assert (regular.IsRequestedPeer (peer->GetIdentHash ()) && !regular.IsSentDirectly ());

		// A local zero-hop gateway is already named in the lookup.
		// Supply its wrapped RI without assuming a direct session.
		const auto local = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		assert (context.GetRouterInfo ().CreateBuffer (context.GetPrivateKeys ()));
		RequestedDestination unknown (key, true, false);
		assert (!unknown.AppendExploration (badPeer, local, blocks));
		assert (blocks.size () == 1 && !unknown.HasRequestedPeers () && !unknown.GetNumAttempts ());
		assert (unknown.AppendExploration (peer, local, blocks) && blocks.size () == 3);
		assert (unknown.GetNumAttempts () == 1 && unknown.IsRequestedPeer (peer->GetIdentHash ()));
		for (const auto & block : blocks)
		{
			assert (block.deliveryType == tunnel::eDeliveryTypeRouter && block.hash == peer->GetIdentHash ());
			assert (block.tunnelID == 0 && block.data && block.data->GetTypeID () == eI2NPGarlic);
		}
		// The second eligible floodfill key type requires a full
		// 514-byte ElGamal block, including on repeated lookups.
		const auto legacy = std::make_shared<LocalRouterInfo> ();
		legacy->SetRouterIdentity (PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, false).GetPublic ());
		for (const bool exploratory : { true, false })
		{
			RequestedDestination request (key, exploratory, false);
			const auto message = request.CreateRequestMessage (legacy, remote);
			assert (message && message->GetTypeID () == eI2NPGarlic && message->GetPayloadLength () > 4 + 514);
			assert (bufbe32toh (message->GetPayload ()) == message->GetPayloadLength () - 4);
			assert (request.IsRequestedPeer (legacy->GetIdentHash ()) && !request.IsSentDirectly ());
		}
	}

	static void CheckConsecutiveExplorations (
		const std::array<IdentHash, 7> & hashes, bool firstDirect, bool secondDirect)
	{
		const auto & [firstKey, secondKey, firstPeer, secondPeer, common, older, newer] = hashes;
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		// Existing RI requests let us inspect the actual drain decisions
		// without starting transports. The pending direct attempt keeps
		// its sender, deadline and callbacks even if future retries change.
		unsigned failures = 0;
		auto fail = [&] (auto router)
		{
			assert (!router);
			++failures;
		};
		auto shared = service->CreateRequest (common, false, true, fail);
		auto oldOnly = service->CreateRequest (older, false, true);
		auto newOnly = service->CreateRequest (newer, false, true);
		assert (shared && oldOnly && newOnly && shared->CreateRequestMessage (firstPeer));
		const auto deadline = shared->m_Deadline;
		const auto registration = shared->m_Registration;
		auto post = [&] (const IdentHash & key, const IdentHash & peer, bool direct, const IdentHash & unique)
		{
			auto request = service->CreateRequest (key, true, direct);
			const auto sender = PrepareExploration (request, peer);
			auto reply = CreateDatabaseSearchReply (key, { common, unique, common });
			assert (reply && reply->GetPayloadLength () >= IdentHash::len);
			std::memcpy (
				reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, sender.data (), IdentHash::len);
			reply->UpdateChks ();
			service->PostDatabaseSearchReplyMsg (std::move (reply));
		};
		// Submit both before the first timer is armed.
		post (firstKey, firstPeer, firstDirect, older);
		post (secondKey, secondPeer, secondDirect, newer);
		const auto & queue = service->m_DiscoveredRouterHashes;
		assert (io.poll_one () == 1 && !service->FindRequest (firstKey));
		assert (queue.size () == 2 && queue.front ().hash == common && queue.back ().hash == older);
		assert (queue.front ().allowDirect == firstDirect && queue.back ().allowDirect == firstDirect);
		assert (io.poll_one () == 1 && !service->FindRequest (secondKey));
		assert (queue.size () == 1 && queue.front ().hash == newer && queue.front ().allowDirect == secondDirect);
		assert (service->FindRequest (common) == shared && shared->IsDirect () == (firstDirect && secondDirect));
		assert (oldOnly->IsDirect () == firstDirect && newOnly->IsDirect ());
		service->HandleDiscoveredRoutersTimer ({ });
		assert (queue.empty () && newOnly->IsDirect () == secondDirect);
		assert (!service->CreateRequest (common, false, true, fail));
		assert (shared->IsDirect () == (firstDirect && secondDirect) && shared->IsSentDirectly ());
		assert (shared->m_Deadline == deadline && shared->m_Registration == registration);
		assert (shared->GetNumAttempts () == 1 && shared->IsRequestedPeer (firstPeer));
		assert (!shared->IsRequestedPeer (secondPeer) && failures == 0);
		// If tunnels come up and disappear before the next timer or
		// drop, neither a deferred referral nor the retry of an older
		// bootstrap request can spend a new direct attempt.
		assert (service->SelectExplorationPath (true, true, true) == NetDbRequests::ExplorationPath::Tunnels);
		const auto previous = service->m_LastRegistration.load ();
		service->RequestRouter ({ firstKey, true });
		assert (service->m_LastRegistration.load () == previous && !service->FindRequest (firstKey));
		assert (service->SendNextRequest (shared) && shared->IsActive () && !shared->IsDirect ());
		assert (shared->m_Deadline == deadline && shared->m_Registration == registration);
		assert (shared->GetNumAttempts () == 1 && shared->IsRequestedPeer (firstPeer) && failures == 0);
		service->Stop ();
		assert (failures == 2);
	}

	static void CheckProfileAttribution ()
	{
		auto makePeer = [] (uint32_t value)
		{
			IdentHash hash;
			hash.Fill (0);
			htobe32buf (hash, value);
			return hash;
		};
		auto now = [] { return i2p::util::GetMillisecondsSinceEpoch (); };
		const auto queriedA = makePeer (0x9101);
		const auto queriedB = makePeer (0x9102);
		const auto noProfile = makePeer (0x9103);
		auto profileA = GetRouterProfile (queriedA);
		auto profileB = GetRouterProfile (queriedB);
		assert (profileA && profileB);
		assert (GetRouterProfileIfExists (queriedA) == profileA);
		assert (!GetRouterProfileIfExists (noProfile));

		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		const auto baseA = profileA->Snapshot (now ());
		const auto baseB = profileB->Snapshot (now ());

		// Remote terminal failure charges every actually queried peer
		// that has a resident profile.
		auto key = makePeer (0x9201);
		auto request = service->CreateRequest (key, false, true);
		assert (request && request->CreateRequestMessage (queriedA) && request->CreateRequestMessage (queriedB));
		service->FinishMiss (request, true);
		const auto afterFailureA = profileA->Snapshot (now ());
		const auto afterFailureB = profileB->Snapshot (now ());
		assert (afterFailureA.lookupEvents == baseA.lookupEvents + 1);
		assert (afterFailureA.lookupFailures == baseA.lookupFailures + 1);
		assert (afterFailureB.lookupEvents == baseB.lookupEvents + 1);
		assert (afterFailureB.lookupFailures == baseB.lookupFailures + 1);

		// Local/offline failures and local drops never charge a peer.
		auto offlineKey = makePeer (0x9202);
		auto offline = service->CreateRequest (offlineKey, false, true);
		assert (offline && offline->CreateRequestMessage (queriedA));
		service->FinishMiss (offline, false);
		assert (profileA->Snapshot (now ()).lookupEvents == afterFailureA.lookupEvents);
		auto dropKey = makePeer (0x9203);
		auto dropped = service->CreateRequest (dropKey, false, true);
		assert (dropped && dropped->CreateRequestMessage (queriedA));
		dropped->m_HadLocalDrop = true;
		service->FinishMiss (dropped, true);
		assert (profileA->Snapshot (now ()).lookupEvents == afterFailureA.lookupEvents);

		// Unsolicited/unknown peers without a profile are never created.
		auto unknownKey = makePeer (0x9204);
		auto unknown = service->CreateRequest (unknownKey, false, true);
		assert (unknown && unknown->CreateRequestMessage (noProfile));
		service->FinishMiss (unknown, true);
		assert (!GetRouterProfileIfExists (noProfile));

		const auto selfIdent = context.GetIdentHash ();
		NetDbLifecycleTestAccess::PublishLocal (true);
		const auto successPeer = makePeer (0x9110);
		const auto multiA = makePeer (0x9111);
		const auto multiB = makePeer (0x9112);
		auto profileSuccess = GetRouterProfile (successPeer);
		auto profileMultiA = GetRouterProfile (multiA);
		auto profileMultiB = GetRouterProfile (multiB);
		auto & io = service->GetIOService ();

		// Single queried peer fallback credits that peer when no direct
		// responder identity is attached.
		const auto beforeSuccess = profileSuccess->Snapshot (now ());
		auto single = service->CreateRequest (selfIdent, false, true);
		assert (single && single->CreateRequestMessage (successPeer));
		service->RequestComplete (selfIdent, context.GetSharedRouterInfo ());
		assert (io.poll () == 1 && !single->IsActive ());
		const auto afterSuccess = profileSuccess->Snapshot (now ());
		assert (afterSuccess.lookupEvents == beforeSuccess.lookupEvents + 1);
		assert (afterSuccess.lookupFailures == beforeSuccess.lookupFailures);

		// Multiple peers without a known responder: conservative
		// fallback credits nobody.
		const auto beforeMultiA = profileMultiA->Snapshot (now ());
		const auto beforeMultiB = profileMultiB->Snapshot (now ());
		auto ambiguous = service->CreateRequest (selfIdent, false, true);
		assert (ambiguous && ambiguous->CreateRequestMessage (multiA) && ambiguous->CreateRequestMessage (multiB));
		service->RequestComplete (selfIdent, context.GetSharedRouterInfo ());
		assert (io.poll () == 1 && !ambiguous->IsActive ());
		assert (profileMultiA->Snapshot (now ()).lookupEvents == beforeMultiA.lookupEvents);
		assert (profileMultiB->Snapshot (now ()).lookupEvents == beforeMultiB.lookupEvents);

		// A known authenticated responder matching a queried peer is
		// authoritative. A responder outside the queried set is not.
		auto known = service->CreateRequest (selfIdent, false, true);
		assert (known && known->CreateRequestMessage (multiA) && known->CreateRequestMessage (multiB));
		service->RequestComplete (selfIdent, context.GetSharedRouterInfo (), std::optional<IdentHash> (multiB));
		assert (io.poll () == 1 && !known->IsActive ());
		assert (profileMultiA->Snapshot (now ()).lookupEvents == beforeMultiA.lookupEvents);
		const auto afterKnownB = profileMultiB->Snapshot (now ());
		assert (afterKnownB.lookupEvents == beforeMultiB.lookupEvents + 1);
		assert (afterKnownB.lookupFailures == beforeMultiB.lookupFailures);

		auto wrongResponder = service->CreateRequest (selfIdent, false, true);
		assert (wrongResponder && wrongResponder->CreateRequestMessage (multiA));
		service->RequestComplete (selfIdent, context.GetSharedRouterInfo (), std::optional<IdentHash> (multiB));
		assert (io.poll () == 1 && !wrongResponder->IsActive ());
		const auto afterWrongA = profileMultiA->Snapshot (now ());
		const auto afterWrongB = profileMultiB->Snapshot (now ());
		assert (afterWrongA.lookupEvents == beforeMultiA.lookupEvents);
		assert (afterWrongB.lookupEvents == afterKnownB.lookupEvents);

		NetDbLifecycleTestAccess::PublishLocal (false);
		service->Stop ();
	}

	static void CheckDrops (const IdentHash & key, const IdentHash & first, const IdentHash & second)
	{
		// Drive the real executor manually. Hold the old entry across
		// replacement to distinguish identity checks from expiration.
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		auto request = service->CreateRequest (key, false, true);
		auto msg = request->CreateRequestMessage (first);
		msg->onDrop = service->MakeDrop (request);
		msg->Drop ();
		assert (request->CreateRequestMessage (second));
		assert (io.poll () == 1 && request->IsActive () && request->GetNumAttempts () == 2);

		auto stale = service->MakeDrop (request);
		stale ();
		service->m_RequestedDestinations.erase (key);
		unsigned failures = 0;
		auto replacement = service->CreateRequest (key, false, true,
			[&] (auto router)
			{
				assert (!router);
				++failures;
			});
		service->RequestComplete (key, nullptr); // rejected store
		assert (io.poll () == 1 && request->IsActive () && replacement->IsActive ());
		service->CreateRequest (key, false, true, [] (auto) { throw 1; });
		unsigned afterException = 0;
		service->CreateRequest (key, false, true, [&] (auto) { ++afterException; });
		request.reset ();

		// Exhaustion is terminal even when duplicate drops were
		// already queued. No real network peer is required.
		for (int i = 0; i < MAX_NUM_REQUEST_ATTEMPTS; ++i) assert (replacement->CreateRequestMessage (first));
		auto current = service->MakeDrop (replacement);
		current ();
		current ();
		assert (io.poll () == 2 && failures == 1 && afterException == 1 && !replacement->IsActive ());
		assert (!service->GetMissHistory ().Size ());
		replacement.reset ();

		unsigned refused = 0;
		auto live = service->CreateRequest (first, false, true,
			[&] (auto result)
			{
				assert (!result);
				++refused;
			});
		assert (live->CreateRequestMessage (second));
		auto late = service->MakeDrop (live);
		std::weak_ptr<RequestedDestination> old = live;
		live.reset ();
		late ();
		service->PostRequestDestination (
			second,
			[&] (auto result)
			{
				assert (!result);
				++refused;
			},
			true);
		assert (service->QueueDiscoveredRouter (first, false));
		service->ScheduleDiscoveredRoutersRequest ();
		service->Stop ();
		assert (refused == 2 && old.expired () && service->m_DiscoveredRouterHashes.empty ());
		io.restart ();
		service->m_Accepting.store (true);
		late ();
		assert (!io.poll () && refused == 2);
		std::weak_ptr<NetDbRequests> owner = service;
		auto last = service->CreateRequest (key, false, true);
		assert (last->CreateRequestMessage (first));
		auto undelivered = service->MakeDrop (last);
		last.reset ();
		undelivered ();
		service.reset ();
		assert (owner.expired ());
		undelivered ();
	}
};
}

// Static checks for RequestedDestination lookup/response correlation:
// exploratory lookup type on the direct path, exclusion growth,
// tracking of
// the peers a lookup was actually sent to, and duplicate-reply
// suppression.
//
// References:
// I2NP DatabaseLookup flags bits 3-2 (11 = exploration) and bit 0
// (tunnel).
//   I2NP DatabaseSearchReply note: the "from" hash is unauthenticated.
// Java 2.14.1 ExploreJob.buildMessage() sets Type.EXPL for a real
// explore
//   even when replyTunnelId is null (direct path).
//   Java 2.14.1 SearchReplyJob/SingleLookupJob suppress duplicates and
//   follow only a bounded, deduplicated set of hashes.

namespace
{
using namespace i2p;
using namespace i2p::data;

IdentHash MakeHash (uint32_t value)
{
	IdentHash hash;
	hash.Fill (0);
	htobe32buf (hash, value);
	return hash;
}

void InitializeLocalIdentity ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false);
	RouterPublicationTestAccess::Initialize (keys);
}

uint8_t LookupFlags (const std::shared_ptr<I2NPMessage> & msg)
{
	assert (msg);
	assert (msg->GetTypeID () == eI2NPDatabaseLookup);
	return msg->GetPayload ()[64];
}

void TestDirectExploratoryLookupType ()
{
	// Regression: the direct overload used to hardcode exploratory=false,
	// so an exploration sent directly during initial startup was encoded
	// as an RI lookup (0x08) instead of an exploration (0x0c).
	RequestedDestination exploratory (MakeHash (0x1000), true, true);
	const IdentHash firstFloodfill = MakeHash (0x1001);
	auto first = exploratory.CreateRequestMessage (firstFloodfill);
	assert (LookupFlags (first) == DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP);
	assert (bufbe16toh (first->GetPayload () + 65) == 0); // nothing excluded yet
	assert (exploratory.IsExploratory ());
	assert (exploratory.IsRequestedPeer (firstFloodfill));

	// The next direct attempt excludes the peer already queried.
	auto second = exploratory.CreateRequestMessage (MakeHash (0x1002));
	assert (LookupFlags (second) == DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP);
	assert (bufbe16toh (second->GetPayload () + 65) == 1);
	assert (exploratory.IsExcluded (firstFloodfill));
	assert (exploratory.GetNumAttempts () == 2);

	// A regular (non-exploratory) direct lookup keeps the RI type.
	RequestedDestination regular (MakeHash (0x1100), false, true);
	auto ri = regular.CreateRequestMessage (MakeHash (0x1101));
	assert (LookupFlags (ri) == DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP);
}

void TestMissBounds ()
{
	RouterMissHistory history;
	const RouterMissHistory::Clock::time_point start { };
	const auto key = MakeHash (0);
	for (uint32_t i = 0; i <= RouterMissHistory::Capacity; ++i) history.Miss (MakeHash (i), start);
	assert (history.Size () == RouterMissHistory::Capacity);
	history.Miss (key, start);
	assert (!history.Suppressed (key, start));
	history.Miss (key, start);
	const auto end = start + RouterMissHistory::Window;
	assert (history.Suppressed (key, end - std::chrono::milliseconds (1)));
	assert (!history.Suppressed (key, end));
	history.Trim (end);
	assert (!history.Size () && history.Hits () == 1);
}

void TestResponseSenderTracking ()
{
	RequestedDestination request (MakeHash (0x2000), false, true);
	assert (!request.HasRequestedPeers ());
	assert (!request.IsRequestedPeer (MakeHash (0x2001)));
	assert (!request.IsRequestedPeer (MakeHash (0x2002)));

	auto first = request.CreateRequestMessage (MakeHash (0x2001));
	assert (first);
	assert (request.HasRequestedPeers ());
	assert (request.IsRequestedPeer (MakeHash (0x2001)));
	assert (!request.IsRequestedPeer (MakeHash (0x2002)));

	// The first accepted reply from the queried peer is recorded exactly
	// once.
	assert (request.MarkReplyFromPeer (MakeHash (0x2001)));
	assert (!request.MarkReplyFromPeer (MakeHash (0x2001)));

	// A later attempt retains both peers, so a legitimate late reply from
	// the first peer remains correlatable and is still distinguishable
	// from a duplicate of its own earlier reply.
	auto second = request.CreateRequestMessage (MakeHash (0x2002));
	assert (second);
	assert (request.IsRequestedPeer (MakeHash (0x2001)));
	assert (request.IsRequestedPeer (MakeHash (0x2002)));
	assert (request.MarkReplyFromPeer (MakeHash (0x2002)));
	assert (!request.MarkReplyFromPeer (MakeHash (0x2002)));
	assert (request.GetNumAttempts () == 2);
}

void TestSenderOutsideRequestedSet ()
{
	// A spoofed/unsolicited DatabaseSearchReply claims a "from" hash. The
	// handler only consults IsRequestedPeer() for senders, so an unrelated
	// hash must not be correlated with a lookup that was sent to someone
	// else.
	RequestedDestination request (MakeHash (0x3000), false, true);
	auto msg = request.CreateRequestMessage (MakeHash (0x3001));
	assert (msg);
	assert (request.IsRequestedPeer (MakeHash (0x3001)));
	assert (!request.IsRequestedPeer (MakeHash (0x3002)));
	assert (!request.IsRequestedPeer (MakeHash (0x3003)));
}

void TestExcludedAndRequestedPeersAreSeparate ()
{
	// A peer excluded by a previous reply is not automatically a requested
	// peer. Exclusions grow unboundedly only up to the caller's set;
	// requested
	// peers are the transport destinations a reply may legitimately claim.
	RequestedDestination request (MakeHash (0x4000), false, true);
	auto first = request.CreateRequestMessage (MakeHash (0x4001));
	assert (first);
	auto second = request.CreateRequestMessage (MakeHash (0x4002));
	assert (second);
	assert (request.IsExcluded (MakeHash (0x4001)));
	// The new target is inserted after the message is serialized, so the
	// second message excludes only the first peer but the set now has
	// both.
	assert (bufbe16toh (second->GetPayload () + 65) == 1);
	assert (request.IsExcluded (MakeHash (0x4002)));
	assert (request.IsRequestedPeer (MakeHash (0x4002)));
	assert (request.GetNumAttempts () == 2);

	request.ClearExcludedPeers ();
	assert (!request.IsExcluded (MakeHash (0x4001)));
	assert (request.IsRequestedPeer (MakeHash (0x4001)));
}
}

int main ()
{
	InitializeLocalIdentity ();
	i2p::data::NetDbLifecycleTestAccess::CheckStoppedReplies (MakeHash (64));
	TestMissBounds ();
	i2p::data::NetDbRequestTestAccess::CheckMisses (
		i2p::context.GetIdentHash (), { MakeHash (62), MakeHash (63), MakeHash (64) });
	i2p::data::NetDbRequestTestAccess::CheckRefresh ();
	i2p::data::NetDbRequestTestAccess::CheckReferrals (MakeHash (81), MakeHash (82), MakeHash (83), MakeHash (84));
	i2p::data::NetDbRequestTestAccess::CheckDiscoveredBounds (MakeHash (91), MakeHash (92), true);
	i2p::data::NetDbRequestTestAccess::CheckDiscoveredBounds (MakeHash (91), MakeHash (92), false);
	i2p::data::NetDbRequestTestAccess::CheckExplorationPaths ();
	const std::array referrals { MakeHash (101), MakeHash (102), MakeHash (103), MakeHash (104), MakeHash (105),
		MakeHash (106), MakeHash (107) };
	for (const bool first : { false, true })
		for (const bool second : { false, true })
			i2p::data::NetDbRequestTestAccess::CheckConsecutiveExplorations (referrals, first, second);
	i2p::data::NetDbRequestTestAccess::CheckProfileAttribution ();
	i2p::data::NetDbRequestTestAccess::CheckDrops (MakeHash (41), MakeHash (42), MakeHash (43));
	TestDirectExploratoryLookupType ();
	TestResponseSenderTracking ();
	TestSenderOutsideRequestedSet ();
	TestExcludedAndRequestedPeersAreSeparate ();
	i2p::data::NetDbRequestTestAccess::CheckTunneledLookups (MakeHash (111), MakeHash (112), MakeHash (113));
	return 0;
}

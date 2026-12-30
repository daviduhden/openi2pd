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
#include <list>
#include <memory>
#include <mutex>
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
#include "Transports.h"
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

namespace i2p::transport
{
// Install only a registry entry. No transport service, socket, timer
// or worker thread is started.
struct PeerLookupTestAccess
{
	static void Register (const data::IdentHash & peer, const std::shared_ptr<TransportSession> & session)
	{
		std::lock_guard lock (transports.m_PeersMutex);
		assert (!transports.m_PeerEvents && transports.m_Peers.empty () && !transports.IsRunning ());
		auto entry = std::make_shared<Peer> (nullptr, 1);
		entry->sessions.push_back (session);
		transports.m_Peers.emplace (peer, std::move (entry));
		transports.m_PeerEvents = std::make_shared<Transports::PeerEventTarget> (transports);
		transports.m_IsRunning.store (true);
	}

	static void Clear ()
	{
		std::lock_guard lock (transports.m_PeersMutex);
		transports.m_IsRunning.store (false);
		transports.m_Peers.clear ();
		transports.m_PeerEvents.reset ();
	}

	static void CheckReplyQueue (const data::IdentHash & peer, const std::shared_ptr<TransportSession> & first,
		const std::shared_ptr<TransportSession> & replacement)
	{
		Transports manager;
		manager.m_Service = std::make_shared<boost::asio::io_context> ();
		auto & io = *manager.m_Service;
		auto guard = boost::asio::make_work_guard (io);
		auto entry = std::make_shared<Peer> (nullptr, 1);
		entry->sessions.push_back (first);
		const auto open = [&]
		{
			manager.m_PeerEvents = std::make_shared<Transports::PeerEventTarget> (manager);
			++manager.m_RunGeneration;
			manager.m_Peers.emplace (peer, entry);
			manager.m_IsRunning.store (true);
		};
		open ();
		auto reply = CreateDatabaseSearchReply (peer, { });
		assert (reply && !manager.SendNetDbReply (peer, first, CreateDeliveryStatusMsg (1), false));
		// Exhaust the bounded queue and replace the session before
		// dispatch. The replacement cannot receive any of the backlog.
		for (size_t i = 0; i < data::NETDB_LOOKUP_QUEUE_LIMIT; ++i)
			assert (manager.SendNetDbReply (peer, first, reply, false));
		assert (!manager.SendNetDbReply (peer, first, reply, false));
		entry->sessions.front () = replacement;
		assert (io.poll () == data::NETDB_LOOKUP_QUEUE_LIMIT);
		assert (!manager.m_PendingNetDbReplies && !manager.GetSelectionStats ().reused);
		assert (!manager.SendNetDbReply (peer, first, reply, false));
		assert (manager.SendNetDbReply (peer, replacement, reply, true));
		context.SetHidden (true);
		assert (io.poll () == 1 && !manager.GetSelectionStats ().reused);
		context.SetHidden (false);

		// A posted message stays charged until the old run drains.
		assert (manager.SendNetDbReply (peer, replacement, reply, true));
		manager.Stop ();
		assert (manager.m_PendingNetDbReplies == 1);
		io.restart ();
		open ();
		assert (io.poll () == 1 && !manager.m_PendingNetDbReplies && !manager.GetSelectionStats ().reused);
		assert (manager.SendNetDbReply (peer, replacement, CreateDatabaseSearchReply (peer, { }), false));
		assert (io.poll () == 1 && manager.GetSelectionStats ().reused == 1);
		manager.Stop ();
	}
};
}

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static void CheckDirectPolicy (const IdentHash & key, const IdentHash & peer, const IdentHash & unrelated,
		const std::shared_ptr<transport::TransportSession> & session)
	{
		NetDb db;
		auto query = CreateRouterInfoDatabaseLookupMsg (key, peer, 0, false);
		assert (query && !context.IsFloodfill () && !context.IsHidden ());
		query->immediateTransport = session;
		query->directPeer = session->GetRemoteIdentity ();
		assert (!IsDatabaseLookupReplyRouteAllowed (*query, peer, 0, false));
		transport::PeerLookupTestAccess::Register (peer, session);
		assert (IsDatabaseLookupReplyRouteAllowed (*query, peer, 0, false));
		assert (!IsDatabaseLookupReplyRouteAllowed (*query, unrelated, 0, false));
		assert (IsDatabaseLookupReplyRouteAllowed (*query, unrelated, 2, false));
		assert (!db.MayCorrectFloodfill (*query, key, peer));
		db.m_CorrectFloodfill.store (true);
		assert (db.MayCorrectFloodfill (*query, key, peer));
		assert (!db.MayCorrectFloodfill (*query, key, unrelated));
		assert (!db.MayCorrectFloodfill (*query, context.GetIdentHash (), peer));
		context.SetHidden (true);
		assert (!db.MayCorrectFloodfill (*query, key, peer));
		db.HandleDatabaseLookupMsg (query);
		auto self = CreateRouterInfoDatabaseLookupMsg (context.GetIdentHash (), peer, 0, false);
		assert (self);
		self->immediateTransport = session;
		self->directPeer = query->directPeer;
		db.HandleDatabaseLookupMsg (self);
		assert (db.m_LookupThrottle.empty ());
		context.SetHidden (false);
		query->GetPayload ()[64] |= DATABASE_LOOKUP_RATCHET_FLAG;
		query->UpdateChks ();
		db.HandleDatabaseLookupMsg (query);
		assert (db.m_LookupThrottle.empty ());
		query->GetPayload ()[64] = DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP;
		query->UpdateChks ();
		query->fromClove = true;
		assert (!db.MayCorrectFloodfill (*query, key, peer));
		assert (IsDatabaseLookupReplyRouteAllowed (*query, peer, 0, false));
		db.HandleDatabaseLookupMsg (query);
		assert (db.m_LookupThrottle.size () == 1);
		db.m_LookupThrottle.clear ();
		query->fromClove = false;
		std::memcpy (query->GetPayload () + IdentHash::len, unrelated.data (), IdentHash::len);
		query->UpdateChks ();
		db.HandleDatabaseLookupMsg (query);
		assert (db.m_LookupThrottle.empty ());
		// The valid targeted request reaches the ordinary router's
		// budget. The fixture has no transport service to send it.
		std::memcpy (query->GetPayload () + IdentHash::len, peer.data (), IdentHash::len);
		query->UpdateChks ();
		db.HandleDatabaseLookupMsg (query);
		assert (db.m_LookupThrottle.size () == 1);
		db.Stop ();
		assert (!db.MayCorrectFloodfill (*query, key, peer));
		db.HandleDatabaseLookupMsg (query);
		assert (db.m_LookupThrottle.empty ());
		transport::PeerLookupTestAccess::Clear ();
		assert (!IsDatabaseLookupReplyRouteAllowed (*query, peer, 0, false));
	}

	static void CheckStoppedReplies (const IdentHash & target)
	{
		// With no transport service, even a well-formed acknowledgment
		// cannot authorize a follow-up correction.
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
	struct Peer final : transport::TransportSession
	{
		Peer ()
			: TransportSession (nullptr, 60)
		{
		}
		void Done () override { }
		void SendI2NPMessages (std::list<std::shared_ptr<I2NPMessage>> & messages) override
		{
			assert (messages.size () == 1 && messages.front ()->GetTypeID () == eI2NPDatabaseSearchReply);
			++sent;
			messages.clear ();
		}
		bool IsEstablished () const override { return established; }
		bool established = false;
		unsigned sent = 0;
		RouterInfo::SupportedTransports GetTransportType () const override { return RouterInfo::eNTCP2V4; }
		boost::asio::ip::address GetRemoteAddress () const override { return { }; }
	};

	// Match the synthetic sender to the actual return path selected
	// by CreateRequestMessage, including for zero-hop delivery.
	struct Responder
	{
		std::shared_ptr<Peer> session = std::make_shared<Peer> ();
		std::shared_ptr<LocalRouterInfo> router = std::make_shared<LocalRouterInfo> ();
		std::shared_ptr<tunnel::InboundTunnel> inbound;

		explicit Responder (bool direct = true)
		{
			router->SetRouterIdentity (PrivateKeys::CreateRandomKeys (
				SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false).GetPublic ());
			session->SetRemoteIdentity (router->GetIdentity ());
			session->established = true;
			if (!direct) inbound = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		}

		const IdentHash & Hash () const { return router->GetIdentHash (); }

		void Post (NetDbRequests & service, const IdentHash & key, std::vector<IdentHash> peers) const
		{
			auto reply = CreateDatabaseSearchReply (key, std::move (peers));
			assert (reply && reply->GetPayloadLength () >= IdentHash::len);
			std::memcpy (
				reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, Hash ().data (), IdentHash::len);
			reply->UpdateChks ();
			if (inbound)
				reply->from = inbound;
			else
			{
				reply->directPeer = session->GetRemoteIdentity ();
				reply->immediateTransport = session;
			}
			service.PostDatabaseSearchReplyMsg (std::move (reply));
		}
	};

	static void CheckDirectReplies (const IdentHash & key, const IdentHash & second, const IdentHash & hint)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		const auto identity = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false).GetPublic ();
		const auto first = identity->GetIdentHash ();
		auto request = service->CreateRequest (key, false, true);
		assert (request && request->CreateRequestMessage (first) && request->CreateRequestMessage (second));
		request->m_DiscoveryBudget = 0;
		auto reply = CreateDatabaseSearchReply (key, { hint });
		assert (reply && reply->GetPayloadLength () >= IdentHash::len);
		auto * claimed = reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len;
		std::memcpy (claimed, first.data (), IdentHash::len);
		reply->UpdateChks ();
		// No identity, expired source or mismatched transport:
		// none can consume the queried peer's single reply.
		service->PostDatabaseSearchReplyMsg (reply);
		auto peer = std::make_shared<Peer> ();
		reply->immediateTransport = peer;
		service->PostDatabaseSearchReplyMsg (reply);
		peer->established = true;
		peer->SetRemoteIdentity (context.GetIdentity ());
		reply->directPeer = peer->GetRemoteIdentity ();
		service->PostDatabaseSearchReplyMsg (reply);
		reply->directPeer = identity;
		peer.reset ();
		service->PostDatabaseSearchReplyMsg (reply);
		assert (!service->m_QueuedSearchReplies && !io.poll () && request->m_RepliedPeers.empty ());

		peer = std::make_shared<Peer> ();
		peer->SetRemoteIdentity (identity);
		reply->immediateTransport = peer;
		// Ingress supplies no authenticated snapshot before establishment.
		reply->directPeer.reset ();
		service->PostDatabaseSearchReplyMsg (reply);
		assert (!service->m_QueuedSearchReplies);
		transport::PeerLookupTestAccess::Register (first, peer);
		assert (!transport::transports.HasNetDbSession (first, peer));
		peer->established = true;
		assert (transport::transports.HasNetDbSession (first, peer));
		auto replacement = std::make_shared<Peer> ();
		replacement->established = true;
		replacement->SetRemoteIdentity (identity);
		assert (!transport::transports.HasNetDbSession (first, replacement));
		transport::PeerLookupTestAccess::Clear ();
		NetDbLifecycleTestAccess::CheckDirectPolicy (key, first, second, peer);
		transport::PeerLookupTestAccess::CheckReplyQueue (first, peer, replacement);
		assert (!peer->sent && replacement->sent == 1);
		reply->directPeer = peer->GetRemoteIdentity ();
		// A matching wire hash on a clove without the outer transport
		// binding or a tunnel-delivered clove cannot claim a direct attempt.
		reply->fromClove = true;
		reply->immediateTransport.reset ();
		service->PostDatabaseSearchReplyMsg (reply);
		reply->fromTunnel = true;
		service->PostDatabaseSearchReplyMsg (reply);
		assert (!service->m_QueuedSearchReplies);
		reply->fromClove = reply->fromTunnel = false;
		reply->immediateTransport = peer;
		reply->from = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		service->PostDatabaseSearchReplyMsg (reply);
		reply->from.reset ();
		assert (io.poll () == 1 && request->m_RepliedPeers.empty ());
		service->PostDatabaseSearchReplyMsg (reply);
		assert (service->m_QueuedSearchReplies == 1);
		// Neither transport retirement nor message reuse can change
		// the authenticated sender after admission.
		peer.reset ();
		std::memcpy (claimed, second.data (), IdentHash::len);
		reply->UpdateChks ();
		assert (io.poll () == 1 && !service->m_QueuedSearchReplies);
		assert (request->IsActive () && request->m_RepliedPeers.size () == 1);
		assert (request->m_RepliedPeers.contains (first) && request->m_Referrals.size () == 1);

		// Gateway identity cannot authenticate a tunnel reply.
		// Saturation must still leave room for local callbacks.
		reply->from = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		for (size_t i = 0; i <= MAX_QUEUED_SEARCH_REPLIES; ++i) service->PostDatabaseSearchReplyMsg (reply);
		assert (service->m_QueuedSearchReplies == MAX_QUEUED_SEARCH_REPLIES);
		unsigned drained = 0;
		service->Submit (
			[&] (NetDbRequests * active)
			{
				assert (!active);
				++drained;
			});
		service->Stop ();
		assert (!service->m_QueuedSearchReplies && drained == 1 && !request->IsActive ());
		assert (!request->m_RepliedPeers.contains (second));
		assert (!request->CreateRequestMessage (hint) && request->GetNumAttempts () == 2);
	}

	static void CheckDirectGarlicReply (const IdentHash & key, const IdentHash & hint)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		const auto identity = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false).GetPublic ();
		const auto first = identity->GetIdentHash ();
		auto request = service->CreateRequest (key, false, true);
		assert (request && request->CreateRequestMessage (first));
		request->m_DiscoveryBudget = 0;
		auto peer = std::make_shared<Peer> ();
		peer->SetRemoteIdentity (identity);
		peer->established = true;
		transport::PeerLookupTestAccess::Register (first, peer);
		auto reply = CreateDatabaseSearchReply (key, { hint });
		assert (reply && reply->GetPayloadLength () >= IdentHash::len);
		std::memcpy (
			reply->GetPayload () + reply->GetPayloadLength () - IdentHash::len, first.data (), IdentHash::len);
		reply->UpdateChks ();
		reply->fromClove = true;
		reply->directPeer = identity;
		reply->immediateTransport = peer;
		service->PostDatabaseSearchReplyMsg (reply);
		assert (service->m_QueuedSearchReplies == 1);
		assert (io.poll () == 1 && !service->m_QueuedSearchReplies);
		assert (request->m_RepliedPeers.size () == 1 && request->m_RepliedPeers.contains (first));
		transport::PeerLookupTestAccess::Clear ();
		service->Stop ();
	}

	static void CheckReplyRoutes (const IdentHash & key, const IdentHash & hint)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		auto request = service->CreateRequest (key, false, true);
		const Responder first;
		Responder second (false);
		const Responder third (false);
		// Neither the first attempt nor a later retry can authorize
		// a reply queued before its peer was queried.
		first.Post (*service, key, { hint });
		assert (request && request->CreateRequestMessage (first.Hash ()));
		second.Post (*service, key, { hint });
		assert (request->CreateRequestMessage (second.router, second.inbound));
		assert (request->CreateRequestMessage (third.router, third.inbound));
		request->m_DiscoveryBudget = 0;
		assert (io.poll () == 2 && request->m_RepliedPeers.empty () && request->m_Referrals.empty ());

		auto selected = std::move (second.inbound);
		second.Post (*service, key, { hint }); // direct reply to tunnel
		second.inbound = third.inbound;
		second.Post (*service, key, { hint }); // another attempt's tunnel
		assert (io.poll () == 2 && request->m_RepliedPeers.empty () && request->m_Referrals.empty ());

		second.inbound = std::move (selected);
		const std::weak_ptr<tunnel::InboundTunnel> weak = second.inbound;
		second.Post (*service, key, { hint });
		second.inbound.reset ();
		assert (weak.expired ());
		first.Post (*service, key, { hint });
		assert (io.poll () == 2 && request->m_RepliedPeers.size () == 2);
		assert (request->m_RepliedPeers.contains (first.Hash ()) && request->m_RepliedPeers.contains (second.Hash ()));
		assert (request->IsActive () && request->GetNumAttempts () == 3 && request->m_Referrals.size () == 1);
		service->m_ReplySequence->store (UINT64_MAX);
		assert (!request->CreateRequestMessage (hint) && request->GetNumAttempts () == 3);
		assert (!service->CreateRequest (hint, false, true));
		assert (service->m_ReplySequence->load () == UINT64_MAX);
		service->Stop ();
	}

	static void CheckMisses (const IdentHash & key, const IdentHash & first, const IdentHash & second)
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
		const Responder last;
		for (unsigned attempt = 0; attempt < 4; ++attempt)
		{
			auto request = service->CreateRequest (key, false, true, fail);
			assert (request);
			for (const auto & peer : { first, second, last.Hash () }) assert (request->CreateRequestMessage (peer));
			if (!attempt)
			{
				service->FinishMiss (request, false);
				assert (!service->GetMissHistory ().Size ());
				continue;
			}
			last.Post (*service, key, { });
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

	static void CheckReferrals (const IdentHash & key)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		const Responder firstPeer, secondPeer, unqueried;
		const auto & first = firstPeer.Hash ();
		const auto & second = secondPeer.Hash ();
		const auto & hint = unqueried.Hash ();
		auto request = service->CreateRequest (key, false, true);
		assert (request->CreateRequestMessage (first));
		assert (request->CreateRequestMessage (second));
		request->m_DiscoveryBudget = 0;
		// A populated RouterInfo does not imply a usable
		// LocalDestination. Neither a queued answer nor a new
		// lookup may spend correlation state without local keys.
		const auto keys = context.GetPrivateKeys ();
		const auto inbound = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		firstPeer.Post (*service, key, { hint });
		RouterPublicationTestAccess::WithdrawKeys ();
		assert (!request->CreateRequestMessage (hint));
		assert (!request->CreateRequestMessage (context.GetSharedRouterInfo (), inbound));
		assert (io.poll () == 1 && request->IsActive () && request->GetNumAttempts () == 2);
		assert (!request->IsRequestedPeer (hint) && request->m_RepliedPeers.empty () && request->m_Referrals.empty ());
		RouterPublicationTestAccess::Initialize (keys);
		assert (!service->CreateRequest (key, false, false));
		assert (!request->IsDirect () && !request->CreateRequestMessage (hint));
		assert (request->IsSentDirectly () && request->GetNumAttempts () == 2);
		unqueried.Post (*service, key, { first });
		firstPeer.Post (*service, key, { key, first, second, context.GetIdentHash (), hint, hint });
		firstPeer.Post (*service, key, { key });
		assert (io.poll () == 3);
		// The late valid answer improves the next choice without
		// disturbing the second attempt. A replay has no effect.
		assert (request->m_Referrals.size () == 1 && request->m_Referrals.front () == hint);
		assert (request->IsActive () && request->GetNumAttempts () == 2);
		assert (request->m_RepliedPeers.size () == 1 && request->m_RepliedPeers.contains (first));
		secondPeer.Post (*service, key, { hint });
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
		secondPeer.Post (*service, key, { hint });
		secondPeer.Post (*service, key, { hint });
		assert (io.poll () == 2);
		assert (failures == 1 && !replacement->IsActive () && replacement->GetNumAttempts () == 1);
		replacement.reset ();
		service->Stop ();
	}

	static void PrepareExploration (const std::shared_ptr<RequestedDestination> & request, const Responder & peer)
	{
		assert (request && request->IsExploratory ());
		if (request->IsDirect ())
		{
			assert (!peer.inbound && request->CreateRequestMessage (peer.Hash ()) && request->IsSentDirectly ());
			return;
		}
		assert (!request->CreateRequestMessage (peer.Hash ()) && !request->GetNumAttempts ());
		const auto message = request->CreateRequestMessage (peer.router, peer.inbound);
		assert (message && message->GetTypeID () == eI2NPGarlic && !request->IsSentDirectly ());
	}

	static void CheckDiscoveredBounds (const IdentHash & key, bool allowDirect)
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		auto & io = service->GetIOService ();
		auto request = service->CreateRequest (key, true, allowDirect);
		const Responder peer (allowDirect);
		PrepareExploration (request, peer);

		std::vector<IdentHash> peers;
		IdentHash zero;
		zero.Fill (0);
		peers.push_back (key);
		peers.push_back (peer.Hash ());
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
		peer.Post (*service, key, std::move (peers));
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
		assert (service.m_ReplySequence->load () == 0 && service.m_RequestedDestinations.empty ());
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
		const std::array<IdentHash, 5> & hashes, bool firstDirect, bool secondDirect)
	{
		const auto & [firstKey, secondKey, common, older, newer] = hashes;
		const Responder firstPeer (firstDirect), secondPeer (secondDirect);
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
		assert (shared && oldOnly && newOnly && shared->CreateRequestMessage (firstPeer.Hash ()));
		const auto deadline = shared->m_Deadline;
		const auto registration = shared->m_Registration;
		auto post = [&] (const IdentHash & key, const Responder & peer, const IdentHash & unique)
		{
			auto request = service->CreateRequest (key, true, !peer.inbound);
			PrepareExploration (request, peer);
			peer.Post (*service, key, { common, unique, common });
		};
		// Submit both before the first timer is armed.
		post (firstKey, firstPeer, older);
		post (secondKey, secondPeer, newer);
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
		assert (shared->GetNumAttempts () == 1 && shared->IsRequestedPeer (firstPeer.Hash ()));
		assert (!shared->IsRequestedPeer (secondPeer.Hash ()) && failures == 0);
		// If tunnels come up and disappear before the next timer or
		// drop, neither a deferred referral nor the retry of an older
		// bootstrap request can spend a new direct attempt.
		assert (service->SelectExplorationPath (true, true, true) == NetDbRequests::ExplorationPath::Tunnels);
		const auto previous = service->m_ReplySequence->load ();
		service->RequestRouter ({ firstKey, true });
		assert (service->m_ReplySequence->load () == previous && !service->FindRequest (firstKey));
		assert (service->SendNextRequest (shared) && shared->IsActive () && !shared->IsDirect ());
		assert (shared->m_Deadline == deadline && shared->m_Registration == registration);
		assert (shared->GetNumAttempts () == 1 && shared->IsRequestedPeer (firstPeer.Hash ()) && failures == 0);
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
	// A claimed sender alone cannot spend a reply or fill the reply set.
	RequestedDestination request (MakeHash (0x3000), false, true);
	assert (!request.CreateRequestMessage (MakeHash (0)));
	for (uint32_t i = 1; i <= MAX_TRACKED_REQUESTED_PEERS; ++i)
	{
		const auto peer = MakeHash (0x3000 + i);
		assert (!request.MarkReplyFromPeer (peer));
		assert (request.CreateRequestMessage (peer) && request.IsRequestedPeer (peer));
		assert (request.MarkReplyFromPeer (peer));
	}
	const auto unknown = MakeHash (0x3100);
	const auto last = request.GetLastRequestTime ();
	assert (!request.CreateRequestMessage (unknown));
	const auto inbound = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
	assert (!request.CreateRequestMessage (context.GetSharedRouterInfo (), inbound));
	assert (!request.IsRequestedPeer (unknown) && !request.MarkReplyFromPeer (unknown));
	assert (!request.IsExcluded (unknown) && request.IsSentDirectly () && request.GetLastRequestTime () == last);
	assert (request.GetNumAttempts () == static_cast<int> (MAX_TRACKED_REQUESTED_PEERS));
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
	i2p::data::NetDbRequestTestAccess::CheckDirectGarlicReply (MakeHash (65), MakeHash (66));
	TestMissBounds ();
	i2p::data::NetDbRequestTestAccess::CheckDirectReplies (MakeHash (51), MakeHash (52), MakeHash (53));
	i2p::data::NetDbRequestTestAccess::CheckReplyRoutes (MakeHash (54), MakeHash (55));
	i2p::data::NetDbRequestTestAccess::CheckMisses (i2p::context.GetIdentHash (), MakeHash (62), MakeHash (63));
	i2p::data::NetDbRequestTestAccess::CheckRefresh ();
	i2p::data::NetDbRequestTestAccess::CheckReferrals (MakeHash (81));
	i2p::data::NetDbRequestTestAccess::CheckDiscoveredBounds (MakeHash (91), true);
	i2p::data::NetDbRequestTestAccess::CheckDiscoveredBounds (MakeHash (91), false);
	i2p::data::NetDbRequestTestAccess::CheckExplorationPaths ();
	const std::array referrals { MakeHash (101), MakeHash (102), MakeHash (105), MakeHash (106), MakeHash (107) };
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

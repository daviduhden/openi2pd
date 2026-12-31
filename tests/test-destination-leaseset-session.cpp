/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Pins LeaseSet publication, provenance, Meta replies and cache expiry.
 */

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <vector>

#include <boost/asio.hpp>

#include "Destination.h"
#include "api.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "I2CP.h"
#include "LeaseAccess.h"
#include "LeaseSet.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "i2cp-meta-fixture.h"

namespace i2p::tunnel
{
struct TunnelBuildTestAccess
{
	static bool OpenQueue (Tunnels & tunnelPool)
	{
		const bool previous = tunnelPool.m_IsRunning.exchange (true, std::memory_order_relaxed);
		return previous;
	}
	static void CloseQueue (Tunnels & tunnelPool, bool previous)
	{
		tunnelPool.m_IsRunning.store (previous, std::memory_order_relaxed);
	}
	static std::list<std::shared_ptr<I2NPMessage>> Drain (Tunnels & tunnelPool)
	{
		std::list<std::shared_ptr<I2NPMessage>> queued;
		tunnelPool.m_Queue.GetWholeQueue (queued);
		return queued;
	}
};
}

namespace i2p::client
{
// Admit both kinds of waiter without running a tunnel or a floodfill.
struct LeaseSetLookupTestAccess
{
	static void CheckGrantLifetime (LeaseSetDestination & destination, const data::PrivateKeys & remote)
	{
		destination.StartPublishing ();
		auto & access = data::GetLeaseAccess ();
		const auto target = std::make_shared<data::BlindedPublicKey> (remote.GetPublic (), true);
		const auto registration = "v1 synthetic " + destination.GetIdentHash ().ToBase32 () + " " + target->ToB33 ()
			+ " psk " + std::to_string (util::GetSecondsSinceEpoch () + 600) + "\n" + std::string (32, 'x');
		assert (access.Import (registration));
		auto prepare = [&]
		{
			auto lookup = destination.PrepareBlindedLookup (target);
			// A daily grant can roll between address selection and
			// acquisition. Retry that admission with the new UTC day.
			if (!lookup.m_ClientGrant) lookup = destination.PrepareBlindedLookup (target);
			assert (lookup.m_ClientGrant && lookup.m_ClientGrant->lock ());
			return lookup;
		};
		const auto selected = prepare ();
		const auto old = selected.m_ClientGrant->lock ();
		const auto grants = access.List ();
		assert (grants.size () == 1);
		unsigned refused = 0;
		AdmitWithCompletion (destination, selected.StoreHash (), [&] (auto reply) { assert (!reply); ++refused; });
		auto pending = destination.m_LeaseSetRequests.at (selected.StoreHash ());
		pending->blinded = selected;
		pending->attempt = 1;
		pending->requestTime = util::GetMonotonicMilliseconds () - MAX_LEASESET_REQUEST_TIMEOUT;
		// Hold the old entry through reimport. A live reference alone
		// must never let a retired request borrow the next grant.
		assert (access.Revoke (grants.front ().ticket));
		assert (access.Import (registration));
		const auto fresh = prepare ();
		assert (old && old != fresh.m_ClientGrant->lock () && !selected.IsCurrent (destination));
		destination.HandleRequestTimeoutTimer ({ }, selected.StoreHash ());
		assert (refused == 1 && !HasPendingRequest (destination, selected.StoreHash ()));
		assert (!destination.m_NegativeCache.Size (util::GetMonotonicMilliseconds ()));
		access.Clear ();
		assert (!fresh.IsCurrent (destination));
		destination.StopPublishing ();
	}

	static void CheckLookupInterests (LeaseSetDestination & destination)
	{
		destination.StartPublishing ();
		const auto run = destination.ReplyKeyGeneration ();
		assert (run);
		using Request = LeaseSetDestination::LeaseSetRequest;
		auto & requests = destination.m_LeaseSetRequests;
		data::IdentHash dest;
		dest.Fill (0x4b);
		auto install = [&]
		{
			auto request = std::make_shared<Request> (destination.GetService (), run);
			request->requestTime = util::GetMonotonicMilliseconds ();
			assert (requests.emplace (dest, request).second);
			return request;
		};
		auto add = [&] (unsigned & completed, const std::stop_token & cancel)
		{
			destination.RequestLeaseSet (dest, run,
				[&completed] (auto response) { assert (!response); ++completed; },
				nullptr, { }, { }, { }, cancel);
		};

		unsigned retired = 0, active = 0, refused = 0;
		std::stop_source first;
		auto pending = install ();
		add (retired, first.get_token ());
		add (active, { });
		first.request_stop ();
		add (retired, first.get_token ());
		assert (pending->PruneWaiters () && pending->requestComplete.size () == 1);
		destination.RetireLookup (dest, run, true);
		assert (active == 1 && !retired && requests.empty ());

		// The listener can disappear after joining a lookup triggered by
		// an independent cache refresh. Preserve the latter's interest.
		pending = install ();
		std::stop_source refresh;
		add (retired, refresh.get_token ());
		destination.RequestLeaseSet (dest, run, nullptr);
		refresh.request_stop ();
		assert (pending->PruneWaiters () && pending->requestComplete.empty ());
		destination.RetireLookup (dest, run, false);

		// Canceling the final waiter cannot penalize the destination
		// even when the network deadline has already elapsed.
		pending = install ();
		std::stop_source last;
		add (retired, last.get_token ());
		last.request_stop ();
		pending->attempt = 1;
		pending->requestTime -= MAX_LEASESET_REQUEST_TIMEOUT;
		destination.HandleRequestTimeoutTimer ({ }, dest);
		assert (!retired && requests.empty ());
		assert (!destination.m_NegativeCache.Size (util::GetMonotonicMilliseconds ()));

		// Completing an expired group can synchronously revoke the
		// incoming waiter before that waiter registers or sends.
		pending = install ();
		std::stop_source successor;
		pending->requestTime -= MAX_LEASESET_REQUEST_TIMEOUT;
		pending->requestComplete.push_back (
			{ [&] (auto reply) { assert (!reply); successor.request_stop (); }, { }, { } });
		add (retired, successor.get_token ());
		assert (successor.stop_requested () && !retired && requests.empty ());

		pending = install ();
		std::stop_source batch;
		for (size_t n = 0; n < MAX_LOOKUP_WAITERS; ++n) add (retired, batch.get_token ());
		add (refused, { });
		assert (refused == 1 && pending->requestComplete.size () == MAX_LOOKUP_WAITERS);
		batch.request_stop ();
		add (active, { });
		assert (pending->requestComplete.size () == 1);
		destination.RetireLookup (dest, run, false);
		assert (active == 1 && !retired && pending->requestComplete.empty ());

		// Fill the registry using one shared fixture. No timers,
		// payloads or network operations are needed to check capacity.
		for (size_t n = 0; n < MAX_DESTINATION_LOOKUPS; ++n)
		{
			data::IdentHash other { };
			other ()[0] = static_cast<uint8_t> (n);
			other ()[1] = static_cast<uint8_t> (n >> 8);
			assert (requests.emplace (other, pending).second);
		}
		add (refused, { });
		assert (refused == 2 && requests.size () == MAX_DESTINATION_LOOKUPS && !requests.contains (dest));
		requests.clear ();
		destination.StopPublishing ();
	}

	static void CheckReplyKeys (LeaseSetDestination & destination)
	{
		const std::array<uint8_t, 32> key { 11 }, tag { 12 };
		destination.StartPublishing ();
		const auto run = destination.ReplyKeyGeneration ();
		assert (run);
		assert (!destination.SubmitSessionKey (nullptr, tag.data ()));
		assert (!destination.SubmitECIESx25519Key (nullptr, 15));
		assert (destination.SubmitSessionKey (key.data (), tag.data ()));
		assert (!destination.SubmitSessionKey (key.data (), tag.data ()));
		assert (destination.SubmitECIESx25519Key (key.data (), 15));
		assert (!destination.SubmitECIESx25519Key (key.data (), 15));
		data::IdentHash dest;
		dest.Fill (0x56);
		auto lookup = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService (), run);
		lookup->attempt = 2;
		assert (destination.m_LeaseSetRequests.emplace (dest, lookup).second);
		assert (destination.IsCurrentLeaseSetAttempt (dest, lookup, 2));
		assert (!destination.IsCurrentLeaseSetAttempt (dest, lookup, 1));
		destination.StopPublishing ();
		assert (!destination.IsCurrentLeaseSetAttempt (dest, lookup, 2));
		assert (!destination.SubmitECIESx25519Key (key.data (), 16));
		destination.StartPublishing ();
		assert (!destination.IsCurrentLeaseSetAttempt (dest, lookup, 2));
		const auto replacement = destination.ReplyKeyGeneration ();
		assert (replacement && replacement != run);
		auto current = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService (), replacement);
		int retired = 0, completed = 0, refused = 0;
		lookup->requestComplete.push_back ({ [&] (auto result)
			{
				assert (!result && ++retired == 1 && !destination.m_LeaseSetRequests.contains (dest));
				// A callback may install the new run's lookup immediately.
				current->requestTime = util::GetMonotonicMilliseconds ();
				current->attempt = 1;
				assert (destination.m_LeaseSetRequests.emplace (dest, current).second);
			},
			{ }, { } });
		destination.RequestLeaseSet (dest, replacement, [&] (auto result) { assert (!result); ++completed; });
		assert (retired == 1 && !completed && current->requestComplete.size () == 1);
		destination.RequestLeaseSet (dest, replacement, [&] (auto result) { assert (!result); ++refused; },
			nullptr, SecureBytes (key.data (), key.size ()));
		assert (refused == 1 && current->requestComplete.size () == 1);
		destination.SendNextLeaseSetRequest (dest, lookup);
		assert (destination.IsCurrentLeaseSetAttempt (dest, current, 1));
		// Exhaustion after a local drop must not count as a remote failure.
		destination.SendNextLeaseSetRequest (dest, current);
		assert (completed == 1 && !destination.m_LeaseSetRequests.contains (dest));
		assert (!destination.m_NegativeCache.Size (util::GetMonotonicMilliseconds ()));
		assert (!destination.AddECIESx25519Key (key.data (), 16, run));
		assert (destination.SubmitECIESx25519Key (key.data (), 16));
		destination.StopPublishing ();
	}

	static void CheckReferralLifetime (LeaseSetDestination & destination)
	{
		LeaseSetDestination::LeaseSetRequest request (destination.GetService (), destination.ReplyKeyGeneration ());
		data::IdentHash first, second;
		first.Fill (0x41);
		second.Fill (0x42);
		assert (!request.ConsumeReferral (first));
		request.referralPeer = first;
		assert (!request.ConsumeReferral (second));
		request.referralPeer = second;
		assert (!request.ConsumeReferral (first));
		assert (request.ConsumeReferral (second));
		assert (!request.ConsumeReferral (second));
		assert (!request.ConsumeReferral (first));
	}

	static void CheckPublication (LeaseSetDestination & destination)
	{
		using Phase = LeaseSetDestination::PublishPhase;
		using Message = std::shared_ptr<I2NPMessage>;
		auto & service = destination.GetService ();
		const auto pending = [&destination] { return destination.m_Publication.Load (); };
		const auto deliver = [&destination] (uint32_t token)
		{
			// CreateDeliveryStatusMsg(0) generates a random ID.
			auto receipt = CreateDeliveryStatusMsg (1);
			htobe32buf (receipt->GetPayload () + DELIVERY_STATUS_MSGID_OFFSET, token);
			destination.ProcessDeliveryStatusMessage (receipt);
		};
		const auto drain = [&service]
		{
			if (service.stopped ()) service.restart ();
			service.poll ();
		};
		int wrapped = 0;
		auto prepare = [&] (uint32_t token, Message store, bool success)
		{
			std::lock_guard lock (destination.m_PublishMutex);
			return destination.PreparePublication (
				token, std::move (store),
				[&] (Message input) -> Message
				{
					assert (input);
					++wrapped;
					return success ? NewI2NPMessage () : nullptr;
				},
				std::chrono::minutes (1));
		};
		destination.StartPublishing ();
		deliver (0);
		drain ();
		assert (!pending () && !destination.IsFreshPublishToken (0));
		assert (destination.IsFreshPublishToken (1));

		// Null store must not enter the wrapper. Neither failure
		// may return a message or leave an acknowledgeable wait.
		assert (!prepare (1, nullptr, true));
		auto firstRetry = pending ();
		assert (firstRetry && firstRetry->phase == Phase::Retry && wrapped == 0);
		deliver (0);
		deliver (1);
		drain ();
		assert (pending () == firstRetry);
		destination.HandlePublicationEvent (firstRetry);
		assert (!pending ());
		assert (!prepare (1, NewI2NPMessage (), false));
		auto secondRetry = pending ();
		assert (secondRetry && secondRetry->phase == Phase::Retry && wrapped == 1);
		destination.HandlePublicationEvent (firstRetry);
		assert (pending () == secondRetry);
		destination.HandlePublicationEvent (secondRetry);

		// Queue a real drop and a receipt for A before its timeout
		// wins. Dispatch both after admitting B.
		auto a = prepare (1, NewI2NPMessage (), true);
		auto eventA = pending ();
		assert (a && a->onDrop && eventA && eventA->phase == Phase::Pending);
		assert (!destination.IsFreshPublishToken (1));
		a->Drop ();
		deliver (1);
		destination.HandlePublicationEvent (eventA);
		assert (!pending ());
		auto b = prepare (2, NewI2NPMessage (), true);
		auto eventB = pending ();
		assert (b && eventB && eventB->phase == Phase::Pending);
		drain ();
		assert (pending () == eventB);
		deliver (0);
		deliver (1);
		drain ();
		assert (pending () == eventB);
		deliver (2);
		drain ();
		auto verify = pending ();
		assert (verify && verify->phase == Phase::Verify);
		destination.HandlePublicationEvent (eventB);
		b->Drop ();
		drain ();
		assert (pending () == verify);

		destination.StopPublishing ();
		assert (!pending ());
		destination.StartPublishing ();
		assert (!destination.IsFreshPublishToken (2));
		auto c = prepare (3, NewI2NPMessage (), true);
		assert (c && pending ());
		deliver (3);
		c->Drop ();
		destination.StopPublishing ();
		destination.StartPublishing ();
		// Force reuse at the internal seam to isolate the queued
		// receipt identity check from the wire reuse guard.
		auto d = prepare (3, NewI2NPMessage (), true);
		auto eventD = pending ();
		assert (d && eventD && eventD->phase == Phase::Pending);
		destination.HandlePublicationEvent (verify);
		drain ();
		assert (pending () == eventD);
		d->Drop ();
		drain ();
		assert (!pending ());
		destination.StopPublishing ();
	}

	static void CheckVerification (
		LeaseSetDestination & destination, const data::PrivateKeys & keys, const std::vector<uint8_t> & payload)
	{
		using Phase = LeaseSetDestination::PublishPhase;
		auto & service = destination.GetService ();
		const auto install = [&]
		{
			assert (payload.size () > DATABASE_STORE_HEADER_SIZE);
			destination.SetLeaseSet (std::make_shared<data::LocalLeaseSet> (keys.GetPublic (),
				payload.data () + DATABASE_STORE_HEADER_SIZE, payload.size () - DATABASE_STORE_HEADER_SIZE));
			if (service.stopped ()) service.restart ();
			service.poll ();
		};
		destination.SetPublic (true);
		destination.StartPublishing ();
		install ();
		auto retry = destination.m_Publication.Load ();
		assert (retry && retry->phase == Phase::Retry);
		const auto arm = [&] (Phase phase)
		{
			std::lock_guard lock (destination.m_PublishMutex);
			return destination.ArmPublication (phase, std::chrono::minutes (1));
		};
		// Empty netDb rejects the lookup synchronously.
		destination.HandlePublicationEvent (arm (Phase::Verify));
		auto next = destination.m_Publication.Load ();
		assert (next && next != retry && next->phase == Phase::Retry);
		auto waiting = arm (Phase::Lookup);
		install ();
		auto replaced = destination.m_Publication.Load ();
		assert (replaced && replaced != waiting && replaced->phase == Phase::Retry);
		destination.HandlePublicationEvent (waiting);
		assert (destination.m_Publication.Load () == replaced);
		destination.HandlePublicationEvent (arm (Phase::Lookup));
		auto timedOut = destination.m_Publication.Load ();
		assert (timedOut && timedOut != replaced && timedOut->phase == Phase::Retry);
		destination.StopPublishing ();
	}

	static void AdmitWithCompletion (LeaseSetDestination & destination, const data::IdentHash & key,
		std::function<void (std::shared_ptr<data::LeaseSet>)> complete)
	{
		destination.StartPublishing ();
		assert (destination.ReplyKeyGeneration ());
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
			destination.GetService (), destination.ReplyKeyGeneration ());
		request->requestComplete.push_back ({ std::move (complete), { }, { } });
		assert (destination.m_LeaseSetRequests.emplace (key, request).second);
	}

	static bool HasPendingRequest (const LeaseSetDestination & destination, const data::IdentHash & key)
	{
		return destination.m_LeaseSetRequests.contains (key);
	}

	static void SetRemoteLeaseSetCap (LeaseSetDestination & destination, size_t cap)
	{
		std::lock_guard lock (destination.m_RemoteLeaseSetsMutex);
		destination.m_RemoteLeaseSetCapOverride = cap;
	}

	static void CleanupRemoteLeaseSets (LeaseSetDestination & destination) { destination.CleanupRemoteLeaseSets (); }

	static void Admit (
		LeaseSetDestination & destination, const data::IdentHash & key, int & direct, int & meta, int & legacy)
	{
		destination.StartPublishing ();
		assert (destination.ReplyKeyGeneration ());
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
			destination.GetService (), destination.ReplyKeyGeneration ());
		request->requestComplete.push_back ({ [&direct] (auto) { ++direct; },
			[&meta, key] (const auto & identity)
			{
				assert (identity == key);
				++meta;
			} });
		request->requestComplete.push_back ({ [&legacy] (auto ls)
			{
				assert (!ls);
				++legacy;
			},
			{ } });
		assert (destination.m_LeaseSetRequests.emplace (key, request).second);
	}
};
}

static_assert (i2p::client::MAX_REMOTE_LEASESETS == 750, "client LeaseSet cap must match Java");

namespace
{
class DestinationFixture : public i2p::client::ClientDestination
{
public:
	using ClientDestination::ClientDestination;
	void Store (const std::vector<uint8_t> & payload, i2p::garlic::ECIESX25519AEADRatchetSession * session)
	{
		assert (HandleCloveI2NPMessage (i2p::eI2NPDatabaseStore, payload.data (), payload.size (), 1, session));
	}
	void ShortTunnelReply (const std::vector<uint8_t> & payload, uint32_t msgID, uint64_t expiration, bool fromTunnel)
	{
		i2p::I2NPCloveOriginScope origin (fromTunnel);
		i2p::I2NPCloveExpirationScope expirationScope (expiration);
		assert (HandleCloveI2NPMessage (i2p::eI2NPShortTunnelBuildReply, payload.data (), payload.size (),
			msgID, nullptr));
	}
	void FullCloveMessage (const std::shared_ptr<i2p::I2NPMessage> & msg, bool fromTunnel)
	{
		i2p::I2NPCloveOriginScope origin (fromTunnel);
		HandleI2NPMessage (msg->GetBuffer (), msg->GetLength ());
	}
};

std::vector<uint8_t> MakeStore (const i2p::data::PrivateKeys & keys, uint64_t expiration)
{
	auto identity = keys.GetPublic ();
	std::vector<uint8_t> leaseSet (identity->GetFullLen ());
	assert (identity->ToBuffer (leaseSet.data (), leaseSet.size ()) == leaseSet.size ());
	const auto * encryptionKey = identity->GetEncryptionPublicKey ();
	leaseSet.insert (leaseSet.end (), encryptionKey, encryptionKey + 256);
	leaseSet.resize (leaseSet.size () + identity->GetSigningPublicKeyLen (), 0);
	leaseSet.push_back (1);
	leaseSet.resize (leaseSet.size () + i2p::data::IdentHash::len, 0x42);
	auto offset = leaseSet.size ();
	leaseSet.resize (offset + 12);
	htobe32buf (leaseSet.data () + offset, 37);
	htobe64buf (leaseSet.data () + offset + 4, expiration);
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (leaseSet.data (), static_cast<int> (leaseSet.size ()), signature.data ()));
	leaseSet.insert (leaseSet.end (), signature.begin (), signature.end ());
	i2p::data::LeaseSet parsed (leaseSet.data (), leaseSet.size ());
	assert (parsed.IsValid ());

	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (
		payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, identity->GetIdentHash ().data (), i2p::data::IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = i2p::data::NETDB_STORE_TYPE_LEASESET;
	payload.insert (payload.end (), leaseSet.begin (), leaseSet.end ());
	return payload;
}

void TestShortTunnelCloveOriginAndExpiration (DestinationFixture & destination)
{
	using Access = i2p::tunnel::TunnelBuildTestAccess;
	auto & tunnelPool = i2p::tunnel::tunnels;
	const bool previousRunning = Access::OpenQueue (tunnelPool);
	Access::Drain (tunnelPool);
	const uint64_t expiration = i2p::util::GetMillisecondsSinceEpoch () + 60'000;
	const std::vector<uint8_t> payload (8, 0x33);

	destination.ShortTunnelReply (payload, 0x71000001, expiration, false);
	auto queued = Access::Drain (tunnelPool);
	assert (queued.size () == 1);
	auto direct = queued.front ();
	assert (direct && direct->GetTypeID () == i2p::eI2NPShortTunnelBuildReply);
	assert (direct->GetMsgID () == 0x71000001 && direct->GetExpiration () == expiration);
	assert (direct->fromClove && !direct->fromTunnel);

	destination.ShortTunnelReply (payload, 0x71000002, expiration, true);
	queued = Access::Drain (tunnelPool);
	assert (queued.size () == 1);
	auto tunnelOrigin = queued.front ();
	assert (tunnelOrigin && tunnelOrigin->GetTypeID () == i2p::eI2NPShortTunnelBuildReply);
	assert (tunnelOrigin->GetMsgID () == 0x71000002 && tunnelOrigin->GetExpiration () == expiration);
	assert (tunnelOrigin->fromClove && tunnelOrigin->fromTunnel);

	// ElGamal full-header clove delivery through LeaseSetDestination keeps
	// both the raw I2NP expiration and the enclosing origin scope.
	auto fullDirect = CreateI2NPMessage (i2p::eI2NPShortTunnelBuildReply, payload.data (), payload.size (),
		0x71000003, expiration);
	assert (fullDirect);
	destination.FullCloveMessage (fullDirect, false);
	queued = Access::Drain (tunnelPool);
	assert (queued.size () == 1);
	auto fullDirectMsg = queued.front ();
	assert (fullDirectMsg && fullDirectMsg->GetMsgID () == 0x71000003);
	assert (fullDirectMsg->GetExpiration () == expiration);
	assert (fullDirectMsg->fromClove && !fullDirectMsg->fromTunnel);

	auto fullTunnel = CreateI2NPMessage (i2p::eI2NPShortTunnelBuildReply, payload.data (), payload.size (),
		0x71000004, expiration);
	assert (fullTunnel);
	destination.FullCloveMessage (fullTunnel, true);
	queued = Access::Drain (tunnelPool);
	assert (queued.size () == 1);
	auto fullTunnelMsg = queued.front ();
	assert (fullTunnelMsg && fullTunnelMsg->GetMsgID () == 0x71000004);
	assert (fullTunnelMsg->GetExpiration () == expiration);
	assert (fullTunnelMsg->fromClove && fullTunnelMsg->fromTunnel);

	Access::CloseQueue (tunnelPool, previousRunning);
}
}

int main ()
{
	using namespace i2p::data;
	boost::asio::io_context service;
	auto localKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto remoteKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destination = std::make_shared<DestinationFixture> (service, localKeys, false);
	TestShortTunnelCloveOriginAndExpiration (*destination);
	{
		auto owner = std::make_shared<DestinationFixture> (service, localKeys, false);
		i2p::client::LeaseSetLookupTestAccess::CheckReplyKeys (*owner);
		i2p::client::LeaseSetLookupTestAccess::CheckLookupInterests (*owner);
		i2p::client::LeaseSetLookupTestAccess::CheckGrantLifetime (*owner, remoteKeys);
	}
	i2p::client::LeaseSetLookupTestAccess::CheckReferralLifetime (*destination);
	{
		auto publisher = std::make_shared<DestinationFixture> (service, localKeys, true);
		i2p::client::LeaseSetLookupTestAccess::CheckPublication (*publisher);
		i2p::client::LeaseSetLookupTestAccess::CheckVerification (
			*publisher, localKeys, MakeStore (localKeys, i2p::util::GetMillisecondsSinceEpoch () + 300000));
	}
	auto session = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (destination.get (), false);
	const auto & remote = remoteKeys.GetPublic ()->GetIdentHash ();
	const auto expires = i2p::util::GetMillisecondsSinceEpoch () + 300000;
	auto payload = MakeStore (remoteKeys, expires);
	{
		// Isolate the cache read from all unrelated timers. LS1 expiry
		// includes the local routing margin after the signed lease date.
		boost::asio::io_context reads;
		auto reader = std::make_shared<DestinationFixture> (reads, localKeys, false);
		reader->Store (MakeStore (remoteKeys,
			i2p::util::GetMillisecondsSinceEpoch () - LEASE_ENDDATE_THRESHOLD + 5000), nullptr);
		auto record = reader->FindLeaseSet (remote, false, false);
		assert (record && record->ExpiresSoon () && !reader->FindLeaseSet (remote, true, false));
		assert (reads.poll_one () == 0);
		if (reads.stopped ()) reads.restart ();
		// The ordinary API still posts its prefetch. The fixture has no
		// tunnels, so the handler cannot send any network traffic.
		assert (reader->FindLeaseSet (remote, false) == record);
		assert (reads.poll_one () == 1);
	}

	static_assert (i2p::client::eI2CPMessageStatusMetaLeaseSet == 22);
	static_assert (i2p::client::eI2CPMessageStatusNoLeaseSet == 21);
	static_assert (i2p::client::eI2CPMessageStatusNoLocalTunnels == 16);
	const auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	int direct = 0, meta = 0, legacy = 0;
	i2p::client::LeaseSetLookupTestAccess::Admit (*destination, remote, direct, meta, legacy);
	const auto valid = MakeMeta (remoteKeys, now);
	auto corrupt = valid;
	const auto signatureSize = remoteKeys.GetSignatureLen ();
	assert (signatureSize && corrupt.size () > i2p::DATABASE_STORE_HEADER_SIZE + signatureSize);
	const auto signatureStart = corrupt.size () - signatureSize;
	corrupt.at (signatureStart) ^= 1;
	assert (corrupt.at (signatureStart) != valid.at (signatureStart));
	destination->Store (corrupt, nullptr);
	auto trailing = valid;
	trailing.push_back (0);
	destination->Store (trailing, nullptr);
	auto mismatch = MakeMeta (localKeys, now);
	std::memcpy (mismatch.data () + i2p::DATABASE_STORE_KEY_OFFSET, remote.data (), IdentHash::len);
	destination->Store (mismatch, nullptr);
	destination->Store (MakeMeta (remoteKeys, now - 900), nullptr);
	destination->Store (valid, session.get ());
	assert (direct == 0 && meta == 0 && legacy == 0);
	assert (!session->GetDestinationPtr ());
	destination->Store (valid, nullptr);
	destination->Store (valid, nullptr);
	assert (direct == 0 && meta == 1 && legacy == 1);
	assert (!destination->FindLeaseSet (remote));
	assert (!destination->GetRemoteLeaseSetReceipt (remote).has_value ());
	assert (destination->GetNumRemoteLeaseSets () == 0);

	// Even a signature-valid LS1 cannot identify an ECIES session peer.
	destination->Store (payload, session.get ());
	assert (!destination->FindLeaseSet (remote));
	assert (!destination->GetRemoteLeaseSetReceipt (remote).has_value ());
	assert (!session->GetDestinationPtr ());

	// Ordinary LS1 delivery remains accepted for an ElGamal destination.
	destination->Store (payload, nullptr);
	auto cached = destination->FindLeaseSet (remote);
	assert (cached && cached->IsValid () && !cached->IsIncompatibleCrypto ());
	auto unsolicitedReceipt = destination->GetRemoteLeaseSetReceipt (remote);
	assert (unsolicitedReceipt && !unsolicitedReceipt->receivedAsPublished && !unsolicitedReceipt->receivedAsReply);
	// A cached LeaseSet without a default streaming destination makes
	// ClientDestination::CreateStream() return null; the embeddable API must
	// propagate that failure instead of dereferencing the stream.
	assert (!i2p::api::CreateStream (destination, remote));
	assert (!i2p::api::CreateStream (nullptr, remote));

	// A newer authenticated-session advertisement cannot replace it,
	// including when future DatabaseStore option bits are set.
	auto newer = MakeStore (remoteKeys, expires + 1000);
	newer[i2p::DATABASE_STORE_TYPE_OFFSET] |= 0x80;
	destination->Store (newer, session.get ());
	assert (destination->FindLeaseSet (remote) == cached);
	assert (!session->GetDestinationPtr ());

	// Explicit expiry avoids a timer-based fixture. The retained old
	// snapshot becomes expired without affecting a later publication.
	cached->ExpireLease ();
	assert (cached->IsExpired ());
	assert (!destination->FindLeaseSet (remote));
	assert (!destination->GetRemoteLeaseSetReceipt (remote).has_value ());
	destination->Store (newer, nullptr);
	auto successor = destination->FindLeaseSet (remote);
	assert (successor && successor != cached && !successor->IsExpired ());
	auto successorReceipt = destination->GetRemoteLeaseSetReceipt (remote);
	assert (successorReceipt && !successorReceipt->receivedAsPublished && !successorReceipt->receivedAsReply);

	// An equal valid store with a pending request merges RAR and completes
	// the waiter with the existing cached LeaseSet.
	int duplicateCompletions = 0;
	std::shared_ptr<LeaseSet> duplicateReply;
	i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*destination, remote,
		[&] (std::shared_ptr<LeaseSet> leaseSet)
		{
			++duplicateCompletions;
			duplicateReply = std::move (leaseSet);
		});
	destination->Store (newer, nullptr);
	assert (duplicateCompletions == 1 && duplicateReply == successor);
	assert (!i2p::client::LeaseSetLookupTestAccess::HasPendingRequest (*destination, remote));
	assert (destination->FindLeaseSet (remote) == successor);
	auto mergedReceipt = destination->GetRemoteLeaseSetReceipt (remote);
	assert (mergedReceipt && !mergedReceipt->receivedAsPublished && mergedReceipt->receivedAsReply);

	// An older valid store with a pending request also completes with the
	// cached object and preserves its pointer.
	auto olderKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto olderIdent = olderKeys.GetPublic ()->GetIdentHash ();
	auto olderCurrent = MakeStore (olderKeys, expires + 5000);
	auto olderReplay = MakeStore (olderKeys, expires + 4000);
	destination->Store (olderCurrent, nullptr);
	auto olderCached = destination->FindLeaseSet (olderIdent);
	assert (olderCached && olderCached->IsValid ());
	int olderCompletions = 0;
	std::shared_ptr<LeaseSet> olderReply;
	i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*destination, olderIdent,
		[&] (std::shared_ptr<LeaseSet> leaseSet)
		{
			++olderCompletions;
			olderReply = std::move (leaseSet);
		});
	destination->Store (olderReplay, nullptr);
	assert (olderCompletions == 1 && olderReply == olderCached);
	assert (!i2p::client::LeaseSetLookupTestAccess::HasPendingRequest (*destination, olderIdent));
	assert (destination->FindLeaseSet (olderIdent) == olderCached);
	auto olderReceipt = destination->GetRemoteLeaseSetReceipt (olderIdent);
	assert (olderReceipt && !olderReceipt->receivedAsPublished && olderReceipt->receivedAsReply);

	// An invalid older candidate must not merge receipt flags or wrongly
	// complete a pending request.
	auto invalidKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
	const auto invalidIdent = invalidKeys.GetPublic ()->GetIdentHash ();
	auto validForInvalid = MakeStore (invalidKeys, expires + 7000);
	destination->Store (validForInvalid, nullptr);
	auto validCached = destination->FindLeaseSet (invalidIdent);
	auto invalidBefore = destination->GetRemoteLeaseSetReceipt (invalidIdent);
	assert (validCached && invalidBefore && !invalidBefore->receivedAsPublished && !invalidBefore->receivedAsReply);
	int invalidCompletions = 0;
	std::shared_ptr<LeaseSet> invalidReply;
	i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*destination, invalidIdent,
		[&] (std::shared_ptr<LeaseSet> leaseSet)
		{
			++invalidCompletions;
			invalidReply = std::move (leaseSet);
		});
	auto invalidStore = MakeStore (invalidKeys, expires + 6000);
	assert (invalidStore.size () > i2p::DATABASE_STORE_HEADER_SIZE);
	invalidStore.back () ^= 0x80;
	destination->Store (invalidStore, nullptr);
	assert (invalidCompletions == 0);
	assert (i2p::client::LeaseSetLookupTestAccess::HasPendingRequest (*destination, invalidIdent));
	assert (destination->FindLeaseSet (invalidIdent) == validCached);
	auto invalidAfter = destination->GetRemoteLeaseSetReceipt (invalidIdent);
	assert (invalidAfter && *invalidAfter == *invalidBefore);
	auto validCompletion = MakeStore (invalidKeys, expires + 8000);
	destination->Store (validCompletion, nullptr);
	assert (invalidCompletions == 1 && invalidReply && invalidReply != validCached);
	assert (!i2p::client::LeaseSetLookupTestAccess::HasPendingRequest (*destination, invalidIdent));
	auto completionReceipt = destination->GetRemoteLeaseSetReceipt (invalidIdent);
	assert (completionReceipt && !completionReceipt->receivedAsPublished && completionReceipt->receivedAsReply);

	// Client sub-DB cap trimming protects RAR entries even when they are
	// the oldest, and leaves an all-RAR cache over a lowered cap.
	{
		auto capDest = std::make_shared<DestinationFixture> (service, localKeys, false);
		i2p::client::LeaseSetLookupTestAccess::SetRemoteLeaseSetCap (*capDest, 2);
		auto capKeysA
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto capKeysB
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto capKeysC
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		const auto capIdentA = capKeysA.GetPublic ()->GetIdentHash ();
		const auto capIdentB = capKeysB.GetPublic ()->GetIdentHash ();
		const auto capIdentC = capKeysC.GetPublic ()->GetIdentHash ();
		auto capPayloadA = MakeStore (capKeysA, expires + 5000);
		auto capPayloadB = MakeStore (capKeysB, expires + 6000);
		auto capPayloadC = MakeStore (capKeysC, expires + 7000);
		int capCompleted = 0;
		std::shared_ptr<LeaseSet> capReply;
		i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*capDest, capIdentA,
			[&] (std::shared_ptr<LeaseSet> leaseSet)
			{
				++capCompleted;
				capReply = std::move (leaseSet);
			});
		capDest->Store (capPayloadA, nullptr);
		assert (capCompleted == 1 && capReply);
		auto capCachedA = capDest->FindLeaseSet (capIdentA);
		assert (capCachedA);
		auto capReceiptA = capDest->GetRemoteLeaseSetReceipt (capIdentA);
		assert (capReceiptA && capReceiptA->receivedAsReply && !capReceiptA->receivedAsPublished);
		capDest->Store (capPayloadB, nullptr);
		auto capCachedB = capDest->FindLeaseSet (capIdentB);
		assert (capCachedB);
		assert (capDest->IsCurrentRemoteLeaseSet (capIdentB, capCachedB));
		assert (!capDest->IsCurrentRemoteLeaseSet (capIdentB, capCachedA));
		assert (!capDest->IsCurrentRemoteLeaseSet (capIdentB, nullptr));
		auto capReceiptB = capDest->GetRemoteLeaseSetReceipt (capIdentB);
		assert (capReceiptB && !capReceiptB->receivedAsPublished && !capReceiptB->receivedAsReply);
		capDest->Store (capPayloadC, nullptr);
		assert (capDest->FindLeaseSet (capIdentA) == capCachedA);
		assert (capDest->GetRemoteLeaseSetReceipt (capIdentA)->receivedAsReply);
		assert (!capDest->FindLeaseSet (capIdentB));
		assert (!capDest->IsCurrentRemoteLeaseSet (capIdentB, capCachedB));
		assert (!capDest->GetRemoteLeaseSetReceipt (capIdentB).has_value ());
		assert (capDest->FindLeaseSet (capIdentC));
		assert (capDest->GetNumRemoteLeaseSets () == 2);

		auto allRarDest = std::make_shared<DestinationFixture> (service, localKeys, false);
		i2p::client::LeaseSetLookupTestAccess::SetRemoteLeaseSetCap (*allRarDest, 2);
		auto allRarKeysD
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto allRarKeysE
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		const auto allRarIdentD = allRarKeysD.GetPublic ()->GetIdentHash ();
		const auto allRarIdentE = allRarKeysE.GetPublic ()->GetIdentHash ();
		int allRarDone = 0;
		i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*allRarDest, allRarIdentD,
			[&] (std::shared_ptr<LeaseSet> leaseSet)
			{
				assert (leaseSet);
				++allRarDone;
			});
		i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*allRarDest, allRarIdentE,
			[&] (std::shared_ptr<LeaseSet> leaseSet)
			{
				assert (leaseSet);
				++allRarDone;
			});
		allRarDest->Store (MakeStore (allRarKeysD, expires + 5000), nullptr);
		allRarDest->Store (MakeStore (allRarKeysE, expires + 6000), nullptr);
		assert (allRarDone == 2);
		auto allRarCachedD = allRarDest->FindLeaseSet (allRarIdentD);
		auto allRarCachedE = allRarDest->FindLeaseSet (allRarIdentE);
		assert (allRarCachedD && allRarCachedE);
		i2p::client::LeaseSetLookupTestAccess::SetRemoteLeaseSetCap (*allRarDest, 1);
		i2p::client::LeaseSetLookupTestAccess::CleanupRemoteLeaseSets (*allRarDest);
		assert (allRarDest->FindLeaseSet (allRarIdentD) == allRarCachedD);
		assert (allRarDest->FindLeaseSet (allRarIdentE) == allRarCachedE);
		assert (allRarDest->GetNumRemoteLeaseSets () == 2);
	}

	// A stopped destination invokes a posted RequestDestination completion
	// directly instead of dropping it, and Stop completes every pending
	// lookup with nullptr on the owner thread.
	{
		boost::asio::io_context stoppedService;
		stoppedService.stop ();
		auto stoppedKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
		auto stopped = std::make_shared<DestinationFixture> (stoppedService, stoppedKeys, false);
		int requestCompletions = 0;
		const bool posted = stopped->RequestDestination (remote,
			[&] (std::shared_ptr<LeaseSet> leaseSet)
			{
				assert (!leaseSet);
				++requestCompletions;
			});
		assert (!posted);
		assert (requestCompletions == 1);
		int stoppedCompletions = 0;
		i2p::client::LeaseSetLookupTestAccess::AdmitWithCompletion (*stopped, remote,
			[&] (std::shared_ptr<LeaseSet> leaseSet)
			{
				assert (!leaseSet);
				++stoppedCompletions;
			});
		stopped->StopInternal ();
		assert (stoppedCompletions == 1);
		assert (!i2p::client::LeaseSetLookupTestAccess::HasPendingRequest (*stopped, remote));
	}
	return 0;
}

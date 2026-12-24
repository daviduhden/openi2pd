/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Pins LeaseSet publication, provenance, Meta replies and cache expiry.
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include <boost/asio.hpp>

#include "Destination.h"
#include "api.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "I2CP.h"
#include "LeaseSet.h"
#include "Timestamp.h"
#include "i2cp-meta-fixture.h"

namespace i2p::client
{
// Admit both kinds of waiter without running a tunnel or a floodfill.
struct LeaseSetLookupTestAccess
{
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
			return destination.PreparePublication (token, std::move (store),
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

	static void CheckVerification (LeaseSetDestination & destination, const data::PrivateKeys & keys,
		const std::vector<uint8_t> & payload)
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
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService ());
		request->requestComplete.push_back ({ std::move (complete), { }, { } });
		assert (destination.m_LeaseSetRequests.emplace (key, request).second);
	}

	static bool HasPendingRequest (const LeaseSetDestination & destination, const data::IdentHash & key)
	{
		return destination.m_LeaseSetRequests.contains (key);
	}

	static void Admit (
		LeaseSetDestination & destination, const data::IdentHash & key, int & direct, int & meta, int & legacy)
	{
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (destination.GetService ());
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
	{
		auto publisher = std::make_shared<DestinationFixture> (service, localKeys, true);
		i2p::client::LeaseSetLookupTestAccess::CheckPublication (*publisher);
		i2p::client::LeaseSetLookupTestAccess::CheckVerification (*publisher, localKeys,
			MakeStore (localKeys, i2p::util::GetMillisecondsSinceEpoch () + 300000));
	}
	auto session = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (destination.get (), false);
	const auto & remote = remoteKeys.GetPublic ()->GetIdentHash ();
	const auto expires = i2p::util::GetMillisecondsSinceEpoch () + 300000;
	auto payload = MakeStore (remoteKeys, expires);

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

	// Even a signature-valid LS1 cannot identify an ECIES session peer.
	destination->Store (payload, session.get ());
	assert (!destination->FindLeaseSet (remote));
	assert (!session->GetDestinationPtr ());

	// Ordinary LS1 delivery remains accepted for an ElGamal destination.
	destination->Store (payload, nullptr);
	auto cached = destination->FindLeaseSet (remote);
	assert (cached && cached->IsValid () && !cached->IsIncompatibleCrypto ());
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
	destination->Store (newer, nullptr);
	auto successor = destination->FindLeaseSet (remote);
	assert (successor && successor != cached && !successor->IsExpired ());

	// A stopped destination invokes a posted RequestDestination completion
	// directly instead of dropping it, and Stop completes every pending
	// lookup with nullptr on the owner thread.
	{
		boost::asio::io_context stoppedService;
		stoppedService.stop ();
		auto stoppedKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL, true);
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

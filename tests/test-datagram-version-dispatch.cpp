/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test per-send datagram version dispatch.
 *
 * Verifies that the framing version is chosen per send: a destination
 * created for Datagram1 must emit Datagram3 framing when the caller
 * asks for it, an unset version keeps the session's version, and the
 * session version is not frozen by an explicit request. The built I2NP
 * Data message is inspected through the DatagramSession send observer,
 * so no routing path or socket is involved. The same fixture
 * pins the session send-queue lifetime: Stop() and destination
 * destruction must drop queued datagrams.
 *
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include <boost/asio.hpp>

#include "Datagram.h"
#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "I2NPProtocol.h"
#include "LeaseSet.h"
#include "Timestamp.h"
#include "Tunnel.h"

namespace i2p::datagram
{
struct DatagramQueueTestAccess
{
	static auto Pending (DatagramSession & session)
	{
		std::lock_guard lock (session.m_Mutex);
		return session.m_RequestingLS;
	}
	static void Refuse (DatagramSession & session, const std::shared_ptr<DatagramSession::LeaseWait> & wait)
	{
		session.HandleLeaseSetUpdated (wait, nullptr);
	}
	static void Complete (DatagramSession & session, const std::shared_ptr<DatagramSession::LeaseWait> & wait,
		const std::shared_ptr<data::LeaseSet> & reply)
	{
		session.HandleLeaseSetUpdated (wait, reply);
	}
	static void StartLookup (DatagramSession & session, const std::shared_ptr<DatagramSession::LeaseWait> & wait)
	{
		session.StartLookup (wait);
	}
	static void ExpireFirst (DatagramSession & session, DatagramDelivery::Clock::time_point deadline)
	{
		std::lock_guard lock (session.m_Mutex);
		assert (session.m_RequestingLS && session.m_SendQueue.size () == 2);
		const auto & first = session.m_SendQueue.front ().delivery;
		assert (first.deadline == deadline && first.garlic.tags == 32 && !first.garlic.bundleLeaseSet);
		assert (session.m_SendQueue.back ().delivery.IsDefault ());
		session.PruneExpiredLocked (deadline);
		assert (session.m_SendQueue.size () == 1 && session.m_SendQueue.front ().delivery.IsDefault ());
	}
};
}

namespace
{
struct FramedMessage
{
	uint16_t fromPort = 0;
	uint16_t toPort = 0;
	uint8_t protocol = 0;
	std::vector<uint8_t> content;
	size_t i2npLength = 0;
	bool valid = false;
};

// Decode one I2NP Data message built by
// DatagramDestination::CreateDataMessage for a destination created
// without compression: 4-byte length, then a stored gzip member whose
// MTIME/OS bytes carry the ports and protocol and whose stored block
// starts at offset 15.
FramedMessage Decode (const i2p::I2NPMessage & msg)
{
	FramedMessage framed;
	framed.i2npLength = msg.GetLength ();
	if (msg.GetTypeID () != i2p::eI2NPData) return framed;
	const uint8_t * payload = msg.GetPayload ();
	const size_t len = msg.GetPayloadLength ();
	if (len < 4 + 23) return framed;
	const size_t dataLen = bufbe32toh (payload);
	if (dataLen != len - 4) return framed;
	const uint8_t * member = payload + 4;
	if (member[10] != 0x01) return framed; // stored block only
	framed.fromPort = bufbe16toh (member + 4);
	framed.toPort = bufbe16toh (member + 6);
	framed.protocol = member[9];
	const size_t contentLen = bufle16toh (member + 11);
	if (contentLen + 23 > dataLen) return framed;
	framed.content.assign (member + 15, member + 15 + contentLen);
	framed.valid = true;
	return framed;
}

struct Fixture
{
	i2p::data::PrivateKeys keys;
	std::shared_ptr<i2p::client::ClientDestination> owner;
	std::shared_ptr<i2p::datagram::DatagramDestination> destination;
	i2p::data::IdentHash remote;
	std::shared_ptr<i2p::datagram::DatagramSession> session;
	std::vector<FramedMessage> sent;
};

Fixture MakeFixture ()
{
	static boost::asio::io_context service;
	Fixture fixture;
	fixture.keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	fixture.owner = std::make_shared<i2p::client::ClientDestination> (service, fixture.keys, false);
	// The destination is created for Datagram1, exactly like the UDP
	// tunnel
	// and the torrent code do.
	fixture.destination
		= std::make_shared<i2p::datagram::DatagramDestination> (fixture.owner, false, i2p::datagram::eDatagramV1);
	auto remoteKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	fixture.remote = remoteKeys.GetPublic ()->GetIdentHash ();
	fixture.session = fixture.destination->GetSession (fixture.remote);
	return fixture;
}

void Observe (Fixture & fixture)
{
	// Capture the fixture that outlives this call; the observer is removed
	// before the fixture is released.
	fixture.session->SetSendObserverForTesting (
		[&fixture] (const i2p::I2NPMessage & msg) { fixture.sent.push_back (Decode (msg)); });
}

void TestExactOptions ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	Observe (fixture);
	for (auto version : { eDatagramV2, eDatagramV3 })
	{
		const bool signedFrame = version == eDatagramV2;
		const size_t header = (signedFrame ? fixture.keys.GetPublic ()->GetFullLen () : 32) + 2;
		const auto capacity = signedFrame ? DATAGRAM2_OPTIONS_CAPACITY : DATAGRAM3_OPTIONS_CAPACITY;
		i2p::util::Mapping options;
		auto send = [&]
		{
			return fixture.destination->SendDatagram (fixture.session, nullptr, 0, 1, 2, &options, version);
		};
		fixture.sent.clear ();
		assert (send ());
		assert (fixture.sent.size () == 1 && fixture.sent.back ().valid);
		assert (fixture.sent.back ().content.at (header - 1) == (signedFrame ? 2 : 3));
		if (signedFrame) assert (options.Insert ("a", std::string (251, 'A')));
		assert (options.Insert ("b", std::string (249, 'B')));
		assert (options.EncodedSize () == capacity);
		assert (send ());
		assert (fixture.sent.size () == 2 && fixture.sent.back ().valid);
		const auto & content = fixture.sent.back ().content;
		assert (content.at (header - 1) == (signedFrame ? 0x12 : 0x13));
		auto offset = header;
		i2p::util::Mapping decoded;
		assert (ParseDatagramOptions (decoded, content.data (), content.size (), offset));
		assert (offset == header + capacity && decoded.GetOptions () == options.GetOptions ());
		auto rejected = GetDatagramOptionRejections ();
		assert (options.Insert ("c", "extra"));
		assert (!send ());
		assert (fixture.sent.size () == 2 && GetDatagramOptionRejections () == rejected + 1);
	}
	fixture.session->SetSendObserverForTesting ({ });
}

void TestDatagram1RejectsOptions ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	Observe (fixture);
	i2p::util::Mapping options { { "a", "b" } };
	const auto rejected = GetDatagramOptionRejections ();
	assert (!fixture.destination->SendDatagram (fixture.session, nullptr, 0, 1, 2, &options, eDatagramV1));
	assert (fixture.sent.empty ());
	assert (GetDatagramOptionRejections () == rejected + 1);

	i2p::util::Mapping empty;
	assert (fixture.destination->SendDatagram (fixture.session, nullptr, 0, 1, 2, &empty, eDatagramV1));
	assert (fixture.sent.size () == 1 && fixture.sent.back ().valid);
	assert (fixture.sent.back ().content.size ()
		== fixture.keys.GetPublic ()->GetFullLen () + fixture.keys.GetSignatureLen ());
	fixture.session->SetSendObserverForTesting ({ });
}

void TestInflatedLimit ()
{
	using namespace i2p::datagram;
	assert (MAX_DATAGRAM_SIZE == DATAGRAM_MAX_WIRE_SIZE);
	assert (DATAGRAM_MAX_WIRE_SIZE == 61 * 1024);
	auto fixture = MakeFixture ();
	Observe (fixture);
	std::vector<uint8_t> bytes (DATAGRAM_MAX_WIRE_SIZE + 1, 0xab);
	const auto identity = fixture.keys.GetPublic ()->GetFullLen ();
	auto offline = fixture.keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, UINT32_MAX);
	assert (offline.IsOfflineSignature ());
	assert (!DatagramPayloadLimit (eDatagramV1, offline, identity));
	assert (DatagramPayloadLimit (eDatagramV2, offline, identity)
		== DATAGRAM_MAX_WIRE_SIZE - identity - 2 - offline.GetSignatureLen () - offline.GetOfflineSignature ().size ());
	assert (!DatagramPayloadLimit (eDatagramV2, fixture.keys, SIZE_MAX));
	assert (!DatagramPayloadLimit (eDatagramV3, fixture.keys, identity, SIZE_MAX));
	i2p::util::Mapping options { { "a", "b" } };
	const auto signature = fixture.keys.GetSignatureLen ();
	assert (
		DatagramPayloadLimit (eDatagramV1, fixture.keys, identity) == DATAGRAM_MAX_WIRE_SIZE - identity - signature);
	assert (DatagramPayloadLimit (eDatagramV2, fixture.keys, identity)
		== DATAGRAM_MAX_WIRE_SIZE - identity - 2 - signature);
	assert (DatagramPayloadLimit (eDatagramV2, fixture.keys, identity, 8)
		== DATAGRAM_MAX_WIRE_SIZE - identity - 2 - 8 - signature);
	assert (DatagramPayloadLimit (eDatagramV3, fixture.keys, identity) == DATAGRAM_MAX_WIRE_SIZE - 32 - 2);
	assert (DatagramPayloadLimit (eDatagramV3, fixture.keys, identity, 8) == DATAGRAM_MAX_WIRE_SIZE - 32 - 2 - 8);
	for (auto version : { eDatagramV1, eDatagramV2, eDatagramV3 })
	{
		auto map = version == eDatagramV1 ? nullptr : &options;
		auto limit = DatagramPayloadLimit (version, fixture.keys, identity, map ? 8 : 0);
		assert (limit && *limit > size_t (32 * 1024) && *limit < DATAGRAM_MAX_WIRE_SIZE);
		// The 33-61 KiB payload range is accepted when the complete
		// encoded frame fits the Java 61 KiB wire ceiling.
		fixture.sent.clear ();
		assert (fixture.destination->SendDatagram (
			fixture.session, bytes.data (), size_t (33 * 1024), 1, 2, map, version));
		assert (fixture.sent.size () == 1 && fixture.sent.back ().valid);
		assert (fixture.sent.back ().content.size () > size_t (33 * 1024));
		assert (fixture.sent.back ().content.size () <= DATAGRAM_MAX_WIRE_SIZE);
		assert (fixture.sent.back ().i2npLength <= i2p::I2NP_MAX_MESSAGE_SIZE);
		fixture.sent.clear ();
		for (auto size : { *limit - 1, *limit, *limit + 1 })
			assert (fixture.destination->SendDatagram (fixture.session, bytes.data (), size, 1, 2, map, version)
				== (size <= *limit));
		assert (fixture.sent.size () == 2);
		assert (fixture.sent[0].content.size () == DATAGRAM_MAX_WIRE_SIZE - 1);
		assert (fixture.sent[1].content.size () == DATAGRAM_MAX_WIRE_SIZE);
		assert (fixture.sent[1].i2npLength <= i2p::I2NP_MAX_MESSAGE_SIZE);
	}
	fixture.sent.clear ();
	for (auto size : { DATAGRAM_MAX_WIRE_SIZE - 1, DATAGRAM_MAX_WIRE_SIZE, DATAGRAM_MAX_WIRE_SIZE + 1 })
		assert (fixture.destination->SendRawDatagram (
			fixture.session, bytes.data (), size, 1, 2, DATAGRAM_RAW_PROTOCOL) == (size <= DATAGRAM_MAX_WIRE_SIZE));
	assert (fixture.sent.size () == 2 && fixture.sent.back ().content.size () == DATAGRAM_MAX_WIRE_SIZE);
	assert (fixture.sent.back ().i2npLength <= i2p::I2NP_MAX_MESSAGE_SIZE);
	fixture.session->SetSendObserverForTesting (nullptr);
}

void TestPerSendVersion ()
{
	auto fixture = MakeFixture ();
	Observe (fixture);
	assert (fixture.session);
	assert (fixture.session->GetVersion () == i2p::datagram::eDatagramV1);

	const std::vector<uint8_t> payload { 0x01, 0x02, 0x03, 0x04, 0x05 };
	const auto remote = fixture.remote;
	const auto * identityHash = fixture.keys.GetPublic ()->GetIdentHash ().data ();

	// A DATAGRAM3 SAM subsession must send Datagram3 framing even though
	// the shared destination was created for Datagram1.
	assert (fixture.destination->SendDatagramTo (
		payload.data (), payload.size (), remote, 111, 222, i2p::datagram::eDatagramV3));
	assert (fixture.sent.size () == 1);
	assert (fixture.sent[0].valid);
	assert (fixture.sent[0].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM3);
	assert (fixture.sent[0].fromPort == 111 && fixture.sent[0].toPort == 222);
	assert (fixture.sent[0].content.size () == 32 + 2 + payload.size ());
	assert (std::memcmp (fixture.sent[0].content.data (), identityHash, 32) == 0);
	assert (fixture.sent[0].content[32] == 0x00 && fixture.sent[0].content[33] == 0x03);
	assert (std::memcmp (fixture.sent[0].content.data () + 34, payload.data (), payload.size ()) == 0);
	// An explicit request must not change the session's version.
	assert (fixture.session->GetVersion () == i2p::datagram::eDatagramV1);

	// eDatagramDefault keeps the session's version (Datagram1 here):
	// identity || signature || payload.
	assert (fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote, 7, 8));
	assert (fixture.sent.size () == 2);
	const size_t identityLen = fixture.keys.GetPublic ()->GetFullLen ();
	const size_t signatureLen = fixture.keys.GetSignatureLen ();
	std::vector<uint8_t> identityBuffer (identityLen);
	const auto identityBufferLen = fixture.keys.GetPublic ()->ToBuffer (identityBuffer.data (), identityBuffer.size ());
	assert (identityBufferLen == identityLen);
	assert (fixture.sent[1].valid);
	assert (fixture.sent[1].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM);
	assert (fixture.sent[1].fromPort == 7 && fixture.sent[1].toPort == 8);
	assert (fixture.sent[1].content.size () == identityLen + signatureLen + payload.size ());
	assert (std::memcmp (fixture.sent[1].content.data (), identityBuffer.data (), identityLen) == 0);
	assert (std::memcmp (fixture.sent[1].content.data () + identityLen + signatureLen, payload.data (), payload.size ())
		== 0);
	// The published signature is not the signer's all-zero failure value.
	bool nonZeroSignature = false;
	for (size_t i = 0; i < signatureLen; ++i)
		nonZeroSignature = nonZeroSignature || fixture.sent[1].content[identityLen + i] != 0;
	assert (nonZeroSignature);

	// An explicit Datagram2 request wins over the V1 default.
	assert (fixture.destination->SendDatagramTo (
		payload.data (), payload.size (), remote, 0, 0, i2p::datagram::eDatagramV2));
	assert (fixture.sent.size () == 3);
	assert (fixture.sent[2].valid);
	assert (fixture.sent[2].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM2);
	assert (fixture.sent[2].content.size () == identityLen + 2 + payload.size () + signatureLen);
	assert (fixture.sent[2].content[identityLen] == 0x00 && fixture.sent[2].content[identityLen + 1] == 0x02);
	assert (std::memcmp (fixture.sent[2].content.data () + identityLen + 2, payload.data (), payload.size ()) == 0);

	// A later default send is Datagram1 again: the request is per message.
	assert (fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote));
	assert (fixture.sent.size () == 4);
	assert (fixture.sent[3].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM);

	fixture.session->SetSendObserverForTesting (nullptr);
}

void TestEmptyAndMissingPayload ()
{
	auto fixture = MakeFixture ();
	Observe (fixture);
	for (auto version : { i2p::datagram::eDatagramV1, i2p::datagram::eDatagramV2, i2p::datagram::eDatagramV3 })
	{
		const auto before = fixture.sent.size ();
		assert (!fixture.destination->SendDatagram (fixture.session, nullptr, 1, 0, 0, nullptr, version));
		assert (!fixture.destination->SendDatagramTo (nullptr, 1, fixture.remote, 0, 0, version));
		assert (fixture.sent.size () == before);
		assert (fixture.destination->SendDatagramTo (nullptr, 0, fixture.remote, 0, 0, version));
		assert (fixture.sent.size () == before + 1 && fixture.sent.back ().valid);
		assert (!fixture.sent.back ().content.empty ()); // signed/framed empty payload
	}
	const auto before = fixture.sent.size ();
	assert (!fixture.destination->SendRawDatagram (fixture.session, nullptr, 1, 0, 0));
	assert (!fixture.destination->SendRawDatagramTo (nullptr, 1, fixture.remote));
	assert (fixture.sent.size () == before);
	assert (fixture.destination->SendRawDatagramTo (nullptr, 0, fixture.remote));
	assert (fixture.sent.size () == before + 1 && fixture.sent.back ().valid);
	assert (fixture.sent.back ().content.empty ());
	fixture.session->SetSendObserverForTesting (nullptr);
}

void TestSessionVersionSwitch ()
{
	auto fixture = MakeFixture ();
	Observe (fixture);
	const std::vector<uint8_t> payload { 0x2a };
	const auto remote = fixture.remote;

	fixture.session->SetVersion (i2p::datagram::eDatagramV3);
	assert (fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote));
	assert (fixture.sent.size () == 1);
	assert (fixture.sent[0].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM3);

	// An explicit Datagram1 request overrides the session's V3 version.
	assert (fixture.destination->SendDatagramTo (
		payload.data (), payload.size (), remote, 0, 0, i2p::datagram::eDatagramV1));
	assert (fixture.sent.size () == 2);
	assert (fixture.sent[1].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM);

	fixture.session->SetSendObserverForTesting (nullptr);
}

void TestDeliveryQueue ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	DatagramDelivery tracked;
	assert (tracked.IsDefault () && !tracked.Expired ());
	tracked.garlic.deliveryToken = 7;
	assert (!tracked.IsDefault ());
	tracked.garlic.deliveryToken = 0;
	tracked.garlic.deliveryTimeoutMilliseconds = 1;
	assert (!tracked.IsDefault ());
	const auto deadline = DatagramDelivery::Clock::now () + std::chrono::minutes (1);
	const uint8_t byte = 0x41;
	const DatagramDelivery expired { DatagramDelivery::Clock::now () };
	assert (!fixture.session->SendMsg (nullptr));
	assert (!fixture.destination->SendRawDatagramTo (&byte, 1, fixture.remote, 0, 0, DATAGRAM_RAW_PROTOCOL, expired));
	assert (!fixture.destination->SendDatagramTo (&byte, 1, fixture.remote, 0, 0, eDatagramV2, expired));
	assert (!fixture.session->GetSendQueueSizeForTesting ());
	for (const bool release : { false, true })
	{
		DatagramDelivery delivery;
		auto owner = std::make_shared<std::atomic<bool>> (false);
		delivery.cancellation = owner;
		assert (!delivery.IsDefault () && !delivery.Expired ());
		assert (fixture.destination->SendRawDatagramTo (&byte, 1, fixture.remote, 0, 0, DATAGRAM_RAW_PROTOCOL, delivery));
		const auto pending = DatagramQueueTestAccess::Pending (*fixture.session);
		assert (pending && fixture.session->GetSendQueueSizeForTesting () == 1);
		if (release)
			owner.reset ();
		else
			owner->store (true, std::memory_order_release);
		assert (delivery.Expired () && !delivery.IsDefault ());
		assert (!fixture.destination->SendDatagramTo (&byte, 1, fixture.remote, 0, 0, eDatagramV3, delivery));
		// Revocation before the posted initiation must suppress
		// the lookup itself as well as the eventual tunnel send.
		DatagramQueueTestAccess::StartLookup (*fixture.session, pending);
		assert (!DatagramQueueTestAccess::Pending (*fixture.session));
		assert (!fixture.session->GetSendQueueSizeForTesting () && !fixture.session->GetNumDroppedNoPath ());
	}
	assert (fixture.destination->SendRawDatagramTo (
		&byte, 1, fixture.remote, 0, 0, DATAGRAM_RAW_PROTOCOL, { deadline, { 32, 20, false } }));
	assert (fixture.destination->SendDatagramTo (&byte, 1, fixture.remote, 0, 0, eDatagramV3));
	DatagramQueueTestAccess::ExpireFirst (*fixture.session, deadline);
	assert (!fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> (), { DatagramDelivery::Clock::now () }));
	assert (fixture.session->GetSendQueueSizeForTesting () == 1);
	for (size_t i = 1; i < DATAGRAM_SEND_QUEUE_MAX_SIZE; ++i)
		assert (fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (!fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (!fixture.destination->SendDatagramTo (&byte, 1, fixture.remote));
	assert (fixture.session->GetSendQueueSizeForTesting () == DATAGRAM_SEND_QUEUE_MAX_SIZE);
	fixture.session->Stop ();
}

void TestLargeQueueAccounting ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	std::vector<uint8_t> payload (DATAGRAM_MAX_WIRE_SIZE, 0x5a);
	for (size_t i = 0; i < DATAGRAM_SEND_QUEUE_MAX_SIZE + 2; ++i)
		assert (fixture.destination->SendRawDatagramTo (payload.data (), payload.size (), fixture.remote)
			== (i < DATAGRAM_SEND_QUEUE_MAX_SIZE));
	assert (fixture.session->GetSendQueueSizeForTesting () == DATAGRAM_SEND_QUEUE_MAX_SIZE);
	fixture.session->Stop ();
	assert (fixture.session->GetSendQueueSizeForTesting () == 0);
}

void TestStopClearsSendQueue ()
{
	auto fixture = MakeFixture ();
	// No send observer is installed, so SendMsg appends to the bounded
	// session queue. This fixture has no cached LeaseSet and no routing
	// path, so the immediate flush defers instead of dropping the message.
	assert (fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (fixture.session->GetSendQueueSizeForTesting () == 1);

	// Stop() releases queued datagrams so an expired or stopped session
	// cannot keep payloads alive; the handle itself stays usable.
	fixture.session->Stop ();
	assert (fixture.session->GetSendQueueSizeForTesting () == 0);

	// Destroying the destination stops every session it still owns, so a
	// session retained by a callback or SAM socket cannot keep datagrams
	// queued after the owner is gone.
	auto session = fixture.destination->GetSession (fixture.remote);
	assert (session);
	assert (session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (session->GetSendQueueSizeForTesting () == 1);
	fixture.destination.reset ();
	assert (session->GetSendQueueSizeForTesting () == 0);
	assert (!session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
}

void TestLookupRetirement ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	auto & session = *fixture.session;
	DatagramDelivery probe;
	auto cancellation = std::make_shared<std::atomic<bool>> (false);
	probe.cancellation = cancellation;
	session.RequestUpdatedLeaseSet (probe);
	auto stale = DatagramQueueTestAccess::Pending (session);
	assert (stale && stale->explicitRefresh);
	cancellation->store (true);
	DatagramQueueTestAccess::StartLookup (session, stale);
	assert (!DatagramQueueTestAccess::Pending (session));
	session.RequestUpdatedLeaseSet (probe);
	assert (!DatagramQueueTestAccess::Pending (session));
	assert (session.SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	auto first = DatagramQueueTestAccess::Pending (session);
	assert (first && !first->explicitRefresh);
	session.RequestUpdatedLeaseSet ();
	assert (first == DatagramQueueTestAccess::Pending (session) && first->explicitRefresh);
	session.Stop ();
	assert (!DatagramQueueTestAccess::Pending (session));
	assert (session.SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	session.FlushSendQueue ();
	const auto current = DatagramQueueTestAccess::Pending (session);
	assert (current && current != first);
	DatagramQueueTestAccess::Refuse (session, first);
	assert (session.GetSendQueueSizeForTesting () == 1 && current == DatagramQueueTestAccess::Pending (session));
	DatagramQueueTestAccess::Refuse (session, current);
	assert (session.GetSendQueueSizeForTesting () == 0 && !DatagramQueueTestAccess::Pending (session));
	const auto dropped = session.GetNumDroppedNoPath ();
	assert (dropped == 1);
	DatagramQueueTestAccess::Refuse (session, current);
	assert (session.GetNumDroppedNoPath () == dropped);
	fixture.destination.reset ();
	assert (!session.SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	session.RequestUpdatedLeaseSet ();
	assert (!DatagramQueueTestAccess::Pending (session) && !session.GetSendQueueSizeForTesting ());
}

void TestRevokedLookupReply ()
{
	using namespace i2p::datagram;
	using namespace i2p::data;
	auto remote = MakeFixture ();
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	key->pub.assign (32, 0x44);
	auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	tunnel->SetCreationTime (now);
	LocalLeaseSet2 record (NETDB_STORE_TYPE_STANDARD_LEASESET2, remote.keys, { key }, { tunnel }, true, now);
	auto reply = std::make_shared<LeaseSet2> (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, record.GetBuffer (), record.GetBufferLen ());
	assert (!reply->IsExpired ());
	for (const bool independent : { false, true })
	{
		auto local = MakeFixture ();
		auto session = local.destination->GetSession (reply->GetIdentHash ());
		assert (session);
		session->Ack ();
		assert (!DatagramQueueTestAccess::Pending (*session));
		auto owner = std::make_shared<std::atomic<bool>> (false);
		DatagramDelivery delivery;
		delivery.cancellation = owner;
		assert (session->SendMsg (std::make_shared<i2p::I2NPMessage> (), delivery));
		auto wait = DatagramQueueTestAccess::Pending (*session);
		assert (wait);
		session->RequestUpdatedLeaseSet (delivery);
		if (independent) session->RequestUpdatedLeaseSet ();
		owner.reset ();
		// Revocation after submission also retires the probe. An
		// independent request can still consume the same reply.
		DatagramQueueTestAccess::Complete (*session, wait, reply);
		assert (!DatagramQueueTestAccess::Pending (*session) && !session->GetSendQueueSizeForTesting ());
		assert (!session->GetNumDroppedNoPath ());
		assert (session->GetRemoteLeaseSet () == (independent ? reply : nullptr));
	}
}

void TestStoppedLookup ()
{
	using namespace i2p::datagram;
	boost::asio::io_context stopped;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto local = std::make_shared<i2p::client::ClientDestination> (stopped, keys, false);
	i2p::data::IdentHash remote;
	remote.Fill (0x51);
	auto session = std::make_shared<DatagramSession> (local, remote);
	stopped.stop ();
	// A refused lookup completes synchronously on a stopped context.
	// No callback should try to reacquire the session's send lock.
	session->RequestUpdatedLeaseSet ();
	session->SendMsg (std::make_shared<i2p::I2NPMessage> ());
	session->FlushSendQueue ();
	assert (!DatagramQueueTestAccess::Pending (*session));
	assert (!session->GetSendQueueSizeForTesting () && session->GetNumDroppedNoPath () == 1);
}

void TestFirstSenderAndRetainedDestination ()
{
	using namespace i2p::datagram;
	auto sender = MakeFixture ();
	auto recipient = MakeFixture ();
	const auto peer = sender.owner->GetIdentHash ();
	auto outbound = sender.destination->GetSession (recipient.owner->GetIdentHash ());
	auto other = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (recipient.owner.get (), false);
	other->SetDestination (recipient.remote);
	unsigned identities = 0, hashes = 0;
	auto identityReceiver = recipient.destination->SetReceiver (
		[&] (const auto & identity, auto, auto, const auto *, auto, const auto *)
		{
			assert (identity.GetIdentHash () == peer);
			++identities;
		});
	auto hashReceiver = recipient.destination->SetHashReceiver (
		[&] (const auto & hash, auto, auto, const auto *, auto, const auto *)
		{
			assert (hash == peer);
			++hashes;
		});
	bool mismatch = false;
	outbound->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg)
		{
			const auto frame = Decode (msg);
			assert (frame.valid);
			recipient.destination->HandleDataMessagePayload (frame.fromPort, frame.toPort, msg.GetPayload () + 4,
				msg.GetPayloadLength () - 4, frame.protocol, mismatch ? other.get () : nullptr);
		});
	const uint8_t payload = 0x55;
	assert (!recipient.destination->SendDatagram (outbound, &payload, 1, 21, 22));
	assert (!recipient.destination->SendRawDatagram (outbound, &payload, 1, 21, 22));
	auto deliver = [&] (DatagramVersion version)
	{
		assert (sender.destination->SendDatagram (outbound, &payload, 1, 21, 22, nullptr, version));
	};
	deliver (eDatagramV3);
	assert (!recipient.destination->FindSession (peer));
	assert (hashes == 1 && !identities && !recipient.destination->GetInfoForRemote (peer));
	mismatch = true;
	for (auto version : { eDatagramV1, eDatagramV2, eDatagramV3 }) deliver (version);
	assert (hashes == 1 && !identities && !recipient.destination->GetInfoForRemote (peer));
	mismatch = false;
	deliver (eDatagramV2);
	auto reply = recipient.destination->FindSession (peer);
	assert (identities == 1 && reply && reply->GetVersion () == eDatagramV2);
	assert (!DatagramQueueTestAccess::Pending (*reply));
	deliver (eDatagramV1);
	assert (identities == 2 && reply->GetVersion () == eDatagramV2);

	recipient.owner->SetIsIdling (true);
	assert (recipient.destination->GetSession (peer) == reply && reply->GetVersion () == eDatagramV2);
	assert (!reply->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (!reply->GetSendQueueSizeForTesting ());
	recipient.owner->SetIsIdling (false);
	assert (reply->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	auto wait = DatagramQueueTestAccess::Pending (*reply);
	assert (wait && reply->GetSendQueueSizeForTesting () == 1);
	recipient.destination->Stop ();
	recipient.destination->Stop ();
	DatagramQueueTestAccess::Refuse (*reply, wait);
	assert (!reply->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
	assert (!recipient.destination->SendDatagram (reply, &payload, 1, 22, 21));
	assert (!recipient.destination->SendRawDatagram (reply, &payload, 1, 22, 21));
	assert (!recipient.destination->SendDatagramTo (&payload, 1, peer));
	assert (!recipient.destination->SendRawDatagramTo (&payload, 1, peer));
	assert (!DatagramQueueTestAccess::Pending (*reply) && !reply->GetSendQueueSizeForTesting ());
	assert (!recipient.destination->GetSession (peer));
	deliver (eDatagramV2);
	deliver (eDatagramV3);
	assert (identities == 2 && hashes == 1);
	outbound->SetSendObserverForTesting (nullptr);
	assert (identityReceiver.Reset () && hashReceiver.Reset ());
}

void TestRawPeerRegistration ()
{
	using namespace i2p::datagram;
	auto sender = MakeFixture ();
	auto recipient = MakeFixture ();
	const auto peer = sender.owner->GetIdentHash ();
	auto ratchet = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (recipient.owner.get (), false);
	i2p::garlic::ECIESX25519AEADRatchetSession * from = nullptr;
	auto outbound = sender.destination->GetSession (recipient.owner->GetIdentHash ());
	outbound->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg)
		{
			const auto frame = Decode (msg);
			assert (frame.valid);
			recipient.destination->HandleDataMessagePayload (frame.fromPort, frame.toPort, msg.GetPayload () + 4,
				msg.GetPayloadLength () - 4, frame.protocol, from);
		});
	// Deliberately put a different hash in the payload. It has no
	// authority to create a sender association or an outbound session.
	auto deliver = [&] (uint16_t port, uint8_t protocol)
	{
		assert (sender.destination->SendRawDatagram (
			outbound, recipient.remote.data (), recipient.remote.len, 21, port, protocol));
	};
	unsigned known = 0, unknown = 0, legacy = 0;
	auto identity = [] (const auto &, auto, auto, const auto *, auto, const auto *) { assert (false); };
	auto raw = [&] (uint8_t, uint16_t, uint16_t, const uint8_t *, size_t) { ++legacy; };
	std::vector<uint8_t> protocols;
	auto registrations = recipient.destination->ClaimTunnelReceiversWithPeer (
		[&] (const i2p::data::IdentityEx & source, uint8_t protocol, uint16_t src, uint16_t dst, const uint8_t * buf,
			size_t len, const auto *)
		{
			assert (source.GetIdentHash () == peer && src == 21 && dst == 22);
			assert (len == 1 && *buf == 0x37);
			protocols.push_back (protocol);
		},
		[&] (const i2p::data::IdentHash * source, uint8_t protocol, uint16_t src, uint16_t dst, const uint8_t * buf,
			size_t len)
		{
			assert (src == 21 && dst == 22 && (protocol == DATAGRAM_RAW_PROTOCOL || protocol == 33));
			assert (len == recipient.remote.len && i2p::data::IdentHash (buf) == recipient.remote);
			if (source)
			{
				assert (*source == peer);
				++known;
			}
			else
				++unknown;
		}, 22);
	assert (registrations.first && registrations.second);
	bool refused = false;
	try
	{
		recipient.destination->ClaimTunnelReceivers (identity, raw, 22);
	}
	catch (const std::logic_error &)
	{
		refused = true;
	}
	assert (refused);
	deliver (23, DATAGRAM_RAW_PROTOCOL);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	from = ratchet.get ();
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	ratchet->SetDestination (peer);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	deliver (22, 33);
	assert (unknown == 2 && known == 2 && !legacy);
	assert (!recipient.destination->FindSession (peer));
	from = nullptr;
	const uint8_t payload = 0x37;
	for (auto version : { eDatagramV2, eDatagramV1 })
		assert (sender.destination->SendDatagram (outbound, &payload, 1, 21, 22, nullptr, version));
	assert (protocols.size () == 2 && protocols[0] == i2p::client::PROTOCOL_TYPE_DATAGRAM2
		&& protocols[1] == i2p::client::PROTOCOL_TYPE_DATAGRAM);

	auto hash = [] (const auto &, auto, auto, const auto *, auto, const auto *) { assert (false); };
	assert (!recipient.destination->SetReceiver (identity, 22));
	assert (!recipient.destination->SetReceiver (identity, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM));
	assert (!recipient.destination->SetReceiver (identity, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM2));
	assert (!recipient.destination->SetRawReceiver (raw, 22));
	assert (!recipient.destination->SetRawReceiver (raw, 22, DATAGRAM_RAW_PROTOCOL));
	assert (!recipient.destination->SetHashReceiver (hash, 22));
	assert (!recipient.destination->SetHashReceiver (hash, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM3));
	auto elsewhere = recipient.destination->SetRawReceiver (raw, 23, DATAGRAM_RAW_PROTOCOL);
	assert (elsewhere && elsewhere.Reset ());
	unsigned hashes = 0;
	auto wildcard = recipient.destination->SetHashReceiver (
		[&] (const auto &, auto, auto, const auto *, auto, const auto *) { ++hashes; }, 0,
		i2p::client::PROTOCOL_TYPE_DATAGRAM3);
	assert (wildcard);
	assert (sender.destination->SendDatagram (outbound, &payload, 1, 21, 22, nullptr, eDatagramV3));
	assert (!hashes && protocols.size () == 2);
	assert (sender.destination->SendDatagram (outbound, &payload, 1, 21, 23, nullptr, eDatagramV3));
	assert (hashes == 1 && wildcard.Reset ());
	assert (registrations.first.Reset ());
	assert (!recipient.destination->SetReceiver (identity, 22));
	assert (!recipient.destination->SetHashReceiver (hash, 22));
	assert (registrations.second.Reset ());
	auto replacement = recipient.destination->SetRawReceiver (raw, 22);
	assert (replacement);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	assert (legacy == 1 && known == 2);
	assert (replacement.Reset ());
	auto checkConflict = [&] (DatagramDestination::ReceiverRegistration existing)
	{
		assert (existing);
		bool conflict = false;
		try
		{
			recipient.destination->ClaimTunnelReceivers (identity, raw, 22);
		}
		catch (const std::logic_error &)
		{
			conflict = true;
		}
		assert (conflict && existing.Reset ());
	};
	checkConflict (recipient.destination->SetReceiver (identity, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM));
	checkConflict (recipient.destination->SetRawReceiver (raw, 22, DATAGRAM_RAW_PROTOCOL));
	checkConflict (recipient.destination->SetReceiver (identity, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM2));
	checkConflict (recipient.destination->SetHashReceiver (hash, 22, i2p::client::PROTOCOL_TYPE_DATAGRAM3));
	auto older = recipient.destination->ClaimTunnelReceivers (identity, raw, 22);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	assert (legacy == 2 && older.second.Reset ());
	assert (!recipient.destination->SetRawReceiver (raw, 22));
	assert (older.first.Reset ());
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	assert (legacy == 2 && unknown == 2 && known == 2);
	// A protocol wildcard for one SAM listen port must never
	// become a destination-wide fallback or replace another owner.
	auto scoped = recipient.destination->ClaimRawReceiver (raw, 22, 0);
	assert (scoped && !recipient.destination->ClaimRawReceiver (raw, 22, 0));
	assert (!recipient.destination->SetRawReceiver (raw, 22, 0));
	deliver (23, DATAGRAM_RAW_PROTOCOL);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	assert (legacy == 3);
	auto specific = recipient.destination->ClaimRawReceiver (
		[&] (auto...) { ++known; }, 22, 33);
	assert (specific);
	deliver (22, 33);
	assert (legacy == 3 && known == 3);
	assert (specific.Reset () && scoped.Reset ());
	const auto v1 = i2p::client::PROTOCOL_TYPE_DATAGRAM;
	const auto v3 = i2p::client::PROTOCOL_TYPE_DATAGRAM3;
	auto signedListener = recipient.destination->ClaimReceiver (identity, 22, v1);
	auto hashListener = recipient.destination->ClaimHashReceiver (hash, 22, v3);
	assert (signedListener && hashListener);
	assert (!recipient.destination->SetReceiver (identity, 22, v1));
	assert (!recipient.destination->SetHashReceiver (hash, 22, v3));
	assert (!recipient.destination->ClaimReceiver (identity, 22, 0));
	assert (signedListener.Reset () && hashListener.Reset ());
	auto allVersions = recipient.destination->ClaimReceiver (identity, 22, 0);
	assert (allVersions && !recipient.destination->ClaimReceiver (identity, 22, v1));
	assert (!recipient.destination->SetReceiver (identity, 22, v1) && allVersions.Reset ());
	// The historical replaceable fallback can yield to an explicit
	// wildcard without losing its own port registration.
	auto local = recipient.destination->SetRawReceiver (raw, 22);
	auto global = recipient.destination->ClaimRawReceiver ([&] (auto...) { ++known; }, 0, 0);
	assert (local && global);
	deliver (22, DATAGRAM_RAW_PROTOCOL);
	deliver (23, DATAGRAM_RAW_PROTOCOL);
	assert (legacy == 4 && known == 4);
	assert (global.Reset () && local.Reset ());
	outbound->SetSendObserverForTesting (nullptr);
}

void TestVersionHelpers ()
{
	using namespace i2p::datagram;
	// An unset request keeps the session's version.
	assert (ResolveDatagramVersion (eDatagramDefault, eDatagramV1) == eDatagramV1);
	assert (ResolveDatagramVersion (eDatagramDefault, eDatagramV2) == eDatagramV2);
	assert (ResolveDatagramVersion (eDatagramDefault, eDatagramV3) == eDatagramV3);
	// An explicit request wins.
	assert (ResolveDatagramVersion (eDatagramV3, eDatagramV1) == eDatagramV3);
	assert (ResolveDatagramVersion (eDatagramV1, eDatagramV3) == eDatagramV1);

	assert (IsDatagramVersionSupported (eDatagramV1));
	assert (IsDatagramVersionSupported (eDatagramV2));
	assert (IsDatagramVersionSupported (eDatagramV3));
	assert (!IsDatagramVersionSupported (eDatagramDefault));
	assert (ParseDatagramVersion (1) == eDatagramV1);
	assert (ParseDatagramVersion (2) == eDatagramV2);
	assert (ParseDatagramVersion (3) == eDatagramV3);
	assert (!ParseDatagramVersion (0));
	assert (!ParseDatagramVersion (9));
}
}

int main ()
{
	TestInflatedLimit ();
	TestExactOptions ();
	TestDatagram1RejectsOptions ();
	TestPerSendVersion ();
	TestEmptyAndMissingPayload ();
	TestSessionVersionSwitch ();
	TestStopClearsSendQueue ();
	TestLookupRetirement ();
	TestRevokedLookupReply ();
	TestStoppedLookup ();
	TestFirstSenderAndRetainedDestination ();
	TestRawPeerRegistration ();
	TestLargeQueueAccounting ();
	TestDeliveryQueue ();
	TestVersionHelpers ();
	return 0;
}

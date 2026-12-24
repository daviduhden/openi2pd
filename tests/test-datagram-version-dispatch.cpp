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
 * so no routing path, LeaseSet or socket is involved. The same fixture
 * pins the session send-queue lifetime: Stop() and destination
 * destruction must drop queued datagrams.
 *
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <boost/asio.hpp>

#include "Datagram.h"
#include "Destination.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "I2NPProtocol.h"

namespace i2p::datagram
{
struct DatagramQueueTestAccess
{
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
			fixture.destination->SendDatagram (fixture.session, nullptr, 0, 1, 2, &options, version);
		};
		fixture.sent.clear ();
		send ();
		assert (fixture.sent.size () == 1 && fixture.sent.back ().valid);
		assert (fixture.sent.back ().content.at (header - 1) == (signedFrame ? 2 : 3));
		if (signedFrame) assert (options.Insert ("a", std::string (251, 'A')));
		assert (options.Insert ("b", std::string (249, 'B')));
		assert (options.EncodedSize () == capacity);
		send ();
		assert (fixture.sent.size () == 2 && fixture.sent.back ().valid);
		const auto & content = fixture.sent.back ().content;
		assert (content.at (header - 1) == (signedFrame ? 0x12 : 0x13));
		auto offset = header;
		i2p::util::Mapping decoded;
		assert (ParseDatagramOptions (decoded, content.data (), content.size (), offset));
		assert (offset == header + capacity && decoded.GetOptions () == options.GetOptions ());
		auto rejected = GetDatagramOptionRejections ();
		assert (options.Insert ("c", "extra"));
		send ();
		assert (fixture.sent.size () == 2 && GetDatagramOptionRejections () == rejected + 1);
	}
	fixture.session->SetSendObserverForTesting ({});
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
	assert (DatagramPayloadLimit (eDatagramV1, fixture.keys, identity)
		== DATAGRAM_MAX_WIRE_SIZE - identity - signature);
	assert (DatagramPayloadLimit (eDatagramV2, fixture.keys, identity)
		== DATAGRAM_MAX_WIRE_SIZE - identity - 2 - signature);
	assert (DatagramPayloadLimit (eDatagramV2, fixture.keys, identity, 8)
		== DATAGRAM_MAX_WIRE_SIZE - identity - 2 - 8 - signature);
	assert (DatagramPayloadLimit (eDatagramV3, fixture.keys, identity)
		== DATAGRAM_MAX_WIRE_SIZE - 32 - 2);
	assert (DatagramPayloadLimit (eDatagramV3, fixture.keys, identity, 8)
		== DATAGRAM_MAX_WIRE_SIZE - 32 - 2 - 8);
	for (auto version : { eDatagramV1, eDatagramV2, eDatagramV3 })
	{
		auto map = version == eDatagramV1 ? nullptr : &options;
		auto limit = DatagramPayloadLimit (version, fixture.keys, identity, map ? 8 : 0);
		assert (limit && *limit > size_t (32 * 1024) && *limit < DATAGRAM_MAX_WIRE_SIZE);
		// The 33-61 KiB payload range is accepted when the complete
		// encoded frame fits the Java 61 KiB wire ceiling.
		fixture.sent.clear ();
		fixture.destination->SendDatagram (
			fixture.session, bytes.data (), size_t (33 * 1024), 1, 2, map, version);
		assert (fixture.sent.size () == 1 && fixture.sent.back ().valid);
		assert (fixture.sent.back ().content.size () > size_t (33 * 1024));
		assert (fixture.sent.back ().content.size () <= DATAGRAM_MAX_WIRE_SIZE);
		assert (fixture.sent.back ().i2npLength <= i2p::I2NP_MAX_MESSAGE_SIZE);
		fixture.sent.clear ();
		for (auto size : { *limit - 1, *limit, *limit + 1 })
			fixture.destination->SendDatagram (fixture.session, bytes.data (), size, 1, 2, map, version);
		assert (fixture.sent.size () == 2);
		assert (fixture.sent[0].content.size () == DATAGRAM_MAX_WIRE_SIZE - 1);
		assert (fixture.sent[1].content.size () == DATAGRAM_MAX_WIRE_SIZE);
		assert (fixture.sent[1].i2npLength <= i2p::I2NP_MAX_MESSAGE_SIZE);
	}
	fixture.sent.clear ();
	for (auto size : { DATAGRAM_MAX_WIRE_SIZE - 1, DATAGRAM_MAX_WIRE_SIZE, DATAGRAM_MAX_WIRE_SIZE + 1 })
		fixture.destination->SendRawDatagram (fixture.session, bytes.data (), size, 1, 2, DATAGRAM_RAW_PROTOCOL);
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
	fixture.destination->SendDatagramTo (
		payload.data (), payload.size (), remote, 111, 222, i2p::datagram::eDatagramV3);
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
	fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote, 7, 8);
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
	fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote, 0, 0, i2p::datagram::eDatagramV2);
	assert (fixture.sent.size () == 3);
	assert (fixture.sent[2].valid);
	assert (fixture.sent[2].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM2);
	assert (fixture.sent[2].content.size () == identityLen + 2 + payload.size () + signatureLen);
	assert (fixture.sent[2].content[identityLen] == 0x00 && fixture.sent[2].content[identityLen + 1] == 0x02);
	assert (std::memcmp (fixture.sent[2].content.data () + identityLen + 2, payload.data (), payload.size ()) == 0);

	// A later default send is Datagram1 again: the request is per message.
	fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote);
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
		fixture.destination->SendDatagram (fixture.session, nullptr, 1, 0, 0, nullptr, version);
		fixture.destination->SendDatagramTo (nullptr, 1, fixture.remote, 0, 0, version);
		assert (fixture.sent.size () == before);
		fixture.destination->SendDatagramTo (nullptr, 0, fixture.remote, 0, 0, version);
		assert (fixture.sent.size () == before + 1 && fixture.sent.back ().valid);
		assert (!fixture.sent.back ().content.empty ()); // signed/framed empty payload
	}
	const auto before = fixture.sent.size ();
	fixture.destination->SendRawDatagram (fixture.session, nullptr, 1, 0, 0);
	fixture.destination->SendRawDatagramTo (nullptr, 1, fixture.remote);
	assert (fixture.sent.size () == before);
	fixture.destination->SendRawDatagramTo (nullptr, 0, fixture.remote);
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
	fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote);
	assert (fixture.sent.size () == 1);
	assert (fixture.sent[0].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM3);

	// An explicit Datagram1 request overrides the session's V3 version.
	fixture.destination->SendDatagramTo (payload.data (), payload.size (), remote, 0, 0, i2p::datagram::eDatagramV1);
	assert (fixture.sent.size () == 2);
	assert (fixture.sent[1].protocol == i2p::client::PROTOCOL_TYPE_DATAGRAM);

	fixture.session->SetSendObserverForTesting (nullptr);
}

void TestDeliveryQueue ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	const auto deadline = DatagramDelivery::Clock::now () + std::chrono::minutes (1);
	const uint8_t byte = 0x41;
	fixture.destination->SendRawDatagramTo (
		&byte, 1, fixture.remote, 0, 0, DATAGRAM_RAW_PROTOCOL, { deadline, { 32, 20, false } });
	fixture.destination->SendDatagramTo (&byte, 1, fixture.remote, 0, 0, eDatagramV3);
	DatagramQueueTestAccess::ExpireFirst (*fixture.session, deadline);
	fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> (), { DatagramDelivery::Clock::now () });
	assert (fixture.session->GetSendQueueSizeForTesting () == 1);
	for (size_t i = 0; i < DATAGRAM_SEND_QUEUE_MAX_SIZE; ++i)
		fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> ());
	assert (fixture.session->GetSendQueueSizeForTesting () == DATAGRAM_SEND_QUEUE_MAX_SIZE);
	fixture.session->Stop ();
}

void TestLargeQueueAccounting ()
{
	using namespace i2p::datagram;
	auto fixture = MakeFixture ();
	std::vector<uint8_t> payload (DATAGRAM_MAX_WIRE_SIZE, 0x5a);
	for (size_t i = 0; i < DATAGRAM_SEND_QUEUE_MAX_SIZE + 2; ++i)
		fixture.destination->SendRawDatagramTo (payload.data (), payload.size (), fixture.remote);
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
	fixture.session->SendMsg (std::make_shared<i2p::I2NPMessage> ());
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
	session->SendMsg (std::make_shared<i2p::I2NPMessage> ());
	assert (session->GetSendQueueSizeForTesting () == 1);
	fixture.destination.reset ();
	assert (session->GetSendQueueSizeForTesting () == 0);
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
	TestPerSendVersion ();
	TestEmptyAndMissingPayload ();
	TestSessionVersionSwitch ();
	TestStopClearsSendQueue ();
	TestLargeQueueAccounting ();
	TestDeliveryQueue ();
	TestVersionHelpers ();
	return 0;
}

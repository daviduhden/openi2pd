/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Pre-SYN packet ownership, admission and expiry authority. Fixtures
 * use an unstarted destination; no network or timer wait is required.
 */
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include <vector>
#include "Destination.h"
#include "Modern.h"
#include "Streaming.h"

namespace i2p::stream
{
struct StreamPacketOwnershipTestAccess
{
	static int32_t LastReceived (const Stream & stream) { return stream.m_LastReceivedSequenceNumber; }
	static size_t SavedPackets (const Stream & stream) { return stream.m_SavedPackets.size (); }
	static size_t SentPackets (const Stream & stream) { return stream.m_SentPackets.size (); }
	static uint32_t Sequence (const Stream & stream) { return stream.m_SequenceNumber; }
};

struct StreamingDestinationPacketTestAccess
{
	using Point = StreamingDestination::SavedPacketCheckpoint;
	struct InjectedFailure final : std::bad_alloc
	{
	};
	inline static Point selected = Point::Batch;
	inline static unsigned observed = 0;
	static void Fail (Point point)
	{
		if (point == selected)
		{
			++observed;
			throw InjectedFailure { };
		}
	}
	static std::unique_ptr<Packet> Make (StreamingDestination & destination, uint32_t seq = 0)
	{
		std::unique_ptr<Packet> packet (destination.NewPacket ());
		std::memset (packet->buf, 0, 23);
		packet->len = 23; // A complete fixed header and one payload byte.
		htobe32buf (packet->buf + 8, seq);
		htobe16buf (packet->buf + 18, PACKET_FLAG_NO_ACK);
		return packet;
	}
	static void CheckFailure (StreamingDestination & destination, Point point, bool existing)
	{
		constexpr uint32_t id = 17;
		destination.m_SavedPackets.clear ();
		if (existing) destination.SaveIncomingPacket (id, Make (destination));
		auto prior = existing ? destination.m_SavedPackets.at (id) : nullptr;
		selected = point;
		observed = 0;
		destination.m_SavedPacketCheckpointForTesting = &Fail;
		auto clear = i2p::modern::ScopeExit ([&] { destination.m_SavedPacketCheckpointForTesting = nullptr; });
		bool threw = false;
		try
		{
			destination.SaveIncomingPacket (id, Make (destination, 1));
		}
		catch (const InjectedFailure &)
		{
			threw = true;
		}
		assert (threw && observed == 1);
		const std::size_t expectedSaved = existing ? 1 : 0;
		assert (destination.m_SavedPackets.size () == expectedSaved);
		if (existing)
		{
			assert (destination.m_SavedPackets.at (id) == prior);
			assert (prior->packets.size () == 1);
		}
	}
	static void ConsumerFault (Stream::PacketCheckpoint point)
	{
		if (point == Stream::PacketCheckpoint::ReceivePublished)
		{
			++observed;
			throw InjectedFailure { };
		}
	}
	static void CheckDrain (StreamingDestination & destination, Stream & stream, bool fault)
	{
		constexpr uint32_t id = 19;
		destination.m_SavedPackets.clear ();
		destination.SaveIncomingPacket (id, Make (destination));
		destination.SaveIncomingPacket (id, Make (destination, 1));
		std::weak_ptr<StreamingDestination::SavedPacketBatch> old = destination.m_SavedPackets.at (id);
		stream.m_PacketCheckpointForTesting = fault ? &ConsumerFault : nullptr;
		auto clear = i2p::modern::ScopeExit ([&] { stream.m_PacketCheckpointForTesting = nullptr; });
		observed = 0;
		bool threw = false;
		try
		{
			destination.DrainSavedPackets (id, stream);
		}
		catch (const InjectedFailure &)
		{
			threw = true;
		}
		assert (threw == fault && observed == (fault ? 1u : 0u));
		assert (destination.m_SavedPackets.empty ());
		assert (old.expired ());
		const std::size_t expectedReceived = fault ? 1 : 2;
		assert (stream.m_ReceiveQueue.size () == expectedReceived);
	}
	static void CheckExpiry (StreamingDestination & destination)
	{
		constexpr uint32_t id = 23;
		destination.m_SavedPackets.clear ();
		destination.SaveIncomingPacket (id, Make (destination));
		auto previous = destination.m_SavedPackets.at (id);
		destination.m_SavedPackets.erase (id);
		destination.SaveIncomingPacket (id, Make (destination));
		auto successor = destination.m_SavedPackets.at (id);
		destination.ExpireSavedPackets (id, previous, { });
		assert (destination.m_SavedPackets.at (id) == successor);
		destination.ExpireSavedPackets (id, successor, boost::asio::error::operation_aborted);
		assert (destination.m_SavedPackets.at (id) == successor);
		destination.ExpireSavedPackets (id, successor, { });
		assert (destination.m_SavedPackets.empty ());
	}
	static void CheckBounds (StreamingDestination & destination)
	{
		destination.m_SavedPackets.clear ();
		for (size_t i = 0; i <= MAX_SAVED_PACKETS_PER_STREAM; ++i)
			destination.SaveIncomingPacket (29, Make (destination));
		assert (destination.m_SavedPackets.at (29)->packets.size () == MAX_SAVED_PACKETS_PER_STREAM);
		destination.m_SavedPackets.clear ();
		for (uint32_t i = 1; i <= MAX_SAVED_STREAM_IDS + 1; ++i) destination.SaveIncomingPacket (i, Make (destination));
		assert (destination.m_SavedPackets.size () == MAX_SAVED_STREAM_IDS);
		assert (!destination.m_SavedPackets.contains (MAX_SAVED_STREAM_IDS + 1));
		destination.StopInternal ();
		assert (destination.m_SavedPackets.empty ());
	}
	static void Save (StreamingDestination & destination) { destination.SaveIncomingPacket (31, Make (destination)); }
	static size_t SavedCount (const StreamingDestination & destination)
	{
		return destination.m_SavedPackets.size ();
	}
	static bool HasSaved (const StreamingDestination & destination, uint32_t receiveStreamID)
	{
		return destination.m_SavedPackets.contains (receiveStreamID);
	}
	static const StreamingDestination::SavedPacketBatch & SavedBatch (
		const StreamingDestination & destination, uint32_t receiveStreamID)
	{
		return *destination.m_SavedPackets.at (receiveStreamID);
	}
	static void ClearSaved (StreamingDestination & destination) { destination.m_SavedPackets.clear (); }
	static void Dispatch (StreamingDestination & destination, Packet * packet)
	{
		destination.HandleNextPacket (packet);
	}
	static std::shared_ptr<Stream> MakeIncoming (StreamingDestination & destination, uint32_t receiveStreamID)
	{
		return destination.CreateNewIncomingStream (receiveStreamID);
	}
};

Packet * MakeTestPacket (StreamingDestination & destination, uint32_t sendStreamID, uint32_t receiveStreamID,
	uint32_t seqn, uint16_t flags, size_t payloadSize = 0)
{
	assert (payloadSize <= MAX_PACKET_SIZE - 22);
	auto * packet = destination.NewPacket ();
	std::memset (packet->buf, 0, 22);
	htobe32buf (packet->buf, sendStreamID);
	htobe32buf (packet->buf + 4, receiveStreamID);
	htobe32buf (packet->buf + 8, seqn);
	htobe32buf (packet->buf + 12, 0);
	packet->buf[16] = 0; // NACK count
	packet->buf[17] = 0; // resend delay
	htobe16buf (packet->buf + 18, flags);
	htobe16buf (packet->buf + 20, 0); // option size
	if (payloadSize) std::memset (packet->buf + 22, 0x5a, payloadSize);
	packet->len = 22 + payloadSize;
	packet->offset = 0;
	packet->sendTime = 0;
	packet->resent = false;
	packet->from = nullptr;
	return packet;
}

Packet * MakeSignedSyn (StreamingDestination & destination, const i2p::data::PrivateKeys & keys,
	uint32_t receiveStreamID, uint32_t seqn)
{
	auto * packet = MakeTestPacket (destination, 0, receiveStreamID, seqn, PACKET_FLAG_SYNCHRONIZE, 0);
	const auto identity = keys.GetPublic ();
	const size_t identityLen = identity->GetFullLen ();
	const size_t signatureLen = keys.GetSignatureLen ();
	assert (22 + identityLen + signatureLen <= MAX_PACKET_SIZE);
	const uint16_t flags = PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_FROM_INCLUDED | PACKET_FLAG_SIGNATURE_INCLUDED;
	htobe16buf (packet->buf + 18, flags);
	htobe16buf (packet->buf + 20, static_cast<uint16_t> (identityLen + signatureLen));
	assert (identity->ToBuffer (packet->buf + 22, identityLen) == identityLen);
	auto * signature = packet->buf + 22 + identityLen;
	std::memset (signature, 0, signatureLen);
	packet->len = 22 + identityLen + signatureLen;
	assert (keys.SignVerified ({ packet->buf, packet->len }, { signature, signatureLen }));
	return packet;
}

std::vector<uint8_t> SerializePacket (const Packet & packet)
{
	return { packet.buf, packet.buf + packet.len };
}

std::vector<uint8_t> StoreWire (const std::vector<uint8_t> & packet)
{
	std::vector<uint8_t> wire (packet.size () + 23);
	const auto size = i2p::data::GzipNoCompression (
		packet.data (), static_cast<uint16_t> (packet.size ()), wire.data (), wire.size ());
	assert (size == wire.size ());
	// Match the I2CP Data message fields packed into the gzip header.
	htobe16buf (wire.data () + 4, 1234);
	htobe16buf (wire.data () + 6, 5678);
	wire[9] = i2p::client::PROTOCOL_TYPE_STREAMING;
	return wire;
}

void TestCompressedInputBounds (StreamingDestination & destination)
{
	using Access = StreamingDestinationPacketTestAccess;
	auto makeWirePacket = [&] (uint32_t receiveStreamID, size_t packetSize)
	{
		assert (packetSize >= 22 && packetSize <= MAX_PACKET_SIZE);
		auto * packet = MakeTestPacket (destination, 0, receiveStreamID, 0, 0, packetSize - 22);
		auto bytes = SerializePacket (*packet);
		destination.DeletePacket (packet);
		return bytes;
	};

	Access::ClearSaved (destination);
	assert (!destination.GetNumStreams ());

	// A maximum-size packet in its stored gzip form is exactly within the
	// pre-inflate ceiling and is still delivered.
	const std::array<uint8_t, MAX_PACKET_SIZE + 1> tooLarge {};
	for (bool gzip : { false, true })
		assert (!destination.CreateDataMessage (tooLarge.data (), tooLarge.size (), 5678, true, gzip));
	constexpr uint32_t maxID = 0x11110001;
	const auto maxWire = StoreWire (makeWirePacket (maxID, MAX_PACKET_SIZE));
	assert (maxWire.size () == MAX_COMPRESSED_PACKET_SIZE);
	destination.HandleDataMessagePayload (1234, 5678, maxWire.data (), maxWire.size (), nullptr);
	assert (Access::HasSaved (destination, maxID));
	{
		const auto & batch = Access::SavedBatch (destination, maxID);
		assert (batch.packets.size () == 1 && batch.packets.front ()->len == MAX_PACKET_SIZE);
	}

	// One byte beyond the gzip ceiling is rejected before inflate even
	// though the stored stream itself would inflate successfully.
	constexpr uint32_t oversizedID = 0x11110002;
	auto oversized = StoreWire (makeWirePacket (oversizedID, MAX_PACKET_SIZE));
	oversized.push_back (0);
	assert (oversized.size () == MAX_COMPRESSED_PACKET_SIZE + 1);
	const auto savedBeforeOversized = Access::SavedCount (destination);
	destination.HandleDataMessagePayload (1234, 5678, oversized.data (), oversized.size (), nullptr);
	assert (Access::SavedCount (destination) == savedBeforeOversized);
	assert (!Access::HasSaved (destination, oversizedID));

	// A deflated stream (not the stored form) still works.
	constexpr uint32_t deflatedID = 0x11110003;
	const auto raw = makeWirePacket (deflatedID, 22 + 32);
	i2p::data::GzipDeflator deflator;
	std::vector<uint8_t> deflated (1024);
	auto deflatedSize = deflator.Deflate (raw.data (), raw.size (), deflated.data (), deflated.size ());
	assert (deflatedSize >= 20 && deflatedSize <= MAX_COMPRESSED_PACKET_SIZE);
	deflated.resize (deflatedSize);
	htobe16buf (deflated.data () + 4, 1234);
	htobe16buf (deflated.data () + 6, 5678);
	deflated[9] = i2p::client::PROTOCOL_TYPE_STREAMING;
	destination.HandleDataMessagePayload (1234, 5678, deflated.data (), deflated.size (), nullptr);
	assert (Access::HasSaved (destination, deflatedID));

	// Short, truncated and malformed inputs fail without publishing a
	// partial packet or creating stream state.
	const auto savedBeforeBad = Access::SavedCount (destination);
	const std::vector<uint8_t> shortInput (19, 0x1f);
	destination.HandleDataMessagePayload (1234, 5678, shortInput.data (), shortInput.size (), nullptr);
	std::vector<uint8_t> malformed (64, 0xff);
	destination.HandleDataMessagePayload (1234, 5678, malformed.data (), malformed.size (), nullptr);
	auto truncated = StoreWire (makeWirePacket (0x11110004, MAX_PACKET_SIZE));
	truncated.resize (truncated.size () / 2);
	destination.HandleDataMessagePayload (1234, 5678, truncated.data (), truncated.size (), nullptr);
	destination.HandleDataMessagePayload (1234, 5678, nullptr, 0, nullptr);
	assert (Access::SavedCount (destination) == savedBeforeBad);
	assert (!destination.GetNumStreams ());
	Access::ClearSaved (destination);
}

void TestNonzeroSynSequence ()
{
	using Access = StreamingDestinationPacketTestAccess;
	using StreamAccess = StreamPacketOwnershipTestAccess;
	auto service = std::make_shared<boost::asio::io_context> ();
	auto ownerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (*service, ownerKeys, false);
	auto destination = std::make_shared<StreamingDestination> (owner);

	// Direct stream ingest: sequence zero is accepted and processed;
	// sequence one is dropped before any state changes.
	{
		const auto keys = owner->GetPrivateKeys ();
		auto accepted = std::make_shared<Stream> (*service, destination);
		auto * syn0 = MakeSignedSyn (*destination, keys, 0x01020304, 0);
		const auto syn0Size = syn0->len;
		accepted->HandleNextPacket (syn0);
		assert (accepted->GetSendStreamID () == 0x01020304);
		assert (accepted->GetNumReceivedBytes () == syn0Size);
		assert (StreamAccess::LastReceived (*accepted) == 0);
		accepted->Terminate (false);
		accepted.reset ();

		auto rejected = std::make_shared<Stream> (*service, destination);
		auto * syn1 = MakeSignedSyn (*destination, keys, 0x01020305, 1);
		rejected->HandleNextPacket (syn1);
		assert (rejected->GetStatus () == eStreamStatusNew);
		assert (rejected->GetSendStreamID () == 0);
		assert (rejected->GetNumReceivedBytes () == 0);
		assert (StreamAccess::LastReceived (*rejected) == -1);
		assert (StreamAccess::SavedPackets (*rejected) == 0);
		assert (StreamAccess::SentPackets (*rejected) == 0);
		rejected->Terminate (false);
		rejected.reset ();
	}

	// Destination ingest: valid sequence-zero SYN reaches admission;
	// sequence one is refused before admission, stream creation, buffering
	// or recently-closed state.
	{
		const auto keys = owner->GetPrivateKeys ();
		int admitted = 0;
		destination->SetAdmissionPredicate (
			[&admitted] (const i2p::data::IdentHash &, uint16_t)
			{
				++admitted;
				return StreamAdmission::eAllow;
			});
		constexpr uint32_t acceptedID = 0x02000001;
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, acceptedID, 0));
		assert (admitted == 1);
		assert (destination->GetNumRejectionResetsForTesting () == 0);
		assert (destination->GetNumRecentlyClosedForTesting () == 0);

		constexpr uint32_t refusedID = 0x02000002;
		const auto streams = destination->GetNumStreams ();
		const auto pending = destination->GetNumPendingIncomingForTesting ();
		Access::ClearSaved (*destination);
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, refusedID, 1));
		assert (admitted == 1);
		assert (destination->GetNumStreams () == streams);
		assert (destination->GetNumPendingIncomingForTesting () == pending);
		assert (destination->GetNumRejectionResetsForTesting () == 0);
		assert (destination->GetNumRecentlyClosedForTesting () == 0);
		assert (Access::SavedCount (*destination) == 0);
		// Retransmitting the nonzero SYN stays a silent drop.
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, refusedID, 1));
		assert (admitted == 1 && Access::SavedCount (*destination) == 0);
		// The same receive id is still usable by a valid sequence-zero SYN.
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, refusedID, 0));
		assert (admitted == 2);
		assert (destination->GetNumRejectionResetsForTesting () == 0);
		assert (destination->GetNumRecentlyClosedForTesting () == 0);
		destination->ResetAdmissionPredicate ();
	}

	// Existing stream and duplicate SYN behavior.
	{
		const auto keys = owner->GetPrivateKeys ();
		constexpr uint32_t existingID = 0x03000001;
		auto existing = Access::MakeIncoming (*destination, existingID);
		const auto streams = destination->GetNumStreams ();
		const auto status = existing->GetStatus ();
		const auto sendStreamID = existing->GetSendStreamID ();
		const auto receivedBytes = existing->GetNumReceivedBytes ();
		const auto lastReceived = StreamAccess::LastReceived (*existing);
		const auto saved = StreamAccess::SavedPackets (*existing);
		const auto sent = StreamAccess::SentPackets (*existing);
		const auto sequence = StreamAccess::Sequence (*existing);

		// A duplicate sequence-zero SYN is dropped as already pending.
		int admitted = 0;
		destination->SetAdmissionPredicate (
			[&admitted] (const i2p::data::IdentHash &, uint16_t)
			{
				++admitted;
				return StreamAdmission::eAllow;
			});
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, existingID, 0));
		assert (admitted == 0);
		assert (destination->GetNumStreams () == streams);
		assert (destination->GetNumPendingIncomingForTesting () == 0);
		assert (destination->GetNumRecentlyClosedForTesting () == 0);
		destination->ResetAdmissionPredicate ();

		// A nonzero SYN for the existing stream is dropped without touching
		// its sequence, receive queue, saved packets, sent packets or status.
		auto * existingSyn =
			MakeTestPacket (*destination, existing->GetRecvStreamID (), 0x04000001, 1,
				PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_NO_ACK, 0);
		Access::Dispatch (*destination, existingSyn);
		assert (existing->GetStatus () == status);
		assert (existing->GetSendStreamID () == sendStreamID);
		assert (existing->GetNumReceivedBytes () == receivedBytes);
		assert (StreamAccess::LastReceived (*existing) == lastReceived);
		assert (StreamAccess::SavedPackets (*existing) == saved);
		assert (StreamAccess::SentPackets (*existing) == sent);
		assert (StreamAccess::Sequence (*existing) == sequence);
		assert (Access::SavedCount (*destination) == 0);
		assert (destination->GetNumStreams () == streams);
		assert (destination->GetNumRejectionResetsForTesting () == 0);
		assert (destination->GetNumRecentlyClosedForTesting () == 0);

		// A retransmitted duplicate remains dropped after the rejected SYN.
		Access::Dispatch (*destination, MakeSignedSyn (*destination, keys, existingID, 0));
		assert (destination->GetNumStreams () == streams);
		assert (destination->GetNumPendingIncomingForTesting () == 0);

		// Direct stream ingest of the same existing stream is also inert.
		auto * directSyn = MakeTestPacket (*destination, existing->GetRecvStreamID (), 0x04000002, 1,
			PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_NO_ACK, 0);
		existing->HandleNextPacket (directSyn);
		assert (existing->GetStatus () == status);
		assert (existing->GetSendStreamID () == sendStreamID);
		assert (existing->GetNumReceivedBytes () == receivedBytes);
		assert (StreamAccess::LastReceived (*existing) == lastReceived);
		assert (StreamAccess::SavedPackets (*existing) == saved);

		existing->Terminate (false);
		existing.reset ();
		destination->StopForTesting ();
	}
	while (service->poll () != 0)
	{
	}
}
}

int main ()
{
	using namespace i2p::stream;
	auto service = std::make_unique<boost::asio::io_context> ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (*service, keys, false);
	auto destination = std::make_shared<StreamingDestination> (owner);
	using Access = StreamingDestinationPacketTestAccess;
	for (auto point :
		{ Access::Point::Batch, Access::Point::PacketNode, Access::Point::TimerWait, Access::Point::TableNode })
		Access::CheckFailure (*destination, point, false);
	Access::CheckFailure (*destination, Access::Point::PacketNode, true);
	for (bool fault : { false, true })
	{
		auto stream = std::make_shared<Stream> (*service, destination);
		Access::CheckDrain (*destination, *stream, fault);
	}
	Access::CheckExpiry (*destination);
	Access::CheckBounds (*destination);
	Access::Save (*destination);
	TestCompressedInputBounds (*destination);
	TestNonzeroSynSequence ();
	// No handler is dispatched, including canceled expiry completions.
	// Neither the queued weak wait nor a packet's deleter retains owners.
	std::weak_ptr<StreamingDestination> weak = destination;
	destination.reset ();
	assert (weak.expired ());
	owner.reset ();
	service.reset ();
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Allocation-failure ownership boundaries for streaming packets.
 * Sanitizers also check that failed admission and abandoned control
 * handlers release their packets without a borrowing pool deleter.
 */
#include <array>
#include <cassert>
#include <limits>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include "Destination.h"
#include "Streaming.h"

namespace i2p::stream
{
struct StreamPacketOwnershipTestAccess
{
	using Point = Stream::PacketCheckpoint;
	inline static Point target = Point::SaveNode;
	inline static unsigned observed = 0;
	static void Check (Point point)
	{
		if (point == target)
		{
			++observed;
			throw std::bad_alloc ();
		}
	}
	static Packet * Make (StreamingDestination & destination)
	{
		auto * packet = destination.NewPacket ();
		std::memset (packet->buf, 0, 23);
		packet->len = 23; // Fixed header plus one payload byte.
		return packet;
	}
	static void Fail (Stream & stream, StreamingDestination & destination, Point point)
	{
		target = point;
		observed = 0;
		stream.m_PacketCheckpointForTesting = &Check;
		bool threw = false;
		try
		{
			if (point == Point::SaveNode)
				stream.SavePacket (Make (destination));
			else if (point == Point::ReceiveNode)
				stream.ProcessPacket (Make (destination));
			else
			{
				stream.m_LastReceivedSequenceNumber = -1;
				stream.SavePacket (Make (destination));
				stream.ProcessSavedPackets ();
			}
		}
		catch (const std::bad_alloc &)
		{
			threw = true;
		}
		stream.m_PacketCheckpointForTesting = nullptr;
		assert (threw && observed == 1);
		assert (stream.m_SavedPackets.empty ());
		const std::size_t expectedReceived = point == Point::ReceivePublished ? 1 : 0;
		assert (stream.m_ReceiveQueue.size () == expectedReceived);
	}
	static void Drain (Stream & stream, StreamingDestination & destination)
	{
		stream.m_LastReceivedSequenceNumber = -1;
		stream.SavePacket (Make (destination));
		stream.ProcessSavedPackets ();
		assert (stream.m_SavedPackets.empty ());
		assert (stream.m_ReceiveQueue.size () == 1);
	}
	static void CheckMTU (Stream & stream, StreamingDestination & destination)
	{
		Packet limit;
		limit.len = 24;
		std::memset (limit.buf, 0, limit.len);
		htobe16buf (limit.buf + 18, PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED);
		htobe16buf (limit.buf + 20, 2);
		htobe16buf (limit.buf + 22, 511);
		assert (stream.ProcessOptions (limit.GetFlags (), &limit));
		assert (stream.GetPayloadLimit () == 512);
		htobe16buf (limit.buf + 22, 1812);
		assert (stream.ProcessOptions (limit.GetFlags (), &limit));
		assert (stream.GetPayloadLimit () == 512);

		stream.m_AnnouncedMTU = 512;
		stream.m_LastReceivedSequenceNumber = 0;
		stream.SetStreamIDsForTesting (31, 29);
		for (size_t size : { 513u, 512u })
		{
			auto packet = destination.NewPacket ();
			packet->len = 22 + size;
			std::memset (packet->buf, 0, packet->len);
			htobe32buf (packet->buf, 29);
			htobe32buf (packet->buf + 4, 31);
			htobe32buf (packet->buf + 8, 1);
			htobe16buf (packet->buf + 18, PACKET_FLAG_NO_ACK);
			stream.HandleNextPacket (packet);
			assert (stream.m_ReceiveQueue.size () == (size == 512 ? 1u : 0u));
		}

		std::array<uint8_t, MAX_PACKET_SIZE + 1> raw { };
		std::array<uint8_t, MAX_PACKET_SIZE + 24> wire { };
		Packet scratch;
		for (uint16_t size : { uint16_t (MAX_PACKET_SIZE), uint16_t (MAX_PACKET_SIZE + 1) })
		{
			const auto len = i2p::data::GzipNoCompression (raw.data (), size, wire.data (), wire.size ());
			assert (len == size + 23u);
			assert (destination.m_Inflator.InflateChecked (
						wire.data (), len, scratch.buf, sizeof (scratch.buf), scratch.len)
				== (size == MAX_PACKET_SIZE));
			assert (scratch.len == (size == MAX_PACKET_SIZE ? MAX_PACKET_SIZE : 0));
		}
	}

	static void QueueControl (Stream & stream)
	{
		stream.m_DontSign = true;
		stream.SendClose ();
		stream.SendReset ();
	}
	static void Stop (Stream & stream) { stream.Terminate (false); }
	static bool HasSent (Stream & stream) { return !stream.m_SentPackets.empty (); }
};
}

int main ()
{
	using namespace i2p::stream;
	auto service = std::make_unique<boost::asio::io_context> ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (*service, keys, false);
	auto destination = std::make_shared<StreamingDestination> (owner);
	using Access = StreamPacketOwnershipTestAccess;
	static_assert (StreamingPayloadLimit (true, 1812, 512) == 512);
	static_assert (StreamingPayloadLimit (false, 1812, 1812) == 1730);
	static_assert (StreamingPayloadLimit (true, 1812, 1812) == 1812);
	static_assert (PayloadRoom (56, 391, 102, 64) == MAX_PACKET_SIZE - 613);
	static_assert (PayloadRoom (56, 391, MAX_PACKET_SIZE - 511, 64) == 0);
	static_assert (!PayloadRoom (56, 391, MAX_PACKET_SIZE - 510, 64));
	static_assert (!PayloadRoom (56, 391, std::numeric_limits<size_t>::max (), 64));
	assert (ParseStreamingMessageSize ("512") == 512);
	assert (ParseStreamingMessageSize ("1812") == 1812);
	for (auto bad : { "", "-1", "511", "1813", "512x", "32768" }) assert (!ParseStreamingMessageSize (bad));
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckMTU (*checked, *destination);
		i2p::util::Mapping options;
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE, "738");
		auto custom = std::make_shared<i2p::client::ClientDestination> (*service, keys, false, &options);
		assert (custom->GetStreamingMessageSize () == 738);
	}
	for (auto point : { Access::Point::SaveNode, Access::Point::ReceiveNode, Access::Point::ReceivePublished })
	{
		auto stream = std::make_shared<Stream> (*service, destination);
		Access::Fail (*stream, *destination, point);
	}
	{
		auto stream = std::make_shared<Stream> (*service, destination);
		Access::Drain (*stream, *destination);
	}
	{
		auto stream = std::make_shared<Stream> (*service, destination);
		Access::QueueControl (*stream);
		Access::Stop (*stream);
		service->poll ();
		assert (!Access::HasSent (*stream));
		service->restart ();
	}
	// The executor never runs. Queued control packets must not retain
	// the stream or its destination; destroying the executor frees them.
	auto stream = std::make_shared<Stream> (*service, destination);
	std::weak_ptr<Stream> weak = stream;
	Access::QueueControl (*stream);
	stream.reset ();
	assert (weak.expired ());
	destination.reset ();
	owner.reset ();
	service.reset ();
	assert (weak.expired ());
}

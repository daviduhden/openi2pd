/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Packet ownership, receive ordering, ACK credit and retry limits.
 * Sanitizers also check that failed admission and abandoned control
 * handlers release their packets without a borrowing pool deleter.
 */
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include "Destination.h"
#include "Streaming.h"
#include "Timestamp.h"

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
	static void Open (Stream & stream, const i2p::data::PrivateKeys & peer, uint32_t sequence)
	{
		// Isolate ACK and retransmission work from network lookup.
		stream.m_RemoteIdentity.Store (peer.GetPublic ());
		stream.m_IsRequestingLeaseSet = true;
		stream.SetStreamIDsForTesting (31, 29);
		stream.SetStatusForTesting (eStreamStatusOpen);
		stream.m_LastReceivedSequenceNumber = sequence;
		stream.m_LastConfirmedReceivedSequenceNumber = sequence;
		stream.m_SequenceNumber = 1;
	}
	static void Accept (Stream & stream, uint32_t number)
	{
		auto * packet = Make (stream.GetLocalDestination ());
		htobe32buf (packet->buf, 29);
		htobe32buf (packet->buf + 4, 31);
		htobe32buf (packet->buf + 8, number);
		htobe16buf (packet->buf + 18, PACKET_FLAG_NO_ACK);
		stream.HandleNextPacket (packet);
	}
	static void QueueSyn (Stream & stream)
	{
		auto * syn = Make (stream.GetLocalDestination ());
		htobe32buf (syn->buf, 31);
		htobe32buf (syn->buf + 4, 29);
		htobe16buf (syn->buf + 18, PACKET_FLAG_SYNCHRONIZE);
		stream.m_SentPackets.push_back (syn);
	}
	static void CheckReorderedAck (Stream & stream, const i2p::data::PrivateKeys & peer, uint32_t sequence)
	{
		Open (stream, peer, sequence);
		if (!sequence)
		{
			QueueSyn (stream);
			assert (stream.IsInitialSynPending ());
		}
		stream.m_NumResendAttempts = 2;
		stream.ScheduleAck (INITIAL_RTO);
		const auto stale = stream.m_AckGeneration;
		stream.ScheduleAck (INITIAL_RTO);
		const auto active = stream.m_AckGeneration;
		assert (stale != active);
		stream.HandleAckSendTimer ({ }, stale);
		assert (stream.IsOpen () && stream.m_IsAckSendScheduled);
		Accept (stream, sequence + 2);
		Accept (stream, sequence + 2);
		assert (stream.m_SavedPackets.size () == 1);
		assert (!stream.IsInitialSynPending ());
		Packet ack;
		bool choking = false;
		assert (!stream.WriteAckThrough (ack, 1, choking));
		assert (!choking && ack.GetAckThrough () == sequence + 2);
		assert (ack.GetNACKCount () == 1 && ack.GetNACK (0) == sequence + 1);
		stream.HandleAckSendTimer ({ }, active);
		assert (stream.IsOpen () && stream.m_NumResendAttempts == 2);
		assert (stream.m_LastReceivedSequenceNumber == sequence);
		assert (stream.m_LastConfirmedReceivedSequenceNumber == sequence + 2);
		assert (stream.m_ReceiveQueue.empty ());
		if (!sequence)
		{
			stream.ScheduleResend ();
			stream.HandleResendTimer ({ }, stream.m_ResendGeneration);
			assert (stream.IsOpen () && stream.m_NumResendAttempts == 3);
		}
		Accept (stream, sequence + 1);
		Accept (stream, sequence + 2);
		assert (stream.m_LastReceivedSequenceNumber == sequence + 2);
		assert (stream.m_SavedPackets.empty () && stream.m_ReceiveQueue.size () == 2);
		assert (stream.m_ReceiveQueue.front ()->GetSeqn () == sequence + 1);
		assert (stream.m_ReceiveQueue.back ()->GetSeqn () == sequence + 2);
		assert (!stream.WriteAckThrough (ack, 1, choking));
		assert (ack.GetAckThrough () == sequence + 2 && !ack.GetNACKCount ());
		stream.Terminate (false);
	}

	static void CheckNackLimits (Stream & stream, const i2p::data::PrivateKeys & peer, uint32_t base)
	{
		Open (stream, peer, base);
		stream.ScheduleAck (INITIAL_RTO);
		Accept (stream, base + 256);
		Accept (stream, base + 256);
		assert (stream.m_SavedPackets.size () == 1 && !stream.m_IsChoking2);
		Packet ack;
		bool choking = false;
		assert (!stream.WriteAckThrough (ack, 1, choking));
		assert (!choking && ack.GetAckThrough () == base + 256 && ack.GetNACKCount () == 255);
		for (int i = 0; i < 255; ++i) assert (ack.GetNACK (i) == base + static_cast<uint32_t> (i) + 1);

		Accept (stream, base + 258); // 256 holes
		assert (stream.m_SavedPackets.size () == 1 && stream.m_IsChoking2);
		Accept (stream, base + 130); // close an earlier hole
		Accept (stream, base + 258);
		assert (stream.m_SavedPackets.size () == 3);
		// A single credit must make progress across every gap.
		assert (stream.WriteAckThrough (ack, 1, choking));
		assert (ack.GetAckThrough () == base + 130 && ack.GetNACKCount () == 129);
		stream.m_LastConfirmedReceivedSequenceNumber = ack.GetAckThrough ();
		assert (stream.WriteAckThrough (ack, 1, choking));
		assert (ack.GetAckThrough () == base + 256 && ack.GetNACKCount () == 254);
		stream.m_LastConfirmedReceivedSequenceNumber = ack.GetAckThrough ();
		assert (!stream.WriteAckThrough (ack, 1, choking));
		assert (!choking && ack.GetAckThrough () == base + 258 && ack.GetNACKCount () == 255);
		int index = 0;
		for (uint32_t n = 1; n < 258; ++n)
			if (n != 130 && n != 256) assert (ack.GetNACK (index++) == base + n);
		assert (index == 255);
		stream.Terminate (false);
	}

	static void CheckAckPacing (Stream & stream, const i2p::data::PrivateKeys & peer)
	{
		Open (stream, peer, 0);
		stream.m_PacketACKInterval = 1000000ULL * STREAMING_MTU;
		stream.m_PacketACKIntervalRem = 123;
		const auto previous = i2p::util::GetMonotonicMicroseconds ();
		stream.m_LastACKSendTime = previous;
		Accept (stream, 2);
		assert (stream.m_IsAckSendScheduled && stream.m_LastACKSendTime == previous);
		const auto wait = stream.m_AckGeneration;
		stream.SendQuickAck ();
		assert (wait == stream.m_AckGeneration && stream.m_PacketACKIntervalRem == 123);
		assert (!stream.m_LastConfirmedReceivedSequenceNumber && stream.m_SavedPackets.size () == 1);
		stream.Terminate (false);
	}

	static void CheckUnlimitedAck (Stream & stream, const i2p::data::PrivateKeys & peer)
	{
		Open (stream, peer, 0);
		assert (!stream.m_PacketACKInterval && !stream.m_MinPacingTime);
		stream.m_LastReceivedSequenceNumber = UINT32_MAX;
		stream.SendQuickAck ();
		assert (stream.m_LastConfirmedReceivedSequenceNumber == UINT32_MAX);
		assert (!stream.m_PacketACKIntervalRem && !stream.m_IsAckSendScheduled);
		stream.Terminate (false);
	}

	static void CheckLastSend (Stream & stream, const i2p::data::PrivateKeys & peer)
	{
		Open (stream, peer, 0);
		stream.m_SequenceNumber = UINT32_MAX - 2;
		stream.m_NumPacketsToSend = 4;
		std::array<uint8_t, STREAMING_MTU * 3 + 1> data { };
		unsigned canceled = 0;
		stream.m_SendBuffer.Add (std::make_shared<SendBuffer> (data.data (), data.size (),
			[&canceled] (const auto & ec, size_t transferred)
			{
				assert (ec == boost::asio::error::operation_aborted && transferred == STREAMING_MTU * 3);
				++canceled;
			}));
		stream.SendBuffer ();
		assert (stream.m_SentPackets.size () == 3 && stream.GetSendBufferSize () == 1);
		assert (stream.m_SentPackets.front ()->GetSeqn () == UINT32_MAX - 2);
		assert (stream.m_SentPackets.back ()->GetSeqn () == UINT32_MAX);
		assert (stream.m_SequenceNumber == uint64_t { UINT32_MAX } + 1 && !canceled);
		assert (!stream.CreateClosePacket () && !stream.CreateResetPacket ());

		// ACK the highest sequence but leave its predecessor
		// outstanding. A later ACK retires that last send.
		Packet ack;
		std::memset (ack.buf, 0, 26);
		ack.len = 26;
		htobe32buf (ack.buf + 12, UINT32_MAX);
		ack.buf[16] = 1;
		htobe32buf (ack.buf + 17, UINT32_MAX - 1);
		// If NACK allocation fails, the previous list still
		// borrows the first packet from the intact send queue.
		stream.m_NACKedPackets.push_back (stream.m_SentPackets.front ());
		stream.m_IsNAcked = true;
		target = Point::NackNode;
		observed = 0;
		stream.m_PacketCheckpointForTesting = &Check;
		bool threw = false;
		try
		{
			stream.ProcessAck (&ack);
		}
		catch (const std::bad_alloc &)
		{
			threw = true;
		}
		stream.m_PacketCheckpointForTesting = nullptr;
		assert (threw && observed == 1 && stream.m_SentPackets.size () == 3);
		assert (stream.m_IsNAcked && stream.m_NACKedPackets.size () == 1);
		assert (stream.m_NACKedPackets.front () == stream.m_SentPackets.front ());
		assert (stream.m_NACKedPackets.front ()->GetSeqn () == UINT32_MAX - 2);
		stream.ProcessAck (&ack);
		assert (stream.m_SentPackets.size () == 1 && stream.m_NACKedPackets == stream.m_SentPackets);
		assert (stream.m_SentPackets.front ()->GetSeqn () == UINT32_MAX - 1 && !canceled);
		const auto retired = stream.m_ResendGeneration;
		ack.buf[16] = 0;
		ack.len = 22;
		std::memset (ack.buf + 17, 0, 5);
		stream.m_IsSendTime = true;
		stream.ProcessAck (&ack);
		assert (stream.m_SentPackets.empty () && stream.m_NACKedPackets.empty ());
		assert (stream.GetStatus () == eStreamStatusTerminated && canceled == 1);
		stream.HandleResendTimer ({ }, retired);
		assert (stream.m_SequenceNumber == uint64_t { UINT32_MAX } + 1 && canceled == 1);
	}

	static void CheckAckTimeout (Stream & stream, const i2p::data::PrivateKeys & peer)
	{
		Open (stream, peer, 0);
		stream.m_NumResendAttempts = 2;
		// An idle, acknowledged handshake has no retry budget.
		stream.ScheduleAck (INITIAL_RTO);
		stream.HandleAckSendTimer ({ }, stream.m_AckGeneration);
		assert (stream.IsOpen () && !stream.m_IsAckSendScheduled);
		QueueSyn (stream);
		Packet future;
		future.len = 22;
		std::memset (future.buf, 0, future.len);
		htobe32buf (future.buf + 12, 1);
		stream.ProcessAck (&future);
		assert (stream.IsInitialSynPending () && stream.m_NumResendAttempts == 2);
		stream.ScheduleAck (INITIAL_RTO);
		stream.HandleAckSendTimer ({ }, stream.m_AckGeneration);
		assert (stream.GetStatus () == eStreamStatusReset);
		stream.Terminate (false);
	}

	static void CheckLimits (Stream & stream, const i2p::data::PrivateKeys & peer, int window, int delay, int retries)
	{
		Open (stream, peer, 0);
		assert (stream.m_MaxWindowSize == static_cast<float> (window) && stream.GetWindowSize () <= window);
		assert (stream.m_AckDelay == delay && stream.m_ACKRecieveInterval == static_cast<uint64_t> (delay));
		assert (stream.m_MaxNumResendAttempts == retries);
		stream.ApplyDelayRequest (DELAY_CHOKING_JAVA);
		assert (stream.m_IsJavaClient && stream.m_MaxWindowSize == static_cast<float> (std::min (window, 64)));
		stream.m_IsClientChoked = false;
		stream.ResetWindowSize ();
		assert (stream.GetWindowSize () <= window && stream.m_WindowDropTargetSize <= static_cast<float> (window));
		QueueSyn (stream);
		if (!retries)
		{
			stream.ScheduleAck (INITIAL_RTO);
			stream.HandleAckSendTimer ({ }, stream.m_AckGeneration);
			assert (stream.GetStatus () == eStreamStatusReset && !stream.m_NumResendAttempts);
		}
		else
		{
			// A send before a long suspension must not overflow
			// an RTT sample or its derived retransmission timer.
			stream.m_SentPackets.front ()->sendTime = 1;
			stream.m_LastACKRecieveTime = 1;
			Packet ack;
			ack.len = 22;
			std::memset (ack.buf, 0, ack.len);
			stream.ProcessAck (&ack);
			assert (stream.m_SentPackets.empty () && stream.m_RTO == INITIAL_RTO);
		}
		stream.Terminate (false);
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
	static_assert (AckCredit::At (100, 0, 1, 0).packets == INITIAL_WINDOW_SIZE);
	static_assert (AckCredit::At (99, 100, 3, 0).packets == INITIAL_WINDOW_SIZE);
	static_assert (AckCredit::At (102, 100, 3, 0).packets == 0);
	static_assert (AckCredit::At (102, 100, 3, 0).remainder == 2);
	static_assert (AckCredit::At (102, 100, 3, 2).packets == 1);
	static_assert (AckCredit::At (102, 100, 3, 2).remainder == 1);
	static_assert (AckCredit::At (UINT64_MAX, 1, 1, 0).packets == UINT32_MAX);
	static_assert (AckCredit::At (102, 100, 0, 0).packets == 2);
	static_assert (StreamingPayloadLimit (true, 1812, 512) == 512);
	static_assert (StreamingPayloadLimit (false, 1812, 1812) == 1730);
	static_assert (StreamingPayloadLimit (true, 1812, 1812) == 1812);
	static_assert (PayloadRoom (56, 391, 102, 64) == MAX_PACKET_SIZE - 613);
	static_assert (PayloadRoom (56, 391, MAX_PACKET_SIZE - 511, 64) == 0);
	static_assert (!PayloadRoom (56, 391, MAX_PACKET_SIZE - 510, 64));
	static_assert (!PayloadRoom (56, 391, std::numeric_limits<size_t>::max (), 64));
	// Java ConnectionOptions.setMaxMessageSize() clamps values below
	// MIN_MESSAGE_SIZE (512) up to 512.
	assert (ParseStreamingMessageSize ("0") == 512);
	assert (ParseStreamingMessageSize ("256") == 512);
	assert (ParseStreamingMessageSize ("511") == 512);
	assert (ParseStreamingMessageSize ("512") == 512);
	assert (ParseStreamingMessageSize ("1812") == 1812);
	for (const uint32_t last : { 0u, 0x7ffffffeu, 0xfffffffdu })
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckReorderedAck (*checked, keys, last);
	}
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckAckTimeout (*checked, keys);
	}
	for (const uint32_t base : { 0u, 0x7fffff80u, 0xfffffefdu })
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckNackLimits (*checked, keys, base);
	}
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckAckPacing (*checked, keys);
	}
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckLastSend (*checked, keys);
	}
	struct Limits
	{
		const char * value;
		int window, delay, retries;
	};
	for (const auto & limits : std::array {
			 Limits { "-1", MIN_WINDOW_SIZE, i2p::client::DEFAULT_INITIAL_ACK_DELAY, 0 },
			 Limits { "0", MIN_WINDOW_SIZE, 0, 0 },
			 Limits { "2147483647", MAX_WINDOW_SIZE, INITIAL_RTO, std::numeric_limits<int>::max () } })
	{
		i2p::util::Mapping options;
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, limits.value);
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY, limits.value);
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_RESENDS, limits.value);
		auto custom = std::make_shared<i2p::client::ClientDestination> (*service, keys, false, &options);
		assert (custom->GetStreamingMaxWindowSize () == limits.window);
		assert (custom->GetStreamingAckDelay () == limits.delay);
		assert (custom->GetStreamingMaxResends () == limits.retries);
		auto local = std::make_shared<StreamingDestination> (custom);
		auto checked = std::make_shared<Stream> (*service, local);
		Access::CheckLimits (*checked, keys, limits.window, limits.delay, limits.retries);
	}
	for (auto bad : { "", "-1", "1813", "512x", "10000", "32768" }) assert (!ParseStreamingMessageSize (bad));
	{
		auto checked = std::make_shared<Stream> (*service, destination);
		Access::CheckMTU (*checked, *destination);
		i2p::util::Mapping options;
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE, "738");
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED, "-1");
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED, "-2300");
		auto custom = std::make_shared<i2p::client::ClientDestination> (*service, keys, false, &options);
		assert (custom->GetStreamingMessageSize () == 738);
		assert (custom->GetStreamingInboundSpeed () == i2p::client::DEFAULT_MAX_INBOUND_SPEED);
		assert (custom->GetStreamingOutboundSpeed () == i2p::client::DEFAULT_MAX_OUTBOUND_SPEED);
	}
	{
		i2p::util::Mapping options;
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE, "511");
		auto clamped = std::make_shared<i2p::client::ClientDestination> (*service, keys, false, &options);
		assert (clamped->GetStreamingMessageSize () == STREAMING_MIN_MTU);
		auto local = std::make_shared<StreamingDestination> (clamped);
		auto checked = std::make_shared<Stream> (*service, local);
		assert (checked->GetPayloadLimit () == STREAMING_MIN_MTU);
		checked->Terminate (false);
	}
	{
		i2p::util::Mapping options;
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED, "0");
		options.Insert (i2p::client::I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED, "0");
		auto unlimited = std::make_shared<i2p::client::ClientDestination> (*service, keys, false, &options);
		assert (unlimited->GetStreamingInboundSpeed () == 0);
		assert (unlimited->GetStreamingOutboundSpeed () == 0);
		auto local = std::make_shared<StreamingDestination> (unlimited);
		auto checked = std::make_shared<Stream> (*service, local);
		Access::CheckAckTimeout (*checked, keys);
		auto unpaced = std::make_shared<Stream> (*service, local);
		Access::CheckUnlimitedAck (*unpaced, keys);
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

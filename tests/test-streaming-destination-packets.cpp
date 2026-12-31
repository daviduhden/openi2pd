/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Packet ownership, authenticated admission and route expiry.
 * Fixtures never wait for a network or a timer.
 */
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>
#include <vector>
#include "Destination.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "LeaseSetRefresh.h"
#include "Modern.h"
#include "Streaming.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelConfig.h"
#include "io-context-drain.h"

namespace i2p::stream
{
class CaptureStreamTunnel final : public i2p::tunnel::OutboundTunnel
{
public:
	CaptureStreamTunnel ()
		: OutboundTunnel (std::make_shared<i2p::tunnel::ZeroHopsTunnelConfig> ())
	{
		SetState (i2p::tunnel::eTunnelStateEstablished);
	}
	void SendTunnelDataMsgs (const std::vector<i2p::tunnel::TunnelMessageBlock> & msgs) override
	{
		dispatched += msgs.size ();
	}
	size_t dispatched = 0;
};

class CaptureStreamSession final : public i2p::garlic::GarlicRoutingSession
{
public:
	explicit CaptureStreamSession (i2p::garlic::GarlicDestination * owner)
		: GarlicRoutingSession (owner, false) { }
	bool IsReadyToSend () const override { return true; }
	std::shared_ptr<i2p::I2NPMessage> WrapSingleMessage (
		std::shared_ptr<const i2p::I2NPMessage> msg, i2p::garlic::GarlicDeliveryOptions) override
	{
		assert (msg);
		++wrapped;
		if (expireDuringWrap) expireDuringWrap->ExpireLease ();
		return i2p::NewI2NPMessage ();
	}
	size_t wrapped = 0;
	std::shared_ptr<i2p::data::LeaseSet> expireDuringWrap;
};

std::shared_ptr<i2p::data::LeaseSet2> MakeStreamLeaseSet (
	const i2p::data::PrivateKeys & keys, bool encrypted, uint32_t published = 0)
{
	using namespace i2p::data;
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	key->pub.assign (32, 0x44);
	auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	tunnel->SetCreationTime (now);
	LocalLeaseSet2 local (NETDB_STORE_TYPE_STANDARD_LEASESET2, keys, { key }, { tunnel }, !encrypted,
		published ? published : now, encrypted);
	assert (local.GetBuffer () && local.GetBufferLen ());
	auto remote = std::make_shared<LeaseSet2> (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, local.GetBuffer (), local.GetBufferLen ());
	assert (remote->IsValid () && !remote->IsExpired () && !remote->IsEmpty ());
	assert (remote->IsPublishedEncrypted () == encrypted);
	return remote;
}

struct StreamPacketOwnershipTestAccess
{
	static int64_t LastReceived (const Stream & stream) { return stream.m_LastReceivedSequenceNumber; }
	static size_t SavedPackets (const Stream & stream) { return stream.m_SavedPackets.size (); }
	static size_t SentPackets (const Stream & stream) { return stream.m_SentPackets.size (); }
	static uint64_t AckGeneration (const Stream & stream)
	{
		assert (stream.m_IsAckSendScheduled);
		return stream.m_AckGeneration;
	}
	static void CheckPreSynAck (Stream & stream)
	{
		stream.SendQuickAck ();
		assert (!stream.m_LastACKSendTime && !stream.m_NumResendAttempts);
		assert (stream.m_LastConfirmedReceivedSequenceNumber == 0);
	}
	static uint64_t Sequence (const Stream & stream) { return stream.m_SequenceNumber; }
	static bool CheckOptions (Stream & stream, Packet & packet)
	{
		return stream.ProcessOptions (packet.GetFlags (), &packet);
	}
	static void SetPayloadLimit (Stream & stream, size_t limit)
	{
		stream.m_MTU = limit;
		stream.m_PeerMTU = STREAMING_MTU_RATCHETS;
		stream.m_AnnouncedMTU = 0;
	}
	static auto Verifier (const Stream & stream) { return stream.m_TransientVerifier; }
	static bool IsChoked (const Stream & stream) { return stream.m_IsClientChoked; }
	static void AwaitFirstAck (Stream & stream, Packet * packet)
	{
		assert (stream.m_SentPackets.empty () && !packet->GetSeqn ());
		packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
		stream.m_SentPackets.push_back (packet);
		stream.m_SequenceNumber = 1;
	}
	static void StageClose (Stream & stream, const i2p::data::PrivateKeys & peer, Packet * packet)
	{
		stream.m_RemoteIdentity.Store (peer.GetPublic ());
		stream.SetStreamIDsForTesting (13, 17);
		stream.SetStatusForTesting (eStreamStatusClosing);
		stream.m_LastReceivedSequenceNumber = 0;
		AwaitFirstAck (stream, packet);
	}
	static void CheckRefresh (Stream & stream, std::shared_ptr<i2p::data::LeaseSet> fresh, Packet * syn)
	{
		AwaitFirstAck (stream, syn);
		auto tunnel = std::make_shared<CaptureStreamTunnel> ();
		auto session = std::make_shared<CaptureStreamSession> (stream.GetLocalDestination ().GetOwner ().get ());
		session->SetSharedRoutingPath (std::make_shared<i2p::garlic::GarlicRoutingPath> (
			i2p::garlic::GarlicRoutingPath { tunnel, fresh->GetNonExpiredLeases ().at (0), INITIAL_RTT, 0,
				fresh->GetExpirationTime () }));
		stream.SetRoutingSession (session);
		assert (session->NumSentPackets () == 1);
		stream.SetStatusForTesting (eStreamStatusOpen);
		stream.m_IsSendTime = false;
		stream.m_IsRequestingLeaseSet = true;
		const auto generation = ++stream.m_LeaseSetRequestGeneration;
		stream.HandleRemoteLeaseSet (generation - 1, nullptr);
		assert (stream.m_IsRequestingLeaseSet && stream.IsOpen () && !session->wrapped);
		stream.HandleRemoteLeaseSet (generation, fresh);
		assert (stream.GetRemoteLeaseSet () == fresh && !stream.m_IsRequestingLeaseSet);
		assert (tunnel->dispatched == 1 && stream.GetNumSentBytes () == syn->len);
		stream.HandleRemoteLeaseSet (generation, fresh);
		stream.HandleRemoteLeaseSet (generation, nullptr);
		assert (stream.GetRemoteLeaseSet () == fresh && stream.IsOpen ());
		assert (session->wrapped == 1 && tunnel->dispatched == 1 && session->NumSentPackets () == 1);
	}
	enum class Expiry { BeforeReuse, DuringWrap, Retransmit, Replaced };
	static void CheckExpiry (Stream & stream, std::unique_ptr<Packet> packet,
		const std::shared_ptr<i2p::data::LeaseSet> & remote, Expiry phase)
	{
		const auto lease = remote->GetNonExpiredLeases ().at (0);
		auto tunnel = std::make_shared<CaptureStreamTunnel> ();
		auto session = std::make_shared<CaptureStreamSession> (stream.GetLocalDestination ().GetOwner ().get ());
		session->SetSharedRoutingPath (std::make_shared<i2p::garlic::GarlicRoutingPath> (
			i2p::garlic::GarlicRoutingPath { tunnel, lease, INITIAL_RTT, 0, remote->GetExpirationTime () }));
		stream.SetRoutingSession (session);
		stream.SetStatusForTesting (eStreamStatusOpen);
		// A live end date for the same tunnel is insufficient if
		// that date is absent from the current signed publication.
		auto different = std::make_shared<i2p::data::Lease> (*lease);
		--different->endDate;
		if (phase == Expiry::BeforeReuse)
		{
			stream.m_IsRemoteLeaseChangeInProgress = true;
			stream.m_NextRemoteLease = different;
			stream.m_RemoteLeaseChangeTime = 1;
		}
		else if (phase == Expiry::Retransmit)
		{
			stream.m_ObservedPath = session->GetSharedRoutingPath ();
			stream.m_CurrentOutboundTunnel = tunnel;
			stream.m_CurrentRemoteLease = different;
		}
		stream.SendPackets ({ packet.get () });
		const auto bytes = stream.GetNumSentBytes ();
		assert (bytes == packet->len && tunnel->dispatched == 1 && session->wrapped == 1);
		assert (stream.m_CurrentRemoteLease == lease && session->HasSharedRoutingPath ());
		std::shared_ptr<const i2p::garlic::GarlicRoutingPath> successor;
		if (phase == Expiry::Replaced)
		{
			auto observed = stream.m_ObservedPath.lock ();
			assert (observed && observed == session->GetSharedRoutingPath ());
			auto next = std::make_shared<i2p::garlic::GarlicRoutingPath> (*observed);
			--next->leaseSetExpiry;
			successor = session->SetSharedRoutingPath (next);
			assert (successor && successor != observed && !successor->MatchesLeaseSet (*remote));
		}
		stream.m_IsRemoteLeaseChangeInProgress = true;
		stream.m_NextRemoteLease = lease;
		stream.m_RemoteLeaseChangeTime = i2p::util::GetMillisecondsSinceEpoch ();
		if (phase == Expiry::DuringWrap)
			session->expireDuringWrap = remote;
		else
			remote->ExpireLease ();
		if (phase == Expiry::Retransmit)
		{
			stream.m_SentPackets.push_back (packet.release ());
			session->AdjustNumSentPackets (1);
			stream.m_IsTimeOutResend = true;
			stream.m_NumPacketsToSend = 1;
			stream.ResendPacket ();
		}
		else
			stream.SendPackets ({ packet.get () });
		assert (remote->IsExpired () && lease->endDate > i2p::util::GetMillisecondsSinceEpoch ());
		assert (stream.GetRemoteLeaseSet () == remote && !stream.m_RoutingSession);
		assert (!stream.m_CurrentRemoteLease && !stream.m_NextRemoteLease && !stream.m_CurrentOutboundTunnel);
		assert (!stream.m_IsRemoteLeaseChangeInProgress && !stream.m_RemoteLeaseChangeTime);
		assert (session->GetSharedRoutingPath () == successor && !session->NumSentPackets ());
		assert (session->wrapped == (phase == Expiry::DuringWrap ? 2u : 1u));
		assert (tunnel->dispatched == 1 && stream.GetNumSentBytes () == bytes);
	}
	static void CheckBlindedRefresh (Stream & stream, const i2p::data::PrivateKeys & keys)
	{
		const auto previous = stream.GetRemoteLeaseSet ();
		assert (previous && stream.m_RequireBlinded);
		const auto published = previous->GetPublishedTimestamp ();
		assert (!stream.InstallRemoteLeaseSet (MakeStreamLeaseSet (keys, false, published + 1)));
		assert (!stream.InstallRemoteLeaseSet (MakeStreamLeaseSet (keys, true, published - 1)));
		assert (!stream.InstallRemoteLeaseSet (MakeStreamLeaseSet (keys, true, published)));
		assert (stream.GetRemoteLeaseSet () == previous && stream.m_RequireBlinded);
		auto replacement = MakeStreamLeaseSet (keys, true, published + 1);
		assert (stream.InstallRemoteLeaseSet (replacement));
		assert (stream.GetRemoteLeaseSet () == replacement && stream.m_RequireBlinded);
	}
	static void CheckLiveHandover (Stream & stream, const i2p::data::PrivateKeys & keys)
	{
		const auto previous = stream.GetRemoteLeaseSet ();
		assert (previous && !previous->IsExpired () && stream.m_RequireBlinded);
		stream.SetStatusForTesting (eStreamStatusOpen);
		auto replacement = MakeStreamLeaseSet (keys, true, previous->GetPublishedTimestamp () + 1);
		for (const auto & reply : { std::shared_ptr<i2p::data::LeaseSet2> { }, replacement })
		{
			stream.m_IsRequestingLeaseSet = true;
			const auto generation = ++stream.m_LeaseSetRequestGeneration;
			stream.HandleRemoteLeaseSet (generation, reply);
			assert (stream.GetRemoteLeaseSet () == (reply ? replacement : previous));
			assert (stream.IsOpen () && !stream.m_IsRequestingLeaseSet && !stream.GetNumSentBytes ());
		}
	}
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
	static void CheckFinalBinding (StreamingDestination & destination, const i2p::data::PrivateKeys & keys)
	{
		std::weak_ptr<const i2p::data::LeaseSet> retired;
		{
			StreamingDestination::FinalExchange state (destination.GetOwner ()->GetService ());
			state.fin = Make (destination, 7);
			htobe32buf (state.fin->buf, 13);
			htobe32buf (state.fin->buf + 4, 17);
			auto remote = MakeStreamLeaseSet (keys, true);
			state.peer = remote->GetIdentity ();
			state.requireBlinded = true;
			state.blinded = remote;
			retired = state.lease = remote;
			remote->ExpireLease ();
			remote.reset ();
			auto sender = destination.FinalSender (state);
			assert (!retired.expired () && sender->GetRemoteLeaseSet () == retired.lock ());
			assert (!sender->HasCurrentRemoteLeaseSet ());
			assert (!sender->CanRunSendTimers ());
			const auto generation = sender->m_LeaseSetRequestGeneration;
			sender->UpdateCurrentRemoteLease ();
			assert (!sender->m_IsRequestingLeaseSet && sender->m_LeaseSetRequestGeneration == generation);
			StreamPacketOwnershipTestAccess::CheckBlindedRefresh (*sender, keys);
			sender->Terminate (false);
		}
		assert (retired.expired ());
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
		assert (!destination.AcceptOnce ([] (std::shared_ptr<Stream>) { assert (false); }));
		assert (!destination.CreateOutgoingStreamForTesting ());
		// Later compressed-input cases must use a live generation.
		destination.StartInternal ();
		assert (destination.IsStarted ());
	}
	static void CheckSavedPorts (StreamingDestination & destination, Stream & stream)
	{
		constexpr uint32_t id = 27;
		destination.SetLastPortsForTesting (100, 200);
		destination.SaveIncomingPacket (id, Make (destination));
		destination.SetLastPortsForTesting (101, 200);
		destination.SaveIncomingPacket (id, Make (destination, 1));
		destination.SetLastPortsForTesting (100, 201);
		destination.SaveIncomingPacket (id, Make (destination, 1));
		assert (destination.m_SavedPackets.at (id)->packets.size () == 1);
		stream.SetPorts (100, 201);
		destination.DrainSavedPackets (id, stream);
		assert (!stream.GetReceiveQueueSize () && destination.m_SavedPackets.empty ());
		destination.SaveIncomingPacket (id, Make (destination));
		destination.m_SavedPackets.at (id)->expiry.expires_at (std::chrono::steady_clock::now ());
		destination.DrainSavedPackets (id, stream);
		assert (!stream.GetReceiveQueueSize () && destination.m_SavedPackets.empty ());
		destination.SetLastPortsForTesting (0, 0);
	}
	static void Save (StreamingDestination & destination) { destination.SaveIncomingPacket (31, Make (destination)); }
	static size_t SavedCount (const StreamingDestination & destination) { return destination.m_SavedPackets.size (); }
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
	uint32_t receiveStreamID, uint32_t seqn, uint32_t sendStreamID = 0, uint16_t control = PACKET_FLAG_SYNCHRONIZE,
	bool includeFrom = true, size_t payloadSize = 0)
{
	auto * packet = MakeTestPacket (destination, sendStreamID, receiveStreamID, seqn, control, 0);
	const auto identity = keys.GetPublic ();
	const size_t identityLen = includeFrom ? identity->GetFullLen () : 0;
	const auto & delegation = keys.GetOfflineSignature ();
	const size_t delegationLen = includeFrom ? delegation.size () : 0;
	const size_t signatureLen = keys.GetSignatureLen ();
	const size_t delayLen = (control & PACKET_FLAG_DELAY_REQUESTED) ? 2 : 0;
	const size_t mtuLen = (control & PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED) ? 2 : 0;
	const size_t options = delayLen + identityLen + mtuLen + delegationLen + signatureLen;
	assert (22 + options <= MAX_PACKET_SIZE && payloadSize <= MAX_PACKET_SIZE - 22 - options);
	uint16_t flags = control | PACKET_FLAG_SIGNATURE_INCLUDED;
	if (includeFrom) flags |= PACKET_FLAG_FROM_INCLUDED;
	if (delegationLen) flags |= PACKET_FLAG_OFFLINE_SIGNATURE;
	htobe16buf (packet->buf + 18, flags);
	htobe16buf (packet->buf + 20, static_cast<uint16_t> (options));
	auto * from = packet->buf + 22 + delayLen;
	if (delayLen) htobe16buf (packet->buf + 22, DELAY_CHOKING_JAVA);
	if (includeFrom) assert (identity->ToBuffer (from, identityLen) == identityLen);
	auto * mtu = from + identityLen;
	if (mtuLen) htobe16buf (mtu, STREAMING_MIN_MTU);
	if (delegationLen) std::memcpy (mtu + mtuLen, delegation.data (), delegationLen);
	auto * signature = mtu + mtuLen + delegationLen;
	std::memset (signature, 0, signatureLen);
	if (payloadSize) std::memset (signature + signatureLen, 0x5a, payloadSize);
	packet->len = 22 + options + payloadSize;
	assert (keys.SignVerified ({ packet->buf, packet->len }, { signature, signatureLen }));
	return packet;
}

std::vector<uint8_t> SerializePacket (const Packet & packet)
{
	return { packet.buf, packet.buf + packet.len };
}

void TestLastAckPayload (const std::shared_ptr<StreamingDestination> & destination,
	const i2p::data::PrivateKeys & keys)
{
	using Access = StreamPacketOwnershipTestAccess;
	for (const bool peerClosed : { false, true })
	{
		auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
		Access::StageClose (*stream, keys, MakeTestPacket (*destination, 13, 17, 0, 0));
		auto * packet = peerClosed ? MakeSignedSyn (*destination, keys, 13, 1, 17, PACKET_FLAG_CLOSE, true, 3)
								 : MakeTestPacket (*destination, 17, 13, 1, 0, 3);
		stream->HandleNextPacket (packet);
		assert (stream->GetStatus () == eStreamStatusTerminated && !Access::SentPackets (*stream));
		std::array<uint8_t, 4> bytes { };
		assert (stream->ReadSome (bytes.data (), bytes.size ()) == 3);
		assert (bytes[0] == 0x5a && bytes[1] == 0x5a && bytes[2] == 0x5a && !bytes[3]);
	}
	// A malformed MTU option cannot acknowledge the last send.
	auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
	Access::StageClose (*stream, keys, MakeTestPacket (*destination, 13, 17, 0, 0));
	stream->HandleNextPacket (MakeTestPacket (*destination, 17, 13, 1, PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED, 1));
	assert (stream->GetStatus () == eStreamStatusTerminated && Access::SentPackets (*stream) == 1);
	assert (!stream->GetReceiveQueueSize ());
}

void TestSynMtuDefault (const std::shared_ptr<StreamingDestination> & destination,
	const i2p::data::PrivateKeys & keys)
{
	using Access = StreamPacketOwnershipTestAccess;
	{
		auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
		Access::SetPayloadLimit (*stream, STREAMING_MTU_RATCHETS);
		auto * syn = MakeSignedSyn (*destination, keys, 13, 0, 17, PACKET_FLAG_SYNCHRONIZE, true);
		auto releaseSyn = i2p::modern::ScopeExit ([destination, syn] { destination->DeletePacket (syn); });
		assert (Access::CheckOptions (*stream, *syn));
		// A SYN without MAX_PACKET_SIZE uses Java's DEFAULT_MAX_MESSAGE_SIZE.
		assert (stream->GetPayloadLimit () == STREAMING_MTU);
		stream->Terminate (false);
	}

	{
		auto explicitStream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
		Access::SetPayloadLimit (*explicitStream, STREAMING_MTU_RATCHETS);
		auto * explicitSyn = MakeSignedSyn (*destination, keys, 13, 0, 17,
			PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED, true);
		auto releaseExplicitSyn
			= i2p::modern::ScopeExit ([destination, explicitSyn] { destination->DeletePacket (explicitSyn); });
		assert (Access::CheckOptions (*explicitStream, *explicitSyn));
		assert (explicitStream->GetPayloadLimit () == STREAMING_MIN_MTU);
		explicitStream->Terminate (false);
	}
}

void TestSynDestination (const std::shared_ptr<StreamingDestination> & destination,
	const i2p::data::PrivateKeys & keys)
{
	auto owner = destination->GetOwner ();
	auto ratchet = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (owner.get (), true);
	const auto target = owner->GetIdentHash ();
	for (const bool matches : { false, true })
	{
		auto stream = std::make_shared<Stream> (owner->GetService (), destination);
		auto * syn = MakeSignedSyn (*destination, keys, 13, 0);
		// Sign the actual target field in both cases. The negative
		// case has a valid signature for a different destination.
		assert (syn->len <= MAX_PACKET_SIZE - 32);
		std::memmove (syn->buf + 49, syn->buf + 17, syn->len - 17);
		syn->len += 32;
		syn->buf[16] = 8;
		std::memcpy (syn->buf + 17, target.data (), 32);
		if (!matches) syn->buf[17] ^= 1;
		const auto size = keys.GetSignatureLen ();
		auto * signature = syn->buf + syn->len - size;
		std::memset (signature, 0, size);
		assert (keys.SignVerified ({ syn->buf, syn->len }, { signature, size }));
		syn->from = ratchet.get ();
		stream->HandleNextPacket (syn);
		assert (stream->GetSendStreamID () == (matches ? 13u : 0u));
		if (!matches) assert (!stream->GetRemoteIdentity () && !stream->GetNumReceivedBytes ());
		stream->Terminate (false);
	}
}

void TestLeaseSetExpiry (const std::shared_ptr<StreamingDestination> & destination,
	const i2p::data::PrivateKeys & keys)
{
	using Access = StreamPacketOwnershipTestAccess;
	using Expiry = Access::Expiry;
	StreamingDestinationPacketTestAccess::CheckFinalBinding (*destination, keys);
	{
		auto stream = std::make_shared<Stream> (
			destination->GetOwner ()->GetService (), destination, MakeStreamLeaseSet (keys, true));
		Access::CheckLiveHandover (*stream, keys);
		stream->Terminate (false);
	}
	for (const auto phase : { Expiry::BeforeReuse, Expiry::DuringWrap, Expiry::Retransmit, Expiry::Replaced })
	{
		const bool encrypted = phase != Expiry::DuringWrap;
		auto remote = MakeStreamLeaseSet (keys, encrypted);
		auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination, remote);
		// Static-key authentication also expires at the signed deadline.
		auto ratchet = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (
			destination->GetOwner ().get (), true);
		std::array<uint8_t, 32> key;
		key.fill (0x44);
		ratchet->SetRemoteStaticKey (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key.data ());
		std::unique_ptr<Packet> reset (MakeTestPacket (*destination, 17, 13, 0, PACKET_FLAG_RESET));
		auto other = std::make_shared<i2p::garlic::ECIESX25519AEADRatchetSession> (
			destination->GetOwner ().get (), true);
		other->SetRemoteStaticKey (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key.data ());
		auto different = remote->GetIdentHash ();
		different ()[0] ^= 1;
		other->SetDestination (different);
		reset->from = other.get ();
		assert (!Access::CheckOptions (*stream, *reset));
		reset->from = ratchet.get ();
		assert (Access::CheckOptions (*stream, *reset));
		Access::CheckExpiry (*stream,
			std::unique_ptr<Packet> (MakeTestPacket (*destination, 13, 17, 1, PACKET_FLAG_NO_ACK, 1)), remote, phase);
		assert (!Access::CheckOptions (*stream, *reset));
		assert (i2p::client::NeedsBlindedRefresh (stream->GetRemoteLeaseSet ().get (), remote->GetIdentHash ())
			== encrypted);
		assert (!destination->CreateNewOutgoingStream (remote));
		if (encrypted) Access::CheckBlindedRefresh (*stream, keys);
		stream->Terminate (false);
	}
}

void TestAuthenticatedOptions (const std::shared_ptr<StreamingDestination> & destination,
	const i2p::data::PrivateKeys & keys)
{
	using Access = StreamPacketOwnershipTestAccess;
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const auto first = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, now + 3600);
	const auto next = keys.CreateOfflineKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, now + 7200);
	assert (first.IsOfflineSignature () && next.IsOfflineSignature ());
	auto stream = std::make_shared<Stream> (destination->GetOwner ()->GetService (), destination);
	const auto check = [&] (const i2p::data::PrivateKeys & signing, uint16_t flags, bool from, bool corrupt)
	{
		std::unique_ptr<Packet> packet (MakeSignedSyn (*destination, signing, 13, 0, 17, flags, from));
		if (corrupt) packet->buf[packet->len - 1] ^= 1;
		const auto wire = SerializePacket (*packet);
		assert (Access::CheckOptions (*stream, *packet) == !corrupt);
		assert (SerializePacket (*packet) == wire);
	};
	constexpr uint16_t limits = PACKET_FLAG_DELAY_REQUESTED | PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED;
	const auto originalLimit = stream->GetPayloadLimit ();
	assert (originalLimit > STREAMING_MIN_MTU);
	check (first, PACKET_FLAG_SYNCHRONIZE | limits, true, true);
	assert (!stream->GetRemoteIdentity () && !Access::Verifier (*stream));
	assert (!Access::IsChoked (*stream) && stream->GetPayloadLimit () == originalLimit);
	check (first, PACKET_FLAG_SYNCHRONIZE, true, false);
	const auto identity = stream->GetRemoteIdentity ();
	const auto verifier = Access::Verifier (*stream);
	assert (identity && identity->GetIdentHash () == keys.GetPublic ()->GetIdentHash () && verifier);
	// A route without an offline key must preserve the delegation
	// established by the peer's signed SYN.
	Access::CheckRefresh (*stream, MakeStreamLeaseSet (keys, false), MakeSignedSyn (*destination, keys, 17, 0, 13));
	assert (Access::Verifier (*stream) == verifier);
	// A new, valid delegation with a bad packet signature cannot replace the
	// old verifier, lower the MTU or change the connection's delay policy.
	check (next, PACKET_FLAG_RESET | limits, true, true);
	assert (stream->GetRemoteIdentity () == identity && Access::Verifier (*stream) == verifier);
	assert (!Access::IsChoked (*stream) && stream->GetPayloadLimit () == originalLimit);
	check (first, 0, false, true);
	check (first, 0, false, false);
	// A packet with an explicit FROM can use the destination key, while
	// packets without FROM still use the established delegation.
	check (keys, 0, true, false);
	assert (Access::Verifier (*stream) == verifier);
	check (first, 0, false, false);
	check (next, PACKET_FLAG_SYNCHRONIZE | limits, true, false);
	assert (Access::Verifier (*stream) && Access::Verifier (*stream) != verifier);
	assert (Access::IsChoked (*stream) && stream->GetPayloadLimit () == STREAMING_MIN_MTU);
	// Once the peer ID is committed, an authenticated ACK or
	// retransmission carries authority only for its own packet.
	stream->SetStreamIDsForTesting (13, 17);
	const auto established = Access::Verifier (*stream);
	check (first, 0, true, false);
	check (first, PACKET_FLAG_SYNCHRONIZE, true, false);
	assert (Access::Verifier (*stream) == established);
	check (next, PACKET_FLAG_CLOSE, false, false);
	stream->Terminate (false);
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
	const std::array<uint8_t, MAX_PACKET_SIZE + 1> tooLarge { };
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
	TestLeaseSetExpiry (destination, ownerKeys);
	TestAuthenticatedOptions (destination, ownerKeys);
	TestLastAckPayload (destination, ownerKeys);
	TestSynMtuDefault (destination, ownerKeys);
	TestSynDestination (destination, ownerKeys);

	// A SAM CONNECT must not observe success on an early ACK, out-of-order
	// data, refusal or failed SYN verification. Only the valid SYN commits
	// the peer ID. A saved packet with a different ID stays undelivered.
	for (const auto outcome : { PACKET_FLAG_SYNCHRONIZE, PACKET_FLAG_RESET, uint16_t (0) })
	{
		constexpr uint32_t peer = 0x01020306;
		auto stream = destination->CreateOutgoingStreamForTesting ();
		assert (stream);
		stream->SetStatusForTesting (eStreamStatusOpen);
		const auto local = stream->GetRecvStreamID ();
		StreamAccess::AwaitFirstAck (*stream, MakeTestPacket (*destination, peer, local, 0, 0));
		stream->HandleNextPacket (MakeTestPacket (*destination, local, peer + 1, 0, 0));
		stream->HandleNextPacket (MakeTestPacket (*destination, local, peer + 1, 1, PACKET_FLAG_NO_ACK, 1));
		const auto deadline = StreamAccess::AckGeneration (*stream);
		// Duplicates and later packets cannot postpone the SYN.
		// A mismatched ID beyond a gap must leave with the batch.
		stream->HandleNextPacket (MakeTestPacket (*destination, local, peer + 1, 1, PACKET_FLAG_NO_ACK, 1));
		stream->HandleNextPacket (MakeTestPacket (*destination, local, peer + 1, 3, PACKET_FLAG_NO_ACK, 1));
		StreamAccess::CheckPreSynAck (*stream);
		assert (StreamAccess::AckGeneration (*stream) == deadline);
		assert (!stream->IsEstablished () && !stream->GetSendStreamID ());
		assert (StreamAccess::SentPackets (*stream) == 1);
		assert (StreamAccess::LastReceived (*stream) == -1 && StreamAccess::SavedPackets (*stream) == 2);
		auto * response = MakeSignedSyn (*destination, ownerKeys, peer, 0, local,
			outcome ? outcome : PACKET_FLAG_SYNCHRONIZE);
		if (!outcome) response->buf[response->len - 1] ^= 1;
		stream->HandleNextPacket (response);
		const bool established = outcome == PACKET_FLAG_SYNCHRONIZE;
		assert (stream->IsEstablished () == established);
		assert (StreamAccess::SentPackets (*stream) == (established ? 0u : 1u));
		if (!outcome) assert (!stream->GetRemoteIdentity ());
		assert (stream->GetSendStreamID () == (established ? peer : 0));
		assert (!stream->GetReceiveQueueSize ());
		if (established)
		{
			assert (StreamAccess::LastReceived (*stream) == 0 && !StreamAccess::SavedPackets (*stream));
			assert (StreamAccess::AckGeneration (*stream) != deadline);
			// Once connected, both a retransmitted SYNACK and an explicit
			// signed ACK must pass verification before consuming a send.
			StreamAccess::AwaitFirstAck (*stream, MakeTestPacket (*destination, peer, local, 0, 0));
			stream->HandleNextPacket (MakeTestPacket (*destination, 0, peer, 0, 0));
			assert (StreamAccess::SentPackets (*stream) == 1);
			stream->HandleNextPacket (MakeTestPacket (*destination, local, peer, 0, PACKET_FLAG_DELAY_REQUESTED));
			assert (StreamAccess::SentPackets (*stream) == 1 && stream->GetStatus () == eStreamStatusOpen);
			auto * shifted = MakeSignedSyn (*destination, ownerKeys, peer, 0, local, 0, false);
			shifted->offset = 1;
			stream->HandleNextPacket (shifted);
			assert (StreamAccess::SentPackets (*stream) == 1 && stream->GetStatus () == eStreamStatusOpen);
			auto * badSyn = MakeSignedSyn (*destination, ownerKeys, peer, 0, local);
			badSyn->buf[badSyn->len - 1] ^= 1;
			stream->HandleNextPacket (badSyn);
			assert (StreamAccess::SentPackets (*stream) == 1 && stream->GetStatus () == eStreamStatusOpen);
			auto * badAck = MakeSignedSyn (*destination, ownerKeys, peer, 0, local, 0, false);
			badAck->buf[badAck->len - 1] ^= 1;
			stream->HandleNextPacket (badAck);
			assert (StreamAccess::SentPackets (*stream) == 1 && stream->GetStatus () == eStreamStatusOpen);
			stream->HandleNextPacket (MakeSignedSyn (*destination, ownerKeys, peer, 0, local, 0, false));
			assert (!StreamAccess::SentPackets (*stream) && stream->GetStatus () == eStreamStatusOpen);
			stream->HandleNextPacket (MakeTestPacket (*destination, local, peer + 1, 1, PACKET_FLAG_NO_ACK, 1));
			assert (!stream->GetReceiveQueueSize ());
			stream->SetPorts (100, 200);
			destination->SetLastPortsForTesting (100, 201);
			Access::Dispatch (*destination, MakeTestPacket (*destination, local, peer, 1, PACKET_FLAG_NO_ACK, 1));
			destination->SetLastPortsForTesting (101, 200);
			Access::Dispatch (*destination, MakeTestPacket (*destination, local, peer, 1, PACKET_FLAG_NO_ACK, 1));
			assert (!stream->GetReceiveQueueSize ());
			destination->SetLastPortsForTesting (100, 200);
			Access::Dispatch (*destination, MakeTestPacket (*destination, local, peer, 1, PACKET_FLAG_NO_ACK, 1));
			assert (stream->GetReceiveQueueSize () == 1);
			destination->SetLastPortsForTesting (0, 0);
			// A signed RESET must name the local stream even if an
			// incoming peer ID would otherwise resolve to this object.
			stream->HandleNextPacket (MakeSignedSyn (*destination, ownerKeys, peer, 0, 0, PACKET_FLAG_RESET));
			assert (stream->GetStatus () == eStreamStatusOpen);
			stream->HandleNextPacket (MakeSignedSyn (*destination, ownerKeys, peer, 0, local, PACKET_FLAG_RESET));
			stream->HandleNextPacket (MakeTestPacket (*destination, local, peer, 2, PACKET_FLAG_NO_ACK, 1));
			assert (stream->GetReceiveQueueSize () == 1);
		}
		assert (stream->GetStatus () == (outcome ? eStreamStatusReset : eStreamStatusTerminated));
		stream->Terminate ();
	}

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
		// The uncached incoming peer queued a failed LeaseSet completion.
		// Observe the state before any new work posted by that callback.
		boost::asio::post (*service,
			[accepted] { assert (accepted->GetStatus () == eStreamStatusTerminated); });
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
		auto * existingSyn = MakeTestPacket (
			*destination, existing->GetRecvStreamID (), 0x04000001, 1, PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_NO_ACK, 0);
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
		auto * directSyn = MakeTestPacket (
			*destination, existing->GetRecvStreamID (), 0x04000002, 1, PACKET_FLAG_SYNCHRONIZE | PACKET_FLAG_NO_ACK, 0);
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
	i2p::test::DrainReadyHandlers (*service);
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
	{
		auto stream = std::make_shared<Stream> (*service, destination);
		Access::CheckSavedPorts (*destination, *stream);
	}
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

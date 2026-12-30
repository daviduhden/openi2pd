/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercises ACK and UDP read authority without a router. Socket checks
 * use loopback only; retained handlers model queued timer completions.
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <limits>
#include <future>
#include <thread>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>
#include <boost/system/system_error.hpp>
#include "UDPTunnel.h"
#include "BlindCache.h"
#include "Blinding.h"
#include "ClientContext.h"
#include "I2PEndian.h"
#include "I2NPProtocol.h"
#include "LeaseSet.h"
#include "NetDb.hpp"
#include "Timestamp.h"
#include "Tunnel.h"

namespace i2p::client
{
struct TunnelInventoryTestAccess
{
	static void Check (const std::shared_ptr<ClientDestination> & destination)
	{
		using boost::asio::ip::address_v4;
		using boost::asio::ip::udp;
		ClientContext registry;
		const auto key = std::make_pair (destination->GetIdentHash (), 1);
		{
			ClientContext tls;
			auto & current = tls.m_ServerTunnels[key];
			assert (tls.BackendTLSStatus (std::string (32, '0')).empty ());
			auto installServer = [&]
			{ current = std::make_shared<I2PServerTunnel> ("site", "127.0.0.1", 8080, destination, 1, false); };
			installServer ();
			const auto ticket = tls.TunnelInventory ().at (0).ticket;
			assert (tls.BackendTLSStatus (ticket) == "backend|off|idle");
			current->Start ();
			assert (tls.BackendTLSStatus (ticket).empty ());
			const auto live = tls.TunnelInventory ().at (0).ticket;
			assert (live != ticket && tls.BackendTLSStatus (live) == "backend|off|idle");
			current->Stop (true);
			assert (tls.BackendTLSStatus (live).empty ());
			const auto retired = tls.TunnelInventory ().at (0).ticket;
			auto original = current;
			installServer ();
			assert (tls.BackendTLSStatus (retired).empty ());
			const auto & stale = tls.m_ServiceTickets.at ("site");
			assert (!stale.Matches (std::shared_ptr<I2PServerTunnel> (original, current.get ()), false));
			assert (!stale.Matches (std::shared_ptr<I2PServerTunnel> (current, original.get ()), false));
			original.reset ();
			assert (stale.owner.expired () && tls.BackendTLSStatus (retired).empty ());
			const auto replacement = tls.TunnelInventory ().at (0).ticket;
			assert (replacement != retired && tls.BackendTLSStatus (replacement) == "backend|off|idle");
		}
		auto install = [&] (const char * name)
		{
			registry.m_ServerForwards[key] = std::make_shared<I2PUDPServerTunnel> (
				name, destination, address_v4::loopback (), udp::endpoint (address_v4::loopback (), 1), 1, false);
		};
		install ("server");
		const auto first = registry.TunnelInventory ().at (0);
		assert (first.kind == "udpserver" && first.controllable && !first.running);
		assert (first.ticket == registry.TunnelInventory ().at (0).ticket);
		assert (registry.SetTunnelState (first.ticket, true));
		assert (!registry.SetTunnelState (first.ticket, false));
		const auto active = registry.TunnelInventory ().at (0);
		assert (active.running && registry.SetTunnelState (active.ticket, false));
		assert (!registry.SetTunnelState (first.ticket, true));
		const auto paused = registry.TunnelInventory ().at (0);
		assert (!paused.running && registry.SetTunnelState (paused.ticket, true));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
		const auto old = registry.TunnelInventory ().at (0);
		install ("server");
		assert (!registry.SetTunnelState (old.ticket, true));
		install ("successor");
		const auto successor = registry.TunnelInventory ().at (0);
		assert (successor.name == "successor");
		using Action = ClientContext::TunnelAction;
		const std::array<std::string_view, 2> duplicate { successor.ticket, successor.ticket };
		assert (registry.ApplyTunnelBatch (duplicate, Action::Start).empty ());
		const std::array<std::string_view, 2> selected { old.ticket, successor.ticket };
		assert (registry.ApplyTunnelBatch (selected, Action::Restart) == "ss");
		assert (registry.ApplyTunnelBatch (selected, Action::Start) == "sa");
		assert (registry.ApplyTunnelBatch (selected, Action::Stop) == "ss");
		const auto running = registry.TunnelInventory ().at (0);
		const std::array<std::string_view, 1> restart { running.ticket };
		assert (registry.ApplyTunnelBatch (restart, Action::Restart) == "a");
		assert (registry.ApplyTunnelBatch (restart, Action::Restart) == "s");
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
		// Occupied listener between two valid starts. Each UDP
		// entry uses its own destination, including the late one.
		{
			ClientContext batch;
			auto & io = destination->GetService ();
			auto makeDestination = [&]
			{
				auto keys = i2p::data::PrivateKeys::CreateRandomKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
					i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
				return std::make_shared<ClientDestination> (io, keys, false);
			};
			auto addServer = [&] (const char * name)
			{
				auto owner = makeDestination ();
				batch.m_ServerForwards[{ owner->GetIdentHash (), 1 }] = std::make_shared<I2PUDPServerTunnel> (
					name, owner, address_v4::loopback (), udp::endpoint (address_v4::loopback (), 1), 1, false);
				return owner;
			};
			auto a = addServer ("a");
			auto b = makeDestination ();
			auto c = addServer ("c");
			udp::socket held (io, udp::endpoint (address_v4::loopback (), 0));
			auto occupied = held.local_endpoint ();
			batch.m_ClientForwards[occupied] = std::make_shared<I2PUDPClientTunnel> (
				"b", "unused.i2p", occupied, b, 1, false, i2p::datagram::eDatagramV3);
			const auto snapshot = batch.TunnelInventory ();
			const std::array<std::string_view, 3> group { snapshot.at (0).ticket, snapshot.at (1).ticket,
				snapshot.at (2).ticket };
			auto d = addServer ("d");
			assert (batch.ApplyTunnelBatch (group, Action::Start) == "afa");
			assert (batch.ApplyTunnelBatch (group, Action::Start) == "sss");
			const auto after = batch.TunnelInventory ();
			assert (!after.at (3).running);
			assert (batch.SetTunnelState (after.at (0).ticket, false));
			assert (batch.SetTunnelState (after.at (2).ticket, false));
			for (auto & owner : { a, b, c, d }) owner->Stop ();
		}
		udp::endpoint bind (address_v4::loopback (), 0);
		registry.m_ClientForwards[bind] = std::make_shared<I2PUDPClientTunnel> (
			"client", "unused.i2p", bind, destination, 1, false, i2p::datagram::eDatagramV3);
		const auto mixed = registry.TunnelInventory ();
		assert (mixed.size () == 2 && mixed.front ().kind == "udpclient");
		assert (!mixed.front ().controllable && !mixed.back ().controllable);
		assert (!registry.SetTunnelState (mixed.front ().ticket, true));
		registry.m_ClientForwards.clear ();
		auto & firstOwner = registry.m_ServerForwards.at (key);
		const auto single = registry.TunnelInventory ().at (0);
		const auto peerKey = std::make_pair (destination->GetIdentHash (), 2);
		auto secondOwner = std::make_shared<I2PUDPServerTunnel> (
			"z", destination, address_v4::loopback (), udp::endpoint (address_v4::loopback (), 2), 2, false);
		registry.m_ServerForwards[peerKey] = secondOwner;
		const auto pair = registry.TunnelInventory ();
		assert (pair.size () == 2 && pair[0].controllable && pair[1].controllable);
		assert (single.ticket != pair[0].ticket && !registry.SetTunnelState (pair[0].ticket, true));
		const std::array<std::string_view, 2> both { pair[0].ticket, pair[1].ticket };
		assert (registry.ApplyTunnelBatch (both, Action::Start) == "aa");
		const auto live = registry.TunnelInventory ();
		const std::array<std::string_view, 2> outdated { live[0].ticket, live[1].ticket };
		secondOwner->Stop ();
		secondOwner->Start ();
		assert (registry.ApplyTunnelBatch (outdated, Action::Stop) == "ss");
		assert (firstOwner->IsRunning () && secondOwner->IsRunning ());
		const auto refreshed = registry.TunnelInventory ();
		const std::array<std::string_view, 2> current { refreshed[0].ticket, refreshed[1].ticket };
		assert (registry.ApplyTunnelBatch (current, Action::Restart) == "aa");
		const auto finalPair = registry.TunnelInventory ();
		const std::array<std::string_view, 2> withdrawn { finalPair[0].ticket, finalPair[1].ticket };
		{
			std::lock_guard gate (registry.m_TunnelLifecycle);
			registry.m_ServerForwards.erase (peerKey);
		}
		assert (registry.ApplyTunnelBatch (withdrawn, Action::Stop) == "ss");
		assert (firstOwner->IsRunning () && secondOwner->IsRunning ());
		secondOwner->Stop ();
		secondOwner.reset ();
		assert (!registry.SetTunnelState (withdrawn[0], false));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));

		// An unrelated raw slot blocks both acquisitions. Releasing
		// the conflict must suffice for a clean subsequent start.
		auto datagrams = destination->CreateDatagramDestination (false);
		auto conflict = datagrams->SetRawReceiver ([] (auto...) { }, 1);
		assert (!registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, true));
		assert (conflict && conflict.Reset ());
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, true));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
	}
};

struct LeaseSetLookupTestAccess
{
	static LeaseSetDestination::BlindedLookup At (LeaseSetDestination & destination,
		std::shared_ptr<const data::BlindedPublicKey> target, uint32_t timestamp)
	{
		destination.StartPublishing ();
		return { destination, std::move (target), destination.ReplyKeyGeneration (), timestamp };
	}

	static void Install (LeaseSetDestination & destination, const data::IdentHash & store,
		const std::shared_ptr<data::LeaseSet2> & record)
	{
		std::lock_guard lock (destination.m_RemoteLeaseSetsMutex);
		destination.InstallRemoteLeaseSetLocked (store, record, { });
	}

	static void Retire (LeaseSetDestination & destination) { destination.StopPublishing (); }
};

struct UDPPeriodicTestAccess
{
	static void CheckBlindedReply ()
	{
		using namespace i2p::data;
		using Access = LeaseSetLookupTestAccess;
		boost::asio::io_context io;
		auto local = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto peer = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<ClientDestination> (io, local, false);
		auto client = std::make_shared<I2PUDPClientTunnel> ("blinded", "unused.i2p", boost::asio::ip::udp::endpoint { },
			owner, 0, false, i2p::datagram::eDatagramV3);
		Activate (*client);
		const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		key->pub.assign (32, 0x44);
		auto inbound = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
		inbound->SetCreationTime (now);
		auto inner = std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_STANDARD_LEASESET2, peer,
			LocalLeaseSet2::EncryptionKeys { key }, std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> { inbound },
			true, now, true);
		LocalEncryptedLeaseSet2 outer (inner, peer);
		assert (outer.GetBuffer () && outer.GetBufferLen ());
		auto target = std::make_shared<BlindedPublicKey> (peer.GetPublic ());
		auto open = [&] { return std::make_shared<LeaseSet2> (outer.GetBuffer (), outer.GetBufferLen (), target); };
		auto remote = open ();
		assert (remote->HasEncryptedOuter () && !remote->IsExpired ());
		// Pin the actual publication day even if this fixture spans midnight.
		const auto published = remote->GetPublishedTimestamp ();
		const auto lookup = Access::At (*owner, target, published);
		assert (lookup.StoreHash () == outer.GetStoreHash ());
		Access::Install (*owner, lookup.StoreHash (), remote);
		assert (client->AcceptBlindedReply (lookup, false, remote));
		assert (!client->AcceptBlindedReply (lookup, true, remote));
		auto restricted = std::make_shared<BlindedPublicKey> (peer.GetPublic (), true);
		assert (!client->AcceptBlindedReply (Access::At (*owner, restricted, published), false, remote));
		assert (!client->AcceptBlindedReply (Access::At (*owner, target, published - 86400), false, remote));
		// A byte-identical replacement is a different cached snapshot.
		auto replacement = open ();
		Access::Install (*owner, lookup.StoreHash (), replacement);
		assert (!client->AcceptBlindedReply (lookup, false, remote));
		assert (client->AcceptBlindedReply (lookup, false, replacement));
		// Credential policy can change while the resolver is waking,
		// without replacing the record in the destination's cache.
		BlindCacheUpdate update;
		update.destination = peer.GetPublic ();
		update.unblindedKey.type = update.destination->GetSigningKeyType ();
		assert (update.destination->GetSigningPublicKeyLen () == update.unblindedKey.publicKey.size ());
		std::copy_n (update.destination->GetSigningPublicKeyBuffer (), update.unblindedKey.publicKey.size (),
			update.unblindedKey.publicKey.begin ());
		update.secretRequired = true;
		assert (netdb.AddBlindingInfo (update));
		assert (!client->AcceptBlindedReply (lookup, false, replacement));
		netdb.ClearBlindingInfos ();
		assert (client->AcceptBlindedReply (lookup, false, replacement));
		Access::Retire (*owner);
		const auto current = Access::At (*owner, target, published);
		assert (!client->AcceptBlindedReply (lookup, false, replacement));
		assert (client->AcceptBlindedReply (current, false, replacement));
		client->Stop ();
		assert (!client->AcceptBlindedReply (current, false, replacement));
	}

	struct Frame
	{
		uint16_t from, to;
		uint8_t protocol;
		uint32_t sequence = 0, ack = 0;
		size_t bytes = 0;
	};

	static Frame Decode (const i2p::I2NPMessage & msg)
	{
		// The fixtures use stored gzip blocks. The member carries
		// I2CP ports and protocol even on an empty control packet.
		assert (msg.GetTypeID () == i2p::eI2NPData && msg.GetPayloadLength () >= 4 + 23);
		const auto member = msg.GetPayload () + 4;
		assert (member[10] == 1);
		const auto len = static_cast<size_t> (bufle16toh (member + 11));
		assert (len + 4 + 23 == msg.GetPayloadLength ());
		Frame result { bufbe16toh (member + 4), bufbe16toh (member + 6), member[9] };
		size_t offset = 0;
		if (result.protocol == PROTOCOL_TYPE_DATAGRAM3)
		{
			const auto body = member + 15;
			assert (len >= 34);
			offset = 34;
			if (body[33] & i2p::datagram::DATAGRAM3_FLAG_OPTIONS)
			{
				i2p::util::Mapping options;
				assert (i2p::datagram::ParseDatagramOptions (options, body, len, offset));
				options.Get ("seqn", result.sequence);
				options.Get ("acked", result.ack);
			}
		}
		result.bytes = len - offset;
		return result;
	}

	static void TimeoutAt (UDPConnection & connection, uint64_t now)
	{
		std::lock_guard lock (connection.m_AckAdmission->mutex);
		assert (connection.m_AckAdmission->wait);
		connection.CancelAckTimerLocked ();
		connection.ProbeLocked (now);
	}

	static void CheckWindowAndProbes ()
	{
		using namespace i2p::datagram;
		using boost::asio::ip::address_v4;
		using boost::asio::ip::udp;
		boost::asio::io_context io;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto owner = std::make_shared<ClientDestination> (io, keys, false);
		auto peerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		const auto peer = peerKeys.GetPublic ();
		const auto & identity = peer->GetIdentHash ();
		const udp::endpoint local (address_v4::loopback (), 0);
		const udp::endpoint first (local.address (), 8020), second (local.address (), 8021);
		auto client = std::make_shared<I2PUDPClientTunnel> ("window", "unused.i2p", local, owner, 0, false, eDatagramV3);
		Activate (*client);
		client->Identity = identity;
		client->isIdentity = true;
		// A paused executor keeps the lookup pending. Refused queue
		// admission cannot authorize replies to a new local port.
		auto datagrams = std::make_shared<DatagramDestination> (owner, false, eDatagramV1);
		client->m_Destination = datagrams;
		auto session = datagrams->GetSession (identity);
		assert (session && session->GetVersion () == eDatagramV1);
		for (size_t i = 0; i < DATAGRAM_SEND_QUEUE_MAX_SIZE; ++i)
			assert (session->SendMsg (std::make_shared<i2p::I2NPMessage> ()));
		assert (session->GetSendQueueSizeForTesting () == DATAGRAM_SEND_QUEUE_MAX_SIZE);
		std::array<uint8_t, 3> data { 1, 0, 3 };
		client->ForwardLocalDatagram (data, data.size (), first);
		assert (client->GetSessions ().empty () && !client->m_LastSession);
		auto rejected = client->SelectLocal (first, i2p::util::GetMonotonicMilliseconds ());
		assert (rejected && !rejected->SendPacket (session, data, eDatagramV3, 10, true));
		assert (!rejected->m_AckAdmission->wait && rejected->m_UnackedDatagrams.empty ());
		assert (rejected->m_IsSendingAllowed && rejected->m_NextSendPacketNum == 1);
		session->Stop ();
		std::vector<Frame> sent;
		session->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg) { sent.push_back (Decode (msg)); });
		// The Java UDP server base accepts only protocol 17. Even
		// a second packet in the same drain must carry its signature.
		assert (rejected->SendPacket (session, data, eDatagramV1, 10, true));
		assert (rejected->SendPacket (session, data, eDatagramV1, 10, true));
		assert (sent.size () == 2 && !rejected->m_AckAdmission->wait);
		for (const auto & frame : sent)
		{
			assert (frame.protocol == PROTOCOL_TYPE_DATAGRAM && frame.from == first.port () && !frame.to);
			assert (frame.bytes == keys.GetPublic ()->GetFullLen () + keys.GetSignatureLen () + data.size ());
		}
		std::vector<uint8_t> tooLarge (DATAGRAM_MAX_WIRE_SIZE);
		assert (!rejected->SendPacket (session, tooLarge, eDatagramV1, 11, true));
		assert (sent.size () == 2 && rejected->m_NextSendPacketNum == 3);
		rejected->ResetWindow ();
		assert (rejected->SendPacket (session, data, eDatagramV2, 20, true));
		assert (rejected->SendPacket (session, data, eDatagramV2, 20, true));
		assert (sent.size () == 4 && sent[2].protocol == PROTOCOL_TYPE_DATAGRAM2);
		assert (sent.back ().protocol == PROTOCOL_TYPE_RAW && sent.back ().bytes == data.size ());
		assert (!rejected->m_AckAdmission->wait && rejected->m_IsSendingAllowed);
		sent.clear ();
		client->ForwardLocalDatagram (data, data.size (), first);
		client->ForwardLocalDatagram (data, data.size (), second);
		auto a = client->FindConversation (&identity, 0, first.port ());
		auto b = client->FindConversation (&identity, 0, second.port ());
		assert (a && b && a != b && !a->m_IsSendingAllowed && !b->m_IsSendingAllowed);
		assert (sent.size () == 2 && sent[0].from == first.port () && sent[1].from == second.port ());
		for (const auto & frame : sent)
			assert (frame.protocol == PROTOCOL_TYPE_DATAGRAM3 && !frame.to && frame.sequence == 1 && frame.bytes == 3);
		const auto now = a->lastActivity;
		assert (!a->SendPacket (session, data, eDatagramV3, now + 1, true));
		i2p::util::Mapping valid { { "acked", "1" } };
		i2p::util::Mapping malformed { { "acked", "1x" } };
		i2p::util::Mapping future { { "acked", "2" } };
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, first.port (), nullptr, 0, &malformed);
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, first.port (), nullptr, 0, &future);
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 1, first.port (), nullptr, 0, &valid);
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM2, 0, first.port (), nullptr, 0, &valid);
		client->HandleRecvFromI2P (*owner->GetIdentity (), PROTOCOL_TYPE_DATAGRAM3, 0, first.port (), nullptr, 0, &valid);
		assert (!a->m_IsSendingAllowed && !b->m_IsSendingAllowed && sent.size () == 2);
		TimeoutAt (*a, now + 1000);
		assert (sent.size () == 3 && sent.back ().sequence == 2 && !sent.back ().bytes);
		assert (sent.back ().from == first.port () && !sent.back ().to && !sent.back ().ack);
		assert (a->m_UnackedDatagrams.size () == 1 && a->m_AckAdmission->wait);
		const auto probe = a->m_ProbeCanceled;
		assert (probe && !probe->load ());
		assert (a->SendPacket (session, data, eDatagramV3, now + 2950, true));
		assert (sent.back ().sequence == 3);
		// An ACK was just requested by the payload. Keep timing
		// the window without emitting a redundant empty request.
		TimeoutAt (*a, now + 3000);
		assert (sent.size () == 4 && !probe->load () && a->m_AckAdmission->wait);
		// A late probe ACK must leave the later request outstanding.
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, first.port (), nullptr, 0, &future);
		assert (a->m_IsSendingAllowed && !b->m_IsSendingAllowed);
		assert (probe->load () && !a->m_ProbeCanceled && !a->m_Canceled->load ());
		assert (a->m_UnackedDatagrams.size () == 1 && a->m_UnackedDatagrams.front ().first == 3);
		a->Acked (1);
		assert (a->m_UnackedDatagrams.size () == 1);
		a->Acked (3);
		assert (a->m_UnackedDatagrams.empty () && !a->m_AckAdmission->wait);
		// Reply to the addressed port even when the most recent
		// admitted local packet came from a different one.
		i2p::util::Mapping request { { "seqn", "7" }, { "flags", "2" } };
		client->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, first.port (), nullptr, 0, &request);
		assert (sent.back ().from == first.port () && !sent.back ().to && sent.back ().ack == 7);
		assert (!sent.back ().sequence && !sent.back ().bytes && client->m_LastSession == b);
		const auto before = sent.size ();
		TimeoutAt (*b, b->lastActivity + I2P_UDP_MAX_UNACKED_DATAGRAM_TIME);
		assert (b->m_UnackedDatagrams.empty () && !b->m_AckAdmission->wait && !b->m_AckTimerSeqn);
		assert (sent.size () == before && b->m_IsFirstPacket && b->m_IsSendingAllowed);
		client->m_KeepAliveInterval = 121;
		const auto deadline = b->lastActivity + 121000;
		assert (!client->ExpiredLocked (*b, deadline, I2P_UDP_SESSION_TIMEOUT));
		assert (client->ExpiredLocked (*a, deadline, I2P_UDP_SESSION_TIMEOUT));
		client->SendKeepAliveAt (deadline - 1);
		assert (sent.size () == before);
		client->SendKeepAliveAt (deadline);
		client->SendKeepAliveAt (deadline);
		assert (sent.size () == before + 1 && sent.back ().from == second.port () && !sent.back ().to);
		assert (!sent.back ().sequence && !sent.back ().bytes && !b->m_AckAdmission->wait);
		assert (b->SendPacket (session, data, eDatagramV3, deadline + 1, true));
		assert (sent.back ().sequence == 2 && !b->m_IsSendingAllowed);

		// A send and a cumulative ACK can both cross the wrap. The
		// outstanding window still measures distance without zero.
		constexpr auto last = std::numeric_limits<uint32_t>::max ();
		a->m_NextSendPacketNum = last;
		assert (a->SendPacket (session, data, eDatagramV3, now + 4000, true));
		assert (a->m_NextSendPacketNum == 1 && !a->IsWindowFull ());
		assert (a->SendPacket (session, data, eDatagramV3, now + 4200, true));
		assert (a->m_UnackedDatagrams.size () == 2 && sent.back ().sequence == 1);
		a->Acked (1);
		assert (a->m_UnackedDatagrams.empty () && !a->m_AckAdmission->wait);
		a->m_UnackedDatagrams.emplace_back (last, now);
		a->m_NextSendPacketNum = static_cast<uint32_t> (a->GetMaxNumUnackedDatagrams ());
		assert (a->IsWindowFull ());
		--a->m_NextSendPacketNum;
		assert (!a->IsWindowFull ());
		a->UpdateSendRate (last, now + 4500);
		assert (a->GetMaxNumUnackedDatagrams () <= I2P_UDP_MAX_NUM_UNACKED_DATAGRAMS);
		// A paused LeaseSet request can outlive a sender. Stopping
		// that route revokes pending traffic on the shared destination.
		session->SetSendObserverForTesting (nullptr);
		client->ForwardLocalDatagram (data, data.size (), { local.address (), 8022 });
		auto pending = client->m_LastSession;
		assert (pending && pending->LocalPort == 8022 && session->GetSendQueueSizeForTesting () == 1);
		TimeoutAt (*pending, pending->lastActivity + 1000);
		assert (session->GetSendQueueSizeForTesting () == 2);
		const auto replaced = pending->m_ProbeCanceled;
		TimeoutAt (*pending, pending->lastActivity + 3000);
		assert (replaced && replaced->load () && session->GetSendQueueSizeForTesting () == 2);
		pending->Acked (1);
		datagrams->FlushSendQueue (session);
		assert (!pending->m_ProbeCanceled && session->GetSendQueueSizeForTesting () == 1);
		assert (!pending->m_Canceled->load ());
		client->Stop ();
		assert (pending->m_Canceled->load () && !b->m_AckAdmission->wait && b->m_AckAdmission->stopRequested.load ());
		datagrams->FlushSendQueue (session);
		assert (!session->GetSendQueueSizeForTesting () && !session->GetNumDroppedNoPath ());
		datagrams->Stop ();
	}

	static void CheckPortOwnership (const std::shared_ptr<ClientDestination> & destination)
	{
		using boost::asio::ip::address_v4;
		using boost::asio::ip::udp;
		const udp::endpoint local (address_v4::loopback (), 0);
		// Isolate the loopback sink from the paused destination.
		// No forwarding test should target an unrelated local service.
		boost::asio::io_context loopback;
		udp::socket sink (loopback, local);
		const auto service = sink.local_endpoint ();
		const uint8_t sample = 1;
		auto receive = [&] (udp::endpoint expected)
		{
			struct Packet
			{
				std::array<uint8_t, 2> data { };
				udp::endpoint sender;
			};
			auto packet = std::make_shared<Packet> ();
			if (loopback.stopped ()) loopback.restart ();
			sink.async_receive_from (boost::asio::buffer (packet->data), packet->sender,
				[packet, expected] (const boost::system::error_code & ec, size_t count)
				{
					assert (!ec && count == 1 && packet->sender == expected);
				});
			const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
			const auto completed = loopback.run_one_until (deadline);
			assert (completed == 1 && packet->data[0] == sample);
		};
		const auto first = destination->GetIdentHash ();
		auto second = first;
		second ()[31] ^= 1; // equal first word, distinct full identity
		const auto datagrams = destination->GetDatagramDestination ();
		assert (datagrams && !datagrams->FindSession (second));
		auto server = std::make_shared<I2PUDPServerTunnel> (
			"ownership", destination, local.address (), service, 7, false);
		Activate (*server);
		auto a = std::make_shared<UDPSession> (local, destination, service, first, 7, 0);
		auto b = std::make_shared<UDPSession> (local, destination, service, second, 7, 0);
		const auto key = server->GetSessionIndex (0, 7);
		server->m_Sessions.emplace (key, a);
		assert (server->FindSessionLocked (nullptr, 0, 7) == a);
		assert (!server->FindSessionLocked (&second, 0, 7));
		assert (!server->FindSessionLocked (&first, 7, 0));
		a->LastActivity.store (std::numeric_limits<uint64_t>::max ());
		server->HandleRecvFromI2PRaw (nullptr, PROTOCOL_TYPE_RAW, 0, 7, &sample, 1);
		receive (a->BoundEndpoint);
		assert (a->LastActivity.load () == std::numeric_limits<uint64_t>::max () && !a->m_LastReceivedTime);
		server->m_Sessions.emplace (key, b);
		assert (server->FindSessionLocked (&second, 0, 7) == b);
		assert (!server->FindSessionLocked (nullptr, 0, 7));
		server->HandleRecvFromI2PRaw (&second, PROTOCOL_TYPE_RAW, 0, 7, &sample, 1);
		receive (b->BoundEndpoint);
		assert (server->ObtainUDPSession (*destination->GetIdentity (), 7, 0) == a);
		assert (server->m_Sessions.size () == 2);
		assert (a->LocalPort == 7 && a->RemotePort == 0);
		const auto peer = destination->GetIdentity ();
		auto session = datagrams->GetSession (first);
		assert (session);
		std::vector<Frame> sent;
		session->SetSendObserverForTesting ([&] (const i2p::I2NPMessage & msg) { sent.push_back (Decode (msg)); });
		i2p::util::Mapping request { { "seqn", "7" }, { "flags", "2" } };
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, 7, nullptr, 0, nullptr);
		const auto previous = a->m_Canceled;
		a->LastActivity.store (std::numeric_limits<uint64_t>::max ());
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, 8, nullptr, 0, &request);
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 1, 7, nullptr, 0, &request);
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM2, 0, 7, nullptr, 0, &request);
		assert (sent.empty () && server->m_Sessions.size () == 2 && !previous->load ());
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM3, 0, 7, nullptr, 0, &request);
		assert (sent.size () == 1 && sent.front ().protocol == PROTOCOL_TYPE_DATAGRAM3);
		assert (sent.front ().ack == 7 && sent.front ().from == 7 && !sent.front ().to && !sent.front ().bytes);
		assert (a->m_LastReceivedPacketNum == 7 && !b->m_LastReceivedPacketNum);
		assert (a->LastActivity.load () == std::numeric_limits<uint64_t>::max ());
		server->HandleRecvFromI2P (*peer, PROTOCOL_TYPE_DATAGRAM, 0, 7, nullptr, 0, nullptr);
		assert (previous->load () && !a->m_Canceled->load () && !a->m_LastReceivedPacketNum);
		// The Java client base sends protocol 17 and accepts both
		// protocol 17 and raw replies, including a zero return port.
		const std::array<uint8_t, 1> reply { 1 };
		assert (a->SendPacket (session, reply, a->replyVersion, 10, false));
		assert (a->SendPacket (session, reply, a->replyVersion, 10, false));
		assert (sent.size () == 3 && sent[1].protocol == PROTOCOL_TYPE_DATAGRAM);
		assert (sent[2].protocol == PROTOCOL_TYPE_RAW && !a->m_AckAdmission->wait);
		for (const auto & frame : sent) assert (frame.from == 7 && !frame.to);
		a->FromEndpoint = local;
		a->HandleReceived ({ }, reply.size ());
		assert (sent.size () == 3);
		session->SetSendObserverForTesting (nullptr);
		a->LastActivity.store (1);
		server->HandleRecvFromI2PRaw (&first, 47, 0, 7, &sample, 1);
		server->HandleRecvFromI2PRaw (nullptr, PROTOCOL_TYPE_RAW, 0, 7, &sample, 1);
		assert (a->LastActivity.load () == 1 && server->m_NumRawNoSession == 1);
		auto snapshot = server->GetSessions ();
		assert (snapshot.size () == 2 && snapshot[0]->RemoteEndpoint == service);
		assert (snapshot[0]->LocalEndpoint != snapshot[1]->LocalEndpoint);
		assert (!datagrams->FindSession (second));
		b->LastActivity.store (std::numeric_limits<uint64_t>::max ());
		server->ExpireStale (1);
		assert (!a->IPSocket.is_open () && !a->Forward ({ }));
		assert (server->FindSessionLocked (nullptr, 0, 7) == b);
		server->Stop ();
		assert (!b->IPSocket.is_open () && server->m_Sessions.empty ());

		auto client = std::make_shared<I2PUDPClientTunnel> ("local", "unused.i2p", local, destination, 7,
			false, i2p::datagram::eDatagramV3);
		Activate (*client);
		client->m_Destination = datagrams;
		client->Identity = second;
		client->isIdentity = true;
		const udp::endpoint sender (address_v4::loopback (), 8020);
		const udp::endpoint other (boost::asio::ip::make_address ("127.0.0.2"), 8020);
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		assert (!client->SelectLocal (local, now));
		auto selected = client->SelectLocal (sender, now);
		assert (selected && !client->FindConversation (&second, 7, 8020));
		client->TrackLocal (selected, now);
		assert (client->SelectLocal (sender, now) == selected);
		assert (!client->SelectLocal (other, now));
		assert (!client->FindConversation (&first, 7, 8020));
		assert (!client->FindConversation (&second, 0, 8020));
		assert (!client->FindConversation (&second, 7, 8021));
		auto route = client->FindConversation (&second, 7, 8020);
		assert (route && route->endpoint == sender && route->lastActivity == now);
		client->HandleRecvFromI2PRaw (&first, PROTOCOL_TYPE_RAW, 7, 8020, &sample, 1);
		client->HandleRecvFromI2PRaw (&second, 47, 7, 8020, &sample, 1);
		assert (!route->m_LastReceivedTime);
		snapshot = client->GetSessions ();
		assert (snapshot.size () == 1 && snapshot.front ()->RemoteEndpoint == sender);
		assert (*snapshot.front ()->RemoteIdent == second && !datagrams->FindSession (second));
		client->ExpireStale (0);
		assert (!client->m_LastSession && client->GetSessions ().empty ());
		assert (route->m_AckAdmission->stopRequested.load ());
		auto successor = client->SelectLocal (other, now);
		assert (successor && successor != route);
		client->TrackLocal (successor, now);
		for (size_t port = 1; port < i2p::datagram::DATAGRAM_SESSIONS_MAX_SIZE; ++port)
		{
			auto next = client->SelectLocal ({ sender.address (), static_cast<uint16_t> (port) }, now);
			assert (next);
			client->TrackLocal (next, now);
		}
		assert (!client->SelectLocal ({ sender.address (), 8021 }, now));
		assert (client->SelectLocal (other, now) == successor);
		client->ExpireStale (0);
		client->m_LocalSocket = std::make_unique<udp::socket> (destination->GetService (), local);
		client->m_LocalSocket->non_blocking (true);
		auto player = client->SelectLocal (service, now);
		assert (player);
		client->TrackLocal (player, std::numeric_limits<uint64_t>::max ());
		client->HandleRecvFromI2PRaw (nullptr, PROTOCOL_TYPE_RAW, 7, service.port (), &sample, 1);
		receive (client->m_LocalSocket->local_endpoint ());
		assert (player->lastActivity == std::numeric_limits<uint64_t>::max () && !player->m_LastReceivedTime);
		client->Stop ();
		assert (!client->FindConversation (&second, 7, 8020) && successor->m_AckAdmission->stopRequested.load ());
	}

	template <typename Owner> static void Activate (Owner & owner)
	{
		owner.RetirePeriodicTimers ();
		owner.m_PeriodicAdmission = std::make_shared<UDPPeriodicAdmission> ();
		owner.m_PeriodicAdmission->ready.store (true);
		owner.m_IsStarted = true;
	}
	template <typename Owner> static void ArmStats (Owner & owner)
	{
		std::lock_guard lock (owner.m_PeriodicAdmission->mutex);
		owner.m_StatsTimer = std::make_unique<boost::asio::steady_timer> (owner.m_LocalDest->GetService ());
		owner.ScheduleStatsTimer ();
	}
	inline static thread_local bool startupCheckpointReached = false;
	template <typename Owner> static void FailStartup (Owner & owner)
	{
		startupCheckpointReached = false;
		owner.StartImpl (
			[]
			{
				startupCheckpointReached = true;
				throw std::runtime_error ("UDP startup checkpoint");
			});
	}
	template <typename Owner> static bool IsStopped (const Owner & owner)
	{
		return !owner.m_IsStarted && !owner.m_StartCleanupFailed && owner.m_PeriodicAdmission->stopRequested.load ()
			&& !owner.m_PeriodicAdmission->ready.load () && !owner.m_DatagramReceiver && !owner.m_RawReceiver;
	}
	static bool ClientResourcesRetired (const I2PUDPClientTunnel & owner)
	{
		return (!owner.m_LocalSocket || !owner.m_LocalSocket->is_open ()) && !owner.m_LocalReceive
			&& !owner.m_ResolveThread && owner.m_cancel_resolve.load () && owner.m_Sessions.empty ()
			&& !owner.m_LastSession && !owner.m_Destination && !owner.isIdentity
			&& !owner.m_ResolveQuery && !owner.m_BlindedPeer;
	}
	static auto CheckPendingRead (I2PUDPClientTunnel & owner)
	{
		owner.m_LocalSocket
			= std::make_unique<boost::asio::ip::udp::socket> (owner.m_LocalDest->GetService (), owner.m_LocalEndpoint);
		owner.m_cancel_resolve.store (false);
		std::lock_guard admission (owner.m_PeriodicAdmission->mutex);
		owner.RecvFromLocal ();
		auto pending = owner.m_LocalReceive;
		assert (pending);
		owner.RecvFromLocal ();
		assert (owner.m_LocalReceive == pending);
		// No completed conversation must not invent a port-zero session.
		owner.SendKeepAlive ();
		assert (!owner.m_LastSession && owner.m_LocalReceive == pending);
		owner.Identity = owner.m_LocalDest->GetIdentHash ();
		owner.m_KeepAliveInterval = 30;
		auto route = owner.SelectLocal ({ boost::asio::ip::address_v4::loopback (), 1234 }, 0);
		assert (route);
		owner.TrackLocal (route, i2p::util::GetMonotonicMilliseconds ());
		for (unsigned i = 0; i < 3; ++i) owner.SendKeepAlive ();
		assert (owner.m_LocalReceive == pending);
		owner.isIdentity = true;
		route->lastActivity = std::numeric_limits<uint64_t>::max ();
		owner.SendKeepAlive ();
		assert (owner.m_LocalReceive == pending);
		return pending;
	}
	static void CheckReadCompletion (I2PUDPClientTunnel & owner, bool cancel)
	{
		auto previous = owner.m_LocalReceive;
		assert (previous);
		auto & service = owner.m_LocalDest->GetService ();
		owner.isIdentity = false;
		if (cancel)
		{
			boost::system::error_code error;
			owner.m_LocalSocket->cancel (error);
			assert (!error);
		}
		else
		{
			boost::asio::ip::udp::socket sender (service, boost::asio::ip::udp::v4 ());
			const std::array<uint8_t, 1> payload { 0 };
			sender.send_to (boost::asio::buffer (payload), owner.m_LocalSocket->local_endpoint ());
		}
		service.restart ();
		// poll() only dispatches work already ready at that instant. A
		// successful send does not prove the reactor has queued its read
		// completion, particularly with kqueue. Observe the actual handler's
		// successor under one deadline; do not retry the socket operation.
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		while (owner.m_LocalReceive == previous && std::chrono::steady_clock::now () < deadline)
		{
			if (!service.run_one_until (deadline)) break;
		}
		service.stop ();
		// A real dropped packet or read error rearms once. A second request
		// must leave that successor operation and its outputs untouched.
		auto successor = owner.m_LocalReceive;
		assert (successor && successor != previous);
		std::lock_guard admission (owner.m_PeriodicAdmission->mutex);
		owner.RecvFromLocal ();
		assert (owner.m_LocalReceive == successor);
	}
	template <typename Owner> static auto State (const Owner & owner) { return owner.m_PeriodicAdmission; }
	template <typename Owner>
	static UDPPeriodicHandler Prepare (
		Owner & owner, UDPPeriodicSlot slot, std::function<void (Owner &, const boost::system::error_code &)> action)
	{
		std::lock_guard lock (owner.m_PeriodicAdmission->mutex);
		return owner.MakePeriodicHandlerLocked (slot, std::move (action));
	}
};
}

namespace
{
// Drive each real tunnel's callback factory without starting sockets,
// receiver registrations, resolver threads or an executor.
template <typename Owner> void CheckPeriodicAdmission (std::shared_ptr<Owner> owner)
{
	using namespace i2p::client;
	UDPPeriodicTestAccess::Activate (*owner);
	auto activeState = UDPPeriodicTestAccess::State (*owner);
	owner->Start ();
	assert (UDPPeriodicTestAccess::State (*owner) == activeState);
	unsigned actions = 0;
	std::function<void (Owner &, const boost::system::error_code &)> action
		= [&actions] (Owner &, const boost::system::error_code &) { ++actions; };
	activeState->ready.store (false);
	assert (!owner->IsRunning ());
	auto starting = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Stats, action);
	starting ({ });
	activeState->ready.store (true);
	starting ({ });
	assert (!actions && owner->IsRunning ());
	for (auto slot : { UDPPeriodicSlot::Stats, UDPPeriodicSlot::Maintenance })
	{
		auto old = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		auto current = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		const auto previous = actions;
		old ({ });
		old (boost::asio::error::operation_aborted);
		assert (actions == previous);
		current ({ });
		current ({ });
		assert (actions == previous + 1);
		auto cancelled = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		cancelled (boost::asio::error::operation_aborted);
		cancelled ({ });
		assert (actions == previous + 1);
	}
	auto stopped = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Stats, action);
	auto oldState = UDPPeriodicTestAccess::State (*owner);
	owner->Stop ();
	UDPPeriodicTestAccess::Activate (*owner);
	assert (UDPPeriodicTestAccess::State (*owner) != oldState);
	const auto beforeRestart = actions;
	stopped ({ });
	assert (actions == beforeRestart);

	std::promise<void> admitted, release;
	auto mayFinish = release.get_future ().share ();
	std::atomic<bool> stopReturned { false };
	std::function<void (Owner &, const boost::system::error_code &)> blockingAction
		= [&admitted, mayFinish] (Owner &, const boost::system::error_code &)
	{
		admitted.set_value ();
		mayFinish.wait ();
	};
	auto blocked = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Maintenance, blockingAction);
	auto state = UDPPeriodicTestAccess::State (*owner);
	std::jthread dispatch ([blocked] { blocked ({ }); });
	admitted.get_future ().wait ();
	std::jthread stopping (
		[&]
		{
			owner->Stop ();
			stopReturned.store (true);
		});
	state->stopRequested.wait (false);
	const bool returnedBeforeRelease = stopReturned.load ();
	release.set_value ();
	dispatch.join ();
	stopping.join ();
	assert (!returnedBeforeRelease && stopReturned.load ());
	assert (!owner->GetPeriodicCancellationError ());

	UDPPeriodicTestAccess::Activate (*owner);
	UDPPeriodicTestAccess::ArmStats (*owner);
	auto orphan = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Stats, action);
	std::weak_ptr<Owner> weak = owner;
	const auto beforeRelease = actions;
	owner.reset ();
	assert (weak.expired ());
	orphan ({ });
	assert (actions == beforeRelease);
}

template <typename Owner> void CheckFailedStartup (const std::shared_ptr<Owner> & owner)
{
	using namespace i2p::client;
	for (unsigned attempt = 0; attempt < 2; ++attempt)
	{
		bool originalFailure = false;
		const char * failureKind = "none";
		const char * errorCategory = "none";
		int errorValue = 0;
		try
		{
			UDPPeriodicTestAccess::FailStartup (*owner);
		}
		catch (const boost::system::system_error & error)
		{
			failureKind = "system";
			errorValue = error.code ().value ();
			errorCategory = "other";
			if (error.code ().category () == boost::system::generic_category ())
				errorCategory = "generic";
			else if (error.code ().category () == boost::system::system_category ())
				errorCategory = "system";
		}
		catch (const std::runtime_error & error)
		{
			failureKind = "runtime";
			originalFailure = std::string_view (error.what ()) == "UDP startup checkpoint";
		}
		catch (...)
		{
			failureKind = "other";
		}
		const bool reached = UDPPeriodicTestAccess::startupCheckpointReached;
		if (!originalFailure || !reached)
		{
			// Do not echo arbitrary exceptions from startup dependencies.
			constexpr const char * ownerKind = std::is_same_v<Owner, I2PUDPClientTunnel> ? "client" : "server";
			std::fprintf (stderr, "UDP startup fixture: owner=%s checkpoint=%u failure=%s category=%s code=%d\n",
				ownerKind, reached ? 1u : 0u, failureKind, errorCategory, errorValue);
		}
		assert (originalFailure && reached);
		assert (UDPPeriodicTestAccess::IsStopped (*owner));
		if constexpr (std::is_same_v<Owner, I2PUDPClientTunnel>)
			assert (UDPPeriodicTestAccess::ClientResourcesRetired (*owner));
		// Already stopped cleanup remains idempotent before retry.
		owner->Stop ();
	}
}

void TestFailedStartupRollback ()
{
	using namespace i2p::client;
	boost::asio::io_context service;
	// No executor runs: queued receive/timer completions must be safely
	// retired even when cancellation never dispatches their handlers.
	service.stop ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<ClientDestination> (service, keys, false);
	TunnelInventoryTestAccess::Check (destination);
	UDPPeriodicTestAccess::CheckPortOwnership (destination);
	CheckFailedStartup (
		std::make_shared<I2PUDPServerTunnel> ("failed-server", destination, boost::asio::ip::address_v4::loopback (),
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), 1, false));
	// Exercise the other production consumer of the same buffer policy.
	// No receive starts and no datagram is sent to the loopback peer.
	{
		auto session = std::make_shared<UDPSession> (
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination,
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), destination->GetIdentHash (),
			1, 1);
		boost::asio::socket_base::receive_buffer_size received;
		boost::asio::socket_base::send_buffer_size sent;
		session->IPSocket.get_option (received);
		session->IPSocket.get_option (sent);
		assert (received.value () > 0 && sent.value () > 0);
		assert (session->IPSocket.non_blocking ());
		session->Stop ();
	}
	auto client = std::make_shared<I2PUDPClientTunnel> ("failed-client", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3);
	std::weak_ptr<I2PUDPClientTunnel> weakClient = client;
	CheckFailedStartup (client);
	client.reset ();
	const auto retained = destination->GetDatagramDestination ();
	assert (retained);
	destination->Stop ();
	assert (!destination->GetDatagramDestination ());
	assert (!destination->CreateDatagramDestination (false));
	assert (!retained->GetSession (destination->GetIdentHash ()));
	destination->Start ();
	const auto restarted = destination->CreateDatagramDestination (false);
	assert (restarted && restarted != retained && !retained->GetSession (destination->GetIdentHash ()));
	destination->Stop ();
	// Drain canceled reads before destroying their borrowed executor.
	service.restart ();
	service.poll ();
	service.stop ();
	assert (weakClient.expired ());
}

void TestKeepAliveReadAuthority ()
{
	using namespace i2p::client;
	boost::asio::io_context service;
	service.stop ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<ClientDestination> (service, keys, false);
	auto owner = std::make_shared<I2PUDPClientTunnel> ("read-authority", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3);
	UDPPeriodicTestAccess::Activate (*owner);
	auto retired = UDPPeriodicTestAccess::CheckPendingRead (*owner);
	owner->Stop ();
	UDPPeriodicTestAccess::Activate (*owner);
	auto successor = UDPPeriodicTestAccess::CheckPendingRead (*owner);
	UDPPeriodicTestAccess::CheckReadCompletion (*owner, false);
	UDPPeriodicTestAccess::CheckReadCompletion (*owner, true);
	assert (retired != successor);
	assert (retired->buffer.data () != successor->buffer.data ());
	owner->Stop ();
	std::weak_ptr<I2PUDPClientTunnel> weak = owner;
	owner.reset ();
	assert (weak.expired ());
	service.restart ();
	service.poll ();
	service.stop ();
}

void TestKeepAliveDeadlineBounds ()
{
	using i2p::client::UDPKeepAliveDue;
	constexpr auto longest = std::numeric_limits<uint32_t>::max ();
	constexpr auto delay = static_cast<uint64_t> (longest) * 1000;
	assert (!UDPKeepAliveDue (delay - 1, 0, longest));
	assert (UDPKeepAliveDue (delay, 0, longest));
	assert (UDPKeepAliveDue (delay + 1, 0, longest));
	constexpr auto latest = std::numeric_limits<uint64_t>::max ();
	assert (!UDPKeepAliveDue (latest, latest - 500, 1));
	assert (!UDPKeepAliveDue (1000, 2000, 1));
	assert (!UDPKeepAliveDue (2000, 1000, 0));
	assert (UDPKeepAliveDue (2000, 1000, 1));
	assert (UDPKeepAliveDue (2001, 1000, 1));
}

void TestTunnelPeriodicAdmission ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	CheckPeriodicAdmission (std::make_shared<i2p::client::I2PUDPServerTunnel> ("periodic-server", destination,
		boost::asio::ip::address_v4::loopback (),
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), 1, false));
	CheckPeriodicAdmission (std::make_shared<i2p::client::I2PUDPClientTunnel> ("periodic-client", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3));
}

class AckFixture final : public i2p::client::UDPConnection
{
public:
	explicit AckFixture (boost::asio::io_context & service)
		: UDPConnection (service, nullptr)
	{
	}

	AckHandler Prepare (uint32_t sequence)
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		m_AckTimerSeqn = sequence;
		return MakeAckHandlerLocked ();
	}

	unsigned Actions () const { return m_Actions; }
	void WaitForStopRequest () const { m_AckAdmission->stopRequested.wait (false); }
	std::function<void ()> beforeAction;

protected:
	void HandleAckTimeout () override
	{
		if (beforeAction) beforeAction ();
		++m_Actions;
	}

private:
	unsigned m_Actions = 0;
};
}

static void TestStreamrSubscriptions ()
{
	using namespace std::chrono_literals;
	using Table = i2p::client::StreamrSubscriptions;
	Table table;
	const Table::Clock::time_point now { };
	i2p::data::IdentHash peer { };
	const std::array<uint8_t, 1> subscribe { 0 }, remove { 1 }, invalid { 2 };
	Table limited (1);
	assert (limited.Apply (peer, 1, subscribe, now));
	const auto expired = limited.Live (now).front ().canceled;
	assert (!limited.Apply (peer, 2, subscribe, now));
	assert (limited.Apply (peer, 2, subscribe, now + 61s));
	const auto pending = limited.Live (now + 61s).front ().canceled;
	assert (expired->load () && !pending->load ());
	limited.Retire ();
	assert (pending->load () && limited.Live (now + 61s).empty ());
	assert (!table.Apply (peer, 1, { }, now));
	assert (!table.Apply (peer, 1, invalid, now));
	assert (!table.Apply (peer, 0, subscribe, now));
	for (uint16_t port = 1; port <= 10; ++port) assert (table.Apply (peer, port, subscribe, now));
	assert (!table.Apply (peer, 11, subscribe, now));
	const auto removed = table.Live (now)[1].canceled;
	assert (table.Apply (peer, 2, remove, now));
	assert (removed->load ());
	assert (!table.Apply (peer, 2, remove, now));
	assert (table.Apply (peer, 11, subscribe, now));
	assert (table.Apply (peer, 1, subscribe, now + 10s));
	assert (table.Live (now + 59s).size () == 10);
	auto survivors = table.Live (now + 60s);
	assert (survivors.size () == 1 && survivors.front ().port == 1);
	assert (table.Live (now + 70s).empty ());
	assert (!table.Charge (0, 1, now));
	assert (!table.Charge (16385, 1, now));
	for (unsigned i = 0; i < 6; ++i) assert (table.Charge (16384, 10, now));
	assert (!table.Charge (16384, 10, now));
	assert (table.Charge (16384, 4, now));
	assert (!table.Charge (1, 1, now));
	for (unsigned i = 0; i < 1024; ++i) assert (table.Charge (1, 1, now + 1s));
	assert (!table.Charge (1, 1, now + 1s));
	// Immediate initial subscribe, five 2s retry intervals, then 10s cadence
	// (Java Pinger.java).
	for (std::size_t sent = 1; sent <= 8; ++sent)
		assert (i2p::client::StreamrSubscribeDelay (sent) == (sent <= 5 ? 2s : 10s));
}

int main ()
{
	TestStreamrSubscriptions ();
	TestKeepAliveReadAuthority ();
	i2p::client::UDPPeriodicTestAccess::CheckBlindedReply ();
	i2p::client::UDPPeriodicTestAccess::CheckWindowAndProbes ();
	TestFailedStartupRollback ();
	TestKeepAliveDeadlineBounds ();
	TestTunnelPeriodicAdmission ();
	boost::asio::io_context service;
	auto connection = std::make_shared<AckFixture> (service);

	// Acknowledgment retires a successful completion before its dispatch.
	connection->m_UnackedDatagrams.emplace_back (7, i2p::util::GetMonotonicMilliseconds ());
	auto acknowledged = connection->Prepare (7);
	connection->Acked (7);
	acknowledged ({ });
	assert (connection->Actions () == 0);

	// An old wait cannot consume or mutate a successor's authority.
	auto stale = connection->Prepare (8);
	connection->CancelAckTimer ();
	assert (!connection->GetAckCancellationError ());
	auto current = connection->Prepare (9);
	stale ({ });
	assert (connection->Actions () == 0);
	current ({ });
	current ({ });
	assert (connection->Actions () == 1);

	// A zero-sequence probe is still a real wait. Clearing its whole
	// outstanding window must revoke that wait before a queued success.
	auto probe = connection->Prepare (0);
	connection->m_UnackedDatagrams.emplace_back (9, i2p::util::GetMonotonicMilliseconds ());
	connection->Acked (9);
	probe ({ });
	assert (connection->Actions () == 1);
	assert (connection->m_UnackedDatagrams.empty ());

	// An error retires the active sequence, allowing subsequent waits.
	auto failed = connection->Prepare (15);
	failed (boost::asio::error::operation_aborted);
	assert (connection->m_AckTimerSeqn.load () == 0);
	failed ({ });
	assert (connection->Actions () == 1);

	// Restart cannot revive a completion admitted by a prior run.
	connection->m_UnackedDatagrams.emplace_back (10, i2p::util::GetMonotonicMilliseconds ());
	auto stopped = connection->Prepare (10);
	connection->Stop ();
	connection->Start ();
	assert (connection->m_UnackedDatagrams.empty () && connection->m_IsFirstPacket);
	auto restarted = connection->Prepare (11);
	stopped ({ });
	assert (connection->Actions () == 1);
	restarted ({ });
	assert (connection->Actions () == 2);

	// The timeout action is admitted before Stop requests the gate.
	// Wait on the actual stop request, not a signal sent before Stop.
	std::promise<void> admitted;
	std::promise<void> releaseAction;
	auto mayFinish = releaseAction.get_future ().share ();
	std::atomic<bool> actionFinished { false }, stopReturned { false };
	std::atomic<bool> stoppedAfterAction { false };
	connection->beforeAction = [&]
	{
		admitted.set_value ();
		mayFinish.wait ();
		actionFinished.store (true);
	};
	auto blocked = connection->Prepare (16);
	std::jthread dispatch ([blocked] { blocked ({ }); });
	admitted.get_future ().wait ();
	std::jthread stop (
		[&]
		{
			connection->Stop ();
			stoppedAfterAction.store (actionFinished.load ());
			stopReturned.store (true);
		});
	connection->WaitForStopRequest ();
	const bool returnedBeforeRelease = stopReturned.load ();
	releaseAction.set_value ();
	dispatch.join ();
	stop.join ();
	assert (!returnedBeforeRelease);
	assert (stoppedAfterAction.load ());
	assert (stopReturned.load ());
	connection->beforeAction = { };
	connection->Start ();

	// Even a real undrained wait must not retain its owning connection.
	connection->ScheduleAckTimer (12);
	std::weak_ptr<AckFixture> released = connection;
	auto retained = connection->Prepare (13);
	connection.reset ();
	assert (released.expired ());
	retained ({ });
	return 0;
}

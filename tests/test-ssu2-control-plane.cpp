/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test ssu2 control plane.
 *
 * Checks SSU2 control-plane rules: per-family address splitting,
 * Java-compatible pq publication and MTU downgrade, peer-test
 * reachability, hole-punch version and state-specific block whitelists.
 *
 */

#include <algorithm>
#include <array>
#include "daemon/HybridStatus.h"
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <future>
#include <initializer_list>
#include <list>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Base.h"
#include "I2NPProtocol.h"
#include "Identity.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "Random.h"
#include "SSU2.h"
#if OPENSSL_PQ
#include "PostQuantum.h"
#endif
#include "SSU2OutOfSession.h"
#include "Transports.h"

namespace i2p
{
struct RouterPersistenceTestAccess
{
	static void InstallIntro ()
	{
		assert (!context.m_SSU2Keys);
		context.m_SSU2Keys = std::make_unique<RouterContext::SSU2PrivateKeys> ();
		std::memset (context.m_SSU2Keys->intro, 7, sizeof (context.m_SSU2Keys->intro));
	}
	static void ResetIntro () { context.m_SSU2Keys.reset (); }
	static void InstallDelegated (const data::PrivateKeys & keys, std::shared_ptr<data::RouterInfoSigner> signer)
	{
		context.m_Keys = keys;
		context.m_RouterSigner = std::move (signer);
		context.m_DelegatesSSU2.store (context.m_RouterSigner && context.m_RouterSigner->AllowsSSU2 ());
	}
	static void ResetDelegated ()
	{
		context.m_RouterSigner.reset ();
		context.m_DelegatesSSU2.store (false);
		context.m_Keys = data::PrivateKeys { };
	}
};
}

namespace i2p::transport
{
struct SSU2CloseTestAccess
{
	struct Capture final : DatagramTransport
	{
		std::vector<uint8_t> last;
		unsigned sent = 0;
		bool Start (std::span<const DatagramAddress>, Receiver, Sent) override { return false; }
		bool Send (const DatagramAddress &, Bytes packet) override
		{
			last.assign (packet.begin (), packet.end ());
			++sent;
			return true;
		}
		uint16_t Port (bool) const noexcept override { return 0; }
		void Stop () override { }
	};

	static void CheckSignatureDomains ()
	{
		using Input = data::SSU2SignatureInput;
		using Kind = Input::Purpose;
		constexpr uint32_t now = 12345678;
		std::array<uint8_t, 32> local { 3 };
		for (auto kind : { Kind::RelayRequest, Kind::BobReject, Kind::CharlieReject, Kind::CharlieAccept,
				 Kind::AliceTest, Kind::CharlieTest })
		{
			const bool request = kind == Kind::RelayRequest;
			const bool peerTest = kind == Kind::AliceTest || kind == Kind::CharlieTest;
			const bool reject = kind == Kind::BobReject || kind == Kind::CharlieReject;
			const size_t hashes = request || kind == Kind::CharlieTest ? 64 : 32;
			const size_t fixed = request ? 14 : 10;
			for (uint8_t size : std::array<uint8_t, 2> { 6, 18 })
			{
				std::vector<uint8_t> payload (hashes + fixed + (reject ? 0 : size));
				payload[0] = kind == Kind::BobReject ? 3 : 1;
				if (hashes == 64) payload[32] = 2;
				auto * fields = payload.data () + hashes;
				if (request) fields[7] = 1;
				htobe32buf (fields + (peerTest ? 5 : request ? 8 : 4), now);
				auto & version = fields[peerTest ? 0 : fixed - 2];
				version = 2;
				if (!reject)
				{
					fields[fixed - 1] = size;
					htobe16buf (fields + fixed, 12345);
					fields[fixed + 2] = 0x20;
				}
				const auto input = Input::Decode (kind, payload, local, now + 120);
				assert (input && input->Body ().size () == 16 + payload.size ());
				const auto domain = request ? "RelayRequestData" : peerTest ? "PeerTestValidate" : "RelayAgreementOK";
				assert (!std::memcmp (input->Body ().data (), domain, 16));
				assert (!std::memcmp (input->Payload ().data (), payload.data (), payload.size ()));
				assert (!Input::Decode (kind, payload, local, now - 121));
				for (uint8_t candidate : std::array<uint8_t, 4> { 1, 3, 4, 5 })
				{
					version = candidate;
					const auto forwarded = Input::Decode (kind, payload, local, now);
					const bool accepted = kind == Kind::CharlieTest && IsSSU2OutOfSessionVersionAccepted (candidate);
					assert (forwarded.has_value () == accepted);
					if (forwarded)
						assert (!std::memcmp (forwarded->Payload ().data (), payload.data (), payload.size ()));
				}
				version = 2;
				if (request)
				{
					fields[7] = 0;
					assert (!Input::Decode (kind, payload, local, now));
					fields[7] = 1;
				}
				if (hashes == 64)
				{
					payload[32] = payload[0];
					assert (!Input::Decode (kind, payload, local, now));
					payload[32] = 2;
				}
				payload.push_back (0);
				assert (!Input::Decode (kind, payload, local, now));
			}
		}
	}

	static void CheckMTUClamp ()
	{
		assert (ClampSSU2LocalMTU (65536, false) == SSU2_MAX_PACKET_SIZE);
		assert (ClampSSU2LocalMTU (65536, true) == SSU2_MAX_IPV6_MTU);
		assert (ClampSSU2LocalMTU (65536, true, 1480) == 1480);
		assert (ClampSSU2LocalMTU (0, false) == SSU2_MIN_PACKET_SIZE);
		assert (ClampSSU2LocalMTU (100, true) == SSU2_MIN_PACKET_SIZE);
		assert (ClampSSU2LocalMTU (1280, false) == SSU2_MIN_PACKET_SIZE);
		assert (ClampSSU2LocalMTU (1500, false) == SSU2_MAX_PACKET_SIZE);
		assert (ClampSSU2LocalMTU (1500, true) == SSU2_MAX_IPV6_MTU);
		static_assert (ClampSSU2LocalMTU (65536, false) == 1500);
		static_assert (ClampSSU2LocalMTU (65536, true) == 1488);
	}

	static void CheckTimeOffset ()
	{
		auto a = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
					 .GetPublic ();
		auto b = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
					 .GetPublic ();
		assert (a && b && a->GetIdentHash () != b->GetIdentHash ());
		SSU2Server server;
		server.AdjustTimeOffset (100, a);
		assert (server.m_PendingTimeOffset == 100 && server.m_PendingTimeOffsetFrom == a
			&& server.m_PendingTimeOffsetAt != 0);
		// A same-router report refreshes the single pending sample and never
		// adjusts the clock by itself.
		server.AdjustTimeOffset (150, a);
		assert (server.m_PendingTimeOffset == 150 && server.m_PendingTimeOffsetFrom == a);
		// A report without an authenticated identity cannot poison or replace
		// the pending slot.
		server.AdjustTimeOffset (500, nullptr);
		assert (server.m_PendingTimeOffset == 150 && server.m_PendingTimeOffsetFrom == a);
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		server.m_PendingTimeOffsetAt
			= now > SSU2_TIME_OFFSET_PENDING_TIMEOUT ? now - SSU2_TIME_OFFSET_PENDING_TIMEOUT - 1 : UINT64_MAX;
		// An expired pending sample is discarded before a different router's
		// offset is stored as the new pending observation (their values differ
		// by >= SSU2_CLOCK_SKEW, so no clock adjustment is attempted).
		server.AdjustTimeOffset (500, b);
		assert (server.m_PendingTimeOffset == 500 && server.m_PendingTimeOffsetFrom == b);
		server.AdjustTimeOffset (0, nullptr);
		assert (
			server.m_PendingTimeOffset == 0 && !server.m_PendingTimeOffsetFrom && server.m_PendingTimeOffsetAt == 0);
	}

	static void CheckConnectRetirement (const std::shared_ptr<const data::IdentityEx> & identity)
	{
		SSU2Server server;
		server.m_Capacity.Configure (1);
		auto session = std::make_shared<SSU2Session> (server);
		session->SetRemoteIdentity (identity);
		session->m_SourceConnID = 147;
		assert (session->WaitForIntroduction ());
		const auto introduction = session->m_ConnectGeneration;
		assert (server.GetSessionUsage ().occupied == 1);
		assert (!server.IsInboundAdmissionAllowed () && !server.IsPeerTestSessionAdmissionAllowed ());
		auto refused = std::make_shared<SSU2Session> (server);
		assert (!refused->WaitForIntroduction () && refused->IsTerminated ());
		assert (server.AddSession (session));
		assert (server.GetSessionUsage ().occupied == 1 && server.m_WaitingForIntroduction.empty ());

		// Deliver an already queued success from the introduction timer
		// during establishment, then the second success after promotion.
		session->ScheduleConnectTimer ();
		const auto connecting = session->m_ConnectGeneration;
		session->HandleConnectTimer (introduction, { });
		assert (!session->IsTerminated ());
		session->SetState (eSSU2SessionStateSessionConfirmedSent);
		session->Established ();
		session->HandleConnectTimer (connecting, { });
		assert (session->IsEstablished ());
		unsigned callbacks = 0;
		session->AddOnEstablished ([&] { ++callbacks; });
		unsigned drops = 0;
		std::list<std::shared_ptr<I2NPMessage>> queued { NewI2NPShortMessage () };
		queued.front ()->onDrop = [&] { ++drops; };
		session->SendI2NPMessages (queued);
		assert (queued.empty () && session->m_IntermediateQueue.size () == 1);
		session->Terminate ();
		assert (drops == 1 && session->m_IntermediateQueue.empty ());
		queued.push_back (NewI2NPShortMessage ());
		session->SendI2NPMessages (queued);
		assert (queued.empty () && session->m_IntermediateQueue.empty ());
		session->AddOnEstablished ([&] { ++callbacks; });
		session->SetOnEstablished ([&] { ++callbacks; });
		assert (!session->GetOnEstablished () && !server.GetSessionUsage ().occupied);
		assert (server.IsInboundAdmissionAllowed () && server.IsPeerTestSessionAdmissionAllowed ());
		server.GetService ().poll ();
		assert (!callbacks);

		auto replacement = std::make_shared<SSU2Session> (server);
		assert (replacement->WaitForIntroduction ());
		replacement->HandleConnectTimer (replacement->m_ConnectGeneration, { });
		assert (replacement->IsTerminated () && !server.GetSessionUsage ().occupied);
		assert (server.m_WaitingForIntroduction.empty ());
		struct Probe final : SSU2Session
		{
			using SSU2Session::SSU2Session;
			unsigned calls = 0;
			void Connect () override { ++calls; }
		};
		auto stale = std::make_shared<Probe> (server);
		server.QueueConnect (stale, true);
		server.AdjustTimeOffset (100, identity);
		server.Stop ();
		assert (!server.m_PendingTimeOffset && !server.m_PendingTimeOffsetFrom && !server.m_PendingTimeOffsetAt);
		if (server.GetService ().stopped ()) server.GetService ().restart ();
		auto current = std::make_shared<Probe> (server);
		server.QueueConnect (current, true);
		server.GetService ().poll ();
		assert (!stale->calls && current->calls == 1);
	}

	static void CheckSessionOwnership (const std::shared_ptr<const data::IdentityEx> & identity)
	{
		SSU2Server server;
		auto address = std::make_shared<data::RouterInfo::Address> ();
		address->transportStyle = data::RouterInfo::eTransportSSU2;
		address->caps = data::RouterInfo::eV4 | data::RouterInfo::eSSUTesting | data::RouterInfo::eSSUIntroducer;
		address->host = boost::asio::ip::make_address ("8.8.8.8");
		address->port = 12345;
		auto makeSession = [&] (uint64_t id)
		{
			auto session = std::make_shared<SSU2Session> (server);
			session->SetAddress (address);
			session->SetRemoteEndpoint ({ address->host, 12345 });
			session->SetRemoteIdentity (identity);
			session->m_SourceConnID = id;
			session->SetState (eSSU2SessionStateSessionConfirmedSent);
			return session;
		};
		const auto & peer = identity->GetIdentHash ();
		auto other = peer;
		other ()[0] ^= 1;
		auto via = makeSession (4500);
		assert (server.AddPendingOutgoingSession (via));
		auto target = makeSession (4501);
		target->SetState (eSSU2SessionStateUnknown);
		assert (target->WaitForIntroduction ());
		data::RouterInfo::Introducer intro;
		intro.iH = other;
		intro.iTag = 123;
		intro.iExp = UINT32_MAX;
		assert (!server.QueuePeerTest (via, other, true));
		assert (!server.QueuePeerTest (via, peer, false));
		assert (!server.QueueIntroduction (via, target, intro));
		intro.iH = peer;
		intro.iExp = 1;
		assert (!server.QueueIntroduction (via, target, intro));
		assert (!via->GetOnEstablished ());
		intro.iExp = UINT32_MAX;
		assert (server.QueuePeerTest (via, peer, true));
		assert (server.QueueIntroduction (via, target, intro));
		std::weak_ptr<SSU2Session> weak = via;
		server.RemovePendingOutgoingSession (via->GetRemoteEndpoint (), via);
		via.reset ();
		assert (weak.expired ());
		target->Terminate ();

		// Reusing a connection ID invalidates a delayed completion.
		// A pending replacement cannot displace an established owner.
		auto live = makeSession (4502);
		live->SetState (eSSU2SessionStateEstablished);
		assert (server.AddSession (live));
		// A delayed refusal for a consumed introduction cannot close
		// the session already established via HolePunch.
		auto relay = makeSession (4504);
		relay->SetState (eSSU2SessionStateEstablished);
		relay->m_RelaySessions.emplace (123,
			SSU2Session::RelaySession { live, 0, SSU2Session::eSSU2RelayRoleAlice });
		std::array<uint8_t, 52> late { 0, 1, 0, 0, 0, 123 };
		htobe32buf (late.data () + 6, static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ()));
		late[10] = 2;
		relay->HandleRelayResponse (late.data (), late.size (), nullptr);
		server.GetService ().poll ();
		assert (relay->m_RelaySessions.empty () && live->IsEstablished ());
		auto stale = makeSession (4503);
		assert (server.AddSession (stale) && server.FindSession (peer) == live);
		server.RemoveSession (stale->GetConnID (), stale);
		auto successor = makeSession (4503);
		assert (server.AddSession (successor));
		stale->Established ();
		assert (stale->IsTerminated () && server.FindSession (peer) == live);
		std::list<std::shared_ptr<I2NPMessage>> queued { NewI2NPShortMessage () };
		queued.front ()->SetExpiration (i2p::util::GetMillisecondsSinceEpoch () + 1000);
		live->SendI2NPMessages (queued);
		successor->Established ();
		assert (server.FindSession (peer) == successor);
		assert (live->m_IntermediateQueue.empty () && successor->m_IntermediateQueue.size () == 1);
		live->Terminate ();
		assert (server.FindSession (peer) == successor);
		successor->Terminate ();
	}

	static void CheckAckBlock ()
	{
		SSU2Server server;
		auto session = std::make_shared<SSU2Session> (server);
		auto check = [&] (size_t capacity, uint32_t through, uint8_t acnt, std::initializer_list<uint8_t> ranges)
		{
			std::array<uint8_t, 128> buf;
			buf.fill (0xDA);
			const size_t size = session->CreateAckBlock (buf.data (), capacity);
			assert (size == 8 + ranges.size () && size <= capacity);
			assert (buf[0] == eSSU2BlkAck && bufbe16toh (buf.data () + 1) == size - 3);
			assert (bufbe32toh (buf.data () + 3) == through && buf[7] == acnt);
			assert (std::equal (ranges.begin (), ranges.end (), buf.begin () + 8));
			assert (buf[size] == 0xDA);
			assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, buf.data (), size));
		};
		std::array<uint8_t, 8> header { };
		assert (!session->CreateAckBlock (header.data (), header.size ()));
		assert (session->UpdateReceivePacketNum (11));
		assert (!session->CreateAckBlock (header.data (), header.size () - 1));
		check (80, 11, 0, { 11, 0 });
		assert (session->UpdateReceivePacketNum (0));
		assert (!session->UpdateReceivePacketNum (0));
		assert (!session->UpdateReceivePacketNum (11));
		check (80, 11, 0, { 10, 1 });
		for (uint32_t n = 1; n <= 10; ++n) assert (session->UpdateReceivePacketNum (n));
		check (80, 11, 11, { });
		assert (session->UpdateReceivePacketNum (13));
		check (80, 13, 0, { 1, 12 });
		assert (session->UpdateReceivePacketNum (12));
		check (80, 13, 13, { });

		// A gap over 255 needs a NACK-only pair. A caller with space
		// for a partial range cannot truncate the next full ACK.
		assert (session->UpdateReceivePacketNum (300));
		check (9, 300, 0, { });
		check (10, 300, 0, { 255, 0 });
		check (80, 300, 0, { 255, 0, 31, 14 });

		// Lose packet 0 permanently. Retransmission in SSU2 uses a
		// new packet number and must still work after many windows.
		session = std::make_shared<SSU2Session> (server);
		for (uint32_t n = 1; n <= 511; ++n) assert (session->UpdateReceivePacketNum (n));
		check (80, 511, 255, { 0, 255, 1, 0 });
		for (uint32_t n = 512; n <= 2048; ++n) assert (session->UpdateReceivePacketNum (n));
		assert (!session->UpdateReceivePacketNum (0));
		assert (!session->UpdateReceivePacketNum (2047));
		check (80, 2048, 255, { 0, 255, 0, 1 });

		// Exactly the oldest retained number can fill a hole. Jumping
		// near the end of the sequence space must not wrap below zero.
		assert (session->UpdateReceivePacketNum (UINT32_MAX - 1));
		assert (!session->UpdateReceivePacketNum (UINT32_MAX - 513));
		assert (session->UpdateReceivePacketNum (UINT32_MAX - 512));
		check (80, UINT32_MAX - 1, 0, { 255, 0, 255, 1 });
	}

	static void CheckTokenRequestRetransmit ()
	{
		const boost::asio::ip::udp::endpoint remote (boost::asio::ip::make_address ("8.8.8.8"), 12345);
		auto wire = std::make_shared<Capture> ();
		SSU2Server server;
		server.SetNetworkTransport (wire);
		auto session = std::make_shared<SSU2Session> (server);
		auto address = std::make_shared<data::RouterInfo::Address> ();
		address->transportStyle = data::RouterInfo::eTransportSSU2;
		address->caps = static_cast<uint8_t> (data::RouterInfo::AddressCaps::eV4);
		address->port = remote.port ();
		address->i.Fill (7);
		address->s.Fill (8);
		session->SetAddress (address);
		session->SetRemoteEndpoint (remote);
		session->m_SourceConnID = 100;
		session->m_DestConnID = 200;
		session->SendTokenRequest ();
		assert (wire->sent == 1);
		assert (session->m_SentHandshakePacket);
		assert (session->m_SentHandshakePacket->headerXLen == 16);
		assert (session->m_SentHandshakePacket->payloadSize >= 8);
		const auto first = wire->last;
		session->ResendHandshakePacket ();
		assert (wire->sent == 2 && wire->last == first);
		// A stale DateTime invalidates the Retry before its termination
		// block can select a fallback for the pending request.
		const std::array<uint8_t, 19> staleRetry { eSSU2BlkDateTime, 0, 4, 0, 0, 0, 1,
			eSSU2BlkTermination, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, eSSU2TerminationReasonIncompatibleVersion };
		session->m_State = eSSU2SessionStateTokenReceived;
		session->HandlePayload (staleRetry.data (), staleRetry.size ());
		assert (session->m_IsInvalidMessage && !session->m_ReceivedTermination);
		assert (session->m_SentHandshakePacket && wire->sent == 2);
		session->SetState (eSSU2SessionStateUnknown);
		RouterPersistenceTestAccess::InstallIntro ();
		auto bob = std::make_shared<SSU2Session> (server);
		bob->SetRemoteEndpoint (remote);
		bob->m_SourceConnID = 200;
		bob->m_DestConnID = 100;
		assert (bob->SetVersion (2));
		bob->SendRetry ();
		assert (wire->sent == 3);
		auto retry = wire->last;
		auto stale = retry;
		assert (session->ProcessRetry (retry.data (), retry.size ()));
		assert (session->GetState () == eSSU2SessionStateSessionRequestSent && wire->sent == 4);
		assert (!server.FindOutgoingToken (remote));
		server.RemovePendingOutgoingSession (remote, session);
		assert (!session->ProcessRetry (stale.data (), stale.size ()) && wire->sent == 4);

		// A different source port cannot retire the pending handshake.
		bob->SetState (eSSU2SessionStateSessionCreatedSent);
		assert (server.AddSession (bob));
		std::array<uint8_t, 40> invalid { };
		const uint64_t id = bob->GetConnID () ^ CreateHeaderMask (context.GetSSU2IntroKey (), invalid.data () + 16);
		std::memcpy (invalid.data (), &id, sizeof (id));
		server.ProcessNextPacket (invalid.data (), invalid.size (), { remote.address (), 12346 });
		assert (server.m_LastSession == bob && !bob->IsTerminated ());
		server.ProcessNextPacket (invalid.data (), invalid.size (), remote);
		assert (!server.m_LastSession);
		server.GetService ().poll ();
		assert (bob->IsTerminated ());
		RouterPersistenceTestAccess::ResetIntro ();
	}

	static void CheckDelegatedSignatureLength ()
	{
		struct KeySigner final : data::RouterInfoSigner
		{
			explicit KeySigner (const data::PrivateKeys & keys_)
				: keys (keys_)
			{
			}
			bool Load (data::PrivateKeys &) override { return false; }
			bool Sign (std::span<const uint8_t>, std::span<uint8_t>) noexcept override { return false; }
			bool AllowsSSU2 () const noexcept override { return true; }
			bool SignSSU2 (const data::SSU2SignatureInput & input, std::span<uint8_t> signature) noexcept override
			{
				try
				{
					return keys.SignVerified (input.Body (), signature).has_value ();
				}
				catch (...)
				{
					return false;
				}
			}
			void Stop () noexcept override { }
			data::PrivateKeys keys;
		};
		auto keys = data::PrivateKeys::CreateRandomKeys (
			data::SIGNING_KEY_TYPE_DSA_SHA1, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto identity = keys.GetPublic ();
		assert (identity && identity->GetSignatureLen () == i2p::crypto::DSA_SIGNATURE_LENGTH);
		RouterPersistenceTestAccess::InstallDelegated (keys, std::make_shared<KeySigner> (keys));
		const auto & local = identity->GetIdentHash ();
		std::array<uint8_t, 42> payload { };
		std::copy (local.data (), local.data () + local.len, payload.begin ());
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		htobe32buf (payload.data () + 36, static_cast<uint32_t> (now));
		payload[40] = 2;
		const auto input = data::SSU2SignatureInput::Decode (
			data::SSU2SignatureInput::Purpose::BobReject, payload, { local.data (), local.len }, now);
		assert (input);
		SSU2Server server;
		server.m_SigningRun = std::make_shared<SSU2Server::SigningRun> ();
		server.m_SigningPool = std::make_unique<boost::asio::thread_pool> (1);
		std::promise<size_t> result;
		auto future = result.get_future ();
		assert (server.QueueSignature (
			*input, [&result] (std::span<const uint8_t> signature) { result.set_value (signature.size ()); }));
		for (int i = 0; i < 5000 && future.wait_for (std::chrono::milliseconds (0)) != std::future_status::ready; ++i)
		{
			server.GetService ().poll ();
			std::this_thread::sleep_for (std::chrono::milliseconds (1));
		}
		assert (future.wait_for (std::chrono::milliseconds (0)) == std::future_status::ready);
		assert (future.get () == identity->GetSignatureLen ());
		server.m_SigningRun->live.store (false);
		server.m_SigningPool->stop ();
		server.m_SigningPool->join ();
		server.m_SigningPool.reset ();
		server.m_SigningRun.reset ();
		RouterPersistenceTestAccess::ResetDelegated ();
	}

	static void Exercise (const std::shared_ptr<const data::IdentityEx> & identity)
	{
		using Endpoint = boost::asio::ip::udp::endpoint;
		const Endpoint remote (boost::asio::ip::make_address ("8.8.8.8"), 12345);
		auto wire = std::make_shared<Capture> ();
		SSU2Server server;
		server.SetNetworkTransport (wire);
		auto close = [&] (uint64_t id)
		{
			auto session = std::make_shared<SSU2Session> (server);
			auto address = std::make_shared<data::RouterInfo::Address> ();
			address->i.Fill (7);
			session->m_Address = address;
			session->SetRemoteEndpoint (remote);
			session->SetRemoteIdentity (identity);
			session->m_SourceConnID = id;
			session->m_DestConnID = 9999;
			session->m_SendPacketNum = 5;
			assert (session->UpdateReceivePacketNum (10));
			crypto::FillRandomBytes (session->m_KeyDataReceive);
			crypto::FillRandomBytes (session->m_KeyDataSend);
			session->m_State = eSSU2SessionStateEstablished;
			assert (server.AddSession (session));
			session->RequestTermination (eSSU2TerminationReasonIdleTimeout);
			assert (session->GetState () == eSSU2SessionStateClosing);
			uint8_t retry[12] { };
			assert (!session->SendData (retry, sizeof (retry)));
			std::weak_ptr<SSU2Session> owner = session;
			session.reset ();
			assert (server.GetService ().poll () && owner.expired ());
			assert (server.m_Sessions.empty () && !server.GetSessionUsage ().occupied);
		};
		// The production demultiplexer passes the unmasked ID.
		// Seal the remaining wire fields with the real AEAD.
		auto packet = [&] (uint64_t id, uint32_t number, uint8_t reason)
		{
			const auto & entry = server.m_Closing.at (id);
			SSU2Session::Header header { };
			header.ll[0] = id;
			htobe32buf (header.buf + 8, number);
			header.h.type = eSSU2Data;
			uint8_t plain[12] { eSSU2BlkTermination, 0, 9 };
			plain[11] = reason;
			uint8_t nonce[12];
			CreateNonce (number, nonce);
			std::array<uint8_t, 44> bytes { };
			assert (server.AEADChaCha20Poly1305Encrypt (
				plain, sizeof (plain), header.buf, 16, entry.receive, nonce, bytes.data () + 16, bytes.size () - 16));
			header.ll[1] ^= CreateHeaderMask (entry.receive + 32, bytes.data () + bytes.size () - 12);
			std::memcpy (bytes.data (), header.buf, 16);
			return bytes;
		};
		close (1);
		assert (wire->sent == 1 && server.GetCloseStats ().retained == 1);
		auto now = server.m_Closing.at (1).created + 250;
		auto late = packet (1, 11, eSSU2TerminationReasonIdleTimeout);
		const Endpoint other (remote.address (), 12346);
		assert (!server.HandleClosed (99, late.data (), late.size (), remote, now));
		assert (server.HandleClosed (1, late.data (), 39, remote, now));
		assert (server.HandleClosed (1, late.data (), late.size (), other, now));
		auto corrupt = late;
		corrupt[16] ^= 1;
		assert (server.HandleClosed (1, corrupt.data (), corrupt.size (), remote, now));
		assert (wire->sent == 1 && server.m_Closing.at (1).remaining == 3);
		assert (server.HandleClosed (1, late.data (), late.size (), remote, now));
		assert (wire->sent == 2 && wire->last.size () == 52);
		{
			const auto & entry = server.m_Closing.at (1);
			SSU2Session::Header header;
			std::memcpy (header.buf, wire->last.data (), 16);
			header.ll[0] ^= CreateHeaderMask (entry.intro, wire->last.data () + 28);
			header.ll[1] ^= CreateHeaderMask (entry.send + 32, wire->last.data () + 40);
			assert (header.ll[0] == 9999 && bufbe32toh (header.buf + 8) == 6 && header.h.type == eSSU2Data);
			uint8_t plain[20], nonce[12];
			CreateNonce (6, nonce);
			assert (server.AEADChaCha20Poly1305Decrypt (
				wire->last.data () + 16, sizeof (plain), header.buf, 16, entry.send, nonce, plain, sizeof (plain)));
			assert (plain[0] == eSSU2BlkAck && bufbe32toh (plain + 3) == 11);
			assert (plain[8] == eSSU2BlkTermination && plain[19] == eSSU2TerminationReasonTerminationReceived);
		}
		assert (server.HandleClosed (1, late.data (), late.size (), remote, now + 250));
		assert (wire->sent == 2);
		for (uint32_t number = 12; number <= 13; ++number)
		{
			now += 250;
			late = packet (1, number, eSSU2TerminationReasonIdleTimeout);
			assert (server.HandleClosed (1, late.data (), late.size (), remote, now));
		}
		assert (!server.m_Closing.contains (1) && server.GetCloseStats ().replied == 3);
		close (2);
		late = packet (2, 11, eSSU2TerminationReasonTerminationReceived);
		now = server.m_Closing.at (2).created;
		assert (server.HandleClosed (2, late.data (), late.size (), remote, now));
		assert (!server.m_Closing.contains (2) && server.GetCloseStats ().confirmed == 1);
		close (3);
		late = packet (3, 11, eSSU2TerminationReasonNormalClose);
		close (3);
		now = server.m_Closing.at (3).created;
		assert (server.HandleClosed (3, late.data (), late.size (), remote, now + 250));
		assert (server.GetCloseStats ().replied == 3);
		server.ExpireClosed (now + SSU2Server::CloseLifetimeMs);
		assert (server.m_Closing.empty () && server.GetCloseStats ().expired == 1);
		close (5);
		late = packet (5, 11, eSSU2TerminationReasonNormalClose);
		now = server.m_Closing.at (5).created;
		assert (server.HandleClosed (5, late.data (), late.size (), remote, now + 249));
		assert (server.m_Closing.at (5).remaining == 3);
		assert (server.HandleClosed (5, late.data (), late.size (), remote, now + SSU2Server::CloseLifetimeMs));
		assert (!server.m_Closing.contains (5) && server.GetCloseStats ().expired == 2);
		close (6);
		auto pending = std::make_shared<SSU2Session> (server);
		pending->m_SourceConnID = 6;
		pending->SetRemoteEndpoint (remote);
		assert (server.AddPendingOutgoingSession (pending));
		assert (server.m_Closing.empty ());
		server.RemovePendingOutgoingSession (remote, pending);
		pending.reset ();
		for (size_t n = 0; n < SSU2Server::MaxClosing; ++n) server.m_Closing.try_emplace (n + 10);
		close (4);
		assert (server.m_Closing.size () == SSU2Server::MaxClosing && !server.m_Closing.contains (4));
		server.Stop ();
		assert (server.m_Closing.empty ());
	}

	static void CheckDataPackets (const std::shared_ptr<const data::IdentityEx> & identity)
	{
		using Endpoint = boost::asio::ip::udp::endpoint;
		const Endpoint remote (boost::asio::ip::make_address ("8.8.8.8"), 12345);
		auto makeSession = [remote] (SSU2Server & server, uint64_t sourceId, uint64_t destId)
		{
			auto session = std::make_shared<SSU2Session> (server);
			auto address = std::make_shared<data::RouterInfo::Address> ();
			address->transportStyle = data::RouterInfo::eTransportSSU2;
			address->caps = static_cast<uint8_t> (data::RouterInfo::AddressCaps::eV4);
			address->host = remote.address ();
			address->port = remote.port ();
			address->published = true;
			address->i.Fill (7);
			address->s.Fill (8);
			session->SetAddress (address);
			session->SetRemoteEndpoint (remote);
			session->m_SourceConnID = sourceId;
			session->m_DestConnID = destId;
			session->m_SendPacketNum = 5;
			std::fill (session->m_KeyDataSend, session->m_KeyDataSend + sizeof (session->m_KeyDataSend), 0x33);
			std::fill (session->m_KeyDataReceive, session->m_KeyDataReceive + sizeof (session->m_KeyDataReceive), 0x44);
			session->SetState (eSSU2SessionStateEstablished);
			session->SetTerminationTimeout (SSU2_TERMINATION_TIMEOUT);
			return session;
		};

		// Decrypt one outgoing data packet from the capture transport.
		auto decryptOutgoing = [&] (SSU2Server & server, SSU2Session & session, const std::vector<uint8_t> & packet,
								   SSU2Session::Header & header, std::vector<uint8_t> & plain)
		{
			assert (packet.size () >= 40);
			header = SSU2Session::Header { };
			std::memcpy (header.buf, packet.data (), 16);
			header.ll[0] ^= CreateHeaderMask (session.m_Address->i, packet.data () + packet.size () - 24);
			header.ll[1] ^= CreateHeaderMask (session.m_KeyDataSend + 32, packet.data () + packet.size () - 12);
			const auto number = bufbe32toh (header.buf + 8);
			uint8_t nonce[12];
			CreateNonce (number, nonce);
			plain.resize (packet.size () - 32);
			assert (server.AEADChaCha20Poly1305Decrypt (packet.data () + 16, plain.size (), header.buf, 16,
				session.m_KeyDataSend, nonce, plain.data (), plain.size ()));
		};

		// Build one inbound Data packet using the synthetic session keys.
		auto buildInbound = [&] (SSU2Server & server, SSU2Session & session, uint32_t number, uint8_t flags,
								const std::vector<uint8_t> & plain)
		{
			SSU2Session::Header header { };
			header.ll[0] = session.m_SourceConnID;
			header.h.packetNum = htobe32 (number);
			header.h.type = eSSU2Data;
			header.h.flags[0] = flags;
			uint8_t nonce[12];
			CreateNonce (number, nonce);
			std::vector<uint8_t> packet (16 + plain.size () + 16);
			assert (server.AEADChaCha20Poly1305Encrypt (plain.data (), plain.size (), header.buf, 16,
				session.m_KeyDataReceive, nonce, packet.data () + 16, packet.size () - 16));
			header.ll[1] ^= CreateHeaderMask (session.m_KeyDataReceive + 32, packet.data () + packet.size () - 12);
			std::memcpy (packet.data (), header.buf, 16);
			return packet;
		};

		const std::vector<uint8_t> ackZero { eSSU2BlkAck, 0, 5, 0, 0, 0, 0, 0 };
		{
			// A rejected path cannot consume an authenticated number.
			// A valid change needs the challenge from that endpoint.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 88, 188);
			session->SetRemoteIdentity (identity);
			const Endpoint candidate (remote.address (), 12346);
			auto packet = buildInbound (server, *session, 1, 0, ackZero);
			for (const auto & invalid : { Endpoint (remote.address (), 443), Endpoint (remote.address (), 7657),
					 Endpoint (boost::asio::ip::make_address ("2001:4860:4860::8888"), 12345) })
			{
				session->ProcessData (packet.data (), packet.size (), invalid);
				assert (!session->IsMigrating () && session->m_ReceivedPackets.none () && !wire->sent);
			}
			session->ProcessData (packet.data (), packet.size (), candidate);
			assert (session->IsMigrating () && session->GetRemoteEndpoint () == remote && wire->sent == 1);
			server.UpdateOutgoingToken (remote, 42, UINT32_MAX);
			assert (server.GetIncomingToken (remote));
			std::vector<uint8_t> token { eSSU2BlkNewToken, 0, 12, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 1 };
			packet = buildInbound (server, *session, 2, 0, token);
			session->ProcessData (packet.data (), packet.size (), candidate);
			assert (server.m_OutgoingTokens.at (remote).first == 42 && !server.m_OutgoingTokens.contains (candidate));
			// Java compares an exact 8-byte PathResponse value. A longer
			// block is accepted by framing validation but must not complete
			// the migration.
			std::vector<uint8_t> wrongResponse { eSSU2BlkPathResponse, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
			htobuf64 (wrongResponse.data () + 3, session->m_PathChallenge->challenge);
			packet = buildInbound (server, *session, 3, 0, wrongResponse);
			session->ProcessData (packet.data (), packet.size (), candidate);
			assert (session->IsMigrating () && session->GetRemoteEndpoint () == remote);
			std::vector<uint8_t> response { eSSU2BlkPathResponse, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0 };
			htobuf64 (response.data () + 3, session->m_PathChallenge->challenge);
			packet = buildInbound (server, *session, 4, 0, response);
			session->ProcessData (packet.data (), packet.size (), candidate);
			assert (!session->IsMigrating () && session->GetRemoteEndpoint () == candidate);
			assert (!server.m_OutgoingTokens.contains (remote) && !server.m_IncomingTokens.contains (remote));
		}
		{
			// Bob reserves the grant through SessionCreated and repeats
			// it in ACK 0 before an establishment callback can send data.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto bob = makeSession (server, 90, 190);
			bob->SetRemoteIdentity (identity);
			bob->SetState (eSSU2SessionStateSessionCreatedSent);
			assert (server.AddSession (bob));
			bob->m_SendPacketNum = 0;
			constexpr uint32_t tag = 0x01020304;
			assert (server.AddRelay (tag, bob));
			bob->m_RelayTag = tag;
			assert (!server.FindRelaySession (tag));
			auto other = makeSession (server, 89, 189);
			assert (!server.AddRelay (tag, other));
			assert (bob->UpdateReceivePacketNum (0));
			std::array<uint8_t, 96> confirmed { 1, 2, 3 };
			bob->RememberSessionConfirmed (confirmed.data (), 87);
			assert (!bob->m_InboundConfirmation);
			bob->RememberSessionConfirmed (confirmed.data (), confirmed.size ());
			bob->AddOnEstablished ([&] { assert (wire->sent == 1); });
			bob->Established ();
			server.RemoveRelay (tag, other);
			assert (server.FindRelaySession (tag) == bob);
			SSU2Session::Header header { };
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *bob, wire->last, header, plain);
			assert (header.h.packetNum == 0 && plain.size () >= 15);
			assert (std::equal (ackZero.begin (), ackZero.end (), plain.begin ()));
			assert (plain[8] == eSSU2BlkRelayTag && bufbe16toh (plain.data () + 9) == 4);
			assert (bufbe32toh (plain.data () + 11) == tag);
			assert (!bob->UpdateReceivePacketNum (0));

			// An established request repeats the grant in a small reply.
			const uint8_t request[] { eSSU2BlkRelayTagRequest, 0, 0 };
			bob->HandlePayload (request, sizeof (request));
			assert (wire->sent == 2);
			decryptOutgoing (server, *bob, wire->last, header, plain);
			assert (plain.size () >= 10 && plain.size () <= 20);
			assert (plain[0] == eSSU2BlkRelayTag && bufbe32toh (plain.data () + 3) == tag);
			assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, plain.data (), plain.size ()));
			// A repeated SessionConfirmed never runs callbacks again.
			// Only the same wire image and endpoint can repeat ACK 0.
			assert (bob->m_InboundConfirmation);
			bob->m_InboundConfirmation->next = 0;
			bob->ProcessData (confirmed.data (), confirmed.size (), Endpoint (remote.address (), 12346));
			auto corrupt = confirmed;
			corrupt[32] ^= 1;
			bob->ProcessData (corrupt.data (), corrupt.size (), remote);
			assert (wire->sent == 2);
			const auto bytes = bob->GetNumSentBytes ();
			for (unsigned i = 0; i < 3; ++i)
			{
				assert (bob->m_InboundConfirmation);
				bob->m_InboundConfirmation->next = 0;
				bob->ProcessData (confirmed.data (), confirmed.size (), remote);
				assert (wire->sent == 3 + i && wire->last.size () <= confirmed.size ());
				decryptOutgoing (server, *bob, wire->last, header, plain);
				assert (bufbe32toh (header.buf + 8) == 2 + i && plain.size () >= 15);
				assert (std::equal (ackZero.begin (), ackZero.end (), plain.begin ()));
				assert (plain[8] == eSSU2BlkRelayTag && bufbe32toh (plain.data () + 11) == tag);
				if (bob->m_InboundConfirmation) bob->m_InboundConfirmation->next = UINT64_MAX;
				bob->ProcessData (confirmed.data (), confirmed.size (), remote);
				assert (wire->sent == 3 + i && bob->GetNumSentBytes () == bytes);
			}
			assert (!bob->m_InboundConfirmation);
			bob->Terminate ();
			assert (!server.FindRelaySession (tag) && server.AddRelay (tag, other));
			server.RemoveRelay (tag, bob);
			assert (server.FindRelaySession (tag) == other);
			server.RemoveRelay (tag, other);
		}
		for (bool lost : { false, true })
		{
			SSU2Server server;
			auto session = makeSession (server, 91, 191);
			session->SetRemoteIdentity (identity);
			session->SetState (eSSU2SessionStateSessionConfirmedSent);
			assert (server.AddSession (session));
			session->m_SendPacketNum = 1;
			session->m_SentHandshakePacket = std::make_unique<SSU2Session::HandshakePacket> ();
			int established = 0;
			session->AddOnEstablished ([&] { ++established; });
			const std::vector<uint8_t> data { eSSU2BlkPadding, 0, 5, 0, 0, 0, 0, 0 };
			auto packet = buildInbound (server, *session, lost ? 1 : 0, 0, lost ? data : ackZero);
			session->ProcessData (packet.data (), packet.size (), Endpoint (remote.address (), 12346));
			assert (!established && session->m_SentHandshakePacket);
			auto corrupt = packet;
			corrupt[16] ^= 1;
			session->ProcessData (corrupt.data (), corrupt.size (), remote);
			assert (!established && session->m_SentHandshakePacket);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (established == 1 && session->IsEstablished () && !session->m_SentHandshakePacket);
			if (lost)
			{
				auto late = buildInbound (server, *session, 0, 0, ackZero);
				session->ProcessData (late.data (), late.size (), remote);
				assert (session->GetHighestReceivedPacketNum () == 1);
			}
			const auto bytes = session->GetNumReceivedBytes ();
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (session->GetNumReceivedBytes () == bytes && established == 1);
		}
		{
			SSU2Server server;
			auto session = makeSession (server, 92, 192);
			session->SetRemoteIdentity (identity);
			session->SetState (eSSU2SessionStateSessionConfirmedSent);
			assert (server.AddSession (session));
			session->m_SendPacketNum = 1;
			session->m_SentHandshakePacket = std::make_unique<SSU2Session::HandshakePacket> ();
			const std::vector<uint8_t> later { eSSU2BlkAck, 0, 5, 0, 0, 0, 1, 0 };
			auto packet = buildInbound (server, *session, 1, 0, later);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (session->GetState () == eSSU2SessionStateSessionConfirmedSent && session->m_SentHandshakePacket);
			auto valid = buildInbound (server, *session, 0, 0, ackZero);
			session->ProcessData (valid.data (), valid.size (), remote);
			assert (session->IsEstablished () && !session->m_SentHandshakePacket);
		}
		{
			SSU2Server server;
			auto session = makeSession (server, 95, 195);
			session->SetRemoteIdentity (identity);
			session->SetState (eSSU2SessionStateSessionConfirmedSent);
			assert (server.AddSession (session));
			session->m_SendPacketNum = 4;
			session->m_SentHandshakePacket = std::make_unique<SSU2Session::HandshakePacket> ();
			auto sent = std::make_shared<SSU2SentPacket> ();
			sent->numResends = 1;
			session->m_SentPackets.emplace (1, sent);
			session->m_SentPackets.emplace (3, sent);
			const std::vector<uint8_t> later { eSSU2BlkAck, 0, 5, 0, 0, 0, 1, 0 };
			auto packet = buildInbound (server, *session, 1, 0, later);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (!session->IsEstablished () && session->m_SentHandshakePacket);
			assert (!session->m_SentPackets.contains (1) && session->m_SentPackets.contains (3));
			session->AddOnEstablished ([&] { assert (session->m_SentPackets.empty ()); });
			const std::vector<uint8_t> range { eSSU2BlkAck, 0, 7, 0, 0, 0, 3, 0, 2, 1 };
			packet = buildInbound (server, *session, 2, 0, range);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (session->IsEstablished () && !session->m_SentHandshakePacket);
		}
		for (bool closing : { false, true })
		{
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 93, 193);
			session->SetRemoteIdentity (identity);
			session->SetState (eSSU2SessionStateSessionConfirmedSent);
			assert (server.AddSession (session));
			session->m_SendPacketNum = 1;
			int established = 0;
			session->AddOnEstablished ([&] { ++established; });
			auto first = ackZero;
			if (closing)
				first.insert (first.end (), { eSSU2BlkTermination, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
			else
				first.push_back (eSSU2BlkPadding); // truncated trailing block
			auto packet = buildInbound (server, *session, 0, 0, first);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (session->GetState () == eSSU2SessionStateFailed && !established);
			assert (wire->sent == (closing ? 1u : 0u));
			assert (server.GetService ().poll () && session->IsTerminated () && !established);
		}
		{
			SSU2Server server;
			auto session = makeSession (server, 94, 194);
			for (uint32_t n = 0; n < 5; ++n)
			{
				auto sent = std::make_shared<SSU2SentPacket> ();
				sent->numResends = 1; // no RTT or MTU sampling
				session->m_SentPackets.emplace (n, sent);
			}
			// A later invalid pair cannot retire a valid prefix.
			const std::vector<uint8_t> invalid { eSSU2BlkAck, 0, 7, 0, 0, 0, 4, 1, 1, 3 };
			session->HandlePayload (invalid.data (), invalid.size ());
			assert (session->HasInvalidPayload () && session->m_SentPackets.size () == 5);
			const std::vector<uint8_t> valid { eSSU2BlkAck, 0, 7, 0, 0, 0, 4, 1, 1, 2 };
			session->HandlePayload (valid.data (), valid.size ());
			assert (!session->HasInvalidPayload () && session->m_SentPackets.size () == 1);
			assert (session->m_SentPackets.contains (2));
		}

		{
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 100, 200);
			const uint64_t oldActivity = i2p::util::GetSecondsSinceEpoch () - 100;
			session->SetLastActivityTimestamp (oldActivity);
			const uint64_t pingTime = 1700000000000ULL;
			assert (session->GetLastFirewallPingTimestamp () == 0);
			assert (session->m_SentPackets.empty ());
			assert (session->SendFirewallPing (pingTime));
			assert (wire->sent == 1);
			assert (session->m_SendPacketNum == 6);
			assert (session->m_SentPackets.empty ());
			assert (session->GetLastActivityTimestamp () == oldActivity);
			assert (session->GetLastFirewallPingTimestamp () == pingTime);
			assert (session->IsTerminationTimeoutExpired (oldActivity + SSU2_TERMINATION_TIMEOUT));
			SSU2Session::Header header;
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (header.h.type == eSSU2Data);
			assert (header.h.connID == 200ULL);
			assert (bufbe32toh (header.buf + 8) == 5u);
			assert (header.h.flags[0] == 0u);
			assert ((header.h.flags[0] & SSU2_FLAG_IMMEDIATE_ACK_REQUESTED) == 0u);
			assert (IsSSU2FirewallPingPayload (
				eSSU2SessionStateEstablished, plain.data (), plain.size (), header.h.flags[0]));
			assert (plain[0] == eSSU2BlkPadding);
			assert (static_cast<size_t> (bufbe16toh (plain.data () + 1)) + 3 == plain.size ());
			assert (plain.size () >= 8u);
		}
		{
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 101, 201);
			const uint64_t oldActivity = i2p::util::GetSecondsSinceEpoch () - 100;
			session->SetLastActivityTimestamp (oldActivity);
			session->SendKeepAlive ();
			assert (wire->sent == 1);
			assert (session->m_SendPacketNum == 6);
			assert (session->m_SentPackets.empty ());
			assert (session->GetLastActivityTimestamp () >= i2p::util::GetSecondsSinceEpoch () - 1);
			assert (session->GetLastFirewallPingTimestamp () == 0);
			SSU2Session::Header header;
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (header.h.type == eSSU2Data);
			assert (header.h.flags[0] & SSU2_FLAG_IMMEDIATE_ACK_REQUESTED);
			assert (!IsSSU2FirewallPingPayload (
				eSSU2SessionStateEstablished, plain.data (), plain.size (), header.h.flags[0]));
			assert (plain[0] == eSSU2BlkPadding);
		}
		{
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 102, 202);
			const uint64_t before = session->m_SendPacketNum;
			session->SetState (eSSU2SessionStateClosing);
			assert (!session->SendFirewallPing (123456));
			assert (wire->sent == 0);
			assert (session->m_SendPacketNum == before);
			assert (session->GetLastFirewallPingTimestamp () == 0);
			session->SetState (eSSU2SessionStateEstablished);
			session->m_Address.reset ();
			assert (!session->SendFirewallPing (123456));
			assert (wire->sent == 0);
			assert (session->m_SendPacketNum == before);
			assert (session->GetLastFirewallPingTimestamp () == 0);
		}
		{
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 103, 203);
			const uint64_t oldActivity = i2p::util::GetSecondsSinceEpoch () - 100;
			session->SetLastActivityTimestamp (oldActivity);
			session->m_IsDataReceived = false;
			const std::vector<uint8_t> padding { eSSU2BlkPadding, 0, 5, 0, 0, 0, 0, 0 };
			// Each inbound packet has its own sequence number.
			auto pingPacket = buildInbound (server, *session, 0, 0, padding);
			const size_t receivedBefore = session->GetNumReceivedBytes ();
			session->ProcessData (pingPacket.data (), pingPacket.size (), remote);
			assert (session->GetLastActivityTimestamp () == oldActivity);
			assert (!session->m_IsDataReceived);
			assert (session->GetNumReceivedBytes () == receivedBefore);

			auto keepAlivePacket = buildInbound (server, *session, 1, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED, padding);
			const auto nowBefore = i2p::util::GetSecondsSinceEpoch ();
			session->ProcessData (keepAlivePacket.data (), keepAlivePacket.size (), remote);
			assert (session->GetLastActivityTimestamp () >= nowBefore);
			assert (session->m_IsDataReceived);
			assert (session->GetNumReceivedBytes () == receivedBefore + keepAlivePacket.size ());

			// Nonconforming ACK-only replies still refresh activity under
			// the existing broad accounting (documented residual).
			session->SetLastActivityTimestamp (oldActivity);
			session->m_IsDataReceived = false;
			const std::vector<uint8_t> ackBlock { eSSU2BlkAck, 0, 5, 0, 0, 0, 1, 0 };
			auto ackPacket = buildInbound (server, *session, 2, 0, ackBlock);
			const size_t ackSize = ackPacket.size ();
			session->ProcessData (ackPacket.data (), ackPacket.size (), remote);
			assert (session->GetLastActivityTimestamp () >= nowBefore);
			assert (!session->m_IsDataReceived);
			assert (session->GetNumReceivedBytes () == receivedBefore + keepAlivePacket.size () + ackSize);
		}
		{
			// Java PacketBuilder2 inserts DateTime at packet numbers
			// 255 mod 256 when the pre-padding payload plus 7 bytes fits the
			// current MTU payload budget.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 104, 204);
			const std::array<uint8_t, 8> ackOnly { eSSU2BlkAck, 0, 5, 0, 0, 0, 0, 0 };
			session->m_SendPacketNum = 255;
			session->m_MaxPayloadSize = ackOnly.size ();
			assert (session->SendData (ackOnly.data (), ackOnly.size ()));
			SSU2Session::Header header;
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (bufbe32toh (header.buf + 8) == 255u);
			assert (plain == std::vector<uint8_t> (ackOnly.begin (), ackOnly.end ()));

			session->m_SendPacketNum = 255;
			session->m_MaxPayloadSize = ackOnly.size () + 7;
			assert (session->SendData (ackOnly.data (), ackOnly.size ()));
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (bufbe32toh (header.buf + 8) == 255u);
			assert (plain.size () == ackOnly.size () + 7);
			assert (plain[0] == eSSU2BlkAck);
			assert (plain[8] == eSSU2BlkDateTime && bufbe16toh (plain.data () + 9) == 4);
			assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, plain.data (), plain.size ()));
		}
		{
			// SendQueue must carry the periodic DateTime too, before padding.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			transports.Budget (false).Reset (1024, 1024);
			auto session = makeSession (server, 105, 205);
			session->SetRemoteIdentity (identity);
			session->m_SendPacketNum = 255;
			auto msg = NewI2NPShortMessage ();
			assert (msg);
			msg->FillI2NPMessageHeader (eI2NPData, 1);
			msg->SetEnqueueTime (i2p::util::GetMonotonicMicroseconds ());
			session->m_SendQueue.push_back (msg);
			session->SendQueue ();
			assert (wire->sent == 1);
			SSU2Session::Header header;
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (bufbe32toh (header.buf + 8) == 255u);
			bool sawDateTime = false, sawPadding = false;
			for (size_t off = 0; off < plain.size ();)
			{
				assert (plain.size () - off >= 3);
				const uint8_t type = plain[off];
				const size_t size = bufbe16toh (plain.data () + off + 1);
				assert (off + 3 + size <= plain.size ());
				if (type == eSSU2BlkDateTime) sawDateTime = true;
				if (type == eSSU2BlkPadding)
				{
					sawPadding = true;
					assert (off + 3 + size == plain.size ());
				}
				off += 3 + size;
			}
			assert (sawDateTime && sawPadding);
			assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, plain.data (), plain.size ()));
			assert (session->m_SendPacketNum == 256);
		}
		{
			// Established DateTime updates only the per-peer clock skew
			// observation (Java PeerState2.gotDateTime) without terminating.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 106, 206);
			session->SetRemoteIdentity (identity);
			session->m_RTT = 200;
			const uint32_t behind = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () - 3);
			std::vector<uint8_t> dated { eSSU2BlkDateTime, 0, 4, 0, 0, 0, 0, eSSU2BlkPadding, 0, 0 };
			htobe32buf (dated.data () + 3, behind);
			auto packet = buildInbound (server, *session, 0, 0, dated);
			const uint64_t before = i2p::util::GetMillisecondsSinceEpoch ();
			session->ProcessData (packet.data (), packet.size (), remote);
			const uint64_t after = i2p::util::GetMillisecondsSinceEpoch ();
			assert (session->IsEstablished () && !session->IsTerminated ());
			const auto skew = session->GetRemoteClockSkew ();
			assert (skew.has_value ());
			const double low = static_cast<double> (before) - static_cast<double> (behind) * 1000.0 - 101.0;
			const double high = static_cast<double> (after) - static_cast<double> (behind) * 1000.0 - 99.0;
			assert (*skew >= low && *skew <= high);
			assert (wire->sent == 0);
			const double firstSkew = *skew;

			const uint32_t ahead = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 3);
			htobe32buf (dated.data () + 3, ahead);
			packet = buildInbound (server, *session, 1, 0, dated);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (session->IsEstablished () && !session->IsTerminated ());
			const auto updated = session->GetRemoteClockSkew ();
			assert (updated && *updated < firstSkew && !session->m_ReceivedTermination);
		}
		{
			// SendTermination adds NewToken only for the Java clean-close
			// reasons, only when shouldSendToken is set, and only if it fits.
			auto checkTermination = [&] (SSU2TerminationReason reason, bool shouldSendToken, bool seedToken,
									size_t maxPayload, bool expectToken)
			{
				auto wire = std::make_shared<Capture> ();
				SSU2Server server;
				server.SetNetworkTransport (wire);
				auto session = makeSession (server, 120, 220);
				session->SetRemoteIdentity (identity);
				session->m_SendPacketNum = 10;
				session->m_MaxPayloadSize = maxPayload;
				session->m_ShouldSendToken = shouldSendToken;
				uint64_t issued = 0;
				uint32_t issuedExpiry = 0;
				if (seedToken)
				{
					const auto token = server.NewIncomingToken (remote);
					assert (token.first && token.second);
					issued = token.first;
					issuedExpiry = token.second;
				}
				session->m_TerminationReason = reason;
				assert (session->SendTermination ());
				assert (wire->sent == 1);
				SSU2Session::Header header;
				std::vector<uint8_t> plain;
				decryptOutgoing (server, *session, wire->last, header, plain);
				bool sawToken = false, sawTermination = false;
				for (size_t off = 0; off < plain.size ();)
				{
					assert (plain.size () - off >= 3);
					const uint8_t type = plain[off];
					const size_t size = bufbe16toh (plain.data () + off + 1);
					assert (off + 3 + size <= plain.size ());
					if (type == eSSU2BlkNewToken)
					{
						sawToken = true;
						assert (size == 12);
						uint64_t token = 0;
						std::memcpy (&token, plain.data () + off + 7, 8);
						assert (token != 0);
						if (seedToken)
						{
							assert (token == issued);
							assert (bufbe32toh (plain.data () + off + 3)
								== issuedExpiry - SSU2_TOKEN_EXPIRATION_THRESHOLD);
						}
					}
					else if (type == eSSU2BlkTermination)
					{
						sawTermination = true;
						assert (size >= 9);
						assert (plain[off + 3 + 8] == static_cast<uint8_t> (reason));
					}
					off += 3 + size;
				}
				assert (sawTermination && sawToken == expectToken);
				assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, plain.data (), plain.size ()));
			};
			checkTermination (eSSU2TerminationReasonNormalClose, true, true, 1420, true);
			checkTermination (eSSU2TerminationReasonTerminationReceived, true, true, 1420, true);
			checkTermination (eSSU2TerminationReasonIdleTimeout, true, true, 1420, true);
			checkTermination (eSSU2TerminationReasonRouterShutdown, true, true, 1420, false);
			checkTermination (eSSU2TerminationReasonTimeout, true, true, 1420, false);
			checkTermination (eSSU2TerminationReasonNormalClose, false, false, 1420, false);
			checkTermination (eSSU2TerminationReasonNormalClose, true, true, 20, false);
			checkTermination (eSSU2TerminationReasonNormalClose, true, false, 1420, true);
		}
		{
			// A bounded non-8-byte PathChallenge is forwarded verbatim by
			// PathResponse, while the session remains established.
			auto wire = std::make_shared<Capture> ();
			SSU2Server server;
			server.SetNetworkTransport (wire);
			auto session = makeSession (server, 107, 207);
			session->SetRemoteIdentity (identity);
			const std::vector<uint8_t> challenge { eSSU2BlkPathChallenge, 0, 9, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
			auto packet = buildInbound (server, *session, 0, 0, challenge);
			session->ProcessData (packet.data (), packet.size (), remote);
			assert (wire->sent == 1 && !session->IsMigrating ());
			SSU2Session::Header header;
			std::vector<uint8_t> plain;
			decryptOutgoing (server, *session, wire->last, header, plain);
			assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateEstablished, plain.data (), plain.size ()));
			bool sawResponse = false;
			for (size_t off = 0; off < plain.size ();)
			{
				assert (plain.size () - off >= 3);
				const uint8_t type = plain[off];
				const size_t size = bufbe16toh (plain.data () + off + 1);
				assert (off + 3 + size <= plain.size ());
				if (type == eSSU2BlkPathResponse)
				{
					sawResponse = true;
					assert (size == 9);
					assert (std::equal (challenge.begin () + 3, challenge.end (), plain.begin () + off + 3));
				}
				off += 3 + size;
			}
			assert (sawResponse);
		}
	}
};
}

namespace
{
void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	out.push_back (static_cast<uint8_t> (value >> 8));
	out.push_back (static_cast<uint8_t> (value));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	for (int shift = 56; shift >= 0; shift -= 8) out.push_back (static_cast<uint8_t> (value >> shift));
}

void AppendString (std::vector<uint8_t> & out, std::string_view value)
{
	assert (value.size () <= 255);
	out.push_back (static_cast<uint8_t> (value.size ()));
	out.insert (out.end (), value.begin (), value.end ());
}

// RouterInfo mappings are sequences of length-prefixed key, '=', value
// and ';'.
void AppendParam (std::string & out, std::string_view key, std::string_view value)
{
	assert (key.size () <= 255 && value.size () <= 255);
	out.push_back (static_cast<char> (key.size ()));
	out.append (key);
	out.push_back ('=');
	out.push_back (static_cast<char> (value.size ()));
	out.append (value);
	out.push_back (';');
}

// True when the serialized mapping contains `key=value;` with both
// strings length-prefixed exactly as ExtractParam()/Java
// DataHelper.readProperties() expect. A value that was split into
// several length-prefixed strings (0x01 '4' ',' 0x01 '3') is not the
// same wire form as one value (0x03 '4' ',' '3'), which is what the
// regression below pins.
bool ContainsSealedParam (const uint8_t * buf, size_t len, std::string_view key, std::string_view value)
{
	assert (buf && key.size () <= 255 && value.size () <= 255);
	std::vector<uint8_t> pattern;
	pattern.push_back (static_cast<uint8_t> (key.size ()));
	pattern.insert (pattern.end (), key.begin (), key.end ());
	pattern.push_back ('=');
	pattern.push_back (static_cast<uint8_t> (value.size ()));
	pattern.insert (pattern.end (), value.begin (), value.end ());
	pattern.push_back (';');
	return std::search (buf, buf + len, pattern.begin (), pattern.end ()) != buf + len;
}

std::string NonPublishedSSU2Options (std::string_view caps, bool withIntroducer)
{
	const uint8_t staticKey[32] = { };
	const uint8_t introKey[32] = { };

	std::string options;
	AppendParam (options, "caps", caps);
	AppendParam (options, "s", i2p::data::ByteStreamToBase64 (staticKey, sizeof (staticKey)));
	AppendParam (options, "i", i2p::data::ByteStreamToBase64 (introKey, sizeof (introKey)));
	AppendParam (options, "v", "2");
	if (withIntroducer)
	{
		uint8_t introducer[32];
		memset (introducer, 0x11, sizeof (introducer));
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		AppendParam (options, "itag0", "12345");
		AppendParam (options, "ih0", i2p::data::ByteStreamToBase64 (introducer, sizeof (introducer)));
		AppendParam (options, "iexp0", std::to_string (now + 3600));
	}
	return options;
}

std::vector<uint8_t> BuildBody (const std::string & options, std::string_view routerCaps = "O")
{
	std::vector<uint8_t> body;
	AppendBe64 (body, 1700000000000ULL); // timestamp in milliseconds

	body.push_back (1); // one address
	body.push_back (0); // cost
	AppendBe64 (body, 0); // date
	AppendString (body, "SSU2");
	AppendBe16 (body, static_cast<uint16_t> (options.size ()));
	body.insert (body.end (), options.begin (), options.end ());

	body.push_back (0); // peers (never parsed)

	std::string properties;
	AppendParam (properties, "caps", routerCaps);
	AppendParam (properties, "netId", std::to_string (i2p::context.GetNetID ()));
	AppendParam (properties, "router.version", "2.50.0");
	AppendBe16 (body, static_cast<uint16_t> (properties.size ()));
	body.insert (body.end (), properties.begin (), properties.end ());
	return body;
}

std::vector<uint8_t> SignRouterInfo (const i2p::data::PrivateKeys & keys, const std::vector<uint8_t> & body)
{
	auto identity = keys.GetPublic ();
	assert (identity);

	std::vector<uint8_t> buffer (identity->GetFullLen ());
	assert (identity->ToBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	buffer.insert (buffer.end (), body.begin (), body.end ());

	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

std::shared_ptr<i2p::data::RouterInfo> Parse (const i2p::data::PrivateKeys & keys, const std::string & options,
	std::string_view routerCaps = "O")
{
	const auto buffer = SignRouterInfo (keys, BuildBody (options, routerCaps));
	return std::make_shared<i2p::data::RouterInfo> (buffer.data (), buffer.size ());
}

void TestShouldSendToken (const i2p::data::PrivateKeys & keys)
{
	const auto options = NonPublishedSSU2Options ("B4", false);
	assert (i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "R")));
	assert (i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "Rf")));
	assert (i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "RO")));
	assert (!i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "O")));
	assert (!i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "RL")));
	assert (!i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "RE")));
	assert (!i2p::transport::ShouldSendSSU2Token (*Parse (keys, options, "RG")));
}

void TestDualFamilyAddressSplit (const i2p::data::PrivateKeys & keys)
{
	auto router = Parse (keys, NonPublishedSSU2Options ("B46", true));
	assert (!router->IsUnreachable ());
	auto v4 = router->GetSSU2V4Address ();
	auto v6 = router->GetSSU2V6Address ();
	assert (v4 && v6);
	// Java publishes separate per-family RouterAddresses; a single "B46"
	// entry must not make one object impersonate both families.
	assert (v4 != v6);
	assert (v4->IsV4 () && !v4->IsV6 ());
	assert (v6->IsV6 () && !v6->IsV4 ());
	assert (v4->UsesIntroducer () && v6->UsesIntroducer ());
	assert (v4->IsReachableSSU () && v6->IsReachableSSU ());
	assert (v4->IsPeerTesting () && v6->IsPeerTesting ());
	assert (router->IsSSU2PeerTesting (true));
	assert (router->IsSSU2PeerTesting (false));
	assert (!router->IsPublished (true));
	assert (!router->IsPublished (false));
}

void TestUnpublishedAddressWithoutEndpointIsNotReachable ()
{
	i2p::data::RouterInfo::Address addr { };
	addr.transportStyle = i2p::data::RouterInfo::eTransportSSU2;
	addr.caps = i2p::data::RouterInfo::eV4;
	addr.port = 12345;
	addr.ssu = std::make_unique<i2p::data::RouterInfo::SSUExt> ();
	addr.published = true; // e.g. SetReachable() before an Address block
	assert (!addr.IsReachableSSU ());

	addr.host = boost::asio::ip::make_address ("8.8.8.8");
	assert (addr.IsReachableSSU ());

	addr.host = boost::asio::ip::address ();
	i2p::data::RouterInfo::Introducer introducer;
	introducer.iTag = 1;
	introducer.iExp = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + 60);
	introducer.iH.Fill (0x22);
	addr.ssu->introducers.push_back (introducer);
	assert (addr.IsReachableSSU ());
}

void TestPQPublicationUsesPerFamilyMTU (const i2p::data::PrivateKeys & keys)
{
	i2p::data::LocalRouterInfo local;
	local.SetRouterIdentity (keys.GetPublic ());
	const uint8_t staticKey[32] = { };
	const uint8_t introKey[32] = { };
	local.AddSSU2Address (staticKey, introKey, 12345, i2p::data::RouterInfo::eV4 | i2p::data::RouterInfo::eV6);

	auto addresses = local.GetAddresses ();
	assert (addresses);
	auto v4 = (*addresses)[i2p::data::RouterInfo::eSSU2V4Idx];
	auto v6 = (*addresses)[i2p::data::RouterInfo::eSSU2V6Idx];
	assert (v4 && v6 && v4 != v6);
	assert (v4->IsV4 () && !v4->IsV6 ());
	assert (v6->IsV6 () && !v6->IsV4 ());

	// The provider decides which advertised parameter sets can be
	// selected.
	bool has3 = false, has4 = false;
#if OPENSSL_PQ
	has3 = i2p::crypto::CanPublishPQ (3);
	has4 = i2p::crypto::CanPublishPQ (4);
#endif

	// Simulate PublishSSU2Address(): pq=4 requested for both families, but
	// only the IPv4 interface has a low MTU. ML-KEM-768 needs 1318 bytes
	// on IPv4 (PeerState2.MIN_MLKEM768_IPV4_MTU).
	v4->v = 4;
	v4->ssu->mtu = 1280;
	v4->caps |= i2p::data::RouterInfo::eSSUTesting;
	v6->v = 4;
	v6->ssu->mtu = 0; // unknown, treated as the default link MTU
	v6->caps |= i2p::data::RouterInfo::eSSUTesting;

	local.UpdateCaps (0);
	local.SetProperty ("netId", std::to_string (i2p::context.GetNetID ()));
	local.SetProperty ("router.version", "2.50.0");
	local.CreateBuffer (keys);
	assert (local.GetBuffer () && local.GetBufferLen ());

	// The published preference list is one length-prefixed value whose
	// commas separate entries ("4,3"), exactly like Java
	// DataHelper.writeProperties(). Splitting it into two values around
	// a raw comma desynchronizes every reader, including our own
	// ExtractParam(), and made this RouterInfo unparseable.
	const auto * sealed = local.GetBuffer ();
	const auto sealedLen = local.GetBufferLen ();
	// IPv4 has a low MTU, so it advertises ML-KEM-512 only; IPv6 has an
	// unknown MTU and keeps the Java-compatible "4,3" preference list.
	if (has3) assert (ContainsSealedParam (sealed, sealedLen, "pq", "3"));
	if (has4) assert (ContainsSealedParam (sealed, sealedLen, "pq", has3 ? "4,3" : "4"));
	if (!has3 && !has4) assert (!ContainsSealedParam (sealed, sealedLen, "pq", "3"));

	i2p::data::RouterInfo parsed (sealed, sealedLen);
	assert (!parsed.IsUnreachable ());
	auto pv4 = parsed.GetSSU2V4Address ();
	auto pv6 = parsed.GetSSU2V6Address ();
	assert (pv4 && pv6 && pv4 != pv6);

	// IPv4: published "pq=3". A low MTU prevents ML-KEM-768, so use
	// version 3
	// only when the provider supplies ML-KEM-512.
	assert (pv4->ssu && pv4->ssu->mtu == 1280);
	assert (pv4->v == (has3 ? 3 : 2));
	assert (pv4->SupportsSSU2Version (3) == has3);
	assert (!pv4->SupportsSSU2Version (4));

	// IPv6: unknown MTU keeps the Java-compatible "4,3" list when
	// available.
	assert (pv6->ssu && pv6->ssu->mtu == 0);
	assert (pv6->v == (has4 ? 4 : (has3 ? 3 : 2)));
	assert (pv6->SupportsSSU2Version (4) == has4);
	assert (pv6->SupportsSSU2Version (3) == has3);

	// "B" survives serialization for non-published addresses.
	assert (pv4->IsPeerTesting () && pv6->IsPeerTesting ());
}

void TestPathMtu ()
{
	using namespace i2p::transport;
	SSU2PathMtu path;
	path.Reset (1440, false, 2, 1, false);
	assert (path.Current () == 1440 && path.Ceiling () == 1440);
	// A loss burst containing small packets points to congestion.
	for (int i = 0; i < 10; ++i) path.Timeout (128, 1440);
	assert (path.Current () == 1440);
	path.Ack (1, 200);
	for (int i = 0; i < 2; ++i) path.Timeout (1420, 1440);
	assert (path.Current () == 1440);
	path.Timeout (1440, 1440);
	assert (path.Current () == 1376 && path.Ceiling () == 1440);
	for (uint32_t n = 2; n < 65; ++n) path.Ack (n, 1376);
	assert (path.Current () == 1376);
	path.Ack (65, 1376);
	assert (path.Current () == 1440);
	for (int i = 0; i < 40; ++i) path.Timeout (path.Current (), path.Current ());
	assert (path.Current () == 1220);

	path.Reset (1440, true, 2, 100, true);
	assert (path.Current () == 1200 && path.Ceiling () == 1408);
	for (uint32_t n = 0; n < 100; ++n) path.Ack (n, 1200);
	assert (path.Current () == 1200);
	for (uint32_t n = 100; n < 132; ++n) path.Ack (n, 1200);
	assert (path.Current () == 1264);
	for (uint32_t n = 132; n < 300; ++n) path.Ack (n, path.Current ());
	assert (path.Current () == 1408);
	path.Reset (1300, false, 4, 300, true);
	assert (path.Current () == SSU2_MLKEM768_MIN_PAYLOAD_SIZE);
	for (uint32_t n = 300; n < 332; ++n) path.Ack (n, path.Current ());
	assert (path.Current () == 1300);
	path.Reset (1230, true, 4, 400, true);
	assert (path.Current () == 1230 && path.Ceiling () == 1230);
}

void TestStatePayloadBlockMatrix ()
{
	using namespace i2p::transport;

	auto expectOnly = [] (SSU2SessionState state, std::initializer_list<uint8_t> allowedBlocks)
	{
		for (int block = 0; block < 256; block++)
		{
			bool expected = false;
			for (auto allowed : allowedBlocks)
				if (allowed == block)
				{
					expected = true;
					break;
				}
			assert (IsSSU2PayloadBlockAllowedForState (state, static_cast<uint8_t> (block)) == expected);
		}
	};

	expectOnly (eSSU2SessionStateTokenRequestReceived, { eSSU2BlkDateTime, eSSU2BlkPadding, eSSU2BlkTermination });
	expectOnly (eSSU2SessionStateSessionRequestReceived,
		{ eSSU2BlkDateTime, eSSU2BlkPadding, eSSU2BlkRelayTagRequest, eSSU2BlkTermination });
	expectOnly (eSSU2SessionStateSessionCreatedReceived,
		{ eSSU2BlkDateTime, eSSU2BlkAddress, eSSU2BlkNewToken, eSSU2BlkRelayTag, eSSU2BlkPadding });
	expectOnly (eSSU2SessionStateTokenReceived, // Retry
		{ eSSU2BlkDateTime, eSSU2BlkAddress, eSSU2BlkPadding, eSSU2BlkTermination });
	expectOnly (eSSU2SessionStateSessionCreatedSent, // SessionConfirmed remainder
		{ eSSU2BlkRouterInfo, eSSU2BlkOptions, eSSU2BlkPadding });

	// Data-phase states intentionally keep the full block set.
	for (int block = 0; block < 256; block++)
		assert (IsSSU2PayloadBlockAllowedForState (eSSU2SessionStateEstablished, static_cast<uint8_t> (block)));

	// Independent pre-auth guards used by HandlePeerTest/HandleI2NPMsg and
	// HandleAddress.
	assert (IsSSU2EstablishedPayloadContext (eSSU2SessionStateEstablished, true));
	assert (!IsSSU2EstablishedPayloadContext (eSSU2SessionStateEstablished, false));
	for (auto state :
		{ eSSU2SessionStateUnknown, eSSU2SessionStateTokenRequestReceived, eSSU2SessionStateSessionRequestReceived,
			eSSU2SessionStateSessionCreatedSent, eSSU2SessionStateSessionCreatedReceived,
			eSSU2SessionStateTokenReceived, eSSU2SessionStateSessionConfirmedSent, eSSU2SessionStateIntroduced })
		assert (!IsSSU2EstablishedPayloadContext (state, true));

	assert (IsSSU2AddressBlockContextAllowed (eSSU2SessionStateEstablished, true));
	assert (IsSSU2AddressBlockContextAllowed (eSSU2SessionStateSessionCreatedReceived, true));
	assert (IsSSU2AddressBlockContextAllowed (eSSU2SessionStateTokenReceived, true));
	assert (!IsSSU2AddressBlockContextAllowed (eSSU2SessionStateEstablished, false));
	assert (!IsSSU2AddressBlockContextAllowed (eSSU2SessionStateSessionRequestReceived, true));
	assert (!IsSSU2AddressBlockContextAllowed (eSSU2SessionStateTokenRequestReceived, true));
	assert (!IsSSU2AddressBlockContextAllowed (eSSU2SessionStateSessionCreatedSent, true));
}

void TestPayloadBlockValidator ()
{
	using namespace i2p::transport;

	const uint8_t dateTime[] = { eSSU2BlkDateTime, 0, 4, 0, 0, 0, 1 };
	const uint8_t padding[] = { eSSU2BlkPadding, 0, 0 };
	const uint8_t address[] = { eSSU2BlkAddress, 0, 6, 0x1F, 0x90, 8, 8, 8, 8 };
	const uint8_t i2np[] = { eSSU2BlkI2NPMessage, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	const uint8_t relayTagRequest[] = { eSSU2BlkRelayTagRequest, 0, 0 };
	const uint8_t newToken[] = { eSSU2BlkNewToken, 0, 12, 0, 0, 0, 1, 1, 2, 3, 4, 5, 6, 7, 8 };
	const uint8_t routerInfo[] = { eSSU2BlkRouterInfo, 0, 2, 0, SSU2_ROUTER_INFO_FRAG_SINGLE };
	const uint8_t options[] = { eSSU2BlkOptions, 0, 0 };
	const uint8_t termination[] = { eSSU2BlkTermination, 0, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, dateTime, sizeof (dateTime)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, padding, sizeof (padding)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, address, sizeof (address)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, i2np, sizeof (i2np)));

	assert (
		ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionRequestReceived, relayTagRequest, sizeof (relayTagRequest)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionRequestReceived, termination, sizeof (termination)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionRequestReceived, i2np, sizeof (i2np)));

	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedReceived, address, sizeof (address)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedReceived, newToken, sizeof (newToken)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedReceived, i2np, sizeof (i2np)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedReceived, termination, sizeof (termination)));

	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenReceived, address, sizeof (address)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenReceived, termination, sizeof (termination)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenReceived, i2np, sizeof (i2np)));

	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedSent, routerInfo, sizeof (routerInfo)));
	assert (ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedSent, options, sizeof (options)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateSessionCreatedSent, i2np, sizeof (i2np)));

	// Truncated framing, content after padding and non-4-byte DateTime.
	const uint8_t truncated[] = { eSSU2BlkPadding, 0 };
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, truncated, sizeof (truncated)));
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, nullptr, sizeof (dateTime)));
	const uint8_t badDateTime[] = { eSSU2BlkDateTime, 0, 3, 0, 0, 0 };
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, badDateTime, sizeof (badDateTime)));
	const uint8_t afterPadding[] = { eSSU2BlkPadding, 0, 0, eSSU2BlkPadding, 0, 0 };
	assert (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenRequestReceived, afterPadding, sizeof (afterPadding)));
}

void TestOutOfSessionVersionAndRouterInfoFrag ()
{
	using namespace i2p::transport;

	// PeerTest and HolePunch send version 2 but accept 2..4 on receive, so
	// a peer that already negotiated a post-quantum version is not
	// rejected.
	assert (!IsSSU2OutOfSessionVersionAccepted (1));
	for (uint8_t version = 2; version <= 4; ++version) assert (IsSSU2OutOfSessionVersionAccepted (version));
	assert (!IsSSU2OutOfSessionVersionAccepted (5));
	assert (SSU2_HOLE_PUNCH_VERSION == 2);

	// A single unfragmented RouterInfo is the only accepted frag byte. The
	// SSU2 field is `index << 4 | count`, so 0x00, 0x11 and 0x12 are
	// fragments and must be rejected in the SessionConfirmed leading block
	// and in a data-phase RouterInfo block alike.
	assert (IsSSU2RouterInfoFragmentAcceptable (0x01));
	assert (!IsSSU2RouterInfoFragmentAcceptable (0x00));
	assert (!IsSSU2RouterInfoFragmentAcceptable (0x11));
	assert (!IsSSU2RouterInfoFragmentAcceptable (0x12));
	assert (SSU2_ROUTER_INFO_FRAG_SINGLE == 0x01);

	// Periodic DateTime is based on Java PacketBuilder2's 256-packet mask.
	assert (!ShouldSendSSU2DateTime (254));
	assert (ShouldSendSSU2DateTime (255));
	assert (!ShouldSendSSU2DateTime (256));
	assert (ShouldSendSSU2DateTime (511));
}

void TestPeerTestEndpointValidation ()
{
	using endpoint = boost::asio::ip::udp::endpoint;

	assert (i2p::transport::SSU2_HOLE_PUNCH_VERSION == 2);

	using boost::asio::ip::make_address;
	using i2p::transport::AreSSU2AddressesClose;
	const auto v4 = make_address ("192.0.2.1");
	const auto v6 = make_address ("2001:db8:1::1");
	assert (AreSSU2AddressesClose (v4, make_address ("192.0.255.254")));
	assert (!AreSSU2AddressesClose (v4, make_address ("192.1.0.1")));
	assert (AreSSU2AddressesClose (v6, make_address ("2001:db8:ffff::1")));
	assert (!AreSSU2AddressesClose (v6, make_address ("2001:db9::1")));
	assert (!AreSSU2AddressesClose (v6, v4));
	assert (!AreSSU2AddressesClose (make_address ("0.0.0.0"), make_address ("0.0.1.1")));
	assert (!AreSSU2AddressesClose (make_address ("::1"), make_address ("::")));

	// Public address, plausible SSU2 port.
	assert (i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("8.8.8.8"), 9151)));
	assert (i2p::transport::IsValidPeerTestEndpoint (
		endpoint (boost::asio::ip::make_address ("2001:4860:4860::8888"), 9151)));
	// Ports in Java's SSU2 random range are acceptable even when they are
	// on the local port-selection blacklist (Java isValidPort() first
	// clause).
	assert (i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("8.8.8.8"), 20000)));

	// Privileged, zero and conventional reserved ports.
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("8.8.8.8"), 80)));
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("8.8.8.8"), 0)));
	assert (!i2p::transport::IsValidPeerTestEndpoint (
		endpoint (boost::asio::ip::make_address ("8.8.8.8"), 9150))); // Tor browser
	assert (!i2p::transport::IsValidPeerTestEndpoint (
		endpoint (boost::asio::ip::make_address ("8.8.8.8"), 7655))); // standard I2P port
	assert (
		!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("8.8.8.8"), 9001))); // Tor

	// Unspecified, loopback, RFC1918 and documentation ranges.
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint ()));
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("127.0.0.1"), 9151)));
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("10.1.2.3"), 9151)));
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("192.168.1.1"), 9151)));
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (boost::asio::ip::make_address ("192.0.2.1"), 9151)));

	// Banned sources are rejected.
	const auto banned = boost::asio::ip::make_address ("8.8.4.4");
	i2p::transport::transports.AddBan (banned);
	assert (!i2p::transport::IsValidPeerTestEndpoint (endpoint (banned, 9151)));

	// A PeerTest payload is decrypted with the public introduction key, so
	// the generic I2NP/fragment/path/termination blocks must never be
	// accepted.
	assert (i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkDateTime));
	assert (i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkPeerTest));
	assert (i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkAddress));
	assert (i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkPadding));
	assert (!i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkI2NPMessage));
	assert (!i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkFirstFragment));
	assert (!i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkPathChallenge));
	assert (!i2p::transport::IsPeerTestPayloadBlockAllowed (i2p::transport::eSSU2BlkTermination));
}
} // namespace

int main ()
{
	{
		using i2p::transport::SSU2ByteWindow;
		SSU2ByteWindow window;
		const SSU2ByteWindow::Clock::time_point start { };
		const auto sample = start + std::chrono::milliseconds (100);
		assert (window.Delivered (999, 1000, start) == 16);
		assert (window.Delivered (1, 1000, start) == 17);
		assert (window.Delivered (47000, 1000, sample) == 64);
		assert (window.Delivered (0, 1000, sample) == 64);
		assert (window.Lost (8, 64, 1000, 100, sample) == 48);
		assert (window.Lost (63, 65, 1000, 100, sample) == 48);
		assert (window.Delivered (47999, 1000, sample) == 48);
		assert (window.Delivered (1, 1000, sample) == 49);
		assert (window.Lost (64, 80, 1000, 100, sample + std::chrono::seconds (6)) == 24);
		assert (window.Lost (80, 81, 1000, 0, sample + std::chrono::seconds (7)) == 16);
	}
	i2p::transport::NegotiatedVersions observed;
	observed.Record (false, true, 5, 50);
	observed.Record (true, true, 5, 50);
	observed.Record (true, false, 2, 60);
	observed.Record (true, false, 4, 70);
	assert (observed.Recent (false, true, 949) == 8);
	assert (observed.Recent (true, true, 949) == 0);
	assert (observed.Recent (true, false, 949) == 5);
	assert (!observed.Recent (false, true, 950));
	assert (observed.Recent (true, false, 960) == 4);
	observed.Reset ();
	assert (!observed.Recent (true, false, 960));
	using i2p::transport::SSU2Capacity;
	SSU2Capacity capacity;
	capacity.Configure (20);
	assert (capacity.OfferReconnect (false) && !capacity.OfferReconnect (true));
	static_assert (SSU2Capacity::FreshReconnect (1000999, 1003));
	static_assert (!SSU2Capacity::FreshReconnect (1001000, 1003));
	static_assert (!SSU2Capacity::FreshReconnect (1001000, 999));
	SSU2Capacity::Slot inbound[19], waiting;
	for (auto & slot : inbound) assert (capacity.Admit (slot, false));
	assert (!capacity.GetUsage ().CanAdmit (false) && capacity.GetUsage ().CanAdmit (true));
	assert (!capacity.OfferReconnect (false));
	assert (!capacity.Admit (waiting, false));
	{
		SSU2Capacity::Slot pending;
		assert (capacity.Admit (pending, true));
		assert (!capacity.GetUsage ().CanAdmit (true));
		assert (capacity.Admit (pending, false));
		assert (!capacity.Admit (waiting, true));
	}
	assert (capacity.Admit (waiting, true));
	using i2p::util::HybridStatus;
	static_assert (HybridStatus (4, true, true, 4, true, false, 1318, true, 16) == '+');
	static_assert (HybridStatus (4, true, true, 4, true, true, 1318, true, 0) == 'M');
	static_assert (HybridStatus (4, true, false, 4, true, false, 1500, true, 0) == 'P');
	static_assert (HybridStatus (3, true, true, 2, false, false, 0, true, 0) == 'D');
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (keys.GetPublic ());

	i2p::transport::SSU2CloseTestAccess::CheckSignatureDomains ();
	i2p::transport::SSU2CloseTestAccess::CheckMTUClamp ();
	i2p::transport::SSU2CloseTestAccess::CheckTimeOffset ();
	i2p::transport::SSU2CloseTestAccess::CheckConnectRetirement (keys.GetPublic ());
	i2p::transport::SSU2CloseTestAccess::CheckSessionOwnership (keys.GetPublic ());
	i2p::transport::SSU2CloseTestAccess::CheckAckBlock ();
	i2p::transport::SSU2CloseTestAccess::CheckTokenRequestRetransmit ();
	i2p::transport::SSU2CloseTestAccess::Exercise (keys.GetPublic ());
	i2p::transport::SSU2CloseTestAccess::CheckDataPackets (keys.GetPublic ());
	TestDualFamilyAddressSplit (keys);
	TestUnpublishedAddressWithoutEndpointIsNotReachable ();
	TestShouldSendToken (keys);
	TestPQPublicationUsesPerFamilyMTU (keys);
	TestPathMtu ();
	TestStatePayloadBlockMatrix ();
	TestPayloadBlockValidator ();
	TestOutOfSessionVersionAndRouterInfoFrag ();
	TestPeerTestEndpointValidation ();
	// Runs last because it installs a temporary router signer/identity in the
	// process-wide RouterContext and removes them again.
	i2p::transport::SSU2CloseTestAccess::CheckDelegatedSignatureLength ();
	return 0;
}

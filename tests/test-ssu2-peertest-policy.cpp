/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test ssu2 peertest policy.
 *
 * Checks the pure PeerTest policy helpers: the per-source msg 1/2 rate
 * limit,
 * the Bob nonce-table cap that never evicts live state, the msg 4
 * target
 * validation, the msg 5/7 external-address rule, nonzero first-wins
 * relay
 * tags, the ACK-0 predicate and the accepted out-of-session versions.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <boost/asio/ip/address.hpp>

#include "I2PEndian.h"
#include "Identity.h"
#include "RouterContext.h"
#include "SSU2.h"
#include "SSU2OutOfSession.h"
#include "SSU2Session.h"

namespace i2p
{
struct RouterPersistenceTestAccess
{
	static void InstallIdentity (const data::PrivateKeys & keys) { context.m_Keys = keys; }
};

namespace transport
{
struct SSU2PeerTestTestAccess
{
	struct Capture final : DatagramTransport
	{
		bool Start (std::span<const DatagramAddress>, Receiver, Sent) override { return false; }
		bool Send (const DatagramAddress &, Bytes packet) override
		{
			last.assign (packet.begin (), packet.end ());
			++sent;
			return true;
		}
		uint16_t Port (bool) const noexcept override { return 12345; }
		void Stop () override {}
		std::vector<uint8_t> last;
		unsigned sent = 0;
	};

	static std::shared_ptr<SSU2Session> MakeEstablished (SSU2Server & server,
		const std::shared_ptr<const data::IdentityEx> & identity, const boost::asio::ip::udp::endpoint & ep,
		uint64_t connId)
	{
		auto session = std::make_shared<SSU2Session> (server);
		auto address = std::make_shared<data::RouterInfo::Address> ();
		address->transportStyle = data::RouterInfo::eTransportSSU2;
		address->caps = static_cast<uint8_t> (data::RouterInfo::AddressCaps::eSSUTesting
			| (ep.address ().is_v4 () ? data::RouterInfo::AddressCaps::eV4 : data::RouterInfo::AddressCaps::eV6));
		address->port = ep.port ();
		address->i.Fill (7);
		address->s.Fill (8);
		session->SetAddress (address);
		session->SetRemoteEndpoint (ep);
		session->SetRemoteIdentity (identity);
		session->SetSourceConnID (connId);
		session->SetDestConnID (connId ^ 0x55AA);
		std::fill (session->m_KeyDataSend, session->m_KeyDataSend + sizeof (session->m_KeyDataSend), 0x33);
		std::fill (session->m_KeyDataReceive, session->m_KeyDataReceive + sizeof (session->m_KeyDataReceive), 0x44);
		session->SetState (eSSU2SessionStateEstablished);
		session->m_RemoteVersion = MAKE_VERSION_NUMBER (0, 9, 62);
		session->m_RemotePeerTestTransports = ep.address ().is_v4 () ? data::RouterInfo::eSSU2V4
																	 : data::RouterInfo::eSSU2V6;
		return session;
	}

	static void HandlePeerTest (SSU2Session & session, const std::vector<uint8_t> & block)
	{
		session.HandlePeerTest (block.data (), block.size ());
	}
	static bool HasScheduledPeerTestResend (SSU2PeerTestSession & session)
	{
		// A default-constructed Asio steady_timer has epoch expiry; only
		// expires_after()/expires_at() moves it into the future.
		return session.m_PeerTestResendTimer.expiry () != std::chrono::steady_clock::time_point {};
	}
	static bool HasScheduledHolePunchResend (SSU2HolePunchSession & session)
	{
		return session.m_HolePunchResendTimer.expiry () != std::chrono::steady_clock::time_point {};
	}
	static size_t PeerTestCount (SSU2Server & server) { return server.m_PeerTests.size (); }
	static bool HasPeerTest (SSU2Server & server, uint32_t nonce) { return server.m_PeerTests.contains (nonce); }
	static uint32_t SendPacketCount (SSU2Session & session) { return session.m_SendPacketNum; }
	static size_t SentPacketCount (SSU2Session & session) { return session.m_SentPackets.size (); }
	static uint8_t FirstSentPeerTestByte (SSU2Session & session, size_t offset)
	{
		if (session.m_SentPackets.empty ()) return 0xFF;
		const auto & payload = session.m_SentPackets.begin ()->second->payload;
		if (payload[0] != eSSU2BlkPeerTest) return 0xFE;
		return payload[offset];
	}
};
} // namespace transport
} // namespace i2p

namespace
{
using namespace i2p::transport;

void TestPeerTestRateLimit ()
{
	assert (SSU2_PEER_TEST_RATE_LIMIT == 12);
	assert (SSU2_PEER_TEST_RATE_WINDOW == 600);

	// Java admits 12 PeerTest msgs 1/2 per source prefix and 10 minutes.
	SSU2PeerTestRateState state;
	const uint64_t start = 1000000;
	for (unsigned int i = 0; i < SSU2_PEER_TEST_RATE_LIMIT; ++i) assert (AllowSSU2PeerTestMessage (state, start));
	assert (state.count == SSU2_PEER_TEST_RATE_LIMIT);
	assert (!AllowSSU2PeerTestMessage (state, start));
	// The window is still open one second before it expires.
	assert (!AllowSSU2PeerTestMessage (state, start + SSU2_PEER_TEST_RATE_WINDOW - 1));
	// The first message at/after the window boundary opens a fresh window.
	assert (AllowSSU2PeerTestMessage (state, start + SSU2_PEER_TEST_RATE_WINDOW));
	assert (state.count == 1);
	assert (state.windowStarted == start + SSU2_PEER_TEST_RATE_WINDOW);

	// A backwards clock jump restarts the window instead of blocking the
	// source until the wall clock catches up again.
	SSU2PeerTestRateState jumped;
	for (unsigned int i = 0; i < SSU2_PEER_TEST_RATE_LIMIT; ++i) assert (AllowSSU2PeerTestMessage (jumped, start));
	assert (!AllowSSU2PeerTestMessage (jumped, start));
	assert (AllowSSU2PeerTestMessage (jumped, start - 10));
	assert (jumped.count == 1);

	// An explicit limit/window pair is honoured (used by future tuning).
	SSU2PeerTestRateState custom;
	assert (AllowSSU2PeerTestMessage (custom, 1000, 1, 10));
	assert (custom.windowStarted == 1000);
	assert (!AllowSSU2PeerTestMessage (custom, 1005, 1, 10));
	assert (AllowSSU2PeerTestMessage (custom, 1010, 1, 10));
}

void TestPeerTestRateKey ()
{
	const auto v4a = boost::asio::ip::make_address ("1.2.3.4");
	const auto v4b = boost::asio::ip::make_address ("1.2.3.5");
	assert (GetSSU2PeerTestRateKey (v4a) == v4a);
	assert (GetSSU2PeerTestRateKey (v4a) != GetSSU2PeerTestRateKey (v4b));

	// IPv6 is keyed on the /64 prefix, so rotating the interface
	// identifier
	// inside one prefix cannot reset the limiter.
	const auto v6a = boost::asio::ip::make_address ("2001:db8:1:2::1");
	const auto v6b = boost::asio::ip::make_address ("2001:db8:1:2:ffff:ffff:ffff:ffff");
	const auto v6c = boost::asio::ip::make_address ("2001:db8:1:3::1");
	assert (GetSSU2PeerTestRateKey (v6a) == GetSSU2PeerTestRateKey (v6b));
	assert (GetSSU2PeerTestRateKey (v6a) != GetSSU2PeerTestRateKey (v6c));
	assert (GetSSU2PeerTestRateKey (v6a).is_v6 ());
	assert (GetSSU2PeerTestRateKey (v4a).is_v4 ());
}

void TestBobNonceTableCap ()
{
	// Bob must reject at the cap and never evict another test's live
	// state.
	assert (!IsSSU2PeerTestTableFull (0, 64));
	assert (!IsSSU2PeerTestTableFull (63, 64));
	assert (IsSSU2PeerTestTableFull (64, 64));
	assert (IsSSU2PeerTestTableFull (65, 64));

	// The admission result order used by the msg 1 handler: a duplicate is
	// reported without touching the table, a full table is a limit error.
	assert (static_cast<uint8_t> (SSU2PeerTestAdmission::Accepted) == 0);
	assert (SSU2PeerTestAdmission::Duplicate != SSU2PeerTestAdmission::LimitExceeded);
}

void TestMsg4TargetValidation ()
{
	// The Charlie endpoint from msg 4 must be routable, supported by this
	// router and not operator-blocked before msg 6 is opened.
	assert (AllowSSU2PeerTestTarget (true, true, false));
	assert (!AllowSSU2PeerTestTarget (false, true, false)); // invalid endpoint
	assert (!AllowSSU2PeerTestTarget (true, false, false)); // unsupported family
	assert (!AllowSSU2PeerTestTarget (true, true, true)); // operator-blocked
	assert (!AllowSSU2PeerTestTarget (false, false, false));
}

void TestExternalAddressRule ()
{
	// Java never publishes an address from msg 5, and msg 7 only counts
	// when
	// it comes from the Charlie learned in msg 4.
	assert (!AllowPeerTestExternalAddressUpdate (5, false));
	assert (!AllowPeerTestExternalAddressUpdate (5, true));
	assert (!AllowPeerTestExternalAddressUpdate (6, true));
	assert (!AllowPeerTestExternalAddressUpdate (7, false));
	assert (AllowPeerTestExternalAddressUpdate (7, true));
	// Messages outside the 5..7 range never update the address.
	assert (!AllowPeerTestExternalAddressUpdate (4, true));
	assert (!AllowPeerTestExternalAddressUpdate (8, true));
}

void TestRelayTagMinting ()
{
	// Zero means "no tag", so zero draws are skipped up to the attempt
	// bound.
	uint32_t draws[] = { 0, 0, 0x1234 };
	size_t index = 0;
	assert (MintSSU2RelayTag ([&] () { return draws[index++]; }) == 0x1234);
	assert (index == 3);

	uint32_t zeros[] = { 0, 0, 0, 0, 0x55 };
	index = 0;
	assert (MintSSU2RelayTag ([&] () { return zeros[index++]; }) == 0);
	assert (index == 4); // the attempt bound is respected

	index = 0;
	assert (MintSSU2RelayTag ([&] () { return 0xABCD; }) == 0xABCD);
	assert (index == 0); // returned on the first draw

	// First tag wins: a later block never replaces a published tag.
	assert (AcceptSSU2RelayTag (0, 7));
	assert (!AcceptSSU2RelayTag (7, 8));
	assert (!AcceptSSU2RelayTag (0, 0));
	assert (!AcceptSSU2RelayTag (7, 7));
}

void TestAckZeroPredicate ()
{
	// Only an ACK that counts back to packet 0 confirms SessionConfirmed.
	assert (IsSSU2AckCoveringPacketZero (0, 0));
	assert (IsSSU2AckCoveringPacketZero (1, 1));
	assert (IsSSU2AckCoveringPacketZero (3, 3));
	assert (!IsSSU2AckCoveringPacketZero (3, 2));
	assert (!IsSSU2AckCoveringPacketZero (3, 0));
	assert (!IsSSU2AckCoveringPacketZero (300, 255)); // acnt is one byte on the wire
}

void TestOutOfSessionVersion ()
{
	// PeerTest/HolePunch always send 2 but accept 2..4 so a PQ peer is not
	// rejected for advertising its negotiated version.
	assert (!IsSSU2OutOfSessionVersionAccepted (0));
	assert (!IsSSU2OutOfSessionVersionAccepted (1));
	assert (IsSSU2OutOfSessionVersionAccepted (2));
	assert (IsSSU2OutOfSessionVersionAccepted (3));
	assert (IsSSU2OutOfSessionVersionAccepted (4));
	assert (!IsSSU2OutOfSessionVersionAccepted (5));
	assert (!IsSSU2OutOfSessionVersionAccepted (255));
}

std::vector<uint8_t> MakePeerTest1Fields (uint32_t nonce, uint64_t timestamp, uint8_t asz = 6)
{
	std::vector<uint8_t> fields (10 + asz);
	fields[0] = 2;
	htobe32buf (fields.data () + 1, nonce);
	htobe32buf (fields.data () + 5, static_cast<uint32_t> (timestamp));
	fields[9] = asz;
	htobe16buf (fields.data () + 10, 12345);
	if (asz == 6)
	{
		fields[12] = 8;
		fields[13] = 8;
		fields[14] = 8;
		fields[15] = 8;
	}
	else
	{
		fields[12] = 0x20;
		fields[13] = 0x01;
		fields[14] = 0x0d;
		fields[15] = 0xb8;
		fields[27] = 1;
	}
	return fields;
}

std::vector<uint8_t> SignPeerTest1 (const i2p::data::PrivateKeys & keys,
	const std::array<uint8_t, 16> & prologue, const i2p::data::IdentHash & bob,
	const std::vector<uint8_t> & fields)
{
	const auto identity = keys.GetPublic ();
	assert (identity);
	std::vector<uint8_t> body (prologue.begin (), prologue.end ());
	body.insert (body.end (), bob.data (), bob.data () + bob.len);
	body.insert (body.end (), fields.begin (), fields.end ());
	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	assert (keys.Sign (body.data (), static_cast<int> (body.size ()), signature.data ()));
	std::vector<uint8_t> signedData = fields;
	signedData.insert (signedData.end (), signature.begin (), signature.end ());
	return signedData;
}

std::vector<uint8_t> MakePeerTest1Block (const std::vector<uint8_t> & signedData)
{
	std::vector<uint8_t> block { 1, 0, 0 };
	block.insert (block.end (), signedData.begin (), signedData.end ());
	return block;
}

void TestPeerTestMsg1Verification ()
{
	const auto aliceKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto alice = aliceKeys.GetPublic ();
	assert (alice);
	i2p::data::IdentHash bob;
	bob.Fill (0x42);
	i2p::data::IdentHash otherBob;
	otherBob.Fill (0x43);
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	const auto fields = MakePeerTest1Fields (0x12345678, now);
	std::array<uint8_t, 16> prologue {};
	memcpy (prologue.data (), "PeerTestValidate", prologue.size ());
	const auto valid = SignPeerTest1 (aliceKeys, prologue, bob, fields);
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, valid, now) == eSSU2PeerTestCodeAccept);

	// Only message 1 may use this signed transcript.
	assert (VerifySSU2PeerTestMsg1 (2, alice, bob, valid, now) == eSSU2PeerTestCodeBobSignatureFailure);
	// A missing Alice identity is reported separately, matching Java's
	// missing local RI rejection.
	assert (VerifySSU2PeerTestMsg1 (1, nullptr, bob, valid, now) == eSSU2PeerTestCodeBobReasonUnspecified);

	auto invalidSignature = valid;
	invalidSignature.back () ^= 1;
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, invalidSignature, now)
		== eSSU2PeerTestCodeBobSignatureFailure);

	auto wrongPrologue = prologue;
	wrongPrologue[0] = 'X';
	const auto wrongPrologueData = SignPeerTest1 (aliceKeys, wrongPrologue, bob, fields);
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, wrongPrologueData, now)
		== eSSU2PeerTestCodeBobSignatureFailure);

	const auto wrongBobData = SignPeerTest1 (aliceKeys, prologue, otherBob, fields);
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, wrongBobData, now)
		== eSSU2PeerTestCodeBobSignatureFailure);
	assert (VerifySSU2PeerTestMsg1 (1, alice, otherBob, wrongBobData, now) == eSSU2PeerTestCodeAccept);

	auto truncated = valid;
	truncated.pop_back ();
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, truncated, now) == eSSU2PeerTestCodeBobSignatureFailure);
	truncated.resize (9);
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, truncated, now) == eSSU2PeerTestCodeBobSignatureFailure);

	const auto staleFields = MakePeerTest1Fields (0x12345678, now - 121);
	const auto stale = SignPeerTest1 (aliceKeys, prologue, bob, staleFields);
	assert (VerifySSU2PeerTestMsg1 (1, alice, bob, stale, now) == eSSU2PeerTestCodeBobSignatureFailure);
}

void TestPeerTestStateExpiry ()
{
	SSU2Server server;
	auto session = std::make_shared<SSU2Session> (server);
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	const uint32_t fresh = 0x1111;
	const uint32_t stale = 0x2222;
	assert (server.AddPeerTest (fresh, session, now) == SSU2PeerTestAdmission::Accepted);
	assert (server.GetPeerTest (fresh) == session);
	assert (!server.GetPeerTest (fresh)); // single use after retrieval
	assert (server.AddPeerTest (stale, session, now - SSU2_PEER_TEST_EXPIRATION_TIMEOUT - 1)
		== SSU2PeerTestAdmission::Accepted);
	assert (!server.GetPeerTest (stale));
	const uint32_t requestedFresh = 0x3333;
	const uint32_t requestedStale = 0x4444;
	auto peerTest = std::make_shared<SSU2PeerTestSession> (server, 1, 2);
	assert (server.AddRequestedPeerTest (requestedFresh, peerTest, now));
	assert (server.GetRequestedPeerTest (requestedFresh) == peerTest);
	assert (server.AddRequestedPeerTest (
		requestedStale, peerTest, now - SSU2_PEER_TEST_EXPIRATION_TIMEOUT - 1));
	assert (!server.GetRequestedPeerTest (requestedStale));
}

void TestOutOfSessionBlockBuildFailure ()
{
	const boost::asio::ip::udp::endpoint remote (boost::asio::ip::make_address ("8.8.8.8"), 12345);
	auto addr = std::make_shared<i2p::data::RouterInfo::Address> ();
	addr->transportStyle = i2p::data::RouterInfo::eTransportSSU2;
	addr->caps = static_cast<uint8_t> (
		i2p::data::RouterInfo::AddressCaps::eSSUTesting | i2p::data::RouterInfo::AddressCaps::eV4);
	addr->port = remote.port ();
	addr->i.Fill (7);
	addr->s.Fill (8);
	std::vector<uint8_t> oversized (2000, 0);

	{
		SSU2Server server;
		auto wire = std::make_shared<SSU2PeerTestTestAccess::Capture> ();
		server.SetNetworkTransport (wire);
		auto session = std::make_shared<SSU2PeerTestSession> (server, 1, 2);
		session->SetRemoteEndpoint (remote);
		session->SendPeerTest (5, oversized.data (), oversized.size (), addr);
		assert (wire->sent == 0);
		assert (!SSU2PeerTestTestAccess::HasScheduledPeerTestResend (*session));
	}
	{
		SSU2Server server;
		auto wire = std::make_shared<SSU2PeerTestTestAccess::Capture> ();
		server.SetNetworkTransport (wire);
		auto session = std::make_shared<SSU2HolePunchSession> (server, 0x12345678, remote, addr);
		session->SendHolePunch (oversized.data (), oversized.size ());
		assert (wire->sent == 0);
		assert (!SSU2PeerTestTestAccess::HasScheduledHolePunchResend (*session));
	}
}

void TestPeerTestMsg1HandlerOrdering ()
{
	const auto bobKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPersistenceTestAccess::InstallIdentity (bobKeys);
	const auto bobHash = bobKeys.GetPublic ()->GetIdentHash ();
	const auto aliceKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto charlieKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const boost::asio::ip::udp::endpoint aliceEndpoint (boost::asio::ip::make_address ("8.8.8.8"), 12345);
	const boost::asio::ip::udp::endpoint charlieEndpoint (boost::asio::ip::make_address ("9.9.9.9"), 12345);
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	const uint32_t nonce = 0x10203040;
	const auto fields = MakePeerTest1Fields (nonce, now);
	std::array<uint8_t, 16> prologue {};
	memcpy (prologue.data (), "PeerTestValidate", prologue.size ());

	auto checkRejected = [&] (const std::vector<uint8_t> & signedData, uint8_t expectedCode)
	{
		SSU2Server server;
		server.SetNetworkTransport (std::make_shared<SSU2PeerTestTestAccess::Capture> ());
		auto charlie = SSU2PeerTestTestAccess::MakeEstablished (server, charlieKeys.GetPublic (), charlieEndpoint, 1001);
		assert (server.AddSession (charlie));
		auto alice = SSU2PeerTestTestAccess::MakeEstablished (server, aliceKeys.GetPublic (), aliceEndpoint, 2001);
		SSU2PeerTestTestAccess::HandlePeerTest (*alice, MakePeerTest1Block (signedData));
		// Rejection must happen before Charlie selection or forwarding.
		assert (SSU2PeerTestTestAccess::PeerTestCount (server) == 0);
		assert (SSU2PeerTestTestAccess::SendPacketCount (*charlie) == 0);
		assert (SSU2PeerTestTestAccess::SentPacketCount (*charlie) == 0);
		assert (SSU2PeerTestTestAccess::SentPacketCount (*alice) == 1);
		assert (SSU2PeerTestTestAccess::FirstSentPeerTestByte (*alice, 3) == 4);
		assert (SSU2PeerTestTestAccess::FirstSentPeerTestByte (*alice, 4) == expectedCode);
	};

	const auto valid = SignPeerTest1 (aliceKeys, prologue, bobHash, fields);
	auto invalidSignature = valid;
	invalidSignature.back () ^= 1;
	checkRejected (invalidSignature, eSSU2PeerTestCodeBobSignatureFailure);

	auto wrongPrologue = prologue;
	wrongPrologue[0] = 'X';
	checkRejected (SignPeerTest1 (aliceKeys, wrongPrologue, bobHash, fields), eSSU2PeerTestCodeBobSignatureFailure);

	i2p::data::IdentHash otherBob;
	otherBob.Fill (0x55);
	checkRejected (SignPeerTest1 (aliceKeys, prologue, otherBob, fields), eSSU2PeerTestCodeBobSignatureFailure);

	auto truncated = valid;
	truncated.pop_back ();
	checkRejected (truncated, eSSU2PeerTestCodeBobSignatureFailure);

	// Missing authenticated identity rejects before any state or forward.
	{
		SSU2Server server;
		server.SetNetworkTransport (std::make_shared<SSU2PeerTestTestAccess::Capture> ());
		auto charlie = SSU2PeerTestTestAccess::MakeEstablished (server, charlieKeys.GetPublic (), charlieEndpoint, 1001);
		assert (server.AddSession (charlie));
		auto alice = SSU2PeerTestTestAccess::MakeEstablished (server, nullptr, aliceEndpoint, 2001);
		SSU2PeerTestTestAccess::HandlePeerTest (*alice, MakePeerTest1Block (valid));
		assert (SSU2PeerTestTestAccess::PeerTestCount (server) == 0);
		assert (SSU2PeerTestTestAccess::SendPacketCount (*charlie) == 0);
		assert (SSU2PeerTestTestAccess::SentPacketCount (*charlie) == 0);
		assert (SSU2PeerTestTestAccess::SentPacketCount (*alice) == 0);
	}

	// A valid signature selects Charlie, records Bob-side state and
	// forwards message 2.
	{
		SSU2Server server;
		server.SetNetworkTransport (std::make_shared<SSU2PeerTestTestAccess::Capture> ());
		auto charlie = SSU2PeerTestTestAccess::MakeEstablished (server, charlieKeys.GetPublic (), charlieEndpoint, 1001);
		assert (server.AddSession (charlie));
		auto alice = SSU2PeerTestTestAccess::MakeEstablished (server, aliceKeys.GetPublic (), aliceEndpoint, 2001);
		SSU2PeerTestTestAccess::HandlePeerTest (*alice, MakePeerTest1Block (valid));
		assert (SSU2PeerTestTestAccess::PeerTestCount (server) == 1);
		assert (SSU2PeerTestTestAccess::HasPeerTest (server, nonce));
		assert (SSU2PeerTestTestAccess::SentPacketCount (*alice) == 0);
		assert (SSU2PeerTestTestAccess::SentPacketCount (*charlie) == 1);
		assert (SSU2PeerTestTestAccess::FirstSentPeerTestByte (*charlie, 3) == 2);
		assert (SSU2PeerTestTestAccess::FirstSentPeerTestByte (*charlie, 4) == eSSU2PeerTestCodeAccept);
	}
}
} // namespace

int main ()
{
	TestPeerTestRateLimit ();
	TestPeerTestRateKey ();
	TestBobNonceTableCap ();
	TestMsg4TargetValidation ();
	TestExternalAddressRule ();
	TestRelayTagMinting ();
	TestAckZeroPredicate ();
	TestOutOfSessionVersion ();
	TestPeerTestMsg1Verification ();
	TestPeerTestStateExpiry ();
	TestOutOfSessionBlockBuildFailure ();
	TestPeerTestMsg1HandlerOrdering ();
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test ntcp2 handshake bounds.
 *
 * Bounds NTCP2 handshake payloads across version-dependent padding and
 * replay caches, checking SessionConfirmed block legality, size limits
 * and separation of inbound/outbound replay state.
 *
 */

#include <cassert>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "I2PEndian.h"
#include "I2NPProtocol.h"
#include "Identity.h"
#include "Log.h"
#include "NTCP2.h"
#include "Timestamp.h"

namespace i2p::transport
{
// Isolate the service-thread registry from global transport callbacks.
struct NTCP2AdmissionTestAccess
{
	static void ProcessFrame (NTCP2Session & session, const uint8_t * frame, size_t len)
	{
		session.ProcessNextFrame (frame, len);
	}

	static void CheckServerLifetime ()
	{
		NTCP2Server server;
		auto pending = std::make_shared<NTCP2Session> (server);
		unsigned drops = 0;
		std::list<std::shared_ptr<I2NPMessage>> queued { NewI2NPShortMessage () };
		queued.front ()->onDrop = [&] { ++drops; };
		pending->SendI2NPMessages (queued);
		assert (queued.empty () && pending->m_IntermediateQueue.size () == 1);
		auto timer = server.ScheduleConnectDeadline (pending);
		const auto connecting = pending->m_EstablishGeneration.load ();
		timer->cancel ();
		pending->ScheduleEstablishDeadline ();
		pending->HandleEstablishDeadline ({ }, connecting);
		assert (!pending->IsTerminated ());

		// Hold both acceptor objects without opening a network listener.
		// Stop must release them and retire externally held sessions even
		// when startup never reached the socket service.
		using Acceptor = boost::asio::ip::tcp::acceptor;
		server.m_NTCP2Acceptor = std::make_unique<Acceptor> (server.GetService ());
		server.m_NTCP2V6Acceptor = std::make_unique<Acceptor> (server.GetService ());
		const auto address = boost::asio::ip::make_address ("192.0.2.2");
		pending->SetRemoteEndpoint ({ address, 12345 });
		assert (server.m_PendingIncomingSessions.emplace (address, pending).second);
		unsigned calls = 0;
		auto observe = [&calls] (const boost::system::error_code &) { ++calls; };
		const auto stale = server.BindServerWait (observe);
		stale (boost::asio::error::operation_aborted);
		assert (!calls);
		stale ({ });
		assert (calls == 1);
		server.Stop ();
		assert (!server.m_NTCP2Acceptor && !server.m_NTCP2V6Acceptor);
		assert (server.m_PendingIncomingSessions.empty () && pending->IsTerminated ());
		server.HandleConnect ({ }, pending, timer);
		assert (drops == 1 && pending->m_IntermediateQueue.empty ());
		queued.push_back (NewI2NPShortMessage ());
		pending->SendI2NPMessages (queued);
		assert (queued.empty () && pending->m_IntermediateQueue.empty ());
		stale ({ });
		assert (calls == 1);
		server.BindServerWait (observe) ({ });
		assert (calls == 2);
	}

	static void Check ()
	{
		NTCP2Server server;
		assert (server.GetSessionUsage ().limit == 1024);
		server.SetSessionLimit (-1);
		assert (server.GetSessionUsage ().limit == 1);
		server.SetSessionLimit (9000);
		assert (server.GetSessionUsage ().limit == 8192);
		server.SetSessionLimit (20);
		const auto address = boost::asio::ip::make_address ("192.0.2.1");
		auto makeSession = [&server, address] ()
		{
			auto session = std::make_shared<NTCP2Session> (server);
			auto keys = data::PrivateKeys::CreateRandomKeys (
				data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			session->SetRemoteIdentity (keys.GetPublic ());
			session->SetRemoteEndpoint ({ address, 12345 });
			return session;
		};
		std::shared_ptr<NTCP2Session> replaced;
		for (int i = 0; i < 19; ++i)
		{
			auto peer = makeSession ();
			assert (server.m_PendingIncomingSessions.emplace (address, peer).second);
			assert (server.RegisterSession (peer, true, replaced));
			assert (!replaced && server.m_PendingIncomingSessions.empty ());
		}
		auto refused = makeSession ();
		assert (server.m_PendingIncomingSessions.emplace (address, refused).second);
		assert (!server.RegisterSession (refused, true, replaced));
		server.RemoveNTCP2Session (refused);
		assert (server.GetSessionUsage ().occupied == 19);
		auto outbound = makeSession ();
		assert (server.RegisterSession (outbound, false, replaced));
		assert (!server.RegisterSession (refused, false, replaced));
		assert (server.GetSessionUsage ().refused == 2);

		// An outgoing duplicate cannot evict the current identity. An
		// authenticated replacement needs its own live source slot.
		auto successor = std::make_shared<NTCP2Session> (server);
		auto identity = outbound->GetRemoteIdentity ();
		successor->SetRemoteIdentity (identity);
		successor->SetRemoteEndpoint ({ address, 12346 });
		assert (!server.RegisterSession (successor, false, replaced));
		assert (server.m_PendingIncomingSessions.emplace (address, successor).second);
		assert (!server.RegisterSession (refused, true, replaced));
		server.RemoveNTCP2Session (refused);
		assert (server.RegisterSession (successor, true, replaced));
		assert (replaced == outbound);
		std::list<std::shared_ptr<I2NPMessage>> queued { NewI2NPShortMessage (), NewI2NPShortMessage () };
		queued.front ()->SetExpiration (i2p::util::GetMillisecondsSinceEpoch () + 1000);
		queued.back ()->SetExpiration (0);
		unsigned expired = 0;
		queued.back ()->onDrop = [&] { ++expired; };
		outbound->SendI2NPMessages (queued);
		replaced->MoveSendQueue (successor);
		assert (expired == 1 && replaced->m_IntermediateQueue.empty () && successor->m_IntermediateQueue.size () == 1);
		server.RemoveNTCP2Session (outbound);
		assert (server.FindNTCP2Session (identity->GetIdentHash ()) == successor);
		assert (server.GetSessionUsage ().occupied == 20);
		assert (server.GetSessionUsage ().refused == 2);
		assert (server.AdjustIdleSeconds () == 600);
		assert (server.AdjustIdleSeconds () == 540);
		for (int i = 0; i < 10; ++i) server.AdjustIdleSeconds ();
		assert (server.GetSessionUsage ().idleSeconds == 120);
		// Moving into the neutral band breaks the streak. A
		// single low sample cannot raise the timeout either.
		server.SetSessionLimit (28);
		assert (server.AdjustIdleSeconds () == 120);
		server.SetSessionLimit (32);
		assert (server.AdjustIdleSeconds () == 120);
		assert (server.AdjustIdleSeconds () == 150);
		for (int i = 0; i < 20; ++i) server.AdjustIdleSeconds ();
		assert (server.GetSessionUsage ().idleSeconds == 600);
		server.SetSessionLimit (20);
		for (int i = 0; i < 10; ++i) server.AdjustIdleSeconds ();
		assert (server.GetSessionUsage ().idleSeconds == 120);

		// Hold a write in flight so the real timeout path
		// queues its reason without starting a socket write.
		constexpr uint64_t now = 10000;
		for (const auto & item : server.m_NTCP2Sessions) item.second->SetLastActivityTimestamp (now);
		successor->m_IsEstablished = true;
		successor->m_IsSending = true;
		successor->m_IdleJitter = 60;
		successor->SetTerminationTimeout (660);
		successor->SetLastActivityTimestamp (now - 179);
		server.SweepSessions (now);
		assert (successor->m_PendingTerminationReason < 0);
		successor->SetLastActivityTimestamp (now - 180);
		assert (successor->m_FailureDrain.Begin (NTCP2_AEAD_FAILURE_DRAIN_MIN_SIZE));
		server.SweepSessions (now);
		assert (server.GetSessionUsage ().idleExpirations == 0);
		successor->m_FailureDrain.Reset ();
		server.SweepSessions (now);
		assert (successor->m_PendingTerminationReason == eNTCP2IdleTimeout);
		assert (server.GetSessionUsage ().idleExpirations == 1);
		assert (!outbound->m_IdleCloseRequested);
		server.RemoveNTCP2Session (successor);
		assert (server.RegisterSession (refused, false, replaced));
		refused->m_IsSending = true;
		refused->SetLastActivityTimestamp (now - NTCP2_ESTABLISH_TIMEOUT);
		server.SweepSessions (now);
		assert (refused->m_PendingTerminationReason == eNTCP2IdleTimeout);
		assert (server.GetSessionUsage ().idleExpirations == 1);

		auto active = makeSession ();
		active->m_IsEstablished = true;
		active->m_IsSending = true;
		active->SetTerminationTimeout (660);
		active->SetLastActivityTimestamp (1);
		active->UpdateNumReceivedBytes (64);
		assert (!active->ExpireIfIdle (active->GetLastActivityTimestamp () + 119, 120));
		active->SetLastActivityTimestamp (1);
		active->UpdateNumSentBytes (64);
		assert (!active->ExpireIfIdle (active->GetLastActivityTimestamp () + 119, 120));
		assert (active->m_PendingTerminationReason < 0);
		active->SetTerminationTimeout (10);
		assert (!active->ExpireIfIdle (active->GetLastActivityTimestamp () - 10, 600));
		assert (active->ExpireIfIdle (active->GetLastActivityTimestamp () + 10, 600));
		assert (active->m_PendingTerminationReason == eNTCP2IdleTimeout);
		server.Stop ();
		assert (server.GetSessionUsage ().occupied == 0);
		assert (refused->IsTerminated ());
	}
};

struct NTCP2EstablishTestAccess
{
	static uint64_t Arm (NTCP2Session & session)
	{
		session.ScheduleEstablishDeadline ();
		return session.m_EstablishGeneration.load (std::memory_order_relaxed);
	}
	static size_t CancelPendingWait (NTCP2Session & session) { return session.m_EstablishTimer.cancel (); }
	static void Complete (NTCP2Session & session, const boost::system::error_code & error, uint64_t generation)
	{
		session.HandleEstablishDeadline (error, generation);
	}
	static void SetEstablished (NTCP2Session & session, bool established) { session.m_IsEstablished = established; }
	static std::shared_ptr<NTCP2Establisher> HandshakeEstablisher (NTCP2Session & session)
	{
		return session.AcquireHandshake ().establisher;
	}
	static std::shared_ptr<NTCP2Establisher> RestartHandshake (NTCP2Session & session)
	{
		return session.BeginHandshake (true).establisher;
	}
	static void RetireHandshake (NTCP2Session & session) { session.RetireHandshake (); }
	static uint64_t ArmPartialLengthDeadline (NTCP2Session & session)
	{
		session.m_LengthReadOffset = 1;
		const auto generation = session.m_LengthReadGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		session.ScheduleLengthReadDeadline ();
		return generation;
	}
	static void CompletePartialLengthDeadline (
		NTCP2Session & session, const boost::system::error_code & error, uint64_t generation)
	{
		session.HandleLengthReadDeadline (error, generation);
	}
};
}

namespace
{
using Payload = std::vector<uint8_t>;

void AppendBe16 (Payload & out, uint16_t value)
{
	out.push_back (static_cast<uint8_t> (value >> 8));
	out.push_back (static_cast<uint8_t> (value));
}

void AppendBlock (Payload & out, uint8_t type, const Payload & data)
{
	assert (data.size () <= 0xFFFF);
	out.push_back (type);
	AppendBe16 (out, static_cast<uint16_t> (data.size ()));
	out.insert (out.end (), data.begin (), data.end ());
}

bool Validate (const Payload & payload)
{
	size_t ignored = 0;
	return i2p::transport::ValidateNTCP2SessionConfirmedPayload (payload.data (), payload.size (), ignored);
}

void TestAdmissionPrefixes ()
{
	using boost::asio::ip::make_address;
	using i2p::transport::NTCP2AdmissionAddress;
	const auto v4 = make_address ("192.0.2.1");
	assert (NTCP2AdmissionAddress (v4) == v4);
	assert (NTCP2AdmissionAddress (make_address ("::ffff:192.0.2.1")) == v4);
	assert (NTCP2AdmissionAddress (make_address ("192.0.2.2")) != v4);
	const auto first = make_address ("2001:db8:1234:5678::1");
	const auto prefix = NTCP2AdmissionAddress (first);
	assert (prefix == make_address ("2001:db8:1234:5678::"));
	assert (NTCP2AdmissionAddress (make_address ("2001:db8:1234:5678:ffff:ffff:ffff:ffff")) == prefix);
	assert (NTCP2AdmissionAddress (make_address ("2001:db8:1234:5679::1")) != prefix);
	assert (NTCP2AdmissionAddress (prefix) == prefix);
	assert (NTCP2AdmissionAddress (boost::asio::ip::address_v6 (first.to_v6 ().to_bytes (), 7)) == prefix);

	// Yggdrasil mesh peers use the Java 0200::/7 prefix but are keyed by
	// their full /128, so distinct mesh nodes do not share one slot.
	const auto yggFirst = make_address ("0200:1234:5678:9abc::1");
	const auto yggSecond = make_address ("0200:1234:5678:9abc::2");
	assert (NTCP2AdmissionAddress (yggFirst) == yggFirst);
	assert (NTCP2AdmissionAddress (yggSecond) == yggSecond);
	assert (NTCP2AdmissionAddress (yggFirst) != NTCP2AdmissionAddress (yggSecond));
	assert (NTCP2AdmissionAddress (boost::asio::ip::address_v6 (yggFirst.to_v6 ().to_bytes (), 11)) == yggFirst);
	assert (NTCP2AdmissionAddress (make_address ("0300::1")) == make_address ("0300::1"));

	// Rotating every host identifier in one subnet cannot consume the
	// global pending budget. Release from another address in the same
	// prefix must find the same slot, and a later handshake can reuse it.
	std::map<boost::asio::ip::address, int> pending;
	for (size_t i = 0; i < i2p::transport::NTCP2_MAX_PENDING_INCOMING_SESSIONS; ++i)
	{
		auto bytes = first.to_v6 ().to_bytes ();
		bytes[14] = static_cast<uint8_t> (i >> 8);
		bytes[15] = static_cast<uint8_t> (i);
		assert (pending.emplace (NTCP2AdmissionAddress (boost::asio::ip::address_v6 (bytes)), 1).second == (i == 0));
	}
	assert (pending.size () == 1);
	assert (pending.erase (NTCP2AdmissionAddress (make_address ("2001:db8:1234:5678::ffff"))) == 1);
	assert (pending.emplace (NTCP2AdmissionAddress (first), 2).second);
	assert (pending.at (prefix) == 2);
	assert (pending.emplace (NTCP2AdmissionAddress (v4), 3).second);
	assert (!pending.emplace (NTCP2AdmissionAddress (make_address ("::ffff:192.0.2.1")), 4).second);
}

void TestAddressSelection ()
{
	using namespace i2p::data;
	LocalRouterInfo local;
	const uint8_t staticKey[32] = { 0x11 };
	const uint8_t iv[16] = { 0x22 };
	local.AddNTCP2Address (staticKey, iv, 12345, RouterInfo::AddressCaps::eV4 | RouterInfo::AddressCaps::eV6);
	auto v4 = local.SelectAddress (RouterInfo::eNTCP2V4);
	auto v6 = local.SelectAddress (RouterInfo::eNTCP2V6);
	assert (v4 && v6 && v4 != v6);
	assert (v4->IsV4 () && !v4->IsV6 () && v4->host.is_unspecified ());
	assert (v6->IsV6 () && !v6->IsV4 () && v6->host.is_unspecified ());
	assert (local.GetNTCP2V4Address () == v4);
	assert (local.GetNTCP2V6Address () == v6);
	assert (local.GetPublishedNTCP2V4Address () == nullptr);
	assert (local.GetPublishedNTCP2V6Address () == nullptr);
	assert (local.GetYggdrasilAddress () == nullptr);
	// Multi-bit and wrong-protocol masks are rejected rather than guessing.
	assert (local.SelectAddress (RouterInfo::eAllTransports) == nullptr);
	assert (local.SelectAddress (RouterInfo::eSSU2V4) == nullptr);
	// A mapped IPv6 literal is never installed or selected.
	local.AddNTCP2Address (staticKey, iv, boost::asio::ip::make_address ("::ffff:192.0.2.1"), 23456);
	assert (local.GetNTCP2V4Address () == v4);
	assert (local.GetNTCP2V6Address () == v6);
}

void TestEstablishDeadlineLifetime ()
{
	using namespace i2p::transport;
	NTCP2Server server;
	auto session = std::make_shared<NTCP2Session> (server);
	const auto previous = NTCP2EstablishTestAccess::Arm (*session);
	session->Close ();
	const auto current = NTCP2EstablishTestAccess::Arm (*session);
	assert (current != previous);
	// An expiry already queued before cancellation cannot close a reused
	// session; cancellation of the current generation is inert too.
	NTCP2EstablishTestAccess::Complete (*session, { }, previous);
	assert (!session->IsTerminated ());
	NTCP2EstablishTestAccess::Complete (*session, boost::asio::error::operation_aborted, current);
	assert (!session->IsTerminated ());
	// An established session is never closed by a late deadline callback.
	NTCP2EstablishTestAccess::SetEstablished (*session, true);
	NTCP2EstablishTestAccess::Complete (*session, { }, current);
	assert (!session->IsTerminated ());
	NTCP2EstablishTestAccess::SetEstablished (*session, false);
	// Close queued its cancellation without a running executor. It must
	// skip the successor armed above when the executor finally runs.
	server.GetService ().poll ();
	assert (NTCP2EstablishTestAccess::CancelPendingWait (*session) == 1);
	session->Close ();
	std::weak_ptr<NTCP2Session> weak = session;
	session.reset ();
	assert (weak.expired ()); // timer callbacks must not own the session
	if (server.GetService ().stopped ()) server.GetService ().restart ();
	server.GetService ().poll ();
}

void TestHandshakeOwnership ()
{
	using namespace i2p::transport;
	NTCP2Server server;
	auto session = std::make_shared<NTCP2Session> (server);
	auto snapshot = NTCP2EstablishTestAccess::HandshakeEstablisher (*session);
	assert (snapshot);
	NTCP2EstablishTestAccess::RetireHandshake (*session);
	assert (!NTCP2EstablishTestAccess::HandshakeEstablisher (*session));
	// In-flight work keeps its snapshot after retirement.
	assert (snapshot);
	auto successor = NTCP2EstablishTestAccess::RestartHandshake (*session);
	assert (successor && successor != snapshot);
	assert (NTCP2EstablishTestAccess::HandshakeEstablisher (*session) == successor);
	session->Close ();
	assert (!NTCP2EstablishTestAccess::HandshakeEstablisher (*session));
	assert (successor); // retirement does not destroy a retained owner
	server.GetService ().poll ();
}

void TestLengthReadDeadlineLifetime ()
{
	using namespace i2p::transport;
	NTCP2Server server;
	auto session = std::make_shared<NTCP2Session> (server);
	const auto previous = NTCP2EstablishTestAccess::ArmPartialLengthDeadline (*session);
	// A stale generation and an aborted wait stay inert.
	NTCP2EstablishTestAccess::CompletePartialLengthDeadline (*session, { }, previous + 1);
	assert (!session->IsTerminated ());
	NTCP2EstablishTestAccess::CompletePartialLengthDeadline (*session, boost::asio::error::operation_aborted, previous);
	assert (!session->IsTerminated ());
	// A stalled partial length closes an established session through the
	// same reason-14 termination path as a stalled body.
	NTCP2EstablishTestAccess::SetEstablished (*session, true);
	NTCP2EstablishTestAccess::CompletePartialLengthDeadline (*session, { }, previous);
	assert (!session->IsTerminated ());
	if (server.GetService ().stopped ()) server.GetService ().restart ();
	server.GetService ().poll ();
	assert (session->IsTerminated ());
}

const char * LogLevelName (LogLevel level)
{
	switch (level)
	{
	case eLogNone: return "none";
	case eLogCritical: return "critical";
	case eLogError: return "error";
	case eLogWarning: return "warn";
	case eLogInfo: return "info";
	case eLogDebug: return "debug";
	case eNumLogLevels: break;
	}
	return "info";
}

void TestTerminationBlockSizes ()
{
	using namespace i2p::transport;
	auto & logger = i2p::log::Logger ();
	const auto previousLevel = logger.GetLogLevel ();
	logger.SetLogLevel ("debug");
	NTCP2Server server;
	const auto address = boost::asio::ip::make_address ("192.0.2.1");
	auto makeSession = [&server, address] ()
	{
		auto session = std::make_shared<NTCP2Session> (server);
		session->SetRemoteEndpoint ({ address, 12345 });
		return session;
	};
	auto run = [&] (const Payload & frame, const std::string & expectedReason, const std::string & rejectedMessage)
	{
		auto session = makeSession ();
		LogPrint (eLogWarning, "ntcp2-termination-capture-begin");
		const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
		uint64_t cursor = 0;
		for (const auto & record : before)
			if (record.text == "ntcp2-termination-capture-begin") cursor = record.sequence;
		assert (cursor);
		NTCP2AdmissionTestAccess::ProcessFrame (*session, frame.data (), frame.size ());
		assert (session->IsTerminated ());
		bool sawExpected = false;
		for (const auto & record : logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY))
		{
			if (!expectedReason.empty () && record.text.find (expectedReason) != std::string::npos) sawExpected = true;
			assert (record.text.find (rejectedMessage) == std::string::npos);
		}
		assert (expectedReason.empty () || sawExpected);
	};

	// Java NTCP2Payload accepts the first 9 bytes of a Termination block and
	// ignores trailing extension bytes inside the declared block bounds.
	Payload exact (9, 0);
	exact[8] = static_cast<uint8_t> (eNTCP2TerminationReceived);
	Payload exactFrame;
	AppendBlock (exactFrame, eNTCP2BlkTermination, exact);
	run (exactFrame, "NTCP2: Termination. reason=1", "Termination block is too short");

	Payload extended (13, 0);
	extended[8] = static_cast<uint8_t> (eNTCP2RouterShutdown);
	for (size_t i = 9; i < extended.size (); ++i) extended[i] = 0xAA;
	Payload extendedFrame;
	AppendBlock (extendedFrame, eNTCP2BlkTermination, extended);
	run (extendedFrame, "NTCP2: Termination. reason=3", "Termination block is too short");
	run (extendedFrame, "NTCP2: Termination. reason=3", "Unexpected termination block size");

	// A shorter block remains malformed and never decodes a reason byte.
	Payload truncated (8, 0);
	Payload truncatedFrame;
	AppendBlock (truncatedFrame, eNTCP2BlkTermination, truncated);
	run (truncatedFrame, "", "NTCP2: Termination. reason=");
	LogPrint (eLogWarning, "ntcp2-termination-short-check");
	const auto shortRecent = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	bool sawShort = false;
	for (const auto & record : shortRecent)
		if (record.text.find ("NTCP2: Termination block is too short 8") != std::string::npos) sawShort = true;
	assert (sawShort);

	logger.SetLogLevel (LogLevelName (previousLevel));
}
}

int main ()
{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
	{
		// Exercise the exact Asio bridge used by NTCP2 handshake
		// and data framing, including single-use ownership.
		int pair[2];
		assert (!socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, pair));
		i2p::transport::StreamHandle left (pair[0]), right (pair[1]);
		boost::asio::io_context service;
		i2p::transport::NTCP2Stream first (service), second (service);
		assert (first.Attach (left) && left.Get () < 0);
		assert (!first.Attach (right) && right.Get () >= 0);
		assert (second.Attach (right));
		assert (!first.Socket ().is_open () && !second.Socket ().is_open ());
		const std::array<uint8_t, 4> expected { 9, 8, 7, 6 };
		std::array<uint8_t, 4> received { };
		boost::asio::async_write (first, boost::asio::buffer (expected),
			[] (const boost::system::error_code & ec, size_t count) { assert (!ec && count == 4); });
		boost::asio::async_read (second, boost::asio::buffer (received),
			[] (const boost::system::error_code & ec, size_t count) { assert (!ec && count == 4); });
		service.run_for (std::chrono::seconds (2));
		assert (service.stopped () && received == expected);
		first.close ();
		second.close ();
	}
#endif
	TestAdmissionPrefixes ();
	TestAddressSelection ();
	i2p::transport::NTCP2AdmissionTestAccess::CheckServerLifetime ();
	i2p::transport::NTCP2AdmissionTestAccess::Check ();
	TestEstablishDeadlineLifetime ();
	TestHandshakeOwnership ();
	TestLengthReadDeadlineLifetime ();
	TestTerminationBlockSizes ();
	// spec/ntcp2-hybrid Maximum Padding: message 1 (SessionRequest).
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (2, false) == 880);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (3, false) == 880);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (4, false) == 1264);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (5, false) == 1648);
	// Message 2 (SessionCreated). ML-KEM-768 and ML-KEM-1024 have their
	// own row: 1168 and 1648. The historical 1136/1616 values were wrong
	// and a conforming peer must reject a larger padLen.
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (2, true) == 848);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (3, true) == 848);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (4, true) == 1168);
	static_assert (i2p::transport::NTCP2GetMaxHandshakePadding (5, true) == 1648);
	// Unknown versions are treated as non-PQ by SetVersion().
	assert (i2p::transport::NTCP2GetMaxHandshakePadding (0, false) == 880);
	assert (i2p::transport::NTCP2GetMaxHandshakePadding (6, true) == 848);
	assert (i2p::transport::NTCP2GetMaxHandshakePadding (-1, false) == 880);

	// Outbound NTCP2 never downgrades a hybrid peer on its own: the
	// version negotiated from the peer's RouterInfo is used as-is. The
	// former one-in-four random x25519 fallback is removed (Java 2.14.0
	// never downgrades and an observer could predict the weaker
	// handshake).
	for (int version = 2; version <= 5; ++version)
		assert (i2p::transport::NTCP2SelectOutboundVersion (version) == version);

	// Both handshake parsers accept padLen == limit and reject limit + 1
	// through
	// NTCP2IsValidHandshakePadding(), which is the only acceptance rule
	// they use.
	for (int version = 2; version <= 5; ++version)
	{
		for (bool sessionCreated : { false, true })
		{
			const size_t limit = i2p::transport::NTCP2GetMaxHandshakePadding (version, sessionCreated);
			assert (i2p::transport::NTCP2IsValidHandshakePadding (version, sessionCreated, 0));
			assert (i2p::transport::NTCP2IsValidHandshakePadding (version, sessionCreated, limit));
			assert (!i2p::transport::NTCP2IsValidHandshakePadding (version, sessionCreated, limit + 1));
			assert (!i2p::transport::NTCP2IsValidHandshakePadding (version, sessionCreated, limit + 1024));
			// SessionCreated is never allowed more padding than SessionRequest
			// for the same version (they are equal for ML-KEM-1024 and x25519).
			assert (limit <= i2p::transport::NTCP2GetMaxHandshakePadding (version, false));
		}
	}

	// The per-version limits must fit the shared handshake buffer. For
	// MLKEM1024 the base SessionRequest/SessionCreated is 1648 bytes and
	// the v5 padding limit is also 1648, so the largest total is exactly
	// 2*MLKEM1024_KEY_LENGTH + 160 = 3296 bytes in both directions.
	static_assert (
		i2p::transport::NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE + i2p::transport::NTCP2GetMaxHandshakePadding (5, false)
		== 3296);
	static_assert (
		i2p::transport::NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE + i2p::transport::NTCP2GetMaxHandshakePadding (5, true)
		== 3296);
#if OPENSSL_PQ
	// The shared buffer is 2 * MLKEM1024_KEY_LENGTH + 160 = 3296 bytes,
	// which is exactly the largest v5 frame in both directions.
	static_assert (1648 + 1648 <= 2 * i2p::crypto::MLKEM1024_KEY_LENGTH + 160);
#endif

	// Incoming and outgoing replay detection use separate caches: the same
	// eight-byte prefix must not make Alice reject Bob's SessionCreated
	// just
	// because it matched a previously seen SessionRequest prefix.
	{
		i2p::transport::NTCP2Server server;
		uint8_t value[16] = { 0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76, 0x87, 0, 0, 0, 0, 0, 0, 0, 0 };
		assert (!server.IsHandshakeReplay (value));
		assert (server.IsHandshakeReplay (value));
		assert (!server.IsHandshakeReplayOutgoing (value));
		assert (server.IsHandshakeReplayOutgoing (value));
		assert (server.IsHandshakeReplay (value));
		assert (server.IsHandshakeReplayOutgoing (value));
	}

	// SessionConfirmed part 2: the largest plaintext accepted by the
	// 4048-byte frame cap (4048 - 16-byte MAC) must still validate as an
	// ordered RouterInfo + final Padding payload.
	{
		Payload payload;
		AppendBlock (payload, i2p::transport::eNTCP2BlkRouterInfo, Payload (16, 0));
		const size_t maxPlaintext = i2p::transport::NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE - 16;
		assert (payload.size () < maxPlaintext);
		const size_t paddingData = maxPlaintext - payload.size () - 3;
		AppendBlock (payload, i2p::transport::eNTCP2BlkPadding, Payload (paddingData, 0));
		assert (payload.size () == maxPlaintext);
		assert (Validate (payload));
	}

	// Unknown block types remain illegal in the handshake even when the
	// block fits the frame exactly.
	{
		Payload payload;
		AppendBlock (payload, i2p::transport::eNTCP2BlkRouterInfo, Payload (16, 0));
		AppendBlock (payload, 200, Payload (8, 0));
		assert (!Validate (payload));
	}

	return 0;
}

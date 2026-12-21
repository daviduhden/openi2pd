/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test sam stream lifecycle.
 *
 * Exercises SAM session state: bounded synchronized accept-queue
 * transfer, FIFO and concurrent producers and, over loopback UDP only,
 * serialized datagram sends with handler-owned buffers.
 *
 */

#include <atomic>
#include <array>
#include <cassert>
#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio.hpp>
#include <openssl/sha.h>

#include "SAM.h"
#include "ClientContext.h"
#include "Config.h"
#include "Crypto.h"
#include "Modern.h"

namespace
{
using namespace i2p::client;

struct TestSession : SAMSession
{
	explicit TestSession (SAMBridge & bridge)
		: SAMSession (bridge, "test", SAMSessionType::eSAMSessionTypeStream)
	{
	}

	std::shared_ptr<ClientDestination> GetLocalDestination () override { return nullptr; }
	void StopLocalDestination () override { }
};

std::string Verifier (const std::string & prefix, const std::string & token)
{
	const auto text = prefix + token;
	std::array<unsigned char, 32> hash {};
	assert (SHA256 (reinterpret_cast<const unsigned char *> (text.data ()), text.size (), hash.data ()));
	std::string record = prefix;
	constexpr char hex[] = "0123456789abcdef";
	for (auto ch : hash)
	{
		record += hex[ch >> 4];
		record += hex[ch & 15];
	}
	return record + "\n";
}

void TestSAMAuth ()
{
	const std::string token (64, 'b');
	auto first = Verifier ("sam:one:", token);
	auto policy = std::make_shared<LocalClientAuth> (LocalClientAuth::Service::SAM,
		first + Verifier ("sam:two:", std::string (64, 'c')));
	assert (policy->Verify ("one", token) == 1 && !policy->Verify ("two", token));
	assert (policy->Verify ("two", std::string (64, 'c')) == 2);
	auto wrongDomain = LocalClientAuth (LocalClientAuth::Service::I2CP, "i2cp:" + first.substr (4));
	assert (!wrongDomain.Verify ("one", token));
	SAMBridge bridge ("127.0.0.1", 0, 0, true, policy);
	auto session = std::make_shared<TestSession> (bridge);
	assert (!bridge.AddSession (session));
	session->principal = 1;
	assert (bridge.AddSession (session));
	assert (bridge.FindSession ("test", 1) == session && !bridge.FindSession ("test", 2));
	bridge.CloseSession ("test", 2);
	assert (bridge.FindSession ("test", 1) == session);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	auto handshake = [&] (const std::string & input, bool valid)
	{
		boost::asio::io_context ctx;
		boost::asio::ip::tcp::socket socket (ctx);
		socket.connect (endpoint);
		boost::asio::write (socket, boost::asio::buffer (input));
		socket.non_blocking (true);
		std::string reply;
		auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (3);
		for (;;)
		{
			assert (std::chrono::steady_clock::now () < deadline);
			std::array<char, 256> bytes {};
			boost::system::error_code ec;
			auto size = socket.read_some (boost::asio::buffer (bytes), ec);
			if (ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset) break;
			if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
			{
				std::this_thread::sleep_for (std::chrono::milliseconds (5));
				continue;
			}
			assert (!ec && reply.size () + size < 1024);
			reply.append (bytes.data (), size);
		}
		assert (reply.starts_with ("HELLO REPLY RESULT=OK") == valid);
		assert (reply.find ("HELLO REPLY RESULT=I2P_ERROR") != reply.npos);
		assert (reply.find (token) == reply.npos && reply.find ("PONG") == reply.npos);
	};
	handshake ("HELLO VERSION\nPING\n", false);
	handshake ("HELLO VERSION USER=one USER=one PASSWORD=" + token + "\nPING\n", false);
	handshake ("HELLO VERSION USER=one PASSWORD=\"" + token + "\nPING\n", false);
	handshake ("HELLO VERSION USER=one PASSWORD=" + token + "\nHELLO VERSION\nPING\n", true);
	bridge.Stop ();
	assert (bridge.GetAuthenticationFailures () == 4);
	for (unsigned i = 0; i < LocalClientAuth::MaxFailures; ++i) assert (!policy->Verify ("one", {}));
	assert (!policy->Verify ("one", token));
}

} // namespace

int main ()
{
	i2p::config::Init ();
	if (!i2p::crypto::InitCrypto (false)) return 1;
	auto cryptoCleanup = i2p::modern::ScopeExit ([] { i2p::crypto::TerminateCrypto (); });
	TestSAMAuth ();
	// The control buffer must hold the largest SAM RAW SEND frame (32 KiB
	// payload plus a base64 destination/command), and the receive buffer
	// must hold a 32 KiB datagram plus its header.
	static_assert (SAM_SOCKET_BUFFER_SIZE > 32 * 1024 + 1024);
	static_assert (SAM_STREAM_BUFFER_SIZE > 32 * 1024 + 1024);
	static_assert (SAM_STREAM_MAX_SEND_BUFFER_SIZE >= 32 * 1024);

	// Sockets below only construct their (unbound) TCP objects; the bridge
	// is not started until the loopback send test.
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	assert (!bridge.RequiresAuthentication ());
	TestSession session (bridge);

	std::vector<std::shared_ptr<SAMSocket>> sockets;
	for (size_t i = 0; i < 60; i++) sockets.emplace_back (std::make_shared<SAMSocket> (bridge));

	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	for (size_t i = 0; i < SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE; i++) assert (session.EnqueueAccept (sockets[i], now));
	assert (!session.EnqueueAccept (sockets[SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE], now));
	assert (session.GetAcceptQueueSize () == SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE);

	// Java keeps queued acceptors waiting indefinitely. Advancing time
	// must not expire or drop them.
	std::list<std::shared_ptr<SAMSocket>> dropped;
	for (size_t i = 0; i < SAM_SESSION_MAX_ACCEPT_QUEUE_SIZE; i++)
		assert (session.TakeNextAccept (now + 10 * 60, dropped) == sockets[i]);
	assert (dropped.empty ());
	assert (session.GetAcceptQueueSize () == 0);

	// FIFO transfer of a live entry.
	assert (session.EnqueueAccept (sockets[0], now));
	assert (session.EnqueueAccept (sockets[1], now));
	auto first = session.TakeNextAccept (now + 1, dropped);
	assert (first == sockets[0]);
	assert (dropped.empty ());
	assert (session.GetAcceptQueueSize () == 1);
	assert (session.TakeNextAccept (now + 1, dropped) == sockets[1]);
	assert (dropped.empty ());
	assert (session.GetAcceptQueueSize () == 0);

	// Concurrent producers and one consumer. Capacity is above the total
	// number of entries, so every enqueue must succeed.
	{
		std::atomic<bool> start { false };
		std::atomic<size_t> consumed { 0 };
		std::vector<std::thread> producers;
		for (int t = 0; t < 4; t++)
			producers.emplace_back (
				[t, &session, &sockets, &start, now] ()
				{
					while (!start.load ()) std::this_thread::yield ();
					for (size_t i = 0; i < 10; i++) assert (session.EnqueueAccept (sockets[10 + t * 10 + i], now));
				});
		start.store (true);
		while (consumed.load () < 40)
		{
			auto socket = session.TakeNextAccept (now + 1, dropped);
			if (socket)
				consumed.fetch_add (1);
			else
				std::this_thread::yield ();
		}
		for (auto & producer : producers) producer.join ();
		assert (session.GetAcceptQueueSize () == 0);
	}

	// Loopback UDP send: two buffers must arrive concatenated, and the
	// queue must keep the copied bytes alive after the caller's strings
	// are gone.
	bridge.Start ();
	// Exercise the insertion itself rather than the socket's preliminary
	// ID lookup: a competing creator may win after that lookup. Rejection
	// must neither acquire an extra reference nor return the incumbent.
	{
		auto completed = std::make_shared<std::promise<void>> ();
		auto finished = completed->get_future ();
		boost::asio::post (bridge.GetService (),
			[&bridge, completed]
			{
				auto keys = i2p::data::PrivateKeys::CreateRandomKeys (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
					i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
				auto destination = context.CreateNewLocalDestination (bridge.GetService (), keys, false);
				destination->Acquire (); // independent fixture owner
				const auto baseline = destination->GetRefCounter ();
				i2p::util::Mapping params;
				auto first = bridge.CreateSession (
					"duplicate-create", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (), params);
				assert (first);
				assert (destination->GetRefCounter () == baseline + 1);
				auto duplicate = bridge.CreateSession (
					"duplicate-create", SAMSessionType::eSAMSessionTypeMaster, keys.ToBase64 (), params);
				assert (!duplicate);
				assert (duplicate.error () == SAMSessionCreateError::DuplicateId);
				assert (destination->GetRefCounter () == baseline + 1);
				assert (bridge.FindSession ("duplicate-create") == *first);
				assert ((*first)->Type == SAMSessionType::eSAMSessionTypeStream);
				bridge.CloseSession ("duplicate-create");
				assert (destination->GetRefCounter () == baseline);
				assert (destination->Release () == 0);
				context.DeleteLocalDestination (destination);
				completed->set_value ();
			});
		assert (finished.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	}
	{
		boost::asio::ip::udp::socket receiver (
			bridge.GetService (), boost::asio::ip::udp::endpoint (boost::asio::ip::make_address ("127.0.0.1"), 0));
		auto endpoint = receiver.local_endpoint ();
		auto received = std::make_shared<std::promise<std::vector<uint8_t>>> ();
		auto future = received->get_future ();
		auto receiveBuffer = std::make_shared<std::vector<uint8_t>> (64);
		receiver.async_receive (boost::asio::buffer (*receiveBuffer),
			[received, receiveBuffer] (const boost::system::error_code & ec, std::size_t len)
			{
				if (ec)
					received->set_value ({ });
				else
				{
					receiveBuffer->resize (len);
					received->set_value (std::move (*receiveBuffer));
				}
			});

		{
			const std::vector<uint8_t> firstPart { 'S', 'A', 'M', '-' };
			const std::vector<uint8_t> secondPart { 'D', 'A', 'T', 'A', 'G', 'R', 'A', 'M' };
			std::vector<boost::asio::const_buffer> parts { boost::asio::buffer (firstPart),
				boost::asio::buffer (secondPart) };
			bridge.SendTo (parts, endpoint);
		}

		assert (future.wait_for (std::chrono::seconds (2)) == std::future_status::ready);
		auto payload = future.get ();
		const std::string receivedText (payload.begin (), payload.end ());
		if (receivedText != "SAM-DATAGRAM")
			std::cerr << "unexpected SAM datagram payload size=" << receivedText.size () << " [" << receivedText << "]"
					  << std::endl;
		assert (receivedText == "SAM-DATAGRAM");

		// Several sends in a row must be serialized and all reach the peer.
		std::atomic<int> remaining { 8 };
		auto second = std::make_shared<std::promise<void>> ();
		auto secondFuture = second->get_future ();
		// The handler owns this buffer. Reusing a single queued receive
		// buffer is safe because the next async_receive is only posted after
		// the previous handler has consumed the datagram.
		auto nextBuffer = std::make_shared<std::vector<uint8_t>> (64);
		std::function<void ()> receiveNext = [&, second, nextBuffer] ()
		{
			receiver.async_receive (boost::asio::buffer (*nextBuffer),
				[&, second, nextBuffer] (const boost::system::error_code & ec, std::size_t len)
				{
					assert (!ec);
					assert (len > 0);
					if (remaining.fetch_sub (1) == 1)
						second->set_value ();
					else
						receiveNext ();
				});
		};
		receiveNext ();
		for (int i = 0; i < 8; i++)
		{
			std::string text = "queued-" + std::to_string (i);
			bridge.SendTo ({ { text.data (), text.size () } }, endpoint);
		}
		assert (secondFuture.wait_for (std::chrono::seconds (2)) == std::future_status::ready);
	}
	bridge.Stop ();

	return 0;
}

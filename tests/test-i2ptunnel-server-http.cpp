/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: server-tunnel HTTP connection integration regression.
 *
 * Drives I2PServerTunnelConnectionHTTP over loopback TCP backends and an
 * in-memory streaming fixture: two coalesced requests are handled
 * sequentially with fresh backend connections, policy and headers are
 * applied to each request, and a denied second request never opens a
 * backend.
 */
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

#include "Base.h"
#include "Crypto.h"
#include "Destination.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "Identity.h"
#include "Streaming.h"
#include "io-context-drain.h"

namespace i2p::stream
{
struct StreamReceiveTestAccess
{
	static void Restore (Stream & stream, std::string_view data)
	{
		stream.PushBackReceived (reinterpret_cast<const uint8_t *> (data.data ()), data.size ());
	}
	static void SetIdentity (Stream & stream, std::shared_ptr<const i2p::data::IdentityEx> identity)
	{
		stream.m_RemoteIdentity = std::move (identity);
	}
	static size_t DrainSent (Stream & stream, uint8_t * buffer, size_t length)
	{
		return stream.m_SendBuffer.Get (buffer, length);
	}
};
}

namespace
{
using TCP = boost::asio::ip::tcp;

struct Fixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> destination;

	Fixture ()
	{
		i2p::util::Mapping params;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
			i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false, &params);
	}

	~Fixture ()
	{
		service.stop ();
		destination->Stop ();
		std::weak_ptr<i2p::client::ClientDestination> released = destination;
		destination.reset ();
		i2p::test::DrainReadyHandlers (service);
		assert (released.expired ());
	}
};

struct BackendServer
{
	BackendServer (boost::asio::io_context & io, std::vector<std::string> & requestList)
		: service (io)
		, acceptor (io, TCP::endpoint (boost::asio::ip::address_v4::loopback (), 0))
		, requests (requestList)
	{
		Accept ();
	}

	void Accept ()
	{
		auto socket = std::make_shared<TCP::socket> (service);
		acceptor.async_accept (*socket,
			[this, socket] (const boost::system::error_code & error)
			{
				if (error) return;
				peers.push_back (socket);
				auto request = std::make_shared<std::string> ();
				boost::asio::async_read_until (*socket, boost::asio::dynamic_buffer (*request), "\r\n\r\n",
					[this, socket, request] (const boost::system::error_code & readError, size_t bytes)
					{
						if (readError) return;
						requests.push_back (request->substr (0, bytes));
						const bool first = requests.size () == 1;
						auto response = std::make_shared<std::string> (first
								? "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"
								: "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nworld");
						boost::asio::async_write (*socket, boost::asio::buffer (*response),
							[response] (const boost::system::error_code &, size_t) { (void)response; });
					});
				Accept ();
			});
	}

	void Close ()
	{
		boost::system::error_code ignored;
		acceptor.close (ignored);
		for (auto & peer : peers)
			if (peer && peer->is_open ()) peer->close (ignored);
		peers.clear ();
	}

	boost::asio::io_context & service;
	TCP::acceptor acceptor;
	std::vector<std::string> & requests;
	std::vector<std::shared_ptr<TCP::socket>> peers;
};

void RunUntil (boost::asio::io_context & service, i2p::stream::Stream & stream, std::string & output,
	bool (*done) (const std::string &))
{
	for (int i = 0; i < 2000 && !done (output); ++i)
	{
		service.run_for (std::chrono::milliseconds (2));
		for (;;)
		{
			std::array<char, 65536> buffer;
			const auto count = i2p::stream::StreamReceiveTestAccess::DrainSent (
				stream, reinterpret_cast<uint8_t *> (buffer.data ()), buffer.size ());
			if (!count) break;
			output.append (buffer.data (), count);
		}
		service.poll ();
	}
	if (!done (output))
	{
		std::fprintf (stderr, "RunUntil failed: output=%zu bytes, stopped=%d\n", output.size (),
			static_cast<int> (service.stopped ()));
		for (const unsigned char ch : output)
			std::fprintf (stderr, "%c", (ch >= 0x20 && ch < 0x7f) ? ch : '.');
		std::fprintf (stderr, "\n");
		output.clear ();
	}
	assert (done (output));
}

void ReleaseStream (Fixture & fixture, i2p::stream::Stream & stream)
{
	stream.Terminate (false);
	for (int i = 0; i < 8; ++i) fixture.service.poll ();
}

bool SawBothResponses (const std::string & output)
{
	const auto first = output.find ("hello");
	const auto second = output.find ("world");
	return first != std::string::npos && second != std::string::npos && first < second;
}

bool SawForbidden (const std::string & output)
{
	return output.find ("HTTP/1.1 403 Forbidden\r\n") != std::string::npos;
}

void CheckTwoRequestKeepAlive (Fixture & fixture)
{
	std::vector<std::string> requests;
	BackendServer server (fixture.service, requests);
	auto portDestination = std::make_shared<i2p::stream::StreamingDestination> (fixture.destination);
	auto stream = std::make_shared<i2p::stream::Stream> (fixture.service, portDestination);
	stream->SetPorts (1234, 80);
	stream->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
	std::string output;
	const std::string requestsText
		= "GET /one HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\nX-I2P-DestHash: forged\r\n\r\n"
		  "GET /two HTTP/1.1\r\nHost: peer\r\nConnection: keep-alive\r\n\r\n";
	i2p::stream::StreamReceiveTestAccess::Restore (*stream, requestsText);
	auto policy = std::make_shared<i2p::client::I2PServerTunnelHTTPPolicy> ();
	policy->SetHostOverride ("local.example");
	auto owner = std::make_shared<i2p::client::I2PService> (fixture.destination);
	auto connection = std::make_shared<i2p::client::I2PServerTunnelConnectionHTTP> (
		owner, stream, server.acceptor.local_endpoint (), "local.example",
		"X-I2P-DestHash: trusted\r\n", nullptr, policy, true);
	connection->Connect (false);
	RunUntil (fixture.service, *stream, output, SawBothResponses);
	assert (requests.size () == 2);
	assert (requests[0].find ("/one") != std::string::npos);
	assert (requests[0].find ("/two") == std::string::npos);
	assert (requests[0].find ("Host: local.example\r\n") != std::string::npos);
	assert (requests[0].find ("Connection: close\r\n") != std::string::npos);
	assert (requests[0].find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	assert (requests[0].find ("forged") == std::string::npos);
	assert (requests[1].find ("/two") != std::string::npos);
	assert (requests[1].find ("Host: local.example\r\n") != std::string::npos);
	assert (requests[1].find ("Connection: close\r\n") != std::string::npos);
	assert (requests[1].find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	assert (output.find ("Connection: close\r\n") == std::string::npos);
	stream->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
	connection->Terminate ();
	fixture.service.poll ();
	ReleaseStream (fixture, *stream);
	server.Close ();
	fixture.service.poll ();
	connection.reset ();
	stream.reset ();
	portDestination.reset ();
}

void CheckDeniedSecondRequest (Fixture & fixture)
{
	std::vector<std::string> requests;
	BackendServer server (fixture.service, requests);
	auto portDestination = std::make_shared<i2p::stream::StreamingDestination> (fixture.destination);
	auto stream = std::make_shared<i2p::stream::Stream> (fixture.service, portDestination);
	stream->SetPorts (1234, 80);
	stream->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
	const std::string requestsText
		= "GET /one HTTP/1.1\r\nHost: peer\r\n\r\n"
		  "GET /blocked HTTP/1.1\r\nHost: peer\r\nUser-Agent: blocked\r\n\r\n";
	i2p::stream::StreamReceiveTestAccess::Restore (*stream, requestsText);
	auto policy = std::make_shared<i2p::client::I2PServerTunnelHTTPPolicy> ();
	policy->SetHostOverride ("local.example");
	std::string error;
	const bool configured = policy->SetRejectUserAgents ("blocked", error);
	assert (configured);
	auto owner = std::make_shared<i2p::client::I2PService> (fixture.destination);
	auto connection = std::make_shared<i2p::client::I2PServerTunnelConnectionHTTP> (
		owner, stream, server.acceptor.local_endpoint (), "local.example",
		"X-I2P-DestHash: trusted\r\n", nullptr, policy, true);
	connection->Connect (false);
	std::string output;
	RunUntil (fixture.service, *stream, output, SawForbidden);
	for (int i = 0; i < 32; ++i)
	{
		fixture.service.poll ();
		std::array<char, 65536> buffer;
		const auto count = i2p::stream::StreamReceiveTestAccess::DrainSent (
			*stream, reinterpret_cast<uint8_t *> (buffer.data ()), buffer.size ());
		if (count) output.append (buffer.data (), count);
	}
	assert (requests.size () == 1);
	assert (requests[0].find ("/one") != std::string::npos);
	assert (requests[0].find ("/blocked") == std::string::npos);
	assert (requests[0].find ("Host: local.example\r\n") != std::string::npos);
	assert (requests[0].find ("X-I2P-DestHash: trusted\r\n") != std::string::npos);
	assert (output.find ("hello") != std::string::npos);
	assert (output.find ("HTTP/1.1 403 Forbidden\r\n") != std::string::npos);
	stream->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
	connection->Terminate ();
	fixture.service.poll ();
	ReleaseStream (fixture, *stream);
	server.Close ();
	fixture.service.poll ();
	connection.reset ();
	stream.reset ();
	portDestination.reset ();
}
}

int main ()
{
	{
		Fixture fixture;
		CheckTwoRequestKeepAlive (fixture);
	}
	{
		Fixture fixture;
		CheckDeniedSecondRequest (fixture);
	}
	return 0;
}

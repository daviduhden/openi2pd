/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercises SSU2 socket admission and timer retirement across restarts.
 */
#include <algorithm>
#include <array>
#include <barrier>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include "SSU2.h"

namespace i2p::transport
{
struct SSU2SocketTestAccess
{
	static void CheckTimerRestart ()
	{
		SSU2Server server;
		unsigned calls = 0;
		auto observe = [&calls] (SSU2Server &, const boost::system::error_code &, bool v4)
		{
			assert (v4);
			++calls;
		};
		server.StartIOService ();
		const auto stale = boost::asio::post (server.GetService (), boost::asio::use_future ([&] ()
		{
			server.StartTimers (true, true);
			const auto handler = server.BindRunTimer (observe, true);
			handler (boost::asio::error::operation_aborted);
			assert (!calls);
			handler ({ });
			assert (calls == 1);
			return handler;
		})).get ();
		const boost::asio::ip::udp::endpoint peer (boost::asio::ip::address_v4::loopback (), 23456);
		auto reserve = [&] ()
		{
			auto session = std::make_shared<SSU2Session> (server);
			session->SetRemoteEndpoint (peer);
			assert (server.AddPendingOutgoingSession (session));
			return session;
		};
		const auto held = boost::asio::post (server.GetService (), boost::asio::use_future ([&] ()
		{
			auto waiting = std::make_shared<SSU2Session> (server);
			assert (waiting->WaitForIntroduction ());
			server.m_IncomingTokens[peer] = { 11, 42 };
			server.m_OutgoingTokens[peer] = { 12, 42 };
			return std::pair { reserve (), waiting };
		})).get ();
		assert (server.GetSessionUsage ().occupied == 2);
		server.Stop ();
		assert (!server.m_TimerRun);
		assert (held.first->IsTerminated () && held.second->IsTerminated ());
		assert (!server.GetSessionUsage ().occupied && !server.FindPendingOutgoingSession (peer));
		assert (server.m_WaitingForIntroduction.empty ());
		assert (server.m_IncomingTokens.empty () && server.m_OutgoingTokens.empty ());
		// Once the executor is joined, no wait may remain outstanding.
		for (auto * timer : { &server.m_TerminationTimer, &server.m_CleanupTimer, &server.m_ResendTimer,
				 &server.m_IntroducersUpdateTimer, &server.m_IntroducersUpdateTimerV6, &server.m_FirewallKeepAliveTimer })
		{
			const auto cancelled = timer->cancel ();
			assert (cancelled == 0);
		}

		server.StartIOService ();
		boost::asio::post (server.GetService (), boost::asio::use_future ([&] ()
		{
			server.StartTimers (true, true);
			// A successful completion already queued before cancel must
			// not enter the new run, even on the same io_context.
			stale ({ });
			assert (calls == 1);
			server.BindRunTimer (observe, true) ({ });
			assert (calls == 2);
			auto replacement = reserve ();
			server.RemovePendingOutgoingSession (peer, held.first);
			assert (server.FindPendingOutgoingSession (peer) == replacement);
			assert (server.GetSessionUsage ().occupied == 1);
		})).get ();
		server.Stop ();
		assert (!server.GetSessionUsage ().occupied);
	}

	static void OpenDirect (SSU2Server & server)
	{
		server.OpenSocket ({ boost::asio::ip::address_v4::loopback (), 0 });
	}
	static void Close (SSU2Server & server)
	{
		if (server.UsesProxy ())
			server.CloseProxySocket ();
		else
			server.CloseSocket (server.m_SocketV4);
	}
	static void OpenProxy (SSU2Server & server, const boost::asio::ip::udp::endpoint & endpoint)
	{
		assert (server.OpenProxySocket (std::make_shared<const boost::asio::ip::udp::endpoint> (endpoint)));
	}
	static bool Nonblocking (SSU2Server & server)
	{
		std::lock_guard lock (server.m_SocketMutex);
		if (server.m_ProxyRelayEndpoint) return server.ProxySocket (server.m_ProxyRelayEndpoint).non_blocking ();
		return server.m_SocketV4.non_blocking ();
	}
	static void ReceiveClosed (SSU2Server & server) { server.Receive (server.m_SocketV4); }

	static void CheckRelayGeneration (bool ipv6)
	{
		using boost::asio::ip::udp;
		SSU2Server server;
		auto & service = server.m_ReceiveService.GetService ();
		const auto local = boost::asio::ip::make_address (ipv6 ? "::1" : "127.0.0.1");
		udp::socket relay (service, udp::endpoint (local, 0));
		udp::socket other (service, udp::endpoint (local, 0));
		const auto endpoint = relay.local_endpoint ();
		assert (server.SetProxy (ipv6 ? "::1" : "127.0.0.1", endpoint.port ()));
		OpenProxy (server, endpoint);
		const auto original = server.m_ProxyRelayEndpoint;
		assert (Nonblocking (server) && server.GetPort (true) && server.GetPort (true) == server.GetPort (false));
		assert (!server.OpenProxySocket (original));
		assert (server.IsCurrentProxyRelay (original));
		auto & socket = server.ProxySocket (original);
		server.Receive (socket, original);

		// The encapsulated peer deliberately uses the other address family.
		const udp::endpoint peer (boost::asio::ip::make_address (ipv6 ? "127.0.0.1" : "::1"), 54321);
		std::array<uint8_t, SSU2_MIN_RECEIVED_PACKET_SIZE> payload { 0x42 };
		std::array<uint8_t, SSU2_MAX_PACKET_SIZE + 2> oversized { };
		assert (!server.SendThroughProxy (oversized.data (), oversized.size (), nullptr, 0, nullptr, 0, peer));
		assert (!server.SendThroughProxy (payload.data (), payload.size (), nullptr, 0, nullptr, 0,
			udp::endpoint (peer.address (), 0)));
		std::array<uint8_t, 64> envelope { };
		udp::endpoint source;
		size_t length = 0;
		relay.async_receive_from (boost::asio::buffer (envelope), source,
			[&] (const boost::system::error_code & ec, size_t size)
			{
				assert (!ec);
				length = size;
			});
		assert (server.SendThroughProxy (payload.data (), 16, nullptr, 0, payload.data () + 16,
			payload.size () - 16, peer));
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		while (!length && std::chrono::steady_clock::now () < deadline)
			if (!service.run_one_until (deadline)) break;
		const auto header = ipv6 ? SOCKS5_UDP_IPV4_REQUEST_HEADER_SIZE : SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE;
		assert (length == header + payload.size ());
		assert (source.port () == server.GetPort (true) && source.address () == local);
		assert (envelope[3] == (ipv6 ? SOCKS5_ATYP_IPV4 : SOCKS5_ATYP_IPV6));
		const auto datagram = boost::asio::buffer (envelope.data (), length);
		other.send_to (datagram, source);
		assert (service.run_one_until (deadline) == 1);
		assert (server.m_ReceivedPacketsQueue.empty ());
		std::copy_n (envelope.data (), length, oversized.data ());
		relay.send_to (boost::asio::buffer (oversized), source);
		assert (service.run_one_until (deadline) == 1);
		assert (server.m_ReceivedPacketsQueue.empty () && server.IsCurrentProxyRelay (original));
		relay.send_to (datagram, source);
		assert (service.run_one_until (deadline) == 1);
		assert (server.m_ReceivedPacketsQueue.size () == 1);
		auto & packet = *server.m_ReceivedPacketsQueue.front ();
		const auto decoded = server.DecodeProxyDatagram (packet);
		assert (decoded && decoded->source == peer);
		assert (std::equal (payload.begin (), payload.end (), decoded->payload.begin (), decoded->payload.end ()));
		packet.from = other.local_endpoint ();
		assert (!server.DecodeProxyDatagram (packet));
		packet.from = endpoint;
		for (size_t field = 0; field < 4; ++field)
		{
			const auto saved = std::exchange (packet.buf[field], uint8_t { 0xff });
			assert (!server.DecodeProxyDatagram (packet));
			packet.buf[field] = saved;
		}
		packet.len = SSU2_MAX_PACKET_SIZE + 1;
		assert (!server.DecodeProxyDatagram (packet));
		for (size_t size = 0; size < length; ++size)
		{
			packet.len = size;
			assert (!server.DecodeProxyDatagram (packet));
		}
		packet.len = length;
		std::fill_n (packet.buf + header - 2, 2, 0);
		assert (!server.DecodeProxyDatagram (packet));
		std::copy_n (envelope.data (), length, packet.buf);
		std::fill_n (packet.buf + 4, header - 6, 0);
		assert (!server.DecodeProxyDatagram (packet));
		std::copy_n (envelope.data (), length, packet.buf);
		assert (server.DecodeProxyDatagram (packet));

		// Successful reads and errors can both be queued when close wins.
		auto stale = server.MakeReceiveHandler (socket);
		auto failed = server.MakeReceiveHandler (socket);
		stale.packet->relay = failed.packet->relay = original;
		stale.packet->from = endpoint;
		Close (server);
		OpenProxy (server, endpoint);
		const auto successor = server.m_ProxyRelayEndpoint;
		assert (original != successor && *original == *successor);
		stale ({ }, length);
		failed (boost::asio::error::bad_descriptor, 0);
		assert (server.IsCurrentProxyRelay (successor) && server.GetPort (true));
		assert (server.m_ReceivedPacketsQueue.size () == 1);
		assert (!server.DecodeProxyDatagram (packet));
		server.HandleReceivedPacketsQueue ();
		assert (server.m_ReceivedPacketsQueue.empty ());
		server.Stop ();
		assert (!server.GetPort (true) && !server.IsSupported (peer.address ()));
	}
};
}

namespace
{
using i2p::transport::SSU2Server;
using i2p::transport::SSU2SocketTestAccess;

void TestReopenDuringSend (bool throughProxy)
{
	boost::asio::io_context service;
	boost::asio::ip::udp::socket receiver (
		service, boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0));
	const auto destination = receiver.local_endpoint ();
	SSU2Server server;
	if (throughProxy)
	{
		assert (server.SetProxy ("127.0.0.1", destination.port ()));
		SSU2SocketTestAccess::OpenProxy (server, destination);
	}
	else
		SSU2SocketTestAccess::OpenDirect (server);
	assert (SSU2SocketTestAccess::Nonblocking (server));
	assert (server.GetPort (true));

	constexpr size_t iterations = 128;
	std::barrier phase (2);
	std::thread reopen (
		[&]
		{
			for (size_t i = 0; i < iterations; ++i)
			{
				phase.arrive_and_wait ();
				SSU2SocketTestAccess::Close (server);
				if (throughProxy)
					SSU2SocketTestAccess::OpenProxy (server, destination);
				else
					SSU2SocketTestAccess::OpenDirect (server);
				phase.arrive_and_wait ();
			}
		});
	const std::array<uint8_t, 16> header { };
	const std::array<uint8_t, 8> payload { };
	for (size_t i = 0; i < iterations; ++i)
	{
		phase.arrive_and_wait ();
		server.Send (header.data (), header.size (), payload.data (), payload.size (), destination);
		server.Send (header.data (), header.size (), header.data (), header.size (), payload.data (), payload.size (),
			destination);
		(void)server.GetPort (true);
		(void)server.IsSupported (destination.address ());
		phase.arrive_and_wait ();
	}
	reopen.join ();
	assert (SSU2SocketTestAccess::Nonblocking (server));
	SSU2SocketTestAccess::Close (server);
	assert (!server.IsSupported (destination.address ()));
	assert (!server.GetPort (true));
	// A stopped socket does not admit a new borrowing receive operation.
	SSU2SocketTestAccess::ReceiveClosed (server);
}
}

int main ()
{
	SSU2SocketTestAccess::CheckTimerRestart ();
	SSU2SocketTestAccess::CheckRelayGeneration (false);
	SSU2SocketTestAccess::CheckRelayGeneration (true);
	TestReopenDuringSend (false);
	TestReopenDuringSend (true);
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: server-tunnel teardown and restart regression.
 *
 * Proves that stopping a server tunnel actually terminates and removes
 * every registered handler (the base Terminate used to poison m_Dead
 * before the derived teardown ran), that Stop(bool) distinguishes the
 * forced and in-use cases, that a restart accepts again, that a
 * port-specific tunnel never takes the default streaming acceptor away
 * from another tunnel, and that a stop/start cycle cancels and re-arms
 * the address resolver.
 *
 */

#include <cassert>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <string>
#include <stdexcept>
#include <boost/system/system_error.hpp>

#include <boost/asio.hpp>

#include "Destination.h"
#include "HTTPProxy.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "Identity.h"
#include "Streaming.h"

namespace
{
// Counts the virtual Terminate dispatch and never allocates a socket.
class CountingHandler : public i2p::client::I2PServiceHandler
{
public:
	explicit CountingHandler (std::shared_ptr<i2p::client::I2PService> owner)
		: I2PServiceHandler (std::move (owner))
	{
	}

	void Terminate () override
	{
		++terminations;
		I2PServiceHandler::Terminate ();
	}

	int terminations = 0;
};

class InspectableIRCConnection : public i2p::client::I2PTunnelConnectionIRC
{
public:
	using I2PTunnelConnection::GetSocket;
	using I2PTunnelConnectionIRC::I2PTunnelConnectionIRC;
	using I2PTunnelConnectionIRC::Write;
};

class InspectableTunnelConnection : public i2p::client::I2PTunnelConnection
{
public:
	using I2PTunnelConnection::GetSocket;
	using I2PTunnelConnection::I2PTunnelConnection;
};

class InspectableIRCTunnel : public i2p::client::I2PServerTunnelIRC
{
public:
	using I2PServerTunnelIRC::CreateI2PConnection;
	using I2PServerTunnelIRC::I2PServerTunnelIRC;
};

struct Fixture
{
	boost::asio::io_context service;
	std::shared_ptr<i2p::client::ClientDestination> destination;

	Fixture ()
	{
		i2p::util::Mapping params;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false, &params);
	}

	~Fixture ()
	{
		// No runner owns this context. Stop synchronously before draining
		// canceled handlers and checking the destination's ownership graph.
		service.stop ();
		destination->Stop ();
		std::weak_ptr<i2p::client::ClientDestination> released = destination;
		destination.reset ();
		service.restart ();
		service.poll ();
		assert (released.expired ());
	}
};
} // namespace

int main ()
{
	using i2p::client::I2PServerTunnel;
	{
		using Filter = i2p::client::IRCClientFilter;
		const auto now = Filter::Clock::time_point {};
		std::string output;
		Filter client (true), server (false);
		assert (client.Feed ("USER local 127.0.", output, now) && output.empty ());
		assert (client.Feed ("0.1 * :real\r\nPING 123 127.0.0.1\n", output, now));
		assert (output == "USER i2p 0 * :I2P\r\nPING :123\r\n");
		assert (client.Feed ("PONG :123\r\nWEBIRC x y z 127.0.0.1\n", output, now));
		assert (output == "PONG :123\r\n");
		assert (client.Feed ("PRIVMSG n :\001DC", output, now) && output.empty ());
		assert (client.Feed ("C SEND x 1 2\001\r\nNOTICE n :dCc send x 1 2\n", output, now) && output.empty ());
		assert (server.Feed (":peer PRIVMSG n :\001DCC CHAT\001\r\n:s PING :123\n", output, now));
		assert (output == ":s PING :123\r\n");
		assert (client.Feed ("PRIVMSG n :hello\r", output, now) && output.empty ());
		assert (client.Feed ("\n", output, now) && output == "PRIVMSG n :hello\r\n");
		assert (server.Feed ("PING", output, now));
		assert (!server.Feed (" :123\n", output, now + std::chrono::seconds (30)));
		Filter limit (true);
		assert (!limit.Feed (std::string (512, 'x'), output, now));
		Filter quota (true);
		for (int i = 0; i < 240; ++i) assert (quota.Feed ("PING 1\n", output, now));
		assert (!quota.Feed ("PING 1\n", output, now));
	}
	using i2p::client::I2PServiceHandler;
	// An unstarted pipe has no completion retaining it. Releasing its
	// last owner must close both endpoints without shared_from_this().
	{
		boost::asio::io_context service;
		auto up = std::make_shared<boost::asio::ip::tcp::socket> (service);
		auto down = std::make_shared<boost::asio::ip::tcp::socket> (service);
		up->open (boost::asio::ip::tcp::v4 ());
		down->open (boost::asio::ip::tcp::v4 ());
		auto pipe = i2p::client::CreateSocketsPipe (nullptr, up, down);
		pipe.reset ();
		assert (!up->is_open () && !down->is_open ());
		up->open (boost::asio::ip::tcp::v4 ());
		down->open (boost::asio::ip::tcp::v4 ());
		pipe = i2p::client::CreateSocketsPipe (nullptr, up, down);
		pipe->Terminate ();
		pipe->Terminate ();
		assert (!up->is_open () && !down->is_open ());
		pipe.reset ();
	}

	Fixture fixture;
	auto & destination = *fixture.destination;

	// No daemon configuration has been loaded. Both route defaults
	// still protect the original user agent in embedded listeners.
	{
		i2p::proxy::HTTPProxy embedded ("direct", "127.0.0.1", 0, "", false, false, fixture.destination);
		i2p::http::HTTPReq request;
		request.method = "GET";
		request.headers.emplace_back ("User-Agent", "original");
		const auto counters = embedded.HTTPCompression ();
		assert (counters && !counters->enabled.load ());
		assert (embedded.SetHTTPCompression (true) && counters->enabled.load ());
		assert (embedded.SetHTTPCompression (false) && !counters->enabled.load ());
		embedded.SetConnectOnly ();
		assert (!embedded.HTTPCompression () && !embedded.SetHTTPCompression (true));
		auto policy = embedded.UserAgents ();
		assert (policy.Apply (request, true) && request.GetHeader ("User-Agent") == "MYOB/6.66 (AN/ON)");
		assert (policy.Apply (request, false) && request.GetHeader ("User-Agent").starts_with ("Mozilla/"));
		bool refused = false;
		try { (void)i2p::proxy::UserAgentPolicy ("", "default", false); }
		catch (const std::invalid_argument &) { refused = true; }
		assert (refused);
	}


	// The default streaming destination is the port-0 destination. It has
	// no
	// acceptor until a tunnel claims it.
	auto defaultDestination = destination.GetStreamingDestination (0);
	if (!defaultDestination) defaultDestination = destination.CreateStreamingDestination (0);
	assert (defaultDestination);
	assert (!defaultDestination->IsAcceptorSet ());

	{
		auto limited = std::make_shared<I2PServerTunnel> ("limited", "127.0.0.1", 8080, fixture.destination);
		limited->SetSessionLimit (1);
		auto active = std::make_shared<CountingHandler> (limited);
		auto incoming = std::make_shared<CountingHandler> (limited);
		assert (!limited->AdmitSession (active));
		limited->Start ();
		assert (limited->AdmitSession (active) && !limited->AdmitSession (incoming));
		assert (limited->ReplaceHandler (active, incoming));
		assert (!limited->AdmitSession (active) && limited->GetNumHandlers () == 1);
		limited->Stop ();
		assert (!limited->AdmitSession (active) && limited->GetNumHandlers () == 0);
	}

	// Binding the local proxy must precede public acceptance.
	{
		using TCP = boost::asio::ip::tcp;
		using Tunnel = i2p::client::I2PServerTunnelHTTP;
		TCP::acceptor conflict (fixture.service,
			TCP::endpoint (boost::asio::ip::address_v4::loopback (), 0), false);
		const auto endpoint = conflict.local_endpoint ();
		auto paired = std::make_shared<Tunnel> ("paired", "127.0.0.1", 80,
			fixture.destination, "", 0, false, true, endpoint.port ());
		bool refused = false;
		try { paired->Start (); }
		catch (const boost::system::system_error &) { refused = true; }
		assert (refused && !paired->IsRunning () && !paired->HasBoundProxy ());
		assert (!defaultDestination->IsAcceptorSet ());
		conflict.close ();
		// Fail on the second listener, after binding the proxy.
		auto sibling = std::make_shared<I2PServerTunnel> ("sibling", "127.0.0.1", 8080, fixture.destination);
		sibling->Start ();
		refused = false;
		try { paired->Start (); }
		catch (const std::runtime_error &) { refused = true; }
		assert (refused && !paired->IsRunning () && !paired->HasBoundProxy ());
		assert (sibling->IsRunning () && defaultDestination->IsAcceptorSet ());
		struct CopyFailure
		{
			CopyFailure () = default;
			CopyFailure (CopyFailure &&) noexcept = default;
			CopyFailure (const CopyFailure &) { throw std::runtime_error ("acceptor copy"); }
			void operator() (std::shared_ptr<i2p::stream::Stream>) const {}
		};
		const i2p::stream::StreamingDestination::Acceptor failing { CopyFailure {} };
		refused = false;
		try { defaultDestination->SetAcceptor (failing); }
		catch (const std::runtime_error &) { refused = true; }
		assert (refused && defaultDestination->IsAcceptorSet ());
		TCP::acceptor released (fixture.service, endpoint, false);
		released.close ();
		sibling->Stop ();
		paired->Start ();
		assert (paired->HasBoundProxy () && defaultDestination->IsAcceptorSet ());
		paired->Stop (true);
		assert (!paired->HasBoundProxy () && !defaultDestination->IsAcceptorSet ());
		paired->Start ();
		assert (paired->HasBoundProxy () && defaultDestination->IsAcceptorSet ());
		paired->Stop ();
		assert (!paired->HasBoundProxy () && !defaultDestination->IsAcceptorSet ());
		TCP::acceptor reclaimed (fixture.service, endpoint, false);

		auto reflected = std::make_shared<Tunnel> ("reflected", "127.0.0.1", 80,
			fixture.destination, "", 0, false, true, 80);
		bool invalid = false;
		try { reflected->Start (); }
		catch (const std::invalid_argument &) { invalid = true; }
		assert (invalid && !reflected->IsRunning () && !reflected->HasBoundProxy ());
	}

	// Missing peer identity must fail before WEBIRC formatting (including
	// local_endpoint()) or USER rewriting, and before an upstream connect.
	{
		auto owner = std::make_shared<i2p::client::I2PService> (fixture.destination);
		auto stream = std::make_shared<i2p::stream::Stream> (fixture.service, defaultDestination);
		assert (!stream->GetRemoteIdentity ());
		const boost::asio::ip::tcp::endpoint target (boost::asio::ip::address_v4::loopback (), 8083);
		const uint8_t user[] = "USER test local server :test\r\n";
		for (const auto & password : { std::string { }, std::string { "fixture-only" } })
		{
			auto connection = std::make_shared<InspectableIRCConnection> (owner, stream, target, password);
			owner->AddHandler (connection);
			connection->GetSocket ()->open (boost::asio::ip::tcp::v4 ());
			connection->Write (user, sizeof (user) - 1);
			assert (!connection->GetSocket ()->is_open ());
			assert (owner->GetNumHandlers () == 0);
		}
		auto irc = std::make_shared<InspectableIRCTunnel> (
			"identity-test", "127.0.0.1", 8083, fixture.destination, "fixture-only", 0, false);
		assert (!irc->CreateI2PConnection (stream, target));
#ifdef __linux__
		auto connection = std::make_shared<InspectableTunnelConnection> (owner, stream, target);
		owner->AddHandler (connection);
		connection->Connect (true);
		assert (!connection->GetSocket ()->is_open ());
		assert (owner->GetNumHandlers () == 0);
#endif
	}

	auto tunnel = std::make_shared<I2PServerTunnel> ("stop-test", "127.0.0.1", 8080, fixture.destination, 0, false);
	tunnel->Start ();
	assert (tunnel->IsRunning ());
	assert (defaultDestination->IsAcceptorSet ());

	// Virtual dispatch through the base class must reach the derived
	// teardown:
	// the old non-virtual Terminate only set m_Dead and left the socket
	// open.
	{
		auto handler = std::make_shared<CountingHandler> (tunnel);
		I2PServiceHandler * base = handler.get ();
		base->Terminate ();
		assert (handler->terminations == 1);
	}

	// ClearHandlers snapshots under the lock and terminates outside it:
	// every live handler is torn down once and the set is emptied.
	auto first = std::make_shared<CountingHandler> (tunnel);
	auto second = std::make_shared<CountingHandler> (tunnel);
	auto prior = std::make_shared<CountingHandler> (tunnel);
	tunnel->AddHandler (prior);
	assert (tunnel->ReplaceHandler (prior, first));
	assert (!tunnel->ReplaceHandler (prior, second));
	tunnel->AddHandler (second);
	assert (tunnel->GetNumHandlers () == 2);
	assert (tunnel->IsInUse ());

	tunnel->Stop ();
	assert (first->terminations == 1);
	assert (second->terminations == 1);
	assert (tunnel->GetNumHandlers () == 0);
	assert (!tunnel->IsRunning ());
	assert (!defaultDestination->IsAcceptorSet ());

	// Stop() is forced, so a second call is idempotent and harmless.
	tunnel->Stop ();
	assert (tunnel->GetNumHandlers () == 0);

	// Restartability: Start() installs the acceptor again after a full
	// stop.
	tunnel->Start ();
	assert (tunnel->IsRunning ());
	assert (defaultDestination->IsAcceptorSet ());
	assert (!tunnel->ReplaceHandler (first, prior));
	tunnel->Start (); // idempotent enough: the acceptor is replaced, not lost
	assert (tunnel->IsRunning ());
	assert (defaultDestination->IsAcceptorSet ());

	// Non-forced stop keeps the live connections of a tunnel in use, but
	// stops accepting so no new stream is offered to them.
	auto kept = std::make_shared<CountingHandler> (tunnel);
	tunnel->AddHandler (kept);
	tunnel->Stop (false);
	assert (kept->terminations == 0);
	assert (tunnel->GetNumHandlers () == 1);
	assert (!tunnel->IsRunning ());
	assert (!defaultDestination->IsAcceptorSet ());

	// A later forced stop releases the retained connections.
	tunnel->Stop (true);
	assert (kept->terminations == 1);
	assert (tunnel->GetNumHandlers () == 0);

	// Acceptor isolation: a port-specific tunnel owns only its own
	// streaming
	// port and cannot disable the default acceptor of another tunnel.
	tunnel->Start ();
	assert (defaultDestination->IsAcceptorSet ());

	auto portTunnel
		= std::make_shared<I2PServerTunnel> ("port-specific", "127.0.0.1", 8081, fixture.destination, 9090, false);
	portTunnel->Start ();
	auto portDestination = destination.GetStreamingDestination (9090);
	assert (portDestination);
	assert (portDestination->IsAcceptorSet ());
	assert (defaultDestination->IsAcceptorSet ());

	portTunnel->Stop ();
	assert (!portDestination->IsAcceptorSet ());
	assert (defaultDestination->IsAcceptorSet ()); // untouched

	// SetAcceptor returns the registration it displaced, so ownership is
	// deterministic for the caller.
	auto replaced = defaultDestination->SetAcceptor (nullptr);
	assert (replaced); // the still running tunnel's acceptor
	assert (!defaultDestination->IsAcceptorSet ());
	auto nothing = defaultDestination->SetAcceptor (nullptr);
	assert (!nothing);

	// Continue with a clean acceptor state and finish the teardown.
	assert (tunnel->IsRunning ());
	assert (!defaultDestination->IsAcceptorSet ());
	tunnel->Stop ();
	assert (tunnel->GetNumHandlers () == 0);

	// A named upstream arms the address resolver during Start(). A stop
	// must cancel and release it, and a following start must arm a fresh
	// one: a stale completion must not be able to clear the new
	// registration. Nothing runs the service here, so the resolver
	// completion itself stays pending; only the ownership transitions are
	// observed.
	{
		auto namedTunnel
			= std::make_shared<I2PServerTunnel> ("named", "localhost", 8082, fixture.destination, 9091, false);
		namedTunnel->Start ();
		assert (namedTunnel->IsRunning ());
		auto namedDestination = destination.GetStreamingDestination (9091);
		assert (namedDestination);
		assert (namedDestination->IsAcceptorSet ());

		namedTunnel->Stop ();
		assert (!namedTunnel->IsRunning ());
		assert (!namedDestination->IsAcceptorSet ());

		// Restart after the cancelled resolve still arms an acceptor and
		// remains stoppable.
		namedTunnel->Start ();
		assert (namedTunnel->IsRunning ());
		assert (namedDestination->IsAcceptorSet ());
		namedTunnel->Stop ();
		assert (!namedDestination->IsAcceptorSet ());
	}

	return 0;
}

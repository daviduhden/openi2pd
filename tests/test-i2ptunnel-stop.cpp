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

#include <array>
#include <cassert>
#include <chrono>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>
#include <boost/system/system_error.hpp>

#include <boost/asio.hpp>

#include "Base.h"
#include "Crypto.h"
#include "Destination.h"
#include "HTTPProxy.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "Identity.h"
#include "Streaming.h"
#include "io-context-drain.h"

namespace i2p::stream
{
struct StreamingRegistrationTestAccess
{
	static void SetRemoteIdentity (
		const std::shared_ptr<Stream> & stream, std::shared_ptr<const i2p::data::IdentityEx> identity)
	{
		stream->m_RemoteIdentity = std::move (identity);
	}
};
} // namespace i2p::stream

namespace i2p::client
{
struct I2PServiceReadinessTestAccess
{
	static bool HasIdleWait (const I2PService & service) { return static_cast<bool> (service.m_IdleWait); }
};
} // namespace i2p::client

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

class RecordingIRCConnection : public i2p::client::I2PTunnelConnectionIRC
{
public:
	RecordingIRCConnection (std::shared_ptr<i2p::client::I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
		const boost::asio::ip::tcp::endpoint & target, const i2p::client::IRCServerOptions & options)
		: I2PTunnelConnectionIRC (std::move (owner), std::move (stream), target, options)
	{
	}
	using I2PTunnelConnectionIRC::Write;
	void EndConnectionForTesting () { OnConnectionEnded (); }

	std::string sentToStream;

protected:
	void WriteToStream (const uint8_t * buf, size_t len) override
	{
		sentToStream.append (reinterpret_cast<const char *> (buf), len);
	}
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
		// This fixture intentionally has no runner. Mark the executor
		// unavailable so teardown uses the direct no-callback path instead
		// of waiting for a queued handler that nothing would drain.
		service.stop ();
	}

	~Fixture ()
	{
		// No runner owns this context. Stop synchronously before draining
		// canceled handlers and checking the destination's ownership graph.
		service.stop ();
		destination->Stop ();
		std::weak_ptr<i2p::client::ClientDestination> released = destination;
		destination.reset ();
		i2p::test::DrainReadyHandlers (service);
		assert (released.expired ());
	}
};
} // namespace

int main ()
{
	using i2p::client::I2PServerTunnel;
	{
		using Filter = i2p::client::IRCClientFilter;
		const auto now = Filter::Clock::time_point { };
		std::string output;
		auto pong = std::make_shared<std::string> ();
		Filter client (true, pong), server (false, pong);

		// Fragmented USER, CRLF and hostname-only rewriting.
		assert (client.Feed ("USER alice local", output, now) && output.empty ());
		assert (client.Feed ("host server :Alice Smith\r\n", output, now));
		assert (output == "USER alice hostname localhost :Alice Smith\r\n");
		assert (client.Feed ("USER bob 0 * :Bob Jones\r\n", output, now));
		assert (output == "USER bob 0 * :Bob Jones\r\n");
		assert (client.Feed ("USER carol 127.0.0.1 * :Carol\r\n", output, now));
		assert (output == "USER carol hostname * :Carol\r\n");

		// IRCv3 tags, PASS/AUTHENTICATE/CAP and the expanded command set.
		assert (client.Feed ("@+typing=active PRIVMSG #chan :hello\r\n"
							 "PASS fixture-pass\r\nAUTHENTICATE +\r\nCAP REQ :sasl\r\n",
			output, now));
		assert (output
			== "@+typing=active PRIVMSG #chan :hello\r\n"
			   "PASS fixture-pass\r\nAUTHENTICATE +\r\nCAP REQ :sasl\r\n");
		assert (server.Feed ("@time=2026-12-24T00:00:00.000Z :srv PING :abc\r\n"
							 "@msgid=1 :srv NOTICE n :hello\r\n",
			output, now));
		assert (output
			== "@time=2026-12-24T00:00:00.000Z :srv PING :abc\r\n"
			   "@msgid=1 :srv NOTICE n :hello\r\n");
		assert (server.Feed ("AUTHENTICATE + 5\r\nCAP * ACK :sasl\r\n", output, now));
		assert (output == "AUTHENTICATE + 5\r\nCAP * ACK :sasl\r\n");

		// Bounded tags: no space or an oversized tagset is dropped.
		assert (client.Feed ("@onlytag\r\n", output, now) && output.empty ());
		assert (client.Feed ("@" + std::string (257, 'a') + " PRIVMSG #c :hi\r\n", output, now) && output.empty ());

		// Stateful PONG expected token rewrite.
		assert (client.Feed ("PING 1234567890 127.0.0.1\r\n", output, now));
		assert (output == "PING 1234567890\r\n");
		assert (server.Feed (":irc.example PONG irc.example :127.0.0.1\r\n", output, now));
		assert (output == "PONG 127.0.0.1 :1234567890\r\n");
		assert (server.Feed (":irc.example PONG 127.0.0.1\r\n", output, now));
		assert (output == ":irc.example PONG 127.0.0.1\r\n");

		// PART/QUIT message hiding.
		assert (client.Feed ("PART #chan :bye\r\nQUIT :bye\r\n", output, now));
		assert (output == "PART #chan :leaving\r\nQUIT :leaving\r\n");

		// CTCP ACTION is permitted; DCC/XDCC and other CTCP are dropped.
		assert (client.Feed ("PRIVMSG #c :\001ACTION waves\001\r\n", output, now));
		assert (output == "PRIVMSG #c :\001ACTION waves\001\r\n");
		assert (server.Feed (":peer PRIVMSG n :\001DCC CHAT\001\r\n:s PING :123\n", output, now));
		assert (output == ":s PING :123\r\n");
		assert (client.Feed ("PRIVMSG n :\001DC", output, now) && output.empty ());
		assert (client.Feed ("C SEND x 1 2\001\r\nNOTICE n :dCc send x 1 2\n", output, now) && output.empty ());
		assert (client.Feed ("NOTICE n :DCC SEND x 1 2 3\r\n", output, now) && output.empty ());
		assert (client.Feed ("PRIVMSG n :\001XDCC SEND 1\001\r\n", output, now) && output.empty ());
		assert (server.Feed ("NOTICE n :DCC CHAT x\r\n", output, now) && output.empty ());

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

	// IRC server registration parser: fragmented CRLF lines, bounded
	// line/line-count limits, bad protocol rejection and timeout.
	{
		using Parser = i2p::client::IRCServerRegistrationParser;
		using Result = Parser::Result;
		using Clock = Parser::Clock;
		const auto start = Clock::time_point { } + std::chrono::seconds (100);
		std::string output;
		Parser parser ("cloak.example", start);
		assert (parser.Feed ("NICK alice\r", output, start) == Result::ePending && output.empty ());
		assert (parser.Feed ("\nUSER alice localhost server :Alice Smith\r\n", output, start) == Result::eComplete);
		assert (output == "NICK alice\r\nUSER alice cloak.example server :Alice Smith\r\n");

		Parser trailing ("cloak.example", start);
		assert (trailing.Feed ("USER u h s :r\r\nJOIN #c\r\n", output, start) == Result::eComplete);
		assert (output == "USER u cloak.example s :r\r\nJOIN #c\r\n");

		Parser server ("cloak.example", start);
		assert (server.Feed ("NICK a\r\nSERVER irc.example\r\n", output, start) == Result::eComplete);
		assert (output == "NICK a\r\nSERVER irc.example\r\n");

		Parser bad ("cloak.example", start);
		assert (bad.Feed ("GET / HTTP/1.1\r\n", output, start) == Result::eRegistrationError);
		Parser badTorrent ("cloak.example", start);
		assert (badTorrent.Feed ("\023BitTorrent protocol\r\n", output, start) == Result::eRegistrationError);

		Parser tooLong ("cloak.example", start);
		assert (tooLong.Feed (std::string (1024, 'a') + "\r\n", output, start) == Result::eRegistrationError);

		Parser tooMany ("cloak.example", start);
		for (int i = 0; i < 10; ++i) assert (tooMany.Feed ("NICK a\r\n", output, start) == Result::ePending);
		assert (tooMany.Feed ("NICK a\r\n", output, start) == Result::eRegistrationError);

		Parser expiring ("cloak.example", start);
		assert (!expiring.Expired (start + std::chrono::seconds (29)));
		assert (expiring.Expired (start + std::chrono::seconds (30)));
		assert (expiring.Feed ("NICK a\r\n", output, start + std::chrono::seconds (30)) == Result::eTimeout);
	}

	// IRC options validation and deterministic Java-compatible cloaking.
	{
		Fixture localFixture;
		using Method = i2p::client::IRCServerMethod;
		Method method = Method::eUser;
		assert (i2p::client::ParseIRCServerMethod ("user", method) && method == Method::eUser);
		assert (i2p::client::ParseIRCServerMethod (" WEBIRC ", method) && method == Method::eWebirc);
		assert (!i2p::client::ParseIRCServerMethod ("other", method));

		i2p::client::IRCServerOptions options;
		std::string error;
		assert (i2p::client::ValidateIRCServerOptions (options, error));
		options.method = Method::eWebirc;
		assert (!i2p::client::ValidateIRCServerOptions (options, error));
		options.webircPassword = "fixture-pass";
		options.webircSpoofIP = "203.0.113.9";
		assert (i2p::client::ValidateIRCServerOptions (options, error));
		options.fakeHostname = "%x.i2p";
		assert (!i2p::client::ValidateIRCServerOptions (options, error));
		options.fakeHostname = "bad host";
		assert (!i2p::client::ValidateIRCServerOptions (options, error));
		options.fakeHostname = "%f.b32.i2p";
		options.webircSpoofIP = "not-an-ip";
		assert (!i2p::client::ValidateIRCServerOptions (options, error));
		options.webircSpoofIP = "127.0.0.1";
		options.webircPassword = "has space";
		assert (!i2p::client::ValidateIRCServerOptions (options, error));
		options.webircPassword = "fixture-pass";
		options.cloakKey = "bad\nline";
		assert (!i2p::client::ValidateIRCServerOptions (options, error));

		const auto keyA = i2p::client::DeriveIRCServerCloakKey (" passphrase ");
		const auto keyB = i2p::client::DeriveIRCServerCloakKey ("passphrase");
		const auto keyC = i2p::client::DeriveIRCServerCloakKey ("other");
		assert (keyA == keyB && keyA != keyC);
		std::array<uint8_t, 32> expectedKey { };
		unsigned int digestLength = 0;
		assert (EVP_Digest ("passphrase", 10, expectedKey.data (), &digestLength, EVP_sha256 (), nullptr) == 1
			&& digestLength == expectedKey.size ());
		assert (keyA == expectedKey);

		const auto identity = localFixture.destination->GetIdentity ();
		const auto hostF = i2p::client::FormatIRCServerCloakHost (*identity, keyA, "%f.b32.i2p");
		assert (hostF == identity->GetIdentHash ().ToBase32 () + ".b32.i2p");
		const auto hostC = i2p::client::FormatIRCServerCloakHost (*identity, keyA, "%c.i2p");
		assert (hostC.size () == 52 + 4 && hostC.ends_with (".i2p"));
		const auto otherHostC = i2p::client::FormatIRCServerCloakHost (*identity, keyC, "%c.i2p");
		assert (hostC != otherHostC);
		std::vector<uint8_t> cloakInput (identity->GetFullLen () + keyA.size ());
		assert (identity->ToBuffer (cloakInput.data (), identity->GetFullLen ()) == identity->GetFullLen ());
		std::memcpy (cloakInput.data () + identity->GetFullLen (), keyA.data (), keyA.size ());
		std::array<uint8_t, 32> cloakDigest { };
		assert (EVP_Digest (
					cloakInput.data (), cloakInput.size (), cloakDigest.data (), &digestLength, EVP_sha256 (), nullptr)
			== 1);
		const auto expectedC = i2p::data::ByteStreamToBase32 (cloakDigest.data (), cloakDigest.size ()) + ".i2p";
		assert (hostC == expectedC);
		const auto combined = i2p::client::FormatIRCServerCloakHost (*identity, keyA, "%f.%c.i2p");
		assert (combined.size () == 52 + 1 + 52 + 4);
		options.method = Method::eWebirc;
		options.cloakKey = "passphrase";
		options.fakeHostname = "%c.i2p";
		options.webircPassword = "fixture-pass";
		options.webircSpoofIP = "203.0.113.9";
		const auto webirc = i2p::client::FormatIRCServerWebIrcCommand (options, hostC);
		assert (webirc == "WEBIRC fixture-pass cgiirc " + hostC + " 203.0.113.9\r\n");
		options.webircPassword.clear ();
		assert (i2p::client::FormatIRCServerWebIrcCommand (options, hostC).empty ());
	}

	// Server registration failures write an IRC error reply before close.
	{
		Fixture localFixture;
		auto localDestination = localFixture.destination->GetStreamingDestination (0);
		if (!localDestination) localDestination = localFixture.destination->CreateStreamingDestination (0);
		assert (localDestination);
		auto owner = std::make_shared<i2p::client::I2PService> (localFixture.destination);
		owner->Start ();
		const boost::asio::ip::tcp::endpoint target (boost::asio::ip::address_v4::loopback (), 8084);
		auto makeStream = [&] ()
		{
			auto stream = std::make_shared<i2p::stream::Stream> (localFixture.service, localDestination);
			i2p::stream::StreamingRegistrationTestAccess::SetRemoteIdentity (
				stream, localFixture.destination->GetIdentity ());
			return stream;
		};
		i2p::client::IRCServerOptions options;
		const std::string bad = "GET / HTTP/1.1\r\n";

		auto badConnection = std::make_shared<RecordingIRCConnection> (owner, makeStream (), target, options);
		assert (owner->AddHandler (badConnection));
		badConnection->Write (reinterpret_cast<const uint8_t *> (bad.data ()), bad.size ());
		assert (badConnection->sentToStream.find (":ircserver.i2p 499 you :Bad registration.\r\n")
			!= badConnection->sentToStream.npos);

		auto timeoutConnection = std::make_shared<RecordingIRCConnection> (owner, makeStream (), target, options);
		assert (owner->AddHandler (timeoutConnection));
		timeoutConnection->ExpireRegistrationForTesting ();
		assert (timeoutConnection->sentToStream.find (":ircserver.i2p 499 you :Timeout registering.\r\n")
			!= timeoutConnection->sentToStream.npos);

		auto eofConnection = std::make_shared<RecordingIRCConnection> (owner, makeStream (), target, options);
		assert (owner->AddHandler (eofConnection));
		eofConnection->EndConnectionForTesting ();
		assert (eofConnection->sentToStream.find (":ircserver.i2p 499 you :EOF while registering.\r\n")
			!= eofConnection->sentToStream.npos);
		eofConnection->Terminate ();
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
		try
		{
			(void)i2p::proxy::UserAgentPolicy ("", "default", false);
		}
		catch (const std::invalid_argument &)
		{
			refused = true;
		}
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
		TCP::acceptor conflict (fixture.service, TCP::endpoint (boost::asio::ip::address_v4::loopback (), 0), false);
		const auto endpoint = conflict.local_endpoint ();
		auto paired = std::make_shared<Tunnel> (
			"paired", "127.0.0.1", 80, fixture.destination, "", 0, false, true, endpoint.port ());
		bool refused = false;
		try
		{
			paired->Start ();
		}
		catch (const boost::system::system_error &)
		{
			refused = true;
		}
		assert (refused && !paired->IsRunning () && !paired->HasBoundProxy ());
		assert (!defaultDestination->IsAcceptorSet ());
		conflict.close ();
		// Fail on the second listener, after binding the proxy.
		auto sibling = std::make_shared<I2PServerTunnel> ("sibling", "127.0.0.1", 8080, fixture.destination);
		sibling->Start ();
		refused = false;
		try
		{
			paired->Start ();
		}
		catch (const std::runtime_error &)
		{
			refused = true;
		}
		assert (refused && !paired->IsRunning () && !paired->HasBoundProxy ());
		assert (sibling->IsRunning () && defaultDestination->IsAcceptorSet ());
		struct CopyFailure
		{
			CopyFailure () = default;
			CopyFailure (CopyFailure &&) noexcept = default;
			CopyFailure (const CopyFailure &) { throw std::runtime_error ("acceptor copy"); }
			void operator() (std::shared_ptr<i2p::stream::Stream>) const { }
		};
		const i2p::stream::StreamingDestination::Acceptor failing { CopyFailure { } };
		const auto tokenBeforeFailure = defaultDestination->GetAcceptorToken ();
		refused = false;
		try
		{
			defaultDestination->SetAcceptor (failing);
		}
		catch (const std::runtime_error &)
		{
			refused = true;
		}
		assert (refused && defaultDestination->IsAcceptorSet ());
		assert (tokenBeforeFailure != 0);
		assert (defaultDestination->GetAcceptorToken () == tokenBeforeFailure);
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

		auto reflected
			= std::make_shared<Tunnel> ("reflected", "127.0.0.1", 80, fixture.destination, "", 0, false, true, 80);
		bool invalid = false;
		try
		{
			reflected->Start ();
		}
		catch (const std::invalid_argument &)
		{
			invalid = true;
		}
		assert (invalid && !reflected->IsRunning () && !reflected->HasBoundProxy ());
	}

	// Missing peer identity must fail before WEBIRC formatting (including
	// local_endpoint()) or USER rewriting, and before an upstream connect.
	{
		auto owner = std::make_shared<i2p::client::I2PService> (fixture.destination);
		owner->Start ();
		auto stream = std::make_shared<i2p::stream::Stream> (fixture.service, defaultDestination);
		assert (!stream->GetRemoteIdentity ());
		const boost::asio::ip::tcp::endpoint target (boost::asio::ip::address_v4::loopback (), 8083);
		const uint8_t user[] = "USER test local server :test\r\n";
		for (const auto & password : { std::string { }, std::string { "fixture-only" } })
		{
			auto connection = std::make_shared<InspectableIRCConnection> (owner, stream, target, password);
			assert (owner->AddHandler (connection));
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
		assert (owner->AddHandler (connection));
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
	assert (tunnel->AddHandler (prior));
	assert (tunnel->ReplaceHandler (prior, first));
	assert (!tunnel->ReplaceHandler (prior, second));
	assert (tunnel->AddHandler (second));
	assert (tunnel->GetNumHandlers () == 2);
	assert (tunnel->IsInUse ());

	tunnel->Stop ();
	assert (first->terminations == 1);
	assert (second->terminations == 1);
	assert (tunnel->GetNumHandlers () == 0);
	assert (!tunnel->IsRunning ());
	assert (!defaultDestination->IsAcceptorSet ());
	auto refused = std::make_shared<CountingHandler> (tunnel);
	assert (!tunnel->AddHandler (refused));
	assert (refused->terminations == 0 && tunnel->GetNumHandlers () == 0);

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
	assert (tunnel->AddHandler (kept));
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

	// Two defaultacceptor tunnels own distinct registrations.
	// Stopping the displaced tunnel keeps the successor's acceptor
	// and policy; stopping the owner removes its own registration
	// and policy.
	{
		assert (!defaultDestination->IsAcceptorSet ());
		i2p::data::IdentHash peer;
		peer.Fill (0x33);
		const auto allowAll = i2p::client::FilterDefinition::AllowAll ();
		const auto denyAll = i2p::client::FilterDefinition::DenyAll ();
		auto first = std::make_shared<i2p::client::I2PServerTunnelHTTP> (
			"default-owner", "127.0.0.1", 8085, fixture.destination, "", 9401, false);
		first->SetDefaultAcceptor (true);
		first->SetAccessFilter (denyAll, "drop");
		first->Start ();
		assert (first->IsRunning ());
		auto firstPort = destination.GetStreamingDestination (9401);
		assert (firstPort && firstPort->IsAcceptorSet ());
		auto firstDefaultToken = defaultDestination->GetAcceptorToken ();
		assert (firstDefaultToken != 0);
		assert (defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eDrop);
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eDrop);
		assert (!defaultDestination->IsHTTPRejectionPredicateSet ());

		auto second = std::make_shared<i2p::client::I2PServerTunnelHTTP> (
			"default-successor", "127.0.0.1", 8086, fixture.destination, "", 9402, false);
		second->SetDefaultAcceptor (true);
		second->SetAccessFilter (allowAll, "http");
		second->Start ();
		assert (second->IsRunning ());
		auto secondPort = destination.GetStreamingDestination (9402);
		assert (secondPort && secondPort->IsAcceptorSet ());
		auto secondPortToken = secondPort->GetAcceptorToken ();
		auto secondDefaultToken = defaultDestination->GetAcceptorToken ();
		assert (secondDefaultToken != 0 && secondDefaultToken != firstDefaultToken);
		assert (defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eAllow);
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eDrop);
		assert (defaultDestination->IsHTTPRejectionPredicateSet ());

		first->Stop ();
		assert (!first->IsRunning ());
		assert (!firstPort->IsAcceptorSet ());
		assert (defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == secondDefaultToken);
		assert (defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eAllow);
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eDrop);
		assert (defaultDestination->IsHTTPRejectionPredicateSet ());
		assert (secondPort->IsAcceptorSet ());
		assert (secondPort->GetAcceptorToken () == secondPortToken);

		second->Stop (true);
		assert (!secondPort->IsAcceptorSet ());
		assert (!defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == 0);
		assert (!defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eReset);
		assert (!defaultDestination->IsHTTPRejectionPredicateSet ());

		second->Start ();
		assert (second->IsRunning ());
		auto restartedToken = defaultDestination->GetAcceptorToken ();
		assert (restartedToken != 0 && restartedToken != secondDefaultToken);
		assert (defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->IsHTTPRejectionPredicateSet ());
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eAllow);

		first->Start ();
		assert (first->IsRunning ());
		auto firstRestartToken = defaultDestination->GetAcceptorToken ();
		assert (firstRestartToken != 0 && firstRestartToken != restartedToken);
		assert (firstPort->IsAcceptorSet ());
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eDrop);
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eDrop);
		assert (!defaultDestination->IsHTTPRejectionPredicateSet ());

		second->Stop ();
		assert (!secondPort->IsAcceptorSet ());
		assert (defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == firstRestartToken);
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eDrop);
		assert (!defaultDestination->IsHTTPRejectionPredicateSet ());

		first->Stop ();
		assert (!defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == 0);
		assert (!defaultDestination->IsAdmissionPredicateSet ());
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eReset);
	}

	// An armed one-shot acceptor survives stopping a persistent
	// tunnel, and a failed start rollback leaves another owner's
	// token and policy.
	{
		assert (!defaultDestination->IsAcceptorSet ());
		i2p::data::IdentHash peer;
		peer.Fill (0x44);
		int armedStreams = 0;
		auto armedToken = defaultDestination->AcceptOnce (
			[&] (std::shared_ptr<i2p::stream::Stream> stream)
			{
				if (stream) ++armedStreams;
			});
		assert (armedToken != 0);
		auto owner
			= std::make_shared<I2PServerTunnel> ("armed-owner", "127.0.0.1", 8087, fixture.destination, 0, false);
		owner->SetAccessFilter (i2p::client::FilterDefinition::DenyAll (), "drop");
		owner->Start ();
		assert (owner->IsRunning ());
		auto persistentToken = defaultDestination->GetAcceptorToken ();
		assert (persistentToken != 0 && persistentToken != armedToken);
		assert (defaultDestination->IsAdmissionPredicateSet ());
		owner->Stop ();
		assert (defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == 0);
		assert (defaultDestination->GetNumArmedAcceptorsForTesting () == 1);
		assert (!defaultDestination->IsAdmissionPredicateSet ());
		assert (armedStreams == 0);
		assert (defaultDestination->RemoveAcceptor (armedToken));
		assert (!defaultDestination->IsAcceptorSet ());

		auto winner = std::make_shared<I2PServerTunnel> ("winner", "127.0.0.1", 8088, fixture.destination, 0, false);
		winner->SetAccessFilter (i2p::client::FilterDefinition::AllowAll (), "reset");
		winner->Start ();
		auto winnerToken = defaultDestination->GetAcceptorToken ();
		assert (winnerToken != 0);
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eAllow);
		auto loser = std::make_shared<I2PServerTunnel> ("loser", "127.0.0.1", 8089, fixture.destination, 0, false);
		loser->SetAccessFilter (i2p::client::FilterDefinition::DenyAll (), "drop");
		bool loserRefused = false;
		try
		{
			loser->Start ();
		}
		catch (const std::runtime_error &)
		{
			loserRefused = true;
		}
		assert (loserRefused && !loser->IsRunning ());
		assert (defaultDestination->IsAcceptorSet ());
		assert (defaultDestination->GetAcceptorToken () == winnerToken);
		assert (defaultDestination->EvaluateAdmissionForTesting (peer) == i2p::stream::StreamAdmission::eAllow);
		assert (defaultDestination->GetRejectionAction () == i2p::stream::StreamAdmission::eReset);
		winner->Stop ();
		assert (!defaultDestination->IsAcceptorSet ());
	}

	// delayOpen suspends only an exclusive private client destination's
	// pool before the listener starts, resumes on the first local
	// connection, and restores demand on stop. Idle policies must not arm
	// a wait while suspended; shared destinations stay active and bind
	// failures roll back the suspension.
	{
		using Access = i2p::client::I2PServiceReadinessTestAccess;
		struct NoReuseClient final : i2p::client::I2PClientTunnel
		{
			using I2PClientTunnel::I2PClientTunnel;
			bool ReuseAddress () const override { return false; }
		};
		Fixture local;
		auto tunnel = std::make_shared<i2p::client::I2PClientTunnel> (
			"delay", "example.i2p", "127.0.0.1", 0, local.destination, 80);
		tunnel->SetDelayOpen (true);
		assert (tunnel->DelayOpen () && !tunnel->IsDelayOpenPending ());
		tunnel->SetKeepAliveInterval (60);
		tunnel->SetReduceIdleTime (30000);
		tunnel->SetCloseIdleTime (60000);
		tunnel->Start ();
		assert (tunnel->IsRunning () && tunnel->IsDelayOpenPending ());
		auto pool = local.destination->GetTunnelPool ();
		assert (pool && pool->GetDemand () == i2p::tunnel::PoolDemand::Suspended);
		assert (!Access::HasIdleWait (*tunnel));
		bool refused = false;
		try
		{
			tunnel->SetDelayOpen (false);
		}
		catch (const std::invalid_argument &)
		{
			refused = true;
		}
		assert (refused && tunnel->DelayOpen ());
		tunnel->ActivateForLocalConnection ();
		assert (!tunnel->IsDelayOpenPending ());
		assert (pool->GetDemand () == i2p::tunnel::PoolDemand::Active);
		tunnel->UpdateLastActivityTime ();
		assert (Access::HasIdleWait (*tunnel));
		tunnel->ActivateForLocalConnection (); // idempotent
		tunnel->Stop ();
		tunnel->Start ();
		assert (tunnel->IsDelayOpenPending ());
		assert (pool->GetDemand () == i2p::tunnel::PoolDemand::Suspended);
		assert (!Access::HasIdleWait (*tunnel));
		tunnel->Stop ();
		assert (!tunnel->IsDelayOpenPending ());
		assert (pool->GetDemand () == i2p::tunnel::PoolDemand::Active);
		assert (!Access::HasIdleWait (*tunnel));

		// A shared destination cannot be suspended safely.
		auto holder = std::make_shared<i2p::client::I2PService> (local.destination);
		auto sharedTunnel = std::make_shared<i2p::client::I2PClientTunnel> (
			"delay-shared", "example.i2p", "127.0.0.1", 0, local.destination, 80);
		sharedTunnel->SetDelayOpen (true);
		sharedTunnel->Start ();
		assert (sharedTunnel->IsRunning () && !sharedTunnel->IsDelayOpenPending ());
		assert (pool->GetDemand () == i2p::tunnel::PoolDemand::Active);
		sharedTunnel->Stop ();
		holder.reset ();

		// A bind failure rolls back the pending suspension.
		Fixture failureFixture;
		boost::asio::ip::tcp::acceptor blocker (failureFixture.service,
			boost::asio::ip::tcp::endpoint (boost::asio::ip::address_v4::loopback (), 0), false);
		const auto blockedPort = blocker.local_endpoint ().port ();
		auto failing = std::make_shared<NoReuseClient> (
			"delay-bind", "example.i2p", "127.0.0.1", blockedPort, failureFixture.destination, 80);
		failing->SetDelayOpen (true);
		bool bindRefused = false;
		try
		{
			failing->Start ();
		}
		catch (const boost::system::system_error &)
		{
			bindRefused = true;
		}
		assert (bindRefused && !failing->IsRunning () && !failing->IsDelayOpenPending ());
		auto failurePool = failureFixture.destination->GetTunnelPool ();
		assert (failurePool && failurePool->GetDemand () == i2p::tunnel::PoolDemand::Active);
		blocker.close ();
	}

	return 0;
}

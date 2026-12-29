/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test sam stream lifecycle.
 *
 * Exercises SAM session state: bounded synchronized accept-queue
 * transfer, FIFO and concurrent producers, over loopback UDP only,
 * serialized datagram sends with handler-owned buffers, and a
 * singleThread=false destination whose Stream executor mutates state
 * while the SAM executor polls, closes and drains it.
 *
 */

#include <algorithm>
#include <atomic>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio.hpp>
#include <openssl/sha.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509v3.h>
#include "I2CP.h"

#include "SAM.h"
#include "ClientContext.h"
#include "Config.h"
#include "Crypto.h"
#include "Modern.h"

namespace i2p::stream
{
struct StreamReceiveTestAccess
{
	static void Restore (Stream & stream, const uint8_t * data, size_t len) { stream.PushBackReceived (data, len); }
	static void SetIdentity (Stream & stream, std::shared_ptr<const i2p::data::IdentityEx> identity)
	{
		stream.m_RemoteIdentity = std::move (identity);
	}
	static void QueueSend (Stream & stream, size_t len)
	{
		stream.m_SendBuffer.Add (std::make_shared<SendBuffer> (len));
	}
	static void ClearSend (Stream & stream) { stream.m_SendBuffer.CleanUp (); }
};
}

namespace i2p::client
{
struct SAMDatagramTestAccess
{
	static bool Replace (SAMBridge & bridge, std::string_view records)
	{
		LocalClientAuth candidate (LocalClientAuth::Service::SAM, records);
		return bridge.ApplyAccounts (candidate);
	}

	static auto Register (SAMBridge & bridge, LocalClientAuth::Principal id, SAMSocketType type)
	{
		auto socket = std::make_shared<SAMSocket> (bridge);
		socket->m_Principal.store (id);
		socket->SetSocketType (type);
		bridge.AddSocket (socket);
		return socket;
	}

	static void Post (SAMSocket & socket)
	{
		const uint8_t payload = 1;
		socket.HandleI2PRawDatagramReceive ("test", 42, 0, 0, &payload, 1);
	}

	static bool HasWrites (const SAMSocket & socket) { return !socket.m_WriteQueue.empty (); }

	static void ConfigureAcceptor (SAMSocket & socket, std::string_view id, uint16_t port)
	{
		socket.SetID (id);
		socket.m_ListenPort = port;
		socket.SetSocketType (SAMSocketType::eSAMSocketTypeAcceptor);
	}

	static void ConfigureSession (SAMSocket & socket, std::string_view id)
	{
		socket.SetID (id);
		socket.SetSocketType (SAMSocketType::eSAMSocketTypeSession);
	}

	static void OpenSocket (SAMSocket & socket)
	{
		boost::system::error_code ec;
		socket.m_Socket.open (boost::asio::ip::tcp::v4 (), ec);
		assert (!ec);
	}

	static void AcceptOnService (SAMSocket & socket, std::shared_ptr<i2p::stream::Stream> stream)
	{
		socket.HandleI2PAcceptOnService (std::move (stream));
	}

	static bool ArmAcceptorOnService (
		const std::shared_ptr<SAMSession> & session, const std::shared_ptr<SAMSocket> & socket)
	{
		return SAMSocket::ArmAcceptorOnService (session, socket);
	}

	static i2p::stream::StreamingDestination::AcceptorToken ArmedToken (const SAMSocket & socket)
	{
		return socket.m_ArmedAcceptorToken;
	}

	static bool HasArmedDestination (const SAMSocket & socket) { return !socket.m_ArmedAcceptorDestination.expired (); }

	static void SetArmedAcceptor (SAMSocket & socket,
		const std::shared_ptr<i2p::stream::StreamingDestination> & destination,
		i2p::stream::StreamingDestination::AcceptorToken token)
	{
		socket.m_ArmedAcceptorDestination = destination;
		socket.m_ArmedAcceptorToken = token;
	}

	static void AttachStream (SAMSocket & socket, std::shared_ptr<i2p::stream::Stream> stream)
	{
		socket.m_SocketType = SAMSocketType::eSAMSocketTypeStream;
		socket.m_Stream = std::move (stream);
	}

	static void CallI2PReceive (SAMSocket & socket) { socket.I2PReceive (); }

	static void ForwardDirect (SAMSocket & socket, std::string_view params) { socket.ProcessStreamForward (params); }
};
}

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

struct SamTestClient
{
	boost::asio::ip::tcp::socket socket;
	std::string pending;

	SamTestClient (boost::asio::io_context & io, boost::asio::ip::tcp::endpoint endpoint)
		: socket (io)
	{
		socket.connect (endpoint);
		socket.non_blocking (true);
	}

	void Write (std::string_view data)
	{
		socket.non_blocking (false);
		boost::asio::write (socket, boost::asio::buffer (data.data (), data.size ()));
		socket.non_blocking (true);
	}

	std::string ReadLine ()
	{
		auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		for (;;)
		{
			const auto newline = pending.find ('\n');
			if (newline != std::string::npos)
			{
				std::string line = pending.substr (0, newline + 1);
				pending.erase (0, newline + 1);
				return line;
			}
			assert (std::chrono::steady_clock::now () < deadline);
			std::array<char, 512> bytes { };
			boost::system::error_code ec;
			const auto size = socket.read_some (boost::asio::buffer (bytes), ec);
			if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
			{
				std::this_thread::sleep_for (std::chrono::milliseconds (5));
				continue;
			}
			if (ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset) break;
			assert (!ec);
			pending.append (bytes.data (), size);
			assert (pending.size () < 8192);
		}
		const auto newline = pending.find ('\n');
		assert (newline != std::string::npos);
		std::string line = pending.substr (0, newline + 1);
		pending.erase (0, newline + 1);
		return line;
	}

	void Handshake ()
	{
		Write ("HELLO VERSION\n");
		assert (ReadLine ().starts_with ("HELLO REPLY RESULT=OK"));
	}
};

template <typename F> void RunOnService (boost::asio::io_context & service, F && fn)
{
	auto done = std::make_shared<std::promise<void>> ();
	auto future = done->get_future ();
	boost::asio::post (service,
		[done, fn = std::forward<F> (fn)] () mutable
		{
			fn ();
			done->set_value ();
		});
	assert (future.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
}

template <typename F> void RunOnSAMService (SAMBridge & bridge, F && fn)
{
	RunOnService (bridge.GetService (), std::forward<F> (fn));
}

std::string Verifier (const std::string & prefix, const std::string & token)
{
	const auto text = prefix + token;
	std::array<unsigned char, 32> hash { };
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

void TestListenerTLS ()
{
	using namespace boost::asio;
	using Service = LocalClientAuth::Service;
	auto rejected = [] (auto create)
	{
		try
		{
			create ();
		}
		catch (const std::invalid_argument &)
		{
			return true;
		}
		return false;
	};
	assert (rejected ([] { SAMBridge bridge ("0.0.0.0", 0, 0, true); }));
	assert (rejected ([] { I2CPServer server ("0.0.0.0", 0, true); }));

	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) > 0);
	assert (EVP_PKEY_CTX_set_rsa_keygen_bits (generator.get (), 2048) > 0);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) > 0);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (raw, EVP_PKEY_free);
	std::unique_ptr<X509, decltype (&X509_free)> cert (X509_new (), X509_free);
	assert (cert && X509_set_version (cert.get (), 2) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (cert.get ()), 1) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (cert.get ()), -3600));
	assert (X509_gmtime_adj (X509_getm_notAfter (cert.get ()), 3600));
	assert (X509_set_pubkey (cert.get (), key.get ()) == 1);
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> name (X509_NAME_new (), X509_NAME_free);
	const unsigned char cn[] = "backend.example";
	assert (name && X509_NAME_add_entry_by_txt (name.get (), "CN", MBSTRING_ASC, cn, -1, -1, 0) == 1);
	assert (X509_set_subject_name (cert.get (), name.get ()) == 1);
	assert (X509_set_issuer_name (cert.get (), name.get ()) == 1);
	char sans[] = "DNS:backend.example,IP:127.0.0.1,IP:::1";
	std::unique_ptr<X509_EXTENSION, decltype (&X509_EXTENSION_free)> ext (
		X509V3_EXT_nconf_nid (nullptr, nullptr, NID_subject_alt_name, sans), X509_EXTENSION_free);
	assert (ext && X509_add_ext (cert.get (), ext.get (), -1) == 1);
	assert (X509_sign (cert.get (), key.get (), EVP_sha256 ()) > 0);
	std::unique_ptr<BIO, decltype (&BIO_free)> chain (BIO_new (BIO_s_mem ()), BIO_free);
	std::unique_ptr<BIO, decltype (&BIO_free)> secret (BIO_new (BIO_s_mem ()), BIO_free);
	assert (chain && PEM_write_bio_X509 (chain.get (), cert.get ()) == 1);
	assert (secret && PEM_write_bio_PrivateKey (secret.get (), key.get (), nullptr, nullptr, 0, nullptr, nullptr) == 1);
	auto pem = [] (BIO * bio)
	{
		char * data = nullptr;
		const auto length = BIO_get_mem_data (bio, &data);
		assert (length > 0);
		return std::string_view (data, static_cast<size_t> (length));
	};
	auto identity = [&] (Service service)
	{ return std::make_shared<LocalClientTLS> (service, pem (chain.get ()), pem (secret.get ())); };
	bool invalid = false;
	try
	{
		LocalClientTLS bad (Service::SAM, pem (chain.get ()), "invalid");
	}
	catch (const std::runtime_error &)
	{
		invalid = true;
	}
	assert (invalid);

	auto samTLS = identity (Service::SAM);
	{
		const std::string token (64, 'b');
		auto policy = std::make_shared<LocalClientAuth> (Service::SAM, Verifier ("sam:one:", token));
		SAMBridge secured ("127.0.0.1", 0, 0, true, policy, samTLS);
		assert (SAMDatagramTestAccess::Replace (secured, Verifier ("sam:two:", token)));
		assert (secured.RequiresTLS () && secured.RequiresAuthentication () && !policy->Verify ("one", token));
		assert (policy->Verify ("two", token) > 1);
	}
	assert (rejected ([&] { SAMBridge bridge ("0.0.0.0", 0, 0, true, nullptr, samTLS); }));
	assert (rejected ([&] { I2CPServer server ("127.0.0.1", 0, true, nullptr, true, samTLS); }));
	SAMBridge bridge ("127.0.0.1", 0, 0, true, nullptr, samTLS);
	I2CPServer server ("127.0.0.1", 0, true, nullptr, true, identity (Service::I2CP));
	assert (server.RequiresTLS () && server.IsCertificateCurrent ());
	assert (bridge.RequiresTLS () && bridge.IsCertificateCurrent ());
	auto sam = bridge.GetEndpoint ();
	bridge.Start ();
	server.Start ();
	ssl::context trust (ssl::context::tls_client);
	trust.set_verify_mode (ssl::verify_peer);
	assert (X509_STORE_add_cert (SSL_CTX_get_cert_store (trust.native_handle ()), cert.get ()) == 1);
	// Exercise the real TLS acceptor without an I2P peer. Hold
	// destination readiness so only a completed local handshake
	// can enter the second phase.
	{
		io_context reactor;
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto local = std::make_shared<ClientDestination> (reactor, keys, false);
		auto credentials = std::make_shared<TunnelListenerTLS> (pem (chain.get ()), pem (secret.get ()));
		const auto observed = credentials->Certificate ();
		assert (observed.current && observed.expiresSoon && observed.fingerprint.size () == 64);
		assert (observed.fingerprint == i2p::data::TrustEntry::Observe (cert.get ()).fingerprint);
		auto listener = std::make_shared<I2PClientTunnel> (
			"tls", local->GetIdentHash ().ToBase32 () + ".b32.i2p", "127.0.0.1", 0, local, 80);
		listener->SetConnectTimeout (60);
		listener->SetListenerTLS (credentials);
		listener->Start ();
		assert (rejected ([&] { listener->SetListenerTLS (credentials); }));
		const auto endpoint = listener->GetLocalEndpoint ();
		auto await = [&] (auto ready, int seconds)
		{
			const auto end = std::chrono::steady_clock::now () + std::chrono::seconds (seconds);
			while (!ready () && std::chrono::steady_clock::now () < end) reactor.run_one_until (end);
			assert (ready ());
		};
		{
			ip::tcp::socket plain (reactor);
			plain.connect (endpoint);
			await ([&] { return listener->GetNumHandlers () == 1; }, 5);
			write (plain, buffer ("GET / HTTP/1.0\r\n\r\n", 18));
			await ([&] { return listener->GetNumHandlers () == 0; }, 5);
		}
		{
			ip::tcp::socket stalled (reactor);
			stalled.connect (endpoint);
			await ([&] { return listener->GetNumHandlers () == 1; }, 5);
			await ([&] { return listener->GetNumHandlers () == 0; }, 20);
		}
		ssl::stream<ip::tcp::socket> client (reactor, trust);
		client.next_layer ().connect (endpoint);
		bool negotiated = false;
		client.async_handshake (ssl::stream_base::client,
			[&] (auto ec)
			{
				assert (!ec);
				negotiated = true;
			});
		await ([&] { return negotiated; }, 5);

		// Hold the established handler through rotation. Only a
		// fresh connection may use the replacement key and leaf.
		EVP_PKEY * replacementKey = nullptr;
		assert (EVP_PKEY_keygen (generator.get (), &replacementKey) > 0);
		std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> nextKey (replacementKey, EVP_PKEY_free);
		std::unique_ptr<X509, decltype (&X509_free)> nextLeaf (X509_dup (cert.get ()), X509_free);
		assert (nextLeaf && ASN1_INTEGER_set (X509_get_serialNumber (nextLeaf.get ()), 2) == 1);
		assert (X509_set_pubkey (nextLeaf.get (), nextKey.get ()) == 1);
		assert (X509_sign (nextLeaf.get (), nextKey.get (), EVP_sha256 ()) > 0);
		std::unique_ptr<BIO, decltype (&BIO_free)> nextChain (BIO_new (BIO_s_mem ()), BIO_free);
		std::unique_ptr<BIO, decltype (&BIO_free)> nextSecret (BIO_new (BIO_s_mem ()), BIO_free);
		assert (nextChain && PEM_write_bio_X509 (nextChain.get (), nextLeaf.get ()) == 1);
		assert (nextSecret
			&& PEM_write_bio_PrivateKey (nextSecret.get (), nextKey.get (), nullptr, nullptr, 0, nullptr, nullptr)
				== 1);
		bool mismatch = false;
		try
		{
			(void)TunnelListenerTLS (pem (nextChain.get ()), pem (secret.get ()));
		}
		catch (const std::runtime_error &)
		{
			mismatch = true;
		}
		assert (mismatch && listener->ListenerTLS () == credentials);
		auto next = std::make_shared<TunnelListenerTLS> (pem (nextChain.get ()), pem (nextSecret.get ()));
		assert (next->ChainStamp () != credentials->ChainStamp ());
		assert (listener->RotateListenerTLS (credentials, next));
		assert (!listener->RotateListenerTLS (credentials, credentials));
		assert (listener->ListenerTLS () == next);
		std::weak_ptr<TunnelListenerTLS> original = credentials;
		credentials.reset ();
		assert (!original.expired ());
		ssl::context nextTrust (ssl::context::tls_client);
		nextTrust.set_verify_mode (ssl::verify_peer);
		assert (X509_STORE_add_cert (SSL_CTX_get_cert_store (nextTrust.native_handle ()), nextLeaf.get ()) == 1);
		ssl::stream<ip::tcp::socket> renewed (reactor, nextTrust);
		renewed.next_layer ().connect (endpoint);
		bool newHandshake = false;
		renewed.async_handshake (ssl::stream_base::client,
			[&] (auto ec)
			{
				assert (!ec);
				newHandshake = true;
			});
		await ([&] { return newHandshake; }, 5);
		assert (!original.expired () && listener->GetNumHandlers () == 2);
		ip::tcp::socket pending (reactor);
		pending.connect (endpoint);
		await ([&] { return listener->GetNumHandlers () == 3; }, 5);
		std::jthread stopping ([listener] { listener->Stop (); });
		reactor.run_for (std::chrono::seconds (3));
		stopping.join ();
		assert (!listener->GetNumHandlers ());
		assert (!listener->RotateListenerTLS (next, next));
		local->Stop ();
	}
	auto exchange = [&] (ip::tcp::endpoint ep, std::string_view request, size_t expected)
	{
		io_context io;
		ssl::stream<ip::tcp::socket> client (io, trust);
		client.next_layer ().connect (ep);
		std::string reply (expected, '\0');
		bool received = false;
		client.async_handshake (ssl::stream_base::client,
			[&] (auto ec)
			{
				assert (!ec);
				async_write (client, buffer (request.data (), request.size ()),
					[&] (auto sent, size_t)
					{
						assert (!sent);
						async_read (client, buffer (reply),
							[&] (auto readError, size_t size)
							{
								assert (!readError && size == expected);
								received = true;
							});
					});
			});
		io.run_for (std::chrono::seconds (10));
		assert (received);
		return reply;
	};
	constexpr std::string_view ok = "HELLO REPLY RESULT=OK";
	assert (exchange (sam, "HELLO VERSION\n", ok.size ()) == ok);
	const std::array<char, 6> getDate { I2CP_PROTOCOL_BYTE, 0, 0, 0, 0, I2CP_GET_DATE_MESSAGE };
	assert (exchange (server.GetEndpoint (), { getDate.data (), getDate.size () }, 5)[4] == I2CP_SET_DATE_MESSAGE);
	server.Stop ();
	auto idle = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (bridge.GetControlConnectionCount () && std::chrono::steady_clock::now () < idle)
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	assert (!bridge.GetControlConnectionCount ());
	io_context io;
	ip::tcp::socket partial (io);
	partial.connect (sam);
	write (partial, buffer ("\x16", 1));
	auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!bridge.GetControlConnectionCount () && std::chrono::steady_clock::now () < deadline)
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	assert (bridge.GetControlConnectionCount ());
	bridge.Stop ();
	assert (!bridge.GetControlConnectionCount ());
	std::array<char, 1> trailing { };
	bool closed = false;
	partial.async_read_some (buffer (trailing), [&] (const boost::system::error_code & ec, size_t count)
		{ closed = !count && (ec == error::eof || ec == error::connection_reset || ec == error::connection_aborted); });
	io.run_for (std::chrono::seconds (5));
	assert (closed);
}

void TestSAMRotation ()
{
	using Access = SAMDatagramTestAccess;
	using Type = SAMSocketType;
	const std::string oldToken (64, 'a'), otherToken (64, 'b'), freshToken (64, 'c');
	const auto first = Verifier ("sam:one:", oldToken);
	const auto second = Verifier ("sam:two:", otherToken);
	auto policy = std::make_shared<LocalClientAuth> (LocalClientAuth::Service::SAM, first + second);
	SAMBridge bridge ("127.0.0.1", 0, 0, true, policy);
	assert (!bridge.RequestAccountReload ());
	auto session = std::make_shared<TestSession> (bridge);
	session->principal = policy->Verify ("one", oldToken);
	assert (bridge.AddSession (session));
	auto accept = Access::Register (bridge, session->principal, Type::eSAMSocketTypeAcceptor);
	auto stream = Access::Register (bridge, session->principal, Type::eSAMSocketTypeStream);
	auto other = Access::Register (bridge, policy->Verify ("two", otherToken), Type::eSAMSocketTypeStream);
	assert (Access::Replace (bridge, second + first));
	assert (bridge.AccountRevision () == 1 && bridge.AccountCount () == 2);
	assert (policy->Verify ("one", oldToken) == session->principal && policy->Verify ("two", otherToken) == 2);
	bool refused = false;
	try
	{
		Access::Replace (bridge, second + second);
	}
	catch (const std::runtime_error &)
	{
		refused = true;
	}
	assert (refused && bridge.AccountRevision () == 1);
	assert (bridge.FindSession ("test", session->principal) == session);
	assert (Access::Replace (bridge, second + Verifier ("sam:one:", freshToken)));
	assert (accept->GetSocketType () == Type::eSAMSocketTypeTerminated);
	assert (stream->GetSocketType () == Type::eSAMSocketTypeTerminated);
	assert (other->GetSocketType () == Type::eSAMSocketTypeStream);
	assert (!bridge.FindSession ("test", session->principal) && !bridge.AddSession (session));
	assert (!policy->Verify ("one", oldToken));
	const auto fresh = policy->Verify ("one", freshToken);
	assert (fresh && fresh != session->principal);
	assert (Access::Replace (bridge, second) && !policy->Active (fresh));
	assert (Access::Replace (bridge, first + second));
	assert (policy->Verify ("one", oldToken) != session->principal);
	assert (policy->Verify ("two", otherToken) == 2);
	bridge.Stop ();
	assert (!bridge.RequestAccountReload ());
}

void TestSAMAuth ()
{
	const std::string token (64, 'b');
	auto first = Verifier ("sam:one:", token);
	auto policy = std::make_shared<LocalClientAuth> (
		LocalClientAuth::Service::SAM, first + Verifier ("sam:two:", std::string (64, 'c')));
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
			std::array<char, 256> bytes { };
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
	for (unsigned i = 0; i < LocalClientAuth::MaxFailures; ++i) assert (!policy->Verify ("one", { }));
	assert (!policy->Verify ("one", token));
}

void TestSAMUnknownCommands ()
{
	using namespace boost::asio;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		const auto connected = bridge.ListSockets ("");
		assert (connected.size () == 1);
		assert (connected.front ()->GetConnectedPeer () == client.socket.local_endpoint ());
		client.Write ("bogus op DESTINATION=privatekeymaterial PASSWORD=hunter2\nPING\n");
		const auto first = client.ReadLine ();
		assert (first == "BOGUS STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
		assert (first.find ("privatekeymaterial") == std::string::npos);
		assert (first.find ("PASSWORD") == std::string::npos);
		assert (first.find ("hunter2") == std::string::npos);
		assert (client.ReadLine () == "PONG\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("SESSION\nSESSION   \nPING\n");
		assert (client.ReadLine ()
			== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
			   "for help\"\n");
		assert (client.ReadLine ()
			== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"unknown command or missing subcommand, enter HELP "
			   "for help\"\n");
		assert (client.ReadLine () == "PONG\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		std::string line = "evil";
		line.push_back ('\x1b');
		line += "word op SECRET=value\nPING\n";
		client.Write (line);
		const auto first = client.ReadLine ();
		assert (first == "SAM STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
		assert (first.find ('\x1b') == std::string::npos);
		assert (first.find ("SECRET") == std::string::npos);
		assert (client.ReadLine () == "PONG\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write (std::string (200, 'A') + " op SECRET=value\nPING\n");
		const auto first = client.ReadLine ();
		assert (first == "SAM STATUS RESULT=I2P_ERROR MESSAGE=\"unsupported command, enter HELP for help\"\n");
		assert (first.size () < 128);
		assert (first.find ("AAAA") == std::string::npos);
		assert (first.find ("SECRET") == std::string::npos);
		assert (client.ReadLine () == "PONG\n");
	}
	bridge.Stop ();
}

void TestSAMControlErrors ()
{
	using namespace boost::asio;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		// A failed SESSION CREATE keeps the control connection usable.
		client.Write ("SESSION CREATE STYLE=STREAM\nPING\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"ID not specified\"\n");
		assert (client.ReadLine () == "PONG\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		// Duplicate or malformed parameters answer with a fixed error and
		// close the control connection without echoing the operands.
		client.Write ("NAMING LOOKUP NAME=one NAME=two\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Duplicate parameter\"\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("NAMING LOOKUP NAME=\"unterminated\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Malformed parameter\"\n");
	}
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("NAMING LOOKUP\n");
		assert (client.ReadLine () == "NAMING REPLY RESULT=KEY_NOT_FOUND NAME=\"\" MESSAGE=\"Must specify NAME\"\n");
		client.Write ("NAMING LOOKUP NAME=ME\n");
		assert (client.ReadLine ()
			== "NAMING REPLY RESULT=KEY_NOT_FOUND NAME=\"\" "
			   "MESSAGE=\"Name=ME requires established session\"\n");
	}
	bridge.Stop ();
}

void TestSAMStreamDirection ()
{
	using namespace boost::asio;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();

	// Invalid DIRECTION is rejected before any destination is created.
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("SESSION CREATE STYLE=STREAM ID=bad-dir DESTINATION=TRANSIENT DIRECTION=SIDEWAYS\n");
		const auto reply = client.ReadLine ();
		assert (reply == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Unknown DIRECTION parameter\"\n");
		assert (reply.find ("SIDEWAYS") == std::string::npos);
	}

	auto makeKeys = []
	{
		return i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	};
	auto createSession = [&] (const std::string & id, const std::string & destination, SAMStreamDirection direction)
	{
		std::shared_ptr<SAMSession> session;
		RunOnSAMService (bridge,
			[&bridge, &session, &id, &destination, direction] ()
			{
				i2p::util::Mapping params;
				auto created = bridge.CreateSession (
					id, SAMSessionType::eSAMSessionTypeStream, destination, params, 0, direction);
				assert (created);
				session = *created;
			});
		return session;
	};
	auto closeSession = [&] (const std::string & id, std::shared_ptr<SAMSession> session)
	{
		RunOnSAMService (bridge,
			[&bridge, &id, session] ()
			{
				bridge.CloseSession (id);
				auto dest = session ? session->GetLocalDestination () : nullptr;
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	};

	// CREATE: connect is allowed, accept/forward are refused, and the
	// destination is created with publishing disabled.
	{
		const auto keys = makeKeys ();
		auto session
			= createSession ("create-session", keys.ToBase64 (), SAMStreamDirection::eSAMStreamDirectionCreate);
		assert (session);
		assert (session->Direction == SAMStreamDirection::eSAMStreamDirectionCreate);
		const auto dest = session->GetLocalDestination ();
		assert (dest && !dest->IsPublic ());
		assert (!dest->IsAcceptingStreams ());
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM CONNECT ID=create-session DESTINATION=not-a-destination\n");
			assert (client.ReadLine () == "STREAM STATUS RESULT=INVALID_KEY\n");
		}
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM ACCEPT ID=create-session\n");
			assert (client.ReadLine ()
				== "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Specified session is not receiving\"\n");
		}
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM FORWARD ID=create-session PORT=1234\n");
			assert (client.ReadLine ()
				== "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Specified session is not receiving\"\n");
		}
		closeSession ("create-session", session);
	}

	// RECEIVE: connect is refused with INVALID_DIRECTION, accept is
	// allowed, and the destination remains publishable.
	{
		const auto keys = makeKeys ();
		auto session
			= createSession ("receive-session", keys.ToBase64 (), SAMStreamDirection::eSAMStreamDirectionReceive);
		assert (session);
		assert (session->Direction == SAMStreamDirection::eSAMStreamDirectionReceive);
		const auto dest = session->GetLocalDestination ();
		assert (dest && dest->IsPublic ());
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM CONNECT ID=receive-session DESTINATION=not-a-destination\n");
			assert (client.ReadLine () == "STREAM STATUS RESULT=INVALID_DIRECTION\n");
		}
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM ACCEPT ID=receive-session\n");
			assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		}
		closeSession ("receive-session", session);
	}

	// BOTH: both directions remain available and the destination stays
	// public.
	{
		const auto keys = makeKeys ();
		auto session = createSession ("both-session", keys.ToBase64 (), SAMStreamDirection::eSAMStreamDirectionBoth);
		assert (session);
		assert (session->Direction == SAMStreamDirection::eSAMStreamDirectionBoth);
		const auto dest = session->GetLocalDestination ();
		assert (dest && dest->IsPublic ());
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM CONNECT ID=both-session DESTINATION=not-a-destination\n");
			assert (client.ReadLine () == "STREAM STATUS RESULT=INVALID_KEY\n");
		}
		{
			io_context io;
			SamTestClient client (io, endpoint);
			client.Handshake ();
			client.Write ("STREAM ACCEPT ID=both-session\n");
			assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		}
		closeSession ("both-session", session);
	}

	// Attach a loopback control socket to a primary without waiting for
	// public tunnel readiness. A rejected ADD must leave both ID and port
	// available for a compatible request on the same connection.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		SamTestClient client (io, listener.local_endpoint ());
		auto control = std::make_shared<SAMSocket> (bridge);
		listener.accept (control->GetSocket ());
		RunOnSAMService (bridge,
			[&] ()
			{
				const auto keys = makeKeys ();
				i2p::util::Mapping params;
				auto primary = bridge.CreateSession (
					"policy-master", SAMSessionType::eSAMSessionTypeMaster, keys.ToBase64 (), params);
				assert (primary);
				SAMDatagramTestAccess::ConfigureSession (*control, "policy-master");
				control->ReceiveHandshake ();
			});
		client.Handshake ();
		const std::string add = "SESSION ADD STYLE=STREAM ID=policy-child LISTEN_PORT=8123";
		client.Write (add + " trustedRouters=AQ==\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR ID=\"policy-child\" "
			"MESSAGE=\"Incompatible tunnel peer policy\"\n");
		client.Write (add + "\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=OK ID=\"policy-child\"\n");
		client.Write ("SESSION REMOVE ID=policy-child\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=OK ID=\"policy-child\"\n");
		RunOnSAMService (bridge,
			[&] ()
			{
				const auto primary = bridge.FindSession ("policy-master");
				assert (primary);
				auto dest = primary->GetLocalDestination ();
				control->Terminate ("fixture shutdown");
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

	// Shared destinations reject a conflicting direction without mutating
	// the existing publish policy.
	RunOnSAMService (bridge,
		[&bridge] ()
		{
			i2p::util::Mapping params;
			auto publicKeys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping malformed;
			assert (malformed.Insert ("explicitPeers", "AQ=="));
			auto refused = bridge.CreateSession ("share-public", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), malformed, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (!refused && refused.error () == SAMSessionCreateError::InvalidDestination);
			auto publicFirst = bridge.CreateSession ("share-public", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (publicFirst);
			auto publicDest = (*publicFirst)->GetLocalDestination ();
			assert (publicDest && publicDest->IsPublic ());
			i2p::util::Mapping restricted;
			i2p::data::IdentHash adjacent;
			adjacent.Fill (1);
			assert (restricted.Insert ("trustedRouters", adjacent.ToBase64 ()));
			auto mismatch = bridge.CreateSession ("share-policy", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), restricted, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (!mismatch && mismatch.error () == SAMSessionCreateError::InvalidDestination);
			const auto childOptions = ParseSAMParams ("ID=child STYLE=STREAM trustedRouters=" + adjacent.ToBase64 ());
			assert (!publicDest->MatchesPeerPolicy (childOptions.values));
			assert (publicDest->MatchesPeerPolicy (ParseSAMParams ("ID=child STYLE=STREAM").values));
			auto publicConflict = bridge.CreateSession ("share-public-create", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionCreate);
			assert (!publicConflict);
			assert (publicConflict.error () == SAMSessionCreateError::DirectionConflict);
			assert (publicDest->IsPublic ());
			auto publicReceive = bridge.CreateSession ("share-public-receive", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionReceive);
			assert (publicReceive);
			assert ((*publicReceive)->Direction == SAMStreamDirection::eSAMStreamDirectionReceive);
			assert (publicDest->IsPublic ());
			bridge.CloseSession ("share-public");
			bridge.CloseSession ("share-public-receive");
			assert (publicDest->GetRefCounter () == 0);
			context.DeleteLocalDestination (publicDest);

			auto createKeys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			auto createFirst = bridge.CreateSession ("share-create", SAMSessionType::eSAMSessionTypeStream,
				createKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionCreate);
			assert (createFirst);
			auto createDest = (*createFirst)->GetLocalDestination ();
			assert (createDest && !createDest->IsPublic ());
			auto createConflict = bridge.CreateSession ("share-create-both", SAMSessionType::eSAMSessionTypeStream,
				createKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (!createConflict);
			assert (createConflict.error () == SAMSessionCreateError::DirectionConflict);
			assert (!createDest->IsPublic ());
			auto createSecond = bridge.CreateSession ("share-create-2", SAMSessionType::eSAMSessionTypeStream,
				createKeys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionCreate);
			assert (createSecond);
			assert (!createDest->IsPublic ());
			bridge.CloseSession ("share-create");
			bridge.CloseSession ("share-create-2");
			assert (createDest->GetRefCounter () == 0);
			context.DeleteLocalDestination (createDest);
		});

	bridge.Stop ();
}

void TestSAMAcceptOwnership ()
{
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	auto session = std::make_shared<TestSession> (bridge);
	assert (bridge.AddSession (session));

	// Terminating a merely queued ACCEPT removes only that socket; it must
	// not consume and arm the oldest queued ACCEPT while the current armed
	// acceptor is still live.
	auto armed = std::make_shared<SAMSocket> (bridge);
	auto queued = std::make_shared<SAMSocket> (bridge);
	Access::ConfigureAcceptor (*armed, "test", 55);
	Access::ConfigureAcceptor (*queued, "test", 55);
	assert (session->EnqueueAccept (armed, 0));
	assert (session->EnqueueAccept (queued, 0));
	queued->Terminate (nullptr);
	assert (session->GetAcceptQueueSize () == 1);
	for (int i = 0; i < 32 && bridge.GetService ().poll_one () != 0; ++i)
	{
	}
	assert (session->GetAcceptQueueSize () == 1);
	armed->Terminate (nullptr);
	assert (session->GetAcceptQueueSize () == 0);

	// An incoming STREAM ACCEPT without a remote identity must close
	// cleanly instead of dereferencing the missing identity.
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<i2p::client::ClientDestination> (bridge.GetService (), keys, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (owner);
	auto stream = std::make_shared<i2p::stream::Stream> (bridge.GetService (), streaming);
	auto acceptor = std::make_shared<SAMSocket> (bridge);
	Access::ConfigureAcceptor (*acceptor, "test", 0);
	Access::OpenSocket (*acceptor);
	assert (!acceptor->GetConnectedPeer ());
	bridge.AddSocket (acceptor);
	Access::AcceptOnService (*acceptor, stream);
	assert (acceptor->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated);
	assert (!acceptor->GetConnectedPeer ());
	for (int i = 0; i < 32 && bridge.GetService ().poll_one () != 0; ++i)
	{
	}
	assert (session->GetAcceptQueueSize () == 0);
}

void TestSAMAcceptorRefresh ()
{
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	bridge.Start ();
	std::shared_ptr<SAMSession> session;
	RunOnSAMService (bridge,
		[&bridge, &session] ()
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping params;
			auto created = bridge.CreateSession ("refresh", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (),
				params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (created);
			session = *created;
		});
	std::shared_ptr<i2p::stream::StreamingDestination> streaming;
	std::shared_ptr<SAMSocket> queued;
	RunOnSAMService (bridge,
		[&bridge, session, &streaming, &queued] ()
		{
			auto destination = session->GetLocalDestination ();
			assert (destination);
			streaming = destination->CreateStreamingDestination (77);
			assert (streaming);
			streaming->Start ();

			// An armed one-shot ACCEPT and a queued ACCEPT coexist with
			// the persistent forward slot; consuming the armed callback
			// through HandleI2PAcceptOnService clears its stale token and
			// posts the queued rearm.
			auto armed = std::make_shared<SAMSocket> (bridge);
			Access::ConfigureAcceptor (*armed, "refresh", 77);
			Access::OpenSocket (*armed);
			bridge.AddSocket (armed);
			assert (Access::ArmAcceptorOnService (session, armed));
			const auto armedToken = Access::ArmedToken (*armed);
			assert (armedToken != 0 && Access::HasArmedDestination (*armed));
			queued = std::make_shared<SAMSocket> (bridge);
			Access::ConfigureAcceptor (*queued, "refresh", 77);
			Access::OpenSocket (*queued);
			bridge.AddSocket (queued);
			assert (session->EnqueueAccept (queued, 0));
			auto taken = streaming->TakeArmedAcceptorForTesting (armedToken);
			assert (taken);
			Access::AcceptOnService (*armed, nullptr);
			assert (Access::ArmedToken (*armed) == 0);
			assert (!Access::HasArmedDestination (*armed));
		});
	bool rearmed = false;
	auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!rearmed && std::chrono::steady_clock::now () < deadline)
	{
		RunOnSAMService (bridge,
			[&queued, &streaming, &rearmed] ()
			{
				rearmed
					= queued && Access::ArmedToken (*queued) != 0 && streaming->GetNumArmedAcceptorsForTesting () == 1;
			});
		if (!rearmed) std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	assert (rearmed);
	RunOnSAMService (bridge,
		[&queued] ()
		{
			if (queued) queued->Terminate (nullptr);
		});

	// A consumed callback whose stale token happens to equal a
	// persistent successor must not revoke that successor during
	// termination.
	RunOnSAMService (bridge,
		[&bridge, session] ()
		{
			auto destination = session->GetLocalDestination ();
			assert (destination);
			auto successorDestination = std::make_shared<i2p::stream::StreamingDestination> (destination);
			auto successorToken
				= successorDestination->SetAcceptorWithToken ([] (std::shared_ptr<i2p::stream::Stream>) { });
			assert (successorToken != 0);
			auto stale = std::make_shared<SAMSocket> (bridge);
			Access::ConfigureAcceptor (*stale, "refresh", 78);
			Access::OpenSocket (*stale);
			bridge.AddSocket (stale);
			Access::SetArmedAcceptor (*stale, successorDestination, successorToken);
			Access::AcceptOnService (*stale, nullptr);
			assert (Access::ArmedToken (*stale) == 0);
			assert (!Access::HasArmedDestination (*stale));
			assert (successorDestination->GetAcceptorToken () == successorToken);
			assert (successorDestination->IsAcceptorSet ());
			assert (successorDestination->RemoveAcceptor (successorToken, true));
		});
	RunOnSAMService (bridge,
		[&bridge, session, &streaming, &queued] ()
		{
			streaming.reset ();
			queued.reset ();
			auto destination = session->GetLocalDestination ();
			if (destination) destination->Stop ();
			bridge.CloseSession ("refresh");
			if (destination && destination->GetRefCounter () == 0) context.DeleteLocalDestination (destination);
		});
	bridge.Stop ();
}

void TestSAMForwardRejectsBusySocket ()
{
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	bridge.Start ();
	std::shared_ptr<SAMSession> target;
	RunOnSAMService (bridge,
		[&bridge, &target] ()
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping params;
			auto created = bridge.CreateSession ("target", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (),
				params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (created);
			target = *created;
		});
	auto socket = std::make_shared<SAMSocket> (bridge);
	Access::OpenSocket (*socket);
	Access::ConfigureSession (*socket, "source");
	RunOnSAMService (
		bridge, [&socket] () { SAMDatagramTestAccess::ForwardDirect (*socket, "ID=target PORT=1234 HOST=127.0.0.1"); });
	// STREAM FORWARD on the session's own control socket is rejected before
	// it can steal the ID or arm an acceptor on the target. The async
	// error reply also closes the unconnected socket, so accept either
	// Session or Terminated here and await the deterministic close below.
	SAMSocketType observed = SAMSocketType::eSAMSocketTypeUnknown;
	RunOnSAMService (bridge, [&socket, &observed] () { observed = socket->GetSocketType (); });
	assert (observed == SAMSocketType::eSAMSocketTypeSession || observed == SAMSocketType::eSAMSocketTypeTerminated);
	assert (observed != SAMSocketType::eSAMSocketTypeForward);
	assert (!target->IsForwarding (target->ListenPort));
	bool terminated = false;
	auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!terminated && std::chrono::steady_clock::now () < deadline)
	{
		RunOnSAMService (bridge, [&socket, &terminated] ()
			{ terminated = socket->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated; });
		if (!terminated) std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	RunOnSAMService (bridge,
		[&socket] ()
		{
			if (socket->GetSocketType () != SAMSocketType::eSAMSocketTypeTerminated) socket->Terminate (nullptr);
		});
	assert (terminated);
	RunOnSAMService (bridge,
		[&bridge, target] ()
		{
			bridge.CloseSession ("target");
			auto dest = target->GetLocalDestination ();
			if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
		});
	bridge.Stop ();
}

void TestSAMForwardOptions ()
{
	using namespace boost::asio;
	auto ssl = [] (const char * params) { return ResolveSAMStreamForwardSSL (ParseSAMParams (params).values); };
	// SSL follows the SILENT boolean grammar: bare/true are true, false
	// and malformed values stay false (Java Boolean.parseBoolean).
	assert (!ssl ("ID=target PORT=1"));
	assert (!ssl ("SSL=false"));
	assert (!ssl ("SSL=yes"));
	assert (!ssl ("SSL=0"));
	assert (ssl ("SSL"));
	assert (ssl ("SSL=true"));
	assert (ssl ("SSL=TRUE"));
	assert (ssl ("SSL="));
	assert (!ssl ("SSL=false SSL=true"));

	// Hostname grammar accepts ordinary DNS labels and rejects malformed
	// or oversized names before the bounded asynchronous resolver runs.
	assert (IsValidSAMForwardHostname ("localhost"));
	assert (IsValidSAMForwardHostname ("target.example"));
	assert (IsValidSAMForwardHostname ("a-b.c1"));
	assert (!IsValidSAMForwardHostname (""));
	assert (!IsValidSAMForwardHostname ("-bad"));
	assert (!IsValidSAMForwardHostname ("bad-"));
	assert (!IsValidSAMForwardHostname ("a..b"));
	assert (!IsValidSAMForwardHostname ("a."));
	assert (!IsValidSAMForwardHostname ("bad host"));
	assert (!IsValidSAMForwardHostname ("bad_host"));
	assert (!IsValidSAMForwardHostname (std::string (64, 'a')));
	assert (!IsValidSAMForwardHostname (std::string (254, 'a')));

	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	std::shared_ptr<SAMSession> target;
	RunOnSAMService (bridge,
		[&bridge, &target] ()
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping params;
			auto created = bridge.CreateSession ("target", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (),
				params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (created);
			target = *created;
		});
	auto forwardRequest = [&] (const std::string & parameters)
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("STREAM FORWARD ID=target " + parameters + "\n");
		return client.ReadLine ();
	};
	auto forwarding = [&] ()
	{
		bool active = false;
		RunOnSAMService (bridge, [&] () { active = target->IsForwarding (target->ListenPort); });
		return active;
	};

	// SSL=true fails closed with I2P_ERROR and never arms an acceptor.
	{
		// A local plain server must not receive a connection attempt.
		io_context localIo;
		ip::tcp::acceptor plain (localIo);
		plain.open (ip::tcp::v4 ());
		plain.bind (ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		plain.listen ();
		const auto port = plain.local_endpoint ().port ();
		const auto reply = forwardRequest ("PORT=" + std::to_string (port) + " HOST=127.0.0.1 SSL=true");
		assert (reply == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"SSL forwarding is not supported\"\n");
		assert (!forwarding ());
		boost::system::error_code ec;
		ip::tcp::socket pending (localIo);
		plain.non_blocking (true);
		plain.accept (pending, ec);
		assert (ec == error::would_block || ec == error::try_again);
		boost::system::error_code ignored;
		plain.close (ignored);
	}

	// Malformed host names are refused synchronously and leave no acceptor.
	{
		const auto reply = forwardRequest ("PORT=1234 HOST=-bad.invalid");
		assert (reply == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Invalid hostname in HOST\"\n");
		assert (!forwarding ());
	}

	// SSL=false is plaintext as requested and a hostname HOST resolves
	// asynchronously before the OK reply. Closing the client cleans up the
	// forward acceptor.
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("STREAM FORWARD ID=target PORT=1234 HOST=localhost SSL=false\n");
		assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		assert (forwarding ());
	}
	auto cleanupDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (forwarding () && std::chrono::steady_clock::now () < cleanupDeadline)
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	assert (!forwarding ());
	RunOnSAMService (bridge,
		[&bridge, target] ()
		{
			bridge.CloseSession ("target");
			auto dest = target->GetLocalDestination ();
			if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
		});
	bridge.Stop ();
}

// singleThread=false gives the destination its own RunnableClientDestination
// executor. SAM polls status/send-buffer/identity/ports while that executor
// mutates them, then closes and drains the stream through the posted APIs.
void TestSAMMultiThreadStream ()
{
	using namespace boost::asio;
	using namespace i2p::stream;
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, false);
	bridge.Start ();

	const auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto otherKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	std::shared_ptr<SAMSession> session;
	RunOnSAMService (bridge,
		[&bridge, &session, &keys] ()
		{
			i2p::util::Mapping params;
			auto created = bridge.CreateSession ("sam-mt-stream", SAMSessionType::eSAMSessionTypeStream,
				keys.ToBase64 (), params, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
			assert (created);
			session = *created;
		});
	assert (session);
	auto dest = session->GetLocalDestination ();
	assert (dest && dynamic_cast<i2p::client::RunnableClientDestination *> (dest.get ()) != nullptr);
	auto & destService = dest->GetService ();
	assert (&destService != &bridge.GetService ());

	std::shared_ptr<StreamingDestination> streaming;
	std::shared_ptr<Stream> stream;
	RunOnService (destService,
		[&] ()
		{
			streaming = dest->CreateStreamingDestination (0);
			assert (streaming);
			streaming->Start ();
			stream = streaming->CreateStreamForTesting ();
			assert (stream);
			stream->SetPorts (1111, 2222);
			stream->SetStreamIDsForTesting (0x11223344, 0x55667788);
			stream->SetStatusForTesting (eStreamStatusOpen);
			StreamReceiveTestAccess::SetIdentity (*stream, keys.GetPublic ());
		});

	// SAM-handler polling and destination-executor mutation overlap. The
	// accessors must return snapshots without racing or dereferencing dead
	// storage.
	const auto localIdentity = keys.GetPublic ();
	const auto peerIdentity = otherKeys.GetPublic ();
	std::atomic<bool> stopPolling { false };
	std::promise<void> pollStarted, pollDone, mutationDone;
	boost::asio::post (bridge.GetService (),
		[&] ()
		{
			pollStarted.set_value ();
			while (!stopPolling.load (std::memory_order_relaxed))
			{
				const bool established = stream->IsEstablished ();
				const auto status = stream->GetStatus ();
				const auto buffered = stream->GetSendBufferSize ();
				auto identity = stream->GetRemoteIdentity ();
				const auto remotePort = stream->GetRemotePort ();
				const auto localPort = stream->GetLocalPort ();
				(void)established;
				(void)status;
				(void)buffered;
				(void)remotePort;
				(void)localPort;
				if (identity) (void)identity->GetIdentHash ();
			}
			pollDone.set_value ();
		});
	auto pollStartedFuture = pollStarted.get_future ();
	assert (pollStartedFuture.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	boost::asio::post (destService,
		[&] ()
		{
			for (unsigned i = 0; i < 2000; ++i)
			{
				stream->SetStatusForTesting ((i & 1) ? eStreamStatusOpen : eStreamStatusClosed);
				stream->SetPorts (static_cast<uint16_t> (i), static_cast<uint16_t> (i + 1));
				stream->SetStreamIDsForTesting ((i & 1) ? 0x11223344u : 0u, 0x55667788u);
				StreamReceiveTestAccess::SetIdentity (*stream, (i & 1) ? localIdentity : peerIdentity);
				if (i & 1)
					StreamReceiveTestAccess::QueueSend (*stream, 64);
				else
					StreamReceiveTestAccess::ClearSend (*stream);
			}
			StreamReceiveTestAccess::ClearSend (*stream);
			stream->SetStatusForTesting (eStreamStatusOpen);
			stream->SetPorts (1111, 2222);
			stream->SetStreamIDsForTesting (0x11223344, 0x55667788);
			StreamReceiveTestAccess::SetIdentity (*stream, localIdentity);
			mutationDone.set_value ();
		});
	auto mutationFuture = mutationDone.get_future ();
	assert (mutationFuture.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	stopPolling.store (true);
	auto pollDoneFuture = pollDone.get_future ();
	assert (pollDoneFuture.wait_for (std::chrono::seconds (5)) == std::future_status::ready);

	// Closed stream with buffered bytes: the drain must run on the stream
	// executor and return the bytes through the SAM service write queue.
	const std::array<uint8_t, 8> payload { 'S', 'A', 'M', 'D', 'R', 'A', 'I', 'N' };
	RunOnService (destService,
		[&] ()
		{
			stream->SetStatusForTesting (eStreamStatusClosed);
			StreamReceiveTestAccess::Restore (*stream, payload.data (), payload.size ());
			assert (stream->GetReceiveQueueSize () == 1);
		});
	io_context peerIo;
	ip::tcp::acceptor peerAcceptor (peerIo, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
	const auto peerEndpoint = peerAcceptor.local_endpoint ();
	std::shared_ptr<SAMSocket> socket;
	RunOnSAMService (bridge,
		[&] ()
		{
			socket = std::make_shared<SAMSocket> (bridge);
			boost::system::error_code ec;
			socket->GetSocket ().open (ip::tcp::v4 (), ec);
			assert (!ec);
			socket->GetSocket ().connect (peerEndpoint, ec);
			assert (!ec);
			bridge.AddSocket (socket);
			Access::AttachStream (*socket, stream);
			Access::CallI2PReceive (*socket);
		});
	ip::tcp::socket peer (peerIo);
	boost::system::error_code acceptError;
	peerAcceptor.accept (peer, acceptError);
	assert (!acceptError);
	peer.non_blocking (true);
	std::vector<uint8_t> received;
	auto readDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (received.size () < payload.size () && std::chrono::steady_clock::now () < readDeadline)
	{
		std::array<uint8_t, 64> buffer { };
		boost::system::error_code ec;
		const auto n = peer.read_some (boost::asio::buffer (buffer), ec);
		if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
		{
			std::this_thread::sleep_for (std::chrono::milliseconds (5));
			continue;
		}
		if (ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset) break;
		assert (!ec);
		received.insert (received.end (), buffer.data (), buffer.data () + n);
	}
	assert (received.size () == payload.size ());
	assert (std::equal (payload.begin (), payload.end (), received.begin ()));
	bool drained = false;
	RunOnService (destService, [&] () { drained = stream->GetReceiveQueueSize () == 0; });
	assert (drained);
	bool terminated = false;
	auto terminateDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!terminated && std::chrono::steady_clock::now () < terminateDeadline)
	{
		RunOnSAMService (
			bridge, [&] () { terminated = socket->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated; });
		if (!terminated) std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	assert (terminated);
	socket.reset ();

	// A late drain completion after socket termination must not write or
	// retain the socket. Block the destination executor so the termination
	// wins deterministically before the posted drain runs.
	ip::tcp::acceptor lateAcceptor (peerIo, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
	const auto lateEndpoint = lateAcceptor.local_endpoint ();
	std::shared_ptr<Stream> lateStream;
	RunOnService (destService,
		[&] ()
		{
			lateStream = streaming->CreateStreamForTesting ();
			assert (lateStream);
			lateStream->SetPorts (3333, 4444);
			lateStream->SetStreamIDsForTesting (0x66778899, 0xAABBCCDD);
			lateStream->SetStatusForTesting (eStreamStatusClosed);
			const uint8_t lateByte = 0x5A;
			StreamReceiveTestAccess::Restore (*lateStream, &lateByte, 1);
			assert (lateStream->GetReceiveQueueSize () == 1);
		});
	std::shared_ptr<SAMSocket> lateSocket;
	RunOnSAMService (bridge,
		[&] ()
		{
			lateSocket = std::make_shared<SAMSocket> (bridge);
			boost::system::error_code ec;
			lateSocket->GetSocket ().open (ip::tcp::v4 (), ec);
			assert (!ec);
			lateSocket->GetSocket ().connect (lateEndpoint, ec);
			assert (!ec);
			bridge.AddSocket (lateSocket);
			Access::AttachStream (*lateSocket, lateStream);
		});
	ip::tcp::socket latePeer (peerIo);
	boost::system::error_code lateAcceptError;
	lateAcceptor.accept (latePeer, lateAcceptError);
	assert (!lateAcceptError);
	latePeer.non_blocking (true);
	std::weak_ptr<SAMSocket> weakLateSocket = lateSocket;
	auto gatePromise = std::make_shared<std::promise<void>> ();
	auto gateFuture = std::make_shared<std::future<void>> (gatePromise->get_future ());
	auto blockerStarted = std::make_shared<std::promise<void>> ();
	auto blockerFuture = blockerStarted->get_future ();
	boost::asio::post (destService,
		[gateFuture, blockerStarted] ()
		{
			blockerStarted->set_value ();
			gateFuture->wait ();
		});
	assert (blockerFuture.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	RunOnSAMService (bridge,
		[&] ()
		{
			Access::CallI2PReceive (*lateSocket);
			lateSocket->Terminate ("late drain fence");
		});
	lateSocket.reset ();
	// The pending drain task holds only a weak socket reference, so
	// terminating the socket releases it before the executor resumes.
	assert (weakLateSocket.expired ());
	gatePromise->set_value ();
	bool lateDrained = false;
	auto fenceDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!lateDrained && std::chrono::steady_clock::now () < fenceDeadline)
	{
		RunOnService (destService, [&] () { lateDrained = lateStream->GetReceiveQueueSize () == 0; });
		if (!lateDrained) std::this_thread::yield ();
	}
	assert (lateDrained);
	bool lateClosed = false;
	std::vector<uint8_t> lateBytes;
	auto lateDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!lateClosed && std::chrono::steady_clock::now () < lateDeadline)
	{
		std::array<uint8_t, 32> buffer { };
		boost::system::error_code ec;
		const auto n = latePeer.read_some (boost::asio::buffer (buffer), ec);
		if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
		{
			std::this_thread::sleep_for (std::chrono::milliseconds (5));
			continue;
		}
		if (ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset)
		{
			lateClosed = true;
			break;
		}
		assert (!ec);
		lateBytes.insert (lateBytes.end (), buffer.data (), buffer.data () + n);
	}
	assert (lateClosed && lateBytes.empty ());

	RunOnSAMService (bridge,
		[&bridge, &session] ()
		{
			bridge.CloseSession ("sam-mt-stream");
			auto local = session ? session->GetLocalDestination () : nullptr;
			if (local && local->GetRefCounter () == 0) context.DeleteLocalDestination (local);
		});
	bridge.Stop ();
}

// Hold the executor idle so neither admission limit depends on
// loopback speed. Stop must revoke even the unconsumed first wake.
void TestDatagramAdmission ()
{
	const boost::asio::ip::udp::endpoint peer (boost::asio::ip::address_v4::loopback (), 1);
	const std::array<uint8_t, 1> one { };
	const std::vector<boost::asio::const_buffer> smallBuffers { boost::asio::buffer (one) };
	{
		// No network operation has started. Count posted callbacks
		// directly and keep the retired session alive across reuse.
		SAMBridge bridge ("127.0.0.1", 0, 0, false);
		auto socket = std::make_shared<SAMSocket> (bridge);
		auto original = std::make_shared<TestSession> (bridge);
		assert (bridge.AddSession (original));
		for (size_t i = 0; i <= SAM_MAX_DATAGRAM_POSTS; ++i) SAMDatagramTestAccess::Post (*socket);
		bridge.CloseSession ("test");
		auto replacement = std::make_shared<TestSession> (bridge);
		assert (bridge.AddSession (replacement));
		for (size_t i = 0; i < SAM_MAX_DATAGRAM_POSTS; ++i)
		{
			assert (bridge.GetService ().poll_one () == 1);
			assert (!SAMDatagramTestAccess::HasWrites (*socket));
		}
		assert (bridge.GetService ().poll_one () == 0);
		bridge.GetService ().restart ();
		replacement->UDPEndpoint = std::make_shared<boost::asio::ip::udp::endpoint> (peer);
		SAMDatagramTestAccess::Post (*socket);
		assert (bridge.GetService ().poll_one () == 1);
		// Only the new record requested a UDP wake.
		bridge.Stop ();
		assert (bridge.GetService ().poll_one () == 1);
	}
	{
		SAMBridge bridge ("127.0.0.1", 0, 0, true);
		assert (!bridge.SendTo ({ }, peer));
		std::vector<uint8_t> large (SAM_SOCKET_BUFFER_SIZE);
		assert (!bridge.SendTo ({ boost::asio::buffer (large), smallBuffers.front () }, peer));
		for (size_t i = 0; i < SAM_MAX_UDP_SENDS; ++i) assert (bridge.SendTo (smallBuffers, peer));
		assert (!bridge.SendTo (smallBuffers, peer));
		bridge.Stop ();
		assert (!bridge.SendTo (smallBuffers, peer));
	}
	{
		SAMBridge bridge ("127.0.0.1", 0, 0, true);
		// SAM UDP accounting stays tied to the SAM RAW send cap, not the
		// larger direct datagram ceiling.
		std::vector<uint8_t> block (SAM_RAW_SEND_MAX_SIZE);
		static_assert (SAM_MAX_UDP_BYTES % SAM_RAW_SEND_MAX_SIZE == 0);
		for (size_t i = 0; i < SAM_MAX_UDP_BYTES; i += block.size ())
			assert (bridge.SendTo ({ boost::asio::buffer (block) }, peer));
		assert (!bridge.SendTo (smallBuffers, peer));
		bridge.Stop ();
	}
}

} // namespace

int main ()
{
	i2p::config::Init ();
	if (!i2p::crypto::InitCrypto (false)) return 1;
	auto cryptoCleanup = i2p::modern::ScopeExit ([] { i2p::crypto::TerminateCrypto (); });
	TestListenerTLS ();
	TestSAMAuth ();
	TestSAMRotation ();
	TestSAMUnknownCommands ();
	TestSAMControlErrors ();
	TestSAMStreamDirection ();
	TestSAMAcceptOwnership ();
	TestSAMAcceptorRefresh ();
	TestSAMForwardRejectsBusySocket ();
	TestSAMForwardOptions ();
	TestSAMMultiThreadStream ();
	TestDatagramAdmission ();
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
	assert (!session.DatagramSendLimit ());
	TestSession raw (bridge);
	raw.Type = SAMSessionType::eSAMSessionTypeRaw;
	assert (raw.DatagramSendLimit () == 32768);
	TestSession repliable (bridge);
	repliable.Type = SAMSessionType::eSAMSessionTypeDatagram;
	assert (!repliable.DatagramSendLimit ());
	static_assert (SAM_DATAGRAM_SEND_MAX_SIZE == 31744);
	{
		auto primary = std::make_shared<SAMMasterSession> (bridge, "primary", nullptr);
		assert (primary->Delivery.ApplyDefaults (
			ParseSAMParams ("crypto.tagsToSend=10 crypto.lowTagThreshold=29 clientMessageTimeout=1500").values));
		SAMSubSession child (primary, "raw", SAMSessionType::eSAMSessionTypeRaw, 27);
		assert (child.Delivery.ApplyDefaults (ParseSAMParams ("crypto.tagsToSend=1").values));
		assert (child.Delivery.garlic.tags == 2 && child.Delivery.garlic.threshold == 27);
		assert (child.Delivery.timeoutMillis == 1500 && primary->Delivery.garlic.tags == 8);
		SAMSubSession sibling (primary, "other", SAMSessionType::eSAMSessionTypeDatagram, 28);
		assert (sibling.Delivery.garlic.tags == 8);
	}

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
			assert (bridge.SendTo (parts, endpoint));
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
			assert (bridge.SendTo ({ { text.data (), text.size () } }, endpoint));
		}
		assert (secondFuture.wait_for (std::chrono::seconds (2)) == std::future_status::ready);
	}
	bridge.Stop ();

	return 0;
}

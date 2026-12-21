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
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509v3.h>
#include "I2CP.h"

#include "SAM.h"
#include "ClientContext.h"
#include "Config.h"
#include "Crypto.h"
#include "Modern.h"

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

void TestListenerTLS ()
{
	using namespace boost::asio;
	using Service = LocalClientAuth::Service;
	auto rejected = [] (auto create)
	{
		try { create (); }
		catch (const std::invalid_argument &) { return true; }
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
	{
		return std::make_shared<LocalClientTLS> (service, pem (chain.get ()), pem (secret.get ()));
	};
	bool invalid = false;
	try { LocalClientTLS bad (Service::SAM, pem (chain.get ()), "invalid"); }
	catch (const std::runtime_error &) { invalid = true; }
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
		auto listener = std::make_shared<I2PClientTunnel> ("tls", local->GetIdentHash ().ToBase32 () + ".b32.i2p",
			"127.0.0.1", 0, local, 80);
		listener->SetConnectTimeout (60);
		listener->SetListenerTLS (credentials);
		listener->Start ();
		assert (rejected ([&] { listener->SetListenerTLS (credentials); }));
		const auto endpoint = listener->GetLocalEndpoint ();
		auto await = [&] (auto ready, int seconds)
		{
			const auto end = std::chrono::steady_clock::now () + std::chrono::seconds (seconds);
			while (!ready () && std::chrono::steady_clock::now () < end)
				reactor.run_one_until (end);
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
		client.async_handshake (ssl::stream_base::client, [&] (auto ec)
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
		assert (nextSecret && PEM_write_bio_PrivateKey (
			nextSecret.get (), nextKey.get (), nullptr, nullptr, 0, nullptr, nullptr) == 1);
		bool mismatch = false;
		try { (void)TunnelListenerTLS (pem (nextChain.get ()), pem (secret.get ())); }
		catch (const std::runtime_error &) { mismatch = true; }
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
		renewed.async_handshake (ssl::stream_base::client, [&] (auto ec)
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
		client.async_handshake (ssl::stream_base::client, [&] (auto ec)
		{
			assert (!ec);
			async_write (client, buffer (request.data (), request.size ()), [&] (auto sent, size_t)
			{
				assert (!sent);
				async_read (client, buffer (reply), [&] (auto readError, size_t size)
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
	std::array<char, 1> trailing {};
	bool closed = false;
	partial.async_read_some (buffer (trailing), [&] (const boost::system::error_code & ec, size_t count)
	{
		closed = !count && (ec == error::eof || ec == error::connection_reset || ec == error::connection_aborted);
	});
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
	try { Access::Replace (bridge, second + second); }
	catch (const std::runtime_error &) { refused = true; }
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

// Hold the executor idle so neither admission limit depends on
// loopback speed. Stop must revoke even the unconsumed first wake.
void TestDatagramAdmission ()
{
	const boost::asio::ip::udp::endpoint peer (boost::asio::ip::address_v4::loopback (), 1);
	const std::array<uint8_t, 1> one {};
	const std::vector<boost::asio::const_buffer> small { boost::asio::buffer (one) };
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
		assert (!bridge.SendTo ({}, peer));
		std::vector<uint8_t> large (SAM_SOCKET_BUFFER_SIZE);
		assert (!bridge.SendTo ({ boost::asio::buffer (large), small.front () }, peer));
		for (size_t i = 0; i < SAM_MAX_UDP_SENDS; ++i) assert (bridge.SendTo (small, peer));
		assert (!bridge.SendTo (small, peer));
		bridge.Stop ();
		assert (!bridge.SendTo (small, peer));
	}
	{
		SAMBridge bridge ("127.0.0.1", 0, 0, true);
		std::vector<uint8_t> block (i2p::datagram::MAX_DATAGRAM_SIZE);
		static_assert (SAM_MAX_UDP_BYTES % i2p::datagram::MAX_DATAGRAM_SIZE == 0);
		for (size_t i = 0; i < SAM_MAX_UDP_BYTES; i += block.size ())
			assert (bridge.SendTo ({ boost::asio::buffer (block) }, peer));
		assert (!bridge.SendTo (small, peer));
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
		assert (primary->Delivery.ApplyDefaults (ParseSAMParams (
			"crypto.tagsToSend=10 crypto.lowTagThreshold=29 clientMessageTimeout=1500").values));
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

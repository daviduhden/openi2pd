/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: server-tunnel option and lifecycle regression.
 *
 * Covers in-memory TLS peer verification and server tunnel policy:
 * `targetForPort` parsing and selection, the 443/22 reset rule,
 * `spoofedHost` fallback, the inproxy/referer/user-agent rejects, the
 * bounded POST window, `limitAction` mapping, the administrative name
 * helpers and Start/Stop idempotence. No external service is needed.
 *
 */

#include <algorithm>
#include <cassert>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include <boost/asio.hpp>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "ClientContext.h"
#include "Config.h"
#include "Random.h"
#include "FS.h"
#include "Destination.h"
#include "HTTPProxy.h"
#include "I2PTunnel.h"
#include "SOCKS.h"
#include "Identity.h"
#include "PersistentStorage.h"
#include "TemporaryDirectory.h"
#include "io-context-drain.h"

namespace i2p::stream
{
struct StreamReceiveTestAccess
{
	static void Restore (Stream & stream, std::string_view data)
	{
		stream.PushBackReceived (reinterpret_cast<const uint8_t *> (data.data ()), data.size ());
	}
	static void Identify (Stream & stream, std::shared_ptr<const i2p::data::IdentityEx> peer)
	{
		stream.m_RemoteIdentity = std::move (peer);
	}
};

struct StreamingRegistrationTestAccess
{
	static bool Started (const StreamingDestination & port) { return port.IsStarted (); }
	static bool HasFinal (const StreamingDestination & port) { return port.m_FinalExchanges.contains (29); }
	static void RetainFinal (const std::shared_ptr<StreamingDestination> & port)
	{
		// Build the signed final packet without sending it over the network.
		auto stream = std::make_shared<Stream> (port->GetOwner ()->GetService (), port);
		stream->SetStreamIDsForTesting (31, 29);
		stream->SetPorts (81, port->GetLocalPort ());
		stream->m_RemoteIdentity = port->GetOwner ()->GetIdentity ();
		stream->m_SequenceNumber = 7;
		stream->m_LastReceivedSequenceNumber = 8;
		port->RegisterStream (stream, 31);
		auto fin = stream->CreateClosePacket ();
		assert (fin);
		port->RetainFinal (*stream, std::move (fin), false);
		port->DeleteStream (stream);
		assert (HasFinal (*port) && port->m_FinalExchanges.at (29)->localPort == port->GetLocalPort ());
	}
};
}

namespace i2p::client
{
struct I2PTunnelTransferTestAccess
{
	inline static unsigned attempts = 0;

	static void RejectSubmissions (I2PTunnelConnection & connection)
	{
		attempts = 0;
		connection.m_SubmissionCheckpointForTesting = []
		{
			++attempts;
			throw std::bad_alloc { };
		};
	}
};

struct I2PTunnelIRCWriteTestAccess
{
	static size_t Pending (const I2PTunnelConnectionIRC & connection) { return connection.m_OutPacket.size (); }
};
}

namespace
{
using i2p::client::I2PServerTunnel;
using i2p::client::I2PServerTunnelHTTPPolicy;
using i2p::client::I2PServerTunnelRequestDecision;
using i2p::client::I2PServerTunnelTargetMap;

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
		// Port destinations retain their owner until explicit shutdown.
		service.stop ();
		destination->Stop ();
		std::weak_ptr<i2p::client::ClientDestination> released = destination;
		destination.reset ();
		i2p::test::DrainReadyHandlers (service);
		assert (released.expired ());
	}
};

const std::string BasicPost = "POST /upload HTTP/1.1\r\nHost: peer\r\nContent-Length: 0\r\n\r\n";
const std::string BasicGet = "GET / HTTP/1.1\r\nHost: peer\r\n\r\n";

// Witness the real application handoff, before any stream receive or
// WEBIRC injection can occur. The production connection owns all
// network and handshake callbacks.
struct BackendProbe final : i2p::client::I2PTunnelConnection
{
	using I2PTunnelConnection::I2PTunnelConnection;
	bool admitted = false;
	void Established () override
	{
		admitted = true;
		Terminate ();
	}
};

struct DrainProbe final : i2p::client::I2PTunnelConnection
{
	using I2PTunnelConnection::I2PTunnelConnection;
	using I2PTunnelConnection::IsClosed;
	using I2PTunnelConnection::Receive;
	using I2PTunnelConnection::StreamReceive;
	using I2PTunnelConnection::WriteToStream;
	std::string received;
	unsigned ended = 0;
	bool writing = false;

	void Write (const uint8_t * data, size_t count) override
	{
		// Incomplete HTTP and IRC headers request their next chunk
		// directly from Write. A closed stream must not recurse.
		assert (!writing && count && !IsClosed ());
		writing = true;
		received.append (reinterpret_cast<const char *> (data), count);
		StreamReceive ();
		writing = false;
	}
	void OnConnectionEnded () override
	{
		assert (!writing);
		++ended;
	}
};

struct IRCWriteProbe final : i2p::client::I2PTunnelConnectionIRC
{
	using I2PTunnelConnectionIRC::I2PTunnelConnectionIRC;
	using I2PTunnelConnectionIRC::Write;
};

void CheckPortLifecycle ()
{
	using Access = i2p::stream::StreamingRegistrationTestAccess;
	using i2p::test::DrainReadyHandlers;
	struct Listener final : I2PServerTunnel
	{
		using I2PServerTunnel::I2PServerTunnel;
		using I2PServerTunnel::HasInstalledAcceptor;
	};
	Fixture fixture;
	constexpr uint16_t inport = 9090;
	auto make = [&]
	{
		auto tunnel = std::make_shared<Listener> ("port", "127.0.0.1", 8080, fixture.destination, inport, false);
		tunnel->SetDefaultAcceptor (true);
		return tunnel;
	};
	auto refused = [] (const std::shared_ptr<Listener> & tunnel)
	{
		try
		{
			tunnel->Start ();
		}
		catch (const std::runtime_error &)
		{
			return !tunnel->IsRunning () && !tunnel->HasInstalledAcceptor ();
		}
		return false;
	};
	auto fallback = fixture.destination->CreateStreamingDestination (0);
	auto stale = make ();
	stale->Start ();
	auto retired = fixture.destination->GetStreamingDestination (inport);
	assert (retired && stale->HasInstalledAcceptor ());
	// Retire the exact port before its queued start can execute.
	assert (fixture.destination->RemoveStreamingDestination (inport, retired) == retired);
	assert (!stale->HasInstalledAcceptor ());
	auto active = make ();
	active->Start ();
	auto port = fixture.destination->GetStreamingDestination (inport);
	assert (port && port != retired && active->HasInstalledAcceptor ());
	const auto token = fallback->GetAcceptorToken ();
	assert (token && refused (stale) && fallback->GetAcceptorToken () == token);
	DrainReadyHandlers (fixture.service);
	assert (!Access::Started (*retired) && Access::Started (*port));
	boost::asio::post (fixture.service,
		[retired, port]
		{
			retired->Stop ();
			Access::RetainFinal (port);
		});
	DrainReadyHandlers (fixture.service);

	// Replacing a listener on the same live registration must preserve
	// final acknowledgments until the destination itself stops.
	auto successor = make ();
	successor->Start ();
	active->Stop ();
	assert (successor->HasInstalledAcceptor () && Access::HasFinal (*port));
	successor->Stop ();
	assert (!port->IsAcceptorSet () && Access::HasFinal (*port));

	// A still-bound loopback proxy cannot stand in for a retired port.
	using TCP = boost::asio::ip::tcp;
	TCP::acceptor reserve (fixture.service, TCP::endpoint (boost::asio::ip::address_v4::loopback (), 0), false);
	const auto endpoint = reserve.local_endpoint ();
	reserve.close ();
	auto paired = std::make_shared<i2p::client::I2PServerTunnelHTTP> (
		"paired", "127.0.0.1", endpoint.port () == 80 ? 81 : 80, fixture.destination, "", inport, false, true,
		endpoint.port ());
	paired->Start ();
	paired->Start ();
	assert (paired->HasBoundProxy () && port->IsAcceptorSet ());
	fixture.service.stop ();
	fixture.destination->Stop ();
	bool rejected = false;
	try
	{
		paired->Start ();
	}
	catch (const std::runtime_error &)
	{
		rejected = true;
	}
	assert (rejected && !paired->IsRunning () && !paired->HasBoundProxy ());
	TCP::acceptor reclaimed (fixture.service, endpoint, false);
	DrainReadyHandlers (fixture.service);
	assert (!Access::Started (*port) && !Access::HasFinal (*port));
	auto unavailable = make ();
	assert (unavailable->GetLocalPort () == inport && refused (unavailable));
	assert (!fixture.destination->GetStreamingDestination (inport));
}

void CheckStreamDrain (Fixture & fixture)
{
	using namespace i2p::stream;
	using i2p::test::DrainReadyHandlers;
	using TCP = boost::asio::ip::tcp;
	auto owner = std::make_shared<i2p::client::I2PService> (fixture.destination);
	auto port = std::make_shared<StreamingDestination> (fixture.destination);
	boost::asio::io_context local;
	auto & service = fixture.service;
	constexpr size_t chunk = i2p::client::I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE;
	{
		auto stream = std::make_shared<Stream> (service, port);
		auto socket = std::make_shared<TCP::socket> (local);
		auto connection = std::make_shared<DrainProbe> (owner, socket, stream);
		const std::string outgoing (i2p::client::I2P_TUNNEL_CONNECTION_STREAM_MAX_SEND_BUFFER_SIZE, 'x');
		connection->WriteToStream (reinterpret_cast<const uint8_t *> (outgoing.data ()), outgoing.size ());
		assert (!stream->GetSendBufferSize ());
		// The outstanding post already fills the send window. A read
		// from this unopened socket would fail and close the tunnel.
		connection->Receive ();
		DrainReadyHandlers (local);
		assert (!local.stopped () && !connection->IsClosed ());

		const std::string payload = std::string (chunk, 'a') + std::string (chunk, 'b') + "end";
		StreamReceiveTestAccess::Restore (*stream, payload);
		stream->SetStatusForTesting (eStreamStatusClosed);
		const auto queued = stream->GetReceiveQueueSize ();
		connection->StreamReceive ();
		connection->StreamReceive ();
		assert (queued && stream->GetReceiveQueueSize () == queued && connection->received.empty ());
		// The queued send fails after FIN. The receive path must still
		// transfer each chunk exactly once on the socket executor.
		for (size_t pos = 0; pos < payload.size (); pos += chunk)
		{
			DrainReadyHandlers (service);
			// A restart by the drain helper would mask a lost worker.
			assert (!service.stopped () && !local.stopped ());
			assert (connection->received.size () == pos && !connection->ended);
			DrainReadyHandlers (local);
			assert (!service.stopped () && !local.stopped ());
			assert (connection->received == payload.substr (0, std::min (pos + chunk, payload.size ())));
			assert (!connection->IsClosed ());
		}
		DrainReadyHandlers (service);
		assert (!service.stopped ());
		DrainReadyHandlers (local);
		assert (connection->ended == 1 && connection->IsClosed () && connection->received == payload);
		DrainReadyHandlers (service);
		assert (service.stopped () && local.stopped ());
	}
	for (bool queuedLocally : { false, true })
	{
		auto stream = std::make_shared<Stream> (service, port);
		StreamReceiveTestAccess::Restore (*stream, "retired");
		auto connection = std::make_shared<DrainProbe> (owner, std::make_shared<TCP::socket> (local), stream);
		connection->StreamReceive ();
		if (queuedLocally) DrainReadyHandlers (service);
		connection->Terminate ();
		std::weak_ptr<DrainProbe> retired = connection;
		connection.reset ();
		assert (retired.expired ());
		DrainReadyHandlers (service);
		DrainReadyHandlers (local);
		assert (!stream->GetReceiveQueueSize ());
	}
	owner->Start ();
	for (bool reading : { false, true })
	{
		// Reject both the callback submission and the subsequent close.
		// The socket, executor guards and registry slot must still retire.
		using Access = i2p::client::I2PTunnelTransferTestAccess;
		if (local.stopped ()) local.restart ();
		if (service.stopped ()) service.restart ();
		auto stream = std::make_shared<Stream> (service, port);
		auto socket = std::make_shared<TCP::socket> (local, TCP::v4 ());
		auto connection = std::make_shared<DrainProbe> (owner, socket, stream);
		assert (owner->AdmitSession (connection));
		Access::RejectSubmissions (*connection);
		if (reading)
			connection->StreamReceive ();
		else
		{
			const uint8_t byte = 1;
			connection->WriteToStream (&byte, 1);
		}
		stream->SetStatusForTesting (eStreamStatusClosed);
		DrainReadyHandlers (service);
		DrainReadyHandlers (local);
		assert (Access::attempts == 2 && connection->IsClosed () && !socket->is_open ());
		assert (!owner->GetNumHandlers () && service.stopped () && local.stopped ());
	}
	owner->Stop ();
	{
		// The failed write on an unopened socket completes asynchronously.
		// Stop must retain the WEBIRC buffer until the completion releases it.
		using Access = i2p::client::I2PTunnelIRCWriteTestAccess;
		auto stream = std::make_shared<Stream> (service, port);
		StreamReceiveTestAccess::Identify (*stream, fixture.destination->GetIdentity ());
		auto connection = std::make_shared<IRCWriteProbe> (
			owner, stream, TCP::endpoint (boost::asio::ip::address_v4::loopback (), 6667), std::string ("fixture"));
		constexpr std::string_view line = "NICK test\r\n";
		connection->Write (reinterpret_cast<const uint8_t *> (line.data ()), line.size ());
		const auto pending = Access::Pending (*connection);
		assert (pending > line.size ());
		connection->Terminate ();
		assert (Access::Pending (*connection) == pending);
		DrainReadyHandlers (service);
		assert (!Access::Pending (*connection));
	}
}

// Generate a private, short-lived test identity in memory. Handshake
// both endpoints over memory BIOs so a successful control also proves
// that the failure cases reached certificate verification.
void CheckBackendTLS (Fixture & fixture)
{
	auto tunnel = std::make_shared<I2PServerTunnel> ("tls", "127.0.0.1", 443, fixture.destination);
	I2PServerTunnelTargetMap targets;
	std::string error;
	assert (targets.Add (80, "backend.example", 443, error));
	assert (targets.Add (81, "other.example", 443, error));
	assert (targets.Add (82, "127.0.0.2", 443, error));
	assert (targets.Add (83, "::1", 443, error));
	tunnel->SetTargets (targets);
	tunnel->EnableBackendTLS ();
	auto * ctx = tunnel->GetSSLCtx ()->native_handle ();
	assert (SSL_CTX_get_verify_mode (ctx) & SSL_VERIFY_PEER);
	using Session = std::unique_ptr<SSL, decltype (&SSL_free)>;
	Session reserved (SSL_new (ctx), SSL_free);
	assert (reserved && !tunnel->ConfigureBackendTLS (reserved.get (), 22));
	SSL_set_verify (reserved.get (), SSL_VERIFY_NONE, nullptr);
	assert (!tunnel->ConfigureBackendTLS (reserved.get (), 80));

	std::unique_ptr<EVP_PKEY_CTX, decltype (&EVP_PKEY_CTX_free)> generator (
		EVP_PKEY_CTX_new_id (EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
	assert (generator && EVP_PKEY_keygen_init (generator.get ()) > 0);
	assert (EVP_PKEY_CTX_set_rsa_keygen_bits (generator.get (), 2048) > 0);
	EVP_PKEY * raw = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &raw) > 0);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> key (raw, EVP_PKEY_free);
	// Issue a distinct leaf under a private CA. Only the public root
	// reaches the temporary filesystem, through the real PEM loader.
	EVP_PKEY * rawCA = nullptr;
	assert (EVP_PKEY_keygen (generator.get (), &rawCA) > 0);
	std::unique_ptr<EVP_PKEY, decltype (&EVP_PKEY_free)> caKey (rawCA, EVP_PKEY_free);
	std::unique_ptr<X509, decltype (&X509_free)> ca (X509_new (), X509_free);
	assert (ca && X509_set_version (ca.get (), 2) == 1);
	assert (ASN1_INTEGER_set (X509_get_serialNumber (ca.get ()), 2) == 1);
	assert (X509_gmtime_adj (X509_getm_notBefore (ca.get ()), -86400));
	assert (X509_gmtime_adj (X509_getm_notAfter (ca.get ()), 86400));
	assert (X509_set_pubkey (ca.get (), caKey.get ()) == 1);
	const unsigned char issuer[] = "Private test CA";
	std::unique_ptr<X509_NAME, decltype (&X509_NAME_free)> subject (X509_NAME_new (), X509_NAME_free);
	assert (subject && X509_NAME_add_entry_by_txt (subject.get (), "CN", MBSTRING_ASC, issuer, -1, -1, 0) == 1);
	assert (X509_set_subject_name (ca.get (), subject.get ()) == 1);
	assert (X509_set_issuer_name (ca.get (), subject.get ()) == 1);
	char constraints[] = "critical,CA:TRUE";
	char usage[] = "critical,keyCertSign,cRLSign";
	auto extension = [&] (int nid, char * text)
	{
		std::unique_ptr<X509_EXTENSION, decltype (&X509_EXTENSION_free)> value (
			X509V3_EXT_nconf_nid (nullptr, nullptr, nid, text), X509_EXTENSION_free);
		assert (value && X509_add_ext (ca.get (), value.get (), -1) == 1);
	};
	extension (NID_basic_constraints, constraints);
	extension (NID_key_usage, usage);
	assert (X509_sign (ca.get (), caKey.get (), EVP_sha256 ()) > 0);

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
	assert (X509_set_issuer_name (cert.get (), subject.get ()) == 1);
	char sans[] = "DNS:backend.example,IP:127.0.0.1,IP:::1";
	std::unique_ptr<X509_EXTENSION, decltype (&X509_EXTENSION_free)> ext (
		X509V3_EXT_nconf_nid (nullptr, nullptr, NID_subject_alt_name, sans), X509_EXTENSION_free);
	assert (ext && X509_add_ext (cert.get (), ext.get (), -1) == 1);
	assert (X509_sign (cert.get (), caKey.get (), EVP_sha256 ()) > 0);
	boost::asio::ssl::context server (boost::asio::ssl::context::tls_server);
	assert (SSL_CTX_use_certificate (server.native_handle (), cert.get ()) == 1);
	assert (SSL_CTX_use_PrivateKey (server.native_handle (), key.get ()) == 1);

	auto handshake = [&] (uint16_t port, bool expired = false)
	{
		Session client (SSL_new (ctx), SSL_free), peer (SSL_new (server.native_handle ()), SSL_free);
		assert (client && peer && tunnel->ConfigureBackendTLS (client.get (), port));
		if (expired) X509_VERIFY_PARAM_set_time (SSL_get0_param (client.get ()), std::time (nullptr) + 7200);
		SSL_set_connect_state (client.get ());
		SSL_set_accept_state (peer.get ());
		for (auto * endpoint : { client.get (), peer.get () })
		{
			auto * in = BIO_new (BIO_s_mem ());
			auto * out = BIO_new (BIO_s_mem ());
			assert (in && out);
			SSL_set_bio (endpoint, in, out);
		}
		for (int step = 0; step < 32; ++step)
		{
			auto * from = step % 2 ? peer.get () : client.get ();
			auto * to = step % 2 ? client.get () : peer.get ();
			ERR_clear_error ();
			int rc = SSL_do_handshake (from);
			if (rc == 1 && from == client.get ()) return tunnel->BackendTLS ()->Finish (from, true);
			if (rc != 1 && SSL_get_error (from, rc) != SSL_ERROR_WANT_READ)
			{
				assert (from == client.get () && SSL_get_verify_result (from) != X509_V_OK);
				assert (!tunnel->BackendTLS ()->Finish (from, false));
				assert (SSL_pending (peer.get ()) == 0);
				ERR_clear_error ();
				return false;
			}
			char buf[4096];
			while (BIO_ctrl_pending (SSL_get_wbio (from)))
			{
				int size = BIO_read (SSL_get_wbio (from), buf, sizeof (buf));
				assert (size > 0 && BIO_write (SSL_get_rbio (to), buf, size) == size);
			}
		}
		assert (false);
		return false;
	};
	auto previous = tunnel->BackendTLS ();
	assert (previous && previous->Snapshot () == "backend|system|idle");
	assert (!previous->Finish (reserved.get (), true));
	assert (previous->Snapshot () == "backend|system|setup");
	Session incomplete (SSL_new (ctx), SSL_free);
	assert (incomplete && tunnel->ConfigureBackendTLS (incomplete.get (), 80));
	SSL_set_connect_state (incomplete.get ());
	assert (!previous->Finish (incomplete.get (), false));
	assert (previous->Snapshot () == "backend|system|handshake");
	assert (!handshake (80));
	assert (previous->Snapshot () == "backend|system|trust");
	const auto root
		= std::filesystem::temp_directory_path () / ("openi2pd-tls-" + std::to_string (i2p::crypto::RandomUInt32 ()));
	assert (std::filesystem::create_directory (root));
	const auto pem = (root / "ca.pem").string ();
	auto invalid = [&] (const std::string & path)
	{
		try
		{
			tunnel->EnableBackendTLS (path);
			assert (false);
		}
		catch (const std::exception &)
		{
			ERR_clear_error ();
		}
		assert (tunnel->GetSSLCtx ()->native_handle () == ctx && tunnel->BackendTLS () == previous);
	};
	invalid ("relative.pem");
	invalid (pem);
	assert (i2p::fs::AtomicWrite (pem, "invalid\n"));
	invalid (pem);
	std::unique_ptr<BIO, decltype (&BIO_free)> bundle (BIO_new (BIO_s_mem ()), BIO_free);
	assert (bundle && PEM_write_bio_X509 (bundle.get (), ca.get ()) == 1);
	char * data = nullptr;
	const auto length = BIO_get_mem_data (bundle.get (), &data);
	assert (length > 0 && i2p::fs::AtomicWrite (pem, { data, static_cast<size_t> (length) }));
	invalid (pem + std::string (1, '\0') + "suffix");
	auto loopback = [&] (bool trusted)
	{
		using TCP = boost::asio::ip::tcp;
		auto & io = fixture.service;
		if (io.stopped ()) io.restart ();
		TCP::acceptor listener (io, TCP::endpoint (boost::asio::ip::address_v4::loopback (), 0));
		auto port = std::make_shared<i2p::stream::StreamingDestination> (fixture.destination);
		auto stream = std::make_shared<i2p::stream::Stream> (io, port);
		auto connection
			= std::make_shared<BackendProbe> (tunnel, stream, listener.local_endpoint (), tunnel->GetSSLCtx ());
		auto peer = std::make_shared<boost::asio::ssl::stream<TCP::socket>> (io, server);
		auto done = std::make_shared<bool> (false);
		listener.async_accept (peer->next_layer (),
			[peer, done] (const boost::system::error_code & ec)
			{
				assert (!ec);
				peer->async_handshake (boost::asio::ssl::stream_base::server,
					[peer, done] (const boost::system::error_code &)
					{
						assert (SSL_pending (peer->native_handle ()) == 0);
						*done = true;
					});
			});
		connection->Connect (false);
		io.run_for (std::chrono::seconds (10));
		assert (*done && connection->admitted == trusted);
		assert (tunnel->BackendTLS ()->Snapshot () == (trusted ? "backend|private|verified" : "backend|system|trust"));
		if (io.stopped ()) io.restart ();
	};
	loopback (false);
	tunnel->EnableBackendTLS (pem);
	ctx = tunnel->GetSSLCtx ()->native_handle ();
	assert (std::filesystem::remove (pem));
	assert (std::filesystem::remove (root));
	auto status = tunnel->BackendTLS ();
	assert (status && status != previous && status->Snapshot () == "backend|private|idle");
	loopback (true);
	assert (handshake (80));
	assert (status->Snapshot () == "backend|private|verified");
	assert (!handshake (81));
	assert (status->Snapshot () == "backend|private|identity");
	assert (!handshake (82));
	assert (status->Snapshot () == "backend|private|identity");
	assert (handshake (83));
	assert (handshake (84));
	assert (!handshake (80, true));
	assert (status->Snapshot () == "backend|private|time");
	assert (previous->Snapshot () == "backend|system|trust");
}
} // namespace

int main ()
{
	// --- targetForPort parsing and selection
	// ------------------------------
	{
		I2PServerTunnelTargetMap targets;
		std::string error;
		assert (targets.AddSpec (80, "127.0.0.1:8080", error));
		assert (targets.AddSpec (443, "[::1]:8443", error));
		assert (targets.Size () == 2);
		assert (targets.Entries ().at (80).host == "127.0.0.1");
		assert (targets.Entries ().at (80).port == 8080);
		assert (targets.Entries ().at (443).host == "::1");

		// Malformed values and out-of-range ports are rejected.
		assert (!targets.AddSpec (81, "127.0.0.1", error) && !error.empty ());
		assert (!targets.AddSpec (81, "127.0.0.1:0", error));
		assert (!targets.AddSpec (81, "127.0.0.1:70000", error));
		assert (!targets.AddSpec (0, "127.0.0.1:80", error));

		// Selection: mapped, reserved without a mapping and plain default.
		auto selection = targets.Select (80);
		assert (selection.status == I2PServerTunnelTargetMap::Selection::Status::eTarget);
		assert (selection.port == 8080);
		selection = targets.Select (443);
		assert (selection.status == I2PServerTunnelTargetMap::Selection::Status::eTarget);
		selection = targets.Select (22); // reserved, no mapping
		assert (selection.status == I2PServerTunnelTargetMap::Selection::Status::eReset);
		selection = targets.Select (8000);
		assert (selection.status == I2PServerTunnelTargetMap::Selection::Status::eDefault);

		// The map is bounded.
		I2PServerTunnelTargetMap bounded;
		for (uint16_t port = 1; port <= i2p::client::I2P_SERVER_TUNNEL_MAX_PORT_TARGETS; ++port)
			assert (bounded.Add (static_cast<uint16_t> (port + 1000), "127.0.0.1", port, error));
		assert (!bounded.Add (9999, "127.0.0.1", 1, error));
		assert (bounded.Size () == i2p::client::I2P_SERVER_TUNNEL_MAX_PORT_TARGETS);
	}

	// --- target selection through a tunnel
	// --------------------------------
	CheckPortLifecycle ();
	Fixture fixture;
	CheckStreamDrain (fixture);
	CheckBackendTLS (fixture);
	auto tunnel = std::make_shared<I2PServerTunnel> ("targets", "127.0.0.1", 8080, fixture.destination, 0, false);
	tunnel->Start ();
	assert (tunnel->IsRunning ());
	{
		// The configured address is an IP literal, so Start() needs no DNS.
		boost::asio::ip::tcp::endpoint target;
		assert (tunnel->SelectTarget (8000, target)); // default target
		assert (target.port () == 8080);
		assert (!tunnel->SelectTarget (443, target)); // reserved without a mapping
		assert (!tunnel->SelectTarget (22, target));

		I2PServerTunnelTargetMap targets;
		std::string error;
		assert (targets.AddSpec (443, "127.0.0.1:8443", error));
		assert (targets.AddSpec (80, "localhost:8081", error)); // hostname: async, never blocks
		tunnel->SetTargets (targets);
		assert (tunnel->GetTargets ().Size () == 2);
	}

	// --- spoofedHost and hostoverride fallback
	// ----------------------------
	{
		I2PServerTunnelHTTPPolicy policy;
		policy.SetHostOverride ("override.example");
		std::string error;
		assert (policy.SetSpoofedHost (443, "secure.example", error));
		assert (policy.HostFor (443) == "secure.example");
		assert (policy.HostFor (80) == "override.example");
		assert (!policy.SetSpoofedHost (443, "bad host", error)); // space/CR/LF rejected
		assert (!policy.SetSpoofedHost (0, "zero.example", error));
		assert (policy.HostFor (443) == "secure.example"); // unchanged on failure
	}

	// --- request rejects
	// ---------------------------------------------------
	{
		I2PServerTunnelHTTPPolicy policy;
		policy.SetRejectInproxy (true);
		assert (policy.Check ("GET / HTTP/1.1\r\nX-Forwarded-For: 10.0.0.1\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nvIa: 1.1 proxy\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nForwarded: for=1.2.3.4\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nX-Forwarded-Host: proxy.local\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nX-Forwarded-Server: proxy.local\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nX-Forwarded-For : 10.0.0.1\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check (BasicGet, 100) == I2PServerTunnelRequestDecision::eAllow);
	}
	{
		I2PServerTunnelHTTPPolicy policy;
		policy.SetRejectReferer (true);
		assert (policy.Check ("GET / HTTP/1.1\r\nReferer: http://example/\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nreferer: HTTPS://example/path\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		// Java rejects absolute referers only; a local relative value is
		// allowed.
		assert (policy.Check ("GET / HTTP/1.1\r\nReferer: /local/page\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eAllow);
		assert (policy.Check (BasicGet, 100) == I2PServerTunnelRequestDecision::eAllow);
	}
	{
		I2PServerTunnelHTTPPolicy policy;
		std::string error;
		assert (policy.SetRejectUserAgents (" BadBot , evil-Crawler ", error));
		assert (policy.GetNumRejectUserAgents () == 2);
		assert (policy.Check ("GET / HTTP/1.1\r\nUser-Agent: Mozilla BadBot/1.0\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nuser-agent: EVIL-CRAWLER\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eForbidden);
		assert (policy.Check ("GET / HTTP/1.1\r\nUser-Agent: Mozilla/5.0\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eAllow);
		assert (policy.Check ("GET / HTTP/1.1\r\nUser-Agent: MYOB/6.66 (AN/ON)\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eAllow);
		assert (!policy.SetRejectUserAgents (std::string (257, 'a'), error));
		I2PServerTunnelHTTPPolicy missing;
		assert (missing.SetRejectUserAgents ("none", error));
		assert (missing.Check ("GET / HTTP/1.1\r\n\r\n", 100) == I2PServerTunnelRequestDecision::eForbidden);
		assert (missing.Check ("GET / HTTP/1.1\r\nUser-Agent: Browser\r\n\r\n", 100)
			== I2PServerTunnelRequestDecision::eAllow);
	}
	{
		I2PServerTunnelHTTPPolicy policy;
		policy.SetHostOverride (" override.example ");
		assert (policy.HostFor (80) == "override.example");
		bool threw = false;
		try
		{
			policy.SetHostOverride ("bad\r\nX-Injected: 1");
		}
		catch (const std::invalid_argument &)
		{
			threw = true;
		}
		assert (threw && policy.HostFor (80) == "override.example");
		I2PServerTunnelTargetMap targets;
		std::string error;
		assert (!targets.Add (80, "bad host", 80, error));
		assert (!targets.Add (80, std::string ("bad\0host", 8), 80, error));
	}

	// --- bounded POST/PUT window
	// ------------------------------------------
	{
		// Java 2.14.1 installs no POST throttler unless maxPosts or
		// maxTotalPosts is configured.
		I2PServerTunnelHTTPPolicy defaults;
		assert (defaults.GetPostLimit () == 0);
		assert (i2p::client::I2P_SERVER_TUNNEL_POST_WINDOW == 300);
		assert (i2p::client::I2P_SERVER_TUNNEL_DEFAULT_POST_BAN == 1200);
		assert (i2p::client::I2P_SERVER_TUNNEL_DEFAULT_POST_TOTAL_BAN == 600);
		for (uint64_t i = 0; i < 20; ++i)
			assert (defaults.Check (BasicPost, 100 + i) == I2PServerTunnelRequestDecision::eAllow);
	}
	{
		I2PServerTunnelHTTPPolicy policy;
		policy.SetPostLimit (2);
		assert (policy.GetPostLimit () == 2);
		const uint64_t now = 5000;
		assert (policy.Check (BasicPost, now) == I2PServerTunnelRequestDecision::eAllow);
		assert (policy.Check (BasicPost, now + 1) == I2PServerTunnelRequestDecision::eAllow);
		assert (policy.Check (BasicPost, now + 2) == I2PServerTunnelRequestDecision::eTooManyRequests);
		// GET requests never consume the POST budget.
		assert (policy.Check (BasicGet, now + 3) == I2PServerTunnelRequestDecision::eAllow);
		// The default total hold blocks through the window boundary; the
		// next window resets the counter only after the hold expires.
		assert (policy.Check (BasicPost, now + i2p::client::I2P_SERVER_TUNNEL_POST_WINDOW)
			== I2PServerTunnelRequestDecision::eTooManyRequests);
		assert (policy.Check (BasicPost, now + 2 + i2p::client::I2P_SERVER_TUNNEL_DEFAULT_POST_TOTAL_BAN)
			== I2PServerTunnelRequestDecision::eAllow);

		policy.SetPostLimit (0); // disabled
		for (int i = 0; i < 100; ++i)
			assert (
				policy.Check (BasicPost, 9000 + static_cast<uint64_t> (i)) == I2PServerTunnelRequestDecision::eAllow);
	}

	{
		I2PServerTunnelHTTPPolicy policy;
		auto parsed = i2p::client::ManagedTunnel::Parse (
			"v3|new|0|web|http|12000|80|-|1|0|64|3|3|5|5|0|off|2|1|60|120|0|_http._tcp=80");
		assert (parsed && parsed->publication);
		const auto options = parsed->ServerOptions ();
		assert (options["maxTotalPosts"] == "2" && options["maxPosts"] == "1");
		assert (
			options["postCheckTime"] == "60" && options["postBanTime"] == "120" && options["postTotalBanTime"] == "0");
		const auto & limits = *parsed->publication;
		policy.SetPostPolicy (limits.total, limits.perOrigin, limits.window, limits.originBan, limits.totalBan);
		i2p::data::IdentHash a, b;
		a.Fill (1);
		b.Fill (2);
		constexpr auto allow = I2PServerTunnelRequestDecision::eAllow;
		constexpr auto deny = I2PServerTunnelRequestDecision::eTooManyRequests;
		assert (policy.PostDenied () == 0);
		assert (policy.Check (BasicPost, 0) == deny);
		assert (policy.PostDenied () == 1);
		assert (policy.Check (BasicPost, 0, &a) == allow);
		assert (policy.Check ("PUT / HTTP/1.1\r\n\r\n", 1, &a) == deny);
		assert (policy.Check (BasicPost, 2, &b) == allow);
		assert (policy.Check (BasicPost, 3, &b) == deny);
		assert (policy.Check (BasicPost, 60, &a) == deny);
		assert (policy.Check (BasicGet, 60, &a) == allow);
		assert (policy.Check (BasicPost, 60, &b) == allow);
		assert (policy.Check (BasicPost, 121, &a) == allow);
		assert (policy.PostDenied () == 4);
	}

	// --- limitAction mapping
	// ----------------------------------------------
	{
		auto denyAll = i2p::client::FilterDefinition::DenyAll ();
		tunnel->SetAccessFilter (denyAll, ""); // default: filter denials drop
		assert (tunnel->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eDrop);
		tunnel->SetLimitAction ("reset");
		assert (tunnel->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eReset);
		tunnel->SetLimitAction ("drop");
		assert (tunnel->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eDrop);
		tunnel->SetLimitAction ("http");
		assert (!tunnel->UsesHTTPRejection ());
		auto http = std::make_shared<i2p::client::I2PServerTunnelHTTP> (
			"http-limit", "127.0.0.1", 8080, fixture.destination, "example.i2p", 80);
		http->SetAccessFilter (denyAll, "http");
		assert (http->UsesHTTPRejection ());
		assert (http->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eDrop);
		http->SetLimitAction ("reset");
		assert (!http->UsesHTTPRejection ());
		http->SetLimitAction ("http503");
		assert (http->UsesHTTPRejection ());
		assert (http->GetHTTPRejectionConfig ().kind == i2p::stream::HTTPRejectionConfig::Kind::e503);
		http->SetLimitAction ("http");
		assert (http->GetHTTPRejectionConfig ().kind == i2p::stream::HTTPRejectionConfig::Kind::e429);
		http->SetLimitAction ("HTTP/1.1 418 Teapot\\r\\nContent-Length: 0\\r\\nConnection: close\\r\\n\\r\\n");
		assert (http->UsesHTTPRejection ());
		assert (http->GetHTTPRejectionConfig ().kind == i2p::stream::HTTPRejectionConfig::Kind::eCustom);
		assert (http->GetHTTPRejectionConfig ().custom
			== "HTTP/1.1 418 Teapot\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
		http->SetLimitAction ("HTTP/1.1 200 OK\r\n\r\n"); // raw controls rejected
		assert (!http->UsesHTTPRejection ());
		assert (http->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eDrop);
		http->SetLimitAction ("not an HTTP response");
		assert (!http->UsesHTTPRejection ());
		tunnel->SetLimitAction ("bogus"); // unsupported value falls back
		assert (tunnel->GetAccessRejectAction () == i2p::client::TunnelAccessRejectAction::eDrop);
	}

	// Bind apply to a single immutable preview. A newer preview,
	// invalid syntax or changed input must never authorize the old one.
	{
		const auto root = std::filesystem::temp_directory_path ()
			/ ("openi2pd-reload-" + std::to_string (i2p::crypto::RandomUInt32 ()));
		assert (std::filesystem::create_directory (root));
		const auto path = root / "tunnels.conf";
		auto set = [] (const char * name, const std::string & value)
		{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
		set ("tunconf", path.string ());
		set ("tunnelsdir", (root / "unused").string ());
		i2p::client::ClientContext client;
		auto old = client.PreviewTunnelReload ();
		assert (old > 0);
		auto revision = client.PreviewTunnelReload ();
		assert (revision > 0 && revision != old && !client.ReloadConfig (old));
		assert (client.ReloadConfig (revision));
		assert (!client.ReloadConfig (revision));
		revision = client.PreviewTunnelReload ();
		assert (revision > 0);
		assert (std::ofstream (path) << "[sample]\ntype=client\nport=10000\ndestination=example.i2p\n");
		assert (!client.ReloadConfig (revision));
		assert (client.GetTunnelServices ().empty ());
		assert (client.PreviewTunnelReload () > 0);
		auto report = client.GetTunnelReloadReport ();
		assert (report.preview && report.entries.at ("sample") == i2p::client::TunnelChange::Add);
		assert (std::ofstream (path) << "[broken\n");
		assert (!client.ReloadConfig (report.ticket));
		assert (client.PreviewTunnelReload () == 0);
		i2p::config::m_Options.erase ("tunconf");
		i2p::config::m_Options.erase ("tunnelsdir");
		assert (std::filesystem::remove (path));
		assert (std::filesystem::remove (root));
	}
	// Exercise all publication outcomes independently of the reactor.
	{
		using i2p::client::SwitchTunnel;
		using i2p::client::TunnelChange;
		struct Listener
		{
			bool running = false, fail = false;
			bool IsRunning () const { return running; }
			void Stop () { running = false; }
			void Start ()
			{
				running = true;
				if (fail) throw std::runtime_error ("listener unavailable");
			}
		};
		Listener previous { true, false }, candidate { false, true };
		assert (SwitchTunnel (&previous, candidate, true) == TunnelChange::Restored);
		assert (previous.running && !candidate.running);
		previous.fail = true;
		assert (SwitchTunnel (&previous, candidate, true) == TunnelChange::RecoveryFailed);
		assert (!previous.running && !candidate.running);
		assert (SwitchTunnel (&previous, candidate, true) == TunnelChange::Failed);
		assert (!previous.running && !candidate.running);
		candidate.fail = false;
		assert (SwitchTunnel (&previous, candidate, true) == TunnelChange::Applied);
		assert (!previous.running && candidate.running);
		assert (SwitchTunnel (&candidate, previous, false) == TunnelChange::Applied);
		assert (!previous.running && !candidate.running);
		struct Partial
		{
			bool listener = false, running = false, throws = false;
			void Start ()
			{
				listener = true;
				if (throws) throw std::runtime_error ("second listener");
			}
			bool IsRunning () const { return running; }
			void Stop () { listener = running = false; }
		};
		for (bool throws : { false, true })
		{
			Partial stable { true, true, throws }, replacement { false, false, true };
			assert (SwitchTunnel (&stable, replacement, true) == TunnelChange::RecoveryFailed);
			assert (!stable.listener && !replacement.listener);
		}
	}
	// The conflicting proxy cannot claim the loopback socket.
	// An unrelated running listener must survive both transitions.
	{
		using i2p::client::SwitchTunnel;
		using i2p::client::TunnelChange;
		struct Listener final : i2p::client::I2PClientTunnel
		{
			using I2PClientTunnel::I2PClientTunnel;
			bool ReuseAddress () const override { return false; }
		};
		auto make = [&] (uint16_t port)
		{ return std::make_shared<Listener> ("reload", "", "127.0.0.1", port, fixture.destination, 80); };
		auto previous = make (0);
		previous->SetKeepAliveInterval (60);
		previous->Start ();
		const auto endpoint = previous->GetLocalEndpoint ();
		auto blocker = make (0);
		blocker->Start ();
		auto candidate = make (blocker->GetLocalEndpoint ().port ());
		assert (SwitchTunnel (previous.get (), *candidate, true) == TunnelChange::Restored);
		assert (previous->GetLocalEndpoint () == endpoint);
		assert (previous->IsRunning () && !candidate->IsRunning () && blocker->IsRunning ());
		blocker->Stop ();
		assert (SwitchTunnel (previous.get (), *candidate, true) == TunnelChange::Applied);
		assert (!previous->IsRunning () && candidate->IsRunning ());
		candidate->Stop ();
	}

	// --- Java tunnel type aliases and SOCKS ipmapping config
	// ------------------------------------------------
	{
		assert (i2p::client::NormalizeTunnelSectionType ("httpclient") == "httpproxy");
		assert (i2p::client::NormalizeTunnelSectionType ("httpserver") == "http");
		assert (i2p::client::NormalizeTunnelSectionType ("sockstunnel") == "socks");
		assert (i2p::client::NormalizeTunnelSectionType ("socksirctunnel") == "socksirc");
		assert (i2p::client::NormalizeTunnelSectionType ("ircserver") == "irc");
		for (const auto * canonical : { "httpproxy", "http", "socks", "socksirc", "irc", "connectclient",
				 "httpbidirserver", "client", "server", "unknown", "" })
			assert (i2p::client::NormalizeTunnelSectionType (canonical) == canonical);

		const auto root = std::filesystem::temp_directory_path ()
			/ ("openi2pd-aliases-" + std::to_string (i2p::crypto::RandomUInt32 ()));
		assert (std::filesystem::create_directory (root));
		const auto path = root / "tunnels.conf";
		auto set = [] (const char * name, const std::string & value)
		{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
		set ("tunconf", path.string ());
		set ("tunnelsdir", (root / "unused").string ());
		assert (std::ofstream (path) << "[hc]\ntype=httpclient\nport=12000\n"
										"[hs]\ntype=httpserver\nhost=127.0.0.1\nport=12001\n"
										"[st]\ntype=sockstunnel\nport=12002\nipmapping.192.0.2.1=example.i2p\n"
										"[sit]\ntype=socksirctunnel\nport=12003\n"
										"[is]\ntype=ircserver\nhost=127.0.0.1\nport=12004\n");
		{
			i2p::client::ClientContext client;
			assert (client.PreviewTunnelReload () > 0);
			const auto report = client.GetTunnelReloadReport ();
			for (const auto * name : { "hc", "hs", "st", "sit", "is" })
				assert (report.entries.at (name) == i2p::client::TunnelChange::Add);
			// An invalid canonical IPv4 ipmapping key rejects the preview.
			assert (std::ofstream (path) << "[st]\ntype=sockstunnel\nport=12002\n"
											"ipmapping.192.0.02.1=example.i2p\n");
			assert (client.PreviewTunnelReload () == 0);
			// A malformed mapped domain is rejected as well.
			assert (std::ofstream (path) << "[st]\ntype=sockstunnel\nport=12002\n"
											"ipmapping.192.0.2.1=bad domain\n");
			assert (client.PreviewTunnelReload () == 0);
		}
		// Actual config load: alias normalization, dotted auth/ipmapping keys
		// and section-scoped credentials must reach the instantiated
		// services without starting listeners.
		assert (std::ofstream (path) << "[cfg-socks]\ntype=sockstunnel\nport=12010\nkeys=transient\n"
										"enable=false\n"
										"ipmapping.203.0.113.10=alias.example.i2p\n"
										"auth.enabled=true\nauth.username=socks-user\n"
										"auth.password=socks-pass\n"
										"[cfg-digest]\ntype=httpclient\nport=12011\nkeys=transient\n"
										"enable=false\n"
										"auth.enabled=true\nauth.type=digest\n"
										"auth.username=digest-user\nauth.password=digest-pass\n"
										"auth.realm=digest-realm\nauth.failuredelay=125\n");
		{
			i2p::client::ClientContext client;
			const auto ticket = client.PreviewTunnelReload ();
			assert (ticket > 0);
			assert (client.ReloadConfig (ticket));
			auto services = client.GetClientTunnelsSnapshot ();
			assert (services.size () == 2);
			std::shared_ptr<i2p::proxy::SOCKSProxy> socks;
			std::shared_ptr<i2p::proxy::HTTPProxy> http;
			for (const auto & item : services)
			{
				if (auto candidate = std::dynamic_pointer_cast<i2p::proxy::SOCKSProxy> (item.second))
					socks = candidate;
				else if (auto httpCandidate = std::dynamic_pointer_cast<i2p::proxy::HTTPProxy> (item.second))
					http = httpCandidate;
			}
			assert (socks && http);
			assert (socks->GetAuth ().IsEnabled ());
			assert (socks->GetAuth ().username == "socks-user");
			assert (socks->GetAuth ().password == "socks-pass");
			assert (socks->GetIpMappings ().Lookup ("203.0.113.10") == "alias.example.i2p");
			assert (http->GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Digest);
			assert (http->GetDigestAuth ());
			assert (http->GetDigestAuth ()->HasUsableCredentials ());
			assert (http->GetAuthRealm () == "digest-realm");
			assert (http->GetAuthFailureDelayMs () == 125);
		}
		i2p::config::m_Options.erase ("tunconf");
		i2p::config::m_Options.erase ("tunnelsdir");
		assert (std::filesystem::remove (path));
		assert (std::filesystem::remove (root));
	}

	// --- Java tunnel field/option import reaches instantiated services
	// -----------------------------------------------------------------
	{
		const auto root = std::filesystem::temp_directory_path ()
			/ ("openi2pd-java-import-" + std::to_string (i2p::crypto::RandomUInt32 ()));
		assert (std::filesystem::create_directory (root));
		const auto path = root / "tunnels.conf";
		auto set = [] (const char * name, const std::string & value)
		{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
		set ("tunconf", path.string ());
		set ("tunnelsdir", (root / "unused").string ());
		assert (std::ofstream (path)
			<< "[java-irc]\ntype=ircclient\nname=java-irc\ninterface=127.0.0.1\n"
			   "listenPort=12020\ntargetDestination=chat.example.i2p\nkeys=transient\n"
			   "sharedClient=false\nenable=false\n"
			   "option.i2ptunnel.ircclient.enableDCC=true\noption.i2cp.delayOpen=true\n"
			   "[java-web]\ntype=httpserver\nname=java-web\ntargetHost=127.0.0.1\n"
			   "targetPort=12021\nspoofedHost=java.example\nkeys=transient\nenable=false\n"
			   "option.i2ptunnel.gzip=true\noption.maxPosts=3\noption.maxTotalPosts=5\n"
			   "option.postCheckTime=60\noption.rejectInproxy=true\noption.rejectReferer=true\n"
			   "option.rejectUserAgents=true\noption.userAgentRejectList=JavaBot\n"
			   "option.keepalive.i2p=false\noption.targetForPort.443=127.0.0.1:8443\n"
			   "option.spoofedHost.443=secure.example\n"
			   "[java-proxy]\ntype=httpclient\nname=java-proxy\ninterface=127.0.0.1\n"
			   "listenPort=12022\nkeys=transient\nsharedClient=false\nenable=false\n"
			   "proxyList=http://outproxy.i2p:8080/\noption.proxyAuth=true\n"
			   "option.proxyUsername=java-user\noption.proxyPassword=java-pass\n"
			   "option.i2ptunnel.httpclient.sendUserAgent=true\n"
			   "option.i2ptunnel.httpclient.disableAddressHelper=true\n"
			   "option.i2ptunnel.gzip=true\n"
			   "[java-proxy-open]\ntype=httpclient\nname=java-proxy-open\ninterface=127.0.0.1\n"
			   "listenPort=12024\nkeys=transient\nsharedClient=false\nenable=false\n"
			   "option.i2ptunnel.gzip=true\n"
			   "[java-socks]\ntype=sockstunnel\nname=java-socks\ninterface=127.0.0.1\n"
			   "listenPort=12023\nkeys=transient\nenable=false\noption.outproxyType=socks\n"
			   "option.proxyAuth=true\noption.proxyUsername=socks-user\n"
			   "option.proxyPassword=socks-pass\n"
			   "option.ipmapping.198.51.100.7=mapped.example.i2p\n");
		{
			i2p::client::ClientContext client;
			const auto ticket = client.PreviewTunnelReload ();
			assert (ticket > 0);
			const auto report = client.GetTunnelReloadReport ();
			for (const auto * name : { "java-irc", "java-web", "java-proxy", "java-proxy-open", "java-socks" })
				assert (report.entries.at (name) == i2p::client::TunnelChange::Add);
			assert (client.ReloadConfig (ticket));
			auto services = client.GetClientTunnelsSnapshot ();
			assert (services.size () == 4);
			std::shared_ptr<i2p::client::I2PClientTunnel> irc;
			std::shared_ptr<i2p::proxy::HTTPProxy> proxy;
			std::shared_ptr<i2p::proxy::HTTPProxy> openProxy;
			std::shared_ptr<i2p::proxy::SOCKSProxy> socks;
			for (const auto & item : services)
			{
				if (auto candidate = std::dynamic_pointer_cast<i2p::client::I2PClientTunnel> (item.second))
					irc = candidate;
				else if (auto candidate = std::dynamic_pointer_cast<i2p::proxy::HTTPProxy> (item.second))
				{
					const char * name
						= static_cast<const i2p::client::TCPIPAcceptor *> (candidate.get ())->GetName ();
					if (name == std::string ("java-proxy")) proxy = candidate;
					else if (name == std::string ("java-proxy-open")) openProxy = candidate;
				}
				else if (auto candidate = std::dynamic_pointer_cast<i2p::proxy::SOCKSProxy> (item.second))
					socks = candidate;
			}
			assert (irc && irc->FiltersIRC ());
			assert (irc->DelayOpen ());
			assert (irc->GetDestinations ().size () == 1 && irc->GetDestinations ().front () == "chat.example.i2p");
			assert (proxy && proxy->GetAuthScheme () == i2p::proxy::ProxyAuthScheme::Basic);
			assert (proxy->GetBasicAuth ().HasUsableCredentials ());
			assert (proxy->GetBasicAuth ().username == "java-user");
			assert (proxy->GetBasicAuth ().password == "java-pass");
			// Authenticated HTTP proxies intentionally expose no compression
			// counters and reject SetHTTPCompression(true).
			assert (proxy->HTTPCompression () == nullptr);
			assert (openProxy && openProxy->GetAuthScheme () == i2p::proxy::ProxyAuthScheme::None);
			const auto proxyCompression = openProxy->HTTPCompression ();
			assert (proxyCompression && proxyCompression->enabled.load ());
			assert (socks && socks->GetAuth ().IsEnabled ());
			assert (socks->GetAuth ().username == "socks-user");
			assert (socks->GetAuth ().password == "socks-pass");
			assert (socks->GetIpMappings ().Lookup ("198.51.100.7") == "mapped.example.i2p");

			auto servers = client.GetServerTunnelsSnapshot ();
			assert (servers.size () == 1);
			std::shared_ptr<i2p::client::I2PServerTunnelHTTP> web;
			for (const auto & item : servers)
				web = std::dynamic_pointer_cast<i2p::client::I2PServerTunnelHTTP> (item.second);
			assert (web);
			assert (web->GetAddress () == "127.0.0.1" && web->GetPort () == 12021);
			assert (web->GetPolicy ().HostFor (80) == "java.example");
			assert (web->GetPolicy ().HostFor (443) == "secure.example");
			assert (!web->IsKeepAlive ());
			const auto selected = web->GetTargets ().Select (443);
			assert (selected.status == i2p::client::I2PServerTunnelTargetMap::Selection::Status::eTarget);
			assert (selected.host == "127.0.0.1" && selected.port == 8443);
			assert (web->GetPolicy ().GetPostLimit () == 5);
			assert (web->GetPolicy ().IsRejectInproxy () && web->GetPolicy ().IsRejectReferer ());
			assert (web->GetPolicy ().GetNumRejectUserAgents () == 1);
			const auto webCompression = web->HTTPCompression ();
			assert (webCompression && webCompression->enabled.load ());

			// A malformed delayOpen value (option or direct) rejects the
			// reload instead of silently starting an active or
			// half-configured tunnel.
			assert (std::ofstream (path)
				<< "[bad-delay]\ntype=client\nport=12099\ndestination=example.i2p\n"
				   "keys=transient\nenable=false\noption.i2cp.delayOpen=maybe\n");
			assert (client.PreviewTunnelReload () == 0);
			assert (std::ofstream (path)
				<< "[bad-delay]\ntype=client\nport=12099\ndestination=example.i2p\n"
				   "keys=transient\nenable=false\ni2cp.delayOpen=maybe\n");
			assert (client.PreviewTunnelReload () == 0);
		}
		i2p::config::m_Options.erase ("tunconf");
		i2p::config::m_Options.erase ("tunnelsdir");
		assert (std::filesystem::remove (path));
		assert (std::filesystem::remove (root));
	}

	// --- persistent identity reload with delayOpen, and unsupported
	// --- proxy delayOpen rejection
	// --------------------------------------
	{
		const std::string previousDataDir = i2p::fs::GetDataDir ();
		i2p::test::TemporaryDirectory temporary;
		const auto & root = temporary.Path ();
		i2p::fs::DetectDataDir (root.string ());
		const auto path = root / "tunnels.conf";
		auto set = [] (const char * name, const std::string & value)
		{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
		set ("tunconf", path.string ());
		set ("tunnelsdir", (root / "unused").string ());
		const std::string firstConfig
			= "[persist]\ntype=client\nname=persist\nport=0\nkeys=persist.identity\n"
			  "destination=example.i2p\nenable=true\n"
			  "option.i2cp.delayOpen=true\n"
			  "option.i2cp.reduceIdleTime=30000\noption.i2cp.closeIdleTime=60000\n";
		const std::string secondConfig
			= "[persist]\ntype=client\nname=persist\nport=0\nkeys=persist.identity\n"
			  "destination=example.i2p\nenable=true\n"
			  "option.i2cp.delayOpen=true\n"
			  "option.i2cp.reduceIdleTime=45000\noption.i2cp.closeIdleTime=60000\n";
		{
			assert (std::ofstream (path) << firstConfig);
			i2p::client::ClientContext client;
			auto ticket = client.PreviewTunnelReload ();
			assert (ticket > 0);
			assert (client.ReloadConfig (ticket));
			std::shared_ptr<i2p::client::I2PClientTunnel> first;
			for (const auto & item : client.GetClientTunnelsSnapshot ())
				if (auto candidate = std::dynamic_pointer_cast<i2p::client::I2PClientTunnel> (item.second))
					if (candidate->GetName () == std::string ("persist")) first = candidate;
			assert (first && first->DelayOpen () && first->IsDelayOpenPending ());
			auto destination = first->GetLocalDestination ();
			assert (destination && destination->GetRefCounter () == 1);
			auto pool = destination->GetTunnelPool ();
			assert (pool && pool->GetDemand () == i2p::tunnel::PoolDemand::Suspended);

			// A changed section replaces the running listener while reusing
			// the persistent identity; ownership handoff keeps refcount 1.
			assert (std::ofstream (path) << secondConfig);
			ticket = client.PreviewTunnelReload ();
			assert (ticket > 0);
			assert (client.GetTunnelReloadReport ().entries.at ("persist")
				== i2p::client::TunnelChange::Replace);
			assert (client.ReloadConfig (ticket));
			std::shared_ptr<i2p::client::I2PClientTunnel> second;
			for (const auto & item : client.GetClientTunnelsSnapshot ())
				if (auto candidate = std::dynamic_pointer_cast<i2p::client::I2PClientTunnel> (item.second))
					if (candidate->GetName () == std::string ("persist")) second = candidate;
			assert (second && second != first);
			assert (second->DelayOpen () && second->IsDelayOpenPending ());
			auto reloadedDestination = second->GetLocalDestination ();
			assert (reloadedDestination == destination && reloadedDestination->GetRefCounter () == 1);
			assert (reloadedDestination->GetTunnelPool ()->GetDemand () == i2p::tunnel::PoolDemand::Suspended);

			// Java delayOpen applies to proxies too, which lack native
			// listener lifecycle support: true must fail closed on preview.
			for (const auto * type : { "httpclient", "connectclient", "sockstunnel", "socksirctunnel" })
			{
				assert (std::ofstream (path) << "[bad-proxy]\ntype=" << type
											 << "\nname=bad-proxy\nport=12098\nkeys=transient\n"
												"enable=false\noption.i2cp.delayOpen=true\n");
				assert (client.PreviewTunnelReload () == 0);
			}
		}
		i2p::config::m_Options.erase ("tunconf");
		i2p::config::m_Options.erase ("tunnelsdir");
		if (!previousDataDir.empty ()) i2p::fs::DetectDataDir (previousDataDir);
	}

	// --- administrative name helpers
	// --------------------------------------
	{
		assert (i2p::client::MakeTunnelServiceName ("admin", "section", "client", "127.0.0.1:80") == "admin");
		assert (i2p::client::MakeTunnelServiceName ("", "section", "client", "127.0.0.1:80") == "section");
		assert (i2p::client::MakeTunnelServiceName ("", "", "server", "peer:8080") == "server://peer:8080");

		assert (i2p::client::IsValidTunnelServiceName ("tunnel one"));
		assert (!i2p::client::IsValidTunnelServiceName (""));
		assert (!i2p::client::IsValidTunnelServiceName (std::string (65, 'a')));
		assert (!i2p::client::IsValidTunnelServiceName ("bad\nname"));

		assert (i2p::client::ShouldStartTunnelOnLoad (true, true));
		assert (!i2p::client::ShouldStartTunnelOnLoad (false, true));
		assert (!i2p::client::ShouldStartTunnelOnLoad (true, false));

		i2p::client::TunnelServiceNameRegistry registry;
		assert (registry.Register ("first"));
		assert (!registry.Register ("first")); // duplicate is a config error
		assert (!registry.Register (""));
		assert (registry.Size () == 1);
		assert (registry.Contains ("first"));
		registry.Clear ();
		assert (registry.Size () == 0);
		assert (registry.Register ("first"));
	}

	// --- Start/Stop idempotence and the running flag
	// ----------------------
	{
		assert (tunnel->IsRunning ());
		tunnel->Start (); // idempotent: no second acceptor failure
		assert (tunnel->IsRunning ());

		// A restart resolves the configured targetForPort literals again; the
		// hostname entry stays unresolved because the io_context never runs,
		// so its port is refused instead of blocking the service thread.
		boost::asio::ip::tcp::endpoint target;
		assert (tunnel->SelectTarget (443, target) && target.port () == 8443);
		assert (!tunnel->SelectTarget (80, target));

		tunnel->Stop ();
		assert (!tunnel->IsRunning ());
		tunnel->Stop (); // idempotent
		assert (!tunnel->IsRunning ());
		tunnel->Start ();
		assert (tunnel->IsRunning ());
		tunnel->Stop (true);
		assert (!tunnel->IsRunning ());
	}

	// A persisted revision must reject stale edits even after
	// reload. The profile format never names a filesystem path.
	{
		using i2p::client::ManagedTunnel;
		constexpr auto draft = "v1|new|0|chat|client|12000|80|example.i2p|1|0";
		assert (ManagedTunnel::Parse (draft));
		const std::string idle = "v4|new|0|chat|client|12000|80|example.i2p|0|1|64|3|3|5|5|0|off|";
		for (const auto * valid : { "0|0", "30|0", "0|86400", "30|31", "86399|86400" })
		{
			const auto parsed = ManagedTunnel::Parse (idle + valid);
			assert (parsed && parsed->idle && !parsed->publication && parsed->Encode () == idle + valid);
		}
		for (const auto * bad : { "0", "1|60", "30|30", "60|30", "0|86401", "030|60", "30|60|", "-1|60" })
			assert (!ManagedTunnel::Parse (idle + bad));
		assert (ManagedTunnel::Parse ("v4|new|0|local|socks|13000|0|-|1|0|2|3|3|5|5|0|off|60|300"));
		assert (!ManagedTunnel::Parse ("v4|new|0|web|http|13000|80|-|1|0|2|3|3|5|5|0|off|60|300"));
		const std::string web = "v3|new|0|web|http|12000|80|-|1|0|64|3|3|5|5|0|off|";
		const auto ten = web + "65535|1|86400|0|86400|a=x,b=x,c=x,d=x,e=x,f=x,g=x,h=x,i=x,j=x";
		auto publishedProfile = ManagedTunnel::Parse (ten);
		assert (publishedProfile && publishedProfile->publication && publishedProfile->Encode () == ten);
		auto mapped = publishedProfile->ServerOptions ();
		assert (mapped["i2cp.leaseSetOption.0"] == "a=x" && mapped["i2cp.leaseSetOption.9"] == "j=x");
		assert (i2p::data::LeaseSetServiceRecords (&mapped).Encoded ().size () == 62);
		assert (!ManagedTunnel::Parse (ten + ",k=x"));
		assert (ManagedTunnel::Parse (web + "0|0|1|0|0|-"));
		assert (ManagedTunnel::Parse (
			"v3|new|0|pair|httpbidirserver|12000|80|-|1|1|64|3|3|5|5|12001|system|6|1|60|1200|0|svc=foo:80"));
		auto generic
			= ManagedTunnel::Parse ("v3|new|0|svc|server|12000|80|-|1|1|64|3|3|5|5|0|off|6|0|60|1200|0|service=web");
		assert (generic && !generic->ServerOptions ().Contains ("maxPosts"));
		assert (
			!ManagedTunnel::Parse ("v3|new|0|svc|server|12000|80|-|1|1|64|3|3|5|5|0|off|6|1|60|1200|0|service=web"));
		for (auto bad : { "65536|0|60|0|0|-", "0|65536|60|0|0|-", "0|0|0|0|0|-", "0|0|86401|0|0|-", "0|0|1|86401|0|-",
				 "0|0|1|0|86401|-", "00|0|1|0|0|-", "6|1|60|0|0|k=x,k=y" })
			assert (!ManagedTunnel::Parse (web + bad));
		const auto v2 = [] (std::string_view kind, std::string_view route)
		{ return "v2|new|0|test|" + std::string (kind) + "|12000|" + std::string (route); };
		auto require = [&] (std::string_view kind, std::string_view route)
		{
			const auto text = v2 (kind, route);
			auto parsed = ManagedTunnel::Parse (text);
			assert (parsed && parsed->extended && parsed->Encode () == text);
			return *parsed;
		};
		for (auto kind : { "socks", "socksirc", "httpproxy", "connectclient" })
		{
			auto proxy = require (kind, "0|-|0|0|1024|7|8|16|16|0|off");
			assert (proxy.Listener () == 12000 && proxy.sessions == 1024);
			assert (!ManagedTunnel::Parse (v2 (kind, "1|-|0|0|1|3|3|5|5|0|off")));
			assert (!ManagedTunnel::Parse (v2 (kind, "0|-|0|0|1|3|3|5|5|0|listener")));
		}
		for (auto kind : { "client", "ircclient" })
			assert (require (kind, "80|example.i2p|0|0|1|1|1|1|1|0|listener").Listener () == 12000);
		for (auto kind : { "server", "http", "irc" })
			assert (!require (kind, "80|-|1|1|10|3|3|5|5|0|system").Listener ());
		assert (require ("httpbidirserver", "80|-|1|1|10|3|3|5|5|12001|system").Listener () == 12001);
		assert (require ("streamrserver", "9|-|1|1|10|3|3|5|5|12001|off").auxiliary == 12001);
		assert (require ("streamrclient", "9|radio.i2p|0|1|1|3|3|5|5|0|off").sessions == 1);
		assert (!ManagedTunnel::Parse (v2 ("httpbidirserver", "80|-|1|1|10|3|3|5|5|12000|system")));
		assert (!ManagedTunnel::Parse (v2 ("streamrserver", "9|-|1|1|11|3|3|5|5|12001|off")));
		assert (!ManagedTunnel::Parse (v2 ("streamrclient", "9|radio.i2p|1|1|1|3|3|5|5|0|off")));
		for (auto policy : { "0|3|3|5|5|0|off", "1025|3|3|5|5|0|off", "1|0|3|5|5|0|off", "1|8|3|5|5|0|off",
				 "1|3|9|5|5|0|off", "1|3|3|5|17|0|off", "1|3|3|5|5|0|../ca.pem" })
			assert (!ManagedTunnel::Parse (v2 ("server", std::string ("80|-|1|1|") + policy)));
		assert (!ManagedTunnel::Parse ("v1|new|0|../chat|client|12000|80|example.i2p|1|0"));
		assert (!ManagedTunnel::Parse ("v1|new|0|chat|client|12000|80|127.0.0.1|1|0"));
		assert (!ManagedTunnel::Parse ("v1|new|0|chat|client|12000|80|example.i2p|1|0\n"));
		assert (!ManagedTunnel::Parse ("v1|new|0|chat|client|12000|80|example.i2p|1|0|x"));
		assert (!ManagedTunnel::Parse ("v1|new|0|chat|server|12000|80|-|0|0"));
		assert (!ManagedTunnel::Parse ("v1|new|0|chat|server|22|80|-|1|0"));
		const auto root = std::filesystem::temp_directory_path ()
			/ ("openi2pd-profiles-" + std::to_string (i2p::crypto::RandomUInt32 ()));
		assert (std::filesystem::create_directory (root));
		i2p::fs::DetectDataDir (root.string ());
		i2p::client::ClientContext client;
		client.LoadManagedProfiles ();
		assert (!client.SaveManagedProfile ("v1|new|0|web|server|12000|80|-|1|0"));
		assert (client.SaveManagedProfile (draft));
		assert (!client.SaveManagedProfile (draft));
		const auto records = client.ManagedProfiles ();
		assert (records.size () == 1);
		auto profile = ManagedTunnel::Parse (records.front ());
		assert (profile && profile->revision == 1 && ManagedTunnel::ValidId (profile->id));
		profile->port = 13000;
		profile->extended = true;
		profile->sessions = 4;
		profile->pool.inboundQuantity = 2;
		assert (client.SaveManagedProfile (profile->Encode ()));
		assert (!client.SaveManagedProfile (profile->Encode ()));
		i2p::client::ClientContext restored;
		restored.LoadManagedProfiles ();
		assert (restored.ManagedProfiles () == client.ManagedProfiles ());
		assert (!restored.SaveManagedProfile (profile->Encode ()));
		const auto leaf = "managed-" + profile->id;
		assert (!restored.RetireManagedProfile (profile->Encode ()));
		const auto prior = restored.ManagedProfiles ().front ();
		auto upgraded = ManagedTunnel::Parse (prior);
		assert (upgraded && !upgraded->idle && upgraded->extended);
		upgraded->idle = i2p::client::ManagedIdlePolicy { 30, 60 };
		assert (restored.SaveManagedProfile (upgraded->Encode ()));
		const auto reviewed = restored.ManagedProfiles ().front ();
		i2p::client::ClientContext idleRestart;
		idleRestart.LoadManagedProfiles ();
		assert (idleRestart.ManagedProfiles () == restored.ManagedProfiles ());
		auto downgrade = ManagedTunnel::Parse (reviewed);
		assert (downgrade && downgrade->extended && downgrade->sessions == 4 && downgrade->pool.inboundQuantity == 2);
		assert (downgrade->idle && downgrade->idle->reduceSeconds == 30 && downgrade->idle->suspendSeconds == 60);
		downgrade->idle.reset ();
		assert (!restored.SaveManagedProfile (downgrade->Encode ()));
		downgrade->extended = false;
		assert (!restored.SaveManagedProfile (downgrade->Encode ()));
		assert (!restored.SaveManagedProfile ("v2|new|0|local|socks|13000|0|-|0|0|2|3|3|5|5|0|off"));
		assert (!restored.SaveManagedProfile ("v2|new|0|radio|streamrclient|14000|9|radio.i2p|0|1|1|3|3|5|5|0|off"));
		// Interrupt the storage call on either side of the
		// atomic replacement. Reopen the real directory in
		// a fresh context, independent of the old inventory.
		auto interrupt = [&] (const std::string & record, bool published, bool disconnected)
		{
			using i2p::data::StorageArtifact;
			const auto parsed = ManagedTunnel::Parse (record);
			assert (parsed);
			const auto stem = "managed-" + parsed->id;
			const auto filename = stem + ".profile";
			i2p::client::ClientContext interrupted;
			interrupted.LoadManagedProfiles ();
			auto identity = [&]
			{
				i2p::data::PrivateKeys keys;
				assert (interrupted.LoadPrivateKeys (keys, stem + ".identity"));
				return keys.GetPublic ()->GetIdentHash ();
			};
			const auto retained = identity ();
			unsigned int writes = 0, reads = 0;
			std::string visible = record;
			i2p::data::InstallArtifactStorage (
				[&] (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
				{
					assert (kind == StorageArtifact::TunnelProfile && name == filename);
					const std::string_view marker (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
					assert (marker == "retired-v1" && ++writes == 1);
					if (published)
					{
						assert (i2p::fs::AtomicWritePrivate ((root / filename).string (), marker));
						visible = marker;
					}
					if (disconnected) throw std::runtime_error ("storage disconnected");
					return false;
				},
				{ },
				[&] (std::string_view name, std::span<char> output) -> size_t
				{
					assert (name == filename && ++reads <= 2);
					if (writes && disconnected) return 0;
					assert (visible.size () <= output.size ());
					return visible.copy (output.data (), output.size ());
				});
			assert (!interrupted.RetireManagedProfile (record));
			i2p::data::ClearArtifactStorage ();
			assert (reads == 2 && writes == 1);
			interrupted.LoadManagedProfiles ();
			assert (interrupted.ManagedProfiles ().empty () == (published || disconnected));
			assert (!interrupted.SaveManagedProfile (record));
			assert (!interrupted.RetireManagedProfile (record));
			assert (!interrupted.PreviewTunnelReload ());
			assert (identity () == retained);
			i2p::client::ClientContext recovered;
			recovered.LoadManagedProfiles ();
			const auto live = recovered.ManagedProfiles ();
			if (published)
			{
				assert (live.empty ());
				assert (!recovered.RetireManagedProfile (record));
			}
			else
				assert (live.size () == 1 && live.front () == record);
		};
		interrupt (reviewed, false, false);
		interrupt (reviewed, false, true);
		assert (restored.RetireManagedProfile (reviewed));
		assert (!restored.RetireManagedProfile (reviewed));
		i2p::client::ClientContext restarted;
		restarted.LoadManagedProfiles ();
		assert (restarted.ManagedProfiles ().empty ());
		assert (restarted.SaveManagedProfile (draft));
		assert (!restarted.RetireManagedProfile (reviewed));
		const auto successor = ManagedTunnel::Parse (restarted.ManagedProfiles ().front ());
		assert (successor && successor->id != profile->id);
		const auto replacement = "managed-" + successor->id;
		interrupt (successor->Encode (), true, true);
		i2p::client::ClientContext afterLoss;
		afterLoss.LoadManagedProfiles ();
		assert (afterLoss.SaveManagedProfile ("v1|new|0|retry|client|14000|80|example.i2p|1|0"));
		const auto pending = afterLoss.ManagedProfiles ();
		assert (pending.size () == 1);
		const auto last = ManagedTunnel::Parse (pending.front ());
		assert (last && last->name == "retry");
		interrupt (pending.front (), true, false);
		const auto extra = "managed-" + last->id;
		assert (std::filesystem::remove (root / (extra + ".profile")));
		assert (std::filesystem::remove (root / (extra + ".identity")));
		assert (std::filesystem::remove (root / (replacement + ".profile")));
		assert (std::filesystem::remove (root / (replacement + ".identity")));
		assert (std::filesystem::exists (root / (leaf + ".identity")));
		assert (std::filesystem::remove (root / (leaf + ".identity")));
		assert (std::filesystem::remove (root / (leaf + ".profile")));
		// The reviewed v3 record survives restart. Neither a stale
		// writer nor an older UI may remove its policy by omission.
		const auto allowlist = root / "managed-server-ports";
		assert (i2p::fs::AtomicWritePrivate (allowlist.string (), "12000\n"));
		i2p::client::ClientContext author;
		author.LoadManagedProfiles ();
		assert (author.SaveManagedProfile (ten));
		i2p::client::ClientContext reader;
		reader.LoadManagedProfiles ();
		const auto saved = reader.ManagedProfiles ();
		assert (saved.size () == 1);
		auto edited = ManagedTunnel::Parse (saved.front ());
		assert (edited && edited->revision == 1 && edited->publication == publishedProfile->publication);
		auto older = *edited;
		older.publication.reset ();
		assert (!reader.SaveManagedProfile (older.Encode ()));
		edited->publication->records.clear ();
		edited->publication->perOrigin = 4;
		assert (reader.SaveManagedProfile (edited->Encode ()));
		assert (!reader.SaveManagedProfile (saved.front ()));
		assert (!reader.RetireManagedProfile (saved.front ()));
		assert (reader.RetireManagedProfile (reader.ManagedProfiles ().front ()));
		assert (std::filesystem::remove (root / ("managed-" + edited->id + ".profile")));
		assert (std::filesystem::remove (root / ("managed-" + edited->id + ".identity")));
		assert (std::filesystem::remove (allowlist));
		assert (std::filesystem::remove (root));
	}
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test sam stream lifecycle.
 *
 * Exercises SAM session state: bounded synchronized accept-queue
 * transfer, FIFO and concurrent producers, binary STREAM ACCEPT
 * handoff over loopback, serialized datagram sends with handler-owned
 * buffers, and a singleThread=false destination whose Stream executor
 * mutates state while the SAM executor polls, closes and drains it.
 *
 */

#include <algorithm>
#include <atomic>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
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
#include "Gzip.h"
#include "LeaseSet.h"
#include "Modern.h"
#include "SecureBytes.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "io-context-drain.h"

namespace i2p::tunnel
{
// The test owns a real pool so SAM session readiness checks see an
// established outbound tunnel without a running router.
struct TunnelPoolTestAccess
{
	static void AddOutbound (TunnelPool & pool, std::shared_ptr<OutboundTunnel> tunnel)
	{
		std::lock_guard<std::mutex> l (pool.m_OutboundTunnelsMutex);
		pool.m_OutboundTunnels.insert (std::move (tunnel));
	}
};
}

namespace i2p::stream
{
struct StreamingRegistrationTestAccess
{
	static inline unsigned attempts = 0;
	static void RefuseFirstAccept (StreamingDestination & destination)
	{
		attempts = 0;
		destination.m_AcceptorPostCheckpointForTesting = []
		{
			if (++attempts == 1) throw std::bad_alloc ();
		};
	}

	static void Finish (StreamingDestination & destination, unsigned expected)
	{
		destination.m_AcceptorPostCheckpointForTesting = nullptr;
		assert (attempts == expected);
	}
};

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
	static void HoldSends (Stream & stream) { stream.m_IsSendTime = false; }
	static std::string TakeSends (Stream & stream)
	{
		std::string bytes (stream.GetSendBufferSize (), '\0');
		const auto size = stream.m_SendBuffer.Get (reinterpret_cast<uint8_t *> (bytes.data ()), bytes.size ());
		assert (size == bytes.size ());
		return bytes;
	}
};
}

namespace i2p::client
{
// The destination keeps the LeaseSet installer protected; the test installs
// a current local record to complete the asynchronous readiness handshake.
struct LeaseSetLookupTestAccess
{
	static void Install (LeaseSetDestination & destination, std::shared_ptr<const i2p::data::LocalLeaseSet> leases)
	{
		destination.SetLeaseSet (std::move (leases));
	}
};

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

	static auto DatagramReceiver (SAMSocket & socket, const std::shared_ptr<SAMSession> & session)
	{
		return socket.MakeRawDatagramReceiver (session);
	}
	static bool Listen (SAMSocket & socket, const std::shared_ptr<SAMSession> & session,
		const std::shared_ptr<i2p::datagram::DatagramDestination> & destination, uint8_t protocol)
	{
		return socket.RegisterDatagramReceiver (session, destination, protocol);
	}
	static void Unlisten (SAMSocket & socket) { socket.ResetAllDatagramReceivers (); }
	static void Create (SAMSocket & socket, std::string_view options) { socket.ProcessSessionCreate (options); }
	static void AddSubsession (SAMSocket & socket, std::string_view options) { socket.ProcessSessionAdd (options); }
	static void SetVersion (SAMSocket & socket, int version) { socket.m_Version = version; }
	static void PrepareControl (SAMSocket & socket)
	{
		socket.m_IsHandshakeDone = true;
		socket.m_Version = MAX_SAM_VERSION;
	}
	static bool ProbeReading (const SAMSocket & socket)
	{
		return socket.m_IsReading && socket.m_IsProbeRead;
	}
	static size_t BufferedControl (const SAMSocket & socket) { return socket.m_InputSize; }
	static uint64_t UdpForwardGeneration (const SAMSocket & socket) { return socket.m_UdpForwardGeneration; }
	static bool HasPendingUdpForward (const SAMSocket & socket) { return socket.m_UdpForwardPending.has_value (); }
	static bool HasUdpForwardResolver (const SAMSocket & socket)
	{
		return static_cast<bool> (socket.m_UdpForwardResolver);
	}
	static void ElapseUdpForward (SAMSocket & socket)
	{
		socket.m_ResolverTimer.expires_at (std::chrono::steady_clock::now ());
	}
	static void ResolveUdpForward (SAMSocket & socket, uint64_t generation,
		std::optional<boost::asio::ip::address> address)
	{
		socket.HandleUdpForwardResolved (generation, address);
	}
	static void ExpireUdpForward (SAMSocket & socket, uint64_t generation)
	{
		socket.HandleUdpForwardResolveTimeout (generation);
	}
	static auto DatagramPosts (const SAMBridge & bridge) { return bridge.m_DatagramPosts; }
	static auto StreamAcceptor (SAMSocket & socket, const std::shared_ptr<SAMSession> & session,
		std::optional<boost::asio::ip::tcp::endpoint> forward = { })
	{
		return socket.MakeStreamAcceptor (session, forward);
	}
	static auto ConnectCallback (SAMSocket & socket, const std::shared_ptr<SAMSession> & session,
		LeaseSetDestination::BlindedReplyCheck check = { })
	{
		return socket.MakeConnectCallback (session, std::move (check));
	}
	static void StageConnectPrefix (SAMSocket & socket, std::string_view prefix, bool silent)
	{
		assert (prefix.size () <= SAM_SOCKET_BUFFER_SIZE);
		std::ranges::copy (prefix, socket.m_Buffer);
		socket.m_BufferOffset = prefix.size ();
		socket.m_IsSilent = silent;
		socket.m_IsCommandPending = true;
		socket.m_ConnectDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
	}
	static size_t PendingConnectBytes (const SAMSocket & socket) { return socket.m_BufferOffset; }
	static void ExpireConnect (SAMSocket & socket)
	{
		using namespace std::chrono;
		socket.m_IsCommandPending = true;
		const auto deadline = steady_clock::now () + seconds (30);
		socket.m_ConnectDeadline = deadline;
		socket.ScheduleConnectCheck (deadline + milliseconds (100));
		assert (socket.m_Timer.expiry () == deadline);
		socket.m_ConnectDeadline = steady_clock::now ();
		socket.HandleStreamConnectTimer (boost::asio::error::operation_aborted);
		assert (socket.m_ConnectDeadline && socket.m_WriteQueue.empty ());
	}
	static void CheckConnect (SAMSocket & socket) { socket.HandleStreamConnectTimer ({ }); }
	static auto NamingCallback (SAMSocket & socket, const std::shared_ptr<SAMSession> & session,
		LeaseSetDestination::BlindedReplyCheck check = { }, bool mapped = false)
	{
		const bool plain = mapped || !check;
		return socket.MakeNamingCallback ("test.i2p", false, plain, session, std::move (check));
	}
	static void SendByte (SAMSocket & socket)
	{
		const uint8_t byte = 1;
		socket.SendStreamData (&byte, 1);
	}

	static bool HasWrites (const SAMSocket & socket) { return !socket.m_WriteQueue.empty (); }

	static void SetID (SAMSocket & socket, std::string_view id) { socket.SetID (id); }

	/// Give a freshly created session a current local LeaseSet and an
	/// established outbound tunnel, then deliver the pending readiness reply.
	static void MakeSessionReady (SAMBridge & bridge, const std::string & id)
	{
		auto session = bridge.FindSession (id);
		assert (session);
		auto destination = session->GetLocalDestination ();
		assert (destination && destination->GetIdentity ());
		using namespace i2p::data;
		std::array<uint8_t, 256> encryptionKey { };
		if (const uint8_t * key = destination->GetIdentity ()->GetEncryptionPublicKey ())
			memcpy (encryptionKey.data (), key, encryptionKey.size ());
		auto leaseSet = std::make_shared<LocalLeaseSet> (destination->GetIdentity (), encryptionKey.data (),
			std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> { });
		assert (leaseSet->LocalLeaseSet::GetBuffer () && leaseSet->LocalLeaseSet::GetBufferLen ());
		leaseSet->SetExpirationTime ((static_cast<uint64_t> (i2p::util::GetSecondsSinceEpoch ()) + 300) * 1000ULL);
		destination->SetPublic (false);
		LeaseSetLookupTestAccess::Install (*destination, leaseSet);
		auto pool = destination->GetTunnelPool ();
		assert (pool);
		if (!pool->HasOutboundTunnels ())
		{
			auto outbound = std::make_shared<i2p::tunnel::ZeroHopsOutboundTunnel> ();
			outbound->SetState (i2p::tunnel::eTunnelStateEstablished);
			i2p::tunnel::TunnelPoolTestAccess::AddOutbound (*pool, outbound);
		}
		for (const auto & socket : bridge.ListSockets (id))
		{
			if (socket->GetSocketType () != SAMSocketType::eSAMSocketTypeSession) continue;
			socket->m_Timer.cancel ();
			socket->HandleSessionReadinessCheckTimer ({ });
		}
	}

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
		auto local = session->GetLocalDestination ();
		socket->m_ArmedAcceptorDestination = local->GetStreamingDestination (socket->m_ListenPort);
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
	static std::weak_ptr<uint8_t[]> ReceiveStorage (const SAMSocket & socket) { return socket.m_StreamReadBuffer; }
	static void FeedControl (SAMSocket & socket, std::string_view bytes)
	{
		// Supply one deterministic read independent of TCP segmentation.
		assert (!socket.m_IsReading && !socket.m_InputSize && bytes.size () <= SAM_SOCKET_BUFFER_SIZE);
		std::copy (bytes.begin (), bytes.end (), socket.m_InputBuffer);
		socket.HandleMessage ({ }, bytes.size ());
	}
	static void AssertReadGuardsBufferedCommand (SAMSocket & socket)
	{
		assert (socket.m_SocketType == SAMSocketType::eSAMSocketTypeUnknown);
		socket.m_IsHandshakeDone = true;
		static constexpr std::string_view command = "PING\n";
		std::copy (command.begin (), command.end (), socket.m_InputBuffer);
		socket.m_InputSize = command.size ();
		socket.m_IsReading = true;
		socket.m_IsCommandPending = false;
		socket.m_IsReplyQueued = false;
		socket.ProcessBufferedCommands ();
		// The pending kernel read targets m_InputBuffer; buffered commands
		// must wait instead of being consumed and acknowledged out of order.
		assert (socket.m_InputSize == command.size ());
		assert (socket.m_IsReading);
		assert (socket.m_WriteQueue.empty ());
		socket.m_InputSize = 0;
		socket.m_IsReading = false;
	}
	static void LateControlFrame (SAMSocket & socket)
	{
		socket.m_IsHandshakeDone = true;
		socket.ArmControlDeadline (SAM_CONTROL_PARTIAL_TIMEOUT, "incomplete command");
		socket.m_ControlDeadline.expires_at (std::chrono::steady_clock::now ());
		FeedControl (socket, "PING\n");
		assert (socket.GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated);
		assert (!socket.m_ControlDeadlineReason && socket.m_WriteQueue.empty ());
	}
	static bool MonitoringAccept (const SAMSocket & socket, size_t expected)
	{
		return socket.m_SocketType == SAMSocketType::eSAMSocketTypeAcceptor && socket.m_IsReading
			&& !socket.m_IsReceiving && socket.m_InputSize == expected && socket.m_ControlReadOffset == expected;
	}
	static bool AtAcceptLimit (const SAMSocket & socket)
	{
		return socket.m_SocketType == SAMSocketType::eSAMSocketTypeAcceptor && !socket.m_IsReading
			&& !socket.m_IsReceiving && socket.m_InputSize == SAM_PENDING_ACCEPT_CAPACITY;
	}
	static size_t PendingSendBytes (const SAMSocket & socket) { return socket.m_PendingStreamSendBytes; }
	static bool AtSendLimit (const SAMSocket & socket)
	{
		return !socket.m_IsReading && !socket.m_IsReceiving
			&& socket.m_PendingStreamSendBytes == SAM_STREAM_MAX_SEND_BUFFER_SIZE;
	}
	static void Rearm (const std::shared_ptr<SAMSession> & session)
	{
		SAMSocket::ArmQueuedAcceptOnService (session, session->ListenPort);
	}

	static void ForwardDirect (SAMSocket & socket, std::string_view params) { socket.ProcessStreamForward (params); }
	static uint64_t ForwardGeneration (const SAMSocket & socket) { return socket.m_ForwardGeneration; }
	static void ElapseForward (SAMSocket & socket) { socket.m_Timer.expires_at (std::chrono::steady_clock::now ()); }
	static void ExpireForward (SAMSocket & socket, uint64_t generation)
	{
		socket.HandleForwardTimeout (generation);
	}
	static void ResolveForward (SAMSocket & socket, const std::shared_ptr<SAMSession> & session,
		uint64_t generation, std::optional<boost::asio::ip::tcp::endpoint> endpoint)
	{
		socket.HandleStreamForwardResolved (session, session->ListenPort, session->Name, true, generation, endpoint);
	}
	static size_t PendingWrites (const SAMSocket & socket) { return socket.m_WriteQueue.size (); }
	static void StartForward (SAMSocket & socket, const std::shared_ptr<i2p::stream::Stream> & stream,
		boost::asio::ip::tcp::endpoint endpoint, const std::shared_ptr<std::atomic<size_t>> & count)
	{
		SAMSocket::PendingForward pending;
		count->fetch_add (1);
		pending.count = count;
		socket.HandleI2PForwardOnService (stream, endpoint, std::move (pending));
	}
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

	void WriteBounded (boost::asio::io_context & io, std::string_view data)
	{
		bool written = false;
		io.restart ();
		boost::asio::async_write (socket, boost::asio::buffer (data.data (), data.size ()),
			[&] (const boost::system::error_code & ec, size_t count)
			{
				assert (!ec && count == data.size ());
				written = true;
			});
		io.run_for (std::chrono::seconds (5));
		assert (written);
	}

	void ExpectClose (boost::asio::io_context & io)
	{
		assert (pending.empty ());
		std::array<char, 1> trailing { };
		bool closed = false;
		io.restart ();
		socket.async_read_some (boost::asio::buffer (trailing), [&] (const boost::system::error_code & ec, size_t size)
			{
				closed = !size && (ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset
					|| ec == boost::asio::error::connection_aborted);
			});
		io.run_for (std::chrono::seconds (5));
		assert (closed);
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

template <typename F> void WaitForSAM (SAMBridge & bridge, F && predicate)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	bool ready = false;
	do
	{
		RunOnSAMService (bridge, [&] () { ready = predicate (); });
		if (!ready) std::this_thread::sleep_for (std::chrono::milliseconds (5));
	} while (!ready && std::chrono::steady_clock::now () < deadline);
	assert (ready);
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
	using TLSClient = ssl::stream<ip::tcp::socket>;
	auto exchange = [&] (ip::tcp::endpoint ep, std::string_view request, size_t expected,
						std::function<void (TLSClient &, io_context &)> afterReply = { })
	{
		io_context io;
		TLSClient client (io, trust);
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
		if (afterReply) afterReply (client, io);
		return reply;
	};
	constexpr std::string_view ok = "HELLO REPLY RESULT=OK";
	assert (exchange (sam, "HELLO VERSION\n", ok.size ()) == ok);
	// A TLS peer can disappear while waiting for an incoming stream.
	// The outstanding read must use the negotiated TLS adapter.
	std::shared_ptr<SAMSession> tlsSession;
	RunOnSAMService (bridge,
		[&] ()
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping params;
			auto created = bridge.CreateSession (
				"tls-accept", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (), params);
			assert (created);
			tlsSession = *created;
		});
	constexpr std::string_view request = "HELLO VERSION MIN=3.2 MAX=3.2\nSTREAM ACCEPT ID=tls-accept\n";
	constexpr std::string_view replies = "HELLO REPLY RESULT=OK VERSION=3.2\nSTREAM STATUS RESULT=OK\n";
	assert (exchange (sam, request, replies.size ()) == replies);
	WaitForSAM (bridge, [&] () { return !bridge.GetControlConnectionCount (); });
	// Send a new TLS record after STATUS. A direct read of the underlying
	// socket would deliver ciphertext to Streaming even if it detected EOF.
	auto transfer = [&] (TLSClient & client, io_context & io)
	{
		using namespace std::string_view_literals;
		using Access = SAMDatagramTestAccess;
		using StreamAccess = i2p::stream::StreamReceiveTestAccess;
		constexpr auto payload = "tls\0\nQUIT\n"sv;
		constexpr auto response = "data\0\n"sv;
		bool sent = false;
		io.restart ();
		async_write (client, buffer (payload.data (), payload.size ()), [&] (auto ec, size_t count)
			{
				assert (!ec && count == payload.size ());
				sent = true;
			});
		io.run_for (std::chrono::seconds (5));
		assert (sent);
		const auto sockets = bridge.ListSockets ("tls-accept");
		assert (sockets.size () == 1);
		const auto & accepted = sockets.front ();
		WaitForSAM (bridge, [&] () { return Access::MonitoringAccept (*accepted, payload.size ()); });
		auto peerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		std::shared_ptr<i2p::stream::Stream> incoming;
		RunOnSAMService (bridge,
			[&] ()
			{
				auto destination = tlsSession->GetLocalDestination ()->GetStreamingDestination ();
				incoming = destination->CreateStreamForTesting ();
				assert (incoming);
				StreamAccess::HoldSends (*incoming);
				StreamAccess::SetIdentity (*incoming, peerKeys.GetPublic ());
				incoming->SetPorts (17, 18);
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				StreamAccess::Restore (*incoming, reinterpret_cast<const uint8_t *> (response.data ()), response.size ());
				assert (destination->OfferIncomingStreamForTesting (incoming));
			});
		std::string expected = peerKeys.GetPublic ()->ToBase64 () + " FROM_PORT=17 TO_PORT=18\n";
		expected.append (response);
		std::string received (expected.size (), '\0');
		bool payloadRead = false;
		io.restart ();
		async_read (client, buffer (received), [&] (auto ec, size_t count)
			{
				assert (!ec && count == expected.size ());
				payloadRead = true;
			});
		io.run_for (std::chrono::seconds (5));
		assert (payloadRead && received == expected);
		WaitForSAM (bridge, [&] () { return incoming->GetSendBufferSize () == payload.size (); });
		RunOnSAMService (bridge,
			[&] ()
			{
				assert (StreamAccess::TakeSends (*incoming) == payload);
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				accepted->Terminate ("TLS transfer complete");
			});
	};
	assert (exchange (sam, request, replies.size (), transfer) == replies);
	RunOnSAMService (bridge,
		[&] ()
		{
			auto dest = tlsSession->GetLocalDestination ();
			assert (dest && !dest->IsAcceptingStreams ());
			bridge.CloseSession ("tls-accept");
			if (dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
		});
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

void TestSAMRequiredSecret ()
{
	using namespace i2p::data;
	ClearI2CPBlindingInfos ();
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto identity = keys.GetPublic ();
	std::shared_ptr<const BlindedPublicKey> target = std::make_shared<BlindedPublicKey> (identity);
	assert (target->IsValid () && !target->RequiresSecret ());
	std::vector<uint8_t> auth;
	assert (ResolveSAMBlindedDestination (target, auth) && auth.empty ());
	I2CPBlindingInfo info;
	info.identity = identity;
	info.signingKeyType = identity->GetSigningKeyType ();
	info.signingKey.assign (identity->GetSigningPublicKeyBuffer (),
		identity->GetSigningPublicKeyBuffer () + identity->GetSigningPublicKeyLen ());
	info.hasSecret = true;
	StoreI2CPBlindingInfo (info);
	// A bare b33 cannot bypass an explicit empty FLAG_SECRET.
	assert (!ResolveSAMBlindedDestination (target, auth) && auth.empty ());
	assert (!ResolveSAMBlindedAuthSecret (*target, auth) && auth.empty ());
	info.secret = "synthetic-binding";
	StoreI2CPBlindingInfo (info);
	assert (ResolveSAMBlindedDestination (target, auth) && target->RequiresSecret () && target->HasSecret ());
	assert (auth.empty ());
	ClearI2CPBlindingInfos ();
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

	// Java resolves the session before handing SILENT to CONNECT or ACCEPT.
	// A missing destination or a bad port must not obscure an unknown ID.
	for (const auto * request : { "STREAM ACCEPT ID=missing SILENT=true\n",
			 "STREAM CONNECT ID=missing SILENT=true\n",
			 "STREAM CONNECT ID=missing FROM_PORT=65536 DESTINATION=bad SILENT=true\n" })
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write (request);
		assert (client.ReadLine () == "STREAM STATUS RESULT=INVALID_ID\n");
		client.ExpectClose (io);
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
		for (const auto * request : { "STREAM ACCEPT ID=policy-master SILENT=true\n",
				 "STREAM CONNECT ID=policy-master SILENT=true\n" })
		{
			SamTestClient other (io, endpoint);
			other.Handshake ();
			other.Write (request);
			assert (other.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Specified ID is not a STREAM session\"\n");
			other.ExpectClose (io);
		}
		client.Write (add + " trustedRouters=AQ==\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR ID=\"policy-child\" "
			"MESSAGE=\"Incompatible tunnel peer policy\"\n");
		auto owner = bridge.FindSession ("policy-master");
		assert (owner);
		auto local = owner->GetLocalDestination ();
		assert (local);
		auto incumbent = local->TryCreateStreamingDestination (8123);
		assert (incumbent);
		client.Write (add + "\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR ID=\"policy-child\" "
			"MESSAGE=\"Streaming listen port is unavailable\"\n");
		assert (local->GetStreamingDestination (8123) == incumbent);
		assert (!bridge.FindSession ("policy-child"));
		assert (local->RemoveStreamingDestination (8123, incumbent) == incumbent);
		incumbent->Stop ();
		client.Write (add + "\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=OK ID=\"policy-child\"\n");
		auto predecessor = bridge.FindSession ("policy-child");
		auto retired = local->GetStreamingDestination (8123);
		assert (predecessor && retired);
		client.Write ("SESSION REMOVE ID=policy-child\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=OK ID=\"policy-child\"\n");
		assert (!local->GetStreamingDestination (8123));
		client.Write (add + "\n");
		assert (client.ReadLine () == "SESSION STATUS RESULT=OK ID=\"policy-child\"\n");
		auto successor = local->GetStreamingDestination (8123);
		assert (successor && successor != retired);
		RunOnSAMService (bridge, [&] () { predecessor->StopLocalDestination (); });
		predecessor.reset ();
		assert (!local->RemoveStreamingDestination (8123, retired));
		assert (local->GetStreamingDestination (8123) == successor);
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

	// A refused listener must release its session ID before writing
	// the error. A late write completion cannot close its successor.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		SamTestClient client (io, listener.local_endpoint ());
		auto control = std::make_shared<SAMSocket> (bridge);
		listener.accept (control->GetSocket ());
		const auto keys = makeKeys ();
		auto owner = createSession ("port-owner", keys.ToBase64 (), SAMStreamDirection::eSAMStreamDirectionBoth);
		std::shared_ptr<SAMSession> replacement;
		RunOnSAMService (bridge,
			[&] ()
			{
				auto local = owner->GetLocalDestination ();
				auto datagrams = local->CreateDatagramDestination ();
				assert (datagrams);
				auto conflict = datagrams->ClaimRawReceiver ([] (auto...) { }, 9011, PROTOCOL_TYPE_RAW);
				assert (conflict);
				const auto before = local->GetRefCounter ();
				bridge.AddSocket (control);
				SAMDatagramTestAccess::Create (*control,
					"STYLE=RAW ID=raw-retry LISTEN_PORT=9011 DESTINATION=" + keys.ToBase64 ());
				assert (!bridge.FindSession ("raw-retry") && local->GetRefCounter () == before);
				assert (conflict && conflict.Reset ());
				i2p::util::Mapping params;
				auto successor = bridge.CreateSession (
					"raw-retry", SAMSessionType::eSAMSessionTypeRaw, keys.ToBase64 (), params);
				assert (successor);
				replacement = *successor;
			});
		assert (client.ReadLine () == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Datagram listener unavailable\"\n");
		client.ExpectClose (io);
		assert (bridge.FindSession ("raw-retry") == replacement);
		closeSession ("raw-retry", replacement);
		closeSession ("port-owner", owner);
	}

	// Rejected reuse cannot renew the live offline signer. Use a
	// separately serialized, identity-bound b33 section so the
	// authorization mismatch reaches the shared-destination guard.
	RunOnSAMService (bridge,
		[&] ()
		{
			using namespace i2p::data;
			const auto root = makeKeys ();
			const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
			const auto initial = root.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, now + 3600);
			const auto next = root.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, now + 7200);
			assert (initial.IsOfflineSignature () && next.IsOfflineSignature ());
			i2p::util::Mapping params, hidden;
			assert (hidden.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, "true"));
			const auto style = SAMSessionType::eSAMSessionTypeDatagram;
			auto owner = bridge.CreateSession ("offline-owner", style, initial.ToBase64 (), params);
			assert (owner);
			auto local = (*owner)->GetLocalDestination ();
			const auto before = local->GetPrivateKeysSnapshot ();
			assert (before && before->OfflineExpiration () == now + 3600);
			assert (!bridge.CreateSession ("offline-change", style, next.ToBase64 (), hidden));
			assert (local->GetPrivateKeysSnapshot () == before);
			const auto size = next.GetFullLen ();
			i2p::SecureBytes encoded (size + B33_OFFLINE_KEYS_HEADER_LENGTH);
			assert (next.ToBuffer (encoded.data (), size) == size);
			encoded[size] = B33_OFFLINE_KEYS_VERSION;
			const auto & hash = root.GetPublic ()->GetIdentHash ();
			std::copy_n (hash.data (), hash.len, encoded.data () + size + 1);
			PrivateKeys other;
			assert (other.FromBuffer (encoded.data (), encoded.size ()) == encoded.size ());
			assert (other.GetB33OfflineKeys ().GetLen () == B33_OFFLINE_KEYS_HEADER_LENGTH);
			assert (!bridge.CreateSession ("offline-change", style, other.ToBase64 (), params));
			assert (!bridge.FindSession ("offline-change") && local->GetPrivateKeysSnapshot () == before);
			assert (bridge.CreateSession ("offline-change", style, next.ToBase64 (), params));
			assert (local->GetPrivateKeysSnapshot ()->OfflineExpiration () == now + 7200);
			bridge.CloseSession ("offline-change");
			bridge.CloseSession ("offline-owner");
			assert (!local->GetRefCounter ());
			context.DeleteLocalDestination (local);
		});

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
			i2p::util::Mapping invalidPublication;
			assert (invalidPublication.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, "true-invalid"));
			auto invalidCreate = bridge.CreateSession ("invalid-publication", SAMSessionType::eSAMSessionTypeStream,
				publicKeys.ToBase64 (), invalidPublication, 0, SAMStreamDirection::eSAMStreamDirectionCreate);
			assert (!invalidCreate && invalidCreate.error () == SAMSessionCreateError::InvalidDestination);
			i2p::util::Mapping hidden;
			assert (hidden.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, "true"));
			for (auto type : { SAMSessionType::eSAMSessionTypeRaw, SAMSessionType::eSAMSessionTypeDatagram })
			{
				auto refusedReuse = bridge.CreateSession ("share-hidden", type, publicKeys.ToBase64 (),
					hidden, 0, SAMStreamDirection::eSAMStreamDirectionBoth);
				assert (!refusedReuse && refusedReuse.error () == SAMSessionCreateError::InvalidDestination);
				assert (publicDest->IsPublic () && !bridge.FindSession ("share-hidden"));
			}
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
	i2p::test::DrainReadyHandlers (bridge.GetService ());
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
	i2p::test::DrainReadyHandlers (bridge.GetService ());
	assert (session->GetAcceptQueueSize () == 0);
}

void TestSAMPendingAccept ()
{
	using namespace boost::asio;
	using namespace std::string_view_literals;
	using Access = SAMDatagramTestAccess;
	using StreamAccess = i2p::stream::StreamReceiveTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	const auto peerKeys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	std::shared_ptr<SAMSession> session;
	std::shared_ptr<i2p::stream::StreamingDestination> streaming;
	RunOnSAMService (bridge,
		[&] ()
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			i2p::util::Mapping params;
			auto created = bridge.CreateSession (
				"pending", SAMSessionType::eSAMSessionTypeStream, keys.ToBase64 (), params);
			assert (created);
			session = *created;
			streaming = session->GetLocalDestination ()->GetStreamingDestination ();
			assert (streaming);
		});

	io_context io;
	// A refused wake leaves no token. A fresh request must fail before
	// the OK reply, and a waiter already acknowledged must close while
	// the next eligible waiter takes its place.
	using Registration = i2p::stream::StreamingRegistrationTestAccess;
	{
		RunOnSAMService (bridge, [&] { Registration::RefuseFirstAccept (*streaming); });
		SamTestClient refused (io, endpoint);
		refused.Handshake ();
		refused.Write ("STREAM ACCEPT ID=pending\n");
		assert (refused.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR "
			"MESSAGE=\"Streaming destination is not available\"\n");
		refused.ExpectClose (io);
		RunOnSAMService (bridge,
			[&]
			{
				Registration::Finish (*streaming, 1);
				assert (!streaming->IsAcceptorSet () && !session->GetAcceptQueueSize ());
			});
	}
	{
		SamTestClient first (io, endpoint), refused (io, endpoint), last (io, endpoint);
		for (auto * client : { &first, &refused, &last })
		{
			client->Handshake ();
			client->Write ("STREAM ACCEPT ID=pending\n");
			assert (client->ReadLine () == "STREAM STATUS RESULT=OK\n");
		}
		RunOnSAMService (bridge, [&] { Registration::RefuseFirstAccept (*streaming); });
		first.socket.close ();
		refused.ExpectClose (io);
		RunOnSAMService (bridge,
			[&]
			{
				Registration::Finish (*streaming, 2);
				assert (streaming->IsAcceptorSet () && !session->GetAcceptQueueSize ());
			});
		last.socket.close ();
		WaitForSAM (bridge, [&] { return !streaming->IsAcceptorSet () && !bridge.GetControlConnectionCount (); });
	}

	// Dropping a queued socket must not disarm the first one. Dropping
	// the armed socket must transfer its place to the surviving waiter.
	{
		SamTestClient armed (io, endpoint), queued (io, endpoint), survivor (io, endpoint);
		for (auto * client : { &armed, &queued, &survivor })
		{
			client->Handshake ();
			client->Write ("STREAM ACCEPT ID=pending\n");
			assert (client->ReadLine () == "STREAM STATUS RESULT=OK\n");
		}
		RunOnSAMService (bridge,
			[&] ()
			{
				assert (session->GetAcceptQueueSize () == 2);
				Access::Rearm (session); // a late wake must not discard waiters
				assert (session->GetAcceptQueueSize () == 2);
			});
		queued.socket.close ();
		WaitForSAM (bridge, [&] () { return session->GetAcceptQueueSize () == 1 && streaming->IsAcceptorSet (); });
		armed.socket.close ();
		WaitForSAM (bridge, [&] () { return !session->GetAcceptQueueSize () && streaming->IsAcceptorSet (); });
		survivor.socket.close ();
		WaitForSAM (bridge, [&] () { return !streaming->IsAcceptorSet () && !bridge.GetControlConnectionCount (); });
	}

	ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
	// A read queued before an expired timer cannot retire that deadline
	// by completing its command after the limit.
	{
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				Access::LateControlFrame (*socket);
			});
		client.ExpectClose (io);
	}
	// A late lookup can reach SAM before the ready timer. The same
	// absolute deadline applies while waiting for the SYN reply.
	constexpr auto connectPrefix = "bin\0ary\n"sv;
	// A record may expire or lose its blinded binding between the
	// destination callback and dispatch on the SAM executor.
	enum class StaleLookup { Expired, BlindedConnect, BlindedNaming, MappedNaming };
	for (const auto scenario : { StaleLookup::Expired, StaleLookup::BlindedConnect, StaleLookup::BlindedNaming,
			 StaleLookup::MappedNaming })
	{
		using namespace i2p::data;
		const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		key->pub.assign (32, 0x44);
		auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
		tunnel->SetCreationTime (now);
		LocalLeaseSet2 local (NETDB_STORE_TYPE_STANDARD_LEASESET2, peerKeys, { key }, { tunnel }, true, now);
		assert (local.GetBuffer () && local.GetBufferLen ());
		auto remote = std::make_shared<LeaseSet2> (
			NETDB_STORE_TYPE_STANDARD_LEASESET2, local.GetBuffer (), local.GetBufferLen ());
		assert (remote->IsValid () && !remote->IsExpired () && !remote->IsEmpty ());
		const bool naming = scenario == StaleLookup::BlindedNaming || scenario == StaleLookup::MappedNaming;
		bool retired = false, checked = false;
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				SAMDatagramTestAccess::SetID (*socket, session->Name);
				LeaseSetDestination::BlindedReplyCheck check;
				if (scenario != StaleLookup::Expired)
					check = [&] (const auto & value)
					{
						assert (retired && !checked && value == remote && !value->IsExpired ());
						checked = true;
						return false;
					};
				if (!naming) Access::StageConnectPrefix (*socket, connectPrefix, false);
				auto lookup = naming ? Access::NamingCallback (*socket, session, std::move (check),
											 scenario == StaleLookup::MappedNaming)
									 : Access::ConnectCallback (*socket, session, std::move (check));
				lookup (remote);
				retired = true;
				if (scenario == StaleLookup::Expired) remote->ExpireLease ();
			});
		if (naming)
			assert (client.ReadLine () == "NAMING REPLY RESULT=KEY_NOT_FOUND NAME=test.i2p\n");
		else
		{
			assert (client.ReadLine () == "STREAM STATUS RESULT=CANT_REACH_PEER MESSAGE=\"LeaseSet not found\"\n");
			client.ExpectClose (io);
		}
		RunOnSAMService (bridge,
			[&]
			{
				assert (checked == (scenario != StaleLookup::Expired));
				assert (!Access::PendingConnectBytes (*socket) && !streaming->GetNumStreams ());
				if (naming) socket->Terminate ("naming lookup retired");
			});
	}
	// A verified SYN followed by RESET must refuse CONNECT even if
	// final termination has already replaced the transient state.
	for (const bool terminated : { false, true })
	{
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				SAMDatagramTestAccess::SetID (*socket, session->Name);
				auto connecting = streaming->CreateOutgoingStreamForTesting ();
				assert (connecting);
				connecting->SetStreamIDsForTesting (123, connecting->GetRecvStreamID ());
				Access::AttachStream (*socket, connecting);
				Access::StageConnectPrefix (*socket, connectPrefix, false);
				connecting->SetStatusForTesting (i2p::stream::eStreamStatusReset);
				if (terminated) connecting->Terminate ();
				Access::CheckConnect (*socket);
				assert (!Access::PendingConnectBytes (*socket) && !connecting->GetSendBufferSize ());
			});
		assert (client.ReadLine () == "STREAM STATUS RESULT=CANT_REACH_PEER MESSAGE=\"Connection failed\"\n");
		client.ExpectClose (io);
	}
	enum class PendingConnect { TimerFirst, LookupFirst, WaitingForSyn };
	for (const auto phase : { PendingConnect::TimerFirst, PendingConnect::LookupFirst, PendingConnect::WaitingForSyn })
	{
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		std::shared_ptr<i2p::stream::Stream> connecting;
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				SAMDatagramTestAccess::SetID (*socket, session->Name);
				if (phase == PendingConnect::WaitingForSyn)
				{
					connecting = streaming->CreateOutgoingStreamForTesting ();
					assert (connecting);
					connecting->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
					StreamAccess::QueueSend (*connecting, 4);
					Access::AttachStream (*socket, connecting);
				}
				Access::StageConnectPrefix (*socket, connectPrefix, false);
				Access::ExpireConnect (*socket);
				auto lookup = Access::ConnectCallback (*socket, session);
				if (phase == PendingConnect::LookupFirst)
					lookup (nullptr);
				else
				{
					Access::CheckConnect (*socket);
					Access::CheckConnect (*socket);
					assert (Access::PendingWrites (*socket) == 1);
					assert (!Access::PendingConnectBytes (*socket));
				}
				lookup (nullptr);
			});
		assert (client.ReadLine () == "STREAM STATUS RESULT=TIMEOUT\n");
		client.ExpectClose (io);
		if (connecting)
			WaitForSAM (bridge, [&]
				{
					return connecting->GetStatus () == i2p::stream::eStreamStatusTerminated
						&& !connecting->GetSendBufferSize ();
				});
	}
	// CONNECT cannot release pipelined bytes until the SYN is verified
	// and any visible STATUS is written. Later TCP bytes must follow.
	for (const bool silent : { false, true })
	{
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		std::shared_ptr<i2p::stream::Stream> connecting;
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				SAMDatagramTestAccess::SetID (*socket, session->Name);
				connecting = streaming->CreateOutgoingStreamForTesting ();
				assert (connecting && !connecting->IsEstablished ());
				StreamAccess::HoldSends (*connecting);
				connecting->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				Access::AttachStream (*socket, connecting);
				Access::StageConnectPrefix (*socket, connectPrefix, silent);
				Access::CheckConnect (*socket);
				assert (Access::PendingConnectBytes (*socket) == connectPrefix.size ());
				assert (!Access::PendingWrites (*socket) && !connecting->GetSendBufferSize ());
				connecting->SetStreamIDsForTesting (123, connecting->GetRecvStreamID ());
				Access::CheckConnect (*socket);
				assert (Access::PendingConnectBytes (*socket) == (silent ? 0 : connectPrefix.size ()));
			});
		if (!silent) assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		constexpr auto tail = "\0tail"sv;
		client.Write (tail);
		WaitForSAM (bridge, [&] { return connecting->GetSendBufferSize () == connectPrefix.size () + tail.size (); });
		RunOnSAMService (bridge,
			[&]
			{
				assert (StreamAccess::TakeSends (*connecting) == std::string (connectPrefix) + std::string (tail));
				connecting->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				socket->Terminate ("connect payload delivered");
			});
	}
	// At exactly one command buffer an EOF must still release the
	// acceptor. With more bytes, retain the spare byte, pause and then
	// resume from the transport once the stream owns the prefix.
	for (const bool more : { false, true })
	{
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("STREAM ACCEPT ID=pending\n");
		assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		const auto sockets = bridge.ListSockets ("pending");
		assert (sockets.size () == 1);
		const auto & socket = sockets.front ();
		std::string data (SAM_SOCKET_BUFFER_SIZE, 'b');
		if (more) data.append ("\0z"sv);
		client.WriteBounded (io, data);
		if (!more)
		{
			WaitForSAM (bridge, [&] () { return Access::MonitoringAccept (*socket, data.size ()); });
			client.socket.close ();
			WaitForSAM (bridge, [&] () { return !streaming->IsAcceptorSet () && !bridge.GetControlConnectionCount (); });
			continue;
		}
		WaitForSAM (bridge, [&] () { return Access::AtAcceptLimit (*socket); });
		std::shared_ptr<i2p::stream::Stream> incoming;
		RunOnSAMService (bridge,
			[&] ()
			{
				incoming = streaming->CreateStreamForTesting ();
				assert (incoming);
				StreamAccess::HoldSends (*incoming);
				StreamAccess::SetIdentity (*incoming, peerKeys.GetPublic ());
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				assert (streaming->OfferIncomingStreamForTesting (incoming));
			});
		assert (client.ReadLine ().starts_with (peerKeys.GetPublic ()->ToBase64 ()));
		WaitForSAM (bridge, [&] () { return incoming->GetSendBufferSize () == data.size (); });
		RunOnSAMService (bridge,
			[&] ()
			{
				assert (StreamAccess::TakeSends (*incoming) == data);
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				socket->Terminate ("full prefix delivered");
			});
	}

	// Simulate a peer FIN after adoption but before AsyncSend consumes
	// the pending prefix. Its cancellation must not erase the peer header
	// or the remaining inbound bytes. Also exercise an earlier FIN.
	for (const bool alreadyClosed : { false, true })
	{
		SamTestClient client (io, endpoint);
		client.Handshake ();
		client.Write ("STREAM ACCEPT ID=pending\nabc");
		assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		const auto sockets = bridge.ListSockets ("pending");
		assert (sockets.size () == 1);
		const auto & socket = sockets.front ();
		WaitForSAM (bridge, [&] () { return Access::MonitoringAccept (*socket, 3); });
		constexpr auto tail = "tail\0\n"sv;
		RunOnSAMService (bridge,
			[&] ()
			{
				auto incoming = streaming->CreateStreamForTesting ();
				assert (incoming);
				StreamAccess::SetIdentity (*incoming, peerKeys.GetPublic ());
				incoming->SetStatusForTesting (
					alreadyClosed ? i2p::stream::eStreamStatusClosed : i2p::stream::eStreamStatusOpen);
				StreamAccess::Restore (*incoming, reinterpret_cast<const uint8_t *> (tail.data ()), tail.size ());
				auto registration = streaming->TakeArmedAcceptorForTesting (Access::ArmedToken (*socket));
				assert (registration);
				Access::AcceptOnService (*socket, incoming);
				assert (Access::PendingSendBytes (*socket) == (alreadyClosed ? 0u : 3u));
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				// Queue a simultaneous TCP half-close while the pending
				// ACCEPT read still owns its original buffer offset.
				client.socket.shutdown (ip::tcp::socket::shutdown_send);
			});
		assert (client.ReadLine ().starts_with (peerKeys.GetPublic ()->ToBase64 ()));
		assert (client.ReadLine () == tail);
		client.ExpectClose (io);
	}

	for (const bool silent : { false, true })
	{
		// The first read ends with binary bytes, including text that
		// would terminate a SAM control connection if parsed again.
		constexpr auto prefix = "A\0B\nEXIT\n"sv;
		constexpr auto waiting = "C\r\n\0D"sv;
		constexpr auto after = "tail\0\n"sv;
		constexpr auto reply = "response\n"sv;
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&] ()
			{
				std::string request = "HELLO VERSION MIN=3.2 MAX=3.2\nSTREAM ACCEPT ID=pending";
				if (silent) request += " SILENT=true";
				request.append ("\r\n").append (prefix);
				bridge.AddSocket (socket);
				Access::FeedControl (*socket, request);
			});
		assert (client.ReadLine () == "HELLO REPLY RESULT=OK VERSION=3.2\n");
		if (!silent) assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		client.Write (waiting);
		WaitForSAM (bridge, [&] () { return Access::MonitoringAccept (*socket, prefix.size () + waiting.size ()); });

		std::shared_ptr<i2p::stream::Stream> stream;
		RunOnSAMService (bridge,
			[&] ()
			{
				stream = streaming->CreateStreamForTesting ();
				assert (stream);
				StreamAccess::HoldSends (*stream);
				StreamAccess::SetIdentity (*stream, peerKeys.GetPublic ());
				stream->SetPorts (1111, 2222);
				stream->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				StreamAccess::Restore (*stream, reinterpret_cast<const uint8_t *> (reply.data ()), reply.size ());
				assert (streaming->OfferIncomingStreamForTesting (stream));
			});
		if (!silent)
			assert (client.ReadLine () == peerKeys.GetPublic ()->ToBase64 () + " FROM_PORT=1111 TO_PORT=2222\n");
		assert (client.ReadLine () == reply);
		// The read initiated before adoption must complete at the old
		// buffer offset. Its bytes follow the prefix exactly once.
		client.Write (after);
		std::string expected (prefix);
		expected.append (waiting).append (after);
		WaitForSAM (bridge, [&] () { return stream->GetSendBufferSize () == expected.size (); });
		RunOnSAMService (bridge, [&] () { assert (StreamAccess::TakeSends (*stream) == expected); });

		// Hold consumption on the stream side until the exact byte
		// limit is reached, then release it and observe the next byte.
		std::string block (SAM_STREAM_MAX_SEND_BUFFER_SIZE, 'x');
		const auto limited = block + "y";
		client.WriteBounded (io, limited);
		WaitForSAM (bridge,
			[&] () { return Access::AtSendLimit (*socket) && stream->GetSendBufferSize () == block.size (); });
		RunOnSAMService (bridge, [&] () { assert (StreamAccess::TakeSends (*stream) == block); });
		WaitForSAM (bridge, [&] () { return stream->GetSendBufferSize () == 1; });
		RunOnSAMService (bridge,
			[&] ()
			{
				assert (StreamAccess::TakeSends (*stream) == "y");
				stream->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				socket->Terminate ("fixture shutdown");
			});
	}
	RunOnSAMService (bridge,
		[&] ()
		{
			bridge.CloseSession ("pending");
			auto dest = session->GetLocalDestination ();
			if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
		});
	bridge.Stop ();
}

void TestSAMAcceptorRefresh ()
{
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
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
			session->ListenPort = 77;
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
			Access::SetArmedAcceptor (*queued, streaming, 0);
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

	// Deliver an accepted stream to the SAM queue, then replace its
	// listener before handoff. Neither the accepted socket nor a queued
	// waiter may transfer to the replacement, even if it is idle.
	for (const bool busy : { false, true })
	{
		using namespace boost::asio;
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				Access::ConfigureAcceptor (*socket, session->Name, 77);
				bridge.AddSocket (socket);
				assert (Access::ArmAcceptorOnService (session, socket));
			});
		SamTestClient waiter (io, endpoint);
		waiter.Handshake ();
		waiter.Write ("STREAM ACCEPT ID=refresh\n");
		assert (waiter.ReadLine () == "STREAM STATUS RESULT=OK\n");
		i2p::stream::StreamingDestination::AcceptorToken successor = 0;
		RunOnSAMService (bridge,
			[&]
			{
				assert (session->GetAcceptQueueSize () == 1);
				auto local = session->GetLocalDestination ();
				auto incoming = streaming->CreateStreamForTesting ();
				assert (incoming);
				i2p::stream::StreamReceiveTestAccess::SetIdentity (*incoming, local->GetIdentity ());
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				assert (streaming->OfferIncomingStreamForTesting (incoming));
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
				assert (local->RemoveStreamingDestination (77, streaming) == streaming);
				auto replacement = local->TryCreateStreamingDestination (77);
				assert (replacement && replacement != streaming);
				replacement->Start ();
				if (busy)
				{
					successor = replacement->SetAcceptorWithToken ([] (auto) { });
					assert (successor);
				}
			});
		client.ExpectClose (io);
		waiter.ExpectClose (io);
		RunOnSAMService (bridge,
			[&]
			{
				assert (socket->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated);
				auto replacement = session->GetLocalDestination ()->GetStreamingDestination (77);
				assert (replacement && replacement != streaming && !session->GetAcceptQueueSize ());
				assert (replacement->GetAcceptorToken () == successor && replacement->IsAcceptorSet () == busy);
				if (busy) assert (replacement->RemoveAcceptor (successor));
				streaming->Stop ();
				streaming = replacement;
			});
	}

	// A DNS completion must not install a listener on a replacement
	// destination, even when both the SAM session and port are unchanged.
	{
		using namespace boost::asio;
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		SamTestClient client (io, listener.local_endpoint ());
		auto socket = std::make_shared<SAMSocket> (bridge);
		listener.accept (socket->GetSocket ());
		RunOnSAMService (bridge,
			[&]
			{
				bridge.AddSocket (socket);
				auto local = session->GetLocalDestination ();
				auto previous = local->GetStreamingDestination (77);
				assert (previous);
				Access::ForwardDirect (*socket, "ID=refresh PORT=1234 HOST=localhost");
				const auto generation = Access::ForwardGeneration (*socket);
				assert (generation && local->RemoveStreamingDestination (77, previous) == previous);
				auto replacement = local->TryCreateStreamingDestination (77);
				assert (replacement && replacement != previous);
				replacement->Start ();
				Access::ResolveForward (*socket, session, generation, listener.local_endpoint ());
				assert (!replacement->IsAcceptorSet () && !session->IsForwarding (77));
				previous->Stop ();
			});
		assert (client.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Forwarding failed\"\n");
		client.ExpectClose (io);
	}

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

void TestSAMForwardCompletions (SAMBridge & bridge, const std::shared_ptr<SAMSession> & session,
	const boost::asio::ip::tcp::endpoint & endpoint)
{
	using namespace boost::asio;
	using Access = SAMDatagramTestAccess;
	using Type = SAMSocketType;
	io_context io;
	ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
	const auto port = session->ListenPort;
	auto streaming = session->GetLocalDestination ()->GetStreamingDestination (port);
	assert (streaming);
	// Deliver both contenders on the same executor turn, before the
	// real resolver or its cancellation can run. Check the queued write
	// count as closing after one error can hide a second queued reply.
	enum class Resolution { Timeout, LateSuccess, Busy };
	for (const auto resolution : { Resolution::Timeout, Resolution::LateSuccess, Resolution::Busy })
	{
		const bool timedOut = resolution != Resolution::Busy;
		SamTestClient control (io, listener.local_endpoint ());
		auto forwarder = std::make_shared<SAMSocket> (bridge);
		listener.accept (forwarder->GetSocket ());
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (forwarder);
				Access::ForwardDirect (*forwarder, "ID=target PORT=1234 HOST=localhost SILENT=true");
				const auto generation = Access::ForwardGeneration (*forwarder);
				assert (generation);
				if (timedOut)
				{
					if (resolution == Resolution::Timeout)
						Access::ExpireForward (*forwarder, generation);
					else
						Access::ElapseForward (*forwarder);
					Access::ResolveForward (*forwarder, session, generation, endpoint);
					Access::ExpireForward (*forwarder, generation);
					Access::ResolveForward (*forwarder, session, generation, std::nullopt);
				}
				else
				{
					// Streaming consumed the first one-shot while DNS was
					// pending. Its callback has yet to promote the next waiter.
					auto armed = std::make_shared<SAMSocket> (bridge);
					auto queued = std::make_shared<SAMSocket> (bridge);
					Access::ConfigureAcceptor (*armed, session->Name, port);
					Access::ConfigureAcceptor (*queued, session->Name, port);
					Access::SetArmedAcceptor (*queued, streaming, 0);
					assert (Access::ArmAcceptorOnService (session, armed));
					assert (session->EnqueueAccept (queued, 0));
					assert (session->HasQueuedAcceptOnPort (port) && !session->HasQueuedAcceptOnPort (77));
					auto registration = streaming->TakeArmedAcceptorForTesting (Access::ArmedToken (*armed));
					assert (registration && !streaming->IsAcceptorSet ());
					Access::ResolveForward (*forwarder, session, generation, endpoint);
					Access::ExpireForward (*forwarder, generation);
					assert (Access::ArmedToken (*queued) && !session->HasQueuedAcceptOnPort (port));
					Access::AcceptOnService (*armed, nullptr);
					queued->Terminate ("queued accept retained priority");
				}
				assert (Access::PendingWrites (*forwarder) == 1);
				assert (!session->IsForwarding (port) && !streaming->IsAcceptorSet ());
			});
		if (timedOut)
			assert (control.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Host resolution timed out\"\n");
		else
			assert (control.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Forwarding failed : "
				"an accepting server is already defined for this destination\"\n");
		control.ExpectClose (io);
	}

	for (const bool timeoutFirst : { false, true })
	{
		ip::tcp::acceptor backend (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		const auto target = backend.local_endpoint ();
		SamTestClient control (io, listener.local_endpoint ());
		auto forwarder = std::make_shared<SAMSocket> (bridge);
		listener.accept (forwarder->GetSocket ());
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (forwarder);
				Access::ForwardDirect (*forwarder, "ID=target PORT=1234 HOST=localhost SILENT=true");
				const auto generation = Access::ForwardGeneration (*forwarder);
				Access::ResolveForward (*forwarder, session, generation, target);
				Access::ExpireForward (*forwarder, generation);
				// A refused predecessor has released the forward slot
				// already. Its error completion cannot release it again.
				auto refused = std::make_shared<SAMSocket> (bridge);
				Access::ConfigureAcceptor (*refused, session->Name, port);
				refused->SetSocketType (Type::eSAMSocketTypeForward);
				refused->Terminate ("late refusal");
				assert (session->IsForwarding (port) && Access::PendingWrites (*forwarder) == 1);
			});
		assert (control.ReadLine () == "STREAM STATUS RESULT=OK\n");
		if (!timeoutFirst)
		{
			// Java sends both lines for a conflicting ACCEPT, suppresses
			// both for SILENT, and always reports a conflicting FORWARD.
			for (const bool silent : { false, true })
			{
				SamTestClient busy (io, endpoint);
				busy.Handshake ();
				busy.Write (silent ? "STREAM ACCEPT ID=target SILENT=true\n" : "STREAM ACCEPT ID=target\n");
				if (!silent)
				{
					assert (busy.ReadLine () == "STREAM STATUS RESULT=OK\n");
					assert (busy.ReadLine () == "STREAM STATUS RESULT=ALREADY_ACCEPTING "
						"MESSAGE=\"a forwarding server is already defined for this destination\"\n");
				}
				busy.ExpectClose (io);
			}
			SamTestClient duplicate (io, endpoint);
			duplicate.Handshake ();
			duplicate.Write ("STREAM FORWARD ID=target PORT=1234 HOST=127.0.0.1 SILENT=true\n");
			assert (duplicate.ReadLine () == "STREAM STATUS RESULT=I2P_ERROR MESSAGE=\"Forwarding failed : "
				"a forwarding server is already defined for this destination\"\n");
			duplicate.ExpectClose (io);
		}

		std::shared_ptr<SAMSocket> child;
		std::shared_ptr<i2p::stream::Stream> incoming;
		auto pending = std::make_shared<std::atomic<size_t>> (0);
		uint64_t connectGeneration = 0;
		RunOnSAMService (bridge,
			[&] ()
			{
				assert (session->IsForwarding (port));
				incoming = streaming->CreateStreamForTesting ();
				assert (incoming);
				incoming->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
				Access::StartForward (*forwarder, incoming, target, pending);
				assert (pending->load () == 1);
				for (const auto & candidate : bridge.ListSockets (session->Name))
					if (candidate->GetSocketType () == Type::eSAMSocketTypeStream) child = candidate;
				assert (child);
				connectGeneration = Access::ForwardGeneration (*child);
				assert (connectGeneration);
				if (timeoutFirst)
				{
					incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
					Access::ExpireForward (*child, connectGeneration);
					assert (child->GetSocketType () == Type::eSAMSocketTypeTerminated);
					assert (forwarder->GetSocketType () == Type::eSAMSocketTypeForward);
					assert (session->IsForwarding (port) && streaming->IsAcceptorSet ());
					// A later accepted stream uses the same listener, even if
					// the failed child's completion has already been queued.
					auto previous = child;
					incoming = streaming->CreateStreamForTesting ();
					assert (incoming);
					incoming->SetStatusForTesting (i2p::stream::eStreamStatusOpen);
					Access::StartForward (*forwarder, incoming, target, pending);
					assert (pending->load () == 2);
					for (const auto & candidate : bridge.ListSockets (session->Name))
						if (candidate->GetSocketType () == Type::eSAMSocketTypeStream) child = candidate;
					assert (child != previous);
					connectGeneration = Access::ForwardGeneration (*child);
					assert (connectGeneration);
				}
			});
		{
			// A canceled target and a successful handoff both release
			// their slots while the established child remains connected.
			WaitForSAM (bridge, [&] () { return child->GetConnectedPeer () == target && !pending->load (); });
			RunOnSAMService (bridge,
				[&] ()
				{
					Access::ExpireForward (*child, connectGeneration);
					assert (child->GetSocketType () == Type::eSAMSocketTypeStream);
					assert (forwarder->GetSocketType () == Type::eSAMSocketTypeForward);
					assert (session->IsForwarding (port));
					incoming->SetStatusForTesting (i2p::stream::eStreamStatusClosed);
					child->Terminate ("target connected");
					forwarder->Terminate ("forward complete");
				});
		}
		control.ExpectClose (io);
		assert (!session->IsForwarding (port) && !streaming->IsAcceptorSet ());
	}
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
	assert (!IsValidSAMForwardHostname ("node.i2p"));
	assert (!IsValidSAMForwardHostname ("NODE.I2P.ALT"));
	assert (!IsValidSAMForwardHostname ("AAAA.B32.I2P"));
	assert (!IsValidSAMForwardHostname ("127.1"));
	assert (!IsValidSAMForwardHostname ("1234"));
	assert (!IsValidSAMForwardHostname ("0x7f.0.0.1"));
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

	// AUTH remains deliberately unsupported: every operation is answered
	// with the fixed error, credentials are never echoed, no auth state is
	// changed, and the control connection stays usable for the next command.
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		for (const char * command : { "AUTH ENABLE\n", "AUTH ADD USER=alice PASSWORD=hunter2\n",
				 "AUTH DISABLE\n", "AUTH REMOVE USER=alice\n" })
		{
			client.Write (command);
			const auto reply = client.ReadLine ();
			assert (reply == std::string (SAM_AUTH_STATUS_I2P_ERROR));
			assert (reply.find ("alice") == std::string::npos);
			assert (reply.find ("hunter2") == std::string::npos);
		}
		client.Write ("PING\n");
		assert (client.ReadLine () == "PONG\n");
	}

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
	TestSAMForwardCompletions (bridge, target, endpoint);

	// A pipelined command behind a hostname-resolving STREAM FORWARD is not
	// answered by the forwarder, but the outstanding probe must hand over to
	// the passive EOF monitor after discarding trailing bytes so closing the
	// client still releases the forward acceptor.
	{
		using Access = SAMDatagramTestAccess;
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		SamTestClient client (io, listener.local_endpoint ());
		auto forwarder = std::make_shared<SAMSocket> (bridge);
		listener.accept (forwarder->GetSocket ());
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (forwarder);
				Access::PrepareControl (*forwarder);
				Access::FeedControl (*forwarder, "STREAM FORWARD ID=target PORT=1234 HOST=localhost\nPING\n");
				const auto generation = Access::ForwardGeneration (*forwarder);
				assert (generation);
				assert (Access::ProbeReading (*forwarder));
				assert (Access::BufferedControl (*forwarder) == 5);
				Access::ResolveForward (
					*forwarder, target, generation, ip::tcp::endpoint (ip::address_v4::loopback (), 1234));
			});
		assert (client.ReadLine () == "STREAM STATUS RESULT=OK\n");
		assert (forwarding ());
		client.Write ("XPING\n");
		client.socket.close ();
		WaitForSAM (bridge, [&] () { return !target->IsForwarding (target->ListenPort); });
	}

	RunOnSAMService (bridge,
		[&bridge, target] ()
		{
			bridge.CloseSession ("target");
			auto dest = target->GetLocalDestination ();
			if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
		});
	bridge.Stop ();
}

void TestSAMUdpForwardHostResolution ()
{
	using namespace boost::asio;
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, true);
	const auto endpoint = bridge.GetEndpoint ();
	bridge.Start ();
	auto makeKeys = []
	{
		return i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	};
	auto openControl = [&] (io_context & io, ip::tcp::acceptor & listener,
							 std::shared_ptr<SAMSocket> & control, std::unique_ptr<SamTestClient> & client)
	{
		client = std::make_unique<SamTestClient> (io, listener.local_endpoint ());
		control = std::make_shared<SAMSocket> (bridge);
		listener.accept (control->GetSocket ());
	};

	// SESSION CREATE with a localhost hostname arms the real local resolver
	// and stays pending until the injected completion; it accepts an IPv6
	// result, ignores a stale completion with the retired generation and
	// arms a bounded read probe for client teardown.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		const std::string command
			= "STYLE=RAW ID=udp-host DESTINATION=" + keys.ToBase64 () + " PORT=1234 HOST=localhost";
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::Create (*control, command);
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation);
				assert (Access::HasPendingUdpForward (*control));
				assert (Access::HasUdpForwardResolver (*control));
				Access::ResolveUdpForward (*control, generation, ip::address_v6::loopback ());
				assert (!Access::HasPendingUdpForward (*control));
				assert (!Access::HasUdpForwardResolver (*control));
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				auto session = bridge.FindSession ("udp-host");
				assert (session && session->UDPEndpoint);
				assert (session->UDPEndpoint->address () == ip::address_v6::loopback ());
				assert (session->UDPEndpoint->port () == 1234);
			});
		RunOnSAMService (bridge,
			[&] ()
			{
				auto session = bridge.FindSession ("udp-host");
				assert (session);
				auto dest = session->GetLocalDestination ();
				control->Terminate ("test cleanup");
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

	// A real loopback client pipelines SESSION CREATE HOST=localhost and
	// PING in one write. The real resolver completes the first command and
	// the buffered second command must still receive its reply without the
	// client sending any additional bytes.
	{
		io_context io;
		SamTestClient client (io, endpoint);
		client.Handshake ();
		const auto keys = makeKeys ();
		client.Write ("SESSION CREATE STYLE=RAW ID=udp-pipe-real DESTINATION=" + keys.ToBase64 ()
			+ " PORT=1234 HOST=localhost\nPING\n");
		WaitForSAM (bridge, [&] () { return static_cast<bool> (bridge.FindSession ("udp-pipe-real")); });
		RunOnSAMService (bridge, [&] () { Access::MakeSessionReady (bridge, "udp-pipe-real"); });
		auto status = client.ReadLine ();
		assert (status.starts_with ("SESSION STATUS RESULT=OK"));
		assert (client.ReadLine () == "PONG\n");
		RunOnSAMService (bridge,
			[&] ()
			{
				auto session = bridge.FindSession ("udp-pipe-real");
				assert (session);
				auto dest = session->GetLocalDestination ();
				for (const auto & socket : bridge.ListSockets ("udp-pipe-real")) socket->Terminate ("test cleanup");
				bridge.CloseSession ("udp-pipe-real");
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

	// Injected completion: two commands read together with the first
	// SESSION CREATE pending arm the teardown probe after the buffered
	// PING. Resolving the hostname must release the buffered command and
	// the still-armed probe must later accept a fresh command at the
	// shifted input offset without losing or overwriting bytes.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		const std::string pipeline
			= "SESSION CREATE STYLE=RAW ID=udp-pipe DESTINATION=" + keys.ToBase64 ()
			+ " PORT=1234 HOST=localhost\nPING\n";
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::PrepareControl (*control);
				Access::FeedControl (*control, pipeline);
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation && Access::HasPendingUdpForward (*control));
				assert (Access::ProbeReading (*control));
				assert (Access::BufferedControl (*control) == 5);
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (!Access::HasPendingUdpForward (*control));
				Access::MakeSessionReady (bridge, "udp-pipe");
			});
		assert (client->ReadLine ().starts_with ("SESSION STATUS RESULT=OK"));
		assert (client->ReadLine () == "PONG\n");
		client->Write ("PING\n");
		assert (client->ReadLine () == "PONG\n");
		RunOnSAMService (bridge,
			[&] ()
			{
				auto session = bridge.FindSession ("udp-pipe");
				assert (session);
				auto dest = session->GetLocalDestination ();
				control->Terminate ("test cleanup");
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

	// Closing a client with a buffered pipelined command still completes
	// the teardown probe, cancels the pending resolver and releases the
	// control connection without creating a session.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::PrepareControl (*control);
				Access::FeedControl (*control,
					"SESSION CREATE STYLE=RAW ID=udp-pipe-close DESTINATION=" + keys.ToBase64 ()
						+ " PORT=1234 HOST=localhost\nPING\n");
				assert (Access::ProbeReading (*control));
				assert (Access::BufferedControl (*control) == 5);
			});
		client->socket.close ();
		WaitForSAM (bridge,
			[&] ()
			{
				return control->GetSocketType () == SAMSocketType::eSAMSocketTypeTerminated
					&& !Access::HasPendingUdpForward (*control) && !Access::HasUdpForwardResolver (*control);
			});
		assert (!bridge.FindSession ("udp-pipe-close"));
	}

	// Resolution timeout closes the pending command with an error, rejects
	// a stale resolver callback and creates no session.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		const std::string command
			= "STYLE=RAW ID=udp-timeout DESTINATION=" + keys.ToBase64 () + " PORT=1234 HOST=localhost";
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::Create (*control, command);
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation);
				Access::ElapseUdpForward (*control);
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (!Access::HasPendingUdpForward (*control));
				assert (!Access::HasUdpForwardResolver (*control));
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (Access::PendingWrites (*control) == 1);
				assert (!bridge.FindSession ("udp-timeout"));
			});
		assert (client->ReadLine () == "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Host resolution timed out\"\n");
		RunOnSAMService (bridge, [&] () { control->Terminate ("test cleanup"); });
	}

	// Resolver failure returns the failure reply without creating a session;
	// malformed and I2P names fail synchronously without arming a resolver.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> failing;
		std::unique_ptr<SamTestClient> failingClient;
		openControl (io, listener, failing, failingClient);
		const auto keys = makeKeys ();
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (failing);
				Access::Create (*failing,
					"STYLE=RAW ID=udp-fail DESTINATION=" + keys.ToBase64 () + " PORT=1234 HOST=localhost");
				const auto generation = Access::UdpForwardGeneration (*failing);
				assert (generation);
				Access::ResolveUdpForward (*failing, generation, std::nullopt);
				assert (!Access::HasPendingUdpForward (*failing));
				assert (!bridge.FindSession ("udp-fail"));
			});
		assert (failingClient->ReadLine ()
			== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Host resolution failed\"\n");
		RunOnSAMService (bridge, [&] () { failing->Terminate ("test cleanup"); });

		std::shared_ptr<SAMSocket> rejected;
		std::unique_ptr<SamTestClient> rejectedClient;
		openControl (io, listener, rejected, rejectedClient);
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (rejected);
				Access::Create (*rejected,
					"STYLE=RAW ID=udp-bad DESTINATION=" + keys.ToBase64 () + " PORT=1234 HOST=node.i2p");
				assert (!Access::UdpForwardGeneration (*rejected));
				assert (!Access::HasPendingUdpForward (*rejected));
				assert (!Access::HasUdpForwardResolver (*rejected));
			});
		assert (rejectedClient->ReadLine ()
			== "SESSION STATUS RESULT=I2P_ERROR MESSAGE=\"Invalid IP Address in HOST\"\n");
		RunOnSAMService (bridge, [&] () { rejected->Terminate ("test cleanup"); });
	}

	// Existing IPv6 literal handling remains synchronous (no resolver).
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::Create (*control,
					"STYLE=RAW ID=udp-ipv6 DESTINATION=" + keys.ToBase64 () + " PORT=4321 HOST=::1");
				assert (!Access::UdpForwardGeneration (*control));
				assert (!Access::HasPendingUdpForward (*control));
				auto session = bridge.FindSession ("udp-ipv6");
				assert (session && session->UDPEndpoint);
				assert (session->UDPEndpoint->address () == ip::address_v6::loopback ());
				assert (session->UDPEndpoint->port () == 4321);
			});
		RunOnSAMService (bridge,
			[&] ()
			{
				auto session = bridge.FindSession ("udp-ipv6");
				assert (session);
				auto dest = session->GetLocalDestination ();
				control->Terminate ("test cleanup");
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

	// Terminate retires a pending resolution; the old completion is ignored.
	{
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		const auto keys = makeKeys ();
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::Create (*control,
					"STYLE=RAW ID=udp-cancel DESTINATION=" + keys.ToBase64 () + " PORT=1234 HOST=localhost");
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation && Access::HasPendingUdpForward (*control));
				control->Terminate ("cancelled");
				assert (!Access::HasPendingUdpForward (*control));
				assert (!Access::HasUdpForwardResolver (*control));
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (!bridge.FindSession ("udp-cancel"));
			});
	}

	// SESSION ADD UDP forward: synthetic success records the subsession
	// endpoint, timeout fails without registering the ID, and the socket
	// stays usable for the next command.
	{
		std::shared_ptr<SAMSession> master;
		RunOnSAMService (bridge,
			[&] ()
			{
				const auto keys = makeKeys ();
				i2p::util::Mapping params;
				auto created = bridge.CreateSession (
					"udp-master", SAMSessionType::eSAMSessionTypeMaster, keys.ToBase64 (), params);
				assert (created);
				master = *created;
			});
		io_context io;
		ip::tcp::acceptor listener (io, ip::tcp::endpoint (ip::address_v4::loopback (), 0));
		std::shared_ptr<SAMSocket> control;
		std::unique_ptr<SamTestClient> client;
		openControl (io, listener, control, client);
		RunOnSAMService (bridge,
			[&] ()
			{
				bridge.AddSocket (control);
				Access::ConfigureSession (*control, "udp-master");
				Access::SetVersion (*control, MAX_SAM_VERSION);
				Access::AddSubsession (*control,
					"STYLE=RAW ID=udp-sub LISTEN_PORT=9011 PORT=1234 HOST=localhost");
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation && Access::HasPendingUdpForward (*control));
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (!Access::HasPendingUdpForward (*control));
				auto sub = bridge.FindSession ("udp-sub");
				assert (sub && sub->UDPEndpoint);
				assert (sub->UDPEndpoint->address () == ip::address_v4::loopback ());
				assert (sub->UDPEndpoint->port () == 1234);
			});
		assert (client->ReadLine () == "SESSION STATUS RESULT=OK ID=\"udp-sub\"\n");
		WaitForSAM (bridge, [&] () { return Access::PendingWrites (*control) == 0; });

		RunOnSAMService (bridge,
			[&] ()
			{
				Access::AddSubsession (*control,
					"STYLE=RAW ID=udp-sub2 LISTEN_PORT=9012 PORT=2345 HOST=localhost");
				const auto generation = Access::UdpForwardGeneration (*control);
				assert (generation && Access::HasPendingUdpForward (*control));
				Access::ExpireUdpForward (*control, generation);
				Access::ResolveUdpForward (*control, generation, ip::address_v4::loopback ());
				assert (!Access::HasPendingUdpForward (*control));
				assert (!bridge.FindSession ("udp-sub2"));
			});
		assert (client->ReadLine ()
			== "SESSION STATUS RESULT=I2P_ERROR ID=\"udp-sub2\" MESSAGE=\"Host resolution timed out\"\n");

		// SESSION ADD with a pending hostname resolution and a pipelined
		// PING: resolving the first command must process the buffered second
		// command while the teardown probe remains armed at the tail offset.
		{
			std::shared_ptr<SAMSocket> piped;
			std::unique_ptr<SamTestClient> pipedClient;
			openControl (io, listener, piped, pipedClient);
			RunOnSAMService (bridge,
				[&] ()
				{
					bridge.AddSocket (piped);
					Access::ConfigureSession (*piped, "udp-master");
					Access::PrepareControl (*piped);
					Access::FeedControl (*piped,
						"SESSION ADD STYLE=RAW ID=udp-pipe-add LISTEN_PORT=9013 PORT=3456 HOST=localhost\nPING\n");
					const auto generation = Access::UdpForwardGeneration (*piped);
					assert (generation && Access::HasPendingUdpForward (*piped));
					assert (Access::ProbeReading (*piped));
					assert (Access::BufferedControl (*piped) == 5);
					Access::ResolveUdpForward (*piped, generation, ip::address_v4::loopback ());
					assert (!Access::HasPendingUdpForward (*piped));
				});
			assert (pipedClient->ReadLine () == "SESSION STATUS RESULT=OK ID=\"udp-pipe-add\"\n");
			assert (pipedClient->ReadLine () == "PONG\n");
			RunOnSAMService (bridge,
				[&] ()
				{
					auto masterSession = std::dynamic_pointer_cast<SAMMasterSession> (bridge.FindSession ("udp-master"));
					assert (masterSession);
					assert (masterSession->subsessions.erase ("udp-pipe-add"));
					Access::SetID (*piped, "");
					piped->Terminate ("test cleanup");
					bridge.CloseSession ("udp-pipe-add");
				});
		}

		RunOnSAMService (bridge,
			[&] ()
			{
				auto masterSession = std::dynamic_pointer_cast<SAMMasterSession> (bridge.FindSession ("udp-master"));
				assert (masterSession);
				masterSession->subsessions.erase ("udp-sub");
				bridge.CloseSession ("udp-sub");
				control->Terminate ("test cleanup");
				bridge.CloseSession ("udp-master");
				auto dest = master ? master->GetLocalDestination () : nullptr;
				if (dest && dest->GetRefCounter () == 0) context.DeleteLocalDestination (dest);
			});
	}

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

	// Several complete buffers and one final partial buffer must reach
	// loopback before the closed stream triggers socket teardown.
	std::vector<uint8_t> payload (2 * SAM_STREAM_BUFFER_SIZE + 17);
	for (size_t i = 0; i < payload.size (); ++i) payload[i] = static_cast<uint8_t> (i % 251);
	RunOnService (destService,
		[&] ()
		{
			stream->SetStatusForTesting (eStreamStatusClosed);
			StreamReceiveTestAccess::Restore (*stream, payload.data (), payload.size ());
			assert (stream->GetReceiveQueueSize () > 1);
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
			Access::CallI2PReceive (*socket); // a redundant wake cannot start a second drain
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
		std::array<uint8_t, 8192> buffer { };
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
	std::shared_ptr<Stream> lateStream, lateOpenStream;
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
			lateOpenStream = streaming->CreateStreamForTesting ();
			assert (lateOpenStream);
			lateOpenStream->SetStatusForTesting (eStreamStatusOpen);
			StreamReceiveTestAccess::Restore (*lateOpenStream, &lateByte, 1);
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
	std::weak_ptr<SAMSocket> weakOpenSocket;
	std::weak_ptr<uint8_t[]> receiveStorage;
	auto gatePromise = std::make_shared<std::promise<void>> ();
	auto gateFuture = std::make_shared<std::future<void>> (gatePromise->get_future ());
	auto blockerStarted = std::make_shared<std::promise<void>> ();
	auto blockerFuture = blockerStarted->get_future ();
	boost::asio::post (destService,
		[gateFuture, blockerStarted] ()
		{
			blockerStarted->set_value ();
			assert (gateFuture->wait_for (std::chrono::seconds (15)) == std::future_status::ready);
		});
	assert (blockerFuture.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	RunOnSAMService (bridge,
		[&] ()
		{
			Access::CallI2PReceive (*lateSocket);
			lateSocket->Terminate ("late drain fence");
			// A regular AsyncReceive can also be queued when its socket
			// disappears. The executor must own the write target alone.
			auto openSocket = std::make_shared<SAMSocket> (bridge);
			weakOpenSocket = openSocket;
			Access::AttachStream (*openSocket, lateOpenStream);
			Access::CallI2PReceive (*openSocket);
			receiveStorage = Access::ReceiveStorage (*openSocket);
			boost::asio::post (destService,
				[lateOpenStream] () { lateOpenStream->SetStatusForTesting (eStreamStatusClosed); });
			openSocket->Terminate ("late read fence");
		});
	lateSocket.reset ();
	// The pending drain task holds only a weak socket reference, so
	// terminating the socket releases it before the executor resumes.
	assert (weakLateSocket.expired ());
	assert (weakOpenSocket.expired () && !receiveStorage.expired ());
	gatePromise->set_value ();
	bool lateDrained = false;
	auto fenceDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	while (!lateDrained && std::chrono::steady_clock::now () < fenceDeadline)
	{
		RunOnService (destService,
			[&] ()
			{
				lateDrained = lateStream->GetReceiveQueueSize () == 0 && lateOpenStream->GetReceiveQueueSize () == 0
					&& receiveStorage.expired ();
			});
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

void TestSAMCallbackShutdown ()
{
	using namespace i2p::stream;
	using Access = SAMDatagramTestAccess;
	boost::asio::io_context foreign;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto owner = std::make_shared<ClientDestination> (foreign, keys, false);
	auto destination = std::make_shared<StreamingDestination> (owner);
	auto makeStream = [&] { return std::make_shared<Stream> (foreign, destination); };
	auto drain = [&] { i2p::test::DrainReadyHandlers (foreign); };

	// Stall SAM at the exact FORWARD limit. Refuse only the excess
	// stream, leave ACCEPT independent and discard the queued work
	// without running the SAM executor.
	std::vector<std::shared_ptr<Stream>> handoffs;
	auto acceptedAtLimit = makeStream ();
	{
		SAMBridge idle ("127.0.0.1", 0, 0, false);
		auto session = std::make_shared<TestSession> (idle);
		auto socket = std::make_shared<SAMSocket> (idle);
		auto forward = Access::StreamAcceptor (*socket, session, idle.GetEndpoint ());
		for (size_t i = 0; i <= SAM_MAX_PENDING_FORWARDS; ++i)
		{
			handoffs.push_back (makeStream ());
			forward (handoffs.back ());
		}
		Access::StreamAcceptor (*socket, session) (acceptedAtLimit);
		drain ();
		assert (acceptedAtLimit->GetStatus () == eStreamStatusNew);
		for (size_t i = 0; i < SAM_MAX_PENDING_FORWARDS; ++i)
			assert (handoffs[i]->GetStatus () == eStreamStatusNew);
		assert (handoffs.back ()->GetStatus () == eStreamStatusTerminated);
	}
	drain ();
	assert (acceptedAtLimit->GetStatus () == eStreamStatusTerminated);
	for (const auto & stream : handoffs) assert (stream->GetStatus () == eStreamStatusTerminated);

	// Deliver both directions on the destination first. The resulting
	// SAM posts must retain the receive storage but neither may own the
	// socket while its executor is idle. Destroy that executor undrained.
	std::weak_ptr<uint8_t[]> storage;
	auto orphan = makeStream ();
	{
		SAMBridge idle ("127.0.0.1", 0, 0, false);
		auto session = std::make_shared<TestSession> (idle);
		assert (idle.AddSession (session));
		auto socket = std::make_shared<SAMSocket> (idle);
		auto stream = makeStream ();
		Access::AttachStream (*socket, stream);
		Access::SendByte (*socket);
		stream->SetStatusForTesting (eStreamStatusClosed);
		Access::CallI2PReceive (*socket);
		storage = Access::ReceiveStorage (*socket);
		auto accept = Access::StreamAcceptor (*socket, session);
		accept (orphan);
		std::thread destinationThread (drain);
		destinationThread.join ();
		assert (!stream->GetSendBufferSize () && orphan->GetStatus () == eStreamStatusNew);
		std::weak_ptr<SAMSocket> weak = socket;
		socket.reset ();
		assert (weak.expired () && !storage.expired ());
	}
	assert (storage.expired ());
	drain ();
	assert (orphan->GetStatus () == eStreamStatusTerminated);

	auto bridge = std::make_unique<SAMBridge> ("127.0.0.1", 0, 0, false);
	auto session = std::make_shared<TestSession> (*bridge);
	assert (bridge->AddSession (session));
	// Keep the target independently alive through Stop to distinguish
	// revocation from weak expiration. Release it before bridge destruction.
	auto socket = std::make_shared<SAMSocket> (*bridge);
	auto accept = Access::StreamAcceptor (*socket, session);
	auto forward = Access::StreamAcceptor (*socket, session, bridge->GetEndpoint ());
	auto connect = Access::ConnectCallback (*socket, session);
	auto naming = Access::NamingCallback (*socket, nullptr);
	auto receive = Access::DatagramReceiver (*socket, session);
	auto posts = Access::DatagramPosts (*bridge);
	auto deliver = [&] (const std::shared_ptr<Stream> & accepted, const std::shared_ptr<Stream> & forwarded)
	{
		accept (accepted);
		forward (forwarded);
		connect (nullptr);
		naming (nullptr);
		receive (42, 0, 0, nullptr, 0);
	};
	auto queuedAccept = makeStream (), queuedForward = makeStream ();
	std::thread producer (deliver, queuedAccept, queuedForward);
	producer.join ();
	assert (posts->load () == 1);
	// Race bounded datagram posts with revocation. Every accepted
	// reservation must be released even when SAM rejects it on dequeue.
	std::promise<void> start;
	auto ready = start.get_future ();
	std::thread racing ([&]
		{
			start.set_value ();
			for (size_t i = 0; i < 2 * SAM_MAX_DATAGRAM_POSTS; ++i) receive (42, 0, 0, nullptr, 0);
		});
	assert (ready.wait_for (std::chrono::seconds (5)) == std::future_status::ready);
	bridge->Stop ();
	racing.join ();
	const auto admitted = posts->load ();
	assert (admitted && admitted <= SAM_MAX_DATAGRAM_POSTS);
	auto refusedAccept = makeStream (), refusedForward = makeStream ();
	deliver (refusedAccept, refusedForward);
	assert (posts->load () == admitted);
	// No close or transfer may execute inline on a foreign thread.
	for (const auto & stream : { queuedAccept, queuedForward, refusedAccept, refusedForward })
		assert (stream->GetStatus () == eStreamStatusNew);
	drain ();
	for (const auto & stream : { queuedAccept, queuedForward, refusedAccept, refusedForward })
		assert (stream->GetStatus () == eStreamStatusTerminated);
	assert (bridge->GetService ().poll () == admitted + 4);
	assert (!posts->load () && !Access::HasWrites (*socket));
	std::weak_ptr<SAMSocket> weak = socket;
	socket.reset ();
	assert (weak.expired ());
	session.reset ();
	bridge.reset ();

	// Runtime restart constructs a fresh bridge. Late callbacks from
	// the old run can only close the streams on their own executor.
	SAMBridge replacement ("127.0.0.1", 0, 0, false);
	auto current = std::make_shared<TestSession> (replacement);
	assert (replacement.AddSession (current));
	auto active = std::make_shared<SAMSocket> (replacement);
	auto lateAccept = makeStream (), lateForward = makeStream ();
	std::thread late (deliver, lateAccept, lateForward);
	late.join ();
	drain ();
	assert (lateAccept->GetStatus () == eStreamStatusTerminated && lateForward->GetStatus () == eStreamStatusTerminated);
	assert (!posts->load () && !Access::DatagramPosts (replacement)->load ());
	Access::DatagramReceiver (*active, current) (42, 0, 0, nullptr, 0);
	assert (Access::DatagramPosts (replacement)->load () == 1);
	replacement.Stop ();
	assert (replacement.GetService ().poll () == 1);
	assert (!Access::DatagramPosts (replacement)->load () && !Access::HasWrites (*active));
}

void TestRawListenerOwnership ()
{
	using Access = SAMDatagramTestAccess;
	SAMBridge bridge ("127.0.0.1", 0, 0, false);
	auto socket = std::make_shared<SAMSocket> (bridge);
	auto session = std::make_shared<TestSession> (bridge);
	session->Type = SAMSessionType::eSAMSessionTypeRaw;
	session->ListenPort = 9011;
	assert (bridge.AddSession (session));
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto local = std::make_shared<ClientDestination> (bridge.GetService (), keys, false);
	auto datagrams = std::make_shared<i2p::datagram::DatagramDestination> (
		local, false, i2p::datagram::eDatagramV1);
	assert (Access::Listen (*socket, session, datagrams, 0));
	assert (!Access::Listen (*socket, session, datagrams, 0));
	const uint8_t payload[] { 1 };
	std::array<uint8_t, 24> compressed { };
	assert (i2p::data::GzipNoCompression (payload, 1, compressed.data (), compressed.size ()) == compressed.size ());
	auto count = Access::DatagramPosts (bridge);
	datagrams->HandleDataMessagePayload (1234, 9012, compressed.data (), compressed.size (), 42, nullptr);
	assert (!count->load ());
	datagrams->HandleDataMessagePayload (1234, 9011, compressed.data (), compressed.size (), 42, nullptr);
	assert (count->load () == 1);
	Access::Unlisten (*socket);
	assert (Access::Listen (*socket, session, datagrams, 0));
	socket.reset ();
	auto successor = datagrams->ClaimRawReceiver ([] (auto...) { }, 9011, 0);
	assert (successor && successor.Reset ());
	bridge.Stop ();
	bridge.GetService ().poll ();
	assert (!count->load ());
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
		auto oldReceiver = SAMDatagramTestAccess::DatagramReceiver (*socket, original);
		for (size_t i = 0; i <= SAM_MAX_DATAGRAM_POSTS; ++i) oldReceiver (42, 0, 0, one.data (), one.size ());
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
		// The old receiver itself can be called for the first time after
		// replacement. Only the new registration may cause a UDP wake.
		oldReceiver (42, 0, 0, one.data (), one.size ());
		assert (bridge.GetService ().poll_one () == 1);
		assert (!bridge.GetService ().poll_one ());
		bridge.GetService ().restart ();
		SAMDatagramTestAccess::DatagramReceiver (*socket, replacement) (42, 0, 0, one.data (), one.size ());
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
	TestSAMRequiredSecret ();
	TestSAMRotation ();
	TestSAMUnknownCommands ();
	TestSAMControlErrors ();
	TestSAMStreamDirection ();
	TestSAMAcceptOwnership ();
	TestSAMPendingAccept ();
	TestSAMAcceptorRefresh ();
	TestSAMForwardRejectsBusySocket ();
	TestSAMForwardOptions ();
	TestSAMUdpForwardHostResolution ();
	TestSAMMultiThreadStream ();
	TestSAMCallbackShutdown ();
	TestDatagramAdmission ();
	TestRawListenerOwnership ();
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
	SAMDatagramTestAccess::AssertReadGuardsBufferedCommand (*sockets[0]);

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

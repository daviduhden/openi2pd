/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PTunnel.
 *
 * Declares the local-socket/I2P stream connection classes, their HTTP
 * and IRC variants, client keep-alive and server-side access-list
 * handling.
 *
 */

#ifndef I2PTUNNEL_H__
#define I2PTUNNEL_H__

#include <inttypes.h>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include "I2PTunnelHTTP.h"
#include "I2PTunnelAccessFilter.h"
#include <map>
#include <mutex>
#include <set>
#include <vector>
#include <tuple>
#include <utility>
#include <memory>
#include <optional>
#include <sstream>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include "Identity.h"
#include "AtomicSharedPtr.h"
#include "TrustInventory.h"
#include "Destination.h"
#include "Streaming.h"
#include "I2PService.h"
#include "AddressBook.h"

namespace i2p
{
namespace client
{
	constexpr size_t I2P_TUNNEL_CONNECTION_BUFFER_SIZE = 8192;
	constexpr size_t I2P_TUNNEL_CONNECTION_STREAM_MAX_SEND_BUFFER_SIZE = 8 * I2P_TUNNEL_CONNECTION_BUFFER_SIZE;
	constexpr size_t I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE = 16384;
	constexpr int I2P_TUNNEL_CONNECTION_MAX_IDLE = 3600; // in seconds
	constexpr int I2P_TUNNEL_DESTINATION_REQUEST_TIMEOUT = 10; // in seconds
	// Server-tunnel option bounds (Java i2ptunnel defaults).
	constexpr size_t I2P_SERVER_TUNNEL_MAX_PORT_TARGETS = 16;
	constexpr int I2P_SERVER_TUNNEL_DEFAULT_POST_MAX = 0;
	constexpr uint64_t I2P_SERVER_TUNNEL_POST_WINDOW = 300; // in seconds
	constexpr uint64_t I2P_SERVER_TUNNEL_DEFAULT_POST_BAN = 1200;
	constexpr uint64_t I2P_SERVER_TUNNEL_DEFAULT_POST_TOTAL_BAN = 600;
	// for HTTP tunnels
	constexpr std::string_view X_I2P_DEST_HASH { "X-I2P-DestHash" }; // hash in base64
	constexpr std::string_view X_I2P_DEST_B64 { "X-I2P-DestB64" }; // full address in base64
	constexpr std::string_view X_I2P_DEST_B32 { "X-I2P-DestB32" }; // .b32.i2p address

	class I2PServerTunnelHTTPPolicy;
	class I2PServerTunnelTargetMap;

	/// Incremental plaintext IRC parser for one direction of one
	/// connection. Calls are serialized on the tunnel executor.
	class IRCClientFilter
	{
	public:
		using Clock = std::chrono::steady_clock;
		explicit IRCClientFilter (bool outbound, std::shared_ptr<std::string> expectedPong = nullptr);
		~IRCClientFilter ();
		/// Replace output with complete permitted lines. False
		/// requires closing the connection and discarding output.
		bool Feed (std::string_view input, std::string & output, Clock::time_point now);
		/// An incomplete line has an absolute completion deadline.
		bool Expired (Clock::time_point now) const;

	private:
		void FilterLine (std::string_view line, std::string & output);

		bool m_Outbound;
		std::shared_ptr<std::string> m_ExpectedPong;
		std::string m_Line;
		Clock::time_point m_Started { }, m_Window { };
		size_t m_Count = 0;
	};

	/// Google-style IRC server host-mangling options. Java
	/// I2PTunnelIRCServer options map directly onto these fields.
	enum class IRCServerMethod
	{
		eUser, // Rewrite the USER hostname field.
		eWebirc // Prefix a WEBIRC command before client data.
	};

	struct IRCServerOptions
	{
		IRCServerMethod method = IRCServerMethod::eUser;
		/// Optional cloaking passphrase. Empty selects a random 32-byte
		/// key generated once per tunnel. A nonempty value is trimmed
		/// and SHA-256 hashed like Java. Treated as a secret.
		std::string cloakKey;
		std::string fakeHostname = "%f.b32.i2p";
		/// Treated as a secret and never logged.
		std::string webircPassword;
		std::string webircSpoofIP = "127.0.0.1";
		IRCServerOptions () = default;
		IRCServerOptions (const IRCServerOptions &) = default;
		IRCServerOptions & operator= (const IRCServerOptions & other);
		~IRCServerOptions ();
	};

	/// Parse `ircserver.method` (`user` or `webirc`, ASCII
	/// case-insensitive). Invalid values return false.
	bool ParseIRCServerMethod (std::string_view text, IRCServerMethod & method);
	/// Validate all options without echoing secret or operand values.
	bool ValidateIRCServerOptions (const IRCServerOptions & options, std::string & error);
	/// SHA-256 of the trimmed UTF-8 passphrase, matching Java.
	std::array<uint8_t, 32> DeriveIRCServerCloakKey (std::string_view passphrase);
	/// SHA-256(destination bytes || cloak key), Base32 encoded and
	/// substituted into `%f` (destination hash) / `%c` (cloak).
	std::string FormatIRCServerCloakHost (const i2p::data::IdentityEx & identity,
		const std::array<uint8_t, 32> & cloakKey, std::string_view fakeHostname);
	/// Build the one-shot WEBIRC command for method=webirc; empty on
	/// an invalid option combination. The password is never logged.
	std::string FormatIRCServerWebIrcCommand (const IRCServerOptions & options, std::string_view cloakedHostname);

	/// Bounded registration parser for an IRC server tunnel (`method=user`).
	/// It owns a persistent line buffer across feeds, only processes
	/// complete lines, enforces a 1024-byte line / 10-line / 30-second
	/// absolute limit, rejects HTTP/BitTorrent/Gnutella first lines and
	/// rewrites only the USER hostname to the configured cloak.
	class IRCServerRegistrationParser
	{
	public:
		using Clock = std::chrono::steady_clock;
		enum class Result
		{
			ePending,
			eComplete,
			eRegistrationError,
			eTimeout
		};
		static constexpr size_t MAX_LINE_LENGTH = 1024;
		static constexpr size_t MAX_LINES = 10;
		static constexpr size_t MAX_REGISTRATION_BYTES = MAX_LINES * (MAX_LINE_LENGTH + 2);
		static constexpr int64_t TIMEOUT_SECONDS = 30;
		explicit IRCServerRegistrationParser (std::string cloakedHostname, Clock::time_point started = Clock::now ());
		~IRCServerRegistrationParser ();
		Result Feed (std::string_view input, std::string & output, Clock::time_point now);
		bool Expired (Clock::time_point now) const;
		bool IsComplete () const { return m_Complete; }
		void Clear ();

	private:
		std::string m_Hostname, m_Line, m_Pending;
		Clock::time_point m_Started;
		size_t m_Lines = 0;
		bool m_Complete = false;
		bool m_Failed = false;
	};

	/// Server identity for a local client tunnel. Only the public
	/// leaf digest and validity are available for inspection.
	class TunnelListenerTLS final
	{
	public:
		/// Read the fixed pair for binding or a verified renewal.
		static std::shared_ptr<TunnelListenerTLS> Load ();
		/// Borrow PEM views during construction. Throw on failure.
		TunnelListenerTLS (std::string_view chain, std::string_view key);
		i2p::data::TrustEntry Certificate () const;
		/// Public chain bytes must match the reviewed file exactly.
		const std::array<uint8_t, 32> & ChainStamp () const { return m_ChainStamp; }
		bool ValidNow () const;

	private:
		friend class TunnelTLSWire;
		std::array<uint8_t, 32> m_ChainStamp { };
		mutable boost::asio::ssl::context m_Context { boost::asio::ssl::context::tls_server };
	};

	/// One last result per configured trust context. Connections own
	/// the observation independently of the server and its successors.
	class BackendTLSObservation final
	{
	public:
		enum class Result
		{
			Idle,
			Setup,
			Connect,
			Timeout,
			Handshake,
			Trust,
			Time,
			Identity,
			Verified
		};
		explicit BackendTLSObservation (bool custom)
			: m_Custom (custom)
		{
		}
		void Record (Result result) noexcept { m_Result.store (result); }
		/// Gate application IO on both transport and verification.
		[[nodiscard]] bool Finish (SSL * session, bool complete) noexcept;
		/// Only the trust source and a closed result cross IPC.
		std::string Snapshot () const;

	private:
		const bool m_Custom;
		std::atomic<Result> m_Result { Result::Idle };
	};

	class TunnelTLSWire;

	/// Bridges a local TCP socket and an I2P stream, optionally through
	/// TLS. The service holds the handler while its reverse reference is
	/// weak; Terminate closes its transports and removes the handler from
	/// that owner.
	class I2PTunnelConnection : public I2PServiceHandler, public std::enable_shared_from_this<I2PTunnelConnection>
	{
	public:
		I2PTunnelConnection (std::shared_ptr<I2PService> owner, std::shared_ptr<boost::asio::ip::tcp::socket> socket,
			std::shared_ptr<const i2p::data::LeaseSet> leaseSet, uint16_t port = 0); // to I2P
		I2PTunnelConnection (std::shared_ptr<I2PService> owner, std::shared_ptr<boost::asio::ip::tcp::socket> socket,
			std::shared_ptr<i2p::stream::Stream> stream, bool filterIRC = false,
			std::shared_ptr<TunnelTLSWire> listener = nullptr); // client
		I2PTunnelConnection (std::shared_ptr<I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			const boost::asio::ip::tcp::endpoint & target,
			std::shared_ptr<boost::asio::ssl::context> sslCtx = nullptr); // from I2P
		~I2PTunnelConnection ();
		/// Start the stream and bidirectional receive paths.
		/// Without @a msg, an empty send starts the streaming handshake.
		/// Local TCP input uses asynchronous reads with send-buffer
		/// backpressure; this does not impose an idle-input deadline.
		void I2PConnect (const uint8_t * msg = nullptr, size_t len = 0);
		virtual void Connect (bool isUniqueLocal = true);
		virtual void Connect (const boost::asio::ip::address & localAddress);
		/// Close transports and unregister this shared-owned handler.
		/// Proxy handoffs can call this even if startup failed.
		void Terminate () override;

	protected:
		virtual void Established ();
		/// Called before Terminate when the peer stream ends or errors.
		virtual void OnConnectionEnded () { }
		/// Called after a local-socket write completes (or fails).
		virtual void OnWriteCompleted () { }
		bool IsClosed () const { return m_Closed; }

		void Receive ();
		/// Queue at most one destination read. A local write retains
		/// the received bytes until its completion resumes the pump.
		void StreamReceive ();
		void HandleStreamReceive (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		virtual void Write (const uint8_t * buf, size_t len); // can be overloaded
		virtual void WriteToStream (const uint8_t * buf, size_t len); // can be overloaded

		std::shared_ptr<boost::asio::ip::tcp::socket> GetSocket () const { return m_Socket; };
		std::shared_ptr<i2p::stream::Stream> GetStream () const
		{
			auto admission = ListenerGuard ();
			return m_Stream;
		}
		uint8_t * GetStreamBuffer () { return m_StreamBuffer.get (); };
		bool IsWritingSocket () const { return m_WritingSocket; }
		std::unique_lock<std::recursive_mutex> ListenerGuard () const;

	private:
		struct IRCSession
		{
			explicit IRCSession (boost::asio::io_context & service)
				: expectedPong (std::make_shared<std::string> ())
				, incoming (false, expectedPong)
				, outgoing (true, expectedPong)
				, timer (service)
			{
			}
			std::shared_ptr<std::string> expectedPong;
			IRCClientFilter incoming, outgoing;
			std::string pendingWrite;
			boost::asio::steady_timer timer;
			using Clock = IRCClientFilter::Clock;
			Clock::time_point writeStarted { }, expires = Clock::now () + std::chrono::hours (12);
		};
		std::unique_ptr<IRCSession> m_IRC;
		void CheckIRCDeadline ();
		void HandleConnect (const boost::system::error_code & ecode);
		void HandleHandshake (const boost::system::error_code & ecode);
		void HandleReceive (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleWrite (const boost::system::error_code & ecode);
		bool CanSendStreamData () const;
		void KeepTransferExecutorsRunning ();
		void HandleStreamWrite (const boost::system::error_code & error, size_t sent, size_t expected);

	private:
		uint8_t m_Buffer[I2P_TUNNEL_CONNECTION_BUFFER_SIZE];
		// A posted stream read can outlive the tunnel and its socket.
		std::shared_ptr<uint8_t[]> m_StreamBuffer
			= std::make_shared<uint8_t[]> (I2P_TUNNEL_CONNECTION_STREAM_BUFFER_SIZE);
		std::shared_ptr<boost::asio::ip::tcp::socket> m_Socket;
		std::shared_ptr<boost::asio::ssl::stream<boost::asio::ip::tcp::socket &>> m_SSL;
		std::shared_ptr<TunnelTLSWire> m_Listener;
		std::shared_ptr<BackendTLSObservation> m_BackendTLS;
		// Plain sockets and backend TLS need the same teardown exclusion
		// as accepted TLS listeners when the two executors differ.
		mutable std::recursive_mutex m_SocketGate;
		std::optional<boost::asio::executor_work_guard<boost::asio::ip::tcp::socket::executor_type>> m_SocketWork;
		std::atomic<bool> m_HandshakePending { false };
		std::atomic<bool> m_Closed { false };
		std::shared_ptr<i2p::stream::Stream> m_Stream;
		// During a final drain the local socket can be the only pending
		// I/O. Its completion will submit another read or close the stream.
		std::optional<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_StreamWork;
		boost::asio::ip::tcp::endpoint m_RemoteEndpoint;
		bool m_IsReceiving;
		bool m_ReadingStream = false, m_WritingSocket = false;
		size_t m_PendingSendBytes = 0;
		friend struct I2PTunnelTransferTestAccess;
		void (*m_SubmissionCheckpointForTesting) () = nullptr;
	};

	/// Client-side HTTP tunnel connection: it parses the first header
	/// block it forwards towards the local socket with the ClientRequest
	/// mode, so the bytes are bounded and carry a single `Connection:
	/// close`.
	/// @warning The transform is applied in the stream-to-local
	///          direction, and it is the *request* transform; do not reuse
	///          this class for a proxied response, where a ClientResponse
	///          transform is required. The HTTP proxy therefore uses its
	///          own connection type for that direction.
	class I2PClientTunnelConnectionHTTP : public I2PTunnelConnection
	{
	public:
		I2PClientTunnelConnectionHTTP (std::shared_ptr<I2PService> owner,
			std::shared_ptr<boost::asio::ip::tcp::socket> socket, std::shared_ptr<i2p::stream::Stream> stream)
			: I2PTunnelConnection (owner, socket, stream)
			, m_RequestHeader (I2PTunnelHTTPHeader::Mode::ClientRequest) { };

	protected:
		void Write (const uint8_t * buf, size_t len) override;

	private:
		I2PTunnelHTTPHeader m_RequestHeader;
	};

	/// Server-side HTTP tunnel connection: injects the configured host /
	/// X-I2P identity header, evaluates the request policy and, when it
	/// refuses, writes exactly one generated response before closing.
	///
	/// Each request opens a fresh backend connection with a forced
	/// `Connection: close` (except an upgrade). Response completion and
	/// keep-alive eligibility are parsed before another request is
	/// handled; coalesced bytes stay in a bounded pending buffer and are
	/// never forwarded raw. All callbacks check the stopped state and
	/// backend generation.
	/// @warning The rejection response is derived only from the
	///          policy decision and a status/reason pair; the client's
	///          request line, target and headers are never echoed, so a
	///          refused request cannot be reflected back into the
	///          response.
	class I2PServerTunnelConnectionHTTP : public I2PTunnelConnection
	{
	public:
		I2PServerTunnelConnectionHTTP (std::shared_ptr<I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			const boost::asio::ip::tcp::endpoint & target, const std::string & host, const std::string & XI2P,
			std::shared_ptr<boost::asio::ssl::context> sslCtx = nullptr,
			std::shared_ptr<I2PServerTunnelHTTPPolicy> policy = nullptr, bool keepAlive = true);
		~I2PServerTunnelConnectionHTTP () override;
		void Terminate () override;
		void Connect (bool isUniqueLocal = true) override;
		void Connect (const boost::asio::ip::address & localAddress) override;

	protected:
		void Established () override;
		void OnConnectionEnded () override;
		void Write (const uint8_t * buf, size_t len) override;
		void WriteToStream (const uint8_t * buf, size_t len) override;

	private:
		struct BackendContext
		{
			BackendContext (boost::asio::io_context & service, uint64_t generationId)
				: socket (std::make_shared<boost::asio::ip::tcp::socket> (service))
				, generation (generationId)
			{
			}
			std::shared_ptr<boost::asio::ip::tcp::socket> socket;
			std::shared_ptr<boost::asio::ssl::stream<boost::asio::ip::tcp::socket &>> ssl;
			std::shared_ptr<BackendTLSObservation> tls;
			std::array<char, I2P_TUNNEL_CONNECTION_BUFFER_SIZE> readBuffer { };
			uint64_t generation;
			bool connecting = false, handshaking = false, reading = false;
		};

		void StartHttpSession ();
		void ExecuteActions (std::vector<I2PHTTPServerAction> actions);
		void OpenBackend ();
		void CloseBackend ();
		void FailBackend (std::string_view reason, bool tlsTimeout = false);
		void QueueBackendWrite (std::string data);
		void PumpBackendWrites ();
		void HandleBackendWrite (const std::shared_ptr<BackendContext> & backend,
			const std::shared_ptr<std::string> & buffer, const boost::system::error_code & ecode, size_t bytes);
		void StartBackendRead ();
		void HandleBackendRead (
			const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode, size_t bytes);
		void HandleBackendConnected (
			const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode);
		void HandleBackendHandshake (
			const std::shared_ptr<BackendContext> & backend, const boost::system::error_code & ecode);
		void QueueClientWrite (std::string data);
		void PumpClientWrites ();
		void HandleClientWrite (
			const std::shared_ptr<std::string> & buffer, const boost::system::error_code & ecode, size_t bytes);
		void RequestClientRead ();
		void MaybeNotifyClientDrained ();
		void OnClientWritesDrained ();
		void UpdateDeadlines ();
		void CancelHeaderTimer ();
		void ArmHeaderTimer (std::chrono::seconds timeout);
		void CancelResponseTimer ();
		void ArmResponseTimer (std::chrono::seconds timeout);
		void CancelIoTimer ();
		void ArmIoTimer (std::chrono::seconds timeout);
		void HandleHeaderTimeout ();
		void HandleResponseTimeout ();
		void HandleIoTimeout ();

		std::shared_ptr<I2PServerTunnelHTTPPolicy> m_Policy;
		std::string m_Host, m_Identity;
		boost::asio::ip::tcp::endpoint m_Target;
		std::shared_ptr<boost::asio::ssl::context> m_SSLCtx;
		bool m_KeepAlive;
		std::unique_ptr<I2PHTTPServerSession> m_Session;
		bool m_SessionStarted = false;
		bool m_Terminated = false;
		bool m_UniqueLocal = true;
		std::optional<boost::asio::ip::address> m_LocalAddress;

		uint64_t m_BackendGeneration = 0;
		std::shared_ptr<BackendContext> m_Backend;
		std::deque<std::shared_ptr<std::string>> m_BackendWriteQueue;
		std::shared_ptr<std::string> m_BackendWriteActive;
		size_t m_BackendQueuedBytes = 0;

		std::deque<std::shared_ptr<std::string>> m_ClientWriteQueue;
		std::shared_ptr<std::string> m_ClientWriteActive;
		size_t m_ClientQueuedBytes = 0;
		bool m_CloseClientAfterDrain = false;
		bool m_ClientReadWanted = false;
		bool m_StreamReadActive = false;

		std::shared_ptr<boost::asio::steady_timer> m_HeaderTimer, m_ResponseTimer, m_IoTimer;
		uint64_t m_HeaderTimerToken = 0, m_ResponseTimerToken = 0, m_IoTimerToken = 0;
		uint64_t m_HeaderTimerSerial = 0, m_ResponseTimerSerial = 0;
	};

	/// IRC server-tunnel connection. In `method=user` it parses a bounded
	/// persistent registration buffer and rewrites only the USER hostname
	/// with the keyed SHA-256 cloak; in `method=webirc` it prefixes one
	/// WEBIRC command with the same cloaked hostname. A missing remote
	/// identity closes before formatting or writing any credential.
	/// @warning The WEBIRC password and cloaking key are credentials.
	///          They are written only into the outbound IRC command or
	///          cloak computation; they never reach a log, an error reply
	///          or a diagnostic string, and owned buffers are cleansed.
	class I2PTunnelConnectionIRC : public I2PTunnelConnection
	{
	public:
		I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			const boost::asio::ip::tcp::endpoint & target, const std::string & webircPass,
			std::shared_ptr<boost::asio::ssl::context> sslCtx = nullptr);
		I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			const boost::asio::ip::tcp::endpoint & target, IRCServerOptions options,
			std::shared_ptr<boost::asio::ssl::context> sslCtx = nullptr);
		I2PTunnelConnectionIRC (std::shared_ptr<I2PService> owner, std::shared_ptr<i2p::stream::Stream> stream,
			const boost::asio::ip::tcp::endpoint & target, IRCServerOptions options,
			const std::array<uint8_t, 32> & cloakKey, std::shared_ptr<boost::asio::ssl::context> sslCtx = nullptr);
		/// Cleanses credentials, keys and buffered registration text.
		~I2PTunnelConnectionIRC ();
		void Terminate () override;
		/// Deterministic test seam for the registration timeout reply.
		void ExpireRegistrationForTesting () { HandleRegistrationTimeout (); }

	protected:
		void Established () override;
		void Write (const uint8_t * buf, size_t len) override;
		void OnConnectionEnded () override;
		void OnWriteCompleted () override;

	private:
		std::string BuildCloakedHostname () const;
		void ArmRegistrationTimer ();
		void CancelRegistrationTimer ();
		void HandleRegistrationTimeout ();
		void FailRegistration (std::string_view reply);
		void CompleteRegistration (std::string & output);
		void ClearOutput ();
		friend struct I2PTunnelIRCWriteTestAccess;

		std::shared_ptr<const i2p::data::IdentityEx> m_From;
		IRCServerOptions m_Options;
		std::array<uint8_t, 32> m_CloakKey { };
		std::unique_ptr<IRCServerRegistrationParser> m_Registration;
		std::unique_ptr<boost::asio::steady_timer> m_RegistrationTimer;
		std::string m_OutPacket;
		std::chrono::steady_clock::time_point m_RegistrationStarted { };
		bool m_WebircSent = false;
		bool m_RegistrationDone = false;
		bool m_Failed = false;
		bool m_Terminated = false;
	};

	/// Client tunnel (local TCP listener to an I2P destination).
	///
	/// One configured section may name several destinations: every
	/// accepted local socket is sent to the next resolvable destination in
	/// round-robin order, and an unresolvable entry is skipped so one dead
	/// server cannot block the whole listener. An optional keep-alive
	/// timer pings every resolved destination so the spare ones do not go
	/// cold while the primary carries the traffic.
	///
	/// The address list is resolved lazily and cached for the running
	/// tunnel; a name that could not be resolved is retried on the next
	/// accepted socket, and Stop() clears the cache.
	class I2PClientTunnel : public TCPIPAcceptor
	{
	protected:
		// Implements TCPIPAcceptor
		std::shared_ptr<I2PServiceHandler> CreateHandler (
			std::shared_ptr<boost::asio::ip::tcp::socket> socket) override;

	public:
		I2PClientTunnel (const std::string & name, const std::string & destination, const std::string & address,
			uint16_t port, std::shared_ptr<ClientDestination> localDestination, uint16_t destinationPort = 0);
		~I2PClientTunnel () { }
		/// Initial setup only, before binding the listener.
		void SetListenerTLS (std::shared_ptr<TunnelListenerTLS> identity);
		/// Pin the current identity for the lifetime of a connection.
		std::shared_ptr<TunnelListenerTLS> ListenerTLS () const { return m_ListenerTLS.Load (); }
		/// Serialize with listener lifecycle. Replace only the named
		/// TLS context, preserving admitted handshakes and streams.
		/// Refuse stale, invalid or plaintext listeners.
		bool RotateListenerTLS (
			std::shared_ptr<TunnelListenerTLS> expected, std::shared_ptr<TunnelListenerTLS> replacement);
		/// Set only before publishing the listener.
		void EnableIRCFilter () { m_FilterIRC = true; }
		bool FiltersIRC () const { return m_FilterIRC; }
		/// Java `i2cp.delayOpen` semantics for an exclusive private
		/// client destination: bind the local listener immediately, but
		/// keep tunnel-pool demand suspended and do not arm keep-alive
		/// pings until the first local connection is about to open an
		/// I2P stream. Shared or public destinations stay active.
		void SetDelayOpen (bool delayOpen);
		bool DelayOpen () const { return m_DelayOpen.load (std::memory_order_relaxed); }
		bool IsDelayOpenPending () const { return m_DelayOpenPending.load (std::memory_order_relaxed); }
		/// Release a pending delayOpen suspension for the first local
		/// connection. No-op unless Start() suspended an exclusive
		/// destination. Called by the listener handler and regression
		/// tests before opening an I2P stream.
		void ActivateForLocalConnection ();

		void Start () override;
		void Stop () override;

		const char * GetName () const override { return m_Name.c_str (); }
		void SetKeepAliveInterval (uint32_t keepAliveInterval);
		// Configured destination names, in round-robin order, for the
		// administrative inventory.
		const std::vector<std::string> & GetDestinations () const { return m_Destinations; }
		uint16_t GetDestinationPort () const { return m_DestinationPort; }

	private:
		std::shared_ptr<const Address> GetAddress ();

		void ScheduleKeepAliveTimer ();
		void HandleKeepAliveTimer (const boost::system::error_code & ecode);

	private:
		std::string m_Name;
		i2p::util::AtomicSharedPtr<TunnelListenerTLS> m_ListenerTLS;
		bool m_FilterIRC = false;
		std::atomic<bool> m_DelayOpen { false };
		std::atomic<bool> m_DelayOpenPending { false };
		std::vector<std::string> m_Destinations;
		std::vector<std::shared_ptr<const Address>> m_Addresses; // resolved lazily, same order
		size_t m_NextAddress;
		uint16_t m_DestinationPort;
		uint32_t m_KeepAliveInterval;
		std::mutex m_AddressMutex;
		std::shared_ptr<boost::asio::steady_timer> m_KeepAliveTimer;
	};

	// Immutable, bounded `targetForPort.&lt;port&gt;=host:port` map. At
	// most I2P_SERVER_TUNNEL_MAX_PORT_TARGETS entries; malformed values,
	// duplicate local ports and out-of-range ports are rejected at
	// configuration load.
	class I2PServerTunnelTargetMap
	{
	public:
		struct Entry
		{
			std::string host;
			uint16_t port = 0;
		};
		struct Selection
		{
			enum class Status
			{
				eDefault,
				eTarget,
				eReset
			};
			Status status = Status::eDefault;
			std::string host;
			uint16_t port = 0;
		};

		bool Add (uint16_t localPort, std::string host, uint16_t port, std::string & error);
		// Parses one `host:port` specification; `[v6]:port` is accepted.
		bool AddSpec (uint16_t localPort, std::string_view specification, std::string & error);
		Selection Select (uint16_t acceptedLocalPort) const;
		// Java requires an explicit mapping for these local ports.
		static bool IsReservedLocalPort (uint16_t localPort) { return localPort == 443 || localPort == 22; }
		bool Empty () const { return m_Targets.empty (); }
		size_t Size () const { return m_Targets.size (); }
		const std::map<uint16_t, Entry> & Entries () const { return m_Targets; }

	private:
		std::map<uint16_t, Entry> m_Targets;
	};

	/// Server tunnel (I2P destination to a local TCP service).
	///
	/// The tunnel registers one acceptor on a streaming destination,
	/// either the port-specific one (`inport`) or the destination-wide
	/// default when `defaultacceptor=true`. A port-specific tunnel never
	/// adopts the default destination implicitly: doing so would silently
	/// serve every unregistered port. The acceptor callback holds a weak
	/// owner plus the start generation, so a completion from an earlier
	/// run answers with a RESET instead of reaching a stopped tunnel.
	///
	/// Admission is decided before a stream exists: the optional
	/// `filterDefinition` predicate runs inside the SYN path, and a denial
	/// is answered with either silence or one signed RESET according to
	/// `limitAction`. Stop() (the forced form) additionally closes the
	/// live stream/socket pairs; Stop(false) leaves them to drain.
	class I2PServerTunnel : public I2PService
	{
	public:
		I2PServerTunnel (const std::string & name, const std::string & address, uint16_t port,
			std::shared_ptr<ClientDestination> localDestination, uint16_t inport = 0, bool gzip = true);

		/// Requires lifecycle serialization. Throws if the streaming
		/// listener is unavailable. Call Stop on partial startup.
		void Start () override;
		void Stop () override;
		// Java I2PTunnelServer.stop(forced): stop accepting in both cases;
		// close the live stream/socket pairs only when forced or when nothing
		// is in use. Stop() is the forced form used by daemon shutdown.
		virtual void Stop (bool forced);
		bool IsInUse () const { return GetNumHandlers () > 0; }

		void SetAccessList (const std::set<i2p::data::IdentHash> & accessList);
		// Installs the parsed `filterDefinition` and its rejection action.
		// The predicate runs inside the streaming SYN path, before any stream
		// is created; `limitAction=reset` answers a denial with a signed
		// RESET, anything else (the default) keeps the peer in silence.
		void SetAccessFilter (std::shared_ptr<const FilterDefinition> definition, std::string_view limitAction);
		/// Configure before Start. Only HTTP tunnels may opt in
		/// to overload replies. Filter denials remain separate.
		void SetLimitAction (std::string_view limitAction);
		bool UsesHTTPRejection () const { return m_HTTPRejection; }
		const i2p::stream::HTTPRejectionConfig & GetHTTPRejectionConfig () const { return m_HTTPConfig; }
		bool HasAdmissionPolicy () const { return m_AccessFilter || m_LimitActionConfigured; }
		// Wire action used for a refused SYN (`limitAction`). Filter denials
		// default to a silent drop; `limitAction=reset` opts into a signed
		// RESET.
		TunnelAccessRejectAction GetAccessRejectAction () const { return m_AccessRejectAction; }

		void SetTargets (const I2PServerTunnelTargetMap & targets);
		const I2PServerTunnelTargetMap & GetTargets () const { return m_Targets; }
		void SetDefaultAcceptor (bool isDefaultAcceptor) { m_IsDefaultAcceptor = isDefaultAcceptor; }
		bool IsDefaultAcceptor () const { return m_IsDefaultAcceptor; }

		void SetUniqueLocal (bool isUniqueLocal) { m_IsUniqueLocal = isUniqueLocal; }
		bool IsUniqueLocal () const { return m_IsUniqueLocal; }

		/// Configure before publication. A nonempty PEM file replaces
		/// provider roots. Failure throws and leaves the context intact.
		void EnableBackendTLS (const std::string & caFile = { });
		/// Bind a fresh client SSL to the configured target for this
		/// port. Caller owns the SSL and must discard it on failure.
		[[nodiscard]] bool ConfigureBackendTLS (SSL * ssl, uint16_t localPort) const;
		std::shared_ptr<BackendTLSObservation> BackendTLS () const { return m_BackendTLS; }
		std::shared_ptr<boost::asio::ssl::context> GetSSLCtx () const { return m_SSLCtx; };

		void SetLocalAddress (const std::string & localAddress);

		const std::string & GetAddress () const { return m_Address; }
		uint16_t GetPort () const { return m_Port; };
		uint16_t GetLocalPort () const { return m_LocalPort; };
		const boost::asio::ip::tcp::endpoint & GetEndpoint () const { return m_Endpoint; }
		// Local target for a stream accepted on `localPort`. Returns false
		// when the port has no usable target and the stream must be reset:
		// Java requires an explicit `targetForPort` mapping for 443 and 22.
		bool SelectTarget (uint16_t localPort, boost::asio::ip::tcp::endpoint & target) const;

		const char * GetName () const override { return m_Name.c_str (); }

		void Accept ();
		void DetachAcceptor (); // called before the tunnels are read again on reload

	protected:
		// True only while this tunnel's main acceptor token is still
		// the installed registration on its destination.
		bool HasInstalledAcceptor () const;
		virtual bool SupportsHTTPRejection () const { return false; }
		virtual void HandleAccept (std::shared_ptr<i2p::stream::Stream> stream);
		void Connect (std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target);
		virtual std::shared_ptr<I2PTunnelConnection> CreateI2PConnection (
			std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target);

	private:
		// Exact destination and ownership token installed by this
		// tunnel. A stale token never authorizes detaching a successor
		// acceptor.
		struct AcceptorInstallation
		{
			std::shared_ptr<i2p::stream::StreamingDestination> destination;
			i2p::stream::StreamingDestination::AcceptorToken token = 0;
			void Reset ()
			{
				destination.reset ();
				token = 0;
			}
		};
		bool Resolve (std::shared_ptr<i2p::stream::Stream> stream);
		// Cancels and releases the in-flight address resolver. Its completion
		// handler runs on the destination's io_context and clears the same
		// member, so both paths serialize through m_ResolverMutex.
		void CancelResolver ();
		void HandleResolve (const boost::system::error_code & ecode,
			boost::asio::ip::tcp::resolver::results_type endpoints, std::shared_ptr<i2p::stream::Stream> stream);
		// Registers the acceptor and its owner-scoped admission policy
		// atomically on one streaming destination. The lambda holds a
		// weak owner plus the start generation. Copy or post failure
		// leaves the previous owner and policy untouched.
		void InstallAcceptor (const std::shared_ptr<i2p::stream::StreamingDestination> & destination);
		bool HasCurrentPort () const;
		// Builds this tunnel's owner-scoped policy before publication.
		i2p::stream::StreamingDestination::AcceptorPolicy BuildAdmissionPolicy ();
		// Resolves `targetForPort` hostnames asynchronously; a nameless (IP
		// literal) entry is installed immediately.
		void ResolveTargets ();
		void CancelTargetResolvers ();
		void HandleTargetResolve (const boost::system::error_code & ecode,
			boost::asio::ip::tcp::resolver::results_type endpoints, uint16_t localPort);

	private:
		bool m_IsUniqueLocal;
		bool m_IsDefaultAcceptor; // this tunnel is the one accepting on the destination
		std::string m_Name, m_Address;
		uint16_t m_Port;
		const uint16_t m_LocalPort;
		boost::asio::ip::tcp::endpoint m_Endpoint;
		std::shared_ptr<i2p::stream::StreamingDestination> m_PortDestination;
		// Main registration: the port-specific destination, or the
		// default destination when this tunnel accepts on port zero.
		AcceptorInstallation m_PortAcceptor;
		// The default streaming destination when `defaultacceptor=true`
		// made a port-specific tunnel take it over as well.
		AcceptorInstallation m_DefaultAcceptor;
		std::set<i2p::data::IdentHash> m_AccessList;
		bool m_IsAccessList;
		std::shared_ptr<const FilterDefinition> m_AccessFilterDefinition;
		std::shared_ptr<TunnelAccessFilter> m_AccessFilter;
		TunnelAccessRejectAction m_AccessRejectAction;
		bool m_LimitActionConfigured;
		bool m_HTTPRejection = false;
		i2p::stream::HTTPRejectionConfig m_HTTPConfig;
		I2PServerTunnelTargetMap m_Targets;
		mutable std::mutex m_TargetsMutex;
		std::map<uint16_t, boost::asio::ip::tcp::endpoint> m_ResolvedTargets;
		std::vector<std::shared_ptr<boost::asio::ip::tcp::resolver>> m_TargetResolvers;
		std::atomic<uint64_t> m_Generation;
		std::unique_ptr<boost::asio::ip::address> m_LocalAddress;
		std::shared_ptr<boost::asio::ssl::context> m_SSLCtx;
		std::shared_ptr<BackendTLSObservation> m_BackendTLS;
		// Guarded by m_ResolverMutex: Stop() runs on the caller's thread
		// while the resolver completion runs on the destination's io_context.
		mutable std::mutex m_ResolverMutex;
		std::shared_ptr<boost::asio::ip::tcp::resolver> m_Resolver;
	};

	enum class I2PServerTunnelRequestDecision
	{
		eAllow,
		eForbidden, // rejectInproxy / rejectReferer / rejectUserAgents
		eTooManyRequests // POST/PUT throttle
	};

	// Server-tunnel HTTP request policy: `spoofedhost.&lt;port&gt;` with a
	// `hostoverride` fallback, the inproxy/referer/user-agent rejects and
	// the bounded POST/PUT throttle. Header names and values are never
	// logged.
	class I2PServerTunnelHTTPPolicy
	{
	public:
		/// Validate and replace the hostoverride fallback. Throws
		/// std::invalid_argument on line breaks, controls or spaces.
		void SetHostOverride (std::string host);
		bool SetSpoofedHost (uint16_t port, std::string host, std::string & error);
		// The spoofed host for the accepted local port, else the override.
		std::string HostFor (uint16_t port) const;

		void SetRejectInproxy (bool reject)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_RejectInproxy = reject;
		}
		void SetRejectReferer (bool reject)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			m_RejectReferer = reject;
		}
		// Comma separated, case-insensitive substrings.
		bool SetRejectUserAgents (std::string_view list, std::string & error);
		void SetPostLimit (int perWindow);

		/// Saturating 429 count for this policy's lifetime.
		/// No per-origin state leaves the policy lock.
		uint32_t PostDenied () const
		{
			std::lock_guard lock (m_Mutex);
			return m_PostDenied;
		}

		int GetPostLimit () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_PostLimit;
		}
		bool IsRejectInproxy () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_RejectInproxy;
		}
		bool IsRejectReferer () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_RejectReferer;
		}
		size_t GetNumRejectUserAgents () const
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			return m_RejectUserAgents.size ();
		}

		// Inspects one complete transformed request header (request line and
		// header lines, CRLF or LF terminated).
		I2PServerTunnelRequestDecision Check (
			std::string_view header, uint64_t nowSeconds, const i2p::data::IdentHash * origin = nullptr);

		/// Configure before accepting streams. Durations use seconds.
		void SetPostPolicy (int total, int perPeer, int window, int peerBan, int totalBan);

	private:
		static constexpr size_t MAX_SPOOFED_HOSTS = 16;
		static constexpr size_t MAX_REJECT_USER_AGENTS = 32;
		static constexpr size_t MAX_PATTERN_LENGTH = 256;

		mutable std::mutex m_Mutex;
		std::map<uint16_t, std::string> m_SpoofedHosts;
		std::string m_HostOverride;
		std::vector<std::string> m_RejectUserAgents; // lowercased substrings
		bool m_RejectInproxy = false, m_RejectReferer = false;
		int m_PostLimit = I2P_SERVER_TUNNEL_DEFAULT_POST_MAX; // 0 disables unless configured
		struct PostOrigin
		{
			uint64_t blockedUntil = 0;
			int count = 0;
		};
		std::map<i2p::data::IdentHash, PostOrigin> m_Origins;
		int m_PerPeer = 0;
		uint64_t m_Window = I2P_SERVER_TUNNEL_POST_WINDOW;
		uint64_t m_PeerBan = I2P_SERVER_TUNNEL_DEFAULT_POST_BAN;
		uint64_t m_TotalBan = I2P_SERVER_TUNNEL_DEFAULT_POST_TOTAL_BAN;
		uint64_t m_PostWindowStart = 0, m_BlockedUntil = 0;
		bool m_WindowActive = false;
		uint32_t m_PostCount = 0, m_PostDenied = 0;
	};

	class I2PServerTunnelHTTP : public I2PServerTunnel
	{
	public:
		I2PServerTunnelHTTP (const std::string & name, const std::string & address, uint16_t port,
			std::shared_ptr<ClientDestination> localDestination, const std::string & host, uint16_t inport = 0,
			bool gzip = true, bool i2pheaders = true, uint16_t proxyPort = 0, bool keepAlive = true);

		/// A nonzero proxy port opts into a fixed loopback proxy
		/// with the same identity. Lifecycle calls are serialized
		/// by the caller. A failed start stops both components.
		void Start () override;
		using I2PServerTunnel::Stop;
		void Stop (bool forced) override;
		uint16_t ProxyPort () const { return m_ProxyPort; }
		std::shared_ptr<HTTPGzipStats> HTTPCompression () const override { return m_Compression; }
		/// Observe the active paired identity during quiescence.
		bool HasBoundProxy () const
		{
			return m_Proxy && m_Proxy->IsRunning () && m_Proxy->GetLocalDestination () == GetLocalDestination ();
		}

		void SetHostOverride (const std::string & host);
		bool SetSpoofedHost (uint16_t port, const std::string & host, std::string & error);
		void SetRejectInproxy (bool reject);
		void SetRejectReferer (bool reject);
		bool SetRejectUserAgents (const std::string & list, std::string & error);
		void SetPostLimit (int perWindow);
		void SetPostPolicy (int total, int perPeer, int window, int peerBan, int totalBan)
		{
			m_Policy->SetPostPolicy (total, perPeer, window, peerBan, totalBan);
		}
		// Java key `keepalive.i2p`, default true. Configure before Start.
		void SetKeepAlive (bool keepAlive) { m_KeepAlive = keepAlive; }
		bool IsKeepAlive () const { return m_KeepAlive; }
		const I2PServerTunnelHTTPPolicy & GetPolicy () const { return *m_Policy; }

	protected:
		bool SupportsHTTPRejection () const override { return true; }
		std::shared_ptr<I2PTunnelConnection> CreateI2PConnection (
			std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target) override;

	private:
		std::string m_Host;
		bool m_I2PHeaders;
		bool m_KeepAlive;
		std::shared_ptr<I2PServerTunnelHTTPPolicy> m_Policy;
		const uint16_t m_ProxyPort;
		std::shared_ptr<TCPIPAcceptor> m_Proxy;
		const std::shared_ptr<HTTPGzipStats> m_Compression = std::make_shared<HTTPGzipStats> ();
	};

	class I2PServerTunnelIRC : public I2PServerTunnel
	{
	public:
		I2PServerTunnelIRC (const std::string & name, const std::string & address, uint16_t port,
			std::shared_ptr<ClientDestination> localDestination, const std::string & webircpass, uint16_t inport = 0,
			bool gzip = true);
		I2PServerTunnelIRC (const std::string & name, const std::string & address, uint16_t port,
			std::shared_ptr<ClientDestination> localDestination, IRCServerOptions options, uint16_t inport = 0,
			bool gzip = true);
		~I2PServerTunnelIRC ();

	protected:
		std::shared_ptr<I2PTunnelConnection> CreateI2PConnection (
			std::shared_ptr<i2p::stream::Stream> stream, const boost::asio::ip::tcp::endpoint & target) override;

	private:
		IRCServerOptions m_Options;
		std::array<uint8_t, 32> m_CloakKey { };
	};

	boost::asio::ip::address GetLoopbackAddressFor (const i2p::data::IdentHash & addr);
}
}

#endif

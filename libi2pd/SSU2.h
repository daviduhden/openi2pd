/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SSU2.
 *
 * Declares SSU2Server, the UDP transport manager: socket receive queue,
 * session and pending-handshake tables, bounded token, relay and
 * peer-test caches, and timers for termination, cleanup, resends and
 * introducer updates. It also owns ChaCha20-Poly1305 helpers,
 * MTU/firewall bookkeeping and the SOCKS5 UDP-associate proxy path.
 *
 */

#ifndef SSU2_H__
#define SSU2_H__

#include <atomic>
#include <chrono>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <list>
#include <map>
#include <array>
#include <functional>
#include <utility>
#include <mutex>
#include <random>
#include <string>
#include <future>
#include <memory>
#include <boost/asio/thread_pool.hpp>
#include "util.h"
#include "SSU2Session.h"
#include "SSU2OutOfSession.h"
#include "Socks5.h"
#include "DatagramTransport.h"

namespace i2p
{
namespace transport
{
	const int SSU2_TERMINATION_CHECK_TIMEOUT = 23; // in seconds
	const int SSU2_TERMINATION_CHECK_TIMEOUT_VARIANCE = 5; // in seconds
	const int SSU2_CLEANUP_INTERVAL = 72; // in seconds
	const int SSU2_RESEND_CHECK_TIMEOUT = 40; // in milliseconds
	const int SSU2_RESEND_CHECK_TIMEOUT_VARIANCE = 10; // in milliseconds
	const int SSU2_RESEND_CHECK_MORE_TIMEOUT = 4; // in milliseconds
	const int SSU2_RESEND_CHECK_MORE_TIMEOUT_VARIANCE = 9; // in milliseconds
	const size_t SSU2_MAX_RESEND_PACKETS = 128; // packets to resend at the time
	const uint64_t SSU2_SOCKET_MIN_BUFFER_SIZE = 128 * 1024;
#if defined(__OpenBSD__)
	const uint64_t SSU2_SOCKET_MAX_BUFFER_SIZE = 2 * 1024 * 1024;
#else
	const uint64_t SSU2_SOCKET_MAX_BUFFER_SIZE = 4 * 1024 * 1024;
#endif
	const size_t SSU2_MAX_NUM_INTRODUCERS = 3;
	const size_t SSU2_MIN_RECEIVED_PACKET_SIZE = 40; // 16 byte short header + 8 byte minimum payload + 16 byte MAC
	const size_t SSU2_MAX_RECEIVED_QUEUE_SIZE = 2500; // in packets
	const size_t SSU2_STOP_ACCEPTING_NEW_SESSIONS_QUEUE_SIZE = 500; // in packets
	const int SSU2_TO_INTRODUCER_SESSION_DURATION = 3600; // 1 hour
	const int SSU2_TO_INTRODUCER_SESSION_EXPIRATION = 4800; // 80 minutes
	const int SSU2_KEEP_ALIVE_INTERVAL = 15; // in seconds
	const int SSU2_KEEP_ALIVE_INTERVAL_VARIANCE = 4; // in seconds
	const int SSU2_PROXY_CONNECT_RETRY_TIMEOUT = 30; // in seconds
	// Bound on one full SOCKS5 control exchange (TCP connect, method
	// negotiation, UDP ASSOCIATE request and its reply). The proxy is an
	// untrusted peer: without a deadline a proxy that accepts the socket and
	// then stops reading or writing would leave the UDP transport disabled
	// forever. NTCP2 bounds the same exchange with its connect timer.
	const int SSU2_PROXY_HANDSHAKE_TIMEOUT = 30; // in seconds
	const int SSU2_MIN_HOLE_PUNCH_EXPIRATION = 30; // in seconds
	const int SSU2_MAX_HOLE_PUNCH_EXPIRATION = 160; // in seconds
	const size_t SSU2_MAX_NUM_PACKETS_PER_BATCH = 64;
	// Untrusted endpoints can create token cache entries before the
	// handshake authenticates them. Java keeps these caches bounded; do
	// the same so a spoofed SessionRequest/TokenRequest flood cannot grow
	// the maps until the periodic cleanup timer runs.
	const size_t SSU2_MAX_INCOMING_TOKENS = 4096;
	const size_t SSU2_MAX_OUTGOING_TOKENS = 4096;
	// Recently-connected endpoints are used for hole punching. They are
	// also populated when a session terminates, so keep that cache bounded
	// too.
	const size_t SSU2_MAX_CONNECTED_RECENTLY = 4096;
	// Peer-test nonces are also provided by the remote side (msg 1). Keep
	// the bookkeeping bounded like the Java establishment manager.
	const size_t SSU2_MAX_PEER_TESTS = 64;
	const size_t SSU2_MAX_REQUESTED_PEER_TESTS = 64;
	// A pending peer clock observation must be corroborated before it
	// expires; stale evidence must not be averaged with a later report.
	const uint64_t SSU2_TIME_OFFSET_PENDING_TIMEOUT = 10 * 60 * 1000; // milliseconds

	// SSU2 firewall keepalive policy mirrors Java ExpirePeerEvent: while a
	// family is Unknown/Firewalled, ping a fixed slice of established
	// sessions only when neither activity nor a previous firewall ping
	// occurred within the cutoff. The ping path never updates session
	// activity, so idle termination remains authoritative.
	constexpr uint64_t SSU2_FIREWALL_PING_WINDOW_MS = 30 * 1000;
	constexpr uint64_t SSU2_FIREWALL_PING_CUTOFF_MS = SSU2_FIREWALL_PING_WINDOW_MS / 2;
	constexpr unsigned SSU2_FIREWALL_KEEPALIVE_SLICES = 4;
	constexpr int SSU2_FIREWALL_KEEPALIVE_SHORT_INTERVAL_MS = 3000;
	constexpr int SSU2_FIREWALL_KEEPALIVE_LONG_INTERVAL_MS = 25 * 1000;
	constexpr int SSU2_FIREWALL_KEEPALIVE_INITIAL_DELAY_MS = 25 * 1000;
	constexpr size_t SSU2_FIREWALL_KEEPALIVE_MAX_PER_TICK = 256;
	constexpr size_t SSU2_FIREWALL_KEEPALIVE_LOW_CAPACITY_PERCENT = 33;

	/// Unknown and Firewalled need mapping keepalives; OK, Proxy, Mesh and
	/// Stan do not. Pure status mapping used by both family gates.
	constexpr bool ShouldPingSSU2Firewall (i2p::RouterStatus status) noexcept
	{
		return status == eRouterStatusUnknown || status == eRouterStatusFirewalled;
	}

	/// A family participates only when its SSU2 socket/worker port is open
	/// and its own reachability status still needs firewall detection.
	constexpr bool IsSSU2FirewallPingFamilyActive (i2p::RouterStatus status, uint16_t listenPort) noexcept
	{
		return listenPort > 0 && ShouldPingSSU2Firewall (status);
	}

	/// Four slices: one quarter of sessions per firewall loop, keyed by a
	/// stable per-session value such as the connection ID.
	constexpr bool IsSSU2FirewallPingSlice (uint64_t runCount, uint64_t sliceKey) noexcept
	{
		return ((runCount ^ sliceKey) & 3) == 0;
	}

	/// Strict cutoff: equality is still inside the recent interval, so
	/// neither ordinary activity nor a previous firewall ping may equal
	/// now - cutoff. now <= cutoff never selects (Java signed comparison).
	constexpr bool IsSSU2FirewallPingCutoffReached (uint64_t lastMs, uint64_t nowMs) noexcept
	{
		return nowMs > SSU2_FIREWALL_PING_CUTOFF_MS && lastMs < nowMs - SSU2_FIREWALL_PING_CUTOFF_MS;
	}

	/// Approximate Java haveCapacity(33): low capacity once at least 33%
	/// of the configured SSU2 session budget is occupied.
	constexpr bool IsSSU2FirewallKeepAliveLowCapacity (size_t occupied, size_t limit) noexcept
	{
		if (!limit) return true;
		return occupied >= limit * SSU2_FIREWALL_KEEPALIVE_LOW_CAPACITY_PERCENT / 100;
	}

	/// Short loops refresh mappings quickly; long loops idle otherwise.
	constexpr int GetSSU2FirewallKeepAliveIntervalMs (
		bool shouldPingFirewall, bool lowCapacity, bool floodfill) noexcept
	{
		return (shouldPingFirewall || lowCapacity || floodfill) ? SSU2_FIREWALL_KEEPALIVE_SHORT_INTERVAL_MS
																: SSU2_FIREWALL_KEEPALIVE_LONG_INTERVAL_MS;
	}

	/// Global skip while offline, proxied, route-restricted or in limited
	/// connectivity. The server supplies snapshots of those global flags.
	constexpr bool ShouldRunSSU2FirewallKeepAlive (
		bool online, bool proxy, bool restricted, bool limitedConnectivity) noexcept
	{
		return online && !proxy && !restricted && !limitedConnectivity;
	}

	/// Single-IPv4 firewall ping collapse. Enabled only for active IPv4
	/// firewall pinging outside symmetric NAT (a stale true value still
	/// disables conservatively), with a known published SSU2 v4 address
	/// whose valid v4 host and positive port exactly equal the listening
	/// port. Configuration or requested-port fallbacks are never used.
	inline bool ShouldCollapseSSU2IPv4FirewallPing (bool shouldPingFirewall, bool symmetricNat,
		const i2p::data::RouterInfo::Address * address, uint16_t listenPort) noexcept
	{
		if (!shouldPingFirewall || symmetricNat || !listenPort || !address) return false;
		if (address->transportStyle != i2p::data::RouterInfo::eTransportSSU2) return false;
		if (!address->published || address->port <= 0 || address->port != static_cast<int> (listenPort)) return false;
		return address->host.is_v4 () && !address->host.is_unspecified ();
	}

	/// Pure inputs for one session's firewall-keepalive eligibility.
	/// The server gathers these on the SSU2 service thread and rechecks
	/// live session state; the predicate touches no mutable global state.
	struct SSU2FirewallKeepAliveCandidate
	{
		uint64_t runCount = 0;
		uint64_t sliceKey = 0;
		uint64_t nowMs = 0;
		uint64_t lastActivityMs = 0;
		uint64_t lastFirewallPingMs = 0;
		uint16_t familyPort = 0;
		i2p::RouterStatus familyStatus = eRouterStatusUnknown;
		bool isV4 = false;
		bool established = false;
		bool expired = false;
		bool terminated = false;
		bool closing = false;
		bool migrating = false;
		bool retiredByBan = false;
		bool blocked = false;
		bool operatorBanned = false;
		bool runtimeBanned = false;
		bool ipBanned = false;
		bool endpointPresent = false;
		bool pingedIPv4 = false;
	};

	/// One bounded-keepalive eligibility decision. IPv6 peers remain
	/// eligible after an IPv4 ping; only IPv4 peers consume that quota.
	constexpr bool ShouldPingSSU2FirewallSession (const SSU2FirewallKeepAliveCandidate & candidate) noexcept
	{
		if (!candidate.established || candidate.expired || candidate.terminated || candidate.closing
			|| candidate.migrating || candidate.retiredByBan || candidate.blocked || candidate.operatorBanned
			|| candidate.runtimeBanned || candidate.ipBanned || !candidate.endpointPresent)
			return false;
		if (!IsSSU2FirewallPingFamilyActive (candidate.familyStatus, candidate.familyPort)) return false;
		if (candidate.isV4 && candidate.pingedIPv4) return false;
		if (!IsSSU2FirewallPingSlice (candidate.runCount, candidate.sliceKey)) return false;
		if (!IsSSU2FirewallPingCutoffReached (candidate.lastActivityMs, candidate.nowMs)) return false;
		if (!IsSSU2FirewallPingCutoffReached (candidate.lastFirewallPingMs, candidate.nowMs)) return false;
		return true;
	}

	/// UDP transport manager and socket owner for SSU2.
	///
	/// It owns the v4/v6 sockets, the session and pending-handshake maps,
	/// the token/relay/peer-test caches and the periodic termination,
	/// cleanup, resend, firewall-keepalive and introducer timers. Unless
	/// a method documents otherwise, entries in `m_Sessions` are created,
	/// mutated
	/// and removed on the SSU2 service thread only; administrative readers
	/// must use `GetSSU2Sessions()`, which posts the copy onto that
	/// thread. The receive service only parses and queues packets.
	class SSU2Server : private i2p::util::RunnableServiceWithWork
	{
		// Each successful association creates a distinct immutable endpoint.
		// Receives and queued packets retain its identity across socket reuse
		// without extending the control attempt or its executor's lifetime.
		using ProxyRelay = std::shared_ptr<const boost::asio::ip::udp::endpoint>;
		struct Packet
		{
			// A proxy read uses the extra byte to detect silent UDP truncation.
			uint8_t buf[SSU2_MAX_PACKET_SIZE + 1];
			size_t len;
			boost::asio::ip::udp::endpoint from;
			ProxyRelay relay;
		};

		class ReceiveService : public i2p::util::RunnableService
		{
		public:
			ReceiveService (const std::string & name)
				: RunnableService (name) { };
			auto & GetService () { return GetIOService (); };
			void Start () { StartIOService (); };
			void Stop () { StopIOService (); };
		};

	public:
		SSU2Server ();
		~SSU2Server ();

		/// Choose a single-run backend before Start. An installed
		/// backend excludes direct socket and proxy fallback.
		void SetNetworkTransport (std::shared_ptr<DatagramTransport> network) { m_Network = std::move (network); }
		void Start ();
		void Stop ();
		auto & GetService () { return GetIOService (); };
		void SetLocalAddress (const boost::asio::ip::address & localAddress);
		bool SetProxy (const std::string & address, uint16_t port);
		bool UsesProxy () const { return m_IsThroughProxy; };
		/// Copy capacity without reading the session registry.
		SSU2Capacity::Usage GetSessionUsage () const { return m_Capacity.GetUsage (); }
		struct CloseStats
		{
			uint64_t retained, replied, confirmed, refused, expired;
		};
		/// Independent lifetime counters. Replied counts datagrams
		/// admitted to the send path, not delivery confirmations.
		CloseStats GetCloseStats () const
		{
			return { m_Retained.load (), m_Replied.load (), m_Confirmed.load (), m_Refused.load (), m_Expired.load () };
		}
		bool IsSupported (const boost::asio::ip::address & addr) const;
		uint16_t GetPort (bool v4) const;
		bool IsForcedFirewalled (bool v4) const;
		bool IsConnectedRecently (const boost::asio::ip::udp::endpoint & ep, bool max = true);
		void AddConnectedRecently (const boost::asio::ip::udp::endpoint & ep, uint64_t ts);
		std::mt19937 & GetRng () { return m_Rng; }
		bool AEADChaCha20Poly1305Encrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
			const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len);
		bool AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
			const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len);
		void ChaCha20 (const uint8_t * msg, size_t msgLen, const uint8_t * key, const uint8_t * nonce, uint8_t * out);
		bool IsMaxNumIntroducers (bool v4) const
		{
			return (v4 ? m_Introducers.size () : m_IntroducersV6.size ()) >= SSU2_MAX_NUM_INTRODUCERS;
		}
		bool IsSyncClockFromPeers () const { return m_IsSyncClockFromPeers; };
		void AdjustTimeOffset (int64_t offset, std::shared_ptr<const i2p::data::IdentityEx> from);

		using SSU2Sessions = std::unordered_map<uint64_t, std::shared_ptr<SSU2Session>>;

		bool AddSession (std::shared_ptr<SSU2Session> session);
		// Removal is identity-checked when an owner is supplied so a losing
		// duplicate handshake cannot unregister the live session for a shared
		// connection ID or endpoint. Null owner preserves the legacy internal
		// calls that already hold the exact map entry.
		void RemoveSession (uint64_t connID, const std::shared_ptr<SSU2Session> & owner = nullptr);
		void RequestRemoveSession (uint64_t connID, const std::shared_ptr<SSU2Session> & owner = nullptr);
		void AddSessionByRouterHash (std::shared_ptr<SSU2Session> session);
		/// Service thread only. Successful admission also retires
		/// cached close authority for this connection ID.
		bool AddPendingOutgoingSession (std::shared_ptr<SSU2Session> session);
		void RemovePendingOutgoingSession (
			const boost::asio::ip::udp::endpoint & ep, const std::shared_ptr<SSU2Session> & owner = nullptr);
		std::shared_ptr<SSU2Session> FindSession (const i2p::data::IdentHash & ident);
		std::shared_ptr<SSU2Session> FindPendingOutgoingSession (const boost::asio::ip::udp::endpoint & ep) const;
		std::shared_ptr<SSU2Session> GetRandomPeerTestSession (
			i2p::data::RouterInfo::CompatibleTransports remoteTransports, const i2p::data::IdentHash & excluded);

		bool AddRelay (uint32_t tag, const std::shared_ptr<SSU2Session> & relay);
		void RemoveRelay (uint32_t tag, const std::shared_ptr<SSU2Session> & owner);
		std::shared_ptr<SSU2Session> FindRelaySession (uint32_t tag);

		/// Service thread only. Bind Alice's request to the selected
		/// Charlie. Only that session may consume the pending nonce.
		SSU2PeerTestAdmission AddPeerTest (uint32_t nonce, const std::shared_ptr<SSU2Session> & alice,
			const std::shared_ptr<SSU2Session> & charlie, uint64_t ts);
		std::shared_ptr<SSU2Session> GetPeerTest (uint32_t nonce, const SSU2Session & charlie);
		// Per-source PeerTest msg 1/2 rate limit (IPv4 /32, IPv6 /64; 12 per
		// 10 minutes like Java). Bounded map; expired entries are evicted on
		// insertion.
		bool AllowPeerTestMessage (const boost::asio::ip::address & source, uint64_t now);
		// Admission for out-of-session PeerTest pseudo-sessions, counted from
		// m_Sessions. Alice's test start and Charlie's msg 2 handler must
		// check it before creating a session. Service thread only.
		size_t GetNumPeerTestSessions () const;
		bool IsPeerTestSessionAdmissionAllowed () const;
		// Charlie-side RelayIntro anti-amplification: one HolePunch per
		// target within a five-second window and a bounded number of targets.
		bool AllowRelayHolePunch (const boost::asio::ip::udp::endpoint & ep);

		/// Service thread only. Match msg 4 on the original Bob
		/// session before releasing Alice's test to the handler.
		bool AddRequestedPeerTest (uint32_t nonce, const std::shared_ptr<SSU2PeerTestSession> & session,
			const std::shared_ptr<SSU2Session> & bob, uint64_t ts);
		std::shared_ptr<SSU2PeerTestSession> GetRequestedPeerTest (uint32_t nonce, const SSU2Session & bob);

		/// Borrow buffers until return. True indicates a direct
		/// write or admission to the bounded worker queue.
		bool Send (const uint8_t * header, size_t headerLen, const uint8_t * payload, size_t payloadLen,
			const boost::asio::ip::udp::endpoint & to);
		/// Borrow buffers until return. True indicates a direct
		/// write or admission to the bounded worker queue.
		bool Send (const uint8_t * header, size_t headerLen, const uint8_t * headerX, size_t headerXLen,
			const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to);

		bool CreateSession (std::shared_ptr<const i2p::data::RouterInfo> router,
			std::shared_ptr<const i2p::data::RouterInfo::Address> address, bool peerTest = false);
		bool StartPeerTest (std::shared_ptr<const i2p::data::RouterInfo> router, bool v4);

		void UpdateOutgoingToken (const boost::asio::ip::udp::endpoint & ep, uint64_t token, uint32_t exp);
		uint64_t FindOutgoingToken (const boost::asio::ip::udp::endpoint & ep);
		/// Return a cached/fresh token, or zero if randomness fails.
		/// Failure never inserts a token or evicts a valid cache entry.
		uint64_t GetIncomingToken (const boost::asio::ip::udp::endpoint & ep);
		void RemoveIncomingToken (const boost::asio::ip::udp::endpoint & ep);
		/// Replace the token and expiry, or return {0, 0} on RNG failure.
		/// Failure leaves any cached token unchanged.
		std::pair<uint64_t, uint32_t> NewIncomingToken (const boost::asio::ip::udp::endpoint & ep);

		void RescheduleIntroducersUpdateTimer ();
		void RescheduleIntroducersUpdateTimerV6 ();

		i2p::util::MemoryPool<SSU2SentPacket> & GetSentPacketsPool () { return m_SentPacketsPool; };
		i2p::util::MemoryPool<SSU2IncompleteMessage> & GetIncompleteMessagesPool ()
		{
			return m_IncompleteMessagesPool;
		};
		i2p::util::MemoryPool<SSU2IncompleteMessage::Fragment> & GetFragmentsPool () { return m_FragmentsPool; };

		void SetVersion (int version);
		int GetVersion () const { return m_Version; }

	private:
		boost::asio::ip::udp::socket & OpenSocket (const boost::asio::ip::udp::endpoint & localEndpoint);
		void CloseSocket (boost::asio::ip::udp::socket & socket);
		boost::asio::ip::udp::socket & ProxySocket (const ProxyRelay & relay);
		bool OpenProxySocket (const ProxyRelay & relay);
		void CloseProxySocket ();
		bool IsCurrentProxyRelay (const ProxyRelay & relay) const;
		void Receive (boost::asio::ip::udp::socket & socket, const ProxyRelay & relay = { });
		// Own receive storage until completion hands it back to the pool.
		// Undelivered handlers may die after the server and executor;
		// their default deleter must not borrow either owner.
		struct ReceiveHandler
		{
			using PacketOwner = std::unique_ptr<Packet>;
			SSU2Server * owner;
			PacketOwner packet;
			boost::asio::ip::udp::socket * socket;
			void operator() (const boost::system::error_code & error, size_t size);
		};
		ReceiveHandler MakeReceiveHandler (boost::asio::ip::udp::socket & socket);
		void HandleReceivedFrom (const boost::system::error_code & ecode, size_t bytes_transferred,
			ReceiveHandler::PacketOwner packet, boost::asio::ip::udp::socket & socket);
		// Pending nodes own their packets until no-throw queue splicing.
		// Destruction during unwind never borrows a pool or executor.
		struct ReceiveBatch
		{
			std::list<Packet *> packets;
			ReceiveBatch () = default;
			~ReceiveBatch ()
			{
				for (auto * packet : packets) delete packet;
			}
			ReceiveBatch (const ReceiveBatch &) = delete;
			ReceiveBatch & operator= (const ReceiveBatch &) = delete;
		};
		enum class ReceiveCheckpoint
		{
			BatchNode,
			QueueWake
		};
		void (*m_ReceiveCheckpointForTesting) (ReceiveCheckpoint) = nullptr;
		void AppendReceivedPacket (ReceiveBatch & batch, ReceiveHandler::PacketOwner & packet);
		void HandleReceivedPackets (std::list<Packet *> && packets);
		void ProcessNextPacket (uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & senderEndpoint);
		void InsertToReceivedPacketsQueue (ReceiveHandler::PacketOwner packet);
		void InsertToReceivedPacketsQueue (ReceiveBatch & batch);
		void HandleReceivedPacketsQueue ();

		// All waits and their cancellation run on the SSU2 service thread.
		// A successful completion can already be queued when cancel runs,
		// and the same io_context can dispatch it after a restart.
		using TimerTarget = std::reference_wrapper<SSU2Server>;
		std::shared_ptr<TimerTarget> m_TimerRun;
		template <typename Handler, typename... Args> auto BindRunTimer (Handler handler, Args... args)
		{
			const std::weak_ptr<TimerTarget> target = m_TimerRun;
			return [target, handler, args...] (const boost::system::error_code & ec)
			{
				const auto run = target.lock ();
				if (run && ec != boost::asio::error::operation_aborted)
					std::invoke (handler, run->get (), ec, args...);
			};
		}
		void StartTimers (bool v4, bool v6);
		void StopTimers ();
		void ScheduleTermination ();
		void HandleTerminationTimer (const boost::system::error_code & ecode);

		void ScheduleCleanup ();
		void HandleCleanupTimer (const boost::system::error_code & ecode);

		void ScheduleResend (bool more);
		void HandleResendTimer (const boost::system::error_code & ecode);

		// Service-thread firewall keepalive. The handler rescans a bounded
		// snapshot with a rotating cursor and never terminates sessions or
		// expires inbound messages.
		void ScheduleFirewallKeepAlive (int delayMs);
		void HandleFirewallKeepAliveTimer (const boost::system::error_code & ecode);

		static bool QueuePeerTest (
			const std::shared_ptr<SSU2Session> & session, const i2p::data::IdentHash & peer, bool v4);
		static bool QueueIntroduction (const std::shared_ptr<SSU2Session> & via,
			const std::shared_ptr<SSU2Session> & target, const i2p::data::RouterInfo::Introducer & introducer);
		// Count of non-established inbound handshakes in m_Sessions. Service
		// thread only.
		size_t GetNumInboundHandshakeSessions () const;
		bool IsInboundAdmissionAllowed () const;
		// Answer a rejected handshake with a Retry carrying
		// eSSU2TerminationReasonConnectionLimits (19) instead of creating
		// unbounded session state. Packets without a handshake context are
		// dropped; the temporary session is never inserted into m_Sessions.
		void RejectInboundHandshake (
			uint64_t connID, uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & senderEndpoint);
		void QueueConnect (std::shared_ptr<SSU2Session> session, bool direct);
		void ConnectThroughIntroducer (std::shared_ptr<SSU2Session> session);
		std::vector<std::shared_ptr<SSU2Session>> FindIntroducers (
			int maxNumIntroducers, bool v4, const std::unordered_set<i2p::data::IdentHash> & excluded);
		void UpdateIntroducers (bool v4);
		void ScheduleIntroducersUpdateTimer ();
		void HandleIntroducersUpdateTimer (const boost::system::error_code & ecode, bool v4);
		void ScheduleIntroducersUpdateTimerV6 ();

		void EvictIncomingToken (uint64_t now);
		void EvictOutgoingToken (uint64_t now);

		bool SendThroughProxy (const uint8_t * header, size_t headerLen, const uint8_t * headerX, size_t headerXLen,
			const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to);
		struct ProxyDatagram
		{
			boost::asio::ip::udp::endpoint source;
			std::span<uint8_t> payload;
		};
		std::optional<ProxyDatagram> DecodeProxyDatagram (Packet & packet) const;
		struct ProxyAttempt
		{
			explicit ProxyAttempt (boost::asio::io_context & service)
				: socket (std::make_unique<boost::asio::ip::tcp::socket> (service))
				, deadline (std::make_unique<boost::asio::steady_timer> (service))
				, retry (std::make_unique<boost::asio::steady_timer> (service))
			{
			}

			std::unique_ptr<boost::asio::ip::tcp::socket> socket;
			std::unique_ptr<boost::asio::steady_timer> deadline, retry;
			std::array<uint8_t, SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE> handshake { };
			std::array<uint8_t, 1> drain { };
			bool retrying = false;
			bool handshakeComplete = false;
		};
		// One queue per server generation. The job quota includes
		// posted replies that have not yet reached the service.
		struct SigningRun
		{
			std::atomic<bool> live { true };
			std::atomic<unsigned> pending { 0 };
		};
		std::mutex m_SigningMutex;
		std::shared_ptr<SigningRun> m_SigningRun;
		std::unique_ptr<boost::asio::thread_pool> m_SigningPool;
		void StopSigning ();
		bool QueueSignature (
			i2p::data::SSU2SignatureInput input, std::function<void (std::span<const uint8_t>)> complete);

		struct ProxyAuthority
		{
			std::mutex mutex;
			SSU2Server * owner = nullptr;
			std::shared_ptr<ProxyAttempt> current;
		};
		// The unique server owner revokes this gate before proxy
		// teardown. Callbacks borrow owner only while admitted under
		// its mutex. Stop must not be called synchronously from an
		// admitted proxy callback.
		template <typename Action>
		auto MakeProxyHandler (const std::shared_ptr<ProxyAttempt> & attempt, Action action, bool retry = false)
		{
			return [authority = std::weak_ptr<ProxyAuthority> (m_ProxyAuthority), attempt, action = std::move (action),
					   retry] (auto &&... args) mutable
			{
				auto state = authority.lock ();
				if (!state) return;
				std::lock_guard admission (state->mutex);
				if (!state->owner || state->current != attempt || attempt->retrying != retry) return;
				std::invoke (action, *state->owner, attempt, std::forward<decltype (args)> (args)...);
			};
		}
		using ProxyCompletion = std::function<void (
			SSU2Server &, const std::shared_ptr<ProxyAttempt> &, const boost::system::error_code &, size_t)>;
		void TransferProxyBytes (const std::shared_ptr<ProxyAttempt> & attempt, size_t size, size_t offset, bool write,
			ProxyCompletion completion);
		void RevokeProxyAuthority ();
		void RetireProxyAttempt (const std::shared_ptr<ProxyAttempt> & attempt);
		void ConnectToProxy ();
		void ConnectToProxyLocked ();
		void ReconnectToProxy (const std::shared_ptr<ProxyAttempt> & attempt);
		void HandshakeWithProxy (const std::shared_ptr<ProxyAttempt> & attempt);
		void ReadHandshakeWithProxyReply (const std::shared_ptr<ProxyAttempt> & attempt);
		void HandleProxyMethodReply (
			const std::shared_ptr<ProxyAttempt> & attempt, const boost::system::error_code & error);
		void SendUDPAssociateRequest (const std::shared_ptr<ProxyAttempt> & attempt);
		void ReadUDPAssociateReply (const std::shared_ptr<ProxyAttempt> & attempt);
		void ReadUDPAssociateEndpoint (const std::shared_ptr<ProxyAttempt> & attempt, size_t size);
		void ReadUDPAssociateSocket (const std::shared_ptr<ProxyAttempt> & attempt);
		void ScheduleProxyHandshakeDeadline (const std::shared_ptr<ProxyAttempt> & attempt);
		void CancelProxyHandshakeDeadline (const std::shared_ptr<ProxyAttempt> & attempt);
		friend class SSU2Session;
		friend struct SSU2CloseTestAccess;
		friend struct SSU2PeerTestTestAccess;
		// SSU2 service only. No session, message or pool ownership.
		// After handoff only this entry can use the next nonce.
		struct Closing
		{
			Closing () = default;
			Closing (const Closing &) = delete;
			Closing & operator= (const Closing &) = delete;
			~Closing ();
			boost::asio::ip::udp::endpoint endpoint;
			i2p::data::IdentHash peer;
			uint64_t destination = 0, created = 0, lastReply = 0;
			uint32_t next = 0, highest = 0;
			uint8_t send[64] { }, receive[64] { }, intro[32] { };
			uint8_t reason = 0, remaining = 3;
		};
		static constexpr size_t MaxClosing = 256;
		static constexpr uint64_t CloseLifetimeMs = 120000;
		void RememberClose (const SSU2Session & session, uint64_t now);
		void ExpireClosed (uint64_t now);
		bool HandleClosed (
			uint64_t id, const uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & sender, uint64_t now);
		bool SendGranted (const uint8_t * header, size_t headerLen, const uint8_t * payload, size_t payloadLen,
			const boost::asio::ip::udp::endpoint & to);
		friend struct SSU2ProxyTestAccess;
		friend struct SSU2SocketTestAccess;
		friend struct SSU2ReceiveTestAccess;

	private:
		// Pooled owners retain shared free-list state, so deferred releases
		// remain valid after server destruction. Declare pools before the
		// services whose callbacks use them during shutdown.
		i2p::util::MemoryPoolMt<Packet> m_PacketsPool;
		i2p::util::MemoryPool<SSU2SentPacket> m_SentPacketsPool;
		i2p::util::MemoryPool<SSU2IncompleteMessage> m_IncompleteMessagesPool;
		i2p::util::MemoryPool<SSU2IncompleteMessage::Fragment> m_FragmentsPool;
		ReceiveService m_ReceiveService;
		// Socket object operations share one admission lock across both
		// services, including async initiation, reopen and synchronous send.
		// Completion handlers never retain it. Proxy authority may precede
		// this lock; socket operations never acquire proxy authority.
		bool QueueDatagram (const uint8_t * header, size_t headerLen, const uint8_t * extension, size_t extensionLen,
			const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to);
		std::shared_ptr<DatagramTransport> m_Network;
		mutable std::mutex m_SocketMutex;
		boost::asio::ip::udp::socket m_SocketV4, m_SocketV6;
		boost::asio::ip::address m_AddressV4, m_AddressV6;
		SSU2Capacity m_Capacity;
		std::atomic<uint64_t> m_DialGeneration { 0 };
		bool m_ByteWindow = false;
		SSU2Sessions m_Sessions;
		// During introducer lookup and signing the target has neither
		// a negotiated connection ID nor a usable remote endpoint.
		std::unordered_set<std::shared_ptr<SSU2Session>> m_WaitingForIntroduction;
		std::unordered_map<uint64_t, Closing> m_Closing;
		std::atomic<uint64_t> m_Retained { 0 }, m_Replied { 0 }, m_Confirmed { 0 }, m_Refused { 0 }, m_Expired { 0 };
		uint64_t m_LastCloseSweep = 0;
		std::unordered_map<i2p::data::IdentHash, std::weak_ptr<SSU2Session>> m_SessionsByRouterHash;
		mutable std::mutex m_SessionsByRouterHashMutex;
		std::map<boost::asio::ip::udp::endpoint, std::shared_ptr<SSU2Session>> m_PendingOutgoingSessions;
		mutable std::mutex m_PendingOutgoingSessionsMutex;
		std::map<boost::asio::ip::udp::endpoint, std::pair<uint64_t, uint32_t>> m_IncomingTokens,
			m_OutgoingTokens; // remote endpoint -> (token, expires in seconds)
		std::unordered_map<uint32_t, std::weak_ptr<SSU2Session>> m_Relays; // we are introducer, relay tag -> session
		template <typename Target> struct PendingPeerTest
		{
			std::weak_ptr<Target> target;
			std::weak_ptr<SSU2Session> responder;
			uint64_t created;
			bool Expired (uint64_t now) const
			{
				return now < created || now - created > SSU2_PEER_TEST_EXPIRATION_TIMEOUT
					|| target.expired () || responder.expired ();
			}
		};
		std::unordered_map<uint32_t, PendingPeerTest<SSU2Session>> m_PeerTests;
		std::list<std::pair<i2p::data::IdentHash, uint32_t>> m_Introducers,
			m_IntroducersV6; // introducers we are connected to
		boost::asio::steady_timer m_TerminationTimer, m_CleanupTimer, m_ResendTimer, m_IntroducersUpdateTimer,
			m_IntroducersUpdateTimerV6, m_FirewallKeepAliveTimer;
		// Service-thread only firewall loop state; cleared after Stop().
		uint64_t m_FirewallKeepAliveRunCount = 0;
		size_t m_FirewallKeepAliveCursor = 0;
		std::shared_ptr<SSU2Session> m_LastSession;
		bool m_IsPublished; // if we maintain introducers
		bool m_IsSyncClockFromPeers;
		int64_t m_PendingTimeOffset; // during peer test
		std::shared_ptr<const i2p::data::IdentityEx> m_PendingTimeOffsetFrom;
		uint64_t m_PendingTimeOffsetAt = 0; // monotonic milliseconds
		std::mt19937 m_Rng;
		std::map<boost::asio::ip::udp::endpoint, uint64_t>
			m_ConnectedRecently; // endpoint -> last activity time in seconds
		mutable std::mutex m_ConnectedRecentlyMutex;
		std::map<boost::asio::ip::udp::endpoint, uint64_t>
			m_RecentHolePunches; // endpoint -> last HolePunch time in seconds
		mutable std::mutex m_RecentHolePunchesMutex;
		// Per-source PeerTest msg 1/2 limiter keyed by IPv4 /32 or IPv6 /64.
		// std::map keeps this independent of std::hash specialisations for
		// boost::asio::ip::address; the table is capped at
		// SSU2_MAX_PEER_TEST_RATE_ENTRIES so a linear/logarithmic lookup is
		// irrelevant.
		std::map<boost::asio::ip::address, SSU2PeerTestRateState> m_PeerTestRate;
		mutable std::mutex m_PeerTestRateMutex;
		std::unordered_map<uint32_t, PendingPeerTest<SSU2PeerTestSession>> m_RequestedPeerTests;
		std::list<Packet *> m_ReceivedPacketsQueue;
		mutable std::mutex m_ReceivedPacketsQueueMutex;
		i2p::crypto::AEADChaCha20Poly1305Encryptor m_Encryptor;
		i2p::crypto::AEADChaCha20Poly1305Decryptor m_Decryptor;
		i2p::crypto::ChaCha20Context m_ChaCha20;
		int m_Version;

		// proxy
		bool m_IsThroughProxy;
		// m_SocketMutex protects publication, withdrawal and use of the
		// relay and corresponding UDP socket as a single association.
		std::unique_ptr<boost::asio::ip::tcp::endpoint> m_ProxyEndpoint;
		ProxyRelay m_ProxyRelayEndpoint;
		std::shared_ptr<ProxyAuthority> m_ProxyAuthority;
		// Retained operations must release before their slots can be
		// reused. Fail closed rather than accumulating unlimited
		// stopped attempts.
		std::array<std::weak_ptr<ProxyAttempt>, 64> m_ProxyAttempts;

	public:
		// for HTTP/I2PControl Safe form: the caller owns the returned copy
		// and does not need to keep a reference alive until the future
		// completes.
		std::future<SSU2Sessions> GetSSU2Sessions ()
		{
			return boost::asio::post (GetService (), boost::asio::use_future ([this] () { return m_Sessions; }));
		};

		// Legacy reference form. The caller must keep `sessions` alive until
		// the future is waited on; prefer the no-argument overload above.
		std::future<void> GetSSU2Sessions (SSU2Sessions & sessions)
		{
			return boost::asio::post (
				GetService (), boost::asio::use_future ([this, &sessions] () { sessions = m_Sessions; }));
		};
	};
}
}

#endif

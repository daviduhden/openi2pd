/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: UDPTunnel.
 *
 * Declares UDP session state shared by both tunnel directions,
 * including unacknowledged-datagram tracking, window and send-rate
 * limits, and the session statistics exposed to callers.
 *
 */

#ifndef UDPTUNNEL_H__
#define UDPTUNNEL_H__

#include <inttypes.h>
#include <atomic>
#include <chrono>
#include "I2PService.h"
#include <array>
#include <span>
#include <cstddef>
#include <utility>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <memory>
#include <thread>
#include <vector>
#include <list>
#include <unordered_map>
#include <mutex>
#include <condition_variable>
#include <boost/asio.hpp>
#include "util.h"
#include "Identity.h"
#include "Destination.h"
#include "Datagram.h"
#include "AddressBook.h"

namespace i2p
{
namespace client
{
	/// Serialized by its tunnel. Only verified protocol 17 senders
	/// may supply control messages. Java swaps the two control ports
	/// for the raw payload reply.
	class StreamrSubscriptions
	{
	public:
		/// A lower producer limit never raises the fanout ceiling.
		explicit StreamrSubscriptions (size_t limit = 0)
			: m_Limit (limit && limit < 10 ? limit : 10)
		{
		}
		using Clock = std::chrono::steady_clock;
		struct Peer
		{
			i2p::data::IdentHash identity;
			uint16_t port;
			Clock::time_point expires;
			std::shared_ptr<std::atomic<bool>> canceled = std::make_shared<std::atomic<bool>> (false);
		};
		/// Process one signed subscribe (0) or unsubscribe (1) byte.
		bool Apply (
			const i2p::data::IdentHash & peer, uint16_t port, std::span<const uint8_t> data, Clock::time_point now);
		/// Borrow live entries through the next mutation only.
		std::span<const Peer> Live (Clock::time_point now);
		/// Revoke all pending deliveries before closing the producer.
		void Retire ();
		/// Charge all intended copies against the same one-second
		/// payload and packet quotas, or refuse the entire fanout.
		bool Charge (size_t bytes, size_t copies, Clock::time_point now);

	private:
		std::vector<Peer> m_Peers;
		size_t m_Limit;
		Clock::time_point m_Window { };
		size_t m_Bytes = 0, m_Copies = 0;
	};

	/// Delay after a streamr subscribe request. The initial request is
	/// sent immediately; the next five requests retry every two seconds
	/// and later requests use the ten-second cadence (Java Pinger).
	inline std::chrono::seconds StreamrSubscribeDelay (size_t sentRequests) noexcept
	{
		return sentRequests <= 5 ? std::chrono::seconds (2) : std::chrono::seconds (10);
	}

	/// A producer accepts UDP from one loopback source port. A
	/// consumer sends raw, unauthenticated payloads to one fixed
	/// loopback endpoint. Each start owns a new callback generation.
	class StreamrTunnel final : public I2PService
	{
	public:
		using Endpoint = boost::asio::ip::udp::endpoint;
		StreamrTunnel (std::shared_ptr<ClientDestination> local, std::string name, Endpoint endpoint,
			uint16_t sourcePort, uint16_t servicePort, std::optional<i2p::data::IdentHash> remote);
		~StreamrTunnel () override;
		void Start () override;
		void Stop () override;
		bool IsProducer () const { return !m_Remote; }
		size_t Subscribers () const;
		const Endpoint & LocalEndpoint () const { return m_Endpoint; }
		const char * GetName () const override { return m_Name.c_str (); }

	private:
		struct Run;
		const std::string m_Name;
		const Endpoint m_Endpoint;
		const uint16_t m_SourcePort, m_ServicePort;
		const std::optional<i2p::data::IdentHash> m_Remote;
		mutable std::mutex m_Lifecycle;
		std::shared_ptr<Run> m_Run;
	};

	/// Revocable authority for one tunnel's periodic timer generation.
	/// Lifecycle operations are serialized by the owning service (or run
	/// while quiescent). Callbacks acquire mutex before owner work; Stop
	/// requests retirement first and drains that admission before teardown.
	struct UDPPeriodicAdmission
	{
		std::atomic<bool> stopRequested { false };
		// Registration can expose callbacks before startup succeeds.
		// Open both receivers together after the last fallible step.
		std::atomic<bool> ready { false };
		std::mutex mutex;
		std::array<std::shared_ptr<const uint8_t>, 2> waits;
		boost::system::error_code cancellationError;
	};

	enum class UDPPeriodicSlot : size_t
	{
		Stats,
		Maintenance
	};
	using UDPPeriodicHandler = std::function<void (const boost::system::error_code &)>;

	/// Construct with non-null admission held and a valid slot/action.
	/// Weak owner retention avoids an
	/// executor/owner cycle; per-wait identity rejects queued old success.
	/// An admitted action must not synchronously call Start or Stop.
	template <typename Owner>
	UDPPeriodicHandler MakeUDPPeriodicHandlerLocked (const std::shared_ptr<UDPPeriodicAdmission> & admission,
		std::weak_ptr<Owner> owner, UDPPeriodicSlot slot,
		std::function<void (Owner &, const boost::system::error_code &)> action)
	{
		const auto index = static_cast<size_t> (slot);
		auto wait = std::make_shared<const uint8_t> (0);
		std::weak_ptr<UDPPeriodicAdmission> weakAdmission = admission;
		UDPPeriodicHandler handler
			= [weakAdmission, owner, index, wait, action = std::move (action)] (const boost::system::error_code & error)
		{
			// Retain the owner before taking its gate, so a final owner
			// destructor can run only after the admission lock is released.
			auto retained = owner.lock ();
			if (!retained) return;
			auto state = weakAdmission.lock ();
			if (!state) return;
			std::lock_guard lock (state->mutex);
			if (state->stopRequested.load () || state->waits[index] != wait) return;
			state->waits[index].reset ();
			if (!state->ready.load ()) return;
			if (!error) action (*retained, error);
		};
		admission->waits[index] = std::move (wait);
		return handler;
	}

	/// Check elapsed keepalive time without adding to a timestamp.
	/// Widen seconds before conversion. Zero disables keepalives.
	inline constexpr bool UDPKeepAliveDue (uint64_t nowMs, uint64_t lastMs, uint32_t intervalSeconds)
	{
		return intervalSeconds && nowMs >= lastMs && nowMs - lastMs >= static_cast<uint64_t> (intervalSeconds) * 1000;
	}

	/* 2 minute timeout for udp sessions */
	const uint64_t I2P_UDP_SESSION_TIMEOUT = 1000 * 60 * 2;
	const int I2P_UDP_SESSION_CLEANUP_INTERVAL = 17; // in seconds
	const uint64_t I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL = 100; // in milliseconds
	const uint64_t I2P_UDP_MAX_UNACKED_DATAGRAM_TIME = 8000; // in milliseconds
	const uint64_t I2P_UDP_MIN_ACK_TIMEOUT = 500; // in milliseconds
	// rfc 6298 rto estimator, as denominators: srtt alpha = 1/8, rttvar
	// beta = 1/4
	const uint64_t I2P_UDP_RTT_ALPHA = 8;
	const uint64_t I2P_UDP_RTT_VAR_BETA = 4;
	const uint64_t I2P_UDP_RTO_K = 4; // rto = srtt + k*rttvar
	const uint64_t I2P_UDP_MIN_WINDOW_PROBE_INTERVAL = 50; // in milliseconds
	const uint64_t I2P_UDP_FIRST_PACKET_RESEND_INTERVAL = 1000; // in milliseconds
	const size_t I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS = 500;
	const size_t I2P_UDP_DEFAULT_MAX_NUM_UNACKED_DATAGRAMS = 1000;
	const size_t I2P_UDP_MAX_NUM_UNACKED_DATAGRAMS = 8192;
	const size_t I2P_UDP_WINDOW_GAIN = 2; // in bandwidth-delay products
	const uint64_t I2P_UDP_MIN_RTT_EXPIRATION_TIMEOUT = 15000; // in milliseconds
	const uint64_t I2P_UDP_SEND_RATE_INTERVAL = 200; // in milliseconds
	const uint64_t I2P_UDP_SEND_RATE_EXPIRATION_TIMEOUT = 5000; // in milliseconds
	const uint32_t I2P_UDP_MAX_NUM_ACK_TIMEOUTS = 3; // in a row, before routing path gets reset
	const uint64_t I2P_UDP_PEER_PATH_RESET_TIMEOUT = 4 * I2P_UDP_MAX_UNACKED_DATAGRAM_TIME; // silence, in milliseconds

	/* max size for i2p udp */
	const size_t I2P_UDP_MAX_MTU = 64 * 1024;
	// Local socket capacity, independent of datagram size. OpenBSD's
	// default kernel socket-buffer ceiling is 2 MiB; larger requests
	// fail rather than being silently clamped as on some platforms.
#if defined(__OpenBSD__)
	const size_t I2P_UDP_SOCKET_BUFFER_SIZE = 2 * 1024 * 1024;
#else
	const size_t I2P_UDP_SOCKET_BUFFER_SIZE = 4 * 1024 * 1024;
#endif

	// Each connection is bound to the full identity and both ports.
	// An ACK or timeout on one pair cannot release a different pair.
	//
	// Number admitted packets from 1, skipping zero at wrap. Retain
	// requests in send order so a cumulative ACK can cover a wrap.
	// RTT samples feed an RFC 6298 style estimator. Every timestamp
	// below uses monotonic milliseconds on the owning service thread.
	//
	// Socket handlers retain their connection while queued. ACK waits use
	// weak ownership to avoid destination retention by an undrained loop.
	struct UDPConnection : public std::enable_shared_from_this<UDPConnection>
	{
		std::shared_ptr<i2p::datagram::DatagramDestination> m_Destination;
		const uint16_t LocalPort, RemotePort;
		uint64_t m_LastRepliableDatagramTime; // milliseconds
		i2p::data::IdentHash Identity;
		bool isIdentity = false;
		std::shared_ptr<const i2p::data::LeaseSet> m_BlindedPeer;
		uint32_t m_NextSendPacketNum = 1, m_LastReceivedPacketNum = 0;
		std::list<std::pair<uint32_t, uint64_t>> m_UnackedDatagrams;
		uint64_t m_RTT = 0, m_RTTVar = 0; // milliseconds, smoothed
		uint64_t m_MinRTT = 0, m_MinRTTCandidate = 0, m_MinRTTUpdateTime = 0; // path delay, without queueing
		uint64_t m_LastReceivedTime = 0; // silence starts at first send
		uint64_t m_SendRateUpdateTime = 0, m_SendRateMaxTime = 0; // milliseconds
		uint32_t m_NumSentSinceRateUpdate = 0, m_SendRate = 0; // datagrams per second
		size_t m_MaxWindow = I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;

		boost::asio::steady_timer m_AckTimer;
		std::atomic<uint32_t> m_AckTimerSeqn { 0 };
		bool m_IsSendingAllowed = true;
		bool m_IsFirstPacket = true;
		uint32_t m_NumAckTimeoutsInRow = 0;
		uint64_t m_LastWindowProbeTime = 0; // milliseconds
		uint32_t m_NumWindowDrops = 0, m_NumAckTimeouts = 0;

		/** Construct service-bound state; ACK waits require shared ownership.
		 * The owning service serializes other connection state transitions.
		 */
		UDPConnection (boost::asio::io_context & service,
			std::shared_ptr<i2p::datagram::DatagramDestination> destination, uint16_t localPort = 0,
			uint16_t remotePort = 0)
			: m_Destination (std::move (destination))
			, LocalPort (localPort)
			, RemotePort (remotePort)
			, m_LastRepliableDatagramTime (0)
			, m_AckTimer (service) { };
		void SetIdentity (const i2p::data::IdentHash & ident)
		{
			Identity = ident;
			isIdentity = true;
		};
		void SetMaxWindow (size_t w) { m_MaxWindow = w; };

		virtual ~UDPConnection () { Stop (); };
		virtual void Start ();
		virtual void Stop ();

		/// Release requests through a matching packet or probe. Reject
		/// unknown, expired and out-of-window acknowledgments.
		void Acked (uint32_t seqn);
		/// Queue a payload for this port pair on the service thread.
		/// True means local admission, without a delivery guarantee.
		/// Client bursts use signed requests for version 1 and
		/// await the first ACK for version 3. The caller flushes the
		/// batch. An idle keepalive never starts an ACK exchange.
		bool SendPacket (const std::shared_ptr<i2p::datagram::DatagramSession> & session,
			std::span<const uint8_t> payload, i2p::datagram::DatagramVersion version, uint64_t now,
			bool fromClient, bool keepAlive = false);
		/// Process optional control fields only after authenticating
		/// the sender and checking the port pair. Borrows options.
		void ReceiveControl (const i2p::util::Mapping * options, i2p::datagram::DatagramVersion version);
		/// Arm one wait for @a seqn, or zero for a probe. Back off
		/// from the first-packet interval until RTT samples arrive.
		/// On timeout probe only if real data is still outstanding.
		/// Reset routing after repeated timeouts and peer silence.
		/// Stop drains admitted actions and revokes queued success.
		void ScheduleAckTimer (uint32_t seqn);
		/// Revoke an ACK wait before resetting connection state.
		void CancelAckTimer ();
		/** Return the most recent cancellation failure, initially empty.
		 * Retained across restart. Takes ACK admission; do not call from
		 * the timeout action, which already owns that gate.
		 */
		boost::system::error_code GetAckCancellationError () const;

		void UpdateRTT (uint64_t rtt, uint64_t ts);
		void UpdateSendRate (uint32_t numDatagrams, uint64_t ts);
		/// Current retransmission timeout in milliseconds, derived from the
		/// smoothed RTT and its variance and clamped to the documented
		/// bounds.
		uint64_t GetRTO () const;
		/// Deadline for a window probe: never shorter than one RTT, so a
		/// probe cannot outrun the ack it is waiting for.
		uint64_t GetWindowProbeInterval () const;
		size_t GetMaxNumUnackedDatagrams () const;
		bool IsWindowFull () const;
		/// Drop expired requests in send order and revoke the timer
		/// when no data remains.
		void ExpireUnackedDatagrams (uint64_t ts);
		/// Discard ACK authority when this route changes framing.
		void ResetWindow ();

		/// Request a current send session. Missing identity, a stopped
		/// destination or capacity pressure can leave this null.
		/// A status query must use FindSession to avoid creating state.
		std::shared_ptr<i2p::datagram::DatagramSession> GetDatagramSession ();

	protected:
		using AckHandler = std::function<void (const boost::system::error_code &)>;
		struct AckAdmission
		{
			std::mutex mutex;
			std::atomic<bool> stopRequested { false };
			bool stopped = false;
			boost::system::error_code cancellationError;
			std::shared_ptr<const uint8_t> wait;
		};
		// This leaf gate covers ACK action publication, not all UDP state.
		// Service-thread state transitions remain serialized by the owner.
		// Session registry locks precede this gate, never the reverse.
		// Never call lifecycle methods synchronously from the action.
		std::shared_ptr<AckAdmission> m_AckAdmission = std::make_shared<AckAdmission> ();
		/// Build a revocable completion while the ACK admission gate is held.
		AckHandler MakeAckHandlerLocked ();
		/// Run the timeout strategy under ACK admission with a live owner.
		virtual void HandleAckTimeout ();

	private:
		friend struct UDPPeriodicTestAccess;
		void AdvanceSequence ();
		void ResetWindowLocked ();
		void PopRequestLocked ();
		void RevokeProbeLocked () noexcept;
		void ExpireUnackedDatagramsLocked (uint64_t now);
		void ProbeLocked (uint64_t now);
		void ScheduleAckTimerLocked (uint32_t seqn);
		void CancelAckTimerLocked () noexcept;
		uint32_t m_ProbeSequence = 0, m_ProbeThrough = 0;
		// Completing the covered data cancels a deferred probe.
		// Newer payloads may still need the same destination lookup.
		std::shared_ptr<std::atomic<bool>> m_ProbeCanceled;
		// Deferred delivery on a shared destination must never
		// outlive the route or a change in its framing.
		std::shared_ptr<std::atomic<bool>> m_Canceled = std::make_shared<std::atomic<bool>> (false);
	};

	struct UDPSession : public UDPConnection // for server side
	{
		boost::asio::ip::udp::socket IPSocket;
		boost::asio::ip::udp::endpoint FromEndpoint;
		const boost::asio::ip::udp::endpoint SendEndpoint;
		const boost::asio::ip::udp::endpoint BoundEndpoint;
		std::atomic<uint64_t> LastActivity; // milliseconds
		i2p::datagram::DatagramVersion replyVersion = i2p::datagram::eDatagramV1;

		uint8_t m_Buffer[I2P_UDP_MAX_MTU];

		UDPSession (boost::asio::ip::udp::endpoint localEndpoint,
			const std::shared_ptr<i2p::client::ClientDestination> & localDestination,
			const boost::asio::ip::udp::endpoint & remote, const i2p::data::IdentHash & ident, uint16_t ourPort,
			uint16_t theirPort);
		~UDPSession () override { Stop (); }
		/// Retire ACK authority before closing receive admission/socket.
		/// A retired server session is replaced, never reopened by Start.
		void Stop () override;
		void HandleReceived (const boost::system::error_code & ecode, std::size_t len);
		void Receive ();
		/// A successful unbound RAW delivery cannot renew the route.
		bool Forward (std::span<const uint8_t> payload, bool bound = true);

	private:
		void ReceiveLocked ();
		// Receive actions may enter the ACK gate; Stop releases ACK first.
		// Lifecycle cannot reenter synchronously from a datagram send.
		std::mutex m_ReceiveMutex;
		bool m_ReceiveStopped = false;
	};

	/* read only info about a datagram session */
	struct DatagramSessionInfo
	{
		/* the name of this forward */
		std::string Name;
		/* ident hash of local destination */
		std::shared_ptr<const i2p::data::IdentHash> LocalIdent;
		/* ident hash of remote destination */
		std::shared_ptr<const i2p::data::IdentHash> RemoteIdent;
		/*
		 * ident hash of IBGW in use currently in this session or nullptr if
		 * none is set
		 */
		std::shared_ptr<const i2p::data::IdentHash> CurrentIBGW;
		/*
		 * ident hash of OBEP in use for this session or nullptr if none is
		 * set
		 */
		std::shared_ptr<const i2p::data::IdentHash> CurrentOBEP;
		/* i2p router's udp endpoint */
		boost::asio::ip::udp::endpoint LocalEndpoint;
		/* client's udp endpoint */
		boost::asio::ip::udp::endpoint RemoteEndpoint;
		/* how long has this conversation been idle in ms */
		uint64_t idle = 0;
	};

	typedef std::shared_ptr<UDPSession> UDPSessionPtr;

	/// Server-side datagram tunnel: many I2P senders to one local UDP
	/// service.
	///
	/// Each conversation is keyed by its identity and both ports. It
	/// owns a local UDP socket, so two destinations using the same port
	/// pair cannot share state. One receiver token is registered for
	/// repliable datagrams and one for raw datagrams, and both are
	/// reset in Stop(). Callbacks capture only a weak owner and a
	/// revocable admission generation, so reset inside a receiver
	/// callback cannot leave a callback targeting a dead tunnel. A raw
	/// datagram that matches no conversation is counted and dropped
	/// instead of creating a socket for an unauthenticated source.
	///
	/// A reload builds a second tunnel object and discards it when the
	/// section is unchanged, so an object that never started must not
	/// reset the live tunnel's receivers: Stop() is a no-op unless Start()
	/// ran.
	/// @warning `filterDefinition` is a streaming admission
	///          policy; it does not apply to datagrams, which are bounded
	///          by the per-conversation window and by stale-conversation
	///          expiry instead.
	class I2PUDPServerTunnel : public std::enable_shared_from_this<I2PUDPServerTunnel>
	{
	public:
		I2PUDPServerTunnel (const std::string & name, std::shared_ptr<i2p::client::ClientDestination> localDestination,
			const boost::asio::ip::address & localAddress, const boost::asio::ip::udp::endpoint & forwardTo,
			uint16_t port, bool gzip);
		~I2PUDPServerTunnel ();

		/* expire stale udp conversations */
		void ExpireStale (const uint64_t delta = I2P_UDP_SESSION_TIMEOUT);
		/// Requires shared ownership. Start/Stop/configuration run on the
		/// owning service or while quiescent; lifecycle reentry from any
		/// admitted callback is forbidden.
		/// Repeated successful Start is a no-op. Failed Start cleans owned
		/// resources; a shared destination's startup is not rolled back.
		/// Unexpected cleanup failure preserves the startup exception and
		/// requires Stop to complete before retry.
		void Start ();
		void Stop ();
		/// Query on the service or while quiescent, outside timer actions.
		boost::system::error_code GetPeriodicCancellationError () const;

		/// Called by the serialized daemon lifecycle owner.
		bool IsRunning () const { return m_IsStarted && !m_StartCleanupFailed && m_PeriodicAdmission->ready.load (); }
		const char * GetName () const { return m_Name.c_str (); }
		/// Snapshot under the daemon lifecycle lock. Each Start
		/// reserves a fresh generation before opening any slot.
		std::weak_ptr<void> ReceiverGeneration () const { return m_PeriodicAdmission; }
		uint16_t ReceiverPort () const { return m_inPort; }
		std::vector<std::shared_ptr<DatagramSessionInfo>> GetSessions ();
		std::shared_ptr<ClientDestination> GetLocalDestination () const { return m_LocalDest; }

		void SetUniqueLocal (bool isUniqueLocal = true) { m_IsUniqueLocal = isUniqueLocal; }
		void SetMaxWindow (size_t w) { m_MaxWindow = w; }

	private:
		friend struct UDPPeriodicTestAccess;
		using PeriodicAction = std::function<void (I2PUDPServerTunnel &, const boost::system::error_code &)>;
		UDPPeriodicHandler MakePeriodicHandlerLocked (UDPPeriodicSlot slot, PeriodicAction action);
		void RetirePeriodicTimers () noexcept;
		void StartImpl (void (*checkpoint) ());

		void HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint8_t protocol, uint16_t fromPort, uint16_t toPort,
			const uint8_t * buf, size_t len, const i2p::util::Mapping * options);
		void HandleRecvFromI2PRaw (const i2p::data::IdentHash * peer, uint8_t protocol, uint16_t fromPort,
			uint16_t toPort, const uint8_t * buf, size_t len);
		UDPSessionPtr ObtainUDPSession (const i2p::data::IdentityEx & from, uint16_t localPort, uint16_t remotePort);
		UDPSessionPtr FindSessionLocked (
			const i2p::data::IdentHash * peer, uint16_t fromPort, uint16_t toPort) const;
		uint32_t GetSessionIndex (uint16_t fromPort, uint16_t toPort) const
		{
			return (static_cast<uint32_t> (fromPort) << 16) | toPort;
		}

		void ScheduleStatsTimer ();
		void HandleStatsTimer (const boost::system::error_code & ecode);
		void ScheduleCleanupTimer ();
		void HandleCleanupTimer (const boost::system::error_code & ecode);

	private:
		bool m_IsUniqueLocal;
		const std::string m_Name;
		boost::asio::ip::address m_LocalAddress;
		boost::asio::ip::udp::endpoint m_RemoteEndpoint;
		std::mutex m_SessionsMutex;
		// RAW has no embedded source identity. Preserve every owner of
		// the pair so a missing session binding cannot select one at random.
		std::unordered_multimap<uint32_t, UDPSessionPtr> m_Sessions;
		std::shared_ptr<i2p::client::ClientDestination> m_LocalDest;
		uint16_t m_inPort;
		bool m_Gzip;
		bool m_StartCleanupFailed = false;
		bool m_IsStarted = false; // a tunnel that never started shares nothing to tear down
		i2p::datagram::DatagramDestination::ReceiverRegistration m_DatagramReceiver;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_RawReceiver;
		uint32_t m_NumRawNoSession = 0;
		size_t m_MaxWindow = I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;
		std::shared_ptr<UDPPeriodicAdmission> m_PeriodicAdmission = std::make_shared<UDPPeriodicAdmission> ();
		std::unique_ptr<boost::asio::steady_timer> m_StatsTimer;
		std::unique_ptr<boost::asio::steady_timer> m_CleanupTimer;
	};

	/// Client-side datagram tunnel: one local UDP listener to a remote
	/// destination.
	///
	/// Every local peer is keyed by its source port and keeps the endpoint
	/// it sent from, so replies go back to that socket; the map is guarded
	/// by m_SessionsMutex and the sender of a datagram is never trusted to
	/// name a different destination. Receiver callbacks hold only weak
	/// owner and admission references; Stop() deactivates both
	/// tokens before clearing sessions. The destination name resolves
	/// on a dedicated thread that Stop() joins, because resolution may
	/// block; the thread observes m_cancel_resolve and must exit before
	/// the tunnel object is destroyed.
	///
	/// Each local port has its own ACK window and probe timer. Request
	/// the configured version on every repliable send, including on a
	/// shared destination created with a different default.
	class I2PUDPClientTunnel : public std::enable_shared_from_this<I2PUDPClientTunnel>
	{
	public:
		I2PUDPClientTunnel (std::string_view name, std::string_view remoteDest,
			const boost::asio::ip::udp::endpoint & localEndpoint,
			std::shared_ptr<i2p::client::ClientDestination> localDestination, uint16_t remotePort, bool gzip,
			i2p::datagram::DatagramVersion datagramVersion);
		~I2PUDPClientTunnel ();

		/// Start/Stop/configuration run on the owning service or while
		/// quiescent; lifecycle reentry from any admitted callback is forbidden.
		/// Repeated successful Start is a no-op. Failed Start cleans owned
		/// resources; a shared destination's startup is not rolled back.
		/// Unexpected cleanup failure preserves the startup exception and
		/// requires Stop to complete before retry.
		void Start ();
		void Stop ();
		/// Query on the service or while quiescent, outside timer actions.
		boost::system::error_code GetPeriodicCancellationError () const;

		/// Called by the serialized daemon lifecycle owner.
		bool IsRunning () const { return m_IsStarted && !m_StartCleanupFailed && m_PeriodicAdmission->ready.load (); }
		const char * GetName () const { return m_Name.c_str (); }
		std::vector<std::shared_ptr<DatagramSessionInfo>> GetSessions ();

		/// Snapshot under the daemon lifecycle lock. Each Start
		/// reserves a fresh generation before opening any slot.
		std::weak_ptr<void> ReceiverGeneration () const { return m_PeriodicAdmission; }
		uint16_t ReceiverPort () const { return 0; }

		bool IsLocalDestination (const i2p::data::IdentHash & destination) const
		{
			return destination == m_LocalDest->GetIdentHash ();
		}
		std::shared_ptr<ClientDestination> GetLocalDestination () const { return m_LocalDest; }
		inline void SetLocalDestination (std::shared_ptr<ClientDestination> dest)
		{
			if (m_LocalDest) m_LocalDest->Release ();
			if (dest) dest->Acquire ();
			m_LocalDest = dest;
		}
		const boost::asio::ip::udp::endpoint & GetLocalEndpoint () const { return m_LocalEndpoint; };

		void ExpireStale (const uint64_t delta = I2P_UDP_SESSION_TIMEOUT);
		void SetKeepAliveInterval (uint32_t keepAliveInterval);
		void SetMaxWindow (size_t w) { m_MaxWindow = w; }

	private:
		friend struct UDPPeriodicTestAccess;
		using PeriodicAction = std::function<void (I2PUDPClientTunnel &, const boost::system::error_code &)>;
		UDPPeriodicHandler MakePeriodicHandlerLocked (UDPPeriodicSlot slot, PeriodicAction action);
		void RetirePeriodicTimers () noexcept;
		void StartImpl (void (*checkpoint) ());

		struct UDPConvo : UDPConnection
		{
			UDPConvo (I2PUDPClientTunnel & owner, const boost::asio::ip::udp::endpoint & sender)
				: UDPConnection (owner.m_LocalDest->GetService (), owner.m_Destination, sender.port (), owner.RemotePort)
				, endpoint (sender)
			{
				SetIdentity (owner.Identity);
				m_BlindedPeer = owner.m_BlindedPeer;
				SetMaxWindow (owner.m_MaxWindow);
			}
			const boost::asio::ip::udp::endpoint endpoint;
			uint64_t lastActivity = 0;
		};
		// Only the serialized receive path publishes new routes.
		std::shared_ptr<UDPConvo> SelectLocal (const boost::asio::ip::udp::endpoint & sender, uint64_t now);
		void TrackLocal (const std::shared_ptr<UDPConvo> & route, uint64_t now);
		bool ExpiredLocked (const UDPConvo & route, uint64_t now, uint64_t delta) const;
		std::shared_ptr<UDPConvo> FindConversation (
			const i2p::data::IdentHash * peer, uint16_t fromPort, uint16_t toPort);
		void Deliver (const std::shared_ptr<UDPConvo> & conversation, std::span<const uint8_t> payload, bool bound);
		void RecvFromLocal ();
		struct LocalReceive
		{
			std::array<uint8_t, I2P_UDP_MAX_MTU> buffer;
			boost::asio::ip::udp::endpoint endpoint;
		};
		void HandleRecvFromLocal (const boost::system::error_code & e, std::size_t transferred,
			const std::shared_ptr<LocalReceive> & receive);
		// Only real receive completions may drain the socket or rearm it.
		void ForwardLocalDatagram (
			std::span<uint8_t> buffer, size_t transferred, boost::asio::ip::udp::endpoint sender);
		void SendKeepAlive ();
		void SendKeepAliveAt (uint64_t now);
		void HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint8_t protocol, uint16_t fromPort, uint16_t toPort,
			const uint8_t * buf, size_t len, const i2p::util::Mapping * options);
		void HandleRecvFromI2PRaw (const i2p::data::IdentHash * peer, uint8_t protocol, uint16_t fromPort,
			uint16_t toPort, const uint8_t * buf, size_t len);
		struct BlindedQuery;
		void TryResolving () noexcept;
		void ResolveTarget ();
		std::shared_ptr<const i2p::data::LeaseSet> ResolveBlinded (
			const std::shared_ptr<const i2p::data::BlindedPublicKey> & target);
		bool AcceptBlindedReply (const LeaseSetDestination::BlindedLookup & lookup, bool suppliedAuth,
			const std::shared_ptr<const i2p::data::LeaseSet> & reply) const;

		void ScheduleKeepAliveTimer ();
		void HandleKeepAliveTimer (const boost::system::error_code & ecode);

		void ScheduleStatsTimer ();
		void HandleStatsTimer (const boost::system::error_code & ecode);

	private:
		const std::string m_Name;
		std::mutex m_SessionsMutex;
		std::unordered_map<uint16_t, std::shared_ptr<UDPConvo>> m_Sessions; // maps i2p port -> local udp convo
		const std::string m_RemoteDest;
		std::shared_ptr<i2p::client::ClientDestination> m_LocalDest;
		std::shared_ptr<i2p::datagram::DatagramDestination> m_Destination;
		// Resolver publication and retirement share m_SessionsMutex.
		i2p::data::IdentHash Identity;
		std::shared_ptr<const i2p::data::LeaseSet> m_BlindedPeer;
		std::atomic<bool> isIdentity { false };
		size_t m_MaxWindow = I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;
		const boost::asio::ip::udp::endpoint m_LocalEndpoint;
		boost::asio::ip::udp::endpoint m_BoundEndpoint;
		std::optional<std::thread> m_ResolveThread;
		std::unique_ptr<boost::asio::ip::udp::socket> m_LocalSocket;
		// Access under periodic admission, or during quiescent startup.
		// Each operation owns its outputs until its completion is released.
		std::shared_ptr<LocalReceive> m_LocalReceive;
		const uint16_t RemotePort;
		std::atomic<bool> m_cancel_resolve;
		std::mutex m_ResolveMutex;
		std::condition_variable m_ResolveWake;
		std::shared_ptr<BlindedQuery> m_ResolveQuery;
		bool m_Gzip;
		bool m_StartCleanupFailed = false;
		bool m_IsStarted = false; // see the comment in I2PUDPServerTunnel
		i2p::datagram::DatagramVersion m_DatagramVersion;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_DatagramReceiver;
		i2p::datagram::DatagramDestination::ReceiverRegistration m_RawReceiver;
		std::shared_ptr<UDPConvo> m_LastSession;
		uint32_t m_KeepAliveInterval = 0;
		std::unique_ptr<boost::asio::steady_timer> m_KeepAliveTimer;
		std::shared_ptr<UDPPeriodicAdmission> m_PeriodicAdmission = std::make_shared<UDPPeriodicAdmission> ();
		std::unique_ptr<boost::asio::steady_timer> m_StatsTimer;
	};

}
}

#endif

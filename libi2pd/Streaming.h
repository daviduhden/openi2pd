/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Streaming.
 *
 * Declares the I2P streaming layer: packet flags and MTU limits,
 * asynchronous send buffers, the per-connection Stream state
 * (sequence/ACK, RTT, window, RTO, resend and pacing) and
 * StreamingDestination for accepting, pooling and dispatching streams.
 * Long reads refresh leases at intervals of at most MAX_RECEIVE_TIMEOUT.
 *
 */

#ifndef STREAMING_H__
#define STREAMING_H__

#include <inttypes.h>
#include <array>
#include <atomic>
#include <charconv>
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <vector>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <span>
#include <chrono>
#include <list>
#include <utility>
#include <boost/asio.hpp>
#include "Base.h"
#include "Gzip.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "I2NPProtocol.h"
#include "Garlic.h"
#include "Tunnel.h"
#include "util.h" // MemoryPool
#include "AtomicSharedPtr.h"
#include "StreamingThrottle.h"
#include "ECIESX25519AEADRatchetSession.h"

namespace i2p
{
namespace client
{
	class ClientDestination;
}
namespace stream
{
	const uint16_t PACKET_FLAG_SYNCHRONIZE = 0x0001;
	const uint16_t PACKET_FLAG_CLOSE = 0x0002;
	const uint16_t PACKET_FLAG_RESET = 0x0004;
	const uint16_t PACKET_FLAG_SIGNATURE_INCLUDED = 0x0008;
	const uint16_t PACKET_FLAG_SIGNATURE_REQUESTED = 0x0010;
	const uint16_t PACKET_FLAG_FROM_INCLUDED = 0x0020;
	const uint16_t PACKET_FLAG_DELAY_REQUESTED = 0x0040;
	const uint16_t PACKET_FLAG_MAX_PACKET_SIZE_INCLUDED = 0x0080;
	const uint16_t PACKET_FLAG_PROFILE_INTERACTIVE = 0x0100;
	const uint16_t PACKET_FLAG_ECHO = 0x0200;
	const uint16_t PACKET_FLAG_NO_ACK = 0x0400;
	const uint16_t PACKET_FLAG_OFFLINE_SIGNATURE = 0x0800;

	const size_t STREAMING_MTU = 1730;
	const size_t STREAMING_MTU_RATCHETS = 1812;
	const size_t STREAMING_MIN_MTU = 512; // Java ConnectionOptions.MIN_MESSAGE_SIZE
	const size_t MAX_PACKET_SIZE = 3072;
	// A gzip member around one maximum-size packet adds a 10-byte header,
	// an 8-byte trailer and at most 5 bytes of stored-block overhead.
	// The stored wire form adds 23 bytes; larger inputs are refused before
	// a packet is allocated or inflate starts.
	constexpr size_t MAX_COMPRESSED_PACKET_SIZE = MAX_PACKET_SIZE + 23;

	/// Exact payload room in one uncompressed wire packet.
	/// Prefix includes all fixed fields, NACKs and scalar options.
	/// An impossible layout differs from zero remaining bytes.
	constexpr std::optional<size_t> PayloadRoom (
		size_t prefix, size_t identity, size_t delegation, size_t signature) noexcept
	{
		size_t remaining = MAX_PACKET_SIZE;
		for (auto size : { prefix, identity, delegation, signature })
		{
			if (size > remaining) return std::nullopt;
			remaining -= size;
		}
		return remaining;
	}

	/// Validate a native destination's optional payload ceiling.
	/// Java ConnectionOptions.setMaxMessageSize() raises values below
	/// MIN_MESSAGE_SIZE to 512; values above this implementation's
	/// negotiated ratchet ceiling are refused instead of silently
	/// advertising an unenforceable size.
	inline std::optional<size_t> ParseStreamingMessageSize (std::string_view text) noexcept
	{
		if (text.empty () || text.size () > 4) return std::nullopt;
		size_t bytes = 0;
		const auto end = text.data () + text.size ();
		const auto result = std::from_chars (text.data (), end, bytes);
		if (result.ec != std::errc { } || result.ptr != end || bytes > STREAMING_MTU_RATCHETS)
			return std::nullopt;
		return std::max (bytes, STREAMING_MIN_MTU);
	}

	/// The local profile and peer limits are independent of
	/// the route. Switching to ratchets cannot raise either.
	constexpr size_t StreamingPayloadLimit (bool ratchet, size_t profile, size_t peer) noexcept
	{
		return std::min (
			{ ratchet ? STREAMING_MTU_RATCHETS : STREAMING_MTU, profile, std::max (peer, STREAMING_MIN_MTU) });
	}

	const size_t COMPRESSION_THRESHOLD_SIZE = 66;
	const int MAX_NUM_RESEND_ATTEMPTS = 10;
	const int INITIAL_WINDOW_SIZE = 10;
	const int MIN_WINDOW_SIZE = 3;
	const int MAX_WINDOW_SIZE = 512;
	const int MAX_WINDOW_SIZE_INC_PER_RTT = 512; // window-growth scaling divisor per RTT
	const double RTT_EWMA_ALPHA = 0.1;
	const double SLOWRTT_EWMA_ALPHA = 0.03;
	const double PREV_SPEED_KEEP_TIME_COEFF
		= 0.2; // 0.1 - 1 // how long will the window size stay around the previous drop level, less is longer
	const int MIN_RTO = 20; // in milliseconds
	const int INITIAL_RTT = 1500; // in milliseconds
	const int INITIAL_RTO = 9000; // in milliseconds
	const int INITIAL_PACING_TIME = 1000 * INITIAL_RTT / INITIAL_WINDOW_SIZE; // in microseconds
	const int MIN_SEND_ACK_TIMEOUT = 2; // in milliseconds
	// Interval and remainder use monotonic microseconds. The four-byte
	// sequence space bounds the useful credit even after a long suspend.
	struct AckCredit
	{
		int64_t packets;
		uint64_t remainder;

		static constexpr AckCredit At (uint64_t now, uint64_t previous, uint64_t interval, uint64_t carried)
		{
			if (!previous || now < previous) return { INITIAL_WINDOW_SIZE, 0 };
			interval = std::clamp<uint64_t> (interval, 1, 1000000ULL * STREAMING_MTU);
			const auto elapsed = now - previous;
			const auto partial = elapsed % interval + carried % interval;
			const auto whole = std::min<uint64_t> (elapsed / interval, UINT32_MAX);
			return { static_cast<int64_t> (std::min<uint64_t> (whole + partial / interval, UINT32_MAX)),
				partial % interval };
		}
	};
	const int SYN_TIMEOUT = 200; // how long we wait for SYN after follow-on, in milliseconds
	const size_t MAX_PENDING_INCOMING_BACKLOG = 1024;
	const size_t MAX_SAVED_STREAM_IDS = 512;
	const size_t MAX_SAVED_PACKETS_PER_STREAM = 64;
	// Java ConnectionManager keeps a bounded map of closed connections so
	// a retransmitted SYN cannot resurrect a connection the peer has not
	// yet noticed as gone. The window only has to outlive the peer's SYN
	// retry ladder; a bounded, timestamped table is enough.
	const size_t MAX_RECENTLY_CLOSED_STREAMS = 128;
	const uint64_t RECENTLY_CLOSED_TIMEOUT = 120; // in seconds
	const uint64_t SYN_REJECT_LOG_INTERVAL = 1000; // in milliseconds
	const int PENDING_INCOMING_TIMEOUT = 10; // in seconds
	const int MAX_RECEIVE_TIMEOUT = 90; // in seconds
	const uint16_t DELAY_CHOKING = 60000; // in milliseconds
	const uint16_t DELAY_CHOKING_JAVA = 61000; // in milliseconds
	const uint16_t DELAY_CHOKING_2 = 65535; // in milliseconds
	const uint16_t DELAY_CHOKING_3 = 65534; // in milliseconds
	const uint64_t SEND_INTERVAL = 5000; // in microseconds
	const uint64_t SEND_INTERVAL_VARIANCE = 1000; // in microseconds
	const uint64_t REQUEST_IMMEDIATE_ACK_INTERVAL = 7500; // in milliseconds
	const uint64_t REQUEST_IMMEDIATE_ACK_INTERVAL_VARIANCE = 3200; // in milliseconds
	const bool LOSS_BASED_CONTROL_ENABLED = 0; // 0/1
	const uint64_t STREAMING_DESTINATION_POOLS_CLEANUP_INTERVAL = 646; // in seconds
	const uint64_t STREAMING_CONNECTION_CLEANUP_INTERVAL = 60; // in seconds

	/// Local, opt-in Streaming hints. Only a fresh estimate for
	/// the same lease and tunnel may seed the next stream.
	struct PathEstimate
	{
		using Clock = std::chrono::steady_clock;
		Clock::time_point sampled { };
		std::weak_ptr<i2p::tunnel::OutboundTunnel> tunnel;
		std::weak_ptr<const i2p::data::Lease> lease;
		int rtt = 0, deviation = 0, window = 0;

		bool Fresh (Clock::time_point now) const
		{
			return rtt > 0 && now >= sampled && now - sampled < std::chrono::seconds (30);
		}

		void Observe (int delay, int jitter, int packets, Clock::time_point now)
		{
			const bool smooth = Fresh (now);
			const auto blend
				= [smooth] (int previous, int sample) { return smooth ? (3 * previous + sample) / 4 : sample; };
			rtt = blend (rtt, std::clamp (delay, MIN_RTO, INITIAL_RTT * 2));
			deviation = blend (deviation, std::clamp (jitter, 5, INITIAL_RTT));
			window = blend (window, std::clamp (packets, MIN_WINDOW_SIZE, INITIAL_WINDOW_SIZE * 2));
			sampled = now;
		}
	};

	/// Buffered streaming wire packet. Header accessors assume the caller
	/// has checked len, the NACK count and option length before accessing
	/// fields. `from` is a borrowed ratchet session pointer used during
	/// incoming stream admission. Both destination-level pre-SYN buffering
	/// and stream-level reordering clear it before retaining a packet.
	/// @see https://i2p.net/en/docs/specs/streaming/
	struct Packet
	{
		size_t len, offset;
		uint8_t buf[MAX_PACKET_SIZE];
		uint64_t sendTime;
		bool resent;
		i2p::garlic::ECIESX25519AEADRatchetSession * from;

		Packet ()
			: len (0)
			, offset (0)
			, sendTime (0)
			, resent (false)
			, from (nullptr) { };
		uint8_t * GetBuffer () { return buf + offset; };
		size_t GetLength () const { return len > offset ? len - offset : 0; };

		uint32_t GetSendStreamID () const { return bufbe32toh (buf); };
		uint32_t GetReceiveStreamID () const { return bufbe32toh (buf + 4); };
		uint32_t GetSeqn () const { return bufbe32toh (buf + 8); };
		uint32_t GetAckThrough () const { return bufbe32toh (buf + 12); };
		uint8_t GetNACKCount () const { return buf[16]; };
		uint32_t GetNACK (int i) const { return bufbe32toh (buf + 17 + 4 * i); };
		const uint8_t * GetNACKs () const { return buf + 17; };
		const uint8_t * GetOption () const { return buf + 17 + GetNACKCount () * 4 + 3; }; // 3 = resendDelay + flags
		uint16_t GetFlags () const { return bufbe16toh (GetOption () - 2); };
		uint16_t GetOptionSize () const { return bufbe16toh (GetOption ()); };
		const uint8_t * GetOptionData () const { return GetOption () + 2; };
		const uint8_t * GetPayload () const { return GetOptionData () + GetOptionSize (); };

		bool IsSYN () const { return GetFlags () & PACKET_FLAG_SYNCHRONIZE; };
		bool IsNoAck () const { return GetFlags () & PACKET_FLAG_NO_ACK; };
		bool IsEcho () const { return GetFlags () & PACKET_FLAG_ECHO; };
	};

	struct PacketCmp
	{
		bool operator() (const Packet * p1, const Packet * p2) const { return p1->GetSeqn () < p2->GetSeqn (); };
	};

#ifdef __cpp_lib_move_only_function // with C++23
	typedef std::move_only_function<void (const boost::system::error_code & ecode, size_t bytes_transferred)>
		SendHandler;
#else
	typedef std::function<void (const boost::system::error_code & ecode, size_t bytes_transferred)> SendHandler;
#endif

	/// Owns bytes and their completion handler while queued for streaming.
	/// The queue explicitly completes consumed or canceled writes. A
	/// discarded Asio task must never report success from a destructor.
	/// Progress measures bytes consumed locally, before remote acknowledgment.
	struct SendBuffer
	{
		// Owns the payload for the whole asynchronous write. `buf` is a
		// non-owning view into m_Buffer kept for callers that fill the buffer
		// before queueing it (I2CP).
		std::unique_ptr<uint8_t[]> m_Buffer;
		uint8_t * buf;
		size_t len, offset;
		SendHandler handler;

		SendBuffer (const uint8_t * b, size_t l, SendHandler && h)
			: m_Buffer (std::make_unique_for_overwrite<uint8_t[]> (l))
			, buf (m_Buffer.get ())
			, len (l)
			, offset (0)
			, handler (std::move (h))
		{
			if (len && !b) throw std::invalid_argument ("Streaming: missing send data");
			if (len) memcpy (buf, b, len);
		}
		SendBuffer (size_t l)
			: // create empty buffer
			m_Buffer (std::make_unique_for_overwrite<uint8_t[]> (l))
			, buf (m_Buffer.get ())
			, len (l)
			, offset (0)
		{
		}
		SendBuffer (const std::vector<std::pair<const uint8_t *, size_t>> & bufs, size_t totalLen, SendHandler && h);
		SendBuffer (std::span<const uint8_t> b, SendHandler && h)
			: SendBuffer (b.data (), b.size (), std::move (h))
		{
		}
		SendBuffer (const SendBuffer &) = delete;
		SendBuffer & operator= (const SendBuffer &) = delete;
		SendBuffer (SendBuffer &&) = delete;
		SendBuffer & operator= (SendBuffer &&) = delete;
		size_t GetRemainingSize () const { return len - offset; };
		const uint8_t * GetRemaningBuffer () const { return buf + offset; };
		/// Complete the handler with operation_aborted and the consumed byte
		/// count. The handler is cleared so destruction does not report
		/// success as well.
		void Cancel () noexcept
		{
			Complete (boost::asio::error::make_error_code (boost::asio::error::operation_aborted));
		}

	private:
		friend class SendBufferQueue;
		// Send requests are single-use. The queue owns this link until it
		// detaches the completed prefix, even if a producer kept an alias.
		std::atomic_flag m_Submitted = ATOMIC_FLAG_INIT;
		std::shared_ptr<SendBuffer> m_Next;
		void Complete (const boost::system::error_code & ec) noexcept;
	};

	class SendBufferQueue
	{
	public:
		SendBufferQueue () = default;
		~SendBufferQueue ()
		{
			m_Destroying = true;
			CleanUp ();
		}

		void Add (std::shared_ptr<SendBuffer> && buf);
		size_t Get (uint8_t * buf, size_t len);
		size_t GetSize () const { return m_Size.load (std::memory_order_relaxed); };
		bool IsEmpty () const { return GetSize () == 0; }
		void CleanUp () noexcept;

	private:
		static void Finish (std::shared_ptr<SendBuffer> batch, const boost::system::error_code & ec) noexcept;
		// The stream executor or the I2CP send mutex serializes mutations.
		// Only the byte count is sampled from another thread.
		std::shared_ptr<SendBuffer> m_Head;
		SendBuffer * m_Tail = nullptr;
		std::atomic<size_t> m_Size { 0 };
		bool m_Destroying = false;
	};

	enum StreamStatus
	{
		eStreamStatusNew = 0,
		eStreamStatusOpen,
		eStreamStatusReset,
		eStreamStatusClosing,
		eStreamStatusClosed,
		eStreamStatusTerminated
	};

	class StreamingDestination;

	// Policy answer for one incoming SYN. The server tunnel's access
	// filter and the streaming connection limits share it so a refused
	// peer is answered before any stream exists and before a SYNACK is
	// sent.
	enum class StreamAdmission
	{
		eAllow,
		eDrop, // silence: no SYNACK, no RESET
		eReset // one signed RESET
	};

	// Identity announced by a SYN, or the ratchet-authenticated
	// destination when the packet carries no FROM option. Empty when the
	// packet does not reveal a peer identity (such a SYN is refused later
	// by the normal authentication path, never by the admission policy).
	std::optional<i2p::data::IdentHash> ExtractSynPeerIdentity (const Packet * packet);

	// Java ConnectionManager constants for limitAction responses.
	constexpr uint32_t STREAMING_OVERLIMIT_RETRY_AFTER = 120; // maxConns
	constexpr uint32_t STREAMING_BACKLOG_RETRY_AFTER = 60;
	constexpr size_t MAX_HTTP_REJECTION_RESPONSE_SIZE = 1024;
	constexpr uint32_t MAX_OVER_LIMIT_REJECTION_RESPONSES = 3; // DROP_OVER_LIMIT
	constexpr size_t MAX_OVER_LIMIT_PEERS = 1024;

	// Bounded peer-list parsing for i2cp.accessList and
	// i2p.streaming.blacklist.
	constexpr size_t MAX_STREAMING_PEER_LIST_BYTES = 64 * 1024;
	constexpr size_t MAX_STREAMING_PEER_LIST_ENTRIES = 4096;
	constexpr size_t MAX_STREAMING_PEER_TOKEN_LENGTH = 1024;
	constexpr char DEFAULT_STREAMING_LIMIT_ACTION[] = "reset";

	/// Why a streaming peer or SYN was refused. Access and blacklist
	/// denials are always silent; the remaining classes follow the
	/// configured limitAction.
	enum class StreamRejectionReason : uint8_t
	{
		eNone = 0,
		eAccessListDenied,
		eBlackListDenied,
		eFilterDenied,
		eThrottled,
		eConcurrentLimit,
		eBacklogFull
	};

	/// Immutable destination-level access policy parsed from
	/// i2cp.enableAccessList, i2cp.enableBlackList and i2cp.accessList.
	/// Both flags enabled reproduces Java: all tokens go to the blacklist
	/// and the empty access list denies every peer.
	struct StreamingAccessPolicy
	{
		bool accessListEnabled = false;
		bool blacklistEnabled = false;
		bool denyAll = false; // oversized input fails closed
		std::unordered_set<i2p::data::IdentHash> accessList;
		std::unordered_set<i2p::data::IdentHash> blacklist;
		size_t invalidEntries = 0;
		bool oversized = false;
		bool IsActive () const noexcept { return accessListEnabled || blacklistEnabled; }
		StreamRejectionReason Check (const i2p::data::IdentHash & peer) const noexcept;
	};

	/// Resolve a non-literal .i2p host token (the caller provides the
	/// local address-book lookup; no clearnet resolver is used).
	using StreamingPeerResolver = std::function<std::optional<i2p::data::IdentHash> (std::string_view host)>;

	struct StreamingPeerList
	{
		std::unordered_set<i2p::data::IdentHash> peers;
		size_t invalidEntries = 0;
		bool oversized = false;
	};

	/// Parse one Java ConvertToHash-equivalent peer token. Supports
	/// base64/base32 hashes, base64 destinations, .b32.i2p labels and
	/// locally resolved .i2p host names (no clearnet names). Optional
	/// http(s):// prefix, trailing '/' and .i2p.alt match Java.
	std::optional<i2p::data::IdentHash> ParseStreamingPeerToken (
		std::string_view token, const StreamingPeerResolver & resolveHost = { });

	/// Split on comma, semicolon and ASCII whitespace. Invalid tokens are
	/// counted and skipped; an over-limit list sets `oversized`.
	StreamingPeerList ParseStreamingPeerList (std::string_view value, const StreamingPeerResolver & resolveHost = { });

	/// Canonicalize literal tokens and locally resolvable .i2p names to
	/// base32 hashes while preserving separators for the destination
	/// parser. Invalid tokens are kept so its aggregate count includes
	/// them.
	std::string CanonicalizeStreamingPeerList (std::string_view value, const StreamingPeerResolver & resolveHost);

	StreamingAccessPolicy ParseStreamingAccessPolicy (bool accessListEnabled, bool blacklistEnabled,
		std::string_view value, const StreamingPeerResolver & resolveHost = { });

	/// Router-wide i2p.streaming.blacklist snapshot.
	struct StreamingGlobalBlacklist
	{
		std::unordered_set<i2p::data::IdentHash> peers;
		bool blockAll = false; // oversized startup list fails closed
		bool Contains (const i2p::data::IdentHash & peer) const noexcept { return blockAll || peers.contains (peer); }
		bool IsActive () const noexcept { return blockAll || !peers.empty (); }
	};

	struct StreamingGlobalBlacklistStats
	{
		size_t entries = 0;
		size_t invalidEntries = 0;
		bool oversized = false;
	};

	/// Install the immutable startup snapshot. Call before starting
	/// streaming services; no runtime reload is provided.
	StreamingGlobalBlacklistStats ConfigureStreamingGlobalBlacklist (
		std::string_view value, const StreamingPeerResolver & resolveHost = { });
	void SetStreamingGlobalBlacklist (std::shared_ptr<const StreamingGlobalBlacklist> snapshot);
	std::shared_ptr<const StreamingGlobalBlacklist> GetStreamingGlobalBlacklist ();
	bool IsStreamingGlobalBlacklisted (const i2p::data::IdentHash & peer);
	/// Clear the snapshot for tests only.
	void ResetStreamingGlobalBlacklistForTesting ();

	/// One configured overload reply for an HTTP server tunnel.
	struct HTTPRejectionConfig
	{
		enum class Kind
		{
			e429, // Java LIMIT_HTTP_RESPONSE (429 Denied)
			e503, // Local extension (503 Service Unavailable)
			eCustom // Operator-supplied bounded response bytes
		};
		Kind kind = Kind::e429;
		std::string custom;
	};

	/// Decode Java-style `\\r`/`\\n` escapes into a validated bounded
	/// HTTP response. Raw controls, non-HTTP prefixes and missing
	/// header terminators are rejected without echoing the value.
	bool DecodeHTTPRejectionResponse (std::string_view input, std::string & decoded, std::string & error);

	/// Effective destination/session limitAction. `actionConfigured`
	/// marks an explicit i2p.streaming.limitAction so FilterDenied uses
	/// it instead of the legacy predicate action.
	struct StreamingRejectionPolicy
	{
		StreamAdmission action = StreamAdmission::eReset;
		bool actionConfigured = false;
		bool http = false;
		HTTPRejectionConfig httpConfig;
	};

	/// Parse i2p.streaming.limitAction. Empty selects "reset"; "drop",
	/// "reset", "http", the local "http503" extension and one bounded
	/// custom HTTP/1.x response are accepted. Invalid input leaves the
	/// default reset policy and returns false (callers log without the
	/// operand).
	bool ParseStreamingLimitAction (std::string_view value, StreamingRejectionPolicy & policy);

	/// Decision returned by the admission helpers.
	struct StreamAdmissionDecision
	{
		StreamAdmission admission = StreamAdmission::eAllow;
		StreamRejectionReason reason = StreamRejectionReason::eNone;
		uint32_t retryAfter = 0;
		bool dropOverLimit = false;
	};

	/// Observed wire outcome of one refusal (testing seam).
	struct RejectionOutcome
	{
		StreamAdmission action = StreamAdmission::eDrop;
		bool http = false;
		std::string payload;
	};

	/// Bound verification and reply signing per streaming port.
	/// Use only on the owning destination service thread.
	class HTTPRejectionBudget
	{
	public:
		using Clock = std::chrono::steady_clock;
		bool Charge (Clock::time_point now)
		{
			if (now >= m_Next)
			{
				m_Next = now + std::chrono::minutes (1);
				m_Remaining = 8;
				m_Used = 0;
			}
			if (!m_Remaining) return false;
			--m_Remaining;
			return true;
		}

		/// Charge only an authenticated source, after the port
		/// admission above. Keep no history across windows.
		bool AdmitReply (const i2p::data::IdentHash & peer)
		{
			if (m_Used == m_Replies.size ()) return false;
			unsigned count = 0;
			for (size_t i = 0; i < m_Used; ++i)
				if (m_Replies[i] == peer && ++count >= 2) return false;
			m_Replies[m_Used++] = peer;
			return true;
		}

	private:
		std::array<i2p::data::IdentHash, 8> m_Replies { };
		size_t m_Used = 0;
		Clock::time_point m_Next = Clock::time_point::min ();
		unsigned m_Remaining = 0;
	};

	class Stream;

	// Shared state for the blocking StreamingDestination::AcceptStream
	// helper. The armed acceptor owns this object through a shared_ptr, so
	// a late invocation after AcceptStream returned writes into live heap
	// memory instead of a dead stack frame; Cancel() makes such an
	// invocation a no-op and the caller re-offers the stream instead of
	// losing it.
	class SyncAcceptState
	{
	public:
		// Returns false when the waiter already cancelled: the caller must
		// re-offer the stream rather than drop it.
		bool Deliver (std::shared_ptr<Stream> stream);
		// Marks the wait as abandoned without a delivery. Returns true when
		// the cancellation won, i.e. no stream was delivered.
		bool Cancel ();
		// Waits for a delivery. `timeout` == 0 waits indefinitely, a positive
		// value bounds the wait and a negative one returns immediately.
		// Returns true when the wait was completed (by a stream or by a reset
		// with nullptr).
		bool Wait (int timeout);
		std::shared_ptr<Stream> GetStream () const;

	private:
		mutable std::mutex m_Mutex;
		std::condition_variable m_Changed;
		std::shared_ptr<Stream> m_Stream;
		bool m_Completed = false;
		bool m_Cancelled = false;
	};

	/// One I2P streaming connection: sequence/ACK state, window and
	/// pacing, resend queue and the send/receive buffers.
	///
	/// Every state-machine entry point (`HandleNextPacket`, `SendBuffer`,
	/// `ProcessAck`, `Close`, `Terminate`, the timers) runs on the owning
	/// destination's io_context. Read-only status, port, send-buffer-size,
	/// packet-counter and remote-identity accessors publish atomic or
	/// synchronized snapshots, so SAM/service-thread polls may call them
	/// from another thread. `ReadSome`, `Close` and `Cancel` still require
	/// the owning executor; other threads use `AsyncReadSome` and
	/// `AsyncClose`, and the `Async*` helpers post onto that context.
	/// `Receive()` blocks the calling thread until such a posted read
	/// completes, so it must never run on the service thread itself; its
	/// completion state is heap-owned because the posted read may outlive
	/// the wait. `Packet` objects come from and return to the destination's
	/// pool, and `m_LocalDestinationOwner` keeps the destination alive for
	/// handlers that outlive its map entry.
	class Stream : public std::enable_shared_from_this<Stream>
	{
	public:
		Stream (boost::asio::io_context & service, std::shared_ptr<StreamingDestination> local,
			std::shared_ptr<const i2p::data::LeaseSet> remote, int port = 0); // outgoing
		Stream (boost::asio::io_context & service, std::shared_ptr<StreamingDestination> local); // incoming

		~Stream ();
		uint32_t GetSendStreamID () const { return m_SendStreamID; };
		uint32_t GetRecvStreamID () const { return m_RecvStreamID; };
		std::shared_ptr<const i2p::data::LeaseSet> GetRemoteLeaseSet () const { return m_RemoteLeaseSet; };
		std::shared_ptr<const i2p::data::IdentityEx> GetRemoteIdentity () const { return m_RemoteIdentity.Load (); };
		/// Payload limit on the destination executor.
		size_t GetPayloadLimit () const { return m_MTU; }
		bool IsOpen () const { return GetStatus () == eStreamStatusOpen; };
		bool IsEstablished () const { return m_Established.load (std::memory_order_acquire); };
		bool IsIncoming () const { return m_IsIncoming; };
		StreamStatus GetStatus () const { return m_Status.load (std::memory_order_acquire); };
		// SAM 3.2 stream notifications: remote (peer) port and local port.
		uint16_t GetRemotePort () const { return m_Port.load (std::memory_order_relaxed); };
		uint16_t GetLocalPort () const { return m_LocalPort.load (std::memory_order_relaxed); };
		void SetPorts (uint16_t remotePort, uint16_t localPort)
		{
			m_Port.store (remotePort, std::memory_order_relaxed);
			m_LocalPort.store (localPort, std::memory_order_relaxed);
		};
		StreamingDestination & GetLocalDestination () { return m_LocalDestination; };
		boost::asio::io_context & GetService () { return m_Service; };
		void ResetRoutingPath ();

		void HandleNextPacket (Packet * packet);
		void HandlePing (Packet * packet);
		size_t Send (const uint8_t * buf, size_t len);
		size_t Send (std::span<const uint8_t> buf);
		void AsyncSend (const uint8_t * buf, size_t len, SendHandler && handler);
		void AsyncSend (std::span<const uint8_t> buf, SendHandler && handler);
		void Send (std::shared_ptr<i2p::stream::SendBuffer> && buf);
		bool SendPing (std::span<const uint8_t> echo = { });
		/// Dispatch a waiting SYN or resume the send queue after lookup.
		void ResumeSend ();

		/// The caller owns writable storage until completion. A replacement
		/// read cancels the previous wait without consuming the new data.
		template <typename Buffer, typename ReceiveHandler>
		void AsyncReceive (const Buffer & buffer, ReceiveHandler && handler, int timeout = 0, size_t minSize = 0);
		using ReadSomeHandler = SendHandler;
		/// Drain buffered payload. Must run on the owning destination executor;
		/// other threads use AsyncReadSome.
		size_t ReadSome (uint8_t * buf, size_t len) { return ConcatenatePackets (buf, len); };
		/// Drain buffered payload on the owning executor and invoke `handler`
		/// there with the transferred byte count. The posted task holds only a
		/// weak stream reference and reports operation_aborted if the stream is
		/// gone. `buf` must stay valid until the handler runs; retain its owner
		/// in the handler when it is caller-owned.
		void AsyncReadSome (uint8_t * buf, size_t len, ReadSomeHandler && handler);
		/// Blocking read for callers outside the destination service.
		///
		/// `timeout` bounds the wait in seconds. The read itself is posted
		/// onto the destination io_context and its result lives in a
		/// heap-owned state object, so a completion that arrives after this
		/// call returned can never touch the caller's frame or `buf`; the
		/// bytes such an abandoned read already dequeued are returned to the
		/// front of the receive queue. Must not be called from the service
		/// thread: it would wait for a handler that can only run there.
		size_t Receive (uint8_t * buf, size_t len, int timeout);

		void AsyncClose () { boost::asio::post (m_Service, std::bind (&Stream::Close, shared_from_this ())); };

		/*
		 * only call close from destination thread, use Stream::AsyncClose for
		 * other threads
		 */
		void Close ();
		void Cancel ()
		{
			// A timer completion may already be ready. Revoke its read
			// authority before canceling, leaving queued bytes untouched.
			++m_ReceiveGeneration;
			m_SizeToReceive = 0;
			m_ReceiveTimer.cancel ();
		}

		size_t GetNumSentBytes () const { return m_NumSentBytes.load (std::memory_order_relaxed); };
		size_t GetNumReceivedBytes () const { return m_NumReceivedBytes.load (std::memory_order_relaxed); };
		size_t GetSendQueueSize () const { return m_SentPackets.size (); };
		size_t GetReceiveQueueSize () const { return m_ReceiveQueue.size (); };
		size_t GetSendBufferSize () const { return m_SendBuffer.GetSize (); };
		int GetWindowSize () const { return static_cast<int> (m_WindowSize); };
		int GetRTT () const { return static_cast<int> (m_RTT); };

		void Terminate (bool deleteFromDestination = true);

		// --- connection termination helpers
		// ---------------------------------- One-shot RESET for a connection
		// that is not retained: a policy rejection or a retransmitted SYN for
		// a recently closed stream. Unlike SendReset() it never enters the
		// resend queue (Java sends one RESET). Returns false when the stream
		// has no sendStreamID yet.
		bool SendResetOnce ();
		// Answers a first SYN with a single RESET instead of a SYNACK. The
		// packet is consumed. Returns false when the SYN did not
		// authenticate, so a forged SYN never gets a signed response.
		bool RejectWithReset (Packet * packet);
		// Resets and terminates a stream that was created but cannot be
		// handed to an acceptor: one RESET is sent and the stream leaves the
		// maps.
		void AbortWithReset ();

		// Deterministic test seams: force the wire state of a stream so the
		// post-CLOSE/RESET behaviour can be checked without a live peer.
		void SetStatusForTesting (StreamStatus status) { m_Status.store (status); }
		void SetStreamIDsForTesting (uint32_t sendStreamID, uint32_t recvStreamID)
		{
			SetSendStreamID (sendStreamID);
			m_RecvStreamID = recvStreamID;
		}

	private:
		void CleanUp ();
		void SetSendStreamID (uint32_t sendStreamID)
		{
			m_SendStreamID = sendStreamID;
			m_Established.store (sendStreamID != 0, std::memory_order_release);
		}

		void SendBuffer ();
		void SendQuickAck ();
		// Encode the credited prefix and its holes. Return true
		// when more received packets are waiting for credit.
		bool WriteAckThrough (Packet & packet, int64_t credit, bool & choking) const;
		void SendClose (bool peerClosed = false);
		std::unique_ptr<Packet> CreateClosePacket ();
		void SendReset ();
		Packet * CreateResetPacket ();
		// Consumes the packet even when preparation or transport throws.
		// Undelivered control handlers own it independently of the pool.
		bool SendPacket (std::unique_ptr<Packet> packet);
		friend class StreamingDestination;
		friend struct StreamingRegistrationTestAccess;
		void SendPackets (const std::list<Packet *> & packets, std::optional<uint16_t> replyPort = std::nullopt);
		void SendUpdatedLeaseSet ();

		// These operations consume their packet on every exit. Saved nodes
		// are detached before processing may publish to another container.
		void SavePacket (Packet * packet);
		void ProcessSavedPackets ();
		// Puts bytes that an abandoned blocking read already dequeued back at
		// the front of the receive queue, preserving their order. Service
		// thread only. Allocation failure preserves the existing queue;
		// temporary packets remain owned until the final no-throw splice.
		void PushBackReceived (const uint8_t * data, size_t len);
		enum class PushBackCheckpoint
		{
			PacketAcquire,
			BatchNode
		};
		void (*m_PushBackCheckpointForTesting) (PushBackCheckpoint) = nullptr;
		friend struct StreamReceiveTestAccess;
		enum class PacketCheckpoint
		{
			SaveNode,
			NackNode,
			ReceiveNode,
			ReceivePublished
		};
		void (*m_PacketCheckpointForTesting) (PacketCheckpoint) = nullptr;
		friend struct StreamPacketOwnershipTestAccess;
		friend struct StreamingDestinationPacketTestAccess;
		void ProcessPacket (Packet * packet, bool acknowledgePlain = false);
		bool ProcessOptions (uint16_t flags, Packet * packet, bool rejecting = false);
		void ApplyDelayRequest (uint16_t delayRequested);
		bool ApplyPacketAck (Packet * packet, bool delivering = false);
		void ProcessAck (Packet * packet);
		size_t ConcatenatePackets (uint8_t * buf, size_t len);

		// The signed LeaseSet can expire before its individual leases.
		// Keep it for blinded refresh, never for delivery after expiry.
		bool HasCurrentRemoteLeaseSet ();
		bool InstallRemoteLeaseSet (std::shared_ptr<const i2p::data::LeaseSet> leaseSet,
			const i2p::data::BlindedRenewal * renewal = nullptr);
		void SetRoutingSession (std::shared_ptr<i2p::garlic::GarlicRoutingSession> session);
		void RetireSharedPath ();
		void RequestRemoteLeaseSet ();
		void HandleRemoteLeaseSet (uint64_t generation, std::shared_ptr<i2p::data::LeaseSet> leaseSet,
			const i2p::data::BlindedRenewal * renewal = nullptr);
		void UpdateCurrentRemoteLease (bool expired = false);

		using ReceiveClock = std::chrono::steady_clock;
		template <typename Buffer, typename ReceiveHandler>
		void WaitForReceive (const Buffer & buffer, ReceiveHandler && handler, ReceiveClock::time_point receiveDeadline);

		template <typename Buffer, typename ReceiveHandler>
		void HandleReceiveTimer (const boost::system::error_code & ecode, Buffer & buffer, ReceiveHandler && handler,
			ReceiveClock::time_point receiveDeadline);

		// Closing still drains data. Once FIN or RESET is issued,
		// already-ready timers must not restart packet processing.
		bool CanRunSendTimers () const
		{
			const auto status = m_Status.load ();
			return status == eStreamStatusNew || status == eStreamStatusOpen || status == eStreamStatusClosing;
		}
		void ScheduleSend ();
		void HandleSendTimer (const boost::system::error_code & ecode);
		void ScheduleResend ();
		void HandleResendTimer (const boost::system::error_code & ecode, uint64_t generation);
		void ResendPacket ();
		bool IsInitialSynPending () const;
		void CancelAck ();
		void ScheduleDelayedAck ();
		void ScheduleAck (int timeout);
		void ArmAck (std::chrono::milliseconds timeout);
		void HandleAckSendTimer (const boost::system::error_code & ecode, uint64_t generation);

		void LimitJavaWindow ();
		void UpdatePacingTime ();
		void ProcessWindowDrop ();
		void ResetWindowSize ();
		void CancelRemoteLeaseChange ();

	private:
		boost::asio::io_context & m_Service;
		uint32_t m_SendStreamID, m_RecvStreamID;
		// The next sequence can be one past the wire maximum.
		// Zero is reserved for SYN and plain ACK packets.
		uint64_t m_SequenceNumber;
		std::atomic<bool> m_Established { false };
		uint64_t m_DropWindowDelaySequenceNumber;
		uint32_t m_TunnelsChangeSequenceNumber;
		// All four wire bytes are unsigned, including the high bit. Keep
		// -1 for a pending SYN and the one-past-last value out of band.
		int64_t m_LastReceivedSequenceNumber;
		int64_t m_PreviousReceivedSequenceNumber;
		int64_t m_LastConfirmedReceivedSequenceNumber; // for limit inbound speed
		std::atomic<StreamStatus> m_Status;
		bool m_IsIncoming, m_IsAckSendScheduled, m_IsNAcked, m_IsFirstACK, m_IsResendNeeded, m_IsFirstRttSample,
			m_IsSendTime, m_IsWinDropped, m_IsChoking2, m_IsChoking3, m_IsClientChoked, m_IsClientChoked2,
			m_IsTimeOutResend, m_IsImmediateAckRequested, m_IsRemoteLeaseChangeInProgress, m_IsBufferEmpty,
			m_IsJavaClient, m_DontSign, m_IsResetReceived = false, m_IsRequestingLeaseSet = false;
		// Keep the destination alive: timer, receive and send handlers can
		// still run after the owner removed it from its map, and every one of
		// them reaches the destination or its packet pools through the
		// reference below.
		std::shared_ptr<StreamingDestination> m_LocalDestinationOwner;
		StreamingDestination & m_LocalDestination;
		// own reference: the stream may outlive the destination's map entry
		i2p::util::AtomicSharedPtr<const i2p::data::IdentityEx> m_RemoteIdentity;
		// The peer's initial signed SYN pins the connection verifier.
		std::shared_ptr<const i2p::crypto::Verifier> m_TransientVerifier;
		std::shared_ptr<const i2p::data::LeaseSet> m_RemoteLeaseSet;
		bool m_RequireBlinded = false;
		uint64_t m_LeaseSetRequestGeneration = 0;
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> m_RoutingSession;
		// A second stream or another client protocol can replace the
		// snapshot at any time. Only retire the one we observed.
		std::weak_ptr<const i2p::garlic::GarlicRoutingPath> m_ObservedPath;
		std::shared_ptr<const i2p::data::Lease> m_CurrentRemoteLease;
		std::shared_ptr<const i2p::data::Lease> m_NextRemoteLease;
		std::shared_ptr<i2p::tunnel::OutboundTunnel> m_CurrentOutboundTunnel;
		std::list<Packet *> m_ReceiveQueue;
		size_t m_SizeToReceive; // before invoke AsyncReceive handler
		uint64_t m_ReceiveGeneration = 0;
		uint64_t m_AckGeneration = 0;
		uint64_t m_ImmediateAckGeneration = 0;
		uint64_t m_ResendGeneration = 0;
		bool m_ReceiveWasReset = false;
		std::set<Packet *, PacketCmp> m_SavedPackets;
		std::list<Packet *> m_SentPackets;
		std::list<Packet *> m_NACKedPackets;
		boost::asio::steady_timer m_ReceiveTimer, m_SendTimer, m_ResendTimer, m_AckSendTimer;
		std::atomic<size_t> m_NumSentBytes, m_NumReceivedBytes;
		std::atomic<uint16_t> m_Port, m_LocalPort;

		SendBufferQueue m_SendBuffer;
		bool m_PathLoss = false;
		double m_RTT, m_MinRTT, m_SlowRTT, m_FastRTT;
		float m_WindowSize, m_MaxWindowSize, m_LastWindowDropSize, m_WindowDropTargetSize;
		int m_WindowIncCounter, m_RTO, m_AckDelay, m_PrevRTTSample;
		double m_Jitter;
		uint64_t m_MinPacingTime, m_PacingTime, m_PacingTimeRem, // microseconds
			m_LastSendTime, m_LastACKRecieveTime, m_ACKRecieveInterval, m_RemoteLeaseChangeTime, m_LastWindowIncTime,
			m_LastACKRequestTime; // milliseconds
		uint64_t m_LastACKSendTime, m_PacketACKInterval, m_PacketACKIntervalRem; // microseconds
		int m_MaxNumResendAttempts, m_NumResendAttempts, m_NumPacketsToSend;
		uint64_t m_JitterAccum;
		uint64_t m_JitterDiv;
		size_t m_MTU;
		size_t m_PeerMTU = STREAMING_MTU_RATCHETS;
		size_t m_AnnouncedMTU = 0;
	};

	/// Streaming endpoint for one local port: accepts incoming SYNs,
	/// dispatches data packets to the right `Stream`, and holds the
	/// acceptor registrations.
	///
	/// `m_Streams`/`m_IncomingStreams` are guarded by `m_StreamsMutex`;
	/// the acceptor registrations, the pong handler, the admission
	/// predicate and the pending-incoming backlog are guarded by
	/// `m_AcceptorMutex` because other threads (SAM, server tunnels,
	/// tests) publish them while the service thread dispatches. A SYN is
	/// refused by the installed admission predicate before a stream object
	/// exists, so a denied peer never receives a SYNACK.
	class StreamingDestination : public std::enable_shared_from_this<StreamingDestination>
	{
	public:
		typedef std::function<void (std::shared_ptr<Stream>)> Acceptor;
		typedef std::function<void (const i2p::data::IdentHash *)> PongHandler;
		struct ProbeReply
		{
			std::array<uint8_t, 32> echo { };
			size_t size = 0;
			std::chrono::milliseconds elapsed { };
		};
		using ProbeHandler = std::function<void (std::optional<ProbeReply>)>;

		/// Destination executor only. Copy up to 32 diagnostic bytes.
		/// On admission return a cancellation capability. Complete
		/// once with an unauthenticated echo or null on timeout,
		/// cancellation or stop. Refusal has no callback.
		struct ProbeToken
		{
		};
		using ProbeHandle = std::shared_ptr<const ProbeToken>;
		ProbeHandle Probe (std::shared_ptr<const i2p::data::LeaseSet> remote, std::span<const uint8_t> echo,
			std::chrono::milliseconds timeout, ProbeHandler handler);
		/// Retire only the matching admission on this executor.
		void CancelProbe (const ProbeHandle & handle);
		// Access-filter seam: consulted for a first SYN before the stream is
		// created, so a denied peer never receives a SYNACK and never reaches
		// an acceptor. `toPort` is the local streaming port.
		typedef std::function<StreamAdmission (const i2p::data::IdentHash & peer, uint16_t toPort)> AdmissionPredicate;
		// Identifies one armed one-shot acceptor so a caller can unlink
		// exactly that registration (AcceptStream's timeout) without
		// disturbing the acceptors other clients armed.
		typedef uint64_t AcceptorToken;

		// Outcome of the SYN admission policy. The packet path uses it to
		// decide between accepting, dropping a duplicate and answering with a
		// RESET.
		enum class SynAdmission
		{
			eAccept,
			eDuplicate, // an incoming stream with this receiveStreamID is live
			eRecentlyClosed, // the peer retransmitted a SYN for a finished stream
			eOverLimit, // concurrent stream cap
			eBacklogFull, // pending incoming backlog is full
			eThrottled, // per-peer/total connection throttle
			eAccessListDenied, // destination/session whitelist denied
			eBlackListDenied // destination/session or global blacklist denied
		};

		// Outcome of the SYN admission policy with its reason class.
		struct SynAdmissionDecision
		{
			SynAdmission admission = SynAdmission::eAccept;
			StreamRejectionReason reason = StreamRejectionReason::eNone;
			uint32_t retryAfter = 0;
			bool dropOverLimit = false;
		};

		StreamingDestination (
			std::shared_ptr<i2p::client::ClientDestination> owner, uint16_t localPort = 0, bool gzip = false);
		~StreamingDestination ();

		void Start ();
		void Stop ();

		/// Registration fails atomically with RegistrationError on a reserved
		/// or occupied ID; allocation/provider failures propagate unchanged.
		struct RegistrationError final : std::runtime_error
		{
			RegistrationError ()
				: std::runtime_error ("stream registration refused")
			{
			}
		};
		/// Register a new stream only for a current, routable LeaseSet.
		/// Return null on stale input or refused local admission.
		std::shared_ptr<Stream> CreateNewOutgoingStream (
			std::shared_ptr<const i2p::data::LeaseSet> remote, int port = 0);
		void SendPing (std::shared_ptr<const i2p::data::LeaseSet> remote, uint16_t fromPort = 0, uint16_t toPort = 0);
		void DeleteStream (std::shared_ptr<Stream> stream);
		bool DeleteStream (uint32_t recvStreamID);
		size_t GetNumStreams () const
		{
			std::lock_guard<std::mutex> l (m_StreamsMutex);
			return m_Streams.size ();
		};
		// Replaces the persistent acceptor and returns the previous one, so
		// the caller owns exactly the registration it displaced and cannot
		// silently disable another tunnel's acceptor without knowing about
		// it.
		Acceptor SetAcceptor (const Acceptor & acceptor);
		// Installs a persistent acceptor and returns the non-zero
		// ownership token identifying it. An empty acceptor clears the
		// current registration and returns zero. Copy and dispatch-post
		// failures leave the previous acceptor and token untouched; a
		// displaced callback, when requested, is returned outside the
		// lock. Replacing or clearing an acceptor clears any owner-scoped
		// policy that was installed for the displaced persistent owner.
		AcceptorToken SetAcceptorWithToken (const Acceptor & acceptor, Acceptor * replaced = nullptr);
		// Snapshot of the current persistent acceptor, if any.
		Acceptor GetAcceptor () const;
		// Current persistent acceptor token, or zero when none is
		// installed.
		AcceptorToken GetAcceptorToken () const;
		// Remove every armed acceptor (one-shot registrations first, then the
		// persistent one). Each registration is completed with nullptr so a
		// waiter such as a SAM socket cannot hang forever.
		void ResetAcceptor ();
		bool IsAcceptorSet () const;
		// Installs or clears the SYN admission predicate. The predicate is
		// copied out under the registration lock and invoked without any
		// streaming lock held, so it may take its own (filter) lock safely.
		// Stateful interval filters require authentication before
		// the peer's attempt history can change.
		void SetAdmissionPredicate (const AdmissionPredicate & predicate, bool authenticate = false);
		void ResetAdmissionPredicate ();
		bool IsAdmissionPredicateSet () const;
		/// Optional HTTP overload responder. The immutable callback
		/// validates peer and port after SYN authentication. Clearing
		/// it disables HTTP for subsequent attempts.
		using HTTPRejectionPredicate = std::function<bool (const i2p::data::IdentHash &, uint16_t)>;
		/// Owner-scoped policy published atomically with a persistent
		/// acceptor token. An empty predicate clears that predicate; a
		/// missing rejection action removes the per-port override.
		struct AcceptorPolicy
		{
			std::optional<StreamAdmission> rejectionAction;
			HTTPRejectionPredicate httpAllow;
			HTTPRejectionConfig httpConfig;
			AdmissionPredicate admission;
			bool authenticateAdmission = false;
		};
		// Atomically publishes owner-scoped policy only while `token`
		// still identifies the current persistent acceptor. Returns false
		// and leaves the successor's policy untouched when the token is
		// stale. Copies are prepared before locking and no callback runs
		// locked.
		bool SetAcceptorPolicy (AcceptorToken token, const AcceptorPolicy & policy);
		// Atomically installs a persistent acceptor and publishes its
		// owner-scoped policy under one lock, closing the SYN admission
		// window between callback replacement and policy replacement.
		// Copy and dispatch-post failures leave the previous acceptor,
		// token and policy untouched.
		AcceptorToken SetAcceptorWithPolicy (
			const Acceptor & acceptor, const AcceptorPolicy & policy, Acceptor * replaced = nullptr);
		void SetHTTPRejectionPredicate (HTTPRejectionPredicate allow, bool unavailable = false);
		void SetHTTPRejectionPredicate (HTTPRejectionPredicate allow, const HTTPRejectionConfig & config);
		void ResetHTTPRejectionPredicate () { SetHTTPRejectionPredicate ({ }); }
		bool IsHTTPRejectionPredicateSet () const;
		// Fallback action for a refused SYN. Java
		// i2ptunnel's `limitAction` selects `drop` (silence) or `reset` (one
		// signed RESET); the default keeps the historical RESET. Explicit
		// calls override the destination/session baseline for this port.
		void SetRejectionAction (StreamAdmission action);
		void ResetRejectionAction ();
		StreamAdmission GetRejectionAction () const;
		// Destination/session policy installed by ClientDestination from
		// i2cp.enableAccessList/i2cp.enableBlackList/i2cp.accessList and
		// i2p.streaming.limitAction. Per-port overrides still win.
		void SetAccessPolicy (std::shared_ptr<const StreamingAccessPolicy> policy);
		void ResetAccessPolicy ();
		std::shared_ptr<const StreamingAccessPolicy> GetAccessPolicy () const;
		void SetDestinationRejectionPolicy (const StreamingRejectionPolicy & policy);
		void ResetDestinationRejectionPolicy ();
		StreamingRejectionPolicy GetDestinationRejectionPolicy () const;
		// Arms a one-shot acceptor and returns its registration token. The
		// registration owns every object it needs, so a late invocation after
		// the caller gave up cannot touch a dead stack frame. Zero means
		// no registration was published, including a failed dispatch post.
		AcceptorToken AcceptOnce (const Acceptor & acceptor);
		// Unlinks one armed registration or revokes the persistent
		// acceptor only when `token` identifies the current owner. A
		// persistent removal completes its callback with nullptr outside
		// the lock. Returns false when the token was consumed, removed or
		// replaced, so the caller knows a delivery may be in flight.
		bool RemoveAcceptor (AcceptorToken token);
		// Persistent revocation with optional owner-policy clearing in
		// one critical section. A stale token changes nothing, including
		// the successor's admission, HTTP and rejection policy. When
		// `clearOwnerPolicy` is false an owner-scoped policy remains
		// installed until ResetAcceptor() or a later acceptor replaces
		// it; those paths never let a new owner inherit it.
		bool RemoveAcceptor (AcceptorToken token, bool clearOwnerPolicy);
		// Blocking accept for the C API. On timeout this unlinks exactly its
		// own registration (RemoveAcceptor), so other armed acceptors keep
		// working; the wait state lives on the heap and outlives the caller's
		// frame.
		std::shared_ptr<Stream> AcceptStream (int timeout = 0); // sync
		void SetPongHandler (const PongHandler & handler);
		void ResetPongHandler ();

		std::shared_ptr<i2p::client::ClientDestination> GetOwner () const { return m_Owner; };
		void SetOwner (std::shared_ptr<i2p::client::ClientDestination> owner);
		uint16_t GetLocalPort () const { return m_LocalPort; };

		void HandleDataMessagePayload (
			const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from);
		// SAM 3.2 incoming stream port reporting; fromPort is the peer source
		// port, toPort is the destination port selected by the Data message.
		void HandleDataMessagePayload (uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len,
			i2p::garlic::ECIESX25519AEADRatchetSession * from);
		std::shared_ptr<I2NPMessage> CreateDataMessage (const uint8_t * payload, size_t len, uint16_t toPort,
			bool checksum = true, bool gzip = false, std::optional<uint16_t> replyPort = std::nullopt);

		Packet * NewPacket () { return m_PacketsPool.Acquire (); }
		void DeletePacket (Packet * p) { return m_PacketsPool.Release (p); }
		uint32_t GetRandom ();

	private:
		void HandleNextPacket (Packet * packet);
		// Saved packet admission, draining and expiry run on the owner service.
		// Every helper consumes ownership before any fallible work.
		struct SavedPacketBatch
		{
			SavedPacketBatch (boost::asio::io_context & service, uint16_t from, uint16_t to)
				: expiry (service)
				, remotePort (from)
				, localPort (to)
			{
			}
			std::list<std::unique_ptr<Packet>> packets;
			boost::asio::steady_timer expiry;
			const uint16_t remotePort, localPort;
		};
		void SaveIncomingPacket (uint32_t receiveStreamID, std::unique_ptr<Packet> packet);
		void DrainSavedPackets (uint32_t receiveStreamID, Stream & stream);
		void ExpireSavedPackets (uint32_t receiveStreamID, const std::weak_ptr<SavedPacketBatch> & expected,
			const boost::system::error_code & ecode);
		enum class SavedPacketCheckpoint
		{
			Batch,
			PacketNode,
			TimerWait,
			TableNode
		};
		void (*m_SavedPacketCheckpointForTesting) (SavedPacketCheckpoint) = nullptr;
		friend struct StreamingDestinationPacketTestAccess;
		friend struct StreamingRegistrationTestAccess;
		friend class i2p::client::ClientDestination;
		// A newly constructed destination may already have listeners before
		// its service runs Start. Detachment from the port map is permanent.
		enum class Lifecycle : uint8_t { Ready, Running, Stopped, Retired };
		bool IsStarted () const { return m_Lifecycle.load () == Lifecycle::Running; }
		bool CanAdmit () const
		{
			const auto state = m_Lifecycle.load ();
			return state == Lifecycle::Ready || state == Lifecycle::Running;
		}
		void Retire () { m_Lifecycle.store (Lifecycle::Retired); }
		// Both indexes commit together. The caller retains the stream while
		// rollback releases map references, so no destructor runs locked.
		void RegisterStream (const std::shared_ptr<Stream> & stream, std::optional<uint32_t> incomingID);
		bool UnregisterStream (const std::shared_ptr<Stream> & stream);
		void (*m_RegistrationCheckpointForTesting) () = nullptr;
		void (*m_AcceptorPostCheckpointForTesting) () = nullptr;
		std::shared_ptr<Stream> CreateNewIncomingStream (uint32_t receiveStreamID);
		void PostPendingDispatch ();
		void StopInternal ();
		void StartInternal ();
		void UpdateConnectionLimits ();
		// Decides and dispatches under one lock so a stream is either handed
		// to an acceptor or queued in m_PendingIncomingStreams, never lost.
		void DispatchPendingIncoming ();
		bool AddPendingIncomingStream (std::shared_ptr<Stream> stream, bool * admitted = nullptr);
		AcceptorToken ArmSyncAccept (const std::shared_ptr<SyncAcceptState> & state);
		AcceptorToken AllocateAcceptorToken ();
		void ApplyAcceptorPolicyLocked (std::shared_ptr<const AdmissionPredicate> admission, bool authenticateAdmission,
			std::shared_ptr<const HTTPRejectionPredicate> http, HTTPRejectionConfig config,
			std::optional<StreamAdmission> rejectionAction);
		void ClearAcceptorPolicyLocked ();
		// Service thread only.
		SynAdmissionDecision DecideSynAdmissionDetail (uint32_t receiveStreamID,
			i2p::garlic::ECIESX25519AEADRatchetSession * from,
			const std::optional<i2p::data::IdentHash> & peerIdentity = std::nullopt,
			const i2p::data::Tag<32> * throttleKey = nullptr);
		SynAdmission DecideSynAdmission (uint32_t receiveStreamID, i2p::garlic::ECIESX25519AEADRatchetSession * from)
		{
			return DecideSynAdmissionDetail (receiveStreamID, from).admission;
		}
		// Callers hold m_StreamsMutex. Count active incoming streams in
		// m_IncomingStreams plus active outgoing streams in m_Streams.
		// Closing, closed, reset and terminated streams release their slot.
		size_t CountActiveStreamsLocked () const;
		bool WithinConcurrentStreamLimitLocked () const;
		bool RegisterOutgoingStream (const std::shared_ptr<Stream> & stream);
		bool NoteThrottleRejection (const i2p::data::Tag<32> & peer, uint32_t retryAfter, uint64_t now);
		// Consumes `packet`, answers it with one signed RESET when it
		// authenticates, and leaves no stream behind. Returns true when a
		// RESET was built.
		bool RejectSynWithReset (Packet * packet, uint32_t receiveStreamID);
		friend class Stream;
		// Final exchanges outlive the stream, but never borrow
		// its consumer, timers, payload buffers or transport.
		// Only the destination executor mutates an exchange.
		struct FinalExchange
		{
			using Clock = std::chrono::steady_clock;
			explicit FinalExchange (boost::asio::io_context & service)
				: timer (service)
			{
			}
			boost::asio::steady_timer timer;
			Clock::time_point deadline, nextAck { };
			std::unique_ptr<Packet> fin;
			std::shared_ptr<const i2p::data::IdentityEx> peer;
			std::shared_ptr<const i2p::crypto::Verifier> verifier;
			std::weak_ptr<const i2p::data::LeaseSet> lease;
			// An expired record can still bind the renewal to a secret or
			// client authorization. Keep it only for the bounded FIN lifetime.
			std::shared_ptr<const i2p::data::LeaseSet> blinded;
			bool requireBlinded = false;
			uint16_t localPort = 0, remotePort = 0;
			uint64_t peerFinal = 0;
			int retries = 0;
			bool confirmed = false;
		};
		void RetainFinal (Stream & stream, std::unique_ptr<Packet> fin, bool peerClosed);
		void ArmFinal (const std::shared_ptr<FinalExchange> & state);
		void TickFinal (const std::shared_ptr<FinalExchange> & state, FinalExchange::Clock::time_point now);
		void HandleFinal (Packet & packet, uint16_t from, uint16_t to);
		std::shared_ptr<Stream> FinalSender (FinalExchange & state);
		bool IsRecentlyClosed (uint32_t receiveStreamID) const;
		void RememberRecentlyClosed (uint32_t receiveStreamID);
		void ClearRecentlyClosed ();
		void LogSynRejection (const char * reason, uint32_t receiveStreamID);
		// Consume a refused SYN once. Access/blacklist denials are always
		// silent. Other reasons follow the effective limitAction; a filter
		// denial carries retryAfter=0 and blocks HTTP without Retry-After.
		struct EffectiveRejectionPolicy
		{
			StreamAdmission action = StreamAdmission::eReset;
			StreamAdmission destinationAction = StreamAdmission::eReset;
			bool destinationActionConfigured = false;
			bool actionOverride = false;
			bool httpEnabled = false;
			HTTPRejectionConfig httpConfig;
			std::shared_ptr<const HTTPRejectionPredicate> allow;
		};
		EffectiveRejectionPolicy GetEffectiveRejectionPolicy () const;
		StreamRejectionReason EvaluatePeerAccess (const i2p::data::IdentHash & peer) const;
		bool HasActivePeerPolicy () const;
		bool IsEchoAllowed (const Packet & packet) const;
		void RejectSyn (Packet * packet, uint32_t receiveStreamID, const char * reason,
			StreamRejectionReason rejectionReason, uint32_t retryAfter = 0, bool dropOverLimit = false,
			StreamAdmission filterAction = StreamAdmission::eAllow, RejectionOutcome * outcome = nullptr);
		std::unique_ptr<Packet> BuildHTTPRejection (Stream & stream, Packet & syn, uint16_t port,
			const HTTPRejectionPredicate & allow, const HTTPRejectionConfig & config, uint32_t retryAfter);
		// Copies the installed predicate out of the registration lock and
		// invokes it. Returns eAllow when no predicate is installed.
		StreamAdmission EvaluateAdmission (const i2p::data::IdentHash & peer) const;
		StreamAdmission EvaluateIncoming (Packet & syn);
		StreamAdmissionDecision EvaluateIncomingDecision (Packet & syn);
		void ApplyOwnerPolicy ();
		void ScheduleConnectionCleanup ();
		void HandleConnectionCleanup (const boost::system::error_code & ecode);

	private:
		i2p::util::MemoryPool<Packet> m_PacketsPool;
		i2p::util::MemoryPool<I2NPMessageBuffer<I2NP_MAX_SHORT_MESSAGE_SIZE>> m_I2NPMsgsPool;

		std::shared_ptr<i2p::client::ClientDestination> m_Owner;
		uint16_t m_LocalPort;
		bool m_Gzip; // gzip compression of data messages
		mutable std::mutex m_StreamsMutex;
		std::unordered_map<uint32_t, std::shared_ptr<Stream>> m_Streams; // sendStreamID->stream
		std::unordered_map<uint32_t, std::shared_ptr<Stream>> m_IncomingStreams; // receiveStreamID->stream
		std::shared_ptr<Stream> m_LastStream;
		std::unordered_map<uint32_t, std::shared_ptr<FinalExchange>> m_FinalExchanges;
		struct PendingProbe
		{
			explicit PendingProbe (boost::asio::io_context & service)
				: timer (service)
			{
			}
			ProbeHandle token = std::make_shared<ProbeToken> ();
			boost::asio::steady_timer timer;
			std::chrono::steady_clock::time_point start;
			ProbeReply reply;
			i2p::data::IdentHash peer;
			ProbeHandler handler;
		};
		std::unordered_map<uint32_t, std::shared_ptr<PendingProbe>> m_Probes;
		// Destination service thread only. No path retention.
		std::unordered_map<i2p::data::IdentHash, PathEstimate> m_PathEstimates;
		void RecordPath (const Stream & stream);
		void SeedPath (Stream & stream);
		void ForgetPath (const Stream & stream);
		void MatchProbe (uint32_t id, const i2p::data::IdentHash * peer, std::span<const uint8_t> echo);
		void FinishProbe (uint32_t id, const ProbeHandle & token, bool matched);
		std::atomic<size_t> m_ExpiredCloses { 0 };
		uint16_t m_LastFromPort = 0, m_LastToPort = 0;
		// Guards the acceptor registrations, the pong handler and the pending
		// incoming queue; all of them are published or cleared from threads
		// other than the destination service.
		mutable std::mutex m_AcceptorMutex;
		struct AcceptorRegistration
		{
			AcceptorToken id;
			Acceptor acceptor;
		};
		Acceptor m_Acceptor;
		AcceptorToken m_AcceptorToken = 0;
		bool m_AcceptorPolicyOwned = false;
		std::shared_ptr<const AdmissionPredicate> m_AdmissionPredicate;
		bool m_AuthenticateAdmission = false;
		std::shared_ptr<const HTTPRejectionPredicate> m_HTTPRejection;
		HTTPRejectionBudget m_HTTPBudget;
		HTTPRejectionConfig m_HTTPConfig;
		std::shared_ptr<const StreamingAccessPolicy> m_AccessPolicy;
		StreamAdmission m_RejectionAction { StreamAdmission::eReset };
		bool m_RejectionActionOverride = false;
		StreamingRejectionPolicy m_DestinationRejectionPolicy;
		struct ThrottleRejectionWindow
		{
			uint32_t count = 0;
			uint64_t start = 0;
			uint32_t windowSeconds = 0;
		};
		// Service-thread-only bounded per-peer over-limit response count.
		// Source diversity is bounded by MAX_OVER_LIMIT_PEERS; the
		// per-port HTTPRejectionBudget remains the hard reply cap.
		std::unordered_map<i2p::data::Tag<32>, ThrottleRejectionWindow> m_OverLimitPeers;
		std::vector<AcceptorRegistration> m_ArmedAcceptors; // back() is the newest
		std::shared_ptr<const PongHandler> m_PongHandler;
		std::atomic<AcceptorToken> m_NextAcceptorToken { 1 };
		struct PendingIncoming
		{
			std::shared_ptr<Stream> stream;
			std::chrono::steady_clock::time_point deadline;
		};
		std::list<PendingIncoming> m_PendingIncomingStreams;
		boost::asio::steady_timer m_PendingIncomingTimer;
		boost::asio::steady_timer m_ConnectionCleanupTimer;
		std::atomic<Lifecycle> m_Lifecycle { Lifecycle::Ready };
		std::atomic<uint64_t> m_RunGeneration { 0 };
		uint64_t m_PendingGeneration = 0;
		bool m_InStop = false;
		std::unordered_map<uint32_t, std::shared_ptr<SavedPacketBatch>>
			m_SavedPackets; // receiveStreamID->owning batch, arrived before SYN
		mutable std::mutex m_RecentlyClosedMutex;
		mutable std::unordered_map<uint32_t, uint64_t> m_RecentlyClosed; // receiveStreamID->seconds
		std::atomic<size_t> m_NumRejectionResets { 0 };
		uint64_t m_LastSynRejectLogTime = 0; // in milliseconds
		uint32_t m_NumSuppressedSynRejects = 0;

		uint64_t m_LastCleanupTime; // in seconds
		std::shared_ptr<StreamingConnectionThrottle> m_ConnectionThrottle;

	public:
		i2p::data::GzipInflator m_Inflator;
		i2p::data::GzipDeflator m_Deflator;

		// for administrative views
		const decltype (m_Streams) & GetStreams () const { return m_Streams; };

		// copy for other threads, unlike GetStreams which hands out the map
		// itself
		std::vector<std::shared_ptr<const Stream>> GetStreamsList ();

		// --- deterministic test seams
		// ----------------------------------------- Run the real
		// admission/policy helpers without constructing a signed streaming
		// packet, so the state transitions stay testable in isolation.
		SynAdmission AdmitSynForTesting (uint32_t receiveStreamID)
		{
			return DecideSynAdmission (receiveStreamID, nullptr);
		}
		void RememberRecentlyClosedForTesting (uint32_t receiveStreamID) { RememberRecentlyClosed (receiveStreamID); }
		size_t GetNumRecentlyClosedForTesting () const;
		/// Count unanswered closes that reached their hard deadline.
		size_t ExpiredCloses () const { return m_ExpiredCloses.load (); }
		size_t GetNumRejectionResetsForTesting () const { return m_NumRejectionResets.load (); }
		size_t GetNumPendingIncomingForTesting () const;
		size_t GetNumArmedAcceptorsForTesting () const;
		// Hands an already-created stream to the acceptor/pending dispatch,
		// as the SYN path does. Returns false when the backlog is full.
		bool OfferIncomingStreamForTesting (std::shared_ptr<Stream> stream)
		{
			return AddPendingIncomingStream (std::move (stream));
		}
		// Arms the same registration AcceptStream uses, without waiting.
		AcceptorToken StartSyncAcceptForTesting (const std::shared_ptr<SyncAcceptState> & state)
		{
			return ArmSyncAccept (state);
		}
		// Removes and returns one armed registration so a test can prove that
		// a late invocation after cancellation has no effect.
		Acceptor TakeArmedAcceptorForTesting (AcceptorToken token);
		// Builds (and counts) the one-shot RESET a rejected SYN receives
		// without requiring a signed SYN packet.
		bool BuildRejectionResetForTesting (uint32_t receiveStreamID);
		/// Borrow a SYN and return the signed one-shot response
		/// without network delivery or stream registration.
		std::unique_ptr<Packet> BuildHTTPRejectionForTesting (Packet & syn, uint16_t port,
			const HTTPRejectionPredicate & allow, bool unavailable = false, uint32_t retryAfter = 60);
		std::unique_ptr<Packet> BuildHTTPRejectionForTesting (Packet & syn, uint16_t port,
			const HTTPRejectionPredicate & allow, const HTTPRejectionConfig & config, uint32_t retryAfter = 60);
		// Runs the installed admission predicate exactly as the SYN path
		// does.
		StreamAdmission EvaluateIncomingForTesting (Packet & syn) { return EvaluateIncoming (syn); }
		StreamAdmissionDecision EvaluateIncomingDecisionForTesting (Packet & syn)
		{
			return EvaluateIncomingDecision (syn);
		}
		StreamAdmission EvaluateAdmissionForTesting (const i2p::data::IdentHash & peer) const
		{
			return EvaluateAdmission (peer);
		}
		StreamRejectionReason EvaluateAccessForTesting (const i2p::data::IdentHash & peer) const
		{
			return EvaluatePeerAccess (peer);
		}
		SynAdmissionDecision EvaluateSynAdmissionForTesting (
			uint32_t receiveStreamID, const i2p::data::IdentHash & peer, const i2p::data::Tag<32> & remoteKey)
		{
			return DecideSynAdmissionDetail (receiveStreamID, nullptr, peer, &remoteKey);
		}
		bool IsEchoAllowedForTesting (const Packet & packet) const { return IsEchoAllowed (packet); }
		void HandleNextPacketForTesting (Packet * packet) { HandleNextPacket (packet); }
		// Applies the denial side effects of the SYN path for a denied peer:
		// a silent drop keeps the stream set and the reset counter untouched,
		// a reset increments the counter and remembers the connection as
		// closed. No stream is ever created or offered to an acceptor.
		StreamAdmission ApplyAdmissionForTesting (uint32_t receiveStreamID, const i2p::data::IdentHash & peer);
		// Applies the configured rejection action for a limit rejection.
		StreamAdmission ApplyRejectionActionForTesting (uint32_t receiveStreamID);
		// Runs the real rejection wire path for a reason class and returns
		// the observed outcome. When HTTP is selected the bounded response
		// payload is captured for inspection.
		RejectionOutcome RejectSynWithReasonForTesting (Packet & syn, uint32_t receiveStreamID,
			StreamRejectionReason reason, uint32_t retryAfter = 0, bool dropOverLimit = false,
			StreamAdmission filterAction = StreamAdmission::eAllow);
		// Registers an extra local stream so tests can reach the concurrent
		// stream cap without a live peer.
		std::shared_ptr<Stream> CreateStreamForTesting () { return CreateNewIncomingStream (GetRandom ()); }
		// Creates an outgoing stream through the same shared cap as
		// CreateNewOutgoingStream; nullptr means the cap was reached.
		std::shared_ptr<Stream> CreateOutgoingStreamForTesting ();
		void SetLastPortsForTesting (uint16_t from, uint16_t to)
		{
			m_LastFromPort = from;
			m_LastToPort = to;
		}
		// Runs the real SYN rejection path with a pool-owned copy of syn.
		void RejectSynForTesting (
			Packet & syn, uint32_t receiveStreamID, uint32_t retryAfter = 0, bool dropOverLimit = false);
		bool RecordThrottleRejectionForTesting (const i2p::data::Tag<32> & peer, uint32_t retryAfter, uint64_t now)
		{
			return NoteThrottleRejection (peer, retryAfter, now);
		}
		// Runs the real teardown on the calling thread so a test can release
		// the pending backlog (and break the destination/stream ownership
		// cycle) without starting an io thread.
		void StopForTesting () { StopInternal (); }
	};

	//-------------------------------------------------

	template <typename Buffer, typename ReceiveHandler>
	void Stream::AsyncReceive (const Buffer & buffer, ReceiveHandler && handler, int timeout, size_t minSize)
	{
		auto s = shared_from_this ();
		const auto receiveDeadline = ReceiveClock::now () + std::chrono::seconds (std::max (timeout, 0));
		boost::asio::post (m_Service,
			[s, buffer, handler = std::forward<ReceiveHandler> (handler), receiveDeadline, minSize] () mutable
			{
				if (!buffer.size ())
				{
					handler (boost::system::error_code (), 0);
					return;
				}
				if (!buffer.data ())
				{
					handler (boost::asio::error::make_error_code (boost::asio::error::invalid_argument), 0);
					return;
				}
				s->Cancel ();
				s->m_SizeToReceive = std::min<size_t> (minSize, buffer.size ());
				if (!s->m_ReceiveQueue.empty ()
					|| (s->m_Status.load () != eStreamStatusNew && s->m_Status.load () != eStreamStatusOpen))
					s->HandleReceiveTimer (boost::asio::error::make_error_code (boost::asio::error::operation_aborted),
						buffer, std::move (handler), receiveDeadline);
				else
					s->WaitForReceive (buffer, std::move (handler), receiveDeadline);
			});
	}

	template <typename Buffer, typename ReceiveHandler>
	void Stream::WaitForReceive (const Buffer & buffer, ReceiveHandler && handler, ReceiveClock::time_point receiveDeadline)
	{
		// Owner queue delays and lease refresh work count against the
		// original timeout. A late intermediate tick cannot extend it.
		m_ReceiveTimer.expires_at (
			std::min (receiveDeadline, ReceiveClock::now () + std::chrono::seconds (MAX_RECEIVE_TIMEOUT)));
		m_ReceiveTimer.async_wait (
			[s = shared_from_this (), buffer, handler = std::forward<ReceiveHandler> (handler),
				generation = m_ReceiveGeneration, receiveDeadline] (const boost::system::error_code & ec) mutable
			{
				if (generation != s->m_ReceiveGeneration)
				{
					handler (boost::asio::error::make_error_code (boost::asio::error::operation_aborted), 0);
					return;
				}
				s->HandleReceiveTimer (ec, buffer, std::move (handler), receiveDeadline);
			});
	}

	template <typename Buffer, typename ReceiveHandler>
	void Stream::HandleReceiveTimer (const boost::system::error_code & ecode, Buffer & buffer, ReceiveHandler && handler,
		ReceiveClock::time_point receiveDeadline)
	{
		// Expiry can already be queued when the final packet or RESET
		// cancels the timer. Inspect stream state even on timer success.
		const auto status = m_Status.load ();
		const bool terminal = status != eStreamStatusOpen && status != eStreamStatusNew;
		const bool expired = ReceiveClock::now () >= receiveDeadline;
		if (ecode == boost::asio::error::operation_aborted || terminal
			|| (!m_ReceiveQueue.empty () && (!m_SizeToReceive || expired)))
		{
			m_SizeToReceive = 0;
			const size_t received = ConcatenatePackets (reinterpret_cast<uint8_t *> (buffer.data ()), buffer.size ());
			if (received > 0)
				handler (boost::system::error_code (), received);
			else
			{
				// Half-close semantics: bytes that were already queued above stay
				// readable, and only an empty read reports the connection state.
				// The mapping is deliberate: a CLOSE is an orderly end of stream
				// (eof) and a RESET is connection_reset, exactly like a socket,
				// while operation_aborted means the read itself was cancelled.
				boost::system::error_code retCode;
				switch (status)
				{
				case eStreamStatusClosed:
				case eStreamStatusTerminated:
					if (m_ReceiveWasReset)
						retCode = boost::asio::error::make_error_code (boost::asio::error::connection_reset);
					else
						retCode = boost::asio::error::make_error_code (boost::asio::error::eof);
					break;
				case eStreamStatusReset:
					retCode = boost::asio::error::make_error_code (boost::asio::error::connection_reset);
					break;
				case eStreamStatusNew:
					retCode = boost::asio::error::make_error_code (boost::asio::error::not_connected);
					break;
				default: retCode = boost::asio::error::make_error_code (boost::asio::error::operation_aborted);
				}
				handler (retCode, 0);
			}
		}
		else if (ecode || expired)
		{
			m_SizeToReceive = 0;
			handler (ecode ? ecode : boost::asio::error::make_error_code (boost::asio::error::timed_out), 0);
		}
		else
		{
			// Rearm before refreshing leases. A synchronous close during
			// the refresh must wake this same read.
			WaitForReceive (buffer, std::forward<ReceiveHandler> (handler), receiveDeadline);
			SendUpdatedLeaseSet ();
		}
	}
}
}
#endif

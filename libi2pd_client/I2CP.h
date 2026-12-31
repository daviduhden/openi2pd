/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2CP.
 *
 * Declares the I2CP server, the per-connection session state machine
 * and the destination adapter that exposes a client-managed destination
 * to the streaming and datagram layers.
 *
 */

#ifndef I2CP_H__
#define I2CP_H__

#include <inttypes.h>
#include <string>
#include <string_view>
#include <memory>
#include <atomic>
#include <array>
#include <bitset>
#include <chrono>
#include <limits>
#include <mutex>
#include <thread>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>
#include <utility>
#include <boost/asio.hpp>
#include "util.h"
#include "Destination.h"
#include "SecureBytes.h"
#include "Streaming.h"
#include "CryptoKey.h"
#include "LocalClientAuth.h"
#include "LocalClientTLS.h"

namespace i2p
{
namespace client
{
	const uint8_t I2CP_PROTOCOL_BYTE = 0x2A;
	const size_t I2CP_SESSION_BUFFER_SIZE = 4096;
	const size_t I2CP_MAX_MESSAGE_LENGTH = 65535;
	const size_t I2CP_MAX_SEND_QUEUE_SIZE = 1024 * 1024; // in bytes, 1M
	inline constexpr size_t I2CP_MAX_RECEIVE_RECORDS = 64;
	inline constexpr size_t I2CP_MAX_RECEIVE_BYTES = 1024 * 1024;
	inline constexpr auto I2CP_RECEIVE_LIFETIME = std::chrono::seconds (60);
	const int I2CP_LEASESET_CREATION_TIMEOUT = 10; // in seconds
	// Java ClientConnectionRunner.MAX_LEASE_FAILS: consecutive failed
	// local LeaseSet requests before terminating the session.
	const uint32_t I2CP_MAX_LEASE_FAILS = 5;
	// Bounded exponential retry delays after a request timeout. The
	// first rerequest waits one second and the cap is 30 seconds.
	const int I2CP_LEASESET_RETRY_DELAY = 1; // in seconds
	const int I2CP_LEASESET_RETRY_MAX_DELAY = 30; // in seconds
	// An installed local LeaseSet within this window is refreshed even
	// if the requested tunnels are unchanged.
	const uint64_t I2CP_LEASESET_REFRESH_MARGIN_MS = 2 * 60 * 1000;
	const int I2CP_DESTINATION_READINESS_CHECK_INTERVAL = 5; // in seconds
	const int I2CP_SESSION_ACK_REQUEST_INTERVAL = 12100; // in milliseconds
	// Per-message delivery correlation. One session may have at most this
	// many unsettled messages; each entry has one bounded timer and is
	// removed on ACK, timeout, stop or destruction.
	inline constexpr size_t I2CP_MAX_PENDING_DELIVERIES = 256;
	inline constexpr uint64_t I2CP_DEFAULT_DELIVERY_TIMEOUT_MS = 60000;

	// Read deadlines for the control plane. The handshake deadline covers
	// the protocol byte and the first message; the body deadline covers a
	// declared payload and a partially received header. An established
	// connection that sends nothing is idle (clients keep the socket open
	// between messages), so waiting for the first header byte of a later
	// message is not bounded here; the connection and session caps bound
	// how many such sockets exist.
	const int I2CP_HANDSHAKE_TIMEOUT = 30; // in seconds
	const int I2CP_BODY_TIMEOUT = 30; // in seconds

	// Admission bounds for the I2CP control plane. The reference router
	// admits 50 concurrent I2CP client connections; a configured value is
	// clamped to a hard ceiling so a hostile or mistaken configuration
	// cannot exhaust the process' descriptor and session budget.
	const size_t I2CP_MAX_CONNECTIONS_DEFAULT = 50;
	const size_t I2CP_MAX_CONNECTIONS_LIMIT = 2048;
	const size_t I2CP_MAX_SESSIONS_DEFAULT = 512;
	const size_t I2CP_MAX_SESSIONS_LIMIT = 4096;
	// ClientConnectionRunner admits a primary plus four subsessions.
	inline constexpr size_t I2CP_MAX_SUBSESSIONS = 4;

	// Pure, socket-free admission policy. A configuration value of 0 means
	// "use the default"; anything above the hard limit is clamped. Pinned
	// by the I2CP tests so the counters and the policy cannot drift apart.
	struct I2CPAdmissionPolicy
	{
		size_t maxConnections = I2CP_MAX_CONNECTIONS_DEFAULT;
		size_t maxSessions = I2CP_MAX_SESSIONS_DEFAULT;

		bool AcceptConnection (size_t currentConnections) const { return currentConnections < maxConnections; }
		bool AcceptSession (size_t currentSessions) const { return currentSessions < maxSessions; }
	};
	I2CPAdmissionPolicy MakeI2CPAdmissionPolicy (size_t configuredConnections, size_t configuredSessions);

	// I2CP GetDate client version state is bounded by the one-byte
	// length prefix on the wire. The comparator mirrors Java
	// VersionComparator and only considers these bytes.
	inline constexpr size_t I2CP_MAX_CLIENT_VERSION_LENGTH = 255;
	/// Compare client version strings with Java VersionComparator
	/// ordering: '.', '_' and '-' separate components, non-digits
	/// inside a component are skipped, digitless components are
	/// ignored, and a string that ends first sorts before one with
	/// trailing characters. Numeric overflow sorts negative fail-closed
	/// (selecting the legacy format). Returns -1, 0 or 1. Inputs longer
	/// than 255 bytes are truncated to that bound.
	int CompareI2CPClientVersion (std::string_view lhs, std::string_view rhs);
	/// Java sends RequestLeaseSet (21) below client version 0.9.7 and
	/// RequestVariableLeaseSet (37) at or above it. An absent or empty
	/// version selects the legacy format.
	bool I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> version);

	/// I2CP message header: four-byte big-endian payload length followed
	/// by a one-byte type. The connection begins with I2CP_PROTOCOL_BYTE
	/// before any such header. See https://i2p.net/en/docs/specs/i2cp/.
	const size_t I2CP_HEADER_LENGTH_OFFSET = 0;
	const size_t I2CP_HEADER_TYPE_OFFSET = I2CP_HEADER_LENGTH_OFFSET + 4;
	const size_t I2CP_HEADER_SIZE = I2CP_HEADER_TYPE_OFFSET + 1;

	const uint8_t I2CP_GET_DATE_MESSAGE = 32;
	const uint8_t I2CP_SET_DATE_MESSAGE = 33;
	const uint8_t I2CP_CREATE_SESSION_MESSAGE = 1;
	const uint8_t I2CP_RECONFIGURE_SESSION_MESSAGE = 2;
	const uint8_t I2CP_SESSION_STATUS_MESSAGE = 20;
	const uint8_t I2CP_DESTROY_SESSION_MESSAGE = 3;
	const uint8_t I2CP_REQUEST_LEASESET_MESSAGE = 21;
	const uint8_t I2CP_REQUEST_VARIABLE_LEASESET_MESSAGE = 37;
	const uint8_t I2CP_CREATE_LEASESET_MESSAGE = 4;
	const uint8_t I2CP_CREATE_LEASESET2_MESSAGE = 41;
	const uint8_t I2CP_BLINDING_INFO_MESSAGE = 42;
	const uint8_t I2CP_SEND_MESSAGE_MESSAGE = 5;
	const uint8_t I2CP_RECEIVE_BEGIN_MESSAGE = 6;
	const uint8_t I2CP_RECEIVE_END_MESSAGE = 7;
	const uint8_t I2CP_SEND_MESSAGE_EXPIRES_MESSAGE = 36;
	const uint8_t I2CP_MESSAGE_PAYLOAD_MESSAGE = 31;
	const uint8_t I2CP_MESSAGE_STATUS_MESSAGE = 22;
	const uint8_t I2CP_HOST_LOOKUP_MESSAGE = 38;
	const uint8_t I2CP_HOST_REPLY_MESSAGE = 39;
	const uint8_t I2CP_DEST_LOOKUP_MESSAGE = 34;
	const uint8_t I2CP_DEST_REPLY_MESSAGE = 35;
	const uint8_t I2CP_GET_BANDWIDTH_LIMITS_MESSAGE = 8;
	const uint8_t I2CP_BANDWIDTH_LIMITS_MESSAGE = 23;

	/// Java MessageStatusMessage codes (MessageStatusMessage.java).
	/// 0 AVAILABLE is incoming-only; 1 SEND_ACCEPTED is the nonterminal
	/// admission notice. Every code from 2 through 23 is terminal once
	/// emitted by this router. BestEffortFailure (3) and NetworkFailure (9)
	/// are classified retryable by the Java client, but the native pending
	/// table deliberately settles each token at most once: a late ACK after
	/// BestEffortFailure is ignored. 2/5/8/9/18 are retained for wire
	/// completeness even where this router maps the cause more precisely.
	enum I2CPMessageStatus
	{
		eI2CPMessageStatusAvailable = 0,
		eI2CPMessageStatusAccepted = 1,
		eI2CPMessageStatusBestEffortSuccess = 2,
		eI2CPMessageStatusBestEffortFailure = 3,
		eI2CPMessageStatusGuaranteedSuccess = 4,
		eI2CPMessageStatusGuaranteedFailure = 5,
		eI2CPMessageStatusLocalSuccess = 6,
		eI2CPMessageStatusLocalFailure = 7,
		eI2CPMessageStatusRouterFailure = 8,
		eI2CPMessageStatusNetworkFailure = 9,
		eI2CPMessageStatusBadSession = 10,
		eI2CPMessageStatusBadMessage = 11,
		eI2CPMessageStatusBadOptions = 12,
		eI2CPMessageStatusOverflow = 13,
		eI2CPMessageStatusSendFailureExpired = 14,
		eI2CPMessageStatusExpired = eI2CPMessageStatusSendFailureExpired,
		eI2CPMessageStatusLocalLeaseSet = 15,
		eI2CPMessageStatusNoLocalTunnels = 16,
		eI2CPMessageStatusNoTunnels = eI2CPMessageStatusNoLocalTunnels,
		eI2CPMessageStatusUnsupportedEncryption = 17,
		eI2CPMessageStatusDestinationFailure = 18,
		eI2CPMessageStatusDestination = eI2CPMessageStatusDestinationFailure,
		eI2CPMessageStatusBadLeaseSet = 19,
		eI2CPMessageStatusExpiredLeaseSet = 20,
		eI2CPMessageStatusNoLeaseSet = 21,
		eI2CPMessageStatusMetaLeaseSet = 22,
		eI2CPMessageStatusLoopback = 23
	};

	/// True for every outbound code that ends a message's status sequence.
	inline constexpr bool IsI2CPTerminalMessageStatus (I2CPMessageStatus status) noexcept
	{
		return status != eI2CPMessageStatusAvailable && status != eI2CPMessageStatusAccepted;
	}

	/// Client-side retry hint only; it does not authorize a second native
	/// terminal status for the same token.
	inline constexpr bool IsI2CPRetryableMessageStatus (I2CPMessageStatus status) noexcept
	{
		return status == eI2CPMessageStatusBestEffortFailure || status == eI2CPMessageStatusNetworkFailure;
	}

	// HostReplyMessage result codes (HostReplyMessage.java, proposal 167).
	// 2-4 tell the client which client-auth material the blinded
	// destination needs before the encrypted LeaseSet2 can even be
	// decrypted.
	enum I2CPHostReplyResult : uint8_t
	{
		eI2CPHostReplySuccess = 0,
		eI2CPHostReplyFailure = 1,
		eI2CPHostReplySecretRequired = 2,
		eI2CPHostReplyKeyRequired = 3,
		eI2CPHostReplySecretAndKeyRequired = 4,
		eI2CPHostReplyDecryptionFailure = 5,
		eI2CPHostReplyLeaseSetLookupFailure = 6,
		eI2CPHostReplyLookupTypeUnsupported = 7
	};

	// Maps a stored BlindingInfo client-auth scheme onto the HostReply
	// result. authType follows BlindingInfoMessage (Java BlindData):
	// 0 none, 1 DH, 3 PSK; 2 and values above 3 are invalid. Both DH and
	// PSK carry a 32-byte auth private key, so missing material is
	// KEY_REQUIRED. A b33 secret requirement is checked by the caller
	// from the address flags; the secret string never substitutes for the
	// auth key.
	uint8_t GetI2CPHostReplyResultForAuth (uint8_t authType, bool hasUsableSecret);
	// Java LookupDestJob distinguishes missing blinding secret (result 2),
	// missing per-client auth key (result 3) and both missing (result 4).
	// requiresAuthKey reflects the b33 FLAG_AUTH; authType DH/PSK also
	// requires a usable 32-byte key. hasUsableSecret refers to the
	// i2cp.leaseSetSecret/blinding secret, not the auth key.
	uint8_t GetI2CPHostReplyResultForBlinding (
		uint8_t authType, bool requiresAuthKey, bool hasUsableAuthKey, bool requiresSecret, bool hasUsableSecret);

	// Builds a complete HOST REPLY payload (without the I2CP header). A
	// result other than success never carries an identity, and an identity
	// without a result reports the generic failure: both forms are the
	// 7-byte failure layout. The success layout is the identity followed
	// by the optional options mapping, byte-identical to the pre-existing
	// encoder.
	std::vector<uint8_t> BuildI2CPHostReplyPayload (uint32_t requestID, uint16_t sessionID,
		std::shared_ptr<const i2p::data::IdentityEx> identity, const std::vector<uint8_t> & options = { },
		uint8_t result = eI2CPHostReplySuccess);

	/// Encode a lookup from one retained, validated snapshot. A null
	/// snapshot encodes a failure without options or identity.
	std::vector<uint8_t> BuildI2CPLookupReply (uint32_t requestID, uint16_t sessionID,
		std::shared_ptr<const i2p::data::LeaseSet> leaseSet, bool withOptions, uint8_t result);

	/// Decoded SEND MESSAGE / SEND MESSAGE EXPIRES payload. Identity and
	/// payload pointers borrow the input passed to ParseI2CPSendMessage
	/// and cannot outlive it. Flags and expiration exist only in the
	/// expires form; the 48-bit expiration is epoch milliseconds, with 0
	/// meaning no expiry. Java accepts values below 24 hours as a
	/// relative interval; the helpers below apply the same compatibility
	/// rule and clamp active non-default deadlines to 8..90 seconds.
	struct I2CPSendMessageRequest
	{
		uint16_t sessionID = 0xFFFF;
		bool hasNonce = false;
		uint32_t nonce = 0;
		const uint8_t * identity = nullptr;
		size_t identityLen = 0;
		const uint8_t * payload = nullptr;
		size_t payloadLen = 0;
		uint16_t flags = 0;
		uint64_t expiration = 0;
	};

	// Pure wire parse. Returns false for a malformed request; sessionID is
	// set whenever the buffer held it and `hasNonce` records whether the
	// trailing nonce could still be located, so the caller can answer with
	// a status instead of dropping the message silently.
	bool ParseI2CPSendMessage (const uint8_t * buf, size_t len, bool withExpiration, I2CPSendMessageRequest & request);

	/**
	 * Write the length-prefixed payload of a fresh I2NP Data message.
	 * Borrows a nonnull, nonoverlapping payload and checks the message's
	 * complete geometry and remaining capacity before any write.
	 * Returns false without mutation for invalid input or insufficient
	 * space. Header publication remains the caller's responsibility.
	 */
	bool AppendI2CPDataPayload (I2NPMessage & message, const uint8_t * payload, size_t len);

	/**
	 * Build a complete bounded client frame before queue admission.
	 * Borrows payload only during this call; null is valid for zero len.
	 * Returns null for invalid input or insufficient frame capacity before
	 * allocation, copying or size addition. Allocation errors propagate.
	 * prefixLength reserves zero-filled body bytes for caller metadata;
	 * the caller must fill that metadata before publishing the frame.
	 */
	std::shared_ptr<i2p::stream::SendBuffer> CreateI2CPMessageFrame (
		uint8_t type, const uint8_t * payload, size_t len, size_t prefixLength = 0);

	enum class I2CPSendMessageCheck : uint8_t
	{
		Ok = 0,
		BadSession, // no session object for this connection / foreign session id
		BadMessage, // malformed identity, payload or nonce
		BadOptions, // reserved flags bits outside Java's defined option mask
		Expired // SEND MESSAGE EXPIRES carried an expiration in the past
	};
	I2CPSendMessageCheck CheckI2CPSendMessage (
		const I2CPSendMessageRequest & request, uint16_t ownSessionID, bool hasDestination, uint64_t nowMilliseconds);

	enum class I2CPHostLookupParse : uint8_t
	{
		Ok = 0,
		Malformed = 1,
		Unsupported = 2
	};
	/// Decoded HOST LOOKUP payload. `host` and the type-4 `identity`
	/// bytes borrow the input passed to ParseI2CPHostLookupMessage and
	/// cannot outlive it. The header fields are populated whenever the
	/// input holds the 11-byte header.
	struct I2CPHostLookupRequest
	{
		uint16_t sessionID = 0xFFFF;
		uint32_t requestID = 0;
		uint32_t timeout = 0;
		uint8_t lookupType = 0;
		bool requestOptions = false;
		bool hasHash = false;
		i2p::data::IdentHash hash { };
		bool hasHost = false;
		std::string_view host { };
		const uint8_t * identity = nullptr;
		size_t identityLen = 0;
	};
	/// Pure HOST LOOKUP type 0..4 parse and exact-length validation.
	I2CPHostLookupParse ParseI2CPHostLookupMessage (const uint8_t * buf, size_t len, I2CPHostLookupRequest & request);
	/// Java LookupDestJob deadline: zero selects the 15 s default;
	/// explicit values above 1.5 s subtract 500 ms so the reply precedes
	/// the client timeout.
	uint64_t GetI2CPHostLookupTimeoutMilliseconds (uint32_t requestTimeout);

	/// Process-wide hint counters without session identifiers.
	/// Counts refer to attempts, including a cached-path retry.
	struct I2CPDeliveryDiagnostics
	{
		uint64_t reserved, reliability, ratchetTags;
	};
	/// Independent atomic snapshots, safe on any thread.
	I2CPDeliveryDiagnostics GetI2CPDeliveryDiagnostics () noexcept;

	/// Bind per-message hints to one monotonic admission sample.
	/// Zero disables expiry. A nonzero value below 24 hours is a relative
	/// interval (Java OutboundClientMessageOneShotJob compatibility);
	/// active deadlines are clamped to 8..90 seconds. Saturation keeps
	/// finite dates distinct from the disabled sentinel.
	struct I2CPSendPolicy
	{
		using Clock = std::chrono::steady_clock;
		inline static constexpr uint64_t RelativeExpirationLimit = 24ull * 60 * 60 * 1000;
		inline static constexpr uint64_t MinimumTimeout = 8ull * 1000;
		inline static constexpr uint64_t MaximumTimeout = 90ull * 1000;
		Clock::time_point limit = Clock::time_point::max ();
		i2p::garlic::GarlicDeliveryOptions delivery { };

		static constexpr std::array<uint16_t, 16> TagCounts { 0, 2, 4, 6, 8, 12, 16, 24, 32, 40, 51, 64, 80, 100, 125,
			160 };
		static constexpr std::array<uint16_t, 16> TagThresholds { 0, 2, 3, 6, 9, 14, 20, 27, 35, 45, 57, 72, 92, 117,
			147, 192 };

		/// Java SendMessageOptions uses independent code tables.
		/// Reliability is session-scoped here. Ignore other bits.
		static constexpr i2p::garlic::GarlicDeliveryOptions Decode (uint16_t flags) noexcept
		{
			return { TagCounts[flags & 15], TagThresholds[(flags >> 4) & 15], !(flags & 0x0100) };
		}

		static I2CPSendPolicy FromEpoch (
			uint64_t expiration, uint64_t epoch, Clock::time_point admitted, uint16_t flags = 0)
		{
			using std::chrono::milliseconds;
			const auto options = Decode (flags);
			if (!expiration) return { Clock::time_point::max (), options };
			uint64_t deadline = expiration;
			if (deadline < RelativeExpirationLimit)
			{
				if (deadline > std::numeric_limits<uint64_t>::max () - epoch)
					deadline = std::numeric_limits<uint64_t>::max ();
				else
					deadline += epoch;
			}
			if (deadline <= epoch) return { admitted, options };
			uint64_t remaining = deadline - epoch;
			if (remaining < MinimumTimeout) remaining = MinimumTimeout;
			if (remaining > MaximumTimeout) remaining = MaximumTimeout;
			const auto last = Clock::time_point::max () - Clock::duration (1);
			const auto base = admitted > Clock::time_point { } ? admitted : Clock::time_point { };
			const auto room = std::chrono::duration_cast<milliseconds> (last - base).count ();
			if (room < 0 || static_cast<uint64_t> (room) < remaining) return { last, options };
			return { base + milliseconds (static_cast<milliseconds::rep> (remaining)), options };
		}

		bool Expired (Clock::time_point now = Clock::now ()) const noexcept
		{
			return limit != Clock::time_point::max () && now >= limit;
		}
	};

	// BlindingInfo (message type 42) endpoint and client-auth values.
	enum I2CPBlindingEndpointType : uint8_t
	{
		eI2CPBlindingEndpointHash = 0,
		eI2CPBlindingEndpointHost = 1,
		eI2CPBlindingEndpointDestination = 2,
		eI2CPBlindingEndpointKey = 3
	};
	// BlindingInfoMessage flags low nibble (Java BlindData AUTH_*): 0
	// none, 1 DH, 3 PSK. Value 2 and values above 3 are malformed.
	enum I2CPBlindingAuthType : uint8_t
	{
		eI2CPBlindingAuthNone = 0,
		eI2CPBlindingAuthDH = 1,
		eI2CPBlindingAuthPSK = 3
	};

	struct I2CPBlindingInfo
	{
		I2CPBlindingInfo () = default;
		I2CPBlindingInfo (const I2CPBlindingInfo &) = default;
		I2CPBlindingInfo (I2CPBlindingInfo &&) noexcept = default;
		I2CPBlindingInfo & operator= (const I2CPBlindingInfo & other);
		I2CPBlindingInfo & operator= (I2CPBlindingInfo && other) noexcept;
		~I2CPBlindingInfo ();

		uint8_t endpointType = eI2CPBlindingEndpointDestination;
		std::shared_ptr<const i2p::data::IdentityEx> identity; // destination endpoint only
		// Native blinded keys are always RedDSA; wire types are
		// preserved and unsupported types are rejected on store.
		i2p::data::SigningKeyType blindType = i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		i2p::data::SigningKeyType signingKeyType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
		// Unblinded signing public key: the registry key. Empty for hash/host
		// endpoints, which carry no signing key.
		std::vector<uint8_t> signingKey;
		uint8_t authType = eI2CPBlindingAuthNone;
		// 32-byte DH or PSK auth key (Java PrivateKey authKey); required
		// for auth types 1 and 3.
		std::vector<uint8_t> authPrivateKey;
		// Blinding secret string for per-secret blinded destinations. It
		// is not the PSK client-auth key and is never logged.
		std::string secret;
		// FLAG_SECRET was present, including an empty value. An empty
		// true marker is a secret obligation with no usable bytes.
		bool hasSecret = false;
		uint64_t expiration = 0; // milliseconds since epoch, 0 = never
		std::string host; // host endpoint only

		/// Wipe authPrivateKey and secret in place; destructor also calls it.
		void WipeSecrets () noexcept;
	};

	enum I2CPBlindingInfoResult : uint8_t
	{
		eI2CPBlindingInfoOk = 0,
		eI2CPBlindingInfoMalformed = 1,
		eI2CPBlindingInfoUnsupported = 2
	};

	// Pure wire parse of a BLINDING INFO payload. `error` receives a
	// short, non-secret diagnostic; key and secret bytes are never logged
	// or echoed.
	I2CPBlindingInfoResult ParseI2CPBlindingInfoMessage (
		const uint8_t * buf, size_t len, I2CPBlindingInfo & info, std::string & error);

	// Bounded, mutex-guarded shared registry. Authenticated connections
	// register separately and share only with their own subsessions.
	// Shared records are keyed by the unblinded
	// signing key (ClientMessageEventListener.handleBlindingInfo keeps the
	// same association in the router's netDb) and expire at the announced
	// time. Every read prunes expired records.
	void StoreI2CPBlindingInfo (I2CPBlindingInfo info);
	bool FindI2CPBlindingInfoBySigningKey (
		i2p::data::SigningKeyType keyType, const uint8_t * key, size_t keyLen, I2CPBlindingInfo & info);
	// A b33 address carries the unblinded signing key and types.
	// The daily blinded store key is a separate lookup authority.
	bool FindI2CPBlindingInfoByBlindedKey (const i2p::data::BlindedPublicKey & blinded, I2CPBlindingInfo & info);
	// The 32-byte value LeaseSet2 client auth consumes: the auth
	// private key for both DH (1) and PSK (3), matching Java's
	// BlindData.getAuthPrivKey(). Empty when absent or malformed.
	std::vector<uint8_t> GetI2CPBlindingAuthSecret (const I2CPBlindingInfo & info);
	size_t GetI2CPBlindingInfoCount ();
	void ClearI2CPBlindingInfos (); // tests and shutdown

	enum I2CPSessionStatus
	{
		eI2CPSessionStatusDestroyed = 0,
		eI2CPSessionStatusCreated = 1,
		eI2CPSessionStatusUpdated = 2,
		eI2CPSessionStatusInvalid = 3,
		eI2CPSessionStatusRefused = 4,
		eI2CPSessionStatusDuplicate = 5
	};

	// params
	const char I2CP_PARAM_MESSAGE_RELIABILITY[] = "i2cp.messageReliability";

	// Cache key for a remote garlic routing session. The complete wire
	// identity is hashed, so DSA, ECDSA, EdDSA and offline-signed
	// destinations each key their own entry; no fixed signing-key offset
	// is involved.
	i2p::data::IdentHash GetI2CPRoutingSessionKey (const uint8_t * identity, size_t len);

	class I2CPSession;
	/// Destination adapter owned by an I2CP session. It holds a shared
	/// session reference for callbacks; Stop() cancels its timers and
	/// releases that reference so destination/session ownership can
	/// unwind.
	class I2CPDestination : public LeaseSetDestination
	{
	public:
		I2CPDestination (boost::asio::io_context & service, std::shared_ptr<I2CPSession> owner,
			std::shared_ptr<const i2p::data::IdentityEx> identity, bool isPublic, bool isSameThread,
			const i2p::util::Mapping & params);
		~I2CPDestination ();

		void Start () override;
		void Stop () override;
		bool MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure = false) const override;

		void SetEncryptionPrivateKey (i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen = 0);
		void SetECIESx25519EncryptionPrivateKey (
			i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen = 0);
		// Verify the advertised public/private pair without installation.
		// The output flag distinguishes unsupported encryption types from
		// malformed or mismatched keys of a supported type.
		bool IsAdvertisedEncryptionKey (i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen,
			const i2p::data::LeaseSet2 & ls, bool & verifiable) const;
		// Construct one validated encryption key without mutating the
		// destination. Returns null for unsupported types, bad lengths,
		// zero material or a decryptor/provider failure. An ElGamal key
		// still needs the signed public section before installation.
		std::shared_ptr<i2p::crypto::LocalEncryptionKey> PrepareEncryptionPrivateKey (
			i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen) const;
		// Install a complete set of prepared keys under one map lock. Every
		// entry is replaced atomically after validation; on failure the
		// previous key map is left unchanged. Keys must be non-null, valid
		// prepared objects with distinct types.
		bool InstallEncryptionPrivateKeys (const std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>> & keys);
		// Called from I2CPSession. Nonzero expiration is the validated
		// lease-set expiry in milliseconds; zero keeps the requested lease
		// time. Updates are marshalled to the destination service when it
		// runs on a separate thread. A nonzero @a requestGeneration must
		// match the active pending request generation; it settles that
		// request exactly once. Zero is only a direct/untracked client
		// publication before the first request. Stale or repeated
		// generations never overwrite the active request or installed set.
		void LeaseSetCreated (const uint8_t * buf, size_t len, uint64_t expiration = 0, uint64_t requestGeneration = 0);
		void LeaseSet2Created (uint8_t storeType, const uint8_t * buf, size_t len, uint64_t expiration = 0,
			uint64_t requestGeneration = 0);
		/// Decrypt and authenticate an encrypted LeaseSet2 for this
		/// destination without changing destination state. False logs the
		/// non-secret cause; callers must reject before installing keys.
		bool ValidateEncryptedLeaseSet2 (const uint8_t * buf, size_t len) const;
		/// Copy a payload for this session and report the terminal
		/// outcome for nonzero nonce while its owner remains active.
		/// Supply an empty vector or a 32-byte DH key or PSK. This
		/// call scrubs its copy. Callers own any retained copies.
		void SendMsgTo (const uint8_t * payload, size_t len, const i2p::data::IdentHash & ident, uint32_t nonce,
			std::shared_ptr<const i2p::data::BlindedPublicKey> blinded = nullptr, std::vector<uint8_t> secret = { },
			I2CPSendPolicy policy = { });
		/// Reserve one bounded pending-delivery token for @a nonce. Returns
		/// false with a typed refusal when the policy is expired, the table
		/// is full, or the same nonce is already unsettled in this owner
		/// generation. No payload or status is emitted on refusal.
		bool BeginDelivery (uint32_t nonce, I2CPSendPolicy policy, uint32_t & token, I2CPMessageStatus & failure);
		/// Mark a reserved token as queued to the tunnel layer. Does not
		/// report success; only the matching ACK settles GuaranteedSuccess.
		bool MarkDeliverySent (uint32_t token);
		/// Settle @a token exactly once with a terminal status. Duplicate
		/// calls, stale tokens and stopped destinations return false and
		/// emit nothing.
		bool FailDelivery (uint32_t token, I2CPMessageStatus status);
		size_t GetPendingDeliveryCount () const;
		/// Incoming ElGamal DeliveryStatus or correlated ratchet ACK hook.
		void HandleDeliveryStatusAcknowledgement (uint32_t token) override;
		/// Try the cached path synchronously. A failed attempt can
		/// fall back to lookup only within the original time budget.
		bool SendMsg (const uint8_t * payload, size_t len,
			std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession, I2CPSendPolicy policy);

		// implements LocalDestination
		bool Decrypt (
			const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType preferredCrypto) const override;
		bool SupportsEncryptionType (i2p::data::CryptoKeyType keyType) const override;
		/// Thread-local snapshot valid until the next successful query.
		const uint8_t * GetEncryptionPublicKey (i2p::data::CryptoKeyType keyType) const override;
		std::shared_ptr<const i2p::data::IdentityEx> GetIdentity () const override { return m_Identity; };

	protected:
		// GarlicDestination
		i2p::data::CryptoKeyType GetRatchetsHighestCryptoType () const override;
		// LeaseSetDestination
		void SendRatchetResponse (std::shared_ptr<I2NPMessage> garlic,
			std::shared_ptr<i2p::tunnel::OutboundTunnel> tunnel, std::shared_ptr<const i2p::data::Lease> lease) override;
		void CleanupDestination () override;
		i2p::data::CryptoKeyType GetPreferredCryptoType () const override;
		// I2CP
		void HandleDataMessage (
			const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from) override;
		void CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels) override;

	protected:
		std::shared_ptr<I2CPDestination> GetSharedFromThis ()
		{
			return std::static_pointer_cast<I2CPDestination> (shared_from_this ());
		}

	private:
		friend class I2CPSession;
		friend struct LeaseSetLookupTestAccess;
		friend struct I2CPDeliveryTestAccess;
		friend struct I2CPLeaseSetRequestTestAccess;
		// Bounded local LeaseSet request receipt data. Leases preserve the
		// order in which they were requested; end dates are milliseconds.
		struct LeaseSetLeaseSnapshot
		{
			struct Lease
			{
				i2p::data::IdentHash gateway;
				uint32_t tunnelID = 0;
				uint64_t endDate = 0;
			};
			std::array<Lease, i2p::data::MAX_NUM_LEASES> leases { };
			size_t count = 0;
			uint64_t earliestEndDate = 0;
			uint64_t latestEndDate = 0;
		};
		struct LeaseSetRequestReceipt
		{
			// Monotonically increasing token for this pending request.
			uint64_t generation = 0;
			std::chrono::steady_clock::time_point deadline { };
			LeaseSetLeaseSnapshot requested;
			// True selects RequestVariableLeaseSet (37) with
			// per-lease end dates; false selects RequestLeaseSet
			// (21) with one shared commonEndDate.
			bool requestVariable = false;
			uint64_t commonEndDate = 0;
		};
		// Pending delivery state machine:
		// BeginDelivery reserves a token in Waiting; MarkDeliverySent
		// flips it to Sent after tunnel handoff. ACK settles
		// GuaranteedSuccess, while the timer settles Expired in Waiting
		// or BestEffortFailure in Sent. Stop clears without reporting.
		// Lookup by CSPRNG token routes ACKs; the (generation, nonce)
		// index fences stale completions and reused nonces.
		struct DeliveryEntry
		{
			uint32_t nonce = 0;
			uint16_t sessionID = 0xFFFF;
			uint64_t generation = 0;
			I2CPSendPolicy::Clock::time_point deadline { };
			bool sent = false;
		};
		LookupCompletion MakeSendCompletion (std::shared_ptr<I2NPMessage> msg, const i2p::data::IdentHash & ident,
			uint32_t nonce, I2CPSendPolicy policy = { }, uint32_t deliveryToken = 0,
			std::optional<i2p::data::IdentHash> requestedStoreKey = std::nullopt, bool fromCache = false,
			BlindedReplyCheck check = { });
		void SendMsgToTracked (const uint8_t * payload, size_t len, const i2p::data::IdentHash & ident, uint32_t nonce,
			const BlindedLookup & lookup, SecureBytes && secret, I2CPSendPolicy policy, uint32_t deliveryToken);
		std::shared_ptr<i2p::data::LeaseSet> FindSendLeaseSet (
			const i2p::data::IdentHash & ident, const BlindedLookup & lookup, const SecureBytes & secret);
		I2CPMessageStatus SendMsg (std::shared_ptr<I2NPMessage> msg, std::shared_ptr<const i2p::data::LeaseSet> remote,
			I2CPSendPolicy policy, uint32_t deliveryToken, std::optional<i2p::data::IdentHash> cacheKey);
		I2CPMessageStatus SendMsgTracked (const uint8_t * payload, size_t len,
			std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession, I2CPSendPolicy policy,
			uint32_t deliveryToken, std::shared_ptr<const i2p::data::LeaseSet> record = nullptr,
			std::optional<i2p::data::IdentHash> cacheKey = std::nullopt);
		bool SendMsg (std::shared_ptr<I2NPMessage> garlic, std::shared_ptr<i2p::tunnel::OutboundTunnel> outboundTunnel,
			std::shared_ptr<const i2p::data::Lease> remoteLease, I2CPSendPolicy policy = { });
		std::optional<I2CPMessageStatus> CheckLocalSendFailure (bool requireAcknowledgement) const;
		std::optional<I2CPMessageStatus> CheckRemoteLeaseSetFailure (
			const i2p::data::LeaseSet & leaseSet, const i2p::data::IdentHash & expected);
		bool GenerateDeliveryToken (uint32_t & token);
		void ArmDeliveryTimer ();
		void HandleDeliveryTimer (uint64_t serial);
		void ReportDeliveryStatus (uint32_t nonce, I2CPMessageStatus status);
		bool SettleDelivery (uint32_t token, I2CPMessageStatus status);
		bool IsDeliveryPending (uint32_t token) const;
		void ClearDeliveryState ();

		void PostCreateNewLeaseSet (std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels);
		static bool ParseLeaseSetLeases (const i2p::data::LocalLeaseSet & leaseSet, LeaseSetLeaseSnapshot & snapshot);
		static bool AreSameRequestedLeases (const LeaseSetLeaseSnapshot & first, const LeaseSetLeaseSnapshot & second);
		static uint64_t ComputeLeaseSetRequestEndTime (
			bool isLeaseSet2, uint64_t requestedEarliest, uint64_t currentEarliest, uint64_t nowMilliseconds);
		// Applies the fudge to every lease and returns the shared
		// endTime computed once from the original earliest date.
		static uint64_t ApplyLeaseSetRequestFudge (
			bool isLeaseSet2, LeaseSetLeaseSnapshot & snapshot, uint64_t currentEarliest, uint64_t nowMilliseconds);
		static std::chrono::seconds GetLeaseSetRetryDelay (uint32_t consecutiveFailures);
		uint64_t GetActiveLeaseSetRequestGeneration () const;
		using PreparedLeaseKeys = std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>>;
		static bool ValidPreparedKeys (const PreparedLeaseKeys & keys);
		bool IsCurrentLeaseSetRequestLocked (uint64_t requestGeneration) const;
		std::shared_ptr<i2p::data::LocalLeaseSet> PrepareLeaseSet2 (
			uint8_t storeType, const uint8_t * buf, size_t len) const;
		void PublishLeaseSet (std::shared_ptr<i2p::data::LocalLeaseSet> leaseSet, uint64_t expiration,
			uint64_t requestGeneration, PreparedLeaseKeys keys);
		void CommitLeaseSetCompletion (const std::shared_ptr<const i2p::data::LocalLeaseSet> & leaseSet,
			uint64_t requestGeneration, const PreparedLeaseKeys & keys, const std::shared_ptr<const void> & run);
		void HandleLeaseSetRequestTimeout (uint64_t generation);
		void ArmLeaseSetRetryTimer (std::chrono::seconds delay);
		void HandleLeaseSetRetryTimer (uint64_t serial);
		void RetryLeaseSetRequest ();
		void ClearLeaseSetRequestState ();

		// The session reference is cleared by Stop(), which can run on the
		// I2CP server thread while a destination callback, a posted send or
		// an incoming garlic message still reads it on another thread. Every
		// use takes a copy under the mutex: a plain shared_ptr must never be
		// read while it is reset, and a late callback then sees a null owner
		// instead of dereferencing a cleared one.
		std::shared_ptr<I2CPSession> GetSessionOwner () const;
		void ResetOwner ();

	private:
		mutable std::mutex m_OwnerMutex;
		std::shared_ptr<I2CPSession> m_Owner; // guarded by m_OwnerMutex
		std::shared_ptr<const i2p::data::IdentityEx> m_Identity;
		mutable std::mutex m_EncryptionKeysMutex;
		std::map<i2p::data::CryptoKeyType, std::shared_ptr<i2p::crypto::LocalEncryptionKey>>
			m_EncryptionKeys; // last is most preferable; guarded by mutex
		uint64_t m_LeaseSetExpirationTime = 0;
		bool m_IsSameThread;
		// Local LeaseSet request receipt state. All fields below are
		// guarded by m_LeaseSetRequestMutex; timers are armed only from the
		// destination executor and callbacks re-check generation/serial.
		mutable std::mutex m_LeaseSetRequestMutex;
		bool m_LeaseSetRequestMappingIsLS2 = false;
		bool m_LeaseSetRequestStopped = false;
		uint64_t m_NextLeaseSetRequestGeneration = 0;
		std::optional<LeaseSetRequestReceipt> m_PendingLeaseSetRequest;
		uint32_t m_ConsecutiveLeaseSetFailures = 0;
		uint64_t m_LeaseSetRetrySerial = 0;
		bool m_LeaseSetRetryArmed = false;
		// The enabled types and publication preference belong to this session.
		LeaseSetEncryptionTypes m_ConfiguredEncryption;
		boost::asio::steady_timer m_LeaseSetCreationTimer, m_LeaseSetRetryTimer, m_ReadinessCheckTimer;
		// Pending I2CP message reliability. Entries are keyed by CSPRNG
		// token for ACK routing and indexed by (owner generation, nonce)
		// to prevent stale or duplicate active identities. All fields
		// below are guarded by m_DeliveryMutex; m_DeliveryTimer is
		// rearmed only on the destination executor. Stop clears the maps
		// and advances the generation.
		mutable std::mutex m_DeliveryMutex;
		std::unordered_map<uint32_t, DeliveryEntry> m_PendingDeliveries;
		std::map<std::pair<uint64_t, uint32_t>, uint32_t> m_PendingDeliveryNonces;
		std::atomic<bool> m_DeliveryStopped { false };
		uint64_t m_DeliveryGeneration = 0;
		boost::asio::steady_timer m_DeliveryTimer;
		std::atomic<uint64_t> m_DeliveryTimerSerial { 0 };
		i2p::util::MemoryPoolMt<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> m_I2NPMsgsPool;
	};

	class RunnableI2CPDestination : private i2p::util::RunnableService, public I2CPDestination
	{
	public:
		RunnableI2CPDestination (std::shared_ptr<I2CPSession> owner,
			std::shared_ptr<const i2p::data::IdentityEx> identity, bool isPublic, const i2p::util::Mapping & params);
		~RunnableI2CPDestination ();

		void Start ();
		void Stop ();
		auto & GetService () { return GetIOService (); }

	private:
		std::shared_ptr<RunnableI2CPDestination> GetRunnableSharedFromThis ();
		bool IsInServiceThread () const;

	private:
		mutable std::mutex m_ServiceThreadMutex;
		std::thread::id m_ServiceThreadID;
		std::atomic<bool> m_StopRequested { false };
		// Keeps the destination alive until its own service thread has been
		// joined. Without it the last reference could be released on the
		// service thread, whose destructor would then try to join itself.
		std::shared_ptr<RunnableI2CPDestination> m_Self;
	};

	class I2CPServer;
	struct I2CPBlindingStore;
	/// Shared callback authority; the controller retires owner after joining
	/// and draining its executor. External session calls pin lifetime before
	/// admission closes; executor-owned teardown needs no second lifetime pin.
	struct I2CPServerLifetime
	{
		std::mutex lifetime;
		std::mutex admission;
		I2CPServer * owner = nullptr;
		uint64_t generation = 0;
		bool accepting = false;
	};
	/// One I2CP control connection. Socket and send queue belong to the
	/// server's service thread; cross-thread Stop() posts teardown with
	/// shared ownership. Accepted or registered sessions stop before server
	/// retirement and retain their executor, so stopped snapshots can outlive
	/// the facade. Stop cannot revive a session. A directly constructed,
	/// unregistered session must finish its work before its owner retires.
	class I2CPSession : public std::enable_shared_from_this<I2CPSession>
	{
	public:
		I2CPSession (
			I2CPServer & owner, std::shared_ptr<boost::asio::ip::tcp::socket> socket, bool connectionAdmitted = false);

		~I2CPSession ();

		/// Begin the control connection: the first byte on the wire is
		/// I2CP_PROTOCOL_BYTE, followed by length/type framed messages. Every
		/// later read is individually deadline-bounded; an established
		/// session that simply sends nothing stays open, because clients keep
		/// the socket between messages. The server already charged this
		/// connection against its admission budget before Start().
		void Start ();
		/// Post a teardown request. The socket and the send queue belong to
		/// the server's service thread, so a caller on another thread only
		/// schedules the owner-thread teardown; it never closes the socket
		/// itself.
		void Stop ();
		uint16_t GetSessionID () const { return m_SessionID.load (); };
		// Only I2CPServer inserts a session, and only after the identifier
		// has been checked for collisions. The identifier is never assigned
		// from an unvalidated CREATE SESSION request.
		void AssignSessionID (uint16_t sessionID) { m_SessionID.store (sessionID); };
		/// Pin the destination while a server snapshot is inspected.
		/// A session being retired may already have detached it.
		std::shared_ptr<const I2CPDestination> GetDestination () const { return PinDestination (); }

		// called from I2CPDestination
		/// Queue one I2CP message to the client.
		///
		/// The four-byte big-endian length covers the payload only (the type
		/// byte is not counted) and the whole frame is copied into a
		/// caller-independent buffer before it is queued, so the caller may
		/// release the payload immediately and any caller thread is safe.
		/// An invalid or oversized message is dropped with an error log.
		/// A refused terminal frame still schedules connection teardown.
		/// @param type I2CP message type byte
		/// @param payload body bytes; may be null when @a len is zero
		/// @param len body length, at most frame capacity minus header
		/// @param closeAfterFlush close the connection only after this frame
		///        has been written, so a terminal SESSION STATUS is not
		///        aborted by the teardown; a stalled client is bounded by the
		///        reply deadline
		void SendI2CPMessage (uint8_t type, const uint8_t * payload, size_t len, bool closeAfterFlush = false);
		/// Copy one inbound payload before returning to its producer.
		/// Only an explicit fastReceive skips the bounded handshake.
		/// Returns false when the destination is closing, the payload is
		/// invalid or the bounded admission/frame budget refuses it.
		bool SendMessagePayloadMessage (const uint8_t * payload, size_t len);
		bool IsSendAccepted () const { return m_IsSendAccepted.load (std::memory_order_relaxed); }
		/// Snapshot the number of inbound frames refused for capacity.
		uint64_t GetReceiveDrops () const { return m_ReceiveDrops.load (); }
		// `sessionID` defaults to this session's identifier; a BAD_SESSION
		// status echoes the identifier the client used instead.
		void SendMessageStatusMessage (uint32_t nonce, I2CPMessageStatus status, uint16_t sessionID = 0xFFFF);
		void AddRoutingSession (const std::shared_ptr<const i2p::data::LeaseSet> & record,
			std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession);
		void CleanupRoutingSessions ();
		// Connection-shared GetDate client version. Child sessions
		// borrow the primary state pointer. Values are capped at
		// I2CP_MAX_CLIENT_VERSION_LENGTH and never logged.
		bool SetClientVersion (std::string_view version);
		/// Returns nullopt before any GetDate carried a version; an
		/// explicit empty version string is preserved as present.
		std::optional<std::string> GetClientVersion () const;
		bool SupportsVariableLeaseSet () const;

		// message handlers
		void GetDateMessageHandler (const uint8_t * buf, size_t len);
		void CreateSessionMessageHandler (const uint8_t * buf, size_t len);
		void DestroySessionMessageHandler (const uint8_t * buf, size_t len);
		void ReconfigureSessionMessageHandler (const uint8_t * buf, size_t len);
		void CreateLeaseSetMessageHandler (const uint8_t * buf, size_t len);
		void CreateLeaseSet2MessageHandler (const uint8_t * buf, size_t len);
		void SendMessageMessageHandler (const uint8_t * buf, size_t len);
		void SendMessageExpiresMessageHandler (const uint8_t * buf, size_t len);
		void ReceiveBeginMessageHandler (const uint8_t * buf, size_t len);
		void ReceiveEndMessageHandler (const uint8_t * buf, size_t len);
		void HostLookupMessageHandler (const uint8_t * buf, size_t len);
		void DestLookupMessageHandler (const uint8_t * buf, size_t len);
		void BlindingInfoMessageHandler (const uint8_t * buf, size_t len);
		void GetBandwidthLimitsMessageHandler (const uint8_t * buf, size_t len);

	private:
		friend struct LeaseSetLookupTestAccess;
		friend class I2CPDestination;
		// Pin for session operations without holding the destination lock
		// across destination calls. Stop may detach the owner.
		std::shared_ptr<I2CPDestination> PinDestination () const
		{
			std::lock_guard lock (m_DestinationMutex);
			return m_Destination;
		}

		void ReadProtocolByte ();
		void ReceiveHeader ();
		void HandleReceivedHeader ();
		void ReceivePayload ();
		void HandleReceivedPayload (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleMessage ();
		bool AdmitInitialMessage (uint8_t type);
		// Cancellable read deadline. Every arm replaces the previous one; the
		// completion paths cancel it so an idle connection is never killed by
		// a stale timer.
		void ArmReadTimeout (int seconds);
		void CancelReadTimeout ();
		void HandleReadTimeout (const boost::system::error_code & ecode);
		// Terminate always runs on the I2CP server's service thread, which
		// owns the socket and the send queue. Callers on another thread only
		// post it.
		void Terminate ();
		void TerminateInOwnerThread ();

		bool QueueI2CPMessage (std::shared_ptr<i2p::stream::SendBuffer> && sendBuf, size_t len, bool closeAfterFlush);
		struct Incoming;
		bool DeliverIncoming (const std::shared_ptr<Incoming> & record);
		void FinishIncoming (const uint8_t * buf, size_t len, bool deliver);
		void StartNextI2CPWrite (size_t len);
		void HandleI2CPMessageSent (const boost::system::error_code & ecode, std::size_t bytes_transferred);

		bool SendSessionStatusMessage (I2CPSessionStatus status, bool closeAfterFlush = false);
		// Shared SEND MESSAGE / SEND MESSAGE EXPIRES path.
		void SendMessageRequest (const uint8_t * buf, size_t len, bool withExpiration);
		void SendHostReplyMessage (uint32_t requestID, uint16_t sessionID,
			std::shared_ptr<const i2p::data::LeaseSet> leaseSet, bool withOptions = false,
			uint8_t result = eI2CPHostReplySuccess);

	private:
		std::unique_lock<std::mutex> LockOwner () const;
		bool IsOwnerStopping () const;
		// Retained stopped snapshots keep timer/socket executor services alive.
		std::shared_ptr<boost::asio::io_context> m_ExecutorAuthority;
		std::shared_ptr<I2CPServerLifetime> m_OwnerAuthority;
		I2CPServer & m_Owner;
		std::shared_ptr<boost::asio::ip::tcp::socket> m_Socket;
		LocalClientStream m_Wire;
		uint8_t m_Header[I2CP_HEADER_SIZE], m_Payload[I2CP_MAX_MESSAGE_LENGTH];
		size_t m_PayloadLen;

		// Primary owns the reader, writer and these child slots. A
		// child owns one distinct destination and borrows the writer.
		// No session ID is reissued after DESTROY on this connection.
		struct ConnectionSessions
		{
			std::array<std::shared_ptr<I2CPSession>, I2CP_MAX_SUBSESSIONS> children { };
			std::bitset<65536> assigned;
		};
		std::unique_ptr<ConnectionSessions> m_Sessions;
		std::weak_ptr<I2CPSession> m_Primary;
		std::shared_ptr<std::atomic<uint32_t>> m_MessageID;
		struct ClientVersionState
		{
			mutable std::mutex mutex;
			bool hasVersion = false;
			std::string value;
		};
		std::shared_ptr<ClientVersionState> m_ClientVersion;
		// Owner-thread only. A compatible CREATE authenticates the
		// connection only after SessionConfig signature verification.
		LocalClientAuth::Principal m_Principal = 0;
		LocalClientAuth::Principal m_PendingPrincipal = 0;
		std::shared_ptr<I2CPBlindingStore> m_BlindingStore;
		// Parsed session options without credentials (LoginOptions strips
		// usernames/passwords). Used to inherit primary options into child
		// sessions on the same connection.
		i2p::util::Mapping m_Params;
		mutable std::mutex m_DestinationMutex;
		std::shared_ptr<I2CPDestination> m_Destination;
		std::mutex m_RoutingSessionsMutex;
		struct CachedRoutingSession
		{
			std::shared_ptr<i2p::garlic::GarlicRoutingSession> session;
			// Cache eviction or a new signed record invalidates this binding.
			std::weak_ptr<const i2p::data::LeaseSet> record;
		};
		std::unordered_map<i2p::data::IdentHash, CachedRoutingSession> m_RoutingSessions;
		std::atomic<uint16_t> m_SessionID;
		std::atomic<bool> m_IsSendAccepted;
		std::atomic<bool> m_Terminated { false };
		std::atomic<bool> m_FastReceive { false };
		// Workers reserve space before posting to the server executor.
		// Only the executor accesses the map and its expiry timers.
		std::atomic<size_t> m_IncomingCount { 0 }, m_IncomingBytes { 0 };
		std::atomic<uint64_t> m_ReceiveDrops { 0 };
		std::map<uint32_t, std::shared_ptr<Incoming>> m_Incoming;

		// to client; guarded by m_SendMutex and only started from the service
		// thread. The queue holds complete buffers, so no caller-owned memory
		// outlives a post.
		std::mutex m_SendMutex;
		bool m_IsSending;
		uint8_t m_SendBuffer[I2CP_MAX_MESSAGE_LENGTH];
		i2p::stream::SendBufferQueue m_SendQueue;

		// Read-deadline and admission state. Declared last so the initialiser
		// order in the constructor follows the declaration order.
		// Bytes of the fixed-size header already received. The header is read
		// incrementally so a client that stalls mid-header is bounded by the
		// read deadline instead of holding a blocking read.
		size_t m_HeaderReceived = 0;
		// The first fully handled message ends the handshake; afterwards an
		// idle connection is legal and header waits are not timed out.
		bool m_HandshakeComplete = false;
		std::chrono::steady_clock::time_point m_HandshakeDeadline { };
		uint64_t m_ReadGeneration = 0;
		boost::asio::steady_timer m_ReadTimer;
		// Set when a terminal reply must reach the client before the socket
		// closes (DESTROY SESSION). Only the service thread sets it.
		std::atomic<bool> m_CloseAfterFlush { false };
		std::atomic<bool> m_ConnectionReleased { false };
		// True only when the server charged this session against the
		// concurrent-connection budget (HandleAccept). A session built
		// directly by a test or another owner never releases an uncharged
		// slot.
		bool m_ConnectionAdmitted = false;
	};
	typedef void (I2CPSession::*I2CPMessageHandler) (const uint8_t * buf, size_t len);

	/// I2CP listener and session registry. Connection and session
	/// admission are separately bounded, while the session map is
	/// protected by its mutex. The control thread serializes lifecycle
	/// transitions; Stop joins the worker before taking exclusive executor
	/// ownership for teardown and cancellation draining. A service-thread
	/// Stop only requests shutdown; a later control-thread Stop or Start joins.
	/// Destruction requires the control thread. Registered sessions retained
	/// by snapshots are terminated and keep their executor alive independently.
	class I2CPServer
	{
	public:
		I2CPServer (const std::string & interface, uint16_t port, bool isSingleThread,
			std::shared_ptr<LocalClientAuth> auth = nullptr, bool strict = true,
			std::shared_ptr<LocalClientTLS> tls = nullptr);
		bool RequiresTLS () const { return static_cast<bool> (m_TLS); }
		bool IsCertificateCurrent () const { return m_TLS && m_TLS->ValidNow (); }
		bool RequiresAuthentication () const { return static_cast<bool> (m_Auth); }
		bool IsAuthenticationStrict () const { return m_Auth && m_StrictAuth; }
		uint64_t GetAuthenticationFailures () const { return m_Auth ? m_Auth->Failures () : 0; }
		~I2CPServer ();

		void Start ();
		void Stop ();
		/// Borrow the executor for posting; callers must not dispatch it
		/// concurrently with the owned worker or control-thread drain.
		auto & GetService () { return *m_Service; };
		boost::asio::ip::tcp::endpoint GetEndpoint () const { return m_Endpoint; }
		bool IsStopping () const { return m_StopRequested.load (); }
		bool IsSingleThread () const { return m_IsSingleThread; };

		// Inserts with an explicit, already validated identifier. The
		// session's identifier is assigned only after the insertion succeeds.
		bool InsertSession (std::shared_ptr<I2CPSession> session, uint16_t sessionID);
		/// Remove only the supplied owner when retiring a session.
		void RemoveSession (uint16_t sessionID, const I2CPSession * expected = nullptr);
		std::shared_ptr<I2CPSession> FindSessionByIdentHash (const i2p::data::IdentHash & ident) const;

		// Concurrent-connection admission. The counter is incremented once
		// per accepted socket and released exactly once, from the session's
		// owner-thread teardown, so a refused or failed connection cannot
		// leak a slot.
		bool TryAcquireConnection ();
		void ReleaseConnection (I2CPSession * session);
		size_t GetNumConnections () const { return m_NumConnections.load (); };
		const I2CPAdmissionPolicy & GetAdmissionPolicy () const { return m_AdmissionPolicy; };

		// One worker owns normal dispatch. This identity also covers the
		// exclusive post-join drain executor on the control thread.
		bool IsInServiceThread () const
		{
			std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
			return m_ServiceThreadID == std::this_thread::get_id ();
		}

	private:
		friend class I2CPSession;
		void CloseAdmission ();
		void StopAndDrain ();
		void SetServiceThread (std::thread::id id);
		void Accept ();
		void StopSessions ();

		void HandleAccept (
			const boost::system::error_code & ecode, std::shared_ptr<boost::asio::ip::tcp::socket> socket);

	private:
		// The executor outlives every socket, timer, session and worker.
		std::shared_ptr<boost::asio::io_context> m_Service;
		std::mutex m_LifecycleMutex;
		std::jthread m_Thread;
		std::shared_ptr<I2CPServerLifetime> m_Lifetime;
		std::atomic<bool> m_StopRequested { false };
		bool m_IsSingleThread;
		const std::shared_ptr<LocalClientAuth> m_Auth;
		const bool m_StrictAuth;
		const std::shared_ptr<LocalClientTLS> m_TLS;
		I2CPMessageHandler m_MessagesHandlers[256];
		mutable std::mutex m_SessionsMutex;
		std::map<uint16_t, std::shared_ptr<I2CPSession>> m_Sessions;
		mutable std::mutex m_ServiceThreadMutex;
		std::thread::id m_ServiceThreadID;
		I2CPAdmissionPolicy m_AdmissionPolicy;
		std::atomic<size_t> m_NumConnections { 0 };
		std::mutex m_ConnectionsMutex;
		std::unordered_map<I2CPSession *, std::shared_ptr<I2CPSession>> m_Connections;

		boost::asio::ip::tcp::acceptor m_Acceptor;
		const boost::asio::ip::tcp::endpoint m_Endpoint;

	public:
		const decltype (m_MessagesHandlers) & GetMessagesHandlers () const { return m_MessagesHandlers; };

		// for HTTP; thread-safe snapshot, safe to iterate without holding any
		// lock
		std::vector<std::pair<uint16_t, std::shared_ptr<I2CPSession>>> GetSessionsList () const
		{
			std::lock_guard<std::mutex> l (m_SessionsMutex);
			return std::vector<std::pair<uint16_t, std::shared_ptr<I2CPSession>>> (
				m_Sessions.begin (), m_Sessions.end ());
		}
		std::shared_ptr<I2CPSession> FindSessionByID (uint16_t sessionID) const
		{
			std::lock_guard<std::mutex> l (m_SessionsMutex);
			auto it = m_Sessions.find (sessionID);
			return it != m_Sessions.end () ? it->second : nullptr;
		}
	};
}
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NTCP2.
 *
 * NTCP2 transport: Noise XK handshake with optional ML-KEM hybrid key
 * exchange, SessionRequest/Created/Confirmed processing,
 * AEAD-ChaCha20-Poly1305 data framing, SipHash obfuscation and padding
 * policy. The server bounds handshake allocation, enforces replay
 * caches and per-prefix pending-session limits, and uses
 * Java-compatible termination timers.
 *
 */

#ifndef NTCP2_H__
#define NTCP2_H__

#include <inttypes.h>
#include <memory>
#include <list>
#include <map>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <random>
#include <string>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <openssl/bn.h>
#include <openssl/evp.h>
#include <vector>
#include <boost/asio.hpp>
#include "Crypto.h"
#include "Expected.h"
#include "PostQuantum.h"
#include "util.h"
#include "RouterInfo.h"
#include "TransportSession.h"
#include "StreamTransport.h"

namespace i2p
{
namespace transport
{
	struct BandwidthRequest;

	constexpr size_t NTCP2_BLOCK_HEADER_SIZE = 3;
	constexpr size_t NTCP2_UNENCRYPTED_FRAME_MAX_SIZE = 65519;
	constexpr size_t NTCP2_SEND_AFTER_FRAME_SIZE = 16386; // send frame when exceeds this size
	constexpr size_t NTCP2_SESSION_HANDSHAKE_MAX_SIZE = 287; // SessionRequest/SessionCreated without ML-KEM frame
	/// Upper bound for the HTTP CONNECT response header during the
	/// NTCP2 proxy handshake. A malformed or hostile proxy cannot grow
	/// the read buffer without bound.
	constexpr size_t NTCP2_PROXY_MAX_HEADER_SIZE = 8192;
	constexpr size_t NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE = 944; // for non-PQ
	// Java 2.14.0 InboundEstablishState: BUFFER_SIZE (4096) - MSG3P1_SIZE
	// (48) = 4048. MSG3P2_MIN is 459 (minimum RI block plus MAC/block
	// overhead). Keep both directions on the reference bounds.
	constexpr size_t NTCP2_SESSION_CONFIRMED_PART2_MIN_SIZE = 459;
	constexpr size_t NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE = 4048;
	/// Per-session NTCP2 Options, in sixteenths of the payload.
	/// Only the transport service publishes negotiated snapshots.
	class NTCP2Padding
	{
	public:
		/// Local offer. Dummy traffic and delay are disabled.
		static constexpr std::array<uint8_t, 12> Offer { 0, 1, 0, 1 };
		/// The complete Options block, including type and size.
		/// Append only if this many bytes fit before the MAC.
		static constexpr size_t BlockSize = Offer.size () + 3;
		static void WriteOffer (std::span<uint8_t, BlockSize> block);
		/// Short input preserves this snapshot. Each complete offer
		/// replaces the previous one using the local limits.
		[[nodiscard]] NTCP2Padding Merge (std::span<const uint8_t> peer) const;

		struct Range
		{
			size_t low;
			size_t high;
			bool operator== (const Range &) const = default;
		};
		/// Inclusive padding bytes, excluding the three-byte header.
		/// Capacity includes the header and excludes the tag. No
		/// result means that the entire block must be omitted.
		[[nodiscard]] std::optional<Range> SendRange (size_t data, size_t capacity) const;
		/// Receive ratios are advisory. Never reject a frame by ratio.
		[[nodiscard]] Range ReceiveRatios () const { return m_Receive; }

	private:
		Range m_Send { Offer[0], Offer[1] }, m_Receive { Offer[2], Offer[3] };
	};

	// Bob must reject a SessionRequest whose encrypted ephemeral key was
	// seen before. Java uses a 10 minute decaying set (DecayingHashSet in
	// NTCPTransport); the spec requires a cache lifetime of at least 2*D.
	const int NTCP2_HANDSHAKE_REPLAY_TIMEOUT = 10 * 60; // in seconds
	const size_t NTCP2_MAX_HANDSHAKE_REPLAY_ENTRIES = 8192;
	// Bound simultaneous pending source prefixes. One pending handshake
	// per IPv4 address or IPv6 /64 is enforced by the admission map.
	const size_t NTCP2_MAX_PENDING_INCOMING_SESSIONS = 512;

	/// Aggregate diagnostics without access to the peer registry.
	/// Occupancy includes outbound connection attempts. The refusal
	/// count covers capacity only and is cumulative for this server.
	struct NTCP2SessionUsage
	{
		size_t occupied;
		size_t limit;
		uint64_t refused;
		/// Base idle seconds before per-session jitter or caps.
		int idleSeconds;
		/// Established idle closes initiated, excluding retries.
		uint64_t idleExpirations;
	};

	/// Canonical pending-handshake key: IPv4 /32, ordinary IPv6 /64,
	/// or full Yggdrasil IPv6 /128. Mapped IPv4 shares its native IPv4
	/// key; IPv6 scope IDs do not grant extra slots. Yggdrasil peers
	/// are identified by Java's 0200::/7 mesh prefix (TransportUtil
	/// YGGDRASIL_PATTERN), where a /64 prefix would collapse unrelated
	/// mesh nodes onto one pending slot. This is local admission
	/// policy, not a wire address. Established sessions no longer
	/// occupy a pending-prefix slot.
	inline boost::asio::ip::address NTCP2AdmissionAddress (const boost::asio::ip::address & address)
	{
		if (address.is_v4 ()) return address;
		const auto v6 = address.to_v6 ();
		auto bytes = v6.to_bytes ();
		if (v6.is_v4_mapped ())
			return boost::asio::ip::address_v4 (
				boost::asio::ip::address_v4::bytes_type { bytes[12], bytes[13], bytes[14], bytes[15] });
		if (bytes[0] == 0x02 || bytes[0] == 0x03) return boost::asio::ip::address_v6 (bytes);
		for (size_t i = 8; i < bytes.size (); ++i) bytes[i] = 0;
		return boost::asio::ip::address_v6 (bytes);
	}

	// spec/ntcp2-hybrid, table "Maximum Padding": the maximum cleartext
	// padding a peer may send in SessionRequest (message 1) and
	// SessionCreated (message 2). ML-KEM-512 uses the non-PQ limits;
	// ML-KEM-768 and ML-KEM-1024 have their own row. Only the
	// SessionCreated column of ML-KEM-512/768 is smaller than its
	// SessionRequest column, and the ML-KEM-1024 row is 1648 for both
	// messages. A larger padLen must be rejected (see
	// NTCP2IsValidHandshakePadding below), so do not collapse the two
	// columns into one value: 1136/1616 for SessionCreated was wrong.
	constexpr size_t NTCP2GetMaxHandshakePadding (int version, bool sessionCreated)
	{
		switch (version)
		{
		case 3: return sessionCreated ? 848 : 880; // ML-KEM-512
		case 4: return sessionCreated ? 1168 : 1264; // ML-KEM-768
		case 5: return sessionCreated ? 1648 : 1648; // ML-KEM-1024
		default: return sessionCreated ? 848 : 880; // x25519 and unknown versions
		}
	}

	// ML-KEM-1024 SessionRequest/SessionCreated size before padding:
	// encrypted X/Y (32) + ML-KEM frame (1568 + 16) + encrypted options
	// (32).
	constexpr size_t NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE = 1648;

	// The only accepted padLen rule for both handshake messages, so the
	// table above can be regression-tested without constructing a
	// handshake.
	constexpr bool NTCP2IsValidHandshakePadding (int version, bool sessionCreated, size_t paddingLen)
	{
		return paddingLen <= NTCP2GetMaxHandshakePadding (version, sessionCreated);
	}

	// Outbound NTCP2 uses the version negotiated from the peer's
	// RouterInfo "v" option for the whole connection. An earlier build
	// randomly forced x25519 for one in four hybrid peers; that is removed
	// because Java 2.14.0 never downgrades and a passive observer could
	// otherwise expect/force the weaker handshake half the time. Kept as a
	// pure function so the policy is pinned by a test without sockets.
	constexpr int NTCP2SelectOutboundVersion (int negotiatedVersion)
	{
		return negotiatedVersion;
	}

	const int NTCP2_CONNECT_TIMEOUT = 10; // in seconds, Java NTCPTransport.ESTABLISH_TIMEOUT
	const int NTCP2_ESTABLISH_TIMEOUT = 10; // 10 seconds
	// Java EventPumper.MIN_EXPIRE_IDLE_TIME is 120 s; closing earlier can
	// race the peer's keepalive/expiration decision.
	const int NTCP2_TERMINATION_TIMEOUT = 120; // in seconds
	const int NTCP2_TERMINATION_TIMEOUT_VARIANCE = 10; // 10 seconds
	// EventPumper allows 120..660 seconds. Spread deadlines
	// across more than one native termination sweep.
	constexpr int NTCP2_IDLE_MAX_BASE = 600;
	constexpr int NTCP2_IDLE_JITTER = 60;
	const int NTCP2_TERMINATION_CHECK_TIMEOUT = 28; // 28 seconds
	const int NTCP2_TERMINATION_CHECK_TIMEOUT_VARIANCE = 5; // 5 seconds
	const int NTCP2_RECEIVE_BUFFER_DELETION_TIMEOUT = 3; // 3 seconds
	const int NTCP2_ROUTERINFO_RESEND_INTERVAL = 25 * 60; // 25 minutes in seconds
	const int NTCP2_ROUTERINFO_RESEND_INTERVAL_VARIANCE = 25 * 60; // 25 minutes

	const int NTCP2_CLOCK_SKEW = 60; // in seconds
	const int NTCP2_MAX_OUTGOING_QUEUE_SIZE = 500; // how many messages we can queue up

	// spec/ntcp2 "AEAD Error Handling" ("decryption oracle"): a data-phase
	// tag failure must not be answered immediately, because an immediate
	// Termination tells an attacker that the ciphertext was processed with
	// the session keys. Bob/Alice instead read and discard a random number
	// of bytes bounded by the largest possible frame and only then send
	// Termination with reason 4. The drain is uniform in [18, 1041] and
	// costs one fixed-size buffer, so it cannot be used to force
	// allocation.
	constexpr size_t NTCP2_AEAD_FAILURE_DRAIN_MIN_SIZE = 18;
	constexpr size_t NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE = 1041; // 18 + 1023
	constexpr int NTCP2_AEAD_FAILURE_DRAIN_TIMEOUT = 10; // in seconds
	// An established session that stops in the middle of a frame body or
	// after receiving only part of the two-byte obfuscated length is closed
	// with reason 14. Waiting for the first length byte stays governed by
	// idle termination: an idle session legitimately waits there, and the
	// 120 s idle termination handles a peer that never starts a frame.
	constexpr int NTCP2_INTRA_FRAME_READ_TIMEOUT = 30; // in seconds

	// Uniform drain length for one data-phase AEAD failure, in bytes.
	constexpr size_t NTCP2GetAEADFailureDrainSize (uint32_t randomValue)
	{
		return NTCP2_AEAD_FAILURE_DRAIN_MIN_SIZE
			+ (randomValue % (NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE - NTCP2_AEAD_FAILURE_DRAIN_MIN_SIZE + 1));
	}

	// Pure model of the data-phase failure sequence. It encodes the
	// ordering rule that is otherwise buried in socket handlers: after an
	// authentication failure nothing may be written until the drain
	// finished (completion or deadline), and the drain itself is a single
	// bounded step. NTCP2Session owns one of these; tests exercise it
	// without sockets.
	class NTCP2FailureDrain
	{
	public:
		// Stops a drain. Used by Terminate()/Close(), which close the socket
		// instead of sending a polite Termination; the dead session, not this
		// flag, blocks further writes there.
		constexpr void Reset ()
		{
			m_IsDraining = false;
			m_Remaining = 0;
		}

		// Starts a drain. Returns false for an out-of-range size or when a
		// drain is already in progress, so duplicate failures cannot restart
		// it.
		constexpr bool Begin (size_t drainSize)
		{
			if (m_IsDraining || drainSize < NTCP2_AEAD_FAILURE_DRAIN_MIN_SIZE
				|| drainSize > NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE)
				return false;
			m_IsDraining = true;
			m_Remaining = drainSize;
			return true;
		}

		// Accounts received bytes during the drain; returns true once the
		// drain is satisfied and Termination may be sent.
		constexpr bool Consume (size_t received)
		{
			if (!m_IsDraining) return false;
			m_Remaining = received >= m_Remaining ? 0 : m_Remaining - received;
			if (!m_Remaining) m_IsDraining = false;
			return !m_IsDraining;
		}

		// The drain deadline expired. Termination is allowed afterwards,
		// exactly as for a completed drain.
		constexpr bool Expire ()
		{
			if (!m_IsDraining) return false;
			m_IsDraining = false;
			m_Remaining = 0;
			return true;
		}

		// Nothing may be written while the drain is still outstanding.
		constexpr bool CanWrite () const { return !m_IsDraining; }
		constexpr bool IsDraining () const { return m_IsDraining; }
		constexpr size_t GetRemaining () const { return m_Remaining; }

	private:
		bool m_IsDraining = false;
		size_t m_Remaining = 0;
	};

	// Java NTCP2Payload honors the RouterInfo request-flood bit only for a
	// RouterInfo block smaller than 3 KiB, so a large RI is stored but
	// never forwarded.
	constexpr size_t NTCP2_ROUTER_INFO_MAX_FLOOD_SIZE = 3 * 1024;

	enum NTCP2BlockType
	{
		eNTCP2BlkDateTime = 0,
		eNTCP2BlkOptions, // 1
		eNTCP2BlkRouterInfo, // 2
		eNTCP2BlkI2NPMessage, // 3
		eNTCP2BlkTermination, // 4
		eNTCP2BlkPadding = 254
	};

	enum class NTCP2BlockError
	{
		End,
		TruncatedHeader,
		LengthOverflow
	};

	/// One block decoded from a decrypted NTCP2 payload. The payload
	/// span aliases the input frame and is valid for as long as that
	/// frame remains alive.
	struct NTCP2Block
	{
		uint8_t type;
		size_t headerOffset;
		std::span<const uint8_t> payload;
	};

	/// Bounded cursor over NTCP2 blocks. Every step validates the
	/// three-byte header and the declared block length before exposing
	/// a payload view, so malformed or truncated input cannot read past
	/// the supplied frame or allocate. Used by both the handshake
	/// payload validator and the data-phase frame parser.
	class NTCP2BlockReader
	{
	public:
		explicit constexpr NTCP2BlockReader (std::span<const uint8_t> payload) noexcept
			: m_Payload (payload)
		{
		}

		[[nodiscard]] constexpr bool Done () const noexcept { return m_Offset == m_Payload.size (); }
		[[nodiscard]] constexpr size_t Offset () const noexcept { return m_Offset; }
		[[nodiscard]] constexpr uint8_t LastType () const noexcept { return m_LastType; }
		[[nodiscard]] constexpr size_t LastDeclaredSize () const noexcept { return m_LastSize; }

		[[nodiscard]] i2p::expected<NTCP2Block, NTCP2BlockError> Next () noexcept
		{
			if (m_Offset == m_Payload.size ()) return i2p::unexpected (NTCP2BlockError::End);
			const size_t headerOffset = m_Offset;
			// Establish the frame's minimum size before subtracting
			// the header width or forming a view at the cursor.
			if (m_Payload.size () < NTCP2_BLOCK_HEADER_SIZE || m_Offset > m_Payload.size () - NTCP2_BLOCK_HEADER_SIZE)
				return i2p::unexpected (NTCP2BlockError::TruncatedHeader);
			const auto header = m_Payload.subspan (m_Offset).first<NTCP2_BLOCK_HEADER_SIZE> ();
			m_LastType = header[0];
			m_LastSize = (static_cast<size_t> (header[1]) << 8) | header[2];
			m_Offset += NTCP2_BLOCK_HEADER_SIZE;
			if (m_LastSize > m_Payload.size () - m_Offset) return i2p::unexpected (NTCP2BlockError::LengthOverflow);
			const auto payload = m_Payload.subspan (m_Offset, m_LastSize);
			m_Offset += m_LastSize;
			return NTCP2Block { m_LastType, headerOffset, payload };
		}

	private:
		std::span<const uint8_t> m_Payload;
		size_t m_Offset = 0;
		uint8_t m_LastType = 0;
		size_t m_LastSize = 0;
	};

	enum NTCP2TerminationReason
	{
		eNTCP2NormalClose = 0,
		eNTCP2TerminationReceived, // 1
		eNTCP2IdleTimeout, // 2
		eNTCP2RouterShutdown, // 3
		eNTCP2DataPhaseAEADFailure, // 4
		eNTCP2IncompatibleOptions, // 5
		eNTCP2IncompatibleSignatureType, // 6
		eNTCP2ClockSkew, // 7
		eNTCP2PaddingViolation, // 8
		eNTCP2AEADFramingError, // 9
		eNTCP2PayloadFormatError, // 10
		eNTCP2Message1Error, // 11
		eNTCP2Message2Error, // 12
		eNTCP2Message3Error, // 13
		eNTCP2IntraFrameReadTimeout, // 14
		eNTCP2RouterInfoSignatureVerificationFail, // 15
		eNTCP2IncorrectSParameter, // 16
		eNTCP2Banned, // 17
	};

	// RouterInfo flags
	const uint8_t NTCP2_ROUTER_INFO_FLAG_REQUEST_FLOOD = 0x01;

	// Validates the decrypted payload of SessionConfirmed part 2 (message
	// 3 part 2, with the 16-byte MAC removed). The only permitted layout
	// is: RouterInfo block, optional Options block, optional Padding block
	// last (spec/ntcp2 "Block Ordering Rules"). No other block type is
	// allowed in the handshake. Returns false on any malformed or
	// out-of-order block and stores the RouterInfo block data size (flag +
	// RouterInfo) on success. The optional snapshot is updated only
	// after validating the entire payload. An absent Options block
	// selects local defaults. A short one preserves the input snapshot.
	[[nodiscard]] bool ValidateNTCP2SessionConfirmedPayload (
		std::span<const uint8_t> payload, size_t & routerInfoDataSize, NTCP2Padding * padding = nullptr);
	[[nodiscard]] bool ValidateNTCP2SessionConfirmedPayload (
		const uint8_t * payload, size_t len, size_t & routerInfoDataSize, NTCP2Padding * padding = nullptr);

	/// Owns the transient Noise transcript and key material for one NTCP2
	/// handshake. Failed KDF or message processing must abort
	/// establishment.
	/// @see https://i2p.net/en/docs/specs/ntcp2/
	struct NTCP2Establisher : private i2p::crypto::NoiseSymmetricState
	{
		NTCP2Establisher ();

		void SetVersion (int version);

		// A null or zeroed ephemeral pair means the provider failed to
		// generate a key. Every handshake message that embeds X or Y must
		// then abort instead of sending an all-zero public key.
		bool HasUsableEphemeralKey () const
		{
			if (!m_EphemeralKeys || !m_EphemeralKeys->HasPrivateKey ()) return false;
			const uint8_t * pub = m_EphemeralKeys->GetPublicKey ();
			for (size_t i = 0; i < 32; ++i)
				if (pub[i]) return true;
			return false;
		}

		const uint8_t * GetPub () const { return m_EphemeralKeys->GetPublicKey (); };
		const uint8_t * GetRemotePub () const { return m_RemoteEphemeralPublicKey; }; // Y for Alice
		uint8_t * GetRemotePub () { return m_RemoteEphemeralPublicKey; }; // to set or X for Bob

		const uint8_t * GetCK () const { return m_CK; };
		const uint8_t * GetH () const { return m_H; };
		int GetVersion () const { return (int)m_CryptoType - (int)i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD + 2; }

		bool KDF1Alice ();
		bool KDF1Bob ();
		bool KDF2Alice ();
		bool KDF2Bob ();
		bool KDF3Alice (); // for SessionConfirmed part 2
		bool KDF3Bob ();

		bool KeyDerivationFunction1 (const uint8_t * pub, const i2p::crypto::X25519Keys & priv, const uint8_t * rs,
			const uint8_t * epub); // for SessionRequest, (pub, priv) for DH
		bool KeyDerivationFunction2 (const uint8_t * epub); // for SessionCreate
		void CreateEphemeralKey ();
		void ApplyPadding (uint8_t * padding, size_t paddingLength);

		bool CreateSessionRequestMessage (std::mt19937 & rng);
		bool CreateSessionCreatedMessage (std::mt19937 & rng);
		bool CreateSessionConfirmedMessagePart1 ();
		bool CreateSessionConfirmedMessagePart2 ();

		bool ProcessSessionRequestMessage (
			uint16_t & paddingLen, bool & clockSkew, bool & netIdMismatch, bool & pq, bool decryptX = true);
		bool ProcessSessionCreatedMessage (uint16_t & paddingLen);
		bool ProcessSessionConfirmedMessagePart1 ();
		bool ProcessSessionConfirmedMessagePart2 (uint8_t * m3p2Buf);

		std::shared_ptr<i2p::crypto::X25519Keys> m_EphemeralKeys;
		i2p::data::CryptoKeyType m_CryptoType;
		uint8_t m_RemoteEphemeralPublicKey[32]; // x25519
		uint8_t m_RemoteStaticKey[32], m_IV[16];
		i2p::data::IdentHash m_RemoteIdentHash;
		uint16_t m3p2Len;

#if OPENSSL_PQ
		std::unique_ptr<i2p::crypto::MLKEMKeys> m_PQKeys;
		static constexpr size_t m_MaxMsgSize = 2 * i2p::crypto::MLKEM1024_KEY_LENGTH + 160;
		// spec/ntcp2-hybrid: the largest handshake frame is ML-KEM-1024
		// SessionRequest/SessionCreated (1648 bytes of base data) with the v5
		// padding limit (1648 bytes). Both must fit the shared buffer
		// exactly; reducing it or "fixing" the padding table to 1136/1616
		// breaks this.
		static_assert (NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE + NTCP2GetMaxHandshakePadding (5, false) <= m_MaxMsgSize,
			"NTCP2 handshake buffer must hold the v5 SessionRequest maximum");
		static_assert (NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE + NTCP2GetMaxHandshakePadding (5, true) <= m_MaxMsgSize,
			"NTCP2 handshake buffer must hold the v5 SessionCreated maximum");
		static_assert (m_MaxMsgSize == NTCP2_MLKEM1024_HANDSHAKE_BASE_SIZE + NTCP2GetMaxHandshakePadding (5, true),
			"the ML-KEM-1024 buffer must be exactly one maximum v5 handshake frame");
#else
		static constexpr size_t m_MaxMsgSize = NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE;
#endif
		uint8_t m_Buffer[m_MaxMsgSize]; // for SessionRequest and SessionCreated
		// SessionConfirmed, m3p1 (48 bytes) followed by the encrypted m3p2
		std::unique_ptr<uint8_t[]> m_SessionConfirmedBuffer;
		size_t m_BufferLen;
		bool m_IsLongPadding;
	};

	/// Asio stream for either direct TCP or a local relay.
	/// A delegated session never opens its direct socket.
	class NTCP2Stream
	{
	public:
		using Direct = boost::asio::ip::tcp::socket;
		using executor_type = Direct::executor_type;
		explicit NTCP2Stream (boost::asio::io_context & service)
			: m_Direct (service)
		{
		}
		Direct & Socket () { return m_Direct; }
		executor_type get_executor () noexcept { return m_Direct.get_executor (); }

		/// Consume a previously authenticated socket on success.
		bool Attach (StreamHandle & handle)
		{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (handle.Get () < 0 || m_Local || m_Direct.is_open ()) return false;
			boost::system::error_code ec;
			m_Local.emplace (get_executor ());
			m_Local->assign (boost::asio::local::stream_protocol (), handle.Get (), ec);
			if (ec) return false;
			handle.Release ();
			return true;
#else
			(void)handle;
			return false;
#endif
		}

		template <typename Buffers, typename Handler> void async_read_some (const Buffers & buffers, Handler && handler)
		{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (m_Local)
			{
				m_Local->async_read_some (buffers, std::forward<Handler> (handler));
				return;
			}
#endif
			m_Direct.async_read_some (buffers, std::forward<Handler> (handler));
		}

		template <typename Buffers, typename Handler>
		void async_write_some (const Buffers & buffers, Handler && handler)
		{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (m_Local)
			{
				m_Local->async_write_some (buffers, std::forward<Handler> (handler));
				return;
			}
#endif
			m_Direct.async_write_some (buffers, std::forward<Handler> (handler));
		}

		size_t available (boost::system::error_code & ec) const
		{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (m_Local) return m_Local->available (ec);
#endif
			return m_Direct.available (ec);
		}

		void shutdown (boost::asio::socket_base::shutdown_type how, boost::system::error_code & ec)
		{
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (m_Local)
			{
				m_Local->shutdown (how, ec);
				return;
			}
#endif
			m_Direct.shutdown (how, ec);
		}
		void close () noexcept
		{
			boost::system::error_code ignored;
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
			if (m_Local) m_Local->close (ignored);
#endif
			m_Direct.close (ignored);
		}

	private:
		Direct m_Direct;
#if defined(__linux__) && defined(BOOST_ASIO_HAS_LOCAL_SOCKETS)
		std::optional<boost::asio::local::stream_protocol::socket> m_Local;
#endif
	};

	class NTCP2Server;
	/// TCP transport session spanning NTCP2 establishment and data
	/// framing. The server must outlive its sessions; data-frame send
	/// buffers and message owners are retained by completion handlers
	/// until their writes complete.
	/// @see https://i2p.net/en/docs/specs/ntcp2/
	class NTCP2Session : public TransportSession, public std::enable_shared_from_this<NTCP2Session>
	{
	public:
		NTCP2Session (NTCP2Server & server, std::shared_ptr<const i2p::data::RouterInfo> in_RemoteRouter = nullptr,
			std::shared_ptr<const i2p::data::RouterInfo::Address> addr = nullptr);
		~NTCP2Session ();
		void Terminate ();
		void TerminateByTimeout ();
		void Done () override;
		void Close (); // for accept
		void DeleteNextReceiveBuffer (uint64_t ts);

		boost::asio::ip::tcp::socket & GetSocket () { return m_Socket.Socket (); };
		const boost::asio::ip::tcp::endpoint & GetRemoteEndpoint () { return m_RemoteEndpoint; };
		void SetRemoteEndpoint (const boost::asio::ip::tcp::endpoint & ep) { m_RemoteEndpoint = ep; };

		bool IsEstablished () const override { return m_IsEstablished; };
		i2p::data::RouterInfo::SupportedTransports GetTransportType () const override;
		boost::asio::ip::address GetRemoteAddress () const override { return m_RemoteEndpoint.address (); };
		bool IsTerminated () const { return m_IsTerminated; };

		/// Start the Alice side of the handshake after the TCP connect
		/// completed. The establishment deadline starts here (not at connect)
		/// and the SessionRequest is built on the establisher service so key
		/// generation never blocks the transport thread.
		void ClientLogin (); // Alice
		/// Start the Bob side: adopt the version announced in the peer's
		/// RouterInfo and read the fixed 64-byte SessionRequest prologue.
		/// @param version negotiated NTCP2 version from the peer
		///                advertisement
		void ServerLogin (int version); // Bob

		void SendLocalRouterInfo (bool update) override; // after handshake or by update
		void SendI2NPMessages (std::list<std::shared_ptr<I2NPMessage>> & msgs) override;
		/// Re-offer this session's unsent queue to a replacement session for
		/// the same peer; expired messages are dropped (their `onDrop` runs)
		/// instead of being delayed. The source queue is emptied either way.
		void MoveSendQueue (std::shared_ptr<NTCP2Session> other);

	private:
		friend struct NTCP2EstablishTestAccess;
		friend struct NTCP2AdmissionTestAccess;
		friend class NTCP2Server;
		bool ExpireIfIdle (uint64_t ts, int base);
		// Arming belongs to the socket service. This is the total
		// establishment deadline covering every handshake read and write,
		// not a per-operation idle timer. Cancellation revokes the atomic
		// generation immediately and dispatches timer mutation there.
		void ScheduleEstablishDeadline ();
		void CancelEstablishDeadline ();
		void HandleEstablishDeadline (const boost::system::error_code & ecode, uint64_t generation);

		struct HandshakeContext
		{
			std::shared_ptr<NTCP2Establisher> establisher;
			uint64_t generation = 0;
		};
		HandshakeContext AcquireHandshake () const;
		HandshakeContext BeginHandshake (bool create);
		void RetireHandshake ();
		bool IsHandshakeCurrent (const HandshakeContext & handshake) const;
		void Established (bool congested, const HandshakeContext & handshake);

		void CreateNonce (uint64_t seqn, uint8_t * nonce);
		void CreateNextReceivedBuffer (size_t size);
		bool KeyDerivationFunctionDataPhase (const std::shared_ptr<NTCP2Establisher> & establisher);
		// Derive Bob's data-phase keys, SipHash contexts and IVs before any
		// SessionConfirmed validation termination is sent.
		bool InitializeInboundDataPhase (const std::shared_ptr<NTCP2Establisher> & establisher);
		bool SetSipKeys (const uint8_t * sendSipKey, const uint8_t * receiveSipKey);

		// establish
		using HandshakeHandler = void (NTCP2Session::*) (const boost::system::error_code &, size_t);
		void TransferHandshake (bool inbound, const HandshakeContext & handshake, boost::asio::mutable_buffer buffer,
			HandshakeHandler handler);
		void SendSessionRequest (const HandshakeContext & handshake);
		void SendSessionCreated (const HandshakeContext & handshake);
		void SendSessionConfirmed (const HandshakeContext & handshake);

		void HandleSessionRequestSent (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleSessionRequestReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void ProcessSessionRequest (size_t len, bool first, const HandshakeContext & handshake);
		// Socket-facing handshake continuations always run on the
		// server socket service, never on the establisher service.
		void CompleteSessionRequestOnSocket (bool afterPadding);
		void CompleteSessionCreatedOnSocket (bool afterPadding);
		void HandleSessionRequestPaddingReceived (
			const boost::system::error_code & ecode, std::size_t bytes_transferred);
#if OPENSSL_PQ
		void HandleSessionRequestMLKEMReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
#endif
		void HandleSessionCreatedSent (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleSessionCreatedReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void ProcessSessionCreated (size_t len, const HandshakeContext & handshake);
		void HandleSessionCreatedPaddingReceived (
			const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleSessionConfirmedSent (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void HandleSessionConfirmedReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void ProcessSessionConfirmed (const HandshakeContext & handshake);
		void RejectSessionConfirmedPayload (const HandshakeContext & handshake);
		void EstablishSessionAfterSessionConfirmed (const HandshakeContext & handshake,
			std::shared_ptr<std::vector<uint8_t>> buf, size_t size, NTCP2Padding padding);

		// data
		void ReceiveLength ();
		void ReadLengthBytes ();
		void HandleLengthBytesReceived (
			const boost::system::error_code & ecode, std::size_t bytes_transferred, uint64_t generation);
		void ScheduleLengthReadDeadline ();
		void CancelLengthReadDeadline ();
		void HandleLengthReadDeadline (const boost::system::error_code & ecode, uint64_t generation);
		void ProcessReceivedLength ();
		void Receive ();
		template <typename Start>
		bool WithBudget (bool inbound, size_t bytes, bool control, Start start,
			std::shared_ptr<const BandwidthRequest> ticket = { });
		void HandleReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void ProcessNextFrame (const uint8_t * frame, size_t len);

		// data-phase failure handling (spec/ntcp2 "AEAD Error Handling")
		void ScheduleFrameReadDeadline ();
		void HandleReadDeadlineTimer (const boost::system::error_code & ecode);
		void EnterFailureDrain (); // never writes before the drain finishes
		void HandleFailureDrainReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred);
		void FinishFailureDrain (); // sends reason 4 and closes after the write

		bool SetNextSentFrameLength (size_t frameLen, uint8_t * lengthBuf);
		void SendI2NPMsgs (std::vector<std::shared_ptr<I2NPMessage>> & msgs);
		void HandleI2NPMsgsSent (const boost::system::error_code & ecode, std::size_t bytes_transferred,
			std::vector<std::shared_ptr<I2NPMessage>> msgs, std::unique_ptr<uint8_t[]> sendBuffer);
		bool EncryptAndSendNextBuffer (size_t payloadLen);
		void HandleNextFrameSent (const boost::system::error_code & ecode, std::size_t bytes_transferred,
			std::unique_ptr<uint8_t[]> sendBuffer);
		size_t CreatePaddingBlock (size_t msgLen, uint8_t * buf, size_t len);
		void SendQueue ();
		void SendRouterInfo ();
		bool SendTermination (NTCP2TerminationReason reason);
		void SendTerminationAndTerminate (NTCP2TerminationReason reason);
		// Posts the probing-resistance drain read to the socket service.
		void ReadSomethingAndTerminate ();
		void PostI2NPMessages ();
		// Socket service only: inspect bytes already queued on the socket.
		bool HasPendingIncomingData ();

	private:
		NTCP2Server & m_Server;
		NTCP2Stream m_Socket;
		// One timer for the data phase: the per-frame read deadline and,
		// after a failure, the bounded drain deadline. Both are cancelled on
		// close/Stop.
		boost::asio::steady_timer m_ReadTimer;
		// Covers only a partially received obfuscated length. Waiting for
		// the first byte stays under idle termination.
		boost::asio::steady_timer m_LengthTimer;
		// Independent of data-phase deadlines; generation rejects an
		// already-queued expiry after close/reuse of an accept session.
		boost::asio::steady_timer m_EstablishTimer;
		boost::asio::steady_timer m_InBudgetTimer, m_OutBudgetTimer;
		std::atomic<uint64_t> m_EstablishGeneration { 0 };
		boost::asio::ip::tcp::endpoint m_RemoteEndpoint;
		std::atomic<bool> m_IsEstablished, m_IsTerminated;
		int m_IdleJitter = 0;
		bool m_IdleCloseRequested = false;
		// SessionRequest carried a tsA outside ±NTCP2_CLOCK_SKEW. Bob still
		// sends SessionCreated so Alice can see our time, but terminates with
		// reason 7 once SessionConfirmed arrived and the message 2 write has
		// completed.
		std::atomic<bool> m_IsClockSkew;
		NTCP2FailureDrain m_FailureDrain;
		// Fixed drain buffer: the drain size is bounded by
		// NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE, so no allocation depends on
		// input.
		uint8_t m_FailureDrainBuffer[NTCP2_AEAD_FAILURE_DRAIN_MAX_SIZE];

		// Handshake work can move between the socket and establisher
		// services. The mutex publishes the shared owner and generation;
		// queued work retains its own snapshot so retirement cannot destroy
		// an establisher that a callback is still using.
		std::shared_ptr<NTCP2Establisher> m_Establisher;
		mutable std::mutex m_HandshakeMutex;
		std::atomic<uint64_t> m_HandshakeGeneration { 0 };
		// data phase
		uint8_t m_Kab[32], m_Kba[32], m_Sipkeysab[32], m_Sipkeysba[32];
		const uint8_t *m_SendKey, *m_ReceiveKey;
#if OPENSSL_SIPHASH
		EVP_MD_CTX *m_SendMDCtx, *m_ReceiveMDCtx;
#else
		const uint8_t *m_SendSipKey, *m_ReceiveSipKey;
#endif
		uint16_t m_NextReceivedLen;
		std::array<uint8_t, 2> m_LengthReadBuffer { };
		size_t m_LengthReadOffset = 0;
		std::atomic<uint64_t> m_LengthReadGeneration { 0 };
		std::unique_ptr<uint8_t[]> m_NextReceivedBuffer;
		// staging buffer for the next outgoing frame; ownership is moved into
		// the write completion handler before async_write
		std::unique_ptr<uint8_t[]> m_NextSendBuffer;
		size_t m_NextReceivedBufferSize;
		union
		{
			uint8_t buf[8];
			uint16_t key;
		} m_ReceiveIV, m_SendIV;
		uint64_t m_ReceiveSequenceNumber, m_SendSequenceNumber;

		i2p::I2NPMessagesHandler m_Handler;

		bool m_IsSending, m_IsReceiving;
		// A control frame (RouterInfo/termination) must not be started while
		// a data frame write is in flight. Remember the request and act on it
		// in HandleNextFrameSent() instead of dropping it.
		bool m_IsTerminating;
		int m_PendingTerminationReason; // -1 when none
		bool m_PendingRouterInfo;
		std::list<std::shared_ptr<I2NPMessage>> m_SendQueue;
		uint64_t m_NextRouterInfoResendTime; // seconds since epoch

		std::list<std::shared_ptr<I2NPMessage>> m_IntermediateQueue; // from transports
		mutable std::mutex m_IntermediateQueueMutex;

		NTCP2Padding m_Padding;
		uint16_t m_PaddingSizes[16];
		int m_NextPaddingSize;
	};

	/// Owns the TCP listeners, the established-session table and the
	/// handshake replay caches, and runs its own io_context service plus a
	/// separate establisher service (outbound handshakes only, with its
	/// own RNG).
	///
	/// `m_NTCP2Sessions` and `m_PendingIncomingSessions` are touched from
	/// the NTCP2 service thread; the replay caches are the exception and
	/// are protected by `m_HandshakeReplayMutex` so a connection-attempt
	/// thread can insert atomically. `GetNTCP2Sessions()` is a diagnostic
	/// view only: the caller must not mutate or retain entries from
	/// another thread.
	class NTCP2Server : private i2p::util::RunnableServiceWithWork
	{
	private:
		class EstablisherService : public i2p::util::RunnableServiceWithWork
		{
		public:
			EstablisherService (uint32_t seed)
				: RunnableServiceWithWork ("NTCP2e")
				, m_Rng (seed) { };
			auto & GetService () { return GetIOService (); };
			std::mt19937 & GetRng () { return m_Rng; };
			void Start () { StartIOService (); };
			void Stop () { StopIOService (); };

		private:
			std::mt19937 m_Rng;
		};

	public:
		enum ProxyType
		{
			eNoProxy,
			eSocksProxy,
			eHTTPProxy
		};

		NTCP2Server ();
		~NTCP2Server ();

		void Start ();
		void Stop ();
		auto & GetService () { return GetIOService (); };
		auto & GetEstablisherService () { return m_EstablisherService.GetService (); };
		std::mt19937 & GetRng () { return m_Rng; };
		std::mt19937 & GetEstablisherRng () { return m_EstablisherService.GetRng (); };
		bool AEADChaCha20Poly1305Encrypt (const std::vector<std::pair<uint8_t *, size_t>> & bufs, const uint8_t * key,
			const uint8_t * nonce, uint8_t * mac);
		bool AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
			const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len);

		/// Thread-safe samples. Fields may reflect adjacent events.
		NTCP2SessionUsage GetSessionUsage () const noexcept
		{
			return { m_Occupied.load (std::memory_order_relaxed), m_SessionLimit.load (std::memory_order_relaxed),
				m_Refused.load (std::memory_order_relaxed), m_IdleSeconds.load (std::memory_order_relaxed),
				m_IdleExpirations.load (std::memory_order_relaxed) };
		}

		/// Admit on the service thread. An incoming session must own
		/// its pending slot. Only it can replace an existing identity.
		/// A capacity refusal terminates the candidate.
		bool AddNTCP2Session (std::shared_ptr<NTCP2Session> session, bool incoming = false);
		void RemoveNTCP2Session (std::shared_ptr<NTCP2Session> session);
		std::shared_ptr<NTCP2Session> FindNTCP2Session (const i2p::data::IdentHash & ident);
		// Returns true if the encrypted X value (first 8 bytes, as in Java)
		// was already seen within NTCP2_HANDSHAKE_REPLAY_TIMEOUT. Inserts the
		// value atomically so concurrent handshakes cannot both pass.
		bool IsHandshakeReplay (const uint8_t * encryptedX);
		// Alice-side equivalent for the encrypted Y in SessionCreated
		// (spec/ntcp2 message 2 replay note). Kept in a separate cache so an
		// X prefix can never alias a Y prefix.
		bool IsHandshakeReplayOutgoing (const uint8_t * encryptedY);

		void ConnectWithProxy (std::shared_ptr<NTCP2Session> conn);
		void Connect (std::shared_ptr<NTCP2Session> conn);

		bool UsingProxy () const { return m_ProxyType != eNoProxy; };
		/// Resolve before the transport executor starts. Failure must abort startup.
		[[nodiscard]] bool UseProxy (ProxyType proxy, const std::string & address, uint16_t port, const std::string & user,
			const std::string & pass);

		/// Install once before startup. A failed worker is terminal.
		void SetStreamTransport (std::shared_ptr<StreamTransport> worker) { m_Stream = std::move (worker); }
		/// The installed transport is immutable throughout the run.
		bool HasStreamWorker () const noexcept { return m_Stream && m_Stream->Running (); }
		void SetLocalAddress (const boost::asio::ip::address & localAddress);
		void SetVersion (int version);
		int GetVersion () const { return m_Version; }

	private:
		struct StreamRun
		{
			NTCP2Server & server;
			boost::asio::steady_timer timer;
			explicit StreamRun (NTCP2Server & owner)
				: server (owner)
				, timer (owner.GetService ())
			{
			}
		};
		struct StreamAttempt
		{
			std::shared_ptr<NTCP2Session> session;
			std::shared_ptr<boost::asio::steady_timer> timer;
		};
		void StartStreams ();
		void ScheduleStreams ();
		void DrainStreams ();
		void ConnectStream (
			const std::shared_ptr<NTCP2Session> & conn, const std::shared_ptr<boost::asio::steady_timer> & timer);
		std::shared_ptr<StreamTransport> m_Stream;
		std::shared_ptr<StreamRun> m_StreamRun;
		std::map<uint64_t, StreamAttempt> m_StreamAttempts;
		uint64_t m_StreamAttempt = 0;

		// Stop and Start may reuse the same executor. A completed
		// accept or sweep from the old run can outlive cancellation.
		std::atomic<uint64_t> m_RunGeneration { 0 };
		template <typename Handler> auto BindServerWait (Handler handler)
		{
			return [this, generation = m_RunGeneration.load (), handler = std::move (handler)] (
					   const boost::system::error_code & ec)
			{
				if (generation == m_RunGeneration.load () && ec != boost::asio::error::operation_aborted) handler (ec);
			};
		}
		void RetireSessions ();
		void ScheduleAccept (bool v6, std::shared_ptr<NTCP2Session> conn = nullptr);
		void HandleAccept (std::shared_ptr<NTCP2Session> conn, const boost::system::error_code & error);
		void HandleAcceptV6 (std::shared_ptr<NTCP2Session> conn, const boost::system::error_code & error);

		std::shared_ptr<boost::asio::steady_timer> ScheduleConnectDeadline (const std::shared_ptr<NTCP2Session> & conn);
		void HandleConnect (const boost::system::error_code & ecode, std::shared_ptr<NTCP2Session> conn,
			std::shared_ptr<boost::asio::steady_timer> timer);
		void HandleProxyConnect (const boost::system::error_code & ecode, std::shared_ptr<NTCP2Session> conn,
			std::shared_ptr<boost::asio::steady_timer> timer);
		bool IsHandshakeReplay (const uint8_t * encrypted, std::unordered_map<uint64_t, uint64_t> & cache);

		// timer
		void ScheduleTermination ();
		void HandleTerminationTimer (const boost::system::error_code & ecode);

	private:
		friend struct NTCP2AdmissionTestAccess;
		void SetSessionLimit (int limit) noexcept;
		int AdjustIdleSeconds () noexcept;
		void SweepSessions (uint64_t ts);
		bool RegisterSession (
			const std::shared_ptr<NTCP2Session> & session, bool incoming, std::shared_ptr<NTCP2Session> & replaced);

		boost::asio::steady_timer m_TerminationTimer;
		// Only the map size counts against the configured limit.
		std::atomic<size_t> m_Occupied { 0 }, m_SessionLimit { 1024 };
		std::atomic<uint64_t> m_Refused { 0 };
		std::atomic<int> m_IdleSeconds { NTCP2_IDLE_MAX_BASE };
		std::atomic<uint64_t> m_IdleExpirations { 0 };
		int m_PreviousPressure = 0;
		std::unique_ptr<boost::asio::ip::tcp::acceptor> m_NTCP2Acceptor, m_NTCP2V6Acceptor;
		std::map<i2p::data::IdentHash, std::shared_ptr<NTCP2Session>> m_NTCP2Sessions;
		// Canonical NTCP2AdmissionAddress keys; endpoint addresses stay intact.
		std::map<boost::asio::ip::address, std::shared_ptr<NTCP2Session>> m_PendingIncomingSessions;

		std::mutex m_HandshakeReplayMutex;
		std::unordered_map<uint64_t, uint64_t> m_HandshakeReplayCache; // incoming X -> expiry (seconds)
		std::unordered_map<uint64_t, uint64_t> m_HandshakeReplayCacheOutgoing; // outgoing Y -> expiry

		ProxyType m_ProxyType;
		std::string m_ProxyAuthorization;
		std::optional<boost::asio::ip::tcp::endpoint> m_ProxyEndpoint;

		std::shared_ptr<boost::asio::ip::tcp::endpoint> m_Address4, m_Address6, m_YggdrasilAddress;
		std::mt19937 m_Rng;
		EstablisherService m_EstablisherService;
		i2p::crypto::AEADChaCha20Poly1305Encryptor m_Encryptor;
		i2p::crypto::AEADChaCha20Poly1305Decryptor m_Decryptor;

		int m_Version;
		std::atomic<bool> m_IsReady;

	public:
		// for HTTP/I2PControl
		const decltype (m_NTCP2Sessions) & GetNTCP2Sessions () const { return m_NTCP2Sessions; };
	};
}
}

#endif

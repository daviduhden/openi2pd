/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NTCP2.
 *
 * Implements the NTCP2 TCP transport: Noise XK handshakes with optional
 * ML-KEM hybrid key exchange, AEAD-ChaCha20-Poly1305 data framing,
 * SipHash length obfuscation, and padding/options/termination blocks.
 * Handshakes validate timestamps, low-order X25519 outputs and block
 * sizes, while Boost.Asio session state machines enforce handshake,
 * replay, pending-connection and send-queue bounds.
 *
 */

#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/hmac.h>
#include <stdlib.h>
#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>
#include <vector>
#include <chrono>
#include <limits>
#include <cstring>
#include "Config.h"
#include "Log.h"
#include "I2PEndian.h"
#include "Crypto.h"
#include "SecureBytes.h"
#include "Random.h"
#if OPENSSL_SIPHASH
#include <openssl/core_names.h>
#endif
#include "Siphash.h"
#include "RouterContext.h"
#include "Transports.h"
#include "NetDb.hpp"
#include "HTTP.h"
#include "Blocklist.h"
#include "util.h"
#include "Socks5.h"
#include "NTCP2.h"

#if defined(__linux__) && !defined(_NETINET_IN_H)
#include <linux/in6.h>
#endif

namespace i2p
{
namespace transport
{
	namespace
	{
		bool IsAllZero (const uint8_t * buf, size_t len)
		{
			for (size_t i = 0; i < len; ++i)
				if (buf[i]) return false;
			return true;
		}

		// RFC 7748: an all-zero X25519 output means the peer supplied a
		// low-order point and the result must not be used. OpenSSL reports
		// some of these as errors; check the output as well.
		bool AgreeAndValidate (const i2p::crypto::X25519Keys & keys, const uint8_t * pub, uint8_t * shared)
		{
			// This helper also receives the router's static pair. Never
			// store a peer selection in a context shared by handshakes.
			return keys.AgreeWithFreshContext (pub, shared) && !IsAllZero (shared, 32);
		}

		// Owns one outgoing I2NP frame's messages until its write completes.
		// Cancellation, budget refusal or a setup failure before delivery
		// still runs onDrop for every queued message.
		struct NTCP2MessageBatch
		{
			std::vector<std::shared_ptr<I2NPMessage>> messages;
			bool delivered = false;

			~NTCP2MessageBatch ()
			{
				if (delivered) return;
				for (auto & msg : messages)
					if (msg) msg->Drop ();
			}
		};
	}

	NTCP2Establisher::NTCP2Establisher ()
		: m_BufferLen (0)
		, m_IsLongPadding (false)
	{
		SetVersion (2);
	}

	void NTCP2Padding::WriteOffer (std::span<uint8_t, BlockSize> block)
	{
		block[0] = eNTCP2BlkOptions;
		htobe16buf (block.data () + 1, static_cast<uint16_t> (Offer.size ()));
		std::ranges::copy (Offer, block.begin () + 3);
	}

	NTCP2Padding NTCP2Padding::Merge (std::span<const uint8_t> peer) const
	{
		if (peer.size () < Offer.size ()) return *this;
		// NTCP2Options.merge crosses the directions and lowers an
		// incompatible minimum to the shared maximum. Local zeros
		// force all four dummy and delay fields to remain zero.
		const auto merge = [&peer] (Range local, size_t index)
		{
			auto high = std::min<size_t> (local.high, peer[index + 1]);
			return Range { std::min (high, std::max<size_t> (local.low, peer[index])), high };
		};
		NTCP2Padding result;
		result.m_Send = merge (result.m_Send, 2);
		result.m_Receive = merge (result.m_Receive, 0);
		return result;
	}

	std::optional<NTCP2Padding::Range> NTCP2Padding::SendRange (size_t data, size_t capacity) const
	{
		if (data >= NTCP2_UNENCRYPTED_FRAME_MAX_SIZE) return std::nullopt;
		const size_t room = std::min (capacity, NTCP2_UNENCRYPTED_FRAME_MAX_SIZE - data);
		if (room <= 3) return std::nullopt;
		// NTCPConnection.getPaddingSize measures small messages as
		// 256 bytes. Lower the minimum to allow 16 bytes of variation
		// where possible, then cap the spread at 128 bytes.
		const auto base = std::max<size_t> (256, data);
		auto low = std::min (room - 3, base * m_Send.low / 16);
		const auto high = std::min (room - 3, base * m_Send.high / 16);
		if (high - low < 16) low = high > 16 ? high - 16 : 0;
		return Range { low, std::min (high, low + 128) };
	}

	bool ValidateNTCP2SessionConfirmedPayload (
		std::span<const uint8_t> payload, size_t & routerInfoDataSize, NTCP2Padding * padding)
	{
		routerInfoDataSize = 0;
		// Block header plus at least the RouterInfo flag byte.
		if (payload.size () < NTCP2_BLOCK_HEADER_SIZE + 1) return false;
		NTCP2BlockReader reader (payload);
		const auto first = reader.Next ();
		if (!first || first->type != eNTCP2BlkRouterInfo) return false;
		const size_t size = first->payload.size ();
		if (size < 1 || size > i2p::data::MAX_RI_BUFFER_SIZE + 1) return false;
		NTCP2Padding negotiated;
		bool gotOptions = false, gotPadding = false;
		while (!reader.Done ())
		{
			const auto block = reader.Next ();
			if (!block) return false;
			if (gotPadding) return false;
			if (block->type == eNTCP2BlkOptions)
			{
				// Options may only appear once, before padding.
				if (gotOptions) return false;
				if (padding) negotiated = padding->Merge (block->payload);
				gotOptions = true;
			}
			else if (block->type == eNTCP2BlkPadding)
			{
				// Padding is optional, may appear only once, and must be last.
				if (!reader.Done ()) return false;
				gotPadding = true;
			}
			else
				return false; // I2NP, DateTime, Termination and unknown blocks are illegal here
		}
		routerInfoDataSize = size;
		if (padding) *padding = negotiated;
		return true;
	}

	bool ValidateNTCP2SessionConfirmedPayload (
		const uint8_t * payload, size_t len, size_t & routerInfoDataSize, NTCP2Padding * padding)
	{
		if (!payload)
		{
			routerInfoDataSize = 0;
			return false;
		}
		return ValidateNTCP2SessionConfirmedPayload (
			std::span<const uint8_t> (payload, len), routerInfoDataSize, padding);
	}

	void NTCP2Establisher::SetVersion (int version)
	{
#if OPENSSL_PQ
		if (version >= 3 && version <= 5 && i2p::crypto::CanPublishPQ (version))
		{
			switch (version)
			{
			case 3: m_CryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD; break;
			case 4: m_CryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD; break;
			case 5: m_CryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD; break;
			default: break;
			}
			return;
		}
		m_CryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
		m_IsLongPadding = false;
#else
		(void)version;
		m_CryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
#endif
	}

	bool NTCP2Establisher::KeyDerivationFunction1 (
		const uint8_t * pub, const i2p::crypto::X25519Keys & priv, const uint8_t * rs, const uint8_t * epub)
	{
#if OPENSSL_PQ
		if (m_CryptoType == i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			i2p::crypto::InitNoiseXKState (*this, rs);
		else if (!i2p::crypto::InitNoiseXKStateMLKEM (*this, m_CryptoType, rs))
		{
			// An unsupported hybrid parameter set leaves the Noise state zeroed;
			// continue only with a state that was actually initialised.
			LogPrint (eLogError, "NTCP2: unsupported hybrid handshake crypto type ", (int)m_CryptoType);
			return false;
		}
#else
		i2p::crypto::InitNoiseXKState (*this, rs);
#endif
		// h = SHA256(h || epub)
		MixHash (epub, 32);
		// x25519 between pub and priv
		uint8_t inputKeyMaterial[32] {};
		const i2p::ScopedByteCleanse secret (inputKeyMaterial);
		return AgreeAndValidate (priv, pub, inputKeyMaterial) && MixKey (inputKeyMaterial);
	}

	bool NTCP2Establisher::KDF1Alice ()
	{
		return m_EphemeralKeys && KeyDerivationFunction1 (m_RemoteStaticKey, *m_EphemeralKeys, m_RemoteStaticKey, GetPub ());
	}

	bool NTCP2Establisher::KDF1Bob ()
	{
		const auto & staticKeys = i2p::context.GetNTCP2StaticKeys ();
		return KeyDerivationFunction1 (GetRemotePub (), staticKeys, staticKeys.GetPublicKey (), GetRemotePub ());
	}

	bool NTCP2Establisher::KeyDerivationFunction2 (const uint8_t * epub)
	{
		MixHash (epub, 32);

		// Use the remote public key and our ephemeral private key.
		uint8_t inputKeyMaterial[32] {};
		const i2p::ScopedByteCleanse secret (inputKeyMaterial);
		return m_EphemeralKeys && AgreeAndValidate (*m_EphemeralKeys, GetRemotePub (), inputKeyMaterial)
			&& MixKey (inputKeyMaterial);
	}

	bool NTCP2Establisher::KDF2Alice ()
	{
		return KeyDerivationFunction2 (GetRemotePub ());
	}

	bool NTCP2Establisher::KDF2Bob ()
	{
		return m_EphemeralKeys && KeyDerivationFunction2 (GetPub ());
	}

	bool NTCP2Establisher::KDF3Alice ()
	{
		uint8_t inputKeyMaterial[32] {};
		const i2p::ScopedByteCleanse secret (inputKeyMaterial);
		return AgreeAndValidate (i2p::context.GetNTCP2StaticKeys (), GetRemotePub (), inputKeyMaterial)
			&& MixKey (inputKeyMaterial);
	}

	bool NTCP2Establisher::KDF3Bob ()
	{
		uint8_t inputKeyMaterial[32] {};
		const i2p::ScopedByteCleanse secret (inputKeyMaterial);
		return m_EphemeralKeys && AgreeAndValidate (*m_EphemeralKeys, m_RemoteStaticKey, inputKeyMaterial)
			&& MixKey (inputKeyMaterial);
	}

	void NTCP2Establisher::CreateEphemeralKey ()
	{
		m_EphemeralKeys = i2p::transport::transports.GetNextX25519KeysPair ();
		if (m_EphemeralKeys && !m_EphemeralKeys->HasPrivateKey ())
		{
			// A pooled pair whose generation failed must never be used: the
			// SessionRequest/SessionCreated would carry an all-zero X/Y.
			LogPrint (eLogWarning, "NTCP2: ephemeral key generation failed, retrying");
			if (!m_EphemeralKeys->GenerateKeys ())
				LogPrint (eLogError, "NTCP2: no usable ephemeral key; the handshake will abort");
		}
	}

	void NTCP2Establisher::ApplyPadding (uint8_t * padding, size_t paddingLength)
	{
		MixHash (padding, paddingLength);
	}

	bool NTCP2Establisher::CreateSessionRequestMessage (std::mt19937 & rng)
	{
		if (!HasUsableEphemeralKey ())
		{
			LogPrint (eLogError, "NTCP2: no usable ephemeral key for SessionRequest");
			return false;
		}
		// spec/ntcp2 Published Addresses: Alice must validate Bob's static
		// key and IV before connecting. A zero value is not a valid X25519
		// point; the high bit is reserved for the hybrid PQ marker and must
		// be clear on the published static key (Java
		// OutboundNTCP2State:252-256).
		if (IsAllZero (m_RemoteStaticKey, 32) || (m_RemoteStaticKey[31] & 0x80))
		{
			LogPrint (eLogWarning, "NTCP2: Invalid remote static key");
			return false;
		}
		if (IsAllZero (m_IV, 16))
		{
			LogPrint (eLogWarning, "NTCP2: Invalid remote IV");
			return false;
		}
		size_t offset = 0;
		// encrypt X
		i2p::crypto::CBCEncryption encryption;
		encryption.SetKey (m_RemoteIdentHash);
#if OPENSSL_PQ
		if (m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			uint8_t pub[32];
			memcpy (pub, GetPub (), 32);
			pub[31] |= 0x80; // set highest bit
			encryption.Encrypt (pub, 32, m_IV, m_Buffer); // X
			//  ML-KEM encap_key
			m_PQKeys = i2p::crypto::CreateMLKEMKeys (m_CryptoType);
			if (!m_PQKeys || !m_PQKeys->GenerateKeys ()) return false;
		}
		else
			encryption.Encrypt (GetPub (), 32, m_IV, m_Buffer); // X
#else
		encryption.Encrypt (GetPub (), 32, m_IV, m_Buffer); // X
#endif
		memcpy (m_IV, m_Buffer + 16, 16); // save last block as IV for SessionCreated
		offset += 32;
		// encryption key for next block
		if (!KDF1Alice ()) return false;
		size_t maxPaddingLength
			= m_IsLongPadding ? NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE : NTCP2_SESSION_HANDSHAKE_MAX_SIZE;
		maxPaddingLength -= 64;
		size_t maxMsgSize = m_MaxMsgSize;
#if OPENSSL_PQ
		if (m_PQKeys)
		{
			// ML-KEM frame
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (m_CryptoType);
			std::vector<uint8_t> encapsKey (keyLen);
			if (!m_PQKeys || !m_PQKeys->GetPublicKey (encapsKey.data ())) return false;
			// encrypt encapsKey
			if (!Encrypt (encapsKey.data (), m_Buffer + offset, keyLen))
			{
				LogPrint (eLogWarning, "NTCP2: SessionRequest ML-KEM encap_key frame AEAD encryption failed ");
				return false;
			}
			MixHash (m_Buffer + offset, keyLen + 16); // h = SHA256(h || ciphertext)
			offset += keyLen + 16;
			maxPaddingLength = offset + 32; // 32 bytes following options block size
			// adjust max msg size because we might send smaller message that we
			// can receive
			maxMsgSize = NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE + i2p::crypto::MLKEM1024_KEY_LENGTH + 16;
			if (maxMsgSize > m_MaxMsgSize) maxMsgSize = m_MaxMsgSize;
		}
#endif
		// Keep the generated padding within the per-version maximum. The
		// local generation policy may be smaller, but must never emit a value
		// that a conforming peer is required to reject (spec/ntcp2-hybrid).
		const size_t versionMaxPadding = NTCP2GetMaxHandshakePadding (GetVersion (), false);
		if (maxPaddingLength > versionMaxPadding) maxPaddingLength = versionMaxPadding;
		// calculate padding length
		if (offset + 32 + maxPaddingLength > maxMsgSize) maxPaddingLength = maxMsgSize - offset - 32;
		auto paddingLength = maxPaddingLength ? rng () % maxPaddingLength : 0;
		// fill options
		uint8_t options[32]; // actual options size is 16 bytes
		memset (options, 0, 16);
		options[0] = static_cast<uint8_t> (i2p::context.GetNetID ()); // network ID
		options[1] = 2; // ver, always 2 regardless actual version
		htobe16buf (options + 2, static_cast<uint16_t> (paddingLength)); // padLen
		// calculate m3p2Len
		auto riBuffer = i2p::context.CopyRouterInfoBuffer ();
		if (!riBuffer)
		{
			LogPrint (eLogError, "NTCP2: Local RouterInfo is unavailable for SessionRequest");
			return false;
		}
		auto bufLen = riBuffer->GetBufferLen ();
		size_t part2Len = bufLen + 4 + 16; // RI block and MAC
		if (part2Len > NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE || part2Len > std::numeric_limits<uint16_t>::max ())
		{
			LogPrint (eLogError, "NTCP2: Local RouterInfo is too large for SessionConfirmed (", part2Len, " bytes)");
			return false;
		}
		// Keep a maximum-size RI usable by omitting the optional
		// block when it cannot fit the advertised part 2 length.
		constexpr size_t offerSize = NTCP2Padding::BlockSize;
		const bool sendOffer = part2Len <= NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE - offerSize;
		if (sendOffer) part2Len += offerSize;
		m3p2Len = static_cast<uint16_t> (part2Len);
		htobe16buf (options + 4, m3p2Len);
		// 2 bytes reserved
		htobe32buf (options + 8,
			static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000)); // tsA, rounded to seconds
		// 4 bytes reserved
		// encrypt options
		if (!Encrypt (options, m_Buffer + offset, 16))
		{
			LogPrint (eLogWarning, "NTCP2: SessionRequest options frame AEAD encryption failed");
			return false;
		}
		MixHash (m_Buffer + offset, 32);
		offset += 32;
		// padding
		if (paddingLength)
		{
			try
			{
				i2p::crypto::FillRandomBytes (std::span { m_Buffer + offset, paddingLength });
			}
			catch (const std::runtime_error &)
			{
				LogPrint (eLogError, "NTCP2: SessionRequest randomness unavailable");
				return false;
			}
			MixHash (m_Buffer + offset, paddingLength);
		}
		m_BufferLen = offset + paddingLength;
		// create m3p2 payload (RouterInfo block) for SessionConfirmed
		m_SessionConfirmedBuffer = std::make_unique_for_overwrite<uint8_t[]> (m3p2Len + 48); // m3p1 is 48 bytes
		uint8_t * m3p2 = m_SessionConfirmedBuffer.get () + 48;
		m3p2[0] = eNTCP2BlkRouterInfo; // block
		htobe16buf (m3p2 + 1, static_cast<uint16_t> (bufLen + 1)); // flag + RI
		m3p2[3] = 0; // flag
		memcpy (m3p2 + 4, riBuffer->data (), bufLen); // TODO: eliminate extra copy
		if (sendOffer) NTCP2Padding::WriteOffer (std::span<uint8_t, offerSize> (m3p2 + 4 + bufLen, offerSize));

		return true;
	}

	bool NTCP2Establisher::CreateSessionCreatedMessage (std::mt19937 & rng)
	{
		if (!HasUsableEphemeralKey ())
		{
			LogPrint (eLogError, "NTCP2: no usable ephemeral key for SessionCreated");
			return false;
		}
		size_t offset = 0;
		// encrypt Y
		i2p::crypto::CBCEncryption encryption;
		encryption.SetKey (i2p::context.GetIdentHash ());
		encryption.Encrypt (GetPub (), 32, m_IV, m_Buffer); // Y
		offset += 32;
		// encryption key for next block (m_K)
		if (!KDF2Bob ()) return false;
		size_t maxPaddingLength
			= m_IsLongPadding ? NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE : NTCP2_SESSION_HANDSHAKE_MAX_SIZE;
		maxPaddingLength -= 64;
		size_t maxMsgSize = m_MaxMsgSize;
#if OPENSSL_PQ
		if (m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			if (!m_PQKeys) return false;
			size_t cipherTextLen = i2p::crypto::GetMLKEMCipherTextLen (m_CryptoType);
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			uint8_t sharedSecret[32] {};
			const i2p::ScopedByteCleanse secret (sharedSecret);
			if (!m_PQKeys->Encaps (kemCiphertext.data (), sharedSecret)) return false;
			if (!Encrypt (kemCiphertext.data (), m_Buffer + offset, cipherTextLen))
			{
				LogPrint (eLogWarning, "NTCP2: SessionCreated ML-KEM ciphertext section AEAD encryption failed");
				return false;
			}
			MixHash (m_Buffer + offset, cipherTextLen + 16); // encrypt ML-KEM frame
			if (!MixKey (sharedSecret)) return false;
			secret.Clear ();
			offset += cipherTextLen + 16;
			maxPaddingLength = offset + 32; // 32 bytes following options block size
			// adjust max msg size because we might send smaller message that we
			// can receive
			maxMsgSize = NTCP2_SESSION_HANDSHAKE_LONG_MAX_SIZE + i2p::crypto::MLKEM1024_KEY_LENGTH + 16;
			if (maxMsgSize > m_MaxMsgSize) maxMsgSize = m_MaxMsgSize;
		}
#endif
		// Per-version SessionCreated padding limit (spec/ntcp2-hybrid).
		const size_t versionMaxPadding = NTCP2GetMaxHandshakePadding (GetVersion (), true);
		if (maxPaddingLength > versionMaxPadding) maxPaddingLength = versionMaxPadding;
		// calculate padding length
		if (offset + 32 + maxPaddingLength > maxMsgSize) maxPaddingLength = maxMsgSize - offset - 32;
		auto paddingLength = maxPaddingLength ? rng () % maxPaddingLength : 0;
		uint8_t options[16];
		memset (options, 0, 16);
		htobe16buf (options + 2, static_cast<uint16_t> (paddingLength)); // padLen
		htobe32buf (options + 8,
			static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000)); // tsB, rounded to seconds
		// encrypt options
		if (!Encrypt (options, m_Buffer + offset, 16))
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated failed to encrypt options");
			return false;
		}
		MixHash (m_Buffer + offset, 32); // encrypted options
		offset += 32;
		// padding
		if (paddingLength)
		{
			try
			{
				i2p::crypto::FillRandomBytes (std::span { m_Buffer + offset, paddingLength });
			}
			catch (const std::runtime_error &)
			{
				LogPrint (eLogError, "NTCP2: SessionCreated randomness unavailable");
				return false;
			}
			MixHash (m_Buffer + offset, paddingLength);
		}
		m_BufferLen = offset + paddingLength;
		return true;
	}

	bool NTCP2Establisher::CreateSessionConfirmedMessagePart1 ()
	{
		// part1 48 bytes, n = 1
		const auto & staticKeys = i2p::context.GetNTCP2StaticKeys ();
		if (!Encrypt (staticKeys.GetPublicKey (), m_SessionConfirmedBuffer.get (), 32))
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed failed to encrypt part1");
			return false;
		}
		return true;
	}

	bool NTCP2Establisher::CreateSessionConfirmedMessagePart2 ()
	{
		// part 2
		// update AD again
		MixHash (m_SessionConfirmedBuffer.get (), 48);
		// encrypt m3p2, it must be filled in SessionRequest
		if (!KDF3Alice ()) return false; // MixKey, n = 0
		uint8_t * m3p2 = m_SessionConfirmedBuffer.get () + 48;
		if (!Encrypt (m3p2, m3p2, m3p2Len - 16))
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed failed to encrypt part2");
			return false;
		}
		// update h again
		MixHash (m3p2, m3p2Len); //h = SHA256(h || ciphertext)
		return true;
	}

	bool NTCP2Establisher::ProcessSessionRequestMessage (
		uint16_t & paddingLen, bool & clockSkew, bool & netIdMismatch, bool & pq, bool decryptX)
	{
		clockSkew = false;
		netIdMismatch = false;
		pq = false;
		size_t offset = 0;
		if (decryptX)
		{
			// decrypt X
			auto x = GetRemotePub ();
			i2p::crypto::CBCDecryption decryption;
			decryption.SetKey (i2p::context.GetIdentHash ());
			decryption.Decrypt (m_Buffer, 32, i2p::context.GetNTCP2IV (), x);
			memcpy (m_IV, m_Buffer + 16, 16); // save last block as IV for SessionCreated
			if (x[31] & 0x80)
			{
#if OPENSSL_PQ
				if (m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
				{
					pq = true;
					x[31] &= 0x7F;
				}
#endif
				if (!pq)
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest ML-KEM requested but not supported");
					return false;
				}
			}
			else
				SetVersion (2); // regular x25519 requested
			// Java InboundEstablishState:318-321 and spec/ntcp2 require a valid
			// X25519 point. All-zero is not a point and makes the DH result
			// attacker-known.
			if (IsAllZero (x, 32))
			{
				LogPrint (eLogWarning, "NTCP2: SessionRequest X is zero");
				return false;
			}
			// decryption key for next block
			if (!KDF1Bob ())
			{
				LogPrint (eLogWarning, "NTCP2: SessionRequest KDF failed");
				return false;
			}
		}
		offset += 32;
#if OPENSSL_PQ
		if (pq) return true; // we need to read extra ML-KEM block first
		if (m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (m_CryptoType);
			if (!keyLen) return false;
			std::vector<uint8_t> encapsKey (keyLen);
			if (!Decrypt (m_Buffer + offset, encapsKey.data (), keyLen))
			{
				LogPrint (eLogWarning, "NTCP2: SessionRequest ML-KEM encap_key frame AEAD decryption failed");
				return false;
			}
			MixHash (m_Buffer + offset, keyLen + 16);
			offset += keyLen + 16;
			m_PQKeys = i2p::crypto::CreateMLKEMKeys (m_CryptoType);
			if (!m_PQKeys || !m_PQKeys->SetPublicKey (encapsKey.data ())) return false;
		}
#endif
		// verify MAC and decrypt options block (32 bytes)
		uint8_t options[16];
		if (Decrypt (m_Buffer + offset, options, 16))
		{
			MixHash (m_Buffer + offset, 32);
			offset += 32;
			// options
			if (options[0] && options[0] != i2p::context.GetNetID ())
			{
				// A netID in the options block is authoritative: the peer belongs
				// to a different I2P network. The caller applies the transport ban
				// and logs once; only netId=0 (unspecified) is accepted.
				netIdMismatch = true;
				return false;
			}
			if (options[1] == 2) // ver is always 2
			{
				paddingLen = bufbe16toh (options + 2);
				// spec/ntcp2-hybrid Maximum Padding: never accept a padLen above
				// the per-version table (NTCP2GetMaxHandshakePadding).
				if (!NTCP2IsValidHandshakePadding (GetVersion (), false, paddingLen))
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest padding length ", (int)paddingLen, " exceeds ",
						NTCP2GetMaxHandshakePadding (GetVersion (), false));
					return false;
				}
				// Padding begins immediately after the options block;
				// ApplyPadding() advances m_BufferLen once the read completes.
				m_BufferLen = offset;
				if (paddingLen + offset > NTCP2_SESSION_HANDSHAKE_MAX_SIZE) m_IsLongPadding = true;
				m3p2Len = bufbe16toh (options + 4);
				if (m3p2Len < NTCP2_SESSION_CONFIRMED_PART2_MIN_SIZE)
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest m3p2len=", m3p2Len, " is too short");
					return false;
				}
				if (m3p2Len > NTCP2_SESSION_CONFIRMED_PART2_MAX_SIZE)
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest m3p2len=", m3p2Len, " is too long");
					return false;
				}
				// check timestamp
				auto ts = i2p::util::GetSecondsSinceEpoch ();
				uint32_t tsA = bufbe32toh (options + 8);
				if (tsA > std::numeric_limits<uint32_t>::max () - NTCP2_CLOCK_SKEW)
				{
					LogPrint (eLogError, "NTCP2: SessionRequest tsA is too high ", tsA);
					clockSkew = true;
				}
				else if (tsA < ts - NTCP2_CLOCK_SKEW || tsA > ts + NTCP2_CLOCK_SKEW)
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest time difference ", (int)ts - (int)tsA,
						" exceeds clock skew");
					clockSkew = true;
					// we send SessionCreate to let Alice know our time and then close
					// session
				}
			}
			else
			{
				LogPrint (eLogWarning, "NTCP2: SessionRequest version mismatch ", (int)options[1]);
				return false;
			}
		}
		else
		{
			LogPrint (eLogWarning, "NTCP2: SessionRequest AEAD verification failed ");
			return false;
		}
		return true;
	}

	bool NTCP2Establisher::ProcessSessionCreatedMessage (uint16_t & paddingLen)
	{
		size_t offset = 0;
		// decrypt Y
		i2p::crypto::CBCDecryption decryption;
		decryption.SetKey (m_RemoteIdentHash);
		decryption.Decrypt (m_Buffer + offset, 32, m_IV, GetRemotePub ());
		// Java OutboundNTCP2State:325-328 and spec/ntcp2 require a valid
		// X25519 point; reject an all-zero Y before using it in the DH.
		if (IsAllZero (GetRemotePub (), 32))
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated Y is zero");
			return false;
		}
		offset = 32;
		// decryption key for next block (m_K)
		if (!KDF2Alice ())
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated KDF failed");
			return false;
		}
#if OPENSSL_PQ
		if (m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			if (!m_PQKeys) return false;
			// decrypt kem_ciphertext  frame
			size_t cipherTextLen = i2p::crypto::GetMLKEMCipherTextLen (m_CryptoType);
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			if (!Decrypt (m_Buffer + offset, kemCiphertext.data (), cipherTextLen))
			{
				LogPrint (eLogWarning, "NTCP2: SessionCreated ML-KEM ciphertext section AEAD decryption failed");
				return false;
			}

			MixHash (m_Buffer + offset, cipherTextLen + 16);
			offset += cipherTextLen + 16;
			// decaps
			uint8_t sharedSecret[32] {};
			const i2p::ScopedByteCleanse secret (sharedSecret);
			if (!m_PQKeys || !m_PQKeys->Decaps (kemCiphertext.data (), sharedSecret)) return false;
			if (!MixKey (sharedSecret)) return false;
		}
#endif
		// decrypt options and verify MAC
		uint8_t options[16];
		if (Decrypt (m_Buffer + offset, options, 16))
		{
			MixHash (m_Buffer + offset, 32); // encrypted options
			// options
			paddingLen = bufbe16toh (options + 2);
			if (!NTCP2IsValidHandshakePadding (GetVersion (), true, paddingLen))
			{
				LogPrint (eLogWarning, "NTCP2: SessionCreated padding length ", (int)paddingLen, " exceeds ",
					NTCP2GetMaxHandshakePadding (GetVersion (), true));
				return false;
			}
			// actual padding is not known yet, apply MixHash later
			// check timestamp
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			uint32_t tsB = bufbe32toh (options + 8);
			if (tsB > std::numeric_limits<uint32_t>::max () - NTCP2_CLOCK_SKEW)
			{
				LogPrint (eLogError, "NTCP2: SessionCreated tsB is too high ", tsB);
				return false;
			}
			if (tsB < ts - NTCP2_CLOCK_SKEW || tsB > ts + NTCP2_CLOCK_SKEW)
			{
				LogPrint (
					eLogWarning, "NTCP2: SessionCreated time difference ", (int)ts - (int)tsB, " exceeds clock skew");
				return false;
			}
			offset += 32;
		}
		else
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated AEAD verification failed ");
			return false;
		}
		m_BufferLen = offset;
		return true;
	}

	bool NTCP2Establisher::ProcessSessionConfirmedMessagePart1 ()
	{
		// decrypt S, n = 1
		if (!Decrypt (m_SessionConfirmedBuffer.get (), m_RemoteStaticKey, 32))
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed Part1 AEAD verification failed ");
			return false;
		}
		MixHash (m_SessionConfirmedBuffer.get (), 48);
		return true;
	}

	bool NTCP2Establisher::ProcessSessionConfirmedMessagePart2 (uint8_t * m3p2Buf)
	{
		if (!KDF3Bob ()) // MixKey, n = 0
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed Part2 KDF failed");
			return false;
		}
		if (Decrypt (m_SessionConfirmedBuffer.get () + 48, m3p2Buf, m3p2Len - 16))
			// calculate new h again for KDF data
			MixHash (m_SessionConfirmedBuffer.get () + 48, m3p2Len); // h = SHA256(h || ciphertext)
		else
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed Part2 AEAD verification failed ");
			return false;
		}
		return true;
	}

	NTCP2Session::NTCP2Session (NTCP2Server & server, std::shared_ptr<const i2p::data::RouterInfo> in_RemoteRouter,
		std::shared_ptr<const i2p::data::RouterInfo::Address> addr)
		: TransportSession (in_RemoteRouter, NTCP2_ESTABLISH_TIMEOUT)
		, m_Server (server)
		, m_Socket (m_Server.GetService ())
		, m_ReadTimer (m_Server.GetService ())
		, m_LengthTimer (m_Server.GetService ())
		, m_EstablishTimer (m_Server.GetService ())
		, m_InBudgetTimer (m_Server.GetService ())
		, m_OutBudgetTimer (m_Server.GetService ())
		, m_IsEstablished (false)
		, m_IsTerminated (false)
		, m_IsClockSkew (false)
		, m_Establisher (std::make_shared<NTCP2Establisher> ())
		, m_SendKey (nullptr)
		, m_ReceiveKey (nullptr)
		,
#if OPENSSL_SIPHASH
		m_SendMDCtx (nullptr)
		, m_ReceiveMDCtx (nullptr)
		,
#else
		m_SendSipKey (nullptr)
		, m_ReceiveSipKey (nullptr)
		,
#endif
		m_NextReceivedLen (0)
		, m_NextReceivedBufferSize (0)
		, m_ReceiveSequenceNumber (0)
		, m_SendSequenceNumber (0)
		, m_IsSending (false)
		, m_IsReceiving (false)
		, m_IsTerminating (false)
		, m_PendingTerminationReason (-1)
		, m_PendingRouterInfo (false)
		, m_NextRouterInfoResendTime (0)
		, m_NextPaddingSize (16)
	{
		if (in_RemoteRouter) // Alice
		{
			m_Establisher->m_RemoteIdentHash = GetRemoteIdentity ()->GetIdentHash ();
			if (addr)
			{
				memcpy (m_Establisher->m_RemoteStaticKey, addr->s, 32);
				memcpy (m_Establisher->m_IV, addr->i, 16);
				m_RemoteEndpoint = boost::asio::ip::tcp::endpoint (addr->host, static_cast<uint16_t> (addr->port));
#if OPENSSL_PQ
				if (m_Server.GetVersion () > 2) // we support post quantum in config
					m_Establisher->SetVersion (addr->v);
#endif
				// Long padding is a local generation policy, not a wire
				// requirement: it widens the random padding range only for a
				// peer that publishes a hybrid version and is at least 0.9.69.
				// Every emitted value is still clamped to the per-version
				// maximum (NTCP2GetMaxHandshakePadding), so a conforming peer
				// is never required to reject our handshake.
				if (addr->v > 2 && in_RemoteRouter->GetVersion () >= MAKE_VERSION_NUMBER (0, 9, 69)) // 0.9.69
					m_Establisher->m_IsLongPadding = true;
			}
			else
				LogPrint (eLogWarning, "NTCP2: Missing NTCP2 address");
		}
	}

	NTCP2Session::~NTCP2Session ()
	{
#if OPENSSL_SIPHASH
		if (m_SendMDCtx) EVP_MD_CTX_free (m_SendMDCtx);
		if (m_ReceiveMDCtx) EVP_MD_CTX_free (m_ReceiveMDCtx);
#endif
		OPENSSL_cleanse (m_Kab, sizeof (m_Kab));
		OPENSSL_cleanse (m_Kba, sizeof (m_Kba));
		OPENSSL_cleanse (m_Sipkeysab, sizeof (m_Sipkeysab));
		OPENSSL_cleanse (m_Sipkeysba, sizeof (m_Sipkeysba));
	}

	void NTCP2Session::Terminate ()
	{
		bool isTerminated = m_IsTerminated.exchange (true);
		if (!isTerminated)
		{
			m_IsEstablished = false;
			RetireHandshake ();
			CancelEstablishDeadline ();
			CancelLengthReadDeadline ();
			// A data-phase failure drain and the per-frame read deadline must
			// not outlive the session; the handlers are idempotent but the timer
			// keeps a shared reference to this session.
			m_FailureDrain.Reset ();
			m_InBudgetTimer.cancel ();
			m_OutBudgetTimer.cancel ();
			m_ReadTimer.cancel ();
			boost::system::error_code ec;
			m_Socket.shutdown (boost::asio::ip::tcp::socket::shutdown_both, ec);
			if (ec) LogPrint (eLogDebug, "NTCP2: Couldn't shutdown socket: ", ec.message ());
			m_Socket.close ();
			m_Server.RemoveNTCP2Session (shared_from_this ());
			ConfirmRetirement ();
			transports.PeerDisconnected (shared_from_this ());
			{
				std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
				if (!m_IntermediateQueue.empty ()) m_SendQueue.splice (m_SendQueue.end (), m_IntermediateQueue);
			}
			for (auto & it : m_SendQueue) it->Drop ();
			m_SendQueue.clear ();
			SetSendQueueSize (0);
			if (RetiredByBan ()) return;
			auto remoteIdentity = GetRemoteIdentity ();
			if (remoteIdentity)
			{
				LogPrint (eLogDebug, "NTCP2: Session with ", GetRemoteEndpoint (), " (",
					i2p::data::GetIdentHashAbbreviation (remoteIdentity->GetIdentHash ()), ") terminated");
			}
			else
			{
				LogPrint (eLogDebug, "NTCP2: Session with ", GetRemoteEndpoint (), " terminated");
			}
		}
	}

	void NTCP2Session::Close ()
	{
		RetireHandshake ();
		CancelEstablishDeadline ();
		CancelLengthReadDeadline ();
		m_FailureDrain.Reset ();
		m_ReadTimer.cancel ();
		m_Socket.close ();
	}

	void NTCP2Session::TerminateByTimeout ()
	{
		// The failure drain owns the close while it is pending; its own
		// deadline ends it within NTCP2_AEAD_FAILURE_DRAIN_TIMEOUT seconds.
		if (m_FailureDrain.IsDraining ()) return;
		// If a termination frame is already pending on a stalled write, force
		// the close on the next timeout sweep instead of waiting forever.
		if (m_IsTerminating || m_PendingTerminationReason >= 0)
		{
			// Defer the close: the termination timer may currently be iterating
			// m_NTCP2Sessions, which Terminate() modifies.
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		SendTerminationAndTerminate (eNTCP2IdleTimeout);
	}

	void NTCP2Session::Done ()
	{
		boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
	}

	NegotiatedVersions & RecentVersions () noexcept
	{
		static NegotiatedVersions observations;
		return observations;
	}

	void NTCP2Session::Established (bool congested, const HandshakeContext & handshake)
	{
		if (IsTerminated ()) return;
		if (!IsHandshakeCurrent (handshake)) return;
		CancelEstablishDeadline ();
		m_IsEstablished = true;
		if (IsTerminated ())
		{
			m_IsEstablished = false;
			return;
		}
		m_Version = (uint8_t)handshake.establisher->m_CryptoType - 2;
		RetireHandshake ();
		// Choose once to avoid moving the same deadline at
		// every sweep. Set the congestion cap before notifying
		// Transports, which can shorten it for a publication.
		const auto sample = m_Server.GetRng () ();
		m_IdleJitter = static_cast<int> (sample % (NTCP2_IDLE_JITTER + 1));
		SetTerminationTimeout (congested
				? (NTCP2_TERMINATION_TIMEOUT + static_cast<int> (sample % NTCP2_TERMINATION_TIMEOUT_VARIANCE)) / 2
				: NTCP2_IDLE_MAX_BASE + m_IdleJitter);
		m_NextRouterInfoResendTime = i2p::util::GetSecondsSinceEpoch () + NTCP2_ROUTERINFO_RESEND_INTERVAL
			+ m_Server.GetRng () () % NTCP2_ROUTERINFO_RESEND_INTERVAL_VARIANCE;
		SendQueue ();
		if (!m_RemoteEndpoint.address ().is_unspecified ())
			RecentVersions ().Record (
				false, m_RemoteEndpoint.address ().is_v6 (), m_Version, i2p::util::GetMonotonicSeconds ());
		transports.PeerConnected (shared_from_this ());
	}

	// The AEAD nonce is the 64-bit frame sequence number in little-endian
	// order with a zeroed 4-byte prefix (spec/ntcp2 framing). The counter
	// is per-direction and only increments after the AEAD operation
	// succeeded, so a failed frame never advances the expected nonce.
	void NTCP2Session::CreateNonce (uint64_t seqn, uint8_t * nonce)
	{
		memset (nonce, 0, 4);
		htole64buf (nonce + 4, seqn);
	}

	void NTCP2Session::CreateNextReceivedBuffer (size_t size)
	{
		if (m_NextReceivedBuffer && size <= m_NextReceivedBufferSize) return; // buffer is good, do nothing
		m_NextReceivedBuffer = std::make_unique_for_overwrite<uint8_t[]> (size);
		m_NextReceivedBufferSize = size;
	}

	void NTCP2Session::DeleteNextReceiveBuffer (uint64_t ts)
	{
		if (m_NextReceivedBuffer && !m_IsReceiving
			&& ts > GetLastActivityTimestamp () + NTCP2_RECEIVE_BUFFER_DELETION_TIMEOUT)
		{
			m_NextReceivedBuffer.reset ();
			m_NextReceivedBufferSize = 0;
		}
	}

	/*
	 * @brief Derive the data-phase AEAD and SipHash keys from the final
	 *        Noise chaining key.
	 *
	 * The chain is normative (spec/ntcp2, data phase key derivation): k_ab
	 * and k_ba come from HKDF(ck), ask_master from HKDF(ck, info="ask")
	 * and sip_master from HKDF(ask_master, h || "siphash"). Bob sends with
	 * k_ba and receives with k_ab; Alice does the reverse. Never derive
	 * one direction from the other and never reuse a chaining key after
	 * this call.
	 *
	 * @warning Runs on the session thread exactly once, after the final
	 *          handshake message was authenticated; the derived arrays are
	 *          cleansed in the destructor.
	 */
	bool NTCP2Session::KeyDerivationFunctionDataPhase (const std::shared_ptr<NTCP2Establisher> & establisher)
	{
		if (!establisher) return false;
		uint8_t k[64] {}, sip[64] {}, master[32] {};
		const i2p::ScopedByteCleanse clearKey (k);
		const i2p::ScopedByteCleanse clearSip (sip);
		const i2p::ScopedByteCleanse clearMaster (master);
		uint8_t h[39];
		memcpy (h, establisher->GetH (), 32);
		memcpy (h + 32, "siphash", 7);
		const auto * ck = establisher->GetCK ();
		const bool derived = i2p::crypto::HKDF (ck, nullptr, 0, "", k)
			&& i2p::crypto::HKDF (ck, nullptr, 0, "ask", master, 32)
			&& i2p::crypto::HKDF (master, h, sizeof (h), "", master, 32)
			&& i2p::crypto::HKDF (master, nullptr, 0, "", sip);
		if (derived)
		{
			memcpy (m_Kab, k, 32);
			memcpy (m_Kba, k + 32, 32);
			memcpy (m_Sipkeysab, sip, 32);
			memcpy (m_Sipkeysba, sip + 32, 32);
		}
		return derived;
	}

	bool NTCP2Session::InitializeInboundDataPhase (const std::shared_ptr<NTCP2Establisher> & establisher)
	{
		if (!KeyDerivationFunctionDataPhase (establisher)) return false;
		m_SendKey = m_Kba;
		m_ReceiveKey = m_Kab;
		if (!SetSipKeys (m_Sipkeysba, m_Sipkeysab))
		{
			LogPrint (eLogError, "NTCP2: SipHash provider is unavailable");
			return false;
		}
		memcpy (m_ReceiveIV.buf, m_Sipkeysab + 16, 8);
		memcpy (m_SendIV.buf, m_Sipkeysba + 16, 8);
		return true;
	}

	// Crypto work may finish on the establisher thread. Admit each
	// exact transfer on the socket executor, which owns both timers.
	// Only one handshake operation is outstanding. The transfer retains
	// its handshake snapshot until the async operation completes, so
	// retirement cannot free the buffer while the socket still uses it.
	void NTCP2Session::TransferHandshake (
		bool inbound, const HandshakeContext & handshake, boost::asio::mutable_buffer buffer, HandshakeHandler handler)
	{
		boost::asio::post (m_Server.GetService (),
			[self = shared_from_this (), inbound, handshake, buffer, handler]
			{
				if (self->IsTerminated () || !self->IsHandshakeCurrent (handshake)) return;
				self->WithBudget (inbound, buffer.size (), true,
					[inbound, handshake, buffer, handler] (NTCP2Session & session)
					{
						if (session.IsTerminated () || !session.IsHandshakeCurrent (handshake)) return;
						auto done = [owner = session.shared_from_this (), handshake, handler] (
										const boost::system::error_code & ec, size_t transferred)
						{
							if (!ec && transferred)
								owner->SetLastActivityTimestamp (i2p::util::GetSecondsSinceEpoch ());
							if (!owner->IsTerminated () && owner->IsHandshakeCurrent (handshake))
								((*owner).*handler) (ec, transferred);
						};
						if (inbound)
							boost::asio::async_read (
								session.m_Socket, buffer, boost::asio::transfer_all (), std::move (done));
						else
							boost::asio::async_write (
								session.m_Socket, buffer, boost::asio::transfer_all (), std::move (done));
					});
			});
	}

	void NTCP2Session::SendSessionRequest (const HandshakeContext & handshake)
	{
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (!handshake.establisher->CreateSessionRequestMessage (m_Server.GetEstablisherRng ()))
		{
			LogPrint (eLogWarning, "NTCP2: Send SessionRequest KDF failed");
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		// send message
		m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch ();
		TransferHandshake (false, handshake,
			boost::asio::buffer (handshake.establisher->m_Buffer, handshake.establisher->m_BufferLen),
			&NTCP2Session::HandleSessionRequestSent);
	}

	void NTCP2Session::HandleSessionRequestSent (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		(void)bytes_transferred;
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: Couldn't send SessionRequest message: ", ecode.message ());
			Terminate ();
		}
		else
		{
			// we receive first 64 bytes (32 Y, and 32 ChaCha/Poly frame) first
			// and ML-KEM frame if post quantum
			size_t len = 64;
#if OPENSSL_PQ
			if (handshake.establisher->m_CryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
				len += i2p::crypto::GetMLKEMCipherTextLen (handshake.establisher->m_CryptoType) + 16;
#endif
			TransferHandshake (true, handshake, boost::asio::buffer (handshake.establisher->m_Buffer, len),
				&NTCP2Session::HandleSessionCreatedReceived);
		}
	}

	void NTCP2Session::HandleSessionRequestReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		// The session-level establishment deadline stays armed across
		// every later handshake phase and is retired only by
		// Established()/Terminate()/Close().
		if (!ecode && bytes_transferred) SetLastActivityTimestamp (i2p::util::GetSecondsSinceEpoch ());
		if (IsTerminated ()) return;
		auto handshake = AcquireHandshake ();
		if (!IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionRequest read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), bytes_transferred, handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					handshake.establisher->CreateEphemeralKey ();
					s->ProcessSessionRequest (bytes_transferred, true, handshake);
				});
		}
	}

	void NTCP2Session::ProcessSessionRequest (size_t len, bool first, const HandshakeContext & handshake)
	{
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		LogPrint (eLogDebug, "NTCP2: SessionRequest ", first ? "received " : "updated ", len);
		if (first && m_Server.IsHandshakeReplay (handshake.establisher->m_Buffer))
		{
			LogPrint (eLogWarning, "NTCP2: Replayed SessionRequest from ", m_RemoteEndpoint);
			ReadSomethingAndTerminate ();
			return;
		}
		uint16_t paddingLen = 0;
		bool clockSkew = false, netIdMismatch = false, pq = false;
		if (handshake.establisher->ProcessSessionRequestMessage (paddingLen, clockSkew, netIdMismatch, pq, first))
		{
			// spec/ntcp2 SessionRequest: a peer whose tsA is outside ±60 s still
			// gets SessionCreated, so Alice learns our time, but the session
			// must not be established. Record it and continue the normal message
			// 2 exchange; EstablishSessionAfterSessionConfirmed() terminates
			// with reason 7 once SessionConfirmed arrived (bounded by
			// NTCP2_ESTABLISH_TIMEOUT) and the message 2 write has completed.
			// Closing here instead could drop SessionCreated before it flushes.
			if (clockSkew)
			{
				m_IsClockSkew = true;
				LogPrint (eLogWarning, "NTCP2: Clock skew from ", m_RemoteEndpoint,
					"; answering SessionRequest and terminating after SessionConfirmed");
			}
#if OPENSSL_PQ
			if (pq)
			{
				auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (handshake.establisher->m_CryptoType);
				TransferHandshake (true, handshake,
					boost::asio::buffer (handshake.establisher->m_Buffer + 64, keyLen + 16),
					&NTCP2Session::HandleSessionRequestMLKEMReceived);
				return;
			}
#endif
			if (paddingLen > 0)
			{
				if (handshake.establisher->m_BufferLen + paddingLen <= handshake.establisher->m_MaxMsgSize)
				{
					TransferHandshake (true, handshake,
						boost::asio::buffer (
							handshake.establisher->m_Buffer + handshake.establisher->m_BufferLen, paddingLen),
						&NTCP2Session::HandleSessionRequestPaddingReceived);
				}
				else
				{
					LogPrint (eLogWarning, "NTCP2: SessionRequest padding length ", (int)paddingLen, " is too long");
					boost::asio::post (
						m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
				}
			}
			else
			{
				// spec/ntcp2 SessionRequest: Bob must fail if any incoming data
				// remains after validating message 1 and its padding. Socket
				// state and the socket RNG belong to the server executor.
				boost::asio::post (m_Server.GetService (),
					[s = shared_from_this (), handshake] ()
					{
						if (s->IsHandshakeCurrent (handshake)) s->CompleteSessionRequestOnSocket (false);
					});
			}
		}
		else
		{
			if (netIdMismatch && !m_RemoteEndpoint.address ().is_unspecified ())
			{
				// A SessionRequest netID that is neither 0 nor ours means the peer
				// is on another I2P network; ban the source at the transport level
				// so it cannot keep occupying handshake slots. Logged once here
				// instead of once per message, the parser does not log it at all.
				LogPrint (eLogWarning, "NTCP2: SessionRequest network ID mismatch from ", m_RemoteEndpoint,
					". Expected ", i2p::context.GetNetID (), "; banning address");
				i2p::transport::transports.AddBan (m_RemoteEndpoint.address ());
			}
			ReadSomethingAndTerminate (); // probing resistance
		}
	}

	void NTCP2Session::CompleteSessionRequestOnSocket (bool afterPadding)
	{
		// Socket executor only.
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (HasPendingIncomingData ())
		{
			if (afterPadding)
				LogPrint (eLogWarning, "NTCP2: Extra data after SessionRequest padding from ", m_RemoteEndpoint);
			else
				LogPrint (eLogWarning, "NTCP2: Extra data after SessionRequest from ", m_RemoteEndpoint);
			ReadSomethingAndTerminate ();
			return;
		}
		boost::asio::post (m_Server.GetEstablisherService (),
			[s = shared_from_this (), handshake] ()
			{
				if (!s->IsTerminated () && s->IsHandshakeCurrent (handshake)) s->SendSessionCreated (handshake);
			});
	}

	void NTCP2Session::HandleSessionRequestPaddingReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionRequest padding read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), paddingLength = bytes_transferred, handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					handshake.establisher->ApplyPadding (
						handshake.establisher->m_Buffer + handshake.establisher->m_BufferLen, paddingLength);
					handshake.establisher->m_BufferLen += paddingLength;
					boost::asio::post (s->m_Server.GetService (),
						[s, handshake] ()
						{
							if (s->IsHandshakeCurrent (handshake)) s->CompleteSessionRequestOnSocket (true);
						});
				});
		}
	}

#if OPENSSL_PQ
	void NTCP2Session::HandleSessionRequestMLKEMReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionRequest ML-KEM read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), bytes_transferred, handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					s->ProcessSessionRequest (bytes_transferred + 64, false, handshake);
				});
		}
	}
#endif

	void NTCP2Session::SendSessionCreated (const HandshakeContext & handshake)
	{
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (!handshake.establisher->CreateSessionCreatedMessage (m_Server.GetEstablisherRng ()))
		{
			LogPrint (eLogWarning, "NTCP2: Send SessionCreated KDF failed");
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		// send message
		m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch ();
		TransferHandshake (false, handshake,
			boost::asio::buffer (handshake.establisher->m_Buffer, handshake.establisher->m_BufferLen),
			&NTCP2Session::HandleSessionCreatedSent);
	}

	void NTCP2Session::HandleSessionCreatedReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch () - m_HandshakeInterval;
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), bytes_transferred, handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					s->ProcessSessionCreated (bytes_transferred, handshake);
				});
		}
	}

	void NTCP2Session::CompleteSessionCreatedOnSocket (bool afterPadding)
	{
		// Socket executor only.
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (HasPendingIncomingData ())
		{
			// spec/ntcp2 SessionCreated: Alice must fail if any incoming data
			// remains after validating message 2 and its padding.
			if (afterPadding)
				LogPrint (eLogWarning, "NTCP2: Extra data after SessionCreated padding from ", m_RemoteEndpoint);
			else
				LogPrint (eLogWarning, "NTCP2: Extra data after SessionCreated from ", m_RemoteEndpoint);
			Terminate ();
			return;
		}
		boost::asio::post (m_Server.GetEstablisherService (),
			[s = shared_from_this (), handshake] ()
			{
				if (!s->IsTerminated () && s->IsHandshakeCurrent (handshake)) s->SendSessionConfirmed (handshake);
			});
	}

	void NTCP2Session::ProcessSessionCreated (size_t len, const HandshakeContext & handshake)
	{
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		LogPrint (eLogDebug, "NTCP2: SessionCreated received ", len);
		if (m_Server.IsHandshakeReplayOutgoing (handshake.establisher->m_Buffer))
		{
			LogPrint (eLogWarning, "NTCP2: Replayed SessionCreated from ", m_RemoteEndpoint);
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		uint16_t paddingLen = 0;
		if (handshake.establisher->ProcessSessionCreatedMessage (paddingLen))
		{
			if (paddingLen > 0)
			{
				if (handshake.establisher->m_BufferLen + paddingLen <= handshake.establisher->m_MaxMsgSize)
				{
					TransferHandshake (true, handshake,
						boost::asio::buffer (
							handshake.establisher->m_Buffer + handshake.establisher->m_BufferLen, paddingLen),
						&NTCP2Session::HandleSessionCreatedPaddingReceived);
				}
				else
				{
					LogPrint (eLogWarning, "NTCP2: SessionCreated padding length ", (int)paddingLen, " is too long");
					boost::asio::post (
						m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
				}
			}
			else
			{
				boost::asio::post (m_Server.GetService (),
					[s = shared_from_this (), handshake] ()
					{
						if (s->IsHandshakeCurrent (handshake)) s->CompleteSessionCreatedOnSocket (false);
					});
			}
		}
		else
		{
			if (GetRemoteIdentity ())
				i2p::data::netdb.SetUnreachable (GetRemoteIdentity ()->GetIdentHash (), true); // assume wrong s key
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
		}
	}

	void NTCP2Session::HandleSessionCreatedPaddingReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionCreated padding read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), paddingLength = bytes_transferred, handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					handshake.establisher->ApplyPadding (
						handshake.establisher->m_Buffer + handshake.establisher->m_BufferLen, paddingLength);
					handshake.establisher->m_BufferLen += paddingLength;
					boost::asio::post (s->m_Server.GetService (),
						[s, handshake] ()
						{
							if (s->IsHandshakeCurrent (handshake)) s->CompleteSessionCreatedOnSocket (true);
						});
				});
		}
	}

	void NTCP2Session::SendSessionConfirmed (const HandshakeContext & handshake)
	{
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (!handshake.establisher->CreateSessionConfirmedMessagePart1 ())
		{
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		if (!handshake.establisher->CreateSessionConfirmedMessagePart2 ())
		{
			LogPrint (eLogWarning, "NTCP2: Send SessionConfirmed Part2 KDF failed");
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
			return;
		}
		// send message
		TransferHandshake (false, handshake,
			boost::asio::buffer (
				handshake.establisher->m_SessionConfirmedBuffer.get (), handshake.establisher->m3p2Len + 48),
			&NTCP2Session::HandleSessionConfirmedSent);
	}

	void NTCP2Session::HandleSessionConfirmedSent (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		(void)bytes_transferred;
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: Couldn't send SessionConfirmed message: ", ecode.message ());
			Terminate ();
		}
		else
		{
			ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: SessionConfirmed sent");
			if (!KeyDerivationFunctionDataPhase (handshake.establisher))
			{
				Terminate ();
				return;
			}
			// Alice data phase keys
			m_SendKey = m_Kab;
			m_ReceiveKey = m_Kba;
			if (!SetSipKeys (m_Sipkeysab, m_Sipkeysba))
			{
				LogPrint (eLogError, "NTCP2: SipHash provider is unavailable");
				Terminate ();
				return;
			}
			memcpy (m_ReceiveIV.buf, m_Sipkeysba + 16, 8);
			memcpy (m_SendIV.buf, m_Sipkeysab + 16, 8);
			Established (false, handshake);
			ReceiveLength ();
		}
	}

	void NTCP2Session::HandleSessionCreatedSent (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		(void)bytes_transferred;
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: Couldn't send SessionCreated message: ", ecode.message ());
			Terminate ();
		}
		else
		{
			ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: SessionCreated sent");
			handshake.establisher->m_SessionConfirmedBuffer
				= std::make_unique_for_overwrite<uint8_t[]> (handshake.establisher->m3p2Len + 48);
			TransferHandshake (true, handshake,
				boost::asio::buffer (
					handshake.establisher->m_SessionConfirmedBuffer.get (), handshake.establisher->m3p2Len + 48),
				&NTCP2Session::HandleSessionConfirmedReceived);
		}
	}

	void NTCP2Session::HandleSessionConfirmedReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		(void)bytes_transferred;
		auto handshake = AcquireHandshake ();
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: SessionConfirmed read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch () - m_HandshakeInterval;
			boost::asio::post (m_Server.GetEstablisherService (),
				[s = shared_from_this (), handshake] ()
				{
					if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
					s->ProcessSessionConfirmed (handshake);
				});
		}
	}

	void NTCP2Session::ProcessSessionConfirmed (const HandshakeContext & handshake)
	{
		// run on establisher thread
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: SessionConfirmed received");
		// part 1
		if (handshake.establisher->ProcessSessionConfirmedMessagePart1 ())
		{
			// part 2
			auto buf = std::make_shared<std::vector<uint8_t>> (handshake.establisher->m3p2Len - 16); // -MAC
			if (handshake.establisher->ProcessSessionConfirmedMessagePart2 (buf->data ()))
			{
				// payload
				// RI block must be first, then optional Options and (last) Padding.
				size_t size = 0;
				NTCP2Padding padding;
				if (!ValidateNTCP2SessionConfirmedPayload (
						std::span<const uint8_t> (buf->data (), buf->size ()), size, &padding))
				{
					boost::asio::post (m_Server.GetService (),
						[s = shared_from_this (), handshake] ()
						{
							if (s->IsHandshakeCurrent (handshake)) s->RejectSessionConfirmedPayload (handshake);
						});
					return;
				}
				boost::asio::post (m_Server.GetService (),
					[s = shared_from_this (), handshake, buf, size, padding] ()
					{
						if (s->IsHandshakeCurrent (handshake))
							s->EstablishSessionAfterSessionConfirmed (handshake, buf, size, padding);
					});
			}
			else
				boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
		}
		else
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
	}

	void NTCP2Session::RejectSessionConfirmedPayload (const HandshakeContext & handshake)
	{
		// Socket executor only.
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		LogPrint (eLogWarning, "NTCP2: Malformed SessionConfirmed payload from ", m_RemoteEndpoint);
		// Java derives the data-phase keys before failInboundEstablishment,
		// so the peer receives an authenticated reason 9 Termination.
		if (!InitializeInboundDataPhase (handshake.establisher))
		{
			Terminate ();
			return;
		}
		SendTerminationAndTerminate (eNTCP2AEADFramingError);
	}

	void NTCP2Session::EstablishSessionAfterSessionConfirmed (const HandshakeContext & handshake,
		std::shared_ptr<std::vector<uint8_t>> buf, size_t size, NTCP2Padding padding)
	{
		// run on main NTCP2 thread
		if (IsTerminated () || !IsHandshakeCurrent (handshake)) return;
		if (!InitializeInboundDataPhase (handshake.establisher))
		{
			Terminate ();
			return;
		}
		// We need the derived keys before any termination sent during the
		// RouterInfo validation below.
		i2p::data::RouterInfo ri (buf->data () + 4, size - 1); // 1 byte block type + 2 bytes size + 1 byte flag
		if (ri.HasForeignNetId ())
		{
			// The signed properties carry a non-zero netId that is not ours, so
			// this RouterInfo belongs to another I2P network. It is rejected
			// like any malformed RI (IsUnreachable stays set), but the reason is
			// distinct and the source is banned at the transport level.
			LogPrint (
				eLogError, "NTCP2: RouterInfo with foreign netId in SessionConfirmed from ", GetRemoteEndpoint ());
			auto ident = ri.GetIdentHash ();
			i2p::data::netdb.SetUnreachable (ident, true);
			if (!m_RemoteEndpoint.address ().is_unspecified ())
				i2p::transport::transports.AddBan (m_RemoteEndpoint.address ());
			SendTerminationAndTerminate (eNTCP2Banned);
			return;
		}
		if (ri.IsUnreachable ())
		{
			LogPrint (
				eLogError, "NTCP2: RouterInfo verification failed in SessionConfirmed from ", GetRemoteEndpoint ());
			SendTerminationAndTerminate (eNTCP2RouterInfoSignatureVerificationFail);
			return;
		}
		LogPrint (eLogDebug, "NTCP2: SessionConfirmed from ", GetRemoteEndpoint (), " (",
			i2p::data::GetIdentHashAbbreviation (ri.GetIdentHash ()), ")");
		// Java InboundEstablishState.gotRI validates the advertised static
		// key and address mismatch before storing the RouterInfo. Rejecting
		// here also avoids a netDb side effect from an unauthenticated or
		// mismatched msg3 payload.
		const auto remoteAddress = m_RemoteEndpoint.address ();
		const auto transport = remoteAddress.is_v4 ()
			? i2p::data::RouterInfo::eNTCP2V4
			: (i2p::util::net::IsYggdrasilAddress (remoteAddress) ? i2p::data::RouterInfo::eNTCP2V6Mesh
																  : i2p::data::RouterInfo::eNTCP2V6);
		auto addr = ri.SelectAddress (transport, &remoteAddress, handshake.establisher->m_RemoteStaticKey);
		if (!addr)
		{
			LogPrint (eLogError, "NTCP2: Address not found in SessionConfirmed");
			SendTerminationAndTerminate (eNTCP2IncorrectSParameter);
			return;
		}
		if (memcmp (handshake.establisher->m_RemoteStaticKey, addr->s, 32))
		{
			LogPrint (eLogError, "NTCP2: Wrong static key in SessionConfirmed");
			if (addr->IsPublishedNTCP2 ()) i2p::transport::transports.AddBan (m_RemoteEndpoint.address ());
			SendTerminationAndTerminate (eNTCP2IncorrectSParameter);
			return;
		}
		// SessionRequest was outside the ±NTCP2_CLOCK_SKEW window.
		// SessionCreated was sent (so Alice could correct her clock) and has
		// been flushed: message 3 was only read after its write completed.
		// Now terminate with reason 7 and record the peer in its profile so
		// retries are not immediate. RouterProfile has no dedicated skew
		// counter, so the existing unreachable marking is reused; it expires
		// with the profile.
		if (m_IsClockSkew)
		{
			LogPrint (
				eLogWarning, "NTCP2: Clock skew with ", GetRemoteEndpoint (), "; terminating after SessionConfirmed");
			i2p::data::UpdateRouterProfile (ri.GetIdentHash (),
				[] (std::shared_ptr<i2p::data::RouterProfile> profile)
				{
					if (profile) profile->Unreachable (true);
				});
			SendTerminationAndTerminate (eNTCP2ClockSkew);
			return;
		}
		const auto existing = i2p::data::netdb.FindRouter (ri.GetIdentHash ());
		const bool isOlder = existing
			&& ri.GetTimestamp () + i2p::data::NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL < existing->GetTimestamp ();
		const bool hostMismatch = addr->IsPublishedNTCP2 () && m_RemoteEndpoint.address () != addr->host
			&& (!m_RemoteEndpoint.address ().is_v6 ()
				|| (i2p::util::net::IsYggdrasilAddress (m_RemoteEndpoint.address ())
						? memcmp (m_RemoteEndpoint.address ().to_v6 ().to_bytes ().data () + 1,
							  addr->host.to_v6 ().to_bytes ().data () + 1, 7)
						: // from the same yggdrasil subnet
						memcmp (m_RemoteEndpoint.address ().to_v6 ().to_bytes ().data (),
							addr->host.to_v6 ().to_bytes ().data (), 8))); // temporary address
		if (hostMismatch)
		{
			if (isOlder) // older router?
				i2p::data::UpdateRouterProfile (ri.GetIdentHash (),
					[] (std::shared_ptr<i2p::data::RouterProfile> profile)
					{
						if (profile) profile->Duplicated (); // mark router as duplicated in profile
					});
			else
				LogPrint (eLogInfo, "NTCP2: Host mismatch between published address ", addr->host,
					" and actual endpoint ", m_RemoteEndpoint.address ());
			SendTerminationAndTerminate (eNTCP2Banned);
			return;
		}
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (ts > ri.GetTimestamp () + i2p::data::NETDB_MIN_EXPIRATION_TIMEOUT * 1000LL) // 90 minutes
		{
			LogPrint (eLogError, "NTCP2: RouterInfo is too old in SessionConfirmed for ",
				(ts - ri.GetTimestamp ()) / 1000LL, " seconds");
			SendTerminationAndTerminate (eNTCP2Message3Error);
			return;
		}
		if (ts + i2p::data::NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL < ri.GetTimestamp ()) // 2 minutes
		{
			LogPrint (
				eLogError, "NTCP2: RouterInfo is from future for ", (ri.GetTimestamp () - ts) / 1000LL, " seconds");
			SendTerminationAndTerminate (eNTCP2Message3Error);
			return;
		}
		if (ri.GetVersion () < i2p::data::NETDB_MIN_ALLOWED_VERSION && !ri.IsHighBandwidth ())
		{
			LogPrint (eLogInfo, "NTCP2: Router version ", ri.GetVersion (), " is too old in SessionConfirmed");
			SendTerminationAndTerminate (eNTCP2Banned);
			return;
		}
		// update RouterInfo in netdb
		auto ri1 = i2p::data::netdb.AddRouterInfo (
			ri.GetBuffer (), static_cast<int> (ri.GetBufferLen ())); // ri1 points to one from netdb now
		if (!ri1)
		{
			LogPrint (eLogError, "NTCP2: Couldn't update RouterInfo from SessionConfirmed in netdb");
			SendTerminationAndTerminate (eNTCP2Message3Error);
			return;
		}
		if (isOlder && ri1->HasProfile ())
		{
			auto profile = i2p::data::GetRouterProfile (ri1->GetIdentHash ()); // retrieve profile
			if (profile && profile->IsDuplicated ())
			{
				SendTerminationAndTerminate (eNTCP2Banned);
				return;
			}
		}
		m_Padding = padding;

		// ready to communicate
		SetRemoteIdentity (ri1->GetRouterIdentity ());
		if (m_Server.AddNTCP2Session (shared_from_this (), true))
		{
			Established (ri1->GetCongestion () == i2p::data::RouterInfo::eRejectAll, handshake);
			ReceiveLength ();
		}
		else
			Terminate ();
	}

	bool NTCP2Session::SetSipKeys (const uint8_t * sendSipKey, const uint8_t * receiveSipKey)
	{
		if (!sendSipKey || !receiveSipKey) return false;
#if OPENSSL_SIPHASH
		auto makeContext = [] (const uint8_t * key) -> EVP_MD_CTX *
		{
			EVP_PKEY * sipKey = EVP_PKEY_new_raw_private_key (EVP_PKEY_SIPHASH, nullptr, key, 16);
			if (!sipKey) return nullptr;
			EVP_MD_CTX * md = EVP_MD_CTX_new ();
			EVP_PKEY_CTX * pkeyCtx = nullptr;
			size_t macSize = 8;
			OSSL_PARAM params[2]
				= { OSSL_PARAM_construct_size_t (OSSL_MAC_PARAM_SIZE, &macSize), OSSL_PARAM_construct_end () };
			const bool ok = md && EVP_DigestSignInit (md, &pkeyCtx, nullptr, nullptr, sipKey) == 1 && pkeyCtx
				&& EVP_PKEY_CTX_set_params (pkeyCtx, params) == 1;
			EVP_PKEY_free (sipKey);
			if (!ok)
			{
				EVP_MD_CTX_free (md);
				return nullptr;
			}
			return md;
		};
		EVP_MD_CTX * send = makeContext (sendSipKey);
		if (!send) return false;
		EVP_MD_CTX * receive = makeContext (receiveSipKey);
		if (!receive)
		{
			EVP_MD_CTX_free (send);
			return false;
		}
		if (m_SendMDCtx) EVP_MD_CTX_free (m_SendMDCtx);
		if (m_ReceiveMDCtx) EVP_MD_CTX_free (m_ReceiveMDCtx);
		m_SendMDCtx = send;
		m_ReceiveMDCtx = receive;
#else
		m_SendSipKey = sendSipKey;
		m_ReceiveSipKey = receiveSipKey;
#endif
		return true;
	}

	NTCP2Session::HandshakeContext NTCP2Session::AcquireHandshake () const
	{
		std::lock_guard<std::mutex> l (m_HandshakeMutex);
		return HandshakeContext { m_Establisher, m_HandshakeGeneration.load (std::memory_order_relaxed) };
	}

	NTCP2Session::HandshakeContext NTCP2Session::BeginHandshake (bool create)
	{
		std::lock_guard<std::mutex> l (m_HandshakeMutex);
		if (create && !m_Establisher) m_Establisher = std::make_shared<NTCP2Establisher> ();
		if (!m_Establisher) return { };
		const auto generation = m_HandshakeGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		return HandshakeContext { m_Establisher, generation };
	}

	void NTCP2Session::RetireHandshake ()
	{
		m_HandshakeGeneration.fetch_add (1, std::memory_order_relaxed);
		std::shared_ptr<NTCP2Establisher> retired;
		{
			std::lock_guard<std::mutex> l (m_HandshakeMutex);
			retired.swap (m_Establisher);
		}
		// Destruction happens outside the lock.
	}

	bool NTCP2Session::IsHandshakeCurrent (const HandshakeContext & handshake) const
	{
		return handshake.establisher && handshake.generation == m_HandshakeGeneration.load (std::memory_order_relaxed);
	}

	void NTCP2Session::ClientLogin ()
	{
		if (IsTerminated ()) return;
		auto handshake = BeginHandshake (false);
		if (!IsHandshakeCurrent (handshake))
		{
			Terminate ();
			return;
		}
		// Start the establishment budget after the TCP connect (or proxy
		// handshake) completes, matching Java NTCPTransport.ESTABLISH_TIMEOUT
		// rather than counting connect time against the handshake.
		SetTerminationTimeout (NTCP2_ESTABLISH_TIMEOUT);
		SetLastActivityTimestamp (i2p::util::GetSecondsSinceEpoch ());
		ScheduleEstablishDeadline ();
		// Version selection and ephemeral key generation belong to the
		// establisher service so a pooled-key refill never blocks the socket
		// service. Outbound NTCP2 always uses the version negotiated from the
		// peer's RouterInfo; the former random downgrade diverged from Java.
		boost::asio::post (m_Server.GetEstablisherService (),
			[s = shared_from_this (), handshake] ()
			{
				if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
				handshake.establisher->SetVersion (NTCP2SelectOutboundVersion (handshake.establisher->GetVersion ()));
				handshake.establisher->CreateEphemeralKey ();
				s->SendSessionRequest (handshake);
			});
	}

	void NTCP2Session::ServerLogin (int version)
	{
		if (IsTerminated ()) return;
		auto handshake = BeginHandshake (true);
		if (!IsHandshakeCurrent (handshake))
		{
			Terminate ();
			return;
		}
		handshake.establisher->SetVersion (version);
		SetTerminationTimeout (NTCP2_ESTABLISH_TIMEOUT);
		SetLastActivityTimestamp (i2p::util::GetSecondsSinceEpoch ());
		ScheduleEstablishDeadline ();
		const auto generation = m_EstablishGeneration.load (std::memory_order_relaxed);
		WithBudget (true, 64, true,
			[generation, handshake] (NTCP2Session & session)
			{
				if (generation != session.m_EstablishGeneration.load (std::memory_order_relaxed)) return;
				if (!session.IsHandshakeCurrent (handshake)) return;
				boost::asio::async_read (session.m_Socket, boost::asio::buffer (handshake.establisher->m_Buffer, 64),
					boost::asio::transfer_all (),
					[self = session.shared_from_this (), generation, handshake] (
						const boost::system::error_code & ecode, size_t transferred)
					{
						if (generation == self->m_EstablishGeneration.load (std::memory_order_relaxed)
							&& self->IsHandshakeCurrent (handshake))
							self->HandleSessionRequestReceived (ecode, transferred);
					});
			});
	}

	void NTCP2Session::ScheduleEstablishDeadline ()
	{
		const auto generation = m_EstablishGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		m_EstablishTimer.cancel ();
		m_EstablishTimer.expires_after (std::chrono::seconds (NTCP2_ESTABLISH_TIMEOUT));
		m_EstablishTimer.async_wait (
			[weak = weak_from_this (), generation] (const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock ()) self->HandleEstablishDeadline (ecode, generation);
			});
	}

	void NTCP2Session::CancelEstablishDeadline ()
	{
		// Handshake callbacks may terminate from the establisher thread.
		// Revoke callbacks immediately, but mutate the timer only on its
		// executor. A delayed cancellation must not cancel a newer arm.
		const auto generation = m_EstablishGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		boost::asio::dispatch (m_Server.GetService (),
			[weak = weak_from_this (), generation] ()
			{
				if (auto self = weak.lock ();
					self && generation == self->m_EstablishGeneration.load (std::memory_order_relaxed))
					self->m_EstablishTimer.cancel ();
			});
	}

	void NTCP2Session::HandleEstablishDeadline (const boost::system::error_code & ecode, uint64_t generation)
	{
		if (ecode == boost::asio::error::operation_aborted
			|| generation != m_EstablishGeneration.load (std::memory_order_relaxed))
			return;
		if (IsTerminated () || IsEstablished ()) return;
		// This total handshake deadline may expire before any data-phase
		// keys exist. Close silently rather than emit a termination frame.
		LogPrint (eLogWarning, "NTCP2: Establishment timed out");
		Terminate ();
	}

	bool NTCP2Session::HasPendingIncomingData ()
	{
		boost::system::error_code ec;
		const auto available = m_Socket.available (ec);
		return !ec && available > 0;
	}

	// Preserve cipher order by keeping one operation per direction
	// outstanding. A waiting write owns the already encrypted frame.
	// Charge at dispatch so delayed timer wakes cannot combine bursts.
	template <typename Start>
	bool NTCP2Session::WithBudget (
		bool inbound, size_t bytes, bool control, Start start, std::shared_ptr<const BandwidthRequest> ticket)
	{
		if (IsTerminated ()) return false;
		try
		{
			// A waiting write may overlap the start of an AEAD drain.
			// Never write or shorten the drain while it is active.
			const auto result = !inbound && m_FailureDrain.IsDraining ()
				? TransportBudget::Result::Wait
				: transports.Budget (inbound).Stream (bytes, control, ticket);
			if (result == TransportBudget::Result::Granted)
			{
				start (*this);
				return true;
			}
			if (result == TransportBudget::Result::Wait)
			{
				auto & timer = inbound ? m_InBudgetTimer : m_OutBudgetTimer;
				timer.expires_after (std::chrono::milliseconds (25));
				timer.async_wait (
					[weak = weak_from_this (), inbound, bytes, control, start = std::move (start),
						ticket = std::move (ticket)] (const boost::system::error_code & ec) mutable
					{
						if (auto self = weak.lock (); self && !self->IsTerminated ())
						{
							if (ec)
								self->Terminate ();
							else
								self->WithBudget (inbound, bytes, control, std::move (start), std::move (ticket));
						}
					});
				return true;
			}
		}
		catch (...)
		{
			// Continuing after setup failure would skip a frame.
			Terminate ();
			throw;
		}
		Terminate ();
		return false;
	}

	void NTCP2Session::ReceiveLength ()
	{
		if (IsTerminated () || m_IsTerminating || m_PendingTerminationReason >= 0) return;
#ifdef __linux__
		const int one = 1;
		if (GetSocket ().is_open ())
			setsockopt (GetSocket ().native_handle (), IPPROTO_TCP, TCP_QUICKACK, &one, sizeof (one));
#endif
		m_LengthReadOffset = 0;
		m_LengthReadGeneration.fetch_add (1, std::memory_order_relaxed);
		m_LengthTimer.cancel ();
		ReadLengthBytes ();
	}

	void NTCP2Session::ReadLengthBytes ()
	{
		if (IsTerminated ()) return;
		if (m_LengthReadOffset >= m_LengthReadBuffer.size ()) return;
		const auto generation = m_LengthReadGeneration.load (std::memory_order_relaxed);
		m_Socket.async_read_some (boost::asio::buffer (m_LengthReadBuffer.data () + m_LengthReadOffset,
									  m_LengthReadBuffer.size () - m_LengthReadOffset),
			[self = shared_from_this (), generation] (
				const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{ self->HandleLengthBytesReceived (ecode, bytes_transferred, generation); });
	}

	void NTCP2Session::HandleLengthBytesReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred, uint64_t generation)
	{
		if (IsTerminated ()) return;
		if (generation != m_LengthReadGeneration.load (std::memory_order_relaxed)) return;
		if (ecode)
		{
			CancelLengthReadDeadline ();
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogWarning, "NTCP2: Receive length read error: ", ecode.message ());
			Terminate ();
			return;
		}
		if (bytes_transferred == 0 || bytes_transferred > m_LengthReadBuffer.size () - m_LengthReadOffset)
		{
			CancelLengthReadDeadline ();
			LogPrint (eLogWarning, "NTCP2: Receive length read made no progress");
			Terminate ();
			return;
		}
		m_LengthReadOffset += bytes_transferred;
		if (m_LengthReadOffset < m_LengthReadBuffer.size ())
		{
			// A valid TCP peer may split the two length bytes across
			// segments. Arm the bound only after a partial length exists:
			// an idle session waiting for the first byte still uses idle
			// termination instead of a short frame timeout.
			ScheduleLengthReadDeadline ();
			ReadLengthBytes ();
			return;
		}
		CancelLengthReadDeadline ();
		ProcessReceivedLength ();
	}

	void NTCP2Session::ScheduleLengthReadDeadline ()
	{
		const auto generation = m_LengthReadGeneration.load (std::memory_order_relaxed);
		m_LengthTimer.expires_after (std::chrono::seconds (NTCP2_INTRA_FRAME_READ_TIMEOUT));
		m_LengthTimer.async_wait (
			[weak = weak_from_this (), generation] (const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock ()) self->HandleLengthReadDeadline (ecode, generation);
			});
	}

	void NTCP2Session::CancelLengthReadDeadline ()
	{
		const auto generation = m_LengthReadGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		boost::asio::dispatch (m_Server.GetService (),
			[weak = weak_from_this (), generation] ()
			{
				if (auto self = weak.lock ();
					self && generation == self->m_LengthReadGeneration.load (std::memory_order_relaxed))
					self->m_LengthTimer.cancel ();
			});
	}

	void NTCP2Session::HandleLengthReadDeadline (const boost::system::error_code & ecode, uint64_t generation)
	{
		if (ecode == boost::asio::error::operation_aborted
			|| generation != m_LengthReadGeneration.load (std::memory_order_relaxed))
			return;
		if (IsTerminated ()) return;
		if (m_LengthReadOffset == 0 || m_LengthReadOffset >= m_LengthReadBuffer.size ()) return;
		if (ecode) LogPrint (eLogWarning, "NTCP2: Length read deadline timer error: ", ecode.message ());
		CancelLengthReadDeadline ();
		if (!IsEstablished ())
		{
			Terminate ();
			return;
		}
		LogPrint (eLogWarning, "NTCP2: Intra-frame read timeout from ", m_RemoteEndpoint);
		SendTerminationAndTerminate (eNTCP2IntraFrameReadTimeout);
	}

	void NTCP2Session::ProcessReceivedLength ()
	{
		if (IsTerminated ()) return;
#if OPENSSL_SIPHASH
		size_t l = 8;
		if (!m_ReceiveMDCtx || EVP_DigestSignInit (m_ReceiveMDCtx, nullptr, nullptr, nullptr, nullptr) != 1
			|| EVP_DigestSignUpdate (m_ReceiveMDCtx, m_ReceiveIV.buf, 8) != 1
			|| EVP_DigestSignFinal (m_ReceiveMDCtx, m_ReceiveIV.buf, &l) != 1 || l != 8)
		{
			LogPrint (eLogError, "NTCP2: SipHash length verification failed");
			Terminate ();
			return;
		}
#else
		if (!m_ReceiveSipKey)
		{
			LogPrint (eLogError, "NTCP2: Missing SipHash receive key");
			Terminate ();
			return;
		}
		i2p::crypto::Siphash<8> (m_ReceiveIV.buf, m_ReceiveIV.buf, 8, m_ReceiveSipKey);
#endif
		// m_LengthReadBuffer holds the network-order length bytes.
		m_NextReceivedLen = bufbe16toh (m_LengthReadBuffer.data ()) ^ le16toh (m_ReceiveIV.key);
		LogPrint (eLogDebug, "NTCP2: Received length ", m_NextReceivedLen);
		if (m_NextReceivedLen >= 16)
		{
			CreateNextReceivedBuffer (m_NextReceivedLen);
			// Even buffered bodies use the asynchronous path, which owns
			// the read deadline and cannot block this service thread.
			m_IsReceiving = true;
			WithBudget (true, size_t (m_NextReceivedLen) + 2, m_NextReceivedLen <= 126,
				[] (NTCP2Session & session) { session.Receive (); });
		}
		else
		{
			// An obfuscated length that decodes below the AEAD tag size means
			// the peer is not using the session keys. Treat it like a tag
			// failure: draining first keeps this path from becoming an
			// immediate-reset oracle (spec/ntcp2 "AEAD Error Handling").
			LogPrint (eLogError, "NTCP2: Received length ", m_NextReceivedLen, " is too short from ", m_RemoteEndpoint);
			EnterFailureDrain ();
		}
	}

	void NTCP2Session::Receive ()
	{
		if (IsTerminated ()) return;
#ifdef __linux__
		const int one = 1;
		if (GetSocket ().is_open ())
			setsockopt (GetSocket ().native_handle (), IPPROTO_TCP, TCP_QUICKACK, &one, sizeof (one));
#endif
		m_IsReceiving = true;
		// The obfuscated length is known, so a stalled body is a peer that
		// stopped in the middle of a frame: bound it with reason 14. A
		// partially received length has its own bound in ReceiveLength();
		// an idle session waits for the first length byte under idle
		// termination.
		ScheduleFrameReadDeadline ();
		boost::asio::async_read (m_Socket, boost::asio::buffer (m_NextReceivedBuffer.get (), m_NextReceivedLen),
			boost::asio::transfer_all (),
			std::bind (
				&NTCP2Session::HandleReceived, shared_from_this (), std::placeholders::_1, std::placeholders::_2));
	}

	void NTCP2Session::ScheduleFrameReadDeadline ()
	{
		// One timer serves the intra-frame deadline and the failure drain.
		// expires_after() cancels a pending wait; that handler then observes
		// operation_aborted and does nothing.
		m_ReadTimer.expires_after (std::chrono::seconds (NTCP2_INTRA_FRAME_READ_TIMEOUT));
		m_ReadTimer.async_wait ([s = shared_from_this ()] (const boost::system::error_code & ecode)
			{ s->HandleReadDeadlineTimer (ecode); });
	}

	void NTCP2Session::HandleReadDeadlineTimer (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted) return; // rescheduled or closed
		if (ecode) LogPrint (eLogWarning, "NTCP2: Read deadline timer error: ", ecode.message ());
		if (IsTerminated ()) return;
		if (m_FailureDrain.IsDraining ())
		{
			// A peer that stops sending during the drain is answered exactly
			// like one that sent the full amount: the reply must not reveal how
			// much ciphertext was drained.
			if (!m_FailureDrain.Expire ()) return;
			LogPrint (eLogWarning, "NTCP2: Data phase AEAD failure drain timed out from ", m_RemoteEndpoint);
			FinishFailureDrain ();
			return;
		}
		if (!IsEstablished ()) return;
		LogPrint (eLogWarning, "NTCP2: Intra-frame read timeout from ", m_RemoteEndpoint);
		SendTerminationAndTerminate (eNTCP2IntraFrameReadTimeout);
	}

	void NTCP2Session::EnterFailureDrain ()
	{
		if (IsTerminated () || m_FailureDrain.IsDraining ()) return;
		// The drain policy only applies to the data phase; before
		// establishment there are no session keys, so an immediate close
		// cannot be an oracle.
		if (!IsEstablished ())
		{
			Terminate ();
			return;
		}
		const auto drainSize = NTCP2GetAEADFailureDrainSize (m_Server.GetRng () ());
		if (!m_FailureDrain.Begin (drainSize))
		{
			// The helper only rejects out-of-range sizes; stay fail-closed.
			SendTerminationAndTerminate (eNTCP2DataPhaseAEADFailure);
			return;
		}
		m_IsReceiving = false;
		LogPrint (eLogWarning, "NTCP2: Data phase AEAD failure from ", m_RemoteEndpoint, "; draining ", drainSize,
			" bytes before terminating");
		// Bounded size and a fixed buffer: no allocation depends on the
		// input. Nothing may be written until this drain finishes;
		// SendQueue(), SendRouterInfo() and EncryptAndSendNextBuffer() check
		// CanWrite().
		boost::asio::async_read (m_Socket, boost::asio::buffer (m_FailureDrainBuffer, drainSize),
			boost::asio::transfer_all (),
			[s = shared_from_this ()] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{ s->HandleFailureDrainReceived (ecode, bytes_transferred); });
		m_ReadTimer.expires_after (std::chrono::seconds (NTCP2_AEAD_FAILURE_DRAIN_TIMEOUT));
		m_ReadTimer.async_wait ([s = shared_from_this ()] (const boost::system::error_code & ecode)
			{ s->HandleReadDeadlineTimer (ecode); });
	}

	void NTCP2Session::HandleFailureDrainReceived (
		const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		if (!m_FailureDrain.IsDraining ()) return; // timed out, or the session closed first
		m_ReadTimer.cancel ();
		if (ecode)
		{
			// The peer closed or the drain read failed, so no Termination can be
			// delivered; close without one.
			LogPrint (eLogDebug, "NTCP2: Data phase AEAD failure drain ended: ", ecode.message ());
			m_FailureDrain.Reset ();
			Terminate ();
			return;
		}
		m_FailureDrain.Consume (bytes_transferred);
		FinishFailureDrain ();
	}

	void NTCP2Session::FinishFailureDrain ()
	{
		if (IsTerminated () || m_FailureDrain.IsDraining ()) return;
		LogPrint (eLogDebug, "NTCP2: Data phase AEAD failure drain complete from ", m_RemoteEndpoint);
		SendTerminationAndTerminate (eNTCP2DataPhaseAEADFailure);
	}

	void NTCP2Session::HandleReceived (const boost::system::error_code & ecode, std::size_t bytes_transferred)
	{
		// The frame body is complete (or failed); the intra-frame deadline
		// must not run while the next frame is awaited.
		m_ReadTimer.cancel ();
		// A read timeout or a pending termination may have closed the session
		// while this body was still arriving; do not process late frames.
		if (IsTerminated ()) return;
		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogWarning, "NTCP2: Receive read error: ", ecode.message ());
			Terminate ();
		}
		else
		{
			UpdateNumReceivedBytes (bytes_transferred + 2);
			i2p::transport::transports.UpdateReceivedBytes (bytes_transferred + 2);
			uint8_t nonce[12];
			CreateNonce (m_ReceiveSequenceNumber, nonce);
			if (m_Server.AEADChaCha20Poly1305Decrypt (m_NextReceivedBuffer.get (), m_NextReceivedLen - 16, nullptr, 0,
					m_ReceiveKey, nonce, m_NextReceivedBuffer.get (), m_NextReceivedLen))
			{
				// Count only authenticated frames. SendTermination() reports
				// this value as "valid data frames received"; incrementing
				// before the AEAD check made an AEAD failure report one frame
				// too many.
				m_ReceiveSequenceNumber++;
				ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: Received message decrypted");
				ProcessNextFrame (m_NextReceivedBuffer.get (), m_NextReceivedLen - 16);
				m_IsReceiving = false;
				// A block handler may have initiated termination (for example
				// DateTime or clock-skew failure) without closing yet. Do not
				// read another frame while its Termination write is pending.
				if (IsTerminated () || m_IsTerminating || m_PendingTerminationReason >= 0) return;
				ReceiveLength ();
			}
			else
			{
				// spec/ntcp2 "AEAD Error Handling": do not answer immediately.
				// m_ReceiveSequenceNumber stays unchanged: the failed frame is not
				// a valid frame.
				LogPrint (eLogWarning, "NTCP2: Received AEAD verification failed from ", m_RemoteEndpoint);
				EnterFailureDrain ();
			}
		}
	}

	void NTCP2Session::ProcessNextFrame (const uint8_t * frame, size_t len)
	{
		if (!frame || !len)
		{
			m_Handler.Flush ();
			return;
		}
		NTCP2BlockReader reader (std::span<const uint8_t> (frame, len));
		bool gotPadding = false;
		auto negotiated = m_Padding;
		// A block header is 3 bytes (type + 16-bit size). A truncated header
		// or a block that claims more bytes than the frame contains is
		// malformed; stop processing instead of reading into the MAC or the
		// next block. Padding must be last and termination must be the last
		// non-padding block (spec/ntcp2 "Block Ordering Rules"), matching
		// Java's NTCP2Payload.processPayload().
		while (!reader.Done ())
		{
			if (gotPadding)
			{
				if (len - reader.Offset () < NTCP2_BLOCK_HEADER_SIZE)
				{
					LogPrint (eLogError, "NTCP2: Truncated block header at offset ", reader.Offset (), " of ", len);
					break;
				}
				LogPrint (eLogError, "NTCP2: Block after padding at offset ", reader.Offset ());
				break;
			}
			const auto blockResult = reader.Next ();
			if (!blockResult)
			{
				if (blockResult.error () == NTCP2BlockError::TruncatedHeader)
				{
					LogPrint (eLogError, "NTCP2: Truncated block header at offset ", reader.Offset (), " of ", len);
					break;
				}
				if (blockResult.error () == NTCP2BlockError::LengthOverflow)
				{
					LogPrint (eLogError, "NTCP2: Unexpected block length ", reader.LastDeclaredSize (), " of type ",
						(int)reader.LastType ());
					m_Handler.Flush ();
					return;
				}
				break;
			}
			const auto blk = blockResult->type;
			const auto data = blockResult->payload;
			const auto size = data.size ();
			LogPrint (eLogDebug, "NTCP2: Block type ", (int)blk, " of size ", size);
			switch (blk)
			{
			case eNTCP2BlkDateTime:
			{
				ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: Datetime");
				// Java NTCP2Payload.processPayload() rejects a DateTime block that
				// is not exactly 4 bytes (DataFormatException), which terminates
				// the session. A warning here would leave Alice and Bob with
				// different views of the connection.
				if (size != 4)
				{
					LogPrint (eLogError, "NTCP2: Datetime block has invalid size ", size);
					SendTerminationAndTerminate (eNTCP2PayloadFormatError);
					m_Handler.Flush ();
					return;
				}
				if (m_IsEstablished)
				{
					uint64_t ts = i2p::util::GetSecondsSinceEpoch ();
					uint64_t tsA = bufbe32toh (data.data ());
					if (tsA < ts - NTCP2_CLOCK_SKEW || tsA > ts + NTCP2_CLOCK_SKEW)
					{
						LogPrint (eLogWarning, "NTCP2: Established session time difference ", (int)ts - (int)tsA,
							" exceeds clock skew");
						SendTerminationAndTerminate (eNTCP2ClockSkew);
						m_Handler.Flush ();
						return;
					}
				}
				break;
			}
			case eNTCP2BlkOptions: negotiated = negotiated.Merge (data); break;
			case eNTCP2BlkRouterInfo:
			{
				if (size < 1)
				{
					LogPrint (eLogWarning, "NTCP2: RouterInfo block is too short");
					break;
				}
				const uint8_t flag = data[0];
				LogPrint (eLogDebug, "NTCP2: RouterInfo flag=", (int)flag);
				if (size <= i2p::data::MAX_RI_BUFFER_SIZE + 1)
				{
					bool updated = false;
					auto newRi
						= i2p::data::netdb.AddRouterInfo (data.data () + 1, static_cast<int> (size - 1), updated);
					if (newRi)
					{
						// PeerState.gotRI honors the request-flood bit: only a
						// newly accepted or replaced RouterInfo is forwarded, and
						// Java additionally requires the RI block to be smaller
						// than 3 KiB, floodfillEnabled() and a spare per-key
						// FloodThrottler budget. NetDb owns those checks and the
						// actual flood routing.
						if ((flag & NTCP2_ROUTER_INFO_FLAG_REQUEST_FLOOD) && updated
							&& size < NTCP2_ROUTER_INFO_MAX_FLOOD_SIZE)
							i2p::data::netdb.FloodRouterInfoConditional (newRi);
						auto remoteIdentity = GetRemoteIdentity ();
						if (remoteIdentity && remoteIdentity->GetIdentHash () == newRi->GetIdentHash ())
							// peer's RouterInfo update
							SetRemoteIdentity (newRi->GetIdentity ());
						i2p::transport::transports.UpdatePeerParams (newRi);
					}
				}
				else
					LogPrint (eLogInfo, "NTCP2: RouterInfo block is too long ", size);
				break;
			}
			case eNTCP2BlkI2NPMessage:
			{
				ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: I2NP");
				if (size > I2NP_MAX_MESSAGE_SIZE)
				{
					LogPrint (eLogError, "NTCP2: I2NP block is too long ", size);
					break;
				}
				if (size < 9)
				{
					LogPrint (eLogError, "NTCP2: I2NP block is too short ", size);
					break;
				}
				auto nextMsg = (data[0] == eI2NPTunnelData) ? NewI2NPTunnelMessage (true) : NewI2NPMessage (size);
				if (!nextMsg)
				{
					LogPrint (eLogError, "NTCP2: Failed to allocate I2NP message for block");
					break;
				}
				nextMsg->len = nextMsg->offset + size + 7; // 7 more bytes for full I2NP header
				if (nextMsg->len <= nextMsg->maxLen)
				{
					memcpy (nextMsg->GetNTCP2Header (), data.data (), size);
					nextMsg->FromNTCP2 ();
					if (IsEstablished () && !RetiredByBan () && NeedsNetDbPeer (nextMsg->GetTypeID ()))
					{
						nextMsg->immediateTransport = weak_from_this ();
						nextMsg->directPeer = GetRemoteIdentity ();
					}
					if (IsEstablished ()
						&& (nextMsg->GetTypeID () == eI2NPShortTunnelBuild
							|| nextMsg->GetTypeID () == eI2NPVariableTunnelBuild))
						nextMsg->buildSender = GetRemoteIdentity ();
					m_Handler.PutNextMessage (std::move (nextMsg));
				}
				else
					LogPrint (eLogError, "NTCP2: I2NP block is too long for I2NP message");
				break;
			}
			case eNTCP2BlkTermination:
				// Java NTCP2Payload.processPayload(): a Termination block has at
				// least the 8-byte receive count and one reason byte. Trailing
				// extension bytes belong to the declared block and are ignored;
				// the bounded block reader has already checked them against the
				// frame. A malformed termination is fatal, but it is never
				// answered with another Termination: the peer is already closing
				// and a reply could loop.
				if (size < 9)
				{
					LogPrint (eLogError, "NTCP2: Termination block is too short ", size, " from ", m_RemoteEndpoint);
					Terminate ();
					m_Handler.Flush ();
					return;
				}
				{
					const uint64_t received = bufbe64toh (data.data ());
					const auto reason = static_cast<NTCP2TerminationReason> (data[8]);
					LogPrint (eLogDebug, "NTCP2: Termination. reason=", (int)reason, " received=", received);
					// Java NTCPConnection.gotTermination applies a per-hash
					// unreachable signal for REASON_BANNED so the next
					// ConnectToPeer does not retry a router that banned us.
					if (reason == eNTCP2Banned && GetRemoteIdentity ())
						i2p::data::netdb.SetUnreachable (GetRemoteIdentity ()->GetIdentHash (), true);
					Terminate ();
				}
				// Termination must be the last non-padding block; the session
				// is closed either way, so do not process anything after it.
				m_Handler.Flush ();
				return;
			case eNTCP2BlkPadding:
				ComponentEvent (DiagnosticComponent::NTCP2, eLogDebug, "NTCP2: Padding");
				gotPadding = true;
				break;
			default: LogPrint (eLogWarning, "NTCP2: Unknown block type ", (int)blk);
			}
		}
		if (reader.Done ()) m_Padding = negotiated;
		m_Handler.Flush ();
	}

	bool NTCP2Session::SetNextSentFrameLength (size_t frameLen, uint8_t * lengthBuf)
	{
		if (!lengthBuf || frameLen > std::numeric_limits<uint16_t>::max ()) return false;
#if OPENSSL_SIPHASH
		if (!m_SendMDCtx) return false;
		size_t l = 8;
		if (EVP_DigestSignInit (m_SendMDCtx, nullptr, nullptr, nullptr, nullptr) != 1
			|| EVP_DigestSignUpdate (m_SendMDCtx, m_SendIV.buf, 8) != 1
			|| EVP_DigestSignFinal (m_SendMDCtx, m_SendIV.buf, &l) != 1 || l != 8)
		{
			LogPrint (eLogError, "NTCP2: SipHash length obfuscation failed");
			return false;
		}
#else
		if (!m_SendSipKey) return false;
		i2p::crypto::Siphash<8> (m_SendIV.buf, m_SendIV.buf, 8, m_SendSipKey);
#endif
		// length must be in BigEndian
		htobe16buf (lengthBuf, static_cast<uint16_t> (frameLen ^ le16toh (m_SendIV.key)));
		LogPrint (eLogDebug, "NTCP2: Sent length ", frameLen);
		return true;
	}

	void NTCP2Session::SendI2NPMsgs (std::vector<std::shared_ptr<I2NPMessage>> & msgs)
	{
		if (msgs.empty () || IsTerminated ()) return;

		size_t totalLen = 0;
		std::vector<std::pair<uint8_t *, size_t>> encryptBufs;
		std::vector<boost::asio::const_buffer> bufs;
		std::shared_ptr<I2NPMessage> first;
		uint8_t * macBuf = nullptr;
		for (auto & it : msgs)
		{
			it->ToNTCP2 ();
			auto buf = it->GetNTCP2Header ();
			auto len = it->GetNTCP2Length ();
			// block header
			buf -= 3;
			buf[0] = eNTCP2BlkI2NPMessage; // blk
			htobe16buf (buf + 1, static_cast<uint16_t> (len)); // size
			len += 3;
			totalLen += len;
			encryptBufs.push_back ({ buf, len });
			if (&it == &msgs.front ()) // first message
			{
				// allocate two bytes for length
				buf -= 2;
				len += 2;
				first = it;
			}
			if (&it == &msgs.back () && it->len + 16 < it->maxLen) // last message
			{
				// if it's long enough we add padding and MAC to it
				// create padding block
				auto paddingLen = CreatePaddingBlock (totalLen, buf + len, it->maxLen - it->len - 16);
				if (paddingLen)
				{
					encryptBufs.push_back ({ buf + len, paddingLen });
					len += paddingLen;
					totalLen += paddingLen;
				}
				macBuf = buf + len;
				// allocate 16 bytes for MAC
				len += 16;
			}

			bufs.push_back (boost::asio::buffer (buf, len));
		}

		if (!macBuf) // last block was not enough for MAC
		{
			// allocate send buffer
			// can be any size > 16, we just allocate 287 frequently
			m_NextSendBuffer = std::make_unique_for_overwrite<uint8_t[]> (287);
			// create padding block
			auto paddingLen = CreatePaddingBlock (totalLen, m_NextSendBuffer.get (), 287 - 16);
			// and padding block to encrypt and send
			if (paddingLen) encryptBufs.push_back ({ m_NextSendBuffer.get (), paddingLen });
			bufs.push_back (boost::asio::buffer (m_NextSendBuffer.get (), paddingLen + 16));
			macBuf = m_NextSendBuffer.get () + paddingLen;
			totalLen += paddingLen;
		}
		if (!first)
		{
			m_NextSendBuffer.reset ();
			return;
		}
		if (totalLen > NTCP2_UNENCRYPTED_FRAME_MAX_SIZE)
		{
			LogPrint (eLogError, "NTCP2: Frame to send is too long ", totalLen);
			m_NextSendBuffer.reset ();
			for (auto & msg : msgs)
				if (msg) msg->Drop ();
			return;
		}
		uint8_t nonce[12];
		CreateNonce (m_SendSequenceNumber, nonce);
		if (!m_Server.AEADChaCha20Poly1305Encrypt (encryptBufs, m_SendKey, nonce, macBuf))
		{
			LogPrint (eLogError, "NTCP2: AEAD encryption failed; dropping frame");
			m_NextSendBuffer.reset ();
			for (auto & msg : msgs)
				if (msg) msg->Drop ();
			Terminate ();
			return;
		}
		if (!SetNextSentFrameLength (
				totalLen + 16, first->GetNTCP2Header () - 5)) // frame length right before first block
		{
			m_NextSendBuffer.reset ();
			for (auto & msg : msgs)
				if (msg) msg->Drop ();
			Terminate ();
			return;
		}
		m_SendSequenceNumber++;

		// send buffers, the staged buffer is moved into the handler so that
		// it outlives the write
		m_IsSending = true;
		auto batch = std::make_shared<NTCP2MessageBatch> ();
		batch->messages = std::move (msgs);
		std::unique_ptr<uint8_t[]> sendBuffer = std::move (m_NextSendBuffer);
		WithBudget (false, totalLen + 18, false,
			[bufs = std::move (bufs), batch, sendBuffer = std::move (sendBuffer)] (NTCP2Session & session) mutable
			{
				boost::asio::async_write (session.m_Socket, bufs, boost::asio::transfer_all (),
					[s = session.shared_from_this (), batch, sendBuffer = std::move (sendBuffer)] (
						const boost::system::error_code & ecode, std::size_t bytes_transferred) mutable
					{
						std::vector<std::shared_ptr<I2NPMessage>> messages;
						if (!ecode && batch)
						{
							batch->delivered = true;
							messages = std::move (batch->messages);
						}
						s->HandleI2NPMsgsSent (ecode, bytes_transferred, std::move (messages), std::move (sendBuffer));
					});
			});
	}

	void NTCP2Session::HandleI2NPMsgsSent (const boost::system::error_code & ecode, std::size_t bytes_transferred,
		std::vector<std::shared_ptr<I2NPMessage>> /* msgs */, std::unique_ptr<uint8_t[]> sendBuffer)
	{
		HandleNextFrameSent (ecode, bytes_transferred, std::move (sendBuffer));
		// msgs get destroyed here
	}

	bool NTCP2Session::EncryptAndSendNextBuffer (size_t payloadLen)
	{
		if (IsTerminated ())
		{
			m_NextSendBuffer.reset ();
			return false;
		}
		// A data-phase failure drain must complete first: answering earlier
		// would turn the AEAD failure into a decryption oracle (spec/ntcp2
		// "AEAD Error Handling"). The drain itself calls this function only
		// after it is over.
		if (!m_FailureDrain.CanWrite ())
		{
			m_NextSendBuffer.reset ();
			return false;
		}
		// Never start a second async_write on the same TCP stream. Callers
		// that own a control frame remember the request and retry from the
		// write completion handler.
		if (m_IsSending)
		{
			m_NextSendBuffer.reset ();
			return false;
		}
		if (payloadLen > NTCP2_UNENCRYPTED_FRAME_MAX_SIZE)
		{
			LogPrint (eLogError, "NTCP2: Buffer to send is too long ", payloadLen);
			m_NextSendBuffer.reset ();
			return false;
		}
		// encrypt
		uint8_t nonce[12];
		CreateNonce (m_SendSequenceNumber, nonce);
		if (!m_Server.AEADChaCha20Poly1305Encrypt ({ { m_NextSendBuffer.get () + 2, payloadLen } }, m_SendKey, nonce,
				m_NextSendBuffer.get () + payloadLen + 2))
		{
			LogPrint (eLogError, "NTCP2: AEAD encryption failed; dropping frame");
			m_NextSendBuffer.reset ();
			Terminate ();
			return false;
		}
		if (!SetNextSentFrameLength (payloadLen + 16, m_NextSendBuffer.get ()))
		{
			m_NextSendBuffer.reset ();
			Terminate ();
			return false;
		}
		m_SendSequenceNumber++;
		// send, the buffer is moved into the handler so it outlives the
		// write
		m_IsSending = true;
		std::unique_ptr<uint8_t[]> sendBuffer = std::move (m_NextSendBuffer);
		// Build the buffer view before moving its owner into the completion
		// handler; argument evaluation order is otherwise unspecified.
		auto writeBuffer = boost::asio::buffer (sendBuffer.get (), payloadLen + 16 + 2);
		return WithBudget (false, payloadLen + 18, true,
			[writeBuffer, sendBuffer = std::move (sendBuffer)] (NTCP2Session & session) mutable
			{
				boost::asio::async_write (session.m_Socket, writeBuffer, boost::asio::transfer_all (),
					[s = session.shared_from_this (), sendBuffer = std::move (sendBuffer)] (
						const boost::system::error_code & ecode, std::size_t bytes_transferred) mutable
					{ s->HandleNextFrameSent (ecode, bytes_transferred, std::move (sendBuffer)); });
			});
	}

	void NTCP2Session::HandleNextFrameSent (const boost::system::error_code & ecode, std::size_t bytes_transferred,
		std::unique_ptr<uint8_t[]> /* sendBuffer */)
	{
		// sendBuffer is released when this handler returns
		m_IsSending = false;
		if (IsTerminated ()) return;

		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted)
				LogPrint (eLogWarning, "NTCP2: Couldn't send frame ", ecode.message ());
			Terminate ();
			return;
		}

		UpdateNumSentBytes (bytes_transferred);
		i2p::transport::transports.UpdateSentBytes (bytes_transferred);
		LogPrint (eLogDebug, "NTCP2: Next frame sent ", bytes_transferred);
		if (m_IsTerminating)
		{
			// The termination frame has been flushed; now close.
			Terminate ();
			return;
		}
		if (m_PendingTerminationReason >= 0)
		{
			// A data or RouterInfo write was in flight when termination was
			// requested. Send it now and close after its completion.
			auto reason = (NTCP2TerminationReason)m_PendingTerminationReason;
			m_PendingTerminationReason = -1;
			if (SendTermination (reason))
			{
				m_IsTerminating = true;
				return;
			}
			Terminate ();
			return;
		}
		if (m_PendingRouterInfo)
		{
			m_PendingRouterInfo = false;
			SendRouterInfo ();
			if (m_IsSending) return;
		}
		if (GetLastActivityTimestamp () > m_NextRouterInfoResendTime && m_NextRouterInfoResendTime)
		{
			m_NextRouterInfoResendTime
				+= NTCP2_ROUTERINFO_RESEND_INTERVAL + m_Server.GetRng () () % NTCP2_ROUTERINFO_RESEND_INTERVAL_VARIANCE;
			SendRouterInfo ();
		}
		else
		{
			SendQueue ();
			SetSendQueueSize (m_SendQueue.size ());
		}
	}

	void NTCP2Session::SendQueue ()
	{
		if (m_IsSending || m_IsTerminating || m_PendingTerminationReason >= 0) return;
		// No data may be written while the data-phase failure drain is
		// pending.
		if (!m_FailureDrain.CanWrite ()) return;
		if (!m_SendQueue.empty () && m_IsEstablished)
		{
			std::vector<std::shared_ptr<I2NPMessage>> msgs;
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			size_t s = 0;
			while (!m_SendQueue.empty ())
			{
				auto msg = m_SendQueue.front ();
				if (!msg || msg->IsExpired (ts))
				{
					// drop null or expired message
					if (msg) msg->Drop ();
					m_SendQueue.pop_front ();
					continue;
				}
				size_t len = msg->GetNTCP2Length ();
				if (s + len + 3 <= NTCP2_UNENCRYPTED_FRAME_MAX_SIZE) // 3 bytes block header
				{
					msgs.push_back (msg);
					s += (len + 3);
					m_SendQueue.pop_front ();
					if (s >= NTCP2_SEND_AFTER_FRAME_SIZE) break; // send frame right a way
				}
				else if (len + 3 > NTCP2_UNENCRYPTED_FRAME_MAX_SIZE)
				{
					LogPrint (eLogError, "NTCP2: I2NP message of size ", len, " can't be sent. Dropped");
					msg->Drop ();
					m_SendQueue.pop_front ();
				}
				else
					break;
			}
			SendI2NPMsgs (msgs);
		}
	}

	void NTCP2Session::MoveSendQueue (std::shared_ptr<NTCP2Session> other)
	{
		if (!other || other.get () == this) return;
		// Collect producer arrivals before handing off to the new
		// session. Never call Drop or submit under the queue lock.
		{
			std::lock_guard lock (m_IntermediateQueueMutex);
			m_SendQueue.splice (m_SendQueue.end (), m_IntermediateQueue);
		}
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		for (auto it : m_SendQueue)
			if (!it->IsExpired (ts))
				msgs.push_back (it);
			else
				it->Drop ();
		m_SendQueue.clear ();
		SetSendQueueSize (0);
		if (!msgs.empty ()) other->SendI2NPMessages (msgs);
	}

	size_t NTCP2Session::CreatePaddingBlock (size_t msgLen, uint8_t * buf, size_t len)
	{
		const auto range = m_Padding.SendRange (msgLen, len);
		if (!range) return 0;
		size_t paddingSize = range->low;
		const size_t choices = range->high - range->low + 1;
		while (choices > 1)
		{
			if (m_NextPaddingSize >= 16)
			{
				try
				{
					i2p::crypto::FillRandomBytes (
						std::span { reinterpret_cast<uint8_t *> (m_PaddingSizes), sizeof (m_PaddingSizes) });
				}
				catch (const std::runtime_error &)
				{
					// Returning zero would mean valid omitted padding to callers.
					// Close without another randomized frame, then abort the send.
					m_NextSendBuffer.reset ();
					Terminate ();
					throw;
				}
				m_NextPaddingSize = 0;
			}
			// Reject the incomplete final bucket for uniform sampling.
			const size_t sample = m_PaddingSizes[m_NextPaddingSize++];
			if (sample >= 65536 - 65536 % choices) continue;
			paddingSize += sample % choices;
			break;
		}
		buf[0] = eNTCP2BlkPadding; // blk
		htobe16buf (buf + 1, static_cast<uint16_t> (paddingSize)); // size
		memset (buf + 3, 0, paddingSize);
		return paddingSize + 3;
	}

	void NTCP2Session::SendRouterInfo ()
	{
		if (!IsEstablished () || m_IsTerminating || m_PendingTerminationReason >= 0) return;
		// Do not queue a control frame behind a data-phase failure drain.
		if (!m_FailureDrain.CanWrite ()) return;
		if (m_IsSending)
		{
			m_PendingRouterInfo = true;
			return;
		}
		auto riBuffer = i2p::context.CopyRouterInfoBuffer ();
		if (!riBuffer)
		{
			LogPrint (eLogError, "NTCP2: Local RouterInfo is unavailable for data phase");
			return;
		}
		auto riLen = riBuffer->GetBufferLen ();
		size_t payloadLen = riLen + 3 + 1 + 7; // 3 bytes block header + 1 byte RI flag + 7 bytes DateTime
		// up to 64 bytes padding
		m_NextSendBuffer = std::make_unique_for_overwrite<uint8_t[]> (payloadLen + 16 + 2 + 64);
		// DateTime	block
		m_NextSendBuffer[2] = eNTCP2BlkDateTime;
		htobe16buf (m_NextSendBuffer.get () + 3, 4);
		htobe32buf (m_NextSendBuffer.get () + 5,
			static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000));
		// RouterInfo block
		m_NextSendBuffer[9] = eNTCP2BlkRouterInfo;
		htobe16buf (m_NextSendBuffer.get () + 10, static_cast<uint16_t> (riLen + 1)); // size
		m_NextSendBuffer[12] = 0; // flag
		memcpy (m_NextSendBuffer.get () + 13, riBuffer->data (), riLen); // TODO: eliminate extra copy
		// padding block
		auto paddingSize = CreatePaddingBlock (payloadLen, m_NextSendBuffer.get () + 2 + payloadLen, 64);
		payloadLen += paddingSize;
		// encrypt and send
		if (!EncryptAndSendNextBuffer (payloadLen) && IsEstablished ()) m_PendingRouterInfo = true;
	}

	bool NTCP2Session::SendTermination (NTCP2TerminationReason reason)
	{
		if (!m_SendKey ||
#if OPENSSL_SIPHASH
			!m_SendMDCtx
#else
			!m_SendSipKey
#endif
		)
			return false;
		if (m_IsSending)
		{
			// Complete the in-flight write first; HandleNextFrameSent() sends
			// this termination frame and then closes the session.
			m_PendingTerminationReason = (int)reason;
			return false;
		}
		// 49 = 12 bytes message + 16 bytes MAC + 2 bytes size + up to 19
		// padding block
		m_NextSendBuffer = std::make_unique_for_overwrite<uint8_t[]> (49);
		// termination block
		m_NextSendBuffer[2] = eNTCP2BlkTermination;
		m_NextSendBuffer[3] = 0;
		m_NextSendBuffer[4] = 9; // 9 bytes block size
		htobe64buf (m_NextSendBuffer.get () + 5, m_ReceiveSequenceNumber);
		m_NextSendBuffer[13] = (uint8_t)reason;
		// padding block
		auto paddingSize = CreatePaddingBlock (12, m_NextSendBuffer.get () + 14, 19);
		// encrypt and send
		return EncryptAndSendNextBuffer (paddingSize + 12);
	}

	void NTCP2Session::SendTerminationAndTerminate (NTCP2TerminationReason reason)
	{
		if (IsTerminated () || m_IsTerminating) return;
		if (m_FailureDrain.IsDraining ())
		{
			// The pending AEAD-failure drain owns the close: writing any frame
			// before it finishes would recreate the decryption oracle the drain
			// exists to prevent. The drain's own 10 s completion/timeout sends
			// reason 4 and closes.
			return;
		}
		if (m_PendingTerminationReason < 0) m_PendingTerminationReason = (int)reason;
		if (m_IsSending) return; // HandleNextFrameSent() will send and close
		if (SendTermination (reason))
		{
			m_IsTerminating = true; // close from the write completion handler
			return;
		}
		m_PendingTerminationReason = -1;
		boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::Terminate, shared_from_this ()));
	}

	// Probing resistance for a rejected handshake (spec/ntcp2 "AEAD Error
	// Handling" for the handshake path): consume a random amount of
	// pending input before closing, so neither the close timing nor the
	// reset describes how much of the rejected message was parsed. The
	// length comes from the server RNG and is bounded by the handshake
	// maximum; nothing is written and the completion handler ignores both
	// the result and the error.
	void NTCP2Session::ReadSomethingAndTerminate ()
	{
		// May be requested by the establisher close path. Socket reads and
		// the server RNG belong to the server executor, so always hop there
		// before touching the socket or the session buffer.
		boost::asio::post (m_Server.GetService (),
			[s = shared_from_this ()] ()
			{
				auto handshake = s->AcquireHandshake ();
				if (s->IsTerminated () || !s->IsHandshakeCurrent (handshake)) return;
				const size_t len = s->m_Server.GetRng () () % NTCP2_SESSION_HANDSHAKE_MAX_SIZE;
				if (len > 0)
					boost::asio::async_read (s->m_Socket, boost::asio::buffer (handshake.establisher->m_Buffer, len),
						boost::asio::transfer_all (),
						[owner = s, handshake] (const boost::system::error_code &, size_t) { owner->Terminate (); });
				else
					s->Terminate ();
			});
	}

	void NTCP2Session::SendI2NPMessages (std::list<std::shared_ptr<I2NPMessage>> & msgs)
	{
		if (msgs.empty ()) return;
		bool empty = false;
		{
			std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
			// Terminate drains this queue under the same lock. Never
			// admit a batch behind that final drain.
			if (!IsTerminated ())
			{
				empty = m_IntermediateQueue.empty ();
				m_IntermediateQueue.splice (m_IntermediateQueue.end (), msgs);
			}
		}
		msgs.clear (); // release any refused batch outside the lock
		if (empty)
			boost::asio::post (
				m_Server.GetService (), std::bind (&NTCP2Session::PostI2NPMessages, shared_from_this ()));
	}

	// Queue admission runs on the session thread; m_IntermediateQueue is
	// filled from any thread and swapped here under its mutex. Above half
	// of NTCP2_MAX_OUTGOING_QUEUE_SIZE, messages that carry an onDrop
	// callback are dropped instead of queued because their producer can
	// retransmit them, and a queue above the hard cap terminates the
	// session instead of growing without bound.
	void NTCP2Session::PostI2NPMessages ()
	{
		if (m_IsTerminated) return;
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		{
			std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
			m_IntermediateQueue.swap (msgs);
		}
		bool isSemiFull = m_SendQueue.size () > NTCP2_MAX_OUTGOING_QUEUE_SIZE / 2;
		if (isSemiFull)
		{
			for (auto it : msgs)
				if (it->onDrop)
					it->Drop (); // drop earlier because we can handle it
				else
					m_SendQueue.push_back (std::move (it));
		}
		else
			m_SendQueue.splice (m_SendQueue.end (), msgs);

		if (!m_IsSending && m_IsEstablished)
			SendQueue ();
		else if (m_SendQueue.size () > NTCP2_MAX_OUTGOING_QUEUE_SIZE)
		{
			LogPrint (eLogWarning, "NTCP2: Outgoing messages queue size to ", GetIdentHashBase64 (), " exceeds ",
				NTCP2_MAX_OUTGOING_QUEUE_SIZE);
			Terminate ();
		}
		SetSendQueueSize (m_SendQueue.size ());
	}

	void NTCP2Session::SendLocalRouterInfo (bool update)
	{
		if (update || !IsOutgoing ()) // we send it in SessionConfirmed for outgoing session
			boost::asio::post (m_Server.GetService (), std::bind (&NTCP2Session::SendRouterInfo, shared_from_this ()));
	}

	i2p::data::RouterInfo::SupportedTransports NTCP2Session::GetTransportType () const
	{
		if (m_RemoteEndpoint.address ().is_v4 ()) return i2p::data::RouterInfo::eNTCP2V4;
		return i2p::util::net::IsYggdrasilAddress (m_RemoteEndpoint.address ()) ? i2p::data::RouterInfo::eNTCP2V6Mesh
																				: i2p::data::RouterInfo::eNTCP2V6;
	}

	NTCP2Server::NTCP2Server ()
		: RunnableServiceWithWork ("NTCP2")
		, m_TerminationTimer (GetService ())
		, m_ProxyType (eNoProxy)
		, m_Rng (i2p::util::GetRngSeed ())
		, m_EstablisherService (m_Rng ())
		, m_Version (2)
		, m_IsReady (false)
	{
	}

	NTCP2Server::~NTCP2Server ()
	{
		Stop ();
	}

	void NTCP2Server::SetSessionLimit (int limit) noexcept
	{
		m_SessionLimit.store (static_cast<size_t> (std::clamp (limit, 1, 8192)), std::memory_order_relaxed);
	}

	void NTCP2Server::StartStreams ()
	{
		if (UsingProxy () || context.SupportsMesh () || m_YggdrasilAddress || m_Address4 || m_Address6)
			throw std::runtime_error ("Unsupported isolated NTCP2 binding");
		auto addresses = context.GetRouterInfo ().GetAddresses ();
		if (!addresses) throw std::runtime_error ("Missing NTCP2 addresses");
		std::vector<DatagramAddress> listeners;
		for (const auto & address : *addresses)
		{
			if (!address || !address->IsPublishedNTCP2 () || !address->port) continue;
			if (!address->IsV4 () && (!address->IsV6 () || !context.SupportsV6 ())) continue;
			DatagramAddress local;
			local.port = static_cast<uint16_t> (address->port);
			local.v6 = !address->IsV4 ();
			listeners.push_back (local);
		}
		if (!m_Stream->Start (listeners)) throw std::runtime_error ("NTCP2 worker unavailable");
		m_StreamRun = std::make_shared<StreamRun> (*this);
		m_IsReady = true;
		ScheduleTermination ();
		ScheduleStreams ();
	}

	void NTCP2Server::ScheduleStreams ()
	{
		// Stop joins this executor before releasing the run. A
		// canceled callback cannot keep the run or timer alive.
		m_StreamRun->timer.expires_after (std::chrono::milliseconds (10));
		m_StreamRun->timer.async_wait (
			[weak = std::weak_ptr<StreamRun> (m_StreamRun)] (const boost::system::error_code & ec)
			{
				auto run = weak.lock ();
				if (ec || !run || !run->server.m_IsReady) return;
				try
				{
					run->server.DrainStreams ();
					if (run->server.m_IsReady) run->server.ScheduleStreams ();
				}
				catch (...)
				{
					run->server.m_IsReady = false;
					run->server.m_Stream->Revoke ();
				}
			});
	}

	static bool PermittedStream (const boost::asio::ip::address & ip)
	{
		return !ip.is_unspecified () && !ip.is_multicast () && !i2p::util::net::IsYggdrasilAddress (ip)
			&& !transports.IsInReservedRange (ip) && !i2p::data::IsBlockedAddress (ip) && !transports.IsBanned (ip);
	}

	void NTCP2Server::ConnectStream (
		const std::shared_ptr<NTCP2Session> & conn, const std::shared_ptr<boost::asio::steady_timer> & timer)
	{
		const auto & ep = conn->GetRemoteEndpoint ();
		const auto ip = ep.address ();
		if (m_StreamAttempts.size () < 64 && m_StreamAttempt != UINT64_MAX && PermittedStream (ip)
			&& (!ip.is_v6 () || !ip.to_v6 ().scope_id ()))
		{
			DatagramAddress remote;
			remote.port = ep.port ();
			remote.v6 = ip.is_v6 ();
			if (remote.v6)
				remote.ip = ip.to_v6 ().to_bytes ();
			else
			{
				const auto bytes = ip.to_v4 ().to_bytes ();
				std::copy (bytes.begin (), bytes.end (), remote.ip.begin ());
			}
			++m_StreamAttempt;
			try
			{
				m_StreamAttempts.emplace (m_StreamAttempt, StreamAttempt { conn, timer });
				if (m_Stream->Connect (m_StreamAttempt, remote)) return;
			}
			catch (...)
			{
			}
			m_StreamAttempts.erase (m_StreamAttempt);
		}
		timer->cancel ();
		conn->Terminate ();
	}

	void NTCP2Server::DrainStreams ()
	{
		if (!m_Stream->Running ())
		{
			m_IsReady = false;
			return;
		}
		std::erase_if (m_StreamAttempts, [] (const auto & entry) { return entry.second.session->IsTerminated (); });
		for (unsigned i = 0; i < 32 && m_IsReady; ++i)
		{
			auto event = m_Stream->Next ();
			if (!event) break;
			boost::asio::ip::address ip;
			if (event->peer.v6)
				ip = boost::asio::ip::address_v6 (event->peer.ip);
			else
			{
				boost::asio::ip::address_v4::bytes_type bytes { };
				std::copy_n (event->peer.ip.begin (), bytes.size (), bytes.begin ());
				ip = boost::asio::ip::address_v4 (bytes);
			}
			const boost::asio::ip::tcp::endpoint ep (ip, event->peer.port);
			if (event->attempt)
			{
				auto match = m_StreamAttempts.extract (event->attempt);
				if (!match) continue;
				auto & [session, timer] = match.mapped ();
				if (session->IsTerminated ()) continue;
				if (timer->expiry () <= std::chrono::steady_clock::now () || ep != session->GetRemoteEndpoint ()
					|| !PermittedStream (ip) || !session->m_Socket.Attach (event->handle))
				{
					timer->cancel ();
					session->Terminate ();
					continue;
				}
				HandleConnect ({ }, session, timer);
				continue;
			}
			if (!PermittedStream (ip)) continue;
			auto session = std::make_shared<NTCP2Session> (*this);
			if (!session->m_Socket.Attach (event->handle)) continue;
			session->SetRemoteEndpoint (ep);
			if (ip.is_v6 ())
				HandleAcceptV6 (session, { });
			else
				HandleAccept (session, { });
		}
	}

	void NTCP2Server::Start ()
	{
		m_EstablisherService.Start ();
		if (!IsRunning ())
		{
			int limit;
			if (i2p::config::GetOption ("ntcp2.maxsessions", limit)) SetSessionLimit (limit);
			m_IdleSeconds.store (NTCP2_IDLE_MAX_BASE, std::memory_order_relaxed);
			m_PreviousPressure = 0;
			++m_RunGeneration;
			StartIOService ();
			if (m_Stream)
			{
				StartStreams ();
				return;
			}
			if (UsingProxy ())
			{
				ComponentEvent (DiagnosticComponent::NTCP2, eLogInfo, "NTCP2: Using proxy to connect to peers");
				// A restored RouterInfo can still contain an old listener.
				// A proxied server only initiates outbound connections.
				ScheduleTermination ();
				m_IsReady = true;
				return;
			}
			ComponentEvent (DiagnosticComponent::NTCP2, eLogInfo, "NTCP2: Proxy is not used");
			// start acceptors
			auto addresses = context.GetRouterInfo ().GetAddresses ();
			if (!addresses) return;
			for (const auto & address : *addresses)
			{
				if (!address) continue;
				if (address->IsPublishedNTCP2 () && address->port)
				{
					if (address->IsV4 ())
					{
						try
						{
							auto ep = m_Address4 ? boost::asio::ip::tcp::endpoint (
													   m_Address4->address (), static_cast<uint16_t> (address->port))
												 : boost::asio::ip::tcp::endpoint (boost::asio::ip::tcp::v4 (),
													   static_cast<uint16_t> (address->port));
							m_NTCP2Acceptor.reset (new boost::asio::ip::tcp::acceptor (GetService (), ep));
						}
						catch (std::exception & ex)
						{
							LogPrint (eLogCritical, "NTCP2: Failed to bind to v4 port ", address->port, ex.what ());
							ThrowFatal (
								"Unable to start IPv4 NTCP2 transport at port ", address->port, ": ", ex.what ());
							continue;
						}

						LogPrint (eLogInfo, "NTCP2: Start listening v4 TCP port ", address->port);
						ScheduleAccept (false);
					}
					else if (address->IsV6 () && (context.SupportsV6 () || context.SupportsMesh ()))
					{
						m_NTCP2V6Acceptor.reset (new boost::asio::ip::tcp::acceptor (GetService ()));
						try
						{
							m_NTCP2V6Acceptor->open (boost::asio::ip::tcp::v6 ());
							m_NTCP2V6Acceptor->set_option (boost::asio::ip::v6_only (true));
							m_NTCP2V6Acceptor->set_option (boost::asio::socket_base::reuse_address (true));
#if defined(__linux__) && !defined(_NETINET_IN_H)
							if (!m_Address6 && !m_YggdrasilAddress) // only if not binded to address
							{
								// Set preference to use public IPv6 address -- tested on linux,
								// not works on windows, and not tested on others
								typedef boost::asio::detail::socket_option::integer<BOOST_ASIO_OS_DEF (IPPROTO_IPV6),
									IPV6_ADDR_PREFERENCES>
									ipv6PreferAddr;
								m_NTCP2V6Acceptor->set_option (ipv6PreferAddr (
									IPV6_PREFER_SRC_PUBLIC | IPV6_PREFER_SRC_HOME | IPV6_PREFER_SRC_NONCGA));
							}
#endif
							auto ep = boost::asio::ip::tcp::endpoint (
								boost::asio::ip::tcp::v6 (), static_cast<uint16_t> (address->port));
							if (m_Address6 && !context.SupportsMesh ())
								ep = boost::asio::ip::tcp::endpoint (
									m_Address6->address (), static_cast<uint16_t> (address->port));
							else if (m_YggdrasilAddress && !context.SupportsV6 ())
								ep = boost::asio::ip::tcp::endpoint (
									m_YggdrasilAddress->address (), static_cast<uint16_t> (address->port));
							m_NTCP2V6Acceptor->bind (ep);
							m_NTCP2V6Acceptor->listen ();

							LogPrint (eLogInfo, "NTCP2: Start listening v6 TCP port ", address->port);
							ScheduleAccept (true);
						}
						catch (std::exception & ex)
						{
							LogPrint (
								eLogCritical, "NTCP2: Failed to bind to v6 port ", address->port, ": ", ex.what ());
							ThrowFatal (
								"Unable to start IPv6 NTCP2 transport at port ", address->port, ": ", ex.what ());
							continue;
						}
					}
				}
			}
			ScheduleTermination ();
		}
		m_IsReady = true;
	}

	void NTCP2Server::Stop ()
	{
		m_IsReady = false;
		++m_RunGeneration;
		m_EstablisherService.Stop ();
		if (IsRunning ())
		{
			// Stop() is called from the transports thread. Terminate() mutates
			// m_NTCP2Sessions/m_PendingIncomingSessions, while the NTCP2 service
			// may be iterating them in HandleTerminationTimer. Serialize the
			// teardown on the service thread and wait before stopping it.
			try
			{
				boost::asio::post (GetService (), boost::asio::use_future ([this] () { RetireSessions (); })).get ();
			}
			catch (const std::exception & ex)
			{
				LogPrint (eLogError, "NTCP2: shutdown task failed: ", ex.what ());
			}
		}
		StopIOService ();
		// Cover partial startup and any late work before the join.
		RetireSessions ();
		{
			std::lock_guard<std::mutex> l (m_HandshakeReplayMutex);
			m_HandshakeReplayCache.clear ();
			m_HandshakeReplayCacheOutgoing.clear ();
		}
		m_StreamRun.reset ();
		m_StreamAttempts.clear ();
		if (m_Stream) m_Stream->Stop ();
	}

	void NTCP2Server::RetireSessions ()
	{
		m_TerminationTimer.cancel ();
		m_NTCP2Acceptor.reset ();
		m_NTCP2V6Acceptor.reset ();
		// Terminate can remove its own entry. Detach both indexes and
		// publish the empty registry before invoking drop callbacks.
		decltype (m_NTCP2Sessions) sessions;
		decltype (m_PendingIncomingSessions) pending;
		sessions.swap (m_NTCP2Sessions);
		pending.swap (m_PendingIncomingSessions);
		m_Occupied.store (0, std::memory_order_relaxed);
		for (auto & entry : sessions) entry.second->Terminate ();
		for (auto & entry : pending) entry.second->Terminate ();
	}

	bool NTCP2Server::IsHandshakeReplay (const uint8_t * encrypted, std::unordered_map<uint64_t, uint64_t> & cache)
	{
		if (!encrypted) return false;
		uint64_t key = 0;
		memcpy (&key, encrypted, sizeof (key)); // opaque first 8 bytes of the encrypted value
		auto now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_HandshakeReplayMutex);
		// Drop expired entries first so the cache reflects the current
		// window.
		for (auto it = cache.begin (); it != cache.end ();)
			if (it->second <= now)
				it = cache.erase (it);
			else
				++it;
		auto it = cache.find (key);
		if (it != cache.end ()) return true;
		if (cache.size () >= NTCP2_MAX_HANDSHAKE_REPLAY_ENTRIES)
		{
			// Bounded cache: evict an arbitrary entry rather than grow without
			// limit. This can only weaken replay detection under a flood, never
			// accept a value that is still represented in the cache.
			cache.erase (cache.begin ());
		}
		cache.emplace (key, now + NTCP2_HANDSHAKE_REPLAY_TIMEOUT);
		return false;
	}

	bool NTCP2Server::IsHandshakeReplay (const uint8_t * encryptedX)
	{
		return IsHandshakeReplay (encryptedX, m_HandshakeReplayCache);
	}

	bool NTCP2Server::IsHandshakeReplayOutgoing (const uint8_t * encryptedY)
	{
		return IsHandshakeReplay (encryptedY, m_HandshakeReplayCacheOutgoing);
	}

	bool NTCP2Server::AddNTCP2Session (std::shared_ptr<NTCP2Session> session, bool incoming)
	{
		if (!session || !m_IsReady || session->IsTerminated ()) return false;
		std::shared_ptr<NTCP2Session> replaced;
		if (!RegisterSession (session, incoming, replaced))
		{
			session->Terminate ();
			return false;
		}
		if (replaced)
		{
			// Publish before callbacks. Removal by the displaced session
			// compares the map owner and cannot revoke its successor.
			try
			{
				replaced->MoveSendQueue (session);
			}
			catch (...)
			{
				replaced->Terminate ();
				session->Terminate ();
				throw;
			}
			replaced->Terminate ();
		}
		return true;
	}

	bool NTCP2Server::RegisterSession (
		const std::shared_ptr<NTCP2Session> & session, bool incoming, std::shared_ptr<NTCP2Session> & replaced)
	{
		auto identity = session->GetRemoteIdentity ();
		if (!identity) return false;
		auto pending = m_PendingIncomingSessions.end ();
		if (incoming)
		{
			const auto key = NTCP2AdmissionAddress (session->GetRemoteEndpoint ().address ());
			pending = m_PendingIncomingSessions.find (key);
			if (!(pending != m_PendingIncomingSessions.end () && pending->second == session)) return false;
		}
		const auto & ident = identity->GetIdentHash ();
		auto it = m_NTCP2Sessions.find (ident);
		if (it != m_NTCP2Sessions.end ())
		{
			if (it->second == session) return true;
			if (!incoming) return false;
			replaced = std::exchange (it->second, session);
		}
		else
		{
			// New identities, including proxy attempts, share one hard
			// ceiling. Reserve the last 5% for locally initiated dials.
			const auto limit = m_SessionLimit.load (std::memory_order_relaxed);
			const auto ceiling = incoming ? limit - limit / 20 : limit;
			if (m_NTCP2Sessions.size () >= ceiling)
			{
				m_Refused.fetch_add (1, std::memory_order_relaxed);
				return false;
			}
			m_NTCP2Sessions.emplace (ident, session);
			m_Occupied.store (m_NTCP2Sessions.size (), std::memory_order_relaxed);
		}
		if (incoming) m_PendingIncomingSessions.erase (pending);
		return true;
	}

	void NTCP2Server::RemoveNTCP2Session (std::shared_ptr<NTCP2Session> session)
	{
		if (!session) return;
		// Release a per-prefix pending handshake slot immediately, so a peer
		// that failed or closed a handshake can reconnect without waiting for
		// the 28-33 second termination sweep.
		const auto & address = session->GetRemoteEndpoint ().address ();
		if (!address.is_unspecified ())
		{
			auto pending = m_PendingIncomingSessions.find (NTCP2AdmissionAddress (address));
			if (pending != m_PendingIncomingSessions.end () && pending->second == session)
				m_PendingIncomingSessions.erase (pending);
		}
		if (auto identity = session->GetRemoteIdentity ())
		{
			auto it = m_NTCP2Sessions.find (identity->GetIdentHash ());
			if (it != m_NTCP2Sessions.end () && it->second == session)
			{
				m_NTCP2Sessions.erase (it);
				m_Occupied.store (m_NTCP2Sessions.size (), std::memory_order_relaxed);
			}
		}
	}

	std::shared_ptr<NTCP2Session> NTCP2Server::FindNTCP2Session (const i2p::data::IdentHash & ident)
	{
		auto it = m_NTCP2Sessions.find (ident);
		if (it != m_NTCP2Sessions.end ()) return it->second;
		return nullptr;
	}

	std::shared_ptr<boost::asio::steady_timer> NTCP2Server::ScheduleConnectDeadline (
		const std::shared_ptr<NTCP2Session> & conn)
	{
		// Direct, isolated and proxy connections have their own deadline.
		// ClientLogin advances the generation as it arms the handshake
		// deadline, invalidating a successful dial expiry already queued.
		auto timer = std::make_shared<boost::asio::steady_timer> (GetService ());
		const auto generation = conn->m_EstablishGeneration.fetch_add (1, std::memory_order_relaxed) + 1;
		conn->SetTerminationTimeout (NTCP2_CONNECT_TIMEOUT);
		timer->expires_after (std::chrono::seconds (NTCP2_CONNECT_TIMEOUT));
		timer->async_wait ([weak = conn->weak_from_this (), generation] (const boost::system::error_code & ec)
			{
				if (auto self = weak.lock ()) self->HandleEstablishDeadline (ec, generation);
			});
		return timer;
	}

	void NTCP2Server::Connect (std::shared_ptr<NTCP2Session> conn)
	{
		if (!conn || conn->GetRemoteEndpoint ().address ().is_unspecified ())
		{
			LogPrint (eLogError, "NTCP2: Can't connect to unspecified address");
			return;
		}
		LogPrint (eLogDebug, "NTCP2: Connecting to ", conn->GetRemoteEndpoint (), " (",
			i2p::data::GetIdentHashAbbreviation (conn->GetRemoteIdentity ()->GetIdentHash ()), ")");
		boost::asio::post (GetService (),
			[this, conn, generation = m_RunGeneration.load ()] ()
			{
				if (!m_IsReady || generation != m_RunGeneration.load ()) return;
				if (AddNTCP2Session (conn))
				{
					auto timer = ScheduleConnectDeadline (conn);
					if (m_Stream)
					{
						ConnectStream (conn, timer);
						return;
					}
					// bind to local address
					std::shared_ptr<boost::asio::ip::tcp::endpoint> localAddress;
					if (conn->GetRemoteEndpoint ().address ().is_v6 ())
					{
						if (i2p::util::net::IsYggdrasilAddress (conn->GetRemoteEndpoint ().address ()))
							localAddress = m_YggdrasilAddress;
						else
							localAddress = m_Address6;
						conn->GetSocket ().open (boost::asio::ip::tcp::v6 ());
					}
					else
					{
						localAddress = m_Address4;
						conn->GetSocket ().open (boost::asio::ip::tcp::v4 ());
					}
					if (localAddress)
					{
						boost::system::error_code ec;
						conn->GetSocket ().bind (*localAddress, ec);
						if (ec)
							LogPrint (eLogError, "NTCP2: Can't bind to ",
								i2p::util::net::FormatAddress (localAddress->address ()), ": ", ec.message ());
					}
					conn->GetSocket ().async_connect (conn->GetRemoteEndpoint (),
						std::bind (&NTCP2Server::HandleConnect, this, std::placeholders::_1, conn, timer));
				}
				else
					conn->Terminate ();
			});
	}

	void NTCP2Server::HandleConnect (const boost::system::error_code & ecode, std::shared_ptr<NTCP2Session> conn,
		std::shared_ptr<boost::asio::steady_timer> timer)
	{
		timer->cancel ();
		if (conn->IsTerminated ()) return;
		if (ecode)
		{
			LogPrint (eLogInfo, "NTCP2: Connect error ", ecode.message ());
			conn->Terminate ();
		}
		else
		{
			LogPrint (eLogDebug, "NTCP2: Connected to ", conn->GetRemoteEndpoint (), " (",
				i2p::data::GetIdentHashAbbreviation (conn->GetRemoteIdentity ()->GetIdentHash ()), ")");
			conn->ClientLogin ();
		}
	}

	void NTCP2Server::ScheduleAccept (bool v6, std::shared_ptr<NTCP2Session> conn)
	{
		const auto & acceptor = v6 ? m_NTCP2V6Acceptor : m_NTCP2Acceptor;
		if (!acceptor || !acceptor->is_open ()) return;
		if (conn)
			conn->Close ();
		else
			conn = std::make_shared<NTCP2Session> (*this);
		acceptor->async_accept (conn->GetSocket (),
			BindServerWait ([this, conn, v6] (const boost::system::error_code & ec)
				{
					if (v6)
						HandleAcceptV6 (conn, ec);
					else
						HandleAccept (conn, ec);
				}));
	}

	void NTCP2Server::HandleAccept (std::shared_ptr<NTCP2Session> conn, const boost::system::error_code & error)
	{
		if (!error && conn && m_IsReady)
		{
			boost::system::error_code ec;
			auto ep = m_Stream ? conn->GetRemoteEndpoint () : conn->GetSocket ().remote_endpoint (ec);
			if (!ec)
			{
				LogPrint (eLogDebug, "NTCP2: Connected from ", ep);
				if (!i2p::transport::transports.IsInReservedRange (ep.address ())
					&& !i2p::data::IsBlockedAddress (ep.address ())
					&& !i2p::transport::transports.IsBanned (ep.address ()))
				{
					if (m_PendingIncomingSessions.size () >= NTCP2_MAX_PENDING_INCOMING_SESSIONS)
						LogPrint (eLogWarning, "NTCP2: Too many pending incoming sessions");
					else if (m_PendingIncomingSessions.emplace (NTCP2AdmissionAddress (ep.address ()), conn).second)
					{
						conn->SetRemoteEndpoint (ep);
						conn->ServerLogin (m_Version);
						conn = nullptr;
					}
					else
						ComponentEvent (DiagnosticComponent::NTCP2, eLogInfo,
							"NTCP2: Incoming source prefix already has a pending session");
				}
				else
					LogPrint (eLogError, "NTCP2: Incoming connection from invalid or banned IP ", ep.address ());
			}
			else
				LogPrint (eLogError, "NTCP2: Connected from error ", ec.message ());
		}
		else
		{
			LogPrint (eLogError, "NTCP2: Accept error ", error.message ());
			if (error == boost::asio::error::no_descriptors)
			{
				i2p::context.SetError (eRouterErrorNoDescriptors);
				return;
			}
		}

		if (!m_Stream && error != boost::asio::error::operation_aborted)
			ScheduleAccept (false, std::move (conn));
	}

	void NTCP2Server::HandleAcceptV6 (std::shared_ptr<NTCP2Session> conn, const boost::system::error_code & error)
	{
		if (!error && conn && m_IsReady)
		{
			boost::system::error_code ec;
			auto ep = m_Stream ? conn->GetRemoteEndpoint () : conn->GetSocket ().remote_endpoint (ec);
			if (!ec)
			{
				LogPrint (eLogDebug, "NTCP2: Connected from ", ep);
				if ((!i2p::transport::transports.IsInReservedRange (ep.address ())
						|| i2p::util::net::IsYggdrasilAddress (ep.address ()))
					&& !i2p::data::IsBlockedAddress (ep.address ())
					&& !i2p::transport::transports.IsBanned (ep.address ()))
				{
					if (m_PendingIncomingSessions.size () >= NTCP2_MAX_PENDING_INCOMING_SESSIONS)
						LogPrint (eLogWarning, "NTCP2: Too many pending incoming sessions");
					else if (m_PendingIncomingSessions.emplace (NTCP2AdmissionAddress (ep.address ()), conn).second)
					{
						conn->SetRemoteEndpoint (ep);
						conn->ServerLogin (i2p::util::net::IsYggdrasilAddress (ep.address ())
								? 2
								: m_Version); // Yggdrasil connections always use NTCP2 version 2
						conn = nullptr;
					}
					else
						ComponentEvent (DiagnosticComponent::NTCP2, eLogInfo,
							"NTCP2: Incoming source prefix already has a pending session");
				}
				else
					LogPrint (eLogError, "NTCP2: Incoming connection from invalid or banned IP ", ep.address ());
			}
			else
				LogPrint (eLogError, "NTCP2: Connected from error ", ec.message ());
		}
		else
		{
			LogPrint (eLogError, "NTCP2: Accept ipv6 error ", error.message ());
			if (error == boost::asio::error::no_descriptors)
			{
				i2p::context.SetErrorV6 (eRouterErrorNoDescriptors);
				return;
			}
		}

		if (!m_Stream && error != boost::asio::error::operation_aborted)
			ScheduleAccept (true, std::move (conn));
	}

	void NTCP2Server::ScheduleTermination ()
	{
		m_TerminationTimer.expires_after (std::chrono::seconds (
			NTCP2_TERMINATION_CHECK_TIMEOUT + m_Rng () % NTCP2_TERMINATION_CHECK_TIMEOUT_VARIANCE));
		m_TerminationTimer.async_wait (
			BindServerWait ([this] (const boost::system::error_code & ec) { HandleTerminationTimer (ec); }));
	}

	int NTCP2Server::AdjustIdleSeconds () noexcept
	{
		// Require two consecutive sweeps in the same band.
		// Contract at 80% occupancy and recover more slowly
		// below two thirds. Replacements count as one slot.
		const auto used = m_NTCP2Sessions.size ();
		const auto limit = m_SessionLimit.load (std::memory_order_relaxed);
		const int pressure = used * 5 >= limit * 4 ? 1 : (used * 3 < limit * 2 ? -1 : 0);
		auto base = m_IdleSeconds.load (std::memory_order_relaxed);
		if (pressure && pressure == m_PreviousPressure)
		{
			base = std::clamp (base + (pressure > 0 ? -60 : 30), NTCP2_TERMINATION_TIMEOUT, NTCP2_IDLE_MAX_BASE);
			m_IdleSeconds.store (base, std::memory_order_relaxed);
		}
		m_PreviousPressure = pressure;
		return base;
	}

	bool NTCP2Session::ExpireIfIdle (uint64_t ts, int base)
	{
		if (IsTerminated () || m_FailureDrain.IsDraining ()) return false;
		const bool established = IsEstablished ();
		const auto timeout = GetTerminationTimeout ();
		const auto effective = established ? std::min (timeout, base + m_IdleJitter) : timeout;
		if (!OutsideIdleWindow (ts, effective))
		{
			DeleteNextReceiveBuffer (ts);
			return false;
		}
		const bool first = established && !m_IdleCloseRequested && !m_IsTerminating && m_PendingTerminationReason < 0;
		if (first) m_IdleCloseRequested = true;
		TerminateByTimeout ();
		return first;
	}

	void NTCP2Server::SweepSessions (uint64_t ts)
	{
		const auto base = AdjustIdleSeconds ();
		// Timeout closes are deferred until after this walk.
		for (const auto & item : m_NTCP2Sessions)
			if (item.second->ExpireIfIdle (ts, base)) m_IdleExpirations.fetch_add (1, std::memory_order_relaxed);
	}

	void NTCP2Server::HandleTerminationTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted && m_IsReady)
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			SweepSessions (ts);
			// pending
			for (auto it = m_PendingIncomingSessions.begin (); it != m_PendingIncomingSessions.end ();)
			{
				const auto address = it->first;
				auto session = it->second;
				++it;
				if (session->IsEstablished () || session->IsTerminationTimeoutExpired (ts) || session->IsTerminated ())
				{
					// Release the selected prefix before callbacks. A newly
					// admitted successor must keep its own reservation.
					m_PendingIncomingSessions.erase (address);
					session->Terminate ();
				}
			}
			ScheduleTermination ();

			// try to restart acceptors if no description
			// we do it after timer to let timer take descriptor first
			if (m_NTCP2Acceptor && i2p::context.GetError () == eRouterErrorNoDescriptors)
			{
				i2p::context.SetError (eRouterErrorNone);
				ScheduleAccept (false);
			}
			if (m_NTCP2V6Acceptor && i2p::context.GetErrorV6 () == eRouterErrorNoDescriptors)
			{
				i2p::context.SetErrorV6 (eRouterErrorNone);
				ScheduleAccept (true);
			}
		}
	}

	void NTCP2Server::ConnectWithProxy (std::shared_ptr<NTCP2Session> conn)
	{
		if (m_Stream || !m_ProxyEndpoint) return;
		if (!conn || conn->GetRemoteEndpoint ().address ().is_unspecified ())
		{
			LogPrint (eLogError, "NTCP2: Can't connect to unspecified address");
			return;
		}
		boost::asio::post (GetService (),
			[this, conn, generation = m_RunGeneration.load ()] ()
			{
				if (!m_IsReady || generation != m_RunGeneration.load ()) return;
				if (this->AddNTCP2Session (conn))
				{
					auto timer = ScheduleConnectDeadline (conn);
					conn->GetSocket ().async_connect (*m_ProxyEndpoint,
						std::bind (&NTCP2Server::HandleProxyConnect, this, std::placeholders::_1, conn, timer));
				}
			});
	}

	bool NTCP2Server::UseProxy (ProxyType proxytype, const std::string & addr, uint16_t port, const std::string & user,
		const std::string & pass)
	{
		if (IsRunning () || m_Stream || !port || addr.empty ()
			|| (proxytype != eHTTPProxy && proxytype != eSocksProxy)
			|| (proxytype == eSocksProxy && (!user.empty () || !pass.empty ())))
			return false;
		boost::asio::ip::tcp::resolver resolver (GetService ());
		boost::system::error_code ec;
		const auto results = resolver.resolve (addr, std::to_string (port), ec);
		if (ec || results.empty ()) return false;
		const auto endpoint = results.begin ()->endpoint ();
		const auto ip = endpoint.address ();
		if (!i2p::util::net::IsProxyUnicast (ip)) return false;
		// The endpoint stays immutable through Stop, including any queued
		// connection completions that outlive the last active session.
		m_ProxyEndpoint = endpoint;
		m_ProxyType = proxytype;
		m_ProxyAuthorization = proxytype == eHTTPProxy ? i2p::http::CreateBasicAuthorizationString (user, pass) : "";
		return true;
	}

	void NTCP2Server::HandleProxyConnect (const boost::system::error_code & ecode, std::shared_ptr<NTCP2Session> conn,
		std::shared_ptr<boost::asio::steady_timer> timer)
	{
		if (ecode)
		{
			LogPrint (eLogWarning, "NTCP2: Failed to connect to proxy ", ecode.message ());
			timer->cancel ();
			conn->Terminate ();
			return;
		}
		if (conn->IsTerminated ())
		{
			timer->cancel ();
			return;
		}
		switch (m_ProxyType)
		{
		case eSocksProxy:
		{
			// Socks5Handshake offers only the no-authentication method.
			Socks5Handshake (conn->GetSocket (), conn->GetRemoteEndpoint (),
				[conn, timer] (const boost::system::error_code & ec)
				{
					timer->cancel ();
					if (conn->IsTerminated ()) return;
					if (!ec)
						conn->ClientLogin ();
					else
					{
						LogPrint (eLogError, "NTCP2: SOCKS proxy handshake error ", ec.message ());
						conn->Terminate ();
					}
				});
			break;
		}
		case eHTTPProxy:
		{
			auto & ep = conn->GetRemoteEndpoint ();
			i2p::http::HTTPReq req;
			req.method = "CONNECT";
			req.version = "HTTP/1.1";
			req.uri = i2p::util::net::FormatEndpoint (ep);
			if (!m_ProxyAuthorization.empty ()) req.AddHeader ("Proxy-Authorization", m_ProxyAuthorization);

			// The request buffer must outlive the async_write. The response
			// read is started only after the complete write succeeded, so a
			// failed write cannot race a successful response into ClientLogin.
			auto writebuff = std::make_shared<std::string> (req.to_string ());
			boost::asio::async_write (conn->GetSocket (), boost::asio::buffer (*writebuff),
				boost::asio::transfer_all (),
				[conn, timer, writebuff] (const boost::system::error_code & ec, std::size_t)
				{
					(void)writebuff; // retained until the write completes
					if (ec)
					{
						LogPrint (eLogError, "NTCP2: HTTP proxy write error ", ec.message ());
						timer->cancel ();
						conn->Terminate ();
						return;
					}
					if (conn->IsTerminated ())
					{
						timer->cancel ();
						return;
					}
					auto readbuff = std::make_shared<std::string> ();
					boost::asio::async_read_until (conn->GetSocket (),
						boost::asio::dynamic_buffer (*readbuff, NTCP2_PROXY_MAX_HEADER_SIZE), "\r\n\r\n",
						[conn, timer, readbuff] (const boost::system::error_code & ec, std::size_t)
						{
							if (ec)
							{
								LogPrint (eLogError, "NTCP2: HTTP proxy read error ", ec.message ());
								timer->cancel ();
								conn->Terminate ();
								return;
							}
							i2p::http::HTTPRes res;
							if (res.parse (std::string_view (*readbuff)) <= 0)
							{
								LogPrint (eLogError, "NTCP2: HTTP proxy gave malformed response");
								timer->cancel ();
								conn->Terminate ();
								return;
							}
							if (res.code != 200)
							{
								LogPrint (eLogError, "NTCP2: HTTP proxy rejected request ", res.code);
								timer->cancel ();
								conn->Terminate ();
								return;
							}
							timer->cancel ();
							if (conn->IsTerminated ()) return;
							conn->ClientLogin ();
						});
				});
			break;
		}
		default:
			LogPrint (eLogError, "NTCP2: Unknown proxy type, invalid state");
			timer->cancel ();
			conn->Terminate ();
		}
	}

	void NTCP2Server::SetLocalAddress (const boost::asio::ip::address & localAddress)
	{
		auto addr = std::make_shared<boost::asio::ip::tcp::endpoint> (boost::asio::ip::tcp::endpoint (localAddress, 0));
		if (localAddress.is_v6 ())
		{
			if (i2p::util::net::IsYggdrasilAddress (localAddress))
				m_YggdrasilAddress = addr;
			else
				m_Address6 = addr;
		}
		else
			m_Address4 = addr;
	}

	bool NTCP2Server::AEADChaCha20Poly1305Encrypt (const std::vector<std::pair<uint8_t *, size_t>> & bufs,
		const uint8_t * key, const uint8_t * nonce, uint8_t * mac)
	{
		return m_Encryptor.Encrypt (bufs, key, nonce, mac);
	}

	bool NTCP2Server::AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
		const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len)
	{
		return m_Decryptor.Decrypt (msg, msgLen, ad, adLen, key, nonce, buf, len);
	}

	void NTCP2Server::SetVersion (int version)
	{
#if OPENSSL_PQ
		const int selected = i2p::crypto::HighestSupportedPQVersion (version, 5);
		m_Version = selected ? selected : 2;
#else
		(void)version;
		m_Version = 2;
#endif
	}
}
}

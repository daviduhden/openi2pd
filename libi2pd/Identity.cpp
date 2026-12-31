/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Identity.
 *
 * Implements standard and extended I2P identities: key and option
 * parsing, serialisation, signature verification for the supported
 * signing types, offline-signature sections and b33 offline keys, plus
 * private-key generation, signing and decryption. Untrusted key blobs
 * and offline signatures are length-checked and expiry-validated before
 * use.
 *
 */

#include <algorithm>
#include <array>
#include <optional>
#include <cstring>
#include <functional>
#include "Crypto.h"
#include "Random.h"
#include "I2PEndian.h"
#include "Log.h"
#include "Modern.h"
#include "Timestamp.h"
#include "CryptoKey.h"
#include "Blinding.h"
#include "Identity.h"

namespace i2p
{
namespace data
{
	namespace
	{
		std::optional<std::vector<IdentHash>> ReadIdentHashes (std::string_view hashes, bool strict)
		{
			std::vector<IdentHash> result;
			if (hashes.empty ()) return result;
			for (;;)
			{
				const auto comma = hashes.find (',');
				const auto token = hashes.substr (0, comma);
				IdentHash hash;
				if (token.size () == ((IdentHash::len + 2) / 3) * 4 && hash.FromBase64 (token) == IdentHash::len
					&& !hash.IsZero () && hash.ToBase64 () == token)
					result.push_back (hash);
				else if (strict)
					return std::nullopt;
				if (comma == std::string_view::npos) return result;
				hashes.remove_prefix (comma + 1);
			}
		}
	}

	std::vector<IdentHash> ExtractIdentHashes (std::string_view hashes)
	{
		return ReadIdentHashes (hashes, false).value ();
	}

	std::optional<std::vector<IdentHash>> ParseIdentHashes (std::string_view hashes)
	{
		return ReadIdentHashes (hashes, true);
	}

	namespace
	{
		struct SigningKeySizes
		{
			size_t publicKey;
			size_t privateKey;
			size_t signature;
		};

		struct SigningKeySizeEntry
		{
			SigningKeyType type;
			SigningKeySizes sizes;
		};

		// Wire lengths from the I2P common-structures specification and
		// SigType.java. They are independent of whether this build has a
		// verifier for the type: an identity still has a defined layout even
		// when its signatures cannot be checked locally.
		constexpr std::array<SigningKeySizeEntry, 12> SIGNING_KEY_SIZES { {
			{ SIGNING_KEY_TYPE_DSA_SHA1, { 128, 20, 40 } },
			{ SIGNING_KEY_TYPE_ECDSA_SHA256_P256, { 64, 32, 64 } },
			{ SIGNING_KEY_TYPE_ECDSA_SHA384_P384, { 96, 48, 96 } },
			{ SIGNING_KEY_TYPE_ECDSA_SHA512_P521, { 132, 66, 132 } },
			{ SIGNING_KEY_TYPE_RSA_SHA256_2048, { 256, 512, 256 } },
			{ SIGNING_KEY_TYPE_RSA_SHA384_3072, { 384, 768, 384 } },
			{ SIGNING_KEY_TYPE_RSA_SHA512_4096, { 512, 1024, 512 } },
			{ SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, { 32, 32, 64 } },
			{ SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph, { 32, 32, 64 } },
			{ SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256, { 64, 32, 64 } },
			{ SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512, { 128, 64, 128 } },
			{ SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, { 32, 32, 64 } },
		} };

		constexpr std::optional<SigningKeySizes> LookupSigningKeySizes (SigningKeyType type) noexcept
		{
			const auto entry = std::ranges::find_if (
				SIGNING_KEY_SIZES, [type] (const SigningKeySizeEntry & candidate) { return candidate.type == type; });
			if (entry == SIGNING_KEY_SIZES.end ()) return std::nullopt;
			return entry->sizes;
		}

		static_assert (LookupSigningKeySizes (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519).has_value ());
		static_assert (!LookupSigningKeySizes (static_cast<SigningKeyType> (0xffff)).has_value ());

		// Unknown types keep their historical "no layout known" result so the
		// callers can fall back to their documented defaults.
		bool GetSigningKeySizes (SigningKeyType type, SigningKeySizes & sizes)
		{
			const auto found = LookupSigningKeySizes (type);
			if (!found) return false;
			sizes = *found;
			return true;
		}

		constexpr bool IsRSAKeyType (SigningKeyType type)
		{
			return type >= SIGNING_KEY_TYPE_RSA_SHA256_2048 && type <= SIGNING_KEY_TYPE_RSA_SHA512_4096;
		}

		bool GetRSASigningParameters (SigningKeyType type, size_t & keyLen, const EVP_MD *& hash)
		{
			switch (type)
			{
			case SIGNING_KEY_TYPE_RSA_SHA256_2048:
				keyLen = 256;
				hash = EVP_sha256 ();
				return true;
			case SIGNING_KEY_TYPE_RSA_SHA384_3072:
				keyLen = 384;
				hash = EVP_sha384 ();
				return true;
			case SIGNING_KEY_TYPE_RSA_SHA512_4096:
				keyLen = 512;
				hash = EVP_sha512 ();
				return true;
			default: return false;
			}
		}

		// Prove that a private RSA key signs and that the supplied
		// verifier (configured for the Java byte[] DigestInfo mode)
		// accepts the result before installing the signer.
		bool ValidateRSASigningKeyPair (const i2p::crypto::Signer & signer, const i2p::crypto::Verifier & verifier)
		{
			static constexpr uint8_t probe[] = { 'o', 'p', 'e', 'n', 'i', '2', 'p', 'd', '-', 'r', 's', 'a', '-', 'k',
				'e', 'y', '-', 'p', 'a', 'i', 'r' };
			std::array<uint8_t, 512> proof { };
			const bool ok = signer.Sign (probe, sizeof (probe), proof.data ())
				&& verifier.Verify (probe, sizeof (probe), proof.data ());
			OPENSSL_cleanse (proof.data (), proof.size ());
			return ok;
		}
	} // namespace

	Identity & Identity::operator= (const Keys & keys)
	{
		// copy public and signing keys together
		memcpy (publicKey, keys.publicKey, sizeof (publicKey));
		memcpy (signingKey, keys.signingKey, sizeof (signingKey));
		memset (certificate, 0, sizeof (certificate));
		return *this;
	}

	size_t Identity::FromBuffer (const uint8_t * buf, size_t len)
	{
		if (len < DEFAULT_IDENTITY_SIZE) return 0; // buffer too small, don't overflow
		memcpy (this, buf, DEFAULT_IDENTITY_SIZE);
		return DEFAULT_IDENTITY_SIZE;
	}

	IdentHash Identity::Hash () const
	{
		IdentHash hash;
		SHA256 ((const uint8_t *)this, DEFAULT_IDENTITY_SIZE, hash);
		return hash;
	}

	IdentityEx::IdentityEx ()
		: m_ExtendedLen (0)
	{
		m_IdentHash.Fill (0);
	}

	IdentityEx::IdentityEx (
		const uint8_t * publicKey, const uint8_t * signingKey, SigningKeyType type, CryptoKeyType cryptoType)
		: m_ExtendedLen (0)
		, m_IsValid (true)
	{
		uint8_t randomPaddingBlock[32] { };
		i2p::crypto::FillRandomBytes (randomPaddingBlock);
		const bool shortEncryptionKey = cryptoType == CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
			|| cryptoType == CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD
			|| cryptoType == CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD
			|| cryptoType == CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD;
		if (shortEncryptionKey)
		{
			memcpy (m_StandardIdentity.publicKey, publicKey ? publicKey : randomPaddingBlock, 32);
			for (int i = 0; i < 7; i++) // 224 bytes
				memcpy (m_StandardIdentity.publicKey + 32 * (i + 1), randomPaddingBlock, 32);
		}
		else
		{
			if (publicKey)
				memcpy (m_StandardIdentity.publicKey, publicKey, 256);
			else
				for (int i = 0; i < 8; i++) // 256 bytes
					memcpy (m_StandardIdentity.publicKey + 32 * i, randomPaddingBlock, 32);
		}
		if (type != SIGNING_KEY_TYPE_DSA_SHA1)
		{
			size_t excessLen = 0;
			std::unique_ptr<uint8_t[]> excessBuf;
			switch (type)
			{
			case SIGNING_KEY_TYPE_ECDSA_SHA256_P256:
			{
				size_t padding = 128 - i2p::crypto::ECDSAP256_KEY_LENGTH; // 64 = 128 - 64
				i2p::crypto::FillRandomBytes (std::span { m_StandardIdentity.signingKey, padding });
				memcpy (m_StandardIdentity.signingKey + padding, signingKey, i2p::crypto::ECDSAP256_KEY_LENGTH);
				break;
			}
			case SIGNING_KEY_TYPE_ECDSA_SHA384_P384:
			{
				size_t padding = 128 - i2p::crypto::ECDSAP384_KEY_LENGTH; // 32 = 128 - 96
				i2p::crypto::FillRandomBytes (std::span { m_StandardIdentity.signingKey, padding });
				memcpy (m_StandardIdentity.signingKey + padding, signingKey, i2p::crypto::ECDSAP384_KEY_LENGTH);
				break;
			}
			case SIGNING_KEY_TYPE_ECDSA_SHA512_P521:
			{
				memcpy (m_StandardIdentity.signingKey, signingKey, 128);
				excessLen = i2p::crypto::ECDSAP521_KEY_LENGTH - 128; // 4 = 132 - 128
				excessBuf = std::make_unique<uint8_t[]> (excessLen);
				memcpy (excessBuf.get (), signingKey + 128, excessLen);
				break;
			}
			case SIGNING_KEY_TYPE_RSA_SHA256_2048:
			case SIGNING_KEY_TYPE_RSA_SHA384_3072:
			case SIGNING_KEY_TYPE_RSA_SHA512_4096:
			{
				SigningKeySizes sizes { };
				// RSA-4096 is the largest defined signing public key (512
				// bytes). Bound the excess explicitly so the allocation and
				// copy below cannot be widened by a malformed size value.
				if (!GetSigningKeySizes (type, sizes) || sizes.publicKey <= 128 || sizes.publicKey > 512) break;
				memcpy (m_StandardIdentity.signingKey, signingKey, 128);
				excessLen = sizes.publicKey - 128;
				excessBuf = std::make_unique<uint8_t[]> (excessLen);
				memcpy (excessBuf.get (), signingKey + 128, excessLen);
				break;
			}
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
			case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph:
			case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519:
			{
				size_t padding = 128 - i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH; // 96 = 128 - 32
				for (int i = 0; i < 3; i++) // 96 bytes
					memcpy (m_StandardIdentity.signingKey + 32 * i, randomPaddingBlock, 32);
				memcpy (m_StandardIdentity.signingKey + padding, signingKey, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
				break;
			}
			case SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256:
			{
				// 256
				size_t padding = 128 - i2p::crypto::GOSTR3410_256_PUBLIC_KEY_LENGTH; // 64 = 128 - 64
				i2p::crypto::FillRandomBytes (std::span { m_StandardIdentity.signingKey, padding });
				memcpy (
					m_StandardIdentity.signingKey + padding, signingKey, i2p::crypto::GOSTR3410_256_PUBLIC_KEY_LENGTH);
				break;
			}
			case SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512:
			{
				// 512
				// no padding, key length is 128
				memcpy (m_StandardIdentity.signingKey, signingKey, i2p::crypto::GOSTR3410_512_PUBLIC_KEY_LENGTH);
				break;
			}
			default: LogPrint (eLogError, "Identity: Signing key type ", (int)type, " is not supported");
			}
			// The largest defined signing key excess is RSA-4096's 384
			// bytes. Keep the derived allocation explicitly bounded so a
			// compromised or future size table cannot widen this copy.
			const size_t extendedLen = 4 + excessLen;
			if (extendedLen > 4 + 384)
			{
				m_IsValid = false;
				m_ExtendedLen = 0;
				return;
			}
			m_ExtendedLen = extendedLen; // 4 bytes extra + excess length
			// fill certificate
			m_StandardIdentity.certificate[0] = CERTIFICATE_TYPE_KEY;
			htobe16buf (m_StandardIdentity.certificate + 1, static_cast<uint16_t> (m_ExtendedLen));
			// fill extended buffer
			htobe16buf (m_ExtendedBuffer, type);
			htobe16buf (m_ExtendedBuffer + 2, cryptoType);
			if (excessLen && excessBuf)
			{
				if (m_ExtendedLen > MAX_EXTENDED_BUFFER_SIZE)
				{
					auto newBuf = std::make_unique<uint8_t[]> (extendedLen);
					memcpy (newBuf.get (), m_ExtendedBuffer, 4);
					memcpy (newBuf.get () + 4, excessBuf.get (), excessLen);
					m_ExtendedBufferPtr = std::move (newBuf);
				}
				else
					memcpy (m_ExtendedBuffer + 4, excessBuf.get (), excessLen);
			}
			// calculate ident hash
			RecalculateIdentHash ();
		}
		else // DSA-SHA1
		{
			memcpy (m_StandardIdentity.signingKey, signingKey, sizeof (m_StandardIdentity.signingKey));
			if (cryptoType == CRYPTO_KEY_TYPE_ELGAMAL)
			{
				// A null certificate means DSA-SHA1 + ElGamal.
				memset (m_StandardIdentity.certificate, 0, sizeof (m_StandardIdentity.certificate));
				m_IdentHash = m_StandardIdentity.Hash ();
				m_ExtendedLen = 0;
			}
			else
			{
				// A non-default crypto type needs a key certificate even for
				// DSA-SHA1. The legacy null certificate cannot express it.
				m_ExtendedLen = 4;
				m_StandardIdentity.certificate[0] = CERTIFICATE_TYPE_KEY;
				htobe16buf (m_StandardIdentity.certificate + 1, static_cast<uint16_t> (m_ExtendedLen));
				htobe16buf (m_ExtendedBuffer, type);
				htobe16buf (m_ExtendedBuffer + 2, cryptoType);
				RecalculateIdentHash ();
			}
		}
		CreateVerifier ();
	}

	void IdentityEx::RecalculateIdentHash (uint8_t * buf)
	{
		if (!m_IsValid)
		{
			m_IdentHash.Fill (0);
			return;
		}
		size_t sz = GetFullLen ();
		std::unique_ptr<uint8_t[]> tmp;
		if (!buf)
		{
			tmp = std::make_unique<uint8_t[]> (sz);
			buf = tmp.get ();
		}
		ToBuffer (buf, sz);
		SHA256 (buf, sz, m_IdentHash);
	}

	IdentityEx::IdentityEx (const uint8_t * buf, size_t len)
		: m_ExtendedLen (0)
	{
		FromBuffer (buf, len);
	}

	IdentityEx::IdentityEx (const IdentityEx & other)
		: m_ExtendedLen (0)
	{
		*this = other;
	}

	IdentityEx::IdentityEx (const Identity & standard)
		: m_ExtendedLen (0)
	{
		*this = standard;
	}

	IdentityEx::~IdentityEx () = default;

	IdentityEx & IdentityEx::operator= (const IdentityEx & other)
	{
		if (this == &other) return *this;

		// Copy the owned extended part first, so a failed allocation leaves
		// this object unchanged.
		std::unique_ptr<uint8_t[]> extended;
		if (other.m_IsValid && other.m_ExtendedLen > MAX_EXTENDED_BUFFER_SIZE && other.m_ExtendedBufferPtr)
		{
			extended = std::make_unique<uint8_t[]> (other.m_ExtendedLen);
			memcpy (extended.get (), other.m_ExtendedBufferPtr.get (), other.m_ExtendedLen);
		}

		memcpy (&m_StandardIdentity, &other.m_StandardIdentity, DEFAULT_IDENTITY_SIZE);
		m_IdentHash = other.m_IdentHash;
		m_ExtendedLen = other.m_ExtendedLen;
		m_IsValid = other.m_IsValid;
		if (m_ExtendedLen > MAX_EXTENDED_BUFFER_SIZE)
		{
			m_ExtendedBufferPtr = std::move (extended);
			if (!m_ExtendedBufferPtr)
			{
				// GetExtendedBuffer() would hand a null pointer to
				// GetSigningKeyType()/GetCryptoKeyType(). Drop the length
				// together with the missing storage.
				m_IsValid = false;
				m_ExtendedLen = 0;
			}
		}
		else
		{
			m_ExtendedBufferPtr.reset ();
			if (m_ExtendedLen > 0) memcpy (m_ExtendedBuffer, other.m_ExtendedBuffer, m_ExtendedLen);
		}
		m_Verifier = nullptr;
		CreateVerifier ();

		return *this;
	}

	IdentityEx & IdentityEx::operator= (const Identity & standard)
	{
		m_StandardIdentity = standard;
		m_IdentHash = m_StandardIdentity.Hash ();
		m_ExtendedLen = 0;
		m_ExtendedBufferPtr.reset ();
		memset (m_ExtendedBuffer, 0, sizeof (m_ExtendedBuffer));
		m_IsValid = true;

		m_Verifier = nullptr;
		CreateVerifier ();

		return *this;
	}

	/*
	 * @brief Parse a serialised identity (standard 387 bytes plus
	 *        certificate).
	 * @param buf untrusted wire bytes.
	 * @param len bytes available; the parser never reads past it.
	 * @return number of bytes consumed, or 0 on any validation failure.
	 *
	 * Validation order is load bearing. The fixed part is copied first,
	 * then the certificate length is bounds-checked, then a KeyCertificate
	 * is checked against the signing-key size table before any verifier is
	 * constructed, so a malformed certificate can never reach provider
	 * code. The identity hash is hashed over exactly the consumed prefix,
	 * which makes it the canonical Java-compatible value even when the
	 * caller's buffer holds trailing bytes.
	 *
	 * On failure the object reports m_IsValid = false, has no verifier,
	 * and carries no extended bytes from the rejected input. A zero hash
	 * is used for an invalid identity so a caller that persisted it early
	 * cannot collide with a real destination.
	 */
	size_t IdentityEx::FromBuffer (const uint8_t * buf, size_t len)
	{
		m_IsValid = false;
		m_ExtendedLen = 0;
		m_ExtendedBufferPtr.reset ();
		memset (m_ExtendedBuffer, 0, sizeof (m_ExtendedBuffer));
		m_IdentHash.Fill (0);
		m_Verifier = nullptr;
		// The fixed part is only copied once the length check passed, so a
		// rejected buffer used to leave the previous identity's public and
		// signing keys readable through GetStandardIdentity() without any
		// validity flag. Clear it with the rest of the state.
		m_StandardIdentity = Identity ();

		if (!buf || len < DEFAULT_IDENTITY_SIZE)
		{
			LogPrint (eLogError, "Identity: Buffer length ", len, " is too small");
			return 0;
		}
		memcpy (&m_StandardIdentity, buf, DEFAULT_IDENTITY_SIZE);

		size_t extendedLen = bufbe16toh (m_StandardIdentity.certificate + 1);
		if (m_StandardIdentity.certificate[0] == CERTIFICATE_TYPE_KEY && extendedLen < 4)
		{
			// A key certificate always starts with the two signature and two
			// crypto key type bytes. Java's KeyCertificate rejects a shorter
			// payload; without this check the identity was silently treated as
			// a DSA identity.
			LogPrint (eLogError, "Identity: Key certificate length ", extendedLen, " is too small");
			return 0;
		}
		if (extendedLen)
		{
			if (extendedLen > len - DEFAULT_IDENTITY_SIZE)
			{
				LogPrint (eLogError, "Identity: Certificate length ", extendedLen, " exceeds buffer length ",
					len - DEFAULT_IDENTITY_SIZE);
				return 0;
			}
			if (extendedLen > MAX_EXTENDED_BUFFER_SIZE)
			{
				auto extended = std::make_unique<uint8_t[]> (extendedLen);
				memcpy (extended.get (), buf + DEFAULT_IDENTITY_SIZE, extendedLen);
				m_ExtendedBufferPtr = std::move (extended);
			}
			else
				memcpy (m_ExtendedBuffer, buf + DEFAULT_IDENTITY_SIZE, extendedLen);
			m_ExtendedLen = extendedLen;
		}

		if (m_StandardIdentity.certificate[0] == CERTIFICATE_TYPE_KEY)
		{
			// KeyCertificate layout: sig type, crypto type, then excess signing
			// key bytes (and optional excess crypto key bytes). Validate the
			// signing part before any verifier reads it. Java's
			// SigningPublicKey.toTypedKey() additionally rejects any excess data
			// when the crypto type is ElGamal (0).
			const uint8_t * extended = GetExtendedBuffer ();
			SigningKeyType signingType = bufbe16toh (extended);
			CryptoKeyType cryptoType = bufbe16toh (extended + 2);
			SigningKeySizes sizes { };
			if (GetSigningKeySizes (signingType, sizes))
			{
				size_t signingExtra = sizes.publicKey > 128 ? sizes.publicKey - 128 : 0;
				if (extendedLen < 4 + signingExtra)
				{
					LogPrint (eLogError, "Identity: Key certificate length ", extendedLen,
						" is too short for signing key type ", (int)signingType);
					m_ExtendedLen = 0;
					m_ExtendedBufferPtr.reset ();
					return 0;
				}
				if (cryptoType == CRYPTO_KEY_TYPE_ELGAMAL && extendedLen != 4 + signingExtra)
				{
					LogPrint (
						eLogError, "Identity: Key certificate has excess data for crypto key type ", (int)cryptoType);
					m_ExtendedLen = 0;
					m_ExtendedBufferPtr.reset ();
					return 0;
				}
			}
		}

		const size_t fullLen = DEFAULT_IDENTITY_SIZE + m_ExtendedLen;
		SHA256 (buf, fullLen, m_IdentHash);
		m_IsValid = true;

		CreateVerifier ();

		return fullLen;
	}

	size_t IdentityEx::ToBuffer (uint8_t * buf, size_t len) const
	{
		const size_t fullLen = GetFullLen ();
		if (!fullLen || !buf || fullLen > len) return 0; // invalid or buffer is too small
		memcpy (buf, &m_StandardIdentity, DEFAULT_IDENTITY_SIZE);
		if (m_ExtendedLen > 0)
		{
			if (m_ExtendedLen > MAX_EXTENDED_BUFFER_SIZE)
				memcpy (buf + DEFAULT_IDENTITY_SIZE, m_ExtendedBufferPtr.get (), m_ExtendedLen);
			else
				memcpy (buf + DEFAULT_IDENTITY_SIZE, m_ExtendedBuffer, m_ExtendedLen);
		}
		return fullLen;
	}

	size_t IdentityEx::FromBase64 (std::string_view s)
	{
		std::vector<uint8_t> buf (s.length ()); // binary data can't exceed base64
		auto len = Base64ToByteStream (s, buf.data (), buf.size ());
		return FromBuffer (buf.data (), len);
	}

	std::string IdentityEx::ToBase64 () const
	{
		const size_t bufLen = GetFullLen ();
		std::vector<uint8_t> buf (bufLen);
		size_t l = ToBuffer (buf.data (), bufLen);
		return i2p::data::ByteStreamToBase64 (buf.data (), l);
	}

	size_t IdentityEx::GetSigningPublicKeyLen () const
	{
		if (m_Verifier) return m_Verifier->GetPublicKeyLen ();
		SigningKeySizes sizes { };
		if (GetSigningKeySizes (GetSigningKeyType (), sizes)) return sizes.publicKey;
		return 128;
	}

	const uint8_t * IdentityEx::GetSigningPublicKeyBuffer () const
	{
		auto keyLen = GetSigningPublicKeyLen ();
		if (keyLen > 128) return nullptr; // P521, RSA or PQ
		return m_StandardIdentity.signingKey + 128 - keyLen;
	}

	size_t IdentityEx::GetSigningPrivateKeyLen () const
	{
		if (m_Verifier) return m_Verifier->GetPrivateKeyLen ();
		SigningKeySizes sizes { };
		if (GetSigningKeySizes (GetSigningKeyType (), sizes)) return sizes.privateKey;
		return GetSignatureLen () / 2;
	}

	size_t IdentityEx::GetSignatureLen () const
	{
		if (m_Verifier) return m_Verifier->GetSignatureLen ();
		SigningKeySizes sizes { };
		if (GetSigningKeySizes (GetSigningKeyType (), sizes)) return sizes.signature;
		return i2p::crypto::DSA_SIGNATURE_LENGTH;
	}
	bool IdentityEx::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (m_Verifier) return m_Verifier->Verify (buf, len, signature);
		return false;
	}

	bool IdentityEx::Verify (
		const uint8_t * buf, size_t len, const uint8_t * signature, i2p::crypto::RSASignatureMode rsaMode) const
	{
		if (!m_Verifier) return false;
		if (!IsRSA ()) return m_Verifier->Verify (buf, len, signature);
		std::unique_ptr<i2p::crypto::Verifier> verifier (CreateVerifier (GetSigningKeyType (), rsaMode));
		if (!verifier || !ConfigureVerifier (*verifier)) return false;
		return verifier->Verify (buf, len, signature);
	}

	SigningKeyType IdentityEx::GetSigningKeyType () const
	{
		if (m_StandardIdentity.certificate[0] == CERTIFICATE_TYPE_KEY && m_ExtendedLen >= 2)
			return bufbe16toh (GetExtendedBuffer ()); // signing key
		return SIGNING_KEY_TYPE_DSA_SHA1;
	}

	bool IdentityEx::IsRSA () const
	{
		auto sigType = GetSigningKeyType ();
		return sigType <= SIGNING_KEY_TYPE_RSA_SHA512_4096 && sigType >= SIGNING_KEY_TYPE_RSA_SHA256_2048;
	}

	CryptoKeyType IdentityEx::GetCryptoKeyType () const
	{
		if (m_StandardIdentity.certificate[0] == CERTIFICATE_TYPE_KEY && m_ExtendedLen >= 4)
			return bufbe16toh (GetExtendedBuffer () + 2); // crypto key
		return CRYPTO_KEY_TYPE_ELGAMAL;
	}

	i2p::crypto::Verifier * IdentityEx::CreateVerifier (SigningKeyType keyType, i2p::crypto::RSASignatureMode rsaMode)
	{
		switch (keyType)
		{
		case SIGNING_KEY_TYPE_DSA_SHA1: return new i2p::crypto::DSAVerifier ();
		case SIGNING_KEY_TYPE_ECDSA_SHA256_P256: return new i2p::crypto::ECDSAP256Verifier ();
		case SIGNING_KEY_TYPE_ECDSA_SHA384_P384: return new i2p::crypto::ECDSAP384Verifier ();
		case SIGNING_KEY_TYPE_ECDSA_SHA512_P521: return new i2p::crypto::ECDSAP521Verifier ();
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519: return new i2p::crypto::EDDSA25519Verifier ();
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph: return new i2p::crypto::EDDSA25519phVerifier ();
		case SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256:
			return new i2p::crypto::GOSTR3410_256_Verifier (i2p::crypto::eGOSTR3410CryptoProA);
		case SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512:
			return new i2p::crypto::GOSTR3410_512_Verifier (i2p::crypto::eGOSTR3410TC26A512);
		case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519: return new i2p::crypto::RedDSA25519Verifier ();
		case SIGNING_KEY_TYPE_RSA_SHA256_2048: return new i2p::crypto::RSAVerifier (256, EVP_sha256 (), rsaMode);
		case SIGNING_KEY_TYPE_RSA_SHA384_3072: return new i2p::crypto::RSAVerifier (384, EVP_sha384 (), rsaMode);
		case SIGNING_KEY_TYPE_RSA_SHA512_4096: return new i2p::crypto::RSAVerifier (512, EVP_sha512 (), rsaMode);
		default: LogPrint (eLogError, "Identity: Signing key type ", (int)keyType, " is not supported");
		}
		return nullptr;
	}

	bool IdentityEx::ConfigureVerifier (i2p::crypto::Verifier & verifier) const
	{
		auto keyLen = verifier.GetPublicKeyLen ();
		const auto keyType = GetSigningKeyType ();
		if (keyLen <= 128)
		{
			verifier.SetPublicKey (m_StandardIdentity.signingKey + 128 - keyLen);
			return true;
		}
		if (IsRSAKeyType (keyType))
		{
			// RSA public keys are the modulus: 128 bytes in the
			// standard identity and the remainder in the key
			// certificate, like P-521. Handle this before the PQ
			// branch, which uses a different layout.
			std::vector<uint8_t> signingKey (keyLen);
			memcpy (signingKey.data (), m_StandardIdentity.signingKey, 128);
			size_t excessLen = keyLen - 128;
			const uint8_t * extended = GetExtendedBuffer ();
			if (!extended || m_ExtendedLen < 4 + excessLen)
			{
				LogPrint (eLogError, "Identity: Key certificate has no room for RSA signing key type ", (int)keyType);
				return false;
			}
			memcpy (signingKey.data () + 128, extended + 4, excessLen);
			verifier.SetPublicKey (signingKey.data ());
			return true;
		}
#if OPENSSL_PQ
		if (keyLen > 384)
		{
			// for post-quantum
			size_t excessLen = keyLen - 384;
			const uint8_t * extended = GetExtendedBuffer ();
			if (!extended || m_ExtendedLen < 4 + excessLen)
			{
				LogPrint (eLogError, "Identity: Key certificate has no room for signing key type ", (int)keyType);
				return false;
			}
			std::vector<uint8_t> signingKey (keyLen);
			memcpy (signingKey.data (), m_StandardIdentity, 384);
			memcpy (signingKey.data () + 384, extended + 4,
				excessLen); // right after signing and crypto key types
			verifier.SetPublicKey (signingKey.data ());
			return true;
		}
#endif
		// for P521
		std::vector<uint8_t> signingKey (keyLen);
		memcpy (signingKey.data (), m_StandardIdentity.signingKey, 128);
		size_t excessLen = keyLen - 128;
		const uint8_t * extended = GetExtendedBuffer ();
		if (!extended || m_ExtendedLen < 4 + excessLen)
		{
			LogPrint (eLogError, "Identity: Key certificate has no room for signing key type ", (int)keyType);
			return false;
		}
		memcpy (signingKey.data () + 128, extended + 4,
			excessLen); // right after signing and crypto key types
		verifier.SetPublicKey (signingKey.data ());
		return true;
	}

	void IdentityEx::CreateVerifier ()
	{
		if (!m_IsValid)
		{
			m_Verifier = nullptr;
			return;
		}
		if (!m_Verifier)
		{
			std::unique_ptr<i2p::crypto::Verifier> verifier (CreateVerifier (GetSigningKeyType ()));
			if (verifier && ConfigureVerifier (*verifier)) m_Verifier = std::move (verifier);
		}
	}

	std::shared_ptr<i2p::crypto::CryptoKeyEncryptor> IdentityEx::CreateEncryptor (
		CryptoKeyType keyType, const uint8_t * key)
	{
		switch (keyType)
		{
		case CRYPTO_KEY_TYPE_ELGAMAL: return std::make_shared<i2p::crypto::ElGamalEncryptor> (key); break;
		case CRYPTO_KEY_TYPE_ECIES_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD:
			return std::make_shared<i2p::crypto::ECIESX25519AEADRatchetEncryptor> (key);
			break;
		case CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC:
			return std::make_shared<i2p::crypto::ECIESP256Encryptor> (key);
			break;
		default: LogPrint (eLogError, "Identity: Unknown crypto key type ", (int)keyType);
		};
		return nullptr;
	}

	std::shared_ptr<i2p::crypto::CryptoKeyEncryptor> IdentityEx::CreateEncryptor (const uint8_t * key) const
	{
		if (!key) key = GetEncryptionPublicKey (); // use publicKey
		return CreateEncryptor (GetCryptoKeyType (), key);
	}

	size_t GetIdentityBufferLen (const uint8_t * buf, size_t len)
	{
		if (len < DEFAULT_IDENTITY_SIZE) return 0;
		size_t l = DEFAULT_IDENTITY_SIZE + bufbe16toh (buf + DEFAULT_IDENTITY_SIZE - 2);
		if (l > len) return 0;
		return l;
	}

	size_t B33OfflineKeys::FromBuffer (const uint8_t * buf, size_t len, const IdentHash & ident)
	{
		m_Buf.clear ();
		if (!buf || len > SecureBytes::MAX_CAPACITY || len < B33_OFFLINE_KEYS_HEADER_LENGTH
			|| buf[0] != B33_OFFLINE_KEYS_VERSION || memcmp (buf + 1, ident, IdentHash::len))
		{
			LogPrint (
				eLogWarning, "Identity: ", len, " bytes behind the keys are not b33 offline keys of this destination");
			return 0;
		}
		m_Buf.assign (buf, buf + len);
		return len;
	}

	size_t B33OfflineKeys::ToBuffer (uint8_t * buf, size_t len) const
	{
		if (m_Buf.empty () || !buf || m_Buf.size () > len) return 0;
		memcpy (buf, m_Buf.data (), m_Buf.size ());
		return m_Buf.size ();
	}

	OfflinePrivateKeys::OfflinePrivateKeys (const PrivateKeys & keys, const char * date)
		: PrivateKeys (keys)
	{
		const uint8_t * buf = GetB33OfflineKeys ().GetBuffer ();
		size_t len = GetB33OfflineKeys ().GetLen ();
		if (!len) return;
		BlindedPublicKey blindedKey (GetPublic ());
		std::unique_ptr<i2p::crypto::Verifier> blindedVerifier (
			IdentityEx::CreateVerifier (blindedKey.GetBlindedSigType ()));
		uint8_t blindedPub[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH]; // 32 max
		if (!blindedVerifier || !blindedKey.GetBlindedKey (date, blindedPub)) return;
		blindedVerifier->SetPublicKey (blindedPub);
		uint16_t numKeys = bufbe16toh (buf + B33_OFFLINE_KEYS_HEADER_LENGTH - 2);
		size_t offset = B33_OFFLINE_KEYS_HEADER_LENGTH;
		for (uint16_t i = 0; i < numKeys && offset + OFFLINE_SIGNATURE_HEADER_LENGTH < len; i++)
		{
			const uint8_t * key = buf + offset;
			SigningKeyType transientSigType = bufbe16toh (key + 4);
			std::unique_ptr<i2p::crypto::Verifier> transientVerifier (
				IdentityEx::CreateVerifier (transientSigType, i2p::crypto::RSASignatureMode::DigestInfo));
			if (!transientVerifier) break;
			size_t signedLen = OFFLINE_SIGNATURE_HEADER_LENGTH + transientVerifier->GetPublicKeyLen ();
			size_t offlineSignatureLen = signedLen + blindedVerifier->GetSignatureLen ();
			if (offset + offlineSignatureLen + transientVerifier->GetPrivateKeyLen () > len) break;
			transientVerifier->SetPublicKey (key + OFFLINE_SIGNATURE_HEADER_LENGTH);
			char keyDate[9];
			// a key is for the day its signature expires at the end of
			uint32_t keyExpires = bufbe32toh (key);
			if (keyExpires < SECONDS_PER_DAY)
			{
				offset += offlineSignatureLen + transientVerifier->GetPrivateKeyLen ();
				continue;
			}
			i2p::util::GetDateString (keyExpires - SECONDS_PER_DAY, keyDate);
			if (!strncmp (keyDate, date, 8))
			{
				if (!blindedVerifier->Verify (key, signedLen, key + signedLen))
				{
					LogPrint (eLogError, "Identity: b33 offline key for ", date,
						" is not signed by the blinded key of that day");
					return;
				}
				m_Signer.reset (CreateSigner (transientSigType, key + offlineSignatureLen));
				if (!m_Signer) return;
				if (IsRSAKeyType (transientSigType) && !ValidateRSASigningKeyPair (*m_Signer, *transientVerifier))
				{
					LogPrint (eLogError, "Identity: b33 offline RSA signing key pair is invalid");
					m_Signer.reset ();
					return;
				}
				m_SignatureLen = transientVerifier->GetSignatureLen ();
				m_OfflineSignature.assign (key, key + offlineSignatureLen);
				m_TransientPrivateKey
					= std::span<const uint8_t> (key + offlineSignatureLen, transientVerifier->GetPrivateKeyLen ());
				return;
			}
			offset += offlineSignatureLen + transientVerifier->GetPrivateKeyLen ();
		}
		LogPrint (eLogError, "Identity: No b33 offline key for ", date);
	}

	PrivateKeys & PrivateKeys::operator= (const Keys & keys)
	{
		m_Public = std::make_shared<IdentityEx> (Identity (keys));
		memcpy (m_PrivateKey, keys.privateKey, 256); // 256
		size_t keyLen = m_Public->GetSigningPrivateKeyLen ();
		m_SigningPrivateKey.assign (keys.signingPrivateKey, keys.signingPrivateKey + keyLen);
		m_OfflineSignature.clear ();
		m_TransientSignatureLen = 0;
		m_TransientSigningPrivateKeyLen = 0;
		m_B33OfflineKeys = B33OfflineKeys ();
		m_Signer = nullptr;
		CreateSigner ();
		return *this;
	}

	PrivateKeys & PrivateKeys::operator= (const PrivateKeys & other)
	{
		if (!other.m_Public)
		{
			m_Public = nullptr;
			m_Signer = nullptr;
			m_OfflineSignature.clear ();
			m_SigningPrivateKey.clear ();
			m_TransientSignatureLen = 0;
			m_TransientSigningPrivateKeyLen = 0;
			m_B33OfflineKeys = B33OfflineKeys ();
			memset (m_PrivateKey, 0, sizeof (m_PrivateKey));
			return *this;
		}
		m_Public = std::make_shared<IdentityEx> (*other.m_Public);
		memcpy (m_PrivateKey, other.m_PrivateKey, 256); // 256
		m_OfflineSignature = other.m_OfflineSignature;
		m_TransientSignatureLen = other.m_TransientSignatureLen;
		m_TransientSigningPrivateKeyLen = other.m_TransientSigningPrivateKeyLen;
		m_B33OfflineKeys = other.m_B33OfflineKeys;
		m_SigningPrivateKey = other.m_SigningPrivateKey;
		m_Signer = nullptr;
		CreateSigner ();
		return *this;
	}

	size_t PrivateKeys::GetFullLen () const
	{
		if (!m_Public) return 0;
		size_t ret = m_Public->GetFullLen () + GetPrivateKeyLen () + m_Public->GetSigningPrivateKeyLen ();
		if (IsOfflineSignature ()) ret += m_OfflineSignature.size () + m_TransientSigningPrivateKeyLen;
		return ret + m_B33OfflineKeys.GetLen ();
	}

	/*
	 * @brief Parse a private key file (identity, crypto key, signing key,
	 *        ...).
	 * @param buf untrusted key material as stored in a destination file.
	 * @param len bytes available.
	 * @return bytes consumed, or 0 when the material is rejected.
	 *
	 * The layout is identity, crypto private key, signing private key, and
	 * then, only when the signing key is all zeros, the offline-signature
	 * block (expiry, transient type, public key, signature) followed by
	 * the transient private key. Optional trailing b33 offline keys are
	 * accepted only when they are bound to this identity's hash. Every
	 * length is compared against the remaining bytes before it is used.
	 *
	 * A ScopeExit resets the object to an empty key on every early return,
	 * so a partially parsed file never leaves usable material behind; the
	 * guard is dismissed only by the successful return. Offline signatures
	 * are verified here, because this is the only place that still has the
	 * destination public key and the transient key together.
	 */
	size_t PrivateKeys::FromBuffer (const uint8_t * buf, size_t len)
	{
		const auto reset = [this] ()
		{
			m_Public = nullptr;
			m_Signer = nullptr;
			m_OfflineSignature.clear ();
			m_SigningPrivateKey.clear ();
			m_TransientSignatureLen = 0;
			m_TransientSigningPrivateKeyLen = 0;
			m_B33OfflineKeys = B33OfflineKeys ();
			memset (m_PrivateKey, 0, sizeof (m_PrivateKey));
		};
		// SecureBytes::clear wipes every retained capacity byte.
		reset ();

		// A parse that does not reach the final return leaves no partial key
		// material behind. The guard is dismissed only by the successful
		// return below.
		i2p::modern::ScopeExit clearOnFailure (reset);

		if (!buf) return 0;
		auto pub = std::make_shared<IdentityEx> ();
		size_t ret = pub->FromBuffer (buf, len);
		if (!ret) return 0;
		m_Public = std::move (pub);

		auto cryptoKeyLen = GetPrivateKeyLen ();
		if (!cryptoKeyLen)
		{
			LogPrint (eLogError, "Identity: Unsupported crypto key type ", (int)m_Public->GetCryptoKeyType (),
				" in private keys");
			return 0;
		}
		if (ret > len || cryptoKeyLen > len - ret) return 0;
		memcpy (m_PrivateKey, buf + ret, cryptoKeyLen);
		ret += cryptoKeyLen;
		size_t signingPrivateKeySize = m_Public->GetSigningPrivateKeyLen ();
		if (ret > len || signingPrivateKeySize > len - ret) return 0;
		m_SigningPrivateKey.assign (buf + ret, buf + ret + signingPrivateKeySize);
		ret += signingPrivateKeySize;
		m_Signer = nullptr;
		// check if signing private key is all zeros
		bool allzeros = true;
		for (size_t i = 0; i < signingPrivateKeySize; i++)
			if (m_SigningPrivateKey[i])
			{
				allzeros = false;
				break;
			}
		if (allzeros)
		{
			// offline information
			if (len - ret < OFFLINE_SIGNATURE_HEADER_LENGTH) return 0; // expires(4) + key type(2)
			const uint8_t * offlineInfo = buf + ret;
			uint32_t expires = bufbe32toh (buf + ret);
			ret += 4; // expires timestamp
			if (expires <= i2p::util::GetSecondsSinceEpoch ())
			{
				LogPrint (eLogError, "Identity: Offline signature expired");
				return 0;
			}
			SigningKeyType keyType = bufbe16toh (buf + ret);
			ret += 2; // key type
			std::unique_ptr<i2p::crypto::Verifier> transientVerifier (
				IdentityEx::CreateVerifier (keyType, i2p::crypto::RSASignatureMode::DigestInfo));
			if (!transientVerifier) return 0;
			auto keyLen = transientVerifier->GetPublicKeyLen ();
			if (ret > len || keyLen > len - ret) return 0;
			transientVerifier->SetPublicKey (buf + ret);
			ret += keyLen;
			auto offlineSignatureLen = m_Public->GetSignatureLen ();
			if (ret > len || offlineSignatureLen > len - ret) return 0;
			if (!m_Public->Verify (offlineInfo, keyLen + 6, buf + ret, i2p::crypto::RSASignatureMode::DigestInfo))
			{
				LogPrint (eLogError, "Identity: Offline signature verification failed");
				return 0;
			}
			ret += offlineSignatureLen;
			m_TransientSignatureLen = transientVerifier->GetSignatureLen ();
			// copy offline signature
			size_t offlineInfoLen = buf + ret - offlineInfo;
			m_OfflineSignature.assign (offlineInfo, offlineInfo + offlineInfoLen);
			// override signing private key
			m_TransientSigningPrivateKeyLen = transientVerifier->GetPrivateKeyLen ();
			if (ret > len || m_TransientSigningPrivateKeyLen > len - ret) return 0;
			m_SigningPrivateKey.assign (buf + ret, buf + ret + m_TransientSigningPrivateKeyLen);
			ret += m_TransientSigningPrivateKeyLen;
			CreateSigner (keyType);
			if (!m_Signer) return 0;
			if (IsRSAKeyType (keyType) && !ValidateRSASigningKeyPair (*m_Signer, *transientVerifier))
			{
				LogPrint (eLogError, "Identity: Offline RSA signing key pair is invalid");
				return 0;
			}
		}
		else
		{
			const auto keyType = m_Public->GetSigningKeyType ();
			CreateSigner (keyType);
			if ((keyType == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 || keyType == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph
					|| IsRSAKeyType (keyType))
				&& !m_Signer)
				return 0;
		}
		if (ret < len)
		{
			size_t b33Len = m_B33OfflineKeys.FromBuffer (buf + ret, len - ret, m_Public->GetIdentHash ());
			if (b33Len) ret += b33Len;
		}
		clearOnFailure.dismiss ();
		return ret;
	}

	bool PrivateKeys::LoadRouterEncryptionPrefix (std::span<const uint8_t> prefix)
	{
		constexpr size_t identityBytes = DEFAULT_IDENTITY_SIZE + 4;
		if (m_Public || m_Signer || !m_SigningPrivateKey.empty () || prefix.size () != identityBytes + 32) return false;
		auto pub = std::make_shared<IdentityEx> ();
		if (pub->FromBuffer (prefix.data (), identityBytes) != identityBytes
			|| pub->GetSigningKeyType () != SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
			|| pub->GetCryptoKeyType () != CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			return false;
		i2p::crypto::X25519Keys validated (prefix.data () + identityBytes, pub->GetEncryptionPublicKey ());
		if (!validated.GetPrivateKey (m_PrivateKey)) return false;
		m_Public = std::move (pub);
		return true;
	}

	size_t PrivateKeys::ToBuffer (uint8_t * buf, size_t len) const
	{
		if (!m_Public || !buf) return 0;
		size_t ret = m_Public->ToBuffer (buf, len);
		if (!ret) return 0;
		auto cryptoKeyLen = GetPrivateKeyLen ();
		if (!cryptoKeyLen || ret > len || cryptoKeyLen > len - ret) return 0;
		memcpy (buf + ret, m_PrivateKey, cryptoKeyLen);
		ret += cryptoKeyLen;
		size_t signingPrivateKeySize = m_Public->GetSigningPrivateKeyLen ();
		if (ret > len || signingPrivateKeySize > len - ret) return 0;
		if (IsOfflineSignature ())
			memset (buf + ret, 0, signingPrivateKeySize);
		else
		{
			if (signingPrivateKeySize > m_SigningPrivateKey.size ()) return 0; // private key is not set
			memcpy (buf + ret, m_SigningPrivateKey.data (), signingPrivateKeySize);
		}
		ret += signingPrivateKeySize;
		if (IsOfflineSignature ())
		{
			// offline signature
			auto offlineSignatureLen = m_OfflineSignature.size ();
			if (ret > len || offlineSignatureLen > len - ret) return 0;
			memcpy (buf + ret, m_OfflineSignature.data (), offlineSignatureLen);
			ret += offlineSignatureLen;
			// transient private key
			if (ret > len || m_TransientSigningPrivateKeyLen > len - ret
				|| m_TransientSigningPrivateKeyLen > m_SigningPrivateKey.size ())
				return 0;
			memcpy (buf + ret, m_SigningPrivateKey.data (), m_TransientSigningPrivateKeyLen);
			ret += m_TransientSigningPrivateKeyLen;
		}
		if (m_B33OfflineKeys.GetLen () && !m_B33OfflineKeys.ToBuffer (buf + ret, len - ret)) return 0;
		ret += m_B33OfflineKeys.GetLen ();
		return ret;
	}

	size_t PrivateKeys::FromBase64 (std::string_view s)
	{
		if (s.length () > SecureBytes::MAX_CAPACITY) return 0;
		SecureBytes buf (s.length ());
		size_t l = i2p::data::Base64ToByteStream (s, buf.data (), buf.size ());
		return FromBuffer (buf.data (), l);
	}

	std::string PrivateKeys::ToBase64 () const
	{
		if (GetFullLen () > SecureBytes::MAX_CAPACITY) return { };
		SecureBytes buf (GetFullLen ());
		size_t l = ToBuffer (buf.data (), buf.size ());
		return i2p::data::ByteStreamToBase64 (buf.data (), l);
	}

	// The long-term authorization is checked on import or creation.
	// Recheck its lifetime on every use, including day-bound b33 keys.
	static i2p::crypto::SigningResult SignTransient (const i2p::crypto::Signer & signer,
		std::span<const uint8_t> authorization, std::span<const uint8_t> message, std::span<uint8_t> signature)
	{
		if (authorization.size () < OFFLINE_SIGNATURE_HEADER_LENGTH
			|| bufbe32toh (authorization.data ()) <= i2p::util::GetSecondsSinceEpoch ())
			return i2p::unexpected (i2p::crypto::SigningError::Unavailable);
		std::unique_ptr<i2p::crypto::Verifier> verifier (IdentityEx::CreateVerifier (
			bufbe16toh (authorization.data () + 4), i2p::crypto::RSASignatureMode::DigestInfo));
		if (!verifier || verifier->GetPublicKeyLen () > authorization.size () - OFFLINE_SIGNATURE_HEADER_LENGTH)
			return i2p::unexpected (i2p::crypto::SigningError::Unavailable);
		verifier->SetPublicKey (authorization.data () + OFFLINE_SIGNATURE_HEADER_LENGTH);
		return signer.SignVerified (message, signature, *verifier);
	}

	i2p::crypto::SigningResult OfflinePrivateKeys::SignVerified (
		std::span<const uint8_t> message, std::span<uint8_t> signature) const
	{
		if (!m_Signer) return i2p::unexpected (i2p::crypto::SigningError::Unavailable);
		return SignTransient (*m_Signer, m_OfflineSignature.view (), message, signature);
	}

	i2p::crypto::SigningResult PrivateKeys::SignVerified (
		std::span<const uint8_t> message, std::span<uint8_t> signature) const
	{
		if (!m_Public || !m_Public->m_Verifier || !m_Signer)
			return i2p::unexpected (i2p::crypto::SigningError::Unavailable);
		if (IsOfflineSignature ()) return SignTransient (*m_Signer, m_OfflineSignature.view (), message, signature);
		if (m_Public->IsRSA ())
		{
			// RSA production signatures use Java's byte[] DigestInfo mode
			// and must not be accepted in the raw prehashed encoding.
			std::unique_ptr<i2p::crypto::Verifier> verifier (
				IdentityEx::CreateVerifier (m_Public->GetSigningKeyType (), i2p::crypto::RSASignatureMode::DigestInfo));
			if (!verifier || !m_Public->ConfigureVerifier (*verifier))
				return i2p::unexpected (i2p::crypto::SigningError::Unavailable);
			return m_Signer->SignVerified (message, signature, *verifier);
		}
		return m_Signer->SignVerified (message, signature, *m_Public->m_Verifier);
	}

	bool PrivateKeys::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!m_Public || !signature) return false;
		const size_t size = GetSignatureLen ();
		if (len >= 0 && (buf || !len) && SignVerified ({ buf, static_cast<size_t> (len) }, { signature, size }))
			return true;
		memset (signature, 0, size);
		return false;
	}

	uint32_t PrivateKeys::OfflineExpiration () const noexcept
	{
		return IsOfflineSignature () && m_OfflineSignature.size () >= OFFLINE_SIGNATURE_HEADER_LENGTH
			? bufbe32toh (m_OfflineSignature.data ())
			: 0;
	}

	std::shared_ptr<const PrivateKeys> PrivateKeys::RenewOffline (const PrivateKeys & other, uint64_t now) const
	{
		const auto expires = other.OfflineExpiration ();
		if (!m_Public || !other.m_Public || !OfflineExpiration () || expires <= now || expires <= OfflineExpiration ()
			|| m_Public->GetIdentHash () != other.m_Public->GetIdentHash ())
			return { };
		const auto & block = other.m_OfflineSignature;
		const auto length = GetPrivateKeyLen ();
		if (!length || length > sizeof (m_PrivateKey) || length != other.GetPrivateKeyLen ()
			|| CRYPTO_memcmp (m_PrivateKey, other.m_PrivateKey, length) != 0)
			return { };
		const auto signature = m_Public->GetSignatureLen ();
		if (!signature || signature >= block.size () || block.size () - signature <= OFFLINE_SIGNATURE_HEADER_LENGTH
			|| !m_Public->Verify (block.data (), block.size () - signature, block.data () + block.size () - signature,
				i2p::crypto::RSASignatureMode::DigestInfo))
			return { };
		auto candidate = std::make_shared<PrivateKeys> (other);
		candidate->m_Public = m_Public;
		std::memcpy (candidate->m_PrivateKey, m_PrivateKey, sizeof (m_PrivateKey));
		// A valid authorization does not prove that the private
		// transient in the file corresponds to its delegated key.
		std::vector<uint8_t> proof (candidate->GetSignatureLen ());
		if (!candidate->SignVerified (block, proof)) return { };
		return candidate;
	}

	void PrivateKeys::CreateSigner () const
	{
		if (!m_Public) return;
		if (IsOfflineSignature ())
			CreateSigner (bufbe16toh (m_OfflineSignature.data () + 4)); // key type
		else
			CreateSigner (m_Public->GetSigningKeyType ());
	}

	void PrivateKeys::CreateSigner (SigningKeyType keyType) const
	{
		if (!m_Public || m_Signer) return;
		SigningKeySizes sizes { };
		if (!GetSigningKeySizes (keyType, sizes) || m_SigningPrivateKey.size () < sizes.privateKey)
		{
			LogPrint (eLogError, "Identity: Signing private key is missing or truncated for type ", (int)keyType);
			return;
		}
		if (keyType == SIGNING_KEY_TYPE_DSA_SHA1)
			m_Signer.reset (
				new i2p::crypto::DSASigner (m_SigningPrivateKey.data (), m_Public->GetStandardIdentity ().signingKey));
		else if (keyType == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 && !IsOfflineSignature ())
		{
			// Retain the supplied identity only when modern or historical
			// scalar derivation proves the same public/private key pair.
			auto signer = std::make_unique<i2p::crypto::EDDSA25519Signer> (m_SigningPrivateKey.data (),
				m_Public->GetStandardIdentity ().signingKey
					+ (sizeof (Identity::signingKey) - i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH));
			if (signer->IsValid ())
				m_Signer = std::move (signer);
			else
				LogPrint (eLogError, "Identity: EdDSA signing key pair is invalid");
		}
		else if (keyType == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph && !IsOfflineSignature ())
		{
			auto signer = std::make_unique<i2p::crypto::EDDSA25519phSigner> (m_SigningPrivateKey.data (),
				m_Public->GetStandardIdentity ().signingKey
					+ (sizeof (Identity::signingKey) - i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH));
			if (signer->IsValid ())
				m_Signer = std::move (signer);
			else
				LogPrint (eLogError, "Identity: Ed25519ph signing key pair is invalid");
		}
		else
		{
			// public key is not required for DSA/ECDSA/GOST, but an RSA
			// signer is only installed after proving the identity's public
			// key matches the n||d private key.
			std::unique_ptr<i2p::crypto::Signer> signer (CreateSigner (keyType, m_SigningPrivateKey.data ()));
			if (signer && IsRSAKeyType (keyType) && !IsOfflineSignature ())
			{
				std::unique_ptr<i2p::crypto::Verifier> verifier (
					IdentityEx::CreateVerifier (keyType, i2p::crypto::RSASignatureMode::DigestInfo));
				if (!verifier || !m_Public->ConfigureVerifier (*verifier)
					|| !ValidateRSASigningKeyPair (*signer, *verifier))
				{
					LogPrint (eLogError, "Identity: RSA signing key pair is invalid");
					signer.reset ();
				}
			}
			if (signer) m_Signer = std::move (signer);
		}
	}

	i2p::crypto::Signer * PrivateKeys::CreateSigner (SigningKeyType keyType, const uint8_t * priv)
	{
		switch (keyType)
		{
		case SIGNING_KEY_TYPE_ECDSA_SHA256_P256: return new i2p::crypto::ECDSAP256Signer (priv); break;
		case SIGNING_KEY_TYPE_ECDSA_SHA384_P384: return new i2p::crypto::ECDSAP384Signer (priv); break;
		case SIGNING_KEY_TYPE_ECDSA_SHA512_P521: return new i2p::crypto::ECDSAP521Signer (priv); break;
		case SIGNING_KEY_TYPE_RSA_SHA256_2048:
		case SIGNING_KEY_TYPE_RSA_SHA384_3072:
		case SIGNING_KEY_TYPE_RSA_SHA512_4096:
		{
			size_t keyLen = 0;
			const EVP_MD * hash = nullptr;
			if (!GetRSASigningParameters (keyType, keyLen, hash)) break;
			auto signer = std::make_unique<i2p::crypto::RSASigner> (
				keyLen, hash, priv, i2p::crypto::RSASignatureMode::DigestInfo);
			return signer->IsValid () ? signer.release () : nullptr;
		}
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
		{
			auto signer = std::make_unique<i2p::crypto::EDDSA25519Signer> (priv);
			return signer->IsValid () ? signer.release () : nullptr;
		}
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph:
		{
			auto signer = std::make_unique<i2p::crypto::EDDSA25519phSigner> (priv);
			return signer->IsValid () ? signer.release () : nullptr;
		}
		case SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256:
			return new i2p::crypto::GOSTR3410_256_Signer (i2p::crypto::eGOSTR3410CryptoProA, priv);
			break;
		case SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512:
			return new i2p::crypto::GOSTR3410_512_Signer (i2p::crypto::eGOSTR3410TC26A512, priv);
			break;
		case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519:
		{
			auto signer = std::make_unique<i2p::crypto::RedDSA25519Signer> (priv);
			return signer->IsValid () ? signer.release () : nullptr;
		}
		default: LogPrint (eLogError, "Identity: Signing key type ", (int)keyType, " is not supported");
		}
		return nullptr;
	}

	size_t PrivateKeys::GetSignatureLen () const
	{
		if (!m_Public) return 0;
		return IsOfflineSignature () ? m_TransientSignatureLen : m_Public->GetSignatureLen ();
	}

	size_t PrivateKeys::GetPrivateKeyLen () const
	{
		if (!m_Public) return 0;
		return i2p::crypto::GetCryptoPrivateKeyLen (m_Public->GetCryptoKeyType ());
	}

	uint8_t * PrivateKeys::GetPadding ()
	{
		if (!m_Public) return nullptr;
		if (m_Public->GetSigningKeyType () == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519)
			return m_Public->GetEncryptionPublicKeyBuffer () + 256;
		else
			return nullptr; // only the Ed25519 signing layout exposes this padding region
	}

	std::shared_ptr<i2p::crypto::CryptoKeyDecryptor> PrivateKeys::CreateDecryptor (const uint8_t * key) const
	{
		if (!m_Public) return nullptr;
		if (!key) key = m_PrivateKey; // use privateKey
		return CreateDecryptor (m_Public->GetCryptoKeyType (), key);
	}

	std::shared_ptr<i2p::crypto::CryptoKeyDecryptor> PrivateKeys::CreateDecryptor (
		CryptoKeyType cryptoType, const uint8_t * key)
	{
		if (!key) return nullptr;
		switch (cryptoType)
		{
		case CRYPTO_KEY_TYPE_ELGAMAL: return std::make_shared<i2p::crypto::ElGamalDecryptor> (key); break;
		case CRYPTO_KEY_TYPE_ECIES_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD:
		{
			auto decryptor = std::make_shared<i2p::crypto::ECIESX25519AEADRatchetDecryptor> (key);
			if (!decryptor->HasPrivateKey ()) return nullptr;
			return decryptor;
		}
		case CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC:
			return std::make_shared<i2p::crypto::ECIESP256Decryptor> (key);
			break;
		default: LogPrint (eLogError, "Identity: Unknown crypto key type ", (int)cryptoType);
		};
		return nullptr;
	}

	/*
	 * @brief Generate a destination or router identity of the requested
	 *        types.
	 * @param type requested signing key type.
	 * @param cryptoType requested encryption key type.
	 * @param isDestination a destination keeps its
	 *                      encryption key private (the public key is
	 *                      derived from the private half later).
	 * @return A complete key set, with the historical legacy mapping for
	 *         unsupported algorithm selections.
	 * @throws std::runtime_error If provider or key generation fails.
	 *
	 * Unsupported selections retain the existing compatibility mapping;
	 * callers requiring an exact selection must compare the returned types.
	 * A supported algorithm's generation failure aborts instead of retrying
	 * another algorithm. Unknown encryption layouts map to ElGamal because
	 * key-file parsing would otherwise consume zero bytes.
	 */
	PrivateKeys PrivateKeys::CreateRandomKeys (SigningKeyType type, CryptoKeyType cryptoType, bool isDestination)
	{
		// A certificate must not name a crypto type whose key layout is
		// unknown: private-key parsing would consume zero bytes and the
		// identity would be unusable. Fall back to the default instead of
		// advertising an unsupported type.
		if (i2p::crypto::GetCryptoPublicKeyLen (cryptoType) == 0)
		{
			LogPrint (eLogError, "Identity: Crypto key type ", (int)cryptoType, " is not supported. Use ElGamal");
			cryptoType = CRYPTO_KEY_TYPE_ELGAMAL;
		}
		if (type != SIGNING_KEY_TYPE_DSA_SHA1)
		{
			PrivateKeys keys;
			// signature
			std::unique_ptr<i2p::crypto::Verifier> verifier (IdentityEx::CreateVerifier (type));
			if (!verifier)
			{
				LogPrint (eLogError, "Identity: Can't create keys with signing key type ", (int)type, ". Use DSA-SHA1");
				return PrivateKeys (i2p::data::CreateRandomKeys ()); // DSA-SHA1
			}
			std::vector<uint8_t> signingPublicKey (verifier->GetPublicKeyLen ());
			keys.m_SigningPrivateKey.assign (verifier->GetPrivateKeyLen (), 0);
			if (!GenerateSigningKeyPair (type, keys.m_SigningPrivateKey.data (), signingPublicKey.data ()))
			{
				throw std::runtime_error ("Identity: Signing key generation failed");
			}
			// encryption
			uint8_t publicKey[256] = { };
			if (isDestination)
			{
				i2p::crypto::FillRandomBytes (keys.m_PrivateKey);
			}
			else if (!GenerateCryptoKeyPair (cryptoType, keys.m_PrivateKey, publicKey))
			{
				throw std::runtime_error ("Identity: Encryption key generation failed");
			}
			// identity
			keys.m_Public = std::make_shared<IdentityEx> (
				isDestination ? nullptr : publicKey, signingPublicKey.data (), type, cryptoType);

			keys.CreateSigner ();
			if (IsRSAKeyType (type) && !keys.m_Signer)
				throw std::runtime_error ("Identity: RSA signing key validation failed");
			return keys;
		}
		if (cryptoType == CRYPTO_KEY_TYPE_ELGAMAL)
			return PrivateKeys (i2p::data::CreateRandomKeys ()); // legacy DSA-SHA1 + ElGamal

		// DSA-SHA1 with a non-ElGamal encryption type needs a key certificate
		// so that the signing and crypto types are both represented.
		PrivateKeys keys;
		keys.m_SigningPrivateKey.assign (i2p::crypto::DSA_PRIVATE_KEY_LENGTH, 0);
		uint8_t signingPublicKey[i2p::crypto::DSA_PUBLIC_KEY_LENGTH] { };
		if (!i2p::crypto::CreateDSARandomKeys (keys.m_SigningPrivateKey.data (), signingPublicKey))
		{
			throw std::runtime_error ("Identity: DSA signing key generation failed");
		}
		uint8_t publicKey[256] { };
		if (isDestination)
		{
			i2p::crypto::FillRandomBytes (keys.m_PrivateKey);
		}
		else if (!GenerateCryptoKeyPair (cryptoType, keys.m_PrivateKey, publicKey))
			throw std::runtime_error ("Identity: Encryption key generation failed");
		keys.m_Public = std::make_shared<IdentityEx> (
			isDestination ? nullptr : publicKey, signingPublicKey, SIGNING_KEY_TYPE_DSA_SHA1, cryptoType);
		keys.CreateSigner ();
		return keys;
	}

	bool PrivateKeys::GenerateSigningKeyPair (SigningKeyType type, uint8_t * priv, uint8_t * pub)
	{
		auto fail = [&] ()
		{
			SigningKeySizes sizes { };
			if (priv && pub && GetSigningKeySizes (type, sizes))
			{
				memset (priv, 0, sizes.privateKey);
				memset (pub, 0, sizes.publicKey);
			}
			return false;
		};
		switch (type)
		{
		case SIGNING_KEY_TYPE_ECDSA_SHA256_P256: return i2p::crypto::CreateECDSAP256RandomKeys (priv, pub);
		case SIGNING_KEY_TYPE_ECDSA_SHA384_P384: return i2p::crypto::CreateECDSAP384RandomKeys (priv, pub);
		case SIGNING_KEY_TYPE_ECDSA_SHA512_P521: return i2p::crypto::CreateECDSAP521RandomKeys (priv, pub);
		case SIGNING_KEY_TYPE_RSA_SHA256_2048:
		case SIGNING_KEY_TYPE_RSA_SHA384_3072:
		case SIGNING_KEY_TYPE_RSA_SHA512_4096:
		{
			SigningKeySizes sizes { };
			if (!GetSigningKeySizes (type, sizes)) return fail ();
			if (i2p::crypto::CreateRSARandomKeys (sizes.publicKey, priv, pub)) return true;
			return fail ();
		}
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519: return i2p::crypto::CreateEDDSA25519RandomKeys (priv, pub);
		case SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph: return i2p::crypto::CreateEDDSA25519RandomKeys (priv, pub);
		case SIGNING_KEY_TYPE_GOSTR3410_CRYPTO_PRO_A_GOSTR3411_256:
			return i2p::crypto::CreateGOSTR3410RandomKeys (i2p::crypto::eGOSTR3410CryptoProA, priv, pub);
		case SIGNING_KEY_TYPE_GOSTR3410_TC26_A_512_GOSTR3411_512:
			return i2p::crypto::CreateGOSTR3410RandomKeys (i2p::crypto::eGOSTR3410TC26A512, priv, pub);
		case SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519: return i2p::crypto::CreateRedDSA25519RandomKeys (priv, pub);
		default: LogPrint (eLogError, "Identity: Signing key type ", (int)type, " is not supported"); return fail ();
		}
	}

	bool PrivateKeys::GenerateCryptoKeyPair (CryptoKeyType type, uint8_t * priv, uint8_t * pub)
	{
		return GenerateCryptoKeyPairInto (type, priv ? std::span<uint8_t> (priv, 256) : std::span<uint8_t> (),
			pub ? std::span<uint8_t> (pub, 256) : std::span<uint8_t> ());
	}

	bool PrivateKeys::GenerateCryptoKeyPairInto (
		CryptoKeyType type, std::span<uint8_t> privateField, std::span<uint8_t> publicField)
	{
		// Destination sections can be shorter than legacy identity fields.
		// Neither the provider nor a failure path may touch their neighbors.
		const size_t privLen = i2p::crypto::GetCryptoPrivateKeyLen (type);
		const size_t pubLen = i2p::crypto::GetCryptoPublicKeyLen (type);
		auto * priv = privateField.data ();
		auto * pub = publicField.data ();
		auto clearOnFailure = i2p::modern::ScopeExit (
			[&] () noexcept
			{
				if (!privateField.empty ()) OPENSSL_cleanse (priv, privateField.size ());
				if (!publicField.empty ()) memset (pub, 0, publicField.size ());
			});
		const std::less<const uint8_t *> before;
		if (!privLen || !pubLen || privLen > 256 || pubLen > 256
			|| (privateField.size () != privLen && privateField.size () != 256)
			|| (publicField.size () != pubLen && publicField.size () != 256)
			|| (before (priv, pub + publicField.size ()) && before (pub, priv + privateField.size ())))
		{
			LogPrint (eLogError, "Identity: Invalid output fields or unsupported encryption type ", (int)type);
			return false;
		}
		auto isAllZero = [] (const uint8_t * buf, size_t len)
		{
			uint8_t acc = 0;
			for (size_t i = 0; i < len; ++i) acc |= buf[i];
			return acc == 0;
		};
		bool generated = false;
		switch (type)
		{
		case CRYPTO_KEY_TYPE_ELGAMAL:
			i2p::crypto::GenerateElGamalKeyPair (priv, pub);
			generated = true;
			break;
		case CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC:
			i2p::crypto::CreateECIESP256RandomKeys (priv, pub);
			generated = true;
			break;
		case CRYPTO_KEY_TYPE_ECIES_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD:
			generated = i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (priv, pub);
			break;
		default: LogPrint (eLogError, "Identity: Crypto key type ", (int)type, " is not supported");
		}
		// A provider failure is not the only way to arrive here with empty
		// key material: report both cases so CreateRandomKeys() aborts
		// instead of publishing an unusable identity.
		if (!generated || isAllZero (priv, privLen) || isAllZero (pub, pubLen))
		{
			LogPrint (eLogError, "Identity: Crypto key generation failed for type ", (int)type);
			return false;
		}
		// A reused legacy field must not retain an earlier key in its tail.
		if (privateField.size () > privLen) OPENSSL_cleanse (priv + privLen, privateField.size () - privLen);
		if (publicField.size () > pubLen) memset (pub + pubLen, 0, publicField.size () - pubLen);
		clearOnFailure.dismiss ();
		return true;
	}

	PrivateKeys PrivateKeys::CreateOfflineKeys (SigningKeyType type, uint32_t expires) const
	{
		if (!m_Public) return PrivateKeys ();
		if (IsOfflineSignature ())
		{
			// The outer signature length is the transient length for an
			// already-offline key. Chaining would size the buffer with the
			// destination signature but write the transient signature.
			LogPrint (eLogError, "Identity: Cannot chain an offline signing key");
			return PrivateKeys (*this);
		}
		if (!m_Signer) CreateSigner ();
		if (!m_Signer)
		{
			LogPrint (eLogError, "Identity: No signer for the destination signing key type ",
				(int)m_Public->GetSigningKeyType ());
			return PrivateKeys (*this);
		}
		PrivateKeys keys (*this);
		std::unique_ptr<i2p::crypto::Verifier> verifier (IdentityEx::CreateVerifier (type));
		if (verifier)
		{
			size_t pubKeyLen = verifier->GetPublicKeyLen ();
			keys.m_TransientSigningPrivateKeyLen = verifier->GetPrivateKeyLen ();
			keys.m_TransientSignatureLen = verifier->GetSignatureLen ();
			keys.m_OfflineSignature.assign (pubKeyLen + m_Public->GetSignatureLen () + 6, 0);
			keys.m_SigningPrivateKey.assign (verifier->GetPrivateKeyLen (), 0);
			htobe32buf (keys.m_OfflineSignature.data (), expires); // expires
			htobe16buf (keys.m_OfflineSignature.data () + 4, type); // type
			if (!GenerateSigningKeyPair (
					type, keys.m_SigningPrivateKey.data (), keys.m_OfflineSignature.data () + 6)) // public key
			{
				LogPrint (eLogError, "Identity: Can't generate offline signing keys");
				keys.m_SigningPrivateKey = m_SigningPrivateKey;
				keys.m_OfflineSignature.clear ();
				keys.m_TransientSignatureLen = 0;
				keys.m_TransientSigningPrivateKeyLen = 0;
				keys.m_Signer = nullptr;
				keys.CreateSigner ();
				return keys;
			}
			auto authorization = keys.m_OfflineSignature.mutable_view ();
			if (!SignVerified (authorization.first (pubKeyLen + 6), authorization.subspan (pubKeyLen + 6)))
			{
				LogPrint (eLogError, "Identity: Generated offline signature does not verify");
				keys.m_SigningPrivateKey = m_SigningPrivateKey;
				keys.m_OfflineSignature.clear ();
				keys.m_TransientSignatureLen = 0;
				keys.m_TransientSigningPrivateKeyLen = 0;
				keys.m_Signer = nullptr;
				keys.CreateSigner ();
				return keys;
			}
			// recreate signer
			keys.m_Signer = nullptr;
			keys.CreateSigner (type);
			if (!keys.m_Signer)
			{
				LogPrint (eLogError, "Identity: Can't create offline signer");
				keys.m_OfflineSignature.clear ();
				keys.m_TransientSignatureLen = 0;
				keys.m_TransientSigningPrivateKeyLen = 0;
				keys.m_SigningPrivateKey = m_SigningPrivateKey;
				keys.CreateSigner ();
			}
		}
		return keys;
	}

	Keys CreateRandomKeys ()
	{
		Keys keys { };
		auto cleanseFailure = i2p::modern::ScopeExit ([&keys] { OPENSSL_cleanse (&keys, sizeof (keys)); });
		// encryption
		if (!PrivateKeys::GenerateCryptoKeyPair (CRYPTO_KEY_TYPE_ELGAMAL, keys.privateKey, keys.publicKey))
			throw std::runtime_error ("Identity: Legacy encryption key generation failed");
		// signing
		if (!i2p::crypto::CreateDSARandomKeys (keys.signingPrivateKey, keys.signingKey))
			throw std::runtime_error ("Identity: Legacy signing key generation failed");
		cleanseFailure.dismiss ();
		return keys;
	}
}
}

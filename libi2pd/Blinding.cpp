/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Blinding.
 *
 * Implements Proposal 149 destination blinding for EdDSA and RedDSA
 * keys: b33 address parsing, credential/subcredential derivation, daily
 * key blinding, optional secret-blind alpha input and store-hash
 * calculation. Only canonical base32, supported signature types, defined
 * flag bits and the one-byte signature-type form are accepted (Java
 * 2.14.0 rejects the two-byte form); malformed, non-blindable, off-curve
 * or secret-requiring addresses without a secret produce an invalid key
 * instead of a usable address. Secret bytes are never logged and are
 * wiped on replacement and destruction.
 *
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <zlib.h> // for crc32
#include <openssl/sha.h>
#include <openssl/hmac.h>
#include <openssl/evp.h>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include "Base.h"
#include "Crypto.h"
#include "Log.h"
#include "Modern.h"
#include "Timestamp.h"
#include "I2PEndian.h"
#include "Ed25519.h"
#include "Signature.h"
#include "Blinding.h"

namespace i2p
{
namespace data
{
	const uint8_t B33_TWO_BYTES_SIGTYPE_FLAG = 0x01;
	const uint8_t B33_PER_SECRET_FLAG = 0x02;
	const uint8_t B33_PER_CLIENT_AUTH_FLAG = 0x04;

	namespace
	{
		// Proposal 123/149 blinding dates must start with eight ASCII
		// digits (YYYYMMDD in UTC). Reject missing, short or non-digit
		// values before hashing the 8-byte window so a short operand cannot
		// be read past its terminator.
		bool IsValidBlindingDate (const char * date) noexcept
		{
			if (!date) return false;
			for (size_t i = 0; i < 8; ++i)
			{
				const unsigned char ch = static_cast<unsigned char> (date[i]);
				if (ch < '0' || ch > '9') return false;
			}
			return true;
		}
	} // namespace

	BlindedPublicKey::BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, bool clientAuth,
		std::string_view secret)
		: m_IsClientAuth (clientAuth)
	{
		if (!secret.empty ())
		{
			if (secret.size () > MAX_BLINDING_SECRET_LENGTH)
			{
				LogPrint (eLogError, "Blinding: Blinding secret is too long, length ", secret.size ());
				m_IsValid = false;
				return;
			}
			m_Secret.assign (secret.data (), secret.size ());
			m_HasSecret = true;
			m_RequiresSecret = true;
		}
		if (!identity) return;
		m_SigType = identity->GetSigningKeyType ();
		m_BlindedSigType = i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519; // always 11
		if (m_SigType == i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
			|| m_SigType == i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
		{
			const uint8_t * signingKey = identity->GetSigningPublicKeyBuffer ();
			if (signingKey && identity->GetSigningPublicKeyLen () == m_PublicKey.size ())
			{
				memcpy (m_PublicKey.data (), signingKey, m_PublicKey.size ());
				m_IsValid = i2p::crypto::GetEd25519 ()->IsValidPublicKey (m_PublicKey.data ());
				if (!m_IsValid) LogPrint (eLogError, "Blinding: signing key is not a valid Ed25519 point");
			}
			else
				LogPrint (eLogError, "Blinding: Signing key of type ", (int)m_SigType, " has the wrong length");
		}
		else
			LogPrint (eLogError, "Blinding: Unsupported signature type ", (int)m_SigType);
	}

	BlindedPublicKey::BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, std::string_view secret,
		bool clientAuth)
		: BlindedPublicKey (std::move (identity), clientAuth, secret)
	{
	}

	BlindedPublicKey::BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, const char * secret,
		bool clientAuth)
		: BlindedPublicKey (std::move (identity), clientAuth,
			  secret ? std::string_view (secret) : std::string_view { })
	{
	}

	BlindedPublicKey::BlindedPublicKey (SigningKeyType sigType,
		std::span<const uint8_t> publicKey, bool clientAuth, std::string_view secret)
		: m_IsClientAuth (clientAuth)
	{
		// Key-only construction must enforce the same type, length and
		// curve-point rules as the IdentityEx path. Reject before
		// retaining secret bytes when the key cannot be blinded.
		if (sigType != i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
			&& sigType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
		{
			LogPrint (eLogError, "Blinding: Unsupported signature type ", (int)sigType);
			return;
		}
		if (!publicKey.data () || publicKey.size () != m_PublicKey.size ())
		{
			LogPrint (eLogError, "Blinding: Signing key of type ", (int)sigType,
				" has the wrong length");
			return;
		}
		if (!secret.empty ())
		{
			if (secret.size () > MAX_BLINDING_SECRET_LENGTH)
			{
				LogPrint (eLogError, "Blinding: Blinding secret is too long, length ",
					secret.size ());
				return;
			}
			m_Secret.assign (secret.data (), secret.size ());
			m_HasSecret = true;
			m_RequiresSecret = true;
		}
		m_SigType = sigType;
		m_BlindedSigType = i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		memcpy (m_PublicKey.data (), publicKey.data (), m_PublicKey.size ());
		m_IsValid = i2p::crypto::GetEd25519 ()->IsValidPublicKey (m_PublicKey.data ());
		if (!m_IsValid)
		{
			LogPrint (eLogError, "Blinding: signing key is not a valid Ed25519 point");
			m_PublicKey.fill (0);
			m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			m_BlindedSigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			ClearSecret ();
		}
	}

	BlindedPublicKey::~BlindedPublicKey ()
	{
		ClearSecret ();
	}

	void BlindedPublicKey::ClearSecret () noexcept
	{
		if (!m_Secret.empty ()) OPENSSL_cleanse (m_Secret.data (), m_Secret.size ());
		m_Secret.clear ();
		m_HasSecret = false;
	}

	BlindedPublicKey::BlindedPublicKey (const BlindedPublicKey & other)
		: m_PublicKey (other.m_PublicKey)
		, m_SigType (other.m_SigType)
		, m_BlindedSigType (other.m_BlindedSigType)
		, m_IsClientAuth (other.m_IsClientAuth)
		, m_IsValid (other.m_IsValid)
		, m_HasSecret (other.m_HasSecret)
		, m_RequiresSecret (other.m_RequiresSecret)
		, m_Secret (other.m_Secret)
	{
	}

	BlindedPublicKey & BlindedPublicKey::operator= (const BlindedPublicKey & other)
	{
		if (this == &other) return *this;
		ClearSecret ();
		m_PublicKey = other.m_PublicKey;
		m_SigType = other.m_SigType;
		m_BlindedSigType = other.m_BlindedSigType;
		m_IsClientAuth = other.m_IsClientAuth;
		m_IsValid = other.m_IsValid;
		m_HasSecret = other.m_HasSecret;
		m_RequiresSecret = other.m_RequiresSecret;
		m_Secret = other.m_Secret;
		return *this;
	}

	BlindedPublicKey::BlindedPublicKey (BlindedPublicKey && other) noexcept
	{
		*this = std::move (other);
	}

	BlindedPublicKey & BlindedPublicKey::operator= (BlindedPublicKey && other) noexcept
	{
		if (this == &other) return *this;
		ClearSecret ();
		m_PublicKey = other.m_PublicKey;
		m_SigType = other.m_SigType;
		m_BlindedSigType = other.m_BlindedSigType;
		m_IsClientAuth = other.m_IsClientAuth;
		m_IsValid = other.m_IsValid;
		m_HasSecret = other.m_HasSecret;
		m_RequiresSecret = other.m_RequiresSecret;
		m_Secret = std::move (other.m_Secret);
		other.ClearSecret ();
		return *this;
	}

	std::shared_ptr<BlindedPublicKey> BlindedPublicKey::WithSecret (std::string_view secret) const
	{
		if (!IsValid () || secret.empty () || secret.size () > MAX_BLINDING_SECRET_LENGTH) return nullptr;
		auto result = std::make_shared<BlindedPublicKey> (*this);
		result->ClearSecret ();
		result->m_Secret.assign (secret.data (), secret.size ());
		result->m_HasSecret = true;
		result->m_RequiresSecret = true;
		return result;
	}

	BlindedPublicKey::BlindedPublicKey (std::string_view b33) : BlindedPublicKey (b33, std::string_view { })
	{
	}

	BlindedPublicKey::BlindedPublicKey (std::string_view b33, std::string_view secret)
	{
		// Base32 addresses are case-insensitive; Java lowercases with
		// Locale.US before decoding. Fold ASCII only so the canonical
		// re-encoding check is independent of the process locale.
		std::string address (b33);
		for (char & ch : address)
			if (ch >= 'A' && ch <= 'Z') ch = static_cast<char> (ch - 'A' + 'a');
		// Decode with room for the largest b33 we accept and reject inputs
		// that decode to more than 40 bytes. The old fixed 40-byte
		// destination silently truncated overlong addresses.
		std::array<uint8_t, 64> addr { };
		size_t l = i2p::data::Base32ToByteStream (address, addr.data (), addr.size ());
		if (l < 32 || l > 40)
		{
			LogPrint (eLogError, "Blinding: Malformed b33 of length ", b33.size ());
			return;
		}
		// Base32 decoders may silently drop unused trailing bits. Require the
		// canonical encoding so a non-standard string cannot alias a
		// different b33 address.
		if (i2p::data::ByteStreamToBase32 (addr.data (), l) != address)
		{
			LogPrint (eLogError, "Blinding: Non-canonical b33 of length ", b33.size ());
			return;
		}
		uint32_t checksum = crc32 (0, addr.data () + 3, static_cast<uInt> (l - 3));
		// checksum is Little Endian
		addr[0] ^= checksum;
		addr[1] ^= (checksum >> 8);
		addr[2] ^= (checksum >> 16);
		uint8_t flags = addr[0];
		if (flags & 0xF8)
		{
			// Proposal 149 defines only bits 0, 1 and 2. Java rejects any
			// other bit as a corrupt or unsupported address, and two
			// different flag sets must not map to the same store key.
			LogPrint (eLogError, "Blinding: Unsupported b33 flags ", (int)flags);
			m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			m_PublicKey.fill (0);
			m_IsValid = false;
			return;
		}
		if (flags & B33_TWO_BYTES_SIGTYPE_FLAG)
		{
			// Java 2.14.0 (net.i2p.data.Destination's b33 decoder in
			// Blinding.java) rejects the two-byte signature-type form. Accepting
			// it would let one blinded destination have two encodings (and two
			// store keys) for the same key material, so fail closed.
			LogPrint (eLogError, "Blinding: Two-byte b33 signature types are not supported");
			m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			m_PublicKey.fill (0);
			m_IsValid = false;
			return;
		}
		if (flags & B33_PER_SECRET_FLAG)
		{
			// A secret-flag b33 must never resolve through the unsecreted
			// derivation. Treat missing or empty secret as invalid.
			m_RequiresSecret = true;
			if (secret.empty ())
			{
				LogPrint (eLogError, "Blinding: b33 requires a blinding secret, none was supplied");
				m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
				m_PublicKey.fill (0);
				m_IsValid = false;
				return;
			}
			if (secret.size () > MAX_BLINDING_SECRET_LENGTH)
			{
				LogPrint (eLogError, "Blinding: Blinding secret is too long, length ", secret.size ());
				m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
				m_PublicKey.fill (0);
				m_IsValid = false;
				return;
			}
			m_Secret.assign (secret.data (), secret.size ());
			m_HasSecret = true;
		}
		size_t offset = 1;
		// One-byte signature types, as emitted by ToB33() and Java.
		m_SigType = addr[offset];
		offset++;
		m_BlindedSigType = addr[offset];
		offset++;
		m_IsClientAuth = flags & B33_PER_CLIENT_AUTH_FLAG;

		// The b33 encoding of a 32-byte signing key is exactly the header
		// plus the key. Reject trailing bytes so two different strings cannot
		// denote the same blinded destination.
		std::unique_ptr<i2p::crypto::Verifier> blindedVerifier (i2p::data::IdentityEx::CreateVerifier (m_SigType));
		// Proposal 149 only defines EdDSA/RedDSA inputs and a RedDSA blinded
		// key. Accepting another signature or blinded type would hash the
		// wrong store key while still reporting a usable address.
		const bool blindable = m_SigType == i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
			|| m_SigType == i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		if (blindedVerifier && blindable && m_BlindedSigType == i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519
			&& offset + m_PublicKey.size () == l)
		{
			memcpy (m_PublicKey.data (), addr.data () + offset, m_PublicKey.size ());
			m_IsValid = i2p::crypto::GetEd25519 ()->IsValidPublicKey (m_PublicKey.data ());
			if (!m_IsValid)
			{
				LogPrint (eLogError, "Blinding: b33 key is not a valid Ed25519 point");
				ClearSecret ();
			}
		}
		else
		{
			if (!blindedVerifier)
				LogPrint (eLogError, "Blinding: Unknown signature type ", (int)m_SigType, " in b33");
			else if (!blindable || m_BlindedSigType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				LogPrint (eLogError, "Blinding: Unsupported b33 signature types ", (int)m_SigType, " -> ",
					(int)m_BlindedSigType);
			else
				LogPrint (eLogError, "Blinding: Unexpected b33 length for signature type ", (int)m_SigType);
			m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			m_PublicKey.fill (0);
			m_IsValid = false;
			ClearSecret ();
		}
	}

	bool BlindedPublicKey::IsValid () const
	{
		if (!m_IsValid || m_BlindedSigType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return false;
		switch (m_SigType)
		{
		case i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519:
		case i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519: return true;
		default: return false;
		}
	}

	std::string BlindedPublicKey::ToB33 () const
	{
		if (!m_IsValid || m_PublicKey.size () > 32) return ""; // assume 25519
		uint8_t addr[35];
		uint8_t flags = 0;
		if (m_RequiresSecret) flags |= B33_PER_SECRET_FLAG;
		if (m_IsClientAuth) flags |= B33_PER_CLIENT_AUTH_FLAG;
		addr[0] = flags; // flags
		addr[1] = static_cast<uint8_t> (m_SigType); // sig type
		addr[2] = static_cast<uint8_t> (m_BlindedSigType); // blinded sig type
		memcpy (addr + 3, m_PublicKey.data (), m_PublicKey.size ());
		uint32_t checksum = crc32 (0, addr + 3, static_cast<uInt> (m_PublicKey.size ()));
		// checksum is Little Endian
		addr[0] ^= checksum;
		addr[1] ^= (checksum >> 8);
		addr[2] ^= (checksum >> 16);
		return ByteStreamToBase32 (addr, m_PublicKey.size () + 3);
	}

	void BlindedPublicKey::GetCredential (uint8_t * credential) const
	{
		// A = destination's signing public key
		// stA = signature type of A, 2 bytes big endian
		uint16_t stA = htobe16 (GetSigType ());
		// stA1 = signature type of blinded A, 2 bytes big endian
		uint16_t stA1 = htobe16 (GetBlindedSigType ());
		// credential = H("credential", A || stA || stA1)
		H ("credential",
			{ { GetPublicKey (), GetPublicKeyLen () }, { (const uint8_t *)&stA, 2 }, { (const uint8_t *)&stA1, 2 } },
			credential);
	}

	void BlindedPublicKey::GetSubcredential (const uint8_t * blinded, size_t len, uint8_t * subcredential) const
	{
		uint8_t credential[32];
		GetCredential (credential);
		// subcredential = H("subcredential", credential || blindedPublicKey)
		H ("subcredential", { { credential, 32 }, { blinded, len } }, subcredential);
	}

	bool BlindedPublicKey::GenerateAlpha (const char * date, uint8_t * seed) const
	{
		if (!seed || !IsValid () || !IsValidBlindingDate (date))
		{
			if (seed) OPENSSL_cleanse (seed, 64);
			return false;
		}
		// A secret-requiring key must never fall back to the unsecreted
		// derivation; callers must fail the lookup instead.
		if (m_RequiresSecret && (!m_HasSecret || m_Secret.empty () || m_Secret.size () > MAX_BLINDING_SECRET_LENGTH))
		{
			OPENSSL_cleanse (seed, 64);
			return false;
		}
		uint16_t stA = htobe16 (GetSigType ()), stA1 = htobe16 (GetBlindedSigType ());
		uint8_t salt[32];
		// Java Blinding.generateAlpha(): data = ASCII(date) || UTF8(secret)
		// when a non-empty secret is present, otherwise just the date.
		uint8_t data[8 + MAX_BLINDING_SECRET_LENGTH] { };
		auto cleanseData = i2p::modern::ScopeExit ([&data] () { OPENSSL_cleanse (data, sizeof (data)); });
		memcpy (data, date, 8);
		size_t dataLen = 8;
		if (m_HasSecret && !m_Secret.empty ())
		{
			memcpy (data + dataLen, m_Secret.data (), m_Secret.size ());
			dataLen += m_Secret.size ();
		}
		// seed = HKDF(H("I2PGenerateAlpha", keydata), data,
		// "i2pblinding1", 64).
		H ("I2PGenerateAlpha",
			{ { GetPublicKey (), GetPublicKeyLen () }, { (const uint8_t *)&stA, 2 }, { (const uint8_t *)&stA1, 2 } },
			salt);
		if (!i2p::crypto::HKDF (salt, data, dataLen, "i2pblinding1", seed))
		{
			OPENSSL_cleanse (seed, 64);
			return false;
		}
		return true;
	}

	size_t BlindedPublicKey::GetBlindedKey (const char * date, uint8_t * blindedKey) const
	{
		if (!blindedKey) return 0;
		if (!IsValid () || !IsValidBlindingDate (date))
		{
			memset (blindedKey, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			return 0;
		}
		uint8_t seed[64] { };
		if (!GenerateAlpha (date, seed))
		{
			memset (blindedKey, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			return 0;
		}

		size_t publicKeyLength = 0;
		switch (m_SigType)
		{
		case i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519:
		case i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
			if (i2p::crypto::GetEd25519 ()->BlindPublicKey (GetPublicKey (), seed, blindedKey))
				publicKeyLength = i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH;
			else
			{
				// Off-curve key or provider failure: never derive a store key
				// from a zeroed blinded point.
				memset (blindedKey, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
				LogPrint (eLogError, "Blinding: Can't blind the public key of type ", (int)m_SigType);
			}
			break;
		default:
			memset (blindedKey, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			LogPrint (eLogError, "Blinding: Can't blind signature type ", (int)m_SigType);
			break;
		}
		OPENSSL_cleanse (seed, sizeof (seed));
		return publicKeyLength;
	}

	size_t BlindedPublicKey::BlindPrivateKey (
		const uint8_t * priv, const char * date, uint8_t * blindedPriv, uint8_t * blindedPub) const
	{
		if (!blindedPriv || !blindedPub) return 0;
		if (!priv || !IsValid () || !IsValidBlindingDate (date))
		{
			OPENSSL_cleanse (blindedPriv, i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH);
			memset (blindedPub, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			return 0;
		}
		uint8_t seed[64] { };
		if (!GenerateAlpha (date, seed))
		{
			OPENSSL_cleanse (blindedPriv, i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH);
			memset (blindedPub, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			return 0;
		}
		size_t publicKeyLength = 0;
		switch (m_SigType)
		{
		case i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519:
			if (i2p::crypto::GetEd25519 ()->BlindPrivateKey (priv, seed, blindedPriv, blindedPub))
				publicKeyLength = i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH;
			break;
		case i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519:
		{
			uint8_t exp[64];
			if (i2p::crypto::Ed25519::ExpandPrivateKey (priv, exp)
				&& i2p::crypto::GetEd25519 ()->BlindPrivateKey (exp, seed, blindedPriv, blindedPub))
				publicKeyLength = i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH;
			OPENSSL_cleanse (exp, sizeof (exp));
			break;
		}
		default: LogPrint (eLogError, "Blinding: Can't blind signature type ", (int)m_SigType);
		}
		if (!publicKeyLength)
		{
			OPENSSL_cleanse (blindedPriv, i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH);
			memset (blindedPub, 0, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
			LogPrint (eLogError, "Blinding: Can't blind the private key of type ", (int)m_SigType);
		}
		OPENSSL_cleanse (seed, sizeof (seed));
		return publicKeyLength;
	}

	void BlindedPublicKey::H (
		const std::string & p, const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * hash) const
	{
		EVP_MD_CTX * ctx = EVP_MD_CTX_new ();
		if (!ctx)
		{
			memset (hash, 0, 32);
			return;
		}

		bool ok = EVP_DigestInit_ex (ctx, EVP_sha256 (), NULL) == 1;
		if (ok) ok = EVP_DigestUpdate (ctx, p.c_str (), p.length ()) == 1;
		if (ok)
			for (const auto & it : bufs)
				if (EVP_DigestUpdate (ctx, it.first, it.second) != 1)
				{
					ok = false;
					break;
				}
		if (ok) ok = EVP_DigestFinal_ex (ctx, (uint8_t *)hash, nullptr) == 1;
		if (!ok) memset (hash, 0, 32);
		EVP_MD_CTX_free (ctx);
	}

	i2p::data::IdentHash BlindedPublicKey::GetStoreHash (const char * date) const
	{
		i2p::data::IdentHash hash { };
		if (!IsValid ()) return hash;
		// 32-byte RedDSA output; zero-initialized on failure.
		uint8_t blinded[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH] { };
		size_t publicKeyLength = 0;
		if (date)
			publicKeyLength = GetBlindedKey (date, blinded);
		else
		{
			char currentDate[9] { };
			i2p::util::GetCurrentDate (currentDate);
			publicKeyLength = GetBlindedKey (currentDate, blinded);
		}
		if (publicKeyLength)
		{
			auto stA1 = htobe16 (m_BlindedSigType);
			EVP_MD_CTX * ctx = EVP_MD_CTX_new ();
			if (!ctx) return hash;
			bool ok = EVP_DigestInit_ex (ctx, EVP_sha256 (), NULL) == 1
				&& EVP_DigestUpdate (ctx, (const uint8_t *)&stA1, 2) == 1
				&& EVP_DigestUpdate (ctx, blinded, publicKeyLength) == 1
				&& EVP_DigestFinal_ex (ctx, (uint8_t *)hash, nullptr) == 1;
			if (!ok) hash.Fill (0);
			EVP_MD_CTX_free (ctx);
		}
		else
			LogPrint (eLogError, "Blinding: Blinded key type ", (int)m_BlindedSigType, " is not supported");
		return hash;
	}

}
}

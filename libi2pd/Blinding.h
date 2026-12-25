/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Blinding.
 *
 * Computes blinded public keys, subcredentials and store hashes for
 * encrypted LeaseSet2 destinations, including per-client authorization.
 * Keys can derive from an identity or a b33 address, and validity
 * requires a blindable signing type.
 *
 */

#ifndef BLINDING_H__
#define BLINDING_H__

#include <inttypes.h>
#include <string>
#include <string_view>
#include <array>
#include <memory>
#include <span>
#include <vector>
#include "Crypto.h"
#include "Identity.h"

namespace i2p
{
namespace data
{
	/// Maximum blinding secret length in bytes. Matches the one-byte string
	/// length of BlindingInfoMessage and the i2cp.leaseSetSecret limit.
	inline constexpr size_t MAX_BLINDING_SECRET_LENGTH = 255;

	/// Blinded (RedDSA) view of an Ed25519/RedDSA destination, or the
	/// parsed form of a b33 address. Invalid input is reported through
	/// IsValid() false rather than an exception: unsupported type,
	/// invalid point, two-byte signature type or a required secret that
	/// was not supplied. Input b33 text is normalized to lowercase first.
	/// A non-empty secret is UTF-8 text appended to the eight-byte date
	/// before HKDF, matching Blinding.generateAlpha().
	class BlindedPublicKey // for encrypted LS2
	{
	public:
		/// Construct from an identity. A non-empty @a secret sets the b33
		/// secret-required flag and changes daily alpha derivation; empty
		/// leaves the historical unsecreted behaviour.
		BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, bool clientAuth = false,
			std::string_view secret = {});
		/// Convenience overload for a secret without client auth.
		BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, std::string_view secret,
			bool clientAuth = false);
		/// Convenience overload so a string literal secret is not treated as
		/// the boolean clientAuth argument.
		BlindedPublicKey (std::shared_ptr<const IdentityEx> identity, const char * secret,
			bool clientAuth = false);
		/// Construct from a raw unblinded signing public key without a
		/// full IdentityEx destination. Only 32-byte EdDSA/RedDSA keys
		/// that are valid Ed25519 points are accepted; unsupported
		/// types, wrong lengths, off-curve keys and oversized secrets
		/// leave IsValid() false. The blinded signature type is always
		/// RedDSA, and a non-empty secret follows the same alpha rule
		/// and bounds as the identity constructor. Secret bytes are
		/// wiped on replacement and destruction, never logged.
		BlindedPublicKey (SigningKeyType sigType, std::span<const uint8_t> publicKey,
			bool clientAuth = false, std::string_view secret = {});
		/// Parse a b33 address without an explicit secret. A b33 carrying
		/// FLAG_SECRET fails closed as invalid.
		BlindedPublicKey (std::string_view b33); // from b33 without .b32.i2p
		/// Parse a b33 address with @a secret for a FLAG_SECRET b33. The
		/// secret must be non-empty; a secret supplied for a non-secret b33
		/// is ignored so the canonical derivation matches the address.
		BlindedPublicKey (std::string_view b33, std::string_view secret);
		BlindedPublicKey (const BlindedPublicKey & other);
		BlindedPublicKey & operator= (const BlindedPublicKey & other);
		BlindedPublicKey (BlindedPublicKey && other) noexcept;
		BlindedPublicKey & operator= (BlindedPublicKey && other) noexcept;
		~BlindedPublicKey ();

		/// Copy a valid key and bind @a secret as its blinding secret.
		/// Returns null for an invalid key, empty secret or oversized input.
		std::shared_ptr<BlindedPublicKey> WithSecret (std::string_view secret) const;
		/// Re-encode the canonical lowercase b33 string, or empty for an
		/// invalid key.
		std::string ToB33 () const;

		const uint8_t * GetPublicKey () const { return m_PublicKey.data (); };
		size_t GetPublicKeyLen () const { return m_PublicKey.size (); };
		SigningKeyType GetSigType () const { return m_SigType; };
		SigningKeyType GetBlindedSigType () const { return m_BlindedSigType; };
		bool IsValid () const; // signature type must be blindable
		bool RequiresClientAuth () const { return m_IsClientAuth; }
		/// True when this key carries usable secret bytes for alpha.
		bool HasSecret () const { return m_HasSecret; }
		/// True when the b33 FLAG_SECRET or a supplied secret requires
		/// secret-based derivation; never derive such a key without it.
		bool RequiresSecret () const { return m_RequiresSecret; }

		/// Derive the 32-byte subcredential from this key and a borrowed
		/// blinded key, usually GetPublicKey()/GetPublicKeyLen().
		void GetSubcredential (const uint8_t * blinded, size_t len, uint8_t * subcredential) const;
		/// Derive the blinded public key for @a date. `date` must be eight
		/// ASCII digits "YYYYMMDD" in UTC; @a blindedKey receives 32 bytes.
		/// @return 32 on success, or 0 for a null/malformed date or an
		///         invalid/unblindable key. The output is zeroed on failure.
		size_t GetBlindedKey (
			const char * date, uint8_t * blindedKey) const;
		/// Blind a private key and derive its matching public key for
		/// @a date. `priv` is a 32-byte RedDSA scalar or Ed25519 seed
		/// (expanded internally). Both outputs are 32 bytes and cleared
		/// after argument checks on validation, malformed date or provider
		/// failure.
		/// @return 32 on success, zero otherwise.
		size_t BlindPrivateKey (const uint8_t * priv, const char * date, uint8_t * blindedPriv,
			uint8_t * blindedPub) const;
		/// Store hash = SHA256(be16(blindedSigType) || blindedKey).
		/// A null date selects the current UTC day. Returns the all-zero
		/// hash when the key is invalid or derivation fails.
		i2p::data::IdentHash GetStoreHash (
			const char * date = nullptr) const;

	private:
		void GetCredential (uint8_t * credential) const; // 32 bytes
		bool GenerateAlpha (const char * date, uint8_t * seed) const; // 64 bytes, date is 8 chars "YYYYMMDD"
		void H (
			const std::string & p, const std::vector<std::pair<const uint8_t *, size_t>> & bufs, uint8_t * hash) const;
		void ClearSecret () noexcept;

	private:
		std::array<uint8_t, i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH> m_PublicKey { };
		i2p::data::SigningKeyType m_SigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
		i2p::data::SigningKeyType m_BlindedSigType = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
		bool m_IsClientAuth = false;
		bool m_IsValid = false;
		bool m_HasSecret = false;
		bool m_RequiresSecret = false;
		std::string m_Secret; // wiped on replacement and destruction; never logged
	};
}
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Crypto.
 *
 * Declares the OpenSSL-backed primitives used across the router:
 * X25519, ElGamal and ECIES key agreement, AES tunnel layers,
 * ChaCha20-Poly1305, HKDF and Noise symmetric states. Feature macros
 * adapt the interface to the detected OpenSSL or LibreSSL version.
 *
 */

#ifndef CRYPTO_H__
#define CRYPTO_H__

#include <inttypes.h>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/dh.h>
#include <openssl/aes.h>
#include <openssl/dsa.h>
#include <openssl/ecdsa.h>
#include <openssl/rsa.h>
#include <openssl/sha.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <ctime>
#include <openssl/rand.h>
#include <openssl/opensslv.h>

#include "Base.h"
#include "Random.h"
#include "Tag.h"

// Feature macros come from compile-time capability probes in CMake, not
// from a guess that every non-LibreSSL build provides the same
// algorithm set.
#ifndef I2PD_HAVE_TLS_METHOD
#define I2PD_HAVE_TLS_METHOD 0
#endif
#ifndef I2PD_HAVE_ASN1_STRING_GET0_DATA
#define I2PD_HAVE_ASN1_STRING_GET0_DATA 0
#endif
#ifndef I2PD_HAVE_EVP_PKEY_IS_A
#define I2PD_HAVE_EVP_PKEY_IS_A 0
#endif
#ifndef I2PD_HAVE_EVP_PKEY_GROUP_NAME
#define I2PD_HAVE_EVP_PKEY_GROUP_NAME 0
#endif
#ifndef I2PD_HAVE_EVP_PKEY_BN_PARAM
#define I2PD_HAVE_EVP_PKEY_BN_PARAM 0
#endif
#ifndef I2PD_HAVE_EVP_MD_FETCH
#define I2PD_HAVE_EVP_MD_FETCH 0
#endif
#ifndef I2PD_HAVE_EVP_CIPHER_FETCH
#define I2PD_HAVE_EVP_CIPHER_FETCH 0
#endif
#ifndef I2PD_HAVE_EVP_KDF_FETCH
#define I2PD_HAVE_EVP_KDF_FETCH 0
#endif
#ifndef I2PD_HAVE_EVP_PKEY_SIPHASH
#define I2PD_HAVE_EVP_PKEY_SIPHASH 0
#endif
#ifndef I2PD_HAVE_EVP_EC_GEN
#define I2PD_HAVE_EVP_EC_GEN 0
#endif
#ifndef I2PD_HAVE_SSL_SET1_DNSNAME
#define I2PD_HAVE_SSL_SET1_DNSNAME 0
#endif
#ifndef I2PD_HAVE_SSL_SET1_HOST
#define I2PD_HAVE_SSL_SET1_HOST 0
#endif
#ifndef I2PD_HAVE_OPENSSL_MLKEM_H
#define I2PD_HAVE_OPENSSL_MLKEM_H 0
#endif
#ifndef LIBRESSL_VERSION_NUMBER
#define OPENSSL_SIPHASH I2PD_HAVE_EVP_PKEY_SIPHASH
#else
#define OPENSSL_SIPHASH 0
#endif
#if (!defined(LIBRESSL_VERSION_NUMBER) && OPENSSL_VERSION_NUMBER >= 0x030500000)                                       \
	|| ((defined(LIBRESSL_VERSION_NUMBER) && (LIBRESSL_VERSION_NUMBER >= 0x4030000fL)                                  \
		&& I2PD_HAVE_OPENSSL_MLKEM_H)) // 3.5.0 openssl, 4.3.0 libressl with mlkem.h
#define OPENSSL_PQ 1
#endif
#ifndef OPENSSL_PQ
#define OPENSSL_PQ 0
#endif

namespace i2p
{
namespace crypto
{
	bool bn2buf (const BIGNUM * bn, uint8_t * buf, size_t len);

	/// Check a borrowed certificate or CRL validity window at one
	/// wall-clock instant. Preserve the X.509 second-resolution UTC
	/// encoding and inclusive start, exclusive end boundaries. Missing
	/// fields, malformed dates and clock failures deny authorization.
	inline bool X509TimeWindow (
		const ASN1_TIME * begin, const ASN1_TIME * end, std::time_t now = std::time (nullptr)) noexcept
	{
		auto valid = [] (const ASN1_TIME * value)
		{
			if (!value) return false;
			const int type = ASN1_STRING_type (value);
			if (type != V_ASN1_UTCTIME && type != V_ASN1_GENERALIZEDTIME) return false;
			const int length = type == V_ASN1_UTCTIME ? 13 : 15;
			const auto * bytes = ASN1_STRING_get0_data (value);
#if !defined(LIBRESSL_VERSION_NUMBER) && OPENSSL_VERSION_NUMBER >= 0x40100000L
			if (ASN1_STRING_get_length (value) != static_cast<size_t> (length)) return false;
#else
			if (ASN1_STRING_length (value) != length) return false;
#endif
			if (!bytes || bytes[length - 1] != 'Z') return false;
			for (int i = 0; i < length - 1; ++i)
				if (bytes[i] < '0' || bytes[i] > '9') return false;
			return true;
		};
		if (now == std::time_t (-1) || !valid (begin) || !valid (end)) return false;
		// The ASN.1 comparison returns -2 on failure.
		const int start = ASN1_TIME_cmp_time_t (begin, now);
		return (start == -1 || start == 0) && ASN1_TIME_cmp_time_t (end, now) == 1;
	}

	/*
	 * Copy one attribute from a read-only X.509 name as UTF-8 into a
	 * bounded buffer.
	 *
	 * OpenSSL 4 deprecates `X509_NAME_get_text_by_NID`; this uses the
	 * stable index/entry/ASN1 accessors instead. @return the copied byte
	 * count, or -1 when the attribute is absent or the ASN.1 value cannot
	 * be converted.
	 * @pre @a out is non-null and @a size is positive; output is always
	 * NUL-terminated on success.
	 */
	inline int GetX509NameTextByNID (const X509_NAME * name, int nid, char * out, int size)
	{
		if (!name || !out || size <= 0) return -1;
		const int index = X509_NAME_get_index_by_NID (name, nid, -1);
		if (index < 0) return -1;
		const X509_NAME_ENTRY * entry = X509_NAME_get_entry (name, index);
		if (!entry) return -1;
		const ASN1_STRING * data = X509_NAME_ENTRY_get_data (entry);
		if (!data) return -1;
		unsigned char * utf8 = nullptr;
		const int length = ASN1_STRING_to_UTF8 (&utf8, data);
		if (length <= 0 || !utf8)
		{
			if (utf8) OPENSSL_free (utf8);
			return -1;
		}
		const int copied = length < size - 1 ? length : size - 1;
		std::memcpy (out, utf8, static_cast<size_t> (copied));
		out[copied] = '\0';
		OPENSSL_free (utf8);
		return copied;
	}

	// DSA
#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
	EVP_PKEY * CreateDSA (BIGNUM * pubKey = nullptr, BIGNUM * privKey = nullptr);
#else
	DSA * CreateDSA ();
#endif

	// RSA
	/// Borrow the process-lifetime RSA public exponent (65537).
	const BIGNUM * GetRSAE ();

	/// Own a key and its agreement context. Keep generation,
	/// import, moves and destruction exclusive. Moving leaves
	/// an empty holder that can generate or import another key.
	class X25519Keys
	{
	public:
		X25519Keys ();
		// A non-null pub is not trusted: it is compared with the public key
		// derived from priv and the object is left unusable on any mismatch
		// or when priv is not usable key material (null or all-zero).
		X25519Keys (const uint8_t * priv, const uint8_t * pub);
		X25519Keys (const X25519Keys &) = delete;
		X25519Keys & operator= (const X25519Keys &) = delete;
		X25519Keys (X25519Keys && other) noexcept;
		X25519Keys & operator= (X25519Keys && other) noexcept;
		~X25519Keys ();

		// Returns false when the provider cannot generate a key. On failure
		// no private key is held and the public key is an all-zero value, so
		// the caller must abort instead of publishing the key material.
		bool GenerateKeys ();
		bool HasPrivateKey () const { return m_Pkey != nullptr; };
		/// @return The 32-byte public key derived from the private key, or
		///         an all-zero value when no usable private key is held. The
		///         pointer refers to internal storage owned by this object.
		const uint8_t * GetPublicKey () const { return m_PublicKey; };
		/// Export a nonzero scalar into a caller-owned 32-byte buffer.
		/// Failure clears the supplied buffer. A null buffer fails.
		[[nodiscard]] bool GetPrivateKey (uint8_t * priv) const;
		/// Load an existing 32-byte private scalar.
		/// @param priv Private scalar, or null for an empty holder. An
		///        all-zero scalar is rejected because X25519 clamps it to a
		///        fixed publicly known value.
		/// @param calculatePublic Retained for source compatibility only; the
		///        public key is always derived, so a false value can never
		///        leave the buffer uninitialised.
		void SetPrivateKey (const uint8_t * priv, bool calculatePublic = false);
		/// Derive a 32-byte shared secret from a 32-byte peer
		/// public key. Serialize calls using this stored context.
		/// @return False for an unusable local key, invalid peer or
		///         all-zero result. A non-null output is zeroed on failure;
		///         never use that output as a handshake key.
		bool Agree (const uint8_t * pub, uint8_t * shared);
		/// Same input and failure contract as Agree(). Concurrent
		/// callers can use independent contexts while holding one
		/// immutable key generation and separate output buffers.
		[[nodiscard]] bool AgreeWithFreshContext (const uint8_t * pub, uint8_t * shared) const;

		bool IsElligatorIneligible () const { return m_IsElligatorIneligible; }
		void SetElligatorIneligible () { m_IsElligatorIneligible = true; }

	private:
		void Reset ();
		bool BindAgreementKey ();

		uint8_t m_PublicKey[32] { };
		EVP_PKEY_CTX * m_Ctx = nullptr;
		EVP_PKEY * m_Pkey = nullptr;
		bool m_IsElligatorIneligible = false; // true if definitely ineligible
	};

	// ElGamal
	/// Encrypt 222 bytes into the fixed 514-byte envelope. Null
	/// arguments fail without touching the output; later failures
	/// clear it. Invalid/trivial public keys are rejected.
	bool ElGamalEncrypt (const uint8_t * key, const uint8_t * data, uint8_t * encrypted);
	/**
	 * Decrypt a 514-byte envelope using a 256-byte private key.
	 * @param key Private key, borrowed for this call.
	 * @param encrypted Envelope, borrowed for this call.
	 * @param data Writable 222-byte output; cleared on failure.
	 * @return True only after arithmetic and integrity checks succeed.
	 * All input reads precede output publication or failure clearing;
	 * output may overlap an input if its writable extent is sufficient.
	 * A null output is rejected without access.
	 */
	bool ElGamalDecrypt (const uint8_t * key, const uint8_t * encrypted, uint8_t * data);
	/// Generate a pair in two separate 256-byte buffers. On a
	/// missing argument or provider failure, clear each supplied field.
	void GenerateElGamalKeyPair (uint8_t * priv, uint8_t * pub);
	/// Check a borrowed destination key pair using the same public
	/// derivation as generation. Invalid fields and provider errors
	/// fail without modifying the record or consuming randomness.
	[[nodiscard]] bool MatchesElGamalKeyPair (
		std::span<const uint8_t, 256> priv, std::span<const uint8_t, 256> pub);

	// ECIES
	bool ECIESEncrypt (const EC_GROUP * curve, const EC_POINT * key, const uint8_t * data,
		uint8_t * encrypted); // 222 bytes data, 514 bytes encrypted; false on failure
	/**
	 * Decrypt a 514-byte ECIES envelope into a writable 222-byte output.
	 * @return True only after key derivation, decryption and integrity
	 * checks succeed. Failure leaves output unchanged.
	 * Inputs are borrowed; output may overlap the envelope because
	 * plaintext publication follows the complete integrity check.
	 */
	bool ECIESDecrypt (const EC_GROUP * curve, const BIGNUM * key, const uint8_t * encrypted, uint8_t * data);
	/// Generate an ECIES key pair on @a curve. On success the caller
	/// owns @a priv and @a pub (release with `BN_clear_free` and
	/// `EC_POINT_clear_free`); on failure both are set to null.
	void GenerateECIESKeyPair (const EC_GROUP * curve, BIGNUM *& priv, EC_POINT *& pub);

	// AES
	typedef i2p::data::Tag<32> AESKey;

	/// AES-256-ECB on one 16-byte block. Each object owns a stateful
	/// provider context and must not be shared between threads. The
	/// `Checked` method returns false and wipes the block on failure;
	/// the void wrapper discards the result.
	class ECBEncryption
	{
	public:
		ECBEncryption ();
		ECBEncryption (const ECBEncryption &) = delete;
		ECBEncryption & operator= (const ECBEncryption &) = delete;
		~ECBEncryption ();

		void SetKey (const uint8_t * key) { m_Key = key; };
		void Encrypt (const uint8_t * in, uint8_t * out);
		bool EncryptChecked (const uint8_t * in, uint8_t * out);

	private:
		AESKey m_Key;
		EVP_CIPHER_CTX * m_Ctx;
	};

	/// Decryption counterpart of ECBEncryption with the same context
	/// and failure-wiping contract.
	class ECBDecryption
	{
	public:
		ECBDecryption ();
		ECBDecryption (const ECBDecryption &) = delete;
		ECBDecryption & operator= (const ECBDecryption &) = delete;
		/// Relocate a tunnel hop. The source loses its key and context.
		ECBDecryption (ECBDecryption && other) noexcept;
		~ECBDecryption ();

		void SetKey (const uint8_t * key) { m_Key = key; };
		void Decrypt (const uint8_t * in, uint8_t * out);
		bool DecryptChecked (const uint8_t * in, uint8_t * out);

	private:
		AESKey m_Key { };
		EVP_CIPHER_CTX * m_Ctx;
	};

	/// AES-256-CBC without padding. `len` must be a multiple of 16;
	/// with a valid context and IV, zero length succeeds without
	/// touching the buffers. The `Checked` method returns false and
	/// wipes a valid-length output on failure; the void wrapper discards
	/// the result. Not thread-safe.
	class CBCEncryption
	{
	public:
		CBCEncryption ();
		CBCEncryption (const CBCEncryption &) = delete;
		CBCEncryption & operator= (const CBCEncryption &) = delete;
		~CBCEncryption ();

		void SetKey (const uint8_t * key) { m_Key = key; }; // 32 bytes
		void Encrypt (const uint8_t * in, size_t len, const uint8_t * iv, uint8_t * out);
		bool EncryptChecked (const uint8_t * in, size_t len, const uint8_t * iv, uint8_t * out);

	private:
		AESKey m_Key;
		EVP_CIPHER_CTX * m_Ctx;
	};

	/// Decryption counterpart of CBCEncryption with the same length
	/// and failure-wiping contract.
	class CBCDecryption
	{
	public:
		CBCDecryption ();
		CBCDecryption (const CBCDecryption &) = delete;
		CBCDecryption & operator= (const CBCDecryption &) = delete;
		/// Relocate a tunnel hop. The source loses its key and context.
		CBCDecryption (CBCDecryption && other) noexcept;
		~CBCDecryption ();

		void SetKey (const uint8_t * key) { m_Key = key; }; // 32 bytes
		void Decrypt (const uint8_t * in, size_t len, const uint8_t * iv, uint8_t * out);
		bool DecryptChecked (const uint8_t * in, size_t len, const uint8_t * iv, uint8_t * out);

	private:
		AESKey m_Key { };
		EVP_CIPHER_CTX * m_Ctx;
	};

	/// I2P tunnel-cell layer with the IV encrypted twice: one
	/// 1024-byte cell in and out. The void Encrypt call wipes the
	/// whole output cell on provider failure so a caller cannot forward
	/// a partial layer. Uses one provider context per object; not
	/// thread-safe.
	class TunnelEncryption // with double IV encryption
	{
	public:
		void SetKeys (const AESKey & layerKey, const AESKey & ivKey)
		{
			m_LayerEncryption.SetKey (layerKey);
			m_IVEncryption.SetKey (ivKey);
		}

		void Encrypt (const uint8_t * in, uint8_t * out); // 1024 bytes (16 IV + 1008 data)

	private:
		ECBEncryption m_IVEncryption;
		CBCEncryption m_LayerEncryption;
	};

	/// Moving a tunnel hop transfers both decryption contexts.
	/// Decrypt wipes the output cell on failure, including when
	/// called on the moved-from object.
	class TunnelDecryption // with double IV encryption
	{
	public:
		void SetKeys (const AESKey & layerKey, const AESKey & ivKey)
		{
			m_LayerDecryption.SetKey (layerKey);
			m_IVDecryption.SetKey (ivKey);
		}

		void Decrypt (const uint8_t * in, uint8_t * out); // 1024 bytes (16 IV + 1008 data)

	private:
		ECBDecryption m_IVDecryption;
		CBCDecryption m_LayerDecryption;
	};

	// AEAD/ChaCha20/Poly1305

	/// ChaCha20-Poly1305 convenience wrappers that keep one provider
	/// context per thread instead of one per object.
	///
	/// An OpenSSL/LibreSSL cipher context is stateful: key, nonce, AAD and
	/// tag belong to the context, not to the call. A wrapper object that
	/// owned a single context would therefore corrupt any frame sent
	/// concurrently through the same object with a different key. That is
	/// a real configuration: a destination keeps one encryptor and one
	/// decryptor for all of its ratchet sessions, while streaming,
	/// datagram, torrent and I2CP threads can wrap messages to different
	/// peers at the same time. Keeping the context in thread-local storage
	/// makes these objects stateless and safe to share; every call
	/// re-initializes the context, so two calls on one thread never
	/// interleave. A per-connection user (NTCP2, SSU2) is unaffected.
	class AEADChaCha20Poly1305Encryptor
	{
	public:
		bool Encrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen, const uint8_t * key,
			const uint8_t * nonce, uint8_t * buf, size_t len); // msgLen is len without tag

		/// Encrypt borrowed fragments in place with no AAD. Each
		/// length must fit an int. On failure discard the frame.
		/// Wipe the 16-byte tag and every non-null fragment whose
		/// length is representable, including unprocessed fragments.
		bool Encrypt (const std::vector<std::pair<uint8_t *, size_t>> & bufs, const uint8_t * key,
			const uint8_t * nonce, uint8_t * mac);
	};

	/// Decryption counterpart of AEADChaCha20Poly1305Encryptor with the
	/// same per-thread context contract.
	class AEADChaCha20Poly1305Decryptor
	{
	public:
		bool Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen, const uint8_t * key,
			const uint8_t * nonce, uint8_t * buf, size_t len); // msgLen is len without tag
	};

	/// ChaCha20-Poly1305 with a 32-byte key and 12-byte nonce.
	/// @param msg Plaintext (encrypt) or ciphertext followed by its tag
	///            (decrypt).
	/// @param msgLen Plaintext/ciphertext length excluding the 16-byte
	///               tag.
	/// @param ad Additional authenticated data; may be null when adLen is 0.
	/// @param adLen Number of bytes in @a ad.
	/// @param key 32-byte key.
	/// @param nonce 12-byte nonce; it must never repeat under one key.
	/// @param buf Output buffer, distinct from @a msg.
	/// @param len Capacity of buf: at least msgLen + 16 for
	///            encryption and at least msgLen for decryption. For
	///            decryption msg must also contain the tag immediately
	///            after its msgLen ciphertext bytes.
	/// @param encrypt Selects encryption when true and tag-verified
	///                decryption when false.
	/// @return True only when encryption or tag-verified decryption
	///         succeeds.
	/// @warning Discard output on false, including argument-validation
	///          failures.
	bool AEADChaCha20Poly1305 (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
		const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len,
		bool encrypt); // msgLen is len without tag

	// ChaCha20
	/// Transform msgLen bytes with ChaCha20 starting at block
	/// counter 1 and the 12-byte nonce. Reject lengths above
	/// INT_MAX without accessing either buffer. Other failures
	/// wipe a non-null output. The caller must discard failed
	/// output and check the length before calling this void API.
	void ChaCha20 (const uint8_t * msg, size_t msgLen, const uint8_t * key, const uint8_t * nonce, uint8_t * out);

	/// Reusable ChaCha20 context with the same failure-wiping contract
	/// as the free function. Do not use one instance concurrently.
	class ChaCha20Context final
	{
	public:
		ChaCha20Context ();
		ChaCha20Context (const ChaCha20Context &) = delete;
		ChaCha20Context & operator= (const ChaCha20Context &) = delete;
		~ChaCha20Context ();
		void operator() (const uint8_t * msg, size_t msgLen, const uint8_t * key, const uint8_t * nonce, uint8_t * out);

	private:
		EVP_CIPHER_CTX * m_Ctx;
	};

	// HKDF

	/// RFC 5869 HKDF-SHA256 over a 32-byte salt.
	/// @param salt 32-byte salt.
	/// @param key Borrowed input, required when keyLen is nonzero.
	/// @param keyLen Must fit an int. A zero length selects the
	///               expand-only form with HMAC-SHA256(salt, empty)
	///               as the PRK.
	/// @param info Non-secret protocol context string. Its length
	///             must fit an int and the provider's limit.
	/// @param out Destination holding at least outLen bytes.
	/// @param outLen Requested length, bounded by RFC 5869's 255 * 32
	///               bytes.
	/// @return True only if the provider derived the complete output.
	/// On failure an output within the supported length is cleansed.
	bool HKDF (const uint8_t * salt, const uint8_t * key, size_t keyLen, std::string_view info, uint8_t * out,
		size_t outLen = 64);

	/// Reuse on one thread. The provider context has one owner.
	/// Borrow this helper by reference for successive requests.
	class HKDFContext final
	{
	public:
		HKDFContext ();
		HKDFContext (const HKDFContext &) = delete;
		HKDFContext & operator= (const HKDFContext &) = delete;
		~HKDFContext ();

		/// Derive with the same contract as the free HKDF() function.
		bool operator() (const uint8_t * salt, const uint8_t * key, size_t keyLen, std::string_view info, uint8_t * out,
			size_t outLen = 64);

	private:
#if I2PD_HAVE_EVP_KDF_FETCH
		EVP_KDF_CTX * m_KdfCtx;
#endif
	};

	// Noise

	/// Mutable Noise transcript and chain state used during I2P
	/// handshakes. The caller owns the protocol transition order and must
	/// abort a handshake when Encrypt or Decrypt fails. The chain-key
	/// storage is wiped on destruction.
	struct NoiseSymmetricState
	{
		uint8_t m_H[32] /*h*/ { }, m_CK[64] /*[ck, k]*/ { };
		uint64_t m_N = 0;

		~NoiseSymmetricState () { OPENSSL_cleanse (m_CK, sizeof (m_CK)); }

		void Init (const uint8_t * ck, const uint8_t * hh, const uint8_t * pub);

		void MixHash (const uint8_t * buf, size_t len);
		void MixHash (const std::vector<std::pair<uint8_t *, size_t>> & bufs);
		/// Mix and reset the nonce only after a successful derivation.
		[[nodiscard]] bool MixKey (const uint8_t * sharedSecret);

		/// Encrypt len bytes into out (capacity len + 16) with the
		/// ChaCha20-Poly1305 tag appended; advance the nonce counter
		/// only on success.
		bool Encrypt (const uint8_t * in, uint8_t * out, size_t len);
		/// Authenticate and decrypt len ciphertext bytes followed by
		/// the 16-byte tag at in[len]; out receives len plaintext bytes
		/// and must not be used when this returns false. The counter
		/// advances only on success.
		bool Decrypt (const uint8_t * in, uint8_t * out, size_t len);
	};

	void InitNoiseNState (NoiseSymmetricState & state, const uint8_t * pub); // Noise_N (tunnels, router)
	void InitNoiseXKState (NoiseSymmetricState & state, const uint8_t * pub); // Noise_XK (NTCP2)
	void InitNoiseXKState1 (NoiseSymmetricState & state, const uint8_t * pub); // Noise_XK (SSU2)
	void InitNoiseIKState (NoiseSymmetricState & state, const uint8_t * pub); // Noise_IK (ratchets)

	/// The startup snapshot records digest and cipher availability,
	/// HKDF derivation, SipHash support and key operations. SHA-1
	/// and SHA-512 are informational. InitCrypto() requires all
	/// other fields when the corresponding provider path is built.
	struct CryptoCapabilities
	{
		bool sha1;
		bool sha256;
		bool sha512;
		bool aes256Cbc;
		bool aes256Ecb;
		bool chacha20;
		bool chacha20Poly1305;
		// Both nonempty and empty input keying material must work.
		bool hkdf;
		bool sipHash;
		// Ed25519 is required by destination signing and SU3 verification.
		// The probe performs a raw key-generation/sign/verify round trip and
		// rejects a modified signature, not only a provider name lookup.
		bool ed25519;
		// NTCP2, SSU2 and the ratchet require generation, raw
		// export and import, and agreement in both directions.
		bool x25519;
	};

	/// Borrow the process-wide snapshot taken on the first call.
	/// Configure the provider before startup and keep it stable.
	const CryptoCapabilities & GetCryptoCapabilities ();

	/// Initialize on the startup thread before starting services.
	/// Return false if a required provider operation is missing.
	/// Enable precomputation only once per TerminateCrypto() cycle.
	bool InitCrypto (bool precomputation);
	void TerminateCrypto ();
}
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Gost.
 *
 * GOST R 34.10 curve arithmetic and signature primitives with GOST R
 * 34.11-2012 hashing, implemented over OpenSSL EC and BIGNUM. Covers
 * the CryptoPro-A and TC26 512 parameter sets used by I2P signing key
 * types 9 and 10, plus public-key recovery.
 *
 */

#ifndef GOST_H__
#define GOST_H__

#include <cstddef>
#include <cstdint>
#include <memory>
#include <openssl/ec.h>

namespace i2p
{
namespace crypto
{

	// GOST R 34.10

	enum GOSTR3410ParamSet
	{
		eGOSTR3410CryptoProA = 0, // 1.2.643.2.2.35.1
		// XchA = A, XchB = C
		//eGOSTR3410CryptoProXchA, // 1.2.643.2.2.36.0
		//eGOSTR3410CryptoProXchB, // 1.2.643.2.2.36.1
		eGOSTR3410TC26A512, // 1.2.643.7.1.2.1.2.1
		eGOSTR3410NumParamSets
	};

	/// Owns one constructed OpenSSL EC_GROUP. The constructor borrows
	/// the six curve parameters only while building the group; the
	/// caller keeps ownership and frees them. Invalid parameters leave
	/// GetGroup() null and GetKeyLen() zero.
	class GOSTR3410Curve
	{
	public:
		GOSTR3410Curve (BIGNUM * a, BIGNUM * b, BIGNUM * p, BIGNUM * q, BIGNUM * x, BIGNUM * y);
		~GOSTR3410Curve ();

		size_t GetKeyLen () const { return m_KeyLen; };
		const EC_GROUP * GetGroup () const { return m_Group; };
		/// Return a new owned point for n times the generator, or null
		/// on a null curve/scalar or provider failure.
		EC_POINT * MulP (const BIGNUM * n) const;
		/// Export affine coordinates into caller-owned BIGNUMs.
		/// @return false for a null curve/point or provider failure.
		bool GetXY (const EC_POINT * p, BIGNUM * x, BIGNUM * y) const;
		/// Decode and validate a finite point on the curve. Returns a
		/// new owned point, or null for invalid coordinates/provider
		/// failure.
		EC_POINT * CreatePoint (const BIGNUM * x, const BIGNUM * y) const;
		/// Sign a nonnegative pre-hashed digest using RFC 7091.
		/// The private scalar must lie in [1, q-1]; a zero digest reduces
		/// to e = 1. Publish r/s only after the complete calculation.
		/// Inputs are borrowed; outputs are caller-owned, distinct and
		/// must not alias either input. An input alias never alters that
		/// input; failure clears every other supplied output.
		/// Provider failure aborts; only successful degenerate nonce or
		/// signature draws retry.
		/// This operation has no shared mutable context; callers synchronize
		/// access to their inputs/outputs and cleanse outputs after use.
		void Sign (const BIGNUM * priv, const BIGNUM * digest, BIGNUM * r, BIGNUM * s);
		/// Verify r/s against pub and the same digest normalization as
		/// Sign().
		/// @return False for r or s outside [1, q-1], an invalid point or a
		/// mismatch, missing/negative inputs or a provider failure.
		/// Verification is the only accepted success signal.
		bool Verify (const EC_POINT * pub, const BIGNUM * digest, const BIGNUM * r, const BIGNUM * s);
		/// Recover a candidate public key from a signature, used for I2P
		/// signatures that omit the key. Returns an owned point that the
		/// caller must free, or null on invalid input/provider failure.
		/// Digest normalization matches Sign and Verify. Only the x = r
		/// candidate is considered; x = r + q is not searched.
		/// Recovery is unauthenticated: check the claimed identity;
		/// never accept it as an anonymous sender.
		EC_POINT * RecoverPublicKey (
			const BIGNUM * digest, const BIGNUM * r, const BIGNUM * s, bool isNegativeY = false) const;

	private:
		EC_GROUP * m_Group;
		size_t m_KeyLen; // in bytes
	};

	/// Return the process-lifetime curve for @a paramSet, initialized
	/// once and safe for concurrent readers. An out-of-range value
	/// returns an empty holder (null).
	std::unique_ptr<GOSTR3410Curve> & GetGOSTR3410Curve (GOSTR3410ParamSet paramSet);

	// Big Endian
	/// One-shot GOST R 34.11-2012 digests; @a digest gets 32 bytes for
	/// the 256 variant and 64 bytes for the 512 variant.
	void GOSTR3411_2012_256 (const uint8_t * buf, size_t len, uint8_t * digest);
	void GOSTR3411_2012_512 (const uint8_t * buf, size_t len, uint8_t * digest);

	// Little Endian
	/// Incremental hash context. GOST R 34.11-2012 takes the final
	/// block first, so this buffers all input and runs the one-shot
	/// transform in Finish(); it is not for unbounded streams.
	struct GOSTR3411_2012_CTX;
	GOSTR3411_2012_CTX * GOSTR3411_2012_CTX_new ();
	void GOSTR3411_2012_CTX_Init (GOSTR3411_2012_CTX * ctx, bool is512 = true);
	void GOSTR3411_2012_CTX_Update (const uint8_t * buf, size_t len, GOSTR3411_2012_CTX * ctx);
	void GOSTR3411_2012_CTX_Finish (uint8_t * digest, GOSTR3411_2012_CTX * ctx);
	void GOSTR3411_2012_CTX_free (GOSTR3411_2012_CTX * ctx);
}
}

#endif

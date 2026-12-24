/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Signature.
 *
 * Implements the I2P signature suites, including ECDSA DER-to-fixed
 * signature conversion, RSA PKCS#1 v1.5 DigestInfo and raw-digest
 * verification/signing, Ed25519/Ed25519ph and RedDSA handling, and
 * GOST R 34.10 variants, with OpenSSL 3 and LibreSSL code paths and
 * scoped EVP resource ownership.
 *
 */

#include <memory>
#include <array>
#include <vector>
#include <openssl/evp.h>
#include <openssl/crypto.h>
#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#endif
#include <cstring>
#include "Log.h"
#include "Signature.h"

namespace
{
// Digest contexts owned by the verifier/signer entry points. OpenSSL's
// EVP_MD_CTX is release-only, so a scoped owner removes the
// early-return and exception paths that previously leaked it.
struct MDCtxDeleter
{
	void operator() (EVP_MD_CTX * ctx) const { EVP_MD_CTX_free (ctx); }
};

using MDCtxPtr = std::unique_ptr<EVP_MD_CTX, MDCtxDeleter>;

// Encode an ECDSA_SIG into a buffer that is sized from the DER length
// reported by OpenSSL. A fixed keyLen + 8 buffer is too small for
// P-521: two 66-byte integers with their high bit set need 141 bytes,
// not 140.
[[maybe_unused]] bool EncodeDSASignature (const DSA_SIG * sig, std::vector<uint8_t> & der)
{
	if (!sig) return false;
	const int derLen = i2d_DSA_SIG (sig, nullptr);
	if (derLen <= 0) return false;
	der.resize (static_cast<size_t> (derLen));
	uint8_t * out = der.data ();
	const int written = i2d_DSA_SIG (sig, &out);
	return written > 0 && written <= derLen && static_cast<size_t> (written) == der.size ();
}

[[maybe_unused]] bool EncodeECDSASignature (const ECDSA_SIG * sig, std::vector<uint8_t> & der)
{
	if (!sig) return false;
	const int derLen = i2d_ECDSA_SIG (sig, nullptr);
	if (derLen <= 0) return false;
	der.resize (static_cast<size_t> (derLen));
	uint8_t * out = der.data ();
	const int written = i2d_ECDSA_SIG (sig, &out);
	return written > 0 && written <= derLen && static_cast<size_t> (written) == der.size ();
}
}

namespace i2p
{
namespace crypto
{
	SigningResult Signer::SignVerified (std::span<const uint8_t> message, std::span<uint8_t> signature,
		const Verifier & verifier) const
	{
		// RSA-4096 is the largest I2P signature. P-521 and all other
		// signing suites fit inside the same fixed scratch extent.
		struct Scratch
		{
			std::array<uint8_t, 512> bytes {};
			~Scratch () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }
		} scratch;
		if (message.size () > static_cast<size_t> (std::numeric_limits<int>::max ()) || signature.empty ()
			|| signature.size () > scratch.bytes.size () || signature.size () != SignatureSize ()
			|| signature.size () != verifier.GetSignatureLen ())
			return i2p::unexpected (SigningError::InvalidSize);
		const uint8_t empty = 0;
		const auto * data = message.empty () ? &empty : message.data ();
		if (!Sign (data, static_cast<int> (message.size ()), scratch.bytes.data ()))
			return i2p::unexpected (SigningError::ProviderFailed);
		if (!verifier.Verify (data, message.size (), scratch.bytes.data ()))
			return i2p::unexpected (SigningError::VerificationFailed);
		memcpy (signature.data (), scratch.bytes.data (), signature.size ());
		return {};
	}

#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
	DSAVerifier::DSAVerifier ()
		: m_PublicKey (nullptr)
	{
	}

	DSAVerifier::~DSAVerifier ()
	{
		if (m_PublicKey) EVP_PKEY_free (m_PublicKey);
	}

	void DSAVerifier::SetPublicKey (const uint8_t * signingKey)
	{
		if (m_PublicKey)
		{
			EVP_PKEY_free (m_PublicKey);
			m_PublicKey = nullptr;
		}
		if (!signingKey) return;
		BIGNUM * pub = BN_bin2bn (signingKey, DSA_PUBLIC_KEY_LENGTH, NULL);
		if (!pub) return;
		m_PublicKey = CreateDSA (pub);
		BN_free (pub);
		if (!m_PublicKey) LogPrint (eLogError, "DSA can't create public key");
	}

	bool DSAVerifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!m_PublicKey || !signature) return false;
		// signature
		DSA_SIG * sig = DSA_SIG_new ();
		BIGNUM * r = BN_bin2bn (signature, DSA_SIGNATURE_LENGTH / 2, NULL);
		BIGNUM * s = BN_bin2bn (signature + DSA_SIGNATURE_LENGTH / 2, DSA_SIGNATURE_LENGTH / 2, NULL);
		if (!sig || !r || !s || DSA_SIG_set0 (sig, r, s) != 1)
		{
			BN_free (r);
			BN_free (s);
			DSA_SIG_free (sig);
			return false;
		}
		// to DER format, sized exactly from the encoder
		std::vector<uint8_t> sign;
		const bool encoded = EncodeDSASignature (sig, sign);
		DSA_SIG_free (sig);
		if (!encoded || sign.empty ()) return false;
		// verify
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		return ctx && EVP_DigestVerifyInit (ctx.get (), NULL, EVP_sha1 (), NULL, m_PublicKey) == 1
			&& EVP_DigestVerify (ctx.get (), sign.data (), sign.size (), buf, len) == 1;
	}

	DSASigner::DSASigner (const uint8_t * signingPrivateKey, const uint8_t * /* signingPublicKey */)
		: m_PrivateKey (nullptr)
	{
		if (!signingPrivateKey) return;
		BIGNUM * priv = BN_bin2bn (signingPrivateKey, DSA_PRIVATE_KEY_LENGTH, NULL);
		if (!priv) return;
		m_PrivateKey = CreateDSA (nullptr, priv);
		BN_clear_free (priv);
		if (!m_PrivateKey) LogPrint (eLogError, "DSA can't create private key");
	}

	DSASigner::~DSASigner ()
	{
		if (m_PrivateKey) EVP_PKEY_free (m_PrivateKey);
	}

	bool DSASigner::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!m_PrivateKey || !signature || len < 0 || (!buf && len))
		{
			if (signature) memset (signature, 0, DSA_SIGNATURE_LENGTH);
			return false;
		}
		uint8_t sign[DSA_SIGNATURE_LENGTH + 8];
		size_t l = sizeof (sign);
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		bool ok = ctx && EVP_DigestSignInit (ctx.get (), NULL, EVP_sha1 (), NULL, m_PrivateKey) == 1
			&& EVP_DigestSign (ctx.get (), sign, &l, buf, len) == 1 && l > 0 && l <= sizeof (sign);
		// decode r and s
		DSA_SIG * sig = nullptr;
		if (ok)
		{
			const uint8_t * s1 = sign;
			sig = d2i_DSA_SIG (NULL, &s1, static_cast<long> (l));
		}
		const BIGNUM *r = nullptr, *s = nullptr;
		if (sig) DSA_SIG_get0 (sig, &r, &s);
		const bool encoded = r && s && bn2buf (r, signature, DSA_SIGNATURE_LENGTH / 2)
			&& bn2buf (s, signature + DSA_SIGNATURE_LENGTH / 2, DSA_SIGNATURE_LENGTH / 2);
		if (!encoded)
		{
			memset (signature, 0, DSA_SIGNATURE_LENGTH);
			LogPrint (eLogError, "DSA signing failed");
		}
		DSA_SIG_free (sig);
		return encoded;
	}

	bool CreateDSARandomKeys (uint8_t * signingPrivateKey, uint8_t * signingPublicKey)
	{
		if (!signingPrivateKey || !signingPublicKey) return false;
		auto clear = [&] ()
		{
			memset (signingPrivateKey, 0, DSA_PRIVATE_KEY_LENGTH);
			memset (signingPublicKey, 0, DSA_PUBLIC_KEY_LENGTH);
		};
		EVP_PKEY * paramskey = CreateDSA ();
		EVP_PKEY_CTX * ctx = paramskey ? EVP_PKEY_CTX_new_from_pkey (NULL, paramskey, NULL) : nullptr;
		EVP_PKEY * pkey = nullptr;
		bool ok = ctx && EVP_PKEY_keygen_init (ctx) == 1 && EVP_PKEY_keygen (ctx, &pkey) == 1 && pkey;
		BIGNUM *pub = NULL, *priv = NULL;
		ok = ok && EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_PUB_KEY, &pub) == 1 && pub
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_PRIV_KEY, &priv) == 1 && priv
			&& bn2buf (pub, signingPublicKey, DSA_PUBLIC_KEY_LENGTH)
			&& bn2buf (priv, signingPrivateKey, DSA_PRIVATE_KEY_LENGTH);
		BN_free (pub);
		BN_clear_free (priv);
		EVP_PKEY_free (pkey);
		EVP_PKEY_free (paramskey);
		EVP_PKEY_CTX_free (ctx);
		if (!ok)
		{
			clear ();
			return false;
		}
		return true;
	}
#else

	DSAVerifier::DSAVerifier ()
	{
		m_PublicKey = CreateDSA ();
	}

	DSAVerifier::~DSAVerifier ()
	{
		DSA_free (m_PublicKey);
	}

	void DSAVerifier::SetPublicKey (const uint8_t * signingKey)
	{
		if (!signingKey) return;
		DSA_set0_key (m_PublicKey, BN_bin2bn (signingKey, DSA_PUBLIC_KEY_LENGTH, NULL), NULL);
	}

	bool DSAVerifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!m_PublicKey || !signature) return false;
		// calculate SHA1 digest
		uint8_t digest[20];
		SHA1 (buf, len, digest);
		// signature
		DSA_SIG * sig = DSA_SIG_new ();
		BIGNUM * r = BN_bin2bn (signature, DSA_SIGNATURE_LENGTH / 2, NULL);
		BIGNUM * s = BN_bin2bn (signature + DSA_SIGNATURE_LENGTH / 2, DSA_SIGNATURE_LENGTH / 2, NULL);
		if (!sig || !r || !s || DSA_SIG_set0 (sig, r, s) != 1)
		{
			BN_free (r);
			BN_free (s);
			DSA_SIG_free (sig);
			return false;
		}
		// DSA verification
		int ret = DSA_do_verify (digest, 20, sig, m_PublicKey) == 1;
		DSA_SIG_free (sig);
		return ret;
	}

	DSASigner::DSASigner (const uint8_t * signingPrivateKey, const uint8_t * signingPublicKey)
		: m_PrivateKey (nullptr)
	{
		if (!signingPrivateKey || !signingPublicKey) return;
		m_PrivateKey = CreateDSA ();
		if (m_PrivateKey)
			DSA_set0_key (m_PrivateKey, BN_bin2bn (signingPublicKey, DSA_PUBLIC_KEY_LENGTH, NULL),
				BN_bin2bn (signingPrivateKey, DSA_PRIVATE_KEY_LENGTH, NULL));
	}

	DSASigner::~DSASigner ()
	{
		DSA_free (m_PrivateKey);
	}

	bool DSASigner::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!m_PrivateKey || !signature || len < 0 || (!buf && len))
		{
			if (signature) memset (signature, 0, DSA_SIGNATURE_LENGTH);
			return false;
		}
		uint8_t digest[20];
		if (!SHA1 (buf, len, digest))
		{
			memset (signature, 0, DSA_SIGNATURE_LENGTH);
			return false;
		}
		DSA_SIG * sig = DSA_do_sign (digest, 20, m_PrivateKey);
		const BIGNUM *r = nullptr, *s = nullptr;
		if (sig) DSA_SIG_get0 (sig, &r, &s);
		const bool encoded = r && s && bn2buf (r, signature, DSA_SIGNATURE_LENGTH / 2)
			&& bn2buf (s, signature + DSA_SIGNATURE_LENGTH / 2, DSA_SIGNATURE_LENGTH / 2);
		if (!encoded)
		{
			memset (signature, 0, DSA_SIGNATURE_LENGTH);
			LogPrint (eLogError, "DSA signing failed");
		}
		DSA_SIG_free (sig);
		return encoded;
	}

	bool CreateDSARandomKeys (uint8_t * signingPrivateKey, uint8_t * signingPublicKey)
	{
		if (!signingPrivateKey || !signingPublicKey) return false;
		auto clear = [&] ()
		{
			memset (signingPrivateKey, 0, DSA_PRIVATE_KEY_LENGTH);
			memset (signingPublicKey, 0, DSA_PUBLIC_KEY_LENGTH);
		};
		DSA * dsa = CreateDSA ();
		if (!dsa || DSA_generate_key (dsa) != 1)
		{
			DSA_free (dsa);
			clear ();
			return false;
		}
		const BIGNUM *pub_key, *priv_key;
		DSA_get0_key (dsa, &pub_key, &priv_key);
		bool ok = pub_key && priv_key && bn2buf (priv_key, signingPrivateKey, DSA_PRIVATE_KEY_LENGTH)
			&& bn2buf (pub_key, signingPublicKey, DSA_PUBLIC_KEY_LENGTH);
		DSA_free (dsa);
		if (!ok)
		{
			clear ();
			return false;
		}
		return true;
	}
#endif

#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
	ECDSAVerifier::ECDSAVerifier (int curve, size_t keyLen, const EVP_MD * hash)
		: m_Curve (curve)
		, m_KeyLen (hash && IsSupportedECDSAKeyLength (curve, keyLen) ? keyLen : 0)
		, m_Hash (hash)
		, m_PublicKey (nullptr)
	{
	}

	ECDSAVerifier::~ECDSAVerifier ()
	{
		if (m_PublicKey) EVP_PKEY_free (m_PublicKey);
	}

	void ECDSAVerifier::SetPublicKey (const uint8_t * signingKey)
	{
		if (m_PublicKey)
		{
			EVP_PKEY_free (m_PublicKey);
			m_PublicKey = nullptr;
		}
		if (!signingKey || !m_KeyLen) return;
		auto plen = GetPublicKeyLen ();
		std::vector<uint8_t> pub (plen + 1);
		pub[0] = POINT_CONVERSION_UNCOMPRESSED;
		memcpy (pub.data () + 1, signingKey, plen); // 0x04|x|y
		OSSL_PARAM_BLD * paramBld = OSSL_PARAM_BLD_new ();
		if (!paramBld)
		{
			LogPrint (eLogError, "ECDSA can't allocate PKEY parameters");
			return;
		}
		bool built
			= OSSL_PARAM_BLD_push_utf8_string (paramBld, OSSL_PKEY_PARAM_GROUP_NAME, OBJ_nid2ln (m_Curve), 0) == 1
			&& OSSL_PARAM_BLD_push_octet_string (paramBld, OSSL_PKEY_PARAM_PUB_KEY, pub.data (), pub.size ()) == 1;
		OSSL_PARAM * params = built ? OSSL_PARAM_BLD_to_param (paramBld) : nullptr;

		EVP_PKEY_CTX * ctx = params ? EVP_PKEY_CTX_new_from_name (NULL, "EC", NULL) : nullptr;
		if (ctx)
		{
			EVP_PKEY * pkey = nullptr;
			if (EVP_PKEY_fromdata_init (ctx) <= 0 || EVP_PKEY_fromdata (ctx, &pkey, EVP_PKEY_PUBLIC_KEY, params) <= 0)
			{
				LogPrint (eLogError, "ECDSA can't create PKEY from params");
				EVP_PKEY_free (pkey);
			}
			else
				m_PublicKey = pkey;
			EVP_PKEY_CTX_free (ctx);
		}
		else
			LogPrint (eLogError, "ECDSA can't create PKEY context");

		OSSL_PARAM_free (params);
		OSSL_PARAM_BLD_free (paramBld);
	}

	bool ECDSAVerifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!m_PublicKey || !signature) return false;
		// signature
		ECDSA_SIG * sig = ECDSA_SIG_new ();
		BIGNUM * r = BN_bin2bn (signature, static_cast<int> (GetSignatureLen () / 2), NULL);
		BIGNUM * s = BN_bin2bn (signature + GetSignatureLen () / 2, static_cast<int> (GetSignatureLen () / 2), NULL);
		if (!sig || !r || !s || ECDSA_SIG_set0 (sig, r, s) != 1)
		{
			BN_free (r);
			BN_free (s);
			ECDSA_SIG_free (sig);
			return false;
		}
		// to DER format, sized exactly from the encoder
		std::vector<uint8_t> sign;
		const bool encoded = EncodeECDSASignature (sig, sign);
		ECDSA_SIG_free (sig);
		if (!encoded || sign.empty ()) return false;
		// verify
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		return ctx && EVP_DigestVerifyInit (ctx.get (), NULL, m_Hash, NULL, m_PublicKey) == 1
			&& EVP_DigestVerify (ctx.get (), sign.data (), sign.size (), buf, len) == 1;
	}

	ECDSASigner::ECDSASigner (int curve, size_t keyLen, const EVP_MD * hash, const uint8_t * signingPrivateKey)
		: m_KeyLen (hash && IsSupportedECDSAKeyLength (curve, keyLen) ? keyLen : 0)
		, m_Hash (hash)
		, m_PrivateKey (nullptr)
	{
		if (!signingPrivateKey || !m_KeyLen) return;
		BIGNUM * priv = BN_bin2bn (signingPrivateKey, static_cast<int> (m_KeyLen / 2), NULL);
		if (!priv) return;
		OSSL_PARAM_BLD * paramBld = OSSL_PARAM_BLD_new ();
		if (!paramBld)
		{
			BN_clear_free (priv);
			return;
		}
		bool built = OSSL_PARAM_BLD_push_utf8_string (paramBld, OSSL_PKEY_PARAM_GROUP_NAME, OBJ_nid2ln (curve), 0) == 1
			&& OSSL_PARAM_BLD_push_BN (paramBld, OSSL_PKEY_PARAM_PRIV_KEY, priv) == 1;
		OSSL_PARAM * params = built ? OSSL_PARAM_BLD_to_param (paramBld) : nullptr;

		EVP_PKEY_CTX * ctx = params ? EVP_PKEY_CTX_new_from_name (NULL, "EC", NULL) : nullptr;
		if (ctx)
		{
			EVP_PKEY * pkey = nullptr;
			if (EVP_PKEY_fromdata_init (ctx) <= 0 || EVP_PKEY_fromdata (ctx, &pkey, EVP_PKEY_KEYPAIR, params) <= 0)
			{
				LogPrint (eLogError, "ECDSA can't create PKEY from params");
				EVP_PKEY_free (pkey);
			}
			else
				m_PrivateKey = pkey;
			EVP_PKEY_CTX_free (ctx);
		}
		else
			LogPrint (eLogError, "ECDSA can't create PKEY context");

		OSSL_PARAM_free (params);
		OSSL_PARAM_BLD_free (paramBld);
		BN_clear_free (priv);
	}

	ECDSASigner::~ECDSASigner ()
	{
		if (m_PrivateKey) EVP_PKEY_free (m_PrivateKey);
	}

	bool ECDSASigner::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!m_PrivateKey || !signature || len < 0 || (!buf && len))
		{
			if (signature) memset (signature, 0, m_KeyLen);
			return false;
		}
		// DER needs up to keyLen + 9 bytes (two high-bit integers plus the
		// long-form SEQUENCE header), so keep a conservative margin.
		std::vector<uint8_t> sign (m_KeyLen + 16);
		size_t l = sign.size ();
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		bool ok = ctx && EVP_DigestSignInit (ctx.get (), NULL, m_Hash, NULL, m_PrivateKey) == 1
			&& EVP_DigestSign (ctx.get (), sign.data (), &l, buf, len) == 1 && l > 0 && l <= sign.size ();
		// decode r and s
		ECDSA_SIG * sig = nullptr;
		if (ok)
		{
			const uint8_t * s1 = sign.data ();
			sig = d2i_ECDSA_SIG (NULL, &s1, static_cast<long> (l));
		}
		const BIGNUM *r = nullptr, *s = nullptr;
		if (sig) ECDSA_SIG_get0 (sig, &r, &s);
		const bool encoded = r && s && bn2buf (r, signature, m_KeyLen / 2)
			&& bn2buf (s, signature + m_KeyLen / 2, m_KeyLen / 2);
		if (!encoded)
		{
			memset (signature, 0, m_KeyLen);
			LogPrint (eLogError, "ECDSA signing failed");
		}
		ECDSA_SIG_free (sig);
		return encoded;
	}

	bool CreateECDSARandomKeys (int curve, size_t keyLen, uint8_t * signingPrivateKey, uint8_t * signingPublicKey)
	{
		if (!IsSupportedECDSAKeyLength (curve, keyLen)) return false;
		if (!signingPrivateKey || !signingPublicKey) return false;
		auto clear = [&] ()
		{
			memset (signingPrivateKey, 0, keyLen / 2);
			memset (signingPublicKey, 0, keyLen);
		};
		EVP_PKEY * pkey = EVP_EC_gen (OBJ_nid2ln (curve));
		if (!pkey)
		{
			clear ();
			return false;
		}
		// private
		BIGNUM * priv = nullptr;
		// public
		BIGNUM *x = nullptr, *y = nullptr;
		bool ok = EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_PRIV_KEY, &priv) == 1 && priv
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_EC_PUB_X, &x) == 1 && x
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_EC_PUB_Y, &y) == 1 && y
			&& bn2buf (priv, signingPrivateKey, keyLen / 2) && bn2buf (x, signingPublicKey, keyLen / 2)
			&& bn2buf (y, signingPublicKey + keyLen / 2, keyLen / 2);
		BN_clear_free (priv);
		BN_free (x);
		BN_free (y);
		EVP_PKEY_free (pkey);
		if (!ok)
		{
			clear ();
			return false;
		}
		return true;
	}

#endif

#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
	namespace
	{
		// Build a public or private RSA EVP key from explicit n/e/d.
		// OpenSSL provider import accepts a non-CRT private key (p/q
		// omitted); LibreSSL uses the legacy RSA container. The helper
		// duplicates every BIGNUM so callers retain ownership.
		EVP_PKEY_ptr CreateRSAKeyPKey (const BIGNUM * n, const BIGNUM * e, const BIGNUM * d)
		{
			if (!n || !e) return nullptr;
			OSSL_PARAM_BLD * paramBld = OSSL_PARAM_BLD_new ();
			if (!paramBld) return nullptr;
			bool built = OSSL_PARAM_BLD_push_BN (paramBld, OSSL_PKEY_PARAM_RSA_N, n) == 1
				&& OSSL_PARAM_BLD_push_BN (paramBld, OSSL_PKEY_PARAM_RSA_E, e) == 1;
			if (d) built = built && OSSL_PARAM_BLD_push_BN (paramBld, OSSL_PKEY_PARAM_RSA_D, d) == 1;
			OSSL_PARAM * params = built ? OSSL_PARAM_BLD_to_param (paramBld) : nullptr;
			EVP_PKEY_CTX * ctx = params ? EVP_PKEY_CTX_new_from_name (nullptr, "RSA", nullptr) : nullptr;
			EVP_PKEY * pkey = nullptr;
			const bool ok = ctx && EVP_PKEY_fromdata_init (ctx) > 0
				&& EVP_PKEY_fromdata (ctx, &pkey, d ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params) > 0
				&& pkey;
			if (!ok && pkey)
			{
				EVP_PKEY_free (pkey);
				pkey = nullptr;
			}
			EVP_PKEY_CTX_free (ctx);
			OSSL_PARAM_free (params);
			OSSL_PARAM_BLD_free (paramBld);
			return EVP_PKEY_ptr (pkey);
		}
	}
#else
	namespace
	{
		EVP_PKEY_ptr CreateRSAKeyPKey (const BIGNUM * n, const BIGNUM * e, const BIGNUM * d)
		{
			if (!n || !e) return nullptr;
			BIGNUM * nc = BN_dup (n);
			BIGNUM * ec = BN_dup (e);
			BIGNUM * dc = d ? BN_dup (d) : nullptr;
			RSA * rsa = RSA_new ();
			if (!rsa || !nc || !ec || (d && !dc) || RSA_set0_key (rsa, nc, ec, dc) != 1)
			{
				BN_free (nc);
				BN_free (ec);
				BN_clear_free (dc);
				RSA_free (rsa);
				return nullptr;
			}
			EVP_PKEY * pkey = EVP_PKEY_new ();
			if (!pkey || EVP_PKEY_assign_RSA (pkey, rsa) != 1)
			{
				EVP_PKEY_free (pkey);
				RSA_free (rsa);
				return nullptr;
			}
			return EVP_PKEY_ptr (pkey);
		}
	}
#endif

	RSAVerifier::RSAVerifier (size_t keyLen, const EVP_MD * hash, RSASignatureMode mode)
		: m_KeyLen (hash && (keyLen == 256 || keyLen == 384 || keyLen == 512) ? keyLen : 0)
		, m_Hash (hash)
		, m_Mode (mode)
		, m_PublicKey (nullptr)
	{
	}

	RSAVerifier::~RSAVerifier () = default;

	void RSAVerifier::SetPublicKey (const uint8_t * signingKey)
	{
		m_PublicKey.reset ();
		if (!signingKey || !m_KeyLen || !m_Hash) return;
		BIGNUM * n = BN_bin2bn (signingKey, static_cast<int> (m_KeyLen), nullptr);
		if (!n || BN_is_zero (n) || !BN_is_odd (n) || BN_num_bytes (n) != static_cast<int> (m_KeyLen))
		{
			// BN_bin2bn strips leading zero bytes. A modulus that no longer
			// fills the wire field is not the fixed-size I2P RSA identity.
			BN_free (n);
			LogPrint (eLogError, "RSA public modulus is invalid");
			return;
		}
		EVP_PKEY_ptr pkey = CreateRSAKeyPKey (n, GetRSAE (), nullptr);
		BN_free (n);
		if (!pkey)
		{
			LogPrint (eLogError, "RSA can't create PKEY from params");
			return;
		}
		m_PublicKey = std::move (pkey);
	}

	bool RSAVerifier::VerifyDigestInfo (const uint8_t * data, size_t len, const uint8_t * signature) const
	{
		// Java SHA*withRSA: OpenSSL hashes the message and checks the
		// PKCS#1 v1.5 DigestInfo wrapper using the configured digest.
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		EVP_PKEY_CTX * pctx = nullptr;
		const bool verified
			= ctx && EVP_DigestVerifyInit (ctx.get (), &pctx, m_Hash, nullptr, m_PublicKey.get ()) == 1
			&& pctx && EVP_PKEY_CTX_set_rsa_padding (pctx, RSA_PKCS1_PADDING) > 0
			&& EVP_DigestVerify (ctx.get (), signature, m_KeyLen, data, len) == 1;
		return verified;
	}

	bool RSAVerifier::VerifyRawDigest (const uint8_t * data, size_t len, const uint8_t * signature) const
	{
		// Java NONEwithRSA over a prehashed digest: hash once and leave
		// the EVP signature digest unset so no DigestInfo is applied.
		uint8_t digest[EVP_MAX_MD_SIZE];
		unsigned int digestLength = 0;
		bool verified = false;
		if (EVP_Digest (data, len, digest, &digestLength, m_Hash, nullptr) == 1 && digestLength
			&& digestLength + 11 <= m_KeyLen)
		{
			EVP_PKEY_CTX * ctx = EVP_PKEY_CTX_new (m_PublicKey.get (), nullptr);
			verified = ctx && EVP_PKEY_verify_init (ctx) > 0
				&& EVP_PKEY_CTX_set_rsa_padding (ctx, RSA_PKCS1_PADDING) > 0
				&& EVP_PKEY_verify (ctx, signature, m_KeyLen, digest, digestLength) == 1;
			EVP_PKEY_CTX_free (ctx);
		}
		OPENSSL_cleanse (digest, sizeof (digest));
		return verified;
	}

	bool RSAVerifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!m_PublicKey || !m_Hash || !signature || (!buf && len)) return false;
		const uint8_t empty = 0;
		const uint8_t * data = buf ? buf : &empty;
		bool verified = false;
		if (m_Mode == RSASignatureMode::DigestInfo || m_Mode == RSASignatureMode::LegacyAny)
			verified = VerifyDigestInfo (data, len, signature);
		if (!verified && (m_Mode == RSASignatureMode::RawDigest || m_Mode == RSASignatureMode::LegacyAny))
			verified = VerifyRawDigest (data, len, signature);
		if (!verified) LogPrint (eLogWarning, "RSA signature verification failed");
		return verified;
	}

	RSASigner::RSASigner (size_t keyLen, const EVP_MD * hash, const uint8_t * signingPrivateKey,
		RSASignatureMode mode)
		: m_KeyLen (hash && IsSupportedRSAKeyLength (keyLen)
				  && (mode == RSASignatureMode::RawDigest || mode == RSASignatureMode::DigestInfo)
				? keyLen
				: 0)
		, m_Hash (hash)
		, m_Mode (mode)
	{
		if (!signingPrivateKey || !m_KeyLen) return;
		BIGNUM * n = BN_bin2bn (signingPrivateKey, static_cast<int> (m_KeyLen), nullptr);
		BIGNUM * d = BN_bin2bn (signingPrivateKey + m_KeyLen, static_cast<int> (m_KeyLen), nullptr);
		bool valid = n && d && !BN_is_zero (n) && BN_is_odd (n)
			&& BN_num_bytes (n) == static_cast<int> (m_KeyLen) && !BN_is_zero (d) && BN_cmp (d, n) < 0;
		if (valid)
		{
			const BIGNUM * e = GetRSAE ();
			m_PrivateKey = CreateRSAKeyPKey (n, e, d);
			m_PublicKey = CreateRSAKeyPKey (n, e, nullptr);
			valid = m_PrivateKey && m_PublicKey;
		}
		BN_free (n);
		BN_clear_free (d);
		if (!valid)
		{
			m_PrivateKey.reset ();
			m_PublicKey.reset ();
			LogPrint (eLogError, "RSA can't create signing key");
		}
	}

	RSASigner::~RSASigner () = default;

	bool RSASigner::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!signature) return false;
		if (!m_PrivateKey || !m_PublicKey || !m_Hash || !m_KeyLen || len < 0 || (!buf && len))
		{
			if (m_KeyLen) memset (signature, 0, m_KeyLen);
			return false;
		}
		struct SignatureScratch
		{
			std::array<uint8_t, 512> bytes {};
			~SignatureScratch () { OPENSSL_cleanse (bytes.data (), bytes.size ()); }
		} out;
		const uint8_t empty = 0;
		const uint8_t * data = buf ? buf : &empty;
		size_t sigLen = m_KeyLen;
		bool ok = false;
		if (m_Mode == RSASignatureMode::DigestInfo)
		{
			MDCtxPtr ctx (EVP_MD_CTX_new ());
			EVP_PKEY_CTX * pctx = nullptr;
			ok = ctx && EVP_DigestSignInit (ctx.get (), &pctx, m_Hash, nullptr, m_PrivateKey.get ()) == 1 && pctx
				&& EVP_PKEY_CTX_set_rsa_padding (pctx, RSA_PKCS1_PADDING) > 0
				&& EVP_DigestSign (ctx.get (), out.bytes.data (), &sigLen, data, static_cast<size_t> (len)) == 1
				&& sigLen == m_KeyLen;
			if (ok)
			{
				// Verify against the public key before exposing the
				// signature, matching Java's RSA fault-attack check.
				MDCtxPtr verifyCtx (EVP_MD_CTX_new ());
				EVP_PKEY_CTX * verifyPctx = nullptr;
				ok = verifyCtx
					&& EVP_DigestVerifyInit (
						   verifyCtx.get (), &verifyPctx, m_Hash, nullptr, m_PublicKey.get ())
						== 1
					&& verifyPctx && EVP_PKEY_CTX_set_rsa_padding (verifyPctx, RSA_PKCS1_PADDING) > 0
					&& EVP_DigestVerify (verifyCtx.get (), out.bytes.data (), sigLen, data,
						   static_cast<size_t> (len))
						== 1;
			}
		}
		else if (m_Mode == RSASignatureMode::RawDigest)
		{
			uint8_t digest[EVP_MAX_MD_SIZE];
			unsigned int digestLength = 0;
			if (EVP_Digest (data, static_cast<size_t> (len), digest, &digestLength, m_Hash, nullptr) == 1
				&& digestLength && digestLength + 11 <= m_KeyLen)
			{
				EVP_PKEY_CTX * ctx = EVP_PKEY_CTX_new (m_PrivateKey.get (), nullptr);
				ok = ctx && EVP_PKEY_sign_init (ctx) > 0
					&& EVP_PKEY_CTX_set_rsa_padding (ctx, RSA_PKCS1_PADDING) > 0
					&& EVP_PKEY_sign (ctx, out.bytes.data (), &sigLen, digest, digestLength) == 1
					&& sigLen == m_KeyLen;
				EVP_PKEY_CTX_free (ctx);
				if (ok)
				{
					EVP_PKEY_CTX * verifyCtx = EVP_PKEY_CTX_new (m_PublicKey.get (), nullptr);
					ok = verifyCtx && EVP_PKEY_verify_init (verifyCtx) > 0
						&& EVP_PKEY_CTX_set_rsa_padding (verifyCtx, RSA_PKCS1_PADDING) > 0
						&& EVP_PKEY_verify (verifyCtx, out.bytes.data (), m_KeyLen, digest, digestLength) == 1;
					EVP_PKEY_CTX_free (verifyCtx);
				}
			}
			OPENSSL_cleanse (digest, sizeof (digest));
		}
		if (!ok)
		{
			memset (signature, 0, m_KeyLen);
			LogPrint (eLogError, "RSA signing failed");
			return false;
		}
		memcpy (signature, out.bytes.data (), m_KeyLen);
		return true;
	}

	bool CreateRSARandomKeys (size_t keyLen, uint8_t * signingPrivateKey, uint8_t * signingPublicKey)
	{
		if (!IsSupportedRSAKeyLength (keyLen)) return false;
		if (!signingPrivateKey || !signingPublicKey) return false;
		const EVP_MD * hash = keyLen == 256 ? EVP_sha256 () : (keyLen == 384 ? EVP_sha384 () : EVP_sha512 ());
		auto clear = [&] ()
		{
			OPENSSL_cleanse (signingPrivateKey, 2 * keyLen);
			memset (signingPublicKey, 0, keyLen);
		};
#ifndef LIBRESSL_VERSION_NUMBER // OpenSSL 3.0.2 is the minimum
		EVP_PKEY_CTX * ctx = EVP_PKEY_CTX_new_from_name (nullptr, "RSA", nullptr);
		EVP_PKEY * pkey = nullptr;
		bool generated = ctx && EVP_PKEY_keygen_init (ctx) == 1
			&& EVP_PKEY_CTX_set_rsa_keygen_bits (ctx, static_cast<int> (keyLen * 8)) > 0
			&& EVP_PKEY_keygen (ctx, &pkey) == 1 && pkey;
		EVP_PKEY_CTX_free (ctx);
		BIGNUM * n = nullptr, * e = nullptr, * d = nullptr;
		bool ok = generated
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_RSA_N, &n) == 1 && n
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_RSA_E, &e) == 1 && e
			&& EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_RSA_D, &d) == 1 && d
			&& BN_cmp (e, GetRSAE ()) == 0 && BN_is_odd (n) && !BN_is_zero (n)
			&& BN_num_bytes (n) == static_cast<int> (keyLen) && !BN_is_zero (d) && BN_cmp (d, n) < 0
			&& bn2buf (n, signingPrivateKey, keyLen) && bn2buf (d, signingPrivateKey + keyLen, keyLen)
			&& bn2buf (n, signingPublicKey, keyLen);
		BN_free (n);
		BN_free (e);
		BN_clear_free (d);
		EVP_PKEY_free (pkey);
		if (!ok)
		{
			clear ();
			return false;
		}
#else
		RSA * rsa = RSA_new ();
		BIGNUM * e = BN_dup (GetRSAE ());
		bool generated = rsa && e && RSA_generate_key_ex (rsa, static_cast<int> (keyLen * 8), e, nullptr) == 1;
		BN_free (e);
		const BIGNUM * n = nullptr, * pub = nullptr, * d = nullptr;
		if (generated) RSA_get0_key (rsa, &n, &pub, &d);
		bool ok = generated && n && d && BN_is_odd (n) && !BN_is_zero (n)
			&& BN_num_bytes (n) == static_cast<int> (keyLen) && !BN_is_zero (d) && BN_cmp (d, n) < 0
			&& bn2buf (n, signingPrivateKey, keyLen) && bn2buf (d, signingPrivateKey + keyLen, keyLen)
			&& bn2buf (n, signingPublicKey, keyLen);
		RSA_free (rsa);
		if (!ok)
		{
			clear ();
			return false;
		}
#endif
		// Verify the generated pair with the exact Java byte[] mode before
		// exposing either half to the caller.
		RSASigner signer (keyLen, hash, signingPrivateKey, RSASignatureMode::DigestInfo);
		RSAVerifier verifier (keyLen, hash, RSASignatureMode::DigestInfo);
		verifier.SetPublicKey (signingPublicKey);
		static constexpr uint8_t probe[] = { 'o', 'p', 'e', 'n', 'i', '2', 'p', 'd', '-', 'r', 's', 'a', '-',
			'k', 'e', 'y', '-', 'v', 'e', 'r', 'i', 'f', 'y' };
		std::array<uint8_t, 512> proof { };
		const bool verified = signer.IsValid ()
			&& signer.SignVerified (probe, std::span (proof).first (keyLen), verifier).has_value ();
		OPENSSL_cleanse (proof.data (), proof.size ());
		if (!verified)
		{
			clear ();
			return false;
		}
		return true;
	}

	EDDSA25519Verifier::EDDSA25519Verifier ()
		: m_Pkey (nullptr)
	{
	}

	EDDSA25519Verifier::~EDDSA25519Verifier () = default;

	void EDDSA25519Verifier::SetPublicKey (const uint8_t * signingKey)
	{
		m_Pkey.reset ();
		if (!signingKey) return;
		m_Pkey.reset (EVP_PKEY_new_raw_public_key (EVP_PKEY_ED25519, NULL, signingKey, EDDSA25519_PUBLIC_KEY_LENGTH));
		if (!m_Pkey) LogPrint (eLogError, "EdDSA can't create public key");
	}

	bool EDDSA25519Verifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!signature) return false;
		if (m_Pkey)
		{
			MDCtxPtr ctx (EVP_MD_CTX_new ());
			return ctx && EVP_DigestVerifyInit (ctx.get (), NULL, NULL, NULL, m_Pkey.get ()) == 1
				&& EVP_DigestVerify (ctx.get (), signature, EDDSA25519_SIGNATURE_LENGTH, buf, len) == 1;
		}
		else
			LogPrint (eLogError, "EdDSA verification key is not set");
		return false;
	}

	EDDSA25519SignerCompat::EDDSA25519SignerCompat (const uint8_t * signingPrivateKey, const uint8_t * signingPublicKey)
	{
		if (!signingPrivateKey) return;
		std::unique_ptr<BN_CTX, decltype (&BN_CTX_free)> ctx (BN_CTX_new (), BN_CTX_free);
		if (!ctx) return;
		// Rejected pairs and exceptional exits retain no expanded secret.
		auto cleanse = [] (uint8_t * key) { OPENSSL_cleanse (key, 64); };
		std::unique_ptr<uint8_t, decltype (cleanse)> cleanup (m_ExpandedPrivateKey, cleanse);
		if (!Ed25519::ExpandPrivateKey (signingPrivateKey, m_ExpandedPrivateKey)) return;
		auto publicKey = GetEd25519 ()->GeneratePublicKey (m_ExpandedPrivateKey, ctx.get ());
		if (!GetEd25519 ()->EncodePublicKey (publicKey, m_PublicKeyEncoded, ctx.get ())) return;
		if (signingPublicKey && CRYPTO_memcmp (m_PublicKeyEncoded, signingPublicKey, EDDSA25519_PUBLIC_KEY_LENGTH))
		{
			// Historical keys cleared scalar bit 253. Accept that encoding
			// only when its derived public key matches the supplied pair.
			m_ExpandedPrivateKey[EDDSA25519_PRIVATE_KEY_LENGTH - 1] &= 0xDF;
			publicKey = GetEd25519 ()->GeneratePublicKey (m_ExpandedPrivateKey, ctx.get ());
			if (!GetEd25519 ()->EncodePublicKey (publicKey, m_PublicKeyEncoded, ctx.get ())) return;
			if (CRYPTO_memcmp (m_PublicKeyEncoded, signingPublicKey, EDDSA25519_PUBLIC_KEY_LENGTH))
			{
				OPENSSL_cleanse (m_PublicKeyEncoded, sizeof (m_PublicKeyEncoded));
				return;
			}
		}
		m_Valid = true;
		(void)cleanup.release ();
	}

	EDDSA25519SignerCompat::~EDDSA25519SignerCompat ()
	{
		// The expanded private scalar is key material; do not leave it in the
		// heap block that the fallback signer occupied.
		OPENSSL_cleanse (m_ExpandedPrivateKey, sizeof (m_ExpandedPrivateKey));
	}

	bool EDDSA25519SignerCompat::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!signature) return false;
		if (len < 0 || (!buf && len))
		{
			memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
			return false;
		}
		if (!m_Valid)
		{
			memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
			return false;
		}
		return GetEd25519 ()->Sign (m_ExpandedPrivateKey, m_PublicKeyEncoded, buf, len, signature);
	}

	EDDSA25519Signer::EDDSA25519Signer (const uint8_t * signingPrivateKey, const uint8_t * signingPublicKey)
		: m_Pkey (nullptr)
		, m_Fallback (nullptr)
	{
		if (!signingPrivateKey)
		{
			LogPrint (eLogError, "EdDSA private key is not set");
			return;
		}
		m_Pkey.reset (
			EVP_PKEY_new_raw_private_key (EVP_PKEY_ED25519, NULL, signingPrivateKey, EDDSA25519_PRIVATE_KEY_LENGTH));
		if (!m_Pkey)
		{
			if (signingPublicKey)
			{
				// The compatibility signer does not depend on the provider and
				// can still validate the private/public key pair.
				auto fallback = std::make_unique<EDDSA25519SignerCompat> (signingPrivateKey, signingPublicKey);
				if (fallback->IsValid ()) m_Fallback = std::move (fallback);
				return;
			}
			LogPrint (eLogError, "EdDSA can't create private key");
			return;
		}
		uint8_t publicKey[EDDSA25519_PUBLIC_KEY_LENGTH] = { };
		size_t len = EDDSA25519_PUBLIC_KEY_LENGTH;
		bool havePublicKey
			= EVP_PKEY_get_raw_public_key (m_Pkey.get (), publicKey, &len) == 1 && len == EDDSA25519_PUBLIC_KEY_LENGTH;
		if (signingPublicKey && (!havePublicKey || memcmp (publicKey, signingPublicKey, EDDSA25519_PUBLIC_KEY_LENGTH)))
		{
			LogPrint (eLogWarning, "EdDSA public key mismatch. Fallback");
			auto fallback = std::make_unique<EDDSA25519SignerCompat> (signingPrivateKey, signingPublicKey);
			if (fallback->IsValid ()) m_Fallback = std::move (fallback);
			m_Pkey.reset ();
		}
		else if (!havePublicKey)
		{
			m_Pkey.reset ();
			LogPrint (eLogWarning, "EdDSA can't read the public key from the private key");
		}
	}

	EDDSA25519Signer::~EDDSA25519Signer () = default;

	bool EDDSA25519Signer::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!signature) return false;
		if (len < 0 || (!buf && len))
		{
			memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
			return false;
		}
		if (m_Fallback)
			return m_Fallback->Sign (buf, len, signature);
		else if (m_Pkey)
		{
			MDCtxPtr ctx (EVP_MD_CTX_new ());
			size_t l = EDDSA25519_SIGNATURE_LENGTH;
			uint8_t sig[EDDSA25519_SIGNATURE_LENGTH] = { }; // openssl issue #7232
			bool ok = ctx && EVP_DigestSignInit (ctx.get (), NULL, NULL, NULL, m_Pkey.get ()) == 1
				&& EVP_DigestSign (ctx.get (), sig, &l, buf, len) == 1 && l == sizeof (sig);
			if (ok)
				memcpy (signature, sig, sizeof (sig));
			else
			{
				memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
				LogPrint (eLogError, "EdDSA signing failed");
			}
			OPENSSL_cleanse (sig, sizeof (sig));
			return ok;
		}
		else
		{
			memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
			LogPrint (eLogError, "EdDSA signing key is not set");
			return false;
		}
	}

	bool EDDSA25519phVerifier::Verify (const uint8_t * buf, size_t len, const uint8_t * signature) const
	{
		if (!signature) return false;
		auto pkey = GetPkey ();
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		// Java SigType 8 uses EdDSAEngine over the supplied bytes; it does
		// not apply RFC 8032 dom2/prehash. Use the same plain Ed25519
		// primitive as SigType 7. (SU3 callers prehash the payload
		// themselves.)
		return pkey && ctx && EVP_DigestVerifyInit (ctx.get (), nullptr, nullptr, nullptr, pkey) == 1
			&& EVP_DigestVerify (ctx.get (), signature, 64, buf, len) == 1;
	}

	EDDSA25519phSigner::EDDSA25519phSigner (const uint8_t * signingPrivateKey, const uint8_t * signingPublicKey)
		: EDDSA25519Signer (signingPrivateKey, signingPublicKey)
	{
	}

	bool EDDSA25519phSigner::Sign (const uint8_t * buf, int len, uint8_t * signature) const
	{
		if (!signature) return false;
		if (len < 0 || (!buf && len))
		{
			memset (signature, 0, EDDSA25519_SIGNATURE_LENGTH);
			return false;
		}
		auto pkey = GetPkey ();
		MDCtxPtr ctx (EVP_MD_CTX_new ());
		size_t l = 64;
		uint8_t sig[64] = { };
		bool ok = pkey && ctx && len >= 0 && EVP_DigestSignInit (ctx.get (), nullptr, nullptr, nullptr, pkey) == 1
			&& EVP_DigestSign (ctx.get (), sig, &l, buf, len) == 1 && l == sizeof (sig);
		if (ok)
			memcpy (signature, sig, sizeof (sig));
		else
		{
			memset (signature, 0, sizeof (sig));
			LogPrint (eLogError, "Ed25519ph-compatible signing failed");
		}
		OPENSSL_cleanse (sig, sizeof (sig));
		return ok;
	}
}
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test signature identity hardening.
 *
 * Checks identity and signature encodings: P-521 certificate sizes and
 * DER bounds, Ed25519 excess-data rejection, malformed identities, RSA
 * wire lengths and Java-compatible raw RSA verification, and
 * private-key round trips, all by in-process verification.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <limits>
#include <vector>

#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/opensslv.h>
#ifndef LIBRESSL_VERSION_NUMBER
#include <openssl/core_names.h>
#endif
#include "I2PEndian.h"
#include "Identity.h"
#include "Signature.h"

namespace
{
const uint8_t TEST_MESSAGE[37] = { 0x49, 0x32, 0x50, 0x20, 0x69, 0x64, 0x65, 0x6e, 0x74, 0x69, 0x74, 0x79, 0x20, 0x68,
	0x61, 0x72, 0x64, 0x65, 0x6e, 0x69, 0x6e, 0x67, 0x20, 0x76, 0x65, 0x63, 0x74, 0x6f, 0x72, 0x20, 0x62, 0x79, 0x74,
	0x65, 0x73, 0x21, 0x21 };

void PutCertificate (uint8_t * buf, uint8_t type, uint16_t payloadLen)
{
	buf[i2p::data::DEFAULT_IDENTITY_SIZE - 3] = type;
	htobe16buf (buf + i2p::data::DEFAULT_IDENTITY_SIZE - 2, payloadLen);
}

void TestP521ExcessSigningKey ()
{
	using namespace i2p::data;
	using namespace i2p::crypto;

	uint8_t priv[ECDSAP521_KEY_LENGTH / 2];
	uint8_t pub[ECDSAP521_KEY_LENGTH];
	assert (CreateECDSAP521RandomKeys (priv, pub));

	// 12-byte key certificate: 4-byte header, 4 bytes of P-521 excess
	// signing key and 4 unused crypto-key bytes. The extended part
	// therefore
	// lives in m_ExtendedBufferPtr rather than the 8-byte inline buffer.
	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 12> buffer { };
	memcpy (buffer.data () + 256, pub, 128);
	PutCertificate (buffer.data (), CERTIFICATE_TYPE_KEY, 12);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_ECDSA_SHA512_P521);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	memcpy (buffer.data () + DEFAULT_IDENTITY_SIZE + 4, pub + 128, 4);

	IdentityEx identity (buffer.data (), buffer.size ());
	assert (identity.IsValid ());
	assert (identity.GetFullLen () == buffer.size ());
	assert (identity.GetSigningKeyType () == SIGNING_KEY_TYPE_ECDSA_SHA512_P521);
	assert (identity.GetCryptoKeyType () == CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (identity.GetSigningPublicKeyLen () == ECDSAP521_KEY_LENGTH);
	assert (identity.GetSignatureLen () == ECDSAP521_KEY_LENGTH);

	uint8_t signature[ECDSAP521_KEY_LENGTH];
	ECDSAP521Signer signer (priv);
	signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature);
	assert (identity.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature));

	// The old reader accepted five-byte P-521 certificates and copied four
	// excess bytes from an uninitialised part of the inline buffer.
	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 6> truncated { };
	memcpy (truncated.data () + 256, pub, 128);
	PutCertificate (truncated.data (), CERTIFICATE_TYPE_KEY, 5);
	htobe16buf (truncated.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_ECDSA_SHA512_P521);
	htobe16buf (truncated.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ELGAMAL);
	htobe16buf (truncated.data () + DEFAULT_IDENTITY_SIZE + 4, pub[128]);

	IdentityEx incomplete (truncated.data (), truncated.size ());
	assert (!incomplete.IsValid ());
	assert (incomplete.GetFullLen () == 0);
	assert (!incomplete.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature));
}

void TestP521DerSignatureBounds ()
{
	using namespace i2p::crypto;

	uint8_t priv[ECDSAP521_KEY_LENGTH / 2];
	uint8_t pub[ECDSAP521_KEY_LENGTH];
	assert (CreateECDSAP521RandomKeys (priv, pub));

	ECDSAP521Verifier verifier;
	verifier.SetPublicKey (pub);

	// Two high-bit 66-byte integers encode to a 141-byte DER SEQUENCE.
	// The old fixed keyLen + 8 (= 140) buffer was written past its end.
	uint8_t oversized[ECDSAP521_KEY_LENGTH];
	memset (oversized, 0xFF, sizeof (oversized));
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), oversized));

	// The exact-size encoder must still accept a valid signature.
	ECDSAP521Signer signer (priv);
	uint8_t signature[ECDSAP521_KEY_LENGTH] = { };
	signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature);
	assert (verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature));
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE) - 1, signature));
}

void TestKeyCertificateExcessData ()
{
	using namespace i2p::data;

	// Ed25519 requires no excess signing data. Java's
	// SigningPublicKey.toTypedKey() rejects excess data when the crypto
	// type is ElGamal; accepting it would make two different identities
	// hash the same key layout ambiguously.
	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 5> excess { };
	PutCertificate (excess.data (), CERTIFICATE_TYPE_KEY, 5);
	htobe16buf (excess.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	htobe16buf (excess.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ELGAMAL);

	IdentityEx rejected (excess.data (), excess.size ());
	assert (!rejected.IsValid ());
	assert (rejected.GetFullLen () == 0);

	// The canonical four-byte certificate remains accepted.
	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 4> canonical { };
	PutCertificate (canonical.data (), CERTIFICATE_TYPE_KEY, 4);
	htobe16buf (canonical.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	htobe16buf (canonical.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ELGAMAL);

	IdentityEx accepted (canonical.data (), canonical.size ());
	assert (accepted.IsValid ());
	assert (accepted.GetFullLen () == canonical.size ());
	assert (accepted.GetSigningKeyType () == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	assert (accepted.GetSigningPublicKeyLen () == i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
	assert (accepted.GetSigningPrivateKeyLen () == i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH);
	assert (accepted.GetSignatureLen () == i2p::crypto::EDDSA25519_SIGNATURE_LENGTH);
}

void TestMalformedIdentityIsNotValid ()
{
	using namespace i2p::data;

	std::array<uint8_t, DEFAULT_IDENTITY_SIZE - 1> shortBuffer { };
	IdentityEx tooShort (shortBuffer.data (), shortBuffer.size ());
	assert (!tooShort.IsValid ());
	assert (tooShort.GetFullLen () == 0);

	std::array<uint8_t, DEFAULT_IDENTITY_SIZE> nullCertificate { };
	IdentityEx dsa (nullCertificate.data (), nullCertificate.size ());
	assert (dsa.IsValid ());
	assert (dsa.GetFullLen () == DEFAULT_IDENTITY_SIZE);
	assert (dsa.GetSigningKeyType () == SIGNING_KEY_TYPE_DSA_SHA1);
	assert (dsa.GetCryptoKeyType () == CRYPTO_KEY_TYPE_ELGAMAL);
}

void TestRsaWireLengths ()
{
	using namespace i2p::data;

	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 132> buffer { };
	PutCertificate (buffer.data (), CERTIFICATE_TYPE_KEY, 132);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_RSA_SHA256_2048);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ELGAMAL);

	IdentityEx identity (buffer.data (), buffer.size ());
	assert (identity.IsValid ());
	assert (identity.GetFullLen () == buffer.size ());
	assert (identity.IsRSA ());
	assert (identity.GetSigningPublicKeyLen () == 256);
	assert (identity.GetSigningPrivateKeyLen () == 512);
	assert (identity.GetSignatureLen () == 256);
	// A zero modulus is not a usable RSA key, so verification fails
	// closed.
	assert (!identity.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), buffer.data ()));

	uint8_t priv[512] { };
	uint8_t pub[256] { };
	assert (PrivateKeys::GenerateSigningKeyPair (SIGNING_KEY_TYPE_RSA_SHA256_2048, priv, pub));
	i2p::crypto::RSASigner signer (256, EVP_sha256 (), priv);
	i2p::crypto::RSAVerifier verifier (256, EVP_sha256 (), i2p::crypto::RSASignatureMode::DigestInfo);
	verifier.SetPublicKey (pub);
	std::array<uint8_t, 256> signature { };
	assert (signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data ()));
	assert (verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data ()));
}

void TestPrivateKeysRoundTrip (i2p::data::SigningKeyType type)
{
	using namespace i2p::data;

	auto keys = PrivateKeys::CreateRandomKeys (type);
	assert (keys.GetPublic ());
	std::vector<uint8_t> buffer (keys.GetFullLen ());
	assert (buffer.size () > DEFAULT_IDENTITY_SIZE);
	assert (keys.ToBuffer (buffer.data (), buffer.size ()) == buffer.size ());

	PrivateKeys parsed;
	assert (parsed.FromBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	assert (parsed.GetPublic ()->GetIdentHash () == keys.GetPublic ()->GetIdentHash ());

	uint8_t signature[i2p::crypto::EDDSA25519_SIGNATURE_LENGTH];
	parsed.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature);
	assert (parsed.GetPublic ()->Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature));

	// Keep the complete public identity and file shape, but corrupt the
	// signing seed. A parser must reject the mismatched pair and revoke
	// the previously usable parsed identity as well as its signer.
	auto corrupted = buffer;
	assert (!keys.IsOfflineSignature () && keys.GetB33OfflineKeys ().GetLen () == 0);
	const auto signingOffset = buffer.size () - keys.GetPublic ()->GetSigningPrivateKeyLen ();
	assert (signingOffset < corrupted.size ());
	corrupted[signingOffset] ^= 0x01;
	assert (parsed.FromBuffer (corrupted.data (), corrupted.size ()) == 0);
	assert (!parsed.GetPublic ());
	assert (parsed.FromBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	parsed.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature);
	assert (parsed.GetPublic ()->Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature));

	// Truncating the signing private key must fail the parse and leave no
	// half-initialised public identity behind.
	assert (parsed.FromBuffer (buffer.data (), buffer.size () - 1) == 0);
	assert (!parsed.GetPublic ());
}

void TestVerifiedSigning ()
{
	using namespace i2p::data;
	using namespace i2p::crypto;
	// A nonzero partial provider write must never escape scratch.
	struct FailedSigner final : Signer
	{
		size_t SignatureSize () const override { return EDDSA25519_SIGNATURE_LENGTH; }
		bool providerSuccess = false;
		bool Sign (const uint8_t *, int, uint8_t * signature) const override
		{
			signature[0] = 1;
			return providerSuccess;
		}
	};
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	std::array<uint8_t, EDDSA25519_SIGNATURE_LENGTH> output { };
	output.fill (0xa5);
	const auto unchanged = output;
	EDDSA25519Verifier verifier;
	verifier.SetPublicKey (keys.GetPublic ()->GetSigningPublicKeyBuffer ());
	FailedSigner signer;
	auto failed = signer.SignVerified (TEST_MESSAGE, output, verifier);
	assert (!failed && failed.error () == SigningError::ProviderFailed && output == unchanged);
	signer.providerSuccess = true;
	auto rejected = signer.SignVerified (TEST_MESSAGE, output, verifier);
	assert (!rejected && rejected.error () == SigningError::VerificationFailed && output == unchanged);
	assert (!PrivateKeys ().SignVerified (TEST_MESSAGE, output) && output == unchanged);
	assert (!keys.SignVerified (TEST_MESSAGE, std::span (output).first (63)) && output == unchanged);
	memcpy (output.data (), TEST_MESSAGE, sizeof (TEST_MESSAGE));
	assert (keys.SignVerified (std::span (output).first (sizeof (TEST_MESSAGE)), output));
	assert (verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ()));

	// A transient signature must verify against the authorized key,
	// even when its size differs from the destination signature.
	auto offline = keys.CreateOfflineKeys (SIGNING_KEY_TYPE_ECDSA_SHA384_P384, UINT32_MAX);
	assert (offline.IsOfflineSignature () && offline.GetSignatureLen () == ECDSAP384_KEY_LENGTH);
	assert (!offline.SignVerified (TEST_MESSAGE, output));
	std::array<uint8_t, ECDSAP384_KEY_LENGTH> transient { };
	assert (offline.SignVerified (TEST_MESSAGE, transient));
	ECDSAP384Verifier temporary;
	temporary.SetPublicKey (offline.GetOfflineSignature ().data () + OFFLINE_SIGNATURE_HEADER_LENGTH);
	assert (temporary.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), transient.data ()));
	auto expired = keys.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, 1);
	assert (expired.IsOfflineSignature () && !expired.SignVerified (TEST_MESSAGE, output));
}

void TestEddsaFallbackPairValidation ()
{
	using namespace i2p::crypto;
	std::array<uint8_t, EDDSA25519_PRIVATE_KEY_LENGTH> priv { };
	std::array<uint8_t, 64> expanded { };
	// Select a deterministic seed whose modern scalar has bit 253 set,
	// so the historical correction must change the derived public key.
	bool found = false;
	for (unsigned seed = 0; seed < 256; ++seed)
	{
		priv[0] = static_cast<uint8_t> (seed);
		assert (Ed25519::ExpandPrivateKey (priv.data (), expanded.data ()));
		if (expanded[31] & 0x20)
		{
			found = true;
			break;
		}
	}
	assert (found);
	std::unique_ptr<BN_CTX, decltype (&BN_CTX_free)> ctx (BN_CTX_new (), BN_CTX_free);
	assert (ctx);
	std::array<uint8_t, EDDSA25519_PUBLIC_KEY_LENGTH> modern, legacy;
	auto point = GetEd25519 ()->GeneratePublicKey (expanded.data (), ctx.get ());
	assert (GetEd25519 ()->EncodePublicKey (point, modern.data (), ctx.get ()));
	expanded[31] &= 0xDF;
	point = GetEd25519 ()->GeneratePublicKey (expanded.data (), ctx.get ());
	assert (GetEd25519 ()->EncodePublicKey (point, legacy.data (), ctx.get ()));
	assert (modern != legacy);
	OPENSSL_cleanse (expanded.data (), expanded.size ());

	for (const auto & pub : { modern, legacy })
	{
		EDDSA25519SignerCompat compat (priv.data (), pub.data ());
		EDDSA25519Signer signer (priv.data (), pub.data ());
		assert (compat.IsValid () && signer.IsValid ());
		std::array<uint8_t, EDDSA25519_SIGNATURE_LENGTH> first, second;
		compat.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), first.data ());
		signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), second.data ());
		assert (first == second);
		EDDSA25519Verifier verifier;
		verifier.SetPublicKey (pub.data ());
		assert (verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), second.data ()));
	}
	// The candidate must match neither supported scalar encoding.
	auto mismatched = modern;
	mismatched[0] ^= 0x01;
	if (mismatched == legacy) mismatched[1] ^= 0x01;
	EDDSA25519SignerCompat compat (priv.data (), mismatched.data ());
	EDDSA25519Signer signer (priv.data (), mismatched.data ());
	assert (!compat.IsValid () && !signer.IsValid ());
	std::array<uint8_t, EDDSA25519_SIGNATURE_LENGTH> output;
	output.fill (0xA5);
	compat.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ());
	for (auto byte : output) assert (byte == 0);
	output.fill (0xA5);
	signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ());
	for (auto byte : output) assert (byte == 0);
	EDDSA25519phSigner ph (priv.data (), modern.data ());
	assert (ph.IsValid ());
	ph.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ());
	EDDSA25519phVerifier phVerifier;
	phVerifier.SetPublicKey (modern.data ());
	assert (phVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ()));
	for (const auto & rejected : { mismatched, legacy })
	{
		EDDSA25519phSigner invalidPh (priv.data (), rejected.data ());
		assert (!invalidPh.IsValid ());
		// Readiness must reject the fallback even through a base reference.
		const EDDSA25519Signer & base = invalidPh;
		assert (!base.IsValid ());
		output.fill (0xA5);
		invalidPh.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ());
		for (auto byte : output) assert (byte == 0);
	}
	EDDSA25519SignerCompat missing (nullptr, modern.data ());
	assert (!missing.IsValid ());
	assert (!i2p::data::PrivateKeys::CreateSigner (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, nullptr));
	assert (!i2p::data::PrivateKeys::CreateSigner (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph, nullptr));
	assert (!i2p::data::PrivateKeys::CreateSigner (i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr));
	OPENSSL_cleanse (priv.data (), priv.size ());
}

// Produce an RSA-2048 modulus and a Java-compatible raw PKCS#1 v1.5
// signature: SHA-256 of the message, then the raw private operation
// over the 32-byte digest (NONEwithRSA), with no DigestInfo wrapper.
void CreateRsaRawTestSignature (std::array<uint8_t, 256> & modulus, std::array<uint8_t, 256> & signature)
{
	using namespace i2p::crypto;

	BIGNUM *n = nullptr, *d = nullptr;
#ifndef LIBRESSL_VERSION_NUMBER
	EVP_PKEY_CTX * keygen = EVP_PKEY_CTX_new_from_name (nullptr, "RSA", nullptr);
	assert (keygen);
	EVP_PKEY * pkey = nullptr;
	assert (EVP_PKEY_keygen_init (keygen) > 0);
	assert (EVP_PKEY_CTX_set_rsa_keygen_bits (keygen, 2048) > 0);
	assert (EVP_PKEY_keygen (keygen, &pkey) > 0);
	EVP_PKEY_CTX_free (keygen);
	assert (EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_RSA_N, &n) == 1);
	assert (EVP_PKEY_get_bn_param (pkey, OSSL_PKEY_PARAM_RSA_D, &d) == 1);
#else
	RSA * rsa = RSA_new ();
	assert (rsa);
	BIGNUM * e = BN_new ();
	assert (e && BN_set_word (e, 65537) == 1);
	assert (RSA_generate_key_ex (rsa, 2048, e, nullptr) == 1);
	BN_free (e);
	const BIGNUM *rawN = nullptr, *rawD = nullptr, *rawE = nullptr;
	RSA_get0_key (rsa, &rawN, &rawE, &rawD);
	n = BN_dup (rawN);
	d = BN_dup (rawD);
	assert (n && d);
#endif
	assert (bn2buf (n, modulus.data (), modulus.size ()));

	uint8_t digest[32];
	SHA256 (TEST_MESSAGE, sizeof (TEST_MESSAGE), digest);
	constexpr int encodedSize = 256;
	std::array<uint8_t, encodedSize> encoded { };
	encoded[0] = 0;
	encoded[1] = 1; // PKCS#1 v1.5 block type 1
	memset (encoded.data () + 2, 0xFF, encoded.size () - 2 - 1 - sizeof (digest));
	encoded[encoded.size () - 1 - sizeof (digest)] = 0;
	memcpy (encoded.data () + encoded.size () - sizeof (digest), digest, sizeof (digest));

	BN_CTX * ctx = BN_CTX_new ();
	BIGNUM * message = BN_bin2bn (encoded.data (), encodedSize, nullptr);
	BIGNUM * raw = BN_new ();
	assert (ctx && message && raw);
	assert (BN_mod_exp (raw, message, d, n, ctx) == 1);
	assert (bn2buf (raw, signature.data (), signature.size ()));

	BN_free (raw);
	BN_free (message);
	BN_CTX_free (ctx);
	BN_free (n);
	BN_free (d);
#ifndef LIBRESSL_VERSION_NUMBER
	EVP_PKEY_free (pkey);
#else
	RSA_free (rsa);
#endif
}

void TestInvalidSignatureParameters ()
{
	using namespace i2p::crypto;
	// Tiny buffers make any read/clear before parameter rejection visible
	// to sanitizers. Invalid sizes do not grant authority over more bytes.
	uint8_t tiny = 0xA5;
	constexpr size_t largest = std::numeric_limits<size_t>::max ();
	for (size_t length : { size_t (0), size_t (1), size_t (255), size_t (257), size_t (513), largest })
	{
		RSAVerifier verifier (length, EVP_sha256 ());
		assert (verifier.GetPublicKeyLen () == 0);
		assert (verifier.GetSignatureLen () == 0);
		assert (verifier.GetPrivateKeyLen () == 0);
		verifier.SetPublicKey (&tiny);
		assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
	}
	RSAVerifier missingHash (256, nullptr);
	missingHash.SetPublicKey (&tiny);
	assert (missingHash.GetPublicKeyLen () == 0);
	assert (!missingHash.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
	for (size_t length : { size_t (256), size_t (384), size_t (512) })
	{
		RSAVerifier verifier (length, EVP_sha256 ());
		assert (verifier.GetPublicKeyLen () == length);
		assert (verifier.GetPrivateKeyLen () == 2 * length);
	}

	for (size_t length : { size_t (0), size_t (1), size_t (63), size_t (65), ECDSAP384_KEY_LENGTH, largest })
	{
		assert (!CreateECDSARandomKeys (NID_X9_62_prime256v1, length, &tiny, &tiny));
		assert (tiny == 0xA5);
#ifndef LIBRESSL_VERSION_NUMBER
		ECDSAVerifier verifier (NID_X9_62_prime256v1, length, EVP_sha256 ());
		assert (verifier.GetPublicKeyLen () == 0);
		assert (verifier.GetSignatureLen () == 0);
		verifier.SetPublicKey (&tiny);
		assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
		ECDSASigner signer (NID_X9_62_prime256v1, length, EVP_sha256 (), &tiny);
		signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny);
		assert (tiny == 0xA5);
#endif
	}
	assert (!CreateECDSARandomKeys (NID_undef, ECDSAP256_KEY_LENGTH, &tiny, &tiny));
	assert (tiny == 0xA5);
#ifndef LIBRESSL_VERSION_NUMBER
	ECDSAVerifier missingDigest (NID_X9_62_prime256v1, ECDSAP256_KEY_LENGTH, nullptr);
	missingDigest.SetPublicKey (&tiny);
	assert (missingDigest.GetPublicKeyLen () == 0);
	assert (!missingDigest.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
	ECDSASigner missingSignerDigest (NID_X9_62_prime256v1, ECDSAP256_KEY_LENGTH, nullptr, &tiny);
	missingSignerDigest.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny);
	assert (tiny == 0xA5);
	ECDSAVerifier invalidCurve (NID_undef, ECDSAP256_KEY_LENGTH, EVP_sha256 ());
	invalidCurve.SetPublicKey (&tiny);
	assert (invalidCurve.GetPublicKeyLen () == 0);
	assert (!invalidCurve.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
#endif
}

void TestRsaRawSignatureVerification ()
{
	using namespace i2p::data;
	using namespace i2p::crypto;

	std::array<uint8_t, 256> modulus { };
	std::array<uint8_t, 256> signature { };
	CreateRsaRawTestSignature (modulus, signature);

	// The legacy-compatible verifier consumes a raw digest signature, not
	// SHA256withRSA over the message (which would hash twice).
	RSAVerifier verifier (modulus.size (), EVP_sha256 ());
	assert (verifier.GetPublicKeyLen () == modulus.size ());
	assert (verifier.GetSignatureLen () == modulus.size ());
	verifier.SetPublicKey (modulus.data ());
	assert (verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data ()));
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE) - 1, signature.data ()));
	auto tampered = signature;
	tampered[tampered.size () - 1] ^= 0x01;
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), tampered.data ()));

	// Same key in an I2P identity certificate: 128 modulus bytes in the
	// standard identity, the remainder in the extended key certificate.
	constexpr size_t excess = 256 - 128;
	std::array<uint8_t, DEFAULT_IDENTITY_SIZE + 4 + excess> buffer { };
	PutCertificate (buffer.data (), CERTIFICATE_TYPE_KEY, 4 + excess);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE, SIGNING_KEY_TYPE_RSA_SHA256_2048);
	htobe16buf (buffer.data () + DEFAULT_IDENTITY_SIZE + 2, CRYPTO_KEY_TYPE_ELGAMAL);
	memcpy (buffer.data () + 256, modulus.data (), 128);
	memcpy (buffer.data () + DEFAULT_IDENTITY_SIZE + 4, modulus.data () + 128, excess);

	IdentityEx identity (buffer.data (), buffer.size ());
	assert (identity.IsValid ());
	assert (identity.IsRSA ());
	assert (identity.GetSigningKeyType () == SIGNING_KEY_TYPE_RSA_SHA256_2048);
	assert (identity.GetSigningPublicKeyLen () == 256);
	assert (identity.GetSigningPrivateKeyLen () == 512); // n || d
	assert (identity.GetSignatureLen () == 256);
	// Identity default verification is Java byte[] DigestInfo mode, so the
	// raw prehashed bytes require an explicit RawDigest selection.
	assert (!identity.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data ()));
	assert (identity.Verify (
		TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data (), i2p::crypto::RSASignatureMode::RawDigest));
	assert (!identity.Verify (
		TEST_MESSAGE, sizeof (TEST_MESSAGE), tampered.data (), i2p::crypto::RSASignatureMode::RawDigest));
}
} // namespace

int main ()
{
	TestP521ExcessSigningKey ();
	TestP521DerSignatureBounds ();
	TestKeyCertificateExcessData ();
	TestMalformedIdentityIsNotValid ();
	TestRsaWireLengths ();
	TestPrivateKeysRoundTrip (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	TestPrivateKeysRoundTrip (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519ph);
	TestEddsaFallbackPairValidation ();
	TestVerifiedSigning ();
	TestInvalidSignatureParameters ();
	TestRsaRawSignatureVerification ();
	return 0;
}

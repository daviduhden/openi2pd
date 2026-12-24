/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test RSA identity.
 *
 * Exercises RSA SigTypes 4/5/6 (2048/3072/4096-bit, public exponent
 * 65537): key generation in the Java n||d private-key layout, both
 * Java 2.14.1 PKCS#1 v1.5 modes (SHA*withRSA DigestInfo for byte[]
 * callers and raw NONEwithRSA over a prehashed digest for SU3/hash
 * callers), explicit wrong-mode rejection, identity certificate
 * serialization/round-trip and corrupt private-key rejection. No
 * network, storage or external provider is used.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>

#include "I2PEndian.h"
#include "Identity.h"
#include "Signature.h"

namespace
{
constexpr uint8_t TEST_MESSAGE[] = { 0x49, 0x32, 0x50, 0x20, 0x52, 0x53, 0x41, 0x20, 0x69, 0x64, 0x65, 0x6e, 0x74,
	0x69, 0x74, 0x79, 0x20, 0x73, 0x69, 0x67, 0x6e, 0x69, 0x6e, 0x67, 0x20, 0x76, 0x65, 0x63, 0x74, 0x6f, 0x72 };

struct RsaType
{
	i2p::data::SigningKeyType type;
	size_t keyLen;
	size_t digestLen;
	const EVP_MD * (*hash) ();
};

constexpr std::array<RsaType, 3> RSA_TYPES { {
	{ i2p::data::SIGNING_KEY_TYPE_RSA_SHA256_2048, 256, 32, EVP_sha256 },
	{ i2p::data::SIGNING_KEY_TYPE_RSA_SHA384_3072, 384, 48, EVP_sha384 },
	{ i2p::data::SIGNING_KEY_TYPE_RSA_SHA512_4096, 512, 64, EVP_sha512 },
} };

std::vector<uint8_t> DigestOf (const EVP_MD * hash, size_t digestLen)
{
	std::vector<uint8_t> digest (digestLen);
	unsigned int length = 0;
	assert (EVP_Digest (TEST_MESSAGE, sizeof (TEST_MESSAGE), digest.data (), &length, hash, nullptr) == 1);
	assert (length == digest.size ());
	return digest;
}

std::vector<uint8_t> DigestInfoOf (size_t keyLen, const std::vector<uint8_t> & digest)
{
	// RFC 8017 SHA-256/384/512 DigestInfo prefixes used by Java
	// SHA256withRSA/SHA384withRSA/SHA512withRSA.
	static constexpr uint8_t SHA256_PREFIX[] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65,
		0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
	static constexpr uint8_t SHA384_PREFIX[] = { 0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65,
		0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
	static constexpr uint8_t SHA512_PREFIX[] = { 0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65,
		0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40 };
	const uint8_t * prefix = nullptr;
	size_t prefixLen = 0;
	if (keyLen == 256)
	{
		prefix = SHA256_PREFIX;
		prefixLen = sizeof (SHA256_PREFIX);
	}
	else if (keyLen == 384)
	{
		prefix = SHA384_PREFIX;
		prefixLen = sizeof (SHA384_PREFIX);
	}
	else
	{
		prefix = SHA512_PREFIX;
		prefixLen = sizeof (SHA512_PREFIX);
	}
	std::vector<uint8_t> tail (prefixLen + digest.size ());
	memcpy (tail.data (), prefix, prefixLen);
	if (!digest.empty ())
		memcpy (tail.data () + prefixLen, digest.data (), digest.size ());
	return tail;
}

std::vector<uint8_t> Pkcs1Block (size_t keyLen, const std::vector<uint8_t> & tail)
{
	assert (tail.size () + 11 <= keyLen);
	std::vector<uint8_t> encoded (keyLen, 0);
	encoded[0] = 0;
	encoded[1] = 1; // PKCS#1 v1.5 block type 1
	const size_t padding = keyLen - 3 - tail.size ();
	assert (padding >= 8);
	memset (encoded.data () + 2, 0xff, padding);
	encoded[2 + padding] = 0;
	memcpy (encoded.data () + 3 + padding, tail.data (), tail.size ());
	return encoded;
}

std::vector<uint8_t> RecoverRsaBlock (const uint8_t * modulus, size_t keyLen, const uint8_t * signature)
{
	BIGNUM * n = BN_bin2bn (modulus, static_cast<int> (keyLen), nullptr);
	BIGNUM * s = BN_bin2bn (signature, static_cast<int> (keyLen), nullptr);
	BIGNUM * e = BN_new ();
	BIGNUM * recovered = BN_new ();
	BN_CTX * ctx = BN_CTX_new ();
	assert (n && s && e && recovered && ctx);
	assert (BN_set_word (e, 65537) == 1);
	assert (BN_mod_exp (recovered, s, e, n, ctx) == 1);
	std::vector<uint8_t> block (keyLen);
	assert (i2p::crypto::bn2buf (recovered, block.data (), block.size ()));
	BN_clear_free (recovered);
	BN_free (s);
	BN_free (e);
	BN_free (n);
	BN_CTX_free (ctx);
	return block;
}

void TestRsaKeyRoundTrip (const RsaType & suite)
{
	using namespace i2p::crypto;
	const size_t keyLen = suite.keyLen;
	const EVP_MD * hash = suite.hash ();
	std::vector<uint8_t> priv (2 * keyLen, 0);
	std::vector<uint8_t> pub (keyLen, 0);
	assert (CreateRSARandomKeys (keyLen, priv.data (), pub.data ()));
	assert (pub[0] != 0);
	assert ((pub.back () & 1) == 1);
	assert (memcmp (priv.data (), pub.data (), keyLen) == 0);
	// The private exponent is nonzero material and occupies the second half.
	bool dNonZero = false;
	for (size_t i = keyLen; i < priv.size (); ++i) dNonZero = dNonZero || priv[i] != 0;
	assert (dNonZero);

	const auto digest = DigestOf (hash, suite.digestLen);

	// Java byte[] path: SHA*withRSA PKCS#1 v1.5 DigestInfo. The default
	// RSASigner mode is DigestInfo.
	RSASigner digestSigner (keyLen, hash, priv.data ());
	assert (digestSigner.IsValid ());
	assert (digestSigner.SignatureSize () == keyLen);
	RSAVerifier digestVerifier (keyLen, hash, RSASignatureMode::DigestInfo);
	assert (digestVerifier.GetSignatureLen () == keyLen);
	assert (digestVerifier.GetPrivateKeyLen () == 2 * keyLen);
	digestVerifier.SetPublicKey (pub.data ());
	std::array<uint8_t, 512> digestSig { };
	const std::span digestOut (digestSig.data (), keyLen);
	assert (digestSigner.SignVerified (TEST_MESSAGE, digestOut, digestVerifier).has_value ());
	assert (digestVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), digestSig.data ()));
	const auto expectedDigestBlock = Pkcs1Block (keyLen, DigestInfoOf (keyLen, digest));
	const auto recoveredDigestBlock = RecoverRsaBlock (pub.data (), keyLen, digestSig.data ());
	assert (recoveredDigestBlock == expectedDigestBlock);
	// Raw Sign and SignVerified are deterministic for PKCS#1 v1.5.
	std::array<uint8_t, 512> directSig { };
	assert (digestSigner.Sign (TEST_MESSAGE, static_cast<int> (sizeof (TEST_MESSAGE)), directSig.data ()));
	assert (memcmp (directSig.data (), digestSig.data (), keyLen) == 0);

	// Tampered message/signature must fail.
	auto tamperedMessage = std::array<uint8_t, sizeof (TEST_MESSAGE)> { };
	memcpy (tamperedMessage.data (), TEST_MESSAGE, sizeof (TEST_MESSAGE));
	tamperedMessage[0] ^= 1;
	assert (!digestVerifier.Verify (tamperedMessage.data (), tamperedMessage.size (), digestSig.data ()));
	auto tamperedSig = digestSig;
	tamperedSig[0] ^= 1;
	assert (!digestVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), tamperedSig.data ()));

	// Java hash-operand/SU3 path: NONEwithRSA over the precomputed digest,
	// with no DigestInfo wrapper.
	RSASigner rawSigner (keyLen, hash, priv.data (), RSASignatureMode::RawDigest);
	RSAVerifier rawVerifier (keyLen, hash, RSASignatureMode::RawDigest);
	rawVerifier.SetPublicKey (pub.data ());
	std::array<uint8_t, 512> rawSig { };
	const std::span rawOut (rawSig.data (), keyLen);
	assert (rawSigner.SignVerified (TEST_MESSAGE, rawOut, rawVerifier).has_value ());
	assert (rawVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), rawSig.data ()));
	const auto expectedRawBlock = Pkcs1Block (keyLen, digest);
	assert (RecoverRsaBlock (pub.data (), keyLen, rawSig.data ()) == expectedRawBlock);

	// Strict modes reject the other encoding (wrong mode fails closed).
	assert (!digestVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), rawSig.data ()));
	assert (!rawVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), digestSig.data ()));
	std::array<uint8_t, 512> output { };
	output.fill (0xa5);
	const auto unchanged = output;
	const std::span outputSpan (output.data (), keyLen);
	auto wrongMode = digestSigner.SignVerified (TEST_MESSAGE, outputSpan, rawVerifier);
	assert (!wrongMode && wrongMode.error () == SigningError::VerificationFailed && output == unchanged);
	wrongMode = rawSigner.SignVerified (TEST_MESSAGE, outputSpan, digestVerifier);
	assert (!wrongMode && wrongMode.error () == SigningError::VerificationFailed && output == unchanged);

	// The compatibility default verifier accepts both encodings.
	RSAVerifier legacyVerifier (keyLen, hash);
	legacyVerifier.SetPublicKey (pub.data ());
	assert (legacyVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), digestSig.data ()));
	assert (legacyVerifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), rawSig.data ()));

	// SignVerified rejects wrong output extents without touching output.
	auto badSize = digestSigner.SignVerified (
		TEST_MESSAGE, std::span (output).first (keyLen - 1), digestVerifier);
	assert (!badSize && badSize.error () == SigningError::InvalidSize && output == unchanged);

	// A corrupted private exponent must not produce a published signature;
	// Sign clears its complete declared output extent.
	auto corrupted = priv;
	corrupted[corrupted.size () - 1] ^= 1;
	RSASigner badSigner (keyLen, hash, corrupted.data ());
	std::array<uint8_t, 512> cleared { };
	cleared.fill (0xa5);
	assert (!badSigner.Sign (TEST_MESSAGE, static_cast<int> (sizeof (TEST_MESSAGE)), cleared.data ()));
	for (size_t i = 0; i < keyLen; ++i) assert (cleared[i] == 0);

	OPENSSL_cleanse (priv.data (), priv.size ());
	OPENSSL_cleanse (corrupted.data (), corrupted.size ());
	OPENSSL_cleanse (directSig.data (), directSig.size ());
	OPENSSL_cleanse (digestSig.data (), digestSig.size ());
	OPENSSL_cleanse (rawSig.data (), rawSig.size ());
	OPENSSL_cleanse (cleared.data (), cleared.size ());
}

void TestRsaIdentity (const RsaType & suite)
{
	using namespace i2p::data;
	using namespace i2p::crypto;
	const size_t keyLen = suite.keyLen;
	const EVP_MD * hash = suite.hash ();
	auto keys = PrivateKeys::CreateRandomKeys (suite.type);
	const auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	assert (identity->GetSigningKeyType () == suite.type);
	assert (identity->IsRSA ());
	assert (identity->GetSigningPublicKeyLen () == keyLen);
	assert (identity->GetSignatureLen () == keyLen);
	assert (identity->GetSigningPrivateKeyLen () == 2 * keyLen);
	const size_t identityLen = identity->GetFullLen ();
	assert (identityLen == DEFAULT_IDENTITY_SIZE + 4 + (keyLen - 128));

	std::vector<uint8_t> buffer (keys.GetFullLen ());
	assert (keys.ToBuffer (buffer.data (), buffer.size ()) == buffer.size ());

	// KeyCertificate fields and RSA modulus split (128 bytes in the
	// standard identity, the remainder in the extended certificate).
	const uint8_t * identityBytes = buffer.data ();
	assert (identityBytes[DEFAULT_IDENTITY_SIZE - 3] == CERTIFICATE_TYPE_KEY);
	assert (bufbe16toh (identityBytes + DEFAULT_IDENTITY_SIZE - 2) == 4 + keyLen - 128);
	assert (bufbe16toh (identityBytes + DEFAULT_IDENTITY_SIZE) == suite.type);
	std::vector<uint8_t> wirePublic (keyLen);
	memcpy (wirePublic.data (), identityBytes + 256, 128);
	memcpy (wirePublic.data () + 128, identityBytes + DEFAULT_IDENTITY_SIZE + 4, keyLen - 128);

	// Private key wire layout is n || d at the end of the file.
	const uint8_t * wirePrivate = buffer.data () + buffer.size () - 2 * keyLen;
	assert (memcmp (wirePrivate, wirePublic.data (), keyLen) == 0);
	bool dNonZero = false;
	for (size_t i = keyLen; i < 2 * keyLen; ++i) dNonZero = dNonZero || wirePrivate[i] != 0;
	assert (dNonZero);

	PrivateKeys parsed;
	assert (parsed.FromBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	assert (parsed.GetPublic ());
	assert (parsed.GetPublic ()->GetIdentHash () == identity->GetIdentHash ());
	std::array<uint8_t, 512> signature { };
	const std::span sig (signature.data (), keyLen);
	assert (parsed.SignVerified (TEST_MESSAGE, sig).has_value ());
	assert (identity->Verify (
		TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data (), RSASignatureMode::DigestInfo));
	assert (identity->Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), signature.data ()));
	// A raw signature is a different Java mode and must not verify under
	// the strict DigestInfo mode of the identity.
	RSASigner rawSigner (
		keyLen, hash, parsed.GetSigningPrivateKey (), RSASignatureMode::RawDigest);
	std::array<uint8_t, 512> rawSignature { };
	assert (rawSigner.Sign (TEST_MESSAGE, static_cast<int> (sizeof (TEST_MESSAGE)), rawSignature.data ()));
	assert (!identity->Verify (
		TEST_MESSAGE, sizeof (TEST_MESSAGE), rawSignature.data (), RSASignatureMode::DigestInfo));
	assert (identity->Verify (
		TEST_MESSAGE, sizeof (TEST_MESSAGE), rawSignature.data (), RSASignatureMode::RawDigest));

	// Corrupting the stored private exponent must fail closed on parse and
	// leave no partially usable key object behind.
	auto corrupted = buffer;
	const size_t dOffset = corrupted.size () - 1;
	corrupted[dOffset] ^= 1;
	assert (parsed.FromBuffer (corrupted.data (), corrupted.size ()) == 0);
	assert (!parsed.GetPublic ());
	assert (!parsed.SignVerified (TEST_MESSAGE, sig));

	// A public modulus that no longer matches the stored n||d key must
	// also be rejected rather than installed as a signer.
	auto badPublic = buffer;
	badPublic[256] ^= 0x80;
	assert (parsed.FromBuffer (badPublic.data (), badPublic.size ()) == 0);
	assert (!parsed.GetPublic ());

	// Truncating the signing private key must fail as well.
	assert (parsed.FromBuffer (buffer.data (), buffer.size () - 1) == 0);
	assert (!parsed.GetPublic ());

	OPENSSL_cleanse (buffer.data (), buffer.size ());
	OPENSSL_cleanse (corrupted.data (), corrupted.size ());
	OPENSSL_cleanse (badPublic.data (), badPublic.size ());
	OPENSSL_cleanse (signature.data (), signature.size ());
	OPENSSL_cleanse (rawSignature.data (), rawSignature.size ());
}

void TestRsaInvalidParameters ()
{
	using namespace i2p::crypto;
	uint8_t tiny = 0xa5;
	constexpr size_t largest = std::numeric_limits<size_t>::max ();
	for (size_t keyLen : { size_t (0), size_t (1), size_t (255), size_t (257), size_t (384 + 1), largest })
	{
		RSAVerifier verifier (keyLen, EVP_sha256 ());
		assert (verifier.GetPublicKeyLen () == 0);
		assert (verifier.GetSignatureLen () == 0);
		assert (verifier.GetPrivateKeyLen () == 0);
		verifier.SetPublicKey (&tiny);
		assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
		assert (!CreateRSARandomKeys (keyLen, &tiny, &tiny));
		assert (tiny == 0xa5);
		RSASigner signer (keyLen, EVP_sha256 (), &tiny);
		assert (signer.SignatureSize () == 0);
		assert (!signer.IsValid ());
		assert (!signer.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
		assert (tiny == 0xa5);
	}

	// Null key or missing digest: invalid parameters do not touch caller
	// storage beyond the declared result.
	assert (!CreateRSARandomKeys (256, nullptr, &tiny));
	assert (tiny == 0xa5);
	assert (!CreateRSARandomKeys (256, &tiny, nullptr));
	assert (tiny == 0xa5);
	RSAVerifier missingHash (256, nullptr);
	missingHash.SetPublicKey (&tiny);
	assert (missingHash.GetPublicKeyLen () == 0);
	assert (!missingHash.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), &tiny));
	std::array<uint8_t, 256> output { };
	output.fill (0xa5);
	const auto unchanged = output;
	RSASigner missingHashSigner (256, nullptr, &tiny);
	assert (!missingHashSigner.IsValid ());
	assert (!missingHashSigner.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ()));
	assert (output == unchanged);
	RSASigner missingKey (256, EVP_sha256 (), nullptr);
	assert (missingKey.SignatureSize () == 256);
	assert (!missingKey.IsValid ());
	assert (!missingKey.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ()));
	for (auto byte : output) assert (byte == 0);

	// Signing mode LegacyAny is not a valid signing direction.
	RSASigner ambiguous (256, EVP_sha256 (), &tiny, RSASignatureMode::LegacyAny);
	assert (!ambiguous.IsValid ());
	output.fill (0xa5);
	assert (!ambiguous.Sign (TEST_MESSAGE, sizeof (TEST_MESSAGE), output.data ()));
	assert (output == unchanged);

	// Unsupported public modulus forms are rejected (even / short modulus).
	RSAVerifier verifier (256, EVP_sha256 ());
	std::array<uint8_t, 256> modulus { };
	modulus[0] = 0x80;
	verifier.SetPublicKey (modulus.data ()); // even modulus
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), modulus.data ()));
	modulus[0] = 0; // stripped leading zero no longer fills 256 bytes
	modulus[1] = 0x81;
	verifier.SetPublicKey (modulus.data ());
	assert (!verifier.Verify (TEST_MESSAGE, sizeof (TEST_MESSAGE), modulus.data ()));
}
} // namespace

int main ()
{
	for (const auto & suite : RSA_TYPES) TestRsaKeyRoundTrip (suite);
	for (const auto & suite : RSA_TYPES) TestRsaIdentity (suite);
	TestRsaInvalidParameters ();
	return 0;
}

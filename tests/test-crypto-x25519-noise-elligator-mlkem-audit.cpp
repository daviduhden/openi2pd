/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test crypto x25519 noise elligator mlkem audit.
 *
 * Covers X25519 low-order peers, HKDF/Noise MixKey/MixHash and AEAD
 * nonce behavior, Elligator2 canonical decoding, and ML-KEM/hybrid type
 * mapping, sizes, ownership/reset rules, failure zeroing and round trips.
 * The AEAD wrappers are also exercised
 * from several threads at once because a garlic destination shares one
 * encryptor and one decryptor between all of its sessions.
 *
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>

#include "Crypto.h"
#include "CryptoKey.h"
#include "Elligator.h"
#include "Modern.h"
#include "PostQuantum.h"
#include "SecureBytes.h"

namespace
{
bool IsAllZero (const uint8_t * data, size_t len)
{
	for (size_t i = 0; i < len; ++i)
		if (data[i]) return false;
	return true;
}

[[maybe_unused]] bool IsAllValue (const uint8_t * data, size_t len, uint8_t value)
{
	for (size_t i = 0; i < len; ++i)
		if (data[i] != value) return false;
	return true;
}

void Sha256 (const uint8_t * a, size_t aLen, const uint8_t * b, size_t bLen, uint8_t * out)
{
	EVP_MD_CTX * ctx = EVP_MD_CTX_new ();
	assert (ctx);
	assert (EVP_DigestInit_ex (ctx, EVP_sha256 (), nullptr) == 1);
	if (aLen) assert (EVP_DigestUpdate (ctx, a, aLen) == 1);
	if (bLen) assert (EVP_DigestUpdate (ctx, b, bLen) == 1);
	assert (EVP_DigestFinal_ex (ctx, out, nullptr) == 1);
	EVP_MD_CTX_free (ctx);
}

// RFC 5869 with SHA-256, matching net.i2p.crypto.HKDF and
// SymmetricState.hkdf(). An empty IKM mirrors Java's ZEROLEN
// expand-only path: PRK = HMAC(salt, empty).
void RefHKDF (
	const uint8_t * salt, const uint8_t * ikm, size_t ikmLen, std::string_view info, uint8_t * out, size_t outLen)
{
	uint8_t prk[32];
	unsigned int prkLen = 0;
	const uint8_t empty = 0;
	assert (HMAC (EVP_sha256 (), salt, 32, ikmLen ? ikm : &empty, (int)ikmLen, prk, &prkLen) != nullptr);
	assert (prkLen == 32);

	uint8_t t[32] = { };
	size_t tLen = 0, pos = 0;
	uint8_t counter = 1;
	while (pos < outLen)
	{
		std::vector<uint8_t> data;
		data.insert (data.end (), t, t + tLen);
		data.insert (data.end (), info.begin (), info.end ());
		data.push_back (counter++);
		unsigned int n = 0;
		assert (HMAC (EVP_sha256 (), prk, 32, data.data (), (int)data.size (), t, &n) != nullptr);
		assert (n == 32);
		tLen = 32;
		const size_t copy = std::min<size_t> (32, outLen - pos);
		memcpy (out + pos, t, copy);
		pos += copy;
	}
	OPENSSL_cleanse (prk, sizeof (prk));
	OPENSSL_cleanse (t, sizeof (t));
}

void TestX25519 ()
{
	uint8_t privateA[32], privateB[32];
	i2p::crypto::X25519Keys a, b;
	assert (a.GenerateKeys ());
	assert (b.GenerateKeys ());
	assert (a.HasPrivateKey () && b.HasPrivateKey ());
	assert (!IsAllZero (a.GetPublicKey (), 32));
	assert (!IsAllZero (b.GetPublicKey (), 32));

	uint8_t sharedAB[32], sharedBA[32];
	assert (a.Agree (b.GetPublicKey (), sharedAB));
	assert (b.Agree (a.GetPublicKey (), sharedBA));
	assert (!IsAllZero (sharedAB, 32));
	assert (memcmp (sharedAB, sharedBA, 32) == 0);

	// A low-order peer point must fail and must not leave output behind.
	uint8_t shared[32];
	memset (shared, 0xA5, sizeof (shared));
	uint8_t zero[32] = { };
	assert (!a.Agree (zero, shared));
	assert (IsAllZero (shared, 32));

	uint8_t one[32] = { 1 };
	memset (shared, 0xA5, sizeof (shared));
	assert (!a.Agree (one, shared));
	assert (IsAllZero (shared, 32));

	// Proposal 144 / X25519DH requires the peer's MSB to be clear.
	uint8_t highBit[32];
	memcpy (highBit, b.GetPublicKey (), 32);
	highBit[31] |= 0x80;
	memset (shared, 0xA5, sizeof (shared));
	assert (!a.Agree (highBit, shared));
	assert (IsAllZero (shared, 32));

	// Export/reload must derive the same public key.
	assert (a.GetPrivateKey (privateA));
	assert (b.GetPrivateKey (privateB));
	i2p::crypto::X25519Keys reloaded (privateA, nullptr);
	assert (reloaded.HasPrivateKey ());
	assert (memcmp (reloaded.GetPublicKey (), a.GetPublicKey (), 32) == 0);

	// Check the public half against the imported private key.
	i2p::crypto::X25519Keys matched (privateA, a.GetPublicKey ());
	assert (matched.HasPrivateKey ());
	assert (memcmp (matched.GetPublicKey (), a.GetPublicKey (), 32) == 0);
	assert (matched.Agree (b.GetPublicKey (), shared));
	assert (CRYPTO_memcmp (shared, sharedBA, sizeof (shared)) == 0);
	uint8_t mismatched[32];
	memcpy (mismatched, a.GetPublicKey (), sizeof (mismatched));
	mismatched[0] ^= 0x01;
	i2p::crypto::X25519Keys rejected (privateA, mismatched);
	assert (!rejected.HasPrivateKey ());
	assert (IsAllZero (rejected.GetPublicKey (), 32));
	uint8_t rejectedPrivate[32];
	memset (rejectedPrivate, 0xA5, sizeof (rejectedPrivate));
	assert (!rejected.GetPrivateKey (rejectedPrivate));
	assert (!a.GetPrivateKey (nullptr));
	assert (IsAllZero (rejectedPrivate, 32));
	assert (!rejected.Agree (b.GetPublicKey (), shared));

	// Owning raw provider pointers: copying would double-free, so the type
	// must be move-only.
	static_assert (!std::is_copy_constructible_v<i2p::crypto::X25519Keys>);
	static_assert (!std::is_copy_assignable_v<i2p::crypto::X25519Keys>);
	static_assert (std::is_move_constructible_v<i2p::crypto::X25519Keys>);
	static_assert (std::is_move_assignable_v<i2p::crypto::X25519Keys>);
	{
		i2p::crypto::X25519Keys moved (std::move (matched));
		assert (moved.HasPrivateKey ());
		assert (memcmp (moved.GetPublicKey (), a.GetPublicKey (), 32) == 0);
		assert (!matched.HasPrivateKey ());
		assert (IsAllZero (matched.GetPublicKey (), 32));
		i2p::crypto::X25519Keys assigned;
		assert (assigned.GenerateKeys ());
		assigned = std::move (moved);
		assert (assigned.HasPrivateKey ());
		assert (memcmp (assigned.GetPublicKey (), a.GetPublicKey (), 32) == 0);
		assert (!moved.HasPrivateKey ());
	}

	// Key material replacement must clear a stale Elligator2 ineligibility
	// flag, otherwise pooled keys never try random representatives again.
	a.SetElligatorIneligible ();
	assert (a.IsElligatorIneligible ());
	a.SetPrivateKey (privateA, false);
	assert (!a.IsElligatorIneligible ());

	i2p::crypto::X25519Keys pooled;
	assert (pooled.GenerateKeys ());
	assert (pooled.Agree (b.GetPublicKey (), shared));
	pooled.SetElligatorIneligible ();
	assert (pooled.GenerateKeys ());
	assert (!pooled.IsElligatorIneligible ());
	// The old agreement context must not supply the previous
	// local key after regeneration or raw import.
	assert (pooled.Agree (b.GetPublicKey (), sharedAB));
	assert (b.Agree (pooled.GetPublicKey (), sharedBA));
	assert (CRYPTO_memcmp (sharedAB, sharedBA, sizeof (sharedAB)) == 0);
	assert (CRYPTO_memcmp (sharedAB, shared, sizeof (sharedAB)) != 0);
	pooled.SetPrivateKey (privateA);
	assert (pooled.Agree (b.GetPublicKey (), sharedAB));
	assert (b.Agree (a.GetPublicKey (), sharedBA));
	assert (CRYPTO_memcmp (sharedAB, sharedBA, sizeof (sharedAB)) == 0);
	pooled.SetPrivateKey (nullptr);
	assert (!pooled.HasPrivateKey () && IsAllZero (pooled.GetPublicKey (), 32));
	assert (!pooled.Agree (b.GetPublicKey (), sharedAB));
	assert (IsAllZero (sharedAB, sizeof (sharedAB)));
	OPENSSL_cleanse (privateA, sizeof (privateA));
	OPENSSL_cleanse (privateB, sizeof (privateB));
	OPENSSL_cleanse (shared, sizeof (shared));
	OPENSSL_cleanse (sharedAB, sizeof (sharedAB));
	OPENSSL_cleanse (sharedBA, sizeof (sharedBA));
}

void TestElligator ()
{
	using i2p::crypto::Elligator2;
	Elligator2 el;

	const uint8_t key[32] = { 0x33, 0x95, 0x19, 0x64, 0x00, 0x3c, 0x94, 0x08, 0x78, 0x06, 0x3c, 0xcf, 0xd0, 0x34, 0x8a,
		0xf4, 0x21, 0x50, 0xca, 0x16, 0xd2, 0x64, 0x6f, 0x2c, 0x58, 0x56, 0xe8, 0x33, 0x83, 0x77, 0xd8, 0x80 };
	const uint8_t encodedLowY[32]
		= { 0x28, 0x20, 0xb6, 0xb2, 0x41, 0xe0, 0xf6, 0x8a, 0x6c, 0x4a, 0x7f, 0xee, 0x3d, 0x97, 0x82, 0x28, 0xef, 0x3a,
			  0xe4, 0x55, 0x33, 0xcd, 0x41, 0x0a, 0xa9, 0x1a, 0x41, 0x53, 0x31, 0xd8, 0x61, 0x2d };
	const uint8_t encodedHighY[32]
		= { 0x3c, 0xfb, 0x87, 0xc4, 0x6c, 0x0b, 0x45, 0x75, 0xca, 0x81, 0x75, 0xe0, 0xed, 0x1c, 0x0a, 0xe9, 0xda, 0xe7,
			  0x9d, 0xb7, 0x8d, 0xf8, 0x69, 0x97, 0xc4, 0x84, 0x7b, 0x9f, 0x20, 0xb2, 0x77, 0x18 };

	const uint8_t encoded1[32] = { 0xe7, 0x35, 0x07, 0xd3, 0x8b, 0xae, 0x63, 0x99, 0x2b, 0x3f, 0x57, 0xaa, 0xc4, 0x8c,
		0x0a, 0xbc, 0x14, 0x50, 0x95, 0x89, 0x28, 0x84, 0x57, 0x99, 0x5a, 0x2b, 0x4c, 0xa3, 0x49, 0x0a, 0xa2, 0x07 };
	const uint8_t key1[32] = { 0x1e, 0x8a, 0xff, 0xfe, 0xd6, 0xbf, 0x53, 0xfe, 0x27, 0x1a, 0xd5, 0x72, 0x47, 0x32, 0x62,
		0xde, 0xd8, 0xfa, 0xec, 0x68, 0xe5, 0xe6, 0x7e, 0xf4, 0x5e, 0xbb, 0x82, 0xee, 0xba, 0x52, 0x60, 0x4f };
	const uint8_t encoded2[32] = { 0x95, 0xa1, 0x60, 0x19, 0x04, 0x1d, 0xbe, 0xfe, 0xd9, 0x83, 0x20, 0x48, 0xed, 0xe1,
		0x19, 0x28, 0xd9, 0x03, 0x65, 0xf2, 0x4a, 0x38, 0xaa, 0x7a, 0xef, 0x1b, 0x97, 0xe2, 0x39, 0x54, 0x10, 0x1b };
	const uint8_t key2[32] = { 0x79, 0x4f, 0x05, 0xba, 0x3e, 0x3a, 0x72, 0x95, 0x80, 0x22, 0x46, 0x8c, 0x88, 0x98, 0x1e,
		0x0b, 0xe5, 0x78, 0x2b, 0xe1, 0xe1, 0x14, 0x5c, 0xe2, 0xc3, 0xc6, 0xfd, 0xe1, 0x6d, 0xed, 0x53, 0x63 };
	// Little endian r = (p - 1) / 2 = 2^254 - 10. Java rejects r >=
	// (p-1)/2.
	const uint8_t boundary[32] = { 0xf6, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f };

	uint8_t buf[32];
	assert (el.Encode (key, buf, false, false));
	assert (memcmp (buf, encodedLowY, 32) == 0);
	assert (el.Encode (key, buf, true, false));
	assert (memcmp (buf, encodedHighY, 32) == 0);

	assert (el.Decode (encoded1, buf));
	assert (memcmp (buf, key1, 32) == 0);
	assert (el.Decode (encoded2, buf));
	assert (memcmp (buf, key2, 32) == 0);

	// The high two bits are not part of the representative.
	uint8_t withHighBits[32];
	memcpy (withHighBits, encoded1, 32);
	withHighBits[31] |= 0xC0;
	assert (el.Decode (withHighBits, buf));
	assert (memcmp (buf, key1, 32) == 0);

	assert (!el.Decode (boundary, buf));
	// The representative immediately below the boundary is valid; masking
	// the two high bits must not turn it into the rejected boundary value.
	uint8_t boundaryMinusOne[32];
	memcpy (boundaryMinusOne, boundary, sizeof (boundaryMinusOne));
	boundaryMinusOne[0] = 0xf5;
	assert (el.Decode (boundaryMinusOne, buf));
	uint8_t boundaryHighBits[32];
	memcpy (boundaryHighBits, boundary, sizeof (boundaryHighBits));
	boundaryHighBits[31] |= 0xC0;
	assert (!el.Decode (boundaryHighBits, buf));

	// x = 0 is not invertible. Java forces the non-alternative branch;
	// both
	// choices must produce the same representative and must not crash.
	uint8_t zeroKey[32] = { };
	uint8_t zeroLow[32], zeroHigh[32];
	assert (el.Encode (zeroKey, zeroLow, false, false));
	assert (el.Encode (zeroKey, zeroHigh, true, false));
	assert (memcmp (zeroLow, zeroHigh, 32) == 0);

	// Random sampling: eligibility is a property of the point, so retry
	// with a new key (as Java does) rather than the same point. Every
	// successful representative must decode.
	int successfulRepresentatives = 0;
	for (int attempt = 0; attempt < 64; ++attempt)
	{
		i2p::crypto::X25519Keys keys;
		assert (keys.GenerateKeys ());
		uint8_t encoded[32];
		if (!el.Encode (keys.GetPublicKey (), encoded, false, true)) continue;
		uint8_t decoded[32];
		assert (el.Decode (encoded, decoded));
		assert (memcmp (decoded, keys.GetPublicKey (), 32) == 0);
		++successfulRepresentatives;
	}
	assert (successfulRepresentatives > 0 && "no Elligator2 representative found");
}

void TestHKDFAndNoise ()
{
	static_assert (!std::is_copy_constructible_v<i2p::crypto::HKDFContext>);
	static_assert (!std::is_copy_assignable_v<i2p::crypto::HKDFContext>);
	static_assert (!std::is_move_constructible_v<i2p::crypto::HKDFContext>);
	static_assert (!std::is_move_assignable_v<i2p::crypto::HKDFContext>);
	uint8_t salt[32], ikm[32];
	for (size_t i = 0; i < 32; ++i)
	{
		salt[i] = (uint8_t)i;
		ikm[i] = (uint8_t)(0x40 + i);
	}
	uint8_t out[64], reference[64];
	assert (i2p::crypto::HKDF (salt, ikm, 32, "audit-info", out, sizeof (out)));
	RefHKDF (salt, ikm, 32, "audit-info", reference, sizeof (reference));
	assert (memcmp (out, reference, sizeof (out)) == 0);

	// ZEROLEN key path used by ratchet/tunnel key derivation.
	assert (i2p::crypto::HKDF (salt, nullptr, 0, "zerolen", out, sizeof (out)));
	RefHKDF (salt, nullptr, 0, "zerolen", reference, sizeof (reference));
	assert (memcmp (out, reference, sizeof (out)) == 0);

	// An invalid length does not authorize writes to the destination.
	std::vector<uint8_t> tooLong (255 * 32 + 1, 0xA5);
	assert (!i2p::crypto::HKDF (salt, ikm, 32, "", tooLong.data (), tooLong.size ()));
	for (auto byte : tooLong) assert (byte == 0xA5);
	assert (!i2p::crypto::HKDF (nullptr, ikm, 32, "", out, sizeof (out)));
	assert (IsAllZero (out, sizeof (out)));
	i2p::crypto::HKDFContext reused;
	assert (reused (salt, nullptr, 0, "first", out, sizeof (out)));
	RefHKDF (salt, nullptr, 0, "first", reference, sizeof (reference));
	assert (memcmp (out, reference, sizeof (out)) == 0);
	assert (!reused (salt, nullptr, 1, "invalid", out, sizeof (out)));
	assert (IsAllZero (out, sizeof (out)));
	memset (out, 0xA5, sizeof (out));
	assert (!reused (salt, ikm, static_cast<size_t> (INT_MAX) + 1, {}, out, sizeof (out)));
	assert (IsAllZero (out, sizeof (out)));
	assert (reused (salt, ikm, sizeof (ikm), "", out, sizeof (out)));
	RefHKDF (salt, ikm, sizeof (ikm), "", reference, sizeof (reference));
	assert (memcmp (out, reference, sizeof (out)) == 0);
	assert (reused (salt, nullptr, 0, "second", out, sizeof (out)));
	RefHKDF (salt, nullptr, 0, "second", reference, sizeof (reference));
	assert (memcmp (out, reference, sizeof (out)) == 0);

	uint8_t pub[32];
	for (size_t i = 0; i < 32; ++i) pub[i] = (uint8_t)(i * 3 + 1);

	auto CheckInit = [&] (const char * name, i2p::crypto::NoiseSymmetricState & state)
	{
		uint8_t ck[32] = { };
		memcpy (ck, name, strlen (name) <= 32 ? strlen (name) : 0);
		uint8_t hh[32], h[32];
		Sha256 (ck, 32, nullptr, 0, hh);
		Sha256 (hh, 32, pub, 32, h);
		assert (memcmp (state.m_CK, ck, 32) == 0);
		assert (memcmp (state.m_H, h, 32) == 0);
		assert (state.m_N == 0);
	};

	i2p::crypto::NoiseSymmetricState nState { };
	i2p::crypto::InitNoiseNState (nState, pub);
	CheckInit ("Noise_N_25519_ChaChaPoly_SHA256", nState);

	auto CheckLongInit = [&] (const char * name, i2p::crypto::NoiseSymmetricState & state)
	{
		const size_t nameLen = strlen (name);
		assert (nameLen > 32);
		uint8_t nameHash[32], hh[32], h[32];
		Sha256 ((const uint8_t *)name, nameLen, nullptr, 0, nameHash);
		Sha256 (nameHash, 32, nullptr, 0, hh);
		Sha256 (hh, 32, pub, 32, h);
		assert (memcmp (state.m_CK, nameHash, 32) == 0);
		assert (memcmp (state.m_H, h, 32) == 0);
	};

	i2p::crypto::NoiseSymmetricState xkState { };
	i2p::crypto::InitNoiseXKState (xkState, pub);
	CheckLongInit ("Noise_XKaesobfse+hs2+hs3_25519_ChaChaPoly_SHA256", xkState);

	i2p::crypto::NoiseSymmetricState xk1State { };
	i2p::crypto::InitNoiseXKState1 (xk1State, pub);
	CheckLongInit ("Noise_XKchaobfse+hs1+hs2+hs3_25519_ChaChaPoly_SHA256", xk1State);

	i2p::crypto::NoiseSymmetricState ikState { };
	i2p::crypto::InitNoiseIKState (ikState, pub);
	CheckLongInit ("Noise_IKelg2+hs2_25519_ChaChaPoly_SHA256", ikState);

	// MixKey must replace ck/k with HKDF(ck, sharedSecret, "", 64).
	uint8_t shared[32];
	for (size_t i = 0; i < 32; ++i) shared[i] = (uint8_t)(0x80 + i);
	uint8_t oldCK[32];
	memcpy (oldCK, nState.m_CK, 32);
	assert (nState.MixKey (shared));
	uint8_t mixed[64];
	RefHKDF (oldCK, shared, 32, "", mixed, sizeof (mixed));
	assert (memcmp (nState.m_CK, mixed, 64) == 0);
	assert (nState.m_N == 0);
	nState.m_N = 3;
	assert (!nState.MixKey (nullptr));
	assert (nState.m_N == 3);
	assert (memcmp (nState.m_CK, mixed, sizeof (mixed)) == 0);
	nState.m_N = 0;

	// MixHash(h) = SHA256(h || data).
	uint8_t prevH[32], data[7] = { 1, 2, 3, 4, 5, 6, 7 }, expectedH[32];
	memcpy (prevH, nState.m_H, 32);
	nState.MixHash (data, sizeof (data));
	Sha256 (prevH, 32, data, sizeof (data), expectedH);
	assert (memcmp (nState.m_H, expectedH, 32) == 0);

	// AEAD round trip and nonce sequence. Noise is directional: each peer
	// starts at nonce zero, so use independent sender and receiver copies.
	uint8_t plaintext[48], ciphertext[64], recovered[48];
	for (size_t i = 0; i < sizeof (plaintext); ++i) plaintext[i] = (uint8_t)(i ^ 0x5A);
	i2p::crypto::NoiseSymmetricState sender = nState;
	i2p::crypto::NoiseSymmetricState receiver = nState;
	assert (sender.Encrypt (plaintext, ciphertext, sizeof (plaintext)));
	assert (sender.m_N == 1);
	assert (receiver.Decrypt (ciphertext, recovered, sizeof (plaintext)));
	assert (memcmp (recovered, plaintext, sizeof (plaintext)) == 0);
	assert (receiver.m_N == 1);
	assert (sender.Encrypt (plaintext, ciphertext, sizeof (plaintext)));
	assert (sender.m_N == 2);
	assert (receiver.Decrypt (ciphertext, recovered, sizeof (plaintext)));
	assert (memcmp (recovered, plaintext, sizeof (plaintext)) == 0);
	assert (receiver.m_N == 2);

	uint8_t tampered[64];
	memcpy (tampered, ciphertext, sizeof (tampered));
	tampered[3] ^= 0x01;
	i2p::crypto::NoiseSymmetricState beforeTamper = receiver;
	memset (recovered, 0xA5, sizeof (recovered));
	assert (!receiver.Decrypt (tampered, recovered, sizeof (plaintext)));
	assert (IsAllZero (recovered, sizeof (recovered)));
	assert (receiver.m_N == beforeTamper.m_N); // failed packets do not consume a nonce

	// A wrong key at the same nonce must fail authentication and wipe the
	// output.
	i2p::crypto::NoiseSymmetricState wrongKey = sender; // nonce 2
	i2p::crypto::NoiseSymmetricState wrongReceiver = sender;
	wrongReceiver.m_CK[63] ^= 0x01;
	assert (wrongKey.Encrypt (plaintext, ciphertext, sizeof (plaintext)));
	memset (recovered, 0xA5, sizeof (recovered));
	assert (!wrongReceiver.Decrypt (ciphertext, recovered, sizeof (plaintext)));
	assert (IsAllZero (recovered, sizeof (recovered)));
}

void TestAEADAndChaCha20 ()
{
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ChaCha20Context>);
	static_assert (!std::is_copy_assignable_v<i2p::crypto::ChaCha20Context>);
	uint8_t key[32], nonce[12];
	for (size_t i = 0; i < sizeof (key); ++i) key[i] = (uint8_t)(i + 1);
	for (size_t i = 0; i < sizeof (nonce); ++i) nonce[i] = (uint8_t)(i + 7);

	uint8_t msg[32], encrypted[48], decrypted[32];
	for (size_t i = 0; i < sizeof (msg); ++i) msg[i] = (uint8_t)(0xC0 + i);

	assert (i2p::crypto::AEADChaCha20Poly1305 (
		msg, sizeof (msg), nullptr, 0, key, nonce, encrypted, sizeof (encrypted), true));
	assert (i2p::crypto::AEADChaCha20Poly1305 (
		encrypted, sizeof (msg), nullptr, 0, key, nonce, decrypted, sizeof (decrypted), false));
	assert (memcmp (decrypted, msg, sizeof (msg)) == 0);

	uint8_t tampered[48];
	memcpy (tampered, encrypted, sizeof (tampered));
	tampered[0] ^= 0x80;
	memset (decrypted, 0xA5, sizeof (decrypted));
	assert (!i2p::crypto::AEADChaCha20Poly1305 (
		tampered, sizeof (msg), nullptr, 0, key, nonce, decrypted, sizeof (decrypted), false));
	assert (IsAllZero (decrypted, sizeof (decrypted)));

	// Length narrowing is rejected before any EVP call. The output length
	// is large enough that only the INT_MAX check can reject it.
	assert (!i2p::crypto::AEADChaCha20Poly1305 (
		msg, (size_t)INT_MAX + 1, nullptr, 0, key, nonce, encrypted, (size_t)INT_MAX + 17, true));

	// No provider write or failure cleanup can use an oversized
	// fragment. Wipe both valid neighbors and only the 16-byte tag.
	constexpr size_t oversized = static_cast<size_t> (INT_MAX) + 1;
	uint8_t first[8], last[8], invalid[8], tag[18];
	memset (first, 0xA5, sizeof (first));
	memset (last, 0xA5, sizeof (last));
	memset (invalid, 0xA5, sizeof (invalid));
	memset (tag, 0xA5, sizeof (tag));
	i2p::crypto::AEADChaCha20Poly1305Encryptor encryptor;
	const std::vector<std::pair<uint8_t *, size_t>> fragments
		= { { first, sizeof (first) }, { invalid, oversized }, { nullptr, 0 }, { last, sizeof (last) } };
	assert (!encryptor.Encrypt (fragments, key, nonce, tag + 1));
	assert (IsAllZero (first, sizeof (first)) && IsAllZero (last, sizeof (last)));
	assert (IsAllValue (invalid, sizeof (invalid), 0xA5));
	assert (tag[0] == 0xA5 && IsAllZero (tag + 1, 16) && tag[17] == 0xA5);

	i2p::crypto::ChaCha20Context reusable;
	reusable (msg, oversized, key, nonce, invalid);
	assert (IsAllValue (invalid, sizeof (invalid), 0xA5));
	i2p::crypto::ChaCha20 (msg, oversized, key, nonce, invalid);
	assert (IsAllValue (invalid, sizeof (invalid), 0xA5));
	reusable (msg, sizeof (invalid) - 2, nullptr, nonce, invalid + 1);
	assert (invalid[0] == 0xA5 && IsAllZero (invalid + 1, 6) && invalid[7] == 0xA5);

	// In-place ChaCha20 is a stream XOR: applying it twice restores the
	// input.
	uint8_t buffer[16], original[16];
	for (size_t i = 0; i < sizeof (buffer); ++i) buffer[i] = (uint8_t)(i * 7 + 3);
	memcpy (original, buffer, sizeof (buffer));
	i2p::crypto::ChaCha20 (buffer, sizeof (buffer), key, nonce, buffer);
	assert (memcmp (buffer, original, sizeof (buffer)) != 0);
	i2p::crypto::ChaCha20 (buffer, sizeof (buffer), key, nonce, buffer);
	assert (memcmp (buffer, original, sizeof (buffer)) == 0);
}

// One encryptor/decryptor pair belongs to a whole garlic destination, so
// streaming, datagram, torrent and I2CP threads can use it at the same
// time for different sessions and keys. A wrapper that owned a single
// provider context would let one call's key, nonce or tag overwrite
// another's; the frame would then fail authentication or, worse, be
// encrypted under a key its recipient does not have.
void TestSharedAeadEncryptorAcrossThreads ()
{
	using i2p::crypto::AEADChaCha20Poly1305Decryptor;
	using i2p::crypto::AEADChaCha20Poly1305Encryptor;

	AEADChaCha20Poly1305Encryptor encryptor;
	AEADChaCha20Poly1305Decryptor decryptor;
	constexpr int THREADS = 4;
	constexpr int ROUNDS = 64;
	std::atomic<int> failures { 0 };
	std::vector<std::jthread> workers;
	workers.reserve (THREADS);
	for (int thread = 0; thread < THREADS; ++thread)
		workers.emplace_back (
			[&encryptor, &decryptor, &failures, thread] ()
			{
				for (int round = 0; round < ROUNDS; ++round)
				{
					uint8_t key[32], nonce[12], plain[48], cipher[64], recovered[48];
					for (size_t i = 0; i < sizeof (key); ++i) key[i] = static_cast<uint8_t> (thread * 37 + round + i);
					for (size_t i = 0; i < sizeof (nonce); ++i)
						nonce[i] = static_cast<uint8_t> (thread * 11 + round * 3 + i);
					for (size_t i = 0; i < sizeof (plain); ++i)
						plain[i] = static_cast<uint8_t> (thread + i * 5 + round);
					if (!encryptor.Encrypt (plain, sizeof (plain), nullptr, 0, key, nonce, cipher, sizeof (cipher)))
					{
						++failures;
						continue;
					}
					memset (recovered, 0, sizeof (recovered));
					if (!decryptor.Decrypt (
							cipher, sizeof (plain), nullptr, 0, key, nonce, recovered, sizeof (recovered)))
					{
						++failures;
						continue;
					}
					if (memcmp (recovered, plain, sizeof (plain)) != 0) ++failures;
				}
			});
	for (auto & worker : workers) worker.join ();
	assert (failures.load () == 0);
}

void TestSharedRatchetDecryptor ()
{
	using namespace i2p::crypto;
	uint8_t privateKey[32], publicKey[32];
	const i2p::ScopedByteCleanse clearPrivate (privateKey);
	assert (CreateECIESX25519AEADRatchetRandomKeys (privateKey, publicKey));
	ECIESX25519AEADRatchetDecryptor decryptor (privateKey);
	clearPrivate.Clear ();
	assert (decryptor.HasPrivateKey ());

	// Each worker has a different peer. All workers borrow the same
	// static key, as concurrent tunnel build requests can do.
	std::array<X25519Keys, 4> peers;
	std::array<std::array<uint8_t, 32>, 4> expected { };
	auto clearExpected = i2p::modern::ScopeExit (
		[&] () noexcept
		{
			for (auto & secret : expected) OPENSSL_cleanse (secret.data (), secret.size ());
		});
	for (size_t i = 0; i < peers.size (); ++i)
	{
		assert (peers[i].GenerateKeys ());
		assert (peers[i].Agree (publicKey, expected[i].data ()));
	}
	std::barrier<> start (4);
	std::atomic<bool> ready { false };
	std::atomic<unsigned> failures { };
	std::array<std::jthread, 4> workers;
	for (size_t i = 0; i < workers.size (); ++i)
		workers[i] = std::jthread (
			[&, i] (std::stop_token stop)
			{
				// A partial launch must never strand a worker at the barrier.
				while (!ready.load (std::memory_order_acquire))
				{
					if (stop.stop_requested ()) return;
					std::this_thread::yield ();
				}
				uint8_t shared[32] { };
				const i2p::ScopedByteCleanse clearShared (shared);
				for (int round = 0; round < 32; ++round)
				{
					start.arrive_and_wait ();
					if (!decryptor.Decrypt (peers[i].GetPublicKey (), shared)
						|| CRYPTO_memcmp (shared, expected[i].data (), sizeof (shared)) != 0)
						++failures;
					if (decryptor.Decrypt (nullptr, shared) || !IsAllZero (shared, sizeof (shared))) ++failures;
				}
			});
	ready.store (true, std::memory_order_release);
	for (auto & worker : workers) worker.join ();
	assert (failures.load () == 0);
}

void TestCryptoKeyLengthsAndECIES ()
{
	using namespace i2p::data;
	using i2p::crypto::GetCryptoPrivateKeyLen;
	using i2p::crypto::GetCryptoPublicKeyLen;

	// Provider handles and private keys stay with one owner.
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ElGamalDecryptor>);
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ECIESP256Encryptor>);
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ECIESP256Decryptor>);
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ECIESGOSTR3410Encryptor>);
	static_assert (!std::is_copy_constructible_v<i2p::crypto::ECIESGOSTR3410Decryptor>);
	assert (GetCryptoPrivateKeyLen (CRYPTO_KEY_TYPE_ELGAMAL) == 256);
	assert (GetCryptoPublicKeyLen (CRYPTO_KEY_TYPE_ELGAMAL) == 256);
	assert (GetCryptoPrivateKeyLen (CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC) == 256);
	assert (GetCryptoPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC) == 256);
	assert (GetCryptoPrivateKeyLen (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) == 32);
	assert (GetCryptoPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) == 32);
	for (auto type : { CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD,
			 CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD })
	{
		assert (GetCryptoPrivateKeyLen (type) == 32);
		assert (GetCryptoPublicKeyLen (type) == 32);
	}
	assert (GetCryptoPrivateKeyLen ((CryptoKeyType)2) == 0);
	assert (GetCryptoPublicKeyLen ((CryptoKeyType)8) == 0);

	// Unsupported local key types must stay empty and fail without
	// crashing.
	i2p::crypto::LocalEncryptionKey unsupported ((CryptoKeyType)8);
	assert (unsupported.pub.empty () && unsupported.priv.empty ());
	assert (!unsupported.GenerateKeys ());
	unsupported.CreateDecryptor ();
	assert (!unsupported.decryptor);

	i2p::crypto::LocalEncryptionKey local (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (local.pub.size () == 32 && local.priv.size () == 32);
	assert (local.GenerateKeys ());
	assert (!IsAllZero (local.pub.data (), local.pub.size ()));
	{
		// Exact and legacy padded fields represent the same synthetic pair.
		// Parsing failure cannot partially replace a usable destination key.
		i2p::crypto::LocalEncryptionKey reloaded (local.keyType);
		i2p::SecureBytes record;
		record.append (local.pub.data (), local.pub.size ());
		record.append (local.priv.data (), local.priv.size ());
		assert (reloaded.LoadPersisted (record.as_string_view ()));
		assert (reloaded.pub == local.pub && reloaded.priv.equals (local.priv.view ()));
		assert (!reloaded.LoadPersisted (record.as_string_view ().substr (1)));
		record.data ()[0] ^= 1;
		assert (!reloaded.LoadPersisted (record.as_string_view ()));
		record.resize (65);
		assert (!reloaded.LoadPersisted (record.as_string_view ()));
		record.assign (512, 0);
		assert (!reloaded.LoadPersisted (record.as_string_view ()));
		memcpy (record.data (), local.pub.data (), local.pub.size ());
		memcpy (record.data () + 256, local.priv.data (), local.priv.size ());
		assert (reloaded.LoadPersisted (record.as_string_view ()));
		assert (reloaded.pub == local.pub && reloaded.priv.equals (local.priv.view ()));
		i2p::crypto::LocalEncryptionKey hybrid (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD);
		assert (!hybrid.LoadPersisted (record.as_string_view ()));
	}
	{
		std::array<uint8_t, 34> privateOutput { }, publicOutput { };
		for (const size_t length : { size_t (31), size_t (32) })
		{
			privateOutput.fill (0xAB);
			publicOutput.fill (0xCD);
			const auto type = length == 31 ? local.keyType : CRYPTO_KEY_TYPE_ELGAMAL;
			assert (!PrivateKeys::GenerateCryptoKeyPairInto (type, std::span (privateOutput).subspan (1, length),
				std::span (publicOutput).subspan (1, 32)));
			assert (IsAllZero (privateOutput.data () + 1, length));
			assert (IsAllZero (publicOutput.data () + 1, 32));
			assert (privateOutput.front () == 0xAB && privateOutput[length + 1] == 0xAB);
			assert (publicOutput.front () == 0xCD && publicOutput.back () == 0xCD);
		}
		// Adjacent compact spans are independent. Overlap, a short
		// public field or an unknown type must clear only the spans.
		std::array<uint8_t, 66> adjacent;
		auto left = std::span (adjacent).subspan (1, 32);
		auto right = std::span (adjacent).subspan (33, 32);
		adjacent.fill (0xEF);
		assert (PrivateKeys::GenerateCryptoKeyPairInto (local.keyType, left, right));
		assert (adjacent.front () == 0xEF && adjacent.back () == 0xEF);
		assert (!PrivateKeys::GenerateCryptoKeyPairInto (static_cast<CryptoKeyType> (8), left, right));
		assert (IsAllZero (adjacent.data () + 1, 64));
		assert (adjacent.front () == 0xEF && adjacent.back () == 0xEF);
		adjacent.fill (0xEF);
		assert (!PrivateKeys::GenerateCryptoKeyPairInto (local.keyType, left, right.first (31)));
		assert (IsAllZero (adjacent.data () + 1, 63));
		assert (adjacent.front () == 0xEF && adjacent[64] == 0xEF && adjacent.back () == 0xEF);
		adjacent.fill (0xEF);
		assert (!PrivateKeys::GenerateCryptoKeyPairInto (local.keyType, left, std::span (adjacent).subspan (32, 32)));
		assert (IsAllZero (adjacent.data () + 1, 63));
		assert (adjacent.front () == 0xEF && adjacent[64] == 0xEF && adjacent.back () == 0xEF);
		adjacent.fill (0xEF);
		assert (!PrivateKeys::GenerateCryptoKeyPairInto (local.keyType, { }, right));
		assert (IsAllValue (adjacent.data (), 33, 0xEF));
		assert (IsAllZero (right.data (), right.size ()) && adjacent.back () == 0xEF);
	}
	local.CreateDecryptor ();
	assert (local.decryptor);
	assert (!local.LoadPersisted (std::string_view ()));
	local.priv.resize (31);
	local.priv.data ()[0] = 1;
	local.CreateDecryptor ();
	assert (!local.decryptor);
	assert (!local.GenerateKeys () && local.priv.empty () && IsAllZero (local.pub.data (), local.pub.size ()));

	// A zeroed private key is the fail-closed result of a failed
	// generation
	// and must never produce a decryptor.
	i2p::crypto::LocalEncryptionKey empty (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	assert (IsAllZero (empty.priv.data (), empty.priv.size ()));
	empty.CreateDecryptor ();
	assert (!empty.decryptor);
	assert (!PrivateKeys::CreateDecryptor (empty.keyType, empty.priv.data ()));

	// PrivateKeys::GenerateCryptoKeyPair() must report a usable pair for
	// every supported type and fail closed for an unsupported one.
	{
		uint8_t priv[256] = { }, pub[256] = { };
		for (auto type :
			{ CRYPTO_KEY_TYPE_ELGAMAL, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD,
				CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD })
		{
			memset (priv, 0xA5, sizeof (priv));
			memset (pub, 0xA5, sizeof (pub));
			assert (i2p::data::PrivateKeys::GenerateCryptoKeyPair (type, priv, pub));
			const size_t privLen = GetCryptoPrivateKeyLen (type);
			const size_t pubLen = GetCryptoPublicKeyLen (type);
			assert (privLen && pubLen);
			assert (!IsAllZero (priv, privLen));
			assert (!IsAllZero (pub, pubLen));
			assert (IsAllZero (priv + privLen, sizeof (priv) - privLen));
			assert (IsAllZero (pub + pubLen, sizeof (pub) - pubLen));
			i2p::SecureBytes record;
			record.append (pub, pubLen);
			record.append (priv, privLen);
			i2p::crypto::LocalEncryptionKey loaded (type);
			assert (loaded.LoadPersisted (record.as_string_view ()));
			record.data ()[0] ^= 1;
			assert (!loaded.LoadPersisted (record.as_string_view ()));
			assert (std::equal (loaded.pub.begin (), loaded.pub.end (), pub));
			assert (loaded.priv.equals (std::span<const uint8_t> (priv, privLen)));
			record.data ()[0] ^= 1;
			OPENSSL_cleanse (record.data () + pubLen, privLen);
			assert (!loaded.LoadPersisted (record.as_string_view ()));
			assert (!loaded.LoadPersisted (record.as_string_view ().substr (1)));
			assert (loaded.priv.equals (std::span<const uint8_t> (priv, privLen)));
			OPENSSL_cleanse (priv, sizeof (priv));
		}
		memset (priv, 0xA5, sizeof (priv));
		memset (pub, 0xA5, sizeof (pub));
		assert (!i2p::data::PrivateKeys::GenerateCryptoKeyPair ((CryptoKeyType)8, priv, pub));
		assert (IsAllZero (priv, sizeof (priv)));
		assert (IsAllZero (pub, sizeof (pub)));
	}

	// A missing output must clear just the other 256-byte field.
	for (auto generate : { i2p::crypto::GenerateElGamalKeyPair, i2p::crypto::CreateECIESP256RandomKeys,
			 i2p::crypto::CreateECIESGOSTR3410RandomKeys })
	{
		uint8_t field[258];
		memset (field, 0xA5, sizeof (field));
		generate (field + 1, nullptr);
		assert (field[0] == 0xA5 && IsAllZero (field + 1, 256) && field[257] == 0xA5);
		memset (field, 0xA5, sizeof (field));
		generate (nullptr, field + 1);
		assert (field[0] == 0xA5 && IsAllZero (field + 1, 256) && field[257] == 0xA5);
	}

	// ECIES P256 valid round trip.
	uint8_t p256Priv[256], p256Pub[256];
	const i2p::ScopedByteCleanse clearP256Private (p256Priv);
	i2p::crypto::CreateECIESP256RandomKeys (p256Priv, p256Pub);
	assert (!IsAllZero (p256Priv, 32));
	assert (!IsAllZero (p256Pub, 64));
	uint8_t data[222], ciphertext[514], plaintext[222];
	for (size_t i = 0; i < sizeof (data); ++i) data[i] = (uint8_t)(i * 5 + 1);
	{
		i2p::crypto::ECIESP256Encryptor encryptor (p256Pub);
		i2p::crypto::ECIESP256Decryptor decryptor (p256Priv);
		encryptor.Encrypt (data, ciphertext);
		assert (decryptor.Decrypt (ciphertext, plaintext));
		assert (memcmp (plaintext, data, sizeof (data)) == 0);
	}

	// An all-zero P256 point is not on the curve: the encryptor must clear
	// its fixed-size output instead of emitting an uninitialised envelope.
	uint8_t invalidPub[256] = { };
	uint8_t invalidCiphertext[514];
	memset (invalidCiphertext, 0xA5, sizeof (invalidCiphertext));
	i2p::crypto::ECIESP256Encryptor invalidEncryptor (invalidPub);
	invalidEncryptor.Encrypt (data, invalidCiphertext);
	assert (IsAllZero (invalidCiphertext, sizeof (invalidCiphertext)));

	// X25519 ratchet wrapper: static-key agree and public-key copy.
	uint8_t ratchetPriv[32], ratchetPub[32], ephemeralPriv[32], ephemeralPub[32];
	const i2p::ScopedByteCleanse clearRatchetPrivate (ratchetPriv);
	const i2p::ScopedByteCleanse clearEphemeralPrivate (ephemeralPriv);
	assert (i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (ratchetPriv, ratchetPub));
	assert (i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (ephemeralPriv, ephemeralPub));
	assert (!IsAllZero (ratchetPriv, 32) && !IsAllZero (ratchetPub, 32));
	// Null outputs fail closed instead of dereferencing, and the call also
	// wipes whichever buffer the caller did provide. Use scratch copies:
	// that contract consumes its input, so the pair above must stay intact
	// for the encryptor/decryptor checks below.
	{
		uint8_t scratchPriv[32], scratchPub[32];
		memcpy (scratchPriv, ratchetPriv, sizeof (scratchPriv));
		memcpy (scratchPub, ratchetPub, sizeof (scratchPub));
		assert (!i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (nullptr, scratchPub));
		assert (IsAllZero (scratchPub, 32));
		assert (!i2p::crypto::CreateECIESX25519AEADRatchetRandomKeys (scratchPriv, nullptr));
		assert (IsAllZero (scratchPriv, 32));
	}
	assert (!IsAllZero (ratchetPriv, 32) && !IsAllZero (ratchetPub, 32));
	i2p::crypto::ECIESX25519AEADRatchetEncryptor ratchetEncryptor (ratchetPub);
	uint8_t copied[32];
	assert (ratchetEncryptor.Encrypt (nullptr, copied));
	assert (memcmp (copied, ratchetPub, 32) == 0);
	// The decryptor must report the static public key it was configured
	// with, whatever the ignored calculatePublic argument says.
	i2p::crypto::ECIESX25519AEADRatchetDecryptor ratchetDecryptor (ratchetPriv, false);
	assert (memcmp (ratchetDecryptor.GetPubicKey (), ratchetPub, 32) == 0);
	uint8_t ratchetShared[32];
	const i2p::ScopedByteCleanse clearRatchetShared (ratchetShared);
	assert (ratchetDecryptor.Decrypt (ephemeralPub, ratchetShared));
	uint8_t directShared[32];
	const i2p::ScopedByteCleanse clearDirectShared (directShared);
	i2p::crypto::X25519Keys ephemeral (ephemeralPriv, nullptr);
	assert (ephemeral.Agree (ratchetPub, directShared));
	assert (memcmp (ratchetShared, directShared, 32) == 0);

	// Empty private material is not key material: X25519 clamps an all-zero
	// scalar to a fixed value, so a public key derived from it would be
	// known to every peer. Neither the holder nor a ratchet decryptor may
	// expose one.
	{
		uint8_t zeroPriv[32] = { };
		i2p::crypto::X25519Keys zeroHolder (zeroPriv, nullptr);
		assert (!zeroHolder.HasPrivateKey ());
		assert (IsAllZero (zeroHolder.GetPublicKey (), 32));
		assert (!zeroHolder.Agree (ephemeralPub, directShared));
		assert (IsAllZero (directShared, 32));
		zeroHolder.SetPrivateKey (ratchetPriv, false);
		assert (zeroHolder.HasPrivateKey ()); // a real scalar is still accepted
		assert (memcmp (zeroHolder.GetPublicKey (), ratchetPub, 32) == 0);
		zeroHolder.SetPrivateKey (zeroPriv, false);
		assert (!zeroHolder.HasPrivateKey ());
		assert (IsAllZero (zeroHolder.GetPublicKey (), 32));
		i2p::crypto::ECIESX25519AEADRatchetDecryptor zeroDecryptor (zeroPriv, false);
		assert (IsAllZero (zeroDecryptor.GetPubicKey (), 32));
		assert (!zeroDecryptor.Decrypt (ephemeralPub, ratchetShared));
		assert (IsAllZero (ratchetShared, 32));
	}

	// ElGamal with a null public key is rejected by the primitive.
	i2p::crypto::ElGamalEncryptor elGamal (nullptr);
	uint8_t elGamalCiphertext[514];
	memset (elGamalCiphertext, 0xA5, sizeof (elGamalCiphertext));
	elGamal.Encrypt (data, elGamalCiphertext);
	assert (IsAllZero (elGamalCiphertext, sizeof (elGamalCiphertext)));
}

#if OPENSSL_PQ
void CheckMLKEMInit (i2p::data::CryptoKeyType type, const char * name)
{
	uint8_t pub[32] = { };
	for (size_t i = 0; i < sizeof (pub); ++i) pub[i] = (uint8_t)(0x11 + i);
	uint8_t ck[32] = { };
	const size_t nameLen = strlen (name);
	if (nameLen <= 32)
		memcpy (ck, name, nameLen);
	else
		Sha256 ((const uint8_t *)name, nameLen, nullptr, 0, ck);
	uint8_t hh[32], h[32];
	Sha256 (ck, 32, nullptr, 0, hh);
	Sha256 (hh, 32, pub, 32, h);

	i2p::crypto::NoiseSymmetricState state { };
	assert (i2p::crypto::InitNoiseIKStateMLKEM (state, type, pub));
	assert (memcmp (state.m_CK, ck, 32) == 0);
	assert (memcmp (state.m_H, h, 32) == 0);

	// An unsupported type (or a null peer key) must report failure and
	// leave a deterministic zero state, so a caller can abort the
	// handshake.
	i2p::crypto::NoiseSymmetricState unsupported { };
	assert (!i2p::crypto::InitNoiseIKStateMLKEM (unsupported, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pub));
	assert (IsAllZero (unsupported.m_CK, sizeof (unsupported.m_CK)));
	assert (IsAllZero (unsupported.m_H, sizeof (unsupported.m_H)));
	assert (unsupported.m_N == 0);
	assert (!i2p::crypto::InitNoiseIKStateMLKEM (unsupported, type, nullptr));
}

void TestMLKEM ()
{
	using namespace i2p::data;
	using namespace i2p::crypto;

	static_assert (!std::is_copy_constructible_v<MLKEMKeys>);
	static_assert (!std::is_copy_assignable_v<MLKEMKeys>);
	static_assert (std::is_move_constructible_v<MLKEMKeys>);
	static_assert (std::is_move_assignable_v<MLKEMKeys>);
	static_assert (std::is_nothrow_move_constructible_v<MLKEMKeys>);
	static_assert (std::is_nothrow_move_assignable_v<MLKEMKeys>);

	// Java EncType lengths for the hybrid destination types 5/6/7.
	assert (GetMLKEMPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD) == 800);
	assert (GetMLKEMCipherTextLen (CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD) == 768);
	assert (GetMLKEMPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD) == 1184);
	assert (GetMLKEMCipherTextLen (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD) == 1088);
	assert (GetMLKEMPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD) == 1568);
	assert (GetMLKEMCipherTextLen (CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD) == 1568);
	assert (GetMLKEMPublicKeyLen (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) == 0);
	assert (GetMLKEMPublicKeyLen ((CryptoKeyType)8) == 0);
	assert (!CreateMLKEMKeys (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (!CreateMLKEMKeys ((CryptoKeyType)8));
	// Support is a cached runtime provider probe, not just the
	// compile-time OPENSSL_PQ gate. The LibreSSL ML-KEM-512 rank does not
	// exist, so that type must always report false there. The other
	// results depend on the active provider; whatever the result, the
	// cached value must be stable and CreateMLKEMKeys() must agree with
	// it.
#ifdef LIBRESSL_VERSION_NUMBER
	assert (!IsMLKEMSupported (CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD));
#endif
	for (auto type : { CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD,
			 CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD })
	{
		const bool supported = IsMLKEMSupported (type);
		assert (IsMLKEMSupported (type) == supported); // cached, deterministic
		if (supported)
			assert (CreateMLKEMKeys (type));
		else
			assert (!CreateMLKEMKeys (type));
	}
	// Non-ML-KEM crypto types never report support and never create keys.
	assert (!IsMLKEMSupported (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (!IsMLKEMSupported ((CryptoKeyType)8));

	// Provider gating: a hybrid version may only be published when the
	// cached provider probe succeeds for its parameter set, and versions
	// outside the hybrid range are never publishable.
	for (int version = 0; version <= 6; ++version)
	{
		const bool canPublish = CanPublishPQ (version);
		if (version < 3 || version > 5)
			assert (!canPublish);
		else
			assert (canPublish == IsMLKEMSupported (static_cast<CryptoKeyType> (version + 2)));
	}

	CheckMLKEMInit (CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD, "Noise_IKhfselg2_25519+MLKEM512_ChaChaPoly_SHA256");
	CheckMLKEMInit (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, "Noise_IKhfselg2_25519+MLKEM768_ChaChaPoly_SHA256");
	CheckMLKEMInit (CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD, "Noise_IKhfselg2_25519+MLKEM1024_ChaChaPoly_SHA256");

	// XK uses a different protocol name for each type.
	{
		const char * names[] = { "Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM512_ChaChaPoly_SHA256",
			"Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM768_ChaChaPoly_SHA256",
			"Noise_XKhfsaesobfse+hs2+hs3_25519+MLKEM1024_ChaChaPoly_SHA256" };
		const CryptoKeyType types[] = { CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD,
			CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD };
		uint8_t pub[32] = { };
		for (size_t t = 0; t < 3; ++t)
		{
			uint8_t nameHash[32], hh[32], h[32];
			const size_t nameLen = strlen (names[t]);
			Sha256 ((const uint8_t *)names[t], nameLen, nullptr, 0, nameHash);
			Sha256 (nameHash, 32, nullptr, 0, hh);
			Sha256 (hh, 32, pub, 32, h);
			NoiseSymmetricState state { };
			assert (InitNoiseXKStateMLKEM (state, types[t], pub));
			assert (memcmp (state.m_CK, nameHash, 32) == 0);
			assert (memcmp (state.m_H, h, 32) == 0);
		}
		NoiseSymmetricState rejected { };
		assert (!InitNoiseXKStateMLKEM (rejected, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, pub));
		assert (IsAllZero (rejected.m_CK, sizeof (rejected.m_CK)));
		assert (!InitNoiseXKStateMLKEM (rejected, types[0], nullptr));
	}

	// SSU2 has 512/768 only; 1024 must leave a deterministic zero state.
	{
		uint8_t pub[32] = { 7 };
		NoiseSymmetricState unsupported { };
		assert (!InitNoiseXKStateMLKEM1 (unsupported, CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD, pub));
		assert (IsAllZero (unsupported.m_CK, sizeof (unsupported.m_CK)));
		assert (IsAllZero (unsupported.m_H, sizeof (unsupported.m_H)));
		assert (unsupported.m_N == 0);
		assert (!InitNoiseXKStateMLKEM1 (unsupported, CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, nullptr));

		uint8_t nameHash[32], hh[32], h[32];
		const char * name = "Noise_XKhfschaobfse+hs1+hs2+hs3_25519+MLKEM768_ChaChaPoly_SHA256";
		Sha256 ((const uint8_t *)name, strlen (name), nullptr, 0, nameHash);
		Sha256 (nameHash, 32, nullptr, 0, hh);
		Sha256 (hh, 32, pub, 32, h);
		NoiseSymmetricState supported { };
		assert (InitNoiseXKStateMLKEM1 (supported, CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, pub));
		assert (memcmp (supported.m_CK, nameHash, 32) == 0);
		assert (memcmp (supported.m_H, h, 32) == 0);
	}

	for (auto type : { CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD, CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD,
			 CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD })
	{
		if (!IsMLKEMSupported (type)) continue;
		auto keys = CreateMLKEMKeys (type);
		assert (keys);
		assert (keys->GetKeyLen () == GetMLKEMPublicKeyLen (type));
		assert (keys->GetCTLen () == GetMLKEMCipherTextLen (type));
		assert (keys->GenerateKeys ());
		std::vector<uint8_t> pub (keys->GetKeyLen ());
		assert (keys->GetPublicKey (pub.data ()));
		assert (!IsAllZero (pub.data (), pub.size ()));
		assert (!keys->GetPublicKey (nullptr));
		{
			// SetPublicKey(nullptr) releases the current key material, so use a
			// separate object instead of destroying the decapsulation key.
			auto nullKeys = CreateMLKEMKeys (type);
			assert (nullKeys);
			assert (!nullKeys->SetPublicKey (nullptr));
		}

		auto encapsulator = CreateMLKEMKeys (type);
		assert (encapsulator);
		assert (encapsulator->SetPublicKey (pub.data ()));
		std::vector<uint8_t> exported (pub.size ());
		assert (encapsulator->GetPublicKey (exported.data ()));
		assert (exported == pub);
		std::vector<uint8_t> shortPub (keys->GetKeyLen () - 1);
		assert (!keys->GetPublicKey (std::span<uint8_t> (shortPub)));
		std::vector<uint8_t> longPub (keys->GetKeyLen () + 8, 0xA5);
		assert (keys->GetPublicKey (std::span<uint8_t> (longPub)));
		assert (std::equal (pub.begin (), pub.end (), longPub.begin ()));
		std::vector<uint8_t> ciphertext (keys->GetCTLen ());
		uint8_t shared1[32], shared2[32], shared3[32];
		assert (encapsulator->Encaps (ciphertext.data (), shared1));
		assert (keys->Decaps (ciphertext.data (), shared2));
		assert (memcmp (shared1, shared2, 32) == 0);
		assert (!IsAllZero (shared1, 32));
		assert (!keys->Encaps (nullptr, shared3));
		assert (IsAllZero (shared3, 32));
		assert (!keys->Encaps (ciphertext.data (), nullptr));
		assert (!keys->Decaps (ciphertext.data (), nullptr));

		// Span overloads perform the same round trip and reject buffer
		// lengths that do not match the wire contract.
		std::array<uint8_t, 32> spanShared1 { }, spanShared2 { };
		std::vector<uint8_t> spanCiphertext (keys->GetCTLen ());
		assert (encapsulator->Encaps (std::span<uint8_t> (spanCiphertext), std::span<uint8_t> (spanShared1)));
		assert (keys->Decaps (std::span<const uint8_t> (spanCiphertext), std::span<uint8_t> (spanShared2)));
		assert (spanShared1 == spanShared2);
		assert (!IsAllZero (spanShared1.data (), spanShared1.size ()));
		std::vector<uint8_t> shortCiphertext (keys->GetCTLen () - 1);
		spanShared1.fill (0xAA);
		assert (!keys->Encaps (std::span<uint8_t> (shortCiphertext), std::span<uint8_t> (spanShared1)));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));
		std::array<uint8_t, 16> shortShared { };
		shortShared.fill (0xAA);
		assert (!encapsulator->Encaps (std::span<uint8_t> (spanCiphertext), std::span<uint8_t> (shortShared)));
		assert (IsAllZero (shortShared.data (), shortShared.size ()));
		spanShared1.fill (0xAA);
		assert (!keys->Decaps (std::span<const uint8_t> (shortCiphertext), std::span<uint8_t> (spanShared1)));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));
		spanShared1.fill (0xAA);
		assert (!keys->Decaps (nullptr, spanShared1.data ()));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));

		// ML-KEM implicit rejection: a malformed, correctly sized ciphertext
		// still yields a secret in Java (and is caught by later AEAD), but it
		// must not equal the real secret.
		std::vector<uint8_t> tamperedCiphertext = ciphertext;
		tamperedCiphertext[0] ^= 0x01;
		memset (shared3, 0, sizeof (shared3));
		assert (keys->Decaps (tamperedCiphertext.data (), shared3));
		assert (memcmp (shared3, shared1, 32) != 0);

		// A wrong-sized import drops the previous key material and leaves
		// encapsulation fail-closed with a zeroed shared secret.
		std::vector<uint8_t> afterReset (keys->GetKeyLen ());
		spanShared1.fill (0xAA);
		spanCiphertext.assign (keys->GetCTLen (), 0x5A);
		assert (!keys->SetPublicKey (std::span<const uint8_t> (pub.data (), pub.size () - 1)));
		assert (!keys->GetPublicKey (afterReset.data ()));
		assert (!keys->Encaps (spanCiphertext.data (), spanShared1.data ()));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));

		// Reset and repeated generation release and replace backend keys.
		assert (keys->SetPublicKey (pub.data ()));
		assert (keys->Encaps (spanCiphertext.data (), spanShared1.data ()));
		assert (!IsAllZero (spanShared1.data (), spanShared1.size ()));
		keys->Reset ();
		assert (!keys->GetPublicKey (afterReset.data ()));
		spanShared1.fill (0xAA);
		assert (!keys->Encaps (spanCiphertext.data (), spanShared1.data ()));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));
		spanShared1.fill (0xAA);
		assert (!keys->Decaps (ciphertext.data (), spanShared1.data ()));
		assert (IsAllZero (spanShared1.data (), spanShared1.size ()));
		assert (keys->GenerateKeys ());
		assert (keys->GetPublicKey (afterReset.data ()));
		assert (!IsAllZero (afterReset.data (), afterReset.size ()));
		assert (keys->GenerateKeys ());
		assert (keys->GetPublicKey (afterReset.data ()));
		assert (!IsAllZero (afterReset.data (), afterReset.size ()));

		// Move ownership transfers key material and leaves the source empty
		// (but still sized); the source can be repopulated afterwards.
		const auto mlkemType = static_cast<MLKEMTypes> (type - CRYPTO_KEY_TYPE_ECIES_X25519_AEAD - 1);
		const size_t originalKeyLen = keys->GetKeyLen ();
		const size_t originalCTLen = keys->GetCTLen ();
		std::vector<uint8_t> moveSourcePub (originalKeyLen);
		assert (keys->GetPublicKey (moveSourcePub.data ()));
		MLKEMKeys moved (std::move (*keys));
		assert (moved.GetKeyLen () == originalKeyLen);
		assert (moved.GetCTLen () == originalCTLen);
		std::vector<uint8_t> movedPub (moved.GetKeyLen ());
		assert (moved.GetPublicKey (movedPub.data ()));
		assert (movedPub == moveSourcePub);
		assert (!keys->GetPublicKey (afterReset.data ()));
		keys->Reset ();
		assert (keys->GenerateKeys ());
		MLKEMKeys target (static_cast<MLKEMTypes> ((static_cast<int> (mlkemType) + 1) % 3));
		target = std::move (moved);
		assert (target.GetKeyLen () == originalKeyLen);
		assert (target.GetCTLen () == originalCTLen);
		std::vector<uint8_t> targetPub (target.GetKeyLen ());
		assert (target.GetPublicKey (targetPub.data ()));
		assert (targetPub == moveSourcePub);
		assert (!moved.GetPublicKey (movedPub.data ()));
		assert (moved.GenerateKeys ());
		assert (moved.GetKeyLen () == originalKeyLen);
	}

	// A malformed public key must fail import and clear the previous key.
	if (IsMLKEMSupported (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD))
	{
		auto keys = CreateMLKEMKeys (CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD);
		assert (keys && keys->GenerateKeys ());
		std::vector<uint8_t> bad (keys->GetKeyLen (), 0xFF);
		// Import may accept an arbitrary length-sized string; if it does, the
		// encapsulation step must still fail or produce a non-zero secret.
		if (!keys->SetPublicKey (bad.data ()))
		{
			std::vector<uint8_t> ct (keys->GetCTLen ());
			std::vector<uint8_t> rejectedPub (keys->GetKeyLen ());
			uint8_t shared[32];
			memset (shared, 0xAA, sizeof (shared));
			assert (!keys->GetPublicKey (rejectedPub.data ()));
			assert (!keys->Encaps (ct.data (), shared));
			assert (IsAllZero (shared, 32));
		}
	}
}
#endif

}

int main ()
{
	TestX25519 ();
	TestElligator ();
	TestHKDFAndNoise ();
	TestAEADAndChaCha20 ();
	TestSharedAeadEncryptorAcrossThreads ();
	TestSharedRatchetDecryptor ();
	TestCryptoKeyLengthsAndECIES ();
#if OPENSSL_PQ
	TestMLKEM ();
#endif
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test OpenSSL capabilities.
 *
 * Exercises the provider/algorithm capability probe used by startup and
 * the runtime ML-KEM publication gate. A separate OpenSSL invocation
 * selects the built-in null provider in a private library context.
 * Neither invocation needs files, external keys or a network peer.
 */

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string_view>
#include <openssl/crypto.h>

#include "Crypto.h"
#ifndef LIBRESSL_VERSION_NUMBER
#include <openssl/provider.h>
#include "Modern.h"
#endif
#include "Signature.h"
#if OPENSSL_PQ
#include "PostQuantum.h"
#endif

namespace
{
#ifndef LIBRESSL_VERSION_NUMBER
bool CheckRestrictedProvider ()
{
	using namespace i2p::crypto;
	std::unique_ptr<OSSL_LIB_CTX, decltype (&OSSL_LIB_CTX_free)> context (OSSL_LIB_CTX_new (), &OSSL_LIB_CTX_free);
	if (!context) return false;
	std::unique_ptr<OSSL_PROVIDER, decltype (&OSSL_PROVIDER_unload)> provider (
		OSSL_PROVIDER_load (context.get (), "null"), &OSSL_PROVIDER_unload);
	if (!provider) return false;

	// Generate under the original provider. The holder must drop
	// that key even if regeneration under the null provider fails.
	X25519Keys pooled;
	if (!pooled.GenerateKeys ()) return false;
	pooled.SetElligatorIneligible ();
	auto * previous = OSSL_LIB_CTX_set0_default (context.get ());
	if (!previous) return false;
	// Restore the calling thread's default before releasing either
	// the provider or the test context, including on early returns.
	auto restore = i2p::modern::ScopeExit ([previous] () noexcept { OSSL_LIB_CTX_set0_default (previous); });

	// The first probe is cached for the lifetime of this process.
	if (InitCrypto (false)) return false;
	const auto & caps = GetCryptoCapabilities ();
	if (caps.hkdf || caps.x25519 || caps.ed25519 || (OPENSSL_SIPHASH && caps.sipHash)) return false;
#if I2PD_HAVE_EVP_MD_FETCH
	if (caps.sha1 || caps.sha256 || caps.sha512) return false;
#endif
#if I2PD_HAVE_EVP_CIPHER_FETCH
	if (caps.aes256Cbc || caps.aes256Ecb || caps.chacha20 || caps.chacha20Poly1305) return false;
#endif
#if OPENSSL_PQ
	for (int version = 3; version <= 5; ++version)
		if (CanPublishPQ (version) || HighestSupportedPQVersion (version, 5)) return false;
#endif
	constexpr uint8_t zero[32] { };
	if (pooled.GenerateKeys () || pooled.HasPrivateKey () || pooled.IsElligatorIneligible ()
		|| std::memcmp (pooled.GetPublicKey (), zero, sizeof (zero)) != 0)
		return false;
	uint8_t output[32];
	auto wipe = i2p::modern::ScopeExit ([&] () noexcept { OPENSSL_cleanse (output, sizeof (output)); });
	std::memset (output, 0xA5, sizeof (output));
	if (pooled.GetPrivateKey (output) || std::memcmp (output, zero, sizeof (output)) != 0) return false;

	HKDFContext hkdf;
	constexpr uint8_t input[32] = { 1 };
	std::memset (output, 0xA5, sizeof (output));
	if (hkdf (zero, input, sizeof (input), "probe", output, sizeof (output))
		|| std::memcmp (output, zero, sizeof (output)) != 0)
		return false;
	std::memset (output, 0xA5, sizeof (output));
	return !hkdf (zero, nullptr, 0, "probe", output, sizeof (output))
		&& std::memcmp (output, zero, sizeof (output)) == 0;
}
#endif

bool CheckNativeEd25519RoundTrip ()
{
	uint8_t privateKey[i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH] = { };
	uint8_t publicKey[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH] = { };
	bool ok = i2p::crypto::CreateEDDSA25519RandomKeys (privateKey, publicKey);
	uint8_t publicBits = 0;
	for (auto byte : publicKey) publicBits |= byte;
	ok = ok && publicBits != 0;
	if (ok)
	{
		// No public key argument: this requires the provider raw key
		// import and signing path, not the compatibility fallback.
		i2p::crypto::EDDSA25519Signer signer (privateKey);
		ok = signer.IsValid ();
		if (ok)
		{
			static constexpr uint8_t message[]
				= { 'o', 'p', 'e', 'n', 'i', '2', 'p', 'd', '-', 'e', 'd', '2', '5', '5', '1', '9' };
			uint8_t signature[i2p::crypto::EDDSA25519_SIGNATURE_LENGTH] = { };
			ok = signer.Sign (message, static_cast<int> (sizeof (message)), signature);
			if (ok)
			{
				i2p::crypto::EDDSA25519Verifier verifier;
				verifier.SetPublicKey (publicKey);
				ok = verifier.Verify (message, sizeof (message), signature);
				signature[0] ^= 0x01;
				if (ok) ok = !verifier.Verify (message, sizeof (message), signature);
			}
			OPENSSL_cleanse (signature, sizeof (signature));
		}
	}
	OPENSSL_cleanse (privateKey, sizeof (privateKey));
	return ok;
}
} // namespace

int main (int argc, char ** argv)
{
#ifndef LIBRESSL_VERSION_NUMBER
	if (argc == 2 && std::string_view (argv[1]) == "--restricted-provider")
	{
		auto * original = OSSL_LIB_CTX_set0_default (nullptr);
		return original && CheckRestrictedProvider () && OSSL_LIB_CTX_set0_default (nullptr) == original ? 0 : 1;
	}
#else
	(void)argv;
#endif
	if (argc != 1) return 1;
	assert (i2p::crypto::InitCrypto (false));
	const auto & capabilities = i2p::crypto::GetCryptoCapabilities ();

	// These primitives are required by the router's wire protocols. The
	// LibreSSL branch reports the same capabilities through its legacy
	// helpers, so the assertions are backend-independent.
	assert (capabilities.sha256);
	assert (capabilities.sha512);
	assert (capabilities.aes256Cbc);
	assert (capabilities.aes256Ecb);
	assert (capabilities.chacha20);
	assert (capabilities.chacha20Poly1305);
	assert (capabilities.hkdf);
	assert (capabilities.sipHash);
	assert (capabilities.ed25519);
	// A provider that advertised Ed25519 must complete raw key
	// generation, signing and verification, and reject a modified
	// signature.
	assert (CheckNativeEd25519RoundTrip ());
	// Both static key reload and ephemeral agreement must work.
	assert (capabilities.x25519);

#if OPENSSL_PQ
	// A version may be advertised only when its exact ML-KEM parameter set
	// is usable; the selection helper must never return an unsupported
	// version.
	for (int maximum = 2; maximum <= 5; ++maximum)
	{
		const int highest = i2p::crypto::HighestSupportedPQVersion (5, maximum);
		assert (highest <= maximum);
		if (highest)
		{
			assert (highest >= 3);
			assert (i2p::crypto::CanPublishPQ (highest));
		}
	}
#endif

	i2p::crypto::TerminateCrypto ();
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test OpenSSL capabilities.
 *
 * Exercises the provider/algorithm capability probe used by startup and
 * the runtime ML-KEM publication gate, plus the raw Ed25519 signing
 * round trip that backs the capability claim. It does not load a
 * non-default provider or make a network connection.
 */

#include <cassert>
#include <cstdint>
#include <openssl/crypto.h>

#include "Crypto.h"
#include "Signature.h"
#if OPENSSL_PQ
#include "PostQuantum.h"
#endif

namespace
{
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

int main ()
{
	assert (i2p::crypto::InitCrypto (false));
	const auto & capabilities = i2p::crypto::GetCryptoCapabilities ();

	// These primitives are required by the router's wire protocols. The
	// LibreSSL branch reports the same capabilities through its legacy
	// helpers, so the assertions are backend-independent.
	assert (capabilities.sha256);
	assert (capabilities.sha512);
	assert (capabilities.aes256Cbc);
	assert (capabilities.aes256Ecb);
	assert (capabilities.chacha20Poly1305);
	assert (capabilities.hkdf);
	assert (capabilities.sipHash);
	assert (capabilities.ed25519);
	// A provider that advertised Ed25519 must complete raw key
	// generation, signing and verification, and reject a modified
	// signature.
	assert (CheckNativeEd25519RoundTrip ());
	// Every transport derives handshake keys with X25519, so a backend
	// that cannot generate one must fail startup.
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

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: produce signed public destinations for the Java reader.
 */
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

#include "Crypto.h"
#include "Identity.h"

namespace
{
	// A maximal frame holds a P-521 destination and signature.
	// Keep the signing key local and publish only verified frames.
	template<size_t Length, size_t Signature>
	bool Emit (i2p::data::SigningKeyType type)
	{
		using namespace i2p::data;
		auto keys = PrivateKeys::CreateRandomKeys (type, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false);
		const auto identity = keys.GetPublic ();
		std::array<uint8_t, Length + Signature> frame {};
		if (!identity || identity->GetFullLen () != Length || identity->GetSignatureLen () != Signature
			|| identity->ToBuffer (frame.data (), Length) != Length) return false;
		auto wire = std::span (frame);
		if (!keys.SignVerified (wire.first (Length), wire.last (Signature))) return false;
		return std::fwrite (frame.data (), 1, frame.size (), stdout) == frame.size ();
	}
}

int main ()
{
	using namespace i2p::data;
	if (!i2p::crypto::InitCrypto (false)) return 1;
	const bool ok = Emit<391, 64> (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519)
		&& Emit<395, 132> (SIGNING_KEY_TYPE_ECDSA_SHA512_P521) && !std::fflush (stdout);
	i2p::crypto::TerminateCrypto ();
	return ok ? 0 : 1;
}

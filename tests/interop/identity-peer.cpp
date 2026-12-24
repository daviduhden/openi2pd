/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: produce signed public destinations for the Java reader.
 */
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>

#include "Crypto.h"
#include "I2PEndian.h"
#include "Identity.h"

namespace
{
	bool ReadExact (void * buffer, size_t length)
	{
		return length == 0 || std::fread (buffer, 1, length, stdin) == length;
	}

	// Java sends destination || signature. Parse the identity first so
	// trailing bytes belong only to the declared signature extent.
	bool VerifyFrame (const std::vector<uint8_t> & frame)
	{
		using namespace i2p::data;
		if (frame.size () < DEFAULT_IDENTITY_SIZE || frame.size () > 2048) return false;
		IdentityEx identity;
		const size_t destinationLen = identity.FromBuffer (frame.data (), frame.size ());
		if (!destinationLen || destinationLen != identity.GetFullLen () || !identity.IsValid ()) return false;
		const size_t signatureLen = identity.GetSignatureLen ();
		if (!signatureLen || frame.size () != destinationLen + signatureLen) return false;
		std::vector<uint8_t> canonical (destinationLen);
		if (identity.ToBuffer (canonical.data (), canonical.size ()) != destinationLen
			|| std::memcmp (canonical.data (), frame.data (), destinationLen) != 0) return false;
		if (!identity.Verify (frame.data (), destinationLen, frame.data () + destinationLen)) return false;
		if (destinationLen < 33) return false;
		auto altered = frame;
		altered.back () ^= 1;
		if (identity.Verify (altered.data (), destinationLen, altered.data () + destinationLen)) return false;
		altered = frame;
		altered[32] ^= 1;
		if (identity.Verify (altered.data (), destinationLen, altered.data () + destinationLen)) return false;
		return true;
	}

	bool VerifyJavaDestinations ()
	{
		size_t frames = 0;
		while (true)
		{
			uint8_t header[4] {};
			const size_t count = std::fread (header, 1, sizeof (header), stdin);
			if (!count) break;
			if (count != sizeof (header)) return false;
			const uint32_t length = bufbe32toh (header);
			if (!length || length > 2048) return false;
			std::vector<uint8_t> frame (length);
			if (!ReadExact (frame.data (), frame.size ()) || !VerifyFrame (frame)) return false;
			++frames;
		}
		if (!frames) return false;
		std::printf ("Java destination frames verified: %zu\n", frames);
		return true;
	}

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

int main (int argc, char ** argv)
{
	using namespace i2p::data;
	if (argc > 2 || (argc == 2 && std::strcmp (argv[1], "--verify") != 0)) return 2;
	if (!i2p::crypto::InitCrypto (false)) return 1;
	bool ok = false;
	if (argc == 2)
		ok = VerifyJavaDestinations ();
	else
		ok = Emit<391, 64> (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519)
			&& Emit<395, 132> (SIGNING_KEY_TYPE_ECDSA_SHA512_P521) && !std::fflush (stdout);
	i2p::crypto::TerminateCrypto ();
	return ok ? 0 : 1;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test protocol bounds.
 *
 * Regression checks length handling in LeaseSet, IdentityEx and I2NP
 * parsing, requiring truncated certificates, short buffers and
 * oversized declared lengths to be rejected or clamped.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <vector>

#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"

// Regression checks for length handling in untrusted protocol payloads.
// These only exercise pure parsers and bounded helpers; no network
// setup is required.

static void TestLeaseSetTruncatedBuffer ()
{
	// A standard (DSA) identity is 387 bytes, followed by a 256-byte
	// encryption key and a 128-byte signing key. With a 771-byte buffer
	// the "num leases" byte is just past the end. Parsing must reject this
	// without reading it.
	std::vector<uint8_t> buffer (771, 0);
	uint64_t expires = 1;
	assert (!i2p::data::LeaseSetBufferValidate (buffer.data (), buffer.size (), expires));

	// ExtractExpirationTimestamp() is reached through IsNewer(). Before
	// the off-by-one fix this read buffer[771].
	i2p::data::LeaseSet leaseSet (buffer.data (), buffer.size (), false);
	assert (!leaseSet.IsValid ());
	assert (!leaseSet.IsNewer (buffer.data (), buffer.size ()));
}

static void TestLeaseSetShortBuffers ()
{
	std::array<uint8_t, 128> buffer { };
	for (size_t len = 0; len <= buffer.size (); ++len)
	{
		uint64_t expires = 0;
		assert (!i2p::data::LeaseSetBufferValidate (buffer.data (), len, expires));
	}
}

static void TestIdentityTruncation ()
{
	// IdentityEx::FromBuffer() must reject a certificate that claims more
	// bytes than the supplied buffer.
	std::array<uint8_t, i2p::data::DEFAULT_IDENTITY_SIZE> buffer { };
	htobe16buf (buffer.data () + 385, 64); // certificate length
	i2p::data::IdentityEx identity;
	assert (identity.FromBuffer (buffer.data (), buffer.size ()) == 0);

	for (size_t len = 0; len < i2p::data::DEFAULT_IDENTITY_SIZE; ++len)
	{
		i2p::data::IdentityEx truncated;
		assert (truncated.FromBuffer (buffer.data (), len) == 0);
	}
}

static void TestI2NPMessageLength ()
{
	std::array<uint8_t, 32> buffer { };

	// Anything shorter than the size field is returned unchanged.
	for (size_t len = 0; len < i2p::I2NP_HEADER_SIZE_OFFSET + 2; ++len)
		assert (i2p::GetI2NPMessageLength (buffer.data (), len) == len);

	htobe16buf (buffer.data () + i2p::I2NP_HEADER_SIZE_OFFSET, 10);
	assert (i2p::GetI2NPMessageLength (buffer.data (), buffer.size ()) == i2p::I2NP_HEADER_SIZE + 10);

	// A declared size larger than the buffer is clamped to the buffer
	// length.
	htobe16buf (buffer.data () + i2p::I2NP_HEADER_SIZE_OFFSET, 1000);
	assert (i2p::GetI2NPMessageLength (buffer.data (), buffer.size ()) == buffer.size ());
}

// Java 2.14.1 Destination.size() counts a 32-byte encryption
// key plus padding and the complete signing key plus seven bytes.
// The signed extent excludes the following protocol field.
static void TestDestinationExtents ()
{
	using namespace i2p::data;
	struct Layout
	{
		SigningKeyType type;
		size_t padding, signing, signature;
	};
	constexpr Layout layouts[] {
		{ SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, 320, 32, 64 },
		{ SIGNING_KEY_TYPE_ECDSA_SHA512_P521, 224, 132, 132 }
	};
	for (const auto & layout : layouts)
	{
		const auto size = 32 + layout.padding + layout.signing + 7;
		auto keys = PrivateKeys::CreateRandomKeys (layout.type, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, false);
		auto identity = keys.GetPublic ();
		assert (identity && identity->GetFullLen () == size);
		std::vector<uint8_t> frame (size + 1, 0xa5);
		assert (identity->ToBuffer (frame.data (), size) == size && frame.back () == 0xa5);
		assert (frame[384] == 5 && bufbe16toh (frame.data () + 385) == size - 387);
		assert (bufbe16toh (frame.data () + 387) == layout.type && bufbe16toh (frame.data () + 389) == 4);
		IdentityEx parsed;
		assert (parsed.FromBuffer (frame.data (), frame.size ()) == size);
		assert (parsed.GetFullLen () == size && parsed.GetIdentHash () == identity->GetIdentHash ());
		std::vector<uint8_t> copy (frame.size (), 0xa5);
		assert (parsed.ToBuffer (copy.data (), size) == size && copy == frame);
		std::vector<uint8_t> signature (layout.signature);
		assert (keys.SignVerified (std::span (frame).first (size), signature));
		assert (parsed.Verify (frame.data (), size, signature.data ()));
		assert (!parsed.Verify (frame.data (), frame.size (), signature.data ()));
		frame[32] ^= 1; // padding belongs to the signed bytes
		assert (!parsed.Verify (frame.data (), size, signature.data ()));
		frame[32] ^= 1;
		assert (!parsed.FromBuffer (frame.data (), size - 1) && !parsed.IsValid ());
		htobe16buf (frame.data () + 385, static_cast<uint16_t> (size - 387 + 1));
		// Type 4 retains unknown certificate data. It changes the
		// identity hash and invalidates the shorter signed record.
		assert (parsed.FromBuffer (frame.data (), frame.size ()) == frame.size ());
		assert (parsed.GetIdentHash () != identity->GetIdentHash ());
		assert (parsed.ToBuffer (copy.data (), copy.size ()) == frame.size () && copy == frame);
		assert (!parsed.Verify (frame.data (), frame.size (), signature.data ()));
	}
}

int main ()
{
	TestDestinationExtents ();
	TestLeaseSetTruncatedBuffer ();
	TestLeaseSetShortBuffers ();
	TestIdentityTruncation ();
	TestI2NPMessageLength ();
	return 0;
}

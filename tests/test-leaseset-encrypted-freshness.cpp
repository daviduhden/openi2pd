/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test leaseset encrypted freshness.
 *
 * Static checks for the encrypted LeaseSet2 client replay guard: the
 * signed outer published timestamp survives the outer-only and the
 * decrypted parse, only a strictly newer reply may replace the cached
 * entry, and a decrypted object keeps using the outer layout for later
 * Update()/IsNewer() calls.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "Blinding.h"
#include "LeaseAccess.h"
#include "Crypto.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Timestamp.h"

// No destination, socket or thread is created here. The type 5 branch
// of LeaseSetDestination::HandleDatabaseStoreMessage is private, so the
// test pins the two contracts that branch depends on: the outer
// timestamp is not replaced by the inner header, and the cache accepts
// only a strictly newer candidate.

namespace i2p::data
{
struct LeaseSet2TestAccess
{
	static size_t ExtractClientAuthData (const LeaseSet2 & leaseSet, const uint8_t * buf, size_t len,
		const uint8_t * secret, const uint8_t * subcredential, uint8_t * authCookie)
	{
		return leaseSet.ExtractClientAuthData (buf, len, secret, subcredential, authCookie);
	}
	static void FailNextClientAuthHKDF (bool fail) noexcept
	{
		LeaseSet2::SetClientAuthHKDFFailureForTesting (fail);
	}
};
}

namespace
{
using namespace i2p::data;

void AppendBe16 (std::vector<uint8_t> & buffer, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	buffer.insert (buffer.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe32 (std::vector<uint8_t> & buffer, uint32_t value)
{
	uint8_t encoded[4];
	htobe32buf (encoded, value);
	buffer.insert (buffer.end (), encoded, encoded + sizeof (encoded));
}

void AppendIdentity (std::vector<uint8_t> & buffer, const PrivateKeys & keys)
{
	auto identity = keys.GetPublic ();
	assert (identity);
	auto len = identity->GetFullLen ();
	auto offset = buffer.size ();
	buffer.resize (offset + len);
	assert (identity->ToBuffer (buffer.data () + offset, len) == len);
}

void AppendSignature (std::vector<uint8_t> & buffer, const PrivateKeys & keys)
{
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
}

// The returned vector starts with the NetDb store type, which is
// covered by the inner LeaseSet2 signature but is not part of
// LeaseSet2::GetBuffer().
std::vector<uint8_t> BuildStandardLeaseSet2 (
	const PrivateKeys & keys, uint32_t published, uint16_t expires, uint32_t leaseEnd)
{
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_STANDARD_LEASESET2);
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, 0); // flags
	AppendBe16 (buffer, 0); // empty properties
	buffer.push_back (1); // one encryption key
	AppendBe16 (buffer, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	AppendBe16 (buffer, 32);
	buffer.resize (buffer.size () + 32, 0x5A); // X25519 public key
	buffer.push_back (1); // one lease
	buffer.resize (buffer.size () + 32, 0x42); // gateway
	AppendBe32 (buffer, 0x01020304); // tunnel ID
	AppendBe32 (buffer, leaseEnd);
	AppendSignature (buffer, keys);
	return buffer;
}

// Seals an already signed inner standard LS2 exactly like
// LocalEncryptedLeaseSet2 with ENCRYPTED_LEASESET_AUTH_TYPE_NONE, but
// with an explicit published timestamp so the replay order is
// deterministic instead of depending on the wall clock.
std::vector<uint8_t> SealEncryptedLeaseSet2 (
	const PrivateKeys & keys, const std::vector<uint8_t> & inner, uint32_t published, uint16_t expires)
{
	assert (inner.size () > 1);
	auto identity = keys.GetPublic ();
	assert (identity);
	BlindedPublicKey blindedKey (identity);
	char date[9];
	i2p::util::GetDateString (published, date);
	uint8_t blindedPriv[i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH],
		blindedPub[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH];
	auto publicKeyLen = blindedKey.BlindPrivateKey (keys.GetSigningPrivateKey (), date, blindedPriv, blindedPub);
	assert (publicKeyLen == i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
	std::unique_ptr<i2p::crypto::Signer> signer (
		PrivateKeys::CreateSigner (blindedKey.GetBlindedSigType (), blindedPriv));
	memset (blindedPriv, 0, sizeof (blindedPriv)); // never keep the blinded secret around
	assert (signer);

	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	AppendBe16 (buffer, blindedKey.GetBlindedSigType ());
	buffer.insert (buffer.end (), blindedPub, blindedPub + publicKeyLen);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, 0); // flags
	size_t lenInnerPlaintext = inner.size (); // store type + LeaseSet2 body
	size_t lenOuterPlaintext = lenInnerPlaintext + 32 + 1; // inner salt + layer 1 flags
	size_t lenOuterCiphertext = lenOuterPlaintext + 32; // outer salt
	assert (lenOuterCiphertext <= 0xFFFF);
	AppendBe16 (buffer, static_cast<uint16_t> (lenOuterCiphertext));
	size_t outerSaltPos = buffer.size ();
	buffer.resize (buffer.size () + 32);
	assert (RAND_bytes (buffer.data () + outerSaltPos, 32) == 1);
	uint8_t subcredential[36];
	blindedKey.GetSubcredential (blindedPub, publicKeyLen, subcredential);
	htobe32buf (subcredential + 32, published);
	uint8_t outerKeys[64], innerKeys[64];
	assert (i2p::crypto::HKDF (buffer.data () + outerSaltPos, subcredential, 36, "ELS2_L1K", outerKeys));
	// The layer 1 plaintext is one region: the flags byte, the inner
	// salt and the inner plaintext. Reserve it once and index inside it.
	// Appending the inner salt and plaintext after an already reserved
	// region makes the sealed buffer longer than the length that its own
	// header declares, so the reader verifies a shorter prefix and the
	// outer signature fails.
	size_t outerPlaintextPos = buffer.size ();
	buffer.resize (buffer.size () + lenOuterPlaintext);
	buffer[outerPlaintextPos] = 0; // layer 1 flags: no per-client auth
	size_t innerSaltPos = outerPlaintextPos + 1;
	assert (RAND_bytes (buffer.data () + innerSaltPos, 32) == 1);
	assert (i2p::crypto::HKDF (buffer.data () + innerSaltPos, subcredential, 36, "ELS2_L2K", innerKeys));
	size_t innerPlaintextPos = innerSaltPos + 32;
	assert (innerPlaintextPos + lenInnerPlaintext == outerPlaintextPos + lenOuterPlaintext);
	buffer[innerPlaintextPos] = inner.front (); // inner store type
	memcpy (buffer.data () + innerPlaintextPos + 1, inner.data () + 1, inner.size () - 1);
	i2p::crypto::ChaCha20 (buffer.data () + innerPlaintextPos, lenInnerPlaintext, innerKeys, innerKeys + 32,
		buffer.data () + innerPlaintextPos);
	i2p::crypto::ChaCha20 (buffer.data () + outerPlaintextPos, lenOuterPlaintext, outerKeys, outerKeys + 32,
		buffer.data () + outerPlaintextPos);
	// The outer ciphertext starts at its salt and must end exactly where
	// the header says it does. The trailing signature is the only
	// remaining data.
	assert (buffer.size () == outerSaltPos + lenOuterCiphertext);
	// The signature covers the store type and everything before it.
	std::vector<uint8_t> signature (i2p::crypto::EDDSA25519_SIGNATURE_LENGTH);
	signer->Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	assert (buffer.size () == outerSaltPos + lenOuterCiphertext + signature.size ());
	return buffer;
}

std::shared_ptr<LeaseSet2> ParseOuterEncrypted (const std::vector<uint8_t> & buffer)
{
	assert (!buffer.empty ());
	return std::make_shared<LeaseSet2> (
		NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, buffer.data () + 1, buffer.size () - 1, false);
}

void TestOuterTimestampSurvivesBothParses ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	// The inner layer is valid on its own: published now - 300 and a 20
	// minute expires, so its own expiration is now + 900.
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	// A floodfill stores and serves the outer layer only, but it must
	// still record the signed published timestamp that orders the cache.
	auto olderOuter = ParseOuterEncrypted (olderBuffer);
	auto newerOuter = ParseOuterEncrypted (newerBuffer);
	assert (olderOuter->IsValid ());
	assert (newerOuter->IsValid ());
	assert (olderOuter->GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	assert (olderOuter->GetPublishedTimestamp () == now - 120);
	assert (newerOuter->GetPublishedTimestamp () == now - 60);
	// An encrypted outer layer has a signed header expiration even when
	// leases are not stored or visible before decryption.
	LeaseSet2 outerWithLeases (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, olderBuffer.data () + 1,
		olderBuffer.size () - 1, true);
	assert (outerWithLeases.IsValid () && !outerWithLeases.IsExpired ());

	// The sealer must not merely be well formed: one changed byte in the
	// signed prefix has to break the outer signature. This is the
	// negative control for the fixture above, which used to append the
	// inner salt and plaintext outside the region declared by
	// lenOuterCiphertext and so signed a longer prefix than the reader
	// verified.
	auto tampered = olderBuffer;
	tampered[tampered.size () - 65] ^= 0x01; // last ciphertext byte, before the signature
	assert (!ParseOuterEncrypted (tampered)->IsValid ());

	// A client decrypts the inner layer. The inner header must not replace
	// the outer timestamp, and the signed outer expiry stays
	// authoritative.
	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 olderDecrypted (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr, nullptr);
	// Java reads the authenticated inner structure from a stream.
	// Padding inside the outer signature does not change its identity.
	auto padded = inner;
	padded.resize (padded.size () + 16, 0);
	auto paddedBuffer = SealEncryptedLeaseSet2 (keys, padded, now - 60, 900);
	LeaseSet2 paddedDecrypted (paddedBuffer.data () + 1, paddedBuffer.size () - 1, blindedKey);
	assert (paddedDecrypted.IsValid () && paddedDecrypted.GetBufferLen () == inner.size () - 1);

	// Two valid signatures from different destination signing keys
	// do not identify the destination named by the blinded key.
	auto other = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto unrelated = BuildStandardLeaseSet2 (other, now - 300, 1200, now + 600);
	auto unrelatedBuffer = SealEncryptedLeaseSet2 (keys, unrelated, now - 60, 900);
	assert (ParseOuterEncrypted (unrelatedBuffer)->IsValid ());
	LeaseSet2 unrelatedDecrypted (unrelatedBuffer.data () + 1, unrelatedBuffer.size () - 1, blindedKey);
	assert (!unrelatedDecrypted.IsValid ());
	LeaseAccess access;
	assert (!access.Prepare (""));
	assert (access.Claim ("session").empty ());
	assert (!access.Consume (""));
	assert (access.Prepare ("session"));
	assert (!access.Prepare ("session"));
	assert (access.Claim ("unrelated").empty ());
	const auto permit = access.Claim ("session");
	assert (permit.size () == 32 && access.Claim ("session").empty ());
	assert (!access.Consume ("another"));
	assert (access.Consume (permit) && !access.Consume (permit));
	assert (access.Prepare ("session"));
	const auto pending = access.Claim ("session");
	access.Clear ();
	assert (!access.Consume (pending));
	for (int i = 0; i < 16; ++i) assert (access.Prepare (std::to_string (i)));
	assert (!access.Prepare ("overflow"));
	access.Clear ();
	const BlindedPublicKey authorized (keys.GetPublic (), true);
	const auto local = keys.GetPublic ()->GetIdentHash ();
	const auto dailyStore = authorized.GetStoreHash ();
	const auto header = "v1 example " + local.ToBase32 () + " " + authorized.ToB33 () + " psk ";
	const auto body = "\n" + std::string (32, 'x');
	assert (!access.Import (header + "1" + body));
	const auto record = header + std::to_string (now + 600) + body;
	auto invalid = record;
	invalid.at (std::string_view ("v1 example ").size () + 51) = 'b';
	assert (!access.Import (invalid) && access.List ().empty ());
	assert (access.Import (record));
	assert (!access.Import (record));
	assert (!access.Import (invalid));
	assert (!access.Import (record + "x"));
	assert (!access.Import (header + std::to_string (now + 600) + "\n" + std::string (32, '\0')));
	const auto original = access.List ();
	assert (original.size () == 1 && original.front ().alias == "example");
	assert (!access.Acquire (IdentHash {}, authorized, dailyStore));
	assert (!access.Acquire (local, authorized, authorized.GetStoreHash ("20000101")));
	assert (!access.Acquire (local, *blindedKey, dailyStore));
	auto active = access.Acquire (local, authorized, dailyStore);
	assert (active && active->label.flag == 3);
	assert (original.front ().ticket == active->label.ticket);
	LeaseSet2 wrongMode (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr,
		active->secret.data (), CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, active->label.flag);
	assert (!wrongMode.IsValid ());
	assert (access.Revoke (active->label.ticket));
	assert (active->secret.front () == 'x');
	assert (!access.Acquire (local, authorized, dailyStore));
	assert (access.Import (record));
	assert (!access.Revoke (active->label.ticket));
	access.Clear ();
	assert (access.List ().empty ());
	LeaseSet2 newerDecrypted (newerBuffer.data () + 1, newerBuffer.size () - 1, blindedKey, nullptr, nullptr);
	assert (olderDecrypted.IsValid ());
	assert (newerDecrypted.IsValid ());
	assert (olderDecrypted.GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (olderDecrypted.GetPublishedTimestamp () == now - 120);
	assert (newerDecrypted.GetPublishedTimestamp () == now - 60);
	// The inner expiration (now + 900) is clamped to the outer one.
	assert (olderDecrypted.GetExpirationTime () == static_cast<uint64_t> (now + 780) * 1000);
	assert (newerDecrypted.GetExpirationTime () == static_cast<uint64_t> (now + 840) * 1000);
	assert (olderDecrypted.GetNonExpiredLeases ().size () == 1);
}

void TestOlderReplyDoesNotReplaceNewer ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	auto newer = ParseOuterEncrypted (newerBuffer);
	auto older = ParseOuterEncrypted (olderBuffer);
	auto duplicate = ParseOuterEncrypted (newerBuffer);
	// Both replies are authentic, well formed and unexpired, so the
	// published order is the only thing that may decide the replacement.
	assert (older->IsValid () && !older->IsExpired ());
	assert (newer->IsValid () && !newer->IsExpired ());
	assert (duplicate->IsValid () && !duplicate->IsExpired ());
	assert (older->GetPublishedTimestamp () < newer->GetPublishedTimestamp ());

	// Mirror of the type 5 guard in
	// LeaseSetDestination::HandleDatabaseStoreMessage: the cached entry is
	// replaced only by a strictly newer outer published timestamp.
	auto cached = newer;
	auto store = [&cached] (const std::shared_ptr<LeaseSet2> & candidate)
	{
		if (cached->GetPublishedTimestamp () >= candidate->GetPublishedTimestamp ()) return;
		cached = candidate;
	};

	store (older); // a replayed but authentic older LeaseSet2
	assert (cached == newer);
	assert (cached->GetPublishedTimestamp () == now - 60);
	store (duplicate); // an equal timestamp is a duplicate, not a refresh
	assert (cached == newer);

	// The same strict-newer rule through the public comparison also used
	// by the type 1/3 branch.
	assert (older->IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));
	assert (!newer->IsNewer (olderBuffer.data () + 1, olderBuffer.size () - 1));
	assert (!newer->IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));

	// A genuinely newer reply still replaces the cached entry.
	auto newerStill = SealEncryptedLeaseSet2 (keys, inner, now - 30, 900);
	store (ParseOuterEncrypted (newerStill));
	assert (cached->GetPublishedTimestamp () == now - 30);
}

void TestClientAuthHKDFFailureReturnsSentinel ()
{
	using Access = i2p::data::LeaseSet2TestAccess;
	constexpr size_t AUTH_DATA_FAILED = static_cast<size_t> (-1);
	LeaseSet2 leaseSet (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);

	uint8_t subcredential[36];
	for (size_t i = 0; i < sizeof (subcredential); ++i)
		subcredential[i] = static_cast<uint8_t> (0x21 + i);
	uint8_t cookie[32];
	for (size_t i = 0; i < sizeof (cookie); ++i) cookie[i] = static_cast<uint8_t> (0x40 + i);

	i2p::crypto::X25519Keys client, ephemeral;
	assert (client.GenerateKeys () && ephemeral.GenerateKeys ());
	uint8_t clientPrivate[32];
	assert (client.GetPrivateKey (clientPrivate));

	// DH branch: a valid auth block returns its consumed length, then a
	// forced HKDF failure must return the failure sentinel rather than the
	// "no auth" zero result.
	{
		uint8_t authInput[100];
		assert (client.Agree (ephemeral.GetPublicKey (), authInput));
		memcpy (authInput + 32, client.GetPublicKey (), 32);
		memcpy (authInput + 64, subcredential, 36);
		uint8_t okm[64];
		assert (i2p::crypto::HKDF (ephemeral.GetPublicKey (), authInput, 100, "ELS2_XCA", okm));
		std::vector<uint8_t> data;
		data.push_back (0x01); // bit 0 set, scheme 0 (DH)
		data.insert (data.end (), ephemeral.GetPublicKey (), ephemeral.GetPublicKey () + 32);
		AppendBe16 (data, 1);
		data.insert (data.end (), okm + 44, okm + 52); // client ID
		uint8_t clientCookie[32];
		i2p::crypto::ChaCha20 (cookie, sizeof (cookie), okm, okm + 32, clientCookie);
		data.insert (data.end (), clientCookie, clientCookie + 32);
		uint8_t derived[32] { };
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== data.size () - 1);
		assert (!memcmp (derived, cookie, sizeof (cookie)));
		memset (derived, 0, sizeof (derived));
		Access::FailNextClientAuthHKDF (true);
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== AUTH_DATA_FAILED);
		const std::array<uint8_t, 32> zeroCookie { };
		assert (!memcmp (derived, zeroCookie.data (), sizeof (derived)));
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== data.size () - 1);
	}

	// PSK branch applies the same failure contract.
	{
		uint8_t psk[32], authSalt[32];
		for (size_t i = 0; i < sizeof (psk); ++i)
		{
			psk[i] = static_cast<uint8_t> (0x60 + i);
			authSalt[i] = static_cast<uint8_t> (0x80 + i);
		}
		uint8_t authInput[68];
		memcpy (authInput, psk, sizeof (psk));
		memcpy (authInput + 32, subcredential, 36);
		uint8_t okm[64];
		assert (i2p::crypto::HKDF (authSalt, authInput, 68, "ELS2PSKA", okm));
		std::vector<uint8_t> data;
		data.push_back (0x03); // bit 0 set, scheme 2 (PSK)
		data.insert (data.end (), authSalt, authSalt + 32);
		AppendBe16 (data, 1);
		data.insert (data.end (), okm + 44, okm + 52); // client ID
		uint8_t clientCookie[32];
		i2p::crypto::ChaCha20 (cookie, sizeof (cookie), okm, okm + 32, clientCookie);
		data.insert (data.end (), clientCookie, clientCookie + 32);
		uint8_t derived[32] { };
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== data.size () - 1);
		assert (!memcmp (derived, cookie, sizeof (cookie)));
		memset (derived, 0, sizeof (derived));
		Access::FailNextClientAuthHKDF (true);
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== AUTH_DATA_FAILED);
		assert (Access::ExtractClientAuthData (
					leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== data.size () - 1);
	}
}

void TestDecryptedLeaseSetKeepsOuterLayout ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 decrypted (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr, nullptr);
	assert (decrypted.IsValid ());
	// A successful decryption replaces the store type with the inner one,
	// but the object keeps receiving type-5 buffers for the blinded store
	// hash. The freshness comparison must therefore decode the candidate
	// with the encrypted outer layout, not with the inner type it reports.
	assert (decrypted.GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (decrypted.IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));
	assert (!decrypted.IsNewer (olderBuffer.data () + 1, olderBuffer.size () - 1));

	// The same object updated with another type-5 buffer must be re-parsed
	// as an outer layer (outer-only, no blinded key available), keeping the
	// type-5 identity and the signed outer timestamp. Parsing it with the
	// standard LeaseSet2 parser reads the ciphertext as a header and leaves
	// the object invalid.
	decrypted.Update (newerBuffer.data () + 1, newerBuffer.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetExpirationTime () == static_cast<uint64_t> (now + 840) * 1000);

	// A malformed or stale encrypted candidate keeps that valid outer
	// snapshot intact.
	const std::vector<uint8_t> outerBytes (
		decrypted.GetBuffer (), decrypted.GetBuffer () + decrypted.GetBufferLen ());
	auto tamperedOuter = newerBuffer;
	tamperedOuter[tamperedOuter.size () - 65] ^= 0x01;
	decrypted.Update (tamperedOuter.data () + 1, tamperedOuter.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetBufferLen () == outerBytes.size ());
	assert (!memcmp (decrypted.GetBuffer (), outerBytes.data (), outerBytes.size ()));
	decrypted.Update (olderBuffer.data () + 1, olderBuffer.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetBufferLen () == outerBytes.size ());
	assert (!memcmp (decrypted.GetBuffer (), outerBytes.data (), outerBytes.size ()));
}
}

int main ()
{
	TestOuterTimestampSurvivesBothParses ();
	TestOlderReplyDoesNotReplaceNewer ();
	TestClientAuthHKDFFailureReturnsSentinel ();
	TestDecryptedLeaseSetKeepsOuterLayout ();
	return 0;
}

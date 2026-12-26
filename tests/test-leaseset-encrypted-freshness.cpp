/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test leaseset encrypted freshness.
 *
 * Checks the encrypted LeaseSet2 replay guard and blind-cache
 * integration: the signed outer published timestamp survives the
 * outer-only and decrypted parse, only a strictly newer reply replaces
 * the cached entry, a decrypted object keeps using the outer layout for
 * later Update()/IsNewer() calls, cached BlindingInfo material decrypts
 * inbound/unsolicited type-5 records under both keys, negative controls
 * stay outer-only, and FLAG_BLINDED creates the default mapping.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

#include "BlindCache.h"
#include "Blinding.h"
#include "LeaseAccess.h"
#include "Crypto.h"
#include "Destination.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "NetDb.hpp"
#include "SecureBytes.h"
#include "Timestamp.h"

// The local io_context below is never run and no socket, thread or
// remote peer is created. Responses are delivered directly through the
// friend access to pin the type-5 store branch and its cache fallback.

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

namespace i2p::client
{
struct LeaseSetLookupTestAccess
{
	static void QueueWithoutTunnels (LeaseSetDestination & destination,
		std::shared_ptr<const data::BlindedPublicKey> blinded, SecureBytes && key)
	{
		const auto hash = blinded->GetStoreHash ();
		assert (!destination.RequestDestinationForSend (hash, { }, std::move (blinded), std::move (key)));
	}
	static void RetireRequest (boost::asio::io_context & service, SecureBytes && key)
	{
		LeaseSetDestination::LeaseSetRequest request (service);
		request.authSecret.swap (key);
	}
	static void Deliver (
		LeaseSetDestination & destination, const std::vector<uint8_t> & payload)
	{
		destination.HandleDatabaseStoreMessage (payload.data (), payload.size (), nullptr);
	}
	static bool AddPending (LeaseSetDestination & destination, const data::IdentHash & key,
		std::shared_ptr<const data::BlindedPublicKey> blinded,
		std::function<void (std::shared_ptr<data::LeaseSet>)> complete)
	{
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
			destination.GetService ());
		request->requestedBlindedKey = std::move (blinded);
		request->requestComplete.push_back ({ std::move (complete), { }, { } });
		return destination.m_LeaseSetRequests.emplace (key, request).second;
	}
	static bool HasPending (const LeaseSetDestination & destination, const data::IdentHash & key)
	{
		return destination.m_LeaseSetRequests.find (key) != destination.m_LeaseSetRequests.end ();
	}
	static void SetRemoteLeaseSetCap (LeaseSetDestination & destination, size_t cap)
	{
		std::lock_guard lock (destination.m_RemoteLeaseSetsMutex);
		destination.m_RemoteLeaseSetCapOverride = cap;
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
	const PrivateKeys & keys, uint32_t published, uint16_t expires, uint32_t leaseEnd,
	uint16_t flags = 0)
{
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_STANDARD_LEASESET2);
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, flags);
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

// Seals an already signed inner inner LS2 like LocalEncryptedLeaseSet2,
// with optional blinding secret and PSK per-client auth, and an explicit
// published timestamp so replay order is deterministic.
std::vector<uint8_t> SealEncryptedLeaseSet2 (
	const PrivateKeys & keys, const std::vector<uint8_t> & inner, uint32_t published, uint16_t expires,
	std::string_view secret = { }, const uint8_t * psk = nullptr)
{
	assert (inner.size () > 1);
	auto identity = keys.GetPublic ();
	assert (identity);
	BlindedPublicKey blindedKey (identity, false, secret);
	assert (blindedKey.IsValid () && (!blindedKey.RequiresSecret () || blindedKey.HasSecret ()));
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
	const size_t authDataLen = psk ? (32 + 2 + 40) : 0;
	const uint8_t layer1Flags = psk ? 0x03 : 0; // PSK per-client auth
	size_t lenOuterPlaintext = lenInnerPlaintext + 32 + 1 + authDataLen;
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
	// The layer 1 plaintext is one region: the flags byte, optional auth
	// data, the inner salt and the inner plaintext. Reserve it once and
	// index inside it.
	size_t outerPlaintextPos = buffer.size ();
	buffer.resize (buffer.size () + lenOuterPlaintext);
	buffer[outerPlaintextPos] = layer1Flags;
	uint8_t authCookie[32] { };
	if (psk)
	{
		assert (RAND_bytes (authCookie, sizeof (authCookie)) == 1);
		size_t authPos = outerPlaintextPos + 1;
		assert (RAND_bytes (buffer.data () + authPos, 32) == 1); // authSalt
		const uint8_t * authSalt = buffer.data () + authPos;
		authPos += 32;
		htobe16buf (buffer.data () + authPos, 1); // one client
		authPos += 2;
		uint8_t input[68] { };
		memcpy (input, psk, 32);
		memcpy (input + 32, subcredential, sizeof (subcredential));
		uint8_t okm[64] { };
		assert (i2p::crypto::HKDF (authSalt, input, sizeof (input), "ELS2PSKA", okm));
		memcpy (buffer.data () + authPos, okm + 44, 8); // clientID
		authPos += 8;
		uint8_t clientCookie[32] { };
		i2p::crypto::ChaCha20 (authCookie, sizeof (authCookie), okm, okm + 32, clientCookie);
		memcpy (buffer.data () + authPos, clientCookie, sizeof (clientCookie));
		authPos += 32;
		assert (authPos == outerPlaintextPos + 1 + authDataLen);
		memset (input, 0, sizeof (input));
		memset (okm, 0, sizeof (okm));
		memset (clientCookie, 0, sizeof (clientCookie));
	}
	size_t innerSaltPos = outerPlaintextPos + 1 + authDataLen;
	assert (RAND_bytes (buffer.data () + innerSaltPos, 32) == 1);
	if (psk)
	{
		uint8_t innerInput[68] { };
		memcpy (innerInput, authCookie, 32);
		memcpy (innerInput + 32, subcredential, sizeof (subcredential));
		assert (i2p::crypto::HKDF (buffer.data () + innerSaltPos, innerInput, sizeof (innerInput),
			"ELS2_L2K", innerKeys));
		memset (innerInput, 0, sizeof (innerInput));
	}
	else
		assert (i2p::crypto::HKDF (buffer.data () + innerSaltPos, subcredential, 36, "ELS2_L2K", innerKeys));
	memset (authCookie, 0, sizeof (authCookie));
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

std::array<uint8_t, 32> MakePsk (uint8_t seed)
{
	std::array<uint8_t, 32> psk { };
	for (size_t i = 0; i < psk.size (); ++i)
		psk[i] = static_cast<uint8_t> (seed + i);
	return psk;
}

IdentHash CurrentStoreHash (const PrivateKeys & keys, bool clientAuth,
	std::string_view secret, uint32_t published)
{
	char date[9] { };
	i2p::util::GetDateString (published, date);
	BlindedPublicKey key (keys.GetPublic (), clientAuth, secret);
	assert (key.IsValid ());
	return key.GetStoreHash (date);
}

bool AddBlindingCacheEntry (NetDb & db, const PrivateKeys & keys, std::string_view secret,
	uint8_t authType, const std::array<uint8_t, 32> * authKey)
{
	auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	const auto * signingKey = identity->GetSigningPublicKeyBuffer ();
	assert (signingKey && identity->GetSigningPublicKeyLen () == 32);
	BlindCacheUpdate update;
	update.unblindedKey.type = identity->GetSigningKeyType ();
	memcpy (update.unblindedKey.publicKey.data (), signingKey, 32);
	update.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	update.destination = identity;
	if (!secret.empty ()) update.secret.assign (secret);
	update.secretRequired = !secret.empty ();
	update.authType = authType;
	if (authKey) update.authKey.assign (authKey->data (), authKey->size ());
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	update.date = now;
	update.expiration = now + 3600;
	return db.AddBlindingInfo (update);
}

std::vector<uint8_t> MakeDatabaseStorePayload (
	const IdentHash & storeKey, uint8_t storeType, const std::vector<uint8_t> & bodyWithType)
{
	assert (bodyWithType.size () > 1 && bodyWithType.front () == storeType);
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, storeKey.data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = storeType;
	payload.insert (payload.end (), bodyWithType.begin () + 1, bodyWithType.end ());
	return payload;
}

class TestLeaseSetDestination : public i2p::client::LeaseSetDestination
{
public:
	TestLeaseSetDestination (
		boost::asio::io_context & service, const PrivateKeys & localKeys)
		: LeaseSetDestination (service, false)
		, m_Identity (std::make_shared<IdentityEx> (*localKeys.GetPublic ()))
	{
	}

	bool Decrypt (const uint8_t *, uint8_t *, CryptoKeyType) const override { return false; }
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	CryptoKeyType GetPreferredCryptoType () const override
	{
		return CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	}
	void HandleDataMessage (
		const uint8_t *, size_t, i2p::garlic::ECIESX25519AEADRatchetSession *) override
	{
	}
	void CreateNewLeaseSet (
		const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> &) override
	{
	}

private:
	std::shared_ptr<const IdentityEx> m_Identity;
};

void TestLookupAuthKeyRetirement ()
{
	using i2p::client::LeaseSetLookupTestAccess;
	static const uint8_t * observed = nullptr;
	const auto psk = MakePsk (0x47);
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::SecureBytes::SetWipeObserverForTest ([] (const uint8_t * bytes, size_t capacity) noexcept
	{
		if (bytes != observed) return;
		assert (capacity == 32);
		for (size_t i = 0; i < capacity; ++i) assert (bytes[i] == 0);
		observed = nullptr;
	});
	{
		boost::asio::io_context service;
		i2p::SecureBytes key (psk.data (), psk.size ());
		observed = key.data ();
		LeaseSetLookupTestAccess::RetireRequest (service, std::move (key));
		assert (key.empty () && !observed);

		// Without tunnels the handler queues a failure. Destroy
		// the service without dispatching it.
		auto destination = std::make_shared<TestLeaseSetDestination> (service, keys);
		auto blinded = std::make_shared<BlindedPublicKey> (keys.GetPublic (), true);
		key.assign (psk.data (), psk.size ());
		observed = key.data ();
		LeaseSetLookupTestAccess::QueueWithoutTunnels (*destination, blinded, std::move (key));
		assert (key.empty () && observed);
	}
	assert (!observed);
	i2p::SecureBytes::SetWipeObserverForTest (nullptr);
}

void TestNetDbEncryptedLeaseSetCacheIntegration ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const std::string secret = "netdb-cache-secret";
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, secret);
	const IdentHash outerHash = CurrentStoreHash (keys, false, secret, now);
	const IdentHash innerHash = identity->GetIdentHash ();

	// Positive: cached destination-bearing BlindingInfo decrypts the outer
	// LeaseSet2 so both the outer store key and the inner destination hash
	// are served, and the destination identity is attached to the entry.
	{
		NetDb db;
		assert (AddBlindingCacheEntry (db, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));
		assert (db.FindBlindingInfoByDestinationHash (innerHash).has_value ());
		assert (db.AddLeaseSet2 (outerHash, outer.data () + 1,
			static_cast<int> (outer.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		auto storedOuter = db.FindLeaseSet (outerHash);
		assert (storedOuter && storedOuter->IsValid ());
		assert (storedOuter->GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
		auto outerReceipt = db.GetLeaseSetReceipt (outerHash);
		assert (outerReceipt && outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
		auto storedInner = std::dynamic_pointer_cast<LeaseSet2> (db.FindLeaseSet (innerHash));
		assert (storedInner && storedInner->IsValid ());
		assert (storedInner->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
		assert (storedInner->GetIdentity ()
			&& storedInner->GetIdentity ()->GetIdentHash () == innerHash);
		assert (storedInner->IsStoreKey (innerHash));
		assert (storedInner->GetPublishedTimestamp () == now);
		// The decrypted inner entry is a local derivative with default
		// all-false receipt metadata.
		auto innerReceipt = db.GetLeaseSetReceipt (innerHash);
		assert (innerReceipt && !innerReceipt->receivedAsPublished && !innerReceipt->receivedAsReply);
		auto attached = db.FindBlindingInfoByDestinationHash (innerHash);
		assert (attached && attached->destination
			&& attached->destination->GetIdentHash () == innerHash);
		assert (db.FindBlindingInfoByBlindedStoreHash (outerHash).has_value ());

		// An older authenticated outer replay cannot roll back either key.
		auto olderOuter = SealEncryptedLeaseSet2 (keys, inner, now - 60, 600, secret);
		assert (!db.AddLeaseSet2 (outerHash, olderOuter.data () + 1,
			static_cast<int> (olderOuter.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (outerHash) == storedOuter);
		assert (db.FindLeaseSet (innerHash) == storedInner);
	}

	// PSK per-client auth cached material decrypts and installs the inner.
	{
		auto pskKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto pskIdentity = pskKeys.GetPublic ();
		const auto psk = MakePsk (0x52);
		auto pskInner = BuildStandardLeaseSet2 (pskKeys, now, 600, now + 300);
		auto pskOuter = SealEncryptedLeaseSet2 (pskKeys, pskInner, now, 600, { }, psk.data ());
		const IdentHash pskStoreHash = CurrentStoreHash (pskKeys, true, { }, now);
		NetDb db;
		assert (AddBlindingCacheEntry (db, pskKeys, { }, BLIND_CACHE_AUTH_PSK, &psk));
		assert (db.AddLeaseSet2 (pskStoreHash, pskOuter.data () + 1,
			static_cast<int> (pskOuter.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		auto storedOuter = db.FindLeaseSet (pskStoreHash);
		assert (storedOuter && storedOuter->IsValid ());
		auto storedInner = db.FindLeaseSet (pskIdentity->GetIdentHash ());
		assert (storedInner && storedInner->IsValid ()
			&& storedInner->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
		assert (storedInner->GetIdentity () == pskIdentity
			|| storedInner->GetIdentity ()->GetIdentHash () == pskIdentity->GetIdentHash ());
	}

	// Negative controls: no cache, wrong PSK key or auth scheme mismatch
	// preserve outer-only storage and never install an inner destination.
	{
		auto innerNoCache = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
		auto outerNoCache = SealEncryptedLeaseSet2 (keys, innerNoCache, now, 600);
		const IdentHash noCacheStoreHash = CurrentStoreHash (keys, false, { }, now);
		NetDb db;
		assert (db.AddLeaseSet2 (noCacheStoreHash, outerNoCache.data () + 1,
			static_cast<int> (outerNoCache.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (noCacheStoreHash));
		assert (!db.FindLeaseSet (identity->GetIdentHash ()));
	}
	{
		auto wrongKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		const auto goodPsk = MakePsk (0x71);
		const auto badPsk = MakePsk (0x81);
		auto innerPsk = BuildStandardLeaseSet2 (wrongKeys, now, 600, now + 300);
		auto outerPsk = SealEncryptedLeaseSet2 (
			wrongKeys, innerPsk, now, 600, { }, goodPsk.data ());
		const IdentHash storeHash = CurrentStoreHash (wrongKeys, true, { }, now);
		NetDb db;
		assert (AddBlindingCacheEntry (db, wrongKeys, { }, BLIND_CACHE_AUTH_PSK, &badPsk));
		assert (db.AddLeaseSet2 (storeHash, outerPsk.data () + 1,
			static_cast<int> (outerPsk.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (storeHash));
		assert (!db.FindLeaseSet (wrongKeys.GetPublic ()->GetIdentHash ()));

		// Expected auth type (PSK) does not match a no-auth outer record.
		auto innerNone = BuildStandardLeaseSet2 (wrongKeys, now, 600, now + 300);
		auto outerNone = SealEncryptedLeaseSet2 (wrongKeys, innerNone, now, 600);
		NetDb mismatchDb;
		assert (AddBlindingCacheEntry (
			mismatchDb, wrongKeys, { }, BLIND_CACHE_AUTH_PSK, &goodPsk));
		const IdentHash noneStoreHash = CurrentStoreHash (wrongKeys, true, { }, now);
		assert (mismatchDb.AddLeaseSet2 (noneStoreHash, outerNone.data () + 1,
			static_cast<int> (outerNone.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (mismatchDb.FindLeaseSet (noneStoreHash));
		assert (!mismatchDb.FindLeaseSet (wrongKeys.GetPublic ()->GetIdentHash ()));
	}

	// A published/blinded standard LeaseSet (FLAG_BLINDED) creates the
	// default cache mapping for its destination identity.
	{
		auto flagKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto flagIdentity = flagKeys.GetPublic ();
		auto flagged = BuildStandardLeaseSet2 (
			flagKeys, now, 600, now + 300, LEASESET2_FLAG_PUBLISHED_ENCRYPTED);
		const IdentHash flagHash = flagIdentity->GetIdentHash ();
		NetDb db;
		assert (db.AddLeaseSet2 (flagHash, flagged.data () + 1,
			static_cast<int> (flagged.size () - 1), NETDB_STORE_TYPE_STANDARD_LEASESET2));
		assert (db.FindLeaseSet (flagHash));
		auto byDestination = db.FindBlindingInfoByDestinationHash (flagHash);
		assert (byDestination && byDestination->destination
			&& byDestination->destination->GetIdentHash () == flagHash);
		assert (byDestination->secret.empty ());
		assert (byDestination->authType == BLIND_CACHE_AUTH_NONE);
		const auto * signingKey = flagIdentity->GetSigningPublicKeyBuffer ();
		auto bySigningKey = db.FindBlindingInfoBySigningKey (
			flagIdentity->GetSigningKeyType (),
			std::span<const uint8_t> (signingKey, flagIdentity->GetSigningPublicKeyLen ()));
		assert (bySigningKey && !bySigningKey->blindedStoreHash.IsZero ());
		assert (db.FindBlindingInfoByBlindedStoreHash (bySigningKey->blindedStoreHash));
	}
}

void TestEmptySecretMarkerCannotDecryptUnsecreted ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600);
	const IdentHash unsecretedHash = CurrentStoreHash (keys, false, { }, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	const auto * signingKey = identity->GetSigningPublicKeyBuffer ();
	assert (signingKey && identity->GetSigningPublicKeyLen () == 32);
	BlindCacheUpdate marker;
	marker.unblindedKey.type = identity->GetSigningKeyType ();
	memcpy (marker.unblindedKey.publicKey.data (), signingKey, 32);
	marker.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	marker.destination = identity;
	marker.secretRequired = true;
	marker.date = now;
	marker.expiration = now + 3600;
	NetDb db;
	assert (db.AddBlindingInfo (marker));
	auto entry = db.FindBlindingInfoBySigningKey (
		marker.unblindedKey.type,
		std::span<const uint8_t> (signingKey, 32));
	assert (entry.has_value ());
	assert (entry->secretRequired && entry->secret.empty ());
	assert (entry->blindedStoreHash.IsZero ());
	assert (!db.FindBlindingInfoByBlindedStoreHash (IdentHash { }));
	assert (db.FindBlindingInfoByDestinationHash (innerHash).has_value ());

	// Marker with no usable bytes never derives the unsecreted key or
	// decrypts with it.
	std::shared_ptr<const BlindedPublicKey> blinded;
	i2p::SecureBytes authSecret;
	assert (!BuildBlindingKeyFromCache (*entry, blinded, authSecret));
	assert (!blinded && authSecret.empty ());
	std::shared_ptr<LeaseSet2> decrypted;
	std::shared_ptr<LeaseSet2> decryptedInner;
	assert (!DecryptLeaseSet2FromCache (outer.data () + 1, outer.size () - 1,
		*entry, decrypted, decryptedInner));
	assert (!decrypted && !decryptedInner);

	// The unsecreted outer record is stored outer-only and never
	// installs the inner destination.
	assert (db.AddLeaseSet2 (unsecretedHash, outer.data () + 1,
		static_cast<int> (outer.size () - 1),
		NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
	assert (db.FindLeaseSet (unsecretedHash));
	assert (!db.FindLeaseSet (innerHash));
	assert (!db.FindBlindingInfoByBlindedStoreHash (unsecretedHash));
}

void TestDestinationEncryptedCacheFallback ()
{
	using namespace i2p::client;
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	i2p::data::netdb.ClearBlindingInfos ();
	boost::asio::io_context service;
	auto localKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, localKeys);

	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const auto psk = MakePsk (0x44);
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, { }, psk.data ());
	const IdentHash storeHash = CurrentStoreHash (keys, true, { }, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	auto payload = MakeDatabaseStorePayload (
		storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);

	// No pending request and no cached material: nothing is installed.
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	assert (!destination->FindLeaseSet (storeHash));
	assert (!destination->FindLeaseSet (innerHash));

	// Cached BlindingInfo decrypts an unsolicited encrypted LeaseSet2 and
	// installs the inner LeaseSet under both the outer store key and the
	// destination hash.
	assert (AddBlindingCacheEntry (
		i2p::data::netdb, keys, { }, BLIND_CACHE_AUTH_PSK, &psk));
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	auto cachedOuter = destination->FindLeaseSet (storeHash);
	auto cachedInner = destination->FindLeaseSet (innerHash);
	assert (cachedOuter && cachedOuter->IsValid ());
	assert (cachedInner && cachedInner->IsValid ());
	assert (cachedInner->GetIdentity ()
		&& cachedInner->GetIdentity ()->GetIdentHash () == innerHash);
	assert (cachedOuter->GetPublishedTimestamp () == now);
	assert (cachedOuter == cachedInner);
	auto outerReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	assert (outerReceipt && !outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
	auto innerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (innerReceipt && *innerReceipt == *outerReceipt);
	assert (i2p::data::netdb.FindBlindingInfoByDestinationHash (innerHash).has_value ());

	// An authentic older encrypted reply is replayed without rollback.
	auto olderOuter = SealEncryptedLeaseSet2 (keys, inner, now - 60, 600, { }, psk.data ());
	auto olderPayload = MakeDatabaseStorePayload (
		storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, olderOuter);
	LeaseSetLookupTestAccess::Deliver (*destination, olderPayload);
	assert (destination->FindLeaseSet (storeHash) == cachedOuter);
	assert (destination->FindLeaseSet (innerHash) == cachedInner);
	assert (destination->FindLeaseSet (storeHash)->GetPublishedTimestamp () == now);
	auto replayReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	assert (replayReceipt && *replayReceipt == *outerReceipt);
	auto replayInnerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (replayInnerReceipt && *replayInnerReceipt == *outerReceipt);

	// A pending encrypted lookup without request auth material falls back
	// to the router-wide cache and still completes its waiter.
	i2p::data::netdb.ClearBlindingInfos ();
	auto pendingKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto pendingIdentity = pendingKeys.GetPublic ();
	const auto pendingPsk = MakePsk (0x59);
	auto pendingInnerBytes = BuildStandardLeaseSet2 (pendingKeys, now, 600, now + 300);
	auto pendingOuterBytes = SealEncryptedLeaseSet2 (
		pendingKeys, pendingInnerBytes, now, 600, { }, pendingPsk.data ());
	const IdentHash pendingStoreHash = CurrentStoreHash (pendingKeys, true, { }, now);
	const IdentHash pendingInnerHash = pendingIdentity->GetIdentHash ();
	auto pendingPayload = MakeDatabaseStorePayload (
		pendingStoreHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, pendingOuterBytes);
	assert (AddBlindingCacheEntry (i2p::data::netdb, pendingKeys, { },
		BLIND_CACHE_AUTH_PSK, &pendingPsk));
	bool completed = false;
	std::shared_ptr<LeaseSet> completedLeaseSet;
	assert (LeaseSetLookupTestAccess::AddPending (*destination, pendingStoreHash,
		std::make_shared<BlindedPublicKey> (pendingIdentity),
		[&] (std::shared_ptr<LeaseSet> ls)
		{
			completed = true;
			completedLeaseSet = std::move (ls);
		}));
	LeaseSetLookupTestAccess::Deliver (*destination, pendingPayload);
	assert (!LeaseSetLookupTestAccess::HasPending (*destination, pendingStoreHash));
	assert (completed && completedLeaseSet && completedLeaseSet->IsValid ());
	assert (completedLeaseSet->GetIdentity ()
		&& completedLeaseSet->GetIdentity ()->GetIdentHash () == pendingInnerHash);
	auto pendingOuter = destination->FindLeaseSet (pendingStoreHash);
	auto pendingInner = destination->FindLeaseSet (pendingInnerHash);
	assert (pendingOuter && pendingInner && pendingOuter == pendingInner);
	auto pendingOuterReceipt = destination->GetRemoteLeaseSetReceipt (pendingStoreHash);
	assert (pendingOuterReceipt && !pendingOuterReceipt->receivedAsPublished
		&& pendingOuterReceipt->receivedAsReply);
	auto pendingInnerReceipt = destination->GetRemoteLeaseSetReceipt (pendingInnerHash);
	assert (pendingInnerReceipt && *pendingInnerReceipt == *pendingOuterReceipt);

	i2p::data::netdb.ClearBlindingInfos ();
}

void TestDestinationEncryptedAliasCacheCap ()
{
	using namespace i2p::client;
	i2p::data::netdb.ClearBlindingInfos ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	boost::asio::io_context service;
	auto localKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, localKeys);
	LeaseSetLookupTestAccess::SetRemoteLeaseSetCap (*destination, 2);

	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const std::string secret = "cap-secret";
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, secret);
	const IdentHash storeHash = CurrentStoreHash (keys, false, secret, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	auto payload = MakeDatabaseStorePayload (
		storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);
	assert (AddBlindingCacheEntry (
		i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));

	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	auto outerCached = destination->FindLeaseSet (storeHash);
	auto innerCached = destination->FindLeaseSet (innerHash);
	assert (outerCached && innerCached && outerCached == innerCached);
	assert (destination->GetNumRemoteLeaseSets () == 2);
	auto outerReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	auto innerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (outerReceipt && !outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
	assert (innerReceipt && *innerReceipt == *outerReceipt);

	// Equal duplicate retains both pointers and receipts.
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	assert (destination->FindLeaseSet (storeHash) == outerCached);
	assert (destination->FindLeaseSet (innerHash) == innerCached);
	assert (destination->GetNumRemoteLeaseSets () == 2);

	// Cap pressure evicts the alias first and keeps the store-key pointer.
	auto otherKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const IdentHash otherHash = otherKeys.GetPublic ()->GetIdentHash ();
	auto otherInner = BuildStandardLeaseSet2 (otherKeys, now, 600, now + 300);
	auto otherPayload = MakeDatabaseStorePayload (
		otherHash, NETDB_STORE_TYPE_STANDARD_LEASESET2, otherInner);
	LeaseSetLookupTestAccess::Deliver (*destination, otherPayload);
	assert (destination->FindLeaseSet (storeHash) == outerCached);
	assert (!destination->FindLeaseSet (innerHash));
	assert (!destination->GetRemoteLeaseSetReceipt (innerHash));
	assert (destination->FindLeaseSet (otherHash));
	assert (destination->GetNumRemoteLeaseSets () == 2);
	i2p::data::netdb.ClearBlindingInfos ();
}
}

int main ()
{
	TestLookupAuthKeyRetirement ();
	TestOuterTimestampSurvivesBothParses ();
	TestOlderReplyDoesNotReplaceNewer ();
	TestClientAuthHKDFFailureReturnsSentinel ();
	TestDecryptedLeaseSetKeepsOuterLayout ();
	TestNetDbEncryptedLeaseSetCacheIntegration ();
	TestEmptySecretMarkerCannotDecryptUnsecreted ();
	TestDestinationEncryptedCacheFallback ();
	TestDestinationEncryptedAliasCacheCap ();
	return 0;
}

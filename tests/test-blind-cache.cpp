/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test blind cache.
 *
 * Pure unit checks for raw signing-public-key blinding construction and
 * the bounded memory-only BlindCache: forward, destination-hash and
 * current-day reverse lookup, deterministic rollover, destination
 * preservation, secret/auth cleansing, log redaction, eviction and
 * unsupported-input rejection. No network, persistence or provider
 * setup beyond local key generation is used.
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "BlindCache.h"
#include "Blinding.h"
#include "Crypto.h"
#include "Ed25519.h"
#include "Identity.h"
#include "Log.h"
#include "SecureBytes.h"

namespace
{
using namespace i2p::data;

struct KeyMaterial
{
	SigningKeyType type = SIGNING_KEY_TYPE_DSA_SHA1;
	std::array<uint8_t, BLIND_CACHE_SIGNING_KEY_LENGTH> publicKey { };
	std::shared_ptr<const IdentityEx> identity;
};

KeyMaterial MakeIdentityKey (SigningKeyType type)
{
	auto keys = PrivateKeys::CreateRandomKeys (type);
	KeyMaterial result;
	result.identity = keys.GetPublic ();
	assert (result.identity && result.identity->IsValid ());
	result.type = result.identity->GetSigningKeyType ();
	assert (result.type == type);
	const uint8_t * buffer = result.identity->GetSigningPublicKeyBuffer ();
	const size_t length = result.identity->GetSigningPublicKeyLen ();
	assert (buffer && length == result.publicKey.size ());
	memcpy (result.publicKey.data (), buffer, length);
	return result;
}

std::span<const uint8_t> Span (const std::array<uint8_t, 32> & key)
{
	return std::span<const uint8_t> (key.data (), key.size ());
}

BlindedPublicKey RawKey (const KeyMaterial & material, uint8_t authType = 0,
	std::string_view secret = { })
{
	return BlindedPublicKey (material.type, Span (material.publicKey),
		authType != BLIND_CACHE_AUTH_NONE, secret);
}

std::array<uint8_t, 32> MakeAuthKey (uint8_t seed)
{
	std::array<uint8_t, 32> key { };
	for (size_t i = 0; i < key.size (); ++i)
		key[i] = static_cast<uint8_t> (seed + i);
	return key;
}

struct WipeRecord
{
	size_t length = 0;
	bool allZero = false;
};

constexpr size_t MAX_WIPE_RECORDS = 512;
WipeRecord g_Wipes[MAX_WIPE_RECORDS];
size_t g_WipeCount = 0;
bool g_WipeOverflow = false;

void RecordWipe (const uint8_t * data, size_t length) noexcept
{
	if (g_WipeCount >= MAX_WIPE_RECORDS)
	{
		g_WipeOverflow = true;
		return;
	}
	bool zero = true;
	for (size_t i = 0; i < length; ++i)
		if (data[i] != 0)
		{
			zero = false;
			break;
		}
	g_Wipes[g_WipeCount++] = { length, zero };
}

class WipeRecorder
{
public:
	WipeRecorder ()
	{
		g_WipeCount = 0;
		g_WipeOverflow = false;
		SecureBytes::SetWipeObserverForTest (&RecordWipe);
	}
	~WipeRecorder () { SecureBytes::SetWipeObserverForTest (nullptr); }
	WipeRecorder (const WipeRecorder &) = delete;
	WipeRecorder & operator= (const WipeRecorder &) = delete;

	bool Overflow () const { return g_WipeOverflow; }
	size_t Count () const { return g_WipeCount; }
	const WipeRecord & At (size_t index) const { return g_Wipes[index]; }
	bool HasFullWipe (size_t length) const
	{
		for (size_t i = 0; i < g_WipeCount; ++i)
			if (g_Wipes[i].length == length && g_Wipes[i].allZero)
				return true;
		return false;
	}
};

void TestRawSigningKeyConstruction ()
{
	const auto ed = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const std::string secret = "raw-secret-\xC3\xA9";
	BlindedPublicKey raw (ed.type, Span (ed.publicKey), false, secret);
	BlindedPublicKey expected (ed.identity, false, secret);
	assert (raw.IsValid () && expected.IsValid ());
	assert (raw.GetSigType () == ed.type);
	assert (raw.GetBlindedSigType () == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	assert (raw.GetPublicKeyLen () == ed.publicKey.size ());
	assert (!memcmp (raw.GetPublicKey (), ed.publicKey.data (), ed.publicKey.size ()));
	assert (raw.HasSecret () && raw.RequiresSecret ());
	assert (!raw.RequiresClientAuth ());
	assert (raw.ToB33 () == expected.ToB33 ());
	uint8_t rawBlinded[32] { }, expectedBlinded[32] { };
	assert (raw.GetBlindedKey ("20260101", rawBlinded) == 32);
	assert (expected.GetBlindedKey ("20260101", expectedBlinded) == 32);
	assert (!memcmp (rawBlinded, expectedBlinded, sizeof (rawBlinded)));
	const IdentHash rawHash = raw.GetStoreHash ("20260101");
	assert (!rawHash.IsZero ());
	assert (rawHash == expected.GetStoreHash ("20260101"));

	const auto red = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	BlindedPublicKey rawRed (red.type, Span (red.publicKey), true);
	BlindedPublicKey expectedRed (red.identity, true);
	assert (rawRed.IsValid () && expectedRed.IsValid ());
	assert (rawRed.RequiresClientAuth ());
	assert (!rawRed.HasSecret () && !rawRed.RequiresSecret ());
	assert (rawRed.ToB33 () == expectedRed.ToB33 ());
	assert (rawRed.GetStoreHash ("20260101")
		== expectedRed.GetStoreHash ("20260101"));

	// Unsupported signature types fail closed.
	const SigningKeyType unsupported[] = { SIGNING_KEY_TYPE_DSA_SHA1,
		SIGNING_KEY_TYPE_ECDSA_SHA256_P256,
		SIGNING_KEY_TYPE_RSA_SHA256_2048 };
	for (SigningKeyType type : unsupported)
	{
		BlindedPublicKey invalid (type, Span (ed.publicKey));
		assert (!invalid.IsValid ());
		assert (invalid.ToB33 ().empty ());
		assert (invalid.GetStoreHash ("20260101").IsZero ());
	}

	// Wrong key lengths and null-backed spans fail closed.
	std::array<uint8_t, 31> shortKey { };
	std::array<uint8_t, 33> longKey { };
	BlindedPublicKey shortRaw (ed.type,
		std::span<const uint8_t> (shortKey.data (), shortKey.size ()));
	assert (!shortRaw.IsValid ());
	BlindedPublicKey longRaw (ed.type,
		std::span<const uint8_t> (longKey.data (), longKey.size ()));
	assert (!longRaw.IsValid ());
	BlindedPublicKey nullRaw (ed.type,
		std::span<const uint8_t> (static_cast<const uint8_t *> (nullptr), 32));
	assert (!nullRaw.IsValid ());
	assert (nullRaw.GetStoreHash ("20260101").IsZero ());

	// Oversized secret is rejected without retaining secret bytes.
	const std::string oversized (MAX_BLINDING_SECRET_LENGTH + 1, 's');
	BlindedPublicKey tooLong (ed.type, Span (ed.publicKey), false, oversized);
	assert (!tooLong.IsValid ());
	assert (!tooLong.HasSecret ());
	assert (tooLong.ToB33 ().empty ());
	assert (tooLong.GetStoreHash ("20260101").IsZero ());

	// Off-curve point is rejected; derived outputs stay zeroed.
	std::array<uint8_t, 32> offCurve { };
	for (unsigned i = 0; i < 256; ++i)
	{
		offCurve[0] = static_cast<uint8_t> (i);
		if (!i2p::crypto::GetEd25519 ()->IsValidPublicKey (offCurve.data ()))
			break;
	}
	assert (!i2p::crypto::GetEd25519 ()->IsValidPublicKey (offCurve.data ()));
	BlindedPublicKey offCurveKey (ed.type, Span (offCurve));
	assert (!offCurveKey.IsValid ());
	uint8_t output[32] { };
	memset (output, 0xA5, sizeof (output));
	assert (offCurveKey.GetBlindedKey ("20260101", output) == 0);
	for (uint8_t byte : output) assert (byte == 0);
	assert (offCurveKey.GetStoreHash ("20260101").IsZero ());
}

void TestForwardDestinationAndReverseLookup ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto authKey = MakeAuthKey (0x40);
	const std::string secret = "cache-secret-A";
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	assert (cache.CurrentDate () == "20260101");
	assert (cache.Capacity () == BlindCache::DEFAULT_MAX_ENTRIES);
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), secret,
		BLIND_CACHE_AUTH_PSK, Span (authKey),
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, a.identity, 1000, 5000));
	auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (entry.has_value ());
	assert (entry->unblindedKey.type == a.type);
	assert (!memcmp (entry->unblindedKey.publicKey.data (), a.publicKey.data (),
		a.publicKey.size ()));
	assert (entry->blindedSigType == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	assert (entry->destination == a.identity);
	assert (entry->destinationHash == a.identity->GetIdentHash ());
	assert (!entry->destinationHash.IsZero ());
	assert (entry->secret.as_string_view () == secret);
	assert (entry->authType == BLIND_CACHE_AUTH_PSK);
	assert (entry->authKey.equals (Span (authKey)));
	assert (entry->date == 1000);
	assert (entry->expiration == 5000);
	assert (entry->derivationDate == "20260101");
	const IdentHash expectedHash
		= RawKey (a, BLIND_CACHE_AUTH_PSK, secret).GetStoreHash ("20260101");
	assert (!expectedHash.IsZero ());
	assert (entry->blindedStoreHash == expectedHash);

	auto byDestination = cache.GetByDestinationHash (a.identity->GetIdentHash ());
	assert (byDestination.has_value ());
	assert (byDestination->unblindedKey == entry->unblindedKey);
	auto byReverse = cache.GetByBlindedStoreHash (expectedHash);
	assert (byReverse.has_value ());
	assert (byReverse->unblindedKey == entry->unblindedKey);
	auto byIdentity = cache.GetBySigningKey (*a.identity);
	assert (byIdentity.has_value ());
	assert (byIdentity->unblindedKey == entry->unblindedKey);

	const IdentHash zeroHash { };
	assert (zeroHash.IsZero ());
	assert (!cache.GetByDestinationHash (zeroHash));
	assert (!cache.GetByBlindedStoreHash (zeroHash));
	assert (cache.Size () == 1);
	auto snapshots = cache.Snapshot ();
	assert (snapshots.size () == 1);
	assert (snapshots[0].secret == entry->secret);
	assert (snapshots[0].authKey == entry->authKey);
}

void TestBlindedSigTypeSelection ()
{
	const auto ed = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto red = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto other = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));

	// Default blinded type is RedDSA.
	assert (cache.AddOrUpdate (ed.type, Span (ed.publicKey)));
	auto edEntry = cache.GetBySigningKey (ed.type, Span (ed.publicKey));
	assert (edEntry.has_value ());
	assert (edEntry->blindedSigType == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);

	// Explicit RedDSA selection is accepted.
	assert (cache.AddOrUpdate (red.type, Span (red.publicKey), { },
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519));
	auto redEntry = cache.GetBySigningKey (red.type, Span (red.publicKey));
	assert (redEntry.has_value ());
	assert (redEntry->blindedSigType == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);

	// Unsupported custom blinded types are rejected without insertion.
	assert (!cache.AddOrUpdate (other.type, Span (other.publicKey), { },
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519));
	assert (!cache.AddOrUpdate (other.type, Span (other.publicKey), { },
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_DSA_SHA1));
	assert (!cache.GetBySigningKey (other.type, Span (other.publicKey)));
}

void TestUpdatePreservesDestination ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto authKey = MakeAuthKey (0x51);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "first-secret",
		BLIND_CACHE_AUTH_PSK, Span (authKey),
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, a.identity, 100, 200));
	auto first = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (first.has_value ());
	const IdentHash oldStoreHash = first->blindedStoreHash;

	// Updating key metadata without a destination preserves the existing
	// destination/hash mapping and creation date; expiration is updated.
	const std::string updatedSecret = "second-secret";
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), updatedSecret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 0, 300));
	auto second = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (second.has_value ());
	assert (second->destination == a.identity);
	assert (second->destinationHash == a.identity->GetIdentHash ());
	assert (second->secret.as_string_view () == updatedSecret);
	assert (second->authType == BLIND_CACHE_AUTH_NONE);
	assert (second->authKey.empty ());
	assert (second->date == 100);
	assert (second->expiration == 300);
	const IdentHash newStoreHash
		= RawKey (a, BLIND_CACHE_AUTH_NONE, updatedSecret).GetStoreHash ("20260101");
	assert (newStoreHash != oldStoreHash);
	assert (second->blindedStoreHash == newStoreHash);
	assert (!cache.GetByBlindedStoreHash (oldStoreHash));
	assert (cache.GetByBlindedStoreHash (newStoreHash));
	assert (cache.GetByDestinationHash (a.identity->GetIdentHash ()));

	// An explicit date updates the creation/update timestamp; expiration
	// zero clears expiry.
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), updatedSecret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 400, 0));
	auto third = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (third.has_value ());
	assert (third->date == 400);
	assert (third->expiration == 0);
	assert (third->destination == a.identity);
}

void TestSetBlindedDestination ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	const std::string secret = "key-only-secret";
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), secret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 50, 0));

	// No implicit creation when createIfMissing is false.
	assert (!cache.SetBlindedDestination (b.identity, false));
	assert (!cache.GetBySigningKey (b.type, Span (b.publicKey)));
	assert (!cache.GetByDestinationHash (b.identity->GetIdentHash ()));

	// Existing key-only entry receives a destination and hash mapping.
	assert (cache.SetBlindedDestination (a.identity, false));
	auto attached = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (attached.has_value ());
	assert (attached->destination == a.identity);
	assert (attached->destinationHash == a.identity->GetIdentHash ());
	assert (attached->secret.as_string_view () == secret);
	assert (attached->date == 50);
	assert (cache.GetByDestinationHash (a.identity->GetIdentHash ()));
	assert (cache.GetByBlindedStoreHash (attached->blindedStoreHash));

	// Explicit creation creates a default RedDSA key-only entry.
	assert (cache.SetBlindedDestination (b.identity, true, 700, 900));
	auto created = cache.GetBySigningKey (b.type, Span (b.publicKey));
	assert (created.has_value ());
	assert (created->destination == b.identity);
	assert (created->destinationHash == b.identity->GetIdentHash ());
	assert (created->blindedSigType == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	assert (created->secret.empty ());
	assert (created->authType == BLIND_CACHE_AUTH_NONE);
	assert (created->authKey.empty ());
	assert (created->date == 700);
	assert (created->expiration == 900);
	assert (cache.GetByDestinationHash (b.identity->GetIdentHash ()));
	assert (cache.GetByBlindedStoreHash (created->blindedStoreHash));

	// Re-attaching to an existing entry preserves its timestamps/secret.
	assert (cache.SetBlindedDestination (b.identity, false));
	auto retained = cache.GetBySigningKey (b.type, Span (b.publicKey));
	assert (retained.has_value ());
	assert (retained->date == 700);
	assert (retained->expiration == 900);
	assert (retained->destination == b.identity);

	// const IdentityEx overload also attaches without creating.
	const auto c = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	assert (!cache.SetBlindedDestination (*c.identity, false));
	assert (cache.SetBlindedDestination (*c.identity, true, 800, 0));
	assert (cache.GetByDestinationHash (c.identity->GetIdentHash ()));
}

void TestDailyRollover ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	const std::string secret = "roll-secret";
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), secret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, a.identity, 10, 0));
	auto before = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (before.has_value ());
	const IdentHash dayOneHash
		= RawKey (a, BLIND_CACHE_AUTH_NONE, secret).GetStoreHash ("20260101");
	const IdentHash dayTwoHash
		= RawKey (a, BLIND_CACHE_AUTH_NONE, secret).GetStoreHash ("20260102");
	assert (dayOneHash != dayTwoHash);
	assert (before->blindedStoreHash == dayOneHash);
	assert (cache.GetByBlindedStoreHash (dayOneHash));
	assert (!cache.GetByBlindedStoreHash (dayTwoHash));

	assert (cache.Rollover ("20260102"));
	assert (cache.CurrentDate () == "20260102");
	assert (!cache.GetByBlindedStoreHash (dayOneHash));
	auto after = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (after.has_value ());
	assert (after->blindedStoreHash == dayTwoHash);
	assert (after->derivationDate == "20260102");
	assert (cache.GetByBlindedStoreHash (dayTwoHash));
	assert (cache.GetByDestinationHash (a.identity->GetIdentHash ()));
	assert (after->destination == a.identity);

	// Invalid rollover dates keep previous date/index intact.
	assert (!cache.Rollover ("2026010"));
	assert (!cache.Rollover ("2026O102"));
	assert (!cache.Rollover (""));
	assert (cache.CurrentDate () == "20260102");
	assert (!cache.GetByBlindedStoreHash (dayOneHash));
	assert (cache.GetByBlindedStoreHash (dayTwoHash));

	// Unix timestamp injection selects the same UTC date format.
	BlindCache timed;
	assert (timed.RolloverForTime (1767225600ULL));
	assert (timed.CurrentDate () == "20260101");
	BlindCache empty;
	assert (empty.Rollover ("20260101"));
	assert (empty.CurrentDate () == "20260101");
}

void TestRemovePruneClearAndCapacity ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto c = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto d = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	BlindCache cache (3);
	assert (cache.Capacity () == 3);
	assert (cache.Rollover ("20260101"));
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "a",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, a.identity, 1, 0));
	assert (cache.AddOrUpdate (b.type, Span (b.publicKey), "b",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, b.identity, 2, 100));
	assert (cache.AddOrUpdate (c.type, Span (c.publicKey), "c",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, c.identity, 3, 200));
	assert (cache.Size () == 3);
	auto bEntry = cache.GetBySigningKey (b.type, Span (b.publicKey));
	auto cEntry = cache.GetBySigningKey (c.type, Span (c.publicKey));
	assert (bEntry.has_value () && cEntry.has_value ());
	const IdentHash bDestinationHash = b.identity->GetIdentHash ();
	const IdentHash bStoreHash = bEntry->blindedStoreHash;
	const IdentHash cDestinationHash = c.identity->GetIdentHash ();
	const IdentHash cStoreHash = cEntry->blindedStoreHash;

	// Updating an existing entry preserves its eviction order.
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "a-updated",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 0, 0));
	auto updatedA = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (updatedA.has_value ());
	assert (updatedA->date == 1);
	assert (updatedA->destination == a.identity);
	const IdentHash updatedAStoreHash = updatedA->blindedStoreHash;

	// Adding a fourth key evicts the oldest inserted entry (a).
	assert (cache.AddOrUpdate (d.type, Span (d.publicKey), "d",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, d.identity, 4, 0));
	assert (cache.Size () == 3);
	assert (!cache.GetBySigningKey (a.type, Span (a.publicKey)));
	assert (!cache.GetByDestinationHash (a.identity->GetIdentHash ()));
	assert (!cache.GetByBlindedStoreHash (updatedAStoreHash));
	assert (cache.GetBySigningKey (b.type, Span (b.publicKey)));
	assert (cache.GetBySigningKey (c.type, Span (c.publicKey)));
	assert (cache.GetBySigningKey (d.type, Span (d.publicKey)));

	// Prune removes only entries with finite expiration <= now.
	assert (cache.Prune (99) == 0);
	assert (cache.Size () == 3);
	assert (cache.Prune (100) == 1);
	assert (!cache.GetBySigningKey (b.type, Span (b.publicKey)));
	assert (!cache.GetByDestinationHash (bDestinationHash));
	assert (!cache.GetByBlindedStoreHash (bStoreHash));
	assert (cache.Size () == 2);
	assert (cache.Prune (200) == 1);
	assert (!cache.GetBySigningKey (c.type, Span (c.publicKey)));
	assert (!cache.GetByDestinationHash (cDestinationHash));
	assert (!cache.GetByBlindedStoreHash (cStoreHash));
	assert (cache.Size () == 1);
	assert (cache.Prune (std::numeric_limits<uint64_t>::max ()) == 0);
	assert (cache.Size () == 1);

	// Remove by key clears all indexes; a second remove is false.
	assert (cache.Remove (d.type, Span (d.publicKey)));
	assert (!cache.Remove (d.type, Span (d.publicKey)));
	assert (!cache.Remove (BlindCacheKey { d.type, d.publicKey }));
	assert (cache.Size () == 0);
	assert (!cache.GetBySigningKey (d.type, Span (d.publicKey)));

	// Clear removes entries while preserving the active date.
	assert (cache.AddOrUpdate (d.type, Span (d.publicKey), "d2",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, d.identity, 5, 0));
	assert (cache.Size () == 1);
	cache.Clear ();
	assert (cache.Size () == 0);
	assert (cache.CurrentDate () == "20260101");
	assert (!cache.GetBySigningKey (d.type, Span (d.publicKey)));
	assert (!cache.GetByDestinationHash (d.identity->GetIdentHash ()));

	// Capacity is clamped to the documented 1..64 range.
	BlindCache zeroCapacity (0);
	assert (zeroCapacity.Capacity () == 1);
	BlindCache oversizedCapacity (1000);
	assert (oversizedCapacity.Capacity () == BlindCache::MAX_ENTRIES);
}

void TestUnsupportedInputs ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto other = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto authKey = MakeAuthKey (0x60);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	const std::string_view noSecret { };

	assert (!cache.AddOrUpdate (SIGNING_KEY_TYPE_DSA_SHA1,
		Span (a.publicKey)));
	assert (!cache.AddOrUpdate (SIGNING_KEY_TYPE_ECDSA_SHA256_P256,
		Span (a.publicKey)));
	std::array<uint8_t, 31> shortKey { };
	std::array<uint8_t, 33> longKey { };
	assert (!cache.AddOrUpdate (a.type,
		std::span<const uint8_t> (shortKey.data (), shortKey.size ())));
	assert (!cache.AddOrUpdate (a.type,
		std::span<const uint8_t> (longKey.data (), longKey.size ())));
	assert (!cache.AddOrUpdate (a.type,
		std::span<const uint8_t> (static_cast<const uint8_t *> (nullptr), 32)));

	std::array<uint8_t, 32> offCurve { };
	for (unsigned i = 0; i < 256; ++i)
	{
		offCurve[0] = static_cast<uint8_t> (i);
		if (!i2p::crypto::GetEd25519 ()->IsValidPublicKey (offCurve.data ()))
			break;
	}
	assert (!i2p::crypto::GetEd25519 ()->IsValidPublicKey (offCurve.data ()));
	assert (!cache.AddOrUpdate (a.type, Span (offCurve)));

	const std::string oversized (MAX_BLINDING_SECRET_LENGTH + 1, 'x');
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), oversized));

	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		static_cast<uint8_t> (2)));
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		static_cast<uint8_t> (4)));
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_DH));
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_PSK,
		std::span<const uint8_t> (authKey.data (), authKey.size () - 1)));
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_NONE, Span (authKey)));
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519));

	// Destination must match the signing key and be a valid IdentityEx.
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, other.identity));
	auto invalidIdentity = std::make_shared<IdentityEx> ();
	assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), noSecret,
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, invalidIdentity));
	assert (!cache.SetBlindedDestination (invalidIdentity, true));
	std::shared_ptr<const IdentityEx> emptyIdentity;
	assert (!cache.SetBlindedDestination (emptyIdentity, true));

	assert (!cache.GetBySigningKey (SIGNING_KEY_TYPE_DSA_SHA1,
		Span (a.publicKey)));
	assert (!cache.GetBySigningKey (a.type,
		std::span<const uint8_t> (shortKey.data (), shortKey.size ())));
	assert (!cache.Remove (SIGNING_KEY_TYPE_DSA_SHA1, Span (a.publicKey)));
	assert (!cache.Remove (BlindCacheKey { }));
	assert (!cache.GetBySigningKey (*other.identity));
	assert (cache.Size () == 0);
}

void TestSecretCleansingAndLogRedaction ()
{
	const std::string secretMarker = "CACHE-SECRET-MARKER-9f21";
	const std::string authMarker = "CACHE-AUTH-MARKER-7c4d";
	assert (authMarker.size () <= BLIND_CACHE_AUTH_KEY_LENGTH);
	std::array<uint8_t, BLIND_CACHE_AUTH_KEY_LENGTH> authKey { };
	authKey.fill (static_cast<uint8_t> ('Z'));
	memcpy (authKey.data (), authMarker.data (), authMarker.size ());

	WipeRecorder wipes;
	{
		const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		auto & logger = i2p::log::Logger ();
		LogPrint (eLogWarning, "blind-cache-redaction-capture-begin");
		const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
		assert (!before.empty ());
		const uint64_t sequence = before.back ().sequence;

		assert (cache.AddOrUpdate (a.type, Span (a.publicKey), secretMarker,
			BLIND_CACHE_AUTH_PSK, Span (authKey),
			SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, a.identity, 10, 0));
		auto snapshot = cache.GetBySigningKey (a.type, Span (a.publicKey));
		assert (snapshot.has_value ());
		assert (cache.Rollover ("20260102"));
		const std::string oversized
			= secretMarker + std::string (MAX_BLINDING_SECRET_LENGTH, 'x');
		assert (!cache.AddOrUpdate (a.type, Span (a.publicKey), oversized));
		cache.Clear ();

		for (const auto & record
			: logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY))
		{
			assert (record.text.find (secretMarker) == std::string::npos);
			assert (record.text.find (authMarker) == std::string::npos);
		}
	}
	assert (!wipes.Overflow ());
	assert (wipes.Count () > 0);
	for (size_t i = 0; i < wipes.Count (); ++i)
		assert (wipes.At (i).allZero);
	assert (wipes.HasFullWipe (secretMarker.size ()));
	assert (wipes.HasFullWipe (BLIND_CACHE_AUTH_KEY_LENGTH));
}
} // namespace

int main ()
{
	TestRawSigningKeyConstruction ();
	TestForwardDestinationAndReverseLookup ();
	TestBlindedSigTypeSelection ();
	TestUpdatePreservesDestination ();
	TestSetBlindedDestination ();
	TestDailyRollover ();
	TestRemovePruneClearAndCapacity ();
	TestUnsupportedInputs ();
	TestSecretCleansingAndLogRedaction ();
	return 0;
}

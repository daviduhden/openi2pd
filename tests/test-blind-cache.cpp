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
#include <vector>

#include "Base.h"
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
using i2p::SecureBytes;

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

void TestSecretMarkerInvariants ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto c = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto d = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto e = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto f = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	const uint64_t initialRevision = cache.StateRevision ();

	// Unmarked empty secret is the ordinary unsecreted entry.
	BlindCacheUpdate plain;
	plain.unblindedKey = { a.type, a.publicKey };
	plain.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	assert (cache.AddOrUpdate (plain));
	assert (cache.StateRevision () > initialRevision);
	auto plainEntry = cache.GetBySigningKey (a.type, Span (a.publicKey));
	assert (plainEntry.has_value ());
	assert (!plainEntry->secretRequired && plainEntry->secret.empty ());
	assert (!plainEntry->blindedStoreHash.IsZero ());
	auto plainCopy = *plainEntry;
	auto plainMoved = std::move (plainCopy);
	assert (!plainMoved.secretRequired && plainMoved.secret.empty ());

	// Marker false with non-empty secret is rejected without insertion.
	BlindCacheUpdate invalidMarker;
	invalidMarker.unblindedKey = { b.type, b.publicKey };
	invalidMarker.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	invalidMarker.secret.assign ("invalid-marker-secret");
	assert (!cache.AddOrUpdate (invalidMarker));
	assert (!cache.GetBySigningKey (b.type, Span (b.publicKey)));
	const uint64_t afterReject = cache.StateRevision ();

	// Marker true accepts a zero-byte secret, never derives an
	// unsecreted reverse key and preserves the marker everywhere.
	BlindCacheUpdate marked;
	marked.unblindedKey = { b.type, b.publicKey };
	marked.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	marked.destination = b.identity;
	marked.secretRequired = true;
	marked.date = 123;
	marked.expiration = 456;
	assert (cache.AddOrUpdate (marked));
	assert (cache.StateRevision () > afterReject);
	auto markedEntry = cache.GetBySigningKey (b.type, Span (b.publicKey));
	assert (markedEntry.has_value ());
	assert (markedEntry->secretRequired && markedEntry->secret.empty ());
	assert (markedEntry->destination == b.identity);
	assert (markedEntry->destinationHash == b.identity->GetIdentHash ());
	assert (markedEntry->blindedStoreHash.IsZero ());
	assert (!cache.GetByBlindedStoreHash (IdentHash { }));
	assert (cache.GetByDestinationHash (b.identity->GetIdentHash ()).has_value ());
	const BlindCacheEntry copied = *markedEntry;
	assert (copied.secretRequired && copied.secret.empty ());
	BlindCacheEntry moved = copied;
	BlindCacheEntry movedTarget = std::move (moved);
	assert (movedTarget.secretRequired && movedTarget.secret.empty ());
	assert (cache.Rollover ("20260102"));
	auto rolled = cache.GetBySigningKey (b.type, Span (b.publicKey));
	assert (rolled.has_value ());
	assert (rolled->secretRequired && rolled->secret.empty ());
	assert (rolled->destination == b.identity);
	assert (rolled->blindedStoreHash.IsZero ());
	assert (!cache.GetByBlindedStoreHash (IdentHash { }));

	// Attaching a destination preserves an existing marker.
	BlindCacheUpdate cMarked;
	cMarked.unblindedKey = { c.type, c.publicKey };
	cMarked.secretRequired = true;
	assert (cache.AddOrUpdate (cMarked));
	assert (cache.SetBlindedDestination (c.identity, false));
	auto cAttached = cache.GetBySigningKey (c.type, Span (c.publicKey));
	assert (cAttached.has_value ());
	assert (cAttached->secretRequired && cAttached->secret.empty ());
	assert (cAttached->destination == c.identity);
	assert (cAttached->blindedStoreHash.IsZero ());

	// Prune retains markers on surviving entries.
	assert (cache.Prune (0) == 0);
	auto bRetained = cache.GetBySigningKey (b.type, Span (b.publicKey));
	assert (bRetained && bRetained->secretRequired);

	// Replacing a non-empty secret with an empty marker clears the
	// old reverse hash and secret bytes; replacing it again restores
	// a marker with non-empty bytes and reverse lookup.
	assert (cache.AddOrUpdate (d.type, Span (d.publicKey), "old-secret",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, d.identity, 1, 0));
	auto dSecret = cache.GetBySigningKey (d.type, Span (d.publicKey));
	assert (dSecret && dSecret->secretRequired
		&& dSecret->secret.as_string_view () == "old-secret");
	const IdentHash oldHash = dSecret->blindedStoreHash;
	assert (!oldHash.IsZero ());
	BlindCacheUpdate dEmpty;
	dEmpty.unblindedKey = { d.type, d.publicKey };
	dEmpty.destination = d.identity;
	dEmpty.secretRequired = true;
	dEmpty.date = 1;
	assert (cache.AddOrUpdate (dEmpty));
	auto dCleared = cache.GetBySigningKey (d.type, Span (d.publicKey));
	assert (dCleared.has_value ());
	assert (dCleared->secretRequired && dCleared->secret.empty ());
	assert (dCleared->blindedStoreHash.IsZero ());
	assert (dCleared->destination == d.identity);
	assert (!cache.GetByBlindedStoreHash (oldHash));
	BlindCacheUpdate dNew;
	dNew.unblindedKey = { d.type, d.publicKey };
	dNew.destination = d.identity;
	dNew.secretRequired = true;
	dNew.secret.assign ("new-secret");
	dNew.date = 1;
	assert (cache.AddOrUpdate (dNew));
	auto dRestored = cache.GetBySigningKey (d.type, Span (d.publicKey));
	assert (dRestored.has_value ());
	assert (dRestored->secretRequired
		&& dRestored->secret.as_string_view () == "new-secret");
	assert (!dRestored->blindedStoreHash.IsZero ());
	assert (cache.GetByBlindedStoreHash (dRestored->blindedStoreHash));

	// Convenience overload sets the marker for non-empty secrets and
	// accepts an explicit empty marker.
	assert (cache.AddOrUpdate (e.type, Span (e.publicKey), { },
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 1, 0, true));
	auto eEntry = cache.GetBySigningKey (e.type, Span (e.publicKey));
	assert (eEntry && eEntry->secretRequired && eEntry->secret.empty ());

	// Marker-true oversized secrets and off-curve marked keys fail.
	BlindCacheUpdate oversized;
	oversized.unblindedKey = { f.type, f.publicKey };
	oversized.secretRequired = true;
	oversized.secret.assign (
		std::string (MAX_BLINDING_SECRET_LENGTH + 1, 'x'));
	assert (!cache.AddOrUpdate (oversized));
	std::array<uint8_t, 32> offCurve { };
	for (unsigned i = 0; i < 256; ++i)
	{
		offCurve[0] = static_cast<uint8_t> (i);
		if (!i2p::crypto::GetEd25519 ()->IsValidPublicKey (offCurve.data ()))
			break;
	}
	BlindCacheUpdate offCurveUpdate;
	offCurveUpdate.unblindedKey = { f.type, offCurve };
	offCurveUpdate.secretRequired = true;
	assert (!cache.AddOrUpdate (offCurveUpdate));
	assert (!cache.GetBySigningKey (f.type,
		std::span<const uint8_t> (offCurve.data (), offCurve.size ())));
	for (const auto & snapshot : cache.Snapshot ())
	{
		if (snapshot.unblindedKey == BlindCacheKey { b.type, b.publicKey })
			assert (snapshot.secretRequired && snapshot.secret.empty ());
		if (snapshot.unblindedKey == BlindCacheKey { c.type, c.publicKey })
			assert (snapshot.secretRequired && snapshot.secret.empty ());
	}
}

void TestStateRevision ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.StateRevision () == 0);
	assert (cache.Rollover ("20260101"));
	assert (cache.StateRevision () == 0);
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "r1",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 100, 200));
	const uint64_t added = cache.StateRevision ();
	assert (added == 1);
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "r2",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 100, 200));
	assert (cache.StateRevision () == added + 1);
	assert (cache.Rollover ("20260102"));
	assert (cache.StateRevision () == added + 1);
	assert (cache.Prune (199) == 0);
	assert (cache.StateRevision () == added + 1);
	assert (cache.SetBlindedDestination (a.identity, false));
	const uint64_t attached = cache.StateRevision ();
	assert (attached == added + 2);
	assert (cache.SetBlindedDestination (a.identity, false));
	assert (cache.StateRevision () == attached + 1);
	const uint64_t reattached = cache.StateRevision ();
	assert (!cache.Remove (BlindCacheKey { }));
	assert (cache.StateRevision () == reattached);
	assert (cache.Prune (200) == 1);
	assert (cache.StateRevision () == reattached + 1);
	const uint64_t pruned = cache.StateRevision ();
	assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "r3",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, nullptr, 100, 0));
	assert (cache.Remove (a.type, Span (a.publicKey)));
	assert (cache.StateRevision () == pruned + 2);
	const uint64_t removed = cache.StateRevision ();
	assert (!cache.Remove (a.type, Span (a.publicKey)));
	assert (cache.StateRevision () == removed);
	cache.Clear ();
	assert (cache.StateRevision () == removed + 1);
	const uint64_t cleared = cache.StateRevision ();
	cache.Clear ();
	assert (cache.StateRevision () == cleared + 1);
}

std::string SerializedView (const SecureBytes & bytes)
{
	return std::string (bytes.as_string_view ());
}

std::string FirstDataLine (const std::string & text)
{
	size_t pos = 0;
	while (pos < text.size ())
	{
		const size_t end = text.find ('\n', pos);
		const size_t lineEnd = end == std::string::npos ? text.size () : end;
		std::string_view line (text.data () + pos, lineEnd - pos);
		if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
		if (!line.empty () && line.front () != '#') return std::string (line);
		if (end == std::string::npos) break;
		pos = end + 1;
	}
	return { };
}

std::vector<std::string> SplitFields (std::string_view line)
{
	std::vector<std::string> fields;
	size_t start = 0;
	for (size_t i = 0; i < line.size () && fields.size () < 7; ++i)
	{
		if (line[i] != ',') continue;
		fields.emplace_back (line.substr (start, i - start));
		start = i + 1;
	}
	fields.emplace_back (line.substr (start));
	return fields;
}

std::string JoinFields (const std::vector<std::string> & fields)
{
	std::string line;
	for (size_t i = 0; i < fields.size (); ++i)
	{
		if (i) line.push_back (',');
		line += fields[i];
	}
	return line;
}

std::string ReplaceField (const std::string & line, size_t index,
	const std::string & value)
{
	auto fields = SplitFields (line);
	assert (fields.size () == 8);
	fields[index] = value;
	return JoinFields (fields);
}

void TestPersistedCodecFormatAndRoundTrip ()
{
	using namespace i2p::data;
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto c = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto authKey = MakeAuthKey (0x33);
	const std::string secret = "codec-secret-\xC3\xA9";

	auto populate = [] (BlindCache & cache)
	{
		assert (cache.Rollover ("20260101"));
	};
	BlindCache source;
	populate (source);
	BlindCacheUpdate rich;
	rich.unblindedKey = { a.type, a.publicKey };
	rich.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	rich.destination = a.identity;
	rich.secretRequired = true;
	rich.secret.assign (secret);
	rich.authType = BLIND_CACHE_AUTH_PSK;
	rich.authKey.assign (authKey.data (), authKey.size ());
	rich.date = 1700000000;
	rich.expiration = 1800000000;
	assert (source.AddOrUpdate (rich));
	BlindCacheUpdate zeroDate;
	zeroDate.unblindedKey = { b.type, b.publicKey };
	zeroDate.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	zeroDate.date = 0;
	assert (source.AddOrUpdate (zeroDate));

	// A new update with date zero takes the current time. Only the
	// persisted format treats zero as a literal creation timestamp.
	auto serializeWithZeroDate = [&zeroDate] (const BlindCache & cache,
		SecureBytes & output)
	{
		auto snapshot = cache.CapturePersistedSnapshot ();
		for (auto & entry : snapshot.entries)
			if (entry.unblindedKey == zeroDate.unblindedKey)
			{
				assert (entry.date != 0);
				entry.date = 0;
			}
		assert (cache.SerializePersisted (snapshot, output));
	};
	SecureBytes serialized;
	serializeWithZeroDate (source, serialized);
	const std::string text = SerializedView (serialized);
	assert (text.size () <= BlindCache::PERSISTED_MAX_FILE_SIZE);
	const size_t firstNewline = text.find ('\n');
	assert (firstNewline != std::string::npos);
	assert (std::string_view (text).substr (0, firstNewline)
		== BlindCache::PERSISTED_HEADER);
	assert (text.ends_with ("\n"));
	assert (text.find ('\r') == std::string::npos);
	assert (text.find ("\n\n") == std::string::npos);
	size_t lineCount = 0;
	size_t pos = firstNewline + 1;
	std::array<std::string, 2> lines;
	while (pos < text.size ())
	{
		const size_t end = text.find ('\n', pos);
		const size_t lineEnd = end == std::string::npos ? text.size () : end;
		const std::string line = text.substr (pos, lineEnd - pos);
		assert (!line.empty () && line.size ()
			<= BlindCache::PERSISTED_MAX_LINE_LENGTH);
		assert (line.front () != '#');
		const auto fields = SplitFields (line);
		assert (fields.size () == 8);
		for (size_t i = 0; i < 4; ++i)
			assert (!fields[i].empty ());
		assert (fields[4].size () == 44);
		assert (lineCount < lines.size ());
		lines[lineCount++] = line;
		pos = lineEnd == text.size () ? text.size () : lineEnd + 1;
	}
	assert (lineCount == 2);

	// Deterministic output regardless of insertion order.
	BlindCache reordered;
	populate (reordered);
	assert (reordered.AddOrUpdate (zeroDate));
	assert (reordered.AddOrUpdate (rich));
	SecureBytes second;
	serializeWithZeroDate (reordered, second);
	assert (second.as_string_view () == serialized.as_string_view ());

	// Timestamp 0 is explicit; an unsecreted entry has empty optional
	// fields; expiration is negative with an auth key and destination.
	bool sawZeroDate = false;
	bool sawEmptySecret = false;
	bool sawNegativeExpiration = false;
	for (const auto & line : lines)
	{
		const auto fields = SplitFields (line);
		if (fields[3] == "0")
		{
			sawZeroDate = true;
			assert (fields[1] == "11");
		}
		if (fields[5].empty ())
		{
			sawEmptySecret = true;
			assert (fields[6].empty () && fields[7].empty ());
		}
		if (fields[3] == "-1800000000000")
		{
			sawNegativeExpiration = true;
			assert (fields[0] == "7" && fields[1] == "11");
			assert (fields[2] == "3");
			assert (fields[5] == ByteStreamToBase64 (
				std::span<const uint8_t> (
					reinterpret_cast<const uint8_t *> (secret.data ()),
					secret.size ())));
			assert (fields[6].size () == 44);
			assert (!fields[7].empty ());
		}
	}
	assert (sawZeroDate && sawEmptySecret && sawNegativeExpiration);

	// Load accepts comments and CRLF, preserves the explicit date 0 and
	// converts timestamps to whole seconds.
	std::string crlf = text;
	size_t crlfPos = 0;
	while ((crlfPos = crlf.find ('\n', crlfPos)) != std::string::npos)
	{
		crlf.insert (crlfPos, "\r");
		crlfPos += 2;
	}
	std::string withComment = "# extra comment\r\n" + crlf;
	const uint64_t loadedNow = 1750000000;
	BlindCache loaded;
	assert (loaded.Rollover ("20260101"));
	const uint64_t beforeLoad = loaded.StateRevision ();
	const auto result = loaded.LoadPersisted (withComment, loadedNow);
	assert (!result.rejected);
	assert (result.loaded == 2 && result.expired == 0);
	assert (result.malformed == 0 && result.unsupported == 0);
	assert (result.overflow == 0 && result.oversizedLines == 0);
	assert (result.revision == loaded.StateRevision ());
	assert (loaded.StateRevision () > beforeLoad);
	assert (loaded.Size () == 2);

	auto loadedRich = loaded.GetBySigningKey (a.type, Span (a.publicKey));
	assert (loadedRich.has_value ());
	assert (loadedRich->secretRequired);
	assert (loadedRich->secret.as_string_view () == secret);
	assert (loadedRich->authType == BLIND_CACHE_AUTH_PSK);
	assert (loadedRich->authKey.equals (Span (authKey)));
	assert (loadedRich->destination
		&& loadedRich->destination->GetIdentHash () == a.identity->GetIdentHash ());
	assert (loadedRich->destinationHash == a.identity->GetIdentHash ());
	assert (loadedRich->date == loadedNow);
	assert (loadedRich->expiration == 1800000000);
	assert (!loadedRich->blindedStoreHash.IsZero ());
	auto sourceRich = source.GetBySigningKey (a.type, Span (a.publicKey));
	assert (sourceRich.has_value ());
	assert (loadedRich->blindedStoreHash == sourceRich->blindedStoreHash);
	assert (loaded.GetByBlindedStoreHash (loadedRich->blindedStoreHash));
	assert (loaded.GetByDestinationHash (a.identity->GetIdentHash ()));

	auto loadedZero = loaded.GetBySigningKey (b.type, Span (b.publicKey));
	assert (loadedZero.has_value ());
	assert (!loadedZero->secretRequired && loadedZero->secret.empty ());
	assert (loadedZero->date == 0 && loadedZero->expiration == 0);
	assert (!loadedZero->blindedStoreHash.IsZero ());
	SecureBytes roundTrip;
	assert (loaded.SerializePersisted (roundTrip));
	assert (roundTrip.as_string_view () == serialized.as_string_view ());

	assert (!loaded.GetBySigningKey (c.type, Span (c.publicKey)));

	// The Java format cannot represent a required-secret marker with
	// no secret bytes. Serialization fails closed instead of emitting an
	// ambiguous unsecreted line, and clears any previous output.
	BlindCache unrepresentable;
	assert (unrepresentable.Rollover ("20260101"));
	BlindCacheUpdate emptyMarker;
	emptyMarker.unblindedKey = { c.type, c.publicKey };
	emptyMarker.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	emptyMarker.secretRequired = true;
	emptyMarker.date = 42;
	assert (unrepresentable.AddOrUpdate (emptyMarker));
	SecureBytes rejectedOutput;
	rejectedOutput.assign ("stale");
	assert (!unrepresentable.SerializePersisted (rejectedOutput));
	assert (rejectedOutput.empty ());
	auto markerSnapshot = unrepresentable.CapturePersistedSnapshot ();
	assert (!unrepresentable.SerializePersisted (markerSnapshot, rejectedOutput));
	assert (rejectedOutput.empty ());

	// Empty cache serializes only the header and loads as empty.
	BlindCache empty;
	SecureBytes headerOnly;
	assert (empty.SerializePersisted (headerOnly));
	const std::string expectedHeader
		= std::string (BlindCache::PERSISTED_HEADER) + "\n";
	assert (headerOnly.as_string_view () == expectedHeader);
	BlindCache cleared;
	assert (cleared.AddOrUpdate (a.type, Span (a.publicKey), "old",
		BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
		SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519));
	const auto emptyResult = cleared.LoadPersisted (
		std::string_view (expectedHeader), loadedNow);
	assert (!emptyResult.rejected && emptyResult.loaded == 0);
	assert (cleared.Size () == 0);
}

void TestPersistedCodecValidationAndLimits ()
{
	using namespace i2p::data;
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	const auto other = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const uint64_t now = 1700000000;

	auto simpleLine = [] (const KeyMaterial & material, int64_t timestamp)
	{
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		BlindCacheUpdate update;
		update.unblindedKey = { material.type, material.publicKey };
		update.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		// Serialization uses creation only when expiration is zero.
		if (timestamp >= 0)
			update.date = static_cast<uint64_t> (timestamp) / 1000;
		else
			update.expiration = static_cast<uint64_t> (-timestamp) / 1000;
		assert (cache.AddOrUpdate (update));
		SecureBytes out;
		assert (cache.SerializePersisted (out));
		return FirstDataLine (SerializedView (out));
	};
	const std::string base = simpleLine (a, 1000);
	assert (!base.empty ());
	const std::string otherLine = simpleLine (other, 1000);
	const auto baseFields = SplitFields (base);
	assert (baseFields.size () == 8);
	const auto otherFields = SplitFields (otherLine);
	assert (otherFields.size () == 8);

	auto loadOne = [] (const std::string & content, uint64_t nowSeconds = 1700000000)
	{
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		return cache.LoadPersisted (content, nowSeconds);
	};

	// CRLF and comments; trailing LF optional.
	{
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		const auto result = cache.LoadPersisted (
			"# header\r\n" + base + "\r\n", now);
		assert (!result.rejected && result.loaded == 1);
		assert (result.malformed == 0 && result.expired == 0);
		assert (cache.Size () == 1);
		const auto resultNoLf = loadOne (base);
		assert (!resultNoLf.rejected && resultNoLf.loaded == 1);
	}

	// Field count and malformed numeric/base64 fields.
	{
		assert (loadOne (base.substr (0, base.size () - 1)).malformed == 1);
		assert (loadOne ("7,11,0,1,,\n").malformed == 1);
		assert (loadOne ("\n").malformed == 1);
		assert (loadOne (" 7,11,0,1," + baseFields[4] + ",,,\n").malformed == 1);
		assert (loadOne ("x,11,0,1," + baseFields[4] + ",,,\n").malformed == 1);
		assert (loadOne ("7,11,0,1," + baseFields[4] + ",,,,\n").malformed == 1);
		auto badKey = ReplaceField (base, 4, "not-base64!");
		assert (loadOne (badKey).malformed == 1);
		// Canonical rejection: flip an ignored low pad bit of the key.
		{
			auto fields = baseFields;
			const auto table = GetBase64SubstitutionTable ();
			const size_t keyLen = fields[4].size ();
			assert (keyLen == 44 && fields[4][keyLen - 1] == '=');
			const size_t charIndex = keyLen - 2;
			size_t value = 64;
			for (size_t i = 0; i < table.size (); ++i)
				if (table[i] == fields[4][charIndex])
				{
					value = i;
					break;
				}
			assert (value < 64 && (value & 0x03) == 0);
			fields[4][charIndex] = table[value + 1];
			assert (loadOne (JoinFields (fields)).malformed == 1);
		}
		// Canonical base64 cannot make an empty signing key usable.
		const std::string zeroKey = std::string (43, 'A') + "=";
		assert (zeroKey.size () == 44);
		assert (loadOne (ReplaceField (base, 4, zeroKey)).malformed == 1);
		BlindCache cache;
		BlindCacheUpdate missingKey;
		missingKey.unblindedKey.type = a.type;
		assert (!cache.AddOrUpdate (missingKey));
		assert (!cache.AddOrUpdate (a.type, Span (missingKey.unblindedKey.publicKey)));
		assert (cache.Size () == 0);
	}

	// Unsupported type codes versus malformed input.
	{
		assert (loadOne (ReplaceField (base, 0, "0")).unsupported == 1);
		assert (loadOne (ReplaceField (base, 0, "-1")).unsupported == 1);
		assert (loadOne (ReplaceField (base, 0, "999999999999")).malformed == 1);
		assert (loadOne (ReplaceField (base, 1, "7")).unsupported == 1);
		assert (loadOne (ReplaceField (base, 1, "0")).unsupported == 1);
		assert (loadOne (ReplaceField (base, 2, "2")).unsupported == 1);
		assert (loadOne (ReplaceField (base, 2, "3")).malformed == 1);
		assert (loadOne (ReplaceField (base, 2, "100000000000")).malformed == 1);
	}

	// Auth key presence and exact 32-byte length.
	{
		const auto authBytes = MakeAuthKey (0x10);
		const std::string authKey = ByteStreamToBase64 (
			std::span<const uint8_t> (authBytes.data (), authBytes.size ()));
		assert (loadOne (ReplaceField (base, 2, "1")).malformed == 1);
		assert (loadOne (ReplaceField (
			ReplaceField (base, 2, "1"), 6, "AAAA")).malformed == 1);
		assert (loadOne (ReplaceField (base, 6, authKey)).malformed == 1);
		auto withAuth = ReplaceField (ReplaceField (base, 2, "1"), 6, authKey);
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			const auto result = cache.LoadPersisted (withAuth, now);
			assert (!result.rejected && result.loaded == 1);
			auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
			assert (entry && entry->authType == BLIND_CACHE_AUTH_DH);
			assert (entry->authKey.equals (
				std::span<const uint8_t> (authBytes.data (), authBytes.size ())));
		}
		assert (loadOne (ReplaceField (withAuth, 2, "0")).malformed == 1);
	}

	// Secret field validation, length bound and marker semantics.
	{
		const std::string oversized (MAX_BLINDING_SECRET_LENGTH + 1, 's');
		const std::string oversizedB64 = ByteStreamToBase64 (
			std::span<const uint8_t> (
				reinterpret_cast<const uint8_t *> (oversized.data ()),
				oversized.size ()));
		assert (loadOne (ReplaceField (base, 5, oversizedB64)).malformed == 1);
		assert (loadOne (ReplaceField (base, 5, "%%%%")).malformed == 1);
		const std::string secret = "codec-marker";
		const std::string secretB64 = ByteStreamToBase64 (
			std::span<const uint8_t> (
				reinterpret_cast<const uint8_t *> (secret.data ()),
				secret.size ()));
		auto markedLine = ReplaceField (base, 5, secretB64);
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		const auto result = cache.LoadPersisted (markedLine, now);
		assert (!result.rejected && result.loaded == 1);
		auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
		assert (entry && entry->secretRequired);
		assert (entry->secret.as_string_view () == secret);
	}

	// Timestamp conversion: zero date stays zero, positive ms floors,
	// negative ms expiration converts ceil and uses Java strict <.
	{
		// Date zero is not replaced by the supplied current time.
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			const auto result = cache.LoadPersisted (
				ReplaceField (base, 3, "0"), now);
			assert (!result.rejected && result.loaded == 1);
			auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
			assert (entry && entry->date == 0 && entry->expiration == 0);
		}
		// Positive ms creation date floors to seconds.
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			const auto result = cache.LoadPersisted (
				ReplaceField (base, 3, "1999"), now);
			assert (!result.rejected && result.loaded == 1);
			auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
			assert (entry && entry->date == 1 && entry->expiration == 0);
		}
		// Equal and greater expiration milliseconds are kept; strictly
		// older ones are skipped. Ceiling seconds are stored.
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			auto result = cache.LoadPersisted (
				ReplaceField (base, 3, "-1000"), 1);
			assert (!result.rejected && result.loaded == 1);
			auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
			assert (entry && entry->date == 1 && entry->expiration == 1);
		}
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			auto result = cache.LoadPersisted (
				ReplaceField (base, 3, "-1500"), 1);
			assert (!result.rejected && result.loaded == 1);
			auto entry = cache.GetBySigningKey (a.type, Span (a.publicKey));
			assert (entry && entry->date == 1 && entry->expiration == 2);
		}
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			auto result = cache.LoadPersisted (
				ReplaceField (base, 3, "-999"), 1);
			assert (!result.rejected && result.loaded == 0
				&& result.expired == 1);
		}
		{
			const auto expired = loadOne (
				ReplaceField (base, 3, "-1999"), 2);
			assert (!expired.rejected && expired.loaded == 0
				&& expired.expired == 1);
		}
		// INT64_MIN and overflow are malformed, not expired or date.
		assert (loadOne (ReplaceField (base, 3,
			"-9223372036854775808")).malformed == 1);
		assert (loadOne (ReplaceField (base, 3,
			"9223372036854775808")).malformed == 1);
	}

	// Destination must be canonical, full-length and match the key.
	{
		auto destLine = [] (const KeyMaterial & key, const KeyMaterial & dest)
		{
			BlindCache cache;
			assert (cache.Rollover ("20260101"));
			BlindCacheUpdate update;
			update.unblindedKey = { key.type, key.publicKey };
			update.destination = dest.identity;
			assert (cache.AddOrUpdate (update));
			SecureBytes out;
			assert (cache.SerializePersisted (out));
			return FirstDataLine (SerializedView (out));
		};
		const std::string goodDest = destLine (a, a);
		assert (loadOne (goodDest).loaded == 1);
		// Create two valid records before mismatching their fields.
		const std::string otherDest = destLine (other, other);
		assert (loadOne (otherDest).loaded == 1);
		const std::string mismatched = ReplaceField (
			goodDest, 7, SplitFields (otherDest)[7]);
		assert (loadOne (mismatched).malformed == 1);
		assert (loadOne (ReplaceField (goodDest, 7, "AAAA")).malformed == 1);
		const std::string badKeyB64 = ReplaceField (
			goodDest, 4, std::string (43, 'A') + "=");
		assert (loadOne (badKeyB64).malformed == 1);
	}

	// Duplicate keys and capacity: first valid entry wins, extras are
	// counted as overflow without allocating beyond capacity.
	{
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		const auto result = cache.LoadPersisted (
			base + "\n" + base + "\n", now);
		assert (!result.rejected && result.loaded == 1
			&& result.malformed == 1);
	}
	{
		BlindCache three;
		assert (three.Rollover ("20260101"));
		for (const auto & item : { &a, &b, &other })
		{
			BlindCacheUpdate update;
			update.unblindedKey = { item->type, item->publicKey };
			assert (three.AddOrUpdate (update));
		}
		SecureBytes serialized;
		assert (three.SerializePersisted (serialized));
		BlindCache bounded (2);
		assert (bounded.Rollover ("20260101"));
		const auto result = bounded.LoadPersisted (
			serialized.as_string_view (), now);
		assert (!result.rejected && result.loaded == 2
			&& result.overflow == 1);
		assert (bounded.Size () == 2);
	}

	// Line and file caps. Oversized lines are skipped and counted;
	// an oversized file rejects the whole load and preserves state.
	{
		const std::string longLine (
			BlindCache::PERSISTED_MAX_LINE_LENGTH + 1, 'A');
		const auto result = loadOne (longLine + "\n" + base + "\n", now);
		assert (!result.rejected && result.loaded == 1
			&& result.oversizedLines == 1);
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		assert (cache.AddOrUpdate (a.type, Span (a.publicKey), "keep-me",
			BLIND_CACHE_AUTH_NONE, std::span<const uint8_t> { },
			SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519));
		const uint64_t revision = cache.StateRevision ();
		const std::string huge (BlindCache::PERSISTED_MAX_FILE_SIZE + 1, '#');
		const auto rejected = cache.LoadPersisted (huge, now);
		assert (rejected.rejected && rejected.loaded == 0);
		assert (cache.Size () == 1);
		assert (cache.StateRevision () == revision);
		assert (cache.GetBySigningKey (a.type, Span (a.publicKey)));
	}

	// Serialization fails closed on an unrepresentable timestamp and
	// clears the output buffer.
	{
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		BlindCacheUpdate update;
		update.unblindedKey = { a.type, a.publicKey };
		update.expiration = std::numeric_limits<uint64_t>::max ();
		assert (cache.AddOrUpdate (update));
		SecureBytes output;
		output.assign ("stale");
		assert (!cache.SerializePersisted (output));
		assert (output.empty ());
	}
}

void TestPersistedSnapshotRevision ()
{
	const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	const auto b = MakeIdentityKey (SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	BlindCacheUpdate first;
	first.unblindedKey = { a.type, a.publicKey };
	first.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	first.secretRequired = true;
	first.secret.assign ("snapshot-secret-a");
	first.date = 100;
	assert (cache.AddOrUpdate (first));

	const auto snapshot = cache.CapturePersistedSnapshot ();
	assert (snapshot.revision == cache.StateRevision ());
	assert (snapshot.entries.size () == 1);
	assert (snapshot.entries[0].secret.as_string_view () == "snapshot-secret-a");
	assert (snapshot.entries[0].unblindedKey == first.unblindedKey);

	// A later mutation must not change the captured revision or entries.
	BlindCacheUpdate second;
	second.unblindedKey = { b.type, b.publicKey };
	second.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	second.secretRequired = true;
	second.secret.assign ("snapshot-secret-b");
	second.date = 100;
	assert (cache.AddOrUpdate (second));
	assert (cache.StateRevision () > snapshot.revision);

	SecureBytes oldBytes;
	assert (cache.SerializePersisted (snapshot, oldBytes));
	BlindCache restoredOld;
	assert (restoredOld.Rollover ("20260101"));
	const auto oldResult = restoredOld.LoadPersisted (
		oldBytes.as_string_view (), 1700000000);
	assert (!oldResult.rejected && oldResult.loaded == 1);
	assert (oldResult.revision == restoredOld.StateRevision ());
	assert (restoredOld.GetBySigningKey (a.type, Span (a.publicKey)));
	assert (!restoredOld.GetBySigningKey (b.type, Span (b.publicKey)));

	SecureBytes currentBytes;
	assert (cache.SerializePersisted (currentBytes));
	BlindCache restoredCurrent;
	assert (restoredCurrent.Rollover ("20260101"));
	const auto currentResult = restoredCurrent.LoadPersisted (
		currentBytes.as_string_view (), 1700000000);
	assert (!currentResult.rejected && currentResult.loaded == 2);
	assert (restoredCurrent.GetBySigningKey (a.type, Span (a.publicKey)));
	assert (restoredCurrent.GetBySigningKey (b.type, Span (b.publicKey)));
}

void TestPersistedCodecCleansing ()
{
	const std::string secretMarker = "CODEC-SECRET-MARKER-5a7e";
	const auto authKey = MakeAuthKey (0x5a);
	WipeRecorder wipes;
	{
		const auto a = MakeIdentityKey (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
		BlindCache cache;
		assert (cache.Rollover ("20260101"));
		BlindCacheUpdate update;
		update.unblindedKey = { a.type, a.publicKey };
		update.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		update.secretRequired = true;
		update.secret.assign (secretMarker);
		update.authType = BLIND_CACHE_AUTH_PSK;
		update.authKey.assign (authKey.data (), authKey.size ());
		update.date = 100;
		assert (cache.AddOrUpdate (update));
		SecureBytes serialized;
		assert (cache.SerializePersisted (serialized));
		BlindCache loaded;
		assert (loaded.Rollover ("20260101"));
		const auto result = loaded.LoadPersisted (
			serialized.as_string_view (), 1700000000);
		assert (!result.rejected && result.loaded == 1);
		auto entry = loaded.GetBySigningKey (a.type, Span (a.publicKey));
		assert (entry.has_value ());
		assert (entry->secretRequired
			&& entry->secret.as_string_view () == secretMarker);
		assert (entry->authKey.equals (Span (authKey)));
	}
	assert (!wipes.Overflow ());
	assert (wipes.Count () > 0);
	for (size_t i = 0; i < wipes.Count (); ++i)
		assert (wipes.At (i).allZero);
	assert (wipes.HasFullWipe (secretMarker.size ()));
	assert (wipes.HasFullWipe (BLIND_CACHE_AUTH_KEY_LENGTH));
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
	TestSecretMarkerInvariants ();
	TestStateRevision ();
	TestPersistedCodecFormatAndRoundTrip ();
	TestPersistedCodecValidationAndLimits ();
	TestPersistedSnapshotRevision ();
	TestPersistedCodecCleansing ();
	TestSecretCleansingAndLogRedaction ();
	return 0;
}

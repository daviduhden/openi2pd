/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test destination negative cache.
 *
 * Offline checks for the memory-only bounded destination negative
 * cache: three-failure suppression, two-minute window reset, success
 * clear, deterministic capacity policy with no read eviction, key
 * separation, permanent identity validation and bounds. No network,
 * clock, RNG, filesystem or test registration is involved.
 */

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#include "DestinationNegativeCache.h"
#include "Identity.h"

namespace
{
using Cache = i2p::data::DestinationNegativeCache;
using IdentHash = i2p::data::IdentHash;
using IdentityEx = i2p::data::IdentityEx;

IdentHash MakeKey (uint32_t index, uint8_t tag)
{
	IdentHash key;
	key.Fill (static_cast<uint8_t> (0xC0 ^ tag));
	uint8_t * bytes = key ();
	bytes[0] = static_cast<uint8_t> (index & 0xFF);
	bytes[1] = static_cast<uint8_t> ((index >> 8) & 0xFF);
	bytes[2] = static_cast<uint8_t> ((index >> 16) & 0xFF);
	bytes[3] = static_cast<uint8_t> ((index >> 24) & 0xFF);
	bytes[31] = tag;
	return key;
}

std::vector<uint8_t> MakeStandardIdentity (uint8_t seed)
{
	std::vector<uint8_t> bytes (i2p::data::DEFAULT_IDENTITY_SIZE, 0);
	for (size_t i = 0; i + 3 < bytes.size (); ++i)
		bytes[i] = static_cast<uint8_t> (seed + i * 17 + (i >> 1));
	return bytes;
}

std::vector<uint8_t> MakeExtendedIdentity (uint8_t seed)
{
	std::vector<uint8_t> bytes = MakeStandardIdentity (seed);
	// Key certificate: EdDSA signing key and ECIES-X25519 crypto key.
	bytes[i2p::data::DEFAULT_IDENTITY_SIZE - 3] = i2p::data::CERTIFICATE_TYPE_KEY;
	bytes[i2p::data::DEFAULT_IDENTITY_SIZE - 2] = 0;
	bytes[i2p::data::DEFAULT_IDENTITY_SIZE - 1] = 4;
	bytes.push_back (0);
	bytes.push_back (static_cast<uint8_t> (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519));
	bytes.push_back (0);
	bytes.push_back (static_cast<uint8_t> (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	return bytes;
}

IdentHash HashOf (const std::vector<uint8_t> & bytes)
{
	IdentityEx identity (bytes.data (), bytes.size ());
	assert (identity.IsValid ());
	assert (identity.GetFullLen () == bytes.size ());
	return identity.GetIdentHash ();
}

void TestSuppressionAndSuccess ()
{
	Cache cache;
	const IdentHash keyA = MakeKey (1, 0x11);
	const IdentHash keyB = MakeKey (2, 0x22);
	assert (!cache.IsSuppressed (keyA, 1000));
	assert (cache.TransientSize (1000) == 0);
	assert (cache.Size (1000) == 0);

	cache.RecordFailure (keyA, 1000);
	assert (!cache.IsSuppressed (keyA, 1000));
	cache.RecordFailure (keyA, 1000);
	assert (!cache.IsSuppressed (keyA, 1000));
	cache.RecordFailure (keyA, 1000);
	assert (cache.IsSuppressed (keyA, 1000));
	assert (cache.TransientSize (1000) == 1);
	assert (cache.Size (1000) == 1);
	assert (!cache.IsSuppressed (keyB, 1000));

	// Extra failures do not overflow the bounded count.
	cache.RecordFailure (keyA, 1000);
	assert (cache.IsSuppressed (keyA, 1000));

	assert (cache.RecordSuccess (keyA));
	assert (!cache.IsSuppressed (keyA, 1000));
	assert (cache.TransientSize (1000) == 0);
	assert (!cache.RecordSuccess (keyA));
}

void TestWindowExpiryAndReset ()
{
	Cache cache;
	const IdentHash key = MakeKey (3, 0x33);
	const uint64_t start = 10'000;
	cache.RecordFailure (key, start);
	cache.RecordFailure (key, start);
	cache.RecordFailure (key, start);
	assert (cache.IsSuppressed (key, start));
	assert (cache.IsSuppressed (key, start + Cache::CLEANUP_WINDOW_MS - 1));
	assert (!cache.IsSuppressed (key, start + Cache::CLEANUP_WINDOW_MS));
	assert (cache.TransientSize (start + Cache::CLEANUP_WINDOW_MS) == 0);

	// Pruning before the deadline keeps the entry; after it removes it.
	cache.Prune (start + Cache::CLEANUP_WINDOW_MS - 1);
	assert (cache.TransientSize (start) == 1);
	cache.Prune (start + Cache::CLEANUP_WINDOW_MS);
	assert (cache.TransientSize (start) == 0);
	assert (cache.Size (start) == 0);

	// A new failure after the window starts a fresh one-failure count.
	const uint64_t next = start + Cache::CLEANUP_WINDOW_MS;
	cache.RecordFailure (key, next);
	assert (!cache.IsSuppressed (key, next));
	cache.RecordFailure (key, next);
	assert (!cache.IsSuppressed (key, next));
	cache.RecordFailure (key, next);
	assert (cache.IsSuppressed (key, next));

	// A monotonic-clock rollback fails closed and can be pruned.
	cache.RecordFailure (key, 50'000);
	cache.RecordFailure (key, 50'000);
	cache.RecordFailure (key, 50'000);
	assert (cache.IsSuppressed (key, 50'000));
	assert (!cache.IsSuppressed (key, 49'999));
	cache.Prune (49'999);
	assert (cache.TransientSize (49'999) == 0);
}

void TestCapacityAndNoReadEviction ()
{
	Cache cache;
	std::vector<IdentHash> keys;
	keys.reserve (Cache::MAX_TRANSIENT_ENTRIES);
	for (size_t i = 0; i < Cache::MAX_TRANSIENT_ENTRIES; ++i)
	{
		keys.push_back (MakeKey (static_cast<uint32_t> (i), 0x44));
		const uint64_t start = 1000 + i;
		cache.RecordFailure (keys.back (), start);
		cache.RecordFailure (keys.back (), start);
		cache.RecordFailure (keys.back (), start);
	}
	const uint64_t readNow = 5000;
	assert (cache.TransientSize (readNow) == Cache::MAX_TRANSIENT_ENTRIES);
	for (int round = 0; round < 4; ++round)
	{
		for (const auto & key : keys) assert (cache.IsSuppressed (key, readNow));
		assert (cache.TransientSize (readNow) == Cache::MAX_TRANSIENT_ENTRIES);
	}

	// A new key at capacity evicts the oldest window deterministically.
	const IdentHash extra = MakeKey (0xFFFF, 0x45);
	cache.RecordFailure (extra, readNow);
	assert (cache.TransientSize (readNow) == Cache::MAX_TRANSIENT_ENTRIES);
	assert (!cache.IsSuppressed (keys.front (), readNow));
	assert (cache.IsSuppressed (keys[1], readNow));
	assert (cache.IsSuppressed (keys.back (), readNow));

	// Updating an existing entry never evicts another entry.
	cache.RecordFailure (keys[1], readNow);
	assert (cache.IsSuppressed (keys.back (), readNow));
	assert (!cache.IsSuppressed (extra, readNow));
	cache.RecordFailure (extra, readNow);
	cache.RecordFailure (extra, readNow);
	assert (cache.IsSuppressed (extra, readNow));
	assert (cache.TransientSize (readNow) == Cache::MAX_TRANSIENT_ENTRIES);
	assert (cache.IsSuppressed (keys.back (), readNow));
}

void TestKeySeparationAndClear ()
{
	Cache cache;
	IdentHash first = MakeKey (7, 0x66);
	IdentHash second = first;
	second()[31] ^= 0x01;
	assert (first != second);
	cache.RecordFailure (first, 2000);
	cache.RecordFailure (first, 2000);
	cache.RecordFailure (first, 2000);
	assert (cache.IsSuppressed (first, 2000));
	assert (!cache.IsSuppressed (second, 2000));
	cache.RecordFailure (second, 2000);
	assert (!cache.IsSuppressed (second, 2000));
	assert (cache.RecordSuccess (first));
	assert (!cache.IsSuppressed (first, 2000));
	assert (!cache.IsSuppressed (second, 2000));
	cache.RecordFailure (second, 2000);
	cache.RecordFailure (second, 2000);
	assert (cache.IsSuppressed (second, 2000));

	const auto bytes = MakeStandardIdentity (0x5A);
	const IdentHash identityHash = HashOf (bytes);
	assert (cache.RecordBadDestination (bytes.data (), bytes.size ()));
	assert (cache.IsBadDestination (identityHash));
	assert (cache.BadDestinationSize () == 1);
	assert (cache.Size (2000) == 2);

	cache.Clear ();
	assert (cache.Size (2000) == 0);
	assert (cache.TransientSize (2000) == 0);
	assert (cache.BadDestinationSize () == 0);
	assert (!cache.IsBadDestination (identityHash));
	assert (!cache.IsSuppressed (second, 2000));
}

void TestBadDestinationValidation ()
{
	Cache cache;
	const auto bytes = MakeStandardIdentity (0x12);
	const IdentityEx expected (bytes.data (), bytes.size ());
	assert (expected.IsValid ());
	const IdentHash hash = expected.GetIdentHash ();
	assert (!hash.IsZero ());

	assert (cache.RecordBadDestination (bytes.data (), bytes.size ()));
	assert (cache.IsBadDestination (hash));
	assert (cache.BadDestinationSize () == 1);
	assert (cache.Size (123) == 1);

	auto copy = cache.GetBadDestination (hash);
	assert (copy.has_value ());
	assert (copy->IsValid ());
	assert (copy->GetIdentHash () == hash);
	assert (copy->GetFullLen () == bytes.size ());
	std::vector<uint8_t> canonical (copy->GetFullLen ());
	assert (copy->ToBuffer (canonical.data (), canonical.size ()) == canonical.size ());
	assert (std::memcmp (canonical.data (), bytes.data (), bytes.size ()) == 0);

	// Returned snapshots are independent copies.
	copy->GetEncryptionPublicKeyBuffer ()[0] ^= 0xFF;
	auto original = cache.GetBadDestination (hash);
	assert (original && original->GetIdentHash () == hash);
	std::vector<uint8_t> again (original->GetFullLen ());
	assert (original->ToBuffer (again.data (), again.size ()) == again.size ());
	assert (again == bytes);

	// Null, truncated, trailing, mismatch and invalid snapshots reject.
	assert (!cache.RecordBadDestination (nullptr, bytes.size ()));
	assert (!cache.RecordBadDestination (bytes.data (), 0));
	assert (!cache.RecordBadDestination (bytes.data (), bytes.size () - 1));
	std::vector<uint8_t> trailing = bytes;
	trailing.push_back (0);
	assert (!cache.RecordBadDestination (trailing.data (), trailing.size ()));
	const IdentHash otherHash = HashOf (MakeStandardIdentity (0x13));
	assert (!cache.RecordBadDestination (otherHash, bytes.data (), bytes.size ()));
	IdentHash zeroHash;
	zeroHash.Fill (0);
	assert (!cache.RecordBadDestination (zeroHash, bytes.data (), bytes.size ()));
	IdentityEx invalid;
	assert (!cache.RecordBadDestination (invalid));
	assert (!cache.RecordBadDestination (hash, invalid));
	assert (cache.BadDestinationSize () == 1);

	// Canonical extended identities preserve their complete byte extent.
	const auto extended = MakeExtendedIdentity (0x21);
	const IdentityEx extendedParsed (extended.data (), extended.size ());
	assert (extendedParsed.IsValid ());
	assert (extendedParsed.GetFullLen () == extended.size ());
	assert (cache.RecordBadDestination (extendedParsed.GetIdentHash (), extended.data (), extended.size ()));
	auto extendedCopy = cache.GetBadDestination (extendedParsed.GetIdentHash ());
	assert (extendedCopy && extendedCopy->GetFullLen () == extended.size ());
	std::vector<uint8_t> extendedCanonical (extendedCopy->GetFullLen ());
	assert (extendedCopy->ToBuffer (extendedCanonical.data (), extendedCanonical.size ())
		== extendedCanonical.size ());
	assert (extendedCanonical == extended);
	assert (cache.BadDestinationSize () == 2);

	// Re-recording an existing key is idempotent and keeps one snapshot.
	assert (cache.RecordBadDestination (hash, bytes.data (), bytes.size ()));
	assert (cache.RecordBadDestination (expected));
	assert (cache.BadDestinationSize () == 2);
}

void TestBadDestinationBoundsAndDeterminism ()
{
	Cache cache;
	std::vector<IdentHash> hashes;
	hashes.reserve (Cache::MAX_BAD_DESTINATIONS);
	for (size_t i = 0; i < Cache::MAX_BAD_DESTINATIONS; ++i)
	{
		const auto bytes = MakeStandardIdentity (static_cast<uint8_t> (i + 1));
		hashes.push_back (HashOf (bytes));
		assert (cache.RecordBadDestination (bytes.data (), bytes.size ()));
	}
	assert (cache.BadDestinationSize () == Cache::MAX_BAD_DESTINATIONS);
	assert (cache.Size (0) == Cache::MAX_BAD_DESTINATIONS);
	for (const auto & hash : hashes)
	{
		assert (cache.IsBadDestination (hash));
		assert (cache.GetBadDestination (hash).has_value ());
	}
	assert (cache.BadDestinationSize () == Cache::MAX_BAD_DESTINATIONS);

	// The oldest insertion is evicted deterministically at capacity.
	const auto extraBytes = MakeStandardIdentity (0xE0);
	const IdentHash extraHash = HashOf (extraBytes);
	assert (cache.RecordBadDestination (extraBytes.data (), extraBytes.size ()));
	assert (cache.BadDestinationSize () == Cache::MAX_BAD_DESTINATIONS);
	assert (!cache.IsBadDestination (hashes.front ()));
	assert (cache.IsBadDestination (hashes[1]));
	assert (cache.IsBadDestination (hashes.back ()));
	assert (cache.IsBadDestination (extraHash));
	assert (!cache.GetBadDestination (hashes.front ()).has_value ());

	// Re-recording an existing entry keeps the order and does not evict.
	const auto existingBytes = MakeStandardIdentity (2);
	assert (cache.RecordBadDestination (existingBytes.data (), existingBytes.size ()));
	assert (cache.IsBadDestination (extraHash));
	assert (cache.IsBadDestination (hashes.back ()));
	assert (cache.BadDestinationSize () == Cache::MAX_BAD_DESTINATIONS);

	// Prune only expires transient entries, not bad destinations.
	const IdentHash transientKey = MakeKey (99, 0x77);
	cache.RecordFailure (transientKey, 1000);
	cache.RecordFailure (transientKey, 1000);
	cache.RecordFailure (transientKey, 1000);
	cache.Prune (1000 + Cache::CLEANUP_WINDOW_MS);
	assert (cache.TransientSize (1000 + Cache::CLEANUP_WINDOW_MS) == 0);
	assert (cache.BadDestinationSize () == Cache::MAX_BAD_DESTINATIONS);

	cache.Clear ();
	assert (cache.BadDestinationSize () == 0);
	assert (cache.Size (1000) == 0);
}
}

int main ()
{
	TestSuppressionAndSuccess ();
	TestWindowExpiryAndReset ();
	TestCapacityAndNoReadEviction ();
	TestKeySeparationAndClear ();
	TestBadDestinationValidation ();
	TestBadDestinationBoundsAndDeterminism ();
	return 0;
}

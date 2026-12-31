/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test leaseset2 java213 regression.
 *
 * Static checks for Java 2.13 LeaseSet, LeaseSet2 and MetaLeaseSet
 * parsing:
 * offline signatures, truncated blocks, lease freshness, key-section
 * lengths,
 * duplicate or overrunning mappings and the canonical Meta
 * header/revocation
 * shape.
 *
 */

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Timestamp.h"

namespace
{
using namespace i2p::data;

using KeySection = std::pair<uint16_t, std::vector<uint8_t>>;

struct MetaEntry
{
	uint32_t endDate;
	uint8_t type;
	uint8_t cost;
	uint16_t flags = 0;
};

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

void AppendBe64 (std::vector<uint8_t> & buffer, uint64_t value)
{
	uint8_t encoded[8];
	htobe64buf (encoded, value);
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

void AppendProperty (std::vector<uint8_t> & properties, std::string_view key, std::string_view value)
{
	assert (key.size () <= 255 && value.size () <= 255);
	properties.push_back (static_cast<uint8_t> (key.size ()));
	properties.insert (properties.end (), key.begin (), key.end ());
	properties.push_back ('=');
	properties.push_back (static_cast<uint8_t> (value.size ()));
	properties.insert (properties.end (), value.begin (), value.end ());
	properties.push_back (';');
}

std::vector<uint8_t> BuildLeaseSet1 (const PrivateKeys & keys, const std::vector<uint64_t> & leaseEnds)
{
	std::vector<uint8_t> buffer;
	AppendIdentity (buffer, keys);
	buffer.resize (buffer.size () + 256, 0); // encryption key
	buffer.resize (buffer.size () + keys.GetPublic ()->GetSigningPublicKeyLen (), 0); // revocation key
	buffer.push_back (static_cast<uint8_t> (leaseEnds.size ()));
	for (size_t i = 0; i < leaseEnds.size (); ++i)
	{
		buffer.resize (buffer.size () + 32, static_cast<uint8_t> (0x10 + i)); // gateway
		AppendBe32 (buffer, static_cast<uint32_t> (0x1000 + i)); // tunnel ID
		AppendBe64 (buffer, leaseEnds[i]);
	}
	AppendSignature (buffer, keys);
	return buffer;
}

// The returned vector starts with the NetDb store type, which is
// covered by the LeaseSet2 signature but is not part of
// LeaseSet2::GetBuffer().
std::vector<uint8_t> BuildLeaseSet2 (const PrivateKeys & keys, uint32_t published, uint16_t expires, uint16_t flags,
	const std::vector<KeySection> & keySections, const std::vector<uint32_t> & leaseEnds,
	const std::vector<uint8_t> & properties = { })
{
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_STANDARD_LEASESET2);
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, flags);
	if (flags & LEASESET2_FLAG_OFFLINE_KEYS)
	{
		const auto & offlineSignature = keys.GetOfflineSignature ();
		assert (!offlineSignature.empty ());
		buffer.insert (buffer.end (), offlineSignature.begin (), offlineSignature.end ());
	}
	assert (properties.size () <= 0xFFFF);
	AppendBe16 (buffer, static_cast<uint16_t> (properties.size ()));
	buffer.insert (buffer.end (), properties.begin (), properties.end ());
	assert (keySections.size () <= 255);
	buffer.push_back (static_cast<uint8_t> (keySections.size ()));
	for (const auto & section : keySections)
	{
		AppendBe16 (buffer, section.first);
		AppendBe16 (buffer, static_cast<uint16_t> (section.second.size ()));
		buffer.insert (buffer.end (), section.second.begin (), section.second.end ());
	}
	assert (leaseEnds.size () <= 255);
	buffer.push_back (static_cast<uint8_t> (leaseEnds.size ()));
	for (size_t i = 0; i < leaseEnds.size (); ++i)
	{
		buffer.resize (buffer.size () + 32, static_cast<uint8_t> (0x20 + i)); // gateway
		AppendBe32 (buffer, static_cast<uint32_t> (0x2000 + i)); // tunnel ID
		AppendBe32 (buffer, leaseEnds[i]);
	}
	AppendSignature (buffer, keys);
	return buffer;
}

// Meta LS2 header + type-specific body without the signature.
// `declaredEntries` is written to the wire so a negative vector can
// declare more entries than it actually carries.
std::vector<uint8_t> BuildMetaBody (const PrivateKeys & keys, uint32_t published, uint16_t expires,
	const std::vector<MetaEntry> & entries, size_t declaredEntries, const std::vector<uint8_t> & revocations)
{
	assert (declaredEntries <= 255);
	assert (revocations.size () % 32 == 0);
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_META_LEASESET2);
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, 0); // flags
	AppendBe16 (buffer, 0); // empty properties
	buffer.push_back (static_cast<uint8_t> (declaredEntries));
	for (size_t i = 0; i < entries.size (); ++i)
	{
		buffer.resize (buffer.size () + 32, static_cast<uint8_t> (0x30 + i)); // target hash
		AppendBe16 (buffer, entries[i].flags); // flags
		buffer.push_back (entries[i].type);
		buffer.push_back (entries[i].cost);
		AppendBe32 (buffer, entries[i].endDate);
	}
	buffer.push_back (static_cast<uint8_t> (revocations.size () / 32));
	buffer.insert (buffer.end (), revocations.begin (), revocations.end ());
	return buffer;
}

std::vector<uint8_t> BuildMetaLeaseSet (const PrivateKeys & keys, uint32_t published, uint16_t expires,
	const std::vector<MetaEntry> & entries, const std::vector<uint8_t> & revocations = { })
{
	auto buffer = BuildMetaBody (keys, published, expires, entries, entries.size (), revocations);
	AppendSignature (buffer, keys);
	return buffer;
}

LeaseSet2 ParseLeaseSet2 (const std::vector<uint8_t> & buffer, bool storeLeases = false)
{
	assert (!buffer.empty ());
	return LeaseSet2 (buffer[0], buffer.data () + 1, buffer.size () - 1, storeLeases);
}

void TestOfflineSignatureAtEndOfBuffer ()
{
	auto destination = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	// CreateOfflineKeys() produces the proposal-123 block signed by the
	// destination key; the final LeaseSet2 signature is made by the
	// transient key and is the last field in the buffer.
	auto keys = destination.CreateOfflineKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, now + 3600);
	std::vector<uint8_t> key (32, 0x44);
	auto buffer = BuildLeaseSet2 (keys, now - 60, 300, LEASESET2_FLAG_OFFLINE_KEYS,
		{ { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
	auto leaseSet = ParseLeaseSet2 (buffer);
	assert (leaseSet.IsValid ());
	assert (leaseSet.GetTransientVerifier () != nullptr);
}

void TestTruncatedSignatureWithSkipVerify ()
{
	// Update(..., verifySignature=false) is used after a caller validated
	// the signature once. The signature bytes are still structural and
	// must be present before the object is marked valid.
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x55);
	auto buffer
		= BuildLeaseSet2 (keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
	LeaseSet2 fresh (buffer[0], buffer.data () + 1, buffer.size () - 2, false);
	assert (!fresh.IsValid ());

	auto leaseSet = ParseLeaseSet2 (buffer, true);
	assert (leaseSet.IsValid () && leaseSet.GetNonExpiredLeases ().size () == 1);
	const std::vector<uint8_t> oldBuffer (leaseSet.GetBuffer (), leaseSet.GetBuffer () + leaseSet.GetBufferLen ());
	const auto oldExpiration = leaseSet.GetExpirationTime ();
	leaseSet.Update (buffer.data () + 1, buffer.size () - 2, nullptr, false);
	assert (leaseSet.IsValid ());
	assert (leaseSet.GetBufferLen () == oldBuffer.size ());
	assert (!memcmp (leaseSet.GetBuffer (), oldBuffer.data (), oldBuffer.size ()));
	assert (leaseSet.GetExpirationTime () == oldExpiration);
	assert (leaseSet.GetNonExpiredLeases ().size () == 1);
}

void TestUpdateTransactionAndFreshness ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x56);
	const auto sections = std::vector<KeySection> { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } };
	auto first = BuildLeaseSet2 (keys, now - 60, 300, 0, sections, { now + 300 });
	LeaseSet2 leaseSet = ParseLeaseSet2 (first, true);
	assert (leaseSet.IsValid () && leaseSet.GetNonExpiredLeases ().size () == 1);
	const std::vector<uint8_t> oldBuffer (leaseSet.GetBuffer (), leaseSet.GetBuffer () + leaseSet.GetBufferLen ());
	const auto oldExpiration = leaseSet.GetExpirationTime ();
	const auto oldEarliest = leaseSet.GetEarliestLeaseDate ();
	assert (leaseSet.GetEncryptionType () == CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);

	auto checkPreserved = [&] ()
	{
		assert (leaseSet.IsValid ());
		assert (leaseSet.GetBufferLen () == oldBuffer.size ());
		assert (!memcmp (leaseSet.GetBuffer (), oldBuffer.data (), oldBuffer.size ()));
		assert (leaseSet.GetExpirationTime () == oldExpiration);
		assert (leaseSet.GetEarliestLeaseDate () == oldEarliest);
		assert (leaseSet.GetEncryptionType () == CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		assert (leaseSet.GetNonExpiredLeases ().size () == 1);
	};

	// A malformed signed candidate never replaces the valid snapshot.
	auto tampered = first;
	assert (!tampered.empty ());
	tampered.back () ^= 1;
	leaseSet.Update (tampered.data () + 1, tampered.size () - 1, nullptr, true);
	checkPreserved ();
	std::vector<uint8_t> truncated (first.begin () + 1, first.begin () + 20);
	leaseSet.Update (truncated.data (), truncated.size (), nullptr, false);
	checkPreserved ();

	// A valid older or equal-published candidate is stale and ignored.
	auto older = BuildLeaseSet2 (keys, now - 120, 300, 0, sections, { now + 300 });
	leaseSet.Update (older.data () + 1, older.size () - 1, nullptr, true);
	checkPreserved ();
	auto duplicate = BuildLeaseSet2 (keys, now - 60, 300, 0, sections, { now + 260 });
	leaseSet.Update (duplicate.data () + 1, duplicate.size () - 1, nullptr, true);
	checkPreserved ();

	// A strictly newer valid candidate replaces the stored snapshot.
	auto newer = BuildLeaseSet2 (keys, now - 30, 300, 0, sections, { now + 300 });
	leaseSet.Update (newer.data () + 1, newer.size () - 1, nullptr, true);
	assert (leaseSet.IsValid ());
	assert (leaseSet.GetPublishedTimestamp () == now - 30);
	assert (leaseSet.GetBufferLen () == newer.size () - 1);
	assert (!memcmp (leaseSet.GetBuffer (), newer.data () + 1, newer.size () - 1));
}

void TestLeaseSet1UpdateTransaction ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto first = BuildLeaseSet1 (keys, { now + 300000 });
	LeaseSet leaseSet (first.data (), first.size (), true);
	assert (leaseSet.IsValid ());
	const std::vector<uint8_t> oldBuffer (leaseSet.GetBuffer (), leaseSet.GetBuffer () + leaseSet.GetBufferLen ());
	const auto oldEarliest = leaseSet.GetEarliestLeaseDate ();
	auto checkPreserved = [&] ()
	{
		assert (leaseSet.IsValid ());
		assert (leaseSet.GetBufferLen () == oldBuffer.size ());
		assert (!memcmp (leaseSet.GetBuffer (), oldBuffer.data (), oldBuffer.size ()));
		assert (leaseSet.GetEarliestLeaseDate () == oldEarliest);
		assert (!leaseSet.GetNonExpiredLeases ().empty ());
	};

	auto tampered = first;
	assert (!tampered.empty ());
	tampered.back () ^= 1;
	leaseSet.Update (tampered.data (), tampered.size (), nullptr, true);
	checkPreserved ();
	std::vector<uint8_t> truncated (first.begin (), first.begin () + 40);
	leaseSet.Update (truncated.data (), truncated.size (), nullptr, true);
	checkPreserved ();
	auto older = BuildLeaseSet1 (keys, { now + 120000 });
	leaseSet.Update (older.data (), older.size (), nullptr, true);
	checkPreserved ();

	auto newer = BuildLeaseSet1 (keys, { now + 400000 });
	leaseSet.Update (newer.data (), newer.size (), nullptr, true);
	assert (leaseSet.IsValid ());
	assert (leaseSet.GetBufferLen () == newer.size ());
	assert (!memcmp (leaseSet.GetBuffer (), newer.data (), newer.size ()));
	assert (leaseSet.GetEarliestLeaseDate () == static_cast<uint64_t> (now + 400000));
}

void TestStandardLeaseFreshness ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x66);

	// Routing handles must not extend an earlier signed header expiry.
	{
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 180, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
		auto cached = ParseLeaseSet2 (buffer);
		auto routed = ParseLeaseSet2 (buffer, true);
		assert (cached.IsValid () && routed.IsValid ());
		assert (cached.GetExpirationTime () == (now + 120) * 1000ULL);
		assert (routed.GetExpirationTime () == cached.GetExpirationTime ());
		assert (routed.GetNonExpiredLeases ().size () == 1);
		routed.ExpireLease ();
		assert (routed.IsExpired () && routed.GetNonExpiredLeases ().empty ());
	}

	// Java validates the earliest lease (<= now - 10 min rejects), not
	// only the latest lease.
	{
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 360, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300, now - 660 });
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// A standard LS2 with an old published timestamp but current leases is
	// accepted by Java's validate(); only the leases are dated there.
	{
		auto buffer = BuildLeaseSet2 (
			keys, now - 20 * 60, 1500, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (leaseSet.IsValid ());
	}

	// A recent earliest lease cannot save an LS1 with every lease
	// outside the clock fudge.
	{
		auto buffer = BuildLeaseSet1 (keys, { (now - 120) * 1000ULL });
		uint64_t expires = 1;
		assert (!LeaseSetBufferValidate (buffer.data (), buffer.size (), expires));
		assert (expires == 0);
		assert (!LeaseSet (buffer.data (), buffer.size (), false).IsValid ());
	}

	// A stale earliest lease plus one current lease is also rejected for LS1.
	{
		auto buffer = BuildLeaseSet1 (keys, { now * 1000ULL + 300000, now * 1000ULL - 660000 });
		uint64_t expires = 0;
		assert (!LeaseSetBufferValidate (buffer.data (), buffer.size (), expires));
		LeaseSet leaseSet (buffer.data (), buffer.size (), false);
		assert (!leaseSet.IsValid ());
	}
}

void TestLeaseSet2KeySections ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);

	// A known encryption type with the wrong explicit length is malformed
	// in Java (PublicKey(type, data) throws); it must not be silently
	// skipped.
	{
		std::vector<uint8_t> key (31, 0x77);
		auto buffer
			= BuildLeaseSet2 (keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// Unknown key types are explicitly length-delimited and must remain
	// parseable (they are simply unusable for encryption).
	{
		std::vector<uint8_t> key (5, 0x78);
		auto buffer = BuildLeaseSet2 (keys, now - 60, 300, 0, { { 65000, key } }, { now + 300 });
		auto leaseSet = ParseLeaseSet2 (buffer, true);
		assert (leaseSet.IsValid ());
		assert (leaseSet.IsIncompatibleCrypto ());
	}

	// EC_P256 uses the 64-byte wire key, not the 256-byte legacy key-file
	// representation.
	{
		std::vector<uint8_t> key (64, 0x79);
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC, key } }, { now + 300 });
		auto leaseSet = ParseLeaseSet2 (buffer, true);
		assert (leaseSet.IsValid ());
		assert (leaseSet.IsEncryptionKey (CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC, key.data ()));
	}

	// Mapping entries are length-delimited; a string that overruns the
	// declared mapping size is malformed (Java readProperties throws).
	{
		std::vector<uint8_t> key (32, 0x7C);
		std::vector<uint8_t> properties { 5, 'a' };
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, properties);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// Duplicate property keys are also rejected by Java.
	{
		std::vector<uint8_t> key (32, 0x7C);
		std::vector<uint8_t> properties { 1, 'a', '=', 1, '1', ';', 1, 'a', '=', 1, '2', ';' };
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, properties);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// Java re-serialises properties sorted before verification, so an
	// unsorted wire mapping cannot be canonical even with a valid signature.
	{
		std::vector<uint8_t> key (32, 0x7C);
		std::vector<uint8_t> properties { 1, 'b', '=', 1, '2', ';', 1, 'a', '=', 1, '1', ';' };
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, properties);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// A well-formed property is still accepted.
	{
		std::vector<uint8_t> key (32, 0x7C);
		std::vector<uint8_t> properties { 1, 'a', '=', 1, '1', ';' };
		auto buffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, properties);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (leaseSet.IsValid ());
	}

	// Java LeaseSet2/MetaLeaseSet re-serialise OrderedProperties with the
	// non-UTF-8 DataHelper.writeString(), which emits the low byte of each
	// UTF-16 char. Only 7-bit ASCII keys and values round-trip through Java
	// signature verification; non-ASCII valid UTF-8 must fail closed.
	{
		std::vector<uint8_t> key (32, 0x7E);
		std::vector<uint8_t> asciiOrder;
		AppendProperty (asciiOrder, "a", "1");
		AppendProperty (asciiOrder, "b", "2");
		auto accepted = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, asciiOrder);
		auto leaseSet = ParseLeaseSet2 (accepted);
		assert (leaseSet.IsValid ());
		assert (leaseSet.GetProperties ()["a"] == "1");
		assert (leaseSet.GetProperties ()["b"] == "2");

		const std::string supplementary ("\xF0\x90\x80\x80", 4); // U+10000
		const std::string privateUseBmp ("\xEE\x80\x80", 3); // U+E000
		std::vector<uint8_t> nonAsciiKey;
		AppendProperty (nonAsciiKey, supplementary, "1");
		auto uniKey = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, nonAsciiKey);
		assert (!ParseLeaseSet2 (uniKey).IsValid ());
		std::vector<uint8_t> nonAsciiValue;
		AppendProperty (nonAsciiValue, "a", privateUseBmp);
		auto uniValue = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, nonAsciiValue);
		assert (!ParseLeaseSet2 (uniValue).IsValid ());

		// Duplicate ASCII keys still fail and malformed UTF-8 is rejected.
		std::vector<uint8_t> duplicate;
		AppendProperty (duplicate, "a", "1");
		AppendProperty (duplicate, "a", "2");
		auto duplicated = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, duplicate);
		assert (!ParseLeaseSet2 (duplicated).IsValid ());
		std::vector<uint8_t> malformed;
		AppendProperty (malformed, std::string ("\xC3\x28", 2), "1");
		auto malformedBuffer = BuildLeaseSet2 (
			keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 }, malformed);
		assert (!ParseLeaseSet2 (malformedBuffer).IsValid ());
	}
}

void TestLeaseSet1CanonicalBuffer ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto canonical = BuildLeaseSet1 (keys, { now + 300000 });
	auto padded = canonical;
	padded.insert (padded.end (), 64, 0x5A);
	LeaseSet leaseSet (padded.data (), padded.size (), false);
	assert (leaseSet.IsValid ());
	// The floodfill stores and serves only the signed body.
	assert (leaseSet.GetBufferLen () == canonical.size ());
	assert (!std::memcmp (leaseSet.GetBuffer (), canonical.data (), canonical.size ()));
	// I2CP keeps the supplied span and needs an exact signed body.
	uint64_t expires = 0;
	assert (LeaseSetBufferValidate (canonical.data (), canonical.size (), expires));
	assert (expires == now + 300000);
	assert (!LeaseSetBufferValidate (padded.data (), padded.size (), expires));
	assert (expires == 0);
	canonical.back () ^= 1;
	expires = 1;
	assert (!LeaseSetBufferValidate (canonical.data (), canonical.size (), expires));
	assert (expires == 0);

	// The cached-LS refresh path calls PopulateLeases(). For LS2 this must
	// be a no-op rather than re-running the LS1 parser over the LS2 body.
	{
		std::vector<uint8_t> key (32, 0x7B);
		auto ls2Buffer = BuildLeaseSet2 (keys, static_cast<uint32_t> (now / 1000), 600, 0,
			{ { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { static_cast<uint32_t> (now / 1000 + 300) });
		LeaseSet2 ls2 (NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2Buffer.data () + 1, ls2Buffer.size () - 1, false);
		const auto valid = ls2.IsValid ();
		const auto earliest = ls2.GetEarliestLeaseDate ();
		const auto bufferLen = ls2.GetBufferLen ();
		ls2.PopulateLeases ();
		assert (ls2.IsValid () == valid);
		assert (ls2.GetEarliestLeaseDate () == earliest);
		assert (ls2.GetBufferLen () == bufferLen);
	}
}

void TestEncryptedBlindedRsaRejected ()
{
	// stA1 = RSA-4096 (6). Java rejects the RSA signature type before any
	// public-key operation; a two-byte header is enough to exercise the
	// guard.
	const uint8_t header[2] = { 0x00, static_cast<uint8_t> (SIGNING_KEY_TYPE_RSA_SHA512_4096) };
	LeaseSet2 leaseSet (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, header, sizeof (header), false);
	assert (!leaseSet.IsValid ());
}

void TestMetaLeaseValidation ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);

	// Canonical Meta LS2. MetaLeaseSet.readBytes() adds each entry through
	// LeaseSet2.addLease(), which rewrites _expires to the latest entry,
	// and MetaLeaseSet.writeBytesWithoutSig() re-serialises the signed
	// header from it. The header field is therefore latestEntry -
	// published (600 here), not latestEntry - now, and Java's
	// verifySignature() rejects any other value in either direction.
	{
		std::vector<MetaEntry> entries {
			{ now + 180, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
			{ now + 480, NETDB_STORE_TYPE_META_LEASESET2, 5 },
		};
		auto buffer = BuildMetaLeaseSet (keys, now - 120, 600, entries);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (leaseSet.IsValid ());
		// MetaLeaseSet derives its earliest lease from the entries; the
		// cross-type LS1/Meta replacement rule must not use the encrypted
		// outer-layer zero sentinel.
		assert (leaseSet.GetEarliestLeaseDate () == static_cast<uint64_t> (now + 180) * 1000);
		// The canonical header already equals the latest entry, so the
		// stored/served expiration cannot exceed the last usable child.
		assert (leaseSet.GetExpirationTime () == static_cast<uint64_t> (now + 480) * 1000);

		// A longer or a shorter signed header no longer re-serialises to the
		// same bytes; Java treats both as a bad signature.
		auto longer = BuildMetaLeaseSet (keys, now - 120, 660, entries);
		assert (!ParseLeaseSet2 (longer).IsValid ());
		auto shorter = BuildMetaLeaseSet (keys, now - 120, 540, entries);
		assert (!ParseLeaseSet2 (shorter).IsValid ());
	}

	// writeBytesWithoutSig() always writes revocation count 0, so a signed
	// buffer that carries a revocation list cannot verify on a Java peer.
	{
		std::vector<MetaEntry> entries { { now + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 } };
		std::vector<uint8_t> revocations (32, 0);
		auto buffer = BuildMetaLeaseSet (keys, now - 60, 360, entries, revocations);
		assert (!ParseLeaseSet2 (buffer).IsValid ());
	}

	// MetaLease.writeBytes() always emits zero flags; a signed entry with
	// non-zero flags would fail Java's re-serialisation signature check.
	{
		std::vector<MetaEntry> entries { { now + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1, 1 } };
		auto buffer = BuildMetaLeaseSet (keys, now - 60, 360, entries);
		assert (!ParseLeaseSet2 (buffer).IsValid ());
	}

	// MetaLeaseSet.readBytes() adds every entry through
	// LeaseSet.addLease(),
	// which enforces MAX_LEASES = 16.
	{
		std::vector<MetaEntry> entries (17, MetaEntry { now + 3000, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 });
		auto buffer = BuildMetaLeaseSet (keys, now, 3000, entries);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}

	// An entry count larger than the entry block must not read into the
	// revocation field or the signature.
	{
		std::vector<MetaEntry> entries { { now + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 } };
		auto body = BuildMetaBody (keys, now - 60, 360, entries, 2, { });
		assert (!ParseLeaseSet2 (body).IsValid ());
	}

	// A body that stops before the revocation count is truncated, not an
	// empty revocation list.
	{
		std::vector<MetaEntry> entries { { now + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 } };
		auto body = BuildMetaBody (keys, now - 60, 360, entries, 1, { });
		assert (body.size () > 1);
		body.pop_back (); // drop the revocation count byte
		assert (!ParseLeaseSet2 (body).IsValid ());
	}

	// Java's earliest = min(earliest entry, published) rejects a Meta LS2
	// whose oldest entry is more than 10 minutes old even if another entry
	// is current. The canonical header (latestEntry - published) is
	// unaffected.
	{
		std::vector<MetaEntry> entries {
			{ now + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
			{ now - 660, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
		};
		auto buffer = BuildMetaLeaseSet (keys, now, 300, entries);
		auto leaseSet = ParseLeaseSet2 (buffer);
		assert (!leaseSet.IsValid ());
	}
}

void TestEncryptedOuterAndInnerLayers ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x7A);
	auto innerBuffer = BuildLeaseSet2 (keys, now - 60, 300, LEASESET2_FLAG_PUBLISHED_ENCRYPTED,
		{ { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
	auto inner = std::make_shared<LocalLeaseSet2> (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, keys.GetPublic (), innerBuffer.data () + 1, innerBuffer.size () - 1);
	// A local record opened from an I2CP buffer keeps its signed header
	// expiry; the outer encrypted layer must not publish expires=0.
	assert (inner->GetExpirationTime () == static_cast<uint64_t> (now + 240) * 1000);
	assert (!inner->IsExpired ());

	// Java rejects per-client auth without client keys (or with an invalid
	// auth type). The previous code silently published an unauthenticated
	// LS2.
	{
		auto emptyKeys = std::make_shared<std::vector<AuthPublicKey>> ();
		LocalEncryptedLeaseSet2 encrypted (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_DH, emptyKeys);
		assert (encrypted.GetBuffer () == nullptr);
	}
	{
		LocalEncryptedLeaseSet2 encrypted (inner, keys, 99, nullptr);
		assert (encrypted.GetBuffer () == nullptr);
	}

	// Outer-only verification (the floodfill path) and full decryption of
	// the inner layer. The raw buffer deliberately has no type byte in
	// front of it, exercising the signature-prefix path without writing
	// buf[-1].
	LocalEncryptedLeaseSet2 encrypted (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_NONE, nullptr);
	assert (encrypted.GetBuffer () != nullptr);
	// The outer signed header keeps the inner expiration relative to the
	// outer published timestamp. It must not be capped to the next UTC
	// midnight and must not emit expires=0 for a live inner LeaseSet.
	const uint8_t * encryptedHeader = encrypted.GetBuffer ();
	const uint32_t encryptedPublished = bufbe32toh (encryptedHeader + 2 + 32);
	const uint16_t encryptedExpires = bufbe16toh (encryptedHeader + 2 + 32 + 4);
	assert (inner->GetExpirationTime () / 1000 > encryptedPublished);
	assert (encryptedExpires == static_cast<uint16_t> (inner->GetExpirationTime () / 1000 - encryptedPublished));
	assert (encrypted.GetExpirationTime () == inner->GetExpirationTime ());
	LeaseSet2 outer (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, encrypted.GetBuffer (), encrypted.GetBufferLen (), false);
	assert (outer.IsValid ());
	assert (outer.GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	assert (outer.IsStoreKey (encrypted.GetStoreHash ()));

	LeaseSet2 copied (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, encrypted.GetBuffer (), encrypted.GetBufferLen (), false);
	assert (copied.IsValid ());
	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 decrypted (copied.GetBuffer (), copied.GetBufferLen (), blindedKey, nullptr, nullptr);
	assert (decrypted.IsValid ());
	assert (decrypted.GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (decrypted.GetPublishedTimestamp () >= now);
	assert (decrypted.GetExpirationTime () <= copied.GetExpirationTime ());
	assert (decrypted.GetNonExpiredLeases ().size () == 1);
	assert (decrypted.IsPublishedEncrypted ());
}

void TestEncryptedOuterExpirationBounds ()
{
	// The outer expiration is bounded only by the 16-bit wire field, not
	// by the daily blinding date. An inner lifetime beyond the representable
	// maximum clamps to 0xFFFF instead of wrapping to a tiny/zero value.
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x7F);
	auto innerBuffer = BuildLeaseSet2 (keys, now - 60, 300, 0,
		{ { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
	auto makeInner = [&] ()
	{
		return std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_STANDARD_LEASESET2, keys.GetPublic (),
			innerBuffer.data () + 1, innerBuffer.size () - 1);
	};
	// Cover both 16-bit clamping and crossing a UTC midnight deterministically
	// relative to the actual publication second used by the constructor.
	bool checkedMidnight = false;
	for (int attempt = 0; attempt < 2 && !checkedMidnight; ++attempt)
	{
		const uint64_t publishedNow = i2p::util::GetSecondsSinceEpoch ();
		const uint64_t nextMidnight = (publishedNow / 86400 + 1) * 86400;
		const uint64_t targetExpiration = nextMidnight + 600;
		auto inner = makeInner ();
		inner->SetExpirationTime (targetExpiration * 1000ULL);
		LocalEncryptedLeaseSet2 encrypted (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_NONE, nullptr);
		assert (encrypted.GetBuffer () != nullptr && encrypted.GetBufferLen () >= 40);
		const uint8_t * buf = encrypted.GetBuffer ();
		const uint32_t published = bufbe32toh (buf + 2 + 32);
		const uint16_t expires = bufbe16toh (buf + 2 + 32 + 4);
		if (published / 86400 != publishedNow / 86400) continue; // crossed UTC midnight
		const uint64_t delta = targetExpiration > published ? targetExpiration - published : 0;
		const uint64_t expected = std::min<uint64_t> (delta, 0xFFFF);
		assert (expires == static_cast<uint16_t> (expected));
		assert (encrypted.GetExpirationTime () == (static_cast<uint64_t> (published) + expected) * 1000ULL);
		checkedMidnight = true;
	}
	assert (checkedMidnight);

	auto inner = makeInner ();
	const uint64_t nowSeconds = i2p::util::GetSecondsSinceEpoch ();
	inner->SetExpirationTime ((nowSeconds + 200000ULL) * 1000ULL);
	LocalEncryptedLeaseSet2 capped (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_NONE, nullptr);
	assert (capped.GetBuffer () != nullptr && capped.GetBufferLen () >= 40);
	const uint8_t * buf = capped.GetBuffer ();
	const uint32_t published = bufbe32toh (buf + 2 + 32);
	const uint16_t expires = bufbe16toh (buf + 2 + 32 + 4);
	assert (expires == 0xFFFF);
	assert (capped.GetExpirationTime () == (static_cast<uint64_t> (published) + 0xFFFF) * 1000ULL);
}

void TestAuthProtectedInnerNeedsSecret ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	std::vector<uint8_t> key (32, 0x7B);
	auto innerBuffer
		= BuildLeaseSet2 (keys, now - 60, 300, 0, { { CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, key } }, { now + 300 });
	auto inner = std::make_shared<LocalLeaseSet2> (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, keys.GetPublic (), innerBuffer.data () + 1, innerBuffer.size () - 1);
	auto authKeys = std::make_shared<std::vector<AuthPublicKey>> ();
	AuthPublicKey authKey { };
	memset (authKey, 0x5A, sizeof (authKey));
	authKeys->push_back (authKey);

	LocalEncryptedLeaseSet2 encrypted (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_DH, authKeys);
	assert (encrypted.GetBuffer () != nullptr);
	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 undecryptable (encrypted.GetBuffer (), encrypted.GetBufferLen (), blindedKey, nullptr, nullptr);
	assert (!undecryptable.IsValid ());
}

void TestNullAndEmptyBuffers ()
{
	uint64_t expires = 123;
	assert (!LeaseSetBufferValidate (nullptr, 0, expires));
	assert (expires == 0);

	LeaseSet leaseSet (nullptr, 0, false);
	assert (!leaseSet.IsValid ());

	LeaseSet2 leaseSet2 (NETDB_STORE_TYPE_STANDARD_LEASESET2, nullptr, 0, false);
	assert (!leaseSet2.IsValid ());
}
}

int main ()
{
	TestOfflineSignatureAtEndOfBuffer ();
	TestTruncatedSignatureWithSkipVerify ();
	TestUpdateTransactionAndFreshness ();
	TestLeaseSet1UpdateTransaction ();
	TestStandardLeaseFreshness ();
	TestLeaseSet1CanonicalBuffer ();
	TestLeaseSet2KeySections ();
	TestEncryptedBlindedRsaRejected ();
	TestMetaLeaseValidation ();
	TestEncryptedOuterAndInnerLayers ();
	TestEncryptedOuterExpirationBounds ();
	TestAuthProtectedInnerNeedsSecret ();
	TestNullAndEmptyBuffers ();
	return 0;
}

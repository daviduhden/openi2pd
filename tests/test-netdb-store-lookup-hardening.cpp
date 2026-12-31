/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test netdb store lookup hardening.
 *
 * Checks netDb store replacement: future or badly signed RouterInfos
 * and stale lease-sets must not erase valid entries, a replaced
 * RouterInfo is installed as one validated generation, and floodfill
 * membership must follow eligibility.
 *
 */

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Base.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Log.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "Timestamp.h"

// Static regression checks for the netDb store/replacement and
// DatabaseLookup reply-key rules. No network, filesystem, netDb thread
// or request manager is started.

namespace i2p
{
// The store and lookup handlers compare against the local identity.
struct RouterPublicationTestAccess
{
	static void Initialize (const data::PrivateKeys & keys)
	{
		context.m_Keys = keys;
		context.GetRouterInfo ().SetRouterIdentity (context.m_Keys.GetPublic ());
		assert (context.GetIdentity () && context.GetRouterInfo ().GetIdentity ());
	}
};
}

namespace i2p::data
{
// Friend declared by NetDb; the tests use only deterministic cap,
// maintenance and handler helpers.
struct NetDbLifecycleTestAccess
{
	static void SetLeaseSetCap (NetDb & database, size_t cap)
	{
		std::lock_guard lock (database.m_LeaseSetsMutex);
		database.m_LeaseSetCapOverride = cap;
	}
	static void ManageLeaseSets (NetDb & database) { database.ManageLeaseSets (); }
	static void HandleDatabaseStore (NetDb & database, std::shared_ptr<const i2p::I2NPMessage> message)
	{
		database.HandleDatabaseStoreMsg (std::move (message));
	}
	static void HandleDatabaseLookup (NetDb & database, std::shared_ptr<const i2p::I2NPMessage> message)
	{
		database.HandleDatabaseLookupMsg (std::move (message));
	}
	static bool LookupThrottleEmpty (NetDb & database)
	{
		std::lock_guard lock (database.m_ThrottleMutex);
		return database.m_LookupThrottle.empty ();
	}
	static size_t LookupThrottleSize (NetDb & database)
	{
		std::lock_guard lock (database.m_ThrottleMutex);
		return database.m_LookupThrottle.size ();
	}
	static void SetExploratorySelection (
		NetDb & database, const std::vector<std::shared_ptr<const RouterInfo>> & selection)
	{
		std::lock_guard lock (database.m_ExploratorySelectionMutex);
		database.m_ExploratorySelection = selection;
		database.m_LastExploratorySelectionUpdateTime = i2p::util::GetMonotonicSeconds ();
	}
	static std::shared_ptr<LeaseSet> FindAnswerableLeaseSet (
		const NetDb & database, const IdentHash & ident, uint64_t nowMs)
	{
		return database.FindAnswerableLeaseSetForLookup (ident, nowMs);
	}
	static void SetPendingLeaseSetLookupDeadline (
		NetDb & database, const IdentHash & ident, std::chrono::steady_clock::time_point deadline)
	{
		std::lock_guard lock (database.m_PendingLeaseSetLookupsMutex);
		auto it = database.m_PendingLeaseSetLookups.find (ident);
		assert (it != database.m_PendingLeaseSetLookups.end ());
		it->second.deadline = deadline;
	}
	static void SetPendingLeaseSetLookupGeneration (NetDb & database, uint64_t generation)
	{
		std::lock_guard lock (database.m_PendingLeaseSetLookupsMutex);
		database.m_PendingLeaseSetLookupGeneration = generation;
	}
	static uint64_t PendingLeaseSetLookupGeneration (NetDb & database)
	{
		std::lock_guard lock (database.m_PendingLeaseSetLookupsMutex);
		return database.m_PendingLeaseSetLookupGeneration;
	}
	static size_t PendingLeaseSetLookupCount (NetDb & database)
	{
		std::lock_guard lock (database.m_PendingLeaseSetLookupsMutex);
		return database.m_PendingLeaseSetLookups.size ();
	}
	static auto StoreLeaseSet (
		NetDb & database, const IdentHash & ident, const uint8_t * buf, int len, const LeaseSetReceipt & receipt)
	{
		return database.StoreLeaseSet (ident, buf, len, receipt);
	}
	static auto StoreLeaseSet2 (NetDb & database, const IdentHash & ident, const uint8_t * buf, int len,
		uint8_t storeType, const LeaseSetReceipt & receipt)
	{
		return database.StoreLeaseSet2 (ident, buf, len, storeType, receipt);
	}
	static std::shared_ptr<const RouterInfo> AddRouterInfo (
		NetDb & database, const IdentHash & ident, const uint8_t * buf, int len, bool & updated, bool & structural)
	{
		return database.AddRouterInfo (
			ident, buf, len, updated, RouterInfoStoreSource::UnsolicitedPublication, &structural);
	}
	static bool IsRejected (const auto & result) { return result.outcome == NetDb::LeaseSetStoreOutcome::Rejected; }
	static bool IsInstalled (const auto & result) { return result.outcome == NetDb::LeaseSetStoreOutcome::Installed; }
	static bool IsDuplicate (const auto & result) { return result.outcome == NetDb::LeaseSetStoreOutcome::Duplicate; }
	static std::shared_ptr<LeaseSet> ResultLeaseSet (const auto & result) { return result.leaseSet; }
};
}

namespace
{
using namespace i2p::data;

// Debian 12 interoperability floor. The high-bandwidth floor remains
// stricter and must not be lowered with it.
static_assert (NETDB_MIN_ALLOWED_VERSION == MAKE_VERSION_NUMBER (0, 9, 57),
	"NETDB_MIN_ALLOWED_VERSION must remain the Debian 12 compatibility floor");
static_assert (NETDB_MIN_HIGHBANDWIDTH_VERSION == MAKE_VERSION_NUMBER (0, 9, 62),
	"NETDB_MIN_HIGHBANDWIDTH_VERSION must remain 0.9.62");
static_assert (LeaseSetCacheLimit (true) == 1250, "floodfill LeaseSet cap must match Java");
static_assert (LeaseSetCacheLimit (false) == 750, "ordinary LeaseSet cap must match Java");
static_assert (MAX_NUM_PENDING_LEASESET_LOOKUPS == 4096, "main netDb pending LeaseSet lookup table must stay bounded");

void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe32 (std::vector<uint8_t> & out, uint32_t value)
{
	uint8_t encoded[4];
	htobe32buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	uint8_t encoded[8];
	htobe64buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendString (std::vector<uint8_t> & out, std::string_view value)
{
	assert (value.size () <= 255);
	out.push_back (static_cast<uint8_t> (value.size ()));
	out.insert (out.end (), value.begin (), value.end ());
}

void AppendParam (std::string & out, std::string_view key, std::string_view value)
{
	assert (key.size () <= 255 && value.size () <= 255);
	out.push_back (static_cast<char> (key.size ()));
	out.append (key);
	out.push_back ('=');
	out.push_back (static_cast<char> (value.size ()));
	out.append (value);
	out.push_back (';');
}

void AppendIdentity (std::vector<uint8_t> & out, const PrivateKeys & keys)
{
	auto identity = keys.GetPublic ();
	assert (identity);
	auto offset = out.size ();
	out.resize (offset + identity->GetFullLen ());
	assert (identity->ToBuffer (out.data () + offset, identity->GetFullLen ()) == identity->GetFullLen ());
}

void AppendSignature (std::vector<uint8_t> & out, const PrivateKeys & keys)
{
	auto identity = keys.GetPublic ();
	assert (identity);
	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	keys.Sign (out.data (), static_cast<int> (out.size ()), signature.data ());
	out.insert (out.end (), signature.begin (), signature.end ());
}

std::vector<uint8_t> BuildLeaseSet1 (const PrivateKeys & keys, const std::vector<uint64_t> & endDates)
{
	assert (!endDates.empty () && endDates.size () <= MAX_NUM_LEASES);
	std::vector<uint8_t> buffer;
	AppendIdentity (buffer, keys);
	buffer.resize (buffer.size () + 256, 0); // encryption key
	buffer.resize (buffer.size () + keys.GetPublic ()->GetSigningPublicKeyLen (), 0); // revocation key
	buffer.push_back (static_cast<uint8_t> (endDates.size ()));
	for (size_t i = 0; i < endDates.size (); ++i)
	{
		buffer.resize (buffer.size () + 32, static_cast<uint8_t> (0x30 + i)); // gateway
		AppendBe32 (buffer, static_cast<uint32_t> (0x01020304 + i)); // tunnel ID
		AppendBe64 (buffer, endDates[i]);
	}
	AppendSignature (buffer, keys);
	return buffer;
}

std::vector<uint8_t> BuildLeaseSet2 (
	const PrivateKeys & keys, uint32_t published, uint32_t leaseEnd, uint16_t flags = 0)
{
	assert (leaseEnd >= published);
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_STANDARD_LEASESET2); // covered by the LS2 signature
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, static_cast<uint16_t> (leaseEnd - published));
	AppendBe16 (buffer, flags);
	AppendBe16 (buffer, 0); // properties
	buffer.push_back (1); // one encryption key
	AppendBe16 (buffer, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	AppendBe16 (buffer, 32);
	buffer.resize (buffer.size () + 32, 0x44);
	buffer.push_back (1); // one lease
	buffer.resize (buffer.size () + 32, 0x55); // gateway
	AppendBe32 (buffer, 0x01020304); // tunnel ID
	AppendBe32 (buffer, leaseEnd);
	AppendSignature (buffer, keys);
	return buffer;
}

std::shared_ptr<i2p::I2NPMessage> BuildLeaseSetDatabaseStoreMessage (
	const IdentHash & ident, uint8_t storeType, const uint8_t * body, size_t bodyLen)
{
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, ident.data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = storeType;
	if (bodyLen)
	{
		assert (body);
		payload.insert (payload.end (), body, body + bodyLen);
	}
	auto message = i2p::CreateI2NPMessage (i2p::eI2NPDatabaseStore, payload.data (), payload.size (), 0x6000);
	assert (message);
	return message;
}

std::shared_ptr<i2p::I2NPMessage> BuildRawDatabaseLookupMessage (const IdentHash & searchKey,
	const IdentHash & from, uint8_t flags, uint32_t replyTunnelID, uint16_t excludedCount,
	const std::vector<IdentHash> & excluded, const uint8_t * replyKey = nullptr, size_t replyKeyLen = 0)
{
	std::vector<uint8_t> payload;
	payload.insert (payload.end (), searchKey.data (), searchKey.data () + IdentHash::len);
	payload.insert (payload.end (), from.data (), from.data () + IdentHash::len);
	payload.push_back (flags);
	if (flags & i2p::DATABASE_LOOKUP_DELIVERY_FLAG) AppendBe32 (payload, replyTunnelID);
	AppendBe16 (payload, excludedCount);
	for (const auto & peer : excluded)
		payload.insert (payload.end (), peer.data (), peer.data () + IdentHash::len);
	if (replyKey && replyKeyLen) payload.insert (payload.end (), replyKey, replyKey + replyKeyLen);
	auto message
		= i2p::CreateI2NPMessage (i2p::eI2NPDatabaseLookup, payload.data (), payload.size (), 0x6000);
	assert (message);
	return message;
}

struct MetaEntry
{
	uint32_t endDate;
	uint8_t type;
	uint8_t cost;
};

std::vector<uint8_t> BuildMetaLeaseSet (const PrivateKeys & keys, uint32_t published, uint16_t expires,
	const std::vector<MetaEntry> & entries, uint16_t flags = 0)
{
	assert (entries.size () <= MAX_NUM_LEASES);
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_META_LEASESET2); // covered by the LS2 signature
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, flags);
	AppendBe16 (buffer, 0); // empty properties
	buffer.push_back (static_cast<uint8_t> (entries.size ()));
	for (size_t i = 0; i < entries.size (); ++i)
	{
		buffer.resize (buffer.size () + 32, static_cast<uint8_t> (0x30 + i)); // target hash
		AppendBe16 (buffer, 0); // flags
		buffer.push_back (entries[i].type);
		buffer.push_back (entries[i].cost);
		AppendBe32 (buffer, entries[i].endDate);
	}
	buffer.push_back (0); // no revocations: canonical MetaLeaseSet form
	AppendSignature (buffer, keys);
	return buffer;
}

std::string BuildSSU2AddressOptions ()
{
	std::array<uint8_t, 32> staticKey { };
	std::array<uint8_t, 32> introKey { };
	std::string options;
	AppendParam (options, "host", "8.8.8.8");
	AppendParam (options, "port", "12345");
	AppendParam (options, "s", ByteStreamToBase64 (staticKey.data (), staticKey.size ()));
	AppendParam (options, "i", ByteStreamToBase64 (introKey.data (), introKey.size ()));
	AppendParam (options, "v", "2");
	AppendParam (options, "caps", "BC");
	return options;
}

std::vector<uint8_t> BuildRouterInfo (
	const PrivateKeys & keys, uint64_t published, bool floodfill, const char * version)
{
	std::vector<uint8_t> body;
	AppendBe64 (body, published);
	body.push_back (1); // one address
	body.push_back (0); // cost
	AppendBe64 (body, 0); // address date
	AppendString (body, "SSU2");
	auto addressOptions = BuildSSU2AddressOptions ();
	AppendBe16 (body, static_cast<uint16_t> (addressOptions.size ()));
	body.insert (body.end (), addressOptions.begin (), addressOptions.end ());
	body.push_back (0); // no peer hashes

	std::string properties;
	AppendParam (properties, "caps", floodfill ? "f" : "O");
	AppendParam (properties, "netId", std::to_string (i2p::context.GetNetID ()));
	AppendParam (properties, "router.version", version);
	AppendBe16 (body, static_cast<uint16_t> (properties.size ()));
	body.insert (body.end (), properties.begin (), properties.end ());

	std::vector<uint8_t> buffer;
	AppendIdentity (buffer, keys);
	buffer.insert (buffer.end (), body.begin (), body.end ());
	AppendSignature (buffer, keys);
	return buffer;
}

void TestRouterInfoReplacementPreservesValidEntry ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	auto now = i2p::util::GetMillisecondsSinceEpoch ();

	NetDb db;
	auto originalBuffer = BuildRouterInfo (keys, now - 60 * 1000, false, "2.13.0");
	assert (db.AddRouterInfo (ident, originalBuffer.data (), originalBuffer.size ()));
	auto original = db.FindRouter (ident);
	assert (original && !original->IsUnreachable ());
	assert (db.GetNumRouters () == 1);

	bool duplicateUpdated = true, duplicateStructural = false;
	auto duplicate = NetDbLifecycleTestAccess::AddRouterInfo (
		db, ident, originalBuffer.data (), originalBuffer.size (), duplicateUpdated, duplicateStructural);
	assert (!duplicateUpdated && duplicateStructural && duplicate == original);

	// A valid older RouterInfo is still structurally valid for ACK purposes,
	// while a corrupted older RouterInfo must not be acknowledged.
	auto olderBuffer = BuildRouterInfo (keys, now - 120 * 1000, false, "2.13.0");
	bool olderUpdated = true, olderStructural = false;
	auto older = NetDbLifecycleTestAccess::AddRouterInfo (
		db, ident, olderBuffer.data (), olderBuffer.size (), olderUpdated, olderStructural);
	assert (!olderUpdated && olderStructural && older == original);
	auto brokenOlder = olderBuffer;
	brokenOlder.at (brokenOlder.size () - 1) ^= 0x80;
	bool brokenUpdated = true, brokenStructural = false;
	auto broken = NetDbLifecycleTestAccess::AddRouterInfo (
		db, ident, brokenOlder.data (), brokenOlder.size (), brokenUpdated, brokenStructural);
	assert (!brokenUpdated && !brokenStructural && broken == original);

	// A newer RI from the future is rejected before the stored object is
	// touched. The old code updated first and then erased the entry.
	auto futureBuffer = BuildRouterInfo (keys, now + 60 * 60 * 1000, false, "2.13.0");
	assert (!db.AddRouterInfo (ident, futureBuffer.data (), futureBuffer.size ()));
	auto afterFuture = db.FindRouter (ident);
	assert (afterFuture == original);
	assert (afterFuture->GetTimestamp () == now - 60 * 1000);

	// A newer RI with an invalid signature is also rejected without
	// erasing.
	auto badSignature = BuildRouterInfo (keys, now, false, "2.13.0");
	assert (!badSignature.empty ());
	badSignature.at (badSignature.size () - 1) ^= 0x80;
	assert (!db.AddRouterInfo (ident, badSignature.data (), badSignature.size ()));
	assert (db.FindRouter (ident) == original);

	// A valid newer RI is installed as the already-validated candidate.
	// The
	// map now publishes one generation instead of mutating the old object
	// under
	// the container lock; holders of the previous shared_ptr keep the old
	// descriptor, like the LeaseSet replacement path.
	auto newerBuffer = BuildRouterInfo (keys, now, false, "2.13.0");
	assert (db.AddRouterInfo (ident, newerBuffer.data (), newerBuffer.size ()));
	auto newer = db.FindRouter (ident);
	assert (newer != original);
	assert (newer->GetTimestamp () == now);
	assert (original->GetTimestamp () == now - 60 * 1000);
}

void TestFloodfillMembershipFollowsEligibility ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	auto now = i2p::util::GetMillisecondsSinceEpoch ();

	NetDb db;
	auto floodfill = BuildRouterInfo (keys, now - 60 * 1000, true, "2.13.0");
	assert (db.AddRouterInfo (ident, floodfill.data (), floodfill.size ()));
	assert (db.GetNumFloodfills () == 1);

	// A newer RI that still declares 'f' but fails IsEligibleFloodfill()
	// (version below 0.9.62) must be removed from the floodfill table.
	auto ineligible = BuildRouterInfo (keys, now, true, "0.9.50");
	assert (db.AddRouterInfo (ident, ineligible.data (), ineligible.size ()));
	assert (db.GetNumFloodfills () == 0);

	// Becoming a floodfill again re-inserts it.
	auto eligible = BuildRouterInfo (keys, now + 1000, true, "2.13.0");
	assert (db.AddRouterInfo (ident, eligible.data (), eligible.size ()));
	assert (db.GetNumFloodfills () == 1);

	// Losing the 'f' cap removes it as well.
	auto notFloodfill = BuildRouterInfo (keys, now + 2000, false, "2.13.0");
	assert (db.AddRouterInfo (ident, notFloodfill.data (), notFloodfill.size ()));
	assert (db.GetNumFloodfills () == 0);

	// ClearRouterInfos() takes the container locks and clears both views.
	db.ClearRouterInfos ();
	assert (db.GetNumRouters () == 0);
	assert (db.GetNumFloodfills () == 0);
}

void TestLeaseSet1StoreAndReplacement ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	auto now = i2p::util::GetMillisecondsSinceEpoch ();

	NetDb db;
	auto current = BuildLeaseSet1 (keys, { now + 5 * 60 * 1000, now + 10 * 60 * 1000 });
	assert (db.AddLeaseSet (ident, current.data (), current.size ()));
	auto stored = db.FindLeaseSet (ident);
	assert (stored && stored->IsValid ());
	auto receipt1 = db.GetLeaseSetReceipt (ident);
	assert (receipt1 && receipt1->receivedAsPublished && !receipt1->receivedAsReply);
	auto equal = BuildLeaseSet1 (keys, { now + 5 * 60 * 1000, now + 10 * 60 * 1000 });
	assert (!db.AddLeaseSet (ident, equal.data (), equal.size (), MakeLeaseSetDatabaseStoreReceipt (true)));
	assert (db.FindLeaseSet (ident) == stored);
	receipt1 = db.GetLeaseSetReceipt (ident);
	assert (receipt1 && receipt1->receivedAsPublished && receipt1->receivedAsReply);
	// A public LS1 received as a reply still needs a publication
	// receipt before it can answer another router's lookup.
	NetDb replyFirst;
	assert (replyFirst.AddLeaseSet (ident, current.data (), current.size (), MakeLeaseSetDatabaseStoreReceipt (true)));
	auto replyReceipt = replyFirst.GetLeaseSetReceipt (ident);
	assert (replyReceipt && !replyReceipt->receivedAsPublished && replyReceipt->receivedAsReply);
	assert (!replyFirst.AddLeaseSet (ident, equal.data (), equal.size ()));
	replyReceipt = replyFirst.GetLeaseSetReceipt (ident);
	assert (replyReceipt && replyReceipt->receivedAsPublished && replyReceipt->receivedAsReply);
	// LS1 GetExpirationTime() includes LEASE_ENDDATE_THRESHOLD; the
	// netDb freshness helper removes that local margin before applying
	// Java's 60-second clock fudge.
	const auto ls1Expiration = stored->GetExpirationTime ();
	assert (IsLeaseSetCurrentForNetDb (*stored, ls1Expiration + LEASESET2_CLOCK_FUDGE - LEASE_ENDDATE_THRESHOLD - 1));
	assert (!IsLeaseSetCurrentForNetDb (*stored, ls1Expiration + LEASESET2_CLOCK_FUDGE - LEASE_ENDDATE_THRESHOLD));

	// Java validate(): the earliest lease may not already be older than
	// 10 minutes, even if another lease in the same set is still current.
	auto staleEarliest = BuildLeaseSet1 (keys, { now - 20 * 60 * 1000, now + 12 * 60 * 1000 });
	assert (!db.AddLeaseSet (ident, staleEarliest.data (), staleEarliest.size ()));
	assert (db.FindLeaseSet (ident) == stored);

	// A far-future lease is invalid; the old entry stays valid.
	auto futureLease = BuildLeaseSet1 (keys, { now + 20 * 60 * 1000 });
	assert (!db.AddLeaseSet (ident, futureLease.data (), futureLease.size ()));
	assert (db.FindLeaseSet (ident) == stored);

	// A replay with an older earliest lease is rejected by IsNewer().
	auto replay = BuildLeaseSet1 (keys, { now + 1 * 60 * 1000, now + 11 * 60 * 1000 });
	assert (!db.AddLeaseSet (ident, replay.data (), replay.size ()));
	assert (db.FindLeaseSet (ident) == stored);

	// A genuinely newer set (later earliest lease) replaces it.
	auto newer = BuildLeaseSet1 (keys, { now + 6 * 60 * 1000, now + 12 * 60 * 1000 });
	assert (db.AddLeaseSet (ident, newer.data (), newer.size ()));
	auto updated = db.FindLeaseSet (ident);
	assert (updated && updated != stored);
	assert (updated->GetExpirationTime () > stored->GetExpirationTime ());
}

void TestLeaseSet1StoreKeyBinding ()
{
	NetDb db;
	auto ownerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto signerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ownerIdent = ownerKeys.GetPublic ()->GetIdentHash ();
	const auto signerIdent = signerKeys.GetPublic ()->GetIdentHash ();
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	auto foreign = BuildLeaseSet1 (signerKeys, { nowMs + 5 * 60 * 1000, nowMs + 10 * 60 * 1000 });
	assert (!db.AddLeaseSet (ownerIdent, foreign.data (), foreign.size ()));
	assert (!db.FindLeaseSet (ownerIdent));
	assert (!db.GetLeaseSetReceipt (ownerIdent));
	// The identity inside the LeaseSet is its store key; a foreign lookup key
	// cannot install it under another hash.
	assert (db.AddLeaseSet (signerIdent, foreign.data (), foreign.size ()));
	auto stored = db.FindLeaseSet (signerIdent);
	assert (stored && stored->IsValid ());
	auto receipt = db.GetLeaseSetReceipt (signerIdent);
	assert (receipt && receipt->receivedAsPublished && !receipt->receivedAsReply);
}

void TestLeaseSet2ReplacementAndReplay ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);

	NetDb db;
	auto current = BuildLeaseSet2 (keys, now - 60, now + 300);
	assert (db.AddLeaseSet2 (ident, current.data () + 1, current.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto stored = db.FindLeaseSet (ident);
	assert (stored && stored->IsValid ());
	const auto ls2Expiration = stored->GetExpirationTime ();
	assert (IsLeaseSetCurrentForNetDb (*stored, ls2Expiration + LEASESET2_CLOCK_FUDGE - 1));
	assert (!IsLeaseSetCurrentForNetDb (*stored, ls2Expiration + LEASESET2_CLOCK_FUDGE));

	// A far-future replacement is rejected during validation.
	auto future = BuildLeaseSet2 (keys, now - 60, now + 20 * 60);
	assert (!db.AddLeaseSet2 (ident, future.data () + 1, future.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	assert (db.FindLeaseSet (ident) == stored);

	// An older published timestamp is a replay, even if still current.
	auto replay = BuildLeaseSet2 (keys, now - 120, now + 300);
	assert (!db.AddLeaseSet2 (ident, replay.data () + 1, replay.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	assert (db.FindLeaseSet (ident) == stored);

	// A newer published timestamp replaces it.
	auto newer = BuildLeaseSet2 (keys, now - 30, now + 300);
	assert (db.AddLeaseSet2 (ident, newer.data () + 1, newer.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto updated = db.FindLeaseSet (ident);
	assert (updated && updated != stored);
}

void TestLeaseSetCrossTypeFreshness ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto nowSec = static_cast<uint32_t> (now / 1000);

	NetDb db;
	auto ls1 = BuildLeaseSet1 (keys, { now + 5 * 60 * 1000, now + 10 * 60 * 1000 });
	assert (db.AddLeaseSet (ident, ls1.data (), ls1.size ()));
	auto storedLs1 = db.FindLeaseSet (ident);
	assert (storedLs1 && storedLs1->GetStoreType () == NETDB_STORE_TYPE_LEASESET);
	assert (db.GetLeaseMetadata (0).empty ());
	const auto before = db.GetLeaseMetadata (1);
	assert (before.size () == 1 && before.front ().first == NETDB_STORE_TYPE_LEASESET && !before.front ().second);

	// Java isNewer() uses the earliest lease date for an LS1<->LS2
	// transition.
	auto ls2Newer = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 6 * 60);
	assert (db.AddLeaseSet2 (ident, ls2Newer.data () + 1, ls2Newer.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto storedLs2 = db.FindLeaseSet (ident);
	assert (storedLs2 && storedLs2 != storedLs1);
	const auto after = db.GetLeaseMetadata (2);
	assert (after.size () == 1 && after.front ().first == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (after.front ().second == nowSec - 60 && !before.front ().second);
	assert (storedLs2->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);

	// The reverse direction also compares earliest leases, not header
	// expiry.
	auto ls1Newer = BuildLeaseSet1 (keys, { now + 7 * 60 * 1000, now + 12 * 60 * 1000 });
	assert (db.AddLeaseSet (ident, ls1Newer.data (), ls1Newer.size ()));
	auto storedLs1Again = db.FindLeaseSet (ident);
	assert (storedLs1Again && storedLs1Again != storedLs2);
	assert (storedLs1Again->GetStoreType () == NETDB_STORE_TYPE_LEASESET);

	// An older LS2 must not evict the newer LS1.
	auto ls2Older = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 4 * 60);
	assert (!db.AddLeaseSet2 (ident, ls2Older.data () + 1, ls2Older.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	assert (db.FindLeaseSet (ident) == storedLs1Again);
}

void TestLeaseSetCacheCapacity ()
{
	NetDb db;
	auto status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 0);
	assert (status.capacity == LeaseSetCacheLimit (i2p::context.IsFloodfill ()));
}

void TestLeaseSetCacheEviction ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto keysA
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysB
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysC
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysD
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identA = keysA.GetPublic ()->GetIdentHash ();
	const auto identB = keysB.GetPublic ()->GetIdentHash ();
	const auto identC = keysC.GetPublic ()->GetIdentHash ();
	const auto identD = keysD.GetPublic ()->GetIdentHash ();

	NetDb db;
	Access::SetLeaseSetCap (db, 2);
	auto a = BuildLeaseSet1 (keysA, { now + 5 * 60 * 1000 });
	auto b = BuildLeaseSet1 (keysB, { now + 6 * 60 * 1000 });
	auto c = BuildLeaseSet1 (keysC, { now + 7 * 60 * 1000 });
	assert (db.AddLeaseSet (identA, a.data (), a.size ()));
	assert (db.AddLeaseSet (identB, b.data (), b.size ()));
	assert (db.GetLeaseSetCacheStatus ().depth == 2);
	assert (db.AddLeaseSet (identC, c.data (), c.size ()));
	// Purge finds nothing; the oldest expiry (A) is evicted.
	auto status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 2 && status.capacity == 2 && status.evictions == 1);
	assert (!db.FindLeaseSet (identA));
	auto storedB = db.FindLeaseSet (identB);
	auto storedC = db.FindLeaseSet (identC);
	assert (storedB && storedC);

	// A replay rejected as not newer neither evicts nor refreshes order.
	auto replayB = BuildLeaseSet1 (keysB, { now + 6 * 60 * 1000 });
	assert (!db.AddLeaseSet (identB, replayB.data (), replayB.size ()));
	assert (db.FindLeaseSet (identB) == storedB);
	assert (db.FindLeaseSet (identC) == storedC);
	assert (db.GetLeaseSetCacheStatus ().evictions == 1);

	// Replacing an entry at cap does not evict the key just replaced.
	auto newerB = BuildLeaseSet1 (keysB, { now + 9 * 60 * 1000 });
	assert (db.AddLeaseSet (identB, newerB.data (), newerB.size ()));
	auto replacedB = db.FindLeaseSet (identB);
	assert (replacedB && replacedB != storedB);
	assert (db.FindLeaseSet (identC) == storedC);
	assert (db.GetLeaseSetCacheStatus ().evictions == 1);

	// The next insertion evicts the oldest remaining entry (C), not the
	// just-replaced B.
	auto d = BuildLeaseSet1 (keysD, { now + 8 * 60 * 1000 });
	assert (db.AddLeaseSet (identD, d.data (), d.size ()));
	assert (!db.FindLeaseSet (identC));
	assert (db.FindLeaseSet (identB) == replacedB);
	assert (db.FindLeaseSet (identD));
	assert (db.GetLeaseSetCacheStatus ().evictions == 2);
}

void TestLeaseSet2CacheAdmission ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	const auto nowSec = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto keysA
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysB
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identA = keysA.GetPublic ()->GetIdentHash ();
	const auto identB = keysB.GetPublic ()->GetIdentHash ();
	NetDb db;
	Access::SetLeaseSetCap (db, 1);
	auto a = BuildLeaseSet2 (keysA, nowSec - 60, nowSec + 300);
	auto b = BuildLeaseSet2 (keysB, nowSec - 60, nowSec + 300);
	assert (db.AddLeaseSet2 (identA, a.data () + 1, a.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	assert (db.AddLeaseSet2 (identB, b.data () + 1, b.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 1 && status.capacity == 1 && status.evictions == 1);
	assert (!db.FindLeaseSet (identA));
	assert (db.FindLeaseSet (identB));
}

void TestLeaseSetReceiptHelpers ()
{
	LeaseSetReceipt empty;
	assert (!empty.receivedAsPublished && !empty.receivedAsReply && !empty.receivedBy);

	IdentHash senderA, senderB;
	senderA.Fill (0x11);
	senderB.Fill (0x22);

	LeaseSetReceipt stored;
	stored.receivedAsPublished = true;
	stored.receivedBy = senderA;
	LeaseSetReceipt incoming;
	incoming.receivedAsReply = true;
	incoming.receivedBy = senderB;
	auto merged = MergeLeaseSetReceipt (stored, incoming);
	assert (merged.receivedAsPublished);
	assert (!merged.receivedAsReply);
	assert (merged.receivedBy && *merged.receivedBy == senderB);

	LeaseSetReceipt storedReply;
	storedReply.receivedAsReply = true;
	storedReply.receivedBy = senderA;
	LeaseSetReceipt incomingNoSender;
	incomingNoSender.receivedAsPublished = true;
	incomingNoSender.receivedAsReply = true;
	auto mergedReply = MergeLeaseSetReceipt (storedReply, incomingNoSender);
	assert (mergedReply.receivedAsPublished && mergedReply.receivedAsReply);
	assert (mergedReply.receivedBy && *mergedReply.receivedBy == senderA);

	LeaseSetReceipt incomingSenderOnly;
	incomingSenderOnly.receivedBy = senderB;
	auto mergedSender = MergeLeaseSetReceipt (storedReply, incomingSenderOnly);
	assert (mergedSender.receivedAsReply);
	assert (mergedSender.receivedBy && *mergedSender.receivedBy == senderB);

	auto unsolicited = MakeLeaseSetDatabaseStoreReceipt (false);
	assert (unsolicited.receivedAsPublished && !unsolicited.receivedAsReply && !unsolicited.receivedBy);
	auto reply = MakeLeaseSetDatabaseStoreReceipt (true);
	assert (!reply.receivedAsPublished && reply.receivedAsReply && !reply.receivedBy);
	auto clientStore = MakeLeaseSetDatabaseStoreReceipt (false, false);
	assert (!clientStore.receivedAsPublished && !clientStore.receivedAsReply);
	auto clientReply = MakeLeaseSetDatabaseStoreReceipt (true, false);
	assert (!clientReply.receivedAsPublished && clientReply.receivedAsReply);

	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto nowSec = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto publishedBuf = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
	LeaseSet2 publishedLs (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, publishedBuf.data () + 1, publishedBuf.size () - 1, false);
	assert (publishedLs.IsValid () && publishedLs.IsPublic ());
	assert (IsLeaseSetPublished (publishedLs, unsolicited));
	assert (!IsLeaseSetPublished (publishedLs, reply));
	auto unpublishedBuf = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300, LEASESET2_FLAG_UNPUBLISHED_LEASESET);
	LeaseSet2 unpublishedLs (
		NETDB_STORE_TYPE_STANDARD_LEASESET2, unpublishedBuf.data () + 1, unpublishedBuf.size () - 1, false);
	assert (unpublishedLs.IsValid () && !unpublishedLs.IsPublic ());
	assert (!IsLeaseSetPublished (unpublishedLs, unsolicited));
	assert (!IsLeaseSetPublished (unpublishedLs, MakeLeaseSetDatabaseStoreReceipt (true)));
	auto unpublishedReceipt = MakeLeaseSetDatabaseStoreReceipt (unpublishedLs, false);
	assert (!unpublishedReceipt.receivedAsPublished && !unpublishedReceipt.receivedAsReply);
	auto publishedReceipt = MakeLeaseSetDatabaseStoreReceipt (publishedLs, false);
	assert (publishedReceipt.receivedAsPublished && !publishedReceipt.receivedAsReply);
}

void TestLeaseSetReceiptStoreAndAnswer ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);
	const LeaseSetReceipt replyReceipt = MakeLeaseSetDatabaseStoreReceipt (true);

	NetDb db;
	auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
	assert (db.AddLeaseSet2 (ident, ls2.data () + 1, ls2.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto stored = db.FindLeaseSet (ident);
	assert (stored && stored->IsValid ());
	auto receipt = db.GetLeaseSetReceipt (ident);
	assert (receipt && receipt->receivedAsPublished && !receipt->receivedAsReply);
	assert (db.GetNumPublishedLeaseSets () == 1);
	assert (Access::FindAnswerableLeaseSet (db, ident, nowMs) == stored);

	// Equal valid duplicate with RAR receipt merges flags, returns false
	// and retains the pointer, order and expiry.
	assert (
		!db.AddLeaseSet2 (ident, ls2.data () + 1, ls2.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2, replyReceipt));
	assert (db.FindLeaseSet (ident) == stored);
	receipt = db.GetLeaseSetReceipt (ident);
	assert (receipt && receipt->receivedAsPublished && receipt->receivedAsReply);
	const auto metadataBefore = db.GetLeaseMetadata (1);
	auto older = BuildLeaseSet2 (keys, nowSec - 120, nowSec + 300);
	assert (!db.AddLeaseSet2 (
		ident, older.data () + 1, older.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2, replyReceipt));
	assert (db.FindLeaseSet (ident) == stored);
	assert (db.GetLeaseMetadata (1) == metadataBefore);

	// RAR-only cache entries are never answered even while public/current.
	auto replyKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto replyIdent = replyKeys.GetPublic ()->GetIdentHash ();
	auto replyLs = BuildLeaseSet2 (replyKeys, nowSec - 60, nowSec + 300);
	assert (db.AddLeaseSet2 (
		replyIdent, replyLs.data () + 1, replyLs.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2, replyReceipt));
	auto replyStored = db.FindLeaseSet (replyIdent);
	assert (replyStored && replyStored->IsValid ());
	auto replyStoredReceipt = db.GetLeaseSetReceipt (replyIdent);
	assert (replyStoredReceipt && !replyStoredReceipt->receivedAsPublished && replyStoredReceipt->receivedAsReply);
	assert (!Access::FindAnswerableLeaseSet (db, replyIdent, nowMs));
	assert (
		!db.AddLeaseSet2 (replyIdent, replyLs.data () + 1, replyLs.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	replyStoredReceipt = db.GetLeaseSetReceipt (replyIdent);
	assert (replyStoredReceipt && replyStoredReceipt->receivedAsPublished && replyStoredReceipt->receivedAsReply);
	assert (Access::FindAnswerableLeaseSet (db, replyIdent, nowMs) == replyStored);

	// Unpublished LS2 is rejected by the main cache and never answerable.
	auto unpublishedKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto unpublishedIdent = unpublishedKeys.GetPublic ()->GetIdentHash ();
	auto unpublished = BuildLeaseSet2 (unpublishedKeys, nowSec - 60, nowSec + 300, LEASESET2_FLAG_UNPUBLISHED_LEASESET);
	assert (!db.AddLeaseSet2 (
		unpublishedIdent, unpublished.data () + 1, unpublished.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	assert (!db.FindLeaseSet (unpublishedIdent));
	assert (!db.GetLeaseSetReceipt (unpublishedIdent));
	assert (!Access::FindAnswerableLeaseSet (db, unpublishedIdent, nowMs));

	// Invalid older candidate must not merge receipt flags.
	auto invalidKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto invalidIdent = invalidKeys.GetPublic ()->GetIdentHash ();
	auto validInvalid = BuildLeaseSet2 (invalidKeys, nowSec - 60, nowSec + 300);
	assert (db.AddLeaseSet2 (
		invalidIdent, validInvalid.data () + 1, validInvalid.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2));
	auto invalidStored = db.FindLeaseSet (invalidIdent);
	auto invalidBefore = db.GetLeaseSetReceipt (invalidIdent);
	assert (invalidStored && invalidBefore && invalidBefore->receivedAsPublished && !invalidBefore->receivedAsReply);
	auto invalidCandidate = BuildLeaseSet2 (invalidKeys, nowSec - 120, nowSec + 300);
	invalidCandidate.back () ^= 0x80;
	assert (!db.AddLeaseSet2 (invalidIdent, invalidCandidate.data () + 1, invalidCandidate.size () - 1,
		NETDB_STORE_TYPE_STANDARD_LEASESET2, replyReceipt));
	assert (db.FindLeaseSet (invalidIdent) == invalidStored);
	auto invalidAfter = db.GetLeaseSetReceipt (invalidIdent);
	assert (invalidAfter && *invalidAfter == *invalidBefore);
}

void TestLeaseSetReceiptCapPreservation ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto keysA
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysB
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysC
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identA = keysA.GetPublic ()->GetIdentHash ();
	const auto identB = keysB.GetPublic ()->GetIdentHash ();
	const auto identC = keysC.GetPublic ()->GetIdentHash ();
	auto a = BuildLeaseSet1 (keysA, { now + 5 * 60 * 1000 });
	auto b = BuildLeaseSet1 (keysB, { now + 6 * 60 * 1000 });
	auto c = BuildLeaseSet1 (keysC, { now + 7 * 60 * 1000 });
	const LeaseSetReceipt rar = MakeLeaseSetDatabaseStoreReceipt (true);

	NetDb db;
	Access::SetLeaseSetCap (db, 2);
	assert (db.AddLeaseSet (identA, a.data (), a.size (), rar));
	auto storedA = db.FindLeaseSet (identA);
	assert (storedA);
	assert (db.AddLeaseSet (identB, b.data (), b.size ()));
	auto storedB = db.FindLeaseSet (identB);
	assert (storedB);
	assert (db.AddLeaseSet (identC, c.data (), c.size ()));
	// Oldest entry A is RAR-protected, so the newer non-RAR B is evicted.
	assert (db.FindLeaseSet (identA) == storedA);
	auto receiptA = db.GetLeaseSetReceipt (identA);
	assert (receiptA && receiptA->receivedAsReply && !receiptA->receivedAsPublished);
	assert (!db.FindLeaseSet (identB));
	assert (!db.GetLeaseSetReceipt (identB));
	assert (db.FindLeaseSet (identC));
	auto status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 2 && status.capacity == 2 && status.evictions == 1);

	// All-RAR entries may stay above a lowered cap and cannot be evicted
	// to admit a new non-RAR store.
	auto keysD
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysE
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysF
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identD = keysD.GetPublic ()->GetIdentHash ();
	const auto identE = keysE.GetPublic ()->GetIdentHash ();
	const auto identF = keysF.GetPublic ()->GetIdentHash ();
	auto d = BuildLeaseSet1 (keysD, { now + 5 * 60 * 1000 });
	auto e = BuildLeaseSet1 (keysE, { now + 6 * 60 * 1000 });
	auto f = BuildLeaseSet1 (keysF, { now + 7 * 60 * 1000 });
	NetDb rarDb;
	Access::SetLeaseSetCap (rarDb, 2);
	assert (rarDb.AddLeaseSet (identD, d.data (), d.size (), rar));
	assert (rarDb.AddLeaseSet (identE, e.data (), e.size (), rar));
	auto storedD = rarDb.FindLeaseSet (identD);
	auto storedE = rarDb.FindLeaseSet (identE);
	assert (storedD && storedE);
	Access::SetLeaseSetCap (rarDb, 1);
	Access::ManageLeaseSets (rarDb);
	assert (rarDb.FindLeaseSet (identD) == storedD);
	assert (rarDb.FindLeaseSet (identE) == storedE);
	status = rarDb.GetLeaseSetCacheStatus ();
	assert (status.depth == 2 && status.capacity == 1 && status.evictions == 0);
	assert (!rarDb.AddLeaseSet (identF, f.data (), f.size ()));
	assert (rarDb.FindLeaseSet (identD) == storedD);
	assert (rarDb.FindLeaseSet (identE) == storedE);
}

void TestDuplicateMergeKeepsOrder ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto keysA
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysB
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysC
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identA = keysA.GetPublic ()->GetIdentHash ();
	const auto identB = keysB.GetPublic ()->GetIdentHash ();
	const auto identC = keysC.GetPublic ()->GetIdentHash ();
	auto a = BuildLeaseSet1 (keysA, { now + 5 * 60 * 1000 });
	auto b = BuildLeaseSet1 (keysB, { now + 6 * 60 * 1000 });
	auto c = BuildLeaseSet1 (keysC, { now + 7 * 60 * 1000 });
	NetDb db;
	Access::SetLeaseSetCap (db, 2);
	assert (db.AddLeaseSet (identA, a.data (), a.size ()));
	assert (db.AddLeaseSet (identB, b.data (), b.size ()));
	auto storedA = db.FindLeaseSet (identA);
	auto storedB = db.FindLeaseSet (identB);
	assert (storedA && storedB);
	// Use a published duplicate here so the order assertion is not
	// confounded by the separate RAR eviction-protection rule below.
	assert (!db.AddLeaseSet (identA, a.data (), a.size (), MakeLeaseSetDatabaseStoreReceipt (false)));
	assert (db.FindLeaseSet (identA) == storedA);
	auto mergedReceipt = db.GetLeaseSetReceipt (identA);
	assert (mergedReceipt && mergedReceipt->receivedAsPublished && !mergedReceipt->receivedAsReply);
	// A duplicate merge must not refresh A's eviction order.
	assert (db.AddLeaseSet (identC, c.data (), c.size ()));
	assert (!db.FindLeaseSet (identA));
	assert (db.FindLeaseSet (identB) == storedB);
	assert (db.FindLeaseSet (identC));
	assert (db.GetLeaseSetCacheStatus ().evictions == 1);

	// A duplicate RAR receipt protects the existing entry from trimming
	// while an unprotected sibling is evicted.
	NetDb rarDb;
	Access::SetLeaseSetCap (rarDb, 2);
	assert (rarDb.AddLeaseSet (identA, a.data (), a.size (), MakeLeaseSetDatabaseStoreReceipt (false)));
	assert (rarDb.AddLeaseSet (identB, b.data (), b.size (), MakeLeaseSetDatabaseStoreReceipt (false)));
	auto rarStoredA = rarDb.FindLeaseSet (identA);
	auto rarStoredB = rarDb.FindLeaseSet (identB);
	assert (rarStoredA && rarStoredB);
	assert (!rarDb.AddLeaseSet (identA, a.data (), a.size (), MakeLeaseSetDatabaseStoreReceipt (true)));
	auto rarReceipt = rarDb.GetLeaseSetReceipt (identA);
	assert (rarReceipt && rarReceipt->receivedAsPublished && rarReceipt->receivedAsReply);
	assert (rarDb.AddLeaseSet (identC, c.data (), c.size ()));
	assert (rarDb.FindLeaseSet (identA) == rarStoredA);
	assert (!rarDb.FindLeaseSet (identB));
	assert (rarDb.FindLeaseSet (identC));
	assert (rarDb.GetLeaseSetCacheStatus ().evictions == 1);
}

void TestLeaseSetCachePurgeAndOfflineCleanup ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto keysA
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysB
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto keysC
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identA = keysA.GetPublic ()->GetIdentHash ();
	const auto identB = keysB.GetPublic ()->GetIdentHash ();
	const auto identC = keysC.GetPublic ()->GetIdentHash ();

	NetDb db;
	Access::SetLeaseSetCap (db, 2);
	auto a = BuildLeaseSet1 (keysA, { now + 5 * 60 * 1000 });
	auto b = BuildLeaseSet1 (keysB, { now + 6 * 60 * 1000 });
	auto c = BuildLeaseSet1 (keysC, { now + 7 * 60 * 1000 });
	assert (db.AddLeaseSet (identA, a.data (), a.size ()));
	assert (db.AddLeaseSet (identB, b.data (), b.size ()));
	auto storedA = db.FindLeaseSet (identA);
	assert (storedA);
	storedA->ExpireLease ();

	// Insertion at cap purges the expired entry first, so no live entry is
	// evicted and the eviction counter stays unchanged.
	assert (db.AddLeaseSet (identC, c.data (), c.size ()));
	auto status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 2 && status.evictions == 0 && status.expired == 1);
	assert (!db.FindLeaseSet (identA));
	assert (db.FindLeaseSet (identB));
	assert (db.FindLeaseSet (identC));

	// Maintenance runs without starting transports or a netDb worker,
	// removes expired entries and enforces a lowered capacity.
	auto storedB = db.FindLeaseSet (identB);
	assert (storedB);
	storedB->ExpireLease ();
	Access::SetLeaseSetCap (db, 1);
	Access::ManageLeaseSets (db);
	status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 1 && status.capacity == 1);
	assert (status.expired == 2 && status.evictions == 0);
	assert (!db.FindLeaseSet (identB));
	assert (db.FindLeaseSet (identC));
	auto storedC = db.FindLeaseSet (identC);
	assert (storedC);
	storedC->ExpireLease ();
	Access::ManageLeaseSets (db);
	status = db.GetLeaseSetCacheStatus ();
	assert (status.depth == 0 && status.expired == 3);
}

void TestMetaLeaseSetNetDbAdmission ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	const uint32_t nowSec = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	const uint32_t latest = nowSec + 600;
	const uint32_t earliest = nowSec + 300;
	std::vector<MetaEntry> entries { { earliest, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
		{ latest, NETDB_STORE_TYPE_META_LEASESET2, 5 } };

	NetDb db;
	const uint32_t published = nowSec - 120;
	auto canonical = BuildMetaLeaseSet (keys, published, static_cast<uint16_t> (latest - published), entries);
	IdentHash wrongKey = ident;
	wrongKey ()[0] ^= 1;
	assert (!db.AddLeaseSet2 (wrongKey, canonical.data () + 1, canonical.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	assert (!db.FindLeaseSet (wrongKey) && !db.FindLeaseSet (ident));

	// Mixing LS1 and Meta uses the earliest entry, even when the LS1
	// has a later final expiration.
	auto olderLS1 = BuildLeaseSet1 (keys, { (nowSec + 200) * 1000ULL, (nowSec + 700) * 1000ULL });
	assert (db.AddLeaseSet (ident, olderLS1.data (), olderLS1.size ()));
	auto padded = canonical;
	padded.push_back (0xAC);
	assert (db.AddLeaseSet2 (ident, padded.data () + 1, padded.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	auto stored = db.FindLeaseSet (ident);
	assert (stored && stored->IsValid ());
	assert (stored->GetStoreType () == NETDB_STORE_TYPE_META_LEASESET2);
	assert (stored->GetExpirationTime () == static_cast<uint64_t> (latest) * 1000);
	assert (stored->GetEarliestLeaseDate () == static_cast<uint64_t> (earliest) * 1000);
	assert (stored->GetBufferLen () == canonical.size () - 1);
	assert (!memcmp (stored->GetBuffer (), canonical.data () + 1, stored->GetBufferLen ()));
	assert (!db.AddLeaseSet (ident, olderLS1.data (), olderLS1.size ()));
	assert (NetDbLifecycleTestAccess::FindAnswerableLeaseSet (db, ident, nowSec * 1000ULL) == stored);

	// Java isCurrent(CLOCK_FUDGE_FACTOR): the canonical Meta expiry
	// remains usable through the 60-second clock fudge and is stale at
	// exactly expires + fudge.
	const auto expires = stored->GetExpirationTime ();
	assert (IsLeaseSetCurrentForNetDb (*stored, expires));
	assert (IsLeaseSetCurrentForNetDb (*stored, expires + LEASESET2_CLOCK_FUDGE - 1));
	assert (!IsLeaseSetCurrentForNetDb (*stored, expires + LEASESET2_CLOCK_FUDGE));

	// Older published timestamp: valid parsing, rejected replay. The
	// staler published value cannot replace even with a later entry.
	const uint32_t olderPublished = nowSec - 240;
	const uint32_t olderLatest = nowSec + 700;
	auto replay = BuildMetaLeaseSet (keys, olderPublished, static_cast<uint16_t> (olderLatest - olderPublished),
		{ { nowSec + 400, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
			{ olderLatest, NETDB_STORE_TYPE_META_LEASESET2, 1 } });
	assert (!db.AddLeaseSet2 (ident, replay.data () + 1, replay.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	assert (db.FindLeaseSet (ident) == stored);

	// Newer published timestamp replaces the stored Meta LeaseSet.
	const uint32_t newerPublished = nowSec - 60;
	const uint32_t newerLatest = nowSec + 700;
	auto newer = BuildMetaLeaseSet (keys, newerPublished, static_cast<uint16_t> (newerLatest - newerPublished),
		{ { nowSec + 300, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 },
			{ newerLatest, NETDB_STORE_TYPE_META_LEASESET2, 5 } });
	assert (db.AddLeaseSet2 (ident, newer.data () + 1, newer.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	auto updated = db.FindLeaseSet (ident);
	assert (updated && updated != stored && updated->IsValid ());
	assert (updated->GetExpirationTime () == static_cast<uint64_t> (newerLatest) * 1000);

	// Unpublished Meta (0x02) and a non-canonical header expiry (Java's
	// re-serialised signature check would reject it) leave the cache as is.
	const uint32_t unpublishedPublished = nowSec - 30;
	const uint32_t unpublishedLatest = nowSec + 400;
	auto unpublished = BuildMetaLeaseSet (keys, unpublishedPublished,
		static_cast<uint16_t> (unpublishedLatest - unpublishedPublished),
		{ { unpublishedLatest, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 } }, 0x0002);
	assert (
		!db.AddLeaseSet2 (ident, unpublished.data () + 1, unpublished.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	const uint32_t mismatchedPublished = nowSec - 45;
	const uint32_t mismatchedLatest = nowSec + 500;
	auto mismatched = BuildMetaLeaseSet (keys, mismatchedPublished,
		static_cast<uint16_t> (mismatchedLatest - mismatchedPublished - 1),
		{ { mismatchedLatest, NETDB_STORE_TYPE_STANDARD_LEASESET2, 1 } });
	assert (!db.AddLeaseSet2 (ident, mismatched.data () + 1, mismatched.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	assert (db.FindLeaseSet (ident) == updated);
	auto newerLS1 = BuildLeaseSet1 (keys, { (nowSec + 400) * 1000ULL, (nowSec + 500) * 1000ULL });
	assert (db.AddLeaseSet (ident, newerLS1.data (), newerLS1.size ()));
	auto current = db.FindLeaseSet (ident);
	assert (current && current->GetStoreType () == NETDB_STORE_TYPE_LEASESET);
	assert (!db.AddLeaseSet2 (ident, newer.data () + 1, newer.size () - 1, NETDB_STORE_TYPE_META_LEASESET2));
	assert (db.FindLeaseSet (ident) == current);
}

void TestNonFloodfillLeaseSetStore ()
{
	// Java's main netDb keeps published LeaseSets even when the router is
	// not a floodfill; the role only changes the cache cap.
	assert (!i2p::context.IsFloodfill ());
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	const uint32_t nowSec = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	std::memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, ident.data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = NETDB_STORE_TYPE_STANDARD_LEASESET2;
	payload.insert (payload.end (), ls2.begin () + 1, ls2.end ());
	auto message = i2p::CreateI2NPMessage (i2p::eI2NPDatabaseStore, payload.data (), payload.size (), 0x5151);
	assert (message);
	message->fromTunnel = true;

	NetDb db;
	NetDbLifecycleTestAccess::HandleDatabaseStore (db, message);
	auto stored = db.FindLeaseSet (ident);
	assert (stored && stored->IsValid () && stored->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	// Delivery origin never changes the main-DB unsolicited receipt.
	auto receipt = db.GetLeaseSetReceipt (ident);
	assert (receipt && receipt->receivedAsPublished && !receipt->receivedAsReply);
}

void TestPendingLeaseSetLookupLifecycle ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	using Clock = std::chrono::steady_clock;
	const auto base = Clock::now ();
	const auto minute = std::chrono::minutes (1);
	IdentHash keyA, keyB, keyC;
	keyA.Fill (0xA1);
	keyB.Fill (0xB2);
	keyC.Fill (0xC3);

	NetDb db;
	const auto deadlineA = base + 10 * minute;
	auto genA = db.BeginPendingLeaseSetLookup (keyA, deadlineA);
	assert (genA && *genA != 0);
	// Duplicate active Begin keeps the generation and deadline.
	assert (!db.BeginPendingLeaseSetLookup (keyA, base + 20 * minute));
	assert (db.GetPendingLeaseSetLookupGeneration (keyA, base + minute) == genA);
	assert (Access::PendingLeaseSetLookupCount (db) == 1);

	// Deadline equality is expired; Get reports without mutating.
	assert (!db.GetPendingLeaseSetLookupGeneration (keyA, deadlineA));
	assert (db.GetPendingLeaseSetLookupGeneration (keyA, deadlineA - std::chrono::seconds (1)) == genA);
	assert (!db.CompletePendingLeaseSetLookup (keyA, *genA + 1, base + minute));
	assert (!db.CancelPendingLeaseSetLookup (keyA, *genA + 1));
	assert (!db.CompletePendingLeaseSetLookup (keyA, *genA, deadlineA));
	assert (Access::PendingLeaseSetLookupCount (db) == 1);
	assert (db.ExpirePendingLeaseSetLookups (deadlineA) == 1);
	assert (!db.GetPendingLeaseSetLookupGeneration (keyA, base));

	// Cancel is exact-generation; stale replay cannot clear a successor.
	auto first = db.BeginPendingLeaseSetLookup (keyA, base + 10 * minute);
	assert (first);
	assert (db.CancelPendingLeaseSetLookup (keyA, *first));
	assert (!db.CancelPendingLeaseSetLookup (keyA, *first));
	auto successor = db.BeginPendingLeaseSetLookup (keyA, base + 10 * minute);
	assert (successor && *successor > *first);
	assert (!db.CompletePendingLeaseSetLookup (keyA, *first, base + minute));
	assert (!db.CancelPendingLeaseSetLookup (keyA, *first));
	assert (db.GetPendingLeaseSetLookupGeneration (keyA, base + minute) == successor);
	assert (db.CompletePendingLeaseSetLookup (keyA, *successor, base + minute));
	assert (!db.GetPendingLeaseSetLookupGeneration (keyA, base + minute));

	// Cancel also refuses a deadline reached before completion.
	auto expiredCancel = db.BeginPendingLeaseSetLookup (keyB, base + 10 * minute);
	assert (expiredCancel);
	Access::SetPendingLeaseSetLookupDeadline (db, keyB, Clock::now ());
	assert (!db.CancelPendingLeaseSetLookup (keyB, *expiredCancel));
	assert (db.ExpirePendingLeaseSetLookups (base + 20 * minute) == 1);

	// Expire removes only entries at or before the supplied instant.
	const auto d1 = base + 10 * minute;
	const auto d2 = base + 20 * minute;
	assert (db.BeginPendingLeaseSetLookup (keyA, d1));
	assert (db.BeginPendingLeaseSetLookup (keyB, d2));
	assert (db.ExpirePendingLeaseSetLookups (base + 5 * minute) == 0);
	assert (db.ExpirePendingLeaseSetLookups (d1) == 1);
	assert (!db.GetPendingLeaseSetLookupGeneration (keyA, base));
	assert (db.GetPendingLeaseSetLookupGeneration (keyB, base));
	assert (db.ExpirePendingLeaseSetLookups (d2) == 1);

	// Capacity rejects one more active key; an expired entry is purged
	// before the capacity check.
	NetDb capacityDb;
	const auto capacityDeadline = base + 30 * minute;
	for (size_t i = 0; i < MAX_NUM_PENDING_LEASESET_LOOKUPS; ++i)
	{
		uint8_t raw[IdentHash::len] { };
		raw[0] = static_cast<uint8_t> (i >> 24);
		raw[1] = static_cast<uint8_t> (i >> 16);
		raw[2] = static_cast<uint8_t> (i >> 8);
		raw[3] = static_cast<uint8_t> (i);
		IdentHash key (raw);
		assert (capacityDb.BeginPendingLeaseSetLookup (key, capacityDeadline));
	}
	assert (Access::PendingLeaseSetLookupCount (capacityDb) == MAX_NUM_PENDING_LEASESET_LOOKUPS);
	IdentHash fullKey;
	fullKey.Fill (0xEE);
	assert (!capacityDb.BeginPendingLeaseSetLookup (fullKey, capacityDeadline));
	uint8_t expiredRaw[IdentHash::len] { };
	IdentHash expiredKey (expiredRaw);
	Access::SetPendingLeaseSetLookupDeadline (capacityDb, expiredKey, Clock::now ());
	assert (capacityDb.BeginPendingLeaseSetLookup (fullKey, capacityDeadline));
	assert (!capacityDb.GetPendingLeaseSetLookupGeneration (expiredKey, base));
	assert (capacityDb.GetPendingLeaseSetLookupGeneration (fullKey, base));

	// Stop clears the table while the monotonic counter persists.
	NetDb restartDb;
	auto restartFirst = restartDb.BeginPendingLeaseSetLookup (keyC, base + 10 * minute);
	assert (restartFirst);
	restartDb.Stop ();
	assert (!restartDb.GetPendingLeaseSetLookupGeneration (keyC, base));
	assert (Access::PendingLeaseSetLookupCount (restartDb) == 0);
	auto restartSecond = restartDb.BeginPendingLeaseSetLookup (keyC, base + 10 * minute);
	assert (restartSecond && *restartSecond > *restartFirst);
	assert (!restartDb.CompletePendingLeaseSetLookup (keyC, *restartFirst, base + minute));
	assert (restartDb.GetPendingLeaseSetLookupGeneration (keyC, base) == restartSecond);
	assert (restartDb.CancelPendingLeaseSetLookup (keyC, *restartSecond));

	// Generation exhaustion fails closed without reusing a value.
	NetDb exhaustedDb;
	Access::SetPendingLeaseSetLookupGeneration (exhaustedDb, std::numeric_limits<uint64_t>::max ());
	assert (!exhaustedDb.BeginPendingLeaseSetLookup (keyC, base + 10 * minute));
	assert (Access::PendingLeaseSetLookupGeneration (exhaustedDb) == std::numeric_limits<uint64_t>::max ());
	assert (Access::PendingLeaseSetLookupCount (exhaustedDb) == 0);

	// A zero identity cannot occupy the pending table.
	IdentHash zeroIdent;
	zeroIdent.Fill (0);
	assert (!exhaustedDb.BeginPendingLeaseSetLookup (zeroIdent, base + 10 * minute));
	assert (Access::PendingLeaseSetLookupCount (exhaustedDb) == 0);
}

void TestPendingLeaseSetExpiryAndRejectedRestore ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	using Clock = std::chrono::steady_clock;
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);
	const auto pendingDeadline = Clock::now () + std::chrono::minutes (10);

	// A pending lookup that expires before commit is classified unsolicited
	// (RAP, not RAR) and the expired entry is removed.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::SetPendingLeaseSetLookupDeadline (db, ident, Clock::now ());
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored && stored->IsValid ());
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && receipt->receivedAsPublished && !receipt->receivedAsReply);
		assert (Access::FindAnswerableLeaseSet (db, ident, nowMs) == stored);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
		assert (Access::PendingLeaseSetLookupCount (db) == 0);
	}

	// A store rejected by cache capacity restores the exact claimed
	// pending generation and leaves no cache entry or receipt.
	{
		NetDb db;
		Access::SetLeaseSetCap (db, 1);
		auto firstKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto firstIdent = firstKeys.GetPublic ()->GetIdentHash ();
		auto first = BuildLeaseSet2 (firstKeys, nowSec - 60, nowSec + 300);
		assert (db.AddLeaseSet2 (firstIdent, first.data () + 1, first.size () - 1, NETDB_STORE_TYPE_STANDARD_LEASESET2,
			MakeLeaseSetDatabaseStoreReceipt (true)));
		auto secondKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto secondIdent = secondKeys.GetPublic ()->GetIdentHash ();
		auto second = BuildLeaseSet2 (secondKeys, nowSec - 60, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (secondIdent, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				secondIdent, NETDB_STORE_TYPE_STANDARD_LEASESET2, second.data () + 1, second.size () - 1));
		assert (!db.FindLeaseSet (secondIdent));
		assert (!db.GetLeaseSetReceipt (secondIdent));
		assert (db.FindLeaseSet (firstIdent));
		assert (db.GetPendingLeaseSetLookupGeneration (secondIdent, Clock::now ()) == generation);
		assert (Access::PendingLeaseSetLookupCount (db) == 1);
		assert (db.CancelPendingLeaseSetLookup (secondIdent, *generation));
	}
}

void TestLeaseSetPendingDatabaseStoreReceipts ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	using Clock = std::chrono::steady_clock;
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);
	const auto pendingDeadline = Clock::now () + std::chrono::minutes (10);

	// A matched pending lookup stores a reply-only LS2.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored && stored->IsValid ());
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && !receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (!receipt->receivedBy);
		assert (!Access::FindAnswerableLeaseSet (db, ident, nowMs));
		assert (db.GetNumPublishedLeaseSets () == 0);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// A matched pending lookup also stores a reply-only LS1.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto ls1 = BuildLeaseSet1 (keys, { nowMs + 5 * 60 * 1000, nowMs + 10 * 60 * 1000 });
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (
			db, BuildLeaseSetDatabaseStoreMessage (ident, NETDB_STORE_TYPE_LEASESET, ls1.data (), ls1.size ()));
		auto stored = db.FindLeaseSet (ident);
		assert (stored && stored->IsValid ());
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && !receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (!receipt->receivedBy);
		assert (!Access::FindAnswerableLeaseSet (db, ident, nowMs));
		assert (db.GetNumPublishedLeaseSets () == 0);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// Unsolicited LS1/LS2 stores publish and remain answerable.
	{
		NetDb db;
		auto ls2Keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ls2Ident = ls2Keys.GetPublic ()->GetIdentHash ();
		auto ls2 = BuildLeaseSet2 (ls2Keys, nowSec - 60, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ls2Ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		auto storedLs2 = db.FindLeaseSet (ls2Ident);
		assert (storedLs2 && storedLs2->IsValid ());
		auto ls2Receipt = db.GetLeaseSetReceipt (ls2Ident);
		assert (ls2Receipt && ls2Receipt->receivedAsPublished && !ls2Receipt->receivedAsReply);
		assert (!ls2Receipt->receivedBy);
		assert (Access::FindAnswerableLeaseSet (db, ls2Ident, nowMs) == storedLs2);
		assert (!db.GetPendingLeaseSetLookupGeneration (ls2Ident, Clock::now ()));

		auto ls1Keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ls1Ident = ls1Keys.GetPublic ()->GetIdentHash ();
		auto ls1 = BuildLeaseSet1 (ls1Keys, { nowMs + 5 * 60 * 1000, nowMs + 10 * 60 * 1000 });
		Access::HandleDatabaseStore (
			db, BuildLeaseSetDatabaseStoreMessage (ls1Ident, NETDB_STORE_TYPE_LEASESET, ls1.data (), ls1.size ()));
		auto storedLs1 = db.FindLeaseSet (ls1Ident);
		assert (storedLs1 && storedLs1->IsValid ());
		auto ls1Receipt = db.GetLeaseSetReceipt (ls1Ident);
		assert (ls1Receipt && ls1Receipt->receivedAsPublished && !ls1Receipt->receivedAsReply);
		assert (Access::FindAnswerableLeaseSet (db, ls1Ident, nowMs) == storedLs1);
		assert (db.GetNumPublishedLeaseSets () == 2);
	}

	// A reply-only lookup reply is not answered (DSRM fallback); a
	// published DatabaseStore is answerable with the cached pointer.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		auto replyStored = db.FindLeaseSet (ident);
		assert (replyStored);
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && !receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (!Access::FindAnswerableLeaseSet (db, ident, nowMs));
		assert (db.GetNumPublishedLeaseSets () == 0);

		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		assert (db.FindLeaseSet (ident) == replyStored);
		receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (Access::FindAnswerableLeaseSet (db, ident, nowMs) == replyStored);
		assert (db.GetNumPublishedLeaseSets () == 1);
	}
}

void TestPendingLeaseSetRejectedStores ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	using Clock = std::chrono::steady_clock;
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);
	const auto pendingDeadline = Clock::now () + std::chrono::minutes (10);

	// Invalid signature matching a pending lookup: rejected, no merge or
	// completion; a later valid store completes.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto valid = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		auto invalid = valid;
		invalid.back () ^= 0x80;
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, invalid.data () + 1, invalid.size () - 1));
		assert (!db.FindLeaseSet (ident));
		assert (!db.GetLeaseSetReceipt (ident));
		assert (db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()) == generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, valid.data () + 1, valid.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored && stored->IsValid ());
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && !receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// Unpublished LS2 matching a pending lookup keeps it pending.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto unpublished = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300, LEASESET2_FLAG_UNPUBLISHED_LEASESET);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, unpublished.data () + 1, unpublished.size () - 1));
		assert (!db.FindLeaseSet (ident));
		assert (!db.GetLeaseSetReceipt (ident));
		assert (db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()) == generation);
		auto valid = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, valid.data () + 1, valid.size () - 1));
		assert (db.FindLeaseSet (ident));
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// Wrong store key matching a pending lookup keeps it pending.
	{
		NetDb db;
		auto targetKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		auto sourceKeys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto targetIdent = targetKeys.GetPublic ()->GetIdentHash ();
		auto wrong = BuildLeaseSet2 (sourceKeys, nowSec - 60, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (targetIdent, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				targetIdent, NETDB_STORE_TYPE_STANDARD_LEASESET2, wrong.data () + 1, wrong.size () - 1));
		assert (!db.FindLeaseSet (targetIdent));
		assert (!db.GetLeaseSetReceipt (targetIdent));
		assert (db.GetPendingLeaseSetLookupGeneration (targetIdent, Clock::now ()) == generation);
		auto valid = BuildLeaseSet2 (targetKeys, nowSec - 60, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				targetIdent, NETDB_STORE_TYPE_STANDARD_LEASESET2, valid.data () + 1, valid.size () - 1));
		assert (db.FindLeaseSet (targetIdent));
		assert (!db.GetPendingLeaseSetLookupGeneration (targetIdent, Clock::now ()));
	}
}

void TestPendingLeaseSetDuplicateAndOlder ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	using Clock = std::chrono::steady_clock;
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);
	const auto pendingDeadline = Clock::now () + std::chrono::minutes (10);

	// Older valid matching a pending lookup merges RAR and completes
	// without changing pointer, order metadata or eviction counters.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto original = BuildLeaseSet2 (keys, nowSec - 180, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, original.data () + 1, original.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored);
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && receipt->receivedAsPublished && !receipt->receivedAsReply);
		const auto metadataBefore = db.GetLeaseMetadata (1);
		const auto statusBefore = db.GetLeaseSetCacheStatus ();

		auto older = BuildLeaseSet2 (keys, nowSec - 240, nowSec + 300);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, older.data () + 1, older.size () - 1));
		assert (db.FindLeaseSet (ident) == stored);
		receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (db.GetLeaseMetadata (1) == metadataBefore);
		assert (db.GetLeaseSetCacheStatus ().evictions == statusBefore.evictions);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// Equal duplicate matching a pending lookup also merges RAR and
	// completes with unchanged cached object.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto ls2 = BuildLeaseSet2 (keys, nowSec - 60, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored);
		const auto metadataBefore = db.GetLeaseMetadata (1);
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, ls2.data () + 1, ls2.size () - 1));
		assert (db.FindLeaseSet (ident) == stored);
		auto receipt = db.GetLeaseSetReceipt (ident);
		assert (receipt && receipt->receivedAsPublished && receipt->receivedAsReply);
		assert (db.GetLeaseMetadata (1) == metadataBefore);
		assert (!db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()));
	}

	// Store helper result carries the stored pointer for Installed and
	// the cached pointer for Duplicate/older candidates.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto original = BuildLeaseSet2 (keys, nowSec - 180, nowSec + 300);
		auto installed = Access::StoreLeaseSet2 (db, ident, original.data () + 1, original.size () - 1,
			NETDB_STORE_TYPE_STANDARD_LEASESET2, MakeLeaseSetDatabaseStoreReceipt (false));
		auto stored = db.FindLeaseSet (ident);
		assert (stored && Access::IsInstalled (installed) && Access::ResultLeaseSet (installed) == stored);
		auto duplicate = Access::StoreLeaseSet2 (db, ident, original.data () + 1, original.size () - 1,
			NETDB_STORE_TYPE_STANDARD_LEASESET2, MakeLeaseSetDatabaseStoreReceipt (true));
		assert (Access::IsDuplicate (duplicate) && Access::ResultLeaseSet (duplicate) == stored);
		auto older = BuildLeaseSet2 (keys, nowSec - 240, nowSec + 300);
		auto olderResult = Access::StoreLeaseSet2 (db, ident, older.data () + 1, older.size () - 1,
			NETDB_STORE_TYPE_STANDARD_LEASESET2, MakeLeaseSetDatabaseStoreReceipt (true));
		assert (Access::IsDuplicate (olderResult) && Access::ResultLeaseSet (olderResult) == stored);
		assert (db.FindLeaseSet (ident) == stored);
	}

	// Invalid older candidate matching a pending lookup is Rejected: no
	// merge, no pointer change, pending remains active.
	{
		NetDb db;
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto ident = keys.GetPublic ()->GetIdentHash ();
		auto original = BuildLeaseSet2 (keys, nowSec - 180, nowSec + 300);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, original.data () + 1, original.size () - 1));
		auto stored = db.FindLeaseSet (ident);
		assert (stored);
		auto receiptBefore = db.GetLeaseSetReceipt (ident);
		assert (receiptBefore && receiptBefore->receivedAsPublished && !receiptBefore->receivedAsReply);
		const auto metadataBefore = db.GetLeaseMetadata (1);
		auto invalidOlder = BuildLeaseSet2 (keys, nowSec - 240, nowSec + 300);
		invalidOlder.back () ^= 0x80;
		auto generation = db.BeginPendingLeaseSetLookup (ident, pendingDeadline);
		assert (generation);
		Access::HandleDatabaseStore (db,
			BuildLeaseSetDatabaseStoreMessage (
				ident, NETDB_STORE_TYPE_STANDARD_LEASESET2, invalidOlder.data () + 1, invalidOlder.size () - 1));
		assert (db.FindLeaseSet (ident) == stored);
		auto receiptAfter = db.GetLeaseSetReceipt (ident);
		assert (receiptAfter && *receiptAfter == *receiptBefore);
		assert (db.GetLeaseMetadata (1) == metadataBefore);
		assert (db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()) == generation);
		auto rejected = Access::StoreLeaseSet2 (db, ident, invalidOlder.data () + 1, invalidOlder.size () - 1,
			NETDB_STORE_TYPE_STANDARD_LEASESET2, MakeLeaseSetDatabaseStoreReceipt (true));
		assert (Access::IsRejected (rejected) && !Access::ResultLeaseSet (rejected));
		receiptAfter = db.GetLeaseSetReceipt (ident);
		assert (receiptAfter && *receiptAfter == *receiptBefore);
		assert (db.GetPendingLeaseSetLookupGeneration (ident, Clock::now ()) == generation);
		assert (db.CancelPendingLeaseSetLookup (ident, *generation));
	}
}

void TestRequestDestinationBuildsCompletion ()
{
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto buffer = BuildRouterInfo (keys, now - 60 * 1000, false, "2.13.0");

	NetDb db;
	// Without a request manager the waiter still receives its failure.
	bool failed = false;
	db.RequestDestination (ident,
		[&] (std::shared_ptr<RouterInfo> router)
		{
			assert (!router);
			failed = true;
		});
	assert (failed);

	// A stored current router completes locally, matching Java
	// lookupRouterInfo()'s local check, without starting a request.
	assert (db.AddRouterInfo (ident, buffer.data (), buffer.size ()));
	auto local = db.FindRouter (ident);
	assert (local);
	bool completed = false;
	db.RequestDestination (ident,
		[&] (std::shared_ptr<RouterInfo> router)
		{
			assert (router == local);
			completed = true;
		});
	assert (completed);
}

void TestLookupReplyRoutePolicy ()
{
	IdentHash own, other;
	own.Fill (1);
	other.Fill (2);
	assert (ShouldSendStoreGoAway (false, other, own));
	assert (!ShouldSendStoreGoAway (true, other, own));
	assert (!ShouldSendStoreGoAway (false, own, own));
	assert (ShouldSendLookupGoAway (false) && !ShouldSendLookupGoAway (true));
	IdentHash gateway, zero;
	gateway.Fill (0x11);
	zero.Fill (0);
	i2p::I2NPMessage msg;
	// No direct peer is available. A gateway on a supplied reply
	// tunnel does not need to be the immediate peer.
	assert (!IsDatabaseLookupReplyRouteAllowed (msg, gateway, 0, false));
	assert (IsDatabaseLookupReplyRouteAllowed (msg, gateway, 1, false));
	msg.fromClove = true;
	assert (!IsDatabaseLookupReplyRouteAllowed (msg, gateway, 0, false));
	assert (IsDatabaseLookupReplyRouteAllowed (msg, gateway, 0, true));
	for (const bool floodfill : { false, true })
	{
		msg.fromTunnel = false;
		assert (IsDatabaseLookupReplyRouteAllowed (msg, gateway, 1, floodfill));
		assert (!IsDatabaseLookupReplyRouteAllowed (msg, zero, 1, floodfill));
		msg.fromTunnel = true;
		assert (!IsDatabaseLookupReplyRouteAllowed (msg, gateway, 1, floodfill));
		assert (!IsDatabaseLookupReplyRouteAllowed (msg, gateway, 0, floodfill));
	}
}

void TestCachedRouterInfoLookupGate ()
{
	constexpr uint64_t now = 2'000'000'000'000ULL;
	constexpr uint64_t maxAge = 3'600'000ULL + 120'000ULL;
	constexpr uint64_t future = std::numeric_limits<uint64_t>::max ();
	// Own RouterInfo is always answered regardless of role, requested
	// capability or age.
	for (bool floodfill : { false, true })
	{
		for (bool requestedFloodfill : { false, true })
		{
			assert (ShouldAnswerCachedRouterInfo (floodfill, true, requestedFloodfill, 0, maxAge, now));
			assert (ShouldAnswerCachedRouterInfo (floodfill, true, requestedFloodfill, now - maxAge - 1, maxAge, now));
			assert (ShouldAnswerCachedRouterInfo (floodfill, true, requestedFloodfill, future, maxAge, now));
		}
	}
	// Java 2.14.1 answers any fresh cached RouterInfo regardless of the
	// local role or the requested router's floodfill capability; hidden
	// and unreachable filtering plus route/throttle limits stay outside.
	for (bool floodfill : { false, true })
	{
		for (bool requestedFloodfill : { false, true })
		{
			assert (ShouldAnswerCachedRouterInfo (floodfill, false, requestedFloodfill, now, maxAge, now));
			assert (ShouldAnswerCachedRouterInfo (floodfill, false, requestedFloodfill, now - 1000, maxAge, now));
			assert (ShouldAnswerCachedRouterInfo (floodfill, false, requestedFloodfill, now - maxAge, maxAge, now));
			assert (!ShouldAnswerCachedRouterInfo (floodfill, false, requestedFloodfill, now - maxAge - 1, maxAge, now));
			assert (ShouldAnswerCachedRouterInfo (floodfill, false, requestedFloodfill, future, maxAge, now));
		}
	}
}

const char * LogLevelName (LogLevel level)
{
	switch (level)
	{
	case eLogNone: return "none";
	case eLogCritical: return "critical";
	case eLogError: return "error";
	case eLogWarning: return "warn";
	case eLogInfo: return "info";
	case eLogDebug: return "debug";
	case eNumLogLevels: break;
	}
	return "info";
}

bool LogContains (const std::vector<i2p::log::LogRecord> & records, std::string_view needle)
{
	for (const auto & record : records)
		if (record.text.find (needle) != std::string::npos) return true;
	return false;
}

template <typename Action>
std::vector<i2p::log::LogRecord> CaptureLogs (Action && action)
{
	auto & logger = i2p::log::Logger ();
	const auto previousLevel = logger.GetLogLevel ();
	logger.SetLogLevel ("debug");
	LogPrint (eLogWarning, "lookup-capture-begin");
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	uint64_t cursor = 0;
	for (const auto & record : before)
		if (record.text == "lookup-capture-begin") cursor = record.sequence;
	assert (cursor);
	action ();
	auto records = logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY);
	logger.SetLogLevel (LogLevelName (previousLevel));
	return records;
}

void TestHiddenOwnRouterInfoLookup ()
{
	assert (!i2p::context.IsFloodfill ());
	auto routerKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (routerKeys);
	const auto localHash = i2p::context.GetIdentHash ();
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto nowSec = static_cast<uint32_t> (nowMs / 1000);

	NetDb db;
	auto ownBuffer = BuildRouterInfo (routerKeys, nowMs - 60 * 1000, false, "2.13.0");
	assert (db.AddRouterInfo (localHash, ownBuffer.data (), ownBuffer.size ()));
	auto own = db.FindRouter (localHash);
	assert (own && own->GetIdentHash () == localHash);

	auto otherKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto otherHash = otherKeys.GetPublic ()->GetIdentHash ();
	auto otherBuffer = BuildRouterInfo (otherKeys, nowMs - 60 * 1000, true, "2.13.0");
	assert (db.AddRouterInfo (otherHash, otherBuffer.data (), otherBuffer.size ()));
	assert (db.FindRouter (otherHash));

	// A published LeaseSet keyed by the local hash would be exposed if a
	// hidden own-hash LeaseSet lookup consulted the cache.
	auto ownLeaseSet = BuildLeaseSet2 (routerKeys, nowSec - 60, nowSec + 300);
	assert (db.AddLeaseSet2 (localHash, ownLeaseSet.data () + 1, ownLeaseSet.size () - 1,
		NETDB_STORE_TYPE_STANDARD_LEASESET2));

	IdentHash peer;
	peer.Fill (0x5A);
	auto ownQuery = i2p::CreateRouterInfoDatabaseLookupMsg (localHash.data (), peer.data (), 1, false);
	assert (ownQuery && ownQuery->GetPayloadLength () >= 67);
	auto otherQuery = i2p::CreateRouterInfoDatabaseLookupMsg (otherHash.data (), peer.data (), 1, false);
	assert (otherQuery);

	// Admission accepts only an explicit own-hash lookup for a hidden
	// ordinary router; tunnel origin and other keys stay rejected.
	assert (CanQueueDatabaseLookup (*ownQuery, false, true));
	assert (CanQueueDatabaseLookup (*ownQuery, false, false));
	assert (!CanQueueDatabaseLookup (*otherQuery, false, true));
	assert (!CanQueueDatabaseLookup (*otherQuery, true, true));
	assert (CanQueueDatabaseLookup (*otherQuery, false, false));
	ownQuery->fromTunnel = true;
	assert (!CanQueueDatabaseLookup (*ownQuery, false, true));
	ownQuery->fromTunnel = false;
	auto exploratory = i2p::CreateRouterInfoDatabaseLookupMsg (localHash.data (), peer.data (), 1, true);
	assert (exploratory && !CanQueueDatabaseLookup (*exploratory, false, true));

	auto ownLeaseSetQuery = i2p::CreateRouterInfoDatabaseLookupMsg (localHash.data (), peer.data (), 1, false);
	assert (ownLeaseSetQuery);
	ownLeaseSetQuery->GetPayload ()[64]
		= i2p::DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP | i2p::DATABASE_LOOKUP_DELIVERY_FLAG;
	ownLeaseSetQuery->UpdateChks ();
	assert (CanQueueDatabaseLookup (*ownLeaseSetQuery, false, true));

	auto & logger = i2p::log::Logger ();
	const auto previousLevel = logger.GetLogLevel ();
	logger.SetLogLevel ("debug");
	auto capture = [&] (const std::shared_ptr<const i2p::I2NPMessage> & query)
	{
		LogPrint (eLogWarning, "hidden-lookup-capture-begin");
		const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
		uint64_t cursor = 0;
		for (const auto & record : before)
			if (record.text == "hidden-lookup-capture-begin") cursor = record.sequence;
		assert (cursor);
		NetDbLifecycleTestAccess::HandleDatabaseLookup (db, query);
		return logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY);
	};

	i2p::context.SetHidden (true);
	// Java HandleDatabaseLookupMessageJob answers own-hash lookups even from
	// a hidden non-floodfill router; the existing own-RouterInfo path returns
	// it without charging the lookup throttle.
	const auto ownRecords = capture (ownQuery);
	assert (LogContains (ownRecords, "NetDb: Requested RouterInfo found"));
	assert (NetDbLifecycleTestAccess::LookupThrottleEmpty (db));
	// Other keys stay dropped before any cache lookup or search reply.
	const auto otherRecords = capture (otherQuery);
	assert (!LogContains (otherRecords, "NetDb: Requested RouterInfo found"));
	assert (!LogContains (otherRecords, "NetDb: No additional floodfills found"));
	// A hidden own-hash LeaseSet lookup must not expose a cached LeaseSet or
	// fall through to a closest-floodfill search reply.
	const auto leaseSetRecords = capture (ownLeaseSetQuery);
	assert (!LogContains (leaseSetRecords, "NetDb: Requested LeaseSet found"));
	assert (!LogContains (leaseSetRecords, "NetDb: Requested RouterInfo found"));
	assert (!LogContains (leaseSetRecords, "NetDb: No additional floodfills found"));
	i2p::context.SetHidden (false);
	logger.SetLogLevel (LogLevelName (previousLevel));
}

void TestOrdinaryRouterCachedRouterInfoReply ()
{
	assert (!i2p::context.IsFloodfill ());
	i2p::context.SetHidden (false);
	auto localKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (localKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	NetDb db;
	IdentHash peer;
	peer.Fill (0x61);

	auto freshKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto freshHash = freshKeys.GetPublic ()->GetIdentHash ();
	auto fresh = BuildRouterInfo (freshKeys, nowMs - 10 * 60 * 1000, false, "2.14.0");
	assert (db.AddRouterInfo (freshHash, fresh.data (), fresh.size ()));
	auto freshQuery = i2p::CreateRouterInfoDatabaseLookupMsg (freshHash.data (), peer.data (), 1, false);
	assert (freshQuery);
	auto freshRecords = CaptureLogs (
		[&] { NetDbLifecycleTestAccess::HandleDatabaseLookup (db, std::move (freshQuery)); });
	assert (LogContains (freshRecords, "NetDb: Requested RouterInfo found"));
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 1);

	// Stale non-floodfill entries remain withheld while the expiry bound
	// still applies on an ordinary router.
	auto staleKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto staleHash = staleKeys.GetPublic ()->GetIdentHash ();
	auto stale = BuildRouterInfo (staleKeys, nowMs - 70 * 60 * 1000, false, "2.14.0");
	assert (db.AddRouterInfo (staleHash, stale.data (), stale.size ()));
	auto staleQuery = i2p::CreateRouterInfoDatabaseLookupMsg (staleHash.data (), peer.data (), 2, false);
	assert (staleQuery);
	auto staleRecords = CaptureLogs (
		[&] { NetDbLifecycleTestAccess::HandleDatabaseLookup (db, std::move (staleQuery)); });
	assert (!LogContains (staleRecords, "NetDb: Requested RouterInfo found"));
	assert (LogContains (staleRecords, "NetDb: Requested RouterInfo is too old"));
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 2);
}

void TestExploratoryLookupReplyLimit ()
{
	auto localKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (localKeys);
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	NetDb db;
	std::vector<std::shared_ptr<const RouterInfo>> selection;
	for (uint32_t i = 0; i < 5; ++i)
	{
		auto keys
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		const auto hash = keys.GetPublic ()->GetIdentHash ();
		auto buffer = BuildRouterInfo (keys, nowMs - 60 * 1000, false, "2.14.0");
		assert (db.AddRouterInfo (hash, buffer.data (), buffer.size ()));
		auto stored = db.FindRouter (hash);
		assert (stored);
		selection.emplace_back (stored);
	}
	NetDbLifecycleTestAccess::SetExploratorySelection (db, selection);
	IdentHash target;
	target.Fill (0x70);
	std::unordered_set<IdentHash> excluded;
	// Java HandleDatabaseLookupMessageJob returns at most three peers
	// even when the caller supplies a larger bound.
	auto peers = db.GetExploratoryNonFloodfill (target, NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES, excluded);
	assert (peers.size () == NETDB_LOOKUP_MAX_ROUTERS_RETURNED);
	assert (db.GetExploratoryNonFloodfill (target, 1, excluded).size () == 1);
	assert (db.GetExploratoryNonFloodfill (target, 0, excluded).empty ());
}

void TestDatabaseLookupExclusionAndDerivedReplyBoundaries ()
{
	i2p::context.SetHidden (false);
	auto localKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	i2p::RouterPublicationTestAccess::Initialize (localKeys);
	NetDb db;
	IdentHash searchKey;
	searchKey.Fill (0x51);
	IdentHash peer;
	peer.Fill (0x52);

	// Exactly 512 exclusions is valid and is not reset to zero.
	std::vector<IdentHash> excluded;
	excluded.reserve (i2p::DATABASE_LOOKUP_MAX_NUM_PEERS);
	for (uint32_t i = 0; i < i2p::DATABASE_LOOKUP_MAX_NUM_PEERS; ++i)
	{
		IdentHash hash;
		hash.Fill (0);
		htobe32buf (hash, i + 1);
		excluded.push_back (hash);
	}
	const uint8_t routerInfoDelivery
		= i2p::DATABASE_LOOKUP_DELIVERY_FLAG | i2p::DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP;
	auto maxExclusions = BuildRawDatabaseLookupMessage (
		searchKey, peer, routerInfoDelivery, 1, static_cast<uint16_t> (excluded.size ()), excluded);
	NetDbLifecycleTestAccess::HandleDatabaseLookup (db, maxExclusions);
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 1);

	// 513 exclusions is rejected before the throttle is charged, and a
	// following zero-exclusion request starts fresh.
	IdentHash rejectedPeer;
	rejectedPeer.Fill (0x53);
	auto tooMany
		= BuildRawDatabaseLookupMessage (searchKey, rejectedPeer, routerInfoDelivery, 1, 513, { });
	auto rejectedRecords = CaptureLogs (
		[&] { NetDbLifecycleTestAccess::HandleDatabaseLookup (db, std::move (tooMany)); });
	assert (LogContains (rejectedRecords, "invalid or too large"));
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 1);
	auto afterRejected = BuildRawDatabaseLookupMessage (searchKey, rejectedPeer, routerInfoDelivery, 1, 0, { });
	NetDbLifecycleTestAccess::HandleDatabaseLookup (db, afterRejected);
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 2);

	// Parse-only 0x12: the 32-byte key form is recognized but never
	// answered in cleartext and never charges the lookup budget.
	IdentHash derivedPeer;
	derivedPeer.Fill (0x54);
	std::array<uint8_t, 32> derivedKey { };
	derivedKey.fill (0x77);
	const uint8_t derivedFlags
		= routerInfoDelivery | i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG | i2p::DATABASE_LOOKUP_RATCHET_FLAG;
	auto derived = BuildRawDatabaseLookupMessage (
		searchKey, derivedPeer, derivedFlags, 1, 0, { }, derivedKey.data (), derivedKey.size ());
	auto derivedRecords = CaptureLogs (
		[&] { NetDbLifecycleTestAccess::HandleDatabaseLookup (db, std::move (derived)); });
	assert (LogContains (derivedRecords, "derived-key ratchet reply is not implemented"));
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 2);
	auto truncated = BuildRawDatabaseLookupMessage (
		searchKey, derivedPeer, derivedFlags, 1, 0, { }, derivedKey.data (), derivedKey.size () - 1);
	auto truncatedRecords = CaptureLogs (
		[&] { NetDbLifecycleTestAccess::HandleDatabaseLookup (db, std::move (truncated)); });
	assert (LogContains (truncatedRecords, "reply key block is truncated"));
	assert (NetDbLifecycleTestAccess::LookupThrottleSize (db) == 2);
}

void TestDatabaseLookupReplyKeyParser ()
{
	DatabaseLookupReplyKey parsed;
	std::array<uint8_t, 200> block { };
	for (size_t i = 0; i < block.size (); ++i) block[i] = static_cast<uint8_t> (i);

	// No encryption flags: no block is present, and this is not an error.
	assert (ParseDatabaseLookupReplyKey (nullptr, 0, 0, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::None);

	// 0x02: 32-byte key, count, count*32-byte ElGamal/AES tags.
	block[32] = 1;
	assert (ParseDatabaseLookupReplyKey (block.data (), 33 + 32, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::ElGamalAES);
	assert (!memcmp (parsed.key.data (), block.data (), 32));
	assert (!memcmp (parsed.tag.data (), block.data () + 33, 32));
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33 + 31, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	block[32] = 0;
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	block[32] = i2p::DATABASE_LOOKUP_MAX_NUM_TAGS + 1;
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33 + 32, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));

	// I2NP permits multiple legacy tags. ECIES requires one tag.
	block[32] = 2;
	assert (ParseDatabaseLookupReplyKey (block.data (), 33 + 64, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33 + 16, i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::None);
	block[32] = 1;
	assert (ParseDatabaseLookupReplyKey (block.data (), 33 + 8, i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::ECIESAEAD);
	assert (!memcmp (parsed.tag.data (), block.data () + 33, 8));
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33, i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33 + 7, i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));

	// 0x12: proposal 154 carries only a 32-byte X25519 public key and no
	// tag byte. Java 2.14.1 parses that wire form but has no sender/KDF
	// and would answer in cleartext; the structural block parser accepts
	// it as parse-only while the encryptable parser stays fail-closed.
	const uint8_t derivedKeyFlags = i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG | i2p::DATABASE_LOOKUP_RATCHET_FLAG;
	DatabaseLookupReplyKey derived;
	assert (!ParseDatabaseLookupReplyKeyBlock (nullptr, 32, derivedKeyFlags, derived));
	assert (derived.mode == DatabaseLookupReplyKey::Mode::None);
	assert (!ParseDatabaseLookupReplyKeyBlock (block.data (), 0, derivedKeyFlags, derived));
	assert (!ParseDatabaseLookupReplyKeyBlock (block.data (), 31, derivedKeyFlags, derived));
	assert (derived.mode == DatabaseLookupReplyKey::Mode::None);
	block[32] = 0;
	assert (!ParseDatabaseLookupReplyKey (block.data (), 32, derivedKeyFlags, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::None);
	assert (!CanEncryptDatabaseLookupReply (derivedKeyFlags, parsed));
	// The same matrix with a candidate tag-count byte: 0x12 has no tag
	// count at all, so the byte is trailing data and never a tag list.
	for (uint8_t count : { uint8_t (1), uint8_t (2), i2p::DATABASE_LOOKUP_MAX_NUM_TAGS, uint8_t (0xFF) })
	{
		block[32] = count;
		for (size_t len : { size_t (32), size_t (33), size_t (33 + 8), size_t (33 + 32) })
		{
			assert (ParseDatabaseLookupReplyKeyBlock (block.data (), len, derivedKeyFlags, derived));
			assert (derived.mode == DatabaseLookupReplyKey::Mode::ECIESDerivedKey);
			assert (!memcmp (derived.key.data (), block.data (), 32));
			assert ((derived.tag == std::array<uint8_t, 32> { }));
			assert (!CanEncryptDatabaseLookupReply (derivedKeyFlags, derived));
			assert (!ParseDatabaseLookupReplyKey (block.data (), len, derivedKeyFlags, parsed));
			assert (parsed.mode == DatabaseLookupReplyKey::Mode::None);
			assert (!CanEncryptDatabaseLookupReply (derivedKeyFlags, parsed));
		}
	}

	// A 0x10-only reply must not be parsed as an ElGamal tag block.
	assert (!ParseDatabaseLookupReplyKey (block.data (), 33 + 8, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (parsed.mode == DatabaseLookupReplyKey::Mode::None);

	// A successful parse always yields an encrypting mode, so a lookup
	// that requested an encrypted reply can never fall back to cleartext.
	block[32] = 1;
	assert (ParseDatabaseLookupReplyKey (block.data (), 33 + 32, i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (CanEncryptDatabaseLookupReply (i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (!CanEncryptDatabaseLookupReply (i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (!CanEncryptDatabaseLookupReply (derivedKeyFlags, parsed));
	assert (!CanEncryptDatabaseLookupReply (0, parsed));
	assert (ParseDatabaseLookupReplyKey (block.data (), 33 + 8, i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (CanEncryptDatabaseLookupReply (i2p::DATABASE_LOOKUP_RATCHET_FLAG, parsed));
	assert (!CanEncryptDatabaseLookupReply (i2p::DATABASE_LOOKUP_ENCRYPTION_FLAG, parsed));
	assert (!CanEncryptDatabaseLookupReply (derivedKeyFlags | i2p::DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP, parsed));
	assert (ParseDatabaseLookupReplyKey (nullptr, 0, 0, parsed));
	assert (CanEncryptDatabaseLookupReply (0, parsed));
}
}

int main ()
{
	TestRouterInfoReplacementPreservesValidEntry ();
	TestFloodfillMembershipFollowsEligibility ();
	TestLeaseSet1StoreAndReplacement ();
	TestLeaseSet1StoreKeyBinding ();
	TestLeaseSet2ReplacementAndReplay ();
	TestLeaseSetCrossTypeFreshness ();
	TestLeaseSetCacheCapacity ();
	TestLeaseSetCacheEviction ();
	TestLeaseSet2CacheAdmission ();
	TestLeaseSetReceiptHelpers ();
	TestLeaseSetReceiptStoreAndAnswer ();
	TestLeaseSetReceiptCapPreservation ();
	TestDuplicateMergeKeepsOrder ();
	TestLeaseSetCachePurgeAndOfflineCleanup ();
	TestMetaLeaseSetNetDbAdmission ();
	TestNonFloodfillLeaseSetStore ();
	TestPendingLeaseSetLookupLifecycle ();
	TestPendingLeaseSetExpiryAndRejectedRestore ();
	TestLeaseSetPendingDatabaseStoreReceipts ();
	TestPendingLeaseSetRejectedStores ();
	TestPendingLeaseSetDuplicateAndOlder ();
	TestRequestDestinationBuildsCompletion ();
	TestLookupReplyRoutePolicy ();
	TestCachedRouterInfoLookupGate ();
	TestHiddenOwnRouterInfoLookup ();
	TestOrdinaryRouterCachedRouterInfoReply ();
	TestExploratoryLookupReplyLimit ();
	TestDatabaseLookupExclusionAndDerivedReplyBoundaries ();
	TestDatabaseLookupReplyKeyParser ();
	return 0;
}

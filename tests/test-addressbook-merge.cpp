/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book subscription merge precedence.
 *
 * Offline checks that an automatic subscription merge never replaces a
 * name that already had a destination, that duplicate lines inside one
 * source still follow last-wins, that declined entries are counted,
 * that tombstones still block a merge, that a jump link whose base32
 * label does not decode is never stored, and that the .i2p.alt alias
 * and www. fallback are unaffected. No storage directory, resolver,
 * destination, socket, thread or timer is started; the merge helper is
 * exercised directly.
 */

#include <cassert>
#include <cstdint>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "AddressBook.h"
#include "Base.h"
#include "Identity.h"
#include "Log.h"
#include "Timestamp.h"

namespace
{
class MemoryStorage final : public i2p::client::AddressBookStorage
{
public:
	std::shared_ptr<const i2p::data::IdentityEx> GetAddress (const i2p::data::IdentHash & ident) override
	{
		auto it = identities.find (ident);
		return it == identities.end () ? nullptr : it->second;
	}

	void AddAddress (std::shared_ptr<const i2p::data::IdentityEx> address) override
	{
		if (address) identities[address->GetIdentHash ()] = std::move (address);
	}
	bool StoreIdentity (std::shared_ptr<const i2p::data::IdentityEx> identity) override
	{
		return !refuseIdentity && AddressBookStorage::StoreIdentity (std::move (identity));
	}

	void RemoveAddress (const i2p::data::IdentHash & ident) override { identities.erase (ident); }
	void CleanUpCache () override { }
	bool Init () override { return true; }
	int Load (Addresses &) override { return 0; }
	int LoadLocal (Addresses &) override { return 0; }
	int Save (const Addresses & addresses) override
	{
		saveCount++;
		if (loseReceipt)
		{
			unconfirmed = true;
			return -1;
		}
		if (refuseSave) return -1;
		return static_cast<int> (addresses.size ());
	}
	bool PublicWriteUnconfirmed () const override { return unconfirmed; }
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }
	// Tombstones are held in memory so the merge path can be tested
	// without creating a data directory.
	bool LoadDeletedHosts (std::vector<std::string> & patterns) override
	{
		patterns = deleted;
		return true;
	}
	bool SaveDeletedHosts (const std::vector<std::string> & patterns) override
	{
		if (refuseDeleted) return false;
		deleted = patterns;
		return true;
	}
	bool SaveAddressSources (const std::map<std::string, std::string, std::less<>> & rows) override
	{
		if (refuseOrigins) return false;
		origins = rows;
		return true;
	}
	bool LoadMergeConflicts (std::vector<AddressBookStorage::ConflictRecord> & conflicts) override
	{
		conflicts = conflictRows;
		return true;
	}
	bool SaveMergeConflicts (const std::vector<AddressBookStorage::ConflictRecord> & conflicts) override
	{
		if (refuseConflicts) return false;
		conflictRows = conflicts;
		return true;
	}

	std::map<i2p::data::IdentHash, std::shared_ptr<const i2p::data::IdentityEx>> identities;
	std::vector<std::string> deleted;
	std::map<std::string, std::string, std::less<>> origins;
	bool refuseIdentity = false, refuseSave = false, refuseDeleted = false, refuseOrigins = false;
	bool loseReceipt = false, unconfirmed = false;
	std::vector<AddressBookStorage::ConflictRecord> conflictRows;
	bool refuseConflicts = false;
	int saveCount = 0;
};

i2p::data::PrivateKeys MakeKeys ()
{
	return i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
}

std::string Base64 (const i2p::data::PrivateKeys & keys)
{
	return keys.GetPublic ()->ToBase64 ();
}

i2p::data::IdentHash Hash (const i2p::data::PrivateKeys & keys)
{
	return keys.GetPublic ()->GetIdentHash ();
}

void TestKnownNameKeepsLocalDestination ()
{
	auto local = MakeKeys ();
	auto remote = MakeKeys ();
	const auto localHash = Hash (local);
	const auto remoteHash = Hash (remote);
	assert (!(localHash == remoteHash));

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	// Curated locally through the explicit add path; the original spelling
	// is normalised, the destination is not rewritten.
	book.InsertAddress ("Curated.Example.I2P", Base64 (local));
	assert (book.FindAddress ("curated.example.i2p"));
	assert (book.FindAddress ("curated.example.i2p")->identHash == localHash);
	assert (fake->identities.contains (localHash));
	assert (book.GetMergeConflicts () == 0);

	std::istringstream offersOverwrite ("curated.example.i2p=" + Base64 (remote) + "\n");
	assert (book.LoadHostsFromStream (std::move (offersOverwrite), true, "stats.i2p"));
	// The subscription did not take the name over and did not persist the
	// rejected identity.
	assert (book.FindAddress ("curated.example.i2p")->identHash == localHash);
	assert (!fake->identities.contains (remoteHash));
	assert (book.GetMergeConflicts () == 1);
	{
		const auto conflicts = book.GetConflicts (10);
		assert (conflicts.revision && !conflicts.truncated && conflicts.entries.size () == 1);
		const auto & row = conflicts.entries.front ();
		assert (row.name == "curated.example.i2p");
		assert (row.offered == remoteHash.ToBase32 ());
		assert (row.current == localHash.ToBase32 ());
		assert (row.offeredSource == "stats.i2p");
		assert (row.currentSource.empty ());
	}

	// Repeating the value the book already holds is not a conflict.
	std::istringstream offersSame ("curated.example.i2p=" + Base64 (local) + "\n");
	assert (book.LoadHostsFromStream (std::move (offersSame), true, "stats.i2p"));
	assert (book.FindAddress ("curated.example.i2p")->identHash == localHash);
	assert (book.GetMergeConflicts () == 1);

	// An explicit administrative replace is an operator action and still
	// wins. The now-referenced offered row is pruned.
	assert (
		book.AddAddress ("curated.example.i2p", Base64 (remote), true) == i2p::client::AddressBookMutationResult::Ok);
	assert (book.FindAddress ("curated.example.i2p")->identHash == remoteHash);
	assert (fake->identities.contains (remoteHash));
	assert (!fake->identities.contains (localHash));
	assert (book.GetConflicts (10).entries.empty ());
	assert (fake->conflictRows.empty ());
}

void TestSourceAddsAndRefinesItsOwnNames ()
{
	auto first = MakeKeys ();
	auto second = MakeKeys ();
	const auto firstHash = Hash (first);
	const auto secondHash = Hash (second);

	// No storage: the merge only touches the in-memory map, which is the
	// same precedence decision an update from a subscription makes.
	i2p::client::AddressBook book;
	std::istringstream source ("fresh.i2p=" + Base64 (first) + "\n" + "dupe.i2p=" + Base64 (first) + "\n"
		+ "dupe.i2p=" + Base64 (second) + "\n");
	assert (book.LoadHostsFromStream (std::move (source), true, "stats.i2p"));
	assert (book.FindAddress ("fresh.i2p")->identHash == firstHash);
	// Last line wins inside one source (properties-style), and refining
	// its own
	// entry is not counted as a conflict against a locally known name.
	assert (book.FindAddress ("dupe.i2p")->identHash == secondHash);
	assert (book.GetMergeConflicts () == 0);

	// A later visit of the same source can no longer change those names.
	std::istringstream revisit ("dupe.i2p=" + Base64 (first) + "\n");
	assert (book.LoadHostsFromStream (std::move (revisit), true, "stats.i2p"));
	assert (book.FindAddress ("dupe.i2p")->identHash == secondHash);
	assert (book.GetMergeConflicts () == 1);
}

void TestTombstoneBlocksMerge ()
{
	auto key = MakeKeys ();
	const auto hash = Hash (key);

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	assert (book.BlockAddress ("blocked.i2p") == i2p::client::AddressBookMutationResult::Ok);
	assert (fake->deleted.size () == 1);

	std::istringstream source ("blocked.i2p=" + Base64 (key) + "\n" + "allowed.i2p=" + Base64 (key) + "\n");
	assert (book.LoadHostsFromStream (std::move (source), true, "stats.i2p"));
	// The tombstone still wins; a skipped tombstone is not a conflict.
	assert (!book.FindAddress ("blocked.i2p"));
	assert (book.FindAddress ("allowed.i2p"));
	assert (book.FindAddress ("allowed.i2p")->identHash == hash);
	assert (book.GetMergeConflicts () == 0);
}

void TestAliasAndWwwFallbackUnaffected ()
{
	auto local = MakeKeys ();
	auto remote = MakeKeys ();
	const auto localHash = Hash (local);

	i2p::client::AddressBook book;
	book.InsertAddress ("Portal.Example.I2P", Base64 (local));

	std::istringstream source ("portal.example.i2p=" + Base64 (remote)
		+ "\n"
		  "other.example.i2p="
		+ Base64 (remote) + "\n");
	assert (book.LoadHostsFromStream (std::move (source), true, "stats.i2p"));
	assert (book.GetMergeConflicts () == 1);

	// RFC 9476 .i2p.alt stays a lookup-only alias of the untouched local
	// name.
	auto alt = book.GetAddress ("PORTAL.Example.I2P.ALT");
	assert (alt);
	assert (alt->identHash == localHash);
	// The Java www. fallback still uses the apex entry.
	auto www = book.GetAddress ("www.portal.example.i2p");
	assert (www);
	assert (www->identHash == localHash);
	// A new name from the same source is added normally.
	assert (book.FindAddress ("other.example.i2p"));
}

void TestInvalidJumpLinkIsNeverStored ()
{
	auto keys = MakeKeys ();
	const auto destination = Hash (keys);

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	// A jump-link value that does not decode to a destination must not
	// publish an unusable index row, and must not rewrite the index.
	book.InsertAddress ("broken.i2p", "not-a-base32-hash.b32.i2p");
	assert (!book.FindAddress ("broken.i2p"));
	assert (fake->saveCount == 0);
	assert (fake->identities.empty ());

	// An over-long base32 label is refused for the same reason: the final
	// label of a b32 name is exactly 52 characters.
	book.InsertAddress ("broken.i2p", std::string (200, 'a') + ".b32.i2p");
	assert (!book.FindAddress ("broken.i2p"));
	assert (fake->saveCount == 0);

	// A short label decodes only a prefix of the hash; storing it would
	// publish the remaining bytes from an uninitialised tag.
	for (const char * partial : { "aaaa", "aaaaaaaa", "aaaaaaaaaaaaaaaa" })
	{
		book.InsertAddress ("partial.i2p", std::string (partial) + ".b32.i2p");
		assert (!book.FindAddress ("partial.i2p"));
		assert (fake->saveCount == 0);
	}

	// The b32 suffix must terminate the jump value; trailing text is not a
	// base32 destination and must not be truncated into a stored hit.
	book.InsertAddress ("suffix.i2p", destination.ToBase32 () + ".b32.i2p.evil");
	assert (!book.FindAddress ("suffix.i2p"));
	assert (fake->saveCount == 0);

	// The canonical spelling still works and is persisted once.
	book.InsertAddress ("good.i2p", destination.ToBase32 () + ".b32.i2p");
	const auto stored = book.FindAddress ("good.i2p");
	assert (stored);
	assert (stored->IsIdentHash ());
	assert (stored->identHash == destination);
	assert (fake->saveCount == 1);
	assert (book.RecordExists ("good.i2p", destination.ToBase32 () + ".b32.i2p"));
	assert (!book.RecordExists ("good.i2p", destination.ToBase32 () + ".b32.i2p.evil"));
}

void TestTransactionalFeed ()
{
	auto first = MakeKeys ();
	auto second = MakeKeys ();
	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	const auto add = "first.i2p=" + Base64 (first);
	const auto retract = add + "#!action=delete\n";
	const auto another = "second.i2p=" + Base64 (second) + "\n";
	auto merge = [&book] (const std::string & text)
	{ return book.LoadHostsFromStream (std::istringstream (text), true, "feed.i2p"); };

	assert (!merge (add + "\r\nunfinished.i2p=bad"));
	assert (!merge (add + "\ninvalid=" + Base64 (second)));
	assert (!merge (add + "\r"));
	assert (!merge (add + "\n" + std::string (9000, 'a')));
	assert (!merge (add + "\n#" + std::string (5 * 1024 * 1024, 'x') + "\n"));
	// Use the larger local byte budget to exercise the entry cap itself.
	// Repeated names consume offer slots before the last-wins merge.
	std::string entries;
	for (size_t i = 0; i < 10001; ++i) entries.append (add).push_back ('\n');
	assert (!book.LoadHostsFromStream (std::istringstream (std::move (entries)), false));
	assert (fake->saveCount == 0 && fake->identities.empty () && fake->origins.empty ());
	assert (!book.FindAddress ("first.i2p"));
	std::string atLimit = "#";
	atLimit.resize (5 * 1024 * 1024 - add.size () - 1, 'x');
	atLimit.append ("\n").append (add);
	assert (!merge (atLimit + "\n") && !book.FindAddress ("first.i2p"));
	// A complete invalid line is skipped, including all of its tail.
	assert (merge (atLimit));
	assert (merge (std::string (9000, 'a') + another + add));
	assert (book.FindAddress ("first.i2p") && !book.FindAddress ("second.i2p"));
	assert (fake->origins.at ("first.i2p") == "feed.i2p");
	const auto before = fake->saveCount;
	assert (!merge (retract + "partial.i2p"));
	assert (!merge (another + "first.i2p=" + Base64 (second) + "\ntruncated"));
	assert (book.GetMergeConflicts () == 0 && book.GetConflicts (0).entries.empty ());
	assert (fake->saveCount == before);

	fake->refuseIdentity = true;
	assert (!merge (retract + another));
	book.InsertAddress ("first.i2p", Base64 (second), true);
	assert (fake->saveCount == before && fake->deleted.empty ());
	fake->refuseIdentity = false;
	fake->refuseSave = true;
	assert (!book.InsertAddress ("first.i2p", Base64 (second), true));
	assert (!fake->identities.contains (Hash (second)));
	assert (!merge (retract + another));
	book.InsertAddress ("first.i2p", Hash (second).ToBase32 () + ".b32.i2p", true);
	assert (fake->deleted.empty () && fake->origins.at ("first.i2p") == "feed.i2p");
	assert (book.FindAddress ("first.i2p")->identHash == Hash (first));
	assert (!book.FindAddress ("second.i2p") && fake->identities.contains (Hash (first)));
	fake->refuseSave = false;
	fake->refuseDeleted = true;
	assert (!merge (retract));
	fake->refuseDeleted = false;
	fake->refuseOrigins = true;
	book.InsertAddress ("first.i2p", Base64 (second), true);
	assert (book.FindAddress ("first.i2p")->identHash == Hash (first));
	assert (!merge (retract));
	// Failed grant after publication leaves the added name local.
	assert (merge (another));
	assert (book.FindAddress ("second.i2p") && !fake->origins.contains ("second.i2p"));
	fake->refuseOrigins = false;
	assert (merge ("second.i2p=" + Base64 (second) + "#!action=delete\n"));
	assert (book.FindAddress ("second.i2p"));
	book.InsertAddress ("first.i2p", std::string (520, '!'), true);
	assert (merge (retract));
	assert (!book.FindAddress ("first.i2p") && !fake->identities.contains (Hash (first)));
}

void TestUnconfirmedReplacement ()
{
	using namespace i2p::client;
	auto first = MakeKeys ();
	auto second = MakeKeys ();
	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	AddressBook book (std::move (storage));
	assert (book.LoadHostsFromStream (
		std::istringstream ("prior.i2p=" + Base64 (first) + "\n"), true, "feed.i2p"));
	assert (fake->origins.contains ("prior.i2p"));
	fake->loseReceipt = true;
	assert (book.AddAddressChecked ("prior.i2p", Base64 (second), true) == AddressAddResult::Unavailable);
	// Either generation may be on disk. A replacement must retain both
	// identities and must never restore the old supplier's grant.
	assert (book.FindAddress ("prior.i2p")->identHash == Hash (first));
	assert (fake->origins.empty () && book.Search ("prior", 'f', 0, { }).entries.empty ());
	assert (fake->identities.contains (Hash (first)) && fake->identities.contains (Hash (second)));
	const auto saves = fake->saveCount;
	fake->loseReceipt = false;
	assert (!book.InsertAddress ("prior.i2p", Base64 (second), true));
	assert (book.BlockAddress ("other.i2p") == AddressBookMutationResult::Unavailable);
	assert (book.RemoveAddress ("prior.i2p") == AddressBookMutationResult::Unavailable);
	assert (fake->deleted.empty ());
	assert (!book.LoadHostsFromStream (
		std::istringstream ("prior.i2p=" + Base64 (first) + "#!action=delete\n"), true, "feed.i2p"));
	assert (fake->saveCount == saves && book.FindAddress ("prior.i2p"));
}

void TestFeedPrivacy ()
{
	auto original = MakeKeys ();
	auto other = MakeKeys ();
	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	auto & logger = i2p::log::Logger ();
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	const uint64_t cursor = before.empty () ? 0 : before.back ().sequence;
	const std::string name = "private-name.i2p";
	assert (book.LoadHostsFromStream (std::istringstream (name + "=" + Base64 (original) + "\n"),
		true, "https://operator:SECRET@private-feed.i2p/path"));
	assert (fake->origins.empty ());
	assert (book.LoadHostsFromStream (std::istringstream (name + "=" + Base64 (other) + "\n"),
		true, "private-feed.i2p"));
	assert (book.GetMergeConflicts () == 1);
	book.InsertAddress (name, Base64 (other), true);
	assert (book.FindAddress (name)->identHash == Hash (other));
	assert (book.RemoveAddress (name) == i2p::client::AddressBookMutationResult::Ok);
	for (const auto & record : logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY))
	{
		assert (record.text.find (name) == std::string::npos);
		assert (record.text.find ("private-feed.i2p") == std::string::npos);
		assert (record.text.find ("SECRET") == std::string::npos);
		assert (record.text.find (Hash (other).ToBase32 ()) == std::string::npos);
		assert (record.text.find (Base64 (original)) == std::string::npos);
	}
}

void TestConflictCounterIsPerEntry ()
{
	auto local = MakeKeys ();
	auto remote = MakeKeys ();
	const auto localHash = Hash (local);

	i2p::client::AddressBook book;
	book.InsertAddress ("kept.i2p", Base64 (local));
	assert (book.GetMergeConflicts () == 0);

	// Every differing offer for the known name is counted once, no matter
	// how
	// many log lines the bounded diagnostics print.
	std::string body;
	for (size_t i = 0; i < 32; i++) body += "kept.i2p=" + Base64 (remote) + "\n";
	std::istringstream source (body);
	assert (book.LoadHostsFromStream (std::move (source), true, "stats.i2p"));
	assert (book.GetMergeConflicts () == 32);
	assert (book.FindAddress ("kept.i2p")->identHash == localHash);
	// Duplicate offers keep a single row and the first witness while the
	// cumulative counter still counts every declined entry.
	const auto conflicts = book.GetConflicts (10);
	assert (conflicts.revision && !conflicts.truncated && conflicts.entries.size () == 1);
	assert (conflicts.entries.front ().offered == Hash (remote).ToBase32 ());
	assert (conflicts.entries.front ().offeredSource == "stats.i2p");
}

void TestConflictSourceSanitizedAndDeduplicated ()
{
	auto local = MakeKeys ();
	auto remote = MakeKeys ();
	const auto localHash = Hash (local);
	const auto remoteHash = Hash (remote);

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	assert (
		book.AddAddress ("curated.example.i2p", Base64 (local), false) == i2p::client::AddressBookMutationResult::Ok);
	assert (fake->identities.contains (localHash));

	std::istringstream offers (
		"curated.example.i2p=" + Base64 (remote) + "\n" + "curated.example.i2p=" + Base64 (remote) + "\n");
	assert (
		book.LoadHostsFromStream (std::move (offers), true, "https://user:secret@Feed.Example.I2P:8443/hosts?token=1"));
	assert (book.FindAddress ("curated.example.i2p")->identHash == localHash);
	assert (!fake->identities.contains (remoteHash));
	assert (book.GetMergeConflicts () == 2);
	auto page = book.GetConflicts (10);
	assert (page.revision && !page.truncated && page.entries.size () == 1);
	const auto & row = page.entries.front ();
	assert (row.name == "curated.example.i2p");
	assert (row.offered == remoteHash.ToBase32 ());
	assert (row.current == localHash.ToBase32 ());
	assert (row.offeredSource == "feed.example.i2p");
	assert (row.currentSource.empty ());
	assert (fake->conflictRows.size () == 1);
	assert (fake->conflictRows.front ().source == "feed.example.i2p");
	assert (fake->conflictRows.front ().destination == Base64 (remote));

	// A different source for the same offer is still a duplicate and keeps
	// the first witness.
	assert (book.LoadHostsFromStream (
		std::istringstream ("curated.example.i2p=" + Base64 (remote) + "\n"), true, "other.i2p"));
	assert (book.GetMergeConflicts () == 3);
	page = book.GetConflicts (10);
	assert (page.entries.size () == 1 && page.entries.front ().offeredSource == "feed.example.i2p");

	// An offer matching the current primary is known, not a conflict.
	assert (book.LoadHostsFromStream (
		std::istringstream ("curated.example.i2p=" + Base64 (local) + "\n"), true, "other.i2p"));
	assert (book.GetMergeConflicts () == 3);

	// A sidecar persistence failure never changes the merge result, the
	// binding or the in-memory row.
	auto secondLocal = MakeKeys ();
	auto secondRemote = MakeKeys ();
	assert (book.AddAddress ("second.example.i2p", Base64 (secondLocal), false)
		== i2p::client::AddressBookMutationResult::Ok);
	fake->refuseConflicts = true;
	assert (book.LoadHostsFromStream (
		std::istringstream ("second.example.i2p=" + Base64 (secondRemote) + "\n"), true, "other.i2p"));
	assert (book.FindAddress ("second.example.i2p")->identHash == Hash (secondLocal));
	assert (book.GetMergeConflicts () == 4);
	page = book.GetConflicts (10);
	assert (page.entries.size () == 2);
	assert (fake->conflictRows.size () == 1);
	fake->refuseConflicts = false;
}

std::string SignRecord (const i2p::data::PrivateKeys & signer, const std::string & record)
{
	std::vector<uint8_t> bytes (signer.GetSignatureLen ());
	assert (signer.SignVerified ({ reinterpret_cast<const uint8_t *> (record.data ()), record.size () }, bytes));
	return i2p::data::ByteStreamToBase64 (bytes);
}

void TestAlternativeOfferIsKnown ()
{
	using Result = i2p::client::AddressBookMutationResult;
	auto primary = MakeKeys ();
	auto alternate = MakeKeys ();
	auto third = MakeKeys ();
	const auto primaryHash = Hash (primary);
	const auto alternateHash = Hash (alternate);

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	assert (book.AddAddress ("alt.example.i2p", Base64 (primary), false) == Result::Ok);
	const auto inner = "alt.example.i2p=" + Base64 (alternate) + "#!action=adddest#date="
		+ std::to_string (i2p::util::GetSecondsSinceEpoch ()) + "#olddest=" + Base64 (primary);
	const auto outer = inner + "#oldsig=" + SignRecord (primary, inner);
	assert (
		book.LoadHostsFromStream (std::istringstream (outer + "#sig=" + SignRecord (alternate, outer) + "\n"), true));
	const auto pending = book.GetPendingHostActions (1);
	assert (pending.size () == 1);
	assert (book.ResolveHostAction (pending.front ().id, true) == Result::Ok);
	assert (book.GetDestinations ("alt.example.i2p", 0, 8).size () == 2);
	assert (fake->identities.contains (alternateHash));

	// Offering an inactive alternative is known and is not a conflict.
	assert (book.LoadHostsFromStream (
		std::istringstream ("alt.example.i2p=" + Base64 (alternate) + "\n"), true, "stats.i2p"));
	assert (book.GetMergeConflicts () == 0);
	assert (book.GetConflicts (10).entries.empty ());

	// Offering a different destination still records a conflict with the
	// primary as current.
	assert (
		book.LoadHostsFromStream (std::istringstream ("alt.example.i2p=" + Base64 (third) + "\n"), true, "stats.i2p"));
	assert (book.GetMergeConflicts () == 1);
	const auto page = book.GetConflicts (10);
	assert (page.entries.size () == 1);
	assert (page.entries.front ().current == primaryHash.ToBase32 ());
	assert (page.entries.front ().offered == Hash (third).ToBase32 ());

	// A signed adddest that publishes the offered destination also prunes
	// the now-matched conflict row.
	const auto thirdInner = "alt.example.i2p=" + Base64 (third) + "#!action=adddest#date="
		+ std::to_string (i2p::util::GetSecondsSinceEpoch ()) + "#olddest=" + Base64 (primary);
	const auto thirdOuter = thirdInner + "#oldsig=" + SignRecord (primary, thirdInner);
	assert (book.LoadHostsFromStream (
		std::istringstream (thirdOuter + "#sig=" + SignRecord (third, thirdOuter) + "\n"), true));
	const auto pendingThird = book.GetPendingHostActions (1);
	assert (pendingThird.size () == 1);
	assert (book.ResolveHostAction (pendingThird.front ().id, true) == Result::Ok);
	assert (book.GetDestinations ("alt.example.i2p", 0, 8).size () == 3);
	assert (book.GetConflicts (10).entries.empty ());
}

void TestConflictCapsAndOrder ()
{
	auto local = MakeKeys ();
	std::vector<i2p::data::PrivateKeys> remotes;
	for (size_t i = 0; i < 9; i++) remotes.push_back (MakeKeys ());
	const auto localHash = Hash (local);

	auto storage = std::make_unique<MemoryStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	std::string offers;
	constexpr size_t names = 26;
	for (size_t name = 0; name < names; name++)
	{
		const auto host = "cap" + std::to_string (name) + ".i2p";
		assert (book.AddAddress (host, Base64 (local), false) == i2p::client::AddressBookMutationResult::Ok);
		for (size_t offer = 0; offer < remotes.size (); offer++)
			offers.append (host).append ("=").append (Base64 (remotes[offer])).append ("\n");
	}
	assert (book.LoadHostsFromStream (std::istringstream (offers), true, "stats.i2p"));
	assert (book.GetMergeConflicts () == names * remotes.size ());
	const auto all = book.GetConflicts (0);
	assert (all.revision && !all.truncated);
	assert (all.entries.size () == i2p::client::MAX_MERGE_CONFLICTS);
	std::map<std::string, size_t> counts;
	std::string previousName, previousOffered;
	for (const auto & row : all.entries)
	{
		assert (row.name.size () < 12);
		assert (row.current == localHash.ToBase32 ());
		if (!previousName.empty ())
		{
			assert (previousName < row.name || (previousName == row.name && previousOffered < row.offered));
		}
		previousName = row.name;
		previousOffered = row.offered;
		counts[row.name]++;
	}
	for (const auto & [name, count] : counts)
	{
		assert (count <= i2p::client::MAX_MERGE_CONFLICTS_PER_NAME);
		assert (name != "cap25.i2p");
	}
	assert (counts.size () == 25);
	const auto limited = book.GetConflicts (10);
	assert (limited.revision == all.revision && limited.truncated && limited.entries.size () == 10);
	const auto first = book.GetConflicts (1);
	assert (first.truncated && first.entries.size () == 1);
	assert (first.entries.front ().name == all.entries.front ().name
		&& first.entries.front ().offered == all.entries.front ().offered);
}
} // namespace

int main ()
{
	TestKnownNameKeepsLocalDestination ();
	TestSourceAddsAndRefinesItsOwnNames ();
	TestTombstoneBlocksMerge ();
	TestAliasAndWwwFallbackUnaffected ();
	TestInvalidJumpLinkIsNeverStored ();
	TestTransactionalFeed ();
	TestUnconfirmedReplacement ();
	TestFeedPrivacy ();
	TestConflictCounterIsPerEntry ();
	TestConflictSourceSanitizedAndDeduplicated ();
	TestAlternativeOfferIsKnown ();
	TestConflictCapsAndOrder ();
	return 0;
}

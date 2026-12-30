/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book administration.
 *
 * Offline checks for Java-compatible name validation, bounded
 * add/replace/ remove semantics, shared-identity reference handling,
 * subscription-URL validation and the atomic subscriptions.txt round
 * trip. No socket, resolver, destination, timer or thread is started;
 * the only filesystem use is an isolated temporary data directory.
 */

#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "AddressBook.h"
#include "FS.h"
#include "Identity.h"

namespace i2p::client
{
struct HostsReviewTestAccess
{
	static void Expire (AddressBook & book, const std::string & ticket)
	{
		std::lock_guard lock (book.m_AddressBookMutex);
		book.m_HostsPlans.at (ticket).deadline = std::chrono::steady_clock::now ();
	}
};
}

namespace
{
class FakeStorage final : public i2p::client::AddressBookStorage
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

	void RemoveAddress (const i2p::data::IdentHash & ident) override { identities.erase (ident); }
	void CleanUpCache () override { }
	bool Init () override { return true; }
	int Load (Addresses &) override { return 0; }
	int LoadLocal (Addresses &) override { return 0; }
	int Save (const Addresses & addresses) override
	{
		saveCount++;
		if (refuseSave) return -1;
		return static_cast<int> (addresses.size ());
	}
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }
	bool LoadMergeConflicts (std::vector<AddressBookStorage::ConflictRecord> & conflicts) override
	{
		conflicts = conflictRows;
		return true;
	}
	bool SaveMergeConflicts (const std::vector<AddressBookStorage::ConflictRecord> & conflicts) override
	{
		if (refuseConflictSave) return false;
		conflictRows = conflicts;
		return true;
	}

	std::map<i2p::data::IdentHash, std::shared_ptr<const i2p::data::IdentityEx>> identities;
	std::vector<AddressBookStorage::ConflictRecord> conflictRows;
	int saveCount = 0;
	bool refuseIdentity = false;
	bool refuseSave = false;
	bool StoreIdentity (std::shared_ptr<const i2p::data::IdentityEx> address) override
	{
		return !refuseIdentity && AddressBookStorage::StoreIdentity (std::move (address));
	}
	bool refuseConflictSave = false;
};

std::string Base64 (const i2p::data::PrivateKeys & keys)
{
	return keys.GetPublic ()->ToBase64 ();
}

void TestNameValidation ()
{
	using i2p::client::IsValidHostName;
	assert (IsValidHostName ("site.i2p"));
	assert (IsValidHostName ("sub.example.i2p"));
	assert (IsValidHostName ("host-01.i2p"));
	assert (IsValidHostName ("MiXeD.Example.I2P"));
	assert (!IsValidHostName ("proxy.i2p"));
	assert (!IsValidHostName ("router.i2p"));
	assert (!IsValidHostName ("console.i2p"));
	assert (!IsValidHostName ("x.proxy.i2p"));
	assert (!IsValidHostName ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.b32.i2p"));
	assert (!IsValidHostName (".x.i2p"));
	assert (!IsValidHostName ("-x.i2p"));
	assert (!IsValidHostName ("a..b.i2p"));
	assert (!IsValidHostName ("a.-b.i2p"));
	assert (!IsValidHostName ("a_b.i2p"));
	assert (!IsValidHostName ("caf\303\251.i2p"));
	assert (!IsValidHostName ("x.i2p."));
	assert (!IsValidHostName ("x"));
}

void TestSearchPages ()
{
	auto key = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::client::AddressBook book (std::make_unique<FakeStorage> ());
	for (int i = 0; i < 12; ++i)
		assert (book.AddAddressChecked ("prefix" + std::to_string (i) + ".i2p", Base64 (key), false)
			== i2p::client::AddressAddResult::Ok);
	auto first = book.Search ("PRE", 'u', 0, { });
	assert (first.entries.size () == 10 && first.next == first.entries.back ().first.name);
	auto second = book.Search ("pre", 'u', first.revision, first.next);
	assert (second.entries.size () == 2 && second.next.empty ());
	assert (first.next < second.entries.front ().first.name);
	const auto unknown = book.Search ("pre", 'u', first.revision, "prefix-forged.i2p");
	assert (!unknown.revision && !unknown.stale);
	const auto label = key.GetPublic ()->GetIdentHash ().ToBase32 ();
	auto aliases = book.ReverseLookup (label, 'a', first.revision, { });
	assert (aliases.entries.size () == 10 && aliases.next == first.next);
	auto tail = book.ReverseLookup (label, 'a', aliases.revision, aliases.next);
	assert (tail.entries.size () == 2 && tail.next.empty ());
	assert (tail.entries.front ().first.name > aliases.next);
	assert (book.ReverseLookup (label, 'f', aliases.revision, { }).entries.empty ());
	assert (!book.ReverseLookup (label, 'f', aliases.revision, aliases.next).revision);
	assert (!book.ReverseLookup (label, 'a', aliases.revision, "unknown.i2p").revision);
	assert (!book.ReverseLookup (label + ".b32.i2p", 'a', 0, { }).revision);
	assert (book.RemoveAddress (aliases.next) == i2p::client::AddressBookMutationResult::Ok);
	const auto staleAliases = book.ReverseLookup (label, 'a', aliases.revision, aliases.next);
	assert (!staleAliases.revision && staleAliases.stale && staleAliases.entries.empty ());
	const auto stale = book.Search ("pre", 'u', first.revision, first.next);
	assert (!stale.revision && stale.stale && stale.entries.empty () && stale.next.empty ());
	auto fresh = book.ReverseLookup (label, 'u', 0, { });
	assert (fresh.entries.size () == 10 && fresh.next != aliases.next);
	assert (book.ReverseLookup (label, 'u', fresh.revision, fresh.next).entries.size () == 1);
	// A subscription update interleaved between read requests
	// invalidates the cursor even when its key is still present.
	std::istringstream update ("prefix-feed.i2p=" + Base64 (key) + "\n");
	assert (book.LoadHostsFromStream (std::move (update), true, "source.i2p"));
	assert (book.Search ("pre", 'u', fresh.revision, fresh.next).stale);
	const auto feeds = book.Search ("pre", 'f', 0, { });
	assert (feeds.revision && feeds.entries.size () == 1 && feeds.entries.front ().second);
	assert (feeds.entries.front ().first.name == "prefix-feed.i2p");
	const auto unknowns = book.Search ("pre", 'u', 0, { });
	assert (unknowns.revision == feeds.revision && unknowns.entries.size () == 10);
	for (const auto & row : unknowns.entries) assert (!row.second);
	// Sparse origins can have an empty first scan. Its continuation
	// points to an actual key without the selected origin.
	std::string batch;
	const auto identity = Base64 (key);
	for (int i = 0; i < 256; ++i) batch += "scan" + std::to_string (i) + ".i2p=" + identity + "\n";
	assert (book.LoadHostsFromStream (std::istringstream (batch), true));
	assert (book.LoadHostsFromStream (std::istringstream ("scanz.i2p=" + identity + "\n"), true, "source.i2p"));
	const auto sparse = book.Search ("scan", 'f', 0, { });
	assert (sparse.revision && sparse.entries.empty () && !sparse.next.empty ());
	const auto match = book.Search ("scan", 'f', sparse.revision, sparse.next);
	assert (match.revision == sparse.revision && match.next.empty () && match.entries.size () == 1);
	assert (match.entries.front ().first.name == "scanz.i2p" && match.entries.front ().second);
}

void TestAddReplaceRemove ()
{
	auto keyA = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto keyB = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto hashA = keyA.GetPublic ()->GetIdentHash ();
	const auto hashB = keyB.GetPublic ()->GetIdentHash ();

	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	using Result = i2p::client::AddressBookMutationResult;
	fake->refuseIdentity = true;
	assert (book.AddAddress ("site.i2p", Base64 (keyA), false) == Result::Unavailable);
	assert (!book.FindAddress ("site.i2p") && fake->saveCount == 0);
	fake->refuseIdentity = false;
	assert (book.AddAddress ("site.i2p", Base64 (keyA), false) == Result::Ok);
	assert (fake->saveCount == 1);
	assert (book.FindAddress ("SITE.I2P")->identHash == hashA);
	assert (fake->identities.contains (hashA));
	auto entries = book.GetEntries (10);
	assert (entries.size () == 1 && entries[0].name == "site.i2p");
	assert (!entries[0].blinded);
	auto page = book.Search ("SiT", 'a', 0, { });
	assert (page.revision && page.entries.size () == 1 && page.entries[0].first.name == "site.i2p");
	assert (!page.entries[0].second && page.next.empty ());
	assert (book.Search ("", 'f', page.revision, { }).entries.empty ());
	assert (!book.Search ("", 'a', 0, "site.i2p").revision);

	// Same destination is a no-op; a different destination requires
	// replace.
	assert (book.AddAddress ("site.i2p", Base64 (keyA), false) == Result::Ok);
	assert (book.AddAddress ("site.i2p", Base64 (keyB), false) == Result::Exists);
	fake->refuseIdentity = true;
	assert (book.AddAddress ("site.i2p", Base64 (keyB), true) == Result::Unavailable);
	assert (book.FindAddress ("site.i2p")->identHash == hashA && !fake->identities.contains (hashB));
	fake->refuseIdentity = false;
	assert (fake->saveCount == 1);
	assert (book.AddAddress ("site.i2p", Base64 (keyB), true) == Result::Ok);
	assert (fake->saveCount == 2);
	assert (!book.Search ("", 'a', page.revision, { }).revision);
	assert (book.ReverseLookup (hashA.ToBase32 (), 'a', 0, { }).entries.empty ());
	assert (book.ReverseLookup (hashB.ToBase32 (), 'a', 0, { }).entries.size () == 1);
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyA), true, page.revision)
		== i2p::client::AddressAddResult::Unavailable);
	assert (book.FindAddress ("site.i2p")->identHash == hashB);
	assert (!fake->identities.contains (hashA));
	assert (fake->identities.contains (hashB));

	// A shared identity remains available to the other name.
	assert (book.AddAddress ("other.i2p", Base64 (keyB), false) == Result::Ok);
	assert (fake->saveCount == 3);
	assert (book.RemoveAddress ("site.i2p") == Result::Ok);
	assert (fake->saveCount == 4);
	assert (book.FindAddress ("site.i2p") == nullptr);
	assert (book.FindAddress ("other.i2p")->identHash == hashB);
	assert (fake->identities.contains (hashB));

	assert (book.RemoveAddress ("other.i2p") == Result::Ok);
	assert (fake->saveCount == 5);
	assert (!fake->identities.contains (hashB));
	assert (book.RemoveAddress ("other.i2p") == Result::NotFound);

	// Invalid destinations and names never mutate the book.
	assert (book.AddAddress ("bad.i2p", "not-base64", false) == Result::InvalidDestination);
	assert (book.AddAddress ("proxy.i2p", Base64 (keyA), false) == Result::InvalidName);
	assert (book.GetEntries (10).empty ());
}

void TestDeletedHosts ()
{
	auto key = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto storage = std::make_unique<FakeStorage> ();
	auto book = std::make_unique<i2p::client::AddressBook> (std::move (storage));
	using Result = i2p::client::AddressBookMutationResult;
	assert (book->AddAddress ("site.i2p", Base64 (key), false) == Result::Ok);
	assert (book->RemoveAddress ("site.i2p") == Result::Ok);
	assert (book->GetDeletedHosts (10).size () == 1);
	assert (book->GetDeletedHosts (10)[0] == "site.i2p");

	std::istringstream update ("site.i2p=" + Base64 (key) + "\n");
	assert (book->LoadHostsFromStream (std::move (update), true));
	assert (book->FindAddress ("site.i2p") == nullptr);

	assert (book->UnblockAddress ("site.i2p") == Result::Ok);
	assert (book->GetDeletedHosts (10).empty ());
	std::istringstream updateAgain ("site.i2p=" + Base64 (key) + "\n");
	assert (book->LoadHostsFromStream (std::move (updateAgain), true));
	assert (book->FindAddress ("site.i2p") != nullptr);

	assert (book->BlockAddress ("*.i2p") == Result::Ok);
	assert (book->BlockAddress ("bad pattern") == Result::InvalidName);
	assert (book->GetDeletedHosts (10).size () == 1);
	assert (book->AddAddress ("second.i2p", Base64 (key), false) == Result::Ok);
	// An explicit add clears matching tombstone patterns.
	assert (book->GetDeletedHosts (10).empty ());
}

void TestSubscriptionValidation ()
{
	using i2p::client::IsValidSubscriptionURL;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto b32 = keys.GetPublic ()->GetIdentHash ().ToBase32 ();

	std::string error;
	const char * accepted[] = {
		"http://stats.i2p/hosts",
		"https://sub.home.i2p:8443/hosts?format=hosts",
		"HTTP://STATS.I2P/HOSTS",
	};
	for (const char * url : accepted)
	{
		assert (IsValidSubscriptionURL (url, error));
		assert (error.empty ());
	}
	// A base32 destination host resolves without an address-book entry, so
	// it stays a valid I2P-only source.
	const std::string b32HostSource = "http://" + b32 + ".b32.i2p/hosts";
	assert (IsValidSubscriptionURL (b32HostSource, error));
	assert (error.empty ());

	const char * rejected[] = {
		"",
		"ftp://stats.i2p/hosts",
		"stats.i2p/hosts",
		"http://",
		"http:///hosts",
		"http://user:pass@stats.i2p/hosts",
		"http://stats.i2p:pass@stats.i2p/hosts",
		"http://stats.i2p/hosts#fragment",
		"http://stats.i2p/ho sts",
		"http://stats.i2p/hosts\t",
		"http://stats.i2p/hosts\n",
		// Cleartext hosts are refused: a subscription stays an I2P fetch.
		"http://example.com/hosts",
		"http://127.0.0.1/hosts",
		"http://[::1]/hosts",
		// Port and authority bounds.
		"http://stats.i2p:/hosts",
		"http://stats.i2p:0/hosts",
		"http://stats.i2p:70000/hosts",
		"http://stats.i2p:80x/hosts",
		"http://stats.i2p./hosts",
	};
	for (const char * url : rejected)
	{
		assert (!IsValidSubscriptionURL (url, error));
		assert (!error.empty ());
	}
	assert (!IsValidSubscriptionURL (std::string ("http://stats.i2p/") + std::string (600, 'a'), error));
	assert (!error.empty ());
}

void TestReviewedImport ()
{
	using namespace i2p::client;
	auto keys = []
	{
		return i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	};
	const auto a = keys ();
	const auto b = keys ();
	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	AddressBook book (std::move (storage));
	const auto text = "new.i2p=" + Base64 (a) + "\r\n";
	assert (book.AddAddress ("old.i2p", Base64 (a), false) == AddressBookMutationResult::Ok);
	assert (book.BlockAddress ("blocked.i2p") == AddressBookMutationResult::Ok);
	assert (book.BeginHosts ("", 1).ticket.empty ());
	assert (book.BeginHosts ("one", 0).ticket.empty ());
	assert (book.BeginHosts ("one", 262145).ticket.empty ());
	const auto upload = book.BeginHosts ("one", text.size ()).ticket;
	assert (!upload.empty () && !book.CommitHosts ("one", upload) && !book.ReadExport ("one", upload, 0));
	assert (book.AppendHosts ("two", upload, 0, text.substr (0, 448)).ticket.empty ());
	assert (book.AppendHosts ("one", upload, 0, text.substr (0, 447)).ticket.empty ());
	assert (book.AppendHosts ("one", upload, 0, text.substr (0, 448)).bytes == 448);
	assert (book.AppendHosts ("one", upload, 0, text.substr (0, 448)).ticket.empty ());
	const auto staged = book.AppendHosts ("one", upload, 448, text.substr (448));
	assert (staged.records == 1 && staged.bytes == text.size () && staged.ticket != upload);
	assert (!book.CommitHosts ("one", upload) && book.CancelHosts ("one", staged.ticket));
	const auto late = book.BeginHosts ("one", 448).ticket;
	HostsReviewTestAccess::Expire (book, late);
	assert (book.AppendHosts ("one", late, 0, text.substr (0, 448)).ticket.empty ());
	assert (book.PreviewHosts ("", text).ticket.empty ());
	assert (book.PreviewHosts ("one", std::string (256 * 1024 + 1, 'x')).ticket.empty ());
	assert (book.PreviewHosts ("one", std::string (2049, '\n') + text).ticket.empty ());
	assert (book.PreviewHosts ("one", text + "#!action=delete").ticket.empty ());
	assert (book.PreviewHosts ("one", "old.i2p=" + Base64 (a) + "#!action=delete").ticket.empty ());
	assert (book.PreviewHosts ("one", text + "broken.i2p=malformed").ticket.empty ());
	assert (book.PreviewHosts ("one", text + '\0').ticket.empty ());
	const auto accepted = book.PreviewHosts ("one",
		"# source\n" + text + text + "old.i2p=" + Base64 (b) + "\nblocked.i2p=" + Base64 (b)
			+ "\nNew.i2p=" + Base64 (b));
	assert (accepted.ticket.size () == 32 && accepted.records == 1 && accepted.duplicates == 1);
	assert (accepted.conflicts == 2 && accepted.blocked == 1);
	assert (!book.FindAddress ("new.i2p") && !book.FindAddress ("blocked.i2p"));
	assert (!book.CommitHosts ("two", accepted.ticket) && !book.CancelHosts ("two", accepted.ticket));
	assert (book.CommitHosts ("one", accepted.ticket));
	assert (!book.CommitHosts ("one", accepted.ticket));
	assert (book.FindAddress ("new.i2p")->identHash == b.GetPublic ()->GetIdentHash ());
	assert (book.FindAddress ("old.i2p")->identHash == a.GetPublic ()->GetIdentHash ());
	assert (!book.FindAddress ("blocked.i2p"));
	const auto more = "next.i2p=" + Base64 (a) + "\nlast.i2p=" + Base64 (b);
	const auto stale = book.PreviewHosts ("one", more);
	const auto canceled = book.PreviewHosts ("one", more);
	assert (!stale.ticket.empty () && !canceled.ticket.empty () && book.PreviewHosts ("one", more).ticket.empty ());
	assert (book.CancelHosts ("one", canceled.ticket) && !book.CommitHosts ("one", canceled.ticket));
	assert (book.BlockAddress ("last.i2p") == AddressBookMutationResult::Ok);
	assert (!book.CommitHosts ("one", stale.ticket));
	assert (book.UnblockAddress ("last.i2p") == AddressBookMutationResult::Ok);
	const auto expired = book.PreviewHosts ("one", more);
	HostsReviewTestAccess::Expire (book, expired.ticket);
	assert (!book.CommitHosts ("one", expired.ticket));
	const auto refused = book.PreviewHosts ("one", more);
	fake->refuseSave = true;
	assert (refused.records == 2 && !book.CommitHosts ("one", refused.ticket));
	fake->refuseSave = false;
	assert (!book.CommitHosts ("one", refused.ticket));
	assert (!book.FindAddress ("next.i2p") && !book.FindAddress ("last.i2p"));
}

void TestPublicExport ()
{
	using namespace i2p::client;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	AddressBook book (std::move (storage));
	std::string expected;
	for (int i = 0; i < 9; ++i)
	{
		const auto name = "pick" + std::to_string (i) + ".i2p";
		assert (book.AddAddress (name, Base64 (keys), false) == AddressBookMutationResult::Ok);
		expected += name + "=" + Base64 (keys) + "\n";
	}
	assert (book.AddAddress ("skip.i2p", Base64 (keys), false) == AddressBookMutationResult::Ok);
	assert (book.PreviewExport ("ui", "", 'p', false).ticket.empty ());
	const auto plan = book.PreviewExport ("ui", "PiCk", 'u', false);
	assert (plan.records == 9 && plan.bytes == expected.size () && !plan.missing);
	assert (!book.CommitHosts ("ui", plan.ticket));
	assert (!book.ReadExport ("foreign", plan.ticket, 0) && !book.ReadExport ("ui", plan.ticket, 10));
	const auto first = book.ReadExport ("ui", plan.ticket, 0);
	assert (first && first->size () == 4096 && !book.ReadExport ("ui", plan.ticket, 0));
	assert (book.RemoveAddress ("pick8.i2p") == AddressBookMutationResult::Ok);
	const auto last = book.ReadExport ("ui", plan.ticket, first->size ());
	assert (last && *first + *last == expected);
	assert (!book.ReadExport ("ui", plan.ticket, expected.size ()));
	AddressBook target (std::make_unique<FakeStorage> ());
	const auto imported = target.PreviewHosts ("ui", expected);
	assert (imported.records == 9 && target.CommitHosts ("ui", imported.ticket));
	assert (target.FindAddress ("pick8.i2p") && !target.FindAddress ("skip.i2p"));
	fake->identities.clear ();
	const auto missing = book.PreviewExport ("ui", "pick", 'a', false);
	assert (!missing.records && missing.missing == 8 && !missing.bytes);
	const auto empty = book.ReadExport ("ui", missing.ticket, 0);
	assert (empty && empty->empty () && !book.ReadExport ("ui", missing.ticket, 0));
	const auto canceled = book.PreviewExport ("ui", "", 'f', true);
	assert (!canceled.records && !canceled.missing && book.CancelHosts ("ui", canceled.ticket));
	assert (!book.ReadExport ("ui", canceled.ticket, 0));
}

void TestConflictResolution ()
{
	using namespace i2p::client;
	using Result = AddressBookMutationResult;
	auto keys = []
	{
		return i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	};
	const auto local = keys ();
	const auto remote = keys ();
	const auto wrong = keys ();
	const auto localHash = local.GetPublic ()->GetIdentHash ();
	const auto remoteHash = remote.GetPublic ()->GetIdentHash ();
	const auto remoteLabel = remoteHash.ToBase32 ();

	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	AddressBook book (std::move (storage));

	// A feed-supplied entry has a persisted origin that dismissal must keep.
	assert (book.LoadHostsFromStream (std::istringstream ("feedname.i2p=" + Base64 (local) + "\n"), true, "feed.i2p"));
	assert (book.FindAddress ("feedname.i2p")->identHash == localHash);
	assert (
		book.LoadHostsFromStream (std::istringstream ("feedname.i2p=" + Base64 (remote) + "\n"), true, "other.i2p"));
	auto page = book.GetConflicts (10);
	assert (page.revision && page.entries.size () == 1);
	const auto & row = page.entries.front ();
	assert (row.name == "feedname.i2p" && row.offered == remoteLabel);
	assert (row.current == localHash.ToBase32 ());
	assert (row.offeredSource == "other.i2p" && row.currentSource == "feed.i2p");
	const auto initialRevision = page.revision;

	// Stale, zero and wrong-offer resolutions refuse without mutation.
	assert (book.ResolveConflict ("feedname.i2p", remoteLabel, 0, false) == Result::Unavailable);
	assert (
		book.ResolveConflict ("feedname.i2p", wrong.GetPublic ()->GetIdentHash ().ToBase32 (), initialRevision, false)
		== Result::NotFound);
	assert (book.ResolveConflict ("missing.i2p", remoteLabel, initialRevision, false) == Result::NotFound);
	assert (book.ResolveConflict ("bad name", remoteLabel, initialRevision, false) == Result::InvalidName);

	// A sidecar write failure rolls dismissal back and keeps the binding,
	// tombstone list and origin unchanged.
	fake->refuseConflictSave = true;
	assert (book.ResolveConflict ("feedname.i2p", remoteLabel, initialRevision, false) == Result::Unavailable);
	assert (book.GetMergeConflicts () == 1);
	assert (book.FindAddress ("feedname.i2p")->identHash == localHash);
	assert (book.GetDeletedHosts (10).empty ());
	page = book.GetConflicts (10);
	assert (page.entries.size () == 1);
	fake->refuseConflictSave = false;
	assert (book.ResolveConflict ("feedname.i2p", remoteLabel, page.revision, false) == Result::Ok);
	assert (book.FindAddress ("feedname.i2p")->identHash == localHash);
	assert (book.GetDeletedHosts (10).empty ());
	assert (book.GetConflicts (10).entries.empty ());
	assert (fake->conflictRows.empty ());
	const auto feed = book.Search ("feedname", 'f', 0, { });
	assert (feed.revision && feed.entries.size () == 1);
	assert (book.LoadHostsFromStream (
		std::istringstream ("feedname.i2p=" + Base64 (local) + "#!action=delete\n"), true, "feed.i2p"));
	assert (!book.FindAddress ("feedname.i2p"));

	// Adopt through the shared replace body updates the binding, stores the
	// offered identity and drops the unreferenced old identity.
	const auto adoptLocal = keys ();
	const auto adoptRemote = keys ();
	const auto adoptLocalHash = adoptLocal.GetPublic ()->GetIdentHash ();
	const auto adoptRemoteHash = adoptRemote.GetPublic ()->GetIdentHash ();
	assert (book.AddAddress ("pick.i2p", Base64 (adoptLocal), false) == Result::Ok);
	assert (
		book.LoadHostsFromStream (std::istringstream ("pick.i2p=" + Base64 (adoptRemote) + "\n"), true, "offer.i2p"));
	page = book.GetConflicts (10);
	assert (page.revision && page.entries.size () == 1);
	assert (book.ResolveConflict ("pick.i2p", adoptRemoteHash.ToBase32 (), page.revision, true) == Result::Ok);
	assert (book.FindAddress ("pick.i2p")->identHash == adoptRemoteHash);
	assert (fake->identities.contains (adoptRemoteHash));
	assert (!fake->identities.contains (adoptLocalHash));
	assert (book.GetConflicts (10).entries.empty ());
	assert (book.Search ("pick", 'f', 0, { }).entries.empty ());

	// Adopt succeeds after the binding/index commit even when the sidecar
	// replacement fails.
	const auto sidecarLocal = keys ();
	const auto sidecarRemote = keys ();
	assert (book.AddAddress ("sidecar.i2p", Base64 (sidecarLocal), false) == Result::Ok);
	assert (book.LoadHostsFromStream (
		std::istringstream ("sidecar.i2p=" + Base64 (sidecarRemote) + "\n"), true, "offer.i2p"));
	page = book.GetConflicts (10);
	assert (page.entries.size () == 1);
	fake->refuseConflictSave = true;
	assert (book.ResolveConflict (
				"sidecar.i2p", sidecarRemote.GetPublic ()->GetIdentHash ().ToBase32 (), page.revision, true)
		== Result::Ok);
	assert (book.FindAddress ("sidecar.i2p")->identHash == sidecarRemote.GetPublic ()->GetIdentHash ());
	assert (book.GetConflicts (10).entries.empty ());
	fake->refuseConflictSave = false;

	// An index/storage failure rolls adopt back and leaves the row.
	const auto failureLocal = keys ();
	const auto failureRemote = keys ();
	const auto failureLocalHash = failureLocal.GetPublic ()->GetIdentHash ();
	const auto failureRemoteHash = failureRemote.GetPublic ()->GetIdentHash ();
	assert (book.AddAddress ("fail.i2p", Base64 (failureLocal), false) == Result::Ok);
	assert (
		book.LoadHostsFromStream (std::istringstream ("fail.i2p=" + Base64 (failureRemote) + "\n"), true, "offer.i2p"));
	page = book.GetConflicts (10);
	assert (page.entries.size () == 1);
	fake->refuseSave = true;
	assert (
		book.ResolveConflict ("fail.i2p", failureRemoteHash.ToBase32 (), page.revision, true) == Result::Unavailable);
	fake->refuseSave = false;
	assert (book.FindAddress ("fail.i2p")->identHash == failureLocalHash);
	assert (!fake->identities.contains (failureRemoteHash));
	page = book.GetConflicts (10);
	assert (page.entries.size () == 1 && page.entries.front ().offered == failureRemoteHash.ToBase32 ());
	assert (book.ResolveConflict ("fail.i2p", failureRemoteHash.ToBase32 (), page.revision, true) == Result::Ok);
	assert (book.FindAddress ("fail.i2p")->identHash == failureRemoteHash);

	// Binding mutations prune stale rows and persist the narrowed sidecar.
	const auto pruneLocal = keys ();
	const auto pruneRemote = keys ();
	assert (book.AddAddress ("prune.i2p", Base64 (pruneLocal), false) == Result::Ok);
	assert (
		book.LoadHostsFromStream (std::istringstream ("prune.i2p=" + Base64 (pruneRemote) + "\n"), true, "offer.i2p"));
	assert (book.GetConflicts (10).entries.size () == 1);
	assert (book.RemoveAddress ("prune.i2p") == Result::Ok);
	assert (book.GetConflicts (10).entries.empty ());
	const auto tombstones = book.GetDeletedHosts (10);
	assert (std::find (tombstones.begin (), tombstones.end (), "prune.i2p") != tombstones.end ());

	const auto blockLocal = keys ();
	const auto blockRemote = keys ();
	assert (book.AddAddress ("block.i2p", Base64 (blockLocal), false) == Result::Ok);
	assert (
		book.LoadHostsFromStream (std::istringstream ("block.i2p=" + Base64 (blockRemote) + "\n"), true, "offer.i2p"));
	assert (book.GetConflicts (10).entries.size () == 1);
	assert (book.BlockAddress ("block.i2p") == Result::Ok);
	assert (book.GetConflicts (10).entries.empty ());
	assert (book.UnblockAddress ("block.i2p") == Result::Ok);
	assert (book.GetConflicts (10).entries.empty ());
}

void TestSubscriptionRoundTrip ()
{
	const auto root = std::filesystem::temp_directory_path ()
		/ ("openi2pd-addressbook-subscriptions-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	std::filesystem::create_directories (root);
	// The subscription list lives in the data directory, not in storage.
	i2p::fs::DetectDataDir (root.string (), false);
	const auto file = i2p::fs::DataDirPath ("subscriptions.txt");

	auto storage = std::make_unique<FakeStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	std::string error;

	assert (book.GetSubscriptions (16).empty ());
	assert (book.AddSubscription ("http://stats.i2p/hosts", error));
	assert (error.empty ());
	// Surrounding whitespace is trimmed; the stored value is the clean
	// URL.
	assert (book.AddSubscription ("  https://other.i2p/hosts?format=hosts  ", error));
	assert (error.empty ());

	auto list = book.GetSubscriptions (16);
	assert (list.size () == 2);
	assert (list[0] == "http://stats.i2p/hosts");
	assert (list[1] == "https://other.i2p/hosts?format=hosts");
	assert (book.GetSubscriptions (1).size () == 1);
	assert (book.GetSubscriptions (0).size () == 2); // 0 selects the stored cap

	// Duplicates and invalid sources never reach the list.
	assert (!book.AddSubscription ("http://stats.i2p/hosts", error));
	assert (!error.empty ());
	assert (!book.AddSubscription ("ftp://stats.i2p/hosts", error));
	assert (!book.AddSubscription ("http://user:pass@stats.i2p/hosts", error));
	assert (!book.AddSubscription ("http://stats.i2p/hosts#frag", error));
	assert (book.GetSubscriptions (16).size () == 2);

	std::string contents;
	{
		std::ifstream saved (file);
		assert (saved.is_open ());
		contents.assign (std::istreambuf_iterator<char> (saved), std::istreambuf_iterator<char> ());
	}
	assert (contents.find ("http://stats.i2p/hosts\n") != std::string::npos);
	assert (contents.find ("https://other.i2p/hosts?format=hosts\n") != std::string::npos);
	assert (contents.find ("user:pass") == std::string::npos);
	// The atomic replacement leaves no staging file behind.
	assert (std::filesystem::exists (file));
	size_t staging = 0;
	for (const auto & entry : std::filesystem::directory_iterator (root))
		if (entry.is_regular_file () && entry.path ().filename ().string ().find (".tmp-") != std::string::npos)
			staging++;
	assert (staging == 0);

	// Remove: validation first, then an exact match.
	assert (!book.RemoveSubscription ("ftp://stats.i2p/hosts", error));
	assert (!error.empty ());
	assert (!book.RemoveSubscription ("http://absent.i2p/hosts", error));
	assert (!error.empty ());
	assert (book.RemoveSubscription ("http://stats.i2p/hosts", error));
	assert (error.empty ());
	list = book.GetSubscriptions (16);
	assert (list.size () == 1 && list[0] == "https://other.i2p/hosts?format=hosts");
	assert (book.RemoveSubscription ("https://other.i2p/hosts?format=hosts", error));
	assert (error.empty ());
	assert (book.GetSubscriptions (16).empty ());
	{
		std::ifstream saved (file);
		assert (saved.is_open ());
		std::string line;
		while (std::getline (saved, line)) assert (line.empty () || line[0] == '#');
	}

	// The source list is capped; an entry beyond the cap is rejected
	// instead of silently dropped.
	for (size_t i = 0; i < i2p::client::MAX_SUBSCRIPTION_URLS; i++)
		assert (book.AddSubscription ("http://h" + std::to_string (i) + ".i2p/hosts", error));
	assert (book.GetSubscriptions (0).size () == i2p::client::MAX_SUBSCRIPTION_URLS);
	assert (!book.AddSubscription ("http://extra.i2p/hosts", error));
	assert (!error.empty ());
	assert (book.GetSubscriptions (0).size () == i2p::client::MAX_SUBSCRIPTION_URLS);

	std::error_code ignored;
	std::filesystem::remove_all (root, ignored);
}
}

int main ()
{
	TestNameValidation ();
	TestAddReplaceRemove ();
	TestSearchPages ();
	TestDeletedHosts ();
	TestReviewedImport ();
	TestPublicExport ();
	TestConflictResolution ();
	TestSubscriptionValidation ();
	TestSubscriptionRoundTrip ();
	return 0;
}

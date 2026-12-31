/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book add and feed actions.
 *
 * Offline checks for the administrative add result (Exists without
 * replace), the Java destination-length bounds, the name rules that
 * reject the doubled hyphen and the 52-character base32 lookalike, and
 * the subscription "action=delete" retraction: only the feed that
 * supplied a name may retract it, and a locally curated name is never
 * deleted by a feed. No storage directory, resolver, destination,
 * socket, thread or timer is started.
 */

#include <cassert>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "AddressBook.h"
#include "Base.h"
#include "Timestamp.h"
#include "Identity.h"
#include "Log.h"

namespace
{
class FakeStorage : public i2p::client::AddressBookStorage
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
		return static_cast<int> (addresses.size ());
	}
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }

	// Tombstones and entry origins are held in memory so the merge path
	// can be tested without creating a data directory.
	bool LoadDeletedHosts (std::vector<std::string> & patterns) override
	{
		patterns = deleted;
		return true;
	}
	bool SaveDeletedHosts (const std::vector<std::string> & patterns) override
	{
		deleted = patterns;
		return true;
	}
	bool LoadAddressSources (std::map<std::string, std::string, std::less<>> & loaded) override
	{
		loaded = sources;
		return true;
	}
	bool SaveAddressSources (const std::map<std::string, std::string, std::less<>> & saved) override
	{
		sources = saved;
		return true;
	}
	bool LoadAddressProperties (i2p::client::AddressBookStorage::AddressProperties & loaded) override
	{
		loaded = propertyRows;
		return true;
	}
	bool SaveAddressProperties (const i2p::client::AddressBookStorage::AddressProperties & saved) override
	{
		propertySaveAttempts++;
		if (failPropertySavesRemaining > 0)
		{
			--failPropertySavesRemaining;
			return false;
		}
		propertyRows = saved;
		propertySaveCount++;
		return true;
	}

	std::map<i2p::data::IdentHash, std::shared_ptr<const i2p::data::IdentityEx>> identities;
	std::vector<std::string> deleted;
	std::map<std::string, std::string, std::less<>> sources;
	i2p::client::AddressBookStorage::AddressProperties propertyRows;
	int saveCount = 0;
	int propertySaveCount = 0;
	int propertySaveAttempts = 0;
	int failPropertySavesRemaining = 0;
};

struct PropertyPersistenceProbe
{
	i2p::client::AddressBookStorage::AddressProperties rows;
	int attempts = 0;
	int failuresRemaining = 0;
};

class PropertyRetryStorage final : public FakeStorage
{
public:
	explicit PropertyRetryStorage (std::shared_ptr<PropertyPersistenceProbe> probe)
		: m_Probe (std::move (probe))
	{
	}

	bool LoadAddressProperties (i2p::client::AddressBookStorage::AddressProperties & loaded) override
	{
		loaded = m_Probe->rows;
		return true;
	}

	bool SaveAddressProperties (const i2p::client::AddressBookStorage::AddressProperties & saved) override
	{
		++m_Probe->attempts;
		if (m_Probe->failuresRemaining > 0)
		{
			--m_Probe->failuresRemaining;
			return false;
		}
		m_Probe->rows = saved;
		return true;
	}

private:
	std::shared_ptr<PropertyPersistenceProbe> m_Probe;
};

// Exercises the AddressBookStorage default property callbacks without
// persisting anything: the running model must still keep the properties.
class DefaultCallbacksStorage final : public FakeStorage
{
public:
	bool LoadAddressProperties (i2p::client::AddressBookStorage::AddressProperties & props) override
	{
		return AddressBookStorage::LoadAddressProperties (props);
	}
	bool SaveAddressProperties (const i2p::client::AddressBookStorage::AddressProperties & props) override
	{
		return AddressBookStorage::SaveAddressProperties (props);
	}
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

void TestDestinationLengthBounds ()
{
	using i2p::client::IsValidDestinationLength;
	// Java bounds the base64 string before decoding it: 516..616
	// characters.
	assert (!IsValidDestinationLength (""));
	assert (!IsValidDestinationLength (std::string (515, 'A')));
	assert (IsValidDestinationLength (std::string (516, 'A')));
	assert (IsValidDestinationLength (std::string (615, 'A')));
	assert (IsValidDestinationLength (std::string (616, 'A')));
	assert (!IsValidDestinationLength (std::string (617, 'A')));
	// A real public identity serialises inside the bounds.
	auto keys = MakeKeys ();
	const auto encoded = Base64 (keys);
	assert (encoded.size () >= i2p::client::MIN_DESTINATION_BASE64_LENGTH);
	assert (encoded.size () <= i2p::client::MAX_DESTINATION_BASE64_LENGTH);
	assert (IsValidDestinationLength (encoded));
}

void TestNameRules ()
{
	using i2p::client::IsValidHostName;
	// A label may not contain a doubled hyphen (IDNA "xn--" prefix
	// position).
	assert (!IsValidHostName ("foo--bar.i2p"));
	assert (!IsValidHostName ("xn--a.i2p"));
	assert (IsValidHostName ("foo-bar.i2p"));
	// A final label of exactly 52 characters is the base32-hash lookalike.
	assert (!IsValidHostName (std::string (52, 'a') + ".i2p"));
	assert (IsValidHostName (std::string (51, 'a') + ".i2p"));
	// The rest of the Java rules are unchanged.
	assert (IsValidHostName ("sub.example.i2p"));
	assert (IsValidHostName ("host-01.i2p"));
	assert (!IsValidHostName ("proxy.i2p"));
	assert (!IsValidHostName ("a..b.i2p"));
	assert (!IsValidHostName ("a_-b.i2p"));
}

void TestAddAddressChecked ()
{
	auto keyA = MakeKeys ();
	auto keyB = MakeKeys ();
	const auto hashA = Hash (keyA);
	const auto hashB = Hash (keyB);

	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	using Result = i2p::client::AddressAddResult;
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyA), false) == Result::Ok);
	assert (book.FindAddress ("site.i2p")->identHash == hashA);
	const int saves = fake->saveCount;

	// Without replace an existing destination is kept and nothing is
	// written.
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyB), false) == Result::Exists);
	assert (fake->saveCount == saves);
	assert (book.FindAddress ("site.i2p")->identHash == hashA);
	assert (!fake->identities.contains (hashB));
	assert (fake->identities.contains (hashA));

	// With replace the operator re-points the name and the old identity
	// file is no longer referenced.
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyB), true) == Result::Ok);
	assert (book.FindAddress ("site.i2p")->identHash == hashB);
	assert (fake->identities.contains (hashB));
	assert (!fake->identities.contains (hashA));

	// Repeating the stored destination is a no-op, not Exists, for either
	// mode.
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyB), false) == Result::Ok);
	assert (book.AddAddressChecked ("site.i2p", Base64 (keyB), true) == Result::Ok);
	assert (fake->saveCount == saves + 1);

	// Rejections never mutate the entry.
	assert (book.AddAddressChecked ("proxy.i2p", Base64 (keyA), false) == Result::InvalidName);
	assert (book.AddAddressChecked ("bad--name.i2p", Base64 (keyA), false) == Result::InvalidName);
	assert (book.AddAddressChecked ("site.i2p", std::string (515, 'A'), true) == Result::InvalidDestination);
	assert (book.AddAddressChecked ("site.i2p", std::string (617, 'A'), true) == Result::InvalidDestination);
	assert (book.AddAddressChecked ("site.i2p", "", true) == Result::InvalidDestination);
	assert (book.FindAddress ("site.i2p")->identHash == hashB);
	assert (fake->saveCount == saves + 1);

	// The historical AddAddress contract is preserved for the existing
	// callers.
	using Mutate = i2p::client::AddressBookMutationResult;
	assert (book.AddAddress ("site.i2p", Base64 (keyA), false) == Mutate::Exists);
	assert (book.AddAddress ("site.i2p", Base64 (keyA), true) == Mutate::Ok);
	assert (book.AddAddress ("proxy.i2p", Base64 (keyA), true) == Mutate::InvalidName);
	assert (book.AddAddress ("site.i2p", "not-base64", true) == Mutate::InvalidDestination);
}

void TestFeedRetraction ()
{
	auto feedKey = MakeKeys ();
	auto otherKey = MakeKeys ();
	auto localKey = MakeKeys ();
	const auto feedHash = Hash (feedKey);

	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));

	// A locally curated name and a name supplied by a feed.
	assert (book.AddAddressChecked ("local.i2p", Base64 (localKey), false) == i2p::client::AddressAddResult::Ok);
	std::istringstream first ("fromfeed.i2p=" + Base64 (feedKey) + "\n");
	assert (book.LoadHostsFromStream (std::move (first), true, "stats.i2p"));
	assert (book.FindAddress ("fromfeed.i2p"));
	// Only the feed-supplied name has a recorded origin.
	assert (fake->sources.count ("fromfeed.i2p") == 1);
	assert (fake->sources.at ("fromfeed.i2p") == "stats.i2p");
	assert (!fake->sources.contains ("local.i2p"));

	// A locally added name is never deleted by a feed, even if the feed
	// offers
	// the same destination the operator stored.
	std::istringstream localDelete ("local.i2p=" + Base64 (localKey) + "#!action=delete\n");
	assert (book.LoadHostsFromStream (std::move (localDelete), true, "stats.i2p"));
	assert (book.FindAddress ("local.i2p"));

	// Another feed cannot retract a name it did not supply.
	std::istringstream otherDelete ("fromfeed.i2p=" + Base64 (feedKey) + "#!action=delete\n");
	assert (book.LoadHostsFromStream (std::move (otherDelete), true, "other.i2p"));
	assert (book.FindAddress ("fromfeed.i2p"));

	// A failed action may not become an ordinary add.
	std::istringstream update ("updated.i2p=" + Base64 (feedKey) + "#!action=update,updated=now\n");
	assert (book.LoadHostsFromStream (std::move (update), true, "stats.i2p"));
	assert (!book.FindAddress ("updated.i2p"));

	// Oversized legacy blocks cannot silently become normal entries.
	std::istringstream oversize (
		"oversize.i2p=" + Base64 (feedKey) + "#!action=delete," + std::string (400, 'x') + "\n");
	assert (book.LoadHostsFromStream (std::move (oversize), true, "stats.i2p"));
	assert (!book.FindAddress ("oversize.i2p"));
	assert (book.LoadHostsFromStream (std::istringstream ("shared.i2p=" + Base64 (feedKey) + "\n"), true));

	// The originating feed retracts its own name: the entry is gone and a
	// tombstone keeps another feed from resurrecting it, but the shared
	// identity file stays because shared.i2p still references it.
	std::istringstream retract ("fromfeed.i2p=" + Base64 (feedKey) + "#!action=delete\n");
	assert (book.LoadHostsFromStream (std::move (retract), true, "stats.i2p"));
	assert (!book.FindAddress ("fromfeed.i2p"));
	assert (fake->identities.contains (feedHash));
	assert (fake->sources.count ("fromfeed.i2p") == 0);
	auto deleted = book.GetDeletedHosts (10);
	assert (deleted.size () == 1 && deleted[0] == "fromfeed.i2p");

	// A destination no other name references is deleted together with the
	// retracted name.
	std::istringstream unique ("unique.i2p=" + Base64 (otherKey) + "\n");
	assert (book.LoadHostsFromStream (std::move (unique), true, "stats.i2p"));
	assert (fake->identities.contains (Hash (otherKey)));
	std::istringstream uniqueRetract ("unique.i2p=" + Base64 (otherKey) + "#!action=delete\n");
	assert (book.LoadHostsFromStream (std::move (uniqueRetract), true, "stats.i2p"));
	assert (!book.FindAddress ("unique.i2p"));
	assert (!fake->identities.contains (Hash (otherKey)));

	std::istringstream resurrect ("fromfeed.i2p=" + Base64 (feedKey) + "\n");
	assert (book.LoadHostsFromStream (std::move (resurrect), true, "other.i2p"));
	assert (!book.FindAddress ("fromfeed.i2p"));

	// A destination with the wrong length is rejected without logging it,
	// and the rest of the source is still merged.
	std::istringstream badDestination (
		"short.i2p=" + std::string (515, 'A') + "\n" + "good.i2p=" + Base64 (otherKey) + "\n");
	assert (book.LoadHostsFromStream (std::move (badDestination), true, "stats.i2p"));
	assert (!book.FindAddress ("short.i2p"));
	assert (book.FindAddress ("good.i2p"));
}

std::string SignRecord (const i2p::data::PrivateKeys & keys, const std::string & record)
{
	std::vector<uint8_t> bytes (keys.GetSignatureLen ());
	assert (keys.SignVerified ({ reinterpret_cast<const uint8_t *> (record.data ()), record.size () }, bytes));
	return i2p::data::ByteStreamToBase64 (bytes.data (), bytes.size ());
}

void TestSignedActions ()
{
	using Result = i2p::client::AddressBookMutationResult;
	using Action = i2p::client::HostActionType;
	auto first = MakeKeys (), second = MakeKeys ();
	const auto now = std::to_string (i2p::util::GetSecondsSinceEpoch ());
	auto storage = std::make_unique<FakeStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	auto feed = [&] (const std::string & text)
	{
		assert (book.LoadHostsFromStream (std::istringstream (text + "\n"), true, "source.i2p"));
		return book.GetPendingHostActions (10);
	};
	auto approve = [&] (std::string body, const auto & key, Action expected)
	{
		const auto line = body + "#sig=" + SignRecord (key, body);
		const auto rows = feed (line);
		assert (rows.size () == 1 && rows[0].action == expected && rows[0].id.size () == 32);
		assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
		assert (book.ResolveHostAction (rows[0].id, true) == Result::NotFound);
		assert (feed (line).empty ());
	};
	const auto plain = "one.i2p=" + Base64 (first);
	const auto update = plain + "#!action=update#date=" + now;
	assert (feed (update).empty ());
	assert (feed (update + "#sig=" + SignRecord (second, update)).empty ());
	const auto ancient = plain + "#!action=update#date=1";
	assert (feed (ancient + "#sig=" + SignRecord (first, ancient)).empty ());
	assert (feed (update + "#date=" + now + "#sig=" + SignRecord (first, update)).empty ());
	assert (!book.FindAddress ("one.i2p"));
	approve (update, first, Action::Update);
	assert (book.FindAddress ("one.i2p")->identHash == Hash (first));
	const auto alias = "two.i2p=" + Base64 (first) + "#!action=addname#date=" + now + "#oldname=one.i2p";
	approve (alias, first, Action::AddName);
	const auto rename = "three.i2p=" + Base64 (first) + "#!action=changename#date=" + now + "#oldname=two.i2p";
	approve (rename, first, Action::ChangeName);
	assert (!book.FindAddress ("two.i2p") && book.FindAddress ("three.i2p"));
	const auto child = "sub.one.i2p=" + Base64 (second) + "#!action=addsubdomain#date=" + now
		+ "#olddest=" + Base64 (first) + "#oldname=one.i2p";
	approve (child + "#oldsig=" + SignRecord (first, child), second, Action::AddSubdomain);
	const auto rotate = "one.i2p=" + Base64 (second) + "#!action=changedest#date=" + now + "#olddest=" + Base64 (first);
	const auto forged = rotate + "#oldsig=" + SignRecord (second, rotate);
	assert (feed (forged + "#sig=" + SignRecord (second, forged)).empty ());
	approve (rotate + "#oldsig=" + SignRecord (first, rotate), second, Action::ChangeDestination);
	assert (book.FindAddress ("one.i2p")->identHash == Hash (second));
	const auto remove = "#!action=remove#date=" + now + "#dest=" + Base64 (first) + "#name=three.i2p";
	approve (remove, first, Action::Remove);
	assert (!book.FindAddress ("three.i2p"));
	const auto purge = "#!action=removeall#date=" + now + "#dest=" + Base64 (second);
	approve (purge, second, Action::RemoveAll);
	assert (!book.FindAddress ("one.i2p") && !book.FindAddress ("sub.one.i2p"));
	const auto candidate = "new.i2p=" + Base64 (first) + "#!action=update#date=" + now;
	auto rows = feed (candidate + "#sig=" + SignRecord (first, candidate));
	assert (rows.size () == 1 && !book.FindAddress ("new.i2p"));
	assert (book.AddAddress ("new.i2p", Base64 (second), false) == Result::Ok);
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Exists);
	assert (book.FindAddress ("new.i2p")->identHash == Hash (second));
}

void TestSignedCanonicalizationAndBounds ()
{
	using Result = i2p::client::AddressBookMutationResult;
	using Action = i2p::client::HostActionType;
	auto first = MakeKeys (), second = MakeKeys ();
	const auto nowValue = i2p::util::GetSecondsSinceEpoch ();
	const auto now = std::to_string (nowValue);
	auto storage = std::make_unique<FakeStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	auto feed = [&] (const std::string & line)
	{
		assert (book.LoadHostsFromStream (std::istringstream (line + "\n"), true, "source.i2p"));
		return book.GetPendingHostActions (16);
	};

	// Java canonicalizes the trimmed name to lower case and trims the
	// destination, so mixed-case/whitespace lines verify when signed over
	// that canonical form. Property order is sorted regardless of input.
	const auto updateCanonical = "canon.example.i2p=" + Base64 (first) + "#!action=update#date=" + now;
	const auto updateLine = "  Canon.Example.I2P  =  " + Base64 (first) + "  #!date=" + now
		+ "#action=update#sig=" + SignRecord (first, updateCanonical);
	auto rows = feed (updateLine);
	assert (rows.size () == 1 && rows[0].action == Action::Update && rows[0].name == "canon.example.i2p");
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	assert (book.FindAddress ("CANON.EXAMPLE.I2P")->identHash == Hash (first));

	// Replaying the same canonical action with another spelling/order is
	// rejected by the reviewed-action digest.
	const auto replayLine = "canon.example.i2p=" + Base64 (first) + "#!action=update#date=" + now
		+ "#sig=" + SignRecord (first, updateCanonical);
	assert (feed (replayLine).empty ());

	// Expired actions and unknown/duplicate properties are refused before
	// review.
	const auto expiredCanonical = "expired.i2p=" + Base64 (second) + "#!action=update#date=" + now + "#expires=" + now;
	const auto expiredLine = expiredCanonical + "#sig=" + SignRecord (second, expiredCanonical);
	assert (feed (expiredLine).empty ());
	assert (!book.FindAddress ("expired.i2p"));
	const auto liveCanonical
		= "live-expiry.i2p=" + Base64 (second) + "#!date=" + now + "#expires=" + std::to_string (nowValue + 3600);
	const auto liveLine = liveCanonical + "#sig=" + SignRecord (second, liveCanonical);
	// Java Daemon treats date/expires-only metadata as ordinary properties
	// (action is null), so a signature-valid entry merges directly.
	assert (feed (liveLine).empty ());
	const auto liveAddress = book.FindAddress ("live-expiry.i2p");
	assert (liveAddress && liveAddress->identHash == Hash (second));
	assert (liveAddress->GetProperty ("date") == now
		&& liveAddress->GetProperty ("expires") == std::to_string (nowValue + 3600));
	const auto unknownLine = "unknown.i2p=" + Base64 (second) + "#!action=update#date=" + now + "#extra=1#sig="
		+ SignRecord (second, "unknown.i2p=" + Base64 (second) + "#!action=update#date=" + now + "#extra=1");
	assert (feed (unknownLine).empty ());
	assert (!book.FindAddress ("unknown.i2p"));
	assert (feed ("dupe-prop.i2p=" + Base64 (second) + "#!date=" + now + "#date=" + now).empty ());
	assert (!book.FindAddress ("dupe-prop.i2p"));

	// Alias action with mixed case and unsorted properties.
	const auto aliasCanonical
		= "alias.example.i2p=" + Base64 (first) + "#!action=addname#date=" + now + "#oldname=canon.example.i2p";
	const auto aliasLine = " Alias.Example.I2P = " + Base64 (first) + " #!oldname=canon.example.i2p#date=" + now
		+ "#action=addname#sig=" + SignRecord (first, aliasCanonical);
	rows = feed (aliasLine);
	assert (rows.size () == 1 && rows[0].action == Action::AddName && rows[0].name == "alias.example.i2p");
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	assert (book.FindAddress ("alias.example.i2p")->identHash == Hash (first));

	// Command-only removal with outer whitespace and a property order that
	// differs from the sorted signed form.
	const auto removeCanonical = "#!action=remove#date=" + now + "#dest=" + Base64 (first) + "#name=canon.example.i2p";
	const auto removeLine = "#!  name=canon.example.i2p#dest=" + Base64 (first) + "#date=" + now
		+ "#action=remove#sig=" + SignRecord (first, removeCanonical) + "  ";
	rows = feed (removeLine);
	assert (rows.size () == 1 && rows[0].action == Action::Remove && rows[0].name == "canon.example.i2p");
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	assert (!book.FindAddress ("canon.example.i2p"));
	assert (book.GetDeletedHosts (10).size () == 1);

	// Add-destination with both signatures over their sorted canonical
	// forms and a raw line with another case, order and outer spaces.
	const auto alternate = MakeKeys ();
	const auto alternateDest = Base64 (alternate);
	const auto addInner
		= "alias.example.i2p=" + alternateDest + "#!action=adddest#date=" + now + "#olddest=" + Base64 (first);
	const auto addOuter = addInner + "#oldsig=" + SignRecord (first, addInner);
	const auto addLine = " Alias.Example.I2P = " + alternateDest + " #!oldsig=" + SignRecord (first, addInner)
		+ "#olddest=" + Base64 (first) + "#date=" + now + "#action=adddest#sig=" + SignRecord (alternate, addOuter)
		+ "  ";
	rows = feed (addLine);
	assert (rows.size () == 1 && rows[0].action == Action::AddDestination && rows[0].name == "alias.example.i2p");
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	assert (book.GetDestinations ("alias.example.i2p", 0, 8).size () == 2);

	// A tombstone blocks a signed ordinary date-only entry too; an explicit
	// unblock allows the same canonical entry to merge without review.
	const auto blockedCanonical = "canon.example.i2p=" + Base64 (second) + "#!date=" + now;
	const auto blockedLine = blockedCanonical + "#sig=" + SignRecord (second, blockedCanonical);
	assert (feed (blockedLine).empty ());
	assert (!book.FindAddress ("canon.example.i2p"));
	assert (book.UnblockAddress ("canon.example.i2p") == Result::Ok);
	assert (feed (blockedLine).empty ());
	assert (book.FindAddress ("canon.example.i2p")->identHash == Hash (second));
	assert (book.FindAddress ("canon.example.i2p")->GetProperty ("date") == now);
	assert (book.GetPendingHostActions (16).empty ());
}

void TestOrdinaryPropertiesAndBounds ()
{
	auto keys = MakeKeys ();
	const auto dest = Base64 (keys);
	const auto hash = Hash (keys);
	auto storage = std::make_unique<FakeStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	auto load = [&] (const std::string & line)
	{ return book.LoadHostsFromStream (std::istringstream (line + "\n"), true, "source.i2p"); };

	auto other = MakeKeys ();
	auto signedLine = [&] (const std::string & canonical)
	{ return canonical + "#sig=" + SignRecord (keys, canonical); };
	// Ordinary (#!k=v) entries require the Java canonical signature over
	// name=dest plus sorted properties (sig omitted). Verified properties
	// are retained on the model and remain passive.
	const auto propsCanonical = "props.i2p=" + dest + "#!key=value#note=hello";
	assert (load (signedLine (propsCanonical)));
	auto props = book.FindAddress ("props.i2p");
	assert (props && props->identHash == hash);
	assert (props->GetProperty ("key") == "value" && props->GetProperty ("note") == "hello");
	// Mixed-case/whitespace input verifies over Java's canonical form.
	const auto mixedCanonical = "mixed.props.i2p=" + dest + "#!key=value";
	assert (load ("  Mixed.Props.I2P  =  " + dest + "  #!key=value#sig=" + SignRecord (keys, mixedCanonical)));
	assert (book.FindAddress ("mixed.props.i2p")->GetProperty ("key") == "value");
	// Java's split drops trailing empty property fields.
	assert (load (signedLine ("trailing.i2p=" + dest + "#!key=value") + "#"));
	assert (book.FindAddress ("trailing.i2p")->GetProperty ("key") == "value");

	// Missing, unsigned, wrong-signer and altered signatures are rejected
	// before a binding or conflict is created.
	assert (load ("unsigned.i2p=" + dest + "#!key=value"));
	assert (!book.FindAddress ("unsigned.i2p"));
	assert (load ("altered.i2p=" + dest + "#!key=value#sig="
		+ SignRecord (keys, "altered.i2p=" + dest + "#!key=other")));
	assert (!book.FindAddress ("altered.i2p"));
	assert (load ("wrongsigner.i2p=" + dest + "#!key=value#sig="
		+ SignRecord (other, "wrongsigner.i2p=" + dest + "#!key=value")));
	assert (!book.FindAddress ("wrongsigner.i2p"));
	assert (book.GetPendingHostActions (16).empty ());

	// Malformed, empty or duplicate properties reject the complete line;
	// they never degrade into a plain name=dest merge.
	assert (load ("malformed1.i2p=" + dest + "#!broken"));
	assert (!book.FindAddress ("malformed1.i2p"));
	assert (load ("malformed2.i2p=" + dest + "#!=value"));
	assert (!book.FindAddress ("malformed2.i2p"));
	assert (load ("malformed3.i2p=" + dest + "#!key="));
	assert (!book.FindAddress ("malformed3.i2p"));
	assert (load ("malformed4.i2p=" + dest + "#!key=1##other=2"));
	assert (!book.FindAddress ("malformed4.i2p"));
	assert (load ("malformed5.i2p=" + dest + "#!   "));
	assert (!book.FindAddress ("malformed5.i2p"));
	assert (load ("malformed6.i2p=" + dest + "#!"));
	assert (!book.FindAddress ("malformed6.i2p"));
	assert (load ("dupe.i2p=" + dest + "#!k=1#k=2"));
	assert (!book.FindAddress ("dupe.i2p"));

	// Signed-action metadata stays on the explicit review path and is
	// never merged automatically.
	const auto now = std::to_string (i2p::util::GetSecondsSinceEpoch ());
	assert (load ("reserved.i2p=" + dest + "#!action=update#date=" + now));
	assert (!book.FindAddress ("reserved.i2p"));
	assert (book.GetPendingHostActions (16).empty ());
	const auto reviewBody = "review-only.i2p=" + dest + "#!date=" + now;
	assert (load (reviewBody + "#sig=" + SignRecord (keys, reviewBody)));
	auto reviewed = book.FindAddress ("review-only.i2p");
	assert (reviewed && reviewed->GetProperty ("date") == now);
	assert (book.GetPendingHostActions (16).empty ());
	// Timing metadata alone and beside ordinary properties follows Java's
	// ordinary-entry path (action is null), so both merge when signed.
	const auto datedBody = "dated.i2p=" + dest + "#!date=" + now + "#key=value";
	assert (load (datedBody + "#sig=" + SignRecord (keys, datedBody)));
	assert (book.FindAddress ("dated.i2p")->GetProperty ("key") == "value");

	// Java HostTxtParser has no whole-property-text 4096 limit; Java
	// Blockfile serialization limits each value to 4096 UTF-8 bytes and each
	// key to 255 UTF-8 bytes. Native keeps its separate 8 KiB line bound.
	const auto value1800 = std::string (1800, 'v');
	const auto multiProps = "a=" + value1800 + "#b=" + value1800 + "#c=" + value1800;
	assert (multiProps.size () > 4096);
	assert (load (signedLine ("multiprops.i2p=" + dest + "#!" + multiProps)));
	assert (book.FindAddress ("multiprops.i2p")->GetProperty ("c") == value1800);
	const auto maxValue = std::string (4096, 'x');
	assert (load (signedLine ("value4096.i2p=" + dest + "#!v=" + maxValue)));
	assert (book.FindAddress ("value4096.i2p")->GetProperty ("v") == maxValue);
	const auto tooLargeValue = std::string (4097, 'x');
	assert (load (signedLine ("value4097.i2p=" + dest + "#!v=" + tooLargeValue)));
	assert (!book.FindAddress ("value4097.i2p"));
	const auto maxKey = std::string (255, 'k');
	assert (load (signedLine ("key255.i2p=" + dest + "#!" + maxKey + "=v")));
	assert (book.FindAddress ("key255.i2p")->GetProperty (maxKey) == "v");
	const auto tooLargeKey = std::string (256, 'k');
	assert (load (signedLine ("key256.i2p=" + dest + "#!" + tooLargeKey + "=v")));
	assert (!book.FindAddress ("key256.i2p"));

	// Hostname bound: 67 characters accepted, 68 rejected.
	const std::string name67 = std::string (63, 'a') + ".i2p";
	const std::string name68 = std::string (64, 'a') + ".i2p";
	assert (name67.size () == 67 && name68.size () == 68);
	assert (load (name67 + "=" + dest));
	assert (book.FindAddress (name67));
	assert (load (name68 + "=" + dest));
	assert (!book.FindAddress (name68));

	// Destination bounds: 515 and 617 are refused; 516 and 616 are covered
	// by IsValidDestinationLength in the existing bounds test.
	assert (load ("dest515.i2p=" + std::string (515, 'A')));
	assert (!book.FindAddress ("dest515.i2p"));
	assert (load ("dest617.i2p=" + std::string (617, 'A')));
	assert (!book.FindAddress ("dest617.i2p"));

	// Tombstones still win over a signed ordinary property-bearing entry.
	assert (book.BlockAddress ("props-blocked.i2p") == i2p::client::AddressBookMutationResult::Ok);
	assert (load (signedLine ("props-blocked.i2p=" + dest + "#!key=value")));
	assert (!book.FindAddress ("props-blocked.i2p"));

	// Hosts.txt startup/fallback imports use the same requirement: signed
	// property entries import with metadata, unsigned ones are rejected.
	std::istringstream localSigned (
		signedLine ("localprops.i2p=" + dest + "#!key=local") + "\n");
	assert (book.LoadHostsFromStream (std::move (localSigned), false));
	assert (book.FindAddress ("localprops.i2p")->GetProperty ("key") == "local");
	std::istringstream localUnsigned ("localunsigned.i2p=" + dest + "#!key=local\n");
	assert (book.LoadHostsFromStream (std::move (localUnsigned), false));
	assert (!book.FindAddress ("localunsigned.i2p"));
}

void TestOrdinaryPropertyStorageAndDedup ()
{
	using Result = i2p::client::AddressBookMutationResult;
	auto keyA = MakeKeys (), keyB = MakeKeys (), keyC = MakeKeys (), curated = MakeKeys ();
	const auto destA = Base64 (keyA), destB = Base64 (keyB), destC = Base64 (keyC);
	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	auto feed = [&] (const std::string & text)
	{ return book.LoadHostsFromStream (std::istringstream (text + "\n"), true, "source.i2p"); };
	auto signedLine = [&] (const i2p::data::PrivateKeys & key, const std::string & canonical)
	{ return canonical + "#sig=" + SignRecord (key, canonical); };

	const auto bodyA = "alpha.i2p=" + destA + "#!kind=site#label=hello";
	assert (feed (signedLine (keyA, bodyA)));
	auto alpha = book.FindAddress ("ALPHA.I2P");
	assert (alpha && alpha->identHash == Hash (keyA));
	assert (alpha->GetProperty ("kind") == "site" && alpha->GetProperty ("label") == "hello");
	assert (alpha->GetProperty ("sig") == SignRecord (keyA, bodyA));
	assert (book.GetAddress ("alpha.i2p")->GetProperty ("kind") == "site");
	assert (book.GetTunnelAddress ("alpha.i2p")->GetProperty ("label") == "hello");
	assert (fake->propertyRows.size () == 1);
	const auto alphaKey = std::make_pair (std::string ("alpha.i2p"), Hash (keyA));
	assert (fake->propertyRows.contains (alphaKey));
	assert (fake->propertyRows.at (alphaKey).size () == 3
		&& fake->propertyRows.at (alphaKey).at ("kind") == "site");

	// Repeating the same binding is a deduplicated no-op; the first signed
	// properties stay attached and no second storage row is written.
	const int propertySaves = fake->propertySaveCount;
	assert (feed (signedLine (keyA, bodyA)));
	assert (fake->propertySaveCount == propertySaves);
	assert (fake->propertyRows.size () == 1);
	const auto dupFirst = "dup.i2p=" + destA + "#!k=one";
	const auto dupSecond = "dup.i2p=" + destA + "#!k=two";
	assert (feed (signedLine (keyA, dupFirst) + "\n" + signedLine (keyA, dupSecond)));
	assert (book.FindAddress ("dup.i2p")->GetProperty ("k") == "one");
	const auto dupKey = std::make_pair (std::string ("dup.i2p"), Hash (keyA));
	assert (fake->propertyRows.size () == 2 && fake->propertyRows.contains (dupKey)
		&& fake->propertyRows.at (dupKey).size () == 2);

	// A duplicate name with a different destination still follows
	// last-wins inside one batch, replacing both binding and properties
	// while pruning the old hash-keyed row.
	const auto swapOld = "swap.i2p=" + destA + "#!k=old";
	const auto swapNew = "swap.i2p=" + destB + "#!k=new";
	assert (feed (signedLine (keyA, swapOld) + "\n" + signedLine (keyB, swapNew)));
	auto swapped = book.FindAddress ("swap.i2p");
	assert (swapped && swapped->identHash == Hash (keyB) && swapped->GetProperty ("k") == "new");
	assert (!fake->propertyRows.contains (std::make_pair (std::string ("swap.i2p"), Hash (keyA))));
	const auto swapKey = std::make_pair (std::string ("swap.i2p"), Hash (keyB));
	assert (fake->propertyRows.contains (swapKey) && fake->propertyRows.at (swapKey).at ("k") == "new");

	// An explicit local replace re-points the name and drops old properties;
	// the same destination remains an idempotent no-op preserving them.
	assert (book.AddAddressChecked ("alpha.i2p", destA, false) == i2p::client::AddressAddResult::Ok);
	assert (book.FindAddress ("alpha.i2p")->GetProperty ("kind") == "site");
	assert (book.AddAddressChecked ("alpha.i2p", destC, true) == i2p::client::AddressAddResult::Ok);
	assert (book.FindAddress ("alpha.i2p")->properties.empty ());
	assert (!fake->propertyRows.contains (alphaKey));
	assert (!fake->propertyRows.contains (std::make_pair (std::string ("alpha.i2p"), Hash (keyC))));

	// A signed ordinary offer that conflicts with a curated name is still
	// a conflict, never attaching its properties to the curated binding; an
	// unsigned or altered offer is rejected before conflict accounting.
	assert (book.AddAddressChecked ("kept.i2p", Base64 (curated), false) == i2p::client::AddressAddResult::Ok);
	const auto conflictBody = "kept.i2p=" + destA + "#!k=v";
	const auto conflictsBefore = book.GetMergeConflicts ();
	assert (feed (conflictBody));
	assert (book.GetMergeConflicts () == conflictsBefore);
	assert (book.GetConflicts (10).entries.empty ());
	assert (feed (signedLine (keyA, conflictBody)));
	assert (book.GetMergeConflicts () == conflictsBefore + 1);
	assert (book.FindAddress ("kept.i2p")->identHash == Hash (curated));
	assert (book.FindAddress ("kept.i2p")->properties.empty ());
	assert (!fake->propertyRows.contains (std::make_pair (std::string ("kept.i2p"), Hash (curated))));

	// Removing the binding drops its stored properties as well.
	assert (book.RemoveAddress ("dup.i2p") == Result::Ok);
	assert (!fake->propertyRows.contains (dupKey));
}

void TestOrdinaryPropertyCanonicalEdges ()
{
	auto keys = MakeKeys ();
	const auto dest = Base64 (keys);
	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	auto load = [&] (const std::string & line)
	{ return book.LoadHostsFromStream (std::istringstream (line + "\n"), true, "source.i2p"); };

	// Unordered input verifies over Java's sorted preimage and preserves all
	// properties.
	const auto unorderedCanonical = "unordered.i2p=" + dest + "#!alpha=one#zeta=two";
	assert (load ("unordered.i2p=" + dest + "#!zeta=two#alpha=one#sig="
		+ SignRecord (keys, unorderedCanonical)));
	auto unordered = book.FindAddress ("unordered.i2p");
	assert (unordered && unordered->GetProperty ("alpha") == "one"
		&& unordered->GetProperty ("zeta") == "two");

	// Java String.compareTo orders UTF-16 code units: U+10000 (surrogate
	// D800 DC00) precedes U+E000, opposite to UTF-8 byte order.
	const std::string top = "\xF0\x90\x80\x80";
	const std::string privateUse = "\xEE\x80\x80";
	assert (i2p::client::JavaStringLess { } (top, privateUse));
	assert (!i2p::client::JavaStringLess { } (privateUse, top));
	const auto unicodeCanonical
		= "unicode.i2p=" + dest + "#!a=1#" + top + "=top#" + privateUse + "=private";
	const auto unicodeRaw
		= "unicode.i2p=" + dest + "#!" + privateUse + "=private#" + top + "=top#a=1";
	assert (load (unicodeRaw + "#sig=" + SignRecord (keys, unicodeCanonical)));
	auto unicode = book.FindAddress ("unicode.i2p");
	assert (unicode && unicode->GetProperty ("a") == "1"
		&& unicode->GetProperty (top) == "top" && unicode->GetProperty (privateUse) == "private");
	const auto wrongOrderBody
		= "unicode-wrong.i2p=" + dest + "#!a=1#" + privateUse + "=private#" + top + "=top";
	assert (load (wrongOrderBody + "#sig=" + SignRecord (keys, wrongOrderBody)));
	assert (!book.FindAddress ("unicode-wrong.i2p"));

	// Leading/trailing spaces inside keys and values survive Java's whole
	// property-text trim; validation must not re-trim a reserialized line.
	const std::string spaceKey = " b";
	const auto spaceCanonical = "edgespaces.i2p=" + dest + "#!" + spaceKey + "=2#a=1#zz=tail ";
	const auto spaceRaw = "edgespaces.i2p=" + dest + "#!a=1#" + spaceKey + "=2#zz=tail ";
	assert (load (spaceRaw + "#sig=" + SignRecord (keys, spaceCanonical)));
	auto edges = book.FindAddress ("edgespaces.i2p");
	assert (edges && edges->GetProperty (spaceKey) == "2"
		&& edges->GetProperty ("a") == "1" && edges->GetProperty ("zz") == "tail ");
	assert (fake->propertyRows.contains (std::make_pair (std::string ("edgespaces.i2p"), Hash (keys))));
	assert (fake->propertyRows.at (std::make_pair (std::string ("edgespaces.i2p"), Hash (keys)))
			.at (spaceKey) == "2");

	// Java trims only the whole property text edges; an internal key/space
	// in the middle is ordinary data. Outer raw leading spaces are removed
	// while a value's trailing spaces before #sig remain significant.
	const auto outerCanonical = "trimouter.i2p=" + dest + "#!key=value  ";
	const auto outerRaw = "trimouter.i2p=" + dest + "#!  key=value  #sig="
		+ SignRecord (keys, outerCanonical);
	assert (load (outerRaw));
	assert (book.FindAddress ("trimouter.i2p")->GetProperty ("key") == "value  ");
}

void TestPropertyPersistenceRetryAndDefaults ()
{
	auto keys = MakeKeys ();
	const auto dest = Base64 (keys);
	auto signedLine = [&] (const i2p::data::PrivateKeys & key, const std::string & canonical)
	{ return canonical + "#sig=" + SignRecord (key, canonical); };

	// Default storage callbacks keep the running model without failing and
	// without claiming persistence.
	{
		auto storage = std::make_unique<DefaultCallbacksStorage> ();
		auto * raw = storage.get ();
		i2p::client::AddressBook book (std::move (storage));
		const auto body = "defaultcb.i2p=" + dest + "#!k=v";
		assert (book.LoadHostsFromStream (
			std::istringstream (signedLine (keys, body) + "\n"), true, "source.i2p"));
		assert (book.FindAddress ("defaultcb.i2p")->GetProperty ("k") == "v");
		assert (raw->propertyRows.empty () && raw->propertySaveAttempts == 0);
	}

	// A transient property-save failure is retried at Stop; the persisted
	// map is updated only after a successful write.
	{
		auto probe = std::make_shared<PropertyPersistenceProbe> ();
		probe->failuresRemaining = 1;
		i2p::client::AddressBook book (std::make_unique<PropertyRetryStorage> (probe));
		const auto body = "retry.i2p=" + dest + "#!k=v";
		assert (book.LoadHostsFromStream (
			std::istringstream (signedLine (keys, body) + "\n"), true, "source.i2p"));
		assert (book.FindAddress ("retry.i2p")->GetProperty ("k") == "v");
		assert (probe->rows.empty () && probe->attempts == 1);
		book.Stop ();
		assert (probe->attempts == 2);
		const auto key = std::make_pair (std::string ("retry.i2p"), Hash (keys));
		assert (probe->rows.contains (key) && probe->rows.at (key).at ("k") == "v");
	}

	// If the retry at Stop also fails, the previous complete sidecar is kept
	// and the shutdown records an explicit failure instead of silently
	// dropping the properties.
	{
		auto probe = std::make_shared<PropertyPersistenceProbe> ();
		probe->failuresRemaining = 2;
		auto & logger = i2p::log::Logger ();
		const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
		const uint64_t cursor = before.empty () ? 0 : before.back ().sequence;
		i2p::client::AddressBook book (std::make_unique<PropertyRetryStorage> (probe));
		const auto body = "retryfail.i2p=" + dest + "#!k=v";
		assert (book.LoadHostsFromStream (
			std::istringstream (signedLine (keys, body) + "\n"), true, "source.i2p"));
		assert (probe->rows.empty () && probe->attempts == 1);
		book.Stop ();
		assert (probe->attempts == 2 && probe->rows.empty ());
		bool logged = false;
		for (const auto & record : logger.GetRecent (cursor, i2p::log::LOG_RECENT_CAPACITY))
			if (record.text.find ("Entry properties remain unpersisted at shutdown") != std::string::npos)
				logged = true;
		assert (logged);
	}
}

void TestRetractionOutsideFeed ()
{
	auto key = MakeKeys ();
	auto storage = std::make_unique<FakeStorage> ();
	auto book = std::make_unique<i2p::client::AddressBook> (std::move (storage));

	// A startup hosts.txt load is not a feed merge, so a retraction
	// request can never be honoured there. The line is skipped instead of
	// being merged as a new destination; every other line of the same file
	// is still applied.
	std::istringstream startup ("plain.i2p=" + Base64 (key) + "#!action=delete\n" + "kept.i2p=" + Base64 (key) + "\n");
	assert (book->LoadHostsFromStream (std::move (startup), false));
	assert (!book->FindAddress ("plain.i2p"));
	assert (book->FindAddress ("kept.i2p"));
}

void TestChangeDestinationClearsAlternatives ()
{
	using Result = i2p::client::AddressBookMutationResult;
	using Action = i2p::client::HostActionType;
	auto first = MakeKeys (), second = MakeKeys (), third = MakeKeys ();
	const auto now = std::to_string (i2p::util::GetSecondsSinceEpoch ());
	auto storage = std::make_unique<FakeStorage> ();
	i2p::client::AddressBook book (std::move (storage));
	assert (book.AddAddressChecked ("rotate-multi.i2p", Base64 (first), false) == i2p::client::AddressAddResult::Ok);
	auto feed = [&] (const std::string & text)
	{
		assert (book.LoadHostsFromStream (std::istringstream (text + "\n"), true, "source.i2p"));
		return book.GetPendingHostActions (10);
	};
	const auto addInner
		= "rotate-multi.i2p=" + Base64 (second) + "#!action=adddest#date=" + now + "#olddest=" + Base64 (first);
	const auto addOuter = addInner + "#oldsig=" + SignRecord (first, addInner);
	auto rows = feed (addOuter + "#sig=" + SignRecord (second, addOuter));
	assert (rows.size () == 1 && rows[0].action == Action::AddDestination);
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	assert (book.GetDestinations ("rotate-multi.i2p", 0, 8).size () == 2);

	const auto rotateInner
		= "rotate-multi.i2p=" + Base64 (third) + "#!action=changedest#date=" + now + "#olddest=" + Base64 (first);
	const auto rotateOuter = rotateInner + "#oldsig=" + SignRecord (first, rotateInner);
	rows = feed (rotateOuter + "#sig=" + SignRecord (third, rotateOuter));
	assert (rows.size () == 1 && rows[0].action == Action::ChangeDestination);
	assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
	const auto destinations = book.GetDestinations ("rotate-multi.i2p", 0, 8);
	assert (destinations.size () == 1 && destinations[0].destination == Hash (third).ToBase32 ());
}

void TestDestinationTrailingJunkRejected ()
{
	using Result = i2p::client::AddressAddResult;
	auto key = MakeKeys ();
	const auto canonical = Base64 (key);
	const auto publicIdentity = key.GetPublic ();
	std::vector<uint8_t> raw (publicIdentity->GetFullLen ());
	assert (publicIdentity->ToBuffer (raw.data (), raw.size ()) == raw.size ());
	raw.push_back (0);
	raw.push_back (0);
	raw.push_back (0);
	const auto encoded = i2p::data::ByteStreamToBase64 (raw.data (), raw.size ());
	assert (encoded.size () > canonical.size ());
	assert (encoded.size () <= i2p::client::MAX_DESTINATION_BASE64_LENGTH);

	auto storage = std::make_unique<FakeStorage> ();
	auto * fake = storage.get ();
	i2p::client::AddressBook book (std::move (storage));
	// A valid identity prefix followed by extra decoded bytes is not a
	// canonical base64 destination in any resolution or mutation path.
	assert (!book.GetAddress (encoded));
	assert (book.AddAddressChecked ("junk.i2p", encoded, false) == Result::InvalidDestination);
	assert (!book.FindAddress ("junk.i2p"));
	std::istringstream feed ("feedjunk.i2p=" + encoded + "\n");
	assert (book.LoadHostsFromStream (std::move (feed), true, "source.i2p"));
	assert (!book.FindAddress ("feedjunk.i2p"));
	book.InsertAddress ("jumpjunk.i2p", encoded);
	assert (!book.FindAddress ("jumpjunk.i2p"));
	assert (fake->identities.empty ());
}
} // namespace

int main ()
{
	TestDestinationLengthBounds ();
	TestNameRules ();
	TestAddAddressChecked ();
	TestSignedActions ();
	TestSignedCanonicalizationAndBounds ();
	TestOrdinaryPropertiesAndBounds ();
	TestOrdinaryPropertyStorageAndDedup ();
	TestOrdinaryPropertyCanonicalEdges ();
	TestPropertyPersistenceRetryAndDefaults ();
	TestFeedRetraction ();
	TestRetractionOutsideFeed ();
	TestChangeDestinationClearsAlternatives ();
	TestDestinationTrailingJunkRejected ();
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book IDN/Punycode handling.
 *
 * Offline checks for bounded RFC 3492 label encoding and decoding,
 * rejection of malformed, overlong, control and bidi-dangerous labels,
 * canonical xn-- storage and lookup, reserved name rules and merge
 * conflicts. No storage directory, resolver, destination, socket,
 * thread or timer is started.
 */

#include <cassert>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "AddressBook.h"
#include "Identity.h"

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

	void RemoveAddress (const i2p::data::IdentHash & ident) override { identities.erase (ident); }
	void CleanUpCache () override { }
	bool Init () override { return true; }
	int Load (Addresses &) override { return 0; }
	int LoadLocal (Addresses &) override { return 0; }
	int Save (const Addresses & addresses) override
	{
		saved = addresses;
		++saveCount;
		return static_cast<int> (addresses.size ());
	}
	void SaveEtag (const i2p::data::IdentHash &, const std::string &, const std::string &) override { }
	bool GetEtag (const i2p::data::IdentHash &, std::string &, std::string &) override { return false; }
	void ResetEtags () override { }

	std::map<i2p::data::IdentHash, std::shared_ptr<const i2p::data::IdentityEx>> identities;
	Addresses saved;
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

void TestPunycodeHelpers ()
{
	using i2p::client::idn::DecodeLabel;
	using i2p::client::idn::EncodeLabel;
	using i2p::client::idn::IsValidLabel;

	std::string ascii, utf8;
	assert (EncodeLabel ("b\303\274cher", ascii) && ascii == "xn--bcher-kva");
	assert (DecodeLabel (ascii, utf8) && utf8 == "b\303\274cher");
	assert (EncodeLabel ("caf\303\251", ascii) && ascii == "xn--caf-dma");
	assert (DecodeLabel ("xn--caf-dma", utf8) && utf8 == "caf\303\251");
	assert (EncodeLabel ("\342\230\203", ascii) && ascii == "xn--n3h");
	assert (DecodeLabel ("xn--n3h", utf8) && utf8 == "\342\230\203");
	assert (EncodeLabel ("BCHER", ascii) && ascii == "bcher");
	assert (DecodeLabel ("bcher", utf8) && utf8 == "bcher");
	assert (EncodeLabel ("XN--BCHER-KVA", ascii) && ascii == "xn--bcher-kva");

	const std::string arabic = "\331\205\330\255\331\205\330\257";
	assert (EncodeLabel (arabic, ascii) && ascii.starts_with ("xn--"));
	assert (DecodeLabel (ascii, utf8) && utf8 == arabic);

	assert (IsValidLabel ("xn--bcher-kva"));
	assert (IsValidLabel ("xn--caf-dma"));
	assert (IsValidLabel ("xn--n3h"));
	// A syntactically well-formed all-letter payload is a real RFC 3492
	// label ("site" decodes to U+5C95 U+5C97), not an ASCII pass-through.
	assert (IsValidLabel ("xn--site"));
	assert (DecodeLabel ("xn--site", utf8) && !utf8.empty () && utf8[0] != 's');
	assert (!IsValidLabel ("xn--"));
	assert (!IsValidLabel ("xn--a")); // decodes to C1 control U+0080
	assert (!IsValidLabel ("xn--bcher_kva"));
	assert (!IsValidLabel ("foo--bar"));
	assert (!IsValidLabel ("-abc"));
	assert (!IsValidLabel ("abc-"));
	assert (!IsValidLabel (std::string (64, 'a')));
	assert (IsValidLabel (std::string (63, 'a')));

	// Malformed, overlong, control, bidi and mixed-direction labels are
	// rejected before any storage or lookup path can see them.
	assert (!EncodeLabel ("", ascii));
	assert (!EncodeLabel ("\001", ascii));
	assert (!EncodeLabel ("\303\251\001", ascii));
	assert (!EncodeLabel ("\342\200\256", ascii)); // right-to-left override
	assert (!EncodeLabel ("\330\247"
						  "a",
		ascii)); // Arabic alef + Latin
	assert (!EncodeLabel ("\303", ascii)); // truncated UTF-8
	assert (!EncodeLabel ("\300\257", ascii)); // overlong UTF-8
	assert (!EncodeLabel ("\355\240\200", ascii)); // surrogate
	assert (!EncodeLabel ("\357\267\220", ascii)); // noncharacter U+FDD0
	assert (!EncodeLabel (std::string (64, 'a'), ascii));
}

void TestHostNormalization ()
{
	using namespace i2p::client;
	std::string ascii;
	assert (IDNToASCIIHostName ("B\303\274cher.I2P", ascii) && ascii == "xn--bcher-kva.i2p");
	assert (IDNToASCIIHostName ("XN--BCHER-KVA.I2P", ascii) && ascii == "xn--bcher-kva.i2p");
	assert (IDNToASCIIHostName ("xn--caf-dma.i2p", ascii) && ascii == "xn--caf-dma.i2p");
	assert (!IDNToASCIIHostName ("b\303\274cher..i2p", ascii));
	assert (!IDNToASCIIHostName ("foo--bar.i2p", ascii));

	assert (IDNToUnicodeHostName ("xn--bcher-kva.i2p") == "b\303\274cher.i2p");
	assert (IDNToUnicodeHostName ("www.xn--caf-dma.i2p") == "www.caf\303\251.i2p");
	assert (IDNToUnicodeHostName ("xn--a.i2p") == "xn--a.i2p");

	assert (NormalizeHostName ("XN--BCHER-KVA.I2P") == "xn--bcher-kva.i2p");
	assert (IsValidHostName ("xn--bcher-kva.i2p"));
	assert (IsValidHostName ("sub.xn--caf-dma.i2p"));
	assert (IsValidHostName ("XN--BCHER-KVA.I2P"));
	assert (IsValidHostName ("xn--site.i2p"));
	assert (!IsValidHostName ("foo--bar.i2p"));
	assert (!IsValidHostName ("xn--a.i2p"));
	assert (!IsValidHostName ("xn--bcher_kva.i2p"));
	assert (!IsValidHostName ("caf\303\251.i2p"));
	assert (!IsValidHostName ("xn--bcher-kva.proxy.i2p"));
	assert (!IsValidHostName ("b32.i2p"));
	assert (!IsValidHostName ("xn--bcher-kva.b32.i2p"));
	assert (!IsValidHostName ("xn--bcher-kva.b33.i2p"));
	assert (!IsValidHostName (std::string (52, 'a') + ".i2p"));
}

void TestCanonicalStorageAndConflicts ()
{
	using namespace i2p::client;
	auto keyA = MakeKeys ();
	auto keyB = MakeKeys ();
	const auto hashA = keyA.GetPublic ()->GetIdentHash ();
	const auto hashB = keyB.GetPublic ()->GetIdentHash ();
	assert (!(hashA == hashB));

	auto storage = std::make_unique<MemoryStorage> ();
	auto * fake = storage.get ();
	AddressBook book (std::move (storage));
	assert (book.AddAddress ("XN--BCHER-KVA.I2P", Base64 (keyA), false) == AddressBookMutationResult::Ok);
	assert (fake->saveCount == 1);
	assert (fake->saved.size () == 1 && fake->saved.contains ("xn--bcher-kva.i2p"));
	const auto entries = book.GetEntries (10);
	assert (entries.size () == 1 && entries[0].name == "xn--bcher-kva.i2p");

	for (const char * spelling : { "xn--bcher-kva.i2p", "XN--BCHER-KVA.I2P", "Xn--BcHeR-kVa.I2P" })
	{
		auto found = book.FindAddress (spelling);
		assert (found && found->IsIdentHash () && found->identHash == hashA);
	}
	assert (book.AddAddress ("xn--bcher-kva.i2p", Base64 (keyA), false) == AddressBookMutationResult::Ok);
	assert (fake->saveCount == 1);
	const int saves = fake->saveCount;
	assert (book.AddAddressChecked ("XN--BCHER-KVA.I2P", Base64 (keyB), false) == AddressAddResult::Exists);
	assert (fake->saveCount == saves);
	assert (book.AddAddressChecked ("XN--BCHER-KVA.I2P", Base64 (keyB), true) == AddressAddResult::Ok);
	assert (book.FindAddress ("xn--bcher-kva.i2p")->identHash == hashB);

	AddressBook mergeBook;
	std::istringstream first ("xn--bcher-kva.i2p=" + Base64 (keyA) + "\n");
	assert (mergeBook.LoadHostsFromStream (std::move (first), true, "feed.i2p"));
	std::istringstream conflict ("XN--BCHER-KVA.I2P=" + Base64 (keyB) + "\n");
	assert (mergeBook.LoadHostsFromStream (std::move (conflict), true, "feed.i2p"));
	assert (mergeBook.FindAddress ("xn--bcher-kva.i2p")->identHash == hashA);
	assert (mergeBook.GetMergeConflicts () == 1);

	std::istringstream accepted ("XN--CAF-DMA.I2P=" + Base64 (keyA)
		+ "\n"
		  "xn--a.i2p="
		+ Base64 (keyB) + "\n");
	assert (mergeBook.LoadHostsFromStream (std::move (accepted), true, "feed.i2p"));
	assert (mergeBook.FindAddress ("xn--caf-dma.i2p")->identHash == hashA);
	assert (!mergeBook.FindAddress ("xn--a.i2p"));
}
} // namespace

int main ()
{
	TestPunycodeHelpers ();
	TestHostNormalization ();
	TestCanonicalStorageAndConflicts ();
	return 0;
}

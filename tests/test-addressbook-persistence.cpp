/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test address-book persistence.
 *
 * Offline checks that every address-book artifact (the identity file,
 * the address index, the hosts.txt dump, the subscription ETag file,
 * deleted.txt and the entry-origin sidecar) is replaced atomically: no
 * staging file is left behind, a symlink pre-placed at the target path
 * is never followed or truncated, the files keep private permissions
 * and an empty index is not materialised. The only filesystem use is an
 * isolated temporary data directory; no destination, resolver, socket,
 * thread, timer or network is started.
 */

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "AddressBook.h"
#include "Base.h"
#include "Timestamp.h"
#include "Config.h"
#include "FS.h"
#include "HTTP.h"
#include "Identity.h"
#include "PersistentStorage.h"

namespace fs = std::filesystem;

namespace
{
std::string ReadFile (const fs::path & path)
{
	std::ifstream f (path, std::ios::binary);
	assert (f.is_open ());
	return std::string (std::istreambuf_iterator<char> (f), std::istreambuf_iterator<char> ());
}

void WriteFile (const fs::path & path, const std::string & contents)
{
	std::ofstream f (path, std::ios::binary | std::ios::trunc);
	assert (f.is_open ());
	f.write (contents.data (), static_cast<std::streamsize> (contents.size ()));
	f.close ();
	assert (f);
}

#ifndef _WIN32
constexpr const char * VICTIM_CONTENT = "keep-this-file-intact\n";

// A symlink is only meaningful where the test platform allows creating
// one
// unprivileged; the rest of the checks run everywhere.
void PlaceSymlink (const fs::path & victim, const fs::path & link)
{
	std::error_code error;
	// The path may already hold a regular file from an earlier block.
	fs::remove (link, error);
	error.clear ();
	fs::create_symlink (victim, link, error);
	assert (!error);
}
#endif

i2p::data::PrivateKeys MakeKeys ()
{
	return i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
}

std::string Base64 (const i2p::data::PrivateKeys & keys)
{
	return keys.GetPublic ()->ToBase64 ();
}

void InitialiseConfig (const fs::path & root, const fs::path & hostsFile)
{
	i2p::config::Init ();
	const auto configPath = root / "i2pd.conf";
	{
		std::ofstream file (configPath, std::ios::trunc);
		assert (file);
		// persist.addressbook and addressbook.enabled keep their compiled
		// defaults (enabled); only the hosts.txt dump path is set here.
		file << "addressbook.hostsfile = " << hostsFile.string () << "\n";
		file.close ();
		assert (file);
	}
	i2p::config::ParseConfig (configPath.string ());
	i2p::config::Finalize ();
	bool persist = false;
	assert (i2p::config::GetOption ("persist.addressbook", persist) && persist);
	bool enabled = false;
	assert (i2p::config::GetOption ("addressbook.enabled", enabled) && enabled);
}

// No atomic replacement leaves a ".tmp-*" staging file behind.
size_t CountStagingFiles (const fs::path & directory)
{
	std::error_code error;
	size_t staging = 0;
	for (const auto & entry : fs::directory_iterator (directory, error))
	{
		const auto name = entry.path ().filename ().string ();
		if (name.find (".tmp-") != std::string::npos) staging++;
	}
	return staging;
}
} // namespace

int main ()
{
	const auto root = fs::temp_directory_path ()
		/ ("openi2pd-addressbook-persistence-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	fs::create_directories (root);
	i2p::fs::DetectDataDir (root.string (), false);

	const auto hostsDump = root / "hosts-dump.txt";
	InitialiseConfig (root, hostsDump);

	const auto keys = MakeKeys ();
	const auto feedKeys = MakeKeys ();
	const auto conflictKeys = MakeKeys ();
	const std::string destination = Base64 (keys);
	const std::string b32 = keys.GetPublic ()->GetIdentHash ().ToBase32 ();

	// The filesystem backend derives these paths from the data directory.
	const auto storageRoot = root / "addressbook";
	const auto indexPath = storageRoot / "addresses.csv";
	const auto deletedPath = storageRoot / "deleted.txt";
	const auto sourcesPath = storageRoot / "entry-sources.txt";
	const auto conflictsPath = storageRoot / "merge-conflicts.txt";
	const auto etagsPath = storageRoot / "etags";
	const auto identityPath = storageRoot / ("b" + std::string (1, b32[0])) / (b32 + ".b32");

	// An empty index is not materialised: a clean shutdown must not turn
	// an absent index into an authoritative empty one.
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (fs::exists (storageRoot));
		assert (!fs::exists (indexPath));
		book.Stop ();
		assert (!fs::exists (indexPath));
		assert (CountStagingFiles (storageRoot) == 0);
	}

	// The index is replaced atomically and a symlink placed at its path is
	// neither read through nor truncated.
	{
#ifndef _WIN32
		// A plausible index that must never be imported through the symlink.
		const auto victim = root / "victim-index.txt";
		const std::string victimIndex = "evil.i2p," + std::string (52, 'A') + "\n";
		WriteFile (victim, victimIndex);
		PlaceSymlink (victim, indexPath);
#endif
		i2p::client::AddressBook book;
		book.Start ();
#ifndef _WIN32
		assert (!book.FindAddress ("evil.i2p"));
#endif
		assert (book.AddAddressChecked ("site.i2p", destination, false) == i2p::client::AddressAddResult::Ok);
		assert (!fs::is_symlink (indexPath));
		const auto contents = ReadFile (indexPath);
		assert (contents == "site.i2p," + b32 + "\n");
		assert (CountStagingFiles (storageRoot) == 0);
#ifndef _WIN32
		// The pre-placed symlink was replaced, not written through.
		assert (ReadFile (victim) == victimIndex);
		const auto permissions = fs::symlink_status (indexPath).permissions ();
		assert ((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
		book.Stop ();
		assert (!fs::is_symlink (indexPath));
#ifndef _WIN32
		assert (ReadFile (victim) == victimIndex);
#endif
	}

	// The identity file, the hosts.txt dump, deleted.txt, the ETag file
	// and the entry-origin sidecar are replaced atomically as well.
	{
		i2p::client::AddressBook book;
		book.Start ();
		const auto etagPath = etagsPath / (b32 + ".txt");
#ifndef _WIN32
		const auto victim = root / "victim-artifacts.txt";
		WriteFile (victim, VICTIM_CONTENT);
		PlaceSymlink (victim, identityPath);
		PlaceSymlink (victim, hostsDump);
		PlaceSymlink (victim, deletedPath);
		PlaceSymlink (victim, etagPath);
		PlaceSymlink (victim, sourcesPath);
		PlaceSymlink (victim, conflictsPath);
#endif
		assert (book.AddAddressChecked ("artifact.i2p", destination, false) == i2p::client::AddressAddResult::Ok);
		assert (!fs::is_symlink (identityPath));
		const auto identity = ReadFile (identityPath);
		assert (identity.size () == keys.GetPublic ()->GetFullLen ());
		assert (!fs::is_symlink (hostsDump));
		// The dump is a full hosts.txt view: both stored names share one
		// identity.
		const auto dump = ReadFile (hostsDump);
		assert (dump.find ("artifact.i2p=" + destination + "\n") != std::string::npos);
		assert (dump.find ("site.i2p=" + destination + "\n") != std::string::npos);

		assert (book.BlockAddress ("blocked.i2p") == i2p::client::AddressBookMutationResult::Ok);
		assert (!fs::is_symlink (deletedPath));
		const auto deleted = ReadFile (deletedPath);
		assert (deleted.find ("blocked.i2p\n") != std::string::npos);
		assert (deleted.find ("site.i2p") == std::string::npos);

		book.DownloadComplete (true, keys.GetPublic ()->GetIdentHash (), "\"etag-1\"", "last-modified-1");
		assert (!fs::is_symlink (etagPath));
		assert (ReadFile (etagPath) == "\"etag-1\"\nlast-modified-1\n");
		// The ETag round trip is unchanged.
		std::string etag, lastModified;
		assert (book.GetEtag (keys.GetPublic ()->GetIdentHash (), etag, lastModified));
		assert (etag == "\"etag-1\"" && lastModified == "last-modified-1");

		// A feed merge records the entry origin in the sidecar.
		std::istringstream update ("fromfeed.i2p=" + Base64 (feedKeys) + "\n");
		assert (book.LoadHostsFromStream (std::move (update), true, "stats.i2p"));
		assert (!fs::is_symlink (sourcesPath));
		const auto sources = ReadFile (sourcesPath);
		assert (sources.find ("fromfeed.i2p\tstats.i2p\n") != std::string::npos);
		assert (sources.find ("artifact.i2p") == std::string::npos);
		assert (!fs::is_symlink (hostsDump));
		assert (ReadFile (hostsDump).find ("fromfeed.i2p=" + Base64 (feedKeys) + "\n") != std::string::npos);

		// A conflicting subscription offer stores only sanitized source host
		// metadata and atomically replaces the conflict sidecar.
		std::istringstream conflictOffer ("artifact.i2p=" + Base64 (conflictKeys) + "\n");
		assert (book.LoadHostsFromStream (
			std::move (conflictOffer), true, "https://user:secret@Feed.Example.I2P:8443/hosts?token=1"));
		assert (!fs::is_symlink (conflictsPath));
		const auto conflicts = ReadFile (conflictsPath);
		assert (conflicts.starts_with (i2p::data::MERGE_CONFLICTS_HEADER));
		assert (
			conflicts.find ("artifact.i2p\t" + Base64 (conflictKeys) + "\tfeed.example.i2p\n") != std::string::npos);
		assert (conflicts.find ("secret") == std::string::npos);
		assert (conflicts.find ("token") == std::string::npos);
		assert (conflicts.find ("/hosts") == std::string::npos);
		const auto conflictPage = book.GetConflicts (10);
		assert (conflictPage.entries.size () == 1);
		assert (conflictPage.entries.front ().name == "artifact.i2p");
		assert (conflictPage.entries.front ().offered == conflictKeys.GetPublic ()->GetIdentHash ().ToBase32 ());
		assert (conflictPage.entries.front ().offeredSource == "feed.example.i2p");
#ifndef _WIN32
		assert (ReadFile (victim) == VICTIM_CONTENT);
		assert (!fs::is_symlink (identityPath));
		assert (!fs::is_symlink (etagPath));
		assert (!fs::is_symlink (deletedPath));
		assert (!fs::is_symlink (sourcesPath));
		assert (!fs::is_symlink (conflictsPath));
#endif
		book.Stop ();
		assert (CountStagingFiles (storageRoot) == 0);
#ifndef _WIN32
		assert (ReadFile (victim) == VICTIM_CONTENT);
#endif
	}

	// The reloaded book reads the index and the origin sidecar back: the
	// originating feed may still retract its own name, which proves that
	// the sidecar round trip works without changing the index columns.
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.FindAddress ("artifact.i2p"));
		assert (book.FindAddress ("fromfeed.i2p"));
		const auto conflictPage = book.GetConflicts (10);
		assert (conflictPage.entries.size () == 1);
		assert (conflictPage.entries.front ().name == "artifact.i2p");
		assert (conflictPage.entries.front ().current == b32);
		assert (conflictPage.entries.front ().offeredSource == "feed.example.i2p");
		assert (conflictPage.entries.front ().currentSource.empty ());
		assert (book.ResolveConflict ("artifact.i2p", conflictKeys.GetPublic ()->GetIdentHash ().ToBase32 (),
					conflictPage.revision, false)
			== i2p::client::AddressBookMutationResult::Ok);
		assert (book.GetConflicts (10).entries.empty ());
		auto deleted = book.GetDeletedHosts (10);
		assert (deleted.size () == 1 && deleted[0] == "blocked.i2p");
		std::istringstream stale ("fromfeed.i2p=" + destination + "#!action=delete\n");
		assert (book.LoadHostsFromStream (std::move (stale), true, "stats.i2p"));
		assert (book.FindAddress ("fromfeed.i2p"));
		const auto feedDestination = Base64 (feedKeys);
		std::istringstream retract ("fromfeed.i2p=" + feedDestination + "#!action=delete\n");
		assert (book.LoadHostsFromStream (std::move (retract), true, "stats.i2p"));
		assert (!book.FindAddress ("fromfeed.i2p"));
		// A locally added name stays.
		assert (book.FindAddress ("artifact.i2p"));
		book.Stop ();
	}

	// A different feed cannot retract the reloaded names either.
	{
		i2p::client::AddressBook book;
		book.Start ();
		std::istringstream foreign ("artifact.i2p=" + destination + "#!action=delete\n");
		assert (book.LoadHostsFromStream (std::move (foreign), true, "other.i2p"));
		assert (book.FindAddress ("artifact.i2p"));
		book.Stop ();
	}

	// Upgrade the existing primary-only index via a real signed adddest.
	using Result = i2p::client::AddressBookMutationResult;
	const auto alternate = MakeKeys ();
	const auto choice = alternate.GetPublic ()->GetIdentHash ().ToBase32 ();
	const auto backup = storageRoot / "addresses.csv.previous";
	const auto notes = storageRoot / "notes-v1.txt";
	const std::string note = "Local memo \xe4\xb8\xad\xe6\x96\x87";
	auto sign = [] (const auto & signer, const std::string & record)
	{
		std::vector<uint8_t> bytes (signer.GetSignatureLen ());
		assert (signer.SignVerified ({ reinterpret_cast<const uint8_t *> (record.data ()), record.size () }, bytes));
		return i2p::data::ByteStreamToBase64 (bytes);
	};
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.AddAddress ("multi.i2p", destination, false) == Result::Ok);
		const auto before = ReadFile (indexPath);
		const auto inner = "multi.i2p=" + Base64 (alternate) + "#!action=adddest#date="
			+ std::to_string (i2p::util::GetSecondsSinceEpoch ()) + "#olddest=" + destination;
		const auto outer = inner + "#oldsig=" + sign (keys, inner);
		assert (book.LoadHostsFromStream (std::istringstream (outer + "#sig=" + sign (alternate, outer) + "\n"), true));
		const auto rows = book.GetPendingHostActions (1);
		assert (rows.size () == 1 && rows[0].action == i2p::client::HostActionType::AddDestination);
		assert (book.ResolveHostAction (rows[0].id, true) == Result::Ok);
		const auto conflictOffer = MakeKeys ();
		assert (book.LoadHostsFromStream (
			std::istringstream ("multi.i2p=" + Base64 (conflictOffer) + "\n"), true, "offer.i2p"));
		const auto conflictPage = book.GetConflicts (10);
		assert (conflictPage.revision && conflictPage.entries.size () == 1);
		assert (book.ResolveConflict (
					"multi.i2p", conflictOffer.GetPublic ()->GetIdentHash ().ToBase32 (), conflictPage.revision, true)
			== Result::Exists);
		assert (book.FindAddress ("multi.i2p")->ToBase32 () == b32);
		assert (book.GetConflicts (10).entries.size () == 1);
		assert (book.ResolveConflict (
					"multi.i2p", conflictOffer.GetPublic ()->GetIdentHash ().ToBase32 (), conflictPage.revision, false)
			== Result::Ok);
		assert (book.GetConflicts (10).entries.empty ());
		const auto empty = book.GetNote ("multi.i2p", b32, 0);
		assert (empty && empty->text.empty () && empty->revision);
		assert (book.SetNote ("multi.i2p", b32, 0, note) == Result::Unavailable);
		assert (book.SetNote ("multi.i2p", b32, empty->revision, note) == Result::Ok);
		assert (book.SetNote ("multi.i2p", b32, empty->revision, { }) == Result::Unavailable);
		assert (!book.GetNote ("multi.i2p", b32, empty->revision));
		assert (ReadFile (notes).find (note) != std::string::npos);
		assert (ReadFile (indexPath).find (note) == std::string::npos);
		assert (ReadFile (hostsDump).find (note) == std::string::npos);
		const auto snapshot = book.PreviewExport ("ui", "multi.", 'a', true);
		assert (snapshot.records == 2 && !snapshot.missing);
		const auto hosts = book.ReadExport ("ui", snapshot.ticket, 0);
		assert (hosts && *hosts == "multi.i2p=" + Base64 (alternate) + "\nmulti.i2p=" + destination + "\n");
#ifndef _WIN32
		const auto permissions = fs::symlink_status (notes).permissions ();
		assert ((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
		assert (book.FindAddress ("multi.i2p")->ToBase32 () == b32);
		assert (book.RemoveAddress ("multi.i2p") == Result::Exists);
		book.InsertAddress ("multi.i2p", Base64 (alternate), true);
		assert (book.FindAddress ("multi.i2p")->ToBase32 () == b32);
		book.Stop ();
		assert (ReadFile (backup) == before);
	}
	{
		i2p::client::AddressBook book;
		book.Start ();
		const auto rows = book.GetDestinations ("multi.i2p", 0, 8);
		assert (rows.size () == 2 && rows[0].destination == b32 && rows[1].destination == choice);
		assert (book.GetDestinations ("multi.i2p", 1, 1).size () == 1);
		assert (book.GetDestinations ("multi.i2p", 2, 1).empty ());
		const auto saved = book.GetNote ("multi.i2p", b32, 0);
		assert (saved && saved->text == note);
		const auto other = book.GetNote ("multi.i2p", choice, saved->revision);
		assert (other && other->text.empty ());
		const auto shared = book.GetNote ("artifact.i2p", b32, saved->revision);
		assert (shared && shared->text.empty ());
		assert (book.ValidNote (std::string (255, 'x')) && !book.ValidNote (std::string (256, 'x')));
		for (const auto invalid :
			{ "\n", "\x1b", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x80\xae", "\xc2\x80", "\xe4\xb8" })
			assert (book.SetNote ("multi.i2p", b32, saved->revision, invalid) == Result::InvalidDestination);
		const auto aliases = book.ReverseLookup (choice, 'a', 0, { });
		assert (aliases.entries.size () == 1 && aliases.entries.front ().first.name == "multi.i2p");
		const auto previous = book.FindAddress ("multi.i2p");
		assert (book.SelectPrimary ("multi.i2p", b32, choice) == Result::Ok);
		assert (!book.ReverseLookup (choice, 'a', aliases.revision, { }).revision);
		assert (previous && previous->ToBase32 () == b32);
		assert (book.RemoveAlternative ("multi.i2p", b32, choice) == Result::Exists);
		book.Stop ();
	}
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.FindAddress ("multi.i2p")->ToBase32 () == choice);
		const auto aliases = book.ReverseLookup (b32, 'a', 0, { });
		assert (aliases.revision && !aliases.entries.empty ());
		const auto inactive = book.GetNote ("multi.i2p", b32, aliases.revision);
		assert (inactive && inactive->text == note);
		assert (book.RemoveAlternative ("multi.i2p", choice, b32) == Result::Ok);
		assert (!book.GetNote ("multi.i2p", b32, 0));
		assert (ReadFile (notes).find (note) == std::string::npos);
		assert (!book.ReverseLookup (b32, 'a', aliases.revision, { }).revision);
		for (const auto & entry : book.ReverseLookup (b32, 'a', 0, { }).entries)
			assert (entry.first.name != "multi.i2p");
		assert (book.GetDestinations ("multi.i2p", 0, 8).size () == 1);
		assert (fs::exists (identityPath));
		book.Stop ();
	}
	const auto recoverable = ReadFile (backup);
	const auto damaged = ReadFile (indexPath) + "#alt " + b32 + "\n";
	WriteFile (indexPath, damaged);
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (!book.FindAddress ("multi.i2p"));
		assert (book.AddAddress ("multi.i2p", destination, false) == Result::Unavailable);
		book.Stop ();
		assert (ReadFile (indexPath) == damaged && ReadFile (backup) == recoverable);
	}
	WriteFile (indexPath, recoverable);
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.GetDestinations ("multi.i2p", 0, 8).size () == 2);
		const auto restored = book.GetNote ("multi.i2p", b32, 0);
		assert (restored && restored->text.empty ());
		book.InsertAddress ("single.i2p", destination);
		book.InsertAddress ("single.i2p", Base64 (alternate));
		assert (book.FindAddress ("single.i2p")->ToBase32 () == b32);
		book.InsertAddress ("single.i2p", Base64 (alternate), true);
		assert (book.FindAddress ("single.i2p")->ToBase32 () == choice);
		auto detail = book.GetNote ("single.i2p", choice, 0);
		assert (detail && book.SetNote ("single.i2p", choice, detail->revision, note) == Result::Ok);
		detail = book.GetNote ("single.i2p", choice, 0);
		assert (detail && detail->text == note);
		assert (book.SetNote ("single.i2p", choice, detail->revision, { }) == Result::Ok);
		assert (ReadFile (notes).find (note) == std::string::npos);
		book.Stop ();
	}

	// A public alias and a private name can coexist. Only a
	// configured tunnel sees the private binding.
	const auto personal = storageRoot / "private-v1.txt";
	{
		i2p::client::AddressBook book;
		book.Start ();
		const auto first = book.SearchPrivate ("", 0, { });
		assert (first.revision && first.entries.empty ());
		assert (!book.PutPrivate ("single.i2p", destination, first.revision, false));
		assert (book.PutPrivate ("single.i2p", destination, first.revision, true));
		assert (!book.PutPrivate ("private.i2p", destination, first.revision, false));
		assert (book.GetAddress ("single.i2p")->ToBase32 () == choice);
		assert (book.GetTunnelAddress ("SINGLE.i2p.alt")->ToBase32 () == b32);
		assert (!book.GetAddress ("private.i2p"));
		const auto next = book.SearchPrivate ("", 0, { });
		assert (next.entries.size () == 1 && next.entries.front ().second);
		assert (book.PutPrivate ("private.i2p", destination, next.revision, false));
		const auto stale = book.SearchPrivate ("", next.revision, "single.i2p");
		assert (stale.stale && !stale.revision && stale.entries.empty ());
		assert (!book.FindAddress ("private.i2p"));
		assert (book.GetTunnelAddress ("private.i2p")->ToBase32 () == b32);
		const auto publicOnly = book.PreviewExport ("ui", "private.", 'a', true);
		assert (!publicOnly.ticket.empty () && !publicOnly.records && !publicOnly.missing);
		const auto shared = book.PreviewExport ("ui", "single.", 'a', false);
		const auto text = book.ReadExport ("ui", shared.ticket, 0);
		assert (text && *text == "single.i2p=" + Base64 (alternate) + "\n");
		book.Stop ();
		assert (ReadFile (indexPath).find ("private.i2p") == std::string::npos);
		assert (ReadFile (hostsDump).find ("private.i2p") == std::string::npos);
	}
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.GetTunnelAddress ("www.private.i2p")->ToBase32 () == b32);
		assert (book.GetTunnelAddress ("single.i2p")->ToBase32 () == b32);
		const auto page = book.SearchPrivate ("single", 0, { });
		assert (!book.RemovePrivate ("single.i2p", page.revision, false));
		assert (book.AddAddress ("private.i2p", Base64 (alternate), false) == Result::Ok);
		assert (!book.RemovePrivate ("single.i2p", page.revision, true));
		assert (book.GetTunnelAddress ("private.i2p")->ToBase32 () == b32);
		assert (book.RemovePrivate ("single.i2p", book.SearchPrivate ("", 0, { }).revision, true));
		assert (book.GetTunnelAddress ("single.i2p")->ToBase32 () == choice);
		book.Stop ();
	}
	const auto damagedPersonal = ReadFile (personal) + "incomplete";
	WriteFile (personal, damagedPersonal);
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (!book.SearchPrivate ("", 0, { }).revision);
		assert (!book.GetTunnelAddress ("private.i2p"));
		assert (book.GetAddress ("private.i2p")->ToBase32 () == choice);
		book.Stop ();
		assert (ReadFile (personal) == damagedPersonal);
	}

	// Malformed metadata is never interpreted as an empty store.
	const auto broken = ReadFile (notes) + "incomplete";
	WriteFile (notes, broken);
	{
		i2p::client::AddressBook book;
		book.Start ();
		const auto page = book.Search ("single", 'a', 0, { });
		assert (page.revision && !page.entries.empty ());
		assert (!book.GetNote ("single.i2p", choice, page.revision));
		assert (book.SetNote ("single.i2p", choice, page.revision, note) == Result::Unavailable);
		book.Stop ();
		assert (ReadFile (notes) == broken);
	}

	// Subscription metadata is keyed by the resolved destination identity
	// rather than by the literal URL case. A mixed-case URL stores the
	// original spelling, resolves the same host identity, persists its
	// ETag/Last-Modified pair and keeps both on a 304 response.
	const auto subscriptionKeys = MakeKeys ();
	const auto subscriptionDest = Base64 (subscriptionKeys);
	const auto subscriptionHash = subscriptionKeys.GetPublic ()->GetIdentHash ();
	const std::string mixedSubscription = "HTTP://STATS.I2P/hosts/V1?Case=Keep";
	{
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.AddAddressChecked ("Stats.I2P", subscriptionDest, false) == i2p::client::AddressAddResult::Ok);
		const auto initialSubscriptions = book.GetSubscriptions (4);
		std::string error;
		assert (book.AddSubscription (mixedSubscription, error));
		assert (error.empty ());
		const auto subscriptions = book.GetSubscriptions (4);
		assert (
			subscriptions.size () == initialSubscriptions.size () + 1 && subscriptions.back () == mixedSubscription);
		i2p::http::URL parsed (mixedSubscription);
		assert (parsed.host == "STATS.I2P");
		const auto resolved = book.GetAddress (parsed.host);
		assert (resolved && resolved->IsIdentHash () && resolved->identHash == subscriptionHash);
		const auto etagPath = etagsPath / (subscriptionHash.ToBase32 () + ".txt");
		book.DownloadComplete (
			i2p::client::AddressBookDownloadResult::Updated, resolved->identHash, "\"etag-mixed\"", "last-mod-mixed");
		assert (ReadFile (etagPath) == "\"etag-mixed\"\nlast-mod-mixed\n");
		std::string etag, lastModified;
		assert (book.GetEtag (subscriptionHash, etag, lastModified));
		assert (etag == "\"etag-mixed\"" && lastModified == "last-mod-mixed");
		book.DownloadComplete (
			i2p::client::AddressBookDownloadResult::NotModified, resolved->identHash, "\"ignored\"", "ignored");
		etag.clear ();
		lastModified.clear ();
		assert (book.GetEtag (subscriptionHash, etag, lastModified));
		assert (etag == "\"etag-mixed\"" && lastModified == "last-mod-mixed");
		book.Stop ();
	}
	{
		i2p::client::AddressBook book;
		book.Start ();
		const auto resolved = book.GetAddress ("stats.i2p");
		assert (resolved && resolved->IsIdentHash () && resolved->identHash == subscriptionHash);
		std::string etag, lastModified;
		assert (book.GetEtag (resolved->identHash, etag, lastModified));
		assert (etag == "\"etag-mixed\"" && lastModified == "last-mod-mixed");
		book.Stop ();
	}

	// Valid conflict sidecars round-trip, prune stale nonexistent names and
	// rewrite only the remaining rows.
	const auto conflictOffered = Base64 (conflictKeys);
	{
		std::string contents (i2p::data::MERGE_CONFLICTS_HEADER);
		contents += "ghost.i2p\t" + conflictOffered + "\tfeed.i2p\n";
		contents += "artifact.i2p\t" + conflictOffered + "\tfeed.i2p\n";
		WriteFile (conflictsPath, contents);
		i2p::client::AddressBook book;
		book.Start ();
		const auto page = book.GetConflicts (10);
		assert (page.entries.size () == 1 && page.entries.front ().name == "artifact.i2p");
		book.Stop ();
		const auto narrowed = ReadFile (conflictsPath);
		assert (narrowed.find ("ghost.i2p") == std::string::npos);
		assert (narrowed.find ("artifact.i2p\t" + conflictOffered + "\tfeed.i2p\n") != std::string::npos);
	}

	// Malformed, duplicate and oversized sidecars are rejected as a whole
	// and never partially applied or overwritten by startup.
	{
		std::string malformed (i2p::data::MERGE_CONFLICTS_HEADER);
		malformed += "artifact.i2p=" + conflictOffered + "\tfeed.i2p\n";
		WriteFile (conflictsPath, malformed);
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.GetConflicts (10).entries.empty ());
		assert (book.FindAddress ("artifact.i2p"));
		book.Stop ();
		assert (ReadFile (conflictsPath) == malformed);
	}
	{
		std::string duplicate (i2p::data::MERGE_CONFLICTS_HEADER);
		const std::string row = "artifact.i2p\t" + conflictOffered + "\tfeed.i2p\n";
		duplicate += row;
		duplicate += row;
		WriteFile (conflictsPath, duplicate);
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.GetConflicts (10).entries.empty ());
		book.Stop ();
		assert (ReadFile (conflictsPath) == duplicate);
	}
	{
		std::string oversized (i2p::data::MERGE_CONFLICTS_HEADER);
		oversized.append (i2p::data::MERGE_CONFLICTS_LIMIT, 'x');
		WriteFile (conflictsPath, oversized);
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.GetConflicts (10).entries.empty ());
		book.Stop ();
		assert (ReadFile (conflictsPath) == oversized);
	}

	// Stopping clears in-memory bindings and tombstones before a restart
	// reloads the current persistence state. A missing index and
	// deleted.txt must not expose the previous run's entries.
	{
		const auto resetKeys = MakeKeys ();
		i2p::client::AddressBook book;
		book.Start ();
		assert (book.AddAddressChecked ("restart-reset.i2p", Base64 (resetKeys), false)
			== i2p::client::AddressAddResult::Ok);
		assert (book.BlockAddress ("restart-blocked.i2p") == i2p::client::AddressBookMutationResult::Ok);
		book.Stop ();
		std::error_code ignored;
		fs::remove (indexPath, ignored);
		fs::remove (storageRoot / "addresses.csv.previous", ignored);
		fs::remove (deletedPath, ignored);
		fs::remove (sourcesPath, ignored);
		book.Start ();
		assert (!book.FindAddress ("restart-reset.i2p"));
		assert (book.GetDeletedHosts (10).empty ());
		book.Stop ();
	}

	std::error_code ignored;
	fs::remove_all (root, ignored);
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: artifact storage dispatch.
 *
 * Checks the delegated-artifact contract: an installed writer receives
 * the artifact kind, canonical name and exact bytes; a writer failure
 * is returned to the caller and never retried through the filesystem;
 * the direct data-directory backend is used only while
 * privsep.artifacts is disabled; a delegated but uninstalled backend
 * fails closed; and destination key material keeps the exact pub||priv
 * layout the load path expects. Uses a temporary directory only; no
 * sockets, threads or sleeps.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Config.h"
#include "CryptoKey.h"
#include "FS.h"
#include "Identity.h"
#include "PersistentStorage.h"
#include "PrivateInput.h"
#include "NetworkPlan.h"
#include "TemporaryDirectory.h"
#ifdef _WIN32
#include <sddl.h>
#else
#include <sys/types.h>
#include <unistd.h>
#endif

namespace
{
namespace fs = std::filesystem;
using namespace i2p::data;

std::string ReadFile (const fs::path & path)
{
	std::ifstream input (path, std::ifstream::binary);
	std::string contents;
	contents.assign (std::istreambuf_iterator<char> (input), std::istreambuf_iterator<char> ());
	return contents;
}

std::string AsString (const std::vector<uint8_t> & bytes)
{
	return std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
}

// The option registry is global and defaults are applied by Finalize(),
// so a second Init()/ParseConfig()/Finalize() round selects a new
// value.
void InitialiseConfig (const fs::path & root, bool artifactsDelegated)
{
	i2p::config::Init ();
	const auto path = root / (artifactsDelegated ? "i2pd-artifacts-on.conf" : "i2pd-artifacts-off.conf");
	{
		std::ofstream file (path, std::ios::trunc);
		assert (file);
		file << "privsep.artifacts = " << (artifactsDelegated ? "true" : "false") << "\n";
		file.close ();
		assert (file);
	}
	i2p::config::ParseConfig (path.string ());
	i2p::config::Finalize ();
	bool value = !artifactsDelegated;
	assert (i2p::config::GetOption ("privsep.artifacts", value));
	assert (value == artifactsDelegated);
	assert (AreArtifactWritesDelegated () == artifactsDelegated);
}

IdentHash MakeIdent (uint8_t fill)
{
	IdentHash ident;
	ident.Fill (fill);
	return ident;
}

fs::path DirectPath (const fs::path & root, StorageArtifact kind, const std::string & name)
{
	switch (kind)
	{
	case StorageArtifact::RouterInfoCache:
		return root / "netDb" / (std::string ("r") + name[0]) / ("routerInfo-" + name + ".dat");
	case StorageArtifact::PeerProfile:
		return root / "peerProfiles" / (std::string ("p") + name[0]) / ("profile-" + name + ".txt");
	case StorageArtifact::DestinationKeys: return root / "destinations" / (name + ".dat");
	case StorageArtifact::GarlicTags: return root / "tags" / (name + ".tags");
	case StorageArtifact::AddressIdentity:
		return root / "addressbook" / (std::string ("b") + name[0]) / (name + ".b32");
	case StorageArtifact::AddressEtag: return root / "addressbook" / "etags" / (name + ".txt");
	case StorageArtifact::AddressBookState: return root / "addressbook" / name;
	case StorageArtifact::TunnelProfile:
	case StorageArtifact::TunnelIdentity:
	case StorageArtifact::TrafficArchive:
	case StorageArtifact::FamilyReference:
	case StorageArtifact::I2PControlCredential:
	case StorageArtifact::BlindCacheFile:
	case StorageArtifact::NetworkPlan:
	case StorageArtifact::Subscriptions: return root / name;
	case StorageArtifact::SybilBlocklist: return root / "sybil-analysis" / "blocklist-sybil.txt";
	case StorageArtifact::SybilReport: return root / "sybil-analysis" / "results" / name;
	}
	return { };
}

// The direct backend never creates shard directories; the daemon's
// storage
// classes do, so the fixture prepares them.
void PrepareDirectRoot (const fs::path & root, StorageArtifact kind, const std::string & name)
{
	const auto parent = DirectPath (root, kind, name).parent_path ();
	fs::create_directories (parent);
#ifndef _WIN32
	if (kind == StorageArtifact::DestinationKeys) fs::permissions (parent, fs::perms::owner_all);
#endif
}

struct RecordedWrite
{
	bool called = false;
	StorageArtifact kind = StorageArtifact::RouterInfoCache;
	std::string name;
	std::vector<uint8_t> bytes;
};

struct RecordedRemove
{
	bool called = false;
	StorageArtifact kind = StorageArtifact::RouterInfoCache;
	std::string name;
};

struct RecordedList
{
	bool called = false;
	bool result = true;
	bool truncated = false;
	std::vector<uint64_t> epochs;
};

ArtifactLister RecordingLister (RecordedList & record)
{
	return [&record] (std::vector<uint64_t> & epochs, bool & truncated)
	{
		record.called = true;
		if (!record.result) return false;
		epochs = record.epochs;
		truncated = record.truncated;
		return true;
	};
}

ArtifactWriter RecordingWriter (RecordedWrite & record, bool result)
{
	return [&record, result] (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
	{
		record.called = true;
		record.kind = kind;
		record.name.assign (name);
		record.bytes.assign (bytes.begin (), bytes.end ());
		return result;
	};
}

ArtifactRemover RecordingRemover (RecordedRemove & record, bool result)
{
	return [&record, result] (StorageArtifact kind, std::string_view name)
	{
		record.called = true;
		record.kind = kind;
		record.name.assign (name);
		return result;
	};
}

// Compile-free statement of the permanent capability rule.
void TestCapabilityInvariant ()
{
	constexpr auto network = CapabilityBit (ProcessCapability::Network);
	constexpr auto artifactWrite = CapabilityBit (ProcessCapability::ArtifactWrite);
	static_assert (network != artifactWrite);
	static_assert (IsCapabilitySetCompatible (0));
	static_assert (IsCapabilitySetCompatible (network));
	static_assert (IsCapabilitySetCompatible (artifactWrite));
	static_assert (!IsCapabilitySetCompatible (network | artifactWrite));
	// The artifact writer is the only write path while the option is
	// enabled.
	static_assert (IsDirectArtifactFallbackAllowed (false));
	static_assert (!IsDirectArtifactFallbackAllowed (true));
	static_assert (SupportsArtifactConfiguration (false, false, false));
	static_assert (SupportsArtifactConfiguration (false, true, false));
	static_assert (!SupportsArtifactConfiguration (true, false, true));
	static_assert (!SupportsArtifactConfiguration (true, true, false));
	static_assert (SupportsArtifactConfiguration (true, true, true));
	assert (!IsCapabilitySetCompatible (network | artifactWrite));
}

#ifndef _WIN32
void TestDirectorySyncPolicy ()
{
	const auto rejected = [] (int error)
	{
		errno = 0;
		int calls = 0;
		const bool result = i2p::fs::SyncDirectoryWith (-1,
			[&] (int descriptor)
			{
				assert (descriptor == -1);
				++calls;
				errno = error;
				return -1;
			});
		assert (calls == 1);
		return result;
	};
	for (const int error : { EINVAL, ENOTSUP, EROFS })
	{
		assert (i2p::fs::IsUnsupportedDirectorySyncError (error));
		assert (rejected (error));
	}
	assert (i2p::fs::SyncDirectoryWith (-1,
		[] (int descriptor)
		{
			assert (descriptor == -1);
			errno = EINVAL;
			return 0;
		}));
	for (const int error : { EBADF, EACCES, EIO, ENOENT, 0 })
	{
		assert (!i2p::fs::IsUnsupportedDirectorySyncError (error));
		assert (!rejected (error));
	}
}
#endif

void TestNameFormats ()
{
	const auto ident = MakeIdent (0x5A);
	const auto base64 = ident.ToBase64 ();
	const auto base32 = ident.ToBase32 ();
	assert (base64.size () == 44);
	assert (base32.size () == 52);

	assert (IsValidArtifactName (StorageArtifact::RouterInfoCache, base64));
	assert (IsValidArtifactName (StorageArtifact::PeerProfile, base64));
	assert (!IsValidArtifactName (StorageArtifact::RouterInfoCache, base64.substr (0, 43)));
	assert (!IsValidArtifactName (StorageArtifact::RouterInfoCache, base64 + "="));
	assert (!IsValidArtifactName (StorageArtifact::RouterInfoCache, "../" + base64));
	assert (!IsValidArtifactName (StorageArtifact::RouterInfoCache, ""));
	assert (!IsValidArtifactName (StorageArtifact::PeerProfile, base32 + ".4"));
	assert (!IsValidArtifactName (StorageArtifact::RouterInfoCache, base32 + ".4"));

	assert (IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".0"));
	assert (IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".4"));
	assert (IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".65535"));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base32));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + "."));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".04"));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".65536"));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base32 + ".4/../0"));
	assert (!IsValidArtifactName (StorageArtifact::DestinationKeys, base64 + ".4"));

	assert (IsValidArtifactName (StorageArtifact::GarlicTags, base32));
	assert (!IsValidArtifactName (StorageArtifact::GarlicTags, base32 + ".tags"));
	assert (!IsValidArtifactName (StorageArtifact::AddressIdentity, "../" + base32));
	assert (IsValidArtifactName (StorageArtifact::AddressBookState, "addresses.csv.previous"));
	assert (!IsValidArtifactName (StorageArtifact::AddressBookState, "local.csv"));
	assert (!IsValidArtifactName (StorageArtifact::Subscriptions, "router.keys"));
	assert (IsValidArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd"));
	assert (!IsValidArtifactName (StorageArtifact::I2PControlCredential, "../i2pcontrol.passwd"));
	assert (!IsValidArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd/"));
	assert (!IsValidArtifactName (StorageArtifact::I2PControlCredential, "i2pcontrol.cert"));
	assert (!IsValidArtifactName (StorageArtifact::I2PControlCredential, "router.keys"));
	assert (ClassifyPrivateInput ("i2pcontrol.passwd").kind == 21);
	assert (ClassifyPrivateInput ("i2pcontrol.passwd").limit == I2P_CONTROL_CREDENTIAL_MAX);
	assert (ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd", 1));
	assert (ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd", I2P_CONTROL_CREDENTIAL_MAX));
	assert (!ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd", 0));
	assert (!ValidArtifactSize (
		StorageArtifact::I2PControlCredential, "i2pcontrol.passwd", I2P_CONTROL_CREDENTIAL_MAX + 1));
	// Unknown kinds and names are rejected by every authority.
	assert (UsesArtifactChunks (StorageArtifact::I2PControlCredential));
	assert (StorageArtifactName (StorageArtifact::I2PControlCredential) != nullptr);
	assert (StorageArtifactName (static_cast<StorageArtifact> (18)) == nullptr);
	assert (!IsValidArtifactName (static_cast<StorageArtifact> (18), "router.blindcache.dat"));
	assert (!ValidArtifactSize (static_cast<StorageArtifact> (18), "router.blindcache.dat", 1));

	// Fixed blind-cache leaf: private sensitive data, bounded 64 KiB and
	// chunk-framed with a single absence marker.
	assert (std::string_view (BLIND_CACHE_STORAGE_LEAF) == "router.blindcache.dat");
	assert (std::string_view (BLIND_CACHE_STORAGE_SELECTOR) == "router.blindcache.dat");
	assert (BLIND_CACHE_STORAGE_MAX == 64 * 1024);
	assert (std::string_view (BLIND_CACHE_STORAGE_ABSENT) == "BLC0");
	assert (StorageArtifactName (StorageArtifact::BlindCacheFile) != nullptr);
	assert (std::string_view (StorageArtifactName (StorageArtifact::BlindCacheFile))
		!= std::string_view (StorageArtifactName (StorageArtifact::I2PControlCredential)));
	assert (UsesArtifactChunks (StorageArtifact::BlindCacheFile));
	assert (IsValidArtifactName (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF));
	assert (!IsValidArtifactName (StorageArtifact::BlindCacheFile, "../router.blindcache.dat"));
	assert (!IsValidArtifactName (StorageArtifact::BlindCacheFile, "router.blindcache.dat/"));
	assert (!IsValidArtifactName (StorageArtifact::BlindCacheFile, "blindcache.dat"));
	assert (ValidArtifactSize (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, 1));
	assert (ValidArtifactSize (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, BLIND_CACHE_STORAGE_MAX));
	assert (!ValidArtifactSize (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, 0));
	assert (
		!ValidArtifactSize (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, BLIND_CACHE_STORAGE_MAX + 1));
	assert (ClassifyPrivateInput (BLIND_CACHE_STORAGE_SELECTOR).kind == 24);
	assert (ClassifyPrivateInput (BLIND_CACHE_STORAGE_SELECTOR).limit == BLIND_CACHE_STORAGE_MAX);
	assert (!ClassifyPrivateInput ("../router.blindcache.dat").kind);
	assert (!ClassifyPrivateInput ("router.blindcache.dat/").kind);

	// Sybil artifacts: fixed blocklist leaf and canonical report names.
	assert (std::string_view (SYBIL_STORAGE_DIR) == "sybil-analysis");
	assert (std::string_view (SYBIL_STORAGE_BLOCKLIST_LEAF) == "blocklist-sybil.txt");
	assert (std::string_view (SYBIL_STORAGE_BLOCKLIST_ABSENT) == "SYB0");
	assert (std::string_view (SYBIL_STORAGE_REPORT_DIR) == "sybil-analysis/results");
	assert (std::string_view (SYBIL_STORAGE_BLOCKLIST_SELECTOR) == "sybil-analysis/blocklist-sybil.txt");
	assert (SYBIL_STORAGE_BLOCKLIST_MAX == 1024 * 1024);
	assert (SYBIL_STORAGE_REPORT_MAX == 1024 * 1024);
	assert (SYBIL_STORAGE_REPORT_LIST_LIMIT == 1024 && SYBIL_STORAGE_REPORT_SCAN_LIMIT == 4096);
	assert (UsesArtifactChunks (StorageArtifact::SybilBlocklist));
	assert (UsesArtifactChunks (StorageArtifact::SybilReport));
	const std::string_view blocklistToken = StorageArtifactName (StorageArtifact::SybilBlocklist);
	const std::string_view reportToken = StorageArtifactName (StorageArtifact::SybilReport);
	assert (blocklistToken == "sybil-blocklist");
	assert (reportToken == "sybil-report");
	assert (blocklistToken != reportToken);
	assert (IsValidArtifactName (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt"));
	assert (!IsValidArtifactName (StorageArtifact::SybilBlocklist, "sybil-1.txt.gz"));
	assert (!IsValidArtifactName (StorageArtifact::SybilBlocklist, "../blocklist-sybil.txt"));
	assert (IsValidArtifactName (StorageArtifact::SybilReport, "sybil-0.txt.gz"));
	assert (IsValidArtifactName (StorageArtifact::SybilReport, "sybil-18446744073709551615.txt.gz"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "sybil-01.txt.gz"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "sybil-.txt.gz"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "sybil-1.txt"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "sybil-1.txt.gz.tmp"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "sybil-18446744073709551616.txt.gz"));
	assert (!IsValidArtifactName (StorageArtifact::SybilReport, "../sybil-1.txt.gz"));
	assert (ValidArtifactSize (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt", 1));
	assert (ValidArtifactSize (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt", SYBIL_STORAGE_BLOCKLIST_MAX));
	assert (!ValidArtifactSize (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt", 0));
	assert (
		!ValidArtifactSize (StorageArtifact::SybilBlocklist, "blocklist-sybil.txt", SYBIL_STORAGE_BLOCKLIST_MAX + 1));
	assert (ValidArtifactSize (StorageArtifact::SybilReport, "sybil-1.txt.gz", 1));
	assert (ValidArtifactSize (StorageArtifact::SybilReport, "sybil-1.txt.gz", SYBIL_STORAGE_REPORT_MAX));
	assert (!ValidArtifactSize (StorageArtifact::SybilReport, "sybil-1.txt.gz", 0));
	assert (!ValidArtifactSize (StorageArtifact::SybilReport, "sybil-1.txt.gz", SYBIL_STORAGE_REPORT_MAX + 1));
	assert (FormatSybilStorageReportName (0) == "sybil-0.txt.gz");
	assert (FormatSybilStorageReportName (18446744073709551615ULL) == "sybil-18446744073709551615.txt.gz");
	assert (ParseSybilStorageReportEpoch ("sybil-0.txt.gz") == std::optional<uint64_t> (0));
	assert (ParseSybilStorageReportEpoch ("sybil-18446744073709551615.txt.gz")
		== std::optional<uint64_t> (std::numeric_limits<uint64_t>::max ()));
	assert (!ParseSybilStorageReportEpoch ("sybil-01.txt.gz"));
	assert (!ParseSybilStorageReportEpoch ("sybil-18446744073709551616.txt.gz"));
	assert (!ParseSybilStorageReportEpoch ("sybil-1.txt"));
	assert (ClassifyPrivateInput ("sybil-analysis/blocklist-sybil.txt").kind == 22);
	assert (ClassifyPrivateInput ("sybil-analysis/blocklist-sybil.txt").limit == SYBIL_STORAGE_BLOCKLIST_MAX);
	assert (ClassifyPrivateInput ("sybil-analysis/results/sybil-0.txt.gz").kind == 23);
	assert (ClassifyPrivateInput ("sybil-analysis/results/sybil-0.txt.gz").limit == SYBIL_STORAGE_REPORT_MAX);
	assert (!ClassifyPrivateInput ("sybil-analysis/results/sybil-00.txt.gz").kind);
	assert (!ClassifyPrivateInput ("sybil-analysis/results/sybil-18446744073709551616.txt.gz").kind);
	assert (!ClassifyPrivateInput ("sybil-analysis/blocklist-sybil.txt/").kind);
	assert (!ClassifyPrivateInput ("/sybil-analysis/blocklist-sybil.txt").kind);
	assert (!ClassifyPrivateInput ("sybil-analysis/results/../sybil-0.txt.gz").kind);
	// Include the terminating NUL in the selector under test.
	constexpr char blocklistName[] = "sybil-analysis/blocklist-sybil.txt";
	assert (!ClassifyPrivateInput (std::string_view (blocklistName, sizeof (blocklistName))).kind);
	const auto prefix = "managed-" + std::string (32, 'f');
	assert (IsValidArtifactName (StorageArtifact::TunnelProfile, prefix + ".profile"));
	assert (!IsValidArtifactName (StorageArtifact::TunnelProfile, prefix + ".identity"));
	assert (ValidArtifactSize (StorageArtifact::TunnelIdentity, prefix + ".identity", 4096));
	assert (!ValidArtifactSize (StorageArtifact::TunnelIdentity, prefix + ".identity", 4097));
	assert (!ValidArtifactSize (StorageArtifact::TunnelProfile, prefix + ".profile", 1025));
	assert (!RemoveArtifact (StorageArtifact::TunnelIdentity, prefix + ".identity"));
	assert (!RemoveArtifact (StorageArtifact::TunnelProfile, prefix + ".profile"));
	assert (ValidArtifactSize (StorageArtifact::GarlicTags, base32, 68 * 4096));
	assert (!ValidArtifactSize (StorageArtifact::GarlicTags, base32, 68 * 4097));
	assert (!ValidArtifactSize (StorageArtifact::GarlicTags, base32, 67));
	assert (IsValidArtifactName (StorageArtifact::AddressBookState, "merge-conflicts.txt"));
	assert (!IsValidArtifactName (StorageArtifact::AddressBookState, "../merge-conflicts.txt"));
	assert (!IsValidArtifactName (StorageArtifact::AddressBookState, "merge-conflicts"));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt", 0));
	assert (!ValidArtifactSize (
		StorageArtifact::AddressBookState, "merge-conflicts.txt", MERGE_CONFLICTS_HEADER.size () - 1));
	assert (
		ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt", MERGE_CONFLICTS_HEADER.size ()));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt", MERGE_CONFLICTS_LIMIT));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt", MERGE_CONFLICTS_LIMIT + 1));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "deleted.txt", 0));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "notes-v1.txt", 0));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "notes-v1.txt", 65536));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "notes-v1.txt", 65537));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "private-v1.txt", 0));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "private-v1.txt", 65536));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "private-v1.txt", 65537));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "deleted.txt", 65537));

	const std::string_view router = StorageArtifactName (StorageArtifact::RouterInfoCache);
	const std::string_view profile = StorageArtifactName (StorageArtifact::PeerProfile);
	const std::string_view destinationKeys = StorageArtifactName (StorageArtifact::DestinationKeys);
	assert (!router.empty () && !profile.empty () && !destinationKeys.empty ());
	assert (router != profile && profile != destinationKeys && router != destinationKeys);
}

void TestWriterReceivesArtifact ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto name = MakeIdent (0x31).ToBase64 ();
	InitialiseConfig (root, false);
	// Point the direct backend at the fixture so "the delegated write did
	// not touch the data directory" is a real assertion.
	i2p::fs::DetectDataDir (root.string (), false);

	// A direct file exists before the delegation is installed, so it
	// proves that a delegated write never touches the data directory.
	PrepareDirectRoot (root, StorageArtifact::PeerProfile, name);
	const auto path = DirectPath (root, StorageArtifact::PeerProfile, name);
	std::ofstream (path) << "previous profile";

	const std::vector<uint8_t> bytes { 'a', 'r', 't', 'i', 'f', 'a', 'c', 't', 0, 1, 2, 3 };
	RecordedWrite write;
	RecordedRemove remove;
	InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, true));
	assert (IsArtifactStorageInstalled ());

	const std::vector<uint8_t> noProfile (PROFILE_CACHE_ABSENT.begin (), PROFILE_CACHE_ABSENT.end ());
	assert (!WriteArtifact (StorageArtifact::PeerProfile, name, noProfile));
	assert (!write.called && ReadFile (path) == "previous profile");
	assert (WriteArtifact (StorageArtifact::PeerProfile, name, bytes));
	assert (write.called);
	assert (write.kind == StorageArtifact::PeerProfile);
	assert (write.name == name);
	assert (write.bytes == bytes);
	assert (ReadFile (path) == "previous profile");

	assert (RemoveArtifact (StorageArtifact::PeerProfile, name));
	assert (remove.called);
	assert (remove.kind == StorageArtifact::PeerProfile);
	assert (remove.name == name);
	assert (fs::exists (path));

	// The same writer serves every artifact kind.
	write = RecordedWrite ();
	assert (WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
	assert (write.called && write.kind == StorageArtifact::RouterInfoCache);
	write = RecordedWrite ();
	const std::vector<uint8_t> credential (147, 0x12);
	assert (WriteArtifact (StorageArtifact::I2PControlCredential, I2P_CONTROL_CREDENTIAL_LEAF, credential));
	assert (write.called && write.kind == StorageArtifact::I2PControlCredential);
	assert (write.name == I2P_CONTROL_CREDENTIAL_LEAF && write.bytes == credential);
	assert (!WriteArtifact (StorageArtifact::I2PControlCredential, I2P_CONTROL_CREDENTIAL_LEAF,
		std::vector<uint8_t> (I2P_CONTROL_CREDENTIAL_MAX + 1, 0x12)));
	write = RecordedWrite ();
	const std::vector<uint8_t> blindCache (20000, 0x5a);
	const std::vector<uint8_t> blindOversize (BLIND_CACHE_STORAGE_MAX + 1, 0x5a);
	assert (WriteArtifact (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, blindCache));
	assert (write.called && write.kind == StorageArtifact::BlindCacheFile);
	assert (write.name == BLIND_CACHE_STORAGE_LEAF && write.bytes == blindCache);
	assert (!WriteArtifact (StorageArtifact::BlindCacheFile, "blindcache.dat", blindCache));
	assert (!WriteArtifact (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, blindOversize));

	ClearArtifactStorage ();
	assert (!IsArtifactStorageInstalled ());
}

#ifdef _WIN32
// Set the token user explicitly. An elevated default owner can
// instead be Administrators. This file contains only public text.
void CreateLeaseFixture (const fs::path & leaf, bool shared, std::string_view contents = "fixture")
{
	HANDLE token = nullptr;
	assert (OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token));
	DWORD size = 0;
	GetTokenInformation (token, TokenUser, nullptr, 0, &size);
	assert (GetLastError () == ERROR_INSUFFICIENT_BUFFER && size);
	std::vector<BYTE> bytes (size);
	assert (GetTokenInformation (token, TokenUser, bytes.data (), size, &size));
	assert (CloseHandle (token));
	LPWSTR sid = nullptr;
	assert (ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER *> (bytes.data ())->User.Sid, &sid));
	const auto acl
		= L"O:" + std::wstring (sid) + L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)" + (shared ? L"(A;;FR;;;WD)" : L"");
	LocalFree (sid);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	assert (ConvertStringSecurityDescriptorToSecurityDescriptorW (acl.c_str (), SDDL_REVISION_1, &descriptor, nullptr));
	SECURITY_ATTRIBUTES attrs { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	HANDLE output
		= CreateFileW (leaf.c_str (), GENERIC_WRITE, 0, &attrs, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	LocalFree (descriptor);
	assert (output != INVALID_HANDLE_VALUE);
	DWORD written = 0;
	assert (WriteFile (output, contents.data (), static_cast<DWORD> (contents.size ()), &written, nullptr)
		&& written == contents.size ());
	assert (CloseHandle (output));
}
#endif

void TestNoFallbackOnWriterFailure ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto ident = MakeIdent (0x32);
	const auto name = ident.ToBase64 ();
	const auto keyName = ident.ToBase32 () + ".4";
	InitialiseConfig (root, false);
	i2p::fs::DetectDataDir (root.string (), false);
	PrepareDirectRoot (root, StorageArtifact::RouterInfoCache, name);
	PrepareDirectRoot (root, StorageArtifact::DestinationKeys, keyName);
	const auto directPath = DirectPath (root, StorageArtifact::RouterInfoCache, name);

	// An installed writer that fails is never retried through the
	// filesystem.
	RecordedWrite write;
	RecordedRemove remove;
	InstallArtifactStorage (RecordingWriter (write, false), RecordingRemover (remove, false));
	{
		const std::vector<uint8_t> bytes { 1, 2, 3 };
		assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
		assert (write.called);
		assert (!fs::exists (directPath));
		assert (fs::is_empty (directPath.parent_path ()));
		assert (!RemoveArtifact (StorageArtifact::DestinationKeys, keyName));
		assert (remove.called);
	}

	// Delegated without an installed writer fails closed and writes
	// nothing.
	ClearArtifactStorage ();
	InitialiseConfig (root, true);
	assert (!IsArtifactStorageInstalled ());
	{
		const std::vector<uint8_t> bytes { 4, 5, 6 };
		assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
		assert (!fs::exists (directPath));
		assert (fs::is_empty (directPath.parent_path ()));
		assert (!RemoveArtifact (StorageArtifact::DestinationKeys, keyName));
	}

	// A readable direct file must not rescue a missing reader,
	// a transport refusal or an invalid byte count.
	assert (i2p::fs::AtomicWritePrivate ((root / "lease-access").string (), "fixture"));
	const auto refused = []
	{
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf ("lease-access", 512, [&] (std::string_view) { consumed = true; });
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	};
	refused ();
	for (const size_t count : { size_t { 0 }, size_t { 513 } })
	{
		bool called = false;
		InstallArtifactStorage ({ }, { },
			[&] (std::string_view, std::span<char>)
			{
				called = true;
				return count;
			});
		refused ();
		assert (called);
		ClearArtifactStorage ();
	}

	// Invalid names and sizes never reach a writer and never touch a path.
	RecordedWrite invalid;
	InstallArtifactStorage (RecordingWriter (invalid, true), RecordingRemover (remove, true));
	{
		const std::vector<uint8_t> bytes { 7 };
		assert (!WriteArtifact (StorageArtifact::RouterInfoCache, "../" + name, bytes));
		assert (!invalid.called);
		assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, std::span<const uint8_t> ()));
		assert (!invalid.called);
		const std::vector<uint8_t> oversize (MAX_ARTIFACT_SIZE + 1, 0x41);
		assert (!WriteArtifact (StorageArtifact::PeerProfile, name, oversize));
		assert (!invalid.called);
		assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, bytes));
		assert (!invalid.called);
	}

	ClearArtifactStorage ();
	InitialiseConfig (root, false);
	const auto leaf = root / "lease-access";
#ifdef _WIN32
	assert (fs::remove (leaf));
	CreateLeaseFixture (leaf, false);
#endif
	assert (i2p::fs::ReadPrivateLeaf ("lease-access", 512, [] (std::string_view input) { return input == "fixture"; }));
	fs::create_hard_link (leaf, root / "second-link");
	refused ();
	assert (fs::remove (root / "second-link"));
#ifdef _WIN32
	assert (fs::remove (leaf));
	CreateLeaseFixture (leaf, true);
#else
	fs::permissions (leaf, fs::perms::group_read, fs::perm_options::add);
#endif
	refused ();
}

void TestDirectFallback ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto ident = MakeIdent (0x33);
	const auto name = ident.ToBase64 ();
	const auto keyName = ident.ToBase32 () + ".4";
	InitialiseConfig (root, false);
	// The direct backend resolves every artifact below the process data
	// directory (i2p::fs::DataDirPath). Without this the write targets the
	// autodetected system/home directory and fails before the fixture can
	// observe it.
	i2p::fs::DetectDataDir (root.string (), false);
	ClearArtifactStorage ();
	assert (!IsArtifactStorageInstalled ());
	assert (!AreArtifactWritesDelegated ());

	const auto checkFixed = [&] (StorageArtifact kind, const std::string & leaf, size_t minimum, size_t maximum)
	{
		const auto path = DirectPath (root, kind, leaf);
		assert (path == root / leaf);
		const std::vector<uint8_t> bytes (minimum, 0x45);
		assert (!WriteArtifact (kind, "router.keys", bytes));
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> (minimum - 1)));
		assert (WriteArtifact (kind, leaf, bytes));
		assert (ValidArtifactSize (kind, leaf, maximum));
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> (maximum + 1)));
		assert (ReadFile (path) == AsString (bytes));
		assert (RemoveArtifact (kind, leaf));
		assert (!fs::exists (path));
		assert (RemoveArtifact (kind, leaf));
	};
	checkFixed (StorageArtifact::TrafficArchive, "traffic-history-v1", 392, 392);
	checkFixed (StorageArtifact::FamilyReference, "family-membership-v1", 70, 101);
	{
		const auto kind = StorageArtifact::I2PControlCredential;
		const auto leaf = "i2pcontrol.passwd";
		const auto path = DirectPath (root, kind, leaf);
		assert (path == root / leaf);
		const std::vector<uint8_t> bytes (I2P_CONTROL_CREDENTIAL_MAX, 0x45);
		assert (!WriteArtifact (kind, "router.keys", bytes));
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> ()));
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> (I2P_CONTROL_CREDENTIAL_MAX + 1, 0x45)));
		assert (WriteArtifact (kind, leaf, bytes));
		assert (ReadFile (path) == AsString (bytes));
#ifndef _WIN32
		const auto permissions = fs::status (path).permissions ();
		assert (
			(permissions
				& (fs::perms::group_read | fs::perms::group_write | fs::perms::others_read | fs::perms::others_write))
			== fs::perms::none);
#endif
		assert (RemoveArtifact (kind, leaf));
		assert (!fs::exists (path));
		assert (RemoveArtifact (kind, leaf));
	}

	{
		const auto kind = StorageArtifact::AddressBookState;
		const auto leaf = "merge-conflicts.txt";
		PrepareDirectRoot (root, kind, leaf);
		const auto path = DirectPath (root, kind, leaf);
		assert (path == root / "addressbook" / leaf);
		const std::string contents (MERGE_CONFLICTS_HEADER);
		const std::vector<uint8_t> bytes (contents.begin (), contents.end ());
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> (MERGE_CONFLICTS_HEADER.size () - 1, 0x45)));
		assert (!WriteArtifact (kind, leaf, std::vector<uint8_t> (MERGE_CONFLICTS_LIMIT + 1, 0x45)));
		assert (WriteArtifact (kind, leaf, bytes));
		assert (ReadFile (path) == contents);
		assert (RemoveArtifact (kind, leaf));
		assert (!fs::exists (path));
		assert (RemoveArtifact (kind, leaf));
	}

	// RouterInfo cache: the unchanged cache path and exact bytes.
	PrepareDirectRoot (root, StorageArtifact::RouterInfoCache, name);
	const std::vector<uint8_t> cache { 0x00, 0x11, 0x22, 0x33 };
	assert (WriteArtifact (StorageArtifact::RouterInfoCache, name, cache));
	const auto cachePath = DirectPath (root, StorageArtifact::RouterInfoCache, name);
	assert (ReadFile (cachePath) == AsString (cache));
	// A replacement keeps a single file with the new contents.
	const std::vector<uint8_t> replaced { 0x44, 0x55 };
	assert (WriteArtifact (StorageArtifact::RouterInfoCache, name, replaced));
	assert (ReadFile (cachePath) == AsString (replaced));
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (!fs::exists (cachePath));
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, name)); // absent is success

	// Peer profile: INI bytes under profile-<ident>.txt.
	PrepareDirectRoot (root, StorageArtifact::PeerProfile, name);
	const std::string ini = "[participation]\nagreed=3\n";
	const std::vector<uint8_t> profile (ini.begin (), ini.end ());
	const auto profilePath = DirectPath (root, StorageArtifact::PeerProfile, name);
	assert (WriteArtifact (StorageArtifact::PeerProfile, name, profile));
	assert (ReadFile (profilePath) == ini);
	assert (profilePath.filename ().string ().starts_with ("profile-"));
	assert (profilePath.filename ().string ().ends_with (".txt"));
	assert (RemoveArtifact (StorageArtifact::PeerProfile, name));
	assert (!fs::exists (profilePath));

	// Destination keys keep the private file mode on POSIX.
	PrepareDirectRoot (root, StorageArtifact::DestinationKeys, keyName);
	const std::vector<uint8_t> keys (512, 0x5A);
	assert (WriteArtifact (StorageArtifact::DestinationKeys, keyName, keys));
	const auto keyPath = DirectPath (root, StorageArtifact::DestinationKeys, keyName);
	assert (ReadFile (keyPath) == AsString (keys));
#ifndef _WIN32
	const auto permissions = fs::status (keyPath).permissions ();
	assert ((permissions
				& (fs::perms::group_read | fs::perms::group_write | fs::perms::others_read | fs::perms::others_write))
		== fs::perms::none);
#endif
	assert (RemoveArtifact (StorageArtifact::DestinationKeys, keyName));
	assert (!fs::exists (keyPath));
	assert (RemoveArtifact (StorageArtifact::DestinationKeys, keyName));

	// No staging leftovers: the atomic writers replace in place.
	size_t leaves = 0;
	for (const auto & entry : fs::recursive_directory_iterator (root))
		if (entry.is_regular_file () && entry.path ().extension () != ".conf") leaves++;
	assert (leaves == 0);
}

// Destination key persistence: "<b32 identity>.<decimal keyType>"
// carrying exactly pub||priv. The provider tests verify the pair itself.
void TestDestinationKeyArtifact ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	InitialiseConfig (root, false);
	ClearArtifactStorage ();
	i2p::fs::DetectDataDir (root.string (), false);
	assert (fs::create_directory (root / "destinations", root));

	const auto ident = MakeIdent (0x34);
	const auto base32 = ident.ToBase32 ();
	assert (base32.size () == 52);
	i2p::crypto::LocalEncryptionKey keys (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	// Synthetic fields keep this storage test independent of the provider.
	assert (keys.pub.size () != 512 && keys.pub.size () == keys.priv.size ());
	for (size_t i = 0; i < keys.pub.size (); i++) keys.pub[i] = static_cast<uint8_t> (0x40 + i);
	for (size_t i = 0; i < keys.priv.size (); i++) keys.priv[i] = static_cast<uint8_t> (0x80 + i);

	const auto name = base32 + "." + std::to_string (keys.keyType);
	assert (IsValidArtifactName (StorageArtifact::DestinationKeys, name));
	const auto selector = "destinations/" + name + ".dat";
	const auto read = [&]
	{
		return i2p::fs::ReadPrivateLeaf (selector.c_str (), DESTINATION_KEY_LIMIT,
			[] (std::string_view value) { return std::string (value); });
	};
	const auto refused = [&]
	{
		try
		{
			(void)read ();
			return false;
		}
		catch (const std::runtime_error &)
		{
			return true;
		}
	};
	assert (read () == DESTINATION_KEY_ABSENT);
	const auto rejectSelector = [] (const std::string & input, size_t limit)
	{
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (input.c_str (), limit, [&] (std::string_view) { consumed = true; });
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	};
	rejectSelector (selector, DESTINATION_KEY_ABSENT.size () - 1);
	rejectSelector (selector, DESTINATION_KEY_LIMIT + 1);
	rejectSelector ("destinations/" + base32 + ".04.dat", DESTINATION_KEY_LIMIT);
	// Reserved IDs keep their historical opaque write contract. A
	// stored file must never make that name a private read selector.
	const auto reserved = base32 + ".3";
	const std::vector<uint8_t> opaque (96, 42);
	assert (WriteArtifact (StorageArtifact::DestinationKeys, reserved, opaque));
	rejectSelector ("destinations/" + reserved + ".dat", DESTINATION_KEY_LIMIT);
	assert (RemoveArtifact (StorageArtifact::DestinationKeys, reserved));
	std::vector<uint8_t> blob = keys.pub;
	blob.insert (blob.end (), keys.priv.begin (), keys.priv.end ());
	assert (WriteArtifact (StorageArtifact::DestinationKeys, name, blob));

	const auto path = DirectPath (root, StorageArtifact::DestinationKeys, name);
	assert (ReadFile (path) == AsString (blob));
	assert (read () == AsString (blob));
	auto alternate = blob;
	alternate.front () ^= 1;
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, alternate));
	assert (read () == AsString (blob));
#ifndef _WIN32
	// Secret material is written with the private mode the worker uses.
	const auto permissions = fs::status (path).permissions ();
	assert ((permissions
				& (fs::perms::group_read | fs::perms::group_write | fs::perms::others_read | fs::perms::others_write))
		== fs::perms::none);
#endif

	// A delegated write sends the same name and bytes to the writer.
	RecordedWrite write;
	RecordedRemove remove;
	InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, true));
	assert (refused ()); // A missing delegated reader cannot read the direct copy.
	assert (WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (write.called);
	assert (write.kind == StorageArtifact::DestinationKeys);
	assert (write.name == name);
	assert (write.bytes == blob);
	ClearArtifactStorage ();

	// Refusal, a malformed reply and a missing reader after retirement
	// must never expose the existing direct copy.
	std::string answer;
	InstallArtifactStorage ({ }, { },
		[&] (std::string_view leaf, std::span<char> output)
		{
			assert (leaf == selector && output.size () == DESTINATION_KEY_LIMIT);
			std::copy_n (answer.begin (), std::min (answer.size (), output.size ()), output.begin ());
			return answer.size ();
		});
	assert (refused ());
	answer = "DK01";
	assert (refused ());
	answer.assign (63, 's');
	assert (refused ());
	answer.assign (513, 's');
	assert (refused ());
	answer.assign (DESTINATION_KEY_ABSENT);
	assert (read () == DESTINATION_KEY_ABSENT);
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, alternate));
	answer = AsString (alternate);
	assert (read () == answer);
	InitialiseConfig (root, true);
	ClearArtifactStorage ();
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, alternate));
	InitialiseConfig (root, false);
	assert (read () == AsString (blob));

	fs::create_hard_link (path, root / "alias");
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
	assert (fs::remove (root / "alias"));
#ifdef _WIN32
	assert (fs::remove (path));
	CreateLeaseFixture (path, true, std::string (64, 'x'));
	assert (refused ());
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
#else
	fs::permissions (path, fs::perms::group_read, fs::perm_options::add);
	assert (refused ());
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
	assert (fs::remove (path));
	fs::create_symlink ("missing", path);
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
	assert (fs::is_symlink (path));
#endif
	assert (fs::remove (path));
	for (const auto & damaged : { std::string (DESTINATION_KEY_ABSENT), std::string (63, 's'),
			 std::string (65, 's'), std::string (511, 's'), std::string (513, 's') })
	{
		assert (i2p::fs::AtomicWritePrivate (path.string (), damaged));
		assert (refused ());
		assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
		assert (ReadFile (path) == damaged);
	}
	const std::string padded (512, 'p');
	assert (i2p::fs::AtomicWritePrivate (path.string (), padded));
	assert (read () == padded);
	assert (fs::remove (path));
#ifndef _WIN32
	fs::permissions (path.parent_path (), fs::perms::group_write, fs::perm_options::add);
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
	fs::permissions (path.parent_path (), fs::perms::group_write, fs::perm_options::remove);
	assert (WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	fs::rename (path.parent_path (), root / "original");
	fs::create_directory_symlink ("original", path.parent_path ());
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, name));
	assert (ReadFile (root / "original" / path.filename ()) == AsString (blob));
#endif
	assert (fs::remove (path.parent_path ()));
	assert (refused ());
	assert (!WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (!fs::exists (path.parent_path ()));
}

void TestSybilListerDispatch ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	InitialiseConfig (root, false);
	ClearArtifactStorage ();
	i2p::fs::DetectDataDir (root.string (), false);
	std::vector<uint64_t> epochs { 1, 2 };
	bool truncated = true;
	// Direct mode with a missing results directory is an empty success.
	assert (ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	const std::vector<uint8_t> payload { 1, 2, 3 };
	assert (WriteArtifact (StorageArtifact::SybilReport, "sybil-10.txt.gz", payload));
	assert (WriteArtifact (StorageArtifact::SybilReport, "sybil-20.txt.gz", payload));
	assert (ListSybilReports (epochs, truncated));
	assert ((epochs == std::vector<uint64_t> { 20, 10 }) && !truncated);

	RecordedList list;
	list.epochs = { 99, 42 };
	list.truncated = true;
	InstallArtifactStorage ({ }, { }, { }, RecordingLister (list));
	assert (RequiresArtifactStorage ());
	assert (!IsArtifactStorageInstalled ());
	assert (ListSybilReports (epochs, truncated));
	assert (list.called && epochs == list.epochs && truncated);
	// Installed capabilities without their operation fail closed.
	list.result = false;
	assert (!ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	RecordedWrite write;
	RecordedRemove remove;
	assert (!WriteArtifact (StorageArtifact::SybilReport, "sybil-30.txt.gz", payload));
	assert (!RemoveArtifact (StorageArtifact::SybilReport, "sybil-10.txt.gz"));
	std::array<char, 512> privateBytes { };
	assert (
		i2p::data::ReadDelegatedInput ("lease-access", std::span<char> (privateBytes)) == std::optional<size_t> (0));
	// Non-descending lister output is rejected as a corrupt response.
	list.result = true;
	list.epochs = { 10, 20 };
	assert (!ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	ClearArtifactStorage ();
	assert (!RequiresArtifactStorage ());

	InstallArtifactStorage (RecordingWriter (write, true), { }, { });
	assert (!ListSybilReports (epochs, truncated));
	ClearArtifactStorage ();
	InstallArtifactStorage ({ }, RecordingRemover (remove, true), { });
	assert (!ListSybilReports (epochs, truncated));
	ClearArtifactStorage ();
	InstallArtifactStorage ({ }, { }, [] (std::string_view, std::span<char>) { return size_t { 0 }; });
	assert (!ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	ClearArtifactStorage ();
	InitialiseConfig (root, true);
	assert (!ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	InitialiseConfig (root, false);
	assert (ListSybilReports (epochs, truncated));
	assert ((epochs == std::vector<uint64_t> { 20, 10 }) && !truncated);
}

void TestSybilDirectFallback ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	InitialiseConfig (root, false);
	ClearArtifactStorage ();
	i2p::fs::DetectDataDir (root.string (), false);
	for (const char * invalidName : { "../lease-access", "/sybil-analysis/blocklist-sybil.txt",
			 "sybil-analysis//blocklist-sybil.txt", "sybil-analysis/./blocklist-sybil.txt" })
	{
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (invalidName, 512,
				[&] (std::string_view)
				{
					consumed = true;
					return true;
				});
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	}
	const auto sybilDir = root / "sybil-analysis";
	const auto resultsDir = sybilDir / "results";
	const std::vector<uint8_t> payload { 's', 'y', 'b', 'i', 'l', 0, 1 };
	const std::string blocklistLeaf (SYBIL_STORAGE_BLOCKLIST_LEAF);
	const std::string blocklistSelector (SYBIL_STORAGE_BLOCKLIST_SELECTOR);
	const auto blocklistPath = DirectPath (root, StorageArtifact::SybilBlocklist, blocklistLeaf);
	assert (blocklistPath == sybilDir / blocklistLeaf);
	std::vector<uint64_t> epochs { 7 };
	bool truncated = true;
	assert (ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	assert (!WriteArtifact (StorageArtifact::SybilBlocklist, "sybil-1.txt.gz", payload));
	assert (!WriteArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf, { }));
	assert (!WriteArtifact (
		StorageArtifact::SybilBlocklist, blocklistLeaf, std::vector<uint8_t> (SYBIL_STORAGE_BLOCKLIST_MAX + 1, 0x41)));
	assert (!fs::exists (sybilDir));
	assert (WriteArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf, payload));
	assert (ReadFile (blocklistPath) == AsString (payload));
#ifndef _WIN32
	for (const auto & directory : { sybilDir, resultsDir })
	{
		assert (fs::is_directory (directory));
		const auto permissions = fs::status (directory).permissions ();
		assert ((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
	}
	const auto blocklistPermissions = fs::status (blocklistPath).permissions ();
	assert ((blocklistPermissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
	assert (i2p::fs::ReadPrivateLeaf (blocklistSelector.c_str (), SYBIL_STORAGE_BLOCKLIST_MAX,
		[&] (std::string_view input) { return input == AsString (payload); }));
#ifndef _WIN32
	// A non-private leaf or directory must not be removed.
	fs::permissions (blocklistPath, fs::perms::group_read, fs::perm_options::add);
	assert (!RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	assert (fs::exists (blocklistPath));
	fs::permissions (blocklistPath, fs::perms::group_read, fs::perm_options::remove);
	fs::permissions (sybilDir, fs::perms::group_read, fs::perm_options::add);
	assert (!RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	assert (fs::exists (blocklistPath));
	fs::permissions (sybilDir, fs::perms::group_read, fs::perm_options::remove);
#endif
	assert (RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	assert (!fs::exists (blocklistPath));
	assert (RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	assert (i2p::fs::ReadPrivateLeaf (blocklistSelector.c_str (), SYBIL_STORAGE_BLOCKLIST_MAX,
		[&] (std::string_view input) { return input == SYBIL_STORAGE_BLOCKLIST_ABSENT; }));
	{
		assert (i2p::fs::AtomicWritePrivate (blocklistPath.string (), std::string (SYBIL_STORAGE_BLOCKLIST_ABSENT)));
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (blocklistSelector.c_str (), SYBIL_STORAGE_BLOCKLIST_MAX,
				[&] (std::string_view)
				{
					consumed = true;
					return true;
				});
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
		assert (RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	}
	{
		const std::vector<uint8_t> large (70000, 0x5A);
		assert (WriteArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf, large));
		assert (i2p::fs::ReadPrivateLeaf (blocklistSelector.c_str (), large.size (),
			[&] (std::string_view input)
			{
				return input.size () == large.size ()
					&& std::equal (large.begin (), large.end (), input.begin (),
						[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); });
			}));
		assert (RemoveArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf));
	}

	const std::string reportName = "sybil-42.txt.gz";
	const std::string reportSelector = "sybil-analysis/results/" + reportName;
	const auto reportPath = DirectPath (root, StorageArtifact::SybilReport, reportName);
	assert (reportPath == resultsDir / reportName);
	assert (!WriteArtifact (StorageArtifact::SybilReport, "sybil-042.txt.gz", payload));
	assert (!WriteArtifact (StorageArtifact::SybilReport, reportName, { }));
	assert (!WriteArtifact (
		StorageArtifact::SybilReport, reportName, std::vector<uint8_t> (SYBIL_STORAGE_REPORT_MAX + 1, 0x41)));
	assert (WriteArtifact (StorageArtifact::SybilReport, reportName, payload));
	assert (ReadFile (reportPath) == AsString (payload));
	assert (i2p::fs::ReadPrivateLeaf (reportSelector.c_str (), SYBIL_STORAGE_REPORT_MAX,
		[&] (std::string_view input) { return input == AsString (payload); }));
	{
		const std::string missing = "sybil-analysis/results/sybil-43.txt.gz";
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (missing.c_str (), SYBIL_STORAGE_REPORT_MAX,
				[&] (std::string_view)
				{
					consumed = true;
					return true;
				});
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	}
	assert (WriteArtifact (StorageArtifact::SybilReport, "sybil-10.txt.gz", payload));
	assert (WriteArtifact (StorageArtifact::SybilReport, "sybil-100.txt.gz", payload));
	assert (ListSybilReports (epochs, truncated));
	assert ((epochs == std::vector<uint64_t> { 100, 42, 10 }) && !truncated);

#ifndef _WIN32
	// Group-writable parent rejects writes, reads and listing.
	fs::permissions (resultsDir, fs::perms::group_write, fs::perm_options::add);
	assert (!WriteArtifact (StorageArtifact::SybilReport, "sybil-50.txt.gz", payload));
	{
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (reportSelector.c_str (), SYBIL_STORAGE_REPORT_MAX,
				[&] (std::string_view)
				{
					consumed = true;
					return true;
				});
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	}
	epochs = { 7 };
	truncated = true;
	assert (!ListSybilReports (epochs, truncated));
	assert (epochs.empty () && !truncated);
	fs::permissions (resultsDir, fs::perms::group_write, fs::perm_options::remove);
	// Owner-only 0700 is required for writing new children.
	fs::permissions (sybilDir, fs::perms::group_read, fs::perm_options::add);
	assert (!WriteArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf, payload));
	fs::permissions (sybilDir, fs::perms::group_read, fs::perm_options::remove);
	if (::geteuid () == 0 && ::chown (sybilDir.c_str (), 12345, static_cast<gid_t> (-1)) == 0)
	{
		assert (!WriteArtifact (StorageArtifact::SybilBlocklist, blocklistLeaf, payload));
		assert (!RemoveArtifact (StorageArtifact::SybilReport, reportName));
		assert (::chown (sybilDir.c_str (), 0, static_cast<gid_t> (-1)) == 0);
	}
	// Symlinked parents are refused by writes, reads, removal and listing.
	fs::rename (sybilDir, root / "sybil-held");
	fs::create_directory_symlink (root / "sybil-held", sybilDir);
	assert (!WriteArtifact (StorageArtifact::SybilReport, "sybil-50.txt.gz", payload));
	assert (!RemoveArtifact (StorageArtifact::SybilReport, reportName));
	{
		bool consumed = false;
		try
		{
			i2p::fs::ReadPrivateLeaf (reportSelector.c_str (), SYBIL_STORAGE_REPORT_MAX,
				[&] (std::string_view)
				{
					consumed = true;
					return true;
				});
			assert (false);
		}
		catch (const std::runtime_error &)
		{
		}
		assert (!consumed);
	}
	epochs = { 7 };
	truncated = true;
	assert (!ListSybilReports (epochs, truncated));
	fs::remove (sybilDir);
	fs::rename (root / "sybil-held", sybilDir);
#endif

	// Invalid, unsafe and noncanonical report entries are ignored.
	assert (fs::create_directory (resultsDir / "sybil-9.txt.gz"));
	{
		std::ofstream empty (resultsDir / "sybil-8.txt.gz", std::ios::binary);
		assert (empty);
	}
	{
		std::ofstream other (resultsDir / "not-a-report.txt", std::ios::binary);
		other.put ('x');
	}
	const auto outside = root / "outside-report.txt.gz";
	assert (i2p::fs::AtomicWritePrivate (outside.string (), "outside"));
	fs::create_hard_link (outside, resultsDir / "sybil-7.txt.gz");
#ifndef _WIN32
	{
		std::ofstream loose (resultsDir / "sybil-5.txt.gz", std::ios::binary);
		loose.put ('x');
	}
	fs::permissions (resultsDir / "sybil-5.txt.gz", fs::perms::group_read, fs::perm_options::add);
	fs::create_symlink (outside, resultsDir / "sybil-6.txt.gz");
#endif
	assert (ListSybilReports (epochs, truncated));
	assert ((epochs == std::vector<uint64_t> { 100, 42, 10 }) && !truncated);
	fs::remove_all (resultsDir / "sybil-9.txt.gz");
	fs::remove (resultsDir / "sybil-8.txt.gz");
	fs::remove (resultsDir / "not-a-report.txt");
	fs::remove (resultsDir / "sybil-7.txt.gz");
	fs::remove (outside);
#ifndef _WIN32
	fs::remove (resultsDir / "sybil-5.txt.gz");
	fs::remove (resultsDir / "sybil-6.txt.gz");
#endif

	assert (RemoveArtifact (StorageArtifact::SybilReport, reportName));
	assert (!fs::exists (reportPath));
	assert (RemoveArtifact (StorageArtifact::SybilReport, reportName));
#ifndef _WIN32
	fs::create_symlink (outside, reportPath);
	assert (!RemoveArtifact (StorageArtifact::SybilReport, reportName));
	assert (fs::is_symlink (reportPath));
	fs::remove (reportPath);
#endif
	{
		std::ofstream file (reportPath, std::ios::binary);
		file.put ('x');
	}
#ifndef _WIN32
	fs::permissions (reportPath, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
#endif
	fs::create_hard_link (reportPath, root / "report-alias");
	assert (!RemoveArtifact (StorageArtifact::SybilReport, reportName));
	assert (fs::remove (root / "report-alias"));
	assert (RemoveArtifact (StorageArtifact::SybilReport, reportName));
	fs::create_directory (reportPath);
	assert (!RemoveArtifact (StorageArtifact::SybilReport, reportName));
	assert (fs::is_directory (reportPath));
	fs::remove (reportPath);

	// More than the 1024-entry cap returns the newest entries and marks
	// truncation.
	fs::remove_all (sybilDir);
	assert (WriteArtifact (StorageArtifact::SybilReport, "sybil-1.txt.gz", payload));
	for (uint64_t epoch = 2; epoch <= 1025; ++epoch)
	{
		const auto path = resultsDir / FormatSybilStorageReportName (epoch);
		std::ofstream out (path, std::ios::binary);
		assert (out);
		out.put ('x');
		out.close ();
#ifndef _WIN32
		fs::permissions (path, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
#endif
	}
	assert (ListSybilReports (epochs, truncated));
	assert (truncated);
	assert (epochs.size () == SYBIL_STORAGE_REPORT_LIST_LIMIT);
	assert (epochs.front () == 1025 && epochs.back () == 2);
}

void TestBlindCacheArtifact ()
{
	const i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	InitialiseConfig (root, false);
	ClearArtifactStorage ();
	i2p::fs::DetectDataDir (root.string (), false);
	const std::string leaf (BLIND_CACHE_STORAGE_LEAF);
	const auto path = root / leaf;
	std::vector<uint8_t> payload (20000);
	for (size_t i = 0; i < payload.size (); ++i) payload[i] = static_cast<uint8_t> (i);
	std::vector<uint8_t> readBytes;

	// Missing direct leaf is absence; invalid or oversize writes never
	// create a file.
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Absent);
	assert (readBytes.empty () && !fs::exists (path));
	const std::vector<uint8_t> emptyPayload;
	const std::vector<uint8_t> oversizePayload (BLIND_CACHE_STORAGE_MAX + 1, 0x5a);
	assert (!WriteArtifact (StorageArtifact::BlindCacheFile, leaf, emptyPayload));
	assert (!WriteArtifact (StorageArtifact::BlindCacheFile, leaf, oversizePayload));
	assert (!fs::exists (path));
	assert (WriteArtifact (StorageArtifact::BlindCacheFile, leaf, payload));
#ifndef _WIN32
	const auto permissions = fs::status (path).permissions ();
	assert ((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Loaded);
	assert (readBytes == payload);
	readBytes.clear ();

	// A stored absence marker cannot spoof a missing leaf.
	assert (i2p::fs::AtomicWritePrivate (path.string (), std::string (BLIND_CACHE_STORAGE_ABSENT)));
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (readBytes.empty ());
	assert (fs::remove (path));

	// Symlink, hardlink, loose mode and oversize targets fail closed.
#ifndef _WIN32
	fs::create_symlink ("absent", path);
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (fs::remove (path));
#endif
	assert (i2p::fs::AtomicWritePrivate (
		path.string (), std::string_view (reinterpret_cast<const char *> (payload.data ()), payload.size ())));
	fs::create_hard_link (path, root / "blindcache-alias");
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (!RemoveArtifact (StorageArtifact::BlindCacheFile, leaf));
	assert (fs::exists (path));
	assert (fs::remove (root / "blindcache-alias"));
	assert (RemoveArtifact (StorageArtifact::BlindCacheFile, leaf));
	assert (!fs::exists (path));
	assert (WriteArtifact (StorageArtifact::BlindCacheFile, leaf, payload));
#ifndef _WIN32
	fs::permissions (path, fs::perms::group_read, fs::perm_options::add);
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	fs::permissions (path, fs::perms::group_read, fs::perm_options::remove);
#endif
	assert (fs::remove (path));
	assert (i2p::fs::AtomicWritePrivate (path.string (), std::string (BLIND_CACHE_STORAGE_MAX + 1, 'x')));
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (readBytes.empty ());
	assert (fs::remove (path));

	// Delegated reader: marker means absent, bytes load, refusal errors.
	RecordedWrite write;
	RecordedRemove remove;
	bool markerRead = true;
	bool denyRead = false;
	std::vector<uint8_t> delegatedBytes = payload;
	InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, true),
		[&] (std::string_view selector, std::span<char> output) -> size_t
		{
			assert (selector == BLIND_CACHE_STORAGE_SELECTOR);
			if (denyRead) return 0;
			if (markerRead)
			{
				const auto marker = BLIND_CACHE_STORAGE_ABSENT;
				if (output.size () < marker.size ()) return 0;
				memcpy (output.data (), marker.data (), marker.size ());
				return marker.size ();
			}
			if (delegatedBytes.empty () || delegatedBytes.size () > output.size ()) return 0;
			memcpy (output.data (), delegatedBytes.data (), delegatedBytes.size ());
			return delegatedBytes.size ();
		});
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Absent);
	assert (readBytes.empty ());
	markerRead = false;
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Loaded);
	assert (readBytes == payload);
	denyRead = true;
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (readBytes.empty ());
	ClearArtifactStorage ();

	// An installed capability without its private reader fails closed
	// and never reads the direct file that exists beside it.
	assert (i2p::fs::AtomicWritePrivate (path.string (), "direct-bytes"));
	InstallArtifactStorage (RecordingWriter (write, true), { });
	assert (ReadBlindCacheStorage (readBytes) == BlindCacheStorageReadStatus::Error);
	assert (readBytes.empty ());
	ClearArtifactStorage ();
	assert (fs::remove (path));
}
}

int main ()
{
	using i2p::util::NetworkPlan;
	const auto plan = NetworkPlan::Parse ("0/128/64/256/2/3/3/4");
	assert (plan && NetworkPlan::Parse (plan->Encode ()) == plan);
	using i2p::util::NetworkPlanHistory;
	auto scheduled = *plan;
	scheduled.revision = 1;
	scheduled.values[1] = 128;
	const NetworkPlanHistory history { scheduled, plan };
	assert (NetworkPlanHistory::Parse (history.Encode ()) == history);
	const auto legacy = NetworkPlanHistory::Parse (scheduled.Encode ());
	assert (legacy && !legacy->previous && legacy->pending == scheduled);
	assert (!NetworkPlanHistory::Parse (scheduled.Encode () + "|" + scheduled.Encode ()));
	assert (!NetworkPlanHistory::Parse (history.Encode () + "|"));
	assert (!NetworkPlanHistory::Parse (plan->Encode ()));
	assert (!NetworkPlan::Parse ("0/128/64/256/0/3/3/4"));
	assert (!NetworkPlan::Parse ("0/128/64/256/8/3/3/4"));
	assert (!NetworkPlan::Parse ("0/128/64/256/2/3/3/4/1"));
	assert (!NetworkPlan::Parse ("0/128/64/256/2/3/03/4"));
	assert (NetworkPlan::Recommend (100) == 80 && !NetworkPlan::Recommend (0));
	assert (!i2p::data::ValidArtifactSize (i2p::data::StorageArtifact::NetworkPlan, "network-plan-v1", 129));
	TestCapabilityInvariant ();
#ifndef _WIN32
	TestDirectorySyncPolicy ();
#endif
	TestNameFormats ();
	TestWriterReceivesArtifact ();
	TestNoFallbackOnWriterFailure ();
	TestDirectFallback ();
	TestDestinationKeyArtifact ();
	TestSybilListerDispatch ();
	TestSybilDirectFallback ();
	TestBlindCacheArtifact ();
	return 0;
}

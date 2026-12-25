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

#include <cassert>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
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
#ifdef _WIN32
#include <sddl.h>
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

fs::path MakeRoot (const char * tag)
{
	const auto root = fs::temp_directory_path ()
		/ (std::string ("openi2pd-artifact-") + tag + "-"
			+ std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	fs::create_directories (root);
	return root;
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
	case StorageArtifact::NetworkPlan:
	case StorageArtifact::Subscriptions: return root / name;
	}
	return { };
}

// The direct backend never creates shard directories; the daemon's
// storage
// classes do, so the fixture prepares them.
void PrepareDirectRoot (const fs::path & root, StorageArtifact kind, const std::string & name)
{
	fs::create_directories (DirectPath (root, kind, name).parent_path ());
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
	assert (ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd",
		I2P_CONTROL_CREDENTIAL_MAX));
	assert (!ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd", 0));
	assert (!ValidArtifactSize (StorageArtifact::I2PControlCredential, "i2pcontrol.passwd",
		I2P_CONTROL_CREDENTIAL_MAX + 1));
	// Unknown kinds and names are rejected by every authority.
	assert (UsesArtifactChunks (StorageArtifact::I2PControlCredential));
	assert (StorageArtifactName (StorageArtifact::I2PControlCredential) != nullptr);
	assert (StorageArtifactName (static_cast<StorageArtifact> (15)) == nullptr);
	assert (!IsValidArtifactName (static_cast<StorageArtifact> (15), "i2pcontrol.passwd"));
	assert (!ValidArtifactSize (static_cast<StorageArtifact> (15), "i2pcontrol.passwd", 1));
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
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt",
		MERGE_CONFLICTS_HEADER.size () - 1));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt",
		MERGE_CONFLICTS_HEADER.size ()));
	assert (ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt", MERGE_CONFLICTS_LIMIT));
	assert (!ValidArtifactSize (StorageArtifact::AddressBookState, "merge-conflicts.txt",
		MERGE_CONFLICTS_LIMIT + 1));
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
	const auto root = MakeRoot ("writer");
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

	ClearArtifactStorage ();
	assert (!IsArtifactStorageInstalled ());
	fs::remove_all (root);
}

#ifdef _WIN32
// Set the token user explicitly. An elevated default owner can
// instead be Administrators. This file contains only public text.
void CreateLeaseFixture (const fs::path & leaf, bool shared)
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
	const auto acl = L"O:" + std::wstring (sid) + L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)"
		+ (shared ? L"(A;;FR;;;WD)" : L"");
	LocalFree (sid);
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	assert (ConvertStringSecurityDescriptorToSecurityDescriptorW (
		acl.c_str (), SDDL_REVISION_1, &descriptor, nullptr));
	SECURITY_ATTRIBUTES attrs { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
	HANDLE output = CreateFileW (leaf.c_str (), GENERIC_WRITE, 0, &attrs,
		CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	LocalFree (descriptor);
	assert (output != INVALID_HANDLE_VALUE);
	DWORD written = 0;
	assert (WriteFile (output, "fixture", 7, &written, nullptr) && written == 7);
	assert (CloseHandle (output));
}
#endif

void TestNoFallbackOnWriterFailure ()
{
	const auto root = MakeRoot ("nofallback");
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
		catch (const std::runtime_error &) {}
		assert (!consumed);
	};
	refused ();
	for (const size_t count : { size_t { 0 }, size_t { 513 } })
	{
		bool called = false;
		InstallArtifactStorage ({}, {}, [&] (std::string_view, std::span<char>)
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
	assert (i2p::fs::ReadPrivateLeaf ("lease-access", 512,
		[] (std::string_view input) { return input == "fixture"; }));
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
	fs::remove_all (root);
}

void TestDirectFallback ()
{
	const auto root = MakeRoot ("direct");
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
		assert ((permissions
					& (fs::perms::group_read | fs::perms::group_write | fs::perms::others_read
						| fs::perms::others_write))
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
		assert (!WriteArtifact (kind, leaf,
			std::vector<uint8_t> (MERGE_CONFLICTS_LIMIT + 1, 0x45)));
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

	// No staging leftovers: the atomic writers replace in place.
	size_t leaves = 0;
	for (const auto & entry : fs::recursive_directory_iterator (root))
		if (entry.is_regular_file () && entry.path ().extension () != ".conf") leaves++;
	assert (leaves == 0);
	fs::remove_all (root);
}

// Destination key persistence: "<b32 identity>.<decimal keyType>"
// carrying exactly pub||priv, which is what the unchanged loader in
// Destination.cpp reads back.
void TestDestinationKeyArtifact ()
{
	const auto root = MakeRoot ("destkeys");
	InitialiseConfig (root, false);
	ClearArtifactStorage ();
	i2p::fs::DetectDataDir (root.string (), false);
	fs::create_directories (root / "destinations");

	const auto ident = MakeIdent (0x34);
	const auto base32 = ident.ToBase32 ();
	assert (base32.size () == 52);
	i2p::crypto::LocalEncryptionKey keys (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	// A deterministic pair keeps the test independent of the crypto
	// provider:
	// only the storage layout is under test. The size must not be 512,
	// because
	// that length selects the ElGamal pub||priv branch in the loader.
	assert (keys.pub.size () != 512 && keys.pub.size () == keys.priv.size ());
	for (size_t i = 0; i < keys.pub.size (); i++) keys.pub[i] = static_cast<uint8_t> (0x40 + i);
	for (size_t i = 0; i < keys.priv.size (); i++) keys.priv[i] = static_cast<uint8_t> (0x80 + i);

	const auto name = base32 + "." + std::to_string (keys.keyType);
	assert (IsValidArtifactName (StorageArtifact::DestinationKeys, name));
	std::vector<uint8_t> blob = keys.pub;
	blob.insert (blob.end (), keys.priv.begin (), keys.priv.end ());
	assert (WriteArtifact (StorageArtifact::DestinationKeys, name, blob));

	const auto path = DirectPath (root, StorageArtifact::DestinationKeys, name);
	assert (ReadFile (path) == AsString (blob));
#ifndef _WIN32
	// Secret material is written with the private mode the worker uses.
	const auto permissions = fs::status (path).permissions ();
	assert ((permissions
				& (fs::perms::group_read | fs::perms::group_write | fs::perms::others_read | fs::perms::others_write))
		== fs::perms::none);
#endif

	// The loader reads pub and priv at their exact sizes from the same
	// file.
	{
		std::ifstream input (path, std::ifstream::binary);
		std::vector<uint8_t> pub (keys.pub.size ()), priv (keys.priv.size ());
		input.read (reinterpret_cast<char *> (pub.data ()), static_cast<std::streamsize> (pub.size ()));
		input.read (reinterpret_cast<char *> (priv.data ()), static_cast<std::streamsize> (priv.size ()));
		assert (input);
		assert (pub == keys.pub);
		assert (priv == keys.priv);
	}

	// A delegated write sends the same name and bytes to the writer.
	RecordedWrite write;
	RecordedRemove remove;
	InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, true));
	assert (WriteArtifact (StorageArtifact::DestinationKeys, name, blob));
	assert (write.called);
	assert (write.kind == StorageArtifact::DestinationKeys);
	assert (write.name == name);
	assert (write.bytes == blob);
	ClearArtifactStorage ();

	fs::remove_all (root);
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
	TestNameFormats ();
	TestWriterReceivesArtifact ();
	TestNoFallbackOnWriterFailure ();
	TestDirectFallback ();
	TestDestinationKeyArtifact ();
	return 0;
}

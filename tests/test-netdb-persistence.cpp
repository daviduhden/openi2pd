/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: netDb RouterInfo persistence.
 *
 * Checks the cache-file naming policy (exact identity-hash binding,
 * staged leftovers skipped), failed directory enumeration, single-link
 * file removal, the atomic no-follow replacement of a
 * cached RouterInfo, and the bounded final persistence pass in
 * NetDb::Stop(). Uses private temporary storage and synthetic peers.
 *
 */

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <list>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "Base.h"
#include "FS.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "NetDb.hpp"
#include "PersistentStorage.h"
#include "PrivateInput.h"
#include "Profiling.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TemporaryDirectory.h"

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void CheckReceipt (const std::shared_ptr<data::RouterInfo> & snapshot,
		const std::shared_ptr<data::RouterInfo> & older, const std::shared_ptr<data::RouterInfo> & newer)
	{
		RouterContext local;
		RouterContext::PublishAttempt attempt { local };
		attempt.snapshot = snapshot;
		// No second floodfill is available in this empty netDb.
		assert (!local.SendVerification (attempt, false));
		assert (!local.m_Receipt.Load ());
		auto receipt = std::make_shared<RouterContext::VerificationReceipt> ();
		// Inert paths stand in for two different tunnel instances.
		auto path = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		receipt->path = path;
		receipt->snapshot = snapshot;
		receipt->deadline = std::chrono::steady_clock::time_point::max ();
		local.m_Receipt.Store (receipt);
		auto reply = CreateDatabaseStoreMsg (snapshot, 0);
		assert (reply);
		local.ObservePublication (*reply);
		assert (!receipt->observed.load ());
		reply->from = std::make_shared<tunnel::ZeroHopsInboundTunnel> ();
		local.ObservePublication (*reply);
		assert (!receipt->observed.load ());
		auto stale = CreateDatabaseStoreMsg (older, 0);
		assert (stale);
		stale->from = path;
		local.ObservePublication (*stale);
		assert (!receipt->observed.load ());
		reply->from = path;
		local.ObservePublication (*reply);
		assert (receipt->observed.exchange (false));
		reply = CreateDatabaseStoreMsg (newer, 0);
		assert (reply);
		reply->from = path;
		local.ObservePublication (*reply);
		assert (receipt->observed.exchange (false));
		auto bytes = newer->GetSharedBuffer ();
		assert (bytes && bytes->GetBufferLen ());
		bytes->at (bytes->GetBufferLen () - 1) ^= 1;
		auto forged = CreateDatabaseStoreMsg (newer, 0);
		assert (forged);
		forged->from = path;
		local.ObservePublication (*forged);
		assert (!receipt->observed.load ());
		receipt->deadline = std::chrono::steady_clock::time_point::min ();
		local.ObservePublication (*reply);
		assert (!receipt->observed.load ());
		receipt->deadline = std::chrono::steady_clock::time_point::max ();
		local.RetireVerification ();
		local.ObservePublication (*reply);
		assert (!receipt->observed.load ());
	}
};
}

namespace i2p::data
{
// The friend declared by NetDb; only deterministic storage/admission
// helpers.
struct NetDbLifecycleTestAccess
{
	static bool PrepareStorage (NetDb & database, std::vector<std::string> & files)
	{
		return database.PrepareRouterInfoStorage (files);
	}

	static void InitStorage (NetDb & database, const std::string & root)
	{
		std::lock_guard lock (database.m_StorageMutex);
		database.m_Storage.SetPlace (root);
		assert (database.m_Storage.Init (i2p::data::GetBase64SubstitutionTable ()));
	}
	static bool Load (NetDb & database, const std::vector<std::string> & files)
	{
		return database.Load (files);
	}
	static std::shared_ptr<RouterInfo> Stored (NetDb & database, const IdentHash & ident)
	{
		return database.FindStoredRouter (ident);
	}
	static void Insert (NetDb & database, const std::shared_ptr<RouterInfo> & router)
	{
		std::lock_guard lock (database.m_RouterInfosMutex);
		database.m_RouterInfos.emplace (router->GetIdentHash (), router);
	}
	static std::string Path (NetDb & database, const std::string & ident)
	{
		std::lock_guard lock (database.m_StorageMutex);
		return database.m_Storage.Path (ident);
	}
	static void Persist (NetDb & database, const std::shared_ptr<RouterInfo> & source, std::list<std::string> remove)
	{
		std::list<NetDb::RouterInfoWrite> writes;
		if (source) writes.emplace_back (database, source, source->CopyBuffer ());
		database.PersistRouters (std::move (writes), std::move (remove));
	}
	static void CheckRemoval (NetDb & database, const std::shared_ptr<RouterInfo> & old,
		const std::shared_ptr<RouterInfo> & current)
	{
		const auto & key = current->GetIdentHash ();
		size_t lost = 0;
		std::list<std::string> removals;
		database.m_Floodfills.Insert (current);
		assert (database.GetNumFloodfills () == 1);
		old->SetUnreachable (true);
		assert (!database.RemoveUnreachable (old, lost, removals));
		assert (!database.RemoveUnreachable (current, lost, removals));
		assert (database.GetNumFloodfills () == 1 && Stored (database, key) == current);
		assert (removals.empty () && !lost);
		current->SetUnreachable (true);
		// A stale disk removal must protect even a successor that
		// has since become unreachable in its own right.
		Persist (database, { }, { key.ToBase64 () });
		assert (database.RemoveUnreachable (current, lost, removals));
		assert (!database.GetNumFloodfills () && !Stored (database, key));
		assert (!database.RemoveUnreachable (current, lost, removals));
		assert (lost == 1 && removals.size () == 1 && removals.front () == key.ToBase64 ());
	}
	static void SaveAndDrain (NetDb & database)
	{
		database.SaveUpdated ();
		assert (database.m_PersistingRouters.valid ());
		database.m_PersistingRouters.get ();
	}
	static_assert (NetDb::RemainingAfterRemoval (5, 2) == 3);
	static_assert (NetDb::RemainingAfterRemoval (5, 5) == 0);
	static_assert (NetDb::RemainingAfterRemoval (5, 6) == 0);
	static_assert (NetDb::RemainingAfterRemoval (0, 1) == 0);
	static void StartBlindingCache (NetDb & database) { database.StartBlindingCachePersistence (); }
	static bool PersistBlindingCache (NetDb & database) { return database.PersistBlindingCacheIfDirty (); }
	static bool BlindingCacheActive (const NetDb & database) { return database.m_BlindCachePersistenceActive; }
	static bool BlindingCacheWriteSuppressed (const NetDb & database) { return database.m_BlindCacheWriteSuppressed; }
	static uint64_t BlindingCachePersistedRevision (const NetDb & database)
	{
		return database.m_BlindCachePersistedRevision;
	}
	static uint64_t BlindingCacheRevision (const NetDb & database) { return database.m_BlindCache.StateRevision (); }
};
}

namespace
{
using namespace i2p;
using namespace i2p::data;

void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	uint8_t encoded[8];
	htobe64buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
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

std::vector<uint8_t> BuildRouterInfo (const PrivateKeys & keys, uint64_t published)
{
	std::vector<uint8_t> body;
	AppendBe64 (body, published);
	body.push_back (0); // zero addresses
	body.push_back (0); // zero peer hashes

	std::string properties;
	AppendParam (properties, "caps", "O");
	AppendParam (properties, "netId", std::to_string (i2p::context.GetNetID ()));
	AppendParam (properties, "router.version", "2.14.0");
	AppendBe16 (body, static_cast<uint16_t> (properties.size ()));
	body.insert (body.end (), properties.begin (), properties.end ());

	std::vector<uint8_t> buffer;
	auto identity = keys.GetPublic ();
	assert (identity);
	const auto identityOffset = buffer.size ();
	buffer.resize (identityOffset + identity->GetFullLen ());
	assert (identity->ToBuffer (buffer.data () + identityOffset, identity->GetFullLen ()) == identity->GetFullLen ());
	buffer.insert (buffer.end (), body.begin (), body.end ());

	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	assert (!signature.empty () && keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ()));
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

std::string ReadFile (const std::filesystem::path & path)
{
	std::ifstream input (path, std::ifstream::binary);
	std::string contents;
	contents.assign (std::istreambuf_iterator<char> (input), std::istreambuf_iterator<char> ());
	return contents;
}

void TestShardIdentity ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::HashedStorage store ("netDb", "r", "routerInfo-", "dat");
	store.SetPlace (root.string ());
	IdentHash identity;
	identity.Fill (0x6d);
	const auto name = identity.ToBase64 ();
	assert (name.front () == 'b');
	const std::filesystem::path expected (store.Path (name));
	const auto base = expected.parent_path ().parent_path ();
	const auto first = base / "rB";
	assert (std::filesystem::create_directories (first));
	const bool distinct = std::filesystem::create_directory (base / "rb");
	const auto alternate = first / expected.filename ();
	assert (store.MatchesPath (expected, name));
#if defined(_WIN32) || defined(__APPLE__)
	// Creating a second shard succeeds on case-sensitive directories.
	assert (store.MatchesPath (alternate, name) == !distinct);
	// Directory enumeration returns the spelling used at creation.
	// A shared shard must yield exactly one removable cache entry.
	std::ofstream (expected) << "fixture";
	std::vector<std::string> files;
	assert (store.Traverse (files) && files.size () == 1);
	assert (store.MatchesPath (files.front (), name));
	assert (store.Remove (name) && !store.Remove (name));
#else
	(void)distinct;
	assert (!store.MatchesPath (alternate, name));
#endif
	auto changed = name;
	changed.front () = 'B';
	assert (!store.MatchesPath (first / ("routerInfo-" + changed + ".dat"), name));
	assert (!store.MatchesPath (base / "RB" / expected.filename (), name));
	assert (!store.MatchesPath (root / "NetDb" / "rB" / expected.filename (), name));
	assert (!store.MatchesPath (base / "rA" / expected.filename (), name));
	assert (!store.MatchesPath (alternate, ""));
#ifdef __APPLE__
	// Even a link to the same directory is not a shared shard.
	assert (std::filesystem::remove (first));
	const auto target = distinct ? expected.parent_path () : base / "redirected";
	if (!distinct) assert (std::filesystem::create_directory (target));
	std::filesystem::create_directory_symlink (target, first);
	assert (!store.MatchesPath (alternate, name));
	files.clear ();
	assert (!store.Traverse (files) && files.empty ());
#endif
}

void TestStorageFailures ()
{
	using i2p::fs::FileRemoval;
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	i2p::fs::HashedStorage store ("netDb", "r", "routerInfo-", "dat");
	store.SetPlace (root.string ());
	const auto cache = root / "netDb";
	std::vector<std::string> files { "earlier snapshot" };
	NetDb database;

	// A delegated inventory cannot create a missing root or turn
	// an unreadable root into a successful empty startup snapshot.
	unsigned removals = 0;
	InstallArtifactStorage ({ },
		[&] (StorageArtifact, std::string_view)
		{
			++removals;
			return false;
		});
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (!std::filesystem::exists (cache));
	std::ofstream (cache) << "wrong type";
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (files.size () == 1 && files.front () == "earlier snapshot");
	assert (ReadFile (cache) == "wrong type");
	assert (std::filesystem::remove (cache));
	assert (std::filesystem::create_directory (cache));
	assert (NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (std::filesystem::is_empty (cache) && !removals);
	const auto shard = cache / "rA";
	std::ofstream (cache / "unrelated") << "ignored";
	std::ofstream (shard) << "blocked worker shard";
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (files.size () == 1 && files.front () == "earlier snapshot");
	assert (ReadFile (shard) == "blocked worker shard" && !removals);
	assert (std::filesystem::remove (shard));
	assert (std::filesystem::remove (cache / "unrelated"));
#ifndef _WIN32
	const auto redirected = root / "redirected";
	assert (std::filesystem::create_directory (redirected));
	std::filesystem::create_directory_symlink (redirected, shard);
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (std::filesystem::is_symlink (shard) && std::filesystem::is_empty (redirected));
	assert (std::filesystem::remove (shard));
#endif
	ClearArtifactStorage ();

	IdentHash identity;
	identity.Fill (0);
	const auto name = identity.ToBase64 ();
	const std::filesystem::path leaf (store.Path (name));
	std::ofstream (leaf.parent_path ()) << "blocked shard";
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (ReadFile (leaf.parent_path ()) == "blocked shard");
	assert (std::filesystem::remove (leaf.parent_path ()));
	assert (std::filesystem::create_directory (leaf.parent_path ()));
	assert (i2p::fs::RemoveRegularFile (leaf.string ()) == FileRemoval::Missing);
	assert (!store.Remove (name));
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (std::filesystem::create_directory (leaf));
	assert (!store.Remove (name));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (std::filesystem::is_directory (leaf));
	assert (std::filesystem::remove (leaf));

	const auto outside = root / "keep";
	std::ofstream (outside) << "unrelated";
	std::array<uint8_t, 16> bytes { };
	const auto absent = i2p::fs::ReadCacheFile (leaf.string (), bytes);
	assert (absent && *absent == 0);
#ifndef _WIN32
	std::filesystem::create_symlink (outside, leaf);
	assert (store.Traverse (files) && files.size () == 1);
	assert (!i2p::fs::ReadCacheFile (leaf.string (), bytes));
	assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (std::filesystem::is_symlink (leaf));
	assert (std::filesystem::remove (leaf));
	std::filesystem::create_hard_link (outside, leaf);
	assert (!store.Remove (name));
	assert (!i2p::fs::ReadCacheFile (leaf.string (), bytes));
	assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (std::filesystem::remove (leaf));
#endif
	assert (ReadFile (outside) == "unrelated");
	std::ofstream (leaf) << "cached";
	assert (!i2p::fs::ReadCacheFile (leaf.string (), std::span (bytes).first<5> ()));
	const auto exact = i2p::fs::ReadCacheFile (leaf.string (), std::span (bytes).first<6> ());
	assert (exact && *exact == 6 && !std::memcmp (bytes.data (), "cached", 6));
	const auto truncatedPath = leaf.string () + '\0' + "suffix";
	assert (!i2p::fs::ReadCacheFile (truncatedPath, bytes));
	assert (i2p::fs::StorageEntryType (truncatedPath) == std::filesystem::file_type::none);
	const auto refused = [] (auto read)
	{
		try
		{
			read ();
			return false;
		}
		catch (const std::runtime_error &)
		{
			return true;
		}
	};
	assert (refused ([&] { i2p::fs::ReadRouterKeyFile (truncatedPath, bytes); }));
	assert (refused ([&] { i2p::fs::ReadRouterKeyFile ({ }, bytes); }));
	assert (!i2p::fs::AtomicWrite (truncatedPath, "must not replace cached data"));
	assert (i2p::fs::RemoveRegularFile (truncatedPath) == FileRemoval::Error);

	// No operation may create a root or use a different existing
	// directory by passing a truncated name to a native API.
	const auto missing = root / "would-create";
	i2p::fs::DetectDataDir (missing.string () + '\0' + "suffix", false);
	i2p::fs::DataDirectoryLock invalidLock;
	assert (!invalidLock.Acquire () && !std::filesystem::exists (missing));
	std::vector<uint8_t> blindCache { 1 };
	assert (ReadBlindCacheStorage (blindCache) == BlindCacheStorageReadStatus::Error && blindCache.empty ());

	i2p::fs::DetectDataDir (root.string (), false);
	assert (std::filesystem::create_directory (root / "destinations", root));
	const auto keyName = identity.ToBase32 () + ".4";
	const auto selector = "destinations/" + keyName + ".dat";
	const std::array<uint8_t, 64> synthetic { };
	assert (WriteArtifact (StorageArtifact::DestinationKeys, keyName, synthetic));
	const auto readKey = [&]
	{
		return i2p::fs::ReadPrivateLeaf (
			selector.c_str (), DESTINATION_KEY_LIMIT, [] (std::string_view contents) { return contents.size (); });
	};
	assert (readKey () == synthetic.size ());
	i2p::fs::DetectDataDir (root.string () + '\0' + "suffix", false);
	assert (!i2p::fs::Init ());
	assert (refused (readKey));
	assert (!RemoveArtifact (StorageArtifact::DestinationKeys, keyName));
	std::vector<uint64_t> epochs { 1 };
	bool truncated = true;
	assert (!ListSybilReports (epochs, truncated) && epochs.empty () && !truncated);
	assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (!NetDbLifecycleTestAccess::PrepareStorage (database, files));
	i2p::fs::DetectDataDir (root.string (), false);
	assert (readKey () == synthetic.size ());
	assert (RemoveArtifact (StorageArtifact::DestinationKeys, keyName));
	assert (ReadFile (leaf) == "cached");
#ifdef _WIN32
	const auto held = CreateFileW (leaf.c_str (), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	assert (held != INVALID_HANDLE_VALUE);
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (CloseHandle (held));
#else
	if (::geteuid () != 0)
	{
		using Perms = std::filesystem::perms;
		std::filesystem::permissions (shard, Perms::none);
		assert (!store.Traverse (files) && files.size () == 1);
		assert (!i2p::fs::ReadCacheFile (leaf.string (), bytes));
		std::filesystem::permissions (shard, Perms::owner_read | Perms::owner_exec);
		assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
		std::filesystem::permissions (shard, Perms::owner_all);
	}
	const auto original = root / "original";
	std::filesystem::rename (cache, original);
	std::filesystem::create_directory_symlink (original, cache);
	assert (!store.Remove (name) && !store.Traverse (files));
	assert (!i2p::fs::ReadCacheFile (leaf.string (), bytes));
	assert (!WriteArtifact (StorageArtifact::RouterInfoCache, name, bytes));
	assert (!RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (std::filesystem::remove (cache));
	std::filesystem::rename (original, cache);
	const auto book = root / "addressbook";
	std::filesystem::create_directory_symlink (redirected, book);
	std::ofstream (redirected / "addresses.csv") << "keep";
	assert (!WriteArtifact (StorageArtifact::AddressBookState, "addresses.csv", bytes));
	assert (!RemoveArtifact (StorageArtifact::AddressBookState, "addresses.csv"));
	assert (ReadFile (redirected / "addresses.csv") == "keep");
	assert (std::filesystem::remove (book));
#endif
	assert (ReadFile (leaf) == "cached");
	const auto nested = leaf.parent_path () / "nested";
	assert (std::filesystem::create_directory (nested));
	std::ofstream (nested / "ignored") << "ignored";
	assert (store.Traverse (files));
	assert (files.size () == 2 && files.front () == "earlier snapshot" && std::filesystem::path (files.back ()) == leaf);

	// A visitor can throw the same exception type as path conversion.
	// The walk must leave that failure under the visitor's control.
	bool propagated = false;
	try
	{
		(void)store.Iterate (
			[] (const std::string &) { throw std::system_error (std::make_error_code (std::errc::io_error)); });
	}
	catch (const std::system_error & error)
	{
		propagated = error.code () == std::errc::io_error;
	}
	assert (propagated);
	assert (store.Remove (name));
	assert (!std::filesystem::exists (leaf));
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, name));
}

void TestFileNameBinding ()
{
	std::string ident;
	// The cache name is canonical: the shard directory plus
	// "routerInfo-<identity hash>.dat" (NetDb::m_Storage). A bare
	// "<hash>.dat" is not this storage's file and must never be loaded or
	// deleted.
	IdentHash identity;
	identity.Fill (0x4a);
	const auto hash = identity.ToBase64 ();
	const std::string cache = std::string ("routerInfo-") + hash + ".dat";

	assert (ClassifyRouterInfoFile (std::string ("/data/netDb/r/") + cache, ident) == RouterInfoFileKind::Load);
	assert (ident == hash);

	// Both the retired ".tmp" name and AtomicWrite's unique staging name
	// are leftovers of this storage and may be removed.
	ident.clear ();
	assert (
		ClassifyRouterInfoFile (std::string ("/data/netDb/r/") + cache + ".tmp", ident) == RouterInfoFileKind::Staging);
	assert (ident.empty ());
	assert (ClassifyRouterInfoFile (std::string ("/data/netDb/r/") + cache + ".tmp-4711-3", ident)
		== RouterInfoFileKind::Staging);
	assert (ident.empty ());

	// Windows-style separators are classified the same way.
	assert (ClassifyRouterInfoFile (std::string ("C:\\data\\netDb\\r\\") + cache, ident) == RouterInfoFileKind::Load);
	assert (ident == hash);

	// Unknown names are never loaded and never deleted by the loader. A
	// prefix-less name is another program's file in the same directory.
	assert (
		ClassifyRouterInfoFile (std::string ("/data/netDb/r/") + hash + ".dat", ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("/data/netDb/r/other.dat", ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("/data/netDb/r/routerInfo-.dat", ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("/data/netDb/r/routerInfo-.dat.tmp-1-1", ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("routerInfo-" + std::string (44, 'A') + ".dat", ident) == RouterInfoFileKind::Foreign);
	for (const auto * suffix : { ".tmp-1", ".tmp-01-2", ".tmp-1-2.bak", ".tmp-backup", ".tmp-1-0" })
		assert (ClassifyRouterInfoFile (cache + suffix, ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("/data/netDb/r/routerInfo", ident) == RouterInfoFileKind::Foreign);
	assert (ClassifyRouterInfoFile ("/data/netDb/r/", ident) == RouterInfoFileKind::Foreign);
}

void TestAtomicSaveReplacesWithoutLeftovers ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto target = root / "routerInfo-test.dat";
	const auto staleStage = root / "routerInfo-test.dat.tmp";
	std::ofstream (staleStage, std::ofstream::binary) << "stale";

	std::array<uint8_t, MAX_RI_BUFFER_SIZE> first { };
	for (size_t i = 0; i < first.size (); ++i) first[i] = static_cast<uint8_t> (i);
	auto buffer = std::make_shared<RouterInfo::Buffer> (first.data (), first.size ());
	assert (buffer);
	assert (RouterInfo::SaveToFile (target.string (), buffer));
	assert (ReadFile (target) == std::string (reinterpret_cast<const char *> (first.data ()), first.size ()));

	// A second replacement is atomic and leaves no unique staging file
	// behind.
	auto second = std::make_shared<RouterInfo::Buffer> (first.data (), 512);
	assert (second);
	assert (RouterInfo::SaveToFile (target.string (), second));
	assert (ReadFile (target) == std::string (reinterpret_cast<const char *> (first.data ()), 512));

	// The predictable legacy name is not reused as the staging file: it is
	// neither consumed nor modified.
	assert (ReadFile (staleStage) == "stale");

	for (const auto & entry : std::filesystem::directory_iterator (root))
	{
		const auto name = entry.path ().filename ().string ();
		assert (name == "routerInfo-test.dat" || name == "routerInfo-test.dat.tmp");
	}
}

void TestDirectCacheReadFailure ()
{
	using Access = NetDbLifecycleTestAccess;
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	NetDb database;
	Access::InitStorage (database, root.string ());
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identity = keys.GetPublic ()->GetIdentHash ();
	const auto name = identity.ToBase64 ();
	const auto path = Access::Path (database, name);
	const auto published = i2p::util::GetMillisecondsSinceEpoch () - 10000;
	const auto original = BuildRouterInfo (keys, published);
	const auto replace = [&path] (const std::vector<uint8_t> & bytes)
	{
		assert (RouterInfo::SaveToFile (path, std::make_shared<RouterInfo::Buffer> (bytes.data (), bytes.size ())));
	};
	replace (original);
	IdentHash invalid, missing;
	invalid.Fill (0x01);
	missing.Fill (0x02);
	const auto corrupt = Access::Path (database, invalid.ToBase64 ());
	const auto absent = Access::Path (database, missing.ToBase64 ());
	const auto stage = path + ".tmp-4711-3";
	const auto backup = path + ".tmp-4711-3.bak";
	const auto misplaced = (root / "netDb" / std::filesystem::path (path).filename ()).string ();
	const auto foreignStage = misplaced + ".tmp";
	std::ofstream (corrupt) << "corrupt";
	std::ofstream (stage) << "staging";
	std::ofstream (backup) << "backup";
	std::ofstream (misplaced) << "unrelated";
	std::ofstream (foreignStage) << "unrelated";

	// A file vanished after enumeration. No earlier deletion or
	// RouterInfo admission may escape this attempt.
	assert (!Access::Load (database, { stage, corrupt, path, absent }));
	assert (!database.GetNumRouters () && !database.GetNumFloodfills ());
	assert (ReadFile (stage) == "staging" && ReadFile (corrupt) == "corrupt");
	assert (Access::Load (database, { stage, backup, corrupt, path, misplaced, foreignStage }));
	assert (!std::filesystem::exists (stage) && !std::filesystem::exists (corrupt));
	assert (ReadFile (backup) == "backup" && ReadFile (misplaced) == "unrelated");
	assert (ReadFile (foreignStage) == "unrelated");
	const auto router = Access::Stored (database, identity);
	assert (router && !router->GetBuffer () && !router->IsUpdated ());

	// Refuse a file outside the supported extent without classifying
	// an unread prefix as a complete, corrupt descriptor.
	for (const auto size : { size_t { 0 }, MAX_RI_BUFFER_SIZE + 1 })
	{
		const std::string invalidSize (size, 'x');
		assert (i2p::fs::AtomicWrite (path, invalidSize));
		assert (!Access::Load (database, { path }) && Access::Stored (database, identity) == router);
		assert (std::filesystem::exists (path) && ReadFile (path) == invalidSize);
		assert (!database.PopulateRouterInfoBuffer (router) && !router->GetBuffer ());
	}

	// Lazy reads must check the same peer, publication and signature
	// as delegated reads without replacing the live parsed state.
	replace (BuildRouterInfo (keys, published - 1000));
	assert (!database.PopulateRouterInfoBuffer (router));
	const auto other
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	replace (BuildRouterInfo (other, published));
	assert (!database.PopulateRouterInfoBuffer (router));
	auto forged = original;
	assert (!forged.empty ());
	forged.at (forged.size () - 1) ^= 1;
	replace (forged);
	assert (!database.PopulateRouterInfoBuffer (router));
	assert (router->GetTimestamp () == published && router->GetIdentHash () == identity && !router->GetBuffer ());
	replace (original);
#ifndef _WIN32
	const auto alias = root / "alias";
	std::filesystem::create_hard_link (path, alias);
	assert (!database.PopulateRouterInfoBuffer (router));
	assert (!Access::Load (database, { path }));
	assert (Access::Stored (database, identity) == router && std::filesystem::exists (path));
	assert (std::filesystem::remove (alias));
#endif
	assert (database.PopulateRouterInfoBuffer (router));
	const auto loaded = router->GetSharedBuffer ();
	assert (loaded && loaded->GetBufferLen () == original.size ());
	assert (!std::memcmp (loaded->data (), original.data (), original.size ()));
	database.Stop ();
}

void TestStopFlushesUpdatedRouterInfo ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();

	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	NetDb database;
	i2p::data::NetDbLifecycleTestAccess::InitStorage (database, root.string ());
	assert (i2p::data::NetDbLifecycleTestAccess::Path (database, { }).empty ());
	const auto expectedPath = i2p::data::NetDbLifecycleTestAccess::Path (database, ident.ToBase64 ());

	auto buffer = BuildRouterInfo (keys, now - 60 * 1000);
	auto router
		= std::make_shared<RouterInfo> (netdb.NewRouterInfoBuffer (buffer.data (), buffer.size ()), buffer.size ());
	assert (!router->IsUnreachable ());
	assert (router->GetIdentHash () == ident);
	assert (router->IsUpdated ()); // a freshly parsed descriptor is pending
	i2p::data::NetDbLifecycleTestAccess::Insert (database, router);

	// NetDb was never started: Stop() must still flush the accepted
	// descriptor before the maps are cleared, so at most the pending
	// interval is lost.
	database.Stop ();
	assert (std::filesystem::exists (expectedPath));
	assert (ReadFile (expectedPath) == std::string (reinterpret_cast<const char *> (buffer.data ()), buffer.size ()));
	assert (database.GetNumRouters () == 0);

	// The file name is bound to the identity hash and the loader accepts
	// it.
	std::string fileIdent;
	assert (ClassifyRouterInfoFile (expectedPath, fileIdent) == RouterInfoFileKind::Load);
	assert (fileIdent == ident.ToBase64 ());

	// A second Stop() has nothing left to persist and must not recreate
	// files.
	database.Stop ();
	assert (database.GetNumRouters () == 0);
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

// A cached RouterInfo is persisted and removed through the installed
// artifact writer; no direct cache file appears, and the direct backend
// keeps the previous on-disk name and bytes when nothing is installed.
void TestDelegatedCache ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	NetDb database;
	using Access = NetDbLifecycleTestAccess;
	Access::InitStorage (database, root.string ());
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identity = keys.GetPublic ()->GetIdentHash ();
	const auto name = identity.ToBase64 ();
	const auto path = Access::Path (database, name);
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	const auto original = BuildRouterInfo (keys, now - 10000);
	auto bytes = original;
	// Discovery sees this valid file. The reader must not use it,
	// even on failure. A remove refusal also leaves it untouched.
	assert (RouterInfo::SaveToFile (path, std::make_shared<RouterInfo::Buffer> (bytes.data (), bytes.size ())));
	const auto stage = path + ".tmp-1-1";
	std::ofstream (stage) << "staging";
	unsigned reads = 0, removals = 0;
	InstallArtifactStorage (
		{ },
		[&] (StorageArtifact kind, std::string_view id)
		{
			assert (kind == StorageArtifact::RouterInfoCache && id == name);
			++removals;
			return false;
		},
		[&] (std::string_view selector, std::span<char> out)
		{
			assert (selector == "ri-" + name && out.size () == MAX_RI_BUFFER_SIZE);
			++reads;
			if (!bytes.empty () && bytes.size () <= out.size ()) std::memcpy (out.data (), bytes.data (), bytes.size ());
			return bytes.size ();
		});
	assert (Access::Load (database,
		{ stage, (root / std::filesystem::path (path).filename ()).string (), (root / "routerInfo-foreign.dat").string () }));
	assert (!reads && !removals && std::filesystem::exists (stage));
	bytes.clear ();
	assert (!Access::Load (database, { path }));
	assert (reads == 1 && !removals && !database.GetNumRouters ());
	bytes = original;
	assert (!bytes.empty ());
	bytes.at (bytes.size () - 1) ^= 1;
	assert (Access::Load (database, { path }));
	assert (reads == 2 && removals == 1 && !database.GetNumRouters () && std::filesystem::exists (path));
	bytes = original;
	assert (Access::Load (database, { path }));
	auto router = Access::Stored (database, identity);
	assert (router && !router->IsUpdated () && !router->GetBuffer ());
	assert (reads == 3 && removals == 1);
	unsigned visited = 0;
	database.VisitStoredRouterInfos (
		[&] (auto entry)
		{
			assert (entry && entry->GetIdentHash () == identity);
			++visited;
		});
	assert (visited == 1 && reads == 4);
	bytes.clear ();
	assert (!database.PopulateRouterInfoBuffer (router));
	bytes = BuildRouterInfo (keys, now - 12000);
	assert (!database.PopulateRouterInfoBuffer (router));
	auto other
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	bytes = BuildRouterInfo (other, now - 10000);
	assert (!database.PopulateRouterInfoBuffer (router));
	bytes = original;
	assert (!bytes.empty ());
	bytes.at (bytes.size () - 1) ^= 1;
	assert (!database.PopulateRouterInfoBuffer (router));
	bytes = original;
	assert (database.PopulateRouterInfoBuffer (router));
	assert (
		router->GetBufferLen () == bytes.size () && !std::memcmp (router->GetBuffer (), bytes.data (), bytes.size ()));
	assert (reads == 9 && removals == 1);
	bytes.resize (MAX_RI_BUFFER_SIZE + 1);
	assert (!Access::Load (database, { path }));
	assert (reads == 10 && removals == 1 && Access::Stored (database, identity) == router);
	bytes = original;
	// A refused second read must leave the first (now corrupt) record,
	// the loaded table and the worker's staging slots alone.
	const auto secondName = other.GetPublic ()->GetIdentHash ().ToBase64 ();
	const auto secondPath = Access::Path (database, secondName);
	bytes.at (bytes.size () - 1) ^= 1;
	unsigned rejected = 0;
	InstallArtifactStorage ({ },
		[&] (StorageArtifact, std::string_view)
		{
			++removals;
			return false;
		},
		[&] (std::string_view selector, std::span<char> out) -> size_t
		{
			if (selector == "ri-" + secondName)
			{
				++rejected;
				return 0;
			}
			assert (selector == "ri-" + name && bytes.size () <= out.size ());
			std::memcpy (out.data (), bytes.data (), bytes.size ());
			return bytes.size ();
		});
	assert (!Access::Load (database, { stage, path, secondPath }));
	assert (rejected == 1 && removals == 1 && Access::Stored (database, identity) == router);
	assert (ReadFile (stage) == "staging" && std::filesystem::exists (path));
	// Losing the worker in the last removal must not publish an
	// empty cache over the previously accepted table.
	InstallArtifactStorage ({ },
		[&] (StorageArtifact kind, std::string_view id)
		{
			assert (kind == StorageArtifact::RouterInfoCache && id == name);
			++removals;
			ClearArtifactStorage ();
			return false;
		},
		[&] (std::string_view selector, std::span<char> out)
		{
			assert (selector == "ri-" + name && bytes.size () <= out.size ());
			std::memcpy (out.data (), bytes.data (), bytes.size ());
			return bytes.size ();
		});
	assert (!Access::Load (database, { stage, path }));
	assert (removals == 2 && Access::Stored (database, identity) == router);
	assert (ReadFile (stage) == "staging" && std::filesystem::exists (path));
	database.ClearRouterInfos ();
	database.Stop ();
	ClearArtifactStorage ();
}

void TestFailedCachePublication ()
{
	using Access = NetDbLifecycleTestAccess;
	i2p::test::TemporaryDirectory temporary;
	i2p::fs::DetectDataDir (temporary.Path ().string (), false);
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto identity = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	const auto original = BuildRouterInfo (keys, now - 10000);
	const auto newer = BuildRouterInfo (keys, now - 5000);
	auto router = std::make_shared<RouterInfo> (original.data (), original.size ());
	auto successor = std::make_shared<RouterInfo> (newer.data (), newer.size ());
	successor->SetUpdated (false);
	NetDb database;
	Access::InitStorage (database, temporary.Path ().string ());
	Access::Insert (database, router);
	unsigned attempts = 0;
	InstallArtifactStorage (
		[&] (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
		{
			assert (kind == StorageArtifact::RouterInfoCache && name == identity.ToBase64 ());
			assert (bytes.size () == original.size () && !std::memcmp (bytes.data (), original.data (), bytes.size ()));
			if (++attempts == 3)
			{
				database.ClearRouterInfos ();
				Access::Insert (database, successor);
				throw std::system_error (std::make_error_code (std::errc::io_error));
			}
			return attempts == 2;
		}, { });
	Access::SaveAndDrain (database);
	assert (attempts == 1 && router->IsUpdated () && !router->IsBufferScheduledToDelete ());
	assert (router->GetBufferLen () == original.size ());
	// A delayed cleanup for an older revision cannot cancel this retry.
	router->ScheduleBufferToDelete ();
	Access::SaveAndDrain (database);
	assert (attempts == 2 && !router->IsUpdated () && router->GetBufferLen () == original.size ());
	router->SetUpdated (true);
	Access::SaveAndDrain (database);
	assert (attempts == 3 && Access::Stored (database, identity) == successor);
	assert (!router->IsUpdated () && !successor->IsUpdated () && successor->GetBufferLen () == newer.size ());
	// Dispatch delayed until after replacement cannot publish the
	// retired descriptor or make either object dirty.
	Access::Persist (database, router, { });
	assert (attempts == 3 && !router->IsUpdated () && !successor->IsUpdated ());
	assert (!std::filesystem::exists (Access::Path (database, identity.ToBase64 ())));
	database.ClearRouterInfos ();
	database.Stop ();
	ClearArtifactStorage ();
}

void TestDirectProfileFailures (const std::filesystem::path & root, const IdentHash & identity)
{
	InitProfilesStorage (root.string ());
	RouterProfile profile;
	profile.Connected ();
	assert (profile.Save (identity));
	const auto name = identity.ToBase64 ();
	const auto store = root / "peerProfiles";
	const auto path = store / ("p" + name.substr (0, 1)) / ("profile-" + name + ".txt");
	const auto saved = ReadFile (path);
	assert (!saved.empty () && saved.size () < PROFILE_CACHE_LIMIT);
	// Whitespace after valid INI data must not bypass the worker's limit.
	assert (i2p::fs::AtomicWrite (path.string (), saved + std::string (PROFILE_CACHE_LIMIT, ' ')));
	RouterProfile restored;
	restored.Load (identity);
	assert (!restored.IsReal ());
	assert (i2p::fs::AtomicWrite (path.string (), saved));
	restored.Load (identity);
	assert (restored.IsReal ());
	std::filesystem::last_write_time (path, std::filesystem::file_time_type::clock::now ()
		- std::chrono::seconds (PEER_PROFILE_EXPIRATION_TIMEOUT + 60));
	const auto blocked = store / (name.front () == '2' ? "p3" : "p2");
	assert (std::filesystem::remove (blocked));
	std::ofstream (blocked) << "blocked profile shard";
	bool refused = false;
	try
	{
		InitProfilesStorage (root.string ());
	}
	catch (const std::runtime_error &)
	{
		refused = true;
	}
	assert (refused);
	DeleteObsoleteProfiles ().get ();
	assert (ReadFile (path) == saved && ReadFile (blocked) == "blocked profile shard");
	assert (std::filesystem::remove (blocked));
	InitProfilesStorage (root.string ());
	DeleteObsoleteProfiles ().get ();
	assert (!std::filesystem::exists (path));
}

void TestReadFailureStopsBootstrap ()
{
	using Access = NetDbLifecycleTestAccess;
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	i2p::fs::SetCertsDir ((root / "certificates").string ());
	assert (std::filesystem::create_directories (root / "certificates" / "family"));
	NetDb database;
	ReseedTestHooks hooks;
	hooks.overrideSources = true;
	hooks.fetch = [] (const auto &, const auto &) { return std::string { }; };
	database.SetReseedTestHooks (hooks);
	Access::InitStorage (database, root.string ());
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto bytes = BuildRouterInfo (keys, i2p::util::GetMillisecondsSinceEpoch () - 1000);
	const auto pending = std::make_shared<RouterInfo> (bytes.data (), bytes.size ());
	// Profile storage has one immutable root for the lifetime of the process.
	TestDirectProfileFailures (root, pending->GetIdentHash ());
	Access::Insert (database, pending);
	const auto name = pending->GetIdentHashBase64 ();
	const auto path = Access::Path (database, name);
	assert (pending->SaveToFile (path));
	unsigned reads = 0, changes = 0;
	InstallArtifactStorage (
		[&] (StorageArtifact, std::string_view, std::span<const uint8_t>)
		{
			++changes;
			return false;
		},
		[&] (StorageArtifact, std::string_view)
		{
			++changes;
			return false;
		},
		[&] (std::string_view selector, std::span<char> out) -> size_t
		{
			if (selector == BLIND_CACHE_STORAGE_SELECTOR)
			{
				assert (out.size () >= BLIND_CACHE_STORAGE_ABSENT.size ());
				std::memcpy (out.data (), BLIND_CACHE_STORAGE_ABSENT.data (), BLIND_CACHE_STORAGE_ABSENT.size ());
				return BLIND_CACHE_STORAGE_ABSENT.size ();
			}
			assert (selector == "ri-" + name);
			++reads;
			throw std::system_error (std::make_error_code (std::errc::io_error));
		});
	// Worker-owned roots must exist. Missing shards are valid,
	// while a regular file occupying a shard name blocks startup.
	const auto profiles = root / "peerProfiles";
	const auto held = root / "held-profiles";
	std::filesystem::rename (profiles, held);
	assert (!database.Start () && !reads && !changes && !std::filesystem::exists (profiles));
	std::filesystem::rename (held, profiles);
	const auto blocked = profiles / "p3";
	assert (std::filesystem::remove (blocked));
	std::ofstream (blocked) << "blocked";
	assert (!database.Start () && !reads && !changes && ReadFile (blocked) == "blocked");
	assert (std::filesystem::remove (blocked));
	assert (!database.Start ());
	assert (!std::filesystem::exists (blocked));
	assert (reads == 1 && !changes && !Access::BlindingCacheActive (database));
	assert (database.GetBootstrapPhase () == NetDb::BootstrapPhase::Stopped);
	assert (!database.IsReseeding () && !database.GetReseedState ().attempts);
	assert (!database.RequestReseed ());
	database.Stop ();
	assert (!changes && !database.GetNumRouters () && pending->IsUpdated ());
	assert (ReadFile (path) == std::string (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()));
	ClearArtifactStorage ();

	// Restore direct authority and exercise recovery offline.
	InitProfilesStorage (root.string ());
	assert (std::filesystem::is_directory (blocked));
	std::vector<std::string> files;
	assert (Access::PrepareStorage (database, files) && Access::Load (database, files));
	auto recovered = Access::Stored (database, pending->GetIdentHash ());
	assert (recovered && recovered != pending && !recovered->IsUpdated ());
	assert (database.PopulateRouterInfoBuffer (recovered) && recovered->GetTimestamp () == pending->GetTimestamp ());
	assert (!database.IsReseeding () && !database.GetReseedState ().attempts);
	database.Stop ();
}

void TestArtifactRoutedPersistence ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto name = ident.ToBase64 ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto buffer = BuildRouterInfo (keys, now - 60 * 1000);

	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	i2p::fs::DetectDataDir (root.string (), false);
	NetDb database;
	i2p::data::NetDbLifecycleTestAccess::InitStorage (database, root.string ());
	const auto cachePath = i2p::data::NetDbLifecycleTestAccess::Path (database, name);

	IdentHash removedIdent;
	removedIdent.Fill (0x17);
	const auto removedName = removedIdent.ToBase64 ();

	RecordedWrite write;
	RecordedRemove remove;
	InstallArtifactStorage (
		[&write] (StorageArtifact kind, std::string_view artifactName, std::span<const uint8_t> bytes)
		{
			write.called = true;
			write.kind = kind;
			write.name.assign (artifactName);
			write.bytes.assign (bytes.begin (), bytes.end ());
			return true;
		},
		[&remove] (StorageArtifact kind, std::string_view artifactName)
		{
			remove.called = true;
			remove.kind = kind;
			remove.name.assign (artifactName);
			return true;
		});
	assert (IsArtifactStorageInstalled ());

	using Access = NetDbLifecycleTestAccess;
	auto owner = std::make_shared<RouterInfo> (buffer.data (), buffer.size ());
	Access::Insert (database, owner);
	Access::Persist (database, owner, { removedName });
	database.ClearRouterInfos ();

	assert (write.called);
	assert (write.kind == StorageArtifact::RouterInfoCache);
	assert (write.name == name);
	assert (write.bytes == buffer);
	assert (!std::filesystem::exists (cachePath));
	assert (remove.called);
	assert (remove.kind == StorageArtifact::RouterInfoCache);
	assert (remove.name == removedName);

	ClearArtifactStorage ();
	assert (!IsArtifactStorageInstalled ());

	// The direct backend preserves the cache name, the identity binding
	// and the exact descriptor bytes of the previous writer.
	auto directBuffer = std::make_shared<RouterInfo::Buffer> (buffer.data (), buffer.size ());
	assert (RouterInfo::SaveToArtifact (name, directBuffer));
	assert (std::filesystem::exists (cachePath));
	assert (ReadFile (cachePath) == std::string (reinterpret_cast<const char *> (buffer.data ()), buffer.size ()));
	std::string fileIdent;
	assert (ClassifyRouterInfoFile (cachePath, fileIdent) == RouterInfoFileKind::Load);
	assert (fileIdent == name);
	unsigned failures = 0;
	InstallArtifactStorage ({ },
		[&] (StorageArtifact kind, std::string_view id)
		{
			assert (kind == StorageArtifact::RouterInfoCache && id == name);
			++failures;
			return false;
		});
	Access::Persist (database, { }, { name });
	assert (failures == 1 && std::filesystem::exists (cachePath));
	auto replacement
		= std::make_shared<RouterInfo> (netdb.NewRouterInfoBuffer (buffer.data (), buffer.size ()), buffer.size ());
	replacement->SetUpdated (false);
	Access::Insert (database, replacement);
	Access::Persist (database, { }, { name });
	assert (failures == 1 && Access::Stored (database, ident) == replacement);
	Access::CheckRemoval (database, owner, replacement);
	assert (failures == 1 && std::filesystem::exists (cachePath));
	ClearArtifactStorage ();
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, removedName));
	assert (RemoveArtifact (StorageArtifact::RouterInfoCache, name));
	assert (!std::filesystem::exists (cachePath));

	database.Stop ();
}

struct BlindingKeyMaterial
{
	SigningKeyType type = SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
	std::array<uint8_t, BLIND_CACHE_SIGNING_KEY_LENGTH> publicKey { };
};

BlindingKeyMaterial MakeBlindingKey ()
{
	auto keys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
	auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	const uint8_t * buffer = identity->GetSigningPublicKeyBuffer ();
	const size_t length = identity->GetSigningPublicKeyLen ();
	assert (buffer && length == BLIND_CACHE_SIGNING_KEY_LENGTH);
	BlindingKeyMaterial result;
	result.type = identity->GetSigningKeyType ();
	memcpy (result.publicKey.data (), buffer, length);
	return result;
}

std::span<const uint8_t> BlindingSpan (const BlindingKeyMaterial & material)
{
	return std::span<const uint8_t> (material.publicKey.data (), material.publicKey.size ());
}

BlindCacheUpdate MakeBlindingUpdate (const BlindingKeyMaterial & material, std::string_view secret, bool secretRequired)
{
	BlindCacheUpdate update;
	update.unblindedKey = { material.type, material.publicKey };
	update.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	update.secretRequired = secretRequired;
	if (!secret.empty ()) update.secret.assign (reinterpret_cast<const uint8_t *> (secret.data ()), secret.size ());
	update.date = 100;
	update.expiration = 0;
	return update;
}

std::string PersistedBlindingBytes (const BlindCacheUpdate & update)
{
	BlindCache cache;
	assert (cache.Rollover ("20260101"));
	assert (cache.AddOrUpdate (update));
	SecureBytes output;
	assert (cache.SerializePersisted (output));
	return std::string (output.as_string_view ());
}

struct BlindCacheStorageRecorder
{
	bool present = false;
	std::string bytes;
	bool readFailure = false;
	bool writeResult = true;
	unsigned reads = 0;
	unsigned writes = 0;
	std::function<void ()> onRead;
	std::function<void ()> onWrite;
};

class BlindCacheStorageGuard
{
public:
	explicit BlindCacheStorageGuard (BlindCacheStorageRecorder & recorder)
	{
		InstallArtifactStorage (
			[&recorder] (StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
			{
				assert (kind == StorageArtifact::BlindCacheFile);
				assert (name == BLIND_CACHE_STORAGE_LEAF);
				++recorder.writes;
				if (recorder.onWrite) recorder.onWrite ();
				if (!recorder.writeResult) return false;
				if (bytes.empty ())
					recorder.bytes.clear ();
				else
					recorder.bytes.assign (reinterpret_cast<const char *> (bytes.data ()), bytes.size ());
				recorder.present = true;
				return true;
			},
			{ },
			[&recorder] (std::string_view selector, std::span<char> output) -> size_t
			{
				assert (selector == BLIND_CACHE_STORAGE_SELECTOR);
				++recorder.reads;
				if (recorder.onRead) recorder.onRead ();
				if (recorder.readFailure) return 0;
				if (!recorder.present)
				{
					const auto marker = BLIND_CACHE_STORAGE_ABSENT;
					if (output.size () < marker.size ()) return 0;
					memcpy (output.data (), marker.data (), marker.size ());
					return marker.size ();
				}
				if (recorder.bytes.empty () || recorder.bytes.size () > output.size ()) return 0;
				memcpy (output.data (), recorder.bytes.data (), recorder.bytes.size ());
				return recorder.bytes.size ();
			});
	}
	~BlindCacheStorageGuard () { ClearArtifactStorage (); }
	BlindCacheStorageGuard (const BlindCacheStorageGuard &) = delete;
	BlindCacheStorageGuard & operator= (const BlindCacheStorageGuard &) = delete;
};

void TestBlindingCacheLoadAfterStart ()
{
	const auto a = MakeBlindingKey ();
	const auto update = MakeBlindingUpdate (a, "persist-secret", true);
	BlindCacheStorageRecorder recorder;
	recorder.present = true;
	recorder.bytes = PersistedBlindingBytes (update);
	BlindCacheStorageGuard guard (recorder);
	NetDb database;
	// Constructor and const reads never load or write blind cache data.
	assert (database.GetBlindingInfoCount () == 0);
	assert (!database.FindBlindingInfoBySigningKey (a.type, BlindingSpan (a)));
	assert (recorder.reads == 0 && recorder.writes == 0);
	assert (!NetDbLifecycleTestAccess::BlindingCacheActive (database));
	assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (recorder.writes == 0);
	NetDbLifecycleTestAccess::StartBlindingCache (database);
	assert (recorder.reads == 1 && recorder.writes == 0);
	assert (NetDbLifecycleTestAccess::BlindingCacheActive (database));
	assert (!NetDbLifecycleTestAccess::BlindingCacheWriteSuppressed (database));
	auto found = database.FindBlindingInfoBySigningKey (a.type, BlindingSpan (a));
	assert (found.has_value ());
	assert (found->secretRequired);
	assert (found->secret.as_string_view () == "persist-secret");
	assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database)
		== NetDbLifecycleTestAccess::BlindingCacheRevision (database));
	database.Stop ();
	assert (database.GetBlindingInfoCount () == 0);
	assert (!NetDbLifecycleTestAccess::BlindingCacheActive (database));
	assert (recorder.writes == 0);
}

void TestBlindingCacheAbsentAndSuppression ()
{
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (recorder.reads == 1 && recorder.writes == 0);
		assert (!NetDbLifecycleTestAccess::BlindingCacheWriteSuppressed (database));
		assert (database.GetBlindingInfoCount () == 0);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "absent-secret", true)));
		assert (NetDbLifecycleTestAccess::BlindingCacheRevision (database)
			> NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database));
		assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 1 && recorder.present);
		assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database)
			== NetDbLifecycleTestAccess::BlindingCacheRevision (database));
		database.Stop ();
	}
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		recorder.readFailure = true;
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (recorder.reads == 1);
		assert (NetDbLifecycleTestAccess::BlindingCacheWriteSuppressed (database));
		assert (database.GetBlindingInfoCount () == 0);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "memory-only-secret", true)));
		assert (database.GetBlindingInfoCount () == 1);
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 0);
		database.Stop ();
	}
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		recorder.present = true;
		recorder.bytes = "not-a-valid-blind-cache-line\n";
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (recorder.reads == 1);
		assert (NetDbLifecycleTestAccess::BlindingCacheWriteSuppressed (database));
		assert (database.GetBlindingInfoCount () == 0);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "malformed-secret", true)));
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		database.ClearBlindingInfos ();
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 0);
		database.Stop ();
	}
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		recorder.present = true;
		recorder.bytes = std::string (BLIND_CACHE_STORAGE_MAX + 1, 'x');
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (recorder.reads == 1);
		assert (NetDbLifecycleTestAccess::BlindingCacheWriteSuppressed (database));
		assert (database.GetBlindingInfoCount () == 0);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "oversized-secret", true)));
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 0);
		database.Stop ();
	}
}

void TestBlindingCacheCoalescedPersistence ()
{
	const auto a = MakeBlindingKey ();
	const auto b = MakeBlindingKey ();
	const auto c = MakeBlindingKey ();
	const auto d = MakeBlindingKey ();
	BlindCacheStorageRecorder recorder;
	BlindCacheStorageGuard guard (recorder);
	NetDb database;
	NetDbLifecycleTestAccess::StartBlindingCache (database);
	assert (recorder.reads == 1);
	assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "secret-a", true)));
	assert (database.AddBlindingInfo (MakeBlindingUpdate (c, "secret-c", true)));
	const auto dirty = NetDbLifecycleTestAccess::BlindingCacheRevision (database);
	assert (dirty > NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database));
	assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (recorder.writes == 1);
	assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database) == dirty);
	assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (recorder.writes == 1);
	{
		BlindCache snapshot;
		assert (snapshot.Rollover ("20260101"));
		const auto result = snapshot.LoadPersisted (recorder.bytes, 1700000000);
		assert (!result.rejected && result.loaded == 2);
		assert (snapshot.GetBySigningKey (a.type, BlindingSpan (a)));
		assert (snapshot.GetBySigningKey (c.type, BlindingSpan (c)));
	}

	// A mutation during artifact I/O must not enter the already
	// captured snapshot or be lost. The writer runs without the cache
	// lock held and the successful write advances only to the captured
	// revision, leaving the newer mutation dirty for the next save.
	bool mutated = false;
	recorder.onWrite = [&] ()
	{
		if (mutated) return;
		mutated = true;
		assert (database.AddBlindingInfo (MakeBlindingUpdate (b, "secret-b", true)));
		assert (database.GetBlindingInfoCount () >= 1);
	};
	assert (database.AddBlindingInfo (MakeBlindingUpdate (d, "secret-d", true)));
	assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (mutated && recorder.writes == 2);
	const auto afterSnapshot = NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database);
	assert (afterSnapshot < NetDbLifecycleTestAccess::BlindingCacheRevision (database));
	{
		BlindCache mid;
		assert (mid.Rollover ("20260101"));
		const auto result = mid.LoadPersisted (recorder.bytes, 1700000000);
		assert (!result.rejected && result.loaded == 3);
		assert (mid.GetBySigningKey (a.type, BlindingSpan (a)));
		assert (mid.GetBySigningKey (c.type, BlindingSpan (c)));
		assert (mid.GetBySigningKey (d.type, BlindingSpan (d)));
		assert (!mid.GetBySigningKey (b.type, BlindingSpan (b)));
	}
	recorder.onWrite = nullptr;
	assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (recorder.writes == 3);
	assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database)
		== NetDbLifecycleTestAccess::BlindingCacheRevision (database));
	{
		BlindCache finalCache;
		assert (finalCache.Rollover ("20260101"));
		const auto result = finalCache.LoadPersisted (recorder.bytes, 1700000000);
		assert (!result.rejected && result.loaded == 4);
		assert (finalCache.GetBySigningKey (b.type, BlindingSpan (b)));
	}
	assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
	assert (recorder.writes == 3);
	database.Stop ();
}

void TestBlindingCacheWriteFailureAndMarker ()
{
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "retry-secret", true)));
		const auto revision = NetDbLifecycleTestAccess::BlindingCacheRevision (database);
		recorder.writeResult = false;
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 1);
		assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database) < revision);
		recorder.writeResult = true;
		assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 2);
		assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database) == revision);
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 2);
		database.Stop ();
	}
	{
		const auto a = MakeBlindingKey ();
		BlindCacheStorageRecorder recorder;
		BlindCacheStorageGuard guard (recorder);
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		// A required-secret marker with no secret bytes cannot be
		// represented in the Java format; serialization fails closed.
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, { }, true)));
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 0);
		assert (NetDbLifecycleTestAccess::BlindingCachePersistedRevision (database)
			< NetDbLifecycleTestAccess::BlindingCacheRevision (database));
		assert (database.GetBlindingInfoCount () == 1);
		assert (database.RemoveBlindingInfo (a.type, BlindingSpan (a)));
		assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 1);
		BlindCache empty;
		assert (empty.Rollover ("20260101"));
		const auto result = empty.LoadPersisted (recorder.bytes, 1700000000);
		assert (!result.rejected && result.loaded == 0);
		database.Stop ();
	}
}

void TestBlindingCacheRestartAndDestructor ()
{
	const auto a = MakeBlindingKey ();
	const auto b = MakeBlindingKey ();
	BlindCacheStorageRecorder recorder;
	BlindCacheStorageGuard guard (recorder);
	{
		NetDb database;
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (a, "restart-secret", true)));
		assert (NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == 1);
		database.Stop ();
		assert (!NetDbLifecycleTestAccess::BlindingCacheActive (database));
		assert (database.GetBlindingInfoCount () == 0);
		const auto writesAfterStop = recorder.writes;
		assert (database.AddBlindingInfo (MakeBlindingUpdate (b, "stopped-secret", true)));
		assert (!NetDbLifecycleTestAccess::PersistBlindingCache (database));
		assert (recorder.writes == writesAfterStop);
		// Restart clears memory, reloads only persisted contents and
		// never writes through Stop.
		NetDbLifecycleTestAccess::StartBlindingCache (database);
		assert (recorder.reads == 2);
		assert (database.FindBlindingInfoBySigningKey (a.type, BlindingSpan (a)));
		assert (!database.FindBlindingInfoBySigningKey (b.type, BlindingSpan (b)));
		assert (database.GetBlindingInfoCount () == 1);
		assert (database.AddBlindingInfo (MakeBlindingUpdate (b, "dirty-secret", true)));
		database.Stop ();
		assert (recorder.writes == writesAfterStop);
	}
	const unsigned writesBeforeDestructor = recorder.writes;
	{
		NetDb destructorDatabase;
		NetDbLifecycleTestAccess::StartBlindingCache (destructorDatabase);
		assert (destructorDatabase.AddBlindingInfo (MakeBlindingUpdate (a, "destructor-secret", true)));
	}
	// The destructor joined no running generation and writes nothing.
	assert (recorder.writes == writesBeforeDestructor);
}
}

int main ()
{
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	const auto signedInfo = [&] (uint64_t time)
	{
		const auto bytes = BuildRouterInfo (keys, time);
		return std::make_shared<RouterInfo> (bytes.data (), bytes.size ());
	};
	RouterPublicationTestAccess::CheckReceipt (signedInfo (now - 1000), signedInfo (now - 2000), signedInfo (now));
	TestShardIdentity ();
	TestStorageFailures ();
	TestFileNameBinding ();
	TestAtomicSaveReplacesWithoutLeftovers ();
	TestDirectCacheReadFailure ();
	TestStopFlushesUpdatedRouterInfo ();
	TestArtifactRoutedPersistence ();
	TestDelegatedCache ();
	TestFailedCachePublication ();
	TestBlindingCacheLoadAfterStart ();
	TestBlindingCacheAbsentAndSuppression ();
	TestBlindingCacheCoalescedPersistence ();
	TestBlindingCacheWriteFailureAndMarker ();
	TestBlindingCacheRestartAndDestructor ();
	TestReadFailureStopsBootstrap ();
	return 0;
}

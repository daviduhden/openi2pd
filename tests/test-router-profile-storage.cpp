/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test router profile storage.
 *
 * Exercises isolated profile persistence, immutable storage-root
 * authority, bounded Sybil lookup/first-heard scalar handling and
 * serialization between profile replacement and obsolete-file cleanup.
 *
 */

#include <cassert>
#include <cstring>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "FS.h"
#include "PersistentStorage.h"
#include "Profiling.h"
#include "TemporaryDirectory.h"
#include "Timestamp.h"

namespace
{
struct RecordedWrite
{
	bool called = false;
	i2p::data::StorageArtifact kind = i2p::data::StorageArtifact::RouterInfoCache;
	std::string name;
	std::vector<uint8_t> bytes;
};

struct RecordedRemove
{
	bool called = false;
	i2p::data::StorageArtifact kind = i2p::data::StorageArtifact::RouterInfoCache;
	std::string name;
};

i2p::data::ArtifactWriter RecordingWriter (RecordedWrite & record, bool result)
{
	return [&record, result] (i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
	{
		record.called = true;
		record.kind = kind;
		record.name.assign (name);
		record.bytes.assign (bytes.begin (), bytes.end ());
		return result;
	};
}

i2p::data::ArtifactRemover RecordingRemover (RecordedRemove & record, bool result)
{
	return [&record, result] (i2p::data::StorageArtifact kind, std::string_view name)
	{
		record.called = true;
		record.kind = kind;
		record.name.assign (name);
		return result;
	};
}
} // namespace

int main ()
{
	i2p::test::TemporaryDirectory temporary;
	const auto & root = temporary.Path ();
	const auto abandonedStage = root / "peerProfiles" / "pA" / "profile-stale.txt.tmp-previous";
	std::filesystem::create_directories (abandonedStage.parent_path ());
	std::ofstream (abandonedStage) << "interrupted write";
	// The direct artifact backend resolves profile files from the data
	// directory, which the daemon sets to the same root as the storage.
	i2p::fs::DetectDataDir (root.string (), false);
	i2p::data::InitProfilesStorage (root.string ());
	assert (std::filesystem::exists (abandonedStage));

	i2p::data::IdentHash ident;
	ident.Fill (0x6D);
	i2p::data::RouterProfile profile;
	profile.Connected ();
	profile.Duplicated ();
	assert (profile.Save (ident));

	std::vector<std::filesystem::path> files;
	for (const auto & entry : std::filesystem::recursive_directory_iterator (root))
		if (entry.is_regular_file () && entry.path ().extension () == ".txt") files.push_back (entry.path ());
	assert (files.size () == 1);
	const auto profilePath = files.front ();
	std::string contents;
	{
		std::ifstream saved (profilePath);
		contents.assign (std::istreambuf_iterator<char> (saved), std::istreambuf_iterator<char> ());
	}
	assert (contents.find ("lastupdatetimestamp=") != std::string::npos);
	assert (contents.find ("connected=") != std::string::npos);
	assert (contents.find ("duplicated=") != std::string::npos);

	i2p::data::RouterProfile loaded;
	loaded.Load (ident);
	assert (loaded.IsReal ());
	assert (loaded.IsDuplicated ());
	assert (!loaded.IsUpdated ());

	// Sybil profile inputs persist in the existing INI. First-heard
	// never moves forward and the two-bucket lookup counters round-trip.
	const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();
	const auto firstHeard = loaded.Snapshot (nowMs).firstHeardAtMs;
	assert (firstHeard > 0);
	loaded.RecordLookupFailure (nowMs);
	loaded.RecordLookupSuccess (nowMs);
	const auto recorded = loaded.Snapshot (nowMs);
	assert (recorded.lookupEvents == 2 && recorded.lookupFailures == 1);
	assert (loaded.Save (ident));
	i2p::data::RouterProfile reloaded;
	reloaded.Load (ident);
	const auto reloadedSnapshot = reloaded.Snapshot (nowMs);
	assert (reloadedSnapshot.firstHeardAtMs == firstHeard);
	assert (reloadedSnapshot.lookupEvents == 2 && reloadedSnapshot.lookupFailures == 1);
	{
		std::ifstream saved (profilePath);
		std::string updated ((std::istreambuf_iterator<char> (saved)), std::istreambuf_iterator<char> ());
		assert (updated.find ("firstheardatms=") != std::string::npos);
		assert (updated.find ("lookupbucketstartms=") != std::string::npos);
		assert (updated.find ("lookupfailures=") != std::string::npos);
		assert (updated.find ("lookupevents=") != std::string::npos);
	}

	// Lazy 24-hour bucket rotation: one bucket becomes previous, two
	// elapsed buckets drop both, and a snapshot does not mutate state.
	{
		i2p::data::RouterProfile rotation;
		rotation.RecordLookupFailure (nowMs);
		auto snapshot = rotation.Snapshot (nowMs);
		assert (snapshot.lookupEvents == 1 && snapshot.lookupFailures == 1);
		const auto nextBucket = nowMs + i2p::data::PEER_PROFILE_LOOKUP_BUCKET_MS;
		rotation.RecordLookupSuccess (nextBucket);
		snapshot = rotation.Snapshot (nextBucket);
		assert (snapshot.lookupEvents == 2 && snapshot.lookupFailures == 1);
		snapshot = rotation.Snapshot (nextBucket + 2 * i2p::data::PEER_PROFILE_LOOKUP_BUCKET_MS - 1);
		assert (snapshot.lookupEvents == 1 && snapshot.lookupFailures == 0);
		snapshot = rotation.Snapshot (nextBucket + 2 * i2p::data::PEER_PROFILE_LOOKUP_BUCKET_MS);
		assert (snapshot.lookupEvents == 0 && snapshot.lookupFailures == 0);
	}

	auto profilePathFor = [&root] (const i2p::data::IdentHash & id)
	{
		const auto encoded = id.ToBase64 ();
		return root / "peerProfiles" / ("p" + encoded.substr (0, 1)) / ("profile-" + encoded + ".txt");
	};
	auto writeProfile = [&profilePathFor] (const i2p::data::IdentHash & id, const std::string & text)
	{
		const auto path = profilePathFor (id);
		std::filesystem::create_directories (path.parent_path ());
		assert (i2p::fs::AtomicWrite (path.string (), text));
	};
	const auto nowSeconds = i2p::util::GetSecondsSinceEpoch ();
	const auto maxCounter = std::to_string (std::numeric_limits<uint32_t>::max ());

	// Saturating counters survive persistence and further recording.
	{
		i2p::data::IdentHash satIdent;
		satIdent.Fill (0x6E);
		writeProfile (satIdent,
			"lastupdatetimestamp=" + std::to_string (nowSeconds)
				+ "\n"
				  "firstheardatms=12345\n"
				  "lookupbucketstartms="
				+ std::to_string (nowMs)
				+ "\n"
				  "lookupfailures="
				+ maxCounter + "\nlookupevents=" + maxCounter
				+ "\n"
				  "previouslookupfailures="
				+ maxCounter + "\npreviouslookupevents=" + maxCounter + "\n");
		i2p::data::RouterProfile saturated;
		saturated.Load (satIdent);
		auto snapshot = saturated.Snapshot (nowMs);
		assert (snapshot.firstHeardAtMs == 12345);
		assert (snapshot.lookupFailures == std::numeric_limits<uint32_t>::max ());
		assert (snapshot.lookupEvents == std::numeric_limits<uint32_t>::max ());
		saturated.RecordLookupFailure (nowMs);
		snapshot = saturated.Snapshot (nowMs);
		assert (snapshot.lookupFailures == std::numeric_limits<uint32_t>::max ());
		assert (snapshot.lookupEvents == std::numeric_limits<uint32_t>::max ());
	}

	// Malformed, negative, oversized or inconsistent scalar fields are
	// ignored and never wrap; first-heard survives expiry reset.
	{
		i2p::data::IdentHash badIdent;
		badIdent.Fill (0x6F);
		writeProfile (badIdent,
			"lastupdatetimestamp=" + std::to_string (nowSeconds)
				+ "\n"
				  "firstheardatms=-5\n"
				  "lookupbucketstartms="
				+ std::to_string (nowMs)
				+ "\n"
				  "lookupfailures=notanumber\nlookupevents=10\n"
				  "previouslookupfailures=5\npreviouslookupevents=5\n");
		i2p::data::RouterProfile malformed;
		malformed.Load (badIdent);
		auto snapshot = malformed.Snapshot (nowMs);
		assert (snapshot.lookupEvents == 0 && snapshot.lookupFailures == 0);
		assert (snapshot.firstHeardAtMs > 0);

		i2p::data::IdentHash inconsistentIdent;
		inconsistentIdent.Fill (0x71);
		writeProfile (inconsistentIdent,
			"lastupdatetimestamp=" + std::to_string (nowSeconds)
				+ "\n"
				  "lookupbucketstartms="
				+ std::to_string (nowMs)
				+ "\n"
				  "lookupfailures=10\nlookupevents=5\n"
				  "previouslookupfailures=0\npreviouslookupevents=0\n");
		i2p::data::RouterProfile inconsistent;
		inconsistent.Load (inconsistentIdent);
		snapshot = inconsistent.Snapshot (nowMs);
		assert (snapshot.lookupEvents == 0 && snapshot.lookupFailures == 0);

		i2p::data::IdentHash oldIdent;
		oldIdent.Fill (0x70);
		const auto staleSeconds = nowSeconds - static_cast<uint64_t> (i2p::data::PEER_PROFILE_EXPIRATION_TIMEOUT) - 60;
		writeProfile (oldIdent,
			"lastupdatetimestamp=" + std::to_string (staleSeconds)
				+ "\n"
				  "firstheardatms=777\n"
				  "lookupbucketstartms="
				+ std::to_string (nowMs)
				+ "\n"
				  "lookupfailures=9\nlookupevents=10\n"
				  "previouslookupfailures=0\npreviouslookupevents=0\n");
		i2p::data::RouterProfile expired;
		expired.Load (oldIdent);
		snapshot = expired.Snapshot (nowMs);
		assert (snapshot.firstHeardAtMs == 777);
		assert (snapshot.lookupEvents == 0 && snapshot.lookupFailures == 0);
		assert (!expired.IsReal ());
	}

	const auto alternateRoot = (root / "alternate").string ();
	bool rejectedRootChange = false;
	try
	{
		i2p::data::InitProfilesStorage (alternateRoot);
	}
	catch (const std::runtime_error &)
	{
		rejectedRootChange = true;
	}
	assert (rejectedRootChange);
	// A refused root change cannot redirect a direct artifact write.
	i2p::fs::DetectDataDir (alternateRoot, false);
	const auto moved = std::filesystem::path (alternateRoot) / profilePath.lexically_relative (root);
	assert (std::filesystem::create_directories (moved.parent_path ()));
	assert (!profile.Save (ident) && !std::filesystem::exists (moved));
	i2p::fs::DetectDataDir (root.string (), false);
	std::filesystem::remove_all (alternateRoot);
	i2p::data::InitProfilesStorage ((root / ".").string ());
	assert (profile.Save (ident));
	assert (std::filesystem::exists (profilePath));

#ifndef _WIN32
	const auto shard = profilePath.parent_path ();
	const auto movedShard = root / "held-shard";
	const auto outside = root / "outside";
	std::filesystem::create_directories (outside);
	std::filesystem::rename (shard, movedShard);
	std::filesystem::create_directory_symlink (outside, shard);
	assert (!i2p::fs::AtomicWrite (profilePath.string (), "must not follow shard symlink"));
	assert (!std::filesystem::exists (outside / profilePath.filename ()));
	std::filesystem::remove (shard);
	std::filesystem::rename (movedShard, shard);
#endif

	const auto staleTime = std::filesystem::file_time_type::clock::now ()
		- std::chrono::seconds (i2p::data::PEER_PROFILE_EXPIRATION_TIMEOUT + 60);
	// Cleanup must neither claim unknown leaves nor follow profile
	// symlinks.
	const auto unrelated = profilePath.parent_path () / "administrator-notes.txt";
	const auto malformedName = profilePath.parent_path () / "profile-invalid.txt";
	const auto wrongShard = root / "peerProfiles" / "pA" / profilePath.filename ();
	std::ofstream (unrelated) << "keep";
	std::ofstream (malformedName) << "keep";
	std::ofstream (wrongShard) << "keep";
	for (const auto & retained : { abandonedStage, unrelated, malformedName, wrongShard })
		std::filesystem::last_write_time (retained, staleTime);
	i2p::data::IdentHash expiredIdent;
	expiredIdent.Fill (0x42);
	i2p::data::RouterProfile expired;
	expired.Connected ();
	assert (expired.Save (expiredIdent));
	const auto expiredName = "profile-" + expiredIdent.ToBase64 () + ".txt";
	const auto expiredPath = root / "peerProfiles" / ("p" + expiredIdent.ToBase64 ().substr (0, 1)) / expiredName;
	std::filesystem::last_write_time (expiredPath, staleTime);
#ifndef _WIN32
	i2p::data::IdentHash linkIdent;
	linkIdent.Fill (0x43);
	const auto linkPath = root / "peerProfiles" / ("p" + linkIdent.ToBase64 ().substr (0, 1))
		/ ("profile-" + linkIdent.ToBase64 () + ".txt");
	std::filesystem::create_symlink (unrelated, linkPath);
#endif
	std::filesystem::last_write_time (profilePath, staleTime);
	std::jthread saver ([&] { assert (profile.Save (ident)); });
	auto cleanup = i2p::data::DeleteObsoleteProfiles ();
	saver.join ();
	if (cleanup.valid ()) cleanup.get ();
	assert (std::filesystem::exists (profilePath));
	assert (!std::filesystem::exists (expiredPath));
	for (const auto & retained : { abandonedStage, unrelated, malformedName, wrongShard })
		assert (std::filesystem::exists (retained));
#ifndef _WIN32
	assert (std::filesystem::is_symlink (linkPath));
#endif

	assert (i2p::fs::AtomicWrite (profilePath.string (), "malformed [ profile"));
	i2p::data::RouterProfile dirty;
	dirty.Connected ();
	dirty.Load (ident);
	assert (dirty.IsUpdated () && !dirty.Save (ident));
	const auto checkReadFailure = [&] (const std::string & bytes)
	{
		writeProfile (ident, bytes);
		i2p::data::RouterProfile blocked;
		blocked.Load (ident);
		blocked.Connected ();
		assert (blocked.IsUpdated () && !blocked.Save (ident));
		assert (!blocked.MarkPersistenceDue (nowSeconds) && !blocked.ShouldSaveOnShutdown (nowSeconds));
		const auto later = nowSeconds + 2 * i2p::data::PEER_PROFILE_EXPIRATION_TIMEOUT;
		assert (blocked.IsExpiredFromCache (later) && blocked.IsExpiredByLifetime (later));
		std::ifstream saved (profilePath, std::ios::binary);
		const std::string actual ((std::istreambuf_iterator<char> (saved)), std::istreambuf_iterator<char> ());
		assert (actual == bytes);
	};
	checkReadFailure ("malformed [ profile");
	checkReadFailure (std::string (i2p::data::PROFILE_CACHE_ABSENT));
	checkReadFailure ("lastupdatetimestamp=-1\n[usage]\nconnected=true\n");
	checkReadFailure ("lastupdatetimestamp=42949672960000000000\n");
	checkReadFailure (contents + '\0' + "incomplete");
	checkReadFailure (contents + std::string (i2p::data::PROFILE_CACHE_LIMIT, ' '));
	assert (std::filesystem::remove (profilePath));
	i2p::data::RouterProfile firstUse;
	firstUse.Load (ident);
	firstUse.Connected ();
	assert (firstUse.Save (ident));

	// A delegated writer receives the profile instead of the data
	// directory.
	RecordedWrite write;
	RecordedRemove remove;
	i2p::data::InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, true));
	i2p::data::IdentHash writerIdent;
	writerIdent.Fill (0x51);
	i2p::data::RouterProfile delegated;
	delegated.Connected ();
	assert (delegated.Save (writerIdent));
	assert (write.called);
	assert (write.kind == i2p::data::StorageArtifact::PeerProfile);
	assert (write.name == writerIdent.ToBase64 ());
	const std::string delegatedIni (write.bytes.begin (), write.bytes.end ());
	assert (delegatedIni.find ("lastupdatetimestamp=") != std::string::npos);
	assert (delegatedIni.find ("connected=") != std::string::npos);
	// The delegated profile was never written into the profile storage.
	i2p::data::RouterProfile notOnDisk;
	notOnDisk.Load (writerIdent);
	assert (!notOnDisk.IsReal ());

	// The delegated reader is authoritative even when a different
	// direct profile exists. A refused removal cannot unlink it.
	assert (i2p::fs::AtomicWrite (profilePath.string (), contents));
	std::filesystem::last_write_time (profilePath, staleTime);
	unsigned reads = 0;
	i2p::data::InstallArtifactStorage (RecordingWriter (write, true), RecordingRemover (remove, false),
		[&] (std::string_view selector, std::span<char> output) -> size_t
		{
			++reads;
			assert (output.size () == i2p::data::PROFILE_CACHE_LIMIT);
			if (selector == "pp-" + ident.ToBase64 ()) return 0;
			assert (selector == "pp-" + writerIdent.ToBase64 ());
			std::memcpy (output.data (), delegatedIni.data (), delegatedIni.size ());
			return delegatedIni.size ();
		});
	i2p::data::RouterProfile fromWorker, unavailable;
	fromWorker.Load (writerIdent);
	unavailable.Load (ident);
	assert (reads == 2 && fromWorker.IsReal () && !fromWorker.IsUpdated () && !unavailable.IsReal ());
	write.called = false;
	unavailable.Connected ();
	assert (!unavailable.Save (ident) && !write.called);
	assert (!unavailable.MarkPersistenceDue (nowSeconds) && !unavailable.ShouldSaveOnShutdown (nowSeconds));
	auto delegatedCleanup = i2p::data::DeleteObsoleteProfiles ();
	assert (delegatedCleanup.valid ());
	delegatedCleanup.get ();
	assert (remove.called && remove.kind == i2p::data::StorageArtifact::PeerProfile);
	assert (remove.name == ident.ToBase64 () && std::filesystem::exists (profilePath));

	// A reply racing worker teardown cannot authorize a direct
	// replacement of a different backend's existing history.
	const auto beforeRetirement = std::filesystem::last_write_time (profilePath);
	i2p::data::InstallArtifactStorage ({ }, { },
		[&] (std::string_view selector, std::span<char> output)
		{
			assert (selector == "pp-" + ident.ToBase64 ());
			const auto absent = i2p::data::PROFILE_CACHE_ABSENT;
			std::memcpy (output.data (), absent.data (), absent.size ());
			i2p::data::ClearArtifactStorage ();
			return absent.size ();
		});
	i2p::data::RouterProfile retired;
	retired.Load (ident);
	retired.Connected ();
	assert (!retired.Save (ident) && std::filesystem::last_write_time (profilePath) == beforeRetirement);

	// Only a confirmed worker absence authorizes a first write.
	// Exercise the real asynchronous claim and retry path as well.
	unsigned attempts = 0;
	i2p::data::IdentHash fresh;
	fresh.Fill (0x78);
	i2p::data::InstallArtifactStorage (
		[&] (i2p::data::StorageArtifact kind, std::string_view name, std::span<const uint8_t> bytes)
		{
			assert (kind == i2p::data::StorageArtifact::PeerProfile && name == fresh.ToBase64 ());
			assert (!bytes.empty () && bytes.size () <= i2p::data::PROFILE_CACHE_LIMIT);
			if (++attempts == 1) throw std::runtime_error ("synthetic refusal");
			return true;
		}, { },
		[&] (std::string_view selector, std::span<char> output)
		{
			assert (selector == "pp-" + fresh.ToBase64 ());
			const auto absent = i2p::data::PROFILE_CACHE_ABSENT;
			std::memcpy (output.data (), absent.data (), absent.size ());
			return absent.size ();
		});
	auto freshProfile = i2p::data::GetRouterProfile (fresh);
	freshProfile->Connected ();
	i2p::data::PersistProfiles ().get ();
	assert (attempts == 1 && freshProfile->IsUpdated () && !freshProfile->GetLastPersistTime ());
	i2p::data::PersistProfiles ().get ();
	assert (attempts == 2 && !freshProfile->IsUpdated () && freshProfile->GetLastPersistTime ());
	freshProfile.reset ();
	i2p::data::SaveProfiles ();
	assert (attempts == 3 && !i2p::data::GetRouterProfileIfExists (fresh));
	assert (!std::filesystem::exists (profilePathFor (fresh)));

	// A failing writer returns false and keeps the profile dirty so the
	// persistence pass retries instead of losing the update.
	RecordedWrite failed;
	i2p::data::InstallArtifactStorage (RecordingWriter (failed, false), RecordingRemover (remove, true));
	i2p::data::RouterProfile retained;
	retained.Connected ();
	assert (retained.IsUpdated ());
	assert (!retained.Save (writerIdent));
	assert (failed.called);
	assert (retained.IsUpdated ());
	i2p::data::ClearArtifactStorage ();
	assert (!i2p::data::IsArtifactStorageInstalled ());

	return 0;
}

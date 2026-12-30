/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test data-storage worker.
 *
 * Exercises the isolated artifact worker end to end against a temporary
 * root: canonical path layout, mode 0600, replacement, removal,
 * rejection of symlink/hardlink/directory/foreign targets, staging-slot
 * cleanup and restart. Skipped when the kernel cannot provide the
 * storage sandbox or the process is privileged. Prepared for manual CI
 * only.
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>
#include <vector>

#include "Base.h"
#include "privsep/DataStorage.h"
#include "private-input-worker-fixture.h"
#include "privsep/LinuxSandbox.h"
#include "privsep/RunWorker.h"
#include "privsep/Worker.h"

using namespace i2p::privsep;
using i2p::data::StorageArtifact;

namespace
{
std::string Identity (uint8_t seed)
{
	std::array<uint8_t, 32> identity { };
	for (size_t i = 0; i < identity.size (); ++i) identity[i] = static_cast<uint8_t> (seed * 7 + i);
	return i2p::data::ByteStreamToBase64 (identity.data (), identity.size ());
}

std::string Base32Identity (uint8_t seed)
{
	std::array<uint8_t, 32> identity { };
	for (size_t i = 0; i < identity.size (); ++i) identity[i] = static_cast<uint8_t> (seed * 11 + i);
	return i2p::data::ByteStreamToBase32 (identity.data (), identity.size ());
}

std::vector<uint8_t> Bytes (uint8_t seed, size_t size)
{
	std::vector<uint8_t> bytes (size);
	for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t> (seed + i);
	return bytes;
}

bool ReadBack (const std::filesystem::path & path, std::vector<uint8_t> & bytes)
{
	std::ifstream input (path, std::ios::binary);
	if (!input) return false;
	bytes.assign (std::istreambuf_iterator<char> (input), std::istreambuf_iterator<char> ());
	return true;
}
}

#include "privsep-test-executable.h"
#include "capability-skip.h"
#include "TemporaryDirectory.h"

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return 77;
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	const auto support = i2p::privsep::ProbeLinuxIsolation ();
	if (!support.filesystem || !support.seccompFilter) return 77;
	const i2p::test::TemporaryDirectory temporary;
	const auto root = temporary.CreateWorkerRoot ();

	DataStorageClient client;
	std::string error;
	assert (!client.Start (root / "missing", error));
	assert (!std::filesystem::exists (root / "missing"));
	// Accept a legacy, non-writable-by-others cache directory
	// and provision the absent profile store before startup.
	assert (std::filesystem::create_directory (root / "netDb"));
	assert (!::chmod ((root / "netDb").c_str (), 0755));
	assert (!std::filesystem::exists (root / "peerProfiles"));
	assert (client.Start (root, error));
	assert (std::filesystem::is_directory (root / "peerProfiles"));
	assert (client.Generation () == 1);
	for (const auto & directory : { root / "sybil-analysis", root / "sybil-analysis" / "results" })
	{
		struct stat status { };
		assert (::stat (directory.c_str (), &status) == 0);
		assert (S_ISDIR (status.st_mode));
		assert ((status.st_mode & 0777) == 0700);
	}
	ExercisePrivateInputs (client, root);
	for (const bool personal : { false, true })
	{
		const auto selector = personal ? "addressbook/private-v1.txt" : "addressbook/notes-v1.txt";
		const auto header = personal ? i2p::data::PRIVATE_BOOK_HEADER : i2p::data::ADDRESS_NOTES_HEADER;
		std::array<char, 128> record { };
		assert (client.ReadPrivate (selector, record) == header.size ());
		assert (std::string_view (record.data (), header.size ()) == header);
		const auto payload = Bytes (17, record.size ());
		assert (
			client.Write (StorageArtifact::AddressBookState, personal ? "private-v1.txt" : "notes-v1.txt", payload));
		assert (client.ReadPrivate (selector, record) == payload.size ());
		assert (std::string_view (record.data (), record.size ())
			== std::string_view (reinterpret_cast<const char *> (payload.data ()), payload.size ()));
		const auto path = root / selector;
		assert (::chmod (path.c_str (), 0644) == 0);
		assert (!client.ReadPrivate (selector, record));
		assert (std::filesystem::remove (path));
		std::filesystem::create_symlink ("absent", path);
		assert (!client.ReadPrivate (selector, record));
		assert (std::filesystem::remove (path));
	}

	const auto infoName = Identity (1);
	const auto profileName = Identity (2);
	const auto destinationName = Base32Identity (3) + ".3";

	// Every kind lands on the path the core already reads, with mode 0600
	// and exactly the submitted bytes.
	struct Expectation
	{
		StorageArtifact kind;
		std::string name;
	};
	for (const auto & expectation : { Expectation { StorageArtifact::RouterInfoCache, infoName },
			 Expectation { StorageArtifact::PeerProfile, profileName },
			 Expectation { StorageArtifact::DestinationKeys, destinationName },
			 Expectation { StorageArtifact::AddressIdentity, Base32Identity (5) },
			 Expectation { StorageArtifact::AddressEtag, Base32Identity (6) },
			 Expectation { StorageArtifact::Subscriptions, "subscriptions.txt" },
			 Expectation { StorageArtifact::AddressBookState, "addresses.csv" } })
	{
		const auto bytes = Bytes (static_cast<uint8_t> (expectation.name.size ()), 96);
		assert (client.Write (expectation.kind, expectation.name, bytes));
		assert (client.LastStatus () == DataStorageStatus::Ok);
		const auto path = root / ArtifactRelativePath (expectation.kind, expectation.name);
		assert (std::filesystem::exists (path));
		struct stat status { };
		assert (::stat (path.c_str (), &status) == 0);
		assert ((status.st_mode & 0777) == 0600);
		assert (status.st_nlink == 1);
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == bytes);
	}

	{
		const auto kind = StorageArtifact::DestinationKeys;
		const auto key = Base32Identity (21) + ".4";
		const auto selector = "destinations/" + key + ".dat";
		const auto path = root / selector;
		std::array<char, i2p::data::DESTINATION_KEY_LIMIT> record { };
		assert (client.ReadPrivate (selector, record) == 4 && std::string_view (record.data (), 4) == "DK00");
		const auto original = Bytes (17, 64);
		assert (!client.Write (kind, key, Bytes (17, 4)));
		assert (!client.Write (kind, key, Bytes (17, 65)));
		assert (client.Write (kind, key, original));
		assert (!client.Write (kind, key, Bytes (19, 64)));
		assert (client.ReadPrivate (selector, record) == original.size ());
		assert (std::string_view (record.data (), original.size ())
			== std::string_view (reinterpret_cast<const char *> (original.data ()), original.size ()));
		assert (::chmod (path.c_str (), 0644) == 0);
		assert (!client.ReadPrivate (selector, record));
		assert (!client.Remove (kind, key));
		assert (::chmod (path.c_str (), 0600) == 0);
		const auto copy = root / "destinations" / "second-link";
		std::filesystem::create_hard_link (path, copy);
		assert (!client.ReadPrivate (selector, record));
		assert (!client.Remove (kind, key));
		assert (std::filesystem::remove (copy));
		assert (std::filesystem::remove (path));
		std::filesystem::create_symlink ("missing", path);
		assert (!client.ReadPrivate (selector, record));
		assert (!client.Write (kind, key, original));
		assert (!client.Remove (kind, key));
		assert (std::filesystem::remove (path));
		{
			std::ofstream out (path, std::ios::binary);
			out.write ("DK00", 4);
		}
		assert (::chmod (path.c_str (), 0600) == 0);
		assert (!client.ReadPrivate (selector, record));
		assert (!client.Write (kind, key, original));
		assert (std::filesystem::remove (path));
		assert (std::filesystem::create_directory (root / "parked"));
		std::filesystem::rename (root / "destinations", root / "parked" / "original");
		assert (!client.ReadPrivate (selector, record));
		std::filesystem::rename (root / "parked" / "original", root / "destinations");
		assert (std::filesystem::remove (root / "parked"));
	}

	{
		const auto kind = StorageArtifact::TrafficArchive;
		const auto name = "traffic-history-v1";
		const auto payload = Bytes (17, 392);
		assert (!client.Write (kind, "traffic-history", payload));
		assert (!client.Write (kind, name, Bytes (17, 391)));
		assert (!client.Write (kind, name, Bytes (17, 393)));
		assert (client.Write (kind, name, payload));
		std::array<char, 392> archive { };
		assert (client.ReadPrivate (name, archive) == archive.size ());
		assert (std::string_view (archive.data (), archive.size ())
			== std::string_view (reinterpret_cast<const char *> (payload.data ()), payload.size ()));
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (root / name));
		const auto absent = client.ReadPrivate (name, archive);
		assert (absent == 4 && std::string_view (archive.data (), absent) == "OIH0");
		// The absence marker cannot come from an existing file.
		{
			std::ofstream out (root / name);
			out << "OIH0";
		}
		assert (!::chmod ((root / name).c_str (), 0600));
		assert (!client.ReadPrivate (name, archive));
		assert (client.Remove (kind, name));
	}
	{
		const auto kind = StorageArtifact::FamilyReference;
		const auto name = "family-membership-v1";
		const auto payload = Bytes (17, 101);
		std::array<char, 101> record { };
		assert (client.ReadPrivate (name, record) == 4 && std::string_view (record.data (), 4) == "FAM0");
		assert (!client.Write (kind, "family/team.key", payload));
		assert (!client.Write (kind, name, Bytes (17, 69)));
		assert (!client.Write (kind, name, Bytes (17, 102)));
		assert (client.Write (kind, name, payload));
		assert (client.ReadPrivate (name, record) == record.size ());
		assert (std::string_view (record.data (), record.size ())
			== std::string_view (reinterpret_cast<const char *> (payload.data ()), payload.size ()));
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (root / name));
		{
			std::ofstream out (root / name);
			out << "FAM0";
		}
		assert (!::chmod ((root / name).c_str (), 0600));
		assert (!client.ReadPrivate (name, record));
		assert (client.Remove (kind, name));
	}
	{
		const auto kind = StorageArtifact::I2PControlCredential;
		const auto name = i2p::data::I2P_CONTROL_CREDENTIAL_LEAF;
		const auto payload = Bytes (23, 200);
		std::array<char, i2p::data::I2P_CONTROL_CREDENTIAL_MAX> record { };
		const auto marker = i2p::data::I2P_CONTROL_CREDENTIAL_ABSENT;
		assert (client.ReadPrivate (name, record) == marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
		assert (!client.Write (kind, "i2pcontrol.cert", payload));
		assert (!client.Write (kind, "../i2pcontrol.passwd", payload));
		assert (!client.Write (kind, name, { }));
		assert (!client.Write (kind, name, Bytes (23, i2p::data::I2P_CONTROL_CREDENTIAL_MAX + 1)));
		assert (client.Write (kind, name, payload));
		const auto path = root / name;
		struct stat status { };
		assert (::stat (path.c_str (), &status) == 0);
		assert ((status.st_mode & 0777) == 0600);
		assert (status.st_nlink == 1);
		std::vector<uint8_t> read;
		assert (ReadBack (path, read) && read == payload);
		assert (client.ReadPrivate (name, record) == payload.size ());
		assert (std::string_view (record.data (), payload.size ())
			== std::string_view (reinterpret_cast<const char *> (payload.data ()), payload.size ()));
		for (const auto & entry : std::filesystem::directory_iterator (root))
			assert (entry.path ().filename ().string ().find (".openi2pd-artifact-") == std::string::npos);
		// A non-private target, symlink or hardlink is refused.
		assert (!::chmod (path.c_str (), 0644));
		assert (!client.ReadPrivate (name, record));
		assert (!::chmod (path.c_str (), 0600));
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (path));
		// An existing file cannot spoof the absence marker.
		{
			std::ofstream out (path, std::ios::binary);
			out.write (marker.data (), static_cast<std::streamsize> (marker.size ()));
		}
		assert (!::chmod (path.c_str (), 0600));
		assert (!client.ReadPrivate (name, record));
		assert (client.Remove (kind, name));
		std::filesystem::create_symlink ("absent", path);
		assert (!client.Write (kind, name, payload));
		assert (!client.ReadPrivate (name, record));
		std::filesystem::remove (path);
		assert (client.Write (kind, name, payload));
		std::filesystem::create_hard_link (path, root / "credential-alias");
		assert (!client.ReadPrivate (name, record));
		assert (!client.Remove (kind, name));
		std::filesystem::remove (root / "credential-alias");
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (path));
	}

	const auto resultsDir = root / "sybil-analysis" / "results";
	const auto writePrivate = [&] (const std::filesystem::path & path, std::string_view contents)
	{
		std::ofstream out (path, std::ios::binary);
		assert (out);
		if (!contents.empty ()) out.write (contents.data (), static_cast<std::streamsize> (contents.size ()));
		out.close ();
		assert (::chmod (path.c_str (), 0600) == 0);
	};
	{
		const auto kind = StorageArtifact::BlindCacheFile;
		const auto name = std::string (i2p::data::BLIND_CACHE_STORAGE_LEAF);
		const auto marker = i2p::data::BLIND_CACHE_STORAGE_ABSENT;
		const auto path = root / name;
		std::vector<char> record (i2p::data::BLIND_CACHE_STORAGE_MAX);
		const auto readPrivate = [&] () { return client.ReadPrivate (name, std::span<char> (record)); };
		assert (readPrivate () == marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
		assert (!client.Write (kind, "router.blindcache", Bytes (1, 10)));
		assert (!client.Write (kind, "../router.blindcache.dat", Bytes (1, 10)));
		assert (!client.Write (kind, name, { }));
		assert (!client.Write (kind, name, Bytes (1, i2p::data::BLIND_CACHE_STORAGE_MAX + 1)));
		const auto payload = Bytes (26, 40000);
		assert (client.Write (kind, name, payload));
		struct stat status { };
		assert (::stat (path.c_str (), &status) == 0);
		assert ((status.st_mode & 0777) == 0600);
		assert (status.st_nlink == 1);
		std::vector<uint8_t> read;
		assert (ReadBack (path, read) && read == payload);
		assert (readPrivate () == payload.size ());
		assert (std::equal (payload.begin (), payload.end (), record.begin (),
			[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); }));
		assert (!::chmod (path.c_str (), 0644));
		std::fill (record.begin (), record.end (), 'x');
		assert (!readPrivate ());
		assert (std::all_of (record.begin (), record.end (), [] (char byte) { return byte == '\0'; }));
		assert (!::chmod (path.c_str (), 0600));
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (path));
		assert (readPrivate () == marker.size ());
		// A stored marker, zero-size file, symlink or hardlink is refused.
		writePrivate (path, marker);
		std::fill (record.begin (), record.end (), 'x');
		assert (!readPrivate ());
		assert (std::all_of (record.begin (), record.end (), [] (char byte) { return byte == '\0'; }));
		assert (client.Remove (kind, name));
		writePrivate (path, "");
		assert (!readPrivate ());
		assert (client.Remove (kind, name));
		std::filesystem::create_symlink ("absent", path);
		assert (!client.Write (kind, name, payload));
		assert (!readPrivate ());
		std::filesystem::remove (path);
		assert (client.Write (kind, name, payload));
		std::filesystem::create_hard_link (path, root / "blindcache-alias");
		std::fill (record.begin (), record.end (), 'x');
		assert (!readPrivate ());
		assert (std::all_of (record.begin (), record.end (), [] (char byte) { return byte == '\0'; }));
		assert (!client.Remove (kind, name));
		std::filesystem::remove (root / "blindcache-alias");
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (path));
	}
	{
		const auto kind = StorageArtifact::SybilBlocklist;
		const auto name = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_LEAF);
		const auto selector = std::string (i2p::data::SYBIL_STORAGE_BLOCKLIST_SELECTOR);
		const auto marker = i2p::data::SYBIL_STORAGE_BLOCKLIST_ABSENT;
		const auto path = root / ArtifactRelativePath (kind, name);
		assert (path == root / "sybil-analysis" / "blocklist-sybil.txt");
		std::vector<char> record (i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX);
		const auto readPrivate = [&] () { return client.ReadPrivate (selector, std::span<char> (record)); };
		assert (readPrivate () == marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
		assert (!client.Write (kind, "sybil-1.txt.gz", Bytes (1, 10)));
		assert (!client.Write (kind, "../blocklist-sybil.txt", Bytes (1, 10)));
		assert (!client.Write (kind, name, { }));
		assert (!client.Write (kind, name, Bytes (1, i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX + 1)));
		const auto payload = Bytes (24, 70000);
		assert (client.Write (kind, name, payload));
		struct stat status { };
		assert (::stat (path.c_str (), &status) == 0);
		assert ((status.st_mode & 0777) == 0600);
		assert (status.st_nlink == 1);
		std::vector<uint8_t> read;
		assert (ReadBack (path, read) && read == payload);
		assert (readPrivate () == payload.size ());
		assert (std::equal (payload.begin (), payload.end (), record.begin (),
			[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); }));
		i2p::data::InstallArtifactStorage (
			{ }, { }, [&client] (auto n, auto out) { return client.ReadPrivate (n, out); });
		const bool delegatedRead = i2p::fs::ReadPrivateLeaf (selector.c_str (), i2p::data::SYBIL_STORAGE_BLOCKLIST_MAX,
			[&] (std::string_view input)
			{
				return input.size () == payload.size ()
					&& std::equal (payload.begin (), payload.end (), input.begin (),
						[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); });
			});
		assert (delegatedRead);
		i2p::data::ClearArtifactStorage ();
		assert (!::chmod (path.c_str (), 0644));
		assert (!readPrivate ());
		assert (std::ranges::all_of (record, [] (char byte) { return !byte; }));
		assert (!::chmod (path.c_str (), 0600));
		assert (client.Remove (kind, name));
		assert (!std::filesystem::exists (path));
		assert (client.Remove (kind, name));
		assert (readPrivate () == marker.size ());
		assert (std::string_view (record.data (), marker.size ()) == marker);
		writePrivate (path, marker);
		assert (!readPrivate ());
		assert (client.Remove (kind, name));
		std::filesystem::create_symlink ("absent", path);
		assert (!client.Write (kind, name, Bytes (2, 16)));
		assert (!readPrivate ());
		std::filesystem::remove (path);
	}
	{
		const auto kind = StorageArtifact::SybilReport;
		const auto name0 = std::string ("sybil-0.txt.gz");
		const auto name1000 = std::string ("sybil-1000.txt.gz");
		const auto selector = "sybil-analysis/results/" + name0;
		std::vector<char> record (i2p::data::SYBIL_STORAGE_REPORT_MAX);
		const auto readReport
			= [&] (std::string_view key) { return client.ReadPrivate (key, std::span<char> (record)); };
		assert (!client.Write (kind, "sybil-01.txt.gz", Bytes (1, 10)));
		assert (!client.Write (kind, "../sybil-1.txt.gz", Bytes (1, 10)));
		assert (!client.Write (kind, name0, { }));
		assert (!client.Write (kind, name0, Bytes (1, i2p::data::SYBIL_STORAGE_REPORT_MAX + 1)));
		const auto payload = Bytes (25, 128);
		assert (client.Write (kind, name0, payload));
		assert (client.Write (kind, name1000, payload));
		const auto path0 = resultsDir / name0;
		assert (path0 == root / ArtifactRelativePath (kind, name0));
		std::vector<uint8_t> read;
		assert (ReadBack (path0, read) && read == payload);
		assert (readReport (selector) == payload.size ());
		assert (std::equal (payload.begin (), payload.end (), record.begin (),
			[] (uint8_t left, char right) { return left == static_cast<uint8_t> (right); }));
		const std::string missing = "sybil-analysis/results/sybil-5.txt.gz";
		std::ranges::fill (record, 'x');
		assert (!readReport (missing));
		assert (std::ranges::all_of (record, [] (char byte) { return !byte; }));
		std::vector<uint64_t> epochs;
		bool truncated = true;
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 1000, 0 }) && !truncated);
		writePrivate (resultsDir / "not-a-report.txt", "private");
		writePrivate (resultsDir / "sybil-01.txt.gz", "private");
		writePrivate (resultsDir / "sybil-5.txt.gz", "private");
		assert (::chmod ((resultsDir / "sybil-5.txt.gz").c_str (), 0644) == 0);
		std::filesystem::create_directory (resultsDir / "sybil-6.txt.gz");
		writePrivate (resultsDir / "sybil-8.txt.gz", "");
		std::filesystem::create_symlink (path0, resultsDir / "sybil-9.txt.gz");
		writePrivate (root / "outside-sybil.txt", "outside");
		std::filesystem::create_hard_link (root / "outside-sybil.txt", resultsDir / "sybil-7.txt.gz");
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 1000, 0 }) && !truncated);
		std::filesystem::remove (resultsDir / "not-a-report.txt");
		std::filesystem::remove (resultsDir / "sybil-01.txt.gz");
		std::filesystem::remove (resultsDir / "sybil-5.txt.gz");
		std::filesystem::remove (resultsDir / "sybil-6.txt.gz");
		std::filesystem::remove (resultsDir / "sybil-7.txt.gz");
		std::filesystem::remove (root / "outside-sybil.txt");
		std::filesystem::remove (resultsDir / "sybil-8.txt.gz");
		std::filesystem::remove (resultsDir / "sybil-9.txt.gz");
		// Nested results directory mode and symlink safety.
		assert (::chmod (resultsDir.c_str (), 0755) == 0);
		assert (!readReport (selector));
		assert (!client.Write (kind, "sybil-3000.txt.gz", payload));
		epochs = { 7 };
		truncated = true;
		assert (!client.ListReports (epochs, truncated));
		assert (epochs.empty () && !truncated);
		assert (::chmod (resultsDir.c_str (), 0700) == 0);
		std::filesystem::rename (resultsDir, root / "results-held");
		std::filesystem::create_directory_symlink (root / "results-held", resultsDir);
		assert (!readReport (selector));
		assert (!client.Write (kind, "sybil-3000.txt.gz", payload));
		epochs = { 7 };
		truncated = true;
		assert (!client.ListReports (epochs, truncated));
		std::filesystem::remove (resultsDir);
		std::filesystem::rename (root / "results-held", resultsDir);
		assert (readReport (selector) == payload.size ());
		// Oversize on-disk report is ignored and refused on read.
		writePrivate (resultsDir / "sybil-4242.txt.gz", std::string (i2p::data::SYBIL_STORAGE_REPORT_MAX + 1, 'x'));
		assert (!readReport ("sybil-analysis/results/sybil-4242.txt.gz"));
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 1000, 0 }) && !truncated);
		std::filesystem::remove (resultsDir / "sybil-4242.txt.gz");
		assert (!::chmod (path0.c_str (), 0644));
		assert (!readReport (selector));
		assert (!::chmod (path0.c_str (), 0600));
		std::filesystem::create_hard_link (path0, root / "report-alias");
		assert (!readReport (selector));
		assert (!client.Remove (kind, name0));
		std::filesystem::remove (root / "report-alias");
		assert (client.Remove (kind, name0));
		assert (!std::filesystem::exists (path0));
		assert (!readReport (selector));
		assert (client.ListReports (epochs, truncated));
		assert ((epochs == std::vector<uint64_t> { 1000 }) && !truncated);
		// 1025 valid reports: newest 1024 are returned, truncated true.
		for (uint64_t epoch = 1; epoch <= 1025; ++epoch)
			writePrivate (resultsDir / i2p::data::FormatSybilStorageReportName (epoch), "x");
		epochs = { 7 };
		truncated = true;
		assert (client.ListReports (epochs, truncated));
		assert (truncated);
		assert (epochs.size () == i2p::data::SYBIL_STORAGE_REPORT_LIST_LIMIT);
		assert (epochs.front () == 1025 && epochs.back () == 2);
	}
	// Managed identity leaves survive profile changes and removal.
	{
		const auto base = "managed-" + std::string (32, 'f');
		const auto identity = base + ".identity";
		const auto profile = base + ".profile";
		const auto first = Bytes (12, 64);
		assert (client.Write (StorageArtifact::TunnelIdentity, identity, first));
		assert (!client.Write (StorageArtifact::TunnelIdentity, identity, Bytes (13, 64)));
		assert (!client.Remove (StorageArtifact::TunnelIdentity, identity));
		assert (client.Write (StorageArtifact::TunnelProfile, profile, Bytes (14, 16)));
		assert (client.Write (StorageArtifact::TunnelProfile, profile, Bytes (15, 16)));
		assert (!client.Remove (StorageArtifact::TunnelProfile, profile));
		std::vector<uint8_t> read;
		assert (ReadBack (root / identity, read));
		assert (read == first);
	}
	// A multi-frame replacement publishes only complete records.
	{
		const auto name = Base32Identity (4);
		const auto tags = Bytes (17, 68 * 300);
		assert (client.Write (StorageArtifact::GarlicTags, name, tags));
		assert (!client.Write (StorageArtifact::GarlicTags, name, Bytes (18, 67)));
		std::vector<uint8_t> read;
		assert (ReadBack (root / "tags" / (name + ".tags"), read));
		assert (read == tags);
		assert (client.Remove (StorageArtifact::GarlicTags, name));
		assert (!std::filesystem::exists (root / "tags" / (name + ".tags")));
		assert (client.Write (StorageArtifact::AddressBookState, "addresses.csv", { }));
		assert (std::filesystem::file_size (root / "addressbook" / "addresses.csv") == 0);
		assert (client.Remove (StorageArtifact::AddressBookState, "addresses.csv"));
		assert (!std::filesystem::exists (root / "addressbook" / "addresses.csv"));
		const std::string mergeHeader (i2p::data::MERGE_CONFLICTS_HEADER);
		const std::vector<uint8_t> mergeBytes (mergeHeader.begin (), mergeHeader.end ());
		assert (client.Write (StorageArtifact::AddressBookState, "merge-conflicts.txt", mergeBytes));
		std::vector<uint8_t> merged;
		assert (ReadBack (root / "addressbook" / "merge-conflicts.txt", merged));
		assert (merged == mergeBytes);
		assert (!client.Write (StorageArtifact::AddressBookState, "merge-conflicts.txt", { }));
		assert (client.Remove (StorageArtifact::AddressBookState, "merge-conflicts.txt"));
		assert (!std::filesystem::exists (root / "addressbook" / "merge-conflicts.txt"));
	}

	// Replacement keeps one file and the newest bytes.
	{
		const auto bytes = Bytes (9, 128);
		assert (client.Write (StorageArtifact::RouterInfoCache, infoName, bytes));
		const auto path = root / ArtifactRelativePath (StorageArtifact::RouterInfoCache, infoName);
		std::vector<uint8_t> read;
		assert (ReadBack (path, read));
		assert (read == bytes);
		// No staging slot survives a successful write.
		const auto directory = path.parent_path ();
		for (const auto & entry : std::filesystem::directory_iterator (directory))
			assert (entry.path ().filename ().string ().find (".openi2pd-artifact-") == std::string::npos);
	}

	// Non-canonical names, unknown kinds and empty payloads are refused by
	// the client before they reach the worker.
	{
		assert (!client.Write (StorageArtifact::RouterInfoCache, "not-a-name", Bytes (1, 4)));
		assert (!client.Write (StorageArtifact::RouterInfoCache, "../" + infoName, Bytes (1, 4)));
		assert (!client.Write (StorageArtifact::PeerProfile, infoName + "/x", Bytes (1, 4)));
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, { }));
		assert (!client.Write (static_cast<StorageArtifact> (9), infoName, Bytes (1, 4)));
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (1, MAX_ARTIFACT_PAYLOAD_SIZE + 1)));
		assert (client.LastStatus () == DataStorageStatus::Rejected);
		// A rejection must not poison the live worker.
		assert (client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (3, 16)));
	}

	// The worker must refuse redirected writes and leave the sibling file intact.
	{
		const auto path = root / ArtifactRelativePath (StorageArtifact::RouterInfoCache, infoName);
		const auto outside = temporary.Path () / "outside.bin";
		{
			std::ofstream out (outside, std::ios::binary);
			out.write ("outside", 7);
		}
		std::filesystem::remove (path);
		std::filesystem::create_symlink (outside, path);
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (4, 16)));
		assert (std::filesystem::is_symlink (path));
		std::filesystem::remove (path);

		std::filesystem::create_hard_link (outside, path);
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (5, 16)));
		std::vector<uint8_t> read;
		assert (ReadBack (outside, read));
		assert (std::string (read.begin (), read.end ()) == "outside");
		std::filesystem::remove (path);
		std::filesystem::remove (outside);

		std::filesystem::create_directory (path);
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (6, 16)));
		std::filesystem::remove (path);

		assert (client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (7, 16)));
	}

	// A stale staging slot left by a killed worker is cleaned up by the
	// next write of the same artifact family, without touching the target.
	{
		const auto path = root / ArtifactRelativePath (StorageArtifact::PeerProfile, profileName);
		const auto directory = path.parent_path ();
		const auto stale = directory / ".openi2pd-artifact-3";
		{
			std::ofstream out (stale, std::ios::binary);
			out.write ("stale", 5);
		}
		assert (client.Write (StorageArtifact::PeerProfile, profileName, Bytes (8, 64)));
		assert (!std::filesystem::exists (stale));
	}

	// Removal is idempotent and only deletes the artifact.
	{
		assert (client.Remove (StorageArtifact::DestinationKeys, destinationName));
		const auto path = root / ArtifactRelativePath (StorageArtifact::DestinationKeys, destinationName);
		assert (!std::filesystem::exists (path));
		assert (client.Remove (StorageArtifact::DestinationKeys, destinationName));
		// A directory at the target is not removed by the artifact path.
		std::filesystem::create_directory (path);
		assert (!client.Remove (StorageArtifact::DestinationKeys, destinationName));
		assert (std::filesystem::is_directory (path));
		std::filesystem::remove (path);
	}

	// Restart: requests from the previous generation are gone, the
	// generation advances and writes keep working.
	{
		const auto generation = client.Generation ();
		client.Stop ();
		assert (!client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (2, 8)));
		assert (client.LastStatus () == DataStorageStatus::Rejected);
		assert (client.Start (root, error));
		assert (client.Generation () == generation + 1);
		assert (client.Write (StorageArtifact::RouterInfoCache, infoName, Bytes (2, 8)));
	}

	// A second client on the same root is a fresh generation but the same
	// on-disk artifact set.
	{
		client.Stop ();
		DataStorageClient second;
		assert (second.Start (root, error));
		assert (second.Generation () == 1);
		std::vector<uint8_t> read;
		assert (ReadBack (root / ArtifactRelativePath (StorageArtifact::RouterInfoCache, infoName), read));
		assert (read == Bytes (2, 8));
		second.Stop ();
	}
	// A stale generation list request is answered with typed Rejected
	// while a matching request on the same worker succeeds.
	{
		const int rootFd = ::open (root.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		assert (rootFd >= 0);
		struct stat rootStatus { };
		assert (::fstat (rootFd, &rootStatus) == 0);
		auto worker = SpawnWorker ("data-storage", { });
		assert (worker);
		auto & channel = worker->ChannelFd ();
		channel.SetEnforcementPolicy (EnforcementPolicy::Endpoint);
		auto setup = EncodeConfigureDataStorage (root.string (),
			static_cast<uint64_t> (rootStatus.st_dev), static_cast<uint64_t> (rootStatus.st_ino), 77);
		assert (setup);
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		assert (channel.SendWithFdUntil ({ MessageType::ConfigureDataStorage, 1, *setup }, rootFd, deadline));
		::close (rootFd);
		auto configReply = channel.ReceiveUntil (deadline);
		assert (configReply && *configReply);
		assert ((**configReply).type == MessageType::DataStorageReply);
		auto configDecoded = DecodeDataStorageReply ((**configReply).payload);
		assert (configDecoded && std::get<0> (*configDecoded) == static_cast<uint8_t> (DataStorageStatus::Ok)
			&& std::get<2> (*configDecoded) == 77);
		auto wrongGeneration = EncodeDataStorageListRequest (76, DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (wrongGeneration);
		assert (channel.SendUntil ({ MessageType::DataStorageListRequest, 2, *wrongGeneration }, deadline));
		auto rejectedReply = channel.ReceiveUntil (deadline);
		assert (rejectedReply && *rejectedReply);
		assert ((**rejectedReply).type == MessageType::DataStorageListReply);
		auto rejected = DecodeDataStorageListReply ((**rejectedReply).payload);
		assert (rejected && rejected->status == DataStorageStatus::Rejected
			&& rejected->kind == DATA_STORAGE_LIST_KIND_SYBIL_REPORT && rejected->generation == 77
			&& rejected->epochs.empty () && !rejected->truncated);
		auto correctGeneration = EncodeDataStorageListRequest (77, DATA_STORAGE_LIST_KIND_SYBIL_REPORT);
		assert (correctGeneration);
		assert (channel.SendUntil ({ MessageType::DataStorageListRequest, 3, *correctGeneration }, deadline));
		auto listedReply = channel.ReceiveUntil (deadline);
		assert (listedReply && *listedReply);
		assert ((**listedReply).type == MessageType::DataStorageListReply);
		auto listed = DecodeDataStorageListReply ((**listedReply).payload);
		assert (listed && listed->status == DataStorageStatus::Ok && listed->generation == 77
			&& listed->epochs.size () == i2p::data::SYBIL_STORAGE_REPORT_LIST_LIMIT && listed->truncated);
		// Send syntactically valid frames directly to the worker. A
		// wrong generation or class must never authorize this leaf.
		const auto selector = "destinations/" + Base32Identity (21) + ".4.dat";
		const auto readRequest = [&] (uint32_t id, uint32_t generation, uint8_t kind)
		{
			auto payload = EncodeReadPrivateInput (generation, 0, kind, selector);
			assert (payload);
			assert (channel.SendUntil ({ MessageType::ReadPrivateInput, id, *payload }, deadline));
			auto reply = channel.ReceiveUntil (deadline);
			assert (reply && *reply && (**reply).requestId == id);
			if (generation != 77 || kind != 25)
			{
				assert (IsCorrelatedError (**reply, MessageType::ReadPrivateInput, id));
				return;
			}
			assert ((**reply).type == MessageType::PrivateInputReply);
			const std::string_view response = (**reply).payload;
			assert (response.starts_with (*payload));
			PayloadReader fields (response.substr (payload->size ()));
			auto total = fields.ReadU32 ();
			assert (total && *total == i2p::data::DESTINATION_KEY_ABSENT.size ());
			auto marker = fields.ReadRaw (*total);
			assert (marker && *marker == i2p::data::DESTINATION_KEY_ABSENT && fields.Done ());
		};
		readRequest (4, 76, 25);
		readRequest (5, 77, 24);
		readRequest (6, 77, 25);
		worker->Stop ();
	}
#endif
	return 0;
}

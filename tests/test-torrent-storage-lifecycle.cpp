/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: storage capability lifecycle regressions.
 * Prepared for manual CI; checks bounded metadata and payload
 * administration.
 */
#include "../libi2pd_client/TorrentStorageWorker.h"
#include "../privsep/RunWorker.h"
#include <array>
#include <cassert>
#include <filesystem>
#include <string>
#include <fstream>
#if defined(__linux__) && !defined(__ANDROID__)
#include "../privsep/LinuxSandbox.h"
#include <unistd.h>
#endif
#include "privsep-test-executable.h"
#include "capability-skip.h"

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return i2p::test::SkipCapability ("storage workers refuse a root runner");
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	auto support = i2p::privsep::ProbeLinuxIsolation ();
	if (!support.filesystem) return i2p::test::SkipCapability ("kernel lacks required filesystem isolation");
	if (!support.seccompFilter) return i2p::test::SkipCapability ("kernel lacks required seccomp filtering");
	auto root
		= std::filesystem::temp_directory_path () / ("openi2pd-storage-lifecycle-" + std::to_string (::getpid ()));
	std::filesystem::create_directory (root);
	struct Cleanup
	{
		std::filesystem::path root;
		~Cleanup ()
		{
			std::error_code ec;
			std::filesystem::remove_all (root, ec);
		}
	} cleanup { root };
	i2p::torrents::TorrentStorageWorker worker;
	std::string error;
	assert (worker.Start (root, error));
	// Rejecting a second Start must preserve the running worker.
	assert (!worker.Start (root, error));
	assert (error.find ("already running") != std::string::npos);
	std::array<uint8_t, 4> bytes { 1, 2, 3, 4 };
	auto handle = worker.Register ("nested/payload.part", bytes.size (), error, true);
	assert (handle && worker.Write (handle, 0, bytes, error) && worker.Release (handle, error));
	assert (!worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error, true));
	assert (!std::filesystem::exists (root / "nested/payload"));
	assert (!worker.Promote ("../outside", "nested/payload", bytes.size (), error));
	assert (!worker.Promote ("nested/payload.part", "nested/payload", 99, error));
	assert (worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error));
	assert (worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error));
	assert (!std::filesystem::exists (root / "nested/payload.part"));
	assert (!worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error, true));
	std::filesystem::create_hard_link (root / "nested/payload", root / "nested/other");
	assert (!worker.Promote ("nested/other", "nested/payload", bytes.size (), error, true));
	std::filesystem::create_hard_link (root / "nested/payload", root / "nested/payload.part");
	assert (!worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error, true));
	std::filesystem::remove (root / "nested/other");
	assert (!worker.Promote ("nested/payload.part", "nested/payload", 99, error, true));
	assert (worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error, true));
	assert (!std::filesystem::exists (root / "nested/payload.part"));
	assert (std::filesystem::hard_link_count (root / "nested/payload") == 1);
	handle = worker.Register ("nested/payload.part", bytes.size (), error, true);
	assert (handle && worker.Release (handle, error));
	assert (!worker.Promote ("nested/payload.part", "nested/payload", bytes.size (), error));
	// Atomic metadata commits are bounded and never permit a general path
	// write.
	std::string state = ".openi2pd-state/" + std::string (40, 'a') + ".state";
	std::string large (48 * 1024, 'x');
	auto data = std::span<const uint8_t> (reinterpret_cast<const uint8_t *> (large.data ()), large.size ());
	assert (worker.ReplaceMetadata ("test.torrent", data, error));
	assert (std::filesystem::file_size (root / "test.torrent") == large.size ());
	assert (worker.ReplaceMetadata ("test.torrent", bytes, error));
	assert (std::filesystem::file_size (root / "test.torrent") == bytes.size ());
	assert (worker.ReplaceMetadata (state, bytes, error));
	assert (!worker.ReplaceMetadata ("arbitrary-key", bytes, error));
	assert (!worker.ReplaceMetadata ("nested/test.torrent", bytes, error));
	assert (!worker.ReplaceMetadata ("../test.resume", bytes, error));
	assert (!worker.ReplaceMetadata (".openi2pd-state/not-a-hash.state", bytes, error));
	std::filesystem::create_symlink (root / "test.torrent", root / "link.resume");
	assert (!worker.ReplaceMetadata ("link.resume", bytes, error));
	assert (!worker.RemoveMetadata ("link.resume", error));
	std::filesystem::create_hard_link (root / "test.torrent", root / "hard.resume");
	assert (!worker.ReplaceMetadata ("hard.resume", bytes, error));
	assert (!worker.RemoveMetadata ("hard.resume", error));
	std::filesystem::remove (root / "hard.resume");
	assert (worker.RemoveMetadata ("test.torrent", error));
	assert (worker.RemoveMetadata ("test.torrent", error));
	assert (worker.RemoveMetadata (state, error));
	// Killed-worker staging cannot grow with restart count. Full reserved
	// slots fail closed and preserve the last committed metadata instead
	// of clobbering.
	assert (worker.ReplaceMetadata ("test.resume", bytes, error));
	for (unsigned slot = 0; slot < 8; ++slot)
	{
		std::ofstream orphan (root / (".openi2pd-pending-" + std::to_string (slot)));
		orphan << "incomplete";
	}
	assert (!worker.ReplaceMetadata ("test.resume", data, error));
	assert (std::filesystem::file_size (root / "test.resume") == bytes.size ());
	for (unsigned slot = 0; slot < 8; ++slot)
		std::filesystem::remove (root / (".openi2pd-pending-" + std::to_string (slot)));
	assert (worker.ReplaceMetadata ("test.resume", data, error));
	assert (worker.RemoveMetadata ("test.resume", error));
	assert (!worker.RemoveEmptyDirectory ("nested", error));
	assert (!worker.Remove ("nested/payload", 99, error));
	assert (worker.Remove ("nested/payload", bytes.size (), error));
	assert (worker.Remove ("nested/payload", bytes.size (), error));
	assert (worker.Remove ("nested/payload.part", bytes.size (), error));
	assert (worker.RemoveEmptyDirectory ("nested", error));
	worker.Stop ();
	assert (!worker.RemoveMetadata ("test.torrent", error));
	// A completed stop can be followed by a fresh worker generation.
	assert (worker.Start (root, error));
	assert (worker.ReplaceMetadata ("restart.resume", bytes, error));
	assert (worker.RemoveMetadata ("restart.resume", error));
	worker.Stop ();
	{
		// A failed Start before spawning must not poison a later Start on the
		// same client object.
		i2p::torrents::TorrentStorageWorker failed;
		assert (!failed.Start (root / "missing-root", error));
		assert (!error.empty ());
		assert (failed.Start (root, error));
		assert (failed.AvailableBytes ().has_value ());
		failed.Stop ();
	}
	return 0;
#else
	return i2p::test::SkipCapability ("storage lifecycle fixture requires desktop Linux");
#endif
}

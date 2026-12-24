/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: isolated torrent storage regression.
 * Exercises descriptor-rooted IO, handle/range validation and denied
 * networking.
 * This executable is intended only for manually dispatched CI.
 */
#include "../libi2pd_client/TorrentStorageWorker.h"
#include "../libi2pd_client/Torrents.h"
#include "../privsep/TorrentStorage.h"
#include "../privsep/RunWorker.h"
#include <algorithm>
#include <array>
#include <functional>
#include <utility>
#include <vector>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#if defined(__linux__) && !defined(__ANDROID__)
#include "../privsep/LinuxSandbox.h"
#include <fcntl.h>
#include <cerrno>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "privsep-test-executable.h"
#include "capability-skip.h"

int main (int argc, char ** argv)
{
	i2p::privsep::PinTestExecutable (argv[0]);
	if (argc == 4 && std::string_view (argv[1]) == "--privsep-worker")
		return i2p::privsep::RunWorker (argv[2], argv[3]);
	using namespace i2p::privsep;
#ifndef NO_TORRENTS
	static_assert (TorrentScratchLimit == i2p::torrents::MAX_PIECE_LENGTH, "scratch slot must fit one maximum piece");
#endif
	assert (SafeStoragePath ("payload/files/part.bin"));
	for (auto path : { "", "/etc/passwd", "../outside", "a/../outside", "a//b", "a/./b", "a/", "a\\b", "C:escape" })
		assert (!SafeStoragePath (path));
	assert (!SafeStoragePath (std::string ("a\0b", 3)));
#if defined(__linux__) && !defined(__ANDROID__)
	if (::geteuid () == 0) return i2p::test::SkipCapability ("storage workers refuse a root runner");
	if (!i2p::test::CurrentIdentityAllowsWorkerSpawn ())
		return i2p::test::SkipCapability ("worker spawn requires no foreign supplementary groups");
	auto root = std::filesystem::temp_directory_path () / ("openi2pd-storage-worker-" + std::to_string (::getpid ()));
	std::filesystem::create_directory (root);
	struct Cleanup
	{
		std::filesystem::path path;
		~Cleanup ()
		{
			std::error_code ec;
			std::filesystem::remove_all (path, ec);
		}
	} cleanup { root };
	i2p::torrents::TorrentStorageWorker worker;
	std::string error;
	auto support = ProbeLinuxIsolation ();
	if (!support.filesystem) return i2p::test::SkipCapability ("kernel lacks required filesystem isolation");
	if (!support.seccompFilter) return i2p::test::SkipCapability ("kernel lacks required seccomp filtering");
	assert (worker.Start (root, error));
	{
		const auto name = ".openi2pd-state/" + std::string (40, 'a') + ".magnet";
		const std::array<uint8_t, 3> record { 'd', 'e', '\n' };
		assert (worker.ReplaceMetadata (name, record, error));
		std::vector<uint8_t> restored;
		assert (worker.ReadMetadata (name, restored, error));
		assert (restored == std::vector<uint8_t> (record.begin (), record.end ()));
		const std::vector<uint8_t> oversized (16 * 1024 + 1, 'x');
		assert (!worker.ReplaceMetadata (name, oversized, error));
		const auto startup = ".openi2pd-state/startup-v1";
		const std::array<uint8_t, 4> policy { 1, 0, 0, 2 };
		assert (worker.ReplaceMetadata (startup, policy, error));
		assert (!worker.ReplaceMetadata (startup, oversized, error));
		assert (worker.ReadMetadata (startup, restored, error));
		assert (std::equal (restored.begin (), restored.end (), policy.begin (), policy.end ()));
		assert (worker.RemoveMetadata (startup, error));
		const auto limits = ".openi2pd-state/limits-v1";
		const std::array<uint8_t, 11> rates { 1, 0, 0, 0, 0, 0, 0, 0, 1, 20, 40 };
		assert (worker.ReplaceMetadata (limits, rates, error));
		assert (!worker.ReplaceMetadata (limits, std::vector<uint8_t> (12, 0), error));
		assert (!worker.ReplaceMetadata (".openi2pd-state/limits-v2", rates, error));
		assert (worker.ReadMetadata (limits, restored, error));
		assert (std::equal (restored.begin (), restored.end (), rates.begin (), rates.end ()));
		assert (worker.RemoveMetadata (limits, error));
		const auto catalog = ".openi2pd-state/catalog-v1";
		assert (worker.ReplaceMetadata (catalog, record, error));
		assert (!worker.ReplaceMetadata (catalog, oversized, error));
		assert (!worker.ReplaceMetadata (".openi2pd-state/catalog-v2", record, error));
		assert (worker.ReadMetadata (catalog, restored, error));
		assert (restored == std::vector<uint8_t> (record.begin (), record.end ()));
		assert (worker.RemoveMetadata (catalog, error));
		for (const auto & invalid : { ".openi2pd-state/" + std::string (40, 'A') + ".magnet",
				 ".openi2pd-state/" + std::string (39, 'a') + ".magnet", name + ".backup",
				 std::string ("arbitrary.magnet") })
			assert (!worker.ReplaceMetadata (invalid, record, error));
		assert (worker.RemoveMetadata (name, error));
		const auto inbox = root / ".openi2pd-state" / "inbox";
		assert (::mkdir (inbox.c_str (), 0700) == 0);
		const auto file = inbox / "one.torrent";
		{
			std::ofstream out (file, std::ios::binary | std::ios::trunc);
			assert (out);
			out.write (reinterpret_cast<const char *> (record.data ()), record.size ());
			out.close ();
			assert (out);
		}
		assert (worker.ReadInbox (true, restored, error));
		assert (restored == std::vector<uint8_t> (record.begin (), record.end ()));
		assert (worker.ReadInbox (false, restored, error) && restored.empty ());
		const auto relative = file.lexically_relative (root);
		assert (!worker.Register (relative, record.size (), error, true));
		assert (!worker.Remove (relative, record.size (), error));
		assert (!worker.Promote (relative, "copy", record.size (), error));
		std::filesystem::create_hard_link (file, inbox / "two.torrent");
		std::filesystem::create_symlink (file, inbox / "link.torrent");
		assert (worker.ReadInbox (true, restored, error) && restored.empty ());
		std::filesystem::rename (inbox, root / "withdrawn");
		assert (!worker.ReadInbox (true, restored, error));
	}
	auto handle = worker.Register ("nested/piece.bin", 8, error, true);
	assert (handle);
	assert (!worker.Register ("missing/new.bin", 8, error));
	assert (!std::filesystem::exists (root / "missing"));
	assert (!worker.Register ("nested/piece.bin", 9, error));
	assert (std::filesystem::file_size (root / "nested/piece.bin") == 8);
	auto reader = worker.Register ("nested/piece.bin", 8, error);
	assert (reader);
	std::array<uint8_t, 4> sent { 1, 2, 3, 4 }, received { };
	const auto available = worker.AvailableBytes ();
	assert (available && !(*available % (1024 * 1024)));
	const auto scratch = worker.OpenScratch (error);
	assert (scratch && !worker.OpenScratch (error));
	assert (worker.Write (scratch, TorrentScratchLimit - sent.size (), sent, error));
	assert (!worker.Write (scratch, TorrentScratchLimit - 1, sent, error));
	assert (worker.Read (scratch, TorrentScratchLimit - sent.size (), received, error) && sent == received);
	assert (worker.Release (scratch, error) && !worker.Read (scratch, 0, received, error));
	assert (!worker.Write (reader, 2, sent, error));
	assert (worker.Write (handle, 2, sent, error));
	assert (worker.Read (reader, 2, received, error) && sent == received);
	assert (worker.Release (reader, error));
	assert (worker.Read (handle, 2, received, error) && sent == received);
#ifndef NO_TORRENTS
	{
		i2p::torrents::TorrentFile file (root / "nested/piece.bin", 8);
		file.SetRootDir (root);
		file.SetIsPart (false);
		auto backend = std::shared_ptr<i2p::torrents::TorrentStorageWorker> (&worker, [] (auto *) { });
		file.SetStorageWorker (backend, root);
		assert (file.Load (2, received.data (), received.size ()) && received == sent);
		assert (file.Save (0, sent.data (), sent.size ()));
		assert (file.Load (0, received.data (), received.size ()) && received == sent);
		using namespace i2p::torrents;
		std::function<void ()> held;
		auto slot = PieceScratch::Open (root, backend, [&held] (std::function<void ()> job)
		{
			assert (!held);
			held = std::move (job);
			return true;
		});
		assert (slot);
		std::vector<uint8_t> data (PieceScratch::Threshold + 1, 0x66);
		std::array<uint8_t, SHA_DIGEST_LENGTH> hash;
		assert (SHA1 (data.data (), data.size (), hash.data ()));
		Piece large (data.size (), hash.data ()), blocked (data.size (), hash.data ());
		large.SetScratch (slot);
		blocked.SetScratch (slot);
		const auto first = large.AcquireBlockRequest ();
		assert (first && !blocked.AcquireBlockRequest ());
		assert (large.BlockReceived (data.data (), first->length, 0));
		large.Reset ();
		auto stale = std::exchange (held, nullptr);
		assert (blocked.AcquireBlockRequest ());
		stale ();
		blocked.ClearAllRequests ();
		auto output = std::make_shared<TorrentFile> (root / "nested/large", data.size ());
		output->SetRootDir (root);
		output->SetStorageWorker (backend, root);
		const std::vector<PieceFileFragment> layout { { output, 0, 0, data.size () } };
		while (auto lease = large.AcquireBlockRequest ())
		{
			assert (large.BlockReceived (data.data () + lease->offset, lease->length, lease->offset));
			assert (!large.HasData () && held);
			std::exchange (held, nullptr) ();
		}
		assert (large.IsComplete () && large.NeedsDiskHash () && !large.IsVerified ());
		assert (!large.IncludeInBitfield (BitfieldUse::Resume));
		large.SetIsSaving (true);
		assert (large.WriteVerifiedPayload (layout, large.GetBlockEpoch ()));
		assert (large.IsVerified () && !large.HasData () && blocked.AcquireBlockRequest ());
		assert (output->Load (data.size () - received.size (), received.data (), received.size ()));
		assert (std::equal (received.begin (), received.end (), data.begin ()));
	}
#endif

	assert (!worker.Write (handle, 6, sent, error));
	assert (!worker.Read (handle, UINT64_MAX, received, error));
	assert (!worker.Read (handle + 1, 0, received, error));
	assert (!worker.Register ("../escape", 1, error));
	std::filesystem::create_symlink (root.parent_path (), root / "redirect");
	assert (!worker.Register ("redirect/escape", 1, error, true));
	// An existing hardlink must not allow mutation of an inode outside the
	// root.
	auto outside = root.parent_path () / (root.filename ().string () + "-outside");
	{
		auto fd = ::open (outside.c_str (), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
		assert (fd >= 0);
		::close (fd);
	}
	std::filesystem::create_hard_link (outside, root / "hardlink");
	assert (!worker.Register ("hardlink", 1, error, true));
	std::filesystem::remove (outside);
	// A hard link added after registration must revoke writes
	// through the cached handle and must not gain a third name.
	std::filesystem::create_hard_link (root / "nested/piece.bin", outside);
	assert (!worker.Write (handle, 0, sent, error));
	assert (!worker.Promote ("nested/piece.bin", "nested/final", 8, error));
	assert (!std::filesystem::exists (root / "nested/final"));
	assert (std::filesystem::hard_link_count (outside) == 2);
	std::filesystem::remove (outside);
	assert (worker.Write (handle, 0, sent, error));
	assert (worker.Release (handle, error));
	assert (!worker.Read (handle, 0, received, error));
	worker.Stop ();
	assert (!worker.AvailableBytes ());
	assert (!worker.Read (handle, 0, received, error));
	auto pid = ::fork ();
	assert (pid >= 0);
	if (!pid)
	{
		auto profile = GetLinuxSandboxProfile (WorkerClass::Storage);
		profile.restrictFilesystemReads = true;
		profile.writablePaths = { root.string () };
		if (!ApplyLinuxSandbox (profile)) ::_exit (1);
		errno = 0;
		auto forbidden = ::open ("/etc/passwd", O_RDONLY | O_CLOEXEC);
		if (forbidden >= 0)
		{
			::close (forbidden);
			::_exit (1);
		}
		if (errno != EACCES) ::_exit (1);
		auto socket = ::socket (AF_INET, SOCK_STREAM, 0);
		if (socket >= 0)
		{
			::close (socket);
			::_exit (1);
		}
		socket = ::socket (AF_INET6, SOCK_DGRAM, 0);
		if (socket >= 0)
		{
			::close (socket);
			::_exit (1);
		}
#ifdef SYS_io_uring_setup
		errno = 0;
		if (::syscall (SYS_io_uring_setup, 1, nullptr) != -1 || errno != EACCES) ::_exit (1);
#endif
#ifdef SYS_pidfd_getfd
		errno = 0;
		if (::syscall (SYS_pidfd_getfd, -1, -1, 0) != -1 || errno != EACCES) ::_exit (1);
#endif
#if defined(__x86_64__)
		errno = 0;
		if (::syscall (SYS_socket | 0x40000000U, AF_INET, SOCK_STREAM, 0) != -1 || errno != EACCES) ::_exit (1);
#endif
		::_exit (0);
	}
	int status = 0;
	assert (::waitpid (pid, &status, 0) == pid);
	assert (WIFEXITED (status) && WEXITSTATUS (status) == 0);
	return 0;
#else
	return i2p::test::SkipCapability ("storage isolation fixture requires desktop Linux");
#endif
}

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
#include "../privsep/Protocol.h"
#include "../privsep/Worker.h"
#include <chrono>
#include <fcntl.h>
#include <cerrno>
#include <optional>
#include <string_view>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "privsep-test-executable.h"
#include "capability-skip.h"
#include "TemporaryDirectory.h"

#if defined(__linux__) && !defined(__ANDROID__)
#ifndef NO_TORRENTS
namespace i2p::torrents
{
struct PeerRequestLedgerTestAccess
{
	static void OfferAll (PeerConnection & peer)
	{
		peer.m_RemoteBitfield.resize (peer.m_Torrent->GetNumPieces ());
		peer.m_RemoteBitfield.set ();
	}
};
}
#endif

namespace
{
struct RawTorrentStorageWorker
{
	i2p::privsep::ChildProcess process;
	uint32_t next = 0;

	std::optional<bool> Request (i2p::privsep::StorageOperation operation, std::string_view fields)
	{
		using namespace i2p::privsep;
		PayloadWriter request;
		request.WriteU8 (static_cast<uint8_t> (operation));
		request.WriteRaw (fields);
		const auto id = ++next;
		if (!process.ChannelFd ().Send ({ MessageType::TorrentStorageRequest, id, request.Data () }, 5000))
			return std::nullopt;
		auto reply = process.ChannelFd ().Receive (5000);
		if (!reply || !*reply) return std::nullopt;
		const auto & message = **reply;
		if (message.requestId != id) return std::nullopt;
		if (message.type == MessageType::Error) return false;
		if (message.type != MessageType::TorrentStorageReply || message.payload.empty ()) return std::nullopt;
		return message.payload.front () == '\0';
	}
};

/*
 * A raw worker channel is required here because the public client rejects
 * lexically invalid paths before sending. The worker is the security
 * boundary and must reject them even after a prior ENOENT left errno
 * stale in its process.
 */
void TestInvalidPathsAfterMissing ()
{
	using namespace i2p::privsep;
	const i2p::test::TemporaryDirectory temporary;
	const auto rawRoot = temporary.CreateWorkerRoot ();
	const int rootFd = ::open (rawRoot.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	assert (rootFd >= 0);
	struct stat rootStatus { };
	assert (::fstat (rootFd, &rootStatus) == 0);
	auto child = SpawnWorker ("torrent-storage", { });
	assert (child);
	RawTorrentStorageWorker raw;
	raw.process = std::move (*child);
	PayloadWriter setup;
	assert (setup.WritePath (rawRoot.string ()));
	setup.WriteU64BE (static_cast<uint64_t> (rootStatus.st_dev));
	setup.WriteU64BE (static_cast<uint64_t> (rootStatus.st_ino));
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
	assert (raw.process.ChannelFd ().SendWithFdUntil (
		{ MessageType::ConfigureTorrentStorage, ++raw.next, setup.Data () }, rootFd, deadline));
	::close (rootFd);
	auto configured = raw.process.ChannelFd ().ReceiveWithFdUntil (deadline);
	assert (configured && *configured && (**configured).fd < 0);
	assert ((**configured).message.type == MessageType::TorrentStorageReply);
	assert ((**configured).message.payload == std::string (1, '\0'));

	const auto encodePath = [] (PayloadWriter & writer, std::string_view path) { assert (writer.WritePath (path)); };
	const auto removeRequest = [&] (std::string_view path, uint64_t length)
	{
		PayloadWriter fields;
		encodePath (fields, path);
		fields.WriteU64BE (length);
		return raw.Request (StorageOperation::Remove, fields.Data ());
	};
	const auto removeDirectoryRequest = [&] (std::string_view path)
	{
		PayloadWriter fields;
		encodePath (fields, path);
		return raw.Request (StorageOperation::RemoveDirectory, fields.Data ());
	};
	const auto removeMetadataRequest = [&] (std::string_view path)
	{
		PayloadWriter fields;
		encodePath (fields, path);
		return raw.Request (StorageOperation::MetadataRemove, fields.Data ());
	};
	const auto promoteRequest
		= [&] (std::string_view source, std::string_view target, uint64_t length, bool recoverOnly)
	{
		PayloadWriter fields;
		encodePath (fields, source);
		encodePath (fields, target);
		fields.WriteU64BE (length);
		return raw.Request (
			recoverOnly ? StorageOperation::RecoverPromotion : StorageOperation::Promote, fields.Data ());
	};

	const std::array<uint8_t, 4> payload { 1, 2, 3, 4 };
	std::filesystem::create_directory (rawRoot / "complete");
	{
		std::ofstream output (rawRoot / "complete" / "payload", std::ios::binary | std::ios::trunc);
		assert (output);
		output.write (reinterpret_cast<const char *> (payload.data ()), payload.size ());
		output.close ();
		assert (output);
	}

	// Missing parent is an idempotent removal and leaves ENOENT as the
	// worker's current errno; the following lexically invalid path must
	// still be refused.
	auto result = removeRequest ("missing-dir/payload.bin", payload.size ());
	assert (result && *result);
	result = removeRequest ("../outside", payload.size ());
	assert (result && !*result);
	result = removeRequest ("complete/missing.bin", payload.size ());
	assert (result && *result);

	result = removeDirectoryRequest ("missing-dir/sub");
	assert (result && *result);
	result = removeDirectoryRequest ("../outside");
	assert (result && !*result);
	result = removeDirectoryRequest ("complete/missing-dir");
	assert (result && *result);

	const std::string stateName = ".openi2pd-state/" + std::string (40, 'a') + ".magnet";
	result = removeMetadataRequest (stateName);
	assert (result && *result);
	const auto statePath = rawRoot / ".openi2pd-state";
	assert (::mkdir (statePath.c_str (), 0700) == 0);
	result = removeMetadataRequest (stateName);
	assert (result && *result);
	assert (::chmod (statePath.c_str (), 0777) == 0);
	result = removeMetadataRequest (stateName);
	assert (result && !*result);
	assert (::chmod (statePath.c_str (), 0700) == 0);

	// A missing promotion source is idempotent only when the completed
	// target is already valid; a lexically invalid recover or normal path
	// is always refused even after that ENOENT.
	result = promoteRequest ("missing-dir/source.part", "complete/payload", payload.size (), false);
	assert (result && *result);
	result = promoteRequest ("../outside", "complete/payload", payload.size (), false);
	assert (result && !*result);
	result = promoteRequest ("complete/source.part", "../outside", payload.size (), false);
	assert (result && !*result);
	result = promoteRequest ("missing-dir/source.part", "complete/payload", payload.size (), true);
	assert (result && !*result);
	result = promoteRequest ("../outside", "complete/payload", payload.size (), true);
	assert (result && !*result);

	raw.process.ChannelFd ().Close ();
	raw.process.Stop (1000);
}
}
#endif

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
	auto support = ProbeLinuxIsolation ();
	if (!support.filesystem) return i2p::test::SkipCapability ("kernel lacks required filesystem isolation");
	if (!support.seccompFilter) return i2p::test::SkipCapability ("kernel lacks required seccomp filtering");
	// Reserve a private sibling for cross-root link checks.
	std::optional<i2p::test::TemporaryDirectory> temporary (std::in_place);
	const auto root = temporary->CreateWorkerRoot ();
	i2p::torrents::TorrentStorageWorker worker;
	std::string error;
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
		bool admit = false;
		auto slot = PieceScratch::Open (root, backend,
			[&held, &admit] (std::function<void ()> job)
			{
				if (!admit) return false;
				assert (!held);
				held = std::move (job);
				return true;
			});
		assert (slot);
		std::vector<uint8_t> data (PieceScratch::Threshold + 1, 0x66);
		std::array<uint8_t, SHA_DIGEST_LENGTH> hash;
		assert (SHA1 (data.data (), data.size (), hash.data ()));
		constexpr size_t pieceLength = 2 * PieceScratch::Threshold;
		auto torrent = Torrent::CreateV1 ("staged", { { "a", pieceLength }, { "b", data.size () } }, pieceLength,
			{ Torrent::InfoHash { }, hash });
		assert (torrent && torrent->SetFilePriorities ({ 1, 1 }));
		auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
		PeerRequestLedgerTestAccess::OfferAll (*peer);
		auto & blocked = torrent->GetPiece (0);
		auto & large = torrent->GetPiece (1);
		large.SetScratch (slot);
		blocked.SetScratch (slot);
		const auto first = large.AcquireBlockRequest ();
		assert (first && !blocked.AcquireBlockRequest ());
		const auto reserved = large.GetRequestRank (false);
		assert (reserved && !reserved->partial && !large.GetRequestRank (true));
		assert (!large.BlockReceived (data.data (), first->length, 0) && !held);
		const auto refused = large.GetRequestRank (false);
		assert (refused && !refused->partial && large.IsRequested () && !large.HasBlock (0));
		admit = true;
		assert (large.BlockReceived (data.data (), first->length, 0));
		const auto staged = large.GetRequestRank (true);
		assert (staged && staged->partial && !large.HasData () && held);
		assert (!large.IncludeInBitfield (BitfieldUse::Advertise));
		// The first piece now has higher priority but cannot open
		// another scratch slot. Continue the piece holding the slot.
		assert (torrent->SetFilePriorities ({ 2, 1 }));
		const auto continuation = torrent->SelectNextBlockToRequest (peer);
		assert (continuation && continuation->index == 1 && continuation->offset == first->length);
		large.ReleaseBlock (continuation->offset, continuation->epoch);
		assert (!large.IsRequested () && large.HasBlock (0) && !blocked.AcquireBlockRequest ());
		large.Reset ();
		const auto reset = large.GetRequestRank (true);
		assert (reset && !reset->partial && !large.AcquireBlockRequest (staged->epoch));
		auto stale = std::exchange (held, nullptr);
		const auto preferred = torrent->SelectNextBlockToRequest (peer);
		assert (preferred && preferred->index == 0 && preferred->offset == 0);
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
		assert (!large.GetRequestRank (false));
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
	std::filesystem::create_symlink (temporary->Path (), root / "redirect");
	assert (!worker.Register ("redirect/escape", 1, error, true));
	assert (!std::filesystem::exists (temporary->Path () / "escape"));
	// An existing hardlink must not allow mutation of an inode outside the
	// root.
	const auto outside = temporary->Path () / "outside";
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
	TestInvalidPathsAfterMissing ();
	// This file is readable by the test identity and outside the delegated root.
	const int probe = ::open (outside.c_str (), O_CREAT | O_EXCL | O_RDONLY | O_CLOEXEC, 0600);
	assert (probe >= 0);
	::close (probe);
	auto pid = ::fork ();
	assert (pid >= 0);
	if (!pid)
	{
		// Destroy the copied guard before confinement. The parent still owns the tree.
		temporary.reset ();
		auto profile = GetLinuxSandboxProfile (WorkerClass::Storage);
		profile.restrictFilesystemReads = true;
		profile.writablePaths = { root.string () };
		if (!ApplyLinuxSandbox (profile)) ::_exit (1);
		errno = 0;
		auto forbidden = ::open (outside.c_str (), O_RDONLY | O_CLOEXEC);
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
	assert (std::filesystem::is_regular_file (root / "nested/piece.bin"));
	return 0;
#else
	return i2p::test::SkipCapability ("storage isolation fixture requires desktop Linux");
#endif
}

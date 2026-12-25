/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test torrents creator.
 *
 * Creates a multi-file torrent from temporary files and compares
 * independently constructed info bytes, covering cross-file piece
 * hashing, zero-length entries, path/symlink rejection and no-follow
 * atomic state I/O.
 *
 */

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include "Timestamp.h"
#include "TorrentsCreator.h"
#ifndef NO_TORRENTS
int main ()
{
	using namespace i2p::torrents;
	namespace fs = std::filesystem;
	auto root = fs::temp_directory_path ()
		/ ("openi2pd-creator-" + std::to_string (std::chrono::steady_clock::now ().time_since_epoch ().count ()));
	assert (fs::create_directory (root));
	fs::create_directory (root / "payload");
	std::string first (12000, 'a'), second (10000, 'b');
	{
		std::ofstream out (root / "payload/a", std::ios::binary);
		out << first;
	}
	{
		std::ofstream out (root / "payload/b", std::ios::binary);
		out << second;
	}
	{
		std::ofstream out (root / "payload/empty", std::ios::binary);
	}
	// Automatic sizes follow Java 2.14.1 Storage: 64 KiB up to 5 MiB,
	// 128 KiB up to 10 MiB, 256 KiB above; growth only above 21845 pieces.
	assert (SelectTorrentPieceLength (1) == 64 * 1024);
	assert (SelectTorrentPieceLength (5ULL * 1024 * 1024) == 64 * 1024);
	assert (SelectTorrentPieceLength (5ULL * 1024 * 1024 + 1) == 128 * 1024);
	assert (SelectTorrentPieceLength (10ULL * 1024 * 1024) == 128 * 1024);
	assert (SelectTorrentPieceLength (10ULL * 1024 * 1024 + 1) == 256 * 1024);
	assert (SelectTorrentPieceLength (uint64_t { 1 } << 30) == 256 * 1024);
	assert (SelectTorrentPieceLength (uint64_t { 64 } << 30) == 4 * 1024 * 1024);
	assert (SelectTorrentPieceLength (100, MIN_PIECE_LENGTH) == MIN_PIECE_LENGTH);
	assert (SelectTorrentPieceLength (100, MAX_PIECE_LENGTH) == MAX_PIECE_LENGTH);
	assert (!SelectTorrentPieceLength (100, MIN_PIECE_LENGTH + 1));
	assert (!SelectTorrentPieceLength (100, MAX_PIECE_LENGTH + 1));
	assert (!SelectTorrentPieceLength (100, MAX_PIECE_LENGTH * 2));
	assert (!SelectTorrentPieceLength (MAX_TORRENT_LENGTH));
	assert (!SelectTorrentPieceLength (MAX_TORRENT_LENGTH + 1));
	assert (!SelectTorrentPieceLength (0));

	TorrentCreateOptions options;
	options.pieceLength = MIN_PIECE_LENGTH;
	uint64_t observedBytes = 0, observedTotal = 0;
	size_t observedFiles = 0;
	options.progress = [&] (uint64_t done, uint64_t total, size_t files, size_t all)
	{
		assert (done >= observedBytes && done <= total && files <= all);
		observedBytes = done;
		observedTotal = total;
		observedFiles = files;
	};
	std::string error;
	const auto autoDateBefore = static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ());
	auto torrent = CreateTorrentFromPath (root, "payload", options, error);
	const auto autoDateAfter = static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ());
	assert (observedBytes == first.size () + second.size () && observedTotal == observedBytes && observedFiles == 3);
	options.progress = { };
	assert (torrent && error.empty () && torrent->GetNumPieces () == 2 && torrent->GetFiles ().size () == 3);
	// Native creation always records an automatic Unix-second creation date
	// and serializes it canonically.
	assert (torrent->GetCreationDate ());
	assert (*torrent->GetCreationDate () >= autoDateBefore && *torrent->GetCreationDate () <= autoDateAfter);
	const auto automaticContent = torrent->CreateTorrentFileContent ();
	assert (automaticContent.find ("13:creation datei") != std::string::npos);
	{
		Torrent reparsedAutomatic (automaticContent);
		assert (reparsedAutomatic.GetError () == eTorrentErrorNoError);
		assert (reparsedAutomatic.GetCreationDate () == torrent->GetCreationDate ());
		assert (reparsedAutomatic.GetInfoHash () == torrent->GetInfoHash ());
	}
	std::string bytes = first + second;
	Torrent::InfoHash hash;
	SHA1 (reinterpret_cast<const uint8_t *> (bytes.data ()), MIN_PIECE_LENGTH, hash.data ());
	// Exact independently constructed info bytes check cross-file piece
	// hashing
	// and deterministic enumeration, including the empty file entry.
	std::vector<Torrent::InfoHash> hashes { hash };
	SHA1 (reinterpret_cast<const uint8_t *> (bytes.data () + MIN_PIECE_LENGTH), bytes.size () - MIN_PIECE_LENGTH,
		hash.data ());
	hashes.push_back (hash);
	auto expected = Torrent::CreateV1 (
		"payload", { { "a", first.size () }, { "b", second.size () }, { "empty", 0 } }, MIN_PIECE_LENGTH, hashes);
	assert (expected && torrent->GetInfoHash () == expected->GetInfoHash ());
	assert (expected->GetCreationDate ());
	assert (!torrent->IsComplete ());

	// Optional creation metadata is validated before hashing, serialized
	// canonically and does not alter the info hash. Empty fields are omitted.
	TorrentCreateOptions metaOptions;
	metaOptions.pieceLength = MIN_PIECE_LENGTH;
	metaOptions.creationDate = 1700000000;
	metaOptions.comment = "caf\xc3\xa9\tline\nnext";
	metaOptions.createdBy = "openi2pd test";
	auto withMeta = CreateTorrentFromPath (root, "payload", metaOptions, error);
	assert (withMeta && withMeta->GetCreationDate () == 1700000000);
	assert (withMeta->GetMetaComment () == metaOptions.comment && withMeta->GetCreatedBy () == metaOptions.createdBy);
	assert (withMeta->GetInfoHash () == torrent->GetInfoHash ());
	{
		const auto content = withMeta->CreateTorrentFileContent ();
		assert (content.find ("13:creation datei1700000000e") != std::string::npos);
		assert (content.find ("7:comment") != std::string::npos);
		assert (content.find ("10:created by") != std::string::npos);
		Torrent reparsedMeta (content);
		assert (reparsedMeta.GetError () == eTorrentErrorNoError);
		assert (reparsedMeta.GetCreationDate () == 1700000000);
		assert (reparsedMeta.GetMetaComment () == metaOptions.comment);
		assert (reparsedMeta.GetCreatedBy () == metaOptions.createdBy);
		assert (reparsedMeta.GetInfoHash () == torrent->GetInfoHash ());
	}

	metaOptions.creationDate = 0;
	metaOptions.comment.clear ();
	metaOptions.createdBy.clear ();
	auto blankMeta = CreateTorrentFromPath (root, "payload", metaOptions, error);
	assert (blankMeta && blankMeta->GetCreationDate () == 0);
	assert (blankMeta->GetMetaComment ().empty () && blankMeta->GetCreatedBy ().empty ());
	{
		const auto content = blankMeta->CreateTorrentFileContent ();
		assert (content.find ("13:creation datei0e") != std::string::npos);
		assert (content.find ("7:comment") == std::string::npos);
		assert (content.find ("10:created by") == std::string::npos);
		Torrent reparsedBlank (content);
		assert (reparsedBlank.GetError () == eTorrentErrorNoError);
		assert (reparsedBlank.GetCreationDate () == 0);
		assert (reparsedBlank.GetMetaComment ().empty () && reparsedBlank.GetCreatedBy ().empty ());
	}

	// Exact bounds accept; one extra byte is rejected before any hashing.
	const std::string maxComment (1024, 'c'), maxCreatedBy (255, 'b');
	metaOptions.creationDate = 1700000001;
	metaOptions.comment = maxComment;
	metaOptions.createdBy = maxCreatedBy;
	auto maxMeta = CreateTorrentFromPath (root, "payload", metaOptions, error);
	assert (maxMeta && maxMeta->GetMetaComment () == maxComment && maxMeta->GetCreatedBy () == maxCreatedBy);
	metaOptions.comment = maxComment + "x";
	assert (!CreateTorrentFromPath (root, "payload", metaOptions, error));
	assert (error == "invalid creation comment");
	metaOptions.comment = maxComment;
	metaOptions.createdBy = maxCreatedBy + "x";
	assert (!CreateTorrentFromPath (root, "payload", metaOptions, error));
	assert (error == "invalid creation created-by");

	const std::string invalidComment[] = { std::string (1, '\x7f'), std::string (1, '\x01'),
		std::string ("\xc2\x85", 2), std::string ("\xff", 1) };
	for (const auto & bad : invalidComment)
	{
		metaOptions.comment = bad;
		metaOptions.createdBy = maxCreatedBy;
		int progressCalls = 0;
		metaOptions.progress = [&] (uint64_t, uint64_t, size_t, size_t) { ++progressCalls; };
		assert (!CreateTorrentFromPath (root, "payload", metaOptions, error));
		assert (error == "invalid creation comment" && progressCalls == 0);
		metaOptions.progress = { };
		metaOptions.comment = maxComment;
		metaOptions.createdBy = bad;
		assert (!CreateTorrentFromPath (root, "payload", metaOptions, error));
		assert (error == "invalid creation created-by");
	}
	metaOptions.comment = maxComment;
	metaOptions.createdBy = maxCreatedBy;
	metaOptions.creationDate = -1;
	assert (!CreateTorrentFromPath (root, "payload", metaOptions, error));
	assert (error == "invalid creation date");
	metaOptions.creationDate = 1700000000;
	metaOptions.comment.clear ();
	metaOptions.createdBy.clear ();

	// CreateV1 accepts the defaulted metadata parameter while old callers
	// stay source-compatible, and rejects invalid metadata itself.
	{
		Torrent::CreationMetadata directMeta;
		directMeta.creationDate = 1234567890;
		directMeta.comment = "direct comment";
		directMeta.createdBy = "direct creator";
		auto direct = Torrent::CreateV1 ("payload",
			{ { "a", first.size () }, { "b", second.size () }, { "empty", 0 } }, MIN_PIECE_LENGTH, hashes, { }, false,
			directMeta);
		assert (direct && direct->GetCreationDate () == 1234567890);
		assert (direct->GetMetaComment () == directMeta.comment && direct->GetCreatedBy () == directMeta.createdBy);
		assert (direct->GetInfoHash () == torrent->GetInfoHash ());
		Torrent::CreationMetadata badMeta;
		badMeta.comment = std::string (1025, 'x');
		assert (!Torrent::CreateV1 ("payload", { { "a", first.size () }, { "b", second.size () } },
			MIN_PIECE_LENGTH, hashes, { }, false, badMeta));
		badMeta = { };
		badMeta.createdBy = std::string (256, 'x');
		assert (!Torrent::CreateV1 ("payload", { { "a", first.size () }, { "b", second.size () } },
			MIN_PIECE_LENGTH, hashes, { }, false, badMeta));
		badMeta = { };
		badMeta.comment = std::string ("\xc2\x85", 2);
		assert (!Torrent::CreateV1 ("payload", { { "a", first.size () }, { "b", second.size () } },
			MIN_PIECE_LENGTH, hashes, { }, false, badMeta));
		badMeta = { };
		badMeta.creationDate = -1;
		assert (!Torrent::CreateV1 ("payload", { { "a", first.size () }, { "b", second.size () } },
			MIN_PIECE_LENGTH, hashes, { }, false, badMeta));
	}

	// Imported creation date and unknown extras survive rewrites exactly
	// once and remain typed.
	{
		const std::string info (reinterpret_cast<const char *> (torrent->GetInfo ().data ()),
			torrent->GetInfo ().size ());
		const auto withExtras = CreateDictionary ({ { "creation date", "i1700000000e" },
			{ "url-list", CreateList ({ CreateByteString ("http://seed.i2p/file") }) }, { "x-extra", "i7e" },
			{ "info", info } });
		Torrent imported (withExtras);
		assert (imported.GetError () == eTorrentErrorNoError);
		assert (imported.GetCreationDate () == 1700000000);
		assert (imported.GetInfoHash () == torrent->GetInfoHash ());
		const auto rewritten = imported.CreateTorrentFileContent ();
		assert (!rewritten.empty ());
		assert (rewritten.find ("13:creation datei1700000000e") != std::string::npos);
		assert (rewritten.find ("creation date") == rewritten.rfind ("creation date"));
		assert (rewritten.find ("8:url-list") != std::string::npos);
		assert (rewritten.find ("7:x-extra") != std::string::npos);
		Torrent reparsed (rewritten);
		assert (reparsed.GetError () == eTorrentErrorNoError);
		assert (reparsed.GetCreationDate () == 1700000000);
		assert (reparsed.GetInfoHash () == torrent->GetInfoHash ());
		const auto rewrittenAgain = reparsed.CreateTorrentFileContent ();
		assert (!rewrittenAgain.empty ());
		assert (rewrittenAgain.find ("creation date") == rewrittenAgain.rfind ("creation date"));

		Torrent absent (CreateDictionary ({ { "info", info } }));
		assert (absent.GetError () == eTorrentErrorNoError && !absent.GetCreationDate ());
		const auto absentRewrite = absent.CreateTorrentFileContent ();
		assert (!absentRewrite.empty () && absentRewrite.find ("creation date") == std::string::npos);
		Torrent negative (CreateDictionary ({ { "creation date", "i-1e" }, { "info", info } }));
		assert (negative.GetError () == eTorrentErrorMalformedMetaInfo);
		Torrent malformed (CreateDictionary ({ { "creation date", "i12x" }, { "info", info } }));
		assert (malformed.GetError () == eTorrentErrorMalformedMetaInfo);
		Torrent wrongType (CreateDictionary ({ { "creation date", "3:123" }, { "info", info } }));
		assert (wrongType.GetError () == eTorrentErrorMalformedMetaInfo);
	}
	options.privateTorrent = true;
	options.trackers = { { "http://first.i2p/a", "http://backup.i2p/a" }, { "udp://second.i2p/a" } };
	auto privateTorrent = CreateTorrentFromPath (root, "payload", options, error);
	assert (privateTorrent && privateTorrent->IsPrivate () && privateTorrent->GetTrackerTiers () == options.trackers);
	assert (privateTorrent->GetInfoHash () != torrent->GetInfoHash ());
	// A private torrent without a tracker cannot discover peers and must
	// fail closed, matching the Java manager's "no I2P trackers" policy.
	options.trackers.clear ();
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	options.privateTorrent = false;
	auto publicTrackerless = CreateTorrentFromPath (root, "payload", options, error);
	assert (publicTrackerless && !publicTrackerless->HasExplicitTrackers ());
	assert (publicTrackerless->GetAnnounce ().empty ());
	assert (publicTrackerless->CreateTorrentFileContent ().find ("announce") == std::string::npos);

	auto single = CreateTorrentFromPath (root, "payload/a", options, error);
	assert (single && single->IsSingleFile () && single->GetName () == "a");
	options.pieceLength = MAX_PIECE_LENGTH;
	auto maxPiece = CreateTorrentFromPath (root, "payload", options, error);
	assert (maxPiece && maxPiece->GetPieceLength () == MAX_PIECE_LENGTH && maxPiece->GetNumPieces () == 1);
	options.pieceLength = MAX_PIECE_LENGTH + 1;
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	options.pieceLength = MAX_PIECE_LENGTH * 2;
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	options.pieceLength = MIN_PIECE_LENGTH;
	assert (!CreateTorrentFromPath (root, "../escape", options, error));
	assert (!CreateTorrentFromPath (root, root / "payload", options, error));
	assert (!CreateTorrentFromPath (root, "payload/empty", options, error));
	options.pieceLength = MIN_PIECE_LENGTH + 1;
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	options.pieceLength = MIN_PIECE_LENGTH;
#ifndef _WIN32
	fs::create_symlink (root / "payload/a", root / "link");
	assert (!CreateTorrentFromPath (root, "link", options, error));
	fs::create_symlink (root / "payload/a", root / "payload/link");
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	fs::remove (root / "payload/link");
	fs::create_directory_symlink (root / "payload", root / "alias");
	assert (!CreateTorrentFromPath (root, "alias/a", options, error));
#endif
	options.cancelled = [] { return true; };
	assert (!CreateTorrentFromPath (root, "payload", options, error));
	assert (WriteFileAtomicNoFollow (root, "state", "one", 3, error));
	assert (WriteFileAtomicNoFollow (root, "state", "two", 3, error));
	std::vector<uint8_t> state;
	assert (ReadFileBoundedNoFollow (root, "state", 100, state, error));
	assert (std::string (state.begin (), state.end ()) == "two");
	assert (!WriteFileAtomicNoFollow (root, "payload", "x", 1, error));
	assert (!WriteFileAtomicNoFollow (root, "../escape", "x", 1, error));
#ifndef _WIN32
	assert (!WriteFileAtomicNoFollow (root, "link", "x", 1, error));
	fs::create_hard_link (root / "state", root / "state-alias");
	assert (!WriteFileAtomicNoFollow (root, "state", "x", 1, error));
#endif
	fs::remove_all (root);
	return 0;
}
#else
int main ()
{
	return 0;
}
#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test torrent bencode.
 *
 * Checks bencode metainfo parsing and creation bounds: piece/name
 * validation, 64-bit length limits, file-count and depth caps, path
 * sanitization and collisions, and bounded torrent-file reads.
 *
 */

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Torrents.h"
#include "TorrentsControl.h"

#ifndef NO_TORRENTS

using namespace i2p::torrents;

// 4 TiB does not fit in a 32-bit size_t. The constant and every length
// comparison must therefore be performed in 64 bits. The piece and
// piece-count bounds match Java I2PSnark Storage.java.
static_assert (MAX_PIECE_LENGTH == 64ULL * 1024 * 1024, "limit must match Java I2PSnark");
static_assert (MAX_NUM_TORRENT_PIECES == 64ULL * 1024, "limit must match Java I2PSnark");
static_assert (MAX_TORRENT_LENGTH == (uint64_t { 4 } << 40), "limit must stay at 4 TiB");
static_assert (static_cast<uint64_t> (MAX_PIECE_LENGTH) * MAX_NUM_TORRENT_PIECES == MAX_TORRENT_LENGTH,
	"total limit must match Java I2PSnark");
static_assert (MAX_TORRENT_LENGTH > std::numeric_limits<uint32_t>::max (), "limit must exceed 32-bit size_t");
static_assert (MAX_TORRENT_METADATA_SIZE == 8 * 1024 * 1024, "metainfo ceiling is 8 MiB");
static_assert (MAX_PEER_METADATA_SIZE == 1638400, "BEP 9 peer metadata must match Java ExtensionHandler");
static_assert (MAX_PEER_METADATA_SIZE == MAX_NUM_TORRENT_PIECES * 20 * 5 / 4,
	"BEP 9 peer metadata must stay derived from Java piece cap");
static_assert (
	MAX_PEER_METADATA_SIZE < MAX_TORRENT_METADATA_SIZE, "peer metadata ceiling is distinct from local metainfo");
static_assert (MAX_CONTROL_FILE_BYTES == MAX_TORRENT_METADATA_SIZE, "control/startup shares the metainfo ceiling");

static std::string Bytes (std::string_view value)
{
	return std::to_string (value.size ()) + ":" + std::string (value);
}

static std::string Int (int64_t value)
{
	return "i" + std::to_string (value) + "e";
}

static std::string Dict (std::initializer_list<std::pair<std::string, std::string>> items)
{
	std::string result ("d");
	for (const auto & [key, value] : items)
	{
		result += Bytes (key);
		result += value;
	}
	result += "e";
	return result;
}

static std::string List (const std::vector<std::string> & items)
{
	std::string result ("l");
	for (const auto & item : items) result += item;
	result += "e";
	return result;
}

[[maybe_unused]] static std::string List (std::initializer_list<std::string> items)
{
	return List (std::vector<std::string> (items));
}

static std::string DeepList (size_t depth)
{
	return std::string (depth, 'l') + std::string (depth, 'e');
}

static std::string Pieces (size_t numPieces, char fill = 'A')
{
	return std::string (numPieces * SHA_DIGEST_LENGTH, fill);
}

static std::string SingleFileInfo (
	uint64_t length, size_t pieceLength, size_t numHashes, const std::string & name = "file.bin")
{
	return Dict ({ { "length", Int ((int64_t)length) }, { "name", Bytes (name) },
		{ "piece length", Int ((int64_t)pieceLength) }, { "pieces", Bytes (Pieces (numHashes)) } });
}

static std::string MultiFileInfo (
	const std::vector<std::pair<uint64_t, std::vector<std::string>>> & files, size_t pieceLength, size_t numHashes)
{
	std::vector<std::string> entries;
	for (const auto & [length, components] : files)
	{
		std::vector<std::string> path;
		for (const auto & component : components) path.push_back (Bytes (component));
		entries.push_back (Dict ({ { "length", Int ((int64_t)length) }, { "path", List (path) } }));
	}
	return Dict ({ { "files", List (entries) }, { "name", Bytes ("root") },
		{ "piece length", Int ((int64_t)pieceLength) }, { "pieces", Bytes (Pieces (numHashes)) } });
}

static std::string MakeTorrentFile (
	const std::string & info, const std::string & announce = "http://tracker.i2p/announce")
{
	return Dict ({ { "announce", Bytes (announce) }, { "info", info } });
}

static void ExpectMalformed (std::string_view data)
{
	Torrent torrent (data);
	assert (torrent.GetError () != eTorrentErrorNoError);
}

static void TestDictionaryValuesRequired ()
{
	for (const std::string_view malformed : { "d1:ae", "d1:ai1e1:be", "d1:ad1:bee", "d1:ald1:beee" })
	{
		assert (ParseDictionary (malformed) == 0);
		auto [fields, consumed] = ExtractDictionary (malformed);
		assert (consumed == 0);
		assert (fields.empty ());
	}
	// The same invalid child must not be accepted through list fallback.
	assert (ParseList ("ld1:aee") == 0);
	for (const std::string_view valid : { "de", "d1:ai1ee", "d1:adee", "d1:a0:e" })
	{
		assert (ParseDictionary (valid) == valid.size ());
		auto [fields, consumed] = ExtractDictionary (valid);
		assert (consumed == valid.size ());
		assert (fields.size () == (valid == "de" ? 0U : 1U));
	}

	// Required metadata can be valid while an ignored trailing key lacks
	// its value. Both the top-level and info dictionary must reject it.
	auto content = MakeTorrentFile (SingleFileInfo (16384, 16384, 1));
	content.insert (content.size () - 1, "1:z");
	ExpectMalformed (content);
	auto info = SingleFileInfo (16384, 16384, 1);
	info.insert (info.size () - 1, "1:z");
	content = MakeTorrentFile (info);
	ExpectMalformed (content);
}

static void TestValidSingleFile ()
{
	auto data = MakeTorrentFile (SingleFileInfo (16384, 16384, 1));
	Torrent torrent (data);
	assert (torrent.GetError () == eTorrentErrorNoError);
	assert (torrent.GetName () == "file.bin");
	assert (torrent.GetLength () == 16384);
	assert (torrent.GetPieceLength () == 16384);
	assert (torrent.GetNumPieces () == 1);
	assert (torrent.IsSingleFile ());
	assert (torrent.GetFiles ().size () == 1);
	assert (torrent.GetFiles ().front ()->GetFullFilePath ().generic_string () == "file.bin");
	assert (torrent.GetFiles ().front ()->GetFileLength () == 16384);
}

static void TestKnownFieldTypes ()
{
	const auto validInfo = SingleFileInfo (16384, 16384, 1);
	for (const std::string key : { "announce", "comment", "created by" })
		ExpectMalformed (Dict ({ { key, Int (1) }, { "info", validInfo } }));

	auto infoWith = [] (std::string_view field, const std::string & encoded)
	{
		return Dict ({ { "length", field == "length" ? encoded : Int (16384) },
			{ "name", field == "name" ? encoded : Bytes ("file.bin") },
			{ "piece length", field == "piece length" ? encoded : Int (16384) },
			{ "pieces", field == "pieces" ? encoded : Bytes (Pieces (1)) },
			{ "private", field == "private" ? encoded : Int (0) },
			{ "meta version", field == "meta version" ? encoded : Int (2) } });
	};
	for (const std::string key : { "length", "piece length", "meta version" })
		ExpectMalformed (MakeTorrentFile (infoWith (key, Bytes ("0"))));
	for (const std::string key : { "name", "pieces" }) ExpectMalformed (MakeTorrentFile (infoWith (key, Int (1))));
	ExpectMalformed (MakeTorrentFile (infoWith ("private", List ({ }))));
	ExpectMalformed (MakeTorrentFile (infoWith ("private", Dict ({ }))));

	// A malformed per-file length must not become a zero-length file.
	// Its valid sibling makes the overall piece count otherwise correct.
	const auto validFile = Dict ({ { "length", Int (16384) }, { "path", List ({ Bytes ("data") }) } });
	for (const auto & wrongLength : { Bytes ("0"), List ({ }), Dict ({ }) })
	{
		const auto badFile = Dict ({ { "length", wrongLength }, { "path", List ({ Bytes ("empty") }) } });
		ExpectMalformed (MakeTorrentFile (Dict ({ { "files", List ({ badFile, validFile }) },
			{ "name", Bytes ("root") }, { "piece length", Int (16384) }, { "pieces", Bytes (Pieces (1)) } })));
	}
	auto multi = MultiFileInfo ({ { 0, { "empty" } }, { 16384, { "data" } } }, 16384, 1);
	Torrent validZeroLength (MakeTorrentFile (multi));
	assert (validZeroLength.GetError () == eTorrentErrorNoError);
	assert (validZeroLength.GetFiles ().front ()->GetFileLength () == 0);
	// Field presence is independent of whether its type was valid.
	multi.insert (multi.size () - 1, Bytes ("length") + Bytes ("0"));
	ExpectMalformed (MakeTorrentFile (multi));

	const std::string boundedAnnounce (MAX_TRACKER_ANNOUNCE_LENGTH, 'a');
	Torrent boundary (MakeTorrentFile (validInfo, boundedAnnounce));
	assert (boundary.GetError () == eTorrentErrorNoError);
	assert (boundary.GetAnnounce () == boundedAnnounce);
	ExpectMalformed (MakeTorrentFile (validInfo, boundedAnnounce + "a"));
	Torrent unknownField (Dict ({ { "info", validInfo }, { "x", Int (1) } }));
	assert (unknownField.GetError () == eTorrentErrorNoError);
}

static std::string InfoWithPrivate (const std::string & encoded)
{
	return Dict ({ { "length", Int (16384) }, { "name", Bytes ("file.bin") }, { "piece length", Int (16384) },
		{ "pieces", Bytes (Pieces (1)) }, { "private", encoded } });
}

static void TestPrivateMarker ()
{
	// BEP 27 legacy byte-string markers match Java I2PSnark 2.14.1
	// alongside the integer form. Keep the original info bytes and
	// infohash across parse and rewrite, and expose the marker to the
	// private-swarm policy.
	const std::vector<std::pair<std::string, bool>> valid { { Int (1), true }, { Int (0), false },
		{ Bytes ("1"), true }, { Bytes ("0"), false } };
	for (const auto & [encoded, expectedPrivate] : valid)
	{
		const auto info = InfoWithPrivate (encoded);
		Torrent torrent (MakeTorrentFile (info));
		assert (torrent.GetError () == eTorrentErrorNoError);
		assert (torrent.IsPrivate () == expectedPrivate);
		assert (torrent.GetLength () == 16384 && torrent.GetNumPieces () == 1);
		const std::vector<uint8_t> expectedInfo (info.begin (), info.end ());
		assert (torrent.GetInfo () == expectedInfo);
		Torrent::InfoHash expectedHash;
		assert (SHA1 (reinterpret_cast<const uint8_t *> (info.data ()), info.size (), expectedHash.data ()));
		assert (torrent.GetInfoHash () == expectedHash);
		const auto preview = Torrent::PreviewMetainfo (MakeTorrentFile (info));
		assert (preview && preview->length == 16384 && preview->isPrivate == expectedPrivate);
		auto rewritten = torrent.CreateTorrentFileContent ();
		assert (!rewritten.empty ());
		Torrent reparsed (rewritten);
		assert (reparsed.GetError () == eTorrentErrorNoError);
		assert (reparsed.IsPrivate () == expectedPrivate);
		assert (reparsed.GetInfo () == expectedInfo);
		assert (reparsed.GetInfoHash () == expectedHash);
		i2p::data::IdentHash peer { };
		peer.Fill (1);
		assert (torrent.AddPeerCandidate (peer, ePeerConnectionOriginPEX, 1000) == !expectedPrivate);
		const auto magnet = BuildTorrentMagnet (torrent);
		assert (expectedPrivate ? magnet.empty () : !magnet.empty ());
	}

	// Java treats every non-1 value as public. Reject malformed,
	// oversized and wrong-type markers fail-closed instead.
	const std::vector<std::string> malformed { Int (-1), Int (2), Int (100), Bytes (""), Bytes ("2"), Bytes ("01"),
		Bytes ("true"), Bytes (" 1"), Bytes ("10"), Bytes (std::string (4096, '1')), List ({ }), Dict ({ }), "i01e",
		"i1", "l1:1e", "1x" };
	for (const auto & encoded : malformed)
	{
		Torrent torrent (MakeTorrentFile (InfoWithPrivate (encoded)));
		assert (torrent.GetError () != eTorrentErrorNoError);
		assert (!torrent.IsPrivate ());
	}

	// Duplicate private markers remain rejected by bencode validation.
	auto duplicate = InfoWithPrivate (Bytes ("1"));
	duplicate.insert (duplicate.size () - 1, Bytes ("private") + Int (1));
	ExpectMalformed (MakeTorrentFile (duplicate));
}

static void TestValidMultiFile ()
{
	auto data = MakeTorrentFile (MultiFileInfo ({ { 100, { "dir", "a.txt" } }, { 200, { "b.txt" } } }, 16384, 1));
	Torrent torrent (data);
	assert (torrent.GetError () == eTorrentErrorNoError);
	assert (!torrent.IsSingleFile ());
	assert (torrent.GetLength () == 300);
	assert (torrent.GetNumPieces () == 1);
	assert (torrent.GetFiles ().size () == 2);
	auto it = torrent.GetFiles ().begin ();
	assert ((*it)->GetFullFilePath ().generic_string () == "dir/a.txt");
	assert ((*it)->GetFileLength () == 100);
	++it;
	assert ((*it)->GetFullFilePath ().generic_string () == "b.txt");
	assert ((*it)->GetFileLength () == 200);
}

static void TestTruncatedAndMalformed ()
{
	assert (Torrent (std::string_view { }).GetError () != eTorrentErrorNoError);
	ExpectMalformed ("d");
	ExpectMalformed ("d4:info");
	ExpectMalformed ("d4:infod4:name3:abce"); // missing dictionary terminator
	ExpectMalformed ("d4:infod4:name0:e"); // empty name
	ExpectMalformed ("d4:infoi1e"); // info must be a dictionary
	ExpectMalformed ("d4:infod4:name3:abc"); // truncated value
	ExpectMalformed ("d4:infod4:name03:abce"); // leading zero in string length
	ExpectMalformed ("d4:infod4:name3:abcee"); // trailing dictionary terminator mismatch
	ExpectMalformed (
		"d4:infod4:lengthi01e4:name1:a4:piece lengthi16384e6:pieces20:AAAAAAAAAAAAAAAAAAAAee"); // leading zero in integer
	ExpectMalformed (
		"d4:infod4:lengthi-1e4:name1:a4:piece lengthi16384e6:pieces20:AAAAAAAAAAAAAAAAAAAAee"); // negative length
	ExpectMalformed (
		"d4:infod4:lengthi16384e4:name1:a4:piece lengthi1e6:pieces20:AAAAAAAAAAAAAAAAAAAAee"); // piece length too small
	ExpectMalformed ("d8:announce1:a8:announce1:be"); // duplicate dictionary key

	auto valid = MakeTorrentFile (SingleFileInfo (16384, 16384, 1));
	ExpectMalformed (valid.substr (0, valid.size () - 1)); // truncated
	ExpectMalformed (valid + "junk"); // trailing data changes the parsed object
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (16384, 16384, 1)) + "e");
}

static void TestDepthAndBounds ()
{
	auto info = SingleFileInfo (16384, 16384, 1);
	auto nested = MakeTorrentFile (Dict ({
		{ "announce", Bytes ("http://tracker.i2p/announce") }, { "info", info },
		{ "x", DeepList (12) } // deeper than the parser's bound of 10
	}));
	ExpectMalformed (nested);

	// Piece hash count must match the length/piece-length pair exactly.
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (32768, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (16384, 16384, 2)));
	ExpectMalformed (MakeTorrentFile (Dict ({ { "length", Int (16384) }, { "name", Bytes ("file.bin") },
		{ "piece length", Int (16384) }, { "pieces", Bytes (std::string (SHA_DIGEST_LENGTH + 1, 'A')) } })));

	// Java I2PSnark resource bounds: the maximum piece length and piece
	// count are accepted, and one step above either is rejected.
	{
		const auto maxPiece = MakeTorrentFile (SingleFileInfo (MAX_PIECE_LENGTH, MAX_PIECE_LENGTH, 1));
		Torrent accepted (maxPiece);
		assert (accepted.GetError () == eTorrentErrorNoError);
		assert (accepted.GetPieceLength () == MAX_PIECE_LENGTH);
		assert (accepted.GetNumPieces () == 1);
		ExpectMalformed (MakeTorrentFile (SingleFileInfo (MAX_PIECE_LENGTH + 1, MAX_PIECE_LENGTH + 1, 1)));
		ExpectMalformed (MakeTorrentFile (SingleFileInfo (MAX_PIECE_LENGTH * 2, MAX_PIECE_LENGTH * 2, 1)));
	}
	// 65536 minimum-size pieces are accepted by the preview parser
	// without allocating the piece table; one more piece is rejected.
	{
		const uint64_t maxPiecesLength = static_cast<uint64_t> (MAX_NUM_TORRENT_PIECES) * MIN_PIECE_LENGTH;
		const auto accepted = Torrent::PreviewMetainfo (
			MakeTorrentFile (SingleFileInfo (maxPiecesLength, MIN_PIECE_LENGTH, MAX_NUM_TORRENT_PIECES)));
		assert (accepted && accepted->length == maxPiecesLength && !accepted->isPrivate);
		const auto rejected = Torrent::PreviewMetainfo (MakeTorrentFile (
			SingleFileInfo (maxPiecesLength + MIN_PIECE_LENGTH, MIN_PIECE_LENGTH, MAX_NUM_TORRENT_PIECES + 1)));
		assert (!rejected);
	}

	// The native eager block-status budget caps 64 MiB pieces at 1024
	// pieces (64 GiB) even within the nominal Java limits. The length
	// is representable only on 64-bit size_t hosts.
	if (sizeof (size_t) > sizeof (uint32_t))
	{
		const size_t blocksPerPiece = (MAX_PIECE_LENGTH + REQUEST_BLOCK_SIZE - 1) / REQUEST_BLOCK_SIZE;
		const size_t maxPieces = MAX_TORRENT_BLOCKS / blocksPerPiece;
		const uint64_t budgetLength = static_cast<uint64_t> (maxPieces) * MAX_PIECE_LENGTH;
		const auto accepted
			= Torrent::PreviewMetainfo (MakeTorrentFile (SingleFileInfo (budgetLength, MAX_PIECE_LENGTH, maxPieces)));
		assert (accepted && accepted->length == budgetLength);
		const auto rejected = Torrent::PreviewMetainfo (
			MakeTorrentFile (SingleFileInfo (budgetLength + MAX_PIECE_LENGTH, MAX_PIECE_LENGTH, maxPieces + 1)));
		assert (!rejected);
	}

	// A nominal 4 TiB payload requires 64 MiB pieces x 65536 pieces,
	// which exceeds MAX_TORRENT_BLOCKS (1024 pieces at 4096 blocks per
	// piece); the parser rejects it fail-closed instead of allocating.
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (MAX_TORRENT_LENGTH, MAX_PIECE_LENGTH, 1)));
	// The length check happens in 64 bits: one past the limit must never
	// wrap back into an accepted length.
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (MAX_TORRENT_LENGTH + 1, MAX_PIECE_LENGTH, 1)));
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (MAX_TORRENT_LENGTH + 1, MIN_PIECE_LENGTH, 1)));
	// 4 GiB is the first length that does not fit in an ILP32 size_t. It
	// is rejected either by the size_t check (32-bit) or by the
	// piece-count/hash consistency check (64-bit).
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (uint64_t { 1 } << 32, MIN_PIECE_LENGTH, 1)));

	// Two individually valid file lengths must not overflow the total
	// length bound.
	ExpectMalformed (MakeTorrentFile (
		MultiFileInfo ({ { MAX_TORRENT_LENGTH, { "a" } }, { MAX_TORRENT_LENGTH, { "b" } } }, MIN_PIECE_LENGTH, 1)));

	// File count is bounded before unbounded metadata can create files.
	std::vector<std::pair<uint64_t, std::vector<std::string>>> tooManyFiles;
	for (size_t i = 0; i <= MAX_NUM_TORRENT_FILES; i++)
		tooManyFiles.emplace_back (1, std::vector<std::string> { "f" + std::to_string (i) });
	ExpectMalformed (MakeTorrentFile (MultiFileInfo (tooManyFiles, MIN_PIECE_LENGTH, 1)));
}

static void TestPathSanitisation ()
{
	// Traversal, absolute and control-character components are rejected.
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { ".." } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "." } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "/etc/passwd" } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "\\windows\\system32" } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { std::string ("a\0b", 3) } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { std::string ("a\037b", 3) } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { std::string (255 + 1, 'a') } } }, 16384, 1)));

	// Embedded separators are sanitised into a single safe component.
	auto separated = MakeTorrentFile (MultiFileInfo ({ { 1, { "a/b" } } }, 16384, 1));
	Torrent separatedTorrent (separated);
	assert (separatedTorrent.GetError () == eTorrentErrorNoError);
	assert (separatedTorrent.GetFiles ().front ()->GetFullFilePath ().generic_string () == "a_b");

	// Valid UTF-8 names are preserved byte for byte.
	auto utf8 = MakeTorrentFile (MultiFileInfo ({ { 1, { "caf\xc3\xa9" } } }, 16384, 1));
	Torrent utf8Torrent (utf8);
	assert (utf8Torrent.GetError () == eTorrentErrorNoError);
	const auto utf8Path = utf8Torrent.GetFiles ().front ()->GetFullFilePath ().generic_u8string ();
	assert (std::string (reinterpret_cast<const char *> (utf8Path.data ()), utf8Path.size ()) == "caf\xc3\xa9");
}

static void TestCollidingPaths ()
{
	// Exact duplicate.
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "a" } }, { 1, { "a" } } }, 16384, 1)));

	// Two different encodings can sanitise to the same component.
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "a/b" } }, { 1, { "a_b" } } }, 16384, 1)));

	// A file cannot also be a directory used by another file.
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "a" } }, { 1, { "a", "b" } } }, 16384, 1)));
	ExpectMalformed (MakeTorrentFile (MultiFileInfo ({ { 1, { "a", "b" } }, { 1, { "a" } } }, 16384, 1)));
}

static void TestRequiredName ()
{
	// An empty or missing root name leaves no safe download path even
	// though
	// the other metadata fields can be individually valid.
	ExpectMalformed (MakeTorrentFile (SingleFileInfo (16384, 16384, 1, "")));
	ExpectMalformed (MakeTorrentFile (
		Dict ({ { "length", Int (16384) }, { "piece length", Int (16384) }, { "pieces", Bytes (Pieces (1)) } })));
	ExpectMalformed (MakeTorrentFile (
		Dict ({ { "files",
					List (std::vector<std::string> { Dict (
						{ { "length", Int (1) }, { "path", List (std::vector<std::string> { Bytes ("a") }) } }) }) },
			{ "piece length", Int (16384) }, { "pieces", Bytes (Pieces (1)) } })));

	Torrent emptyName (MakeTorrentFile (SingleFileInfo (16384, 16384, 1, "")));
	assert (!emptyName.IsValid ());
}

// A v2-only info dictionary is structurally valid but unsupported. The
// engine must record the version error instead of accepting a torrent
// with an empty piece table; both the add path and the ut_metadata
// install path refuse any torrent whose error is not "no error".
static void TestUnsupportedVersionMetadata ()
{
	auto v2Only = Dict ({ { "length", Int (16384) }, { "meta version", Int (2) }, { "name", Bytes ("file.bin") },
		{ "piece length", Int (16384) } });
	Torrent torrent (MakeTorrentFile (v2Only));
	assert (torrent.GetError () == eTorrentErrorNonSupportedVersion);
	assert (torrent.GetFiles ().empty ());
	assert (torrent.GetNumPieces () == 0);

	// The hybrid form stays supported: a "pieces" value makes the info
	// dictionary v1-identifiable whatever "meta version" claims.
	auto hybrid = Dict ({ { "length", Int (16384) }, { "meta version", Int (2) }, { "name", Bytes ("file.bin") },
		{ "piece length", Int (16384) }, { "pieces", Bytes (Pieces (1)) } });
	Torrent hybridTorrent (MakeTorrentFile (hybrid));
	assert (hybridTorrent.GetError () == eTorrentErrorNoError);
	assert (hybridTorrent.GetFiles ().size () == 1);
	assert (hybridTorrent.GetNumPieces () == 1);
}

static std::filesystem::path MakeTempDir ()
{
	auto base = std::filesystem::temp_directory_path ();
	std::error_code ec;
	for (unsigned i = 0; i < 1000; i++)
	{
		auto candidate = base / ("i2pd-torrent-bounded-" + std::to_string (i));
		if (std::filesystem::create_directory (candidate, ec)) return candidate;
		ec.clear ();
	}
	assert (false);
	return { };
}

static void WriteFile (const std::filesystem::path & path, std::string_view data)
{
	std::ofstream file (path, std::ofstream::binary);
	assert (file);
	file.write (data.data (), static_cast<std::streamsize> (data.size ()));
	assert (file);
}

struct TempDir
{
	std::filesystem::path path;
	~TempDir ()
	{
		std::error_code ec;
		std::filesystem::remove_all (path, ec);
	}
};

static void TestReadTorrentFileBounded ()
{
	TempDir dir;
	dir.path = MakeTempDir ();
	std::vector<uint8_t> content;
	std::string error;

	auto valid = dir.path / "valid.torrent";
	WriteFile (valid, "d4:infoe");
	assert (ReadTorrentFileBounded (valid, 1024, content, error));
	assert (std::string (content.begin (), content.end ()) == "d4:infoe");
	assert (error.empty ());

	auto wrongExtension = dir.path / "valid.txt";
	WriteFile (wrongExtension, "d4:infoe");
	assert (!ReadTorrentFileBounded (wrongExtension, 1024, content, error));
	assert (!error.empty ());

	auto empty = dir.path / "empty.torrent";
	WriteFile (empty, "");
	assert (!ReadTorrentFileBounded (empty, 1024, content, error));

	auto tooLarge = dir.path / "large.torrent";
	WriteFile (tooLarge, "12345");
	assert (!ReadTorrentFileBounded (tooLarge, 4, content, error));

	auto directory = dir.path / "directory.torrent";
	assert (std::filesystem::create_directory (directory));
	assert (!ReadTorrentFileBounded (directory, 1024, content, error));

#ifndef _WIN32
	auto symlink = dir.path / "symlink.torrent";
	std::error_code ec;
	std::filesystem::create_symlink (valid, symlink, ec);
	if (!ec) assert (!ReadTorrentFileBounded (symlink, 1024, content, error));
#endif
}

static void TestMetainfoText ()
{
	// Shared metainfo text contract: valid UTF-8 and tab/LF are accepted,
	// while C0 controls, DEL and Unicode C1 (U+0080..U+009F) are refused.
	assert (IsValidTorrentMetaText ("plain", 16));
	assert (IsValidTorrentMetaText ("tab\tline\nnext", 64));
	assert (IsValidTorrentMetaText ("caf\xc3\xa9 \xe4\xb8\xad\xe6\x96\x87", 64));
	assert (IsValidTorrentMetaText (std::string ("\xc2\xa0", 2), 2)); // NBSP is not Cc
	for (unsigned cp = 0; cp < 0x20; ++cp)
	{
		if (cp == '\t' || cp == '\n') continue;
		assert (!IsValidTorrentMetaText (std::string (1, static_cast<char> (cp)), 8));
	}
	assert (!IsValidTorrentMetaText (std::string (1, '\x7f'), 8));
	for (const char * c1 : { "\xc2\x80", "\xc2\x85", "\xc2\x9b", "\xc2\x9f" })
		assert (!IsValidTorrentMetaText (std::string (c1, 2), 8));
	for (const char * invalid : { "\x80", "\xc0\x80", "\xc2", "\xed\xa0\x80", "\xf4\x90\x80\x80" })
		assert (!IsValidTorrentMetaText (std::string_view (invalid, std::strlen (invalid)), 8));
	assert (!IsValidTorrentMetaText ("longer than four", 4));
	assert (IsValidTorrentMetaText ("exact", 5) && !IsValidTorrentMetaText ("exactx", 5));

	// Editing accepts the same language, preserves bytes and refuses Cc.
	Torrent torrent (MakeTorrentFile (SingleFileInfo (16384, 16384, 1)));
	const std::string text = "caf\xc3\xa9\tline\nnext";
	assert (torrent.SetMetaComment (text) && torrent.GetMetaComment () == text);
	assert (torrent.SetCreatedBy (text) && torrent.GetCreatedBy () == text);
	assert (!torrent.SetMetaComment (std::string ("bad", 3) + std::string ("\xc2\x85", 2)));
	assert (!torrent.SetCreatedBy (std::string ("bad", 3) + std::string ("\xc2\x9b", 2)));
	assert (!torrent.SetMetaComment (std::string (1, '\x7f')));
	assert (torrent.GetMetaComment () == text && torrent.GetCreatedBy () == text);
}

static std::string SizedTorrent (size_t target)
{
	auto base = MakeTorrentFile (SingleFileInfo (16384, 16384, 1));
	std::string prefix = base.substr (0, base.size () - 1) + "1:x";
	size_t payload = target > prefix.size () + 32 ? target - prefix.size () - 32 : 0;
	for (unsigned i = 0; i < 16; ++i)
	{
		const auto digits = std::to_string (payload).size ();
		const size_t needed = target - prefix.size () - digits - 2;
		if (needed == payload) break;
		payload = needed;
	}
	std::string result = prefix + std::to_string (payload) + ":" + std::string (payload, 'z') + "e";
	assert (result.size () == target);
	return result;
}

static void TestMetainfoSizeBoundary ()
{
	const auto exact = SizedTorrent (MAX_TORRENT_METADATA_SIZE);
	Torrent accepted (exact);
	assert (accepted.GetError () == eTorrentErrorNoError);
	assert (accepted.IsValid () && accepted.GetLength () == 16384);
	const auto preview = Torrent::PreviewMetainfo (exact);
	assert (preview && preview->length == 16384);
	const auto oversized = SizedTorrent (MAX_TORRENT_METADATA_SIZE + 1);
	Torrent rejected (oversized);
	assert (rejected.GetError () == eTorrentErrorMalformedMetaInfo && !rejected.IsValid ());
	assert (!Torrent::PreviewMetainfo (oversized));
}

static std::string HashToString (std::string_view data)
{
	Torrent::InfoHash hash;
	assert (SHA1 (reinterpret_cast<const uint8_t *> (data.data ()), data.size (), hash.data ()));
	return std::string (reinterpret_cast<const char *> (hash.data ()), hash.size ());
}

static std::string PaddingFileEntry (std::string_view name, size_t length, bool padding)
{
	std::string result ("d");
	if (padding) result += Bytes ("attr") + Bytes ("p");
	result += Bytes ("length") + Int (static_cast<int64_t> (length));
	result += Bytes ("path") + List ({ Bytes (name) });
	result += "e";
	return result;
}

static std::string PaddingLayoutTorrent (bool validWholeHash = true)
{
	const std::string zero8 (8192, '\0'), zero4 (4096, '\0');
	const std::string zeros16 (MIN_PIECE_LENGTH, '\0');
	const std::string piece0 = std::string (8192, 'a') + zero8;
	const std::string piece1 = zeros16;
	const std::string piece2 = std::string (8192, 'c') + zero4;
	const std::string hashes = HashToString (piece0)
		+ (validWholeHash ? HashToString (piece1) : std::string (SHA_DIGEST_LENGTH, 'A')) + HashToString (piece2);
	auto files = List ({ PaddingFileEntry ("real1.bin", 8192, false), PaddingFileEntry ("pad-mixed.bin", 8192, true),
		PaddingFileEntry ("pad-whole.bin", 16384, true), PaddingFileEntry ("real2.bin", 8192, false),
		PaddingFileEntry ("pad-tail.bin", 4096, true) });
	auto info = Dict ({ { "files", files }, { "name", Bytes ("root") }, { "piece length", Int (MIN_PIECE_LENGTH) },
		{ "pieces", Bytes (hashes) } });
	return MakeTorrentFile (info);
}

static void TestPaddingMetadata ()
{
	Torrent torrent (PaddingLayoutTorrent ());
	assert (torrent.GetError () == eTorrentErrorNoError && torrent.IsValid ());
	assert (torrent.GetNumPieces () == 3 && torrent.GetLength () == 45056);
	const auto & files = torrent.GetFiles ();
	assert (files.size () == 5);
	assert (!files[0]->IsPadding () && files[1]->IsPadding () && files[2]->IsPadding () && !files[3]->IsPadding ()
		&& files[4]->IsPadding ());
	// Mixed piece, whole-padding piece and tail-padding piece.
	assert (!torrent.GetPiece (0).IsComplete () && !torrent.GetPiece (0).IsVerified ());
	assert (torrent.GetPiece (1).IsComplete () && torrent.GetPiece (1).IsVerified ());
	assert (!torrent.GetPiece (1).HasMissingBlock ());
	const auto noBlock = torrent.GetPiece (1).GetNextBlockToRequest ();
	assert (!noBlock.first && !noBlock.second);
	assert (!torrent.GetPiece (2).IsComplete () && !torrent.GetPiece (2).IsVerified ());
	const auto mixed = torrent.GetPieceFileFragments (0);
	assert (mixed.size () == 2 && mixed[0].file == files[0] && mixed[1].file == files[1]);
	assert (mixed[0].fragmentOffset == 0 && mixed[0].fragmentSize == 8192 && mixed[1].fragmentOffset == 8192
		&& mixed[1].fragmentSize == 8192 && mixed[1].fileOffset == 0);
	const auto whole = torrent.GetPieceFileFragments (1);
	assert (whole.size () == 1 && whole[0].file == files[2] && whole[0].fragmentOffset == 0
		&& whole[0].fragmentSize == 16384);
	const auto tail = torrent.GetPieceFileFragments (2);
	assert (tail.size () == 2 && tail[0].file == files[3] && tail[1].file == files[4]);
	assert (tail[1].fragmentOffset == 8192 && tail[1].fragmentSize == 4096);
	// Padding files are never reported as complete payload files, and
	// capacity/progress accounting excludes their synthetic bytes.
	assert (!torrent.IsFileComplete (1) && !torrent.IsFileComplete (2) && !torrent.IsFileComplete (4));
	assert (torrent.GetFilesCompleted () == std::vector<size_t> (5, 0));
	assert (torrent.SelectedStorageBytes () == std::vector<size_t> ({ 8192, 0, 0, 8192, 0 }));
	assert (torrent.GetSelectedWantedBytes () == 16384 && torrent.GetSelectedVerifiedBytes () == 0);

	// A mismatching whole-padding digest must not complete or verify.
	Torrent mismatched (PaddingLayoutTorrent (false));
	assert (mismatched.GetError () == eTorrentErrorNoError);
	assert (!mismatched.GetPiece (1).IsComplete () && !mismatched.GetPiece (1).IsVerified ());

	// Filename or length never creates padding authority without attr=p.
	Torrent named (MakeTorrentFile (MultiFileInfo ({ { 16384, { "padding.bin" } } }, 16384, 1)));
	assert (named.GetFiles ().size () == 1 && !named.GetFiles ()[0]->IsPadding ());
}

int main ()
{
	TestDictionaryValuesRequired ();
	TestKnownFieldTypes ();
	TestPrivateMarker ();
	TestValidSingleFile ();
	TestValidMultiFile ();
	TestTruncatedAndMalformed ();
	TestDepthAndBounds ();
	TestPathSanitisation ();
	TestCollidingPaths ();
	TestRequiredName ();
	TestUnsupportedVersionMetadata ();
	TestReadTorrentFileBounded ();
	TestMetainfoText ();
	TestMetainfoSizeBoundary ();
	TestPaddingMetadata ();
	return 0;
}

#else

int main ()
{
	return 0;
}

#endif

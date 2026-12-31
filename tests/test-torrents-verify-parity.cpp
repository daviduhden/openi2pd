/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Torrent resume verification, tracker peer parsing and
 * peer-id parity regression tests.
 *
 * Covers the I2PSnark-parity fixes that can be exercised without a live
 * network: resume bitfields and pre-existing final-named data are
 * hashed before availability is published, tracker responses accept
 * both compact and dict-based I2P peer lists with per-entry rejection
 * and a peer cap, min-interval/tracker-id handling, percent-encoded
 * query values and per-torrent random peer ids. Peer registry retirement
 * is exercised without a service; PEX scheduling and private swarm
 * announce selection require a running tunnel and are not covered here.
 *
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "Torrents.h"
#include "TorrentsControl.h"
#include "Base.h"
#include "Identity.h"

#ifndef NO_TORRENTS

namespace i2p::torrents
{
struct TorrentPeerIDTestAccess
{
	static void FailGeneration (Torrent & torrent, bool partial)
	{
		if (partial)
			torrent.InitPeerID (
				[] (unsigned char * bytes, int size)
				{
					std::memset (bytes, 0x55, static_cast<size_t> (size));
					return 0;
				});
		else
			torrent.InitPeerID ([] (unsigned char *, int) { return -1; });
	}
};

struct PeerExtendedHandshakeTestAccess
{
	static void RefreshInterest (PeerConnection & peer, size_t requests, bool advertised)
	{
		peer.m_IsEstablished = true;
		peer.m_RemoteBitfield.resize (peer.m_Torrent->GetNumPieces ());
		peer.m_RemoteBitfield.reset ();
		peer.m_RemoteBitfieldReceived = false;
		if (advertised) peer.m_RemoteBitfield.set (0);
		peer.m_NumRequests = requests;
		peer.RefreshInterest ();
	}
	static void HaveNone (PeerConnection & peer)
	{
		peer.HandleHaveNoneMsg ();
		assert (peer.m_RemoteBitfieldReceived);
		assert (peer.m_RemoteBitfield.none ());
	}
	static void EmptyBitfield (PeerConnection & peer)
	{
		const uint8_t bits = 0;
		peer.HandleBitfieldMsg (&bits, 1);
		assert (peer.m_RemoteBitfield.none ());
	}
	static void Bitfield (PeerConnection & peer, const std::vector<uint8_t> & bits)
	{
		peer.HandleBitfieldMsg (bits.empty () ? nullptr : bits.data (), bits.size ());
	}
	static void Have (PeerConnection & peer, uint32_t index)
	{
		uint8_t buf[4] = { static_cast<uint8_t> (index >> 24), static_cast<uint8_t> (index >> 16),
			static_cast<uint8_t> (index >> 8), static_cast<uint8_t> (index) };
		peer.HandleHaveMsg (buf, sizeof (buf));
	}
	static void HaveAll (PeerConnection & peer) { peer.HandleHaveAllMsg (); }
	static void HaveNoneRaw (PeerConnection & peer) { peer.HandleHaveNoneMsg (); }
	static void Suggest (PeerConnection & peer, uint32_t index)
	{
		uint8_t buf[4] = { static_cast<uint8_t> (index >> 24), static_cast<uint8_t> (index >> 16),
			static_cast<uint8_t> (index >> 8), static_cast<uint8_t> (index) };
		peer.HandleSuggestPieceMsg (buf, sizeof (buf));
	}

	static void Parse (PeerConnection & peer, const std::string & encoded)
	{
		std::string frame (1, '\0');
		frame += encoded;
		peer.HandleExtendedMsg (reinterpret_cast<const uint8_t *> (frame.data ()), frame.size ());
	}
	static bool Uncommitted (const PeerConnection & peer)
	{
		return !peer.m_ExtendedHandshakeReceived && !peer.m_RemoteMsgIDUtMetadata
			&& peer.m_ExtendedMessageHandlers.empty () && !peer.m_RemoteMetadataSize
			&& peer.m_MaxNumRequests == MIN_NUM_REQUESTS && peer.m_RemoteName.empty ();
	}
	static bool Accepted (const PeerConnection & peer)
	{
		return peer.m_ExtendedHandshakeReceived && peer.m_RemoteMsgIDUtMetadata == 1 && peer.m_RemoteMetadataSize == 64
			&& peer.m_MaxNumRequests == 17 && peer.m_RemoteName == "valid";
	}
	static bool Disabled (const PeerConnection & peer)
	{
		return peer.m_ExtendedHandshakeReceived && !peer.m_RemoteMsgIDUtMetadata
			&& peer.m_ExtendedMessageHandlers.empty () && peer.m_RemoteName == "disabled";
	}
	static size_t RemoteMetadataSize (const PeerConnection & peer) { return peer.m_RemoteMetadataSize; }
};
}

namespace
{
using namespace i2p::torrents;

// Minimal in-memory payload capability: it keeps the test off the
// filesystem and exercises exactly the TorrentFilePath/Piece path the
// storage worker uses.
class MemoryStorage final : public TorrentPayloadStorage
{
public:
	explicit MemoryStorage (bool finalNames)
		: m_FinalNames (finalNames)
	{
	}
	bool UsesFinalNames () const override { return m_FinalNames; }

	std::map<std::string, std::vector<uint8_t>> files;
	struct Handle
	{
		std::string name;
		bool writable;
	};
	std::map<uint64_t, Handle> handles;
	uint64_t next = 1;

	uint64_t Open (const std::filesystem::path & relative, uint64_t length, bool create, std::string &) override
	{
		assert (IsSafeRelativePath (relative));
		auto name = relative.generic_string ();
		if (!files.contains (name))
		{
			if (!create) return 0;
			files[name].resize (length);
		}
		if (files[name].size () != length) return 0;
		auto id = next++;
		handles.emplace (id, Handle { name, create });
		return id;
	}
	bool Read (uint64_t handle, uint64_t offset, std::span<uint8_t> bytes, std::string &) override
	{
		assert (bytes.size () <= MaxTransfer);
		if (!handles.contains (handle)) return false;
		auto & file = files[handles.at (handle).name];
		if (offset > file.size () || bytes.size () > file.size () - offset) return false;
		std::copy_n (file.data () + offset, bytes.size (), bytes.data ());
		return true;
	}
	bool Write (uint64_t handle, uint64_t offset, std::span<const uint8_t> bytes, std::string &) override
	{
		assert (bytes.size () <= MaxTransfer);
		if (!handles.contains (handle) || !handles.at (handle).writable) return false;
		auto & file = files[handles.at (handle).name];
		if (offset > file.size () || bytes.size () > file.size () - offset) return false;
		std::copy (bytes.begin (), bytes.end (), file.begin () + offset);
		return true;
	}
	bool Close (uint64_t handle, std::string &) override { return handles.erase (handle) == 1; }

private:
	bool m_FinalNames;
};

constexpr size_t PIECE_LENGTH = 16384;

struct Fixture
{
	std::shared_ptr<Torrent> torrent;
	std::shared_ptr<MemoryStorage> backend;
	std::vector<uint8_t> data;
	std::filesystem::path root { "torrent-verify-root" };
};

// Two 16 KiB files (one piece each) whose on-disk bytes hash to the
// piece hashes in the metainfo, so verification can actually succeed.
Fixture MakeVerifiedTorrent (std::string_view name, bool finalNames)
{
	Fixture fixture;
	fixture.data.resize (2 * PIECE_LENGTH);
	for (size_t i = 0; i < fixture.data.size (); ++i) fixture.data[i] = static_cast<uint8_t> ((i * 31 + 7) & 0xFF);
	std::array<uint8_t, SHA_DIGEST_LENGTH> first { }, second { };
	SHA1 (fixture.data.data (), PIECE_LENGTH, first.data ());
	SHA1 (fixture.data.data () + PIECE_LENGTH, PIECE_LENGTH, second.data ());
	fixture.torrent = Torrent::CreateV1 (
		name, { { "a.bin", PIECE_LENGTH }, { "b.bin", PIECE_LENGTH } }, PIECE_LENGTH, { first, second });
	assert (fixture.torrent && fixture.torrent->GetNumPieces () == 2);
	fixture.backend = std::make_shared<MemoryStorage> (finalNames);
	size_t offset = 0;
	for (const auto & file : fixture.torrent->GetFiles ())
	{
		const auto length = file->GetFileLength ();
		assert (file->UpdateFullPath (fixture.root));
		// Final-named storage keeps no .part staging; resume storage does.
		file->SetIsPart (!finalNames);
		file->SetPayloadStorage (fixture.backend, fixture.root);
		assert (file->Save (0, fixture.data.data () + offset, length));
		offset += length;
	}
	assert (offset == fixture.data.size ());
	return fixture;
}

// Runs the bounded local-verification pass exactly as the tunnel's
// storage service does: one piece at a time, hash from disk, then
// either finish it or mark it corrupt. Returns the number of pieces
// that failed.
size_t RunLocalVerification (Torrent & torrent)
{
	size_t failed = 0;
	for (;;)
	{
		const int index = torrent.GetNextPieceToVerify ();
		if (index < 0) break;
		auto & piece = torrent.GetPiece (index);
		assert (piece.IsVerificationPending ());
		const std::atomic<bool> stopping { false };
		const auto before = torrent.Verification ();
		assert (before.active && before.checked < before.total);
		const auto epoch = piece.GetBlockEpoch ();
		bool mismatch = false;
		const bool valid
			= piece.VerifyPendingPayload (torrent.GetPieceFileFragments (index), epoch, stopping, &mismatch);
		assert (!torrent.ApplyVerification (before.generation, index, epoch + 1, valid, mismatch));
		assert (torrent.ApplyVerification (before.generation, index, epoch, valid, mismatch));
		assert (!torrent.ApplyVerification (before.generation, index, epoch, valid, mismatch));
		assert (torrent.Verification ().Fraction () > before.Fraction ());
		if (!valid) ++failed;
		piece.ReleaseData ();
	}
	return failed;
}

std::string Bytes (std::string_view value)
{
	return std::to_string (value.size ()) + ":" + std::string (value);
}

std::string Dict (std::initializer_list<std::pair<std::string, std::string>> items)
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

std::string CompactPeers (std::initializer_list<uint8_t> firstBytes)
{
	std::string peers;
	for (const uint8_t first : firstBytes)
	{
		std::string hash (i2p::data::IdentHash::len, '\0');
		hash[0] = static_cast<char> (first);
		hash[i2p::data::IdentHash::len - 1] = static_cast<char> (0x7F);
		peers += hash;
	}
	return CreateByteString (peers);
}

std::string PeerEntry (std::string_view encodedHash)
{
	return Dict ({ { "ip", Bytes (encodedHash) }, { "port", "i6881e" } });
}

std::string EncodeHash (const std::string & hash)
{
	return i2p::data::ByteStreamToBase64 (reinterpret_cast<const uint8_t *> (hash.data ()), hash.size ());
}
} // namespace

// A resume bitfield restores complete-but-unverified pieces. They must
// be excluded from the published bitfield and from serving until the
// storage service has hashed them, and a failed hash must make the
// piece downloadable again instead of stalling promotion forever.
static void TestResumeVerificationGate ()
{
	auto fixture = MakeVerifiedTorrent ("resume-verify", false);
	auto & torrent = *fixture.torrent;

	assert (torrent.GetError () == eTorrentErrorNoError);
	// Exact length and zero padding are part of the resume contract. A
	// short,
	// oversized or spare-bit bitfield is discarded without mutating
	// pieces.
	assert (!torrent.ApplyBitfield ({ }));
	assert (!torrent.ApplyBitfield ({ 0xC0, 0x00 }));
	assert (!torrent.ApplyBitfield ({ 0xC1 }));
	assert (torrent.CreateBitfield ().first == std::vector<uint8_t> ({ 0x00 }));
	assert (torrent.ApplyBitfield ({ 0xC0 }));
	assert (torrent.CreateBitfield (BitfieldUse::Advertise).first == std::vector<uint8_t> ({ 0x00 }));
	// Applying a resume bitfield alone must not count as verified data.
	assert (!torrent.AreAllPiecesVerified ());
	{
		auto [bitfield, have] = torrent.CreateBitfield ();
		assert (bitfield.size () == 1 && bitfield[0] == 0xC0);
		(void)have;
	}

	torrent.RequestLocalVerification (false);
	assert (torrent.IsLocalVerificationRequested ());
	assert (torrent.GetPiece (0).IsVerificationPending () && torrent.GetPiece (1).IsVerificationPending ());
	// Pending pieces are neither advertised nor served. The tri-state is
	// read the way the engine reads it (Torrent::SaveTorrentResumeFile):
	// `indeterminate()` plus an explicit boolean conversion, never a
	// tribool comparison that would propagate the indeterminate value. The
	// two conditions are split so a failure names the state that was seen.
	{
		auto [bitfield, have] = torrent.CreateBitfield ();
		assert (bitfield.size () == 1 && bitfield[0] == 0x00);
		assert (!boost::logic::indeterminate (have));
		assert (!static_cast<bool> (have));
	}
	assert (torrent.GetPiece (0).IsComplete () && !torrent.GetPiece (0).IsVerified ());
	assert (torrent.GetPiece (0).IsSaving ());
	assert (!torrent.GetPiece (0).HasBlock (0));
	std::vector<uint8_t> block;
	assert (!torrent.GetPiece (0).CopyBlock (0, 16, block));

	// One verification chain at a time, one piece per step.
	assert (torrent.BeginLocalVerification ());
	assert (!torrent.BeginLocalVerification ());
	assert (torrent.GetNextPieceToVerify () == 0);
	// Corrupt the second file before the pass reaches it.
	auto & files = fixture.backend->files;
	assert (files.size () == 2);
	auto secondFile = std::next (files.begin ());
	assert (secondFile->first.find ("b.bin") != std::string::npos);
	secondFile->second[0] ^= 0xFF;
	const size_t failed = RunLocalVerification (torrent);
	assert (failed == 1);
	torrent.EndLocalVerification ();

	// The good piece is verified and published; the corrupt one is
	// Missing.
	assert (torrent.GetPiece (0).IsVerified () && !torrent.GetPiece (0).IsVerificationPending ());
	assert (!torrent.GetPiece (1).IsComplete () && !torrent.GetPiece (1).IsVerificationPending ());
	assert (!torrent.AreAllPiecesVerified ());
	assert (torrent.GetLeft () == PIECE_LENGTH);
	{
		auto [bitfield, have] = torrent.CreateBitfield ();
		assert (bitfield.size () == 1 && bitfield[0] == 0x80);
		assert (boost::logic::indeterminate (have));
	}
	// The walk ends and clears the request so the status timer stops.
	assert (!torrent.IsLocalVerificationRequested ());
	const auto result = torrent.Verification ();
	assert (!result.active && result.invalid == 1 && result.errors == 0 && result.Fraction () == 1);
	secondFile->second.clear ();
	torrent.RequestLocalVerification (true, true);
	assert (torrent.BeginLocalVerification ());
	torrent.EndLocalVerification (result.generation);
	const auto next = torrent.Verification ();
	assert (next.active && next.generation != result.generation && next.Fraction () == 0);
	assert (!torrent.ApplyVerification (result.generation, 0, torrent.GetPiece (0).GetBlockEpoch (), false, false));
	assert (RunLocalVerification (torrent) == 1);
	torrent.EndLocalVerification ();
	assert (torrent.Verification ().invalid == 0 && torrent.Verification ().errors == 1);
	torrent.RequestLocalVerification (true, true);
	assert (torrent.BeginLocalVerification ());
	const auto removed = torrent.Verification ();
	torrent.MarkRemoved ();
	assert (!torrent.Verification ().active && !torrent.BeginLocalVerification ());
	assert (!torrent.ApplyVerification (removed.generation, 0, torrent.GetPiece (0).GetBlockEpoch (), false, false));
}

// Availability/seed-state discovery must wait until the bounded local
// verification pass stops claiming unproven bytes. Explicit stopped
// cleanup remains allowed, and the request clears only after the pass ends.
static void TestVerificationAnnounceGate ()
{
	auto fixture = MakeVerifiedTorrent ("announce-gate", true);
	auto & torrent = *fixture.torrent;
	assert (!torrent.IsLocalVerificationPending ());
	assert (torrent.CanAnnounceAvailability (false));
	assert (torrent.CanAnnounceAvailability (true));
	torrent.RequestLocalVerification (true, true);
	assert (torrent.IsLocalVerificationPending ());
	assert (!torrent.CanAnnounceAvailability (false));
	assert (torrent.CanAnnounceAvailability (true));
	assert (!torrent.IsSwarmSeed ());
	assert (torrent.GetAnnounceProgress ().left > 0 && !torrent.GetAnnounceProgress ().completed);
	assert (torrent.BeginLocalVerification ());
	assert (torrent.IsLocalVerificationPending ());
	assert (!torrent.CanAnnounceAvailability (false));
	assert (RunLocalVerification (torrent) == 0);
	// GetNextPieceToVerify() clears the request only after the last piece;
	// the active chain remains pending until EndLocalVerification().
	assert (torrent.IsLocalVerificationPending ());
	assert (!torrent.CanAnnounceAvailability (false));
	assert (!torrent.IsSwarmSeed ());
	assert (torrent.GetAnnounceProgress ().left > 0 && !torrent.GetAnnounceProgress ().completed);
	torrent.EndLocalVerification ();
	assert (!torrent.IsLocalVerificationPending ());
	assert (torrent.CanAnnounceAvailability (false));
	assert (torrent.CanAnnounceAvailability (true));
	assert (torrent.IsSwarmSeed ());
	assert (torrent.GetAnnounceProgress ().left == 0 && torrent.GetAnnounceProgress ().completed);

	// RequestLocalVerification(false) on fully verified pieces marks no
	// piece pending, but the request/active gate still withholds seed state
	// and left cannot report zero while completed is false.
	torrent.RequestLocalVerification (false);
	assert (torrent.IsLocalVerificationPending ());
	assert (!torrent.IsSwarmSeed ());
	assert (torrent.GetFullLeft () == torrent.GetLength ());
	const auto pending = torrent.GetAnnounceProgress ();
	assert (pending.left == static_cast<int64_t> (torrent.GetLength ()) && !pending.completed);
	assert (!torrent.CanAnnounceAvailability (false));
	assert (torrent.BeginLocalVerification ());
	assert (torrent.GetNextPieceToVerify () == -1);
	assert (torrent.IsLocalVerificationPending ());
	assert (!torrent.IsSwarmSeed ());
	torrent.EndLocalVerification ();
	assert (!torrent.IsLocalVerificationPending ());
	assert (torrent.IsSwarmSeed ());
	assert (torrent.GetAnnounceProgress ().left == 0 && torrent.GetAnnounceProgress ().completed);
}

// A restart can find one final-named file and one absent file. Only
// pieces
// fully backed by existing files are verified; the missing range
// remains
// downloadable instead of causing a whole-torrent re-download.
static void TestMixedExistingFiles ()
{
	auto fixture = MakeVerifiedTorrent ("mixed-existing", true);
	auto & torrent = *fixture.torrent;
	assert (fixture.backend->files.erase ("b.bin") == 1);
	std::vector<bool> present { true, false };
	assert (torrent.RequestLocalVerificationForExistingFiles (present) == 1);
	assert (torrent.GetPiece (0).IsVerificationPending ());
	assert (!torrent.GetPiece (1).IsVerificationPending ());
	assert (torrent.BeginLocalVerification ());
	assert (RunLocalVerification (torrent) == 0);
	torrent.EndLocalVerification ();
	assert (torrent.GetPiece (0).IsVerified ());
	assert (!torrent.GetPiece (1).IsComplete ());
	assert (torrent.GetSelectedVerifiedBytes () == PIECE_LENGTH);
	assert (torrent.GetLeft () == PIECE_LENGTH);
}

// Data that already exists under its final name must be hashed, never
// trusted
// by filename, and must become fully verified so promotion can proceed.
static void TestExistingFinalDataIsHashed ()
{
	auto fixture = MakeVerifiedTorrent ("final-names", true);
	auto & torrent = *fixture.torrent;
	assert (torrent.GetNumPieces () == 2);

	// This is what the old code did for a directory of final-named files.
	torrent.SetComplete ();
	assert (torrent.IsComplete ());
	assert (!torrent.AreAllPiecesVerified ());

	torrent.RequestLocalVerification (true);
	assert (!torrent.IsComplete ()); // completion is no longer proven
	assert (torrent.IsLocalVerificationRequested ());
	assert (torrent.GetPiece (0).IsVerificationPending () && torrent.GetPiece (1).IsVerificationPending ());
	{
		// A pending pass withholds every piece, so the tri-state is the
		// definite "none" value rather than indeterminate.
		auto [bitfield, have] = torrent.CreateBitfield ();
		assert (bitfield.size () == 1 && bitfield[0] == 0x00);
		assert (!boost::logic::indeterminate (have));
		assert (!static_cast<bool> (have));
	}

	assert (torrent.BeginLocalVerification ());
	assert (RunLocalVerification (torrent) == 0);
	torrent.EndLocalVerification ();
	assert (torrent.AreAllPiecesVerified ());
	assert (!torrent.IsComplete ()); // promotion stays a tunnel decision
	assert (torrent.GetLeft () == 0);
	{
		auto [bitfield, have] = torrent.CreateBitfield ();
		assert (bitfield.size () == 1 && bitfield[0] == 0xC0);
		assert (!boost::logic::indeterminate (have));
		assert (static_cast<bool> (have));
	}
}

// Tracker responses: compact peers and list-of-dicts must both work,
// each
// malformed entry is rejected on its own, and the peer count is capped.
static void TestTrackerPeerForms ()
{
	Torrent::InfoHash infoHash { };
	infoHash[0] = 0x11;
	Torrent torrent (infoHash);

	// Compact form: two 32-byte destination hashes.
	torrent.ParseTrackerResponse (0, Dict ({ { "interval", "i1800e" }, { "peers", CompactPeers ({ 0x01, 0x02 }) } }));
	assert (torrent.GetNumPeers (0) == 2);
	assert (torrent.GetInterval (0) == 1800 * 1000);

	// List-of-dicts (I2P base64 "ip"): one valid pair plus a malformed
	// base64
	// value, a dictionary without "ip" and a truncated encoded hash. Each
	// bad
	// entry is skipped individually.
	std::string raw0 (i2p::data::IdentHash::len, '\0');
	std::string raw1 (i2p::data::IdentHash::len, '\0');
	raw0[0] = 0x21;
	raw0.back () = 0x11;
	raw1[0] = 0x22;
	raw1.back () = 0x12;
	const auto encoded0 = EncodeHash (raw0);
	const auto encoded1 = EncodeHash (raw1);
	const std::string peers = "l" + PeerEntry (encoded0) + PeerEntry (encoded1) + PeerEntry ("not-base64!!")
		+ Dict ({ { "port", "i6881e" } }) + PeerEntry (encoded1.substr (0, encoded1.size () - 4)) + "e";
	torrent.ParseTrackerResponse (1, Dict ({ { "peers", peers } }));
	assert (torrent.GetNumPeers (1) == 2);

	// A peer list that is truncated inside a larger document is not a
	// successful announce: the whole response fails to parse, so nothing from
	// it is committed. The previous good list for that tracker survives
	// instead of being replaced by the entries read before the truncation
	// (the same rule as the oversized and non-bencode bodies below).
	torrent.ParseTrackerResponse (1, Dict ({ { "peers", "l" + PeerEntry (encoded0) } }));
	assert (torrent.GetNumPeers (1) == 2);
	assert (!torrent.GetTrackerError (1).empty ());
	// A tracker without an earlier list cannot show a partial commit either.
	torrent.ParseTrackerResponse (5, Dict ({ { "peers", "l" + PeerEntry (encoded0) } }));
	assert (torrent.GetNumPeers (5) == 0);
	assert (!torrent.GetTrackerError (5).empty ());

	// Peer cap: entries above the engine bound are ignored, not buffered.
	std::string many = "l";
	for (size_t i = 0; i < MAX_PEERS_PER_TRACKER_RESPONSE + 25; ++i)
	{
		std::string hash (i2p::data::IdentHash::len, '\0');
		hash[0] = static_cast<char> (1 + (i % 250));
		hash[1] = static_cast<char> (i / 250);
		many += PeerEntry (EncodeHash (hash));
	}
	many += "e";
	torrent.ParseTrackerResponse (2, Dict ({ { "peers", many } }));
	assert (torrent.GetNumPeers (2) == static_cast<int> (MAX_PEERS_PER_TRACKER_RESPONSE));

	// List of bare 32-byte hashes (Java TrackerInfo Case 2), with
	// malformed and zero entries skipped individually.
	const std::string byteList
		= "l" + Bytes (raw0) + Bytes ("short") + Bytes (std::string (32, '\0')) + Bytes (raw1) + "e";
	torrent.ParseTrackerResponse (4, Dict ({ { "peers", byteList } }));
	assert (torrent.GetNumPeers (4) == 2);
	assert (torrent.GetNonConnectedPeers (4).contains (
		i2p::data::IdentHash (reinterpret_cast<const uint8_t *> (raw0.data ()))));
	assert (torrent.GetNonConnectedPeers (4).contains (
		i2p::data::IdentHash (reinterpret_cast<const uint8_t *> (raw1.data ()))));
	std::string manyBytes = "l";
	for (size_t i = 0; i < MAX_PEERS_PER_TRACKER_RESPONSE + 12; ++i)
	{
		std::string hash (i2p::data::IdentHash::len, '\0');
		hash[0] = static_cast<char> (1 + (i % 250));
		hash[1] = static_cast<char> (i / 250);
		manyBytes += Bytes (hash);
	}
	manyBytes += "e";
	torrent.ParseTrackerResponse (6, Dict ({ { "peers", manyBytes } }));
	assert (torrent.GetNumPeers (6) == static_cast<int> (MAX_PEERS_PER_TRACKER_RESPONSE));

	// Java non-compact dictionary: "peer id" plus a full bounded base64
	// Destination in "ip" (with optional .i2p suffix), hashed to the
	// 32-byte ident hash. Legacy hash-in-ip remains accepted only when
	// "peer id" is absent; malformed entries never enter the set.
	auto makeDestination = [] (uint8_t marker)
	{
		std::string bytes (i2p::data::DEFAULT_IDENTITY_SIZE, '\0');
		bytes[0] = static_cast<char> (marker);
		std::array<uint8_t, i2p::data::IdentHash::len> digest { };
		SHA256 (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size (), digest.data ());
		return std::make_pair (
			bytes, i2p::data::ByteStreamToBase64 (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ()));
	};
	const auto [destBytes0, dest0] = makeDestination (0x31);
	const auto [destBytes1, dest1] = makeDestination (0x32);
	std::array<uint8_t, i2p::data::IdentHash::len> digest0 { }, digest1 { };
	SHA256 (reinterpret_cast<const uint8_t *> (destBytes0.data ()), destBytes0.size (), digest0.data ());
	SHA256 (reinterpret_cast<const uint8_t *> (destBytes1.data ()), destBytes1.size (), digest1.data ());
	const std::string javaList = "l"
		+ Dict ({ { "ip", Bytes (dest0) }, { "peer id", Bytes ("peer-1") }, { "port", "i6881e" } })
		+ Dict ({ { "ip", Bytes (dest1 + ".i2p") }, { "peer id", Bytes ("peer-2") } })
		+ Dict ({ { "ip", Bytes (dest0) } }) // missing "peer id": not a Java destination dict
		+ Dict ({ { "ip", Bytes (encoded0) }, { "peer id", Bytes ("legacy-id") } }) // full Destination required
		+ Dict ({ { "ip", Bytes (dest0) }, { "peer id", "i1e" } }) // wrong type
		+ Dict ({ { "ip", Bytes (dest0.substr (0, dest0.size () - 8)) }, { "peer id", Bytes ("short") } })
		+ PeerEntry (encoded1) // legacy hash-in-ip without "peer id"
		+ Bytes (raw0) // bare hash entry
		+ "e";
	torrent.ParseTrackerResponse (5, Dict ({ { "peers", javaList } }));
	assert (torrent.GetNumPeers (5) == 4);
	const auto javaPeers = torrent.GetNonConnectedPeers (5);
	assert (javaPeers.contains (i2p::data::IdentHash (digest0.data ())));
	assert (javaPeers.contains (i2p::data::IdentHash (digest1.data ())));
	assert (javaPeers.contains (i2p::data::IdentHash (reinterpret_cast<const uint8_t *> (raw1.data ()))));
	assert (javaPeers.contains (i2p::data::IdentHash (reinterpret_cast<const uint8_t *> (raw0.data ()))));

	// The datagram tracker path obeys the same bound and skips zero
	// hashes.
	std::vector<uint8_t> hashes (i2p::data::IdentHash::len * 3, 0);
	torrent.HandleDatagramTrackerResponse (
		3, 900, hashes.data (), hashes.size (), -1, std::numeric_limits<int>::max ());
	assert (torrent.GetNumPeers (3) == 0); // all zero destinations are skipped
	assert (torrent.GetNumSeeders (3) == 0 && torrent.GetNumLeechers (3) > 0);
}

// Minimum interval and the opaque tracker id must be honoured, and an
// oversized body must be refused before parsing.
static void TestTrackerIntervalAndTrackerID ()
{
	Torrent::InfoHash infoHash { };
	infoHash[0] = 0x33;
	Torrent torrent (infoHash);

	torrent.ParseTrackerResponse (0,
		Dict ({ { "complete", "i7e" }, { "incomplete", "i3e" }, { "interval", "i60e" }, { "min interval", "i600e" },
			{ "tracker id", Bytes ("opaque-id") } }));
	assert (torrent.GetMinInterval (0) == 600 * 1000);
	assert (torrent.GetInterval (0) == MIN_TRACKER_ANNOUNCE_INTERVAL * 1000); // 15-minute floor
	assert (torrent.GetTrackerID (0) == "opaque-id");
	assert (torrent.GetNumSeeders (0) == 7 && torrent.GetNumLeechers (0) == 3);

	// An unusable interval stays clamped into the supported range.
	torrent.ParseTrackerResponse (1, Dict ({ { "interval", "i-5e" }, { "min interval", "i-5e" } }));
	assert (torrent.GetInterval (1) >= MIN_TRACKER_REQUESTS_INTERVAL);
	assert (torrent.GetMinInterval (1) >= MIN_TRACKER_REQUESTS_INTERVAL);
	assert (torrent.GetTrackerID (1).empty ());

	// An over-long tracker id is dropped instead of being echoed back.
	const std::string longID (MAX_TRACKER_ID_LENGTH + 1, 'x');
	torrent.ParseTrackerResponse (2, Dict ({ { "tracker id", Bytes (longID) } }));
	assert (torrent.GetTrackerID (2).empty ());

	// Oversized bodies are rejected without touching previously known
	// peers.
	torrent.ParseTrackerResponse (0, Dict ({ { "peers", CompactPeers ({ 0x01 }) } }));
	assert (torrent.GetNumPeers (0) == 1);
	const std::string oversized (MAX_TRACKER_RESPONSE_BODY + 1, 'x');
	torrent.ParseTrackerResponse (0, Dict ({ { "peers", Bytes (oversized) } }));
	assert (torrent.GetNumPeers (0) == 1);
	assert (!torrent.GetTrackerError (0).empty ());

	// A non-bencode HTTP 200 body is a failure, not a successful announce.
	torrent.ParseTrackerResponse (0, "<html>not bencode</html>");
	assert (!torrent.GetTrackerError (0).empty ());
	assert (torrent.GetNumPeers (0) == 1); // previous good list retained

	// Transport/parse failures use the bounded retry ladder and a
	// successful response without an interval re-bases the announce to the
	// 15-minute floor.
	const int before = torrent.GetInterval (3);
	torrent.ReportTrackerFailure (3, "request failed");
	assert (torrent.GetInterval (3) >= before);
	assert (!torrent.GetTrackerError (3).empty ());
	torrent.ParseTrackerResponse (3, Dict ({ { "peers", CompactPeers ({ 0x11 }) } }));
	assert (torrent.GetInterval (3) == MIN_TRACKER_ANNOUNCE_INTERVAL * 1000);
	assert (torrent.GetTrackerError (3).empty ());

	// A tracker's peer list expires after its bounded freshness window.
	torrent.ParseTrackerResponse (4, Dict ({ { "interval", "i60e" }, { "peers", CompactPeers ({ 0x12 }) } }));
	assert (torrent.GetNumPeers (4) == 1);
	torrent.ExpireTrackerPeers (torrent.GetLastTrackerUpdateTime (4) + 2 * 3600 + 1);
	assert (torrent.GetNumPeers (4) == 0);

	// Every field follows the peer-list rule: a document that is truncated
	// after several valid keys applies none of them. The interval, the
	// minimum, the opaque tracker id and the swarm counts keep the values
	// of the last fully valid answer, and the failure is recorded instead.
	torrent.ParseTrackerResponse (6,
		Dict ({ { "complete", "i42e" }, { "incomplete", "i43e" }, { "interval", "i60e" }, { "min interval", "i600e" },
			{ "tracker id", Bytes ("good-id") } }));
	assert (torrent.GetNumSeeders (6) == 42 && torrent.GetNumLeechers (6) == 43);
	assert (torrent.GetTrackerID (6) == "good-id");
	assert (torrent.GetInterval (6) == MIN_TRACKER_ANNOUNCE_INTERVAL * 1000);
	assert (torrent.GetMinInterval (6) == 600 * 1000);
	auto truncated = Dict ({ { "complete", "i7e" }, { "incomplete", "i3e" }, { "interval", "i1800e" },
		{ "min interval", "i30e" }, { "tracker id", Bytes ("hostile-id") } });
	truncated.pop_back (); // drop the dictionary terminator
	torrent.ParseTrackerResponse (6, truncated);
	assert (!torrent.GetTrackerError (6).empty ());
	assert (torrent.GetNumSeeders (6) == 42 && torrent.GetNumLeechers (6) == 43);
	assert (torrent.GetTrackerID (6) == "good-id");
	assert (torrent.GetInterval (6) == MIN_TRACKER_ANNOUNCE_INTERVAL * 1000);
	assert (torrent.GetMinInterval (6) == 600 * 1000);
	// The failure reason of a truncated answer is not installed either; a
	// partial reason must not become the recorded tracker error.
	auto truncatedFailure
		= Dict ({ { "failure reason", Bytes ("temporarily unavailable") }, { "interval", "i86400e" } });
	truncatedFailure.pop_back ();
	torrent.ParseTrackerResponse (6, truncatedFailure);
	assert (torrent.GetTrackerError (6) == "malformed response");
	assert (torrent.GetInterval (6) == MIN_TRACKER_ANNOUNCE_INTERVAL * 1000);
}

// Query values (peer id, tracker id) must be percent-encoded because
// URL::create_query() does not encode parameters.
static void TestQueryValueEncoding ()
{
	const std::string peerID ("-I2PD-0123456789abcd", 20);
	assert (PercentEncodeQueryValue (peerID) == peerID); // unreserved bytes survive
	assert (PercentEncodeQueryValue (std::string_view ("a b&c=d/e?f%g", 13)) == "a%20b%26c%3Dd%2Fe%3Ff%25g");
	const std::string binary ("\x00\x01\x7F\xFF", 4);
	assert (PercentEncodeQueryValue (binary) == "%00%01%7F%FF");
	assert (PercentEncodeQueryValue ("").empty ());
	assert (PercentEncodeQueryValue ("~-._").size () == 4); // unreserved per RFC 3986
}

// Peer ids are per torrent and random: two torrents with the same info
// hash
// must not share one, and neither may be the info hash or identity
// hash.
static void TestPerTorrentPeerID ()
{
	auto first = MakeVerifiedTorrent ("peer-id", false).torrent;
	auto second = std::make_shared<Torrent> (first->GetInfoHash ());
	assert (first->GetInfoHash () == second->GetInfoHash ());
	const auto & id = first->GetPeerID ();
	assert (id.size () == 20);
	assert (std::memcmp (id.data (), "-I2PD-", 6) == 0);
	assert (std::memcmp (id.data (), second->GetPeerID ().data (), id.size ()) != 0);
	// The id is stable for the lifetime of the torrent.
	const auto copy = first->GetPeerID ();
	assert (std::memcmp (copy.data (), first->GetPeerID ().data (), id.size ()) == 0);
	assert (std::memcmp (id.data (), first->GetInfoHash ().data (), id.size ()) != 0);
	for (size_t i = 6; i < id.size (); ++i) assert (std::isalnum (id[i]) != 0);
}

static void TestPeerIDProviderFailure ()
{
	for (bool partial : { false, true })
	{
		auto torrent = MakeVerifiedTorrent ("peer-id-failure", false).torrent;
		assert (torrent->HasPeerID () && torrent->IsValid ());
		TorrentPeerIDTestAccess::FailGeneration (*torrent, partial);
		assert (!torrent->HasPeerID ());
		assert (!torrent->IsValid () && torrent->IsStopped ());
		assert (torrent->GetError () == eTorrentErrorRandomSource);
		assert (!torrent->GetErrorStr ().empty ());
		assert (std::all_of (
			torrent->GetPeerID ().begin (), torrent->GetPeerID ().end (), [] (uint8_t value) { return value == 0; }));
		// Neither a filesystem completion nor administrative resume may
		// make a failed identity publishable. No global provider is changed.
		torrent->SetError (eTorrentErrorNoError);
		torrent->SetStopped (false);
		assert (torrent->GetError () == eTorrentErrorRandomSource);
		assert (!torrent->HasPeerID () && torrent->IsStopped ());
	}
}

static void TestExtendedHandshakeFieldTypes ()
{
	const auto valid = Dict ({ { "m", Dict ({ { "ut_metadata", "i1e" }, { "disabled", "i0e" } }) },
		{ "metadata_size", "i64e" }, { "reqq", "i17e" }, { "v", Bytes ("valid") }, { "unknown", "le" } });
	for (const auto & [field, invalid] :
		std::initializer_list<std::pair<std::string, std::string>> { { "m", "i1e" }, { "m", Bytes ("not-a-map") },
			{ "m", Dict ({ { "ut_metadata", Bytes ("1") } }) }, { "m", Dict ({ { "unknown", "le" } }) },
			{ "metadata_size", Bytes ("64") }, { "reqq", "de" }, { "v", "i1e" } })
	{
		auto torrent = MakeVerifiedTorrent ("handshake-types", false).torrent;
		PeerConnection peer (nullptr, nullptr, torrent);
		// Valid fields precede the bad value: none may be installed early.
		std::string encoded = "d";
		if (field != "m") encoded += Bytes ("m") + Dict ({ { "ut_metadata", "i9e" } });
		if (field != "reqq") encoded += Bytes ("reqq") + "i19e";
		if (field != "v") encoded += Bytes ("v") + Bytes ("uncommitted");
		encoded += Bytes (field) + invalid + "e";
		PeerExtendedHandshakeTestAccess::Parse (peer, encoded);
		assert (PeerExtendedHandshakeTestAccess::Uncommitted (peer));
		// Malformation must not consume the write-once negotiation slot.
		PeerExtendedHandshakeTestAccess::Parse (peer, valid);
		assert (PeerExtendedHandshakeTestAccess::Accepted (peer));
	}
	// BEP 10 assigns zero the meaning "disable this extension". Unknown
	// extension names with positive integer IDs remain forward compatible.
	auto torrent = MakeVerifiedTorrent ("handshake-disable", false).torrent;
	PeerConnection disabled (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Parse (disabled,
		Dict ({ { "m", Dict ({ { "ut_metadata", "i0e" }, { "future_extension", "i7e" } }) },
			{ "v", Bytes ("disabled") } }));
	assert (PeerExtendedHandshakeTestAccess::Disabled (disabled));
	// BEP 9 metadata_size values outside 1..MAX_PEER_METADATA_SIZE must
	// clear any remote size instead of publishing an invalid request size.
	for (const char * invalid : { "i0e", "i-1e", "i1638401e" })
	{
		auto torrent = MakeVerifiedTorrent ("handshake-size", false).torrent;
		PeerConnection peer (nullptr, nullptr, torrent);
		PeerExtendedHandshakeTestAccess::Parse (
			peer, Dict ({ { "m", Dict ({ { "ut_metadata", "i1e" } }) }, { "metadata_size", invalid } }));
		assert (PeerExtendedHandshakeTestAccess::RemoteMetadataSize (peer) == 0);
	}
	auto boundary = MakeVerifiedTorrent ("handshake-size-boundary", false).torrent;
	PeerConnection accepted (nullptr, nullptr, boundary);
	PeerExtendedHandshakeTestAccess::Parse (
		accepted, Dict ({ { "m", Dict ({ { "ut_metadata", "i1e" } }) }, { "metadata_size", "i1638400e" } }));
	assert (PeerExtendedHandshakeTestAccess::RemoteMetadataSize (accepted) == MAX_PEER_METADATA_SIZE);
}

static void TestInterestTracksSelectionAndActiveRequests ()
{
	auto torrent = MakeVerifiedTorrent ("peer-interest", false).torrent;
	torrent->SetStopped (false);
	PeerConnection peer (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, true);
	assert (peer.IsInterested ());
	// Withdrawing selection must retain responses already in flight.
	assert (torrent->SetFilePriority (0, 0));
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 1, true);
	assert (peer.IsInterested ());
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, true);
	assert (!peer.IsInterested ());
	assert (torrent->SetFilePriority (0, 1));
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, true);
	assert (peer.IsInterested ());
	// Availability can disappear without a file-selection mutation.
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, false);
	assert (!peer.IsInterested ());
	// Availability messages must reconcile without a keep-alive tick.
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, true);
	PeerExtendedHandshakeTestAccess::HaveNone (peer);
	assert (!peer.IsInterested ());
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 1, true);
	PeerExtendedHandshakeTestAccess::HaveNone (peer);
	assert (peer.IsInterested ());
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, true);
	PeerExtendedHandshakeTestAccess::EmptyBitfield (peer);
	assert (!peer.IsInterested ());
	torrent->SetStopped (true);
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 1, true);
	assert (!peer.IsInterested ());
	PeerExtendedHandshakeTestAccess::RefreshInterest (peer, 0, false);
}

static void TestCompactTrackerFraming ()
{
	for (const size_t length :
		{ size_t { 0 }, size_t { 1 }, size_t { 31 }, size_t { 32 }, size_t { 33 }, size_t { 63 }, size_t { 64 } })
	{
		auto fixture = MakeVerifiedTorrent ("compact-tracker-framing", false);
		auto & torrent = *fixture.torrent;
		std::string hashes (length, '\0');
		for (size_t offset = 0; offset + 32 <= length; offset += 32)
			hashes[offset] = static_cast<char> (1 + offset / 32);
		for (const size_t tracker : { size_t { 0 }, size_t { 1 } })
			torrent.ParseTrackerResponse (tracker,
				Dict ({ { "interval", "i1800e" }, { "complete", "i42e" }, { "incomplete", "i43e" },
					{ "peers", CompactPeers ({ 0x11 }) } }));
		const auto previous = torrent.GetNonConnectedPeers (0);
		torrent.ParseTrackerResponse (
			0, Dict ({ { "interval", "i7200e" }, { "complete", "i7e" }, { "peers", Bytes (hashes) } }));
		torrent.HandleDatagramTrackerResponse (
			1, 7200, reinterpret_cast<const uint8_t *> (hashes.data ()), hashes.size (), 7, 8);
		for (const size_t tracker : { size_t { 0 }, size_t { 1 } })
		{
			if (length % i2p::data::IdentHash::len)
			{
				assert (torrent.GetTrackerError (tracker) == "malformed response");
				assert (torrent.GetInterval (tracker) == 1800 * 1000);
				assert (torrent.GetNumSeeders (tracker) == 42 && torrent.GetNumLeechers (tracker) == 43);
				assert (torrent.GetNonConnectedPeers (tracker) == previous);
			}
			else
			{
				assert (torrent.GetTrackerError (tracker).empty ());
				assert (torrent.GetInterval (tracker) == 7200 * 1000);
				assert (std::cmp_equal (torrent.GetNumPeers (tracker), length / i2p::data::IdentHash::len));
			}
		}
		// Reject an invalid public API range before reading or publishing it.
		torrent.HandleDatagramTrackerResponse (2, 60, nullptr, 32, 1, 2);
		assert (torrent.GetTrackerError (2) == "malformed response");
		torrent.HandleDatagramTrackerResponse (2, 60, nullptr, 0, 1, 2);
		assert (torrent.GetTrackerError (2).empty () && torrent.GetNumPeers (2) == 0);
	}
}

static void TestDatagramTrackerCountBounds ()
{
	auto fixture = MakeVerifiedTorrent ("datagram-count-bounds", false);
	auto & torrent = *fixture.torrent;
	const int maximum = std::numeric_limits<int>::max ();
	for (const auto & [count, expected] :
		std::initializer_list<std::pair<int64_t, int>> { { std::numeric_limits<int64_t>::min (), 0 }, { -1, 0 },
			{ 0, 0 }, { maximum, maximum }, { int64_t { maximum } + 1, maximum },
			{ std::numeric_limits<uint32_t>::max (), maximum }, { std::numeric_limits<int64_t>::max (), maximum } })
	{
		// Preserve signed caller clamping and match HTTP's numeric bounds.
		torrent.HandleDatagramTrackerResponse (0, 900, nullptr, 0, count, count);
		assert (torrent.GetTrackerError (0).empty ());
		assert (torrent.GetNumSeeders (0) == expected);
		assert (torrent.GetNumLeechers (0) == expected);
		const std::string value = "i" + std::to_string (count) + "e";
		torrent.ParseTrackerResponse (1, Dict ({ { "complete", value }, { "incomplete", value } }));
		assert (torrent.GetTrackerError (1).empty ());
		assert (torrent.GetNumSeeders (1) == expected);
		assert (torrent.GetNumLeechers (1) == expected);
	}

	// Keep the caller's actual decoded wire type at the API boundary.
	// Narrowing to int here would turn UINT32_MAX into a negative count.
	const uint32_t wireCount = std::numeric_limits<uint32_t>::max ();
	torrent.HandleDatagramTrackerResponse (0, 900, nullptr, 0, wireCount, wireCount);
	assert (torrent.GetNumSeeders (0) == maximum);
	assert (torrent.GetNumLeechers (0) == maximum);
}

static void TestTrackerKnownFieldTypes ()
{
	for (const auto & [field, invalid] : std::initializer_list<std::pair<std::string, std::string>> {
			 { "interval", Bytes ("60") }, { "min interval", "le" }, { "min_interval", "de" },
			 { "complete", Bytes ("0") }, { "incomplete", "le" }, { "peers", "i1e" }, { "failure reason", "i1e" } })
	{
		auto fixture = MakeVerifiedTorrent ("tracker-types", false);
		auto & torrent = *fixture.torrent;
		torrent.ParseTrackerResponse (0,
			Dict ({ { "complete", "i42e" }, { "incomplete", "i43e" }, { "interval", "i1800e" },
				{ "min interval", "i600e" }, { "tracker id", Bytes ("good") }, { "peers", CompactPeers ({ 0x11 }) } }));
		const auto interval = torrent.GetInterval (0);
		torrent.ReportTrackerFailure (0, "prior failure");
		const auto priorRetry = torrent.GetNextTrackerRequestTime (0);
		std::string encoded = "d";
		if (field != "complete") encoded += Bytes ("complete") + "i7e";
		if (field != "peers") encoded += Bytes ("peers") + CompactPeers ({ 0x22 });
		encoded += Bytes ("tracker id") + Bytes ("uncommitted") + Bytes (field) + invalid + "e";
		torrent.ParseTrackerResponse (0, encoded);
		assert (torrent.GetTrackerError (0) == "malformed response");
		assert (torrent.GetNumSeeders (0) == 42 && torrent.GetNumLeechers (0) == 43);
		assert (torrent.GetInterval (0) == interval && torrent.GetMinInterval (0) == 600 * 1000);
		assert (torrent.GetTrackerID (0) == "good" && torrent.GetNumPeers (0) == 1);
		const auto peers = torrent.GetNonConnectedPeers (0);
		std::array<uint8_t, i2p::data::IdentHash::len> expected { };
		expected.front () = 0x11;
		expected.back () = 0x7F;
		assert (peers.size () == 1 && peers.contains (i2p::data::IdentHash (expected.data ())));
		assert (torrent.GetNextTrackerRequestTime (0) >= priorRetry + 600 * 1000);
		// Unknown fields and unusable opaque tracker IDs stay ignorable.
		torrent.ParseTrackerResponse (0, Dict ({ { "unknown", "le" }, { "tracker id", "i1e" } }));
		assert (torrent.GetTrackerError (0).empty () && torrent.GetTrackerID (0) == "good");
	}
}

static void TestPeerBitfieldInitialization ()
{
	auto torrent = MakeVerifiedTorrent ("bitfield-once", false).torrent;
	torrent->SetStopped (false);
	PeerConnection repeated (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Bitfield (repeated, { });
	PeerExtendedHandshakeTestAccess::Bitfield (repeated, { 0x80, 0x00 });
	assert (!repeated.IsRemoteBitfieldReceived ());
	PeerExtendedHandshakeTestAccess::Bitfield (repeated, { 0x80 });
	assert (repeated.IsPieceAvailable (0) && !repeated.IsPieceAvailable (1));
	PeerExtendedHandshakeTestAccess::Bitfield (repeated, { 0x40 });
	PeerExtendedHandshakeTestAccess::HaveNoneRaw (repeated);
	PeerExtendedHandshakeTestAccess::Bitfield (repeated, { 0x80 });
	PeerExtendedHandshakeTestAccess::HaveAll (repeated);
	assert (repeated.IsPieceAvailable (0) && !repeated.IsPieceAvailable (1));

	// HAVE initializes the peer bitfield just like Java: a following
	// BITFIELD/HAVE_ALL cannot rewrite availability.
	PeerConnection haveFirst (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Have (haveFirst, 1);
	assert (haveFirst.IsRemoteBitfieldReceived () && !haveFirst.IsPieceAvailable (0) && haveFirst.IsPieceAvailable (1));
	PeerExtendedHandshakeTestAccess::Bitfield (haveFirst, { 0x80 });
	PeerExtendedHandshakeTestAccess::HaveAll (haveFirst);
	assert (!haveFirst.IsPieceAvailable (0) && haveFirst.IsPieceAvailable (1));

	// An out-of-range HAVE leaves the bitfield uninitialized so the normal
	// BITFIELD still applies.
	PeerConnection invalidHave (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Have (invalidHave, 5);
	assert (!invalidHave.IsRemoteBitfieldReceived ());
	PeerExtendedHandshakeTestAccess::Bitfield (invalidHave, { 0x80 });
	assert (invalidHave.IsRemoteBitfieldReceived () && invalidHave.IsPieceAvailable (0));

	// BEP 6 SUGGEST also establishes availability like HAVE, even before a
	// bitfield arrives, and preserves the suggestion hint for request policy.
	PeerConnection suggested (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Suggest (suggested, 1);
	assert (suggested.IsRemoteBitfieldReceived () && !suggested.IsPieceAvailable (0) && suggested.IsPieceAvailable (1));
	assert (suggested.ResetSuggestedPieceIndex () == 1 && suggested.ResetSuggestedPieceIndex () == -1);
	PeerExtendedHandshakeTestAccess::Bitfield (suggested, { 0x80 });
	PeerExtendedHandshakeTestAccess::HaveAll (suggested);
	assert (!suggested.IsPieceAvailable (0) && suggested.IsPieceAvailable (1));
	PeerConnection invalidSuggest (nullptr, nullptr, torrent);
	PeerExtendedHandshakeTestAccess::Suggest (invalidSuggest, 5);
	assert (!invalidSuggest.IsRemoteBitfieldReceived ());
	PeerExtendedHandshakeTestAccess::Bitfield (invalidSuggest, { 0x80 });
	assert (invalidSuggest.IsPieceAvailable (0) && invalidSuggest.ResetSuggestedPieceIndex () == -1);

	// No availability message has a usable piece count on a magnet.
	// In particular, HAVE_ALL must not trigger seed-to-seed teardown.
	auto magnet = std::make_shared<Torrent> (torrent->GetInfoHash ());
	assert (!magnet->AreAllSelectedPiecesVerified ());
	auto awaitingMetadata = std::make_shared<PeerConnection> (nullptr, nullptr, magnet);
	PeerExtendedHandshakeTestAccess::HaveAll (*awaitingMetadata);
	PeerExtendedHandshakeTestAccess::HaveNoneRaw (*awaitingMetadata);
	PeerExtendedHandshakeTestAccess::Bitfield (*awaitingMetadata, { 0x80 });
	PeerExtendedHandshakeTestAccess::Have (*awaitingMetadata, 0);
	assert (!awaitingMetadata->IsRemoteBitfieldReceived () && !awaitingMetadata->IsRemoteSeed ());
}

// Dials have a smaller bound than peers and a session may hold more
// peers than a single torrent.
static void TestConnectionLimitRelations ()
{
	static_assert (MAX_DIALS_PER_TORRENT < MAX_PEERS_PER_TORRENT, "dials are bounded below the peer limit");
	static_assert (MAX_TOTAL_DIALS >= MAX_DIALS_PER_TORRENT, "global dial limit covers one torrent");
	static_assert (MAX_TOTAL_PEERS > MAX_PEERS_PER_TORRENT, "global limit exceeds the per-torrent limit");
	static_assert (
		MAX_PEERS_PER_TORRENT <= static_cast<size_t> (MAX_CONTROL_PEERS), "control snapshots can list a full torrent");
	static_assert (MAX_PEX_PEERS_PER_MESSAGE < MAX_PEX_TRACKED_PEERS, "one message is a subset of the tracked set");

	auto fixture = MakeVerifiedTorrent ("limits", false);
	assert (fixture.torrent->HasConnectionRoom ());
	// With no connections there is nothing to rotate and nothing to add.
	assert (!fixture.torrent->EvictIdleConnection ());
	static_assert (DEFAULT_MAX_PEERS_PER_TORRENT == 24);
	static_assert (MAX_PEERS_PER_TORRENT == 40);
	static_assert (DEFAULT_MAX_PEERS_PER_TORRENT <= MAX_PEERS_PER_TORRENT);
	static_assert (Torrent::PeerLimitFor (0, 0, MAX_PEERS_PER_TORRENT) == 6);
	static_assert (Torrent::PeerLimitFor (0, 0, DEFAULT_MAX_PEERS_PER_TORRENT) == 6);
	static_assert (Torrent::PeerLimitFor (10, 0, 40) == 4);
	static_assert (Torrent::PeerLimitFor (11, 0, 40) == 10);
	static_assert (Torrent::PeerLimitFor (25, 0, 40) == 10);
	static_assert (Torrent::PeerLimitFor (26, 0, 40) == 16);
	static_assert (Torrent::PeerLimitFor (80, 0, 40) == 16);
	static_assert (Torrent::PeerLimitFor (81, 0, 200) == MAX_PEERS_PER_TORRENT);
	static_assert (Torrent::PeerLimitFor (81, 0, DEFAULT_MAX_PEERS_PER_TORRENT) == DEFAULT_MAX_PEERS_PER_TORRENT);
	static_assert (Torrent::PeerLimitFor (81, 0, MAX_PEERS_PER_TORRENT) == MAX_PEERS_PER_TORRENT);
	static_assert (Torrent::PeerLimitFor (81, 1, 40) == 6);
	static_assert (Torrent::PeerLimitFor (81, 16, 40) == 12);
	static_assert (Torrent::PeerLimitFor (81, 32, 40) == 40);
	static_assert (Torrent::PeerLimitFor (81, 16, 8) == 8);
	assert (!fixture.torrent->AddConnection (nullptr, 0));
	assert (fixture.torrent->GetConnections ().empty ());

	TorrentInfo info { };
	assert (info.maxPeers == 0 && info.peers == 0);
	TorrentsSnapshot snapshot { };
	assert (snapshot.maxPeersPerTorrent == 0 && snapshot.maxTotalPeers == 0);
	// The engine-internal recheck command keeps its own enum value.
	assert (TorrentCommandKind::Recheck != TorrentCommandKind::AddFile);
}

// Registry retirement precedes asynchronous Close(). Old completions
// cannot remove a newer connection for the same authenticated identity.
static void TestConnectionRetirement ()
{
	struct Peer
	{
	};
	std::map<size_t, std::weak_ptr<Peer>> peers;
	std::vector<std::shared_ptr<Peer>> owners;
	for (size_t i = 0; i < MAX_PEERS_PER_TORRENT; ++i)
	{
		owners.push_back (std::make_shared<Peer> ());
		peers.emplace (i, owners.back ());
	}
	const auto old = owners.front ();
	assert (RetirePeerConnection (peers, size_t { 0 }, old));
	assert (peers.size () == MAX_PEERS_PER_TORRENT - 1);
	// The posted close has not run. A second admission cannot reuse
	// this victim, and the one free slot can admit one replacement.
	assert (!RetirePeerConnection (peers, size_t { 0 }, old));
	auto replacement = std::make_shared<Peer> ();
	assert (peers.emplace (0, replacement).second);
	assert (peers.size () == MAX_PEERS_PER_TORRENT);
	assert (!RetirePeerConnection (peers, size_t { 0 }, old));
	assert (peers.at (0).lock () == replacement);
	assert (RetirePeerConnection (peers, size_t { 0 }, replacement));
	assert (!RetirePeerConnection (peers, size_t { 0 }, replacement));
}

int main ()
{
	TestResumeVerificationGate ();
	TestVerificationAnnounceGate ();
	TestMixedExistingFiles ();
	TestExistingFinalDataIsHashed ();
	TestTrackerPeerForms ();
	TestTrackerIntervalAndTrackerID ();
	TestQueryValueEncoding ();
	TestPerTorrentPeerID ();
	TestPeerIDProviderFailure ();
	TestExtendedHandshakeFieldTypes ();
	TestInterestTracksSelectionAndActiveRequests ();
	TestTrackerKnownFieldTypes ();
	TestCompactTrackerFraming ();
	TestDatagramTrackerCountBounds ();
	TestPeerBitfieldInitialization ();
	TestConnectionLimitRelations ();
	TestConnectionRetirement ();
	return 0;
}

#else
int main ()
{
	return 0;
}
#endif

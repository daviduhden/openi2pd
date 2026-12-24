/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: payload capability regression cases for manual CI.
 * Checks bounded cross-file IO and recovery without filesystem
 * fallback.
 */
#include "Torrents.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <map>
#include <stdexcept>
#include <vector>
#ifndef NO_TORRENTS
using namespace i2p::torrents;
class MemoryStorage final : public TorrentPayloadStorage
{
public:
	std::map<std::string, std::vector<uint8_t>> files;
	struct Handle
	{
		std::string name;
		bool writable;
	};
	std::map<uint64_t, Handle> handles;
	uint64_t next = 1;
	size_t calls = 0, opens = 0;
	bool failRead = false, failWrite = false, throwOpen = false, throwClose = false;
	size_t closes = 0;
	uint64_t Open (const std::filesystem::path & relative, uint64_t length, bool create, std::string &) override
	{
		++opens;
		if (throwOpen) throw std::runtime_error ("injected provider failure");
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
		++calls;
		assert (bytes.size () <= MaxTransfer);
		if (failRead || !handles.contains (handle)) return false;
		auto & f = files[handles.at (handle).name];
		if (offset > f.size () || bytes.size () > f.size () - offset) return false;
		std::copy_n (f.data () + offset, bytes.size (), bytes.data ());
		return true;
	}
	bool Write (uint64_t handle, uint64_t offset, std::span<const uint8_t> bytes, std::string &) override
	{
		++calls;
		assert (bytes.size () <= MaxTransfer);
		if (failWrite || !handles.contains (handle) || !handles.at (handle).writable) return false;
		auto & f = files[handles.at (handle).name];
		if (offset > f.size () || bytes.size () > f.size () - offset) return false;
		std::copy (bytes.begin (), bytes.end (), f.begin () + offset);
		return true;
	}
	bool Close (uint64_t handle, std::string &) override
	{
		++closes;
		const bool removed = handles.erase (handle) == 1;
		if (throwClose) throw std::runtime_error ("close outcome unknown");
		return removed;
	}
};
int main ()
{
	auto backend = std::make_shared<MemoryStorage> ();
	// Virtual paths have no filesystem authority and need never exist on
	// disk.
	auto root = std::filesystem::path ("payload-capability-root");
	auto first = std::make_shared<TorrentFile> (root / "first", 20000);
	auto second = std::make_shared<TorrentFile> (root / "second", 20000);
	first->SetPayloadStorage (backend, root);
	second->SetPayloadStorage (backend, root);
	first->SetIsPart (false);
	second->SetIsPart (false);
	std::vector<uint8_t> piece (32768);
	for (size_t i = 0; i < piece.size (); ++i) piece[i] = static_cast<uint8_t> (i * 17);
	assert (first->Save (0, piece.data (), 20000));
	assert (second->Save (0, piece.data () + 20000, piece.size () - 20000));
	assert (backend->calls == 3); // One file spans two bounded broker requests.
	std::array<uint8_t, SHA_DIGEST_LENGTH> digest { };
	SHA1 (piece.data (), piece.size (), digest.data ());
	Piece verified (piece.size (), digest.data ());
	const std::vector<PieceFileFragment> layout { { first, 0, 0, 20000 }, { second, 0, 20000, piece.size () - 20000 } };
	const std::atomic<bool> stopping { false };
	std::vector<uint8_t> block;
	verified.Complete ();
	assert (verified.ReadVerifiedBlock (layout, 0, 16, verified.GetBlockEpoch (), stopping, block));
	assert (block.size () == 16 && std::equal (block.begin (), block.end (), piece.begin ()));
	verified.SetIsSaving (true);
	assert (verified.IsSaving () && !verified.IsVerified ());
	assert (!verified.HasBlock (0));
	std::vector<uint8_t> withheld;
	assert (!verified.CopyBlock (0, 16, withheld));
	verified.ReleaseData (); // Queued writes retain their verified payload buffer.
	assert (verified.HasData ());
	verified.SetIsSaving (false);
	assert (verified.IsVerified ());
	auto metadata = Torrent::CreateV1 ("saving", { { "payload", piece.size () } }, piece.size (), { digest });
	assert (metadata);
	auto & restored = metadata->GetPiece (0);
	restored.Complete (true);
	assert (restored.IsSaving ());
	assert (!metadata->AreAllPiecesVerified ());
	restored.SetIsSaving (false);
	restored.MarkPendingVerification ();
	assert (restored.VerifyPendingPayload (layout, restored.GetBlockEpoch (), stopping));
	assert (!metadata->AreAllPiecesVerified ());
	restored.FinishLocalVerification ();
	assert (metadata->AreAllPiecesVerified ());
	restored.SetIsSaving (true);
	assert (!metadata->AreAllPiecesVerified ());
	restored.SetIsSaving (false);
	assert (metadata->AreAllPiecesVerified ());
	metadata->SetComplete ();
	assert (metadata->IsComplete ());
	metadata->InvalidatePiece (0);
	assert (!metadata->IsComplete () && !metadata->GetPiece (0).IsComplete ());
	backend->failWrite = true;
	verified.SetIsSaving (true);
	assert (!verified.WriteVerifiedPayload (layout, verified.GetBlockEpoch ()));
	assert (!verified.IsVerified () && !first->IsOpen ());
	verified.MarkCorrupt ();
	backend->failWrite = false;
	verified.Complete ();
	assert (verified.ReadVerifiedBlock (layout, 0, 16, verified.GetBlockEpoch (), stopping, block));
	verified.SetIsSaving (true);
	assert (verified.WriteVerifiedPayload (layout, verified.GetBlockEpoch ()));
	assert (verified.IsVerified ());
	backend->failRead = true;
	auto before = backend->opens;
	verified.MarkPendingVerification ();
	assert (!verified.VerifyPendingPayload (layout, verified.GetBlockEpoch (), stopping));
	assert (!verified.IsVerified () && !first->IsOpen ());
	backend->failRead = false;
	assert (verified.VerifyPendingPayload (layout, verified.GetBlockEpoch (), stopping));
	verified.FinishLocalVerification ();
	assert (backend->opens > before); // A failed capability is reopened on retry.
	assert (!first->Save (19999, piece.data (), 2));
	assert (!first->Load (SIZE_MAX, piece.data (), 1));
	// Zero-length files must not produce a fragment/open, otherwise a SAF
	// restart would try to acquire a document that was never created.
	auto zeroLayout = Torrent::CreateV1 (
		"zero-length-layout", { { "a.bin", 8192 }, { "empty.bin", 0 }, { "b.bin", 8192 } }, 16384, { digest });
	assert (zeroLayout && zeroLayout->GetNumPieces () == 1);
	auto zeroFragments = zeroLayout->GetPieceFileFragments (0);
	assert (zeroFragments.size () == 2);
	for (const auto & fragment : zeroFragments) assert (fragment.fragmentSize > 0);
	// A final-name file is normally opened read-only for seeding. If a
	// later hash failure invalidates the piece, Save must close that
	// descriptor and reopen it writable instead of writing through the
	// read-only handle.
	first->Open (false);
	assert (first->IsOpen ());
	const auto opensBeforeUpgrade = backend->opens;
	assert (first->Save (0, piece.data (), 16));
	assert (backend->opens == opensBeforeUpgrade + 1);
	assert (first->IsOpen ());
	first->Close ();
	// A document that is absent at startup is not silently "present": the
	// startup probe sees a closed capability and leaves the piece
	// downloadable.
	auto missing = std::make_shared<TorrentFile> (root / "missing.bin", 4096);
	missing->SetPayloadStorage (backend, root);
	missing->SetIsPart (false);
	// The startup probe opens/closes without caching or logging and
	// reports absence so a deleted/revoked document stays downloadable.
	assert (!missing->ProbePayload ());
	assert (first->ProbePayload ());
	missing->Open (false);
	assert (!missing->IsOpen ());
	missing->Open (true);
	assert (missing->IsOpen ());
	missing->Close ();
	first->Close ();
	second->Close ();
	assert (backend->handles.empty ());
	backend->throwOpen = true;
	assert (!first->ProbePayload ());
	assert (!first->Save (0, piece.data (), 16));
	assert (!first->IsOpen ());
	backend->throwOpen = false;
	backend->throwClose = true;
	const auto beforeClose = backend->closes;
	{
		TorrentFile probe (root / "first", 20000);
		probe.SetPayloadStorage (backend, root);
		probe.SetIsPart (false);
		assert (!probe.ProbePayload ());
		probe.Open (false);
		assert (probe.IsOpen ());
		assert (!probe.Save (0, piece.data (), 16));
		assert (!probe.IsOpen ());
		probe.Open (false);
		assert (probe.IsOpen ());
	}
	// Probe, failed upgrade and destruction each release once.
	assert (backend->closes == beforeClose + 3 && backend->handles.empty ());

	// BEP 47 padding never touches a worker capability or creates a path.
	auto padBackend = std::make_shared<MemoryStorage> ();
	auto padRoot = std::filesystem::path ("payload-padding-root");
	auto pad = std::make_shared<TorrentFile> (padRoot / "padding.bin", 16384, true);
	pad->SetPayloadStorage (padBackend, padRoot);
	assert (pad->IsPadding () && !pad->IsPart ());
	pad->SetIsPart (true);
	assert (!pad->IsPart ());
	pad->Open (true);
	pad->Open (false);
	assert (!pad->IsOpen ());
	assert (pad->ProbePayload ());
	assert (pad->Save (0, piece.data (), 16384));
	std::array<uint8_t, 16384> paddingBytes;
	paddingBytes.fill (0x5a);
	assert (pad->Load (0, paddingBytes.data (), paddingBytes.size ()));
	assert (std::all_of (paddingBytes.begin (), paddingBytes.end (), [] (uint8_t value) { return value == 0; }));
	assert (pad->Save (0, nullptr, 0));
	assert (pad->Load (0, nullptr, 0));
	assert (!pad->Save (16384, piece.data (), 1));
	assert (!pad->Load (16384, paddingBytes.data (), 1));
	assert (!pad->Save (0, nullptr, 1));
	assert (!pad->Load (0, nullptr, 1));
	assert (!pad->Load (SIZE_MAX, paddingBytes.data (), 1));
	assert (!pad->Save (SIZE_MAX, piece.data (), 1));
	std::string padError;
	assert (pad->RemovePayload (padError));
	pad->Complete ();
	assert (!pad->IsPart ());
	assert (padBackend->opens == 0 && padBackend->calls == 0 && padBackend->files.empty ()
		&& padBackend->handles.empty ());

	// Piece validation/write/read treat padding ranges as synthetic zeros.
	auto mixedStorage = std::make_shared<MemoryStorage> ();
	auto real = std::make_shared<TorrentFile> (root / "mixed-real.bin", 8192);
	auto padMixed = std::make_shared<TorrentFile> (root / "mixed-pad.bin", 8192, true);
	real->SetPayloadStorage (mixedStorage, root);
	real->SetIsPart (false);
	padMixed->SetPayloadStorage (mixedStorage, root);
	const std::string mixedData = std::string (8192, 'm') + std::string (8192, '\0');
	assert (real->Save (0, reinterpret_cast<const uint8_t *> (mixedData.data ()), 8192));
	std::array<uint8_t, SHA_DIGEST_LENGTH> mixedHash { };
	assert (SHA1 (reinterpret_cast<const uint8_t *> (mixedData.data ()), mixedData.size (), mixedHash.data ()));
	const std::vector<PieceFileFragment> mixedLayout {
		{ real, 0, 0, 8192 },
		{ padMixed, 0, 8192, 8192 },
	};
	const std::atomic<bool> paddingStopping { false };
	Piece mixedVerify (mixedData.size (), mixedHash.data ());
	mixedVerify.MarkPendingVerification ();
	const auto mixedEpoch = mixedVerify.GetBlockEpoch ();
	assert (mixedVerify.VerifyPendingPayload (mixedLayout, mixedEpoch, paddingStopping));
	assert (mixedVerify.FinishLocalVerification (mixedEpoch, true));
	assert (mixedVerify.IsComplete () && mixedVerify.IsVerified ());
	assert (mixedStorage->opens == 1 && mixedStorage->calls == 2);
	// Read path: real bytes plus zeros without touching padding storage.
	Piece mixedRead (mixedData.size (), mixedHash.data ());
	mixedRead.Complete ();
	std::vector<uint8_t> mixedOut;
	const auto mixedReadEpoch = mixedRead.GetBlockEpoch ();
	assert (mixedRead.ReadVerifiedBlock (mixedLayout, 0, mixedData.size (), mixedReadEpoch, paddingStopping, mixedOut));
	assert (mixedOut == std::vector<uint8_t> (mixedData.begin (), mixedData.end ()));
	assert (mixedStorage->files.contains ("mixed-real.bin") && !mixedStorage->files.contains ("mixed-pad.bin"));
	// Write path: the real file is written and padding is skipped.
	Piece mixedWrite (mixedData.size (), mixedHash.data ());
	mixedWrite.MarkCorrupt ();
	auto mixedLease = mixedWrite.AcquireBlockRequest ();
	assert (mixedLease && mixedLease->offset == 0 && mixedLease->length == mixedData.size ());
	assert (mixedWrite.BlockReceived (
		reinterpret_cast<const uint8_t *> (mixedData.data ()), mixedData.size (), 0));
	assert (mixedWrite.VerifyHash ());
	mixedWrite.SetIsSaving (true);
	assert (mixedWrite.WriteVerifiedPayload (mixedLayout, mixedWrite.GetBlockEpoch ()));
	assert (mixedWrite.IsVerified () && !mixedStorage->files.contains ("mixed-pad.bin"));
	// Nonzero padding bytes are rejected rather than persisted.
	Piece badPadding (mixedData.size (), mixedHash.data ());
	badPadding.MarkCorrupt ();
	auto badLease = badPadding.AcquireBlockRequest ();
	assert (badLease);
	std::string corruptPad = mixedData;
	corruptPad[8192] = '\x01';
	assert (badPadding.BlockReceived (reinterpret_cast<const uint8_t *> (corruptPad.data ()), corruptPad.size (), 0));
	// A hash over the changed buffer does not match; build the malformed
	// shape with a matching digest to reach the write-side padding check.
	std::array<uint8_t, SHA_DIGEST_LENGTH> corruptHash { };
	assert (SHA1 (reinterpret_cast<const uint8_t *> (corruptPad.data ()), corruptPad.size (), corruptHash.data ()));
	Piece malformedPadding (corruptPad.size (), corruptHash.data ());
	malformedPadding.MarkCorrupt ();
	auto malformedLease = malformedPadding.AcquireBlockRequest ();
	assert (malformedLease);
	assert (malformedPadding.BlockReceived (
		reinterpret_cast<const uint8_t *> (corruptPad.data ()), corruptPad.size (), 0));
	assert (malformedPadding.VerifyHash ());
	malformedPadding.SetIsSaving (true);
	bool hashMismatch = false;
	assert (!malformedPadding.WriteVerifiedPayload (mixedLayout, malformedPadding.GetBlockEpoch (), &hashMismatch));
	assert (hashMismatch && !mixedStorage->files.contains ("mixed-pad.bin"));

	// Whole-padding piece completes only against the SHA-1 of zeros.
	auto wholePad = std::make_shared<TorrentFile> (root / "whole-pad.bin", 16384, true);
	const std::string zeroPad (16384, '\0');
	std::array<uint8_t, SHA_DIGEST_LENGTH> zeroHash { };
	assert (SHA1 (reinterpret_cast<const uint8_t *> (zeroPad.data ()), zeroPad.size (), zeroHash.data ()));
	const std::vector<PieceFileFragment> wholeLayout { { wholePad, 0, 0, 16384 } };
	Piece whole (16384, zeroHash.data ());
	assert (whole.CompletePadding () && whole.IsComplete () && whole.IsVerified ());
	std::array<uint8_t, SHA_DIGEST_LENGTH> wrongZeroHash { };
	wrongZeroHash.fill (0x7f);
	Piece wrongWhole (16384, wrongZeroHash.data ());
	assert (!wrongWhole.CompletePadding () && !wrongWhole.IsComplete () && !wrongWhole.IsVerified ());
	Piece wholeRead (16384, zeroHash.data ());
	wholeRead.Complete ();
	mixedOut.clear ();
	assert (wholeRead.ReadVerifiedBlock (wholeLayout, 0, 16384, wholeRead.GetBlockEpoch (), paddingStopping, mixedOut));
	assert (std::all_of (mixedOut.begin (), mixedOut.end (), [] (uint8_t value) { return value == 0; }));
	Piece wholeWrite (16384, zeroHash.data ());
	wholeWrite.MarkCorrupt ();
	auto wholeLease = wholeWrite.AcquireBlockRequest ();
	assert (wholeLease && wholeLease->length == 16384);
	assert (wholeWrite.BlockReceived (
		reinterpret_cast<const uint8_t *> (zeroPad.data ()), zeroPad.size (), 0));
	assert (wholeWrite.VerifyHash ());
	wholeWrite.SetIsSaving (true);
	assert (wholeWrite.WriteVerifiedPayload (wholeLayout, wholeWrite.GetBlockEpoch ()));

	// Tail padding shorter than a piece range.
	auto tailReal = std::make_shared<TorrentFile> (root / "tail-real.bin", 8192);
	auto tailPad = std::make_shared<TorrentFile> (root / "tail-pad.bin", 4096, true);
	tailReal->SetPayloadStorage (mixedStorage, root);
	tailReal->SetIsPart (false);
	tailPad->SetPayloadStorage (mixedStorage, root);
	const std::string tailData = std::string (8192, 't') + std::string (4096, '\0');
	std::array<uint8_t, SHA_DIGEST_LENGTH> tailHash { };
	assert (SHA1 (reinterpret_cast<const uint8_t *> (tailData.data ()), tailData.size (), tailHash.data ()));
	assert (tailReal->Save (0, reinterpret_cast<const uint8_t *> (tailData.data ()), 8192));
	const std::vector<PieceFileFragment> tailLayout {
		{ tailReal, 0, 0, 8192 },
		{ tailPad, 0, 8192, 4096 },
	};
	Piece tailVerify (tailData.size (), tailHash.data ());
	tailVerify.MarkPendingVerification ();
	assert (tailVerify.VerifyPendingPayload (tailLayout, tailVerify.GetBlockEpoch (), paddingStopping));
	assert (tailVerify.FinishLocalVerification (tailVerify.GetBlockEpoch (), true));
	Piece tailRead (tailData.size (), tailHash.data ());
	tailRead.Complete ();
	mixedOut.clear ();
	assert (tailRead.ReadVerifiedBlock (
		tailLayout, 8192, 4096, tailRead.GetBlockEpoch (), paddingStopping, mixedOut));
	assert (mixedOut == std::vector<uint8_t> (4096, 0));
	assert (mixedStorage->files.contains ("mixed-real.bin") && mixedStorage->files.contains ("tail-real.bin")
		&& !mixedStorage->files.contains ("mixed-pad.bin") && !mixedStorage->files.contains ("tail-pad.bin")
		&& !mixedStorage->files.contains ("whole-pad.bin"));
}

#else
int main () { }
#endif

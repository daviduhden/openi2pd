/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Torrent transfer-scheduling, accounting and progress tests.
 *
 * Pins the socket-free rules behind the peer scheduler: outbound
 * request
 * expiry, epoch-stale block release, actual-length block accounting,
 * verified-completion progress and decaying peer rate arithmetic, plus
 * the bounded best-effort corrupt-peer counters.
 *
 * Everything here is pure arithmetic, metadata or piece state. No
 * stream, io_context, timer, thread or filesystem payload is involved,
 * so the connection-level call sites (ReleaseExpiredOutgoingRequests,
 * DecayPeerRateAt/AddPeerRateSample, the disk write error path and the
 * hash-mismatch charge) are exercised only through the helpers they
 * use. Those call sites still need a live peer/tunnel run and remain
 * statically reviewed only.
 */

#include <atomic>
#include <cassert>
#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <algorithm>
#include <stdexcept>
#include <set>
#include <string>
#include <vector>
#include "Torrents.h"

#ifndef NO_TORRENTS

namespace i2p
{
namespace torrents
{
	struct TorrentShapingTestAccess
	{
		static void ConfigureTorrent (Torrent & torrent, const LayeredTransferLimits & limits)
		{
			torrent.ConfigureLayeredBudgets (limits);
		}
		static void ConfigurePeer (PeerConnection & peer, const LayeredTransferLimits & limits)
		{
			peer.ConfigureLayeredBudgets (limits);
		}
		static LayeredTransferBudget & TorrentDownload (Torrent & torrent) { return torrent.m_LayeredDownloadBudget; }
		static LayeredTransferBudget & PeerDownload (PeerConnection & peer) { return peer.m_LayeredDownloadBudget; }
		static void ResetPeer (PeerConnection & peer) { peer.ResetLayeredBudgets (); }
		static void ResetTorrent (Torrent & torrent) { torrent.ResetLayeredBudgets (); }
	};
}
}

namespace
{
using namespace i2p::torrents;

i2p::data::IdentHash MakePeer (uint32_t id)
{
	// Distinct, deterministic identities without a random source.
	i2p::data::IdentHash peer { };
	peer[0] = static_cast<uint8_t> (id >> 24);
	peer[1] = static_cast<uint8_t> (id >> 16);
	peer[2] = static_cast<uint8_t> (id >> 8);
	peer[3] = static_cast<uint8_t> (id);
	return peer;
}

Torrent::InfoHash HashBytes (const char * data, size_t len)
{
	Torrent::InfoHash hash;
	SHA1 (reinterpret_cast<const uint8_t *> (data), len, hash.data ());
	return hash;
}

class MemoryPayload final : public TorrentPayloadStorage
{
public:
	std::string bytes;
	size_t reads = 0, writes = 0;
	bool shortRead = false, throwRead = false;
	std::function<void ()> onRead, onWrite;
	bool UsesFinalNames () const override { return true; }
	uint64_t Open (const std::filesystem::path &, uint64_t length, bool, std::string &) override
	{
		return length == bytes.size () ? 1 : 0;
	}
	bool Read (uint64_t handle, uint64_t offset, std::span<uint8_t> out, std::string &) override
	{
		++reads;
		if (throwRead) throw std::runtime_error ("injected provider failure");
		if (handle != 1 || offset > bytes.size () || out.size () > bytes.size () - offset) return false;
		const auto count = shortRead ? out.size () / 2 : out.size ();
		std::copy_n (bytes.begin () + static_cast<size_t> (offset), count, out.begin ());
		if (onRead) onRead ();
		return !shortRead;
	}
	bool Write (uint64_t handle, uint64_t offset, std::span<const uint8_t> in, std::string &) override
	{
		++writes;
		if (onWrite) onWrite ();
		return handle == 1 && offset <= bytes.size () && in.size () <= bytes.size () - offset
			&& std::equal (in.begin (), in.end (), bytes.begin () + static_cast<size_t> (offset));
	}
	bool Close (uint64_t, std::string &) override { return true; }
};

void TestPieceCredit ()
{
	const auto hash = HashBytes ("x", 1);
	Piece large (MAX_PIECE_LENGTH, hash.data ());
	Piece other (2 * REQUEST_BLOCK_SIZE, hash.data ());
	const auto lease = large.AcquireBlockRequest ();
	assert (lease && DownloadPieceCredit::Used () == MAX_PIECE_LENGTH && !large.HasData ());
	assert (!other.AcquireBlockRequest ());
	Piece moved (std::move (large));
	assert (!other.AcquireBlockRequest ());
	moved.ReleaseBlock (lease->offset, lease->epoch);
	assert (DownloadPieceCredit::Used () == 0);
	const auto next = other.AcquireBlockRequest ();
	assert (next && DownloadPieceCredit::Used () == other.GetSize ());
	std::vector<uint8_t> block (next->length);
	assert (other.BlockReceived (block.data (), block.size (), next->offset));
	assert (!other.VerifyHash () && !moved.AcquireBlockRequest ());
	other.ReleaseData ();
	assert (other.HasData () && other.HasBlock (0));
	other.ClearAllRequests ();
	assert (!other.HasData () && !other.HasBlock (0));
	assert (moved.AcquireBlockRequest ());
	moved.Reset ();
	assert (DownloadPieceCredit::Used () == 0);
}

void TestUploadLoadQuota ()
{
	{
		UploadLoadLedger ledger, other;
		const RequestedBlock block { 1, 0, 1 };
		auto ticket = ledger.Acquire (block, 7, 1);
		assert (ticket && ticket->epoch == 7 && ticket->bytes == 1);
		assert (!ledger.Acquire (block, 8, 1));
		assert (!other.Release (ticket));
		assert (!ledger.Cancel ({ 1, 0, 2 })); // CANCEL length must match.
		assert (ledger.Cancel (block) && !ledger.Cancel (block));
		assert (ledger.IsCancelled (block) && ledger.Size () == 1);
		assert (!ledger.Acquire (block, 8, 1)); // Cancel does not free quota.
		for (uint32_t index = 2; index <= MAX_INCOMING_REQUESTS_QUEUE_SIZE; ++index)
			assert (ledger.Acquire ({ index, 0, 1 }, 7, 1));
		assert (!ledger.Acquire ({ 99, 0, 1 }, 7, 1));
		assert (ledger.Release (ticket) && !ledger.Release (ticket));
		auto replacement = ledger.Acquire (block, 8, 1);
		assert (replacement && !ledger.Release (ticket));
		ledger.CancelAll ();
		assert (replacement->cancelled.load () && ledger.Size () == MAX_INCOMING_REQUESTS_QUEUE_SIZE);
		ledger.Close ();
		assert (ledger.Release (replacement));
		assert (!ledger.Acquire ({ 99, 0, 1 }, 8, 1)); // Shutdown never reopens admission.
	}
	{
		// Registry retirement and even owner destruction do not release
		// global bytes while a queued callback still owns the old ticket.
		auto ledger = std::make_unique<UploadLoadLedger> ();
		auto held = ledger->Acquire ({ 1, 0, 1 }, 1, UploadLoadLedger::MaxGlobalBytes);
		assert (held);
		UploadLoadLedger next;
		assert (!next.Acquire ({ 2, 0, 1 }, 1, 1));
		assert (ledger->Release (held));
		assert (!next.Acquire ({ 2, 0, 1 }, 1, 1));
		ledger.reset ();
		assert (!next.Acquire ({ 2, 0, 1 }, 1, 1));
		held.reset ();
		auto abandoned = next.Acquire ({ 2, 0, 1 }, 1, UploadLoadLedger::MaxGlobalBytes);
		assert (abandoned);
	}
	{
		UploadLoadLedger::Ticket abandoned;
		{
			UploadLoadLedger retiring;
			abandoned = retiring.Acquire ({ 3, 0, 1 }, 1, UploadLoadLedger::MaxGlobalBytes);
			assert (abandoned);
		}
		assert (abandoned->cancelled.load ());
		UploadLoadLedger next;
		assert (!next.Acquire ({ 4, 0, 1 }, 1, 1));
		abandoned.reset ();
		assert (next.Acquire ({ 4, 0, 1 }, 1, 1));
	}
	{
		std::vector<std::unique_ptr<UploadLoadLedger>> ledgers;
		for (size_t index = 0; index < UploadLoadLedger::MaxGlobalLoads; ++index)
		{
			if (index % MAX_INCOMING_REQUESTS_QUEUE_SIZE == 0)
				ledgers.push_back (std::make_unique<UploadLoadLedger> ());
			assert (ledgers.back ()->Acquire ({ static_cast<uint32_t> (index), 0, 1 }, 1, 1));
		}
		UploadLoadLedger overflow;
		assert (!overflow.Acquire ({ 0, 0, 1 }, 1, 1));
		ledgers.clear ();
		assert (overflow.Acquire ({ 0, 0, 1 }, 1, 1));
	}
}

void TestUploadScratchPublication ()
{
	auto storage = std::make_shared<MemoryPayload> ();
	storage->bytes.assign (8192, 'u');
	const auto hash = HashBytes (storage->bytes.data (), storage->bytes.size ());
	Piece piece (storage->bytes.size (), hash.data ());
	piece.Complete ();
	auto file = std::make_shared<TorrentFile> ("/virtual/upload", storage->bytes.size ());
	file->SetPayloadStorage (storage, "/virtual");
	const std::vector<PieceFileFragment> fragments { { file, 0, 0, 4096 }, { file, 4096, 4096, 4096 } };
	std::vector<uint8_t> block;
	std::atomic<bool> cancelled { false };
	const auto epoch = piece.GetBlockEpoch ();
	auto read = [&] (std::span<const PieceFileFragment> input)
	{ return piece.ReadVerifiedBlock (input, 0, 4096, epoch, cancelled, block); };
	const std::vector<PieceFileFragment> shortCoverage { { file, 0, 0, 4096 } };
	const std::vector<PieceFileFragment> gap { { file, 0, 0, 4096 }, { file, 4096, 4097, 4095 } };
	const std::vector<PieceFileFragment> overlap { { file, 0, 0, 4096 }, { file, 4096, 4095, 4097 } };
	assert (!read (shortCoverage) && !read (gap) && !read (overlap));
	assert (storage->reads == 0 && !piece.HasData () && !piece.IsVerified ());
	storage->shortRead = true;
	assert (!read (fragments) && block.empty () && !piece.HasData () && !piece.IsVerified ());
	storage->shortRead = false;
	storage->throwRead = true;
	assert (!read (fragments) && !piece.HasData ());
	storage->throwRead = false;
	storage->bytes[0] = 'x';
	assert (!read (fragments) && !piece.HasData () && !piece.IsVerified ());
	storage->bytes[0] = 'u';
	storage->onRead = [&] { cancelled.store (true); };
	assert (!read (fragments) && !piece.HasData () && !piece.IsVerified ());
	storage->onRead = { };
	cancelled.store (false);
	{
		CachePieceCredit full;
		assert (full.Reserve (MAX_PIECE_LENGTH / 4));
		assert (read (fragments) && !piece.HasData () && piece.IsVerified ());
	}
	assert (read (fragments) && piece.HasData () && piece.IsVerified ());
	assert (CachePieceCredit::Used () == piece.GetSize ());
	assert (block == std::vector<uint8_t> (4096, 'u'));
	const auto cachedReads = storage->reads;
	assert (read (fragments) && storage->reads == cachedReads); // No per-block rehash/IO.
	assert (!read (gap) && piece.IsVerified ()); // Bad input preserves the cache.
	cancelled.store (true);
	assert (!read (fragments) && piece.IsVerified ());
	cancelled.store (false);
	piece.ReleaseData ();
	storage->onRead = [&] { piece.MarkPendingVerification (); };
	assert (!read (fragments) && !piece.HasData () && !piece.IsVerified ());

	// Replace the resume claim during the final provider read.
	piece.Complete ();
	const auto retired = piece.GetBlockEpoch ();
	const auto finalRead = storage->reads + fragments.size ();
	storage->onRead = [&]
	{
		if (storage->reads == finalRead) piece.Complete ();
	};
	assert (!piece.ReadVerifiedBlock (fragments, 0, 4096, retired, cancelled, block));
	assert (storage->reads == finalRead && block.empty ());
	assert (piece.IsComplete () && !piece.HasData () && !piece.IsVerified ());
	assert (!piece.MarkCorrupt (retired));
	storage->onRead = { };
	const auto current = piece.GetBlockEpoch ();
	assert (current != retired && piece.ReadVerifiedBlock (fragments, 0, 4096, current, cancelled, block));
	assert (piece.IsVerified () && piece.HasData ());
	assert (!piece.ReadVerifiedBlock (fragments, 0, 4096, retired, cancelled, block) && block.empty ());
	assert (!piece.CopyBlock (0, 4096, block, retired) && block.empty ());
	assert (piece.CopyBlock (0, 4096, block, current) && block.size () == 4096);
}

void TestVerifiedWrite ()
{
	auto storage = std::make_shared<MemoryPayload> ();
	storage->bytes.assign (2048, 'w');
	const auto hash = HashBytes (storage->bytes.data (), storage->bytes.size ());
	Piece piece (storage->bytes.size (), hash.data ());
	auto file = std::make_shared<TorrentFile> ("/virtual/output", storage->bytes.size ());
	file->SetPayloadStorage (storage, "/virtual");
	const std::vector<PieceFileFragment> full { { file, 0, 0, 1024 }, { file, 1024, 1024, 1024 } };
	auto prepare = [&]
	{
		piece.MarkCorrupt ();
		const auto [offset, length] = piece.GetNextBlockToRequest ();
		assert (!offset && length == storage->bytes.size ());
		assert (piece.BlockReceived (reinterpret_cast<const uint8_t *> (storage->bytes.data ()), length, offset));
		piece.SetIsSaving (true);
		assert (piece.VerifyHash ());
		return piece.GetBlockEpoch ();
	};
	const auto first = prepare ();
	assert (!piece.WriteVerifiedPayload (std::span<const PieceFileFragment> (full).first (1), first));
	assert (!storage->writes && !piece.IsVerified ());
	const auto second = prepare ();
	assert (!piece.WriteVerifiedPayload (full, first) && piece.HasData ());
	storage->onWrite = [&]
	{
		assert (piece.IsSaving () && !piece.IsVerified () && !piece.HasData ());
		if (storage->writes == 2) throw std::runtime_error ("injected write failure");
	};
	assert (!piece.WriteVerifiedPayload (full, second));
	assert (storage->writes == 2 && !piece.IsVerified () && !piece.HasData ());
	const auto third = prepare ();
	storage->onWrite = [&]
	{
		piece.MarkCorrupt ();
		assert (DownloadPieceCredit::Used () == storage->bytes.size ());
	};
	assert (!piece.WriteVerifiedPayload (full, third));
	assert (storage->writes == 3 && !piece.IsComplete () && !piece.HasData ());
	assert (DownloadPieceCredit::Used () == 0);
	const auto last = prepare ();
	storage->onWrite = { };
	assert (piece.WriteVerifiedPayload (full, last));
	assert (storage->writes == 5 && piece.IsVerified () && piece.HasData () && !piece.IsSaving ());
	assert (!piece.MarkCorrupt (third));
	assert (piece.IsVerified () && piece.GetBlockEpoch () == last);
	piece.MarkPendingVerification ();
	piece.FinishLocalVerification (last);
	assert (piece.IsVerificationPending ());
	assert (piece.MarkCorrupt (piece.GetBlockEpoch ()));
	assert (!piece.IsVerificationPending () && !piece.IsComplete ());
}

void TestPendingPayload ()
{
	auto storage = std::make_shared<MemoryPayload> ();
	storage->bytes.assign (2 * REQUEST_BLOCK_SIZE + 17, 'v');
	storage->bytes.back () = 'z';
	const auto hash = HashBytes (storage->bytes.data (), storage->bytes.size ());
	Piece piece (storage->bytes.size (), hash.data ());
	auto file = std::make_shared<TorrentFile> ("/virtual/recheck", storage->bytes.size ());
	file->SetPayloadStorage (storage, "/virtual");
	const std::vector<PieceFileFragment> full { { file, 0, 0, storage->bytes.size () } };
	const std::vector<PieceFileFragment> gap { { file, 0, 0, 1 }, { file, 2, 2, storage->bytes.size () - 2 } };
	const std::vector<PieceFileFragment> overflow { { file, 1, 0, storage->bytes.size () } };
	std::atomic<bool> stopping { false };
	piece.MarkPendingVerification ();
	const auto epoch = piece.GetBlockEpoch ();
	assert (!piece.VerifyPendingPayload (gap, epoch, stopping));
	assert (!piece.VerifyPendingPayload (overflow, epoch, stopping));
	assert (!piece.VerifyPendingPayload ({ }, epoch, stopping));
	assert (!storage->reads);
	storage->throwRead = true;
	assert (!piece.VerifyPendingPayload (full, epoch, stopping));
	storage->throwRead = false;
	storage->shortRead = true;
	assert (!piece.VerifyPendingPayload (full, epoch, stopping));
	storage->shortRead = false;
	const auto before = storage->reads;
	storage->onRead = [&]
	{
		// Reentrant inspection would deadlock under the piece lock.
		assert (piece.IsVerificationPending () && !piece.IsVerified ());
		stopping.store (true);
	};
	assert (!piece.VerifyPendingPayload (full, epoch, stopping));
	assert (storage->reads == before + 1);
	stopping.store (false);
	storage->onRead = [&] { piece.MarkPendingVerification (); };
	assert (!piece.VerifyPendingPayload (full, epoch, stopping));
	assert (storage->reads == before + 2 && !piece.HasData ());
	storage->onRead = { };
	assert (!piece.VerifyPendingPayload (full, epoch, stopping));
	assert (storage->reads == before + 2);
	const auto next = piece.GetBlockEpoch ();
	assert (piece.VerifyPendingPayload (full, next, stopping));
	assert (!piece.HasData () && !piece.IsVerified ());
	piece.FinishLocalVerification ();
	assert (piece.IsVerified () && !piece.HasData ());
}

void TestFileLayout ()
{
	// Empty files at either end and on a piece boundary carry
	// no storage authority. Only the middle piece spans files.
	const std::string bytes (2 * MIN_PIECE_LENGTH + 1, 'f');
	const auto hash = HashBytes (bytes.data (), MIN_PIECE_LENGTH);
	auto torrent = Torrent::CreateV1 ("layout",
		{ { "empty1", 0 }, { "first", MIN_PIECE_LENGTH }, { "empty2", 0 }, { "second", 1 }, { "empty3", 0 },
			{ "third", MIN_PIECE_LENGTH }, { "empty4", 0 } },
		MIN_PIECE_LENGTH, { hash, hash, HashBytes (bytes.data (), 1) });
	assert (torrent && torrent->GetNumPieces () == 3);
	const auto & files = torrent->GetFiles ();
	assert (files.size () == 7);
	assert (torrent->GetPieceFileFragments (-1).empty () && torrent->GetPieceFileFragments (3).empty ());
	const auto first = torrent->GetPieceFileFragments (0);
	assert (first.size () == 1 && first[0].file == files[1] && first[0].fragmentSize == MIN_PIECE_LENGTH);
	const auto middle = torrent->GetPieceFileFragments (1);
	assert (middle.size () == 2 && middle[0].file == files[3] && middle[1].file == files[5]);
	assert (middle[0].fragmentSize == 1 && !middle[0].fileOffset && !middle[0].fragmentOffset);
	assert (middle[1].fragmentSize == MIN_PIECE_LENGTH - 1 && !middle[1].fileOffset && middle[1].fragmentOffset == 1);
	const auto tail = torrent->GetPieceFileFragments (2);
	assert (tail.size () == 1 && tail[0].file == files[5]);
	assert (tail[0].fragmentSize == 1 && tail[0].fileOffset == MIN_PIECE_LENGTH - 1 && !tail[0].fragmentOffset);
	assert (torrent->RequestLocalVerificationForExistingFiles ({ false, true, false, false, false, true }) == 2);
	assert (torrent->GetPiece (0).IsVerificationPending () && torrent->GetPiece (2).IsVerificationPending ());
	assert (!torrent->GetPiece (1).IsVerificationPending ());
	assert (torrent->RequestLocalVerificationForExistingFiles ({ false, true, false, true }) == 0);
	assert (torrent->RequestLocalVerificationForExistingFiles ({ false, true, false, true, false, true }) == 1);
}

void TestSessionBudgets ()
{
	const auto limits = TransferLimits::Parse ("0", "1048576", "200");
	assert (limits && !limits->downloadKiB && limits->uploadKiB == TransferLimits::MaxKiB);
	assert (limits->uploadSlots == MAX_TOTAL_PEERS);
	assert (!TransferLimits::Parse ("", "0", "1"));
	assert (!TransferLimits::Parse ("-1", "0", "1"));
	assert (!TransferLimits::Parse ("10x", "0", "1"));
	assert (!TransferLimits::Parse ("0", "1048577", "1"));
	assert (!TransferLimits::Parse ("0", "0", "0"));
	assert (!TransferLimits::Parse ("0", "0", "201"));
	TransferBudget unlimited;
	assert (!unlimited.Limited () && unlimited.Charge (REQUEST_BLOCK_SIZE));
	assert (!unlimited.Charge (0) && !unlimited.Charge (REQUEST_BLOCK_SIZE + 1));
	TransferBudget slow (1);
	slow.Refill (100);
	assert (slow.Charge (REQUEST_BLOCK_SIZE) && !slow.Ready ());
	assert (!slow.Charge (1));
	slow.Refill (99);
	assert (!slow.Charge (1));
	// Preserve the fractional credit from repeated one-ms updates.
	for (uint64_t t = 101; t < 1100; ++t) slow.Refill (t);
	assert (!slow.Charge (1024));
	slow.Refill (1100);
	assert (slow.Charge (1024));
	slow.Refill (17099);
	assert (!slow.Ready ());
	slow.Refill (17100);
	assert (slow.Ready () && slow.Charge (REQUEST_BLOCK_SIZE));
	slow.Refill (std::numeric_limits<uint64_t>::max ());
	assert (slow.Charge (REQUEST_BLOCK_SIZE) && !slow.Charge (1));
	TransferBudget fast (32);
	TransferBudget edited (1);
	edited.Refill (0);
	assert (edited.Charge (REQUEST_BLOCK_SIZE));
	edited.SetLimit (2, 1000);
	assert (!edited.Charge (1025) && edited.Charge (1024));
	edited.SetLimit (2, 1000);
	assert (!edited.Charge (1));
	edited.SetLimit (0, 1000);
	assert (edited.Ready () && edited.Charge (REQUEST_BLOCK_SIZE));
	edited.SetLimit (16, 2000);
	assert (!edited.Ready ());
	edited.Refill (3000);
	assert (edited.Ready ());
	assert (fast.Charge (REQUEST_BLOCK_SIZE) && fast.Charge (7));
	assert (!fast.Charge (REQUEST_BLOCK_SIZE));
	assert (fast.Charge (REQUEST_BLOCK_SIZE - 7) && !fast.Charge (1));
}

void TestLayeredLimits ()
{
	const LayeredTransferLimits defaults;
	assert (!defaults.Limited ());
	assert (!defaults.torrentDownloadKiB && !defaults.torrentUploadKiB && !defaults.peerDownloadKiB
		&& !defaults.peerUploadKiB);
	const auto parsed = LayeredTransferLimits::Parse ("1", "2", "3", "4");
	assert (parsed && parsed->torrentDownloadKiB == 1 && parsed->torrentUploadKiB == 2 && parsed->peerDownloadKiB == 3
		&& parsed->peerUploadKiB == 4 && parsed->Limited ());
	const auto zero = LayeredTransferLimits::Parse ("0", "0", "0", "0");
	assert (zero && !zero->Limited ());
	const auto maxed = LayeredTransferLimits::Parse ("1048576", "1048576", "1048576", "1048576");
	assert (maxed && maxed->torrentDownloadKiB == LayeredTransferLimits::MaxKiB
		&& maxed->peerUploadKiB == LayeredTransferLimits::MaxKiB);
	for (const auto & bad : { std::array<std::string_view, 4> { "", "0", "0", "0" },
			 std::array<std::string_view, 4> { "0", "-1", "0", "0" },
			 std::array<std::string_view, 4> { "0", "0", "10x", "0" },
			 std::array<std::string_view, 4> { "0", "0", "0", "1048577" },
			 std::array<std::string_view, 4> { "00000000000", "0", "0", "0" } })
		assert (!LayeredTransferLimits::Parse (bad[0], bad[1], bad[2], bad[3]));
}

void TestLayeredBudgets ()
{
	LayeredTransferBudget unlimited;
	assert (!unlimited.Limited () && unlimited.Ready ());
	assert (unlimited.Charge (REQUEST_BLOCK_SIZE) && unlimited.Charge (REQUEST_BLOCK_SIZE));
	assert (!unlimited.Charge (0) && !unlimited.Charge (REQUEST_BLOCK_SIZE + 1));
	assert (!unlimited.Charge (std::numeric_limits<size_t>::max ()));

	LayeredTransferBudget slow (1);
	slow.Refill (100);
	assert (slow.Ready () && slow.Charge (REQUEST_BLOCK_SIZE) && !slow.Ready ());
	assert (!slow.Charge (1));
	slow.Refill (99);
	assert (!slow.Charge (1));
	for (uint64_t t = 101; t < 1100; ++t) slow.Refill (t);
	assert (!slow.Charge (1024));
	slow.Refill (1100);
	assert (slow.Charge (1024));
	slow.Refill (17099);
	assert (!slow.Ready ());
	slow.Refill (17100);
	assert (slow.Ready () && slow.Charge (REQUEST_BLOCK_SIZE));
	slow.Refill (std::numeric_limits<uint64_t>::max ());
	assert (slow.Charge (REQUEST_BLOCK_SIZE) && !slow.Charge (1));

	// Rate edits refill under the old rate then cap retained credit.
	LayeredTransferBudget edited (1);
	edited.Refill (0);
	assert (edited.Charge (REQUEST_BLOCK_SIZE));
	edited.SetLimit (2, 1000);
	assert (!edited.Charge (1025) && edited.Charge (1024));
	edited.SetLimit (2, 1000);
	assert (!edited.Charge (1));
	edited.SetLimit (0, 1000);
	assert (edited.Ready () && edited.Charge (REQUEST_BLOCK_SIZE));
	edited.SetLimit (16, 2000);
	assert (!edited.Ready ());
	edited.Refill (3000);
	assert (edited.Ready ());

	// A shrink retains bounded prior credit and never mints new credit.
	LayeredTransferBudget shrink (64);
	shrink.Refill (0);
	assert (shrink.Charge (REQUEST_BLOCK_SIZE));
	shrink.SetLimit (32, 100);
	assert (shrink.Ready () && shrink.Charge (REQUEST_BLOCK_SIZE));
	assert (shrink.Ready () && shrink.Charge (REQUEST_BLOCK_SIZE) && !shrink.Ready ());
	LayeredTransferBudget drained (64);
	drained.Refill (0);
	for (int i = 0; i < 4; ++i) assert (drained.Charge (REQUEST_BLOCK_SIZE));
	assert (!drained.Ready ());
	drained.SetLimit (16, 100);
	assert (!drained.Ready () && !drained.Charge (REQUEST_BLOCK_SIZE));

	// Configuration bounds and saturation exercise max-rate overflow paths.
	LayeredTransferBudget saturated (LayeredTransferLimits::MaxKiB);
	saturated.Refill (0);
	saturated.Refill (std::numeric_limits<uint64_t>::max ());
	assert (saturated.Ready () && saturated.Charge (REQUEST_BLOCK_SIZE));
	for (int i = 0; i < 16; ++i) assert (saturated.Charge (REQUEST_BLOCK_SIZE));
	assert (saturated.Charge (7));
}

void TestLayeredBudgetChain ()
{
	constexpr size_t block = REQUEST_BLOCK_SIZE;
	constexpr uint64_t epoch = 1000;
	{
		// Stage session -> torrent -> peer; a lower-layer refusal debits
		// nothing at any layer.
		TransferBudget session (32);
		LayeredTransferBudget torrent (32), exhaustedPeer (16), peerB (16), peerC (16), freshPeer (16);
		assert (exhaustedPeer.Charge (block));
		assert (!TryChargeTorrentBudgets (epoch, block, session, torrent, exhaustedPeer));
		assert (TryChargeTorrentBudgets (epoch, block, session, torrent, peerB));
		assert (TryChargeTorrentBudgets (epoch, block, session, torrent, peerC));
		assert (!TryChargeTorrentBudgets (epoch, block, session, torrent, freshPeer));
		assert (freshPeer.Ready () && freshPeer.Charge (block));
	}
	{
		// A short final block debits its actual length, not a full block.
		TransferBudget session (1);
		LayeredTransferBudget torrent (1), peer (1);
		constexpr size_t shortLength = 8192;
		assert (TryChargeTorrentBudgets (epoch, shortLength, session, torrent, peer));
		assert (!session.Ready () && !torrent.Ready () && !peer.Ready ());
		assert (TryChargeTorrentBudgets (epoch, shortLength, session, torrent, peer));
		assert (!TryChargeTorrentBudgets (epoch, 1, session, torrent, peer));
	}
	{
		// Invalid lengths fail closed before any debit.
		TransferBudget session (16);
		LayeredTransferBudget torrent (16), peer (16);
		assert (!TryChargeTorrentBudgets (epoch, 0, session, torrent, peer));
		assert (!TryChargeTorrentBudgets (epoch, block + 1, session, torrent, peer));
		assert (!TryChargeTorrentBudgets (epoch, std::numeric_limits<size_t>::max (), session, torrent, peer));
		assert (TryChargeTorrentBudgets (epoch, block, session, torrent, peer));
	}
	{
		// Cancellation retains admission credit until the clock refills it.
		TransferBudget session (1);
		LayeredTransferBudget torrent (1), peer (1);
		assert (TryChargeTorrentBudgets (1000, block, session, torrent, peer));
		assert (!TryChargeTorrentBudgets (1000, 1, session, torrent, peer));
		assert (!TryChargeTorrentBudgets (1200, block, session, torrent, peer));
		assert (TryChargeTorrentBudgets (17000, block, session, torrent, peer));
	}
	{
		// Two torrents and two peers isolate spending at each lower layer.
		TransferBudget session (32);
		LayeredTransferBudget torrentA (16), torrentB (16), peerA (16), peerB (16);
		assert (TryChargeTorrentBudgets (epoch, block, session, torrentA, peerA));
		assert (!TryChargeTorrentBudgets (epoch, block, session, torrentA, peerA));
		assert (TryChargeTorrentBudgets (epoch, block, session, torrentB, peerB));
		assert (!TryChargeTorrentBudgets (epoch, block, session, torrentA, peerA));
		TransferBudget shared (32);
		LayeredTransferBudget sharedTorrent (32), firstPeer (16), secondPeer (16);
		assert (TryChargeTorrentBudgets (epoch, block, shared, sharedTorrent, firstPeer));
		assert (TryChargeTorrentBudgets (epoch, block, shared, sharedTorrent, secondPeer));
		assert (!TryChargeTorrentBudgets (epoch, block, shared, sharedTorrent, firstPeer));
	}
	{
		// Web sources debit session and torrent only; there is no peer
		// layer and a torrent refusal leaves session credit intact.
		TransferBudget session (32);
		LayeredTransferBudget torrent (16), otherTorrent (16);
		assert (TryChargeTorrentBudgets (epoch, block, session, torrent));
		assert (session.Ready () && !torrent.Ready ());
		assert (!TryChargeTorrentBudgets (epoch, block, session, torrent));
		assert (TryChargeTorrentBudgets (epoch, block, session, otherTorrent));
	}
	{
		// Monotonic regressions and clock jumps never mint or wrap credit.
		TransferBudget session (1);
		LayeredTransferBudget torrent (1), peer (1);
		assert (TryChargeTorrentBudgets (1000, block, session, torrent, peer));
		RefillTorrentBudgets (999, session, torrent, peer);
		assert (!TryChargeTorrentBudgets (1000, 1, session, torrent, peer));
		RefillTorrentBudgets (std::numeric_limits<uint64_t>::max (), session, torrent, peer);
		assert (TorrentBudgetsReady (session, torrent, peer));
		assert (TryChargeTorrentBudgets (std::numeric_limits<uint64_t>::max (), block, session, torrent, peer));
	}
}

void TestLayeredBudgetLifecycle ()
{
	auto torrent = Torrent::CreateV1 ("layered", { { "", 1 } }, MIN_PIECE_LENGTH, { HashBytes ("a", 1) });
	assert (torrent && torrent->IsValid ());
	LayeredTransferLimits limits;
	limits.torrentDownloadKiB = 16;
	limits.torrentUploadKiB = 16;
	limits.peerDownloadKiB = 16;
	limits.peerUploadKiB = 16;
	TorrentShapingTestAccess::ConfigureTorrent (*torrent, limits);
	auto & torrentDownload = TorrentShapingTestAccess::TorrentDownload (*torrent);
	assert (torrentDownload.Limited () && torrentDownload.Ready ());
	assert (torrentDownload.Charge (REQUEST_BLOCK_SIZE) && !torrentDownload.Ready ());
	torrent->SetStopped (true);
	assert (torrentDownload.Limited () && torrentDownload.Ready ());
	assert (torrentDownload.Charge (REQUEST_BLOCK_SIZE) && !torrentDownload.Ready ());

	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	TorrentShapingTestAccess::ConfigurePeer (*peer, limits);
	auto & peerDownload = TorrentShapingTestAccess::PeerDownload (*peer);
	assert (peerDownload.Limited () && peerDownload.Ready ());
	assert (peerDownload.Charge (REQUEST_BLOCK_SIZE) && !peerDownload.Ready ());
	TorrentShapingTestAccess::ResetPeer (*peer);
	assert (peerDownload.Limited () && peerDownload.Ready ());
	assert (!torrentDownload.Ready ()); // Peer reset does not refill a torrent.
	TorrentShapingTestAccess::ResetTorrent (*torrent);
	assert (torrentDownload.Ready () && torrentDownload.Limited ());
}

void TestSessionTurns ()
{
	TransferOrder order;
	Torrent::InfoHash a { }, b { };
	b[0] = 1;
	using Row = TransferOrder::Candidate;
	std::array rows { Row { a, 0, 0, true }, Row { a, 1, 50, true }, Row { b, 0, 0, true } };
	assert (order.Next (rows) == 0);
	rows[0].lastTurn = 2;
	assert (order.Next (rows) == 2);
	assert (order.Next (rows) == 1);
	rows[2].eligible = false;
	rows[0].lastTurn = 0;
	assert (order.Next (rows, true) == 1);
	assert (order.Next (rows) == 0);

	// A full handler table and a single block of credit per
	// interval cannot permanently defer a web-only swarm.
	TransferOrder downloads;
	std::vector<Row> saturated (MAX_TOTAL_PEERS, Row { a, 0, 0, true });
	Row web { b, 0, 0, true };
	TransferBudget budget (16);
	for (uint64_t interval = 0; interval < 8; ++interval)
	{
		budget.Refill (interval * 1000);
		assert (budget.Ready ());
		const auto chosen = downloads.Next (saturated, false, &web);
		assert (chosen && *chosen <= saturated.size ());
		assert ((*chosen == saturated.size ()) == (interval % 2 == 1));
		assert (budget.Charge (REQUEST_BLOCK_SIZE) && !budget.Ready ());
	}
	assert (downloads.Next ({ }, false, &web) == 0);
	assert (!downloads.Next ({ }, true, &web));
	web.eligible = false;
	assert (!downloads.Next ({ }, false, &web));

	TransferOrder slots;
	uint64_t turn = 2;
	rows[2].eligible = true;
	assert (slots.SelectSlots (rows, 2, 0, turn) == 2);
	assert (rows[0].granted && !rows[1].granted && rows[2].granted);
	for (auto & row : rows) row.eligible = true;
	assert (slots.SelectSlots (rows, 2, 29999, turn) == 2 && turn == 4);
	for (auto & row : rows) row.eligible = true;
	assert (slots.SelectSlots (rows, 2, 30000, turn) == 2);
	assert (!rows[0].granted && rows[1].granted && rows[2].granted);
	// A departed uploader cannot keep a grant or block a replacement.
	rows[0].eligible = true;
	assert (slots.SelectSlots (rows, 1, 30001, turn) == 1);
	assert (rows[0].granted && !rows[1].granted && !rows[2].granted);
	std::vector<Row> oversized (MAX_TOTAL_PEERS + 1, rows[0]);
	assert (!slots.SelectSlots (oversized, 1, 30002, turn));
	for (const auto & row : oversized) assert (!row.granted);

	// Each swarm gets an optimistic round even with one global slot.
	TransferOrder alternating;
	std::array competitors { Row { a, 1, 0, true }, Row { a, 0, 50, true }, Row { b, 1, 0, true },
		Row { b, 0, 50, true } };
	uint64_t now = 0;
	for (const size_t expected : { 1u, 3u, 1u, 3u, 0u, 2u })
	{
		for (auto & row : competitors) row.eligible = true;
		assert (alternating.SelectSlots (competitors, 1, now, turn) == 1);
		assert (competitors[expected].granted);
		now += 30000;
	}
}

void TestUploadSlotPolicy ()
{
	std::vector<UploadSlotPolicy::Peer> peers;
	for (uint32_t index = 1; index <= 16; ++index) peers.push_back (MakePeer (index));
	UploadSlotPolicy policy;
	assert (policy.Update ({ }, 0).empty ());
	auto slots = policy.Update (peers, 100);
	assert (slots.size () == UploadSlotPolicy::MaxSlots);
	for (uint32_t index = 1; index <= 8; ++index) assert (policy.Selected (MakePeer (index)));
	assert (!policy.Selected (MakePeer (9)));
	std::reverse (peers.begin (), peers.end ()); // Registry iteration order is irrelevant.
	policy.Update (peers, 129);
	assert (policy.Selected (MakePeer (1)) && !policy.Selected (MakePeer (9)));
	policy.Update (peers, 130);
	for (uint32_t index = 9; index <= 16; ++index) assert (policy.Selected (MakePeer (index)));
	assert (!policy.Selected (MakePeer (1)));
	policy.Update (peers, 160);
	assert (policy.Selected (MakePeer (1)) && !policy.Selected (MakePeer (9)));

	// Interest loss/removal frees a slot immediately without restarting
	// every incumbent. New peers cannot reroll the cohort before expiry.
	std::erase (peers, MakePeer (1));
	std::erase (peers, MakePeer (2));
	policy.Update (peers, 161);
	assert (!policy.Selected (MakePeer (1)) && !policy.Selected (MakePeer (2)));
	for (uint32_t index = 3; index <= 10; ++index) assert (policy.Selected (MakePeer (index)));
	peers.push_back (MakePeer (17));
	policy.Update (peers, 162);
	assert (!policy.Selected (MakePeer (17)) && policy.Selected (MakePeer (3)));
	assert (policy.Update (peers, 189).size () == UploadSlotPolicy::MaxSlots);
	assert (policy.Selected (MakePeer (3)));
	policy.Update (peers, 190);
	assert (policy.Selected (MakePeer (17)));

	// A backward clock sample rebases the next rotation, never underflows.
	policy.Reset ();
	policy.Update (peers, 100);
	auto sample = policy.Update (peers, 80);
	std::vector<UploadSlotPolicy::Peer> cohort (sample.begin (), sample.end ());
	auto same = policy.Update (peers, 109);
	assert (std::equal (cohort.begin (), cohort.end (), same.begin (), same.end ()));
	policy.Update (peers, 110);
	assert (!policy.Selected (cohort.back ()));

	// Java's default effective peer ceiling is 24 while explicit configured
	// limits may still reach the native hard cap of 40; upload-slot
	// capacity follows that hard cap.
	static_assert (DEFAULT_MAX_PEERS_PER_TORRENT == 24 && MAX_PEERS_PER_TORRENT == 40);
	static_assert (Torrent::PeerLimitFor (81, 0, DEFAULT_MAX_PEERS_PER_TORRENT) == 24);
	static_assert (Torrent::PeerLimitFor (81, 0, MAX_PEERS_PER_TORRENT) == 40);
	assert (MAX_PEERS_PER_TORRENT >= DEFAULT_MAX_PEERS_PER_TORRENT);

	// Authenticated identity deduplication does not create extra slots.
	std::vector<UploadSlotPolicy::Peer> duplicates (MAX_PEERS_PER_TORRENT, MakePeer (7));
	assert (policy.Update (duplicates, 200).size () == 1);
	assert (policy.Selected (MakePeer (7)));
	duplicates.push_back (MakePeer (8));
	assert (policy.Update (duplicates, 201).empty ()); // Oversized input fails closed.
	assert (!policy.Selected (MakePeer (7)));
	assert (policy.Update ({ }, 202).empty ());

	// Stable full capacity eventually serves every eligible identity.
	peers.clear ();
	for (uint32_t index = 1; index <= MAX_PEERS_PER_TORRENT; ++index) peers.push_back (MakePeer (index));
	std::set<UploadSlotPolicy::Peer> seen;
	for (uint64_t round = 0; round < MAX_PEERS_PER_TORRENT / UploadSlotPolicy::MaxSlots; ++round)
	{
		auto selected = policy.Update (peers, round * UploadSlotPolicy::RotationSeconds);
		assert (selected.size () == UploadSlotPolicy::MaxSlots);
		seen.insert (selected.begin (), selected.end ());
	}
	assert (seen.size () == MAX_PEERS_PER_TORRENT);
	policy.Reset ();
	assert (policy.Update (peers, 1).front () == MakePeer (1));

	// Choke revocation acknowledges each still-pending Fast request once.
	// Previously canceled jobs retain quota but owe no second rejection.
	UploadLoadLedger ledger;
	const RequestedBlock first { 1, 0, 1 }, second { 2, 0, 1 };
	assert (ledger.Acquire (first, 1, 1) && ledger.Acquire (second, 1, 1));
	assert (ledger.Cancel (first));
	const auto revoked = ledger.CancelForChoke ();
	assert (revoked == std::vector<RequestedBlock> ({ second }));
	assert (ledger.Size () == 2 && ledger.CancelForChoke ().empty ());
	assert (!ledger.Cancel (second));
	assert (ledger.Acquire ({ 3, 0, 1 }, 1, 1)); // A later unchoke can admit work.
}
} // namespace

int main ()
{
	TestPieceCredit ();
	TestUploadLoadQuota ();
	TestUploadScratchPublication ();
	TestVerifiedWrite ();
	TestPendingPayload ();
	TestFileLayout ();
	TestUploadSlotPolicy ();
	TestSessionBudgets ();
	TestLayeredLimits ();
	TestLayeredBudgets ();
	TestLayeredBudgetChain ();
	TestLayeredBudgetLifecycle ();
	TestSessionTurns ();
	// --- request expiry boundaries
	// -----------------------------------------
	// requestedAt is monotonic seconds; the boundary is inclusive.
	constexpr uint64_t requestedAt = 1000;
	assert (!ShouldExpireOutgoingRequest (0, requestedAt + 1000, PEER_REQUEST_TIMEOUT)); // unknown send time
	assert (!ShouldExpireOutgoingRequest (requestedAt, requestedAt, 0)); // no deadline configured
	assert (!ShouldExpireOutgoingRequest (requestedAt, requestedAt + PEER_REQUEST_TIMEOUT - 1, PEER_REQUEST_TIMEOUT));
	assert (ShouldExpireOutgoingRequest (requestedAt, requestedAt + PEER_REQUEST_TIMEOUT, PEER_REQUEST_TIMEOUT));
	assert (ShouldExpireOutgoingRequest (requestedAt, requestedAt + PEER_REQUEST_TIMEOUT + 1, PEER_REQUEST_TIMEOUT));
	// A clock that appears to move backwards must never expire a fresh
	// request.
	assert (!ShouldExpireOutgoingRequest (requestedAt, requestedAt - 1, PEER_REQUEST_TIMEOUT));
	// The per-request deadline has to fire before the blanket keep-alive
	// release, otherwise the stalled-block case is never reached.
	assert (PEER_REQUEST_TIMEOUT < PEER_KEEP_SEND_INTERVAL);
	assert (PEER_REQUEST_TIMEOUT > 0);

	// --- Java peer inactivity thresholds
	// ---------------------------------------------
	// PeerCoordinator.MAX_SEED_INACTIVE (4 min) applies only to a remote
	// seed we are not interested in; everything else uses MAX_INACTIVE
	// (8 min). Both directions must remain active and the boundary is strict.
	assert (PeerInactiveTimeout (true, false) == 240);
	assert (PeerInactiveTimeout (true, true) == 480);
	assert (PeerInactiveTimeout (false, false) == 480);
	assert (PeerInactiveTimeout (false, true) == 480);
	assert (!IsPeerInactive (1000, 1000, 1000, 240));
	assert (!IsPeerInactive (1240, 1000, 1240, 240));
	assert (!IsPeerInactive (1240, 1240, 1000, 240));
	assert (IsPeerInactive (1241, 1000, 1241, 240));
	assert (IsPeerInactive (1241, 1241, 1000, 240));
	// A zero timeout disables expiry and a clock regression never expires.
	assert (!IsPeerInactive (100000, 1, 1, 0));
	assert (!IsPeerInactive (1000, 2000, 2000, 240));
	assert (!IsPeerInactive (1000, 760, 1000, 240));
	assert (IsPeerInactive (1000, 759, 1000, 240));

	// --- decaying peer rate
	// -------------------------------------------------
	assert (PEER_RATE_DECAY_TIME == 10000);
	assert (DecayPeerRateByElapsed (0, 0) == 0);
	assert (DecayPeerRateByElapsed (0, 5000) == 0);
	assert (DecayPeerRateByElapsed (1000, 0) == 1000);
	assert (DecayPeerRateByElapsed (1000, 2500) == 750);
	assert (DecayPeerRateByElapsed (1000, 5000) == 500);
	assert (DecayPeerRateByElapsed (1000, PEER_RATE_DECAY_TIME - 1) == 0);
	assert (DecayPeerRateByElapsed (1000, PEER_RATE_DECAY_TIME) == 0);
	assert (DecayPeerRateByElapsed (1000, 2 * PEER_RATE_DECAY_TIME) == 0);
	// Unknown timestamps have no sample; a clock regression must not wrap
	// or inflate the last reported rate.
	assert (DecayPeerRateAt (1000, 0, 1000) == 0);
	assert (DecayPeerRateAt (1000, 5000, 5000) == 1000);
	assert (DecayPeerRateAt (1000, 5000, 10000) == 500);
	assert (DecayPeerRateAt (1000, 5000, 4000) == 1000);
	// A block adds its actual byte contribution to the already-decayed
	// rate. A 1000-byte block over a 10-second window contributes 100 B/s.
	assert (AddPeerRateSample (0, 0, 5000, 1000) == 100);
	assert (AddPeerRateSample (1000, 1000, 5000, 8192) == 1419);
	assert (AddPeerRateSample (1000, 5000, 5000, 0) == 1000);
	assert (AddPeerRateSample (1000, 5000, 4000, 0) == 1000);
	// Split multiplication keeps large rates representable without
	// overflowing uint64_t.
	const auto huge = DecayPeerRateByElapsed (std::numeric_limits<uint64_t>::max (), PEER_RATE_DECAY_TIME / 2);
	assert (huge > 0 && huge <= std::numeric_limits<uint64_t>::max () / 2);
	// Very large byte counts also avoid overflowing the sample product.
	const auto largeBlock = AddPeerRateSample (0, 0, 1000, std::numeric_limits<size_t>::max () / 2000);
	assert (largeBlock > 0);
	// Compare durations, not the numeric milliseconds and seconds.
	assert (std::chrono::milliseconds (PEER_RATE_DECAY_TIME) == std::chrono::seconds (10));

	// --- verified-completion rule
	// ------------------------------------------
	assert (IsPieceProgressComplete (true, true, false));
	assert (!IsPieceProgressComplete (true, false, false)); // downloaded, not hashed
	assert (!IsPieceProgressComplete (true, true, true)); // write still in flight
	assert (!IsPieceProgressComplete (false, true, false));
	assert (!IsPieceProgressComplete (false, false, false));

	// --- actual-length block accounting
	// ------------------------------------ A single 8192-byte file becomes
	// one 8192-byte piece, whose only block is shorter than the nominal
	// block size. That wire length is what a peer and the torrent must be
	// charged.
	std::string smallPayload (8192, 'x');
	auto single = Torrent::CreateV1 ("single", { { "", smallPayload.size () } }, MIN_PIECE_LENGTH,
		{ HashBytes (smallPayload.data (), smallPayload.size ()) });
	assert (single && single->GetNumPieces () == 1);

	Piece & lastPiece = single->GetPiece (0);
	lastPiece.MarkCorrupt (); // reset to a never-downloaded block map
	auto [finalOffset, finalLength] = lastPiece.GetNextBlockToRequest ();
	assert (finalOffset == 0 && finalLength == smallPayload.size ());
	assert (finalLength < REQUEST_BLOCK_SIZE);
	assert (BlockTransferBytes (finalLength) == smallPayload.size ());
	assert (BlockTransferBytes (finalLength) != REQUEST_BLOCK_SIZE);
	// A full block is still accounted as itself.
	assert (BlockTransferBytes (REQUEST_BLOCK_SIZE) == REQUEST_BLOCK_SIZE);

	// --- epoch-stale release is a no-op
	// ------------------------------------ A recheck/invalidation bumps
	// the piece epoch. An expiry that carries the old epoch must not free
	// a block that the new epoch requested.
	const auto staleEpoch = lastPiece.GetBlockEpoch ();
	lastPiece.MarkCorrupt ();
	auto [againOffset, againLength] = lastPiece.GetNextBlockToRequest ();
	assert (againOffset == 0 && againLength == smallPayload.size ());
	assert (lastPiece.GetBlockEpoch () != staleEpoch);
	lastPiece.ReleaseBlock (againOffset, staleEpoch);
	auto [heldOffset, heldLength] = lastPiece.GetNextBlockToRequest ();
	assert (heldOffset == 0 && heldLength == 0); // still Requested under the current epoch
	// The current epoch does release it, so recovery is possible.
	lastPiece.ReleaseBlock (againOffset, lastPiece.GetBlockEpoch ());
	auto [releasedOffset, releasedLength] = lastPiece.GetNextBlockToRequest ();
	assert (releasedOffset == 0 && releasedLength == smallPayload.size ());
	assert (lastPiece.BlockReceived (
		reinterpret_cast<const uint8_t *> (smallPayload.data ()), releasedLength, releasedOffset));
	assert (lastPiece.VerifyHash ());

	// --- per-file progress with empty, shared and saving pieces
	// ------------ a[8192] + empty[0] + b[16384] + c[8192] over two
	// 16384-byte pieces, so every file boundary case (empty file, piece
	// shared by two files) appears.
	std::string payload;
	payload.reserve (32768);
	payload.append (8192, 'a');
	payload.append (16384, 'b');
	payload.append (8192, 'c');
	auto torrent = Torrent::CreateV1 ("scheduler", { { "a", 8192 }, { "empty", 0 }, { "b", 16384 }, { "c", 8192 } },
		MIN_PIECE_LENGTH,
		{ HashBytes (payload.data (), MIN_PIECE_LENGTH),
			HashBytes (payload.data () + MIN_PIECE_LENGTH, MIN_PIECE_LENGTH) });
	assert (torrent && torrent->GetNumPieces () == 2 && torrent->GetFiles ().size () == 4);

	// Freshly created pieces are incomplete and never verified, so no file
	// may claim progress yet (this is the 100%-while-withheld regression).
	assert (!torrent->GetPiece (0).IsComplete () && !torrent->GetPiece (0).IsVerified ());
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 0, 0, 0, 0 }));
	assert (!torrent->IsFileComplete (0) && !torrent->IsFileComplete (2));
	// A zero-length file needs no piece and is complete by definition.
	assert (torrent->IsFileComplete (1) && torrent->GetFilesCompleted ()[1] == 0);

	Piece & first = torrent->GetPiece (0);
	first.MarkCorrupt ();
	auto [firstOffset, firstLength] = first.GetNextBlockToRequest ();
	assert (firstOffset == 0 && firstLength == MIN_PIECE_LENGTH);
	assert (first.BlockReceived (reinterpret_cast<const uint8_t *> (payload.data ()), firstLength, firstOffset));
	// Present but unhashed: still no progress.
	assert (first.IsComplete () && !first.IsVerified ());
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 0, 0, 0, 0 }));
	assert (first.VerifyHash ());
	// Piece 0 holds all of a and the first half of b; the empty file is 0
	// and c has not started.
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 8192, 0 }));
	assert (torrent->IsFileComplete (0)); // fully covered by a verified piece
	assert (torrent->IsFileComplete (1)); // zero-length file needs no piece
	assert (!torrent->IsFileComplete (2) && !torrent->IsFileComplete (3));

	Piece & second = torrent->GetPiece (1);
	second.MarkCorrupt ();
	auto [secondOffset, secondLength] = second.GetNextBlockToRequest ();
	assert (secondOffset == 0 && secondLength == MIN_PIECE_LENGTH);
	assert (second.BlockReceived (
		reinterpret_cast<const uint8_t *> (payload.data () + MIN_PIECE_LENGTH), secondLength, secondOffset));
	// Complete but unverified again changes nothing.
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 8192, 0 }));
	assert (second.VerifyHash ());
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 16384, 8192 }));
	assert (torrent->IsFileComplete (2) && torrent->IsFileComplete (3));
	assert (torrent->AreAllPiecesVerified ());

	// A write still in flight withholds the same progress again.
	second.SetIsSaving (true);
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 8192, 0 }));
	assert (!torrent->IsFileComplete (2));
	second.SetIsSaving (false);
	assert (torrent->GetFilesCompleted () == std::vector<size_t> ({ 8192, 0, 16384, 8192 }));

	// --- bounded best-effort corrupt-peer counters
	// -------------------------
	assert (Torrent::PEER_PENALTY_THRESHOLD == 3);
	assert (Torrent::MAX_PENALIZED_PEERS == 64);
	const auto bad = MakePeer (1);
	assert (torrent->GetPeerPieceFailures (bad) == 0 && !torrent->IsPeerPenalized (bad));
	assert (torrent->ChargePieceFailure (bad) == 1 && !torrent->IsPeerPenalized (bad));
	assert (torrent->ChargePieceFailure (bad) == 2 && !torrent->IsPeerPenalized (bad));
	assert (torrent->ChargePieceFailure (bad) == 3 && torrent->IsPeerPenalized (bad));
	// A penalized peer keeps counting; only the disconnect threshold is
	// new.
	assert (torrent->ChargePieceFailure (bad) == 4 && torrent->IsPeerPenalized (bad));
	const auto other = MakePeer (2);
	assert (torrent->ChargePieceFailure (other) == 1 && !torrent->IsPeerPenalized (other));
	assert (torrent->GetNumPieceFailurePeers () == 2);

	uint32_t nextPeerId = 100;
	while (torrent->GetNumPieceFailurePeers () < Torrent::MAX_PENALIZED_PEERS)
		assert (torrent->ChargePieceFailure (MakePeer (nextPeerId++)) == 1);
	assert (torrent->GetNumPieceFailurePeers () == Torrent::MAX_PENALIZED_PEERS);
	// The table is bounded and never evicts: a new peer is simply not
	// tracked.
	assert (torrent->ChargePieceFailure (MakePeer (nextPeerId++)) == 0);
	assert (torrent->GetNumPieceFailurePeers () == Torrent::MAX_PENALIZED_PEERS);
	assert (!torrent->IsPeerPenalized (MakePeer (nextPeerId)));
	// Already tracked peers still accumulate at capacity.
	assert (torrent->ChargePieceFailure (bad) == 5);

	return 0;
}

#else

int main ()
{
	return 0;
}

#endif

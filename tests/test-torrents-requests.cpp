/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Observe real peer request-retirement frames without a live stream.
 * The private write-boundary observer copies submitted bytes; request
 * leases and piece epochs use the production connection methods.
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <algorithm>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "Torrents.h"
#include "TorrentsTunnel.h"

#ifndef NO_TORRENTS
namespace i2p::torrents
{
struct PeerRequestLedgerTestAccess
{
	static void Prepare (PeerConnection & peer, bool fast, std::function<void (std::span<const uint8_t>)> observer)
	{
		peer.m_IsEstablished = true;
		peer.m_IsFast = fast;
		peer.m_IsChoked = true; // isolate retirement from automatic refilling
		peer.m_RemoteBitfield.resize (peer.m_Torrent->GetNumPieces ());
		peer.m_RemoteBitfield.set ();
		peer.m_WriteObserverForTesting = std::move (observer);
	}
	static void Have (PeerConnection & peer, uint32_t index) { peer.SendHaveMsg (index); }
	static void RemoteHave (PeerConnection & peer, uint32_t index)
	{
		uint8_t buf[4] = { static_cast<uint8_t> (index >> 24), static_cast<uint8_t> (index >> 16),
			static_cast<uint8_t> (index >> 8), static_cast<uint8_t> (index) };
		peer.HandleHaveMsg (buf, sizeof (buf));
	}
	static void Deliver (PeerConnection & peer, uint32_t index, uint32_t offset, const std::vector<uint8_t> & body)
	{
		std::vector<uint8_t> frame (8);
		htobe32buf (frame.data (), index);
		htobe32buf (frame.data () + 4, offset);
		frame.insert (frame.end (), body.begin (), body.end ());
		peer.HandlePieceMsg (frame.data (), frame.size ());
	}
	static void Metadata (PeerConnection & peer, size_t index, TransferBudget & budget)
	{
		peer.m_RemoteMsgIDUtMetadata = 5;
		peer.ReplyMetadata (index, budget);
	}
	static uint64_t MetadataBytes (const Torrent & torrent) { return torrent.m_MetadataUploaded; }
	static uint64_t MetadataRejects (const Torrent & torrent) { return torrent.m_MetadataRejected; }
	static void Sequential (Torrent & torrent) { torrent.m_InOrder = true; }
	static void Register (const std::shared_ptr<PeerConnection> & peer, uint8_t id, bool onlyFirst = false)
	{
		i2p::data::IdentHash identity;
		identity.Fill (id);
		assert (peer->m_Torrent->m_Connections.emplace (identity, peer).second);
		peer->m_IsInterested = true;
		peer->m_MaxNumRequests = 1;
		if (onlyFirst) peer->m_RemoteBitfield.resize (1);
	}
	static uint32_t RequestedPiece (const PeerConnection & peer)
	{
		assert (!peer.m_OutgoingRequests.empty ());
		return peer.m_OutgoingRequests.front ().index;
	}
	static void Queue (PeerConnection & peer, uint32_t index, uint32_t offset, uint32_t length, uint64_t now)
	{
		assert (std::in_range<int> (index) && index < peer.m_Torrent->GetNumPieces ());
		peer.m_OutgoingRequests.push_back (
			{ index, offset, length, peer.m_Torrent->GetPiece (static_cast<int> (index)).GetBlockEpoch (), now });
		++peer.m_NumRequests;
	}
	static bool Expire (PeerConnection & peer, uint64_t now) { return peer.ReleaseExpiredOutgoingRequests (now); }
	static size_t Count (const PeerConnection & peer) { return peer.m_NumRequests; }
	static bool Cancelled (const PeerConnection & peer)
	{
		return peer.m_OutgoingRequests.size () == 1 && peer.m_OutgoingRequests.front ().cancelled;
	}
	static bool TimedOut (const PeerConnection & peer) { return peer.m_RequestRetirementTimedOut; }
	static void Release (PeerConnection & peer, bool notify) { peer.ReleaseOutgoingRequests (notify); }
	static void Choke (PeerConnection & peer) { peer.HandleChokeMsg (); }
	static bool Refill (PeerConnection & peer)
	{
		peer.m_IsChoked = false;
		const bool requested = peer.RequestNextBlocks ();
		peer.m_IsChoked = true;
		return requested;
	}
	inline static unsigned admissionsBeforeFailure = 0;
	static void AdmissionCheckpoint ()
	{
		if (!admissionsBeforeFailure) throw std::bad_alloc ();
		--admissionsBeforeFailure;
	}
	static void FailAdmission (PeerConnection & peer, unsigned after)
	{
		admissionsBeforeFailure = after;
		peer.m_BeforeRequestAdmissionForTesting = &AdmissionCheckpoint;
		try
		{
			Refill (peer);
		}
		catch (...)
		{
			peer.m_BeforeRequestAdmissionForTesting = nullptr;
			peer.m_IsChoked = true;
			throw;
		}
		peer.m_BeforeRequestAdmissionForTesting = nullptr;
	}
	inline static Piece * invalidateOnAdmission = nullptr;
	static void InvalidationCheckpoint ()
	{
		assert (invalidateOnAdmission);
		invalidateOnAdmission->ClearAllRequests ();
		assert (invalidateOnAdmission->AcquireBlockRequest ());
		throw std::bad_alloc ();
	}
	static void InvalidateDuringAdmission (PeerConnection & peer, Piece & piece)
	{
		invalidateOnAdmission = &piece;
		peer.m_BeforeRequestAdmissionForTesting = &InvalidationCheckpoint;
		try
		{
			Refill (peer);
		}
		catch (...)
		{
			peer.m_BeforeRequestAdmissionForTesting = nullptr;
			invalidateOnAdmission = nullptr;
			peer.m_IsChoked = true;
			throw;
		}
		peer.m_BeforeRequestAdmissionForTesting = nullptr;
		invalidateOnAdmission = nullptr;
	}
	static void Closing (PeerConnection & peer) { peer.m_UploadClosing.store (true); }
	static void Unestablished (PeerConnection & peer) { peer.m_IsEstablished = false; }
	static void Reject (PeerConnection & peer, uint32_t length, size_t wireLength = 12)
	{
		std::array<uint8_t, 13> payload { };
		htobe32buf (payload.data (), 0);
		htobe32buf (payload.data () + 4, 0);
		htobe32buf (payload.data () + 8, length);
		peer.HandleRejectRequestMsg (payload.data (), wireLength);
	}
	static void DeliverCancelled (PeerConnection & peer, size_t length = 7)
	{
		std::vector<uint8_t> payload (8 + length);
		peer.HandlePieceMsg (payload.data (), payload.size ());
	}
	static size_t Target (const PeerConnection & peer) { return peer.m_RequestPipeline.Target (); }
	static size_t PipelineMaximum (const PeerConnection & peer) { return peer.m_RequestPipeline.Maximum (); }
	static size_t MaxRequests (const PeerConnection & peer) { return peer.m_MaxNumRequests; }
	static void SetMaxRequests (PeerConnection & peer, size_t maximum) { peer.m_MaxNumRequests = maximum; }
	static void SetInterested (PeerConnection & peer, bool interested) { peer.m_IsInterested = interested; }
	static void SetChoked (PeerConnection & peer, bool choked) { peer.m_IsChoked = choked; }
	static void PrimePipeline (PeerConnection & peer, size_t target)
	{
		assert (target <= peer.m_MaxNumRequests);
		peer.m_RequestPipeline.SetMaximum (peer.m_MaxNumRequests);
		peer.m_RequestPipeline.Reset ();
		for (size_t i = 0; i < target; ++i) peer.m_RequestPipeline.OnRequestOpportunity (i + 1, 0, 0, false);
		assert (peer.m_RequestPipeline.Target () == target);
	}
	static void AdvancePipeline (PeerConnection & peer, uint64_t nowMilliseconds)
	{
		peer.AdvanceRequestPipeline (nowMilliseconds);
	}
	static void ParseExtended (PeerConnection & peer, const std::string & encoded)
	{
		peer.HandleExtendedMsg (reinterpret_cast<const uint8_t *> (encoded.data ()), encoded.size ());
	}
	static void Terminate (PeerConnection & peer) { peer.Terminate (); }
	static void ConfigureTorrentLayers (Torrent & torrent, const LayeredTransferLimits & limits)
	{
		torrent.ConfigureLayeredBudgets (limits);
	}
	static void ConfigurePeerLayers (PeerConnection & peer, const LayeredTransferLimits & limits)
	{
		peer.ConfigureLayeredBudgets (limits);
	}
	static void SetDownloadRate (PeerConnection & peer, uint64_t rate, uint64_t timestamp)
	{
		peer.m_DownloadRate = rate;
		peer.m_LastBlockDownloadTimestamp = timestamp;
	}
	static void SetDemand (PeerConnection & peer, bool waiting, bool admitted)
	{
		peer.m_DownloadDemand.waiting = waiting;
		peer.m_DownloadDemand.admitted = admitted;
	}
	static bool DemandWaiting (const PeerConnection & peer) { return peer.m_DownloadDemand.waiting; }
};
}

namespace
{
using namespace i2p::torrents;
constexpr uint64_t sentAt = 1000;
constexpr uint64_t deadline = sentAt + PEER_REQUEST_TIMEOUT;
constexpr uint32_t blockLength = 7;

struct Fixture
{
	std::shared_ptr<Torrent> torrent;
	std::vector<std::vector<uint8_t>> frames;
	std::shared_ptr<PeerConnection> peerOwner;
	PeerConnection & peer;

	explicit Fixture (bool fast, size_t bytes = blockLength)
		: torrent (CreateTorrent (bytes))
		, peerOwner (std::make_shared<PeerConnection> (nullptr, nullptr, torrent))
		, peer (*peerOwner)
	{
		torrent->SetStopped (false);
		torrent->GetPiece (0).MarkCorrupt ();
		PeerRequestLedgerTestAccess::Prepare (peer, fast, [this] (std::span<const uint8_t> frameBytes)
			{ frames.emplace_back (frameBytes.begin (), frameBytes.end ()); });
		const auto [offset, length] = torrent->GetPiece (0).GetNextBlockToRequest ();
		assert (offset == 0 && length == std::min<size_t> (bytes, REQUEST_BLOCK_SIZE));
		PeerRequestLedgerTestAccess::Queue (peer, 0, 0, static_cast<uint32_t> (length), sentAt);
	}
	Fixture (const Fixture &) = delete;
	Fixture & operator= (const Fixture &) = delete;
	Fixture (Fixture &&) = delete;
	Fixture & operator= (Fixture &&) = delete;

	static std::shared_ptr<Torrent> CreateTorrent (size_t length)
	{
		std::vector<uint8_t> bytes (length);
		std::vector<Torrent::InfoHash> hashes;
		for (size_t offset = 0; offset < length; offset += MIN_PIECE_LENGTH)
		{
			Torrent::InfoHash hash;
			assert (SHA1 (bytes.data () + offset, std::min<size_t> (length - offset, MIN_PIECE_LENGTH), hash.data ()));
			hashes.push_back (hash);
		}
		auto created = Torrent::CreateV1 ("requests", { { "", length } }, MIN_PIECE_LENGTH, hashes);
		assert (created && created->GetNumPieces () == hashes.size ());
		return created;
	}

	void CheckCancel () const
	{
		assert (frames.size () == 1);
		const auto & frame = frames.front ();
		assert (frame.size () == CANCEL_MSG_LENGTH && frame.size () == 17);
		assert (bufbe32toh (frame.data ()) == 13 && frame[4] == eMessageTypeCancel);
		assert (bufbe32toh (frame.data () + 5) == 0);
		assert (bufbe32toh (frame.data () + 9) == 0);
		assert (bufbe32toh (frame.data () + 13) == blockLength);
	}
};

using Access = PeerRequestLedgerTestAccess;

void TestMetadataBudget ()
{
	constexpr size_t count = 820;
	std::vector<Torrent::InfoHash> hashes (count);
	auto torrent = Torrent::CreateV1 ("metadata", { { "", count * MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH, hashes);
	assert (torrent && torrent->GetInfo ().size () > REQUEST_BLOCK_SIZE);
	const auto left = torrent->GetAnnounceProgress ().left;
	auto owner = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	auto & peer = *owner;
	std::vector<std::vector<uint8_t>> frames;
	auto observe = [&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); };
	Access::Prepare (peer, true, observe);
	TransferBudget shared (1);
	shared.Refill (1);
	Access::Metadata (peer, 0, shared);
	assert (Access::MetadataBytes (*torrent) == REQUEST_BLOCK_SIZE && !shared.Charge (1));
	assert (frames.size () == 1 && frames.back ()[5] == 5 && frames.back ().size () > REQUEST_BLOCK_SIZE);
	assert (
		std::equal (frames.back ().end () - REQUEST_BLOCK_SIZE, frames.back ().end (), torrent->GetInfo ().begin ()));
	Access::Metadata (peer, 1, shared);
	assert (Access::MetadataRejects (*torrent) == 1 && Access::MetadataBytes (*torrent) == REQUEST_BLOCK_SIZE);
	const std::string rejection (frames.back ().begin () + 6, frames.back ().end ());
	assert (rejection == "d8:msg_typei2e5:piecei1ee");
	shared.Refill (16001);
	Access::Metadata (peer, 1, shared);
	const auto tail = torrent->GetInfo ().size () - REQUEST_BLOCK_SIZE;
	assert (Access::MetadataBytes (*torrent) == torrent->GetInfo ().size ());
	assert (shared.Charge (REQUEST_BLOCK_SIZE - tail) && !shared.Charge (1));
	TransferBudget unlimited;
	Access::Metadata (peer, 0, unlimited);
	for (int i = 0; i < 30; ++i) Access::Metadata (peer, 0, unlimited);
	assert (Access::MetadataRejects (*torrent) == 4 && frames.size () == 7);
	assert (Access::MetadataBytes (*torrent) == torrent->GetInfo ().size () + REQUEST_BLOCK_SIZE);
	assert (torrent->GetUploaded () == 0 && torrent->GetAnnounceProgress ().left == left);

	auto privateTorrent = Torrent::CreateV1 ("private", { { "", MIN_PIECE_LENGTH } }, MIN_PIECE_LENGTH,
		{ hashes.front () }, { { "http://tracker.i2p/a" } }, true);
	assert (privateTorrent && privateTorrent->IsPrivate ());
	auto privatePeer = std::make_shared<PeerConnection> (nullptr, nullptr, privateTorrent);
	Access::Prepare (*privatePeer, true, observe);
	Access::Metadata (*privatePeer, 0, unlimited);
	torrent->SetStopped (true);
	auto paused = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*paused, true, observe);
	Access::Metadata (*paused, 0, unlimited);
	assert (frames.size () == 7 && Access::MetadataBytes (*privateTorrent) == 0);
}

std::shared_ptr<PeerConnection> Join (Fixture & fixture, uint8_t id, bool onlyFirst = false)
{
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, fixture.torrent);
	Access::Prepare (*peer, true, [] (std::span<const uint8_t>) { });
	Access::Register (peer, id, onlyFirst);
	return peer;
}

void TestEndGameWinner ()
{
	for (const bool fast : { false, true })
	{
		Fixture fixture (fast);
		Access::Register (fixture.peerOwner, 1);
		auto second = Join (fixture, 2);
		auto third = Join (fixture, 3);
		auto winner = Join (fixture, 4);
		auto spare = Join (fixture, 5);
		assert (Access::Refill (*second) && Access::Refill (*third) && Access::Refill (*winner));
		assert (!Access::Refill (*spare)); // Four live holders.
		Access::DeliverCancelled (*spare); // No matching wire request.
		assert (!fixture.torrent->GetDownloaded ());
		Access::Reject (*third, blockLength);
		assert (!fixture.torrent->GetPiece (0).AcquireBlockRequest ());
		assert (Access::Refill (*spare));

		// Ownerless fixtures cannot save the piece. The single accepted
		// block still updates counters and cancels all rival tuples.
		Access::DeliverCancelled (*winner);
		assert (winner->GetDownloaded () == blockLength && !Access::Count (*winner));
		assert (Access::Cancelled (*spare) && Access::Cancelled (*second));
		assert (Access::Cancelled (fixture.peer) == fast);
		fixture.CheckCancel ();
		Access::DeliverCancelled (fixture.peer);
		Access::DeliverCancelled (*second);
		Access::Reject (*spare, blockLength);
		assert (!Access::Count (fixture.peer) && !Access::Count (*second) && !Access::Count (*spare));
		assert (!fixture.peer.GetDownloaded () && fixture.torrent->GetDownloaded () == blockLength);
	}
}

void TestEndGameRetirement ()
{
	Fixture fixture (true);
	Access::Register (fixture.peerOwner, 1);
	auto second = Join (fixture, 2);
	bool failed = false;
	try
	{
		Access::FailAdmission (*second, 0);
	}
	catch (const std::bad_alloc &)
	{
		failed = true;
	}
	assert (failed && !Access::Count (*second));
	assert (!fixture.torrent->GetPiece (0).AcquireBlockRequest ());
	assert (Access::Refill (*second));
	auto & piece = fixture.torrent->GetPiece (0);
	assert (Access::Expire (fixture.peer, deadline));
	assert (!piece.AcquireBlockRequest ()); // Second holder survives.
	piece.ClearAllRequests ();
	const auto current = piece.AcquireBlockRequest ();
	assert (current);
	Access::DeliverCancelled (*second); // Active ledger, stale epoch.
	Access::Reject (fixture.peer, blockLength);
	assert (!fixture.torrent->GetDownloaded () && !piece.AcquireBlockRequest ());
	piece.ReleaseBlock (0, current->epoch);
	assert (piece.AcquireBlockRequest ());
}

void TestEndGameCancelFailure ()
{
	Fixture fixture (true);
	Access::Register (fixture.peerOwner, 1);
	auto winner = Join (fixture, 2);
	auto fault = Join (fixture, 3);
	Access::Prepare (*fault, true,
		[] (std::span<const uint8_t> frame)
		{
			if (frame.size () >= 5 && frame[4] == eMessageTypeCancel) throw std::bad_alloc ();
		});
	assert (Access::Refill (*fault) && Access::Refill (*winner));
	Access::DeliverCancelled (*winner);
	assert (Access::TimedOut (*fault) && Access::Cancelled (*fault));
	assert (Access::Cancelled (fixture.peer));
	fixture.CheckCancel ();
	assert (fixture.torrent->GetDownloaded () == blockLength);
}

void TestRarestWithinPriority ()
{
	auto torrent = Torrent::CreateV1 ("rarity", { { "a", MIN_PIECE_LENGTH }, { "b", 2 * MIN_PIECE_LENGTH } },
		MIN_PIECE_LENGTH, std::vector<Torrent::InfoHash> (3));
	assert (torrent && torrent->SetFilePriorities ({ 1, 2 }));
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*peer, false, [] (std::span<const uint8_t>) { });
	torrent->GetPiece (0).SetNumPeers (1);
	torrent->GetPiece (1).SetNumPeers (3);
	torrent->GetPiece (2).SetNumPeers (2);
	for (const auto index : { 2u, 1u, 0u })
	{
		const auto lease = torrent->SelectNextBlockToRequest (peer, true);
		assert (lease && lease->index == index);
	}
	assert (!torrent->SelectNextBlockToRequest (peer, true));
}

void TestPartialPieceSelection ()
{
	constexpr size_t size = 4 * REQUEST_BLOCK_SIZE;
	auto torrent = Torrent::CreateV1 (
		"partial", { { "a", size }, { "b", size } }, size, std::vector<Torrent::InfoHash> (2));
	assert (torrent && torrent->SetFilePriorities ({ 1, 1 }));
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*peer, false, [] (std::span<const uint8_t>) { });
	auto & fresh = torrent->GetPiece (0);
	auto & partial = torrent->GetPiece (1);
	fresh.SetNumPeers (2);
	partial.SetNumPeers (2);
	const auto first = partial.AcquireBlockRequest ();
	const auto second = partial.AcquireBlockRequest ();
	assert (first && second && partial.ShareBlockRequest (first->offset, first->length, first->epoch));
	const auto reserved = partial.GetRequestRank (false);
	assert (reserved && !reserved->partial && !partial.GetRequestRank (true));

	std::array<uint8_t, REQUEST_BLOCK_SIZE> bytes { };
	bool shared = false;
	assert (partial.BlockReceived (bytes.data (), bytes.size (), first->offset, first->epoch, shared) && shared);
	partial.ReleaseBlock (first->offset, first->epoch); // late sibling
	assert (partial.IsRequested () && !partial.GetRequestRank (true));
	const auto active = partial.GetRequestRank (false);
	assert (active && active->partial);
	const auto expect = [&] (uint32_t index, size_t offset, bool skipRequested = true)
	{
		const auto lease = torrent->SelectNextBlockToRequest (peer, skipRequested);
		assert (lease && lease->index == index && lease->offset == offset);
		torrent->GetPiece (static_cast<int> (index)).ReleaseBlock (lease->offset, lease->epoch);
	};
	expect (0, 0); // another block is still held
	expect (1, 2 * REQUEST_BLOCK_SIZE, false);
	assert (partial.BlockReceived (bytes.data (), bytes.size (), second->offset, second->epoch, shared) && !shared);
	assert (!partial.IsRequested () && !partial.IsVerified () && !partial.IncludeInBitfield (BitfieldUse::Advertise));
	expect (1, 2 * REQUEST_BLOCK_SIZE);

	// Priority and rarity outrank progress. Releasing a reservation
	// leaves the original applied blocks eligible for another peer.
	fresh.SetNumPeers (1);
	expect (0, 0);
	{
		// The rarest piece needs new credit. Fall back to the partial
		// piece, which already owns its reservation.
		DownloadPieceCredit busy;
		assert (busy.Reserve (MAX_PIECE_LENGTH - DownloadPieceCredit::Used ()));
		expect (1, 2 * REQUEST_BLOCK_SIZE);
	}
	expect (0, 0);
	fresh.SetNumPeers (3);
	assert (torrent->SetFilePriorities ({ 2, 1 }));
	expect (0, 0);
	{
		// Changing priorities cannot make an earlier reservation
		// impossible to finish when no new piece fits.
		DownloadPieceCredit busy;
		assert (busy.Reserve (MAX_PIECE_LENGTH - DownloadPieceCredit::Used ()));
		expect (1, 2 * REQUEST_BLOCK_SIZE);
	}
	expect (0, 0);
	assert (torrent->SetFilePriorities ({ 1, 1 }));
	fresh.SetNumPeers (2);
	expect (1, 2 * REQUEST_BLOCK_SIZE);
	Access::Sequential (*torrent);
	expect (0, 0);

	partial.ClearAllRequests ();
	const auto reset = partial.GetRequestRank (true);
	assert (reset && !reset->partial && !partial.HasBlock (0) && reset->epoch != active->epoch);
	assert (!partial.AcquireBlockRequest (active->epoch) && !partial.IsRequested ());
	const auto next = partial.AcquireBlockRequest (reset->epoch);
	assert (next && next->epoch != first->epoch && next->offset == 0);
	partial.ReleaseBlock (first->offset, first->epoch);
	assert (!partial.BlockReceived (bytes.data (), bytes.size (), first->offset, first->epoch, shared));
	assert (partial.IsRequested () && !partial.GetRequestRank (true));
	assert (partial.ShareBlockRequest (next->offset, next->length, next->epoch));
	partial.ReleaseBlock (next->offset, next->epoch);
	assert (partial.IsRequested ());
	partial.ReleaseBlock (next->offset, next->epoch);
	assert (!partial.IsRequested ());
	partial.Complete (true);
	assert (!partial.GetRequestRank (false));
}

void TestActivePiecePreference ()
{
	constexpr size_t size = 4 * REQUEST_BLOCK_SIZE;
	auto torrent = Torrent::CreateV1 (
		"active", { { "a", size }, { "b", size } }, size, std::vector<Torrent::InfoHash> (2));
	assert (torrent && torrent->SetFilePriorities ({ 1, 1 }));
	torrent->SetStopped (false);
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*peer, true, [] (std::span<const uint8_t>) { });
	Access::SetMaxRequests (*peer, 1);
	auto & first = torrent->GetPiece (0);
	auto & other = torrent->GetPiece (1);
	const auto start = [&]
	{
		first.SetNumPeers (1);
		other.SetNumPeers (2);
		assert (Access::Refill (*peer) && Access::RequestedPiece (*peer) == 0);
		first.SetNumPeers (3);
	};
	const auto expect = [&] (uint32_t index, size_t offset)
	{
		const auto lease = torrent->SelectNextBlockToRequest (peer);
		assert (lease && lease->index == index && lease->offset == offset);
		torrent->GetPiece (static_cast<int> (index)).ReleaseBlock (lease->offset, lease->epoch);
	};
	start ();
	expect (0, REQUEST_BLOCK_SIZE); // continue our live pipeline
	Access::Reject (*peer, REQUEST_BLOCK_SIZE);
	assert (!first.IsRequested () && !Access::Count (*peer));
	expect (1, 0); // a rejection leaves no activity at the old index

	const std::vector<uint8_t> bytes (REQUEST_BLOCK_SIZE);
	// Another connection can start this piece in the same epoch.
	// Its progress still comes after rarity for the rejecting peer.
	const auto foreign = first.AcquireBlockRequest ();
	assert (foreign && first.BlockReceived (bytes.data (), bytes.size (), foreign->offset));
	expect (1, 0);
	first.Reset ();
	start ();
	Access::Deliver (*peer, 0, 0, bytes);
	assert (!first.IsRequested () && first.HasBlock (0));
	expect (0, REQUEST_BLOCK_SIZE);
	assert (torrent->SetFilePriorities ({ 1, 2 }));
	expect (1, 0);
	assert (torrent->SetFilePriorities ({ 1, 1 }));
	// Another peer starts the same piece after a reset. Its partial
	// data cannot restore the first connection's preference.
	first.Reset ();
	const auto next = first.AcquireBlockRequest ();
	assert (next && first.BlockReceived (bytes.data (), bytes.size (), next->offset));
	expect (1, 0);
}

void TestSequentialWindow ()
{
	Fixture fixture (false, MIN_PIECE_LENGTH * 33);
	Access::Release (fixture.peer, false);
	Access::Sequential (*fixture.torrent);
	for (uint32_t i = 0; i < 32; ++i)
	{
		auto lease = fixture.torrent->SelectNextBlockToRequest (fixture.peerOwner, true);
		assert (lease && lease->index == i);
	}
	assert (!fixture.torrent->SelectNextBlockToRequest (fixture.peerOwner, false));

	auto torrent = Torrent::CreateV1 ("mixed", { { "a", 8192 }, { "b", 16384 }, { "c", 24576 }, { "d", 16384 } },
		MIN_PIECE_LENGTH, std::vector<Torrent::InfoHash> (4));
	assert (torrent && torrent->SetFilePriorities ({ 0, 1, 2, 0 }));
	Access::Sequential (*torrent);
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*peer, false, [] (std::span<const uint8_t>) { });
	// Shared pieces take the highest selected priority. The final
	// skipped file owns a whole piece and must stay unrequested.
	for (const auto i : { 1u, 2u, 0u })
	{
		auto lease = torrent->SelectNextBlockToRequest (peer, true);
		assert (lease && lease->index == i);
	}
	assert (!torrent->SelectNextBlockToRequest (peer, true));
}

void TestEndGameThreshold ()
{
	Fixture large (false, MIN_PIECE_LENGTH * 9);
	Access::Register (large.peerOwner, 1);
	auto limited = Join (large, 2, true);
	assert (!Access::Refill (*limited));
	Fixture threshold (false, MIN_PIECE_LENGTH * 8);
	Access::Register (threshold.peerOwner, 1);
	auto tail = Join (threshold, 2, true);
	assert (Access::Refill (*tail) && Access::RequestedPiece (*tail) == 0);
	auto ordinary = Join (threshold, 3);
	assert (Access::Refill (*ordinary) && Access::RequestedPiece (*ordinary) != 0);
}

void TestHaveAfterStorage ()
{
	Fixture fixture (false);
	auto & piece = fixture.torrent->GetPiece (0);
	uint8_t bytes[blockLength] { };
	assert (piece.BlockReceived (bytes, sizeof (bytes), 0));
	assert (piece.VerifyHash ());
	piece.SetIsSaving (true);
	PeerRequestLedgerTestAccess::Have (fixture.peer, 0);
	assert (fixture.frames.empty ());
	piece.SetIsSaving (false);
	PeerRequestLedgerTestAccess::Have (fixture.peer, 0);
	assert (fixture.frames.size () == 1 && fixture.frames.front ().at (4) == eMessageTypeHave);
	fixture.torrent->InvalidatePiece (0);
	PeerRequestLedgerTestAccess::Have (fixture.peer, 0);
	assert (fixture.frames.size () == 1);
}

void TestLegacyExpiryAndSilence ()
{
	Fixture fixture (false);
	assert (!PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline - 1));
	assert (fixture.frames.empty ());
	assert (PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline));
	fixture.CheckCancel ();
	assert (!PeerRequestLedgerTestAccess::Count (fixture.peer));
	assert (!PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline + 1));
	fixture.CheckCancel ();

	for (unsigned state = 0; state < 4; ++state)
	{
		Fixture silent (false);
		if (state == 0) silent.torrent->SetStopped (true);
		if (state == 1) silent.torrent->MarkRemoved ();
		if (state == 2) PeerRequestLedgerTestAccess::Closing (silent.peer);
		if (state == 3) PeerRequestLedgerTestAccess::Unestablished (silent.peer);
		PeerRequestLedgerTestAccess::Expire (silent.peer, deadline);
		assert (silent.frames.empty () && !PeerRequestLedgerTestAccess::Count (silent.peer));
	}
	Fixture disconnected (false);
	PeerRequestLedgerTestAccess::Release (disconnected.peer, false);
	assert (disconnected.frames.empty () && !PeerRequestLedgerTestAccess::Count (disconnected.peer));
}

void TestFastCancellationAuthority ()
{
	Fixture fixture (true);
	assert (PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline));
	fixture.CheckCancel ();
	assert (PeerRequestLedgerTestAccess::Count (fixture.peer) == 1);
	assert (PeerRequestLedgerTestAccess::Cancelled (fixture.peer));
	assert (!PeerRequestLedgerTestAccess::Refill (fixture.peer)); // no tuple reuse
	assert (PeerRequestLedgerTestAccess::Count (fixture.peer) == 1);
	PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline + 1);
	fixture.CheckCancel (); // no duplicate CANCEL
	PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline + PEER_REQUEST_TIMEOUT - 1);
	assert (!PeerRequestLedgerTestAccess::TimedOut (fixture.peer));
	PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline + PEER_REQUEST_TIMEOUT);
	assert (PeerRequestLedgerTestAccess::TimedOut (fixture.peer));
}

void TestExactRejectAndCancelledPiece ()
{
	Fixture active (true);
	for (const size_t length : { size_t { 0 }, size_t { blockLength - 1 }, size_t { blockLength + 1 } })
	{
		PeerRequestLedgerTestAccess::DeliverCancelled (active.peer, length);
		assert (PeerRequestLedgerTestAccess::Count (active.peer) == 1);
		assert (!active.torrent->GetPiece (0).GetNextBlockToRequest ().second);
		assert (!active.torrent->GetPiece (0).HasBlock (0));
		assert (!active.peer.GetDownloaded () && !active.torrent->GetDownloaded ());
	}
	PeerRequestLedgerTestAccess::Reject (active.peer, blockLength);
	assert (!PeerRequestLedgerTestAccess::Count (active.peer) && active.frames.empty ());
	assert (active.torrent->GetPiece (0).GetNextBlockToRequest ().second == blockLength);

	Fixture fixture (true);
	PeerRequestLedgerTestAccess::Reject (fixture.peer, blockLength, 8);
	PeerRequestLedgerTestAccess::Reject (fixture.peer, blockLength, 13);
	PeerRequestLedgerTestAccess::Reject (fixture.peer, blockLength + 1);
	assert (PeerRequestLedgerTestAccess::Count (fixture.peer) == 1 && fixture.frames.empty ());
	PeerRequestLedgerTestAccess::Expire (fixture.peer, deadline);
	const auto successor = fixture.torrent->GetPiece (0).GetNextBlockToRequest ();
	assert (successor.first == 0 && successor.second == blockLength);
	PeerRequestLedgerTestAccess::Reject (fixture.peer, blockLength);
	assert (!PeerRequestLedgerTestAccess::Count (fixture.peer));
	assert (!fixture.torrent->GetPiece (0).GetNextBlockToRequest ().second); // successor retained
	fixture.CheckCancel ();

	Fixture piece (true);
	PeerRequestLedgerTestAccess::Expire (piece.peer, deadline);
	assert (piece.torrent->GetPiece (0).GetNextBlockToRequest ().second == blockLength);
	for (const size_t length : { size_t { 0 }, size_t { blockLength - 1 }, size_t { blockLength + 1 } })
	{
		PeerRequestLedgerTestAccess::DeliverCancelled (piece.peer, length);
		assert (PeerRequestLedgerTestAccess::Count (piece.peer) == 1);
		assert (PeerRequestLedgerTestAccess::Cancelled (piece.peer));
		assert (!piece.torrent->GetPiece (0).GetNextBlockToRequest ().second);
		assert (!piece.torrent->GetPiece (0).HasBlock (0));
		assert (!piece.peer.GetDownloaded () && !piece.torrent->GetDownloaded ());
	}
	PeerRequestLedgerTestAccess::DeliverCancelled (piece.peer);
	assert (!PeerRequestLedgerTestAccess::Count (piece.peer));
	assert (!piece.torrent->GetPiece (0).HasBlock (0));
	assert (!piece.torrent->GetPiece (0).GetNextBlockToRequest ().second);
	assert (!piece.peer.GetDownloaded () && !piece.torrent->GetDownloaded ());

	Fixture legacy (false);
	PeerRequestLedgerTestAccess::Reject (legacy.peer, blockLength);
	assert (PeerRequestLedgerTestAccess::Count (legacy.peer) == 1); // not negotiated
}

void TestAdmissionFailureRetiresLeases ()
{
	// First-node failure and a later failure in a multi-frame batch both
	// release every selected block before any wire publication.
	for (unsigned after : { 0u, 1u })
	{
		Fixture fixture (false, 2 * MIN_PIECE_LENGTH);
		PeerRequestLedgerTestAccess::Release (fixture.peer, false);
		// The AIMD target starts at one; prime two so a later failure in
		// the multi-frame batch is reachable.
		PeerRequestLedgerTestAccess::PrimePipeline (fixture.peer, 2);
		const auto previousPiece = fixture.peer.GetLastRequestedPieceIndex ();
		bool failed = false;
		try
		{
			PeerRequestLedgerTestAccess::FailAdmission (fixture.peer, after);
		}
		catch (const std::bad_alloc &)
		{
			failed = true;
		}
		assert (failed && fixture.frames.empty ());
		assert (!PeerRequestLedgerTestAccess::Count (fixture.peer));
		assert (fixture.peer.GetLastRequestedPieceIndex () == previousPiece);
		for (size_t index = 0; index < fixture.torrent->GetNumPieces (); ++index)
			assert (fixture.torrent->GetPiece (static_cast<int> (index)).GetNextBlockToRequest ().second
				== REQUEST_BLOCK_SIZE);
	}
}

void TestSelectionEpochSurvivesInvalidation ()
{
	Fixture fixture (false);
	PeerRequestLedgerTestAccess::Release (fixture.peer, false);
	auto & piece = fixture.torrent->GetPiece (0);
	const auto oldEpoch = piece.GetBlockEpoch ();
	bool failed = false;
	try
	{
		PeerRequestLedgerTestAccess::InvalidateDuringAdmission (fixture.peer, piece);
	}
	catch (const std::bad_alloc &)
	{
		failed = true;
	}
	assert (failed && piece.GetBlockEpoch () != oldEpoch);
	assert (fixture.frames.empty () && !PeerRequestLedgerTestAccess::Count (fixture.peer));
	// The failed old selection must not release the successor admitted
	// by the checkpoint after the epoch changed.
	assert (!piece.AcquireBlockRequest ());
	piece.ReleaseBlock (0, piece.GetBlockEpoch ());
	assert (piece.AcquireBlockRequest ());
}

void TestCorruptPeerAvailability ()
{
	Fixture fixture (false);
	assert (fixture.peer.IsPieceAvailable (0));
	std::vector<uint8_t> corrupt (blockLength, 0xEE);
	assert (!corrupt.empty ());
	Access::Deliver (fixture.peer, 0, 0, corrupt);
	// The failed piece is invalidated and the peer's advertised piece bit is
	// cleared immediately so it is not selected again for the same piece.
	assert (!fixture.torrent->GetPiece (0).IsComplete ());
	assert (!fixture.peer.IsPieceAvailable (0));
	// A fresh HAVE may advertise the piece again, matching Java's recovery
	// rule (only a new HAVE/BITFIELD can restore availability).
	Access::RemoteHave (fixture.peer, 0);
	assert (fixture.peer.IsPieceAvailable (0));
}

void TestChokeAndExplicitRetirement ()
{
	Fixture fast (true);
	PeerRequestLedgerTestAccess::Choke (fast.peer);
	assert (PeerRequestLedgerTestAccess::Count (fast.peer) == 1 && fast.frames.empty ());
	PeerRequestLedgerTestAccess::Release (fast.peer, true);
	fast.CheckCancel ();
	PeerRequestLedgerTestAccess::Release (fast.peer, true);
	fast.CheckCancel ();
	PeerRequestLedgerTestAccess::Release (fast.peer, false);
	assert (!PeerRequestLedgerTestAccess::Count (fast.peer));

	Fixture legacy (false);
	PeerRequestLedgerTestAccess::Choke (legacy.peer);
	assert (!PeerRequestLedgerTestAccess::Count (legacy.peer) && legacy.frames.empty ());
	Fixture explicitLegacy (false);
	PeerRequestLedgerTestAccess::Release (explicitLegacy.peer, true);
	explicitLegacy.CheckCancel ();
}

std::shared_ptr<Torrent> CreatePipelineTorrent (size_t pieces, size_t pieceLength = 2 * REQUEST_BLOCK_SIZE)
{
	const size_t length = pieces * pieceLength;
	std::vector<uint8_t> bytes (length);
	std::vector<Torrent::InfoHash> hashes;
	for (size_t offset = 0; offset < length; offset += pieceLength)
	{
		Torrent::InfoHash hash;
		assert (SHA1 (bytes.data () + offset, pieceLength, hash.data ()));
		hashes.push_back (hash);
	}
	auto created = Torrent::CreateV1 ("pipeline", { { "", length } }, pieceLength, hashes);
	assert (created && created->GetNumPieces () == hashes.size ());
	return created;
}

std::shared_ptr<PeerConnection> PreparePipelinePeer (const std::shared_ptr<Torrent> & torrent,
	std::vector<std::vector<uint8_t>> & frames, size_t maxRequests = MIN_NUM_REQUESTS)
{
	torrent->SetStopped (false);
	auto peer = std::make_shared<PeerConnection> (nullptr, nullptr, torrent);
	Access::Prepare (*peer, false,
		[&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); });
	Access::SetInterested (*peer, true);
	Access::SetMaxRequests (*peer, maxRequests);
	return peer;
}

std::string ExtendedHandshake (int64_t reqq)
{
	auto metadata = CreateDictionary ({ { "ut_metadata", CreateInteger (1) } });
	auto requests = CreateInteger (reqq);
	auto version = CreateByteString ("pipeline");
	auto dictionary = CreateDictionary ({ { "m", metadata }, { "reqq", requests }, { "v", version } });
	return std::string (1, '\0') + dictionary;
}

void TestPipelineControllerThresholds ()
{
	using Pipeline = PeerRequestPipeline;
	const uint64_t max = std::numeric_limits<uint64_t>::max ();
	Pipeline pipeline (17);
	assert (pipeline.Maximum () == 17 && pipeline.Target () == 0);
	// Bootstrap at zero rate below the 70 percent threshold.
	assert (pipeline.OnRequestOpportunity (1, 0, 1000, false) == 1);
	size_t expected = 1;
	for (uint64_t time = 2; time < 30; ++time)
	{
		expected = std::min<size_t> (expected + 1, 17);
		assert (pipeline.OnRequestOpportunity (time, 0, 1000, false) == expected);
	}
	assert (pipeline.Target () == 17);

	pipeline.SetMaximum (12);
	assert (pipeline.Target () == 0 && pipeline.Maximum () == 12);
	uint64_t time = 100;
	for (int i = 0; i < 5; ++i)
		assert (pipeline.OnRequestOpportunity (time++, 0, 0, false) == static_cast<size_t> (i + 1));
	assert (pipeline.Target () == 5);
	// Java threshold order: <70% ramps, 70..90% only lifts below two,
	// >90% sets one and >130% resets to zero.
	assert (pipeline.OnRequestOpportunity (time++, 69, 100, false) == 6);
	assert (pipeline.OnRequestOpportunity (time++, 70, 100, false) == 6);
	assert (pipeline.OnRequestOpportunity (time++, 90, 100, false) == 6);
	assert (pipeline.OnRequestOpportunity (time++, 91, 100, false) == 1);
	assert (pipeline.OnRequestOpportunity (time++, 130, 100, false) == 1);
	assert (pipeline.OnRequestOpportunity (time++, 131, 100, false) == 0);

	pipeline.ResetTarget ();
	assert (pipeline.OnRequestOpportunity (time++, 70, 100, false) == 1);
	assert (pipeline.OnRequestOpportunity (time++, 90, 100, false) == 2);
	assert (pipeline.OnRequestOpportunity (time++, 70, 100, false) == 2);
	// Deterministic throttle/backoff decrements floor at zero.
	assert (pipeline.OnRequestOpportunity (time++, 0, 100, true) == 1);
	assert (pipeline.OnRequestOpportunity (time++, 0, 100, true) == 0);
	assert (pipeline.OnRequestOpportunity (time++, 0, 100, true) == 0);
	assert (pipeline.Backoff () == 0);

	// Unlimited budgets slow-start regardless of the observed rate.
	pipeline.Reset ();
	assert (pipeline.OnRequestOpportunity (time++, 0, 0, false) == 1);
	assert (pipeline.OnRequestOpportunity (time++, max, 0, false) == 2);

	// A backwards monotonic observation is ignored; equal time works.
	pipeline.SetMaximum (8);
	uint64_t clock = 1000;
	for (int i = 0; i < 4; ++i)
		assert (pipeline.OnRequestOpportunity (clock++, 0, 0, false) == static_cast<size_t> (i + 1));
	assert (pipeline.Target () == 4);
	assert (pipeline.OnRequestOpportunity (clock - 10, 1000, 100, false) == 4);
	assert (pipeline.OnRequestOpportunity (clock - 1, 131, 100, false) == 0);

	// Threshold scaling saturates instead of overflowing.
	Pipeline overflow (24);
	assert (overflow.OnRequestOpportunity (1, max, max, false) == 1);
	assert (overflow.OnRequestOpportunity (2, 0, max, false) == 2);

	// Zero maximum and hard clamp.
	Pipeline none (0);
	assert (none.OnRequestOpportunity (1, 0, 100, false) == 0);
	assert (none.Backoff () == 0);
	none.SetMaximum (100);
	assert (none.Maximum () == Pipeline::AbsoluteMaximum);
	assert (none.OnRequestOpportunity (2, 0, 0, false) == 1);

	// Lowering the maximum resets; an unchanged maximum preserves target.
	Pipeline lowered (10);
	for (int i = 0; i < 6; ++i) lowered.OnRequestOpportunity (static_cast<uint64_t> (i + 1), 0, 0, false);
	assert (lowered.Target () == 6);
	lowered.SetMaximum (3);
	assert (lowered.Maximum () == 3 && lowered.Target () == 0);
	Pipeline unchanged (5);
	unchanged.OnRequestOpportunity (1, 0, 0, false);
	unchanged.OnRequestOpportunity (2, 0, 0, false);
	assert (unchanged.Target () == 2);
	unchanged.SetMaximum (5);
	assert (unchanged.Target () == 2);
	// Reset clears the observation baseline for a fresh connection.
	Pipeline fresh (4);
	fresh.OnRequestOpportunity (100, 0, 0, false);
	fresh.Reset ();
	assert (fresh.OnRequestOpportunity (1, 0, 0, false) == 1);
}

void TestPipelineIntegrationRampAndClamp ()
{
	auto torrent = CreatePipelineTorrent (4);
	std::vector<std::vector<uint8_t>> frames;
	auto peerOwner = PreparePipelinePeer (torrent, frames);
	auto & peer = *peerOwner;
	assert (Access::Target (peer) == 0);
	assert (Access::Refill (peer));
	assert (Access::Target (peer) == 1);
	assert (Access::Count (peer) == 1);
	assert (frames.size () == 1 && frames.front ().size () == REQUEST_MSG_LENGTH);
	assert (frames.front ()[4] == eMessageTypeRequest);
	const uint32_t pieceIndex = Access::RequestedPiece (peer);
	// Keep the peer unchoked so the receipt refills immediately.
	Access::SetChoked (peer, false);
	// A real partial block updates the rate sample and ramps the target.
	Access::Deliver (peer, pieceIndex, 0, std::vector<uint8_t> (REQUEST_BLOCK_SIZE, 0));
	assert (Access::Target (peer) == 2);
	assert (Access::Count (peer) == 2);
	assert (frames.size () == 2 && frames.back ().size () == 2 * REQUEST_MSG_LENGTH);
	assert (frames.back ()[4] == eMessageTypeRequest);

	// Negotiated reqq clamps and a changed handshake restarts slow start.
	const std::array<std::pair<int64_t, size_t>, 7> reqqRows { { { -2, MIN_NUM_REQUESTS }, { 0, MIN_NUM_REQUESTS },
		{ 8, MIN_NUM_REQUESTS }, { 17, 17 }, { 24, MAX_NUM_REQUESTS }, { 25, MAX_NUM_REQUESTS },
		{ 100, MAX_NUM_REQUESTS } } };
	for (const auto & [reqq, expected] : reqqRows)
	{
		std::vector<std::vector<uint8_t>> handshakeFrames;
		auto handshakeTorrent = CreatePipelineTorrent (2);
		auto handshakePeer = PreparePipelinePeer (handshakeTorrent, handshakeFrames);
		Access::ParseExtended (*handshakePeer, ExtendedHandshake (reqq));
		assert (Access::MaxRequests (*handshakePeer) == expected);
		assert (Access::PipelineMaximum (*handshakePeer) == expected);
		assert (Access::Target (*handshakePeer) == 0);
	}
	{
		std::vector<std::vector<uint8_t>> resetFrames;
		auto resetTorrent = CreatePipelineTorrent (2);
		auto resetPeer = PreparePipelinePeer (resetTorrent, resetFrames);
		Access::AdvancePipeline (*resetPeer, 0);
		Access::AdvancePipeline (*resetPeer, 0);
		Access::AdvancePipeline (*resetPeer, 0);
		assert (Access::Target (*resetPeer) == 3);
		Access::ParseExtended (*resetPeer, ExtendedHandshake (17));
		assert (Access::MaxRequests (*resetPeer) == 17);
		assert (Access::PipelineMaximum (*resetPeer) == 17);
		assert (Access::Target (*resetPeer) == 0);
		assert (Access::Refill (*resetPeer));
		assert (Access::Target (*resetPeer) == 1);
		assert (Access::Count (*resetPeer) == 1);
	}
	{
		// Direct maximum overwrite is clamped before a request fill.
		std::vector<std::vector<uint8_t>> clampFrames;
		auto clampTorrent = CreatePipelineTorrent (2);
		auto clampPeer = PreparePipelinePeer (clampTorrent, clampFrames, 100);
		assert (Access::Refill (*clampPeer));
		assert (Access::MaxRequests (*clampPeer) == MAX_NUM_REQUESTS);
		assert (Access::PipelineMaximum (*clampPeer) == MAX_NUM_REQUESTS);
		assert (Access::Target (*clampPeer) == 1);
		assert (Access::Count (*clampPeer) == 1);
	}
}

void TestPipelineIntegrationRateAndEvents ()
{
	// Over-limit resets the target; a zero/decayed rate bootstraps again.
	{
		auto torrent = CreatePipelineTorrent (2);
		std::vector<std::vector<uint8_t>> frames;
		auto peerOwner = PreparePipelinePeer (torrent, frames, 8);
		auto & peer = *peerOwner;
		LayeredTransferLimits limits;
		limits.peerDownloadKiB = 10;
		Access::ConfigurePeerLayers (peer, limits);
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		Access::SetDownloadRate (peer, 1000000000ULL, now);
		Access::AdvancePipeline (peer, now);
		assert (Access::Target (peer) == 0);
		assert (!Access::Refill (peer));
		assert (Access::Count (peer) == 0 && frames.empty ());
		Access::SetDownloadRate (peer, 0, 0);
		assert (Access::Refill (peer));
		assert (Access::Target (peer) == 1);
		assert (Access::Count (peer) == 1 && frames.size () == 1);
	}
	// Terminate resets the AIMD target but preserves the maximum.
	{
		auto torrent = CreatePipelineTorrent (2);
		std::vector<std::vector<uint8_t>> frames;
		auto peerOwner = PreparePipelinePeer (torrent, frames, 4);
		for (int i = 0; i < 3; ++i) Access::AdvancePipeline (*peerOwner, 0);
		assert (Access::Target (*peerOwner) == 3);
		Access::Terminate (*peerOwner);
		assert (Access::Target (*peerOwner) == 0);
		assert (Access::PipelineMaximum (*peerOwner) == 4);
	}
	// Choke resets to zero; unchoke bootstraps one request.
	{
		auto torrent = CreatePipelineTorrent (2);
		std::vector<std::vector<uint8_t>> frames;
		auto peerOwner = PreparePipelinePeer (torrent, frames, 8);
		for (int i = 0; i < 3; ++i) Access::AdvancePipeline (*peerOwner, 0);
		assert (Access::Target (*peerOwner) == 3);
		Access::Choke (*peerOwner);
		assert (Access::Target (*peerOwner) == 0);
		assert (Access::PipelineMaximum (*peerOwner) == 8);
		assert (Access::Refill (*peerOwner));
		assert (Access::Target (*peerOwner) == 1);
		assert (Access::Count (*peerOwner) == 1 && frames.size () == 1);
	}
	// Expiry, Fast reject and cancelled replies back off and never refill
	// from a stale completion.
	{
		Fixture legacy (false);
		Access::PrimePipeline (legacy.peer, 2);
		assert (Access::Expire (legacy.peer, deadline));
		assert (Access::Target (legacy.peer) == 1);
		assert (!Access::Count (legacy.peer));
		legacy.CheckCancel ();

		Fixture fast (true);
		Access::PrimePipeline (fast.peer, 2);
		Access::Reject (fast.peer, blockLength);
		assert (Access::Target (fast.peer) == 1);
		assert (!Access::Count (fast.peer) && fast.frames.empty ());
	}
	{
		Fixture fast (true);
		Access::PrimePipeline (fast.peer, 2);
		assert (Access::Expire (fast.peer, deadline));
		assert (Access::Target (fast.peer) == 1);
		assert (Access::Count (fast.peer) == 1 && Access::Cancelled (fast.peer));
		fast.CheckCancel ();
		Access::DeliverCancelled (fast.peer);
		assert (Access::Target (fast.peer) == 0);
		assert (!Access::Count (fast.peer));
		fast.CheckCancel (); // No refill request after the stale reply.
	}
	// A duplicate/stale-epoch block releases its slot without refill.
	{
		Fixture stale (false);
		Access::PrimePipeline (stale.peer, 1);
		const auto oldEpoch = stale.torrent->GetPiece (0).GetBlockEpoch ();
		assert (stale.torrent->InvalidatePiece (0));
		assert (stale.torrent->GetPiece (0).GetBlockEpoch () != oldEpoch);
		Access::Deliver (stale.peer, 0, 0, std::vector<uint8_t> (blockLength, 0));
		assert (!Access::Count (stale.peer));
		assert (Access::Target (stale.peer) == 1);
		assert (stale.frames.empty ());
	}
}

void TestPipelineBudgetChargeInteraction ()
{
	TransferLimits session;
	session.downloadKiB = 1;
	session.uploadKiB = 0;
	session.uploadSlots = 20;
	LayeredTransferLimits layered;
	layered.peerDownloadKiB = 1;
	auto tunnel = std::make_shared<TorrentsTunnel> (
		"pipeline-budget", nullptr, "/unused-authority", "", false, "", false, session, false, layered);
	auto torrent = CreatePipelineTorrent (4);
	Access::ConfigureTorrentLayers (*torrent, layered);
	std::vector<std::vector<uint8_t>> frames;
	torrent->SetStopped (false);
	auto peerOwner = std::make_shared<PeerConnection> (tunnel, nullptr, torrent);
	auto & peer = *peerOwner;
	Access::Prepare (peer, false,
		[&frames] (std::span<const uint8_t> bytes) { frames.emplace_back (bytes.begin (), bytes.end ()); });
	Access::SetInterested (peer, true);
	Access::ConfigurePeerLayers (peer, layered);
	Access::SetMaxRequests (peer, 4);
	Access::PrimePipeline (peer, 2);
	assert (Access::Target (peer) == 2);

	// One admitted scheduler turn charges and requests one block.
	Access::SetDemand (peer, false, true);
	assert (Access::Refill (peer));
	assert (Access::Count (peer) == 1);
	assert (Access::Target (peer) == 2);
	assert (Access::DemandWaiting (peer));
	assert (frames.size () == 1 && frames.front ().size () == REQUEST_MSG_LENGTH);
	// The next turn is over budget: refusal preserves the lease set and
	// backs the target off instead of issuing another request.
	Access::SetDemand (peer, false, true);
	assert (!Access::Refill (peer));
	assert (Access::Count (peer) == 1);
	assert (Access::Target (peer) == 1);
	assert (Access::DemandWaiting (peer));
	assert (frames.size () == 1);
	peerOwner.reset ();
	tunnel.reset ();
}
}

int main ()
{
	TestMetadataBudget ();
	TestHaveAfterStorage ();
	TestLegacyExpiryAndSilence ();
	TestFastCancellationAuthority ();
	TestExactRejectAndCancelledPiece ();
	TestChokeAndExplicitRetirement ();
	TestAdmissionFailureRetiresLeases ();
	TestSelectionEpochSurvivesInvalidation ();
	TestCorruptPeerAvailability ();
	TestEndGameWinner ();
	TestEndGameRetirement ();
	TestEndGameCancelFailure ();
	TestRarestWithinPriority ();
	TestPartialPieceSelection ();
	TestActivePiecePreference ();
	TestSequentialWindow ();
	TestEndGameThreshold ();
	TestPipelineControllerThresholds ();
	TestPipelineIntegrationRampAndClamp ();
	TestPipelineIntegrationRateAndEvents ();
	TestPipelineBudgetChargeInteraction ();
	return 0;
}
#else
int main ()
{
	return 0;
}
#endif

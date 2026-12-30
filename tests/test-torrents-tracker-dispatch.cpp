/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Torrent tracker dispatch, registry and DHT privacy
 * contracts.
 *
 * Pins the announce policy that the torrent tunnel and the public DHT
 * rely on,
 * without a service, socket, timer, thread or sleep:
 * - a dispatched request never overwrites the silent-tracker failure
 * ladder,
 *  - the advertised announce interval stays floored at 15 minutes,
 * - tracker registry slots are reference counted, reused
 * lowest-free-first and
 *    capped at MAX_NUM_TRACKERS without renumbering a live entry,
 * - a free (unreferenced, non-common) slot is not live and cannot
 * match,
 * - tracker announces are single-flight per (torrent, slot) and
 * bounded,
 * - option parsing and ordered BEP 12 tier state stays fail-closed,
 * deterministic and bounded, with flat announce-all as the default,
 * - open trackers stay disabled unless explicitly enabled for validated
 * public torrents and private torrents keep primary-only behavior,
 * - the private info-hash set admits, deduplicates, erases and evicts
 * oldest.
 *
 * Not covered here, because it needs the tunnel service thread or a
 * live KRPC peer: the HTTP announce deadline timer and its stream
 * close/cancel paths, the DHT peer/token purge performed by
 * TorrentsDHT::MarkPrivate()/Forget(), and inbound
 * get_peers/announce_peer refusal. Those remain manual-CI integration
 * work; this file only exercises the pure policy seams and the registry
 * API that is synchronous by construction.
 */

#include <array>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <boost/asio/io_context.hpp>
#include "Torrents.h"
#include "TorrentsDHT.h"
#include "TorrentsTrackerPolicy.h"
#include "TorrentsTunnel.h"
#include "Timestamp.h"

#ifndef NO_TORRENTS

namespace i2p::torrents
{
struct TrackerPolicyTestAccess
{
	static void RegisterTorrent (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_Torrents.emplace (torrent->GetInfoHash (), torrent);
	}
	static void RegisterTorrentID (TorrentsTunnel & tunnel, int id, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.m_TorrentsByID[id] = torrent;
	}
	static void SetAdminLoaded (TorrentsTunnel & tunnel, const Torrent & torrent)
	{
		tunnel.m_AdminState[torrent.GetInfoHash ()].loaded = true;
	}
	static void RegisterTrackers (TorrentsTunnel & tunnel, Torrent & torrent, bool initial = false)
	{
		tunnel.RegisterTorrentTrackers (torrent, initial);
	}
	static void RequestAll (TorrentsTunnel & tunnel, std::shared_ptr<Torrent> torrent, TrackerAnnounceEvent event)
	{
		tunnel.RequestTorrentTrackers (std::move (torrent), event);
	}
	static void Process (
		TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, uint64_t ts, uint64_t nowEpoch)
	{
		tunnel.ProcessTrackerRequestsForTorrent (torrent, ts, nowEpoch);
	}
	static void NoteSuccess (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, size_t trackerID)
	{
		tunnel.NoteTrackerSuccess (torrent, trackerID);
	}
	static void NoteFailure (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, size_t trackerID,
		std::string_view reason = "test failure")
	{
		tunnel.NoteTrackerFailure (torrent, trackerID, reason);
	}
	static void NotePolicyFailure (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent, size_t trackerID)
	{
		tunnel.NoteTrackerPolicyFailure (torrent, trackerID);
	}
	static std::vector<size_t> ActiveSlots (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.EnsureOrderedTrackerPolicy (torrent);
		auto it = tunnel.m_TrackerPolicies.find (torrent->GetInfoHash ());
		if (it == tunnel.m_TrackerPolicies.end ()) return { };
		it->second.policy.AdvanceIfExhausted ();
		return it->second.policy.ActiveSlots ();
	}
	static size_t ActiveTier (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.EnsureOrderedTrackerPolicy (torrent);
		auto it = tunnel.m_TrackerPolicies.find (torrent->GetInfoHash ());
		if (it == tunnel.m_TrackerPolicies.end ()) return 0;
		return it->second.policy.ActiveTier ();
	}
	static size_t TierCount (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
	{
		tunnel.EnsureOrderedTrackerPolicy (torrent);
		auto it = tunnel.m_TrackerPolicies.find (torrent->GetInfoHash ());
		return it == tunnel.m_TrackerPolicies.end () ? 0 : it->second.policy.TierCount ();
	}
	static bool HasPolicy (const TorrentsTunnel & tunnel, const Torrent::InfoHash & infoHash)
	{
		return tunnel.m_TrackerPolicies.contains (infoHash);
	}
	static void SetSeedHook (TorrentsTunnel & tunnel, uint64_t (*hook) ())
	{
		tunnel.m_TrackerPolicySeedForTesting = hook;
	}
	static void SetAnnounceHook (
		TorrentsTunnel & tunnel, void (*hook) (size_t, uint64_t, const Torrent *, uint16_t, TrackerAnnounceEvent))
	{
		tunnel.m_DatagramAnnounceForTesting = hook;
	}
	static void SetDatagramReady (TorrentsTunnel & tunnel, size_t trackerID)
	{
		if (trackerID >= tunnel.m_Trackers.size ()) return;
		auto & tracker = tunnel.m_Trackers[trackerID];
		std::get<2> (tracker) = 0x1122334455667788ULL + trackerID;
		std::get<3> (tracker) = i2p::util::GetMonotonicMilliseconds () + 600000;
		std::get<4> (tracker) = static_cast<uint16_t> (6000 + trackerID);
	}
	static std::optional<size_t> SlotFor (TorrentsTunnel & tunnel, std::string_view announce)
	{
		return tunnel.ResolveTrackerSlot (announce, false, false);
	}
	static void SetNextTime (Torrent & torrent, size_t trackerID, uint64_t ts)
	{
		torrent.SetNextTrackerRequestTime (trackerID, ts);
	}
	static bool IsTorrentTracker (TorrentsTunnel & tunnel, size_t trackerID, const Torrent & torrent)
	{
		return tunnel.IsTorrentTracker (trackerID, torrent);
	}
	static void StopTorrent (TorrentsTunnel & tunnel, std::shared_ptr<Torrent> torrent)
	{
		tunnel.StopTorrent (std::move (torrent));
	}
	static void ReleaseTrackers (TorrentsTunnel & tunnel, const Torrent & torrent)
	{
		tunnel.ReleaseTorrentTrackers (torrent.GetInfoHash ());
	}
	static TorrentCommandResult EditTracker (TorrentsTunnel & tunnel, const TorrentCommand & command)
	{
		return tunnel.EditTracker (command);
	}
	static void AbortEdit (TorrentsTunnel & tunnel)
	{
		if (tunnel.m_TrackerEdit) tunnel.PublishTrackerEdit (true);
	}
	static void ClearTorrents (TorrentsTunnel & tunnel)
	{
		tunnel.m_Torrents.clear ();
		tunnel.m_TorrentsByID.clear ();
		tunnel.m_AdminState.clear ();
		tunnel.m_PendingDials.clear ();
	}
};
}

namespace
{
using namespace i2p::torrents;

using Field = std::pair<std::string, std::string>;

std::string Integer (int64_t value)
{
	return "i" + std::to_string (value) + "e";
}

std::string Dict (const std::vector<Field> & fields)
{
	std::string ret ("d");
	for (const auto & [key, value] : fields)
	{
		ret += std::to_string (key.size ());
		ret += ':';
		ret += key;
		ret += value;
	}
	ret += 'e';
	return ret;
}

Torrent::InfoHash MakeHash (uint32_t value)
{
	Torrent::InfoHash hash { };
	hash[0] = static_cast<uint8_t> (value >> 24);
	hash[1] = static_cast<uint8_t> (value >> 16);
	hash[2] = static_cast<uint8_t> (value >> 8);
	hash[3] = static_cast<uint8_t> (value);
	// Non-zero tail: hash 0 must not collide with a default-initialised
	// array.
	hash[hash.size () - 1] = 0xA5;
	return hash;
}

void TestAdvertisedIntervalFloor ()
{
	assert (MIN_TRACKER_ANNOUNCE_INTERVAL == 900);
	assert (MIN_TRACKER_REQUESTS_INTERVAL == 15 * 1000);

	const uint64_t now = 5'000'000;
	// A tracker that advertises 30 s is still polled at the 15-minute
	// floor.
	assert (NextTrackerDispatchTime (now, false, 0, 30 * 1000, MIN_TRACKER_REQUESTS_INTERVAL, 0)
		== now + static_cast<uint64_t> (MIN_TRACKER_ANNOUNCE_INTERVAL) * 1000);
	// A hostile zero/negative interval is a floor, never a spin.
	assert (NextTrackerDispatchTime (now, false, 0, 0, MIN_TRACKER_REQUESTS_INTERVAL, 0) == now + 900 * 1000);
	// A larger advertised interval is honoured, as before this change.
	assert (
		NextTrackerDispatchTime (now, false, 0, 3600 * 1000, MIN_TRACKER_REQUESTS_INTERVAL, 0) == now + 3600 * 1000);
	// Jitter is added on top of a healthy interval only.
	assert (NextTrackerDispatchTime (now, false, 0, 900 * 1000, 15000, 2999) == now + 900 * 1000 + 2999);
}

void TestTrackerInitialRequestVariance ()
{
	// One batch keeps the original 31-second window; each additional
	// 50-torrent batch adds one window so large collections stagger.
	assert (TRACKER_INITIAL_REQUEST_BATCH_SIZE == 50);
	assert (TrackerInitialRequestVariance (0, 0) == 0);
	assert (TrackerInitialRequestVariance (TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE - 1, 49)
		== static_cast<uint64_t> (TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE) - 1);
	assert (TrackerInitialRequestVariance (TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE, 50)
		== TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE);
	assert (TrackerInitialRequestVariance (3ULL * TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE - 1, 100)
		== 3ULL * TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE - 1);
	assert (TrackerInitialRequestVariance (2ULL * TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE, 100)
		== 2ULL * TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE);
}

void TestSilentTrackerKeepsFailureLadder ()
{
	// A tracker that advertised an hour and then went silent.
	Torrent torrent (MakeHash (0x5C));
	torrent.ParseTrackerResponse (0, Dict ({ { "interval", Integer (3600) } }));
	assert (torrent.GetTrackerError (0).empty ());
	assert (torrent.GetInterval (0) == 3600 * 1000);

	// The retry tick reports the failure exactly like
	// HandleTrackerRequestsCheckTimer() does (guarded by an empty error),
	// and then dispatches a request. The dispatch must not replace the
	// ladder retry with the advertised interval.
	const uint64_t now = i2p::util::GetMonotonicMilliseconds ();
	torrent.ReportTrackerFailure (0, "No response");
	assert (!torrent.GetTrackerError (0).empty ());
	const uint64_t ladderRetry = torrent.GetNextTrackerRequestTime (0);
	assert (ladderRetry > now);

	const uint64_t next = NextTrackerDispatchTime (now, !torrent.GetTrackerError (0).empty (), ladderRetry,
		torrent.GetInterval (0), torrent.GetMinInterval (0), 0);
	assert (next == ladderRetry);
	assert (next < now + static_cast<uint64_t> (torrent.GetInterval (0)));
	assert (next - now <= static_cast<uint64_t> (MIN_TRACKER_REQUESTS_INTERVAL) + 1000);

	// Repeated failures escalate the ladder, and the dispatch decision
	// follows
	// the escalated value up to the 30-minute cap.
	for (int i = 0; i < 8; i++) torrent.ReportTrackerFailure (0, "No response");
	const uint64_t escalatedRetry = torrent.GetNextTrackerRequestTime (0);
	const uint64_t escalatedNow = i2p::util::GetMonotonicMilliseconds ();
	const uint64_t escalatedNext = NextTrackerDispatchTime (
		escalatedNow, true, escalatedRetry, torrent.GetInterval (0), torrent.GetMinInterval (0), 0);
	assert (escalatedNext == escalatedRetry);
	assert (escalatedNext - escalatedNow <= static_cast<uint64_t> (MAX_TRACKER_FAILURE_BACKOFF) * 1000);
	assert (escalatedNext - escalatedNow > static_cast<uint64_t> (MIN_TRACKER_REQUESTS_INTERVAL));

	// Jitter may not push a retry past the failure cap.
	const uint64_t capped
		= NextTrackerDispatchTime (now, true, now + static_cast<uint64_t> (MAX_TRACKER_FAILURE_BACKOFF) * 1000,
			torrent.GetInterval (0), torrent.GetMinInterval (0), 2999);
	assert (capped == now + static_cast<uint64_t> (MAX_TRACKER_FAILURE_BACKOFF) * 1000);

	// An already-expired retry time still waits a full ladder floor
	// instead of re-announcing immediately on the next tick.
	assert (NextTrackerDispatchTime (now, true, now - 1, 3600 * 1000, 15000, 0)
		== now + static_cast<uint64_t> (MIN_TRACKER_REQUESTS_INTERVAL));

	// A successful response clears the error, so the next decision is the
	// advertised interval again.
	torrent.ParseTrackerResponse (0, Dict ({ { "interval", Integer (1800) } }));
	assert (torrent.GetTrackerError (0).empty ());
	assert (NextTrackerDispatchTime (now, false, 0, torrent.GetInterval (0), torrent.GetMinInterval (0), 0)
		== now + 1800 * 1000);
}

void TestSlotReuseAndReferenceCounting ()
{
	TrackerSlots slots;

	// Two registrations append two slots (the caller initialises them,
	// exactly
	// like TorrentsTunnel::ResolveTrackerSlot()).
	auto first = AdmitTrackerSlot (slots, std::nullopt);
	assert (first.trackerID && *first.trackerID == 0 && !first.existing);
	slots.emplace_back (TrackerSlotState { });
	AcquireTrackerSlotReference (slots, 0);
	auto second = AdmitTrackerSlot (slots, std::nullopt);
	assert (second.trackerID && *second.trackerID == 1 && !second.existing);
	slots.emplace_back (TrackerSlotState { });
	AcquireTrackerSlotReference (slots, 1);
	assert (slots.size () == 2 && slots[0].references == 1 && slots[1].references == 1);

	// An identical announce URL resolves to its existing slot: no new slot
	// is consumed and the reference count carries the second membership.
	auto duplicate = AdmitTrackerSlot (slots, std::optional<size_t> { 0 });
	assert (duplicate.trackerID && *duplicate.trackerID == 0 && duplicate.existing);
	AcquireTrackerSlotReference (slots, 0);
	assert (slots.size () == 2 && slots[0].references == 2);

	// One holder leaving keeps the slot live and matchable.
	assert (ReleaseTrackerSlotReference (slots, 0) == TrackerSlotRelease::Retained);
	assert (IsTrackerSlotLive (slots, 0));
	assert (slots[0].references == 1);

	// The last holder frees it: the slot must be ignored by membership, so
	// the production caller clears its announce URL at this point.
	assert (ReleaseTrackerSlotReference (slots, 0) == TrackerSlotRelease::Freed);
	assert (!IsTrackerSlotLive (slots, 0));
	// A second release must not underflow the count.
	assert (ReleaseTrackerSlotReference (slots, 0) == TrackerSlotRelease::Invalid);
	// Releasing an out-of-range slot is rejected, never indexed.
	assert (ReleaseTrackerSlotReference (slots, 99) == TrackerSlotRelease::Invalid);

	// A new announce URL reuses the lowest free slot instead of appending,
	// and keeps the slot stable for every other live entry.
	assert (FindReusableTrackerSlot (slots) == std::optional<size_t> { 0 });
	auto reused = AdmitTrackerSlot (slots, std::nullopt);
	assert (reused.trackerID && *reused.trackerID == 0 && !reused.existing);
	slots[0] = TrackerSlotState { }; // re-initialised: no stale common flag/refcount
	AcquireTrackerSlotReference (slots, 0);
	assert (slots.size () == 2 && IsTrackerSlotLive (slots, 0) && IsTrackerSlotLive (slots, 1));
}

void TestCommonSlotsAreNeverRecycled ()
{
	TrackerSlots slots (1, TrackerSlotState { 0, true });
	assert (IsTrackerSlotLive (slots, 0)); // configured common trackers live forever
	assert (!FindReusableTrackerSlot (slots));

	// A common slot cannot be freed by a reference drop ...
	AcquireTrackerSlotReference (slots, 0);
	assert (ReleaseTrackerSlotReference (slots, 0) == TrackerSlotRelease::Retained);
	assert (IsTrackerSlotLive (slots, 0));
	// ... so a new URL appends after it instead of taking its index.
	auto admitted = AdmitTrackerSlot (slots, std::nullopt);
	assert (admitted.trackerID && *admitted.trackerID == 1 && !admitted.existing);
	assert (slots[0].isCommon && !slots[0].references);
}

void TestRegistryExhaustion ()
{
	assert (MAX_NUM_TRACKERS == 512);
	TrackerSlots slots (MAX_NUM_TRACKERS, TrackerSlotState { 1, false });
	assert (!FindReusableTrackerSlot (slots));

	// Every slot live: a new announce URL is refused, never appended past
	// the cap
	// and never allowed to evict a registered tracker.
	const auto rejected = AdmitTrackerSlot (slots, std::nullopt);
	assert (!rejected.trackerID && !rejected.existing);

	// One free slot is enough to admit again, at the lowest free index.
	slots[17].references = 0;
	assert (FindReusableTrackerSlot (slots) == std::optional<size_t> { 17 });
	const auto admitted = AdmitTrackerSlot (slots, std::nullopt);
	assert (admitted.trackerID && *admitted.trackerID == 17 && !admitted.existing);

	// A table of configured common trackers is full for a new URL too.
	TrackerSlots common (MAX_NUM_TRACKERS, TrackerSlotState { 0, true });
	assert (!FindReusableTrackerSlot (common));
	assert (!AdmitTrackerSlot (common, std::nullopt).trackerID);
}

void TestTrackerRegistryApi ()
{
	// The registry is synchronous without a service: construction and
	// AddTracker only touch the slot table, so the real API can be pinned
	// here.
	TorrentsTunnel tunnel ("tracker-registry-test", nullptr, "/unused-authority", std::string_view { }, false);
	assert (tunnel.GetNumTrackers () == 0);

	// Fill the registry through the public API: every distinct I2P
	// announce URL
	// takes the next appended index until the cap is reached.
	for (size_t i = 0; i < MAX_NUM_TRACKERS - 1; i++)
	{
		const std::string announce = "http://tracker" + std::to_string (i) + ".i2p/announce";
		assert (tunnel.AddTracker (announce, false) == static_cast<int> (i));
	}
	// The first URL fits; the second must refuse the entire batch.
	const std::array<std::string_view, 2> batch { "http://tracker-new.i2p/announce",
		"http://tracker-extra.i2p/announce" };
	assert (!tunnel.AddCommonTrackers (batch));
	assert (tunnel.GetNumTrackers () == MAX_NUM_TRACKERS - 1);
	assert (tunnel.GetTrackerAnnounce (MAX_NUM_TRACKERS - 1).empty ());
	assert (tunnel.GetTrackerAnnounce (7) == "http://tracker7.i2p/announce");
	assert (tunnel.AddCommonTrackers (std::span { batch }.first (1)));
	assert (tunnel.GetNumTrackers () == MAX_NUM_TRACKERS);
	assert (tunnel.GetTrackerAnnounce (MAX_NUM_TRACKERS - 1) == batch.front ());
	assert (tunnel.GetTrackerAnnounce (7) == "http://tracker7.i2p/announce");

	// An identical announce URL resolves to its existing slot and only
	// raises the reference count: the table does not grow.
	assert (tunnel.AddTracker ("http://tracker7.i2p/announce", false) == 7);
	assert (tunnel.GetNumTrackers () == MAX_NUM_TRACKERS);

	// The table is full of live (referenced) slots, so a new URL is
	// refused with -1 instead of evicting a registered tracker or growing
	// past the cap.
	assert (tunnel.AddTracker ("http://tracker-overflow.i2p/announce", false) == -1);
	assert (tunnel.GetNumTrackers () == MAX_NUM_TRACKERS);

	// Non-I2P and control-character announces are refused before any slot
	// is allocated; out-of-range ids read back as an empty announce.
	assert (tunnel.AddTracker ("http://clearnet.example.com/announce", false) == -1);
	assert (tunnel.AddTracker ("http://bad\nhost.i2p/announce", false) == -1);
	assert (tunnel.AddTracker (std::string_view { }, false) == -1);
	assert (tunnel.GetTrackerAnnounce (MAX_NUM_TRACKERS).empty ());
	assert (tunnel.GetTrackerAnnounce (static_cast<size_t> (-1)).empty ());
}

void TestInflightAdmission ()
{
	assert (MAX_INFLIGHT_TRACKER_REQUESTS == 16);
	using Registry = TrackerInflightRegistry<int>;
	Registry inflight;
	const auto infoHash = MakeHash (0x11);
	const auto otherHash = MakeHash (0x22);

	const TrackerRequestKey key { infoHash, 3 };
	assert (inflight.TryAcquire (key, 1) == Registry::Admission::Accepted);
	assert (inflight.Size () == 1 && inflight.Contains (key));
	// A duplicate is refused and never replaces the admitted payload.
	assert (inflight.TryAcquire (key, 2) == Registry::Admission::Duplicate);
	assert (inflight.Find (key) && *inflight.Find (key) == 1);
	assert (inflight.Release (key));
	assert (!inflight.Contains (key) && inflight.Size () == 0);
	assert (!inflight.Release (key)); // idempotent release

	// The cap is exact: sixteen keys across torrents, then refusal.
	for (size_t i = 0; i < MAX_INFLIGHT_TRACKER_REQUESTS; i++)
		assert (inflight.TryAcquire (TrackerRequestKey { infoHash, i }) == Registry::Admission::Accepted);
	assert (inflight.Size () == MAX_INFLIGHT_TRACKER_REQUESTS);
	assert (inflight.TryAcquire (TrackerRequestKey { otherHash, 0 }) == Registry::Admission::Full);
	assert (inflight.Size () == MAX_INFLIGHT_TRACKER_REQUESTS);

	// A torrent-scoped release drops only that torrent's keys and reports
	// them,
	// so the caller can retire its own timers and streams.
	const auto released = inflight.ReleaseTorrent (infoHash);
	assert (released.size () == MAX_INFLIGHT_TRACKER_REQUESTS);
	assert (inflight.Size () == 0);
	// Releasing a torrent without requests is a no-op.
	assert (inflight.ReleaseTorrent (otherHash).empty ());

	inflight.TryAcquire (TrackerRequestKey { otherHash, 1 }, 9);
	inflight.TryAcquire (TrackerRequestKey { infoHash, 1 }, 9);
	assert (inflight.ReleaseAll ().size () == 2 && inflight.Size () == 0);
}

// All asynchronous stages share this registry authority: retirement
// permits key reuse while successful callbacks remain queued.
void TestInflightAuthorityAfterReuse ()
{
	using Registry = TrackerInflightRegistry<int>;
	Registry inflight;
	const TrackerRequestKey key { MakeHash (0x71), 3 };
	assert (inflight.Authority (key) == 0);
	assert (inflight.TryAcquire (key, 10) == Registry::Admission::Accepted);
	const auto retired = inflight.Authority (key);
	assert (retired != 0);
	assert (inflight.Release (key, retired));
	assert (inflight.TryAcquire (key, 20) == Registry::Admission::Accepted);
	const auto current = inflight.Authority (key);
	assert (current != 0 && current != retired);

	// Lookup cannot expose the successor payload; retirement cannot erase
	// it. The source contract pins use by all asynchronous stages.
	assert (!inflight.Find (key, retired));
	assert (!inflight.Release (key, retired));
	assert (inflight.Size () == 1);
	assert (inflight.Find (key, current));
	assert (*inflight.Find (key, current) == 20);
	assert (!inflight.Find (key, 0));
	assert (!inflight.Release (key, 0));
	assert (inflight.Release (key, current));
	assert (inflight.Size () == 0);

	// Tunnel restart clears requests without resetting their authority.
	assert (inflight.TryAcquire (key, 30) == Registry::Admission::Accepted);
	const auto beforeStop = inflight.Authority (key);
	inflight.ReleaseAll ();
	assert (inflight.TryAcquire (key, 40) == Registry::Admission::Accepted);
	const auto afterRestart = inflight.Authority (key);
	assert (afterRestart != beforeStop);
	assert (!inflight.Release (key, beforeStop));
	assert (*inflight.Find (key, afterRestart) == 40);
	inflight.ReleaseTorrent (key.infoHash);
	assert (inflight.TryAcquire (key, 50) == Registry::Admission::Accepted);
	assert (!inflight.Release (key, afterRestart));
	assert (*inflight.Find (key, inflight.Authority (key)) == 50);
}

void TestTrackerEndpointDefaults ()
{
	// Java TCTracker defaults HTTP announces to port 80 and UDP to 6969
	// without rewriting the stored URL.
	assert (TrackerConnectionPort (i2p::http::URL ("http://tracker.i2p/announce")) == 80);
	assert (TrackerConnectionPort (i2p::http::URL ("http://tracker.i2p:8080/announce")) == 8080);
	assert (TrackerConnectionPort (i2p::http::URL ("udp://tracker.i2p/announce")) == DATAGRAM_TRACKER_DEFAULT_PORT);
	assert (TrackerConnectionPort (i2p::http::URL ("udp://tracker.i2p:7000/announce")) == 7000);
	// EepGet includes the port in Host only when the URL carried one.
	assert (TrackerHostHeader (i2p::http::URL ("http://tracker.i2p/announce")) == "tracker.i2p");
	assert (TrackerHostHeader (i2p::http::URL ("http://tracker.i2p:8080/announce")) == "tracker.i2p:8080");
	assert (TrackerHostHeader (i2p::http::URL ("http://tracker.i2p:80/announce")) == "tracker.i2p:80");
}

void TestPrivateInfoHashSet ()
{
	assert (PrivateInfoHashSet::MaxHashes == MAX_DHT_TORRENTS);
	PrivateInfoHashSet hashes;
	const auto privateHash = MakeHash (0x33);

	assert (hashes.Insert (privateHash) == PrivateInfoHashSet::Admission::Inserted);
	assert (hashes.Contains (privateHash) && hashes.Size () == 1);
	// Re-admitting the same hash is a no-op, not a second entry.
	assert (hashes.Insert (privateHash) == PrivateInfoHashSet::Admission::AlreadyKnown);
	assert (hashes.Size () == 1);
	assert (hashes.Erase (privateHash) && !hashes.Contains (privateHash) && hashes.Size () == 0);
	assert (!hashes.Erase (privateHash));

	// Admission is bounded: filling the set evicts exactly the oldest
	// entry and keeps the newest, so the size never exceeds the cap.
	for (size_t i = 0; i < PrivateInfoHashSet::MaxHashes; i++)
		assert (hashes.Insert (MakeHash (static_cast<uint32_t> (i))) == PrivateInfoHashSet::Admission::Inserted);
	assert (hashes.Size () == PrivateInfoHashSet::MaxHashes);
	const auto oldest = MakeHash (0);
	const auto newest = MakeHash (static_cast<uint32_t> (PrivateInfoHashSet::MaxHashes));
	assert (hashes.Contains (oldest) && !hashes.Contains (newest));
	assert (hashes.Insert (newest) == PrivateInfoHashSet::Admission::EvictedOldest);
	assert (hashes.Size () == PrivateInfoHashSet::MaxHashes);
	assert (!hashes.Contains (oldest) && hashes.Contains (newest));
}

void TestDHTPrivacyApi ()
{
	TorrentsTunnel tunnel ("dht-privacy-test", nullptr, "/unused-authority", std::string_view { }, false);
	TorrentsDHT dht (tunnel, 4242, std::string_view { });
	const auto privateHash = MakeHash (0x44);
	const auto publicHash = MakeHash (0x55);

	// This fixture covers marker retention with empty tables.
	// test-torrents-dht-protocol stages real pending queries,
	// a rendezvous slot and an issued token before the purge.
	dht.MarkPrivate (privateHash);
	assert (dht.IsLocallyPrivate (privateHash));
	assert (!dht.IsLocallyPrivate (publicHash));
	assert (dht.GetNumPrivateInfoHashes () == 1);
	assert (dht.GetNumTorrents () == 0 && dht.GetNumIncomingTokens () == 0);
	// MarkPrivate is idempotent for the bounded set.
	dht.MarkPrivate (privateHash);
	assert (dht.GetNumPrivateInfoHashes () == 1);

	// Forget() drops the DHT state of a removed torrent but keeps the
	// private marker: a removed private hash must not become servable
	// again.
	dht.Forget (privateHash);
	assert (dht.IsLocallyPrivate (privateHash));
	dht.Forget (publicHash); // no state, no crash
	assert (dht.GetNumTorrents () == 0);
}

std::vector<std::pair<size_t, TrackerAnnounceEvent>> g_policyAnnounces;
const Torrent * g_policyAnnounceTorrent = nullptr;

uint64_t FixedPolicySeed ()
{
	return 0x9E3779B97F4A7C15ULL;
}

void PolicyAnnounceHook (size_t trackerID, uint64_t, const Torrent * torrent, uint16_t, TrackerAnnounceEvent event)
{
	g_policyAnnounces.emplace_back (trackerID, event);
	g_policyAnnounceTorrent = torrent;
}

void ResetPolicyAnnounces ()
{
	g_policyAnnounces.clear ();
	g_policyAnnounceTorrent = nullptr;
}

std::shared_ptr<TorrentsTunnel> MakePolicyTunnel (TrackerPolicyMode mode, bool openTrackers, std::string_view name)
{
	// Tracker edits acquire a weak reference to the owning tunnel.
	auto tunnel = std::make_shared<TorrentsTunnel> (name, nullptr, "/unused-authority", std::string_view { }, false, "",
		false, TransferLimits { }, false, LayeredTransferLimits { }, mode, openTrackers);
	TrackerPolicyTestAccess::SetSeedHook (*tunnel, &FixedPolicySeed);
	TrackerPolicyTestAccess::SetAnnounceHook (*tunnel, &PolicyAnnounceHook);
	return tunnel;
}

std::shared_ptr<Torrent> MakePolicyTorrent (
	uint32_t tag, const Torrent::TrackerTiers & tiers, bool privateTorrent = false)
{
	auto torrent = Torrent::CreateV1 (
		"policy-" + std::to_string (tag), { { "", 5 } }, MIN_PIECE_LENGTH, { MakeHash (tag) }, tiers, privateTorrent);
	assert (torrent && torrent->HasPeerID ());
	torrent->SetStopped (false);
	return torrent;
}

void RegisterPolicyTrackers (TorrentsTunnel & tunnel, const std::shared_ptr<Torrent> & torrent)
{
	TrackerPolicyTestAccess::RegisterTorrent (tunnel, torrent);
	TrackerPolicyTestAccess::RegisterTrackers (tunnel, *torrent, true);
	for (const auto & tier : torrent->GetTrackerTiers ())
		for (const auto & announce : tier)
		{
			auto slot = TrackerPolicyTestAccess::SlotFor (tunnel, announce);
			assert (slot);
			TrackerPolicyTestAccess::SetDatagramReady (tunnel, *slot);
		}
}

std::set<size_t> AnnouncedSlots ()
{
	std::set<size_t> result;
	for (const auto & [slot, event] : g_policyAnnounces)
	{
		(void)event;
		result.insert (slot);
	}
	return result;
}

void TestTrackerPolicyParsingAndPureTiers ()
{
	auto flat = ParseTrackerPolicy ("flat");
	assert (flat && *flat == TrackerPolicyMode::Flat);
	auto ordered = ParseTrackerPolicy ("ordered");
	assert (ordered && *ordered == TrackerPolicyMode::Ordered);
	assert (!ParseTrackerPolicy (""));
	assert (!ParseTrackerPolicy ("Flat"));
	assert (!ParseTrackerPolicy ("tiered"));
	assert (!ParseTrackerPolicy ("flat "));
	auto enabled = ParseOpenTrackers ("true");
	assert (enabled && *enabled);
	auto disabled = ParseOpenTrackers ("false");
	assert (disabled && !*disabled);
	assert (!ParseOpenTrackers ("1"));
	assert (!ParseOpenTrackers ("yes"));
	assert (!ParseOpenTrackers ("TRUE"));

	TrackerTierPolicy first, second;
	const std::vector<std::vector<size_t>> tiers { { 0, 1, 2, 3 }, { 4, 5 } };
	first.Reset (tiers, 0x12345);
	second.Reset (tiers, 0x12345);
	assert (first.TierCount () == 2 && first.ActiveTier () == 0);
	assert (first.ActiveSlots () == second.ActiveSlots ());
	assert (first.ActiveSlots ().size () == 4);
	std::set<size_t> active (first.ActiveSlots ().begin (), first.ActiveSlots ().end ());
	assert ((active == std::set<size_t> { 0, 1, 2, 3 }));
	TrackerShuffleRng rng (0x12345);
	std::vector<size_t> expectedOrder { 0, 1, 2, 3 };
	ShuffleTrackerSlots (expectedOrder, rng);
	assert (first.ActiveSlots () == expectedOrder);

	// A healthy tracker keeps the tier alive even after a sibling fails.
	assert (first.MarkSuccess (0));
	assert (first.MarkFailure (1));
	assert (first.HasHealthy ());
	assert (!first.ActiveTierExhausted ());
	assert (!first.AdvanceIfExhausted ());
	assert (first.ActiveTier () == 0);
	// Losing the last healthy tracker leaves two untried siblings.
	assert (first.MarkFailure (0));
	assert (!first.HasHealthy ());
	assert (!first.ActiveTierExhausted ());
	assert (!first.AdvanceIfExhausted ());
	assert (first.MarkFailure (2));
	assert (first.State (3) == TrackerTierPolicy::SlotState::Untried);
	assert (!first.AdvanceIfExhausted ());
	assert (first.MarkFailure (3));
	assert (first.ActiveTierExhausted ());
	assert (first.AdvanceIfExhausted ());
	assert (first.ActiveTier () == 1);
	// Outcomes from the retired tier cannot re-enable or alter it.
	assert (!first.MarkSuccess (0));
	assert (!first.MarkFailure (0));
	// Next tier can become healthy and later fail independently.
	assert (first.MarkSuccess (4));
	assert (first.HasHealthy ());
	assert (first.MarkFailure (4));
	assert (first.MarkFailure (5));
	assert (first.AdvanceIfExhausted ());
	assert (first.Exhausted () && first.ActiveSlots ().empty ());
	assert (!first.AdvanceIfExhausted ());

	// Reset clears state and used-slot tracking completely.
	TrackerTierPolicy used;
	used.Reset ({ { 2, 3 }, { 4 } }, 7);
	used.MarkUsed (3);
	used.MarkUsed (3);
	used.MarkUsed (2);
	assert (used.UsedSlots ().size () == 2 && used.IsUsed (2) && used.IsUsed (3));
	used.Reset ({ { 2, 3 }, { 4 } }, 7);
	assert (!used.IsUsed (2) && used.UsedSlots ().empty () && used.ActiveTier () == 0);
	assert (!used.MarkSuccess (99) && !used.MarkFailure (99));
}

void TestFlatAndOrderedDispatch ()
{
	const uint64_t ts = 1'000'000'000ULL;
	const std::array<std::string_view, 3> flatUrls { "udp://flat0.i2p/announce", "udp://flat1.i2p/announce",
		"udp://flat2.i2p/announce" };

	// Flat default preserves due-based announce-all behavior.
	auto flat = MakePolicyTunnel (TrackerPolicyMode::Flat, false, "flat-dispatch");
	auto flatTorrent = MakePolicyTorrent (
		0x101, { { std::string (flatUrls[0]), std::string (flatUrls[1]) }, { std::string (flatUrls[2]) } });
	RegisterPolicyTrackers (*flat, flatTorrent);
	const auto flat0 = *TrackerPolicyTestAccess::SlotFor (*flat, flatUrls[0]);
	const auto flat1 = *TrackerPolicyTestAccess::SlotFor (*flat, flatUrls[1]);
	const auto flat2 = *TrackerPolicyTestAccess::SlotFor (*flat, flatUrls[2]);
	TrackerPolicyTestAccess::SetNextTime (*flatTorrent, flat0, ts - 1);
	TrackerPolicyTestAccess::SetNextTime (*flatTorrent, flat1, ts - 1);
	TrackerPolicyTestAccess::SetNextTime (*flatTorrent, flat2, ts + 100000);
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*flat, flatTorrent, ts, 0);
	assert (AnnouncedSlots () == (std::set<size_t> { flat0, flat1 }));
	assert (!g_policyAnnounces.empty () && g_policyAnnounceTorrent == flatTorrent.get ());
	for (const auto & [slot, event] : g_policyAnnounces)
		assert ((slot == flat0 || slot == flat1) && event == eTrackerAnnounceEventStarted);
	// A successful response switches later timer announces to event=none;
	// a still-unacknowledged sibling keeps event=started.
	flatTorrent->ParseTrackerResponse (flat0, "de");
	assert (flatTorrent->GetLastTrackerUpdateTime (flat0) != 0);
	TrackerPolicyTestAccess::SetNextTime (*flatTorrent, flat0, ts - 1);
	TrackerPolicyTestAccess::SetNextTime (*flatTorrent, flat1, ts - 1);
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*flat, flatTorrent, ts + 1, 0);
	bool sawNone = false, sawStarted = false;
	for (const auto & [slot, event] : g_policyAnnounces)
	{
		if (slot == flat0)
		{
			assert (event == eTrackerAnnounceEventNone);
			sawNone = true;
		}
		else if (slot == flat1)
		{
			assert (event == eTrackerAnnounceEventStarted);
			sawStarted = true;
		}
	}
	assert (sawNone && sawStarted);

	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::RequestAll (*flat, flatTorrent, eTrackerAnnounceEventStarted);
	assert (AnnouncedSlots () == (std::set<size_t> { flat0, flat1, flat2 }));
	TrackerPolicyTestAccess::ClearTorrents (*flat);

	// Ordered mode shuffles tier zero deterministically and suppresses
	// every lower tier until tier zero is exhausted.
	auto ordered = MakePolicyTunnel (TrackerPolicyMode::Ordered, false, "ordered-dispatch");
	const std::string o0 = "udp://ordered0.i2p/announce";
	const std::string o1 = "udp://ordered1.i2p/announce";
	const std::string o2 = "udp://ordered2.i2p/announce";
	const std::string o3 = "udp://ordered3.i2p/announce";
	auto torrent = MakePolicyTorrent (0x102, { { o0, o1 }, { o2, o3 } });
	RegisterPolicyTrackers (*ordered, torrent);
	const auto s0 = *TrackerPolicyTestAccess::SlotFor (*ordered, o0);
	const auto s1 = *TrackerPolicyTestAccess::SlotFor (*ordered, o1);
	const auto s2 = *TrackerPolicyTestAccess::SlotFor (*ordered, o2);
	const auto s3 = *TrackerPolicyTestAccess::SlotFor (*ordered, o3);
	const auto tier0 = TrackerPolicyTestAccess::ActiveSlots (*ordered, torrent);
	assert (tier0.size () == 2 && tier0[0] != tier0[1]);
	assert (std::set<size_t> (tier0.begin (), tier0.end ()) == (std::set<size_t> { s0, s1 }));
	TrackerTierPolicy reference;
	reference.Reset ({ { s0, s1 }, { s2, s3 } }, FixedPolicySeed ());
	assert (reference.ActiveSlots () == tier0);

	// Due timer dispatch only touches the active tier.
	for (const auto slot : { s0, s1, s2, s3 }) TrackerPolicyTestAccess::SetNextTime (*torrent, slot, ts - 1);
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*ordered, torrent, ts, 0);
	assert (g_policyAnnounces.size () == 2);
	assert (AnnouncedSlots () == (std::set<size_t> { s0, s1 }));

	// One healthy tracker suppresses lower tiers even when a sibling
	// tracker in the same tier is failing.
	TrackerPolicyTestAccess::NoteSuccess (*ordered, torrent, tier0[0]);
	TrackerPolicyTestAccess::NoteFailure (*ordered, torrent, tier0[1]);
	assert (TrackerPolicyTestAccess::ActiveTier (*ordered, torrent) == 0);
	for (const auto slot : { s0, s1, s2, s3 }) TrackerPolicyTestAccess::SetNextTime (*torrent, slot, ts - 1);
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*ordered, torrent, ts, 0);
	assert (g_policyAnnounces.size () == 2);
	assert (AnnouncedSlots () == (std::set<size_t> { s0, s1 }));
	assert (g_policyAnnounces[0].first == tier0[0] && g_policyAnnounces[1].first == tier0[1]);

	// Failing the healthy tracker exhausts tier zero and advances once.
	TrackerPolicyTestAccess::NoteFailure (*ordered, torrent, tier0[0]);
	assert (TrackerPolicyTestAccess::ActiveTier (*ordered, torrent) == 1);
	const auto tier1 = TrackerPolicyTestAccess::ActiveSlots (*ordered, torrent);
	assert (std::set<size_t> (tier1.begin (), tier1.end ()) == (std::set<size_t> { s2, s3 }));
	assert (tier1 == reference.Tiers ().at (1).slots);
	for (const auto slot : { s0, s1, s2, s3 }) TrackerPolicyTestAccess::SetNextTime (*torrent, slot, ts - 1);
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*ordered, torrent, ts, 0);
	assert (g_policyAnnounces.size () == 2);
	assert (AnnouncedSlots () == (std::set<size_t> { s2, s3 }));

	// Exhausting the final explicit tier leaves no eligible tracker.
	TrackerPolicyTestAccess::NoteFailure (*ordered, torrent, tier1[0]);
	TrackerPolicyTestAccess::NoteFailure (*ordered, torrent, tier1[1]);
	assert (TrackerPolicyTestAccess::ActiveTier (*ordered, torrent) == 2);
	assert (TrackerPolicyTestAccess::ActiveSlots (*ordered, torrent).empty ());
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::Process (*ordered, torrent, ts, 0);
	assert (g_policyAnnounces.empty ());
	TrackerPolicyTestAccess::ClearTorrents (*ordered);
}

void TestOpenTrackersAndPrivatePolicy ()
{
	const std::string open = "udp://open.i2p/announce";
	const std::string explicitUrl = "udp://explicit.i2p/announce";

	// Default false: an explicit-tracker public torrent never contacts a
	// configured common tracker.
	auto closed = MakePolicyTunnel (TrackerPolicyMode::Flat, false, "open-closed");
	const int closedOpen = closed->AddTracker (open, true);
	assert (closedOpen == 0);
	TrackerPolicyTestAccess::SetDatagramReady (*closed, 0);
	auto closedTorrent = MakePolicyTorrent (0x201, { { explicitUrl } });
	RegisterPolicyTrackers (*closed, closedTorrent);
	const auto closedExplicit = *TrackerPolicyTestAccess::SlotFor (*closed, explicitUrl);
	assert (!TrackerPolicyTestAccess::IsTorrentTracker (*closed, 0, *closedTorrent));
	assert (TrackerPolicyTestAccess::IsTorrentTracker (*closed, closedExplicit, *closedTorrent));
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::RequestAll (*closed, closedTorrent, eTrackerAnnounceEventStarted);
	assert (AnnouncedSlots () == (std::set<size_t> { closedExplicit }));
	TrackerPolicyTestAccess::ClearTorrents (*closed);

	// Opt-in opentrackers=true includes common trackers for validated
	// public explicit-tracker torrents (flat announce-all).
	auto openFlat = MakePolicyTunnel (TrackerPolicyMode::Flat, true, "open-flat");
	assert (openFlat->AddTracker (open, true) == 0);
	TrackerPolicyTestAccess::SetDatagramReady (*openFlat, 0);
	auto openTorrent = MakePolicyTorrent (0x202, { { explicitUrl } });
	RegisterPolicyTrackers (*openFlat, openTorrent);
	const auto openExplicit = *TrackerPolicyTestAccess::SlotFor (*openFlat, explicitUrl);
	assert (TrackerPolicyTestAccess::IsTorrentTracker (*openFlat, 0, *openTorrent));
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::RequestAll (*openFlat, openTorrent, eTrackerAnnounceEventStarted);
	assert (AnnouncedSlots () == (std::set<size_t> { 0, openExplicit }));
	TrackerPolicyTestAccess::ClearTorrents (*openFlat);

	// An unresolved magnet has unknown privacy and never gains open
	// trackers even with the opt-in enabled.
	auto magnetOpen = MakePolicyTunnel (TrackerPolicyMode::Flat, true, "open-magnet");
	assert (magnetOpen->AddTracker (open, true) == 0);
	auto magnet = std::make_shared<Torrent> (MakeHash (0x203));
	assert (magnet->HasPeerID ());
	magnet->SetStopped (false);
	magnet->SetAnnounce (explicitUrl);
	TrackerPolicyTestAccess::RegisterTorrent (*magnetOpen, magnet);
	TrackerPolicyTestAccess::RegisterTrackers (*magnetOpen, *magnet, true);
	assert (!TrackerPolicyTestAccess::IsTorrentTracker (*magnetOpen, 0, *magnet));
	TrackerPolicyTestAccess::ClearTorrents (*magnetOpen);

	// Private torrents keep primary/first-tracker behavior and ignore
	// common/open trackers and extra announce-list tiers.
	auto privateTunnel = MakePolicyTunnel (TrackerPolicyMode::Ordered, true, "open-private");
	assert (privateTunnel->AddTracker (open, true) == 0);
	TrackerPolicyTestAccess::SetDatagramReady (*privateTunnel, 0);
	const std::string p0 = "udp://private0.i2p/announce";
	const std::string p1 = "udp://private1.i2p/announce";
	auto privateTorrent = MakePolicyTorrent (0x204, { { p0 }, { p1 } }, true);
	RegisterPolicyTrackers (*privateTunnel, privateTorrent);
	const auto p0Slot = *TrackerPolicyTestAccess::SlotFor (*privateTunnel, p0);
	const auto p1Slot = *TrackerPolicyTestAccess::SlotFor (*privateTunnel, p1);
	assert (!TrackerPolicyTestAccess::IsTorrentTracker (*privateTunnel, 0, *privateTorrent));
	assert (TrackerPolicyTestAccess::IsTorrentTracker (*privateTunnel, p0Slot, *privateTorrent));
	assert (!TrackerPolicyTestAccess::IsTorrentTracker (*privateTunnel, p1Slot, *privateTorrent));
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::RequestAll (*privateTunnel, privateTorrent, eTrackerAnnounceEventStarted);
	assert (AnnouncedSlots () == (std::set<size_t> { p0Slot }));
	TrackerPolicyTestAccess::ClearTorrents (*privateTunnel);

	// In ordered mode open/common trackers form the final fallback tier
	// after every explicit tier has exhausted.
	auto orderedOpen = MakePolicyTunnel (TrackerPolicyMode::Ordered, true, "open-ordered");
	assert (orderedOpen->AddTracker (open, true) == 0);
	TrackerPolicyTestAccess::SetDatagramReady (*orderedOpen, 0);
	const std::string q0 = "udp://q0.i2p/announce";
	const std::string q1 = "udp://q1.i2p/announce";
	const std::string q2 = "udp://q2.i2p/announce";
	auto orderedTorrent = MakePolicyTorrent (0x205, { { q0, q1 }, { q2 } });
	RegisterPolicyTrackers (*orderedOpen, orderedTorrent);
	const auto q0Slot = *TrackerPolicyTestAccess::SlotFor (*orderedOpen, q0);
	const auto q1Slot = *TrackerPolicyTestAccess::SlotFor (*orderedOpen, q1);
	const auto q2Slot = *TrackerPolicyTestAccess::SlotFor (*orderedOpen, q2);
	assert (TrackerPolicyTestAccess::TierCount (*orderedOpen, orderedTorrent) == 3);
	const auto orderedActive = TrackerPolicyTestAccess::ActiveSlots (*orderedOpen, orderedTorrent);
	assert (std::set<size_t> (orderedActive.begin (), orderedActive.end ()) == (std::set<size_t> { q0Slot, q1Slot }));
	TrackerPolicyTestAccess::NoteFailure (*orderedOpen, orderedTorrent, q0Slot);
	TrackerPolicyTestAccess::NoteFailure (*orderedOpen, orderedTorrent, q1Slot);
	assert (TrackerPolicyTestAccess::ActiveTier (*orderedOpen, orderedTorrent) == 1);
	assert (TrackerPolicyTestAccess::ActiveSlots (*orderedOpen, orderedTorrent) == std::vector<size_t> { q2Slot });
	TrackerPolicyTestAccess::NoteFailure (*orderedOpen, orderedTorrent, q2Slot);
	assert (TrackerPolicyTestAccess::ActiveTier (*orderedOpen, orderedTorrent) == 2);
	const auto openTier = TrackerPolicyTestAccess::ActiveSlots (*orderedOpen, orderedTorrent);
	assert (openTier == std::vector<size_t> { 0 });
	ResetPolicyAnnounces ();
	for (const auto slot : { q0Slot, q1Slot, q2Slot, size_t { 0 } })
		TrackerPolicyTestAccess::SetNextTime (*orderedTorrent, slot, 1'000'000'000ULL - 1);
	TrackerPolicyTestAccess::Process (*orderedOpen, orderedTorrent, 1'000'000'000ULL, 0);
	assert (AnnouncedSlots () == (std::set<size_t> { 0 }));
	TrackerPolicyTestAccess::ClearTorrents (*orderedOpen);
}

void TestTrackerPolicyResetLifecycle ()
{
	const std::string r0 = "udp://reset0.i2p/announce";
	const std::string r1 = "udp://reset1.i2p/announce";

	auto tunnel = MakePolicyTunnel (TrackerPolicyMode::Ordered, false, "policy-reset");
	auto torrent = MakePolicyTorrent (0x301, { { r0 }, { r1 } });
	RegisterPolicyTrackers (*tunnel, torrent);
	const auto s0 = TrackerPolicyTestAccess::SlotFor (*tunnel, r0);
	const auto s1 = TrackerPolicyTestAccess::SlotFor (*tunnel, r1);
	assert (s0 && s1 && s0 != s1);
	// Registration clears stale policy. Select the tier before reporting an outcome.
	assert (TrackerPolicyTestAccess::ActiveSlots (*tunnel, torrent) == std::vector<size_t> { *s0 });
	TrackerPolicyTestAccess::NoteFailure (*tunnel, torrent, *s0);
	assert (TrackerPolicyTestAccess::ActiveTier (*tunnel, torrent) == 1);
	assert (TrackerPolicyTestAccess::ActiveSlots (*tunnel, torrent) == std::vector<size_t> { *s1 });
	// Explicit stop resets ordered state; a later resume starts at tier 0.
	TrackerPolicyTestAccess::StopTorrent (*tunnel, torrent);
	auto & disk = tunnel->GetDiskIOService ();
	disk.restart ();
	while (disk.poll () != 0)
	{
	}
	assert (torrent->IsStopped ());
	assert (!TrackerPolicyTestAccess::HasPolicy (*tunnel, torrent->GetInfoHash ()));
	torrent->SetStopped (false);
	assert (TrackerPolicyTestAccess::ActiveTier (*tunnel, torrent) == 0);
	const auto resumedActive = TrackerPolicyTestAccess::ActiveSlots (*tunnel, torrent);
	assert (std::set<size_t> (resumedActive.begin (), resumedActive.end ()) == (std::set<size_t> { *s0 }));

	// Removal releases registry membership and drops ordered state.
	TrackerPolicyTestAccess::NoteFailure (*tunnel, torrent, *s0);
	assert (TrackerPolicyTestAccess::ActiveTier (*tunnel, torrent) == 1);
	TrackerPolicyTestAccess::ReleaseTrackers (*tunnel, *torrent);
	assert (!TrackerPolicyTestAccess::HasPolicy (*tunnel, torrent->GetInfoHash ()));
	TrackerPolicyTestAccess::ClearTorrents (*tunnel);

	// A parked tracker edit also discards any advanced tier state.
	auto editTunnel = MakePolicyTunnel (TrackerPolicyMode::Ordered, false, "policy-edit");
	const std::string e0 = "udp://edit0.i2p/announce";
	const std::string e1 = "udp://edit1.i2p/announce";
	auto editTorrent = MakePolicyTorrent (0x302, { { e0 }, { e1 } });
	editTorrent->SetStopped (true);
	TrackerPolicyTestAccess::RegisterTorrent (*editTunnel, editTorrent);
	TrackerPolicyTestAccess::RegisterTorrentID (*editTunnel, 1, editTorrent);
	TrackerPolicyTestAccess::SetAdminLoaded (*editTunnel, *editTorrent);
	TrackerPolicyTestAccess::RegisterTrackers (*editTunnel, *editTorrent, true);
	const auto e0Slot = *TrackerPolicyTestAccess::SlotFor (*editTunnel, e0);
	assert (TrackerPolicyTestAccess::ActiveSlots (*editTunnel, editTorrent) == std::vector<size_t> { e0Slot });
	TrackerPolicyTestAccess::NoteFailure (*editTunnel, editTorrent, e0Slot);
	assert (TrackerPolicyTestAccess::ActiveTier (*editTunnel, editTorrent) == 1);
	TorrentCommand command { TorrentCommandKind::AddTracker, 1, false, "udp://edit2.i2p/announce" };
	assert (TrackerPolicyTestAccess::EditTracker (*editTunnel, command).success);
	assert (!TrackerPolicyTestAccess::HasPolicy (*editTunnel, editTorrent->GetInfoHash ()));
	TrackerPolicyTestAccess::AbortEdit (*editTunnel);
	TrackerPolicyTestAccess::ClearTorrents (*editTunnel);
}

void TestOrderedTierDuplicatesAndBounds ()
{
	assert (MAX_NUM_TRACKERS == 512);
	assert (MAX_DHT_TRACKER_ADMIT_PEERS == 36);
	assert (MAX_DHT_TRACKER_ADMIT_PEERS <= MAX_DHT_PEERS_PER_TORRENT);

	// A repeated announce URL across tiers resolves to one slot and must
	// not be dispatched twice or appear in two policy tiers.
	auto tunnel = MakePolicyTunnel (TrackerPolicyMode::Ordered, false, "policy-dedup");
	const std::string d0 = "udp://dedup0.i2p/announce";
	const std::string d1 = "udp://dedup1.i2p/announce";
	const std::string d2 = "udp://dedup2.i2p/announce";
	auto torrent = MakePolicyTorrent (0x401, { { d0, d1 }, { d1, d2 } });
	RegisterPolicyTrackers (*tunnel, torrent);
	const auto s0 = *TrackerPolicyTestAccess::SlotFor (*tunnel, d0);
	const auto s1 = *TrackerPolicyTestAccess::SlotFor (*tunnel, d1);
	const auto s2 = *TrackerPolicyTestAccess::SlotFor (*tunnel, d2);
	assert (s1 < MAX_NUM_TRACKERS);
	assert (TrackerPolicyTestAccess::TierCount (*tunnel, torrent) == 2);
	auto tier0 = TrackerPolicyTestAccess::ActiveSlots (*tunnel, torrent);
	assert (std::set<size_t> (tier0.begin (), tier0.end ()) == (std::set<size_t> { s0, s1 }));
	TrackerPolicyTestAccess::NoteFailure (*tunnel, torrent, s0);
	TrackerPolicyTestAccess::NoteFailure (*tunnel, torrent, s1);
	assert (TrackerPolicyTestAccess::ActiveTier (*tunnel, torrent) == 1);
	auto tier1 = TrackerPolicyTestAccess::ActiveSlots (*tunnel, torrent);
	assert (tier1 == std::vector<size_t> { s2 });
	ResetPolicyAnnounces ();
	TrackerPolicyTestAccess::SetNextTime (*torrent, s0, 1);
	TrackerPolicyTestAccess::SetNextTime (*torrent, s1, 1);
	TrackerPolicyTestAccess::SetNextTime (*torrent, s2, 1);
	TrackerPolicyTestAccess::Process (*tunnel, torrent, 1'000'000'000ULL, 1'000'000'000ULL);
	assert (AnnouncedSlots () == (std::set<size_t> { s2 }));
	TrackerPolicyTestAccess::ClearTorrents (*tunnel);
}

} // namespace

int main ()
{
	TestAdvertisedIntervalFloor ();
	TestTrackerInitialRequestVariance ();
	TestSilentTrackerKeepsFailureLadder ();
	TestSlotReuseAndReferenceCounting ();
	TestCommonSlotsAreNeverRecycled ();
	TestRegistryExhaustion ();
	TestTrackerRegistryApi ();
	TestInflightAdmission ();
	TestInflightAuthorityAfterReuse ();
	TestTrackerEndpointDefaults ();
	TestPrivateInfoHashSet ();
	TestDHTPrivacyApi ();
	TestTrackerPolicyParsingAndPureTiers ();
	TestFlatAndOrderedDispatch ();
	TestOpenTrackersAndPrivatePolicy ();
	TestTrackerPolicyResetLifecycle ();
	TestOrderedTierDuplicatesAndBounds ();
	return 0;
}

#else

int main ()
{
	return 0;
}

#endif

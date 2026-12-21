/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test timestamp offset.
 *
 * Concurrent readers and writers of the global NTP time offset must not
 * race; balanced AdjustTimeOffset calls must cancel and epoch getters
 * must remain valid and monotonic. Intended for TSan.
 *
 */

#include <atomic>
#include <cassert>
#include <limits>
#include <string_view>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

#include "Timestamp.h"

namespace
{
void CheckClockSnapshot ()
{
	using namespace i2p::util;
	constexpr int64_t maxOffset = static_cast<int64_t> (ProtocolClock::MaxSeconds) * 1000;
	assert (ClockDiagnostics::MaxOffsetMs == maxOffset);
	assert (ClockDiagnostics::MaxConsensusAgeSeconds == 96 * 3600);

	ClockStatus status;
	auto snapshot = SnapshotClockDiagnostics (status, 0);
	assert (!snapshot.synchronized && !snapshot.consensus);
	assert (snapshot.appliedMs == 0 && snapshot.targetMs == 0 && snapshot.consensusAgeSeconds == 0);
	snapshot = SnapshotClockDiagnostics (status, 60000);
	assert (!snapshot.synchronized && !snapshot.consensus && snapshot.consensusAgeSeconds == 0);

	// A non-synchronized state stays unknown even if fields are nonzero.
	status.appliedMs = 5000;
	status.targetMs = -5000;
	status.consensusMs = 10;
	snapshot = SnapshotClockDiagnostics (status, 70000);
	assert (!snapshot.synchronized && !snapshot.consensus);
	assert (snapshot.appliedMs == 0 && snapshot.targetMs == 0 && snapshot.consensusAgeSeconds == 0);

	// Synchronized negative/positive offsets and monotonic age.
	status = { };
	status.synchronized = true;
	status.appliedMs = -1500;
	status.targetMs = 2500;
	status.consensusMs = 1000;
	snapshot = SnapshotClockDiagnostics (status, 61000);
	assert (snapshot.synchronized && snapshot.consensus);
	assert (snapshot.appliedMs == -1500 && snapshot.targetMs == 2500);
	assert (snapshot.consensusAgeSeconds == 60);
	// A consensus timestamp in the future is not a valid age.
	snapshot = SnapshotClockDiagnostics (status, 500);
	assert (snapshot.synchronized && !snapshot.consensus && snapshot.consensusAgeSeconds == 0);
	// Mixed applied/target values without consensus still report offsets.
	status.consensusMs.reset ();
	snapshot = SnapshotClockDiagnostics (status, 61000);
	assert (snapshot.synchronized && !snapshot.consensus && snapshot.consensusAgeSeconds == 0);
	assert (snapshot.appliedMs == -1500 && snapshot.targetMs == 2500);

	// Extreme values clamp; the age saturates at its documented bound.
	status.appliedMs = std::numeric_limits<int64_t>::min ();
	status.targetMs = std::numeric_limits<int64_t>::max ();
	status.consensusMs = 0;
	snapshot = SnapshotClockDiagnostics (status, std::numeric_limits<uint64_t>::max ());
	assert (snapshot.synchronized && snapshot.consensus);
	assert (snapshot.appliedMs == -maxOffset && snapshot.targetMs == maxOffset);
	assert (snapshot.consensusAgeSeconds == ClockDiagnostics::MaxConsensusAgeSeconds);
	status.appliedMs = std::numeric_limits<int64_t>::max ();
	status.targetMs = std::numeric_limits<int64_t>::min ();
	status.consensusMs = 100;
	snapshot = SnapshotClockDiagnostics (status, 100);
	assert (snapshot.appliedMs == maxOffset && snapshot.targetMs == -maxOffset);
	assert (snapshot.consensus && snapshot.consensusAgeSeconds == 0);
}

void CheckSlew ()
{
	using namespace i2p::util;
	using Source = ProtocolClock::Reference;
	ProtocolClock clock;
	constexpr uint64_t wall = 86400000 - 500;
	assert (clock.Set (Source::System, 1, wall, 0));
	assert (clock.Status ().HasRecentConsensus (0));
	assert (clock.Status ().HasRecentConsensus (72 * 3600000ULL));
	assert (!clock.Status ().HasRecentConsensus (96 * 3600000ULL));
	auto initial = clock.Read (wall, 0);
	assert (initial == wall + 1000 && initial / 60000 == 1440 && initial / 3600000 == 24);
	char date[9] { };
	GetDateString (initial / 1000, date);
	assert (std::string_view (date) == "19700102");
	assert (clock.Set (Source::System, 0, wall, 0));
	assert (clock.Read (wall + 24, 24) == initial + 24);
	assert (clock.Read (wall + 25, 25) == initial + 24);
	assert (clock.Read (wall + 25, 50) == initial + 24);
	assert (clock.Read (wall + 25000, 25000) == wall + 25000);
	assert (clock.Status ().appliedMs == 0);
	assert (clock.Set (Source::Applied, 2, wall + 25000, 25000));
	assert (clock.Set (Source::Applied, 2, wall + 25000, 25000));
	assert (clock.Status ().targetMs == 2000);
	assert (clock.Read (wall + 1000000, 1000000) == wall + 1000000);
	assert (clock.Read (wall + 1000025, 1000025) == wall + 1000026);
	// A system jump does not create unearned progress.
	assert (clock.Read (wall, 1000050) == wall + 1);
	assert (clock.Read (wall + 50000, 1050050) == wall + 52000);

	ProtocolClock live;
	live.Seal ();
	assert (!live.Set (Source::System, 601, wall, 0));
	assert (!live.Status ().HasRecentConsensus (0));
	assert (live.Set (Source::System, -1, wall, 0));
	assert (live.Read (wall, 0) == wall);
	assert (!live.Set (Source::Target, std::numeric_limits<int64_t>::min (), wall, 0));
	assert (!live.Set (Source::System, std::numeric_limits<int64_t>::max (), wall, 0));
	assert (live.Status ().targetMs == -1000);
	ProtocolClock relative;
	assert (relative.Set (Source::Target, 0, wall, 0));
	assert (!relative.Status ().HasRecentConsensus (0));
	assert (relative.Set (Source::Applied, 0, wall, 1));
	assert (!relative.Status ().HasRecentConsensus (0));
	assert (relative.Status ().HasRecentConsensus (1));
	uint64_t last = wall;
	for (uint64_t elapsed = 1; elapsed <= 25000; ++elapsed)
	{
		auto next = live.Read (wall + elapsed, elapsed);
		assert (next >= last);
		last = next;
	}
	assert (last == wall + 24000);
	assert (live.Read (0, 25001) == 0);
	NTPOffsetAgreement agreement;
	assert (!agreement.Add (std::numeric_limits<int64_t>::min (), 0));
	assert (agreement.GetSampleCount () == 0);
}
}

int main ()
{
	using namespace i2p::util;

	CheckClockSnapshot ();
	CheckSlew ();
	const uint64_t before = GetSecondsSinceEpoch ();
	const uint64_t beforeMs = GetMillisecondsSinceEpoch ();

	constexpr int NUM_THREADS = 8;
	constexpr int ITERATIONS = 4000;
	std::atomic<bool> start { false };
	std::atomic<bool> failed { false };
	std::vector<std::thread> threads;

	for (int t = 0; t < NUM_THREADS; t++)
	{
		threads.emplace_back (
			[&] ()
			{
				while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
				for (int i = 0; i < ITERATIONS; i++)
				{
					AdjustTimeOffset (1);
					auto seconds = GetSecondsSinceEpoch ();
					auto minutes = GetMinutesSinceEpoch ();
					auto hours = GetHoursSinceEpoch ();
					auto millis = GetMillisecondsSinceEpoch ();
					if (seconds == 0 || minutes == 0 || hours == 0 || millis == 0)
						failed.store (true, std::memory_order_relaxed);
					AdjustTimeOffset (-1);
				}
			});
	}

	const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (30);
	start.store (true, std::memory_order_release);
	for (auto & thread : threads) thread.join ();

	if (std::chrono::steady_clock::now () > deadline)
	{
		std::cerr << "timestamp offset test timed out" << std::endl;
		return 2;
	}

	const int64_t drift = static_cast<int64_t> (GetSecondsSinceEpoch ()) - static_cast<int64_t> (before);
	// The balanced adjustments must cancel. Allow a small clock jump while
	// the test runs, but not a leaked accumulation of ITERATIONS
	// increments.
	if (drift < -5 || drift > 5)
	{
		std::cerr << "time offset leaked: drift=" << drift << " seconds" << std::endl;
		return 1;
	}

	if (GetMillisecondsSinceEpoch () < beforeMs)
	{
		std::cerr << "millisecond epoch moved backwards" << std::endl;
		return 1;
	}

	assert (GetClockStatus ().targetMs == 0);
	return failed.load (std::memory_order_relaxed) ? 1 : 0;
}

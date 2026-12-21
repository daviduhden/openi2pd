/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: netDb stopped-message admission regression.
 *
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include "I2NPProtocol.h"
#include "NetDb.hpp"

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static void OpenAdmission (NetDb & database)
	{
		std::lock_guard lock (database.m_QueueAdmissionMutex);
		database.m_AcceptMessages = true;
	}
	static bool LookupThrottled (NetDb & database, const IdentHash & hash)
	{
		return database.ShouldThrottleLookup (hash, 1);
	}
	static bool FloodThrottled (NetDb & database, const IdentHash & hash)
	{
		return database.ShouldThrottleFlood (hash);
	}
	static size_t QueueSize (NetDb & database) { return database.m_Queue.GetSize (); }
};
}

namespace
{
void TestMessageBatchBound ()
{
	using Batch = i2p::data::NetDbMessageBatch;
	static_assert (Batch::MAX_MESSAGES == 64, "netDb batch must stay bounded");
	static_assert (Batch::MAX_DURATION == std::chrono::milliseconds (20), "netDb pass must stay bounded");
	const auto start = Batch::Clock::now ();

	// Even after a long delay, a pass admits at least one message.
	Batch count (start);
	assert (count.Count () == 0);
	assert (count.CanContinue (start + std::chrono::milliseconds (100)));
	for (size_t i = 0; i < Batch::MAX_MESSAGES; ++i)
	{
		assert (count.CanContinue (start));
		count.Record ();
	}
	assert (count.Count () == Batch::MAX_MESSAGES);
	assert (!count.CanContinue (start));

	// The elapsed budget stops a pass before the message ceiling.
	Batch timed (start);
	timed.Record ();
	assert (timed.CanContinue (start + std::chrono::milliseconds (19)));
	assert (!timed.CanContinue (start + std::chrono::milliseconds (20)));
	assert (!timed.CanContinue (start + std::chrono::milliseconds (21)));

	// A new pass starts fresh after maintenance.
	Batch next (start + std::chrono::milliseconds (20));
	assert (next.Count () == 0);
	assert (next.CanContinue (start + std::chrono::milliseconds (20)));
}
}

int main ()
{
	TestMessageBatchBound ();
	// The fixture opens admission with a paused worker: real Post/Stop
	// code is exercised without starting storage, router context,
	// transports or reseed.
	using Access = i2p::data::NetDbLifecycleTestAccess;
	i2p::data::NetDb database;
	auto message = i2p::NewI2NPMessage ();
	message->FillI2NPMessageHeader (i2p::eI2NPDatabaseStore, 1);
	database.PostI2NPMsg (message);
	assert (message.use_count () == 1);

	i2p::data::IdentHash hash;
	hash.Fill (0x42);
	// The fixture never marks the router as a floodfill, so the Java
	// non-floodfill lookup budget applies.
	for (uint32_t i = 0; i < i2p::data::NETDB_LOOKUP_THROTTLE_NON_FLOODFILL; ++i)
		assert (!Access::LookupThrottled (database, hash));
	assert (Access::LookupThrottled (database, hash));
	for (int i = 0; i < 3; ++i) assert (!Access::FloodThrottled (database, hash));
	assert (Access::FloodThrottled (database, hash));

	{
		Access::OpenAdmission (database);
		auto lookup = i2p::NewI2NPShortMessage ();
		lookup->FillI2NPMessageHeader (i2p::eI2NPDatabaseLookup, 2);
		database.PostI2NPMsg (lookup);
		assert (Access::QueueSize (database) == 1);
		// Fill with stores to avoid timing assumptions about the
		// worker delay policy, then probe the reserved tail.
		for (size_t i = 1; i < i2p::data::NETDB_LOOKUP_QUEUE_LIMIT; ++i) database.PostI2NPMsg (message);
		database.PostI2NPMsg (lookup);
		assert (Access::QueueSize (database) == i2p::data::NETDB_LOOKUP_QUEUE_LIMIT);
		database.PostI2NPMsg (message);
		assert (Access::QueueSize (database) == i2p::data::NETDB_LOOKUP_QUEUE_LIMIT + 1);
		database.Stop ();
		assert (lookup.use_count () == 1 && message.use_count () == 1);
	}

	// Bounded admission: a burst larger than the cap is partially rejected
	// and Stop() drains whatever was accepted. No worker is started.
	{
		Access::OpenAdmission (database);
		for (size_t i = 0; i < i2p::data::NETDB_MAX_QUEUED_MESSAGES + 100; ++i) database.PostI2NPMsg (message);
		assert (Access::QueueSize (database) == i2p::data::NETDB_MAX_QUEUED_MESSAGES);
		database.Stop ();
		assert (message.use_count () == 1);
	}

	for (int round = 0; round < 4; ++round)
	{
		Access::OpenAdmission (database);
		database.PostI2NPMsg (message);
		assert (message.use_count () == 2);
		std::atomic<bool> ready { false };
		std::vector<std::jthread> producers;
		for (int n = 0; n < 4; ++n)
			producers.emplace_back (
				[&]
				{
					while (!ready.load (std::memory_order_acquire)) std::this_thread::yield ();
					for (int i = 0; i < 1000; ++i) database.PostI2NPMsg (message);
				});
		ready.store (true, std::memory_order_release);
		database.Stop ();
		producers.clear ();
		// Neither an accepted backlog nor a post after the drain may survive.
		database.PostI2NPMsg (message);
		assert (message.use_count () == 1);
	}
	assert (!Access::LookupThrottled (database, hash));
	assert (!Access::FloodThrottled (database, hash));
	return 0;
}

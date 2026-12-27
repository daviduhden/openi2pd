/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test daemon initialization rollback.
 *
 * Exercises the same phase ledger used by Daemon_Singleton::init with
 * injected acquisition and cleanup operations.
 *
 */

#include <array>
#include <atomic>
#include <thread>
#include <cassert>
#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "daemon/DaemonInit.h"
#include "daemon/ProgressMonitor.h"
#include "MemoryPressure.h"
#include "util.h"
#include "SupervisedRestart.h"

using i2p::util::DaemonInitPhase;
using i2p::util::DaemonInitTransaction;

static void CheckPressureCache ()
{
	using namespace i2p::util;
	struct alignas (64) Cell
	{
		explicit Cell (bool fail = false)
		{
			if (fail) throw std::runtime_error ("pool fault");
		}
		uint64_t marker = 17;
	};
	struct Cache : MemoryPool<Cell>
	{
		size_t Count () const { return this->CachedSize (); }
	};
	Cache cache;
	auto & state = RouterMemoryPressure ();
	state.Reset ();
	auto active = cache.AcquireUnique ();
	std::array<Cell *, 70> freeList { };
	for (auto & slot : freeList) slot = cache.Acquire ();
	for (auto slot : freeList) cache.Release (slot);
	assert (cache.Count () == freeList.size ());
	state.Observe (MemoryPressure::Elevated, true);
	cache.Release (cache.Acquire ());
	assert (!cache.Count () && active->marker == 17);
	cache.Release (cache.Acquire ());
	assert (cache.Count () == 1);
	state.Observe (MemoryPressure::Critical, true);
	cache.Release (cache.Acquire ());
	assert (!cache.Count () && active->marker == 17);
	state.Reset ();
	MemoryPoolMt<Cell> shared;
	shared.ReleaseMt (shared.AcquireMt ());
	bool threw = false;
	try
	{
		shared.ReleaseMt (shared.AcquireMt (true));
	}
	catch (const std::runtime_error &)
	{
		threw = true;
	}
	assert (threw && shared.AcquireSharedMt ()->marker == 17);
}

static void CheckPoolOutlivesPoolOwner ()
{
	using namespace i2p::util;
	struct Tracked
	{
		int * destroyed;
		uint64_t marker = 23;
		explicit Tracked (int * count = nullptr, bool fail = false)
			: destroyed (count)
		{
			if (fail) throw std::runtime_error ("pool fault");
		}
		~Tracked ()
		{
			if (destroyed) ++*destroyed;
		}
	};
	int destroyed = 0;
	std::shared_ptr<Tracked> shared;
	auto unique = [&] ()
	{
		MemoryPool<Tracked> pool;
		shared = pool.AcquireShared (&destroyed);
		auto owned = pool.AcquireUnique (&destroyed);
		assert (shared && owned && shared->marker == 23 && owned->marker == 23);
		// A cached free slot is cleaned by pool destruction; deferred
		// owners still release into the shared state afterwards.
		auto extra = pool.Acquire ();
		pool.Release (extra);
		return owned;
	}();
	assert (destroyed == 0 && shared && unique);
	shared.reset ();
	assert (destroyed == 1);
	unique.reset ();
	assert (destroyed == 2);

	std::shared_ptr<Tracked> sharedMt;
	{
		MemoryPoolMt<Tracked> pool;
		sharedMt = pool.AcquireSharedMt (&destroyed);
		pool.ReleaseMt (pool.AcquireMt ());
	}
	assert (sharedMt && sharedMt->marker == 23 && destroyed == 2);
	std::thread release ([owner = std::move (sharedMt)] () mutable { owner.reset (); });
	release.join ();
	assert (destroyed == 3);
}

static void CheckMemoryPressure ()
{
	using Pressure = i2p::util::MemoryPressure;
	static_assert (Pressure::Occupancy (74, 100) == Pressure::Normal);
	static_assert (Pressure::Occupancy (75, 100) == Pressure::Elevated);
	static_assert (Pressure::Occupancy (90, 100) == Pressure::Critical);
	Pressure state;
	state.Warn ();
	state.Observe (Pressure::Normal, false);
	assert (state.Current () == Pressure::Critical);
	for (int i = 0; i < 4; ++i) state.Observe (Pressure::Normal, true);
	state.Observe (Pressure::Normal, false);
	assert (state.Current () == Pressure::Critical);
	for (int i = 0; i < 5; ++i) state.Observe (Pressure::Normal, true);
	assert (state.Current () == Pressure::Elevated);
	for (int i = 0; i < 5; ++i) state.Observe (Pressure::Normal, true);
	assert (state.Current () == Pressure::Normal);

	std::atomic<unsigned> winners { 0 };
	auto fail = [&]
	{
		try
		{
			throw std::bad_alloc ();
		}
		catch (const std::bad_alloc &)
		{
			if (state.AllocationFailed ()) ++winners;
		}
	};
	{
		std::jthread a (fail), b (fail);
		for (int i = 0; i < 32; ++i) state.Observe (Pressure::Normal, true);
	}
	assert (state.Current () == Pressure::Emergency && winners == 1);
	state.Reset ();
	assert (state.Current () == Pressure::Normal);
}

static void CheckRestart ()
{
	using Restart = i2p::util::SupervisedRestart;
	constexpr auto invocation = "0123456789abcdef0123456789abcdef";
	assert (Restart::SystemdContract (true, true, "systemd-v1", invocation));
	assert (!Restart::SystemdContract (true, false, "systemd-v1", invocation));
	assert (!Restart::SystemdContract (false, true, "systemd-v1", invocation));
	assert (!Restart::SystemdContract (true, true, "systemd-v1", ""));
	assert (!Restart::SystemdContract (true, true, "", invocation));
	Restart disabled;
	assert (!disabled.Arm ("1"));
	Restart active;
	active.Enable (0);
	assert (!active.Arm ("0"));
	active.PublishReady ();
	assert (!active.Arm ("1"));
	assert (active.Arm ("0"));
	assert (!active.Arm ("0"));
	active.Cancel ();
	active.Drained ();
	assert (active.Get () == Restart::State::Ready);
	assert (active.Arm ("0"));
	active.Drained ();
	assert (active.Consume (true));
	assert (!active.Consume (true));
	Restart next;
	next.Enable (1);
	next.PublishReady ();
	assert (!next.Arm ("0"));
	assert (next.Arm ("1"));
	next.Drained ();
	next.Stop ();
	assert (!next.Consume (true));
	Restart failed;
	failed.Enable (2);
	failed.PublishReady ();
	assert (failed.Arm ("2"));
	failed.Drained ();
	assert (!failed.Consume (false));
	assert (!failed.Consume (true));
	Restart interrupted;
	interrupted.Enable (3);
	interrupted.Stop ();
	interrupted.PublishReady ();
	assert (interrupted.Get () == Restart::State::Stopped);
	assert (!interrupted.Arm ("3"));
	assert (!interrupted.Consume (true));
}

int main ()
{
	CheckRestart ();
	CheckMemoryPressure ();
	CheckPressureCache ();
	CheckPoolOutlivesPoolOwner ();
	using Probe = i2p::util::ProgressProbe;
	Probe observed;
	std::vector<std::function<void ()>> pending;
	auto submit = [&] (auto receipt) { pending.emplace_back (std::move (receipt)); };
	Probe::Clock::time_point now { };
	auto observe = [&] (int seconds)
	{
		now += std::chrono::seconds (seconds);
		return observed.Observe (now, submit);
	};
	assert (observe (0) == Probe::State::Waiting);
	assert (observe (5) == Probe::State::Waiting);
	assert (observe (5) == Probe::State::Late);
	assert (observe (90) == Probe::State::Waiting); // suspend
	for (int i = 0; i < 5; ++i) observe (5);
	assert (observe (5) == Probe::State::Stalled && pending.size () == 1);
	pending.front () ();
	assert (observe (1) == Probe::State::Waiting && pending.size () == 2);
	observed = Probe { };
	assert (observe (1) == Probe::State::Waiting && pending.size () == 3);
	pending[1]();
	assert (observe (1) == Probe::State::Waiting && pending.size () == 3);
	pending.back () ();
	assert (
		observed.Observe (now, [] (auto) { throw std::runtime_error ("submission"); }) == Probe::State::Unavailable);
	std::vector<DaemonInitPhase> released;
	int loggingResources = 0;
	int cryptoResources = 0;
	int storageResources = 0;
	int dataStorageResources = 0;
	int contextResources = 0;

	const auto failedAttempt = [&] (bool throwAfterContext, bool throwDuringCleanup)
	{
		DaemonInitTransaction transaction (
			[&] (DaemonInitPhase phase)
			{
				released.push_back (phase);
				switch (phase)
				{
				case DaemonInitPhase::Logging: --loggingResources; break;
				case DaemonInitPhase::RouterContext: --contextResources; break;
				case DaemonInitPhase::RouterStorage:
					--storageResources;
					if (throwDuringCleanup) throw std::runtime_error ("injected cleanup failure");
					break;
				case DaemonInitPhase::DataStorage: --dataStorageResources; break;
				case DaemonInitPhase::Crypto: --cryptoResources; break;
				}
			});
		transaction.Run (DaemonInitPhase::Logging, [&] { ++loggingResources; });
		transaction.Run (DaemonInitPhase::Crypto, [&] { ++cryptoResources; });
		transaction.Run (DaemonInitPhase::RouterStorage, [&] { ++storageResources; });
		transaction.Run (DaemonInitPhase::DataStorage, [&] { ++dataStorageResources; });
		transaction.Run (DaemonInitPhase::RouterContext, [&] { ++contextResources; });
		if (throwAfterContext) throw std::runtime_error ("injected init failure");
		return false;
	};

	const bool reportedFailure = failedAttempt (false, false);
	assert (!reportedFailure);
	assert (loggingResources == 0 && cryptoResources == 0 && storageResources == 0 && dataStorageResources == 0
		&& contextResources == 0);
	assert (released.size () == 5);
	assert (released[0] == DaemonInitPhase::RouterContext);
	assert (released[1] == DaemonInitPhase::DataStorage);
	assert (released[2] == DaemonInitPhase::RouterStorage);
	assert (released[3] == DaemonInitPhase::Crypto);
	assert (released[4] == DaemonInitPhase::Logging);

	released.clear ();
	bool originalErrorPreserved = false;
	try
	{
		(void)failedAttempt (true, true);
	}
	catch (const std::runtime_error & error)
	{
		originalErrorPreserved = std::string (error.what ()) == "injected init failure";
	}
	assert (originalErrorPreserved);
	assert (loggingResources == 0 && cryptoResources == 0 && storageResources == 0 && dataStorageResources == 0
		&& contextResources == 0);
	assert (released.size () == 5);
	assert (released[0] == DaemonInitPhase::RouterContext);
	assert (released[1] == DaemonInitPhase::DataStorage);
	assert (released[2] == DaemonInitPhase::RouterStorage);
	assert (released[3] == DaemonInitPhase::Crypto);
	assert (released[4] == DaemonInitPhase::Logging);

	// The unsupported isolated-storage path returns false before the
	// router context phase begins; only phases already acquired are
	// unwound.
	released.clear ();
	const auto unsupportedStorageFailure = [&] ()
	{
		DaemonInitTransaction transaction ([&] (DaemonInitPhase phase) { released.push_back (phase); });
		transaction.Run (DaemonInitPhase::Logging, [] { });
		transaction.Run (DaemonInitPhase::Crypto, [] { });
		return transaction.Run (DaemonInitPhase::RouterStorage, [] { return false; });
	};
	const bool unsupportedStorageStarted = unsupportedStorageFailure ();
	assert (!unsupportedStorageStarted);
	assert (released.size () == 3);
	assert (released[0] == DaemonInitPhase::RouterStorage);
	assert (released[1] == DaemonInitPhase::Crypto);
	assert (released[2] == DaemonInitPhase::Logging);

	// A clean retry commits the same acquired phases without invoking
	// rollback.
	released.clear ();
	{
		DaemonInitTransaction transaction ([&] (DaemonInitPhase phase) { released.push_back (phase); });
		transaction.Run (DaemonInitPhase::Logging, [] { });
		transaction.Run (DaemonInitPhase::Crypto, [] { });
		transaction.Run (DaemonInitPhase::RouterStorage, [] { });
		transaction.Run (DaemonInitPhase::DataStorage, [] { });
		transaction.Run (DaemonInitPhase::RouterContext, [] { });
		transaction.Commit ();
	}
	assert (released.empty ());
	return 0;
}

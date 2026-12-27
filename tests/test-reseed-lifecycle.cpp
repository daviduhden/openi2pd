/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: reseed job lifecycle regression.
 *
 * The owned reseed job must be single-flight, non-blocking for the
 * caller and cancellable by NetDb::Stop() through its stop token, so an
 * administrative reseed can never freeze an admin/Android thread for
 * minutes. An injected fetcher waits for cancellation for at most 3 s
 * and no socket is opened.
 *
 */

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <boost/program_options/variables_map.hpp>

#include "Config.h"
#include "NetDb.hpp"
#include "Reseed.h"
#include "util.h"

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static bool Admit (NetDb & db)
	{
		std::lock_guard delivery (db.m_ReseedDeliveryMutex);
		return db.AdmitReseedDelivery ();
	}
	static constexpr uint64_t wall = 100ULL * 24 * 60 * 60 * 1000;
	static constexpr uint64_t old = wall - 60ULL * 24 * 60 * 60 * 1000;
	static void Arm (NetDb & db, uint64_t previous = old)
	{
		std::lock_guard lock (db.m_ReseedMutex);
		db.m_Bootstrap.store (NetDb::BootstrapPhase::Ready);
		db.m_PriorPublicationMs = previous;
		db.m_DowntimeStart = 100;
	}
	static void Tick (NetDb & db, uint64_t elapsed, bool recovered = false, bool permitted = true,
		FloodfillHealth::Clock clock = FloodfillHealth::Clock::Healthy)
	{
		db.AssessDowntime (100 + elapsed, wall, recovered, permitted, clock);
	}
};
}

namespace
{
using namespace i2p;
using namespace i2p::data;

// Wait for a predicate with a bounded, CI-friendly budget instead of a
// fixed sleep. Returns false on timeout.
template <typename Predicate> bool WaitFor (Predicate predicate, std::chrono::milliseconds budget)
{
	const auto deadline = std::chrono::steady_clock::now () + budget;
	while (std::chrono::steady_clock::now () < deadline)
	{
		if (predicate ()) return true;
		std::this_thread::sleep_for (std::chrono::milliseconds (2));
	}
	return predicate ();
}

void SetConfigValue (const std::string & name, const bool value)
{
	i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false));
}
}

int main ()
{
	using namespace i2p;
	using namespace i2p::data;

	// A stalled fetch that only returns when the stop token is requested
	// or the short bounded wait elapsed. No long sleep, no socket, no live
	// server.
	std::mutex mutex;
	std::condition_variable cv;
	std::atomic<bool> tokenObserved { false };
	std::atomic<int> fetchCount { 0 };

	ReseedTestHooks hooks;
	hooks.overrideSources = true;
	hooks.sources = { "https://reseed.invalid/" };
	hooks.nowMs = [] { return i2p::util::GetMillisecondsSinceEpoch (); };
	hooks.fetch = [&] (const std::string & url, const std::stop_token & token)
	{
		assert (url.find ("i2pseeds.su3") != std::string::npos);
		std::stop_callback notify (token,
			[&]
			{
				std::lock_guard guard (mutex);
				cv.notify_all ();
			});
		fetchCount.fetch_add (1, std::memory_order_relaxed);
		std::unique_lock<std::mutex> lock (mutex);
		cv.wait_for (lock, std::chrono::seconds (3), [&token] { return token.stop_requested (); });
		tokenObserved.store (token.stop_requested (), std::memory_order_relaxed);
		return std::string { };
	};

	{
		NetDb local;
		local.SetReseedTestHooks (hooks);
		assert (!local.RequestLocalReseed (ReseedSource::Document, { }));
		assert (!local.RequestLocalReseed (ReseedSource::Inbox, "other"));
		assert (local.RequestLocalReseed (ReseedSource::Document, "bad"));
		assert (WaitFor ([&] { return !local.IsReseeding (); }, std::chrono::seconds (2)));
		const auto state = local.GetReseedState ();
		assert (state.source == ReseedSource::Document && state.phase == ReseedPhase::Failed);
		assert (!state.imported && state.lastError == "protocol" && !fetchCount.load ());
		local.Stop ();
		assert (!local.RequestLocalReseed (ReseedSource::Document, "bad"));
	}

	NetDb database;
	database.SetReseedTestHooks (hooks);
	{
		auto local = std::make_unique<NetDb> ();
		std::atomic<unsigned> entered { 0 };
		ReseedTestHooks blocked;
		blocked.beforeImport = [&] (const std::stop_token & token)
		{
			++entered;
			assert (WaitFor ([&] { return token.stop_requested (); }, std::chrono::seconds (5)));
		};
		local->SetReseedTestHooks (blocked);
		std::string previous;
		for (unsigned round = 1; round <= 2; ++round)
		{
			assert (local->RequestLocalReseed (ReseedSource::Document, "bad"));
			assert (WaitFor ([&] { return entered.load () == round; }, std::chrono::seconds (2)));
			const auto ticket = local->GetReseedState ().request;
			assert (ticket.size () == 32 && !local->CancelReseed (previous));
			assert (local->CancelReseed (ticket));
			assert (!NetDbLifecycleTestAccess::Admit (*local));
			assert (!local->CancelReseed (ticket));
			assert (WaitFor ([&] { return !local->IsReseeding (); }, std::chrono::seconds (2)));
			const auto state = local->GetReseedState ();
			assert (state.request.empty () && state.lastError == "cancelled" && state.imported == 0);
			previous = ticket;
		}
		assert (local->RequestLocalReseed (ReseedSource::Inbox));
		assert (WaitFor ([&] { return entered.load () == 3; }, std::chrono::seconds (2)));
		const auto committed = local->GetReseedState ().request;
		assert (committed.size () == 32 && NetDbLifecycleTestAccess::Admit (*local));
		assert (!local->CancelReseed (committed));
		local->Stop ();
	}

	assert (!database.IsReseeding ());
	assert (database.GetReseedState ().phase == ReseedPhase::Idle);

	// The first request starts the owned job and returns immediately; a
	// second request while it runs is refused instead of queued.
	{
		const auto start = std::chrono::steady_clock::now ();
		database.Reseed ();
		assert (database.GetBootstrapPhase () == NetDb::BootstrapPhase::Fetching);
		const auto elapsed = std::chrono::steady_clock::now () - start;
		assert (elapsed < std::chrono::seconds (1));
	}
	assert (database.IsReseeding ());
	assert (!database.RequestReseed ());
	assert (!database.RequestLocalReseed (ReseedSource::Inbox, { }));
	{
		const auto state = database.GetReseedState ();
		assert (state.phase == ReseedPhase::Running);
		assert (state.enabled);
		assert (state.attempts == 1);
		assert (state.succeeded == 0);
		assert (state.lastError.empty ());
		assert (state.lastAttemptMs > 0);
	}

	// The state surface is readable while the job runs and never waits for
	// it.
	{
		const auto start = std::chrono::steady_clock::now ();
		const auto state = database.GetReseedState ();
		assert (std::chrono::steady_clock::now () - start < std::chrono::seconds (1));
		assert (state.phase == ReseedPhase::Running);
	}

	// Let the stalled fetch actually start so cancellation is exercised on
	// an in-flight phase, not only before it.
	{
		const bool started
			= WaitFor ([&] { return fetchCount.load (std::memory_order_relaxed) > 0; }, std::chrono::seconds (2));
		assert (started);
	}

	// Stop() must cancel and join the job within a bounded time, and the
	// fetch must have observed the stop token.
	{
		const auto start = std::chrono::steady_clock::now ();
		database.Stop ();
		const auto elapsed = std::chrono::steady_clock::now () - start;
		assert (elapsed < std::chrono::seconds (5));
	}
	assert (!database.IsReseeding ());
	assert (fetchCount.load (std::memory_order_relaxed) >= 1);
	assert (tokenObserved.load (std::memory_order_relaxed));
	assert (database.GetBootstrapPhase () == NetDb::BootstrapPhase::Stopped);
	assert (!database.RequestReseed ());
	{
		const auto state = database.GetReseedState ();
		assert (state.phase == ReseedPhase::Idle);
		assert (state.enabled);
		assert (state.attempts == 1);
		assert (state.lastError.empty ());
	}

	// Disabled reseed: the request is refused, nothing runs and the state
	// says
	// so. `reseed.disable` is the operator switch.
	SetConfigValue ("reseed.disable", true);
	using Probe = NetDbLifecycleTestAccess;
	{
		auto inactive = std::make_unique<NetDb> ();
		inactive->SetReseedTestHooks (hooks);
		Probe::Arm (*inactive);
		Probe::Tick (*inactive, 60);
		assert (!inactive->HasRequestedDowntimeReseed ());
		assert (inactive->GetReseedState ().attempts == 0);
		inactive->Stop ();
	}
	{
		const auto before = fetchCount.load (std::memory_order_relaxed);
		const auto start = std::chrono::steady_clock::now ();
		assert (!database.RequestReseed ());
		assert (std::chrono::steady_clock::now () - start < std::chrono::seconds (1));
		assert (!database.IsReseeding ());
		const auto state = database.GetReseedState ();
		assert (state.phase == ReseedPhase::Disabled);
		assert (!state.enabled);
		assert (state.attempts == 1); // a refused request is not an attempt
		assert (fetchCount.load (std::memory_order_relaxed) == before);
	}

	// Disabled startup returns degraded without blocking discovery.
	NetDb next;
	next.SetReseedTestHooks (hooks);
	next.Reseed ();
	assert (next.GetBootstrapPhase () == NetDb::BootstrapPhase::Degraded);
	assert (!next.IsBootstrapping ());

	// Re-enabling is honoured by a fresh owner. The stopped owner
	// cannot race teardown by launching another worker.
	SetConfigValue ("reseed.disable", false);
	{
		const auto before = fetchCount.load (std::memory_order_relaxed);
		assert (!database.RequestReseed ());
		assert (next.RequestReseed ());
		assert (next.IsReseeding ());
		assert (!next.IsBootstrapping ());
		assert (
			WaitFor ([&] { return fetchCount.load (std::memory_order_relaxed) > before; }, std::chrono::seconds (2)));
		next.Stop ();
		assert (!next.IsReseeding ());
	}
	{
		auto inactive = std::make_unique<NetDb> ();
		inactive->SetReseedTestHooks (hooks);
		auto & db = *inactive;
		Probe::Arm (db, Probe::old + 1);
		Probe::Tick (db, 60);
		Probe::Arm (db, Probe::wall + 1);
		Probe::Tick (db, 60);
		Probe::Arm (db);
		Probe::Tick (db, 12, true);
		Probe::Tick (db, 60);
		Probe::Arm (db);
		Probe::Tick (db, 60, false, false);
		Probe::Tick (db, 61);
		Probe::Arm (db);
		Probe::Tick (db, 60, false, true, FloodfillHealth::Clock::Skewed);
		Probe::Tick (db, 120, false, true, FloodfillHealth::Clock::Unknown);
		Probe::Tick (db, 121);
		Probe::Arm (db);
		Probe::Tick (db, 59);
		assert (!db.HasRequestedDowntimeReseed ());
		assert (!db.GetReseedState ().attempts);
		const auto before = fetchCount.load ();
		tokenObserved.store (false);
		Probe::Tick (db, 60);
		assert (db.HasRequestedDowntimeReseed () && !db.IsBootstrapping ());
		assert (WaitFor ([&] { return fetchCount.load () > before; }, std::chrono::seconds (2)));
		Probe::Tick (db, 61);
		assert (db.GetReseedState ().attempts == 1);
		db.Stop ();
		assert (tokenObserved.load ());
		Probe::Tick (db, 62);
		assert (db.GetReseedState ().attempts == 1);
	}

	// Configured source URLs are trimmed, normalized with a trailing
	// slash, deduplicated and appended with the SU3 leaf before the
	// proposal-147 network ID. Empty or whitespace-only sources are not
	// attempted.
	{
		Reseeder direct;
		direct.SetSourcesForTesting ({ "  https://one.invalid  ", "", " \t", "https://two.invalid/base",
			"https://one.invalid/", "https://two.invalid/base/" });
		std::mutex requestMutex;
		std::vector<std::string> requested;
		direct.SetFetchHookForTesting (
			[&] (const std::string & url, const std::stop_token &)
			{
				std::lock_guard lock (requestMutex);
				requested.push_back (url);
				return std::string { };
			});
		const auto result = direct.ReseedFromServers ();
		assert (!result.noServers && result.imported == 0);
		std::sort (requested.begin (), requested.end ());
		assert (requested.size () == 2);
		assert (requested[0].starts_with ("https://one.invalid/i2pseeds.su3?netid="));
		assert (requested[1].starts_with ("https://two.invalid/base/i2pseeds.su3?netid="));

		Reseeder empty;
		empty.SetSourcesForTesting ({ " ", "", "\t" });
		const auto none = empty.ReseedFromServers ();
		assert (none.noServers && none.error == "no server");
	}
	return 0;
}

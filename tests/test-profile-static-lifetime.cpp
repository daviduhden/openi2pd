/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercises actual process-exit NetDb cleanup with a pending profile
 * callback. The callback capture must be released by NetDb destruction
 * before the observer member is destroyed; no router or disk is started.
 */

#include <array>
#include <cassert>
#include <chrono>
#include <memory>

#include "NetDb.hpp"
#include "Profiling.h"
#include "DiversitySample.h"
#include "RouterEvents.h"

namespace
{
struct CaptureObserver
{
	std::weak_ptr<int> capture;
	~CaptureObserver () { assert (capture.expired ()); }
};

struct ExitProfileOwner
{
	// Members are destroyed in reverse order: NetDb must release the
	// callback before this observer checks its capture.
	CaptureObserver observer;
	i2p::data::NetDb database;

	~ExitProfileOwner ()
	{
		i2p::data::IdentHash peer;
		peer.Fill (0xe2);
		auto capture = std::make_shared<int> (42);
		observer.capture = capture;
		const bool applied = i2p::data::UpdateRouterProfile (peer,
			[capture] (std::shared_ptr<i2p::data::RouterProfile>)
			{
				assert (*capture == 42);
				// An unstarted NetDb discards without loading profiles.
				assert (false && "profile callback executed during shutdown");
			});
		assert (!applied);
		capture.reset ();
		assert (!observer.capture.expired ());
	}
};

ExitProfileOwner owner;
}

int main ()
{
	i2p::util::RouterEvents ring;
	using Kind = i2p::util::RouterEvents::Kind;
	ring.Record (Kind::Start, 0, 1);
	for (int i = 0; i < 32; ++i) ring.Record (Kind::IPv6, 1, 2);
	ring.Record (Kind::Stop, 1, 0);
	ring.Record (Kind::Start, 0, 1);
	const auto events = ring.Read ();
	assert (events.cursor == 35 && events.generation == 2);
	assert (events.Encode ().starts_with ("4/1/") && events.Encode ().ends_with ("/START/0/1"));
	i2p::util::DiversitySample<unsigned> sparse, dense;
	for (unsigned i = 0; i < 19; ++i)
	{
		sparse.Observe (i);
		dense.Observe (1);
	}
	assert (!sparse.Decile () && !dense.Decile ());
	sparse.Observe (19);
	dense.Observe (2);
	assert (sparse.Decile () == 1 && dense.Decile () == 10);
	for (unsigned i = 20; i < 4096; ++i) sparse.Observe (i < 1024 ? i : 0);
	assert (sparse.Decile () == 1);
	{
		using Windows = i2p::util::DiversityWindows;
		Windows windows;
		const auto at = [] (int seconds) { return Windows::Clock::time_point { } + std::chrono::seconds (seconds); };
		for (int i = 0; i < 3; ++i)
		{
			assert (windows.Begin (1, at (30 * i)));
			windows.Observe ({ sparse.Decile (), i == 2 ? 0U : dense.Decile (), 3, 10 });
			assert (!windows.Begin (1, at (30 * i + 29)));
		}
		assert (windows.Read ().trend[3] == 1 && windows.Read ().trend[4] == 0);
		for (int i = 0; i < 3; ++i)
		{
			assert (windows.Begin (1, at (300 + 30 * i)));
			windows.Observe ({ dense.Decile (), 8, 3, 1 });
		}
		assert ((windows.Read ().trend == std::array<unsigned, 6> { 1, 0, 3, 10, 8, 3 }));
		assert (windows.Begin (1, at (900)));
		assert ((windows.Read ().trend == std::array<unsigned, 6> { }));
		windows.Observe ({ 10, 10, 10, 10 });
		assert (windows.Begin (2, at (901)));
		assert ((windows.Read ().current == Windows::Shares { }));
	}
	// External ownership keeps the recycler alive even after its NetDb
	// has destroyed every member. Releasing the profile exercises the
	// retained deleter, rather than only reading the still-live object.
	std::shared_ptr<i2p::data::RouterProfile> retained;
	{
		i2p::data::NetDb temporary;
		retained = temporary.NewRouterProfile ();
		retained->Connected ();
	}
	retained->Connected ();
	retained.reset ();

	// The global cache intentionally retains this profile until runtime
	// destruction, after the global NetDb pool member is gone.
	i2p::data::IdentHash cachedPeer;
	cachedPeer.Fill (0xd3);
	assert (!i2p::data::InspectProfile (cachedPeer).resident);
	auto cached = i2p::data::GetRouterProfile (cachedPeer);
	assert (cached);
	cached->Connected ();
	cached->SetLastAccessTime (41);
	const auto observed = i2p::data::InspectProfile (cachedPeer);
	assert (observed.resident && observed.connected && cached->GetLastAccessTime () == 41);
	cached.reset ();

	// The regression runs through static destruction after main returns.
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tunnel pool build accounting and backoff.
 *
 * Checks the hop/variance clamp, the Java-like build backoff ladder,
 * the per-tunnel test deadline and the in-progress build accounting
 * that stops a pool from oversubscribing a slow build round.
 * Deterministic: the pending map is inspected directly and no
 * transport, socket or thread runs. The transports are switched to
 * their offline state explicitly, because a real build still hands its
 * request to i2p::transport::transports, whose io_context only exists
 * after Transports::Start().
 *
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>

#include "Garlic.h"
#include "Identity.h"
#include "RouterContext.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelPool.h"

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void InstallService (const std::shared_ptr<RouterContext::RouterService> & service)
	{
		context.m_Service.Store (service);
	}
	static void ClearService () { context.m_Service.Store (std::shared_ptr<RouterContext::RouterService> { }); }
};

namespace tunnel
{
	struct TunnelPoolTestAccess
	{
		static void RunCreateTunnels (TunnelPool & pool, uint64_t ts) { pool.CreateTunnels (ts); }
	};

	struct TunnelBuildTestAccess
	{
		static auto Order () { return tunnels.GetBuildOrder (); }
		static void SimulateReply (Tunnel & tunnel, uint32_t elapsedMs)
		{
			// Inject only the result of record validation.
			tunnel.m_ValidatedResponseMs.store (elapsedMs);
			tunnel.SetState (eTunnelStateEstablished);
		}
		static void SimulateHandoff (Tunnel & tunnel) { tunnel.m_BuildHandedOff.store (true); }
		static void Tick (TunnelBuildWindow::Time now) { tunnels.ManagePendingTunnels (now); }
	};
}
}

namespace
{
using namespace i2p::data;
using namespace i2p::tunnel;

class TestOwner final : public i2p::garlic::GarlicDestination
{
public:
	std::shared_ptr<const void> run = std::make_shared<const int> (1);
	std::shared_ptr<const void> ReplyKeyGeneration () const override { return run; }
	bool Decrypt (const uint8_t *, uint8_t *, CryptoKeyType) const override { return false; }
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return nullptr; }
	std::shared_ptr<const LocalLeaseSet> GetLeaseSet () override { return nullptr; }
	std::shared_ptr<TunnelPool> GetTunnelPool () const override { return nullptr; }

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }
	bool HandleCloveI2NPMessage (i2p::I2NPMessageType, const uint8_t *, size_t, uint32_t,
		i2p::garlic::ECIESX25519AEADRatchetSession *) override
	{
		return false;
	}
};

std::shared_ptr<const IdentityEx> MakePeer ()
{
	return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		.GetPublic ();
}

void TestClampTunnelLength ()
{
	int hops = MAX_NUM_RECORDS + 4, variance = 3;
	ClampTunnelLength (hops, variance, true);
	assert (hops == MAX_INBOUND_HOPS); // phony record slot reserved
	assert (hops + variance <= MAX_NUM_RECORDS);

	hops = MAX_NUM_RECORDS + 4;
	variance = 3;
	ClampTunnelLength (hops, variance, false);
	assert (hops == MAX_NUM_RECORDS);
	assert (variance == 0); // no room left for a longer path

	// A negative variance may shorten a path but never to zero hops.
	hops = 2;
	variance = -5;
	ClampTunnelLength (hops, variance, true);
	assert (hops == 2);
	assert (hops + variance >= 1);

	hops = 0;
	variance = -5;
	ClampTunnelLength (hops, variance, false);
	assert (hops == 0);
	assert (variance == 0);

	hops = -3;
	variance = 0;
	ClampTunnelLength (hops, variance, false);
	assert (hops == 0);
}

void TestReconfigureClamp ()
{
	// A pool length change must keep the variance inside the record table:
	// inbound reserves the phony record slot, outbound may use all
	// records.
	auto pool = std::make_shared<TunnelPool> (MAX_NUM_RECORDS, MAX_NUM_RECORDS, 1, 1, 3, 3, false);
	assert (pool->GetNumInboundHops () == MAX_INBOUND_HOPS);
	assert (pool->GetNumOutboundHops () == MAX_NUM_RECORDS);
	assert (pool->AcceptsInboundLength (MAX_INBOUND_HOPS));
	assert (!pool->AcceptsInboundLength (MAX_NUM_RECORDS));
	assert (pool->AcceptsOutboundLength (MAX_NUM_RECORDS));
	assert (!pool->AcceptsOutboundLength (MAX_NUM_RECORDS + 1));

	assert (pool->Reconfigure (MAX_NUM_RECORDS + 5, MAX_NUM_RECORDS + 5, 2, 2));
	assert (pool->GetNumInboundHops () == MAX_INBOUND_HOPS);
	assert (pool->GetNumOutboundHops () == MAX_NUM_RECORDS);
	// The stored variance was re-clamped with the new length.
	assert (pool->AcceptsInboundLength (MAX_INBOUND_HOPS));
	assert (!pool->AcceptsInboundLength (MAX_INBOUND_HOPS + 1));
	assert (pool->AcceptsOutboundLength (MAX_NUM_RECORDS));
	// Quantities are clamped to the 1..16 range accepted by PoolShape.
	assert (pool->Reconfigure (1, 1, 99, 99));
	assert (pool->GetNumInboundTunnels () == 16);
	assert (pool->GetNumOutboundTunnels () == 16);
	assert (!pool->Reconfigure (1, 1, 0, 1));
	assert (!pool->Reconfigure (1, 1, 1, -1));
	assert (pool->GetNumInboundTunnels () == 16);
	assert (pool->GetNumOutboundTunnels () == 16);

	// The constructor path clamps both ends too.
	auto clamped = std::make_shared<TunnelPool> (1, 1, 0, -4, 0, 0, false);
	assert (clamped->GetNumInboundTunnels () == 1);
	assert (clamped->GetNumOutboundTunnels () == 1);
	tunnels.DeleteTunnelPool (clamped);

	tunnels.DeleteTunnelPool (pool);
}

void TestBuildRequestLadder ()
{
	// No work when the target is reached, even if one request is in
	// flight.
	assert (ComputeBuildRequestCount (0, 0, 0, 0) == 0);
	assert (ComputeBuildRequestCount (2, 2, 0, 0) == 0);
	assert (ComputeBuildRequestCount (3, 0, 3, 0) == 0);
	assert (ComputeBuildRequestCount (3, 1, 1, 0) == 1);

	// Healthy pool: the round is capped at the configured maximum.
	assert (ComputeBuildRequestCount (16, 0, 0, 0) == TUNNEL_POOL_MAX_NUM_BUILD_REQUESTS);
	// In-progress builds count against the target, so a slow build round
	// cannot
	// be oversubscribed by the next management tick.
	assert (ComputeBuildRequestCount (3, 0, 1, 0) == 2);
	assert (ComputeBuildRequestCount (3, 0, 3, 0) == 0);
	assert (ComputeBuildRequestCount (5, 3, 1, 0) == 1);
	assert (ComputeBuildRequestCount (2, 0, 2, 0) == 0);

	// Java-like ladder: 4/8/12 consecutive failures reduce the quantity.
	assert (ComputeBuildRequestCount (16, 0, 0, TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE - 1)
		== TUNNEL_POOL_MAX_NUM_BUILD_REQUESTS);
	assert (ComputeBuildRequestCount (16, 0, 0, TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE) == 2);
	assert (ComputeBuildRequestCount (16, 0, 0, 2 * TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE) == 1);
	assert (ComputeBuildRequestCount (16, 0, 0, 3 * TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE) == 1);
	assert (ComputeBuildRequestCount (16, 0, 0, 100) == 1); // never stops building
}

void TestBuildBackoff ()
{
	const int base = GetTunnelBuildBackoff (0);
	assert (base == TUNNEL_POOL_BUILD_BACKOFF_BASE);
	assert (GetTunnelBuildBackoff (TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE - 1) == base);
	int previous = base;
	for (int failures = 0; failures <= 64; ++failures)
	{
		const int delay = GetTunnelBuildBackoff (failures);
		assert (delay >= base);
		assert (delay <= TUNNEL_POOL_BUILD_BACKOFF_MAX);
		assert (delay >= previous); // never shortens while failures grow
		previous = delay;
	}
	assert (GetTunnelBuildBackoff (TUNNEL_POOL_BUILD_FAILURES_TO_REDUCE) > base);
	assert (GetTunnelBuildBackoff (1000) == TUNNEL_POOL_BUILD_BACKOFF_MAX);
}

void TestTestTimeout ()
{
	assert (GetTunnelTestTimeout (0, 0) == TUNNEL_POOL_TEST_TIMEOUT_MIN);
	assert (GetTunnelTestTimeout (1, 0) >= TUNNEL_POOL_TEST_TIMEOUT_MIN);
	assert (GetTunnelTestTimeout (0, 1000000) == TUNNEL_POOL_TEST_TIMEOUT_MAX);
	assert (GetTunnelTestTimeout (MAX_NUM_RECORDS, 1000000) == TUNNEL_POOL_TEST_TIMEOUT_MAX);
	// More hops (or a slower local link) must never shorten the deadline.
	uint64_t previous = 0;
	for (int hops = 0; hops <= MAX_NUM_RECORDS; ++hops)
	{
		const uint64_t timeout = GetTunnelTestTimeout (hops, 20);
		assert (timeout >= previous);
		assert (timeout >= TUNNEL_POOL_TEST_TIMEOUT_MIN);
		assert (timeout <= TUNNEL_POOL_TEST_TIMEOUT_MAX);
		previous = timeout;
	}
}

void TestInboundActivitySkip ()
{
	const uint64_t now = 1000000000ULL;
	assert (!ShouldSkipTunnelTest (now, 0)); // no traffic yet
	assert (ShouldSkipTunnelTest (now, now));
	assert (ShouldSkipTunnelTest (now, now - (TUNNEL_POOL_INBOUND_ACTIVITY_SKIP_TEST * 1000ULL - 1)));
	assert (
		!ShouldSkipTunnelTest (now, now - (static_cast<uint64_t> (TUNNEL_POOL_INBOUND_ACTIVITY_SKIP_TEST) * 1000ULL)));
	// A clock that moved backwards is not evidence of recent traffic.
	assert (!ShouldSkipTunnelTest (now, now + 1));
}

void TestPoolAccounting ()
{
	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	auto owner = std::make_shared<TestOwner> ();
	pool->SetLocalDestination (owner);
	assert (pool->GetConsecutiveBuildFailures () == 0);

	pool->TunnelBuildFailed ();
	pool->TunnelBuildFailed ();
	assert (pool->GetConsecutiveBuildFailures () == 2);
	pool->TunnelBuildSucceeded ();
	assert (pool->GetConsecutiveBuildFailures () == 0); // reset on success

	auto config = std::make_shared<TunnelConfig> (
		std::vector<std::shared_ptr<const IdentityEx>> { MakePeer () }, 1, IdentHash { });
	auto pending = tunnels.CreateOutboundTunnel (config, pool);
	assert (pending);
	assert (pending->GetState () == eTunnelStatePending);
	assert (tunnels.GetNumPendingTunnels (pool.get (), false) == 1);
	assert (tunnels.GetNumPendingTunnels (pool.get (), true) == 0);
	assert (tunnels.GetNumPendingTunnels (nullptr, false) == 0);

	// The pool target is one tunnel and one build is already in flight:
	// the next round must not start another request.
	const uint64_t ts = 1000;
	TunnelPoolTestAccess::RunCreateTunnels (*pool, ts);
	assert (tunnels.GetNumPendingTunnels (pool.get (), false) == 1);
	const uint64_t nextBuildTime = pool->GetNextBuildTime ();
	assert (nextBuildTime == ts + GetTunnelBuildBackoff (0));

	// A second tick inside the build delay does nothing at all.
	TunnelPoolTestAccess::RunCreateTunnels (*pool, ts + 1);
	assert (pool->GetNextBuildTime () == nextBuildTime);
	assert (tunnels.GetNumPendingTunnels (pool.get (), false) == 1);

	pending->SetState (eTunnelStateFailed);
	tunnels.DeleteTunnelPool (pool);
	tunnels.Stop ();
}

void TestResponseWindow ()
{
	using namespace std::chrono_literals;
	using Reason = TunnelBuildWindow::Reason;
	const auto epoch = TunnelBuildWindow::Time { };
	TunnelBuildWindow clients, exploration;
	for (int i = 0; i < 3; ++i) clients.Observe (epoch, 6000);
	clients.Observe (epoch, 0);
	clients.Advance (epoch);
	assert (clients.Snapshot (13).samples == 3 && clients.Snapshot (13).limit == 12);
	clients.Observe (epoch, 6000);
	clients.Advance (epoch);
	auto slow = clients.Snapshot (13);
	assert (slow.meanMs == 6000 && slow.limit == 6 && slow.reason == Reason::Slow);
	assert (clients.Snapshot (2).limit == 1);
	assert (!clients.Snapshot (0).limit && clients.Snapshot (0).reason == Reason::Lag);
	TunnelBuildStatus status;
	status.limit = 13;
	status.clientWindow = slow;
	status.exploratoryWindow = exploration.Snapshot (13);
	status.pending = 6;
	assert (!status.Allows (false) && status.Allows (true));
	status.pending = 13;
	status.exploratory = 7;
	assert (!status.Allows (false) && !status.Allows (true));
	// A full turnover to fast replies must not cause a burst.
	for (int i = 0; i < 40; ++i) clients.Observe (epoch + 1s, 120);
	clients.Advance (epoch + 1s);
	assert (clients.Snapshot (13).samples == 32 && clients.Snapshot (13).meanMs == 120);
	assert (clients.Snapshot (13).limit == 6 && clients.Snapshot (13).reason == Reason::Recovering);
	clients.Advance (epoch + 5s);
	clients.Advance (epoch + 5s);
	assert (clients.Snapshot (13).limit == 7);
	for (int i = 2; i <= 6; ++i) clients.Advance (epoch + i * 5s);
	assert (clients.Snapshot (13).limit == 12 && clients.Snapshot (13).reason == Reason::Normal);
	// Sparse traffic must also recover after old samples expire.
	for (int i = 0; i < 4; ++i) exploration.Observe (epoch, UINT32_MAX);
	exploration.Advance (epoch);
	assert (exploration.Snapshot (13).meanMs == TUNNEL_CREATION_TIMEOUT * 1000);
	assert (exploration.Snapshot (13).limit == 1);
	exploration.Advance (epoch + 59s);
	assert (exploration.Snapshot (13).samples == 4);
	exploration.Advance (epoch + 60s);
	assert (!exploration.Snapshot (13).samples && exploration.Snapshot (13).limit == 1);
	exploration.Advance (epoch + 64s);
	assert (exploration.Snapshot (13).limit == 2);
}

void TestSharedBuildWindow ()
{
	assert (TunnelBuildStatus::Limit (0, 0, 0) == 2);
	assert (TunnelBuildStatus::Limit (60, 2000, 301) == 10);
	assert (TunnelBuildStatus::Limit (600, 2001, 300) == 13);
	assert (TunnelBuildStatus::Limit (600, 2001, 301) == 0);
	std::vector<std::shared_ptr<TunnelPool>> pools;
	for (int i = 0; i < 16; ++i) pools.push_back (tunnels.CreateTunnelPool (1, 1, 1, 1, 0, 0, false));
	auto config = [] ()
	{
		return std::make_shared<TunnelConfig> (
			std::vector<std::shared_ptr<const IdentityEx>> { MakePeer () }, 1, IdentHash { });
	};
	// No configured bandwidth: one client slot and one reserved
	// for exploration. Borrowing a reply path must not charge it.
	assert (tunnels.GetBuildStatus ().limit == 2);
	const auto finish = std::chrono::steady_clock::now () + std::chrono::hours (3);
	size_t replies = 0;
	for (const auto & pool : pools)
	{
		auto order = TunnelBuildTestAccess::Order ();
		assert (!order.empty () && order.front () == pool);
		auto active = tunnels.CreateOutboundTunnel (config (), nullptr, pool);
		assert (active && active->GetTunnelPool () == pool);
		assert (!tunnels.CreateOutboundTunnel (config (), pool));
		assert (tunnels.CanStartBuild (nullptr));
		auto probe = tunnels.CreateOutboundTunnel (config (), nullptr);
		assert (probe);
		active->SetTunnelPool (nullptr);
		const auto full = tunnels.GetBuildStatus ();
		assert (full.pending == 2 && full.exploratory == 1 && full.deferred > 0);
		assert (!tunnels.CanStartBuild (nullptr));
		assert (tunnels.CreateOutboundTunnel (nullptr, pool)->IsEstablished ());
		assert (tunnels.GetBuildStatus ().pending == 2);
		// The first offline pair never reached transport admission.
		// Simulate accepted handoffs only in subsequent rounds.
		if (pool != pools.front ())
		{
			TunnelBuildTestAccess::SimulateReply (*active, 6000);
			TunnelBuildTestAccess::SimulateHandoff (*probe);
			++replies;
		}
		TunnelBuildTestAccess::Tick (finish);
		TunnelBuildTestAccess::Tick (finish);
		auto retired = tunnels.GetBuildStatus ();
		assert (!retired.pending && retired.clientWindow.samples == replies);
		assert (retired.exploratoryWindow.samples == replies);
		if (replies)
		{
			assert (retired.clientWindow.meanMs == 6000);
			assert (retired.exploratoryWindow.meanMs == TUNNEL_CREATION_TIMEOUT * 1000);
		}
	}
	for (const auto & pool : pools) tunnels.DeleteTunnelPool (pool);
	assert (TunnelBuildTestAccess::Order ().empty ());
	assert (!tunnels.CreateOutboundTunnel (config (), pools.front ()));
	tunnels.Stop ();
	assert (tunnels.GetBuildStatus ().deferred == 0);
	assert (!tunnels.GetBuildStatus ().clientWindow.samples && !tunnels.GetBuildStatus ().exploratoryWindow.samples);
}
}

int main ()
{
	// A real build sends through the transports singleton, which this test
	// never starts; use the documented offline state so the request is
	// dropped instead of being posted to a non-existent io_context.
	i2p::transport::transports.SetOnline (false);
	auto routerService = std::make_shared<i2p::RouterContext::RouterService> ();
	i2p::RouterPublicationTestAccess::InstallService (routerService);
	TestClampTunnelLength ();
	TestReconfigureClamp ();
	TestBuildRequestLadder ();
	TestBuildBackoff ();
	TestTestTimeout ();
	TestInboundActivitySkip ();
	TestPoolAccounting ();
	TestResponseWindow ();
	TestSharedBuildWindow ();
	i2p::RouterPublicationTestAccess::ClearService ();
	return 0;
}

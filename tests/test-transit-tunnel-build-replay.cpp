/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test transit tunnel build replay filter and message sizes.
 *
 * The transit build handlers must reject a replayed request and a
 * payload that carries trailing bytes. Deterministic: the filter is
 * driven with explicit clocks and the size predicates are pure
 * functions.
 *
 */

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>

#include "I2NPProtocol.h"
#include "TransitTunnel.h"
#include "Tunnel.h"

namespace i2p::tunnel
{
struct TransitAdmissionTestAccess
{
	// Exercise the real queue without a competing decrypt worker.
	static void CheckQueue ()
	{
		TransitTunnels manager;
		manager.m_IsRunning.store (true);
		auto identity = std::make_shared<const data::IdentityEx> ();
		for (int i = 0; i < 8; ++i)
		{
			auto msg = NewI2NPShortMessage ();
			msg->SetTypeID (i % 2 ? eI2NPShortTunnelBuild : eI2NPVariableTunnelBuild);
			msg->buildSender = identity;
			assert (msg->GetBuildSender () == &identity->GetIdentHash ());
			auto copied = NewI2NPShortMessage ();
			*copied = *msg;
			assert (!copied->GetBuildSender ());
			manager.PostTransitTunnelBuildMsg (std::move (msg));
			copied->buildSender = identity;
			copied->fromClove = true;
			assert (!copied->GetBuildSender ());
			manager.PostTransitTunnelBuildMsg (std::move (copied));
		}
		assert (manager.GetTunnelBuildMsgQueueSize () == 14);
		for (int i = 14; i < TRANSIT_TUNNELS_BUILD_MSG_QUEUE_MAX_SIZE; ++i)
			assert (manager.m_TunnelBuildMsgQueue.PutIfBelow (
				NewI2NPShortMessage (), TRANSIT_TUNNELS_BUILD_MSG_QUEUE_MAX_SIZE));
		manager.m_RequestBudget.Clear ();
		auto extra = NewI2NPShortMessage ();
		extra->SetTypeID (eI2NPVariableTunnelBuild);
		extra->buildSender = identity;
		manager.PostTransitTunnelBuildMsg (std::move (extra));
		const auto health = manager.GetBuildQueueHealth ();
		assert (health && health->rejected == 1);
		manager.Stop ();
		assert (!manager.GetTunnelBuildMsgQueueSize ());
		manager.m_IsRunning.store (true);
		auto msg = NewI2NPShortMessage ();
		msg->SetTypeID (eI2NPShortTunnelBuild);
		msg->buildSender = identity;
		manager.PostTransitTunnelBuildMsg (std::move (msg));
		assert (manager.GetTunnelBuildMsgQueueSize () == 1);
		manager.Stop ();
	}

	static void CheckRegistration ()
	{
		TransitTunnels manager;
		manager.m_IsRunning.store (true);
		data::IdentHash previous, next;
		previous.Fill (1);
		next.Fill (2);
		crypto::AESKey key;
		key.Fill (3);
		const auto add = [&] (uint32_t id)
		{
			auto tunnel = CreateTransitTunnel (id, next, 10, key, key, false, false);
			tunnel->SetCreationTime (1000);
			return manager.AddTransitTunnel (tunnel, &previous, false, false);
		};
		assert (add (1) == TransitAdmission::Accept);
		assert (add (1) == TransitAdmission::Reject);
		// The duplicate registration must have released both slots.
		for (uint32_t id = 2; id <= 12; ++id) assert (add (id) == TransitAdmission::Accept);
		assert (add (13) == TransitAdmission::Reject);
		assert (add (14) == TransitAdmission::Drop);
		const auto retained = manager.GetTransitTunnelsList ();
		assert (retained.size () == 12 && !tunnels.GetTunnel (13));
		manager.ManageTransitTunnels (1001 + TUNNEL_EXPIRATION_TIMEOUT);
		assert (!manager.GetNumTransitTunnels () && !tunnels.GetTunnel (1));
		for (uint32_t id = 1; id <= 12; ++id) assert (add (id) == TransitAdmission::Accept);
		manager.ManageTransitTunnels (1001 + TUNNEL_EXPIRATION_TIMEOUT);
		manager.Stop ();
	}
};
}

namespace
{
using namespace i2p::tunnel;
using i2p::SHORT_TUNNEL_BUILD_RECORD_SIZE;
using i2p::TUNNEL_BUILD_RECORD_SIZE;

std::array<uint8_t, 32> MakeKey (uint8_t fill)
{
	std::array<uint8_t, 32> key { };
	key.fill (fill);
	return key;
}

void TestExactBuildMessageSizes ()
{
	assert (GetShortTunnelBuildMessageSize (1) == 1 + SHORT_TUNNEL_BUILD_RECORD_SIZE);
	assert (GetShortTunnelBuildMessageSize (STANDARD_NUM_RECORDS) == 1 + 4 * SHORT_TUNNEL_BUILD_RECORD_SIZE);
	assert (GetVariableTunnelBuildMessageSize (MAX_NUM_RECORDS) == 1 + 8 * TUNNEL_BUILD_RECORD_SIZE);

	assert (IsExactTunnelBuildMessageSize (1 + 4 * SHORT_TUNNEL_BUILD_RECORD_SIZE, 4, true));
	assert (!IsExactTunnelBuildMessageSize (1 + 4 * SHORT_TUNNEL_BUILD_RECORD_SIZE + 1, 4, true));
	assert (!IsExactTunnelBuildMessageSize (1 + 4 * SHORT_TUNNEL_BUILD_RECORD_SIZE - 1, 4, true));
	assert (IsExactTunnelBuildMessageSize (1 + 8 * TUNNEL_BUILD_RECORD_SIZE, 8, false));
	assert (!IsExactTunnelBuildMessageSize (1 + 8 * TUNNEL_BUILD_RECORD_SIZE + 1, 8, false));
	// A zero or out-of-range record count is never a valid size.
	assert (!IsExactTunnelBuildMessageSize (1, 0, true));
	assert (!IsExactTunnelBuildMessageSize (1, -1, false));
	assert (!IsExactTunnelBuildMessageSize (1 + 9 * TUNNEL_BUILD_RECORD_SIZE, MAX_NUM_RECORDS + 1, false));
}

void TestReplayWindow ()
{
	TransitBuildReplayFilter filter;
	const uint64_t windowMs = TRANSIT_TUNNEL_BUILD_REPLAY_WINDOW_MS;
	const auto keyA = MakeKey (0xA1);
	const auto keyB = MakeKey (0xB2);
	const uint64_t t0 = 1000000;

	assert (!filter.CheckAndStore (nullptr, t0));
	assert (filter.CheckAndStore (keyA.data (), t0));
	assert (!filter.CheckAndStore (keyA.data (), t0 + 1)); // replay
	assert (filter.GetSize () == 1);
	assert (filter.CheckAndStore (keyB.data (), t0 + 2));
	assert (filter.GetSize () == 2);

	// Inside the window the key is still a replay.
	assert (!filter.CheckAndStore (keyA.data (), t0 + windowMs - 1));
	// Once the window passed the same key is a fresh request again.
	assert (filter.CheckAndStore (keyA.data (), t0 + windowMs));
	assert (!filter.CheckAndStore (keyA.data (), t0 + windowMs + 1));

	filter.Clear ();
	assert (filter.GetSize () == 0);
	assert (filter.CheckAndStore (keyA.data (), t0));
}

void TestReplayTableIsBounded ()
{
	// A hostile peer must not be able to grow the table without limit; the
	// oldest entry is evicted, never the newest.
	TransitBuildReplayFilter filter (TRANSIT_TUNNEL_BUILD_REPLAY_WINDOW_MS, 2);
	const auto key1 = MakeKey (1);
	const auto key2 = MakeKey (2);
	const auto key3 = MakeKey (3);
	assert (filter.CheckAndStore (key1.data (), 10));
	assert (filter.CheckAndStore (key2.data (), 11));
	assert (filter.CheckAndStore (key3.data (), 12));
	assert (filter.GetSize () == 2);
	assert (filter.CheckAndStore (key1.data (), 13)); // evicted, accepted again
	assert (filter.GetSize () == 2);
}

void TestBuildExpirations ()
{
	// Java BuildHandler: a reply for a tunnel we created may take a full
	// round trip, a relayed request only has to reach the next hop. Both
	// are longer than the generic 8 s I2NP expiration.
	assert (TUNNEL_BUILD_REPLY_EXPIRATION_MS == 60 * 1000);
	assert (TUNNEL_BUILD_RELAY_EXPIRATION_MS == 25 * 1000);
	assert (TUNNEL_BUILD_REPLY_EXPIRATION_MS > i2p::I2NP_MESSAGE_EXPIRATION_TIMEOUT);
	assert (TUNNEL_BUILD_RELAY_EXPIRATION_MS > i2p::I2NP_MESSAGE_EXPIRATION_TIMEOUT);
	assert (TUNNEL_BUILD_RELAY_EXPIRATION_MS < TUNNEL_BUILD_REPLY_EXPIRATION_MS);
}

void TestNeighborWindows ()
{
	TransitRequestBudget budget;
	i2p::data::IdentHash a, b;
	a.Fill (1);
	b.Fill (2);
	for (int i = 0; i < 7; ++i) assert (budget.Admit (&a, 0, 0));
	assert (!budget.Admit (&a, 0, TransitRequestBudget::WindowMs - 1));
	assert (budget.Admit (&b, 0, TransitRequestBudget::WindowMs - 1));
	assert (budget.Admit (&a, 0, TransitRequestBudget::WindowMs));
	budget.Clear ();
	for (int i = 0; i < 27; ++i) assert (budget.Admit (&a, 25000, 1));
	assert (!budget.Admit (&a, 25000, 1));

	budget.Clear ();
	for (size_t i = 0; i < TransitRequestBudget::MaxPeers; ++i)
	{
		i2p::data::IdentHash peer;
		peer.Fill (0);
		std::memcpy (peer (), &i, sizeof (i));
		assert (budget.Admit (&peer, 0, 1));
	}
	assert (!budget.Admit (&a, 0, 1));
	assert (budget.Admit (nullptr, 0, 1));
	budget.Clear ();
	for (size_t i = 0; i < TransitRequestBudget::MaxRequests; ++i)
	{
		const auto id = i / 27;
		i2p::data::IdentHash peer;
		peer.Fill (0);
		std::memcpy (peer (), &id, sizeof (id));
		assert (budget.Admit (&peer, 25000, 1));
	}
	assert (!budget.Admit (&a, 25000, 1));
}

void TestHopExclusions ()
{
	TransitParticipation ledger;
	i2p::data::IdentHash a, b, c;
	a.Fill (1);
	b.Fill (2);
	c.Fill (3);
	std::array<TransitParticipation::Reservation, 12> active;
	for (auto & slot : active)
		assert (ledger.Reserve (slot, &a, b, false, false, 0) == TransitAdmission::Accept);
	TransitParticipation::Reservation entry, exit, excess;
	assert (ledger.Reserve (entry, &a, c, true, false, 12) == TransitAdmission::Accept);
	assert (ledger.Reserve (exit, &c, b, false, true, 13) == TransitAdmission::Accept);
	assert (ledger.Reserve (excess, &c, a, false, false, 14) == TransitAdmission::Reject);
	assert (ledger.Reserve (excess, &b, c, false, false, 14) == TransitAdmission::Reject);
	assert (ledger.Reserve (excess, &c, c, false, false, 14) == TransitAdmission::Drop);
}
}

int main ()
{
	TestExactBuildMessageSizes ();
	TestReplayWindow ();
	TestReplayTableIsBounded ();
	TestBuildExpirations ();
	TestNeighborWindows ();
	TestHopExclusions ();
	TransitAdmissionTestAccess::CheckQueue ();
	TransitAdmissionTestAccess::CheckRegistration ();
	return 0;
}

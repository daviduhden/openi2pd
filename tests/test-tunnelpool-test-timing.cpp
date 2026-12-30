/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tunnel pool test timing and strikes.
 *
 * A tunnel test survives management ticks until its own deadline, one
 * lost test is not a failure, the third strike fails the tunnel, and a
 * tunnel with recent inbound traffic is not tested again.
 * Deterministic: the pending test table is inspected directly and every
 * deadline is injected.
 *
 */

#include <cassert>
#include <cstdint>
#include <memory>
#include <functional>
#include <mutex>
#include <vector>

#include "I2PEndian.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "Timestamp.h"

namespace i2p
{
namespace tunnel
{
	struct TunnelPoolTestAccess
	{
		struct AttemptCallbacks
		{
			std::function<void ()> drop;
			std::function<bool ()> retire;
		};

		static AttemptCallbacks InsertTest (TunnelPool & pool, uint32_t msgID, std::shared_ptr<OutboundTunnel> outbound,
			std::shared_ptr<InboundTunnel> inbound, uint64_t expiration,
			uint64_t sentTime = i2p::util::GetMonotonicMicroseconds ())
		{
			TunnelPool::TunnelTest test;
			test.authority = std::make_shared<const TunnelPool::TunnelTestAuthority> ();
			test.outbound = std::move (outbound);
			test.inbound = std::move (inbound);
			if (auto owner = pool.GetLocalDestination ()) test.reply.emplace (owner->ReplyKeyGeneration ());
			test.sentTime = sentTime;
			test.expiration = expiration;
			{
				std::lock_guard<std::mutex> l (pool.m_TestsMutex);
				assert (pool.m_Tests.emplace (msgID, test).second);
			}
			auto owner = pool.shared_from_this ();
			return { [owner, msgID, authority = test.authority] { owner->HandleTunnelTestDrop (msgID, authority); },
				[owner, msgID, authority = test.authority]
				{ return owner->RetireTunnelTest (msgID, authority).has_value (); } };
		}

		static size_t NumTests (const TunnelPool & pool)
		{
			std::lock_guard<std::mutex> l (pool.m_TestsMutex);
			return pool.m_Tests.size ();
		}

		static void RunTestTunnels (TunnelPool & pool, uint64_t ts) { pool.TestTunnels (ts); }

		static void AddInbound (TunnelPool & pool, std::shared_ptr<InboundTunnel> tunnel)
		{
			std::lock_guard<std::mutex> l (pool.m_InboundTunnelsMutex);
			pool.m_InboundTunnels.insert (std::move (tunnel));
		}

		static void AddOutbound (TunnelPool & pool, std::shared_ptr<OutboundTunnel> tunnel)
		{
			std::lock_guard<std::mutex> l (pool.m_OutboundTunnelsMutex);
			pool.m_OutboundTunnels.insert (std::move (tunnel));
		}

		static size_t InboundSize (const TunnelPool & pool)
		{
			std::lock_guard<std::mutex> l (pool.m_InboundTunnelsMutex);
			return pool.m_InboundTunnels.size ();
		}

		static size_t OutboundSize (const TunnelPool & pool)
		{
			std::lock_guard<std::mutex> l (pool.m_OutboundTunnelsMutex);
			return pool.m_OutboundTunnels.size ();
		}
	};
}
}

namespace
{
using namespace i2p::data;
using namespace i2p::tunnel;

std::shared_ptr<const IdentityEx> MakePeer ()
{
	return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		.GetPublic ();
}

struct EstablishedPair
{
	std::shared_ptr<OutboundTunnel> outbound;
	std::shared_ptr<InboundTunnel> inbound;
};

EstablishedPair MakeEstablishedPair ()
{
	std::vector<std::shared_ptr<const IdentityEx>> peers { MakePeer (), MakePeer () };
	auto outbound = std::make_shared<OutboundTunnel> (std::make_shared<TunnelConfig> (peers, 1, IdentHash { }));
	outbound->SetState (eTunnelStateEstablished);
	auto inboundPeers = peers;
	auto inbound = std::make_shared<InboundTunnel> (
		std::make_shared<TunnelConfig> (inboundPeers, i2p::data::RouterInfo::eAllTransports));
	inbound->SetState (eTunnelStateEstablished);
	return { outbound, inbound };
}

void TestPendingTestsSurviveTicks ()
{
	auto pool = std::make_shared<TunnelPool> (2, 2, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	TunnelPoolTestAccess::AddOutbound (*pool, pair.outbound);
	TunnelPoolTestAccess::AddInbound (*pool, pair.inbound);

	const uint64_t now = i2p::util::GetMonotonicMicroseconds ();
	TunnelPoolTestAccess::InsertTest (*pool, 1, pair.outbound, pair.inbound, now + 5000000);
	assert (TunnelPoolTestAccess::NumTests (*pool) == 1);

	using Access = TunnelPoolTestAccess;
	Access::RunTestTunnels (*pool, i2p::util::GetSecondsSinceEpoch ());
	// The deadline has not passed: the test is kept and no strike is
	// applied.
	assert (Access::NumTests (*pool) == 1);
	assert (pair.outbound->GetTestStrikes () == 0);
	assert (pair.inbound->GetTestStrikes () == 0);
	assert (pair.outbound->GetState () == eTunnelStateEstablished);

	tunnels.DeleteTunnelPool (pool);
}

void TestStrikeLadder ()
{
	auto pool = std::make_shared<TunnelPool> (2, 2, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	TunnelPoolTestAccess::AddOutbound (*pool, pair.outbound);
	TunnelPoolTestAccess::AddInbound (*pool, pair.inbound);

	const uint64_t past = i2p::util::GetMonotonicMicroseconds ();
	for (int strike = 1; strike < TUNNEL_POOL_TEST_STRIKES; ++strike)
	{
		TunnelPoolTestAccess::InsertTest (*pool, static_cast<uint32_t> (strike), pair.outbound, pair.inbound, past);
		TunnelPoolTestAccess::RunTestTunnels (*pool, i2p::util::GetSecondsSinceEpoch ());
		assert (pair.outbound->GetTestStrikes () == strike);
		assert (pair.inbound->GetTestStrikes () == strike);
		// A suspicion is not a failure: the tunnels stay in service.
		assert (pair.outbound->GetState () == eTunnelStateEstablished);
		assert (pair.inbound->GetState () == eTunnelStateEstablished);
		assert (TunnelPoolTestAccess::OutboundSize (*pool) == 1);
		assert (TunnelPoolTestAccess::InboundSize (*pool) == 1);
	}

	// The last strike fails both tunnels and removes them from the pool.
	TunnelPoolTestAccess::InsertTest (*pool, 99, pair.outbound, pair.inbound, past);
	TunnelPoolTestAccess::RunTestTunnels (*pool, i2p::util::GetSecondsSinceEpoch ());
	assert (pair.outbound->GetTestStrikes () == TUNNEL_POOL_TEST_STRIKES);
	assert (pair.outbound->GetState () == eTunnelStateFailed);
	assert (pair.inbound->GetState () == eTunnelStateFailed);
	assert (!pair.outbound->IsEstablished ());
	assert (!pair.inbound->IsEstablished ());
	assert (TunnelPoolTestAccess::OutboundSize (*pool) == 0);
	assert (TunnelPoolTestAccess::InboundSize (*pool) == 0);

	tunnels.DeleteTunnelPool (pool);
}

void TestSuccessfulTestResetsStrikes ()
{
	auto pool = std::make_shared<TunnelPool> (2, 2, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	pair.outbound->AddTestStrike ();
	pair.inbound->AddTestStrike ();
	assert (pair.outbound->GetTestStrikes () == 1);

	const uint64_t now = i2p::util::GetMonotonicMicroseconds ();
	TunnelPoolTestAccess::InsertTest (*pool, 7, pair.outbound, pair.inbound, now + 60000000, now);
	assert (pool->ProcessTunnelTest (7, now));
	assert (pair.outbound->GetTestStrikes () == 0);
	assert (pair.inbound->GetTestStrikes () == 0);
	assert (pair.outbound->GetState () == eTunnelStateEstablished);
	assert (TunnelPoolTestAccess::NumTests (*pool) == 0);

	tunnels.DeleteTunnelPool (pool);
}

void TestTestFailedTunnelsAreNotPublished ()
{
	// A tunnel the legacy test path demoted must not appear in a LeaseSet.
	auto pool = std::make_shared<TunnelPool> (1, 1, 2, 2, 0, 0, false);
	auto good = MakeEstablishedPair ();
	auto demoted = MakeEstablishedPair ();
	demoted.inbound->SetState (eTunnelStateTestFailed);
	TunnelPoolTestAccess::AddInbound (*pool, demoted.inbound);
	TunnelPoolTestAccess::AddInbound (*pool, good.inbound);

	auto published = pool->GetInboundTunnels (8);
	assert (published.size () == 1);
	assert (published.front () == good.inbound);

	tunnels.DeleteTunnelPool (pool);
}

void TestRecentInboundTrafficSkipsTesting ()
{
	// Recent traffic must make a test redundant; the pure decision is
	// covered here so the pool wiring stays testable without a live
	// destination.
	const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
	assert (ShouldSkipTunnelTest (now, now));
	assert (!ShouldSkipTunnelTest (now, 0));
	assert (!ShouldSkipTunnelTest (now, now - 60 * 1000));
}

void TestStaleDropCannotRetireReplacement ()
{
	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	TunnelPoolTestAccess::AddOutbound (*pool, pair.outbound);
	TunnelPoolTestAccess::AddInbound (*pool, pair.inbound);
	const uint64_t deadline = i2p::util::GetMonotonicMicroseconds () + 60000000;
	auto old = TunnelPoolTestAccess::InsertTest (*pool, 77, pair.outbound, pair.inbound, deadline);
	assert (old.retire ());
	// Reuse the same wire ID, tunnel pair and deadline. Only local attempt
	// identity distinguishes the replacement from retained old callbacks.
	auto replacement = TunnelPoolTestAccess::InsertTest (*pool, 77, pair.outbound, pair.inbound, deadline);
	old.drop ();
	assert (!old.retire ());
	assert (TunnelPoolTestAccess::NumTests (*pool) == 1);
	assert (pair.outbound->GetState () == eTunnelStateEstablished);
	assert (TunnelPoolTestAccess::OutboundSize (*pool) == 1);
	replacement.drop ();
	assert (TunnelPoolTestAccess::NumTests (*pool) == 0);
	assert (pair.outbound->GetState () == eTunnelStateFailed);
	assert (TunnelPoolTestAccess::OutboundSize (*pool) == 0);
	// Repeated completion is inert after the matching attempt retired.
	replacement.drop ();
	assert (!replacement.retire ());
	tunnels.DeleteTunnelPool (pool);
}

void TestEchoCorrelation ()
{
	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	auto other = MakeEstablishedPair ();
	pair.outbound->AddTestStrike ();
	pair.inbound->AddTestStrike ();
	auto echo = i2p::CreateTunnelTestMsg (78);
	assert (echo);
	const auto sent = bufbe64toh (echo->GetPayload () + i2p::TUNNEL_TEST_TIMESTAMP_OFFSET);
	auto old = TunnelPoolTestAccess::InsertTest (*pool, 78, pair.outbound, pair.inbound, sent, sent);
	// No housekeeping tick yet. A matching but expired echo still
	// cannot convert a timeout into a successful test.
	assert (!pool->ProcessTunnelTest (78, sent));
	assert (old.retire ());
	TunnelPoolTestAccess::InsertTest (*pool, 78, pair.outbound, pair.inbound, sent + 7500000, sent);
	assert (!pool->ProcessTunnelTest (78, sent ? sent - 1 : sent + 1));
	pool->ProcessTunnelTest (nullptr);
	pool->ProcessTunnelTest (echo);
	echo->from = other.inbound;
	pool->ProcessTunnelTest (echo);
	echo->from = pair.inbound;
	--echo->len;
	pool->ProcessTunnelTest (echo);
	echo->len += 2;
	pool->ProcessTunnelTest (echo);
	--echo->len;
	assert (TunnelPoolTestAccess::NumTests (*pool) == 1);
	assert (pair.outbound->GetTestStrikes () == 1 && pair.inbound->GetTestStrikes () == 1);
	pool->ProcessTunnelTest (echo);
	assert (!TunnelPoolTestAccess::NumTests (*pool));
	assert (!pair.outbound->GetTestStrikes () && !pair.inbound->GetTestStrikes ());
	assert (!pool->ProcessTunnelTest (78, sent));
	tunnels.DeleteTunnelPool (pool);
}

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

void TestRetiredOwnerCannotScoreTunnels ()
{
	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	auto pair = MakeEstablishedPair ();
	auto owner = std::make_shared<TestOwner> ();
	pool->SetLocalDestination (owner);
	pair.outbound->SetTunnelPool (pool);
	pair.inbound->SetTunnelPool (pool);
	const auto sent = i2p::util::GetMonotonicMicroseconds ();
	using Access = TunnelPoolTestAccess;
	pair.outbound->AddTestStrike ();
	pair.inbound->AddTestStrike ();
	Access::InsertTest (*pool, 79, pair.outbound, pair.inbound, sent + 7500000, sent);
	auto dropped = Access::InsertTest (*pool, 80, pair.outbound, pair.inbound, sent + 7500000, sent);
	Access::InsertTest (*pool, 81, pair.outbound, pair.inbound, sent, sent);
	const auto previous = owner->run;
	owner->run = std::make_shared<const int> (2);
	assert (previous != owner->run);
	assert (!pool->ProcessTunnelTest (79, sent));
	dropped.drop ();
	Access::RunTestTunnels (*pool, i2p::util::GetSecondsSinceEpoch ());
	assert (!Access::NumTests (*pool));
	assert (pair.outbound->GetState () == eTunnelStateEstablished);
	assert (pair.outbound->GetTestStrikes () == 1 && pair.inbound->GetTestStrikes () == 1);
	Access::InsertTest (*pool, 82, pair.outbound, pair.inbound, sent + 7500000, sent);
	assert (pool->ProcessTunnelTest (82, sent));
	assert (!pair.outbound->GetTestStrikes () && !pair.inbound->GetTestStrikes ());
	auto detached = Access::InsertTest (*pool, 83, pair.outbound, pair.inbound, sent + 7500000, sent);
	pair.inbound->SetTunnelPool (nullptr);
	detached.drop ();
	assert (!Access::NumTests (*pool));
	assert (pair.outbound->GetState () == eTunnelStateEstablished);
	pair.outbound->SetTunnelPool (nullptr);
	tunnels.DeleteTunnelPool (pool);
}
}

int main ()
{
	TestPendingTestsSurviveTicks ();
	TestStrikeLadder ();
	TestSuccessfulTestResetsStrikes ();
	TestTestFailedTunnelsAreNotPublished ();
	TestRecentInboundTrafficSkipsTesting ();
	TestStaleDropCannotRetireReplacement ();
	TestEchoCorrelation ();
	TestRetiredOwnerCannotScoreTunnels ();
	return 0;
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tunnel build record table.
 *
 * Checks the short-build record plan, the hard hop-count guard in
 * Tunnel::Build (a path longer than the record table must fail without
 * sending) and the fail-closed record writer plus the exact
 * build-response count/length checks. Deterministic: no sockets,
 * threads or sleeps. The transports are switched to their offline state
 * explicitly: a tunnel build still hands its request to
 * i2p::transport::transports, whose io_context only exists after
 * Transports::Start(), and this test never starts it.
 *
 */

#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>

#include "Garlic.h"
#include "Identity.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelConfig.h"
#include "TunnelPool.h"

namespace i2p::tunnel
{
struct TunnelBuildEnvelopeTestAccess
{
	static void RefuseEnvelope (Tunnel & tunnel, const std::shared_ptr<OutboundTunnel> & carrier)
	{
		tunnel.BuildForReplyPool (42, carrier, nullptr,
			[] (std::shared_ptr<I2NPMessage> message, const uint8_t * key) -> std::shared_ptr<I2NPMessage>
			{
				assert (key && message && message->GetTypeID () == eI2NPShortTunnelBuild);
				return nullptr;
			});
	}

	static bool ClaimReply (Tunnel & tunnel) { return tunnel.ClaimPendingBuild (eTunnelStateBuildReplyReceived); }
};
}

namespace
{
using i2p::SHORT_TUNNEL_BUILD_RECORD_SIZE;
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

std::shared_ptr<TunnelPool> MakeReplyPool (const std::shared_ptr<TestOwner> & owner)
{
	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	pool->SetLocalDestination (owner);
	return pool;
}

std::shared_ptr<const IdentityEx> MakePeer ()
{
	return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		.GetPublic ();
}

std::vector<std::shared_ptr<const IdentityEx>> MakePeers (int count)
{
	std::vector<std::shared_ptr<const IdentityEx>> peers;
	for (int i = 0; i < count; ++i) peers.push_back (MakePeer ());
	return peers;
}

void TestTunnelIDs ()
{
	int calls = 0;
	assert (GenerateTunnelID ([&] () -> uint32_t { return ++calls == 1 ? 0 : UINT32_MAX; }) == UINT32_MAX);
	assert (calls == 2);
	calls = 0;
	try
	{
		GenerateTunnelID (
			[&] () -> uint32_t
			{
				++calls;
				return 0;
			});
		assert (false);
	}
	catch (const std::runtime_error &)
	{
		assert (calls == 8);
	}
	calls = 0;
	try
	{
		GenerateTunnelID (
			[&] () -> uint32_t
			{
				++calls;
				throw std::runtime_error ("provider");
			});
		assert (false);
	}
	catch (const std::runtime_error &)
	{
		assert (calls == 1);
	}
	const ZeroHopsTunnelConfig local;
	assert (local.GetTunnelID () && local.GetTunnelID () == local.GetNextTunnelID ());
}

void TestRecordPlan ()
{
	for (int hops = -1; hops <= 12; ++hops)
	{
		for (bool inbound : { false, true })
		{
			const auto plan = PlanTunnelBuildRecords (hops, inbound);
			if (hops <= 0 || hops > MAX_NUM_RECORDS)
			{
				// Anything the table cannot describe must be rejected before a byte
				// is written; the hop loop indexes the shuffled record map.
				assert (!plan.valid);
				continue;
			}
			assert (plan.valid);
			assert (plan.numHops == hops);
			if (inbound)
				assert (plan.insertPhonyRecord == (hops < MAX_NUM_RECORDS));
			else
				assert (!plan.insertPhonyRecord);
			const int hopsIncludingPhony = hops + (plan.insertPhonyRecord ? 1 : 0);
			assert (plan.numRecords
				== (hopsIncludingPhony <= STANDARD_NUM_RECORDS ? STANDARD_NUM_RECORDS : MAX_NUM_RECORDS));
			assert (plan.numRecords == STANDARD_NUM_RECORDS || plan.numRecords == MAX_NUM_RECORDS);
			// The invariant that was violated before the guard existed.
			assert (hopsIncludingPhony <= plan.numRecords);
			assert (plan.numRecords <= MAX_NUM_RECORDS);
		}
	}

	// An inbound path at the record limit needs no phony record, one below
	// it does, and the phony hop still fits.
	assert (!PlanTunnelBuildRecords (MAX_NUM_RECORDS, true).insertPhonyRecord);
	assert (PlanTunnelBuildRecords (MAX_INBOUND_HOPS, true).insertPhonyRecord);
	assert (PlanTunnelBuildRecords (MAX_INBOUND_HOPS, true).numRecords == MAX_NUM_RECORDS);
}

void TestOversizedBuildFailsClosed ()
{
	// Nine hops cannot be indexed by an eight-entry record map. The build
	// must fail before touching the message and must not send anything.
	auto config = std::make_shared<TunnelConfig> (MakePeers (MAX_NUM_RECORDS + 1), 1, IdentHash { });
	assert (config->GetNumHops () == MAX_NUM_RECORDS + 1);
	auto tunnel = std::make_shared<OutboundTunnel> (config);
	tunnel->Build (1);
	assert (tunnel->GetState () == eTunnelStateBuildFailed);
	assert (tunnel->GetNumBuildRecords () == 0);
	assert (!tunnel->IsEstablished ());
}

struct RecordingCarrier final : OutboundTunnel
{
	using OutboundTunnel::OutboundTunnel;
	std::shared_ptr<i2p::I2NPMessage> sent;

	void SendTunnelDataMsgs (const std::vector<TunnelMessageBlock> & blocks) override
	{
		assert (blocks.size () == 1 && blocks.front ().data && !sent);
		sent = blocks.front ().data;
	}
};

void TestBuildEnvelopeAndDrop ()
{
	// A full record table needs no phony local identity. Exercise
	// the inbound build without starting the router or transports.
	const auto peers = MakePeers (MAX_NUM_RECORDS);
	auto makeBuild = [&] { return std::make_shared<InboundTunnel> (std::make_shared<TunnelConfig> (peers)); };
	auto makeCarrier = [] (const auto & endpoint)
	{
		std::vector<std::shared_ptr<const IdentityEx>> route { endpoint };
		return std::make_shared<RecordingCarrier> (std::make_shared<TunnelConfig> (route, 1, IdentHash { }));
	};
	auto other = makeCarrier (MakePeer ());
	auto rejected = makeBuild ();
	TunnelBuildEnvelopeTestAccess::RefuseEnvelope (*rejected, other);
	assert (!other->sent && rejected->GetState () == eTunnelStateBuildFailed && !rejected->GetNumBuildRecords ());
	assert (!TunnelBuildEnvelopeTestAccess::ClaimReply (*rejected));

	auto wrapped = makeBuild ();
	wrapped->Build (43, other);
	assert (other->sent && other->sent->GetTypeID () == i2p::eI2NPGarlic && other->sent->onDrop);
	assert (wrapped->GetNumBuildRecords () == MAX_NUM_RECORDS);
	assert (TunnelBuildEnvelopeTestAccess::ClaimReply (*wrapped));
	assert (!TunnelBuildEnvelopeTestAccess::ClaimReply (*wrapped));
	auto late = other->sent->onDrop;
	other->sent->Drop ();
	assert (wrapped->GetState () == eTunnelStateBuildReplyReceived);
	wrapped->SetState (eTunnelStateEstablished);
	late ();
	assert (wrapped->GetState () == eTunnelStateEstablished);

	auto same = makeCarrier (peers.front ());
	auto direct = makeBuild ();
	TunnelBuildEnvelopeTestAccess::RefuseEnvelope (*direct, same);
	assert (same->sent && same->sent->GetTypeID () == i2p::eI2NPShortTunnelBuild);
	same->sent->Drop ();
	assert (direct->GetState () == eTunnelStateBuildFailed);
	assert (!TunnelBuildEnvelopeTestAccess::ClaimReply (*direct));
}

void TestValidBuildStoresRecordCount ()
{
	auto config = std::make_shared<TunnelConfig> (MakePeers (2), 7, IdentHash { });
	auto owner = std::make_shared<TestOwner> ();
	auto tunnel = std::make_shared<OutboundTunnel> (config);
	tunnel->SetTunnelPool (MakeReplyPool (owner));
	tunnel->Build (0x5A5A5A5AU);
	assert (tunnel->GetState () == eTunnelStatePending);
	assert (tunnel->GetNumBuildRecords () == STANDARD_NUM_RECORDS);

	std::vector<uint8_t> wrongCount (1 + MAX_NUM_RECORDS * SHORT_TUNNEL_BUILD_RECORD_SIZE, 0);
	wrongCount[0] = static_cast<uint8_t> (MAX_NUM_RECORDS);
	assert (!tunnel->HandleTunnelBuildResponse (wrongCount.data (), wrongCount.size ()));

	// Trailing bytes are rejected: the reply must be exactly the
	// advertised record table, otherwise the nonce/record mapping would be
	// ambiguous.
	std::vector<uint8_t> trailing (1 + STANDARD_NUM_RECORDS * SHORT_TUNNEL_BUILD_RECORD_SIZE + 1, 0);
	trailing[0] = static_cast<uint8_t> (STANDARD_NUM_RECORDS);
	assert (!tunnel->HandleTunnelBuildResponse (trailing.data (), trailing.size ()));

	// Truncated by one byte is rejected too.
	assert (!tunnel->HandleTunnelBuildResponse (trailing.data (), trailing.size () - 2));

	// Correct shape but unauthenticatable records: rejected, not
	// established.
	std::vector<uint8_t> exact (1 + STANDARD_NUM_RECORDS * SHORT_TUNNEL_BUILD_RECORD_SIZE, 0);
	exact[0] = static_cast<uint8_t> (STANDARD_NUM_RECORDS);
	assert (!tunnel->HandleTunnelBuildResponse (exact.data (), exact.size ()));
	assert (!tunnel->IsEstablished ());
}

void TestRecordWriterBounds ()
{
	auto config = std::make_shared<TunnelConfig> (MakePeers (2), 1, IdentHash { });
	auto * hop = config->GetFirstHop ();
	assert (hop);

	std::vector<uint8_t> records (STANDARD_NUM_RECORDS * SHORT_TUNNEL_BUILD_RECORD_SIZE, 0);
	hop->recordIndex = 0;
	assert (hop->CreateBuildRequestRecord (records.data (), STANDARD_NUM_RECORDS, 0x11223344U));

	const std::vector<uint8_t> before = records;
	// An index outside the table is refused and the buffer is left
	// untouched.
	hop->recordIndex = STANDARD_NUM_RECORDS;
	assert (!hop->CreateBuildRequestRecord (records.data (), STANDARD_NUM_RECORDS, 1));
	assert (std::memcmp (before.data (), records.data (), records.size ()) == 0);
	hop->recordIndex = -1;
	assert (!hop->CreateBuildRequestRecord (records.data (), STANDARD_NUM_RECORDS, 1));
	assert (std::memcmp (before.data (), records.data (), records.size ()) == 0);

	// A phony record fails closed while the router has no identity: it
	// must be zeroed instead of naming a null identity.
	ShortPhonyTunnelHopConfig phony;
	phony.recordIndex = 0;
	std::vector<uint8_t> phonyRecords (STANDARD_NUM_RECORDS * SHORT_TUNNEL_BUILD_RECORD_SIZE, 0xAA);
	assert (!phony.CreateBuildRequestRecord (phonyRecords.data (), STANDARD_NUM_RECORDS, 0));
	for (size_t i = 0; i < SHORT_TUNNEL_BUILD_RECORD_SIZE; ++i) assert (phonyRecords[i] == 0);
	// The untouched rest of the table keeps its contents.
	assert (phonyRecords[SHORT_TUNNEL_BUILD_RECORD_SIZE] == 0xAA);
}

void TestTooManyRecordsRejected ()
{
	auto config = std::make_shared<TunnelConfig> (MakePeers (1), 1, IdentHash { });
	auto owner = std::make_shared<TestOwner> ();
	auto tunnel = std::make_shared<OutboundTunnel> (config);
	tunnel->SetTunnelPool (MakeReplyPool (owner));
	tunnel->Build (1);
	assert (tunnel->GetNumBuildRecords () == STANDARD_NUM_RECORDS);

	std::vector<uint8_t> reply (1 + (MAX_NUM_RECORDS + 1) * SHORT_TUNNEL_BUILD_RECORD_SIZE, 0);
	reply[0] = static_cast<uint8_t> (MAX_NUM_RECORDS + 1);
	assert (!tunnel->HandleTunnelBuildResponse (reply.data (), reply.size ()));
}
}

int main ()
{
	// Build() delivers the request through the transports singleton. Nothing
	// in this test starts them, so establish the documented offline state
	// first; Transports::SendMessage() then drops the message instead of
	// posting to the io_context that Start() would have created.
	i2p::transport::transports.SetOnline (false);
	TestTunnelIDs ();
	TestRecordPlan ();
	TestOversizedBuildFailsClosed ();
	TestBuildEnvelopeAndDrop ();
	TestValidBuildStoresRecordCount ();
	TestRecordWriterBounds ();
	TestTooManyRecordsRejected ();
	return 0;
}

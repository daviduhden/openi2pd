/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2NP dispatcher admission policy.
 *
 * Checks the Java 2.14.0 MessageValidator window applied before an I2NP
 * message reaches a handler, the bounded decaying duplicate filter
 * keyed by message ID and expiration second (DecayingHashSet TIMER_MASK
 * form), the origin-dependent clove allow-list, the strict
 * DeliveryStatus and DataMessage payload lengths, the bounded garlic
 * queue predicate and the CreateI2NPMessage overflow behaviour. No
 * sockets, threads or sleeps are used.
 *
 */

#include <array>
#include <cassert>
#include <span>
#include <utility>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_set>

#include "I2NPProtocol.h"
#include "NetDb.hpp"
#include "Destination.h"
#include "Timestamp.h"
#include "Tunnel.h"

namespace i2p::data
{
// The friend declared by NetDb; only queue admission is exposed so the
// dispatch path can be observed without starting the netDb worker.
struct NetDbLifecycleTestAccess
{
	static void OpenAdmission (NetDb & database)
	{
		std::lock_guard lock (database.m_QueueAdmissionMutex);
		database.m_AcceptMessages = true;
	}
	static size_t Queued (NetDb & database) { return database.m_Queue.GetSize (); }
	static void Drain (NetDb & database)
	{
		std::list<std::shared_ptr<const I2NPMessage>> queued;
		database.m_Queue.GetWholeQueue (queued);
	}
};
} // namespace i2p::data

namespace
{
using namespace i2p;
using namespace i2p::client; // garlic queue bound and DataMessage length helpers

void ResetDispatchState ()
{
	GetI2NPDispatchCounters ().Reset ();
	GetI2NPRouterDuplicateFilter ().Clear ();
}

void TestDispatcherExpirationWindow ()
{
	// Java MessageValidator: 90 s in the past and 240 s in the future are
	// the boundaries and both are inclusive.
	const uint64_t now = 1'700'000'000'000ULL;
	assert (IsFreshI2NPExpiration (now, now));
	assert (IsFreshI2NPExpiration (now - I2NP_DISPATCH_MAX_AGE, now)); // exactly 90 s old
	assert (!IsFreshI2NPExpiration (now - I2NP_DISPATCH_MAX_AGE - 1, now));
	assert (IsFreshI2NPExpiration (now + I2NP_DISPATCH_MAX_FUTURE, now)); // exactly 240 s ahead
	assert (!IsFreshI2NPExpiration (now + I2NP_DISPATCH_MAX_FUTURE + 1, now));
	// A hostile 64-bit date must be rejected, not wrap into the window.
	assert (!IsFreshI2NPExpiration (UINT64_MAX, now));
	assert (!IsFreshI2NPExpiration (0, now));
}

void TestDispatchExpiryExemptsTunnelData ()
{
	// A TunnelData cell has no meaningful expiration; the endpoint
	// validates
	// the inner message after decryption.
	const uint8_t empty = 0;
	auto tunnelData = CreateI2NPMessage (eI2NPTunnelData, &empty, 0, 0x01020304);
	assert (tunnelData);
	tunnelData->SetExpiration (0);
	assert (!IsI2NPDispatchExpired (*tunnelData, 1'700'000'000'000ULL));

	// Every other type is subject to the window.
	const uint8_t payload[DELIVERY_STATUS_SIZE] = { };
	auto deliveryStatus = CreateI2NPMessage (eI2NPDeliveryStatus, payload, sizeof (payload), 1);
	assert (deliveryStatus);
	const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
	assert (!IsI2NPDispatchExpired (*deliveryStatus, now));
	deliveryStatus->SetExpiration (now - I2NP_DISPATCH_MAX_AGE - 1);
	assert (IsI2NPDispatchExpired (*deliveryStatus, now));
	deliveryStatus->SetExpiration (now + I2NP_DISPATCH_MAX_FUTURE + 1);
	assert (IsI2NPDispatchExpired (*deliveryStatus, now));
}

void TestDuplicateKeyMatrix ()
{
	const uint32_t msgID = 0x12345678;
	const uint64_t expiration = 1'700'000'000'000ULL;

	// Same ID and same expiration second: same key.
	assert (GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_ROUTER)
		== GetI2NPDuplicateKey (msgID, expiration + 999, I2NP_DUPLICATE_SALT_ROUTER));
	// A different expiration second is a different key, so a peer cannot
	// keep
	// one ID alive by resending it with a later date.
	assert (GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_ROUTER)
		!= GetI2NPDuplicateKey (msgID, expiration + 1000, I2NP_DUPLICATE_SALT_ROUTER));
	// A different message ID is a different key.
	assert (GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_ROUTER)
		!= GetI2NPDuplicateKey (msgID + 1, expiration, I2NP_DUPLICATE_SALT_ROUTER));
	// The per-context salt separates the router-wide filter from a
	// destination-scoped clove filter.
	assert (GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_ROUTER)
		!= GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_DESTINATION));
	// TIME_MASK drops the high bits of the expiration second, so dates one
	// 2^31-second cycle apart share a key (Java DecayingHashSet
	// semantics).
	const uint64_t wrapped = expiration + (static_cast<uint64_t> (I2NP_DUPLICATE_TIME_MASK) + 1) * 1000;
	assert (GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_ROUTER)
		== GetI2NPDuplicateKey (msgID, wrapped, I2NP_DUPLICATE_SALT_ROUTER));
}

void TestDuplicateFilterDecayAndBound ()
{
	I2NPDuplicateFilter filter (2, 10); // two entries, ten-second generations
	assert (!filter.CheckAndInsert (1, 1000)); // first sighting
	assert (filter.CheckAndInsert (1, 1000)); // duplicate
	assert (!filter.CheckAndInsert (2, 1000));
	assert (filter.GetSize () == 2);

	// Rotation moves the current generation to the previous one, so an
	// entry stays visible for one more window.
	assert (!filter.CheckAndInsert (3, 1011));
	assert (filter.CheckAndInsert (1, 1011));
	assert (filter.CheckAndInsert (2, 1011));

	// Second rotation drops the oldest generation entirely.
	assert (!filter.CheckAndInsert (4, 1022));
	assert (!filter.CheckAndInsert (1, 1022));

	// The hard bound evicts instead of growing.
	I2NPDuplicateFilter smallFilter (2, 3600);
	assert (!smallFilter.CheckAndInsert (10, 1));
	assert (!smallFilter.CheckAndInsert (11, 1));
	assert (!smallFilter.CheckAndInsert (12, 1));
	assert (smallFilter.GetSize () == 2);
	assert (!smallFilter.CheckAndInsert (13, 1)); // still bounded
	assert (smallFilter.GetSize () == 2);

	// Clear resets the generations and the rotation clock.
	smallFilter.Clear ();
	assert (smallFilter.GetSize () == 0);
	assert (!smallFilter.CheckAndInsert (10, 2));
}

void TestCloveAllowListByOrigin ()
{
	// Java InboundMessageDistributor.handleClove(): a tunnel-delivered
	// garlic
	// may carry data and control replies only.
	assert (IsAllowedCloveMessageType (eI2NPData, true));
	assert (IsAllowedCloveMessageType (eI2NPDeliveryStatus, true));
	assert (IsAllowedCloveMessageType (eI2NPDatabaseStore, true));
	assert (IsAllowedCloveMessageType (eI2NPDatabaseLookup, true));
	assert (IsAllowedCloveMessageType (eI2NPShortTunnelBuildReply, true));
	assert (!IsAllowedCloveMessageType (eI2NPTunnelTest, true));
	assert (!IsAllowedCloveMessageType (eI2NPTunnelData, true));
	assert (!IsAllowedCloveMessageType (eI2NPTunnelGateway, true));
	assert (!IsAllowedCloveMessageType (eI2NPShortTunnelBuild, true));
	assert (!IsAllowedCloveMessageType (eI2NPVariableTunnelBuild, true));

	// A garlic received directly from a peer is HandleGarlicMessageJob: it
	// may additionally carry a TunnelTest, but still no tunnel/build
	// request.
	assert (IsAllowedCloveMessageType (eI2NPData, false));
	assert (IsAllowedCloveMessageType (eI2NPTunnelTest, false));
	assert (!IsAllowedCloveMessageType (eI2NPTunnelData, false));
	assert (!IsAllowedCloveMessageType (eI2NPShortTunnelBuild, false));
}

void TestDispatcherDropsExpiredAndDuplicate ()
{
	using Access = i2p::data::NetDbLifecycleTestAccess;
	auto & database = i2p::data::netdb;
	Access::Drain (database);
	Access::OpenAdmission (database);
	ResetDispatchState ();
	assert (Access::Queued (database) == 0);

	const uint8_t payload[DATABASE_STORE_HEADER_SIZE] = { };
	auto store = CreateI2NPMessage (eI2NPDatabaseStore, payload, sizeof (payload), 0xAABBCCDD);
	assert (store);
	HandleI2NPMessage (store);
	assert (Access::Queued (database) == 1);
	assert (GetI2NPDispatchCounters ().duplicate.load () == 0);

	// The same message ID and expiration second is a duplicate.
	auto copy = CreateI2NPMessage (eI2NPDatabaseStore, payload, sizeof (payload), 0xAABBCCDD);
	assert (copy);
	copy->SetExpiration (store->GetExpiration ());
	HandleI2NPMessage (copy);
	assert (Access::Queued (database) == 1);
	assert (GetI2NPDispatchCounters ().duplicate.load () == 1);

	// A different message ID still reaches the handler.
	auto other = CreateI2NPMessage (eI2NPDatabaseStore, payload, sizeof (payload), 0xAABBCCDE);
	assert (other);
	HandleI2NPMessage (other);
	assert (Access::Queued (database) == 2);

	// An expired message is dropped before the handler, even with a fresh
	// ID.
	auto expired = CreateI2NPMessage (eI2NPDatabaseStore, payload, sizeof (payload), 0xAABBCCDF);
	assert (expired);
	expired->SetExpiration (i2p::util::GetMillisecondsSinceEpoch () - I2NP_DISPATCH_MAX_AGE - 1);
	HandleI2NPMessage (expired);
	assert (Access::Queued (database) == 2);
	assert (GetI2NPDispatchCounters ().expired.load () == 1);

	// A message dated far in the future is dropped as well.
	auto future = CreateI2NPMessage (eI2NPDatabaseStore, payload, sizeof (payload), 0xAABBCCE0);
	assert (future);
	future->SetExpiration (i2p::util::GetMillisecondsSinceEpoch () + I2NP_DISPATCH_MAX_FUTURE + 1);
	HandleI2NPMessage (future);
	assert (Access::Queued (database) == 2);
	assert (GetI2NPDispatchCounters ().expired.load () == 2);

	// A clove-delivered type outside the allow-list never reaches the
	// netDb.
	auto cloveLookup = CreateI2NPMessage (eI2NPTunnelData, payload, 0, 0xAABBCCE1);
	assert (cloveLookup);
	cloveLookup->fromClove = true;
	HandleI2NPMessage (cloveLookup);
	assert (GetI2NPDispatchCounters ().disallowedCloveType.load () == 1);

	Access::Drain (database);
	assert (Access::Queued (database) == 0);
	ResetDispatchState ();
}

void TestLookupRoleAndGeometry ()
{
	static_assert (NeedsNetDbPeer (eI2NPDatabaseStore));
	static_assert (NeedsNetDbPeer (eI2NPDatabaseLookup));
	static_assert (NeedsNetDbPeer (eI2NPDatabaseSearchReply));
	static_assert (NeedsNetDbPeer (eI2NPGarlic) && !NeedsNetDbPeer (eI2NPTunnelGateway));
	I2NPMessage empty;
	assert (!empty.HasHeader () && !CanQueueDatabaseLookup (empty, true, false));
	uint8_t payload[67] = { };
	auto message = CreateI2NPMessage (eI2NPDatabaseLookup, payload, sizeof (payload), 17);
	assert (message && message->HasHeader ());
	assert (!message->GetNetDbPeer ());
	message->directPeer = std::make_shared<i2p::data::IdentityEx> ();
	assert (!message->GetNetDbPeer ());
	message->directPeer = std::make_shared<i2p::data::IdentityEx> (i2p::data::Identity { });
	assert (message->GetNetDbPeer () && !message->GetBuildSender ());
	auto copy = CreateI2NPMessage (eI2NPDatabaseLookup, payload, sizeof (payload), 18);
	assert (copy);
	copy->directPeer = message->directPeer;
	*copy = *message;
	assert (!copy->directPeer);
	copy->directPeer = message->directPeer;
	copy->ToNTCP2 ();
	copy->FromNTCP2 ();
	assert (!copy->directPeer);
	message->SetTypeID (eI2NPData);
	assert (!message->GetNetDbPeer ());
	message->SetTypeID (eI2NPDatabaseLookup);
	for (unsigned flags = 0; flags <= UINT8_MAX; ++flags)
	{
		message->GetPayload ()[64] = static_cast<uint8_t> (flags);
		const auto type = flags & DATABASE_LOOKUP_TYPE_FLAGS_MASK;
		const bool typed = type == DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP || type == DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP;
		assert (CanQueueDatabaseLookup (*message, true, false));
		assert (CanQueueDatabaseLookup (*message, false, false) == typed);
		assert (!CanQueueDatabaseLookup (*message, false, true));
	}
	message->GetPayload ()[64] = DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP;
	message->fromClove = true;
	assert (message->GetCloveOrigin () == I2NPCloveOrigin::DirectGarlic);
	assert (message->GetNetDbPeer ());
	assert (CanQueueDatabaseLookup (*message, false, false));
	message->fromTunnel = true;
	assert (!message->GetNetDbPeer ());
	assert (!CanQueueDatabaseLookup (*message, false, false));
	assert (!CanQueueDatabaseLookup (*message, true, false));
	message->fromTunnel = false;
	assert (message->GetNetDbPeer ());
	--message->len;
	assert (!CanQueueDatabaseLookup (*message, true, false));
	message->len = message->offset + I2NP_HEADER_SIZE - 1;
	assert (!message->HasHeader ());
	HandleI2NPMessage (message);
	message->len = message->offset - 1;
	assert (!message->HasHeader ());
	message->len = message->maxLen + 1;
	assert (!message->HasHeader ());
}

void TestCreateI2NPMessageBounds ()
{
	std::unique_ptr<uint8_t[]> payload (new uint8_t[I2NP_MAX_MESSAGE_SIZE + 1]);
	memset (payload.get (), 0, I2NP_MAX_MESSAGE_SIZE + 1);

	// The largest payload that fits the largest buffer is accepted...
	const size_t maxPayload = I2NP_MAX_MESSAGE_SIZE - I2NP_HEADER_SIZE - 2;
	auto fits = CreateI2NPMessage (eI2NPData, payload.get (), maxPayload, 1);
	assert (fits);
	assert (fits->GetPayloadLength () == maxPayload);

	// ... one more byte is refused instead of returning a truncated
	// message.
	auto tooLong = CreateI2NPMessage (eI2NPData, payload.get (), maxPayload + 1, 2);
	assert (!tooLong);
	assert (GetI2NPDispatchCounters ().oversizedMessage.load () >= 1);

	// A null payload with a non-zero length is refused as well.
	assert (!CreateI2NPMessage (eI2NPData, nullptr, 4, 3));

	// The tunnel-delivered factory rejects a payload that does not fit
	// rather
	// than handing back an uninitialised message.
	auto fromTunnel = CreateI2NPMessage (payload.get (), I2NP_MAX_MESSAGE_SIZE + 1, nullptr);
	assert (!fromTunnel);
	auto exact = CreateI2NPMessage (payload.get (), maxPayload, nullptr);
	assert (exact);
	assert (exact->GetLength () == maxPayload);

	ResetDispatchState ();
}

i2p::data::IdentHash MakeHash (uint32_t value)
{
	i2p::data::IdentHash hash;
	hash.Fill (0);
	htobe32buf (hash, value);
	return hash;
}

void TestLeaseSetLookupExcludedPeerCap ()
{
	// Java DatabaseLookupMessage.writeMessageBody() rejects more than
	// MAX_NUM_PEERS (512) exclusions; it must not reset the count to zero.
	const auto replyTunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
	assert (replyTunnel->GetNextTunnelID () != 0);
	const std::array<uint8_t, 32> replyKey { 0x5a };
	const i2p::data::IdentHash dest = MakeHash (0x12345678);

	std::unordered_set<i2p::data::IdentHash> excluded;
	for (uint32_t i = 1; i <= DATABASE_LOOKUP_MAX_NUM_PEERS; ++i) excluded.insert (MakeHash (i));
	auto accepted = CreateLeaseSetDatabaseLookupMsg (dest, excluded, replyTunnel, replyKey.data (), 0x1122334455667788ULL);
	assert (accepted);
	assert (accepted->GetTypeID () == eI2NPDatabaseLookup);
	assert (accepted->GetPayloadLength () == 112 + DATABASE_LOOKUP_MAX_NUM_PEERS * 32);
	assert (bufbe16toh (accepted->GetPayload () + 69) == DATABASE_LOOKUP_MAX_NUM_PEERS);
	assert (accepted->GetPayload ()[64]
		== (DATABASE_LOOKUP_DELIVERY_FLAG | DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP | DATABASE_LOOKUP_RATCHET_FLAG));

	// One more exclusion exceeds Java's serialization limit: fail closed
	// instead of emitting a zero-exclusion lookup.
	excluded.insert (MakeHash (DATABASE_LOOKUP_MAX_NUM_PEERS + 1));
	assert (!CreateLeaseSetDatabaseLookupMsg (dest, excluded, replyTunnel, replyKey.data (), 1));
	assert (!CreateLeaseSetDatabaseLookupMsg (dest, excluded, replyTunnel, replyKey.data (), 2));
}

void TestCompactCloveExpiration ()
{
	// Java fromRawByteArrayNTCP2(): unsigned seconds * 1000 + 500.
	assert (GetCompactI2NPExpiration (0) == 500);
	assert (GetCompactI2NPExpiration (1) == 1500);
	assert (GetCompactI2NPExpiration (UINT32_MAX) == I2NP_COMPACT_EXPIRATION_MAX);
	assert (I2NP_COMPACT_EXPIRATION_MAX == 4'294'967'295'500ULL);
	assert (ClampCompactI2NPExpiration (0) == 0);
	const uint64_t expiration = i2p::util::GetMillisecondsSinceEpoch () + 60'000;
	assert (ClampCompactI2NPExpiration (expiration) == expiration);
	assert (ClampCompactI2NPExpiration (UINT64_MAX) == I2NP_COMPACT_EXPIRATION_MAX);

	// Writer rounding matches Java (expiration + 500) / 1000 with
	// saturation of both the millisecond addition and uint32 output.
	assert (GetCompactI2NPExpirationSeconds (0) == 0);
	assert (GetCompactI2NPExpirationSeconds (499) == 0);
	assert (GetCompactI2NPExpirationSeconds (500) == 1);
	assert (GetCompactI2NPExpirationSeconds (1499) == 1);
	assert (GetCompactI2NPExpirationSeconds (1500) == 2);
	assert (GetCompactI2NPExpirationSeconds (UINT64_MAX) == UINT32_MAX);
	assert (GetCompactI2NPExpirationSeconds (I2NP_COMPACT_EXPIRATION_MAX) == UINT32_MAX);
	const uint32_t roundTripSeconds = 1'700'000'100;
	const uint64_t reconstructed = GetCompactI2NPExpiration (roundTripSeconds);
	assert (reconstructed == static_cast<uint64_t> (roundTripSeconds) * 1000ULL + 500ULL);
	assert (GetCompactI2NPExpirationSeconds (reconstructed) == roundTripSeconds + 1);

	// Java InboundMessageDistributor forwarding keeps an unexpired date or
	// extends an older clove to now + 20 s without overflow.
	const uint64_t now = 1'700'000'000'000ULL;
	assert (GetCloveForwardExpiration (now + 60'000, now) == now + 60'000);
	assert (GetCloveForwardExpiration (now - 70'000, now) == now + 20'000);
	assert (GetCloveForwardExpiration (0, UINT64_MAX) == UINT64_MAX);

	// ROUTER/TUNNEL clove type filter matches InboundMessageDistributor.
	assert (IsAllowedTargetedCloveMessageType (eI2NPDatabaseStore));
	assert (IsAllowedTargetedCloveMessageType (eI2NPDatabaseSearchReply));
	assert (IsAllowedTargetedCloveMessageType (eI2NPDeliveryStatus));
	assert (IsAllowedTargetedCloveMessageType (eI2NPTunnelBuildReply));
	assert (IsAllowedTargetedCloveMessageType (eI2NPVariableTunnelBuildReply));
	assert (IsAllowedTargetedCloveMessageType (eI2NPShortTunnelBuildReply));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPData));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPDatabaseLookup));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPTunnelTest));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPGarlic));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPTunnelData));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPTunnelGateway));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPTunnelBuild));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPVariableTunnelBuild));
	assert (!IsAllowedTargetedCloveMessageType (eI2NPShortTunnelBuild));

	const uint8_t payload[1] = { 0x5a };
	auto preserved = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x10203040, expiration);
	assert (preserved);
	assert (preserved->GetExpiration () == expiration);
	assert (preserved->GetMsgID () == 0x10203040);
	assert (preserved->GetPayloadLength () == 1 && preserved->GetPayload ()[0] == 0x5a);

	auto clamped = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x10203041, UINT64_MAX);
	assert (clamped);
	assert (clamped->GetExpiration () == I2NP_COMPACT_EXPIRATION_MAX);

	// Nullopt retains the normal header expiration.
	const uint64_t before = i2p::util::GetMillisecondsSinceEpoch ();
	auto defaulted = CreateI2NPMessage (eI2NPData, payload, sizeof (payload), 0x10203042);
	assert (defaulted);
	assert (defaulted->GetExpiration () >= before + I2NP_MESSAGE_EXPIRATION_TIMEOUT - 1000);
	assert (defaulted->GetExpiration () <= i2p::util::GetMillisecondsSinceEpoch () + I2NP_MESSAGE_EXPIRATION_TIMEOUT + 1000);

	// The synchronous clove scopes carry and restore both fields.
	assert (!GetCurrentI2NPCloveExpiration ());
	assert (!IsCurrentI2NPCloveFromTunnel ());
	{
		I2NPCloveOriginScope origin (true);
		assert (IsCurrentI2NPCloveFromTunnel ());
		{
			I2NPCloveExpirationScope scope (expiration);
			assert (GetCurrentI2NPCloveExpiration () && *GetCurrentI2NPCloveExpiration () == expiration);
			{
				I2NPCloveExpirationScope nested (UINT64_MAX);
				assert (GetCurrentI2NPCloveExpiration () == I2NP_COMPACT_EXPIRATION_MAX);
			}
			assert (GetCurrentI2NPCloveExpiration () && *GetCurrentI2NPCloveExpiration () == expiration);
		}
		assert (!GetCurrentI2NPCloveExpiration ());
		assert (IsCurrentI2NPCloveFromTunnel ());
	}
	assert (!GetCurrentI2NPCloveExpiration ());
	assert (!IsCurrentI2NPCloveFromTunnel ());
}

void TestFullHeaderChecksums ()
{
	ResetDispatchState ();
	// Historical Java 2.13.0 i2np-header-bad-checksum.hex. The
	// 2.14.1 typed DatabaseLookup reader is fast. Converting a
	// preserved opaque message at a zero-hop gateway checks it.
	std::array<uint8_t, I2NP_HEADER_SIZE + 67> wire { 2, 0x11, 0x22, 0x33, 0x44, 0, 0, 1, 0x8b, 0xcf, 0xe5, 0x68, 0, 0,
		0x43, 0x2e };
	for (uint8_t i = 0; i < 64; ++i) wire[I2NP_HEADER_SIZE + i] = i;
	assert (ValidateFullI2NPMessage (wire));
	assert (!ValidateFullI2NPMessage (wire, I2NPReadMode::ConvertOpaque));
	assert (!ValidateFullI2NPMessage (std::span (wire).first (I2NP_HEADER_SIZE - 1)));
	assert (!ValidateFullI2NPMessage (std::span (wire).first (wire.size () - 1)));
	--wire[I2NP_HEADER_SIZE_OFFSET + 1];
	assert (!ValidateFullI2NPMessage (wire, I2NPReadMode::ForwardOpaque));
	assert (GetI2NPDispatchCounters ().invalidFullLength.load () == 3);

	for (auto type : { eI2NPTunnelBuild, eI2NPTunnelBuildReply, eI2NPVariableTunnelBuild, eI2NPVariableTunnelBuildReply,
			 eI2NPShortTunnelBuild, eI2NPShortTunnelBuildReply })
	{
		auto msg = CreateI2NPMessage (type, wire.data () + I2NP_HEADER_SIZE, 67, 1);
		assert (msg);
		std::span<const uint8_t> bytes (msg->GetBuffer (), msg->GetLength ());
		assert (ValidateFullI2NPMessage (bytes));
		assert (ValidateFullI2NPMessage (bytes, I2NPReadMode::ConvertOpaque));
		msg->GetHeader ()[I2NP_HEADER_CHKS_OFFSET] ^= 1;
		assert (!ValidateFullI2NPMessage (bytes));
		assert (ValidateFullI2NPMessage (bytes, I2NPReadMode::ForwardOpaque));
		// NTCP2 and SSU2 only carry the compact header.
		const uint64_t originalExpiration = msg->GetExpiration ();
		msg->ToNTCP2 ();
		msg->FromNTCP2 ();
		const uint64_t expectedExpiration = ((originalExpiration + 500ULL) / 1000ULL) * 1000ULL + 500ULL;
		assert (msg->GetExpiration () == expectedExpiration);
		assert (msg->GetTypeID () == type && msg->GetSize () == 67);
		assert (!msg->GetHeader ()[I2NP_HEADER_CHKS_OFFSET]);
	}
	assert (GetI2NPDispatchCounters ().invalidFullChecksum.load () == 7);
	ResetDispatchState ();
}

void TestStrictPayloadLengths ()
{
	// DeliveryStatus is exactly msgID + timestamp.
	assert (IsValidDeliveryStatusPayload (DELIVERY_STATUS_SIZE));
	assert (!IsValidDeliveryStatusPayload (0));
	assert (!IsValidDeliveryStatusPayload (DELIVERY_STATUS_SIZE - 1));
	assert (!IsValidDeliveryStatusPayload (DELIVERY_STATUS_SIZE + 1));

	auto deliveryStatus = CreateDeliveryStatusMsg (0x11223344);
	assert (deliveryStatus);
	assert (deliveryStatus->GetPayloadLength () == DELIVERY_STATUS_SIZE);
	assert (IsValidDeliveryStatusPayload (deliveryStatus->GetPayloadLength ()));

	// DataMessage: the declared length is the whole payload, no trailing
	// bytes.
	assert (IsValidDataMessageLength (0, 4));
	assert (IsValidDataMessageLength (10, 14));
	assert (!IsValidDataMessageLength (11, 14));
	assert (!IsValidDataMessageLength (9, 14));
	assert (!IsValidDataMessageLength (0, 3)); // cannot even hold the length
}

void TestGarlicQueueBound ()
{
	assert (MAX_INCOMING_GARLIC_QUEUE >= 64);
	for (size_t size = 0; size < MAX_INCOMING_GARLIC_QUEUE; size++) assert (!IsIncomingGarlicQueueFull (size));
	assert (IsIncomingGarlicQueueFull (MAX_INCOMING_GARLIC_QUEUE));
	assert (IsIncomingGarlicQueueFull (MAX_INCOMING_GARLIC_QUEUE + 1000));

	IncomingGarlicQueue queue;
	using Ticket = IncomingGarlicQueue::Ticket;
	Ticket pending;
	size_t wakes = 0;
	auto post = [&] (Ticket ticket)
	{
		pending = ticket;
		++wakes;
	};
	auto message = [] (uint32_t id)
	{
		const uint8_t payload = 0;
		auto msg = CreateI2NPMessage (eI2NPData, &payload, 1, id);
		assert (msg);
		return msg;
	};
	struct PostFailure
	{
	};
	Ticket failed;
	try
	{
		queue.Push (message (1),
			[&failed] (Ticket ticket)
			{
				failed = ticket;
				throw PostFailure { };
			});
		assert (false);
	}
	catch (const PostFailure &)
	{
	}
	assert (!failed.run.expired () && queue.Size () == 0 && queue.Dropped () == 0);

	std::weak_ptr<I2NPMessage> oldest;
	for (uint32_t id = 1; id <= MAX_INCOMING_GARLIC_QUEUE + 1; ++id)
	{
		auto msg = message (id);
		if (id == 1)
		{
			// A pool deleter may inspect the producer queue. It must
			// see a fully installed replacement outside the lock.
			oldest = msg;
			auto * raw = msg.get ();
			msg = std::shared_ptr<I2NPMessage> (raw,
				[owner = std::move (msg), &queue] (I2NPMessage *) mutable
				{
					assert (queue.Size () == MAX_INCOMING_GARLIC_QUEUE);
					owner.reset ();
				});
		}
		queue.Push (std::move (msg), post);
	}
	assert (wakes == 1 && oldest.expired ());
	// A failed scheduler may have retained a runnable copy.
	queue.Drain (failed, [] (auto) { assert (false); });
	assert (queue.Size () == MAX_INCOMING_GARLIC_QUEUE && queue.Dropped () == 1);
	const auto first = pending;
	uint32_t expected = 2;
	queue.Drain (first,
		[&] (auto msg)
		{
			assert (msg->GetMsgID () == expected);
			if (expected == 2) queue.Push (message (500), post);
			++expected;
		});
	assert (expected == MAX_INCOMING_GARLIC_QUEUE + 2 && wakes == 2 && queue.Size () == 1);

	queue.Drain (first, [] (auto) { assert (false); });
	assert (queue.Size () == 1);
	const auto stale = pending;
	queue.Stop ();
	queue.Push (message (501), post);
	assert (stale.run.expired () && queue.Size () == 0 && wakes == 2);
	queue.Start ();
	queue.Push (message (502), post);
	queue.Drain (stale, [] (auto) { assert (false); });
	assert (wakes == 3 && queue.Size () == 1);
	queue.Drain (pending, [] (auto msg) { assert (msg->GetMsgID () == 502); });
	assert (queue.Size () == 0 && queue.Dropped () == 1);

	queue.Push (message (503), post);
	queue.Push (message (504), post);
	// Revocation must work while another holder pins the old run.
	const auto retained = pending.run.lock ();
	assert (retained);
	size_t delivered = 0;
	queue.Drain (pending,
		[&] (auto msg)
		{
			++delivered;
			assert (msg->GetMsgID () == 503);
			queue.Stop ();
			queue.Start ();
			queue.Push (message (505), post);
		});
	assert (delivered == 1 && queue.Size () == 1);
	queue.Drain (pending, [] (auto msg) { assert (msg->GetMsgID () == 505); });
}
} // namespace

int main ()
{
	TestDispatcherExpirationWindow ();
	TestDispatchExpiryExemptsTunnelData ();
	TestDuplicateKeyMatrix ();
	TestDuplicateFilterDecayAndBound ();
	TestCloveAllowListByOrigin ();
	TestDispatcherDropsExpiredAndDuplicate ();
	TestLookupRoleAndGeometry ();
	TestCreateI2NPMessageBounds ();
	TestLeaseSetLookupExcludedPeerCap ();
	TestCompactCloveExpiration ();
	TestFullHeaderChecksums ();
	TestStrictPayloadLengths ();
	TestGarlicQueueBound ();
	return 0;
}

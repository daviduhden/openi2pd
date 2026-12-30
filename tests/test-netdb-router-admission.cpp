/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: netDb RouterInfo admission bounds.
 *
 * Checks the hard store cap for new unsolicited RouterInfos (an update
 * of an existing key and a reseed insert are still allowed), the
 * transport flood admission (only a floodfill forwards a requested
 * flood), and that router selection never creates or loads a peer
 * profile while holding a container lock. Concurrent stores must keep
 * the newest signed descriptor regardless of completion order.
 *
 */

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

#include "Base.h"
#include "Blocklist.h"
#include "FS.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "NetDb.hpp"
#include "PersistentStorage.h"
#include "Profiling.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "TemporaryDirectory.h"
#include "Timestamp.h"

namespace i2p::data
{
// The friend declared by NetDb; the test drives only deterministic
// helpers.
struct NetDbLifecycleTestAccess
{
	// Fill the RouterInfo map with placeholder slots so the hard cap can
	// be reached without signing hundreds of descriptors. A null slot is
	// an ordinary "no cached object" entry for every reader.
	static void FillWithPlaceholders (NetDb & database, size_t total)
	{
		std::lock_guard lock (database.m_RouterInfosMutex);
		uint32_t seed = 0x1000;
		while (database.m_RouterInfos.size () < total)
		{
			IdentHash hash;
			hash.Fill (0);
			htobe32buf (hash, seed++);
			database.m_RouterInfos.emplace (hash, nullptr);
		}
	}
	static void InsertStored (NetDb & database, const std::shared_ptr<RouterInfo> & router)
	{
		std::lock_guard lock (database.m_RouterInfosMutex);
		database.m_RouterInfos[router->GetIdentHash ()] = router;
	}
	static void InsertFloodfill (NetDb & database, const std::shared_ptr<RouterInfo> & router)
	{
		std::lock_guard lock (database.m_FloodfillsMutex);
		database.m_Floodfills.Insert (router);
	}
	static bool Enough (const NetDb & database, const RouterInfoUsePolicy & policy, size_t required)
	{
		return database.HasUsableFloodfills (policy, required);
	}
	static auto WithReferral (const NetDb & database, const IdentHash & key,
		const std::unordered_set<IdentHash> & tried, const IdentHash & hint)
	{
		return database.SelectFloodfill (key, tried, false, { &hint, 1 });
	}
	static bool Import (NetDb & database, const std::vector<uint8_t> & buffer)
	{
		return database.ImportReseedRouter (buffer.data (), static_cast<int> (buffer.size ()));
	}
	static void SetReseeding (NetDb & database, bool reseeding)
	{
		database.m_IsReseeding.store (reseeding, std::memory_order_relaxed);
	}
	static bool Evict (NetDb & database, const std::shared_ptr<RouterInfo> & candidate)
	{
		std::list<std::string> removals;
		const bool removed = database.RemoveForPressure (candidate, removals);
		assert (removed ? removals.size () == 1 && removals.front () == candidate->GetIdentHash ().ToBase64 ()
						: removals.empty ());
		return removed;
	}
};

struct NetDbRequestTestAccess
{
	static void CheckPendingLookupIndex ()
	{
		auto service = std::make_shared<NetDbRequests> ();
		service->m_Accepting.store (true);
		IdentHash key;
		key.Fill (0x6B);
		assert (!service->IsPendingRouterInfoLookup (key));
		auto request = service->CreateRequest (key, false, true);
		assert (request && service->IsPendingRouterInfoLookup (key));
		// Coalescing an active request keeps the pending lookup.
		assert (!service->CreateRequest (key, false, true));
		assert (service->IsPendingRouterInfoLookup (key));
		service->FinishMiss (request, false);
		assert (!service->IsPendingRouterInfoLookup (key));
		auto replacement = service->CreateRequest (key, false, true);
		assert (replacement && service->IsPendingRouterInfoLookup (key));
		service->Stop ();
		assert (!service->IsPendingRouterInfoLookup (key));
	}
};
}

namespace
{
using namespace i2p;
using namespace i2p::data;

void AppendBe16 (std::vector<uint8_t> & out, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe64 (std::vector<uint8_t> & out, uint64_t value)
{
	uint8_t encoded[8];
	htobe64buf (encoded, value);
	out.insert (out.end (), encoded, encoded + sizeof (encoded));
}

void AppendParam (std::string & out, std::string_view key, std::string_view value)
{
	assert (key.size () <= 255 && value.size () <= 255);
	out.push_back (static_cast<char> (key.size ()));
	out.append (key);
	out.push_back ('=');
	out.push_back (static_cast<char> (value.size ()));
	out.append (value);
	out.push_back (';');
}

// A storage-only descriptor or a selectable SSU2 peer.
std::vector<uint8_t> BuildRouterInfo (const PrivateKeys & keys, uint64_t published, const char * caps,
	bool withAddress = false, std::string_view host = "8.8.8.8", std::string_view version = "2.14.0")
{
	std::vector<uint8_t> body;
	AppendBe64 (body, published);
	body.push_back (withAddress ? 1 : 0);
	if (withAddress)
	{
		body.push_back (8); // cost
		AppendBe64 (body, 0); // date
		body.insert (body.end (), { 4, 'S', 'S', 'U', '2' });
		std::string options;
		AppendParam (options, "host", host);
		AppendParam (options, "i", ByteStreamToBase64 (std::vector<uint8_t> (32, 0x22).data (), 32));
		AppendParam (options, "port", "12345");
		AppendParam (options, "s", ByteStreamToBase64 (std::vector<uint8_t> (32, 0x11).data (), 32));
		AppendParam (options, "v", "2");
		AppendBe16 (body, static_cast<uint16_t> (options.size ()));
		body.insert (body.end (), options.begin (), options.end ());
	}
	body.push_back (0); // peers

	std::string properties;
	AppendParam (properties, "caps", caps);
	AppendParam (properties, "netId", std::to_string (i2p::context.GetNetID ()));
	AppendParam (properties, "router.version", version);
	AppendBe16 (body, static_cast<uint16_t> (properties.size ()));
	body.insert (body.end (), properties.begin (), properties.end ());

	std::vector<uint8_t> buffer;
	auto identity = keys.GetPublic ();
	assert (identity);
	const auto identityOffset = buffer.size ();
	buffer.resize (identityOffset + identity->GetFullLen ());
	assert (identity->ToBuffer (buffer.data () + identityOffset, identity->GetFullLen ()) == identity->GetFullLen ());
	buffer.insert (buffer.end (), body.begin (), body.end ());

	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

void TestRestoredPeerFinalWrite ()
{
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto bytes = BuildRouterInfo (keys, i2p::util::GetMillisecondsSinceEpoch (), "O", true);
	auto router = std::make_shared<RouterInfo> (bytes.data (), bytes.size ());
	assert (router->IsUpdated () && router->GetCompatibleTransports (true));
	router->SetUnreachable (true);
	NetDb database;
	NetDbLifecycleTestAccess::InsertStored (database, router);
	unsigned writes = 0;
	InstallArtifactStorage (
		[&] (StorageArtifact kind, std::string_view name, std::span<const uint8_t> snapshot)
		{
			assert (kind == StorageArtifact::RouterInfoCache && name == router->GetIdentHashBase64 ());
			assert (snapshot.size () == bytes.size () && !std::memcmp (snapshot.data (), bytes.data (), bytes.size ()));
			++writes;
			return true;
		}, { });
	// The minimum peer floor revives the only reachable transport.
	// Its signed buffer still belongs to the final write pass.
	database.Stop ();
	ClearArtifactStorage ();
	assert (writes == 1 && !router->IsUpdated () && !router->IsUnreachable ());
}

void TestAutomaticFloodfill ()
{
	using Clock = FloodfillHealth::Clock;
	FloodfillHealth health;
	i2p::util::ClockStatus status;
	assert (health.CheckClock (status, 0) == Clock::Unknown);
	IdentHash a, b, c;
	a.Fill (1);
	b.Fill (2);
	c.Fill (3);
	health.Observe (a, -9, 0);
	health.Observe (b, 9, 1);
	health.Observe (a, 0, 2);
	assert (health.CheckClock (status, 2000) == Clock::Unknown);
	health.Observe (c, 1, 3);
	assert (health.CheckClock (status, 3000) == Clock::Healthy);
	assert (health.CheckClock (status, 901000) == Clock::Unknown);
	status.consensusMs = 901000;
	assert (health.CheckClock (status, 901000) == Clock::Healthy);
	status.targetMs = -10000;
	assert (health.CheckClock (status, 901000) == Clock::Skewed);
	status.targetMs = 0;
	status.appliedMs = 10000;
	assert (health.CheckClock (status, 901000) == Clock::Skewed);
	status.appliedMs = 0;
	health.Observe (b, 10, 902);
	assert (health.CheckClock (status, 902000) == Clock::Healthy);
	health.Observe (a, 10, 903);
	health.Observe (c, 12, 904);
	assert (health.CheckClock (status, 904000) == Clock::Skewed);
	assert (!health.CheckTransit (500, 60));
	assert (health.CheckTransit (501, 120));
	assert (health.CheckTransit (501, 1019));
	assert (!health.CheckTransit (501, 1020));
	assert (health.CheckTransit (502, 1080));
	assert (!health.CheckTransit (0, 1140));
	FloodfillConditions inputs { 7200, 128, 12, 99, true, true, true, false, Clock::Unknown, false };
	assert (!inputs.ShouldParticipate (false, 7200, 0));
	inputs.clock = Clock::Skewed;
	assert (!inputs.ShouldParticipate (true, 7201, 7200));
	inputs.clock = Clock::Healthy;
	assert (!inputs.ShouldParticipate (false, 7200, 0));
	assert (inputs.ShouldParticipate (true, 7200, 0));
	inputs.recentTransit = true;
	assert (inputs.ShouldParticipate (false, 7200, 0));
	inputs.floodfills = 100;
	assert (!inputs.ShouldParticipate (false, 7200, 0));
	assert (inputs.ShouldParticipate (true, 28800, 7200));
	inputs.floodfills = 201;
	assert (inputs.ShouldParticipate (true, 28799, 7200));
	assert (!inputs.ShouldParticipate (true, 28800, 7200));
	inputs.floodfills = 99;
	assert (!inputs.ShouldParticipate (false, 28799, 7200));
	for (auto gate : { &FloodfillConditions::reachable, &FloodfillConditions::lowLoad, &FloodfillConditions::accepting,
			 &FloodfillConditions::hidden })
	{
		auto failed = inputs;
		failed.*gate = !(failed.*gate);
		assert (!failed.ShouldParticipate (true, 7201, 7200));
		assert (!failed.ShouldParticipate (false, 7201, 0));
	}
	--inputs.peers;
	assert (!inputs.ShouldParticipate (false, 7200, 0));
	++inputs.peers;
	--inputs.sharedKiB;
	assert (!inputs.ShouldParticipate (false, 7200, 0));
	++inputs.sharedKiB;
	--inputs.uptime;
	assert (!inputs.ShouldParticipate (false, 7200, 0));
}

void TestPublicationPressure ()
{
	constexpr uint64_t minute = 60000;
	RouterExpiryPressure expiry { NETDB_MIN_ROUTERS, false, 1380 * minute };
	assert (!expiry.Weight ());
	expiry.remaining = NETDB_MAX_ROUTER_INFOS;
	assert (!expiry.Weight ());
	++expiry.remaining;
	assert (expiry.Weight () == 10 && expiry.Selected (9, 0, 0) && !expiry.Selected (10, 0, 0));
	assert (!expiry.OldEnough (expiry.nowMs - 30 * minute, false));
	assert (expiry.OldEnough (expiry.nowMs - 30 * minute - 1, false));
	assert (!expiry.OldEnough (expiry.nowMs - 12 * minute, true));
	assert (expiry.OldEnough (expiry.nowMs - 12 * minute - 1, true));
	expiry.floodfill = true;
	assert (!expiry.Weight ());
	expiry.remaining = 3 * NETDB_MAX_ROUTER_INFOS_FLOODFILL / 2;
	assert (expiry.Weight () == 64 && !expiry.Selected (0, 1, 2));
	assert (expiry.Selected (63, 2, 1));
	expiry.nowMs = 1439 * minute;
	assert (!expiry.Selected (63, 2, 1) && expiry.Selected (63, 2, 2));
	expiry.remaining *= 2;
	assert (expiry.Weight () == 115 && !expiry.Selected (115, 2, 2));

	constexpr auto cap = NETDB_MAX_ROUTER_INFOS;
	constexpr auto start = cap * 3 / 4;
	constexpr auto old = 1800000;
	static_assert (!RouterStoreDropWeight (start, false, old));
	static_assert (RouterStoreDropWeight (start + 1, false, old));
	static_assert (!RouterStoreDropWeight (cap - 1, false, 600000));
	static_assert (!RouterStoreDropWeight (cap - 1, true, old));
	static_assert (RouterStoreDropWeight (NETDB_MAX_ROUTER_INFOS_FLOODFILL - 1, true, old) > 0);
	static_assert (!RouterStoreDropWeight (cap, false, old));
	uint32_t last = 0;
	for (size_t count = start + 1; count < cap; ++count)
	{
		auto weight = RouterStoreDropWeight (count, false, old);
		assert (weight >= last && weight <= 96);
		assert (RouterStoreDropWeight (count, false, 600001) <= weight);
		last = weight;
	}
}

void TestRouterInfoStoreCap ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();

	NetDb database;
	auto original = BuildRouterInfo (keys, now - 60 * 1000, "O");
	// A valid identity prefix can precede an oversized descriptor.
	// Reject it before consulting an absent candidate identity.
	auto oversized = original;
	oversized.resize (MAX_RI_BUFFER_SIZE + 1);
	bool updated = true;
	assert (!database.AddRouterInfo (oversized.data (), oversized.size (), updated));
	assert (!updated && !database.AddRouterInfo (ident, oversized.data (), oversized.size ()));
	assert (!NetDbLifecycleTestAccess::Import (database, oversized) && !database.GetNumRouters ());
	assert (database.AddRouterInfo (ident, original.data (), original.size ()));
	assert (database.GetNumRouters () == 1);
	assert (!database.AddRouterInfo (oversized.data (), oversized.size (), updated));
	assert (!updated && database.GetNumRouters () == 1);

	// The global test context is not a floodfill, so the ordinary cap
	// applies.
	using Access = i2p::data::NetDbLifecycleTestAccess;
	Access::FillWithPlaceholders (database, NETDB_MAX_ROUTER_INFOS);
	assert (database.GetNumRouters () == static_cast<int> (NETDB_MAX_ROUTER_INFOS));

	auto otherKeys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto other = BuildRouterInfo (otherKeys, now, "O");
	updated = false;
	assert (!database.AddRouterInfo (other.data (), other.size (), updated));
	assert (database.GetRouterAgeStatus ().rejectedCapacity == 1);
	assert (!updated);
	assert (database.GetNumRouters () == static_cast<int> (NETDB_MAX_ROUTER_INFOS));

	// An update of an already stored key is never dropped by the cap.
	auto newer = BuildRouterInfo (keys, now, "O");
	updated = false;
	assert (database.AddRouterInfo (newer.data (), newer.size (), updated));
	assert (updated);

	// A reseed insert bypasses the cap: the verified SU3 payload is
	// already a bounded source and bootstrap must not be starved by a
	// flooded map.
	Access::SetReseeding (database, true);
	updated = false;
	assert (!database.AddRouterInfo (other.data (), other.size (), updated));
	assert (!updated);
	assert (Access::Import (database, other));
	assert (!Access::Import (database, other)); // Replay is not progress.
	assert (database.GetNumRouters () == static_cast<int> (NETDB_MAX_ROUTER_INFOS) + 1);
	auto victim = database.FindRouter (ident);
	assert (victim);
	victim->SetUpdated (false);
	assert (!Access::Evict (database, victim));
	Access::SetReseeding (database, false);
	auto successor
		= std::make_shared<RouterInfo> (netdb.NewRouterInfoBuffer (newer.data (), newer.size ()), newer.size ());
	Access::InsertStored (database, successor);
	assert (!Access::Evict (database, victim));
	assert (!Access::Evict (database, successor));
	successor->SetUpdated (false);
	assert (Access::Evict (database, successor));
	assert (!successor->IsUnreachable () && database.GetRouterAgeStatus ().pressureEvictions == 1);
}

void TestTransportFloodAdmission ()
{
	// Java PeerState.gotRI/PeerState2.gotRI: only a floodfill forwards a
	// received RouterInfo, and never a blocklisted/banned key.
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();

	assert (!IsRouterInfoFloodAdmitted (false, ident));
	assert (IsRouterInfoFloodAdmitted (true, ident));

	assert (AddRuntimeRouterBan (ident));
	assert (!IsRouterInfoFloodAdmitted (true, ident));
	assert (RemoveRuntimeRouterBan (ident));
	assert (IsRouterInfoFloodAdmitted (true, ident));

	NetDb database;
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto buffer = BuildRouterInfo (keys, now, "O");
	assert (database.AddRouterInfo (ident, buffer.data (), buffer.size ()));
	auto stored = database.FindRouter (ident);
	assert (stored);

	// The transport path refuses to flood while this router is not a
	// floodfill; the DatabaseStore path keeps its own accounting and is
	// not asserted here.
	assert (!database.FloodRouterInfoConditional (stored));
	assert (!database.FloodRouterInfoConditional (nullptr));
	// A banned key is refused by the unconditional path as well.
	assert (AddRuntimeRouterBan (ident));
	assert (!database.FloodRouterInfo (stored));
	assert (RemoveRuntimeRouterBan (ident));
}

void TestRouterFreshness ()
{
	const auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	constexpr uint64_t minute = 60000;
	const auto published = now - 28 * 60 * minute;
	auto bytes = BuildRouterInfo (keys, published, "O", true);
	auto peer = std::make_shared<RouterInfo> (bytes.data (), bytes.size ());
	auto empty = BuildRouterInfo (keys, published, "O");
	RouterInfo noAddress (empty.data (), empty.size ());
	RouterInfoUsePolicy policy { published, 0, 100, false };
	assert (policy.IsCurrent (noAddress) && !policy.CanSelect (noAddress));
	assert (policy.CanSelect (*peer));
	policy.nowMs = published - 2 * minute;
	assert (!policy.IsCurrent (*peer));
	++policy.nowMs;
	assert (policy.IsCurrent (*peer));
	policy.nowMs = published + 54 * minute;
	assert (!policy.IsCurrent (noAddress) && policy.CanSelect (*peer));
	policy.nowMs = published + 27 * 60 * minute;
	assert (!policy.IsCurrent (*peer));
	--policy.nowMs;
	assert (policy.IsCurrent (*peer));
	policy.uptime = NETDB_JAVA_UP_LONG_ENOUGH;
	policy.nowMs = published + 75 * minute;
	assert (!policy.IsCurrent (*peer));
	--policy.nowMs;
	assert (policy.CanSelect (*peer));
	policy.floodfill = true;
	policy.nowMs = published + 45 * minute;
	assert (policy.NeedsRefresh (*peer) && policy.CanSelect (*peer));
	--policy.nowMs;
	assert (!policy.NeedsRefresh (*peer));
	policy.nowMs = published + 60 * minute;
	assert (!policy.CanSelect (*peer));

	NetDb database;
	NetDbLifecycleTestAccess::InsertStored (database, peer);
	assert (database.GetNumRouters () == 1 && !database.FindRouter (ident));
	assert (!database.GetRandomRouter ());
	const auto status = database.GetRouterAgeStatus ();
	assert (status.sampled == 1 && status.expired == 1 && status.refreshDue == 1);
	auto current = BuildRouterInfo (keys, now, "O", true);
	assert (database.AddRouterInfo (ident, current.data (), current.size ()));
	auto replacement = database.FindRouter (ident);
	assert (replacement && replacement != peer && replacement->GetTimestamp () == now);
	assert (!database.GetRouterAgeStatus ().expired);
	bool visited = false;
	assert (database.VisitRandomRouterInfos ([&] (const auto & ri)
				{ return database.GetRouterUsePolicy ().CanSelect (*ri); },
				[&] (const auto & ri) { visited = database.FindRouter (ident) == ri; }, 1)
		== 1);
	assert (visited);

	auto middle = BuildRouterInfo (keys, now + 1, "O", true);
	auto newest = BuildRouterInfo (keys, now + 2, "O", true);
	{
		std::jthread concurrent ([&] { database.AddRouterInfo (ident, middle.data (), middle.size ()); });
		database.AddRouterInfo (ident, newest.data (), newest.size ());
	}
	auto latest = database.FindRouter (ident);
	assert (latest && latest->GetTimestamp () == now + 2);
	assert (replacement->GetTimestamp () == now);
}

void TestSelectionDoesNotLoadProfiles ()
{
	auto keys
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto ident = keys.GetPublic ()->GetIdentHash ();
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();

	NetDb database;
	auto buffer = BuildRouterInfo (keys, now - 60 * 1000, "O", true);
	assert (database.AddRouterInfo (ident, buffer.data (), buffer.size ()));
	auto stored = database.FindRouter (ident);
	assert (stored && stored->HasValidAddresses ());
	assert (!stored->HasProfile ());
	i2p::data::NetDbLifecycleTestAccess::InsertFloodfill (database, stored);
	assert (database.GetNumFloodfills () == 1);

	std::atomic<int> profileLoads { 0 };
	SetRouterProfileLoadObserverForTesting (
		[&profileLoads, &ident] (const IdentHash & hash)
		{
			if (hash == ident) ++profileLoads;
		});

	IdentHash target;
	target.Fill (0x5A);
	{
		std::unordered_set<IdentHash> excluded;
		auto closest = database.GetClosestFloodfill (target, excluded);
		assert (closest == stored);
		assert (profileLoads.load () == 0);
		assert (!stored->HasProfile ());
	}
	{
		std::unordered_set<IdentHash> excluded;
		auto closest = database.GetClosestFloodfills (target, 3, excluded);
		assert (closest.size () == 1);
		assert (closest.front () == ident);
		assert (profileLoads.load () == 0);
		assert (!stored->HasProfile ());
	}
	// Random selection applies the same filter map; it must not create a
	// profile either.
	for (int i = 0; i < 8; ++i) (void)database.GetRandomRouter ();
	assert (profileLoads.load () == 0);
	assert (!stored->HasProfile ());

	// Creating a profile is an explicit operation outside the selection
	// path.
	auto profile = stored->GetProfile ();
	assert (profile);
	assert (profileLoads.load () == 1);
	assert (stored->HasProfile ());
	SetRouterProfileLoadObserverForTesting (nullptr);
	auto addPeer = [&] (std::string_view host)
	{
		auto pair
			= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		auto hash = pair.GetPublic ()->GetIdentHash ();
		auto wire = BuildRouterInfo (pair, now, "O", true, host);
		assert (database.AddRouterInfo (hash, wire.data (), wire.size ()));
		auto peer = database.FindRouter (hash);
		assert (peer);
		NetDbLifecycleTestAccess::InsertFloodfill (database, peer);
		return peer;
	};
	auto sibling = addPeer ("8.8.8.9");
	std::unordered_set<IdentHash> tried { ident };
	assert (database.GetClosestFloodfill (target, tried) == sibling);
	auto independent = addPeer ("9.9.9.9");
	assert (database.GetClosestFloodfill (target, tried) == independent);
	tried.insert (independent->GetIdentHash ());
	assert (database.GetClosestFloodfill (target, tried) == sibling);
	// Even a verified hint must not override prefix diversity.
	sibling->SetFloodfill ();
	independent->SetFloodfill ();
	tried.erase (independent->GetIdentHash ());
	using Access = NetDbLifecycleTestAccess;
	assert (Access::WithReferral (database, target, tried, sibling->GetIdentHash ()) == independent);
	auto other = addPeer ("1.1.1.1");
	other->SetFloodfill ();
	auto use = database.GetRouterUsePolicy ();
	assert (Access::Enough (database, use, 3));
	assert (!Access::Enough (database, use, 4));
	use.nowMs += 28 * 3600000ULL;
	assert (!Access::Enough (database, use, 1));
	auto nearest = database.GetClosestFloodfill (target, tried);
	assert (nearest == independent || nearest == other);
	auto alternative = nearest == independent ? other : independent;
	assert (Access::WithReferral (database, target, tried, alternative->GetIdentHash ()) == alternative);
	tried.insert (alternative->GetIdentHash ());
	assert (Access::WithReferral (database, target, tried, alternative->GetIdentHash ()) == nearest);
}

void TestStoreTargetPredicateAndSelection ()
{
	const auto now = i2p::util::GetMillisecondsSinceEpoch ();
	auto make = [&] (const PrivateKeys & keys, std::string_view version, uint64_t published = 0)
	{
		auto bytes = BuildRouterInfo (keys, published ? published : now, "O", true, "8.8.8.8", version);
		auto router = std::make_shared<RouterInfo> (bytes.data (), bytes.size ());
		assert (!router->GetIdentHash ().IsZero ());
		return router;
	};
	auto ed = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto edOld
		= PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto dsa = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_DSA_SHA1, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto elg = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL);
	auto p256 = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC);
	auto valid = make (ed, "2.14.0");
	auto old = make (edOld, "0.9.61");
	auto dsaRouter = make (dsa, "2.14.0");
	auto elgRouter = make (elg, "2.14.0");
	auto p256Router = make (p256, "2.14.0");
	for (auto kind : { StoreTargetKind::RouterInfo, StoreTargetKind::LeaseSet2, StoreTargetKind::EncryptedLeaseSet2 })
	{
		assert (IsUsableStoreTarget (*valid, kind));
		assert (IsUsableStoreTarget (*elgRouter, kind));
		assert (!IsUsableStoreTarget (*old, kind));
		assert (!IsUsableStoreTarget (*dsaRouter, kind));
		assert (!IsUsableStoreTarget (*p256Router, kind));
	}

	// Selection filters store targets for store/lookup callers while the
	// legacy unfiltered neighbor-list call remains available.
	NetDb database;
	using Access = NetDbLifecycleTestAccess;
	for (const auto & router : { valid, old, dsaRouter })
	{
		router->SetFloodfill ();
		Access::InsertFloodfill (database, router);
	}
	std::unordered_set<IdentHash> excluded;
	const auto target = old->GetIdentHash ();
	assert (database.GetClosestFloodfill (target, excluded) == valid);
	std::unordered_set<IdentHash> rawExcluded, filteredExcluded;
	auto raw = database.GetClosestFloodfills (target, 3, rawExcluded, false, std::nullopt);
	const auto contains = [] (const auto & entries, const IdentHash & hash)
	{ return std::find (entries.begin (), entries.end (), hash) != entries.end (); };
	const auto validHash = valid->GetIdentHash ();
	const auto oldHash = old->GetIdentHash ();
	const auto dsaHash = dsaRouter->GetIdentHash ();
	assert (raw.size () == 3 && contains (raw, validHash) && contains (raw, oldHash) && contains (raw, dsaHash));
	auto filtered
		= database.GetClosestFloodfills (target, 3, filteredExcluded, false, StoreTargetKind::EncryptedLeaseSet2);
	assert (filtered.size () == 1 && filtered.front () == validHash);
}

void TestDatabaseStoreSourceClassification ()
{
	using Source = RouterInfoStoreSource;
	// Token presence and delivery path do not decide publication status:
	// tokenless direct and tunnel-origin stores are unsolicited.
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Direct, 0, false)
		== Source::UnsolicitedPublication);
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Direct, 0x1234, false)
		== Source::UnsolicitedPublication);
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::DirectGarlic, 0, false)
		== Source::UnsolicitedPublication);
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Tunnel, 0, false)
		== Source::UnsolicitedPublication);
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Tunnel, 0x1234, false)
		== Source::UnsolicitedPublication);
	// A matched lookup reply bypasses pdrop even with a token or tunnel.
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Direct, 0, true) == Source::LookupReply);
	assert (ClassifyRouterInfoDatabaseStoreSource (DatabaseStoreOrigin::Tunnel, 0x1234, true) == Source::LookupReply);
	assert (ResolveRouterInfoStoreSource (Source::UnsolicitedPublication, false) == Source::UnsolicitedPublication);
	assert (ResolveRouterInfoStoreSource (Source::UnsolicitedPublication, true) == Source::Update);
	assert (ResolveRouterInfoStoreSource (Source::LookupReply, false) == Source::LookupReply);
	assert (ResolveRouterInfoStoreSource (Source::LookupReply, true) == Source::Update);
	assert (ResolveRouterInfoStoreSource (Source::Reseed, true) == Source::Reseed);
	assert (ResolveRouterInfoStoreSource (Source::Ordinary, false) == Source::Ordinary);

	NetDbRequestTestAccess::CheckPendingLookupIndex ();
}
}

int main ()
{
	// Standalone databases flush accepted imports on destruction.
	i2p::test::TemporaryDirectory temporary;
	i2p::fs::DetectDataDir (temporary.Path ().string (), false);
	i2p::fs::HashedStorage cache ("netDb", "r", "routerInfo-", "dat");
	cache.SetPlace (temporary.Path ().string ());
	assert (cache.Init (i2p::data::GetBase64SubstitutionTable ()));
	TestAutomaticFloodfill ();
	TestPublicationPressure ();
	TestRouterInfoStoreCap ();
	TestRestoredPeerFinalWrite ();
	TestTransportFloodAdmission ();
	TestRouterFreshness ();
	TestSelectionDoesNotLoadProfiles ();
	TestStoreTargetPredicateAndSelection ();
	TestDatabaseStoreSourceClassification ();
	return 0;
}

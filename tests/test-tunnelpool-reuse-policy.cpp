/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tunnel peer reuse policy and far-end masks.
 *
 * Recreating a tunnel reused the old peers without re-applying the
 * blocklist, runtime bans, reachability, version, congestion or
 * endpoint rules, and the fallback builders passed a zero far-end
 * transport mask. This test pins the shared admission predicate, the
 * "never reuse a failed path" decision and the far-end mask of the
 * one-hop configurations. Deterministic: RouterInfos are built in
 * memory, no netdb lookup, socket or thread runs.
 *
 */

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Blocklist.h"
#include "Identity.h"
#include "I2PEndian.h"
#include "NetDb.hpp"
#include "Profiling.h"
#include "RouterContext.h"
#include "RouterInfo.h"
#include "Transports.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "Timestamp.h"

namespace i2p
{
struct RouterPublicationTestAccess
{
	static void InitializeLocal (const data::PrivateKeys & keys)
	{
		context.m_Keys = keys;
		auto & local = context.GetRouterInfo ();
		local.SetRouterIdentity (keys.GetPublic ());
		const uint8_t key[32] { 0x11 };
		const uint8_t iv[16] { 0x22 };
		const auto host = boost::asio::ip::make_address ("4.2.2.1");
		local.AddNTCP2Address (key, iv, host, 12345);
		local.AddSSU2Address (key, key, host, 12345);
		local.SetProperty ("netId", std::to_string (context.GetNetID ()));
		local.SetProperty ("router.version", "2.14.0");
		local.SetProperty ("caps", "O");
		assert (local.CreateBuffer (keys));
	}
};

namespace tunnel
{
	struct TunnelPoolTestAccess
	{
		static bool CanReusePeers (const TunnelPool & pool, const Tunnel & tunnel)
		{
			return pool.CanReuseTunnelPeers (tunnel);
		}
		static bool SelectPeers (TunnelPool & pool, Path & path, bool inbound)
		{
			return pool.SelectPeers (path, inbound);
		}
		static bool SelectExplicitPeers (TunnelPool & pool, Path & path, bool inbound)
		{
			return pool.SelectExplicitPeers (path, inbound);
		}
		static bool ValidatePeers (
			const TunnelPool & pool, std::vector<std::shared_ptr<const i2p::data::IdentityEx>> & peers, bool inbound)
		{
			return pool.ValidatePeers (peers, inbound);
		}
	};
}
}

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static void InsertStored (NetDb & database, const std::shared_ptr<RouterInfo> & router)
	{
		std::lock_guard lock (database.m_RouterInfosMutex);
		database.m_RouterInfos[router->GetIdentHash ()] = router;
	}
	static void ClearStored (NetDb & database)
	{
		std::lock_guard lock (database.m_RouterInfosMutex);
		database.m_RouterInfos.clear ();
	}
};
}

namespace
{
using namespace i2p;
using namespace i2p::data;
using namespace i2p::tunnel;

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

void AppendString (std::vector<uint8_t> & out, std::string_view value)
{
	out.push_back (static_cast<uint8_t> (value.size ()));
	out.insert (out.end (), value.begin (), value.end ());
}

void AppendParam (std::string & out, std::string_view key, std::string_view value)
{
	out.push_back (static_cast<char> (key.size ()));
	out.append (key);
	out.push_back ('=');
	out.push_back (static_cast<char> (value.size ()));
	out.append (value);
	out.push_back (';');
}

std::vector<uint8_t> BuildRouterInfo (const PrivateKeys & keys, const std::string & version, const std::string & caps,
	bool withAddress, std::string_view style = "SSU2", std::string_view host = "8.8.8.8")
{
	std::vector<uint8_t> body;
	AppendBe64 (body, i2p::util::GetMillisecondsSinceEpoch ());
	body.push_back (withAddress ? 1 : 0);
	if (withAddress)
	{
		body.push_back (8); // cost
		AppendBe64 (body, 0); // date
		AppendString (body, style);
		std::string options;
		AppendParam (options, "host", host);
		const bool ntcp = style == "NTCP2";
		AppendParam (
			options, "i", ByteStreamToBase64 (std::vector<uint8_t> (ntcp ? 16 : 32, 0x22).data (), ntcp ? 16 : 32));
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
	buffer.resize (identity->GetFullLen ());
	assert (identity->ToBuffer (buffer.data (), buffer.size ()) == buffer.size ());
	buffer.insert (buffer.end (), body.begin (), body.end ());
	std::vector<uint8_t> signature (identity->GetSignatureLen ());
	keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	return buffer;
}

std::shared_ptr<RouterInfo> MakeRouter (const PrivateKeys & keys, const std::string & version = "2.14.0",
	const std::string & caps = "O", bool withAddress = true, std::string_view style = "SSU2",
	std::string_view host = "8.8.8.8")
{
	auto buffer = BuildRouterInfo (keys, version, caps, withAddress, style, host);
	auto router = std::make_shared<RouterInfo> (buffer.data (), buffer.size ());
	assert (!router->GetIdentHash ().IsZero ());
	return router;
}

PrivateKeys MakeEciesKeys ()
{
	return PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
}

void TestPerformance ()
{
	using Tier = TunnelPerformance::Tier;
	constexpr uint64_t epoch = TunnelPerformance::Epoch;
	TunnelPerformance measured, unused, slow;
	assert (unused.Snapshot (0) == Tier::Unknown);
	measured.Build (true, 0);
	measured.Path (100, 64, 0);
	assert (measured.Snapshot (0) == Tier::Unknown);
	measured.Build (true, 1);
	measured.Path (100, 64, 1);
	assert (measured.Snapshot (1) == Tier::Unknown);
	assert (measured.Snapshot (epoch) == Tier::Fast);
	for (uint64_t i = 1; i <= 8; ++i) measured.Path (0, 1, epoch + i);
	assert (measured.Snapshot (epoch + 9) == Tier::Fast);
	assert (measured.Snapshot (2 * epoch) == Tier::Reliable);
	slow.Build (true, 1);
	for (uint64_t i = 2; i < 6; ++i) slow.Build (false, i);
	assert (slow.Snapshot (epoch) == Tier::Slow);
	assert (slow.Snapshot (epoch) < unused.Snapshot (epoch));
	measured.Path (1500, 0, 2 * epoch);
	measured.Path (1500, 0, 2 * epoch + 1);
	assert (measured.Snapshot (3 * epoch) == Tier::Slow);
	const auto expired = TunnelPerformance::Lifetime + 3 * epoch;
	assert (measured.Snapshot (expired) == Tier::Unknown);
	measured.Build (true, expired);
	assert (measured.Snapshot (expired + epoch) == Tier::Unknown);

	// Even a strictly faster challenger must leave the
	// ordinary draw intact for a quarter of the input space.
	unsigned compared = 0;
	for (uint32_t draw = 0; draw < 256; ++draw)
	{
		assert (!TunnelPerformance::Compare (false, draw));
		if (TunnelPerformance::Compare (true, draw)) ++compared;
	}
	assert (compared == 192);
	RouterProfile profile;
	profile.TunnelBuildResponse (0);
	profile.TunnelBuildResponse (0);
	profile.SetUpdated (false);
	const auto now = i2p::util::GetMonotonicSeconds ();
	profile.ObserveTunnel (50, 64, now);
	profile.ObserveTunnel (50, 64, now);
	assert (profile.Performance (now) == Tier::Fast);
	assert (!profile.IsUpdated ());
}

void TestAdmissionPredicate ()
{
	auto keys = MakeEciesKeys ();
	auto router = MakeRouter (keys);
	assert (router->IsECIES ());
	assert (router->GetCompatibleTransports (true) != 0);
	assert (router->GetCompatibleTransports (false) != 0);
	// An unknown local router (no identity in the test context) skips the
	// peer-to-peer reachability checks instead of guessing them.
	const auto before = SelectionDecisions::Read ();
	assert (!InspectProfile (router->GetIdentHash ()).resident);
	assert (SelectionDecisions::Read () == before);
	assert (IsRouterUsableForTunnel (*router, nullptr, TunnelPeerRole::Middle, true, false));
	assert (IsRouterUsableForTunnel (*router, nullptr, TunnelPeerRole::Endpoint, false, false));
	assert (IsRouterUsableForTunnel (*router, nullptr, TunnelPeerRole::Gateway, true, false));
	const auto admitted = SelectionDecisions::Read ();
	assert (admitted[0][0] == before[0][0] + 3);

	// Runtime bans apply to a reused identity that arrived before the ban.
	assert (AddRuntimeRouterBan (router->GetIdentHash ()));
	assert (!IsRouterUsableForTunnel (*router, nullptr, TunnelPeerRole::Middle, true, false));
	const auto banned = SelectionDecisions::Read ();
	assert (banned[1][2] == admitted[1][2] + 1 && banned[0] == admitted[0]);
	assert (!InspectProfile (router->GetIdentHash ()).resident);
	assert (SelectionDecisions::Read () == banned);
	assert (RemoveRuntimeRouterBan (router->GetIdentHash ()));
	assert (IsRouterUsableForTunnel (*router, nullptr, TunnelPeerRole::Middle, true, false));

	// A descriptor without a usable transport can never carry a tunnel
	// hop.
	auto unreachable = MakeRouter (MakeEciesKeys (), "2.14.0", "O", false);
	assert (!unreachable->HasValidAddresses ());
	assert (!IsRouterUsableForTunnel (*unreachable, nullptr, TunnelPeerRole::Middle, true, false));

	// Old routers: the general floor is waived only for a high-bandwidth
	// peer. "O" is the 128-256 KBps high-bandwidth cap, so an old router that
	// has to fail the floor must declare a low tier: "L" is 12-48 KBps.
	auto old = MakeRouter (MakeEciesKeys (), "0.9.1", "L");
	assert (!old->IsHighBandwidth ());
	assert (!IsRouterUsableForTunnel (*old, nullptr, TunnelPeerRole::Middle, true, false));

	// ElGamal-only identities cannot be tunnel hops in an ECIES network.
	auto elgamalKeys = PrivateKeys::CreateRandomKeys (SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ELGAMAL);
	auto elgamal = MakeRouter (elgamalKeys);
	assert (!elgamal->IsECIES ());
	assert (!IsRouterUsableForTunnel (*elgamal, nullptr, TunnelPeerRole::Middle, true, false));
	assert (SelectionDecisions::Read ()[1][0] == banned[1][0] + 1);
	RouterProfile duplicate;
	duplicate.Duplicated ();
	assert (duplicate.IsBad ());
	assert (SelectionDecisions::Read ()[0][2] == banned[0][2] + 1);

	// A peer that is not IPv4 cannot be an endpoint.
	auto dualKeys = MakeEciesKeys ();
	auto endpoint = MakeRouter (dualKeys, "2.14.0", "O", true);
	assert (IsRouterUsableForTunnel (*endpoint, nullptr, TunnelPeerRole::Endpoint, false, false));
}

void TestRoleAssignment ()
{
	assert (GetTunnelPeerRole (0, 3, true) == TunnelPeerRole::Gateway);
	assert (GetTunnelPeerRole (0, 3, false) == TunnelPeerRole::Middle);
	assert (GetTunnelPeerRole (1, 3, false) == TunnelPeerRole::Middle);
	assert (GetTunnelPeerRole (2, 3, false) == TunnelPeerRole::Endpoint);
	// The last hop of an inbound path is requested as an endpoint by NetDb
	// too.
	assert (GetTunnelPeerRole (2, 3, true) == TunnelPeerRole::Endpoint);
	// A single-hop inbound tunnel is its own gateway.
	assert (GetTunnelPeerRole (0, 1, true) == TunnelPeerRole::Gateway);
	// A single-hop outbound tunnel is the OBEP.
	assert (GetTunnelPeerRole (0, 1, false) == TunnelPeerRole::Endpoint);
}

void TestPathDiversity ()
{
	using boost::asio::ip::make_address;
	const uint8_t key[32] { 0x11 };
	const uint8_t iv[16] { 0x22 };
	auto makeHop = [&] (const char * host)
	{
		auto router = std::make_shared<LocalRouterInfo> ();
		router->SetRouterIdentity (MakeEciesKeys ().GetPublic ());
		if (host) router->AddNTCP2Address (key, iv, make_address (host), 12345);
		return router;
	};
	auto first = makeHop ("8.8.8.8");
	auto middle = makeHop ("9.9.9.9");
	auto last = makeHop ("1.1.1.1");
	first->AddNTCP2Address (key, iv, make_address ("2001:4860:1:100::1"), 12345);
	last->AddNTCP2Address (key, iv, make_address ("2001:4860:1:1ff::2"), 12345);
	assert (!first->IsSameSubnet (*middle) && !middle->IsSameSubnet (*last));
	assert (first->IsSameSubnet (*last));
	std::atomic<uint64_t> rejected { 0 };
	auto & transport = i2p::transport::transports;
	const bool previous = transport.IsCheckReserved ();
	transport.SetCheckReserved (false);
	TunnelPathDiversity path (rejected);
	assert (path.Admit (first));
	assert (path.Admit (middle));
	assert (!path.Admit (last));
	assert (!path.Admit (first));
	assert (!path.Admit (MakeRouter (MakeEciesKeys ())));
	assert (rejected.load () == 3);
	transport.SetTunnelDiversity (false);
	TunnelPathDiversity lab (rejected);
	assert (lab.Admit (first) && lab.Admit (last));
	assert (!lab.Admit (first));
	transport.SetCheckReserved (true);
	assert (transport.RequiresTunnelDiversity ());
	transport.SetTunnelDiversity (true);
	transport.SetCheckReserved (previous);
	// A failed candidate cannot reserve its otherwise unique v4.
	assert (path.Admit (makeHop ("1.1.1.1")));
	assert (path.Admit (makeHop ("2001:4860:1:200::1")));
	assert (path.Admit (makeHop (nullptr)));
	assert (path.Admit (makeHop (nullptr)));
}

void TestFarEndTransports ()
{
	auto router = MakeRouter (MakeEciesKeys ());
	const auto inboundMask = router->GetCompatibleTransports (true);
	const auto outboundMask = router->GetCompatibleTransports (false);
	assert (inboundMask != 0);
	assert (outboundMask != 0);

	// The fallback builders must pass the peer's real transport set, not
	// the zero mask a `false` boolean argument used to produce.
	auto inboundConfig = i2p::tunnel::CreateOneHopInboundTunnelConfig (*router);
	assert (inboundConfig);
	assert (inboundConfig->GetNumHops () == 1);
	assert (inboundConfig->IsInbound ());
	assert (inboundConfig->GetFarEndTransports () == inboundMask);
	assert (inboundConfig->GetFarEndTransports () != 0);

	IdentHash replyIdent;
	replyIdent.Fill (0x42);
	auto outboundConfig = i2p::tunnel::CreateOneHopOutboundTunnelConfig (*router, 0x12345678, replyIdent);
	assert (outboundConfig);
	assert (outboundConfig->GetNumHops () == 1);
	assert (outboundConfig->GetFarEndTransports () == outboundMask);
	assert (outboundConfig->GetFarEndTransports () != 0);
	assert (!outboundConfig->IsInbound ());
}

void TestNoReuseOfFailedPath ()
{
	std::vector<std::shared_ptr<const IdentityEx>> peers { MakeRouter (MakeEciesKeys ())->GetRouterIdentity (),
		MakeRouter (MakeEciesKeys ())->GetRouterIdentity () };
	auto config = std::make_shared<i2p::tunnel::TunnelConfig> (peers, 1, IdentHash { });
	auto tunnel = std::make_shared<i2p::tunnel::OutboundTunnel> (config);
	auto pool = std::make_shared<i2p::tunnel::TunnelPool> (2, 2, 1, 1, 0, 0, false);
	using Access = i2p::tunnel::TunnelPoolTestAccess;
	assert (Access::CanReusePeers (*pool, *tunnel));

	tunnel->SetState (i2p::tunnel::eTunnelStateFailed);
	assert (!Access::CanReusePeers (*pool, *tunnel));

	tunnel->SetState (i2p::tunnel::eTunnelStateEstablished);
	assert (Access::CanReusePeers (*pool, *tunnel));
	// A tunnel suspected by a failed test must not have its path rebuilt.
	tunnel->AddTestStrike ();
	assert (!Access::CanReusePeers (*pool, *tunnel));
	tunnel->ResetTestStrikes ();
	assert (Access::CanReusePeers (*pool, *tunnel));

	i2p::tunnel::tunnels.DeleteTunnelPool (pool);
}

void TestExplicitAndReusePathAdmission ()
{
	auto localKeys = MakeEciesKeys ();
	RouterPublicationTestAccess::InitializeLocal (localKeys);
	auto ssuA = MakeRouter (MakeEciesKeys (), "2.14.0", "O", true, "SSU2", "8.8.8.8");
	auto ntcpB = MakeRouter (MakeEciesKeys (), "2.14.0", "O", true, "NTCP2", "9.9.9.9");
	auto ssuC = MakeRouter (MakeEciesKeys (), "2.14.0", "O", true, "SSU2", "1.1.1.1");
	assert (ssuA->GetCompatibleTransports (true) == RouterInfo::eSSU2V4);
	assert (ntcpB->GetCompatibleTransports (true) == RouterInfo::eNTCP2V4);
	for (const auto & router : { ssuA, ntcpB, ssuC }) NetDbLifecycleTestAccess::InsertStored (netdb, router);

	auto pool = std::make_shared<TunnelPool> (2, 2, 1, 1, 0, 0, false);
	using Access = TunnelPoolTestAccess;

	// Outbound explicit path order: each hop must reach the next one.
	pool->SetExplicitPeers ({ ssuA->GetIdentHash (), ntcpB->GetIdentHash () });
	Path path;
	assert (!Access::SelectExplicitPeers (*pool, path, false));
	assert (path.peers.empty ());
	pool->SetExplicitPeers ({ ssuA->GetIdentHash (), ssuC->GetIdentHash () });
	assert (Access::SelectExplicitPeers (*pool, path, false));
	assert (path.peers.size () == 2 && path.peers[0]->GetIdentHash () == ssuA->GetIdentHash ()
		&& path.peers[1]->GetIdentHash () == ssuC->GetIdentHash ());

	// Inbound path selection order is local outward; CreateInboundTunnel
	// reverses it into TunnelConfig hop order.
	path = Path { };
	pool->SetExplicitPeers ({ ssuA->GetIdentHash (), ntcpB->GetIdentHash () });
	assert (!Access::SelectExplicitPeers (*pool, path, true));
	pool->SetExplicitPeers ({ ssuA->GetIdentHash (), ssuC->GetIdentHash () });
	assert (Access::SelectExplicitPeers (*pool, path, true));

	// Reuse validation receives TunnelConfig hop order (reverse of the
	// selection order for inbound). Remove the fixed path so the mismatched
	// transport cases below reach the adjacent-hop checks.
	pool->SetExplicitPeers ({ });
	std::vector<std::shared_ptr<const IdentityEx>> configValid { ssuA->GetRouterIdentity (),
		ssuC->GetRouterIdentity () };
	assert (Access::ValidatePeers (*pool, configValid, false));
	std::vector<std::shared_ptr<const IdentityEx>> configMismatch { ssuA->GetRouterIdentity (),
		ntcpB->GetRouterIdentity () };
	assert (!Access::ValidatePeers (*pool, configMismatch, false));
	std::vector<std::shared_ptr<const IdentityEx>> inboundValid { ssuC->GetRouterIdentity (),
		ssuA->GetRouterIdentity () };
	assert (Access::ValidatePeers (*pool, inboundValid, true));
	// The old ourRouter-for-every-hop check accepted both hops against the
	// local dual-stack RouterInfo while the actual adjacent hops disagree.
	std::vector<std::shared_ptr<const IdentityEx>> inboundMismatch { ntcpB->GetRouterIdentity (),
		ssuA->GetRouterIdentity () };
	assert (!Access::ValidatePeers (*pool, inboundMismatch, true));

	// Both orders are transport-compatible. The local neighbor must still
	// match the explicit sequence, then the destination and global policies.
	pool->SetExplicitPeers ({ ssuA->GetIdentHash (), ssuC->GetIdentHash () });
	assert (Access::ValidatePeers (*pool, configValid, false));
	assert (Access::ValidatePeers (*pool, inboundValid, true));
	assert (!Access::ValidatePeers (*pool, inboundValid, false));
	assert (!Access::ValidatePeers (*pool, configValid, true));
	pool->SetTrustedRouters ({ ssuC->GetIdentHash () });
	path = Path { };
	assert (!Access::SelectExplicitPeers (*pool, path, true));
	assert (!Access::ValidatePeers (*pool, configValid, false));
	pool->SetExplicitPeers ({ });
	pool->SetTrustedRouters ({ ssuA->GetIdentHash () });
	assert (Access::ValidatePeers (*pool, configValid, false));
	assert (Access::ValidatePeers (*pool, inboundValid, true));
	assert (!Access::ValidatePeers (*pool, configValid, true));
	assert (!Access::ValidatePeers (*pool, inboundValid, false));
	struct FixedSelector final : ITunnelPeerSelector
	{
		std::vector<Peer> order;
		bool SelectPeers (Path & result, int, bool) override
		{
			result.peers = order;
			return true;
		}
	} selector;
	pool->SetCustomPeerSelector (&selector);
	for (const bool inbound : { false, true })
	{
		path = Path { };
		selector.order = inboundValid; // C first in local-outward selector order
		assert (!Access::SelectPeers (*pool, path, inbound));
		path = Path { };
		selector.order = configValid; // A first
		assert (Access::SelectPeers (*pool, path, inbound));
	}
	pool->UnsetCustomPeerSelector ();
	i2p::transport::transports.RestrictRoutesToRouters ({ ssuC->GetIdentHash () });
	assert (!Access::ValidatePeers (*pool, inboundValid, true));
	i2p::transport::transports.RestrictRoutesToRouters ({ });
	NetDbLifecycleTestAccess::ClearStored (netdb);
}

void TestRestrictedFirstHopAdmission ()
{
	auto localKeys = MakeEciesKeys ();
	RouterPublicationTestAccess::InitializeLocal (localKeys);
	auto good = MakeRouter (MakeEciesKeys (), "2.14.0", "O", true, "SSU2", "6.6.6.6");
	auto old = MakeRouter (MakeEciesKeys (), "0.9.1", "L", true, "SSU2", "5.5.5.5");
	NetDbLifecycleTestAccess::InsertStored (netdb, good);
	NetDbLifecycleTestAccess::InsertStored (netdb, old);

	auto pool = std::make_shared<TunnelPool> (1, 1, 1, 1, 0, 0, false);
	using Access = TunnelPoolTestAccess;
	Path path;
	pool->SetTrustedRouters ({ old->GetIdentHash () });
	assert (!Access::SelectPeers (*pool, path, false));
	path = Path { };
	pool->SetTrustedRouters ({ good->GetIdentHash () });
	assert (Access::SelectPeers (*pool, path, false));
	assert (path.peers.size () == 1 && path.peers.front ()->GetIdentHash () == good->GetIdentHash ());

	// GetRestrictedPeer/GetRandomRouterInFamily output is only a
	// candidate; the same admission predicate rejects an old router.
	pool->SetTrustedRouters ({ });
	i2p::transport::transports.RestrictRoutesToRouters ({ old->GetIdentHash () });
	path = Path { };
	assert (!Access::SelectPeers (*pool, path, false));
	i2p::transport::transports.RestrictRoutesToRouters ({ });
	NetDbLifecycleTestAccess::ClearStored (netdb);
}

void TestDestinationPeerLists ()
{
	IdentHash hash;
	hash.Fill (0x23);
	const auto valid = hash.ToBase64 ();
	hash.Fill (0x24);
	const auto other = hash.ToBase64 ();
	const auto mixed = valid + ",AQ==";
	assert (TunnelPool::ValidPeerLists ("", ""));
	assert (TunnelPool::ValidPeerLists (valid + "," + other, other + "," + valid));
	assert (!TunnelPool::ValidPeerLists (valid + "," + other, other));
	auto checkRejected = [] (std::string_view peers, std::string_view routers)
	{
		assert (!TunnelPool::ValidPeerLists (peers, routers));
		auto pool = tunnels.CreateTunnelPool (0, 0, 1, 1, 0, 0, false, peers, routers);
		assert (pool && !pool->IsActive ());
		pool->SetActive (true);
		assert (!pool->IsActive ());
		assert (!pool->Reconfigure (1, 1, 1, 1));
		Path path;
		assert (!TunnelPoolTestAccess::SelectPeers (*pool, path, true));
		assert (!TunnelPoolTestAccess::SelectPeers (*pool, path, false));
		assert (path.peers.empty ());
		ZeroHopsOutboundTunnel previous;
		assert (!TunnelPoolTestAccess::CanReusePeers (*pool, previous));
		assert (!tunnels.CreateInboundTunnel (nullptr, pool, nullptr));
		assert (!tunnels.CreateOutboundTunnel (nullptr, pool));
		assert (!tunnels.CreateOutboundTunnel (nullptr, nullptr, pool));
		tunnels.DeleteTunnelPool (pool);
	};
	checkRejected ("AQ==", "");
	checkRejected ("", "AQ==");
	checkRejected (mixed, valid);
	checkRejected (valid, mixed);
	checkRejected (valid, other);
	checkRejected ("", valid + ",");

	// A missing policy still allows intentional local paths. A valid
	// explicit path must have applied its length cap before registration.
	auto local = tunnels.CreateTunnelPool (0, 0, 1, 1, 0, 0, false, "", "");
	Path path;
	assert (local->IsActive () && TunnelPoolTestAccess::SelectPeers (*local, path, false));
	assert (path.peers.empty ());
	tunnels.DeleteTunnelPool (local);
	auto fixed = tunnels.CreateTunnelPool (2, 2, 2, 2, 0, 0, false, valid, valid);
	assert (fixed->IsActive () && fixed->GetNumInboundHops () == 1 && fixed->GetNumOutboundHops () == 1);
	assert (fixed->MatchesPeerLists (std::nullopt, std::nullopt));
	assert (fixed->MatchesPeerLists (valid, valid));
	assert (!fixed->MatchesPeerLists (mixed, std::nullopt));
	assert (!fixed->MatchesPeerLists (std::nullopt, ""));
	assert (fixed->MatchesPeerLists (std::nullopt, valid));
	assert (fixed->Reconfigure (3, 4, 4, 3));
	assert (fixed->GetNumInboundHops () == 1 && fixed->GetNumOutboundHops () == 1);
	assert (fixed->GetNumInboundTunnels () == 1 && fixed->GetNumOutboundTunnels () == 1);
	tunnels.DeleteTunnelPool (fixed);
}
}

int main ()
{
	TestPerformance ();
	TestAdmissionPredicate ();
	TestRoleAssignment ();
	TestPathDiversity ();
	TestFarEndTransports ();
	TestNoReuseOfFailedPath ();
	TestExplicitAndReusePathAdmission ();
	TestRestrictedFirstHopAdmission ();
	TestDestinationPeerLists ();
	return 0;
}

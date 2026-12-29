/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: transports lifecycle and admission guards.
 *
 * These contracts are pinned here without starting a service:
 *
 * - A component may try to send before Transports::Start() created its
 *   io_context. The online flag defaults to true, so the guard must test
 *   the service itself; otherwise boost::asio::post dereferences a null
 *   executor and the process crashes. Both send entry points must report
 *   an invalid future and drop the message, exactly like the offline path.
 * - A staggered peer-test timer survives Stop()/Start() because the
 *   transports io_context is restarted, not rebuilt. Its handler must be
 *   discarded unless it belongs to the current run and SSU2 exists.
 * - The trusted-router set is replaced by an administrative call while
 *   netDb and transport threads query it, so every read takes its mutex.
 *
 */

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <list>
#include <memory>
#include <thread>
#include <string>
#include <string_view>
#include <utility>
#include <array>

#include "Blocklist.h"
#include "Family.h"
#include "Identity.h"
#include "I2NPProtocol.h"
#include "Transports.h"
#include "TransitTunnel.h"
#include "NetDb.hpp"
#include "RouterContext.h"
#include "Profiling.h"

namespace i2p::util
{
struct OperationLatencyTestAccess
{
	static void Check ()
	{
		using namespace std::chrono_literals;
		OperationLatency latency;
		const auto t = OperationLatency::Clock::time_point { } + 10min;
		const auto empty = latency.Read (t);
		assert (!empty.wait.count && !empty.run.count);
		for (unsigned i = 0; i < 100; ++i)
		{
			latency.m_Wait.Record (t - (i < 50 ? 3ms : i < 95 ? 250ms : 251ms), t);
			latency.m_Run.Record (t - 61s, t);
		}
		const auto old = latency.Read (t + 359s);
		assert (old.wait.count == 100 && old.wait.p50 == 5 && old.wait.p95 == 250);
		assert (old.run.count == 100 && old.run.p50 == 60001 && old.run.p95 == 60001);
		assert (!latency.Read (t + 6min).wait.count);
		latency.m_Wait.Record (t + 6min - 5ms, t + 6min);
		latency.m_Wait.Record (t - 5ms, t);
		const auto fresh = latency.Read (t + 6min);
		assert (fresh.wait.count == 1 && fresh.wait.p95 == 5 && !fresh.run.count);
	}
};
}

namespace i2p::transport
{
struct PeerLookupTestAccess
{
	static void Check ()
	{
		Transports::LookupCompletion late;
		{
			Transports manager;
			manager.m_Service = std::make_shared<boost::asio::io_context> ();
			auto & io = *manager.m_Service;
			auto guard = boost::asio::make_work_guard (io);
			manager.m_IsRunning.store (true);
			unsigned ticks = 0;
			auto tick = [&ticks] (Transports &, const boost::system::error_code &) { ++ticks; };
			auto oldTimer = manager.BindRunTimer (tick);
			oldTimer ({ });
			assert (ticks == 1);
			manager.m_IsRunning.store (false);
			oldTimer ({ });
			++manager.m_RunGeneration;
			manager.m_IsRunning.store (true);
			oldTimer ({ });
			auto newTimer = manager.BindRunTimer (tick);
			newTimer (boost::asio::error::operation_aborted);
			assert (ticks == 1);
			newTimer ({ });
			assert (ticks == 2);
			manager.m_PeerEvents = std::make_shared<Transports::PeerEventTarget> (manager);
			i2p::data::IdentHash ident;
			ident.Fill (0);
			auto first = std::make_shared<Peer> (nullptr, 1);
			auto second = std::make_shared<Peer> (nullptr, 2);
			manager.m_Peers[ident] = first;
			const auto disconnected = data::SelectionDecisions::Read ()[2][0];
			assert (!manager.GetRandomPeer (false));
			assert (data::SelectionDecisions::Read ()[2][0] > disconnected);
			auto replaced = manager.MakeLookupCompletion (ident, first);
			replaced (nullptr);
			manager.m_Peers[ident] = second;
			auto stale = manager.MakeLookupCompletion (ident, second);
			assert (io.poll () == 1 && manager.m_Peers.at (ident) == second);
			stale (nullptr);
			auto previousRun = manager.MakeLookupCompletion (ident, second);
			assert (io.poll () == 1 && manager.m_Peers.at (ident) == second);

			// Even an already queued result loses authority at stop.
			previousRun (nullptr);
			manager.Stop ();
			io.restart ();
			manager.m_IsRunning.store (true);
			manager.m_PeerEvents = std::make_shared<Transports::PeerEventTarget> (manager);
			manager.m_Peers[ident] = second;
			assert (io.poll () == 1 && manager.m_Peers.at (ident) == second);
			auto current = manager.MakeLookupCompletion (ident, second);
			NTCP2Server server;
			second->sessions.push_back (std::make_shared<NTCP2Session> (server));
			current (nullptr);
			assert (io.poll () == 1 && manager.m_Peers.at (ident) == second);
			second->sessions.clear ();
			auto failed = manager.MakeLookupCompletion (ident, second);
			unsigned drops = 0;
			auto delayed = i2p::NewI2NPMessage ();
			delayed->onDrop = [&]
			{
				assert (!manager.GetNumPeers ());
				++drops;
			};
			second->delayedMessages.push_back (delayed);
			failed (nullptr);
			failed (nullptr);
			assert (io.poll () == 2 && drops == 1 && second->isDone);
			manager.m_Peers[ident] = first;
			using Result = Transports::BanResult;
			assert (manager.BanRouter (ident) == Result::Scheduled);
			const auto abandoned = manager.InspectBan (ident);
			assert (abandoned.ticket && !abandoned.Complete ());
			assert (manager.UnbanRouter (ident) && !manager.InspectBan (ident).ticket);
			SSU2Server udpServer;
			auto udp = std::make_shared<SSU2Session> (udpServer);
			auto tcp = std::make_shared<NTCP2Session> (server);
			auto remote = std::make_shared<data::IdentityEx> ();
			assert (remote->GetIdentHash () == ident);
			tcp->SetRemoteIdentity (remote);
			udp->SetRemoteIdentity (remote);
			first->sessions = { tcp, udp };
			assert (manager.BanRouter (ident) == Result::Scheduled);
			const auto ticket = manager.InspectBan (ident).ticket;
			assert (ticket && ticket != abandoned.ticket);
			assert (manager.BanRouter (ident) == Result::Scheduled && manager.InspectBan (ident).ticket == ticket);
			// A stale post sees a new ban on the same owner.
			assert (io.poll_one () == 1 && !first->isDone);
			assert (io.poll () == 1 && first->isDone && !manager.GetNumPeers ());
			const auto queued = manager.InspectBan (ident);
			assert (queued.admitted == 2 && !queued.closed && !queued.Complete ());
			assert (server.GetService ().poll () && tcp->IsTerminated ());
			const auto partial = manager.InspectBan (ident);
			assert (partial.closed == 1 && !partial.Complete ());
			assert (udpServer.GetService ().poll () && udp->IsTerminated ());
			assert (manager.InspectBan (ident).Complete ());
			// A newly presented session is rejected and counted too.
			if (server.GetService ().stopped ()) server.GetService ().restart ();
			auto incoming = std::make_shared<NTCP2Session> (server);
			incoming->SetRemoteIdentity (remote);
			manager.HandlePeerConnected (incoming, { });
			assert (!manager.InspectBan (ident).Complete () && !manager.GetNumPeers ());
			assert (server.GetService ().poll () && incoming->IsTerminated ());
			assert (manager.InspectBan (ident).Complete () && manager.InspectBan (ident).closed == 3);
			// A banned peer exercises dispatch without network I/O.
			const auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
			context.GetRouterInfo ().SetRouterIdentity (keys.GetPublic ());
			auto send = manager.SendMessage (ident, i2p::NewI2NPMessage ());
			assert (send.valid () && !manager.GetDispatchLatency ().wait.count);
			assert (io.poll () == 1 && !send.get ());
			const auto latency = manager.GetDispatchLatency ();
			assert (latency.wait.count == 1 && latency.run.count == 1);
			auto revoked = manager.SendMessage (ident, i2p::NewI2NPMessage ());
			++manager.m_RunGeneration;
			assert (io.poll () == 1 && !revoked.get ());
			assert (manager.GetDispatchLatency ().wait.count == 1);
			assert (manager.UnbanRouter (ident));
			auto successor = std::make_shared<Peer> (nullptr, 3);
			manager.m_Peers[ident] = successor;
			manager.HandlePeerDisconnected (tcp);
			manager.HandlePeerConnected (udp, { });
			assert (manager.m_Peers.at (ident) == successor && successor->sessions.empty ());
			assert (manager.BanRouter (ident) == Result::Scheduled);
			auto replacement = std::make_shared<Peer> (nullptr, 4);
			manager.m_Peers[ident] = replacement;
			assert (io.poll () == 1 && manager.InspectBan (ident).failed);
			assert (manager.m_Peers.at (ident) == replacement && !replacement->isDone);
			assert (manager.UnbanRouter (ident));
			if (server.GetService ().stopped ()) server.GetService ().restart ();
			auto original = std::make_shared<NTCP2Session> (server);
			auto newer = std::make_shared<NTCP2Session> (server);
			replacement->sessions.push_back (original);
			assert (manager.BanRouter (ident) == Result::Scheduled);
			replacement->sessions.push_back (newer);
			assert (io.poll () == 1 && manager.InspectBan (ident).failed);
			assert (server.GetService ().poll () && original->IsTerminated () && !newer->IsTerminated ());
			assert (replacement->sessions.size () == 1 && replacement->sessions.front () == newer);
			assert (manager.UnbanRouter (ident));
			replacement->sessions.clear ();
			if (server.GetService ().stopped ()) server.GetService ().restart ();
			replacement->sessions.push_back (newer);
			assert (manager.BanRouter (ident) == Result::Scheduled);
			manager.m_Peers.erase (ident);
			replacement->Done ();
			assert (io.poll () == 1 && !manager.InspectBan (ident).Complete ());
			assert (server.GetService ().poll () && newer->IsTerminated ());
			assert (manager.InspectBan (ident).Complete () && manager.InspectBan (ident).closed == 1);
			assert (manager.UnbanRouter (ident));
			late = manager.MakeLookupCompletion (ident, first);
		}
		late (nullptr);
	}
};

struct EphemeralSupplierTestAccess
{
	static void Check ()
	{
		using Pair = i2p::crypto::X25519Keys;
		static unsigned attempts = 0;
		assert (!X25519KeysPairSupplier::Generate (
			[] (Pair &)
			{
				++attempts;
				return false;
			}));
		assert (attempts == 4);
		assert (!X25519KeysPairSupplier::Generate ([] (Pair &) { return true; }));
		std::shared_ptr<Pair> retained;
		{
			X25519KeysPairSupplier supplier (1);
			supplier.Return (std::make_shared<Pair> ());
			assert (supplier.m_Queue.empty ());
			retained = supplier.Acquire ();
			assert (retained && retained->HasPrivateKey ());
			supplier.Return (retained);
			assert (supplier.m_Queue.empty ());
			std::weak_ptr<Pair> witness = retained;
			supplier.Return (std::move (retained));
			assert (supplier.m_Queue.size () == 1);
			retained = supplier.Acquire ();
			assert (retained == witness.lock ());
			supplier.Stop ();
			supplier.Return (supplier.Acquire ());
			assert (supplier.m_Queue.empty ());
		}
		// A handshake may release its final key after the supplier.
		assert (retained && retained->HasPrivateKey ());
		retained.reset ();
	}
};
}

namespace
{
void CheckTransportBudget ()
{
	using Budget = i2p::transport::TransportBudget;
	using Result = Budget::Result;
	using namespace std::chrono_literals;
	Budget budget;
	Budget::Ticket first, second;
	const Budget::Clock::time_point now { };
	budget.Reset (128, 128, now);
	// A full burst has 104 KiB for TCP, 16 KiB for UDP and
	// 8 KiB for control when TCP drains all shared credit.
	assert (budget.Stream (65537, false, first, now) == Result::Granted);
	assert (budget.Stream (40 * 1024 - 1, false, first, now) == Result::Granted);
	assert (budget.Stream (1024, false, first, now) == Result::Wait);
	assert (budget.Stream (512, false, second, now) == Result::Wait);
	for (int i = 0; i < 16; ++i) assert (budget.Datagram (1024, now));
	assert (!budget.Datagram (1024, now));
	for (int i = 0; i < 64; ++i) assert (budget.Datagram (128, now));
	assert (!budget.Datagram (1, now - 1s));
	assert (budget.Stream (512, false, second, now + 1s) == Result::Wait);
	first.reset ();
	assert (budget.Stream (512, false, second, now + 1s) == Result::Granted);
	assert (!second);
	assert (budget.Snapshot ().waits == 2 && budget.Snapshot ().refused == 2);

	// Reliable UDP waits before sealing. Neither a later
	// datagram nor a changed request may consume its grant.
	budget.Reset (128, 128, now);
	for (int i = 0; i < 104; ++i) assert (budget.Datagram (1024, now));
	assert (budget.ReliableDatagram (1024, first, now) == Result::Wait);
	assert (budget.ReliableDatagram (1024, second, now) == Result::Wait);
	assert (budget.ReliableDatagram (1024, second, now + 1s) == Result::Wait);
	assert (budget.ReliableDatagram (1024, first, now + 1s) == Result::Granted);
	assert (budget.ReliableDatagram (1023, second, now + 1s) == Result::Refused);
	assert (!first && !second);
	budget.Reset (128, 128, now);
	for (int i = 0; i < 104; ++i) assert (budget.Datagram (1024, now));
	assert (budget.ReliableDatagram (1024, first, now) == Result::Wait);
	assert (budget.ReliableDatagram (1024, second, now) == Result::Wait);
	assert (budget.ReliableDatagram (1024, first, now + 2s) == Result::Refused);
	budget.Reset (128, 128, now);
	assert (budget.ReliableDatagram (1024, second, now) == Result::Refused);
	assert (budget.ReliableDatagram (1501, first, now) == Result::Refused);

	// A handshake may use control credit while a data frame waits.
	// When that reserve runs out it must join the same FIFO.
	budget.Reset (128, 128, now);
	assert (budget.Stream (65536, false, first, now) == Result::Granted);
	assert (budget.Stream (40960, false, first, now) == Result::Granted);
	assert (budget.Stream (4096, false, first, now) == Result::Wait);
	assert (budget.Stream (64, true, second, now) == Result::Granted);
	assert (budget.Stream (8128, true, second, now) == Result::Granted);
	assert (budget.Stream (64, true, second, now) == Result::Wait);
	assert (budget.Stream (64, true, second, now + 1s) == Result::Wait);
	assert (budget.Stream (4096, false, first, now + 1s) == Result::Granted);
	assert (budget.Stream (64, true, second, now + 1s) == Result::Granted);

	budget.Reset (1, 128, now);
	assert (budget.Stream (65536, false, first, now) == Result::Granted);
	assert (budget.Stream (40960, false, first, now) == Result::Granted);
	std::array<Budget::Ticket, 1024> waiting;
	for (auto & slot : waiting) assert (budget.Stream (65536, false, slot, now) == Result::Wait);
	assert (budget.Stream (65536, false, first, now) == Result::Refused);
	assert (budget.Stream (65536, false, waiting.front (), now + 10s) == Result::Refused);
	budget.Reset (0, 0, now + 11s);
	assert (budget.Stream (65536, false, waiting.back (), now + 11s) == Result::Refused);
	assert (budget.Stream (65536, false, first, now + 11s) == Result::Granted);
	assert (budget.Snapshot ().burstKiB == 128);
}

void CheckSubnetAccounting ()
{
	using namespace i2p::transport;
	NTCP2Server server;
	ConnectedNetworks networks;
	const auto prefix = boost::asio::ip::make_address ("192.0.2.0");
	const auto other = boost::asio::ip::make_address ("2001:db8:1::");
	auto admitted = std::make_shared<NTCP2Session> (server);
	auto refused = std::make_shared<NTCP2Session> (server);
	networks.Add (admitted, prefix);
	networks.Add (admitted, prefix);
	networks.Remove (refused);
	assert (networks.Count (prefix) == 1 && networks.Count (admitted) == 1);
	assert (networks.Count (refused) == 0);
	networks.Add (refused, prefix);
	assert (networks.Count (admitted) == 2);
	networks.Remove (admitted);
	networks.Remove (admitted);
	assert (networks.Count (refused) == 1);
	networks.Migrate (admitted, other);
	assert (networks.Count (other) == 0);
	networks.Add (admitted, prefix);
	networks.Migrate (admitted, other);
	assert (networks.Count (prefix) == 1 && networks.Count (other) == 1);
	admitted.reset ();
	networks.Prune ();
	assert (networks.Count (other) == 0 && networks.Count (prefix) == 1);
	networks.Clear ();
	assert (networks.Count (prefix) == 0 && networks.Count (refused) == 0);
}

void CheckCorrectionBudget ()
{
	using namespace i2p::transport;
	FloodfillCorrectionBudget budget;
	i2p::data::IdentHash peer;
	for (uint8_t i = 1; i <= 64; ++i)
	{
		peer.Fill (i);
		assert (budget.Admit (peer, 10));
		assert (!budget.Admit (peer, 11));
	}
	peer.Fill (65);
	assert (!budget.Admit (peer, 609));
	assert (budget.Admit (peer, 610));

	NTCP2Server server;
	auto source = std::make_shared<NTCP2Session> (server);
	auto query = i2p::NewI2NPShortMessage ();
	assert (query && !i2p::data::CanCorrectFloodfill (*query));
	query->immediateTransport = source;
	assert (i2p::data::CanCorrectFloodfill (*query));
	auto copy = i2p::NewI2NPShortMessage ();
	assert (copy);
	*copy = *query;
	assert (!i2p::data::CanCorrectFloodfill (*copy));
	query->fromClove = true;
	assert (!i2p::data::CanCorrectFloodfill (*query));
	query->fromClove = false;
	query->fromTunnel = true;
	assert (!i2p::data::CanCorrectFloodfill (*query));
	query->fromTunnel = false;
	source.reset ();
	assert (!i2p::data::CanCorrectFloodfill (*query));
}

void CheckSendGuards ()
{
	i2p::transport::Transports & transports = i2p::transport::transports;

	// Transports are online by default but not running yet: Start() is
	// what creates the service, and this test never calls it.
	assert (transports.IsOnline ());
	assert (!transports.IsRunning ());

	i2p::data::IdentHash peer;
	peer.Fill (0x11);

	auto message = i2p::NewI2NPShortMessage ();
	assert (message);

	auto single = transports.SendMessage (peer, message);
	assert (!single.valid ());

	std::list<std::shared_ptr<i2p::I2NPMessage>> batch;
	batch.push_back (message);
	auto many = transports.SendMessages (peer, std::move (batch));
	assert (!many.valid ());

	// An explicit offline switch keeps the same contract.
	transports.SetOnline (false);
	assert (!transports.SendMessage (peer, message).valid ());
}

void CheckPeerTestSelections ()
{
	i2p::transport::PeerTestSelections selections;
	for (const bool v4 : { true, false })
	{
		const auto other = selections.Exhausted (!v4);
		assert (selections.Exhausted (v4) == 0);
		for (unsigned round = 1; round <= 2; ++round)
		{
			unsigned calls = 0;
			assert (!selections.Run (v4,
				[&]
				{
					++calls;
					return false;
				}));
			assert (calls == 5 && selections.Exhausted (v4) == round);
		}
		// An eligible first or last candidate preserves all attempts
		// and neither round can be counted as exhausted.
		for (const unsigned winner : { 1u, 5u })
		{
			unsigned calls = 0;
			assert (selections.Run (v4, [&] { return ++calls == winner; }));
			assert (calls == 5 && selections.Exhausted (v4) == 2);
		}
		assert (selections.Exhausted (!v4) == other);
	}
	selections.Reset ();
	assert (!selections.Exhausted (true) && !selections.Exhausted (false));
}

void CheckConnectivityEvidence ()
{
	using namespace std::chrono_literals;
	using namespace i2p;
	using Evidence = transport::ConnectivityEvidence;
	using Reason = Evidence::Reason;
	using Mapping = Evidence::Mapping;
	static_assert (Evidence::RecentMapping (true, 4, 1499) == Mapping::Seen);
	static_assert (Evidence::RecentMapping (true, 4, 1500) == Mapping::Unknown);
	static_assert (Evidence::RecentMapping (false, 3, 0) == Mapping::Unknown);
	static_assert (Evidence::RecentMapping (true, 3, 1) == Mapping::Failed);
	Evidence evidence;
	Evidence::Link link { true, true, false, true, false, 1, eRouterStatusOK, eRouterErrorNone, Mapping::Seen };
	const auto generation = evidence.Generation ();
	const auto now = Evidence::Clock::time_point { } + 1h;
	assert (evidence.Explain (true, link, now) == Reason::Unknown);
	evidence.Complete (generation, true, true, now);
	evidence.Complete (generation, false, false, now);
	assert (evidence.Explain (true, link, now) == Reason::Reachable);
	assert (evidence.Explain (false, link, now) == Reason::Unknown);
	link.status = eRouterStatusFirewalled;
	assert (evidence.Explain (false, link, now) == Reason::Filtered);
	evidence.Complete (generation, true, false, now);
	assert (evidence.Explain (true, link, now) == Reason::FilteredMappingSeen);
	link.mapping = Mapping::Failed;
	assert (evidence.Explain (true, link, now) == Reason::FilteredMappingFailed);
	assert (evidence.Explain (true, link, now + Evidence::Lifetime) == Reason::Unknown);
	link.testing = true;
	assert (evidence.Explain (true, link, now) == Reason::Testing);
	link.attemptAge = 61;
	assert (evidence.Explain (true, link, now) == Reason::Unknown);
	link.testing = false;
	evidence.Reset ();
	evidence.Complete (generation, true, false, now);
	assert (evidence.Explain (true, link, now) == Reason::Unknown);
	assert (evidence.Explain (false, link, now) == Reason::Unknown);
	link.error = eRouterErrorClockSkew;
	assert (evidence.Explain (true, link, now) == Reason::ClockSkew);
	link.bound = false;
	assert (evidence.Explain (true, link, now) == Reason::Unbound);
	link.restricted = true;
	assert (evidence.Explain (true, link, now) == Reason::Restricted);
	link.online = false;
	assert (evidence.Explain (true, link, now) == Reason::Offline);
	link.enabled = false;
	assert (evidence.Explain (true, link, now) == Reason::Disabled);
}

void CheckPeerTestRunGeneration ()
{
	using i2p::transport::IsPeerTestRunCurrent;
	// Only the run that scheduled the timer may act on it.
	assert (IsPeerTestRunCurrent (7, 7, true, true));
	assert (!IsPeerTestRunCurrent (6, 7, true, true)); // previous instance
	assert (!IsPeerTestRunCurrent (8, 7, true, true)); // future instance
	assert (!IsPeerTestRunCurrent (7, 7, false, true)); // stopped
	assert (!IsPeerTestRunCurrent (7, 7, true, false)); // SSU2 disabled
}

void CheckTrustedRouteStartup ()
{
	auto & transports = i2p::transport::transports;
	const i2p::data::Families registry;
	i2p::data::IdentHash trusted, other, zero;
	trusted.Fill (0x21);
	other.Fill (0x22);
	zero.Fill (0);
	const auto first = trusted.ToBase64 ();
	const auto second = other.ToBase64 ();

	assert (transports.ConfigureTrustedRoutes (true, "", "", registry));
	assert (!transports.RoutesRestricted ());
	assert (!transports.ConfigureTrustedRoutes (true, "unknown", "", registry));
	assert (transports.ConfigureTrustedRoutes (true, "", first + "," + first, registry));
	assert (transports.RoutesRestricted () && transports.IsTrustedRouter (trusted));

	// A short decode, a noncanonical final sextet or a malformed field
	// cannot admit the other router or erase the existing restriction.
	auto noncanonical = first;
	assert (noncanonical.ends_with ("E="));
	noncanonical[noncanonical.size () - 2] = 'F';
	for (const auto & bad : { std::string ("AQ=="), zero.ToBase64 (), noncanonical, "," + second, second + ",",
			 second + ",," + first, second + ",AQ==", second + ", " + first })
	{
		assert (!transports.ConfigureTrustedRoutes (true, "", bad, registry));
		assert (transports.IsTrustedRouter (trusted) && !transports.IsTrustedRouter (other));
	}
	assert (!transports.ConfigureTrustedRoutes (true, "unknown", second, registry));
	assert (transports.IsTrustedRouter (trusted) && !transports.IsTrustedRouter (other));
	assert (transports.ConfigureTrustedRoutes (true, "", first + "," + second, registry));
	assert (transports.IsTrustedRouter (trusted) && transports.IsTrustedRouter (other));
	assert (transports.ConfigureTrustedRoutes (true, "", second, registry));
	assert (!transports.IsTrustedRouter (trusted) && transports.IsTrustedRouter (other));
	assert (transports.ConfigureTrustedRoutes (false, "unknown", "AQ==", registry));
	assert (!transports.RoutesRestricted ());
	assert (transports.ConfigureTrustedRoutes (true, "", first, registry));
	assert (transports.ConfigureTrustedRoutes (true, "", "", registry));
	assert (!transports.RoutesRestricted ());
}

void CheckTrustedRouterSnapshot ()
{
	i2p::transport::Transports & transports = i2p::transport::transports;

	i2p::data::IdentHash trusted;
	trusted.Fill (0x21);
	i2p::data::IdentHash other;
	other.Fill (0x22);

	transports.RestrictRoutesToRouters ({ });
	assert (!transports.RoutesRestricted ());
	assert (!transports.IsTrustedRouter (trusted));

	transports.RestrictRoutesToRouters ({ trusted });
	assert (transports.RoutesRestricted ());
	assert (transports.IsTrustedRouter (trusted));
	assert (!transports.IsTrustedRouter (other));

	// The set is replaced while other threads query it (netDb selection,
	// session admission). An unsynchronised emptiness test here is a data
	// race that only the TSan lane can observe, so drive the interleaving.
	std::atomic<bool> stop { false };
	std::thread reader (
		[&]
		{
			while (!stop.load (std::memory_order_relaxed))
			{
				(void)transports.IsTrustedRouter (trusted);
				(void)transports.IsTrustedRouter (other);
			}
		});
	for (int i = 0; i < 2000; i++)
	{
		transports.RestrictRoutesToRouters ({ });
		transports.RestrictRoutesToRouters ({ trusted });
	}
	stop.store (true, std::memory_order_relaxed);
	reader.join ();

	// A non-empty restricted list is the last state written.
	assert (transports.IsTrustedRouter (trusted));
	assert (!transports.IsTrustedRouter (other));
	transports.RestrictRoutesToRouters ({ });
}
} // namespace

int main ()
{
	using i2p::transport::BandwidthCongestion;
	using i2p::transport::SampleBandwidth;
	static_assert (SampleBandwidth (15000, 15000) == 1000);
	constexpr auto highRate = SampleBandwidth (uint64_t { 5 } << 30, 1000);
	static_assert (i2p::transport::ReportBandwidth (highRate) == UINT32_MAX);
	static_assert (BandwidthCongestion (highRate, uint64_t { 5 } << 30) == 100);
	static_assert (SampleBandwidth (UINT64_MAX, 300000) == UINT64_MAX);
	static_assert (BandwidthCongestion (50U << 20, 50U << 20) == 100);
	static_assert (BandwidthCongestion (75U << 20, 50U << 20) == 150);
	static_assert (BandwidthCongestion (0, 0) == 100);
	using i2p::tunnel::TransitBandwidthOffer;
	struct RouterLimits
	{
		uint64_t shared;
		constexpr uint64_t GetBandwidthLimit () const { return 1000; }
		constexpr uint64_t GetTransitBandwidthLimit () const { return shared; }
	};
	constexpr RouterLimits partial { 100 };
	static_assert (TransitBandwidthOffer (partial, 0, 100, 900) == partial.GetBandwidthLimit () / 10);
	static_assert (!TransitBandwidthOffer (partial, 0, 101, 900));
	static_assert (TransitBandwidthOffer (partial, 1, 0, 900) == 99U);
	static_assert (TransitBandwidthOffer (partial, 100 * 1024 - 1, 0, 10) == 0U);
	static_assert (!TransitBandwidthOffer (partial, 100 * 1024 - 1, 1, 10));
	static_assert (!TransitBandwidthOffer (partial, 1, 100, 0));
	static_assert (TransitBandwidthOffer (partial, 1024, 99, 0) == 0U);
	static_assert (TransitBandwidthOffer (partial, 1024, 0, 10) == 10U);
	static_assert (!TransitBandwidthOffer (partial, 100 * 1024, 0, 1));
	static_assert (!TransitBandwidthOffer (RouterLimits { 0 }, 0, 0, 1));
	static_assert (!TransitBandwidthOffer (partial, UINT64_MAX, 0, 1));
	static_assert (TransitBandwidthOffer (RouterLimits { (5U << 20) + 1 }, highRate, 1, 2) == 1U);
	i2p::util::OperationLatencyTestAccess::Check ();
	i2p::transport::PeerLookupTestAccess::Check ();
	i2p::transport::EphemeralSupplierTestAccess::Check ();
	CheckTransportBudget ();
	using History = i2p::transport::TrafficHistory;
	{
		History history;
		History::Clock::time_point now { };
		History::Totals totals { };
		history.Sample (totals, now);
		for (int i = 0; i < 480; ++i)
		{
			totals[0] += i < 60 ? 65536 : 4096;
			totals[1] += 2048;
			now += std::chrono::seconds (1);
			history.Sample (totals, now);
			if (i < 479) assert (!history.Sustained (now));
		}
		const auto rates = history.Sustained (now);
		assert (rates && rates->front () == 4 && rates->back () == 2);
		now += std::chrono::seconds (6);
		assert (!history.Sustained (now));
		history.Sample (totals, now);
		assert (!history.Sustained (now));
	}
	{
		History sample;
		constexpr int64_t day = 86400;
		constexpr int64_t epoch = 19723 * day;
		const History::Clock::time_point origin { };
		assert (!sample.ArchiveSnapshot () && !sample.ArchiveRecord ());
		sample.Sample ({ }, origin, { }, { }, epoch);
		assert (sample.EnableArchive ({ }, epoch));
		assert (!sample.ArchiveRecord ());
		for (int64_t tick = 5; tick <= day; tick += 5)
		{
			const auto n = static_cast<uint64_t> (tick);
			sample.Sample ({ n, n * 2, n * 3 }, origin + std::chrono::seconds (tick), { }, { }, epoch + tick);
		}
		const auto pages = sample.ArchiveSnapshot ();
		assert (pages && (*pages)[0].Encode (0).ends_with ("-,1,1,1,1"));
		assert ((*pages)[1].Encode (2).ends_with ("-,3"));
		assert ((*pages)[1].EncodeDelay (0).ends_with ("-,-"));
		auto record = sample.ArchiveRecord ();
		assert (record && record->size () == 392);
		const std::string_view input (reinterpret_cast<const char *> (record->data ()), record->size ());
		History restored;
		assert (restored.EnableArchive (input, epoch + 2 * day));
		const auto restarted = restored.ArchiveSnapshot ();
		assert (restarted && (*restarted)[1].Encode (1).ends_with ("-,2,-"));
		assert (restored.EnableArchive (input, epoch + 17 * day));
		assert (!restored.ArchiveRecord ());
		assert (restored.EnableArchive (input, epoch));
		assert (!restored.ArchiveRecord ());
		assert (!restored.EnableArchive (input.substr (1), epoch));
		(*record)[8] = 0;
		assert (!restored.EnableArchive (input, epoch + day));
		sample.Sample ({ }, origin + std::chrono::seconds (day + 1), { }, { }, epoch + day - 1);
		assert (!sample.ArchiveRecord ());
		sample.Reset ();
		assert (!sample.ArchiveSnapshot ());
	}
	History history;
	const History::Clock::time_point start { };
	for (int64_t tick = 0; tick <= 3600; ++tick)
	{
		const auto t = static_cast<uint64_t> (tick);
		history.ObserveTunnel (tick % 2 ? 3000 : 5000);
		history.Sample ({ t, t * 7, t * 3 }, start + std::chrono::seconds (tick), 0, { });
	}
	const auto before = history.Snapshot ();
	for (const auto & page : before)
	{
		assert (page.values.back ());
		assert ((*page.values.back ())[1] == 7.0);
		assert (page.EncodeDelay (0).ends_with (",4"));
		assert (page.EncodeDelay (1).ends_with (",0"));
		assert (page.EncodeDelay (2).ends_with (",-"));
	}
	assert (before[0].values.front () && !before[2].values.front ());
	history.Sample ({ 0, 0, 0 }, start + std::chrono::seconds (3601));
	assert (!history.Snapshot ()[0].values.back ());
	history.Sample ({ 100, 100, 100 }, start + std::chrono::seconds (3701));
	assert (history.Snapshot ()[0].Encode (0).ends_with ("-,-"));
	history.Reset ();
	assert (history.Snapshot ()[0].generation != before[0].generation);
	assert (!history.Snapshot ()[0].values.front ());
	assert (before[0].values.front ());
	CheckSubnetAccounting ();
	CheckCorrectionBudget ();
	CheckSendGuards ();
	CheckPeerTestRunGeneration ();
	CheckConnectivityEvidence ();
	CheckPeerTestSelections ();
	assert (!i2p::transport::transports.RequestPeerTest (true));
	assert (!i2p::transport::transports.RequestPeerTest (false));
	i2p::transport::transports.PeerTest ();
	assert (!i2p::transport::transports.PeerTestExhausted (true));
	assert (!i2p::transport::transports.PeerTestExhausted (false));
	CheckTrustedRouteStartup ();
	CheckTrustedRouterSnapshot ();
	return 0;
}

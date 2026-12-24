/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercises ACK and UDP read authority without a router. Socket checks
 * use loopback only; retained handlers model queued timer completions.
 */

#include <array>
#include <atomic>
#include <chrono>
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <limits>
#include <future>
#include <thread>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <boost/system/system_error.hpp>
#include "UDPTunnel.h"
#include "ClientContext.h"

namespace i2p::client
{
struct TunnelInventoryTestAccess
{
	static void Check (const std::shared_ptr<ClientDestination> & destination)
	{
		using boost::asio::ip::address_v4;
		using boost::asio::ip::udp;
		ClientContext registry;
		const auto key = std::make_pair (destination->GetIdentHash (), 1);
		{
			ClientContext tls;
			auto & current = tls.m_ServerTunnels[key];
			assert (tls.BackendTLSStatus (std::string (32, '0')).empty ());
			auto installServer = [&]
			{
				current = std::make_shared<I2PServerTunnel> ("site", "127.0.0.1", 8080, destination, 1, false);
			};
			installServer ();
			const auto ticket = tls.TunnelInventory ().at (0).ticket;
			assert (tls.BackendTLSStatus (ticket) == "backend|off|idle");
			current->Start ();
			assert (tls.BackendTLSStatus (ticket).empty ());
			const auto live = tls.TunnelInventory ().at (0).ticket;
			assert (live != ticket && tls.BackendTLSStatus (live) == "backend|off|idle");
			current->Stop (true);
			assert (tls.BackendTLSStatus (live).empty ());
			const auto retired = tls.TunnelInventory ().at (0).ticket;
			auto original = current;
			installServer ();
			assert (tls.BackendTLSStatus (retired).empty ());
			const auto & stale = tls.m_ServiceTickets.at ("site");
			assert (!stale.Matches (std::shared_ptr<I2PServerTunnel> (original, current.get ()), false));
			assert (!stale.Matches (std::shared_ptr<I2PServerTunnel> (current, original.get ()), false));
			original.reset ();
			assert (stale.owner.expired () && tls.BackendTLSStatus (retired).empty ());
			const auto replacement = tls.TunnelInventory ().at (0).ticket;
			assert (replacement != retired && tls.BackendTLSStatus (replacement) == "backend|off|idle");
		}
		auto install = [&] (const char * name)
		{
			registry.m_ServerForwards[key] = std::make_shared<I2PUDPServerTunnel> (
				name, destination, address_v4::loopback (), udp::endpoint (address_v4::loopback (), 1), 1, false);
		};
		install ("server");
		const auto first = registry.TunnelInventory ().at (0);
		assert (first.kind == "udpserver" && first.controllable && !first.running);
		assert (first.ticket == registry.TunnelInventory ().at (0).ticket);
		assert (registry.SetTunnelState (first.ticket, true));
		assert (!registry.SetTunnelState (first.ticket, false));
		const auto active = registry.TunnelInventory ().at (0);
		assert (active.running && registry.SetTunnelState (active.ticket, false));
		assert (!registry.SetTunnelState (first.ticket, true));
		const auto paused = registry.TunnelInventory ().at (0);
		assert (!paused.running && registry.SetTunnelState (paused.ticket, true));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
		const auto old = registry.TunnelInventory ().at (0);
		install ("server");
		assert (!registry.SetTunnelState (old.ticket, true));
		install ("successor");
		const auto successor = registry.TunnelInventory ().at (0);
		assert (successor.name == "successor");
		using Action = ClientContext::TunnelAction;
		const std::array<std::string_view, 2> duplicate { successor.ticket, successor.ticket };
		assert (registry.ApplyTunnelBatch (duplicate, Action::Start).empty ());
		const std::array<std::string_view, 2> selected { old.ticket, successor.ticket };
		assert (registry.ApplyTunnelBatch (selected, Action::Restart) == "ss");
		assert (registry.ApplyTunnelBatch (selected, Action::Start) == "sa");
		assert (registry.ApplyTunnelBatch (selected, Action::Stop) == "ss");
		const auto running = registry.TunnelInventory ().at (0);
		const std::array<std::string_view, 1> restart { running.ticket };
		assert (registry.ApplyTunnelBatch (restart, Action::Restart) == "a");
		assert (registry.ApplyTunnelBatch (restart, Action::Restart) == "s");
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
		// Occupied listener between two valid starts. Each UDP
		// entry uses its own destination, including the late one.
		{
			ClientContext batch;
			auto & io = destination->GetService ();
			auto makeDestination = [&]
			{
				auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
					i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
				return std::make_shared<ClientDestination> (io, keys, false);
			};
			auto addServer = [&] (const char * name)
			{
				auto owner = makeDestination ();
				batch.m_ServerForwards[{ owner->GetIdentHash (), 1 }] = std::make_shared<I2PUDPServerTunnel> (
					name, owner, address_v4::loopback (), udp::endpoint (address_v4::loopback (), 1), 1, false);
				return owner;
			};
			auto a = addServer ("a");
			auto b = makeDestination ();
			auto c = addServer ("c");
			udp::socket held (io, udp::endpoint (address_v4::loopback (), 0));
			auto occupied = held.local_endpoint ();
			batch.m_ClientForwards[occupied] = std::make_shared<I2PUDPClientTunnel> (
				"b", "unused.i2p", occupied, b, 1, false, i2p::datagram::eDatagramV3);
			const auto snapshot = batch.TunnelInventory ();
			const std::array<std::string_view, 3> group {
				snapshot.at (0).ticket, snapshot.at (1).ticket, snapshot.at (2).ticket };
			auto d = addServer ("d");
			assert (batch.ApplyTunnelBatch (group, Action::Start) == "afa");
			assert (batch.ApplyTunnelBatch (group, Action::Start) == "sss");
			const auto after = batch.TunnelInventory ();
			assert (!after.at (3).running);
			assert (batch.SetTunnelState (after.at (0).ticket, false));
			assert (batch.SetTunnelState (after.at (2).ticket, false));
			for (auto & owner : { a, b, c, d }) owner->Stop ();
		}
		udp::endpoint bind (address_v4::loopback (), 0);
		registry.m_ClientForwards[bind] = std::make_shared<I2PUDPClientTunnel> (
			"client", "unused.i2p", bind, destination, 1, false, i2p::datagram::eDatagramV3);
		const auto mixed = registry.TunnelInventory ();
		assert (mixed.size () == 2 && mixed.front ().kind == "udpclient");
		assert (!mixed.front ().controllable && !mixed.back ().controllable);
		assert (!registry.SetTunnelState (mixed.front ().ticket, true));
		registry.m_ClientForwards.clear ();
		auto & firstOwner = registry.m_ServerForwards.at (key);
		const auto single = registry.TunnelInventory ().at (0);
		const auto peerKey = std::make_pair (destination->GetIdentHash (), 2);
		auto secondOwner = std::make_shared<I2PUDPServerTunnel> ("z", destination,
			address_v4::loopback (), udp::endpoint (address_v4::loopback (), 2), 2, false);
		registry.m_ServerForwards[peerKey] = secondOwner;
		const auto pair = registry.TunnelInventory ();
		assert (pair.size () == 2 && pair[0].controllable && pair[1].controllable);
		assert (single.ticket != pair[0].ticket && !registry.SetTunnelState (pair[0].ticket, true));
		const std::array<std::string_view, 2> both { pair[0].ticket, pair[1].ticket };
		assert (registry.ApplyTunnelBatch (both, Action::Start) == "aa");
		const auto live = registry.TunnelInventory ();
		const std::array<std::string_view, 2> outdated { live[0].ticket, live[1].ticket };
		secondOwner->Stop ();
		secondOwner->Start ();
		assert (registry.ApplyTunnelBatch (outdated, Action::Stop) == "ss");
		assert (firstOwner->IsRunning () && secondOwner->IsRunning ());
		const auto refreshed = registry.TunnelInventory ();
		const std::array<std::string_view, 2> current { refreshed[0].ticket, refreshed[1].ticket };
		assert (registry.ApplyTunnelBatch (current, Action::Restart) == "aa");
		const auto finalPair = registry.TunnelInventory ();
		const std::array<std::string_view, 2> withdrawn { finalPair[0].ticket, finalPair[1].ticket };
		{
			std::lock_guard gate (registry.m_TunnelLifecycle);
			registry.m_ServerForwards.erase (peerKey);
		}
		assert (registry.ApplyTunnelBatch (withdrawn, Action::Stop) == "ss");
		assert (firstOwner->IsRunning () && secondOwner->IsRunning ());
		secondOwner->Stop ();
		secondOwner.reset ();
		assert (!registry.SetTunnelState (withdrawn[0], false));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));

		// An unrelated raw slot blocks both acquisitions. Releasing
		// the conflict must suffice for a clean subsequent start.
		auto datagrams = destination->CreateDatagramDestination (false);
		auto conflict = datagrams->SetRawReceiver ([] (auto...) {}, 1);
		assert (!registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, true));
		assert (conflict && conflict.Reset ());
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, true));
		assert (registry.SetTunnelState (registry.TunnelInventory ().at (0).ticket, false));
	}
};

struct UDPPeriodicTestAccess
{
	template <typename Owner> static void Activate (Owner & owner)
	{
		owner.RetirePeriodicTimers ();
		owner.m_PeriodicAdmission = std::make_shared<UDPPeriodicAdmission> ();
		owner.m_IsStarted = true;
	}
	template <typename Owner> static void ArmStats (Owner & owner)
	{
		std::lock_guard lock (owner.m_PeriodicAdmission->mutex);
		owner.m_StatsTimer = std::make_unique<boost::asio::steady_timer> (owner.m_LocalDest->GetService ());
		owner.ScheduleStatsTimer ();
	}
	inline static thread_local bool startupCheckpointReached = false;
	template <typename Owner> static void FailStartup (Owner & owner)
	{
		startupCheckpointReached = false;
		owner.StartImpl (
			[]
			{
				startupCheckpointReached = true;
				throw std::runtime_error ("UDP startup checkpoint");
			});
	}
	template <typename Owner> static bool IsStopped (const Owner & owner)
	{
		return !owner.m_IsStarted && !owner.m_StartCleanupFailed && owner.m_PeriodicAdmission->stopRequested.load ()
			&& !owner.m_DatagramReceiver && !owner.m_RawReceiver;
	}
	static bool ClientResourcesRetired (const I2PUDPClientTunnel & owner)
	{
		return (!owner.m_LocalSocket || !owner.m_LocalSocket->is_open ()) && !owner.m_LocalReceive
			&& !owner.m_ResolveThread && owner.m_cancel_resolve.load () && owner.m_Sessions.empty ()
			&& !owner.m_LastSession && !owner.m_LastPort;
	}
	static auto CheckPendingRead (I2PUDPClientTunnel & owner)
	{
		owner.m_LocalSocket
			= std::make_unique<boost::asio::ip::udp::socket> (owner.m_LocalDest->GetService (), owner.m_LocalEndpoint);
		owner.m_cancel_resolve.store (false);
		std::lock_guard admission (owner.m_PeriodicAdmission->mutex);
		owner.RecvFromLocal ();
		auto pending = owner.m_LocalReceive;
		assert (pending);
		owner.RecvFromLocal ();
		assert (owner.m_LocalReceive == pending);
		// No completed conversation must not invent a port-zero session.
		owner.SendKeepAlive ();
		assert (!owner.m_LastSession && owner.m_LocalReceive == pending);
		owner.m_LastSession = std::make_shared<I2PUDPClientTunnel::UDPConvo> (
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1234), 0);
		owner.m_LastPort = 1234;
		owner.isIdentity = false;
		for (unsigned i = 0; i < 3; ++i) owner.SendKeepAlive ();
		assert (owner.m_LocalReceive == pending);
		owner.isIdentity = true;
		owner.m_IsSendingAllowed = false;
		owner.m_IsFirstPacket = false;
		// A bounded future timestamp makes this branch independent of the
		// runner's speed without overflowing the production timeout sum.
		owner.m_LastRepliableDatagramTime = std::numeric_limits<uint64_t>::max () - I2P_UDP_SESSION_TIMEOUT;
		owner.SendKeepAlive ();
		assert (owner.m_LocalReceive == pending);
		return pending;
	}
	static void CheckReadCompletion (I2PUDPClientTunnel & owner, bool cancel)
	{
		auto previous = owner.m_LocalReceive;
		assert (previous);
		auto & service = owner.m_LocalDest->GetService ();
		owner.isIdentity = false;
		if (cancel)
		{
			boost::system::error_code error;
			owner.m_LocalSocket->cancel (error);
			assert (!error);
		}
		else
		{
			boost::asio::ip::udp::socket sender (service, boost::asio::ip::udp::v4 ());
			const std::array<uint8_t, 1> payload { 0 };
			sender.send_to (boost::asio::buffer (payload), owner.m_LocalSocket->local_endpoint ());
		}
		service.restart ();
		// poll() only dispatches work already ready at that instant. A
		// successful send does not prove the reactor has queued its read
		// completion, particularly with kqueue. Observe the actual handler's
		// successor under one deadline; do not retry the socket operation.
		const auto deadline = std::chrono::steady_clock::now () + std::chrono::seconds (5);
		while (owner.m_LocalReceive == previous && std::chrono::steady_clock::now () < deadline)
		{
			if (!service.run_one_until (deadline)) break;
		}
		service.stop ();
		// A real dropped packet or read error rearms once. A second request
		// must leave that successor operation and its outputs untouched.
		auto successor = owner.m_LocalReceive;
		assert (successor && successor != previous);
		std::lock_guard admission (owner.m_PeriodicAdmission->mutex);
		owner.RecvFromLocal ();
		assert (owner.m_LocalReceive == successor);
	}
	template <typename Owner> static auto State (const Owner & owner) { return owner.m_PeriodicAdmission; }
	template <typename Owner>
	static UDPPeriodicHandler Prepare (
		Owner & owner, UDPPeriodicSlot slot, std::function<void (Owner &, const boost::system::error_code &)> action)
	{
		std::lock_guard lock (owner.m_PeriodicAdmission->mutex);
		return owner.MakePeriodicHandlerLocked (slot, std::move (action));
	}
};
}

namespace
{
// Drive each real tunnel's callback factory without starting sockets,
// receiver registrations, resolver threads or an executor.
template <typename Owner> void CheckPeriodicAdmission (std::shared_ptr<Owner> owner)
{
	using namespace i2p::client;
	UDPPeriodicTestAccess::Activate (*owner);
	auto activeState = UDPPeriodicTestAccess::State (*owner);
	owner->Start ();
	assert (UDPPeriodicTestAccess::State (*owner) == activeState);
	unsigned actions = 0;
	std::function<void (Owner &, const boost::system::error_code &)> action
		= [&actions] (Owner &, const boost::system::error_code &) { ++actions; };
	for (auto slot : { UDPPeriodicSlot::Stats, UDPPeriodicSlot::Maintenance })
	{
		auto old = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		auto current = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		const auto previous = actions;
		old ({ });
		old (boost::asio::error::operation_aborted);
		assert (actions == previous);
		current ({ });
		current ({ });
		assert (actions == previous + 1);
		auto cancelled = UDPPeriodicTestAccess::Prepare (*owner, slot, action);
		cancelled (boost::asio::error::operation_aborted);
		cancelled ({ });
		assert (actions == previous + 1);
	}
	auto stopped = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Stats, action);
	auto oldState = UDPPeriodicTestAccess::State (*owner);
	owner->Stop ();
	UDPPeriodicTestAccess::Activate (*owner);
	assert (UDPPeriodicTestAccess::State (*owner) != oldState);
	const auto beforeRestart = actions;
	stopped ({ });
	assert (actions == beforeRestart);

	std::promise<void> admitted, release;
	auto mayFinish = release.get_future ().share ();
	std::atomic<bool> stopReturned { false };
	std::function<void (Owner &, const boost::system::error_code &)> blockingAction
		= [&admitted, mayFinish] (Owner &, const boost::system::error_code &)
	{
		admitted.set_value ();
		mayFinish.wait ();
	};
	auto blocked = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Maintenance, blockingAction);
	auto state = UDPPeriodicTestAccess::State (*owner);
	std::jthread dispatch ([blocked] { blocked ({ }); });
	admitted.get_future ().wait ();
	std::jthread stopping (
		[&]
		{
			owner->Stop ();
			stopReturned.store (true);
		});
	state->stopRequested.wait (false);
	const bool returnedBeforeRelease = stopReturned.load ();
	release.set_value ();
	dispatch.join ();
	stopping.join ();
	assert (!returnedBeforeRelease && stopReturned.load ());
	assert (!owner->GetPeriodicCancellationError ());

	UDPPeriodicTestAccess::Activate (*owner);
	UDPPeriodicTestAccess::ArmStats (*owner);
	auto orphan = UDPPeriodicTestAccess::Prepare (*owner, UDPPeriodicSlot::Stats, action);
	std::weak_ptr<Owner> weak = owner;
	const auto beforeRelease = actions;
	owner.reset ();
	assert (weak.expired ());
	orphan ({ });
	assert (actions == beforeRelease);
}

template <typename Owner> void CheckFailedStartup (const std::shared_ptr<Owner> & owner)
{
	using namespace i2p::client;
	for (unsigned attempt = 0; attempt < 2; ++attempt)
	{
		bool originalFailure = false;
		const char * failureKind = "none";
		const char * errorCategory = "none";
		int errorValue = 0;
		try
		{
			UDPPeriodicTestAccess::FailStartup (*owner);
		}
		catch (const boost::system::system_error & error)
		{
			failureKind = "system";
			errorValue = error.code ().value ();
			errorCategory = "other";
			if (error.code ().category () == boost::system::generic_category ())
				errorCategory = "generic";
			else if (error.code ().category () == boost::system::system_category ())
				errorCategory = "system";
		}
		catch (const std::runtime_error & error)
		{
			failureKind = "runtime";
			originalFailure = std::string_view (error.what ()) == "UDP startup checkpoint";
		}
		catch (...)
		{
			failureKind = "other";
		}
		const bool reached = UDPPeriodicTestAccess::startupCheckpointReached;
		if (!originalFailure || !reached)
		{
			// Do not echo arbitrary exceptions from startup dependencies.
			constexpr const char * ownerKind = std::is_same_v<Owner, I2PUDPClientTunnel> ? "client" : "server";
			std::fprintf (stderr, "UDP startup fixture: owner=%s checkpoint=%u failure=%s category=%s code=%d\n",
				ownerKind, reached ? 1u : 0u, failureKind, errorCategory, errorValue);
		}
		assert (originalFailure && reached);
		assert (UDPPeriodicTestAccess::IsStopped (*owner));
		if constexpr (std::is_same_v<Owner, I2PUDPClientTunnel>)
			assert (UDPPeriodicTestAccess::ClientResourcesRetired (*owner));
		// Already stopped cleanup remains idempotent before retry.
		owner->Stop ();
	}
}

void TestFailedStartupRollback ()
{
	using namespace i2p::client;
	boost::asio::io_context service;
	// No executor runs: queued receive/timer completions must be safely
	// retired even when cancellation never dispatches their handlers.
	service.stop ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<ClientDestination> (service, keys, false);
	TunnelInventoryTestAccess::Check (destination);
	CheckFailedStartup (
		std::make_shared<I2PUDPServerTunnel> ("failed-server", destination, boost::asio::ip::address_v4::loopback (),
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), 1, false));
	// Exercise the other production consumer of the same buffer policy.
	// No receive starts and no datagram is sent to the loopback peer.
	{
		auto session = std::make_shared<UDPSession> (
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination,
			boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), destination->GetIdentHash (),
			1, 1);
		boost::asio::socket_base::receive_buffer_size received;
		boost::asio::socket_base::send_buffer_size sent;
		session->IPSocket.get_option (received);
		session->IPSocket.get_option (sent);
		assert (received.value () > 0 && sent.value () > 0);
		assert (session->IPSocket.non_blocking ());
		session->Stop ();
	}
	auto client = std::make_shared<I2PUDPClientTunnel> ("failed-client", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3);
	std::weak_ptr<I2PUDPClientTunnel> weakClient = client;
	CheckFailedStartup (client);
	client.reset ();
	destination->Stop ();
	// Drain canceled reads before destroying their borrowed executor.
	service.restart ();
	service.poll ();
	service.stop ();
	assert (weakClient.expired ());
}

void TestKeepAliveReadAuthority ()
{
	using namespace i2p::client;
	boost::asio::io_context service;
	service.stop ();
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<ClientDestination> (service, keys, false);
	auto owner = std::make_shared<I2PUDPClientTunnel> ("read-authority", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3);
	UDPPeriodicTestAccess::Activate (*owner);
	auto retired = UDPPeriodicTestAccess::CheckPendingRead (*owner);
	owner->Stop ();
	UDPPeriodicTestAccess::Activate (*owner);
	auto successor = UDPPeriodicTestAccess::CheckPendingRead (*owner);
	UDPPeriodicTestAccess::CheckReadCompletion (*owner, false);
	UDPPeriodicTestAccess::CheckReadCompletion (*owner, true);
	assert (retired != successor);
	assert (retired->buffer.data () != successor->buffer.data ());
	owner->Stop ();
	std::weak_ptr<I2PUDPClientTunnel> weak = owner;
	owner.reset ();
	assert (weak.expired ());
	service.restart ();
	service.poll ();
	service.stop ();
}

void TestKeepAliveDeadlineBounds ()
{
	using i2p::client::UDPKeepAliveDue;
	constexpr auto longest = std::numeric_limits<uint32_t>::max ();
	constexpr auto delay = static_cast<uint64_t> (longest) * 1000;
	assert (!UDPKeepAliveDue (delay, 0, longest));
	assert (UDPKeepAliveDue (delay + 1, 0, longest));
	constexpr auto latest = std::numeric_limits<uint64_t>::max ();
	assert (!UDPKeepAliveDue (latest, latest - 500, 1));
	assert (!UDPKeepAliveDue (1000, 2000, 1));
	assert (!UDPKeepAliveDue (2000, 1000, 1));
	assert (UDPKeepAliveDue (2001, 1000, 1));
}

void TestTunnelPeriodicAdmission ()
{
	boost::asio::io_context service;
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<i2p::client::ClientDestination> (service, keys, false);
	CheckPeriodicAdmission (std::make_shared<i2p::client::I2PUDPServerTunnel> ("periodic-server", destination,
		boost::asio::ip::address_v4::loopback (),
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 1), 1, false));
	CheckPeriodicAdmission (std::make_shared<i2p::client::I2PUDPClientTunnel> ("periodic-client", "unused.i2p",
		boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4::loopback (), 0), destination, 1, false,
		i2p::datagram::eDatagramV3));
}

class AckFixture final : public i2p::client::UDPConnection
{
public:
	explicit AckFixture (boost::asio::io_context & service)
		: UDPConnection (service, nullptr)
	{
	}

	AckHandler Prepare (uint32_t sequence)
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		m_AckTimerSeqn = sequence;
		return MakeAckHandlerLocked ();
	}

	unsigned Actions () const { return m_Actions; }
	void WaitForStopRequest () const { m_AckAdmission->stopRequested.wait (false); }
	std::function<void ()> beforeAction;

protected:
	void HandleAckTimeout () override
	{
		if (beforeAction) beforeAction ();
		++m_Actions;
	}

private:
	unsigned m_Actions = 0;
};
}

static void TestStreamrSubscriptions ()
{
	using namespace std::chrono_literals;
	using Table = i2p::client::StreamrSubscriptions;
	Table table;
	const Table::Clock::time_point now {};
	i2p::data::IdentHash peer {};
	const std::array<uint8_t, 1> subscribe { 0 }, remove { 1 }, invalid { 2 };
	Table limited (1);
	assert (limited.Apply (peer, 1, subscribe, now));
	assert (!limited.Apply (peer, 2, subscribe, now));
	assert (limited.Apply (peer, 2, subscribe, now + 61s));
	assert (!table.Apply (peer, 1, {}, now));
	assert (!table.Apply (peer, 1, invalid, now));
	assert (!table.Apply (peer, 0, subscribe, now));
	for (uint16_t port = 1; port <= 10; ++port)
		assert (table.Apply (peer, port, subscribe, now));
	assert (!table.Apply (peer, 11, subscribe, now));
	assert (table.Apply (peer, 2, remove, now));
	assert (!table.Apply (peer, 2, remove, now));
	assert (table.Apply (peer, 11, subscribe, now));
	assert (table.Apply (peer, 1, subscribe, now + 10s));
	assert (table.Live (now + 59s).size () == 10);
	auto survivors = table.Live (now + 60s);
	assert (survivors.size () == 1 && survivors.front ().port == 1);
	assert (table.Live (now + 70s).empty ());
	assert (!table.Charge (0, 1, now));
	assert (!table.Charge (16385, 1, now));
	for (unsigned i = 0; i < 6; ++i) assert (table.Charge (16384, 10, now));
	assert (!table.Charge (16384, 10, now));
	assert (table.Charge (16384, 4, now));
	assert (!table.Charge (1, 1, now));
	for (unsigned i = 0; i < 1024; ++i) assert (table.Charge (1, 1, now + 1s));
	assert (!table.Charge (1, 1, now + 1s));
	// Immediate initial subscribe, five 2s retry intervals, then 10s cadence
	// (Java Pinger.java).
	for (std::size_t sent = 1; sent <= 8; ++sent)
		assert (i2p::client::StreamrSubscribeDelay (sent) == (sent <= 5 ? 2s : 10s));
}

int main ()
{
	TestStreamrSubscriptions ();
	TestKeepAliveReadAuthority ();
	TestFailedStartupRollback ();
	TestKeepAliveDeadlineBounds ();
	TestTunnelPeriodicAdmission ();
	boost::asio::io_context service;
	auto connection = std::make_shared<AckFixture> (service);

	// Acknowledgment retires a successful completion before its dispatch.
	auto acknowledged = connection->Prepare (7);
	connection->Acked (7);
	acknowledged ({ });
	assert (connection->Actions () == 0);

	// An old wait cannot consume or mutate a successor's authority.
	auto stale = connection->Prepare (8);
	connection->CancelAckTimer ();
	assert (!connection->GetAckCancellationError ());
	auto current = connection->Prepare (9);
	stale ({ });
	assert (connection->Actions () == 0);
	current ({ });
	current ({ });
	assert (connection->Actions () == 1);

	// A zero-sequence probe is still a real wait. Clearing its whole
	// outstanding window must revoke that wait before a queued success.
	auto probe = connection->Prepare (0);
	connection->m_UnackedDatagrams.push_back ({ 9, 1 });
	connection->Acked (9);
	probe ({ });
	assert (connection->Actions () == 1);
	assert (connection->m_UnackedDatagrams.empty ());

	// An error retires the active sequence, allowing subsequent waits.
	auto failed = connection->Prepare (15);
	failed (boost::asio::error::operation_aborted);
	assert (connection->m_AckTimerSeqn.load () == 0);
	failed ({ });
	assert (connection->Actions () == 1);

	// Restart cannot revive a completion admitted by a prior run.
	auto stopped = connection->Prepare (10);
	connection->Stop ();
	connection->Start ();
	auto restarted = connection->Prepare (11);
	stopped ({ });
	assert (connection->Actions () == 1);
	restarted ({ });
	assert (connection->Actions () == 2);

	// The timeout action is admitted before Stop requests the gate.
	// Wait on the actual stop request, not a signal sent before Stop.
	std::promise<void> admitted;
	std::promise<void> releaseAction;
	auto mayFinish = releaseAction.get_future ().share ();
	std::atomic<bool> actionFinished { false }, stopReturned { false };
	std::atomic<bool> stoppedAfterAction { false };
	connection->beforeAction = [&]
	{
		admitted.set_value ();
		mayFinish.wait ();
		actionFinished.store (true);
	};
	auto blocked = connection->Prepare (16);
	std::jthread dispatch ([blocked] { blocked ({ }); });
	admitted.get_future ().wait ();
	std::jthread stop (
		[&]
		{
			connection->Stop ();
			stoppedAfterAction.store (actionFinished.load ());
			stopReturned.store (true);
		});
	connection->WaitForStopRequest ();
	const bool returnedBeforeRelease = stopReturned.load ();
	releaseAction.set_value ();
	dispatch.join ();
	stop.join ();
	assert (!returnedBeforeRelease);
	assert (stoppedAfterAction.load ());
	assert (stopReturned.load ());
	connection->beforeAction = { };
	connection->Start ();

	// Even a real undrained wait must not retain its owning connection.
	connection->ScheduleAckTimer (12);
	std::weak_ptr<AckFixture> released = connection;
	auto retained = connection->Prepare (13);
	connection.reset ();
	assert (released.expired ());
	retained ({ });
	return 0;
}

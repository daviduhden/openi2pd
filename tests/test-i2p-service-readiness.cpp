/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Exercise readiness ownership without listeners or live peers. Friend
 * access delivers actual timer transactions deterministically; canceled
 * executor completions still drain through the production handler.
 */

#include <cassert>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include "I2PService.h"
#include "ClientContext.h"
#include "Log.h"
#include "Streaming.h"
#include "io-context-drain.h"

namespace i2p::client
{
struct I2PServiceReadinessTestAccess
{
	using Checkpoint = I2PService::ReadyCheckpoint;
	inline static Checkpoint fault = Checkpoint::WaitAllocation;
	inline static unsigned observed = 0;
	static void Inject (Checkpoint point)
	{
		if (point != fault) return;
		++observed;
		throw std::bad_alloc { };
	}
	static void SetFault (I2PService & service, Checkpoint point, bool enabled)
	{
		auto generation = service.GetReadyGeneration ();
		std::lock_guard lock (generation->mutex);
		fault = point;
		observed = 0;
		generation->checkpointForTesting = enabled ? &Inject : nullptr;
	}
	static void ExpireFirst (I2PService & service)
	{
		auto generation = service.GetReadyGeneration ();
		std::lock_guard lock (generation->mutex);
		assert (generation->callbacks.size () == 2);
		// Zero is the production never-expire sentinel, not a past deadline.
		// A closed clock avoids assumptions about the runner's uptime.
		generation->nowForTesting = [] () -> uint64_t { return 42; };
		generation->callbacks.front ().second = 41;
		generation->callbacks.back ().second = (std::numeric_limits<uint64_t>::max) ();
		assert (generation->callbacks.front ().second != I2PService::NEVER_TIMES_OUT);
		assert (generation->callbacks.front ().second <= generation->nowForTesting ());
	}
	static void UseFixtureClock (I2PService & service)
	{
		auto generation = service.GetReadyGeneration ();
		std::lock_guard lock (generation->mutex);
		generation->nowForTesting = [] () -> uint64_t { return 42; };
	}
	static auto Snapshot (I2PService & service)
	{
		auto generation = service.GetReadyGeneration ();
		assert (generation);
		std::lock_guard lock (generation->mutex);
		return std::pair (generation, generation->wait);
	}
	static size_t Pending (I2PService & service)
	{
		auto generation = service.GetReadyGeneration ();
		if (!generation) return 0;
		std::lock_guard lock (generation->mutex);
		return generation->callbacks.size ();
	}
	static uint64_t LastDeadline (I2PService & service)
	{
		auto generation = service.GetReadyGeneration ();
		std::lock_guard lock (generation->mutex);
		return generation->callbacks.back ().second;
	}
	template <class Ticket> static void Cancel (const Ticket & ticket)
	{
		std::lock_guard lock (ticket.first->mutex);
		ticket.first->timer.cancel ();
	}
	template <class Ticket> static void Deliver (const Ticket & ticket, const boost::system::error_code & error)
	{
		assert (ticket.second);
		I2PService::HandleReadyCheckTimer (error, ticket.first, ticket.second);
	}
	static auto Guard (I2PService & service, StreamRequestComplete complete)
	{
		const auto generation = service.GetReadyGeneration ();
		return I2PService::GuardStreamCompletion (generation, generation->Session (), std::move (complete));
	}
	static auto IdleSnapshot (I2PService & service)
	{
		std::lock_guard lock (service.m_IdleMutex);
		return service.m_IdleWait;
	}
	static auto PendingResume (I2PService & service)
	{
		std::lock_guard lock (service.m_IdleMutex);
		return service.m_ResumeToken;
	}
	static auto IdleDeadline (boost::asio::steady_timer::time_point now, uint64_t idleTime)
	{
		return I2PService::IdleDeadline (now, idleTime);
	}
	static void RearmIdle (I2PService & service) { service.ScheduleIdleCheckTimer (); }
	static void Elapse (I2PService & service, uint64_t milliseconds)
	{
		std::lock_guard lock (service.m_IdleMutex);
		assert (service.m_Running.load () && service.m_IdleWait);
		service.m_IdleWait.reset ();
		service.ApplyIdleLocked (milliseconds);
	}
	template <class Ticket>
	static void DeliverIdle (I2PService & service, const Ticket & ticket, const boost::system::error_code & error)
	{
		service.HandleIdleCheckTimer (error, ticket);
	}
};
}

namespace
{
using Access = i2p::client::I2PServiceReadinessTestAccess;
using Error = boost::system::error_code;

struct Fixture
{
	boost::asio::io_context executor;
	std::shared_ptr<i2p::client::ClientDestination> destination;
	std::shared_ptr<i2p::client::I2PService> owner;

	Fixture ()
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		destination = std::make_shared<i2p::client::ClientDestination> (executor, keys, false);
		owner = std::make_shared<i2p::client::I2PService> (destination);
	}
	~Fixture ()
	{
		if (owner) owner->Stop ();
		owner.reset ();
		Drain ();
	}
	void Drain () { i2p::test::DrainReadyHandlers (executor); }
	void Dispatch ()
	{
		auto ticket = Access::Snapshot (*owner);
		Access::Cancel (ticket);
		Access::Deliver (ticket, boost::asio::error::timed_out);
		Drain ();
	}
};

void TestUnresolvedDestinationDoesNotLogOperand ()
{
	Fixture fixture;
	auto & logger = i2p::log::Logger ();
	// A sentinel and the outcome assertion prevent a disabled logger
	// from making the negative credential checks pass vacuously.
	LogPrint (eLogWarning, "service-redaction-capture-begin");
	const auto before = logger.GetRecent (0, i2p::log::LOG_RECENT_CAPACITY);
	assert (!before.empty ());
	assert (before.back ().text == "service-redaction-capture-begin");
	const auto sequence = before.back ().sequence;
	unsigned completions = 0;
	fixture.owner->CreateStream (
		[&] (std::shared_ptr<i2p::stream::Stream> stream)
		{
			++completions;
			assert (!stream);
		},
		"https://redaction-user:redaction-password@invalid.example/"
		"redaction-path?token=redaction-token");
	assert (completions == 1);
	fixture.Drain ();
	assert (completions == 1);
	const auto records = logger.GetRecent (sequence, i2p::log::LOG_RECENT_CAPACITY);
	unsigned outcomes = 0;
	for (const auto & record : records)
	{
		assert (record.text.find ("redaction-user") == std::string::npos);
		assert (record.text.find ("redaction-password") == std::string::npos);
		assert (record.text.find ("redaction-path") == std::string::npos);
		assert (record.text.find ("redaction-token") == std::string::npos);
		if (record.text == "I2PService: Remote destination not found") ++outcomes;
	}
	assert (outcomes == 1);
}

void TestReentrantRegistrationAndStaleWait ()
{
	Fixture fixture;
	int first = 0, second = 0;
	// Construction, without Start(), preserves the pre-start API.
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::timed_out);
			++first;
			fixture.owner->AddReadyCallback (
				[&] (const Error & nested)
				{
					assert (nested == boost::asio::error::timed_out);
					++second;
				});
		});
	fixture.Dispatch ();
	assert (first == 1 && second == 0);
	assert (Access::Pending (*fixture.owner) == 1);
	// Draining the canceled first wait must not cancel the rearmed wait.
	fixture.Dispatch ();
	assert (first == 1 && second == 1);
}

void TestStopRestartAndReentrantStop ()
{
	Fixture fixture;
	int retired = 0, current = 0;
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::operation_aborted);
			++retired;
		});
	auto old = Access::Snapshot (*fixture.owner);
	fixture.owner->Stop ();
	fixture.owner->Start ();
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::timed_out);
			++current;
		});
	Access::Deliver (old, boost::asio::error::timed_out);
	fixture.Drain ();
	assert (retired == 1 && current == 0);
	assert (Access::Pending (*fixture.owner) == 1);
	fixture.Dispatch ();
	assert (current == 1);

	fixture.owner->AddReadyCallback (
		[&] (const Error &)
		{
			fixture.owner->Stop ();
			fixture.owner->Start ();
		});
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::operation_aborted);
			++retired;
		});
	fixture.Dispatch ();
	assert (retired == 2);
}

void TestClearAndLateStreamCompletion ()
{
	Fixture fixture;
	int calls = 0;
	auto completion = Access::Guard (*fixture.owner,
		[&] (auto stream)
		{
			assert (!stream);
			++calls;
		});
	fixture.owner->ClearHandlers ();
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (fixture.destination);
	auto stream = std::make_shared<i2p::stream::Stream> (fixture.executor, streaming);
	completion (stream);
	fixture.Drain ();
	assert (calls == 1);
	assert (stream->GetStatus () == i2p::stream::eStreamStatusTerminated);

	fixture.owner->Stop ();
	fixture.owner->ClearHandlers (); // Clearing must not reopen a stop.
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::operation_aborted);
			++calls;
		});
	fixture.Drain ();
	assert (calls == 2 && Access::Pending (*fixture.owner) == 0);

	fixture.owner->Start ();
	auto destroyed = Access::Guard (*fixture.owner,
		[&] (auto result)
		{
			assert (!result);
			++calls;
		});
	std::weak_ptr<i2p::client::I2PService> released = fixture.owner;
	fixture.owner.reset ();
	assert (released.expired ());
	auto late = std::make_shared<i2p::stream::Stream> (fixture.executor, streaming);
	destroyed (late);
	fixture.Drain ();
	assert (calls == 3);
	assert (late->GetStatus () == i2p::stream::eStreamStatusTerminated);
}

void TestQueueBoundAndTimeoutSaturation ()
{
	Fixture fixture;
	fixture.owner->SetConnectTimeout ((std::numeric_limits<uint64_t>::max) ());
	size_t aborted = 0, busy = 0;
	for (size_t index = 0; index < i2p::client::MAX_SERVICE_READY_CALLBACKS; ++index)
		fixture.owner->AddReadyCallback (
			[&] (const Error & error)
			{
				assert (error == boost::asio::error::operation_aborted);
				++aborted;
			});
	assert (Access::LastDeadline (*fixture.owner) == (std::numeric_limits<uint64_t>::max) ());
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::no_buffer_space);
			++busy;
		});
	assert (busy == 1); // Refusal cannot grow the executor's work queue.
	fixture.Drain ();
	assert (busy == 1 && aborted == 0);
	assert (Access::Pending (*fixture.owner) == i2p::client::MAX_SERVICE_READY_CALLBACKS);
	fixture.owner->Stop ();
	fixture.Drain ();
	assert (aborted == i2p::client::MAX_SERVICE_READY_CALLBACKS);
}

void TestThrowingCallbackDoesNotAbandonPeers ()
{
	Fixture fixture;
	int completed = 0;
	fixture.owner->AddReadyCallback ([] (const Error &) { throw std::runtime_error ("fixture"); });
	fixture.owner->AddReadyCallback ([&] (const Error &) { ++completed; });
	fixture.Dispatch ();
	assert (completed == 1);
}

void TestReadinessArmingFailure ()
{
	for (auto point : { Access::Checkpoint::WaitAllocation, Access::Checkpoint::WaitRegistration })
	{
		Fixture fixture;
		unsigned refused = 0;
		Access::SetFault (*fixture.owner, point, true);
		fixture.owner->AddReadyCallback (
			[&] (const Error & error)
			{
				assert (error == boost::asio::error::no_buffer_space);
				assert (Access::Pending (*fixture.owner) == 0); // Not under the mutex.
				++refused;
			});
		assert (refused == 1 && Access::observed == 1);
		assert (!Access::Snapshot (*fixture.owner).second);
		Access::SetFault (*fixture.owner, point, false);
		fixture.owner->AddReadyCallback ([&] (const Error &) { ++refused; });
		fixture.Dispatch ();
		assert (refused == 2);
	}
}

void TestReadinessSelectionAndRearmFailure ()
{
	for (auto point : { Access::Checkpoint::WaitAllocation, Access::Checkpoint::WaitRegistration,
			 Access::Checkpoint::SelectionAllocation })
	{
		Fixture fixture;
		unsigned expired = 0, refused = 0;
		fixture.owner->AddReadyCallback (
			[&] (const Error & error)
			{
				assert (Access::Pending (*fixture.owner) == 0);
				if (point == Access::Checkpoint::SelectionAllocation)
				{
					assert (error == boost::asio::error::no_buffer_space);
					++refused;
				}
				else
				{
					assert (error == boost::asio::error::timed_out);
					++expired;
				}
			});
		fixture.owner->AddReadyCallback (
			[&] (const Error & error)
			{
				assert (error == boost::asio::error::no_buffer_space);
				assert (Access::Pending (*fixture.owner) == 0);
				++refused;
			});
		Access::ExpireFirst (*fixture.owner);
		auto old = Access::Snapshot (*fixture.owner);
		Access::Cancel (old);
		Access::SetFault (*fixture.owner, point, true);
		Access::Deliver (old, { });
		assert (Access::observed == 1);
		assert (expired + refused == 2);
		assert (!Access::Snapshot (*fixture.owner).second);
		Access::SetFault (*fixture.owner, point, false);
		fixture.Drain ();
		assert (expired + refused == 2); // Canceled predecessor has no authority.
	}
}

void TestZeroDeadlineDoesNotExpire ()
{
	Fixture fixture;
	fixture.owner->SetConnectTimeout (0);
	unsigned calls = 0;
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::operation_aborted);
			++calls;
		});
	assert (Access::LastDeadline (*fixture.owner) == 0);
	Access::UseFixtureClock (*fixture.owner);
	auto old = Access::Snapshot (*fixture.owner);
	Access::Cancel (old);
	Access::Deliver (old, { });
	assert (calls == 0 && Access::Pending (*fixture.owner) == 1);
	assert (Access::Snapshot (*fixture.owner).second != old.second);
	fixture.owner->Stop ();
	fixture.Drain ();
	assert (calls == 1);
}

void TestPendingTimerDoesNotRetainOwnerOrDestination ()
{
	Fixture fixture;
	int aborted = 0;
	fixture.owner->AddReadyCallback (
		[&] (const Error & error)
		{
			assert (error == boost::asio::error::operation_aborted);
			++aborted;
		});
	std::weak_ptr<i2p::client::I2PService> owner = fixture.owner;
	std::weak_ptr<i2p::client::ClientDestination> destination = fixture.destination;
	fixture.owner.reset ();
	fixture.destination.reset ();
	assert (owner.expired () && destination.expired ());
	assert (aborted == 0); // Cancellation is queued, not invoked in teardown.
	fixture.Drain ();
	assert (aborted == 1);
}

void TestOwnedExecutorDestructionWithPendingCancellation ()
{
	auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	// Do not start the destination: destruction shuts down its executor
	// without a worker thread or final poll. Queued callbacks are
	// discarded with that executor.
	auto destination = std::make_shared<i2p::client::RunnableClientDestination> (keys, false);
	auto service = std::make_shared<i2p::client::I2PService> (destination);
	service->SetCloseIdleTime (i2p::client::I2P_SERVICE_MIN_CLOSE_IDLE_TIME);
	service->Start ();
	int invoked = 0;
	service->AddReadyCallback ([&] (const Error &) { ++invoked; });
	std::weak_ptr<i2p::client::I2PService> releasedService = service;
	std::weak_ptr<i2p::client::RunnableClientDestination> releasedDestination = destination;
	service.reset ();
	destination.reset ();
	assert (releasedService.expired () && releasedDestination.expired ());
	assert (invoked == 0);
}

void TestIdleWaitRevocationAndRestart ()
{
	Fixture fixture;
	fixture.owner->SetCloseIdleTime (i2p::client::I2P_SERVICE_MIN_CLOSE_IDLE_TIME);
	fixture.owner->Start ();
	auto first = Access::IdleSnapshot (*fixture.owner);
	assert (first);
	Access::RearmIdle (*fixture.owner);
	auto second = Access::IdleSnapshot (*fixture.owner);
	assert (second && second != first);
	Access::DeliverIdle (*fixture.owner, first, { });
	assert (Access::IdleSnapshot (*fixture.owner) == second);
	Access::DeliverIdle (*fixture.owner, second, boost::asio::error::operation_aborted);
	assert (Access::IdleSnapshot (*fixture.owner) == second);
	fixture.owner->Stop ();
	Access::DeliverIdle (*fixture.owner, second, { });
	assert (!Access::IdleSnapshot (*fixture.owner));
	assert (!fixture.destination->IsIdling ());
	fixture.owner->Start ();
	auto restarted = Access::IdleSnapshot (*fixture.owner);
	assert (restarted && restarted != second);
	Access::DeliverIdle (*fixture.owner, second, { });
	assert (Access::IdleSnapshot (*fixture.owner) == restarted);
	assert (!fixture.destination->IsIdling ());
}

void TestIdleTimerDoesNotRetainOwnerOrDestination ()
{
	Fixture fixture;
	fixture.owner->SetCloseIdleTime (i2p::client::I2P_SERVICE_MIN_CLOSE_IDLE_TIME);
	fixture.owner->Start ();
	assert (Access::IdleSnapshot (*fixture.owner));
	std::weak_ptr<i2p::client::I2PService> owner = fixture.owner;
	std::weak_ptr<i2p::client::ClientDestination> destination = fixture.destination;
	fixture.owner.reset ();
	fixture.destination.reset ();
	assert (owner.expired () && destination.expired ());
	fixture.Drain ();
}

void TestIdleDeadlineSaturation ()
{
	using Timer = boost::asio::steady_timer;
	using std::chrono::milliseconds;
	const auto epoch = Timer::time_point { };
	assert (Access::IdleDeadline (epoch, 60000) == epoch + milliseconds (30000));
	assert (Access::IdleDeadline (epoch, 0) == epoch);
	const auto nearEnd = Timer::time_point::max () - milliseconds (1);
	assert (Access::IdleDeadline (nearEnd, 60000) == Timer::time_point::max ());
	assert (Access::IdleDeadline (nearEnd, std::numeric_limits<uint64_t>::max ()) == Timer::time_point::max ());
}

void TestFreshActivityRearmsIdleAuthority ()
{
	Fixture fixture;
	fixture.owner->SetCloseIdleTime (i2p::client::I2P_SERVICE_MIN_CLOSE_IDLE_TIME);
	fixture.owner->Start ();
	auto retired = Access::IdleSnapshot (*fixture.owner);
	fixture.destination->SetIsIdling (true);
	fixture.owner->UpdateLastActivityTime ();
	assert (!fixture.destination->IsIdling ());
	auto current = Access::IdleSnapshot (*fixture.owner);
	assert (current && current != retired);
	Access::DeliverIdle (*fixture.owner, retired, { });
	assert (!fixture.destination->IsIdling ());
	assert (Access::IdleSnapshot (*fixture.owner) == current);
}

void TestExclusiveIdlePhases ()
{
	using Demand = i2p::tunnel::PoolDemand;
	Fixture fixture;
	auto & service = *fixture.owner;
	const auto identity = fixture.destination->GetIdentHash ();
	assert (!service.HasIdlePolicy ());
	service.SetReduceIdleTime (1); // clamped to 30 seconds
	assert (service.HasIdlePolicy ());
	service.SetCloseIdleTime (60000);
	service.Start ();
	Access::Elapse (service, 29999);
	assert (service.GetIdleDemand () == Demand::Active);
	Access::Elapse (service, 30000);
	assert (service.GetIdleDemand () == Demand::Reduced && !fixture.destination->IsIdling ());
	const auto pendingClose = Access::IdleSnapshot (service);
	assert (pendingClose);
	service.UpdateLastActivityTime ();
	assert (service.GetIdleDemand () == Demand::Active);
	const auto renewed = Access::IdleSnapshot (service);
	assert (renewed && renewed != pendingClose);
	Access::DeliverIdle (service, pendingClose, { });
	assert (Access::IdleSnapshot (service) == renewed);
	Access::Elapse (service, 59999);
	assert (service.GetIdleDemand () == Demand::Reduced);
	Access::Elapse (service, 60000);
	assert (service.GetIdleDemand () == Demand::Suspended && fixture.destination->IsIdling ());
	assert (!Access::IdleSnapshot (service));
	service.UpdateLastActivityTime ();
	assert (service.GetIdleDemand () == Demand::Active && !fixture.destination->IsIdling ());
	assert (fixture.destination->GetIdentHash () == identity);
	Access::Elapse (service, 60000);
	service.Stop ();
	assert (service.GetIdleDemand () == Demand::Active && !fixture.destination->IsIdling ());
	service.SetCloseIdleTime (0);
	service.SetNewDestOnResume (true);
	service.Start ();
	Access::Elapse (service, 60000);
	assert (service.GetIdleDemand () == Demand::Reduced && !Access::IdleSnapshot (service));
	service.UpdateLastActivityTime ();
	assert (service.GetIdleDemand () == Demand::Active && Access::IdleSnapshot (service));
	assert (fixture.destination->GetIdentHash () == identity);
}

void TestRevokedIdentityRenewal ()
{
	using Demand = i2p::tunnel::PoolDemand;
	Fixture fixture;
	auto & service = *fixture.owner;
	const auto initial = fixture.destination->GetPrivateKeysSnapshot ();
	service.SetCloseIdleTime (60000);
	service.SetNewDestOnResume (true);
	service.Start ();
	Access::Elapse (service, 60000);
	service.UpdateLastActivityTime ();
	const auto first = Access::PendingResume (service);
	assert (first);
	service.UpdateLastActivityTime ();
	assert (first == Access::PendingResume (service));
	service.Stop ();
	assert (!Access::PendingResume (service));
	service.Start ();
	Access::Elapse (service, 60000);
	fixture.Drain ();
	assert (fixture.destination->IsIdling () && !Access::PendingResume (service));
	assert (fixture.destination->GetPrivateKeysSnapshot () == initial);

	// This fixture has no registry entry. Never resume under the old
	// identity when the replacement cannot be registered.
	if (fixture.executor.stopped ()) fixture.executor.restart ();
	fixture.destination->Start ();
	service.UpdateLastActivityTime ();
	assert (Access::PendingResume (service) && Access::PendingResume (service) != first);
	fixture.Drain ();
	assert (!Access::PendingResume (service) && service.GetIdleDemand () == Demand::Suspended);
	assert (fixture.destination->GetPrivateKeysSnapshot () == initial);
	fixture.executor.stop ();
	fixture.destination->Stop ();
}

void TestRegisteredIdentityRenewal ()
{
	using namespace i2p::client;
	using Demand = i2p::tunnel::PoolDemand;
	boost::asio::io_context executor;
	auto & registry = i2p::client::context;
	auto destination = registry.CreateNewLocalDestination (executor, false,
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	auto owner = std::make_shared<I2PService> (destination);
	owner->SetCloseIdleTime (60000);
	owner->SetNewDestOnResume (true);
	owner->SetConnectTimeout (60);
	owner->Start ();
	i2p::test::DrainReadyHandlers (executor);
	const auto initial = destination->GetPrivateKeysSnapshot ();
	const auto original = destination->GetIdentHash ();
	auto primary = destination->GetDefaultStreamingDestination ();
	auto oldStream = primary->CreateOutgoingStreamForTesting ();
	assert (oldStream && registry.FindLocalDestination (original) == destination);
	unsigned refused = 0;
	auto rejected = [&refused] (auto stream)
	{
		assert (!stream);
		++refused;
	};
	auto lateResult = Access::Guard (*owner, rejected);
	i2p::data::IdentHash remote;
	remote.Fill (0x4a);
	auto address = std::make_shared<const Address> (remote);

	// Both calls originate off the destination executor. The first
	// performs the renewal. The second can join this same suspension.
	Access::Elapse (*owner, 60000);
	owner->CreateStream (rejected, address, 80);
	owner->CreateStream (rejected, address, 81);
	assert (destination->IsIdling () && !refused && !Access::Pending (*owner));
	i2p::test::DrainReadyHandlers (executor);
	const auto renewed = destination->GetIdentHash ();
	assert (renewed != original && initial->GetPublic ()->GetIdentHash () == original);
	assert (!registry.FindLocalDestination (original) && registry.FindLocalDestination (renewed) == destination);
	assert (!destination->IsIdling () && owner->GetIdleDemand () == Demand::Active);
	assert (!Access::PendingResume (*owner) && Access::IdleSnapshot (*owner));
	assert (!refused && Access::Pending (*owner) == 2);
	assert (oldStream->GetStatus () == i2p::stream::eStreamStatusTerminated);
	assert (!primary->CreateOutgoingStreamForTesting ());
	auto successor = destination->GetDefaultStreamingDestination ();
	assert (successor && successor != primary);
	auto stream = successor->CreateOutgoingStreamForTesting ();
	assert (stream);
	lateResult (stream);
	i2p::test::DrainReadyHandlers (executor);
	assert (refused == 1 && stream->GetStatus () == i2p::stream::eStreamStatusTerminated);
	owner->UpdateLastActivityTime ();
	assert (destination->GetIdentHash () == renewed);

	// Stop retires both readiness callbacks and an already queued open.
	// A new suspension on the same listener cannot reauthorize that open.
	Access::Elapse (*owner, 60000);
	owner->CreateStream (rejected, address, 82);
	owner->Stop ();
	owner->Start ();
	Access::Elapse (*owner, 60000);
	i2p::test::DrainReadyHandlers (executor);
	assert (refused == 4 && !Access::Pending (*owner));
	assert (destination->IsIdling () && destination->GetIdentHash () == renewed);
	owner->UpdateLastActivityTime ();
	assert (Access::PendingResume (*owner));
	i2p::test::DrainReadyHandlers (executor);
	const auto finalHash = destination->GetIdentHash ();
	assert (finalHash != renewed && !registry.FindLocalDestination (renewed));
	assert (registry.FindLocalDestination (finalHash) == destination && !destination->IsIdling ());
	owner->Stop ();
	owner.reset ();
	executor.stop ();
	registry.DeleteLocalDestination (destination);
	i2p::test::DrainReadyHandlers (executor);
	assert (!registry.FindLocalDestination (finalHash) && refused == 4);
}

void TestManagedIdleHandover ()
{
	using Demand = i2p::tunnel::PoolDemand;
	Fixture fixture;
	auto & service = *fixture.owner;
	auto previous = std::make_shared<i2p::client::I2PService> (fixture.destination);
	service.EnableIdleHandover ();
	service.SetReduceIdleTime (30000);
	service.SetCloseIdleTime (60000);
	service.Start ();
	Access::Elapse (service, 30000);
	assert (service.GetIdleDemand () == Demand::Active);
	Access::Elapse (service, 60000);
	assert (service.GetIdleDemand () == Demand::Active && !fixture.destination->IsIdling ());
	previous.reset ();
	Access::Elapse (service, 30000);
	assert (service.GetIdleDemand () == Demand::Reduced);
	Access::Elapse (service, 60000);
	assert (service.GetIdleDemand () == Demand::Suspended);
	service.UpdateLastActivityTime ();
	assert (service.GetIdleDemand () == Demand::Active && Access::IdleSnapshot (service));
}

void TestSharedDestinationRestoresDemand ()
{
	using Demand = i2p::tunnel::PoolDemand;
	Fixture fixture;
	auto & service = *fixture.owner;
	service.SetReduceIdleTime (30000);
	service.SetCloseIdleTime (45000);
	service.Start ();
	Access::Elapse (service, 30000);
	assert (service.GetIdleDemand () == Demand::Reduced);
	{
		auto second = std::make_shared<i2p::client::I2PService> (fixture.destination);
		second->SetReduceIdleTime (30000);
		second->Start ();
		assert (!Access::IdleSnapshot (*second));
		assert (service.GetIdleDemand () == Demand::Active);
		Access::Elapse (service, 45000);
		assert (!fixture.destination->IsIdling () && service.GetIdleDemand () == Demand::Active);
		second->Stop ();
	}
	service.UpdateLastActivityTime ();
	Access::Elapse (service, 45000);
	assert (fixture.destination->IsIdling ());
	auto late = std::make_shared<i2p::client::I2PService> (fixture.destination);
	assert (!fixture.destination->IsIdling () && service.GetIdleDemand () == Demand::Active);
	late.reset ();
	service.Stop ();
	service.SetReduceIdleTime (45000);
	service.Start ();
	Access::Elapse (service, 45000);
	assert (service.GetIdleDemand () == Demand::Suspended);
}

void TestDestinationIdleStateAcrossThreads ()
{
	Fixture fixture;
	// These production APIs are used by the service and tunnel pool.
	// The barrier establishes concurrent authority without timing sleeps.
	std::barrier ready (2);
	unsigned observations = 0;
	std::jthread writer (
		[&]
		{
			ready.arrive_and_wait ();
			for (unsigned index = 0; index < 10000; ++index) fixture.destination->SetIsIdling (index % 2 != 0);
			fixture.destination->SetIsIdling (true);
		});
	std::jthread reader (
		[&]
		{
			ready.arrive_and_wait ();
			for (unsigned index = 0; index < 10000; ++index) observations += fixture.destination->IsIdling () ? 1 : 0;
		});
	writer.join ();
	reader.join ();
	assert (observations <= 10000);
	assert (fixture.destination->IsIdling ());
}
}

int main ()
{
	TestUnresolvedDestinationDoesNotLogOperand ();
	TestReentrantRegistrationAndStaleWait ();
	TestStopRestartAndReentrantStop ();
	TestClearAndLateStreamCompletion ();
	TestQueueBoundAndTimeoutSaturation ();
	TestThrowingCallbackDoesNotAbandonPeers ();
	TestReadinessArmingFailure ();
	TestReadinessSelectionAndRearmFailure ();
	TestZeroDeadlineDoesNotExpire ();
	TestPendingTimerDoesNotRetainOwnerOrDestination ();
	TestOwnedExecutorDestructionWithPendingCancellation ();
	TestIdleWaitRevocationAndRestart ();
	TestIdleTimerDoesNotRetainOwnerOrDestination ();
	TestIdleDeadlineSaturation ();
	TestFreshActivityRearmsIdleAuthority ();
	TestExclusiveIdlePhases ();
	TestRevokedIdentityRenewal ();
	TestRegisteredIdentityRenewal ();
	TestSharedDestinationRestoresDemand ();
	TestManagedIdleHandover ();
	TestDestinationIdleStateAcrossThreads ();
	return 0;
}

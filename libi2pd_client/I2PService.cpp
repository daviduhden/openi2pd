/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PService.
 *
 * Provides shared service lifecycle behavior: destination reference
 * counting, handler registration, readiness callbacks, connect timeouts
 * and close-idle resume logic. Resuming can regenerate the destination
 * identity and re-register it in the client context.
 *
 */

#include "Destination.h"
#include "Identity.h"
#include "ClientContext.h"
#include "I2PService.h"
#include "HTTPGzip.h"
#include <algorithm>
#include <chrono>
#include <future>
#include <limits>
#include <boost/asio/error.hpp>
#include <boost/system/system_error.hpp>

namespace i2p
{
namespace client
{
	static const i2p::data::SigningKeyType I2P_SERVICE_DEFAULT_KEY_TYPE
		= i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;

	I2PService::I2PService (std::shared_ptr<ClientDestination> localDestination)
		: m_LocalDestination (localDestination
				  ? localDestination
				  : i2p::client::context.CreateNewLocalDestination (false, I2P_SERVICE_DEFAULT_KEY_TYPE))
		, m_ReadyGeneration (std::make_shared<ReadyGeneration> (m_LocalDestination))
		, m_ConnectTimeout (0)
		, m_CloseIdleTime (0)
		, m_NewDestOnResume (false)
		, m_LastActivityTime (0)
	{
		m_LocalDestination->Acquire ();
	}

	I2PService::I2PService (i2p::data::SigningKeyType kt)
		: I2PService (i2p::client::context.CreateNewLocalDestination (false, kt))
	{
	}

	I2PService::~I2PService ()
	{
		{
			std::lock_guard lock (m_HandlersMutex);
			m_Running.store (false, std::memory_order_release);
			if (++m_HandlerGeneration == 0) m_HandlerGeneration = 1;
		}
		RetireIdleCheckTimer ();
		ResetReadyGeneration (false);
		ClearHandlers ();
		if (m_LocalDestination) m_LocalDestination->Release ();
	}

	bool I2PService::SetHTTPCompression (bool enabled)
	{
		auto stats = HTTPCompression ();
		if (!stats) return false;
		stats->enabled.store (enabled);
		return true;
	}

	bool I2PService::AdmitSession (const std::shared_ptr<I2PServiceHandler> & conn)
	{
		std::lock_guard lock (m_HandlersMutex);
		if (!conn || !m_Running.load (std::memory_order_acquire)
			|| (m_SessionLimit && m_Handlers.size () >= m_SessionLimit))
			return false;
		if (!m_Handlers.insert (conn).second) return false;
		conn->SetAdmissionGeneration (m_HandlerGeneration);
		return true;
	}

	bool I2PService::AddHandler (std::shared_ptr<I2PServiceHandler> conn)
	{
		std::lock_guard lock (m_HandlersMutex);
		if (!conn || !m_Running.load (std::memory_order_acquire)) return false;
		if (!m_Handlers.insert (conn).second) return false;
		conn->SetAdmissionGeneration (m_HandlerGeneration);
		return true;
	}

	bool I2PService::AddHandler (std::shared_ptr<I2PServiceHandler> conn, uint64_t generation)
	{
		std::lock_guard lock (m_HandlersMutex);
		if (!conn || !m_Running.load (std::memory_order_acquire) || !generation || generation != m_HandlerGeneration)
			return false;
		if (!m_Handlers.insert (conn).second) return false;
		conn->SetAdmissionGeneration (m_HandlerGeneration);
		return true;
	}

	uint64_t I2PService::GetHandlerGeneration () const
	{
		std::lock_guard lock (m_HandlersMutex);
		return m_HandlerGeneration;
	}

	bool I2PService::ReplaceHandler (std::shared_ptr<I2PServiceHandler> prior, std::shared_ptr<I2PServiceHandler> next)
	{
		std::lock_guard lock (m_HandlersMutex);
		if (!prior || !next || !m_Running.load (std::memory_order_acquire) || !m_Handlers.contains (prior)
			|| prior->GetAdmissionGeneration () != m_HandlerGeneration)
			return false;
		if (!m_Handlers.insert (next).second) return false;
		m_Handlers.erase (prior);
		next->SetAdmissionGeneration (m_HandlerGeneration);
		return true;
	}

	void I2PService::Start ()
	{
		ResetReadyGeneration (true);
		{
			std::lock_guard lock (m_HandlersMutex);
			m_Running.store (true, std::memory_order_release);
		}
		if (m_CloseIdleTime || m_ReduceIdleTime)
		{
			if (m_LocalDestination && (m_IdleHandover || m_LocalDestination->GetRefCounter () == 1))
			{
				std::lock_guard idle (m_IdleMutex);
				m_ResumeToken.reset ();
				if (!m_IdleCheckTimer)
					m_IdleCheckTimer.reset (new boost::asio::steady_timer (m_LocalDestination->GetService ()));
				m_LastActivityTime = i2p::util::GetMonotonicMilliseconds ();
				ScheduleIdleCheckTimerLocked ();
			}
			else
				LogPrint (eLogWarning, "I2PService: idle policy disabled on shared destination");
		}
	}

	void I2PService::Stop ()
	{
		ResetReadyGeneration (false);
		{
			std::lock_guard lock (m_HandlersMutex);
			m_Running.store (false, std::memory_order_release);
			if (++m_HandlerGeneration == 0) m_HandlerGeneration = 1;
		}
		RetireIdleCheckTimer ();
	}

	void I2PService::ClearHandlers ()
	{
		// Clearing handlers also retires in-flight stream completions. Keep
		// an open service usable, but never reopen a stopped generation.
		ResetReadyGeneration (true, true);
		// Snapshot and detach under the lock after closing this generation.
		// A callback from an earlier run can no longer publish into the
		// cleared registry. Terminate outside the lock because termination
		// re-enters RemoveHandler through Done().
		std::vector<std::shared_ptr<I2PServiceHandler>> handlers;
		std::shared_ptr<ClientDestination> destination;
		{
			std::unique_lock<std::mutex> l (m_HandlersMutex);
			if (++m_HandlerGeneration == 0) m_HandlerGeneration = 1;
			handlers.assign (m_Handlers.begin (), m_Handlers.end ());
			m_Handlers.clear ();
			destination = m_LocalDestination;
		}
		if (handlers.empty ()) return;
		auto terminateBatch = [] (const std::vector<std::shared_ptr<I2PServiceHandler>> & batch)
		{
			for (auto & handler : batch)
				if (handler) handler->Terminate ();
		};
		if (!destination)
		{
			terminateBatch (handlers);
			return;
		}
		auto & service = destination->GetService ();
		// The owning executor serializes handler teardown with callbacks.
		// An executor-thread caller must terminate inline, and a stopped or
		// non-running owned service has no callback that can race with direct
		// teardown.
		if (service.stopped () || service.get_executor ().running_in_this_thread ()
			|| !destination->IsExecutorRunning ())
		{
			terminateBatch (handlers);
			return;
		}
		auto batch = std::make_shared<std::vector<std::shared_ptr<I2PServiceHandler>>> (std::move (handlers));
		auto done = std::make_shared<std::promise<void>> ();
		auto future = done->get_future ();
		auto finish = [done] () noexcept
		{
			try
			{
				done->set_value ();
			}
			catch (const std::future_error &)
			{
			}
		};
		try
		{
			boost::asio::post (service,
				[batch, finish] ()
				{
					try
					{
						for (auto & handler : *batch)
							if (handler) handler->Terminate ();
					}
					catch (...)
					{
						finish ();
						throw;
					}
					finish ();
				});
		}
		catch (...)
		{
			// A rejected post did not enqueue ownership of the batch.
			terminateBatch (*batch);
			return;
		}
		if (future.wait_for (std::chrono::seconds (STOP_ON_SERVICE_TIMEOUT)) != std::future_status::ready)
		{
			// An externally managed executor that never runs cannot complete
			// the posted teardown. The detached handlers remain owned by the
			// queued closure until that executor runs or is destroyed; do not
			// race direct termination from this thread.
			LogPrint (eLogError, "I2PService: Handler teardown did not run on destination service within ",
				STOP_ON_SERVICE_TIMEOUT, " seconds");
		}
	}

	void I2PService::SetConnectTimeout (uint64_t timeout)
	{
		m_ConnectTimeout = timeout;
	}

	void I2PService::SetCloseIdleTime (uint64_t idleTime)
	{
		if (idleTime > 0 && idleTime < I2P_SERVICE_MIN_CLOSE_IDLE_TIME) idleTime = I2P_SERVICE_MIN_CLOSE_IDLE_TIME;
		m_CloseIdleTime = idleTime;
	}

	void I2PService::SetReduceIdleTime (uint64_t milliseconds)
	{
		m_ReduceIdleTime = milliseconds ? std::max (milliseconds, I2P_SERVICE_MIN_CLOSE_IDLE_TIME) : 0;
	}

	i2p::tunnel::PoolDemand I2PService::GetIdleDemand () const
	{
		if (m_LocalDestination)
			if (auto pool = m_LocalDestination->GetTunnelPool ()) return pool->GetDemand ();
		return i2p::tunnel::PoolDemand::Active;
	}

	void I2PService::UpdateLastActivityTime ()
	{
		// Inline renewal can invoke a handler that releases the last
		// external service owner. Stack services have no weak owner.
		[[maybe_unused]] auto keepAlive = weak_from_this ().lock ();
		UpdateLastActivityTime (GetReadyGeneration ());
	}

	void I2PService::UpdateLastActivityTime (const std::shared_ptr<ReadyGeneration> & generation)
	{
		bool resume = false;
		{
			// Restore reduced demand before stream admission. Full
			// suspension can require a separate identity renewal.
			std::lock_guard idle (m_IdleMutex);
			if (generation && generation->accepting.load () && m_Running.load () && m_IdleCheckTimer)
			{
				m_LastActivityTime = i2p::util::GetMonotonicMilliseconds ();
				resume = m_LocalDestination->IsIdling ();
				if (!resume && (GetIdleDemand () != i2p::tunnel::PoolDemand::Active || !m_IdleWait))
				{
					if (!m_LocalDestination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Active)) return;
					ScheduleIdleCheckTimerLocked ();
				}
			}
		}
		if (resume) Resume (generation);
	}

	void I2PService::Resume (const std::shared_ptr<ReadyGeneration> & generation)
	{
		std::unique_lock idle (m_IdleMutex);
		if (!generation->accepting.load () || !m_Running.load () || !m_IdleCheckTimer
			|| !m_LocalDestination->IsIdling () || m_ResumeToken)
			return;
		// An offline grant can be renewed only by its issuer. An ordinary
		// resume preserves that identity and all of its encryption sections.
		if (!m_CloseIdleTime || !m_NewDestOnResume || m_LocalDestination->GetPrivateKeysSnapshot ()->IsOfflineSignature ())
		{
			if (m_LocalDestination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Active)) ScheduleIdleCheckTimerLocked ();
			return;
		}
		auto & service = m_LocalDestination->GetService ();
		if (service.stopped ()) return;
		std::shared_ptr<ResumeAttempt> token;
		try
		{
			const auto suspension = m_LocalDestination->GetSuspension ();
			if (!suspension) return;
			token = std::make_shared<ResumeAttempt> (ResumeAttempt { generation, suspension });
			m_ResumeToken = token;
			if (!service.get_executor ().running_in_this_thread ())
			{
				const auto owner = weak_from_this ();
				if (owner.expired ())
					m_ResumeToken.reset ();
				else
					boost::asio::post (service, [owner, token]
						{
							if (auto self = owner.lock ()) self->RenewIdleIdentity (token);
						});
				return;
			}
		}
		catch (...)
		{
			m_ResumeToken.reset ();
			LogPrint (eLogError, "I2PService: Failed to schedule idle identity renewal");
			return;
		}
		idle.unlock ();
		RenewIdleIdentity (token);
	}

	void I2PService::RenewIdleIdentity (const std::shared_ptr<ResumeAttempt> & token)
	{
		// Key generation is fallible and stream teardown may reenter the
		// service. Only registry publication needs the idle gate. Shutdown
		// revokes the token even if the same listener immediately restarts.
		std::unique_lock idle (m_IdleMutex);
		if (!token || token != m_ResumeToken) return;
		const auto generation = token->service.lock ();
		const auto destination = generation ? generation->destination.lock () : nullptr;
		auto current = [&] ()
		{
			return destination && destination == m_LocalDestination && generation->accepting.load ()
				&& m_Running.load () && m_IdleCheckTimer && destination->IsIdling () && m_CloseIdleTime
				&& m_NewDestOnResume && token == m_ResumeToken && token->suspension == destination->GetSuspension ();
		};
		try
		{
			if (current ())
			{
				idle.unlock ();
				auto replacement = destination->PrepareIdleReplacement (token->suspension);
				idle.lock ();
				bool committed = false;
				if (replacement)
				{
					// Stop and ClearHandlers revoke readiness under this gate.
					// Never keep it while a stream or lookup callback runs.
					std::lock_guard publication (m_ReadinessMutex);
					committed = generation == m_ReadyGeneration && current ()
						&& context.CommitIdleIdentity (destination, *replacement);
				}
				if (committed)
				{
					idle.unlock ();
					destination->RetireIdleSessions (*replacement);
					idle.lock ();
					if (current () && destination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Active))
						ScheduleIdleCheckTimerLocked ();
				}
			}
		}
		catch (...)
		{
			if (!idle.owns_lock ()) idle.lock ();
			LogPrint (eLogError, "I2PService: Idle identity renewal failed");
		}
		if (token == m_ResumeToken) m_ResumeToken.reset ();
	}

	void I2PService::AddReadyCallback (ReadyCallback cb)
	{
		RegisterReadyCallback (GetReadyGeneration (), std::move (cb));
	}

	std::shared_ptr<I2PService::ReadyGeneration> I2PService::GetReadyGeneration () const
	{
		std::lock_guard lock (m_ReadinessMutex);
		return m_ReadyGeneration;
	}

	void I2PService::ResetReadyGeneration (bool accepting, bool preserveClosed)
	{
		std::shared_ptr<ReadyGeneration> previous;
		{
			std::lock_guard publication (m_ReadinessMutex);
			const bool reopen = accepting && (!preserveClosed || m_ReadyGeneration);
			auto replacement = reopen ? std::make_shared<ReadyGeneration> (m_LocalDestination) : nullptr;
			previous = std::exchange (m_ReadyGeneration, std::move (replacement));
			if (previous) previous->accepting.store (false, std::memory_order_release);
		}
		if (previous)
		{
			std::lock_guard admission (previous->mutex);
			// Retire authority before cancellation. Newer Asio timer APIs
			// expose only the throwing overload; teardown must still finish
			// if the timer service reports a cancellation failure.
			try
			{
				previous->timer.cancel ();
			}
			catch (const boost::system::system_error &)
			{
			}
		}
	}

	void I2PService::InvokeReadyCallback (ReadyCallback & callback, const boost::system::error_code & ec)
	{
		try
		{
			callback (ec);
		}
		catch (...)
		{
			LogPrint (eLogError, "I2PService: Readiness callback failed");
		}
	}

	void I2PService::RegisterReadyCallback (const std::shared_ptr<ReadyGeneration> & generation, ReadyCallback cb)
	{
		assert (cb);
		boost::system::error_code rejection = boost::asio::error::operation_aborted;
		if (generation)
		{
			std::lock_guard admission (generation->mutex);
			if (generation->accepting.load (std::memory_order_acquire))
			{
				if (generation->callbacks.size () >= MAX_SERVICE_READY_CALLBACKS)
					rejection = boost::asio::error::no_buffer_space;
				else
				{
					const auto now = i2p::util::GetMonotonicSeconds ();
					const auto timeout = m_ConnectTimeout.load (std::memory_order_relaxed);
					const auto limit = (std::numeric_limits<uint64_t>::max) ();
					const auto deadline = !timeout ? NEVER_TIMES_OUT : timeout > limit - now ? limit : now + timeout;
					generation->callbacks.emplace_back (std::move (cb), deadline);
					try
					{
						if (!generation->wait) TriggerReadyCheckTimer (generation);
						return;
					}
					catch (...)
					{
						// Arming failure refuses this admission outside the lock.
						// No callback remains dependent on an unregistered wait.
						cb = std::move (generation->callbacks.back ().first);
						generation->callbacks.pop_back ();
						rejection = boost::asio::error::no_buffer_space;
					}
				}
			}
		}
		// Refusal is backpressure, not another unbounded executor item.
		InvokeReadyCallback (cb, rejection);
	}

	void I2PService::TriggerReadyCheckTimer (const std::shared_ptr<ReadyGeneration> & generation)
	{
		// The generation mutex serializes all operations on this timer.
		if (generation->checkpointForTesting) generation->checkpointForTesting (ReadyCheckpoint::WaitAllocation);
		auto wait = std::make_shared<ReadyWait> ();
		generation->timer.expires_after (std::chrono::seconds (I2P_SERVICE_READINESS_CHECK_INTERVAL));
		if (generation->checkpointForTesting) generation->checkpointForTesting (ReadyCheckpoint::WaitRegistration);
		generation->timer.async_wait ([generation, wait] (const boost::system::error_code & ec)
			{ HandleReadyCheckTimer (ec, generation, wait); });
		// Publication is nonthrowing and follows successful wait ownership.
		generation->wait = wait;
	}

	void I2PService::HandleReadyCheckTimer (const boost::system::error_code & ec,
		const std::shared_ptr<ReadyGeneration> & generation, const std::shared_ptr<ReadyWait> & wait)
	{
		decltype (generation->callbacks) selected;
		decltype (generation->callbacks) failed;
		boost::system::error_code outcome = ec;
		{
			std::lock_guard admission (generation->mutex);
			if (generation->wait != wait) return;
			generation->wait.reset ();
			if (!generation->accepting.load (std::memory_order_acquire))
				outcome = boost::asio::error::operation_aborted;
			auto destination = generation->destination.lock ();
			if (!destination)
			{
				generation->accepting.store (false, std::memory_order_release);
				outcome = boost::asio::error::operation_aborted;
			}
			try
			{
				if (outcome || destination->IsReady ())
					selected.swap (generation->callbacks);
				else
				{
					const auto now
						= generation->nowForTesting ? generation->nowForTesting () : i2p::util::GetMonotonicSeconds ();
					auto & pending = generation->callbacks;
					// Reserve before moving any callable out of live ownership.
					if (generation->checkpointForTesting)
						generation->checkpointForTesting (ReadyCheckpoint::SelectionAllocation);
					selected.reserve (pending.size ());
					for (auto it = pending.begin (); it != pending.end ();)
					{
						if (it->second != NEVER_TIMES_OUT && now >= it->second)
						{
							selected.push_back (std::move (*it));
							it = pending.erase (it);
						}
						else
							++it;
					}
					outcome = boost::asio::error::timed_out;
				}
				if (generation->accepting.load (std::memory_order_acquire) && !generation->callbacks.empty ())
					TriggerReadyCheckTimer (generation);
			}
			catch (...)
			{
				// Selection and rearming may allocate. Preserve already selected
				// notifications and retire every still-pending callback by swap.
				failed.swap (generation->callbacks);
			}
		}
		// Reentrant registration cannot mutate the detached callback list.
		for (auto & entry : selected)
		{
			const auto result = generation->accepting.load (std::memory_order_acquire)
				? outcome
				: boost::system::error_code (boost::asio::error::operation_aborted);
			InvokeReadyCallback (entry.first, result);
		}
		for (auto & entry : failed)
		{
			const auto result = generation->accepting.load (std::memory_order_acquire)
				? boost::system::error_code (boost::asio::error::no_buffer_space)
				: boost::system::error_code (boost::asio::error::operation_aborted);
			InvokeReadyCallback (entry.first, result);
		}
	}

	StreamRequestComplete I2PService::GuardStreamCompletion (const std::shared_ptr<ReadyGeneration> & generation,
		const ClientDestination::SessionRun & run, StreamRequestComplete complete)
	{
		std::weak_ptr<ReadyGeneration> authority = generation;
		return [authority, run, complete = std::move (complete)] (std::shared_ptr<i2p::stream::Stream> stream)
		{
			auto current = authority.lock ();
			auto dest = current ? current->destination.lock () : nullptr;
			if (!dest || !dest->IsCurrentSession (run) || !current->accepting.load (std::memory_order_acquire))
			{
				if (stream) stream->AsyncClose ();
				stream = nullptr;
			}
			complete (std::move (stream));
		};
	}

	void I2PService::ScheduleIdleCheckTimer ()
	{
		std::lock_guard idle (m_IdleMutex);
		ScheduleIdleCheckTimerLocked ();
	}

	uint64_t I2PService::NextIdleThresholdLocked () const
	{
		const auto close = m_CloseIdleTime.load ();
		const auto reduce = m_ReduceIdleTime.load ();
		const auto demand = GetIdleDemand ();
		if (demand == i2p::tunnel::PoolDemand::Suspended) return 0;
		if (demand == i2p::tunnel::PoolDemand::Active && reduce && (!close || reduce < close)) return reduce;
		return close;
	}

	void I2PService::ScheduleIdleCheckTimerLocked ()
	{
		if (!m_Running.load () || !m_IdleCheckTimer) return;
		const auto threshold = NextIdleThresholdLocked ();
		if (!threshold) return;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		const auto last = m_LastActivityTime.load ();
		const auto elapsed = now > last ? now - last : 0;
		const auto remaining = threshold > elapsed ? threshold - elapsed : 1;
		// IdleDeadline polls at half the supplied interval. Bound
		// that poll to the remaining time without doubling large
		// values or delaying a nearby suspension after reduction.
		const auto idleTime = remaining < threshold / 2 ? remaining * 2 : threshold;
		auto wait = std::make_shared<IdleWait> ();
		m_IdleWait.reset ();
		m_IdleCheckTimer->expires_at (IdleDeadline (boost::asio::steady_timer::clock_type::now (), idleTime));
		std::weak_ptr<I2PService> owner = weak_from_this ();
		m_IdleCheckTimer->async_wait (
			[owner, wait] (const boost::system::error_code & ec)
			{
				if (auto service = owner.lock ()) service->HandleIdleCheckTimer (ec, wait);
			});
		m_IdleWait = std::move (wait);
	}

	boost::asio::steady_timer::time_point I2PService::IdleDeadline (
		boost::asio::steady_timer::time_point now, uint64_t idleTime)
	{
		using Timer = boost::asio::steady_timer;
		// Bound milliseconds before converting to native clock ticks,
		// then bound addition separately. Large configuration values
		// must never wrap into an already-expired timer.
		constexpr auto maxMilliseconds
			= std::chrono::duration_cast<std::chrono::milliseconds> (Timer::duration::max ()).count ();
		const auto milliseconds = std::min (idleTime / 2, static_cast<uint64_t> (maxMilliseconds));
		const auto delay = std::chrono::duration_cast<Timer::duration> (std::chrono::milliseconds (milliseconds));
		const auto latest = Timer::time_point::max () - delay;
		return now > latest ? Timer::time_point::max () : now + delay;
	}

	void I2PService::RetireIdleCheckTimer ()
	{
		std::unique_ptr<boost::asio::steady_timer> retired;
		{
			std::lock_guard idle (m_IdleMutex);
			m_ResumeToken.reset ();
			m_IdleWait.reset ();
			retired = std::move (m_IdleCheckTimer);
			if (retired)
			{
				m_LocalDestination->SetExclusiveDemand (i2p::tunnel::PoolDemand::Active);
				try
				{
					retired->cancel ();
				}
				catch (const boost::system::system_error &)
				{
				}
			}
		}
	}

	void I2PService::HandleIdleCheckTimer (const boost::system::error_code & ec, const std::shared_ptr<IdleWait> & wait)
	{
		std::lock_guard idle (m_IdleMutex);
		if (ec || !m_Running.load () || !wait || m_IdleWait != wait) return;
		m_IdleWait.reset ();
		const auto ts = i2p::util::GetMonotonicMilliseconds ();
		const auto last = m_LastActivityTime.load ();
		ApplyIdleLocked (ts > last ? ts - last : 0);
	}

	void I2PService::ApplyIdleLocked (uint64_t elapsed)
	{
		using Demand = i2p::tunnel::PoolDemand;
		const auto close = m_CloseIdleTime.load ();
		const auto reduce = m_ReduceIdleTime.load ();
		if (close && elapsed >= close)
		{
			if (m_LocalDestination->SetExclusiveDemand (Demand::Suspended, true)) return;
		}
		else if (!reduce || elapsed < reduce || m_LocalDestination->SetExclusiveDemand (Demand::Reduced))
		{
			ScheduleIdleCheckTimerLocked ();
			return;
		}
		// During listener replacement the old service still owns
		// the destination. Start a fresh interval on contention.
		if (!m_IdleHandover) return;
		m_LastActivityTime = i2p::util::GetMonotonicMilliseconds ();
		ScheduleIdleCheckTimerLocked ();
	}

	void I2PService::CreateStream (StreamRequestComplete streamRequestComplete, std::string_view dest, uint16_t port)
	{
		assert (streamRequestComplete);
		auto address = i2p::client::context.GetAddressBook ().GetAddress (dest);
		if (address)
			CreateStream (streamRequestComplete, address, port);
		else
		{
			LogPrint (eLogWarning, "I2PService: Remote destination not found");
			streamRequestComplete (nullptr);
		}
	}

	void I2PService::CreateStream (
		StreamRequestComplete complete, std::shared_ptr<const Address> address, uint16_t port)
	{
		assert (complete);
		auto generation = GetReadyGeneration ();
		if (!generation || !generation->accepting.load (std::memory_order_acquire))
		{
			complete (nullptr);
			return;
		}
		auto localDestination = generation->destination.lock ();
		if (!address || !address->IsValid () || !localDestination)
		{
			complete (nullptr);
			return;
		}
		// If stream teardown is needed it must finish on the destination
		// executor before the request can observe a replacement identity.
		auto & service = localDestination->GetService ();
		if (localDestination->IsIdling () && m_NewDestOnResume && !service.get_executor ().running_in_this_thread ())
		{
			if (generation->pendingResume.fetch_add (1) < MAX_SERVICE_READY_CALLBACKS && !service.stopped ())
			{
				try
				{
					std::weak_ptr<ReadyGeneration> authority = generation;
					auto suspension = localDestination->GetSuspension ();
					boost::asio::post (service,
						[owner = weak_from_this (), authority, suspension, complete, address, port] () mutable
						{
							auto current = authority.lock ();
							if (current) --current->pendingResume;
							auto dest = current ? current->destination.lock () : nullptr;
							if (auto self = owner.lock (); self && current && current->accepting.load () && suspension
								&& dest && dest == self->m_LocalDestination && suspension == dest->GetSuspension ())
								self->OpenStream (current, std::move (complete), std::move (address), port);
							else
								complete (nullptr);
						});
					return;
				}
				catch (...)
				{
					LogPrint (eLogWarning, "I2PService: Failed to queue stream resumption");
				}
			}
			--generation->pendingResume;
			complete (nullptr);
			return;
		}
		OpenStream (generation, std::move (complete), std::move (address), port);
	}

	void I2PService::OpenStream (const std::shared_ptr<ReadyGeneration> & generation,
		StreamRequestComplete complete, std::shared_ptr<const Address> address, uint16_t port)
	{
		[[maybe_unused]] auto keepAlive = weak_from_this ().lock ();
		auto localDestination = generation->destination.lock ();
		if (!localDestination || !generation->accepting.load ())
		{
			complete (nullptr);
			return;
		}
		UpdateLastActivityTime (generation);
		// The stream belongs to the identity selected by the resume. Both
		// readiness and a later lookup must still refer to that exact run.
		const auto run = generation->Session ();
		if (!localDestination->IsCurrentSession (run) || localDestination->GetService ().stopped ()
			|| !generation->accepting.load (std::memory_order_acquire))
		{
			complete (nullptr);
			return;
		}
		complete = GuardStreamCompletion (generation, run, std::move (complete));
		if (m_ConnectTimeout.load (std::memory_order_relaxed) && !localDestination->IsReady ())
		{
			// Readiness and the eventual stream result borrow the same
			// generation. A restart cannot revive an earlier request.
			std::weak_ptr<ReadyGeneration> authority = generation;
			std::weak_ptr<ClientDestination> destination = localDestination;
			RegisterReadyCallback (generation,
				[authority, destination, run, complete = std::move (complete), address, port] (
					const boost::system::error_code & ec)
				{
					auto current = authority.lock ();
					auto dest = destination.lock ();
					if (ec || !current || !dest || !dest->IsCurrentSession (run)
						|| !current->accepting.load (std::memory_order_acquire))
					{
						complete (nullptr);
					}
					else
					{
						if (address->IsIdentHash ())
							dest->CreateStream (complete, address->identHash, port);
						else
							dest->CreateStream (complete, address->blindedPublicKey, port);
					}
				});
		}
		else
		{
			if (address->IsIdentHash ())
				localDestination->CreateStream (complete, address->identHash, port);
			else
				localDestination->CreateStream (complete, address->blindedPublicKey, port);
		}
	}
}
}

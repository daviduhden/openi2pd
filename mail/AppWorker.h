/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: one cancellable job per modal mail operation.
 */

#pragma once

#include "MailCommon.h"
#include <atomic>
#include <memory>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>

namespace i2p::mail::workspace
{
/// Single UI owner. The callable owns all input, receives a stop
/// token and returns an owning value. No queues, callbacks or
/// detached operations. An unwind requests stop and joins.
template <class Result> class Worker final
{
	struct State
	{
		std::optional<Result> result;
		Failure failure;
		std::atomic_bool done { false };
	};

	std::shared_ptr<State> m_State = std::make_shared<State> ();
	std::jthread m_Thread;

public:
	template <class Operation>
	explicit Worker (Operation operation, Reason unexpected = Reason::Protocol)
		: m_Thread ([state = m_State, job = std::move (operation), unexpected] (std::stop_token stop) mutable
		{
			try
			{
				Require (!stop.stop_requested ());
				state->result.emplace (job (stop));
			}
			catch (const Failure & failure)
			{
				state->failure = failure;
			}
			catch (...)
			{
				// No provider diagnostics cross the UI boundary.
				state->failure = { unexpected };
			}
			state->done.store (true, std::memory_order_release);
		})
	{
	}

	bool Ready () const noexcept { return m_State->done.load (std::memory_order_acquire); }
	void Cancel () noexcept { m_Thread.request_stop (); }

	/// Consume once. A stop request never changes server acceptance
	/// into a retryable failure or hides an unknown delivery outcome.
	Result Take ()
	{
		Require (m_Thread.joinable ());
		m_Thread.join ();
		if (!m_State->result) throw m_State->failure;
		return std::move (*m_State->result);
	}
};
}

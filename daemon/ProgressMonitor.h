/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Generation-local liveness probes for router executors.
 */
#ifndef OPENI2PD_PROGRESS_MONITOR_H
#define OPENI2PD_PROGRESS_MONITOR_H

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace i2p::util
{
	/// One observer owns each slot. A posted completion retains only
	/// its own receipt. A retired receipt cannot clear a successor.
	class ProgressProbe
	{
	public:
		using Clock = std::chrono::steady_clock;
		enum class State { Waiting, Late, Stalled, Unavailable };

		/// Submit at most one probe until acknowledged. A long pause
		/// of the observer restarts the grace interval without posting.
		template <typename Submit> State Observe (Clock::time_point now, Submit submit)
		{
			if (m_Last && now - *m_Last > std::chrono::seconds (6)) m_Start = now;
			m_Last = now;
			if (m_Pending && !m_Pending->load (std::memory_order_acquire))
			{
				const auto age = now - m_Start;
				if (age >= std::chrono::seconds (30)) return State::Stalled;
				return age >= std::chrono::seconds (10) ? State::Late : State::Waiting;
			}
			try
			{
				auto receipt = std::make_shared<std::atomic<bool>> (false);
				submit ([receipt] { receipt->store (true, std::memory_order_release); });
				m_Pending = std::move (receipt);
				m_Start = now;
				return State::Waiting;
			}
			catch (...)
			{
				return State::Unavailable;
			}
		}

	private:
		std::shared_ptr<std::atomic<bool>> m_Pending;
		std::optional<Clock::time_point> m_Last;
		Clock::time_point m_Start {};
	};

	/// One word per observation. Each byte covers transport, SAM,
	/// I2CP, netDb, tunnel, transit build and logging in that order.
	inline std::atomic<unsigned> progressFlags { 0 };
	/// Advance only after a complete observer cycle.
	inline std::atomic<std::uint64_t> progressSequence { 0 };
}
#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 */
#ifndef OPENI2PD_PROGRESS_WATCH_H
#define OPENI2PD_PROGRESS_WATCH_H

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace i2p::tui
{
	/// External single-reader observer. A delayed poll cannot
	/// establish a producer stall during suspension.
	class ProgressWatch
	{
	public:
		using Clock = std::chrono::steady_clock;

		/// A missing receipt does not establish a daemon failure.
		std::string_view Observe (Clock::time_point now, uint64_t sequence, bool stalled)
		{
			using namespace std::chrono_literals;
			const bool gap = m_Last && (now < *m_Last || now - *m_Last > 6s);
			m_Last = now;
			if (!sequence || gap || !m_Sequence || sequence < m_Sequence)
			{
				m_Sequence = sequence;
				m_Changed = now;
				if (gap) return "observer-gap";
				return sequence ? "sampling" : "unavailable";
			}
			if (sequence != m_Sequence)
			{
				m_Sequence = sequence;
				m_Changed = now;
			}
			if (now - m_Changed >= 30s) return "sampler-stalled";
			if (now - m_Changed >= 10s) return "sampler-late";
			return stalled ? "service-stalled" : "progress";
		}

	private:
		uint64_t m_Sequence = 0;
		Clock::time_point m_Changed {};
		std::optional<Clock::time_point> m_Last;
	};
}
#endif

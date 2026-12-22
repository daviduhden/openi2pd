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
	/// External single-reader observer of router progress. A delayed
	/// poll cannot establish a producer stall during suspension.
	///
	/// Observations are a monotonic sequence number plus the last
	/// reported stall flag; a missing receipt never proves daemon
	/// failure. One caller must own the object.
	class ProgressWatch
	{
	public:
		using Clock = std::chrono::steady_clock;

		/// Classify one poll observation.
		///
		/// Returns `unavailable` when no receipt arrived, `observer-gap`
		/// when time moves backward or the poll gap exceeds 6 s,
		/// `sampling` on the first sequence or a lower restart,
		/// `sampler-stalled`/`sampler-late` when the sequence has not
		/// advanced for 30 s/10 s, `service-stalled` when the last
		/// receipt reported a stall, and `progress` otherwise.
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

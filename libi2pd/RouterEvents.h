/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * In-memory router lifecycle and reachability history.
 */
#ifndef OPENI2PD_ROUTER_EVENTS_H
#define OPENI2PD_ROUTER_EVENTS_H
#include <array>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <string>

namespace i2p::util
{
	/// Bounded in-memory ring of router lifecycle and reachability
	/// events. It survives component restarts but not the process;
	/// every Record allocates nothing.
	class RouterEvents
	{
	public:
		/// Start increments the run generation. IPv4/IPv6/Online carry
		/// the prior and resulting status; Start/Stop use 0/1.
		enum class Kind { Start, Stop, IPv4, IPv6, Online };
		/// `sequence` starts at 1; `observed` is wall-clock seconds.
		struct Event
		{
			uint64_t sequence, generation;
			std::time_t observed;
			Kind kind;
			unsigned before, after;
		};
		/// Copy of the live ring and its next sequence cursor. At most
		/// the newest 32 events are retained after wrap-around.
		struct Snapshot
		{
			std::array<Event, 32> rows {};
			uint64_t cursor = 0, generation = 0;
			/// Encode retained events in admission order, comma-joined
			/// decimal fields: sequence, generation, observed, KIND,
			/// before, after, oldest first. KIND is START, STOP, IPv4,
			/// IPv6 or ONLINE. There is no quoting or escaping. The
			/// order follows admission, even across clock adjustments.
			std::string Encode () const
			{
				static constexpr std::array names { "START", "STOP", "IPv4", "IPv6", "ONLINE" };
				std::string result;
				for (auto i = cursor > rows.size () ? cursor - rows.size () : 0; i < cursor; ++i)
				{
					const auto & e = rows[i % rows.size ()];
					if (!result.empty ()) result += ',';
					result += std::to_string (e.sequence) + "/" + std::to_string (e.generation)
						+ "/" + std::to_string (e.observed) + "/" + names[static_cast<size_t> (e.kind)]
						+ "/" + std::to_string (e.before) + "/" + std::to_string (e.after);
				}
				return result;
			}
		};
		/// No string arguments or allocation at the recording boundary.
		/// Thread-safe; the ring replaces its oldest entry when full.
		void Record (Kind kind, unsigned before, unsigned after)
		{
			std::lock_guard lock (m_Mutex);
			if (kind == Kind::Start) ++m_Data.generation;
			const auto index = m_Data.cursor % m_Data.rows.size ();
			m_Data.rows[index] = { ++m_Data.cursor, m_Data.generation, std::time (nullptr), kind, before, after };
		}
		/// Copy the ring under the mutex; callers keep no view.
		Snapshot Read () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Data;
		}
	private:
		mutable std::mutex m_Mutex;
		Snapshot m_Data;
	};
	/// Process lifetime. The router owns the sole ring.
	RouterEvents & Events ();
}
#endif

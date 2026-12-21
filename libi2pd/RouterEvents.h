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
	class RouterEvents
	{
	public:
		enum class Kind { Start, Stop, IPv4, IPv6, Online };
		struct Event
		{
			uint64_t sequence, generation;
			std::time_t observed;
			Kind kind;
			unsigned before, after;
		};
		struct Snapshot
		{
			std::array<Event, 32> rows {};
			uint64_t cursor = 0, generation = 0;
			/// Wire order follows admission, even across clock adjustments.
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
		void Record (Kind kind, unsigned before, unsigned after)
		{
			std::lock_guard lock (m_Mutex);
			if (kind == Kind::Start) ++m_Data.generation;
			const auto index = m_Data.cursor % m_Data.rows.size ();
			m_Data.rows[index] = { ++m_Data.cursor, m_Data.generation, std::time (nullptr), kind, before, after };
		}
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

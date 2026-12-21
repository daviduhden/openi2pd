/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Ephemeral group frequencies for aggregate diagnostics.
 */
#ifndef OPENI2PD_DIVERSITY_SAMPLE_H
#define OPENI2PD_DIVERSITY_SAMPLE_H
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
namespace i2p::util
{
	/// Caller serializes access. Retain deciles only, never group
	/// keys or counts for individual routers. A window needs three
	/// valid observations per category, at least 30 seconds apart.
	class DiversityWindows
	{
	public:
		using Clock = std::chrono::steady_clock;
		using Shares = std::array<unsigned, 4>;
		struct Snapshot
		{
			Shares current {};
			std::array<unsigned, 6> trend {};
		};

		/// Reserve one sampling slot, invalidating old generations
		/// and the current value if the sampling pass times out.
		bool Begin (uint64_t generation, Clock::time_point now)
		{
			if (!m_Start || generation != m_Generation || now < *m_Start)
			{
				m_Start = now;
				m_Generation = generation;
				m_Previous = m_Window = {};
				m_Next = now;
			}
			constexpr auto period = std::chrono::minutes (5);
			const auto elapsed = (now - *m_Start) / period;
			if (elapsed > 0)
			{
				m_Previous = elapsed == 1 ? m_Window : Window {};
				m_Window = {};
				*m_Start += elapsed * period;
			}
			if (now < m_Next) return false;
			m_Next = now + std::chrono::seconds (30);
			m_Shares = {};
			return true;
		}

		/// Call once per successful Begin, after a complete pass.
		void Observe (Shares shares)
		{
			m_Shares = shares;
			for (size_t i = 0; i < m_Window.size (); ++i)
				if (shares[i] && shares[i] <= 10 && m_Window[i].count < 10)
				{
					m_Window[i].sum += shares[i];
					++m_Window[i].count;
				}
		}

		/// Previous then current family, IPv4 and IPv6 mean deciles.
		Snapshot Read () const
		{
			Snapshot result;
			result.current = m_Shares;
			for (size_t i = 0; i < m_Window.size (); ++i)
			{
				result.trend[i] = m_Previous[i].Mean ();
				result.trend[i + m_Window.size ()] = m_Window[i].Mean ();
			}
			return result;
		}

	private:
		struct Bin
		{
			unsigned sum = 0, count = 0;
			unsigned Mean () const { return count < 3 ? 0 : (sum + count / 2) / count; }
		};
		using Window = std::array<Bin, 3>;
		Window m_Previous {}, m_Window {};
		Shares m_Shares {};
		std::optional<Clock::time_point> m_Start;
		Clock::time_point m_Next {};
		uint64_t m_Generation = 0;
	};

	/// Never expose a group key. Zero means insufficient observations.
	template <typename Key> class DiversitySample
	{
		std::map<Key, size_t> groups;
		size_t observations = 0, peak = 0;
	public:
		void Observe (const Key & key)
		{
			if (observations == 1024) return;
			peak = std::max (peak, ++groups[key]);
			++observations;
		}
		/// Largest share rounded up to deciles (1..10).
		unsigned Decile () const
		{
			return observations < 20 ? 0 : static_cast<unsigned> ((10 * peak + observations - 1) / observations);
		}
	};
}
#endif

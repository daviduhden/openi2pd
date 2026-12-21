/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Fixed aggregate rate windows shared by local control clients.
 */
#ifndef I2PD_TRAFFIC_HISTORY_H
#define I2PD_TRAFFIC_HISTORY_H

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace i2p::transport
{
	/// One producer samples cumulative bytes. Readers take bounded
	/// snapshots and never run presentation code under the mutex.
	class TrafficHistory
	{
	public:
		using Clock = std::chrono::steady_clock;
		using Totals = std::array<uint64_t, 3>;
		using Rates = std::array<double, 3>;
		static constexpr std::array<std::string_view, 3> Names { "bw.recvRate", "bw.sendRate", "bw.transitRate" };
		static constexpr std::array<std::string_view, 3> DelayNames {
			"tunnel.testSuccessTime", "netDb.queueAge", "tunnel.queueAge" };
		static constexpr std::array<int, 3> Periods { 60000, 300000, 3600000 };
		struct Page
		{
			using Delays = std::array<std::optional<double>, 3>;
			std::array<Delays, 16> delays {};
			/// Tunnel test RTT and oldest netDb and tunnel queue ages
			/// in milliseconds. Preserve missing observations.
			std::string EncodeDelay (size_t column) const
			{
				std::string result;
				for (const auto & point : delays)
				{
					if (!result.empty ()) result += ',';
					const auto & value = point.at (column);
					result += value ? std::to_string (static_cast<uint64_t> (*value)) : "-";
				}
				return result;
			}
			uint64_t generation = 0;
			std::array<std::optional<Rates>, 16> values {};
			/// Oldest first. A dash denotes an incomplete window.
			std::string Encode (size_t column) const
			{
				std::string result;
				for (const auto & item : values)
				{
					if (!result.empty ()) result += ',';
					if (!item) result += '-';
					else result += std::to_string (static_cast<uint64_t> ((*item).at (column)));
				}
				return result;
			}
		};

		/// Reset the baseline on every transport restart.
		void Reset ()
		{
			std::lock_guard lock (m_Mutex);
			m_Last.reset ();
			m_Windows = {};
			++m_Generation;
		}

		/// Aggregate a successful round trip without any path data.
		void ObserveTunnel (uint64_t micros)
		{
			std::lock_guard lock (m_Mutex);
			if (m_Last) for (auto & w : m_Windows) w.Observe (0, micros / 1000);
		}

		/// A stalled producer or counter rollback breaks every open
		/// interval. Never interpolate a delta over a missing sample.
		void Sample (Totals totals, Clock::time_point now = Clock::now (),
			std::optional<uint64_t> netDbAge = {}, std::optional<uint64_t> tunnelAge = {})
		{
			std::lock_guard lock (m_Mutex);
			bool gap = m_Last && (now <= *m_Last || now - *m_Last > std::chrono::seconds (5));
			for (size_t i = 0; i < totals.size (); ++i) gap |= totals[i] < m_Previous[i];
			for (size_t i = 0; i < Periods.size (); ++i)
			{
				auto & w = m_Windows[i];
				if (m_Last && !gap)
				{
					if (netDbAge) w.Observe (1, *netDbAge);
					if (tunnelAge) w.Observe (2, *tunnelAge);
				}
				const auto elapsed = now - w.start;
				if (m_Last && !gap && elapsed < std::chrono::milliseconds (Periods[i])) continue;
				if (m_Last)
				{
					std::optional<Rates> value;
					if (!gap)
					{
						const double seconds = std::chrono::duration<double> (elapsed).count ();
						auto & rates = value.emplace ();
						for (size_t j = 0; j < rates.size (); ++j)
							rates[j] = static_cast<double> (totals[j] - w.base[j]) / seconds;
					}
					std::rotate (w.page.values.begin (), w.page.values.begin () + 1, w.page.values.end ());
					w.page.values.back () = value;
					auto & points = w.page.delays;
					std::rotate (points.begin (), points.begin () + 1, points.end ());
					points.back () = {};
					if (!gap)
						for (size_t j = 0; j < w.count.size (); ++j)
							if (w.count[j])
								points.back ()[j] = static_cast<double> (w.sum[j]) / static_cast<double> (w.count[j]);
					w.sum = {};
					w.count = {};
					++m_Generation;
				}
				w.base = totals;
				w.start = now;
			}
			m_Last = now;
			m_Previous = totals;
		}

		/// Fixed pages keep all three series at one revision.
		std::array<Page, 3> Snapshot () const
		{
			std::lock_guard lock (m_Mutex);
			std::array<Page, 3> result {};
			for (size_t i = 0; i < result.size (); ++i)
			{
				result[i] = m_Windows[i].page;
				result[i].generation = m_Generation;
			}
			return result;
		}

	private:
		struct Window
		{
			std::array<uint64_t, 3> sum {}, count {};
			void Observe (size_t index, uint64_t millis)
			{
				if (count[index] >= 1000000) return;
				sum[index] += std::min<uint64_t> (millis, 86400000);
				++count[index];
			}
			Page page;
			Clock::time_point start {};
			Totals base {};
		};
		mutable std::mutex m_Mutex;
		uint64_t m_Generation = 0;
		std::optional<Clock::time_point> m_Last;
		Totals m_Previous {};
		std::array<Window, 3> m_Windows {};
	};
}
#endif

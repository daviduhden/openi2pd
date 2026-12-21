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

		using ArchivePages = std::array<Page, 2>;

		/// Two UTC-aligned rings of completed aggregate rates.
		/// Only scalar byte rates and a six-hour bucket number
		/// survive restart. No partial interval is resumed.
		class Archive
		{
			static constexpr uint32_t Missing = UINT32_MAX;
			static constexpr uint32_t Period = 21600;
			using Point = std::array<uint32_t, 3>;
			using Ring = std::array<std::optional<Point>, 16>;
			std::array<Ring, 2> m_Rings {};
			std::array<std::optional<Clock::time_point>, 2> m_Start {};
			std::array<Totals, 2> m_Base {};
			uint32_t m_Bucket = 0;
			int64_t m_Wall = 0;
			std::optional<Clock::time_point> m_Last;

		public:
			static constexpr size_t Size = 8 + 2 * 16 * 3 * 4;
			using Bytes = std::array<uint8_t, Size>;

			/// Reject malformed records before installing any slot.
			bool Restore (std::string_view input)
			{
				if (input.size () != Size || !input.starts_with ("OIH1")) return false;
				size_t cursor = 4;
				auto next = [&]
				{
					uint32_t n = 0;
					for (int i = 0; i < 4; ++i)
						n = (n << 8) | static_cast<uint8_t> (input[cursor++]);
					return n;
				};
				Archive parsed;
				parsed.m_Bucket = next ();
				if (!parsed.m_Bucket) return false;
				for (auto & ring : parsed.m_Rings)
					for (auto & slot : ring)
					{
						const Point values { next (), next (), next () };
						const auto missing = std::count (values.begin (), values.end (), Missing);
						if (!missing) slot = values;
						else if (missing != 3) return false;
					}
				*this = parsed;
				return true;
			}

			/// The file has no records until one interval completes.
			std::optional<Bytes> Encode () const
			{
				Bytes bytes { 'O', 'I', 'H', '1' };
				size_t cursor = 4;
				auto append = [&] (uint32_t value)
				{
					for (int i = 3; i >= 0; --i)
						bytes[cursor++] = static_cast<uint8_t> (value >> (i * 8));
				};
				append (m_Bucket);
				bool present = false;
				for (const auto & ring : m_Rings)
					for (const auto & slot : ring)
					{
						if (slot) present = true;
						for (auto n : slot.value_or (Point { Missing, Missing, Missing })) append (n);
					}
				if (!present) return {};
				return bytes;
			}

			ArchivePages Snapshot () const
			{
				ArchivePages pages {};
				for (size_t i = 0; i < m_Rings.size (); ++i)
					for (size_t j = 0; j < m_Rings[i].size (); ++j)
						if (const auto & slot = m_Rings[i][j])
						{
							auto & point = pages[i].values[j].emplace ();
							std::copy (slot->begin (), slot->end (), point.begin ());
						}
				return pages;
			}

			/// One producer. A gap breaks every open interval.
			/// A backwards wall clock also invalidates old anchors.
			void Sample (Totals totals, Clock::time_point now, int64_t wall, bool gap)
			{
				if (wall < Period || wall / Period > UINT32_MAX || wall < m_Wall)
				{
					*this = {};
					return;
				}
				const auto bucket = static_cast<uint32_t> (wall / Period);
				if (bucket < m_Bucket) *this = {};
				if (m_Last)
				{
					const auto delta = std::chrono::duration_cast<std::chrono::seconds> (now - *m_Last).count ();
					if (wall - m_Wall > delta + 2 || wall - m_Wall < delta - 2) gap = true;
				}
				for (size_t i = 0; i < m_Rings.size (); ++i)
				{
					auto & ring = m_Rings[i];
					const uint32_t scale = i == 0 ? 1 : 4;
					const auto width = Period * scale;
					const auto skipped = bucket / scale - m_Bucket / scale;
					if (gap) m_Start[i].reset ();
					if (!m_Last || skipped)
					{
						if (skipped >= ring.size ()) ring = {};
						else if (skipped)
						{
							std::rotate (ring.begin (), ring.begin () + skipped, ring.end ());
							std::fill (ring.end () - skipped, ring.end (), std::nullopt);
						}
						if (skipped == 1 && m_Start[i])
						{
							const auto elapsed = std::chrono::duration<double> (now - *m_Start[i]).count ();
							if (elapsed >= width - 5 && elapsed <= width + 5)
							{
								auto & point = ring.back ().emplace ();
								for (size_t j = 0; j < point.size (); ++j)
								{
									const auto delta = static_cast<double> (totals[j] - m_Base[i][j]);
									point[j] = static_cast<uint32_t> (std::min<double> (delta / elapsed, Missing - 1));
								}
							}
						}
						m_Start[i].reset ();
						if (wall % width <= 5) m_Start[i] = now;
						m_Base[i] = totals;
					}
				}
				m_Bucket = bucket;
				m_Wall = wall;
				m_Last = now;
			}
		};

		/// Caller supplies only a previously bounded private record.
		/// Reject malformed records. Age before publishing.
		bool EnableArchive (std::string_view input, int64_t wall = WallSeconds ())
		{
			std::lock_guard lock (m_Mutex);
			Archive archive;
			if (!input.empty () && !archive.Restore (input)) return false;
			archive.Sample (m_Previous, m_Last.value_or (Clock::now ()), wall, false);
			m_Archive = archive;
			return true;
		}

		/// Return an owned copy for the local UI only.
		std::optional<ArchivePages> ArchiveSnapshot () const
		{
			std::lock_guard lock (m_Mutex);
			if (!m_Archive) return {};
			return m_Archive->Snapshot ();
		}

		/// Never perform storage I/O under the sampling mutex.
		std::optional<Archive::Bytes> ArchiveRecord () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Archive ? m_Archive->Encode () : std::nullopt;
		}

		/// Reset the baseline on every transport restart.
		void Reset ()
		{
			std::lock_guard lock (m_Mutex);
			m_Last.reset ();
			m_Archive.reset ();
			m_Previous = {};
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
			std::optional<uint64_t> netDbAge = {}, std::optional<uint64_t> tunnelAge = {},
			int64_t wall = WallSeconds ())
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
			if (m_Archive) m_Archive->Sample (totals, now, wall, gap);
			m_Last = now;
			m_Previous = totals;
		}

		/// Second-highest minute in each direction, in KiB/s.
		/// This is observed demand, never a line-speed measurement.
		std::optional<std::array<unsigned, 2>> Sustained (
			Clock::time_point now = Clock::now ()) const
		{
			std::lock_guard lock (m_Mutex);
			if (!m_Last || now < *m_Last || now - *m_Last > std::chrono::seconds (5)) return {};
			const auto & samples = m_Windows.front ().page.values;
			std::array<unsigned, 2> result {};
			for (size_t direction = 0; direction < result.size (); ++direction)
			{
				std::array<double, 8> rates {};
				for (size_t i = 0; i < rates.size (); ++i)
				{
					const auto & sample = samples[samples.size () - 1 - i];
					if (!sample) return {};
					rates[i] = (*sample)[direction] / 1024;
				}
				std::sort (rates.begin (), rates.end ());
				const auto observed = rates[rates.size () - 2];
				if (!(observed >= 1 && observed <= 1048576)) return {};
				result[direction] = static_cast<unsigned> (observed);
			}
			return result;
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
		static int64_t WallSeconds ()
		{
			return std::chrono::duration_cast<std::chrono::seconds> (
				std::chrono::system_clock::now ().time_since_epoch ()).count ();
		}
		std::optional<Archive> m_Archive;
		mutable std::mutex m_Mutex;
		uint64_t m_Generation = 0;
		std::optional<Clock::time_point> m_Last;
		Totals m_Previous {};
		std::array<Window, 3> m_Windows {};
	};
}
#endif

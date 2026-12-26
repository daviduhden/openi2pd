/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsPeerPipeline.
 *
 * Header-only AIMD outbound-request pipeline controller for one peer
 * connection. It ports the Java 2.14.1 I2PSnark PeerState
 * currentMaxPipeline thresholds while keeping the native 8..24 BEP10
 * request negotiation ceiling. The controller performs no I/O,
 * allocation, locking, sleeping or clock reads; the service thread
 * supplies monotonic time and the current download rate.
 */

#ifndef TORRENTS_PEER_PIPELINE_H__
#define TORRENTS_PEER_PIPELINE_H__

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace i2p
{
namespace torrents
{
	/// Service-thread request pipeline state for one PeerConnection.
	///
	/// The target starts at zero. A request opportunity applies the Java
	/// PeerState.addRequest rules: below 70 percent of the configured
	/// download limit the target increments by one up to the negotiated
	/// maximum; above 90 percent it becomes one; above 130 percent it
	/// resets to zero; between 70 and 90 percent it only rises to at most
	/// two. A throttled call decrements the target by one with a floor of
	/// zero, matching the Java shouldRequest shortage path without
	/// randomness.
	///
	/// A zero download limit means the native layered budgets are
	/// unlimited. That mode slow-starts from zero to the negotiated
	/// maximum without rate thresholds (it has no target to exceed).
	/// Downgrades, expiry, explicit cancellation and Fast rejects use the
	/// same floor of zero. Java compares the torrent-wide rate against a
	/// global limit; native uses the per-peer decayed rate against the
	/// tightest configured session/torrent/peer rate while the layered
	/// token buckets separately pace aggregate bytes.
	///
	/// The Java minimum pipeline floor is zero (a peer can be paused
	/// temporarily under extreme over-limit or throttle pressure); the
	/// next eligible opportunity bootstraps it back to one. This class
	/// never allocates and its arithmetic is overflow-safe.
	class PeerRequestPipeline final
	{
	public:
		/// Hard protocol ceiling matching MAX_NUM_REQUESTS.
		static constexpr size_t AbsoluteMaximum = 24;

		explicit PeerRequestPipeline (size_t maximum = 0) noexcept
		{
			SetMaximum (maximum);
		}

		/// Set the negotiated maximum. Values above AbsoluteMaximum are
		/// clamped. A changed maximum resets the AIMD target to zero so
		/// the connection slow-starts under the new ceiling.
		void SetMaximum (size_t maximum) noexcept
		{
			const size_t clamped = std::min (maximum, AbsoluteMaximum);
			if (clamped != m_Maximum)
			{
				m_Maximum = clamped;
				m_Target = 0;
			}
			if (m_Target > m_Maximum) m_Target = m_Maximum;
		}

		size_t Maximum () const noexcept { return m_Maximum; }
		size_t Target () const noexcept { return m_Target; }

		/// Reset AIMD state for a new/reconnected connection or teardown.
		/// Clears the monotonic observation baseline as well as the target;
		/// the negotiated maximum remains unchanged.
		void Reset () noexcept
		{
			m_Target = 0;
			m_HasObservationTime = false;
			m_LastObservationTime = 0;
		}

		/// Reset the target after a remote choke while preserving the
		/// negotiated maximum and the monotonic observation baseline.
		void ResetTarget () noexcept { m_Target = 0; }

		/// One Java PeerState.addRequest pipeline adjustment.
		///
		/// @param nowMilliseconds Monotonic observation time. An earlier
		///        value than the last accepted observation is ignored so
		///        a clock regression cannot wrap thresholds or reset the
		///        pipeline unexpectedly.
		/// @param downloadRate Observed download rate in bytes/second.
		/// @param downloadLimitBytesPerSecond Effective download limit in
		///        bytes/second; zero selects the native unlimited
		///        slow-start mode.
		/// @param throttled True when the rate/budget layer denied this
		///        opportunity; decrements the target by one to floor zero.
		/// @return The resulting pipeline target in 0..Maximum().
		size_t OnRequestOpportunity (uint64_t nowMilliseconds, uint64_t downloadRate,
			uint64_t downloadLimitBytesPerSecond, bool throttled) noexcept
		{
			if (!AcceptTime (nowMilliseconds)) return m_Target;
			if (throttled)
			{
				Backoff ();
				return m_Target;
			}
			if (!m_Maximum)
			{
				m_Target = 0;
				return m_Target;
			}
			if (!downloadLimitBytesPerSecond)
			{
				if (m_Target < m_Maximum) ++m_Target;
				return m_Target;
			}
			const uint64_t low = ScaleDiv10 (downloadLimitBytesPerSecond, 7);
			const uint64_t high = ScaleDiv10 (downloadLimitBytesPerSecond, 9);
			const uint64_t over = ScaleDiv10 (downloadLimitBytesPerSecond, 13);
			if (downloadRate < low)
			{
				if (m_Target < m_Maximum) ++m_Target;
			}
			else if (downloadRate > over)
			{
				m_Target = 0;
			}
			else if (downloadRate > high)
			{
				m_Target = std::min<size_t> (1, m_Maximum);
			}
			else if (m_Target < 2)
			{
				if (m_Target < m_Maximum) ++m_Target;
			}
			if (m_Target > m_Maximum) m_Target = m_Maximum;
			return m_Target;
		}

		/// Deterministic AIMD decrease for throttling, request expiry,
		/// cancellation or Fast rejection. The floor is zero.
		size_t Backoff () noexcept
		{
			if (m_Target) --m_Target;
			return m_Target;
		}

	private:
		bool AcceptTime (uint64_t nowMilliseconds) noexcept
		{
			if (m_HasObservationTime && nowMilliseconds < m_LastObservationTime)
				return false;
			m_LastObservationTime = nowMilliseconds;
			m_HasObservationTime = true;
			return true;
		}

		// Saturating whole/remainder split for floor(value * factor / 10).
		static constexpr uint64_t ScaleDiv10 (uint64_t value, uint64_t factor) noexcept
		{
			if (!factor) return 0;
			const uint64_t wholePart = value / 10;
			if (wholePart > std::numeric_limits<uint64_t>::max () / factor)
				return std::numeric_limits<uint64_t>::max ();
			const uint64_t whole = wholePart * factor;
			const uint64_t remainder = (value % 10) * factor / 10;
			if (whole > std::numeric_limits<uint64_t>::max () - remainder)
				return std::numeric_limits<uint64_t>::max ();
			return whole + remainder;
		}

		size_t m_Maximum = 0;
		size_t m_Target = 0;
		uint64_t m_LastObservationTime = 0;
		bool m_HasObservationTime = false;
	};
}
}

#endif

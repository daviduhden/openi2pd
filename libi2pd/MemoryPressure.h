/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: router memory pressure and emergency shutdown signal.
 */

#ifndef I2P_MEMORY_PRESSURE_H
#define I2P_MEMORY_PRESSURE_H

#include <atomic>
#include <cstddef>
#include <new>

namespace i2p::util
{
/// One daemon monitor samples bounded queues. Owner threads
/// react at maintenance boundaries. Emergency signaling performs
/// no logging, allocation, cleanup or calls into the daemon.
class MemoryPressure
{
public:
	enum Level : unsigned
	{
		Normal,
		Elevated,
		Critical,
		Emergency
	};

	/// Reset before starting any producer for a new run.
	void Reset () noexcept
	{
		m_Quiet = 0;
		m_Hint.store (false);
		m_Level.store (Normal);
	}

	/// A platform warning applies for at least one sample.
	void Warn () noexcept { m_Hint.store (true); }

	/// Exactly one caller wins the stop request in each run.
	/// Only the daemon owner may act on it.
	bool AllocationFailed () noexcept { return m_Level.exchange (Emergency) != Emergency; }

	/// Return the current aggregate level without blocking.
	Level Current () const noexcept { return m_Level.load (); }

	/// Apply the same hysteresis to reconstructible free lists.
	/// Active objects and pending operations keep their ownership.
	size_t Retention (size_t capacity) const noexcept
	{
		const auto level = Current ();
		return level == Normal ? capacity : level == Elevated ? capacity / 4 : 0;
	}

	/// Classify a queue bounded by the local service.
	static constexpr Level Occupancy (size_t depth, size_t limit) noexcept
	{
		if (!limit) return Normal;
		if (depth >= limit - limit / 10) return Critical;
		return depth >= limit - limit / 4 ? Elevated : Normal;
	}

	/// Single observer. Escalate immediately, then require five
	/// consecutive complete lower samples per recovery step.
	void Observe (Level sample, bool complete) noexcept
	{
		if (m_Hint.exchange (false)) sample = Critical;
		auto current = Current ();
		if (current == Emergency) return;
		if (sample < current)
		{
			if (!complete) m_Quiet = 0;
			if (!complete || ++m_Quiet < 5) return;
			sample = current == Critical ? Elevated : Normal;
		}
		m_Quiet = 0;
		// A concurrent emergency must survive a stale observation.
		m_Level.compare_exchange_strong (current, sample);
	}

private:
	std::atomic<Level> m_Level { Normal };
	std::atomic<bool> m_Hint { false };
	unsigned m_Quiet = 0;
};

/// Process-wide state owned by the core across daemon restarts.
MemoryPressure & RouterMemoryPressure () noexcept;
}

#endif

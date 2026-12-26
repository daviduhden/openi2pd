/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TorrentsTrackerPolicy.
 *
 * Defines the bounded, socket-free tracker selection policy used by the
 * torrent tunnel. Flat mode keeps the native/Java 2.14.1 announce-all
 * behavior as the default. Ordered mode is an explicit opt-in BEP 12
 * extension: tiers are shuffled deterministically with a seeded Fisher-
 * Yates pass, only the active tier is eligible, and failover advances
 * monotonically after every tracker in the active tier has failed.
 * Private torrents and open-tracker audience rules are enforced by the
 * tunnel; this header owns only parsing and tier state.
 *
 */

#ifndef TORRENTS_TRACKER_POLICY_H__
#define TORRENTS_TRACKER_POLICY_H__

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace i2p
{
namespace torrents
{
	enum class TrackerPolicyMode : uint8_t
	{
		Flat = 0,
		Ordered = 1
	};

	/// Parse the exact lowercase tracker policy token. Any other value
	/// is rejected so the tunnel configuration fails closed instead of
	/// silently selecting flat or ordered behavior.
	inline std::optional<TrackerPolicyMode> ParseTrackerPolicy (std::string_view value)
	{
		if (value == "flat") return TrackerPolicyMode::Flat;
		if (value == "ordered") return TrackerPolicyMode::Ordered;
		return std::nullopt;
	}

	/// Parse the exact lowercase boolean token for opentrackers. The
	/// default is false, preserving the native privacy policy.
	inline std::optional<bool> ParseOpenTrackers (std::string_view value)
	{
		if (value == "true") return true;
		if (value == "false") return false;
		return std::nullopt;
	}

	/// Deterministic SplitMix64 source. The seed is supplied by the
	/// caller (local destination RNG in production, fixed in tests), so
	/// tier shuffling is reproducible for a given reset.
	struct TrackerShuffleRng
	{
		uint64_t state = 0;

		explicit TrackerShuffleRng (uint64_t seed) : state (seed) {}

		uint64_t Next ()
		{
			state += 0x9E3779B97F4A7C15ULL;
			uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
			return z ^ (z >> 31);
		}

		size_t Below (size_t bound)
		{
			return bound > 1 ? static_cast<size_t> (Next () % bound) : 0;
		}
	};

	/// Fisher-Yates shuffle of tracker slot IDs using the supplied
	/// deterministic RNG. No allocation beyond the existing vector.
	inline void ShuffleTrackerSlots (std::vector<size_t> & slots, TrackerShuffleRng & rng)
	{
		if (slots.size () < 2) return;
		for (size_t i = slots.size () - 1; i > 0; --i)
			std::swap (slots[i], slots[rng.Below (i + 1)]);
	}

	/// Pure ordered-tier state for one public torrent. Slot IDs are
	/// tunnel tracker-registry indexes; empty tiers are omitted. The
	/// state is service-thread-only and reset by edit/remove/stop/
	/// restart. Once a tier advances it never returns to an earlier
	/// tier in the same reset generation; earlier tier trackers remain
	/// eligible only after an explicit reset.
	class TrackerTierPolicy
	{
	public:
		enum class SlotState : uint8_t
		{
			Untried = 0,
			Healthy = 1,
			Failed = 2
		};

		struct Tier
		{
			std::vector<size_t> slots;
			std::vector<SlotState> states;
		};

		void Reset (std::vector<std::vector<size_t>> tiers, uint64_t seed)
		{
			m_Tiers.clear ();
			m_Used.clear ();
			m_ActiveTier = 0;
			TrackerShuffleRng rng (seed);
			m_Tiers.reserve (tiers.size ());
			for (auto & slots : tiers)
			{
				if (slots.empty ()) continue;
				ShuffleTrackerSlots (slots, rng);
				m_Tiers.push_back (Tier { std::move (slots), { } });
				m_Tiers.back ().states.assign (m_Tiers.back ().slots.size (), SlotState::Untried);
			}
		}

		void Clear () { *this = TrackerTierPolicy { }; }
		bool Empty () const { return m_Tiers.empty (); }
		size_t TierCount () const { return m_Tiers.size (); }
		size_t ActiveTier () const { return m_ActiveTier; }
		bool Exhausted () const { return m_ActiveTier >= m_Tiers.size (); }

		const std::vector<size_t> & ActiveSlots () const
		{
			static const std::vector<size_t> empty;
			return Exhausted () ? empty : m_Tiers[m_ActiveTier].slots;
		}

		bool IsActive (size_t slot) const
		{
			if (Exhausted ()) return false;
			const auto & slots = m_Tiers[m_ActiveTier].slots;
			return std::find (slots.begin (), slots.end (), slot) != slots.end ();
		}

		SlotState State (size_t slot) const
		{
			if (Exhausted ()) return SlotState::Untried;
			const auto & tier = m_Tiers[m_ActiveTier];
			for (size_t i = 0; i < tier.slots.size (); ++i)
				if (tier.slots[i] == slot) return tier.states[i];
			return SlotState::Untried;
		}

		bool MarkSuccess (size_t slot)
		{
			if (Exhausted ()) return false;
			auto & tier = m_Tiers[m_ActiveTier];
			for (size_t i = 0; i < tier.slots.size (); ++i)
			{
				if (tier.slots[i] != slot) continue;
				if (tier.states[i] == SlotState::Healthy) return false;
				tier.states[i] = SlotState::Healthy;
				return true;
			}
			return false;
		}

		bool MarkFailure (size_t slot)
		{
			if (Exhausted ()) return false;
			auto & tier = m_Tiers[m_ActiveTier];
			for (size_t i = 0; i < tier.slots.size (); ++i)
			{
				if (tier.slots[i] != slot) continue;
				if (tier.states[i] == SlotState::Failed) return false;
				tier.states[i] = SlotState::Failed;
				return true;
			}
			return false;
		}

		bool HasHealthy () const
		{
			if (Exhausted ()) return false;
			const auto & tier = m_Tiers[m_ActiveTier];
			return std::find (tier.states.begin (), tier.states.end (), SlotState::Healthy) != tier.states.end ();
		}

		bool ActiveTierExhausted () const
		{
			if (Exhausted ()) return false;
			const auto & tier = m_Tiers[m_ActiveTier];
			if (tier.slots.empty ()) return false;
			return std::all_of (tier.states.begin (), tier.states.end (),
				[] (SlotState state) { return state == SlotState::Failed; });
		}

		/// Advance one tier when every tracker in the active tier failed.
		/// Returns true on a state transition, including exhaustion of
		/// the final tier (ActiveSlots() then becomes empty).
		bool AdvanceIfExhausted ()
		{
			if (!ActiveTierExhausted ()) return false;
			if (m_ActiveTier + 1 < m_Tiers.size ())
			{
				++m_ActiveTier;
				return true;
			}
			m_ActiveTier = m_Tiers.size ();
			return true;
		}

		/// Remember a tracker slot that was selected for dispatch since
		/// the last reset so a stopped announce never targets an
		/// uncontacted fallback tier.
		void MarkUsed (size_t slot)
		{
			if (std::find (m_Used.begin (), m_Used.end (), slot) == m_Used.end ()) m_Used.push_back (slot);
		}

		const std::vector<size_t> & UsedSlots () const { return m_Used; }
		bool IsUsed (size_t slot) const
		{
			return std::find (m_Used.begin (), m_Used.end (), slot) != m_Used.end ();
		}
		const std::vector<Tier> & Tiers () const { return m_Tiers; }

	private:
		std::vector<Tier> m_Tiers;
		std::vector<size_t> m_Used;
		size_t m_ActiveTier = 0;
	};
}
}

#endif // TORRENTS_TRACKER_POLICY_H__

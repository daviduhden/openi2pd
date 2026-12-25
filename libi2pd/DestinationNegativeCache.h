/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: DestinationNegativeCache.
 *
 * Bounded, memory-only negative caches for client destination and
 * LeaseSet lookups. Callers supply monotonic milliseconds; this module
 * performs no I/O, persistence, networking, clock reads or RNG use.
 */

#ifndef DESTINATION_NEGATIVE_CACHE_H__
#define DESTINATION_NEGATIVE_CACHE_H__

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

#include "Identity.h"

namespace i2p
{
namespace data
{
	/// Memory-only negative caches for client LeaseSet lookups.
	///
	/// Transient entries suppress repeated doomed remote lookups after
	/// MAX_FAILURES terminal failures inside one CLEANUP_WINDOW_MS
	/// window keyed by the 32-byte lookup key. Permanent entries retain
	/// a structurally validated canonical destination identity when a
	/// LeaseSet failed only because its signature or encryption
	/// capability is unsupported. Nothing is persisted or logged.
	///
	/// A negative result never authorizes sending, routing, accepting
	/// a LeaseSet or changing address-book state. Suppression only
	/// avoids doomed lookups; a bad destination is identity and error
	/// classification data only. Callers must not record local or
	/// temporary failures (no tunnels, stopped executor, cancellation,
	/// missing client secrets or no floodfills) as terminal failures.
	/// Time values are caller-supplied monotonic milliseconds.
	class DestinationNegativeCache
	{
	public:
		static constexpr size_t MAX_TRANSIENT_ENTRIES = 256;
		static constexpr size_t MAX_BAD_DESTINATIONS = 128;
		static constexpr uint32_t MAX_FAILURES = 3;
		static constexpr uint64_t CLEANUP_WINDOW_MS = 2 * 60 * 1000;

		DestinationNegativeCache () = default;
		~DestinationNegativeCache () = default;
		DestinationNegativeCache (const DestinationNegativeCache &) = delete;
		DestinationNegativeCache & operator= (const DestinationNegativeCache &) = delete;

		/// True while @a lookupKey has at least MAX_FAILURES failures
		/// in its current window [start, start + CLEANUP_WINDOW_MS).
		/// Does not mutate, prune or evict entries.
		bool IsSuppressed (const IdentHash & lookupKey, uint64_t nowMs) const;

		/// Record one terminal remote lookup failure for @a lookupKey.
		/// An expired or clock-rewound entry starts a fresh window.
		/// Never call for local/temporary failures or a bad destination.
		void RecordFailure (const IdentHash & lookupKey, uint64_t nowMs);

		/// Clear one transient failure entry after a successful valid
		/// LeaseSet or explicit recovery. Returns true when removed.
		/// Permanent bad destinations are not affected.
		bool RecordSuccess (const IdentHash & lookupKey);

		/// Erase transient entries whose window elapsed or whose window
		/// starts after @a nowMs (monotonic rollback fails closed).
		/// Permanent bad destinations do not expire.
		void Prune (uint64_t nowMs);

		/// Store a structurally validated canonical destination identity
		/// under its computed identity hash. Rejects null, truncated,
		/// trailing, noncanonical, invalid or zero-hash input. At
		/// capacity the oldest inserted entry is evicted
		/// deterministically. Re-recording an existing key keeps its
		/// insertion order and stored snapshot.
		bool RecordBadDestination (const uint8_t * identityBytes, size_t identityLen);

		/// Store a canonical destination identity only when its identity
		/// hash equals @a expectedIdentityHash.
		bool RecordBadDestination (const IdentHash & expectedIdentityHash,
			const uint8_t * identityBytes, size_t identityLen);

		/// Canonicalize and store a valid identity snapshot under its
		/// identity hash. Invalid or zero-hash objects are rejected.
		bool RecordBadDestination (const IdentityEx & identity);

		/// Canonicalize and store a valid identity snapshot only when
		/// its identity hash equals @a expectedIdentityHash.
		bool RecordBadDestination (const IdentHash & expectedIdentityHash,
			const IdentityEx & identity);

		/// Return a copy of the retained identity, or nullopt. The copy
		/// is for identity and error classification only and must never
		/// authorize a send or act as a routable LeaseSet. Does not
		/// mutate or evict entries.
		std::optional<IdentityEx> GetBadDestination (const IdentHash & identityHash) const;

		/// True when @a identityHash is in the permanent bad-destination
		/// registry. Does not mutate or evict entries.
		bool IsBadDestination (const IdentHash & identityHash) const;

		/// Clear both transient and permanent registries. Call on
		/// destination Stop/destruction or explicit reset.
		void Clear ();

		/// Total live entries: unexpired transient entries plus
		/// permanent bad destinations. Does not mutate entries.
		size_t Size (uint64_t nowMs) const;

		/// Number of unexpired transient entries visible at @a nowMs.
		size_t TransientSize (uint64_t nowMs) const;

		/// Number of permanent bad destinations.
		size_t BadDestinationSize () const;

	private:
		struct TransientEntry
		{
			uint64_t windowStart = 0;
			uint32_t failures = 0;
		};

		struct BadDestinationEntry
		{
			uint64_t sequence = 0;
			std::shared_ptr<const IdentityEx> identity;
		};

		static bool IsWindowActive (const TransientEntry & entry, uint64_t nowMs) noexcept;
		void PruneLocked (uint64_t nowMs);
		void EvictOldestTransientLocked ();
		bool StoreBadDestination (const IdentHash & identityHash,
			std::shared_ptr<const IdentityEx> identity);

		mutable std::mutex m_Mutex;
		std::map<IdentHash, TransientEntry> m_Transient;
		std::map<IdentHash, BadDestinationEntry> m_BadDestinations;
		uint64_t m_NextBadSequence = 0;
	};
}
}

#endif

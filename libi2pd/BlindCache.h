/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: BlindCache.
 *
 * Bounded memory-only cache for reverse and forward destination
 * blinding data. Key-only entries and full IdentityEx destinations
 * share daily blinded store-hash derivation, with explicit UTC-day
 * rollover and deterministic oldest-entry eviction. Nothing is
 * persisted or logged; secret/auth material lives in SecureBytes.
 */

#ifndef BLIND_CACHE_H__
#define BLIND_CACHE_H__

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Blinding.h"
#include "Identity.h"
#include "SecureBytes.h"

namespace i2p
{
namespace data
{
	inline constexpr size_t BLIND_CACHE_SIGNING_KEY_LENGTH = 32;
	inline constexpr size_t BLIND_CACHE_AUTH_KEY_LENGTH = 32;
	inline constexpr uint8_t BLIND_CACHE_AUTH_NONE = 0;
	inline constexpr uint8_t BLIND_CACHE_AUTH_DH = 1;
	inline constexpr uint8_t BLIND_CACHE_AUTH_PSK = 3;

	/// Unblinded signing public key identity. Only Ed25519 and RedDSA
	/// keys are blindable; the stored array is always 32 bytes.
	struct BlindCacheKey
	{
		SigningKeyType type = SIGNING_KEY_TYPE_DSA_SHA1;
		std::array<uint8_t, BLIND_CACHE_SIGNING_KEY_LENGTH> publicKey { };

		bool operator== (const BlindCacheKey & other) const noexcept
		{
			return type == other.type && publicKey == other.publicKey;
		}
		bool operator< (const BlindCacheKey & other) const noexcept
		{
			if (type != other.type) return type < other.type;
			return publicKey < other.publicKey;
		}
	};

	/// Value snapshot of one cache entry. Copying owns independent
	/// SecureBytes buffers; callers never receive references into the
	/// internal map.
	struct BlindCacheEntry
	{
		BlindCacheKey unblindedKey;
		SigningKeyType blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		std::shared_ptr<const IdentityEx> destination; // optional
		IdentHash destinationHash { }; // zero when destination absent
		SecureBytes secret; // UTF-8 blinding secret; empty when absent
		uint8_t authType = BLIND_CACHE_AUTH_NONE; // 0, 1 or 3
		SecureBytes authKey; // exact 32 bytes when authType is 1 or 3
		uint64_t date = 0; // creation/update Unix seconds
		uint64_t expiration = 0; // absolute Unix seconds; 0 = none
		IdentHash blindedStoreHash { }; // derived for derivationDate
		std::string derivationDate; // eight ASCII digits YYYYMMDD
	};

	/// Input for AddOrUpdate(). A null destination preserves an
	/// existing destination on update. Date zero means current time
	/// for a new entry and preserves the existing date on update.
	/// Expiration zero means no expiry and is authoritative on update.
	struct BlindCacheUpdate
	{
		BlindCacheKey unblindedKey;
		SigningKeyType blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		std::shared_ptr<const IdentityEx> destination;
		SecureBytes secret;
		uint8_t authType = BLIND_CACHE_AUTH_NONE;
		SecureBytes authKey;
		uint64_t date = 0;
		uint64_t expiration = 0;
	};

	/// Memory-only bounded blind-data cache modeled on Java 2.14.1
	/// BlindData/BlindCache. It maps unblinded signing keys and full
	/// destination hashes to entries, plus the current UTC day's
	/// blinded store hashes back to their entry. Unlike Java's
	/// unbounded ConcurrentHashMaps this cache has a hard 64-entry
	/// default bound with deterministic oldest-inserted eviction
	/// (updates keep insertion order) and no persistence.
	///
	/// Lock discipline: m_Mutex protects only maps and metadata.
	/// Validation, curve-point checks, alpha/blinded-key derivation,
	/// store-hash hashing and all snapshots returned by value happen
	/// outside the lock; only the final value copy is taken with the
	/// lock held, and no crypto, derivation or logging runs there.
	/// Secrets are cleansed on destruction by SecureBytes; temporary
	/// derivation copies live in BlindedPublicKey and are wiped there.
	/// No operation logs secrets, auth keys or raw operands.
	///
	/// Date/rollover contract: each entry derives its reverse lookup
	/// hash for the cache's active UTC date string. Call Rollover()
	/// with the new YYYYMMDD date (or RolloverForTime/Current) when
	/// the day changes. Forward signing-key and destination-hash
	/// mappings persist across rollover; old-day reverse hashes stop
	/// resolving as soon as the reverse map is rebuilt. Invalid dates
	/// or derivation failures leave the previous state intact.
	class BlindCache
	{
	public:
		static constexpr size_t MAX_ENTRIES = 64;
		static constexpr size_t DEFAULT_MAX_ENTRIES = MAX_ENTRIES;

		/// Requested capacity is clamped to 1..MAX_ENTRIES.
		explicit BlindCache (size_t maxEntries = DEFAULT_MAX_ENTRIES);
		~BlindCache () = default;
		BlindCache (const BlindCache &) = delete;
		BlindCache & operator= (const BlindCache &) = delete;

		/// Add a new entry or update an existing key. Validates key
		/// type/length/point, secret bound, auth type/key shape,
		/// destination identity/signing key and requested blinded type
		/// before mutating. On update, a null destination preserves
		/// the existing destination/hash mapping; a different
		/// destination for the same signing key fails closed.
		bool AddOrUpdate (const BlindCacheUpdate & update);
		bool AddOrUpdate (SigningKeyType unblindedSigType,
			std::span<const uint8_t> unblindedPublicKey,
			std::string_view secret = { },
			uint8_t authType = BLIND_CACHE_AUTH_NONE,
			std::span<const uint8_t> authKey = { },
			SigningKeyType blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519,
			std::shared_ptr<const IdentityEx> destination = nullptr,
			uint64_t date = 0, uint64_t expiration = 0);

		/// Forward lookup by unblinded signing key. Returns an owning
		/// snapshot by value or nullopt; never creates an entry.
		std::optional<BlindCacheEntry> GetBySigningKey (
			SigningKeyType unblindedSigType,
			std::span<const uint8_t> unblindedPublicKey) const;
		std::optional<BlindCacheEntry> GetBySigningKey (
			const BlindCacheKey & key) const;
		std::optional<BlindCacheEntry> GetBySigningKey (
			const IdentityEx & destination) const;

		/// Destination-hash lookup for entries carrying a full
		/// IdentityEx destination. Returns nullopt when absent or zero.
		std::optional<BlindCacheEntry> GetByDestinationHash (
			const IdentHash & hash) const;

		/// Current-day reverse lookup by blinded store hash. Old-day
		/// hashes fail after Rollover() until the date derives them
		/// again. Returns nullopt when absent or zero.
		std::optional<BlindCacheEntry> GetByBlindedStoreHash (
			const IdentHash & storeHash) const;

		/// Attach/update a destination on an existing entry, or create
		/// a default RedDSA key-only entry only when createIfMissing is
		/// true (Java FLAG_BLINDED path). Ordinary lookups never create.
		/// Existing destination mismatch fails closed. The optional
		/// creation timestamp/expiration apply only when creating.
		bool SetBlindedDestination (std::shared_ptr<const IdentityEx> destination,
			bool createIfMissing = false, uint64_t date = 0,
			uint64_t expiration = 0);
		bool SetBlindedDestination (const IdentityEx & destination,
			bool createIfMissing = false, uint64_t date = 0,
			uint64_t expiration = 0);

		/// Remove one entry by unblinded signing key.
		bool Remove (SigningKeyType unblindedSigType,
			std::span<const uint8_t> unblindedPublicKey);
		bool Remove (const BlindCacheKey & key);

		/// Remove entries with expiration != 0 and expiration <= now.
		/// Returns the number of evicted entries.
		size_t Prune (uint64_t nowSeconds);

		/// Rebuild the reverse index for a new UTC day. `date` must be
		/// exactly eight ASCII digits. On failure all previous state
		/// remains unchanged. Forward/destination mappings persist.
		bool Rollover (std::string_view date);
		/// Use the UTC date derived from Unix seconds.
		bool RolloverForTime (uint64_t timestampSeconds);
		/// Use the current UTC date from the native clock.
		bool RolloverToCurrentDate ();

		/// Remove all entries and indexes. Active date is preserved.
		void Clear ();

		/// Owning snapshot of every entry, ordered by unblinded key.
		std::vector<BlindCacheEntry> Snapshot () const;
		size_t Size () const;
		size_t Capacity () const;
		/// Active YYYYMMDD date string (initialized by constructor).
		std::string CurrentDate () const;

	private:
		struct InternalEntry
		{
			BlindCacheEntry snapshot;
			uint64_t sequence = 0;
		};

		void EraseEntryLocked (
			std::map<BlindCacheKey, InternalEntry>::iterator it);
		void EvictOldestLocked ();
		bool AttachDestinationLocked (InternalEntry & entry,
			const std::shared_ptr<const IdentityEx> & destination,
			const IdentHash & destinationHash);

		static bool DeriveStoreHash (const BlindCacheKey & key,
			std::string_view secret, uint8_t authType,
			SigningKeyType blindedSigType, std::string_view date,
			IdentHash & storeHash);
		static bool ValidateDestination (
			const std::shared_ptr<const IdentityEx> & destination,
			const BlindCacheKey & key, IdentHash & destinationHash);

		mutable std::mutex m_Mutex;
		std::map<BlindCacheKey, InternalEntry> m_Entries;
		std::map<IdentHash, BlindCacheKey> m_DestinationIndex;
		std::map<IdentHash, BlindCacheKey> m_ReverseIndex;
		std::string m_CurrentDate;
		uint64_t m_NextSequence = 0;
		uint64_t m_Generation = 0;
		size_t m_MaxEntries = DEFAULT_MAX_ENTRIES;
	};
}
}

#endif

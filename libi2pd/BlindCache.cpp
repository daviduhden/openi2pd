/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: BlindCache.
 *
 * Implements the bounded memory-only blind-data cache: forward
 * unblinded-key and destination-hash lookups, current-day reverse
 * store-hash lookup, explicit UTC-day rollover and deterministic
 * eviction. Crypto and derivation always run outside the cache lock;
 * secret-sensitive output stays in SecureBytes. Nothing is persisted
 * or logged.
 */

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <openssl/crypto.h>

#include "BlindCache.h"
#include "Timestamp.h"

namespace i2p
{
namespace data
{
	namespace
	{
		bool IsBlindableType (SigningKeyType type) noexcept
		{
			return type == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
				|| type == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		}

		bool IsValidDateString (std::string_view date) noexcept
		{
			if (date.size () != 8) return false;
			for (char ch : date)
				if (ch < '0' || ch > '9') return false;
			return true;
		}

		bool IsValidAuth (uint8_t authType,
			std::span<const uint8_t> authKey) noexcept
		{
			switch (authType)
			{
			case BLIND_CACHE_AUTH_NONE:
				return authKey.empty ();
			case BLIND_CACHE_AUTH_DH:
			case BLIND_CACHE_AUTH_PSK:
				return authKey.size () == BLIND_CACHE_AUTH_KEY_LENGTH
					&& authKey.data () != nullptr;
			default:
				return false;
			}
		}

		bool BuildKey (SigningKeyType type,
			std::span<const uint8_t> publicKey, BlindCacheKey & key) noexcept
		{
			if (!IsBlindableType (type)
				|| publicKey.size () != BLIND_CACHE_SIGNING_KEY_LENGTH
				|| publicKey.data () == nullptr)
				return false;
			key.type = type;
			memcpy (key.publicKey.data (), publicKey.data (),
				key.publicKey.size ());
			return true;
		}
	}

	BlindCache::BlindCache (size_t maxEntries)
	{
		if (maxEntries == 0) maxEntries = 1;
		if (maxEntries > MAX_ENTRIES) maxEntries = MAX_ENTRIES;
		m_MaxEntries = maxEntries;
		char date[9] { };
		i2p::util::GetCurrentDate (date);
		m_CurrentDate.assign (date, 8);
	}

	bool BlindCache::DeriveStoreHash (const BlindCacheKey & key,
		std::string_view secret, uint8_t authType,
		SigningKeyType blindedSigType, std::string_view date,
		IdentHash & storeHash)
	{
		if (!IsBlindableType (key.type)
			|| blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519
			|| secret.size () > MAX_BLINDING_SECRET_LENGTH
			|| !IsValidDateString (date))
			return false;
		if (authType != BLIND_CACHE_AUTH_NONE
			&& authType != BLIND_CACHE_AUTH_DH
			&& authType != BLIND_CACHE_AUTH_PSK)
			return false;
		// Raw construction performs the type, length and Ed25519 point
		// checks without needing a full IdentityEx destination. Its
		// secret copy is wiped by BlindedPublicKey's destructor.
		BlindedPublicKey blinded (key.type,
			std::span<const uint8_t> (key.publicKey.data (), key.publicKey.size ()),
			authType != BLIND_CACHE_AUTH_NONE, secret);
		if (!blinded.IsValid ()
			|| blinded.GetBlindedSigType () != blindedSigType)
			return false;
		if (blinded.RequiresSecret () && !blinded.HasSecret ()) return false;
		char dateBuf[9] { };
		memcpy (dateBuf, date.data (), 8);
		IdentHash hash = blinded.GetStoreHash (dateBuf);
		if (hash.IsZero ()) return false;
		storeHash = hash;
		return true;
	}

	bool BlindCache::ValidateDestination (
		const std::shared_ptr<const IdentityEx> & destination,
		const BlindCacheKey & key, IdentHash & destinationHash)
	{
		if (!destination || !destination->IsValid ()) return false;
		if (destination->GetSigningKeyType () != key.type) return false;
		const uint8_t * signingKey = destination->GetSigningPublicKeyBuffer ();
		const size_t signingKeyLen = destination->GetSigningPublicKeyLen ();
		if (!signingKey || signingKeyLen != key.publicKey.size ()) return false;
		if (CRYPTO_memcmp (signingKey, key.publicKey.data (), signingKeyLen) != 0)
			return false;
		const IdentHash & hash = destination->GetIdentHash ();
		if (hash.IsZero ()) return false;
		destinationHash = hash;
		return true;
	}

	void BlindCache::EraseEntryLocked (
		std::map<BlindCacheKey, InternalEntry>::iterator it)
	{
		const BlindCacheKey & key = it->first;
		const BlindCacheEntry & snapshot = it->second.snapshot;
		if (!snapshot.destinationHash.IsZero ())
		{
			auto hit = m_DestinationIndex.find (snapshot.destinationHash);
			if (hit != m_DestinationIndex.end () && hit->second == key)
				m_DestinationIndex.erase (hit);
		}
		if (!snapshot.blindedStoreHash.IsZero ())
		{
			auto rit = m_ReverseIndex.find (snapshot.blindedStoreHash);
			if (rit != m_ReverseIndex.end () && rit->second == key)
				m_ReverseIndex.erase (rit);
		}
		m_Entries.erase (it);
	}

	void BlindCache::EvictOldestLocked ()
	{
		if (m_Entries.empty ()) return;
		auto victim = m_Entries.begin ();
		for (auto it = std::next (victim); it != m_Entries.end (); ++it)
			if (it->second.sequence < victim->second.sequence) victim = it;
		EraseEntryLocked (victim);
	}

	bool BlindCache::AttachDestinationLocked (InternalEntry & entry,
		const std::shared_ptr<const IdentityEx> & destination,
		const IdentHash & destinationHash)
	{
		const IdentHash & existingHash = entry.snapshot.destinationHash;
		if (!existingHash.IsZero () && existingHash != destinationHash)
			return false;
		auto hit = m_DestinationIndex.find (destinationHash);
		if (hit != m_DestinationIndex.end ()
			&& hit->second != entry.snapshot.unblindedKey)
			return false;
		entry.snapshot.destination = destination;
		entry.snapshot.destinationHash = destinationHash;
		m_DestinationIndex[destinationHash] = entry.snapshot.unblindedKey;
		return true;
	}

	bool BlindCache::AddOrUpdate (const BlindCacheUpdate & update)
	{
		const BlindCacheKey & key = update.unblindedKey;
		if (!IsBlindableType (key.type)) return false;
		if (update.blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
			return false;
		if (update.secret.size () > MAX_BLINDING_SECRET_LENGTH) return false;
		if (!IsValidAuth (update.authType, update.authKey.view ())) return false;
		IdentHash providedDestinationHash { };
		if (update.destination
			&& !ValidateDestination (update.destination, key,
				providedDestinationHash))
			return false;
		const uint64_t fallbackDate = update.date
			? update.date
			: i2p::util::GetSecondsSinceEpoch ();
		const std::string_view secretView = update.secret.as_string_view ();
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::string activeDate;
			{
				std::lock_guard lock (m_Mutex);
				activeDate = m_CurrentDate;
			}
			IdentHash storeHash { };
			if (!DeriveStoreHash (key, secretView, update.authType,
					update.blindedSigType, activeDate, storeHash))
				return false;
			InternalEntry candidate;
			candidate.snapshot.unblindedKey = key;
			candidate.snapshot.blindedSigType = update.blindedSigType;
			candidate.snapshot.destination = update.destination;
			candidate.snapshot.destinationHash = update.destination
				? providedDestinationHash
				: IdentHash { };
			candidate.snapshot.secret = update.secret;
			candidate.snapshot.authType = update.authType;
			candidate.snapshot.authKey = update.authKey;
			candidate.snapshot.date = fallbackDate;
			candidate.snapshot.expiration = update.expiration;
			candidate.snapshot.blindedStoreHash = storeHash;
			candidate.snapshot.derivationDate = activeDate;
			std::lock_guard lock (m_Mutex);
			if (m_CurrentDate != activeDate) continue;
			auto existing = m_Entries.find (key);
			if (existing != m_Entries.end ())
			{
				const BlindCacheEntry & old = existing->second.snapshot;
				if (update.destination)
				{
					if (!old.destinationHash.IsZero ()
						&& old.destinationHash != providedDestinationHash)
						return false;
					candidate.snapshot.destination = update.destination;
					candidate.snapshot.destinationHash
						= providedDestinationHash;
				}
				else
				{
					candidate.snapshot.destination = old.destination;
					candidate.snapshot.destinationHash = old.destinationHash;
				}
				if (!update.date) candidate.snapshot.date = old.date;
				if (!candidate.snapshot.destinationHash.IsZero ())
				{
					auto hit = m_DestinationIndex.find (
						candidate.snapshot.destinationHash);
					if (hit != m_DestinationIndex.end ()
						&& hit->second != key)
						return false;
				}
				auto rit = m_ReverseIndex.find (storeHash);
				if (rit != m_ReverseIndex.end () && rit->second != key)
					return false;
				if (old.blindedStoreHash != storeHash)
				{
					auto oldRit = m_ReverseIndex.find (old.blindedStoreHash);
					if (oldRit != m_ReverseIndex.end ()
						&& oldRit->second == key)
						m_ReverseIndex.erase (oldRit);
				}
				if (old.destinationHash != candidate.snapshot.destinationHash
					&& !old.destinationHash.IsZero ())
				{
					auto oldHit = m_DestinationIndex.find (
						old.destinationHash);
					if (oldHit != m_DestinationIndex.end ()
						&& oldHit->second == key)
						m_DestinationIndex.erase (oldHit);
				}
				const IdentHash newDestinationHash
					= candidate.snapshot.destinationHash;
				candidate.sequence = existing->second.sequence;
				m_ReverseIndex[storeHash] = key;
				if (!newDestinationHash.IsZero ())
					m_DestinationIndex[newDestinationHash] = key;
				existing->second = std::move (candidate);
				++m_Generation;
				return true;
			}
			if (!candidate.snapshot.destinationHash.IsZero ()
				&& m_DestinationIndex.find (
					   candidate.snapshot.destinationHash)
					!= m_DestinationIndex.end ())
				return false;
			if (m_ReverseIndex.find (storeHash) != m_ReverseIndex.end ())
				return false;
			if (m_Entries.size () >= m_MaxEntries) EvictOldestLocked ();
			const IdentHash newDestinationHash
				= candidate.snapshot.destinationHash;
			candidate.sequence = m_NextSequence++;
			m_ReverseIndex[storeHash] = key;
			if (!newDestinationHash.IsZero ())
				m_DestinationIndex[newDestinationHash] = key;
			m_Entries.emplace (key, std::move (candidate));
			++m_Generation;
			return true;
		}
		return false;
	}

	bool BlindCache::AddOrUpdate (SigningKeyType unblindedSigType,
		std::span<const uint8_t> unblindedPublicKey,
		std::string_view secret, uint8_t authType,
		std::span<const uint8_t> authKey, SigningKeyType blindedSigType,
		std::shared_ptr<const IdentityEx> destination,
		uint64_t date, uint64_t expiration)
	{
		if (secret.size () > MAX_BLINDING_SECRET_LENGTH) return false;
		if (!IsValidAuth (authType, authKey)) return false;
		BlindCacheUpdate update;
		if (!BuildKey (unblindedSigType, unblindedPublicKey,
				update.unblindedKey))
			return false;
		update.blindedSigType = blindedSigType;
		update.destination = std::move (destination);
		if (!secret.empty ())
			update.secret.assign (
				reinterpret_cast<const uint8_t *> (secret.data ()),
				secret.size ());
		update.authType = authType;
		if (!authKey.empty ())
			update.authKey.assign (authKey.data (), authKey.size ());
		update.date = date;
		update.expiration = expiration;
		return AddOrUpdate (update);
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (
		SigningKeyType unblindedSigType,
		std::span<const uint8_t> unblindedPublicKey) const
	{
		BlindCacheKey key;
		if (!BuildKey (unblindedSigType, unblindedPublicKey, key))
			return std::nullopt;
		return GetBySigningKey (key);
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (
		const BlindCacheKey & key) const
	{
		if (!IsBlindableType (key.type)) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto it = m_Entries.find (key);
		if (it == m_Entries.end ()) return std::nullopt;
		return std::optional<BlindCacheEntry> { it->second.snapshot };
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (
		const IdentityEx & destination) const
	{
		if (!destination.IsValid ()) return std::nullopt;
		const SigningKeyType type = destination.GetSigningKeyType ();
		const uint8_t * buffer = destination.GetSigningPublicKeyBuffer ();
		const size_t length = destination.GetSigningPublicKeyLen ();
		if (!buffer || length != BLIND_CACHE_SIGNING_KEY_LENGTH)
			return std::nullopt;
		return GetBySigningKey (type,
			std::span<const uint8_t> (buffer, length));
	}

	std::optional<BlindCacheEntry> BlindCache::GetByDestinationHash (
		const IdentHash & hash) const
	{
		if (hash.IsZero ()) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto hit = m_DestinationIndex.find (hash);
		if (hit == m_DestinationIndex.end ()) return std::nullopt;
		auto it = m_Entries.find (hit->second);
		if (it == m_Entries.end ()) return std::nullopt;
		if (it->second.snapshot.destinationHash != hash)
			return std::nullopt;
		return std::optional<BlindCacheEntry> { it->second.snapshot };
	}

	std::optional<BlindCacheEntry> BlindCache::GetByBlindedStoreHash (
		const IdentHash & storeHash) const
	{
		if (storeHash.IsZero ()) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto rit = m_ReverseIndex.find (storeHash);
		if (rit == m_ReverseIndex.end ()) return std::nullopt;
		auto it = m_Entries.find (rit->second);
		if (it == m_Entries.end ()) return std::nullopt;
		const BlindCacheEntry & snapshot = it->second.snapshot;
		if (snapshot.derivationDate != m_CurrentDate
			|| snapshot.blindedStoreHash != storeHash)
			return std::nullopt;
		return std::optional<BlindCacheEntry> { snapshot };
	}

	bool BlindCache::SetBlindedDestination (
		std::shared_ptr<const IdentityEx> destination, bool createIfMissing,
		uint64_t date, uint64_t expiration)
	{
		if (!destination || !destination->IsValid ()) return false;
		const SigningKeyType type = destination->GetSigningKeyType ();
		const uint8_t * signingKey = destination->GetSigningPublicKeyBuffer ();
		const size_t signingKeyLen = destination->GetSigningPublicKeyLen ();
		if (!IsBlindableType (type) || !signingKey
			|| signingKeyLen != BLIND_CACHE_SIGNING_KEY_LENGTH)
			return false;
		BlindCacheKey key;
		if (!BuildKey (type,
				std::span<const uint8_t> (signingKey, signingKeyLen), key))
			return false;
		IdentHash destinationHash { };
		if (!ValidateDestination (destination, key, destinationHash))
			return false;
		{
			std::lock_guard lock (m_Mutex);
			auto existing = m_Entries.find (key);
			if (existing != m_Entries.end ())
			{
				if (!AttachDestinationLocked (existing->second, destination,
						destinationHash))
					return false;
				++m_Generation;
				return true;
			}
		}
		if (!createIfMissing) return false;
		const uint64_t creationDate = date
			? date
			: i2p::util::GetSecondsSinceEpoch ();
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::string activeDate;
			{
				std::lock_guard lock (m_Mutex);
				activeDate = m_CurrentDate;
			}
			IdentHash storeHash { };
			if (!DeriveStoreHash (key, { }, BLIND_CACHE_AUTH_NONE,
					SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519,
					activeDate, storeHash))
				return false;
			InternalEntry candidate;
			candidate.snapshot.unblindedKey = key;
			candidate.snapshot.blindedSigType
				= SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
			candidate.snapshot.destination = destination;
			candidate.snapshot.destinationHash = destinationHash;
			candidate.snapshot.authType = BLIND_CACHE_AUTH_NONE;
			candidate.snapshot.date = creationDate;
			candidate.snapshot.expiration = expiration;
			candidate.snapshot.blindedStoreHash = storeHash;
			candidate.snapshot.derivationDate = activeDate;
			std::lock_guard lock (m_Mutex);
			if (m_CurrentDate != activeDate) continue;
			auto existing = m_Entries.find (key);
			if (existing != m_Entries.end ())
			{
				if (!AttachDestinationLocked (existing->second, destination,
						destinationHash))
					return false;
				++m_Generation;
				return true;
			}
			if (m_DestinationIndex.find (destinationHash)
				!= m_DestinationIndex.end ())
				return false;
			if (m_ReverseIndex.find (storeHash) != m_ReverseIndex.end ())
				return false;
			if (m_Entries.size () >= m_MaxEntries) EvictOldestLocked ();
			candidate.sequence = m_NextSequence++;
			m_DestinationIndex[destinationHash] = key;
			m_ReverseIndex[storeHash] = key;
			m_Entries.emplace (key, std::move (candidate));
			++m_Generation;
			return true;
		}
		return false;
	}

	bool BlindCache::SetBlindedDestination (const IdentityEx & destination,
		bool createIfMissing, uint64_t date, uint64_t expiration)
	{
		if (!destination.IsValid ()) return false;
		auto copy = std::make_shared<IdentityEx> (destination);
		return SetBlindedDestination (std::move (copy), createIfMissing,
			date, expiration);
	}

	bool BlindCache::Remove (SigningKeyType unblindedSigType,
		std::span<const uint8_t> unblindedPublicKey)
	{
		BlindCacheKey key;
		if (!BuildKey (unblindedSigType, unblindedPublicKey, key))
			return false;
		return Remove (key);
	}

	bool BlindCache::Remove (const BlindCacheKey & key)
	{
		if (!IsBlindableType (key.type)) return false;
		std::lock_guard lock (m_Mutex);
		auto it = m_Entries.find (key);
		if (it == m_Entries.end ()) return false;
		EraseEntryLocked (it);
		++m_Generation;
		return true;
	}

	size_t BlindCache::Prune (uint64_t nowSeconds)
	{
		std::lock_guard lock (m_Mutex);
		size_t removed = 0;
		for (auto it = m_Entries.begin (); it != m_Entries.end ();)
		{
			auto next = std::next (it);
			const uint64_t expiration = it->second.snapshot.expiration;
			if (expiration != 0 && nowSeconds >= expiration)
			{
				EraseEntryLocked (it);
				++removed;
			}
			it = next;
		}
		if (removed) ++m_Generation;
		return removed;
	}

	bool BlindCache::Rollover (std::string_view date)
	{
		if (!IsValidDateString (date)) return false;
		const std::string dateString (date.data (), date.size ());
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::vector<BlindCacheEntry> snapshots;
			uint64_t generation = 0;
			{
				std::lock_guard lock (m_Mutex);
				if (m_Entries.empty ())
				{
					m_CurrentDate = dateString;
					m_DestinationIndex.clear ();
					m_ReverseIndex.clear ();
					++m_Generation;
					return true;
				}
				generation = m_Generation;
				snapshots.reserve (m_Entries.size ());
				for (const auto & item : m_Entries)
					snapshots.push_back (item.second.snapshot);
			}
			std::map<IdentHash, BlindCacheKey> newReverse;
			std::vector<std::pair<BlindCacheKey, IdentHash>> derived;
			derived.reserve (snapshots.size ());
			bool ok = true;
			for (const auto & snapshot : snapshots)
			{
				IdentHash hash { };
				if (!DeriveStoreHash (snapshot.unblindedKey,
						snapshot.secret.as_string_view (),
						snapshot.authType, snapshot.blindedSigType,
						dateString, hash))
				{
					ok = false;
					break;
				}
				if (!newReverse.emplace (hash, snapshot.unblindedKey).second)
				{
					ok = false;
					break;
				}
				derived.emplace_back (snapshot.unblindedKey, hash);
			}
			if (!ok) return false;
			std::lock_guard lock (m_Mutex);
			if (m_Generation != generation) continue;
			for (const auto & item : derived)
				if (m_Entries.find (item.first) == m_Entries.end ())
				{
					ok = false;
					break;
				}
			if (!ok) continue;
			for (const auto & item : derived)
			{
				auto it = m_Entries.find (item.first);
				it->second.snapshot.blindedStoreHash = item.second;
				it->second.snapshot.derivationDate = dateString;
			}
			m_ReverseIndex = std::move (newReverse);
			m_CurrentDate = dateString;
			++m_Generation;
			return true;
		}
		return false;
	}

	bool BlindCache::RolloverForTime (uint64_t timestampSeconds)
	{
		char date[9] { };
		i2p::util::GetDateString (timestampSeconds, date);
		return Rollover (std::string_view (date, 8));
	}

	bool BlindCache::RolloverToCurrentDate ()
	{
		char date[9] { };
		i2p::util::GetCurrentDate (date);
		return Rollover (std::string_view (date, 8));
	}

	void BlindCache::Clear ()
	{
		std::lock_guard lock (m_Mutex);
		m_Entries.clear ();
		m_DestinationIndex.clear ();
		m_ReverseIndex.clear ();
		m_NextSequence = 0;
		++m_Generation;
	}

	std::vector<BlindCacheEntry> BlindCache::Snapshot () const
	{
		std::lock_guard lock (m_Mutex);
		std::vector<BlindCacheEntry> result;
		result.reserve (m_Entries.size ());
		for (const auto & item : m_Entries)
			result.push_back (item.second.snapshot);
		return result;
	}

	size_t BlindCache::Size () const
	{
		std::lock_guard lock (m_Mutex);
		return m_Entries.size ();
	}

	size_t BlindCache::Capacity () const
	{
		std::lock_guard lock (m_Mutex);
		return m_MaxEntries;
	}

	std::string BlindCache::CurrentDate () const
	{
		std::lock_guard lock (m_Mutex);
		return m_CurrentDate;
	}
}
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: DestinationNegativeCache.
 *
 * Implements bounded transient lookup-failure suppression and a
 * bounded permanent unsupported-destination identity registry. Both
 * are memory-only and deterministic; no I/O, persistence, networking,
 * clock reads or RNG use occurs here.
 */

#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

#include "DestinationNegativeCache.h"
#include "I2PEndian.h"

namespace i2p
{
namespace data
{
	namespace
	{
		std::shared_ptr<const IdentityEx> ParseCanonicalIdentity (const uint8_t * buf, size_t len)
		{
			if (!buf || len < DEFAULT_IDENTITY_SIZE) return nullptr;
			const size_t declaredLen = GetIdentityBufferLen (buf, len);
			if (!declaredLen || declaredLen != len) return nullptr;
			if (buf[DEFAULT_IDENTITY_SIZE - 3] == CERTIFICATE_TYPE_KEY
				&& bufbe16toh (buf + DEFAULT_IDENTITY_SIZE - 2) < 4)
				return nullptr;
			auto parsed = std::make_shared<IdentityEx> ();
			if (parsed->FromBuffer (buf, len) != len || !parsed->IsValid () || parsed->GetFullLen () != len)
				return nullptr;
			std::vector<uint8_t> canonical (len);
			if (parsed->ToBuffer (canonical.data (), canonical.size ()) != len) return nullptr;
			if (std::memcmp (canonical.data (), buf, len) != 0) return nullptr;
			if (parsed->GetIdentHash ().IsZero ()) return nullptr;
			return parsed;
		}

		bool SerializeIdentity (const IdentityEx & identity, std::vector<uint8_t> & bytes)
		{
			if (!identity.IsValid ()) return false;
			const size_t len = identity.GetFullLen ();
			if (!len) return false;
			bytes.resize (len);
			return identity.ToBuffer (bytes.data (), bytes.size ()) == len;
		}
	}

	bool DestinationNegativeCache::IsWindowActive (const TransientEntry & entry, uint64_t nowMs) noexcept
	{
		if (nowMs < entry.windowStart) return false;
		return nowMs - entry.windowStart < CLEANUP_WINDOW_MS;
	}

	bool DestinationNegativeCache::IsSuppressed (const IdentHash & lookupKey, uint64_t nowMs) const
	{
		std::lock_guard lock (m_Mutex);
		const auto it = m_Transient.find (lookupKey);
		return it != m_Transient.end () && it->second.failures >= MAX_FAILURES
			&& IsWindowActive (it->second, nowMs);
	}

	void DestinationNegativeCache::RecordFailure (const IdentHash & lookupKey, uint64_t nowMs)
	{
		std::lock_guard lock (m_Mutex);
		auto it = m_Transient.find (lookupKey);
		if (it != m_Transient.end () && IsWindowActive (it->second, nowMs))
		{
			if (it->second.failures < MAX_FAILURES) ++it->second.failures;
			return;
		}
		if (it == m_Transient.end ())
		{
			PruneLocked (nowMs);
			if (m_Transient.size () >= MAX_TRANSIENT_ENTRIES) EvictOldestTransientLocked ();
		}
		m_Transient[lookupKey] = TransientEntry { nowMs, 1 };
	}

	bool DestinationNegativeCache::RecordSuccess (const IdentHash & lookupKey)
	{
		std::lock_guard lock (m_Mutex);
		return m_Transient.erase (lookupKey) != 0;
	}

	void DestinationNegativeCache::Prune (uint64_t nowMs)
	{
		std::lock_guard lock (m_Mutex);
		PruneLocked (nowMs);
	}

	void DestinationNegativeCache::PruneLocked (uint64_t nowMs)
	{
		for (auto it = m_Transient.begin (); it != m_Transient.end ();)
		{
			if (IsWindowActive (it->second, nowMs))
				++it;
			else
				it = m_Transient.erase (it);
		}
	}

	void DestinationNegativeCache::EvictOldestTransientLocked ()
	{
		if (m_Transient.empty ()) return;
		auto victim = m_Transient.begin ();
		for (auto it = std::next (victim); it != m_Transient.end (); ++it)
		{
			if (it->second.windowStart < victim->second.windowStart) victim = it;
		}
		m_Transient.erase (victim);
	}

	bool DestinationNegativeCache::RecordBadDestination (const uint8_t * identityBytes, size_t identityLen)
	{
		auto identity = ParseCanonicalIdentity (identityBytes, identityLen);
		if (!identity) return false;
		const IdentHash hash = identity->GetIdentHash ();
		return StoreBadDestination (hash, std::move (identity));
	}

	bool DestinationNegativeCache::RecordBadDestination (const IdentHash & expectedIdentityHash,
		const uint8_t * identityBytes, size_t identityLen)
	{
		if (expectedIdentityHash.IsZero ()) return false;
		auto identity = ParseCanonicalIdentity (identityBytes, identityLen);
		if (!identity || identity->GetIdentHash () != expectedIdentityHash) return false;
		return StoreBadDestination (expectedIdentityHash, std::move (identity));
	}

	bool DestinationNegativeCache::RecordBadDestination (const IdentityEx & identity)
	{
		std::vector<uint8_t> bytes;
		if (!SerializeIdentity (identity, bytes)) return false;
		return RecordBadDestination (bytes.data (), bytes.size ());
	}

	bool DestinationNegativeCache::RecordBadDestination (const IdentHash & expectedIdentityHash,
		const IdentityEx & identity)
	{
		if (expectedIdentityHash.IsZero ()) return false;
		std::vector<uint8_t> bytes;
		if (!SerializeIdentity (identity, bytes)) return false;
		return RecordBadDestination (expectedIdentityHash, bytes.data (), bytes.size ());
	}

	bool DestinationNegativeCache::StoreBadDestination (const IdentHash & identityHash,
		std::shared_ptr<const IdentityEx> identity)
	{
		std::lock_guard lock (m_Mutex);
		if (m_BadDestinations.find (identityHash) != m_BadDestinations.end ()) return true;
		if (m_BadDestinations.size () >= MAX_BAD_DESTINATIONS)
		{
			auto victim = m_BadDestinations.begin ();
			for (auto it = std::next (victim); it != m_BadDestinations.end (); ++it)
			{
				if (it->second.sequence < victim->second.sequence) victim = it;
			}
			m_BadDestinations.erase (victim);
		}
		const uint64_t sequence = m_NextBadSequence++;
		m_BadDestinations.emplace (
			identityHash, BadDestinationEntry { sequence, std::move (identity) });
		return true;
	}

	std::optional<IdentityEx> DestinationNegativeCache::GetBadDestination (const IdentHash & identityHash) const
	{
		std::lock_guard lock (m_Mutex);
		const auto it = m_BadDestinations.find (identityHash);
		if (it == m_BadDestinations.end () || !it->second.identity) return std::nullopt;
		return std::optional<IdentityEx> { *it->second.identity };
	}

	bool DestinationNegativeCache::IsBadDestination (const IdentHash & identityHash) const
	{
		std::lock_guard lock (m_Mutex);
		return m_BadDestinations.find (identityHash) != m_BadDestinations.end ();
	}

	void DestinationNegativeCache::Clear ()
	{
		std::lock_guard lock (m_Mutex);
		m_Transient.clear ();
		m_BadDestinations.clear ();
		m_NextBadSequence = 0;
	}

	size_t DestinationNegativeCache::Size (uint64_t nowMs) const
	{
		std::lock_guard lock (m_Mutex);
		size_t total = m_BadDestinations.size ();
		for (const auto & entry : m_Transient)
			if (IsWindowActive (entry.second, nowMs)) ++total;
		return total;
	}

	size_t DestinationNegativeCache::TransientSize (uint64_t nowMs) const
	{
		std::lock_guard lock (m_Mutex);
		size_t total = 0;
		for (const auto & entry : m_Transient)
			if (IsWindowActive (entry.second, nowMs)) ++total;
		return total;
	}

	size_t DestinationNegativeCache::BadDestinationSize () const
	{
		std::lock_guard lock (m_Mutex);
		return m_BadDestinations.size ();
	}
}
}

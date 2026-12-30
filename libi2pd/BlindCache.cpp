/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: BlindCache.
 *
 * Implements the bounded blind-data cache: forward unblinded-key and
 * destination-hash lookups, current-day reverse store-hash lookup,
 * explicit UTC-day rollover and deterministic eviction, plus a pure
 * bounded line codec for the NetDb persistence lifecycle. Crypto and
 * derivation always run outside the cache lock; secret-sensitive
 * output stays in SecureBytes. This translation unit performs no
 * file I/O or logging.
 */

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <openssl/crypto.h>

#include "Base.h"
#include "BlindCache.h"
#include "Ed25519.h"
#include "Timestamp.h"

namespace i2p
{
namespace data
{
	namespace
	{
		bool IsBlindableType (SigningKeyType type) noexcept
		{
			return type == SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 || type == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
		}

		bool IsValidDateString (std::string_view date) noexcept
		{
			if (date.size () != 8) return false;
			for (char ch : date)
				if (ch < '0' || ch > '9') return false;
			return true;
		}

		bool IsValidAuth (uint8_t authType, std::span<const uint8_t> authKey) noexcept
		{
			switch (authType)
			{
			case BLIND_CACHE_AUTH_NONE: return authKey.empty ();
			case BLIND_CACHE_AUTH_DH:
			case BLIND_CACHE_AUTH_PSK:
				return authKey.size () == BLIND_CACHE_AUTH_KEY_LENGTH && authKey.data () != nullptr;
			default: return false;
			}
		}

		// An uninitialized signing key must never acquire a cache entry.
		// This check is independent of the provider's point validation.
		bool HasSigningKey (const BlindCacheKey & key) noexcept
		{
			return IsBlindableType (key.type)
				&& std::any_of (key.publicKey.begin (), key.publicKey.end (), [] (uint8_t byte) { return byte != 0; });
		}

		bool BuildKey (SigningKeyType type, std::span<const uint8_t> publicKey, BlindCacheKey & key) noexcept
		{
			if (!IsBlindableType (type) || publicKey.size () != BLIND_CACHE_SIGNING_KEY_LENGTH
				|| publicKey.data () == nullptr)
				return false;
			key.type = type;
			memcpy (key.publicKey.data (), publicKey.data (), key.publicKey.size ());
			return HasSigningKey (key);
		}

		bool IsValidSecretMarker (bool secretRequired, size_t secretSize) noexcept
		{
			return secretRequired ? secretSize <= MAX_BLINDING_SECRET_LENGTH : secretSize == 0;
		}

		struct CleansedString
		{
			std::string value;
			~CleansedString ()
			{
				if (!value.empty ()) OPENSSL_cleanse (value.data (), value.size ());
			}
		};

		bool ParseSignedDecimal (std::string_view text, int64_t & value) noexcept
		{
			if (text.empty ()) return false;
			size_t pos = 0;
			bool negative = false;
			if (text[0] == '-' || text[0] == '+')
			{
				negative = text[0] == '-';
				pos = 1;
			}
			if (pos == text.size ()) return false;
			const uint64_t limit = negative ? static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) + 1
											: static_cast<uint64_t> (std::numeric_limits<int64_t>::max ());
			uint64_t accumulator = 0;
			for (; pos < text.size (); ++pos)
			{
				const char ch = text[pos];
				if (ch < '0' || ch > '9') return false;
				const uint64_t digit = static_cast<uint64_t> (ch - '0');
				if (accumulator > (limit - digit) / 10) return false;
				accumulator = accumulator * 10 + digit;
			}
			if (negative)
			{
				if (accumulator == static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) + 1)
					value = std::numeric_limits<int64_t>::min ();
				else
					value = -static_cast<int64_t> (accumulator);
			}
			else
				value = static_cast<int64_t> (accumulator);
			return true;
		}

		bool DecodeCanonicalBase64 (std::string_view text, SecureBytes & out)
		{
			out.clear ();
			if (text.empty () || text.size () % 4 != 0) return false;
			if (text.size () > BlindCache::PERSISTED_MAX_LINE_LENGTH) return false;
			const size_t maxBytes = text.size () / 4 * 3;
			try
			{
				out.resize (maxBytes);
			}
			catch (...)
			{
				return false;
			}
			const size_t decoded = Base64ToByteStream (text, out.mutable_view ());
			if (!decoded)
			{
				out.clear ();
				return false;
			}
			out.resize (decoded);
			CleansedString canonical { ByteStreamToBase64 (out.view ()) };
			if (canonical.value != text)
			{
				out.clear ();
				return false;
			}
			return true;
		}

		bool AppendBytes (SecureBytes & out, std::string_view text)
		{
			if (text.empty ()) return true;
			try
			{
				out.append (reinterpret_cast<const uint8_t *> (text.data ()), text.size ());
			}
			catch (...)
			{
				return false;
			}
			return true;
		}

		bool AppendDecimal (SecureBytes & out, int64_t value)
		{
			try
			{
				const std::string text = std::to_string (value);
				return AppendBytes (out, text);
			}
			catch (...)
			{
				return false;
			}
		}

		bool AppendBase64 (SecureBytes & out, std::span<const uint8_t> bytes)
		{
			if (bytes.empty ()) return true;
			CleansedString encoded { ByteStreamToBase64 (bytes) };
			if (encoded.value.empty ()) return false;
			return AppendBytes (out, encoded.value);
		}

		enum class PersistedLineStatus
		{
			Ok,
			Expired,
			Malformed,
			Unsupported
		};

		struct ParsedPersistedLine
		{
			BlindCacheUpdate update;
			uint64_t dateSeconds = 0;
			uint64_t expirationSeconds = 0;
		};

		PersistedLineStatus ParsePersistedLine (std::string_view line, uint64_t nowSeconds, ParsedPersistedLine & out)
		{
			out = ParsedPersistedLine { };
			std::array<std::string_view, 8> fields { };
			size_t field = 0;
			size_t start = 0;
			for (size_t i = 0; i < line.size () && field < 7; ++i)
			{
				if (line[i] != ',') continue;
				fields[field++] = line.substr (start, i - start);
				start = i + 1;
			}
			if (field != 7) return PersistedLineStatus::Malformed;
			fields[7] = line.substr (start);
			int64_t sigType = 0, blindedType = 0, authType = 0;
			int64_t timestamp = 0;
			if (!ParseSignedDecimal (fields[0], sigType) || !ParseSignedDecimal (fields[1], blindedType)
				|| !ParseSignedDecimal (fields[2], authType) || !ParseSignedDecimal (fields[3], timestamp))
				return PersistedLineStatus::Malformed;
			const auto fitsInt32 = [] (int64_t value)
			{ return value >= std::numeric_limits<int32_t>::min () && value <= std::numeric_limits<int32_t>::max (); };
			if (!fitsInt32 (sigType) || !fitsInt32 (blindedType) || !fitsInt32 (authType))
				return PersistedLineStatus::Malformed;
			if (sigType != SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519 && sigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				return PersistedLineStatus::Unsupported;
			if (blindedType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return PersistedLineStatus::Unsupported;
			if (authType != BLIND_CACHE_AUTH_NONE && authType != BLIND_CACHE_AUTH_DH
				&& authType != BLIND_CACHE_AUTH_PSK)
				return PersistedLineStatus::Unsupported;

			SecureBytes publicKey;
			if (!DecodeCanonicalBase64 (fields[4], publicKey) || publicKey.size () != BLIND_CACHE_SIGNING_KEY_LENGTH)
				return PersistedLineStatus::Malformed;
			const auto & ed25519 = i2p::crypto::GetEd25519 ();
			if (!ed25519 || !ed25519->IsValidPublicKey (publicKey.data ())) return PersistedLineStatus::Malformed;
			BlindCacheKey key;
			if (!BuildKey (static_cast<SigningKeyType> (sigType), publicKey.view (), key))
				return PersistedLineStatus::Malformed;
			SecureBytes secretBytes;
			bool secretRequired = false;
			if (!fields[5].empty ())
			{
				if (!DecodeCanonicalBase64 (fields[5], secretBytes)) return PersistedLineStatus::Malformed;
				if (secretBytes.empty () || secretBytes.size () > MAX_BLINDING_SECRET_LENGTH)
					return PersistedLineStatus::Malformed;
				secretRequired = true;
			}
			SecureBytes authKeyBytes;
			const uint8_t auth = static_cast<uint8_t> (authType);
			if (auth == BLIND_CACHE_AUTH_NONE)
			{
				if (!fields[6].empty ()) return PersistedLineStatus::Malformed;
			}
			else
			{
				if (!DecodeCanonicalBase64 (fields[6], authKeyBytes)
					|| authKeyBytes.size () != BLIND_CACHE_AUTH_KEY_LENGTH)
					return PersistedLineStatus::Malformed;
			}
			std::shared_ptr<const IdentityEx> destination;
			if (!fields[7].empty ())
			{
				SecureBytes destinationBytes;
				if (!DecodeCanonicalBase64 (fields[7], destinationBytes)) return PersistedLineStatus::Malformed;
				if (destinationBytes.size () < DEFAULT_IDENTITY_SIZE) return PersistedLineStatus::Malformed;
				const uint8_t * raw = destinationBytes.data ();
				const uint8_t certType = raw[DEFAULT_IDENTITY_SIZE - 3];
				const size_t extendedLen
					= (static_cast<size_t> (raw[DEFAULT_IDENTITY_SIZE - 2]) << 8) | raw[DEFAULT_IDENTITY_SIZE - 1];
				if (certType != CERTIFICATE_TYPE_KEY || extendedLen < 4
					|| destinationBytes.size () != DEFAULT_IDENTITY_SIZE + extendedLen)
					return PersistedLineStatus::Malformed;
				const uint16_t destinationSigType = static_cast<uint16_t> (
					(static_cast<uint16_t> (raw[DEFAULT_IDENTITY_SIZE]) << 8) | raw[DEFAULT_IDENTITY_SIZE + 1]);
				const uint16_t destinationCryptoType = static_cast<uint16_t> (
					(static_cast<uint16_t> (raw[DEFAULT_IDENTITY_SIZE + 2]) << 8) | raw[DEFAULT_IDENTITY_SIZE + 3]);
				if (destinationSigType != static_cast<uint16_t> (sigType)) return PersistedLineStatus::Malformed;
				if (destinationCryptoType == CRYPTO_KEY_TYPE_ELGAMAL && extendedLen != 4)
					return PersistedLineStatus::Malformed;
				auto identity = std::make_shared<IdentityEx> ();
				if (identity->FromBuffer (raw, destinationBytes.size ()) != destinationBytes.size ()
					|| !identity->IsValid () || identity->GetFullLen () != destinationBytes.size ()
					|| identity->GetSigningKeyType () != static_cast<SigningKeyType> (sigType))
					return PersistedLineStatus::Malformed;
				SecureBytes roundTrip (destinationBytes.size ());
				if (identity->ToBuffer (roundTrip.data (), roundTrip.size ()) != destinationBytes.size ()
					|| !(roundTrip == destinationBytes))
					return PersistedLineStatus::Malformed;
				const uint8_t * destinationKey = identity->GetSigningPublicKeyBuffer ();
				if (!destinationKey || identity->GetSigningPublicKeyLen () != BLIND_CACHE_SIGNING_KEY_LENGTH
					|| CRYPTO_memcmp (destinationKey, publicKey.data (), BLIND_CACHE_SIGNING_KEY_LENGTH) != 0)
					return PersistedLineStatus::Malformed;
				destination = std::move (identity);
			}

			uint64_t dateSeconds = 0;
			uint64_t expirationSeconds = 0;
			if (timestamp >= 0)
			{
				dateSeconds = timestamp == 0 ? 0 : static_cast<uint64_t> (timestamp) / 1000;
			}
			else
			{
				if (timestamp == std::numeric_limits<int64_t>::min ()) return PersistedLineStatus::Malformed;
				const uint64_t expirationMilliseconds = static_cast<uint64_t> (-(timestamp + 1)) + 1;
				const uint64_t nowMilliseconds
					= nowSeconds > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) / 1000
					? static_cast<uint64_t> (std::numeric_limits<int64_t>::max ())
					: nowSeconds * 1000;
				// Java load skips only expiration < now (strict).
				if (expirationMilliseconds < nowMilliseconds) return PersistedLineStatus::Expired;
				expirationSeconds = expirationMilliseconds / 1000 + (expirationMilliseconds % 1000 ? 1 : 0);
				dateSeconds = nowSeconds;
			}

			out.update.unblindedKey = key;
			out.update.blindedSigType = static_cast<SigningKeyType> (blindedType);
			out.update.destination = std::move (destination);
			out.update.secret = std::move (secretBytes);
			out.update.secretRequired = secretRequired;
			out.update.authType = auth;
			out.update.authKey = std::move (authKeyBytes);
			out.update.date = dateSeconds;
			out.update.expiration = expirationSeconds;
			out.dateSeconds = dateSeconds;
			out.expirationSeconds = expirationSeconds;
			return PersistedLineStatus::Ok;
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

	bool BlindCache::DeriveStoreHash (const BlindCacheKey & key, std::string_view secret, bool secretRequired,
		uint8_t authType, SigningKeyType blindedSigType, std::string_view date, IdentHash & storeHash)
	{
		if (!IsBlindableType (key.type) || blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519
			|| !IsValidSecretMarker (secretRequired, secret.size ()) || !IsValidDateString (date))
			return false;
		// An empty required secret has no usable bytes; never derive
		// the unsecreted blinded key in that case.
		if (secretRequired && secret.empty ()) return false;
		if (authType != BLIND_CACHE_AUTH_NONE && authType != BLIND_CACHE_AUTH_DH && authType != BLIND_CACHE_AUTH_PSK)
			return false;
		// Raw construction performs the type, length and Ed25519 point
		// checks without needing a full IdentityEx destination. Its
		// secret copy is wiped by BlindedPublicKey's destructor.
		BlindedPublicKey blinded (key.type, std::span<const uint8_t> (key.publicKey.data (), key.publicKey.size ()),
			authType != BLIND_CACHE_AUTH_NONE, secret);
		if (!blinded.IsValid () || blinded.GetBlindedSigType () != blindedSigType) return false;
		if (blinded.RequiresSecret () != secretRequired) return false;
		if (blinded.RequiresSecret () && !blinded.HasSecret ()) return false;
		char dateBuf[9] { };
		memcpy (dateBuf, date.data (), 8);
		IdentHash hash = blinded.GetStoreHash (dateBuf);
		if (hash.IsZero ()) return false;
		storeHash = hash;
		return true;
	}

	bool BlindCache::ValidateDestination (
		const std::shared_ptr<const IdentityEx> & destination, const BlindCacheKey & key, IdentHash & destinationHash)
	{
		if (!destination || !destination->IsValid ()) return false;
		if (destination->GetSigningKeyType () != key.type) return false;
		const uint8_t * signingKey = destination->GetSigningPublicKeyBuffer ();
		const size_t signingKeyLen = destination->GetSigningPublicKeyLen ();
		if (!signingKey || signingKeyLen != key.publicKey.size ()) return false;
		if (CRYPTO_memcmp (signingKey, key.publicKey.data (), signingKeyLen) != 0) return false;
		const IdentHash & hash = destination->GetIdentHash ();
		if (hash.IsZero ()) return false;
		destinationHash = hash;
		return true;
	}

	void BlindCache::EraseEntryLocked (std::map<BlindCacheKey, InternalEntry>::iterator it)
	{
		const BlindCacheKey & key = it->first;
		const BlindCacheEntry & snapshot = it->second.snapshot;
		if (!snapshot.destinationHash.IsZero ())
		{
			auto hit = m_DestinationIndex.find (snapshot.destinationHash);
			if (hit != m_DestinationIndex.end () && hit->second == key) m_DestinationIndex.erase (hit);
		}
		if (!snapshot.blindedStoreHash.IsZero ())
		{
			auto rit = m_ReverseIndex.find (snapshot.blindedStoreHash);
			if (rit != m_ReverseIndex.end () && rit->second == key) m_ReverseIndex.erase (rit);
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

	bool BlindCache::AttachDestinationLocked (
		InternalEntry & entry, const std::shared_ptr<const IdentityEx> & destination, const IdentHash & destinationHash)
	{
		const IdentHash & existingHash = entry.snapshot.destinationHash;
		if (!existingHash.IsZero () && existingHash != destinationHash) return false;
		auto hit = m_DestinationIndex.find (destinationHash);
		if (hit != m_DestinationIndex.end () && hit->second != entry.snapshot.unblindedKey) return false;
		entry.snapshot.destination = destination;
		entry.snapshot.destinationHash = destinationHash;
		m_DestinationIndex[destinationHash] = entry.snapshot.unblindedKey;
		return true;
	}

	bool BlindCache::AddOrUpdate (const BlindCacheUpdate & update)
	{
		const BlindCacheKey & key = update.unblindedKey;
		if (!HasSigningKey (key)) return false;
		if (update.blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return false;
		if (!IsValidSecretMarker (update.secretRequired, update.secret.size ())) return false;
		if (!IsValidAuth (update.authType, update.authKey.view ())) return false;
		IdentHash providedDestinationHash { };
		if (update.destination && !ValidateDestination (update.destination, key, providedDestinationHash)) return false;
		const uint64_t fallbackDate = update.date ? update.date : i2p::util::GetSecondsSinceEpoch ();
		const std::string_view secretView = update.secret.as_string_view ();
		const bool hasUsableSecret = !(update.secretRequired && update.secret.empty ());
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::string activeDate;
			{
				std::lock_guard lock (m_Mutex);
				activeDate = m_CurrentDate;
			}
			IdentHash storeHash { };
			if (hasUsableSecret)
			{
				if (!DeriveStoreHash (key, secretView, update.secretRequired, update.authType, update.blindedSigType,
						activeDate, storeHash))
					return false;
			}
			else
			{
				// Still validate the curve point without deriving an
				// unsecreted store key for the empty marker.
				BlindedPublicKey keyCheck (key.type,
					std::span<const uint8_t> (key.publicKey.data (), key.publicKey.size ()),
					update.authType != BLIND_CACHE_AUTH_NONE, { });
				if (!keyCheck.IsValid () || keyCheck.GetBlindedSigType () != update.blindedSigType
					|| keyCheck.RequiresSecret ())
					return false;
			}
			InternalEntry candidate;
			candidate.snapshot.unblindedKey = key;
			candidate.snapshot.blindedSigType = update.blindedSigType;
			candidate.snapshot.destination = update.destination;
			candidate.snapshot.destinationHash = update.destination ? providedDestinationHash : IdentHash { };
			candidate.snapshot.secret = update.secret;
			candidate.snapshot.secretRequired = update.secretRequired;
			candidate.snapshot.authType = update.authType;
			candidate.snapshot.authKey = update.authKey;
			if (update.secretRequired || update.authType != BLIND_CACHE_AUTH_NONE)
				candidate.snapshot.authorization = std::make_shared<const BlindAuthorization> ();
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
				// Attaching an identity, extending a live registration and
				// rolling its UTC address preserve the same authority.
				// Replacement or reimport after expiry always starts fresh.
				const auto sameSecret = [] (const SecureBytes & first, const SecureBytes & second)
				{
					return first.size () == second.size ()
						&& (first.empty () || !CRYPTO_memcmp (first.data (), second.data (), first.size ()));
				};
				if (old.authorization && (!old.expiration || old.expiration > i2p::util::GetSecondsSinceEpoch ())
					&& old.authType == update.authType && old.secretRequired == update.secretRequired
					&& sameSecret (old.authKey, update.authKey) && sameSecret (old.secret, update.secret))
					candidate.snapshot.authorization = old.authorization;
				if (update.destination)
				{
					if (!old.destinationHash.IsZero () && old.destinationHash != providedDestinationHash) return false;
					candidate.snapshot.destination = update.destination;
					candidate.snapshot.destinationHash = providedDestinationHash;
				}
				else
				{
					candidate.snapshot.destination = old.destination;
					candidate.snapshot.destinationHash = old.destinationHash;
				}
				if (!update.date) candidate.snapshot.date = old.date;
				if (!candidate.snapshot.destinationHash.IsZero ())
				{
					auto hit = m_DestinationIndex.find (candidate.snapshot.destinationHash);
					if (hit != m_DestinationIndex.end () && hit->second != key) return false;
				}
				if (!storeHash.IsZero ())
				{
					auto rit = m_ReverseIndex.find (storeHash);
					if (rit != m_ReverseIndex.end () && rit->second != key) return false;
				}
				if (old.blindedStoreHash != storeHash && !old.blindedStoreHash.IsZero ())
				{
					auto oldRit = m_ReverseIndex.find (old.blindedStoreHash);
					if (oldRit != m_ReverseIndex.end () && oldRit->second == key) m_ReverseIndex.erase (oldRit);
				}
				if (old.destinationHash != candidate.snapshot.destinationHash && !old.destinationHash.IsZero ())
				{
					auto oldHit = m_DestinationIndex.find (old.destinationHash);
					if (oldHit != m_DestinationIndex.end () && oldHit->second == key) m_DestinationIndex.erase (oldHit);
				}
				const IdentHash newDestinationHash = candidate.snapshot.destinationHash;
				candidate.sequence = existing->second.sequence;
				if (!storeHash.IsZero ()) m_ReverseIndex[storeHash] = key;
				if (!newDestinationHash.IsZero ()) m_DestinationIndex[newDestinationHash] = key;
				existing->second = std::move (candidate);
				++m_Generation;
				++m_StateRevision;
				return true;
			}
			if (!candidate.snapshot.destinationHash.IsZero ()
				&& m_DestinationIndex.find (candidate.snapshot.destinationHash) != m_DestinationIndex.end ())
				return false;
			if (!storeHash.IsZero () && m_ReverseIndex.find (storeHash) != m_ReverseIndex.end ()) return false;
			if (m_Entries.size () >= m_MaxEntries) EvictOldestLocked ();
			const IdentHash newDestinationHash = candidate.snapshot.destinationHash;
			candidate.sequence = m_NextSequence++;
			if (!storeHash.IsZero ()) m_ReverseIndex[storeHash] = key;
			if (!newDestinationHash.IsZero ()) m_DestinationIndex[newDestinationHash] = key;
			m_Entries.emplace (key, std::move (candidate));
			++m_Generation;
			++m_StateRevision;
			return true;
		}
		return false;
	}

	bool BlindCache::AddOrUpdate (SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey,
		std::string_view secret, uint8_t authType, std::span<const uint8_t> authKey, SigningKeyType blindedSigType,
		std::shared_ptr<const IdentityEx> destination, uint64_t date, uint64_t expiration, bool secretRequired)
	{
		if (secret.size () > MAX_BLINDING_SECRET_LENGTH) return false;
		if (!IsValidAuth (authType, authKey)) return false;
		BlindCacheUpdate update;
		if (!BuildKey (unblindedSigType, unblindedPublicKey, update.unblindedKey)) return false;
		update.blindedSigType = blindedSigType;
		update.destination = std::move (destination);
		if (!secret.empty ()) update.secret.assign (reinterpret_cast<const uint8_t *> (secret.data ()), secret.size ());
		update.secretRequired = secretRequired || !secret.empty ();
		update.authType = authType;
		if (!authKey.empty ()) update.authKey.assign (authKey.data (), authKey.size ());
		update.date = date;
		update.expiration = expiration;
		return AddOrUpdate (update);
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (
		SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey) const
	{
		BlindCacheKey key;
		if (!BuildKey (unblindedSigType, unblindedPublicKey, key)) return std::nullopt;
		return GetBySigningKey (key);
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (const BlindCacheKey & key) const
	{
		if (!IsBlindableType (key.type)) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto it = m_Entries.find (key);
		if (it == m_Entries.end ()) return std::nullopt;
		return std::optional<BlindCacheEntry> { it->second.snapshot };
	}

	std::optional<BlindCacheEntry> BlindCache::GetBySigningKey (const IdentityEx & destination) const
	{
		if (!destination.IsValid ()) return std::nullopt;
		const SigningKeyType type = destination.GetSigningKeyType ();
		const uint8_t * buffer = destination.GetSigningPublicKeyBuffer ();
		const size_t length = destination.GetSigningPublicKeyLen ();
		if (!buffer || length != BLIND_CACHE_SIGNING_KEY_LENGTH) return std::nullopt;
		return GetBySigningKey (type, std::span<const uint8_t> (buffer, length));
	}

	std::optional<BlindCacheEntry> BlindCache::GetByDestinationHash (const IdentHash & hash) const
	{
		if (hash.IsZero ()) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto hit = m_DestinationIndex.find (hash);
		if (hit == m_DestinationIndex.end ()) return std::nullopt;
		auto it = m_Entries.find (hit->second);
		if (it == m_Entries.end ()) return std::nullopt;
		if (it->second.snapshot.destinationHash != hash) return std::nullopt;
		return std::optional<BlindCacheEntry> { it->second.snapshot };
	}

	std::optional<BlindCacheEntry> BlindCache::GetByBlindedStoreHash (const IdentHash & storeHash) const
	{
		if (storeHash.IsZero ()) return std::nullopt;
		std::lock_guard lock (m_Mutex);
		auto rit = m_ReverseIndex.find (storeHash);
		if (rit == m_ReverseIndex.end ()) return std::nullopt;
		auto it = m_Entries.find (rit->second);
		if (it == m_Entries.end ()) return std::nullopt;
		const BlindCacheEntry & snapshot = it->second.snapshot;
		if (snapshot.derivationDate != m_CurrentDate || snapshot.blindedStoreHash != storeHash) return std::nullopt;
		return std::optional<BlindCacheEntry> { snapshot };
	}

	bool BlindCache::SetBlindedDestination (
		std::shared_ptr<const IdentityEx> destination, bool createIfMissing, uint64_t date, uint64_t expiration)
	{
		if (!destination || !destination->IsValid ()) return false;
		const SigningKeyType type = destination->GetSigningKeyType ();
		const uint8_t * signingKey = destination->GetSigningPublicKeyBuffer ();
		const size_t signingKeyLen = destination->GetSigningPublicKeyLen ();
		if (!IsBlindableType (type) || !signingKey || signingKeyLen != BLIND_CACHE_SIGNING_KEY_LENGTH) return false;
		BlindCacheKey key;
		if (!BuildKey (type, std::span<const uint8_t> (signingKey, signingKeyLen), key)) return false;
		IdentHash destinationHash { };
		if (!ValidateDestination (destination, key, destinationHash)) return false;
		{
			std::lock_guard lock (m_Mutex);
			auto existing = m_Entries.find (key);
			if (existing != m_Entries.end ())
			{
				if (!AttachDestinationLocked (existing->second, destination, destinationHash)) return false;
				++m_Generation;
				++m_StateRevision;
				return true;
			}
		}
		if (!createIfMissing) return false;
		const uint64_t creationDate = date ? date : i2p::util::GetSecondsSinceEpoch ();
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::string activeDate;
			{
				std::lock_guard lock (m_Mutex);
				activeDate = m_CurrentDate;
			}
			IdentHash storeHash { };
			if (!DeriveStoreHash (key, { }, false, BLIND_CACHE_AUTH_NONE, SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519,
					activeDate, storeHash))
				return false;
			InternalEntry candidate;
			candidate.snapshot.unblindedKey = key;
			candidate.snapshot.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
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
				if (!AttachDestinationLocked (existing->second, destination, destinationHash)) return false;
				++m_Generation;
				++m_StateRevision;
				return true;
			}
			if (m_DestinationIndex.find (destinationHash) != m_DestinationIndex.end ()) return false;
			if (m_ReverseIndex.find (storeHash) != m_ReverseIndex.end ()) return false;
			if (m_Entries.size () >= m_MaxEntries) EvictOldestLocked ();
			candidate.sequence = m_NextSequence++;
			m_DestinationIndex[destinationHash] = key;
			m_ReverseIndex[storeHash] = key;
			m_Entries.emplace (key, std::move (candidate));
			++m_Generation;
			++m_StateRevision;
			return true;
		}
		return false;
	}

	bool BlindCache::SetBlindedDestination (
		const IdentityEx & destination, bool createIfMissing, uint64_t date, uint64_t expiration)
	{
		if (!destination.IsValid ()) return false;
		auto copy = std::make_shared<IdentityEx> (destination);
		return SetBlindedDestination (std::move (copy), createIfMissing, date, expiration);
	}

	bool BlindCache::Remove (SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey)
	{
		BlindCacheKey key;
		if (!BuildKey (unblindedSigType, unblindedPublicKey, key)) return false;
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
		++m_StateRevision;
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
		if (removed)
		{
			++m_Generation;
			++m_StateRevision;
		}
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
				for (const auto & item : m_Entries) snapshots.push_back (item.second.snapshot);
			}
			std::map<IdentHash, BlindCacheKey> newReverse;
			std::vector<std::pair<BlindCacheKey, IdentHash>> derived;
			derived.reserve (snapshots.size ());
			bool ok = true;
			for (const auto & snapshot : snapshots)
			{
				IdentHash hash { };
				if (snapshot.secretRequired && snapshot.secret.empty ())
				{
					// No usable secret: keep the marker with no
					// reverse mapping rather than deriving unsecreted.
					derived.emplace_back (snapshot.unblindedKey, hash);
					continue;
				}
				if (!DeriveStoreHash (snapshot.unblindedKey, snapshot.secret.as_string_view (), snapshot.secretRequired,
						snapshot.authType, snapshot.blindedSigType, dateString, hash))
				{
					ok = false;
					break;
				}
				if (!hash.IsZero () && !newReverse.emplace (hash, snapshot.unblindedKey).second)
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
		++m_StateRevision;
	}

	bool BlindCache::SerializePersisted (SecureBytes & output) const
	{
		return SerializePersisted (CapturePersistedSnapshot (), output);
	}

	bool BlindCache::SerializePersisted (const BlindCachePersistedSnapshot & snapshot, SecureBytes & output) const
	{
		output.clear ();
		const auto & entries = snapshot.entries;
		if (entries.size () > MAX_ENTRIES) return false;
		try
		{
			SecureBytes result;
			if (!AppendBytes (result, PERSISTED_HEADER) || !AppendBytes (result, "\n")) return false;
			for (const auto & entry : entries)
			{
				const BlindCacheKey & key = entry.unblindedKey;
				if (!HasSigningKey (key) || entry.blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519
					|| !IsValidSecretMarker (entry.secretRequired, entry.secret.size ())
					|| (entry.secretRequired && entry.secret.empty ())
					|| !IsValidAuth (entry.authType, entry.authKey.view ()))
					return false;
				IdentHash destinationHash { };
				if (entry.destination && !ValidateDestination (entry.destination, key, destinationHash)) return false;
				if (!entry.destination && !entry.destinationHash.IsZero ()) return false;
				int64_t timestamp = 0;
				if (entry.expiration > 0)
				{
					if (entry.expiration > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) / 1000)
						return false;
					timestamp = -static_cast<int64_t> (entry.expiration * 1000);
				}
				else
				{
					if (entry.date > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ()) / 1000) return false;
					timestamp = static_cast<int64_t> (entry.date * 1000);
				}
				SecureBytes line;
				if (!AppendDecimal (line, static_cast<int64_t> (key.type)) || !AppendBytes (line, ",")
					|| !AppendDecimal (line, static_cast<int64_t> (entry.blindedSigType)) || !AppendBytes (line, ",")
					|| !AppendDecimal (line, static_cast<int64_t> (entry.authType)) || !AppendBytes (line, ",")
					|| !AppendDecimal (line, timestamp) || !AppendBytes (line, ",")
					|| !AppendBase64 (line, std::span<const uint8_t> (key.publicKey.data (), key.publicKey.size ()))
					|| !AppendBytes (line, ","))
					return false;
				if (!entry.secret.empty () && !AppendBase64 (line, entry.secret.view ())) return false;
				if (!AppendBytes (line, ",")) return false;
				if (entry.authType != BLIND_CACHE_AUTH_NONE && !AppendBase64 (line, entry.authKey.view ()))
					return false;
				if (!AppendBytes (line, ",")) return false;
				if (entry.destination)
				{
					const size_t fullLen = entry.destination->GetFullLen ();
					if (!fullLen) return false;
					SecureBytes destinationBytes (fullLen);
					if (entry.destination->ToBuffer (destinationBytes.data (), destinationBytes.size ()) != fullLen)
						return false;
					if (!AppendBase64 (line, destinationBytes.view ())) return false;
				}
				if (line.size () > PERSISTED_MAX_LINE_LENGTH) return false;
				if (!AppendBytes (line, "\n")) return false;
				if (result.size () > PERSISTED_MAX_FILE_SIZE - line.size ()) return false;
				result.append (line.data (), line.size ());
			}
			output.swap (result);
			return true;
		}
		catch (...)
		{
			output.clear ();
			return false;
		}
	}

	BlindCachePersistedLoadResult BlindCache::LoadPersisted (std::string_view data, uint64_t nowSeconds)
	{
		BlindCachePersistedLoadResult result;
		if (data.size () > PERSISTED_MAX_FILE_SIZE)
		{
			result.rejected = true;
			return result;
		}
		for (unsigned attempt = 0; attempt < 8; ++attempt)
		{
			std::string activeDate;
			size_t maxEntries = 0;
			uint64_t generation = 0;
			{
				std::lock_guard lock (m_Mutex);
				activeDate = m_CurrentDate;
				maxEntries = m_MaxEntries;
				generation = m_Generation;
			}
			std::map<BlindCacheKey, InternalEntry> stagedEntries;
			std::map<IdentHash, BlindCacheKey> stagedDestinationIndex;
			std::map<IdentHash, BlindCacheKey> stagedReverseIndex;
			BlindCachePersistedLoadResult counts;
			uint64_t sequence = 0;
			size_t pos = 0;
			while (pos < data.size ())
			{
				const size_t lineEnd = data.find ('\n', pos);
				const bool hasNewline = lineEnd != std::string_view::npos;
				const size_t contentEnd = hasNewline ? lineEnd : data.size ();
				std::string_view line = data.substr (pos, contentEnd - pos);
				if (!line.empty () && line.back () == '\r') line.remove_suffix (1);
				pos = hasNewline ? lineEnd + 1 : data.size ();
				if (line.size () > PERSISTED_MAX_LINE_LENGTH)
				{
					++counts.oversizedLines;
					continue;
				}
				if (line.empty ())
				{
					++counts.malformed;
					continue;
				}
				if (line.front () == '#') continue;
				ParsedPersistedLine parsed;
				const auto status = ParsePersistedLine (line, nowSeconds, parsed);
				if (status == PersistedLineStatus::Expired)
				{
					++counts.expired;
					continue;
				}
				if (status == PersistedLineStatus::Malformed)
				{
					++counts.malformed;
					continue;
				}
				if (status == PersistedLineStatus::Unsupported)
				{
					++counts.unsupported;
					continue;
				}
				IdentHash destinationHash { };
				if (parsed.update.destination
					&& !ValidateDestination (parsed.update.destination, parsed.update.unblindedKey, destinationHash))
				{
					++counts.malformed;
					continue;
				}
				if (parsed.update.secretRequired && parsed.update.secret.empty ())
				{
					++counts.malformed;
					continue;
				}
				IdentHash storeHash { };
				if (!DeriveStoreHash (parsed.update.unblindedKey, parsed.update.secret.as_string_view (),
						parsed.update.secretRequired, parsed.update.authType, parsed.update.blindedSigType, activeDate,
						storeHash))
				{
					++counts.malformed;
					continue;
				}
				if (stagedEntries.find (parsed.update.unblindedKey) != stagedEntries.end ())
				{
					++counts.malformed;
					continue;
				}
				if (!destinationHash.IsZero ()
					&& stagedDestinationIndex.find (destinationHash) != stagedDestinationIndex.end ())
				{
					++counts.malformed;
					continue;
				}
				if (!storeHash.IsZero () && stagedReverseIndex.find (storeHash) != stagedReverseIndex.end ())
				{
					++counts.malformed;
					continue;
				}
				if (stagedEntries.size () >= maxEntries)
				{
					++counts.overflow;
					continue;
				}
				InternalEntry entry;
				entry.snapshot.unblindedKey = parsed.update.unblindedKey;
				entry.snapshot.blindedSigType = parsed.update.blindedSigType;
				entry.snapshot.destination = std::move (parsed.update.destination);
				entry.snapshot.destinationHash = destinationHash;
				entry.snapshot.secret = std::move (parsed.update.secret);
				entry.snapshot.secretRequired = parsed.update.secretRequired;
				entry.snapshot.authType = parsed.update.authType;
				entry.snapshot.authKey = std::move (parsed.update.authKey);
				if (entry.snapshot.secretRequired || entry.snapshot.authType != BLIND_CACHE_AUTH_NONE)
					entry.snapshot.authorization = std::make_shared<const BlindAuthorization> ();
				entry.snapshot.date = parsed.dateSeconds;
				entry.snapshot.expiration = parsed.expirationSeconds;
				entry.snapshot.blindedStoreHash = storeHash;
				entry.snapshot.derivationDate = activeDate;
				entry.sequence = sequence++;
				const BlindCacheKey key = entry.snapshot.unblindedKey;
				if (!destinationHash.IsZero ()) stagedDestinationIndex[destinationHash] = key;
				if (!storeHash.IsZero ()) stagedReverseIndex[storeHash] = key;
				stagedEntries.emplace (key, std::move (entry));
			}
			std::lock_guard lock (m_Mutex);
			if (m_CurrentDate != activeDate || m_Generation != generation) continue;
			counts.loaded = stagedEntries.size ();
			m_Entries = std::move (stagedEntries);
			m_DestinationIndex = std::move (stagedDestinationIndex);
			m_ReverseIndex = std::move (stagedReverseIndex);
			m_NextSequence = sequence;
			++m_Generation;
			++m_StateRevision;
			counts.revision = m_StateRevision;
			return counts;
		}
		result.rejected = true;
		return result;
	}

	uint64_t BlindCache::StateRevision () const
	{
		std::lock_guard lock (m_Mutex);
		return m_StateRevision;
	}

	BlindCachePersistedSnapshot BlindCache::CapturePersistedSnapshot () const
	{
		BlindCachePersistedSnapshot result;
		std::lock_guard lock (m_Mutex);
		result.revision = m_StateRevision;
		result.entries.reserve (m_Entries.size ());
		for (const auto & item : m_Entries) result.entries.push_back (item.second.snapshot);
		return result;
	}

	std::vector<BlindCacheEntry> BlindCache::Snapshot () const
	{
		return CapturePersistedSnapshot ().entries;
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

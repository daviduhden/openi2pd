/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2CP.
 *
 * Implements the router-side I2CP server: session handshake,
 * destination creation, lease-set publication and message send/receive
 * over the binary protocol. Session identifiers are validated against
 * collisions, message and send-queue sizes are bounded, payloads are
 * routed through the local destination or garlic sessions, and cached
 * routing sessions are keyed by the parsed identity hash of the wire
 * destination.
 *
 */

#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <future>
#include <limits>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <stop_token>
#include <stdexcept>
#include <utility>
#include <boost/algorithm/string/predicate.hpp>
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include "Base.h"
#include "I2PEndian.h"
#include "Log.h"
#include "Timestamp.h"
#include "Crypto.h"
#include "LeaseSet.h"
#include "ClientContext.h"
#include "Transports.h"
#include "Signature.h"
#include "Config.h"
#include "I2CP.h"
#include "TunnelPool.h"
#include "Modern.h"
#include "SecureBytes.h"
#include "BlindCache.h"

namespace i2p
{
namespace client
{
	struct I2CPBlindingStore
	{
		using Key = std::pair<uint16_t, std::vector<uint8_t>>;
		struct Entry
		{
			I2CPBlindingInfo info;
			uint64_t updated = 0;
			std::shared_ptr<const i2p::data::BlindAuthorization> authorization;
		};
		std::mutex mutex;
		std::map<Key, Entry> entries;
	};

	int CompareI2CPClientVersion (std::string_view lhs, std::string_view rhs)
	{
		lhs = lhs.substr (0, std::min (lhs.size (), I2CP_MAX_CLIENT_VERSION_LENGTH));
		rhs = rhs.substr (0, std::min (rhs.size (), I2CP_MAX_CLIENT_VERSION_LENGTH));
		if (lhs == rhs) return 0;
		auto nextSeparator = [] (std::string_view text, size_t start)
		{
			while (start < text.size () && text[start] != '.' && text[start] != '_' && text[start] != '-') ++start;
			return start;
		};
		auto parseComponent = [] (std::string_view text, size_t start, size_t end) -> int64_t
		{
			bool parsedAny = false;
			int64_t value = 0;
			for (size_t i = start; i < end; ++i)
			{
				const unsigned char ch = static_cast<unsigned char> (text[i]);
				if (ch < '0' || ch > '9') continue;
				parsedAny = true;
				const int64_t digit = ch - '0';
				if (value > (std::numeric_limits<int64_t>::max () - digit) / 10)
					// Java's signed accumulation stops once it becomes negative.
					// Treat overflow as negative so the legacy format is chosen
					// fail-closed instead of enabling a newer format.
					return std::numeric_limits<int64_t>::min ();
				value = value * 10 + digit;
			}
			return parsedAny ? value : int64_t { -1 };
		};
		size_t il = 0, ir = 0;
		while (true)
		{
			if (il >= lhs.size ())
			{
				if (ir >= rhs.size ()) return 0;
				return -1;
			}
			if (ir >= rhs.size ()) return 1;
			int64_t lv = -1;
			while (lv == -1 && il < lhs.size ())
			{
				const auto next = nextSeparator (lhs, il);
				lv = parseComponent (lhs, il, next);
				il = next + 1;
			}
			int64_t rv = -1;
			while (rv == -1 && ir < rhs.size ())
			{
				const auto next = nextSeparator (rhs, ir);
				rv = parseComponent (rhs, ir, next);
				ir = next + 1;
			}
			if (lv < rv) return -1;
			if (lv > rv) return 1;
		}
	}

	bool I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> version)
	{
		if (!version || version->empty ()) return false;
		return CompareI2CPClientVersion (*version, "0.9.7") >= 0;
	}

	namespace
	{
		std::atomic<uint64_t> reservedHints { 0 }, reliabilityHints { 0 }, ratchetTagHints { 0 };
		std::atomic<uint64_t> nextDeliveryGeneration { 0 };

		uint64_t GetDeliveryTimeoutMilliseconds (const I2CPSendPolicy & policy)
		{
			using Clock = I2CPSendPolicy::Clock;
			if (policy.limit == Clock::time_point::max ()) return 90000;
			const auto now = Clock::now ();
			if (policy.limit <= now) return 1000;
			auto remaining = std::chrono::duration_cast<std::chrono::milliseconds> (policy.limit - now).count ();
			if (remaining < 1000)
				remaining = 1000;
			else if (remaining > 115000)
				remaining = 115000;
			remaining += 5000;
			if (remaining > 119000) remaining = 119000;
			return static_cast<uint64_t> (remaining);
		}

		std::shared_ptr<I2NPMessage> WrapForClient (i2p::garlic::GarlicRoutingSession & session,
			std::shared_ptr<const I2NPMessage> message, i2p::garlic::GarlicDeliveryOptions options)
		{
			if ((options.tags || options.threshold) && session.IsRatchets ())
				ratchetTagHints.fetch_add (1, std::memory_order_relaxed);
			return session.WrapSingleMessage (std::move (message), options);
		}

		bool MatchesLookupKey (const i2p::data::LeaseSet & record, const i2p::data::IdentHash & key,
			bool requireEncrypted = false, bool requireClientAuth = false, bool requireSecret = false)
		{
			if (key.IsZero () || !record.GetIdentity () || record.IsExpired ()) return false;
			if (!requireEncrypted && !requireClientAuth && !requireSecret && record.GetIdentHash () == key) return true;
			const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (&record);
			return ls2 && ls2->HasEncryptedOuter () && ls2->IsStoreKey (key)
				&& (!requireClientAuth || ls2->RequiresClientAuth ()) && (!requireSecret || ls2->RequiresBlindingSecret ());
		}

		// ClientMessageEventListener.handleBlindingInfo() keeps this in the
		// router's netDb keyed by the unblinded SigningPublicKey. The local
		// equivalent is bounded and only trusted for the duration announced
		// by the client.
		const size_t I2CP_MAX_BLINDING_INFOS = 64;

		// CreateLeaseSet2Message private-key lengths from Java EncType. The
		// local storage for type 1 is 256 bytes for legacy file
		// compatibility, but the I2CP wire scalar is 32 bytes.
		size_t GetI2CPPrivateKeyLen (uint16_t type)
		{
			switch (type)
			{
			case i2p::data::CRYPTO_KEY_TYPE_ELGAMAL: return 256;
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC: return 32;
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD:
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD: return 32;
			default: return 0;
			}
		}

		// Build an ElGamal decryptor without installing it. Java's
		// KeyGenerator.getPublicKey(PrivateKey) does not support reserved
		// EC types, even though their public sections can be parsed.
		std::shared_ptr<i2p::crypto::LocalEncryptionKey> PrepareLegacyEncryptionKey (
			i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen)
		{
			if (!key || keyType != i2p::data::CRYPTO_KEY_TYPE_ELGAMAL) return nullptr;
			auto encryptionKey = std::make_shared<i2p::crypto::LocalEncryptionKey> (keyType);
			const size_t expected = keyLen ? keyLen : encryptionKey->priv.size ();
			if (!expected || expected != encryptionKey->priv.size ())
			{
				LogPrint (eLogError, "I2CP: invalid private key length ", expected, " for type ", (int)keyType);
				return nullptr;
			}
			bool allZero = true;
			for (size_t i = 0; i < expected; ++i)
				if (key[i])
				{
					allZero = false;
					break;
				}
			if (allZero)
			{
				LogPrint (eLogError, "I2CP: empty private key for type ", (int)keyType);
				return nullptr;
			}
			encryptionKey->priv.assign (key, expected);
			encryptionKey->CreateDecryptor ();
			if (!encryptionKey->decryptor)
			{
				encryptionKey->priv.clear ();
				LogPrint (eLogError, "I2CP: unsupported encryption key type ", (int)keyType);
				return nullptr;
			}
			return encryptionKey;
		}

		// The signed LeaseSet can advertise a different encryption key
		// from the one in its Destination. Authorize the exact section
		// that the peer will use, before sharing the prepared key.
		bool BindPreparedKey (i2p::crypto::LocalEncryptionKey & prepared, std::span<const uint8_t> advertised)
		{
			if (!prepared.decryptor || advertised.empty () || advertised.size () != prepared.pub.size ())
				return false;
			if (prepared.keyType == i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)
			{
				if (prepared.priv.size () != 256 || advertised.size () != 256
					|| !i2p::crypto::MatchesElGamalKeyPair (
						std::span<const uint8_t, 256> (prepared.priv.data (), 256), advertised.first<256> ()))
					return false;
				memcpy (prepared.pub.data (), advertised.data (), advertised.size ());
				return true;
			}
			return i2p::data::IsSelectableLS2EncryptionKeyType (prepared.keyType)
				&& !memcmp (prepared.pub.data (), advertised.data (), advertised.size ());
		}

		// Build an ECIES/ML-KEM ratchet decryption key without installing
		// it. Provider-unavailable hybrid types fail closed before copying
		// any private material.
		std::shared_ptr<i2p::crypto::LocalEncryptionKey> PrepareECIESEncryptionKey (
			i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen)
		{
			if (!key) return nullptr;
			if (!i2p::data::IsSelectableLS2EncryptionKeyType (keyType))
			{
				LogPrint (eLogError, "I2CP: encryption key type ", (int)keyType, " is unavailable in this provider");
				return nullptr;
			}
			const size_t expected = keyLen ? keyLen : 32;
			if (expected != 32)
			{
				LogPrint (eLogError, "I2CP: invalid X25519 private key length ", expected);
				return nullptr;
			}
			bool allZero = true;
			for (size_t i = 0; i < expected; ++i)
				if (key[i])
				{
					allZero = false;
					break;
				}
			if (allZero)
			{
				LogPrint (eLogError, "I2CP: empty X25519 private key for type ", (int)keyType);
				return nullptr;
			}
			auto encryptionKey = std::make_shared<i2p::crypto::LocalEncryptionKey> (keyType);
			if (encryptionKey->priv.size () != 32)
			{
				LogPrint (eLogError, "I2CP: unsupported ratchet encryption key type ", (int)keyType);
				return nullptr;
			}
			encryptionKey->priv.assign (key, 32);
			// create decryptor manually
			auto decryptor = std::make_shared<i2p::crypto::ECIESX25519AEADRatchetDecryptor> (key, true);
			if (i2p::data::Tag<32> (decryptor->GetPubicKey ()).IsZero ())
			{
				encryptionKey->priv.clear ();
				LogPrint (eLogError, "I2CP: invalid X25519 public key for type ", (int)keyType);
				return nullptr;
			}
			encryptionKey->decryptor = decryptor;
			// assign public key from decryptor
			memcpy (encryptionKey->pub.data (), decryptor->GetPubicKey (), encryptionKey->pub.size ());
			return encryptionKey;
		}

		using BlindingInfoKey = I2CPBlindingStore::Key;

		BlindingInfoKey MakeBlindingInfoKey (i2p::data::SigningKeyType keyType, const uint8_t * key, size_t keyLen)
		{
			return { (uint16_t)keyType, std::vector<uint8_t> (key, key + keyLen) };
		}

		// Reads and replacement never evict a live entry at capacity.
		// Only insertion of a new key reserves a slot under the mutex.
		void PruneBlindingInfos (uint64_t now, I2CPBlindingStore & store, const BlindingInfoKey * insert = nullptr)
		{
			auto & entries = store.entries;
			for (auto it = entries.begin (); it != entries.end ();)
			{
				if (it->second.info.expiration && now >= it->second.info.expiration)
					it = entries.erase (it);
				else
					++it;
			}
			if (insert && !entries.contains (*insert) && entries.size () >= I2CP_MAX_BLINDING_INFOS)
			{
				// bounded cache: drop the least recently updated non-expired entry
				auto oldest = entries.begin ();
				for (auto it = entries.begin (); it != entries.end (); ++it)
					if (it->second.updated < oldest->second.updated) oldest = it;
				entries.erase (oldest);
			}
		}

		bool FindI2CPBlindingInfoBySigningKeyInStore (I2CPBlindingStore & store, i2p::data::SigningKeyType keyType,
			const uint8_t * key, size_t keyLen, I2CPBlindingInfo & info)
		{
			if (!key || !keyLen) return false;
			std::lock_guard lock (store.mutex);
			PruneBlindingInfos (i2p::util::GetMillisecondsSinceEpoch (), store);
			auto it = store.entries.find (MakeBlindingInfoKey (keyType, key, keyLen));
			if (it == store.entries.end ()) return false;
			info = it->second.info;
			return true;
		}

		// A connection has at most 64 entries. A key-only entry cannot
		// redirect a lookup by full destination hash.
		bool FindI2CPBlindingInfoByDestinationHashInStore (
			I2CPBlindingStore & store, const i2p::data::IdentHash & hash, I2CPBlindingInfo & info)
		{
			std::lock_guard lock (store.mutex);
			PruneBlindingInfos (i2p::util::GetMillisecondsSinceEpoch (), store);
			for (const auto & item : store.entries)
			{
				const auto & entry = item.second.info;
				if (entry.identity && entry.identity->GetIdentHash () == hash)
				{
					info = entry;
					return true;
				}
			}
			return false;
		}

		uint64_t BlindingExpirationMillisecondsToSeconds (uint64_t milliseconds) noexcept
		{
			if (!milliseconds) return 0;
			return milliseconds / 1000 + (milliseconds % 1000 ? 1 : 0);
		}

		uint64_t BlindingExpirationSecondsToMilliseconds (uint64_t seconds) noexcept
		{
			if (seconds > std::numeric_limits<uint64_t>::max () / 1000) return std::numeric_limits<uint64_t>::max ();
			return seconds * 1000;
		}

		bool ConvertBlindingCacheEntry (const i2p::data::BlindCacheEntry & entry, I2CPBlindingInfo & info)
		{
			I2CPBlindingInfo converted;
			converted.endpointType = entry.destination ? eI2CPBlindingEndpointDestination : eI2CPBlindingEndpointKey;
			converted.identity = entry.destination;
			converted.blindType = entry.blindedSigType;
			if (converted.blindType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return false;
			converted.signingKeyType = entry.unblindedKey.type;
			converted.signingKey.assign (entry.unblindedKey.publicKey.begin (), entry.unblindedKey.publicKey.end ());
			if (entry.authType == i2p::data::BLIND_CACHE_AUTH_DH)
				converted.authType = eI2CPBlindingAuthDH;
			else if (entry.authType == i2p::data::BLIND_CACHE_AUTH_PSK)
				converted.authType = eI2CPBlindingAuthPSK;
			else if (entry.authType == i2p::data::BLIND_CACHE_AUTH_NONE)
				converted.authType = eI2CPBlindingAuthNone;
			else
				return false;
			if (converted.authType != eI2CPBlindingAuthNone)
			{
				if (entry.authKey.size () != i2p::data::BLIND_CACHE_AUTH_KEY_LENGTH) return false;
				converted.authPrivateKey.assign (entry.authKey.begin (), entry.authKey.end ());
			}
			else if (!entry.authKey.empty ())
				return false;
			if ((!entry.secretRequired && !entry.secret.empty ())
				|| (entry.secretRequired && entry.secret.size () > i2p::data::MAX_BLINDING_SECRET_LENGTH))
				return false;
			converted.hasSecret = entry.secretRequired;
			if (!entry.secret.empty ()) converted.secret.assign (entry.secret.as_string_view ());
			converted.expiration = BlindingExpirationSecondsToMilliseconds (entry.expiration);
			info = std::move (converted);
			return true;
		}

		// Build a core blind-cache update from the I2CP record. The wire
		// blinded type is preserved; unsupported types are rejected by
		// the cache and install no entry.
		bool MakeBlindingInfoUpdate (const I2CPBlindingInfo & info,
			const std::shared_ptr<const i2p::data::IdentityEx> & destination, i2p::data::BlindCacheUpdate & update)
		{
			if ((info.signingKeyType != i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
					&& info.signingKeyType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				|| info.signingKey.size () != i2p::data::BLIND_CACHE_SIGNING_KEY_LENGTH)
				return false;
			update = i2p::data::BlindCacheUpdate { };
			update.unblindedKey.type = info.signingKeyType;
			memcpy (
				update.unblindedKey.publicKey.data (), info.signingKey.data (), update.unblindedKey.publicKey.size ());
			update.blindedSigType = info.blindType;
			update.destination = destination;
			update.secretRequired = info.hasSecret;
			if (info.hasSecret)
			{
				if (info.secret.size () > i2p::data::MAX_BLINDING_SECRET_LENGTH) return false;
				if (!info.secret.empty ()) update.secret.assign (info.secret);
			}
			else if (!info.secret.empty ())
				return false;
			if (info.authType == eI2CPBlindingAuthDH)
				update.authType = i2p::data::BLIND_CACHE_AUTH_DH;
			else if (info.authType == eI2CPBlindingAuthPSK)
				update.authType = i2p::data::BLIND_CACHE_AUTH_PSK;
			else if (info.authType == eI2CPBlindingAuthNone)
			{
				if (!info.authPrivateKey.empty ()) return false;
				update.authType = i2p::data::BLIND_CACHE_AUTH_NONE;
			}
			else
				return false;
			if (update.authType != i2p::data::BLIND_CACHE_AUTH_NONE)
			{
				if (info.authPrivateKey.size () != i2p::data::BLIND_CACHE_AUTH_KEY_LENGTH) return false;
				update.authKey.assign (info.authPrivateKey.data (), info.authPrivateKey.size ());
			}
			update.date = 0;
			update.expiration = BlindingExpirationMillisecondsToSeconds (info.expiration);
			return true;
		}

		bool ValidateI2CPBlindingInfoForStorage (const I2CPBlindingInfo & info)
		{
			if (info.signingKey.empty ()) return false;
			if (info.blindType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return false;
			if ((info.signingKeyType != i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
					&& info.signingKeyType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				|| info.signingKey.size () != i2p::data::BLIND_CACHE_SIGNING_KEY_LENGTH)
				return false;
			if (!info.hasSecret && !info.secret.empty ()) return false;
			if (info.hasSecret && info.secret.size () > i2p::data::MAX_BLINDING_SECRET_LENGTH) return false;
			switch (info.authType)
			{
			case eI2CPBlindingAuthNone: return info.authPrivateKey.empty ();
			case eI2CPBlindingAuthDH:
			case eI2CPBlindingAuthPSK: return info.authPrivateKey.size () == i2p::data::BLIND_CACHE_AUTH_KEY_LENGTH;
			default: return false;
			}
		}
	} // namespace

	void I2CPBlindingInfo::WipeSecrets () noexcept
	{
		if (!authPrivateKey.empty ())
		{
			OPENSSL_cleanse (authPrivateKey.data (), authPrivateKey.size ());
			authPrivateKey.clear ();
		}
		if (!secret.empty ())
		{
			OPENSSL_cleanse (secret.data (), secret.size ());
			secret.clear ();
		}
	}

	I2CPBlindingInfo::~I2CPBlindingInfo ()
	{
		WipeSecrets ();
	}

	I2CPBlindingInfo & I2CPBlindingInfo::operator= (const I2CPBlindingInfo & other)
	{
		if (this == &other) return *this;
		WipeSecrets ();
		endpointType = other.endpointType;
		identity = other.identity;
		blindType = other.blindType;
		signingKeyType = other.signingKeyType;
		signingKey = other.signingKey;
		authType = other.authType;
		authPrivateKey = other.authPrivateKey;
		secret = other.secret;
		hasSecret = other.hasSecret;
		expiration = other.expiration;
		host = other.host;
		return *this;
	}

	I2CPBlindingInfo & I2CPBlindingInfo::operator= (I2CPBlindingInfo && other) noexcept
	{
		if (this == &other) return *this;
		WipeSecrets ();
		endpointType = other.endpointType;
		identity = std::move (other.identity);
		blindType = other.blindType;
		signingKeyType = other.signingKeyType;
		signingKey = std::move (other.signingKey);
		authType = other.authType;
		authPrivateKey = std::move (other.authPrivateKey);
		secret = std::move (other.secret);
		hasSecret = other.hasSecret;
		expiration = other.expiration;
		host = std::move (other.host);
		other.WipeSecrets ();
		return *this;
	}

	I2CPDeliveryDiagnostics GetI2CPDeliveryDiagnostics () noexcept
	{
		return { reservedHints.load (std::memory_order_relaxed), reliabilityHints.load (std::memory_order_relaxed),
			ratchetTagHints.load (std::memory_order_relaxed) };
	}

	I2CPAdmissionPolicy MakeI2CPAdmissionPolicy (size_t configuredConnections, size_t configuredSessions)
	{
		I2CPAdmissionPolicy policy;
		policy.maxConnections = configuredConnections ? configuredConnections : I2CP_MAX_CONNECTIONS_DEFAULT;
		if (policy.maxConnections > I2CP_MAX_CONNECTIONS_LIMIT) policy.maxConnections = I2CP_MAX_CONNECTIONS_LIMIT;
		policy.maxSessions = configuredSessions ? configuredSessions : I2CP_MAX_SESSIONS_DEFAULT;
		if (policy.maxSessions > I2CP_MAX_SESSIONS_LIMIT) policy.maxSessions = I2CP_MAX_SESSIONS_LIMIT;
		return policy;
	}

	namespace
	{
		// Reads the optional i2cp.maxconnections / i2cp.maxsessions limits.
		// An absent option or a non-numeric value falls back to the default;
		// the hard ceiling is applied by MakeI2CPAdmissionPolicy(). The
		// option is declared as uint32_t in Config.cpp, so the value must be
		// read with the same type: boost::any_cast&lt;int&gt; on it would
		// throw.
		size_t ReadI2CPLimit (const char * name)
		{
			uint32_t configured = 0;
			if (!i2p::config::GetOption (name, configured)) return 0;
			return static_cast<size_t> (configured);
		}

		I2CPAdmissionPolicy ReadI2CPAdmissionPolicy ()
		{
			return MakeI2CPAdmissionPolicy (ReadI2CPLimit ("i2cp.maxconnections"), ReadI2CPLimit ("i2cp.maxsessions"));
		}
	} // namespace

	uint8_t GetI2CPHostReplyResultForAuth (uint8_t authType, bool hasUsableSecret)
	{
		if (hasUsableSecret) return eI2CPHostReplySuccess;
		switch (authType)
		{
		case eI2CPBlindingAuthNone: return eI2CPHostReplySuccess;
		// Java stores a 32-byte auth PrivateKey for both DH and PSK; a
		// missing usable key is KEY_REQUIRED. Secret-blinded b33 addresses
		// are checked separately from their 0x02 flag.
		case eI2CPBlindingAuthDH:
		case eI2CPBlindingAuthPSK: return eI2CPHostReplyKeyRequired;
		default: return eI2CPHostReplyFailure;
		}
	}

	uint8_t GetI2CPHostReplyResultForBlinding (
		uint8_t authType, bool requiresAuthKey, bool hasUsableAuthKey, bool requiresSecret, bool hasUsableSecret)
	{
		if (authType != eI2CPBlindingAuthNone && authType != eI2CPBlindingAuthDH && authType != eI2CPBlindingAuthPSK)
			return eI2CPHostReplyFailure;
		if (authType == eI2CPBlindingAuthDH || authType == eI2CPBlindingAuthPSK) requiresAuthKey = true;
		const bool missingAuth = requiresAuthKey && !hasUsableAuthKey;
		const bool missingSecret = requiresSecret && !hasUsableSecret;
		if (missingAuth && missingSecret) return eI2CPHostReplySecretAndKeyRequired;
		if (missingAuth) return eI2CPHostReplyKeyRequired;
		if (missingSecret) return eI2CPHostReplySecretRequired;
		return eI2CPHostReplySuccess;
	}

	std::vector<uint8_t> BuildI2CPHostReplyPayload (uint32_t requestID, uint16_t sessionID,
		std::shared_ptr<const i2p::data::IdentityEx> identity, const std::vector<uint8_t> & options, uint8_t result)
	{
		// A failure reply never carries an identity: HostReplyMessage writes
		// only sessionId, requestId and the result code in that case.
		if (result != eI2CPHostReplySuccess) identity = nullptr;
		std::vector<uint8_t> buf;
		if (identity)
		{
			const size_t identityLen = identity->GetFullLen ();
			buf.resize (identityLen + 7 + options.size ());
			htobe16buf (buf.data (), sessionID);
			htobe32buf (buf.data () + 2, requestID);
			buf[6] = eI2CPHostReplySuccess;
			identity->ToBuffer (buf.data () + 7, identityLen);
			if (!options.empty ()) memcpy (buf.data () + 7 + identityLen, options.data (), options.size ());
		}
		else
		{
			buf.resize (7);
			htobe16buf (buf.data (), sessionID);
			htobe32buf (buf.data () + 2, requestID);
			// An identity-less reply without an explicit result still reports
			// the generic failure, matching the previous behaviour.
			buf[6] = result != eI2CPHostReplySuccess ? result : (uint8_t)eI2CPHostReplyFailure;
		}
		return buf;
	}

	bool ParseI2CPSendMessage (const uint8_t * buf, size_t len, bool withExpiration, I2CPSendMessageRequest & request)
	{
		request = I2CPSendMessageRequest { };
		if (!buf || len < 2) return false;
		request.sessionID = bufbe16toh (buf);
		size_t offset = 2;
		// GetIdentityBufferLen() rejects a truncated or reserved identity
		// without trusting the advertised length field.
		const size_t identSize = i2p::data::GetIdentityBufferLen (buf + offset, len - offset);
		if (!identSize || identSize > len - offset) return false;
		request.identity = buf + offset;
		request.identityLen = identSize;
		offset += identSize;
		if (len - offset < 4) return false;
		const uint32_t payloadLen = bufbe32toh (buf + offset);
		offset += 4;
		// Subtraction form: a hostile 32-bit length must not wrap the offset.
		if ((size_t)payloadLen > len - offset) return false;
		// A zero-length payload keeps a valid (non-null) pointer: the send
		// path distinguishes "no payload buffer" from "empty payload".
		request.payload = buf + offset;
		request.payloadLen = payloadLen;
		offset += payloadLen;
		// nonce, plus the expires form's flags(2) and expiration(6)
		const size_t trailer = withExpiration ? 4 + 2 + 6 : 4;
		if (len - offset < trailer) return false;
		request.nonce = bufbe32toh (buf + offset);
		request.hasNonce = true;
		offset += 4;
		if (withExpiration)
		{
			request.flags = bufbe16toh (buf + offset);
			offset += 2;
			// 48-bit milliseconds-since-epoch; 0 means "does not expire".
			uint64_t expiration = 0;
			for (int i = 0; i < 6; i++) expiration = (expiration << 8) | buf[offset + i];
			request.expiration = expiration;
			offset += 6;
		}
		// Java's readMessage() rejects a payload size that does not exactly
		// fill the message, so trailing bytes are malformed rather than
		// ignored.
		return offset == len;
	}

	bool AppendI2CPDataPayload (I2NPMessage & message, const uint8_t * payload, size_t len)
	{
		if (!payload || !message.buf || message.offset > message.len || message.len > message.maxLen
			|| message.maxLen > I2NP_MAX_MESSAGE_SIZE || message.len - message.offset != I2NP_HEADER_SIZE)
			return false;
		constexpr size_t prefix = sizeof (uint32_t);
		const size_t remaining = message.maxLen - message.len;
		if (remaining < prefix || len > remaining - prefix || len > std::numeric_limits<uint16_t>::max () - prefix)
			return false;
		auto * output = message.GetPayload ();
		htobe32buf (output, static_cast<uint32_t> (len));
		if (len) memcpy (output + prefix, payload, len);
		message.len += prefix + len;
		return true;
	}

	std::shared_ptr<i2p::stream::SendBuffer> CreateI2CPMessageFrame (
		uint8_t type, const uint8_t * payload, size_t len, size_t prefixLength)
	{
		constexpr size_t bodyCapacity = I2CP_MAX_MESSAGE_LENGTH - I2CP_HEADER_SIZE;
		if ((!payload && len) || prefixLength > bodyCapacity || len > bodyCapacity - prefixLength) return nullptr;
		const size_t bodyLength = prefixLength + len;
		auto frame = std::make_shared<i2p::stream::SendBuffer> (I2CP_HEADER_SIZE + bodyLength);
		htobe32buf (frame->buf + I2CP_HEADER_LENGTH_OFFSET, static_cast<uint32_t> (bodyLength));
		frame->buf[I2CP_HEADER_TYPE_OFFSET] = type;
		if (prefixLength) memset (frame->buf + I2CP_HEADER_SIZE, 0, prefixLength);
		if (len) memcpy (frame->buf + I2CP_HEADER_SIZE + prefixLength, payload, len);
		return frame;
	}

	I2CPSendMessageCheck CheckI2CPSendMessage (
		const I2CPSendMessageRequest & request, uint16_t ownSessionID, bool hasDestination, uint64_t nowMilliseconds)
	{
		if (request.sessionID != ownSessionID) return I2CPSendMessageCheck::BadSession;
		if (!hasDestination) return I2CPSendMessageCheck::BadSession;
		if (!request.hasNonce || !request.identity || !request.identityLen) return I2CPSendMessageCheck::BadMessage;
		if (!request.payloadLen || !request.payload) return I2CPSendMessageCheck::BadMessage;
		// Only SEND MESSAGE EXPIRES carries flags. Java's defined bits are
		// low nibble tags, next nibble threshold, 0x0100 no-leaseset and
		// 0x0200/0x0400 reliability. Reliability hints are ignored for
		// status behavior (session reliability is authoritative); other
		// reserved bits are invalid options.
		if ((request.flags & 0xf800) != 0) return I2CPSendMessageCheck::BadOptions;
		// Java accepts values below 24 hours as a relative interval for
		// compatibility with older clients; a timestamp (or an interval
		// whose exact deadline is computed by FromEpoch) is checked here
		// only when it is clearly in the past.
		if (request.expiration >= I2CPSendPolicy::RelativeExpirationLimit && request.expiration <= nowMilliseconds)
			return I2CPSendMessageCheck::Expired;
		return I2CPSendMessageCheck::Ok;
	}

	I2CPHostLookupParse ParseI2CPHostLookupMessage (const uint8_t * buf, size_t len, I2CPHostLookupRequest & request)
	{
		request = I2CPHostLookupRequest { };
		if (!buf || len < 11) return I2CPHostLookupParse::Malformed;
		request.sessionID = bufbe16toh (buf);
		request.requestID = bufbe32toh (buf + 2);
		request.timeout = bufbe32toh (buf + 6);
		request.lookupType = buf[10];
		request.requestOptions = request.lookupType >= 2 && request.lookupType <= 4;
		switch (request.lookupType)
		{
		case 0: // hash
		case 2: // hash + LS2 options
			if (len != 11 + 32) return I2CPHostLookupParse::Malformed;
			request.hash = i2p::data::IdentHash (buf + 11);
			request.hasHash = true;
			return I2CPHostLookupParse::Ok;
		case 1: // address
		case 3: // address + LS2 options
		{
			// DataHelper.readString() uses a 1-byte length; reject
			// truncation, trailing bytes and an empty name instead of
			// clamping.
			if (len < 12) return I2CPHostLookupParse::Malformed;
			const uint8_t nameLen = buf[11];
			if (!nameLen || len != 12 + static_cast<size_t> (nameLen)) return I2CPHostLookupParse::Malformed;
			request.hasHost = true;
			request.host = std::string_view (reinterpret_cast<const char *> (buf + 12), nameLen);
			return I2CPHostLookupParse::Ok;
		}
		case 4: // Destination + LS2 options
		{
			i2p::data::IdentityEx identity;
			const size_t identityLen = identity.FromBuffer (buf + 11, len - 11);
			if (!identityLen || identityLen != len - 11 || !identity.IsValid ()
				|| identity.GetFullLen () != identityLen)
				return I2CPHostLookupParse::Malformed;
			request.hash = identity.GetIdentHash ();
			request.hasHash = true;
			request.identity = buf + 11;
			request.identityLen = identityLen;
			return I2CPHostLookupParse::Ok;
		}
		default: return I2CPHostLookupParse::Unsupported;
		}
	}

	uint64_t GetI2CPHostLookupTimeoutMilliseconds (uint32_t requestTimeout)
	{
		constexpr uint64_t DEFAULT_HOST_LOOKUP_TIMEOUT = 15000;
		if (!requestTimeout) return DEFAULT_HOST_LOOKUP_TIMEOUT;
		uint64_t timeout = requestTimeout;
		if (timeout > 1500) timeout -= 500;
		return timeout;
	}

	I2CPBlindingInfoResult ParseI2CPBlindingInfoMessage (
		const uint8_t * buf, size_t len, I2CPBlindingInfo & info, std::string & error)
	{
		error.clear ();
		info = I2CPBlindingInfo { };
		auto fail = [&info, &error] (I2CPBlindingInfoResult result, std::string_view message)
		{
			error.assign (message.data (), message.size ());
			info = I2CPBlindingInfo { };
			return result;
		};
		constexpr uint8_t FLAG_AUTH = 0x0f;
		constexpr uint8_t FLAG_SECRET = 0x10;
		// sessionId(2), flags(1), endpointType(1), blindType(2), expiration
		// seconds(4), endpoint, optional 32-byte auth private key, optional
		// 1-byte length secret.
		if (!buf || len < 10) return fail (eI2CPBlindingInfoMalformed, "message is too short");
		size_t offset = 2; // sessionId is validated by the caller
		const uint8_t flags = buf[offset++];
		if (flags & 0xe0) return fail (eI2CPBlindingInfoMalformed, "unsupported flags");
		const uint8_t authType = flags & FLAG_AUTH;
		// Java BlindData accepts only AUTH_NONE (0), AUTH_DH (1) and
		// AUTH_PSK (3). Value 2 and values above 3 are corrupt flags, not
		// an unknown scheme to ignore.
		if (authType != eI2CPBlindingAuthNone && authType != eI2CPBlindingAuthDH && authType != eI2CPBlindingAuthPSK)
			return fail (eI2CPBlindingInfoMalformed, "bad auth type");
		info.authType = authType;
		const uint8_t endpointType = buf[offset++];
		if (endpointType > eI2CPBlindingEndpointKey) return fail (eI2CPBlindingInfoMalformed, "bad endpoint type");
		info.endpointType = endpointType;
		const uint16_t blindType = bufbe16toh (buf + offset);
		offset += 2;
		{
			std::unique_ptr<i2p::crypto::Verifier> verifier (
				i2p::data::IdentityEx::CreateVerifier ((i2p::data::SigningKeyType)blindType));
			if (!verifier) return fail (eI2CPBlindingInfoUnsupported, "unsupported blind type");
		}
		info.blindType = (i2p::data::SigningKeyType)blindType;
		if (len - offset < 4) return fail (eI2CPBlindingInfoMalformed, "message is truncated");
		// seconds on the wire, milliseconds in the registry; 0 = never.
		info.expiration = (uint64_t)bufbe32toh (buf + offset) * 1000;
		offset += 4;

		switch (endpointType)
		{
		case eI2CPBlindingEndpointHash:
			if (len - offset < 32) return fail (eI2CPBlindingInfoMalformed, "hash is truncated");
			offset += 32;
			break;
		case eI2CPBlindingEndpointHost:
		{
			if (len - offset < 1) return fail (eI2CPBlindingInfoMalformed, "host is truncated");
			const uint8_t hostLen = buf[offset++];
			if (!hostLen || len - offset < hostLen) return fail (eI2CPBlindingInfoMalformed, "host is malformed");
			info.host.assign ((const char *)buf + offset, hostLen);
			offset += hostLen;
			break;
		}
		case eI2CPBlindingEndpointDestination:
		{
			auto identity = std::make_shared<i2p::data::IdentityEx> ();
			const size_t identityLen = identity->FromBuffer (buf + offset, len - offset);
			if (!identityLen || identityLen > len - offset)
				return fail (eI2CPBlindingInfoMalformed, "destination is malformed");
			const auto * key = identity->GetSigningPublicKeyBuffer ();
			const auto keyLen = identity->GetSigningPublicKeyLen ();
			if (!key || !keyLen) return fail (eI2CPBlindingInfoMalformed, "destination has no signing public key");
			info.identity = identity;
			info.signingKeyType = identity->GetSigningKeyType ();
			info.signingKey.assign (key, key + keyLen);
			offset += identityLen;
			break;
		}
		case eI2CPBlindingEndpointKey:
		{
			if (len - offset < 2) return fail (eI2CPBlindingInfoMalformed, "key type is truncated");
			const uint16_t keyType = bufbe16toh (buf + offset);
			offset += 2;
			std::unique_ptr<i2p::crypto::Verifier> verifier (
				i2p::data::IdentityEx::CreateVerifier ((i2p::data::SigningKeyType)keyType));
			if (!verifier) return fail (eI2CPBlindingInfoUnsupported, "unsupported endpoint key type");
			const auto keyLen = verifier->GetPublicKeyLen ();
			if (!keyLen || len - offset < keyLen) return fail (eI2CPBlindingInfoMalformed, "key is truncated");
			info.signingKeyType = (i2p::data::SigningKeyType)keyType;
			info.signingKey.assign (buf + offset, buf + offset + keyLen);
			offset += keyLen;
			break;
		}
		default: return fail (eI2CPBlindingInfoMalformed, "bad endpoint type");
		}

		// Java reads the 32-byte auth private key for both DH and PSK and
		// rejects a missing key; the secret string is separate blinding
		// material (FLAG_SECRET), never the PSK auth key.
		if (authType == eI2CPBlindingAuthDH || authType == eI2CPBlindingAuthPSK)
		{
			if (len - offset < 32) return fail (eI2CPBlindingInfoMalformed, "auth key is truncated");
			info.authPrivateKey.assign (buf + offset, buf + offset + 32);
			offset += 32;
		}
		if (flags & FLAG_SECRET)
		{
			if (len - offset < 1) return fail (eI2CPBlindingInfoMalformed, "secret is truncated");
			const uint8_t secretLen = buf[offset++];
			if (len - offset < secretLen) return fail (eI2CPBlindingInfoMalformed, "secret is malformed");
			info.secret.assign ((const char *)buf + offset, secretLen);
			info.hasSecret = true;
			offset += secretLen;
		}
		if (offset != len) return fail (eI2CPBlindingInfoMalformed, "message has trailing bytes");
		return eI2CPBlindingInfoOk;
	}

	static void StoreI2CPBlindingInfo (I2CPBlindingInfo info, I2CPBlindingStore & store)
	{
		if (info.signingKey.empty ()) return;
		if (info.identity)
		{
			const auto * identityKey = info.identity->GetSigningPublicKeyBuffer ();
			const auto identityKeyLen = info.identity->GetSigningPublicKeyLen ();
			if (!identityKey || identityKeyLen != info.signingKey.size ()
				|| info.identity->GetSigningKeyType () != info.signingKeyType
				|| CRYPTO_memcmp (identityKey, info.signingKey.data (), identityKeyLen) != 0)
			{
				// Java BlindData.setDestination rejects a mismatched SPK.
				LogPrint (eLogWarning, "I2CP: BlindingInfo identity does not match signing key");
				return;
			}
		}
		if (!ValidateI2CPBlindingInfoForStorage (info)) return;
		auto key = MakeBlindingInfoKey (info.signingKeyType, info.signingKey.data (), info.signingKey.size ());
		std::shared_ptr<const i2p::data::BlindAuthorization> authorization;
		if (info.hasSecret || info.authType != eI2CPBlindingAuthNone)
			authorization = std::make_shared<const i2p::data::BlindAuthorization> ();
		const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
		std::lock_guard lock (store.mutex);
		PruneBlindingInfos (now, store, &key);
		auto it = store.entries.find (key);
		if (it == store.entries.end ())
		{
			store.entries.emplace (std::move (key),
				I2CPBlindingStore::Entry { std::move (info), now, std::move (authorization) });
			return;
		}
		auto & existing = it->second;
		if (info.identity && existing.info.identity
			&& info.identity->GetIdentHash () != existing.info.identity->GetIdentHash ()) return;
		// A record without auth material only updates the lifetime of an
		// existing entry, matching Java handleBlindingInfo. A non-empty new
		// key or FLAG_SECRET value replaces the record and carries its own
		// expiration, so a revocation cannot retain the old later expiry.
		const bool keyChanged = !info.authPrivateKey.empty ()
			&& (info.authType != existing.info.authType || info.authPrivateKey.size () != existing.info.authPrivateKey.size ()
				|| CRYPTO_memcmp (info.authPrivateKey.data (), existing.info.authPrivateKey.data (), info.authPrivateKey.size ()));
		const bool secretChanged = info.hasSecret && (!existing.info.hasSecret
			|| info.secret.size () != existing.info.secret.size ()
			|| (!info.secret.empty () && CRYPTO_memcmp (info.secret.data (), existing.info.secret.data (), info.secret.size ())));
		if (!keyChanged && !secretChanged)
		{
			// A destination-only record attaches the cached identity
			// without dropping existing secret/auth material.
			bool changed = false;
			if (info.identity && !existing.info.identity)
			{
				existing.info.identity = info.identity;
				changed = true;
			}
			// Expiration 0 on the wire means never/unspecified. Keep an
			// existing finite lifetime in that case; a nonzero announced
			// expiration is authoritative and may shorten a revoked
			// registration as well as extend it.
			if (info.expiration && info.expiration != existing.info.expiration)
			{
				existing.info.expiration = info.expiration;
				changed = true;
			}
			if (changed) existing.updated = now;
			return;
		}
		if (!info.identity) info.identity = existing.info.identity;
		existing = I2CPBlindingStore::Entry { std::move (info), now, std::move (authorization) };
	}

	void StoreI2CPBlindingInfo (I2CPBlindingInfo info)
	{
		if (info.signingKey.empty ()) return;
		if (info.identity)
		{
			const auto * identityKey = info.identity->GetSigningPublicKeyBuffer ();
			const auto identityKeyLen = info.identity->GetSigningPublicKeyLen ();
			if (!identityKey || identityKeyLen != info.signingKey.size ()
				|| info.identity->GetSigningKeyType () != info.signingKeyType
				|| CRYPTO_memcmp (identityKey, info.signingKey.data (), identityKeyLen) != 0)
			{
				// Java BlindData.setDestination rejects a mismatched SPK.
				LogPrint (eLogWarning, "I2CP: BlindingInfo identity does not match signing key");
				return;
			}
		}
		if (!ValidateI2CPBlindingInfoForStorage (info)) return;
		const auto existing = i2p::data::netdb.FindBlindingInfoBySigningKey (
			info.signingKeyType, std::span<const uint8_t> (info.signingKey.data (), info.signingKey.size ()));
		if (!existing)
		{
			i2p::data::BlindCacheUpdate update;
			if (!MakeBlindingInfoUpdate (info, info.identity, update)) return;
			(void)i2p::data::netdb.AddBlindingInfo (update);
			return;
		}
		// Preserve the registered update rules: unchanged material only
		// changes a nonzero expiration; new auth/secret material replaces
		// the record and its own expiration (including zero), while a
		// destination-less update keeps the existing destination identity.
		const bool authChanged = !info.authPrivateKey.empty ()
			&& (info.authType != existing->authType || existing->authKey.size () != info.authPrivateKey.size ()
				|| CRYPTO_memcmp (existing->authKey.data (), info.authPrivateKey.data (), info.authPrivateKey.size ()));
		const bool secretChanged = info.hasSecret
			&& (!existing->secretRequired || existing->secret.size () != info.secret.size ()
				|| (!info.secret.empty () && CRYPTO_memcmp (existing->secret.data (), info.secret.data (), info.secret.size ())));
		const bool destinationChanged = info.identity && !existing->destination;
		if (!authChanged && !secretChanged)
		{
			const uint64_t expiration
				= info.expiration ? BlindingExpirationMillisecondsToSeconds (info.expiration) : existing->expiration;
			if (!destinationChanged && expiration == existing->expiration) return;
			i2p::data::BlindCacheUpdate update;
			update.unblindedKey = existing->unblindedKey;
			update.blindedSigType = existing->blindedSigType;
			update.destination = destinationChanged ? info.identity : existing->destination;
			update.secret = existing->secret;
			update.secretRequired = existing->secretRequired;
			update.authType = existing->authType;
			update.authKey = existing->authKey;
			update.date = 0;
			update.expiration = expiration;
			(void)i2p::data::netdb.AddBlindingInfo (update);
			return;
		}
		auto destination = info.identity ? info.identity : existing->destination;
		i2p::data::BlindCacheUpdate update;
		if (!MakeBlindingInfoUpdate (info, destination, update)) return;
		(void)i2p::data::netdb.AddBlindingInfo (update);
	}

	bool FindI2CPBlindingInfoBySigningKey (
		i2p::data::SigningKeyType keyType, const uint8_t * key, size_t keyLen, I2CPBlindingInfo & info)
	{
		if (!key || !keyLen) return false;
		auto entry = i2p::data::netdb.FindBlindingInfoBySigningKey (keyType, std::span<const uint8_t> (key, keyLen));
		if (!entry) return false;
		return ConvertBlindingCacheEntry (*entry, info);
	}

	static bool FindI2CPBlindingInfoByBlindedKey (
		const i2p::data::BlindedPublicKey & blinded, I2CPBlindingInfo & info, I2CPBlindingStore & store)
	{
		if (!blinded.IsValid () || !blinded.GetPublicKeyLen ()) return false;
		// Proposal 149 carries the original signing key in b33.
		// The daily blinded key is used only for the store lookup.
		auto key = MakeBlindingInfoKey (blinded.GetSigType (), blinded.GetPublicKey (), blinded.GetPublicKeyLen ());
		std::lock_guard lock (store.mutex);
		PruneBlindingInfos (i2p::util::GetMillisecondsSinceEpoch (), store);
		auto it = store.entries.find (key);
		if (it == store.entries.end ()) return false;
		info = it->second.info;
		return true;
	}

	bool FindI2CPBlindingInfoByBlindedKey (const i2p::data::BlindedPublicKey & blinded, I2CPBlindingInfo & info)
	{
		if (!blinded.IsValid () || !blinded.GetPublicKeyLen ()) return false;
		// Proposal 149 carries the original unblinded signing key in b33.
		return FindI2CPBlindingInfoBySigningKey (
			blinded.GetSigType (), blinded.GetPublicKey (), blinded.GetPublicKeyLen (), info);
	}

	std::vector<uint8_t> GetI2CPBlindingAuthSecret (const I2CPBlindingInfo & info)
	{
		// LeaseSet2::ExtractClientAuthData() consumes exactly 32 bytes: the
		// per-client DH private key or PSK authPrivateKey. Java's
		// BlindingInfoMessage carries that key for both AUTH_DH and
		// AUTH_PSK; the secret string is separate blinding material.
		static constexpr size_t SECRET_LEN = 32;
		switch (info.authType)
		{
		case eI2CPBlindingAuthDH:
		case eI2CPBlindingAuthPSK:
			if (info.authPrivateKey.size () == SECRET_LEN) return info.authPrivateKey;
			return { };
		default: return { };
		}
	}

	namespace
	{
		void CopyI2CPBlindingAuthSecret (const I2CPBlindingInfo & info, SecureBytes & secret)
		{
			static constexpr size_t SECRET_LEN = 32;
			secret.clear ();
			if ((info.authType == eI2CPBlindingAuthDH || info.authType == eI2CPBlindingAuthPSK)
				&& info.authPrivateKey.size () == SECRET_LEN)
				secret.assign (info.authPrivateKey.data (), SECRET_LEN);
		}
	} // namespace

	size_t GetI2CPBlindingInfoCount ()
	{
		return i2p::data::netdb.GetBlindingInfoCount ();
	}

	void ClearI2CPBlindingInfos ()
	{
		i2p::data::netdb.ClearBlindingInfos ();
	}

	I2CPDestination::I2CPDestination (boost::asio::io_context & service, std::shared_ptr<I2CPSession> owner,
		std::shared_ptr<const i2p::data::IdentityEx> identity, bool isPublic, bool isSameThread,
		const i2p::util::Mapping & params)
		: LeaseSetDestination (service, isPublic, &params)
		, m_Owner (owner)
		, m_Identity (identity)
		, m_IsSameThread (isSameThread)
		, m_LeaseSetCreationTimer (service)
		, m_LeaseSetRetryTimer (service)
		, m_ReadinessCheckTimer (service)
		, m_DeliveryGeneration (nextDeliveryGeneration.fetch_add (1, std::memory_order_relaxed) + 1)
		, m_DeliveryTimer (service)
	{
		// The owner thread has authenticated the connection before
		// constructing either its primary or a child destination.
		if (owner && owner->m_Principal)
			m_ConnectionBlinding = [weak = std::weak_ptr (owner->m_BlindingStore)]
				(i2p::data::SigningKeyType type, std::span<const uint8_t> key,
					std::optional<i2p::data::BlindCacheEntry> & result)
			{
				const auto store = weak.lock ();
				if (!store || key.size () != i2p::data::BLIND_CACHE_SIGNING_KEY_LENGTH) return false;
				auto index = MakeBlindingInfoKey (type, key.data (), key.size ());
				std::lock_guard lock (store->mutex);
				PruneBlindingInfos (i2p::util::GetMillisecondsSinceEpoch (), *store);
				const auto it = store->entries.find (index);
				if (it == store->entries.end ()) return true;
				// Return a short-lived, wiping snapshot. The lookup and any
				// decrypted record retain only the registration's identity.
				const auto & info = it->second.info;
				auto & entry = result.emplace ();
				entry.unblindedKey.type = type;
				std::copy (key.begin (), key.end (), entry.unblindedKey.publicKey.begin ());
				entry.destination = info.identity;
				if (info.identity) entry.destinationHash = info.identity->GetIdentHash ();
				entry.authType = info.authType;
				entry.secretRequired = info.hasSecret;
				if (info.hasSecret) entry.secret.assign (info.secret);
				if (!info.authPrivateKey.empty ())
					entry.authKey.assign (info.authPrivateKey.data (), info.authPrivateKey.size ());
				entry.authorization = it->second.authorization;
				return true;
			};
		// The router must be able to open the client's encrypted record
		// before publishing it. Java includes the session key as a recipient.
		if (IsPerClientAuth () && !m_LeaseSetPrivKey)
			throw std::invalid_argument ("Missing LeaseSet verification key");
		if (IsEncryptedLeaseSet () && (!m_Identity
				|| (m_Identity->GetSigningKeyType () != i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519
					&& m_Identity->GetSigningKeyType () != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)))
			throw std::invalid_argument ("Unsupported encrypted LeaseSet signing type");
		// ClientConnectionRunner parses i2cp.leaseSetEncType once; the first
		// listed selectable type is the preferred publication key. Only the
		// installed key set is consulted for availability later, so an option
		// naming a key the client never supplied degrades to the highest
		// installed type instead of publishing a dead section.
		m_ConfiguredEncryption = ParseLeaseSetEncryptionTypes (params[I2CP_PARAM_LEASESET_ENCRYPTION_TYPE]);
		if (!m_ConfiguredEncryption.valid || (m_ConfiguredEncryption.specified && m_ConfiguredEncryption.types.empty ()))
			throw std::invalid_argument ("Invalid LeaseSet encryption types");
		// RequestLeaseSetJob selects the LS2 timestamp fudge when the
		// session option i2cp.leaseSetType is present and not "1";
		// ClientMessageEventListener forces "3" for an offline-signed
		// session without the option. Match that raw-option rule.
		const auto leaseSetType = params[I2CP_PARAM_LEASESET_TYPE];
		const bool hasOfflineSignature = !params["i2cp.leaseSetOfflineExpiration"].empty ()
			|| !params["i2cp.leaseSetTransientPublicKey"].empty () || !params["i2cp.leaseSetOfflineSignature"].empty ();
		m_LeaseSetRequestMappingIsLS2
			= (!leaseSetType.empty () && leaseSetType != "1") || (leaseSetType.empty () && hasOfflineSignature);
	}

	bool I2CPDestination::MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure) const
	{
		if (!LeaseSetDestination::MatchesLeaseSetPolicy (params, reconfigure)) return false;
		if (!params.Contains (I2CP_PARAM_LEASESET_ENCRYPTION_TYPE)) return true;
		const auto requested = ParseLeaseSetEncryptionTypes (params[I2CP_PARAM_LEASESET_ENCRYPTION_TYPE]);
		return requested.valid && requested.specified == m_ConfiguredEncryption.specified
			&& requested.preferred == m_ConfiguredEncryption.preferred && requested.types == m_ConfiguredEncryption.types;
	}

	I2CPDestination::~I2CPDestination ()
	{
		ClearDeliveryState ();
		ClearLeaseSetRequestState ();
		std::map<i2p::data::CryptoKeyType, std::shared_ptr<i2p::crypto::LocalEncryptionKey>> keys;
		{
			std::lock_guard lock (m_EncryptionKeysMutex);
			keys.swap (m_EncryptionKeys);
		}
		for (auto & entry : keys)
			if (entry.second) entry.second->priv.clear ();
	}

	void I2CPDestination::Start ()
	{
		// A restarted destination begins with no prior request receipt
		// state; Stop() leaves the request gate closed between runs.
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			m_LeaseSetRequestStopped = false;
			m_PendingLeaseSetRequest.reset ();
			m_ConsecutiveLeaseSetFailures = 0;
			++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = false;
		}
		LeaseSetDestination::Start ();
	}

	void I2CPDestination::Stop ()
	{
		ClearDeliveryState ();
		ClearLeaseSetRequestState ();
		m_ReadinessCheckTimer.cancel ();
		LeaseSetDestination::Stop ();
		ResetOwner ();
	}

	void I2CPDestination::ClearLeaseSetRequestState ()
	{
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			m_LeaseSetRequestStopped = true;
			m_PendingLeaseSetRequest.reset ();
			m_ConsecutiveLeaseSetFailures = 0;
			++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = false;
		}
		m_LeaseSetCreationTimer.cancel ();
		m_LeaseSetRetryTimer.cancel ();
	}

	void I2CPDestination::ClearDeliveryState ()
	{
		m_DeliveryStopped.store (true, std::memory_order_release);
		{
			std::lock_guard lock (m_DeliveryMutex);
			++m_DeliveryGeneration;
			m_PendingDeliveries.clear ();
			m_PendingDeliveryNonces.clear ();
			m_DeliveryTimerSerial.fetch_add (1, std::memory_order_relaxed);
		}
		try
		{
			m_DeliveryTimer.cancel ();
		}
		catch (...)
		{
		}
	}

	bool I2CPDestination::GenerateDeliveryToken (uint32_t & token)
	{
		token = 0;
		for (int attempt = 0; attempt < 32; ++attempt)
		{
			uint32_t candidate = 0;
			if (RAND_bytes (reinterpret_cast<uint8_t *> (&candidate), sizeof (candidate)) != 1) return false;
			if (!candidate) continue;
			if (IsPublicationTokenReserved (candidate) || HasDeliveryStatusToken (candidate)) continue;
			token = candidate;
			return true;
		}
		return false;
	}

	bool I2CPDestination::BeginDelivery (
		uint32_t nonce, I2CPSendPolicy policy, uint32_t & token, I2CPMessageStatus & failure)
	{
		token = 0;
		failure = eI2CPMessageStatusGuaranteedFailure;
		const auto now = I2CPSendPolicy::Clock::now ();
		if (policy.Expired (now))
		{
			failure = eI2CPMessageStatusSendFailureExpired;
			return false;
		}
		if (!GetSessionOwner ())
		{
			failure = eI2CPMessageStatusBadSession;
			return false;
		}
		auto deadline = policy.limit;
		if (deadline == I2CPSendPolicy::Clock::time_point::max ())
			deadline = now
				+ std::chrono::milliseconds (
					static_cast<std::chrono::milliseconds::rep> (I2CP_DEFAULT_DELIVERY_TIMEOUT_MS));
		else if (deadline <= now)
			deadline = now + std::chrono::milliseconds (1);
		{
			std::lock_guard lock (m_DeliveryMutex);
			if (m_DeliveryStopped.load (std::memory_order_acquire))
			{
				failure = eI2CPMessageStatusBadSession;
				return false;
			}
			const auto nonceKey = std::make_pair (m_DeliveryGeneration, nonce);
			if (m_PendingDeliveryNonces.contains (nonceKey))
			{
				failure = eI2CPMessageStatusOverflow;
				return false;
			}
			if (m_PendingDeliveries.size () >= I2CP_MAX_PENDING_DELIVERIES)
			{
				failure = eI2CPMessageStatusOverflow;
				return false;
			}
			bool allocated = false;
			for (int attempt = 0; attempt < 32; ++attempt)
			{
				if (!GenerateDeliveryToken (token))
				{
					failure = eI2CPMessageStatusRouterFailure;
					break;
				}
				if (!m_PendingDeliveries.contains (token))
				{
					allocated = true;
					break;
				}
				token = 0;
			}
			if (!allocated)
			{
				failure = eI2CPMessageStatusRouterFailure;
				token = 0;
				return false;
			}
			DeliveryEntry entry;
			entry.nonce = nonce;
			entry.generation = m_DeliveryGeneration;
			entry.deadline = deadline;
			try
			{
				m_PendingDeliveries.emplace (token, entry);
				m_PendingDeliveryNonces.emplace (nonceKey, token);
			}
			catch (...)
			{
				m_PendingDeliveries.erase (token);
				m_PendingDeliveryNonces.erase (nonceKey);
				token = 0;
				failure = eI2CPMessageStatusRouterFailure;
				return false;
			}
		}
		ArmDeliveryTimer ();
		return true;
	}

	bool I2CPDestination::MarkDeliverySent (uint32_t token)
	{
		if (!token) return false;
		std::lock_guard lock (m_DeliveryMutex);
		if (m_DeliveryStopped.load (std::memory_order_acquire)) return false;
		auto it = m_PendingDeliveries.find (token);
		if (it == m_PendingDeliveries.end () || it->second.generation != m_DeliveryGeneration) return false;
		it->second.sent = true;
		return true;
	}

	bool I2CPDestination::SettleDelivery (uint32_t token, I2CPMessageStatus status)
	{
		if (!token) return false;
		uint32_t nonce = 0;
		{
			std::lock_guard lock (m_DeliveryMutex);
			if (m_DeliveryStopped.load (std::memory_order_acquire)) return false;
			auto it = m_PendingDeliveries.find (token);
			if (it == m_PendingDeliveries.end () || it->second.generation != m_DeliveryGeneration) return false;
			// The timer and an ACK can be ready on the same executor turn.
			// The deadline decides even if the ACK callback runs first.
			if (it->second.deadline <= I2CPSendPolicy::Clock::now ())
				status = it->second.sent ? eI2CPMessageStatusBestEffortFailure : eI2CPMessageStatusSendFailureExpired;
			else if (status == eI2CPMessageStatusGuaranteedSuccess && !it->second.sent)
				return false;
			nonce = it->second.nonce;
			m_PendingDeliveryNonces.erase (std::make_pair (it->second.generation, it->second.nonce));
			m_PendingDeliveries.erase (it);
		}
		ReportDeliveryStatus (nonce, status);
		return true;
	}

	bool I2CPDestination::FailDelivery (uint32_t token, I2CPMessageStatus status)
	{
		if (!IsI2CPTerminalMessageStatus (status)) return false;
		return SettleDelivery (token, status);
	}

	bool I2CPDestination::IsDeliveryPending (uint32_t token) const
	{
		if (!token) return !m_DeliveryStopped.load (std::memory_order_acquire);
		std::lock_guard lock (m_DeliveryMutex);
		if (m_DeliveryStopped.load (std::memory_order_acquire)) return false;
		auto it = m_PendingDeliveries.find (token);
		return it != m_PendingDeliveries.end () && it->second.generation == m_DeliveryGeneration
			&& it->second.deadline > I2CPSendPolicy::Clock::now ();
	}

	void I2CPDestination::HandleDeliveryStatusAcknowledgement (uint32_t token)
	{
		if (token) SettleDelivery (token, eI2CPMessageStatusGuaranteedSuccess);
	}

	size_t I2CPDestination::GetPendingDeliveryCount () const
	{
		std::lock_guard lock (m_DeliveryMutex);
		return m_PendingDeliveries.size ();
	}

	void I2CPDestination::ReportDeliveryStatus (uint32_t nonce, I2CPMessageStatus status)
	{
		if (!nonce || m_DeliveryStopped.load (std::memory_order_acquire)) return;
		if (auto owner = GetSessionOwner ()) owner->SendMessageStatusMessage (nonce, status);
	}

	void I2CPDestination::ArmDeliveryTimer ()
	{
		if (!GetService ().get_executor ().running_in_this_thread ())
		{
			std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
			try
			{
				boost::asio::post (GetService (),
					[weak] ()
					{
						if (auto self = weak.lock ()) self->ArmDeliveryTimer ();
					});
			}
			catch (...)
			{
			}
			return;
		}
		uint64_t serial = 0;
		I2CPSendPolicy::Clock::time_point next = I2CPSendPolicy::Clock::time_point::max ();
		{
			std::lock_guard lock (m_DeliveryMutex);
			serial = m_DeliveryTimerSerial.fetch_add (1, std::memory_order_acq_rel) + 1;
			m_DeliveryTimer.cancel ();
			if (m_DeliveryStopped.load (std::memory_order_acquire) || m_PendingDeliveries.empty ()) return;
			for (const auto & item : m_PendingDeliveries)
				if (item.second.deadline < next) next = item.second.deadline;
		}
		m_DeliveryTimer.expires_at (next);
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		m_DeliveryTimer.async_wait (
			[weak, serial] (const boost::system::error_code & ec)
			{
				if (ec) return;
				if (auto self = weak.lock ()) self->HandleDeliveryTimer (serial);
			});
	}

	void I2CPDestination::HandleDeliveryTimer (uint64_t serial)
	{
		if (serial != m_DeliveryTimerSerial.load (std::memory_order_acquire)) return;
		if (m_DeliveryStopped.load (std::memory_order_acquire)) return;
		std::vector<std::pair<uint32_t, I2CPMessageStatus>> expired;
		const auto now = I2CPSendPolicy::Clock::now ();
		{
			std::lock_guard lock (m_DeliveryMutex);
			if (m_DeliveryStopped.load (std::memory_order_acquire)) return;
			if (serial != m_DeliveryTimerSerial.load (std::memory_order_acquire)) return;
			for (auto it = m_PendingDeliveries.begin (); it != m_PendingDeliveries.end ();)
			{
				if (it->second.deadline <= now)
				{
					const auto status
						= it->second.sent ? eI2CPMessageStatusBestEffortFailure : eI2CPMessageStatusSendFailureExpired;
					expired.emplace_back (it->second.nonce, status);
					m_PendingDeliveryNonces.erase (std::make_pair (it->second.generation, it->second.nonce));
					it = m_PendingDeliveries.erase (it);
				}
				else
					++it;
			}
		}
		for (const auto & item : expired) ReportDeliveryStatus (item.first, item.second);
		if (!m_DeliveryStopped.load (std::memory_order_acquire)) ArmDeliveryTimer ();
	}

	std::shared_ptr<I2CPSession> I2CPDestination::GetSessionOwner () const
	{
		std::lock_guard<std::mutex> l (m_OwnerMutex);
		return m_Owner;
	}

	void I2CPDestination::ResetOwner ()
	{
		std::shared_ptr<I2CPSession> owner;
		{
			std::lock_guard<std::mutex> l (m_OwnerMutex);
			owner = std::move (m_Owner);
		}
		// The copy above is released here, outside the lock, so a session
		// destructor can never run while the owner mutex is held.
	}

	void I2CPDestination::SetEncryptionPrivateKey (i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen)
	{
		auto encryptionKey = PrepareLegacyEncryptionKey (keyType, key, keyLen);
		if (!encryptionKey || !m_Identity || m_Identity->GetCryptoKeyType () != keyType
			|| !BindPreparedKey (*encryptionKey, { m_Identity->GetEncryptionPublicKey (), 256 }))
			return;
		{
			std::lock_guard lock (m_EncryptionKeysMutex);
			auto it = m_EncryptionKeys.find (keyType);
			if (it != m_EncryptionKeys.end () && it->second && it->second->priv.size () == encryptionKey->priv.size ()
				&& !memcmp (it->second->priv.data (), encryptionKey->priv.data (), encryptionKey->priv.size ()))
				return; // same key
		}
		const std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>> single { encryptionKey };
		if (!InstallEncryptionPrivateKeys (single)) encryptionKey->priv.clear ();
	}

	void I2CPDestination::SetECIESx25519EncryptionPrivateKey (
		i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen)
	{
		auto encryptionKey = PrepareECIESEncryptionKey (keyType, key, keyLen);
		if (!encryptionKey) return;
		{
			std::lock_guard lock (m_EncryptionKeysMutex);
			auto it = m_EncryptionKeys.find (keyType);
			if (it != m_EncryptionKeys.end () && it->second && it->second->priv.size () == encryptionKey->priv.size ()
				&& !memcmp (it->second->priv.data (), encryptionKey->priv.data (), encryptionKey->priv.size ()))
				return; // same key
		}
		const std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>> single { encryptionKey };
		if (!InstallEncryptionPrivateKeys (single)) encryptionKey->priv.clear ();
	}

	std::shared_ptr<i2p::crypto::LocalEncryptionKey> I2CPDestination::PrepareEncryptionPrivateKey (
		i2p::data::CryptoKeyType keyType, const uint8_t * key, size_t keyLen) const
	{
		if (keyType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			return PrepareECIESEncryptionKey (keyType, key, keyLen);
		return PrepareLegacyEncryptionKey (keyType, key, keyLen);
	}

	bool I2CPDestination::ValidPreparedKeys (const PreparedLeaseKeys & keys)
	{
		std::set<i2p::data::CryptoKeyType> types;
		for (const auto & key : keys)
		{
			if (!key || !key->decryptor || key->priv.empty () || key->pub.empty ()
				|| !i2p::data::IsSelectableLS2EncryptionKeyType (key->keyType)
				|| key->pub.size () != i2p::crypto::GetCryptoPublicKeyLen (key->keyType)
				|| std::ranges::all_of (key->pub, [] (uint8_t byte) { return !byte; })
				|| key->priv.size () != i2p::crypto::GetCryptoPrivateKeyLen (key->keyType)
				|| !types.insert (key->keyType).second)
				return false;
		}
		return true;
	}

	bool I2CPDestination::InstallEncryptionPrivateKeys (
		const std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>> & keys)
	{
		if (keys.empty ()) return true;
		if (!ValidPreparedKeys (keys)) return false;
		std::map<i2p::data::CryptoKeyType, std::shared_ptr<i2p::crypto::LocalEncryptionKey>> retired;
		{
			std::lock_guard lock (m_EncryptionKeysMutex);
			auto replacement = m_EncryptionKeys;
			for (const auto & key : keys) replacement.insert_or_assign (key->keyType, key);
			retired.swap (m_EncryptionKeys);
			m_EncryptionKeys.swap (replacement);
		}
		return true;
	}

	bool I2CPDestination::Decrypt (
		const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType preferredCrypto) const
	{
		// The selected wire type determines both buffer sizes. A key
		// rotation can retire that type between the support check and
		// this call. Never dispatch its buffers to another decryptor.
		std::shared_ptr<i2p::crypto::LocalEncryptionKey> encryptionKey;
		{
			std::lock_guard lock (m_EncryptionKeysMutex);
			auto it = m_EncryptionKeys.find (preferredCrypto);
			if (it == m_EncryptionKeys.end ()) return false;
			encryptionKey = it->second;
		}
		return encryptionKey && encryptionKey->keyType == preferredCrypto && encryptionKey->decryptor
			&& encryptionKey->decryptor->Decrypt (encrypted, data);
	}

	const uint8_t * I2CPDestination::GetEncryptionPublicKey (i2p::data::CryptoKeyType keyType) const
	{
		// Return a thread-local snapshot so a concurrent key replacement
		// cannot free the map value while the caller formats or copies it.
		thread_local std::array<uint8_t, 256> snapshot { };
		std::lock_guard lock (m_EncryptionKeysMutex);
		auto it = m_EncryptionKeys.find (keyType);
		if (it == m_EncryptionKeys.end () || !it->second || it->second->pub.empty ()
			|| it->second->pub.size () > snapshot.size ())
			return nullptr;
		memcpy (snapshot.data (), it->second->pub.data (), it->second->pub.size ());
		return snapshot.data ();
	}

	bool I2CPDestination::SupportsEncryptionType (i2p::data::CryptoKeyType keyType) const
	{
		std::lock_guard lock (m_EncryptionKeysMutex);
		auto it = m_EncryptionKeys.find (keyType);
		return it != m_EncryptionKeys.end () && it->second && it->second->decryptor && !it->second->pub.empty ();
	}

	bool I2CPDestination::IsAdvertisedEncryptionKey (i2p::data::CryptoKeyType keyType, const uint8_t * key,
		size_t keyLen, const i2p::data::LeaseSet2 & ls, bool & verifiable) const
	{
		verifiable = i2p::data::IsSelectableLS2EncryptionKeyType (keyType);
		if (!verifiable || !ls.IsValid () || !key || keyLen != GetI2CPPrivateKeyLen (keyType)) return false;
		auto prepared = PrepareEncryptionPrivateKey (keyType, key, keyLen);
		if (!prepared) return false;
		for (size_t i = 0; i < ls.GetNumEncryptionKeys (); ++i)
			if (ls.GetEncryptionKeyType (i) == keyType && BindPreparedKey (*prepared, ls.GetEncryptionKey (i)))
				return true;
		return false;
	}

	i2p::data::CryptoKeyType I2CPDestination::GetPreferredCryptoType () const
	{
		// The client's i2cp.leaseSetEncType list is the authority for the
		// preferred key (Java publishes in that order). Only the numeric
		// "highest installed type" was used before, which contradicts an
		// explicit "4,6" order. A configured type that the client never
		// supplied falls back to the highest installed one.
		std::lock_guard lock (m_EncryptionKeysMutex);
		if (m_EncryptionKeys.empty ()) return 0;
		if (m_ConfiguredEncryption.preferred)
		{
			auto it = m_EncryptionKeys.find (m_ConfiguredEncryption.preferred);
			if (it != m_EncryptionKeys.end () && it->second && it->second->decryptor) return it->first;
		}
		return m_EncryptionKeys.rbegin ()->first;
	}

	i2p::data::CryptoKeyType I2CPDestination::GetRatchetsHighestCryptoType () const
	{
		std::lock_guard lock (m_EncryptionKeysMutex);
		if (m_EncryptionKeys.empty ()) return 0;
		auto cryptoType = m_EncryptionKeys.rbegin ()->first;
		return cryptoType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD ? cryptoType : 0;
	}

	void I2CPDestination::SendRatchetResponse (std::shared_ptr<I2NPMessage> garlic,
		std::shared_ptr<i2p::tunnel::OutboundTunnel> tunnel, std::shared_ptr<const i2p::data::Lease> lease)
	{
		SendMsg (std::move (garlic), std::move (tunnel), std::move (lease));
	}

	void I2CPDestination::HandleDataMessage (
		const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession *)
	{
		if (len < 4)
		{
			LogPrint (eLogWarning, "I2CP: data message is too short ", len);
			return;
		}
		const uint32_t length = bufbe32toh (buf);
		if (!IsValidDataMessageLength (length, len))
		{
			LogPrint (eLogError, "I2CP: Data message length ", length, " does not match payload ", len - 4);
			return;
		}
		if (auto owner = GetSessionOwner ()) owner->SendMessagePayloadMessage (buf + 4, length);
	}

	void I2CPDestination::CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels)
	{
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		boost::asio::post (GetService (),
			[weak, tunnels]
			{
				if (auto self = weak.lock ()) self->PostCreateNewLeaseSet (tunnels);
			});
	}

	bool I2CPDestination::ParseLeaseSetLeases (
		const i2p::data::LocalLeaseSet & leaseSet, LeaseSetLeaseSnapshot & snapshot)
	{
		snapshot = { };
		const i2p::data::LocalLeaseSet * inner = &leaseSet;
		if (auto decrypted = leaseSet.GetInnerLeaseSet ()) inner = decrypted.get ();
		if (!inner) return false;
		const auto identity = inner->GetIdentity ();
		const uint8_t * buf = inner->GetBuffer ();
		const size_t len = inner->GetBufferLen ();
		if (!identity || !buf || !len) return false;
		size_t offset = identity->GetFullLen ();
		if (offset > len) return false;
		uint64_t earliest = std::numeric_limits<uint64_t>::max ();
		uint64_t latest = 0;
		if (auto ls2 = dynamic_cast<const i2p::data::LocalLeaseSet2 *> (inner))
		{
			if (ls2->GetStoreType () != i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2) return false;
			if (len - offset < 8) return false;
			offset += 4; // published timestamp
			offset += 2; // expires
			const uint16_t flags = bufbe16toh (buf + offset);
			offset += 2;
			// Offline-signed LS2 bodies carry a variable verifier block.
			// They are valid but not needed for lease comparison here.
			if (flags & i2p::data::LEASESET2_FLAG_OFFLINE_KEYS) return false;
			if (len - offset < 2) return false;
			const uint16_t propertiesLen = bufbe16toh (buf + offset);
			offset += 2;
			if (propertiesLen > len - offset) return false;
			offset += propertiesLen;
			if (offset >= len) return false;
			const uint8_t numKeys = buf[offset++];
			if (!numKeys || numKeys > i2p::data::MAX_NUM_ENCRYPTION_KEYS) return false;
			for (uint8_t i = 0; i < numKeys; ++i)
			{
				if (len - offset < 4) return false;
				const uint16_t keyLen = bufbe16toh (buf + offset + 2);
				offset += 4;
				if (keyLen > len - offset) return false;
				offset += keyLen;
			}
			if (offset >= len) return false;
			const uint8_t numLeases = buf[offset++];
			if (!numLeases || numLeases > i2p::data::MAX_NUM_LEASES) return false;
			if (static_cast<size_t> (numLeases) * i2p::data::LEASE2_SIZE > len - offset) return false;
			for (uint8_t i = 0; i < numLeases; ++i)
			{
				auto & lease = snapshot.leases[i];
				lease.gateway = buf + offset;
				offset += 32;
				lease.tunnelID = bufbe32toh (buf + offset);
				offset += 4;
				lease.endDate = static_cast<uint64_t> (bufbe32toh (buf + offset)) * 1000ULL;
				offset += 4;
				if (lease.endDate < earliest) earliest = lease.endDate;
				if (lease.endDate > latest) latest = lease.endDate;
				snapshot.count = static_cast<size_t> (i) + 1;
			}
		}
		else
		{
			const size_t signingKeyLen = identity->GetSigningPublicKeyLen ();
			if (len - offset < 256 + signingKeyLen + 1) return false;
			offset += 256 + signingKeyLen;
			const uint8_t numLeases = buf[offset++];
			if (!numLeases || numLeases > i2p::data::MAX_NUM_LEASES) return false;
			if (static_cast<size_t> (numLeases) * i2p::data::LEASE_SIZE > len - offset) return false;
			for (uint8_t i = 0; i < numLeases; ++i)
			{
				auto & lease = snapshot.leases[i];
				lease.gateway = buf + offset;
				offset += 32;
				lease.tunnelID = bufbe32toh (buf + offset);
				offset += 4;
				lease.endDate = bufbe64toh (buf + offset);
				offset += 8;
				if (lease.endDate < earliest) earliest = lease.endDate;
				if (lease.endDate > latest) latest = lease.endDate;
				snapshot.count = static_cast<size_t> (i) + 1;
			}
		}
		if (!snapshot.count) return false;
		snapshot.earliestEndDate = earliest;
		snapshot.latestEndDate = latest;
		return true;
	}

	bool I2CPDestination::AreSameRequestedLeases (
		const LeaseSetLeaseSnapshot & first, const LeaseSetLeaseSnapshot & second)
	{
		// ClientConnectionRunner.requestLeaseSet() compares leases by
		// tunnel ID and then gateway in order. It deliberately ignores
		// end dates because the local lease builder advances the small
		// expiration fudge on each request.
		if (!first.count || first.count != second.count) return false;
		for (size_t i = 0; i < first.count; ++i)
		{
			if (first.leases[i].tunnelID != second.leases[i].tunnelID) return false;
			if (first.leases[i].gateway != second.leases[i].gateway) return false;
		}
		return true;
	}

	uint64_t I2CPDestination::ComputeLeaseSetRequestEndTime (
		bool isLeaseSet2, uint64_t requestedEarliest, uint64_t currentEarliest, uint64_t nowMilliseconds)
	{
		// RequestLeaseSetJob.MAX_FUDGE and its two timestamp rules.
		if (isLeaseSet2)
		{
			uint64_t earliest = currentEarliest;
			if (earliest <= std::numeric_limits<uint64_t>::max () - 1000)
				earliest += 1000;
			else
				earliest = std::numeric_limits<uint64_t>::max ();
			return requestedEarliest < earliest ? earliest : requestedEarliest;
		}
		constexpr int64_t MAX_FUDGE = 2 * 1000;
		constexpr int64_t SCALE_DIVISOR = (10 * 60 * 1000) / MAX_FUDGE;
		if (requestedEarliest > static_cast<uint64_t> (std::numeric_limits<int64_t>::max ())) return requestedEarliest;
		int64_t endTime = static_cast<int64_t> (requestedEarliest);
		const int64_t now = static_cast<int64_t> (
			std::min<uint64_t> (nowMilliseconds, static_cast<uint64_t> (std::numeric_limits<int64_t>::max ())));
		const int64_t diff = endTime - now;
		const int64_t fudge = MAX_FUDGE - (diff / SCALE_DIVISOR);
		if (fudge > 0 && endTime > std::numeric_limits<int64_t>::max () - fudge)
			return std::numeric_limits<uint64_t>::max ();
		if (fudge < 0 && endTime < -fudge) return 0;
		endTime += fudge;
		return static_cast<uint64_t> (endTime);
	}

	uint64_t I2CPDestination::ApplyLeaseSetRequestFudge (
		bool isLeaseSet2, LeaseSetLeaseSnapshot & snapshot, uint64_t currentEarliest, uint64_t nowMilliseconds)
	{
		if (!snapshot.count) return 0;
		const uint64_t endTime
			= ComputeLeaseSetRequestEndTime (isLeaseSet2, snapshot.earliestEndDate, currentEarliest, nowMilliseconds);
		uint64_t earliest = std::numeric_limits<uint64_t>::max ();
		uint64_t latest = 0;
		for (size_t i = 0; i < snapshot.count; ++i)
		{
			auto & lease = snapshot.leases[i];
			if (lease.endDate < endTime) lease.endDate = endTime;
			if (lease.endDate < earliest) earliest = lease.endDate;
			if (lease.endDate > latest) latest = lease.endDate;
		}
		snapshot.earliestEndDate = earliest;
		snapshot.latestEndDate = latest;
		return endTime;
	}

	std::chrono::seconds I2CPDestination::GetLeaseSetRetryDelay (uint32_t consecutiveFailures)
	{
		uint32_t shift = consecutiveFailures > 1 ? consecutiveFailures - 1 : 0;
		if (shift > 5) shift = 5;
		uint64_t seconds = static_cast<uint64_t> (I2CP_LEASESET_RETRY_DELAY) << shift;
		if (seconds > static_cast<uint64_t> (I2CP_LEASESET_RETRY_MAX_DELAY)) seconds = I2CP_LEASESET_RETRY_MAX_DELAY;
		if (!seconds) seconds = 1;
		return std::chrono::seconds (seconds);
	}

	void I2CPDestination::PostCreateNewLeaseSet (std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels)
	{
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			if (m_PendingLeaseSetRequest)
			{
				ComponentEvent (DiagnosticComponent::I2CP, eLogInfo, "I2CP: LeaseSet is being created");
				return;
			}
		}
		m_ReadinessCheckTimer.cancel ();
		auto pool = GetTunnelPool ();
		if (!pool || !pool->HasOutboundTunnels ())
		{
			// try again later
			m_ReadinessCheckTimer.expires_after (std::chrono::seconds (I2CP_DESTINATION_READINESS_CHECK_INTERVAL));
			std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
			m_ReadinessCheckTimer.async_wait (
				[weak, tunnels = std::move (tunnels)] (const boost::system::error_code & ecode)
				{
					if (ecode == boost::asio::error::operation_aborted) return;
					if (auto self = weak.lock ()) self->PostCreateNewLeaseSet (tunnels);
				});
			return;
		}
		uint8_t priv[256] = { 0 };
		i2p::data::LocalLeaseSet leaseSet (m_Identity, priv, tunnels); // encryption key is not needed, only leases
		LeaseSetLeaseSnapshot requested;
		if (!ParseLeaseSetLeases (leaseSet, requested))
		{
			LogPrint (eLogError, "I2CP: Can't request LeaseSet");
			return;
		}
		auto owner = GetSessionOwner ();
		if (!owner)
		{
			LogPrint (eLogError, "I2CP: Can't request LeaseSet");
			return;
		}
		const uint16_t sessionID = owner->GetSessionID ();
		if (sessionID == 0xFFFF) return;
		const bool variable = owner->SupportsVariableLeaseSet ();

		const uint64_t nowMs = i2p::util::GetMillisecondsSinceEpoch ();
		auto installed = GetInstalledLeaseSet ();
		LeaseSetLeaseSnapshot installedSnapshot;
		bool installedParsed = false;
		bool installedUsable = false;
		if (installed && installed->GetBuffer () && installed->GetBufferLen ())
		{
			installedParsed = ParseLeaseSetLeases (*installed, installedSnapshot);
			installedUsable = installedParsed
				&& installed->GetExpirationTime () > nowMs + I2CP_LEASESET_REFRESH_MARGIN_MS
				&& installedSnapshot.earliestEndDate > nowMs + I2CP_LEASESET_REFRESH_MARGIN_MS;
		}

		bool skipped = false;
		uint64_t commonEndDate = 0;
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			if (m_PendingLeaseSetRequest)
			{
				ComponentEvent (DiagnosticComponent::I2CP, eLogInfo, "I2CP: LeaseSet is being created");
				return;
			}
			if (installedUsable && AreSameRequestedLeases (requested, installedSnapshot))
			{
				// The installed LeaseSet is still fresh and advertises the
				// same ordered leases; skip a duplicate request.
				m_ConsecutiveLeaseSetFailures = 0;
				++m_LeaseSetRetrySerial;
				m_LeaseSetRetryArmed = false;
				skipped = true;
			}
			else
			{
				const uint64_t currentEarliest = installedParsed ? installedSnapshot.earliestEndDate : 0;
				commonEndDate
					= ApplyLeaseSetRequestFudge (m_LeaseSetRequestMappingIsLS2, requested, currentEarliest, nowMs);
			}
		}
		if (skipped)
		{
			LogPrint (eLogDebug, "I2CP: Requested LeaseSet hasn't changed");
			m_LeaseSetCreationTimer.cancel ();
			m_LeaseSetRetryTimer.cancel ();
			return;
		}
		// Build the payload before publishing the pending generation,
		// receipt, deadline or timer so an allocation failure leaves
		// no pending request state behind.
		std::vector<uint8_t> payload;
		try
		{
			if (variable)
			{
				payload.resize (2 /*sessionID*/ + 1 /*num leases*/
					+ i2p::data::LEASE_SIZE * requested.count);
				htobe16buf (payload.data (), sessionID);
				payload[2] = static_cast<uint8_t> (requested.count);
				size_t offset = 3;
				for (size_t i = 0; i < requested.count; ++i)
				{
					const auto & lease = requested.leases[i];
					memcpy (payload.data () + offset, lease.gateway.data (), 32);
					offset += 32;
					htobe32buf (payload.data () + offset, lease.tunnelID);
					offset += 4;
					htobe64buf (payload.data () + offset, lease.endDate);
					offset += 8;
				}
			}
			else
			{
				payload.resize (2 /*sessionID*/ + 1 /*num leases*/
					+ (32 + 4) * requested.count + 8 /*common endDate*/);
				htobe16buf (payload.data (), sessionID);
				payload[2] = static_cast<uint8_t> (requested.count);
				size_t offset = 3;
				for (size_t i = 0; i < requested.count; ++i)
				{
					const auto & lease = requested.leases[i];
					memcpy (payload.data () + offset, lease.gateway.data (), 32);
					offset += 32;
					htobe32buf (payload.data () + offset, lease.tunnelID);
					offset += 4;
				}
				htobe64buf (payload.data () + offset, commonEndDate);
			}
		}
		catch (const std::bad_alloc &)
		{
			LogPrint (eLogError, "I2CP: Can't allocate LeaseSet request payload");
			return;
		}
		LeaseSetRequestReceipt receipt;
		receipt.requested = requested;
		receipt.requestVariable = variable;
		receipt.commonEndDate = commonEndDate;
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			if (m_PendingLeaseSetRequest)
			{
				ComponentEvent (DiagnosticComponent::I2CP, eLogInfo, "I2CP: LeaseSet is being created");
				return;
			}
			receipt.generation = ++m_NextLeaseSetRequestGeneration;
			receipt.deadline
				= std::chrono::steady_clock::now () + std::chrono::seconds (I2CP_LEASESET_CREATION_TIMEOUT);
			m_PendingLeaseSetRequest = receipt;
			m_LeaseSetExpirationTime = requested.latestEndDate;
			++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = false;
		}
		m_LeaseSetRetryTimer.cancel ();
		owner->SendI2CPMessage (variable ? I2CP_REQUEST_VARIABLE_LEASESET_MESSAGE : I2CP_REQUEST_LEASESET_MESSAGE,
			payload.data (), payload.size ());
		m_LeaseSetCreationTimer.expires_at (receipt.deadline);
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		const uint64_t generation = receipt.generation;
		m_LeaseSetCreationTimer.async_wait (
			[weak, generation] (const boost::system::error_code & ecode)
			{
				if (ecode == boost::asio::error::operation_aborted) return;
				if (auto self = weak.lock ()) self->HandleLeaseSetRequestTimeout (generation);
			});
	}

	void I2CPDestination::HandleLeaseSetRequestTimeout (uint64_t generation)
	{
		uint32_t failures = 0;
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			if (!m_PendingLeaseSetRequest || m_PendingLeaseSetRequest->generation != generation) return;
			m_PendingLeaseSetRequest.reset ();
			failures = ++m_ConsecutiveLeaseSetFailures;
			++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = false;
		}
		m_LeaseSetCreationTimer.cancel ();
		if (failures >= I2CP_MAX_LEASE_FAILS)
		{
			LogPrint (eLogInfo, "I2CP: LeaseSet creation failed after ", failures, " consecutive attempts. Terminate");
			if (auto stopped = GetSessionOwner ()) stopped->Stop ();
			return;
		}
		ArmLeaseSetRetryTimer (GetLeaseSetRetryDelay (failures));
	}

	void I2CPDestination::ArmLeaseSetRetryTimer (std::chrono::seconds delay)
	{
		if (!GetService ().get_executor ().running_in_this_thread ())
		{
			std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
			try
			{
				boost::asio::post (GetService (),
					[weak, delay] ()
					{
						if (auto self = weak.lock ()) self->ArmLeaseSetRetryTimer (delay);
					});
			}
			catch (...)
			{
			}
			return;
		}
		uint64_t serial = 0;
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			serial = ++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = true;
		}
		m_LeaseSetRetryTimer.cancel ();
		m_LeaseSetRetryTimer.expires_after (delay);
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		m_LeaseSetRetryTimer.async_wait (
			[weak, serial] (const boost::system::error_code & ecode)
			{
				if (ecode == boost::asio::error::operation_aborted) return;
				if (auto self = weak.lock ()) self->HandleLeaseSetRetryTimer (serial);
			});
	}

	void I2CPDestination::HandleLeaseSetRetryTimer (uint64_t serial)
	{
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped) return;
			if (serial != m_LeaseSetRetrySerial || !m_LeaseSetRetryArmed) return;
			m_LeaseSetRetryArmed = false;
			if (m_PendingLeaseSetRequest) return;
			if (m_ConsecutiveLeaseSetFailures >= I2CP_MAX_LEASE_FAILS) return;
		}
		RetryLeaseSetRequest ();
	}

	void I2CPDestination::RetryLeaseSetRequest ()
	{
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (m_LeaseSetRequestStopped || m_PendingLeaseSetRequest) return;
		}
		auto pool = GetTunnelPool ();
		if (!pool || !pool->HasOutboundTunnels ()) return;
		int numTunnels = pool->GetNumInboundTunnels () + 2;
		if (numTunnels > i2p::data::MAX_NUM_LEASES) numTunnels = i2p::data::MAX_NUM_LEASES;
		auto tunnels = pool->GetInboundTunnels (numTunnels);
		if (tunnels.empty ()) return;
		PostCreateNewLeaseSet (std::move (tunnels));
	}

	uint64_t I2CPDestination::GetActiveLeaseSetRequestGeneration () const
	{
		std::lock_guard lock (m_LeaseSetRequestMutex);
		if (m_LeaseSetRequestStopped) return 0;
		if (m_PendingLeaseSetRequest) return m_PendingLeaseSetRequest->generation;
		// After a request was ever issued, a response arriving without a
		// pending request is stale. Returning the last issued generation
		// lets a never-requested session accept an unsolicited publication
		// (generation 0) without reopening a settled request.
		return m_NextLeaseSetRequestGeneration;
	}

	bool I2CPDestination::IsCurrentLeaseSetRequestLocked (uint64_t requestGeneration) const
	{
		if (m_LeaseSetRequestStopped) return false;
		if (!m_PendingLeaseSetRequest) return !requestGeneration && !m_NextLeaseSetRequestGeneration;
		// I2CP carries no request generation. A late wire reply during
		// a successor request is indistinguishable from that request's
		// own reply. Queued local completions retain the observed token.
		return requestGeneration == m_PendingLeaseSetRequest->generation
			&& std::chrono::steady_clock::now () < m_PendingLeaseSetRequest->deadline;
	}

	void I2CPDestination::PublishLeaseSet (std::shared_ptr<i2p::data::LocalLeaseSet> leaseSet,
		uint64_t expiration, uint64_t requestGeneration, PreparedLeaseKeys keys)
	{
		const auto run = ReplyKeyGeneration ();
		if (!run || GetService ().stopped ()) return;
		if (!leaseSet || !leaseSet->GetBuffer () || !leaseSet->GetBufferLen () || !ValidPreparedKeys (keys)) return;
		// A session requesting encrypted publication must keep its
		// destination private even if a response changes store type.
		if (IsEncryptedLeaseSet () && leaseSet->GetStoreType () != i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
			return;
		{
			std::lock_guard lock (m_LeaseSetRequestMutex);
			if (!IsCurrentLeaseSetRequestLocked (requestGeneration)) return;
			if (!expiration && m_PendingLeaseSetRequest) expiration = m_PendingLeaseSetRequest->requested.latestEndDate;
			if (!expiration) expiration = m_LeaseSetExpirationTime;
		}
		const auto signedExpiry = leaseSet->GetExpirationTime ();
		if (signedExpiry && (!expiration || signedExpiry < expiration)) expiration = signedExpiry;
		leaseSet->SetExpirationTime (expiration);
		if (leaseSet->IsExpired ()) return;
		if (GetService ().get_executor ().running_in_this_thread ())
		{
			CommitLeaseSetCompletion (leaseSet, requestGeneration, keys, run);
			return;
		}
		// A separate destination executor receives one prepared record.
		// Its finalizer cannot reenter the posting path. Dropping the
		// handler releases the private keys through SecureBytes.
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		boost::asio::post (GetService (), [weak, run, leaseSet = std::move (leaseSet), requestGeneration,
										keys = std::move (keys)]
			{
				if (auto self = weak.lock ()) self->CommitLeaseSetCompletion (leaseSet, requestGeneration, keys, run);
			});
	}

	void I2CPDestination::CommitLeaseSetCompletion (
		const std::shared_ptr<const i2p::data::LocalLeaseSet> & leaseSet, uint64_t requestGeneration,
		const PreparedLeaseKeys & keys, const std::shared_ptr<const void> & run)
	{
		// A full CreateLeaseSet response replaces the advertised key
		// list. A removed type cannot remain the preferred decryptor.
		decltype (m_EncryptionKeys) replacement;
		for (const auto & key : keys) replacement.emplace (key->keyType, key);
		std::shared_ptr<const i2p::data::LocalLeaseSet> retired;
		{
			// Preparation is complete. Recheck the run and request at
			// commit, without calling observers under the publication locks.
			std::scoped_lock lock (m_LeaseSetRequestMutex, m_EncryptionKeysMutex, m_LeaseSetMutex);
			if (run != ReplyKeyGeneration () || !IsCurrentLeaseSetRequestLocked (requestGeneration)
				|| leaseSet->IsExpired ())
				return;
			if (!keys.empty ()) m_EncryptionKeys.swap (replacement);
			retired = std::exchange (m_LeaseSet, leaseSet);
			m_SignedUntil = 0;
			m_PendingLeaseSetRequest.reset ();
			m_ConsecutiveLeaseSetFailures = 0;
			++m_LeaseSetRetrySerial;
			m_LeaseSetRetryArmed = false;
		}
		m_LeaseSetCreationTimer.cancel ();
		m_LeaseSetRetryTimer.cancel ();
		NotifyLeaseSetChange (leaseSet);
	}

	namespace
	{
		std::shared_ptr<i2p::data::LocalEncryptedLeaseSet2> DecryptI2CPEncryptedLeaseSet (
			const std::shared_ptr<const i2p::data::IdentityEx> & identity, const uint8_t * buf, size_t len,
			std::string_view secret, const i2p::data::Tag<32> * clientKey, int authType)
		{
			if (!identity || !buf || !len) return nullptr;
			// ClientMessageEventListener supplies the selected session's
			// client key before it verifies the encrypted publication.
			auto encrypted = std::make_shared<i2p::data::LocalEncryptedLeaseSet2> (
				identity, buf, len, secret, clientKey, authType);
			if (!encrypted->GetInnerLeaseSet ())
			{
				LogPrint (eLogError, "I2CP: Encrypted LeaseSet2 could not be decrypted");
				return nullptr;
			}
			i2p::data::BlindedPublicKey blinded (identity, false, secret);
			const size_t keyLen = blinded.GetPublicKeyLen ();
			if (!blinded.IsValid () || (blinded.RequiresSecret () && !blinded.HasSecret ()) || len < 2 + keyLen + 4)
			{
				LogPrint (eLogError, "I2CP: Encrypted LeaseSet2 has no valid blinded key");
				return nullptr;
			}
			const uint32_t published = bufbe32toh (buf + 2 + keyLen);
			char date[9] { };
			i2p::util::GetDateString (published, date);
			const auto expected = blinded.GetStoreHash (date);
			if (expected.IsZero () || encrypted->GetStoreHash () != expected)
			{
				LogPrint (eLogError, "I2CP: Encrypted LeaseSet2 store key does not match its published day");
				return nullptr;
			}
			return encrypted;
		}
	} // namespace

	bool I2CPDestination::ValidateEncryptedLeaseSet2 (const uint8_t * buf, size_t len) const
	{
		return PrepareLeaseSet2 (i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, buf, len) != nullptr;
	}

	void I2CPDestination::LeaseSetCreated (
		const uint8_t * buf, size_t len, uint64_t expiration, uint64_t requestGeneration)
	{
		if (!buf || !len) return;
		PublishLeaseSet (
			std::make_shared<i2p::data::LocalLeaseSet> (m_Identity, buf, len), expiration, requestGeneration, {});
	}

	void I2CPDestination::LeaseSet2Created (
		uint8_t storeType, const uint8_t * buf, size_t len, uint64_t expiration, uint64_t requestGeneration)
	{
		PublishLeaseSet (PrepareLeaseSet2 (storeType, buf, len), expiration, requestGeneration, {});
	}

	std::shared_ptr<i2p::data::LocalLeaseSet> I2CPDestination::PrepareLeaseSet2 (
		uint8_t storeType, const uint8_t * buf, size_t len) const
	{
		if (!buf || !len) return nullptr;
		if (storeType == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		{
			return DecryptI2CPEncryptedLeaseSet (
				m_Identity, buf, len, GetLeaseSetSecret (), m_LeaseSetPrivKey.get (), GetAuthType ());
		}
		return std::make_shared<i2p::data::LocalLeaseSet2> (storeType, m_Identity, buf, len);
	}

	std::optional<I2CPMessageStatus> I2CPDestination::CheckLocalSendFailure (bool requireAcknowledgement) const
	{
		if (m_DeliveryStopped.load (std::memory_order_acquire)) return eI2CPMessageStatusBadSession;
		auto leaseSet = GetInstalledLeaseSet ();
		if (!leaseSet || !leaseSet->GetBuffer () || !leaseSet->GetBufferLen () || leaseSet->IsExpired ())
			return eI2CPMessageStatusLocalLeaseSet;
		auto pool = GetTunnelPool ();
		if (!pool || !pool->HasOutboundTunnels ()) return eI2CPMessageStatusNoLocalTunnels;
		if (requireAcknowledgement && !pool->HasInboundTunnels ()) return eI2CPMessageStatusNoLocalTunnels;
		return std::nullopt;
	}

	std::optional<I2CPMessageStatus> I2CPDestination::CheckRemoteLeaseSetFailure (
		const i2p::data::LeaseSet & leaseSet, const i2p::data::IdentHash & expected)
	{
		if (!leaseSet.IsValid () || !leaseSet.GetIdentity () || !leaseSet.GetBuffer () || !leaseSet.GetBufferLen ())
			return eI2CPMessageStatusBadLeaseSet;
		if (leaseSet.GetIdentity ()->GetIdentHash () != expected || leaseSet.GetIdentHash () != expected)
			return eI2CPMessageStatusBadLeaseSet;
		if (leaseSet.IsExpired ()) return eI2CPMessageStatusExpiredLeaseSet;
		if (leaseSet.IsIncompatibleCrypto ())
		{
			const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (&leaseSet);
			if (ls2 && ls2->GetNumEncryptionKeys () == 0) return eI2CPMessageStatusBadLeaseSet;
			if (!ls2 || !ls2->HasEncryptedOuter ()) RecordBadDestination (*leaseSet.GetIdentity ());
			return eI2CPMessageStatusUnsupportedEncryption;
		}
		auto leases = leaseSet.GetNonExpiredLeases (false);
		if (leases.empty ()) leases = leaseSet.GetNonExpiredLeases (true);
		if (leases.empty ()) return eI2CPMessageStatusBadLeaseSet;
		return std::nullopt;
	}

	void I2CPDestination::SendMsgTo (const uint8_t * payload, size_t len, const i2p::data::IdentHash & ident,
		uint32_t nonce, std::shared_ptr<const i2p::data::BlindedPublicKey> blinded, std::vector<uint8_t> secret,
		I2CPSendPolicy policy)
	{
		// Protect the compatibility input even on admission failure.
		auto wipeSecret = i2p::modern::ScopeExit (
			[&secret]
			{
				if (!secret.empty ()) OPENSSL_cleanse (secret.data (), secret.size ());
			});
		SecureBytes authKey;
		if (secret.size () == 32) authKey.assign (secret.data (), secret.size ());
		uint32_t token = 0;
		if (nonce)
		{
			auto owner = GetSessionOwner ();
			if (!owner) return;
			if (owner->IsSendAccepted ())
			{
				I2CPMessageStatus failure = eI2CPMessageStatusGuaranteedFailure;
				if (!BeginDelivery (nonce, policy, token, failure))
				{
					owner->SendMessageStatusMessage (nonce, failure);
					return;
				}
				owner->SendMessageStatusMessage (nonce, eI2CPMessageStatusAccepted);
			}
		}
		if (!secret.empty () && authKey.empty ())
		{
			FailDelivery (token, eI2CPMessageStatusNoLeaseSet);
			return;
		}
		SendMsgToTracked (payload, len, ident, nonce, PrepareBlindedLookup (std::move (blinded)),
			std::move (authKey), policy, token);
	}

	std::shared_ptr<i2p::data::LeaseSet> I2CPDestination::FindSendLeaseSet (
		const i2p::data::IdentHash & ident, const BlindedLookup & lookup, const SecureBytes & secret)
	{
		if (lookup.Key ()) return FindBlindedLeaseSet (lookup, secret.view ());
		return secret.empty () ? FindLeaseSet (ident) : nullptr;
	}

	void I2CPDestination::SendMsgToTracked (const uint8_t * payload, size_t len, const i2p::data::IdentHash & ident,
		uint32_t nonce, const BlindedLookup & lookup, SecureBytes && secret, I2CPSendPolicy policy, uint32_t deliveryToken)
	{
		if (policy.Expired ())
		{
			FailDelivery (deliveryToken, eI2CPMessageStatusSendFailureExpired);
			return;
		}
		if (!IsDeliveryPending (deliveryToken)) return;
		const auto * blinded = lookup.Key ();
		if (blinded && (!lookup.IsCurrent (*this) || (blinded->RequiresClientAuth () && secret.size () != 32)))
		{
			FailDelivery (deliveryToken, eI2CPMessageStatusNoLeaseSet);
			return;
		}
		// A pending lookup can outlive the destination's pool. Its
		// deleter must not borrow a member of that destination.
		auto msg = std::make_shared<I2NPMessageBuffer<I2NP_MAX_MESSAGE_SIZE>> ();
		if (!msg || !AppendI2CPDataPayload (*msg, payload, len))
		{
			LogPrint (eLogError, "I2CP: I2NP Data payload cannot fit, ", len, " bytes");
			FailDelivery (deliveryToken, eI2CPMessageStatusGuaranteedFailure);
			return;
		}
		msg->FillI2NPMessageHeader (eI2NPData, GetRng () ());
		const auto key = blinded ? lookup.StoreHash () : ident;
		if (key.IsZero ())
		{
			FailDelivery (deliveryToken, eI2CPMessageStatusNoLeaseSet);
			return;
		}
		auto remote = FindSendLeaseSet (ident, lookup, secret);
		if (remote && blinded && !MatchesLookupKey (*remote, key, true,
				blinded->RequiresClientAuth () || !secret.empty (), blinded->RequiresSecret ()))
			remote.reset ();
		auto completion = MakeSendCompletion (std::move (msg), ident, nonce, policy, deliveryToken,
			blinded ? std::optional { key } : std::nullopt, remote != nullptr,
			blinded ? BindBlindedReply (lookup, !secret.empty ())
					: remote ? BindDestinationReply (ident) : BlindedReplyCheck { });
		if (remote)
		{
			if (m_IsSameThread)
				completion.complete (remote);
			else
				boost::asio::post (GetService (), [send = std::move (completion.complete), remote] { send (remote); });
		}
		else
			RequestDestinationForSend (key, std::move (completion), blinded ? &lookup : nullptr, std::move (secret));
	}

	LeaseSetDestination::LookupCompletion I2CPDestination::MakeSendCompletion (std::shared_ptr<I2NPMessage> msg,
		const i2p::data::IdentHash & ident, uint32_t nonce, I2CPSendPolicy policy, uint32_t deliveryToken,
		std::optional<i2p::data::IdentHash> requestedStoreKey, bool fromCache, BlindedReplyCheck check)
	{
		(void)nonce;
		std::weak_ptr<I2CPDestination> weak = GetSharedFromThis ();
		auto report = [weak, deliveryToken] (I2CPMessageStatus status)
		{
			if (!deliveryToken) return;
			if (auto self = weak.lock ()) self->FailDelivery (deliveryToken, status);
		};
		// Coalesced lookups may have several independent send deadlines.
		// Only the winner touches the payload. The pending delivery table
		// is the single settlement gate; this timer only releases the
		// payload and attempts the same terminal settlement.
		struct PendingSend
		{
			std::atomic<bool> claimed { false };
			std::shared_ptr<I2NPMessage> message;
			std::optional<boost::asio::steady_timer> timer;
			std::stop_source waiter { std::nostopstate };
		};
		auto pending = std::make_shared<PendingSend> ();
		pending->message = std::move (msg);
		if (policy.limit != I2CPSendPolicy::Clock::time_point::max ())
		{
			pending->waiter = std::stop_source { };
			pending->timer.emplace (GetService (), policy.limit);
			pending->timer->async_wait (
				[state = std::weak_ptr<PendingSend> (pending), report] (const boost::system::error_code & ec)
				{
					if (ec) return;
					auto send = state.lock ();
					if (!send || send->claimed.exchange (true)) return;
					send->waiter.request_stop ();
					send->message.reset ();
					report (eI2CPMessageStatusSendFailureExpired);
				});
		}
		auto claim = [pending, policy, report] ()
		{
			if (pending->claimed.exchange (true)) return false;
			if (!policy.Expired ()) return true;
			pending->message.reset ();
			report (eI2CPMessageStatusSendFailureExpired);
			return false;
		};
		// The daily blinded store key identifies a signing key. A
		// SendMessage also specifies the entire destination identity.
		return { [weak, pending, ident, policy, claim, deliveryToken, requestedStoreKey, fromCache,
					check = std::move (check)] (std::shared_ptr<i2p::data::LeaseSet> ls)
			{
				if (!claim ()) return;
				auto message = std::move (pending->message);
				auto self = weak.lock ();
				if (!self) return;
				if (!self->IsDeliveryPending (deliveryToken)) return;
				if (!ls)
				{
					self->FailDelivery (deliveryToken,
						self->GetBadDestination (ident) ? eI2CPMessageStatusUnsupportedEncryption
														: eI2CPMessageStatusNoLeaseSet);
					return;
				}
				if (requestedStoreKey && !MatchesLookupKey (*ls, *requestedStoreKey, true))
				{
					self->FailDelivery (deliveryToken, ls->IsExpired () ? eI2CPMessageStatusExpiredLeaseSet
																	 : eI2CPMessageStatusBadLeaseSet);
					return;
				}
				if (auto failure = self->CheckRemoteLeaseSetFailure (*ls, ident))
				{
					self->FailDelivery (deliveryToken, *failure);
					return;
				}
				// A posted cache hit may have been replaced before its
				// callback ran. Blinded replies also retain their outer
				// store binding. Plain direct replies may be uncached.
				const auto key = requestedStoreKey.value_or (ident);
				const bool cached = check ? check (ls) : self->IsCurrentRemoteLeaseSet (key, ls);
				const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (ls.get ());
				if ((fromCache || check || (ls2 && ls2->HasEncryptedOuter ())) && !cached)
				{
					self->FailDelivery (deliveryToken, eI2CPMessageStatusNoLeaseSet);
					return;
				}
				const auto status = self->SendMsg (std::move (message), ls, policy, deliveryToken,
					cached ? std::optional { key } : std::nullopt);
				if (status != eI2CPMessageStatusGuaranteedSuccess) self->FailDelivery (deliveryToken, status);
			},
			[ident, report, claim] (const i2p::data::IdentHash & actual)
			{
				if (claim ()) report (ident == actual ? eI2CPMessageStatusMetaLeaseSet : eI2CPMessageStatusNoLeaseSet);
			},
			[report, claim]
			{
				if (claim ()) report (eI2CPMessageStatusNoLocalTunnels);
			}, pending->waiter.get_token () };
	}

	I2CPMessageStatus I2CPDestination::SendMsg (std::shared_ptr<I2NPMessage> msg,
		std::shared_ptr<const i2p::data::LeaseSet> remote, I2CPSendPolicy policy, uint32_t deliveryToken,
		std::optional<i2p::data::IdentHash> cacheKey)
	{
		if (policy.Expired ()) return eI2CPMessageStatusSendFailureExpired;
		if (auto failure = CheckLocalSendFailure (deliveryToken != 0)) return *failure;
		if (!remote || !remote->GetIdentity ()) return eI2CPMessageStatusNoLeaseSet;
		if (auto failure = CheckRemoteLeaseSetFailure (*remote, remote->GetIdentity ()->GetIdentHash ()))
			return *failure;
		auto remoteSession = GetRoutingSession (remote, true);
		if (!remoteSession || remoteSession->IsTerminated () || remoteSession->GetOwner () != this)
		{
			LogPrint (eLogError, "I2CP: Failed to create remote session");
			return eI2CPMessageStatusUnsupportedEncryption;
		}
		if (policy.Expired ()) return eI2CPMessageStatusSendFailureExpired;
		auto path = remoteSession->GetSharedRoutingPath ();
		std::shared_ptr<i2p::tunnel::OutboundTunnel> outboundTunnel;
		std::shared_ptr<const i2p::data::Lease> remoteLease;
		if (path)
		{
			if (path->MatchesLeaseSet (*remote) && !remoteSession->CleanupUnconfirmedTags ())
			{
				outboundTunnel = path->outboundTunnel;
				remoteLease = path->remoteLease;
			}
			else
			{
				remoteSession->ClearSharedRoutingPath (path);
				path.reset ();
			}
		}
		if (!outboundTunnel || !remoteLease)
		{
			auto leases = remote->GetNonExpiredLeases (false); // without threshold
			if (leases.empty ()) leases = remote->GetNonExpiredLeases (true); // with threshold
			if (!leases.empty ())
			{
				remoteLease = leases[GetRng () () % leases.size ()];
				auto leaseRouter = i2p::data::netdb.FindRouter (remoteLease->tunnelGateway);
				auto pool = GetTunnelPool ();
				if (pool)
					outboundTunnel = pool->GetNextOutboundTunnel (nullptr,
						leaseRouter
							? leaseRouter->GetCompatibleTransports (false)
							: (i2p::data::RouterInfo::CompatibleTransports)i2p::data::RouterInfo::eAllTransports);
				else
					outboundTunnel = nullptr;
			}
			if (remoteLease && outboundTunnel && outboundTunnel->IsEstablished ()
				&& remoteLease->endDate > i2p::util::GetMillisecondsSinceEpoch ())
				path = remoteSession->SetSharedRoutingPath (std::make_shared<i2p::garlic::GarlicRoutingPath> (
					i2p::garlic::GarlicRoutingPath { outboundTunnel, remoteLease, 10000, 0, remote->GetExpirationTime () }));
		}
		if (!remoteLease)
			return remote->IsExpired () ? eI2CPMessageStatusExpiredLeaseSet : eI2CPMessageStatusNoLeaseSet;
		if (!outboundTunnel || !outboundTunnel->IsEstablished ()) return eI2CPMessageStatusNoLocalTunnels;
		auto options = policy.delivery;
		if (deliveryToken)
		{
			options.deliveryToken = deliveryToken;
			options.deliveryTimeoutMilliseconds = GetDeliveryTimeoutMilliseconds (policy);
		}
		auto garlic = WrapForClient (*remoteSession, msg, options);
		if (!garlic)
		{
			LogPrint (eLogError, "I2CP: Failed to wrap message");
			return eI2CPMessageStatusGuaranteedFailure;
		}
		// Failed wraps own no acknowledgement. A token collision can
		// refer to an earlier message, even on this same session.
		i2p::modern::ScopeExit cancel ([&]
			{
				if (deliveryToken) remoteSession->CancelDeliveryAcknowledgement (deliveryToken);
			});
		if (!remote->ContainsLease (*remoteLease)
			|| (path && (remoteSession->GetSharedRoutingPath () != path || !path->MatchesLeaseSet (*remote))))
		{
			remoteSession->ClearSharedRoutingPath (path);
			return remote->IsExpired () ? eI2CPMessageStatusExpiredLeaseSet : eI2CPMessageStatusNoLeaseSet;
		}
		if (IsDeliveryPending (deliveryToken) && !remoteSession->IsTerminated () && remoteSession->GetOwner () == this
			&& (!cacheKey || IsCurrentRemoteLeaseSet (*cacheKey, remote))
			&& SendMsg (garlic, outboundTunnel, remoteLease, policy))
		{
			cancel.dismiss ();
			MarkDeliverySent (deliveryToken);
			// A failed cache insertion after handoff cannot justify a retry.
			try
			{
				if (auto owner = GetSessionOwner ()) owner->AddRoutingSession (remote, remoteSession);
			}
			catch (...)
			{
				LogPrint (eLogWarning, "I2CP: Could not cache the outbound routing session");
			}
			return eI2CPMessageStatusGuaranteedSuccess;
		}
		return policy.Expired () ? eI2CPMessageStatusSendFailureExpired : eI2CPMessageStatusGuaranteedFailure;
	}

	bool I2CPDestination::SendMsg (std::shared_ptr<I2NPMessage> garlic,
		std::shared_ptr<i2p::tunnel::OutboundTunnel> outboundTunnel,
		std::shared_ptr<const i2p::data::Lease> remoteLease, I2CPSendPolicy policy)
	{
		if (garlic && remoteLease && outboundTunnel && outboundTunnel->IsEstablished ())
		{
			if (m_DeliveryStopped.load (std::memory_order_acquire) || policy.Expired ()) return false;
			outboundTunnel->SendTunnelDataMsgs ({ i2p::tunnel::TunnelMessageBlock {
				i2p::tunnel::eDeliveryTypeTunnel, remoteLease->tunnelGateway, remoteLease->tunnelID, garlic } });
			return true;
		}
		else
		{
			if (outboundTunnel)
				LogPrint (eLogWarning, "I2CP: Failed to send message. All leases expired");
			else
				LogPrint (eLogWarning, "I2CP: Failed to send message. No outbound tunnels");
			return false;
		}
	}

	I2CPMessageStatus I2CPDestination::SendMsgTracked (const uint8_t * payload, size_t len,
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession, I2CPSendPolicy policy, uint32_t deliveryToken,
		std::shared_ptr<const i2p::data::LeaseSet> record, std::optional<i2p::data::IdentHash> cacheKey)
	{
		if (!remoteSession || remoteSession->IsTerminated () || remoteSession->GetOwner () != this
			|| !IsDeliveryPending (deliveryToken)) return eI2CPMessageStatusGuaranteedFailure;
		if (policy.Expired ()) return eI2CPMessageStatusSendFailureExpired;
		if (auto failure = CheckLocalSendFailure (deliveryToken != 0)) return *failure;
		auto path = remoteSession->GetSharedRoutingPath ();
		if (!path) return eI2CPMessageStatusNoLocalTunnels;
		if (record && (!cacheKey || !IsCurrentRemoteLeaseSet (*cacheKey, record)))
			return eI2CPMessageStatusNoLeaseSet;
		if ((record && !path->MatchesLeaseSet (*record)) || remoteSession->CleanupUnconfirmedTags ())
		{
			remoteSession->ClearSharedRoutingPath (path);
			return eI2CPMessageStatusNoLocalTunnels;
		}
		// This path consumes the pooled input synchronously. A
		// fallback lookup needs an independently owned buffer.
		auto msg = m_I2NPMsgsPool.AcquireSharedMt ();
		if (!msg || !AppendI2CPDataPayload (*msg, payload, len))
		{
			LogPrint (eLogError, "I2CP: I2NP Data payload cannot fit, ", len, " bytes");
			return eI2CPMessageStatusGuaranteedFailure;
		}
		msg->FillI2NPMessageHeader (eI2NPData, GetRng () ());
		if (policy.Expired ()) return eI2CPMessageStatusSendFailureExpired;
		auto options = policy.delivery;
		if (deliveryToken)
		{
			options.deliveryToken = deliveryToken;
			options.deliveryTimeoutMilliseconds = GetDeliveryTimeoutMilliseconds (policy);
		}
		auto garlic = WrapForClient (*remoteSession, msg, options);
		if (!garlic) return eI2CPMessageStatusGuaranteedFailure;
		i2p::modern::ScopeExit cancel ([&]
			{
				if (deliveryToken) remoteSession->CancelDeliveryAcknowledgement (deliveryToken);
			});
		// Wrapping can call back into the session or outlive the sender.
		if (record && !IsCurrentRemoteLeaseSet (*cacheKey, record)) return eI2CPMessageStatusNoLeaseSet;
		const bool sent = IsDeliveryPending (deliveryToken) && !remoteSession->IsTerminated ()
			&& remoteSession->GetOwner () == this && remoteSession->GetSharedRoutingPath () == path
			&& (record ? path->MatchesLeaseSet (*record) : path->IsCurrent ())
			&& SendMsg (garlic, path->outboundTunnel, path->remoteLease, policy);
		if (!sent)
		{
			if (!policy.Expired ()) remoteSession->ClearSharedRoutingPath (path);
			return policy.Expired () ? eI2CPMessageStatusSendFailureExpired : eI2CPMessageStatusGuaranteedFailure;
		}
		cancel.dismiss ();
		MarkDeliverySent (deliveryToken);
		return eI2CPMessageStatusGuaranteedSuccess;
	}

	bool I2CPDestination::SendMsg (const uint8_t * payload, size_t len,
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession, I2CPSendPolicy policy)
	{
		return SendMsgTracked (payload, len, std::move (remoteSession), policy, 0)
			== eI2CPMessageStatusGuaranteedSuccess;
	}

	void I2CPDestination::CleanupDestination ()
	{
		m_I2NPMsgsPool.CleanUpMt ();
		if (auto owner = GetSessionOwner ()) owner->CleanupRoutingSessions ();
	}

	RunnableI2CPDestination::RunnableI2CPDestination (std::shared_ptr<I2CPSession> owner,
		std::shared_ptr<const i2p::data::IdentityEx> identity, bool isPublic, const i2p::util::Mapping & params)
		: RunnableService ("I2CP")
		, I2CPDestination (GetIOService (), owner, identity, isPublic, false, params)
	{
	}

	RunnableI2CPDestination::~RunnableI2CPDestination ()
	{
		// m_Self keeps the object alive while its service thread is running,
		// so this only runs after the thread has been joined. The explicit
		// Stop is still needed for a destination that was never started
		// through Start().
		if (IsRunning ()) Stop ();
	}

	std::shared_ptr<RunnableI2CPDestination> RunnableI2CPDestination::GetRunnableSharedFromThis ()
	{
		return std::static_pointer_cast<RunnableI2CPDestination> (GetSharedFromThis ());
	}

	bool RunnableI2CPDestination::IsInServiceThread () const
	{
		std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
		return m_ServiceThreadID == std::this_thread::get_id ();
	}

	void RunnableI2CPDestination::Start ()
	{
		if (!IsRunning ())
		{
			// Hold a self-reference for the whole lifetime of the worker. A
			// last owner released from a timer/handler can then never destroy
			// this RunnableService on its own thread while the thread is still
			// joinable.
			m_StopRequested.store (false);
			m_Self = GetRunnableSharedFromThis ();
			try
			{
				boost::asio::post (GetIOService (),
					[weak = std::weak_ptr<RunnableI2CPDestination> (m_Self)] ()
					{
						if (auto self = weak.lock ())
						{
							std::lock_guard<std::mutex> l (self->m_ServiceThreadMutex);
							self->m_ServiceThreadID = std::this_thread::get_id ();
						}
					});
				I2CPDestination::Start ();
				StartIOService ();
			}
			catch (...)
			{
				m_StopRequested.store (true);
				I2CPDestination::Stop ();
				m_Self.reset ();
				throw;
			}
		}
	}

	void RunnableI2CPDestination::Stop ()
	{
		const bool firstStop = !m_StopRequested.exchange (true);
		if (firstStop && IsInServiceThread ())
		{
			// Cancel timers and detach from the session on the owning
			// thread. StopIOService() keeps the joinable thread object for
			// an external Stop/destructor; never detach a thread here.
			I2CPDestination::Stop ();
			StopIOService ();
			std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
			m_ServiceThreadID = { };
			return;
		}
		// Stops the context and joins the worker before touching timers or
		// session-owned state. A self-stop has already stopped the context
		// and left the thread joinable for this external join.
		StopIOService ();
		{
			std::lock_guard<std::mutex> l (m_ServiceThreadMutex);
			m_ServiceThreadID = { };
		}
		if (firstStop) I2CPDestination::Stop ();
		m_Self.reset ();
	}

	I2CPSession::I2CPSession (
		I2CPServer & owner, std::shared_ptr<boost::asio::ip::tcp::socket> socket, bool connectionAdmitted)
		: m_ExecutorAuthority (owner.m_Service)
		, m_OwnerAuthority (owner.m_Lifetime)
		, m_Owner (owner)
		, m_Socket (socket)
		, m_Sessions (std::make_unique<ConnectionSessions> ())
		, m_MessageID (std::make_shared<std::atomic<uint32_t>> (0))
		, m_ClientVersion (std::make_shared<ClientVersionState> ())
		, m_BlindingStore (std::make_shared<I2CPBlindingStore> ())
		, m_SessionID (0xFFFF)
		, m_IsSendAccepted (true)
		, m_IsSending (false)
		, m_ReadTimer (owner.GetService ())
		, m_ConnectionAdmitted (connectionAdmitted)
	{
	}

	I2CPSession::~I2CPSession ()
	{
		OPENSSL_cleanse (m_Payload, sizeof (m_Payload));
		// Sessions must normally be destroyed on the owner thread:
		// Terminate() posts there, and the posted handler holds a reference
		// until cleanup completes. Use the inline teardown here so the
		// destructor never calls shared_from_this().
		TerminateInOwnerThread ();
	}

	std::unique_lock<std::mutex> I2CPSession::LockOwner () const
	{
		std::unique_lock authority (m_OwnerAuthority->lifetime, std::defer_lock);
		// A worker or exclusive drain owns the facade until its dispatch
		// finishes. External calls pin retirement and queue publication.
		if (!m_ExecutorAuthority->get_executor ().running_in_this_thread ()) authority.lock ();
		return authority;
	}

	bool I2CPSession::IsOwnerStopping () const
	{
		auto authority = LockOwner ();
		return !m_OwnerAuthority->owner || m_OwnerAuthority->owner->IsStopping ();
	}

	void I2CPSession::Start ()
	{
		m_HandshakeDeadline = std::chrono::steady_clock::now () + std::chrono::seconds (I2CP_HANDSHAKE_TIMEOUT);
		if (m_Socket)
		{
			m_Socket->set_option (boost::asio::socket_base::receive_buffer_size (I2CP_MAX_MESSAGE_LENGTH));
			m_Socket->set_option (boost::asio::socket_base::send_buffer_size (I2CP_MAX_MESSAGE_LENGTH));
			if (m_Owner.m_TLS)
			{
				if (!m_Owner.m_TLS->ValidNow ()) return Terminate ();
				ArmReadTimeout (I2CP_HANDSHAKE_TIMEOUT);
				m_Wire.Handshake (*m_Socket, *m_Owner.m_TLS,
					[s = shared_from_this (), socket = m_Socket] (const boost::system::error_code & ec)
					{
						if (s->m_Terminated.load () || s->IsOwnerStopping ()) return;
						if (ec || !socket->is_open ()) return s->Terminate ();
						s->ReadProtocolByte ();
					});
				return;
			}
		}
		ReadProtocolByte ();
	}

	void I2CPSession::Stop ()
	{
		Terminate ();
	}

	void I2CPSession::ArmReadTimeout (int seconds)
	{
		// Use non-deprecated cancel() across supported Boost versions; newer
		// releases remove its error_code overload. Each arm replaces the
		// previous deadline, including when no wait is currently pending.
		m_ReadTimer.cancel ();
		if (m_HandshakeComplete)
			m_ReadTimer.expires_after (std::chrono::seconds (seconds));
		else
			m_ReadTimer.expires_at (m_HandshakeDeadline);
		m_ReadTimer.async_wait (
			[s = shared_from_this (), generation = ++m_ReadGeneration] (const boost::system::error_code & ecode)
			{
				if (generation == s->m_ReadGeneration) s->HandleReadTimeout (ecode);
			});
	}

	void I2CPSession::CancelReadTimeout ()
	{
		++m_ReadGeneration;
		try
		{
			m_ReadTimer.cancel ();
		}
		catch (const boost::system::system_error &)
		{
		}
	}

	void I2CPSession::HandleReadTimeout (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted) return;
		if (m_Terminated.load ())
		{
			// The connection is already being torn down; a delivered timer must
			// not defer another termination.
			return;
		}
		if (m_CloseAfterFlush.load ())
		{
			// The client stopped reading while a terminal reply was being
			// flushed, so the bounded close is due now.
			LogPrint (eLogWarning, "I2CP: Terminal reply flush timed out");
			Terminate ();
			return;
		}
		LogPrint (eLogWarning, "I2CP: Read timeout on control connection");
		// Runs on the owner service thread, and TerminateInOwnerThread closes
		// the socket, which aborts the pending read.
		Terminate ();
	}

	void I2CPSession::ReadProtocolByte ()
	{
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		auto socket = m_Socket;
		if (socket)
		{
			// The protocol byte is part of the handshake: a peer that connects
			// and sends nothing must not hold the slot.
			ArmReadTimeout (I2CP_HANDSHAKE_TIMEOUT);
			auto s = shared_from_this ();
			m_Wire.ReadSome (*socket, boost::asio::buffer (m_Header, 1),
				[s, socket] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
				{
					if (s->m_Terminated.load () || s->IsOwnerStopping ()) return;
					if (!ecode && bytes_transferred > 0 && s->m_Header[0] == I2CP_PROTOCOL_BYTE)
						s->ReceiveHeader ();
					else
						s->Terminate ();
				});
		}
	}

	void I2CPSession::ReceiveHeader ()
	{
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		// A session that is closing after its terminal reply reads nothing
		// more: the armed reply deadline bounds the flush and then
		// terminates.
		if (m_CloseAfterFlush.load ()) return;
		auto socket = m_Socket;
		if (!socket)
		{
			LogPrint (eLogError, "I2CP: Can't receive header");
			return;
		}
		// The header is read incrementally so a peer that stalls in the
		// middle of it is covered by the read deadline, while a connection
		// that has not started a message yet is idle and must not be killed:
		// established clients keep the socket open between messages.
		if (!m_HandshakeComplete)
			ArmReadTimeout (I2CP_HANDSHAKE_TIMEOUT);
		else if (m_HeaderReceived > 0)
			ArmReadTimeout (I2CP_BODY_TIMEOUT);
		else
			CancelReadTimeout ();
		// the handler keeps the socket alive: Terminate resets m_Socket,
		// while a pending read holds a reference to the socket object until
		// it completes
		m_Wire.ReadSome (*socket,
			boost::asio::buffer (m_Header + m_HeaderReceived, I2CP_HEADER_SIZE - m_HeaderReceived),
			[s = shared_from_this (), socket] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{
				if (s->m_Terminated.load () || s->IsOwnerStopping ()) return;
				if (ecode)
				{
					s->Terminate ();
					return;
				}
				s->m_HeaderReceived += bytes_transferred;
				if (s->m_HeaderReceived < I2CP_HEADER_SIZE)
				{
					s->ReceiveHeader ();
					return;
				}
				s->m_HeaderReceived = 0;
				s->HandleReceivedHeader ();
			});
	}

	void I2CPSession::HandleReceivedHeader ()
	{
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		m_PayloadLen = bufbe32toh (m_Header + I2CP_HEADER_LENGTH_OFFSET);
		if (m_PayloadLen > I2CP_MAX_MESSAGE_LENGTH)
		{
			LogPrint (eLogError, "I2CP: Unexpected payload length ", m_PayloadLen);
			Terminate ();
			return;
		}
		if (m_PayloadLen > 0)
		{
			ReceivePayload ();
			return;
		}
		// no following payload
		CancelReadTimeout ();
		m_HandshakeComplete = true;
		HandleMessage ();
		if (m_Terminated.load ()) return;
		ReceiveHeader (); // next message
	}

	void I2CPSession::ReceivePayload ()
	{
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		auto socket = m_Socket;
		if (!socket)
		{
			LogPrint (eLogError, "I2CP: Can't receive payload");
			return;
		}
		// A declared body must arrive within the body deadline; the
		// synchronous available()/read() fast path is gone so no read blocks
		// the service thread.
		ArmReadTimeout (I2CP_BODY_TIMEOUT);
		m_Wire.Read (*socket, boost::asio::buffer (m_Payload, m_PayloadLen),
			[s = shared_from_this (), socket] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{ s->HandleReceivedPayload (ecode, bytes_transferred); });
	}

	void I2CPSession::HandleReceivedPayload (const boost::system::error_code & ecode, std::size_t)
	{
		auto cleanup = i2p::modern::ScopeExit ([this, length = m_PayloadLen] { OPENSSL_cleanse (m_Payload, length); });
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		if (ecode)
		{
			Terminate ();
			return;
		}
		CancelReadTimeout ();
		m_HandshakeComplete = true;
		HandleMessage ();
		m_PayloadLen = 0;
		if (m_Terminated.load ()) return;
		ReceiveHeader (); // next message
	}

	namespace
	{
		// Validate the full signed grammar. Credentials only borrow the
		// read frame and never enter a child's inherited option map.
		struct LoginOptions
		{
			std::string_view user, password;
			bool supplied = false;

			bool Parse (const uint8_t * buf, size_t length, i2p::util::Mapping * other = nullptr)
			{
				std::set<std::string_view> names;
				std::string_view previous;
				size_t pos = 0;
				auto readString = [&] (std::string_view & out)
				{
					if (pos == length) return false;
					const size_t size = buf[pos++];
					if (size > length - pos) return false;
					out = { reinterpret_cast<const char *> (buf + pos), size };
					pos += size;
					return true;
				};
				while (pos < length)
				{
					std::string_view key, value;
					if (!readString (key) || key.empty () || pos == length || buf[pos++] != '=' || !readString (value)
						|| pos == length || buf[pos++] != ';')
						return false;
					// SessionConfig signs a key-ordered Mapping, including
					// credentials. GetDate has no signed ordering requirement.
					if (other)
					{
						if (key <= previous) return false;
						previous = key;
					}
					else if (!names.insert (key).second)
						return false;
					if (key == "i2cp.username")
					{
						supplied = true;
						user = value;
					}
					else if (key == "i2cp.password")
					{
						supplied = true;
						password = value;
					}
					else if (other && !other->Insert (key, value))
						return false;
				}
				return true;
			}
		};

		// SessionConfig signs the identity, Mapping and date. Verify the
		// original frame before merging options or changing any live state.
		bool VerifySessionConfig (const i2p::data::IdentityEx & identity, const i2p::util::Mapping & params,
			const uint8_t * buf, size_t len, size_t dateOffset)
		{
			if (dateOffset > len || len - dateOffset < sizeof (uint64_t)) return false;
			const uint64_t creationDate = bufbe64toh (buf + dateOffset);
			const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
			// SessionConfig.tooOld() allows three minutes in either direction.
			const auto skew = creationDate > now ? creationDate - now : now - creationDate;
			if (skew > 3 * 60 * 1000) return false;
			const auto signedSize = dateOffset + sizeof (uint64_t);
			const auto signatureSize = len - signedSize;
			if (!signatureSize) return false;
			if (!params.Contains ("i2cp.leaseSetOfflineExpiration")
				&& !params.Contains ("i2cp.leaseSetTransientPublicKey")
				&& !params.Contains ("i2cp.leaseSetOfflineSignature"))
				return signatureSize == identity.GetSignatureLen ()
					&& identity.Verify (buf, signedSize, buf + signedSize);

			// A delegated signer needs all three fields and a valid
			// authorization from this identity at the signed date.
			uint32_t expiration = 0;
			if (!params.Get ("i2cp.leaseSetOfflineExpiration", expiration)
				|| static_cast<uint64_t> (expiration) * 1000 < creationDate)
				return false;
			auto key = params["i2cp.leaseSetTransientPublicKey"];
			uint16_t type = i2p::data::SIGNING_KEY_TYPE_DSA_SHA1;
			if (const auto colon = key.find (':'); colon != std::string_view::npos)
			{
				const auto end = key.data () + colon;
				const auto result = std::from_chars (key.data (), end, type);
				if (result.ec != std::errc { } || result.ptr != end) return false;
				key.remove_prefix (colon + 1);
			}
			std::unique_ptr<i2p::crypto::Verifier> verifier (i2p::data::IdentityEx::CreateVerifier (type));
			if (!verifier || signatureSize != verifier->GetSignatureLen ()) return false;
			const auto keyLen = verifier->GetPublicKeyLen ();
			if (!keyLen || !identity.GetSignatureLen ()) return false;
			std::vector<uint8_t> delegation (6 + keyLen), signature (identity.GetSignatureLen ());
			htobe32buf (delegation.data (), expiration);
			htobe16buf (delegation.data () + 4, type);
			if (i2p::data::Base64ToByteStream (key, delegation.data () + 6, keyLen) != keyLen
				|| i2p::data::Base64ToByteStream (params["i2cp.leaseSetOfflineSignature"], signature) != signature.size ()
				|| !identity.Verify (delegation.data (), delegation.size (), signature.data ()))
				return false;
			verifier->SetPublicKey (delegation.data () + 6);
			return verifier->Verify (buf, signedSize, buf + signedSize);
		}

		struct GetDatePayload
		{
			bool hasVersion = false, hasOptions = false;
			size_t versionOffset = 0, versionSize = 0;
			size_t optionsOffset = 0, optionsSize = 0;
		};

		// GetDate carries an optional length-prefixed version string and,
		// after it, an optional two-byte length-prefixed mapping. Preserve
		// the Java reading rule: an empty body has no version, while any
		// non-empty body with a complete version string has one.
		bool ParseGetDatePayload (const uint8_t * buf, size_t len, GetDatePayload & parsed)
		{
			parsed = { };
			if (!len) return true;
			if (!buf) return false;
			const size_t versionLen = buf[0];
			if (versionLen > len - 1) return false;
			parsed.hasVersion = true;
			parsed.versionOffset = 1;
			parsed.versionSize = versionLen;
			size_t offset = 1 + versionLen;
			if (offset == len) return true;
			if (len - offset < 2) return false;
			parsed.hasOptions = true;
			parsed.optionsSize = bufbe16toh (buf + offset);
			parsed.optionsOffset = offset + 2;
			return parsed.optionsSize == len - parsed.optionsOffset;
		}
	}

	// Authentication gate before a handler or crypto work runs. With an
	// authentication policy configured, an unauthenticated connection
	// may send only GET_DATE (with credentials in its options mapping)
	// and, when strict mode is off, CREATE_SESSION (whose options are
	// located without parsing the identity). The shared verifier budget
	// is charged on denial. A verified principal is pinned to the
	// connection; a CREATE_SESSION principal becomes active only after
	// its signed SessionConfig validates. Credentials are parsed into
	// borrowed views, never through Mapping or any logging path.
	bool I2CPSession::AdmitInitialMessage (uint8_t type)
	{
		if (!m_Owner.m_Auth) return true;
		auto & auth = *m_Owner.m_Auth;
		if (m_Principal && type != I2CP_GET_DATE_MESSAGE) return true;
		auto deny = [&auth]
		{
			auth.Verify ({ }, { });
			return false;
		};
		size_t offset = 0;
		if (type == I2CP_GET_DATE_MESSAGE)
		{
			GetDatePayload date;
			if (!ParseGetDatePayload (m_Payload, m_PayloadLen, date)) return deny ();
			if (!date.hasVersion || !date.hasOptions) return m_Principal || deny ();
			offset = date.optionsOffset - 2; // common mapping prefix read below
		}
		else if (type == I2CP_CREATE_SESSION_MESSAGE && !m_Owner.m_StrictAuth)
		{
			// Locate the options without importing keys or starting
			// cryptographic work on behalf of an unverified caller.
			offset = i2p::data::DEFAULT_IDENTITY_SIZE;
			if (offset > m_PayloadLen) return deny ();
			offset += bufbe16toh (m_Payload + offset - 2);
		}
		else if (!m_Owner.m_StrictAuth
			&& (type == I2CP_DEST_LOOKUP_MESSAGE || type == I2CP_GET_BANDWIDTH_LIMITS_MESSAGE))
		{
			// Java ClientMessageEventListener permits these two
			// unauthenticated requests when PROP_AUTH_STRICT is false.
			// They carry no credentials and do not become a principal.
			return true;
		}
		else
			return deny ();
		if (offset + 2 > m_PayloadLen) return deny ();
		const size_t size = bufbe16toh (m_Payload + offset);
		offset += 2;
		if (size > m_PayloadLen - offset || (type == I2CP_GET_DATE_MESSAGE && size != m_PayloadLen - offset))
			return deny ();
		LoginOptions login;
		if (!login.Parse (m_Payload + offset, size)) return deny ();
		if (!login.supplied && m_Principal) return true;
		const auto principal = auth.Verify (login.user, login.password);
		if (!principal) return false;
		if (m_Principal && m_Principal != principal) return deny ();
		if (type == I2CP_GET_DATE_MESSAGE)
			m_Principal = principal;
		else
			m_PendingPrincipal = principal;
		return true;
	}

	void I2CPSession::HandleMessage ()
	{
		if (m_Terminated.load () || IsOwnerStopping ()) return;
		const auto type = m_Header[I2CP_HEADER_TYPE_OFFSET];
		if (!AdmitInitialMessage (type))
		{
			TerminateInOwnerThread ();
			return;
		}
		auto handler = m_Owner.GetMessagesHandlers ()[type];
		if (!handler)
		{
			LogPrint (eLogError, "I2CP: Unknown I2CP message ", (int)type);
			return;
		}
		// Only these bodies start with a session identifier. Resolve
		// it locally so a different socket cannot select a child.
		switch (type)
		{
		case I2CP_DESTROY_SESSION_MESSAGE:
		case I2CP_RECONFIGURE_SESSION_MESSAGE:
		case I2CP_CREATE_LEASESET_MESSAGE:
		case I2CP_CREATE_LEASESET2_MESSAGE:
		case I2CP_SEND_MESSAGE_MESSAGE:
		case I2CP_SEND_MESSAGE_EXPIRES_MESSAGE:
		case I2CP_RECEIVE_BEGIN_MESSAGE:
		case I2CP_RECEIVE_END_MESSAGE:
		case I2CP_HOST_LOOKUP_MESSAGE:
		case I2CP_BLINDING_INFO_MESSAGE:
			if (m_PayloadLen >= 2 && m_Sessions)
			{
				const auto id = bufbe16toh (m_Payload);
				for (const auto & slot : m_Sessions->children)
					if (slot && slot->GetSessionID () == id)
					{
						auto child = slot;
						(child.get ()->*handler) (m_Payload, m_PayloadLen);
						return;
					}
			}
			break;
		default: break;
		}
		(this->*handler) (m_Payload, m_PayloadLen);
		if (m_PendingPrincipal) TerminateInOwnerThread ();
	}

	void I2CPSession::Terminate ()
	{
		auto authority = LockOwner ();
		if (m_Terminated.load ()) return;
		if (!m_OwnerAuthority->owner)
		{
			if (authority.owns_lock ()) authority.unlock ();
			TerminateInOwnerThread ();
			return;
		}
		if (!m_Owner.IsInServiceThread ())
		{
			if (m_Owner.IsStopping ()) return;
			// The socket and the send queue are owned by the I2CP service
			// thread. A timer or a destination worker reaching this path must
			// not close them (or join the destination) from its own thread.
			auto s = shared_from_this ();
			boost::asio::post (m_Owner.GetService (), [s] () { s->TerminateInOwnerThread (); });
			return;
		}
		TerminateInOwnerThread ();
	}

	void I2CPSession::TerminateInOwnerThread ()
	{
		if (m_Terminated.exchange (true)) return;

		// Stop the read deadline before the socket is closed: the pending
		// timer handler holds a reference to this session and would otherwise
		// keep it alive for up to the full timeout.
		CancelReadTimeout ();
		m_Wire.CancelWrite ();
		m_Incoming.clear ();
		m_Params.CleanUp ();
		m_BlindingStore.reset ();
		if (m_Sessions)
		{
			auto children = std::move (m_Sessions->children);
			for (auto & child : children)
				if (child) child->TerminateInOwnerThread ();
		}
		else if (auto primary = m_Primary.lock ())
			for (auto & child : primary->m_Sessions->children)
				if (child.get () == this) child.reset ();
		std::shared_ptr<I2CPDestination> destination;
		{
			std::lock_guard lock (m_DestinationMutex);
			destination = std::move (m_Destination);
		}
		if (destination) destination->Stop ();
		if (m_Socket)
		{
			boost::system::error_code ec;
			m_Socket->shutdown (boost::asio::ip::tcp::socket::shutdown_both, ec);
			m_Socket->close (ec);
			m_Socket = nullptr;
		}
		{
			std::lock_guard<std::mutex> l (m_SendMutex);
			if (!m_SendQueue.IsEmpty ()) m_SendQueue.CleanUp ();
			m_IsSending = false;
		}
		// No lifetime lock is held while stopping a destination: its worker
		// may be finishing an external send that needs the same authority.
		auto authority = LockOwner ();
		auto sessionID = m_SessionID.exchange (0xFFFF);
		if (sessionID != 0xFFFF && m_OwnerAuthority->owner)
		{
			// Remove exactly the identifier that was inserted, even if a second
			// CREATE SESSION arrived in the meantime.
			m_Owner.RemoveSession (sessionID, this);
			LogPrint (eLogDebug, "I2CP: Session ", sessionID, " terminated");
		}
		// The admission slot is released exactly once, and only when this
		// session was actually charged for one.
		if (m_ConnectionAdmitted && !m_ConnectionReleased.exchange (true) && m_OwnerAuthority->owner)
			m_Owner.ReleaseConnection (this);
	}

	void I2CPSession::SendI2CPMessage (uint8_t type, const uint8_t * payload, size_t len, bool closeAfterFlush)
	{
		auto authority = LockOwner ();
		if (m_Terminated.load () || !m_OwnerAuthority->owner || m_Owner.IsStopping ()) return;
		auto sendBuf = CreateI2CPMessageFrame (type, payload, len);
		if (!sendBuf)
		{
			LogPrint (eLogError, "I2CP: Invalid outbound message body, ", len, " bytes");
			if (closeAfterFlush)
			{
				// Nothing can be flushed, so the caller's teardown must not be
				// skipped because the terminal frame was dropped.
				if (m_Owner.IsInServiceThread ())
					TerminateInOwnerThread ();
				else
				{
					auto s = shared_from_this ();
					boost::asio::post (m_Owner.GetService (), [s] () { s->TerminateInOwnerThread (); });
				}
			}
			return;
		}
		// Build a complete, caller-independent buffer. The service thread is
		// the only place where it is copied into the in-flight buffer or
		// queued.
		const size_t l = sendBuf->len;

		if (m_Owner.IsInServiceThread ())
			QueueI2CPMessage (std::move (sendBuf), l, closeAfterFlush);
		else
		{
			auto s = shared_from_this ();
			boost::asio::post (m_Owner.GetService (), [s, sendBuf = std::move (sendBuf), l, closeAfterFlush] () mutable
				{ s->QueueI2CPMessage (std::move (sendBuf), l, closeAfterFlush); });
		}
	}

	bool I2CPSession::QueueI2CPMessage (
		std::shared_ptr<i2p::stream::SendBuffer> && sendBuf, size_t len, bool closeAfterFlush)
	{
		if (m_Terminated.load () || IsOwnerStopping () || m_CloseAfterFlush.load ()) return false;
		if (!m_Sessions)
		{
			auto primary = m_Primary.lock ();
			return primary && !closeAfterFlush && primary->QueueI2CPMessage (std::move (sendBuf), len, false);
		}
		if (closeAfterFlush)
		{
			// Recorded before the queue decision so a frame that cannot be
			// queued still tears the session down once the current write is
			// done. The reply deadline bounds the flush: a client that stops
			// reading must not pin a session that is already closing.
			m_CloseAfterFlush.store (true);
			ArmReadTimeout (I2CP_BODY_TIMEOUT);
		}
		std::lock_guard<std::mutex> l (m_SendMutex);
		if (m_Terminated.load () || !m_Socket) return false;
		if (m_IsSending)
		{
			if (m_SendQueue.GetSize () + len <= I2CP_MAX_SEND_QUEUE_SIZE)
			{
				m_SendQueue.Add (std::move (sendBuf));
				return true;
			}
			LogPrint (eLogWarning, "I2CP: Send queue size exceeds ", I2CP_MAX_SEND_QUEUE_SIZE);
			return false;
		}
		if (len > sizeof (m_SendBuffer))
		{
			LogPrint (eLogError, "I2CP: Message to send is too long ", len);
			return false;
		}
		memcpy (m_SendBuffer, sendBuf->buf, len);
		m_IsSending = true;
		StartNextI2CPWrite (len);
		return true;
	}

	void I2CPSession::StartNextI2CPWrite (size_t len)
	{
		auto socket = m_Socket;
		if (!socket)
		{
			m_IsSending = false;
			return;
		}
		m_Wire.ArmWrite (*socket,
			[weak = weak_from_this ()]
			{
				if (auto s = weak.lock ()) s->TerminateInOwnerThread ();
			});
		m_Wire.Write (*socket, boost::asio::buffer (m_SendBuffer, len),
			[s = shared_from_this (), socket] (const boost::system::error_code & ecode, std::size_t bytes_transferred)
			{
				s->m_Wire.CancelWrite ();
				s->HandleI2CPMessageSent (ecode, bytes_transferred);
			});
	}

	void I2CPSession::HandleI2CPMessageSent (const boost::system::error_code & ecode, std::size_t)
	{
		if (ecode)
		{
			if (ecode != boost::asio::error::operation_aborted)
			{
				// The completion handler runs on the owner thread.
				TerminateInOwnerThread ();
			}
			return;
		}
		bool terminate = false;
		{
			std::lock_guard<std::mutex> l (m_SendMutex);
			if (m_Terminated.load () || !m_Socket)
			{
				m_IsSending = false;
				return;
			}
			if (!m_SendQueue.IsEmpty ())
			{
				auto len = m_SendQueue.Get (m_SendBuffer, I2CP_MAX_MESSAGE_LENGTH);
				StartNextI2CPWrite (len);
			}
			else
			{
				m_IsSending = false;
				// The queue is drained: a terminal reply has been written, so
				// the teardown may now close the connection. Terminate cannot
				// run under m_SendMutex because it cleans the same queue.
				terminate = m_CloseAfterFlush.load ();
			}
		}
		if (terminate) TerminateInOwnerThread ();
	}

	bool I2CPSession::SetClientVersion (std::string_view version)
	{
		if (version.size () > I2CP_MAX_CLIENT_VERSION_LENGTH) return false;
		std::string copy (version);
		std::lock_guard lock (m_ClientVersion->mutex);
		m_ClientVersion->value = std::move (copy);
		m_ClientVersion->hasVersion = true;
		return true;
	}

	std::optional<std::string> I2CPSession::GetClientVersion () const
	{
		std::lock_guard lock (m_ClientVersion->mutex);
		if (!m_ClientVersion->hasVersion) return std::nullopt;
		return m_ClientVersion->value;
	}

	bool I2CPSession::SupportsVariableLeaseSet () const
	{
		auto version = GetClientVersion ();
		if (!version) return false;
		return I2CPClientSupportsVariableLeaseSet (std::optional<std::string_view> (std::string_view (*version)));
	}

	void I2CPSession::GetDateMessageHandler (const uint8_t * buf, size_t len)
	{
		GetDatePayload date;
		if (!ParseGetDatePayload (buf, len, date))
		{
			LogPrint (eLogWarning, "I2CP: GetDate message is malformed or truncated");
			TerminateInOwnerThread ();
			return;
		}
		if (date.hasOptions)
		{
			LoginOptions options;
			if (!options.Parse (buf + date.optionsOffset, date.optionsSize))
			{
				LogPrint (eLogWarning, "I2CP: GetDate options are malformed");
				TerminateInOwnerThread ();
				return;
			}
		}
		// Java setClientVersion runs only after the full request and
		// options parse, and only when a version field was present.
		// A later versionless GetDate leaves the stored version intact.
		if (date.hasVersion)
		{
			const std::string_view clientVersion (
				reinterpret_cast<const char *> (buf + date.versionOffset), date.versionSize);
			if (!SetClientVersion (clientVersion))
			{
				LogPrint (eLogWarning, "I2CP: GetDate client version is too long");
				TerminateInOwnerThread ();
				return;
			}
		}
		// Java echoes the router version only when the request carried a
		// version string. An empty GetDate keeps the eight-byte date reply.
		constexpr std::string_view version (I2P_VERSION);
		std::array<uint8_t, version.size () + 8 + 1> payload { };
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		htobe64buf (payload.data (), ts);
		size_t size = 8;
		if (date.hasVersion)
			size += i2p::util::Mapping::WriteString (version, payload.data () + 8, payload.size () - 8);
		SendI2CPMessage (I2CP_SET_DATE_MESSAGE, payload.data (), size);
	}

	void I2CPSession::CreateSessionMessageHandler (const uint8_t * buf, size_t len)
	{
		if (GetDestination ())
		{
			if (!m_Sessions) return;
			// A candidate has no socket or assigned ID. An invalid
			// CREATE cannot overwrite any primary session field.
			auto child = std::make_shared<I2CPSession> (m_Owner, nullptr);
			child->m_Sessions.reset ();
			child->m_Primary = shared_from_this ();
			child->m_MessageID = m_MessageID;
			child->m_ClientVersion = m_ClientVersion;
			child->m_Principal = m_Principal;
			child->m_BlindingStore = m_BlindingStore;
			child->CreateSessionMessageHandler (buf, len);
			return;
		}
		auto primary = m_Primary.lock ();
		auto & connection = primary ? *primary : *this;
		if (!connection.m_Sessions || connection.m_Terminated.load ()) return;
		auto & sessions = *connection.m_Sessions;
		auto slot = std::find (sessions.children.begin (), sessions.children.end (), nullptr);
		if (primary && slot == sessions.children.end ())
		{
			SendSessionStatusMessage (eI2CPSessionStatusRefused);
			return;
		}
		auto identity = std::make_shared<i2p::data::IdentityEx> ();
		size_t offset = identity->FromBuffer (buf, len);
		if (!offset)
		{
			LogPrint (eLogError, "I2CP: Create session malformed identity");
			SendSessionStatusMessage (eI2CPSessionStatusInvalid); // invalid
			return;
		}
		if (primary)
		{
			auto parentDestination = primary->GetDestination ();
			const auto parent = parentDestination ? parentDestination->GetIdentity () : nullptr;
			if (!parent)
			{
				SendSessionStatusMessage (eI2CPSessionStatusInvalid);
				return;
			}
			const auto type = identity->GetCryptoKeyType ();
			// Compare typed public keys, excluding random padding.
			const size_t length = type == i2p::data::CRYPTO_KEY_TYPE_ELGAMAL ? 256
				: type >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
					&& type <= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD
				? 32
				: 0;
			if (!length || type != parent->GetCryptoKeyType ()
				|| memcmp (identity->GetEncryptionPublicKey (), parent->GetEncryptionPublicKey (), length))
			{
				SendSessionStatusMessage (eI2CPSessionStatusInvalid);
				return;
			}
		}
		if (offset + 2 > len)
		{
			LogPrint (eLogError, "I2CP: Create session message is too short");
			SendSessionStatusMessage (eI2CPSessionStatusInvalid); // invalid
			return;
		}
		uint16_t optionsSize = bufbe16toh (buf + offset);
		offset += 2;
		if (optionsSize > len - offset)
		{
			LogPrint (eLogError, "I2CP: Options size ", optionsSize, "exceeds message size");
			SendSessionStatusMessage (eI2CPSessionStatusInvalid); // invalid
			return;
		}
		i2p::util::Mapping params;
		LoginOptions login;
		if (!login.Parse (buf + offset, optionsSize, &params))
		{
			SendSessionStatusMessage (eI2CPSessionStatusInvalid);
			return;
		}
		if (m_Owner.m_Auth && m_Principal && login.supplied
			&& m_Owner.m_Auth->Verify (login.user, login.password) != m_Principal)
		{
			connection.TerminateInOwnerThread ();
			return;
		}
		offset += optionsSize; // options
		const bool isSendAccepted = primary
			? primary->m_IsSendAccepted.load ()
			: !boost::algorithm::iequals (params[I2CP_PARAM_MESSAGE_RELIABILITY], "none");

		if (VerifySessionConfig (*identity, params, buf, len, offset))
		{
			if (m_PendingPrincipal) m_Principal = std::exchange (m_PendingPrincipal, 0);
			if (m_Owner.m_Auth && !m_Principal) return;
			if (m_Owner.FindSessionByIdentHash (identity->GetIdentHash ()))
			{
				SendSessionStatusMessage (eI2CPSessionStatusDuplicate);
				return;
			}
			if (primary)
			{
				// Java copies the primary options and applies the child's
				// overrides. Credentials were stripped from both mappings.
				for (const auto & [name, value] : primary->m_Params.GetOptions ())
					if (!params.Contains (name)) params.Insert (name, value);
			}
			// Check the effective options after primary inheritance and before
			// allocating a destination or reserving a session identifier.
			if (!params.EncodedSize () || !i2p::tunnel::TunnelPool::ValidPeerLists (
					params[I2CP_PARAM_EXPLICIT_PEERS], params[I2CP_PARAM_TRUSTED_ROUTERS]))
			{
				SendSessionStatusMessage (eI2CPSessionStatusInvalid);
				return;
			}
			std::shared_ptr<I2CPDestination> destination;
			try
			{
				destination = m_Owner.IsSingleThread ()
					? std::make_shared<I2CPDestination> (
						  m_Owner.GetService (), shared_from_this (), identity, true, true, params)
					: std::make_shared<RunnableI2CPDestination> (shared_from_this (), identity, true, params);
			}
			catch (const std::invalid_argument &)
			{
				// Reject the entire signed policy. Never report option values
				// or retain rejected credentials for a subsequent child.
				SendSessionStatusMessage (eI2CPSessionStatusInvalid);
				return;
			}
			// Reserve a fresh, non-sentinel identifier and insert atomically.
			// The local variable is never written to m_SessionID until
			// InsertSession has accepted it.
			bool inserted = false;
			for (int attempt = 0; attempt < 32 && !inserted; attempt++)
			{
				uint16_t sessionID = 0xFFFF;
				if (RAND_bytes ((uint8_t *)&sessionID, sizeof (sessionID)) != 1) break;
				if (sessionID == 0xFFFF || sessions.assigned.test (sessionID)) continue;
				inserted = m_Owner.InsertSession (shared_from_this (), sessionID);
			}
			if (inserted)
			{
				sessions.assigned.set (GetSessionID ());
				if (primary) *slot = shared_from_this ();
				{
					std::lock_guard lock (m_DestinationMutex);
					m_Destination = destination;
				}
				m_IsSendAccepted.store (isSendAccepted);
				m_FastReceive.store (primary ? primary->m_FastReceive.load ()
											 : boost::algorithm::iequals (params["i2cp.fastReceive"], "true"));
				if (!primary) m_Params = std::move (params);
				LogPrint (eLogDebug, "I2CP: Session ", GetSessionID (), " created");
				try
				{
					destination->Start ();
					if (!SendSessionStatusMessage (eI2CPSessionStatusCreated)) TerminateInOwnerThread ();
				}
				catch (...)
				{
					TerminateInOwnerThread ();
					throw;
				}
			}
			else
			{
				// The failed candidate never became visible and no identifier
				// was assigned to this session.
				destination->Stop ();
				LogPrint (eLogError, "I2CP: Session could not be inserted");
				SendSessionStatusMessage (eI2CPSessionStatusRefused);
			}
		}
		else
		{
			LogPrint (eLogError, "I2CP: Create session signature verification failed");
			SendSessionStatusMessage (eI2CPSessionStatusInvalid); // invalid
		}
	}

	void I2CPSession::DestroySessionMessageHandler (const uint8_t * buf, size_t len)
	{
		if (len != 2 || GetSessionID () == 0xFFFF || bufbe16toh (buf) != GetSessionID ()) return;
		LogPrint (eLogDebug, "I2CP: Session ", m_SessionID.load (), " destroyed");
		if (!m_Sessions)
		{
			SendSessionStatusMessage (eI2CPSessionStatusDestroyed);
			TerminateInOwnerThread ();
			return;
		}
		// The SESSION STATUS DESTROYED reply is terminal: the connection is
		// closed only after the frame has been written (Java writes the
		// status before it stops the reader), and the reply deadline bounds
		// a client that stops reading.
		SendSessionStatusMessage (eI2CPSessionStatusDestroyed, true);
	}

	void I2CPSession::ReconfigureSessionMessageHandler (const uint8_t * buf, size_t len)
	{
		I2CPSessionStatus status = eI2CPSessionStatusInvalid; // rejected
		auto destination = PinDestination ();
		if (len > sizeof (uint16_t))
		{
			const uint16_t sessionID = bufbe16toh (buf);
			if (sessionID == m_SessionID.load () && destination)
			{
				constexpr size_t base = sizeof (uint16_t);
				i2p::data::IdentityEx ident;
				const size_t identLen = ident.FromBuffer (buf + base, len - base);
				const auto identity = destination->GetIdentity ();
				if (!identLen || !identity)
					LogPrint (eLogError, "I2CP: Malformed reconfigure destination");
				else if (ident != *identity)
					LogPrint (eLogError, "I2CP: Reconfigure destination mismatch");
				else if (len - base < identLen + sizeof (uint16_t))
					LogPrint (eLogError, "I2CP: Reconfigure message is too short");
				else
				{
					const size_t optionsOffset = base + identLen + sizeof (uint16_t);
					const uint16_t optssize = bufbe16toh (buf + base + identLen);
					const size_t dateOffset = optionsOffset + optssize;
					if (dateOffset > len)
					{
						LogPrint (eLogError, "I2CP: Reconfigure message length mismatch");
					}
					else
					{
						i2p::util::Mapping opts;
						LoginOptions login;
						if (!login.Parse (buf + optionsOffset, optssize, &opts))
						{
							SendSessionStatusMessage (eI2CPSessionStatusInvalid);
							return;
						}
						if (VerifySessionConfig (ident, opts, buf + base, len - base, dateOffset - base)
							&& (!m_Owner.m_Auth || (m_Principal && (!login.supplied
								|| m_Owner.m_Auth->Verify (login.user, login.password) == m_Principal))))
						{
							// Stage the merged primary options before changing the
							// pool. Bound retained options across repeated updates.
							// Only a successful update can affect future children.
							if (m_Sessions)
								for (const auto & [name, value] : m_Params.GetOptions ())
									if (!opts.Contains (name)) opts.Insert (name, value);
							if (opts.EncodedSize () && destination->Reconfigure (opts))
							{
								if (m_Sessions) m_Params = std::move (opts);
								LogPrint (eLogInfo, "I2CP: Reconfigured destination");
								status = eI2CPSessionStatusUpdated; // updated
							}
							else
								LogPrint (eLogWarning, "I2CP: Failed to reconfigure destination");
						}
						else
							LogPrint (eLogError, "I2CP: Invalid reconfigure session config");
					}
				}
			}
			else
				LogPrint (eLogError, "I2CP: Session mismatch");
		}
		else
			LogPrint (eLogError, "I2CP: Short message");
		SendSessionStatusMessage (status);
	}

	bool I2CPSession::SendSessionStatusMessage (I2CPSessionStatus status, bool closeAfterFlush)
	{
		if (m_PendingPrincipal) return false;
		uint8_t buf[3];
		htobe16buf (buf, m_SessionID.load ());
		buf[2] = (uint8_t)status;
		auto frame = CreateI2CPMessageFrame (I2CP_SESSION_STATUS_MESSAGE, buf, sizeof (buf));
		return frame && QueueI2CPMessage (std::move (frame), I2CP_HEADER_SIZE + sizeof (buf), closeAfterFlush);
	}

	void I2CPSession::SendMessageStatusMessage (uint32_t nonce, I2CPMessageStatus status, uint16_t sessionID)
	{
		if (!nonce) return; // don't send status with zero nonce
		// i2cp.messageReliability=none suppresses every outbound
		// MessageStatus for this connection, including Accepted and
		// terminal failures, while payload delivery continues normally.
		if (!m_IsSendAccepted.load (std::memory_order_relaxed)) return;
		uint8_t buf[15];
		if (sessionID == 0xFFFF) sessionID = m_SessionID.load ();
		htobe16buf (buf, sessionID);
		htobe32buf (buf + 2, m_MessageID->fetch_add (1));
		buf[6] = (uint8_t)status;
		memset (buf + 7, 0, 4); // size
		htobe32buf (buf + 11, nonce);
		SendI2CPMessage (I2CP_MESSAGE_STATUS_MESSAGE, buf, 15);
	}

	// Full-identity hash: the same value IdentityEx derives for a
	// destination and LeaseSet::GetIdentHash() returns for the cached
	// lease set, so inserts and lookups agree for every key type.
	i2p::data::IdentHash GetI2CPRoutingSessionKey (const uint8_t * identity, size_t len)
	{
		i2p::data::IdentHash key;
		if (!identity || !len || !SHA256 (identity, len, key)) key.Fill (0);
		return key;
	}

	void I2CPSession::AddRoutingSession (const std::shared_ptr<const i2p::data::LeaseSet> & record,
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> remoteSession)
	{
		if (!remoteSession || !record || !record->GetIdentity () || record->IsExpired ()) return;
		remoteSession->SetAckRequestInterval (I2CP_SESSION_ACK_REQUEST_INTERVAL);
		CachedRoutingSession replacement { std::move (remoteSession), record };
		std::lock_guard<std::mutex> l (m_RoutingSessionsMutex);
		if (m_Terminated.load ()) return;
		std::swap (m_RoutingSessions[record->GetIdentHash ()], replacement);
	}

	void I2CPSession::CleanupRoutingSessions ()
	{
		std::vector<CachedRoutingSession> retired;
		std::lock_guard<std::mutex> l (m_RoutingSessionsMutex);
		for (auto it = m_RoutingSessions.begin (); it != m_RoutingSessions.end ();)
		{
			if (it->second.record.expired () || it->second.session->IsTerminated ())
			{
				retired.push_back (std::move (it->second));
				it = m_RoutingSessions.erase (it);
			}
			else
				it++;
		}
	}

	void I2CPSession::CreateLeaseSetMessageHandler (const uint8_t * buf, size_t len)
	{
		if (len < 2)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage is too short ", len);
			return;
		}
		const uint16_t sessionID = bufbe16toh (buf);
		if (sessionID != m_SessionID.load ())
		{
			LogPrint (eLogError, "I2CP: Unexpected sessionID ", sessionID);
			return;
		}
		auto destination = PinDestination ();
		if (!destination)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage without a session destination");
			return;
		}
		const uint64_t requestGeneration = destination->GetActiveLeaseSetRequestGeneration ();
		auto identity = destination->GetIdentity ();
		if (!identity)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage without a session identity");
			return;
		}
		// Java reads the signing private key with the session destination's
		// signature type and the encryption private key with its crypto type.
		// A LeaseSet (CLS1) is ElGamal-encrypted by definition, so a
		// destination that is not an ElGamal destination must publish through
		// CLS2 instead.
		const size_t signingKeyLen = identity->GetSigningPrivateKeyLen ();
		if (identity->GetCryptoKeyType () != i2p::data::CRYPTO_KEY_TYPE_ELGAMAL
			|| identity->GetSigningKeyType () != i2p::data::SIGNING_KEY_TYPE_DSA_SHA1
			|| signingKeyLen != i2p::crypto::DSA_PRIVATE_KEY_LENGTH || !signingKeyLen)
		{
			// Fail closed: the per-signature-type wire layout is only certain
			// for DSA here, and a mis-sized offset would install an unrelated
			// scalar as the destination's encryption key. DSA-only install
			// (residual risk tracked in the audit notes) is preferable to
			// guessing.
			LogPrint (eLogError, "I2CP: CreateLeaseSet for signing type ", (int)identity->GetSigningKeyType (),
				" and crypto type ", (int)identity->GetCryptoKeyType (), " is not supported; use CreateLeaseSet2");
			return;
		}
		const size_t encryptionKeyLen = 256; // ElGamal private key on the wire
		const size_t offset = 2 + signingKeyLen + encryptionKeyLen;
		if (len < offset + 1)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage is too short ", len);
			return;
		}
		// The embedded LeaseSet must belong to this session's destination and
		// carry a valid signature over the whole structure.
		i2p::data::IdentityEx embedded (buf + offset, len - offset);
		if (!embedded.GetFullLen () || embedded.GetFullLen () > len - offset)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage has no LeaseSet identity");
			return;
		}
		if (embedded.GetIdentHash () != identity->GetIdentHash ())
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSetMessage is for a foreign destination");
			return;
		}
		uint64_t expires = 0;
		if (!i2p::data::LeaseSetBufferValidate (buf + offset, len - offset, expires))
		{
			LogPrint (eLogError, "I2CP: Invalid LeaseSet in CreateLeaseSetMessage");
			return;
		}
		// Java compares the private key with the signed LeaseSet key.
		// The embedded Destination was matched independently above.
		if (len - offset - embedded.GetFullLen () < 256) return;
		const uint8_t * advertisedKey = buf + offset + embedded.GetFullLen ();
		const uint8_t * encryptionKey = buf + 2 + signingKeyLen;
		auto preparedKey = destination->PrepareEncryptionPrivateKey (
			i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, encryptionKey, encryptionKeyLen);
		if (!preparedKey || !BindPreparedKey (*preparedKey, { advertisedKey, 256 }))
		{
			LogPrint (eLogError, "I2CP: Invalid LeaseSet encryption key pair");
			return;
		}
		destination->PublishLeaseSet (
			std::make_shared<i2p::data::LocalLeaseSet> (identity, buf + offset, len - offset), expires,
			requestGeneration, { std::move (preparedKey) });
	}

	void I2CPSession::CreateLeaseSet2MessageHandler (const uint8_t * buf, size_t len)
	{
		if (len < 3)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSet2Message is too short ", len);
			return;
		}
		const uint16_t sessionID = bufbe16toh (buf);
		if (sessionID != m_SessionID.load ())
		{
			LogPrint (eLogError, "I2CP: Unexpected sessionID ", sessionID);
			return;
		}
		auto destination = PinDestination ();
		if (!destination)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSet2Message without a session destination");
			return;
		}
		const uint64_t requestGeneration = destination->GetActiveLeaseSetRequestGeneration ();
		size_t offset = 2;
		const uint8_t storeType = buf[offset];
		offset++; // store type
		i2p::data::LeaseSet2 ls (storeType, buf + offset, len - offset); // outer layer only for encrypted
		if (!ls.IsValid ())
		{
			LogPrint (eLogError, "I2CP: Invalid LeaseSet2 of type ", storeType);
			return;
		}
		// Check the selected session before installing any keys. A
		// valid signature alone can belong to a sibling destination.
		const auto identity = destination->GetIdentity ();
		if (!identity)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSet2Message without a session identity");
			return;
		}
		if (storeType == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		{
			i2p::data::BlindedPublicKey blinded (identity, false, destination->GetLeaseSetSecret ());
			char date[9] { };
			i2p::util::GetDateString (ls.GetPublishedTimestamp (), date);
			if (!blinded.IsValid () || (blinded.RequiresSecret () && !blinded.HasSecret ())
				|| !ls.IsStoreKey (blinded.GetStoreHash (date)))
			{
				LogPrint (eLogError, "I2CP: Encrypted LeaseSet2 does not match the session destination");
				return;
			}
		}
		else if (!ls.IsStoreKey (identity->GetIdentHash ()))
		{
			LogPrint (eLogError, "I2CP: LeaseSet2 does not match the session destination");
			return;
		}
		offset += ls.GetBufferLen ();
		if (storeType == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
		{
			// A MetaLeaseSet2 carries no private-key list on the wire (Java's
			// CreateLeaseSet2Message writes one only for key-bearing store
			// types), so requiring a count byte here rejected every valid meta
			// message.
			if (offset != len)
			{
				LogPrint (eLogError, "I2CP: CreateLeaseSet2Message has trailing bytes");
				return;
			}
			destination->LeaseSet2Created (
				storeType, ls.GetBuffer (), ls.GetBufferLen (), ls.GetExpirationTime (), requestGeneration);
			return;
		}
		auto candidate = destination->PrepareLeaseSet2 (storeType, ls.GetBuffer (), ls.GetBufferLen ());
		if (!candidate) return;
		// Java's ClientMessageEventListener compares the ordered key
		// sections after opening an encrypted publication. Its outer
		// record cannot authorize private keys on its own.
		const i2p::data::LeaseSet2 * advertised = &ls;
		std::unique_ptr<i2p::data::LeaseSet2> decrypted;
		if (storeType == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		{
			auto inner = candidate->GetInnerLeaseSet ();
			if (!inner || !inner->GetBuffer ()) return;
			decrypted = std::make_unique<i2p::data::LeaseSet2> (
				inner->GetStoreType (), inner->GetBuffer (), inner->GetBufferLen (), false);
			if (!decrypted->IsValid () || !decrypted->GetIdentity ()
				|| decrypted->GetIdentHash () != identity->GetIdentHash ()
				|| decrypted->GetBufferLen () != inner->GetBufferLen ())
				return;
			advertised = decrypted.get ();
		}
		// private keys
		if (offset >= len)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSet2Message is too short for private keys");
			return;
		}
		const size_t numPrivateKeys = buf[offset++];
		if (numPrivateKeys != advertised->GetNumEncryptionKeys ())
		{
			LogPrint (eLogError, "I2CP: LeaseSet2 key count does not match private keys");
			return;
		}
		std::vector<std::pair<i2p::data::CryptoKeyType, SecureBytes>> stagedKeys;
		stagedKeys.reserve (numPrivateKeys);
		std::set<uint16_t> keyTypes;
		for (size_t i = 0; i < numPrivateKeys; i++)
		{
			if (offset + 4 > len)
			{
				LogPrint (eLogError, "I2CP: CreateLeaseSet2Message private key header is truncated");
				return;
			}
			const uint16_t keyType = bufbe16toh (buf + offset);
			offset += 2; // encryption type
			const uint16_t keyLen = bufbe16toh (buf + offset);
			offset += sizeof (uint16_t); // private key length
			const size_t expected = GetI2CPPrivateKeyLen (keyType);
			if (!expected || keyLen != expected || offset + keyLen > len)
			{
				LogPrint (eLogError, "I2CP: bad private key length ", keyLen, " for type ", keyType);
				return;
			}
			if (!keyTypes.insert (keyType).second)
			{
				LogPrint (eLogError, "I2CP: duplicate private key type ", keyType);
				return;
			}
			if (keyType != advertised->GetEncryptionKeyType (i))
			{
				LogPrint (eLogError, "I2CP: LeaseSet2 key type does not match private key ", i);
				return;
			}
			stagedKeys.emplace_back (
				static_cast<i2p::data::CryptoKeyType> (keyType), SecureBytes (buf + offset, buf + offset + keyLen));
			offset += keyLen;
		}
		if (offset != len)
		{
			LogPrint (eLogError, "I2CP: CreateLeaseSet2Message has trailing bytes");
			return;
		}
		// Validate and construct every key before mutating destination state.
		// The advertised-key comparison and provider/decryptor checks are part
		// of this preflight, so a rejected set leaves the previous key map and
		// published LeaseSet unchanged.
		std::vector<std::shared_ptr<i2p::crypto::LocalEncryptionKey>> preparedKeys;
		preparedKeys.reserve (stagedKeys.size ());
		for (const auto & key : stagedKeys)
		{
			auto prepared
				= destination->PrepareEncryptionPrivateKey (key.first, key.second.data (), key.second.size ());
			if (!prepared)
			{
				LogPrint (eLogError, "I2CP: failed to prepare LeaseSet2 encryption key type ", (int)key.first);
				return;
			}
			if (!BindPreparedKey (*prepared, advertised->GetEncryptionKey (preparedKeys.size ())))
			{
				LogPrint (eLogError, "I2CP: LeaseSet2 key type ", (int)key.first, " does not match the private key");
				return;
			}
			preparedKeys.push_back (std::move (prepared));
		}
		destination->PublishLeaseSet (
			std::move (candidate), ls.GetExpirationTime (), requestGeneration, std::move (preparedKeys));
	}

	void I2CPSession::SendMessageMessageHandler (const uint8_t * buf, size_t len)
	{
		SendMessageRequest (buf, len, false);
	}

	void I2CPSession::SendMessageExpiresMessageHandler (const uint8_t * buf, size_t len)
	{
		// flags(2) and expiration(6) follow the nonce; keep them instead of
		// truncating them away. The expiration is enforced as a deadline and
		// the flags are carried through the request.
		SendMessageRequest (buf, len, true);
	}

	void I2CPSession::SendMessageRequest (const uint8_t * buf, size_t len, bool withExpiration)
	{
		I2CPSendMessageRequest request;
		if (!ParseI2CPSendMessage (buf, len, withExpiration, request))
		{
			// The control connection stays open: a single malformed send is not
			// a protocol violation. A status reply needs the nonce, which a
			// malformed layout does not reliably expose, so only log.
			LogPrint (eLogError, "I2CP: Malformed send message ", len);
			if (request.hasNonce)
				SendMessageStatusMessage (request.nonce, eI2CPMessageStatusBadMessage, request.sessionID);
			return;
		}
		auto destination = PinDestination ();
		const auto admitted = I2CPSendPolicy::Clock::now ();
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (request.flags & 0xf800) reservedHints.fetch_add (1, std::memory_order_relaxed);
		if (request.flags & 0x0600) reliabilityHints.fetch_add (1, std::memory_order_relaxed);
		switch (CheckI2CPSendMessage (request, m_SessionID.load (), destination != nullptr, now))
		{
		case I2CPSendMessageCheck::BadSession:
			LogPrint (eLogWarning, "I2CP: Send message for an unknown session ", request.sessionID);
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusBadSession, request.sessionID);
			return;
		case I2CPSendMessageCheck::BadMessage:
			LogPrint (eLogError, "I2CP: Send message has no usable destination or payload");
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusBadMessage, request.sessionID);
			return;
		case I2CPSendMessageCheck::BadOptions:
			LogPrint (eLogWarning, "I2CP: Send message has invalid option flags");
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusBadOptions, request.sessionID);
			return;
		case I2CPSendMessageCheck::Expired:
			// Java answers SendFailureExpired() without touching the tunnel
			// pool.
			ComponentEvent (DiagnosticComponent::I2CP, eLogDebug, "I2CP: Send message expired");
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusSendFailureExpired);
			return;
		case I2CPSendMessageCheck::Ok: break;
		}
		// Never log the wire operand. Per-message reliability hints cannot
		// override the owning session's status contract.
		auto identity = std::make_shared<i2p::data::IdentityEx> (request.identity, request.identityLen);
		if (!identity->IsValid () || identity->GetFullLen () != request.identityLen)
		{
			LogPrint (eLogWarning, "I2CP: Send message has an invalid destination");
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusDestinationFailure, request.sessionID);
			return;
		}
		// The cache is indexed by the parsed identity hash, so every
		// signature/crypto type keys its own entry and a crafted identity
		// cannot reuse another peer's session.
		const auto remoteIdentHash = GetI2CPRoutingSessionKey (request.identity, request.identityLen);
		if (remoteIdentHash.IsZero () || remoteIdentHash != identity->GetIdentHash ())
		{
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusDestinationFailure, request.sessionID);
			return;
		}
		const auto policy = I2CPSendPolicy::FromEpoch (request.expiration, now, admitted, request.flags);
		const bool trackStatus = m_IsSendAccepted.load (std::memory_order_relaxed) && request.nonce != 0;
		uint32_t deliveryToken = 0;
		if (trackStatus)
		{
			I2CPMessageStatus failure = eI2CPMessageStatusGuaranteedFailure;
			if (!destination->BeginDelivery (request.nonce, policy, deliveryToken, failure))
			{
				SendMessageStatusMessage (request.nonce, failure);
				return;
			}
			SendMessageStatusMessage (request.nonce, eI2CPMessageStatusAccepted);
		}
		auto failDelivery = [destination, deliveryToken] (I2CPMessageStatus status)
		{
			if (deliveryToken) destination->FailDelivery (deliveryToken, status);
		};
		auto canDeliver = [&]
		{
			if (!policy.Expired () && destination->IsDeliveryPending (deliveryToken)) return true;
			failDelivery (eI2CPMessageStatusSendFailureExpired);
			return false;
		};
		if (!canDeliver ()) return;
		if (auto ownIdentity = destination->GetIdentity ())
		{
			if (ownIdentity->GetIdentHash () == remoteIdentHash)
			{
				failDelivery (eI2CPMessageStatusLoopback);
				return;
			}
		}
		// Local delivery precedes tunnel readiness: Java's ClientManager
		// routes another local client runner before creating an outbound job.
		auto localSession = m_Owner.FindSessionByIdentHash (remoteIdentHash);
		if (!localSession)
		{
			auto * server = i2p::client::context.GetI2CPServer ();
			if (server && server != &m_Owner) localSession = server->FindSessionByIdentHash (remoteIdentHash);
		}
		if (localSession)
		{
			if (localSession.get () == this)
			{
				failDelivery (eI2CPMessageStatusLoopback);
				return;
			}
			if (!canDeliver ()) return;
			const bool delivered = localSession->SendMessagePayloadMessage (request.payload, request.payloadLen);
			failDelivery (delivered ? eI2CPMessageStatusLocalSuccess : eI2CPMessageStatusLocalFailure);
			return;
		}
		if (auto localDestination = i2p::client::context.FindLocalDestination (remoteIdentHash))
		{
			if (!canDeliver ()) return;
			const bool delivered = localDestination->DeliverLocalI2CPPayload (request.payload, request.payloadLen);
			failDelivery (delivered ? eI2CPMessageStatusLocalSuccess : eI2CPMessageStatusLocalFailure);
			return;
		}
		if (auto failure = destination->CheckLocalSendFailure (deliveryToken != 0))
		{
			ComponentEvent (DiagnosticComponent::I2CP, eLogInfo, "I2CP: Local destination is not ready");
			failDelivery (*failure);
			return;
		}
		std::shared_ptr<const i2p::data::BlindedPublicKey> blinded;
		SecureBytes secret;
		{
			// Match the unblinded signing key of the wire identity
			// (TYPE_DEST and TYPE_KEY records both carry it). Consult
			// the connection registry and the router-wide store so a
			// BlindingInfo received on another session or over SAM is
			// honored. Never retry a registered target in clear.
			if (identity->GetSigningPublicKeyBuffer ())
			{
				I2CPBlindingInfo info;
				bool found = m_BlindingStore
					&& FindI2CPBlindingInfoBySigningKeyInStore (*m_BlindingStore, identity->GetSigningKeyType (),
						identity->GetSigningPublicKeyBuffer (), identity->GetSigningPublicKeyLen (), info);
				if (!found)
					found = FindI2CPBlindingInfoBySigningKey (identity->GetSigningKeyType (),
						identity->GetSigningPublicKeyBuffer (), identity->GetSigningPublicKeyLen (), info);
				if (found)
				{
					if ((info.identity && info.identity->GetIdentHash () != remoteIdentHash)
						|| (info.hasSecret && info.secret.empty ()) || (!info.hasSecret && !info.secret.empty ()))
					{
						// FLAG_SECRET with an empty value is missing
						// secret material; never derive the unsecreted
						// store key as a fallback.
						failDelivery (eI2CPMessageStatusNoLeaseSet);
						return;
					}
					blinded = std::make_shared<i2p::data::BlindedPublicKey> (identity,
						info.authType != eI2CPBlindingAuthNone,
						info.hasSecret ? std::string_view (info.secret) : std::string_view { });
					CopyI2CPBlindingAuthSecret (info, secret);
				}
			}
		}
		// A cached session can refuse the send. Its fallback must still
		// use the same daily address and destination generation.
		const auto lookup = destination->PrepareBlindedLookup (blinded);
		if (blinded && (!lookup.IsCurrent (*destination) || (blinded->RequiresClientAuth () && secret.size () != 32)))
		{
			failDelivery (eI2CPMessageStatusNoLeaseSet);
			return;
		}
		// Resolve credentials before trying a cached route. Even identical
		// tunnel and lease fields can belong to a newer signed record with
		// a different encryption key. Check that binding outside the map.
		CachedRoutingSession cached;
		{
			std::lock_guard lock (m_RoutingSessionsMutex);
			auto it = m_RoutingSessions.find (remoteIdentHash);
			if (it != m_RoutingSessions.end ()) cached = it->second;
		}
		if (cached.session && !cached.session->IsTerminated () && cached.session->IsReadyToSend ())
		{
			const auto key = blinded ? lookup.StoreHash () : remoteIdentHash;
			if (key.IsZero ())
			{
				failDelivery (eI2CPMessageStatusNoLeaseSet);
				return;
			}
			const auto record = cached.record.lock ();
			if (record && record == destination->FindSendLeaseSet (remoteIdentHash, lookup, secret)
				&& MatchesLookupKey (*record, key, blinded != nullptr,
					blinded && (blinded->RequiresClientAuth () || !secret.empty ()), blinded && blinded->RequiresSecret ())
				&& (!blinded || destination->BindBlindedReply (lookup, !secret.empty ()) (record))
				&& record->GetIdentHash () == remoteIdentHash)
			{
				const auto status = destination->SendMsgTracked (
					request.payload, request.payloadLen, cached.session, policy, deliveryToken, record, key);
				if (status == eI2CPMessageStatusGuaranteedSuccess) return;
			}
		}
		destination->SendMsgToTracked (request.payload, request.payloadLen, remoteIdentHash, request.nonce,
			lookup, std::move (secret), policy, deliveryToken);
	}

	void I2CPSession::HostLookupMessageHandler (const uint8_t * buf, size_t len)
	{
		if (len < 11)
		{
			LogPrint (eLogError, "I2CP: HostLookup message is too short ", len);
			return;
		}
		I2CPHostLookupRequest request;
		const auto parsed = ParseI2CPHostLookupMessage (buf, len, request);
		if (parsed == I2CPHostLookupParse::Malformed)
		{
			LogPrint (eLogError, "I2CP: Malformed HostLookup message type ", (int)request.lookupType, " length ", len);
			SendHostReplyMessage (request.requestID, request.sessionID, nullptr);
			return;
		}
		if (parsed == I2CPHostLookupParse::Unsupported)
		{
			LogPrint (eLogError, "I2CP: HostLookup request type ", (int)request.lookupType, " is not supported");
			SendHostReplyMessage (
				request.requestID, request.sessionID, nullptr, false, eI2CPHostReplyLookupTypeUnsupported);
			return;
		}
		const uint16_t sessionID = request.sessionID;
		const uint32_t requestID = request.requestID;
		const auto admittedSession = GetSessionID ();
		// 0xFFFF means a lookup without a session.
		if (sessionID != admittedSession && sessionID != 0xFFFF)
		{
			LogPrint (eLogError, "I2CP: HostLookup for unexpected session ", sessionID);
			SendHostReplyMessage (requestID, sessionID, nullptr);
			return;
		}
		auto ownDestination = PinDestination ();
		i2p::data::IdentHash ident { };
		std::shared_ptr<const i2p::data::BlindedPublicKey> blinded;
		I2CPBlindingInfo blindingInfo;
		bool haveInfo = false;
		auto findInfo = [&] (const i2p::data::BlindedPublicKey & key)
		{
			return (m_BlindingStore && FindI2CPBlindingInfoByBlindedKey (key, blindingInfo, *m_BlindingStore))
				|| FindI2CPBlindingInfoByBlindedKey (key, blindingInfo);
		};
		bool fromBlindedName = false;
		if (request.hasHost)
		{
			// Bind a secret-flagged label during parsing. The address
			// book cannot resolve connection-private credentials itself.
			uint8_t failure = eI2CPHostReplyFailure;
			auto addr = i2p::client::context.GetAddressBook ().GetAddress (request.host,
				[&] (const i2p::data::BlindedPublicKey & probe, SecureBytes & secret)
				{
					if (!ownDestination && m_Principal) return;
					haveInfo = findInfo (probe);
					if (haveInfo && blindingInfo.hasSecret) secret.assign (blindingInfo.secret);
					if (secret.empty ())
						failure = GetI2CPHostReplyResultForBlinding (blindingInfo.authType, probe.RequiresClientAuth (),
							blindingInfo.authPrivateKey.size () == 32, true, false);
				});
			if (!addr)
			{
				// Never log client-supplied host text.
				LogPrint (eLogError, "I2CP: HostLookup address lookup failed, length ", request.host.size ());
				SendHostReplyMessage (requestID, sessionID, nullptr, request.requestOptions, failure);
				return;
			}
			if (addr->IsIdentHash ())
				ident = addr->identHash;
			else if (addr->blindedPublicKey)
			{
				blinded = addr->blindedPublicKey;
				fromBlindedName = true;
			}
			else
			{
				LogPrint (eLogError, "I2CP: HostLookup address has no destination");
				SendHostReplyMessage (requestID, sessionID, nullptr);
				return;
			}
		}
		else if (request.lookupType == 4)
		{
			// Java LookupDestJob returns the supplied Destination directly
			// (type 4 always requests LS2 options); it does not turn that
			// request into a blinded lookup even when BlindingInfo exists.
			auto resolvedIdentity = std::make_shared<i2p::data::IdentityEx> (request.identity, request.identityLen);
			if (!request.identity || !request.identityLen || !resolvedIdentity->IsValid ()
				|| resolvedIdentity->GetFullLen () != request.identityLen)
			{
				LogPrint (eLogError, "I2CP: HostLookup destination is malformed");
				SendHostReplyMessage (requestID, sessionID, nullptr);
				return;
			}
			std::vector<uint8_t> options;
			// Include the locally cached standard LeaseSet2 options when
			// present, otherwise an empty Mapping as Java does.
			std::shared_ptr<LeaseSetDestination> destination = ownDestination;
			if (!destination) destination = i2p::client::context.GetSharedLocalDestination ();
			auto ls = destination ? destination->FindLeaseSet (request.hash) : nullptr;
			if (ls && ls->GetIdentity () && ls->GetIdentHash () == request.hash
				&& ls->GetStoreType () == i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2)
			{
				if (const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (ls.get ()))
				{
					const auto & properties = ls2->GetProperties ();
					if (!properties.IsEmpty ())
					{
						options.resize (4096);
						options.resize (properties.ToBuffer (options.data (), options.size ()));
					}
				}
			}
			if (options.empty ()) options = { 0, 0 };
			auto payload = BuildI2CPHostReplyPayload (requestID, sessionID, std::move (resolvedIdentity), options);
			SendI2CPMessage (I2CP_HOST_REPLY_MESSAGE, payload.data (), payload.size ());
			return;
		}
		else
		{
			// Java LookupDestJob only derives a blinded target from an
			// explicit .b33 name or an already-blinded hash. A plain hash
			// lookup is never auto-blinded from a key-only BlindingInfo
			// record.
			ident = request.hash;
		}

		// Forward destination-hash lookup for send/host lookup consumers:
		// only an entry that carries a full IdentityEx destination maps an
		// unblinded destination hash to its current blinded store key.
		// Key-only entries never auto-map.
		if (!blinded && !ident.IsZero ())
		{
			if (m_Principal && m_BlindingStore
				&& FindI2CPBlindingInfoByDestinationHashInStore (*m_BlindingStore, ident, blindingInfo))
			{
				haveInfo = true;
				// Bind the stored secret below, after checking the session.
				blinded = std::make_shared<i2p::data::BlindedPublicKey> (
					blindingInfo.identity, blindingInfo.authType != eI2CPBlindingAuthNone);
			}
			else if (auto entry = i2p::data::netdb.FindBlindingInfoByDestinationHash (ident))
			{
				if (entry->destination)
				{
					// Never derive an unsecreted key when the cache
					// carries a required-secret marker without bytes.
					std::shared_ptr<const i2p::data::BlindedPublicKey> mapped;
					SecureBytes authSecret;
					if (!i2p::data::BuildBlindingKeyFromCache (*entry, mapped, authSecret))
					{
						uint8_t authType = eI2CPBlindingAuthNone;
						if (entry->authType == i2p::data::BLIND_CACHE_AUTH_DH)
							authType = eI2CPBlindingAuthDH;
						else if (entry->authType == i2p::data::BLIND_CACHE_AUTH_PSK)
							authType = eI2CPBlindingAuthPSK;
						else if (entry->authType != i2p::data::BLIND_CACHE_AUTH_NONE)
						{
							SendHostReplyMessage (
								requestID, sessionID, nullptr, request.requestOptions, eI2CPHostReplyFailure);
							return;
						}
						uint8_t result = GetI2CPHostReplyResultForBlinding (authType, authType != eI2CPBlindingAuthNone,
							entry->authKey.size () == i2p::data::BLIND_CACHE_AUTH_KEY_LENGTH, entry->secretRequired,
							entry->secretRequired ? !entry->secret.empty () : true);
						if (result == eI2CPHostReplySuccess) result = eI2CPHostReplyFailure;
						SendHostReplyMessage (requestID, sessionID, nullptr, request.requestOptions, result);
						return;
					}
					blinded = std::move (mapped);
				}
			}
		}

		if (!ownDestination && blinded && m_Principal)
		{
			SendHostReplyMessage (requestID, sessionID, nullptr);
			return;
		}
		if (blinded && !blinded->IsValid ())
		{
			LogPrint (eLogError, "I2CP: HostLookup blinded destination is invalid");
			SendHostReplyMessage (requestID, sessionID, nullptr);
			return;
		}
		SecureBytes secret;
		if (blinded)
		{
			if (!haveInfo) haveInfo = findInfo (*blinded);
			if (!haveInfo && blinded->IsValid ())
			{
				// Java LookupDestJob creates a default BlindData entry on a
				// b33 cache miss. Keep the 64-entry memory cache local to
				// an authenticated connection. Required material uses
				// Java's 365-day lifetime; a plain b33 uses Java's
				// 90*24*68*60*1000 ms default. Required material is still
				// enforced below, preserving the HostReply result codes.
				I2CPBlindingInfo seed;
				seed.endpointType = eI2CPBlindingEndpointKey;
				seed.blindType = i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
				seed.signingKeyType = blinded->GetSigType ();
				seed.signingKey.assign (
					blinded->GetPublicKey (), blinded->GetPublicKey () + blinded->GetPublicKeyLen ());
				seed.authType = eI2CPBlindingAuthNone;
				seed.hasSecret = blinded->RequiresSecret ();
				const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
				constexpr uint64_t DAY_MS = 24ULL * 60ULL * 60ULL * 1000ULL;
				const uint64_t lifetime = (blinded->RequiresSecret () || blinded->RequiresClientAuth ())
					? 365ULL * DAY_MS
					: 90ULL * 24ULL * 68ULL * 60ULL * 1000ULL;
				seed.expiration = now > std::numeric_limits<uint64_t>::max () - lifetime
					? std::numeric_limits<uint64_t>::max ()
					: now + lifetime;
				if (!m_Principal)
					StoreI2CPBlindingInfo (std::move (seed));
				else if (m_BlindingStore)
					StoreI2CPBlindingInfo (std::move (seed), *m_BlindingStore);
			}
			if (haveInfo)
			{
				if (blindingInfo.identity && !ident.IsZero () && blindingInfo.identity->GetIdentHash () != ident)
				{
					SendHostReplyMessage (requestID, sessionID, nullptr);
					return;
				}
				// A shared pre-session destination may use its own access
				// policy, never a connection secret or auth key.
				if (!ownDestination && (blindingInfo.authType != eI2CPBlindingAuthNone || blindingInfo.hasSecret))
				{
					SendHostReplyMessage (requestID, sessionID, nullptr);
					return;
				}
				if (blindingInfo.hasSecret && !blindingInfo.secret.empty ())
				{
					std::shared_ptr<const i2p::data::BlindedPublicKey> rebound;
					if (blindingInfo.identity)
						rebound = std::make_shared<i2p::data::BlindedPublicKey> (blindingInfo.identity,
							blinded->RequiresClientAuth () || blindingInfo.authType != eI2CPBlindingAuthNone,
							blindingInfo.secret);
					else
						rebound = blinded->WithSecret (blindingInfo.secret);
					if (!rebound || !rebound->IsValid () || !rebound->HasSecret ())
					{
						LogPrint (eLogError, "I2CP: HostLookup blinding secret cannot be applied");
						SendHostReplyMessage (requestID, sessionID, nullptr);
						return;
					}
					blinded = rebound;
				}
				CopyI2CPBlindingAuthSecret (blindingInfo, secret);
			}
			const bool requiresAuth
				= blinded->RequiresClientAuth () || (haveInfo && blindingInfo.authType != eI2CPBlindingAuthNone);
			const bool requiresSecret = blinded->RequiresSecret () || (haveInfo && blindingInfo.hasSecret);
			const bool hasUsableSecret
				= blinded->HasSecret () && !(haveInfo && blindingInfo.hasSecret && blindingInfo.secret.empty ());
			const uint8_t authType = haveInfo ? static_cast<uint8_t> (blindingInfo.authType)
											  : static_cast<uint8_t> (eI2CPBlindingAuthNone);
			const uint8_t result = GetI2CPHostReplyResultForBlinding (
				authType, requiresAuth, secret.size () == 32, requiresSecret, hasUsableSecret);
			if (result != eI2CPHostReplySuccess)
			{
				// Never log the key or the secret, only the scheme/result.
				LogPrint (eLogWarning, "I2CP: Blinded LeaseSet needs client auth type ", static_cast<int> (authType),
					", result ", static_cast<int> (result));
				SendHostReplyMessage (requestID, sessionID, nullptr, request.requestOptions, result);
				return;
			}
			if (fromBlindedName && haveInfo && blindingInfo.identity)
			{
				// Java LookupDestJob returns the cached destination identity
				// before a LeaseSet lookup for a b33 name once auth/secret
				// obligations are satisfied. Options are the empty Mapping
				// when requested; plain-hash mappings still use the normal
				// LeaseSet lookup so LS2 options are preserved when cached.
				if (!blindingInfo.identity->IsValid ())
				{
					SendHostReplyMessage (requestID, sessionID, nullptr);
					return;
				}
				std::vector<uint8_t> options;
				if (request.requestOptions) options = { 0, 0 };
				auto payload = BuildI2CPHostReplyPayload (requestID, sessionID, blindingInfo.identity, options);
				SendI2CPMessage (I2CP_HOST_REPLY_MESSAGE, payload.data (), payload.size ());
				return;
			}
		}
		std::shared_ptr<LeaseSetDestination> destination = ownDestination;
		if (!destination) destination = i2p::client::context.GetSharedLocalDestination ();
		if (!destination)
		{
			SendHostReplyMessage (requestID, sessionID, nullptr);
			return;
		}
		if (!blinded)
		{
			auto ls = destination->FindLeaseSet (ident);
			if (ls)
			{
				if (!MatchesLookupKey (*ls, ident)) ls.reset ();
				SendHostReplyMessage (requestID, sessionID, std::move (ls), request.requestOptions);
				return;
			}
			if (!request.requestOptions)
			{
				if (auto bad = destination->GetBadDestination (ident))
				{
					auto payload = BuildI2CPHostReplyPayload (
						requestID, sessionID, std::make_shared<i2p::data::IdentityEx> (*bad));
					SendI2CPMessage (I2CP_HOST_REPLY_MESSAGE, payload.data (), payload.size ());
					return;
				}
			}
		}
		const auto lookup = destination->PrepareBlindedLookup (blinded);
		const auto requestedStoreKey = blinded ? lookup.StoreHash () : ident;
		if (requestedStoreKey.IsZero ())
		{
			LogPrint (eLogError, "I2CP: HostLookup store key is unavailable");
			SendHostReplyMessage (requestID, sessionID, nullptr);
			return;
		}
		std::weak_ptr<I2CPSession> weak = shared_from_this ();
		const auto timeoutMs = GetI2CPHostLookupTimeoutMilliseconds (request.timeout);
		const auto deadline = std::chrono::steady_clock::now ()
			+ std::chrono::milliseconds (static_cast<std::chrono::milliseconds::rep> (timeoutMs));
		struct PendingLookup
		{
			explicit PendingLookup (boost::asio::io_context & service)
				: timer (service)
			{
			}
			std::atomic<bool> done { false };
			boost::asio::steady_timer timer;
			std::stop_source waiter;
		};
		auto pending = std::make_shared<PendingLookup> (m_Owner.GetService ());
		auto cancelPending = [pending, service = m_ExecutorAuthority] ()
		{
			try
			{
				boost::asio::post (*service,
					[pending] ()
					{
						try
						{
							pending->timer.cancel ();
						}
						catch (...)
						{
						}
					});
			}
			catch (...)
			{
			}
		};
		auto complete = [weak, pending, cancelPending, requestID, sessionID, admittedSession, deadline, ident,
							requestedStoreKey, encrypted = blinded != nullptr, requestOptions = request.requestOptions,
							requireAuth = blinded && (blinded->RequiresClientAuth () || !secret.empty ()),
							requireSecret = blinded && blinded->RequiresSecret ()] (
							std::shared_ptr<i2p::data::LeaseSet> leaseSet)
		{
			if (pending->done.exchange (true)) return;
			cancelPending ();
			auto s = weak.lock ();
			if (!s || s->m_Terminated.load () || admittedSession != s->GetSessionID ()) return;
			// A busy timer executor can deliver the timeout after the
			// destination callback, even when the lookup has expired.
			if (std::chrono::steady_clock::now () >= deadline) leaseSet.reset ();
			uint8_t result = eI2CPHostReplySuccess;
			// A b33 names a signing key. An explicit destination hash
			// additionally binds the full decrypted identity.
			if (leaseSet && (!MatchesLookupKey (*leaseSet, requestedStoreKey, encrypted, requireAuth, requireSecret)
				|| (encrypted && !ident.IsZero () && leaseSet->GetIdentHash () != ident)))
			{
				if (encrypted && !leaseSet->IsExpired ()) result = eI2CPHostReplyDecryptionFailure;
				leaseSet.reset ();
			}
			// A null completion without a decryption result is a
			// lookup that timed out or found no LeaseSet. Java selects
			// the options-specific failure code only for option requests.
			if (!leaseSet && result == eI2CPHostReplySuccess)
				result = requestOptions ? eI2CPHostReplyLeaseSetLookupFailure : eI2CPHostReplyFailure;
			s->SendHostReplyMessage (requestID, sessionID, std::move (leaseSet), requestOptions, result);
		};
		pending->timer.expires_at (deadline);
		pending->timer.async_wait (
			[weak, pending, requestID, sessionID, admittedSession, requestOptions = request.requestOptions] (
				const boost::system::error_code & ecode)
			{
				if (ecode == boost::asio::error::operation_aborted) return;
				if (pending->done.exchange (true)) return;
				pending->waiter.request_stop ();
				auto s = weak.lock ();
				if (!s || s->m_Terminated.load () || admittedSession != s->GetSessionID ()) return;
				const uint8_t result = requestOptions ? eI2CPHostReplyLeaseSetLookupFailure : eI2CPHostReplyFailure;
				s->SendHostReplyMessage (requestID, sessionID, nullptr, requestOptions, result);
			});
		if (blinded)
			destination->RequestDestinationWithEncryptedLeaseSet (
				lookup, complete, secret.empty () ? nullptr : secret.data (), secret.size (), pending->waiter.get_token ());
		else
			destination->RequestDestination (ident, complete, pending->waiter.get_token ());
	}

	void I2CPSession::BlindingInfoMessageHandler (const uint8_t * buf, size_t len)
	{
		// BlindingInfoMessage.doReadMessage(): sessionId(2), flags(1),
		// endpointType(1), blindType(2), expiration seconds(4), endpoint,
		// optional 32-byte auth private key, optional 1-byte-length secret.
		if (len < 10)
		{
			LogPrint (eLogError, "I2CP: BlindingInfo message is too short ", len);
			Terminate ();
			return;
		}
		const uint16_t sessionID = bufbe16toh (buf);
		if (sessionID != m_SessionID.load () && sessionID != 0xFFFF)
		{
			LogPrint (eLogWarning, "I2CP: BlindingInfo for unexpected session ", sessionID);
			return;
		}
		I2CPBlindingInfo info;
		std::string error;
		if (ParseI2CPBlindingInfoMessage (buf, len, info, error) != eI2CPBlindingInfoOk)
		{
			// Malformed and unsupported requests are protocol violations, as
			// before; the diagnostic never contains key or secret bytes.
			LogPrint (eLogError, "I2CP: BlindingInfo ", error);
			Terminate ();
			return;
		}
		if (info.endpointType == eI2CPBlindingEndpointHash || info.endpointType == eI2CPBlindingEndpointHost)
		{
			// Java's handleBlindingInfo() cannot use these either: the record
			// cannot be matched to a LeaseSet store key. Host names are
			// client-supplied operands and are never logged.
			LogPrint (eLogWarning, "I2CP: BlindingInfo endpoint type ", (int)info.endpointType,
				" is not supported, host length ",
				info.endpointType == eI2CPBlindingEndpointHost ? info.host.size () : 0);
			return;
		}
		if (info.blindType != i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
		{
			LogPrint (eLogWarning, "I2CP: BlindingInfo blind type ", (int)info.blindType, " is unsupported");
			return;
		}
		LogPrint (eLogDebug, "I2CP: BlindingInfo auth type ", (int)info.authType);
		// Java shares registrations through netDb. With local client
		// authentication, only this connection and its children may
		// consume the registration or change its lifetime.
		if (!m_Principal) StoreI2CPBlindingInfo (std::move (info));
		else if (m_BlindingStore) StoreI2CPBlindingInfo (std::move (info), *m_BlindingStore);
	}

	std::vector<uint8_t> BuildI2CPLookupReply (uint32_t requestID, uint16_t sessionID,
		std::shared_ptr<const i2p::data::LeaseSet> leaseSet, bool withOptions, uint8_t result)
	{
		// Argument evaluation may move the snapshot before a sibling
		// argument reads its identity. Derive both fields here.
		auto identity = leaseSet ? leaseSet->GetIdentity () : nullptr;
		std::vector<uint8_t> options;
		if (withOptions && result == eI2CPHostReplySuccess && identity)
		{
			// Proposal 167: types 2-4 return the standard LeaseSet2 options
			// mapping when available, otherwise an empty Mapping.
			if (leaseSet && leaseSet->GetStoreType () == i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2)
			{
				if (const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (leaseSet.get ()))
				{
					const auto & properties = ls2->GetProperties ();
					if (!properties.IsEmpty ())
					{
						options.resize (4096);
						options.resize (properties.ToBuffer (options.data (), options.size ()));
					}
				}
			}
			if (options.empty ()) options = { 0, 0 };
		}
		// Success is framed exactly as before (identity + optional options
		// with result 0); every failure is the 7-byte layout with the Java
		// result code, so a client can tell a missing secret/key from a
		// missing set.
		return BuildI2CPHostReplyPayload (requestID, sessionID, std::move (identity), options, result);
	}

	void I2CPSession::SendHostReplyMessage (uint32_t requestID, uint16_t sessionID,
		std::shared_ptr<const i2p::data::LeaseSet> leaseSet, bool withOptions, uint8_t result)
	{
		auto payload = BuildI2CPLookupReply (requestID, sessionID, std::move (leaseSet), withOptions, result);
		SendI2CPMessage (I2CP_HOST_REPLY_MESSAGE, payload.data (), payload.size ());
	}

	void I2CPSession::DestLookupMessageHandler (const uint8_t * buf, size_t len)
	{
		if (len != 32)
		{
			LogPrint (eLogError, "I2CP: DestLookupMessage has invalid length ", len);
			return;
		}
		auto destination = PinDestination ();
		if (destination)
		{
			// A legacy DEST_LOOKUP asks only for the identity. Its
			// connection may already have supplied that exact destination
			// privately. Do not send its unblinded hash to a floodfill.
			I2CPBlindingInfo registered;
			if (m_Principal && m_BlindingStore
				&& FindI2CPBlindingInfoByDestinationHashInStore (*m_BlindingStore, buf, registered))
			{
				const auto & identity = registered.identity;
				if (identity && identity->IsValid () && (!registered.hasSecret || !registered.secret.empty ())
					&& (registered.authType == eI2CPBlindingAuthNone || registered.authPrivateKey.size () == 32))
				{
					std::vector<uint8_t> bytes (identity->GetFullLen ());
					if (identity->ToBuffer (bytes.data (), bytes.size ()) == bytes.size ())
						return SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, bytes.data (), bytes.size ());
				}
				return SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, buf, 32);
			}
			auto ls = destination->FindLeaseSet (buf);
			if (ls && MatchesLookupKey (*ls, buf))
			{
				auto l = ls->GetIdentity ()->GetFullLen ();
				std::vector<uint8_t> identBuf (l);
				ls->GetIdentity ()->ToBuffer (identBuf.data (), l);
				SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, identBuf.data (), l);
			}
			else if (ls)
			{
				SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, buf, 32);
			}
			else
			{
				std::weak_ptr<I2CPSession> weak = shared_from_this ();
				i2p::data::IdentHash ident (buf);
				if (auto bad = destination->GetBadDestination (ident))
				{
					auto l = bad->GetFullLen ();
					std::vector<uint8_t> identBuf (l);
					bad->ToBuffer (identBuf.data (), l);
					SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, identBuf.data (), l);
					return;
				}
				destination->RequestDestination (ident,
					[weak, ident, admittedSession = GetSessionID ()] (std::shared_ptr<i2p::data::LeaseSet> leaseSet)
					{
						auto s = weak.lock ();
						if (!s || s->m_Terminated.load () || admittedSession != s->GetSessionID ()) return;
						if (leaseSet && MatchesLookupKey (*leaseSet, ident))
						{
							auto l = leaseSet->GetIdentity ()->GetFullLen ();
							std::vector<uint8_t> identBuf (l);
							leaseSet->GetIdentity ()->ToBuffer (identBuf.data (), l);
							s->SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, identBuf.data (), l);
						}
						else
							s->SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, ident, 32); // not found
					});
			}
		}
		else
			SendI2CPMessage (I2CP_DEST_REPLY_MESSAGE, buf, 32);
	}

	void I2CPSession::GetBandwidthLimitsMessageHandler (const uint8_t *, size_t)
	{
		// Java BandwidthLimitsMessage layout (16 big-endian 32-bit values,
		// fields 7..15 reserved and zero):
		//   0 client inbound KBps, 1 client outbound KBps,
		//   2 router inbound KBps, 3 router inbound burst KBps,
		//   4 router outbound KBps, 5 router outbound burst KBps,
		//   6 router burst time seconds.
		// Java divides the router limits by 1.5 for client limits, reports
		// a one-second burst window and clamps the burst rate to at least
		// the steady limit. Native token buckets carry a burst credit in
		// KiB, so report that as the one-second burst rate and use the
		// configured per-direction transport budgets when they are active.
		std::array<uint8_t, 64> limits { };
		const auto clamp = [] (uint64_t value)
		{
			constexpr uint64_t max = static_cast<uint64_t> (std::numeric_limits<int32_t>::max ());
			return static_cast<uint32_t> (std::min (value, max));
		};
		const auto inBudget = i2p::transport::transports.Budget (true).Snapshot ();
		const auto outBudget = i2p::transport::transports.Budget (false).Snapshot ();
		const auto routerLimit = [&clamp, &inBudget, &outBudget] (bool inbound)
		{
			const auto & budget = inbound ? inBudget : outBudget;
			if (budget.rateKiB) return clamp (budget.rateKiB);
			uint32_t configured = 0;
			i2p::config::GetOption (inbound ? "transport.inboundkib" : "transport.outboundkib", configured);
			if (configured) return clamp (configured);
			return clamp (static_cast<uint64_t> (i2p::context.GetBandwidthLimit ()));
		};
		const uint32_t routerIn = routerLimit (true);
		const uint32_t routerOut = routerLimit (false);
		// Each direction owns its burst credit. During initialization
		// only one budget may have a live snapshot.
		const auto burstLimit = [] (uint32_t rate, uint32_t credit)
		{
			if (!credit) credit = i2p::config::TransportBurstKiB ();
			return std::max (rate, std::clamp (credit, 128u, 65536u));
		};
		const uint32_t routerInBurst = burstLimit (routerIn, inBudget.burstKiB);
		const uint32_t routerOutBurst = burstLimit (routerOut, outBudget.burstKiB);
		const auto clientLimit = [&clamp] (uint32_t configured, uint32_t router)
		{
			if (configured) return clamp (configured);
			return clamp (static_cast<uint64_t> (router) * 2 / 3);
		};
		uint32_t clientIn = 0, clientOut = 0;
		i2p::config::GetOption ("i2cp.inboundlimit", clientIn);
		i2p::config::GetOption ("i2cp.outboundlimit", clientOut);
		htobe32buf (limits.data (), clientLimit (clientIn, routerIn));
		htobe32buf (limits.data () + 4, clientLimit (clientOut, routerOut));
		htobe32buf (limits.data () + 8, routerIn);
		htobe32buf (limits.data () + 12, routerInBurst);
		htobe32buf (limits.data () + 16, routerOut);
		htobe32buf (limits.data () + 20, routerOutBurst);
		// Java handleGetBWLimits reports a one-second burst window.
		htobe32buf (limits.data () + 24, 1);
		SendI2CPMessage (I2CP_BANDWIDTH_LIMITS_MESSAGE, limits.data (), limits.size ());
	}

	// One reservation follows the frame from the producer through
	// executor handoff and any wait for RECEIVE BEGIN. Destruction also
	// refunds failed posts and discarded executor work.
	struct I2CPSession::Incoming
	{
		std::weak_ptr<I2CPSession> owner;
		std::shared_ptr<i2p::stream::SendBuffer> frame;
		std::optional<boost::asio::steady_timer> timer;
		std::chrono::steady_clock::time_point expires = std::chrono::steady_clock::now () + I2CP_RECEIVE_LIFETIME;
		uint32_t id = 0;
		size_t bytes = 0;

		~Incoming ()
		{
			if (auto session = owner.lock ())
			{
				session->m_IncomingBytes.fetch_sub (bytes);
				session->m_IncomingCount.fetch_sub (1);
			}
		}
	};

	bool I2CPSession::SendMessagePayloadMessage (const uint8_t * payload, size_t len)
	{
		auto authority = LockOwner ();
		const auto sessionID = GetSessionID ();
		if (m_Terminated.load () || !m_OwnerAuthority->owner || m_Owner.IsStopping () || sessionID == 0xFFFF
			|| (!payload && len) || len > I2CP_MAX_MESSAGE_LENGTH - I2CP_HEADER_SIZE - 10)
			return false;

		auto record = std::make_shared<Incoming> ();
		if (m_IncomingCount.fetch_add (1) >= I2CP_MAX_RECEIVE_RECORDS)
		{
			m_IncomingCount.fetch_sub (1);
			++m_ReceiveDrops;
			return false;
		}
		record->owner = weak_from_this ();
		record->bytes = I2CP_HEADER_SIZE + 10 + len;
		if (m_IncomingBytes.fetch_add (record->bytes) > I2CP_MAX_RECEIVE_BYTES - record->bytes)
		{
			++m_ReceiveDrops;
			return false;
		}
		record->frame = CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, payload, len, 10);
		if (!record->frame) return false;
		record->id = m_MessageID->fetch_add (1);
		auto body = record->frame->buf + I2CP_HEADER_SIZE;
		htobe16buf (body, sessionID);
		htobe32buf (body + 2, record->id);
		htobe32buf (body + 6, static_cast<uint32_t> (len));

		if (m_Owner.IsInServiceThread ()) return DeliverIncoming (record);
		try
		{
			boost::asio::post (m_Owner.GetService (),
				[record]
				{
					if (auto session = record->owner.lock ()) session->DeliverIncoming (record);
				});
		}
		catch (...)
		{
			return false;
		}
		return true;
	}

	bool I2CPSession::DeliverIncoming (const std::shared_ptr<Incoming> & record)
	{
		if (m_Terminated.load () || IsOwnerStopping () || m_CloseAfterFlush.load ()
			|| record->expires <= std::chrono::steady_clock::now ())
			return false;
		if (m_FastReceive.load ())
		{
			if (!QueueI2CPMessage (std::move (record->frame), record->bytes, false))
			{
				++m_ReceiveDrops;
				return false;
			}
			return true;
		}

		// MessageReceivedJob.messageAvailable uses the payload size
		// without its framing and a fixed nonce of one.
		uint8_t status[15] { };
		memcpy (status, record->frame->buf + I2CP_HEADER_SIZE, 6);
		status[6] = eI2CPMessageStatusAvailable;
		memcpy (status + 7, record->frame->buf + I2CP_HEADER_SIZE + 6, 4);
		htobe32buf (status + 11, 1);
		auto notification = CreateI2CPMessageFrame (I2CP_MESSAGE_STATUS_MESSAGE, status, sizeof (status));
		if (!notification) return false;
		record->timer.emplace (*m_ExecutorAuthority);
		record->timer->expires_at (record->expires);
		record->timer->async_wait (
			[weak = std::weak_ptr<Incoming> (record)] (const boost::system::error_code & ec)
			{
				if (ec) return;
				auto current = weak.lock ();
				if (!current) return;
				if (auto session = current->owner.lock ())
				{
					auto & pending = session->m_Incoming;
					auto it = pending.find (current->id);
					if (it != pending.end () && it->second == current) pending.erase (it);
				}
			});
		auto [it, inserted] = m_Incoming.emplace (record->id, record);
		if (!inserted) return false;
		try
		{
			if (QueueI2CPMessage (std::move (notification), I2CP_HEADER_SIZE + sizeof (status), false)) return true;
			++m_ReceiveDrops;
		}
		catch (...)
		{
			m_Incoming.erase (it);
			throw;
		}
		m_Incoming.erase (it);
		return false;
	}

	void I2CPSession::FinishIncoming (const uint8_t * buf, size_t len, bool deliver)
	{
		if (!buf || len != 6 || bufbe16toh (buf) != GetSessionID ()) return;
		// Consume once. END can discard an unclaimed message. After
		// BEGIN the queue owns its bytes and END is idempotent.
		auto node = m_Incoming.extract (bufbe32toh (buf + 2));
		if (node.empty () || !deliver) return;
		auto & record = node.mapped ();
		if (record->expires <= std::chrono::steady_clock::now ()) return;
		if (!QueueI2CPMessage (std::move (record->frame), record->bytes, false)) ++m_ReceiveDrops;
	}

	void I2CPSession::ReceiveBeginMessageHandler (const uint8_t * buf, size_t len)
	{
		FinishIncoming (buf, len, true);
	}

	void I2CPSession::ReceiveEndMessageHandler (const uint8_t * buf, size_t len)
	{
		FinishIncoming (buf, len, false);
	}

	// A non-loopback I2CP bind requires both an I2CP authentication
	// policy and TLS, and any configured policy/identity must be for the
	// I2CP service rather than a SAM verifier. Loopback listeners may
	// run without either for local clients.
	static boost::asio::ip::tcp::endpoint I2CPListener (const std::string & address, uint16_t port,
		const std::shared_ptr<LocalClientAuth> & auth, const std::shared_ptr<LocalClientTLS> & tls)
	{
		const auto ip = boost::asio::ip::make_address (address);
		if ((!ip.is_loopback () && (!auth || !tls)) || (auth && auth->GetService () != LocalClientAuth::Service::I2CP)
			|| (tls && tls->GetService () != LocalClientAuth::Service::I2CP))
			throw std::invalid_argument ("External I2CP requires I2CP authentication and TLS");
		return { ip, port };
	}

	I2CPServer::I2CPServer (const std::string & interface, uint16_t port, bool isSingleThread,
		std::shared_ptr<LocalClientAuth> auth, bool strict, std::shared_ptr<LocalClientTLS> tls)
		: m_Service (std::make_shared<boost::asio::io_context> ())
		, m_Lifetime (std::make_shared<I2CPServerLifetime> ())
		, m_IsSingleThread (isSingleThread)
		, m_Auth (std::move (auth))
		, m_StrictAuth (strict)
		, m_TLS (std::move (tls))
		, m_AdmissionPolicy (ReadI2CPAdmissionPolicy ())
		, m_Acceptor (*m_Service, I2CPListener (interface, port, m_Auth, m_TLS))
		, m_Endpoint (m_Acceptor.local_endpoint ())
	{
		m_Lifetime->owner = this;
		memset (m_MessagesHandlers, 0, sizeof (m_MessagesHandlers));
		m_MessagesHandlers[I2CP_GET_DATE_MESSAGE] = &I2CPSession::GetDateMessageHandler;
		m_MessagesHandlers[I2CP_CREATE_SESSION_MESSAGE] = &I2CPSession::CreateSessionMessageHandler;
		m_MessagesHandlers[I2CP_DESTROY_SESSION_MESSAGE] = &I2CPSession::DestroySessionMessageHandler;
		m_MessagesHandlers[I2CP_RECONFIGURE_SESSION_MESSAGE] = &I2CPSession::ReconfigureSessionMessageHandler;
		m_MessagesHandlers[I2CP_CREATE_LEASESET_MESSAGE] = &I2CPSession::CreateLeaseSetMessageHandler;
		m_MessagesHandlers[I2CP_CREATE_LEASESET2_MESSAGE] = &I2CPSession::CreateLeaseSet2MessageHandler;
		m_MessagesHandlers[I2CP_SEND_MESSAGE_MESSAGE] = &I2CPSession::SendMessageMessageHandler;
		m_MessagesHandlers[I2CP_RECEIVE_BEGIN_MESSAGE] = &I2CPSession::ReceiveBeginMessageHandler;
		m_MessagesHandlers[I2CP_RECEIVE_END_MESSAGE] = &I2CPSession::ReceiveEndMessageHandler;
		m_MessagesHandlers[I2CP_SEND_MESSAGE_EXPIRES_MESSAGE] = &I2CPSession::SendMessageExpiresMessageHandler;
		m_MessagesHandlers[I2CP_HOST_LOOKUP_MESSAGE] = &I2CPSession::HostLookupMessageHandler;
		m_MessagesHandlers[I2CP_DEST_LOOKUP_MESSAGE] = &I2CPSession::DestLookupMessageHandler;
		m_MessagesHandlers[I2CP_BLINDING_INFO_MESSAGE] = &I2CPSession::BlindingInfoMessageHandler;
		m_MessagesHandlers[I2CP_GET_BANDWIDTH_LIMITS_MESSAGE] = &I2CPSession::GetBandwidthLimitsMessageHandler;
	}

	I2CPServer::~I2CPServer ()
	{
		Stop ();
		std::lock_guard lock (m_Lifetime->lifetime);
		m_Lifetime->owner = nullptr;
	}

	void I2CPServer::Start ()
	{
		// A handler may request Stop, but restarting requires its controller
		// to join that generation first. Never self-join or replace the thread.
		if (IsInServiceThread ()) return;
		std::lock_guard lifecycle (m_LifecycleMutex);
		{
			std::lock_guard admission (m_Lifetime->admission);
			if (m_Lifetime->accepting) return;
		}
		if (m_Thread.joinable ()) StopAndDrain ();
		std::unique_lock owner (m_Lifetime->lifetime);
		std::unique_lock admission (m_Lifetime->admission);
		try
		{
			if (!m_Acceptor.is_open ())
			{
				m_Acceptor.open (m_Endpoint.protocol ());
				m_Acceptor.set_option (boost::asio::socket_base::reuse_address (true));
				m_Acceptor.bind (m_Endpoint);
				m_Acceptor.listen ();
			}
			m_Service->restart ();
			++m_Lifetime->generation;
			m_Lifetime->accepting = true;
			m_StopRequested.store (false);
			Accept ();
			m_Thread = std::jthread (
				[authority = m_Lifetime, service = m_Service] (std::stop_token token)
				{
					i2p::util::SetThreadName ("I2CP");
					{
						std::lock_guard lock (authority->admission);
						if (!authority->owner || !authority->accepting) return;
						authority->owner->SetServiceThread (std::this_thread::get_id ());
					}
					// The controller joins this worker before retiring its authority
					// or touching executor-owned objects. No callback owns the facade.
					while (!token.stop_requested () && !service->stopped ())
					{
						try
						{
							service->run ();
						}
						catch (const std::exception &)
						{
							LogPrint (eLogError, "I2CP: Service handler failed");
						}
					}
					std::lock_guard lock (authority->admission);
					if (authority->owner) authority->owner->SetServiceThread ({ });
				});
		}
		catch (...)
		{
			m_Lifetime->accepting = false;
			m_StopRequested.store (true);
			admission.unlock ();
			owner.unlock ();
			StopAndDrain ();
			throw;
		}
	}

	void I2CPServer::StopSessions ()
	{
		// Accepted connections include peers still waiting to send a protocol
		// byte. They are not yet members of the assigned-session registry.
		decltype (m_Connections) connections;
		{
			std::lock_guard lock (m_ConnectionsMutex);
			connections.swap (m_Connections);
		}
		decltype (m_Sessions) sessions;
		{
			std::lock_guard<std::mutex> l (m_SessionsMutex);
			m_Sessions.swap (sessions);
		}
		for (auto & entry : connections) entry.second->Stop ();
		for (auto & it : sessions) it.second->Stop ();
	}

	void I2CPServer::SetServiceThread (std::thread::id id)
	{
		std::lock_guard lock (m_ServiceThreadMutex);
		m_ServiceThreadID = id;
	}

	void I2CPServer::CloseAdmission ()
	{
		std::lock_guard owner (m_Lifetime->lifetime);
		std::lock_guard admission (m_Lifetime->admission);
		m_Lifetime->accepting = false;
		++m_Lifetime->generation;
		m_StopRequested.store (true);
	}

	void I2CPServer::StopAndDrain ()
	{
		// Called only by the control thread under m_LifecycleMutex. Joining
		// is mandatory: a timeout must not race the old socket-owning thread.
		m_Service->stop ();
		if (m_Thread.joinable ())
		{
			m_Thread.request_stop ();
			m_Thread.join ();
		}
		// The old worker is gone. Transfer executor ownership for this drain
		// so session teardown still runs inside its own io_context.
		SetServiceThread (std::this_thread::get_id ());
		m_Service->restart ();
		boost::asio::post (*m_Service,
			[authority = m_Lifetime]
			{
				std::lock_guard admission (authority->admission);
				if (!authority->owner) return;
				auto & owner = *authority->owner;
				boost::system::error_code ignored;
				owner.m_Acceptor.cancel (ignored);
				owner.m_Acceptor.close (ignored);
				owner.StopSessions ();
			});
		m_Service->poll ();
		m_Service->stop ();
		SetServiceThread ({ });
	}

	void I2CPServer::Stop ()
	{
		if (IsInServiceThread ())
		{
			// A controller may already be draining this executor. A queued
			// duplicate Stop must not stop that drain before cleanup runs.
			if (m_StopRequested.load ()) return;
			// A handler can request shutdown without joining itself or racing
			// a controller already waiting for this generation to leave.
			CloseAdmission ();
			boost::system::error_code ignored;
			m_Acceptor.cancel (ignored);
			m_Acceptor.close (ignored);
			StopSessions ();
			m_Service->stop ();
			return;
		}
		std::lock_guard lifecycle (m_LifecycleMutex);
		CloseAdmission ();
		StopAndDrain ();
	}

	void I2CPServer::Accept ()
	{
		// Start and the previous accept hold the admission barrier here.
		if (!m_Lifetime->accepting) return;
		const auto generation = m_Lifetime->generation;
		std::weak_ptr<I2CPServerLifetime> weak = m_Lifetime;
		auto newSocket = std::make_shared<boost::asio::ip::tcp::socket> (*m_Service);
		m_Acceptor.async_accept (*newSocket,
			[weak, generation, newSocket] (const boost::system::error_code & error)
			{
				if (auto authority = weak.lock ())
				{
					std::lock_guard admission (authority->admission);
					if (authority->owner && authority->accepting && authority->generation == generation)
					{
						authority->owner->HandleAccept (error, newSocket);
						return;
					}
				}
				boost::system::error_code ignored;
				newSocket->close (ignored);
			});
	}

	void I2CPServer::HandleAccept (
		const boost::system::error_code & ecode, std::shared_ptr<boost::asio::ip::tcp::socket> socket)
	{
		if (!ecode && socket)
		{
			boost::system::error_code ec;
			auto ep = socket->remote_endpoint (ec);
			if (!ec && TryAcquireConnection ())
			{
				LogPrint (eLogDebug, "I2CP: New connection from ", ep);
				std::shared_ptr<I2CPSession> session;
				try
				{
					session = std::make_shared<I2CPSession> (*this, socket, true);
					{
						std::lock_guard lock (m_ConnectionsMutex);
						m_Connections.emplace (session.get (), session);
					}
					session->Start ();
				}
				catch (const std::exception &)
				{
					if (session)
						session->Stop ();
					else
						ReleaseConnection (nullptr);
					boost::system::error_code ignored;
					socket->close (ignored);
					LogPrint (eLogError, "I2CP: Connection initialization failed");
				}
			}
			else
			{
				// No I2CP message has been exchanged yet, so there is no
				// session to answer with STATUS REFUSED: close the socket and
				// keep the admission slot free for a real client.
				if (ec)
					LogPrint (eLogError, "I2CP: Incoming connection error ", ec.message ());
				else
					LogPrint (eLogWarning, "I2CP: Refused connection, ", GetNumConnections (), " of ",
						m_AdmissionPolicy.maxConnections, " in use");
				boost::system::error_code closeEc;
				socket->shutdown (boost::asio::ip::tcp::socket::shutdown_both, closeEc);
				socket->close (closeEc);
			}
		}
		else
			LogPrint (eLogError, "I2CP: Accept error: ", ecode.message ());

		if (ecode != boost::asio::error::operation_aborted) Accept ();
	}

	bool I2CPServer::TryAcquireConnection ()
	{
		// Compare-and-increment under the admission policy: a rejected accept
		// never charges a slot, and ReleaseConnection() can therefore never
		// underflow.
		size_t current = m_NumConnections.load ();
		do
		{
			if (!m_AdmissionPolicy.AcceptConnection (current)) return false;
		} while (!m_NumConnections.compare_exchange_weak (current, current + 1));
		return true;
	}

	void I2CPServer::ReleaseConnection (I2CPSession * session)
	{
		{
			std::lock_guard lock (m_ConnectionsMutex);
			m_Connections.erase (session);
		}
		size_t current = m_NumConnections.load ();
		while (current > 0 && !m_NumConnections.compare_exchange_weak (current, current - 1))
		{
		}
	}

	bool I2CPServer::InsertSession (std::shared_ptr<I2CPSession> session, uint16_t sessionID)
	{
		std::lock_guard admission (m_Lifetime->admission);
		if (m_StopRequested.load ()) return false;
		if (!session || sessionID == 0xFFFF) return false;
		std::lock_guard<std::mutex> l (m_SessionsMutex);
		if (!m_AdmissionPolicy.AcceptSession (m_Sessions.size ()))
		{
			LogPrint (eLogWarning, "I2CP: Refused session, ", m_Sessions.size (), " of ", m_AdmissionPolicy.maxSessions,
				" in use");
			return false;
		}
		if (!m_Sessions.emplace (sessionID, session).second)
		{
			LogPrint (eLogError, "I2CP: Duplicate session id ", sessionID);
			return false;
		}
		// Assign only after the collision-free insertion. GetSessionID() and
		// later RemoveSession() therefore agree on the inserted value.
		session->AssignSessionID (sessionID);
		return true;
	}

	void I2CPServer::RemoveSession (uint16_t sessionID, const I2CPSession * expected)
	{
		std::shared_ptr<I2CPSession> retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			auto it = m_Sessions.find (sessionID);
			if (it == m_Sessions.end () || (expected && it->second.get () != expected)) return;
			retired = std::move (it->second);
			m_Sessions.erase (it);
		}
	}

	std::shared_ptr<I2CPSession> I2CPServer::FindSessionByIdentHash (const i2p::data::IdentHash & ident) const
	{
		std::lock_guard<std::mutex> l (m_SessionsMutex);
		for (const auto & it : m_Sessions)
		{
			if (it.second)
			{
				auto dest = it.second->GetDestination ();
				if (dest && dest->GetIdentHash () == ident) return it.second;
			}
		}
		return nullptr;
	}
}
}

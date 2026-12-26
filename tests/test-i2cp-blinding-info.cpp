/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2cp blinding info.
 *
 * Offline checks for the BlindingInfo (type 42) wire parser, the
 * bounded registry reader (store, prune/expiry, lookup), the
 * client-auth secret selection and the HostReply payload/result
 * encoding. No socket, session or router is started.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "I2CP.h"
#include "Blinding.h"
#include "BlindCache.h"
#include "Ed25519.h"
#include "Identity.h"
#include "NetDb.hpp"
#include "SecureBytes.h"
#include "Timestamp.h"

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static bool Rollover (NetDb & database, uint64_t timestampSeconds)
	{
		return database.m_BlindCache.RolloverForTime (timestampSeconds);
	}
	static std::string CurrentDate (const NetDb & database)
	{
		return database.m_BlindCache.CurrentDate ();
	}
	static std::optional<BlindCacheEntry> Reverse (const NetDb & database,
		const IdentHash & storeHash)
	{
		return database.m_BlindCache.GetByBlindedStoreHash (storeHash);
	}
	static uint64_t StateRevision (const NetDb & database)
	{
		return database.m_BlindCache.StateRevision ();
	}
};
}

namespace
{
i2p::data::PrivateKeys MakeDestinationKeys ()
{
	return i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
}

void Append16 (std::vector<uint8_t> & buf, uint16_t value)
{
	buf.push_back ((uint8_t)(value >> 8));
	buf.push_back ((uint8_t)(value & 0xff));
}

void Append32 (std::vector<uint8_t> & buf, uint32_t value)
{
	buf.push_back ((uint8_t)(value >> 24));
	buf.push_back ((uint8_t)((value >> 16) & 0xff));
	buf.push_back ((uint8_t)((value >> 8) & 0xff));
	buf.push_back ((uint8_t)(value & 0xff));
}

// sessionId(2), flags(1), endpointType(1), blindType(2), expiration(4)
std::vector<uint8_t> MakeHeader (uint8_t flags, uint8_t endpointType, uint16_t blindType, uint32_t expiration)
{
	std::vector<uint8_t> buf;
	Append16 (buf, 0x1234);
	buf.push_back (flags);
	buf.push_back (endpointType);
	Append16 (buf, blindType);
	Append32 (buf, expiration);
	return buf;
}

void AppendIdentity (std::vector<uint8_t> & buf, const i2p::data::IdentityEx & identity)
{
	std::vector<uint8_t> raw (identity.GetFullLen ());
	const size_t written = identity.ToBuffer (raw.data (), raw.size ());
	assert (written == raw.size ());
	(void)written;
	buf.insert (buf.end (), raw.begin (), raw.end ());
}

std::vector<uint8_t> MakeDestinationMessage (uint8_t flags, const i2p::data::IdentityEx & identity, uint32_t expiration)
{
	// blindType = RedDSA (11), endpoint type = destination (2)
	auto buf = MakeHeader (flags, i2p::client::eI2CPBlindingEndpointDestination,
		(uint16_t)i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519, expiration);
	AppendIdentity (buf, identity);
	return buf;
}

void AppendAuthKey (std::vector<uint8_t> & buf, uint8_t seed)
{
	for (size_t i = 0; i < 32; i++) buf.push_back ((uint8_t)(seed + i));
}

void AppendSecret (std::vector<uint8_t> & buf, const std::string & secret)
{
	buf.push_back ((uint8_t)secret.size ());
	buf.insert (buf.end (), secret.begin (), secret.end ());
}

std::string Secret32 (char base)
{
	std::string secret;
	for (int i = 0; i < 32; i++) secret.push_back ((char)(base + i));
	return secret;
}

void TestDestinationEndpoints (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;
	std::string error;

	// authType none, no secret, no expiry.
	{
		auto buf = MakeDestinationMessage (0, identity, 0);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.endpointType == eI2CPBlindingEndpointDestination);
		assert (info.identity);
		assert (info.identity->GetIdentHash () == identity.GetIdentHash ());
		assert ((uint16_t)info.signingKeyType == (uint16_t)identity.GetSigningKeyType ());
		assert (info.signingKey.size () == identity.GetSigningPublicKeyLen ());
		assert (!memcmp (info.signingKey.data (), identity.GetSigningPublicKeyBuffer (), info.signingKey.size ()));
		assert (info.authType == eI2CPBlindingAuthNone);
		assert (info.authPrivateKey.empty ());
		assert (info.secret.empty ());
		assert (info.expiration == 0);
		assert (GetI2CPBlindingAuthSecret (info).empty ());
	}

	// authType DH (1): one 32-byte auth private key, no secret.
	{
		auto buf = MakeDestinationMessage (eI2CPBlindingAuthDH, identity, 0);
		AppendAuthKey (buf, 0x10);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.authType == eI2CPBlindingAuthDH);
		assert (info.authPrivateKey.size () == 32);
		assert (info.authPrivateKey[0] == 0x10);
		assert (info.secret.empty ());
		const auto secret = GetI2CPBlindingAuthSecret (info);
		assert (secret.size () == 32);
		assert (secret[0] == 0x10);
	}

	// authType PSK (3): Java requires the 32-byte auth private key and
	// treats the optional FLAG_SECRET string as separate blinding
	// material, not as the PSK auth key.
	{
		auto buf = MakeDestinationMessage (0x10 | eI2CPBlindingAuthPSK, identity, 0);
		AppendAuthKey (buf, 0x20);
		AppendSecret (buf, Secret32 ('a'));
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.authType == eI2CPBlindingAuthPSK);
		assert (info.authPrivateKey.size () == 32);
		assert (info.secret.size () == 32 && info.hasSecret);
		const auto secret = GetI2CPBlindingAuthSecret (info);
		assert (secret.size () == 32 && secret[0] == 0x20);
		// Missing auth key is malformed even when the secret is present.
		auto noKey = MakeDestinationMessage (0x10 | eI2CPBlindingAuthPSK, identity, 0);
		AppendSecret (noKey, Secret32 ('a'));
		assert (ParseI2CPBlindingInfoMessage (noKey.data (), noKey.size (), info, error)
			== eI2CPBlindingInfoMalformed);
		assert (info.authPrivateKey.empty () && info.secret.empty () && !info.hasSecret);
	}

	// A secret-only record is valid blinding metadata but carries no
	// client-auth key.
	{
		auto buf = MakeDestinationMessage (0x10, identity, 0);
		AppendSecret (buf, "blinding-secret");
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.authType == eI2CPBlindingAuthNone);
		assert (info.hasSecret && info.secret == "blinding-secret");
		assert (GetI2CPBlindingAuthSecret (info).empty ());
	}

	// Auth type 2 is not a Java BlindData scheme (AUTH_PSK is 3).
	{
		auto buf = MakeDestinationMessage (2, identity, 0);
		AppendAuthKey (buf, 0x21);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error)
			== eI2CPBlindingInfoMalformed);
		assert (info.authPrivateKey.empty () && info.secret.empty ());
	}

	// Reserved flag bits above FLAG_SECRET are rejected.
	{
		auto buf = MakeDestinationMessage (0x20, identity, 0);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error)
			== eI2CPBlindingInfoMalformed);
	}

	// Expiration is seconds on the wire and milliseconds in the record.
	{
		auto buf = MakeDestinationMessage (0, identity, 7200);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.expiration == 7200ull * 1000ull);
	}

	// Bad auth type (4) is a corrupt flags byte.
	{
		auto buf = MakeDestinationMessage (4, identity, 0);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoMalformed);
		assert (!error.empty ());
	}

	// Truncation at every length must fail without reading past the
	// buffer.
	{
		auto full = MakeDestinationMessage (0x10 | eI2CPBlindingAuthPSK, identity, 0);
		AppendAuthKey (full, 0x30);
		AppendSecret (full, Secret32 ('A'));
		for (size_t len = 0; len < full.size (); len++)
		{
			I2CPBlindingInfo info;
			const auto result = ParseI2CPBlindingInfoMessage (full.data (), len, info, error);
			assert (result != eI2CPBlindingInfoOk);
		}
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (full.data (), full.size (), info, error) == eI2CPBlindingInfoOk);

		// One trailing byte is rejected; the diagnostic and reset
		// record never echo or retain the secret bytes.
		auto trailing = full;
		trailing.push_back (0);
		assert (ParseI2CPBlindingInfoMessage (trailing.data (), trailing.size (), info, error)
			== eI2CPBlindingInfoMalformed);
		assert (error.find ('A') == std::string::npos && info.authPrivateKey.empty () && info.secret.empty ());
	}

	// An unknown blind type is unsupported, not malformed.
	{
		auto buf = MakeDestinationMessage (0, identity, 0);
		buf[4] = 0xff;
		buf[5] = 0xff;
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoUnsupported);
	}

	// The default record type is RedDSA. A valid wire EdDSA (7)
	// blinded type is preserved by the parser but rejected on store
	// rather than silently rewritten to RedDSA (11).
	{
		assert (I2CPBlindingInfo { }.blindType
			== i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
		auto buf = MakeHeader (0, eI2CPBlindingEndpointDestination, 7, 0);
		AppendIdentity (buf, identity);
		I2CPBlindingInfo wireEdDsa;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), wireEdDsa, error)
			== eI2CPBlindingInfoOk);
		assert (wireEdDsa.blindType
			== i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
		ClearI2CPBlindingInfos ();
		StoreI2CPBlindingInfo (wireEdDsa);
		assert (GetI2CPBlindingInfoCount () == 0);
		I2CPBlindingInfo found;
		assert (!FindI2CPBlindingInfoBySigningKey (identity.GetSigningKeyType (),
			identity.GetSigningPublicKeyBuffer (), identity.GetSigningPublicKeyLen (),
			found));
		ClearI2CPBlindingInfos ();
	}
}

void TestOtherEndpoints (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;
	std::string error;

	// Endpoint type hash: 32 opaque bytes, no signing key.
	{
		auto buf = MakeHeader (0, eI2CPBlindingEndpointHash, 7, 0);
		for (int i = 0; i < 32; i++) buf.push_back ((uint8_t)i);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.endpointType == eI2CPBlindingEndpointHash);
		assert (!info.identity);
		assert (info.signingKey.empty ());
	}

	// Endpoint type host: 1-byte length + name.
	{
		const std::string host = "example.i2p";
		auto buf = MakeHeader (0, eI2CPBlindingEndpointHost, 7, 0);
		buf.push_back ((uint8_t)host.size ());
		buf.insert (buf.end (), host.begin (), host.end ());
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.endpointType == eI2CPBlindingEndpointHost);
		assert (info.host == host);
		assert (info.signingKey.empty ());

		// Empty host name is malformed.
		auto empty = MakeHeader (0, eI2CPBlindingEndpointHost, 7, 0);
		empty.push_back (0);
		assert (ParseI2CPBlindingInfoMessage (empty.data (), empty.size (), info, error) == eI2CPBlindingInfoMalformed);
	}

	// Endpoint type key: signing key type + public key, no identity.
	{
		auto buf = MakeHeader (0, eI2CPBlindingEndpointKey, 7, 0);
		Append16 (buf, (uint16_t)identity.GetSigningKeyType ());
		buf.insert (buf.end (), identity.GetSigningPublicKeyBuffer (),
			identity.GetSigningPublicKeyBuffer () + identity.GetSigningPublicKeyLen ());
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoOk);
		assert (info.endpointType == eI2CPBlindingEndpointKey);
		assert (!info.identity);
		assert (info.signingKey.size () == identity.GetSigningPublicKeyLen ());

		// A truncated key is malformed.
		auto truncated = buf;
		truncated.pop_back ();
		assert (ParseI2CPBlindingInfoMessage (truncated.data (), truncated.size (), info, error)
			== eI2CPBlindingInfoMalformed);
	}

	// Unknown endpoint type (4) is rejected.
	{
		auto buf = MakeHeader (0, 4, 7, 0);
		I2CPBlindingInfo info;
		assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), info, error) == eI2CPBlindingInfoMalformed);
	}
}

void TestRegistry (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;
	std::string error;

	ClearI2CPBlindingInfos ();
	assert (GetI2CPBlindingInfoCount () == 0);

	// A live record is readable by its unblinded signing key.
	auto buf = MakeDestinationMessage (eI2CPBlindingAuthDH, identity, 0);
	AppendAuthKey (buf, 0x40);
	I2CPBlindingInfo stored;
	assert (ParseI2CPBlindingInfoMessage (buf.data (), buf.size (), stored, error) == eI2CPBlindingInfoOk);
	StoreI2CPBlindingInfo (stored);

	I2CPBlindingInfo found;
	assert (FindI2CPBlindingInfoBySigningKey (identity.GetSigningKeyType (), identity.GetSigningPublicKeyBuffer (),
		identity.GetSigningPublicKeyLen (), found));
	assert (found.authType == eI2CPBlindingAuthDH);
	assert (found.authPrivateKey.size () == 32);
	assert (GetI2CPBlindingAuthSecret (found).size () == 32);
	const auto address = i2p::data::BlindedPublicKey (stored.identity, true).ToB33 ();
	i2p::data::BlindedPublicKey decoded (address);
	assert (decoded.IsValid () && decoded.RequiresClientAuth ());
	assert (FindI2CPBlindingInfoByBlindedKey (decoded, found));
	assert (found.authPrivateKey == stored.authPrivateKey);

	// An unrelated signing key finds nothing.
	auto otherKeys = MakeDestinationKeys ();
	assert (!FindI2CPBlindingInfoBySigningKey (otherKeys.GetPublic ()->GetSigningKeyType (),
		otherKeys.GetPublic ()->GetSigningPublicKeyBuffer (), otherKeys.GetPublic ()->GetSigningPublicKeyLen (),
		found));

	// An expired record is pruned on access and never returned.
	{
		I2CPBlindingInfo expired = stored;
		expired.expiration = 1; // 1970, long past
		StoreI2CPBlindingInfo (expired);
		assert (!FindI2CPBlindingInfoBySigningKey (identity.GetSigningKeyType (), identity.GetSigningPublicKeyBuffer (),
			identity.GetSigningPublicKeyLen (), found));
		assert (GetI2CPBlindingInfoCount () == 0);
	}

	// A later record with the same material may extend or shorten the
	// announced lifetime, but expiration 0 (never/unspecified) does not
	// erase an existing finite expiry. The core cache stores whole UTC
	// seconds, so I2CP millisecond deadlines round up to the next second
	// and convert back as whole seconds.
	auto expectedMilliseconds = [] (uint64_t ms)
	{
		if (!ms) return uint64_t { 0 };
		return (ms / 1000 + (ms % 1000 ? 1 : 0)) * 1000;
	};
	{
		const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
		const uint64_t expiry[4] = { now + 300123, now + 600456, now + 400789, now + 200321 };
		I2CPBlindingInfo base;
		base.endpointType = eI2CPBlindingEndpointKey;
		base.signingKeyType = identity.GetSigningKeyType ();
		base.signingKey.assign (identity.GetSigningPublicKeyBuffer (),
			identity.GetSigningPublicKeyBuffer () + identity.GetSigningPublicKeyLen ());
		base.authType = eI2CPBlindingAuthDH;
		base.authPrivateKey.assign (32, 0x61);
		base.expiration = expiry[0];
		StoreI2CPBlindingInfo (base);
		I2CPBlindingInfo later = base;
		later.expiration = expiry[1];
		StoreI2CPBlindingInfo (later);
		I2CPBlindingInfo found;
		assert (FindI2CPBlindingInfoBySigningKey (base.signingKeyType, base.signingKey.data (),
			base.signingKey.size (), found));
		assert (found.expiration == expectedMilliseconds (expiry[1]));
		assert (found.expiration % 1000 == 0);
		I2CPBlindingInfo shorter = base;
		shorter.expiration = expiry[2];
		StoreI2CPBlindingInfo (shorter);
		assert (FindI2CPBlindingInfoBySigningKey (base.signingKeyType, base.signingKey.data (),
			base.signingKey.size (), found));
		assert (found.expiration == expectedMilliseconds (expiry[2]));
		I2CPBlindingInfo unspecified = base;
		unspecified.expiration = 0;
		StoreI2CPBlindingInfo (unspecified);
		assert (FindI2CPBlindingInfoBySigningKey (base.signingKeyType, base.signingKey.data (),
			base.signingKey.size (), found));
		assert (found.expiration == expectedMilliseconds (expiry[2]));

		// New auth material with an earlier expiry replaces the record
		// instead of retaining the old later expiry; old secret material
		// is not carried over to a new key.
		I2CPBlindingInfo rotated = base;
		rotated.authPrivateKey.assign (32, 0x62);
		rotated.expiration = expiry[3];
		StoreI2CPBlindingInfo (rotated);
		assert (FindI2CPBlindingInfoBySigningKey (base.signingKeyType, base.signingKey.data (),
			base.signingKey.size (), found));
		assert (found.expiration == expectedMilliseconds (expiry[3]));
		assert (found.authPrivateKey == rotated.authPrivateKey);
		assert (!found.hasSecret && found.secret.empty ());

		// A TYPE_KEY record without an identity updates the same entry
		// and preserves the destination identity supplied earlier.
		I2CPBlindingInfo withIdentity;
		withIdentity.endpointType = eI2CPBlindingEndpointDestination;
		withIdentity.identity = std::make_shared<i2p::data::IdentityEx> (identity);
		withIdentity.signingKeyType = identity.GetSigningKeyType ();
		withIdentity.signingKey.assign (identity.GetSigningPublicKeyBuffer (),
			identity.GetSigningPublicKeyBuffer () + identity.GetSigningPublicKeyLen ());
		withIdentity.authType = eI2CPBlindingAuthDH;
		withIdentity.authPrivateKey.assign (32, 0x61);
		withIdentity.expiration = expiry[0];
		ClearI2CPBlindingInfos ();
		StoreI2CPBlindingInfo (withIdentity);
		I2CPBlindingInfo keyOnly;
		keyOnly.endpointType = eI2CPBlindingEndpointKey;
		keyOnly.signingKeyType = withIdentity.signingKeyType;
		keyOnly.signingKey = withIdentity.signingKey;
		keyOnly.authType = eI2CPBlindingAuthDH;
		keyOnly.authPrivateKey = withIdentity.authPrivateKey;
		keyOnly.expiration = expiry[1];
		StoreI2CPBlindingInfo (keyOnly);
		assert (FindI2CPBlindingInfoBySigningKey (withIdentity.signingKeyType, withIdentity.signingKey.data (),
			withIdentity.signingKey.size (), found));
		assert (found.identity && found.identity->GetIdentHash () == identity.GetIdentHash ());
		assert (found.expiration == expectedMilliseconds (expiry[1]));
		assert (found.authPrivateKey == withIdentity.authPrivateKey);
		ClearI2CPBlindingInfos ();
	}

	// The registry is bounded: many distinct valid registrations cannot
	// grow the shared core cache beyond its 64-entry capacity.
	ClearI2CPBlindingInfos ();
	std::vector<std::array<uint8_t, 32>> validKeys;
	const auto * signingKey = identity.GetSigningPublicKeyBuffer ();
	assert (signingKey && identity.GetSigningPublicKeyLen () == 32);
	for (uint32_t counter = 0; validKeys.size () < 200 && counter < 20000; ++counter)
	{
		std::array<uint8_t, 32> candidate { };
		memcpy (candidate.data (), signingKey, candidate.size ());
		candidate[0] = static_cast<uint8_t> (counter);
		candidate[1] = static_cast<uint8_t> (counter >> 8);
		if (i2p::crypto::GetEd25519 ()->IsValidPublicKey (candidate.data ()))
			validKeys.push_back (candidate);
	}
	assert (validKeys.size () == 200);
	for (const auto & key : validKeys)
	{
		I2CPBlindingInfo info;
		info.endpointType = eI2CPBlindingEndpointKey;
		info.signingKeyType = identity.GetSigningKeyType ();
		info.signingKey.assign (key.begin (), key.end ());
		info.authType = eI2CPBlindingAuthNone;
		StoreI2CPBlindingInfo (info);
	}
	assert (GetI2CPBlindingInfoCount () == 64);
	assert (GetI2CPBlindingInfoCount () == 64); // a read must not evict
	ClearI2CPBlindingInfos ();
	assert (GetI2CPBlindingInfoCount () == 0);
}

void TestRegistryCoreCacheIntegration (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;
	using namespace i2p::data;
	const auto & destHash = identity.GetIdentHash ();
	const auto signingType = identity.GetSigningKeyType ();
	const auto * signingKey = identity.GetSigningPublicKeyBuffer ();
	const auto signingKeyLen = identity.GetSigningPublicKeyLen ();
	assert (signingKey && signingKeyLen == 32);
	std::array<uint8_t, 32> authKey { };
	for (size_t i = 0; i < authKey.size (); ++i)
		authKey[i] = static_cast<uint8_t> (0x30 + i);
	const std::string secret = "core-cache-secret";
	const uint64_t originalExpiration
		= i2p::util::GetMillisecondsSinceEpoch () + 3600ULL * 1000ULL + 321ULL;
	const uint64_t expectedSeconds
		= originalExpiration / 1000ULL + (originalExpiration % 1000ULL ? 1ULL : 0ULL);

	ClearI2CPBlindingInfos ();
	I2CPBlindingInfo info;
	info.endpointType = eI2CPBlindingEndpointDestination;
	info.identity = std::make_shared<IdentityEx> (identity);
	info.signingKeyType = signingType;
	info.signingKey.assign (signingKey, signingKey + signingKeyLen);
	info.authType = eI2CPBlindingAuthPSK;
	info.authPrivateKey.assign (authKey.begin (), authKey.end ());
	info.hasSecret = true;
	info.secret = secret;
	info.expiration = originalExpiration;
	StoreI2CPBlindingInfo (info);

	auto entry = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (entry.has_value ());
	assert (entry->unblindedKey.type == signingType);
	assert (!memcmp (entry->unblindedKey.publicKey.data (), signingKey, signingKeyLen));
	assert (entry->destination && entry->destination->GetIdentHash () == destHash);
	assert (entry->destinationHash == destHash);
	assert (entry->authType == BLIND_CACHE_AUTH_PSK);
	assert (entry->authKey.equals (
		std::span<const uint8_t> (authKey.data (), authKey.size ())));
	assert (entry->secret.as_string_view () == secret);
	assert (entry->expiration == expectedSeconds);
	auto byDestination = netdb.FindBlindingInfoByDestinationHash (destHash);
	assert (byDestination.has_value ());
	assert (byDestination->unblindedKey == entry->unblindedKey);
	std::shared_ptr<const BlindedPublicKey> mapped;
	i2p::SecureBytes mappedAuth;
	assert (BuildBlindingKeyFromCache (*byDestination, mapped, mappedAuth));
	assert (mapped && mapped->RequiresClientAuth () && mapped->HasSecret ());
	assert (mappedAuth.equals (authKey));
	mappedAuth.clear ();
	assert (byDestination->authKey.equals (authKey));
	auto byStore = netdb.FindBlindingInfoByBlindedStoreHash (entry->blindedStoreHash);
	assert (byStore.has_value ());
	assert (byStore->destinationHash == destHash);

	I2CPBlindingInfo found;
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, found));
	assert (found.authType == eI2CPBlindingAuthPSK);
	assert (found.authPrivateKey == std::vector<uint8_t> (authKey.begin (), authKey.end ()));
	assert (found.hasSecret && found.secret == secret);
	assert (found.identity && found.identity->GetIdentHash () == destHash);
	assert (found.expiration == expectedSeconds * 1000ULL);

	// A key-only record has reverse lookup but never a destination-hash
	// mapping. A later destination-bearing record attaches that mapping to
	// the existing key entry.
	ClearI2CPBlindingInfos ();
	I2CPBlindingInfo keyOnly;
	keyOnly.endpointType = eI2CPBlindingEndpointKey;
	keyOnly.signingKeyType = signingType;
	keyOnly.signingKey.assign (signingKey, signingKey + signingKeyLen);
	keyOnly.authType = eI2CPBlindingAuthNone;
	StoreI2CPBlindingInfo (keyOnly);
	auto keyEntry = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (keyEntry.has_value ());
	assert (!keyEntry->destination);
	assert (keyEntry->destinationHash.IsZero ());
	assert (!netdb.FindBlindingInfoByDestinationHash (destHash));
	assert (netdb.FindBlindingInfoByBlindedStoreHash (keyEntry->blindedStoreHash));
	I2CPBlindingInfo withDestination = keyOnly;
	withDestination.endpointType = eI2CPBlindingEndpointDestination;
	withDestination.identity = std::make_shared<IdentityEx> (identity);
	StoreI2CPBlindingInfo (withDestination);
	auto attached = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (attached.has_value ());
	assert (attached->destination && attached->destination->GetIdentHash () == destHash);
	assert (attached->destinationHash == destHash);
	assert (netdb.FindBlindingInfoByDestinationHash (destHash).has_value ());

	// The core cache's explicit daily rollover changes reverse lookup while
	// preserving the forward mappings; the next NetDb helper call lazily
	// rolls it back to the current UTC day.
	char currentDate[9] { };
	i2p::util::GetCurrentDate (currentDate);
	const std::string today (currentDate, 8);
	assert (today != "20000101");
	assert (NetDbLifecycleTestAccess::Rollover (netdb, 946684800ULL)); // 2000-01-01
	assert (NetDbLifecycleTestAccess::CurrentDate (netdb) == "20000101");
	assert (!NetDbLifecycleTestAccess::Reverse (netdb, attached->blindedStoreHash));
	const BlindedPublicKey dayKey (std::make_shared<IdentityEx> (identity));
	const IdentHash oldDayStoreHash = dayKey.GetStoreHash ("20000101");
	assert (!oldDayStoreHash.IsZero ());
	assert (NetDbLifecycleTestAccess::Reverse (netdb, oldDayStoreHash).has_value ());
	auto restored = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (restored.has_value ());
	assert (NetDbLifecycleTestAccess::CurrentDate (netdb) == today);
	assert (NetDbLifecycleTestAccess::Reverse (netdb, restored->blindedStoreHash).has_value ());
	assert (!NetDbLifecycleTestAccess::Reverse (netdb, oldDayStoreHash));

	// I2CP millisecond expiry converts to core seconds; expired records are
	// pruned on access and Clear clears the shared core cache.
	ClearI2CPBlindingInfos ();
	I2CPBlindingInfo expired = keyOnly;
	expired.expiration = 1;
	StoreI2CPBlindingInfo (expired);
	assert (GetI2CPBlindingInfoCount () == 0);
	assert (!FindI2CPBlindingInfoBySigningKey (signingType, signingKey, signingKeyLen, found));
	ClearI2CPBlindingInfos ();
	StoreI2CPBlindingInfo (keyOnly);
	assert (GetI2CPBlindingInfoCount () == 1);
	ClearI2CPBlindingInfos ();
	assert (GetI2CPBlindingInfoCount () == 0);
	assert (!netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen)));

	// An empty FLAG_SECRET marker round-trips exactly, keeps the
	// destination mapping but installs no reverse store hash, and
	// distinguishes marker/byte changes from identical updates.
	ClearI2CPBlindingInfos ();
	const uint64_t markerExpiration
		= (i2p::util::GetMillisecondsSinceEpoch () / 1000ULL + 3600ULL) * 1000ULL;
	I2CPBlindingInfo marker;
	marker.endpointType = eI2CPBlindingEndpointDestination;
	marker.identity = std::make_shared<IdentityEx> (identity);
	marker.signingKeyType = signingType;
	marker.signingKey.assign (signingKey, signingKey + signingKeyLen);
	marker.blindType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	marker.authType = eI2CPBlindingAuthNone;
	marker.hasSecret = true;
	marker.secret.clear ();
	marker.expiration = markerExpiration;
	StoreI2CPBlindingInfo (marker);
	auto markerEntry = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (markerEntry.has_value ());
	assert (markerEntry->secretRequired && markerEntry->secret.empty ());
	assert (markerEntry->destination
		&& markerEntry->destination->GetIdentHash () == destHash);
	assert (markerEntry->destinationHash == destHash);
	assert (markerEntry->blindedStoreHash.IsZero ());
	assert (!netdb.FindBlindingInfoByBlindedStoreHash (IdentHash { }));
	auto markerByDestination
		= netdb.FindBlindingInfoByDestinationHash (destHash);
	assert (markerByDestination.has_value ());
	assert (markerByDestination->secretRequired
		&& markerByDestination->secret.empty ());
	I2CPBlindingInfo markerFound;
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, markerFound));
	assert (markerFound.hasSecret && markerFound.secret.empty ());
	assert (markerFound.identity
		&& markerFound.identity->GetIdentHash () == destHash);
	assert (markerFound.blindType == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519);
	// A cached destination never bypasses the missing-secret result.
	assert (GetI2CPHostReplyResultForBlinding (markerFound.authType, false,
		false, markerFound.hasSecret, !markerFound.secret.empty ())
		== eI2CPHostReplySecretRequired);
	const uint64_t markerRevision = NetDbLifecycleTestAccess::StateRevision (netdb);
	StoreI2CPBlindingInfo (marker);
	assert (NetDbLifecycleTestAccess::StateRevision (netdb) == markerRevision);

	I2CPBlindingInfo markerWithSecret = marker;
	markerWithSecret.secret = "marker-secret";
	StoreI2CPBlindingInfo (markerWithSecret);
	assert (NetDbLifecycleTestAccess::StateRevision (netdb) > markerRevision);
	auto secretEntry = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (secretEntry.has_value ());
	assert (secretEntry->secretRequired
		&& secretEntry->secret.as_string_view () == "marker-secret");
	assert (!secretEntry->blindedStoreHash.IsZero ());
	assert (netdb.FindBlindingInfoByBlindedStoreHash (
		secretEntry->blindedStoreHash));
	const uint64_t secretRevision
		= NetDbLifecycleTestAccess::StateRevision (netdb);
	StoreI2CPBlindingInfo (markerWithSecret);
	assert (NetDbLifecycleTestAccess::StateRevision (netdb) == secretRevision);

	StoreI2CPBlindingInfo (marker);
	assert (NetDbLifecycleTestAccess::StateRevision (netdb) > secretRevision);
	auto clearedEntry = netdb.FindBlindingInfoBySigningKey (
		signingType, std::span<const uint8_t> (signingKey, signingKeyLen));
	assert (clearedEntry.has_value ());
	assert (clearedEntry->secretRequired && clearedEntry->secret.empty ());
	assert (clearedEntry->blindedStoreHash.IsZero ());
	assert (!netdb.FindBlindingInfoByBlindedStoreHash (
		secretEntry->blindedStoreHash));
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, markerFound));
	assert (markerFound.hasSecret && markerFound.secret.empty ());

	// Marker false with non-empty secret is rejected without change.
	const uint64_t rejectRevision
		= NetDbLifecycleTestAccess::StateRevision (netdb);
	I2CPBlindingInfo invalidMarker = marker;
	invalidMarker.hasSecret = false;
	invalidMarker.secret = "invalid-marker-secret";
	StoreI2CPBlindingInfo (invalidMarker);
	assert (NetDbLifecycleTestAccess::StateRevision (netdb)
		== rejectRevision);
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, markerFound));
	assert (markerFound.hasSecret && markerFound.secret.empty ());

	// A replacement auth record without FLAG_SECRET drops the stale
	// marker and secret instead of retaining them.
	I2CPBlindingInfo both = marker;
	both.secret = "stale-secret";
	both.authType = eI2CPBlindingAuthPSK;
	both.authPrivateKey.assign (32, 0x77);
	StoreI2CPBlindingInfo (both);
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, markerFound));
	assert (markerFound.hasSecret && markerFound.secret == "stale-secret");
	assert (markerFound.authType == eI2CPBlindingAuthPSK);
	I2CPBlindingInfo rotated = both;
	rotated.hasSecret = false;
	rotated.secret.clear ();
	rotated.authPrivateKey.assign (32, 0x78);
	StoreI2CPBlindingInfo (rotated);
	assert (FindI2CPBlindingInfoBySigningKey (
		signingType, signingKey, signingKeyLen, markerFound));
	assert (!markerFound.hasSecret && markerFound.secret.empty ());
	assert (markerFound.authPrivateKey
		== std::vector<uint8_t> (32, 0x78));
	ClearI2CPBlindingInfos ();
}

void TestServiceRecords (const i2p::data::PrivateKeys & keys)
{
	using namespace i2p::data;
	using i2p::util::Mapping;
	Mapping params { { "i2cp.leaseSetPrivKey", "ignored" } };
	assert (LeaseSetServiceRecords (&params).Encoded () == std::vector<uint8_t> (2, 0));
	assert (params.Insert ("i2cp.leaseSetOption.0", "b=v=1"));
	assert (params.Insert ("i2cp.leaseSetOption.1", "a=x"));
	const LeaseSetServiceRecords records (&params);
	const std::vector<uint8_t> expected { 0, 14, 1, 'a', '=', 1, 'x', ';', 1, 'b', '=', 3, 'v', '=', '1', ';' };
	assert (records.Encoded () == expected);
	auto rejects = [] (const Mapping & input)
	{
		try { (void)LeaseSetServiceRecords (&input); }
		catch (const std::invalid_argument &) { return true; }
		return false;
	};
	assert (rejects ({ { "i2cp.leaseSetOption.1", "gap=value" } }));
	assert (rejects ({ { "i2cp.leaseSetOption.0", "password=value" } }));
	assert (rejects ({ { "i2cp.leaseSetOption.0", "a=\n" } }));
	assert (params.Insert ("i2cp.leaseSetOption.2", "a=y"));
	assert (rejects (params));
	Mapping ten, oversized;
	for (int index = 0; index < 10; ++index)
	{
		const auto option = "i2cp.leaseSetOption." + std::to_string (index);
		const auto pair = std::to_string (index) + "=";
		assert (ten.Insert (option, pair + "x"));
		assert (oversized.Insert (option, pair + std::string (210, 'x')));
	}
	assert (LeaseSetServiceRecords (&ten).Encoded ().size () == 62);
	assert (rejects (oversized));
	assert (ten.Insert ("i2cp.leaseSetOption.10", "extra=x"));
	assert (rejects (ten));

	auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	key->pub.assign (32, 0x44);
	LocalLeaseSet2::EncryptionKeys sections { key };
	std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels;
	const auto now = i2p::util::GetSecondsSinceEpoch ();
	const auto offset = keys.GetPublic ()->GetFullLen () + 8;
	LocalLeaseSet2 empty (NETDB_STORE_TYPE_STANDARD_LEASESET2, keys, sections, tunnels, true, now);
	assert (empty.GetBuffer () && !empty.GetBuffer ()[offset] && !empty.GetBuffer ()[offset + 1]);
	for (const bool encrypted : { false, true })
	{
		auto local = std::make_shared<LocalLeaseSet2> (
			NETDB_STORE_TYPE_STANDARD_LEASESET2, keys, sections, tunnels, true, now, encrypted, records);
		assert (local->GetBuffer () && local->GetBufferLen () == empty.GetBufferLen () + expected.size () - 2);
		assert (std::equal (expected.begin (), expected.end (), local->GetBuffer () + offset));
		const auto len = local->GetBufferLen () + 1 - keys.GetSignatureLen ();
		const auto start = local->GetBuffer () - 1;
		assert (keys.GetPublic ()->Verify (start, len, start + len));
		if (encrypted)
		{
			LocalEncryptedLeaseSet2 outer (local, keys);
			assert (outer.GetBuffer () && outer.GetInnerLeaseSet () == local);
		}
	}
}

void TestLookupSnapshot (const i2p::data::PrivateKeys & keys)
{
	using namespace i2p::client;
	using namespace i2p::data;
	const auto identity = keys.GetPublic ();
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const std::vector<uint8_t> options { 0, 6, 1, 'a', '=', 1, 'b', ';' };
	std::vector<uint8_t> body { NETDB_STORE_TYPE_STANDARD_LEASESET2 };
	AppendIdentity (body, *identity);
	Append32 (body, now);
	Append16 (body, 300);
	Append16 (body, 0);
	body.insert (body.end (), options.begin (), options.end ());
	body.push_back (1);
	Append16 (body, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	Append16 (body, 32);
	const auto * key = identity->GetEncryptionPublicKey ();
	body.insert (body.end (), key, key + 32);
	body.push_back (1);
	body.resize (body.size () + 32, 0x20);
	Append32 (body, 42);
	Append32 (body, now + 300);
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (keys.Sign (body.data (), static_cast<int> (body.size ()), signature.data ()));
	body.insert (body.end (), signature.begin (), signature.end ());
	std::shared_ptr<LeaseSet> snapshot = std::make_shared<LeaseSet2> (body[0], body.data () + 1, body.size () - 1);
	assert (snapshot->IsValid ());
	const auto expected = BuildI2CPHostReplyPayload (7, 9, identity, options);
	assert (BuildI2CPLookupReply (7, 9, snapshot, true, eI2CPHostReplySuccess) == expected);
	assert (BuildI2CPLookupReply (7, 9, snapshot, false, eI2CPHostReplySuccess) ==
		BuildI2CPHostReplyPayload (7, 9, identity));
	assert (BuildI2CPLookupReply (7, 9, std::move (snapshot), true, eI2CPHostReplySuccess) == expected);
	assert (!snapshot);
	const auto failed = BuildI2CPLookupReply (7, 9, nullptr, true, eI2CPHostReplyDecryptionFailure);
	assert (failed.size () == 7 && failed[6] == eI2CPHostReplyDecryptionFailure);
}

void TestSendDeadline ()
{
	using namespace std::chrono;
	using i2p::client::I2CPSendPolicy;
	using Clock = I2CPSendPolicy::Clock;
	const auto start = Clock::time_point {} + seconds (1);
	constexpr uint64_t epoch = 1'700'000'000'000ULL;
	// Values below 24 hours are relative intervals (Java compatibility)
	// and are clamped to the 8..90 second active window.
	const auto interval = I2CPSendPolicy::FromEpoch (1500, epoch, start);
	assert (!interval.Expired (start + milliseconds (7999)));
	assert (interval.Expired (start + milliseconds (8000)));
	// Absolute timestamps in the past are expired; one second ahead is
	// clamped up to the minimum.
	assert (I2CPSendPolicy::FromEpoch (epoch - 1, epoch, start).Expired (start));
	assert (I2CPSendPolicy::FromEpoch (epoch, epoch, start).Expired (start));
	const auto minimum = I2CPSendPolicy::FromEpoch (epoch + 1000, epoch, start);
	assert (!minimum.Expired (start + milliseconds (7999)));
	assert (minimum.Expired (start + milliseconds (8000)));
	const auto distant = I2CPSendPolicy::FromEpoch (epoch + 86400000ULL, epoch, start);
	assert (!distant.Expired (start + milliseconds (89999)));
	assert (distant.Expired (start + milliseconds (90000)));
	assert (!I2CPSendPolicy::FromEpoch (0, epoch, start).Expired (Clock::time_point::max ()));
	const auto saturated = I2CPSendPolicy::FromEpoch (0xffffffffffffULL, 1000, start);
	assert (saturated.limit > start && saturated.limit < Clock::time_point::max ());

	const auto suppressed = I2CPSendPolicy::FromEpoch (0, 1000, start, 0x01ff);
	assert (!suppressed.Expired (Clock::time_point::max ()));
	assert (!suppressed.delivery.bundleLeaseSet);
	assert (suppressed.delivery.TagCount (32) == 160);
	assert (suppressed.delivery.TagCount (0) == 0);
	assert (suppressed.delivery.NeedsTags (32, 191));
	assert (!suppressed.delivery.NeedsTags (32, 192));
	assert (!suppressed.delivery.NeedsTags (0, 0));
	assert (interval.delivery.bundleLeaseSet && interval.delivery.TagCount (32) == 32);
	assert (interval.delivery.NeedsTags (32, 21) && !interval.delivery.NeedsTags (32, 22));
	const auto reserved = I2CPSendPolicy::Decode (0xfe00);
	assert (reserved.bundleLeaseSet && !reserved.tags && !reserved.threshold);
	const auto countOnly = I2CPSendPolicy::Decode (0x000a);
	assert (countOnly.TagCount (32) == 51 && !countOnly.NeedsTags (32, 22));
	const auto minimumOnly = I2CPSendPolicy::Decode (0x00d0);
	assert (minimumOnly.TagCount (32) == 32 && !minimumOnly.NeedsTags (32, 117));
	auto oversized = countOnly;
	oversized.tags = 65535;
	assert (oversized.TagCount (32) == 200);
}

void TestHostReplyEncoding (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;

	// Auth scheme -> HostReply result mapping. Java has no DH+PSK scheme;
	// missing auth material for DH or PSK is KEY_REQUIRED.
	assert (GetI2CPHostReplyResultForAuth (eI2CPBlindingAuthNone, false) == eI2CPHostReplySuccess);
	assert (GetI2CPHostReplyResultForAuth (eI2CPBlindingAuthDH, false) == eI2CPHostReplyKeyRequired);
	assert (GetI2CPHostReplyResultForAuth (eI2CPBlindingAuthPSK, false) == eI2CPHostReplyKeyRequired);
	assert (GetI2CPHostReplyResultForAuth (eI2CPBlindingAuthDH, true) == eI2CPHostReplySuccess);
	assert (GetI2CPHostReplyResultForAuth (eI2CPBlindingAuthPSK, true) == eI2CPHostReplySuccess);
	assert (GetI2CPHostReplyResultForAuth (2, false) == eI2CPHostReplyFailure);
	assert (GetI2CPHostReplyResultForAuth (9, false) == eI2CPHostReplyFailure);

	auto identityCopy = std::make_shared<i2p::data::IdentityEx> (identity);

	// Success layout: sessionId, requestId, result 0, identity, options.
	{
		const std::vector<uint8_t> options { 0, 0 };
		auto payload = BuildI2CPHostReplyPayload (0x11223344, 0x5566, identityCopy, options);
		assert (payload.size () == identity.GetFullLen () + 7 + options.size ());
		assert (payload[0] == 0x55 && payload[1] == 0x66);
		assert (payload[2] == 0x11 && payload[3] == 0x22 && payload[4] == 0x33 && payload[5] == 0x44);
		assert (payload[6] == eI2CPHostReplySuccess);
		i2p::data::IdentityEx parsed (payload.data () + 7, payload.size () - 7);
		assert (parsed.GetIdentHash () == identity.GetIdentHash ());
		assert (payload[payload.size () - 2] == 0 && payload[payload.size () - 1] == 0);
	}

	// Every failure is the 7-byte layout with the Java result code; an
	// identity passed alongside a failure result is dropped.
	const uint8_t failures[]
		= { eI2CPHostReplySecretRequired, eI2CPHostReplyKeyRequired, eI2CPHostReplySecretAndKeyRequired,
			  eI2CPHostReplyDecryptionFailure, eI2CPHostReplyLeaseSetLookupFailure, eI2CPHostReplyFailure };
	for (auto result : failures)
	{
		auto payload = BuildI2CPHostReplyPayload (0x01020304, 0x0a0b, identityCopy, { 0, 0 }, result);
		assert (payload.size () == 7);
		assert (payload[6] == result);
	}
	{
		// No identity and no explicit result keeps the generic failure.
		auto payload = BuildI2CPHostReplyPayload (1, 2, nullptr);
		assert (payload.size () == 7);
		assert (payload[6] == eI2CPHostReplyFailure);
	}
}

void TestHostLookupParser (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;
	I2CPHostLookupRequest request;

	auto appendHeader = [] (std::vector<uint8_t> & buf, uint8_t type)
	{
		Append16 (buf, 0x1234);
		Append32 (buf, 0xdeadbeef);
		Append32 (buf, 5000);
		buf.push_back (type);
	};
	{
		std::vector<uint8_t> buf;
		appendHeader (buf, 0);
		for (int i = 0; i < 32; ++i) buf.push_back ((uint8_t)i);
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Ok);
		assert (request.sessionID == 0x1234 && request.requestID == 0xdeadbeef && request.timeout == 5000);
		assert (request.lookupType == 0 && !request.requestOptions);
		assert (request.hasHash && !request.hasHost && request.hash.data ()[0] == 0 && request.hash.data ()[31] == 31);
		for (size_t length = 0; length < buf.size (); ++length)
			assert (ParseI2CPHostLookupMessage (buf.data (), length, request) == I2CPHostLookupParse::Malformed);
		auto trailing = buf;
		trailing.push_back (0);
		assert (ParseI2CPHostLookupMessage (trailing.data (), trailing.size (), request)
			== I2CPHostLookupParse::Malformed);
	}
	{
		std::vector<uint8_t> buf;
		appendHeader (buf, 2);
		for (int i = 0; i < 32; ++i) buf.push_back ((uint8_t)(i + 1));
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Ok);
		assert (request.requestOptions && request.hasHash && !request.hasHost);
		auto trailing = buf;
		trailing.push_back (0);
		assert (ParseI2CPHostLookupMessage (trailing.data (), trailing.size (), request)
			== I2CPHostLookupParse::Malformed);
	}
	{
		const std::string host = "example.i2p";
		for (uint8_t type : { (uint8_t)1, (uint8_t)3 })
		{
			std::vector<uint8_t> buf;
			appendHeader (buf, type);
			buf.push_back ((uint8_t)host.size ());
			buf.insert (buf.end (), host.begin (), host.end ());
			assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Ok);
			assert (request.requestOptions == (type == 3) && request.hasHost && !request.hasHash);
			assert (request.host == host);
			for (size_t length = 11; length < buf.size (); ++length)
				assert (ParseI2CPHostLookupMessage (buf.data (), length, request) == I2CPHostLookupParse::Malformed);
			auto trailing = buf;
			trailing.push_back (0);
			assert (ParseI2CPHostLookupMessage (trailing.data (), trailing.size (), request)
				== I2CPHostLookupParse::Malformed);
			auto empty = buf;
			empty[11] = 0;
			assert (ParseI2CPHostLookupMessage (empty.data (), 12, request) == I2CPHostLookupParse::Malformed);
		}
	}
	{
		std::vector<uint8_t> identityBuf (identity.GetFullLen ());
		assert (identity.ToBuffer (identityBuf.data (), identityBuf.size ()) == identityBuf.size ());
		std::vector<uint8_t> buf;
		appendHeader (buf, 4);
		buf.insert (buf.end (), identityBuf.begin (), identityBuf.end ());
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Ok);
		assert (request.requestOptions && request.hasHash && request.identityLen == identityBuf.size ());
		assert (request.hash == identity.GetIdentHash ());
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size () - 1, request) == I2CPHostLookupParse::Malformed);
		auto trailing = buf;
		trailing.push_back (0);
		assert (ParseI2CPHostLookupMessage (trailing.data (), trailing.size (), request)
			== I2CPHostLookupParse::Malformed);
	}
	{
		std::vector<uint8_t> buf;
		appendHeader (buf, 5);
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Unsupported);
		assert (request.sessionID == 0x1234 && request.requestID == 0xdeadbeef && !request.requestOptions);
		// Unsupported types keep their result regardless of trailing bytes.
		buf.push_back (0);
		assert (ParseI2CPHostLookupMessage (buf.data (), buf.size (), request) == I2CPHostLookupParse::Unsupported);
	}
}

void TestSendMessageSeams (const i2p::data::IdentityEx & identity)
{
	using namespace i2p::client;

	std::vector<uint8_t> identityBuf (identity.GetFullLen ());
	const size_t identityWritten = identity.ToBuffer (identityBuf.data (), identityBuf.size ());
	assert (identityWritten == identityBuf.size ());
	(void)identityWritten;
	const std::vector<uint8_t> payload { 1, 2, 3, 4 };

	auto makeRequest = [&] (bool expires, uint64_t expiration)
	{
		std::vector<uint8_t> buf;
		Append16 (buf, 0x0102);
		buf.insert (buf.end (), identityBuf.begin (), identityBuf.end ());
		Append32 (buf, (uint32_t)payload.size ());
		buf.insert (buf.end (), payload.begin (), payload.end ());
		Append32 (buf, 0xdeadbeef);
		if (expires)
		{
			Append16 (buf, 0x01a5);
			buf.push_back ((uint8_t)((expiration >> 40) & 0xff));
			buf.push_back ((uint8_t)((expiration >> 32) & 0xff));
			buf.push_back ((uint8_t)((expiration >> 24) & 0xff));
			buf.push_back ((uint8_t)((expiration >> 16) & 0xff));
			buf.push_back ((uint8_t)((expiration >> 8) & 0xff));
			buf.push_back ((uint8_t)(expiration & 0xff));
		}
		return buf;
	};

	// SEND MESSAGE: parsed, accepted and expired-free.
	{
		auto buf = makeRequest (false, 0);
		I2CPSendMessageRequest request;
		assert (ParseI2CPSendMessage (buf.data (), buf.size (), false, request));
		assert (request.sessionID == 0x0102);
		assert (request.hasNonce && request.nonce == 0xdeadbeef);
		assert (request.identityLen == identityBuf.size ());
		assert (request.payloadLen == payload.size ());
		assert (request.expiration == 0 && request.flags == 0);
		assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::Ok);
		// Foreign session id and a missing session object are BAD_SESSION.
		assert (CheckI2CPSendMessage (request, 0x0203, true, 1000) == I2CPSendMessageCheck::BadSession);
		assert (CheckI2CPSendMessage (request, 0x0102, false, 1000) == I2CPSendMessageCheck::BadSession);
	}

	// SEND MESSAGE EXPIRES: values below 24h are relative intervals
	// (Java compatibility), larger values are epoch milliseconds, 0 =
	// never.
	{
		auto buf = makeRequest (true, 5000);
		I2CPSendMessageRequest request;
		assert (ParseI2CPSendMessage (buf.data (), buf.size (), true, request));
		assert (request.expiration == 5000);
		const auto options = I2CPSendPolicy::Decode (request.flags);
		assert (options.tags == 12 && options.threshold == 57 && !options.bundleLeaseSet);
		assert (CheckI2CPSendMessage (request, 0x0102, true, 4000) == I2CPSendMessageCheck::Ok);
		assert (CheckI2CPSendMessage (request, 0x0102, true, 6000) == I2CPSendMessageCheck::Ok);

		constexpr uint64_t absolute = 1'700'000'000'000ULL;
		auto absoluteRequest = makeRequest (true, absolute);
		assert (ParseI2CPSendMessage (absoluteRequest.data (), absoluteRequest.size (), true, request));
		assert (request.expiration == absolute);
		assert (CheckI2CPSendMessage (request, 0x0102, true, absolute - 1000) == I2CPSendMessageCheck::Ok);
		assert (CheckI2CPSendMessage (request, 0x0102, true, absolute) == I2CPSendMessageCheck::Expired);
		assert (CheckI2CPSendMessage (request, 0x0102, true, absolute + 1000) == I2CPSendMessageCheck::Expired);

		auto noExpiry = makeRequest (true, 0);
		assert (ParseI2CPSendMessage (noExpiry.data (), noExpiry.size (), true, request));
		assert (CheckI2CPSendMessage (request, 0x0102, true, 6000) == I2CPSendMessageCheck::Ok);
	}

	// Malformed layouts are rejected and the session identifier is
	// preserved.
	{
		auto buf = makeRequest (false, 0);
		I2CPSendMessageRequest request;
		assert (!ParseI2CPSendMessage (buf.data (), 1, false, request));
		assert (!ParseI2CPSendMessage (buf.data (), 2, false, request));
		// Trailing bytes are malformed (Java requires an exact payload size).
		auto trailing = buf;
		trailing.push_back (0);
		assert (!ParseI2CPSendMessage (trailing.data (), trailing.size (), false, request));
		// An expires layout parsed as SEND MESSAGE has extra bytes too.
		auto expires = makeRequest (true, 1000);
		assert (!ParseI2CPSendMessage (expires.data (), expires.size (), false, request));
		assert (ParseI2CPSendMessage (expires.data (), expires.size (), true, request));
		// A truncated identity is rejected.
		assert (!ParseI2CPSendMessage (buf.data (), 2 + identityBuf.size () - 1, false, request));
	}

	// The statuses the handler maps to are the Java codes 0..23.
	assert ((int)eI2CPMessageStatusAvailable == 0);
	assert ((int)eI2CPMessageStatusAccepted == 1);
	assert ((int)eI2CPMessageStatusBestEffortFailure == 3);
	assert ((int)eI2CPMessageStatusGuaranteedSuccess == 4);
	assert ((int)eI2CPMessageStatusLocalSuccess == 6);
	assert ((int)eI2CPMessageStatusLocalFailure == 7);
	assert ((int)eI2CPMessageStatusBadSession == 10);
	assert ((int)eI2CPMessageStatusBadMessage == 11);
	assert ((int)eI2CPMessageStatusBadOptions == 12);
	assert ((int)eI2CPMessageStatusOverflow == 13);
	assert ((int)eI2CPMessageStatusSendFailureExpired == 14);
	assert ((int)eI2CPMessageStatusLocalLeaseSet == 15);
	assert ((int)eI2CPMessageStatusNoLocalTunnels == 16);
	assert ((int)eI2CPMessageStatusUnsupportedEncryption == 17);
	assert ((int)eI2CPMessageStatusDestinationFailure == 18);
	assert ((int)eI2CPMessageStatusBadLeaseSet == 19);
	assert ((int)eI2CPMessageStatusExpiredLeaseSet == 20);
	assert ((int)eI2CPMessageStatusNoLeaseSet == 21);
	assert ((int)eI2CPMessageStatusMetaLeaseSet == 22);
	assert ((int)eI2CPMessageStatusLoopback == 23);
	assert (!IsI2CPTerminalMessageStatus (eI2CPMessageStatusAccepted));
	assert (IsI2CPTerminalMessageStatus (eI2CPMessageStatusLoopback));

	// Reserved option bits are BadOptions; reliability hints are ignored.
	{
		auto buf = makeRequest (true, 1000);
		const auto flagsOffset = 2 + identityBuf.size () + 4 + payload.size () + 4;
		buf[flagsOffset] = 0x08; // reserved bit 11 (0x0800)
		buf[flagsOffset + 1] = 0;
		I2CPSendMessageRequest request;
		assert (ParseI2CPSendMessage (buf.data (), buf.size (), true, request));
		assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::BadOptions);
		buf[flagsOffset] = 0x06; // reliability bits 0x0200/0x0400
		buf[flagsOffset + 1] = 0x00;
		assert (ParseI2CPSendMessage (buf.data (), buf.size (), true, request));
		assert (CheckI2CPSendMessage (request, 0x0102, true, 1000) == I2CPSendMessageCheck::Ok);
	}
}

void TestDataPayloadCapacity ()
{
	using i2p::client::AppendI2CPDataPayload;
	constexpr size_t guard = 8;
	std::vector<uint8_t> storage (i2p::I2NP_MAX_MESSAGE_SIZE + 2 * guard, 0xA5);
	std::vector<uint8_t> payload (i2p::I2NP_MAX_MESSAGE_SIZE, 0x5A);
	i2p::I2NPMessage message;
	message.buf = storage.data () + guard;
	message.maxLen = i2p::I2NP_MAX_MESSAGE_SIZE;
	const auto initialLen = message.len;
	const size_t maxPayload = message.maxLen - initialLen - sizeof (uint32_t);
	const auto original = storage;
	for (const size_t length : { maxPayload + 1, std::numeric_limits<size_t>::max () })
	{
		assert (!AppendI2CPDataPayload (message, payload.data (), length));
		assert (message.len == initialLen && storage == original);
	}
	assert (!AppendI2CPDataPayload (message, nullptr, 0));
	assert (message.len == initialLen && storage == original);
	assert (AppendI2CPDataPayload (message, payload.data (), maxPayload));
	assert (message.len == message.maxLen);
	assert (bufbe32toh (message.GetPayload ()) == maxPayload);
	assert (std::equal (payload.begin (), payload.begin () + maxPayload, message.GetPayload () + 4));
	for (size_t i = 0; i < guard; ++i)
	{
		assert (storage[i] == 0xA5);
		assert (storage[guard + message.maxLen + i] == 0xA5);
	}
	// Reusing a populated message is refused rather than overwriting it.
	const auto populated = storage;
	assert (!AppendI2CPDataPayload (message, payload.data (), 1));
	assert (storage == populated);

	for (const size_t remaining : { size_t { 3 }, size_t { 4 } })
	{
		i2p::I2NPMessage smallMessage;
		smallMessage.buf = storage.data () + guard;
		smallMessage.maxLen = smallMessage.len + remaining;
		const auto before = storage;
		assert (!AppendI2CPDataPayload (smallMessage, payload.data (), 1));
		assert (storage == before);
		if (remaining == 4)
		{
			assert (AppendI2CPDataPayload (smallMessage, payload.data (), 0));
			assert (smallMessage.len == smallMessage.maxLen && bufbe32toh (smallMessage.GetPayload ()) == 0);
		}
	}
	i2p::I2NPMessage invalid;
	assert (!AppendI2CPDataPayload (invalid, payload.data (), 1));
	invalid.buf = storage.data ();
	invalid.offset = std::numeric_limits<size_t>::max () - i2p::I2NP_HEADER_SIZE - 8;
	invalid.len = invalid.offset + i2p::I2NP_HEADER_SIZE;
	invalid.maxLen = std::numeric_limits<size_t>::max ();
	assert (!AppendI2CPDataPayload (invalid, payload.data (), 1));
	invalid.offset = std::numeric_limits<size_t>::max ();
	invalid.len = invalid.offset;
	invalid.maxLen = storage.size ();
	assert (!AppendI2CPDataPayload (invalid, payload.data (), 1));
}

void TestOutboundFrameCapacity ()
{
	using namespace i2p::client;
	std::vector<uint8_t> payload (I2CP_MAX_MESSAGE_LENGTH, 0xA7);
	constexpr size_t capacity = I2CP_MAX_MESSAGE_LENGTH - I2CP_HEADER_SIZE;
	for (size_t prefix : { size_t { 0 }, size_t { 10 } })
	{
		const size_t maximum = capacity - prefix;
		assert (!CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, payload.data (), maximum + 1, prefix));
		assert (!CreateI2CPMessageFrame (
			I2CP_MESSAGE_PAYLOAD_MESSAGE, payload.data (), std::numeric_limits<size_t>::max (), prefix));
		assert (!CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, nullptr, 1, prefix));
		auto frame = CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, payload.data (), maximum, prefix);
		assert (frame && frame->len == I2CP_MAX_MESSAGE_LENGTH);
		assert (bufbe32toh (frame->buf) == capacity);
		assert (frame->buf[I2CP_HEADER_TYPE_OFFSET] == I2CP_MESSAGE_PAYLOAD_MESSAGE);
		for (size_t i = 0; i < prefix; ++i) assert (frame->buf[I2CP_HEADER_SIZE + i] == 0);
		assert (std::equal (payload.begin (), payload.begin () + maximum, frame->buf + I2CP_HEADER_SIZE + prefix));
		auto empty = CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, nullptr, 0, prefix);
		assert (empty && empty->len == I2CP_HEADER_SIZE + prefix);
		assert (bufbe32toh (empty->buf) == prefix);
	}
	assert (!CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, payload.data (), 0, capacity + 1));
	assert (!CreateI2CPMessageFrame (
		I2CP_MESSAGE_PAYLOAD_MESSAGE, payload.data (), 0, std::numeric_limits<size_t>::max ()));
	auto prefixOnly = CreateI2CPMessageFrame (I2CP_MESSAGE_PAYLOAD_MESSAGE, nullptr, 0, capacity);
	assert (prefixOnly && prefixOnly->len == I2CP_MAX_MESSAGE_LENGTH);
	assert (std::all_of (prefixOnly->buf + I2CP_HEADER_SIZE, prefixOnly->buf + prefixOnly->len,
		[] (uint8_t value) { return value == 0; }));
}

void TestAdmissionPolicy ()
{
	using namespace i2p::client;

	auto defaults = MakeI2CPAdmissionPolicy (0, 0);
	assert (defaults.maxConnections == I2CP_MAX_CONNECTIONS_DEFAULT);
	assert (defaults.maxConnections == 50);
	assert (defaults.maxSessions == I2CP_MAX_SESSIONS_DEFAULT);
	assert (defaults.AcceptConnection (0));
	assert (defaults.AcceptConnection (defaults.maxConnections - 1));
	assert (!defaults.AcceptConnection (defaults.maxConnections));
	assert (!defaults.AcceptConnection (defaults.maxConnections + 1));
	assert (defaults.AcceptSession (0));
	assert (!defaults.AcceptSession (defaults.maxSessions));

	// A configured value is honoured up to the hard ceiling.
	auto configured = MakeI2CPAdmissionPolicy (4, 2);
	assert (configured.maxConnections == 4);
	assert (configured.maxSessions == 2);
	assert (configured.AcceptConnection (3));
	assert (!configured.AcceptConnection (4));
	assert (configured.AcceptSession (1));
	assert (!configured.AcceptSession (2));

	auto clamped = MakeI2CPAdmissionPolicy (I2CP_MAX_CONNECTIONS_LIMIT + 1000, I2CP_MAX_SESSIONS_LIMIT + 1000);
	assert (clamped.maxConnections == I2CP_MAX_CONNECTIONS_LIMIT);
	assert (clamped.maxSessions == I2CP_MAX_SESSIONS_LIMIT);
	assert (clamped.maxConnections == 2048);
	assert (clamped.AcceptConnection (I2CP_MAX_CONNECTIONS_LIMIT - 1));
	assert (!clamped.AcceptConnection (I2CP_MAX_CONNECTIONS_LIMIT));

	// The read deadlines are the documented bounds.
	assert (I2CP_HANDSHAKE_TIMEOUT == 30);
	assert (I2CP_BODY_TIMEOUT == 30);
}
} // namespace

int main ()
{
	auto keys = MakeDestinationKeys ();
	const auto & identity = *keys.GetPublic ();

	TestDestinationEndpoints (identity);
	TestOtherEndpoints (identity);
	TestRegistry (identity);
	TestRegistryCoreCacheIntegration (identity);
	TestLookupSnapshot (keys);
	TestServiceRecords (keys);
	TestSendDeadline ();
	TestHostReplyEncoding (identity);
	TestSendMessageSeams (identity);
	TestHostLookupParser (identity);
	TestDataPayloadCapacity ();
	TestOutboundFrameCapacity ();
	TestAdmissionPolicy ();

	return 0;
}

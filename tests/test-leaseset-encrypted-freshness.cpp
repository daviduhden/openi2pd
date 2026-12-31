/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test leaseset encrypted freshness.
 *
 * Checks the encrypted LeaseSet2 replay guard and blind-cache
 * integration: the signed outer published timestamp survives the
 * outer-only and decrypted parse, only a strictly newer reply replaces
 * the cached entry, a decrypted object keeps using the outer layout for
 * later Update()/IsNewer() calls, cached BlindingInfo material decrypts
 * inbound/unsolicited type-5 records under both keys, negative controls
 * stay outer-only, and FLAG_BLINDED creates the default mapping.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <stop_token>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio.hpp>

#include "BlindCache.h"
#include "Blinding.h"
#include "LeaseAccess.h"
#include "Crypto.h"
#include "Destination.h"
#include "Datagram.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "LeaseSetRefresh.h"
#include "NetDb.hpp"
#include "SecureBytes.h"
#include "Streaming.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelPool.h"

// The rollover test drains only a local executor and seeds requests
// before dispatch. No socket, thread or remote peer is needed.
namespace i2p::tunnel
{
struct TunnelPoolTestAccess
{
	static void AddOutbound (TunnelPool & pool)
	{
		auto tunnel = std::make_shared<ZeroHopsOutboundTunnel> ();
		tunnel->SetState (eTunnelStateEstablished);
		std::lock_guard lock (pool.m_OutboundTunnelsMutex);
		pool.m_OutboundTunnels.insert (std::move (tunnel));
	}
};
}

namespace i2p::data
{
struct NetDbLifecycleTestAccess
{
	static void SetLeaseSetCap (NetDb & db, size_t cap)
	{
		std::lock_guard lock (db.m_LeaseSetsMutex);
		db.m_LeaseSetCapOverride = cap;
	}
	static std::shared_ptr<LeaseSet> Answer (const NetDb & db, const IdentHash & key)
	{
		return db.FindAnswerableLeaseSetForLookup (key, i2p::util::GetMillisecondsSinceEpoch ());
	}
};

struct LeaseSet2TestAccess
{
	// Model a previously authenticated publication after suspension
	// without moving the system clock or accepting stale wire input.
	static void Suspend (LeaseSet2 & entry, uint32_t published, const IdentHash & store)
	{
		assert (entry.HasEncryptedOuter () && !store.IsZero ());
		entry.m_PublishedTimestamp = published;
		entry.m_StoreHash = store;
		entry.ExpireLease ();
	}
	static size_t ExtractClientAuthData (const LeaseSet2 & leaseSet, const uint8_t * buf, size_t len,
		const uint8_t * secret, const uint8_t * subcredential, uint8_t * authCookie)
	{
		return leaseSet.ExtractClientAuthData (buf, len, secret, subcredential, authCookie);
	}
	static void FailNextClientAuthHKDF (bool fail) noexcept { LeaseSet2::SetClientAuthHKDFFailureForTesting (fail); }
};
}

namespace i2p::client
{
struct LeaseSetLookupTestAccess
{
	static void Prepare (LeaseSetDestination & destination)
	{
		destination.StartPublishing ();
		const std::array<uint8_t, 256> encryptionKey { };
		auto local = std::make_shared<data::LocalLeaseSet> (destination.GetIdentity (), encryptionKey.data (),
			std::vector<std::shared_ptr<tunnel::InboundTunnel>> { });
		local->SetExpirationTime (util::GetMillisecondsSinceEpoch () + 300000);
		destination.SetLeaseSet (std::move (local));
		tunnel::TunnelPoolTestAccess::AddOutbound (*destination.GetTunnelPool ());
		assert (destination.IsReady ());
	}
	static void Restart (LeaseSetDestination & destination)
	{
		destination.StopPublishing ();
		destination.StartPublishing ();
	}
	static LeaseSetDestination::BlindedLookup At (LeaseSetDestination & destination,
		std::shared_ptr<const data::BlindedPublicKey> key, uint64_t requestedAt)
	{
		return { destination, std::move (key), destination.ReplyKeyGeneration (), requestedAt };
	}
	static void QueueWithoutTunnels (
		LeaseSetDestination & destination, std::shared_ptr<const data::BlindedPublicKey> blinded, SecureBytes && key)
	{
		const auto lookup = destination.PrepareBlindedLookup (std::move (blinded));
		assert (!destination.RequestDestinationForSend (lookup.StoreHash (), { }, &lookup, std::move (key)));
	}
	static void RetireRequest (boost::asio::io_context & service, SecureBytes && key)
	{
		LeaseSetDestination::LeaseSetRequest request (service, nullptr);
		request.authSecret.swap (key);
	}
	static void CompleteRequest (LeaseSetDestination & destination,
		std::shared_ptr<const data::BlindedPublicKey> blinded, SecureBytes && key)
	{
		LeaseSetDestination::LeaseSetRequest request (destination.GetService (), nullptr);
		request.blinded = destination.PrepareBlindedLookup (std::move (blinded));
		request.authSecret.swap (key);
		bool called = false;
		request.requestComplete.push_back ({ [&] (auto reply)
			{
				assert (!reply && !request.blinded && request.authSecret.empty ());
				called = true;
			}, { }, { } });
		request.Complete (nullptr);
		assert (called);
	}
	static void Deliver (LeaseSetDestination & destination, const std::vector<uint8_t> & payload)
	{
		destination.HandleDatabaseStoreMessage (payload.data (), payload.size (), nullptr);
	}
	static bool AddPending (LeaseSetDestination & destination, const data::IdentHash & key,
		std::shared_ptr<const data::BlindedPublicKey> blinded, uint32_t requestedAt,
		std::function<void (std::shared_ptr<data::LeaseSet>)> complete, std::stop_token cancel = { },
		std::span<const uint8_t> supplied = { })
	{
		destination.StartPublishing ();
		assert (destination.ReplyKeyGeneration ());
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
			destination.GetService (), destination.ReplyKeyGeneration ());
		request->blinded = At (destination, std::move (blinded), requestedAt);
		assert (request->blinded->StoreHash () == key);
		if (!supplied.empty ()) request->authSecret.assign (supplied.data (), supplied.size ());
		request->requestTime = util::GetMonotonicMilliseconds ();
		if (complete) request->requestComplete.push_back ({ std::move (complete), { }, { }, std::move (cancel) });
		return destination.m_LeaseSetRequests.emplace (key, request).second;
	}
	static void AddPublicPrefetch (LeaseSetDestination & destination, const data::IdentHash & peer)
	{
		auto request = std::make_shared<LeaseSetDestination::LeaseSetRequest> (
			destination.GetService (), destination.ReplyKeyGeneration ());
		request->requestTime = util::GetMonotonicMilliseconds ();
		request->background = true;
		assert (destination.m_LeaseSetRequests.emplace (peer, std::move (request)).second);
	}
	static size_t Waiters (const LeaseSetDestination & destination, const data::IdentHash & key)
	{
		return destination.m_LeaseSetRequests.at (key)->requestComplete.size ();
	}
	static void Join (LeaseSetDestination & destination, const LeaseSetDestination::BlindedLookup & lookup,
		std::function<void (std::shared_ptr<data::LeaseSet>)> complete)
	{
		destination.RequestLeaseSet (lookup.StoreHash (), destination.ReplyKeyGeneration (), std::move (complete), &lookup);
	}
	static bool HasPending (const LeaseSetDestination & destination, const data::IdentHash & key)
	{
		return destination.m_LeaseSetRequests.find (key) != destination.m_LeaseSetRequests.end ();
	}
	static auto FindBlinded (LeaseSetDestination & destination, const data::IdentHash & key,
		const data::LeaseSet * previous = nullptr, bool requireAuth = false)
	{
		return destination.FindBlindedLeaseSet (key, true, requireAuth, previous);
	}
	static auto FindAuthorized (LeaseSetDestination & destination, const LeaseSetDestination::BlindedLookup & lookup,
		std::span<const uint8_t> supplied, const data::LeaseSet * previous = nullptr)
	{
		return destination.FindBlindedLeaseSet (lookup, supplied, previous);
	}
	static void SetRemoteLeaseSetCap (LeaseSetDestination & destination, size_t cap)
	{
		std::lock_guard lock (destination.m_RemoteLeaseSetsMutex);
		destination.m_RemoteLeaseSetCapOverride = cap;
	}
};
}

namespace i2p::datagram
{
struct DatagramQueueTestAccess
{
	static void CompleteRenewal (DatagramSession & session, const std::shared_ptr<data::LeaseSet> & reply,
		const data::BlindedRenewal & receipt)
	{
		session.RequestUpdatedLeaseSet ();
		const auto wait = session.m_RequestingLS;
		assert (wait && wait->explicitRefresh);
		session.HandleLeaseSetUpdated (wait, reply, &receipt);
		assert (!session.m_RequestingLS);
	}
};
}

namespace i2p::stream
{
struct StreamPacketOwnershipTestAccess
{
	static bool HasAuthorizedRoute (Stream & stream)
	{
		const bool usable = stream.HasCurrentRemoteLeaseSet ();
		// Revocation clears delivery authority, never the constraint on
		// subsequent blinded lookups.
		assert (stream.m_RequireBlinded && stream.m_RemoteLeaseSet);
		if (!usable) assert (!stream.m_RoutingSession && !stream.m_CurrentRemoteLease);
		return usable;
	}

	static bool Reattach (Stream & stream, const std::shared_ptr<data::LeaseSet> & reply)
	{
		return stream.InstallRemoteLeaseSet (reply);
	}

	static void CompleteRenewal (Stream & stream, const std::shared_ptr<data::LeaseSet> & reply,
		const data::BlindedRenewal & receipt)
	{
		const auto previous = stream.GetRemoteLeaseSet ();
		assert (previous && previous->IsExpired () && stream.m_RequireBlinded);
		assert (!stream.InstallRemoteLeaseSet (reply));
		stream.SetStatusForTesting (eStreamStatusOpen);
		stream.m_IsSendTime = false;
		stream.m_IsRequestingLeaseSet = true;
		const auto generation = ++stream.m_LeaseSetRequestGeneration;
		stream.HandleRemoteLeaseSet (generation - 1, reply, &receipt);
		assert (stream.m_IsRequestingLeaseSet && stream.GetRemoteLeaseSet () == previous);
		stream.HandleRemoteLeaseSet (generation, reply, &receipt);
		assert (!stream.m_IsRequestingLeaseSet && stream.GetRemoteLeaseSet () == reply && stream.IsOpen ());
		stream.Terminate (false);
	}
};
}

namespace
{
using namespace i2p::data;

void AppendBe16 (std::vector<uint8_t> & buffer, uint16_t value)
{
	uint8_t encoded[2];
	htobe16buf (encoded, value);
	buffer.insert (buffer.end (), encoded, encoded + sizeof (encoded));
}

void AppendBe32 (std::vector<uint8_t> & buffer, uint32_t value)
{
	uint8_t encoded[4];
	htobe32buf (encoded, value);
	buffer.insert (buffer.end (), encoded, encoded + sizeof (encoded));
}

void AppendIdentity (std::vector<uint8_t> & buffer, const PrivateKeys & keys)
{
	auto identity = keys.GetPublic ();
	assert (identity);
	auto len = identity->GetFullLen ();
	auto offset = buffer.size ();
	buffer.resize (offset + len);
	assert (identity->ToBuffer (buffer.data () + offset, len) == len);
}

void AppendSignature (std::vector<uint8_t> & buffer, const PrivateKeys & keys)
{
	std::vector<uint8_t> signature (keys.GetSignatureLen ());
	assert (!signature.empty ());
	assert (keys.Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ()));
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
}

std::vector<uint8_t> BuildLeaseSet1 (const PrivateKeys & keys, uint64_t leaseEnd)
{
	std::vector<uint8_t> buffer;
	AppendIdentity (buffer, keys);
	buffer.resize (buffer.size () + 256 + keys.GetPublic ()->GetSigningPublicKeyLen (), 0);
	buffer.push_back (1);
	buffer.resize (buffer.size () + 32, 0x11);
	AppendBe32 (buffer, 0x01020304);
	std::array<uint8_t, 8> end { };
	htobe64buf (end.data (), leaseEnd);
	buffer.insert (buffer.end (), end.begin (), end.end ());
	AppendSignature (buffer, keys);
	// Only the database store header carries the type for LS1.
	buffer.insert (buffer.begin (), NETDB_STORE_TYPE_LEASESET);
	return buffer;
}

// The returned vector starts with the NetDb store type, which is
// covered by the inner LeaseSet2 signature but is not part of
// LeaseSet2::GetBuffer().
std::vector<uint8_t> BuildStandardLeaseSet2 (
	const PrivateKeys & keys, uint32_t published, uint16_t expires, uint32_t leaseEnd, uint16_t flags = 0)
{
	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_STANDARD_LEASESET2);
	AppendIdentity (buffer, keys);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, flags);
	AppendBe16 (buffer, 0); // empty properties
	buffer.push_back (1); // one encryption key
	AppendBe16 (buffer, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	AppendBe16 (buffer, 32);
	buffer.resize (buffer.size () + 32, 0x5A); // X25519 public key
	buffer.push_back (1); // one lease
	buffer.resize (buffer.size () + 32, 0x42); // gateway
	AppendBe32 (buffer, 0x01020304); // tunnel ID
	AppendBe32 (buffer, leaseEnd);
	AppendSignature (buffer, keys);
	return buffer;
}

// Seals an already signed inner LS2 like LocalEncryptedLeaseSet2,
// with optional blinding secret and PSK per-client auth, and an explicit
// published timestamp so replay order is deterministic.
std::vector<uint8_t> SealEncryptedLeaseSet2 (const PrivateKeys & keys, const std::vector<uint8_t> & inner,
	uint32_t published, uint16_t expires, std::string_view secret = { }, const uint8_t * psk = nullptr)
{
	assert (inner.size () > 1);
	auto identity = keys.GetPublic ();
	assert (identity);
	BlindedPublicKey blindedKey (identity, false, secret);
	assert (blindedKey.IsValid () && (!blindedKey.RequiresSecret () || blindedKey.HasSecret ()));
	char date[9];
	i2p::util::GetDateString (published, date);
	uint8_t blindedPriv[i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH],
		blindedPub[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH];
	auto publicKeyLen = blindedKey.BlindPrivateKey (keys.GetSigningPrivateKey (), date, blindedPriv, blindedPub);
	assert (publicKeyLen == i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH);
	std::unique_ptr<i2p::crypto::Signer> signer (
		PrivateKeys::CreateSigner (blindedKey.GetBlindedSigType (), blindedPriv));
	memset (blindedPriv, 0, sizeof (blindedPriv)); // never keep the blinded secret around
	assert (signer);

	std::vector<uint8_t> buffer;
	buffer.push_back (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	AppendBe16 (buffer, blindedKey.GetBlindedSigType ());
	buffer.insert (buffer.end (), blindedPub, blindedPub + publicKeyLen);
	AppendBe32 (buffer, published);
	AppendBe16 (buffer, expires);
	AppendBe16 (buffer, 0); // flags
	size_t lenInnerPlaintext = inner.size (); // store type + LeaseSet2 body
	const size_t authDataLen = psk ? (32 + 2 + 40) : 0;
	const uint8_t layer1Flags = psk ? 0x03 : 0; // PSK per-client auth
	size_t lenOuterPlaintext = lenInnerPlaintext + 32 + 1 + authDataLen;
	size_t lenOuterCiphertext = lenOuterPlaintext + 32; // outer salt
	assert (lenOuterCiphertext <= 0xFFFF);
	AppendBe16 (buffer, static_cast<uint16_t> (lenOuterCiphertext));
	size_t outerSaltPos = buffer.size ();
	buffer.resize (buffer.size () + 32);
	assert (RAND_bytes (buffer.data () + outerSaltPos, 32) == 1);
	uint8_t subcredential[36];
	blindedKey.GetSubcredential (blindedPub, publicKeyLen, subcredential);
	htobe32buf (subcredential + 32, published);
	uint8_t outerKeys[64], innerKeys[64];
	assert (i2p::crypto::HKDF (buffer.data () + outerSaltPos, subcredential, 36, "ELS2_L1K", outerKeys));
	// The layer 1 plaintext is one region: the flags byte, optional auth
	// data, the inner salt and the inner plaintext. Reserve it once and
	// index inside it.
	size_t outerPlaintextPos = buffer.size ();
	buffer.resize (buffer.size () + lenOuterPlaintext);
	buffer[outerPlaintextPos] = layer1Flags;
	uint8_t authCookie[32] { };
	if (psk)
	{
		assert (RAND_bytes (authCookie, sizeof (authCookie)) == 1);
		size_t authPos = outerPlaintextPos + 1;
		assert (RAND_bytes (buffer.data () + authPos, 32) == 1); // authSalt
		const uint8_t * authSalt = buffer.data () + authPos;
		authPos += 32;
		htobe16buf (buffer.data () + authPos, 1); // one client
		authPos += 2;
		uint8_t input[68] { };
		memcpy (input, psk, 32);
		memcpy (input + 32, subcredential, sizeof (subcredential));
		uint8_t okm[64] { };
		assert (i2p::crypto::HKDF (authSalt, input, sizeof (input), "ELS2PSKA", okm));
		memcpy (buffer.data () + authPos, okm + 44, 8); // clientID
		authPos += 8;
		uint8_t clientCookie[32] { };
		i2p::crypto::ChaCha20 (authCookie, sizeof (authCookie), okm, okm + 32, clientCookie);
		memcpy (buffer.data () + authPos, clientCookie, sizeof (clientCookie));
		authPos += 32;
		assert (authPos == outerPlaintextPos + 1 + authDataLen);
		memset (input, 0, sizeof (input));
		memset (okm, 0, sizeof (okm));
		memset (clientCookie, 0, sizeof (clientCookie));
	}
	size_t innerSaltPos = outerPlaintextPos + 1 + authDataLen;
	assert (RAND_bytes (buffer.data () + innerSaltPos, 32) == 1);
	if (psk)
	{
		uint8_t innerInput[68] { };
		memcpy (innerInput, authCookie, 32);
		memcpy (innerInput + 32, subcredential, sizeof (subcredential));
		assert (
			i2p::crypto::HKDF (buffer.data () + innerSaltPos, innerInput, sizeof (innerInput), "ELS2_L2K", innerKeys));
		memset (innerInput, 0, sizeof (innerInput));
	}
	else
		assert (i2p::crypto::HKDF (buffer.data () + innerSaltPos, subcredential, 36, "ELS2_L2K", innerKeys));
	memset (authCookie, 0, sizeof (authCookie));
	size_t innerPlaintextPos = innerSaltPos + 32;
	assert (innerPlaintextPos + lenInnerPlaintext == outerPlaintextPos + lenOuterPlaintext);
	buffer[innerPlaintextPos] = inner.front (); // inner store type
	memcpy (buffer.data () + innerPlaintextPos + 1, inner.data () + 1, inner.size () - 1);
	i2p::crypto::ChaCha20 (buffer.data () + innerPlaintextPos, lenInnerPlaintext, innerKeys, innerKeys + 32,
		buffer.data () + innerPlaintextPos);
	i2p::crypto::ChaCha20 (buffer.data () + outerPlaintextPos, lenOuterPlaintext, outerKeys, outerKeys + 32,
		buffer.data () + outerPlaintextPos);
	// The outer ciphertext starts at its salt and must end exactly where
	// the header says it does. The trailing signature is the only
	// remaining data.
	assert (buffer.size () == outerSaltPos + lenOuterCiphertext);
	// The signature covers the store type and everything before it.
	std::vector<uint8_t> signature (i2p::crypto::EDDSA25519_SIGNATURE_LENGTH);
	signer->Sign (buffer.data (), static_cast<int> (buffer.size ()), signature.data ());
	buffer.insert (buffer.end (), signature.begin (), signature.end ());
	assert (buffer.size () == outerSaltPos + lenOuterCiphertext + signature.size ());
	return buffer;
}

std::shared_ptr<LeaseSet2> ParseOuterEncrypted (const std::vector<uint8_t> & buffer)
{
	assert (!buffer.empty ());
	return std::make_shared<LeaseSet2> (
		NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, buffer.data () + 1, buffer.size () - 1, false);
}

void TestOuterTimestampSurvivesBothParses ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	// The inner layer is valid on its own: published now - 300 and a 20
	// minute expires, so its own expiration is now + 900.
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	// A floodfill stores and serves the outer layer only, but it must
	// still record the signed published timestamp that orders the cache.
	auto olderOuter = ParseOuterEncrypted (olderBuffer);
	auto newerOuter = ParseOuterEncrypted (newerBuffer);
	assert (olderOuter->IsValid ());
	assert (newerOuter->IsValid ());
	assert (olderOuter->GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	assert (olderOuter->GetPublishedTimestamp () == now - 120);
	assert (newerOuter->GetPublishedTimestamp () == now - 60);
	// An encrypted outer layer has a signed header expiration even when
	// leases are not stored or visible before decryption.
	LeaseSet2 outerWithLeases (
		NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, olderBuffer.data () + 1, olderBuffer.size () - 1, true);
	assert (outerWithLeases.IsValid () && !outerWithLeases.IsExpired ());

	// The sealer must not merely be well formed: one changed byte in the
	// signed prefix has to break the outer signature. This is the
	// negative control for the fixture above, which used to append the
	// inner salt and plaintext outside the region declared by
	// lenOuterCiphertext and so signed a longer prefix than the reader
	// verified.
	auto tampered = olderBuffer;
	tampered[tampered.size () - 65] ^= 0x01; // last ciphertext byte, before the signature
	auto rejected = ParseOuterEncrypted (tampered);
	char date[9] { };
	i2p::util::GetDateString (now - 120, date);
	BlindedPublicKey signingKey (keys.GetPublic ());
	const auto storeHash = signingKey.GetStoreHash (date);
	assert (olderOuter->IsStoreKey (storeHash));
	assert (!rejected->IsValid () && rejected->IsExpired () && !rejected->IsStoreKey (storeHash));
	assert (!olderOuter->MakeInnerSnapshot () && !rejected->MakeInnerSnapshot ());
	// All readers enforce the encrypted outer window. Valid inner bytes
	// cannot rescue an expired, old or far-future signed outer header.
	for (const auto & bad : { SealEncryptedLeaseSet2 (keys, inner, now - 120, 10),
			 SealEncryptedLeaseSet2 (keys, inner, now - 660, 900),
			 SealEncryptedLeaseSet2 (keys, inner, now, 1200) })
	{
		assert (!ParseOuterEncrypted (bad)->IsValid ());
		auto key = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
		LeaseSet2 client (bad.data () + 1, bad.size () - 1, key);
		assert (!client.IsValid () && client.GetNonExpiredLeases ().empty ());
	}

	// A client decrypts the inner layer. The inner header must not replace
	// the outer timestamp, and the signed outer expiry stays
	// authoritative.
	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 olderDecrypted (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr, nullptr);
	assert (olderDecrypted.HasEncryptedOuter () && !olderDecrypted.RequiresClientAuth ());
	assert (!olderDecrypted.IsPublishedEncrypted ());
	assert (i2p::client::NeedsBlindedRefresh (&olderDecrypted, keys.GetPublic ()->GetIdentHash ()));
	assert (i2p::client::NeedsBlindedRefresh (&olderDecrypted, storeHash));
	// Java reads the authenticated inner structure from a stream.
	// Padding inside the outer signature does not change its identity.
	auto padded = inner;
	padded.resize (padded.size () + 16, 0);
	auto paddedBuffer = SealEncryptedLeaseSet2 (keys, padded, now - 60, 900);
	// Observe the no-auth layer buffers after cleansing on success
	// and when a verified inner signature names the wrong destination.
	static size_t layerSize = 0;
	static bool innerCleared = false, outerCleared = false;
	layerSize = padded.size ();
	i2p::SecureBytes::SetWipeObserverForTest (
		[] (const uint8_t * bytes, size_t capacity) noexcept
		{
			if (capacity != layerSize && capacity != layerSize + 33) return;
			for (size_t i = 0; i < capacity; ++i) assert (bytes[i] == 0);
			if (capacity == layerSize)
				innerCleared = true;
			else
				outerCleared = true; // layer flags and inner salt
		});
	LeaseSet2 paddedDecrypted (paddedBuffer.data () + 1, paddedBuffer.size () - 1, blindedKey);
	assert (innerCleared && outerCleared);
	assert (paddedDecrypted.IsValid () && paddedDecrypted.GetBufferLen () == inner.size () - 1);
	assert (!std::memcmp (paddedDecrypted.GetBuffer (), inner.data () + 1, inner.size () - 1));

	// Two valid signatures from different destination signing keys
	// do not identify the destination named by the blinded key.
	auto other = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto unrelated = BuildStandardLeaseSet2 (other, now - 300, 1200, now + 600);
	auto unrelatedBuffer = SealEncryptedLeaseSet2 (keys, unrelated, now - 60, 900);
	assert (ParseOuterEncrypted (unrelatedBuffer)->IsValid ());
	layerSize = unrelated.size ();
	innerCleared = outerCleared = false;
	LeaseSet2 unrelatedDecrypted (unrelatedBuffer.data () + 1, unrelatedBuffer.size () - 1, blindedKey);
	i2p::SecureBytes::SetWipeObserverForTest (nullptr);
	assert (innerCleared && outerCleared);
	assert (!unrelatedDecrypted.IsValid () && unrelatedDecrypted.IsEmpty () && !unrelatedDecrypted.GetIdentity ());
	assert (!unrelatedDecrypted.GetBufferLen () && !unrelatedDecrypted.GetExpirationTime ());
	LeaseAccess access;
	assert (!access.Prepare (""));
	assert (access.Claim ("session").empty ());
	assert (!access.Consume (""));
	assert (access.Prepare ("session"));
	assert (!access.Prepare ("session"));
	assert (access.Claim ("unrelated").empty ());
	const auto permit = access.Claim ("session");
	assert (permit.size () == 32 && access.Claim ("session").empty ());
	assert (!access.Consume ("another"));
	assert (access.Consume (permit) && !access.Consume (permit));
	assert (access.Prepare ("session"));
	const auto pending = access.Claim ("session");
	access.Clear ();
	assert (!access.Consume (pending));
	for (int i = 0; i < 16; ++i) assert (access.Prepare (std::to_string (i)));
	assert (!access.Prepare ("overflow"));
	access.Clear ();
	const BlindedPublicKey authorized (keys.GetPublic (), true);
	const auto local = keys.GetPublic ()->GetIdentHash ();
	const auto dailyStore = authorized.GetStoreHash ();
	const auto header = "v1 example " + local.ToBase32 () + " " + authorized.ToB33 () + " psk ";
	const auto body = "\n" + std::string (32, 'x');
	assert (!access.Import (header + "1" + body));
	const auto record = header + std::to_string (now + 600) + body;
	auto invalid = record;
	invalid.at (std::string_view ("v1 example ").size () + 51) = 'b';
	assert (!access.Import (invalid) && access.List ().empty ());
	assert (access.Import (record));
	assert (!access.Import (record));
	assert (!access.Import (invalid));
	assert (!access.Import (record + "x"));
	assert (!access.Import (header + std::to_string (now + 600) + "\n" + std::string (32, '\0')));
	const auto original = access.List ();
	assert (original.size () == 1 && original.front ().alias == "example");
	assert (!access.Acquire (IdentHash { }, authorized, dailyStore));
	assert (!access.Acquire (local, authorized, authorized.GetStoreHash ("20000101")));
	assert (!access.Acquire (local, *blindedKey, dailyStore));
	auto active = access.Acquire (local, authorized, dailyStore);
	assert (active && active->label.flag == 3);
	assert (original.front ().ticket == active->label.ticket);
	LeaseSet2 wrongMode (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr, active->secret.data (),
		CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, active->label.flag);
	assert (!wrongMode.IsValid ());
	assert (access.Revoke (active->label.ticket));
	assert (active->secret.front () == 'x');
	assert (!access.Acquire (local, authorized, dailyStore));
	assert (access.Import (record));
	assert (!access.Revoke (active->label.ticket));
	access.Clear ();
	assert (access.List ().empty ());
	LeaseSet2 newerDecrypted (newerBuffer.data () + 1, newerBuffer.size () - 1, blindedKey, nullptr, nullptr);
	assert (olderDecrypted.IsValid ());
	assert (newerDecrypted.IsValid ());
	assert (olderDecrypted.GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (olderDecrypted.GetPublishedTimestamp () == now - 120);
	assert (newerDecrypted.GetPublishedTimestamp () == now - 60);
	// The inner expiration (now + 900) is clamped to the outer one.
	assert (olderDecrypted.GetExpirationTime () == static_cast<uint64_t> (now + 780) * 1000);
	assert (newerDecrypted.GetExpirationTime () == static_cast<uint64_t> (now + 840) * 1000);
	assert (olderDecrypted.GetNonExpiredLeases ().size () == 1);
	auto cachedRoute = *olderDecrypted.GetNonExpiredLeases ().front ();
	assert (olderDecrypted.ContainsLease (cachedRoute));
	++cachedRoute.endDate;
	assert (!olderDecrypted.ContainsLease (cachedRoute));
	--cachedRoute.endDate;
	++cachedRoute.tunnelID;
	assert (!olderDecrypted.ContainsLease (cachedRoute));
	--cachedRoute.tunnelID;
	cachedRoute.tunnelGateway.Fill (0x19);
	assert (!olderDecrypted.ContainsLease (cachedRoute));
	assert (newerOuter->IsFresherThan (*olderOuter));
	assert (!olderOuter->IsFresherThan (*newerOuter));
	assert (!newerOuter->IsFresherThan (*newerOuter));
	// The separate local entry uses its own destination and publication
	// time. Re-parsing must preserve the shorter outer expiration.
	const auto copy = olderDecrypted.MakeInnerSnapshot ();
	assert (copy && copy->IsStoreKey (local) && !copy->IsStoreKey (storeHash));
	assert (copy->GetPublishedTimestamp () == now - 300);
	assert (copy->GetExpirationTime () == olderDecrypted.GetExpirationTime ());
	assert (!copy->MakeInnerSnapshot ());
	assert (!IsLeaseSetCurrentForNetDb (*copy, olderDecrypted.GetExpirationTime () + LEASESET2_CLOCK_FUDGE));
}

void TestLocalEncryptedOuterExpirationAcrossMidnight ()
{
	// Publishing just before UTC midnight must keep the inner signed
	// lifetime instead of truncating the outer expires field at midnight.
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto innerBytes = BuildStandardLeaseSet2 (keys, now - 60, 300, now + 300);
	auto makeInner = [&] ()
	{
		return std::make_shared<LocalLeaseSet2> (NETDB_STORE_TYPE_STANDARD_LEASESET2, keys.GetPublic (),
			innerBytes.data () + 1, innerBytes.size () - 1);
	};
	bool checked = false;
	for (int attempt = 0; attempt < 2 && !checked; ++attempt)
	{
		const uint64_t publishedNow = i2p::util::GetSecondsSinceEpoch ();
		const uint64_t nextMidnight = (publishedNow / 86400 + 1) * 86400;
		const uint64_t targetExpiration = nextMidnight + 600;
		auto inner = makeInner ();
		inner->SetExpirationTime (targetExpiration * 1000ULL);
		LocalEncryptedLeaseSet2 encrypted (inner, keys, ENCRYPTED_LEASESET_AUTH_TYPE_NONE, nullptr);
		assert (encrypted.GetBuffer () != nullptr && encrypted.GetBufferLen () >= 40);
		const uint8_t * header = encrypted.GetBuffer ();
		const uint32_t published = bufbe32toh (header + 2 + 32);
		const uint16_t expires = bufbe16toh (header + 2 + 32 + 4);
		if (published / 86400 != publishedNow / 86400) continue;
		const uint64_t delta = targetExpiration > published ? targetExpiration - published : 0;
		const uint64_t expected = std::min<uint64_t> (delta, 0xFFFF);
		assert (expires == static_cast<uint16_t> (expected));
		assert (encrypted.GetExpirationTime () == (static_cast<uint64_t> (published) + expected) * 1000ULL);
		assert (encrypted.GetExpirationTime () == inner->GetExpirationTime ()
			|| expected == 0xFFFF); // only the 16-bit maximum may shorten it
		checked = true;
	}
	assert (checked);
}

void TestOlderReplyDoesNotReplaceNewer ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto now = static_cast<uint32_t> (i2p::util::GetMillisecondsSinceEpoch () / 1000);
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	auto newer = ParseOuterEncrypted (newerBuffer);
	auto older = ParseOuterEncrypted (olderBuffer);
	auto duplicate = ParseOuterEncrypted (newerBuffer);
	// Both replies are authentic, well formed and unexpired, so the
	// published order is the only thing that may decide the replacement.
	assert (older->IsValid () && !older->IsExpired ());
	assert (newer->IsValid () && !newer->IsExpired ());
	assert (duplicate->IsValid () && !duplicate->IsExpired ());
	assert (older->GetPublishedTimestamp () < newer->GetPublishedTimestamp ());

	// Mirror of the type 5 guard in
	// LeaseSetDestination::HandleDatabaseStoreMessage: the cached entry is
	// replaced only by a strictly newer outer published timestamp.
	auto cached = newer;
	auto store = [&cached] (const std::shared_ptr<LeaseSet2> & candidate)
	{
		if (cached->GetPublishedTimestamp () >= candidate->GetPublishedTimestamp ()) return;
		cached = candidate;
	};

	store (older); // a replayed but authentic older LeaseSet2
	assert (cached == newer);
	assert (cached->GetPublishedTimestamp () == now - 60);
	store (duplicate); // an equal timestamp is a duplicate, not a refresh
	assert (cached == newer);

	// The same strict-newer rule through the public comparison also used
	// by the type 1/3 branch.
	assert (older->IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));
	assert (!newer->IsNewer (olderBuffer.data () + 1, olderBuffer.size () - 1));
	assert (!newer->IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));

	// A genuinely newer reply still replaces the cached entry.
	auto newerStill = SealEncryptedLeaseSet2 (keys, inner, now - 30, 900);
	store (ParseOuterEncrypted (newerStill));
	assert (cached->GetPublishedTimestamp () == now - 30);
}

void TestClientAuthHKDFFailureReturnsSentinel ()
{
	using Access = i2p::data::LeaseSet2TestAccess;
	constexpr size_t AUTH_DATA_FAILED = static_cast<size_t> (-1);
	LeaseSet2 leaseSet (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);

	uint8_t subcredential[36];
	for (size_t i = 0; i < sizeof (subcredential); ++i) subcredential[i] = static_cast<uint8_t> (0x21 + i);
	uint8_t cookie[32];
	for (size_t i = 0; i < sizeof (cookie); ++i) cookie[i] = static_cast<uint8_t> (0x40 + i);

	i2p::crypto::X25519Keys client, ephemeral;
	assert (client.GenerateKeys () && ephemeral.GenerateKeys ());
	uint8_t clientPrivate[32];
	assert (client.GetPrivateKey (clientPrivate));

	// DH branch: a valid auth block returns its consumed length, then a
	// forced HKDF failure must return the failure sentinel rather than the
	// "no auth" zero result.
	{
		uint8_t authInput[100];
		assert (client.Agree (ephemeral.GetPublicKey (), authInput));
		memcpy (authInput + 32, client.GetPublicKey (), 32);
		memcpy (authInput + 64, subcredential, 36);
		uint8_t okm[64];
		assert (i2p::crypto::HKDF (ephemeral.GetPublicKey (), authInput, 100, "ELS2_XCA", okm));
		std::vector<uint8_t> data;
		data.push_back (0x01); // bit 0 set, scheme 0 (DH)
		data.insert (data.end (), ephemeral.GetPublicKey (), ephemeral.GetPublicKey () + 32);
		AppendBe16 (data, 1);
		data.insert (data.end (), okm + 44, okm + 52); // client ID
		uint8_t clientCookie[32];
		i2p::crypto::ChaCha20 (cookie, sizeof (cookie), okm, okm + 32, clientCookie);
		data.insert (data.end (), clientCookie, clientCookie + 32);
		uint8_t derived[32] { };
		assert (
			Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== data.size () - 1);
		assert (!memcmp (derived, cookie, sizeof (cookie)));
		memset (derived, 0, sizeof (derived));
		Access::FailNextClientAuthHKDF (true);
		assert (
			Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== AUTH_DATA_FAILED);
		const std::array<uint8_t, 32> zeroCookie { };
		assert (!memcmp (derived, zeroCookie.data (), sizeof (derived)));
		assert (
			Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), clientPrivate, subcredential, derived)
			== data.size () - 1);
	}

	// PSK branch applies the same failure contract.
	{
		uint8_t psk[32], authSalt[32];
		for (size_t i = 0; i < sizeof (psk); ++i)
		{
			psk[i] = static_cast<uint8_t> (0x60 + i);
			authSalt[i] = static_cast<uint8_t> (0x80 + i);
		}
		uint8_t authInput[68];
		memcpy (authInput, psk, sizeof (psk));
		memcpy (authInput + 32, subcredential, 36);
		uint8_t okm[64];
		assert (i2p::crypto::HKDF (authSalt, authInput, 68, "ELS2PSKA", okm));
		std::vector<uint8_t> data;
		data.push_back (0x03); // bit 0 set, scheme 2 (PSK)
		data.insert (data.end (), authSalt, authSalt + 32);
		AppendBe16 (data, 1);
		data.insert (data.end (), okm + 44, okm + 52); // client ID
		uint8_t clientCookie[32];
		i2p::crypto::ChaCha20 (cookie, sizeof (cookie), okm, okm + 32, clientCookie);
		data.insert (data.end (), clientCookie, clientCookie + 32);
		uint8_t derived[32] { };
		assert (Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== data.size () - 1);
		assert (!memcmp (derived, cookie, sizeof (cookie)));
		memset (derived, 0, sizeof (derived));
		Access::FailNextClientAuthHKDF (true);
		assert (Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== AUTH_DATA_FAILED);
		assert (Access::ExtractClientAuthData (leaseSet, data.data (), data.size (), psk, subcredential, derived)
			== data.size () - 1);
	}
}

void TestDecryptedLeaseSetKeepsOuterLayout ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	// Update requires the same store key. Keep both publications on
	// yesterday's UTC date if the fixture starts just after midnight.
	const auto wall = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const auto now = wall % 86400 < 120 ? wall - wall % 86400 : wall;
	auto inner = BuildStandardLeaseSet2 (keys, now - 300, 1200, now + 600);
	auto olderBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 120, 900);
	auto newerBuffer = SealEncryptedLeaseSet2 (keys, inner, now - 60, 900);

	auto blindedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic ());
	LeaseSet2 decrypted (olderBuffer.data () + 1, olderBuffer.size () - 1, blindedKey, nullptr, nullptr);
	assert (decrypted.IsValid ());
	// A successful decryption replaces the store type with the inner one,
	// but the object keeps receiving type-5 buffers for the blinded store
	// hash. The freshness comparison must therefore decode the candidate
	// with the encrypted outer layout, not with the inner type it reports.
	assert (decrypted.GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
	assert (decrypted.IsNewer (newerBuffer.data () + 1, newerBuffer.size () - 1));
	assert (!decrypted.IsNewer (olderBuffer.data () + 1, olderBuffer.size () - 1));

	// The same object updated with another type-5 buffer must be re-parsed
	// as an outer layer (outer-only, no blinded key available), keeping the
	// type-5 identity and the signed outer timestamp. Parsing it with the
	// standard LeaseSet2 parser reads the ciphertext as a header and leaves
	// the object invalid.
	decrypted.Update (newerBuffer.data () + 1, newerBuffer.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetExpirationTime () == static_cast<uint64_t> (now + 840) * 1000);

	// A malformed or stale encrypted candidate keeps that valid outer
	// snapshot intact.
	const std::vector<uint8_t> outerBytes (decrypted.GetBuffer (), decrypted.GetBuffer () + decrypted.GetBufferLen ());
	auto tamperedOuter = newerBuffer;
	tamperedOuter[tamperedOuter.size () - 65] ^= 0x01;
	decrypted.Update (tamperedOuter.data () + 1, tamperedOuter.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetBufferLen () == outerBytes.size ());
	assert (!memcmp (decrypted.GetBuffer (), outerBytes.data (), outerBytes.size ()));
	decrypted.Update (olderBuffer.data () + 1, olderBuffer.size () - 1, nullptr, true);
	assert (decrypted.IsValid ());
	assert (decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetBufferLen () == outerBytes.size ());
	assert (!memcmp (decrypted.GetBuffer (), outerBytes.data (), outerBytes.size ()));
	auto farFuture = SealEncryptedLeaseSet2 (keys, inner, now, 1200);
	decrypted.Update (farFuture.data () + 1, farFuture.size () - 1, nullptr, true);
	assert (decrypted.IsValid () && decrypted.GetPublishedTimestamp () == now - 60);
	assert (decrypted.GetBufferLen () == outerBytes.size ());
	assert (!memcmp (decrypted.GetBuffer (), outerBytes.data (), outerBytes.size ()));
}

std::array<uint8_t, 32> MakePsk (uint8_t seed)
{
	std::array<uint8_t, 32> psk { };
	for (size_t i = 0; i < psk.size (); ++i) psk[i] = static_cast<uint8_t> (seed + i);
	return psk;
}

IdentHash CurrentStoreHash (const PrivateKeys & keys, bool clientAuth, std::string_view secret, uint32_t published)
{
	char date[9] { };
	i2p::util::GetDateString (published, date);
	BlindedPublicKey key (keys.GetPublic (), clientAuth, secret);
	assert (key.IsValid ());
	return key.GetStoreHash (date);
}

bool AddBlindingCacheEntry (NetDb & db, const PrivateKeys & keys, std::string_view secret, uint8_t authType,
	const std::array<uint8_t, 32> * authKey, std::shared_ptr<const IdentityEx> destination = nullptr)
{
	auto identity = keys.GetPublic ();
	assert (identity && identity->IsValid ());
	const auto * signingKey = identity->GetSigningPublicKeyBuffer ();
	assert (signingKey && identity->GetSigningPublicKeyLen () == 32);
	BlindCacheUpdate update;
	update.unblindedKey.type = identity->GetSigningKeyType ();
	memcpy (update.unblindedKey.publicKey.data (), signingKey, 32);
	update.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	update.destination = destination ? std::move (destination) : identity;
	if (!secret.empty ()) update.secret.assign (secret);
	update.secretRequired = !secret.empty ();
	update.authType = authType;
	if (authKey) update.authKey.assign (authKey->data (), authKey->size ());
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	update.date = now;
	update.expiration = now + 3600;
	return db.AddBlindingInfo (update);
}

std::vector<uint8_t> MakeDatabaseStorePayload (
	const IdentHash & storeKey, uint8_t storeType, const std::vector<uint8_t> & bodyWithType)
{
	assert (bodyWithType.size () > 1 && bodyWithType.front () == storeType);
	std::vector<uint8_t> payload (i2p::DATABASE_STORE_HEADER_SIZE, 0);
	memcpy (payload.data () + i2p::DATABASE_STORE_KEY_OFFSET, storeKey.data (), IdentHash::len);
	payload[i2p::DATABASE_STORE_TYPE_OFFSET] = storeType;
	payload.insert (payload.end (), bodyWithType.begin () + 1, bodyWithType.end ());
	return payload;
}

class TestLeaseSetDestination : public i2p::client::LeaseSetDestination
{
public:
	TestLeaseSetDestination (boost::asio::io_context & service, const PrivateKeys & localKeys)
		: LeaseSetDestination (service, false)
		, m_Identity (std::make_shared<IdentityEx> (*localKeys.GetPublic ()))
	{
	}

	bool Decrypt (const uint8_t *, uint8_t *, CryptoKeyType) const override { return false; }
	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	CryptoKeyType GetPreferredCryptoType () const override { return CRYPTO_KEY_TYPE_ECIES_X25519_AEAD; }
	void HandleDataMessage (const uint8_t *, size_t, i2p::garlic::ECIESX25519AEADRatchetSession *) override { }
	void CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> &) override { }

private:
	std::shared_ptr<const IdentityEx> m_Identity;
};

void TestLookupAuthKeyRetirement ()
{
	using i2p::client::LeaseSetLookupTestAccess;
	static const uint8_t * observed = nullptr;
	const auto psk = MakePsk (0x47);
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	i2p::SecureBytes::SetWipeObserverForTest (
		[] (const uint8_t * bytes, size_t capacity) noexcept
		{
			if (bytes != observed) return;
			assert (capacity == 32);
			for (size_t i = 0; i < capacity; ++i) assert (bytes[i] == 0);
			observed = nullptr;
		});
	{
		boost::asio::io_context service;
		i2p::SecureBytes key (psk.data (), psk.size ());
		observed = key.data ();
		LeaseSetLookupTestAccess::RetireRequest (service, std::move (key));
		assert (key.empty () && !observed);

		auto destination = std::make_shared<TestLeaseSetDestination> (service, keys);
		auto blinded = std::make_shared<BlindedPublicKey> (keys.GetPublic (), true);
		key.assign (psk.data (), psk.size ());
		observed = key.data ();
		LeaseSetLookupTestAccess::CompleteRequest (*destination, blinded, std::move (key));
		assert (key.empty () && !observed);

		// Without tunnels the handler queues a failure. Destroy
		// the service without dispatching it.
		key.assign (psk.data (), psk.size ());
		observed = key.data ();
		LeaseSetLookupTestAccess::QueueWithoutTunnels (*destination, blinded, std::move (key));
		assert (key.empty () && observed);
	}
	assert (!observed);
	i2p::SecureBytes::SetWipeObserverForTest (nullptr);
}

void TestBlindedCredentialRotation ()
{
	using namespace i2p::client;
	using Access = LeaseSetLookupTestAccess;
	netdb.ClearBlindingInfos ();
	auto local = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto peer = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto identity = peer.GetPublic ()->GetIdentHash ();
	const auto first = MakePsk (0x4a), replacement = MakePsk (0x52);
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const auto target = std::make_shared<BlindedPublicKey> (peer.GetPublic (), true);
	const auto store = CurrentStoreHash (peer, true, { }, now);
	const auto inner = BuildStandardLeaseSet2 (peer, now, 600, now + 300);
	const auto outer = SealEncryptedLeaseSet2 (peer, inner, now, 600, { }, first.data ());
	const auto payload = MakeDatabaseStorePayload (store, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);
	boost::asio::io_context service;
	auto work = boost::asio::make_work_guard (service);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, local);
	Access::Prepare (*destination);
	assert (AddBlindingCacheEntry (netdb, peer, { }, BLIND_CACHE_AUTH_PSK, &first));
	const auto lookup = Access::At (*destination, target, now);
	std::shared_ptr<LeaseSet> answer;
	assert (Access::AddPending (*destination, store, target, now,
		[&] (auto reply) { answer = std::move (reply); }, { }, first));
	Access::Deliver (*destination, payload);
	assert (answer && answer == Access::FindAuthorized (*destination, lookup, first));
	assert (CanUsePeerLeaseSet (*destination, nullptr, answer.get ()));
	// A second local session uses the shared registration. Keep its
	// route snapshots alive across revocation and reimport.
	using Route = i2p::stream::StreamPacketOwnershipTestAccess;
	auto client = std::make_shared<ClientDestination> (service, local, false);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (client);
	auto stream = std::make_shared<i2p::stream::Stream> (service, streaming, answer);
	i2p::datagram::DatagramSession datagrams (client, identity);
	assert (Route::HasAuthorizedRoute (*stream));
	assert (datagrams.PinBlindedLeaseSet (answer));
	assert (!Access::FindAuthorized (*destination, lookup, first, answer.get ()));
	assert (!Access::FindAuthorized (*destination, lookup, replacement));
	const auto check = destination->BindBlindedReply (lookup, true);
	const auto alias = destination->BindDestinationReply (identity);
	assert (check (answer) && alias (answer));
	// Extending the same registration preserves the active lookup.
	assert (AddBlindingCacheEntry (netdb, peer, { }, BLIND_CACHE_AUTH_PSK, &first));
	assert (lookup.IsCurrent (*destination) && check (answer));
	unsigned refused = 0;
	auto reject = [&] (auto reply) { assert (!reply); ++refused; };
	assert (destination->RequestDestinationWithEncryptedLeaseSet (lookup, reject, first.data (), first.size ()));
	assert (Access::AddPending (*destination, store, target, now, reject, { }, first));
	// Neither a pending reply nor a posted cache hit may cross a
	// replacement that uses the same wire scheme and store hash.
	assert (AddBlindingCacheEntry (netdb, peer, { }, BLIND_CACHE_AUTH_PSK, &replacement));
	assert (!lookup.IsCurrent (*destination) && !check (answer) && !alias (answer));
	assert (!CanUsePeerLeaseSet (*destination, answer.get (), answer.get ()));
	assert (!Route::HasAuthorizedRoute (*stream) && !Route::Reattach (*stream, answer));
	assert (!datagrams.PinBlindedLeaseSet (answer) && datagrams.GetRemoteLeaseSet () == answer);
	assert (!destination->FindLeaseSet (identity) && !destination->FindLeaseSet (store));
	const auto changed = Access::At (*destination, target, now);
	assert (changed.IsCurrent (*destination) && !Access::FindAuthorized (*destination, changed, replacement));
	Access::Deliver (*destination, payload);
	service.poll ();
	assert (refused == 2 && !Access::HasPending (*destination, store));
	assert (AddBlindingCacheEntry (netdb, peer, { }, BLIND_CACHE_AUTH_DH, &replacement));
	assert (!changed.IsCurrent (*destination));
	destination->CancelDestinationRequestWithEncryptedLeaseSet (target);
	netdb.ClearBlindingInfos ();
	assert (!check (answer) && !alias (answer));
	assert (AddBlindingCacheEntry (netdb, peer, { }, BLIND_CACHE_AUTH_PSK, &first));
	const auto reimported = Access::At (*destination, target, now);
	assert (!check (answer) && !Access::FindAuthorized (*destination, reimported, first));
	assert (!Route::HasAuthorizedRoute (*stream) && !datagrams.PinBlindedLeaseSet (answer));
	// The same publication can be authorized again after verification.
	std::shared_ptr<LeaseSet> renewed;
	assert (Access::AddPending (*destination, store, target, now,
		[&] (auto reply) { renewed = std::move (reply); }, { }, first));
	service.poll ();
	assert (Access::HasPending (*destination, store)); // old cancellation cannot retire a new registration
	Access::Deliver (*destination, payload);
	assert (renewed && renewed != answer && !check (renewed));
	assert (CanUsePeerLeaseSet (*destination, answer.get (), renewed.get ()));
	assert (!CanUsePeerLeaseSet (*destination, renewed.get (), answer.get ()));
	assert (Route::Reattach (*stream, renewed) && Route::HasAuthorizedRoute (*stream));
	assert (!Route::Reattach (*stream, answer) && stream->GetRemoteLeaseSet () == renewed);
	assert (datagrams.PinBlindedLeaseSet (renewed));
	assert (datagrams.BindBlindedPeer (answer) && datagrams.GetRemoteLeaseSet () == renewed);
	assert (!datagrams.PinBlindedLeaseSet (answer));
	stream->Terminate (false);
	assert (renewed == Access::FindAuthorized (*destination, reimported, first, answer.get ()));
	assert (renewed == Access::FindAuthorized (*destination, reimported, first));
	assert (renewed == destination->FindLeaseSet (identity));
	netdb.ClearBlindingInfos ();
	// A caller supplying a raw, unregistered credential must prove
	// access to this publication even when its policy is unchanged.
	auto direct = std::make_shared<TestLeaseSetDestination> (service, local);
	assert (Access::AddPending (*direct, store, target, now,
		[&] (auto reply) { answer = std::move (reply); }, { }, first));
	Access::Deliver (*direct, payload);
	const auto unregistered = Access::At (*direct, target, now);
	assert (answer && answer == Access::FindAuthorized (*direct, unregistered, first));
	assert (!Access::FindAuthorized (*direct, unregistered, replacement));
	assert (!Access::FindAuthorized (*direct, unregistered, { }));
	assert (!direct->FindLeaseSet (identity) && !direct->FindLeaseSet (store));
	assert (!direct->BindDestinationReply (identity) (answer));
	assert (!direct->BindBlindedReply (unregistered, false) (answer));
	assert (!destination->IsLeaseSetAuthorized (*answer));
	Access::Restart (*direct);
	assert (!direct->IsLeaseSetAuthorized (*answer));
}

void TestBlindedLookupAcrossMidnight (bool publishedAfterMidnight)
{
	using namespace i2p::client;
	using Access = LeaseSetLookupTestAccess;
	i2p::data::netdb.ClearBlindingInfos ();
	auto local = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto peer = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	boost::asio::io_context service;
	auto work = boost::asio::make_work_guard (service);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, local);
	Access::Prepare (*destination);
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	// Keep the signed record in date. Choose the adjacent request
	// on either side of its UTC day without changing the real clock.
	const auto midnight = now - now % 86400 + (publishedAfterMidnight ? 0 : 86400);
	const auto selectedAt = publishedAfterMidnight ? midnight : midnight - 1;
	const auto adjacentAt = publishedAfterMidnight ? midnight - 1 : midnight;
	constexpr std::string_view secret = "synthetic-midnight";
	auto target = std::make_shared<BlindedPublicKey> (peer.GetPublic (), false, secret);
	auto restricted = std::make_shared<BlindedPublicKey> (peer.GetPublic (), true, secret);
	const auto adjacent = Access::At (*destination, target, adjacentAt);
	const auto selected = Access::At (*destination, target, selectedAt);
	const auto auth = Access::At (*destination, restricted, selectedAt);
	assert (adjacent.IsCurrent (*destination) && selected.IsCurrent (*destination));
	assert (adjacent.StoreHash () != selected.StoreHash () && selected.StoreHash () == auth.StoreHash ());
	assert (adjacent.Address ().Covers (adjacentAt) && !adjacent.Address ().Covers (now));
	assert (!selected.Address ().Covers (adjacentAt) && selected.Address ().Covers (now));
	assert (adjacent.Address ().MatchesKey (*target) && selected.Address ().MatchesKey (*target));
	assert (!adjacent.Address ().MatchesKey (BlindedPublicKey (peer.GetPublic (), false, "other")));
	assert (adjacent.StoreHash () == CurrentStoreHash (peer, false, secret, adjacentAt));
	assert (selected.StoreHash () == CurrentStoreHash (peer, false, secret, now));

	// Seed both days. The production submission must join the selected
	// request even when the executor runs on a different UTC day.
	assert (Access::AddPending (*destination, adjacent.StoreHash (), target, adjacentAt, { }));
	assert (Access::AddPending (*destination, selected.StoreHash (), target, selectedAt, { }));
	unsigned retired = 0, rejected = 0, answered = 0;
	std::shared_ptr<LeaseSet> answer;
	assert (destination->RequestDestinationWithEncryptedLeaseSet (adjacent,
		[&] (auto value) { assert (!value); ++retired; }));
	assert (destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto value) { answer = std::move (value); ++answered; }));
	std::stop_source beforeDispatch;
	assert (destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto) { ++retired; }, nullptr, 0, beforeDispatch.get_token ()));
	beforeDispatch.request_stop ();
	// The auth flag is independent of the store hash. A client with a
	// different policy must not join an otherwise matching request.
	assert (destination->RequestDestinationWithEncryptedLeaseSet (auth,
		[&] (auto value) { assert (!value); ++rejected; }));
	service.poll ();
	assert (!retired && !answered && rejected == 1);
	assert (Access::Waiters (*destination, adjacent.StoreHash ()) == 1);
	assert (Access::Waiters (*destination, selected.StoreHash ()) == 1);
	// A key without its request date cannot select either pending day.
	// A different client-auth policy must not affect either group.
	destination->CancelDestinationRequestWithEncryptedLeaseSet (target);
	destination->CancelDestinationRequestWithEncryptedLeaseSet (restricted);
	service.poll ();
	assert (!retired && !answered);
	assert (Access::HasPending (*destination, adjacent.StoreHash ()));
	assert (Access::HasPending (*destination, selected.StoreHash ()));

	auto inner = BuildStandardLeaseSet2 (peer, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (peer, inner, now, 600, secret);
	// A store can beat the next retry timer. It must not consume
	// a canceled waiter's key or mark a reply in either cache slot.
	auto canceled = std::make_shared<TestLeaseSetDestination> (service, local);
	std::stop_source last;
	assert (Access::AddPending (*canceled, selected.StoreHash (), target, selectedAt,
		[&] (auto) { ++retired; }, last.get_token ()));
	last.request_stop ();
	Access::Deliver (*canceled,
		MakeDatabaseStorePayload (selected.StoreHash (), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer));
	assert (!retired && !Access::HasPending (*canceled, selected.StoreHash ()));
	assert (!canceled->FindLeaseSet (selected.StoreHash ()) && !canceled->FindLeaseSet (peer.GetPublic ()->GetIdentHash ()));
	Access::Deliver (*destination,
		MakeDatabaseStorePayload (adjacent.StoreHash (), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer));
	assert (!retired && !answered && !destination->FindLeaseSet (adjacent.StoreHash ()));
	Access::Deliver (*destination,
		MakeDatabaseStorePayload (selected.StoreHash (), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer));
	assert (!retired && answered == 1 && answer && answer == destination->FindLeaseSet (selected.StoreHash ()));
	assert (answer == destination->FindLeaseSet (peer.GetPublic ()->GetIdentHash ()));
	assert (Access::HasPending (*destination, adjacent.StoreHash ()));
	assert (!Access::HasPending (*destination, selected.StoreHash ()));
	destination->CancelDestinationRequestWithEncryptedLeaseSet (restricted);
	destination->CancelDestinationRequestWithEncryptedLeaseSet (
		std::make_shared<BlindedPublicKey> (peer.GetPublic (), false, "other"));
	service.poll ();
	assert (!retired && Access::HasPending (*destination, adjacent.StoreHash ()));
	// Only the adjacent day remains. Recomputing today's hash would
	// leave this waiter behind. Match an equivalent key by value.
	destination->CancelDestinationRequestWithEncryptedLeaseSet (std::make_shared<BlindedPublicKey> (*target));
	service.poll ();
	assert (retired == 1 && !Access::HasPending (*destination, adjacent.StoreHash ()));
	assert (Access::AddPending (*destination, adjacent.StoreHash (), target, adjacentAt,
		[&] (auto) { ++retired; }));
	destination->CancelDestinationRequest (adjacent.StoreHash (), false);
	service.poll ();
	assert (retired == 1 && !Access::HasPending (*destination, adjacent.StoreHash ()));

	const auto check = destination->BindBlindedReply (selected, false);
	const auto & identity = peer.GetPublic ()->GetIdentHash ();
	const auto checkAlias = destination->BindDestinationReply (identity);
	assert (checkAlias (answer) && !destination->BindDestinationReply (selected.StoreHash ()) (answer));
	assert (check (answer) && !destination->BindBlindedReply (adjacent, false) (answer));
	assert (!destination->BindBlindedReply (auth, false) (answer));
	assert (!destination->BindBlindedReply (selected, true) (answer));
	// A lookup by destination hash can be mapped to this encrypted
	// record. Recheck both aliases after credential rotation.
	assert (AddBlindingCacheEntry (i2p::data::netdb, peer, secret, BLIND_CACHE_AUTH_NONE, nullptr));
	assert (checkAlias (answer) && check (answer));
	assert (AddBlindingCacheEntry (i2p::data::netdb, peer, "rotated", BLIND_CACHE_AUTH_NONE, nullptr));
	assert (!checkAlias (answer) && !check (answer));
	const auto psk = MakePsk (0x4b);
	assert (AddBlindingCacheEntry (i2p::data::netdb, peer, secret, BLIND_CACHE_AUTH_PSK, &psk));
	assert (!checkAlias (answer) && !check (answer));

	// Losing the mapping before dispatch must not join an already
	// pending public lookup, even for the same destination.
	Access::AddPublicPrefetch (*destination, identity);
	bool refused = false;
	assert (destination->RequestDestination (identity, [&] (auto value) { assert (!value); refused = true; }));
	i2p::data::netdb.ClearBlindingInfos ();
	service.poll ();
	assert (refused && !Access::Waiters (*destination, identity));
	destination->CancelDestinationRequest (identity, false);
	service.poll ();
	auto foreign = std::make_shared<TestLeaseSetDestination> (service, local);
	Access::Prepare (*foreign);
	assert (!selected.IsCurrent (*foreign));
	assert (!foreign->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto value) { assert (!value); ++rejected; }));
	assert (destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto value) { assert (value == answer); ++answered; }));
	std::stop_source afterCache;
	assert (destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto) { ++retired; }, nullptr, 0, afterCache.get_token ()));
	afterCache.request_stop ();
	service.poll ();
	assert (rejected == 2 && answered == 2 && retired == 1);

	// A posted cache hit cannot pass to a new run, even though the
	// cache still contains the identical signed snapshot.
	assert (destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto value) { assert (!value); ++rejected; }));
	Access::Restart (*destination);
	assert (!check (answer) && !checkAlias (answer) && !selected.IsCurrent (*destination));
	assert (!destination->RequestDestinationWithEncryptedLeaseSet (selected,
		[&] (auto value) { assert (!value); ++rejected; }));
	service.poll ();
	assert (rejected == 4 && answered == 2);
	const auto current = Access::At (*destination, target, selectedAt);
	assert (destination->BindBlindedReply (current, false) (answer));
	// A send waiter can share an encrypted lookup with a callback
	// that restarts the destination during delivery.
	assert (Access::AddPending (*destination, current.StoreHash (), target, selectedAt,
		[&] (auto value)
		{
			assert (value == answer);
			++answered;
			Access::Restart (*destination);
		}));
	Access::Join (*destination, current, [&] (auto value) { assert (!value); ++rejected; });
	assert (Access::Waiters (*destination, current.StoreHash ()) == 2);
	Access::Deliver (*destination,
		MakeDatabaseStorePayload (current.StoreHash (), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer));
	assert (answered == 3 && rejected == 5 && !Access::HasPending (*destination, current.StoreHash ()));
	work.reset ();
	i2p::data::netdb.ClearBlindingInfos ();
}

void TestRefreshPreservesBlindingAuthority ()
{
	using namespace i2p::client;
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto local = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const auto peer = keys.GetPublic ()->GetIdentHash ();
	const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	constexpr std::string_view secret = "synthetic-refresh";
	auto inner = BuildStandardLeaseSet2 (keys, now, 180, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, secret);
	auto blinded = std::make_shared<BlindedPublicKey> (keys.GetPublic (), false, secret);
	auto previous = std::make_shared<LeaseSet2> (outer.data () + 1, outer.size () - 1, blinded);
	assert (previous->HasEncryptedOuter () && !previous->IsPublishedEncrypted ());
	boost::asio::io_context datagramIO;
	auto client = std::make_shared<ClientDestination> (datagramIO, local, false);
	i2p::datagram::DatagramSession first (client, peer), wrongPeer (client, local.GetPublic ()->GetIdentHash ());
	assert (!first.BindBlindedPeer (nullptr));
	assert (!wrongPeer.BindBlindedPeer (previous));
	assert (first.BindBlindedPeer (previous) && first.GetRemoteLeaseSet () == previous);
	LocalEncryptedLeaseSet2 publication (keys.GetPublic (), outer.data () + 1, outer.size () - 1, secret);
	assert (publication.GetInnerLeaseSet () && publication.GetExpirationTime () == (now + 180) * 1000ULL);
	assert (publication.GetInnerLeaseSet ()->GetExpirationTime () == publication.GetExpirationTime ());
	// A second destination can have the same signing key and a
	// different encryption field. Its blinded key also opens the
	// outer layer, but it does not own this signed inner destination.
	std::vector<uint8_t> alternate;
	AppendIdentity (alternate, keys);
	alternate[0] ^= 1;
	auto other = std::make_shared<IdentityEx> (alternate.data (), alternate.size ());
	assert (other->IsValid () && other->GetIdentHash () != peer);
	assert (!memcmp (other->GetSigningPublicKeyBuffer (), keys.GetPublic ()->GetSigningPublicKeyBuffer (),
		keys.GetPublic ()->GetSigningPublicKeyLen ()));
	LocalEncryptedLeaseSet2 foreign (other, outer.data () + 1, outer.size () - 1, secret);
	assert (!foreign.GetInnerLeaseSet ());
	// A rejected I2CP frame can still include private material beyond
	// the signature. The parser must discard its entire scratch copy.
	auto rejected = outer;
	rejected.resize (rejected.size () + 37, 0x7d);
	assert (rejected.size () > 37);
	rejected.at (rejected.size () - 38) ^= 1;
	LeaseSet2 invalid (rejected.front (), rejected.data () + 1, rejected.size () - 1);
	assert (!invalid.IsValid () && invalid.GetBuffer () && invalid.GetBufferLen ());
	assert (std::all_of (invalid.GetBuffer (), invalid.GetBuffer () + invalid.GetBufferLen (),
		[] (uint8_t value) { return !value; }));
	previous->ExpireLease ();
	assert (previous->IsExpired () && NeedsBlindedRefresh (previous.get (), peer));
	// A one-shot send must reject stale data. A configured UDP tunnel
	// can use it to authenticate the next lookup after eviction.
	i2p::datagram::DatagramSession replacement (client, peer);
	assert (!replacement.PinBlindedLeaseSet (previous) && !replacement.GetRemoteLeaseSet ());
	assert (replacement.BindBlindedPeer (previous));
	assert (replacement.GetRemoteLeaseSet () == previous && replacement.GetRemoteLeaseSet ()->IsExpired ());
	auto publicRecord = std::make_shared<LeaseSet2> (inner.front (), inner.data () + 1, inner.size () - 1);
	assert (publicRecord->IsValid () && !NeedsBlindedRefresh (publicRecord.get (), peer));
	// Expiring routes cannot relax the signed publication policy. A
	// flagged inner record is a reason to refresh through a blinded
	// address, but cannot substitute for a verified encrypted outer.
	auto flaggedInner = BuildStandardLeaseSet2 (keys, now, 180, now + 300, LEASESET2_FLAG_PUBLISHED_ENCRYPTED);
	LeaseSet2 flagged (flaggedInner.front (), flaggedInner.data () + 1, flaggedInner.size () - 1);
	assert (flagged.IsValid () && flagged.IsPublishedEncrypted ());
	assert (!PreservesBlindedPolicy (&flagged, publicRecord.get ()));
	assert (PreservesBlindedPolicy (&flagged, previous.get ()));
	assert (!PreservesBlindedPolicy (previous.get (), &flagged));
	assert (!PreservesBlindedPolicy (previous.get (), publicRecord.get ()));
	auto unsecretedOuter = SealEncryptedLeaseSet2 (keys, inner, now, 600);
	auto unsecretedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic (), false);
	LeaseSet2 unsecreted (unsecretedOuter.data () + 1, unsecretedOuter.size () - 1, unsecretedKey);
	assert (unsecreted.HasEncryptedOuter () && !unsecreted.RequiresBlindingSecret ());
	assert (previous->RequiresBlindingSecret () && !PreservesBlindedPolicy (previous.get (), &unsecreted));
	const auto psk = MakePsk (0x39);
	auto protectedOuter = SealEncryptedLeaseSet2 (keys, inner, now, 600, secret, psk.data ());
	auto protectedKey = std::make_shared<BlindedPublicKey> (keys.GetPublic (), true, secret);
	LeaseSet2 authenticated (protectedOuter.data () + 1, protectedOuter.size () - 1, protectedKey, nullptr, psk.data ());
	assert (authenticated.RequiresBlindingSecret () && authenticated.RequiresClientAuth ());
	assert (PreservesBlindedPolicy (previous.get (), &authenticated));
	assert (!PreservesBlindedPolicy (&authenticated, previous.get ()));
	LeaseSet2 suspended (outer.data () + 1, outer.size () - 1, blinded);
	const auto yesterday = now - 86400u;
	const auto prior = yesterday - 86400u;
	const BlindedRenewal rollover (*blinded, yesterday, now);
	LeaseSet2TestAccess::Suspend (suspended, yesterday, rollover.Previous ());
	assert (PreservesBlindedPolicy (&suspended, &authenticated));
	const BlindedRenewal renewal (*blinded, prior, now);
	LeaseSet2TestAccess::Suspend (suspended, prior, renewal.Previous ());
	assert (!PreservesBlindedPolicy (&suspended, &authenticated));
	assert (!PreservesBlindedPolicy (&suspended, &authenticated, &rollover));
	assert (PreservesBlindedPolicy (&suspended, &authenticated, &renewal));
	assert (!PreservesBlindedPolicy (&suspended, &unsecreted, &renewal));
	BlindedPublicKey alternateKey (keys.GetPublic (), false, "synthetic-other");
	const BlindedRenewal otherRenewal (alternateKey, prior, now);
	assert (!PreservesBlindedPolicy (&suspended, &authenticated, &otherRenewal));
	// A repeated store key cannot stand in for a different signed
	// day. Yesterday's key proves only one adjacent rollover.
	LeaseSet2TestAccess::Suspend (suspended, now, otherRenewal.Current ());
	assert (!PreservesBlindedPolicy (&suspended, &authenticated, &renewal));
	LeaseSet2TestAccess::Suspend (suspended, yesterday, renewal.Current ());
	assert (!PreservesBlindedPolicy (&suspended, &authenticated));
	LeaseSet2TestAccess::Suspend (suspended, prior, rollover.Previous ());
	assert (!PreservesBlindedPolicy (&suspended, &authenticated));
	// A valid, older signed reply can outlive a short publication.
	// Neither that reply nor an equal-time duplicate can replace it.
	auto replayBytes = SealEncryptedLeaseSet2 (keys, inner, now - 1, 600, secret);
	auto replay = std::make_shared<LeaseSet2> (replayBytes.data () + 1, replayBytes.size () - 1, blinded);
	assert (!replay->IsExpired () && !CanReplacePeerLeaseSet (previous.get (), replay.get ()));
	assert (!CanReplacePeerLeaseSet (previous.get (), &authenticated));
	assert (!replacement.PinBlindedLeaseSet (replay));
	replacement.SetRemoteLeaseSet (publicRecord);
	assert (replacement.GetRemoteLeaseSet () == previous);

	const auto retained = std::make_shared<LeaseSet2> (outer.data () + 1, outer.size () - 1, blinded);
	LeaseSet2TestAccess::Suspend (*retained, prior, renewal.Previous ());
	auto fresh = std::make_shared<LeaseSet2> (outer.data () + 1, outer.size () - 1, blinded);
	auto streaming = std::make_shared<i2p::stream::StreamingDestination> (client);
	auto stream = std::make_shared<i2p::stream::Stream> (datagramIO, streaming, retained);
	i2p::stream::StreamPacketOwnershipTestAccess::CompleteRenewal (*stream, fresh, renewal);
	auto session = std::make_shared<i2p::datagram::DatagramSession> (client, peer);
	assert (session->BindBlindedPeer (retained));
	i2p::datagram::DatagramQueueTestAccess::CompleteRenewal (*session, fresh, otherRenewal);
	assert (session->GetRemoteLeaseSet () == retained);
	i2p::datagram::DatagramQueueTestAccess::CompleteRenewal (*session, fresh, renewal);
	assert (session->GetRemoteLeaseSet () == fresh);
	i2p::datagram::DatagramSession oneShot (client, peer);
	assert (oneShot.BindBlindedPeer (retained));

	boost::asio::io_context service;
	auto destination = std::make_shared<TestLeaseSetDestination> (service, local);
	service.stop ();
	// A stopped destination refuses an actual request synchronously.
	// A missing or mismatched secret must fail before making that call.
	unsigned callbacks = 0;
	auto complete = [&] (std::shared_ptr<LeaseSet> reply)
	{
		assert (!reply);
		++callbacks;
	};
	i2p::data::netdb.ClearBlindingInfos ();
	assert (!session->BindBlindedPeer (retained) && !oneShot.PinBlindedLeaseSet (fresh));
	assert (!RefreshPeerLeaseSet (*destination, peer, previous, complete) && !callbacks);
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, "different", BLIND_CACHE_AUTH_NONE, nullptr));
	assert (!session->BindBlindedPeer (retained) && !oneShot.PinBlindedLeaseSet (fresh));
	assert (!RefreshPeerLeaseSet (*destination, peer, previous, complete) && !callbacks);
	i2p::data::netdb.ClearBlindingInfos ();
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));
	assert (session->BindBlindedPeer (retained) && session->GetRemoteLeaseSet () == fresh);
	assert (oneShot.PinBlindedLeaseSet (fresh) && oneShot.GetRemoteLeaseSet () == fresh);
	assert (!RefreshPeerLeaseSet (*destination, local.GetPublic ()->GetIdentHash (), previous, complete) && !callbacks);
	assert (!RefreshPeerLeaseSet (*destination, peer, previous, complete) && callbacks == 1);
	i2p::data::netdb.ClearBlindingInfos ();

	// A pending request can decrypt without consulting the configured
	// full destination. Check that binding before replacing either
	// alias or notifying the waiter, including with a shared signer.
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr, other));
	const auto payload = MakeDatabaseStorePayload (renewal.Current (), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);
	std::shared_ptr<LeaseSet> answer;
	auto pending = std::make_shared<TestLeaseSetDestination> (datagramIO, local);
	assert (LeaseSetLookupTestAccess::AddPending (*pending, renewal.Current (), blinded, now,
		[&answer] (auto reply) { answer = std::move (reply); }));
	LeaseSetLookupTestAccess::Deliver (*pending, payload);
	assert (!answer && LeaseSetLookupTestAccess::HasPending (*pending, renewal.Current ()));
	assert (!pending->FindLeaseSet (peer) && !pending->FindLeaseSet (renewal.Current ()));
	i2p::data::netdb.ClearBlindingInfos ();
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));
	LeaseSetLookupTestAccess::Deliver (*pending, payload);
	assert (!answer && !LeaseSetLookupTestAccess::HasPending (*pending, renewal.Current ()));
	assert (LeaseSetLookupTestAccess::AddPending (*pending, renewal.Current (), blinded, now,
		[&answer] (auto reply) { answer = std::move (reply); }));
	LeaseSetLookupTestAccess::Deliver (*pending, payload);
	assert (answer && answer == pending->FindLeaseSet (peer) && answer == pending->FindLeaseSet (renewal.Current ()));
	// First contact can reuse this entry. A probe for the same
	// publication must continue to the network lookup instead.
	assert (LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current ()) == answer);
	assert (LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current (), retained.get ()) == answer);
	assert (!LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current (), answer.get ()));
	assert (!LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current (), previous.get ()));
	assert (!LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current (), nullptr, true));
	assert (!LeaseSetLookupTestAccess::FindBlinded (*pending, peer));
	i2p::data::netdb.ClearBlindingInfos ();
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr, other));
	assert (!LeaseSetLookupTestAccess::FindBlinded (*pending, renewal.Current ()));
	i2p::data::netdb.ClearBlindingInfos ();
}

void TestNetDbEncryptedLeaseSetCacheIntegration ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	const std::string secret = "netdb-cache-secret";
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 180, secret);
	const IdentHash outerHash = CurrentStoreHash (keys, false, secret, now);
	const IdentHash innerHash = identity->GetIdentHash ();

	// Cached BlindingInfo makes both keys locally available. Only the
	// published outer may be used for network replies.
	{
		NetDb db;
		assert (AddBlindingCacheEntry (db, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));
		assert (db.FindBlindingInfoByDestinationHash (innerHash).has_value ());
		assert (db.AddLeaseSet2 (
			outerHash, outer.data () + 1, static_cast<int> (outer.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		auto storedOuter = db.FindLeaseSet (outerHash);
		assert (storedOuter && storedOuter->IsValid ());
		assert (storedOuter->GetStoreType () == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2);
		auto outerReceipt = db.GetLeaseSetReceipt (outerHash);
		assert (outerReceipt && outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
		auto storedInner = std::dynamic_pointer_cast<LeaseSet2> (db.FindLeaseSet (innerHash));
		assert (storedInner && storedInner->IsValid ());
		assert (storedInner->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
		assert (storedInner->GetIdentity () && storedInner->GetIdentity ()->GetIdentHash () == innerHash);
		assert (storedInner->IsStoreKey (innerHash));
		assert (storedInner->GetPublishedTimestamp () == now);
		assert (storedInner->GetExpirationTime () == storedOuter->GetExpirationTime ());
		assert (storedInner->GetExpirationTime () == static_cast<uint64_t> (now + 180) * 1000);
		// The decrypted inner entry is a local derivative with default
		// all-false receipt metadata.
		auto innerReceipt = db.GetLeaseSetReceipt (innerHash);
		assert (innerReceipt && !innerReceipt->receivedAsPublished && !innerReceipt->receivedAsReply);
		assert (NetDbLifecycleTestAccess::Answer (db, outerHash) == storedOuter);
		assert (!NetDbLifecycleTestAccess::Answer (db, innerHash));
		auto attached = db.FindBlindingInfoByDestinationHash (innerHash);
		assert (attached && attached->destination && attached->destination->GetIdentHash () == innerHash);
		assert (db.FindBlindingInfoByBlindedStoreHash (outerHash).has_value ());

		// The same signer under a different full destination does not
		// satisfy a destination-bearing cache entry.
		std::vector<uint8_t> altered (identity->GetFullLen ());
		assert (identity->ToBuffer (altered.data (), altered.size ()) == altered.size ());
		altered[0] ^= 1;
		attached->destination = std::make_shared<IdentityEx> (altered.data (), altered.size ());
		assert (attached->destination->IsValid () && attached->destination->GetIdentHash () != innerHash);
		std::shared_ptr<const BlindedPublicKey> sameSigner;
		i2p::SecureBytes authSecret;
		assert (BuildBlindingKeyFromCache (*attached, sameSigner, authSecret));
		std::shared_ptr<LeaseSet2> decrypted, derived;
		assert (!DecryptLeaseSet2FromCache (outer.data () + 1, outer.size () - 1, *attached, decrypted, derived));
		assert (!decrypted && !derived);

		// An older authenticated outer replay cannot roll back either key.
		auto olderOuter = SealEncryptedLeaseSet2 (keys, inner, now - 60, 600, secret);
		assert (!db.AddLeaseSet2 (outerHash, olderOuter.data () + 1, static_cast<int> (olderOuter.size () - 1),
			NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (outerHash) == storedOuter);
		assert (db.FindLeaseSet (innerHash) == storedInner);

		// A stale or different same-time publication cannot transfer
		// permission to serve the locally decrypted bytes.
		for (auto published : { now - 60, now })
		{
			auto different = BuildStandardLeaseSet2 (keys, published, 600, now + 240);
			assert (!db.AddLeaseSet2 (innerHash, different.data () + 1, static_cast<int> (different.size () - 1),
				NETDB_STORE_TYPE_STANDARD_LEASESET2));
			assert (db.FindLeaseSet (innerHash) == storedInner);
			assert (db.GetLeaseSetReceipt (innerHash) == innerReceipt);
			assert (!NetDbLifecycleTestAccess::Answer (db, innerHash));
		}
		// An independent publication of that exact signed object does.
		assert (!db.AddLeaseSet2 (innerHash, inner.data () + 1, static_cast<int> (inner.size () - 1),
			NETDB_STORE_TYPE_STANDARD_LEASESET2));
		assert (NetDbLifecycleTestAccess::Answer (db, innerHash) == storedInner);
	}

	// At capacity the optional inner must not evict the accepted outer.
	{
		NetDb db;
		NetDbLifecycleTestAccess::SetLeaseSetCap (db, 1);
		assert (AddBlindingCacheEntry (db, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));
		assert (db.AddLeaseSet2 (
			outerHash, outer.data () + 1, static_cast<int> (outer.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (NetDbLifecycleTestAccess::Answer (db, outerHash));
		assert (!db.FindLeaseSet (innerHash));
		assert (db.GetLeaseSetCacheStatus ().evictions == 0);
	}

	// PSK per-client auth cached material decrypts and installs the inner.
	{
		auto pskKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto pskIdentity = pskKeys.GetPublic ();
		const auto psk = MakePsk (0x52);
		auto pskInner = BuildStandardLeaseSet2 (pskKeys, now, 600, now + 300);
		auto pskOuter = SealEncryptedLeaseSet2 (pskKeys, pskInner, now, 600, { }, psk.data ());
		const IdentHash pskStoreHash = CurrentStoreHash (pskKeys, true, { }, now);
		NetDb db;
		assert (AddBlindingCacheEntry (db, pskKeys, { }, BLIND_CACHE_AUTH_PSK, &psk));
		assert (db.AddLeaseSet2 (pskStoreHash, pskOuter.data () + 1, static_cast<int> (pskOuter.size () - 1),
			NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		auto storedOuter = db.FindLeaseSet (pskStoreHash);
		assert (storedOuter && storedOuter->IsValid ());
		auto storedInner = db.FindLeaseSet (pskIdentity->GetIdentHash ());
		assert (storedInner && storedInner->IsValid ()
			&& storedInner->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
		assert (storedInner->GetIdentity () == pskIdentity
			|| storedInner->GetIdentity ()->GetIdentHash () == pskIdentity->GetIdentHash ());
	}

	// Negative controls: no cache, wrong PSK key or auth scheme mismatch
	// preserve outer-only storage and never install an inner destination.
	{
		auto innerNoCache = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
		auto outerNoCache = SealEncryptedLeaseSet2 (keys, innerNoCache, now, 600);
		const IdentHash noCacheStoreHash = CurrentStoreHash (keys, false, { }, now);
		NetDb db;
		assert (db.AddLeaseSet2 (noCacheStoreHash, outerNoCache.data () + 1,
			static_cast<int> (outerNoCache.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (noCacheStoreHash));
		assert (!db.FindLeaseSet (identity->GetIdentHash ()));
	}
	{
		auto wrongKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		const auto goodPsk = MakePsk (0x71);
		const auto badPsk = MakePsk (0x81);
		auto innerPsk = BuildStandardLeaseSet2 (wrongKeys, now, 600, now + 300);
		auto outerPsk = SealEncryptedLeaseSet2 (wrongKeys, innerPsk, now, 600, { }, goodPsk.data ());
		const IdentHash storeHash = CurrentStoreHash (wrongKeys, true, { }, now);
		NetDb db;
		assert (AddBlindingCacheEntry (db, wrongKeys, { }, BLIND_CACHE_AUTH_PSK, &badPsk));
		assert (db.AddLeaseSet2 (storeHash, outerPsk.data () + 1, static_cast<int> (outerPsk.size () - 1),
			NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (db.FindLeaseSet (storeHash));
		assert (!db.FindLeaseSet (wrongKeys.GetPublic ()->GetIdentHash ()));

		// Expected auth type (PSK) does not match a no-auth outer record.
		auto innerNone = BuildStandardLeaseSet2 (wrongKeys, now, 600, now + 300);
		auto outerNone = SealEncryptedLeaseSet2 (wrongKeys, innerNone, now, 600);
		NetDb mismatchDb;
		assert (AddBlindingCacheEntry (mismatchDb, wrongKeys, { }, BLIND_CACHE_AUTH_PSK, &goodPsk));
		const IdentHash noneStoreHash = CurrentStoreHash (wrongKeys, true, { }, now);
		assert (mismatchDb.AddLeaseSet2 (noneStoreHash, outerNone.data () + 1, static_cast<int> (outerNone.size () - 1),
			NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
		assert (mismatchDb.FindLeaseSet (noneStoreHash));
		assert (!mismatchDb.FindLeaseSet (wrongKeys.GetPublic ()->GetIdentHash ()));
	}

	// A published/blinded standard LeaseSet (FLAG_BLINDED) creates the
	// default cache mapping for its destination identity.
	{
		auto flagKeys = PrivateKeys::CreateRandomKeys (
			SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		auto flagIdentity = flagKeys.GetPublic ();
		auto flagged = BuildStandardLeaseSet2 (flagKeys, now, 600, now + 300, LEASESET2_FLAG_PUBLISHED_ENCRYPTED);
		const IdentHash flagHash = flagIdentity->GetIdentHash ();
		NetDb db;
		assert (db.AddLeaseSet2 (flagHash, flagged.data () + 1, static_cast<int> (flagged.size () - 1),
			NETDB_STORE_TYPE_STANDARD_LEASESET2));
		assert (db.FindLeaseSet (flagHash));
		auto byDestination = db.FindBlindingInfoByDestinationHash (flagHash);
		assert (byDestination && byDestination->destination && byDestination->destination->GetIdentHash () == flagHash);
		assert (byDestination->secret.empty ());
		assert (byDestination->authType == BLIND_CACHE_AUTH_NONE);
		const auto * signingKey = flagIdentity->GetSigningPublicKeyBuffer ();
		auto bySigningKey = db.FindBlindingInfoBySigningKey (flagIdentity->GetSigningKeyType (),
			std::span<const uint8_t> (signingKey, flagIdentity->GetSigningPublicKeyLen ()));
		assert (bySigningKey && !bySigningKey->blindedStoreHash.IsZero ());
		assert (db.FindBlindingInfoByBlindedStoreHash (bySigningKey->blindedStoreHash));
	}
}

void TestEmptySecretMarkerCannotDecryptUnsecreted ()
{
	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600);
	const IdentHash unsecretedHash = CurrentStoreHash (keys, false, { }, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	const auto * signingKey = identity->GetSigningPublicKeyBuffer ();
	assert (signingKey && identity->GetSigningPublicKeyLen () == 32);
	BlindCacheUpdate marker;
	marker.unblindedKey.type = identity->GetSigningKeyType ();
	memcpy (marker.unblindedKey.publicKey.data (), signingKey, 32);
	marker.blindedSigType = SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
	marker.destination = identity;
	marker.secretRequired = true;
	marker.date = now;
	marker.expiration = now + 3600;
	NetDb db;
	assert (db.AddBlindingInfo (marker));
	auto entry = db.FindBlindingInfoBySigningKey (marker.unblindedKey.type, std::span<const uint8_t> (signingKey, 32));
	assert (entry.has_value ());
	assert (entry->secretRequired && entry->secret.empty ());
	assert (entry->blindedStoreHash.IsZero ());
	assert (!db.FindBlindingInfoByBlindedStoreHash (IdentHash { }));
	assert (db.FindBlindingInfoByDestinationHash (innerHash).has_value ());

	// Marker with no usable bytes never derives the unsecreted key or
	// decrypts with it.
	std::shared_ptr<const BlindedPublicKey> blinded;
	i2p::SecureBytes authSecret;
	assert (!BuildBlindingKeyFromCache (*entry, blinded, authSecret));
	assert (!blinded && authSecret.empty ());
	std::shared_ptr<LeaseSet2> decrypted;
	std::shared_ptr<LeaseSet2> decryptedInner;
	assert (!DecryptLeaseSet2FromCache (outer.data () + 1, outer.size () - 1, *entry, decrypted, decryptedInner));
	assert (!decrypted && !decryptedInner);

	// The unsecreted outer record is stored outer-only and never
	// installs the inner destination.
	assert (db.AddLeaseSet2 (
		unsecretedHash, outer.data () + 1, static_cast<int> (outer.size () - 1), NETDB_STORE_TYPE_ENCRYPTED_LEASESET2));
	assert (db.FindLeaseSet (unsecretedHash));
	assert (!db.FindLeaseSet (innerHash));
	assert (!db.FindBlindingInfoByBlindedStoreHash (unsecretedHash));
}

void TestDestinationEncryptedCacheFallback ()
{
	using namespace i2p::client;
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	i2p::data::netdb.ClearBlindingInfos ();
	boost::asio::io_context service;
	auto localKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, localKeys);

	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const auto psk = MakePsk (0x44);
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, { }, psk.data ());
	const IdentHash storeHash = CurrentStoreHash (keys, true, { }, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	auto payload = MakeDatabaseStorePayload (storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);

	// No pending request and no cached material: nothing is installed.
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	assert (!destination->FindLeaseSet (storeHash));
	assert (!destination->FindLeaseSet (innerHash));

	// Cached BlindingInfo decrypts an unsolicited encrypted LeaseSet2 and
	// installs the inner LeaseSet under both the outer store key and the
	// destination hash.
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, { }, BLIND_CACHE_AUTH_PSK, &psk));
	// A mixed LS1/LS2 pair is ordered by its earliest lease. The
	// encrypted store key remains usable regardless of which record
	// wins the distinct destination-hash slot.
	for (const uint32_t lifetime : { 400u, 300u, 200u })
	{
		auto mixed = std::make_shared<TestLeaseSetDestination> (service, localKeys);
		auto legacy = BuildLeaseSet1 (keys, (static_cast<uint64_t> (now) + lifetime) * 1000);
		LeaseSetLookupTestAccess::Deliver (
			*mixed, MakeDatabaseStorePayload (innerHash, NETDB_STORE_TYPE_LEASESET, legacy));
		const auto previous = mixed->FindLeaseSet (innerHash);
		assert (previous && previous->GetStoreType () == NETDB_STORE_TYPE_LEASESET);
		assert (!mixed->FindLeaseSet (innerHash, true));
		LeaseSetLookupTestAccess::Deliver (*mixed, payload);
		const auto encrypted = mixed->FindLeaseSet (storeHash);
		assert (encrypted && encrypted->GetStoreType () == NETDB_STORE_TYPE_STANDARD_LEASESET2);
		assert (mixed->FindLeaseSet (innerHash) == (lifetime < 300 ? encrypted : previous));
		assert (mixed->FindLeaseSet (storeHash, true) == encrypted);
		assert (mixed->FindLeaseSet (innerHash, true) == (lifetime < 300 ? encrypted : nullptr));
	}
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	auto cachedOuter = destination->FindLeaseSet (storeHash);
	auto cachedInner = destination->FindLeaseSet (innerHash);
	assert (cachedOuter && cachedOuter->IsValid ());
	const auto * protectedRecord = dynamic_cast<const LeaseSet2 *> (cachedOuter.get ());
	assert (protectedRecord && protectedRecord->HasEncryptedOuter () && protectedRecord->RequiresClientAuth ());
	assert (cachedInner && cachedInner->IsValid ());
	assert (cachedInner->GetIdentity () && cachedInner->GetIdentity ()->GetIdentHash () == innerHash);
	assert (cachedOuter->GetPublishedTimestamp () == now);
	assert (cachedOuter == cachedInner);
	// A later public advertisement must not weaken an authenticated
	// alias. The outer store and the original identity keep one record.
	auto publicUpdate = BuildStandardLeaseSet2 (keys, now + 1, 600, now + 320);
	LeaseSetLookupTestAccess::Deliver (*destination,
		MakeDatabaseStorePayload (innerHash, NETDB_STORE_TYPE_STANDARD_LEASESET2, publicUpdate));
	assert (destination->FindLeaseSet (innerHash, true, false) == cachedInner);
	assert (destination->FindLeaseSet (storeHash, true, false) == cachedOuter);
	auto outerReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	assert (outerReceipt && !outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
	auto innerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (innerReceipt && *innerReceipt == *outerReceipt);
	assert (i2p::data::netdb.FindBlindingInfoByDestinationHash (innerHash).has_value ());

	// An authentic older encrypted reply is replayed without rollback.
	auto olderOuter = SealEncryptedLeaseSet2 (keys, inner, now - 60, 600, { }, psk.data ());
	auto olderPayload = MakeDatabaseStorePayload (storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, olderOuter);
	LeaseSetLookupTestAccess::Deliver (*destination, olderPayload);
	assert (destination->FindLeaseSet (storeHash) == cachedOuter);
	assert (destination->FindLeaseSet (innerHash) == cachedInner);
	assert (destination->FindLeaseSet (storeHash)->GetPublishedTimestamp () == now);
	auto replayReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	assert (replayReceipt && *replayReceipt == *outerReceipt);
	auto replayInnerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (replayInnerReceipt && *replayInnerReceipt == *outerReceipt);

	// A pending encrypted lookup without request auth material falls back
	// to the router-wide cache and still completes its waiter.
	i2p::data::netdb.ClearBlindingInfos ();
	auto pendingKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto pendingIdentity = pendingKeys.GetPublic ();
	const auto pendingPsk = MakePsk (0x59);
	auto pendingInnerBytes = BuildStandardLeaseSet2 (pendingKeys, now, 600, now + 300);
	auto pendingOuterBytes = SealEncryptedLeaseSet2 (pendingKeys, pendingInnerBytes, now, 600, { }, pendingPsk.data ());
	const IdentHash pendingStoreHash = CurrentStoreHash (pendingKeys, true, { }, now);
	const IdentHash pendingInnerHash = pendingIdentity->GetIdentHash ();
	auto pendingPayload
		= MakeDatabaseStorePayload (pendingStoreHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, pendingOuterBytes);
	assert (AddBlindingCacheEntry (i2p::data::netdb, pendingKeys, { }, BLIND_CACHE_AUTH_PSK, &pendingPsk));
	bool completed = false;
	std::shared_ptr<LeaseSet> completedLeaseSet;
	assert (LeaseSetLookupTestAccess::AddPending (*destination, pendingStoreHash,
		std::make_shared<BlindedPublicKey> (pendingIdentity, true), now,
		[&] (std::shared_ptr<LeaseSet> ls)
		{
			completed = true;
			completedLeaseSet = std::move (ls);
		}));
	// The B33 client-auth flag is independent of the daily store hash.
	// A signed outer without the requested authorization cannot settle it.
	const auto unrestricted = SealEncryptedLeaseSet2 (pendingKeys, pendingInnerBytes, now, 600);
	LeaseSetLookupTestAccess::Deliver (*destination,
		MakeDatabaseStorePayload (pendingStoreHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, unrestricted));
	assert (!completed && LeaseSetLookupTestAccess::HasPending (*destination, pendingStoreHash));
	assert (!destination->FindLeaseSet (pendingStoreHash, true, false));
	LeaseSetLookupTestAccess::Deliver (*destination, pendingPayload);
	assert (!LeaseSetLookupTestAccess::HasPending (*destination, pendingStoreHash));
	assert (completed && completedLeaseSet && completedLeaseSet->IsValid ());
	assert (
		completedLeaseSet->GetIdentity () && completedLeaseSet->GetIdentity ()->GetIdentHash () == pendingInnerHash);
	auto pendingOuter = destination->FindLeaseSet (pendingStoreHash);
	auto pendingInner = destination->FindLeaseSet (pendingInnerHash);
	assert (pendingOuter && pendingInner && pendingOuter == pendingInner);
	auto pendingOuterReceipt = destination->GetRemoteLeaseSetReceipt (pendingStoreHash);
	assert (pendingOuterReceipt && !pendingOuterReceipt->receivedAsPublished && pendingOuterReceipt->receivedAsReply);
	auto pendingInnerReceipt = destination->GetRemoteLeaseSetReceipt (pendingInnerHash);
	assert (pendingInnerReceipt && *pendingInnerReceipt == *pendingOuterReceipt);

	i2p::data::netdb.ClearBlindingInfos ();
}

void TestDestinationEncryptedAliasCacheCap ()
{
	using namespace i2p::client;
	i2p::data::netdb.ClearBlindingInfos ();
	const uint32_t now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
	boost::asio::io_context service;
	auto localKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto destination = std::make_shared<TestLeaseSetDestination> (service, localKeys);
	LeaseSetLookupTestAccess::SetRemoteLeaseSetCap (*destination, 2);

	auto keys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	auto identity = keys.GetPublic ();
	const std::string secret = "cap-secret";
	auto inner = BuildStandardLeaseSet2 (keys, now, 600, now + 300);
	auto outer = SealEncryptedLeaseSet2 (keys, inner, now, 600, secret);
	const IdentHash storeHash = CurrentStoreHash (keys, false, secret, now);
	const IdentHash innerHash = identity->GetIdentHash ();
	auto payload = MakeDatabaseStorePayload (storeHash, NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, outer);
	assert (AddBlindingCacheEntry (i2p::data::netdb, keys, secret, BLIND_CACHE_AUTH_NONE, nullptr));

	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	auto outerCached = destination->FindLeaseSet (storeHash);
	auto innerCached = destination->FindLeaseSet (innerHash);
	assert (outerCached && innerCached && outerCached == innerCached);
	assert (destination->GetNumRemoteLeaseSets () == 2);
	auto outerReceipt = destination->GetRemoteLeaseSetReceipt (storeHash);
	auto innerReceipt = destination->GetRemoteLeaseSetReceipt (innerHash);
	assert (outerReceipt && !outerReceipt->receivedAsPublished && !outerReceipt->receivedAsReply);
	assert (innerReceipt && *innerReceipt == *outerReceipt);

	// Equal duplicate retains both pointers and receipts.
	LeaseSetLookupTestAccess::Deliver (*destination, payload);
	assert (destination->FindLeaseSet (storeHash) == outerCached);
	assert (destination->FindLeaseSet (innerHash) == innerCached);
	assert (destination->GetNumRemoteLeaseSets () == 2);

	// Cap pressure evicts the alias first and keeps the store-key pointer.
	auto otherKeys = PrivateKeys::CreateRandomKeys (
		SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
	const IdentHash otherHash = otherKeys.GetPublic ()->GetIdentHash ();
	auto otherInner = BuildStandardLeaseSet2 (otherKeys, now, 600, now + 300);
	auto otherPayload = MakeDatabaseStorePayload (otherHash, NETDB_STORE_TYPE_STANDARD_LEASESET2, otherInner);
	LeaseSetLookupTestAccess::Deliver (*destination, otherPayload);
	assert (destination->FindLeaseSet (storeHash) == outerCached);
	assert (!destination->FindLeaseSet (innerHash));
	assert (!destination->GetRemoteLeaseSetReceipt (innerHash));
	assert (destination->FindLeaseSet (otherHash));
	assert (destination->GetNumRemoteLeaseSets () == 2);
	i2p::data::netdb.ClearBlindingInfos ();
}
}

int main ()
{
	TestLookupAuthKeyRetirement ();
	TestBlindedCredentialRotation ();
	TestBlindedLookupAcrossMidnight (false);
	TestBlindedLookupAcrossMidnight (true);
	TestRefreshPreservesBlindingAuthority ();
	TestOuterTimestampSurvivesBothParses ();
	TestLocalEncryptedOuterExpirationAcrossMidnight ();
	TestOlderReplyDoesNotReplaceNewer ();
	TestClientAuthHKDFFailureReturnsSentinel ();
	TestDecryptedLeaseSetKeepsOuterLayout ();
	TestNetDbEncryptedLeaseSetCacheIntegration ();
	TestEmptySecretMarkerCannotDecryptUnsecreted ();
	TestDestinationEncryptedCacheFallback ();
	TestDestinationEncryptedAliasCacheCap ();
	return 0;
}

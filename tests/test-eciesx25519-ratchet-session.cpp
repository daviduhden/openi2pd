/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test eciesx25519 ratchet session.
 *
 * Runs the ECIES-X25519-AEAD-Ratchet New Session/New Session Reply
 * handshake between in-process destinations, validating payload block
 * ordering, reply-split loss in both directions, delayed replies,
 * tagset exhaustion, the router-N envelope, replay handling,
 * retransmission and established-session traffic.
 *
 */

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "Crypto.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Garlic.h"
#include "I2NPProtocol.h"
#include "I2PEndian.h"
#include "Identity.h"
#include "LeaseSet.h"
#include "Timestamp.h"
#include "TunnelPool.h"

namespace i2p::garlic
{
struct RatchetSessionKeyTestAccess
{
	static void MakeActive (ECIESX25519AEADRatchetSession & session, uint64_t timestampSeconds)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_SessionCreatedTimestamp.store (timestampSeconds, std::memory_order_relaxed);
		session.m_LastActivityTimestamp.store (timestampSeconds, std::memory_order_relaxed);
		// Local send-activity deadlines use monotonic milliseconds.
		session.m_LastSentTimestamp.store (i2p::util::GetMonotonicMilliseconds (), std::memory_order_relaxed);
	}
	static void AddPendingAck (
		ECIESX25519AEADRatchetSession & session, uint16_t tagsetID, int index, uint64_t timestampMs)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_AckRequests.emplace_back (tagsetID, index, timestampMs);
	}
	static size_t PendingAckCount (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_AckRequests.size ();
	}
	static uint64_t MonotonicNow () { return i2p::util::GetMonotonicMilliseconds (); }
	static bool CheckExpiredAt (ECIESX25519AEADRatchetSession & session, uint64_t tsSeconds, uint64_t monotonicMs)
	{
		return session.CheckExpiredImpl (tsSeconds, monotonicMs);
	}
	static uint64_t LastSentTimestamp (const ECIESX25519AEADRatchetSession & session)
	{
		return session.m_LastSentTimestamp.load (std::memory_order_relaxed);
	}
	static void SetLastSentTimestamp (ECIESX25519AEADRatchetSession & session, uint64_t timestampMs)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_LastSentTimestamp.store (timestampMs, std::memory_order_relaxed);
	}
	static uint64_t LastAckRequestSendTime (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_LastAckRequestSendTime;
	}
	static uint32_t AckRequestMsgID (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_AckRequestMsgID;
	}
	static int AckRequestNumAttempts (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_AckRequestNumAttempts;
	}
	static void SetAckRequestState (
		ECIESX25519AEADRatchetSession & session, uint32_t msgID, int attempts, uint64_t lastSendTimeMs)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_AckRequestMsgID = msgID;
		session.m_AckRequestNumAttempts = attempts;
		session.m_LastAckRequestSendTime = lastSendTimeMs;
	}
	static void SetSendTagsetExhausted (ECIESX25519AEADRatchetSession & session, bool exhausted)
	{
		session.m_SendTagsetExhausted.store (exhausted, std::memory_order_release);
	}
	static void SetEphemeralKeys (
		ECIESX25519AEADRatchetSession & session, std::shared_ptr<i2p::crypto::X25519Keys> keys)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_EphemeralKeys = std::move (keys);
	}
	static bool HasEphemeralKeys (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return static_cast<bool> (session.m_EphemeralKeys);
	}
	static std::shared_ptr<i2p::garlic::ReceiveRatchetTagSet> CurrentInbound (
		const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_CurrentInboundTagset.lock ();
	}
	static std::shared_ptr<i2p::garlic::ReceiveRatchetTagSet> NextInbound (
		const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_NextInboundTagset.lock ();
	}
	static std::weak_ptr<i2p::garlic::ReceiveRatchetTagSet> CurrentInboundWeak (
		const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_CurrentInboundTagset;
	}
	static std::weak_ptr<i2p::garlic::ReceiveRatchetTagSet> NextInboundWeak (
		const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_NextInboundTagset;
	}
	static bool HasPendingInbound (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_HasPendingInboundTagset;
	}
	static int NextReceiveKeyID (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_NextReceiveRatchet ? session.m_NextReceiveRatchet->keyID : -1;
	}
	static bool SendReverseKey (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_SendReverseKey;
	}
	static void NearReverseLimit (ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		assert (session.m_ReverseKeySendCount == 0);
		session.m_ReverseKeySendCount = 127;
	}
	static uint16_t ReverseCount (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_ReverseKeySendCount;
	}
	static bool WaitingFor (const ECIESX25519AEADRatchetSession & session, uint32_t token)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.HasDeliveryToken (token);
	}
	static void ExpireReply (ECIESX25519AEADRatchetSession & session, uint32_t token)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		auto entry = std::ranges::find (session.m_NSRDeliveries, token,
			&ECIESX25519AEADRatchetSession::PendingReplyAck::token);
		assert (entry != session.m_NSRDeliveries.end ());
		entry->expires = MonotonicNow ();
	}
	static void CheckDeliveryTokenOwnership (ECIESX25519AEADRatchetSession & session)
	{
		using Session = ECIESX25519AEADRatchetSession;
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		constexpr uint32_t token = 52, ack = 0x7f000013;
		assert (session.ReserveSessionDelivery (Session::eSessionStateNew, token, 10000));
		assert (!session.ReserveSessionDelivery (Session::eSessionStateNewSessionReceived, token, 10000));
		assert (!session.ReserveDeliveryAck (ack, token, 10000));
		session.CancelDeliveryAcknowledgement (token);
		assert (session.ReserveSessionDelivery (Session::eSessionStateNewSessionReplySent, token, 10000));
		assert (!session.ReserveSessionDelivery (Session::eSessionStateNewSessionReceived, token, 10000));
		assert (!session.ReserveDeliveryAck (ack, token, 10000));
		session.CancelDeliveryAcknowledgement (token);
		assert (session.ReserveDeliveryAck (ack, token, 10000));
		assert (!session.ReserveDeliveryAck (ack + 1, token, 10000));
		assert (!session.ReserveDeliveryAck (ack, token + 1, 10000));
		assert (!session.ReserveSessionDelivery (Session::eSessionStateNew, token, 10000));
		// Expiration can precede this callback without a housekeeping tick.
		session.m_DeliveryAcks.at (ack).expires = MonotonicNow ();
		assert (!session.MessageConfirmed (ack));
		assert (!session.HasDeliveryToken (token));
	}
	static bool StartForwardNextKey (ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_SendForwardKey = false;
		session.NewNextSendRatchet (
			[]
			{
				auto keys = std::make_shared<i2p::crypto::X25519Keys> ();
				if (!keys->GenerateKeys ()) return std::shared_ptr<i2p::crypto::X25519Keys> { };
				return keys;
			});
		return session.m_SendForwardKey && session.m_NextSendRatchet && session.m_NextSendRatchet->key;
	}
	static std::shared_ptr<i2p::I2NPMessage> WrapRawPayload (
		ECIESX25519AEADRatchetSession & session, const std::vector<uint8_t> & payload)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.WrapPayload (payload.data (), payload.size ());
	}
	static void SetTagsetExpiration (i2p::garlic::ReceiveRatchetTagSet & tagset, uint64_t expirationTimestamp)
	{
		tagset.m_ExpirationTimestamp.store (expirationTimestamp, std::memory_order_release);
	}
	static void SetConsumedTags (i2p::garlic::ReceiveRatchetTagSet & tagset, uint32_t consumed)
	{
		tagset.m_ConsumedTags.store (consumed, std::memory_order_release);
	}
	static uint64_t NextInboundReceiveTime (const ECIESX25519AEADRatchetSession & session)
	{
		return session.m_NextInboundTagsetReceiveTime.load (std::memory_order_acquire);
	}
	static void SetNextInboundReceiveTime (ECIESX25519AEADRatchetSession & session, uint64_t seconds)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_NextInboundTagsetReceiveTime.store (seconds, std::memory_order_release);
	}
	static void SetNextInboundClock (ECIESX25519AEADRatchetSession & session, uint64_t seconds)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.m_NextInboundClockOverrideForTesting = seconds;
	}
	static void ResetInboundState (ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		session.ResetInboundRatchetState ();
	}
	static std::shared_ptr<i2p::garlic::RatchetTagSet> SendTagset (const ECIESX25519AEADRatchetSession & session)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		return session.m_SendTagset;
	}
	static std::shared_ptr<i2p::garlic::RatchetTagSet> SwapSendTagset (
		ECIESX25519AEADRatchetSession & session, std::shared_ptr<i2p::garlic::RatchetTagSet> tagset)
	{
		std::lock_guard<std::recursive_mutex> l (session.m_StateMutex);
		auto previous = std::move (session.m_SendTagset);
		session.m_SendTagset = std::move (tagset);
		return previous;
	}
};
}

namespace
{
using i2p::data::CryptoKeyType;
using i2p::data::IdentityEx;
using i2p::garlic::ECIESX25519AEADRatchetSession;

struct ReceivedClove
{
	i2p::I2NPMessageType type;
	uint32_t msgID;
	std::vector<uint8_t> payload;
};

class TestDestination : public i2p::garlic::GarlicDestination
{
public:
	explicit TestDestination (CryptoKeyType type)
		: m_Type (type)
		, m_SupportedTypes { type }
	{
		m_Keys.GenerateKeys ();
		uint8_t signingKey[32] = { };
		for (size_t i = 0; i < sizeof (signingKey); i++) signingKey[i] = static_cast<uint8_t> (0x40 + i);
		m_Identity = std::make_shared<IdentityEx> (
			m_Keys.GetPublicKey (), signingKey, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, type);
	}

	const uint8_t * GetPublicKey () const { return m_Keys.GetPublicKey (); }
	CryptoKeyType GetCryptoKeyType () const { return m_Type; }
	void AddSupportedType (CryptoKeyType type)
	{
		if (std::find (m_SupportedTypes.begin (), m_SupportedTypes.end (), type) == m_SupportedTypes.end ())
			m_SupportedTypes.push_back (type);
	}
	const std::vector<ReceivedClove> & Received () const { return m_Received; }
	void ClearReceived () { m_Received.clear (); }
	std::vector<i2p::garlic::ECIESX25519AEADRatchetSessionPtr> ECIESx25519Sessions () const
	{
		return GetECIESx25519SessionsListSync ();
	}

	bool Decrypt (const uint8_t * encrypted, uint8_t * data, CryptoKeyType /*preferredCrypto*/) const override
	{
		return m_Keys.Agree (encrypted, data);
	}

	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }

	bool SupportsEncryptionType (CryptoKeyType keyType) const override
	{
		return std::find (m_SupportedTypes.begin (), m_SupportedTypes.end (), keyType) != m_SupportedTypes.end ();
	}
	const uint8_t * GetEncryptionPublicKey (CryptoKeyType keyType) const override
	{
		return SupportsEncryptionType (keyType) ? m_Keys.GetPublicKey () : nullptr;
	}
	CryptoKeyType GetRatchetsHighestCryptoType () const override { return m_Type; }

	size_t leaseQueries = 0;
	std::vector<uint32_t> confirmed;
	void HandleDeliveryStatusAcknowledgement (uint32_t token) override { confirmed.push_back (token); }
	void AttachLeaseSet ()
	{
		// The fixture only captures the DatabaseStore clove. Its body
		// is opaque here and never passed to a LeaseSet parser.
		const std::array<uint8_t, 4> body { 1, 2, 3, 4 };
		m_LocalLeaseSet = std::make_shared<i2p::data::LocalLeaseSet2> (
			i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2, GetIdentity (), body.data (), body.size ());
	}
	std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () override
	{
		++leaseQueries;
		return m_LocalLeaseSet;
	}
	std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return nullptr; }

protected:
	void HandleI2NPMessage (const uint8_t *, size_t) override { }

	bool HandleCloveI2NPMessage (i2p::I2NPMessageType typeID, const uint8_t * payload, size_t len, uint32_t msgID,
		ECIESX25519AEADRatchetSession * /*from*/) override
	{
		m_Received.push_back ({ typeID, msgID, std::vector<uint8_t> (payload, payload + len) });
		return true;
	}

private:
	CryptoKeyType m_Type;
	std::vector<CryptoKeyType> m_SupportedTypes;
	mutable i2p::crypto::X25519Keys m_Keys;
	std::shared_ptr<const IdentityEx> m_Identity;
	std::shared_ptr<const i2p::data::LocalLeaseSet> m_LocalLeaseSet;
	std::vector<ReceivedClove> m_Received;
};

class TestRoutingDestination : public i2p::data::RoutingDestination
{
public:
	TestRoutingDestination (std::shared_ptr<const IdentityEx> identity, const uint8_t * publicKey, CryptoKeyType type)
		: m_Identity (std::move (identity))
		, m_Type (type)
	{
		std::memcpy (m_PublicKey, publicKey, sizeof (m_PublicKey));
	}

	std::shared_ptr<const IdentityEx> GetIdentity () const override { return m_Identity; }
	bool Encrypt (const uint8_t *, uint8_t * encrypted) const override
	{
		if (!encrypted) return false;
		std::memcpy (encrypted, m_PublicKey, sizeof (m_PublicKey));
		return true;
	}
	bool IsDestination () const override { return true; }
	CryptoKeyType GetEncryptionType () const override { return m_Type; }

private:
	std::shared_ptr<const IdentityEx> m_Identity;
	uint8_t m_PublicKey[32] = { };
	CryptoKeyType m_Type;
};

std::shared_ptr<i2p::I2NPMessage> MakeDataMessage (const std::vector<uint8_t> & body, uint32_t msgID)
{
	return i2p::CreateI2NPMessage (i2p::eI2NPData, body.data (), body.size (), msgID);
}

struct Peer
{
	std::unique_ptr<TestDestination> destination;
	std::shared_ptr<TestRoutingDestination> routing;
	std::shared_ptr<ECIESX25519AEADRatchetSession> session;
};

Peer MakePeer (CryptoKeyType type)
{
	Peer peer;
	peer.destination = std::make_unique<TestDestination> (type);
	peer.routing = std::make_shared<TestRoutingDestination> (
		peer.destination->GetIdentity (), peer.destination->GetPublicKey (), type);
	return peer;
}

std::shared_ptr<i2p::I2NPMessage> Establish (Peer & alice, Peer & bob, const std::vector<uint8_t> & firstBody)
{
	alice.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
		alice.destination->GetRoutingSession (bob.routing, true));
	assert (alice.session);
	alice.session->SetRemoteStaticKey (bob.destination->GetCryptoKeyType (), bob.destination->GetPublicKey ());
	alice.session->SetDestination (bob.destination->GetIdentHash ());

	auto ns = alice.session->WrapSingleMessage (MakeDataMessage (firstBody, 0x11110001));
	assert (ns);
	assert (ns->GetPayloadLength () >= 96);
	bob.destination->ProcessGarlicMessage (ns);
	assert (bob.destination->Received ().size () == 1);
	assert (bob.destination->Received ().back ().payload == firstBody);

	bob.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
		bob.destination->GetRoutingSession (alice.routing, false));
	assert (bob.session);
	return ns;
}

void CheckHandshakePayloadValidation ()
{
	const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
	std::vector<uint8_t> payload;

	auto append = [&payload] (uint8_t type, const std::vector<uint8_t> & data)
	{
		payload.push_back (type);
		payload.push_back (static_cast<uint8_t> (data.size () >> 8));
		payload.push_back (static_cast<uint8_t> (data.size ()));
		payload.insert (payload.end (), data.begin (), data.end ());
	};
	auto dateTime = [now] ()
	{
		const uint32_t ts = static_cast<uint32_t> (now);
		return std::vector<uint8_t> { static_cast<uint8_t> (ts >> 24), static_cast<uint8_t> (ts >> 16),
			static_cast<uint8_t> (ts >> 8), static_cast<uint8_t> (ts) };
	};

	// Java accepts an empty NS clove set without creating a session;
	// openi2pd
	// deliberately requires a non-empty Garlic block, so DateTime-only
	// fails.
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	// Mandatory and unique.
	assert (!i2p::garlic::ValidateNewSessionPayload (nullptr, 0));
	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkOptions, { 0 });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	// Stale and future DateTime are rejected (5 minutes / 2 minutes).
	{
		std::vector<uint8_t> stale;
		const uint32_t ts = static_cast<uint32_t> (now - 5 * 60 - 1);
		stale = { i2p::garlic::eECIESx25519BlkDateTime, 0, 4, static_cast<uint8_t> (ts >> 24),
			static_cast<uint8_t> (ts >> 16), static_cast<uint8_t> (ts >> 8), static_cast<uint8_t> (ts) };
		assert (!i2p::garlic::ValidateNewSessionPayload (stale.data (), stale.size ()));
		const uint32_t future = static_cast<uint32_t> (now + 2 * 60 + 1);
		stale = { i2p::garlic::eECIESx25519BlkDateTime, 0, 4, static_cast<uint8_t> (future >> 24),
			static_cast<uint8_t> (future >> 16), static_cast<uint8_t> (future >> 8), static_cast<uint8_t> (future) };
		assert (!i2p::garlic::ValidateNewSessionPayload (stale.data (), stale.size ()));
	}

	// A second DateTime, a Termination/SessionID/unknown block, a
	// zero-length Garlic block, a malformed ACK size and any block after
	// Padding fail.
	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkTermination, { 0 });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkSessionID, { 0, 0, 0, 1 });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkGalicClove, { });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkAck, { 0, 0, 0 });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkPadding, { 0, 0, 0 });
	append (i2p::garlic::eECIESx25519BlkOptions, { 0 });
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	// Valid: DateTime, Garlic, ACK and ACK request, Padding last.
	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkGalicClove, { 0, 20, 0, 0, 0, 1, 0, 0, 0, 0 });
	append (i2p::garlic::eECIESx25519BlkAck, { 0, 0, 0, 1 });
	append (i2p::garlic::eECIESx25519BlkAckRequest, { 0 });
	append (i2p::garlic::eECIESx25519BlkPadding, { 0, 0 });
	assert (i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	// Truncated header and block overrun fail.
	payload = { i2p::garlic::eECIESx25519BlkDateTime, 0 };
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));
	payload = { i2p::garlic::eECIESx25519BlkDateTime, 0, 4, 0, 0, 0 };
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));

	// Established/NSR payloads are validated before any clove, ACK or
	// ratchet side effect. A stale DateTime must reject the whole payload.
	payload.clear ();
	{
		const uint32_t stale = static_cast<uint32_t> (now - 5 * 60 - 1);
		append (i2p::garlic::eECIESx25519BlkDateTime,
			{ static_cast<uint8_t> (stale >> 24), static_cast<uint8_t> (stale >> 16), static_cast<uint8_t> (stale >> 8),
				static_cast<uint8_t> (stale) });
	}
	append (i2p::garlic::eECIESx25519BlkGalicClove, { 0, 20, 0, 0, 0, 1, 0, 0, 0, 0 });
	assert (!i2p::garlic::ValidateRatchetPayload (payload.data (), payload.size ()));

	// Unknown blocks are forward-compatible outside the handshake, but not
	// after Padding or in a New Session.
	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkGalicClove, { 0, 20, 0, 0, 0, 1, 0, 0, 0, 0 });
	append (0x7f, { 0 });
	assert (i2p::garlic::ValidateRatchetPayload (payload.data (), payload.size ()));
	assert (!i2p::garlic::ValidateNewSessionPayload (payload.data (), payload.size ()));
	append (i2p::garlic::eECIESx25519BlkPadding, { 0 });
	append (i2p::garlic::eECIESx25519BlkOptions, { 0 });
	assert (!i2p::garlic::ValidateRatchetPayload (payload.data (), payload.size ()));

	// An established payload may be empty, but a handshake may not.
	assert (i2p::garlic::ValidateRatchetPayload (nullptr, 0));
	assert (!i2p::garlic::ValidateNewSessionPayload (nullptr, 0));

	// A New Session Reply may carry only DateTime, Garlic, Options and
	// Padding. An empty reply is accepted like Java, which merely warns.
	assert (i2p::garlic::ValidateNewSessionReplyPayload (nullptr, 0));
	payload.clear ();
	append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
	append (i2p::garlic::eECIESx25519BlkGalicClove, { 0, 20, 0, 0, 0, 1, 0, 0, 0, 0 });
	append (i2p::garlic::eECIESx25519BlkOptions, { 0 });
	append (i2p::garlic::eECIESx25519BlkPadding, { 0, 0 });
	assert (i2p::garlic::ValidateNewSessionReplyPayload (payload.data (), payload.size ()));

	// Termination, NEXT_KEY, SessionID, ACK, ACK_REQUEST and unknown
	// blocks are all rejected before any split or session side effect. In
	// particular a Termination block must never reach
	// RemoveECIESx25519Session from an NSR.
	{
		struct RejectedBlock
		{
			uint8_t type;
			std::vector<uint8_t> data;
		};
		const RejectedBlock rejected[] = {
			{ i2p::garlic::eECIESx25519BlkTermination, { 0 } },
			{ i2p::garlic::eECIESx25519BlkNextKey, { 0, 0, 0 } },
			{ i2p::garlic::eECIESx25519BlkSessionID, { 0, 0, 0, 1 } },
			{ i2p::garlic::eECIESx25519BlkAck, { 0, 0, 0, 1 } },
			{ i2p::garlic::eECIESx25519BlkAckRequest, { 0 } },
			{ 0x7f, { 0 } },
		};
		for (const auto & block : rejected)
		{
			payload.clear ();
			append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
			append (block.type, block.data);
			assert (!i2p::garlic::ValidateNewSessionReplyPayload (payload.data (), payload.size ()));
		}
		// The same well-framed NEXT_KEY/ACK blocks stay valid for an
		// established session.
		payload.clear ();
		append (i2p::garlic::eECIESx25519BlkDateTime, dateTime ());
		append (i2p::garlic::eECIESx25519BlkAck, { 0, 0, 0, 1 });
		append (i2p::garlic::eECIESx25519BlkAckRequest, { 0 });
		assert (i2p::garlic::ValidateRatchetPayload (payload.data (), payload.size ()));
		assert (!i2p::garlic::ValidateNewSessionReplyPayload (payload.data (), payload.size ()));
	}
}

void InteropLoop (CryptoKeyType type, const char * label)
{
	// An unanswered reply keeps inbound tagsets live in the destination,
	// but pending split bookkeeping must not keep itself alive after the
	// destination and external session owners are released.
	{
		Peer initiator = MakePeer (type);
		Peer responder = MakePeer (type);
		Establish (initiator, responder, { 0x31, 0x32 });
		auto firstReply = responder.session->WrapSingleMessage (MakeDataMessage ({ 0x41 }, 0x99110001));
		auto lostReply = responder.session->WrapSingleMessage (MakeDataMessage ({ 0x42 }, 0x99110002));
		assert (firstReply && lostReply);
		assert (responder.session->GetNumPendingReplyTagsets () == 2);
		std::weak_ptr<ECIESX25519AEADRatchetSession> responderWeak = responder.session;
		std::weak_ptr<ECIESX25519AEADRatchetSession> initiatorWeak = initiator.session;
		responder.session.reset ();
		assert (!responderWeak.expired ()); // inbound map remains authority
		responder.destination.reset ();
		assert (responderWeak.expired ());
		initiator.session.reset ();
		initiator.destination.reset ();
		assert (initiatorWeak.expired ());
	}
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	const std::vector<uint8_t> first { 1, 2, 3, 4, 5 };
	Establish (alice, bob, first);

	// Pending inbound ACK requests that outlive the dedicated obligation
	// timeout are discarded, while a fresh request remains eligible for the
	// next ACK block. Timestamps and expiry comparisons are monotonic.
	{
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		using Access = i2p::garlic::RatchetSessionKeyTestAccess;
		Access::MakeActive (*alice.session, now);
		const uint64_t monotonic = 1000000000ULL;
		const uint64_t timeoutMs = i2p::garlic::ECIESX25519_INBOUND_ACK_OBLIGATION_TIMEOUT * 1000ULL;
		Access::AddPendingAck (*alice.session, 1, 2, monotonic - timeoutMs - 1);
		Access::AddPendingAck (*alice.session, 1, 3, monotonic);
		assert (Access::PendingAckCount (*alice.session) == 2);
		assert (!Access::CheckExpiredAt (*alice.session, now, monotonic));
		assert (Access::PendingAckCount (*alice.session) == 1);
	}

	// Existing session in both directions.
	bob.destination->ClearReceived ();
	const std::vector<uint8_t> reply { 0x80, 0x81, 0x82 };
	auto bobMessage = bob.session->WrapSingleMessage (MakeDataMessage (reply, 0x22220002));
	assert (bobMessage);
	alice.destination->ProcessGarlicMessage (bobMessage);
	assert (alice.destination->Received ().size () == 1);
	assert (alice.destination->Received ().back ().payload == reply);

	alice.destination->ClearReceived ();
	const std::vector<uint8_t> again { 9, 8, 7, 6 };
	alice.session->SetLeaseSetUpdated ();
	const auto queries = alice.destination->leaseQueries;
	auto aliceMessage = alice.session->WrapSingleMessage (MakeDataMessage (again, 0x33330003), { 160, 192, false });
	assert (aliceMessage);
	assert (alice.session->IsLeaseSetUpdated () && alice.destination->leaseQueries == queries);
	bob.destination->ProcessGarlicMessage (aliceMessage);
	assert (bob.destination->Received ().size () == 1);
	assert (bob.destination->Received ().back ().payload == again);
	auto normal = alice.session->WrapSingleMessage (MakeDataMessage (again, 0x33330004));
	assert (normal && alice.destination->leaseQueries == queries + 1);
	bob.destination->ProcessGarlicMessage (normal);
	assert (bob.destination->Received ().size () == 2);

	// Only the first clove uses destination delivery. Start a batch
	// with a large local clove, then reuse the buffer for two short ones.
	// No empty envelope or unwritten destination bytes may be emitted.
	bob.destination->ClearReceived ();
	const std::vector<uint8_t> large (i2p::garlic::ECIESX25519_OPTIMAL_PAYLOAD_SIZE + 1, 0x7d);
	auto invalid = MakeDataMessage (first, 0x33220000);
	assert (invalid);
	const auto validLength = invalid->len;
	invalid->len = invalid->maxLen + 1;
	const auto beforeBatch = alice.session->GetSendTagsetNextIndex ();
	assert (!alice.session->WrapSingleMessage (invalid));
	assert (alice.session->WrapMultipleMessages ({ MakeDataMessage (first, 0x33220001), invalid }).empty ());
	assert (alice.session->GetSendTagsetNextIndex () == beforeBatch);
	invalid->len = validLength;
	const std::vector<std::shared_ptr<const i2p::I2NPMessage>> batch {
		MakeDataMessage (first, 0x33220001), MakeDataMessage (large, 0x33220002),
		MakeDataMessage (again, 0x33220003), MakeDataMessage (reply, 0x33220004) };
	const auto packets = alice.session->WrapMultipleMessages (batch);
	assert (packets.size () == 3);
	for (const auto & packet : packets)
	{
		assert (packet);
		bob.destination->ProcessGarlicMessage (packet);
	}
	const auto & received = bob.destination->Received ();
	assert (received.size () == batch.size ());
	assert (received[0].payload == first && received[1].payload == large);
	assert (received[2].payload == again && received[3].payload == reply);

	// Duplicate New Session ephemeral key is rejected before any new
	// session
	// is created, even when the caller bypasses the per-destination rate
	// limiter (as a replay could).
	{
		Peer carol = MakePeer (type);
		Peer dave = MakePeer (type);
		auto ns = Establish (carol, dave, first);
		// The destination may decrypt in place, so keep an untouched copy.
		auto replayMessage = i2p::CopyI2NPMessage (ns);
		auto replay = std::make_shared<ECIESX25519AEADRatchetSession> (dave.destination.get (), false);
		uint8_t * replayData = replayMessage->GetPayload () + 4;
		const size_t replayLen = replayMessage->GetPayloadLength () - 4;
		assert (!replay->HandleNextMessage (replayData, replayLen, nullptr, 0));

		// A tampered copy of a fresh New Session fails authentication and is
		// not added to the replay cache, so the genuine message still works.
		Peer erin = MakePeer (type);
		Peer frank = MakePeer (type);
		erin.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
			erin.destination->GetRoutingSession (frank.routing, true));
		erin.session->SetRemoteStaticKey (type, frank.destination->GetPublicKey ());
		erin.session->SetDestination (frank.destination->GetIdentHash ());
		auto genuine = erin.session->WrapSingleMessage (MakeDataMessage (first, 0x55550005));
		assert (genuine);
		auto tampered = i2p::CopyI2NPMessage (genuine);
		uint8_t * tamperedData = tampered->GetPayload () + 4;
		const size_t tamperedLen = tampered->GetPayloadLength () - 4;
		tamperedData[tamperedLen - 1] ^= 0x01; // payload MAC
		frank.destination->ProcessGarlicMessage (tampered);
		assert (frank.destination->Received ().empty ());
		frank.destination->ProcessGarlicMessage (genuine);
		assert (frank.destination->Received ().size () == 1);
	}

	// Each New Session Reply uses a fresh split. The first accepted
	// reply selects the established-session chain.
	{
		Peer lisa = MakePeer (type);
		Peer mark = MakePeer (type);
		Establish (lisa, mark, first);

		const std::vector<uint8_t> one { 0x31 };
		const std::vector<uint8_t> two { 0x32 };
		auto nsr1 = mark.session->WrapSingleMessage (MakeDataMessage (one, 0x66660006));
		auto nsr2 = mark.session->WrapSingleMessage (MakeDataMessage (two, 0x77770007));
		assert (nsr1 && nsr2);

		const uint8_t * p1 = nsr1->GetPayload () + 4;
		const uint8_t * p2 = nsr2->GetPayload () + 4;
		assert (std::memcmp (p1, p2, 8) != 0); // fresh tag
		assert (std::memcmp (p1 + 8, p2 + 8, 32) != 0); // fresh Elligator2 BEPK

		// Both replies arrive; the second one is the newest split.
		lisa.destination->ProcessGarlicMessage (nsr1);
		lisa.destination->ProcessGarlicMessage (nsr2);
		assert (lisa.destination->Received ().size () == 2);

		lisa.destination->ClearReceived ();
		mark.destination->ClearReceived ();
		const std::vector<uint8_t> after { 0x41, 0x42 };
		auto es = lisa.session->WrapSingleMessage (MakeDataMessage (after, 0x88880008));
		assert (es);
		mark.destination->ProcessGarlicMessage (es);
		assert (mark.destination->Received ().size () == 1);
		assert (mark.destination->Received ().back ().payload == after);

		// A lost first reply must not prevent the handshake from completing.
		Peer nina = MakePeer (type);
		Peer oscar = MakePeer (type);
		Establish (nina, oscar, first);
		oscar.destination->ClearReceived ();
		i2p::garlic::GarlicDeliveryOptions attempt1, attempt2;
		attempt1.deliveryToken = 41;
		attempt2.deliveryToken = 42;
		auto nsrA = oscar.session->WrapSingleMessage (MakeDataMessage (one, 0x99990009), attempt1);
		auto nsrB = oscar.session->WrapSingleMessage (MakeDataMessage (two, 0xAAAA000A), attempt2);
		assert (nsrA && nsrB);
		nina.destination->ProcessGarlicMessage (nsrB); // nsrA is lost
		const std::vector<uint8_t> afterLost { 0x51 };
		auto esLost = nina.session->WrapSingleMessage (MakeDataMessage (afterLost, 0xBBBB000B));
		assert (esLost);
		oscar.destination->ProcessGarlicMessage (esLost);
		assert (oscar.destination->Received ().size () == 1);
		assert (oscar.destination->Received ().back ().payload == afterLost);
		assert (oscar.destination->confirmed == std::vector<uint32_t> { attempt2.deliveryToken });

		// The mirror case: the last reply is lost. Bob must not keep sending
		// on a split Alice never saw; he retains both splits and promotes the
		// one her first ES message actually uses.
		Peer quinn = MakePeer (type);
		Peer rita = MakePeer (type);
		Establish (quinn, rita, first);
		quinn.destination->ClearReceived ();
		rita.destination->ClearReceived ();
		auto nsrC = rita.session->WrapSingleMessage (MakeDataMessage (one, 0xCCCC0001), attempt1);
		auto nsrD = rita.session->WrapSingleMessage (MakeDataMessage (two, 0xDDDD0002), attempt2);
		assert (nsrC && nsrD);
		assert (rita.session->GetNumPendingReplyTagsets () == 2);
		quinn.destination->ProcessGarlicMessage (nsrC); // nsrD is lost
		assert (quinn.session->GetNumPendingReplyTagsets () == 0);
		const std::vector<uint8_t> forward { 0x61 };
		auto esC = quinn.session->WrapSingleMessage (MakeDataMessage (forward, 0xEEEE0003));
		assert (esC);
		rita.destination->ProcessGarlicMessage (esC);
		assert (rita.destination->Received ().size () == 1);
		assert (rita.destination->confirmed == std::vector<uint32_t> { attempt1.deliveryToken });
		// Bob now sends on the promoted split, which Alice can decrypt.
		rita.destination->ClearReceived ();
		quinn.destination->ClearReceived ();
		const std::vector<uint8_t> backward { 0x62, 0x63 };
		auto esD = rita.session->WrapSingleMessage (MakeDataMessage (backward, 0xFFFF0004));
		assert (esD);
		quinn.destination->ProcessGarlicMessage (esD);
		assert (quinn.destination->Received ().size () == 1);
		assert (quinn.destination->Received ().back ().payload == backward);

		// A delayed New Session Reply after establishment must not rewind the
		// outbound tagset ID or its tag index.
		Peer sam = MakePeer (type);
		Peer tom = MakePeer (type);
		Establish (sam, tom, first);
		sam.destination->ClearReceived ();
		tom.destination->ClearReceived ();
		auto nsrE = tom.session->WrapSingleMessage (MakeDataMessage (one, 0x12340001));
		auto nsrF = tom.session->WrapSingleMessage (MakeDataMessage (two, 0x12340002));
		auto nsrG = tom.session->WrapSingleMessage (MakeDataMessage (one, 0x12340003));
		assert (nsrE && nsrF && nsrG);
		sam.session->SetLeaseSetUpdated ();
		sam.destination->ProcessGarlicMessage (nsrE);
		assert (sam.session->IsLeaseSetUpdated ()); // No LeaseSet was in the NS.
		assert (sam.session->GetSendTagsetID () == 0);
		assert (sam.session->GetSendTagsetNextIndex () == 0);
		assert (sam.session->GetNumPendingReplyTagsets () == 0);
		const std::vector<uint8_t> samBody { 0x71 };
		auto samEs1 = sam.session->WrapSingleMessage (MakeDataMessage (samBody, 0x12340004));
		assert (samEs1);
		assert (sam.session->GetSendTagsetNextIndex () == 1);
		tom.destination->ProcessGarlicMessage (samEs1);
		sam.destination->AttachLeaseSet ();
		auto update = sam.session->WrapSingleMessage (MakeDataMessage (samBody, 0x12340006));
		assert (update && sam.session->IsLeaseSetNonConfirmed ());
		tom.destination->ProcessGarlicMessage (update);
		// Delayed replies cannot confirm a later LeaseSet submission.
		sam.destination->ProcessGarlicMessage (nsrG);
		assert (sam.session->IsLeaseSetNonConfirmed ());
		assert (sam.session->GetSendTagsetID () == 0);
		assert (sam.session->GetSendTagsetNextIndex () == 2);
		assert (sam.session->GetNumPendingReplyTagsets () == 1);
		auto confirmation = tom.session->WrapSingleMessage (MakeDataMessage (one, 0x12340007));
		assert (confirmation);
		sam.destination->ProcessGarlicMessage (confirmation);
		assert (!sam.session->IsLeaseSetNonConfirmed () && !sam.session->IsLeaseSetUpdated ());
		assert (sam.session->GetNumPendingReplyTagsets () == 0);
		tom.destination->ClearReceived ();
		auto samEs2 = sam.session->WrapSingleMessage (MakeDataMessage (samBody, 0x12340005));
		assert (samEs2);
		assert (sam.session->GetSendTagsetNextIndex () == 3);
		tom.destination->ProcessGarlicMessage (samEs2);
		assert (tom.destination->Received ().size () == 1);
	}

	std::printf ("ok: %s\n", label);
}

void CheckReplyDeliveryLifetime ()
{
	using namespace i2p::garlic;
	using Access = RatchetSessionKeyTestAccess;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	GarlicDeliveryOptions attempt;
	attempt.deliveryToken = 43;
	Peer alice = MakePeer (type), bob = MakePeer (type);
	Establish (alice, bob, { 0x11 });
	bob.destination->ClearReceived ();
	auto reply = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x12 }, 0x71110001), attempt);
	assert (reply && Access::WaitingFor (*bob.session, attempt.deliveryToken));
	auto stale = std::make_shared<ReceiveRatchetTagSet> (alice.session, true);
	assert (!stale->HandleNextMessage (reply->GetPayload () + 4, reply->GetPayloadLength () - 4, 0));
	stale.reset ();
	assert (Access::HasEphemeralKeys (*alice.session));
	alice.destination->ProcessGarlicMessage (reply);
	const auto before = bob.session->GetState ();
	auto tampered = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x13 }, 0x71110002));
	assert (tampered);
	tampered->GetPayload ()[tampered->GetPayloadLength () - 1] ^= 1;
	bob.destination->ProcessGarlicMessage (tampered);
	assert (bob.session->GetState () == before && Access::HasEphemeralKeys (*bob.session));
	// Valid authentication but an invalid ACK block must also leave
	// the responder able to retransmit the NSR.
	auto malformed = Access::WrapRawPayload (*alice.session, { eECIESx25519BlkAck, 0, 1, 0 });
	assert (malformed);
	bob.destination->ProcessGarlicMessage (malformed);
	assert (bob.session->GetState () == before && Access::HasEphemeralKeys (*bob.session));
	assert (bob.destination->confirmed.empty () && bob.destination->Received ().empty ());
	assert (bob.session->GetNumPendingReplyTagsets () == 1);
	assert (!bob.session->WrapSingleMessage (MakeDataMessage ({ 0x14 }, 0x71110003), attempt));
	bob.session->CancelDeliveryAcknowledgement (attempt.deliveryToken);
	auto retry = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x15 }, 0x71110004), attempt);
	assert (retry && bob.session->GetNumPendingReplyTagsets () == 2);
	auto valid = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x16 }, 0x71110005));
	assert (valid);
	bob.destination->ProcessGarlicMessage (valid);
	assert (bob.destination->Received ().size () == 1 && bob.destination->confirmed.empty ());
	assert (!Access::WaitingFor (*bob.session, attempt.deliveryToken));
	assert (!Access::HasEphemeralKeys (*bob.session));
	assert (bob.session->GetNumPendingReplyTagsets () == 0);

	Peer carol = MakePeer (type), dave = MakePeer (type);
	Establish (carol, dave, { 0x21 });
	auto late = dave.session->WrapSingleMessage (MakeDataMessage ({ 0x22 }, 0x71220001), attempt);
	assert (late);
	carol.destination->ProcessGarlicMessage (late);
	auto first = carol.session->WrapSingleMessage (MakeDataMessage ({ 0x23 }, 0x71220002));
	assert (first);
	Access::ExpireReply (*dave.session, attempt.deliveryToken);
	dave.destination->ProcessGarlicMessage (first);
	assert (dave.destination->Received ().size () == 2 && dave.destination->confirmed.empty ());
	assert (!Access::WaitingFor (*dave.session, attempt.deliveryToken));

	// At the queue limit the oldest split remains active. The next
	// retry evicts the second split, leaving only its grace tags.
	for (const bool discarded : { false, true })
	{
		Peer erin = MakePeer (type), frank = MakePeer (type);
		Establish (erin, frank, { 0x31 });
		std::shared_ptr<i2p::I2NPMessage> selected;
		for (size_t i = 0; i < ECIESX25519_MAX_PENDING_REPLY_TAGSETS + 2; ++i)
		{
			auto options = attempt;
			options.deliveryToken += static_cast<uint32_t> (i);
			auto packet = frank.session->WrapSingleMessage (
				MakeDataMessage ({ 0x32 }, 0x71330001 + options.deliveryToken), options);
			assert (packet);
			if (i == (discarded ? 1U : 0U)) selected = std::move (packet);
		}
		assert (selected && frank.session->GetNumPendingReplyTagsets () == ECIESX25519_MAX_PENDING_REPLY_TAGSETS);
		const auto waiting = frank.session->GetState ();
		erin.destination->ProcessGarlicMessage (selected);
		auto forward = erin.session->WrapSingleMessage (MakeDataMessage ({ 0x34 }, 0x71330003));
		assert (forward);
		frank.destination->ProcessGarlicMessage (forward);
		if (discarded)
		{
			assert (frank.destination->Received ().size () == 1 && frank.destination->confirmed.empty ());
			assert (frank.session->GetState () == waiting && Access::HasEphemeralKeys (*frank.session));
			assert (frank.session->GetNumPendingReplyTagsets () == ECIESX25519_MAX_PENDING_REPLY_TAGSETS);
			continue;
		}
		assert (frank.destination->Received ().size () == 2);
		assert (frank.destination->confirmed == std::vector<uint32_t> { attempt.deliveryToken });
		assert (!frank.session->GetNumPendingReplyTagsets ());
		auto backward = frank.session->WrapSingleMessage (MakeDataMessage ({ 0x35 }, 0x71330004));
		assert (backward);
		erin.destination->ProcessGarlicMessage (backward);
		assert (erin.destination->Received ().size () == 2);
		assert (erin.destination->Received ().back ().payload == std::vector<uint8_t> { 0x35 });
	}
}

void CheckHandshakeTagPressure ()
{
	using namespace i2p::garlic;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	const std::array<uint8_t, 32> key { 0x37 };
	for (const bool responder : { false, true })
	{
		Peer alice = MakePeer (type), bob = MakePeer (type);
		if (responder)
			Establish (alice, bob, { 0x37 });
		else
			alice.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
				alice.destination->GetRoutingSession (bob.routing, false));
		auto & sender = responder ? bob : alice;
		auto & receiver = responder ? alice : bob;
		assert (sender.session);
		for (uint64_t tag = 1; tag <= 8192; ++tag)
			assert (sender.destination->AddECIESx25519Key (key.data (), tag));
		const auto state = sender.session->GetState ();
		GarlicDeliveryOptions attempt;
		attempt.deliveryToken = 55;
		assert (!sender.session->WrapSingleMessage (MakeDataMessage ({ 0x38 }, 0x71340001), attempt));
		assert (sender.session->GetState () == state);
		assert (!sender.session->GetNumPendingReplyTagsets ());
		assert (!RatchetSessionKeyTestAccess::WaitingFor (*sender.session, attempt.deliveryToken));
		// Free exactly one slot. Extending the partial receive window
		// must leave that first tag usable for the reply.
		auto release = WrapECIESX25519Message (MakeDataMessage ({ 0x39 }, 0x71340002), key.data (), 1);
		assert (release);
		sender.destination->ProcessGarlicMessage (release);
		assert (sender.destination->GetNumIncomingECIESx25519Tags () == 8191);
		sender.destination->ClearReceived ();
		auto retry = sender.session->WrapSingleMessage (MakeDataMessage ({ 0x3a }, 0x71340003), attempt);
		assert (retry && sender.destination->GetNumIncomingECIESx25519Tags () == 8192);
		receiver.destination->ProcessGarlicMessage (retry);
		assert (receiver.destination->Received ().size () == 1);
		if (!responder)
			bob.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
				bob.destination->GetRoutingSession (alice.routing, false));
		assert (receiver.session);
		auto confirmation = receiver.session->WrapSingleMessage (MakeDataMessage ({ 0x3b }, 0x71340004));
		assert (confirmation);
		sender.destination->ProcessGarlicMessage (confirmation);
		assert (sender.destination->Received ().size () == 1);
		assert (sender.destination->confirmed == std::vector<uint32_t> { attempt.deliveryToken });
	}
}

void CheckHandshakeLeaseSet ()
{
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	for (const bool changed : { false, true })
	{
		Peer alice = MakePeer (type), bob = MakePeer (type);
		alice.destination->AttachLeaseSet ();
		auto route = alice.destination->GetRoutingSession (bob.routing, true);
		alice.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (route);
		assert (alice.session);
		auto ns = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x31 }, 0x71330001));
		assert (ns && alice.session->IsLeaseSetNonConfirmed ());
		assert (!route->MessageConfirmed (0) && alice.session->IsLeaseSetNonConfirmed ());
		bob.destination->ProcessGarlicMessage (ns);
		assert (bob.destination->Received ().size () == 2);
		assert (bob.destination->Received ().front ().type == i2p::eI2NPDatabaseStore);
		bob.session = std::static_pointer_cast<ECIESX25519AEADRatchetSession> (
			bob.destination->GetRoutingSession (alice.routing, false));
		assert (bob.session);
		auto nsr = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x32 }, 0x71330002));
		assert (nsr);
		if (changed) alice.session->SetLeaseSetUpdated ();
		alice.destination->ProcessGarlicMessage (nsr);
		assert (alice.destination->Received ().size () == 1);
		assert (!alice.session->IsLeaseSetNonConfirmed () && alice.session->IsLeaseSetUpdated () == changed);
		if (!changed) continue;

		// The first ES tag has the valid wire pair (0, 0). One ACK
		// confirms both this newer LeaseSet and its delivery token.
		i2p::garlic::GarlicDeliveryOptions delivery;
		delivery.deliveryToken = 54;
		assert (!alice.session->GetSendTagsetID () && !alice.session->GetSendTagsetNextIndex ());
		auto es = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x33 }, 0x71330003), delivery);
		assert (es && alice.session->IsLeaseSetNonConfirmed ());
		bob.destination->ProcessGarlicMessage (es);
		auto ack = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x34 }, 0x71330004));
		assert (ack);
		alice.destination->ProcessGarlicMessage (ack);
		assert (!alice.session->IsLeaseSetNonConfirmed () && !alice.session->IsLeaseSetUpdated ());
		assert (alice.destination->confirmed == std::vector<uint32_t> { delivery.deliveryToken });
	}
}

void CheckAckObligationTimeout ()
{
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	const uint64_t timeoutMs = i2p::garlic::ECIESX25519_INBOUND_ACK_OBLIGATION_TIMEOUT * 1000ULL;

	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	Establish (alice, bob, { 0x01 });
	const auto now = i2p::util::GetSecondsSinceEpoch ();
	Access::MakeActive (*alice.session, now);
	const uint64_t mono = 1000000000ULL;

	// A short outbound datagram interval must not discard a live inbound
	// obligation after 5.5 seconds.
	alice.session->SetAckRequestInterval (5500);
	Access::AddPendingAck (*alice.session, 1, 2, mono - 6000);
	assert (Access::PendingAckCount (*alice.session) == 1);
	assert (!Access::CheckExpiredAt (*alice.session, now, mono));
	assert (Access::PendingAckCount (*alice.session) == 1);

	// A long outbound interval must not extend an inbound obligation past
	// its dedicated bounded timeout.
	alice.session->SetAckRequestInterval (10 * 60 * 1000);
	Access::AddPendingAck (*alice.session, 1, 3, mono - timeoutMs - 1);
	assert (Access::PendingAckCount (*alice.session) == 2);
	assert (!Access::CheckExpiredAt (*alice.session, now, mono));
	assert (Access::PendingAckCount (*alice.session) == 1);

	// The boundary is strict: exactly the timeout remains, one monotonic
	// millisecond later expires.
	Access::AddPendingAck (*alice.session, 1, 4, mono - timeoutMs);
	assert (Access::PendingAckCount (*alice.session) == 2);
	assert (!Access::CheckExpiredAt (*alice.session, now, mono));
	assert (Access::PendingAckCount (*alice.session) == 2);
	assert (!Access::CheckExpiredAt (*alice.session, now, mono + 1));
	assert (Access::PendingAckCount (*alice.session) == 1);
}

void CheckAckCommitTransaction ()
{
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;

	// Established path: failed WrapSingleMessage and WrapMultipleMessages
	// preserve pending ACKs, ACK-request state and send timestamps; the next
	// successful wrap commits them exactly once.
	{
		Peer alice = MakePeer (type);
		Peer bob = MakePeer (type);
		Establish (alice, bob, { 0x11 });
		auto nsr = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x22 }, 0x13000001));
		assert (nsr);
		alice.destination->ProcessGarlicMessage (nsr);
		alice.destination->ClearReceived ();
		bob.destination->ClearReceived ();
		// Advance the outbound tagset index so GetMsgID() is non-zero.
		auto initial = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x23 }, 0x13000002));
		assert (initial);
		bob.destination->ProcessGarlicMessage (initial);

		const uint64_t mono = Access::MonotonicNow ();
		const uint64_t oldSent = mono > 1000 ? mono - 1000 : 0;
		Access::SetLastSentTimestamp (*alice.session, oldSent);
		Access::SetAckRequestState (*alice.session, 0, 0, 0);
		alice.session->SetAckRequestInterval (1);
		Access::AddPendingAck (*alice.session, 1, 2, mono);
		Access::AddPendingAck (*alice.session, 1, 3, mono);
		assert (Access::PendingAckCount (*alice.session) == 2);

		Access::CheckDeliveryTokenOwnership (*alice.session);
		Access::SetSendTagsetExhausted (*alice.session, true);
		i2p::garlic::GarlicDeliveryOptions delivery;
		delivery.deliveryToken = 53;
		auto failed = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x24 }, 0x13000003), delivery);
		assert (!failed);
		assert (!Access::WaitingFor (*alice.session, delivery.deliveryToken));
		assert (Access::PendingAckCount (*alice.session) == 2);
		assert (Access::LastSentTimestamp (*alice.session) == oldSent);
		assert (Access::LastAckRequestSendTime (*alice.session) == 0);
		assert (Access::AckRequestMsgID (*alice.session) == 0);
		assert (Access::AckRequestNumAttempts (*alice.session) == 0);

		std::vector<std::shared_ptr<const i2p::I2NPMessage>> batch { MakeDataMessage ({ 0x25 }, 0x13000004),
			MakeDataMessage ({ 0x26 }, 0x13000005) };
		auto failedBatch = alice.session->WrapMultipleMessages (batch);
		assert (failedBatch.size () == 2);
		for (const auto & msg : failedBatch) assert (!msg);
		assert (Access::PendingAckCount (*alice.session) == 2);
		assert (Access::LastSentTimestamp (*alice.session) == oldSent);
		assert (Access::LastAckRequestSendTime (*alice.session) == 0);
		assert (Access::AckRequestMsgID (*alice.session) == 0);
		assert (Access::AckRequestNumAttempts (*alice.session) == 0);

		Access::SetSendTagsetExhausted (*alice.session, false);
		auto success = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x27 }, 0x13000006), delivery);
		assert (success);
		assert (Access::WaitingFor (*alice.session, delivery.deliveryToken));
		alice.session->CancelDeliveryAcknowledgement (delivery.deliveryToken);
		assert (!Access::WaitingFor (*alice.session, delivery.deliveryToken));
		assert (Access::PendingAckCount (*alice.session) == 0);
		assert (Access::LastSentTimestamp (*alice.session) > oldSent);
		assert (Access::LastAckRequestSendTime (*alice.session) > 0);
		const auto committedMsgID = Access::AckRequestMsgID (*alice.session);
		assert (committedMsgID != 0);
		assert (Access::AckRequestNumAttempts (*alice.session) == 1);

		// A subsequent successful wrap must not resurrect or duplicate the
		// already committed ACK obligation.
		auto next = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x28 }, 0x13000007));
		assert (next);
		assert (Access::PendingAckCount (*alice.session) == 0);
		assert (Access::AckRequestMsgID (*alice.session) != 0);
	}

	// New Session path (first = true): failure after CreatePayload staged the
	// ACK block and timestamp leaves both untouched; a successful retry
	// commits them.
	{
		Peer alice = MakePeer (type);
		Peer bob = MakePeer (type);
		auto session = std::make_shared<ECIESX25519AEADRatchetSession> (alice.destination.get (), false);
		session->SetDestination (bob.destination->GetIdentHash ());
		const uint64_t oldSent = 4711;
		Access::SetLastSentTimestamp (*session, oldSent);
		Access::AddPendingAck (*session, 7, 8, 99);
		// A zero remote static key makes NewOutgoingSessionMessage fail only
		// after CreatePayload has produced the staged ACK block.
		auto failed = session->WrapSingleMessage (MakeDataMessage ({ 0x42 }, 0x14000001));
		assert (!failed);
		assert (Access::PendingAckCount (*session) == 1);
		assert (Access::LastSentTimestamp (*session) == oldSent);

		session->SetRemoteStaticKey (type, bob.destination->GetPublicKey ());
		auto success = session->WrapSingleMessage (MakeDataMessage ({ 0x43 }, 0x14000002));
		assert (success);
		assert (Access::PendingAckCount (*session) == 0);
		assert (Access::LastSentTimestamp (*session) != oldSent);
	}
}

void CheckTagCleanupContracts ()
{
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	std::array<uint8_t, 32> root { }, input { };
	root.fill (0x19);
	input.fill (0x42);

	// Cleanup prunes expired tag-map entries and their cached intermediate
	// symmetric keys without discarding still-live entries/keys.
	{
		TestDestination destination (type);
		auto session = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
		auto tagset = std::make_shared<i2p::garlic::ReceiveRatchetTagSet> (session);
		assert (tagset->DHInitialize (root.data (), input.data ()));
		assert (tagset->NextSessionTagRatchet ());
		for (int i = 0; i < 8; ++i) assert (destination.AddECIESx25519SessionNextTag (tagset));
		assert (destination.GetNumIncomingECIESx25519Tags () == 8);
		uint8_t key[32] = { };
		assert (tagset->GetSymmKey (5, key)); // caches indexes 1..4
		tagset->SetTrimBehind (3);
		destination.CleanupExpiredTags ();
		assert (destination.GetNumIncomingECIESx25519Tags () == 5);
		std::memset (key, 0xAA, sizeof (key));
		assert (!tagset->GetSymmKey (1, key)); // pruned by cleanup
		assert (tagset->GetSymmKey (3, key));
		assert (tagset->GetSymmKey (4, key));
	}

	// Removing a New Session Reply tagset releases its last owner outside
	// the tag-map lock; its destructor callback clears the session NSR keys
	// without deadlocking.
	{
		TestDestination destination (type);
		auto nsSession = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
		auto keys = std::make_shared<i2p::crypto::X25519Keys> ();
		assert (keys->GenerateKeys ());
		Access::SetEphemeralKeys (*nsSession, keys);
		assert (Access::HasEphemeralKeys (*nsSession));
		auto nsTagset = std::make_shared<i2p::garlic::ReceiveRatchetTagSet> (nsSession, true);
		assert (nsTagset->DHInitialize (root.data (), input.data ()));
		assert (nsTagset->NextSessionTagRatchet ());
		assert (destination.AddECIESx25519SessionNextTag (nsTagset));
		nsTagset->SetTrimBehind (1);
		std::weak_ptr<i2p::garlic::ReceiveRatchetTagSet> weakTagset = nsTagset;
		nsTagset.reset ();
		assert (!weakTagset.expired ());
		destination.CleanupExpiredTags ();
		assert (weakTagset.expired ());
		assert (!Access::HasEphemeralKeys (*nsSession));
	}

	// Concurrent cleanup/read of cleanup metadata and key-cache pruning must
	// be safe with session-side tag mutations.
	{
		TestDestination destination (type);
		auto concurrentSession = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
		auto tagset = std::make_shared<i2p::garlic::ReceiveRatchetTagSet> (concurrentSession);
		assert (tagset->DHInitialize (root.data (), input.data ()));
		assert (tagset->NextSessionTagRatchet ());
		for (int i = 0; i < 64; ++i) assert (destination.AddECIESx25519SessionNextTag (tagset));

		std::atomic<bool> start { false };
		std::thread mutator (
			[&]
			{
				while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
				for (int i = 0; i < 256; ++i)
				{
					tagset->SetTrimBehind (i % 64);
					tagset->Expire ();
					uint8_t key[32] = { };
					(void)tagset->GetSymmKey (i % 64, key);
					tagset->DeleteSymmKey ((i * 7) % 64);
				}
			});
		std::thread cleaner (
			[&]
			{
				while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
				for (int i = 0; i < 64; ++i)
				{
					const auto now = i2p::util::GetSecondsSinceEpoch ();
					(void)tagset->IsExpired (now);
					(void)tagset->IsIndexExpired (i % 64);
					destination.CleanupExpiredTags ();
				}
			});
		start.store (true, std::memory_order_release);
		mutator.join ();
		cleaner.join ();
		tagset->SetTrimBehind (64);
		destination.CleanupExpiredTags ();
		assert (destination.GetNumIncomingECIESx25519Tags () == 0);
	}
}

void CheckRouterEnvelope ()
{
	// The router N envelope is exactly 32-byte ephemeral key + garlic
	// payload + 16-byte Poly1305 tag. It must never gain the spec-1c 32-byte
	// flags section that Java's N decoder does not parse.
	Peer bob = MakePeer (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	const std::vector<uint8_t> body { 0x77, 0x66, 0x55 };
	auto msg = MakeDataMessage (body, 0x0E0E0001);
	auto wrapped = i2p::garlic::WrapECIESX25519MessageForRouter (msg, bob.destination->GetPublicKey ());
	assert (wrapped);
	const size_t total = wrapped->GetPayloadLength (); // includes the 4-byte garlic length
	assert (total > 4 + 32 + 16);
	const size_t len = total - 4;
	assert (bufbe32toh (wrapped->GetPayload ()) == len);
	const uint8_t * envelope = wrapped->GetPayload () + 4;
	const size_t innerLen = len - 32 - 16;

	// The block section is AEAD-protected by the Noise N handshake, so it can
	// only be inspected after mirroring the router-side receiver
	// (RouterIncomingRatchetSession::HandleNextMessage). Reading the
	// ciphertext as block headers would interpret pseudo-random length
	// fields.
	i2p::crypto::NoiseSymmetricState noise;
	i2p::crypto::InitNoiseNState (noise, bob.destination->GetPublicKey ());
	noise.MixHash (envelope, 32); // h = SHA256(h || aepk)
	uint8_t sharedSecret[32];
	assert (bob.destination->Decrypt (envelope, sharedSecret, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD));
	assert (noise.MixKey (sharedSecret)); // x25519(bsk, aepk)
	std::vector<uint8_t> inner (innerLen);
	assert (noise.Decrypt (envelope + 32, inner.data (), innerLen));

	size_t offset = 0;
	bool gotDateTime = false, gotGarlic = false, gotPadding = false;
	while (offset < innerLen)
	{
		assert (offset + 3 <= innerLen);
		const uint8_t type = inner[offset++];
		const uint16_t size = static_cast<uint16_t> ((inner[offset] << 8) | inner[offset + 1]);
		offset += 2;
		assert (offset + size <= innerLen);
		if (gotPadding) assert (false); // nothing may follow Padding
		if (type == i2p::garlic::eECIESx25519BlkDateTime)
		{
			assert (size == 4);
			gotDateTime = true;
		}
		else if (type == i2p::garlic::eECIESx25519BlkGalicClove)
		{
			assert (size == body.size () + 10);
			gotGarlic = true;
		}
		else if (type == i2p::garlic::eECIESx25519BlkPadding)
			gotPadding = true;
		else
			assert (false); // no flags/static or unknown block
		offset += size;
	}
	assert (offset == innerLen);
	assert (gotDateTime && gotGarlic);
	// The DateTime block must come first: a spec-1c style flags section in
	// front of it would shift every following block.
	assert (innerLen >= 1 && inner[0] == i2p::garlic::eECIESx25519BlkDateTime);
	OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret));
}

void CheckInboundTagClamp ()
{
	const CryptoKeyType type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	Peer peer = MakePeer (type);
	auto * destination = peer.destination.get ();
	destination->SetNumRatchetInboundTags (100000);
	assert (destination->GetNumRatchetInboundTags () == i2p::garlic::ECIESX25519_MAX_INBOUND_TAGS);
	destination->SetNumRatchetInboundTags (500);
	assert (destination->GetNumRatchetInboundTags () == i2p::garlic::ECIESX25519_MAX_INBOUND_TAGS);
	destination->SetNumRatchetInboundTags (-1);
	assert (destination->GetNumRatchetInboundTags () == 0);
	destination->SetNumRatchetInboundTags (24);
	assert (destination->GetNumRatchetInboundTags () == 24);
}

void CheckTypedSessionKeyRoutingAndCleanup ()
{
	const CryptoKeyType x25519 = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	const CryptoKeyType hybrid = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD;
	std::array<uint8_t, 32> staticKey { };
	staticKey.fill (0x7a);
	const i2p::garlic::RatchetSessionKey key4 (x25519, staticKey.data ());
	const i2p::garlic::RatchetSessionKey key6 (hybrid, staticKey.data ());
	assert (!(key4 == key6));
	assert (!key4.IsZero ());

	// No PQ provider is needed here: these sessions are map entries only,
	// so the second type exercises the PublicKey(EncType, bytes) identity
	// without running an ML-KEM handshake.
	TestDestination destination (x25519);
	destination.AddSupportedType (hybrid);

	auto expired4 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	expired4->SetRemoteStaticKey (x25519, staticKey.data ());
	destination.AddECIESx25519Session (key4, expired4);
	auto active6 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	active6->SetRemoteStaticKey (hybrid, staticKey.data ());
	destination.AddECIESx25519Session (key6, active6);
	assert (expired4->GetRemoteStaticKeyIdentity () == key4);
	assert (active6->GetRemoteStaticKeyIdentity () == key6);
	auto sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 2);
	assert (std::find (sessions.begin (), sessions.end (), expired4) != sessions.end ());
	assert (std::find (sessions.begin (), sessions.end (), active6) != sessions.end ());

	// Registration rejects a session whose recorded type/key differs
	// from the map identity.
	auto mismatch = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	mismatch->SetRemoteStaticKey (hybrid, staticKey.data ());
	destination.AddECIESx25519Session (key4, mismatch);
	sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 2);
	assert (std::find (sessions.begin (), sessions.end (), mismatch) == sessions.end ());
	assert (!expired4->IsTerminated () && !mismatch->IsTerminated ());

	const auto now = i2p::util::GetSecondsSinceEpoch ();
	active6->SetDestination (destination.GetIdentity ()->GetIdentHash ());
	i2p::garlic::RatchetSessionKeyTestAccess::MakeActive (*active6, now);
	destination.CleanupExpiredTags ();
	sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 1 && sessions.front () == active6);
	assert (expired4->IsTerminated () && !active6->IsTerminated ());

	// Routing lookup uses the full typed key. Prepare an active
	// X25519 session with the same bytes and confirm each destination
	// returns its own session.
	auto active4 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	active4->SetRemoteStaticKey (x25519, staticKey.data ());
	active4->SetDestination (destination.GetIdentity ()->GetIdentHash ());
	i2p::garlic::RatchetSessionKeyTestAccess::MakeActive (*active4, now);
	destination.AddECIESx25519Session (key4, active4);
	auto routing4 = std::make_shared<TestRoutingDestination> (destination.GetIdentity (), staticKey.data (), x25519);
	auto routing6 = std::make_shared<TestRoutingDestination> (destination.GetIdentity (), staticKey.data (), hybrid);
	assert (destination.GetRoutingSession (routing4, true) == active4);
	assert (destination.GetRoutingSession (routing6, true) == active6);
}

void CheckSessionReplacementAndStaleRemoval ()
{
	const CryptoKeyType x25519 = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	const CryptoKeyType hybrid = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD;
	std::array<uint8_t, 32> staticKey { };
	staticKey.fill (0x6c);
	const i2p::garlic::RatchetSessionKey key4 (x25519, staticKey.data ());
	const i2p::garlic::RatchetSessionKey key6 (hybrid, staticKey.data ());

	TestDestination destination (x25519);
	destination.AddSupportedType (hybrid);
	auto old4 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	old4->SetRemoteStaticKey (x25519, staticKey.data ());
	destination.AddECIESx25519Session (key4, old4);
	auto sibling6 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	sibling6->SetRemoteStaticKey (hybrid, staticKey.data ());
	destination.AddECIESx25519Session (key6, sibling6);

	// An aged session may be replaced for the same typed key; the
	// replacement must not disturb the other type with equal bytes.
	auto replacement4 = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	replacement4->SetRemoteStaticKey (x25519, staticKey.data ());
	destination.AddECIESx25519Session (key4, replacement4);
	assert (old4->IsTerminated ());
	assert (!replacement4->IsTerminated () && !sibling6->IsTerminated ());
	auto sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 2);
	assert (std::find (sessions.begin (), sessions.end (), replacement4) != sessions.end ());
	assert (std::find (sessions.begin (), sessions.end (), sibling6) != sessions.end ());

	// A delayed termination from the superseded session must not remove
	// or terminate its successor.
	destination.RemoveECIESx25519Session (key4, old4.get ());
	sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 2);
	assert (!replacement4->IsTerminated () && !sibling6->IsTerminated ());
	assert (std::find (sessions.begin (), sessions.end (), replacement4) != sessions.end ());

	destination.RemoveECIESx25519Session (key4, replacement4.get ());
	assert (replacement4->IsTerminated () && !sibling6->IsTerminated ());
	destination.RemoveECIESx25519Session (key4);
	sessions = destination.ECIESx25519Sessions ();
	assert (sessions.size () == 1 && sessions.front () == sibling6);
	destination.RemoveECIESx25519Session (key6);
	assert (sibling6->IsTerminated ());
	assert (destination.ECIESx25519Sessions ().empty ());
}

void CheckRemoteStaticKeySnapshot ()
{
	const CryptoKeyType x25519 = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	const CryptoKeyType hybrid = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD;
	std::array<uint8_t, 32> keyA { }, keyB { };
	keyA.fill (0x11);
	keyB.fill (0x22);
	const i2p::garlic::RatchetSessionKey keyX (x25519, keyA.data ());
	const i2p::garlic::RatchetSessionKey keyH (hybrid, keyB.data ());

	TestDestination destination (x25519);
	destination.AddSupportedType (hybrid);
	auto session = std::make_shared<ECIESX25519AEADRatchetSession> (&destination, false);
	session->SetRemoteStaticKey (x25519, keyA.data ());
	assert (session->GetRemoteStaticKeyIdentity () == keyX);
	assert (session->MatchesRemoteStaticKey (keyX));
	assert (!session->MatchesRemoteStaticKey (keyH));

	// The legacy getter now copies under the state lock into a thread-local
	// snapshot; later setter writes cannot mutate the returned bytes.
	const uint8_t * legacy = session->GetRemoteStaticKey ();
	assert (legacy && !std::memcmp (legacy, keyA.data (), keyA.size ()));
	session->SetRemoteStaticKey (hybrid, keyB.data ());
	assert (!std::memcmp (legacy, keyA.data (), keyA.size ()));
	assert (session->GetRemoteStaticKeyIdentity () == keyH);
	assert (session->MatchesRemoteStaticKey (keyH));
	assert (!session->MatchesRemoteStaticKey (keyX));

	const auto destinationHash = destination.GetIdentity ()->GetIdentHash ();
	assert (!session->GetDestinationIdentity ());
	assert (session->MatchOrSetDestination (destinationHash));
	const auto recorded = session->GetDestinationIdentity ();
	assert (recorded && *recorded == destinationHash);
	auto other = destinationHash;
	other ()[0] ^= 1;
	assert (!session->MatchOrSetDestination (other));
	const auto unchanged = session->GetDestinationIdentity ();
	assert (unchanged && *unchanged == destinationHash);

	std::atomic<bool> mismatch { false };

	// Deterministic two-thread phase: the writer publishes one complete
	// (type, key) pair and waits until the reader checked every accessor,
	// so each predicate is evaluated against a stable state.
	{
		constexpr int rounds = 64;
		std::atomic<int> published { 0 };
		std::atomic<int> checked { 0 };
		std::thread coordinatedWriter (
			[&]
			{
				for (int i = 0; i < rounds; ++i)
				{
					const bool useA = (i & 1) == 0;
					session->SetRemoteStaticKey (useA ? x25519 : hybrid, useA ? keyA.data () : keyB.data ());
					published.store (i + 1, std::memory_order_release);
					while (checked.load (std::memory_order_acquire) != i + 1) std::this_thread::yield ();
				}
			});
		std::thread coordinatedReader (
			[&]
			{
				for (int i = 0; i < rounds; ++i)
				{
					while (published.load (std::memory_order_acquire) != i + 1) std::this_thread::yield ();
					const bool useA = (i & 1) == 0;
					const auto & expected = useA ? keyX : keyH;
					const auto & rejected = useA ? keyH : keyX;
					const auto & expectedBytes = useA ? keyA : keyB;
					const auto identity = session->GetRemoteStaticKeyIdentity ();
					if (!(identity == expected) || session->MatchesRemoteStaticKey (rejected)
						|| !session->MatchesRemoteStaticKey (expected))
						mismatch.store (true, std::memory_order_relaxed);
					const uint8_t * snapshot = session->GetRemoteStaticKey ();
					if (!snapshot || std::memcmp (snapshot, expectedBytes.data (), expectedBytes.size ()) != 0)
						mismatch.store (true, std::memory_order_relaxed);
					checked.store (i + 1, std::memory_order_release);
				}
			});
		coordinatedWriter.join ();
		coordinatedReader.join ();
	}

	// Concurrent setter and snapshot readers must always observe one
	// complete (type, key) pair rather than a torn legacy read.
	std::atomic<bool> start { false };
	constexpr int iterations = 4096;
	std::thread writer (
		[&]
		{
			while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
			for (int i = 0; i < iterations; ++i)
			{
				if (i & 1)
					session->SetRemoteStaticKey (x25519, keyA.data ());
				else
					session->SetRemoteStaticKey (hybrid, keyB.data ());
			}
		});
	std::thread reader (
		[&]
		{
			while (!start.load (std::memory_order_acquire)) std::this_thread::yield ();
			for (int i = 0; i < iterations; ++i)
			{
				const auto identity = session->GetRemoteStaticKeyIdentity ();
				if (!(identity == keyX || identity == keyH)) mismatch.store (true, std::memory_order_relaxed);
				const uint8_t * snapshot = session->GetRemoteStaticKey ();
				const bool isA = snapshot && std::memcmp (snapshot, keyA.data (), keyA.size ()) == 0;
				const bool isB = snapshot && std::memcmp (snapshot, keyB.data (), keyB.size ()) == 0;
				if (!isA && !isB) mismatch.store (true, std::memory_order_relaxed);
				// One Matches*() call is locked as a unit. Two calls against
				// the two valid keys can legitimately straddle a transition,
				// so the deterministic phase above pins the exact predicate.
				(void)session->MatchesRemoteStaticKey (keyX);
			}
		});
	start.store (true, std::memory_order_release);
	writer.join ();
	reader.join ();
	assert (!mismatch.load (std::memory_order_relaxed));
}

void TagsetExhaustion (CryptoKeyType type)
{
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	const std::vector<uint8_t> body { 0x10, 0x20 };
	Establish (alice, bob, body);
	alice.destination->ClearReceived ();
	bob.destination->ClearReceived ();

	// Complete the handshake so Alice owns an established send tagset.
	auto nsr = bob.session->WrapSingleMessage (MakeDataMessage (body, 0x0A0A0001));
	assert (nsr);
	alice.destination->ProcessGarlicMessage (nsr);
	auto es = alice.session->WrapSingleMessage (MakeDataMessage (body, 0x0A0A0002));
	assert (es);
	bob.destination->ProcessGarlicMessage (es);
	assert (alice.session->IsReadyToSend ());
	assert (!alice.session->IsExhausted ());

	// The 16-bit tag space holds 65536 tags. One was already used by the
	// ES above, so exactly 65535 more can be sent. Exhaustion must mark
	// the session unusable for sending without removing or terminating it.
	int sent = 0;
	while (sent <= 0x10000)
	{
		auto message
			= alice.session->WrapSingleMessage (MakeDataMessage (body, 0x0B0B0000u + static_cast<uint32_t> (sent)));
		if (!message) break;
		sent++;
	}
	assert (sent == 0xFFFF);
	assert (alice.session->GetSendTagsetNextIndex () == 0x10000);
	assert (!alice.session->WrapSingleMessage (MakeDataMessage (body, 0x0C0C0001)));
	assert (alice.session->IsExhausted ());
	assert (!alice.session->IsReadyToSend ());
	assert (!alice.session->IsTerminated ());

	// The destination must hand out a fresh session for the next send
	// while
	// the exhausted object stays alive to receive delayed messages.
	auto replacement = alice.destination->GetRoutingSession (bob.routing, true);
	assert (replacement);
	assert (replacement != alice.session);

	bob.destination->ClearReceived ();
	alice.destination->ClearReceived ();
	const std::vector<uint8_t> late { 0x30, 0x40 };
	auto lateMessage = bob.session->WrapSingleMessage (MakeDataMessage (late, 0x0D0D0001));
	assert (lateMessage);
	alice.destination->ProcessGarlicMessage (lateMessage);
	assert (alice.destination->Received ().size () == 1);
	assert (alice.destination->Received ().back ().payload == late);
}

void CompleteExistingSession (Peer & alice, Peer & bob, uint32_t & msgID)
{
	Establish (alice, bob, { 0x30 });
	alice.destination->ClearReceived ();
	bob.destination->ClearReceived ();
	auto nsr = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x31 }, ++msgID));
	assert (nsr);
	alice.destination->ProcessGarlicMessage (nsr);
	assert (alice.destination->Received ().size () == 1);
	alice.destination->ClearReceived ();
	auto es = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x32 }, ++msgID));
	assert (es);
	bob.destination->ProcessGarlicMessage (es);
	assert (bob.destination->Received ().size () == 1);
	bob.destination->ClearReceived ();
}

void AppendNextKeyBlock (std::vector<uint8_t> & payload, uint8_t flag, uint16_t keyID, const uint8_t * key)
{
	const bool hasKey = flag & i2p::garlic::ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG;
	const uint16_t size = hasKey ? 35 : 3;
	payload.push_back (i2p::garlic::eECIESx25519BlkNextKey);
	payload.push_back (static_cast<uint8_t> (size >> 8));
	payload.push_back (static_cast<uint8_t> (size & 0xff));
	payload.push_back (flag);
	payload.push_back (static_cast<uint8_t> (keyID >> 8));
	payload.push_back (static_cast<uint8_t> (keyID & 0xff));
	if (hasKey) payload.insert (payload.end (), key, key + 32);
}

void CheckNextKeyPayloadBoundaries ()
{
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	using namespace i2p::garlic;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	uint32_t msgID = 0x61000000;
	CompleteExistingSession (alice, bob, msgID);
	auto current = Access::CurrentInbound (*bob.session);
	assert (current);
	// Only frame validation must reject these payloads, not the threshold.
	Access::SetConsumedTags (*current, ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
	std::array<uint8_t, 32> keyA { }, keyB { };
	std::memcpy (keyA.data (), alice.destination->GetPublicKey (), keyA.size ());
	for (size_t i = 0; i < keyB.size (); ++i) keyB[i] = static_cast<uint8_t> (0x71 + i);
	auto deliverRejected = [&] (const std::vector<uint8_t> & payload)
	{
		assert (!ValidateRatchetPayload (payload.data (), payload.size ()));
		const auto tagsBefore = bob.destination->GetNumIncomingECIESx25519Tags ();
		auto message = Access::WrapRawPayload (*alice.session, payload);
		assert (message);
		bob.destination->ProcessGarlicMessage (message);
		assert (bob.destination->Received ().empty ());
		assert (!Access::HasPendingInbound (*bob.session));
		assert (!Access::NextInbound (*bob.session));
		assert (Access::NextReceiveKeyID (*bob.session) == -1);
		assert (current->GetConsumedTags () == ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
		assert (bob.destination->GetNumIncomingECIESx25519Tags () == tagsBefore - 1);
	};

	std::vector<uint8_t> payload;
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 0, keyA.data ());
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 1, keyB.data ());
	deliverRejected (payload);

	payload.clear ();
	payload.push_back (eECIESx25519BlkNextKey);
	payload.push_back (0);
	payload.push_back (34);
	payload.push_back (ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG);
	payload.push_back (0);
	payload.push_back (0);
	payload.insert (payload.end (), keyA.begin (), keyA.begin () + 31);
	deliverRejected (payload);

	payload.clear ();
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 0, keyA.data ());
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 1, keyB.data ());
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG, 0, keyA.data ());
	deliverRejected (payload);

	// Positive control: a single well-framed forward key is accepted.
	payload.clear ();
	AppendNextKeyBlock (payload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 0, keyA.data ());
	assert (ValidateRatchetPayload (payload.data (), payload.size ()));
	const auto tagsBefore = bob.destination->GetNumIncomingECIESx25519Tags ();
	auto accepted = Access::WrapRawPayload (*alice.session, payload);
	assert (accepted);
	bob.destination->ProcessGarlicMessage (accepted);
	assert (Access::HasPendingInbound (*bob.session));
	auto pending = Access::NextInbound (*bob.session);
	assert (pending && pending->GetTagSetID () == 1);
	assert (Access::NextReceiveKeyID (*bob.session) == 0);
	assert (bob.destination->GetNumIncomingECIESx25519Tags () == tagsBefore - 1 + 320);
}

void CheckNextKeyRatchetStateMachine ()
{
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	using namespace i2p::garlic;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	uint32_t msgID = 0x62000000;
	CompleteExistingSession (alice, bob, msgID);
	auto current = Access::CurrentInbound (*bob.session);
	assert (current && current->GetTagSetID () == 0);
	assert (current->GetConsumedTags () == 1);
	assert (!Access::HasPendingInbound (*bob.session));
	const std::vector<uint8_t> body { 0x41 };

	// Alice announces forward key 0 before Bob has consumed enough tags.
	assert (Access::StartForwardNextKey (*alice.session));
	int earlyRejected = 0;
	while (current->GetConsumedTags () < ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY)
	{
		const auto consumedBefore = current->GetConsumedTags ();
		const auto tagsBefore = bob.destination->GetNumIncomingECIESx25519Tags ();
		auto message = alice.session->WrapSingleMessage (MakeDataMessage (body, ++msgID));
		assert (message);
		bob.destination->ProcessGarlicMessage (message);
		assert (bob.destination->Received ().back ().payload == body);
		bob.destination->ClearReceived ();
		assert (current->GetConsumedTags () == consumedBefore + 1);
		if (current->GetConsumedTags () < ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY)
		{
			assert (!Access::HasPendingInbound (*bob.session));
			assert (!Access::NextInbound (*bob.session));
			assert (Access::NextReceiveKeyID (*bob.session) == -1);
			assert (!Access::SendReverseKey (*bob.session));
			assert (bob.destination->GetNumIncomingECIESx25519Tags () == tagsBefore - 1);
			++earlyRejected;
		}
		else
		{
			assert (bob.destination->GetNumIncomingECIESx25519Tags () > tagsBefore);
		}
		assert (earlyRejected <= 200);
	}
	assert (current->GetConsumedTags () == ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
	assert (earlyRejected > 0);
	auto pending = Access::NextInbound (*bob.session);
	assert (pending && pending->GetTagSetID () == 1);
	assert (Access::HasPendingInbound (*bob.session));
	assert (Access::SendReverseKey (*bob.session));
	assert (Access::NextReceiveKeyID (*bob.session) == 0);
	assert (Access::CurrentInbound (*bob.session) == current);

	// A distinct second pending key is rejected without creating a tagset.
	std::array<uint8_t, 32> secondKey { };
	for (size_t i = 0; i < secondKey.size (); ++i) secondKey[i] = static_cast<uint8_t> (0xa1 + i);
	std::vector<uint8_t> secondPayload;
	AppendNextKeyBlock (secondPayload, ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG, 1, secondKey.data ());
	const auto tagsBeforeSecond = bob.destination->GetNumIncomingECIESx25519Tags ();
	auto second = Access::WrapRawPayload (*alice.session, secondPayload);
	assert (second);
	bob.destination->ProcessGarlicMessage (second);
	assert (bob.destination->Received ().empty ());
	assert (Access::NextInbound (*bob.session) == pending);
	assert (Access::CurrentInbound (*bob.session) == current);
	assert (Access::NextReceiveKeyID (*bob.session) == 0);
	assert (bob.destination->GetNumIncomingECIESx25519Tags () == tagsBeforeSecond - 1);

	// Prepare old-set messages before Alice switches on Bob's reverse key.
	auto oldAfterSwitch = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x51 }, ++msgID));
	auto oldAfterExpiry = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x52 }, ++msgID));
	assert (oldAfterSwitch && oldAfterExpiry);
	auto oldTagset = current;
	// Java 2.14.1 checks the retry count before incrementing. Only a
	// complete wrap uses one attempt, even if its packet is then lost.
	Access::NearReverseLimit (*bob.session);
	Access::SetSendTagsetExhausted (*bob.session, true);
	assert (!bob.session->WrapSingleMessage (MakeDataMessage ({ 0x5f }, ++msgID)));
	assert (Access::ReverseCount (*bob.session) == 127);
	Access::SetSendTagsetExhausted (*bob.session, false);
	auto reverse = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x60 }, ++msgID));
	assert (reverse);
	assert (Access::ReverseCount (*bob.session) == 128);
	assert (Access::SendReverseKey (*bob.session));
	assert (bob.session->WrapSingleMessage (MakeDataMessage ({ 0x62 }, ++msgID)));
	assert (Access::ReverseCount (*bob.session) == 129);
	assert (!Access::SendReverseKey (*bob.session));
	assert (Access::NextInbound (*bob.session) == pending);
	alice.destination->ProcessGarlicMessage (reverse);
	assert (alice.destination->Received ().back ().payload == std::vector<uint8_t> { 0x60 });
	alice.destination->ClearReceived ();
	assert (alice.session->GetSendTagsetID () == 1);

	// The first tag of the next set promotes it and shortens the old set.
	auto switched = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x61 }, ++msgID));
	assert (switched);
	bob.destination->ProcessGarlicMessage (switched);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x61 });
	bob.destination->ClearReceived ();
	assert (Access::CurrentInbound (*bob.session) == pending);
	assert (!Access::HasPendingInbound (*bob.session));
	assert (!Access::NextInbound (*bob.session));
	assert (pending->GetConsumedTags () == 1);
	const auto now = i2p::util::GetSecondsSinceEpoch ();
	assert (oldTagset->IsExpired (now + ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT + 1));
	assert (!oldTagset->IsExpired (now));
	assert (!Access::SendReverseKey (*bob.session));
	assert (Access::ReverseCount (*bob.session) == 0);

	// Out-of-order old-set tags still decrypt until the short expiry.
	const auto oldConsumedBefore = oldTagset->GetConsumedTags ();
	bob.destination->ProcessGarlicMessage (oldAfterSwitch);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x51 });
	bob.destination->ClearReceived ();
	assert (oldTagset->GetConsumedTags () == oldConsumedBefore + 1);

	// Expire and clean the old tags; the new current set keeps working.
	const auto beforeCleanup = bob.destination->GetNumIncomingECIESx25519Tags ();
	Access::SetTagsetExpiration (*oldTagset, now > 1 ? now - 1 : 0);
	bob.destination->CleanupExpiredTags ();
	const auto afterCleanup = bob.destination->GetNumIncomingECIESx25519Tags ();
	assert (afterCleanup < beforeCleanup);
	bob.destination->ProcessGarlicMessage (oldAfterExpiry);
	assert (bob.destination->Received ().empty ());
	auto afterExpiry = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x62 }, ++msgID));
	assert (afterExpiry);
	bob.destination->ProcessGarlicMessage (afterExpiry);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x62 });
}

void CheckNextKeyPendingReplacement (bool late = false)
{
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	using namespace i2p::garlic;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	uint32_t msgID = 0x64000000;
	CompleteExistingSession (alice, bob, msgID);
	auto current = Access::CurrentInbound (*bob.session);
	assert (current && current->GetTagSetID () == 0);
	Access::SetConsumedTags (*current, ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
	Access::SetNextInboundClock (*bob.session, 1000);

	// First forward key publishes pending tagset 1 at t=1000.
	auto oldSend = Access::SendTagset (*alice.session);
	assert (oldSend && oldSend->GetTagSetID () == 0);
	assert (Access::StartForwardNextKey (*alice.session));
	auto first = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x80 }, ++msgID));
	assert (first);
	bob.destination->ProcessGarlicMessage (first);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x80 });
	bob.destination->ClearReceived ();
	auto pending = Access::NextInbound (*bob.session);
	assert (pending && pending != current && pending->GetTagSetID () == 1);
	assert (Access::HasPendingInbound (*bob.session));
	assert (Access::NextReceiveKeyID (*bob.session) == 0);
	assert (Access::NextInboundReceiveTime (*bob.session) == 1000);

	// Build an old-pending-tag message from Bob's reverse key 0.
	auto reverse = bob.session->WrapSingleMessage (MakeDataMessage ({ 0x90 }, ++msgID));
	assert (reverse);
	alice.destination->ProcessGarlicMessage (reverse);
	assert (alice.destination->Received ().back ().payload == std::vector<uint8_t> { 0x90 });
	alice.destination->ClearReceived ();
	assert (alice.session->GetSendTagsetID () == 1);
	auto oldPendingMessage = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x91 }, ++msgID));
	assert (oldPendingMessage);
	auto id1 = Access::SwapSendTagset (*alice.session, oldSend);
	assert (id1 && id1->GetTagSetID () == 1);
	assert (alice.session->GetSendTagsetID () == 0);

	// Alice announces forward key 1 on the old send split.
	assert (Access::StartForwardNextKey (*alice.session));
	auto deliverRejected = [&] (uint64_t clockSeconds, uint8_t body, uint64_t expectedTime)
	{
		Access::SetNextInboundClock (*bob.session, clockSeconds);
		const auto tagsBefore = bob.destination->GetNumIncomingECIESx25519Tags ();
		auto message = alice.session->WrapSingleMessage (MakeDataMessage ({ body }, ++msgID));
		assert (message);
		bob.destination->ProcessGarlicMessage (message);
		assert (bob.destination->Received ().size () == 1);
		assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { body });
		bob.destination->ClearReceived ();
		assert (Access::NextInbound (*bob.session) == pending);
		assert (Access::CurrentInbound (*bob.session) == current);
		assert (Access::HasPendingInbound (*bob.session));
		assert (Access::NextReceiveKeyID (*bob.session) == 0);
		assert (Access::NextInboundReceiveTime (*bob.session) == expectedTime);
		assert (bob.destination->GetNumIncomingECIESx25519Tags () == tagsBefore - 1);
	};

	// Missing timestamp, same second and exactly 30 s are rejected.
	Access::SetNextInboundReceiveTime (*bob.session, 0);
	deliverRejected (5000, 0x81, 0);
	Access::SetNextInboundReceiveTime (*bob.session, 1000);
	deliverRejected (1000, 0x82, 1000);
	deliverRejected (1030, 0x83, 1000);

	// At t=1031 the stale pending set is replaced after validation.
	Access::SetNextInboundClock (*bob.session, 1031);
	const auto wallBefore = i2p::util::GetSecondsSinceEpoch ();
	const auto tagsBeforeReplace = bob.destination->GetNumIncomingECIESx25519Tags ();
	auto replacement = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x84 }, ++msgID));
	assert (replacement);
	bob.destination->ProcessGarlicMessage (replacement);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x84 });
	bob.destination->ClearReceived ();
	auto newPending = Access::NextInbound (*bob.session);
	assert (newPending && newPending != pending && newPending->GetTagSetID () == 2);
	assert (Access::HasPendingInbound (*bob.session));
	assert (Access::NextReceiveKeyID (*bob.session) == 1);
	assert (Access::NextInboundReceiveTime (*bob.session) == 1031);
	assert (Access::CurrentInbound (*bob.session) == current);
	const auto wallAfter = i2p::util::GetSecondsSinceEpoch ();
	assert (pending->IsExpired (wallAfter + ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT + 1));
	assert (!pending->IsExpired (wallBefore));
	assert (bob.destination->GetNumIncomingECIESx25519Tags () > tagsBeforeReplace);

	// Deliver the first old-pending tag on either side of promotion.
	// Its payload remains valid throughout the reordering window.
	auto deliverOld = [&]
	{
		const auto oldConsumed = pending->GetConsumedTags ();
		bob.destination->ProcessGarlicMessage (oldPendingMessage);
		assert (bob.destination->Received ().size () == 1);
		assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x91 });
		bob.destination->ClearReceived ();
		assert (Access::NextReceiveKeyID (*bob.session) == 1);
		assert (pending->GetConsumedTags () == oldConsumed + 1);
	};
	if (!late)
	{
		deliverOld ();
		assert (Access::CurrentInbound (*bob.session) == current);
		assert (Access::NextInbound (*bob.session) == newPending);
		assert (Access::HasPendingInbound (*bob.session));
		assert (Access::NextInboundReceiveTime (*bob.session) == 1031);
	}

	// A reverse key for key 1 leads Alice to the matching send split.
	auto reverse2 = bob.session->WrapSingleMessage (MakeDataMessage ({ 0xa0 }, ++msgID));
	assert (reverse2);
	alice.destination->ProcessGarlicMessage (reverse2);
	assert (alice.destination->Received ().back ().payload == std::vector<uint8_t> { 0xa0 });
	alice.destination->ClearReceived ();
	assert (alice.session->GetSendTagsetID () == 2);

	// First new tag promotes the pending set and clears timestamp.
	auto promotedMessage = alice.session->WrapSingleMessage (MakeDataMessage ({ 0xb0 }, ++msgID));
	assert (promotedMessage);
	bob.destination->ProcessGarlicMessage (promotedMessage);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0xb0 });
	bob.destination->ClearReceived ();
	if (late) deliverOld ();
	assert (Access::CurrentInbound (*bob.session) == newPending);
	assert (!newPending->IsExpired (wallAfter + ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT + 1));
	assert (!Access::HasPendingInbound (*bob.session));
	assert (!Access::NextInbound (*bob.session));
	assert (Access::NextInboundReceiveTime (*bob.session) == 0);
	assert (!Access::SendReverseKey (*bob.session));

	auto createPending = [&] (Peer & a, Peer & b)
	{
		a = MakePeer (type);
		b = MakePeer (type);
		uint32_t id = 0x65000000;
		CompleteExistingSession (a, b, id);
		auto active = Access::CurrentInbound (*b.session);
		assert (active);
		Access::SetConsumedTags (*active, ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
		Access::SetNextInboundClock (*b.session, 2000);
		assert (Access::StartForwardNextKey (*a.session));
		auto message = a.session->WrapSingleMessage (MakeDataMessage ({ 0x70 }, ++id));
		assert (message);
		b.destination->ProcessGarlicMessage (message);
		assert (Access::HasPendingInbound (*b.session));
		assert (Access::NextInboundReceiveTime (*b.session) == 2000);
	};

	// Inbound state reset and termination clear the timestamp.
	{
		Peer resetAlice, resetBob;
		createPending (resetAlice, resetBob);
		Access::ResetInboundState (*resetBob.session);
		assert (!Access::HasPendingInbound (*resetBob.session));
		assert (!Access::NextInbound (*resetBob.session));
		assert (!Access::CurrentInbound (*resetBob.session));
		assert (Access::NextReceiveKeyID (*resetBob.session) == -1);
		assert (Access::NextInboundReceiveTime (*resetBob.session) == 0);
		assert (!Access::SendReverseKey (*resetBob.session));
	}
	{
		Peer terminateAlice, terminateBob;
		createPending (terminateAlice, terminateBob);
		terminateBob.session->Terminate ();
		assert (terminateBob.session->IsTerminated ());
		assert (Access::NextInboundReceiveTime (*terminateBob.session) == 0);
		assert (!terminateBob.session->IsReadyToSend () && !terminateBob.session->IsResponseRequired ());
		assert (!terminateBob.session->WrapSingleMessage (MakeDataMessage ({ 0x90 }, ++msgID)));
	}
}

void CheckNextKeyStopRestartCleanup ()
{
	using Access = i2p::garlic::RatchetSessionKeyTestAccess;
	using namespace i2p::garlic;
	const auto type = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
	Peer alice = MakePeer (type);
	Peer bob = MakePeer (type);
	uint32_t msgID = 0x63000000;
	CompleteExistingSession (alice, bob, msgID);
	auto current = Access::CurrentInbound (*bob.session);
	assert (current);
	Access::SetConsumedTags (*current, ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY);
	assert (Access::StartForwardNextKey (*alice.session));
	auto message = alice.session->WrapSingleMessage (MakeDataMessage ({ 0x71 }, ++msgID));
	assert (message);
	bob.destination->ProcessGarlicMessage (message);
	assert (bob.destination->Received ().back ().payload == std::vector<uint8_t> { 0x71 });
	auto pending = Access::NextInbound (*bob.session);
	assert (pending && pending != current);
	const auto currentWeak = Access::CurrentInboundWeak (*bob.session);
	const auto pendingWeak = Access::NextInboundWeak (*bob.session);
	assert (!currentWeak.expired () && !pendingWeak.expired ());
	current.reset ();
	pending.reset ();

	// Termination and expired-tag cleanup release both inbound sets.
	std::weak_ptr<ECIESX25519AEADRatchetSession> oldSession = bob.session;
	bob.session->Terminate ();
	assert (bob.session->IsTerminated ());
	bob.destination->CleanupExpiredTags ();
	assert (bob.destination->GetNumIncomingECIESx25519Tags () == 0);
	assert (currentWeak.expired ());
	assert (pendingWeak.expired ());

	// Destination stop/cleanup drops the session map and owner state,
	// and a restarted session can be created on the same destination.
	bob.destination->CleanUp ();
	assert (bob.destination->ECIESx25519Sessions ().empty ());
	assert (bob.destination->GetNumIncomingECIESx25519Tags () == 0);
	bob.session.reset ();
	assert (oldSession.expired ());
	auto restarted = bob.destination->GetRoutingSession (alice.routing, true);
	assert (restarted);
	assert (!restarted->IsTerminated ());
	auto wrapped = restarted->WrapSingleMessage (MakeDataMessage ({ 0x72 }, ++msgID));
	assert (wrapped);
}
}

int main ()
{
	CheckHandshakePayloadValidation ();
	CheckRouterEnvelope ();
	CheckInboundTagClamp ();
	CheckTypedSessionKeyRoutingAndCleanup ();
	CheckSessionReplacementAndStaleRemoval ();
	CheckRemoteStaticKeySnapshot ();
	CheckReplyDeliveryLifetime ();
	CheckHandshakeTagPressure ();
	CheckHandshakeLeaseSet ();
	CheckAckObligationTimeout ();
	CheckAckCommitTransaction ();
	CheckTagCleanupContracts ();
	CheckNextKeyPayloadBoundaries ();
	CheckNextKeyRatchetStateMachine ();
	CheckNextKeyPendingReplacement ();
	CheckNextKeyPendingReplacement (true);
	CheckNextKeyStopRestartCleanup ();

	InteropLoop (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, "ECIES-X25519");
	TagsetExhaustion (i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
	// A missing algorithm is missing coverage, not a passing check. Report
	// the omission with its own wording: a "skip:" line followed by exit 0
	// reads exactly like the registered SKIP_RETURN_CODE 77 stub, and the
	// final banner below must not claim that every check ran.
	bool pqChecksOmitted = false;
#if OPENSSL_PQ
	if (i2p::crypto::IsMLKEMSupported (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD))
	{
		InteropLoop (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD, "ECIES-MLKEM768-X25519");
		TagsetExhaustion (i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD);
	}
	else
	{
		std::printf ("note: ML-KEM-768 is unavailable in this OpenSSL; the hybrid "
					 "session checks were not exercised\n");
		pqChecksOmitted = true;
	}
#else
	// Built without provider PQ support: the hybrid variant is absent from
	// this run as well, and the final banner says so.
	pqChecksOmitted = true;
#endif
	if (pqChecksOmitted)
		std::printf ("ECIES-X25519-AEAD-Ratchet session checks passed without the ML-KEM-768 variant\n");
	else
		std::printf ("all ECIES-X25519-AEAD-Ratchet session checks passed\n");
	return 0;
}

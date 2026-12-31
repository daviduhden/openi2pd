/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ECIESX25519AEADRatchetSession.
 *
 * Implements the ECIES-X25519 AEAD ratchet (Noise IK) for garlic
 * sessions: new-session and reply handshakes, optional ML-KEM hybrid
 * key exchange, session-tag and symmetric-key ratchets with 16-bit
 * indices, acknowledgements and ratchet rotation. Handshakes are
 * trial-authenticated before any state is committed, and all-zero
 * X25519 outputs, timestamp deviations, replays and oversized tag/ACK
 * sets are rejected.
 *
 */

#include <string.h>
#include <algorithm>
#include <limits>
#include <memory>
#include "Log.h"
#include "Modern.h"
#include "util.h"
#include "Crypto.h"
#include "PostQuantum.h"
#include "Elligator.h"
#include "Tag.h"
#include "I2PEndian.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "Transports.h"
#include "ECIESX25519AEADRatchetSession.h"

namespace i2p
{
namespace garlic
{
	namespace
	{
		// X25519 accepts low-order points and returns an all-zero shared
		// secret. Such a value is known to everybody, so it must never enter
		// the Noise chain key of an authenticated session.
		bool IsZeroBuf (const uint8_t * buf, size_t len)
		{
			uint8_t acc = 0;
			for (size_t i = 0; i < len; i++) acc |= buf[i];
			return acc == 0;
		}

		bool AgreeNonZero (i2p::crypto::X25519Keys & keys, const uint8_t * pub, uint8_t * sharedSecret)
		{
			return keys.Agree (pub, sharedSecret) && !IsZeroBuf (sharedSecret, 32);
		}
	}

	bool RatchetTagSet::DHInitialize (const uint8_t * rootKey, const uint8_t * k)
	{
		// DH_INITIALIZE(rootKey, k)
		uint8_t keydata[64], tagKeys[64];
		i2p::modern::ScopeExit cleanseKeydata (
			[&]
			{
				OPENSSL_cleanse (keydata, sizeof (keydata));
				OPENSSL_cleanse (tagKeys, sizeof (tagKeys));
			});
		if (!i2p::crypto::HKDF (rootKey, k, 32, "KDFDHRatchetStep", keydata)
			|| !i2p::crypto::HKDF (keydata + 32, nullptr, 0, "TagAndKeyGenKeys", tagKeys))
			return false;
		memcpy (m_NextRootKey, keydata, 32); // nextRootKey = keydata[0:31]
		memcpy (m_SessionTagKeyData, tagKeys, sizeof (tagKeys));
		// [sessTag_ck, symmKey_ck] = HKDF(keydata[32:63], ZEROLEN,
		// "TagAndKeyGenKeys", 64)
		memcpy (m_SymmKeyCK, (const uint8_t *)m_SessionTagKeyData + 32, 32);
		m_NextSymmKeyIndex = 0;
		return true;
	}

	bool RatchetTagSet::NextSessionTagRatchet ()
	{
		uint8_t tagKeys[64];
		auto cleanse = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (tagKeys, sizeof (tagKeys)); });
		if (!i2p::crypto::HKDF (m_SessionTagKeyData, nullptr, 0, "STInitialization", tagKeys)) return false;
		memcpy (m_SessionTagKeyData, tagKeys, sizeof (tagKeys));
		memcpy (m_SessTagConstant, (const uint8_t *)m_SessionTagKeyData + 32, 32); // SESSTAG_CONSTANT = keydata[32:63]
		m_NextIndex = 0;
		return true;
	}

	uint64_t RatchetTagSet::GetNextSessionTag (i2p::crypto::HKDFContext & hkdfCtx)
	{
		PreparedSessionTag prepared;
		if (!PrepareNextSessionTag (hkdfCtx, prepared)) return 0;
		const auto tag = prepared.keyData.GetLL ()[4];
		CommitNextSessionTag (prepared);
		return tag;
	}

	bool RatchetTagSet::PrepareNextSessionTag (i2p::crypto::HKDFContext & hkdfCtx, PreparedSessionTag & prepared) const
	{
		// Java RatchetTagSet.consumeNext(): _lastTag starts at -1 and accepts
		// the full 16-bit index space 0..65535, then refuses the next call.
		// Check before advancing so index 0xFFFF is emitted exactly once.
		if (m_NextIndex > 0xFFFF)
		{
			LogPrint (eLogError, "Garlic: Tagset ", GetTagSetID (), " is empty");
			return false;
		}
		if (!hkdfCtx (m_SessionTagKeyData, m_SessTagConstant, 32, "SessionTagKeyGen", prepared.keyData)) return false;
		prepared.index = m_NextIndex;
		return true;
	}

	void RatchetTagSet::CommitNextSessionTag (const PreparedSessionTag & prepared) noexcept
	{
		memcpy (m_SessionTagKeyData, prepared.keyData, 64);
		m_NextIndex = prepared.index + 1;
	}

	bool RatchetTagSet::GetSymmKey (int index, uint8_t * key)
	{
		return GetSymmKeyImpl (index, key, nullptr);
	}

	bool RatchetTagSet::GetSymmKeyImpl (int index, uint8_t * key, KeyCheckpointHook checkpoint)
	{
		// m_SymmKeyMutex is a leaf lock: destination cleanup may prune cached
		// keys from another thread, while callers hold the session state lock.
		// The test checkpoint hook runs under the lock and must not re-enter.
		std::lock_guard<std::mutex> lock (m_SymmKeyMutex);
		if (!key) return false;
		// A tagset can never index beyond the 16-bit message number space.
		if (index < 0 || index > 0xFFFF)
		{
			LogPrint (eLogError, "Garlic: Symmetric key index ", index, " is out of range");
			return false;
		}
		if (index >= m_NextSymmKeyIndex)
		{
			// Derivation and cache allocation form one transaction. An
			// exception must not advance the chain without its index.
			std::array<uint8_t, 64> chain { };
			SymmKeyCache pending;
			i2p::modern::ScopeExit cleansePending (
				[&] ()
				{
					OPENSSL_cleanse (chain.data (), chain.size ());
					for (auto & entry : pending) entry.second.Wipe ();
				});
			auto nextIndex = m_NextSymmKeyIndex;
			auto num = index + 1 - nextIndex;
			if (!nextIndex)
			{
				if (checkpoint) checkpoint (KeyCheckpoint::Derive);
				if (!i2p::crypto::HKDF (m_SymmKeyCK, nullptr, 0, "SymmetricRatchet", chain.data ())) return false;
				nextIndex = 1;
				num--;
			}
			else
				memcpy (chain.data (), m_CurrentSymmKeyCK, chain.size ());
			for (int i = 0; i < num; i++)
			{
				if (checkpoint) checkpoint (KeyCheckpoint::Derive);
				if (!i2p::crypto::HKDF (chain.data (), nullptr, 0, "SymmetricRatchet", chain.data ())) return false;
				if (i < num - 1)
				{
					if (checkpoint) checkpoint (KeyCheckpoint::CacheNode);
					pending.emplace (nextIndex + i, chain.data () + 32);
				}
			}
			if (!pending.empty ())
			{
				if (checkpoint) checkpoint (KeyCheckpoint::CacheReserve);
				m_ItermediateSymmKeys.reserve (m_ItermediateSymmKeys.size () + pending.size ());
				// Equal allocators, sufficient buckets and nonthrowing integer
				// predicates make this node transfer allocation-free.
				m_ItermediateSymmKeys.merge (pending);
			}
			memcpy (m_CurrentSymmKeyCK, chain.data (), chain.size ());
			m_NextSymmKeyIndex = nextIndex + num;
			memcpy (key, chain.data () + 32, 32);
			return true;
		}
		auto it = m_ItermediateSymmKeys.find (index);
		if (it != m_ItermediateSymmKeys.end ())
		{
			memcpy (key, it->second, 32);
			m_ItermediateSymmKeys.erase (it);
			return true;
		}
		LogPrint (eLogError, "Garlic: Missing symmetric key for index ", index);
		return false;
	}

	void RatchetTagSet::DeleteSymmKey (int index)
	{
		std::lock_guard<std::mutex> lock (m_SymmKeyMutex);
		m_ItermediateSymmKeys.erase (index);
	}

	ReceiveRatchetTagSet::ReceiveRatchetTagSet (std::shared_ptr<ECIESX25519AEADRatchetSession> session, bool isNS)
		: m_Session (session)
		, m_IsNS (isNS)
	{
	}

	ReceiveRatchetTagSet::~ReceiveRatchetTagSet ()
	{
		if (m_IsNS && m_Session) m_Session->CleanupReceiveNSRKeys ();
	}

	void ReceiveRatchetTagSet::Expire ()
	{
		ExpireAfter (static_cast<uint64_t> (ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT));
	}

	void ReceiveRatchetTagSet::ExpireAfter (uint64_t timeoutSeconds)
	{
		const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
		const uint64_t expiration = timeoutSeconds > std::numeric_limits<uint64_t>::max () - now
			? std::numeric_limits<uint64_t>::max ()
			: now + timeoutSeconds;
		uint64_t current = m_ExpirationTimestamp.load (std::memory_order_acquire);
		while (current == 0 || expiration < current)
		{
			if (m_ExpirationTimestamp.compare_exchange_weak (
					current, expiration, std::memory_order_acq_rel, std::memory_order_acquire))
				break;
		}
	}

	bool ReceiveRatchetTagSet::IsExpired (uint64_t ts) const
	{
		const auto expiration = m_ExpirationTimestamp.load (std::memory_order_acquire);
		return expiration && ts > expiration;
	}

	bool ReceiveRatchetTagSet::IsIndexExpired (int index) const
	{
		return index < m_TrimBehindIndex.load (std::memory_order_acquire);
	}

	bool ReceiveRatchetTagSet::HandleNextMessage (uint8_t * buf, size_t len, int index)
	{
		auto session = GetSession ();
		if (!session) return false;
		return session->HandleNextMessage (buf, len, shared_from_this (), index);
	}

	bool ReceiveRatchetTagSet::IsSessionTerminated () const
	{
		return !m_Session || m_Session->IsTerminated ();
	}

	SymmetricKeyTagSet::SymmetricKeyTagSet (
		GarlicDestination * destination, const uint8_t * key, const std::shared_ptr<const void> & run)
		: ReceiveRatchetTagSet (nullptr)
		, m_Reply (run)
	{
		m_OwnerAuthority.Attach (destination);
		memcpy (m_Key, key, 32);
		Expire ();
	}

	bool SymmetricKeyTagSet::HandleNextMessage (uint8_t * buf, size_t len, int /* index */)
	{
		if (!buf || len < 24) return false;
		uint8_t nonce[12];
		memset (nonce, 0, 12); // n = 0
		size_t offset = 8; // first 8 bytes is reply tag used as AD
		len -= 16; // poly1305
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				buf + offset, len - offset, buf, 8, m_Key, nonce, buf + offset, len - offset, false)) // decrypt
		{
			LogPrint (eLogWarning, "Garlic: Symmetric key tagset AEAD decryption failed");
			return false;
		}
		// we assume 1 I2NP block with delivery type local
		if (offset + 3 > len)
		{
			LogPrint (eLogWarning, "Garlic: Symmetric key tagset is too short ", len);
			return false;
		}
		if (buf[offset] != eECIESx25519BlkGalicClove)
		{
			LogPrint (eLogWarning, "Garlic: Symmetric key tagset unexpected block ", (int)buf[offset]);
			return false;
		}
		offset++;
		auto size = bufbe16toh (buf + offset);
		offset += 2;
		if (offset + size > len)
		{
			LogPrint (eLogWarning, "Garlic: Symmetric key tagset block is too long ", size);
			return false;
		}
		if (auto owner = m_OwnerAuthority.GetOwner (); owner && m_Reply.IsCurrent (*owner.get ()))
			owner->HandleECIESx25519GarlicClove (buf + offset, size, nullptr);
		return true;
	}

	ECIESX25519AEADRatchetSession::ECIESX25519AEADRatchetSession (GarlicDestination * owner, bool attachLeaseSetNS)
		: GarlicRoutingSession (owner, true)
		, m_RemoteStaticKeyType (0)
	{
		if (!attachLeaseSetNS) SetLeaseSetUpdateStatus (eLeaseSetUpToDate);
	}

	ECIESX25519AEADRatchetSession::~ECIESX25519AEADRatchetSession ()
	{
		OPENSSL_cleanse (m_RemoteStaticKey, sizeof (m_RemoteStaticKey));
		OPENSSL_cleanse (m_Aepk, sizeof (m_Aepk));
		OPENSSL_cleanse (m_NSRH, sizeof (m_NSRH));
		OPENSSL_cleanse (m_NSRPostNSCK, sizeof (m_NSRPostNSCK));
	}

	void ECIESX25519AEADRatchetSession::CreateNonce (uint64_t seqn, uint8_t * nonce)
	{
		memset (nonce, 0, 4);
		htole64buf (nonce + 4, seqn);
	}

	bool ECIESX25519AEADRatchetSession::GenerateEphemeralKeysAndEncode (uint8_t * buf)
	{
		bool ineligible = false;
		while (!ineligible)
		{
			m_EphemeralKeys = i2p::transport::transports.GetNextX25519KeysPair ();
			if (!m_EphemeralKeys) return false;
			ineligible = m_EphemeralKeys->IsElligatorIneligible ();
			if (!ineligible) // we haven't tried it yet
			{
				if (i2p::crypto::GetElligator ()->Encode (m_EphemeralKeys->GetPublicKey (), buf))
					return true; // success
				// otherwise return back
				m_EphemeralKeys->SetElligatorIneligible ();
				i2p::transport::transports.ReuseX25519KeysPair (std::move (m_EphemeralKeys));
			}
			else
				i2p::transport::transports.ReuseX25519KeysPair (std::move (m_EphemeralKeys));
		}
		// we still didn't find elligator eligible pair
		for (int i = 0; i < 25; i++)
		{
			// create new
			m_EphemeralKeys = std::make_shared<i2p::crypto::X25519Keys> ();
			if (!m_EphemeralKeys->GenerateKeys ()) continue; // provider failure: retry, never encode a zero key
			if (i2p::crypto::GetElligator ()->Encode (m_EphemeralKeys->GetPublicKey (), buf))
				return true; // success
			else
			{
				// let NTCP2 use it
				m_EphemeralKeys->SetElligatorIneligible ();
				i2p::transport::transports.ReuseX25519KeysPair (std::move (m_EphemeralKeys));
			}
		}
		LogPrint (eLogError, "Garlic: Can't generate elligator eligible x25519 keys");
		// Every attempted pair has been returned to the transport pool, so
		// the member must not keep pointing at one of them: the pool may hand
		// that object to another handshake, which would replace its key
		// material under this session.
		m_EphemeralKeys = nullptr;
		return false;
	}

	bool ECIESX25519AEADRatchetSession::InitNewSessionTagset (
		std::shared_ptr<RatchetTagSet> tagsetNsr, const uint8_t * chainKey) const
	{
		uint8_t tagsetKey[32];
		i2p::modern::ScopeExit cleanseTagsetKey ([&tagsetKey] () { OPENSSL_cleanse (tagsetKey, sizeof (tagsetKey)); });
		return i2p::crypto::HKDF (chainKey, nullptr, 0, "SessionReplyTags", tagsetKey, 32)
			&& tagsetNsr->DHInitialize (chainKey, tagsetKey) && tagsetNsr->NextSessionTagRatchet ();
	}

	bool ECIESX25519AEADRatchetSession::MessageConfirmed (uint32_t msgID)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		// ACK (0, 0) identifies the first ES message. Only an established
		// session can use it, never a handshake still awaiting its NSR.
		auto ret = m_State == eSessionStateEstablished && IsLeaseSetNonConfirmed ()
			&& ConfirmLeaseSetSubmission (msgID);
		if (m_AckRequestMsgID && m_AckRequestMsgID == msgID)
		{
			m_AckRequestMsgID = 0;
			m_AckRequestNumAttempts = 0;
			ret = true;
		}
		uint32_t deliveryToken = 0;
		auto delivery = m_DeliveryAcks.find (msgID);
		if (delivery != m_DeliveryAcks.end ())
		{
			const auto & entry = delivery->second;
			if (!entry.expires || i2p::util::GetMonotonicMilliseconds () < entry.expires)
			{
				deliveryToken = entry.token;
				ret = true;
			}
			m_DeliveryAcks.erase (delivery);
		}
		if (deliveryToken)
			if (auto owner = GetOwner ()) owner->HandleDeliveryStatusAcknowledgement (deliveryToken);
		return ret;
	}

	void ECIESX25519AEADRatchetSession::CancelDeliveryAcknowledgement (uint32_t token)
	{
		if (!token) return;
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		std::erase_if (m_DeliveryAcks, [token] (const auto & entry) { return entry.second.token == token; });
		if (m_NewSessionDelivery.token == token) m_NewSessionDelivery = { };
		size_t write = 0;
		for (size_t i = 0; i < m_NSRDeliveryCount; ++i)
		{
			if (m_NSRDeliveries[i].token == token) continue;
			if (write != i) m_NSRDeliveries[write] = m_NSRDeliveries[i];
			++write;
		}
		for (size_t i = write; i < m_NSRDeliveryCount; ++i) m_NSRDeliveries[i] = { };
		m_NSRDeliveryCount = write;
	}

	void ECIESX25519AEADRatchetSession::PruneDeliveryAcks (uint64_t monotonicMs)
	{
		std::erase_if (m_DeliveryAcks,
			[monotonicMs] (const auto & entry) { return entry.second.expires && monotonicMs >= entry.second.expires; });
		if (m_NewSessionDelivery.expires && monotonicMs >= m_NewSessionDelivery.expires) m_NewSessionDelivery = { };
		size_t write = 0;
		for (size_t i = 0; i < m_NSRDeliveryCount; ++i)
		{
			if (m_NSRDeliveries[i].expires && monotonicMs >= m_NSRDeliveries[i].expires) continue;
			if (write != i) m_NSRDeliveries[write] = m_NSRDeliveries[i];
			++write;
		}
		for (size_t i = write; i < m_NSRDeliveryCount; ++i) m_NSRDeliveries[i] = { };
		m_NSRDeliveryCount = write;
	}

	bool ECIESX25519AEADRatchetSession::HasDeliveryToken (uint32_t token) const
	{
		// Called under m_StateMutex after pruning. Cancellation identifies
		// the delivery by token across all three correlation tables.
		if (m_NewSessionDelivery.token == token) return true;
		for (size_t i = 0; i < m_NSRDeliveryCount; ++i)
			if (m_NSRDeliveries[i].token == token) return true;
		return std::any_of (m_DeliveryAcks.begin (), m_DeliveryAcks.end (),
			[token] (const auto & entry) { return entry.second.token == token; });
	}

	bool ECIESX25519AEADRatchetSession::ReserveDeliveryAck (uint32_t ackId, uint32_t token, uint64_t timeoutMs)
	{
		if (!token) return false;
		const uint64_t now = i2p::util::GetMonotonicMilliseconds ();
		PruneDeliveryAcks (now);
		if (m_DeliveryAcks.contains (ackId) || HasDeliveryToken (token)) return false;
		if (m_DeliveryAcks.size () >= ECIESX25519_MAX_PENDING_DELIVERY_ACKS) return false;
		if (!timeoutMs) timeoutMs = ECIESX25519_DEFAULT_DELIVERY_TIMEOUT_MS;
		if (timeoutMs < 1000) timeoutMs = 1000;
		if (timeoutMs > 120000) timeoutMs = 120000;
		const uint64_t expiry = now > std::numeric_limits<uint64_t>::max () - timeoutMs
			? std::numeric_limits<uint64_t>::max ()
			: now + timeoutMs;
		try
		{
			m_DeliveryAcks.emplace (ackId, PendingDeliveryAck { token, expiry });
		}
		catch (...)
		{
			return false;
		}
		return true;
	}

	void ECIESX25519AEADRatchetSession::EraseDeliveryAck (uint32_t ackId, uint32_t token)
	{
		auto it = m_DeliveryAcks.find (ackId);
		if (it != m_DeliveryAcks.end () && it->second.token == token) m_DeliveryAcks.erase (it);
	}

	bool ECIESX25519AEADRatchetSession::ReserveSessionDelivery (int sessionState, uint32_t token, uint64_t timeoutMs)
	{
		if (!token) return false;
		const uint64_t now = i2p::util::GetMonotonicMilliseconds ();
		PruneDeliveryAcks (now);
		if (HasDeliveryToken (token)) return false;
		if (!timeoutMs) timeoutMs = ECIESX25519_DEFAULT_DELIVERY_TIMEOUT_MS;
		if (timeoutMs < 1000) timeoutMs = 1000;
		if (timeoutMs > 120000) timeoutMs = 120000;
		const uint64_t expiry = now > std::numeric_limits<uint64_t>::max () - timeoutMs
			? std::numeric_limits<uint64_t>::max ()
			: now + timeoutMs;
		if (sessionState == eSessionStateNew)
		{
			if (m_NewSessionDelivery.token) return false;
			m_NewSessionDelivery = { token, expiry };
			return true;
		}
		if (sessionState == eSessionStateNewSessionReceived || sessionState == eSessionStateNewSessionReplySent)
		{
			if (m_NSRDeliveryCount >= m_NSRDeliveries.size ()) return false;
			m_NSRDeliveries[m_NSRDeliveryCount++] = { token, expiry, {} };
			return true;
		}
		return false;
	}

	void ECIESX25519AEADRatchetSession::RollbackSessionDelivery (int sessionState, uint32_t token)
	{
		if (!token) return;
		if (sessionState == eSessionStateNew)
		{
			if (m_NewSessionDelivery.token == token) m_NewSessionDelivery = { };
			return;
		}
		if (sessionState == eSessionStateNewSessionReceived || sessionState == eSessionStateNewSessionReplySent)
		{
			size_t write = 0;
			for (size_t i = 0; i < m_NSRDeliveryCount; ++i)
			{
				if (m_NSRDeliveries[i].token == token) continue;
				if (write != i) m_NSRDeliveries[write] = m_NSRDeliveries[i];
				++write;
			}
			for (size_t i = write; i < m_NSRDeliveryCount; ++i) m_NSRDeliveries[i] = { };
			m_NSRDeliveryCount = write;
		}
	}

	void ECIESX25519AEADRatchetSession::NotifyNewSessionDelivery (uint64_t monotonicMs)
	{
		const uint32_t token = m_NewSessionDelivery.token
				&& (!m_NewSessionDelivery.expires || monotonicMs < m_NewSessionDelivery.expires)
			? m_NewSessionDelivery.token
			: 0;
		m_NewSessionDelivery = { };
		if (token)
			if (auto owner = GetOwner ()) owner->HandleDeliveryStatusAcknowledgement (token);
	}

	void ECIESX25519AEADRatchetSession::NotifyNSRDelivery (
		const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, uint64_t monotonicMs)
	{
		// The first authenticated ES message identifies exactly one NSR.
		// Discard the other correlations before a callback can reenter.
		// Those I2CP sends still have their own delivery deadlines.
		uint32_t token = 0;
		for (size_t i = 0; i < m_NSRDeliveryCount; ++i)
		{
			auto & entry = m_NSRDeliveries[i];
			if (entry.token && monotonicMs < entry.expires && entry.receive.lock () == receiveTagset)
				token = entry.token;
			entry = {};
		}
		m_NSRDeliveryCount = 0;
		if (token)
			if (auto owner = GetOwner ()) owner->HandleDeliveryStatusAcknowledgement (token);
	}

	bool ECIESX25519AEADRatchetSession::CleanupUnconfirmedTags ()
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		PruneDeliveryAcks (i2p::util::GetMonotonicMilliseconds ());
		if (m_AckRequestMsgID && m_AckRequestNumAttempts > ECIESX25519_ACK_REQUEST_MAX_NUM_ATTEMPTS)
		{
			m_AckRequestMsgID = 0;
			m_AckRequestNumAttempts = 0;
			return true;
		}
		return false;
	}

	void ECIESX25519AEADRatchetSession::CleanupReceiveNSRKeys ()
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		// Retirement of a partial earlier registration cannot erase
		// the keys for a later successful attempt.
		if (!m_NSRReceiveTagset.expired ()) return;
		m_EphemeralKeys = nullptr;
#if OPENSSL_PQ
		m_PQKeys = nullptr;
#endif
	}

	namespace
	{
		bool ValidateRatchetPayloadInternal (const uint8_t * buf, size_t len, RatchetPayloadMode mode)
		{
			if (len && !buf) return false;
			// Java accepts an empty established or New Session Reply payload
			// (it only warns about a missing clove set); a New Session itself
			// must carry a DateTime and a Garlic block.
			if (!len) return mode != RatchetPayloadMode::NewSession;
			const bool isNewSession = mode == RatchetPayloadMode::NewSession;
			const bool isNewSessionReply = mode == RatchetPayloadMode::NewSessionReply;
			const bool isHandshake = isNewSession || isNewSessionReply;
			bool gotDateTime = false, gotPadding = false, gotTermination = false, gotGarlic = false;
			int nextKeyBlocks = 0, forwardKeys = 0, reverseKeys = 0;
			unsigned int garlicBlocks = 0;
			size_t offset = 0;
			while (offset < len)
			{
				if (offset + 3 > len) return false;
				const uint8_t type = buf[offset++];
				const uint16_t size = bufbe16toh (buf + offset);
				offset += 2;
				if (gotPadding) return false;
				if (gotTermination && type != eECIESx25519BlkPadding) return false;
				if (offset + size > len) return false;
				switch (type)
				{
				case eECIESx25519BlkDateTime:
				{
					if (size != 4 || gotDateTime) return false;
					gotDateTime = true;
					// widen before adding: a 32-bit second count overflows int
					const uint64_t timestamp = bufbe32toh (buf + offset);
					const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
					if (timestamp + ECIESX25519_DATETIME_MAX_AGE < now
						|| timestamp > now + ECIESX25519_DATETIME_MAX_FUTURE)
						return false;
					break;
				}
				case eECIESx25519BlkGalicClove:
					if (!size) return false; // Java's GarlicClove parser rejects it
					// One ratchet payload carries one clove per Garlic block; the
					// same bound as the ElGamal clove count applies so a single
					// authenticated message cannot fan out without limit.
					if (++garlicBlocks > static_cast<unsigned int> (I2NP_MAX_CLOVES)) return false;
					gotGarlic = true;
					break;
				case eECIESx25519BlkOptions: break;
				case eECIESx25519BlkNextKey:
					if (isHandshake || (size != 3 && size != 35)) return false;
					if (++nextKeyBlocks > 2) return false;
					if ((buf[offset] & ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG) ? ++reverseKeys > 1 : ++forwardKeys > 1)
						return false;
					break;
				case eECIESx25519BlkAck:
					// Java ignores an ACK in a New Session, but an NSR must not
					// be able to confirm or alter any delivery state.
					if (isNewSessionReply || size < 4 || (size & 3)) return false;
					break;
				case eECIESx25519BlkAckRequest:
					if (isNewSessionReply || size < 1) return false;
					break;
				case eECIESx25519BlkTermination:
					// An NSR Termination block would reach
					// RemoveECIESx25519Session; reject it here, before any
					// split, clove or session side effect.
					if (isHandshake || size < 1) return false;
					gotTermination = true;
					break;
				case eECIESx25519BlkSessionID:
					if (isHandshake || size < 2) return false;
					break;
				case eECIESx25519BlkPadding: gotPadding = true; break;
				default:
					// Java ignores unknown blocks only outside the handshake.
					if (isHandshake) return false;
					break;
				}
				offset += size;
			}
			return !isNewSession || (gotDateTime && gotGarlic);
		}
	} // namespace

	bool ValidateRatchetPayload (const uint8_t * buf, size_t len)
	{
		return ValidateRatchetPayloadInternal (buf, len, RatchetPayloadMode::ExistingSession);
	}

	bool ValidateNewSessionPayload (const uint8_t * buf, size_t len)
	{
		return ValidateRatchetPayloadInternal (buf, len, RatchetPayloadMode::NewSession);
	}

	bool ValidateNewSessionReplyPayload (const uint8_t * buf, size_t len)
	{
		return ValidateRatchetPayloadInternal (buf, len, RatchetPayloadMode::NewSessionReply);
	}

	bool ECIESX25519AEADRatchetSession::HandleNewIncomingSession (const uint8_t * buf, size_t len)
	{
		auto owner = GetOwner ();
		if (!owner) return false;
		// we are Bob
		// KDF1

		if (len < 32 || !i2p::crypto::GetElligator ()->Decode (buf, m_Aepk))
		{
			LogPrint (eLogError, "Garlic: Can't decode elligator");
			return false;
		}
		if (owner->IsDuplicateNewSessionKey (m_Aepk))
		{
			LogPrint (eLogWarning, "Garlic: Duplicate ECIES-X25519 new session ephemeral key");
			return false;
		}
		buf += 32;
		len -= 32;

		// The sender selects one key from our published LeaseSet and is not
		// required to use the strongest one, so try every ratchet key type we
		// advertise. The list is fixed and bounded; no attacker-supplied type
		// is accepted.
		static constexpr i2p::data::CryptoKeyType candidates[]
			= { i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD,
				  i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD,
				  i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD };
		bool hasCandidates = false;
		for (auto cryptoType : candidates)
		{
			if (cryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			{
#if OPENSSL_PQ
				// LibreSSL does not provide ML-KEM-512.
				if (!i2p::crypto::IsMLKEMSupported (cryptoType)) continue;
#else
				continue;
#endif
			}
			if (!owner->SupportsEncryptionType (cryptoType) || !owner->GetEncryptionPublicKey (cryptoType)) continue;
			hasCandidates = true;
			if (HandleNewIncomingSessionCandidate (cryptoType, buf, len)) return true;
		}

		if (hasCandidates)
			LogPrint (eLogWarning, "Garlic: New session decryption failed for all supported encryption types");
		else
			LogPrint (eLogError, "Garlic: No supported encryption type");
		return false;
	}

	bool ECIESX25519AEADRatchetSession::HandleNewIncomingSessionCandidate (
		i2p::data::CryptoKeyType cryptoType, const uint8_t * buf, size_t len)
	{
		auto owner = GetOwner ();
		if (!owner) return false;
		const uint8_t * bpk = owner->GetEncryptionPublicKey (cryptoType);
		if (!bpk) return false;
		// flags/static section, payload MAC and a mandatory DateTime block
		static constexpr size_t MIN_PAYLOAD_LEN = 7;
		if (len < 48 + 16 + MIN_PAYLOAD_LEN) return false;

		// Trial handshake state. The session's Noise state, static key and PQ
		// key are committed only after every AEAD tag and the payload have
		// been authenticated.
		i2p::crypto::NoiseSymmetricState noiseState;
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
#if OPENSSL_PQ
		std::unique_ptr<i2p::crypto::MLKEMKeys> pqKeys;
		if (cryptoType > i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			if (!i2p::crypto::IsMLKEMSupported (cryptoType)) return false;
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (cryptoType);
			// encrypted ML-KEM public key + MAC before flags/static and payload
			if (!keyLen || keyLen + 16 + 48 + 16 + MIN_PAYLOAD_LEN > len) return false;

			if (!i2p::crypto::InitNoiseIKStateMLKEM (noiseState, cryptoType, bpk)) return false; // bpk
			noiseState.MixHash (m_Aepk, 32); // h = SHA256(h || aepk)
			if (!owner->Decrypt (m_Aepk, sharedSecret, cryptoType) || IsZeroBuf (sharedSecret, 32))
				return false; // x25519(bsk, aepk)
			if (!noiseState.MixKey (sharedSecret)) return false;

			std::vector<uint8_t> encapsKey (keyLen);
			if (!noiseState.Decrypt (buf, encapsKey.data (), keyLen)) return false; // encaps section has right hash
			noiseState.MixHash (buf, keyLen + 16);
			buf += keyLen + 16;
			len -= keyLen + 16;

			pqKeys = i2p::crypto::CreateMLKEMKeys (cryptoType);
			if (!pqKeys || !pqKeys->SetPublicKey (encapsKey.data ())) return false;
		}
		else
#else
		if (cryptoType != i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) return false;
#endif
		{
			i2p::crypto::InitNoiseIKState (noiseState, bpk); // bpk
			noiseState.MixHash (m_Aepk, 32); // h = SHA256(h || aepk)
			if (!owner->Decrypt (m_Aepk, sharedSecret, cryptoType) || IsZeroBuf (sharedSecret, 32))
				return false; // x25519(bsk, aepk)
			if (!noiseState.MixKey (sharedSecret)) return false;
		}

		// decrypt flags/static
		if (len < 48) return false;
		uint8_t fs[32];
		if (!noiseState.Decrypt (buf, fs, 32)) return false;
		noiseState.MixHash (buf, 48); // h = SHA256(h || ciphertext)
		buf += 48;
		len -= 48; // 32 data + 16 poly

		// KDF2 for payload
		bool isStatic = !i2p::data::Tag<32> (fs).IsZero ();
		if (isStatic)
		{
			// static key, fs is apk
			if (!owner->Decrypt (fs, sharedSecret, cryptoType) || IsZeroBuf (sharedSecret, 32))
				return false; // x25519(bsk, apk)
			if (!noiseState.MixKey (sharedSecret)) return false;
		}

		// decrypt payload
		if (len < 16) return false;
		std::vector<uint8_t> payload (len - 16); // we must save original ciphertext
		if (!noiseState.Decrypt (buf, payload.data (), len - 16)) return false;

		if (!ValidateNewSessionPayload (payload.data (), len - 16))
		{
			LogPrint (eLogWarning, "Garlic: Invalid ECIES-X25519 new session payload");
			return false;
		}

		// Authenticated: commit the handshake and session state.
		m_LastActivityTimestamp = i2p::util::GetSecondsSinceEpoch ();
		SetNoiseState (noiseState);
#if OPENSSL_PQ
		m_PQKeys = std::move (pqKeys);
#endif
		if (isStatic)
		{
			SetRemoteStaticKey (cryptoType, fs);
			MixHash (buf, len); // h = SHA256(h || ciphertext)
			// Snapshot the state the New Session ended with. Each New Session
			// Reply, including a retransmission, is derived from here.
			memcpy (m_NSRH, m_H, 32);
			memcpy (m_NSRPostNSCK, m_CK, 32);
			m_NSRStateReady = true;
			m_State = eSessionStateNewSessionReceived;
			// Start the inbound replacement-age clock now, not at the first
			// NSR. Otherwise CanBeRestarted() is always true for a pending
			// inbound session.
			m_SessionCreatedTimestamp = i2p::util::GetSecondsSinceEpoch ();
			owner->AddECIESx25519Session (
				RatchetSessionKey (m_RemoteStaticKeyType, m_RemoteStaticKey), shared_from_this ());
		}
		else
		{
			// Anonymous (N-in-IK) New Session: process it once, never reply.
#if OPENSSL_PQ
			m_PQKeys = nullptr; // don't retain KEM key
#endif
			m_NSRStateReady = false;
		}
		owner->AddNewSessionKey (m_Aepk);
		HandlePayload (payload.data (), len - 16, nullptr, 0, RatchetPayloadMode::NewSession);

		return true;
	}

	void ECIESX25519AEADRatchetSession::HandlePayload (const uint8_t * buf, size_t len,
		const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, int index, RatchetPayloadMode mode)
	{
		if (len < 3) return;
		auto owner = GetOwner ();
		size_t offset = 0;
		bool gotDateTime = false, gotPadding = false, gotTermination = false;
		int nextKeyBlocks = 0, forwardKeys = 0, reverseKeys = 0;
		unsigned int garlicBlocks = 0;
		// the block header is three bytes: without all of them the size field
		// below would be read past the end of the payload
		while (offset < len)
		{
			if (offset + 3 > len)
			{
				LogPrint (eLogError, "Garlic: Truncated block header");
				break;
			}
			uint8_t blk = buf[offset];
			offset++;
			auto size = bufbe16toh (buf + offset);
			offset += 2;
			LogPrint (eLogDebug, "Garlic: Block type ", (int)blk, " of size ", size);
			if (gotPadding)
			{
				LogPrint (eLogError, "Garlic: Block after padding ", (int)blk);
				break;
			}
			if (gotTermination && blk != eECIESx25519BlkPadding)
			{
				LogPrint (eLogError, "Garlic: Block after termination ", (int)blk);
				break;
			}
			if (offset + size > len)
			{
				LogPrint (eLogError, "Garlic: Unexpected block length ", size);
				break;
			}
			switch (blk)
			{
			case eECIESx25519BlkGalicClove:
				if (++garlicBlocks > static_cast<unsigned int> (I2NP_MAX_CLOVES))
				{
					// The validator already rejected this payload; keep the
					// delivery path closed even if a caller skips validation.
					LogPrint (eLogError, "Garlic: Too many cloves in one payload");
					return;
				}
				if (owner) owner->HandleECIESx25519GarlicClove (buf + offset, size, this);
				break;
			case eECIESx25519BlkNextKey:
				LogPrint (eLogDebug, "Garlic: Next key");
				if (++nextKeyBlocks > 2)
				{
					LogPrint (eLogError, "Garlic: Too many NEXT_KEY blocks in one payload");
					return;
				}
				if (size != 3 && size != 35)
				{
					LogPrint (eLogError, "Garlic: Invalid next key block length ", size);
					break;
				}
				if (buf[offset] & ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG)
				{
					if (++reverseKeys > 1)
					{
						LogPrint (eLogError, "Garlic: Duplicate reverse NEXT_KEY block");
						break;
					}
				}
				else if (++forwardKeys > 1)
				{
					// Java RatchetSKM accepts at most one forward and one reverse
					// NEXT_KEY per payload; otherwise one authenticated message
					// can allocate multiple 800-tag windows.
					LogPrint (eLogError, "Garlic: Duplicate forward NEXT_KEY block");
					break;
				}
				if (receiveTagset)
					HandleNextKey (buf + offset, size, receiveTagset);
				else
					LogPrint (eLogError, "Garlic: Unexpected next key block");
				break;
			case eECIESx25519BlkAck:
			{
				LogPrint (eLogDebug, "Garlic: Ack");
				if (size < 4 || (size & 3))
				{
					LogPrint (eLogError, "Garlic: Invalid ack block length ", size);
					break;
				}
				if (receiveTagset)
				{
					// ACKs in a handshake payload have no established session
					// to confirm. Java ignores them instead of letting an
					// unauthenticated New Session sender clear delivery state.
					int numAcks = size >> 2; // /4
					auto offset1 = offset;
					for (auto i = 0; i < numAcks; i++)
					{
						uint32_t tagsetid = bufbe16toh (buf + offset1);
						offset1 += 2; // tagsetid
						uint16_t n = bufbe16toh (buf + offset1);
						offset1 += 2; // N
						MessageConfirmed ((static_cast<uint32_t> (tagsetid) << 16) | n); // msgid = (tagsetid << 16) + N
					}
				}
				else
					LogPrint (eLogDebug, "Garlic: Ignoring ack block in a handshake");
				break;
			}
			case eECIESx25519BlkAckRequest:
			{
				LogPrint (eLogDebug, "Garlic: Ack request");
				if (size < 1)
				{
					LogPrint (eLogError, "Garlic: Invalid ack request length ", size);
					break;
				}
				if (receiveTagset)
				{
					const int tagsetID = receiveTagset->GetTagSetID ();
					if (tagsetID < 0 || tagsetID > 0xFFFF || index < 0 || index > 0xFFFF)
					{
						// A wider ID cannot be encoded in the 4-byte ACK entry
						// and would confirm an unrelated message ID.
						LogPrint (eLogWarning, "Garlic: Ack request index is not encodable");
					}
					else if (m_AckRequests.size () < ECIESX25519_MAX_PENDING_ACKS)
						m_AckRequests.emplace_back (
							static_cast<uint16_t> (tagsetID), index, i2p::util::GetMonotonicMilliseconds ());
					else
						LogPrint (eLogWarning, "Garlic: Too many pending ack requests, dropping one");
				}
				break;
			}
			case eECIESx25519BlkTermination:
				LogPrint (eLogDebug, "Garlic: Termination");
				if (mode != RatchetPayloadMode::ExistingSession)
				{
					// The NSR validator already rejects this block; keep the
					// session-removal side effect unreachable from a handshake
					// even if a future parser change lets it through.
					LogPrint (eLogError, "Garlic: Termination block is not allowed outside an established session");
					return;
				}
				if (size < 1)
				{
					LogPrint (eLogError, "Garlic: Invalid termination length ", size);
					break;
				}
				gotTermination = true;
				if (owner)
					owner->RemoveECIESx25519Session (
						RatchetSessionKey (m_RemoteStaticKeyType, m_RemoteStaticKey), this);
				if (receiveTagset) receiveTagset->Expire ();
				ResetInboundRatchetState ();
				break;
			case eECIESx25519BlkDateTime:
				if (size != 4 || gotDateTime)
				{
					LogPrint (eLogError, "Garlic: Invalid datetime block");
					break;
				}
				gotDateTime = true;
				{
					// Java's PayloadCallback.gotDateTime() applies the same
					// window to every payload, not only to handshakes.
					const uint64_t timestamp = bufbe32toh (buf + offset);
					const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
					if (timestamp + ECIESX25519_DATETIME_MAX_AGE < now
						|| timestamp > now + ECIESX25519_DATETIME_MAX_FUTURE)
					{
						LogPrint (eLogWarning, "Garlic: Excess clock skew in datetime block");
						break;
					}
				}
				LogPrint (eLogDebug, "Garlic: Datetime");
				break;
			case eECIESx25519BlkOptions: LogPrint (eLogDebug, "Garlic: Options"); break;
			case eECIESx25519BlkPadding:
				LogPrint (eLogDebug, "Garlic: Padding");
				gotPadding = true;
				break;
			default: LogPrint (eLogWarning, "Garlic: Unknown block type ", (int)blk);
			}
			offset += size;
		}
		if (IsResponseRequired () && owner) owner->ScheduleSessionResponseTimer (shared_from_this ());
	}

	void ECIESX25519AEADRatchetSession::HandleNextKey (
		const uint8_t * buf, size_t len, const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset)
	{
		if (len < 3)
		{
			LogPrint (eLogWarning, "Garlic: Next key block is too short ", len);
			return;
		}
		uint8_t flag = buf[0];
		buf++; // flag
		const bool hasKey = flag & ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG;
		const bool isReverse = flag & ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG;
		const bool isRequest = flag & ECIESX25519_NEXT_KEY_REQUEST_REVERSE_KEY_FLAG;
		if (hasKey && len < 35)
		{
			LogPrint (eLogWarning, "Garlic: Next key block with key is too short ", len);
			return;
		}
		if (isReverse && isRequest)
		{
			LogPrint (eLogWarning, "Garlic: Invalid reverse+request next key");
			return;
		}
		uint16_t keyID = bufbe16toh (buf);
		buf += 2; // keyID
		if (isReverse)
		{
			// This acknowledges one of our outbound keys and creates the next
			// send tagset. Match the expected key ID before changing state.
			if (!m_SendForwardKey || !m_NextSendRatchet || !m_NextSendRatchet->key || !m_SendTagset) return;
			if (!(((!m_NextSendRatchet->newKey || !m_NextSendRatchet->keyID) && keyID == m_NextSendRatchet->keyID)
					|| (m_NextSendRatchet->newKey && keyID == m_NextSendRatchet->keyID - 1)))
			{
				LogPrint (eLogDebug, "Garlic: Unexpected next key ", keyID);
				return;
			}
			// Java RatchetSKM.nextKeyReceived() only accepts an increasing
			// reverse key ID, or the already stored one without key data.
			if (hasKey)
			{
				if (m_NextSendRatchet->remoteKeyPresent && keyID <= m_NextSendRatchet->remoteKeyID)
				{
					LogPrint (eLogWarning, "Garlic: Duplicate or stale reverse next key ", keyID);
					return;
				}
			}
			else if (!m_NextSendRatchet->remoteKeyPresent || m_NextSendRatchet->remoteKeyID != (int)keyID)
			{
				LogPrint (eLogWarning, "Garlic: Reverse next key without a matching stored key ", keyID);
				return;
			}
			uint8_t remote[32];
			memcpy (remote, hasKey ? buf : m_NextSendRatchet->remote, 32);
			uint8_t sharedSecret[32], tagsetKey[32];
			i2p::modern::ScopeExit cleanseRatchetSecrets (
				[&sharedSecret, &tagsetKey] ()
				{
					OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret));
					OPENSSL_cleanse (tagsetKey, sizeof (tagsetKey));
				});
			if (!AgreeNonZero (*m_NextSendRatchet->key, remote, sharedSecret))
			{
				LogPrint (eLogWarning, "Garlic: Invalid reverse next key ", keyID);
				return;
			}
			if (!i2p::crypto::HKDF (sharedSecret, nullptr, 0, "XDHRatchetTagSet", tagsetKey, 32)) return;
			auto newTagset = std::make_shared<RatchetTagSet> ();
			newTagset->SetTagSetID (1 + m_NextSendRatchet->keyID + keyID);
			if (!newTagset->DHInitialize (m_SendTagset->GetNextRootKey (), tagsetKey)
				|| !newTagset->NextSessionTagRatchet ())
				return;
			if (hasKey)
			{
				memcpy (m_NextSendRatchet->remote, remote, 32);
				m_NextSendRatchet->remoteKeyPresent = true;
				m_NextSendRatchet->remoteKeyID = keyID;
			}
			m_SendTagset = newTagset;
			m_SendTagsetExhausted.store (false, std::memory_order_release);
			m_SendForwardKey = false;
			LogPrint (eLogDebug, "Garlic: Next send tagset ", newTagset->GetTagSetID (), " created");
		}
		else
		{
			if (!receiveTagset)
			{
				LogPrint (eLogWarning, "Garlic: Forward next key without a receive tagset");
				return;
			}
			// This announces the peer's next inbound key (or repeats an old
			// key ID when the peer is reusing a key pair). Java accepts an old
			// ID with or without the request flag, so the request bit is not
			// used to decide whether a new reverse key pair is generated.
			if (!m_NextReceiveRatchet)
			{
				if (keyID != 0 || !hasKey)
				{
					LogPrint (eLogWarning, "Garlic: First forward next key needs key 0 with data");
					return;
				}
			}
			else
			{
				const int lastID = m_NextReceiveRatchet->keyID;
				if (keyID == lastID)
				{
					if (hasKey)
					{
						LogPrint (eLogWarning, "Garlic: Old next key ID ", keyID, " carried new key data");
						return;
					}
					if (!m_NextReceiveRatchet->remoteKeyPresent)
					{
						LogPrint (eLogWarning, "Garlic: Forward next key has no stored key ", keyID);
						return;
					}
					if (!m_NextReceiveRatchet->lastHadKey)
					{
						LogPrint (eLogDebug, "Garlic: Duplicate old key ", keyID, " received");
						return;
					}
				}
				else if (keyID == lastID + 1)
				{
					if (!hasKey)
					{
						LogPrint (eLogWarning, "Garlic: New next key ID ", keyID, " has no key data");
						return;
					}
				}
				else
				{
					LogPrint (eLogWarning, "Garlic: Unexpected forward next key ", keyID, " after ", lastID);
					return;
				}
			}
			// Ratchet only the current inbound ES tagset. A pending next
			// key is rejected for 30 monotonic seconds, then may be
			// replaced. The consumed-tag floor still applies.
			auto current = m_CurrentInboundTagset.lock ();
			if (!current || current != receiveTagset)
			{
				LogPrint (eLogWarning, "Garlic: Forward next key outside the current inbound tagset");
				return;
			}
			const auto pending = m_NextInboundTagset.lock ();
			const bool hasPending = m_HasPendingInboundTagset || pending;
			const uint64_t now = m_NextInboundClockOverrideForTesting ? m_NextInboundClockOverrideForTesting
																	  : i2p::util::GetMonotonicSeconds ();
			if (hasPending)
			{
				const uint64_t receiveTime = m_NextInboundTagsetReceiveTime.load (std::memory_order_acquire);
				if (receiveTime == 0 || now <= receiveTime
					|| now - receiveTime <= static_cast<uint64_t> (ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT))
				{
					LogPrint (eLogWarning, "Garlic: Inbound next key is still pending");
					return;
				}
			}
			if (current->GetConsumedTags () < static_cast<uint32_t> (ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY))
			{
				LogPrint (eLogWarning, "Garlic: Forward next key received before enough tags were consumed");
				return;
			}
			auto owner = GetOwner ();
			if (!owner)
			{
				LogPrint (eLogWarning, "Garlic: Forward next key received without a session owner");
				return;
			}
			// Java generates a fresh reverse key pair for the first key and
			// whenever the peer repeats an ID (even tagset), and reuses the
			// previous pair for a new ID (odd tagset). The request flag alone
			// must not control this, so a peer that omits it still ratchets.
			const bool generate = !m_NextReceiveRatchet || keyID == m_NextReceiveRatchet->keyID;
			uint8_t remote[32];
			memcpy (remote, hasKey ? buf : m_NextReceiveRatchet->remote, 32);
			std::shared_ptr<i2p::crypto::X25519Keys> key;
			if (generate)
			{
				key = i2p::transport::transports.GetNextX25519KeysPair ();
				if (!key) return;
			}
			else
			{
				if (!m_NextReceiveRatchet || !m_NextReceiveRatchet->key)
				{
					LogPrint (eLogError, "Garlic: Forward next key received, but key is not set");
					return;
				}
				key = m_NextReceiveRatchet->key;
			}
			uint8_t sharedSecret[32], tagsetKey[32];
			i2p::modern::ScopeExit cleanseRatchetSecrets (
				[&sharedSecret, &tagsetKey] ()
				{
					OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret));
					OPENSSL_cleanse (tagsetKey, sizeof (tagsetKey));
				});
			if (!AgreeNonZero (*key, remote, sharedSecret))
			{
				LogPrint (eLogWarning, "Garlic: Invalid forward next key ", keyID);
				return;
			}
			if (!i2p::crypto::HKDF (sharedSecret, nullptr, 0, "XDHRatchetTagSet", tagsetKey, 32)) return;
			auto newTagset = std::make_shared<ReceiveRatchetTagSet> (shared_from_this ());
			if (!newTagset->DHInitialize (current->GetNextRootKey (), tagsetKey)
				|| !newTagset->NextSessionTagRatchet ())
				return;
			auto next = std::make_unique<DHRatchet> ();
			next->keyID = keyID;
			next->key = key;
			memcpy (next->remote, remote, 32);
			next->remoteKeyPresent = true;
			next->lastHadKey = hasKey;
			next->newKey = generate;
			const int tagsetID = next->GetReceiveTagSetID ();
			newTagset->SetTagSetID (tagsetID);
			// A receiving thread must acquire m_StateMutex before it can
			// promote the candidate. Keep the prior pending set intact
			// until the destination admits the new window.
			if (!GenerateMoreReceiveTags (newTagset, owner->GetEffectiveNumRatchetInboundTags ())) return;
			m_NextReceiveRatchet = std::move (next);
			if (hasPending && pending)
			{
				pending->Expire ();
				LogPrint (eLogDebug, "Garlic: Replaced stale pending receive tagset ", pending->GetTagSetID ());
			}
			m_NextInboundTagset = newTagset;
			m_HasPendingInboundTagset = true;
			m_NextInboundTagsetReceiveTime.store (now, std::memory_order_release);
			m_ReverseKeySendCount = 0;
			m_SendReverseKey = true;

			LogPrint (eLogDebug, "Garlic: Next receive tagset ", tagsetID, " created");
		}
	}

	void ECIESX25519AEADRatchetSession::HandleFirstInboundTag (
		const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset)
	{
		if (!receiveTagset) return;
		// Java RatchetSKM.firstTagConsumed: promote a pending next set to
		// current and shorten the superseded set for out-of-order delivery.
		// The old tags stay registered until their shortened expiry.
		auto current = m_CurrentInboundTagset.lock ();
		auto pending = m_NextInboundTagset.lock ();
		auto promoted = TakeMatchingPendingSendTagset (receiveTagset, m_SendTagset && current == receiveTagset);
		if (m_HasPendingInboundTagset || pending)
		{
			if (pending && receiveTagset == pending)
			{
				if (current && current != receiveTagset)
					current->ExpireAfter (static_cast<uint64_t> (ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT));
				m_CurrentInboundTagset = receiveTagset;
				m_NextInboundTagset.reset ();
				m_HasPendingInboundTagset = false;
				m_NextInboundTagsetReceiveTime.store (0, std::memory_order_release);
				// Only an authenticated first tag acknowledges the reverse
				// key sent for this promoted tagset.
				m_SendReverseKey = false;
				m_ReverseKeySendCount = 0;
				LogPrint (eLogDebug, "Garlic: Promoted next receive tagset ", receiveTagset->GetTagSetID ());
			}
		}
		else if (promoted && current != receiveTagset)
		{
			// Only a matching NSR split may replace the active set here.
			// A superseded NEXT_KEY can still deliver a delayed clove.
			if (current) current->ExpireAfter (static_cast<uint64_t> (ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT));
			m_CurrentInboundTagset = receiveTagset;
		}
		// Java RatchetSKM.consumeTag() calls firstTagConsumed() for the first
		// successfully consumed tag of an inbound ES tagset: promote the
		// matching pending NSR outbound tagset and drop the other splits.
		// A bounded fallback for the first tag of a tagset that has no
		// pending split (should not happen for an NSR split). Never
		// re-point an already active outbound tagset here.
		if (!promoted && !m_SendTagset) promoted = TakeFallbackPendingSendTagset ();
		if (promoted) SetSendTagset (std::move (promoted));
	}

	void ECIESX25519AEADRatchetSession::ResetInboundRatchetState ()
	{
		m_CurrentInboundTagset.reset ();
		m_NextInboundTagset.reset ();
		m_HasPendingInboundTagset = false;
		m_NextInboundTagsetReceiveTime.store (0, std::memory_order_release);
		m_NextReceiveRatchet.reset ();
		m_SendReverseKey = false;
		m_ReverseKeySendCount = 0;
	}

	void ECIESX25519AEADRatchetSession::NewNextSendRatchet (std::shared_ptr<i2p::crypto::X25519Keys> (*acquire) ())
	{
		// A later payload retries the same transition after a
		// supplier failure. Do not skip a key ID or lose the old key.
		const bool fresh = !m_NextSendRatchet || !m_NextSendRatchet->newKey || !m_NextSendRatchet->keyID;
		auto key = fresh ? acquire () : m_NextSendRatchet->key;
		if (!key || !key->HasPrivateKey ())
		{
			LogPrint (eLogError, "Garlic: Can't create new X25519 keys pair for send ratchet");
			return;
		}
		if (!m_NextSendRatchet)
			m_NextSendRatchet = std::make_unique<DHRatchet> ();
		else if (fresh)
			++m_NextSendRatchet->keyID;
		m_NextSendRatchet->key = std::move (key);
		m_NextSendRatchet->newKey = fresh;
		m_SendForwardKey = true;
		LogPrint (eLogDebug, "Garlic: New send ratchet ", m_NextSendRatchet->newKey ? "new" : "old", " key ",
			m_NextSendRatchet->keyID, " created");
	}

	void ECIESX25519AEADRatchetSession::RestoreNewSessionState ()
	{
		memcpy (m_H, m_NSRH, 32);
		memcpy (m_CK, m_NSRPostNSCK, 32);
		memset (m_CK + 32, 0, 32); // k is set by the first MixKey
		m_N = 0;
	}

	void ECIESX25519AEADRatchetSession::SetSendTagset (std::shared_ptr<RatchetTagSet> tagset)
	{
		m_SendTagset = std::move (tagset);
		// A fresh outbound tagset always has its full 16-bit index space.
		m_SendTagsetExhausted.store (false, std::memory_order_release);
	}

	void ECIESX25519AEADRatchetSession::AddPendingReplyTagset (
		std::shared_ptr<ReceiveRatchetTagSet> receive, std::shared_ptr<RatchetTagSet> send)
	{
		if (!receive || !send) return;
		auto rollback = i2p::modern::ScopeExit ([&] { receive->ExpireAfter (0); });
		const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
		// Allocate before retiring or promoting any live split. The
		// transfers under the pending mutex only relink existing nodes.
		std::list<PendingReplyTagsets> prepared;
		prepared.push_back ({ receive, std::move (send), now });
		std::list<PendingReplyTagsets> dropped;
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			for (auto it = m_PendingReplyTagsets.begin (); it != m_PendingReplyTagsets.end ();)
			{
				if (now > it->created + ECIESX25519_PENDING_REPLY_TAGSET_TIMEOUT)
				{
					dropped.splice (dropped.end (), m_PendingReplyTagsets, it++);
				}
				else
					++it;
			}
			// Keep the list bounded. For a sender that has no active outbound
			// ES tagset yet (Bob), promote the oldest split instead of dropping
			// it: Alice adopts the first reply she receives, which is most
			// likely this one. Its receive tagset stays reachable through the
			// tag map. Once an outbound tagset is active, extra splits are only
			// candidates for promotion, so the oldest is dropped.
			while (m_PendingReplyTagsets.size () >= ECIESX25519_MAX_PENDING_REPLY_TAGSETS)
			{
				if (!m_SendTagset)
				{
					m_SendTagset = std::move (m_PendingReplyTagsets.front ().send);
					m_SendTagsetExhausted.store (false, std::memory_order_release);
					m_PendingReplyTagsets.pop_front ();
				}
				else
				{
					dropped.splice (dropped.end (), m_PendingReplyTagsets, m_PendingReplyTagsets.begin ());
				}
			}
			m_PendingReplyTagsets.splice (m_PendingReplyTagsets.end (), prepared);
		}
		rollback.dismiss ();
		for (auto & it : dropped)
			if (auto expiredReceive = it.receive.lock ()) expiredReceive->Expire ();
	}

	std::shared_ptr<RatchetTagSet> ECIESX25519AEADRatchetSession::TakeMatchingPendingSendTagset (
		const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, bool confirmsActive)
	{
		std::shared_ptr<RatchetTagSet> send;
		std::list<PendingReplyTagsets> discarded;
		// Retain successful weak locks until after the pending mutex is
		// released: a tagset destructor may call back into its session.
		std::array<std::shared_ptr<ReceiveRatchetTagSet>, ECIESX25519_MAX_PENDING_REPLY_TAGSETS> receiveOwners;
		size_t inspected = 0;
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			for (auto it = m_PendingReplyTagsets.begin ();
				it != m_PendingReplyTagsets.end () && inspected < receiveOwners.size (); ++it)
			{
				auto & receive = receiveOwners[inspected++];
				receive = it->receive.lock ();
				if (receive && receive == receiveTagset)
				{
					send = std::move (it->send);
					m_PendingReplyTagsets.erase (it);
					break;
				}
			}
			if (send || confirmsActive)
			{
				// Java RatchetSKM.firstTagConsumed() clears _unackedTagSets.
				// The active split may already have left the bounded queue
				// when a retry promoted its oldest entry.
				discarded.swap (m_PendingReplyTagsets);
			}
		}
		for (auto & it : discarded)
			if (auto receive = it.receive.lock ()) receive->Expire ();
		if (send) LogPrint (eLogDebug, "Garlic: Promoted pending send tagset ", send->GetTagSetID ());
		return send;
	}

	std::shared_ptr<RatchetTagSet> ECIESX25519AEADRatchetSession::TakeFallbackPendingSendTagset ()
	{
		std::shared_ptr<RatchetTagSet> send;
		std::list<PendingReplyTagsets> discarded;
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			if (!m_PendingReplyTagsets.empty ())
			{
				send = std::move (m_PendingReplyTagsets.front ().send);
				discarded.swap (m_PendingReplyTagsets);
			}
		}
		for (auto & it : discarded)
			if (auto receive = it.receive.lock ()) receive->Expire ();
		if (send) LogPrint (eLogDebug, "Garlic: Promoted oldest pending send tagset ", send->GetTagSetID ());
		return send;
	}

	void ECIESX25519AEADRatchetSession::ClearPendingReplyTagsets ()
	{
		std::list<PendingReplyTagsets> discarded;
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			discarded.swap (m_PendingReplyTagsets);
		}
		for (auto & it : discarded)
			if (auto receive = it.receive.lock ()) receive->Expire ();
	}

	void ECIESX25519AEADRatchetSession::ExpirePendingReplyTagsets (uint64_t ts)
	{
		std::list<PendingReplyTagsets> expired;
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			for (auto it = m_PendingReplyTagsets.begin (); it != m_PendingReplyTagsets.end ();)
			{
				if (ts > it->created + ECIESX25519_PENDING_REPLY_TAGSET_TIMEOUT)
				{
					expired.splice (expired.end (), m_PendingReplyTagsets, it++);
				}
				else
					++it;
			}
		}
		for (auto & it : expired)
			if (auto receive = it.receive.lock ()) receive->Expire ();
	}

	bool ECIESX25519AEADRatchetSession::NewOutgoingSessionMessage (
		const uint8_t * payload, size_t len, uint8_t * out, size_t outLen)
	{
		// we are Alice, bpk is m_RemoteStaticKey
		auto owner = GetOwner ();
		if (!owner || !out) return false;
		if (i2p::data::Tag<32> (m_RemoteStaticKey).IsZero ())
		{
			LogPrint (eLogError, "Garlic: Zero static key for New Session");
			return false;
		}
		if (outLen < 32 + 48 + 16) return false;

		size_t offset = 0;
		if (!GenerateEphemeralKeysAndEncode (out + offset))
		{
			LogPrint (eLogError, "Garlic: Can't encode elligator");
			return false;
		}
		offset += 32;

		// Trial state: a failed build must not leave a half-mixed chain key
		// behind for a retry on the same session object.
		i2p::crypto::NoiseSymmetricState noiseState;
#if OPENSSL_PQ
		std::unique_ptr<i2p::crypto::MLKEMKeys> pqKeys;
		if (m_RemoteStaticKeyType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD)
		{
			if (!i2p::crypto::InitNoiseIKStateMLKEM (noiseState, m_RemoteStaticKeyType, m_RemoteStaticKey))
				return false; // bpk
			pqKeys = i2p::crypto::CreateMLKEMKeys (m_RemoteStaticKeyType);
			if (!pqKeys || !pqKeys->GenerateKeys ()) return false;
		}
		else
#endif
			i2p::crypto::InitNoiseIKState (noiseState, m_RemoteStaticKey); // bpk
		noiseState.MixHash (m_EphemeralKeys->GetPublicKey (), 32); // h = SHA256(h || aepk)
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
		if (!AgreeNonZero (*m_EphemeralKeys, m_RemoteStaticKey, sharedSecret)) // x25519(aesk, bpk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect Bob static key");
			return false;
		}
		if (!noiseState.MixKey (sharedSecret)) return false;
#if OPENSSL_PQ
		if (pqKeys)
		{
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (m_RemoteStaticKeyType);
			if (!keyLen || offset + keyLen + 16 > outLen) return false;
			std::vector<uint8_t> encapsKey (keyLen);
			if (!pqKeys->GetPublicKey (encapsKey.data ())) return false;
			// encrypt encapsKey
			if (!noiseState.Encrypt (encapsKey.data (), out + offset, keyLen))
			{
				LogPrint (eLogWarning, "Garlic: ML-KEM encap_key section AEAD encryption failed ");
				return false;
			}
			noiseState.MixHash (out + offset, keyLen + 16); // h = SHA256(h || ciphertext)
			offset += keyLen + 16;
		}
#endif
		if (offset + 48 + 16 > outLen) return false;
		// encrypt flags/static key section
		const uint8_t * fs = owner->GetEncryptionPublicKey (m_RemoteStaticKeyType);
		if (!fs)
		{
			LogPrint (eLogError, "Garlic: No local static key for encryption type ", m_RemoteStaticKeyType);
			return false;
		}
		if (!noiseState.Encrypt (fs, out + offset, 32))
		{
			LogPrint (eLogWarning, "Garlic: Flags/static section AEAD encryption failed ");
			return false;
		}

		noiseState.MixHash (out + offset, 48); // h = SHA256(h || ciphertext)
		offset += 48;
		// KDF2
		if (!owner->Decrypt (m_RemoteStaticKey, sharedSecret, m_RemoteStaticKeyType)
			|| IsZeroBuf (sharedSecret, 32)) // x25519 (ask, bpk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect local static key for encryption type ", m_RemoteStaticKeyType);
			return false;
		}
		if (!noiseState.MixKey (sharedSecret)) return false;
		// encrypt payload
		if (offset + len + 16 > outLen)
		{
			LogPrint (eLogError, "Garlic: New Session payload does not fit");
			return false;
		}
		if (!noiseState.Encrypt (payload, out + offset, len))
		{
			LogPrint (eLogWarning, "Garlic: Payload section AEAD encryption failed");
			return false;
		}

		// Authenticated build complete: commit the handshake state.
		noiseState.MixHash (out + offset, len + 16); // h = SHA256(h || ciphertext)
		auto tagsetNsr = std::make_shared<ReceiveRatchetTagSet> (shared_from_this (), true);
		if (!InitNewSessionTagset (tagsetNsr, noiseState.m_CK)) return false;
		m_NSRReceiveTagset = tagsetNsr;
		tagsetNsr->Expire (); // let non-replied session expire
		if (!GenerateMoreReceiveTags (tagsetNsr, ECIESX25519_NSR_NUM_GENERATED_TAGS)) return false;
		SetNoiseState (noiseState);
#if OPENSSL_PQ
		m_PQKeys = std::move (pqKeys);
#endif
		return true;
	}

	bool ECIESX25519AEADRatchetSession::CreateNewSessionReplyMessage (
		const uint8_t * payload, size_t len, uint8_t * out, size_t outLen, uint32_t deliveryToken)
	{
		// we are Bob
		auto owner = GetOwner ();
		if (!owner || !out) return false;
		if (!m_NSRStateReady)
		{
			LogPrint (eLogError, "Garlic: No New Session state to reply from");
			return false;
		}
		if (i2p::data::Tag<32> (m_RemoteStaticKey).IsZero ())
		{
			LogPrint (eLogError, "Garlic: Can't reply to an anonymous New Session");
			return false;
		}

		// Every reply, including a retransmission, repeats the whole Noise IK
		// message from the chain key the New Session ended with. Spec 1g
		// requires a fresh ephemeral key for every New Session Reply.
		RestoreNewSessionState ();
		if (!m_NSRSendTagset)
		{
			auto tagset = std::make_shared<RatchetTagSet> ();
			if (!InitNewSessionTagset (tagset, m_CK)) return false;
			m_NSRSendTagset = std::move (tagset);
		}
		uint64_t tag = m_NSRSendTagset->GetNextSessionTag (owner->GetHKDFContext ());
		if (!tag)
		{
			LogPrint (eLogError, "Garlic: Can't create New Session Reply tag");
			return false;
		}

		if (outLen < 8 + 32 + 16 + 16) return false;
		size_t offset = 0;
		memcpy (out + offset, &tag, 8);
		offset += 8;
		if (!GenerateEphemeralKeysAndEncode (out + offset)) // fresh bepk
		{
			LogPrint (eLogError, "Garlic: Can't encode elligator");
			return false;
		}
		const uint8_t * bepk = m_EphemeralKeys->GetPublicKey ();
		offset += 32;
		// KDF for Reply Key Section
		MixHash (out, 8); // h = SHA256(h || tag)
		MixHash (bepk, 32); // h = SHA256(h || bepk)
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
		if (!AgreeNonZero (*m_EphemeralKeys, m_Aepk, sharedSecret)) // sharedSecret = x25519(besk, aepk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect Alice ephemeral key");
			return false;
		}
		if (!MixKey (sharedSecret)) return false;
#if OPENSSL_PQ
		if (m_PQKeys)
		{
			size_t cipherTextLen = i2p::crypto::GetMLKEMCipherTextLen (m_RemoteStaticKeyType);
			if (!cipherTextLen || offset + cipherTextLen + 16 > outLen) return false;
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			if (!m_PQKeys->Encaps (kemCiphertext.data (), sharedSecret)) return false;

			if (!Encrypt (kemCiphertext.data (), out + offset, cipherTextLen))
			{
				LogPrint (eLogWarning, "Garlic: NSR ML-KEM ciphertext section AEAD encryption failed");
				return false;
			}
			MixHash (out + offset, cipherTextLen + 16);
			if (!MixKey (sharedSecret)) return false;
			offset += cipherTextLen + 16;
		}
#endif
		if (!AgreeNonZero (*m_EphemeralKeys, m_RemoteStaticKey, sharedSecret)) // sharedSecret = x25519(besk, apk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect Alice static key");
			return false;
		}
		if (!MixKey (sharedSecret)) return false;
		// calculate hash for zero length
		if (!Encrypt (m_NSRH /* can be anything */, out + offset,
				0)) // encrypt, ciphertext = ENCRYPT(k, n, ZEROLEN, ad)
		{
			LogPrint (eLogWarning, "Garlic: Reply key section AEAD encryption failed");
			return false;
		}
		MixHash (out + offset, 16); // h = SHA256(h || ciphertext)
		offset += 16;
		// KDF for payload
		uint8_t keydata[64];
		i2p::modern::ScopeExit cleanseKeydata ([&keydata] () { OPENSSL_cleanse (keydata, sizeof (keydata)); });
		if (!i2p::crypto::HKDF (m_CK, nullptr, 0, "", keydata)) return false;
		// k_ab = keydata[0:31], k_ba = keydata[32:63]
		auto receiveTagset = std::make_shared<ReceiveRatchetTagSet> (shared_from_this ());
		if (!receiveTagset->DHInitialize (m_CK, keydata) || !receiveTagset->NextSessionTagRatchet ()) return false;
		auto sendTagset = std::make_shared<RatchetTagSet> ();
		if (!sendTagset->DHInitialize (m_CK, keydata + 32) || !sendTagset->NextSessionTagRatchet ()) return false;
		uint8_t payloadKey[32];
		i2p::modern::ScopeExit cleansePayloadKey (
			[&payloadKey] () { OPENSSL_cleanse (payloadKey, sizeof (payloadKey)); });
		if (!i2p::crypto::HKDF (keydata + 32, nullptr, 0, "AttachPayloadKDF", payloadKey, 32)) return false;
		// encrypt payload
		if (offset + len + 16 > outLen)
		{
			LogPrint (eLogError, "Garlic: New Session Reply payload does not fit");
			return false;
		}
		uint8_t nonce[12];
		memset (nonce, 0, 12); // seqn = 0
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, len, m_H, 32, payloadKey, nonce, out + offset, len + 16, true)) // encrypt
		{
			LogPrint (eLogWarning, "Garlic: NSR payload section AEAD encryption failed");
			return false;
		}
		// Authenticated build complete: register this split. Earlier tagsets
		// stay registered through their tags, so delayed messages sent before
		// the peer saw this reply still decrypt. Java keeps every NSR split
		// pending until the matching inbound tagset consumes its first tag;
		// the outbound tagset must not follow the newest reply here, because
		// the peer may still be using an earlier one.
		if (deliveryToken)
		{
			// WrapSingleMessage reserved this token under m_StateMutex.
			// A canceled token may be reused by an unrelated retry.
			auto entry = std::ranges::find (m_NSRDeliveries, deliveryToken, &PendingReplyAck::token);
			if (entry == m_NSRDeliveries.end ()) return false;
			entry->receive = receiveTagset;
		}
		if (!GenerateMoreReceiveTags (receiveTagset, owner->GetEffectiveNumRatchetInboundTags ())) return false;
		AddPendingReplyTagset (receiveTagset, sendTagset);
		if (!m_CurrentInboundTagset.lock ()) m_CurrentInboundTagset = receiveTagset;
		return true;
	}

	bool ECIESX25519AEADRatchetSession::HandleNewOutgoingSessionReply (uint8_t * buf, size_t len)
	{
		// we are Alice
		LogPrint (eLogDebug, "Garlic: Reply received");
		auto owner = GetOwner ();
		if (!owner || !m_EphemeralKeys) return false;
		if (len < 8 + 32 + 16 + 16)
		{
			LogPrint (eLogWarning, "Garlic: Reply message is too short ", len);
			return false;
		}
		const uint8_t * tag = buf;
		buf += 8;
		len -= 8; // tag
		uint8_t bepk[32]; // Bob's ephemeral key
		if (!i2p::crypto::GetElligator ()->Decode (buf, bepk))
		{
			LogPrint (eLogError, "Garlic: Can't decode elligator");
			return false;
		}
		buf += 32;
		len -= 32;
		// KDF for Reply Key Section
		auto & noiseState = GetNoiseState ();
		auto savedNoiseState = noiseState;
		i2p::modern::ScopeExit restoreNoiseState (
			[&noiseState, savedNoiseState = std::move (savedNoiseState)] () mutable
			{ noiseState = std::move (savedNoiseState); });
		MixHash (tag, 8); // h = SHA256(h || tag)
		MixHash (bepk, 32); // h = SHA256(h || bepk)
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
		if (!AgreeNonZero (*m_EphemeralKeys, bepk, sharedSecret)) // sharedSecret = x25519(aesk, bepk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect Bob ephemeral key");
			return false;
		}
		if (!MixKey (sharedSecret)) return false;
#if OPENSSL_PQ
		if (m_RemoteStaticKeyType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD)
		{
			// decrypt kem_ciphertext section
			size_t cipherTextLen = i2p::crypto::GetMLKEMCipherTextLen (m_RemoteStaticKeyType);
			if (cipherTextLen + 16 > len || !cipherTextLen)
			{
				LogPrint (eLogWarning, "Garlic: ML-KEM cipher test section is too short ", len, ". Expected ",
					cipherTextLen + 16);
				return false;
			}
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			if (!Decrypt (buf, kemCiphertext.data (), cipherTextLen))
			{
				LogPrint (eLogWarning, "Garlic: Reply ML-KEM ciphertext section AEAD decryption failed");
				return false;
			}
			MixHash (buf, cipherTextLen + 16);
			buf += cipherTextLen + 16;
			len -= cipherTextLen + 16;
			// decaps
			if (!m_PQKeys || !m_PQKeys->Decaps (kemCiphertext.data (), sharedSecret) || IsZeroBuf (sharedSecret, 32))
				return false;
			if (!MixKey (sharedSecret)) return false;
		}
#endif
		if (!owner->Decrypt (bepk, sharedSecret, m_RemoteStaticKeyType)
			|| IsZeroBuf (sharedSecret, 32)) // x25519 (ask, bepk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect local static key for reply type ", m_RemoteStaticKeyType);
			return false;
		}
		if (!MixKey (sharedSecret)) return false;

		// calculate hash for zero length
		if (len < 16)
		{
			LogPrint (eLogWarning, "Garlic: Zero length section is too short ", len);
			return false;
		}
		if (!Decrypt (
				buf, sharedSecret /* can be anything */, 0)) // decrypt, DECRYPT(k, n, ZEROLEN, ad) verification only
		{
			LogPrint (eLogWarning, "Garlic: Reply key section AEAD decryption failed");
			return false;
		}
		MixHash (buf, 16); // h = SHA256(h || ciphertext)
		buf += 16;
		len -= 16;
		// KDF for payload
		uint8_t keydata[64];
		i2p::modern::ScopeExit cleanseKeydata ([&keydata] () { OPENSSL_cleanse (keydata, sizeof (keydata)); });
		if (!i2p::crypto::HKDF (m_CK, nullptr, 0, "", keydata)) return false;
		// Every reply (a retransmission carries a fresh ephemeral key)
		// derives a new split. Install it only after the payload is
		// authenticated. k_ab = keydata[0:31], k_ba = keydata[32:63]
		auto sendTagset = std::make_shared<RatchetTagSet> ();
		if (!sendTagset->DHInitialize (m_CK, keydata) || !sendTagset->NextSessionTagRatchet ()) return false;
		auto receiveTagset = std::make_shared<ReceiveRatchetTagSet> (shared_from_this ());
		if (!receiveTagset->DHInitialize (m_CK, keydata + 32) || !receiveTagset->NextSessionTagRatchet ()) return false;
		if (!i2p::crypto::HKDF (keydata + 32, nullptr, 0, "AttachPayloadKDF", keydata, 32)) return false;
		// decrypt payload
		if (len < 16)
		{
			LogPrint (eLogWarning, "Garlic: Payload section is too short ", len);
			return false;
		}
		uint8_t nonce[12];
		memset (nonce, 0, 12); // seqn = 0
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				buf, len - 16, m_H, 32, keydata, nonce, buf, len - 16, false)) // decrypt
		{
			LogPrint (eLogWarning, "Garlic: Payload section AEAD decryption failed");
			return false;
		}

		// Parse the complete reply before committing the new split or
		// delivering any clove. Java discards an NSR with invalid block
		// framing/DateTime/order as a unit. An NSR may only carry DateTime,
		// Garlic, Options and Padding, so a Termination block can never reach
		// RemoveECIESx25519Session from here.
		if (!ValidateNewSessionReplyPayload (buf, len - 16))
		{
			LogPrint (eLogWarning, "Garlic: Invalid New Session Reply payload");
			return false;
		}

		if (!GenerateMoreReceiveTags (receiveTagset, owner->GetEffectiveNumRatchetInboundTags ())) return false;
		const bool firstReply = (m_State == eSessionStateNewSessionSent);
		if (firstReply)
		{
			// Java RatchetSKM.updateSession (Alice) adopts the first NSR split
			// immediately and clears the pending list.
			SetSendTagset (sendTagset);
			ClearPendingReplyTagsets ();
			m_CurrentInboundTagset = receiveTagset;
		}
		else
		{
			// A delayed/out-of-order NSR must not rewind the outbound tagset.
			// Keep its split pending; the matching inbound tagset promotes it
			// only if the peer actually selected this split.
			AddPendingReplyTagset (receiveTagset, sendTagset);
			if (!m_CurrentInboundTagset.lock ()) m_CurrentInboundTagset = receiveTagset;
		}
		if (firstReply)
		{
			m_State = eSessionStateEstablished;
			// A delayed NSR cannot acknowledge a later LeaseSet. Resolve
			// the initial clove before a callback can publish a new one.
			if (IsLeaseSetNonConfirmed ()) ConfirmLeaseSetSubmission (0);
			// don't delete m_EphemeralKey and m_PQKeys because delayed NSR's
			// might come done in CleanupReceiveNSRKeys called from NSR tagset
			// destructor
			m_SessionCreatedTimestamp = i2p::util::GetSecondsSinceEpoch ();
			owner->AddECIESx25519Session (
				RatchetSessionKey (m_RemoteStaticKeyType, m_RemoteStaticKey), shared_from_this ());
		}
		m_LastActivityTimestamp = i2p::util::GetSecondsSinceEpoch ();
		HandlePayload (buf, len - 16, nullptr, 0, RatchetPayloadMode::NewSessionReply);

		if (firstReply) NotifyNewSessionDelivery (i2p::util::GetMonotonicMilliseconds ());

		return true;
	}

	bool ECIESX25519AEADRatchetSession::NewExistingSessionMessage (
		const uint8_t * payload, size_t len, uint8_t * out, size_t outLen)
	{
		auto owner = GetOwner ();
		if (!owner || !m_SendTagset || !out || (len && !payload)) return false;
		if (m_SendTagsetExhausted.load (std::memory_order_acquire))
		{
			// Java starts a new Session instead of removing the exhausted one:
			// keep receiving on this object and fail closed for sending.
			LogPrint (eLogDebug, "Garlic: Send tagset ", m_SendTagset->GetTagSetID (), " is exhausted");
			return false;
		}
		if (outLen < 8 || len > outLen - 8 || outLen - 8 - len < 16) return false;
		uint8_t nonce[12];
		auto index = m_SendTagset->GetNextIndex ();
		CreateNonce (index, nonce); // tag's index
		uint64_t tag = m_SendTagset->GetNextSessionTag (owner->GetHKDFContext ());
		if (!tag)
		{
			// The 16-bit index space is used up. Do not remove the session:
			// Destination::GetRoutingSession will create a fresh one and this
			// object stays available for receiving delayed messages.
			LogPrint (
				eLogError, "Garlic: ECIES-X25519-AEAD-Ratchet send tagset is exhausted, a new session is required");
			m_SendTagsetExhausted.store (true, std::memory_order_release);
			return false;
		}
		memcpy (out, &tag, 8);
		// ad = The session tag, 8 bytes
		// ciphertext = ENCRYPT(k, n, payload, ad)
		uint8_t key[32];
		i2p::modern::ScopeExit cleanseKey ([&key] () { OPENSSL_cleanse (key, sizeof (key)); });
		if (!m_SendTagset->GetSymmKey (index, key))
		{
			LogPrint (eLogError, "Garlic: Can't create symmetric key for tag index ", index);
			return false;
		}
		if (!owner->AEADChaCha20Poly1305Encrypt (payload, len, out, 8, key, nonce, out + 8, outLen - 8))
		{
			LogPrint (eLogWarning, "Garlic: Payload section AEAD encryption failed");
			return false;
		}
		if (index >= ECIESX25519_TAGSET_MAX_NUM_TAGS && !m_SendForwardKey)
			NewNextSendRatchet ([] { return i2p::transport::transports.GetNextX25519KeysPair (); });
		return true;
	}

	bool ECIESX25519AEADRatchetSession::HandleExistingSessionMessage (
		uint8_t * buf, size_t len, std::shared_ptr<ReceiveRatchetTagSet> receiveTagset, int index)
	{
		if (len < 8)
		{
			LogPrint (eLogWarning, "Garlic: Existing session message is too short ", len);
			return false;
		}
		uint8_t nonce[12];
		CreateNonce (index, nonce); // tag's index
		len -= 8; // tag
		uint8_t * payload = buf + 8;
		uint8_t key[32];
		i2p::modern::ScopeExit cleanseKey ([&key] () { OPENSSL_cleanse (key, sizeof (key)); });
		if (!receiveTagset || !receiveTagset->GetSymmKey (index, key))
		{
			LogPrint (eLogWarning, "Garlic: Symmetric key for tag index ", index, " is not available");
			return false;
		}
		auto owner = GetOwner ();
		if (!owner) return false;

		if (len < 16 || !owner->AEADChaCha20Poly1305Decrypt (payload, len - 16, buf, 8, key, nonce, payload, len - 16))
		{
			LogPrint (eLogWarning, "Garlic: Payload section AEAD decryption failed");
			return false;
		}
		// Validate the entire payload before applying cloves, ratchet keys,
		// ACKs or termination. A malformed tail must not leave a prefix
		// delivered/applied (Java throws before the callback state is used).
		if (!ValidateRatchetPayload (payload, len - 16))
		{
			LogPrint (eLogWarning, "Garlic: Invalid existing-session payload");
			return false;
		}
		// A known tag alone cannot complete the handshake. Keep the NSR
		// retry state until the first ES message authenticates and parses.
		m_LastActivityTimestamp = i2p::util::GetSecondsSinceEpoch ();
		const bool establishing = m_State == eSessionStateNewSessionReplySent;
		if (establishing)
		{
			m_State = eSessionStateEstablished;
			m_NSRSendTagset.reset ();
			m_EphemeralKeys.reset ();
			m_NSRStateReady = false;
#if OPENSSL_PQ
			m_PQKeys.reset ();
#endif
		}
		// Count every authenticated ES tag and promote a pending next-key
		// tagset only on its first consumed tag, before payload NEXT_KEY
		// processing so a ratchet uses the new current set.
		const bool firstTag = receiveTagset->MarkFirstTagConsumed ();
		receiveTagset->MarkTagConsumed ();
		if (firstTag) HandleFirstInboundTag (receiveTagset);
		if (establishing) NotifyNSRDelivery (receiveTagset, i2p::util::GetMonotonicMilliseconds ());
		HandlePayload (payload, len - 16, receiveTagset, index, RatchetPayloadMode::ExistingSession);
		if (IsTerminated ()) return true;

		// Keep the receive window at the configured (or Java's default 320)
		// tag count. The previous fallback derived a 24..800-tag window from
		// the current index, which does not match any peer's advertised
		// receive window and churned the shared tag budget.
		const int receiveWindow = owner->GetEffectiveNumRatchetInboundTags ();
		int moreTags = 0;
		if (!receiveTagset->HasExpiration () && receiveTagset->GetNextIndex () - index < receiveWindow / 2)
			moreTags = receiveWindow;
		index -= receiveWindow; // trim behind
		if (moreTags > 0) GenerateMoreReceiveTags (receiveTagset, moreTags);
		if (index > 0) receiveTagset->SetTrimBehind (index);
		return true;
	}

	bool ECIESX25519AEADRatchetSession::HandleNextMessage (
		uint8_t * buf, size_t len, std::shared_ptr<ReceiveRatchetTagSet> receiveTagset, int index)
	{
		// One session object can be reached from the destination service, the
		// router service, the client and the transport tag-submission path.
		// Serialize the state machine, tag sets, ACK list and timestamps.
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (!buf || IsTerminated ()) return false;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		if (receiveTagset && (receiveTagset->GetSession ().get () != this
			|| receiveTagset->IsExpired (now) || receiveTagset->IsIndexExpired (index)
			|| (receiveTagset->IsNS () && receiveTagset != m_NSRReceiveTagset.lock ()))) return false;
		switch (m_State)
		{
		case eSessionStateNewSessionReplySent:
			// A discarded reply can still have registered tags during
			// the grace interval, but its outbound split is gone.
			if (!receiveTagset || receiveTagset->IsNS () || receiveTagset->HasExpiration ()) return false;
			return HandleExistingSessionMessage (buf, len, receiveTagset, index);
		case eSessionStateEstablished:
			if (!receiveTagset) return false;
			if (receiveTagset->IsNS ())
			{
				if (!HandleNewOutgoingSessionReply (buf, len)) return false;
				if (!IsTerminated () && receiveTagset->GetNextIndex () - index < ECIESX25519_NSR_NUM_GENERATED_TAGS / 2)
					GenerateMoreReceiveTags (receiveTagset, ECIESX25519_NSR_NUM_GENERATED_TAGS);
				return true;
			}
			return HandleExistingSessionMessage (buf, len, receiveTagset, index);
		case eSessionStateNew: return !receiveTagset && HandleNewIncomingSession (buf, len);
		case eSessionStateNewSessionSent:
			return receiveTagset && receiveTagset->IsNS () && HandleNewOutgoingSessionReply (buf, len);
		default: return false;
		}
	}

	std::shared_ptr<I2NPMessage> ECIESX25519AEADRatchetSession::WrapSingleMessage (
		std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options)
	{
		// Serialized with the receive path: the send tagset, ratchet keys,
		// ACK list and LeaseSet bookkeeping are shared with
		// HandleNextMessage.
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (IsTerminated () || (msg && !msg->HasHeader ())) return nullptr;
		auto owner = GetOwner ();
		if (!owner) return nullptr;
		if (m_State == eSessionStateEstablished && !m_SendTagset)
		{
			// No inbound tag has promoted a New Session Reply split yet. Use
			// the oldest pending one instead of failing to build a payload.
			auto fallback = TakeFallbackPendingSendTagset ();
			if (fallback) SetSendTagset (std::move (fallback));
		}
		auto payload = std::make_unique<uint8_t[]> (I2NP_MAX_MESSAGE_SIZE);
		const auto initialState = m_State;
		PreparedPayload prepared;
		size_t len = CreatePayload (msg, initialState != eSessionStateEstablished, payload.get (),
			options.bundleLeaseSet, options.deliveryToken, prepared);
		if (!len) return nullptr;
		bool correlationReserved = false;
		if (options.deliveryToken)
		{
			if (initialState == eSessionStateEstablished)
			{
				if (!prepared.deliveryAckRequest
					|| !ReserveDeliveryAck (
						prepared.deliveryAckId, options.deliveryToken, options.deliveryTimeoutMilliseconds))
				{
					LogPrint (eLogWarning, "Garlic: Too many or duplicate delivery acknowledgement requests");
					return nullptr;
				}
				correlationReserved = true;
			}
			else if (initialState == eSessionStateNew || initialState == eSessionStateNewSessionReceived
				|| initialState == eSessionStateNewSessionReplySent)
			{
				if (!ReserveSessionDelivery (
						static_cast<int> (initialState), options.deliveryToken, options.deliveryTimeoutMilliseconds))
				{
					LogPrint (eLogWarning, "Garlic: Too many pending session delivery acknowledgements");
					return nullptr;
				}
				correlationReserved = true;
			}
		}
		// A throwing allocation inside WrapPayload must release exactly
		// the same correlation as a rejected wrap.
		i2p::modern::ScopeExit rollback ([&] ()
			{
				if (!correlationReserved) return;
				if (initialState == eSessionStateEstablished)
					EraseDeliveryAck (prepared.deliveryAckId, options.deliveryToken);
				else
					RollbackSessionDelivery (static_cast<int> (initialState), options.deliveryToken);
			});
		auto wrapped = WrapPayload (payload.get (), len, prepared.deliveryToken);
		if (!wrapped) return nullptr;
		// Commit ACK consumption, ACK-request state and the local send
		// timestamp only after the complete I2NP packet was produced.
		CommitPreparedPayload (prepared);
		rollback.dismiss ();
		return wrapped;
	}

	std::vector<std::shared_ptr<I2NPMessage>> ECIESX25519AEADRatchetSession::WrapMultipleMessages (
		const std::vector<std::shared_ptr<const I2NPMessage>> & msgs)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (IsTerminated ()) return {};
		for (const auto & msg : msgs)
			if (msg && !msg->HasHeader ()) return {};
		if (m_State != eSessionStateEstablished) return GarlicRoutingSession::WrapMultipleMessages (msgs);

		std::vector<std::shared_ptr<I2NPMessage>> ret;
		if (!msgs.empty ())
		{
			// Only the first wrapped packet carries session blocks (DateTime,
			// LeaseSet, ACK/ACK_REQUEST and NEXT_KEY); WrapSingleMessage stages
			// and commits that state after the packet succeeds. The remaining
			// batches carry cloves only and cannot duplicate or consume ACKs.
			ret.push_back (WrapSingleMessage (msgs[0]));
			if (msgs.size () > 1)
			{
				// Check ownership before building the batch; each
				// WrapPayload acquires its own lease for its scope.
				{
					auto owner = GetOwner ();
					if (!owner) return ret;
				}
				auto payloadBuffer = std::make_unique<uint8_t[]> (I2NP_MAX_MESSAGE_SIZE);
				uint8_t * payload = payloadBuffer.get ();
				size_t len = 0;
				// Keep our own batch inside the receiver-side clove bound so a
				// legitimate multi-message batch is never rejected by the peer.
				unsigned int cloves = 0;
				auto it = msgs.begin ();
				it++;
				while (it != msgs.end ())
				{
					if (*it != nullptr)
					{
						// These cloves are delivered locally (alwaysLocal), so
						// no destination hash is added.
						const size_t cloveOverhead = 13;
						if (len && ((*it)->GetPayloadLength () + cloveOverhead + len > ECIESX25519_OPTIMAL_PAYLOAD_SIZE
							|| cloves >= static_cast<unsigned int> (I2NP_MAX_CLOVES)))
						{
							auto paddingSize = GetNextPaddingSize (len);
							if (paddingSize)
							{
								const auto added
									= CreatePaddingClove (paddingSize, payload + len, I2NP_MAX_MESSAGE_SIZE - len);
								if (!added)
								{
									LogPrint (eLogWarning, "Garlic: Dropping oversized batch before padding");
									return ret;
								}
								len += added;
							}
							ret.push_back (WrapPayload (payload, len));
							len = 0;
							cloves = 0;
						}
						const auto added = CreateGarlicClove (*it, payload + len, I2NP_MAX_MESSAGE_SIZE - len, true);
						len += added;
						if (added) cloves++;
					}
					it++;
				}
				if (len > 0)
				{
					auto paddingSize = GetNextPaddingSize (len);
					if (paddingSize)
					{
						const auto added = CreatePaddingClove (paddingSize, payload + len, I2NP_MAX_MESSAGE_SIZE - len);
						if (!added)
						{
							LogPrint (eLogWarning, "Garlic: Dropping oversized final batch before padding");
							return ret;
						}
						len += added;
					}
					ret.push_back (WrapPayload (payload, len));
				}
			}
		}
		return ret;
	}

	std::shared_ptr<I2NPMessage> ECIESX25519AEADRatchetSession::WrapPayload (
		const uint8_t * payload, size_t len, uint32_t deliveryToken)
	{
#if OPENSSL_PQ
		auto m = NewI2NPMessage (len
			+ (m_State == eSessionStateEstablished ? 28
												   : i2p::crypto::GetMLKEMPublicKeyLen (m_RemoteStaticKeyType) + 116));
#else
		auto m = NewI2NPMessage (len + 100); // 96 + 4
#endif
		if (!m) return nullptr;
		m->Align (12); // in order to get buf aligned to 16 (12 + 4)
		uint8_t * buf = m->GetPayload () + 4; // 4 bytes for length
		const size_t used = static_cast<size_t> (buf - m->buf);
		if (used >= m->maxLen) return nullptr;
		const size_t capacity = m->maxLen - used;

		// Obtain the random I2NP ID before publishing a receive window
		// or advancing the send tagset. Finish the size and checksum
		// only when the encrypted payload is available.
		m->FillI2NPMessageHeader (eI2NPGarlic, 0, false);
		switch (m_State)
		{
		case eSessionStateEstablished:
			if (m_SendTagsetExhausted.load (std::memory_order_acquire)) return nullptr;
			if (!m_SendTagset)
			{
				// No inbound tag has promoted a New Session Reply split yet.
				// Fall back to the oldest pending split instead of stalling.
				auto fallback = TakeFallbackPendingSendTagset ();
				if (fallback) SetSendTagset (std::move (fallback));
			}
			if (!NewExistingSessionMessage (payload, len, buf, capacity)) return nullptr;
			len += 24;
			break;
		case eSessionStateNew:
			if (!NewOutgoingSessionMessage (payload, len, buf, capacity)) return nullptr;
			len += 96;
#if OPENSSL_PQ
			if (m_RemoteStaticKeyType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD)
				len += i2p::crypto::GetMLKEMPublicKeyLen (m_RemoteStaticKeyType) + 16;
#endif
			break;
		case eSessionStateNewSessionReceived:
		case eSessionStateNewSessionReplySent:
			if (!CreateNewSessionReplyMessage (payload, len, buf, capacity, deliveryToken)) return nullptr;
			len += 72;
#if OPENSSL_PQ
			if (m_RemoteStaticKeyType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD)
				len += i2p::crypto::GetMLKEMCipherTextLen (m_RemoteStaticKeyType) + 16;
#endif
			break;
		default: return nullptr;
		}

		htobe32buf (m->GetPayload (), static_cast<uint32_t> (len));
		m->len += len + 4;
		m->UpdateSize ();
		m->UpdateChks ();
		if (m_State == eSessionStateNew)
			m_State = eSessionStateNewSessionSent;
		else if (m_State == eSessionStateNewSessionReceived)
		{
			m_State = eSessionStateNewSessionReplySent;
			m_SessionCreatedTimestamp = i2p::util::GetSecondsSinceEpoch ();
		}
		return m;
	}

	size_t ECIESX25519AEADRatchetSession::CreatePayload (std::shared_ptr<const I2NPMessage> msg, bool first,
		uint8_t * payload, bool bundleLeaseSet, uint32_t deliveryToken, PreparedPayload & prepared)
	{
		prepared = { };
		if (!payload) return 0;
		if (!first && !m_SendTagset) return 0;
		const uint64_t ts = i2p::util::GetMillisecondsSinceEpoch ();
		const uint64_t monotonicTs = i2p::util::GetMonotonicMilliseconds ();
		size_t payloadLen = 0;
		bool sendAckRequest = false;
		bool leaseSetSubmission = false;
		// Stage ACK-request and LeaseSet bookkeeping until the complete
		// wrapped packet is available; failures must leave live state intact.
		uint32_t ackRequestMsgID = m_AckRequestMsgID;
		int ackRequestNumAttempts = m_AckRequestNumAttempts;
		bool deliveryAckRequest = false;
		uint32_t deliveryAckId = 0;
		if (!first && deliveryToken && m_State == eSessionStateEstablished)
		{
			if (!m_SendTagset->TryGetMsgID (deliveryAckId))
			{
				LogPrint (eLogError, "Garlic: Can't request an ACK for this message tag index");
				return 0;
			}
			deliveryAckRequest = true;
		}
		if (first) payloadLen += 7; // datatime
		if (msg)
		{
			payloadLen += msg->GetPayloadLength () + 13;
			if (m_Destination) payloadLen += 32;
		}
		auto leaseSetStatus = GetLeaseSetUpdateStatus ();
		bool leaseSetExpired = false;
		if (leaseSetStatus == eLeaseSetSubmitted && ts > GetLeaseSetSubmissionTime () + LEASESET_CONFIRMATION_TIMEOUT)
		{
			// Stage the expired-submission transition; commit it only after
			// the payload is wrapped.
			leaseSetStatus = eLeaseSetUpdated;
			leaseSetExpired = true;
		}
		// Only the optional DatabaseStore clove is suppressed.
		// Keep the update pending and all NS/NSR fields intact.
		std::shared_ptr<const i2p::data::LocalLeaseSet> leaseSet;
		if (bundleLeaseSet && leaseSetStatus == eLeaseSetUpdated)
		{
			auto owner = GetOwner ();
			if (owner) leaseSet = owner->GetLeaseSet ();
		}
		if (leaseSet)
		{
			payloadLen += leaseSet->GetBufferLen () + DATABASE_STORE_HEADER_SIZE + 13;
			if (m_State == eSessionStateNew)
			{
				// The initial reply implicitly acknowledges this clove.
				// No ACK_REQUEST is encoded in the handshake.
				leaseSetSubmission = true;
				ackRequestMsgID = 0;
			}
			else if (!first)
			{
				// ack request for LeaseSet; the submission state is committed
				// only after the clove has actually been written. If the
				// tagset ID is too wide for the ACK wire field, send the
				// LeaseSet without an acknowledgment the peer cannot return.
				uint32_t msgID;
				if (m_SendTagset->TryGetMsgID (msgID))
				{
					ackRequestMsgID = msgID;
					sendAckRequest = true;
					leaseSetSubmission = true;
				}
				else
					LogPrint (eLogWarning, "Garlic: Can't request an ACK for this LeaseSet tagset");
			}
		}
		if (!sendAckRequest && !first
			&& ((!ackRequestMsgID && monotonicTs > m_LastAckRequestSendTime + m_AckRequestInterval)
				|| (ackRequestMsgID
					&& monotonicTs > m_LastAckRequestSendTime
							+ LEASESET_CONFIRMATION_TIMEOUT))) // previous request failed. try again
		{
			// not LeaseSet
			ackRequestMsgID = m_SendTagset->GetMsgID ();
			if (ackRequestMsgID)
			{
				ackRequestNumAttempts++;
				sendAckRequest = true;
			}
		}
		// A caller-correlated delivery always requests one ACK for this
		// message's own wire id, even when another obligation exists. The
		// wire format carries one ACK_REQUEST block per payload.
		if (deliveryAckRequest) sendAckRequest = true;
		if (sendAckRequest) payloadLen += 4;
		// Java RatchetSKM drains at most MAX_SEND_ACKS per message; sending
		// an unbounded ACK block can overflow I2NP_MAX_MESSAGE_SIZE and stop
		// the session from ever sending again.
		const size_t numAcks = std::min<size_t> (m_AckRequests.size (), ECIESX25519_MAX_ACKS_PER_MESSAGE);
		if (numAcks) payloadLen += numAcks * 4 + 3;
		if (m_SendReverseKey)
		{
			payloadLen += 6;
			if (m_NextReceiveRatchet->newKey) payloadLen += 32;
		}
		if (m_SendForwardKey)
		{
			payloadLen += 6;
			if (m_NextSendRatchet->newKey) payloadLen += 32;
		}
		uint8_t paddingSize = 0;
		if (payloadLen
			|| monotonicTs > m_LastSentTimestamp.load (std::memory_order_relaxed) + ECIESX25519_SEND_INACTIVITY_TIMEOUT)
		{
			paddingSize = GetNextPaddingSize (payloadLen);
			if (paddingSize) payloadLen += paddingSize + 3;
		}
		if (m_State == eSessionStateNew)
		{
			// A New Session envelope is the 32-byte elligator ephemeral key,
			// the 48-byte encrypted static section (plus an optional ML-KEM
			// section, also 16-byte aligned) and the payload with its 16-byte
			// tag: 96 bytes in total, a multiple of 16. The outer garlic length
			// is therefore 2 (mod 16) exactly when the payload length is, and
			// HandleGarlicMessage treats that residue as a 514-byte ElGamal/AES
			// block, so the handshake would be offered to the ElGamal decryptor
			// first. Java pads the New Session out of that residue. A Padding
			// block is already the last block of the payload, so one extra byte
			// is enough and no second padding block is ever written.
			if ((payloadLen % 16) == 2 && payloadLen + 4 <= I2NP_MAX_MESSAGE_SIZE)
			{
				if (paddingSize)
				{
					paddingSize++;
					payloadLen++;
				}
				else
				{
					paddingSize = 1;
					payloadLen += 4;
				}
			}
		}
		if (payloadLen)
		{
			if (payloadLen > I2NP_MAX_MESSAGE_SIZE)
			{
				LogPrint (eLogError, "Garlic: Payload length ", payloadLen, " is too long");
				return 0;
			}
			size_t offset = 0;
			// DateTime
			if (first)
			{
				payload[offset] = eECIESx25519BlkDateTime;
				offset++;
				htobe16buf (payload + offset, 4);
				offset += 2;
				htobe32buf (payload + offset, static_cast<uint32_t> (ts / 1000));
				offset += 4; // in seconds
			}
			// LeaseSet
			if (leaseSet)
			{
				const auto added = CreateLeaseSetClove (leaseSet, ts, payload + offset, payloadLen - offset);
				if (!added)
				{
					// Do not encrypt a payload with an unwritten clove slot.
					LogPrint (eLogError, "Garlic: Can't write the LeaseSet clove");
					return 0;
				}
				offset += added;
			}
			// ack request
			if (sendAckRequest)
			{
				payload[offset] = eECIESx25519BlkAckRequest;
				offset++;
				htobe16buf (payload + offset, 1);
				offset += 2;
				payload[offset] = 0;
				offset++; // flags
			}
			// msg
			if (msg)
			{
				const auto added = CreateGarlicClove (msg, payload + offset, payloadLen - offset);
				if (!added)
				{
					LogPrint (eLogError, "Garlic: Can't write the message clove");
					return 0;
				}
				offset += added;
			}
			// ack
			if (numAcks)
			{
				payload[offset] = eECIESx25519BlkAck;
				offset++;
				htobe16buf (payload + offset, static_cast<uint16_t> (numAcks * 4));
				offset += 2;
				auto it = m_AckRequests.begin ();
				for (size_t i = 0; i < numAcks; i++)
				{
					const auto & request = *it;
					htobe16buf (payload + offset, static_cast<uint16_t> (std::get<0> (request)));
					offset += 2;
					htobe16buf (payload + offset, static_cast<uint16_t> (std::get<1> (request)));
					offset += 2;
					++it;
				}
			}
			// next keys
			if (m_SendReverseKey)
			{
				prepared.sentReverseKey = true;
				payload[offset] = eECIESx25519BlkNextKey;
				offset++;
				htobe16buf (payload + offset, m_NextReceiveRatchet->newKey ? 35 : 3);
				offset += 2;
				payload[offset] = ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG;
				int keyID = m_NextReceiveRatchet->keyID - 1;
				if (m_NextReceiveRatchet->newKey)
				{
					payload[offset] |= ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG;
					keyID++;
				}
				offset++; // flag
				htobe16buf (payload + offset, static_cast<uint16_t> (keyID));
				offset += 2; // keyid
				if (m_NextReceiveRatchet->newKey)
				{
					memcpy (payload + offset, m_NextReceiveRatchet->key->GetPublicKey (), 32);
					offset += 32; // public key
				}
			}
			if (m_SendForwardKey)
			{
				payload[offset] = eECIESx25519BlkNextKey;
				offset++;
				htobe16buf (payload + offset, m_NextSendRatchet->newKey ? 35 : 3);
				offset += 2;
				payload[offset] = m_NextSendRatchet->newKey ? ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG
															: ECIESX25519_NEXT_KEY_REQUEST_REVERSE_KEY_FLAG;
				// A reused old key always requests a reverse key; the first
				// new key also does (Java RatchetTagSet.getNextKey()).
				if (!m_NextSendRatchet->newKey || !m_NextSendRatchet->keyID)
					payload[offset] |= ECIESX25519_NEXT_KEY_REQUEST_REVERSE_KEY_FLAG;
				offset++; // flag
				htobe16buf (payload + offset, static_cast<uint16_t> (m_NextSendRatchet->keyID));
				offset += 2; // keyid
				if (m_NextSendRatchet->newKey)
				{
					memcpy (payload + offset, m_NextSendRatchet->key->GetPublicKey (), 32);
					offset += 32; // public key
				}
			}
			// padding
			if (paddingSize)
			{
				const auto added = CreatePaddingClove (paddingSize, payload + offset, payloadLen - offset);
				if (!added) return 0;
				offset += added;
			}
			if (offset != payloadLen) return 0;
			prepared.localTimestamp = monotonicTs;
			prepared.leaseSetSubmissionTime = ts;
			prepared.ackRequestMsgID = ackRequestMsgID;
			prepared.ackRequestNumAttempts = ackRequestNumAttempts;
			prepared.deliveryToken = deliveryToken;
			prepared.deliveryAckId = deliveryAckId;
			prepared.deliveryAckRequest = deliveryAckRequest;
			prepared.numAcks = numAcks;
			prepared.sendAckRequest = sendAckRequest;
			prepared.leaseSetExpired = leaseSetExpired;
			prepared.leaseSetSubmission = leaseSetSubmission;
		}
		return payloadLen;
	}

	void ECIESX25519AEADRatchetSession::CommitPreparedPayload (const PreparedPayload & prepared)
	{
		// Caller holds m_StateMutex. No allocation or fallible operation runs
		// here, so committing a successfully wrapped packet cannot throw.
		m_LastSentTimestamp.store (prepared.localTimestamp, std::memory_order_relaxed);
		for (size_t i = 0; i < prepared.numAcks && !m_AckRequests.empty (); ++i) m_AckRequests.pop_front ();
		if (prepared.sendAckRequest) m_LastAckRequestSendTime = prepared.localTimestamp;
		if (prepared.sentReverseKey && m_SendReverseKey
			&& ++m_ReverseKeySendCount > ECIESX25519_REVERSE_KEY_RETRIES)
			m_SendReverseKey = false;
		m_AckRequestMsgID = prepared.ackRequestMsgID;
		m_AckRequestNumAttempts = prepared.ackRequestNumAttempts;
		if (prepared.leaseSetExpired)
		{
			SetLeaseSetUpdateStatus (eLeaseSetUpdated);
			RetireUnconfirmedLeaseSetPath ();
		}
		if (prepared.leaseSetSubmission)
		{
			SetLeaseSetUpdateStatus (eLeaseSetSubmitted);
			SetLeaseSetUpdateMsgID (prepared.ackRequestMsgID);
			SetLeaseSetSubmissionTime (prepared.leaseSetSubmissionTime);
		}
	}

	uint8_t ECIESX25519AEADRatchetSession::GetNextPaddingSize (size_t payloadLen)
	{
		uint8_t paddingSize = 0;
		int delta = (int)ECIESX25519_OPTIMAL_PAYLOAD_SIZE - (int)payloadLen;
		if (delta < 0 || delta > 3) // don't create padding if we are close to optimal size
		{
			// The padding length is attacker-visible on the wire, so it comes
			// from the CSPRNG rather than the shared seeded generator (which is
			// not thread-safe either).
			uint8_t rnd = 0;
			if (RAND_bytes (&rnd, 1) != 1)
			{
				LogPrint (eLogError, "Garlic: Can't generate padding size");
				return 0;
			}
			paddingSize = rnd % 16; // 0 - 15
			if (delta > 3)
			{
				delta -= 3;
				if (paddingSize >= delta) paddingSize %= delta;
			}
			paddingSize++;
		}
		return paddingSize;
	}

	size_t ECIESX25519AEADRatchetSession::CreateGarlicClove (
		std::shared_ptr<const I2NPMessage> msg, uint8_t * buf, size_t len, bool alwaysLocal)
	{
		if (!msg) return 0;
		// The clove length is a 16-bit wire field.
		// Local cloves omit the destination even on a session that has
		// one. Count only the bytes written into the reusable batch buffer.
		const size_t destinationOverhead = !alwaysLocal && m_Destination ? 32 : 0;
		if (msg->GetPayloadLength () > 0xFFFF - 10 - destinationOverhead) return 0;
		const auto cloveSize = static_cast<uint16_t> (msg->GetPayloadLength () + 10 + destinationOverhead);
		if (len < static_cast<size_t> (cloveSize) + 3) return 0;
		buf[0] = eECIESx25519BlkGalicClove; // clove type
		htobe16buf (buf + 1, cloveSize); // size
		buf += 3;
		if (destinationOverhead)
		{
			*buf = (eGarlicDeliveryTypeDestination << 5);
			memcpy (buf + 1, *m_Destination, 32);
			buf += 32;
		}
		else
			*buf = 0;
		buf++; // flag and delivery instructions
		*buf = msg->GetTypeID (); // I2NP msg type
		htobe32buf (buf + 1, msg->GetMsgID ()); // msgID
		htobe32buf (buf + 5, GetCompactI2NPExpirationSeconds (msg->GetExpiration ())); // expiration in seconds
		memcpy (buf + 9, msg->GetPayload (), msg->GetPayloadLength ());
		return cloveSize + 3;
	}

	size_t ECIESX25519AEADRatchetSession::CreateLeaseSetClove (
		std::shared_ptr<const i2p::data::LocalLeaseSet> ls, uint64_t ts, uint8_t * buf, size_t len)
	{
		if (!ls || ls->GetStoreType () != i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2
			|| !ls->GetIdentity () || !ls->GetBuffer () || !ls->GetBufferLen ()
			|| ls->GetBufferLen () > 0xFFFF - 10 - DATABASE_STORE_HEADER_SIZE)
		{
			LogPrint (eLogError, "Garlic: Invalid LeaseSet clove");
			return 0;
		}
		uint16_t cloveSize
			= static_cast<uint16_t> (1 + 9 + DATABASE_STORE_HEADER_SIZE + ls->GetBufferLen ()); // to local
		if (len < static_cast<size_t> (cloveSize) + 3) return 0;
		buf[0] = eECIESx25519BlkGalicClove; // clove type
		htobe16buf (buf + 1, cloveSize); // size
		buf += 3;
		*buf = 0;
		buf++; // flag and delivery instructions
		*buf = eI2NPDatabaseStore;
		buf++; // I2NP msg type
		if (RAND_bytes (buf, 4) != 1)
		{
			LogPrint (eLogError, "Garlic: Can't generate the LeaseSet message ID");
			return 0;
		}
		buf += 4; // msgID
		const uint64_t expiration = ts > UINT64_MAX - I2NP_MESSAGE_EXPIRATION_TIMEOUT
			? UINT64_MAX
			: ts + I2NP_MESSAGE_EXPIRATION_TIMEOUT;
		htobe32buf (buf, GetCompactI2NPExpirationSeconds (expiration));
		buf += 4; // expiration
		// payload
		memcpy (buf + DATABASE_STORE_KEY_OFFSET, ls->GetStoreHash (), 32);
		buf[DATABASE_STORE_TYPE_OFFSET] = i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2;
		memset (buf + DATABASE_STORE_REPLY_TOKEN_OFFSET, 0, 4); // replyToken = 0
		buf += DATABASE_STORE_HEADER_SIZE;
		memcpy (buf, ls->GetBuffer (), ls->GetBufferLen ());

		return cloveSize + 3;
	}

	size_t ECIESX25519AEADRatchetSession::CreatePaddingClove (uint8_t paddingSize, uint8_t * buf, size_t len)
	{
		if (!buf || len < static_cast<size_t> (paddingSize) + 3)
		{
			LogPrint (eLogWarning, "Garlic: Padding does not fit in the payload buffer");
			return 0;
		}
		buf[0] = eECIESx25519BlkPadding;
		htobe16buf (buf + 1, paddingSize);
		memset (buf + 3, 0, paddingSize);
		return paddingSize + 3;
	}

	bool ECIESX25519AEADRatchetSession::GenerateMoreReceiveTags (
		const ReceiveRatchetTagSetPtr & receiveTagset, int numTags)
	{
		auto owner = GetOwner ();
		if (!owner || !receiveTagset || numTags <= 0) return false;
		// A new window abandoned by a throwing allocation must not
		// leave unbounded receive tags for an unpublished split.
		const bool fresh = !receiveTagset->GetNextIndex ();
		auto rollback = i2p::modern::ScopeExit (
			[&]
			{
				if (fresh) receiveTagset->ExpireAfter (0);
			});
		int admitted = 0;
		for (; admitted < numTags; ++admitted)
		{
			if (!owner->AddECIESx25519SessionNextTag (receiveTagset)) break;
		}
		rollback.dismiss ();
		return admitted > 0;
	}

	bool ECIESX25519AEADRatchetSession::CheckExpired (uint64_t ts)
	{
		return CheckExpiredImpl (ts, i2p::util::GetMonotonicMilliseconds ());
	}

	bool ECIESX25519AEADRatchetSession::CheckExpiredImpl (uint64_t ts, uint64_t monotonicMs)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		CleanupUnconfirmedLeaseSet (ts);
		ExpirePendingReplyTagsets (ts);
		PruneDeliveryAcks (monotonicMs);
		// Drop inbound ACK obligations that outlived their dedicated bounded
		// lifetime. This is independent of the outbound ACK-request interval
		// and uses monotonic milliseconds so NTP wall-clock jumps cannot
		// discard or retain pending ACKs.
		if (!m_AckRequests.empty ())
		{
			const uint64_t timeoutMs = ECIESX25519_INBOUND_ACK_OBLIGATION_TIMEOUT * 1000ULL;
			std::erase_if (m_AckRequests,
				[monotonicMs, timeoutMs] (const auto & request)
				{
					const uint64_t createdAt = std::get<2> (request);
					return monotonicMs > createdAt && monotonicMs - createdAt > timeoutMs;
				});
		}
		if (!m_Destination && ts > m_LastActivityTimestamp + ECIESX25519_SESSION_CREATE_TIMEOUT)
		{
			ResetInboundRatchetState ();
			return true; // m_LastActivityTimestamp is NS receive time
		}
		if (m_State != eSessionStateEstablished && m_SessionCreatedTimestamp
			&& ts > m_SessionCreatedTimestamp + ECIESX25519_SESSION_ESTABLISH_TIMEOUT)
		{
			ResetInboundRatchetState ();
			return true;
		}
		const uint64_t sendExpirationMs = ECIESX25519_SEND_EXPIRATION_TIMEOUT * 1000ULL;
		const uint64_t lastSent = m_LastSentTimestamp.load (std::memory_order_relaxed);
		const bool sendExpired = monotonicMs > lastSent && monotonicMs - lastSent > sendExpirationMs;
		if (ts > m_LastActivityTimestamp + ECIESX25519_RECEIVE_EXPIRATION_TIMEOUT // seconds
			&& sendExpired) // monotonic milliseconds
		{
			ResetInboundRatchetState ();
			return true;
		}
		return false;
	}

	RouterIncomingRatchetSession::RouterIncomingRatchetSession (const i2p::crypto::NoiseSymmetricState & initState)
		: ECIESX25519AEADRatchetSession (&i2p::context, false)
	{
		SetLeaseSetUpdateStatus (eLeaseSetDoNotSend);
		SetNoiseState (initState);
	}

	bool RouterIncomingRatchetSession::HandleNextMessage (const uint8_t * buf, size_t len)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		auto owner = GetOwner ();
		if (!owner) return false;
		// 32-byte ephemeral key, payload with a mandatory DateTime block and
		// the 16-byte MAC (Java ECIESAEADEngine.MIN_NS_N_SIZE = 55).
		if (len < 32 + 7 + 16)
		{
			LogPrint (eLogWarning, "Garlic: Message for router is too short ", len);
			return false;
		}
		std::array<uint8_t, 32> ephemeral;
		memcpy (ephemeral.data (), buf, ephemeral.size ());
		m_CurrentNoiseState = GetNoiseState ();
		// we are Bob
		m_CurrentNoiseState.MixHash (buf, 32);
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
		if (!owner->Decrypt (buf, sharedSecret, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			|| IsZeroBuf (sharedSecret, 32)) // x25519(bsk, aepk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect N ephemeral public key");
			return false;
		}
		if (!m_CurrentNoiseState.MixKey (sharedSecret)) return false;
		buf += 32;
		len -= 32;
		if (len < 16)
		{
			LogPrint (eLogWarning, "Garlic: Payload for router is too short ", len);
			return false;
		}
		uint8_t nonce[12];
		CreateNonce (0, nonce);
		std::vector<uint8_t> payload (len - 16);
		if (!i2p::crypto::AEADChaCha20Poly1305 (buf, len - 16, m_CurrentNoiseState.m_H, 32,
				m_CurrentNoiseState.m_CK + 32, nonce, payload.data (), len - 16, false)) // decrypt
		{
			LogPrint (eLogWarning, "Garlic: Payload for router AEAD verification failed");
			return false;
		}
		if (!ValidateNewSessionPayload (payload.data (), payload.size ()))
		{
			LogPrint (eLogWarning, "Garlic: Invalid ECIES-X25519 message payload for router");
			return false;
		}
		{
			const auto now = i2p::util::GetSecondsSinceEpoch ();
			std::lock_guard<std::mutex> replayLock (m_EphemeralReplayMutex);
			constexpr uint64_t REPLAY_WINDOW = 600;
			while (!m_EphemeralReplay.empty () && now > m_EphemeralReplay.front ().second + REPLAY_WINDOW)
				m_EphemeralReplay.pop_front ();
			for (const auto & entry : m_EphemeralReplay)
				if (entry.first == ephemeral)
				{
					LogPrint (eLogWarning, "Garlic: Duplicate router N ephemeral key ignored");
					return false;
				}
			constexpr size_t MAX_REPLAY_ENTRIES = 256;
			if (m_EphemeralReplay.size () >= MAX_REPLAY_ENTRIES) m_EphemeralReplay.pop_front ();
			m_EphemeralReplay.emplace_back (ephemeral, now);
		}
		HandlePayload (payload.data (), len - 16, nullptr, 0, RatchetPayloadMode::NewSession);
		return true;
	}

	static size_t CreateGarlicPayload (
		std::shared_ptr<const I2NPMessage> msg, uint8_t * payload, bool datetime, size_t optimalSize)
	{
		size_t len = 0;
		if (datetime)
		{
			// DateTime
			payload[0] = eECIESx25519BlkDateTime;
			htobe16buf (payload + 1, 4);
			htobe32buf (payload + 3, static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ()));
			len = 7;
		}
		// I2NP
		payload += len;
		if (msg->GetPayloadLength () > 0xFFFF - 10) return 0;
		uint16_t cloveSize = static_cast<uint16_t> (msg->GetPayloadLength () + 10);
		payload[0] = eECIESx25519BlkGalicClove; // clove type
		htobe16buf (payload + 1, cloveSize); // size
		payload += 3;
		payload[0] = 0; // flag and delivery instructions
		payload[1] = msg->GetTypeID (); // I2NP msg type
		htobe32buf (payload + 2, msg->GetMsgID ()); // msgID
		htobe32buf (payload + 6, GetCompactI2NPExpirationSeconds (msg->GetExpiration ())); // expiration in seconds
		memcpy (payload + 10, msg->GetPayload (), msg->GetPayloadLength ());
		len += cloveSize + 3;
		payload += cloveSize;
		// padding
		int delta = (int)optimalSize - (int)len;
		if (delta < 0 || delta > 3) // don't create padding if we are close to optimal size
		{
			uint8_t paddingSize = static_cast<uint8_t> (i2p::crypto::RandomBelow (16)); // 0 - 15
			if (delta > 3)
			{
				delta -= 3;
				if (paddingSize > delta) paddingSize %= delta;
			}
			payload[0] = eECIESx25519BlkPadding;
			htobe16buf (payload + 1, paddingSize);
			if (paddingSize) memset (payload + 3, 0, paddingSize);
			len += paddingSize + 3;
		}
		return len;
	}

	std::shared_ptr<I2NPMessage> WrapECIESX25519Message (
		std::shared_ptr<I2NPMessage> msg, const uint8_t * key, uint64_t tag)
	{
		if (!msg || !msg->HasHeader () || !key) return nullptr;
		auto m = NewI2NPMessage (msg->GetPayloadLength () + 128);
		if (!m) return nullptr;
		m->Align (12); // in order to get buf aligned to 16 (12 + 4)
		uint8_t * buf = m->GetPayload () + 4; // 4 bytes for length
		const size_t used = static_cast<size_t> (buf - m->buf);
		if (used >= m->maxLen) return nullptr;
		const size_t capacity = m->maxLen - used;
		size_t offset = 0;
		// tag, clove header/fields, worst-case padding and Poly1305 tag.
		constexpr size_t MAX_PADDING = 18; // 3-byte header + 15 bytes
		constexpr size_t MAX_POLY1305 = 16;
		if (msg->GetPayloadLength () > capacity
			|| capacity - msg->GetPayloadLength () < 8 + 13 + MAX_PADDING + MAX_POLY1305)
		{
			LogPrint (eLogError, "Garlic: Message does not fit the ECIES envelope");
			return nullptr;
		}
		memcpy (buf + offset, &tag, 8);
		offset += 8;
		auto payload = buf + offset;
		size_t len = CreateGarlicPayload (msg, payload, false,
			956); // 1003 - 8 tag - 16 Poly1305 hash - 16 I2NP header - 4 garlic length - 3 local tunnel delivery
		if (!len || len + MAX_POLY1305 > capacity - offset)
		{
			LogPrint (eLogError, "Garlic: Bad ECIES payload length ", len);
			return nullptr;
		}
		uint8_t nonce[12];
		memset (nonce, 0, 12); // n = 0
		if (!i2p::crypto::AEADChaCha20Poly1305 (payload, len, buf, 8, key, nonce, payload, len + 16, true)) // encrypt
		{
			LogPrint (eLogWarning, "Garlic: Payload section AEAD encryption failed");
			return nullptr;
		}
		offset += len + 16;
		htobe32buf (m->GetPayload (), static_cast<uint32_t> (offset));
		m->len += offset + 4;
		m->FillI2NPMessageHeader (eI2NPGarlic);
		if (msg->onDrop)
		{
			// move onDrop to the wrapping I2NP messages
			m->onDrop = msg->onDrop;
			msg->onDrop = nullptr;
		}
		return m;
	}

	std::shared_ptr<I2NPMessage> WrapECIESX25519MessageForRouter (
		std::shared_ptr<I2NPMessage> msg, const uint8_t * routerPublicKey)
	{
		// Noise_N, we are Alice, routerPublicKey is Bob's
		if (!msg || !msg->HasHeader () || !routerPublicKey) return nullptr;
		i2p::crypto::NoiseSymmetricState noiseState;
		i2p::crypto::InitNoiseNState (noiseState, routerPublicKey);
		auto m = NewI2NPMessage (msg->GetPayloadLength () + 128);
		if (!m) return nullptr;
		m->Align (12); // in order to get buf aligned to 16 (12 + 4)
		uint8_t * buf = m->GetPayload () + 4; // 4 bytes for length
		const size_t used = static_cast<size_t> (buf - m->buf);
		if (used >= m->maxLen) return nullptr;
		const size_t capacity = m->maxLen - used;
		size_t offset = 0;
		auto ephemeralKeys = i2p::transport::transports.GetNextX25519KeysPair ();
		if (!ephemeralKeys) return nullptr;
		constexpr size_t MAX_PADDING = 18; // 3-byte header + 15 bytes
		constexpr size_t MAX_POLY1305 = 16;
		// ephemeral key, DateTime, clove header/fields, padding and MAC.
		if (msg->GetPayloadLength () > capacity
			|| capacity - msg->GetPayloadLength () < 32 + 20 + MAX_PADDING + MAX_POLY1305)
		{
			LogPrint (eLogError, "Garlic: Message does not fit the router ECIES envelope");
			i2p::transport::transports.ReuseX25519KeysPair (std::move (ephemeralKeys));
			return nullptr;
		}
		memcpy (buf + offset, ephemeralKeys->GetPublicKey (), 32);
		noiseState.MixHash (buf + offset, 32); // h = SHA256(h || aepk)
		offset += 32;
		uint8_t sharedSecret[32];
		i2p::modern::ScopeExit cleanseSharedSecret (
			[&sharedSecret] () { OPENSSL_cleanse (sharedSecret, sizeof (sharedSecret)); });
		if (!AgreeNonZero (*ephemeralKeys, routerPublicKey, sharedSecret)) // x25519(aesk, bpk)
		{
			LogPrint (eLogWarning, "Garlic: Incorrect Bob static key");
			i2p::transport::transports.ReuseX25519KeysPair (std::move (ephemeralKeys));
			return nullptr;
		}
		if (!noiseState.MixKey (sharedSecret))
		{
			i2p::transport::transports.ReuseX25519KeysPair (std::move (ephemeralKeys));
			return nullptr;
		}
		auto payload = buf + offset;
		size_t len = CreateGarlicPayload (msg, payload, true,
			900); // 1003 - 32 eph key - 16 Poly1305 hash - 16 I2NP header - 4 garlic length - 35 router tunnel delivery
		if (!len || len + 16 > capacity - offset)
		{
			LogPrint (eLogError, "Garlic: Bad router ECIES payload length ", len);
			i2p::transport::transports.ReuseX25519KeysPair (std::move (ephemeralKeys));
			return nullptr;
		}
		uint8_t nonce[12];
		memset (nonce, 0, 12);
		// encrypt payload
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, len, noiseState.m_H, 32, noiseState.m_CK + 32, nonce, payload, len + 16, true)) // encrypt
		{
			LogPrint (eLogWarning, "Garlic: Payload for router AEAD encryption failed");
			i2p::transport::transports.ReuseX25519KeysPair (std::move (ephemeralKeys));
			return nullptr;
		}
		offset += len + 16;
		htobe32buf (m->GetPayload (), static_cast<uint32_t> (offset));
		m->len += offset + 4;
		m->FillI2NPMessageHeader (eI2NPGarlic);
		if (msg->onDrop)
		{
			// move onDrop to the wrapping I2NP messages
			m->onDrop = msg->onDrop;
			msg->onDrop = nullptr;
		}
		return m;
	}
}
}

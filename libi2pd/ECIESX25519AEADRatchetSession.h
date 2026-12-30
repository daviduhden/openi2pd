/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ECIESX25519AEADRatchetSession.
 *
 * Declares the ECIES-X25519-AEAD-Ratchet garlic session state machine
 * with its DH and tag ratchets, session negotiation, ACK tracking and
 * replay-protected New Session handling. Enforces protocol timing, tag
 * and payload bounds, and supports optional ML-KEM hybrid keys when
 * OpenSSL provides them.
 *
 */

#ifndef ECIES_X25519_AEAD_RATCHET_SESSION_H__
#define ECIES_X25519_AEAD_RATCHET_SESSION_H__

#include <string.h>
#include <inttypes.h>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
#include <array>
#include <deque>
#include <list>
#include <tuple>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include "Identity.h"
#include "Crypto.h"
#include "PostQuantum.h"
#include "Garlic.h"
#include "Tag.h"

namespace i2p
{
namespace garlic
{
	const int ECIESX25519_RESTART_TIMEOUT = 120; // number of second since session creation we can restart session after
	const int ECIESX25519_INACTIVITY_TIMEOUT = 90; // number of seconds we receive nothing and should restart if we can
	const int ECIESX25519_SEND_INACTIVITY_TIMEOUT
		= 5000; // number of milliseconds we can send empty(payload only) packet after
	const int ECIESX25519_SEND_EXPIRATION_TIMEOUT = 480; // in seconds
	const int ECIESX25519_RECEIVE_EXPIRATION_TIMEOUT = 600; // in seconds
	const int ECIESX25519_SESSION_CREATE_TIMEOUT = 3; // in seconds, NSR must be send after NS received
	const int ECIESX25519_SESSION_ESTABLISH_TIMEOUT = 15; // in seconds
	// After an inbound ES tagset is replaced by a promoted next set,
	// keep its tags briefly for out-of-order messages, then expire them.
	const int ECIESX25519_PREVIOUS_TAGSET_EXPIRATION_TIMEOUT = 30; // in seconds
	// Java RatchetSKM.nextKeyReceived requires at least this many
	// consumed tags on the current inbound ES tagset before accepting
	// a ratchet key, so a peer cannot force rapid tagset rotation.
	const uint32_t ECIESX25519_MIN_CONSUMED_TAGS_BEFORE_NEXT_KEY = 128;
	const int ECIESX25519_DEFAULT_ACK_REQUEST_INTERVAL = 33000; // in milliseconds
	// Inbound ACK obligations are independent of the outbound request
	// interval (5.5 s for datagram sessions). Bound them separately so a
	// quiet live session keeps pending ACKs long enough to answer while
	// stale entries cannot retain response state forever.
	const uint64_t ECIESX25519_INBOUND_ACK_OBLIGATION_TIMEOUT = 600; // seconds
	const int ECIESX25519_ACK_REQUEST_MAX_NUM_ATTEMPTS = 3;
	// Bounded caller-token correlation for per-message acknowledgement
	// requests. The wire ACK id is (tagsetID << 16) | index.
	inline constexpr size_t ECIESX25519_MAX_PENDING_DELIVERY_ACKS = 256;
	inline constexpr size_t ECIESX25519_MAX_NSR_DELIVERY_TOKENS = 32;
	inline constexpr uint64_t ECIESX25519_DEFAULT_DELIVERY_TIMEOUT_MS = 90000;
	const int ECIESX25519_TAGSET_MAX_NUM_TAGS = 8192; // number of tags we request new tagset after
	const int ECIESX25519_MIN_NUM_GENERATED_TAGS = 24;
	const int ECIESX25519_MAX_NUM_GENERATED_TAGS = 800;
	const int ECIESX25519_NSR_NUM_GENERATED_TAGS = 12;
	// Java 2.13.0 ECIESAEADEngine.MAX_NS_AGE / MAX_NS_FUTURE
	const uint64_t ECIESX25519_DATETIME_MAX_AGE = 5 * 60; // seconds
	const uint64_t ECIESX25519_DATETIME_MAX_FUTURE = 2 * 60; // seconds
	// Java 2.14.1 RatchetSKM.OutboundSession.MAX_SEND_ACKS
	const int ECIESX25519_MAX_ACKS_PER_MESSAGE = 16;
	// getReverseSendKey() checks count > 128 before incrementing. The
	// initial announcement and 128 retries use the same pending set.
	inline constexpr uint16_t ECIESX25519_REVERSE_KEY_RETRIES = 128;
	// Upper bound for ACK requests queued on one session. Java drains at
	// most MAX_SEND_ACKS per message, so the queue is bounded in practice
	// too.
	const size_t ECIESX25519_MAX_PENDING_ACKS = 128;
	// Java RatchetSKM.OutboundSession keeps every New Session Reply split
	// in _unackedTagSets until the matching inbound tagset consumes its
	// first tag. Bound that list and expire unused splits after Java's
	// SESSION_PENDING_DURATION_MS (3 minutes).
	const size_t ECIESX25519_MAX_PENDING_REPLY_TAGSETS = 8;
	const uint64_t ECIESX25519_PENDING_REPLY_TAGSET_TIMEOUT = 180; // seconds

	const size_t ECIESX25519_OPTIMAL_PAYLOAD_SIZE = 1912; // 1912 = 1956 to fit 2 tunnel messages
	// - 16 (I2NP header) - 16 (poly hash) - 8 (tag) - 4 (garlic length)

	// Payload-size normalisation status: this implementation pads a
	// payload to the optimal size above and keeps a New Session out of the
	// 2 (mod 16) residue that selects the ElGamal/AES path. Java's
	// additional B1/B2/B3 bucket normalisation (which also moves the
	// plaintext out of the size classes a peer can distinguish) is
	// deliberately deferred: applying it without the exact bucket
	// boundaries from the reference would change the length distribution
	// without matching it, which is worse than not applying it. Tracked as
	// an open tuning item, not as a security fix.

	/// Holds the tag and message-key chains for one ECIES ratchet
	/// generation. Derived intermediate keys support out-of-order
	/// delivery; retrieving a cached key consumes it. The destructor wipes
	/// the retained key material.
	///
	/// Lock contract: the tag/tag-chain state is serialized by the owning
	/// session (or the destination tag map for receive-tag publication).
	/// The symmetric-key cache is additionally guarded by the leaf
	/// m_SymmKeyMutex because destination cleanup may prune cached keys
	/// from another thread. Nothing called while m_SymmKeyMutex is held
	/// may take a session, destination or other tagset lock.
	/// @see https://i2p.net/en/docs/specs/ecies/
	class RatchetTagSet
	{
	public:
		RatchetTagSet () { };
		virtual ~RatchetTagSet ()
		{
			m_SessionTagKeyData.Wipe ();
			OPENSSL_cleanse (m_SessTagConstant, sizeof (m_SessTagConstant));
			OPENSSL_cleanse (m_SymmKeyCK, sizeof (m_SymmKeyCK));
			OPENSSL_cleanse (m_CurrentSymmKeyCK, sizeof (m_CurrentSymmKeyCK));
			OPENSSL_cleanse (m_NextRootKey, sizeof (m_NextRootKey));
			for (auto & it : m_ItermediateSymmKeys) it.second.Wipe ();
			m_ItermediateSymmKeys.clear ();
		};

		/// Commit new key and tag chains only after successful derivation.
		bool DHInitialize (const uint8_t * rootKey, const uint8_t * k);
		bool NextSessionTagRatchet ();
		uint64_t GetNextSessionTag (i2p::crypto::HKDFContext & hkdfCtx);
		const uint8_t * GetNextRootKey () const { return m_NextRootKey; };
		int GetNextIndex () const { return m_NextIndex; };
		/// Derive or consume a cached key for the 16-bit message index.
		/// @param index Message index; an out-of-range value fails closed.
		/// @param key Writable 32-byte output.
		/// @return False for an invalid index, null output or missing cached
		///         key.
		/// Allocation/provider exceptions leave keys, index and output intact.
		/// The caller must serialize access to this tagset.
		bool GetSymmKey (int index, uint8_t * key);
		void DeleteSymmKey (int index);

		int GetTagSetID () const { return m_TagSetID; };
		void SetTagSetID (int tagsetID) { m_TagSetID = tagsetID; };

		/// ACKs carry a 16-bit tagset ID and a 16-bit message number.
		/// (0, 0) is a valid wire ID for the first message, so callers
		/// that must distinguish it from an unencodable ID use this.
		bool TryGetMsgID (uint32_t & msgID) const
		{
			if (m_TagSetID < 0 || m_TagSetID > 0xFFFF || m_NextIndex < 0 || m_NextIndex > 0xFFFF) return false;
			msgID = (static_cast<uint32_t> (m_TagSetID) << 16) | static_cast<uint32_t> (m_NextIndex);
			return true;
		}
		uint32_t GetMsgID () const
		{
			uint32_t msgID = 0;
			return TryGetMsgID (msgID) ? msgID : 0;
		}; // (tagsetid << 16) + N

	private:
		friend struct RatchetKeyTransactionTestAccess;
		friend struct RatchetTagPublicationTestAccess;
		friend class GarlicDestination;
		// A receive tag is committed only after its registry admission.
		// The staged chain must not survive either success or unwind.
		struct PreparedSessionTag
		{
			PreparedSessionTag () = default;
			PreparedSessionTag (const PreparedSessionTag &) = delete;
			PreparedSessionTag & operator= (const PreparedSessionTag &) = delete;
			~PreparedSessionTag () { keyData.Wipe (); }
			i2p::data::Tag<64> keyData;
			int index = 0;
		};
		bool PrepareNextSessionTag (i2p::crypto::HKDFContext & hkdfCtx, PreparedSessionTag & prepared) const;
		void CommitNextSessionTag (const PreparedSessionTag & prepared) noexcept;
		enum class KeyCheckpoint
		{
			Derive,
			CacheNode,
			CacheReserve
		};
		using KeyCheckpointHook = void (*) (KeyCheckpoint);
		bool GetSymmKeyImpl (int index, uint8_t * key, KeyCheckpointHook checkpoint);
		// Node transfer after reserve must not invoke throwing predicates.
		struct KeyHash
		{
			size_t operator() (int index) const noexcept { return std::hash<int> { }(index); }
		};
		struct KeyEqual
		{
			bool operator() (int left, int right) const noexcept { return left == right; }
		};
		using SymmKeyCache = std::unordered_map<int, i2p::data::Tag<32>, KeyHash, KeyEqual>;
		i2p::data::Tag<64> m_SessionTagKeyData;
		uint8_t m_SessTagConstant[32], m_SymmKeyCK[32], m_CurrentSymmKeyCK[64], m_NextRootKey[32];
		int m_NextIndex = 0, m_NextSymmKeyIndex = 0;
		SymmKeyCache m_ItermediateSymmKeys;
		// Leaf lock for the symmetric-key ratchet and cache shared by
		// authenticated receive decryption and destination tag cleanup.
		mutable std::mutex m_SymmKeyMutex;

		int m_TagSetID = 0;
	};

	class ECIESX25519AEADRatchetSession;
	/// Receive-side tag set that retains its session while tags can be
	/// used. Destruction of a New Session tag set also releases the
	/// session's NSR keys.
	class ReceiveRatchetTagSet : public RatchetTagSet, public std::enable_shared_from_this<ReceiveRatchetTagSet>
	{
	public:
		ReceiveRatchetTagSet (std::shared_ptr<ECIESX25519AEADRatchetSession> session, bool isNS = false);
		~ReceiveRatchetTagSet () override;

		bool IsNS () const { return m_IsNS; };
		std::shared_ptr<ECIESX25519AEADRatchetSession> GetSession () { return m_Session; };
		// Cleanup metadata is atomic because destination tag-map cleanup
		// reads expiry and trim state under m_TagsMutex, while the owning
		// session updates it under its state lock. Never call back into
		// the session from these accessors.
		void SetTrimBehind (int index)
		{
			int current = m_TrimBehindIndex.load (std::memory_order_relaxed);
			while (index > current
				&& !m_TrimBehindIndex.compare_exchange_weak (
					current, index, std::memory_order_release, std::memory_order_relaxed))
			{
			}
		};
		int GetTrimBehind () const { return m_TrimBehindIndex.load (std::memory_order_acquire); };

		void Expire ();
		/// Set (or shorten) expiry to @a timeoutSeconds from the current
		/// wall clock without extending an already earlier deadline.
		void ExpireAfter (uint64_t timeoutSeconds);
		bool HasExpiration () const { return m_ExpirationTimestamp.load (std::memory_order_acquire) != 0; }
		bool IsExpired (uint64_t ts) const;
		// Java RatchetSKM consumes the first tag of an inbound ES tagset only
		// once and promotes the matching pending outbound tagset then.
		bool MarkFirstTagConsumed () { return !m_FirstTagConsumed.exchange (true, std::memory_order_acq_rel); }
		/// Count one authenticated existing-session tag consumption.
		void MarkTagConsumed () noexcept { m_ConsumedTags.fetch_add (1, std::memory_order_release); }
		/// Consumed tags on this tagset; used before accepting a ratchet.
		uint32_t GetConsumedTags () const noexcept { return m_ConsumedTags.load (std::memory_order_acquire); }
		// Keep expiry and the consumed counter observable across tag-map
		// cleanup and session state transitions.
		friend struct RatchetSessionKeyTestAccess;

		virtual bool IsIndexExpired (int index) const;
		virtual bool HandleNextMessage (uint8_t * buf, size_t len, int index);
		virtual bool IsSessionTerminated () const;
		virtual const ReplyKeyScope * GetReplyScope () const { return nullptr; }

	private:
		std::atomic<int> m_TrimBehindIndex { 0 };
		std::shared_ptr<ECIESX25519AEADRatchetSession> m_Session;
		bool m_IsNS;
		std::atomic_bool m_FirstTagConsumed { false };
		std::atomic<uint32_t> m_ConsumedTags { 0 };
		std::atomic<uint64_t> m_ExpirationTimestamp { 0 };
	};

	/// One-time symmetric-key tag set registered on a destination.
	/// Its owner authority uses the destination's session lifetime
	/// token; each delivery acquires a lease only for the received
	/// clove, so cleanup can retire the token without waiting for a
	/// parked tag set.
	class SymmetricKeyTagSet : public ReceiveRatchetTagSet
	{
	public:
		SymmetricKeyTagSet (GarlicDestination * destination, const uint8_t * key,
			const std::shared_ptr<const void> & run = {});
		~SymmetricKeyTagSet () override { OPENSSL_cleanse (m_Key, sizeof (m_Key)); }

		bool IsIndexExpired (int /* index */) const override { return false; };
		bool HandleNextMessage (uint8_t * buf, size_t len, int index) override;
		bool IsSessionTerminated () const override { return false; }
		const ReplyKeyScope * GetReplyScope () const override { return &m_Reply; }

	private:
		// Bridges this tag set to the destination's owner-lifetime token
		// through the public session owner contract. It holds only the
		// token, never an active lease, so cleanup can retire the
		// destination without waiting for a parked tag set.
		class OwnerAuthority final : public GarlicRoutingSession
		{
		public:
			OwnerAuthority () = default;
			void Attach (GarlicDestination * destination) { SetOwner (destination); }
			std::shared_ptr<I2NPMessage> WrapSingleMessage (
				std::shared_ptr<const I2NPMessage>, GarlicDeliveryOptions) override
			{
				return nullptr;
			}
		};
		OwnerAuthority m_OwnerAuthority;
		ReplyKeyScope m_Reply;
		uint8_t m_Key[32];
	};

	enum ECIESx25519BlockType
	{
		eECIESx25519BlkDateTime = 0,
		eECIESx25519BlkSessionID = 1,
		eECIESx25519BlkTermination = 4,
		eECIESx25519BlkOptions = 5,
		eECIESx25519BlkNextKey = 7,
		eECIESx25519BlkAck = 8,
		eECIESx25519BlkAckRequest = 9,
		eECIESx25519BlkGalicClove = 11,
		eECIESx25519BlkPadding = 254
	};

	const uint8_t ECIESX25519_NEXT_KEY_KEY_PRESENT_FLAG = 0x01;
	const uint8_t ECIESX25519_NEXT_KEY_REVERSE_KEY_FLAG = 0x02;
	const uint8_t ECIESX25519_NEXT_KEY_REQUEST_REVERSE_KEY_FLAG = 0x04;

	// Payload context. An established-session payload may carry ratchet
	// keys, ACKs and a Termination block; a New Session Reply may carry
	// only DateTime, Garlic, Options and Padding; a New Session is
	// stricter still.
	enum class RatchetPayloadMode
	{
		NewSession,
		NewSessionReply,
		ExistingSession
	};

	// Validates an established payload before any side effects are
	// applied: exact block framing, DateTime uniqueness/skew,
	// NEXT_KEY/ACK/ACKREQUEST lengths, and Padding/Termination ordering.
	bool ValidateRatchetPayload (const uint8_t * buf, size_t len);
	// Validates the payload of a New Session (NS/N): exactly one DateTime
	// block inside the Java 2.14.0 window, a deliberately stricter
	// non-empty Garlic policy, no Termination/SessionID/unknown blocks and
	// nothing after Padding. Exposed for the self-contained regression
	// tests.
	bool ValidateNewSessionPayload (const uint8_t * buf, size_t len);
	// Validates the payload of a New Session Reply (NSR): only DateTime,
	// Garlic, Options and Padding. Any Termination/NEXT_KEY/SessionID/ACK/
	// ACK_REQUEST or unknown block is rejected before the split is
	// installed, so an NSR can never remove a session.
	bool ValidateNewSessionReplyPayload (const uint8_t * buf, size_t len);

	/// ECIES-X25519 garlic session with handshake, tag-set and ACK state.
	/// A received New Session candidate is validated and authenticated
	/// before its Noise state and remote key are committed. The first
	/// consumed inbound tag selects a matching pending reply split; when
	/// no send tag set exists, the send path can use the oldest pending
	/// split as a fallback.
	/// @see https://i2p.net/en/docs/specs/ecies/
	class ECIESX25519AEADRatchetSession : public GarlicRoutingSession,
										  private i2p::crypto::NoiseSymmetricState,
										  public std::enable_shared_from_this<ECIESX25519AEADRatchetSession>
	{
		enum SessionState
		{
			eSessionStateNew = 0,
			eSessionStateNewSessionReceived,
			eSessionStateNewSessionSent,
			eSessionStateNewSessionReplySent,
			eSessionStateEstablished
		};

		struct DHRatchet
		{
			int keyID = 0;
			std::shared_ptr<i2p::crypto::X25519Keys> key;
			uint8_t remote[32] = { }; // last remote public key
			int remoteKeyID = -1; // key ID that remote belongs to
			bool remoteKeyPresent = false;
			bool lastHadKey = false; // shape of the last received NEXT_KEY
			bool newKey = true;
			int GetReceiveTagSetID () const { return newKey ? (2 * keyID + 1) : 2 * keyID; }
		};

	public:
		ECIESX25519AEADRatchetSession (GarlicDestination * owner, bool attachLeaseSetNS);
		~ECIESX25519AEADRatchetSession ();

		bool HandleNextMessage (
			uint8_t * buf, size_t len, std::shared_ptr<ReceiveRatchetTagSet> receiveTagset, int index = 0);
		std::shared_ptr<I2NPMessage> WrapSingleMessage (
			std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options = { }) override;
		void CancelDeliveryAcknowledgement (uint32_t token) override;
		std::vector<std::shared_ptr<I2NPMessage>> WrapMultipleMessages (
			const std::vector<std::shared_ptr<const I2NPMessage>> & msgs) override;

		/// Legacy compatibility accessor. It returns a thread-local copy
		/// of the 32-byte public key copied under the state lock, so the
		/// returned bytes are one complete key vector. The pointer remains
		/// valid only until the next call to this method on the same thread.
		/// A separate GetRemoteStaticKeyType() call is not part of the same
		/// snapshot and can observe another SetRemoteStaticKey() transition.
		/// New code must use GetRemoteStaticKeyIdentity() or
		/// MatchesRemoteStaticKey() so the type and key come from one locked
		/// snapshot.
		const uint8_t * GetRemoteStaticKey () const
		{
			thread_local std::array<uint8_t, 32> snapshot;
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			memcpy (snapshot.data (), m_RemoteStaticKey, snapshot.size ());
			return snapshot.data ();
		}
		/// Legacy type accessor. It returns one locked snapshot of the type.
		/// Do not pair it with a separate GetRemoteStaticKey() call while a
		/// concurrent SetRemoteStaticKey() can run: the two calls can observe
		/// different transitions. Use GetRemoteStaticKeyIdentity() instead.
		i2p::data::CryptoKeyType GetRemoteStaticKeyType () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_RemoteStaticKeyType;
		}
		/// Snapshot the remote static encryption type and 32-byte key.
		/// The returned value is public key material only and is safe to
		/// use as a session-map identity.
		RatchetSessionKey GetRemoteStaticKeyIdentity () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return RatchetSessionKey (m_RemoteStaticKeyType, m_RemoteStaticKey);
		}
		/// True when this session records exactly the supplied remote
		/// encryption type and static key. Callers validate the key
		/// before registering or reusing a destination's advertised key.
		bool MatchesRemoteStaticKey (const RatchetSessionKey & key) const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_RemoteStaticKeyType == key.keyType && !memcmp (m_RemoteStaticKey, key.publicKey.data (), 32);
		}
		void SetRemoteStaticKey (i2p::data::CryptoKeyType keyType, const uint8_t * key)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_RemoteStaticKeyType = keyType;
			memcpy (m_RemoteStaticKey, key, 32);
		}
		void Terminate ()
		{
			m_NextInboundTagsetReceiveTime.store (0, std::memory_order_release);
			m_IsTerminated.store (true, std::memory_order_release);
		}
		void SetDestination (const i2p::data::IdentHash & dest)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			if (!m_Destination) m_Destination.reset (new i2p::data::IdentHash (dest));
		}
		/// Snapshot the destination identity attached to an authenticated
		/// session. Returns nullopt until SetDestination() publishes it.
		std::optional<i2p::data::IdentHash> GetDestinationIdentity () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			if (!m_Destination) return std::nullopt;
			return *m_Destination;
		}
		/// Publish @a dest when the session has no destination yet.
		/// Returns true when the resulting destination equals @a dest and
		/// false when a different destination was already recorded.
		bool MatchOrSetDestination (const i2p::data::IdentHash & dest)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			if (m_Destination) return *m_Destination == dest;
			m_Destination = std::make_unique<i2p::data::IdentHash> (dest);
			return true;
		}
		/// Legacy borrowed-pointer accessor for pongs. The destination
		/// object is immutable once published and lives with this session;
		/// new code should use GetDestinationIdentity() for a value copy.
		const i2p::data::IdentHash * GetDestinationPtr () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_Destination ? m_Destination.get () : nullptr;
		}; // for pongs
		bool CheckExpired (uint64_t ts); // true is expired; ts is wall seconds
		bool CanBeRestarted (uint64_t ts) const
		{
			return ts > m_SessionCreatedTimestamp.load (std::memory_order_relaxed) + ECIESX25519_RESTART_TIMEOUT;
		}
		bool IsInactive (uint64_t ts) const override
		{
			return ts > m_LastActivityTimestamp.load (std::memory_order_relaxed) + ECIESX25519_INACTIVITY_TIMEOUT
				&& CanBeRestarted (ts);
		}
		void CleanupReceiveNSRKeys (); // called from ReceiveRatchetTagSet at Alice's side
		bool IsResponseRequired () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return !IsTerminated ()
				&& (m_State == eSessionStateNewSessionReceived || m_SendReverseKey || !m_AckRequests.empty ());
		};
		// One fallback ACK/NSR timer per session. ACK-request floods must not
		// allocate an unbounded number of timers.
		bool ArmResponseTimer () { return !m_ResponseTimerArmed.exchange (true); }
		void DisarmResponseTimer () { m_ResponseTimerArmed.store (false); }

		bool IsRatchets () const override { return true; };
		bool IsReadyToSend () const override
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return !IsTerminated () && m_State != eSessionStateNewSessionSent && !IsExhausted ();
		}
		// Java RatchetSKM.consumeNext() creates a new Session when the
		// outbound tagset is empty. The exhausted object stays alive to
		// receive but must never be handed out for a new send.
		bool IsExhausted () const override { return m_SendTagsetExhausted.load (std::memory_order_acquire); }
		bool IsTerminated () const override { return m_IsTerminated.load (std::memory_order_acquire); }
		uint64_t GetLastActivityTimestamp () const override
		{
			return m_LastActivityTimestamp.load (std::memory_order_relaxed);
		};
		void SetAckRequestInterval (int interval) override
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_AckRequestInterval = interval;
		};
		bool CleanupUnconfirmedTags () override; // return true if unanswered Ack requests, called from I2CP

	protected:
		i2p::crypto::NoiseSymmetricState & GetNoiseState () { return *this; };
		void SetNoiseState (const i2p::crypto::NoiseSymmetricState & state) { GetNoiseState () = state; };
		void CreateNonce (uint64_t seqn, uint8_t * nonce);
		void HandlePayload (const uint8_t * buf, size_t len,
			const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, int index, RatchetPayloadMode mode);
		bool MessageConfirmed (uint32_t msgID) override;

	private:
		// Java RatchetSKM.OutboundSession._unackedTagSets: one entry per New
		// Session Reply split until its inbound tagset consumes the first
		// tag.
		struct PendingReplyTagsets
		{
			// The destination's inbound tag map owns receive tagsets, which
			// retain this session. Pending correlation must not close that
			// ownership cycle; the outbound candidate remains owned here.
			std::weak_ptr<ReceiveRatchetTagSet> receive;
			std::shared_ptr<RatchetTagSet> send;
			uint64_t created = 0; // seconds
		};

		bool GenerateEphemeralKeysAndEncode (uint8_t * buf); // buf is 32 bytes
		bool InitNewSessionTagset (std::shared_ptr<RatchetTagSet> tagsetNsr, const uint8_t * chainKey) const;
		void RestoreNewSessionState ();

		void SetSendTagset (std::shared_ptr<RatchetTagSet> tagset);
		void AddPendingReplyTagset (std::shared_ptr<ReceiveRatchetTagSet> receive, std::shared_ptr<RatchetTagSet> send);
		std::shared_ptr<RatchetTagSet> TakeMatchingPendingSendTagset (
			const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, bool confirmsActive);
		std::shared_ptr<RatchetTagSet> TakeFallbackPendingSendTagset ();
		void ClearPendingReplyTagsets ();
		void ExpirePendingReplyTagsets (uint64_t ts);

		bool HandleNewIncomingSession (const uint8_t * buf, size_t len);
		// Try one locally supported ratchet key type. A trial never touches
		// the session state until every AEAD tag and the payload are
		// authenticated.
		bool HandleNewIncomingSessionCandidate (i2p::data::CryptoKeyType cryptoType, const uint8_t * buf, size_t len);
		bool HandleNewOutgoingSessionReply (uint8_t * buf, size_t len);
		bool HandleExistingSessionMessage (
			uint8_t * buf, size_t len, std::shared_ptr<ReceiveRatchetTagSet> receiveTagset, int index);
		void HandleFirstInboundTag (const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset);
		void ResetInboundRatchetState ();
		void HandleNextKey (
			const uint8_t * buf, size_t len, const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset);

		bool NewOutgoingSessionMessage (const uint8_t * payload, size_t len, uint8_t * out, size_t outLen);
		bool CreateNewSessionReplyMessage (const uint8_t * payload, size_t len, uint8_t * out, size_t outLen,
			uint32_t deliveryToken);
		bool NewExistingSessionMessage (const uint8_t * payload, size_t len, uint8_t * out, size_t outLen);

		// Local session state staged by CreatePayload and committed only after
		// WrapPayload produced the complete I2NP packet. A failed or throwing
		// encryption/allocation path leaves ACK obligations and local
		// timestamps untouched.
		struct PreparedPayload
		{
			uint64_t localTimestamp = 0; // monotonic milliseconds
			uint64_t leaseSetSubmissionTime = 0; // wall milliseconds
			uint32_t ackRequestMsgID = 0;
			int ackRequestNumAttempts = 0;
			uint32_t deliveryToken = 0;
			uint32_t deliveryAckId = 0;
			size_t numAcks = 0;
			bool sendAckRequest = false;
			bool deliveryAckRequest = false;
			bool sentReverseKey = false;
			bool leaseSetExpired = false;
			bool leaseSetSubmission = false;
		};
		size_t CreatePayload (std::shared_ptr<const I2NPMessage> msg, bool first, uint8_t * payload,
			bool bundleLeaseSet, uint32_t deliveryToken, PreparedPayload & prepared);
		void CommitPreparedPayload (const PreparedPayload & prepared);
		struct PendingDeliveryAck
		{
			uint32_t token = 0;
			uint64_t expires = 0; // monotonic milliseconds
		};
		struct PendingReplyAck
		{
			uint32_t token = 0;
			uint64_t expires = 0; // monotonic milliseconds
			// Each retry creates a distinct split. Only an authenticated
			// message on this receive set proves delivery of this reply.
			std::weak_ptr<ReceiveRatchetTagSet> receive;
		};
		void PruneDeliveryAcks (uint64_t monotonicMs);
		bool HasDeliveryToken (uint32_t token) const;
		bool ReserveDeliveryAck (uint32_t ackId, uint32_t token, uint64_t timeoutMs);
		void EraseDeliveryAck (uint32_t ackId, uint32_t token);
		bool ReserveSessionDelivery (int sessionState, uint32_t token, uint64_t timeoutMs);
		void RollbackSessionDelivery (int sessionState, uint32_t token);
		void NotifyNewSessionDelivery (uint64_t monotonicMs);
		void NotifyNSRDelivery (const std::shared_ptr<ReceiveRatchetTagSet> & receiveTagset, uint64_t monotonicMs);
		// ts is wall seconds for session bookkeeping; monotonicMs is the
		// monotonic millisecond clock used for inbound ACK obligations and
		// send-expiration comparisons.
		bool CheckExpiredImpl (uint64_t ts, uint64_t monotonicMs);
		size_t CreateGarlicClove (
			std::shared_ptr<const I2NPMessage> msg, uint8_t * buf, size_t len, bool alwaysLocal = false);
		size_t CreateLeaseSetClove (
			std::shared_ptr<const i2p::data::LocalLeaseSet> ls, uint64_t ts, uint8_t * buf, size_t len);
		size_t CreatePaddingClove (uint8_t paddingSize, uint8_t * buf, size_t len);

		/// A partial receive window is usable only if the first tag fit.
		bool GenerateMoreReceiveTags (const ReceiveRatchetTagSetPtr & receiveTagset, int numTags);
		friend struct RatchetKeyTransactionTestAccess;
		friend struct RatchetSessionKeyTestAccess;
		// Commit the next key ID only after acquisition succeeds.
		void NewNextSendRatchet (std::shared_ptr<i2p::crypto::X25519Keys> (*acquire) ());

		std::shared_ptr<I2NPMessage> WrapPayload (const uint8_t * payload, size_t len, uint32_t deliveryToken = 0);
		uint8_t GetNextPaddingSize (size_t payloadLen);

	private:
		i2p::data::CryptoKeyType m_RemoteStaticKeyType;
		uint8_t m_RemoteStaticKey[32] = { }; // zero while an anonymous New Session is processed
		uint8_t m_Aepk[32] = { }; // Alice's ephemeral keys, for incoming only
		uint8_t m_NSRH[32] = { }; // hash at the end of the New Session
		uint8_t m_NSRPostNSCK[32] = { }; // chain key at the end of the New Session
		bool m_NSRStateReady = false; // New Session state captured, NSR possible
		std::shared_ptr<i2p::crypto::X25519Keys> m_EphemeralKeys;
#if OPENSSL_PQ
		std::unique_ptr<i2p::crypto::MLKEMKeys> m_PQKeys;
#endif
		SessionState m_State = eSessionStateNew;
		// Written by the payload path and read by the administrative and
		// liveness accessors from other threads.
		std::atomic<uint64_t> m_SessionCreatedTimestamp { 0 }, m_LastActivityTimestamp { 0 }, // incoming (in seconds)
			m_LastSentTimestamp { 0 }; // monotonic milliseconds
		std::shared_ptr<RatchetTagSet> m_SendTagset, m_NSRSendTagset;
		std::weak_ptr<ReceiveRatchetTagSet> m_NSRReceiveTagset;
		// Every New Session Reply split that has not seen its first inbound
		// ES tag yet. Guarded by m_PendingReplyTagsetsMutex; the actual
		// outbound tagset is only promoted when the matching inbound tagset
		// is used.
		mutable std::mutex m_PendingReplyTagsetsMutex;
		std::list<PendingReplyTagsets> m_PendingReplyTagsets;
		std::atomic_bool m_SendTagsetExhausted { false };
		// Destination identity hash for NS/NSR cloves (not the garlic
		// owner; owner lifetime is held only through GetOwner leases).
		std::unique_ptr<i2p::data::IdentHash> m_Destination;
		// incoming obligations (tagsetid, index, monotonic milliseconds).
		// Bounded by ECIESX25519_MAX_PENDING_ACKS and expired with the
		// dedicated inbound obligation timeout, never the outbound interval.
		std::list<std::tuple<uint16_t, int, uint64_t>> m_AckRequests;
		// Exhaustion stops announcements only. A matching authenticated
		// first tag can still promote the pending set after the last send.
		uint16_t m_ReverseKeySendCount = 0;
		bool m_SendReverseKey = false, m_SendForwardKey = false;
		std::atomic_bool m_IsTerminated { false };
		std::atomic_bool m_ResponseTimerArmed { false };
		// Weak references avoid a session/tagset ownership cycle. The
		// destination tag map retains both tagsets while their tags exist.
		// At most one next-key tagset may be pending; it becomes current
		// only when its first authenticated tag is consumed. A pending
		// set older than 30 monotonic seconds may be replaced.
		std::weak_ptr<ReceiveRatchetTagSet> m_CurrentInboundTagset, m_NextInboundTagset;
		bool m_HasPendingInboundTagset = false;
		// Monotonic seconds when the pending inbound tagset was
		// accepted. Atomic so Terminate() clears it without the lock.
		std::atomic<uint64_t> m_NextInboundTagsetReceiveTime { 0 };
		// Non-zero test clock override for next-key tests.
		uint64_t m_NextInboundClockOverrideForTesting = 0;
		std::unique_ptr<DHRatchet> m_NextReceiveRatchet, m_NextSendRatchet;

		uint64_t m_LastAckRequestSendTime = 0; // monotonic milliseconds
		uint32_t m_AckRequestMsgID = 0;
		int m_AckRequestNumAttempts = 0;
		int m_AckRequestInterval = ECIESX25519_DEFAULT_ACK_REQUEST_INTERVAL; // milliseconds
		// Caller-token correlation for one-off acknowledgement requests.
		// Each established-session message requests an ACK for its own
		// (tagsetID, index) pair, so several sends can be outstanding at once.
		std::unordered_map<uint32_t, PendingDeliveryAck> m_DeliveryAcks;
		PendingDeliveryAck m_NewSessionDelivery { };
		std::array<PendingReplyAck, ECIESX25519_MAX_NSR_DELIVERY_TOKENS> m_NSRDeliveries { };
		size_t m_NSRDeliveryCount = 0;

	public:
		// for administrative views
		int GetState () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return (int)m_State;
		}
		int GetSendTagsetID () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_SendTagset ? m_SendTagset->GetTagSetID () : -1;
		}
		int GetSendTagsetNextIndex () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_SendTagset ? m_SendTagset->GetNextIndex () : -1;
		}
		size_t GetNumPendingReplyTagsets () const
		{
			std::lock_guard<std::mutex> l (m_PendingReplyTagsetsMutex);
			return m_PendingReplyTagsets.size ();
		}
		i2p::data::IdentHash GetDestination () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_Destination ? *m_Destination : i2p::data::IdentHash ();
		}
	};

	// single session for all incoming messages
	class RouterIncomingRatchetSession : public ECIESX25519AEADRatchetSession
	{
	public:
		RouterIncomingRatchetSession (const i2p::crypto::NoiseSymmetricState & initState);
		bool HandleNextMessage (const uint8_t * buf, size_t len);
		i2p::crypto::NoiseSymmetricState & GetCurrentNoiseState () { return m_CurrentNoiseState; };

	private:
		i2p::crypto::NoiseSymmetricState m_CurrentNoiseState;
		// Java ECIESAEADEngine.decryptNewSession_N checks
		// keyManager.isDuplicate(pk) and drops a replayed router N message.
		// Keep a bounded, time-limited cache; only authenticated and
		// structurally valid N messages enter it.
		mutable std::mutex m_EphemeralReplayMutex;
		std::deque<std::pair<std::array<uint8_t, 32>, uint64_t>> m_EphemeralReplay;
	};

	std::shared_ptr<I2NPMessage> WrapECIESX25519Message (
		std::shared_ptr<I2NPMessage> msg, const uint8_t * key, uint64_t tag);
	std::shared_ptr<I2NPMessage> WrapECIESX25519MessageForRouter (
		std::shared_ptr<I2NPMessage> msg, const uint8_t * routerPublicKey);
}
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Garlic.
 *
 * Garlic message construction and routing for destinations and routers:
 * builds cloves and wraps payloads with ElGamal/AES+SessionTag or
 * ECIES-X25519-AEAD ratchet sessions, while tracking session tags,
 * LeaseSet attachment/confirmation and DeliveryStatus correlation.
 * Session and tag maps are mutex-protected because keys and payloads
 * arrive from router, client and administrative threads, and each
 * GarlicRoutingSession serializes its own state with a recursive lock
 * that is never held across a wait. Incoming cloves use one shared
 * classification (deliver, skip stale, skip foreign destination, reject
 * framing).
 *
 */

#ifndef GARLIC_H__
#define GARLIC_H__

#include <inttypes.h>
#include <string.h>
#include <array>
#include <limits>
#include <atomic>
#include <unordered_map>
#include <map>
#include <list>
#include <deque>
#include <vector>
#include <utility>
#include <string>
#include <thread>
#include <mutex>
#include <memory>
#include <optional>
#include <random>
#include "Crypto.h"
#include "I2NPProtocol.h"
#include "LeaseSet.h"
#include "Queue.h"
#include "Identity.h"

namespace i2p
{
namespace tunnel
{
	class OutboundTunnel;
}

namespace garlic
{

	enum GarlicDeliveryType
	{
		eGarlicDeliveryTypeLocal = 0,
		eGarlicDeliveryTypeDestination = 1,
		eGarlicDeliveryTypeRouter = 2,
		eGarlicDeliveryTypeTunnel = 3
	};

	struct ElGamalBlock
	{
		uint8_t sessionKey[32];
		uint8_t preIV[32];
		uint8_t padding[158];
	};

	const int INCOMING_TAGS_EXPIRATION_TIMEOUT = 840; // 14 minutes (Java session tag lifetime)
	const int OUTGOING_TAGS_EXPIRATION_TIMEOUT = 720; // 12 minutes
	const int OUTGOING_TAGS_CONFIRMATION_TIMEOUT = 10; // 10 seconds
	const int LEASESET_CONFIRMATION_TIMEOUT = 4000; // in milliseconds
	const int ROUTING_PATH_EXPIRATION_TIMEOUT = 120; // in seconds
	const int INCOMING_SESSIONS_MINIMAL_INTERVAL = 200; // in milliseconds
	// Java RatchetSKM.OutboundSession.MAX_RCV_WINDOW_ES. A configured
	// crypto.ratchet.inboundTags above this would churn the shared
	// 8192-tag budget without matching any peer's receive window.
	const int ECIESX25519_MAX_INBOUND_TAGS = 320;
	// Effective ES receive window when the configuration leaves it unset.
	// Java defaults crypto.ratchet.inboundTags to the same 320-tag window
	// instead of deriving a per-message window from the current tag index.
	const int ECIESX25519_DEFAULT_INBOUND_TAGS = 320;

	i2p::crypto::HKDFContext & GetThreadLocalHKDFContext ();

	// Identity of one ECIES-X25519 ratchet session. Java's RatchetSKM
	// keys sessions by PublicKey(type, data), not by the 32 bytes alone:
	// a LeaseSet2 can advertise several key types with identical key
	// bytes, and each type selects a different Noise handshake. This key
	// holds public key material only.
	struct RatchetSessionKey
	{
		i2p::data::CryptoKeyType keyType = 0;
		std::array<uint8_t, 32> publicKey { };

		RatchetSessionKey () noexcept = default;
		RatchetSessionKey (i2p::data::CryptoKeyType type, const uint8_t * key) noexcept
			: keyType (type)
		{
			if (key) memcpy (publicKey.data (), key, publicKey.size ());
		}

		bool IsZero () const noexcept
		{
			uint8_t anyNonZero = 0;
			for (auto byte : publicKey) anyNonZero |= byte;
			return anyNonZero == 0;
		}
		bool operator== (const RatchetSessionKey & other) const noexcept
		{
			return keyType == other.keyType && publicKey == other.publicKey;
		}
	};

	struct RatchetSessionKeyHash
	{
		size_t operator() (const RatchetSessionKey & key) const noexcept
		{
			// FNV-1a over the typed key; equality still checks both
			// fields so a collision cannot merge distinct types.
			size_t hash = 2166136261u;
			hash ^= static_cast<size_t> (key.keyType);
			hash *= 16777619u;
			for (auto byte : key.publicKey)
			{
				hash ^= byte;
				hash *= 16777619u;
			}
			return hash;
		}
	};

	// A garlic payload announces its clove count in a single byte. Zero
	// cloves is an empty payload Java treats as invalid, and an unbounded
	// count lets one authenticated message trigger thousands of dispatch
	// calls.
	constexpr bool IsValidCloveCount (unsigned int numCloves) noexcept
	{
		return numCloves > 0 && numCloves <= static_cast<unsigned int> (I2NP_MAX_CLOVES);
	}

	// The DESTINATION delivery instruction names the destination the clove
	// is for. A clove addressed to another destination is not ours and
	// must be skipped instead of being delivered locally.
	inline bool IsCloveForDestination (const uint8_t * hash, const i2p::data::IdentHash & local) noexcept
	{
		return hash && !memcmp (hash, local, i2p::data::IdentHash::len);
	}

	// What a clove walker must do with one clove. Framing that cannot be
	// resynchronised stops the whole payload; a well-framed clove that is
	// only stale or addressed elsewhere is skipped and the next clove is
	// processed.
	enum class GarlicCloveDisposition : uint8_t
	{
		Deliver = 0,
		SkipStale,
		SkipWrongDestination,
		RejectMessage
	};

	// Pure decision shared by the ElGamal and the ratchet clove walkers,
	// so the policy can be unit-tested and fuzzed without keys or a
	// session.
	constexpr GarlicCloveDisposition ClassifyGarlicClove (bool wellFramed, bool fresh, bool destinationMatches) noexcept
	{
		if (!wellFramed) return GarlicCloveDisposition::RejectMessage;
		if (!fresh) return GarlicCloveDisposition::SkipStale;
		if (!destinationMatches) return GarlicCloveDisposition::SkipWrongDestination;
		return GarlicCloveDisposition::Deliver;
	}

	struct SessionTag : public i2p::data::Tag<32>
	{
		SessionTag (const uint8_t * buf, uint32_t ts = 0)
			: Tag<32> (buf)
			, creationTime (ts) { };
		SessionTag () = default;
		// Copies live in pending lists, map keys and one-shot stack slots.
		// Erase each copy on retirement, including failed admissions.
		~SessionTag () { Wipe (); }
		SessionTag (const SessionTag &) = default;
		SessionTag & operator= (const SessionTag &) = default;
#ifndef _WIN32
		SessionTag (SessionTag &&) = default;
		SessionTag & operator= (SessionTag &&) = default;
#endif
		uint32_t creationTime = 0; // seconds since epoch
	};

	class GarlicDestination;

	/// An admitted reply belongs to the service that registered it.
	/// Plain garlic endpoints without a service use the owner lifetime.
	class ReplyKeyScope
	{
	public:
		explicit ReplyKeyScope (const std::shared_ptr<const void> & run)
			: m_Run (run)
			, m_Bound (static_cast<bool> (run)) { }
		bool IsCurrent (const GarlicDestination & destination) const;

	private:
		std::weak_ptr<const void> m_Run;
		bool m_Bound;
	};

	// Incoming session tags may share a decryption key. A temporary
	// reply key stays scoped even if the peer supplies additional tags.
	class AESDecryption : public i2p::crypto::CBCDecryption
	{
	public:
		AESDecryption (const uint8_t * key, std::optional<ReplyKeyScope> reply = std::nullopt)
			: m_Key (key)
			, m_Reply (std::move (reply))
		{
			SetKey (key);
		}
		~AESDecryption () { m_Key.Wipe (); }
		const i2p::crypto::AESKey & GetKey () const { return m_Key; };
		bool IsReply () const { return m_Reply.has_value (); }
		bool IsCurrent (const GarlicDestination & destination) const
		{
			return !m_Reply || m_Reply->IsCurrent (destination);
		}

	private:
		i2p::crypto::AESKey m_Key;
		std::optional<ReplyKeyScope> m_Reply;
	};

	struct GarlicRoutingPath
	{
		std::shared_ptr<i2p::tunnel::OutboundTunnel> outboundTunnel;
		std::shared_ptr<const i2p::data::Lease> remoteLease;
		// for streaming only
		int rtt = 0;
		uint64_t updateTime = 0; // seconds since epoch
		uint64_t leaseSetExpiry = 0; // signed routing deadline in milliseconds
		bool IsCurrent () const;
		/// Require the current lease and the deadline of its signed record.
		bool MatchesLeaseSet (const i2p::data::LeaseSet & leaseSet) const;
	};

	// ElGamalAESEngine.MAX_TAGS_RECEIVED applies in both directions.
	inline constexpr uint16_t MAX_ELGAMAL_AES_TAGS = 200;

	/// Per-message hints. Zero selects the session default for
	/// each tag field independently. Ratchets ignore both fields.
	/// A nonzero deliveryToken asks the session to force one
	/// DeliveryStatus clove or ratchet ACK request for this message
	/// and correlate its acknowledgement with that caller token.
	/// deliveryTimeoutMilliseconds bounds only session-local
	/// correlation retention and never changes the wire format.
	struct GarlicDeliveryOptions
	{
		uint16_t tags = 0;
		uint16_t threshold = 0;
		bool bundleLeaseSet = true;
		uint32_t deliveryToken = 0;
		uint64_t deliveryTimeoutMilliseconds = 0;

		/// A session without tag support stays disabled.
		constexpr int TagCount (int configured) const noexcept
		{
			if (configured <= 0) return 0;
			const int count = tags ? tags : configured;
			return count > MAX_ELGAMAL_AES_TAGS ? MAX_ELGAMAL_AES_TAGS : count;
		}

		/// Check the remaining confirmed inventory after consumption.
		constexpr bool NeedsTags (int configured, size_t remaining) const noexcept
		{
			if (configured <= 0) return false;
			if (threshold) return remaining < threshold;
			return remaining <= static_cast<size_t> (configured) * 2 / 3;
		}
	};

	class GarlicOwnerToken;

	/// Lifetime-pinned destination reference returned by
	/// GarlicRoutingSession::GetOwner(). The lease keeps a shared
	/// destination alive for its full-expression scope; for non-shared
	/// owners it pins an active-use count that CleanUp() drains before
	/// returning. It is move-only and must not outlive the token's
	/// retirement barrier when used by a raw owner.
	class GarlicOwnerLease
	{
	public:
		GarlicOwnerLease () noexcept = default;
		~GarlicOwnerLease ();
		GarlicOwnerLease (const GarlicOwnerLease &) = delete;
		GarlicOwnerLease & operator= (const GarlicOwnerLease &) = delete;
		GarlicOwnerLease (GarlicOwnerLease && other) noexcept;
		GarlicOwnerLease & operator= (GarlicOwnerLease && other) noexcept;

		explicit operator bool () const noexcept { return m_Owner != nullptr; }
		GarlicDestination * get () const noexcept { return m_Owner; }
		GarlicDestination * operator->() const noexcept { return m_Owner; }
		bool operator== (const GarlicDestination * other) const noexcept { return m_Owner == other; }
		bool operator!= (const GarlicDestination * other) const noexcept { return m_Owner != other; }

	private:
		friend class GarlicRoutingSession;
		friend class GarlicDestination;
		explicit GarlicOwnerLease (std::shared_ptr<GarlicOwnerToken> token);
		void Reset () noexcept;

		std::shared_ptr<GarlicOwnerToken> m_Token;
		std::shared_ptr<GarlicDestination> m_SharedOwner;
		GarlicDestination * m_Owner = nullptr;
	};

	/// Common outbound garlic session state shared by ElGamal and
	/// ratchet paths. The owner lease pins the destination without
	/// creating a strong owner/session cycle; a detached session
	/// returns an empty lease. CleanUp() retires the current token
	/// before destroying session state and installs a fresh token
	/// for a later restart.
	class GarlicRoutingSession
	{
	protected:
		enum LeaseSetUpdateStatus
		{
			eLeaseSetUpToDate = 0,
			eLeaseSetUpdated,
			eLeaseSetSubmitted,
			eLeaseSetDoNotSend
		};

	public:
		GarlicRoutingSession (GarlicDestination * owner, bool attachLeaseSet);
		GarlicRoutingSession ();
		virtual ~GarlicRoutingSession ();
		/// Wrap with one call's policy under the session lock.
		/// Failure returns null. Never retain the policy for retries.
		virtual std::shared_ptr<I2NPMessage> WrapSingleMessage (
			std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options = { }) = 0;
		virtual bool CleanupUnconfirmedTags ()
		{
			return false;
		}; // for I2CP, override in ElGamalAESSession and ECIESX25519AEADRatchetSession
		virtual bool MessageConfirmed (uint32_t msgID);
		virtual bool IsRatchets () const { return false; };
		virtual bool IsReadyToSend () const { return true; };
		// True when an outbound ratchet tagset is empty and a new session
		// must be created. The old session is kept for receiving only.
		virtual bool IsExhausted () const { return false; };
		virtual bool IsTerminated () const { return !GetOwner (); };
		virtual bool IsInactive (uint64_t /* ts */) const
		{
			return false;
		}; // override in ECIESX25519AEADRatchetSession
		virtual uint64_t GetLastActivityTimestamp () const { return 0; }; // non-zero for rathets only
		virtual void SetAckRequestInterval (
			int /* interval */) { }; // in milliseconds, override in ECIESX25519AEADRatchetSession
		/// Drop session-local correlation for @a token after the caller
		/// failed to publish the wrapped message. Never touches another
		/// message's tokens or confirmed state.
		virtual void CancelDeliveryAcknowledgement (uint32_t /* token */) { }
		virtual std::vector<std::shared_ptr<I2NPMessage>> WrapMultipleMessages (
			const std::vector<std::shared_ptr<const I2NPMessage>> & msgs);

		void SetLeaseSetUpdated ()
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			if (m_LeaseSetUpdateStatus != eLeaseSetDoNotSend) m_LeaseSetUpdateStatus = eLeaseSetUpdated;
		};
		bool IsLeaseSetNonConfirmed () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_LeaseSetUpdateStatus == eLeaseSetSubmitted;
		};
		bool IsLeaseSetUpdated () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_LeaseSetUpdateStatus == eLeaseSetUpdated;
		};
		uint64_t GetLeaseSetSubmissionTime () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_LeaseSetSubmissionTime;
		}
		void CleanupUnconfirmedLeaseSet (uint64_t ts);

		/// Consumers share a read-only snapshot. Refresh and replacement
		/// publish a new path without mutating a concurrent user's copy.
		std::shared_ptr<const GarlicRoutingPath> GetSharedRoutingPath ();
		/// An invalid candidate cannot evict a valid path. Only an explicit
		/// null pointer requests unconditional removal.
		std::shared_ptr<const GarlicRoutingPath> SetSharedRoutingPath (const std::shared_ptr<GarlicRoutingPath> & path);
		/// Retire only the observed publication. A late failure cannot
		/// invalidate a replacement installed by another consumer.
		bool ClearSharedRoutingPath (const std::shared_ptr<const GarlicRoutingPath> & observed);
		void TouchSharedRoutingPath (const std::shared_ptr<const GarlicRoutingPath> & observed);
		bool HasSharedRoutingPath () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_SharedRoutingPath && m_SharedRoutingPath->IsCurrent ();
		}

		bool IsWithJava () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_IsWithJava;
		}
		void SetIsWithJava (bool isWithJava)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_IsWithJava = isWithJava;
		}

		int NumSentPackets () const { return m_NumSentPackets.load (std::memory_order_relaxed); }
		/// Streams share a routing session. Final release may run
		/// outside the stream executor while another stream sends.
		void AdjustNumSentPackets (int delta)
		{
			auto current = NumSentPackets ();
			for (;;)
			{
				constexpr auto limit = (std::numeric_limits<int>::max) ();
				const auto sum = static_cast<int64_t> (current) + delta;
				const int next = sum <= 0 ? 0 : sum >= limit ? limit : static_cast<int> (sum);
				if (m_NumSentPackets.compare_exchange_weak (current, next, std::memory_order_relaxed)) return;
			}
		}
		void SetNumSentPackets (int numSentPackets)
		{
			m_NumSentPackets.store (numSentPackets, std::memory_order_relaxed);
		}

		uint64_t LastSendTime () const { return m_LastSendTime.load (std::memory_order_relaxed); }
		void SetLastSendTime (uint64_t lastSendTime) { m_LastSendTime.store (lastSendTime, std::memory_order_relaxed); }

		/// Pin the current owner, or return an empty lease after
		/// detachment. The lease protects the destination for the
		/// scope of the call; callers must load it once instead of
		/// checking and invoking separate GetOwner() temporary leases.
		GarlicOwnerLease GetOwner () const;
		void SetOwner (GarlicDestination * owner);

	protected:
		/// Ratchet sessions distinguish an implicit handshake confirmation
		/// from the first ES wire pair (0, 0) by session state. Ordinary
		/// DeliveryStatus messages must carry a nonzero token.
		bool ConfirmLeaseSetSubmission (uint32_t msgID);
		LeaseSetUpdateStatus GetLeaseSetUpdateStatus () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_LeaseSetUpdateStatus;
		}
		void SetLeaseSetUpdateStatus (LeaseSetUpdateStatus status)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_LeaseSetUpdateStatus = status;
		}
		uint32_t GetLeaseSetUpdateMsgID () const
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_LeaseSetUpdateMsgID;
		}
		void SetLeaseSetUpdateMsgID (uint32_t msgID)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_LeaseSetUpdateMsgID = msgID;
		}
		void SetLeaseSetSubmissionTime (uint64_t ts)
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			m_LeaseSetSubmissionTime = ts;
			if (ts)
				m_LeaseSetSubmissionPath = m_SharedRoutingPath;
			else
				m_LeaseSetSubmissionPath.reset ();
		}
		/// A delayed publication timeout can invalidate only the path
		/// observed when that publication was prepared.
		void RetireUnconfirmedLeaseSetPath ()
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			ClearSharedRoutingPath (m_LeaseSetSubmissionPath.lock ());
			m_LeaseSetSubmissionPath.reset ();
		}

		// Serializes the whole session state: leaseSet update bookkeeping,
		// the routing path, the ElGamal tag/IV/encryption state and the
		// ratchet state machine, tag sets, ACK list and timestamps, all of
		// which are read by several threads. Recursive because a session
		// method can call another one on the same thread. Lock order: session
		// state -> owner tag/delivery-status maps. The owner session map is
		// never held while a session method runs (the destination snapshots
		// it instead), because a self-registering session takes this lock
		// before that map.
		mutable std::recursive_mutex m_StateMutex;

	private:
		mutable std::mutex m_OwnerMutex;
		std::shared_ptr<GarlicOwnerToken> m_OwnerToken;

		LeaseSetUpdateStatus m_LeaseSetUpdateStatus = eLeaseSetDoNotSend;
		uint32_t m_LeaseSetUpdateMsgID = 0;
		uint64_t m_LeaseSetSubmissionTime = 0; // in milliseconds
		std::weak_ptr<const GarlicRoutingPath> m_LeaseSetSubmissionPath;

		std::shared_ptr<const GarlicRoutingPath> m_SharedRoutingPath;
		bool m_IsWithJava = false; // based on choked value from streaming
		std::atomic<int> m_NumSentPackets { 0 }; // for limit number of sent messages in streaming
		std::atomic<uint64_t> m_LastSendTime { 0 }; // for limit OB speed in streaming

	public:
		// for administrative views
		virtual size_t GetNumOutgoingTags () const { return 0; };
	};
	using GarlicRoutingSessionPtr = std::shared_ptr<GarlicRoutingSession>;

	/// Outbound ElGamal/AES+SessionTag session for one remote destination.
	///
	/// The session owns a short list of one-time session tags and the CBC
	/// state used to wrap messages; wrapping is serialized by the
	/// inherited `m_StateMutex` because several client threads can target
	/// the same destination. A tag is only usable after the peer confirmed
	/// the message that announced it (`MessageConfirmed`), so unconfirmed
	/// tags stay in `m_UnconfirmedTagsMsgs` until an ACK clears them.
	class ElGamalAESSession : public GarlicRoutingSession, public std::enable_shared_from_this<ElGamalAESSession>
	{
		struct UnconfirmedTags
		{
			// The tags are held by value so the message that announces them can
			// be abandoned at any point without a manual delete[] path. The
			// count is implicit in the vector size and never changes after
			// construction. SessionTag keeps defaulted copy operations on all
			// platforms, which is all std::vector requires here; its optional
			// move operations remain Windows-guarded in SessionTag itself.
			explicit UnconfirmedTags (int n)
				: sessionTags (static_cast<size_t> (n))
				, tagsCreationTime (0) { };
			uint32_t msgID = 0;
			std::vector<SessionTag> sessionTags;
			uint32_t tagsCreationTime;
		};
		// Keep the reply material and status bookkeeping local until
		// the encrypted envelope and its I2NP header are complete.
		struct PreparedPayload
		{
			GarlicOwnerLease owner;
			std::shared_ptr<const void> replyRun;
			std::unique_ptr<UnconfirmedTags> tags;
			i2p::crypto::AESKey replyKey { };
			SessionTag replyTag { };
			uint32_t msgID = 0;
			uint64_t timestamp = 0;
			bool statusClove = false, leaseSetClove = false, leaseSetExpired = false;
			~PreparedPayload () { replyKey.Wipe (); }
		};

	public:
		ElGamalAESSession (GarlicDestination * owner, std::shared_ptr<const i2p::data::RoutingDestination> destination,
			int numTags, bool attachLeaseSet);
		ElGamalAESSession (const uint8_t * sessionKey, const SessionTag & sessionTag); // one time encryption
		~ElGamalAESSession () override
		{
			m_SessionKey.Wipe ();
			m_IV.Wipe ();
		}

		std::shared_ptr<I2NPMessage> WrapSingleMessage (
			std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options = { }) override;
		void CancelDeliveryAcknowledgement (uint32_t token) override;

		bool MessageConfirmed (uint32_t msgID) override;
		bool CleanupExpiredTags (); // returns true if something left
		bool CleanupUnconfirmedTags () override; // true after deletion

	private:
		size_t CreateAESBlock (uint8_t * buf, size_t capacity, const uint8_t * iv,
			std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options, PreparedPayload & prepared);
		size_t CreateGarlicPayload (uint8_t * payload, size_t capacity, std::shared_ptr<const I2NPMessage> msg,
			const GarlicDeliveryOptions & options, PreparedPayload & prepared);
		bool CommitPreparedPayload (PreparedPayload & prepared);
		size_t CreateGarlicClove (
			uint8_t * buf, size_t capacity, std::shared_ptr<const I2NPMessage> msg, bool isDestination);
		size_t CreateDeliveryStatusClove (uint8_t * buf, size_t capacity, PreparedPayload & prepared);

		void TagsConfirmed (uint32_t msgID);
		void TagsConfirmedImpl (uint32_t msgID, void (*checkpoint) ());
		friend struct RatchetTagPublicationTestAccess;
		std::unique_ptr<UnconfirmedTags> GenerateSessionTags (int count);

	private:
		friend class GarlicDestination;
		std::shared_ptr<const i2p::data::RoutingDestination> m_Destination;
		// Ownerless router and one-shot reply wrappers are valid.
		// A detached destination session cannot become one of them.
		const bool m_RequiresOwner = false;

		// The tag list, the unconfirmed-tag map, the CBC encryption state and
		// the IV are all mutated by WrapSingleMessage, which several client
		// threads may call for the same destination. m_StateMutex (inherited)
		// serializes the whole wrapping path; every accessor used from that
		// path is recursive so it may be re-entered on the same thread.
		i2p::crypto::AESKey m_SessionKey;
		bool m_SessionKeyValid = false;
		std::list<SessionTag> m_SessionTags;
		int m_NumTags;
		std::map<uint32_t, std::unique_ptr<UnconfirmedTags>> m_UnconfirmedTagsMsgs; // msgID->tags

		i2p::crypto::CBCEncryption m_Encryption;
		i2p::data::Tag<16> m_IV;

	public:
		// for administrative views
		size_t GetNumOutgoingTags () const override
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			return m_SessionTags.size ();
		};
	};
	typedef std::shared_ptr<ElGamalAESSession> ElGamalAESSessionPtr;

	class ECIESX25519AEADRatchetSession;
	typedef std::shared_ptr<ECIESX25519AEADRatchetSession> ECIESX25519AEADRatchetSessionPtr;
	class ReceiveRatchetTagSet;
	typedef std::shared_ptr<ReceiveRatchetTagSet> ReceiveRatchetTagSetPtr;
	struct ECIESX25519AEADRatchetIndexTagset
	{
		int index;
		ReceiveRatchetTagSetPtr tagset; // null if used
	};

	/// Local garlic endpoint managing session and receive-tag registries.
	/// Session snapshots and retired tag sets are released outside
	/// registry locks because their cleanup can reenter session or
	/// destination code.
	class GarlicDestination : public i2p::data::LocalDestination
	{
	public:
		GarlicDestination ();
		~GarlicDestination ();

		void CleanUp ();
		/// Return this thread's generator for selections and message
		/// identifiers. The reference is valid only for the calling thread's
		/// lifetime; this generator is not a cryptographic source for keys or
		/// secret nonces and must not be shared across threads.
		std::mt19937 & GetRng ();
		// Advisory state crosses service and tunnel-pool threads. It does
		// not publish or protect any other destination state.
		bool IsIdling () const { return m_IsIdling.load (std::memory_order_relaxed); };
		void SetIsIdling (bool isIdling) { m_IsIdling.store (isIdling, std::memory_order_relaxed); };
		void SetNumTags (int numTags) { m_NumTags.store (numTags, std::memory_order_relaxed); };
		int GetNumTags () const { return m_NumTags.load (std::memory_order_relaxed); };
		void SetNumRatchetInboundTags (int numTags)
		{
			// 0 means "use the built-in default"; anything else is clamped to
			// Java's ES receive window. Negative input must not wrap.
			if (numTags < 0)
				numTags = 0;
			else if (numTags > ECIESX25519_MAX_INBOUND_TAGS)
				numTags = ECIESX25519_MAX_INBOUND_TAGS;
			m_NumRatchetInboundTags.store (numTags, std::memory_order_relaxed);
		};
		int GetNumRatchetInboundTags () const { return m_NumRatchetInboundTags.load (std::memory_order_relaxed); };
		// The window actually used for tag generation: the configured value,
		// or Java's 320-tag default when crypto.ratchet.inboundTags is unset.
		int GetEffectiveNumRatchetInboundTags () const
		{
			const int configured = GetNumRatchetInboundTags ();
			return configured > 0 ? configured : ECIESX25519_DEFAULT_INBOUND_TAGS;
		}
		i2p::crypto::HKDFContext & GetHKDFContext ()
		{
			// The provider derivation context is stateful and not reentrant, so
			// tag generation from the router, client and transport threads must
			// never share one instance.
			return GetThreadLocalHKDFContext ();
		}
		std::shared_ptr<GarlicRoutingSession> GetRoutingSession (
			std::shared_ptr<const i2p::data::RoutingDestination> destination, bool attachLeaseSet,
			bool requestNewIfNotFound = true);
		void CleanupExpiredTags ();
		void RemoveDeliveryStatusSession (uint32_t msgID, const GarlicRoutingSession * expected = nullptr);
		/// Wrap one I2NP message for a router (not a destination) and return
		/// the resulting Garlic message, or null when no session could be
		/// created. A ratchet-capable router is wrapped with a one-shot
		/// ECIES-X25519 garlic; otherwise an ElGamal/AES routing session is
		/// used, so the returned message is always ready to hand to a
		/// transport.
		std::shared_ptr<I2NPMessage> WrapMessageForRouter (
			std::shared_ptr<const i2p::data::RouterInfo> router, std::shared_ptr<I2NPMessage> msg);

		bool AEADChaCha20Poly1305Encrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
			const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len);
		bool AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
			const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len);

		bool AddSessionKey (const uint8_t * key, const uint8_t * tag); // one tag
		bool AddSessionKey (const uint8_t * key, const uint8_t * tag, const std::shared_ptr<const void> & run);
		/// Publish the one-shot reply key only if the tag is available.
		bool AddECIESx25519Key (const uint8_t * key, uint64_t tag);
		bool AddECIESx25519Key (const uint8_t * key, uint64_t tag, const std::shared_ptr<const void> & run);
		/// Read only the current run token. Called under the receive tag
		/// mutex, so overrides must not take other locks or invoke callbacks.
		virtual std::shared_ptr<const void> ReplyKeyGeneration () const { return {}; }
		virtual bool SubmitSessionKey (const uint8_t * key, const uint8_t * tag); // from different thread
		virtual bool SubmitECIESx25519Key (const uint8_t * key, uint64_t tag); // from different thread
		void DeliveryStatusSent (GarlicRoutingSessionPtr session, uint32_t msgID);
		/// Register an acknowledgement token only when it is unused and the
		/// bounded delivery-status table has room. Returns false on refusal
		/// without mutating existing entries.
		bool TryRegisterDeliveryStatus (GarlicRoutingSessionPtr session, uint32_t msgID);
		bool HasDeliveryStatusToken (uint32_t msgID);
		/// Called for every authenticated DeliveryStatus or ratchet ACK
		/// correlation token after publication-token handling. The default
		/// is a no-op; I2CP destinations settle their pending table here.
		virtual void HandleDeliveryStatusAcknowledgement (uint32_t /* token */) { }
		/// Publish the next receive tag before committing its chain/index.
		/// Allocation exceptions preserve tag generation, but do not undo
		/// capacity eviction. Callers serialize other access to the tagset.
		uint64_t AddECIESx25519SessionNextTag (ReceiveRatchetTagSetPtr tagset);
		bool IsDuplicateNewSessionKey (const uint8_t * key) const;
		void AddNewSessionKey (const uint8_t * key);
		void AddECIESx25519Session (const RatchetSessionKey & key, ECIESX25519AEADRatchetSessionPtr session);
		// Remove the session registered for `key`. The optional `session`
		// argument requires the map entry to still be that exact object,
		// so a delayed termination cannot remove a successor session.
		void RemoveECIESx25519Session (const RatchetSessionKey & key);
		void RemoveECIESx25519Session (const RatchetSessionKey & key, const ECIESX25519AEADRatchetSession * session);
		void HandleECIESx25519GarlicClove (const uint8_t * buf, size_t len, ECIESX25519AEADRatchetSession * from);

		virtual void ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg);
		virtual void ProcessDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg);
		virtual void SetLeaseSetUpdated (bool post = false);

		virtual std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () = 0; // TODO
		virtual std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const = 0;
		virtual i2p::data::CryptoKeyType GetRatchetsHighestCryptoType () const
		{
			return GetIdentity ()->GetCryptoKeyType () >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD
				? GetIdentity ()->GetCryptoKeyType ()
				: 0;
		}

		virtual void ScheduleSessionResponseTimer (std::shared_ptr<ECIESX25519AEADRatchetSession> /* session */) { };

	protected:
		bool HandleECIESx25519TagMessage (uint8_t * buf, size_t len); // return true if found
		virtual void HandleI2NPMessage (const uint8_t * buf, size_t len) = 0; // called from clove only
		virtual bool HandleCloveI2NPMessage (I2NPMessageType typeID, const uint8_t * payload, size_t len,
			uint32_t msgID, ECIESX25519AEADRatchetSession * from) = 0;
		void HandleGarlicMessage (std::shared_ptr<I2NPMessage> msg);
		void HandleDeliveryStatusMessage (uint32_t msgID);

		void SaveTags ();
		void LoadTags ();

	private:
		friend struct RatchetTagPublicationTestAccess;
		friend class GarlicRoutingSession;
		/// Shared lifetime authority for sessions created by this
		/// owner. A shared LeaseSetDestination binds its weak self so a
		/// lease keeps the object alive; other owners use the
		/// active-use barrier drained by CleanUp() and the destructor.
		std::shared_ptr<GarlicOwnerToken> GetOwnerToken () const;
		uint64_t AddECIESx25519SessionNextTagImpl (ReceiveRatchetTagSetPtr tagset, void (*checkpoint) ());
		void CollectPersistentTags (std::vector<uint8_t> & contents) const;
		bool SupportsRatchets () const { return GetRatchetsHighestCryptoType () > 0; }
		// Called with m_TagsMutex held. Remove expired entries first,
		// then evict only regular window tags. Callers must still check
		// capacity when all slots hold live one-shot replies. Release
		// removed tagsets after unlocking to allow session callbacks.
		void MakeRoomForECIESx25519Tag (size_t minSlots, std::vector<ReceiveRatchetTagSetPtr> & removed,
			const ReceiveRatchetTagSet * extending = nullptr);
		void HandleAESBlock (uint8_t * buf, size_t len, std::shared_ptr<AESDecryption> decryption,
			std::shared_ptr<i2p::tunnel::InboundTunnel> from);
		void HandleGarlicPayload (uint8_t * buf, size_t len, std::shared_ptr<i2p::tunnel::InboundTunnel> from);
		// True when this clove message ID was already delivered. Bounded and
		// salt-separated from the router-wide dispatcher filter.
		bool IsDuplicateClove (uint32_t msgID, uint64_t expiration);

	private:
		std::atomic<bool> m_IsIdling;
		mutable std::mutex m_OwnerTokenMutex;
		std::shared_ptr<GarlicOwnerToken> m_OwnerToken;
		// Session creation can race updates from a client thread.
		std::atomic<int> m_NumTags;
		mutable std::mutex m_SessionsMutex;
		std::unordered_map<i2p::data::IdentHash, ElGamalAESSessionPtr> m_Sessions;
		std::unordered_map<RatchetSessionKey, ECIESX25519AEADRatchetSessionPtr, RatchetSessionKeyHash>
			m_ECIESx25519Sessions; // (encryption type, static key) -> session
		mutable std::mutex m_NewSessionKeysMutex;
		// Java RatchetSKM uses a DecayingHashSet keyed by the New Session
		// ephemeral key. Keep the same five-minute validity window, with a
		// capacity large enough for the authenticated new-session rate.
		static constexpr uint64_t NEW_SESSION_KEY_CACHE_AGE = 5 * 60; // seconds
		static constexpr size_t NEW_SESSION_KEY_CACHE_SIZE = 4096;
		// The duplicate check prunes expired entries, so this cache is
		// mutable even though the query itself is logically const.
		mutable std::deque<std::pair<i2p::data::Tag<32>, uint64_t>> m_NewSessionKeys; // key, timestamp
		uint64_t m_LastIncomingSessionTimestamp; // in milliseconds
		// incoming
		std::atomic<int> m_NumRatchetInboundTags;
		// Incoming tag maps are mutated by key submission (router/client
		// threads), payload decoding, cleanup and administrative readers.
		// Never invoke a tagset callback while holding this mutex: the
		// callback can generate more tags and re-enter the map.
		// Lock order: session m_StateMutex -> m_TagsMutex -> tagset leaf
		// state (atomic cleanup metadata and RatchetTagSet key cache).
		// Cleanup reads only atomic tagset metadata and the leaf key mutex
		// while holding m_TagsMutex, and destroys removed tagsets after
		// unlocking because their destructors may take a session state lock.
		mutable std::mutex m_TagsMutex;
		std::unordered_map<SessionTag, std::shared_ptr<AESDecryption>, std::hash<i2p::data::Tag<32>>> m_Tags;
		std::unordered_map<uint64_t, ECIESX25519AEADRatchetIndexTagset> m_ECIESx25519Tags; // session tag -> session
		// DeliveryStatus
		static constexpr size_t MAX_DELIVERY_STATUS_SESSIONS = 8192;
		std::mutex m_DeliveryStatusSessionsMutex;
		std::unordered_map<uint32_t, GarlicRoutingSessionPtr> m_DeliveryStatusSessions; // msgID -> session
		// Bounded replay filter for clove message IDs. A clove sits inside an
		// authenticated garlic, but its I2NP header is chosen by the sender
		// and a replayed clove would otherwise be delivered to the client
		// twice. The filter is per destination and has its own lock, so no
		// global lock is taken on the clove path.
		I2NPDuplicateFilter m_CloveReplayFilter;
		// encryption. One pair serves every session of this destination, so
		// the wrappers must stay stateless: they hold their provider
		// context per thread (see Crypto.h) and are called from the client,
		// streaming, datagram and transport threads concurrently.
		i2p::crypto::AEADChaCha20Poly1305Encryptor m_Encryptor;
		i2p::crypto::AEADChaCha20Poly1305Decryptor m_Decryptor;

	public:
		// for administrative views
		size_t GetNumIncomingTags () const
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			return m_Tags.size ();
		}
		size_t GetNumIncomingECIESx25519Tags () const
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			return m_ECIESx25519Tags.size ();
		}
		size_t GetNumCloveReplayEntries () const { return m_CloveReplayFilter.GetSize (); }
		// thread-safe snapshots, safe to iterate without holding any lock
		std::vector<std::pair<i2p::data::IdentHash, ElGamalAESSessionPtr>> GetSessionsList () const
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			return std::vector<std::pair<i2p::data::IdentHash, ElGamalAESSessionPtr>> (
				m_Sessions.begin (), m_Sessions.end ());
		}

	protected:
		std::vector<ECIESX25519AEADRatchetSessionPtr> GetECIESx25519SessionsListSync () const
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			std::vector<ECIESX25519AEADRatchetSessionPtr> sessions;
			sessions.reserve (m_ECIESx25519Sessions.size ());
			for (const auto & it : m_ECIESx25519Sessions) sessions.push_back (it.second);
			return sessions;
		}
	};

	void CleanUpTagsFiles ();

}
}

#endif

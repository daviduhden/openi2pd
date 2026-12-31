/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Garlic.
 *
 * Implements garlic routing sessions and clove encoding for
 * ElGamal/AES+ SessionTag and ECIES-X25519 destinations, including
 * session-tag creation, expiry and persistence, delivery
 * instructions/status and routing-path reuse. Incoming blocks are
 * bounded to 200 ElGamal tags and fixed per-destination tag pools, and
 * unknown or malformed tags are discarded without growing state. A
 * clove payload is limited to I2NP_MAX_CLOVES well-framed cloves, a
 * stale or foreign clove is skipped without stopping the walk, a
 * replayed clove is dropped by a bounded per-destination filter, and
 * every session serializes its own state so concurrent wrapping cannot
 * share tags or IVs.
 *
 */

#include <inttypes.h>
#include <cstring>
#include "I2PEndian.h"
#include "Modern.h"
#include <algorithm>
#include <condition_variable>
#include <limits>
#include <map>
#include <new>
#include <string>
#include <string_view>
#include <openssl/crypto.h>
#include "Crypto.h"
#include "RouterContext.h"
#include "I2NPProtocol.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "Transports.h"
#include "Timestamp.h"
#include "Log.h"
#include "FS.h"
#include "PersistentStorage.h"
#include <filesystem>
#include "ECIESX25519AEADRatchetSession.h"
#include "Destination.h"
#include "Garlic.h"

namespace i2p
{
namespace garlic
{
	// Per-destination bounds. A peer can otherwise add up to 200 ElGamal
	// tags per block (retained for INCOMING_TAGS_EXPIRATION_TIMEOUT) or
	// request up to 800 ECIES tags in one NEXT_KEY block.
	constexpr size_t MAX_INCOMING_ELGAMAL_TAGS = 4096;
	constexpr size_t MAX_INCOMING_ECIES_TAGS = 8192;
	// On-disk form of one incoming ElGamal/AES session tag: a 4-byte
	// creation time in host order, the 32-byte tag and its 32-byte AES key.
	constexpr size_t TAG_RECORD_SIZE = 4 + 32 + 32;
	static_assert (TAG_RECORD_SIZE == i2p::data::STORED_TAG_BYTES);
	static_assert (MAX_INCOMING_ELGAMAL_TAGS == i2p::data::MAX_STORED_TAGS);

	namespace
	{
		// Throttled diagnostics for the garlic parse paths. A peer controls
		// the ciphertext, clove headers and tag sets, so a malformed block or
		// a stale clove must not be able to flood the log.
		I2NPDropCounter g_GarlicParseDrops;
		I2NPDropCounter g_ElGamalTagBudgetDrops;
		I2NPDropCounter g_ECIESTagBudgetDrops;
		I2NPDropCounter g_CloveStaleDrops;
		I2NPDropCounter g_CloveTypeDrops;
		I2NPDropCounter g_CloveReplayDrops;
		I2NPDropCounter g_CloveDestinationDrops;

		bool TagCurrent (uint32_t created, uint64_t now, uint64_t lifetime)
		{
			return created <= now && now - created < lifetime;
		}

		bool IncomingTagCurrent (uint32_t created, uint64_t now)
		{
			return TagCurrent (created, now, INCOMING_TAGS_EXPIRATION_TIMEOUT);
		}

		void RejectTargetedCloveType (const char * mode, uint8_t typeID)
		{
			++GetI2NPDispatchCounters ().disallowedCloveType;
			if (g_CloveTypeDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Dropped ", mode, " clove type ", (int)typeID);
		}
	} // namespace

	// Java MessageValidator: reject a clove whose expiration is older than
	// 90 seconds or more than 240 seconds in the future. The same window
	// is applied by the I2NP dispatcher (IsFreshI2NPExpiration).
	bool IsFreshCloveDate (uint64_t dateMs)
	{
		return IsFreshI2NPExpiration (dateMs, i2p::util::GetMillisecondsSinceEpoch ());
	}

	i2p::crypto::HKDFContext & GetThreadLocalHKDFContext ()
	{
		// A provider derivation context is not reentrant. One instance per
		// thread keeps concurrent tag generation from interleaving inside a
		// single derivation without holding a lock across crypto work.
		thread_local i2p::crypto::HKDFContext ctx;
		return ctx;
	}

	/// Owner lifetime authority shared by a destination and its
	/// sessions. Shared-owned destinations bind a weak self so a
	/// lease keeps the object alive; non-shared owners use the
	/// active-use count drained by Retire() before teardown.
	/// CleanUp() installs a fresh token for a restarted owner.
	class GarlicOwnerToken
	{
	public:
		explicit GarlicOwnerToken (GarlicDestination * owner)
			: m_RawOwner (owner)
		{
		}

		void BindSharedOwner (const std::shared_ptr<GarlicDestination> & owner)
		{
			if (!owner) return;
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (m_Retired || m_HasSharedOwner || m_ActiveRaw) return;
			if (m_RawOwner && m_RawOwner != owner.get ()) return;
			m_SharedOwner = owner;
			m_HasSharedOwner = true;
			m_RawOwner = nullptr;
		}

		bool Acquire (GarlicDestination *& owner, std::shared_ptr<GarlicDestination> & sharedOwner)
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			owner = nullptr;
			sharedOwner.reset ();
			if (m_Retired) return false;
			if (m_HasSharedOwner)
			{
				auto shared = m_SharedOwner.lock ();
				if (!shared)
				{
					m_Retired = true;
					return false;
				}
				owner = shared.get ();
				sharedOwner = std::move (shared);
				return true;
			}
			if (!m_RawOwner) return false;
			++m_ActiveRaw;
			owner = m_RawOwner;
			return true;
		}

		void ReleaseRaw () noexcept
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (m_ActiveRaw) --m_ActiveRaw;
			if (!m_ActiveRaw) m_Drained.notify_all ();
		}

		void Retire ()
		{
			std::unique_lock<std::mutex> lock (m_Mutex);
			m_Retired = true;
			m_RawOwner = nullptr;
			m_SharedOwner.reset ();
			m_Drained.wait (lock, [this] { return m_ActiveRaw == 0; });
		}

	private:
		std::mutex m_Mutex;
		std::condition_variable m_Drained;
		GarlicDestination * m_RawOwner = nullptr;
		std::weak_ptr<GarlicDestination> m_SharedOwner;
		bool m_HasSharedOwner = false;
		bool m_Retired = false;
		size_t m_ActiveRaw = 0;
	};

	GarlicOwnerLease::GarlicOwnerLease (std::shared_ptr<GarlicOwnerToken> token)
		: m_Token (std::move (token))
	{
		if (!m_Token) return;
		if (m_Token->Acquire (m_Owner, m_SharedOwner))
		{
			if (m_SharedOwner) m_Token.reset ();
		}
		else
			m_Token.reset ();
	}

	GarlicOwnerLease::GarlicOwnerLease (GarlicOwnerLease && other) noexcept
		: m_Token (std::move (other.m_Token))
		, m_SharedOwner (std::move (other.m_SharedOwner))
		, m_Owner (std::exchange (other.m_Owner, nullptr))
	{
	}

	GarlicOwnerLease & GarlicOwnerLease::operator= (GarlicOwnerLease && other) noexcept
	{
		if (this != &other)
		{
			Reset ();
			m_Token = std::move (other.m_Token);
			m_SharedOwner = std::move (other.m_SharedOwner);
			m_Owner = std::exchange (other.m_Owner, nullptr);
		}
		return *this;
	}

	GarlicOwnerLease::~GarlicOwnerLease ()
	{
		Reset ();
	}

	void GarlicOwnerLease::Reset () noexcept
	{
		m_Owner = nullptr;
		if (m_SharedOwner)
		{
			m_SharedOwner.reset ();
			m_Token.reset ();
			return;
		}
		if (m_Token)
		{
			m_Token->ReleaseRaw ();
			m_Token.reset ();
		}
	}

	std::shared_ptr<GarlicOwnerToken> GarlicDestination::GetOwnerToken () const
	{
		std::shared_ptr<GarlicDestination> sharedOwner;
		auto * leaseSetDestination
			= dynamic_cast<i2p::client::LeaseSetDestination *> (const_cast<GarlicDestination *> (this));
		if (leaseSetDestination)
		{
			try
			{
				std::shared_ptr<i2p::client::LeaseSetDestination> shared = leaseSetDestination->shared_from_this ();
				sharedOwner = std::static_pointer_cast<GarlicDestination> (std::move (shared));
			}
			catch (const std::bad_weak_ptr &)
			{
				// Non-shared test/embedding destination: use the active-use
				// token barrier instead.
			}
		}
		std::lock_guard<std::mutex> lock (m_OwnerTokenMutex);
		if (m_OwnerToken && sharedOwner) m_OwnerToken->BindSharedOwner (sharedOwner);
		return m_OwnerToken;
	}

	GarlicRoutingSession::GarlicRoutingSession (GarlicDestination * owner, bool attachLeaseSet)
		: m_LeaseSetUpdateStatus (attachLeaseSet ? eLeaseSetUpdated : eLeaseSetDoNotSend)
		, m_LeaseSetUpdateMsgID (0)
		, m_IsWithJava (false)
		, m_NumSentPackets (0)
		, m_LastSendTime (0)
	{
		if (owner) SetOwner (owner);
	}

	GarlicRoutingSession::GarlicRoutingSession ()
		: m_LeaseSetUpdateStatus (eLeaseSetDoNotSend)
		, m_LeaseSetUpdateMsgID (0)
	{
	}

	GarlicRoutingSession::~GarlicRoutingSession () { }

	GarlicOwnerLease GarlicRoutingSession::GetOwner () const
	{
		std::shared_ptr<GarlicOwnerToken> token;
		{
			std::lock_guard<std::mutex> lock (m_OwnerMutex);
			token = m_OwnerToken;
		}
		return GarlicOwnerLease (std::move (token));
	}

	void GarlicRoutingSession::SetOwner (GarlicDestination * owner)
	{
		std::shared_ptr<GarlicOwnerToken> token;
		if (owner) token = owner->GetOwnerToken ();
		std::lock_guard<std::mutex> lock (m_OwnerMutex);
		m_OwnerToken = std::move (token);
	}

	bool GarlicRoutingPath::IsCurrent () const
	{
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		const auto seconds = now / 1000;
		return outboundTunnel && remoteLease && outboundTunnel->IsEstablished () && now < leaseSetExpiry
			&& now < remoteLease->endDate && seconds >= updateTime && seconds - updateTime <= ROUTING_PATH_EXPIRATION_TIMEOUT;
	}

	bool GarlicRoutingPath::MatchesLeaseSet (const i2p::data::LeaseSet & leaseSet) const
	{
		return leaseSetExpiry == leaseSet.GetExpirationTime () && IsCurrent () && leaseSet.ContainsLease (*remoteLease);
	}

	std::shared_ptr<const GarlicRoutingPath> GarlicRoutingSession::GetSharedRoutingPath ()
	{
		std::shared_ptr<const GarlicRoutingPath> retired;
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (m_SharedRoutingPath && !m_SharedRoutingPath->IsCurrent ()) retired = std::move (m_SharedRoutingPath);
		return m_SharedRoutingPath;
	}

	std::shared_ptr<const GarlicRoutingPath> GarlicRoutingSession::SetSharedRoutingPath (
		const std::shared_ptr<GarlicRoutingPath> & path)
	{
		auto current = path ? std::make_shared<GarlicRoutingPath> (*path) : nullptr;
		std::shared_ptr<const GarlicRoutingPath> retired;
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (current)
		{
			current->updateTime = i2p::util::GetSecondsSinceEpoch ();
			if (!current->IsCurrent ()) return nullptr;
		}
		retired = std::exchange (m_SharedRoutingPath, std::move (current));
		return m_SharedRoutingPath;
	}

	bool GarlicRoutingSession::ClearSharedRoutingPath (const std::shared_ptr<const GarlicRoutingPath> & observed)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (!observed || observed != m_SharedRoutingPath) return false;
		m_SharedRoutingPath.reset ();
		return true;
	}

	void GarlicRoutingSession::TouchSharedRoutingPath (const std::shared_ptr<const GarlicRoutingPath> & observed)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (!observed || m_SharedRoutingPath != observed || !observed->IsCurrent ()) return;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		if (observed->updateTime == now) return;
		auto refreshed = std::make_shared<GarlicRoutingPath> (*observed);
		refreshed->updateTime = now;
		m_SharedRoutingPath = std::move (refreshed);
	}

	bool GarlicRoutingSession::MessageConfirmed (uint32_t msgID)
	{
		return msgID && ConfirmLeaseSetSubmission (msgID);
	}

	bool GarlicRoutingSession::ConfirmLeaseSetSubmission (uint32_t msgID)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (msgID == m_LeaseSetUpdateMsgID)
		{
			m_LeaseSetUpdateMsgID = 0;
			// A fresh local publication supersedes the sent one even
			// before a successor packet has supplied its own token.
			if (m_LeaseSetUpdateStatus != eLeaseSetSubmitted)
			{
				m_LeaseSetSubmissionPath.reset ();
				return false;
			}
			if (i2p::util::GetMillisecondsSinceEpoch () > m_LeaseSetSubmissionTime + LEASESET_CONFIRMATION_TIMEOUT)
			{
				m_LeaseSetUpdateStatus = eLeaseSetUpdated;
				RetireUnconfirmedLeaseSetPath ();
				return false;
			}
			m_LeaseSetUpdateStatus = eLeaseSetUpToDate;
			m_LeaseSetSubmissionPath.reset ();
			LogPrint (eLogInfo, "Garlic: LeaseSet update confirmed");
			return true;
		}
		return false;
	}

	void GarlicRoutingSession::CleanupUnconfirmedLeaseSet (uint64_t ts)
	{
		uint32_t updateMsgID = 0;
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			if ((m_LeaseSetUpdateMsgID || m_LeaseSetUpdateStatus == eLeaseSetSubmitted)
				&& ts * 1000LL > m_LeaseSetSubmissionTime + LEASESET_CONFIRMATION_TIMEOUT)
			{
				updateMsgID = m_LeaseSetUpdateMsgID;
				m_LeaseSetUpdateMsgID = 0;
				if (m_LeaseSetUpdateStatus == eLeaseSetSubmitted)
				{
					m_LeaseSetUpdateStatus = eLeaseSetUpdated;
					RetireUnconfirmedLeaseSetPath ();
				}
				else
					m_LeaseSetSubmissionPath.reset ();
			}
		}
		// Drop the delivery-status ownership outside the session lock.
		auto owner = GetOwner ();
		if (updateMsgID && owner) owner->RemoveDeliveryStatusSession (updateMsgID, this);
	}

	std::vector<std::shared_ptr<I2NPMessage>> GarlicRoutingSession::WrapMultipleMessages (
		const std::vector<std::shared_ptr<const I2NPMessage>> & msgs)
	{
		std::vector<std::shared_ptr<I2NPMessage>> ret;
		for (auto & msg : msgs) ret.push_back (WrapSingleMessage (msg));
		return ret;
	}

	ElGamalAESSession::ElGamalAESSession (GarlicDestination * owner,
		std::shared_ptr<const i2p::data::RoutingDestination> destination, int numTags, bool attachLeaseSet)
		: GarlicRoutingSession (owner, attachLeaseSet)
		, m_Destination (destination)
		, m_RequiresOwner (owner != nullptr)
		, m_NumTags (std::clamp (numTags, 0, (int)MAX_ELGAMAL_AES_TAGS))
	{
		// create new session tags and session key
		if (RAND_bytes (m_SessionKey, 32) == 1)
			m_SessionKeyValid = true;
		else
		{
			OPENSSL_cleanse (m_SessionKey, sizeof (m_SessionKey));
			LogPrint (eLogError, "Garlic: Can't generate ElGamal/AES session key");
		}
		m_Encryption.SetKey (m_SessionKey);
	}

	ElGamalAESSession::ElGamalAESSession (const uint8_t * sessionKey, const SessionTag & sessionTag)
		: m_NumTags (1)
	{
		// Allocate the list node before copying the key. A constructor
		// that throws would skip the session destructor.
		m_SessionTags.push_back (sessionTag);
		m_SessionTags.back ().creationTime = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		if (sessionKey)
		{
			memcpy (m_SessionKey, sessionKey, 32);
			m_SessionKeyValid = true;
		}
		else
			OPENSSL_cleanse (m_SessionKey, sizeof (m_SessionKey));
		m_Encryption.SetKey (m_SessionKey);
	}

	std::shared_ptr<I2NPMessage> ElGamalAESSession::WrapSingleMessage (
		std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options)
	{
		// The tag list, the CBC state, the IV and the unconfirmed-tag map are
		// shared by every caller that wraps to this destination, and the
		// delivery-status callback below re-enters the owner, so the whole
		// wrapping path runs under the recursive session lock.
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		if (msg && !msg->HasHeader ()) return nullptr;
		if (m_RequiresOwner && !GetOwner ()) return nullptr;
		if (!m_SessionKeyValid)
		{
			LogPrint (eLogError, "Garlic: ElGamal/AES session key is not available");
			return nullptr;
		}
		auto m = NewI2NPMessage ();
		if (!m) return nullptr;
		m->Align (12); // in order to get buf aligned to 16 (12 + 4)
		const size_t baseLen = m->len;
		const size_t capacity = baseLen <= m->maxLen ? m->maxLen - baseLen : 0;
		// Worst case envelope: length, ElGamal block, freshly generated tags,
		// AES block header, garlic payload and padding. Refuse oversized
		// input before consuming a tag or mutating session state.
		const size_t worstTags = static_cast<size_t> (options.TagCount (m_NumTags)) * 32;
		const size_t worstOverhead = 636 + worstTags;
		if (msg && (capacity < worstOverhead || msg->GetLength () > capacity - worstOverhead))
		{
			LogPrint (eLogWarning, "Garlic: message of ", msg->GetLength (), " bytes is too large to wrap");
			return nullptr;
		}
		size_t len = 0;
		uint8_t * buf = m->GetPayload () + 4; // 4 bytes for length

		// find non-expired tag
		bool tagFound = false;
		SessionTag tag;
		if (m_NumTags > 0)
		{
			uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
			while (!m_SessionTags.empty ())
			{
				if (TagCurrent (m_SessionTags.front ().creationTime, ts, OUTGOING_TAGS_EXPIRATION_TIMEOUT))
				{
					tag = m_SessionTags.front ();
					m_SessionTags.pop_front (); // use same tag only once
					tagFound = true;
					break;
				}
				else
					m_SessionTags.pop_front (); // remove expired tag
			}
		}
		// create message
		if (!tagFound) // new session
		{
			LogPrint (eLogInfo, "Garlic: No tags available, will use ElGamal");
			if (!m_Destination)
			{
				LogPrint (eLogError, "Garlic: Can't use ElGamal for unknown destination");
				return nullptr;
			}
			if (capacity < 4 + 514)
			{
				LogPrint (eLogError, "Garlic: No room for ElGamal block");
				return nullptr;
			}
			// create ElGamal block. The padding is ignored by the receiver but
			// is part of the encrypted plaintext, so it must not carry
			// uninitialized stack contents.
			ElGamalBlock elGamal;
			i2p::modern::ScopeExit eraseBlock ([&elGamal] { OPENSSL_cleanse (&elGamal, sizeof (elGamal)); });
			memcpy (elGamal.sessionKey, m_SessionKey, 32);
			if (RAND_bytes (elGamal.preIV, 32) != 1) // Pre-IV
			{
				LogPrint (eLogError, "Garlic: Can't generate ElGamal pre-IV");
				return nullptr;
			}
			memset (elGamal.padding, 0, sizeof (elGamal.padding));
			uint8_t iv[32]; // IV is first 16 bytes
			if (!SHA256 (elGamal.preIV, 32, iv)) return nullptr;
			if (!m_Destination->Encrypt ((uint8_t *)&elGamal, buf))
			{
				LogPrint (eLogError, "Garlic: Destination has no usable ElGamal encryptor");
				return nullptr;
			}
			m_IV = iv;
			buf += 514;
			len += 514;
		}
		else // existing session
		{
			if (capacity < 4 + 32)
			{
				LogPrint (eLogError, "Garlic: No room for session tag");
				return nullptr;
			}
			// session tag
			memcpy (buf, tag, 32);
			uint8_t iv[32]; // IV is first 16 bytes
			if (!SHA256 (tag, 32, iv)) return nullptr;
			m_IV = iv;
			buf += 32;
			len += 32;
		}
		// AES block
		if (len > capacity - 4)
		{
			LogPrint (eLogError, "Garlic: No room for AES block");
			return nullptr;
		}
		PreparedPayload prepared;
		const auto available = capacity - 4 - len;
		i2p::modern::ScopeExit eraseOnFailure ([buf, available] { OPENSSL_cleanse (buf, available); });
		const size_t blockSize = CreateAESBlock (buf, available, m_IV, msg, options, prepared);
		if (!blockSize)
		{
			LogPrint (eLogError, "Garlic: Can't create AES block");
			return nullptr;
		}
		len += blockSize;
		htobe32buf (m->GetPayload (), static_cast<uint32_t> (len));
		m->len = baseLen + 4 + len;
		m->FillI2NPMessageHeader (eI2NPGarlic);
		if (!CommitPreparedPayload (prepared)) return nullptr;
		eraseOnFailure.dismiss ();
		return m;
	}

	void ElGamalAESSession::CancelDeliveryAcknowledgement (uint32_t token)
	{
		if (!token) return;
		std::unique_ptr<UnconfirmedTags> removed;
		{
			std::lock_guard<std::recursive_mutex> l (m_StateMutex);
			auto it = m_UnconfirmedTagsMsgs.find (token);
			if (it != m_UnconfirmedTagsMsgs.end ())
			{
				removed = std::move (it->second);
				m_UnconfirmedTagsMsgs.erase (it);
			}
			if (GetLeaseSetUpdateMsgID () == token)
			{
				if (GetLeaseSetUpdateStatus () == eLeaseSetSubmitted) SetLeaseSetUpdateStatus (eLeaseSetUpdated);
				SetLeaseSetUpdateMsgID (0);
				SetLeaseSetSubmissionTime (0);
			}
		}
		if (removed)
			for (auto & tag : removed->sessionTags) tag.Wipe ();
		if (auto owner = GetOwner ()) owner->RemoveDeliveryStatusSession (token, this);
		// `removed` is destroyed here outside the session lock after its
		// one-time tags have been wiped.
	}

	size_t ElGamalAESSession::CreateAESBlock (uint8_t * buf, size_t capacity, const uint8_t * iv,
		std::shared_ptr<const I2NPMessage> msg, GarlicDeliveryOptions options, PreparedPayload & prepared)
	{
		size_t blockSize = 0;
		prepared.owner = GetOwner ();
		if (prepared.owner) prepared.replyRun = prepared.owner->ReplyKeyGeneration ();
		const int count
			= prepared.owner && options.NeedsTags (m_NumTags, m_SessionTags.size ()) ? options.TagCount (m_NumTags) : 0;
		const size_t headerSize = 2 + 4 + 32 + 1; // tag count, payload size, hash, flag
		const size_t tagsSize = static_cast<size_t> (count) * 32;
		// Keep room for the worst-case PKCS#7-style block padding below.
		constexpr size_t maxPadding = 15;
		if (capacity < headerSize + tagsSize + maxPadding) return 0;
		auto & newTags = prepared.tags;
		if (count) newTags = GenerateSessionTags (count);
		if (count && !newTags) return 0;
		htobuf16 (buf, newTags ? htobe16 (static_cast<uint16_t> (newTags->sessionTags.size ())) : 0); // tag count
		blockSize += 2;
		if (newTags) // session tags recreated
		{
			for (const auto & tag : newTags->sessionTags)
			{
				memcpy (buf + blockSize, tag.data (), 32); // tags
				blockSize += 32;
			}
		}
		uint8_t * payloadSize = buf + blockSize; // avoid unaligned uint32_t access
		blockSize += 4;
		uint8_t * payloadHash = buf + blockSize;
		blockSize += 32;
		buf[blockSize] = 0; // flag
		blockSize++;
		size_t len = CreateGarlicPayload (buf + blockSize, capacity - blockSize - maxPadding, msg, options, prepared);
		if (!len) return 0;
		htobe32buf (payloadSize, static_cast<uint32_t> (len));
		if (!SHA256 (buf + blockSize, len, payloadHash)) return 0;
		blockSize += len;
		const size_t rem = blockSize % 16;
		if (rem)
		{
			const size_t padding = 16 - rem;
			// The receiver ignores this padding, but it must not expose stale
			// heap contents. Java AESEngine.getPadding() uses the CSPRNG.
			if (RAND_bytes (buf + blockSize, static_cast<int> (padding)) != 1)
			{
				LogPrint (eLogError, "Garlic: Can't generate AES block padding");
				return 0;
			}
			blockSize += padding;
		}
		if (!m_Encryption.EncryptChecked (buf, blockSize, iv, buf))
		{
			LogPrint (eLogError, "Garlic: Can't encrypt the AES block");
			return 0;
		}
		return blockSize;
	}

	size_t ElGamalAESSession::CreateGarlicPayload (uint8_t * payload, size_t capacity,
		std::shared_ptr<const I2NPMessage> msg, const GarlicDeliveryOptions & options, PreparedPayload & prepared)
	{
		const bool isDestination = m_Destination ? m_Destination->IsDestination () : false;
		const size_t mainCloveSize = msg ? 1 + (isDestination ? 32 : 0) + msg->GetLength () + 4 + 8 + 3 : 0;
		const size_t reserved = 1 + mainCloveSize + 15; // clove count, message clove, trailer
		if (capacity < reserved)
		{
			LogPrint (eLogWarning, "Garlic: payload does not fit into the message");
			return 0; // newTags released by the unique_ptr
		}
		size_t optionalCapacity = capacity - reserved;
		const uint64_t ts = i2p::util::GetMillisecondsSinceEpoch ();
		prepared.timestamp = ts;
		auto & owner = prepared.owner;
		if (options.deliveryToken && !owner)
		{
			LogPrint (eLogError, "Garlic: DeliveryStatus correlation needs a destination owner");
			return 0;
		}
		auto & msgID = prepared.msgID;
		msgID = options.deliveryToken;
		if (msgID)
		{
			if (!owner || m_UnconfirmedTagsMsgs.contains (msgID) || GetLeaseSetUpdateMsgID () == msgID
				|| owner->HasDeliveryStatusToken (msgID))
			{
				LogPrint (eLogWarning, "Garlic: DeliveryStatus token is already in use");
				return 0;
			}
		}
		else
		{
			bool generated = false;
			for (int attempt = 0; attempt < 8; ++attempt)
			{
				if (RAND_bytes (reinterpret_cast<uint8_t *> (&msgID), sizeof (msgID)) != 1)
				{
					LogPrint (eLogError, "Garlic: Can't generate garlic message ID");
					return 0;
				}
				if (msgID && !m_UnconfirmedTagsMsgs.contains (msgID) && GetLeaseSetUpdateMsgID () != msgID
					&& (!owner || !owner->HasDeliveryStatusToken (msgID)))
				{
					generated = true;
					break;
				}
			}
			if (!generated)
			{
				LogPrint (eLogError, "Garlic: Can't allocate a fresh garlic message ID");
				return 0;
			}
		}
		size_t size = 0;
		uint8_t * numCloves = payload + size;
		*numCloves = 0;
		size++;

		if (owner)
		{
			const auto status = GetLeaseSetUpdateStatus ();
			prepared.leaseSetExpired = status == eLeaseSetSubmitted
				&& ts > GetLeaseSetSubmissionTime () + LEASESET_CONFIRMATION_TIMEOUT;
			const bool attach = options.bundleLeaseSet && (prepared.leaseSetExpired || status == eLeaseSetUpdated);
			const bool requestStatus = options.deliveryToken != 0;
			if (prepared.tags || attach || requestStatus)
			{
				// clove is DeliveryStatus
				auto cloveSize = CreateDeliveryStatusClove (payload + size, optionalCapacity, prepared);
				if (cloveSize > 0) // successive?
				{
					size += cloveSize;
					optionalCapacity -= cloveSize;
					(*numCloves)++;
					prepared.statusClove = true;
				}
				else
				{
					LogPrint (eLogWarning, "Garlic: DeliveryStatus clove was not created");
					if (requestStatus) return 0;
				}
			}
			// attach LeaseSet
			if (attach)
			{
				auto leaseSet = owner->GetLeaseSet ();
				auto leaseSetMsg = leaseSet ? CreateDatabaseStoreMsg (leaseSet) : nullptr;
				auto cloveSize
					= leaseSetMsg ? CreateGarlicClove (payload + size, optionalCapacity, leaseSetMsg, false) : 0;
				if (cloveSize > 0)
				{
					size += cloveSize;
					optionalCapacity -= cloveSize;
					(*numCloves)++;
					prepared.leaseSetClove = true;
				}
				else
					LogPrint (eLogWarning, "Garlic: LeaseSet clove was not created");
			}
		}
		if (msg) // clove message itself if presented
		{
			// reserved space guarantees this succeeds
			auto cloveSize = CreateGarlicClove (payload + size, capacity - size, msg, isDestination);
			if (cloveSize > 0)
			{
				size += cloveSize;
				(*numCloves)++;
			}
			else
			{
				LogPrint (eLogError, "Garlic: Message clove was not created");
				return 0;
			}
		}
		if (!*numCloves)
		{
			// A garlic payload that announces no clove is invalid on the
			// receiving side (IsValidCloveCount) and confirms nothing. Refuse to
			// emit it instead of producing a message every peer must drop.
			LogPrint (eLogWarning, "Garlic: no clove could be created for the payload");
			return 0;
		}
		memset (payload + size, 0, 3); // certificate of message
		size += 3;
		htobe32buf (payload + size, msgID); // MessageID
		size += 4;
		htobe64buf (payload + size, ts + 8000); // Expiration of message, 8 sec
		size += 8;

		return size;
	}

	bool ElGamalAESSession::CommitPreparedPayload (PreparedPayload & prepared)
	{
		// The caller still holds the session lock. Register the reply
		// before handing off the envelope. A refusal must preserve every
		// earlier registration, including one with a colliding token.
		auto & owner = prepared.owner;
		const auto msgID = prepared.msgID;
		if ((m_RequiresOwner && !owner) || (owner && GetOwner () != owner.get ())) return false;
		bool registeredStatus = false;
		bool insertedTags = false;
		i2p::modern::ScopeExit rollback ([&]
			{
				if (insertedTags) m_UnconfirmedTagsMsgs.erase (msgID);
				if (registeredStatus) owner->RemoveDeliveryStatusSession (msgID, this);
			});
		if (prepared.statusClove)
		{
			if (!owner || !owner->TryRegisterDeliveryStatus (shared_from_this (), msgID)) return false;
			registeredStatus = true;
			if (prepared.tags)
			{
				prepared.tags->msgID = msgID;
				insertedTags = m_UnconfirmedTagsMsgs.emplace (msgID, std::move (prepared.tags)).second;
				if (!insertedTags) return false;
			}
			if (prepared.replyRun)
			{
				if (!owner->AddSessionKey (prepared.replyKey, prepared.replyTag, prepared.replyRun)) return false;
			}
			else if (owner->ReplyKeyGeneration () || !owner->SubmitSessionKey (prepared.replyKey, prepared.replyTag))
				return false;
		}
		if (prepared.leaseSetExpired)
		{
			SetLeaseSetUpdateStatus (eLeaseSetUpdated);
			RetireUnconfirmedLeaseSetPath ();
		}
		if (prepared.leaseSetClove && prepared.statusClove)
		{
			const uint32_t previous = GetLeaseSetUpdateMsgID ();
			if (previous && previous != msgID) owner->RemoveDeliveryStatusSession (previous, this);
			SetLeaseSetUpdateStatus (eLeaseSetSubmitted);
			SetLeaseSetUpdateMsgID (msgID);
			SetLeaseSetSubmissionTime (prepared.timestamp);
		}
		rollback.dismiss ();
		return true;
	}

	size_t ElGamalAESSession::CreateGarlicClove (
		uint8_t * buf, size_t capacity, std::shared_ptr<const I2NPMessage> msg, bool isDestination)
	{
		if (!msg) return 0;
		const size_t needed = 1 + (isDestination ? 32 : 0) + msg->GetLength () + 4 + 8 + 3;
		if (capacity < needed) return 0;
		uint64_t ts = i2p::util::GetMillisecondsSinceEpoch () + 8000; // 8 sec
		size_t size = 0;
		if (isDestination)
		{
			buf[size] = eGarlicDeliveryTypeDestination << 5; // delivery instructions flag destination
			size++;
			memcpy (buf + size, m_Destination->GetIdentHash (), 32);
			size += 32;
		}
		else
		{
			buf[size] = 0; // delivery instructions flag local
			size++;
		}

		memcpy (buf + size, msg->GetBuffer (), msg->GetLength ());
		size += msg->GetLength ();
		uint32_t cloveID;
		if (RAND_bytes ((uint8_t *)&cloveID, sizeof (cloveID)) != 1)
		{
			LogPrint (eLogError, "Garlic: Can't generate clove ID");
			return 0;
		}
		htobe32buf (buf + size, cloveID); // CloveID
		size += 4;
		htobe64buf (buf + size, ts); // Expiration of clove
		size += 8;
		memset (buf + size, 0, 3); // certificate of clove
		size += 3;
		return size;
	}

	size_t ElGamalAESSession::CreateDeliveryStatusClove (uint8_t * buf, size_t capacity, PreparedPayload & prepared)
	{
		size_t size = 0;
		auto & owner = prepared.owner;
		if (owner)
		{
			auto pool = owner->GetTunnelPool ();
			auto inboundTunnel = pool ? pool->GetNextInboundTunnel () : nullptr;
			if (inboundTunnel)
			{
				// The encrypted DeliveryStatus (one fixed-size tag set) plus
				// the tunnel/clove headers is far below this bound. Check it
				// before creating the key so a failed attempt does not leave
				// an unused tag behind.
				if (capacity < 512) return 0;
				// create msg first so the exact capacity check happens before
				// writing
				auto status = CreateDeliveryStatusMsg (prepared.msgID);
				if (!status || !prepared.replyKey.Randomize () || !prepared.replyTag.Randomize ()) return 0;
				ElGamalAESSession garlic (prepared.replyKey, prepared.replyTag);
				auto msg = garlic.WrapSingleMessage (std::move (status));
				if (!msg) return 0;
				const size_t needed = 1 + 32 + 4 + msg->GetLength () + 4 + 8 + 3;
				if (capacity < needed) return 0;
				buf[size] = eGarlicDeliveryTypeTunnel << 5; // delivery instructions flag tunnel
				size++;
				// hash and tunnelID sequence is reversed for Garlic
				memcpy (buf + size, inboundTunnel->GetNextIdentHash (), 32); // To Hash
				size += 32;
				htobe32buf (buf + size, inboundTunnel->GetNextTunnelID ()); // tunnelID
				size += 4;
				memcpy (buf + size, msg->GetBuffer (), msg->GetLength ());
				size += msg->GetLength ();
				// fill clove
				uint64_t ts = i2p::util::GetMillisecondsSinceEpoch () + 8000; // 8 sec
				uint32_t cloveID;
				if (RAND_bytes ((uint8_t *)&cloveID, sizeof (cloveID)) != 1)
				{
					LogPrint (eLogError, "Garlic: Can't generate DeliveryStatus clove ID");
					return 0;
				}
				htobe32buf (buf + size, cloveID); // CloveID
				size += 4;
				htobe64buf (buf + size, ts); // Expiration of clove
				size += 8;
				memset (buf + size, 0, 3); // certificate of clove
				size += 3;
			}
			else
				LogPrint (eLogError, "Garlic: No inbound tunnels in the pool for DeliveryStatus");
		}
		else
			LogPrint (eLogWarning, "Garlic: Missing local LeaseSet");

		return size;
	}

	std::unique_ptr<ElGamalAESSession::UnconfirmedTags> ElGamalAESSession::GenerateSessionTags (int count)
	{
		auto tags = std::make_unique<UnconfirmedTags> (count);
		tags->tagsCreationTime = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		for (auto & tag : tags->sessionTags)
		{
			if (!tag.Randomize ())
			{
				// Never announce a partially random or zero tag set.
				for (auto & failed : tags->sessionTags) failed.Fill (0);
				LogPrint (eLogError, "Garlic: Can't generate ElGamal/AES session tags");
				return nullptr;
			}
			tag.creationTime = tags->tagsCreationTime;
		}
		return tags;
	}

	bool ElGamalAESSession::MessageConfirmed (uint32_t msgID)
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		TagsConfirmed (msgID);
		if (!GarlicRoutingSession::MessageConfirmed (msgID)) CleanupExpiredTags ();
		return true;
	}

	void ElGamalAESSession::TagsConfirmed (uint32_t msgID)
	{
		TagsConfirmedImpl (msgID, nullptr);
	}

	void ElGamalAESSession::TagsConfirmedImpl (uint32_t msgID, void (*checkpoint) ())
	{
		uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto it = m_UnconfirmedTagsMsgs.find (msgID);
		if (it != m_UnconfirmedTagsMsgs.end ())
		{
			auto & tags = it->second;
			// A delayed ACK must not admit a set that cleanup would
			// already have discarded as unconfirmed.
			if (TagCurrent (tags->tagsCreationTime, ts, OUTGOING_TAGS_CONFIRMATION_TIMEOUT))
			{
				// A failed later node must not publish a prefix that a repeated
				// confirmation could admit again as one-time session tags.
				std::list<SessionTag> pending;
				for (const auto & tag : tags->sessionTags)
				{
					if (checkpoint) checkpoint ();
					pending.push_back (tag);
				}
				m_SessionTags.splice (m_SessionTags.end (), pending);
			}
			m_UnconfirmedTagsMsgs.erase (it);
		}
	}

	bool ElGamalAESSession::CleanupExpiredTags ()
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		for (auto it = m_SessionTags.begin (); it != m_SessionTags.end ();)
		{
			if (!TagCurrent (it->creationTime, ts, OUTGOING_TAGS_EXPIRATION_TIMEOUT))
				it = m_SessionTags.erase (it);
			else
				++it;
		}
		CleanupUnconfirmedTags ();
		CleanupUnconfirmedLeaseSet (ts);
		return !m_SessionTags.empty () || !m_UnconfirmedTagsMsgs.empty ();
	}

	bool ElGamalAESSession::CleanupUnconfirmedTags ()
	{
		std::lock_guard<std::recursive_mutex> l (m_StateMutex);
		bool ret = false;
		uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		// delete expired unconfirmed tags
		for (auto it = m_UnconfirmedTagsMsgs.begin (); it != m_UnconfirmedTagsMsgs.end ();)
		{
			if (!TagCurrent (it->second->tagsCreationTime, ts, OUTGOING_TAGS_CONFIRMATION_TIMEOUT))
			{
				if (auto owner = GetOwner ()) owner->RemoveDeliveryStatusSession (it->first, this);
				it = m_UnconfirmedTagsMsgs.erase (it);
				ret = true;
			}
			else
				++it;
		}
		return ret;
	}

	GarlicDestination::GarlicDestination ()
		: m_IsIdling (false)
		, m_NumTags (32)
		, // 32 tags by default
		m_LastIncomingSessionTimestamp (0)
		, m_NumRatchetInboundTags (0) // 0 means standard
	{
		m_OwnerToken = std::make_shared<GarlicOwnerToken> (this);
	}

	std::mt19937 & GarlicDestination::GetRng ()
	{
		// One generator per thread: the destination service, streaming,
		// datagram, torrent and timer threads all ask for random selection,
		// and a shared std::mt19937 would be read and written concurrently.
		thread_local std::mt19937 rng (i2p::util::GetRngSeed ());
		return rng;
	}

	GarlicDestination::~GarlicDestination ()
	{
		std::shared_ptr<GarlicOwnerToken> token;
		{
			std::lock_guard<std::mutex> lock (m_OwnerTokenMutex);
			token.swap (m_OwnerToken);
		}
		if (token) token->Retire ();
	}

	void GarlicDestination::CleanUp ()
	{
		// Retire the current session authority before destroying
		// session state. Existing lease holders either keep a
		// shared-owned destination alive or are drained before this
		// method returns; a fresh token lets a later restart attach
		// new sessions.
		auto retiredToken = std::make_shared<GarlicOwnerToken> (this);
		// Detach and destroy every session outside the locks. The ElGamal map
		// used to be iterated and cleared without any lock while another
		// thread could insert into it, and every map was destroyed under its
		// mutex.
		std::unordered_map<i2p::data::IdentHash, ElGamalAESSessionPtr> sessions;
		std::unordered_map<RatchetSessionKey, ECIESX25519AEADRatchetSessionPtr, RatchetSessionKeyHash> ratchetSessions;
		std::unordered_map<uint32_t, GarlicRoutingSessionPtr> deliveryStatusSessions;
		std::unordered_map<SessionTag, std::shared_ptr<AESDecryption>, std::hash<i2p::data::Tag<32>>> tags;
		std::unordered_map<uint64_t, ECIESX25519AEADRatchetIndexTagset> ratchetTags;
		std::deque<std::pair<i2p::data::Tag<32>, uint64_t>> newSessionKeys;
		// Prepare every potentially allocating container before replacing
		// the owner. Retirement runs outside all gates on every exit.
		{
			std::lock_guard<std::mutex> lock (m_OwnerTokenMutex);
			retiredToken.swap (m_OwnerToken);
		}
		i2p::modern::ScopeExit retire ([&retiredToken] { if (retiredToken) retiredToken->Retire (); });
		{
			std::lock_guard<std::mutex> l (m_SessionsMutex);
			sessions.swap (m_Sessions);
			ratchetSessions.swap (m_ECIESx25519Sessions);
		}
		{
			std::lock_guard<std::mutex> l (m_DeliveryStatusSessionsMutex);
			deliveryStatusSessions.swap (m_DeliveryStatusSessions);
		}
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			tags.swap (m_Tags);
			ratchetTags.swap (m_ECIESx25519Tags);
		}
		{
			std::lock_guard<std::mutex> l (m_NewSessionKeysMutex);
			newSessionKeys.swap (m_NewSessionKeys);
		}
		m_CloveReplayFilter.Clear ();
		for (auto & it : sessions) it.second->SetOwner (nullptr);
		for (auto & it : ratchetSessions)
		{
			it.second->Terminate ();
			it.second->SetOwner (nullptr);
		}
		// The local maps and the tag maps are destroyed here, outside every
		// lock, because a tagset destructor can call back into its session.
	}
	bool ReplyKeyScope::IsCurrent (const GarlicDestination & destination) const
	{
		if (!m_Bound) return true;
		const auto run = m_Run.lock ();
		return run && run == destination.ReplyKeyGeneration ();
	}

	bool GarlicDestination::AddSessionKey (const uint8_t * key, const uint8_t * tag)
	{
		return AddSessionKey (key, tag, {});
	}

	bool GarlicDestination::AddSessionKey (const uint8_t * key, const uint8_t * tag,
		const std::shared_ptr<const void> & run)
	{
		if (!key || !tag) return false;
		const auto ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		auto decryption = std::make_shared<AESDecryption> (key, ReplyKeyScope (run));
		std::lock_guard<std::mutex> l (m_TagsMutex);
		if (run && run != ReplyKeyGeneration ()) return false;
		if (m_Tags.size () >= MAX_INCOMING_ELGAMAL_TAGS) return false;
		return m_Tags.try_emplace (SessionTag (tag, ts), std::move (decryption)).second;
	}

	void GarlicDestination::MakeRoomForECIESx25519Tag (size_t minSlots, std::vector<ReceiveRatchetTagSetPtr> & removed,
		const ReceiveRatchetTagSet * extending)
	{
		if (!minSlots) minSlots = 1;
		if (m_ECIESx25519Tags.size () + minSlots <= MAX_INCOMING_ECIES_TAGS) return;
		auto drop = [&removed] (ECIESX25519AEADRatchetIndexTagset & entry)
		{
			// Keep the tagset alive until the caller has released m_TagsMutex.
			if (entry.tagset) removed.push_back (std::move (entry.tagset));
		};
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		for (auto it = m_ECIESx25519Tags.begin (); it != m_ECIESx25519Tags.end ();)
		{
			const auto & entry = it->second;
			const auto * reply = entry.tagset ? entry.tagset->GetReplyScope () : nullptr;
			if (!entry.tagset || entry.tagset->IsExpired (now) || entry.tagset->IsIndexExpired (entry.index)
				|| entry.tagset->IsSessionTerminated () || (reply && !reply->IsCurrent (*this)))
			{
				drop (it->second);
				it = m_ECIESx25519Tags.erase (it);
			}
			else
				++it;
		}
		// A one-shot reply has no alternate tag window. Evicting it
		// after admission would turn local pressure into a peer timeout.
		// Refuse admission if every remaining tag is a live reply.
		for (auto it = m_ECIESx25519Tags.begin (); it != m_ECIESx25519Tags.end ()
			&& m_ECIESx25519Tags.size () + minSlots > MAX_INCOMING_ECIES_TAGS;)
		{
			// A partial window still needs its first tag. Do not evict
			// this same window while trying to extend it.
			if (it->second.tagset->GetReplyScope () || it->second.tagset.get () == extending)
			{
				++it;
				continue;
			}
			drop (it->second);
			it = m_ECIESx25519Tags.erase (it);
		}
	}

	bool GarlicDestination::AddECIESx25519Key (const uint8_t * key, uint64_t tag)
	{
		return AddECIESx25519Key (key, tag, {});
	}

	bool GarlicDestination::AddECIESx25519Key (const uint8_t * key, uint64_t tag,
		const std::shared_ptr<const void> & run)
	{
		if (!key) return false;
		auto tagset = std::make_shared<SymmetricKeyTagSet> (this, key, run);
		// Release removed tagsets after the mutex. Their destructors
		// may call back into a session.
		std::vector<ReceiveRatchetTagSetPtr> removed;
		std::lock_guard<std::mutex> l (m_TagsMutex);
		if (run && run != ReplyKeyGeneration ()) return false;
		if (m_ECIESx25519Tags.contains (tag)) return false;
		MakeRoomForECIESx25519Tag (1, removed);
		if (m_ECIESx25519Tags.size () >= MAX_INCOMING_ECIES_TAGS)
		{
			if (g_ECIESTagBudgetDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Incoming ECIES tag budget exceeded");
			return false;
		}
		return m_ECIESx25519Tags.emplace (tag, ECIESX25519AEADRatchetIndexTagset { 0, tagset }).second;
	}

	bool GarlicDestination::SubmitSessionKey (const uint8_t * key, const uint8_t * tag)
	{
		return AddSessionKey (key, tag);
	}

	bool GarlicDestination::SubmitECIESx25519Key (const uint8_t * key, uint64_t tag)
	{
		return AddECIESx25519Key (key, tag);
	}

	void GarlicDestination::HandleGarlicMessage (std::shared_ptr<I2NPMessage> msg)
	{
		// Envelope selection is a fixed order, not a guess: (1) an
		// ECIES-X25519 ratchet tag, (2) an ElGamal/AES+SessionTag block
		// (16-byte aligned and at least 32 bytes for the tag), (3) a
		// new-session envelope, chosen as ElGamal/AES only when the length is
		// 2 mod 16, at least 514 bytes (the encrypted block) and the
		// destination still has an ElGamal key; otherwise an ECIES-X25519 New
		// Session message is assumed. A failed step must not consume state
		// for the next one, so a tag is erased only by the branch that then
		// uses it. Runs on the executor that owns this destination
		// (LeaseSetDestination drains its incoming queue on its own service).
		// The shared tag and session maps are still locked because transport
		// threads insert received session keys and tags from outside that
		// executor.
		if (!msg || !msg->HasHeader () || msg->GetPayloadLength () < 4)
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Message is too short for a length prefix");
			return;
		}
		// Publish the enclosing garlic's origin for synchronous clove
		// dispatch, including destination-owned ROUTER cloves that must not
		// forward directly after arriving through a tunnel.
		I2NPCloveOriginScope cloveOriginScope (msg->IsTunnelOrigin ());
		uint8_t * buf = msg->GetPayload ();
		const size_t payloadLength = msg->GetLength () - I2NP_HEADER_SIZE;
		uint32_t length = bufbe32toh (buf);
		if (length > payloadLength - 4)
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (
					eLogWarning, "Garlic: Message length ", length, " exceeds payload length ", payloadLength - 4);
			return;
		}
		if (length < 8)
		{
			// every supported encryption envelope is longer than the tag
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Message length ", length, " is too short");
			return;
		}
		auto mod = length & 0x0f; // %16
		buf += 4; // length

		// try ECIESx25519 tag, might be used even is ratchets not supported
		bool found = HandleECIESx25519TagMessage (buf, length);
		if (!found)
		{
			// AES block is a multiple of 16 and starts with a 32-byte tag.
			std::shared_ptr<AESDecryption> decryption;
			if (!mod && length >= 32)
			{
				std::lock_guard<std::mutex> l (m_TagsMutex);
				auto it = m_Tags.find (SessionTag (buf));
				if (it != m_Tags.end ())
				{
					// tag found. Use AES; a tag is consumed by exactly one
					// message even if decryption or the payload later fails.
					if (IncomingTagCurrent (it->first.creationTime, i2p::util::GetSecondsSinceEpoch ())
						&& it->second && it->second->IsCurrent (*this))
						decryption = it->second;
					m_Tags.erase (it);
					if (!decryption) return;
				}
			}
			if (decryption)
			{
				uint8_t iv[32]; // IV is first 16 bytes
				if (!SHA256 (buf, 32, iv) || !decryption->DecryptChecked (buf + 32, length - 32, iv, buf + 32))
					return;
				HandleAESBlock (buf + 32, length - 32, decryption, msg->from);
				found = true;
			}
			if (!found) // assume new session
			{
				// AES tag not found. Handle depending on encryption type
				// try ElGamal/AES first if leading block is 514
				ElGamalBlock elGamal;
				i2p::modern::ScopeExit eraseBlock ([&elGamal] { OPENSSL_cleanse (&elGamal, sizeof (elGamal)); });
				if (mod == 2 && length >= 514 && SupportsEncryptionType (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)
					&& Decrypt (buf, (uint8_t *)&elGamal, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL))
				{
					auto newSessionDecryption = std::make_shared<AESDecryption> (elGamal.sessionKey);
					uint8_t iv[32]; // IV is first 16 bytes
					if (!SHA256 (elGamal.preIV, 32, iv)
						|| !newSessionDecryption->DecryptChecked (buf + 514, length - 514, iv, buf + 514))
						return;
					HandleAESBlock (buf + 514, length - 514, newSessionDecryption, msg->from);
				}
				else if (SupportsRatchets ())
				{
					// otherwise ECIESx25519
					auto ts = i2p::util::GetMillisecondsSinceEpoch ();
					if (ts > m_LastIncomingSessionTimestamp + INCOMING_SESSIONS_MINIMAL_INTERVAL)
					{
						auto session = std::make_shared<ECIESX25519AEADRatchetSession> (this, false); // incoming
						if (session->HandleNextMessage (buf, length, nullptr, 0))
							m_LastIncomingSessionTimestamp = ts;
						else if (g_GarlicParseDrops.Record ())
							LogPrint (eLogError, "Garlic: Can't handle ECIES-X25519-AEAD-Ratchet message");
					}
					else if (g_GarlicParseDrops.Record ())
						LogPrint (eLogWarning, "Garlic: Incoming sessions come too often");
				}
				else if (g_GarlicParseDrops.Record ())
					LogPrint (eLogError, "Garlic: Failed to decrypt message");
			}
		}
	}

	bool GarlicDestination::HandleECIESx25519TagMessage (uint8_t * buf, size_t len)
	{
		if (!buf || len < 8) return false;
		uint64_t tag;
		memcpy (&tag, buf, 8);
		ReceiveRatchetTagSetPtr tagset;
		int index = 0;
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			auto it = m_ECIESx25519Tags.find (tag);
			if (it == m_ECIESx25519Tags.end ()) return false;
			// The callback can insert more tags into the same unordered_map
			// (GenerateMoreReceiveTags / NEXT_KEY). Erase before invoking it so
			// a rehash cannot invalidate this iterator or erase the wrong tag.
			tagset = it->second.tagset;
			index = it->second.index;
			m_ECIESx25519Tags.erase (it);
		}
		// Expiration may precede the periodic sweep. A known stale tag
		// is consumed here and cannot fall through to a new session.
		const auto * reply = tagset ? tagset->GetReplyScope () : nullptr;
		if (!tagset || tagset->IsExpired (i2p::util::GetSecondsSinceEpoch ()) || tagset->IsIndexExpired (index)
			|| tagset->IsSessionTerminated () || (reply && !reply->IsCurrent (*this)))
		{
			if (tagset) tagset->DeleteSymmKey (index);
			return true;
		}
		if (!tagset->HandleNextMessage (buf, len, index))
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogError, "Garlic: Can't handle ECIES-X25519-AEAD-Ratchet message");
		}
		return true;
	}

	void GarlicDestination::HandleAESBlock (uint8_t * buf, size_t len, std::shared_ptr<AESDecryption> decryption,
		std::shared_ptr<i2p::tunnel::InboundTunnel> from)
	{
		if (len < 2)
		{
			if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: AES block length ", len, " is too short");
			return;
		}
		uint16_t tagCount = bufbe16toh (buf);
		buf += 2;
		len -= 2;
		if (tagCount > MAX_ELGAMAL_AES_TAGS)
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (
					eLogError, "Garlic: Tag count ", tagCount, " exceeds the maximum ", (int)MAX_ELGAMAL_AES_TAGS);
			return;
		}
		const uint8_t * tagsStart = buf;
		uint32_t tagsCreationTime = 0;
		if (tagCount > 0)
		{
			const size_t tagBytes = static_cast<size_t> (tagCount) * 32;
			if (tagBytes > len)
			{
				if (g_GarlicParseDrops.Record ())
					LogPrint (eLogError, "Garlic: Tag count ", tagCount, " exceeds length ", len);
				return;
			}
			tagsCreationTime = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		}
		buf += tagCount * 32;
		len -= tagCount * 32;
		if (len < 37) // 4 (payload size) + 32 (payload hash) + 1 (flag)
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogError, "Garlic: AES block is too short for payload header, length ", len);
			return;
		}
		uint32_t payloadSize = bufbe32toh (buf);
		buf += 4;
		len -= 4;
		uint8_t * payloadHash = buf;
		buf += 32;
		len -= 32; // payload hash.
		const uint8_t * newSessionKey = nullptr;
		if (*buf == 0x01) // rekey flag; any other value means no session key
		{
			if (len < 33) // 32 (new session key) + 1 (flag)
			{
				if (g_GarlicParseDrops.Record ())
					LogPrint (eLogError, "Garlic: AES block is too short for session key, length ", len);
				return;
			}
			newSessionKey = buf + 1;
			buf += 32;
			len -= 32; // new session key
		}
		buf++;
		len--; // flag
		if (payloadSize > len)
		{
			if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Unexpected payload size ", payloadSize);
			return;
		}

		// payload
		uint8_t digest[32];
		if (!SHA256 (buf, payloadSize, digest) || CRYPTO_memcmp (payloadHash, digest, 32))
		{
			if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Wrong payload hash");
			return;
		}
		// Only install the announced session tags once the payload hash has
		// been verified. Previously unauthenticated tags were inserted before
		// the check and could be used to grow m_Tags with forged entries. A
		// rekey flag associates the new tags with the announced session key,
		// exactly as Java's tagsReceived(foundKey, tags) does.
		std::shared_ptr<AESDecryption> tagDecryption = decryption;
		if (newSessionKey) tagDecryption = std::make_shared<AESDecryption> (newSessionKey);
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			// A stop during authentication also revokes the reply's
			// authority to install tags or deliver its plaintext.
			if (!decryption->IsCurrent (*this)) return;
			// A full tag budget must not make the receiver drop an otherwise
			// authenticated message: skip the tag installation and keep
			// processing the payload. The peer will fall back to ElGamal or a
			// ratchet once its tags are not confirmed.
			if (m_Tags.size () + static_cast<size_t> (tagCount) > MAX_INCOMING_ELGAMAL_TAGS)
			{
				if (g_ElGamalTagBudgetDrops.Record ())
					LogPrint (eLogError, "Garlic: Incoming ElGamal/AES tag budget exceeded, tags skipped (",
						g_ElGamalTagBudgetDrops.GetCount (), " blocks)");
			}
			else
			{
				for (int i = 0; i < tagCount; i++)
					m_Tags.try_emplace (SessionTag (tagsStart + i * 32, tagsCreationTime), tagDecryption);
			}
		}
		HandleGarlicPayload (buf, payloadSize, from);
	}

	bool GarlicDestination::IsDuplicateClove (uint32_t msgID, uint64_t expiration)
	{
		const uint32_t key = GetI2NPDuplicateKey (msgID, expiration, I2NP_DUPLICATE_SALT_DESTINATION);
		if (!m_CloveReplayFilter.CheckAndInsert (key, i2p::util::GetSecondsSinceEpoch ())) return false;
		++GetI2NPDispatchCounters ().replayedClove;
		if (g_CloveReplayDrops.Record ())
			LogPrint (eLogWarning, "Garlic: Skipped replayed clove (",
				GetI2NPDispatchCounters ().replayedClove.load (), " replayed cloves)");
		return true;
	}

	void GarlicDestination::HandleGarlicPayload (
		uint8_t * buf, size_t len, std::shared_ptr<i2p::tunnel::InboundTunnel> from)
	{
		if (len < 1)
		{
			if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Payload is too short");
			return;
		}
		// ElGamal cloves inherit the enclosing tunnel origin; preserve an
		// already-established origin for synchronous callers as well.
		I2NPCloveOriginScope cloveOriginScope (from != nullptr || IsCurrentI2NPCloveFromTunnel ());
		const unsigned int numCloves = buf[0];
		LogPrint (eLogDebug, "Garlic: ", numCloves, " cloves");
		if (!IsValidCloveCount (numCloves))
		{
			++GetI2NPDispatchCounters ().badCloveCount;
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Clove count ", numCloves, " is outside 1..", I2NP_MAX_CLOVES);
			return;
		}
		buf++;
		len--;
		// Two-phase walk per clove: classify first (framing, freshness,
		// addressed destination), then deliver. A clove that is merely
		// skipped still has intact framing, so the shared advance at the
		// bottom of the loop moves past exactly one clove and the walk
		// continues; broken framing is the only reason to stop the whole
		// payload. `from` marks tunnel delivery, which decides whether a
		// TUNNEL clove is forwarded through this destination's outbound
		// tunnel or sent directly with a gateway wrapper.
		for (unsigned int i = 0; i < numCloves; i++)
		{
			if (len < 1) // no flag byte left for the announced clove
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Payload ended before clove ", i);
				break;
			}
			uint8_t * const buf1 = buf;
			// delivery instructions
			uint8_t flag = buf[0];
			buf++; // flag
			if (flag & 0x80) // encrypted?
			{
				// TODO: implement
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogWarning, "Garlic: Clove encrypted");
				if (static_cast<size_t> (buf - buf1) + 32 > len)
				{
					if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Encrypted clove is too short");
					break;
				}
				buf += 32;
			}
			ptrdiff_t offset = buf - buf1;
			const GarlicDeliveryType deliveryType = (GarlicDeliveryType)((flag >> 5) & 0x03);
			// Locate the embedded I2NP message. LOCAL carries no delivery hash;
			// DESTINATION, ROUTER and TUNNEL prefix one (TUNNEL also a 4-byte
			// tunnel ID). The 0x10 delay instruction follows the mode-specific
			// fields. Everything is relative to buf1 so the shared advance
			// below can skip exactly one clove.
			size_t messageOffset = buf - buf1;
			if (deliveryType != eGarlicDeliveryTypeLocal) messageOffset += 32;
			if (deliveryType == eGarlicDeliveryTypeTunnel) messageOffset += 4;
			if (flag & 0x10) messageOffset += 4;
			bool wellFramed = messageOffset <= len;
			uint8_t * message = nullptr;
			bool fresh = false;
			if (wellFramed)
			{
				message = buf1 + messageOffset;
				const size_t messageLength = GetI2NPMessageLength (message, len - messageOffset);
				// The trailer (CloveID, Date, Certificate) has a fixed length, so
				// the message plus trailer must fit in what is left.
				wellFramed = messageLength >= I2NP_HEADER_SIZE && messageLength + messageOffset + 15 <= len;
				if (wellFramed) wellFramed = ValidateFullI2NPMessage ({ message, messageLength });
				if (wellFramed) fresh = IsFreshCloveDate (bufbe64toh (message + messageLength + 4));
			}
			// Only a DESTINATION clove names a destination; the other types are
			// local or explicitly addressed and need no local-hash check.
			const bool destinationMatches = deliveryType != eGarlicDeliveryTypeDestination
				|| (static_cast<size_t> (buf - buf1) + 32 <= len && IsCloveForDestination (buf, GetIdentHash ()));
			const GarlicCloveDisposition disposition = ClassifyGarlicClove (wellFramed, fresh, destinationMatches);
			if (disposition == GarlicCloveDisposition::RejectMessage)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Invalid clove framing, walk stopped");
				break;
			}
			if (disposition == GarlicCloveDisposition::SkipStale)
			{
				++GetI2NPDispatchCounters ().staleClove;
				if (g_CloveStaleDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped stale clove (",
						GetI2NPDispatchCounters ().staleClove.load (), " stale cloves)");
			}
			else if (disposition == GarlicCloveDisposition::SkipWrongDestination)
			{
				++GetI2NPDispatchCounters ().wrongDestination;
				if (g_CloveDestinationDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped clove for another destination (",
						GetI2NPDispatchCounters ().wrongDestination.load (), " such cloves)");
			}
			else if (message[I2NP_HEADER_TYPEID_OFFSET] == eI2NPGarlic)
			{
				// Nested garlic is rejected across every clove delivery
				// mode before allocation or forwarding.
				++GetI2NPDispatchCounters ().disallowedCloveType;
				if (g_CloveTypeDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Rejected nested garlic clove");
			}
			else
				switch (deliveryType)
				{
				case eGarlicDeliveryTypeLocal:
					LogPrint (eLogDebug, "Garlic: Type local");
					if (IsDuplicateClove (bufbe32toh (message + I2NP_HEADER_MSGID_OFFSET),
							bufbe64toh (message + I2NP_HEADER_EXPIRATION_OFFSET)))
						break;
					HandleI2NPMessage (message, len - messageOffset);
					break;
				case eGarlicDeliveryTypeDestination:
					LogPrint (eLogDebug, "Garlic: Type destination");
					if (IsDuplicateClove (bufbe32toh (message + I2NP_HEADER_MSGID_OFFSET),
							bufbe64toh (message + I2NP_HEADER_EXPIRATION_OFFSET)))
						break;
					HandleI2NPMessage (message, len - messageOffset);
					break;
				case eGarlicDeliveryTypeTunnel:
				{
					LogPrint (eLogDebug, "Garlic: Type tunnel");
					const uint8_t typeID = message[I2NP_HEADER_TYPEID_OFFSET];
					if (!IsAllowedTargetedCloveMessageType (typeID))
					{
						RejectTargetedCloveType ("tunnel-mode", typeID);
						break;
					}
					// gwHash and gwTunnel sequence is reverted.
					uint8_t * gwHash = buf;
					const uint32_t gwTunnel = bufbe32toh (buf + 32);
					const size_t messageLength = GetI2NPMessageLength (message, len - messageOffset);
					if (IsDuplicateClove (bufbe32toh (message + I2NP_HEADER_MSGID_OFFSET),
							bufbe64toh (message + I2NP_HEADER_EXPIRATION_OFFSET)))
						break;
					auto msg = CreateI2NPMessage (message, messageLength, from);
					if (!msg)
					{
						if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
						break;
					}
					const uint64_t forwardExpiration = GetCloveForwardExpiration (
						msg->GetExpiration (), static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ()));
					if (forwardExpiration != msg->GetExpiration ()) msg->SetExpiration (forwardExpiration);
					if (from) // received through an inbound tunnel
					{
						std::shared_ptr<i2p::tunnel::OutboundTunnel> tunnel;
						if (auto pool = from->GetTunnelPool ())
							tunnel = pool->GetNextOutboundTunnel ();
						else
							LogPrint (eLogError, "Garlic: Tunnel pool is not set for inbound tunnel");
						if (tunnel) // we have sent it through an outbound tunnel
						{
							if (!ObserveI2NPCloveForward (
									{ gwHash, gwTunnel, I2NPCloveForwardPath::Tunnel, msg.get () }))
								tunnel->SendTunnelDataMsgTo (gwHash, gwTunnel, msg);
						}
						else
							LogPrint (eLogWarning, "Garlic: No outbound tunnels available for garlic clove");
					}
					else // received directly
					{
						if (!ObserveI2NPCloveForward (
								{ gwHash, gwTunnel, I2NPCloveForwardPath::Direct, msg.get () }))
						{
							auto gateway = i2p::CreateTunnelGatewayMsg (gwTunnel, msg);
							if (gateway) gateway->SetExpiration (forwardExpiration);
							i2p::transport::transports.SendMessage (gwHash, gateway);
						}
					}
					break;
				}
				case eGarlicDeliveryTypeRouter:
				{
					LogPrint (eLogDebug, "Garlic: Type router");
					const uint8_t typeID = message[I2NP_HEADER_TYPEID_OFFSET];
					if (!IsAllowedTargetedCloveMessageType (typeID))
					{
						RejectTargetedCloveType ("router-mode", typeID);
						break;
					}
					uint8_t * ident = buf; // router hash
					if (IsDuplicateClove (bufbe32toh (message + I2NP_HEADER_MSGID_OFFSET),
							bufbe64toh (message + I2NP_HEADER_EXPIRATION_OFFSET)))
						break;
					const size_t messageLength = GetI2NPMessageLength (message, len - messageOffset);
					auto msg = CreateI2NPMessage (message, messageLength);
					if (!msg)
					{
						if (g_GarlicParseDrops.Record ())
							LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
						break;
					}
					const auto localRouter = i2p::context.GetIdentity ();
					if (localRouter
						&& !memcmp (ident, localRouter->GetIdentHash ().data (), i2p::data::IdentHash::len))
					{
						// A ROUTER clove addressed to the local router is a
						// local clove delivery, not a forward. Preserve the
						// original expiration and clove origin metadata.
						msg->fromClove = true;
						msg->fromTunnel = from != nullptr || IsCurrentI2NPCloveFromTunnel ();
						i2p::HandleI2NPMessage (msg);
						break;
					}
					if (from) // received through an inbound tunnel
					{
						const uint64_t forwardExpiration = GetCloveForwardExpiration (
							msg->GetExpiration (), static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ()));
						if (forwardExpiration != msg->GetExpiration ()) msg->SetExpiration (forwardExpiration);
						if (auto pool = from->GetTunnelPool ())
						{
							auto tunnel = pool->GetNextOutboundTunnel ();
							if (tunnel)
							{
								if (!ObserveI2NPCloveForward (
										{ ident, 0, I2NPCloveForwardPath::Tunnel, msg.get () }))
									tunnel->SendTunnelDataMsgTo (ident, 0, msg);
							}
							else
								LogPrint (eLogWarning, "Garlic: No outbound tunnels available for router clove");
						}
						else
							LogPrint (eLogError, "Garlic: Tunnel pool is not set for inbound tunnel");
					}
					else
					{
						if (!ObserveI2NPCloveForward ({ ident, 0, I2NPCloveForwardPath::Direct, msg.get () }))
							i2p::transport::transports.SendMessage (ident, msg);
					}
					break;
				}
				default: break;
				}
			// Advance past exactly this clove: skip the embedded message and
			// the fixed trailer. A skipped clove has intact framing by
			// definition, so the walk continues with the next one.
			buf = buf1 + messageOffset;
			offset = messageOffset;
			const size_t messageLength = GetI2NPMessageLength (buf, len - offset);
			buf += messageLength + 15; // I2NP + CloveID + Date + Certificate
			len -= (buf - buf1);
		}
	}

	std::shared_ptr<I2NPMessage> GarlicDestination::WrapMessageForRouter (
		std::shared_ptr<const i2p::data::RouterInfo> router, std::shared_ptr<I2NPMessage> msg)
	{
		if (router->GetEncryptionType () == i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			return WrapECIESX25519MessageForRouter (msg, router->GetIdentity ()->GetEncryptionPublicKey ());
		else
		{
			auto session = GetRoutingSession (router, false);
			if (!session)
			{
				LogPrint (eLogError, "Garlic: No routing session for router encryption type ",
					(int)router->GetEncryptionType ());
				return nullptr;
			}
			return session->WrapSingleMessage (msg);
		}
	}

	std::shared_ptr<GarlicRoutingSession> GarlicDestination::GetRoutingSession (
		std::shared_ptr<const i2p::data::RoutingDestination> destination, bool attachLeaseSet,
		bool requestNewIfNotFound)
	{
		const auto identity = destination ? destination->GetIdentity () : nullptr;
		if (!identity) return nullptr;
		const auto * incoming = dynamic_cast<const i2p::data::LeaseSet *> (destination.get ());
		if (incoming && incoming->IsExpired ()) return nullptr;
		const auto & ident = identity->GetIdentHash ();
		const auto cryptoType = destination->GetEncryptionType ();
		if (cryptoType >= i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
		{
			if (SupportsEncryptionType (cryptoType))
			{
				ECIESX25519AEADRatchetSessionPtr session;
				uint8_t staticKey[32] { };
				if (!destination->Encrypt (nullptr, staticKey)) // we are supposed to get static key
				{
					LogPrint (eLogError, "Garlic: Destination has no ratchet static key for type ", (int)cryptoType);
					return nullptr;
				}
				const RatchetSessionKey sessionKey (cryptoType, staticKey);
				if (sessionKey.IsZero ())
				{
					LogPrint (
						eLogError, "Garlic: Destination has an empty ratchet static key for type ", (int)cryptoType);
					return nullptr;
				}
				{
					std::unique_lock<std::mutex> l (m_SessionsMutex);
					auto it = m_ECIESx25519Sessions.find (sessionKey);
					if (it != m_ECIESx25519Sessions.end ())
					{
						session = it->second;
						if (session->IsExhausted ())
						{
							// Java RatchetSKM.consumeNext() starts a new session
							// when the outbound tagset is empty. Keep the old
							// object for receiving and let the caller create a
							// fresh New Session for sending.
							LogPrint (eLogDebug, "Garlic: Sending session exhausted, starting a new one");
							requestNewIfNotFound = true;
							session = nullptr;
						}
						else if (session->IsInactive (i2p::util::GetSecondsSinceEpoch ()))
						{
							LogPrint (eLogDebug, "Garlic: Session restarted");
							requestNewIfNotFound = true; // it's not a new session
							session = nullptr;
						}
					}
				}
				if (session && !session->MatchesRemoteStaticKey (sessionKey))
				{
					LogPrint (
						eLogError, "Garlic: Session static key does not match its encryption type ", (int)cryptoType);
					session = nullptr;
					requestNewIfNotFound = true;
				}
				if (!session && requestNewIfNotFound)
				{
					session = std::make_shared<ECIESX25519AEADRatchetSession> (this, true);
					session->SetRemoteStaticKey (cryptoType, staticKey);
				}
				// The same static key can appear in more than one signed
				// record. Never reuse another destination's reply route.
				if (session && destination->IsDestination () && !session->MatchOrSetDestination (ident))
					return nullptr;
				return session;
			}
			else
				LogPrint (eLogError, "Garlic: Non-supported encryption type ", (int)cryptoType);
		}
		else
		{
			ElGamalAESSessionPtr fresh;
			for (;;)
			{
				if (incoming && incoming->IsExpired ()) return nullptr;
				if (fresh && fresh->GetOwner () != this) return nullptr;
				ElGamalAESSessionPtr current;
				{
					std::lock_guard lock (m_SessionsMutex);
					auto it = m_Sessions.find (ident);
					if (it != m_Sessions.end ())
						current = it->second;
					else if (fresh)
					{
						m_Sessions.emplace (ident, fresh);
						return fresh;
					}
				}
				if (current)
				{
					// Renewal, comparison and replacement serialize with
					// wrapping. Never acquire session state under the map lock.
					std::shared_ptr<const i2p::data::RoutingDestination> previous;
					std::lock_guard state (current->m_StateMutex);
					if (current->GetOwner () != this) return nullptr;
					previous = current->m_Destination;
					if (previous == destination) return current;
					const auto * stored = dynamic_cast<const i2p::data::LeaseSet *> (previous.get ());
					if (!incoming || !stored) return !incoming && !stored ? current : nullptr;
					const bool newer = stored->IsExpired () || incoming->IsFresherThan (*stored);
					if (!newer && stored->IsFresherThan (*incoming)) return nullptr;
					if (incoming->HasSameElGamalKey (*stored))
					{
						if (newer) current->m_Destination = destination;
						return current;
					}
					if (!newer) return nullptr;
					if (fresh)
					{
						{
							std::lock_guard lock (m_SessionsMutex);
							auto it = m_Sessions.find (ident);
							if (it == m_Sessions.end () || it->second != current) continue;
							it->second = fresh;
						}
						current->SetOwner (nullptr);
						return fresh;
					}
				}
				// Generate the key outside both locks, then compare again
				// in case another caller installed a newer signed record.
				fresh = std::make_shared<ElGamalAESSession> (
					this, destination, attachLeaseSet ? GetNumTags () : 4, attachLeaseSet);
				if (!fresh->m_SessionKeyValid) return nullptr;
			}
		}
		return nullptr;
	}

	void GarlicDestination::CleanupExpiredTags ()
	{
		// incoming
		const auto ts = i2p::util::GetSecondsSinceEpoch ();
		int numExpiredTags = 0;
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			for (auto it = m_Tags.begin (); it != m_Tags.end ();)
			{
				if (!IncomingTagCurrent (it->first.creationTime, ts) || !it->second || !it->second->IsCurrent (*this))
				{
					numExpiredTags++;
					it = m_Tags.erase (it);
				}
				else
					++it;
			}
		}
		if (numExpiredTags > 0)
			LogPrint (eLogDebug, "Garlic: ", numExpiredTags, " tags expired");

		// outgoing
		{
			// A session method takes the session's own state lock, and a session
			// that registers itself with this destination takes that lock before
			// m_SessionsMutex. Calling one while holding the map lock would be
			// the opposite order and could deadlock, so the map is only
			// snapshotted here and every callback runs outside the lock.
			std::vector<std::pair<i2p::data::IdentHash, ElGamalAESSessionPtr>> sessions;
			{
				std::unique_lock<std::mutex> l (m_SessionsMutex);
				sessions.reserve (m_Sessions.size ());
				for (const auto & it : m_Sessions) sessions.emplace_back (it.first, it.second);
			}
			for (auto & it : sessions)
			{
				if (!it.second) continue;
				it.second->GetSharedRoutingPath (); // delete shared path if necessary
				if (it.second->CleanupExpiredTags ()) continue;
				bool erased = false;
				{
					std::unique_lock<std::mutex> l (m_SessionsMutex);
					auto found = m_Sessions.find (it.first);
					// Never erase a session that replaced this one meanwhile.
					if (found != m_Sessions.end () && found->second == it.second)
					{
						m_Sessions.erase (found);
						erased = true;
					}
				}
				if (erased)
				{
					LogPrint (eLogInfo, "Garlic: Routing session deleted");
					it.second->SetOwner (nullptr);
				}
			}
		}
		// delivery status sessions
		{
			std::unique_lock<std::mutex> l (m_DeliveryStatusSessionsMutex);
			for (auto it = m_DeliveryStatusSessions.begin (); it != m_DeliveryStatusSessions.end ();)
			{
				auto owner = it->second->GetOwner ();
				if (!owner || owner.get () != this)
					it = m_DeliveryStatusSessions.erase (it);
				else
					++it;
			}
		}
		// ECIESx25519 sessions
		{
			// Same rule as the ElGamal map: evaluate and terminate outside the
			// map lock, then erase only the entry that is still the same object.
			std::vector<std::pair<RatchetSessionKey, ECIESX25519AEADRatchetSessionPtr>> sessions;
			{
				std::unique_lock<std::mutex> l (m_SessionsMutex);
				sessions.reserve (m_ECIESx25519Sessions.size ());
				for (const auto & it : m_ECIESx25519Sessions) sessions.emplace_back (it.first, it.second);
			}
			for (auto & it : sessions)
			{
				if (!it.second || !it.second->CheckExpired (ts)) continue;
				it.second->Terminate ();
				std::unique_lock<std::mutex> l (m_SessionsMutex);
				auto found = m_ECIESx25519Sessions.find (it.first);
				if (found != m_ECIESx25519Sessions.end () && found->second == it.second)
					m_ECIESx25519Sessions.erase (found);
			}
		}

		numExpiredTags = 0;
		std::vector<ReceiveRatchetTagSetPtr> removedTagsets;
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			// Lock order: m_TagsMutex -> tagset atomic cleanup metadata and
			// the tagset's leaf symmetric-key mutex. This block never takes a
			// session state lock; session callbacks run only after unlock
			// when removedTagsets is released below.
			for (auto it = m_ECIESx25519Tags.begin (); it != m_ECIESx25519Tags.end ();)
			{
				const auto * reply = it->second.tagset ? it->second.tagset->GetReplyScope () : nullptr;
				if (!it->second.tagset || it->second.tagset->IsExpired (ts)
					|| it->second.tagset->IsIndexExpired (it->second.index) || (reply && !reply->IsCurrent (*this)))
				{
					if (it->second.tagset) it->second.tagset->DeleteSymmKey (it->second.index);
					// Hold the tagset until after the unlock: its destructor
					// calls back into the session.
					if (it->second.tagset) removedTagsets.push_back (it->second.tagset);
					it = m_ECIESx25519Tags.erase (it);
					numExpiredTags++;
				}
				else
				{
					if (it->second.tagset->IsSessionTerminated ())
					{
						removedTagsets.push_back (it->second.tagset);
						it = m_ECIESx25519Tags.erase (it);
						numExpiredTags++;
					}
					else
						++it;
				}
			}
			// A long-lived destination can accumulate an oversized bucket
			// array after many short sessions or tag expirations. Shrink it
			// under the same lock after removals so iteration above is safe.
			// Bucket shrinking is optional maintenance; allocation failure
			// must not escape cleanup and skip the caller's timer rearm.
			if (numExpiredTags > 0
				&& m_ECIESx25519Tags.bucket_count () > 4 * m_ECIESx25519Tags.size () + ECIESX25519_TAGSET_MAX_NUM_TAGS)
			{
				try
				{
					m_ECIESx25519Tags.rehash (0);
				}
				catch (const std::bad_alloc &)
				{
					// The map remains valid at its previous bucket count.
				}
			}
		}
		removedTagsets.clear ();
		if (numExpiredTags > 0)
			LogPrint (eLogDebug, "Garlic: ", numExpiredTags, " ECIESx25519 tags expired");
	}

	void GarlicDestination::RemoveDeliveryStatusSession (uint32_t msgID, const GarlicRoutingSession * expected)
	{
		GarlicRoutingSessionPtr retired;
		std::unique_lock<std::mutex> l (m_DeliveryStatusSessionsMutex);
		auto it = m_DeliveryStatusSessions.find (msgID);
		if (it == m_DeliveryStatusSessions.end () || (expected && it->second.get () != expected)) return;
		retired = std::move (it->second);
		m_DeliveryStatusSessions.erase (it);
	}

	bool GarlicDestination::TryRegisterDeliveryStatus (GarlicRoutingSessionPtr session, uint32_t msgID)
	{
		if (!session || !msgID) return false;
		std::unique_lock<std::mutex> l (m_DeliveryStatusSessionsMutex);
		if (m_DeliveryStatusSessions.contains (msgID)) return false;
		if (m_DeliveryStatusSessions.size () >= MAX_DELIVERY_STATUS_SESSIONS) return false;
		try
		{
			m_DeliveryStatusSessions.emplace (msgID, std::move (session));
		}
		catch (...)
		{
			return false;
		}
		return true;
	}

	bool GarlicDestination::HasDeliveryStatusToken (uint32_t msgID)
	{
		if (!msgID) return false;
		std::unique_lock<std::mutex> l (m_DeliveryStatusSessionsMutex);
		return m_DeliveryStatusSessions.contains (msgID);
	}

	void GarlicDestination::DeliveryStatusSent (GarlicRoutingSessionPtr session, uint32_t msgID)
	{
		(void)TryRegisterDeliveryStatus (std::move (session), msgID);
	}

	void GarlicDestination::HandleDeliveryStatusMessage (uint32_t msgID)
	{
		GarlicRoutingSessionPtr session;
		{
			std::unique_lock<std::mutex> l (m_DeliveryStatusSessionsMutex);
			auto it = m_DeliveryStatusSessions.find (msgID);
			if (it != m_DeliveryStatusSessions.end ())
			{
				session = it->second;
				m_DeliveryStatusSessions.erase (it);
			}
		}
		if (session)
		{
			session->MessageConfirmed (msgID);
			LogPrint (eLogDebug, "Garlic: Message acknowledged");
		}
		if (msgID) HandleDeliveryStatusAcknowledgement (msgID);
	}

	void GarlicDestination::SetLeaseSetUpdated (bool /* post */)
	{
		// Snapshot both maps and notify outside m_SessionsMutex: the setter
		// takes the session state lock, which a self-registering session
		// takes before this map lock.
		std::vector<GarlicRoutingSessionPtr> sessions;
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			sessions.reserve (m_Sessions.size () + m_ECIESx25519Sessions.size ());
			for (const auto & it : m_Sessions) sessions.push_back (it.second);
			for (const auto & it : m_ECIESx25519Sessions) sessions.push_back (it.second);
		}
		for (auto & session : sessions)
			if (session) session->SetLeaseSetUpdated ();
	}

	void GarlicDestination::ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg)
	{
		HandleGarlicMessage (msg);
	}

	void GarlicDestination::ProcessDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg)
	{
		// Java DeliveryStatusMessage is exactly msgID (4) + timestamp (8); a
		// longer or shorter payload means the sender and this handler
		// disagree about the message layout, so it is not used to confirm
		// anything.
		if (!msg || msg->GetLength () < I2NP_HEADER_SIZE || !IsValidDeliveryStatusPayload (msg->GetPayloadLength ()))
		{
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogWarning, "Garlic: DeliveryStatus message is not ", DELIVERY_STATUS_SIZE, " bytes");
			return;
		}
		uint32_t msgID = bufbe32toh (msg->GetPayload () + DELIVERY_STATUS_MSGID_OFFSET);
		HandleDeliveryStatusMessage (msgID);
	}

	void GarlicDestination::CollectPersistentTags (std::vector<uint8_t> & contents) const
	{
		std::lock_guard<std::mutex> l (m_TagsMutex);
		if (m_Tags.empty () || m_Tags.size () > MAX_INCOMING_ELGAMAL_TAGS) return;
		contents.reserve (m_Tags.size () * TAG_RECORD_SIZE);
		const uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		// Preserve the host-order timestamp and the original 68-byte record.
		auto append = [&contents] (const uint8_t * data, size_t len)
		{ contents.insert (contents.end (), data, data + len); };
		for (const auto & it : m_Tags)
		{
			if (!IncomingTagCurrent (it.first.creationTime, ts)) continue;
			// A temporary reply cannot authorize a future service run.
			if (!it.second || it.second->IsReply ()) continue;
			append (reinterpret_cast<const uint8_t *> (&it.first.creationTime), sizeof (it.first.creationTime));
			append (it.first.data (), i2p::data::Tag<32>::len);
			append (it.second->GetKey ().data (), i2p::crypto::AESKey::len);
		}
	}

	void GarlicDestination::SaveTags ()
	{
		std::string ident = GetIdentHash ().ToBase32 ();
		// A session tag authorizes exactly one message, so the tag file is
		// secret material. Build the records under the lock and replace the
		// file with one private atomic write outside it: opening the final
		// path, chmod-ing the name and reopening it for truncation would let
		// a replacement in between redirect the secrets. This also keeps
		// file I/O out of a lock that the tag receive path needs.
		std::vector<uint8_t> contents;
		i2p::modern::ScopeExit cleanse (
			[&contents]
			{
				if (!contents.empty ()) OPENSSL_cleanse (contents.data (), contents.size ());
			});
		CollectPersistentTags (contents);
		if (contents.empty ()) return;
		if (!i2p::data::WriteArtifact (i2p::data::StorageArtifact::GarlicTags, ident, contents))
			LogPrint (eLogWarning, "Garlic: Unable to save incoming tags");
	}

	void GarlicDestination::LoadTags ()
	{
		// Exclusive data directory ownership is required during
		// startup. Do not publish a single-use tag before its file
		// has been retired by the selected backend.
		const auto ident = GetIdentHash ().ToBase32 ();
		const auto path = i2p::fs::DataDirPath ("tags", ident + ".tags");
		constexpr auto kind = i2p::data::StorageArtifact::GarlicTags;
		std::error_code error;
		if (!std::filesystem::is_regular_file (std::filesystem::symlink_status (path, error))) return;
		std::ifstream input (path, std::ios::binary | std::ios::ate);
		if (!input) return;
		const std::streamoff length = input.tellg ();
		if (length <= 0 || length > static_cast<std::streamoff> (MAX_INCOMING_ELGAMAL_TAGS * TAG_RECORD_SIZE)
			|| !ValidArtifactSize (kind, ident, static_cast<size_t> (length)))
			return;
		std::vector<uint8_t> contents (static_cast<size_t> (length));
		i2p::modern::ScopeExit cleanse ([&contents] { OPENSSL_cleanse (contents.data (), contents.size ()); });
		input.seekg (0);
		if (!input.read (reinterpret_cast<char *> (contents.data ()), static_cast<std::streamsize> (length))) return;
		input.close ();
		if (!input || !i2p::data::RemoveArtifact (kind, ident)) return;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		for (size_t offset = 0; offset < contents.size (); offset += TAG_RECORD_SIZE)
		{
			const auto * record = contents.data () + offset;
			uint32_t created;
			std::memcpy (&created, record, sizeof (created));
			if (!IncomingTagCurrent (created, now)) continue;
			auto decryption = std::make_shared<AESDecryption> (record + 36);
			std::lock_guard lock (m_TagsMutex);
			if (m_Tags.size () >= MAX_INCOMING_ELGAMAL_TAGS) break;
			m_Tags.try_emplace (SessionTag (record + 4, created), std::move (decryption));
		}
	}

	void CleanUpTagsFiles ()
	{
		std::vector<std::string> files;
		i2p::fs::ReadDir (i2p::fs::DataDirPath ("tags"), files);
		uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		for (const auto & file : files)
		{
			const auto path = std::filesystem::path (file);
			if (path.extension () != ".tags") continue;
			const auto name = path.stem ().string ();
			constexpr auto kind = i2p::data::StorageArtifact::GarlicTags;
			if (IsValidArtifactName (kind, name)
				&& ts >= i2p::fs::GetLastUpdateTime (file) + INCOMING_TAGS_EXPIRATION_TIMEOUT)
				i2p::data::RemoveArtifact (kind, name);
		}
	}

	void GarlicDestination::HandleECIESx25519GarlicClove (
		const uint8_t * buf, size_t len, ECIESX25519AEADRatchetSession * from)
	{
		if (!len)
		{
			if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Clove is empty");
			return;
		}
		const uint8_t * buf1 = buf;
		uint8_t flag = buf[0];
		buf++; // flag
		GarlicDeliveryType deliveryType = (GarlicDeliveryType)((flag >> 5) & 0x03);
		switch (deliveryType)
		{
		case eGarlicDeliveryTypeDestination:
			LogPrint (eLogDebug, "Garlic: Type destination");
			if (len < 33) // flag + 32-byte destination hash
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			// The delivery instruction names the destination this clove is
			// for. A clove addressed to another destination must not be
			// delivered locally.
			if (!IsCloveForDestination (buf, GetIdentHash ()))
			{
				++GetI2NPDispatchCounters ().wrongDestination;
				if (g_CloveDestinationDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped ECIES clove for another destination (",
						GetI2NPDispatchCounters ().wrongDestination.load (), " such cloves)");
				break;
			}
			buf += 32; // destination
			[[fallthrough]];
			// no break here
		case eGarlicDeliveryTypeLocal:
		{
			LogPrint (eLogDebug, "Garlic: Type local");
			if (flag & 0x10)
			{
				if ((size_t)(buf - buf1) + 4 > len)
				{
					if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Delay instruction is truncated");
					break;
				}
				buf += 4; // delivery delay, unused
			}
			if ((size_t)(buf - buf1) + 9 > len) // typeid(1) + msgID(4) + expiration(4)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			I2NPMessageType typeID = (I2NPMessageType)(buf[0]);
			if (typeID == eI2NPGarlic)
			{
				++GetI2NPDispatchCounters ().disallowedCloveType;
				if (g_CloveTypeDrops.Record ()) LogPrint (eLogWarning, "Garlic: Rejected nested ECIES garlic clove");
				break;
			}
			buf++; // typeid
			uint32_t msgID = bufbe32toh (buf);
			buf += 4; // msgID
			const uint64_t expiration = GetCompactI2NPExpiration (bufbe32toh (buf));
			buf += 4; // expiration
			if (!IsFreshCloveDate (expiration))
			{
				// This clove cannot be delivered, but the remaining blocks of
				// the same payload can: the block framing is known, so only
				// this clove is skipped.
				++GetI2NPDispatchCounters ().staleClove;
				if (g_CloveStaleDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped stale ECIES clove (",
						GetI2NPDispatchCounters ().staleClove.load (), " stale cloves)");
				break;
			}
			if (IsDuplicateClove (msgID, expiration)) break;
			const size_t offset = static_cast<size_t> (buf - buf1);
			if (offset <= len)
			{
				// The compact header carried only seconds; preserve Java's
				// reconstructed message expiration through the handler.
				I2NPCloveExpirationScope cloveExpirationScope (expiration);
				HandleCloveI2NPMessage (typeID, buf, len - offset, msgID, from);
			}
			else if (g_GarlicParseDrops.Record ())
				LogPrint (eLogError, "Garlic: Clove is too long");
			break;
		}
		case eGarlicDeliveryTypeTunnel:
		{
			LogPrint (eLogDebug, "Garlic: Type tunnel");
			// gwHash and gwTunnel sequence is reverted
			const uint8_t * gwHash = buf;
			if (len < 33)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			buf += 32;
			if ((size_t)(buf - buf1) + (flag & 0x10 ? 4 : 0) + 13 > len)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			uint32_t gwTunnel = bufbe32toh (buf);
			buf += 4;
			if (flag & 0x10) buf += 4; // delivery delay, unused
			I2NPMessageType typeID = (I2NPMessageType)(buf[0]);
			if (typeID == eI2NPGarlic)
			{
				++GetI2NPDispatchCounters ().disallowedCloveType;
				if (g_CloveTypeDrops.Record ()) LogPrint (eLogWarning, "Garlic: Rejected nested ECIES garlic clove");
				break;
			}
			buf++; // typeid
			uint32_t msgID = bufbe32toh (buf);
			buf += 4; // msgID
			const uint64_t expiration = GetCompactI2NPExpiration (bufbe32toh (buf));
			buf += 4; // expiration
			if (!IsFreshCloveDate (expiration))
			{
				++GetI2NPDispatchCounters ().staleClove;
				if (g_CloveStaleDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped stale ECIES tunnel clove (",
						GetI2NPDispatchCounters ().staleClove.load (), " stale cloves)");
				break;
			}
			if (IsDuplicateClove (msgID, expiration)) break;
			if (!IsAllowedTargetedCloveMessageType (static_cast<uint8_t> (typeID)))
			{
				RejectTargetedCloveType ("tunnel-mode ECIES", static_cast<uint8_t> (typeID));
				break;
			}
			const size_t offset = static_cast<size_t> (buf - buf1);
			if (offset > len)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Clove is too long");
				break;
			}
			if (auto pool = GetTunnelPool ())
			{
				auto tunnel = pool->GetNextOutboundTunnel ();
				if (tunnel)
				{
					const uint64_t forwardExpiration = GetCloveForwardExpiration (
						expiration, static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ()));
					auto msg = CreateI2NPMessage (typeID, buf, len - offset, msgID, forwardExpiration);
					if (!msg)
					{
						if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
						break;
					}
					if (!ObserveI2NPCloveForward ({ gwHash, gwTunnel, I2NPCloveForwardPath::Tunnel, msg.get () }))
						tunnel->SendTunnelDataMsgTo (gwHash, gwTunnel, msg);
				}
				else
					LogPrint (eLogWarning, "Garlic: No outbound tunnels available for garlic clove");
			}
			else
				LogPrint (eLogError, "Garlic: Tunnel pool is not set for inbound tunnel");
			break;
		}
		case eGarlicDeliveryTypeRouter:
		{
			LogPrint (eLogDebug, "Garlic: Type router");
			if (len < 33) // flag + 32-byte router hash
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			const uint8_t * routerHash = buf;
			buf += 32; // router hash
			if (flag & 0x10)
			{
				if (static_cast<size_t> (buf - buf1) + 4 > len)
				{
					if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Delay instruction is truncated");
					break;
				}
				buf += 4; // delivery delay, unused
			}
			if (static_cast<size_t> (buf - buf1) + 9 > len) // typeid(1) + msgID(4) + expiration(4)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Message is too short");
				break;
			}
			I2NPMessageType typeID = (I2NPMessageType)(buf[0]);
			if (typeID == eI2NPGarlic)
			{
				++GetI2NPDispatchCounters ().disallowedCloveType;
				if (g_CloveTypeDrops.Record ()) LogPrint (eLogWarning, "Garlic: Rejected nested ECIES garlic clove");
				break;
			}
			buf++; // typeid
			uint32_t msgID = bufbe32toh (buf);
			buf += 4; // msgID
			const uint64_t expiration = GetCompactI2NPExpiration (bufbe32toh (buf));
			buf += 4; // expiration
			if (!IsFreshCloveDate (expiration))
			{
				++GetI2NPDispatchCounters ().staleClove;
				if (g_CloveStaleDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Skipped stale ECIES router clove (",
						GetI2NPDispatchCounters ().staleClove.load (), " stale cloves)");
				break;
			}
			if (IsDuplicateClove (msgID, expiration)) break;
			const size_t offset = static_cast<size_t> (buf - buf1);
			if (offset > len)
			{
				if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Clove is too long");
				break;
			}
			const bool fromTunnel = IsCurrentI2NPCloveFromTunnel ();
			// Java InboundMessageDistributor applies its targeted-clove type
			// filter before local or remote dispatch for both origins.
			if (!IsAllowedTargetedCloveMessageType (static_cast<uint8_t> (typeID)))
			{
				RejectTargetedCloveType ("router-mode ECIES", static_cast<uint8_t> (typeID));
				break;
			}
			const auto localRouter = i2p::context.GetIdentity ();
			const bool localTarget = localRouter
				&& !memcmp (routerHash, localRouter->GetIdentHash ().data (), i2p::data::IdentHash::len);
			if (localTarget)
			{
				const auto owner = GetIdentity ();
				if (owner && owner->GetIdentHash () == localRouter->GetIdentHash ())
				{
					// The router owner's clove handler preserves origin
					// metadata, the clove allow-list and type-specific
					// dispatch. The expiration scope carries the compact
					// header date into its I2NP reconstruction.
					I2NPCloveExpirationScope cloveExpirationScope (expiration);
					HandleCloveI2NPMessage (typeID, buf, len - offset, msgID, from);
				}
				else
				{
					// A destination-owned garlic addressed to the local
					// router must not be delivered to the client. Inject it
					// into the shared dispatcher with the clove origin so
					// the same type and tunnel-origin checks apply.
					auto msg = CreateI2NPMessage (typeID, buf, len - offset, msgID, expiration);
					if (!msg)
					{
						if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
						break;
					}
					msg->fromClove = true;
					msg->fromTunnel = fromTunnel;
					i2p::HandleI2NPMessage (msg);
				}
				break;
			}
			if (fromTunnel)
			{
				auto pool = GetTunnelPool ();
				if (!pool)
				{
					LogPrint (eLogError, "Garlic: Tunnel pool is not set for inbound tunnel");
					break;
				}
				auto tunnel = pool->GetNextOutboundTunnel ();
				if (!tunnel)
				{
					LogPrint (eLogWarning, "Garlic: No outbound tunnels available for router clove");
					break;
				}
				const uint64_t forwardExpiration = GetCloveForwardExpiration (
					expiration, static_cast<uint64_t> (i2p::util::GetMillisecondsSinceEpoch ()));
				auto msg = CreateI2NPMessage (typeID, buf, len - offset, msgID, forwardExpiration);
				if (!msg)
				{
					if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
					break;
				}
				if (!ObserveI2NPCloveForward ({ routerHash, 0, I2NPCloveForwardPath::Tunnel, msg.get () }))
					tunnel->SendTunnelDataMsgTo (routerHash, 0, msg);
			}
			else
			{
				auto msg = CreateI2NPMessage (typeID, buf, len - offset, msgID, expiration);
				if (!msg)
				{
					if (g_GarlicParseDrops.Record ()) LogPrint (eLogError, "Garlic: Can't allocate I2NP message");
					break;
				}
				if (!ObserveI2NPCloveForward ({ routerHash, 0, I2NPCloveForwardPath::Direct, msg.get () }))
					i2p::transport::transports.SendMessage (routerHash, msg);
			}
			break;
		}
		default:
			if (g_GarlicParseDrops.Record ())
				LogPrint (eLogWarning, "Garlic: Unexpected delivery type ", (int)deliveryType);
		}
	}

	bool GarlicDestination::IsDuplicateNewSessionKey (const uint8_t * key) const
	{
		if (!key) return true;
		const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_NewSessionKeysMutex);
		while (!m_NewSessionKeys.empty () && now > m_NewSessionKeys.front ().second + NEW_SESSION_KEY_CACHE_AGE)
			m_NewSessionKeys.pop_front ();
		for (const auto & it : m_NewSessionKeys)
			if (!memcmp (it.first.data (), key, 32)) return true;
		return false;
	}

	void GarlicDestination::AddNewSessionKey (const uint8_t * key)
	{
		if (!key) return;
		const uint64_t now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_NewSessionKeysMutex);
		while (!m_NewSessionKeys.empty () && now > m_NewSessionKeys.front ().second + NEW_SESSION_KEY_CACHE_AGE)
			m_NewSessionKeys.pop_front ();
		if (m_NewSessionKeys.size () >= NEW_SESSION_KEY_CACHE_SIZE) m_NewSessionKeys.pop_front ();
		m_NewSessionKeys.emplace_back (i2p::data::Tag<32> (key), now);
	}

	uint64_t GarlicDestination::AddECIESx25519SessionNextTag (ReceiveRatchetTagSetPtr tagset)
	{
		return AddECIESx25519SessionNextTagImpl (std::move (tagset), nullptr);
	}

	uint64_t GarlicDestination::AddECIESx25519SessionNextTagImpl (ReceiveRatchetTagSetPtr tagset, void (*checkpoint) ())
	{
		if (!tagset) return 0;
		// Capacity eviction is separate from chain publication. Preparing a
		// tag does not advance the live chain; allocation failure during map
		// insertion must leave that same tag available for a later attempt.
		std::vector<ReceiveRatchetTagSetPtr> removed;
		uint64_t tag = 0;
		{
			std::lock_guard<std::mutex> l (m_TagsMutex);
			MakeRoomForECIESx25519Tag (1, removed, tagset.get ());
			if (m_ECIESx25519Tags.size () >= MAX_INCOMING_ECIES_TAGS)
			{
				if (g_ECIESTagBudgetDrops.Record ())
					LogPrint (eLogWarning, "Garlic: Incoming ECIES tag budget exceeded");
			}
			else
			{
				RatchetTagSet::PreparedSessionTag prepared;
				if (tagset->PrepareNextSessionTag (GetThreadLocalHKDFContext (), prepared))
				{
					tag = prepared.keyData.GetLL ()[4];
					if (tag)
					{
						if (checkpoint) checkpoint ();
						m_ECIESx25519Tags.emplace (tag, ECIESX25519AEADRatchetIndexTagset { prepared.index, tagset });
					}
					// Preserve existing zero-tag/collision consumption semantics.
					// No fallible work remains after registry admission succeeds.
					tagset->CommitNextSessionTag (prepared);
				}
			}
		}
		// Removed tagsets are released outside m_TagsMutex.
		removed.clear ();
		return tag;
	}

	void GarlicDestination::AddECIESx25519Session (
		const RatchetSessionKey & key, ECIESX25519AEADRatchetSessionPtr session)
	{
		if (!session || key.IsZero ()) return;
		// Validate before taking m_SessionsMutex: the session acquires its
		// state lock before this map lock during self-registration and
		// cleanup, so the reverse order would deadlock.
		if (!session->MatchesRemoteStaticKey (key))
		{
			LogPrint (eLogError, "Garlic: ECIESx25519 session key does not match encryption type ", (int)key.keyType);
			return;
		}
		std::unique_lock<std::mutex> l (m_SessionsMutex);
		auto it = m_ECIESx25519Sessions.find (key);
		if (it != m_ECIESx25519Sessions.end ())
		{
			if (it->second == session) return;
			if (it->second->IsExhausted ())
			{
				// The old session cannot send any more but may still receive
				// delayed ES messages on its registered tags. Drop the map entry
				// without terminating it; the tag map keeps it reachable until
				// those tags expire.
				m_ECIESx25519Sessions.erase (it);
			}
			else if (it->second->CanBeRestarted (i2p::util::GetSecondsSinceEpoch ()))
			{
				it->second->Terminate (); // detach
				m_ECIESx25519Sessions.erase (it);
			}
			else
			{
				LogPrint (
					eLogInfo, "Garlic: ECIESx25519 session for encryption type ", (int)key.keyType, " already exists");
				return;
			}
		}
		m_ECIESx25519Sessions.emplace (key, session);
	}

	void GarlicDestination::RemoveECIESx25519Session (const RatchetSessionKey & key)
	{
		RemoveECIESx25519Session (key, nullptr);
	}

	void GarlicDestination::RemoveECIESx25519Session (
		const RatchetSessionKey & key, const ECIESX25519AEADRatchetSession * session)
	{
		ECIESX25519AEADRatchetSessionPtr removed;
		{
			std::unique_lock<std::mutex> l (m_SessionsMutex);
			auto it = m_ECIESx25519Sessions.find (key);
			if (it != m_ECIESx25519Sessions.end () && (!session || it->second.get () == session))
			{
				removed = std::move (it->second);
				m_ECIESx25519Sessions.erase (it);
			}
		}
		if (removed) removed->Terminate ();
	}

	bool GarlicDestination::AEADChaCha20Poly1305Encrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad,
		size_t adLen, const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len)
	{
		return m_Encryptor.Encrypt (msg, msgLen, ad, adLen, key, nonce, buf, len);
	}

	bool GarlicDestination::AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad,
		size_t adLen, const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len)
	{
		return m_Decryptor.Decrypt (msg, msgLen, ad, adLen, key, nonce, buf, len);
	}
}
}

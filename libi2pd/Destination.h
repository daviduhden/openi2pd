/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Destination.
 *
 * Defines client destinations that own a tunnel pool, publish and
 * refresh LeaseSets, resolve remote destinations and expose streaming
 * and datagram endpoints. Includes I2CP option handling, publish retry
 * and verification timers, and the asynchronous destination lifecycle.
 *
 */

#ifndef DESTINATION_H__
#define DESTINATION_H__

#include <string.h>
#include <atomic>
#include <array>
#include <chrono>
#include <cstdint>
#include <thread>
#include <mutex>
#include <set>
#include <span>
#include <stop_token>
#include <vector>
#include <memory>
#include <optional>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <string_view>
#include <functional>
#include <future>
#include <utility>
#include <list>
#include <boost/asio.hpp>
#include "AtomicSharedPtr.h"
#include "BlindCache.h"
#include "Identity.h"
#include "Log.h"
#include "SecureBytes.h"
#include "TunnelPool.h"
#include "Crypto.h"
#include "CryptoKey.h"
#include "LeaseSet.h"
#include "DestinationNegativeCache.h"
#include "Garlic.h"
#include "NetDb.hpp"
#include "Streaming.h"
#include "Datagram.h"
#include "util.h"

namespace i2p
{
namespace client
{
	const uint8_t PROTOCOL_TYPE_STREAMING = 6;
	const uint8_t PROTOCOL_TYPE_DATAGRAM = 17;
	const uint8_t PROTOCOL_TYPE_RAW = 18;
	const uint8_t PROTOCOL_TYPE_DATAGRAM2 = 19;
	const uint8_t PROTOCOL_TYPE_DATAGRAM3 = 20;
	const int PUBLISH_CONFIRMATION_TIMEOUT = 1400; // in milliseconds
	const int PUBLISH_RETRY_INTERVAL = 11200; // in milliseconds
	const int PUBLISH_VERIFICATION_TIMEOUT = 5; // in seconds after successful publish
	const int PUBLISH_VERIFICATION_TIMEOUT_VARIANCE = 3; // in seconds
	const int PUBLISH_MIN_INTERVAL = 20; // in seconds
	const int PUBLISH_REGULAR_VERIFICATION_INTERNAL = 100; // in seconds periodically
	const int STOP_ON_SERVICE_TIMEOUT = 10; // in seconds, how long Stop waits for the destination's thread
	const int LEASESET_REQUEST_TIMEOUT = 1200; // in milliseconds
	const int MAX_LEASESET_REQUEST_TIMEOUT = 17000; // in milliseconds
	const int DESTINATION_CLEANUP_TIMEOUT = 44; // in seconds
	const int DESTINATION_CLEANUP_TIMEOUT_VARIANCE = 30; // in seconds
	// Java client sub-DB LeaseSet cache limit. Expired or empty entries are
	// purged first; trim evicts oldest non-RAR entries. RAR entries are
	// protected, so an all-RAR cache may remain above the nominal cap.
	const size_t MAX_REMOTE_LEASESETS = 750;
	// Bound registry entries separately from waiting applications. A
	// single popular destination can have many independent consumers.
	inline constexpr size_t MAX_DESTINATION_LOOKUPS = i2p::data::MAX_NUM_PENDING_LEASESET_LOOKUPS;
	inline constexpr size_t MAX_LOOKUP_WAITERS = 256;
	// The garlic queue is fed by network input before the destination
	// service runs, so it must never grow without limit. 256 pending
	// garlic messages is far beyond the burst a legitimate peer produces.
	const size_t MAX_INCOMING_GARLIC_QUEUE = 256;

	// True when admitting one more garlic message would exceed the bound,
	// in which case the oldest queued message is discarded.
	constexpr bool IsIncomingGarlicQueueFull (size_t queueSize) noexcept
	{
		return queueSize >= MAX_INCOMING_GARLIC_QUEUE;
	}

	/// Fixed FIFO for network producers and the destination executor.
	/// One deferred wake owns each batch. Stop revokes future
	/// admissions without waiting for consumers that have already
	/// passed the per-message stop check.
	class IncomingGarlicQueue
	{
		friend class ClientDestination;
		struct Run
		{
			// A ticket holder may pin this run past Stop.
			std::atomic<bool> stopped { false };
		};
		using Message = std::shared_ptr<I2NPMessage>;
		using Batch = std::array<Message, MAX_INCOMING_GARLIC_QUEUE>;

	public:
		/// Copy into the deferred wake without pinning a generation.
		struct Ticket
		{
			std::weak_ptr<const Run> run;
			uint64_t batch = 0;
		};

		/// Open a new generation after Stop. Initial admission is
		/// available before the destination service starts.
		void Start (std::shared_ptr<Run> prepared = { })
		{
			std::lock_guard lock (m_Mutex);
			if (!m_Run) m_Run = prepared ? std::move (prepared) : std::make_shared<Run> ();
		}

		/// Release pending messages outside the producer lock.
		void Stop ()
		{
			Batch retired;
			std::lock_guard lock (m_Mutex);
			if (m_Run) m_Run->stopped.store (true, std::memory_order_release);
			m_Run.reset ();
			Detach (retired);
		}

		/// Schedule must defer execution and never reenter this
		/// queue inline. A throwing post leaves the queue unchanged.
		/// Return the cumulative eviction count only on overflow.
		template <typename Schedule> uint64_t Push (Message message, Schedule && schedule)
		{
			Message retired;
			std::lock_guard lock (m_Mutex);
			if (!message || !m_Run) return 0;
			if (!m_Size)
			{
				// Retire even a failed post's ticket before retrying.
				std::forward<Schedule> (schedule) (Ticket { m_Run, ++m_Batch });
			}
			if (IsIncomingGarlicQueueFull (m_Size))
			{
				retired = std::exchange (m_Items[m_Head], std::move (message));
				m_Head = (m_Head + 1) % m_Items.size ();
				return ++m_Dropped;
			}
			m_Items[(m_Head + m_Size) % m_Items.size ()] = std::move (message);
			++m_Size;
			return 0;
		}

		/// Consume a posted batch once on the service executor.
		/// New arrivals schedule a separate turn even if a consumer
		/// throws. Unprocessed members of a failed batch are released.
		template <typename Consume> void Drain (Ticket ticket, Consume && consume)
		{
			const auto run = ticket.run.lock ();
			if (!run) return;
			Batch batch;
			size_t count;
			{
				std::lock_guard lock (m_Mutex);
				if (ticket.batch != m_Batch || run != m_Run) return;
				count = Detach (batch);
			}
			for (size_t i = 0; i < count && !run->stopped.load (std::memory_order_acquire); ++i)
				consume (std::move (batch[i]));
		}

		size_t Size () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Size;
		}
		uint64_t Dropped () const
		{
			std::lock_guard lock (m_Mutex);
			return m_Dropped;
		}

	private:
		// Caller holds m_Mutex and supplies an empty batch.
		size_t Detach (Batch & batch) noexcept
		{
			for (size_t i = 0; i < m_Size; ++i) batch[i] = std::move (m_Items[(m_Head + i) % m_Items.size ()]);
			m_Head = 0;
			return std::exchange (m_Size, 0);
		}

		mutable std::mutex m_Mutex;
		std::shared_ptr<Run> m_Run = std::make_shared<Run> ();
		Batch m_Items;
		size_t m_Head = 0, m_Size = 0;
		uint64_t m_Batch = 0, m_Dropped = 0;
	};

	// Java DataMessage: the 4-byte declared length must cover the whole
	// payload. Trailing bytes used to be ignored by every protocol
	// handler.
	constexpr bool IsValidDataMessageLength (uint32_t declared, size_t payloadLen) noexcept
	{
		return payloadLen >= 4 && static_cast<size_t> (declared) == payloadLen - 4;
	}
	// Java ACKTimer fallback for a received New Session, forward NEXT_KEY
	// or ACK request when the application has no data to send.
	const int CLIENT_RATCHETS_RESPONSE_TIMEOUT = 1000; // in milliseconds
	const unsigned int MAX_NUM_FLOODFILLS_PER_REQUEST = 7;

	// I2CP
	const char I2CP_PARAM_INBOUND_TUNNEL_LENGTH[] = "inbound.length";
	const int DEFAULT_INBOUND_TUNNEL_LENGTH = 3;
	const char I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH[] = "outbound.length";
	const int DEFAULT_OUTBOUND_TUNNEL_LENGTH = 3;
	const char I2CP_PARAM_INBOUND_TUNNELS_QUANTITY[] = "inbound.quantity";
	const int DEFAULT_INBOUND_TUNNELS_QUANTITY = 5;
	const char I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY[] = "outbound.quantity";
	const int DEFAULT_OUTBOUND_TUNNELS_QUANTITY = 5;
	const char I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE[] = "inbound.lengthVariance";
	const int DEFAULT_INBOUND_TUNNELS_LENGTH_VARIANCE = 0;
	const char I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE[] = "outbound.lengthVariance";
	const int DEFAULT_OUTBOUND_TUNNELS_LENGTH_VARIANCE = 0;
	const char I2CP_PARAM_EXPLICIT_PEERS[] = "explicitPeers";
	const char I2CP_PARAM_TRUSTED_ROUTERS[] = "trustedRouters";
	const char I2CP_PARAM_INBOUND_RANDOM_KEY[] = "inbound.randomKey";
	const char I2CP_PARAM_OUTBOUND_RANDOM_KEY[] = "outbound.randomKey";
	const char I2CP_PARAM_TAGS_TO_SEND[] = "crypto.tagsToSend";
	const int DEFAULT_TAGS_TO_SEND = 40;
	const char I2CP_PARAM_RATCHET_INBOUND_TAGS[] = "crypto.ratchet.inboundTags";
	const char I2CP_PARAM_RATCHET_OUTBOUND_TAGS[] = "crypto.ratchet.outboundTags"; // not used yet
	const char I2CP_PARAM_INBOUND_NICKNAME[] = "inbound.nickname";
	const char I2CP_PARAM_OUTBOUND_NICKNAME[] = "outbound.nickname";
	const char I2CP_PARAM_DONT_PUBLISH_LEASESET[] = "i2cp.dontPublishLeaseSet";
	const char I2CP_PARAM_LEASESET_TYPE[] = "i2cp.leaseSetType";
	const int DEFAULT_LEASESET_TYPE = 3;
	const char I2CP_PARAM_LEASESET_ENCRYPTION_TYPE[] = "i2cp.leaseSetEncType";
	const char I2CP_PARAM_LEASESET_PRIV_KEY[] = "i2cp.leaseSetPrivKey"; // PSK decryption key, base64
	const char I2CP_PARAM_LEASESET_SECRET[] = "i2cp.leaseSetSecret"; // base64 UTF-8 blinding secret
	const char I2CP_PARAM_LEASESET_AUTH_TYPE[] = "i2cp.leaseSetAuthType";
	const char I2CP_PARAM_LEASESET_CLIENT_DH[] = "i2cp.leaseSetClient.dh"; // group of i2cp.leaseSetClient.dh.nnn
	const char I2CP_PARAM_LEASESET_CLIENT_PSK[] = "i2cp.leaseSetClient.psk"; // group of i2cp.leaseSetClient.psk.nnn

	// latency
	const char I2CP_PARAM_MIN_TUNNEL_LATENCY[] = "latency.min";
	const int DEFAULT_MIN_TUNNEL_LATENCY = 0;
	const char I2CP_PARAM_MAX_TUNNEL_LATENCY[] = "latency.max";
	const int DEFAULT_MAX_TUNNEL_LATENCY = 0;

	// streaming
	const char I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY[] = "i2p.streaming.initialAckDelay";
	const int DEFAULT_INITIAL_ACK_DELAY = 200; // milliseconds
	const char I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED[] = "i2p.streaming.maxOutboundSpeed"; // bytes/sec
	const int DEFAULT_MAX_OUTBOUND_SPEED = 1730000000; // no more than 1.73 Gbytes/s
	const char I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED[] = "i2p.streaming.maxInboundSpeed"; // bytes/sec
	const int DEFAULT_MAX_INBOUND_SPEED = 1730000000; // no more than 1.73 Gbytes/s
	const char I2CP_PARAM_STREAMING_ANSWER_PINGS[] = "i2p.streaming.answerPings";
	const int DEFAULT_ANSWER_PINGS = true;
	const char I2CP_PARAM_STREAMING_PROFILE[] = "i2p.streaming.profile";
	const int STREAMING_PROFILE_BULK = 1; // high bandwidth
	const int STREAMING_PROFILE_INTERACTIVE = 2; // low bandwidth
	const int DEFAULT_STREAMING_PROFILE = STREAMING_PROFILE_BULK;
	const char I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS[] = "i2p.streaming.maxConcurrentStreams";
	const int DEFAULT_MAX_CONCURRENT_STREAMS = 2048;
	const char I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE[] = "i2p.streaming.maxConnsPerMinute"; // per dest
	const int DEFAULT_MAX_CONNS_PER_MINUTE = 0; // unlimited
	const char I2CP_PARAM_STREAMING_MAX_CONNS_PER_HOUR[] = "i2p.streaming.maxConnsPerHour";
	const int DEFAULT_MAX_CONNS_PER_HOUR = 0;
	const char I2CP_PARAM_STREAMING_MAX_CONNS_PER_DAY[] = "i2p.streaming.maxConnsPerDay";
	const int DEFAULT_MAX_CONNS_PER_DAY = 0;
	const char I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_MINUTE[] = "i2p.streaming.maxTotalConnsPerMinute";
	const int DEFAULT_MAX_TOTAL_CONNS_PER_MINUTE = 0;
	const char I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_HOUR[] = "i2p.streaming.maxTotalConnsPerHour";
	const int DEFAULT_MAX_TOTAL_CONNS_PER_HOUR = 0;
	const char I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_DAY[] = "i2p.streaming.maxTotalConnsPerDay";
	const int DEFAULT_MAX_TOTAL_CONNS_PER_DAY = 0;
	const char I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE[] = "i2p.streaming.maxWindowSize";
	const char I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE[] = "i2p.streaming.maxMessageSize";
	const char I2CP_PARAM_STREAMING_MAX_RESENDS[] = "i2p.streaming.maxResends";
	const char I2CP_PARAM_STREAMING_DONT_SIGN[] = "i2p.streaming.dontSign";
	const int DEFAULT_DONT_SIGN = false;
	const char I2CP_PARAM_STREAMING_LIMIT_ACTION[] = "i2p.streaming.limitAction";
	const char I2CP_PARAM_ENABLE_ACCESS_LIST[] = "i2cp.enableAccessList";
	const char I2CP_PARAM_ENABLE_BLACKLIST[] = "i2cp.enableBlackList";
	const char I2CP_PARAM_ACCESS_LIST[] = "i2cp.accessList";
	// Router-wide immutable startup snapshot.
	const char I2P_PARAM_STREAMING_BLACKLIST[] = "i2p.streaming.blacklist";

	// Parsed i2cp.leaseSetEncType option. Java's ClientConnectionRunner
	// parses the value as a strict comma-separated list of decimal
	// CryptoKeyType codes: it rejects leading whitespace, a leading '+'
	// and trailing garbage, allows at most one hybrid type and never
	// combines ElGamal with a hybrid type. `valid == false` means a
	// present option is malformed or names an unusable combination, so no
	// LeaseSet2 key may be installed from it; an absent/empty option is
	// valid and leaves `specified` false.
	struct LeaseSetEncryptionTypes
	{
		std::set<i2p::data::CryptoKeyType> types; // selectable types, in the parsed set
		// First selectable non-zero type in list order (ElGamal is code 0, so
		// it only becomes the preferred type when nothing stronger was
		// configured).
		i2p::data::CryptoKeyType preferred = 0;
		bool specified = false; // the option was present and non-empty
		bool valid = true;
	};

	LeaseSetEncryptionTypes ParseLeaseSetEncryptionTypes (std::string_view value);

	/// Parse and validate an i2cp.leaseSetSecret value. Java decodes the
	/// base64 option with the I2P alphabet to UTF-8 text; this rejects
	/// malformed base64, more than MAX_BLINDING_SECRET_LENGTH bytes,
	/// invalid UTF-8 and C0/DEL/C1 control characters. The output is
	/// cleared and its full capacity wiped on failure. The encoded or
	/// decoded operand is never logged by this helper or its callers.
	/// @param encoded base64 option text; never logged by this helper.
	/// @param secret receives the decoded bytes; a SecureBytes owner
	///        wipes its complete capacity.
	bool ParseLeaseSetSecretOption (std::string_view encoded, SecureBytes & secret);
	/// Compatibility overload for callers that store the secret in a
	/// std::string. The string's capacity beyond size() cannot be
	/// scrubbed; prefer the SecureBytes overload for long-lived state.
	bool ParseLeaseSetSecretOption (std::string_view encoded, std::string & secret);

	typedef std::function<void (std::shared_ptr<i2p::stream::Stream> stream)> StreamRequestComplete;

	/// Destination service responsible for LeaseSet lookup and
	/// publication. Lookup requests and timer callbacks are dispatched on
	/// the supplied io_context; individual handlers determine their own
	/// lifetime authority.
	class LeaseSetDestination : public i2p::garlic::GarlicDestination,
								public std::enable_shared_from_this<LeaseSetDestination>
	{
		friend struct LeaseSetLookupTestAccess;
		typedef std::function<void (std::shared_ptr<i2p::data::LeaseSet> leaseSet)> RequestComplete;

	public:
		/// One blinding key, daily address and destination generation.
		/// Only the destination selects the request time. Keep the key
		/// through decryption and copy only Address() into a receipt.
		class BlindedLookup
		{
		public:
			const i2p::data::BlindedRenewal & Address () const { return m_Address; }
			const i2p::data::IdentHash & StoreHash () const { return m_Address.Current (); }
			const i2p::data::BlindedPublicKey * Key () const { return m_Key.get (); }
			bool IsCurrent (const LeaseSetDestination & owner) const;

		private:
			friend class LeaseSetDestination;
			friend struct LeaseSetLookupTestAccess;
			BlindedLookup (const LeaseSetDestination & owner, std::shared_ptr<const i2p::data::BlindedPublicKey> key,
				std::shared_ptr<const void> run, uint64_t requestedAt, std::optional<uint32_t> previous = { });
			bool Resolve (const LeaseSetDestination & owner, std::span<const uint8_t> supplied,
				std::optional<i2p::data::BlindCacheEntry> & entry) const;
			std::shared_ptr<const i2p::data::BlindedPublicKey> m_Key;
			std::shared_ptr<const void> m_Run;
			std::shared_ptr<const i2p::data::BlindAuthorization> m_Authorization;
			std::optional<std::weak_ptr<const void>> m_ClientGrant;
			i2p::data::BlindedRenewal m_Address;
		};

	protected:
		struct LookupCompletion
		{
			RequestComplete complete;
			std::function<void (const i2p::data::IdentHash &)> onMeta;
			std::function<void ()> onNoTunnels { };
			std::stop_token cancel { };
		};

	private:
		struct LeaseSetRequest
		{
			LeaseSetRequest (boost::asio::io_context & service, std::shared_ptr<const void> generation)
				: run (std::move (generation))
				, requestTimeoutTimer (service) { };
			// A timer, drop or referral cannot join a later destination run.
			const std::shared_ptr<const void> run;
			std::unordered_set<i2p::data::IdentHash> excluded;
			// Attempts are sequential. A delayed referral must not advance
			// another peer's timer. Signed stores remain useful across retries.
			std::optional<i2p::data::IdentHash> referralPeer;
			bool ConsumeReferral (const i2p::data::IdentHash & peer)
			{
				if (!referralPeer || *referralPeer != peer || peer.IsZero ()) return false;
				referralPeer.reset ();
				return true;
			}
			uint64_t requestTime = 0; // monotonic milliseconds
			uint64_t attempt = 0; // destination service only
			bool missingTunnels = false;
			boost::asio::steady_timer requestTimeoutTimer;
			std::list<LookupCompletion> requestComplete;
			// A callback-free prefetch can share the same request as an
			// interactive waiter. Its interest survives that waiter's stop.
			bool background = false;
			bool PruneWaiters ()
			{
				requestComplete.remove_if ([] (const LookupCompletion & waiter)
					{ return waiter.cancel.stop_requested (); });
				return background || !requestComplete.empty ();
			}
			std::shared_ptr<i2p::tunnel::OutboundTunnel> outboundTunnel;
			std::shared_ptr<i2p::tunnel::InboundTunnel> replyTunnel;
			std::optional<BlindedLookup> blinded;
			// Own the 32-byte DH private key or PSK through retries.
			// Empty permits the configured session key, if any.
			SecureBytes authSecret;

			void Complete (std::shared_ptr<i2p::data::LeaseSet> ls,
				std::weak_ptr<const LeaseSetDestination> owner = { })
			{
				// Decryption and retries have ended. Keep only the public
				// address while invoking potentially reentrant waiters.
				const auto store = blinded ? std::optional { blinded->StoreHash () } : std::nullopt;
				blinded.reset ();
				authSecret.clear ();
				std::list<LookupCompletion> waiting;
				waiting.splice (waiting.end (), requestComplete);
				for (auto & it : waiting)
				{
					if (it.cancel.stop_requested ()) continue;
					try
					{
						// A preceding callback may stop or replace the run.
						// Include pending-only Meta and mapped send waiters.
						if (ls)
						{
							auto current = owner.lock ();
							if (!current || !run || run != current->ReplyKeyGeneration ())
								ls.reset ();
							else if (store)
							{
								if (ls->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
								{
									const auto * meta = dynamic_cast<const i2p::data::LeaseSet2 *> (ls.get ());
									if (!meta || !meta->HasEncryptedOuter () || !meta->IsStoreKey (*store)
										|| !current->IsLeaseSetAuthorized (*meta))
										ls.reset ();
								}
								else if (!current->IsCurrentRemoteLeaseSet (*store, ls))
									ls.reset ();
							}
						}
						if (ls && ls->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
						{
							if (it.onMeta && ls->IsValid () && !ls->IsExpired () && ls->GetIdentity ())
								it.onMeta (ls->GetIdentHash ());
							else
								it.complete (nullptr);
						}
						else if (missingTunnels && !ls && it.onNoTunnels)
							it.onNoTunnels ();
						else
							it.complete (ls);
					}
					catch (...)
					{
						// A throwing client cannot strand another caller of this lookup.
						LogPrint (eLogError, "Destination: LeaseSet lookup callback failed");
					}
				}
			}
		};

	public:
		LeaseSetDestination (
			boost::asio::io_context & service, bool isPublic, const i2p::util::Mapping * params = nullptr);
		~LeaseSetDestination ();
		const std::string & GetNickname () const { return m_Nickname; };
		auto & GetService () const { return m_Service; };

		virtual void Start ();
		virtual void Stop ();

		/* i2cp reconfigure */
		/// Omitted peer lists inherit the active policy. Supplied lists must match.
		bool MatchesPeerPolicy (const i2p::util::Mapping & params) const;
		/// Optional immutable publication settings must match before a
		/// destination can be shared. Only Reconfigure can change visibility.
		virtual bool MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure = false) const;
		virtual bool Reconfigure (const i2p::util::Mapping & i2cpOpts);
		/// True when @a token is an active or recently reserved publication
		/// token. I2CP delivery tokens must avoid it because an incoming
		/// DeliveryStatus carrying a publication token confirms publication
		/// and must not be consumed as a message acknowledgement.
		bool IsPublicationTokenReserved (uint32_t token);

		std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () { return m_Pool; };
		bool IsReady () const
		{
			if (m_IsStopped.load (std::memory_order_acquire) || IsIdling ()) return false;
			auto local = GetLeaseSetMt ();
			return local && !local->IsExpired () && m_Pool && m_Pool->HasOutboundTunnels ();
		}
		/// Return a usable LeaseSet from the remote cache. An entry that is
		/// still valid can be used while a near-expiry refresh runs. An
		/// expired entry is removed. On a miss, call RequestDestination()
		/// to start a lookup.
		std::shared_ptr<i2p::data::LeaseSet> FindLeaseSet (const i2p::data::IdentHash & ident);
		/// Preserve the publication mode across cache alias replacement.
		/// A blinded lookup must never trigger a public prefetch.
		std::shared_ptr<i2p::data::LeaseSet> FindLeaseSet (const i2p::data::IdentHash & ident, bool requireBlinded);
		/// Set refresh to false for a cache read without a network lookup.
		std::shared_ptr<i2p::data::LeaseSet> FindLeaseSet (
			const i2p::data::IdentHash & ident, bool requireBlinded, bool refresh);
		/// Recheck the authority of a retained snapshot outside session
		/// and remote-cache locks. Expiry is a separate routing check.
		bool IsLeaseSetAuthorized (const i2p::data::LeaseSet & record) const;
		/// Recheck the exact cache key and snapshot observed before wrapping.
		/// A read-only check never starts a refresh or changes recency.
		bool IsCurrentRemoteLeaseSet (const i2p::data::IdentHash & key,
			const std::shared_ptr<const i2p::data::LeaseSet> & expected) const;
		/// Post a LeaseSet lookup to the destination executor. A supplied
		/// completion receives null on failure. A stopped service invokes the
		/// completion directly instead of dropping the posted request.
		/// @return True if the lookup was posted. If the pool is unavailable
		/// or not ready, return false and post a null completion instead.
		bool RequestDestination (const i2p::data::IdentHash & dest, RequestComplete requestComplete = nullptr);
		/// A finite caller can withdraw its own interest without
		/// affecting a coalesced request or a callback-free refresh.
		bool RequestDestination (const i2p::data::IdentHash & dest, RequestComplete requestComplete, std::stop_token cancel);
		/// Select the UTC day once, before consulting caches. An invalid
		/// key yields a zero store hash. A stopped or replaced generation
		/// cannot issue a request with this lookup.
		BlindedLookup PrepareBlindedLookup (std::shared_ptr<const i2p::data::BlindedPublicKey> dest) const;
		/// Recheck the exact encrypted snapshot after an executor handoff.
		/// The predicate borrows no caller state, holds the destination
		/// weakly and retains neither the key nor the auth bytes.
		using BlindedReplyCheck = std::function<bool (const std::shared_ptr<const i2p::data::LeaseSet> &)>;
		BlindedReplyCheck BindBlindedReply (const BlindedLookup & lookup, bool suppliedAuth) const;
		/// A destination hash can map to a blinded publication. Fence
		/// the destination alias and run across a second executor hop.
		BlindedReplyCheck BindDestinationReply (const i2p::data::IdentHash & peer) const;
		/// Use the prepared address for both cache hits and misses.
		/// A supplied completion receives null on refusal, possibly
		/// inline when stopped. The auth key is borrowed for this call.
		bool RequestDestinationWithEncryptedLeaseSet (const BlindedLookup & lookup,
			RequestComplete requestComplete = nullptr, const uint8_t * secret = nullptr, size_t secretLen = 0);
		bool RequestDestinationWithEncryptedLeaseSet (const BlindedLookup & lookup,
			RequestComplete requestComplete, const uint8_t * secret, size_t secretLen, std::stop_token cancel);
		/// Request a blinded LeaseSet. Reject malformed client-auth keys
		/// before consulting the cache or scheduling a lookup.
		bool RequestDestinationWithEncryptedLeaseSet (std::shared_ptr<const i2p::data::BlindedPublicKey> dest,
			RequestComplete requestComplete = nullptr, const uint8_t * secret = nullptr, size_t secretLen = 0);
		/// Cancel the entire group at this store hash in the current run.
		/// A consumer retiring its own stream should use a stop token.
		void CancelDestinationRequest (const i2p::data::IdentHash & dest, bool notify = true);
		/// Cancel a unique blinded group for this key and authentication
		/// policy. If both UTC days are pending, use the exact store hash.
		void CancelDestinationRequestWithEncryptedLeaseSet (
			std::shared_ptr<const i2p::data::BlindedPublicKey> dest, bool notify = true);

		// implements GarlicDestination
		std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSet () override;
		std::shared_ptr<i2p::tunnel::TunnelPool> GetTunnelPool () const override { return m_Pool; }

		// override GarlicDestination
		bool SubmitSessionKey (const uint8_t * key, const uint8_t * tag) override;
		bool SubmitECIESx25519Key (const uint8_t * key, uint64_t tag) override;
		std::shared_ptr<const void> ReplyKeyGeneration () const override;
		void ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg) override;
		void ProcessDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg) override;
		void SetLeaseSetUpdated (bool post) override;
		/// Send a delayed, empty ratchet response only if the application
		/// has not yet acknowledged the session in ordinary traffic.
		void ScheduleSessionResponseTimer (
			std::shared_ptr<i2p::garlic::ECIESX25519AEADRatchetSession> session) override;

		bool IsPublic () const { return m_IsPublic; };
		/// A second consumer cannot implicitly publish an identity whose
		/// original configuration explicitly disabled publication.
		bool WasPublicationDisabled () const { return m_PublicationDisabled; }
		void SetPublic (bool pub) { m_IsPublic = pub; };

	protected:
		/// I2CP retains its own dispatch policy after the shared timer
		/// verifies session ownership and the signed delivery route.
		virtual void SendRatchetResponse (std::shared_ptr<I2NPMessage> garlic,
			std::shared_ptr<i2p::tunnel::OutboundTunnel> tunnel, std::shared_ptr<const i2p::data::Lease> lease);

		/// Like RequestDestination, but a verified Meta reply invokes
		/// onMeta instead of returning a routable LeaseSet. Supply all three
		/// callbacks to distinguish tunnel loss from a failed lookup.
		/// They own their captures. For a blinded request, supply its
		/// daily store hash as dest and the matching prepared lookup.
		/// The optional client-auth key follows the queued request
		/// and is scrubbed even when the executor drops the handler.
		/// The executor delivers replies. Teardown can fail pending
		/// requests from the final owner thread.
		bool RequestDestinationForSend (const i2p::data::IdentHash & dest, LookupCompletion completion,
			const BlindedLookup * lookup = nullptr, SecureBytes && secret = { });

		// implements GarlicDestination
		void HandleI2NPMessage (const uint8_t * buf, size_t len) override;
		bool HandleCloveI2NPMessage (I2NPMessageType typeID, const uint8_t * payload, size_t len, uint32_t msgID,
			i2p::garlic::ECIESX25519AEADRatchetSession * from) override;

		/// Publish the record and its signing deadline together.
		/// UTC seconds, zero for records without a local deadline.
		void SetLeaseSet (std::shared_ptr<const i2p::data::LocalLeaseSet> newLeaseSet, uint32_t signedUntil = 0);
		/// Installed local LeaseSet without triggering a creation request.
		/// Returns null when none is installed or its signing deadline passed.
		std::shared_ptr<const i2p::data::LocalLeaseSet> GetInstalledLeaseSet () const;
		int GetLeaseSetType () const { return m_LeaseSetType; };
		void SetLeaseSetType (int leaseSetType) { m_LeaseSetType = leaseSetType; };
		int GetAuthType () const { return m_AuthType; };
		virtual void CleanupDestination () { }; // additional clean up in derived classes
		virtual i2p::data::CryptoKeyType GetPreferredCryptoType () const = 0;
		// I2CP
		virtual void HandleDataMessage (
			const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from) = 0;
		virtual void CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels) = 0;
		void UpdateLeaseSet ();

	private:
		friend class ClientDestination;
		friend inline bool RefreshPeerLeaseSet (LeaseSetDestination &, const i2p::data::IdentHash &,
			const std::shared_ptr<const i2p::data::LeaseSet> &,
			std::function<void (std::shared_ptr<i2p::data::LeaseSet>, const i2p::data::BlindedRenewal *)>);
		// A renewal selects the UTC day once, before queueing. The
		// previous snapshot is borrowed only for the cache comparison.
		BlindedLookup PrepareBlindedRenewal (std::shared_ptr<const i2p::data::BlindedPublicKey> dest,
			std::shared_ptr<const void> run, uint32_t previous) const;
		bool RequestBlindedLeaseSet (const BlindedLookup & lookup, RequestComplete requestComplete,
			const uint8_t * secret, size_t secretLen, const i2p::data::LeaseSet * previous,
			std::stop_token cancel = { });
		std::shared_ptr<i2p::data::LeaseSet> FindRemoteLeaseSet (
			const i2p::data::IdentHash & ident, bool requireBlinded, bool refresh, bool checkExplicitKey);
		bool HasBlindedAlias (const i2p::data::IdentHash & ident) const;
		std::shared_ptr<i2p::data::LeaseSet2> FindBlindedLeaseSet (const i2p::data::IdentHash & storeHash,
			bool requireSecret, bool requireAuth, const i2p::data::LeaseSet * previous);
		std::shared_ptr<i2p::data::LeaseSet2> FindBlindedLeaseSet (const BlindedLookup & lookup,
			std::span<const uint8_t> supplied, const i2p::data::LeaseSet * previous = nullptr);
		bool FindPeerBlinding (i2p::data::SigningKeyType type, std::span<const uint8_t> key,
			std::optional<i2p::data::BlindCacheEntry> & result) const;
		bool MatchesConfiguredPeer (const i2p::data::LeaseSet2 & record) const;
		// Commit I2CP reply keys and their signed record in one generation.
		// Notify session owners only after releasing the publication locks.
		friend class I2CPDestination;
		static std::shared_ptr<std::vector<i2p::data::AuthPublicKey>> ReadAuthKeys (
			int type, const i2p::util::Mapping & params);
		bool MatchesAuthKeys (const i2p::util::Mapping & params) const;
		void NotifyLeaseSetChange (const std::shared_ptr<const i2p::data::LocalLeaseSet> & newLeaseSet);
		std::shared_ptr<const i2p::data::LocalLeaseSet> GetLeaseSetMt () const;
		// A run identifies one local identity between starts. Rotating
		// a private identity also retires pending work for the old run.
		// Each publication wait has its own identity within that run.
		struct PublicationRun
		{
		};
		enum class PublishPhase
		{
			Retry,
			Pending,
			Verify,
			Lookup
		};
		struct Publication
		{
			PublishPhase phase;
			uint32_t token;
		};
		using PublicationPtr = std::shared_ptr<const Publication>;
		void StartPublishing ();
		void StopPublishing ();
		// The following helpers require m_PublishMutex.
		void PublishLocked ();
		bool IsFreshPublishToken (uint32_t token) const;
		void SchedulePublishRetry ();
		PublicationPtr ArmPublication (PublishPhase phase, std::chrono::milliseconds delay, uint32_t token = 0);
		std::shared_ptr<I2NPMessage> PreparePublication (uint32_t token, std::shared_ptr<I2NPMessage> store,
			const std::function<std::shared_ptr<I2NPMessage> (std::shared_ptr<I2NPMessage>)> & wrap,
			std::chrono::milliseconds timeout);
		// Timer and tunnel-drop callbacks enter without the lock.
		void HandlePublicationEvent (const PublicationPtr & event);
		void HandleDatabaseStoreMessage (
			const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from);
		void HandleDatabaseSearchReplyMessage (const uint8_t * buf, size_t len);
		void HandleDeliveryStatusMessage (uint32_t msgID, const PublicationPtr & received);

		// Destination service only. Retire before invoking any callback.
		void RetireLookup (const i2p::data::IdentHash & dest, const std::shared_ptr<const void> & run,
			bool notify);
		void RequestLeaseSet (const i2p::data::IdentHash & dest, const std::shared_ptr<const void> & run,
			RequestComplete requestComplete,
			const BlindedLookup * lookup = nullptr,
			SecureBytes && authSecret = { }, std::function<void (const i2p::data::IdentHash &)> onMeta = { },
			std::function<void ()> onNoTunnels = { }, std::stop_token cancel = { });
		bool SendLeaseSetRequest (const i2p::data::IdentHash & dest,
			std::shared_ptr<const i2p::data::RouterInfo> nextFloodfill, std::shared_ptr<LeaseSetRequest> request);
		void SendNextLeaseSetRequest (const i2p::data::IdentHash & key, std::shared_ptr<LeaseSetRequest> request,
			bool receivedReply = false);
		void HandleRequestTimeoutTimer (const boost::system::error_code & ecode, const i2p::data::IdentHash & dest);
		bool IsCurrentLeaseSetAttempt (const i2p::data::IdentHash & dest,
			const std::shared_ptr<LeaseSetRequest> & request, uint64_t attempt) const;
		void HandleCleanupTimer (const boost::system::error_code & ecode);
		void CleanupRemoteLeaseSets ();

	private:
		struct RemoteLeaseSetEntry
		{
			std::shared_ptr<i2p::data::LeaseSet> leaseSet;
			i2p::data::LeaseSetReceipt receipt;
			uint64_t sequence = 0;
		};
		// Client sub-DB helpers require m_RemoteLeaseSetsMutex.
		size_t GetRemoteLeaseSetCapLocked () const;
		void EraseRemoteLeaseSetLocked (const i2p::data::IdentHash & ident);
		void InstallRemoteLeaseSetLocked (const i2p::data::IdentHash & ident,
			std::shared_ptr<i2p::data::LeaseSet> leaseSet, const i2p::data::LeaseSetReceipt & receipt);
		void MergeRemoteLeaseSetReceiptLocked (const i2p::data::IdentHash & ident,
			const i2p::data::LeaseSetReceipt & incoming, const std::shared_ptr<i2p::data::LeaseSet> & leaseSet);
		void PurgeRemoteLeaseSetsLocked (uint64_t ts);
		void TrimRemoteLeaseSetsLocked ();
		boost::asio::io_context & m_Service;
		mutable std::mutex m_RemoteLeaseSetsMutex;
		// Client sub-DB entries are scoped to this destination; the
		// receipt's optional receivedBy stays unset because the owning
		// destination is implicit.
		std::unordered_map<i2p::data::IdentHash, RemoteLeaseSetEntry> m_RemoteLeaseSets;
		std::set<std::pair<uint64_t, i2p::data::IdentHash>> m_RemoteLeaseSetOrder;
		uint64_t m_RemoteLeaseSetNextSequence = 0;
		// Test-only cap override; zero selects MAX_REMOTE_LEASESETS.
		size_t m_RemoteLeaseSetCapOverride = 0;
		std::unordered_map<i2p::data::IdentHash, std::shared_ptr<LeaseSetRequest>> m_LeaseSetRequests;
		// Installed before Start. A private I2CP registration can impose
		// additional constraints without weakening the shared policy.
		// The store itself stays connection-owned.
		std::function<bool (i2p::data::SigningKeyType, std::span<const uint8_t>,
			std::optional<i2p::data::BlindCacheEntry> &)> m_ConnectionBlinding;

		IncomingGarlicQueue m_IncomingMsgsQueue;

		std::shared_ptr<i2p::tunnel::TunnelPool> m_Pool;
		mutable std::mutex m_LeaseSetMutex;
		std::shared_ptr<const i2p::data::LocalLeaseSet> m_LeaseSet;
		i2p::data::DestinationNegativeCache m_NegativeCache;
		uint32_t m_SignedUntil = 0; // same mutex as the signed record
		std::atomic<bool> m_IsPublic;
		bool m_PublicationDisabled = false;
		// Set on the owner thread during Stop() so late posts complete
		// immediately instead of waiting on a stopped executor.
		std::atomic<bool> m_IsStopped { false };
		// Producers only snapshot these identities. The publication
		// lock serializes timer changes, handoff and Stop. Never hold
		// it while calling a lookup that can complete synchronously.
		std::mutex m_PublishMutex;
		i2p::util::AtomicSharedPtr<PublicationRun> m_PublicationRun;
		i2p::util::AtomicSharedPtr<const Publication> m_Publication;
		std::array<uint32_t, 32> m_RecentPublishTokens { };
		size_t m_NextPublishToken = 0;
		uint64_t m_LastSubmissionTime; // monotonic milliseconds
		std::unordered_set<i2p::data::IdentHash> m_ExcludedFloodfills; // for publishing

		boost::asio::steady_timer m_PublishTimer, m_CleanupTimer;
		std::string m_Nickname;
		int m_LeaseSetType, m_AuthType;
		int m_RequestedLeaseSetType = DEFAULT_LEASESET_TYPE; // Before any required LS1 to LS2 promotion
		struct LeaseSetKeyWiper
		{
			void operator() (i2p::data::Tag<32> * key) const noexcept
			{
				if (key) key->Wipe ();
				delete key;
			}
		};
		std::unique_ptr<i2p::data::Tag<32>, LeaseSetKeyWiper> m_LeaseSetPrivKey;
		SecureBytes m_LeaseSetSecret; // validated secret bytes; capacity wiped
		std::shared_ptr<std::vector<i2p::data::AuthPublicKey>> m_AuthKeys;

	public:
		// for administrative views
		int GetNumRemoteLeaseSets () const
		{
			std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
			return static_cast<int> (m_RemoteLeaseSets.size ());
		};
		// copy for other threads, unlike GetLeaseSets which hands out the
		// container itself
		std::vector<std::shared_ptr<i2p::data::LeaseSet>> GetLeaseSetsList () const
		{
			std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
			std::vector<std::shared_ptr<i2p::data::LeaseSet>> leaseSets;
			leaseSets.reserve (m_RemoteLeaseSets.size ());
			for (const auto & it : m_RemoteLeaseSets)
				if (it.second.leaseSet) leaseSets.push_back (it.second.leaseSet);
			return leaseSets;
		}
		/// Return the client sub-DB receipt copied under the cache lock,
		/// or null when @a ident is not cached.
		std::optional<i2p::data::LeaseSetReceipt> GetRemoteLeaseSetReceipt (const i2p::data::IdentHash & ident) const
		{
			std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
			auto it = m_RemoteLeaseSets.find (ident);
			if (it == m_RemoteLeaseSets.end () || !it->second.leaseSet) return std::nullopt;
			return it->second.receipt;
		}
		std::optional<i2p::data::IdentityEx> GetBadDestination (const i2p::data::IdentHash & ident) const
		{
			return m_NegativeCache.GetBadDestination (ident);
		};
		void RecordBadDestination (const i2p::data::IdentityEx & identity)
		{
			m_NegativeCache.RecordBadDestination (identity);
		};
		bool IsEncryptedLeaseSet () const { return m_LeaseSetType == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2; };
		bool IsPerClientAuth () const { return m_AuthType > 0; };
		/// Validated i2cp.leaseSetSecret UTF-8 bytes (owned and wiped by the
		/// destination). Empty when not configured. The view borrows the
		/// destination member; never log this value.
		std::string_view GetLeaseSetSecret () const { return m_LeaseSetSecret.as_string_view (); };
		// Administrative view: garlic messages dropped because the incoming
		// queue was full.
		uint64_t GetNumDroppedIncomingMsgs () const { return m_IncomingMsgsQueue.Dropped (); }
		size_t GetNumQueuedIncomingMsgs () const { return m_IncomingMsgsQueue.Size (); }
		std::future<std::vector<i2p::garlic::ECIESX25519AEADRatchetSessionPtr>> GetECIESx25519SessionsList () const
		{
			auto weak = weak_from_this ();
			return boost::asio::post (GetService (),
				boost::asio::use_future (
					[weak] ()
					{
						if (auto self = weak.lock ()) return self->GetECIESx25519SessionsListSync ();
						return std::vector<i2p::garlic::ECIESX25519AEADRatchetSessionPtr> { };
					}));
		}
	};

	/// Local client identity and its streaming/datagram endpoints. Stop()
	/// normally posts teardown to the service, or runs it inline when the
	/// service is already stopped or the caller is on its executor.
	class ClientDestination : public LeaseSetDestination
	{
	public:
		ClientDestination (boost::asio::io_context & service, const i2p::data::PrivateKeys & keys, bool isPublic,
			const i2p::util::Mapping * params = nullptr);
		~ClientDestination ();

		void Start () override;
		void Stop () override;
		bool Reconfigure (const i2p::util::Mapping & i2cpOpts) override;
		void StopInternal (); // called by Stop() on the executor or when the service is stopped
		/// Whether this destination owns a worker expected to run its
		/// executor. Externally driven destinations return true; callers
		/// that tear down synchronously must stop their io_context first.
		virtual bool IsExecutorRunning () const { return true; }

		/// Pin one generation across sizing, framing and signing.
		std::shared_ptr<const i2p::data::PrivateKeys> GetPrivateKeysSnapshot () const { return m_Keys.Load ()->signing; }
		/// Export an independent copy for callers requiring a key value.
		i2p::data::PrivateKeys GetPrivateKeys () const { return *GetPrivateKeysSnapshot (); }
		bool MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure = false) const override;
		/// Shared tunnel consumers must agree on the published records
		/// before adopting this destination. Immutable after construction.
		bool MatchesServiceRecords (const i2p::util::Mapping & params) const
		{
			return m_ServiceRecords == i2p::data::LeaseSetServiceRecords (&params);
		}
		/// Install only a verified, newer delegation for this run.
		/// Failure leaves the previous snapshot unchanged.
		bool UpdateOfflineSignature (const i2p::data::PrivateKeys & keys);
		/// A second consumer may renew the current signer only when the
		/// same generation retains its existing B33 authorization.
		bool AcceptSharedKeys (const i2p::data::PrivateKeys & keys);

		/// Sharing restores full demand once any retiring sessions have
		/// detached. Serialize a second service with every idle transition.
		int Acquire ()
		{
			std::lock_guard lock (m_ServiceRefsMutex);
			RestoreSharedDemandLocked ();
			return ++m_RefCounter;
		}
		int Release ()
		{
			std::lock_guard lock (m_ServiceRefsMutex);
			RestoreSharedDemandLocked ();
			return --m_RefCounter;
		}
		int GetRefCounter () const
		{
			std::lock_guard lock (m_ServiceRefsMutex);
			return m_RefCounter;
		}

		/// A caller holding one service reference may change its
		/// exclusive build demand. A shared destination stays active.
		/// General clients may also suppress tunnel management
		/// while suspended. Torrent demand only affects builds.
		bool SetExclusiveDemand (i2p::tunnel::PoolDemand demand, bool idle = false)
		{
			std::lock_guard lock (m_ServiceRefsMutex);
			auto pool = GetTunnelPool ();
			if (!pool || m_RefCounter != 1) return false;
			if (m_RetiringIdle)
			{
				if (demand == i2p::tunnel::PoolDemand::Active) m_RestoreAfterRetirement = true;
				return false;
			}
			const bool suspend = idle && demand == i2p::tunnel::PoolDemand::Suspended;
			if (suspend) m_Suspension = std::make_shared<Suspension> ();
			pool->SetDemand (demand);
			SetIsIdling (suspend);
			return true;
		}

		// Shared listeners reuse the existing destination. An exclusive
		// registration (SAM SESSION ADD) must fail if the port is occupied.
		std::shared_ptr<i2p::stream::StreamingDestination> CreateStreamingDestination (
			uint16_t port, bool gzip = true);
		std::shared_ptr<i2p::stream::StreamingDestination> TryCreateStreamingDestination (
			uint16_t port, bool gzip = true);
		std::shared_ptr<i2p::stream::StreamingDestination> GetStreamingDestination (uint16_t port = 0) const;
		std::shared_ptr<i2p::stream::StreamingDestination> GetDefaultStreamingDestination () const;
		/// Resolve the exact port or the default in a single registry snapshot.
		std::shared_ptr<i2p::stream::StreamingDestination> GetIncomingStreamingDestination (uint16_t port) const;
		std::shared_ptr<i2p::stream::StreamingDestination> RemoveStreamingDestination (uint16_t port);
		std::shared_ptr<i2p::stream::StreamingDestination> RemoveStreamingDestination (
			uint16_t port, const std::shared_ptr<i2p::stream::StreamingDestination> & expected);
		std::shared_ptr<i2p::stream::StreamingConnectionThrottle> GetStreamingConnectionThrottle () const
		{
			return m_StreamingConnectionThrottle;
		}
		// following methods operate with default streaming destination
		void CreateStream (
			StreamRequestComplete streamRequestComplete, const i2p::data::IdentHash & dest, uint16_t port = 0);
		void CreateStream (StreamRequestComplete streamRequestComplete,
			std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port = 0);
		/// Retire only this waiter. After cancellation the completion may
		/// be omitted. An already executing completion can still deliver a
		/// stream and must release it if the caller has stopped.
		void CreateStream (StreamRequestComplete streamRequestComplete, const i2p::data::IdentHash & dest,
			uint16_t port, std::stop_token cancel);
		void CreateStream (StreamRequestComplete streamRequestComplete,
			std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port, std::stop_token cancel);
		/// Wait for stream creation; the destination executor must run.
		/// Returns nullptr on failure, timeout or if called from that
		/// executor. Executor handlers must use the callback overload instead.
		std::shared_ptr<i2p::stream::Stream> CreateStream (const i2p::data::IdentHash & dest, uint16_t port = 0);
		/// Synchronous blinded lookup with the same executor restriction.
		/// Returns nullptr rather than blocking its completion executor.
		std::shared_ptr<i2p::stream::Stream> CreateStream (
			std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port = 0);
		std::shared_ptr<i2p::stream::Stream> CreateStream (
			std::shared_ptr<const i2p::data::LeaseSet> remote, uint16_t port = 0);
		void SendPing (const i2p::data::IdentHash & to, uint16_t fromPort = 0, uint16_t toPort = 0);
		void SendPing (
			std::shared_ptr<const i2p::data::BlindedPublicKey> to, uint16_t fromPort = 0, uint16_t toPort = 0);
		void AcceptStreams (const i2p::stream::StreamingDestination::Acceptor & acceptor);
		void StopAcceptingStreams (uint16_t port = 0);
		bool IsAcceptingStreams () const;
		void AcceptOnce (const i2p::stream::StreamingDestination::Acceptor & acceptor);
		int GetStreamingAckDelay () const { return m_StreamingAckDelay; }
		int GetStreamingOutboundSpeed () const { return m_StreamingOutboundSpeed; }
		int GetStreamingInboundSpeed () const { return m_StreamingInboundSpeed; }
		int GetStreamingMaxConcurrentStreams () const { return m_StreamingMaxConcurrentStreams; }
		int GetStreamingMaxConnsPerMinute () const { return m_StreamingMaxConnsPerMinute; }
		int GetStreamingMaxConnsPerHour () const { return m_StreamingMaxConnsPerHour; }
		int GetStreamingMaxConnsPerDay () const { return m_StreamingMaxConnsPerDay; }
		int GetStreamingMaxTotalConnsPerMinute () const { return m_StreamingMaxTotalConnsPerMinute; }
		int GetStreamingMaxTotalConnsPerHour () const { return m_StreamingMaxTotalConnsPerHour; }
		int GetStreamingMaxTotalConnsPerDay () const { return m_StreamingMaxTotalConnsPerDay; }
		bool IsStreamingAnswerPings () const { return m_IsStreamingAnswerPings; }
		bool IsStreamingDontSign () const { return m_IsStreamingDontSign; }
		/// Deliver one I2CP SendMessage payload to this local destination
		/// without using a tunnel. The payload is copied before posting and
		/// the caller receives a bounded admission result; an unknown
		/// destination or missing protocol handler fails closed.
		bool DeliverLocalI2CPPayload (const uint8_t * payload, size_t len);
		/// Destination/session admission policy copied by each
		/// StreamingDestination.
		std::shared_ptr<const i2p::stream::StreamingAccessPolicy> GetStreamingAccessPolicy () const;
		i2p::stream::StreamingRejectionPolicy GetStreamingRejectionPolicy () const;
		std::pair<std::shared_ptr<const i2p::stream::StreamingAccessPolicy>, i2p::stream::StreamingRejectionPolicy>
		GetStreamingAdmissionPolicy () const;
		bool ShareEstimates () const { return m_ShareEstimates; }
		int GetStreamingMaxWindowSize () const { return m_StreamingMaxWindowSize; }
		/// Immutable ceiling for all ports on this destination.
		size_t GetStreamingMessageSize () const { return m_StreamingMessageSize; }
		int GetStreamingMaxResends () const { return m_StreamingMaxResends; }

		// datagram
		std::shared_ptr<i2p::datagram::DatagramDestination> GetDatagramDestination () const
		{
			std::lock_guard lock (m_StreamingDestinationsMutex);
			return m_IsStopped.load (std::memory_order_acquire) ? nullptr : m_DatagramDestination;
		};
		/// Returns null once shutdown closes admission. A new Start
		/// allows the first user to choose the next datagram defaults.
		/// Creating a listener never rewrites destination-wide ratchet options.
		std::shared_ptr<i2p::datagram::DatagramDestination> CreateDatagramDestination (
			bool gzip = true, i2p::datagram::DatagramVersion version = i2p::datagram::eDatagramV1);

		// implements LocalDestination
		bool Decrypt (
			const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType preferredCrypto) const override;
		std::shared_ptr<const i2p::data::IdentityEx> GetIdentity () const override
		{
			return GetPrivateKeysSnapshot ()->GetPublic ();
		}
		bool SupportsEncryptionType (i2p::data::CryptoKeyType keyType) const override;
		const uint8_t * GetEncryptionPublicKey (i2p::data::CryptoKeyType keyType) const override;

	protected:
		// GarlicDestionation
		i2p::data::CryptoKeyType GetRatchetsHighestCryptoType () const override;
		// LeaseSetDestination
		void CleanupDestination () override;
		i2p::data::CryptoKeyType GetPreferredCryptoType () const override { return m_PreferredCryptoType; }
		// I2CP
		void HandleDataMessage (
			const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from) override;
		void CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels) override;

	private:
		std::shared_ptr<ClientDestination> GetSharedFromThis ()
		{
			return std::static_pointer_cast<ClientDestination> (shared_from_this ());
		}
		[[nodiscard]] bool PersistTemporaryKeys (i2p::crypto::LocalEncryptionKey & keys);
		bool ApplyOfflineSignature (const i2p::data::PrivateKeys & keys, bool shared);
		void ApplyStreamingAdmissionOptions (const i2p::util::Mapping & params, bool reconfigure);
		std::shared_ptr<i2p::stream::StreamingDestination> RegisterStreamingDestination (
			uint16_t port, bool gzip, bool exclusive);
		void PropagateStreamingAdmissionPolicy (
			const std::shared_ptr<const i2p::stream::StreamingAccessPolicy> & accessPolicy,
			const i2p::stream::StreamingRejectionPolicy & rejectionPolicy);

		template <typename Dest>
		std::shared_ptr<i2p::stream::Stream> CreateStreamSync (const Dest & dest, uint16_t port);

	private:
		friend class I2PService;
		friend class ClientContext;
		friend struct IdleIdentityTestAccess;

		// Freeze all the keys used by one LeaseSet together. An operation
		// may finish using its snapshot after a rotation. It may never
		// attach sections from the replacement to an earlier identity.
		struct KeyGeneration
		{
			std::shared_ptr<const i2p::data::PrivateKeys> signing;
			std::map<i2p::data::CryptoKeyType, std::shared_ptr<const i2p::crypto::LocalEncryptionKey>> sections;
		};
		// A second service, a stop or a new suspension revokes earlier
		// activity, even if the same identity is still registered.
		struct Suspension { };
		using SuspensionPtr = std::shared_ptr<const Suspension>;
		SuspensionPtr GetSuspension () const
		{
			std::lock_guard refs (m_ServiceRefsMutex);
			return m_Suspension;
		}
		using SessionRun = std::shared_ptr<PublicationRun>;
		SessionRun GetSessionRun () const { return m_PublicationRun.Load (); }
		bool IsCurrentSession (const SessionRun & run) const
		{
			return !m_IsStopped.load (std::memory_order_acquire) && !IsIdling () && run == GetSessionRun ();
		}
		RequestComplete BindStreamRequest (const SessionRun & run, StreamRequestComplete complete, uint16_t port,
			std::stop_token cancel = { });
		void RestoreSharedDemandLocked ();
		struct IdleReplacement
		{
			std::shared_ptr<const KeyGeneration> previous;
			std::shared_ptr<const KeyGeneration> next;
			SuspensionPtr suspension;
			SessionRun run, nextRun;
			std::shared_ptr<IncomingGarlicQueue::Run> incoming;
			std::shared_ptr<i2p::stream::StreamingDestination> streaming, nextStreaming;
		};
		std::optional<IdleReplacement> PrepareIdleReplacement (const SuspensionPtr & suspension);
		bool CommitIdleReplacement (const IdleReplacement & replacement);
		void RetireIdleSessions (const IdleReplacement & replacement);
		i2p::util::AtomicSharedPtr<const KeyGeneration> m_Keys;
		const i2p::data::LeaseSetServiceRecords m_ServiceRecords;
		i2p::data::CryptoKeyType m_PreferredCryptoType;

		int m_StreamingAckDelay, m_StreamingOutboundSpeed, m_StreamingInboundSpeed, m_StreamingMaxConcurrentStreams,
			m_StreamingMaxConnsPerMinute, m_StreamingMaxConnsPerHour, m_StreamingMaxConnsPerDay,
			m_StreamingMaxTotalConnsPerMinute, m_StreamingMaxTotalConnsPerHour, m_StreamingMaxTotalConnsPerDay,
			m_StreamingMaxWindowSize, m_StreamingMaxResends;
		size_t m_StreamingMessageSize = i2p::stream::STREAMING_MTU_RATCHETS;
		std::shared_ptr<i2p::stream::StreamingConnectionThrottle> m_StreamingConnectionThrottle;
		bool m_IsStreamingAnswerPings, m_IsStreamingDontSign;
		bool m_ShareEstimates = false;
		std::mutex m_StreamingPolicyUpdateMutex;
		mutable std::mutex m_StreamingPolicyMutex;
		bool m_StreamingAccessListEnabled = false;
		bool m_StreamingBlackListEnabled = false;
		std::string m_StreamingAccessList;
		i2p::stream::StreamingRejectionPolicy m_StreamingRejectionPolicy;
		std::shared_ptr<const i2p::stream::StreamingAccessPolicy> m_StreamingAccessPolicy;
		// SAM creates and removes per-port streaming destinations from its
		// own control thread while the destination service thread dispatches
		// data messages. Guard the default pointer, port map and datagram
		// registration together, including first creation and stop.
		// Every caller takes a shared_ptr copy and drops the lock before
		// invoking the streaming destination, whose callbacks can re-enter
		// this class.
		mutable std::mutex m_StreamingDestinationsMutex;
		std::shared_ptr<i2p::stream::StreamingDestination> m_StreamingDestination; // default
		std::map<uint16_t, std::shared_ptr<i2p::stream::StreamingDestination>> m_StreamingDestinationsByPorts;
		// Start may run after listeners were created for a destination
		// that has not started yet. Keep the lifecycle flag separate from
		// the presence of a default listener so that case still starts
		// the LeaseSet service and every registered port once.
		bool m_StreamingStarted = false;
		bool m_StreamingStopped = false;
		std::shared_ptr<i2p::datagram::DatagramDestination> m_DatagramDestination;
		mutable std::mutex m_ServiceRefsMutex;
		int m_RefCounter; // how many clients(tunnels) use this destination
		SuspensionPtr m_Suspension;
		bool m_RetiringIdle = false, m_RestoreAfterRetirement = false;
		static std::optional<uint64_t> NextLeaseSetTimestamp (uint64_t now, uint64_t previous);
		std::mutex m_LeaseSetBuildMutex;
		uint64_t m_LastPublishedTimestamp; // guarded by m_LeaseSetMutex

		boost::asio::steady_timer m_ReadyChecker;

	public:
		// for administrative views
		std::vector<std::shared_ptr<const i2p::stream::Stream>> GetAllStreams () const;
		bool DeleteStream (uint32_t recvStreamID);
	};

	class RunnableClientDestination : private i2p::util::RunnableService, public ClientDestination
	{
	public:
		RunnableClientDestination (
			const i2p::data::PrivateKeys & keys, bool isPublic, const i2p::util::Mapping * params = nullptr);
		~RunnableClientDestination ();

		void Start () override;
		void Stop () override;
		bool IsExecutorRunning () const override { return RunnableService::IsRunning (); }
	};

}
}

#endif

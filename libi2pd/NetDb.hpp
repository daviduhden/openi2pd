/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NetDb.
 *
 * Network database: stores RouterInfo and LeaseSet entries in memory
 * and in hashed storage, validates their signatures, timestamps and
 * expiry, and selects random, closest-floodfill or peer-ordered routers
 * for tunnels. Maintains the floodfill DHT, handles DatabaseStore and
 * DatabaseLookup messages, bounds administrative snapshots, persists
 * descriptors and profiles asynchronously, and bootstraps through the
 * Reseeder.
 *
 */

#ifndef NETDB_H__
#define NETDB_H__
// this file is called NetDb.hpp to resolve conflict with libc's netdb.h
// on case insensitive fs
#include <inttypes.h>
#include <array>
#include <atomic>
#include <chrono>
#include <unordered_set>
#include <unordered_map>
#include <string>
#include <string_view>
#include <map>
#include <thread>
#include <mutex>
#include <optional>
#include <future>
#include <condition_variable>
#include <random>
#include <memory>
#include <utility>
#include <vector>
#include <functional>
#include <list>
#include <set>
#include <span>
#include <tuple>

#include "Base.h"
#include "Gzip.h"
#include "FS.h"
#include "Queue.h"
#include "I2NPProtocol.h"
#include "RouterInfo.h"
#include "LeaseSet.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "Reseed.h"
#include "NetDbRequests.h"
#include "Family.h"
#include "version.h"
#include "util.h"
#include "KadDHT.h"
#include "IdentMetrics.h"
#include "Timestamp.h"
#include "BlindCache.h"

namespace i2p
{
namespace data
{
	const int NETDB_MIN_ROUTERS = 90;
	const int NETDB_MIN_FLOODFILLS = 5;
	const int NETDB_MIN_TRANSPORTS = 10; // otherwise assume offline
	const int NETDB_NUM_FLOODFILLS_THRESHOLD = 2000;
	const int NETDB_TUNNEL_CREATION_RATE_THRESHOLD = 10; // in %
	const int NETDB_CHECK_FOR_EXPIRATION_UPTIME = 600; // 10 minutes, in seconds
	const int NETDB_FLOODFILL_EXPIRATION_TIMEOUT = 60 * 60; // 1 hour, in seconds
	const int NETDB_MIN_EXPIRATION_TIMEOUT = 90 * 60; // 1.5 hours
	const int NETDB_MAX_EXPIRATION_TIMEOUT = 27 * 60 * 60; // 27 hours
	const int NETDB_MAX_OFFLINE_EXPIRATION_TIMEOUT = 180; // in days
	const int NETDB_EXPIRATION_TIMEOUT_THRESHOLD = 2 * 60; // 2 minutes
	const int NETDB_MIN_HIGHBANDWIDTH_VERSION = MAKE_VERSION_NUMBER (0, 9, 62); // 0.9.62
	const int NETDB_MIN_FLOODFILL_VERSION = MAKE_VERSION_NUMBER (0, 9, 62); // 0.9.62
	const int NETDB_MIN_SHORT_TUNNEL_BUILD_VERSION = MAKE_VERSION_NUMBER (0, 9, 51); // 0.9.51
	const int NETDB_MIN_PEER_TEST_VERSION = MAKE_VERSION_NUMBER (0, 9, 62); // 0.9.62
	const int NETDB_MIN_STORE_TARGET_VERSION = MAKE_VERSION_NUMBER (0, 9, 62); // 0.9.62
	const int NETDB_MIN_ALLOWED_VERSION = MAKE_VERSION_NUMBER (0, 9, 57); // 0.9.57 (Debian 12 compatibility)
	const size_t NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES = 16;
	// Java HandleDatabaseLookupMessageJob.MAX_ROUTERS_RETURNED. A search
	// reply carries at most three referrals; the larger value above is
	// only the incoming-reply retention and exploratory-queue bound.
	const size_t NETDB_LOOKUP_MAX_ROUTERS_RETURNED = 3;
	const size_t NETDB_MAX_EXPLORATORY_SELECTION_SIZE = 500;
	const int NETDB_EXPLORATORY_SELECTION_UPDATE_INTERVAL = 82; // in seconds. for floodfill
	const int NETDB_NEXT_DAY_ROUTER_INFO_THRESHOLD = 45; // in minutes
	const int NETDB_NEXT_DAY_LEASESET_THRESHOLD = 10; // in minutes
	const int NETDB_MIN_PERSIST_INTERVAL = 15; // 15 secs in seconds
	const int NETDB_MAX_PERSIST_INTERVAL = 7200; // 2 hours in seconds
	// Coalesced blind-cache persistence tick on the netDb thread.
	constexpr uint64_t NETDB_BLIND_CACHE_PERSIST_INTERVAL_MS = 1000;
	// Java LookupThrottler: a floodfill serves more lookups than an
	// ordinary router. Both limits share the same 120-second
	// per-reply-tunnel window.
	const uint32_t NETDB_LOOKUP_THROTTLE_FLOODFILL = 14;
	const uint32_t NETDB_LOOKUP_THROTTLE_NON_FLOODFILL = 3;
	// Hard caps for entries that need local work. The queue admission cap
	// keeps a burst of DatabaseStore/DatabaseLookup messages from growing
	// the netDb backlog without bound; the store caps bound the in-memory
	// RouterInfo map for new, unsolicited entries (an update of an
	// existing key is always allowed, and the reseed insert path bypasses
	// the store cap).
	const size_t NETDB_MAX_QUEUED_MESSAGES = 1024;
	// DatabaseLookup cannot consume the tail reserved for stores.
	constexpr size_t NETDB_LOOKUP_QUEUE_LIMIT = NETDB_MAX_QUEUED_MESSAGES - 64;
	constexpr std::chrono::milliseconds NETDB_DISCOVERY_LAG { 100 };
	const size_t NETDB_MAX_ROUTER_INFOS = 1000;
	const size_t NETDB_MAX_ROUTER_INFOS_FLOODFILL = 4000;
	// Java ExpireLeasesJob limits. A floodfill keeps a larger remote
	// LeaseSet cache than an ordinary router. Capacity is enforced on
	// insertion after purging expired entries and evicting the oldest.
	const size_t NETDB_MAX_LEASESETS_FLOODFILL = 1250;
	const size_t NETDB_MAX_LEASESETS = 750;
	// Main netDb LeaseSet pending-lookup table bound. A leaf table
	// owned by NetDb; expiry and capacity fail closed without replacing
	// an active registration.
	constexpr size_t MAX_NUM_PENDING_LEASESET_LOOKUPS = 4096;

	constexpr size_t LeaseSetCacheLimit (bool floodfill) noexcept
	{
		return floodfill ? NETDB_MAX_LEASESETS_FLOODFILL : NETDB_MAX_LEASESETS;
	}

	// Java validate() applies its short-freshness predicates only after an
	// hour of uptime, when the local clock and peer view can be trusted.
	const uint32_t NETDB_JAVA_UP_LONG_ENOUGH = 60 * 60; // in seconds

	/// One clock and population sample for a selection pass. These
	/// checks neither fetch profiles nor mutate the retained entries.
	struct RouterInfoUsePolicy
	{
		uint64_t nowMs;
		uint32_t uptime;
		size_t population;
		bool floodfill;
		/// Validate age, including the no-address storage grace.
		bool IsCurrent (const RouterInfo & router) const;
		/// A grace-period entry still needs a usable transport.
		bool CanSelect (const RouterInfo & router) const;
		/// Refresh near expiry or after two hours at the latest.
		bool NeedsRefresh (const RouterInfo & router) const;

	private:
		uint64_t LifetimeMs (const RouterInfo & router) const;
	};

	/// Store/lookup target kind from Java StoreJob.shouldStoreTo and
	/// FloodfillNetworkDatabaseFacade.shouldFloodTo. EncryptedLeaseSet2
	/// also represents a RedDSA-signed LeaseSet2 target gate.
	enum class StoreTargetKind : uint8_t
	{
		RouterInfo = 0,
		LeaseSet2,
		EncryptedLeaseSet2
	};

	/// True when a floodfill may receive this kind of DatabaseStore or
	/// DatabaseLookup. Mirrors StoreJob.shouldStoreTo(target) followed by
	/// the shouldStoreEncLS2To target gate for encrypted/RedDSA LS2:
	/// version >= 0.9.62, non-DSA signing key, and a crypto key type in
	/// LeaseSetKeys.SET_BOTH (USE_ECIES_FF is enabled in Java 2.14.1).
	bool IsUsableStoreTarget (const RouterInfo & router, StoreTargetKind kind);

	/// Drop weight out of 128 for new, verified publications only.
	/// Occupancy is sampled before entering the store critical
	/// section. The authoritative hard cap is enforced separately.
	constexpr uint32_t RouterStoreDropWeight (size_t count, bool floodfill, uint64_t ageMs) noexcept
	{
		const auto cap = floodfill ? NETDB_MAX_ROUTER_INFOS_FLOODFILL : NETDB_MAX_ROUTER_INFOS;
		const auto start = cap * 3 / 4;
		if (ageMs <= 600000 || count <= start || count >= cap) return 0;
		const size_t peak = ageMs >= 1800000 ? 96 : 48;
		return static_cast<uint32_t> (1 + (count - start) * (peak - 1) / (cap - start));
	}

	/// Optional retirement of otherwise valid entries. The
	/// admission cap is also the lower bound for this sweep.
	struct RouterExpiryPressure
	{
		size_t remaining;
		bool floodfill;
		uint64_t nowMs;

		/// ExpireRoutersJob probability in units of 1/128.
		constexpr uint32_t Weight () const noexcept
		{
			const auto limit = floodfill ? NETDB_MAX_ROUTER_INFOS_FLOODFILL : NETDB_MAX_ROUTER_INFOS;
			if (remaining <= limit || remaining <= NETDB_MIN_ROUTERS) return 0;
			if (remaining >= 2 * limit) return 115;
			const auto scaled = static_cast<uint32_t> ((remaining - limit) * 128 / limit);
			return scaled < 10 ? 10 : (scaled > 115 ? 115 : scaled);
		}

		/// The U capability is distinct from local failure.
		constexpr bool OldEnough (uint64_t published, bool introduced) const noexcept
		{
			return published && nowMs > published && nowMs - published > (introduced ? 12 : 30) * 60000ULL;
		}

		/// Protect the same rollover window used for flooding.
		constexpr bool NearMidnight () const noexcept
		{
			return 1440 - nowMs / 60000 % 1440 < NETDB_NEXT_DAY_ROUTER_INFO_THRESHOLD;
		}

		/// Preserve the native seven-bit neighborhood.
		constexpr bool Selected (uint32_t draw, uint8_t today, uint8_t tomorrow) const noexcept
		{
			return draw < Weight () && (!floodfill || (today >= 2 && (!NearMidnight () || tomorrow >= 2)));
		}
	};

	/// Bounded local evidence for automatic promotion only.
	/// Serialize all access. No sample changes router time.
	class FloodfillHealth
	{
	public:
		enum class Clock
		{
			Unknown,
			Healthy,
			Skewed
		};
		enum class Signal : uint8_t
		{
			NotSampled,
			WaitingClock,
			Skewed,
			WaitingTransit,
			Ready
		};

		/// One vote per authenticated identity for 15 minutes.
		void Observe (const IdentHash & peer, int64_t delta, uint64_t now);
		/// Check recent peer consensus and both slew endpoints.
		Clock CheckClock (const i2p::util::ClockStatus & clock, uint64_t nowMs);
		/// Only counter increases within this generation count.
		bool CheckTransit (uint64_t total, uint64_t now);

	private:
		struct Sample
		{
			IdentHash peer;
			uint64_t time;
			int band;
		};
		std::array<std::optional<Sample>, 3> m_Samples { };
		std::optional<uint64_t> m_Total, m_LastTransit;
	};

	/// Inputs to the opt-in floodfill monitor. Time is monotonic,
	/// bandwidth is shared KiB/s and peers are established sessions.
	struct FloodfillConditions
	{
		uint32_t uptime;
		uint64_t sharedKiB;
		size_t peers;
		int floodfills;
		bool reachable, lowLoad, accepting, hidden;
		FloodfillHealth::Clock clock;
		bool recentTransit;

		/// Additional promotion gates only. Missing traffic or
		/// sparse clock observations do not revoke an active role.
		constexpr FloodfillHealth::Signal Health () const noexcept
		{
			using Signal = FloodfillHealth::Signal;
			if (clock == FloodfillHealth::Clock::Skewed) return Signal::Skewed;
			if (clock == FloodfillHealth::Clock::Unknown) return Signal::WaitingClock;
			return recentTransit ? Signal::Ready : Signal::WaitingTransit;
		}

		/// Loss of eligibility overrides the change cooldown.
		/// Use separate entry and exit levels for the bounded DHT.
		constexpr bool ShouldParticipate (bool active, uint64_t now, uint64_t changed) const noexcept
		{
			if (hidden || !accepting || !reachable || !lowLoad || uptime < 7200 || sharedKiB < 128 || peers < 12)
				return false;
			const auto health = Health ();
			if (health == FloodfillHealth::Signal::Skewed || (!active && health != FloodfillHealth::Signal::Ready))
				return false;
			if (changed && (now < changed || now - changed < 21600)) return active;
			return active ? floodfills <= 200 : floodfills < 100;
		}
	};

	/// Bounded, identity-free sample for administrative clients.
	struct RouterAgeStatus
	{
		size_t sampled = 0, expired = 0, refreshDue = 0;
		uint64_t oldestMs = 0;
		uint64_t rejectedCapacity = 0, rejectedPressure = 0, rejectedRandom = 0;
		uint64_t refreshSkipped = 0;
		size_t lookupHistory = 0;
		uint64_t lookupSuppressed = 0;
		uint64_t pressureEvictions = 0;
	};

	/// Aggregate LeaseSet cache counters for bounded admission. No keys
	/// or destinations are exposed.
	struct LeaseSetCacheStatus
	{
		size_t depth = 0;
		size_t capacity = 0;
		uint64_t evictions = 0;
		uint64_t expired = 0;
	};

	/// Bound one netDb worker message batch so continuous traffic cannot
	/// starve maintenance. The caller keeps unprocessed messages in its
	/// own FIFO and resumes them on the next pass. A pass always admits
	/// at least one message so progress is guaranteed even after a long
	/// interval between passes.
	class NetDbMessageBatch
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr size_t MAX_MESSAGES = 64;
		static constexpr std::chrono::milliseconds MAX_DURATION { 20 };

		explicit NetDbMessageBatch (Clock::time_point start = Clock::now ()) noexcept
			: m_Start (start)
		{
		}
		bool CanContinue (Clock::time_point now = Clock::now ()) const noexcept
		{
			return m_Count < MAX_MESSAGES && (m_Count == 0 || now - m_Start < MAX_DURATION);
		}
		void Record () noexcept { ++m_Count; }
		size_t Count () const noexcept { return m_Count; }

	private:
		Clock::time_point m_Start;
		size_t m_Count = 0;
	};

	/* function for visiting a leaseset stored in a floodfill */
	typedef std::function<void (const IdentHash, std::shared_ptr<LeaseSet>)> LeaseSetVisitor;

	/* function for visiting a router info we have locally */
	typedef std::function<void (std::shared_ptr<const i2p::data::RouterInfo>)> RouterInfoVisitor;

	/*
	 * function for visiting a router info and determining if we want to
	 * use it
	 */
	typedef std::function<bool (std::shared_ptr<const i2p::data::RouterInfo>)> RouterInfoFilter;

	/*
	 * Decoded DatabaseLookup reply-key block (I2NP DatabaseLookup, bit
	 * 1/bit 4).
	 *
	 * The block starts after the excluded-peer hashes. `mode == None`
	 * means no key block is present. `tag` holds 32 bytes for ElGamal/AES
	 * and 8 bytes for ECIES; the remaining bytes are zero. 0x12
	 * (proposal 154) carries only a 32-byte X25519 public key in `key`
	 * and no tag count; its reply KDF is unspecified, so it is parsed for
	 * wire compatibility but cannot enable an encrypted reply.
	 */
	struct DatabaseLookupReplyKey
	{
		enum class Mode : uint8_t
		{
			None = 0,
			ElGamalAES, // 0x02
			ECIESAEAD, // 0x10
			ECIESDerivedKey // 0x12, parse-only
		};

		Mode mode = Mode::None;
		std::array<uint8_t, 32> key { };
		std::array<uint8_t, 32> tag { };
	};

	/*
	 * Validate and decode the complete DatabaseLookup reply-key wire
	 * block, including the parse-only 0x12 public-key form from Java
	 * 2.14.1 DatabaseLookupMessage.readMessage(). Returns false for a
	 * missing/truncated block, an invalid tag count, or truncated tags.
	 * The caller must still use CanEncryptDatabaseLookupReply() before
	 * selecting a reply envelope; this parser never enables cleartext.
	 */
	bool ParseDatabaseLookupReplyKeyBlock (
		const uint8_t * block, size_t len, uint8_t flags, DatabaseLookupReplyKey & replyKey);

	/*
	 * Encryptable reply-key parser. Rejects the parse-only 0x12 derived
	 * mode (Java 2.14.1 has no sender/KDF and would answer in cleartext)
	 * and leaves `replyKey.mode == None`. This function never selects a
	 * cleartext fallback. It is public so the wire bounds can be
	 * regression-tested without starting the netDb thread.
	 */
	bool ParseDatabaseLookupReplyKey (
		const uint8_t * block, size_t len, uint8_t flags, DatabaseLookupReplyKey & replyKey);

	/*
	 * Validate and decode the DatabaseLookup excluded-peer list.
	 *
	 * Java DatabaseLookupMessage.counts peers before allocating and
	 * rejects counts above DATABASE_LOOKUP_MAX_NUM_PEERS (512) or a
	 * truncated hash list. Rejection never partially resets or fills
	 * `peers`; a successful decode replaces it, including clearing it
	 * for a zero count. Bound remains 512 hashes (16 KiB).
	 */
	bool ParseDatabaseLookupExcludedPeers (const uint8_t * block, size_t len, uint16_t count,
		std::unordered_set<IdentHash> * peers = nullptr);

	/// Match both reply bits to the parsed mode. 0x12 is wire-parseable
	/// but has no specified derived KDF/sender, so it cannot encrypt a
	/// reply. Even a previously populated key cannot enable it.
	inline bool CanEncryptDatabaseLookupReply (uint8_t flags, const DatabaseLookupReplyKey & replyKey)
	{
		using Mode = DatabaseLookupReplyKey::Mode;
		switch (flags & (DATABASE_LOOKUP_ENCRYPTION_FLAG | DATABASE_LOOKUP_RATCHET_FLAG))
		{
		case 0: return replyKey.mode == Mode::None;
		case DATABASE_LOOKUP_ENCRYPTION_FLAG: return replyKey.mode == Mode::ElGamalAES;
		case DATABASE_LOOKUP_RATCHET_FLAG: return replyKey.mode == Mode::ECIESAEAD;
		case DATABASE_LOOKUP_ENCRYPTION_FLAG | DATABASE_LOOKUP_RATCHET_FLAG: return false;
		default: return false;
		}
	}

	/*
	 * Java LeaseSet.isCurrent(Router.CLOCK_FUDGE_FACTOR): a stored
	 * LeaseSet remains usable through the 60-second clock fudge after its
	 * authoritative expiration. LS1 objects already include
	 * LEASE_ENDDATE_THRESHOLD in GetExpirationTime(), so remove that
	 * local margin before applying the Java window. Type 7 (Meta) uses
	 * the canonical latest-entry expiration set by the parser.
	 */
	bool IsLeaseSetCurrentForNetDb (const LeaseSet & leaseSet, uint64_t nowMs);

	/*
	 * Java HandleFloodfillDatabaseStoreMessageJob.sendAck and
	 * HandleFloodfillDatabaseLookupMessageJob.sendClosest return our
	 * RouterInfo as a go-away only from a non-floodfill. A store ack for
	 * our own router hash never includes a second copy of our RouterInfo.
	 */
	inline bool ShouldSendStoreGoAway (
		bool floodfillEnabled, const IdentHash & storedKey, const IdentHash & localHash) noexcept
	{
		return !floodfillEnabled && storedKey != localHash;
	}

	inline bool ShouldSendLookupGoAway (bool floodfillEnabled) noexcept
	{
		return !floodfillEnabled;
	}

	/// Plain direct messages and cloves of a directly received garlic can
	/// identify the established sender. Tunnel delivery cannot grant this
	/// authority.
	bool MatchesDirectDatabasePeer (const I2NPMessage & msg, const IdentHash & peer);

	/// Ordinary routers answer direct lookups only to the same peer.
	/// A nonzero reply tunnel names a gateway, independent of the
	/// immediate transport. Call after decoding the delivery prefix.
	bool IsDatabaseLookupReplyRouteAllowed (
		const I2NPMessage & msg, const IdentHash & peer, uint32_t replyTunnelID, bool floodfill);

	/*
	 * Java 2.14.1 HandleDatabaseLookupMessageJob answers our own
	 * RouterInfo unconditionally and any fresh cached RouterInfo within
	 * its one-hour EXPIRE_DELAY, independent of local or requested
	 * floodfill capability. The caller still checks hidden mode,
	 * reachability, lookup throttle and the authenticated reply route,
	 * so ordinary routers do not amplify unsolicited direct requests.
	 */
	inline bool ShouldAnswerCachedRouterInfo (bool floodfillEnabled, bool isSelf, bool requestedFloodfill,
		uint64_t timestampMs, uint64_t maxAgeMs, uint64_t nowMs) noexcept
	{
		if (isSelf) return true;
		(void) floodfillEnabled;
		(void) requestedFloodfill;
		return timestampMs >= nowMs || nowMs - timestampMs <= maxAgeMs;
	}

	/*
	 * Delivery path of a DatabaseStore/DatabaseLookup.
	 *
	 * Java's InboundMessageDistributor treats a message that crossed an
	 * I2NP tunnel differently from one received directly from a peer. A
	 * garlic delivered directly (HandleGarlicMessageJob) counts as direct;
	 * a clove of a tunnel-delivered garlic does not.
	 */
	enum class DatabaseStoreOrigin : uint8_t
	{
		Direct = 0, // direct transport, not inside garlic
		DirectGarlic, // clove of a garlic received directly from a peer
		Tunnel // I2NP tunnel, directly or via a tunnel-delivered garlic
	};

	inline DatabaseStoreOrigin GetDatabaseStoreOrigin (const I2NPMessage & msg)
	{
		if (msg.fromTunnel || msg.from) return DatabaseStoreOrigin::Tunnel;
		return msg.fromClove ? DatabaseStoreOrigin::DirectGarlic : DatabaseStoreOrigin::Direct;
	}

	/// Corrections require the original data-phase message.
	/// A clove cannot identify a directly connected requester.
	inline bool CanCorrectFloodfill (const I2NPMessage & msg)
	{
		return !msg.IsTunnelOrigin () && !msg.fromClove && !msg.immediateTransport.expired ();
	}

	inline bool IsDirectDatabaseStoreOrigin (DatabaseStoreOrigin origin)
	{
		return origin != DatabaseStoreOrigin::Tunnel;
	}

	/*
	 * Java InboundMessageDistributor/HandleDatabaseStoreMessageJob: only a
	 * direct store may carry a reply token and be acknowledged/relayed. A
	 * tunnel-origin store still keeps its entry, but the token, reply
	 * tunnel and gateway are cleared, no DeliveryStatus is sent and
	 * nothing is flooded, so a last hop cannot reflect a DeliveryStatus to
	 * an arbitrary reply hash/tunnel.
	 */
	inline bool KeepsDatabaseStoreReplyToken (DatabaseStoreOrigin origin, uint32_t replyToken)
	{
		return IsDirectDatabaseStoreOrigin (origin) && replyToken != 0;
	}

	// Java InboundMessageDistributor stores a tunnel-delivered
	// DatabaseStore after clearing its reply fields; only the
	// acknowledgement depends on the origin. Keep this explicit so a
	// future change cannot reintroduce the old "drop every tunnel store"
	// rule, which broke LeaseSet publication and floodfill propagation.
	inline bool AcceptsUnsolicitedDatabaseStore (DatabaseStoreOrigin /* origin */)
	{
		return true;
	}

	/// Explicit RouterInfo store provenance used by adaptive admission.
	/// Java marks a store receivedAsPublished when it is not matched to a
	/// pending lookup, independent of a wire reply token or delivery path.
	enum class RouterInfoStoreSource : uint8_t
	{
		Ordinary = 0, // non-DatabaseStore internal callers keep old bypass
		UnsolicitedPublication,
		LookupReply,
		Update,
		Reseed
	};

	inline constexpr RouterInfoStoreSource ClassifyRouterInfoDatabaseStoreSource (
		DatabaseStoreOrigin origin, uint32_t wireReplyToken, bool matchedLookupReply) noexcept
	{
		(void)origin;
		(void)wireReplyToken;
		return matchedLookupReply ? RouterInfoStoreSource::LookupReply : RouterInfoStoreSource::UnsolicitedPublication;
	}

	inline constexpr RouterInfoStoreSource ResolveRouterInfoStoreSource (
		RouterInfoStoreSource source, bool hasExisting) noexcept
	{
		if (source == RouterInfoStoreSource::Reseed || source == RouterInfoStoreSource::Ordinary) return source;
		if (hasExisting) return RouterInfoStoreSource::Update;
		return source == RouterInfoStoreSource::LookupReply ? RouterInfoStoreSource::LookupReply
															: RouterInfoStoreSource::UnsolicitedPublication;
	}

	/*
	 * Java PeerState.gotRI/PeerState2.gotRI admission for the
	 * request-flood bit: only a floodfill forwards a received RouterInfo,
	 * and never for an operator-blocked or runtime-banned key. The per-key
	 * FloodThrottler is charged afterwards by
	 * NetDb::ShouldThrottleFlood().
	 */
	bool IsRouterInfoFloodAdmitted (bool floodfillEnabled, const IdentHash & ident);

	/*
	 * Classification of a file found under the netDb hashed storage root.
	 */
	enum class RouterInfoFileKind : uint8_t
	{
		Load = 0, // exact routerInfo-<base64 identity hash>.dat
		Staging, // interrupted atomic write (routerInfo-*.dat.tmp-<pid>-<seq>)
		Foreign // not written by this storage; left untouched
	};

	/*
	 * Classify a netDb storage path and, for Load, return the expected
	 * base64 identity hash. A cached RouterInfo is only accepted when its
	 * file name still matches the identity hash of the parsed descriptor.
	 */
	RouterInfoFileKind ClassifyRouterInfoFile (const std::string & path, std::string & identBase64);

	/// Owns the router and LeaseSet stores, lookup admission and reseed
	/// job. Container locks protect membership; returned shared pointers
	/// keep entries alive after a lock is released and are not a frozen
	/// database transaction.
	/// @see https://i2p.net/en/docs/specs/i2np/
	class NetDb
	{
	public:
		NetDb ();
		~NetDb ();

		bool Start ();
		void Stop ();

		std::shared_ptr<const RouterInfo> AddRouterInfo (const uint8_t * buf, int len);
		// The updated flag lets a transport distinguish a newly accepted or
		// replaced RouterInfo from a stale replay before requesting a flood.
		std::shared_ptr<const RouterInfo> AddRouterInfo (const uint8_t * buf, int len, bool & updated);
		bool AddRouterInfo (const IdentHash & ident, const uint8_t * buf, int len);
		// Forward an already validated RouterInfo through the bounded
		// closest-floodfill selection. Used by the SSU2 request-flood flag;
		// the netDb remains the owner of the actual flood routing.
		bool FloodRouterInfo (std::shared_ptr<const RouterInfo> router);
		// Transport-initiated flood (NTCP2/SSU2 request-flood bit). Applies
		// the Java floodfill/shouldThrottleFlood admission before flooding;
		// returns false when the request was refused (not a floodfill, banned
		// key, or throttled). The DatabaseStore path keeps its own
		// accounting.
		bool FloodRouterInfoConditional (std::shared_ptr<const RouterInfo> router);
		bool AddLeaseSet (const IdentHash & ident, const uint8_t * buf, int len);
		// Explicit receipt overload. The default overload uses the
		// unsolicited main-cache receipt (RAP=true, RAR=false). A valid
		// duplicate or older candidate merges receipt flags into the
		// stored network entry and still returns false. A local decrypted
		// derivative never inherits an LS1 receipt. Validation runs before
		// any receipt merge (security deviation from Java's merge-first
		// order).
		bool AddLeaseSet (const IdentHash & ident, const uint8_t * buf, int len, const LeaseSetReceipt & receipt);
		/// Store a LeaseSet2 from an untrusted DatabaseStore. The entry is
		/// accepted only while updates are open, with one of the three known
		/// store types, a valid signature and a store key that matches
		/// `ident` (the destination hash, or the blinded destination for an
		/// encrypted set). An encrypted LS2 is additionally bounded by its
		/// outer published/expiry window because a floodfill cannot read the
		/// inner set.
		/// @return True only for a newly installed entry. Acknowledgment
		/// policy is independent of store acceptance and flooding.
		bool AddLeaseSet2 (const IdentHash & ident, const uint8_t * buf, int len, uint8_t storeType);
		// Explicit receipt overload. The default overload uses the
		// unsolicited main-cache receipt. Encrypted LS2 installs the
		// outer entry with `receipt` and any decrypted inner entry with
		// the default all-false receipt when capacity allows. A valid
		// duplicate or older network entry merges receipt flags without
		// changing pointer, order or expiry. A locally decrypted inner
		// requires an exact signed match to acquire a network receipt.
		bool AddLeaseSet2 (
			const IdentHash & ident, const uint8_t * buf, int len, uint8_t storeType, const LeaseSetReceipt & receipt);
		/// Main-netDb pending LeaseSet lookup table. The table is one
		/// bounded leaf with its own mutex; that mutex never nests with
		/// other NetDb locks, validation or store work. Generations are
		/// monotonic, never zero and fail closed at exhaustion. Stop
		/// clears entries while preserving the generation counter.
		/// Begin purges expired entries before the capacity check. A
		/// duplicate active key, expired deadline or full table returns
		/// nullopt without changing active state. Get reports an active
		/// generation before its deadline and never mutates. Complete
		/// and Cancel remove only the exact active generation before
		/// its deadline; stale replays cannot retire a successor.
		/// Deadline equality is expired. No callback runs under lock.
		std::optional<uint64_t> BeginPendingLeaseSetLookup (
			const IdentHash & ident, std::chrono::steady_clock::time_point deadline);
		std::optional<uint64_t> GetPendingLeaseSetLookupGeneration (const IdentHash & ident,
			std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now ()) const;
		bool CompletePendingLeaseSetLookup (const IdentHash & ident, uint64_t generation,
			std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now ());
		bool CancelPendingLeaseSetLookup (const IdentHash & ident, uint64_t generation);
		size_t ExpirePendingLeaseSetLookups (
			std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now ());
		/// Look up a router by identity hash.
		/// @return A snapshot under shared ownership, or null when
		///         absent or expired. Fresh entries without addresses
		///         are available for identity checks, not selection.
		///         The object may be replaced by a later
		///         AddRouterInfo, so callers must keep the pointer for as
		///         long as they use it and must not treat it as a stable view
		///         of the map.
		std::shared_ptr<RouterInfo> FindRouter (const IdentHash & ident) const;
		/// Capture without holding any netDb map mutex.
		RouterInfoUsePolicy GetRouterUsePolicy () const;
		/// Inspect at most the ordinary floodfill store cap.
		RouterAgeStatus GetRouterAgeStatus () const;
		/// The startup policy is independent of the effective role.
		bool IsAutomaticFloodfill () const { return m_AutomaticFloodfill.load (std::memory_order_relaxed); }
		/// Record a peer observation in memory only. Call after
		/// validated outbound SSU2 establishment. Thread-safe.
		void ObserveFloodfillClock (const IdentHash & peer, int64_t delta);
		/// Last automatic clock and transit check. No peer data.
		FloodfillHealth::Signal GetFloodfillHealth () const { return m_HealthSignal.load (std::memory_order_relaxed); }
		/// Look up a destination's LeaseSet.
		/// @return A shared pointer to the currently cached object,
		///         or null. A later store normally installs a freshly
		///         validated object rather than mutating this one, but
		///         locally built LeaseSets do update in place, so the pointer
		///         must not be treated as an immutable snapshot of the cache.
		std::shared_ptr<LeaseSet> FindLeaseSet (const IdentHash & destination) const;
		/// Return the receipt metadata copied under the cache lock, or
		/// null when no cached LeaseSet exists for @a destination.
		std::optional<LeaseSetReceipt> GetLeaseSetReceipt (const IdentHash & destination) const;
		/// Count cached entries currently acceptable as published.
		/// GetNumLeaseSets() remains the raw cache depth; RouterContext
		/// leasesets still reports that raw depth until its separate
		/// parity update.
		size_t GetNumPublishedLeaseSets () const;
		/// Bounded, memory-only blind-data helpers shared by the router
		/// and client layers. Each operation lazily rolls the reverse
		/// index to the current UTC day and prunes expired entries
		/// without taking another netDb container lock. Crypto and
		/// derivation run outside the cache lock; no secret or operand
		/// is logged.
		bool AddBlindingInfo (const BlindCacheUpdate & update);
		std::optional<BlindCacheEntry> FindBlindingInfoBySigningKey (
			SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey) const;
		std::optional<BlindCacheEntry> FindBlindingInfoByDestinationHash (const IdentHash & destinationHash) const;
		std::optional<BlindCacheEntry> FindBlindingInfoByBlindedStoreHash (const IdentHash & storeHash) const;
		bool SetBlindedDestination (std::shared_ptr<const IdentityEx> destination, bool createIfMissing = false,
			uint64_t date = 0, uint64_t expiration = 0);
		bool RemoveBlindingInfo (SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey);
		size_t GetBlindingInfoCount () const;
		void ClearBlindingInfos ();
		/// Look up the profile attached to a stored router.
		/// @return Null when the router is unknown or profiles are disabled.
		/// @warning This uses RouterInfo::GetProfile(), which may
		///          create and load a profile from disk; callers already
		///          holding a netDb container lock must use
		///          RouterInfo::GetProfileIfExists() instead.
		std::shared_ptr<RouterProfile> FindRouterProfile (const IdentHash & ident) const;

		void RequestDestination (const IdentHash & destination,
			RequestedDestination::RequestComplete requestComplete = nullptr, bool direct = true);

		std::shared_ptr<const RouterInfo> GetRandomRouter () const;
		/// Pick a random router usable next to `compatibleWith`. The
		/// candidate must be ECIES, at least the minimum accepted version,
		/// not hidden, not a high-congestion peer for a client tunnel, and
		/// not the same family/subnet when reserved-range checking is
		/// enabled.
		/// @param compatibleWith Local or previous-hop
		///                       router the candidate has to interoperate
		///                       with; its transport mask is the filter
		///                       anchor.
		/// @param reverse Inbound direction: require the
		///                candidate to reach us rather than the other way
		///                round (and, for an endpoint, a published IPv4
		///                address).
		/// @param endpoint Candidate must belong to the last-hop ordering
		///                 group when peer ordering is active.
		/// @param clientTunnel Selects the client-tunnel
		///                     congestion policy and may add the
		///                     precise-build-rate "is real" profile check.
		/// @param peerOrdering Per-lookup ordering state
		///                     used to keep first and last hops in different
		///                     groups; optional and borrowed for the call.
		/// @warning Selection filters run under the RouterInfo container lock
		///          and must use the non-creating profile lookup.
		std::shared_ptr<const RouterInfo> GetRandomRouter (std::shared_ptr<const RouterInfo> compatibleWith,
			bool reverse, bool endpoint, bool clientTunnel, PeerOrdering * peerOrdering = nullptr) const;
		std::shared_ptr<const RouterInfo> GetHighBandwidthRandomRouter (
			std::shared_ptr<const RouterInfo> compatibleWith, bool reverse, bool endpoint,
			PeerOrdering * peerOrdering = nullptr) const;
		std::shared_ptr<const RouterInfo> GetRandomSSU2PeerTestRouter (
			bool v4, const std::unordered_set<IdentHash> & excluded) const;
		std::shared_ptr<const RouterInfo> GetRandomSSU2Introducer (
			bool v4, const std::unordered_set<IdentHash> & excluded) const;
		std::shared_ptr<const RouterInfo> GetClosestFloodfill (const IdentHash & destination,
			const std::unordered_set<IdentHash> & excluded, bool nextDay = false,
			StoreTargetKind kind = StoreTargetKind::RouterInfo) const;
		/// Empty @a targetKind preserves the unfiltered DLM neighbor
		/// list; the default filters RouterInfo store/lookup targets.
		std::vector<IdentHash> GetClosestFloodfills (const IdentHash & destination, size_t num,
			std::unordered_set<IdentHash> & excluded, bool closeThanUsOnly = false,
			std::optional<StoreTargetKind> targetKind = StoreTargetKind::RouterInfo) const;
		std::vector<IdentHash> GetExploratoryNonFloodfill (
			const IdentHash & destination, size_t num, const std::unordered_set<IdentHash> & excluded);
		std::shared_ptr<const RouterInfo> GetRandomRouterInFamily (FamilyID fam) const;
		void SetUnreachable (const IdentHash & ident, bool unreachable);
		void ExcludeReachableTransports (const IdentHash & ident, RouterInfo::CompatibleTransports transports);

		/// Submit a message to the bounded worker queue. Null messages,
		/// requests after admission closes, excess or delayed lookups
		/// and messages over the cap are dropped. The shared pointer
		/// keeps an admitted message alive until it is handled.
		void PostI2NPMsg (std::shared_ptr<const I2NPMessage> msg);
		void PostDatabaseSearchReplyMsg (std::shared_ptr<const I2NPMessage> msg); // to NetdbReq thread

		/// Startup progress is separate from administrative reseeds.
		/// Degraded allows ordinary discovery on a partial cache.
		enum class BootstrapPhase : uint8_t
		{
			Idle,
			Loading,
			Fetching,
			Ready,
			Degraded,
			Stopped
		};
		BootstrapPhase GetBootstrapPhase () const { return m_Bootstrap.load (std::memory_order_acquire); }
		bool IsBootstrapping () const
		{
			const auto phase = GetBootstrapPhase ();
			return phase == BootstrapPhase::Loading || phase == BootstrapPhase::Fetching;
		}
		/// Queue the startup import without waiting for network I/O.
		/// A running import is shared. Stop cancels and joins it.
		void Reseed ();
		// Non-blocking reseed request for administrative callers (TUI,
		// Android, I2PControl). Returns false when reseed is disabled or when
		// a job is already running; the caller is never blocked. The owned
		// job is cancelled and joined by Stop().
		bool RequestReseed ();
		/// True after an inactivity recovery job started this run.
		bool HasRequestedDowntimeReseed () const { return m_DowntimeRequested.load (); }
		/// Submit one manual SU3 source. Admission uses the same
		/// single-flight worker and shutdown fence as network reseed.
		bool RequestLocalReseed (ReseedSource source, std::string document = { });
		/// Cancel only the named running request before first delivery.
		/// Success closes admission without waiting for worker exit.
		bool CancelReseed (std::string_view request);
		// Bounded, non-secret administrative view. Never waits for the job.
		ReseedState GetReseedState () const;
		/// Copy the last reseed job's public anchor inventory.
		TrustInventory GetReseedTrust () const;
		/// Bind a single process owner before Start. A new job
		/// inherits this owner until Stop joins and retires it.
		/// Null revokes only outside an active run.
		bool SetReseedVerifier (std::shared_ptr<ReseedVerifier> verifier);
		/// True when an isolated signed-reseed verifier is installed for
		/// this netDb run. Safe for read-only status views.
		bool HasReseedVerifier ();
		// Test seam: replaces the transport, clock and source decisions so a
		// regression never needs a network or a configuration file.
		void SetReseedTestHooks (const ReseedTestHooks & hooks);
		Families & GetFamilies () { return m_Families; };

		// Counts for administrative interfaces. The containers are
		// mutated by several NetDb threads, so every read takes the
		// corresponding mutex instead of racing with insert/erase.
		/// Best-effort inbound metrics without lookup or store operands.
		auto GetQueueHealth () const { return m_Queue.Health (); }
		int GetNumRouters () const
		{
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			return static_cast<int> (m_RouterInfos.size ());
		}
		int GetNumFloodfills () const
		{
			std::lock_guard<std::mutex> l (m_FloodfillsMutex);
			return static_cast<int> (m_Floodfills.GetSize ());
		}
		int GetNumLeaseSets () const
		{
			std::lock_guard<std::mutex> l (m_LeaseSetsMutex);
			return static_cast<int> (m_LeaseSets.size ());
		}
		bool IsReseeding () const { return m_IsReseeding.load (std::memory_order_acquire); }

		/// Bounded snapshots of container membership for administrative
		/// views. Returned shared pointers keep objects alive after the
		/// container lock is released; LeaseSet objects are not immutable
		/// snapshots of their state.
		/// @param max Maximum entries to return; zero returns an empty
		///            vector.
		std::vector<std::shared_ptr<const RouterInfo>> GetRouterInfosSnapshot (size_t max) const;
		/// Like GetRouterInfosSnapshot(), but also returns each LeaseSet key.
		std::vector<std::pair<IdentHash, std::shared_ptr<LeaseSet>>> GetLeaseSetsSnapshot (size_t max) const;

		/// Copy at most max public type and publication-time pairs
		/// under the table lock. Times use UTC seconds, zero for LS1.
		/// No identity, destination or object escapes to the caller.
		std::vector<std::pair<uint8_t, uint32_t>> GetLeaseMetadata (size_t max) const;
		/// Aggregate LeaseSet cache depth, role-aware capacity and
		/// eviction/expiry counters. No destination identities escape.
		LeaseSetCacheStatus GetLeaseSetCacheStatus () const;

		/// Snapshot membership under the container lock, then invoke v
		/// unlocked.
		void VisitLeaseSets (LeaseSetVisitor v);
		/// Visit only after collecting a complete storage snapshot.
		/// The visitor runs outside the storage lock.
		void VisitStoredRouterInfos (RouterInfoVisitor v);
		/// Snapshot in-memory membership under the container lock, then
		/// invoke v unlocked.
		void VisitRouterInfos (RouterInfoVisitor v);
		/// Filter and visit a shuffled, bounded membership snapshot.
		/// Both callbacks run unlocked and may reenter the database.
		/// @return Number visited, at most n distinct matching entries.
		size_t VisitRandomRouterInfos (RouterInfoFilter f, RouterInfoVisitor v, size_t n);

		void ClearRouterInfos ()
		{
			// Called by Stop() while the netDb/transport threads may still look
			// up or insert RouterInfos. Keep the same router -> floodfill lock
			// order as AddRouterInfo(), and do not leave floodfill entries that
			// reference routers removed from the map.
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			m_RouterInfos.clear ();
			std::lock_guard<std::mutex> lf (m_FloodfillsMutex);
			m_Floodfills.Clear ();
		};
		template <typename... TArgs> std::shared_ptr<RouterInfo::Buffer> NewRouterInfoBuffer (TArgs &&... args)
		{
			return m_RouterInfoBuffersPool.AcquireSharedMt (std::forward<TArgs> (args)...);
		}
		bool PopulateRouterInfoBuffer (std::shared_ptr<RouterInfo> r);
		std::shared_ptr<RouterInfo::Address> NewRouterInfoAddress ()
		{
			return m_RouterInfoAddressesPool.AcquireSharedMt ();
		};
		RouterInfo::AddressesPtr NewRouterInfoAddresses ()
		{
			return m_RouterInfoAddressVectorsPool.AcquireSharedMt ();
		};
		std::shared_ptr<Lease> NewLease (const Lease & lease) { return m_LeasesPool.AcquireSharedMt (lease); };
		std::shared_ptr<IdentityEx> NewIdentity (const uint8_t * buf, size_t len)
		{
			return m_IdentitiesPool.AcquireSharedMt (buf, len);
		};
		/// Keep recycling authority alive with every returned profile.
		/// Cached or external profile owners may outlive this NetDb.
		std::shared_ptr<RouterProfile> NewRouterProfile () { return m_RouterProfilesPool->AcquireSharedMt (); }

	private:
		// Keep the request manager alive for the duration of a call even if
		// Stop() swaps m_Requests out concurrently.
		std::shared_ptr<NetDbRequests> GetRequests () const
		{
			std::lock_guard<std::mutex> l (m_RequestsMutex);
			return m_Requests;
		}

		/// Collect the complete cache inventory before admitting updates
		/// or deciding whether a new network bootstrap is necessary.
		[[nodiscard]] bool PrepareRouterInfoStorage (std::vector<std::string> & files);
		/// Publish the new table and clean up rejected files only after
		/// every canonical entry was read through its storage authority.
		[[nodiscard]] bool Load (const std::vector<std::string> & files);
		// Called under the lifecycle lock after Load. The caller
		// owns rollback until all services have started.
		void StartRouterServices ();
		// Roll the blind cache to the current UTC day and drop expired
		// entries. Returns false only when the date rollover fails.
		bool SyncBlindingCache () const;
		// Blind-cache persistence lifecycle. Start loads the fixed
		// artifact only after storage readiness and fails closed to a
		// memory-only cache on read or parse damage. Stop clears memory
		// and tracking without I/O. Persist captures a revisioned
		// snapshot and writes outside the cache lock; it runs only on
		// the active netDb maintenance generation.
		void StartBlindingCachePersistence ();
		void StopBlindingCachePersistence ();
		bool PersistBlindingCacheIfDirty ();
		// Check the expected shard under the storage lock. Release
		// it before calling the data worker or parsing the record.
		RouterInfoFileKind ClassifyStoredRouterInfo (const std::string & path, std::string & ident) const;
		// The floodfill table can contain fewer entries than the number
		// of flagged routers in the separately collected map snapshot.
		static constexpr size_t RemainingAfterRemoval (size_t total, size_t removals) noexcept
		{
			return removals < total ? total - removals : 0;
		}
		// Stop joins the writer before releasing this database.
		// A detached owner cannot retry through a replacement.
		void RetryRouterInfo (const std::shared_ptr<RouterInfo> & source);
		struct RouterInfoWrite
		{
			RouterInfoWrite (NetDb & owner, const std::shared_ptr<RouterInfo> & source,
				std::shared_ptr<RouterInfo::Buffer> bytes)
				: database (owner), pending (source), buffer (std::move (bytes)) { }
			RouterInfoWrite (const RouterInfoWrite &) = delete;
			RouterInfoWrite & operator= (const RouterInfoWrite &) = delete;
			~RouterInfoWrite ()
			{
				if (pending) database.RetryRouterInfo (pending);
			}
			NetDb & database;
			std::shared_ptr<RouterInfo> pending;
			std::shared_ptr<RouterInfo::Buffer> buffer;
		};
		void SaveUpdated ();
		void PersistRouters (std::list<RouterInfoWrite> update, std::list<std::string> && remove);
		void Run ();
		void Flood (const IdentHash & ident, std::shared_ptr<I2NPMessage> floodMsg, bool andNextDay = false,
			StoreTargetKind kind = StoreTargetKind::RouterInfo);
		void ManageRouterInfos ();
		void ManageLeaseSets ();
		// LeaseSet cache helpers. All require m_LeaseSetsMutex; none
		// acquires another lock.
		struct LeaseSetCacheEntry
		{
			std::shared_ptr<LeaseSet> leaseSet;
			LeaseSetReceipt receipt;
			bool locallyDecrypted = false;

			bool MergeReceipt (const LeaseSet & candidate, const LeaseSetReceipt & incoming)
			{
				// A different publication under this key must never make
				// private, locally decrypted bytes available to a lookup.
				if (locallyDecrypted)
				{
					if (leaseSet->GetStoreType () != candidate.GetStoreType () || *leaseSet != candidate) return false;
					if (incoming.receivedAsPublished) locallyDecrypted = false;
				}
				receipt = MergeLeaseSetReceipt (receipt, incoming);
				return true;
			}
		};
		struct PendingLeaseSetLookup
		{
			uint64_t generation = 0;
			std::chrono::steady_clock::time_point deadline;
		};
		struct PendingLeaseSetLookupClaim
		{
			uint64_t generation = 0;
			std::chrono::steady_clock::time_point deadline;
		};
		enum class LeaseSetStoreOutcome : uint8_t
		{
			Rejected = 0,
			Installed,
			Duplicate
		};
		struct LeaseSetStoreResult
		{
			LeaseSetStoreOutcome outcome = LeaseSetStoreOutcome::Rejected;
			std::shared_ptr<LeaseSet> leaseSet;
		};
		using LeaseSetOrderKey = std::tuple<uint64_t, uint64_t, IdentHash>;
		size_t GetLeaseSetCacheLimitLocked () const;
		void EraseLeaseSetOrderLocked (const IdentHash & ident);
		void RemoveLeaseSetLocked (const IdentHash & ident);
		void PurgeExpiredLeaseSetsLocked (uint64_t now, const IdentHash * protectedKey = nullptr);
		void TrimLeaseSetsToCapLocked (size_t limit, const IdentHash * protectedKey);
		bool InstallLeaseSetLocked (const IdentHash & ident, std::shared_ptr<LeaseSet> leaseSet,
			const LeaseSetReceipt & receipt, uint64_t now, bool locallyDecrypted = false);
		// Clear entries only; the monotonic generation persists across
		// Stop/Start. Caller holds no other NetDb lock.
		void ClearPendingLeaseSetLookups ();
		// Atomically retire an active pending lookup for a DatabaseStore
		// commit. The caller restores it if the store is rejected. Leaf lock
		// only; never nests with another NetDb lock.
		std::optional<PendingLeaseSetLookupClaim> ClaimPendingLeaseSetLookup (const IdentHash & ident);
		bool RestorePendingLeaseSetLookup (const IdentHash & ident, const PendingLeaseSetLookupClaim & claim);
		// Validate before merge or install and report the cached/stored
		// pointer to callers that need the exact outcome. Public bool
		// overloads stay true only for Installed. A non-null lookupClaim
		// classifies the receipt from the active pending table after
		// validation and claims that generation before the cache update; the
		// caller restores the claim if the store is Rejected.
		LeaseSetStoreResult StoreLeaseSet (const IdentHash & ident, const uint8_t * buf, int len,
			const LeaseSetReceipt & receipt, PendingLeaseSetLookupClaim * lookupClaim = nullptr);
		LeaseSetStoreResult StoreLeaseSet2 (const IdentHash & ident, const uint8_t * buf, int len, uint8_t storeType,
			const LeaseSetReceipt & receipt, PendingLeaseSetLookupClaim * lookupClaim = nullptr);
		// Fetch pointer and receipt under one lock, then evaluate outside.
		std::shared_ptr<LeaseSet> FindAnswerableLeaseSetForLookup (const IdentHash & ident, uint64_t nowMs) const;

		void ReseedFromFloodfill (const RouterInfo & ri, int numRouters = 40, int numFloodfills = 20);

		// Reseed internals. StartReseedLocked() requires m_ReseedMutex and
		// returns false when reseed is disabled or already running.
		bool StartReseedLocked (ReseedSource source = ReseedSource::Configured, std::string document = { });
		void RunReseedJob (Reseeder * reseeder, std::stop_token token, ReseedSource source, std::string document);
		void PublishReseedCompletion (const ReseedResult & result, bool cancelled);
		void CancelReseedJob ();
		void CloseUpdates ();
		bool AdmitReseedDelivery ();
		void CheckDowntimeReseed (uint64_t steady);
		void AssessDowntime (
			uint64_t steady, uint64_t wallMs, bool progress, bool permitted, FloodfillHealth::Clock clock);
		bool ImportReseedRouter (const uint8_t * buf, int len);

		std::shared_ptr<const RouterInfo> AddRouterInfo (const IdentHash & ident, const uint8_t * buf, int len,
			bool & updated, RouterInfoStoreSource source = RouterInfoStoreSource::Ordinary,
			bool * structurallyValid = nullptr);

		template <typename Filter> std::shared_ptr<const RouterInfo> GetRandomRouter (Filter filter) const;
		std::shared_ptr<RouterInfo> FindStoredRouter (const IdentHash & ident) const;
		bool PauseDiscovery () { return m_Queue.UnderPressure (NETDB_DISCOVERY_LAG); }
		// Prefer a verified referral among a small set of the closest
		// eligible peers. The borrowed hashes provide no authority.
		std::shared_ptr<const RouterInfo> SelectFloodfill (const IdentHash & destination,
			const std::unordered_set<IdentHash> & excluded, bool nextDay, std::span<const IdentHash> referrals,
			StoreTargetKind kind = StoreTargetKind::RouterInfo) const;

		void MonitorFloodfill (uint64_t now);
		void HandleDatabaseStoreMsg (std::shared_ptr<const I2NPMessage> msg);
		void HandleDatabaseLookupMsg (std::shared_ptr<const I2NPMessage> msg);
		// Only after a direct RI acknowledgment or RI lookup miss.
		bool MayCorrectFloodfill (const I2NPMessage & msg, const IdentHash & key, const IdentHash & peer) const;
		// Send an acknowledgment or lookup result directly or through
		// the requested reply tunnel. A null message is ignored.
		bool SendDatabaseStoreReply (
			const IdentHash & replyIdent, uint32_t replyTunnelID, std::shared_ptr<I2NPMessage> replyMsg);
		// Java LookupThrottler/FloodThrottler: bound lookup replies and
		// repeated floods independently of the stored-entry deduplication.
		bool ShouldThrottleLookup (const IdentHash & from, uint32_t tunnelID);
		bool ShouldThrottleFlood (const IdentHash & ident);

	private:
		// Test fixture opens queue admission without starting storage/network
		// workers.
		friend struct NetDbLifecycleTestAccess;
		friend class NetDbRequests;
		bool HasUsableFloodfills (const RouterInfoUsePolicy & policy, size_t required) const;
		bool RemoveUnreachable (const std::shared_ptr<RouterInfo> & candidate, size_t & removedFloodfills,
			std::list<std::string> & removals);
		bool RemoveForPressure (const std::shared_ptr<RouterInfo> & candidate, std::list<std::string> & removals);
		friend class Reseeder;
		i2p::util::MemoryPoolMt<RouterInfo::Buffer> m_RouterInfoBuffersPool;
		i2p::util::MemoryPoolMt<RouterInfo::Address> m_RouterInfoAddressesPool;
		i2p::util::MemoryPoolMt<RouterInfo::Addresses> m_RouterInfoAddressVectorsPool;
		i2p::util::MemoryPoolMt<Lease> m_LeasesPool;
		i2p::util::MemoryPoolMt<IdentityEx> m_IdentitiesPool;
		std::shared_ptr<i2p::util::MemoryPoolMt<RouterProfile>> m_RouterProfilesPool
			= std::make_shared<i2p::util::MemoryPoolMt<RouterProfile>> ();

		mutable std::mutex m_LeaseSetsMutex;
		std::unordered_map<IdentHash, LeaseSetCacheEntry> m_LeaseSets;
		// Expiry-ordered index for bounded eviction and its key lookup.
		// Both are guarded by m_LeaseSetsMutex.
		std::set<LeaseSetOrderKey> m_LeaseSetOrder;
		std::unordered_map<IdentHash, std::set<LeaseSetOrderKey>::iterator> m_LeaseSetOrderIndex;
		uint64_t m_LeaseSetNextSequence = 0;
		// Test-only cap override; zero selects the role-aware Java limit.
		size_t m_LeaseSetCapOverride = 0;
		std::atomic<uint64_t> m_LeaseSetEvictions { 0 };
		std::atomic<uint64_t> m_LeaseSetExpired { 0 };
		// Leaf pending-lookup state. Never take another NetDb lock or
		// run callbacks while m_PendingLeaseSetLookupsMutex is held.
		mutable std::mutex m_PendingLeaseSetLookupsMutex;
		std::unordered_map<IdentHash, PendingLeaseSetLookup> m_PendingLeaseSetLookups;
		// Guarded by m_PendingLeaseSetLookupsMutex; monotonic and not
		// reset by Stop().
		uint64_t m_PendingLeaseSetLookupGeneration = 0;
		mutable std::mutex m_RouterInfosMutex;
		// Invalidate outstanding validations on every admission close.
		uint64_t m_RouterInfoGeneration = 0;
		std::unordered_map<IdentHash, std::shared_ptr<RouterInfo>> m_RouterInfos;
		mutable std::mutex m_FloodfillsMutex;
		DHTTable m_Floodfills;

		std::atomic<bool> m_IsRunning;
		std::atomic<bool> m_AutomaticFloodfill { false };
		uint64_t m_LastFloodfillChange = 0;
		std::mutex m_FloodfillHealthMutex;
		FloodfillHealth m_FloodfillHealth;
		std::atomic<FloodfillHealth::Signal> m_HealthSignal { FloodfillHealth::Signal::NotSampled };
		bool m_SyncFloodfill = false;
		// False between Stop() and the next Start(). Guards every public
		// insertion path, including reseed and DatabaseStore handlers.
		std::atomic<bool> m_AcceptUpdates;
		std::unique_ptr<std::thread> m_Thread;
		i2p::util::Queue<std::shared_ptr<const I2NPMessage>, NETDB_MAX_QUEUED_MESSAGES> m_Queue;
		// Admission and enqueue share one lock; Stop closes before
		// joining/draining.
		std::mutex m_QueueAdmissionMutex;
		bool m_AcceptMessages = false;
		// Cumulative count of records rejected by the bounded admission
		// above.
		std::atomic<uint64_t> m_DroppedQueueMessages { 0 };
		// Cumulative count of new RouterInfos rejected by the store cap.
		std::atomic<uint64_t> m_RejectedStoreCap { 0 };
		std::atomic<bool> m_AdaptiveAdmission { false }, m_CorrectFloodfill { false };
		std::atomic<uint64_t> m_RejectedPressure { 0 }, m_RejectedRandom { 0 };
		std::atomic<uint64_t> m_PressureEvictions { 0 };

		GzipInflator m_Inflator;
		// Reseed ownership: the job is single-flight and owns the reseeder it
		// uses. m_ReseedMutex serializes start/stop and the test hooks; the
		// job itself only publishes through m_ReseedStateMutex, so it never
		// needs m_ReseedMutex and Stop()/Start() can join it while holding
		// the lock.
		std::unique_ptr<Reseeder> m_Reseeder;
		std::shared_ptr<ReseedVerifier> m_ReseedVerifier;
		std::unique_ptr<std::jthread> m_ReseedThread;
		std::mutex m_ReseedMutex;
		// Guarded by m_ReseedMutex. An accepted import or manual
		// reseed retires the startup check even if the job fails.
		uint64_t m_PriorPublicationMs = 0, m_DowntimeStart = 0;
		std::atomic<bool> m_DowntimeRequested { false }, m_DowntimeProgress { false };
		ReseedTestHooks m_ReseedHooks;
		std::atomic<bool> m_IsReseeding { false };
		mutable std::mutex m_ReseedStateMutex;
		// Delivery precedes state. Never join with either held.
		std::mutex m_ReseedDeliveryMutex;
		bool m_ReseedCancelled = false; // under state lock
		ReseedState m_ReseedState;
		TrustInventory m_ReseedTrust;
		std::atomic<BootstrapPhase> m_Bootstrap { BootstrapPhase::Idle };
		uint16_t m_BootstrapThreshold = 0;
		Families m_Families;
		i2p::fs::HashedStorage m_Storage;
		// HashedStorage is not internally synchronized. Serialize Init(),
		// Traverse()/Iterate(), Path() and Remove() against TUI/IPC readers
		// and against Start()/Stop().
		mutable std::mutex m_StorageMutex;

		mutable std::mutex m_RequestsMutex;
		std::shared_ptr<NetDbRequests> m_Requests;

		// Bounded blind-data cache. BlindCache owns its leaf mutex and
		// never performs I/O; NetDb performs lazy UTC rollover/prune,
		// Start-time load and coalesced maintenance persistence outside
		// every netDb container lock. Persistence fields below are
		// touched only by the lifecycle owner under m_LifecycleMutex
		// and by the joined netDb maintenance thread.
		mutable BlindCache m_BlindCache;
		bool m_BlindCachePersistenceActive = false;
		bool m_BlindCacheWriteSuppressed = false;
		uint64_t m_BlindCachePersistedRevision = 0;
		uint64_t m_BlindCacheLastSerializeFailureRevision = ~uint64_t { 0 };

		// Start()/Stop() may run on different threads (daemon and
		// I2PControl).
		std::mutex m_LifecycleMutex;
		bool m_PersistProfiles;
		std::future<void> m_SavingProfiles, m_DeletingProfiles, m_ApplyingProfileUpdates, m_PersistingRouters;
		uint64_t m_NetDbPersistInterval; // in milliseconds

		std::mutex m_ExploratorySelectionMutex;
		std::vector<std::shared_ptr<const RouterInfo>> m_ExploratorySelection;
		uint64_t m_LastExploratorySelectionUpdateTime; // in monotonic seconds
		std::mutex m_RngMutex;
		std::mt19937 m_Rng;
		// Bounded per-(from, reply tunnel) and per-key throttles. These are
		// deliberately in-memory only; restart clears them like Java.
		std::mutex m_ThrottleMutex;
		std::map<std::pair<IdentHash, uint32_t>, std::pair<uint64_t, uint32_t>> m_LookupThrottle;
		std::map<IdentHash, std::pair<uint64_t, uint32_t>> m_FloodThrottle;
	};

	/// Convert a cached blind-data entry into a validated blinded key
	/// and an owned client-auth secret snapshot. Returns false when
	/// required auth or secret material is absent or the key is
	/// unusable; a secret marker with empty bytes never derives the
	/// unsecreted key. The secret view is never logged.
	bool BuildBlindingKeyFromCache (
		const BlindCacheEntry & entry, std::shared_ptr<const BlindedPublicKey> & blinded, SecureBytes & authSecret);

	/// Decrypt a type-5 LeaseSet2 body with cached blind data. Returns
	/// the verified decrypted object and a fresh standalone inner
	/// LeaseSet2 (standard or Meta) whose store key is the inner
	/// destination hash. Both use the earlier signed expiration.
	/// Returns false on missing material, signature, blinding,
	/// identity mismatch or inner parse failure.
	bool DecryptLeaseSet2FromCache (const uint8_t * buf, size_t len, const BlindCacheEntry & entry,
		std::shared_ptr<LeaseSet2> & decrypted, std::shared_ptr<LeaseSet2> & inner,
		CryptoKeyType preferredCrypto = CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);

	extern NetDb netdb;
}
}

#endif

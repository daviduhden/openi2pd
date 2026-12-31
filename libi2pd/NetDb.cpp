/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: NetDb.
 *
 * Implements the router's network database: validated RouterInfo and
 * LeaseSet storage, lookup, expiry and replacement policy, floodfill
 * DatabaseStore/ DatabaseLookup handling, reseed fallback and
 * asynchronous persistence. The in-memory maps are mutex-protected, and
 * Java-compatible clock-skew, lease-age and store-type rules decide
 * freshness and publication.
 *
 */

#include <string.h>
#include <algorithm>
#include <charconv>
#include <system_error>
#include <fstream>
#include <filesystem>
#include <string_view>
#include <vector>
#include <map>
#include <limits>
#include <optional>
#include <utility>
#include <boost/asio.hpp>
#include <openssl/crypto.h>
#include <stdexcept>
#include "Random.h"

#include "I2PEndian.h"
#include "Base.h"
#include "Crypto.h"
#include "Log.h"
#include "Timestamp.h"
#include "MemoryPressure.h"
#include "I2NPProtocol.h"
#include "Tunnel.h"
#include "Transports.h"
#include "TransportSession.h"
#include "NTCP2.h"
#include "RouterContext.h"
#include "Garlic.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Config.h"
#include "util.h"
#include "IdentMetrics.h"
#include "Blocklist.h"
#include "Modern.h"
#include "PersistentStorage.h"
#include "Profiling.h"
#include "NetDb.hpp"

using namespace i2p::transport;

namespace i2p
{
namespace data
{
	NetDb netdb;

	namespace
	{
		bool MatchesBlindingCacheKey (const std::shared_ptr<const IdentityEx> & identity, const BlindCacheKey & key)
		{
			if (!identity || !identity->IsValid ()) return false;
			if (identity->GetSigningKeyType () != key.type) return false;
			const uint8_t * signingKey = identity->GetSigningPublicKeyBuffer ();
			const size_t signingKeyLen = identity->GetSigningPublicKeyLen ();
			if (!signingKey || signingKeyLen != key.publicKey.size ()) return false;
			return CRYPTO_memcmp (signingKey, key.publicKey.data (), signingKeyLen) == 0;
		}
	}

	bool BuildBlindingKeyFromCache (
		const BlindCacheEntry & entry, std::shared_ptr<const BlindedPublicKey> & blinded, SecureBytes & authSecret)
	{
		blinded.reset ();
		authSecret.clear ();
		if (entry.blindedSigType != SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519) return false;
		// Fail closed when a secret marker has no usable bytes and
		// never derive an unsecreted key for a non-empty secret.
		if (entry.secretRequired)
		{
			if (entry.secret.empty () || entry.secret.size () > MAX_BLINDING_SECRET_LENGTH) return false;
		}
		else if (!entry.secret.empty ())
			return false;
		const bool clientAuth = entry.authType != BLIND_CACHE_AUTH_NONE;
		if (!clientAuth)
		{
			if (!entry.authKey.empty ()) return false;
		}
		else if (entry.authType != BLIND_CACHE_AUTH_DH && entry.authType != BLIND_CACHE_AUTH_PSK)
			return false;
		else if (entry.authKey.size () != BLIND_CACHE_AUTH_KEY_LENGTH)
			return false;
		std::shared_ptr<BlindedPublicKey> key;
		if (entry.destination)
		{
			if (!entry.destination->IsValid ()) return false;
			if (!MatchesBlindingCacheKey (entry.destination, entry.unblindedKey)) return false;
			key = std::make_shared<BlindedPublicKey> (entry.destination, clientAuth, entry.secret.as_string_view ());
		}
		else
		{
			key = std::make_shared<BlindedPublicKey> (entry.unblindedKey.type,
				std::span<const uint8_t> (entry.unblindedKey.publicKey.data (), entry.unblindedKey.publicKey.size ()),
				clientAuth, entry.secret.as_string_view ());
		}
		if (!key || !key->IsValid ()) return false;
		if (key->RequiresSecret () != entry.secretRequired) return false;
		if (key->RequiresSecret () && !key->HasSecret ()) return false;
		if (clientAuth) authSecret.assign (entry.authKey.data (), entry.authKey.size ());
		blinded = std::move (key);
		return true;
	}

	bool DecryptLeaseSet2FromCache (const uint8_t * buf, size_t len, const BlindCacheEntry & entry,
		std::shared_ptr<LeaseSet2> & decrypted, std::shared_ptr<LeaseSet2> & inner, CryptoKeyType preferredCrypto)
	{
		decrypted.reset ();
		inner.reset ();
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE) return false;
		std::shared_ptr<const BlindedPublicKey> key;
		SecureBytes authKey;
		if (!BuildBlindingKeyFromCache (entry, key, authKey)) return false;
		const uint8_t * auth = entry.authType == BLIND_CACHE_AUTH_NONE ? nullptr : authKey.data ();
		auto candidate = std::make_shared<LeaseSet2> (buf, len, key, nullptr, auth, preferredCrypto, entry.authType);
		if (!candidate->IsValid ()) return false;
		const auto decryptedIdentity = candidate->GetIdentity ();
		if (!MatchesBlindingCacheKey (decryptedIdentity, entry.unblindedKey)) return false;
		// A full destination in the cache also pins its encryption key
		// and certificate, even when two destinations share a signer.
		if (entry.destination && entry.destination->GetIdentHash () != decryptedIdentity->GetIdentHash ()) return false;
		auto freshInner = candidate->MakeInnerSnapshot ();
		if (!freshInner || !MatchesBlindingCacheKey (freshInner->GetIdentity (), entry.unblindedKey)) return false;
		decrypted = std::move (candidate);
		inner = std::move (freshInner);
		return true;
	}

	bool IsUsableStoreTarget (const RouterInfo & router, StoreTargetKind kind)
	{
		auto identity = router.GetIdentity ();
		if (!identity) return false;
		if (router.GetVersion () < NETDB_MIN_STORE_TARGET_VERSION) return false;
		if (identity->GetSigningKeyType () == SIGNING_KEY_TYPE_DSA_SHA1) return false;
		const auto crypto = identity->GetCryptoKeyType ();
		// DatabaseLookupMessage.USE_ECIES_FF is true in Java 2.14.1, so
		// StoreJob.shouldStoreTo accepts LeaseSetKeys.SET_BOTH.
		if (crypto != CRYPTO_KEY_TYPE_ECIES_X25519_AEAD && crypto != CRYPTO_KEY_TYPE_ELGAMAL) return false;
		// StoreJob.shouldStoreEncLS2To() currently uses the same 0.9.62
		// floor; keep the kind-specific gate explicit for encrypted LS2
		// and RedDSA-signed LS2 targets.
		if (kind == StoreTargetKind::EncryptedLeaseSet2 && router.GetVersion () < NETDB_MIN_STORE_TARGET_VERSION)
			return false;
		return true;
	}

	namespace
	{
		// HandleDatabaseStoreMsg knows the authenticated direct sender of
		// a DatabaseStore, while the private AddRouterInfo signature is
		// shared with reseed and transport callers. Keep that responder
		// in a scoped thread-local for the duration of this single call so
		// RequestComplete can credit only an authoritative peer without
		// widening the public interface or adding a NetDb lock.
		thread_local std::optional<IdentHash> g_DatabaseStoreResponder;
		struct DatabaseStoreResponderScope
		{
			explicit DatabaseStoreResponderScope (std::optional<IdentHash> responder)
				: previous (std::move (g_DatabaseStoreResponder))
			{
				g_DatabaseStoreResponder = std::move (responder);
			}
			~DatabaseStoreResponderScope () { g_DatabaseStoreResponder = std::move (previous); }
			std::optional<IdentHash> previous;
		};
		std::optional<IdentHash> GetDatabaseStoreResponder ()
		{
			return g_DatabaseStoreResponder;
		}

		// The administrative reseed state is bounded and never carries a URL,
		// a proxy value or a credential.
		void SetReseedStateReason (std::string & target, std::string_view reason)
		{
			if (reason.size () > RESEED_MAX_ERROR_LENGTH) reason = reason.substr (0, RESEED_MAX_ERROR_LENGTH);
			target.assign (reason);
		}

		// KademliaNetworkDatabaseFacade: ROUTER_INFO_EXPIRATION_INTRODUCED
		// (54 minutes) and ROUTER_INFO_EXPIRATION_SHORT (75 minutes).
		constexpr uint64_t JAVA_ROUTER_INFO_EXPIRATION_INTRODUCED = 54 * 60 * 1000LL;
		constexpr uint64_t JAVA_ROUTER_INFO_EXPIRATION_SHORT = 75 * 60 * 1000LL;

		bool IsRouterInfoStoreValid (const RouterInfo & router, uint64_t now)
		{
			if (router.IsUnreachable ()) return false;
			if (now >= router.GetTimestamp () + JAVA_ROUTER_INFO_EXPIRATION_INTRODUCED)
			{
				// Java validate(RouterInfo), 54-minute block: a stale descriptor
				// with no address, one that declares itself unreachable ('U'),
				// or one whose SSU introducers may already have rotated is not
				// storable. A fresh hidden RI or one with only an unknown address
				// style keeps the grace period; selection still requires valid
				// addresses.
				if (!router.HasValidAddresses ()) return false;
				if (router.GetCaps () & RouterInfo::eUnreachable) return false;
				if (router.HasSSUIntroducers ()) return false;
			}
			if (router.IsFloodfill ())
			{
				// Never create/load a profile here: AddRouterInfo can run on a
				// transport thread, and a disk read would block it. An absent
				// profile is treated as reachable (same as Java's in-memory
				// profile default).
				auto profile = router.GetProfileIfExists ();
				if (profile && profile->IsUnreachable ()) return false;
			}
			// Same bounds as the historical insert path: reject entries more
			// than two minutes in the future, and entries older than 27 hours
			// once we have been up long enough to make that judgement.
			if (now + NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL <= router.GetTimestamp ()) return false;
			if (now >= router.GetTimestamp () + NETDB_MAX_EXPIRATION_TIMEOUT * 1000LL
				&& i2p::context.GetUptime () >= NETDB_CHECK_FOR_EXPIRATION_UPTIME / 10)
				return false;
			// Java validate(), 75-minute block: after an hour of uptime an
			// SSU-only descriptor without an NTCP/NTCP2 address is stale (the
			// introducers it depended on may be gone). This never widens the
			// accepted wire format; it only stops storing such a descriptor.
			if (i2p::context.GetUptime () >= NETDB_JAVA_UP_LONG_ENOUGH
				&& now >= router.GetTimestamp () + JAVA_ROUTER_INFO_EXPIRATION_SHORT && !router.HasNTCP2Address ())
				return false;
			return true;
		}

		// Selection filters run while the caller holds m_RouterInfosMutex or
		// m_FloodfillsMutex. RouterInfo::GetProfile() lazily creates a
		// profile and loads it from disk, which must never happen under those
		// locks, so use the non-creating lookup. An absent profile is not
		// evidence against a router: it is treated as reachable and real, and
		// the netDb worker creates/loads profiles outside the selection path.
		bool IsProfileReachable (const RouterInfo & router)
		{
			auto profile = router.GetProfileIfExists ();
			return !profile || !profile->IsUnreachable ();
		}

		bool IsProfileRealOrUnknown (const RouterInfo & router)
		{
			auto profile = router.GetProfileIfExists ();
			return !profile || profile->IsReal ();
		}

		// KademliaNetworkDatabaseFacade.isNewer(): use the signed published
		// timestamp only when both entries are LS2; for any LS1/LS2 mix use
		// the earliest lease date, including the earliest MetaLease. An
		// encrypted outer has no visible entries and uses the zero sentinel.
		bool IsLeaseSetNewer (const LeaseSet & candidate, const LeaseSet & stored)
		{
			return candidate.IsFresherThan (stored);
		}

		bool IsLeaseSetExpiredOrInvalid (const LeaseSet & leaseSet, uint64_t now)
		{
			return !IsLeaseSetCurrentForNetDb (leaseSet, now);
		}

		// Operator blocklist enforcement for a stored RouterInfo. A matching
		// router hash is a hard block. An address block applies only when the
		// router has at least one published address and every published
		// address matches, so a partially blocked multi-homed router stays
		// selectable through its unblocked paths.
		bool IsBlockedRouterInfo (const RouterInfo & router)
		{
			if (IsRuntimeRouterBanned (router.GetIdentHash ())) return true;
			const auto rules = GetOperatorBlocklistSnapshot ();
			const auto regions = GetRegionPolicy ();
			if (rules && rules->ContainsRouter (router.GetIdentHash ())) return true;
			// Only remote cache entries have immutable endpoints.
			if (&router == &context.GetRouterInfo ()) return false;
			if (!regions && (!rules || (!rules->GetNumIPv4Ranges () && !rules->GetNumIPv6Addresses ()))
				&& !HasSybilAddressBans ())
				return false;
			// Only published endpoints count: an internal/firewalled address
			// entry with no host must not keep an otherwise blocked router
			// alive.
			const std::shared_ptr<const RouterInfo::Address> addresses[]
				= { router.GetPublishedNTCP2V4Address (), router.GetPublishedNTCP2V6Address (),
					  router.GetSSU2V4Address (), router.GetSSU2V6Address (), router.GetYggdrasilAddress () };
			bool anyAddress = false;
			for (const auto & address : addresses)
			{
				if (!address || address->host.is_unspecified ()) continue;
				anyAddress = true;
				const bool blocked = (regions && regions->Excludes (address->host))
					|| (rules && rules->IsAddressBlocked (address->host)) || IsSybilAddressBanned (address->host);
				if (!blocked) return false;
			}
			return anyAddress;
		}
	}

	bool IsLeaseSetCurrentForNetDb (const LeaseSet & leaseSet, uint64_t nowMs)
	{
		if (!leaseSet.IsValid ()) return false;
		uint64_t expiration = leaseSet.GetExpirationTime ();
		if (leaseSet.GetStoreType () == NETDB_STORE_TYPE_LEASESET)
		{
			// LS1 ReadFromBuffer() already added this local margin.
			if (expiration <= LEASE_ENDDATE_THRESHOLD) return false;
			expiration -= LEASE_ENDDATE_THRESHOLD;
		}
		if (!expiration) return false;
		// Java isCurrent(60 s): expiration > now - fudge.
		if (expiration >= nowMs) return true;
		return nowMs - expiration < LEASESET2_CLOCK_FUDGE;
	}

	bool MatchesDirectDatabasePeer (const I2NPMessage & msg, const IdentHash & peer)
	{
		const auto * sender = msg.GetNetDbPeer ();
		return sender && *sender == peer && !msg.immediateTransport.expired ();
	}

	bool IsDatabaseLookupReplyRouteAllowed (
		const I2NPMessage & msg, const IdentHash & peer, uint32_t replyTunnelID, bool floodfill)
	{
		if (!IsDatabaseLookupDispatchAllowed (msg) || peer.IsZero ()) return false;
		return floodfill || replyTunnelID
			|| (MatchesDirectDatabasePeer (msg, peer) && transports.HasNetDbSession (peer, msg.immediateTransport));
	}

	bool ParseDatabaseLookupReplyKeyBlock (
		const uint8_t * block, size_t len, uint8_t flags, DatabaseLookupReplyKey & replyKey)
	{
		replyKey = DatabaseLookupReplyKey { };
		bool encryptReply = flags & DATABASE_LOOKUP_ENCRYPTION_FLAG;
		bool ratchetReply = flags & DATABASE_LOOKUP_RATCHET_FLAG;
		if (!encryptReply && !ratchetReply) return true;
		if (!block) return false;
		// Java DatabaseLookupMessage.readMessage(): bits 4 and 1 select
		// a 32-byte X25519 public key with no tag count or tags.
		if (encryptReply && ratchetReply)
		{
			if (len < 32) return false;
			memcpy (replyKey.key.data (), block, replyKey.key.size ());
			replyKey.mode = DatabaseLookupReplyKey::Mode::ECIESDerivedKey;
			return true;
		}
		if (len < 33) return false;
		uint8_t numTags = block[32];
		size_t tagLen = ratchetReply ? 8 : 32;
		if (numTags < 1 || numTags > DATABASE_LOOKUP_MAX_NUM_TAGS || (ratchetReply && numTags != 1)
			|| len < 33 + static_cast<size_t> (numTags) * tagLen)
			return false;
		memcpy (replyKey.key.data (), block, replyKey.key.size ());
		memcpy (replyKey.tag.data (), block + 33, tagLen);
		replyKey.mode
			= ratchetReply ? DatabaseLookupReplyKey::Mode::ECIESAEAD : DatabaseLookupReplyKey::Mode::ElGamalAES;
		return true;
	}

	bool ParseDatabaseLookupReplyKey (
		const uint8_t * block, size_t len, uint8_t flags, DatabaseLookupReplyKey & replyKey)
	{
		if (!ParseDatabaseLookupReplyKeyBlock (block, len, flags, replyKey)
			|| !CanEncryptDatabaseLookupReply (flags, replyKey))
		{
			replyKey = DatabaseLookupReplyKey { };
			return false;
		}
		return true;
	}

	bool ParseDatabaseLookupExcludedPeers (
		const uint8_t * block, size_t len, uint16_t count, std::unordered_set<IdentHash> * peers)
	{
		if (count > DATABASE_LOOKUP_MAX_NUM_PEERS) return false;
		const size_t bytes = static_cast<size_t> (count) * IdentHash::len;
		if ((!block && bytes) || len < bytes) return false;
		if (!peers) return true;
		peers->clear ();
		if (!count) return true;
		peers->reserve (count);
		for (size_t i = 0; i < count; ++i) peers->emplace (block + i * IdentHash::len);
		return true;
	}

	namespace
	{
		constexpr std::string_view ROUTER_INFO_FILE_PREFIX = "routerInfo-";
		constexpr std::string_view ROUTER_INFO_FILE_SUFFIX = ".dat";
		// Both AtomicWrite (".dat.tmp-&lt;pid&gt;-&lt;seq&gt;") and the
		// retired in-place writer (".dat.tmp") stage next to the target with
		// this marker. The base64 identity alphabet has no '.', so the marker
		// cannot appear in a valid cache name.
		constexpr std::string_view ROUTER_INFO_STAGING_MARKER = ".dat.tmp";

		std::string_view GetFileBasename (const std::string & path)
		{
			const auto pos = path.find_last_of ("/\\");
			if (pos == std::string::npos) return path;
			return std::string_view (path).substr (pos + 1);
		}
	}

	RouterInfoFileKind ClassifyRouterInfoFile (const std::string & path, std::string & identBase64)
	{
		identBase64.clear ();
		const std::string_view name = GetFileBasename (path);
		constexpr size_t hashLength = 4 * ((IdentHash::len + 2) / 3);
		if (!name.starts_with (ROUTER_INFO_FILE_PREFIX) || name.size () < ROUTER_INFO_FILE_PREFIX.size () + hashLength)
			return RouterInfoFileKind::Foreign;
		const auto hash = name.substr (ROUTER_INFO_FILE_PREFIX.size (), hashLength);
		if (!IsValidArtifactName (StorageArtifact::RouterInfoCache, hash)) return RouterInfoFileKind::Foreign;
		auto suffix = name.substr (ROUTER_INFO_FILE_PREFIX.size () + hashLength);
		if (suffix == ROUTER_INFO_FILE_SUFFIX)
		{
			identBase64.assign (hash);
			return RouterInfoFileKind::Load;
		}
		// Only the retired fixed staging name and AtomicWrite's exact
		// numeric suffix are ours. Preserve backups and lookalikes.
		if (suffix == ROUTER_INFO_STAGING_MARKER) return RouterInfoFileKind::Staging;
		if (!suffix.starts_with (ROUTER_INFO_STAGING_MARKER)) return RouterInfoFileKind::Foreign;
		suffix.remove_prefix (ROUTER_INFO_STAGING_MARKER.size ());
		if (!suffix.starts_with ('-')) return RouterInfoFileKind::Foreign;
		suffix.remove_prefix (1);
		const auto separator = suffix.find ('-');
		const auto decimal = [] (std::string_view text)
		{
			if (text.empty () || text.front () == '0') return false;
			uint64_t value = 0;
			const auto end = text.data () + text.size ();
			const auto result = std::from_chars (text.data (), end, value);
			return result.ec == std::errc { } && result.ptr == end;
		};
		if (separator == std::string_view::npos || !decimal (suffix.substr (0, separator))
			|| !decimal (suffix.substr (separator + 1)))
			return RouterInfoFileKind::Foreign;
		return RouterInfoFileKind::Staging;
	}

	bool IsRouterInfoFloodAdmitted (bool floodfillEnabled, const IdentHash & ident)
	{
		// Java PeerState.gotRI/PeerState2.gotRI forwards the received RI only
		// when floodfillEnabled(); a blocklisted or runtime-banned key is
		// never forwarded, and the per-key FloodThrottler is charged by the
		// caller.
		if (!floodfillEnabled) return false;
		return !IsOperatorBlockedRouter (ident) && !IsRuntimeRouterBanned (ident);
	}

	uint64_t RouterInfoUsePolicy::LifetimeMs (const RouterInfo & router) const
	{
		if (!router.HasValidAddresses () || (router.GetCaps () & RouterInfo::eUnreachable)
			|| router.HasSSUIntroducers ())
			return JAVA_ROUTER_INFO_EXPIRATION_INTRODUCED;
		constexpr uint64_t maximum = NETDB_MAX_EXPIRATION_TIMEOUT * 1000ULL;
		constexpr uint64_t minimum = NETDB_FLOODFILL_EXPIRATION_TIMEOUT * 1000ULL;
		uint64_t lifetime = maximum;
		if (uptime >= NETDB_JAVA_UP_LONG_ENOUGH)
		{
			// Java 2.14.1 validate(): retain a small bootstrap set.
			// The separate persistence sweep owns disk retirement.
			if (population >= 40)
				lifetime = floodfill || population > 5000
					? minimum
					: std::min (maximum, minimum + (maximum - minimum) * NETDB_MIN_ROUTERS / (population + 1));
			if (!router.HasNTCP2Address ()) lifetime = std::min (lifetime, JAVA_ROUTER_INFO_EXPIRATION_SHORT);
		}
		return lifetime;
	}

	bool RouterInfoUsePolicy::IsCurrent (const RouterInfo & router) const
	{
		const auto published = router.GetTimestamp ();
		if (!published) return false;
		if (published > nowMs) return published - nowMs < NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000ULL;
		const auto age = nowMs - published;
		return age < JAVA_ROUTER_INFO_EXPIRATION_INTRODUCED || age < LifetimeMs (router);
	}

	bool RouterInfoUsePolicy::CanSelect (const RouterInfo & router) const
	{
		return !router.IsUnreachable () && router.HasValidAddresses () && IsCurrent (router);
	}

	bool RouterInfoUsePolicy::NeedsRefresh (const RouterInfo & router) const
	{
		const auto published = router.GetTimestamp ();
		if (!published || published > nowMs || !router.HasValidAddresses ()) return false;
		return nowMs - published >= std::min<uint64_t> (2 * 3600000, LifetimeMs (router) * 3 / 4);
	}

	RouterInfoUsePolicy NetDb::GetRouterUsePolicy () const
	{
		return { i2p::util::GetMillisecondsSinceEpoch (), i2p::context.GetUptime (),
			static_cast<size_t> (GetNumRouters ()), i2p::context.IsFloodfill () };
	}

	bool NetDb::HasUsableFloodfills (const RouterInfoUsePolicy & policy, size_t required) const
	{
		const auto local = i2p::context.GetRouterInfo ().GetRouterIdentity ();
		IdentHash start;
		start.Fill (0);
		std::lock_guard lock (m_FloodfillsMutex);
		if (!required || m_Floodfills.GetSize () < required) return false;
		// Traverse the live index without copying the RI table.
		// Stop at the threshold. Neither load nor create profiles.
		return m_Floodfills.FindClosest (start,
				   [&] (const auto & peer)
				   {
					   return peer && peer->IsFloodfill ()
						   && (!local || peer->GetIdentHash () != local->GetIdentHash ()) && policy.CanSelect (*peer)
						   && IsProfileReachable (*peer) && !IsBlockedRouterInfo (*peer) && --required == 0;
				   })
			!= nullptr;
	}

	RouterAgeStatus NetDb::GetRouterAgeStatus () const
	{
		const auto policy = GetRouterUsePolicy ();
		RouterAgeStatus result;
		if (auto requests = GetRequests ())
		{
			result.refreshSkipped = requests->GetSkippedRefreshes ();
			result.lookupHistory = requests->GetMissHistory ().Size ();
			result.lookupSuppressed = requests->GetMissHistory ().Hits ();
		}
		result.pressureEvictions = m_PressureEvictions.load (std::memory_order_relaxed);
		result.rejectedCapacity = m_RejectedStoreCap.load (std::memory_order_relaxed);
		result.rejectedPressure = m_RejectedPressure.load (std::memory_order_relaxed);
		result.rejectedRandom = m_RejectedRandom.load (std::memory_order_relaxed);
		for (const auto & router : GetRouterInfosSnapshot (NETDB_MAX_ROUTER_INFOS_FLOODFILL))
		{
			++result.sampled;
			const auto time = router->GetTimestamp ();
			if (time < policy.nowMs) result.oldestMs = std::max (result.oldestMs, policy.nowMs - time);
			if (!policy.IsCurrent (*router)) ++result.expired;
			if (policy.NeedsRefresh (*router)) ++result.refreshDue;
		}
		return result;
	}

	NetDb::NetDb ()
		: m_IsRunning (false)
		, m_AcceptUpdates (true)
		, m_Thread (nullptr)
		, m_Reseeder (nullptr)
		, m_Storage ("netDb", "r", "routerInfo-", "dat")
		, m_PersistProfiles (true)
		, m_NetDbPersistInterval (NETDB_MIN_PERSIST_INTERVAL * 1000LL)
		, m_LastExploratorySelectionUpdateTime (0)
		, m_Rng (i2p::util::GetRngSeed ())
	{
		// Stop() may discard callbacks even when Start() was never called.
		// Construct the shared runtime before this object's destructor is
		// registered so it remains alive throughout NetDb teardown.
		PrepareProfilesRuntime ();
	}

	NetDb::~NetDb ()
	{
		Stop ();
	}

	bool NetDb::Start ()
	{
		// A second Start() would destroy a joinable std::thread (and
		// therefore call std::terminate), so treat repeated starts as a
		// no-op. Serialize with Stop() because shutdown may come from another
		// thread.
		std::lock_guard<std::mutex> lifecycle (m_LifecycleMutex);
		if (m_IsRunning.load (std::memory_order_relaxed) || m_Thread) return true;
		{
			// A standalone administrative import may predate Start.
			// Join it before opening a new generation of cache state.
			std::lock_guard job (m_ReseedMutex);
			CloseUpdates ();
			if (m_ReseedThread) CancelReseedJob ();
			m_PriorPublicationMs = 0;
			m_DowntimeRequested.store (false);
			m_DowntimeProgress.store (false);
			m_Bootstrap.store (BootstrapPhase::Loading, std::memory_order_release);
		}
		auto stopBootstrap = modern::ScopeExit (
			[this] { m_Bootstrap.store (BootstrapPhase::Stopped, std::memory_order_release); });
		// Resolve against this startup generation before launching reseed
		// or accepting messages. Standalone databases never change the
		// process-wide transport policy.
		m_Families.LoadCertificates ();
		if (this == &netdb)
		{
			bool enabled = false;
			std::string families, routers;
			i2p::config::GetOption ("trust.enabled", enabled);
			if (enabled)
			{
				i2p::config::GetOption ("trust.family", families);
				i2p::config::GetOption ("trust.routers", routers);
			}
			if (!i2p::transport::transports.ConfigureTrustedRoutes (enabled, families, routers, m_Families))
			{
				LogPrint (eLogCritical, "NetDb: Invalid explicit route restrictions, startup refused");
				return false;
			}
		}
		// An unreadable cache is not evidence that the router needs
		// reseeding. Finish enumeration before opening any shared cache,
		// blocklist or request state for this generation.
		std::vector<std::string> files;
		if (!PrepareRouterInfoStorage (files))
		{
			LogPrint (eLogCritical, "NetDb: RouterInfo storage unavailable, startup refused");
			return false;
		}
		try
		{
			InitProfilesStorage ();
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogCritical, "NetDb: Profile storage unavailable, startup refused");
			return false;
		}
		auto revokeOnFailure = modern::ScopeExit (
			[this]
			{
				if (this == &netdb) StopOperatorBlocklist ();
				StopBlindingCachePersistence ();
			});
		// Storage readiness is established; load the fixed blind-cache
		// artifact before any maintenance writer can run.
		StartBlindingCachePersistence ();
		bool automatic = false, manual = false;
		i2p::config::GetOption ("floodfillauto", automatic);
		i2p::config::GetOption ("floodfill", manual);
		m_AutomaticFloodfill.store (automatic && !manual, std::memory_order_relaxed);
		{
			std::lock_guard lock (m_FloodfillHealthMutex);
			m_FloodfillHealth = { };
			m_HealthSignal.store (FloodfillHealth::Signal::NotSampled, std::memory_order_relaxed);
		}
		m_LastFloodfillChange = 0;
		m_SyncFloodfill = false;
		bool adaptiveAdmission = false;
		i2p::config::GetOption ("netdb.adaptiveadmission", adaptiveAdmission);
		m_AdaptiveAdmission.store (adaptiveAdmission, std::memory_order_relaxed);
		bool correctFloodfill = false;
		i2p::config::GetOption ("netdb.correctfloodfill", correctFloodfill);
		m_CorrectFloodfill.store (correctFloodfill, std::memory_order_relaxed);
		// Java Router.runRouter() reads the operator blocklist before netDb
		// startup. The process owner also controls explicit reloads.
		if (this == &netdb) LoadOperatorBlocklist ();
		if (!Load (files))
		{
			LogPrint (eLogCritical, "NetDb: RouterInfo read failed, startup refused");
			return false;
		}

		// Opening the request manager can fail before the netDb
		// thread exists. Close admission on every such exit.
		try
		{
			StartRouterServices ();
		}
		catch (...)
		{
			m_IsRunning.store (false, std::memory_order_relaxed);
			CloseUpdates ();
			std::shared_ptr<NetDbRequests> requests;
			{
				std::lock_guard lock (m_RequestsMutex);
				requests.swap (m_Requests);
			}
			if (requests) requests->Stop ();
			std::lock_guard job (m_ReseedMutex);
			CancelReseedJob ();
			m_ReseedVerifier.reset ();
			throw;
		}
		{
			std::lock_guard admission (m_QueueAdmissionMutex);
			m_AcceptMessages = true;
		}
		revokeOnFailure.dismiss ();
		stopBootstrap.dismiss ();
		return true;
	}

	void NetDb::StartRouterServices ()
	{
		// A complete inventory now permits reseed and request updates.
		m_AcceptUpdates.store (true, std::memory_order_relaxed);

		if (!GetRequests ())
		{
			auto requests = std::make_shared<NetDbRequests> ();
			{
				std::lock_guard<std::mutex> l (m_RequestsMutex);
				m_Requests = requests;
			}
			requests->Start ();
		}

		i2p::config::GetOption ("reseed.threshold", m_BootstrapThreshold);
		const bool bootstrap = GetNumRouters () < m_BootstrapThreshold || GetNumFloodfills () < NETDB_MIN_FLOODFILLS
			|| !GetRandomRouter (i2p::context.GetSharedRouterInfo (), false, false, false);

		// The request thread may already be running. Mutate the maps under
		// the same locks used by lookups and ClearRouterInfos; keep the
		// established router-info -> floodfill lock order.
		{
			auto ownRouter = i2p::context.GetSharedRouterInfo ();
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			auto it = m_RouterInfos.find (i2p::context.GetIdentHash ());
			if (it != m_RouterInfos.end ())
			{
				{
					std::lock_guard<std::mutex> lf (m_FloodfillsMutex);
					m_Floodfills.Remove (it->second->GetIdentHash ());
				}
				m_RouterInfos.erase (it);
			}
			m_RouterInfos.emplace (i2p::context.GetIdentHash (), ownRouter);
			if (i2p::context.IsFloodfill ())
			{
				std::lock_guard<std::mutex> lf (m_FloodfillsMutex);
				m_Floodfills.Insert (ownRouter);
			}
		}

		// Install our own entry before the downloader can import.
		// Only the discovery paths wait for the attempt to finish.
		const auto previous = context.TakePreviousPublicationMs ();
		if (bootstrap)
			Reseed ();
		else
		{
			std::lock_guard job (m_ReseedMutex);
			m_PriorPublicationMs = previous;
			m_DowntimeStart = i2p::util::GetMonotonicSeconds ();
			m_Bootstrap.store (BootstrapPhase::Ready, std::memory_order_release);
		}

		i2p::config::GetOption ("persist.profiles", m_PersistProfiles);

		int persistInterval = 0;
		i2p::config::GetOption ("persist.netdbinterval", persistInterval);
		if (persistInterval < NETDB_MIN_PERSIST_INTERVAL) persistInterval = NETDB_MIN_PERSIST_INTERVAL;
		if (persistInterval > NETDB_MAX_PERSIST_INTERVAL) persistInterval = NETDB_MAX_PERSIST_INTERVAL;
		m_NetDbPersistInterval = persistInterval * 1000LL;

		m_IsRunning.store (true, std::memory_order_relaxed);
		m_Thread = std::make_unique<std::thread> (std::bind (&NetDb::Run, this));
	}

	void NetDb::Stop ()
	{
		std::lock_guard<std::mutex> lifecycle (m_LifecycleMutex);
		if (this == &netdb && m_IsRunning.load ()) StopOperatorBlocklist ();
		{
			std::lock_guard<std::mutex> admission (m_QueueAdmissionMutex);
			m_AcceptMessages = false;
		}
		// Reject new RouterInfo/LeaseSet insertions before stopping the
		// worker so a handler racing with shutdown cannot populate the maps
		// again.
		const bool admittedUpdates = m_AcceptUpdates.load (std::memory_order_relaxed);
		CloseUpdates ();
		// Cancel and join the owned reseed job before the worker, the maps or
		// the storage are released. The job is cancellable at every phase, so
		// this does not wait for the retry budget.
		{
			std::lock_guard<std::mutex> reseed (m_ReseedMutex);
			m_PriorPublicationMs = 0;
			CancelReseedJob ();
			m_ReseedVerifier.reset ();
			m_Bootstrap.store (BootstrapPhase::Stopped, std::memory_order_release);
		}
		// Stop and join the worker before touching the request manager or the
		// containers it reads. The old order stopped requests and cleared
		// m_RouterInfos while Run() could still be using them.
		const bool wasRunning = m_IsRunning.exchange (false, std::memory_order_relaxed);
		{
			std::lock_guard lock (m_FloodfillHealthMutex);
			m_FloodfillHealth = { };
			m_HealthSignal.store (FloodfillHealth::Signal::NotSampled, std::memory_order_relaxed);
		}
		m_Queue.WakeForStop ();
		if (m_Thread)
		{
			if (m_Thread->joinable ()) m_Thread->join ();
			m_Thread.reset ();
		}
		// Messages queued while the worker was stopping cannot be handled any
		// more. Drop them so a later Start() does not process stale stores.
		std::list<std::shared_ptr<const I2NPMessage>> stale;
		m_Queue.GetWholeQueue (stale);
		m_Queue.ResetPressure ();
		{
			std::lock_guard<std::mutex> throttle (m_ThrottleMutex);
			m_LookupThrottle.clear ();
			m_FloodThrottle.clear ();
		}

		std::shared_ptr<NetDbRequests> requests;
		{
			std::lock_guard<std::mutex> l (m_RequestsMutex);
			requests.swap (m_Requests);
		}
		if (requests) requests->Stop ();

		// The profile and RouterInfo persistence helpers run on std::async
		// threads. Wait for them before clearing the maps or returning, so a
		// restart cannot Load() while an old PersistRouters() still owns the
		// same buffers and storage paths.
		auto waitFor = [] (std::future<void> & future, const char * name)
		{
			if (!future.valid ()) return;
			try
			{
				future.get ();
			}
			catch (...)
			{
				LogPrint (eLogError, "NetDb: ", name, " failed");
			}
		};
		waitFor (m_SavingProfiles, "profile save");
		waitFor (m_DeletingProfiles, "profile cleanup");
		waitFor (m_ApplyingProfileUpdates, "profile update");
		waitFor (m_PersistingRouters, "RouterInfo persistence");

		// The worker is joined, message admission is closed and the transport
		// producers that insert RouterInfos have been quiesced by the
		// embedding daemon, so a single final pass cannot race a new update.
		// Standalone imports can predate Start. A failed startup closed
		// admission before inventory and must never sweep its storage on
		// Stop, even if a previous standalone table is still present.
		if (wasRunning || (admittedUpdates && GetNumRouters () > 0))
		{
			try
			{
				SaveUpdated ();
			}
			catch (...)
			{
				LogPrint (eLogError, "NetDb: Failed to prepare final RouterInfo persistence");
			}
			waitFor (m_PersistingRouters, "final RouterInfo persistence");
		}

		if (wasRunning)
		{
			// The embedding daemon/API stops profile producers before
			// NetDb::Stop. Apply updates queued after the last periodic flush
			// before the final save.
			auto pendingProfileUpdates = i2p::data::FlushPostponedRouterProfileUpdates ();
			waitFor (pendingProfileUpdates, "final profile update");
			if (m_PersistProfiles) SaveProfiles ();
			auto cleanup = DeleteObsoleteProfiles ();
			waitFor (cleanup, "profile cleanup");
		}
		else
			// A failed/not-started NetDb must not carry stale queued callbacks
			// into a restart.
			i2p::data::DiscardPostponedRouterProfileUpdates ();
		// Clear even if the worker never reached the running state: Start()
		// may have loaded RouterInfos before a failure or stop request.
		ClearRouterInfos ();
		{
			std::lock_guard<std::mutex> l (m_LeaseSetsMutex);
			m_LeaseSets.clear ();
			m_LeaseSetOrder.clear ();
			m_LeaseSetOrderIndex.clear ();
		}
		// Leaf table: no LeaseSet or container lock is held here.
		ClearPendingLeaseSetLookups ();
		// Clear memory and tracking without I/O; a stopped generation
		// never writes, including from the destructor.
		StopBlindingCachePersistence ();
		{
			// Keep this separate from ClearRouterInfos(): the exploratory path
			// takes m_ExploratorySelectionMutex before m_RouterInfosMutex, so
			// clearing here preserves that lock order.
			std::lock_guard<std::mutex> l (m_ExploratorySelectionMutex);
			m_ExploratorySelection.clear ();
			m_LastExploratorySelectionUpdateTime = 0;
		}
	}

	void FloodfillHealth::Observe (const IdentHash & peer, int64_t delta, uint64_t now)
	{
		auto * slot = &m_Samples.front ();
		for (auto & sample : m_Samples)
		{
			if (sample && sample->peer == peer)
			{
				slot = &sample;
				break;
			}
			if (!sample || (*slot && sample->time < (*slot)->time)) slot = &sample;
		}
		*slot = Sample { peer, now, delta <= -10 ? -1 : (delta >= 10 ? 1 : 0) };
	}

	FloodfillHealth::Clock FloodfillHealth::CheckClock (const i2p::util::ClockStatus & clock, uint64_t nowMs)
	{
		const auto now = nowMs / 1000;
		int votes = 0, close = 0;
		for (auto & sample : m_Samples)
		{
			if (!sample) continue;
			if (now < sample->time || now - sample->time >= 900)
			{
				sample.reset ();
				continue;
			}
			votes += sample->band;
			if (!sample->band) ++close;
		}
		// A correction still being applied must not make a
		// skewed clock eligible. A lone peer has no veto.
		if (clock.appliedMs <= -10000 || clock.appliedMs >= 10000 || clock.targetMs <= -10000 || clock.targetMs >= 10000
			|| votes == 3 || votes == -3)
			return Clock::Skewed;
		return close == 3 || clock.HasRecentConsensus (nowMs) ? Clock::Healthy : Clock::Unknown;
	}

	bool FloodfillHealth::CheckTransit (uint64_t total, uint64_t now)
	{
		if (!m_Total || total < *m_Total || (m_LastTransit && now < *m_LastTransit))
			m_LastTransit.reset ();
		else if (total > *m_Total)
			m_LastTransit = now;
		m_Total = total;
		return m_LastTransit && now - *m_LastTransit < 900;
	}

	void NetDb::ObserveFloodfillClock (const IdentHash & peer, int64_t delta)
	{
		if (!IsAutomaticFloodfill ()) return;
		const auto local = context.GetIdentity ();
		if (!local || peer == local->GetIdentHash ()) return;
		std::lock_guard lock (m_FloodfillHealthMutex);
		if (m_IsRunning.load (std::memory_order_relaxed))
			m_FloodfillHealth.Observe (peer, delta, i2p::util::GetMonotonicSeconds ());
	}

	void NetDb::MonitorFloodfill (uint64_t now)
	{
		// Stop holds this lock while joining the worker. Never wait
		// for it here or allow a promotion after shutdown admission.
		std::unique_lock lifecycle (m_LifecycleMutex, std::try_to_lock);
		if (!lifecycle || !m_IsRunning.load (std::memory_order_relaxed) || !IsAutomaticFloodfill ()) return;
		const auto & local = context.GetRouterInfo ();
		const bool reachable = transports.IsRunning () && transports.IsOnline () && transports.IsBoundNTCP2 ()
			&& transports.IsBoundSSU2 () && !transports.RoutesRestricted () && context.GetStatus () == eRouterStatusOK
			&& local.IsEligibleFloodfill () && local.IsPublishedOn (RouterInfo::eNTCP2V4)
			&& local.IsPublishedOn (RouterInfo::eSSU2V4);
		const auto clockStatus = i2p::util::GetClockStatus ();
		const auto total = transports.GetTotalTransitTransmittedBytes ();
		FloodfillHealth::Clock clockHealth;
		bool recentTransit;
		{
			std::lock_guard lock (m_FloodfillHealthMutex);
			clockHealth = m_FloodfillHealth.CheckClock (clockStatus, i2p::util::GetMonotonicMilliseconds ());
			recentTransit = m_FloodfillHealth.CheckTransit (total, now);
		}
		const FloodfillConditions conditions { context.GetUptime (), context.GetTransitBandwidthLimit (),
			transports.GetNumConnectedPeers (), GetNumFloodfills (), reachable,
			local.GetCongestion () == RouterInfo::eLowCongestion, context.AcceptsTunnels (), context.IsHidden (),
			clockHealth, recentTransit };
		m_HealthSignal.store (conditions.Health (), std::memory_order_relaxed);
		const bool current = context.IsFloodfill ();
		const bool desired = conditions.ShouldParticipate (current, now, m_LastFloodfillChange);
		if (current != desired)
		{
			// Signing precedes publication of the effective role.
			// Retry index synchronization if save scheduling throws.
			m_SyncFloodfill = true;
			context.SetFloodfill (desired);
			m_LastFloodfillChange = now;
		}
		if (!m_SyncFloodfill) return;
		{
			std::lock_guard mapLock (m_RouterInfosMutex);
			auto own = m_RouterInfos.find (context.GetIdentHash ());
			if (own == m_RouterInfos.end () || own->second.get () != &local) return;
			std::lock_guard floodLock (m_FloodfillsMutex);
			m_Floodfills.Remove (own->first);
			if (context.IsFloodfill ()) m_Floodfills.Insert (own->second);
		}
		m_SyncFloodfill = false;
		// The ordinary publication timer retries dissemination.
		if (!context.IsHidden () && !context.IsLimitedConnectivity () && transports.IsRunning ()
			&& transports.IsOnline () && !transports.RoutesRestricted ())
			FloodRouterInfo (context.GetRouterInfoSnapshot ());
	}

	void NetDb::Run ()
	{
		i2p::util::SetThreadName ("NetDB");

		uint64_t lastManage = 0, lastLeaseSetManage = 0, nextFloodfillCheck = 0, nextTrim = 0, nextDowntimeCheck = 0;
		uint64_t lastProfilesCleanup = i2p::util::GetMonotonicMilliseconds (),
				 lastObsoleteProfilesCleanup = lastProfilesCleanup, lastApplyingProfileUpdates = lastProfilesCleanup;
		uint64_t lastBlindCachePersist = lastProfilesCleanup;
		int16_t profilesCleanupVariance = 0, obsoleteProfilesCleanVariance = 0, applyingProfileUpdatesVariance = 0;

		std::list<std::shared_ptr<const I2NPMessage>> msgs;
		while (m_IsRunning.load (std::memory_order_relaxed))
		{
			try
			{
				// Pull a new snapshot only after the retained batch is fully
				// consumed. Keeping the remainder preserves FIFO order across
				// bounded passes; new arrivals stay behind it in m_Queue.
				if (msgs.empty ())
				{
					const auto queueReady = m_Queue.WaitForData (std::chrono::seconds (1), m_IsRunning);
					if (!m_IsRunning.load (std::memory_order_relaxed)) break;
					if (queueReady) m_Queue.GetWholeQueue (msgs);
				}
				if (!msgs.empty ())
				{
					NetDbMessageBatch batch;
					while (!msgs.empty () && m_IsRunning.load (std::memory_order_relaxed) && batch.CanContinue ())
					{
						auto msg = msgs.front ();
						msgs.pop_front ();
						batch.Record ();
						if (!msg) continue;
						LogPrint (eLogDebug, "NetDb: Got request with type ", (int)msg->GetTypeID ());
						switch (msg->GetTypeID ())
						{
						case eI2NPDatabaseStore: HandleDatabaseStoreMsg (msg); break;
						case eI2NPDatabaseLookup: HandleDatabaseLookupMsg (msg); break;
						default: // WTF?
							LogPrint (eLogError, "NetDb: Unexpected message type ", (int)msg->GetTypeID ());
							//i2p::HandleI2NPMessage (msg);
						}
					}
				}
				if (!m_IsRunning.load (std::memory_order_relaxed)) break;
				const auto seconds = i2p::util::GetMonotonicSeconds ();
				if (seconds >= nextDowntimeCheck)
				{
					nextDowntimeCheck = seconds + 1;
					CheckDowntimeReseed (seconds);
					std::lock_guard job (m_ReseedMutex);
					if (!m_PriorPublicationMs) nextDowntimeCheck = UINT64_MAX;
				}
				if (seconds >= nextTrim
					&& i2p::util::RouterMemoryPressure ().Current () >= i2p::util::MemoryPressure::Elevated)
				{
					// Only detach free cells, retaining all active owners.
					m_RouterProfilesPool->CleanUpMt ();
					m_RouterInfoBuffersPool.CleanUpMt ();
					m_RouterInfoAddressesPool.CleanUpMt ();
					m_RouterInfoAddressVectorsPool.CleanUpMt ();
					m_IdentitiesPool.CleanUpMt ();
					nextTrim = seconds + 10;
				}
				if (IsAutomaticFloodfill () && seconds >= nextFloodfillCheck)
				{
					nextFloodfillCheck = seconds + 60;
					MonitorFloodfill (seconds);
				}

				// Transport-independent maintenance runs even while the
				// transports are offline or stopped.
				uint64_t mts = i2p::util::GetMonotonicMilliseconds ();
				const bool networkReady
					= i2p::transport::transports.IsOnline () && i2p::transport::transports.IsRunning ();
				if (networkReady && mts >= lastManage + m_NetDbPersistInterval)
				{
					if (lastManage) ManageRouterInfos ();
					lastManage = mts;
				}
				if (mts >= lastLeaseSetManage + m_NetDbPersistInterval)
				{
					// LeaseSet expiry and capacity cleanup are local and run
					// offline as well.
					if (lastLeaseSetManage) ManageLeaseSets ();
					lastLeaseSetManage = mts;
				}
				if (mts >= lastBlindCachePersist + NETDB_BLIND_CACHE_PERSIST_INTERVAL_MS)
				{
					// Coalesced dirty-revision save; the helper captures
					// the snapshot under the cache lock and writes unlocked.
					PersistBlindingCacheIfDirty ();
					lastBlindCachePersist = mts;
				}

				if (mts >= lastProfilesCleanup
						+ (uint64_t)(i2p::data::PEER_PROFILE_AUTOCLEAN_TIMEOUT + profilesCleanupVariance) * 1000)
				{
					m_RouterProfilesPool->CleanUpMt ();
					if (m_PersistProfiles)
					{
						bool isSaving = m_SavingProfiles.valid ();
						if (isSaving
							&& m_SavingProfiles.wait_for (std::chrono::seconds (0))
								== std::future_status::ready) // still active?
						{
							m_SavingProfiles.get ();
							isSaving = false;
						}
						if (!isSaving)
							m_SavingProfiles = PersistProfiles ();
						else
							LogPrint (eLogWarning, "NetDb: Can't persist profiles. Profiles are being saved to disk");
					}
					lastProfilesCleanup = mts;
					{
						std::lock_guard<std::mutex> l (m_RngMutex);
						profilesCleanupVariance = m_Rng () % i2p::data::PEER_PROFILE_AUTOCLEAN_VARIANCE;
					}
				}

				if (mts >= lastObsoleteProfilesCleanup
						+ (uint64_t)(i2p::data::PEER_PROFILE_OBSOLETE_PROFILES_CLEAN_TIMEOUT
							  + obsoleteProfilesCleanVariance)
							* 1000)
				{
					bool isDeleting = m_DeletingProfiles.valid ();
					if (isDeleting
						&& m_DeletingProfiles.wait_for (std::chrono::seconds (0))
							== std::future_status::ready) // still active?
					{
						m_DeletingProfiles.get ();
						isDeleting = false;
					}
					if (!isDeleting)
						m_DeletingProfiles = DeleteObsoleteProfiles ();
					else
						LogPrint (eLogWarning, "NetDb: Can't delete profiles. Profiles are being deleted from disk");
					lastObsoleteProfilesCleanup = mts;
					{
						std::lock_guard<std::mutex> l (m_RngMutex);
						obsoleteProfilesCleanVariance
							= m_Rng () % i2p::data::PEER_PROFILE_OBSOLETE_PROFILES_CLEAN_VARIANCE;
					}
				}
				if (mts >= lastApplyingProfileUpdates + i2p::data::PEER_PROFILE_APPLY_POSTPONED_TIMEOUT
						+ applyingProfileUpdatesVariance)
				{
					bool isApplying = m_ApplyingProfileUpdates.valid ();
					if (isApplying
						&& m_ApplyingProfileUpdates.wait_for (std::chrono::seconds (0))
							== std::future_status::ready) // still active?
					{
						m_ApplyingProfileUpdates.get ();
						isApplying = false;
					}
					if (!isApplying) m_ApplyingProfileUpdates = i2p::data::FlushPostponedRouterProfileUpdates ();
					lastApplyingProfileUpdates = mts;
					{
						std::lock_guard<std::mutex> l (m_RngMutex);
						applyingProfileUpdatesVariance
							= m_Rng () % i2p::data::PEER_PROFILE_APPLY_POSTPONED_TIMEOUT_VARIANCE;
					}
				}
			}
			catch (const std::bad_alloc &)
			{
				i2p::util::RouterMemoryPressure ().AllocationFailed ();
				break;
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "NetDb: Runtime exception: ", ex.what ());
			}
		}
	}

	std::shared_ptr<const RouterInfo> NetDb::AddRouterInfo (const uint8_t * buf, int len)
	{
		bool updated;
		return AddRouterInfo (buf, len, updated);
	}

	bool NetDb::FloodRouterInfo (std::shared_ptr<const RouterInfo> router)
	{
		if (!router || !m_AcceptUpdates.load (std::memory_order_relaxed)) return false;
		if (!GetRouterUsePolicy ().IsCurrent (*router)) return false;
		auto ident = router->GetIdentHash ();
		if (IsBlockedRouterInfo (*router))
		{
			LogPrint (eLogInfo, "NetDb: Not flooding blocklisted RouterInfo ", ident.ToBase64 ());
			return false;
		}
		auto msg = CreateDatabaseStoreMsg (std::move (router));
		if (!msg) return false;
		Flood (ident, std::move (msg));
		return true;
	}

	bool NetDb::FloodRouterInfoConditional (std::shared_ptr<const RouterInfo> router)
	{
		if (!router) return false;
		const auto ident = router->GetIdentHash ();
		if (!IsRouterInfoFloodAdmitted (i2p::context.IsFloodfill (), ident))
		{
			LogPrint (eLogDebug, "NetDb: RouterInfo flood refused for ", ident.ToBase64 ());
			return false;
		}
		// Java FloodThrottler: charge the per-key budget only when the
		// request would otherwise be forwarded, so a refused request cannot
		// consume it.
		if (ShouldThrottleFlood (ident))
		{
			LogPrint (eLogDebug, "NetDb: RouterInfo flood throttled for ", ident.ToBase64 ());
			return false;
		}
		return FloodRouterInfo (std::move (router));
	}

	std::shared_ptr<const RouterInfo> NetDb::AddRouterInfo (const uint8_t * buf, int len, bool & updated)
	{
		if (!buf || len <= 0 || static_cast<size_t> (len) > MAX_RI_BUFFER_SIZE)
		{
			updated = false;
			return nullptr;
		}
		IdentityEx identity;
		if (identity.FromBuffer (buf, len)) return AddRouterInfo (identity.GetIdentHash (), buf, len, updated);
		updated = false;
		return nullptr;
	}

	bool NetDb::AddRouterInfo (const IdentHash & ident, const uint8_t * buf, int len)
	{
		bool updated;
		if (!AddRouterInfo (ident, buf, len, updated)) updated = false;
		return updated;
	}

	std::shared_ptr<const RouterInfo> NetDb::AddRouterInfo (
		const IdentHash & ident, const uint8_t * buf, int len, bool & updated, RouterInfoStoreSource source,
		bool * structurallyValid)
	{
		updated = false;
		if (structurallyValid) *structurallyValid = false;
		// Scoped by HandleDatabaseStoreMsg for a direct DatabaseStore;
		// null for reseed and other internal inserts.
		const auto replyResponder = GetDatabaseStoreResponder ();
		if (!m_AcceptUpdates.load (std::memory_order_relaxed))
		{
			LogPrint (eLogWarning, "NetDb: RouterInfo rejected because NetDb is stopped: ", ident.ToBase64 ());
			return nullptr;
		}
		if (!buf || len <= 0 || static_cast<size_t> (len) > MAX_RI_BUFFER_SIZE) return nullptr;
		// The DatabaseStore key must be the hash of the RouterInfo identity.
		// Verify the binding before accepting or updating a cached entry.
		IdentityEx announcedIdentity;
		if (!announcedIdentity.FromBuffer (buf, len) || announcedIdentity.GetIdentHash () != ident)
		{
			LogPrint (eLogWarning, "NetDb: RouterInfo identity does not match store key ", ident.ToBase64 ());
			return nullptr;
		}
		// Operator blocklist: never store a blocklisted router hash, and
		// reject it before any map or profile work. Runtime bans are
		// administrative and in-memory, but a newly arriving RouterInfo for
		// one is still rejected.
		if (IsOperatorBlockedRouter (ident) || IsRuntimeRouterBanned (ident))
		{
			LogPrint (eLogInfo, "NetDb: RouterInfo from blocklisted router rejected ", ident.ToBase64 ());
			auto requests = GetRequests ();
			if (requests) requests->RequestComplete (ident, nullptr, replyResponder);
			return nullptr;
		}

		auto now = i2p::util::GetMillisecondsSinceEpoch ();
		std::shared_ptr<RouterInfo> r;
		uint64_t generation;
		{
			std::lock_guard lock (m_RouterInfosMutex);
			if (!m_AcceptUpdates.load (std::memory_order_relaxed)) return nullptr;
			generation = m_RouterInfoGeneration;
			auto current = m_RouterInfos.find (ident);
			if (current != m_RouterInfos.end ()) r = current->second;
		}
		source = ResolveRouterInfoStoreSource (source, r != nullptr);

		// Validate the candidate before changing the stored object. A
		// malformed, unreachable or far-future RouterInfo must not erase the
		// valid entry and a valid duplicate/older entry must still report
		// structural validity so its DatabaseStore receives an ACK.
		auto candidate = std::make_shared<RouterInfo> (buf, len);
		if (!candidate->GetRouterIdentity () || candidate->GetIdentHash () != ident
			|| !IsRouterInfoStoreValid (*candidate, now) || IsBlockedRouterInfo (*candidate))
		{
			LogPrint (eLogWarning, "NetDb: RouterInfo can't be updated ", ident.ToBase64 ());
			if (r)
			{
				auto requests = GetRequests ();
				if (requests) requests->RequestComplete (ident, r, replyResponder);
				return r;
			}
			auto requests = GetRequests ();
			if (requests) requests->RequestComplete (ident, nullptr, replyResponder);
			return nullptr;
		}
		if (structurallyValid) *structurallyValid = true;
		if (r && !r->IsNewer (buf, len))
		{
			r->CancelBufferToDelete (); // since an update received
			if (CheckLogLevel (eLogDebug)) LogPrint (eLogDebug, "NetDb: RouterInfo is older: ", ident.ToBase64 ());
			auto requests = GetRequests ();
			if (requests) requests->RequestComplete (ident, r, replyResponder);
			return r;
		}

		// Only an unsolicited publication is sampled, independent of
		// wire reply-token presence. Never charge updates, matched lookup
		// replies, reseed or transport handshakes. Draw outside map locks,
		// then recheck key membership below.
		bool shed = false, drawFailed = false;
		if (source == RouterInfoStoreSource::UnsolicitedPublication && !r
			&& m_AdaptiveAdmission.load (std::memory_order_relaxed))
		{
			const auto time = candidate->GetTimestamp ();
			const auto weight
				= RouterStoreDropWeight (GetNumRouters (), i2p::context.IsFloodfill (), now > time ? now - time : 0);
			if (weight)
			{
				try
				{
					shed = i2p::crypto::RandomBelow (128) < weight;
				}
				catch (const std::runtime_error &)
				{
					drawFailed = true;
				}
			}
		}

		std::shared_ptr<RouterInfo> stored;
		bool wasFloodfill = false;
		bool overCapacity = false;
		{
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			// Verification ran without the map lock. Stop or a new
			// startup may have retired this admission in the meantime.
			if (!m_AcceptUpdates.load (std::memory_order_relaxed) || generation != m_RouterInfoGeneration)
				return nullptr;
			auto it = m_RouterInfos.find (ident);
			if (it == m_RouterInfos.end ())
			{
				// Hard cap for a new, unsolicited entry. An update of an existing
				// key is always allowed, and reseed (whose inserts are bounded by
				// the verified SU3 payload) bypasses the cap so bootstrap cannot be
				// starved by a flooded map. Java bounds memory with a probabilistic
				// store pdrop instead; this deterministic cap is not a full
				// reproduction, but it cannot drop an existing entry either.
				const size_t limit
					= i2p::context.IsFloodfill () ? NETDB_MAX_ROUTER_INFOS_FLOODFILL : NETDB_MAX_ROUTER_INFOS;
				if (m_RouterInfos.size () >= limit && source != RouterInfoStoreSource::Reseed)
				{
					overCapacity = true;
				}
				else
				{
					if (drawFailed || shed)
					{
						auto & counter = drawFailed ? m_RejectedRandom : m_RejectedPressure;
						counter.fetch_add (1, std::memory_order_relaxed);
						return nullptr;
					}
					// The entry was removed while the candidate was being parsed.
					stored = candidate;
					m_RouterInfos.emplace (ident, stored);
					updated = true;
				}
			}
			else if (!it->second)
			{
				stored = candidate;
				it->second = stored;
				updated = true;
			}
			else
			{
				stored = it->second;
				wasFloodfill = stored->IsFloodfill ();
				if (stored->IsNewer (buf, len))
				{
					// Install the already-validated candidate instead of calling
					// Update() on the published object: signature verification and
					// policy stay outside this lock, and a reader sees exactly one
					// generation. Existing shared_ptr holders keep the previous
					// descriptor, which is the same rule the LeaseSet path uses.
					stored = candidate;
					it->second = stored;
					updated = true;
				}
				else // another thread stored the same or a newer RI first
					stored->CancelBufferToDelete ();
			}
			// Publish both indexes in map-before-DHT order so a
			// concurrent replacement cannot retain an older peer.
			if (updated && (wasFloodfill || stored->IsFloodfill ()))
			{
				// Rebuild floodfill membership from the new RI. In particular,
				// a router that still declares 'f' but is no longer eligible
				// must be removed instead of staying selectable forever.
				std::lock_guard<std::mutex> floodLock (m_FloodfillsMutex);
				m_Floodfills.Remove (ident);
				if (stored->IsFloodfill ())
				{
					if (stored->IsEligibleFloodfill ())
					{
						// Do not create or load a profile while holding
						// m_FloodfillsMutex: an absent profile is simply not real.
						auto profile = stored->GetProfileIfExists ();
						if (m_Floodfills.GetSize () < NETDB_NUM_FLOODFILLS_THRESHOLD || (profile && profile->IsReal ()))
							m_Floodfills.Insert (stored);
						else
							stored->ResetFloodfill ();
					}
					else
						stored->ResetFloodfill (); // declared floodfill but not eligible
				}
			}
		}

		if (overCapacity)
		{
			// Count every rejection but only log the first and every 256th, so a
			// store flood cannot turn the drop path into a log flood.
			const auto rejected = m_RejectedStoreCap.fetch_add (1, std::memory_order_relaxed) + 1;
			if (rejected == 1 || !(rejected % 256))
				LogPrint (eLogInfo, "NetDb: RouterInfo store cap reached, dropping new entry ", ident.ToBase64 (), " (",
					rejected, " dropped)");
			auto requests = GetRequests ();
			if (requests) requests->RequestComplete (ident, r, replyResponder);
			return r;
		}

		if (updated)
		{
			if (source != RouterInfoStoreSource::Reseed) m_DowntimeProgress.store (true);
			if (CheckLogLevel (eLogInfo)) LogPrint (eLogInfo, "NetDb: RouterInfo updated: ", ident.ToBase64 ());
		}
		// take care about requested destination
		auto requests = GetRequests ();
		if (requests) requests->RequestComplete (ident, stored, replyResponder);
		return stored;
	}

	size_t NetDb::GetLeaseSetCacheLimitLocked () const
	{
		if (m_LeaseSetCapOverride) return m_LeaseSetCapOverride;
		return LeaseSetCacheLimit (i2p::context.IsFloodfill ());
	}

	void NetDb::EraseLeaseSetOrderLocked (const IdentHash & ident)
	{
		auto index = m_LeaseSetOrderIndex.find (ident);
		if (index == m_LeaseSetOrderIndex.end ()) return;
		m_LeaseSetOrder.erase (index->second);
		m_LeaseSetOrderIndex.erase (index);
	}

	void NetDb::RemoveLeaseSetLocked (const IdentHash & ident)
	{
		EraseLeaseSetOrderLocked (ident);
		m_LeaseSets.erase (ident);
	}

	void NetDb::PurgeExpiredLeaseSetsLocked (uint64_t now, const IdentHash * protectedKey)
	{
		for (auto it = m_LeaseSets.begin (); it != m_LeaseSets.end ();)
		{
			if ((!protectedKey || it->first != *protectedKey)
				&& (!it->second.leaseSet || IsLeaseSetExpiredOrInvalid (*it->second.leaseSet, now)))
			{
				EraseLeaseSetOrderLocked (it->first);
				it = m_LeaseSets.erase (it);
				m_LeaseSetExpired.fetch_add (1, std::memory_order_relaxed);
			}
			else
				++it;
		}
	}

	void NetDb::TrimLeaseSetsToCapLocked (size_t limit, const IdentHash * protectedKey)
	{
		// The map stores remote DatabaseStore entries only; local
		// LeaseSets belong to LeaseSetDestination. The just-installed key
		// is protected so a replacement is never its own victim. RAR
		// entries are never aggressive-eviction victims; if only RAR
		// entries remain, stop over the nominal cap.
		while (m_LeaseSets.size () > limit)
		{
			const IdentHash * victim = nullptr;
			for (auto it = m_LeaseSetOrder.begin (); it != m_LeaseSetOrder.end (); ++it)
			{
				const auto & key = std::get<2> (*it);
				if (protectedKey && key == *protectedKey) continue;
				auto stored = m_LeaseSets.find (key);
				if (stored == m_LeaseSets.end ()) continue;
				if (stored->second.receipt.receivedAsReply) continue;
				victim = &key;
				break;
			}
			if (!victim) return;
			// Copy the key before removing the iterator from the index.
			const IdentHash ident = *victim;
			RemoveLeaseSetLocked (ident);
			m_LeaseSetEvictions.fetch_add (1, std::memory_order_relaxed);
		}
	}

	bool NetDb::InstallLeaseSetLocked (const IdentHash & ident, std::shared_ptr<LeaseSet> leaseSet,
		const LeaseSetReceipt & receipt, uint64_t now, bool locallyDecrypted)
	{
		if (!leaseSet) return false;
		const auto limit = GetLeaseSetCacheLimitLocked ();
		if (!limit) return false;
		auto it = m_LeaseSets.find (ident);
		// Inserting the optional inner must never evict its authenticated
		// outer or another network entry to make space.
		if (locallyDecrypted && (m_LeaseSets.size () > limit
			|| (m_LeaseSets.size () == limit && it == m_LeaseSets.end ())))
			return false;
		if (it == m_LeaseSets.end ())
		{
			if (m_LeaseSets.size () >= limit)
			{
				// First reclaim invalid or expired entries, then retire the
				// oldest non-RAR remote entries until the new key fits.
				PurgeExpiredLeaseSetsLocked (now);
				if (m_LeaseSets.size () >= limit) TrimLeaseSetsToCapLocked (limit - 1, &ident);
			}
			if (m_LeaseSets.size () >= limit) return false;
			it = m_LeaseSets.emplace (ident, LeaseSetCacheEntry { leaseSet, receipt, locallyDecrypted }).first;
		}
		else
		{
			// Replacement keeps the same map slot; never evict the key just
			// replaced to make room for itself.
			EraseLeaseSetOrderLocked (ident);
			it->second.leaseSet = std::move (leaseSet);
			it->second.receipt = receipt;
			it->second.locallyDecrypted = locallyDecrypted;
		}
		if (m_LeaseSets.size () > limit)
		{
			// The role may have changed to a smaller cap since the last
			// insertion. Keep the current key and trim the rest.
			PurgeExpiredLeaseSetsLocked (now, &ident);
			TrimLeaseSetsToCapLocked (limit, &ident);
		}
		const auto sequence = ++m_LeaseSetNextSequence;
		const auto expiration = it->second.leaseSet->GetExpirationTime ();
		auto [order, inserted] = m_LeaseSetOrder.emplace (LeaseSetOrderKey { expiration, sequence, ident });
		(void)inserted;
		m_LeaseSetOrderIndex[ident] = order;
		return true;
	}

	bool NetDb::AddLeaseSet (const IdentHash & ident, const uint8_t * buf, int len)
	{
		return AddLeaseSet (ident, buf, len, MakeLeaseSetDatabaseStoreReceipt (false));
	}

	bool NetDb::AddLeaseSet (const IdentHash & ident, const uint8_t * buf, int len, const LeaseSetReceipt & receipt)
	{
		return StoreLeaseSet (ident, buf, len, receipt).outcome == LeaseSetStoreOutcome::Installed;
	}

	NetDb::LeaseSetStoreResult NetDb::StoreLeaseSet (const IdentHash & ident, const uint8_t * buf, int len,
		const LeaseSetReceipt & receipt, PendingLeaseSetLookupClaim * lookupClaim)
	{
		LeaseSetStoreResult result;
		if (!m_AcceptUpdates.load (std::memory_order_relaxed))
		{
			LogPrint (eLogWarning, "NetDb: LeaseSet rejected while stopped");
			return result;
		}
		if (!buf || len <= 0 || ident.IsZero ()) return result;
		// Build and verify a candidate before touching the cached object or
		// its receipt. Java merges DatabaseEntry metadata before validation;
		// native validates first and merges only accepted candidates.
		auto leaseSet = std::make_shared<LeaseSet> (buf, len, false); // we don't need leases in netdb
		auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (!leaseSet->IsValid () || !leaseSet->GetIdentity () || leaseSet->GetIdentity ()->GetIdentHash () != ident
			|| !IsLeaseSetCurrentForNetDb (*leaseSet, now)
			|| leaseSet->GetEarliestLeaseDate () + LEASESET_MAX_LEASE_AGE <= now)
		{
			LogPrint (eLogError, "NetDb: LeaseSet is invalid or does not match its store key");
			return result;
		}

		LeaseSetReceipt effectiveReceipt = receipt;
		if (lookupClaim)
		{
			*lookupClaim = PendingLeaseSetLookupClaim { };
			if (auto claim = ClaimPendingLeaseSetLookup (ident))
			{
				*lookupClaim = *claim;
				effectiveReceipt = MakeLeaseSetDatabaseStoreReceipt (true);
			}
			else
				effectiveReceipt = MakeLeaseSetDatabaseStoreReceipt (false);
		}
		// LS1 is always public. Only LS2 carries a publication flag.
		std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
		if (!m_AcceptUpdates.load (std::memory_order_relaxed)) return result;
		auto it = m_LeaseSets.find (ident);
		if (it != m_LeaseSets.end ())
		{
			if (!it->second.leaseSet) return result;
			if (!IsLeaseSetNewer (*leaseSet, *it->second.leaseSet))
			{
				// Java isNewer(): LS1 uses the earliest lease date; a valid
				// stored entry is never evicted by an older or replayed
				// replacement, but its receipt flags still merge.
				if (!it->second.MergeReceipt (*leaseSet, effectiveReceipt)) return result;
				LogPrint (eLogDebug, "NetDb: Duplicate or older LeaseSet");
				result.outcome = LeaseSetStoreOutcome::Duplicate;
				result.leaseSet = it->second.leaseSet;
				return result;
			}
		}
		if (!InstallLeaseSetLocked (ident, leaseSet, effectiveReceipt, now)) return result;
		LogPrint (eLogDebug, "NetDb: LeaseSet installed");
		result.outcome = LeaseSetStoreOutcome::Installed;
		result.leaseSet = leaseSet;
		return result;
	}

	bool NetDb::SyncBlindingCache () const
	{
		char date[9] { };
		i2p::util::GetCurrentDate (date);
		const std::string_view currentDate (date, 8);
		if (m_BlindCache.CurrentDate () != currentDate)
		{
			if (!m_BlindCache.Rollover (currentDate)) return false;
		}
		m_BlindCache.Prune (i2p::util::GetSecondsSinceEpoch ());
		return true;
	}

	void NetDb::StartBlindingCachePersistence ()
	{
		m_BlindCache.Clear ();
		m_BlindCachePersistenceActive = true;
		m_BlindCacheWriteSuppressed = false;
		m_BlindCachePersistedRevision = 0;
		m_BlindCacheLastSerializeFailureRevision = ~uint64_t { 0 };
		if (!m_BlindCache.RolloverToCurrentDate ())
		{
			m_BlindCacheWriteSuppressed = true;
			m_BlindCachePersistedRevision = m_BlindCache.StateRevision ();
			LogPrint (eLogWarning, "NetDb: Blind cache date rollover failed; persistence disabled");
			return;
		}
		std::vector<uint8_t> bytes;
		auto wipe = modern::ScopeExit (
			[&bytes] () noexcept
			{
				if (!bytes.empty ()) OPENSSL_cleanse (bytes.data (), bytes.size ());
			});
		const auto status = ReadBlindCacheStorage (bytes);
		const uint64_t nowSeconds = i2p::util::GetSecondsSinceEpoch ();
		BlindCachePersistedLoadResult result;
		if (status == BlindCacheStorageReadStatus::Absent)
		{
			result = m_BlindCache.LoadPersisted ({ }, nowSeconds);
			if (result.rejected)
			{
				m_BlindCache.Clear ();
				m_BlindCacheWriteSuppressed = true;
				m_BlindCachePersistedRevision = m_BlindCache.StateRevision ();
				LogPrint (eLogWarning, "NetDb: Empty blind cache load failed; persistence disabled");
				return;
			}
			m_BlindCachePersistedRevision = result.revision;
			return;
		}
		if (status == BlindCacheStorageReadStatus::Error)
		{
			m_BlindCache.Clear ();
			m_BlindCacheWriteSuppressed = true;
			m_BlindCachePersistedRevision = m_BlindCache.StateRevision ();
			LogPrint (eLogWarning, "NetDb: Blind cache read failed; persistence disabled");
			return;
		}
		result = m_BlindCache.LoadPersisted (
			std::string_view (reinterpret_cast<const char *> (bytes.data ()), bytes.size ()), nowSeconds);
		const bool invalid
			= result.rejected || result.malformed || result.unsupported || result.oversizedLines || result.overflow;
		if (invalid)
		{
			// Fail closed: discard parsed state and never overwrite the
			// damaged file with a partial replacement during this run.
			m_BlindCache.Clear ();
			m_BlindCacheWriteSuppressed = true;
			m_BlindCachePersistedRevision = m_BlindCache.StateRevision ();
			LogPrint (eLogWarning, "NetDb: Blind cache persistence disabled: ", result.malformed, " malformed, ",
				result.unsupported, " unsupported, ", result.oversizedLines, " oversized, ", result.overflow,
				" overflow");
			return;
		}
		m_BlindCachePersistedRevision = result.revision;
		if (result.loaded || result.expired)
			LogPrint (eLogInfo, "NetDb: Loaded ", result.loaded, " blind cache entries (", result.expired, " expired)");
	}

	void NetDb::StopBlindingCachePersistence ()
	{
		// No I/O: the maintenance thread is joined before Stop clears
		// state, so a stopped or destructor generation cannot write.
		m_BlindCache.Clear ();
		m_BlindCachePersistenceActive = false;
		m_BlindCacheWriteSuppressed = false;
		m_BlindCachePersistedRevision = 0;
		m_BlindCacheLastSerializeFailureRevision = ~uint64_t { 0 };
	}

	bool NetDb::PersistBlindingCacheIfDirty ()
	{
		if (!m_BlindCachePersistenceActive || m_BlindCacheWriteSuppressed) return false;
		const uint64_t expected = m_BlindCache.StateRevision ();
		if (expected == m_BlindCachePersistedRevision) return false;
		// Revision and entries are captured together under the cache
		// lock; serialization, validation and artifact I/O run unlocked.
		auto snapshot = m_BlindCache.CapturePersistedSnapshot ();
		if (snapshot.revision == m_BlindCachePersistedRevision) return false;
		SecureBytes serialized;
		if (!m_BlindCache.SerializePersisted (snapshot, serialized))
		{
			if (m_BlindCacheLastSerializeFailureRevision != snapshot.revision)
			{
				m_BlindCacheLastSerializeFailureRevision = snapshot.revision;
				LogPrint (eLogWarning,
					"NetDb: Blind cache persistence skipped: "
					"an entry cannot be represented");
			}
			return false;
		}
		if (serialized.empty () || serialized.size () > BLIND_CACHE_STORAGE_MAX) return false;
		if (!WriteArtifact (StorageArtifact::BlindCacheFile, BLIND_CACHE_STORAGE_LEAF, serialized.view ()))
			return false;
		m_BlindCacheLastSerializeFailureRevision = ~uint64_t { 0 };
		if (snapshot.revision > m_BlindCachePersistedRevision) m_BlindCachePersistedRevision = snapshot.revision;
		return true;
	}

	bool NetDb::AddBlindingInfo (const BlindCacheUpdate & update)
	{
		if (!SyncBlindingCache ()) return false;
		return m_BlindCache.AddOrUpdate (update);
	}

	std::optional<BlindCacheEntry> NetDb::FindBlindingInfoBySigningKey (
		SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey) const
	{
		if (!SyncBlindingCache ()) return std::nullopt;
		return m_BlindCache.GetBySigningKey (unblindedSigType, unblindedPublicKey);
	}

	std::optional<BlindCacheEntry> NetDb::FindBlindingInfoByDestinationHash (const IdentHash & destinationHash) const
	{
		if (!SyncBlindingCache ()) return std::nullopt;
		return m_BlindCache.GetByDestinationHash (destinationHash);
	}

	std::optional<BlindCacheEntry> NetDb::FindBlindingInfoByBlindedStoreHash (const IdentHash & storeHash) const
	{
		if (!SyncBlindingCache ()) return std::nullopt;
		return m_BlindCache.GetByBlindedStoreHash (storeHash);
	}

	bool NetDb::SetBlindedDestination (
		std::shared_ptr<const IdentityEx> destination, bool createIfMissing, uint64_t date, uint64_t expiration)
	{
		if (!SyncBlindingCache ()) return false;
		return m_BlindCache.SetBlindedDestination (std::move (destination), createIfMissing, date, expiration);
	}

	bool NetDb::RemoveBlindingInfo (SigningKeyType unblindedSigType, std::span<const uint8_t> unblindedPublicKey)
	{
		if (!SyncBlindingCache ()) return false;
		return m_BlindCache.Remove (unblindedSigType, unblindedPublicKey);
	}

	size_t NetDb::GetBlindingInfoCount () const
	{
		(void)SyncBlindingCache ();
		return m_BlindCache.Size ();
	}

	void NetDb::ClearBlindingInfos ()
	{
		m_BlindCache.Clear ();
	}

	bool NetDb::AddLeaseSet2 (const IdentHash & ident, const uint8_t * buf, int len, uint8_t storeType)
	{
		return AddLeaseSet2 (ident, buf, len, storeType, MakeLeaseSetDatabaseStoreReceipt (false));
	}

	bool NetDb::AddLeaseSet2 (
		const IdentHash & ident, const uint8_t * buf, int len, uint8_t storeType, const LeaseSetReceipt & receipt)
	{
		return StoreLeaseSet2 (ident, buf, len, storeType, receipt).outcome == LeaseSetStoreOutcome::Installed;
	}

	NetDb::LeaseSetStoreResult NetDb::StoreLeaseSet2 (const IdentHash & ident, const uint8_t * buf, int len,
		uint8_t storeType, const LeaseSetReceipt & receipt, PendingLeaseSetLookupClaim * lookupClaim)
	{
		LeaseSetStoreResult result;
		if (!m_AcceptUpdates.load (std::memory_order_relaxed))
		{
			LogPrint (eLogWarning, "NetDb: LeaseSet2 rejected while stopped");
			return result;
		}
		if (!buf || len <= 0 || ident.IsZero ()) return result;
		if (storeType != NETDB_STORE_TYPE_STANDARD_LEASESET2 && storeType != NETDB_STORE_TYPE_ENCRYPTED_LEASESET2
			&& storeType != NETDB_STORE_TYPE_META_LEASESET2)
		{
			LogPrint (eLogWarning, "NetDb: Unsupported LeaseSet2 store type ", (int)storeType);
			return result;
		}
		auto leaseSet = std::make_shared<LeaseSet2> (storeType, buf, len, false); // we don't need leases in netdb
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (!leaseSet->IsValid ())
		{
			LogPrint (eLogError, "NetDb: LeaseSet2 validation failed");
			return result;
		}
		// Standard and Meta LS2 use the destination hash, encrypted LS2 uses
		// SHA256(blinded sig type || blinded public key). Never accept a
		// valid entry under the wrong store key.
		if (!leaseSet->IsStoreKey (ident))
		{
			LogPrint (eLogError, "NetDb: LeaseSet2 does not match its store key");
			return result;
		}
		// Validate public and freshness before merging receipt flags. Java
		// merges DatabaseEntry metadata first; native validates the
		// candidate first so a rejected store cannot change cached state.
		if (!(leaseSet->IsPublic () && IsLeaseSetCurrentForNetDb (*leaseSet, now)))
		{
			LogPrint (eLogWarning, "NetDb: Unpublished or expired LeaseSet2 received");
			return result;
		}
		// Decryption and cache lookup run outside m_LeaseSetsMutex. A missing
		// entry, incomplete auth material or any decryption failure keeps
		// the outer-only store behavior and never mutates unrelated state.
		std::shared_ptr<LeaseSet2> decrypted;
		std::shared_ptr<LeaseSet2> decryptedInner;
		if (storeType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		{
			if (auto entry = FindBlindingInfoByBlindedStoreHash (ident))
			{
				if (!DecryptLeaseSet2FromCache (buf, static_cast<size_t> (len), *entry, decrypted, decryptedInner))
				{
					decrypted.reset ();
					decryptedInner.reset ();
				}
			}
		}
		LeaseSetReceipt effectiveReceipt = receipt;
		if (lookupClaim)
		{
			*lookupClaim = PendingLeaseSetLookupClaim { };
			if (auto claim = ClaimPendingLeaseSetLookup (ident))
			{
				*lookupClaim = *claim;
				effectiveReceipt = MakeLeaseSetDatabaseStoreReceipt (true);
			}
			else
				effectiveReceipt = MakeLeaseSetDatabaseStoreReceipt (false);
		}
		std::shared_ptr<const IdentityEx> attachDestination;
		bool createBlindingDestination = false;
		{
			std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
			if (!m_AcceptUpdates.load (std::memory_order_relaxed)) return result;
			auto it = m_LeaseSets.find (ident);
			bool replace = it == m_LeaseSets.end () || !it->second.leaseSet;
			if (!replace)
			{
				// Java isNewer(): two LS2 entries compare the signed published
				// timestamp; an LS1/LS2 mix compares the earliest lease date.
				replace = IsLeaseSetNewer (*leaseSet, *it->second.leaseSet);
			}
			if (!replace)
			{
				// Valid duplicate or older candidate: merge receipt flags and
				// retain the existing object, order entry and expiry.
				if (it != m_LeaseSets.end () && it->second.leaseSet)
				{
					if (!it->second.MergeReceipt (*leaseSet, effectiveReceipt)) return result;
					result.outcome = LeaseSetStoreOutcome::Duplicate;
					result.leaseSet = it->second.leaseSet;
				}
				return result;
			}
			if (!InstallLeaseSetLocked (ident, leaseSet, effectiveReceipt, now)) return result;
			result.outcome = LeaseSetStoreOutcome::Installed;
			result.leaseSet = leaseSet;
			if (storeType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
			{
				if (decrypted && decryptedInner)
				{
					const auto innerIdentity = decryptedInner->GetIdentity ();
					if (innerIdentity && decryptedInner->IsPublic ()
						&& IsLeaseSetCurrentForNetDb (*decryptedInner, now))
					{
						// Attach the verified inner destination to the reverse
						// cache entry even if a newer inner LeaseSet already
						// owns the destination hash.
						attachDestination = innerIdentity;
						const IdentHash innerKey = innerIdentity->GetIdentHash ();
						auto innerIt = m_LeaseSets.find (innerKey);
						bool innerReplace = innerIt == m_LeaseSets.end () || !innerIt->second.leaseSet
							|| IsLeaseSetNewer (*decryptedInner, *innerIt->second.leaseSet);
						// The decrypted inner entry is a fresh local derivative,
						// not a received DatabaseStore: default all-false receipt.
						if (innerReplace && innerKey != ident)
							InstallLeaseSetLocked (innerKey, decryptedInner, LeaseSetReceipt { }, now, true);
					}
				}
			}
			else if (leaseSet->IsPublishedEncrypted ())
			{
				attachDestination = leaseSet->GetIdentity ();
				createBlindingDestination = attachDestination != nullptr;
			}
		}
		LogPrint (eLogDebug, "NetDb: LeaseSet2 installed, type=", int (storeType));
		if (attachDestination && m_AcceptUpdates.load (std::memory_order_relaxed))
			SetBlindedDestination (std::move (attachDestination), createBlindingDestination);
		return result;
	}

	std::optional<NetDb::PendingLeaseSetLookupClaim> NetDb::ClaimPendingLeaseSetLookup (const IdentHash & ident)
	{
		if (ident.IsZero ()) return std::nullopt;
		const auto now = std::chrono::steady_clock::now ();
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		auto it = m_PendingLeaseSetLookups.find (ident);
		if (it == m_PendingLeaseSetLookups.end ()) return std::nullopt;
		if (now >= it->second.deadline)
		{
			m_PendingLeaseSetLookups.erase (it);
			return std::nullopt;
		}
		PendingLeaseSetLookupClaim claim { it->second.generation, it->second.deadline };
		m_PendingLeaseSetLookups.erase (it);
		return claim;
	}

	bool NetDb::RestorePendingLeaseSetLookup (const IdentHash & ident, const PendingLeaseSetLookupClaim & claim)
	{
		if (ident.IsZero () || !claim.generation || !m_AcceptUpdates.load (std::memory_order_relaxed)) return false;
		const auto now = std::chrono::steady_clock::now ();
		if (now >= claim.deadline) return false;
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		if (m_PendingLeaseSetLookups.contains (ident)
			|| m_PendingLeaseSetLookups.size () >= MAX_NUM_PENDING_LEASESET_LOOKUPS)
			return false;
		return m_PendingLeaseSetLookups.emplace (ident, PendingLeaseSetLookup { claim.generation, claim.deadline }).second;
	}

	std::optional<uint64_t> NetDb::BeginPendingLeaseSetLookup (
		const IdentHash & ident, std::chrono::steady_clock::time_point deadline)
	{
		if (ident.IsZero ()) return std::nullopt;
		// Leaf lock only: no other NetDb lock, validation or callback.
		const auto now = std::chrono::steady_clock::now ();
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		auto existing = m_PendingLeaseSetLookups.find (ident);
		if (existing != m_PendingLeaseSetLookups.end () && now < existing->second.deadline) return std::nullopt;
		if (deadline <= now) return std::nullopt;
		for (auto it = m_PendingLeaseSetLookups.begin (); it != m_PendingLeaseSetLookups.end ();)
		{
			if (now >= it->second.deadline)
				it = m_PendingLeaseSetLookups.erase (it);
			else
				++it;
		}
		if (m_PendingLeaseSetLookups.size () >= MAX_NUM_PENDING_LEASESET_LOOKUPS) return std::nullopt;
		if (m_PendingLeaseSetLookupGeneration == std::numeric_limits<uint64_t>::max ())
			return std::nullopt; // fail closed, never reuse a generation
		const uint64_t generation = m_PendingLeaseSetLookupGeneration + 1;
		auto [it, inserted] = m_PendingLeaseSetLookups.emplace (ident, PendingLeaseSetLookup { generation, deadline });
		(void)it;
		if (!inserted) return std::nullopt;
		m_PendingLeaseSetLookupGeneration = generation;
		return generation;
	}

	std::optional<uint64_t> NetDb::GetPendingLeaseSetLookupGeneration (
		const IdentHash & ident, std::chrono::steady_clock::time_point now) const
	{
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		auto it = m_PendingLeaseSetLookups.find (ident);
		if (it == m_PendingLeaseSetLookups.end () || now >= it->second.deadline) return std::nullopt;
		return it->second.generation;
	}

	bool NetDb::CompletePendingLeaseSetLookup (
		const IdentHash & ident, uint64_t generation, std::chrono::steady_clock::time_point now)
	{
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		auto it = m_PendingLeaseSetLookups.find (ident);
		if (it == m_PendingLeaseSetLookups.end () || it->second.generation != generation || now >= it->second.deadline)
			return false;
		m_PendingLeaseSetLookups.erase (it);
		return true;
	}

	bool NetDb::CancelPendingLeaseSetLookup (const IdentHash & ident, uint64_t generation)
	{
		const auto now = std::chrono::steady_clock::now ();
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		auto it = m_PendingLeaseSetLookups.find (ident);
		if (it == m_PendingLeaseSetLookups.end () || it->second.generation != generation || now >= it->second.deadline)
			return false;
		m_PendingLeaseSetLookups.erase (it);
		return true;
	}

	size_t NetDb::ExpirePendingLeaseSetLookups (std::chrono::steady_clock::time_point now)
	{
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		size_t expired = 0;
		for (auto it = m_PendingLeaseSetLookups.begin (); it != m_PendingLeaseSetLookups.end ();)
		{
			if (now >= it->second.deadline)
			{
				it = m_PendingLeaseSetLookups.erase (it);
				++expired;
			}
			else
				++it;
		}
		return expired;
	}

	void NetDb::ClearPendingLeaseSetLookups ()
	{
		std::lock_guard lock (m_PendingLeaseSetLookupsMutex);
		m_PendingLeaseSetLookups.clear ();
		// m_PendingLeaseSetLookupGeneration is intentionally retained.
	}

	std::shared_ptr<RouterInfo> NetDb::FindRouter (const IdentHash & ident) const
	{
		auto router = FindStoredRouter (ident);
		if (!router || router.get () == &i2p::context.GetRouterInfo ()) return router;
		return GetRouterUsePolicy ().IsCurrent (*router) && !IsBlockedRouterInfo (*router) ? router : nullptr;
	}

	std::shared_ptr<RouterInfo> NetDb::FindStoredRouter (const IdentHash & ident) const
	{
		std::lock_guard<std::mutex> l (m_RouterInfosMutex);
		auto it = m_RouterInfos.find (ident);
		if (it != m_RouterInfos.end ())
			return it->second;
		else
			return nullptr;
	}

	std::shared_ptr<LeaseSet> NetDb::FindLeaseSet (const IdentHash & destination) const
	{
		std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
		auto it = m_LeaseSets.find (destination);
		if (it != m_LeaseSets.end ())
			return it->second.leaseSet;
		else
			return nullptr;
	}

	std::optional<LeaseSetReceipt> NetDb::GetLeaseSetReceipt (const IdentHash & destination) const
	{
		std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
		auto it = m_LeaseSets.find (destination);
		if (it == m_LeaseSets.end () || !it->second.leaseSet) return std::nullopt;
		return it->second.receipt;
	}

	size_t NetDb::GetNumPublishedLeaseSets () const
	{
		std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
		size_t count = 0;
		for (const auto & entry : m_LeaseSets)
		{
			if (entry.second.leaseSet && IsLeaseSetPublished (*entry.second.leaseSet, entry.second.receipt)) ++count;
		}
		return count;
	}

	std::shared_ptr<LeaseSet> NetDb::FindAnswerableLeaseSetForLookup (const IdentHash & ident, uint64_t nowMs) const
	{
		std::shared_ptr<LeaseSet> leaseSet;
		LeaseSetReceipt receipt;
		{
			std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
			auto it = m_LeaseSets.find (ident);
			if (it == m_LeaseSets.end () || !it->second.leaseSet) return nullptr;
			leaseSet = it->second.leaseSet;
			receipt = it->second.receipt;
		}
		if (!IsLeaseSetPublished (*leaseSet, receipt)) return nullptr;
		if (!IsLeaseSetCurrentForNetDb (*leaseSet, nowMs)) return nullptr;
		return leaseSet;
	}

	std::shared_ptr<RouterProfile> NetDb::FindRouterProfile (const IdentHash & ident) const
	{
		if (!m_PersistProfiles) return nullptr;

		auto router = FindStoredRouter (ident);
		return router ? router->GetProfile () : nullptr;
	}

	void NetDb::SetUnreachable (const IdentHash & ident, bool unreachable)
	{
		auto r = FindStoredRouter (ident);
		if (r)
		{
			r->SetUnreachable (unreachable);
			auto profile = r->GetProfile ();
			if (profile)
			{
				profile->Unreachable (unreachable);
				if (!unreachable && r->IsDeclaredFloodfill () && !r->IsFloodfill () && r->IsEligibleFloodfill ()
					&& profile->IsReal ())
				{
					std::lock_guard mapLock (m_RouterInfosMutex);
					auto current = m_RouterInfos.find (ident);
					if (current == m_RouterInfos.end () || current->second != r) return;
					r->SetFloodfill ();
					std::lock_guard<std::mutex> l (m_FloodfillsMutex);
					m_Floodfills.Insert (r);
				}
			}
		}
	}

	void NetDb::ExcludeReachableTransports (
		const IdentHash & ident, RouterInfo::CompatibleTransports compatibleTransports)
	{
		auto r = FindStoredRouter (ident);
		if (r)
		{
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			r->ExcludeReachableTransports (compatibleTransports);
		}
	}

	bool NetDb::ImportReseedRouter (const uint8_t * buf, int len)
	{
		// Only the bounded reseed importer may bypass the store cap.
		// Ordinary traffic can arrive while a download is running.
		IdentityEx identity;
		if (!buf || len <= 0 || static_cast<size_t> (len) > MAX_RI_BUFFER_SIZE || !identity.FromBuffer (buf, len))
			return false;
		if (auto local = context.GetIdentity (); local && identity.GetIdentHash () == local->GetIdentHash ())
			return false;
		bool updated = false;
		AddRouterInfo (identity.GetIdentHash (), buf, len, updated, RouterInfoStoreSource::Reseed);
		return updated;
	}

	void NetDb::CheckDowntimeReseed (uint64_t steady)
	{
		const auto clock = i2p::util::GetClockStatus ();
		FloodfillHealth::Clock health;
		{
			std::lock_guard lock (m_FloodfillHealthMutex);
			health = m_FloodfillHealth.CheckClock (clock, i2p::util::GetMonotonicMilliseconds ());
		}
		const bool permitted = transports.IsOnline () && !transports.RoutesRestricted () && !context.IsHidden ()
			&& !context.IsLimitedConnectivity ();
		AssessDowntime (steady, i2p::util::GetMillisecondsSinceEpoch (), transports.GetNumConnectedPeers () != 0,
			permitted, health);
	}

	void NetDb::AssessDowntime (
		uint64_t steady, uint64_t wallMs, bool progress, bool permitted, FloodfillHealth::Clock clock)
	{
		constexpr uint64_t minimum = 60ULL * 24 * 60 * 60 * 1000;
		std::lock_guard job (m_ReseedMutex);
		if (!m_PriorPublicationMs) return;
		if (progress || m_DowntimeProgress.load () || !permitted || steady < m_DowntimeStart
			|| steady - m_DowntimeStart > 120 || GetBootstrapPhase () != BootstrapPhase::Ready
			|| !m_AcceptUpdates.load () || !IsReseedEnabled ())
		{
			m_PriorPublicationMs = 0;
			return;
		}
		if (steady - m_DowntimeStart < 60 || clock != FloodfillHealth::Clock::Healthy) return;
		const auto previous = std::exchange (m_PriorPublicationMs, 0);
		if (wallMs < previous || wallMs - previous < minimum) return;
		// Keep discovery running. Configured proxy, verifier and
		// cancellation remain under the ordinary reseed owner.
		if (StartReseedLocked ())
		{
			m_DowntimeRequested.store (true);
			LogPrint (eLogInfo, "NetDb: Reseeding after prolonged inactivity");
		}
	}

	void NetDb::Reseed ()
	{
		std::lock_guard lock (m_ReseedMutex);
		if (!m_AcceptUpdates.load (std::memory_order_relaxed) || m_IsReseeding.load (std::memory_order_relaxed)) return;
		m_Bootstrap.store (BootstrapPhase::Fetching, std::memory_order_release);
		try
		{
			if (StartReseedLocked ()) return;
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "NetDb: Failed to start bootstrap");
		}
		m_Bootstrap.store (BootstrapPhase::Degraded, std::memory_order_release);
	}

	bool NetDb::RequestReseed ()
	{
		std::lock_guard<std::mutex> lock (m_ReseedMutex);
		if (IsBootstrapping ()) return false;
		// StartReseedLocked() publishes the Disabled state and returns false
		// when reseed is disabled, and refuses a second request while a job
		// runs.
		return StartReseedLocked ();
	}

	bool NetDb::RequestLocalReseed (ReseedSource source, std::string document)
	{
		if (source != ReseedSource::Document && source != ReseedSource::Inbox) return false;
		if ((source == ReseedSource::Inbox) != document.empty () || document.size () > MAX_LOCAL_RESEED_BYTES)
			return false;
		std::lock_guard lock (m_ReseedMutex);
		return !IsBootstrapping () && StartReseedLocked (source, std::move (document));
	}

	void NetDb::CloseUpdates ()
	{
		// Let an admitted batch finish before closing the store.
		std::lock_guard delivery (m_ReseedDeliveryMutex);
		std::lock_guard routers (m_RouterInfosMutex);
		m_AcceptUpdates.store (false, std::memory_order_relaxed);
		++m_RouterInfoGeneration;
	}

	bool NetDb::AdmitReseedDelivery ()
	{
		std::lock_guard lock (m_ReseedStateMutex);
		if (m_ReseedCancelled) return false;
		m_ReseedState.request.clear ();
		return true;
	}

	bool NetDb::CancelReseed (std::string_view request)
	{
		std::unique_lock job (m_ReseedMutex, std::try_to_lock);
		if (!job || !m_ReseedThread || request.size () != 32) return false;
		{
			std::lock_guard state (m_ReseedStateMutex);
			if (m_ReseedState.phase != ReseedPhase::Running || m_ReseedState.request != request) return false;
			m_ReseedCancelled = true;
			m_ReseedState.request.clear ();
		}
		// A successor cannot inherit this job's stop source. Invoke
		// stop callbacks outside both lifecycle and state locks.
		auto stop = m_ReseedThread->get_stop_source ();
		job.unlock ();
		stop.request_stop ();
		return true;
	}

	bool NetDb::SetReseedVerifier (std::shared_ptr<ReseedVerifier> verifier)
	{
		std::lock_guard lifecycle (m_LifecycleMutex);
		std::lock_guard lock (m_ReseedMutex);
		if (m_IsRunning.load () || m_ReseedThread || (verifier && m_ReseedVerifier)) return false;
		m_ReseedVerifier.swap (verifier);
		return true;
	}

	bool NetDb::HasReseedVerifier ()
	{
		std::lock_guard lock (m_ReseedMutex);
		return static_cast<bool> (m_ReseedVerifier);
	}

	TrustInventory NetDb::GetReseedTrust () const
	{
		TrustInventory result;
		{
			std::lock_guard lock (m_ReseedStateMutex);
			result = m_ReseedTrust;
		}
		result.Refresh ();
		return result;
	}

	ReseedState NetDb::GetReseedState () const
	{
		// The job only publishes through m_ReseedStateMutex under this short
		// copy, so an administrative reader never waits for the job itself.
		// The enabled flag follows the live `reseed.disable` switch so a
		// status view cannot report a stale policy.
		ReseedState state;
		{
			std::lock_guard<std::mutex> lock (m_ReseedStateMutex);
			state = m_ReseedState;
		}
		state.enabled = IsReseedEnabled ();
		return state;
	}

	void NetDb::SetReseedTestHooks (const ReseedTestHooks & hooks)
	{
		std::lock_guard<std::mutex> lock (m_ReseedMutex);
		m_ReseedHooks = hooks;
	}

	bool NetDb::StartReseedLocked (ReseedSource source, std::string document)
	{
		if (!IsReseedEnabled ())
		{
			std::lock_guard<std::mutex> state (m_ReseedStateMutex);
			m_ReseedState.phase = ReseedPhase::Disabled;
			m_ReseedState.enabled = false;
			SetReseedStateReason (m_ReseedState.lastError, "disabled");
			return false;
		}
		if (!m_AcceptUpdates.load (std::memory_order_relaxed)) return false;
		// A second request while the job runs is refused instead of queued.
		if (m_IsReseeding.load (std::memory_order_relaxed)) return false;
		m_PriorPublicationMs = 0;
		// The previous job has published !m_IsReseeding, so joining it here
		// cannot block on the job: the job never takes m_ReseedMutex.
		if (m_ReseedThread)
		{
			if (m_ReseedThread->joinable ()) m_ReseedThread->join ();
			m_ReseedThread.reset ();
		}
		try
		{
			m_Reseeder = std::make_unique<Reseeder> (m_ReseedVerifier);
			m_Reseeder->m_OwnedJob = true;
			std::array<uint8_t, 16> random { };
			i2p::crypto::FillRandomBytes (random);
			std::string request;
			constexpr std::string_view hex = "0123456789abcdef";
			for (const auto byte : random)
			{
				request.push_back (hex[byte >> 4]);
				request.push_back (hex[byte & 15]);
			}
			if (m_ReseedHooks.fetch) m_Reseeder->SetFetchHookForTesting (m_ReseedHooks.fetch);
			if (m_ReseedHooks.nowMs) m_Reseeder->SetClockForTesting (m_ReseedHooks.nowMs);
			if (m_ReseedHooks.overrideSources) m_Reseeder->SetSourcesForTesting (m_ReseedHooks.sources);
			// A reseed always targets its own netDb, never a global singleton
			// reached from another instance.
			m_Reseeder->SetNetDbForTesting (this);
			{
				std::lock_guard<std::mutex> state (m_ReseedStateMutex);
				m_ReseedState.phase = ReseedPhase::Running;
				m_ReseedState.request = std::move (request);
				m_ReseedCancelled = false;
				m_ReseedTrust = { };
				m_ReseedState.source = source;
				m_ReseedState.isolated = static_cast<bool> (m_ReseedVerifier);
				m_ReseedState.imported = m_ReseedState.skippedStale = 0;
				m_ReseedState.enabled = true;
				++m_ReseedState.attempts;
				m_ReseedState.lastAttemptMs = i2p::util::GetMillisecondsSinceEpoch ();
				m_ReseedState.lastError.clear ();
			}
			m_IsReseeding.store (true, std::memory_order_relaxed);
			auto * reseeder = m_Reseeder.get ();
			m_ReseedThread = std::make_unique<std::jthread> (
				[this, reseeder, source, document = std::move (document), before = m_ReseedHooks.beforeImport] (
					std::stop_token token) mutable
				{
					if (before)
					{
						try
						{
							before (token);
						}
						catch (...)
						{
							reseeder = nullptr;
						}
					}
					RunReseedJob (reseeder, std::move (token), source, std::move (document));
				});
		}
		catch (...)
		{
			m_IsReseeding.store (false, std::memory_order_relaxed);
			m_Reseeder.reset ();
			m_ReseedThread.reset ();
			std::lock_guard<std::mutex> state (m_ReseedStateMutex);
			m_ReseedState.phase = ReseedPhase::Failed;
			m_ReseedState.request.clear ();
			SetReseedStateReason (m_ReseedState.lastError, "start");
			throw;
		}
		return true;
	}

	void NetDb::RunReseedJob (Reseeder * reseeder, std::stop_token token, ReseedSource source, std::string document)
	{
		i2p::util::SetThreadName ("Reseed");
		ReseedResult result;
		if (reseeder && !token.stop_requested ())
		{
			try
			{
				reseeder->LoadJobCertificates (token);
				{
					std::lock_guard lock (m_ReseedStateMutex);
					m_ReseedTrust = reseeder->GetTrustInventory ();
				}
				result = source == ReseedSource::Configured
					? reseeder->Bootstrap (token)
					: reseeder->ImportLocal (source, std::move (document), token);
			}
			catch (const std::exception &)
			{
				LogPrint (eLogError, "NetDb: Reseed failed");
				SetReseedStateReason (result.error, "exception");
			}
			catch (...)
			{
				LogPrint (eLogError, "NetDb: Reseed failed with an unknown error");
				SetReseedStateReason (result.error, "exception");
			}
		}
		else
			SetReseedStateReason (result.error, "start");
		PublishReseedCompletion (result, result.cancelled || token.stop_requested ());
	}

	void NetDb::PublishReseedCompletion (const ReseedResult & result, bool cancelled)
	{
		{
			std::lock_guard<std::mutex> lock (m_ReseedStateMutex);
			m_ReseedState.imported = result.imported;
			cancelled = cancelled || m_ReseedCancelled;
			m_ReseedState.request.clear ();
			m_ReseedState.skippedStale = result.skippedStale;
			// `enabled` was published by StartReseedLocked(); this completion
			// path deliberately avoids a configuration read so it also runs
			// while the process is tearing down.
			if (cancelled)
			{
				m_ReseedState.phase = ReseedPhase::Failed;
				SetReseedStateReason (m_ReseedState.lastError, "cancelled");
			}
			else if (result.imported > 0)
			{
				m_ReseedState.phase = ReseedPhase::Succeeded;
				++m_ReseedState.succeeded;
				m_ReseedState.lastSuccessMs = i2p::util::GetMillisecondsSinceEpoch ();
				m_ReseedState.lastError.clear ();
			}
			else
			{
				m_ReseedState.phase = ReseedPhase::Failed;
				SetReseedStateReason (m_ReseedState.lastError, result.error.empty () ? "no server" : result.error);
			}
		}
		if (GetBootstrapPhase () == BootstrapPhase::Fetching)
		{
			// The local entry is not a usable remote peer. Completing
			// a download does not imply a sufficient peer set.
			const bool ready = !cancelled && result.imported > 0 && GetNumRouters () > m_BootstrapThreshold
				&& GetNumFloodfills () >= NETDB_MIN_FLOODFILLS;
			m_Bootstrap.store (ready ? BootstrapPhase::Ready : BootstrapPhase::Degraded, std::memory_order_release);
		}
		// Publish completion last: a caller that observed !m_IsReseeding may
		// join this thread, so nothing in this function may touch the job.
		m_IsReseeding.store (false, std::memory_order_release);
	}

	void NetDb::CancelReseedJob ()
	{
		// m_ReseedMutex is held by the caller. Requesting and joining under
		// the same lock keeps a concurrent RequestReseed() from starting a
		// new job between the two steps.
		if (m_ReseedThread)
		{
			m_ReseedThread->request_stop ();
			if (m_ReseedThread->joinable ()) m_ReseedThread->join ();
			m_ReseedThread.reset ();
		}
		m_Reseeder.reset ();
		m_IsReseeding.store (false, std::memory_order_release);
		// Stop()/destruction must not read the configuration: the option
		// map's static lifetime is not ordered against the netDb singleton.
		// The published flag from the last start is authoritative here.
		std::lock_guard<std::mutex> lock (m_ReseedStateMutex);
		m_ReseedState.phase = m_ReseedState.enabled ? ReseedPhase::Idle : ReseedPhase::Disabled;
		m_ReseedState.lastError.clear ();
	}

	void NetDb::ReseedFromFloodfill (const RouterInfo & ri, int numRouters, int numFloodfills)
	{
		LogPrint (eLogInfo, "NetDB: Reseeding from floodfill ", ri.GetIdentHashBase64 ());
		std::list<std::shared_ptr<i2p::I2NPMessage>> requests;

		i2p::data::IdentHash ourIdent = i2p::context.GetIdentHash ();
		i2p::data::IdentHash ih = ri.GetIdentHash ();
		i2p::data::IdentHash randomIdent;

		// make floodfill lookups
		while (numFloodfills > 0)
		{
			if (!randomIdent.Randomize ()) throw std::runtime_error ("NetDb: Lookup identity randomness unavailable");
			auto msg = i2p::CreateRouterInfoDatabaseLookupMsg (randomIdent, ourIdent, 0, false);
			requests.push_back (msg);
			numFloodfills--;
		}

		// make regular router lookups
		while (numRouters > 0)
		{
			if (!randomIdent.Randomize ()) throw std::runtime_error ("NetDb: Lookup identity randomness unavailable");
			auto msg = i2p::CreateRouterInfoDatabaseLookupMsg (randomIdent, ourIdent, 0, true);
			requests.push_back (msg);
			numRouters--;
		}

		// send them off
		i2p::transport::transports.SendMessages (ih, std::move (requests));
	}

	RouterInfoFileKind NetDb::ClassifyStoredRouterInfo (const std::string & path, std::string & ident) const
	{
		const auto kind = ClassifyRouterInfoFile (path, ident);
		if (kind == RouterInfoFileKind::Foreign) return kind;
		std::string target;
		if (kind == RouterInfoFileKind::Staging)
		{
			target = path.substr (0, path.rfind (ROUTER_INFO_STAGING_MARKER) + ROUTER_INFO_FILE_SUFFIX.size ());
			if (ClassifyRouterInfoFile (target, ident) != RouterInfoFileKind::Load) return RouterInfoFileKind::Foreign;
		}
		std::lock_guard lock (m_StorageMutex);
		return m_Storage.MatchesPath (target.empty () ? path : target, ident) ? kind : RouterInfoFileKind::Foreign;
	}

	static std::shared_ptr<RouterInfo> ReadStoredRouterInfo (
		const std::string & path, const std::string & ident, bool delegated)
	{
		if (delegated) return RouterInfo::ReadFromArtifact (ident);
		if (RequiresArtifactStorage ()) return nullptr;
		auto result = std::make_shared<RouterInfo> (path);
		// A refused or short read leaves no buffer. A fully read but
		// invalid descriptor still carries the bytes that failed parsing.
		return result->GetSharedBuffer () ? result : nullptr;
	}

	bool NetDb::Load (const std::vector<std::string> & files)
	{
		const auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		const bool delegated = RequiresArtifactStorage ();
		decltype (m_RouterInfos) loaded;
		std::vector<std::string> removals;
		for (const auto & path : files)
		{
			std::string fileIdent;
			const auto kind = ClassifyStoredRouterInfo (path, fileIdent);
			if (kind == RouterInfoFileKind::Foreign) continue;
			if (kind == RouterInfoFileKind::Staging)
			{
				// Worker staging slots are never owned by the core.
				if (!delegated) removals.push_back (path);
				continue;
			}
			auto r = ReadStoredRouterInfo (path, fileIdent, delegated);
			if (!r) return false;
			if (r->GetRouterIdentity () && r->GetIdentHashBase64 () == fileIdent)
			{
				// Keep blocked entries for a later startup after unblocking.
				if (IsBlockedRouterInfo (*r)) continue;
				// A recently introduced peer can still be publishing its addresses.
				const auto published = r->GetTimestamp ();
				if (!r->IsUnreachable ()
					&& (r->HasValidAddresses () || ts < published + JAVA_ROUTER_INFO_EXPIRATION_INTRODUCED)
					&& ts < published + 24 * 60 * 60 * NETDB_MAX_OFFLINE_EXPIRATION_TIMEOUT * 1000LL
					&& ts + NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL > published
					&& (r->GetVersion () >= NETDB_MIN_ALLOWED_VERSION || r->IsHighBandwidth ()))
				{
					r->DeleteBuffer ();
					loaded.emplace (r->GetIdentHash (), r);
					continue;
				}
			}
			removals.push_back (delegated ? fileIdent : path);
		}
		// Finish every read before allowing any cleanup. A removal
		// refusal is nonfatal, but losing storage authority also
		// invalidates the snapshot, even during the last removal.
		size_t failedRemovals = 0;
		for (const auto & target : removals)
		{
			if (delegated != RequiresArtifactStorage ()) return false;
			if (delegated ? !RemoveArtifact (StorageArtifact::RouterInfoCache, target)
						  : i2p::fs::RemoveRegularFile (target) == i2p::fs::FileRemoval::Error)
				++failedRemovals;
		}
		if (delegated != RequiresArtifactStorage ()) return false;
		{
			std::lock_guard routers (m_RouterInfosMutex);
			std::lock_guard floodfills (m_FloodfillsMutex);
			m_RouterInfos.swap (loaded);
			m_Floodfills.Clear ();
			for (const auto & entry : m_RouterInfos)
				if (entry.second->IsFloodfill () && entry.second->IsEligibleFloodfill ())
					m_Floodfills.Insert (entry.second);
		}
		if (failedRemovals) LogPrint (eLogWarning, "NetDb: Failed to remove ", failedRemovals, " stale cache files");
		LogPrint (eLogInfo, "NetDb: ", GetNumRouters (), " routers loaded (", GetNumFloodfills (), " floodfills)");
		return true;
	}

	std::vector<std::shared_ptr<const RouterInfo>> NetDb::GetRouterInfosSnapshot (size_t max) const
	{
		std::vector<std::shared_ptr<const RouterInfo>> routers;
		if (!max) return routers;
		std::lock_guard<std::mutex> lock (m_RouterInfosMutex);
		routers.reserve (std::min (max, m_RouterInfos.size ()));
		for (const auto & [ident, router] : m_RouterInfos)
		{
			(void)ident;
			if (routers.size () >= max) break;
			if (router) routers.push_back (router);
		}
		return routers;
	}

	std::vector<std::pair<IdentHash, std::shared_ptr<LeaseSet>>> NetDb::GetLeaseSetsSnapshot (size_t max) const
	{
		std::vector<std::pair<IdentHash, std::shared_ptr<LeaseSet>>> leaseSets;
		if (!max) return leaseSets;
		std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
		leaseSets.reserve (std::min (max, m_LeaseSets.size ()));
		for (const auto & [ident, entry] : m_LeaseSets)
		{
			if (leaseSets.size () >= max) break;
			if (entry.leaseSet) leaseSets.emplace_back (ident, entry.leaseSet);
		}
		return leaseSets;
	}

	std::vector<std::pair<uint8_t, uint32_t>> NetDb::GetLeaseMetadata (size_t max) const
	{
		std::vector<std::pair<uint8_t, uint32_t>> rows;
		if (!max) return rows;
		std::lock_guard lock (m_LeaseSetsMutex);
		rows.reserve (std::min (max, m_LeaseSets.size ()));
		for (const auto & entry : m_LeaseSets)
		{
			const auto & ls = entry.second.leaseSet;
			if (ls) rows.emplace_back (ls->GetStoreType (), ls->GetPublishedTimestamp ());
			if (rows.size () == max) break;
		}
		return rows;
	}

	LeaseSetCacheStatus NetDb::GetLeaseSetCacheStatus () const
	{
		LeaseSetCacheStatus status;
		{
			std::lock_guard lock (m_LeaseSetsMutex);
			status.depth = m_LeaseSets.size ();
			status.capacity = GetLeaseSetCacheLimitLocked ();
		}
		status.evictions = m_LeaseSetEvictions.load (std::memory_order_relaxed);
		status.expired = m_LeaseSetExpired.load (std::memory_order_relaxed);
		return status;
	}

	void NetDb::VisitLeaseSets (LeaseSetVisitor v)
	{
		// Callbacks may call back into NetDb. Snapshot under the lock and run
		// the visitor without holding a container mutex.
		std::vector<std::pair<IdentHash, std::shared_ptr<LeaseSet>>> leaseSets;
		{
			std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
			leaseSets.reserve (m_LeaseSets.size ());
			for (const auto & entry : m_LeaseSets)
				if (entry.second.leaseSet) leaseSets.emplace_back (entry.first, entry.second.leaseSet);
		}
		for (const auto & entry : leaseSets) v (entry.first, entry.second);
	}

	void NetDb::VisitStoredRouterInfos (RouterInfoVisitor v)
	{
		// HashedStorage::Iterate is not synchronized and invokes the visitor
		// synchronously. Snapshot the file list under m_StorageMutex and run
		// the (potentially re-entrant) visitor outside it.
		std::vector<std::string> files;
		{
			std::lock_guard<std::mutex> storage (m_StorageMutex);
			if (!m_Storage.Traverse (files))
			{
				LogPrint (eLogWarning, "NetDb: Could not enumerate stored RouterInfos");
				return;
			}
		}
		const bool delegated = RequiresArtifactStorage ();
		for (const auto & filename : files)
		{
			std::string ident;
			if (ClassifyStoredRouterInfo (filename, ident) != RouterInfoFileKind::Load) continue;
			auto ri = ReadStoredRouterInfo (filename, ident, delegated);
			if (ri && ri->GetRouterIdentity () && !ri->IsUnreachable () && ri->GetIdentHashBase64 () == ident) v (ri);
		}
	}

	void NetDb::VisitRouterInfos (RouterInfoVisitor v)
	{
		// As VisitLeaseSets(): do not hold m_RouterInfosMutex across
		// arbitrary visitor code, which may insert, erase or call
		// FindRouter().
		std::vector<std::shared_ptr<const RouterInfo>> routers;
		{
			std::lock_guard<std::mutex> lock (m_RouterInfosMutex);
			routers.reserve (m_RouterInfos.size ());
			for (const auto & item : m_RouterInfos) routers.push_back (item.second);
		}
		for (const auto & router : routers) v (router);
	}

	size_t NetDb::VisitRandomRouterInfos (RouterInfoFilter filter, RouterInfoVisitor v, size_t n)
	{
		if (!n) return 0;
		auto sample = GetRouterInfosSnapshot (NETDB_MAX_ROUTER_INFOS_FLOODFILL);
		{
			std::lock_guard rng (m_RngMutex);
			std::shuffle (sample.begin (), sample.end (), m_Rng);
		}
		const auto policy = GetRouterUsePolicy ();
		size_t visited = 0;
		for (const auto & router : sample)
		{
			if (!policy.CanSelect (*router) || !filter (router)) continue;
			if (FindRouter (router->GetIdentHash ()) != router) continue;
			v (router);
			if (++visited == n) break;
		}
		return visited;
	}

	bool NetDb::PrepareRouterInfoStorage (std::vector<std::string> & files)
	{
		std::lock_guard<std::mutex> storage (m_StorageMutex);
		const auto & root = i2p::fs::GetDataDir ();
		if (root.empty () || root.find ('\0') != root.npos) return false;
		m_Storage.SetPlace (root);
		// A delegated worker provisions its own root and creates
		// shards on write. Enumeration never creates them for it.
		if (!RequiresArtifactStorage () && !m_Storage.Init (i2p::data::GetBase64SubstitutionTable ())) return false;
		return m_Storage.Traverse (files);
	}

	void NetDb::RetryRouterInfo (const std::shared_ptr<RouterInfo> & source)
	{
		std::lock_guard lock (m_RouterInfosMutex);
		auto current = m_RouterInfos.find (source->GetIdentHash ());
		if (current == m_RouterInfos.end () || current->second != source) return;
		source->CancelBufferToDelete ();
		source->SetUpdated (true);
	}

	bool NetDb::RemoveUnreachable (const std::shared_ptr<RouterInfo> & candidate, size_t & removedFloodfills,
		std::list<std::string> & removals)
	{
		const auto & ident = candidate->GetIdentHash ();
		std::list<std::string> staged { ident.ToBase64 () };
		std::lock_guard lock (m_RouterInfosMutex);
		auto current = m_RouterInfos.find (ident);
		if (current == m_RouterInfos.end () || current->second != candidate || !candidate->IsUnreachable ())
			return false;
		// Commit both indexes and the disk request for the same
		// owner. A later generation owns a separate decision.
		std::lock_guard floodLock (m_FloodfillsMutex);
		if (m_Floodfills.Remove (ident)) ++removedFloodfills;
		m_RouterInfos.erase (current);
		removals.splice (removals.end (), staged);
		return true;
	}

	bool NetDb::RemoveForPressure (
		const std::shared_ptr<RouterInfo> & candidate, std::list<std::string> & removals)
	{
		const auto & ident = candidate->GetIdentHash ();
		// Never nest transport locks under either database lock.
		if (i2p::transport::transports.IsConnected (ident) || i2p::transport::transports.IsTrustedRouter (ident))
			return false;
		std::list<std::string> staged { ident.ToBase64 () };
		std::lock_guard lock (m_RouterInfosMutex);
		auto current = m_RouterInfos.find (ident);
		if (current == m_RouterInfos.end () || current->second != candidate || candidate->IsUpdated ()
			|| m_RouterInfos.size () <= NETDB_MIN_ROUTERS || IsReseeding () || IsBootstrapping ())
			return false;
		if (candidate->IsFloodfill ())
		{
			std::lock_guard floodLock (m_FloodfillsMutex);
			if (m_Floodfills.GetSize () <= NETDB_MIN_FLOODFILLS) return false;
			m_Floodfills.Remove (ident);
		}
		// Pressure is not a reachability verdict. The snapshot
		// retains the owner until after both locks are released.
		m_RouterInfos.erase (current);
		removals.splice (removals.end (), staged);
		m_PressureEvictions.fetch_add (1, std::memory_order_relaxed);
		return true;
	}

	void NetDb::SaveUpdated ()
	{
		if (m_PersistingRouters.valid ())
		{
			if (m_PersistingRouters.wait_for (std::chrono::seconds (0)) == std::future_status::ready)
				m_PersistingRouters.get ();
			else
			{
				LogPrint (eLogWarning, "NetDb: Can't save updated routers. Routers are being saved to disk");
				return;
			}
		}

		size_t deletedCount = 0, deletedFloodfillsCount = 0;
		// SaveUpdated runs outside the transport threads. Snapshot the map
		// under the same mutex used by insert/erase so iteration cannot be
		// invalidated.
		std::vector<std::pair<IdentHash, std::shared_ptr<RouterInfo>>> routers;
		{
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			routers.reserve (m_RouterInfos.size ());
			for (const auto & [ident, router] : m_RouterInfos) routers.emplace_back (ident, router);
		}
		auto total = routers.size ();
		size_t totalFloodfills = 0;
		{
			std::lock_guard<std::mutex> l (m_FloodfillsMutex);
			totalFloodfills = m_Floodfills.GetSize ();
		}
		uint64_t expirationTimeout = NETDB_MAX_EXPIRATION_TIMEOUT * 1000LL;
		uint64_t ts = i2p::util::GetMillisecondsSinceEpoch ();
		auto uptime = i2p::context.GetUptime ();
		double minTunnelCreationSuccessRate = 0;
		i2p::config::GetOption ("limits.zombies", minTunnelCreationSuccessRate);
		bool isLowRate = i2p::tunnel::tunnels.GetPreciseTunnelCreationSuccessRate () < minTunnelCreationSuccessRate;
		// Two different gates apply here. Age-based expiry is only considered
		// once the map holds more than NETDB_MIN_ROUTERS entries and the
		// router has been up for NETDB_CHECK_FOR_EXPIRATION_UPTIME (10
		// minutes), so a cold start cannot expire the entries it has just
		// imported. The adaptive timeout below needs an established router
		// (SSU2_TO_INTRODUCER_SESSION_DURATION, 1 hour) and otherwise keeps
		// NETDB_MAX_EXPIRATION_TIMEOUT.
		bool checkForExpiration = total > NETDB_MIN_ROUTERS && uptime > NETDB_CHECK_FOR_EXPIRATION_UPTIME; // 10 minutes
		// Adaptive timeout: floodfills keep the fixed maximum; ordinary
		// routers interpolate between the minimum and the maximum inversely
		// with the number of known entries, so a small netDb retains its
		// peers far longer than a large one instead of deleting itself down
		// to the floor.
		if (checkForExpiration && uptime > i2p::transport::SSU2_TO_INTRODUCER_SESSION_DURATION) // 1 hour
			expirationTimeout = i2p::context.IsFloodfill () ? NETDB_FLOODFILL_EXPIRATION_TIMEOUT * 1000LL
															: NETDB_MIN_EXPIRATION_TIMEOUT * 1000LL
					+ (NETDB_MAX_EXPIRATION_TIMEOUT - NETDB_MIN_EXPIRATION_TIMEOUT) * 1000LL * NETDB_MIN_ROUTERS
						/ total;
		bool isOffline = checkForExpiration
			&& i2p::transport::transports.GetNumPeers ()
				< NETDB_MIN_TRANSPORTS; // enough routers and uptime, but no transports

		std::list<RouterInfoWrite> saveToDisk;
		std::list<std::string> removeFromDisk;

		auto own = i2p::context.GetSharedRouterInfo ();
		for (auto & [ident, r] : routers)
		{
			if (!r || r == own) continue; // skip own
			std::shared_ptr<RouterInfo::Buffer> buffer;
			bool deleted = false;
			const bool updated = r->TakeUpdatedBuffer (buffer, deleted);
			auto retry = modern::ScopeExit (
				[this, &r, updated]
				{
					if (updated && r) RetryRouterInfo (r);
				});
			const auto queueUpdate = [&]
			{
				if (!updated || !buffer || r->IsUnreachable ()) return false;
				saveToDisk.emplace_back (*this, r, std::move (buffer));
				retry.dismiss ();
				if (!i2p::transport::transports.IsConnected (ident)) r->ScheduleBufferToDelete ();
				r.reset (); // exclude this write from pressure eviction
				return true;
			};
			if (queueUpdate ()) continue;
			if (r->GetBuffer () && ts > r->GetTimestamp () + NETDB_MIN_EXPIRATION_TIMEOUT * 1000LL)
				// since update was long time ago we assume that router is not
				// connected anymore
				r->ScheduleBufferToDelete ();

			if (r->HasProfile () && r->GetProfile ()->IsUnreachable ()) r->SetUnreachable (true);
			// make router reachable back if too few routers or floodfills
			if (r->IsUnreachable ()
				&& (RemainingAfterRemoval (total, deletedCount) < NETDB_MIN_ROUTERS || isLowRate || isOffline
					|| (r->IsFloodfill ()
						&& RemainingAfterRemoval (totalFloodfills, deletedFloodfillsCount) < NETDB_MIN_FLOODFILLS)))
				r->SetUnreachable (false);
			if (!r->IsUnreachable ())
			{
				// find & mark expired routers
				if (!r->GetCompatibleTransports (true)) // non reachable by any transport
					r->SetUnreachable (true);
				else if (r->GetVersion () < NETDB_MIN_ALLOWED_VERSION && !r->IsHighBandwidth ()) // too old
					r->SetUnreachable (true);
				else if (ts + NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL < r->GetTimestamp ())
				{
					LogPrint (eLogWarning, "NetDb: RouterInfo is from future for ", (r->GetTimestamp () - ts) / 1000LL,
						" seconds");
					r->SetUnreachable (true);
				}
				else if (checkForExpiration)
				{
					if (ts > r->GetTimestamp () + expirationTimeout) r->SetUnreachable (true);
				}
			}
			// make router reachable back if connected now or trusted router
			if (r->IsUnreachable ()
				&& (i2p::transport::transports.IsConnected (ident)
					|| i2p::transport::transports.IsTrustedRouter (ident)))
				r->SetUnreachable (false);

			// A restored peer may still need this write. At shutdown
			// there is no later maintenance pass to pick it up.
			if (queueUpdate ()) continue;
			if (r->IsUnreachable () && RemoveUnreachable (r, deletedFloodfillsCount, removeFromDisk))
			{
				r.reset ();
				++deletedCount;
				if (RemainingAfterRemoval (total, deletedCount) < NETDB_MIN_ROUTERS) checkForExpiration = false;
			}
		} // m_RouterInfos iteration

		// Account for mandatory removals first. Ordinary admissions
		// cannot exceed the cap, but imports and role changes can.
		const bool floodfill = i2p::context.IsFloodfill ();
		RouterExpiryPressure pressure { RemainingAfterRemoval (total, deletedCount), floodfill, ts };
		if (checkForExpiration && !isOffline && !isLowRate && !IsBootstrapping () && !IsReseeding ()
			&& m_IsRunning.load (std::memory_order_relaxed) && pressure.Weight ())
		{
			const RouterInfoUsePolicy policy { ts, uptime, total, floodfill };
			const auto & local = i2p::context.GetIdentHash ();
			// Limit disk churn and avoid always sampling the
			// same prefix of the unordered map.
			size_t budget = (floodfill ? NETDB_MAX_ROUTER_INFOS_FLOODFILL : NETDB_MAX_ROUTER_INFOS) / 32;
			{
				std::lock_guard lock (m_RngMutex);
				std::shuffle (routers.begin (), routers.end (), m_Rng);
			}
			for (const auto & [ident, router] : routers)
			{
				if (!budget || !pressure.Weight ()) break;
				if (!router || router == own || ident == local || !policy.CanSelect (*router)
					|| !pressure.OldEnough (router->GetTimestamp (), router->GetCaps () & RouterInfo::eUnreachable))
					continue;
				uint32_t draw;
				try
				{
					draw = i2p::crypto::RandomBelow (128);
				}
				catch (const std::runtime_error &)
				{
					break;
				}
				if (draw >= pressure.Weight ()) continue;
				const uint8_t today = floodfill ? (CreateRoutingKey (ident) ^ local).metric[0] : 0;
				const uint8_t tomorrow
					= floodfill && pressure.NearMidnight () ? (CreateRoutingKey (ident, true) ^ local).metric[0] : 0;
				if (pressure.Selected (draw, today, tomorrow) && RemoveForPressure (router, removeFromDisk))
				{
					--pressure.remaining;
					--budget;
				}
			}
		}

		// Persistence is single-flight. A previous std::async job is joined
		// when it is already finished, otherwise this tick is skipped; the
		// job owns the buffers handed to it and
		// TakeUpdatedBuffer()/ScheduleBufferToDelete() decide when a
		// RouterInfo may release its copy. Never start a second writer for
		// the same directory.
		if (!saveToDisk.empty () || !removeFromDisk.empty ())
		{
			m_PersistingRouters = std::async (
				std::launch::async, &NetDb::PersistRouters, this, std::move (saveToDisk), std::move (removeFromDisk));
		}

		m_RouterInfoBuffersPool.CleanUpMt ();
		m_RouterInfoAddressesPool.CleanUpMt ();
		m_RouterInfoAddressVectorsPool.CleanUpMt ();
		m_IdentitiesPool.CleanUpMt ();

		if (deletedCount > 0)
		{
			LogPrint (eLogInfo, "NetDb: Removed ", deletedCount, " unreachable routers");
			for (const auto & entry : routers)
				if (entry.second && entry.second != own) entry.second->DropProfile ();
		}
	}

	void NetDb::PersistRouters (std::list<RouterInfoWrite> update, std::list<std::string> && remove)
	{
		// The artifact name is the canonical base64 identity hash, so the
		// cache file stays netDb/r&lt;shard&gt;/routerInfo-&lt;ident&gt;.dat
		// whether the installed writer or the direct backend stores it.
		size_t attempted = 0, failedSaves = 0;
		for (auto & item : update)
		{
			// A replacement can arrive before this job reaches the
			// item. Never hold a map lock across the storage call.
			const auto & ident = item.pending->GetIdentHash ();
			if (FindStoredRouter (ident) != item.pending) continue;
			++attempted;
			if (RouterInfo::SaveToArtifact (ident.ToBase64 (), item.buffer))
				item.pending.reset ();
			else
				++failedSaves;
		}
		if (failedSaves)
			LogPrint (eLogError, "NetDb: Failed to persist ", failedSaves, " of ", attempted, " RouterInfos");
		else if (attempted)
			LogPrint (eLogInfo, "NetDb: Saved ", attempted, " new/updated routers");
		size_t failedRemovals = 0;
		for (const auto & it : remove)
		{
			// A replacement may have arrived after the snapshot.
			// Save jobs are serialized, so a later publication
			// cannot reach disk during this removal.
			IdentHash key;
			if (key.FromBase64 (it) != IdentHash::len || key.ToBase64 () != it)
			{
				++failedRemovals;
				continue;
			}
			if (FindStoredRouter (key)) continue;
			if (!RemoveArtifact (StorageArtifact::RouterInfoCache, it)) failedRemovals++;
		}
		if (failedRemovals)
			LogPrint (eLogError, "NetDb: Failed to remove ", failedRemovals, " of ", remove.size (), " RouterInfos");
	}

	// A direct lookup can only be delivered over an existing transport
	// route. On restricted routes or with limited connectivity there is no
	// such route, so the request is silently demoted to a tunnel lookup
	// instead of failing.
	void NetDb::RequestDestination (
		const IdentHash & destination, RequestedDestination::RequestComplete requestComplete, bool direct)
	{
		// Java lookupRouterInfo() checks the local cache before starting a
		// network search. Completing here also prevents a stored router from
		// being looked up after a concurrent store won the race.
		if (auto local = FindRouter (destination))
		{
			if (requestComplete)
			{
				try
				{
					requestComplete (local);
				}
				catch (...)
				{
					LogPrint (eLogError, "NetDb: Request completion callback failed");
				}
			}
			return;
		}
		if (direct && (i2p::transport::transports.RoutesRestricted () || i2p::context.IsLimitedConnectivity ()))
			direct = false; // always use tunnels for restricted routes or limited connectivity
		auto requests = GetRequests ();
		if (requests)
		{
			requests->PostRequestDestination (destination, requestComplete, direct);
			return;
		}
		LogPrint (eLogError, "NetDb: Requests is null");
		// Never leave a waiter without a completion when the request manager
		// is unavailable (stopped or never started).
		if (!requestComplete) return;
		try
		{
			requestComplete (nullptr);
		}
		catch (...)
		{
			LogPrint (eLogError, "NetDb: Request completion callback failed");
		}
	}

	bool NetDb::SendDatabaseStoreReply (
		const IdentHash & replyIdent, uint32_t replyTunnelID, std::shared_ptr<I2NPMessage> replyMsg)
	{
		if (!replyMsg || replyIdent.IsZero ()) return false;
		const bool routeAllowed = !transports.RoutesRestricted () || transports.IsRestrictedPeer (replyIdent);
		if (!replyTunnelID)
			return routeAllowed && transports.SendMessage (replyIdent, std::move (replyMsg)).valid ();
		bool direct = routeAllowed;
		if (direct && !transports.IsConnected (replyIdent))
		{
			auto r = FindRouter (replyIdent);
			if (r && !r->IsReachableFrom (i2p::context.GetRouterInfo ())) direct = false;
		}
		if (direct)
		{
			auto gateway = i2p::CreateTunnelGatewayMsg (replyTunnelID, std::move (replyMsg));
			if (!gateway) return false;
			return transports.SendMessage (replyIdent, std::move (gateway)).valid ();
		}
		auto exploratoryPool = i2p::tunnel::tunnels.GetExploratoryPool ();
		auto outbound = exploratoryPool ? exploratoryPool->GetNextOutboundTunnel () : nullptr;
		if (outbound)
		{
			outbound->SendTunnelDataMsgTo (replyIdent, replyTunnelID, std::move (replyMsg));
			return true;
		}
		LogPrint (eLogWarning, "NetDb: No permitted route or outbound tunnel for database reply");
		return false;
	}

	bool NetDb::MayCorrectFloodfill (const I2NPMessage & msg, const IdentHash & key, const IdentHash & peer) const
	{
		// Java passes no fromHash for a clove from HandleGarlicMessageJob,
		// so the direct lookup fix-up stays limited to top-level messages.
		if (!m_CorrectFloodfill.load (std::memory_order_relaxed) || !m_AcceptUpdates.load (std::memory_order_relaxed)
			|| context.IsFloodfill () || context.IsHidden () || msg.fromClove)
			return false;
		const auto local = context.GetIdentity ();
		return local && key != local->GetIdentHash () && peer != local->GetIdentHash ()
			&& MatchesDirectDatabasePeer (msg, peer) && transports.HasNetDbSession (peer, msg.immediateTransport);
	}

	void NetDb::HandleDatabaseStoreMsg (std::shared_ptr<const I2NPMessage> m)
	{
		if (!m || !m->HasHeader () || !m_AcceptUpdates.load (std::memory_order_relaxed)) return;
		const auto local = context.GetIdentity ();
		if (!local) return;
		const uint8_t * buf = m->GetPayload ();
		size_t len = m->GetPayloadLength ();
		if (len < DATABASE_STORE_HEADER_SIZE)
		{
			LogPrint (eLogError, "NetDb: Database store msg is too short ", len, ". Dropped");
			return;
		}
		IdentHash ident (buf + DATABASE_STORE_KEY_OFFSET);
		if (ident.IsZero ())
		{
			ComponentEvent (DiagnosticComponent::NetDb, eLogDebug, "NetDb: Database store with zero ident, dropped");
			return;
		}
		const auto origin = GetDatabaseStoreOrigin (*m);
		const uint32_t wireReplyToken = bufbe32toh (buf + DATABASE_STORE_REPLY_TOKEN_OFFSET);
		// Java InboundMessageDistributor: a store that crossed an I2NP tunnel
		// keeps its entry but loses the reply token, reply tunnel and
		// gateway; only a direct store (including a garlic received directly
		// from a peer) may be acknowledged. Dropping the whole store here was
		// wrong: it prevented a local destination from publishing its
		// LeaseSet to a local floodfill.
		const bool keepReplyToken = KeepsDatabaseStoreReplyToken (origin, wireReplyToken);
		const uint32_t replyToken = keepReplyToken ? wireReplyToken : 0;
		if (wireReplyToken && !keepReplyToken)
			ComponentEvent (
				DiagnosticComponent::NetDb, eLogDebug, "NetDb: Database store reply token cleared for tunnel origin");
		bool directAcknowledgement = false;
		bool acknowledgementSent = false;
		bool acknowledgementPending = false;
		IdentHash acknowledgementPeer;
		uint32_t acknowledgementTunnel = 0;
		size_t offset = DATABASE_STORE_HEADER_SIZE;
		if (wireReplyToken) // the block is present on the wire even when ignored
		{
			if (len < offset + 36) // 32 + 4
			{
				LogPrint (eLogError, "NetDb: Database store msg with reply token is too short ", len, ". Dropped");
				return;
			}
			uint32_t tunnelID = bufbe32toh (buf + offset);
			offset += 4;
			if (keepReplyToken && replyToken != 0xFFFFFFFFU) // if not caught on OBEP or IBGW
			{
				IdentHash replyIdent (buf + offset);
				if (replyIdent.IsZero ())
				{
					LogPrint (eLogWarning, "NetDb: Database store reply hash is zero. Dropped");
					return;
				}
				acknowledgementPeer = replyIdent;
				acknowledgementTunnel = tunnelID;
				acknowledgementPending = true;
			}
			offset += 32;
		}
		auto sendAcknowledgement = [&] ()
		{
			if (!acknowledgementPending) return;
			acknowledgementPending = false;
			auto deliveryStatus = CreateDeliveryStatusMsg (replyToken);
			if (!deliveryStatus)
			{
				LogPrint (eLogError, "NetDb: Failed to create DatabaseStore acknowledgement");
				return;
			}
			const bool sent = SendDatabaseStoreReply (acknowledgementPeer, acknowledgementTunnel, std::move (deliveryStatus));
			acknowledgementSent = sent;
			if (!acknowledgementTunnel) directAcknowledgement = sent;
		};
		bool updated = false;
		bool structurallyValid = false;
		bool floodfillCorrectionCandidate = false;
		std::shared_ptr<const RouterInfo> acceptedRouter;
		std::shared_ptr<LeaseSet> acceptedLeaseSet;
		// Java ignores the upper four bits of the DatabaseStore type byte.
		// Use the masked type for dispatch and entry construction so LS2
		// signature verification remains bound to the canonical type
		// (3/5/7). Non-floodfills also cache published LeaseSets up to the
		// role-aware cap and answer local LeaseSet lookups from that cache.
		uint8_t storeType = buf[DATABASE_STORE_TYPE_OFFSET] & DATABASE_STORE_TYPE_MASK;
		if (ident == local->GetIdentHash () && storeType)
		{
			ComponentEvent (
				DiagnosticComponent::NetDb, eLogDebug, "NetDb: Database store with own non-RouterInfo received, dropped");
			return;
		}
		if (storeType) // LeaseSet or LeaseSet2
		{
			// len is capped by MAX_LS_BUFFER_SIZE here, so the fits-in-int
			// lengths below cannot overflow.
			if (len > MAX_LS_BUFFER_SIZE + offset)
			{
				LogPrint (eLogError, "NetDb: Database store message is too long ", len);
				return;
			}
			if (AcceptsUnsolicitedDatabaseStore (origin)) // any origin; only the ack is origin-gated
			{
				// Validation completes before the pending generation is
				// claimed. A matched reply is reply-only (RAR=true, RAP=false);
				// unsolicited or expired/replaced is RAP=true, RAR=false.
				// Never infer RAR from the reply token, origin, flood state or
				// type. A rejected store restores the claim below. Main lookup
				// dispatch remains a PROP-2006 residual.
				PendingLeaseSetLookupClaim claim;
				LeaseSetStoreResult result;
				if (storeType == NETDB_STORE_TYPE_LEASESET)
					result = StoreLeaseSet (
						ident, buf + offset, static_cast<int> (len - offset), LeaseSetReceipt { }, &claim);
				else
					result = StoreLeaseSet2 (ident, buf + offset, static_cast<int> (len - offset), storeType,
						LeaseSetReceipt { }, &claim);
				if (result.outcome == LeaseSetStoreOutcome::Rejected && claim.generation)
					RestorePendingLeaseSetLookup (ident, claim);
				const LeaseSetReceipt receipt
					= claim.generation ? MakeLeaseSetDatabaseStoreReceipt (true)
									   : MakeLeaseSetDatabaseStoreReceipt (
											 false, result.leaseSet && result.leaseSet->IsPublic ());
				structurallyValid = result.outcome != LeaseSetStoreOutcome::Rejected;
				// A reply token cannot turn a matched reply into a
				// publication. Keep the exact verified object for flooding.
				if (result.outcome == LeaseSetStoreOutcome::Installed && result.leaseSet
					&& IsLeaseSetPublished (*result.leaseSet, receipt))
				{
					acceptedLeaseSet = result.leaseSet;
					updated = true;
				}
			}
		}
		else // RouterInfo
		{
			if (offset + 2 > len)
			{
				LogPrint (eLogError, "NetDb: Database store msg is too short for RouterInfo size ", len);
				return;
			}
			size_t size = bufbe16toh (buf + offset);
			offset += 2;
			if (size > MAX_RI_BUFFER_SIZE || size > len - offset)
			{
				LogPrint (eLogError, "NetDb: Invalid RouterInfo length ", (int)size);
				return;
			}
			uint8_t uncompressed[MAX_RI_BUFFER_SIZE];
			size_t uncompressedSize = 0;
			if (m_Inflator.InflateChecked (buf + offset, size, uncompressed, sizeof (uncompressed), uncompressedSize)
				&& uncompressedSize)
			{
				if (ident == local->GetIdentHash ())
				{
					auto candidate = std::make_shared<RouterInfo> (uncompressed, uncompressedSize);
					if (!candidate->GetRouterIdentity () || candidate->GetIdentHash () != ident
						|| !IsRouterInfoStoreValid (*candidate, i2p::util::GetMillisecondsSinceEpoch ())
						|| IsBlockedRouterInfo (*candidate))
					{
						LogPrint (eLogWarning, "NetDb: Own RouterInfo publication is invalid ", ident.ToBase64 ());
						return;
					}
					structurallyValid = true;
					sendAcknowledgement ();
					i2p::context.ObservePublication (*m);
					ComponentEvent (DiagnosticComponent::NetDb, eLogDebug,
						"NetDb: Database store with own RouterInfo received, dropped");
					return;
				}
				auto requests = GetRequests ();
				const bool matchedLookupReply = requests && requests->IsPendingRouterInfoLookup (ident);
				const auto source = ClassifyRouterInfoDatabaseStoreSource (origin, wireReplyToken, matchedLookupReply);
				// A direct transport DatabaseStore, including a clove of a
				// directly received garlic, has an authenticated outer
				// sender identity. Tunnel origins stay unknown so
				// RequestComplete uses its conservative fallback or credits
				// nobody.
				std::optional<IdentHash> storeResponder;
				if (const auto * sender = m->GetNetDbPeer ()) storeResponder = *sender;
				DatabaseStoreResponderScope responderScope (std::move (storeResponder));
				acceptedRouter = AddRouterInfo (ident, uncompressed, static_cast<int> (uncompressedSize), updated,
					source, &structurallyValid);
				floodfillCorrectionCandidate = size == len - offset;
			}
			else
			{
				LogPrint (eLogInfo, "NetDb: Decompression failed ", uncompressedSize);
				return;
			}
		}

		// Acknowledge only after the DatabaseStore entry passed structural
		// validation. Malformed payloads must not produce a DeliveryStatus.
		if (!structurallyValid) return;
		sendAcknowledgement ();
		// The optional descriptor must pass the original session and budget
		// checks in CorrectFloodfill.
		if (directAcknowledgement && updated && floodfillCorrectionCandidate
			&& MayCorrectFloodfill (*m, ident, acknowledgementPeer))
			transports.CorrectFloodfill (acknowledgementPeer, m->immediateTransport);

		// Java sendAck() returns our RouterInfo as a go-away after the
		// DatabaseStore entry passed structural validation. Emit it only
		// after the type-specific parse above, and never from a hidden
		// router or for our own key.
		if (acknowledgementSent && !context.IsHidden ()
			&& ShouldSendStoreGoAway (context.IsFloodfill (), ident, local->GetIdentHash ()))
		{
			auto goAway = CreateDatabaseStoreMsg (i2p::context.GetRouterInfoSnapshot ());
			if (!goAway)
				LogPrint (eLogError, "NetDb: Failed to build go-away RouterInfo");
			else if (!SendDatabaseStoreReply (acknowledgementPeer, acknowledgementTunnel, std::move (goAway)))
				LogPrint (eLogDebug, "NetDb: Go-away RouterInfo was not sent");
		}
		// Only a direct store may be relayed: a tunnel-origin store has
		// already lost its reply token, so it is stored and stops here (no
		// cleartext DeliveryStatus, no reflection, no flood).
		if (!keepReplyToken || !updated || !context.IsFloodfill () || !m_AcceptUpdates.load (std::memory_order_relaxed))
			return;
		if (ShouldThrottleFlood (ident))
		{
			LogPrint (eLogDebug, "NetDb: DatabaseStore flood throttled, type=", int (storeType));
		}
		else
		{
			// Flood the canonical stored entry (Java flood(entry)), never the
			// raw wire bytes: trailing unauthenticated bytes after a valid
			// LeaseSet signature or compressed RouterInfo body must not be
			// amplified to other floodfills.
			std::shared_ptr<I2NPMessage> floodMsg;
			if (storeType)
			{
				// A replacement or local derivative can win before
				// serialization. It has no authority from this token.
				if (!acceptedLeaseSet
					|| FindAnswerableLeaseSetForLookup (ident, i2p::util::GetMillisecondsSinceEpoch ())
						!= acceptedLeaseSet)
					return;
				floodMsg = CreateDatabaseStoreMsg (ident, acceptedLeaseSet);
			}
			else if (acceptedRouter)
				floodMsg = CreateDatabaseStoreMsg (acceptedRouter);
			if (!floodMsg)
			{
				LogPrint (eLogError, "NetDb: Failed to build DatabaseStore flood message, type=", int (storeType));
				return;
			}
			int minutesBeforeMidnight = 24 * 60 - i2p::util::GetMinutesSinceEpoch () % (24 * 60);
			bool andNextDay = storeType ? minutesBeforeMidnight < NETDB_NEXT_DAY_LEASESET_THRESHOLD
										: minutesBeforeMidnight < NETDB_NEXT_DAY_ROUTER_INFO_THRESHOLD;
			auto targetKind = StoreTargetKind::RouterInfo;
			if (storeType)
			{
				bool encrypted = storeType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
				if (!encrypted)
				{
					auto leaseIdentity = acceptedLeaseSet->GetIdentity ();
					encrypted = leaseIdentity
						&& leaseIdentity->GetSigningKeyType () == SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519;
				}
				targetKind = encrypted ? StoreTargetKind::EncryptedLeaseSet2 : StoreTargetKind::LeaseSet2;
			}
			if (context.IsFloodfill () && m_AcceptUpdates.load (std::memory_order_relaxed))
				Flood (ident, std::move (floodMsg), andNextDay, targetKind);
		}
	}

	bool NetDb::ShouldThrottleLookup (const IdentHash & from, uint32_t tunnelID)
	{
		constexpr uint64_t window = 120; // seconds
		// Java LookupThrottler: floodfills serve 14 replies per reply tunnel,
		// ordinary routers only 3. Re-read each call because the router may
		// be promoted to floodfill at runtime.
		const uint32_t limit
			= i2p::context.IsFloodfill () ? NETDB_LOOKUP_THROTTLE_FLOODFILL : NETDB_LOOKUP_THROTTLE_NON_FLOODFILL;
		constexpr size_t maximum = 4096;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_ThrottleMutex);
		auto key = std::make_pair (from, tunnelID);
		auto it = m_LookupThrottle.find (key);
		if (it == m_LookupThrottle.end ())
		{
			// The cap keeps memory bounded. The arbitrary oldest-key eviction is
			// inherited from the original implementation: a sweep here would be
			// O(n) per insertion once full, which is worse under a flood of
			// distinct spoofed reply tunnels.
			if (m_LookupThrottle.size () >= maximum) m_LookupThrottle.erase (m_LookupThrottle.begin ());
			m_LookupThrottle.emplace (key, std::make_pair (now, 1));
			return false;
		}
		if (it->second.first + window <= now)
		{
			it->second = std::make_pair (now, 1);
			return false;
		}
		if (it->second.second >= limit) return true;
		++it->second.second;
		return false;
	}

	// Per-key flood budget: at most 3 forwarded RouterInfos per identity
	// in a 90 s window, shared by every transport request. The window is
	// charged only after the caller established that this router may flood
	// at all, so a non-floodfill never consumes the budget it also never
	// serves. Keys are bounded by a hard cap with the same arbitrary
	// oldest-key eviction as the lookup throttle; eviction can only forget
	// a spent budget, never extend one.
	bool NetDb::ShouldThrottleFlood (const IdentHash & ident)
	{
		constexpr uint64_t window = 90; // seconds
		constexpr uint32_t limit = 3;
		constexpr size_t maximum = 4096;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_ThrottleMutex);
		auto it = m_FloodThrottle.find (ident);
		if (it == m_FloodThrottle.end ())
		{
			if (m_FloodThrottle.size () >= maximum) m_FloodThrottle.erase (m_FloodThrottle.begin ());
			m_FloodThrottle.emplace (ident, std::make_pair (now, 1));
			return false;
		}
		if (it->second.first + window <= now)
		{
			it->second = std::make_pair (now, 1);
			return false;
		}
		if (it->second.second >= limit) return true;
		++it->second.second;
		return false;
	}

	void NetDb::HandleDatabaseLookupMsg (std::shared_ptr<const I2NPMessage> msg)
	{
		if (!msg || !msg->HasHeader () || !m_AcceptUpdates.load (std::memory_order_relaxed)) return;
		const auto local = context.GetIdentity ();
		if (!local) return;
		const auto & localHash = local->GetIdentHash ();
		const bool floodfill = context.IsFloodfill ();
		const bool hidden = context.IsHidden ();
		const uint8_t * buf = msg->GetPayload ();
		const auto delivery = ParseDatabaseLookupReplyTunnel ({ buf, msg->GetPayloadLength () });
		if (!delivery)
		{
			LogPrint (eLogWarning, "NetDb: Invalid DatabaseLookup delivery prefix");
			return;
		}
		IdentHash ident (buf);
		if (ident.IsZero ())
		{
			LogPrint (eLogError, "NetDb: DatabaseLookup for zero ident. Ignored");
			return;
		}
		IdentHash replyIdent (buf + 32);
		uint8_t flag = buf[64];
		const auto nowMs = i2p::util::GetMillisecondsSinceEpoch ();

		LogPrint (eLogDebug, "NetDb: DatabaseLookup received, flags=", int (flag));
		uint8_t lookupType = flag & DATABASE_LOOKUP_TYPE_FLAGS_MASK;
		const uint32_t replyTunnelID = *delivery;
		const uint8_t * excluded = buf + (replyTunnelID ? 69 : 65);
		uint16_t numExcluded = bufbe16toh (excluded);
		excluded += 2;
		const size_t excludedAvailable = msg->GetPayloadLength () - static_cast<size_t> (excluded - buf);
		if (!ParseDatabaseLookupExcludedPeers (excluded, excludedAvailable, numExcluded))
		{
			LogPrint (eLogWarning, "NetDb: Number of excluded peers", numExcluded, " is invalid or too large");
			return;
		}
		if (replyIdent.IsZero ())
		{
			LogPrint (eLogWarning, "NetDb: DatabaseLookup has a zero reply hash");
			return;
		}
		// Java HandleDatabaseLookupMessageJob.runJob(): a hidden router
		// answers only a lookup for its own hash; every other key is dropped
		// before touching the cache or emitting a search reply.
		if (hidden && ident != localHash)
		{
			ComponentEvent (DiagnosticComponent::NetDb, eLogDebug, "NetDb: DatabaseLookup ignored in hidden mode");
			return;
		}
		// Java FloodfillDatabaseLookupMessageHandler fixes a direct lookup
		// from an old Java router that wrote the target instead of the originator
		// in the from field (0.9.19..0.9.66). Only an authenticated direct
		// transport session can supply the real originator; otherwise the
		// request stays dropped below.
		if (!replyTunnelID && replyIdent == localHash && CanCorrectFloodfill (*msg))
		{
			const auto * sender = msg->GetNetDbPeer ();
			if (sender && *sender != localHash && transports.HasNetDbSession (*sender, msg->immediateTransport))
				replyIdent = *sender;
		}
		// A known floodfill must not send direct exploratory/normal lookups;
		// Java drops them before dispatch
		// (FloodfillDatabaseLookupMessageHandler).
		if (!replyTunnelID && replyIdent != localHash
			&& (lookupType == DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP
				|| lookupType == DATABASE_LOOKUP_TYPE_NORMAL_LOOKUP))
		{
			auto sender = FindRouter (replyIdent);
			if (sender && sender->IsFloodfill ())
			{
				ComponentEvent (DiagnosticComponent::NetDb, eLogDebug, "NetDb: Direct lookup from floodfill dropped");
				return;
			}
		}
		// Java FloodfillDatabaseLookupMessageHandler.createJob() drops EXPL
		// and ANY lookups when this router is not a floodfill, before the
		// lookup throttle is charged. Doing it here avoids letting dropped
		// lookups exhaust the reply tunnel's budget for type-specific lookups
		// that we still serve from the local cache.
		if (!IsDatabaseLookupTypeAllowed (floodfill, flag))
		{
			LogPrint (eLogWarning, "NetDb: EXPL/ANY lookup to non-floodfill dropped");
			return;
		}
		// HandleDatabaseLookupMessageJob: drop a direct reply addressed to
		// us. Sending it would loop the DSM/DSRM back through the transport
		// layer.
		if (!replyTunnelID && replyIdent == localHash)
		{
			LogPrint (eLogWarning, "NetDb: DatabaseLookup would send a direct reply to self");
			return;
		}
		// A queued lookup may outlive its role or originating peer.
		// Check before charging the budget and again at dispatch.
		const auto canReply = [&]
		{
			return m_AcceptUpdates.load (std::memory_order_relaxed) && context.IsFloodfill () == floodfill
				&& context.IsHidden () == hidden
				&& IsDatabaseLookupReplyRouteAllowed (*msg, replyIdent, replyTunnelID, floodfill);
		};
		if (!canReply ()) return;
		// Encrypted replies are only meaningful through a tunnel. Do not fall
		// back to cleartext when a peer sets bit 1 or bit 4 without one.
		bool encryptReply = flag & DATABASE_LOOKUP_ENCRYPTION_FLAG;
		bool ratchetReply = flag & DATABASE_LOOKUP_RATCHET_FLAG;
		if ((encryptReply || ratchetReply) && !replyTunnelID)
		{
			LogPrint (eLogWarning, "NetDb: DatabaseLookup requests an encrypted reply without a reply tunnel");
			return;
		}
		const uint8_t * replyKeyBlock = excluded + numExcluded * 32;
		size_t replyKeyAvailable = msg->GetPayloadLength () - (replyKeyBlock - buf);
		DatabaseLookupReplyKey replyKey;
		auto clearReplyKey = modern::ScopeExit (
			[&replyKey] () noexcept
			{
				OPENSSL_cleanse (replyKey.key.data (), replyKey.key.size ());
				OPENSSL_cleanse (replyKey.tag.data (), replyKey.tag.size ());
			});
		const bool replyKeyValid
			= ParseDatabaseLookupReplyKeyBlock (replyKeyBlock, replyKeyAvailable, flag, replyKey);
		if (!replyKeyValid || !CanEncryptDatabaseLookupReply (flag, replyKey))
		{
			if (encryptReply && ratchetReply)
				// 0x12 (proposal 154): Java 2.14.1 parses this public-key
				// form but has no sender/KDF and answers in cleartext. Stay
				// fail-closed and invent nothing. The key bytes are public
				// and are never logged.
				LogPrint (eLogWarning,
					replyKeyValid
						? "NetDb: DatabaseLookup derived-key ratchet reply is not implemented, dropped"
						: "NetDb: DatabaseLookup derived-key ratchet reply key block is truncated");
			else if (replyKeyAvailable == 0)
				LogPrint (eLogWarning, "NetDb: DatabaseLookup reply key block is missing");
			else if (replyKeyAvailable < 33)
				LogPrint (eLogWarning, "NetDb: DatabaseLookup reply key block is truncated");
			else
			{
				const uint8_t numTags = replyKeyBlock[32];
				if (numTags < 1 || numTags > DATABASE_LOOKUP_MAX_NUM_TAGS || (ratchetReply && numTags != 1))
					LogPrint (eLogWarning, "NetDb: DatabaseLookup reply key has an invalid tag count");
				else
					LogPrint (eLogWarning, "NetDb: DatabaseLookup reply key tag list is truncated");
			}
			return;
		}
		// Java FloodfillDatabaseLookupMessageHandler.createJob() admits an
		// own-hash lookup without charging the lookup throttle regardless of
		// the local role.
		if (ident != localHash && ShouldThrottleLookup (replyIdent, replyTunnelID))
		{
			LogPrint (eLogDebug, "NetDb: DatabaseLookup throttled");
			return;
		}

		std::shared_ptr<I2NPMessage> replyMsg;
		// A hidden router never emits a closest-peer search reply, including
		// for an own-hash exploratory lookup on a hidden floodfill.
		if (!hidden && lookupType == DATABASE_LOOKUP_TYPE_EXPLORATORY_LOOKUP)
		{
			LogPrint (eLogDebug, "NetDb: Exploratory lookup, peers excluded=", numExcluded);
			std::unordered_set<IdentHash> excludedRouters;
			if (!ParseDatabaseLookupExcludedPeers (excluded, excludedAvailable, numExcluded, &excludedRouters))
				return;
			// Java getNearestRouters() adds us; never advertise our own hash in
			// a search reply (also when we do not declare floodfill).
			excludedRouters.insert (localHash);
			replyMsg = CreateDatabaseSearchReply (
				ident, GetExploratoryNonFloodfill (ident, NETDB_LOOKUP_MAX_ROUTERS_RETURNED, excludedRouters));
		}
		else
		{
			if (lookupType == DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP
				|| lookupType == DATABASE_LOOKUP_TYPE_NORMAL_LOOKUP)
			{
				// try to find router
				auto router = FindRouter (ident);
				const bool isSelf = ident == localHash;
				if (router && (isSelf || (!router->IsUnreachable () && !router->IsHidden ())))
				{
					// HandleDatabaseLookupMessageJob.EXPIRE_DELAY: do
					// not send RouterInfos older than one hour, except
					// our own. Java 2.14.1 answers any fresh cached
					// RouterInfo on either role. Apply this only here,
					// not to LeaseSet or Meta LS replies. Allow the
					// two-minute rejection threshold for clock skew.
					const bool answerAllQueries = floodfill;
					const bool requestedFloodfill = router->IsFloodfill ();
					uint64_t maxAge = (uint64_t)NETDB_FLOODFILL_EXPIRATION_TIMEOUT * 1000LL
						+ (uint64_t)NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL;
					if (ShouldAnswerCachedRouterInfo (
							answerAllQueries, isSelf, requestedFloodfill, router->GetTimestamp (), maxAge, nowMs))
					{
						LogPrint (eLogDebug, "NetDb: Requested RouterInfo found");
						if (PopulateRouterInfoBuffer (router)) replyMsg = CreateDatabaseStoreMsg (router);
					}
					else
						LogPrint (eLogDebug, "NetDb: Requested RouterInfo is too old");
				}
			}

			if (!replyMsg && !hidden
				&& (lookupType == DATABASE_LOOKUP_TYPE_LEASESET_LOOKUP
					|| lookupType == DATABASE_LOOKUP_TYPE_NORMAL_LOOKUP))
			{
				// Fetch pointer and receipt under one cache lock, then check
				// published state and freshness outside it. Both roles answer
				// only a current public LeaseSet received as a publication
				// (RAP); a visible router otherwise falls through to the
				// closest-floodfill search reply. Hidden lookups never consult
				// the cache.
				auto leaseSet = FindAnswerableLeaseSetForLookup (ident, nowMs);
				if (!leaseSet)
				{
					LogPrint (eLogDebug, "NetDb: No answerable LeaseSet");
				}
				else
				{
					LogPrint (eLogDebug, "NetDb: Requested LeaseSet found");
					replyMsg = CreateDatabaseStoreMsg (ident, leaseSet);
				}
			}

			// A hidden own-hash lookup without a local RouterInfo never returns
			// a closest-floodfill search reply or any other peer hashes.
			if (!replyMsg && !hidden)
			{
				std::unordered_set<IdentHash> excludedRouters;
				if (!ParseDatabaseLookupExcludedPeers (excluded, excludedAvailable, numExcluded, &excludedRouters))
					return;
				excludedRouters.insert (localHash);
				// DLM neighbor lists are not store targets: keep this
				// selection unfiltered by StoreJob capabilities.
				auto closestFloodfills = GetClosestFloodfills (
					ident, NETDB_LOOKUP_MAX_ROUTERS_RETURNED, excludedRouters, false, std::nullopt);
				if (closestFloodfills.empty ())
					LogPrint (eLogDebug, "NetDb: No additional floodfills found, peers excluded=", numExcluded);
				replyMsg = CreateDatabaseSearchReply (ident, closestFloodfills);
			}
		}
		if (replyMsg)
		{
			const bool searchReply = replyMsg->GetTypeID () == eI2NPDatabaseSearchReply;
			if (replyTunnelID)
			{
				if (replyKey.mode == DatabaseLookupReplyKey::Mode::ECIESAEAD)
				{
					uint64_t tag;
					memcpy (&tag, replyKey.tag.data (), sizeof (tag)); // first 8-byte tag, n = 0
					replyMsg = i2p::garlic::WrapECIESX25519Message (replyMsg, replyKey.key.data (), tag);
				}
				else if (replyKey.mode == DatabaseLookupReplyKey::Mode::ElGamalAES)
				{
					const i2p::garlic::SessionTag sessionTag (replyKey.tag.data ()); // first 32-byte tag
					i2p::garlic::ElGamalAESSession garlic (replyKey.key.data (), sessionTag);
					replyMsg = garlic.WrapSingleMessage (replyMsg);
				}
				if (!replyMsg)
				{
					// Never send an unencrypted reply after the requester
					// selected an encrypted mode.
					LogPrint (eLogError, "NetDb: Failed to wrap DatabaseLookup reply");
					return;
				}
				if (!canReply ()) return;
				if (!SendDatabaseStoreReply (replyIdent, replyTunnelID, replyMsg))
				{
					LogPrint (eLogDebug, "NetDb: DatabaseLookup reply was not sent");
					return;
				}
				// Java sendClosest() appends our RouterInfo as a go-away when
				// a non-floodfill returns search results. The encrypted reply
				// key is one-shot, so the follow-up uses its own plain store
				// through the same direct or reply-tunnel route.
				if (searchReply && !context.IsHidden () && ShouldSendLookupGoAway (floodfill))
				{
					if (!canReply ()) return;
					auto goAway = CreateDatabaseStoreMsg (i2p::context.GetRouterInfoSnapshot ());
					if (!goAway)
						LogPrint (eLogError, "NetDb: Failed to build lookup go-away RouterInfo");
					else if (!SendDatabaseStoreReply (replyIdent, replyTunnelID, std::move (goAway)))
						LogPrint (eLogDebug, "NetDb: Lookup go-away RouterInfo was not sent");
				}
			}
			else
			{
				if (!canReply ()) return;
				if (floodfill)
				{
					SendDatabaseStoreReply (replyIdent, 0, std::move (replyMsg));
					return;
				}
				// An ordinary router replies on the original authenticated
				// session only. A direct RI miss may authorize one optional
				// correction after dispatch, under its separate budget.
				const bool correct = flag == DATABASE_LOOKUP_TYPE_ROUTERINFO_LOOKUP && !replyKeyAvailable
					&& searchReply && MayCorrectFloodfill (*msg, ident, replyIdent);
				if (!transports.SendNetDbReply (replyIdent, msg->immediateTransport, std::move (replyMsg), correct))
					LogPrint (eLogDebug, "NetDb: Direct DatabaseLookup reply refused");
				else if (searchReply && !context.IsHidden () && ShouldSendLookupGoAway (floodfill))
				{
					auto goAway = CreateDatabaseStoreMsg (i2p::context.GetRouterInfoSnapshot ());
					if (!goAway)
						LogPrint (eLogError, "NetDb: Failed to build lookup go-away RouterInfo");
					else if (!transports.SendNetDbReply (
								 replyIdent, msg->immediateTransport, std::move (goAway), false))
						LogPrint (eLogDebug, "NetDb: Lookup go-away RouterInfo was not sent");
				}
			}
		}
	}

	void NetDb::Flood (
		const IdentHash & ident, std::shared_ptr<I2NPMessage> floodMsg, bool andNextDay, StoreTargetKind kind)
	{
		if (!floodMsg) return;
		std::unordered_set<IdentHash> excluded;
		excluded.insert (i2p::context.GetIdentHash ()); // don't flood to itself
		excluded.insert (ident); // don't flood back
		for (int i = 0; i < 3; i++)
		{
			auto floodfill = GetClosestFloodfill (ident, excluded, false, kind); // current day
			if (floodfill)
			{
				const auto & h = floodfill->GetIdentHash ();
				auto copy = CopyI2NPMessage (floodMsg);
				if (!copy)
				{
					LogPrint (eLogError, "NetDb: Failed to copy DatabaseStore for flood");
					return;
				}
				transports.SendMessage (h, std::move (copy));
				excluded.insert (h);
			}
			else
				return; // no more floodfills
		}
		if (andNextDay)
		{
			// flood to two more closest flodfills for next day
			std::unordered_set<IdentHash> excluded1;
			excluded1.insert (i2p::context.GetIdentHash ()); // don't flood to itself
			excluded1.insert (ident); // don't flood back
			for (int i = 0; i < 2; i++)
			{
				auto floodfill = GetClosestFloodfill (ident, excluded1, true, kind); // next day
				if (floodfill)
				{
					const auto & h = floodfill->GetIdentHash ();
					if (!excluded.count (h)) // we didn't send for current day, otherwise skip
					{
						auto copy = CopyI2NPMessage (floodMsg);
						if (!copy)
						{
							LogPrint (eLogError, "NetDb: Failed to copy DatabaseStore for flood");
							return;
						}
						transports.SendMessage (h, std::move (copy));
					}
					excluded1.insert (h);
				}
				else
					return;
			}
		}
	}

	std::shared_ptr<const RouterInfo> NetDb::GetRandomRouter () const
	{
		return GetRandomRouter ([] (std::shared_ptr<const RouterInfo> router) -> bool { return !router->IsHidden (); });
	}

	std::shared_ptr<const RouterInfo> NetDb::GetRandomRouter (std::shared_ptr<const RouterInfo> compatibleWith,
		bool reverse, bool endpoint, bool clientTunnel, PeerOrdering * peerOrdering) const
	{
		bool checkIsReal = clientTunnel
			&& i2p::tunnel::tunnels.GetPreciseTunnelCreationSuccessRate () < NETDB_TUNNEL_CREATION_RATE_THRESHOLD
			&& // too low rate
			context.GetUptime () > NETDB_CHECK_FOR_EXPIRATION_UPTIME; // after 10 minutes uptime
		return GetRandomRouter (
			[compatibleWith, reverse, endpoint, clientTunnel, checkIsReal, peerOrdering] (
				std::shared_ptr<const RouterInfo> router) -> bool
			{
				if (peerOrdering)
				{
					bool lastHop = peerOrdering->IsLastHop (router->GetIdentHash ());
					if (endpoint && !lastHop) return false;
					if (lastHop && !endpoint && router->IsV4 ())
						return false; // if router is eligible for endpoint but it's not
				}
				return !router->IsHidden () && router != compatibleWith
					&& (reverse ? (compatibleWith->IsReachableFrom (*router) && router->GetCompatibleTransports (true))
								: router->IsReachableFrom (*compatibleWith))
					&& !router->IsNAT2NATOnly (*compatibleWith) && router->GetVersion () >= NETDB_MIN_ALLOWED_VERSION
					&& router->IsECIES () && !router->IsHighCongestion (clientTunnel)
					&& (!i2p::transport::transports.RequiresTunnelDiversity ()
						|| (!router->IsSameFamily (*compatibleWith) && !router->IsSameSubnet (*compatibleWith)))
					&& (!checkIsReal || IsProfileRealOrUnknown (*router))
					&& (!endpoint
						|| (router->IsV4 ()
							&& (!reverse
								|| router->IsPublished (
									true)))); // endpoint must be ipv4 and published if inbound(reverse)
			});
	}

	std::shared_ptr<const RouterInfo> NetDb::GetRandomSSU2PeerTestRouter (
		bool v4, const std::unordered_set<IdentHash> & excluded) const
	{
		return GetRandomRouter (
			[v4, &excluded] (std::shared_ptr<const RouterInfo> router) -> bool
			{
				return !router->IsHidden () && router->IsECIES () && router->IsSSU2PeerTesting (v4)
					&& !excluded.count (router->GetIdentHash ());
			});
	}

	std::shared_ptr<const RouterInfo> NetDb::GetRandomSSU2Introducer (
		bool v4, const std::unordered_set<IdentHash> & excluded) const
	{
		return GetRandomRouter (
			[v4, &excluded] (std::shared_ptr<const RouterInfo> router) -> bool
			{
				return !router->IsHidden () && router->IsSSU2Introducer (v4)
					&& !excluded.count (router->GetIdentHash ());
			});
	}

	std::shared_ptr<const RouterInfo> NetDb::GetHighBandwidthRandomRouter (
		std::shared_ptr<const RouterInfo> compatibleWith, bool reverse, bool endpoint,
		PeerOrdering * peerOrdering) const
	{
		bool checkIsReal
			= i2p::tunnel::tunnels.GetPreciseTunnelCreationSuccessRate () < NETDB_TUNNEL_CREATION_RATE_THRESHOLD
			&& // too low rate
			context.GetUptime () > NETDB_CHECK_FOR_EXPIRATION_UPTIME; // after 10 minutes uptime
		return GetRandomRouter (
			[compatibleWith, reverse, endpoint, checkIsReal, peerOrdering] (
				std::shared_ptr<const RouterInfo> router) -> bool
			{
				if (peerOrdering)
				{
					bool lastHop = peerOrdering->IsLastHop (router->GetIdentHash ());
					if (endpoint && !lastHop) return false;
					if (lastHop && !endpoint && router->IsV4 ())
						return false; // if router is eligible for endpoint but it's not
				}
				return !router->IsHidden () && router != compatibleWith
					&& (reverse ? (compatibleWith->IsReachableFrom (*router) && router->GetCompatibleTransports (true))
								: router->IsReachableFrom (*compatibleWith))
					&& !router->IsNAT2NATOnly (*compatibleWith) && (router->GetCaps () & RouterInfo::eHighBandwidth)
					&& router->GetVersion () >= NETDB_MIN_HIGHBANDWIDTH_VERSION && router->IsECIES ()
					&& !router->IsHighCongestion (true)
					&& (!i2p::transport::transports.RequiresTunnelDiversity ()
						|| (!router->IsSameFamily (*compatibleWith) && !router->IsSameSubnet (*compatibleWith)))
					&& (!checkIsReal || IsProfileRealOrUnknown (*router))
					&& (!endpoint
						|| (router->IsV4 ()
							&& (!reverse
								|| router->IsPublished (
									true)))); // endpoint must be ipv4 and published if inbound(reverse)
			});
	}

	template <typename Filter> std::shared_ptr<const RouterInfo> NetDb::GetRandomRouter (Filter filter) const
	{
		if (GetBootstrapPhase () == BootstrapPhase::Fetching) return nullptr;
		uint16_t inds[3];
		i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (inds), sizeof (inds) });
		std::lock_guard<std::mutex> l (m_RouterInfosMutex);
		auto count = m_RouterInfos.size ();
		if (count == 0) return nullptr;
		// Apply the operator blocklist centrally so every random-selection
		// caller (including peer test, introducers and family selection)
		// skips a blocked router regardless of its own filter.
		const RouterInfoUsePolicy policy { i2p::util::GetMillisecondsSinceEpoch (), i2p::context.GetUptime (), count,
			i2p::context.IsFloodfill () };
		auto acceptable = [&filter, &policy] (const std::shared_ptr<RouterInfo> & router)
		{
			return router && router.get () != &i2p::context.GetRouterInfo () && policy.CanSelect (*router)
				&& !IsBlockedRouterInfo (*router) && filter (router);
		};
		inds[0] %= count;
		auto it = m_RouterInfos.begin ();
		std::advance (it, inds[0]);
		// try random router
		if (it != m_RouterInfos.end () && acceptable (it->second)) return it->second;
		// try some routers around
		auto it1 = m_RouterInfos.begin ();
		if (inds[0])
		{
			// before
			inds[1] %= inds[0];
			std::advance (it1, (inds[1] + inds[0]) / 2);
		}
		else
			it1 = it;
		auto it2 = it;
		if (inds[0] < m_RouterInfos.size () - 1)
		{
			// after
			inds[2] %= (m_RouterInfos.size () - 1 - inds[0]);
			inds[2] /= 2;
			std::advance (it2, inds[2]);
		}
		// it1 - from, it2 - to
		it = it1;
		while (it != it2 && it != m_RouterInfos.end ())
		{
			if (acceptable (it->second)) return it->second;
			it++;
		}
		// still not found, try from the beginning
		it = m_RouterInfos.begin ();
		while (it != it1 && it != m_RouterInfos.end ())
		{
			if (acceptable (it->second)) return it->second;
			it++;
		}
		// still not found, try to the beginning
		it = it2;
		while (it != m_RouterInfos.end ())
		{
			if (acceptable (it->second)) return it->second;
			it++;
		}
		return nullptr; // seems we have too few routers
	}

	void NetDb::PostI2NPMsg (std::shared_ptr<const I2NPMessage> msg)
	{
		if (!msg || !msg->HasHeader ()) return;
		std::lock_guard<std::mutex> admission (m_QueueAdmissionMutex);
		if (!m_AcceptMessages) return;
		// Bounded admission: a burst of DatabaseStore/DatabaseLookup messages
		// must not grow the netDb backlog without limit. The worker drains
		// the queue in one swap, so the cap only needs to cover one
		// processing sweep.
		// DSRMs have their own executor. Preserve store admission
		// under lookup pressure, including replies to local queries.
		const bool lookup = msg->GetTypeID () == eI2NPDatabaseLookup;
		if (!m_Queue.PutIfBelow (msg, lookup ? NETDB_LOOKUP_QUEUE_LIMIT : NETDB_MAX_QUEUED_MESSAGES,
				lookup ? NETDB_DISCOVERY_LAG : std::chrono::milliseconds::zero ()))
		{
			// Count every rejection; log the first and every 256th so a message
			// flood cannot amplify into a log flood.
			const auto dropped = m_DroppedQueueMessages.fetch_add (1, std::memory_order_relaxed) + 1;
			if (dropped == 1 || !(dropped % 256))
				LogPrint (eLogWarning, "NetDb: Queue admission refused type ", (int)msg->GetTypeID (), " (", dropped,
					" dropped)");
		}
	}

	void NetDb::PostDatabaseSearchReplyMsg (std::shared_ptr<const I2NPMessage> msg)
	{
		if (!msg) return;
		auto requests = GetRequests ();
		if (requests) requests->PostDatabaseSearchReplyMsg (msg);
	}

	std::shared_ptr<const RouterInfo> NetDb::GetClosestFloodfill (const IdentHash & destination,
		const std::unordered_set<IdentHash> & excluded, bool nextDay, StoreTargetKind kind) const
	{
		return SelectFloodfill (destination, excluded, nextDay, { }, kind);
	}

	std::shared_ptr<const RouterInfo> NetDb::SelectFloodfill (const IdentHash & destination,
		const std::unordered_set<IdentHash> & excluded, bool nextDay, std::span<const IdentHash> referrals,
		StoreTargetKind kind) const
	{
		IdentHash destKey = CreateRoutingKey (destination, nextDay);
		const auto policy = GetRouterUsePolicy ();
		// Local lookup and replication exclusions are bounded here.
		// Collect snapshots before the DHT lock to avoid nesting the
		// router map lock. Never apply this to DSRM neighbor lists.
		std::vector<std::shared_ptr<RouterInfo>> prior;
		size_t inspected = 0;
		for (const auto & id : excluded)
		{
			if (inspected++ == 32) break;
			if (id == destination) continue;
			auto peer = FindRouter (id);
			if (peer && peer.get () != &i2p::context.GetRouterInfo ()) prior.push_back (std::move (peer));
		}
		std::lock_guard<std::mutex> l (m_FloodfillsMutex);
		// The DHT visits in XOR order. Never let a self-claimed DSRM
		// sender nominate an arbitrary router or override diversity.
		std::shared_ptr<RouterInfo> reserve, first, preferred;
		size_t candidates = 0;
		m_Floodfills.FindClosest (destKey,
			[&] (const std::shared_ptr<RouterInfo> & r) -> bool
			{
				if (!r || !policy.CanSelect (*r) || !IsProfileReachable (*r) || excluded.count (r->GetIdentHash ())
					|| IsBlockedRouterInfo (*r) || !IsUsableStoreTarget (*r, kind))
					return false;
				if (std::ranges::any_of (prior, [&] (const auto & peer) { return r->IsSameSubnet (*peer); }))
				{
					if (!reserve) reserve = r;
					return false;
				}
				if (!first) first = r;
				if (referrals.empty ()) return true;
				if (r->IsFloodfill () && r->GetIdentHash () != destination
					&& std::ranges::find (referrals, r->GetIdentHash ()) != referrals.end ())
					preferred = r;
				return preferred || ++candidates >= 3;
			});
		if (preferred) return preferred;
		return first ? first : reserve;
	}

	std::vector<IdentHash> NetDb::GetClosestFloodfills (const IdentHash & destination, size_t num,
		std::unordered_set<IdentHash> & excluded, bool closeThanUsOnly, std::optional<StoreTargetKind> targetKind) const
	{
		std::vector<IdentHash> res;
		IdentHash destKey = CreateRoutingKey (destination);
		std::vector<std::shared_ptr<RouterInfo>> v;
		const auto policy = GetRouterUsePolicy ();
		{
			std::lock_guard<std::mutex> l (m_FloodfillsMutex);
			v = m_Floodfills.FindClosest (destKey, num,
				[&excluded, &policy, &targetKind] (const std::shared_ptr<RouterInfo> & r) -> bool
				{
					return r && policy.CanSelect (*r) && IsProfileReachable (*r) && !excluded.count (r->GetIdentHash ())
						&& !IsBlockedRouterInfo (*r) && (!targetKind || IsUsableStoreTarget (*r, *targetKind));
				});
		}
		if (v.empty ()) return res;

		XORMetric ourMetric;
		if (closeThanUsOnly) ourMetric = destKey ^ i2p::context.GetIdentHash ();
		for (auto & it : v)
		{
			if (closeThanUsOnly && ourMetric < (destKey ^ it->GetIdentHash ())) break;
			res.push_back (it->GetIdentHash ());
		}
		return res;
	}

	std::shared_ptr<const RouterInfo> NetDb::GetRandomRouterInFamily (FamilyID fam) const
	{
		return GetRandomRouter (
			[fam] (std::shared_ptr<const RouterInfo> router) -> bool { return router->IsFamily (fam); });
	}

	std::vector<IdentHash> NetDb::GetExploratoryNonFloodfill (
		const IdentHash & destination, size_t num, const std::unordered_set<IdentHash> & excluded)
	{
		std::vector<IdentHash> ret;
		// Java HandleDatabaseLookupMessageJob returns at most three
		// referrals for exploratory and regular search replies.
		num = std::min (num, NETDB_LOOKUP_MAX_ROUTERS_RETURNED);
		if (!num) return ret; // empty list
		// m_ExploratorySelection and m_LastExploratorySelectionUpdateTime are
		// also reachable from administrative calls; do not rebuild them while
		// another caller is iterating.
		std::lock_guard<std::mutex> selectionLock (m_ExploratorySelectionMutex);
		auto ts = i2p::util::GetMonotonicSeconds ();
		if (ts > m_LastExploratorySelectionUpdateTime + NETDB_EXPLORATORY_SELECTION_UPDATE_INTERVAL)
		{
			// update selection
			m_ExploratorySelection.clear ();
			std::vector<std::shared_ptr<const RouterInfo>> eligible;
			{
				// collect eligible from current netdb
				bool checkIsReal = i2p::tunnel::tunnels.GetPreciseTunnelCreationSuccessRate ()
					< NETDB_TUNNEL_CREATION_RATE_THRESHOLD; // too low rate
				std::lock_guard<std::mutex> l (m_RouterInfosMutex);
				eligible.reserve (m_RouterInfos.size ());
				for (const auto & it : m_RouterInfos)
					if (it.second && !it.second->IsDeclaredFloodfill () && !it.second->IsUnreachable ()
						&& !IsBlockedRouterInfo (*it.second) && (!checkIsReal || IsProfileRealOrUnknown (*it.second)))
						eligible.push_back (it.second);
			}
			if (eligible.size () > NETDB_MAX_EXPLORATORY_SELECTION_SIZE)
			{
				std::lock_guard<std::mutex> rng (m_RngMutex);
				std::sample (eligible.begin (), eligible.end (), std::back_inserter (m_ExploratorySelection),
					NETDB_MAX_EXPLORATORY_SELECTION_SIZE, m_Rng);
			}
			else
				std::swap (m_ExploratorySelection, eligible);
			m_LastExploratorySelectionUpdateTime = ts;
		}

		// sort by distance
		IdentHash destKey = CreateRoutingKey (destination);
		std::map<XORMetric, std::shared_ptr<const RouterInfo>> sorted;
		const auto policy = GetRouterUsePolicy ();
		{
			std::lock_guard lock (m_RouterInfosMutex);
			for (const auto & it : m_ExploratorySelection)
			{
				const auto & key = it->GetIdentHash ();
				const auto found = m_RouterInfos.find (key);
				if (found != m_RouterInfos.end () && found->second == it && !excluded.count (key)
					&& policy.CanSelect (*it) && !IsBlockedRouterInfo (*it))
					sorted.emplace (destKey ^ key, it);
			}
		}
		// return first num closest routers
		for (const auto & it : sorted)
		{
			ret.push_back (it.second->GetIdentHash ());
			if (ret.size () >= num) break;
		}
		return ret;
	}

	void NetDb::ManageRouterInfos ()
	{
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		{
			std::lock_guard<std::mutex> l (m_RouterInfosMutex);
			for (auto & it : m_RouterInfos) it.second->UpdateIntroducers (ts);
		}
		SaveUpdated ();
	}

	void NetDb::ManageLeaseSets ()
	{
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		{
			std::lock_guard<std::mutex> lock (m_LeaseSetsMutex);
			PurgeExpiredLeaseSetsLocked (ts);
			// Also enforce a smaller cap after a floodfill role change.
			TrimLeaseSetsToCapLocked (GetLeaseSetCacheLimitLocked (), nullptr);
		}
		// Expire pending lookups outside the LeaseSet container lock.
		ExpirePendingLeaseSetLookups ();
		m_LeasesPool.CleanUpMt ();
	}

	bool NetDb::PopulateRouterInfoBuffer (std::shared_ptr<RouterInfo> r)
	{
		if (!r) return false;
		if (r->GetBuffer ()) return true;
		std::string path;
		{
			std::lock_guard<std::mutex> storage (m_StorageMutex);
			path = m_Storage.Path (r->GetIdentHashBase64 ());
		}
		return r->LoadBuffer (path);
	}
}

bool IsLocalDatabaseLookupTarget (const I2NPMessage & msg) noexcept
{
	if (!msg.HasHeader () || msg.GetPayloadLength () < data::IdentHash::len) return false;
	const auto local = context.GetIdentity ();
	if (!local) return false;
	const auto & localHash = local->GetIdentHash ();
	if (localHash.IsZero ()) return false;
	return std::equal (localHash.data (), localHash.data () + data::IdentHash::len, msg.GetPayload ());
}
}

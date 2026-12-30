/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LeaseSet.
 *
 * LeaseSet v1 and LeaseSet2 parsing, signature verification and expiry
 * policy for standard, meta and encrypted store types, including
 * offline signatures and per-type encryption-key selection. Local
 * builders assemble the inbound-tunnel leases that the netDb publishes,
 * with Java-compatible lease-age and clock-fudge bounds.
 *
 */

#ifndef LEASE_SET_H__
#define LEASE_SET_H__

#include <inttypes.h>
#include <string.h>
#include <vector>
#include <list>
#include <set>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <functional>
#include <string_view>
#include "Identity.h"
#include "Timestamp.h"
#include "I2PEndian.h"
#include "AtomicSharedPtr.h"
#include "Blinding.h"
#include "Crypto.h"
#include "CryptoKey.h"
#include "Log.h"
#include "util.h"

namespace i2p
{

namespace client
{
	class LeaseSetDestination;
}

namespace tunnel
{
	class InboundTunnel;
}

namespace data
{
	struct BlindAuthorization;

	const int LEASE_ENDDATE_THRESHOLD = 51000; // in milliseconds

	// True when this codebase can use the type as the active LeaseSet2
	// encryptor. Reserved EC types and unsupported hybrid sets are false
	// even though they may be parsed for compatibility.
	bool IsSelectableLS2EncryptionKeyType (CryptoKeyType keyType);
	struct Lease
	{
		IdentHash tunnelGateway;
		uint32_t tunnelID;
		uint64_t endDate; // 0 means invalid
		bool isUpdated; // transient
		/// True when expired or expiring within @a t milliseconds of
		/// wall clock. A nonzero @a fudge advances the reference time by
		/// a CSPRNG value in [0, fudge) to spread expiry decisions.
		bool ExpiresWithin (const uint64_t t, const uint64_t fudge = 1000) const
		{
			auto expire = i2p::util::GetMillisecondsSinceEpoch ();
			if (fudge) expire += i2p::crypto::RandomBelow (static_cast<uint32_t> (fudge));
			if (endDate < expire) return true;
			return (endDate - expire) < t;
		}
	};

	struct LeaseCmp
	{
		bool operator() (std::shared_ptr<const Lease> l1, std::shared_ptr<const Lease> l2) const
		{
			if (l1->tunnelID != l2->tunnelID)
				return l1->tunnelID < l2->tunnelID;
			else
				return l1->tunnelGateway < l2->tunnelGateway;
		};
	};

	typedef std::function<bool (const Lease & l)> LeaseInspectFunc;

	const size_t MAX_LS_BUFFER_SIZE = 4096;
	const size_t LEASE_SIZE = 44; // 32 + 4 + 8
	const size_t LEASE2_SIZE = 40; // 32 + 4 + 4
	const size_t META_LEASE_SIZE = 40; // hash (32) + flags (2) + type (1) + cost (1) + expires (4)
	const uint8_t MAX_NUM_LEASES = 16;
	const uint8_t MAX_NUM_ENCRYPTION_KEYS = 8; // LeaseSet2.MAX_KEYS
	const uint64_t LEASESET_EXPIRATION_TIME_THRESHOLD = 12 * 60 * 1000; // in milliseconds
	const uint64_t LEASESET2_CLOCK_FUDGE = 60 * 1000; // Router.CLOCK_FUDGE_FACTOR
	// KademliaNetworkDatabaseFacade.validate() rejects an entry whose
	// earliest lease is more than 10 minutes old. This applies to LS1 and
	// LS2.
	const uint64_t LEASESET_MAX_LEASE_AGE = 10 * 60 * 1000; // in milliseconds
	// KademliaNetworkDatabaseFacade.MAX_LEASE_FUTURE. This applies to LS1
	// and LS2 lease dates. Clock fudge is added separately.
	const uint64_t LEASESET_MAX_LEASE_FUTURE = 15 * 60 * 1000; // in milliseconds
	// KademliaNetworkDatabaseFacade.MAX_META_LEASE_FUTURE. Standard LS2
	// expiration is capped by the 16-bit expires field (65535 seconds).
	const uint64_t LEASESET2_META_MAX_FUTURE = 65535 * 1000LL; // in milliseconds
	const uint64_t LEASESET2_META_MAX_PUBLISHED_AGE = 10 * 60 * 1000; // Java earliest-lease bound

	const uint8_t NETDB_STORE_TYPE_LEASESET = 1;
	/// Parsed LS1 destination and leases, with its serialized
	/// representation. The object owns its buffer and lease objects;
	/// consumers must synchronize reads with updates rather than treating
	/// a shared pointer as a state snapshot.
	/// @see https://i2p.net/en/docs/specs/common-structures/
	class LeaseSet : public RoutingDestination
	{
	public:
		LeaseSet (const uint8_t * buf, size_t len, bool storeLeases = true);
		virtual ~LeaseSet () = default;
		/// Replace and parse the stored buffer.
		/// A malformed candidate leaves the previous state and buffer
		/// untouched. A valid candidate must belong to the same identity
		/// when one is already installed and, while the current entry is
		/// valid, must be strictly newer; stale or duplicate candidates
		/// are ignored.
		/// @warning verifySignature=false skips signature
		///          verification and is only suitable when the caller has
		///          already authenticated the exact bytes.
		virtual void Update (
			const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest, bool verifySignature);
		virtual bool IsNewer (const uint8_t * buf, size_t len) const;
		virtual void PopulateLeases (); // from buffer

		/// Borrow the serialized bytes. Update or destruction may invalidate
		/// the pointer; GetBufferLen() is the current usable length.
		const uint8_t * GetBuffer () const { return m_Buffer.get (); };
		size_t GetBufferLen () const { return m_BufferLen; };
		bool IsValid () const { return m_IsValid; };
		bool IsIncompatibleCrypto () const { return m_IsIncompatibleCrypto; };
		void SetIsIncompatibleCrypto (bool isIncompatibleCrypto) { m_IsIncompatibleCrypto = isIncompatibleCrypto; };
		/// Return shared handles to unexpired leases while the set is
		/// current. A lease cannot extend the signed LS2 expiry. With
		/// @a withThreshold true, LEASE_ENDDATE_THRESHOLD is added;
		/// false subtracts it for an early-expiry margin. Retained
		/// handles see `endDate == 0` after Update removes them and are
		/// not a lock-free snapshot.
		const std::vector<std::shared_ptr<const Lease>> GetNonExpiredLeases (bool withThreshold = true) const;
		/// Test a cached route against this signed record. A gateway and
		/// tunnel ID alone cannot authorize a different end date.
		bool ContainsLease (const Lease & lease) const;
		/// A session may keep its confirmed tags through a renewal only
		/// when both verified records select the same ElGamal key.
		bool HasSameElGamalKey (const LeaseSet & previous) const;
		/// Java compares signed publication times when both records are
		/// LS2. Any comparison involving LS1 uses the earliest lease.
		bool IsFresherThan (const LeaseSet & previous) const
		{
			if (GetStoreType () != NETDB_STORE_TYPE_LEASESET && previous.GetStoreType () != NETDB_STORE_TYPE_LEASESET)
				return GetPublishedTimestamp () > previous.GetPublishedTimestamp ();
			return GetEarliestLeaseDate () > previous.GetEarliestLeaseDate ();
		}
		/// Like GetNonExpiredLeases() but skips leases for which the
		/// callback returns true. The callback runs synchronously and
		/// must be non-null.
		const std::vector<std::shared_ptr<const Lease>> GetNonExpiredLeasesExcluding (
			LeaseInspectFunc exclude, bool withThreshold = true) const;
		bool HasExpiredLeases () const;
		/// Invalid entries and entries at or past their routing deadline
		/// are expired. NetDb applies its separate clock margin.
		bool IsExpired () const;
		bool IsEmpty () const { return m_Leases.empty (); };
		uint64_t GetExpirationTime () const { return m_ExpirationTime; };
		// Earliest lease end date in milliseconds. 0 means "no leases",
		// matching Java's -1 sentinel for cross-type isNewer() comparisons
		// without using an unsigned wraparound.
		uint64_t GetEarliestLeaseDate () const { return m_EarliestLeaseDate; };
		bool ExpiresSoon (const uint64_t dlt = 1000 * 5, const uint64_t fudge = 0) const;
		bool operator== (const LeaseSet & other) const
		{
			if (m_BufferLen != other.m_BufferLen) return false;
			return m_BufferLen == 0 || !memcmp (m_Buffer.get (), other.m_Buffer.get (), m_BufferLen);
		};
		virtual uint8_t GetStoreType () const { return NETDB_STORE_TYPE_LEASESET; };
		virtual uint32_t GetPublishedTimestamp () const { return 0; }; // should be set for LeaseSet2 only
		virtual bool IsEncryptionKey (CryptoKeyType /* type */, const uint8_t * /* key */) const { return false; };
		virtual std::shared_ptr<const i2p::crypto::Verifier> GetTransientVerifier () const { return nullptr; };
		virtual bool IsPublishedEncrypted () const { return false; };
		virtual bool IsPublic () const { return true; };

		// implements RoutingDestination
		std::shared_ptr<const IdentityEx> GetIdentity () const { return m_Identity; };
		bool Encrypt (const uint8_t * data, uint8_t * encrypted) const;
		bool IsDestination () const { return true; };

		// used by administrative views
		void ExpireLease () { m_ExpirationTime = 0; };

	protected:
		void UpdateLeasesBegin ();
		void UpdateLeasesEnd ();
		void UpdateLease (const Lease & lease, uint64_t ts);
		/// Install an already validated candidate in one swap. Existing
		/// matching lease handles keep their identity and updated expiry;
		/// removed handles have endDate cleared to zero.
		void CommitUpdate (LeaseSet & candidate);

		// called from LeaseSet2
		LeaseSet (bool storeLeases);
		// The mutable copy is borrowed only until the next replacement.
		uint8_t * SetBuffer (const uint8_t * buf, size_t len);
		void SetBufferLen (size_t len);
		void SetIdentity (std::shared_ptr<const IdentityEx> identity) { m_Identity = identity; };
		void SetExpirationTime (uint64_t t) { m_ExpirationTime = t; };
		void SetEarliestLeaseDate (uint64_t t) { m_EarliestLeaseDate = t; };
		void SetIsValid (bool isValid) { m_IsValid = isValid; };
		bool IsStoreLeases () const { return m_StoreLeases; };

	private:
		void ReadFromBuffer (bool readIdentity = true, bool verifySignature = true);
		virtual const uint8_t * GetElGamalKey () const { return m_EncryptionKey.get (); }
		virtual uint64_t ExtractExpirationTimestamp (
			const uint8_t * buf, size_t len) const; // LS1: earliest lease end date

	private:
		bool m_IsValid, m_IsIncompatibleCrypto, m_StoreLeases; // we don't need to store leases for floodfill
		std::set<std::shared_ptr<Lease>, LeaseCmp> m_Leases;
		uint64_t m_ExpirationTime; // in milliseconds
		uint64_t m_EarliestLeaseDate = 0; // in milliseconds; 0 = no leases
		std::shared_ptr<const IdentityEx> m_Identity;
		std::unique_ptr<uint8_t[]> m_EncryptionKey;
		std::unique_ptr<uint8_t[]> m_Buffer;
		size_t m_BufferLen;
	};

	// Java DatabaseEntry receipt metadata kept outside the shared
	// LeaseSet object so cache updates never mutate a cached snapshot.
	struct LeaseSetReceipt
	{
		bool receivedAsPublished = false;
		bool receivedAsReply = false;
		std::optional<IdentHash> receivedBy;
		bool operator== (const LeaseSetReceipt &) const = default;
	};

	// Java DatabaseEntry merge precedence: an incoming sender replaces
	// the stored sender and suppresses the incoming reply flag;
	// otherwise reply flags combine. Publication flags always combine.
	// Native callers validate a candidate before calling this.
	inline LeaseSetReceipt MergeLeaseSetReceipt (
		const LeaseSetReceipt & stored, const LeaseSetReceipt & incoming) noexcept
	{
		LeaseSetReceipt merged;
		merged.receivedAsPublished = stored.receivedAsPublished || incoming.receivedAsPublished;
		if (incoming.receivedBy)
		{
			merged.receivedBy = incoming.receivedBy;
			merged.receivedAsReply = stored.receivedAsReply;
		}
		else
		{
			merged.receivedBy = stored.receivedBy;
			merged.receivedAsReply = stored.receivedAsReply || incoming.receivedAsReply;
		}
		return merged;
	}

	// Build the receipt for a DatabaseStore. A matched lookup reply sets
	// receivedAsReply and never receivedAsPublished; an unsolicited
	// store sets receivedAsPublished unless published is false. Client
	// sub-DB callers always pass published=false so a store job never
	// marks a client entry as published.
	inline LeaseSetReceipt MakeLeaseSetDatabaseStoreReceipt (
		bool matchedLookupReply, bool published = true, std::optional<IdentHash> receivedBy = std::nullopt) noexcept
	{
		LeaseSetReceipt receipt;
		receipt.receivedBy = receivedBy;
		if (matchedLookupReply)
			receipt.receivedAsReply = true;
		else
			receipt.receivedAsPublished = published;
		return receipt;
	}

	// LeaseSet2 UNPUBLISHED overrides publication for the unsolicited
	// store receipt; a matched lookup reply remains reply-only.
	inline LeaseSetReceipt MakeLeaseSetDatabaseStoreReceipt (
		const LeaseSet & leaseSet, bool matchedLookupReply, std::optional<IdentHash> receivedBy = std::nullopt) noexcept
	{
		return MakeLeaseSetDatabaseStoreReceipt (matchedLookupReply, leaseSet.IsPublic (), receivedBy);
	}

	// True only when a cached entry may be served as published:
	// valid, public (LeaseSet2 unpublished clears this) and received as
	// a publication. Callers also check freshness.
	inline bool IsLeaseSetPublished (const LeaseSet & leaseSet, const LeaseSetReceipt & receipt) noexcept
	{
		return receipt.receivedAsPublished && leaseSet.IsValid () && leaseSet.IsPublic ();
	}

	/// Validate one complete signed LS1 with the netDb freshness bounds.
	/// Set expires to the latest lease date in milliseconds on success or
	/// zero on failure. Reject any bytes after the signature.
	bool LeaseSetBufferValidate (const uint8_t * ptr, size_t sz, uint64_t & expires);

	const uint8_t NETDB_STORE_TYPE_STANDARD_LEASESET2 = 3;
	const uint8_t NETDB_STORE_TYPE_ENCRYPTED_LEASESET2 = 5;
	const uint8_t NETDB_STORE_TYPE_META_LEASESET2 = 7;

	const uint16_t LEASESET2_FLAG_OFFLINE_KEYS = 0x0001;
	const uint16_t LEASESET2_FLAG_UNPUBLISHED_LEASESET = 0x0002;
	const uint16_t LEASESET2_FLAG_PUBLISHED_ENCRYPTED = 0x0004;

	/// Bind a blinded lookup to its UTC day and public store key.
	/// A renewal also records the earlier publication's store key.
	/// The original key may predate yesterday after a long suspension.
	/// Compute outside session locks. Neither the secret nor a reference
	/// to its owner is retained while waiting for the reply.
	class BlindedRenewal
	{
	public:
		/// An empty receipt authorizes no lookup.
		BlindedRenewal () = default;
		BlindedRenewal (const BlindedPublicKey & key, uint64_t requestedAt)
			: m_Day (requestedAt / 86400)
			, m_Current (Address (key, requestedAt))
		{
		}
		BlindedRenewal (const BlindedPublicKey & key, uint32_t previousTimestamp, uint64_t requestedAt)
			: BlindedRenewal (key, requestedAt)
		{
			m_Previous = previousTimestamp / 86400 == m_Day ? m_Current : Address (key, previousTimestamp);
		}
		const IdentHash & Current () const { return m_Current; }
		const IdentHash & Previous () const { return m_Previous; }
		/// Compare a second key using the request day, even after midnight.
		bool MatchesKey (const BlindedPublicKey & key) const
		{
			return !m_Current.IsZero () && m_Current == Address (key, m_Day * 86400);
		}
		bool Covers (uint32_t published) const { return !m_Current.IsZero () && published / 86400 == m_Day; }

	private:
		static IdentHash Address (const BlindedPublicKey & key, uint64_t timestamp)
		{
			char date[9] { };
			i2p::util::GetDateString (timestamp, date);
			return date[0] ? key.GetStoreHash (date) : IdentHash { };
		}
		uint64_t m_Day = 0;
		IdentHash m_Current { }, m_Previous { };
	};

	class LeaseSet2 : public LeaseSet
	{
	public:
		LeaseSet2 (uint8_t storeType)
			: LeaseSet (true)
			, m_StoreType (storeType)
			, m_EncryptionType (0)
			, m_PreferredEncryptionType (0) { }; // for administrative views only
		LeaseSet2 (uint8_t storeType, const uint8_t * buf, size_t len, bool storeLeases = true,
			std::shared_ptr<LocalDestination> dest = nullptr,
			CryptoKeyType preferredCrypto = CRYPTO_KEY_TYPE_ECIES_X25519_AEAD);
		// The LS2 constructor already populated its leases; running the LS1
		// parser on this buffer would clear validity and overwrite the key
		// slot.
		void PopulateLeases () override { }
		LeaseSet2 (const uint8_t * buf, size_t len, std::shared_ptr<const BlindedPublicKey> key,
			std::shared_ptr<LocalDestination> dest = nullptr, const uint8_t * secret = nullptr,
			CryptoKeyType preferredCrypto = CRYPTO_KEY_TYPE_ECIES_X25519_AEAD,
			uint8_t expectedAuth = 0); // store type 5, called from local netdb only
		uint8_t GetStoreType () const override { return m_StoreType; };
		uint32_t GetPublishedTimestamp () const override { return m_PublishedTimestamp; };
		bool IsPublic () const override { return m_IsPublic; };
		// LeaseSet2 options mapping (proposal 167 HostReply types 2-4).
		const i2p::util::Mapping & GetProperties () const { return m_Properties; };
		bool IsPublishedEncrypted () const override { return m_IsPublishedEncrypted; };
		// Key must point to at least the advertised section length for
		// `type`. Unknown types are compared with their opaque wire length,
		// matching Java's List of PublicKey(type, data) entries.
		bool IsEncryptionKey (CryptoKeyType type, const uint8_t * key) const override;
		size_t GetNumEncryptionKeys () const { return m_EncryptionKeys.size (); };
		CryptoKeyType GetEncryptionKeyType (size_t index) const
		{
			return index < m_EncryptionKeys.size () ? m_EncryptionKeys[index].type : CRYPTO_KEY_TYPE_ELGAMAL;
		};
		/// Public section in wire order, borrowed until update or destruction.
		std::span<const uint8_t> GetEncryptionKey (size_t index) const
		{
			if (index >= m_EncryptionKeys.size ()) return {};
			return m_EncryptionKeys[index].key;
		}
		/// Match a valid entry to its DatabaseStore key. An encrypted
		/// LeaseSet2 keeps its blinded store hash after decryption.
		/// Other types use the destination hash.
		bool IsStoreKey (const IdentHash & key) const;
		/// Decryption exposes the inner type but retains the outer
		/// publication and the client-auth requirement for refresh.
		bool HasEncryptedOuter () const { return IsValid () && m_IsEncryptedOuter && m_HasStoreHash; }
		bool RequiresClientAuth () const { return HasEncryptedOuter () && m_ClientAuthType != 0; }
		bool RequiresBlindingSecret () const { return HasEncryptedOuter () && m_RequiresBlindingSecret; }
		/// The same signed publication day must use the same blinded address.
		/// On rollover retain the authorization requirements, never the secret.
		bool PreservesOuterBinding (const LeaseSet2 & previous, const BlindedRenewal * renewal = nullptr) const
		{
			if (!HasEncryptedOuter () || !previous.HasEncryptedOuter ()
				|| (previous.RequiresClientAuth () && !RequiresClientAuth ())
				|| (previous.RequiresBlindingSecret () && !RequiresBlindingSecret ())) return false;
			if (previous.GetIdentity () && (!GetIdentity () || GetIdentHash () != previous.GetIdentHash ()))
				return false;
			const auto day = m_PublishedTimestamp / 86400;
			const auto priorDay = previous.m_PublishedTimestamp / 86400;
			if (day == priorDay) return previous.IsStoreKey (m_StoreHash);
			if (!previous.GetIdentity () || day < priorDay || previous.IsStoreKey (m_StoreHash)) return false;
			return !previous.RequiresBlindingSecret ()
				|| (day == priorDay + 1 && previous.IsStoreKey (m_PreviousDailyStore))
				|| (renewal && renewal->Covers (m_PublishedTimestamp)
					&& previous.IsStoreKey (renewal->Previous ()) && IsStoreKey (renewal->Current ()));
		}
		/// Return a separately verified inner record for local caching
		/// under the destination hash, or null without a valid decrypted
		/// record. The copy keeps the earlier signed expiration and
		/// carries no authority to answer network lookups.
		std::shared_ptr<LeaseSet2> MakeInnerSnapshot () const;
		std::shared_ptr<const i2p::crypto::Verifier> GetTransientVerifier () const override
		{
			return m_TransientVerifier;
		};
		void Update (
			const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest, bool verifySignature) override;
		bool IsNewer (const uint8_t * buf, size_t len) const override;

		// implements RoutingDestination
		bool Encrypt (const uint8_t * data, uint8_t * encrypted) const override;
		CryptoKeyType GetEncryptionType () const override { return m_EncryptionType; };

	private:
		LeaseSet2 (uint8_t storeType, bool storeLeases, CryptoKeyType preferredCrypto);
		void ReadFromBuffer (const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest,
			bool readIdentity = true, bool verifySignature = true);
		void ReadFromBufferEncrypted (const uint8_t * buf, size_t len, std::shared_ptr<const BlindedPublicKey> key,
			std::shared_ptr<LocalDestination> dest, const uint8_t * secret, uint8_t expectedAuth = 0);
		void ClearEncryptionState ();
		const uint8_t * GetElGamalKey () const override;
		size_t ReadStandardLS2TypeSpecificPart (
			const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest);
		size_t ReadMetaLS2TypeSpecificPart (const uint8_t * buf, size_t len);

		template <typename Verifier>
		bool VerifySignature (Verifier & verifier, const uint8_t * buf, size_t len, size_t signatureOffset);

		uint64_t ExtractExpirationTimestamp (const uint8_t * buf, size_t len) const override;
		uint64_t ExtractPublishedTimestamp (const uint8_t * buf, size_t len, uint64_t & expiration) const;
		/// Build the encrypted-LeaseSet2 client-auth block (Proposal 123).
		/// @param buf Outer plaintext beginning with the layer-1 flags byte.
		/// @param len Valid bytes in @a buf.
		/// @param secret 32-byte DH private key or PSK supplied
		///               by the caller; it is a credential and must never be
		///               logged, stored in the object or reused as a nonce.
		/// @param subcredential Subcredential extended with the LeaseSet
		///                      timestamp.
		/// @param authCookie Receives the client auth cookie; untouched when
		///                   the publisher requested no per-client auth.
		/// @return Length of the auth data without its leading flag;
		///         0 means the publisher requested no per-client auth.
		///         Malformed auth data, a missing secret, a failed
		///         agreement or a failed HKDF derivation returns the
		///         size_t failure sentinel, so callers must treat any value
		///         other than a plausible length as a rejected LeaseSet
		///         rather than as "no auth".
		size_t ExtractClientAuthData (const uint8_t * buf, size_t len, const uint8_t * secret,
			const uint8_t * subcredential, uint8_t * authCookie)
			const; // subcredential is subcredential + timestamp, return length of autData without flag
		friend struct LeaseSet2TestAccess;
		/// Test-only single-shot failure injection for the client-auth
		/// HKDF branch. Production code never enables it.
		static void SetClientAuthHKDFFailureForTesting (bool fail) noexcept;
		static bool TakeClientAuthHKDFFailureForTesting () noexcept;

	private:
		// One wire key section, kept in the order the publisher advertised
		// it. A std::map keyed by type would silently drop an earlier section
		// when the same type is advertised twice; Java keeps every section in
		// a List and only getEncryptionKey()/IsEncryptionKey() collapse them
		// by type.
		struct EncryptionKeySection
		{
			CryptoKeyType type;
			std::vector<uint8_t> key;
		};

		uint8_t m_StoreType;
		uint32_t m_PublishedTimestamp = 0; // seconds
		bool m_IsPublic = true, m_IsPublishedEncrypted = false;
		// True when this object was parsed as an encrypted LeaseSet2 outer
		// layer. A successful decryption replaces m_StoreType with the
		// inner type, so the remaining outer-layer entry points (Update,
		// IsNewer/ExtractPublishedTimestamp) must not infer the layout of
		// their candidate buffer from GetStoreType().
		bool m_IsEncryptedOuter = false;
		uint8_t m_ClientAuthType = 0;
		bool m_RequiresBlindingSecret = false;
		// Local to a destination's verified snapshot. The empty ticket
		// cannot prolong the credential's lifetime. A grant is borrowed
		// weakly and must still be enrolled at the time of use.
		friend class i2p::client::LeaseSetDestination;
		std::shared_ptr<const BlindAuthorization> m_BlindingAuthorization;
		std::optional<std::weak_ptr<const void>> m_ClientGrant;
		std::optional<std::weak_ptr<const void>> m_ClientAuthRun;
		// An explicit, unregistered key has no reusable ticket. Keep
		// only its bounded signed ciphertext for a later authorization.
		std::vector<uint8_t> m_ClientAuthEnvelope;
		// Adjacent signed days can overlap at midnight. Compare public
		// store keys without retaining a secret or a stable identifier.
		IdentHash m_PreviousDailyStore { };
		std::shared_ptr<i2p::crypto::Verifier> m_TransientVerifier;
		CryptoKeyType m_EncryptionType;
		const CryptoKeyType m_PreferredEncryptionType;
		// Published for concurrent Encrypt() readers while Update()
		// replaces the parsed snapshot.
		i2p::util::AtomicSharedPtr<i2p::crypto::CryptoKeyEncryptor> m_Encryptor; // for standardLS2
		std::vector<EncryptionKeySection> m_EncryptionKeys; // all advertised key sections, wire order
		IdentHash m_StoreHash;
		bool m_HasStoreHash = false;
		i2p::util::Mapping m_Properties;
	};

	/// Parse and verify an offline-signature block at @a offset:
	/// expiration (4), transient signing type (2), transient public key
	/// and a long-term signature by @a verifier over the first
	/// 6 + public-key bytes. Advances @a offset past the block.
	/// @return The owned transient verifier with its public key set, or
	///         null for truncation, expiry earlier than current time, an
	///         RSA transient key when @a allowRSA is false, or a failed
	///         verification. Also called from Streaming.cpp.
	template <typename Verifier>
	std::shared_ptr<i2p::crypto::Verifier> ProcessOfflineSignature (
		const Verifier & verifier, const uint8_t * buf, size_t len, size_t & offset, bool allowRSA)
	{
		// The offline section may end exactly at the end of the buffer (the
		// LeaseSet2 signature is the last field). Use strict greater-than
		// checks; ">=" rejected every offline-signed LeaseSet2.
		if (offset + 6 > len) return nullptr;
		const uint8_t * signedData = buf + offset;
		uint32_t expiresTimestamp = bufbe32toh (buf + offset);
		offset += 4; // expires timestamp
		if (expiresTimestamp < i2p::util::GetSecondsSinceEpoch ()) return nullptr;
		uint16_t keyType = bufbe16toh (buf + offset);
		offset += 2;
		// Java LeaseSet2.verifySignature() rejects RSA transient keys so one
		// untrusted LeaseSet cannot force a 4096-bit public operation.
		// Datagram2 and Streaming keep Java's permissive policy and pass
		// allowRSA=true.
		if (!allowRSA && keyType >= SIGNING_KEY_TYPE_RSA_SHA256_2048 && keyType <= SIGNING_KEY_TYPE_RSA_SHA512_4096)
		{
			LogPrint (eLogWarning, "Offline signature: RSA transient key type ", (int)keyType,
				" is not allowed in a LeaseSet");
			return nullptr;
		}
		std::shared_ptr<i2p::crypto::Verifier> transientVerifier (i2p::data::IdentityEx::CreateVerifier (keyType));
		if (!transientVerifier) return nullptr;
		auto keyLen = transientVerifier->GetPublicKeyLen ();
		if (offset + keyLen > len) return nullptr;
		transientVerifier->SetPublicKey (buf + offset);
		offset += keyLen;
		auto signatureLen = verifier->GetSignatureLen ();
		if (offset + signatureLen > len) return nullptr;
		if (!verifier->Verify (signedData, keyLen + 6, buf + offset)) return nullptr;
		offset += signatureLen;
		return transientVerifier;
	}

	//---------------------------------------------------------------------
	class LocalLeaseSet
	{
	public:
		LocalLeaseSet (std::shared_ptr<const IdentityEx> identity, const uint8_t * encryptionPublicKey,
			std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels);
		LocalLeaseSet (std::shared_ptr<const IdentityEx> identity, const uint8_t * buf, size_t len);
		virtual ~LocalLeaseSet () = default;

		virtual uint8_t * GetBuffer () const { return m_Buffer.get (); };
		uint8_t * GetSignature ()
		{
			uint8_t * buffer = GetBuffer ();
			const size_t len = GetBufferLen ();
			const size_t signatureLen = GetSignatureLen ();
			if (!buffer || signatureLen > len) return nullptr;
			return buffer + len - signatureLen;
		};
		virtual size_t GetBufferLen () const { return m_BufferLen; };
		size_t GetSignatureLen () const { return m_Identity ? m_Identity->GetSignatureLen () : 0; };
		uint8_t * GetLeases () { return m_Leases; };

		const IdentHash & GetIdentHash () const { return m_Identity->GetIdentHash (); };
		std::shared_ptr<const IdentityEx> GetIdentity () const { return m_Identity; };
		bool IsExpired () const;
		uint64_t GetExpirationTime () const { return m_ExpirationTime; };
		void SetExpirationTime (uint64_t expirationTime) { m_ExpirationTime = expirationTime; };
		bool operator== (const LeaseSet & other) const
		{
			if (GetBufferLen () != other.GetBufferLen ()) return false;
			return GetBufferLen () == 0 || !memcmp (GetBuffer (), other.GetBuffer (), GetBufferLen ());
		};

		virtual uint8_t GetStoreType () const { return NETDB_STORE_TYPE_LEASESET; };
		virtual const IdentHash & GetStoreHash () const
		{
			return GetIdentHash ();
		}; // differ from ident hash for encrypted LeaseSet2
		virtual std::shared_ptr<const LocalLeaseSet> GetInnerLeaseSet () const
		{
			return nullptr;
		}; // non-null for encrypted LeaseSet2

	private:
		uint64_t m_ExpirationTime; // in milliseconds
		std::shared_ptr<const IdentityEx> m_Identity;
		std::unique_ptr<uint8_t[]> m_Buffer;
		uint8_t * m_Leases = nullptr;
		size_t m_BufferLen;
	};

	/// Canonical proposal 167 properties for one local destination.
	/// Only consecutive explicit i2cp.leaseSetOption.0 through .9
	/// entries participate. Invalid input throws before publication.
	class LeaseSetServiceRecords
	{
	public:
		static constexpr std::string_view Prefix = "i2cp.leaseSetOption.";
		LeaseSetServiceRecords () = default;
		explicit LeaseSetServiceRecords (const i2p::util::Mapping * params);
		/// The returned mapping borrows this object's lifetime.
		const std::vector<uint8_t> & Encoded () const noexcept { return m_Encoded; }
		bool Empty () const noexcept { return m_Encoded.size () == 2; }
		bool operator== (const LeaseSetServiceRecords &) const = default;

	private:
		std::vector<uint8_t> m_Encoded { 0, 0 };
	};

	class LocalLeaseSet2 : public LocalLeaseSet
	{
	public:
		typedef std::list<std::shared_ptr<const i2p::crypto::LocalEncryptionKey>> EncryptionKeys;

		/// Build a signed standard LeaseSet2. An empty `tunnels` list
		/// intentionally serializes a withdrawal record with zero leases
		/// and immediate expiry; standard LS2 parsing rejects that record,
		/// so publication requires at least one tunnel.
		LocalLeaseSet2 (uint8_t storeType, const i2p::data::PrivateKeys & keys, const EncryptionKeys & encryptionKeys,
			const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels, bool isPublic,
			uint64_t publishedTimestamp, bool isPublishedEncrypted = false,
			const LeaseSetServiceRecords & records = { });

		LocalLeaseSet2 (uint8_t storeType, std::shared_ptr<const IdentityEx> identity, const uint8_t * buf,
			size_t len); // from I2CP

		virtual ~LocalLeaseSet2 () = default;

		/// Borrow the LS2 body; the byte before it is the store type.
		/// Returns null until initialized.
		uint8_t * GetBuffer () const { return m_Buffer ? m_Buffer.get () + 1 : nullptr; };
		size_t GetBufferLen () const { return m_BufferLen; };

		uint8_t GetStoreType () const { return m_Buffer ? m_Buffer[0] : NETDB_STORE_TYPE_STANDARD_LEASESET2; };

	protected:
		LocalLeaseSet2 (std::shared_ptr<const IdentityEx> identity)
			: LocalLeaseSet (identity, nullptr, 0)
			, m_BufferLen (0) { }; // called from LocalEncryptedLeaseSet2

	protected:
		std::unique_ptr<uint8_t[]> m_Buffer; // 1 byte store type + actual buffer
		size_t m_BufferLen = 0;
	};

	const int ENCRYPTED_LEASESET_AUTH_TYPE_NONE = 0;
	const int ENCRYPTED_LEASESET_AUTH_TYPE_DH = 1;
	const int ENCRYPTED_LEASESET_AUTH_TYPE_PSK = 2;

	typedef i2p::data::Tag<32> AuthPublicKey;

	class LocalEncryptedLeaseSet2 : public LocalLeaseSet2
	{
	public:
		/// Optional secret carries i2cp.leaseSetSecret UTF-8 bytes. When
		/// non-empty it is passed to daily alpha derivation for signing
		/// and store-hash calculation; it is copied only into
		/// BlindedPublicKey's wiped owner.
		LocalEncryptedLeaseSet2 (std::shared_ptr<const LocalLeaseSet2> ls, const i2p::data::PrivateKeys & keys,
			int authType = ENCRYPTED_LEASESET_AUTH_TYPE_NONE,
			std::shared_ptr<std::vector<AuthPublicKey>> authKeys = nullptr, std::string_view secret = { });

		/// Open a client publication for the selected I2CP session. The
		/// optional client key is borrowed only while opening the record.
		/// A requested DH or PSK mode must match the encrypted envelope.
		LocalEncryptedLeaseSet2 (std::shared_ptr<const IdentityEx> identity, const uint8_t * buf, size_t len,
			std::string_view secret = { }, const Tag<32> * clientKey = nullptr,
			int authType = ENCRYPTED_LEASESET_AUTH_TYPE_NONE);

		const IdentHash & GetStoreHash () const { return m_StoreHash; };
		std::shared_ptr<const LocalLeaseSet> GetInnerLeaseSet () const { return m_InnerLeaseSet; };

	private:
		bool CreateClientAuthData (const uint8_t * subcredential, int authType,
			std::shared_ptr<std::vector<AuthPublicKey>> authKeys, const uint8_t * authCookie, uint8_t * authData) const;

	private:
		IdentHash m_StoreHash;
		std::shared_ptr<const LocalLeaseSet2> m_InnerLeaseSet;
	};
}
}

#endif

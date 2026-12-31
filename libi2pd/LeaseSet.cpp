/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LeaseSet.
 *
 * Implements LeaseSet1 and LeaseSet2 parsing, validation, signature
 * checking, lease expiry/selection and store-key derivation, including
 * encrypted LS2 with client authentication and per-client keys. Local
 * lease sets are assembled and re-signed with EdDSA/RedDSA, and
 * peer-supplied sections, properties and lengths are bounds-checked
 * before use.
 *
 */

#include <string.h>
#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <string>
#include "I2PEndian.h"
#include "Crypto.h"
#include "PostQuantum.h"
#include "Log.h"
#include "Tag.h"
#include "Timestamp.h"
#include "NetDb.hpp"
#include "Tunnel.h"
#include "CryptoKey.h"
#include "Signature.h"
#include "LeaseSet.h"
#include "Modern.h"
#include "SecureBytes.h"
#include <openssl/crypto.h>

namespace i2p
{
namespace data
{
	namespace
	{
		// Encryption key types that i2pd can actually use for a LeaseSet2.
		// Java marks EC_P256/P384/P521 unavailable (EncType.isAvailable() is
		// false for every EncAlgo::EC placeholder), and i2pd routes every
		// non-ratchet type through ElGamal/AES. Selecting a reserved EC type
		// would therefore create a session whose 514-byte ElGamal block is
		// produced by a P256 or unknown encryptor. Keep the sections for
		// IsEncryptionKey(), but never make one the active encryptor.
		bool IsRSASigningKeyType (uint16_t keyType)
		{
			return keyType >= SIGNING_KEY_TYPE_RSA_SHA256_2048 && keyType <= SIGNING_KEY_TYPE_RSA_SHA512_4096;
		}

		// Java EncType.EC_P256 (code 1) carries a 64-byte uncompressed point
		// on the wire. GetCryptoPublicKeyLen() reports 256 for this type only
		// to keep the legacy 256-byte key file layout; LS2 uses the wire
		// size.
		size_t GetLS2PublicKeyLen (CryptoKeyType keyType)
		{
			switch (keyType)
			{
			case CRYPTO_KEY_TYPE_ECIES_P256_SHA256_AES256CBC: return 64;
			// Proposal 145 / common structures: P384 and P521 are reserved
			// wire types with explicit lengths even though they have no
			// encryptor here. Without these cases a section of that type is
			// stored with a zero length and cannot be compared by
			// IsEncryptionKey().
			case 2: return 96; // EC_P384
			case 3: return 132; // EC_P521
			default: return i2p::crypto::GetCryptoPublicKeyLen (keyType);
			}
		}

		// I2CP numbers the modes consecutively. Layer 1 reserves bit
		// zero for the presence of client authorization.
		constexpr std::optional<uint8_t> ClientAuthFlags (int authType)
		{
			switch (authType)
			{
			case ENCRYPTED_LEASESET_AUTH_TYPE_NONE: return 0;
			case ENCRYPTED_LEASESET_AUTH_TYPE_DH: return 0x01;
			case ENCRYPTED_LEASESET_AUTH_TYPE_PSK: return 0x03;
			default: return std::nullopt;
			}
		}

		// Test-only single-shot switch consumed by the client-auth HKDF
		// branches. It is never set outside a regression.
		std::atomic<bool> g_ClientAuthHKDFFailure { false };

		bool IsAsciiProperty (std::string_view value)
		{
			return std::all_of (value.begin (), value.end (), [] (char c) { return static_cast<uint8_t> (c) < 0x80; });
		}

		// Mapping::FromBuffer() tolerates a malformed or duplicate entry and
		// returns the declared size anyway. Java's
		// DataHelper.readProperties() throws DataFormatException for both, so
		// validate before populating.
		bool ReadProperties (const uint8_t * buf, size_t len, uint16_t size, i2p::util::Mapping & mapping)
		{
			if (!size) return true;
			if (len < (size_t)size + 2) return false;
			size_t offset = 2, end = (size_t)size + 2;
			// LeaseSet2/MetaLeaseSet in Java re-serialise OrderedProperties
			// through DataHelper.writeProperties(..., utf8=false), whose
			// writeString emits the low byte of each UTF-16 char. Only 7-bit
			// ASCII keys and values round-trip byte-for-byte and verify on a
			// Java peer. Reject non-ASCII, unsorted or duplicate mappings
			// fail-closed before inserting any option.
			std::string_view previousKey;
			bool havePrevious = false;
			while (offset < end)
			{
				uint8_t keyLen = buf[offset++];
				if (keyLen > end - offset) return false;
				auto key = std::string_view (reinterpret_cast<const char *> (buf + offset), keyLen);
				offset += keyLen;
				if (!IsAsciiProperty (key)) return false;
				if (havePrevious && !(previousKey < key)) return false;
				previousKey = key;
				havePrevious = true;
				if (offset >= end || buf[offset] != '=') return false;
				offset++;
				if (offset >= end) return false;
				uint8_t valueLen = buf[offset++];
				if (valueLen > end - offset) return false;
				auto value = std::string_view (reinterpret_cast<const char *> (buf + offset), valueLen);
				offset += valueLen;
				if (!IsAsciiProperty (value)) return false;
				if (offset >= end || buf[offset] != ';') return false;
				offset++;
				if (!mapping.Insert (key, value)) return false; // duplicate key
			}
			return offset == end;
		}
	}

	/*
	 * @brief May this advertised LS2 key type become the active encryptor?
	 *
	 * Selection is policy, not parsing: every advertised section is
	 * retained so IsEncryptionKey() can match what the publisher (and the
	 * peer's ratchet) actually used, but only a type with a local
	 * implementation may encrypt to a peer. ElGamal and X25519 are always
	 * usable; the hybrid ML-KEM types are gated on a real provider round
	 * trip (IsMLKEMSupported) so a build without PQ support cannot
	 * advertise or select a key it cannot use. Reserved EC types
	 * (P384/P521 codes) and unknown types are never selectable here even
	 * when their wire length is known.
	 */
	bool IsSelectableLS2EncryptionKeyType (CryptoKeyType keyType)
	{
		switch (keyType)
		{
		case CRYPTO_KEY_TYPE_ELGAMAL:
		case CRYPTO_KEY_TYPE_ECIES_X25519_AEAD: return true;
#if OPENSSL_PQ
		case CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
		case CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD: return i2p::crypto::IsMLKEMSupported (keyType);
#endif
		default: return false;
		}
	}

	LeaseSet::LeaseSet (bool storeLeases)
		: m_IsValid (false)
		, m_IsIncompatibleCrypto (false)
		, m_StoreLeases (storeLeases)
		, m_ExpirationTime (0)
		, m_BufferLen (0)
	{
	}

	LeaseSet::LeaseSet (const uint8_t * buf, size_t len, bool storeLeases)
		: m_IsValid (false)
		, m_IsIncompatibleCrypto (false)
		, m_StoreLeases (storeLeases)
		, m_ExpirationTime (0)
		, m_BufferLen (0)
	{
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet: Invalid buffer length ", len);
			return;
		}
		m_Buffer = std::make_unique<uint8_t[]> (len);
		memcpy (m_Buffer.get (), buf, len);
		m_BufferLen = len;
		ReadFromBuffer ();
	}

	void LeaseSet::Update (
		const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> /* dest */, bool verifySignature)
	{
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet: Updated buffer length ", len, " is invalid. Not changed");
			return;
		}
		// Parse and verify into a separate object; only a complete valid
		// candidate may replace the current snapshot.
		LeaseSet candidate (IsStoreLeases ());
		candidate.SetBuffer (buf, len);
		candidate.ReadFromBuffer (false, verifySignature);
		if (!candidate.IsValid ())
		{
			LogPrint (eLogWarning, "LeaseSet: Updated LeaseSet is invalid. Not changed");
			return;
		}
		const auto identity = GetIdentity ();
		const auto candidateIdentity = candidate.GetIdentity ();
		if (identity && (!candidateIdentity || candidateIdentity->GetIdentHash () != identity->GetIdentHash ()))
		{
			LogPrint (eLogWarning, "LeaseSet: Updated LeaseSet belongs to another destination. Not changed");
			return;
		}
		if (IsValid () && candidate.GetEarliestLeaseDate () <= GetEarliestLeaseDate ())
		{
			LogPrint (eLogDebug, "LeaseSet: Updated LeaseSet is not newer. Not changed");
			return;
		}
		CommitUpdate (candidate);
	}

	void LeaseSet::PopulateLeases ()
	{
		const uint8_t * buf = GetBuffer ();
		const size_t len = GetBufferLen ();
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE) return;
		// Re-parse into a candidate and commit only a valid snapshot so a
		// failed refresh cannot clear the existing validity or leases.
		LeaseSet candidate (true);
		candidate.SetBuffer (buf, len);
		candidate.ReadFromBuffer (false);
		if (!candidate.IsValid ()) return;
		const auto identity = GetIdentity ();
		const auto candidateIdentity = candidate.GetIdentity ();
		if (identity && (!candidateIdentity || candidateIdentity->GetIdentHash () != identity->GetIdentHash ())) return;
		CommitUpdate (candidate);
	}

	void LeaseSet::CommitUpdate (LeaseSet & candidate)
	{
		if (m_StoreLeases)
		{
			// Keep the identity of retained Lease handles for matching
			// tunnelIDs/gateways and zero removed handles as documented.
			std::set<std::shared_ptr<Lease>, LeaseCmp> merged;
			for (const auto & oldLease : m_Leases) oldLease->isUpdated = false;
			for (const auto & newLease : candidate.m_Leases)
			{
				auto old = m_Leases.find (newLease);
				if (old != m_Leases.end ())
				{
					(*old)->endDate = newLease->endDate;
					(*old)->isUpdated = true;
					merged.insert (*old);
				}
				else
				{
					newLease->isUpdated = true;
					merged.insert (newLease);
				}
			}
			for (const auto & oldLease : m_Leases)
				if (!oldLease->isUpdated) oldLease->endDate = 0;
			candidate.m_Leases.swap (merged);
		}
		using std::swap;
		swap (m_IsValid, candidate.m_IsValid);
		swap (m_IsIncompatibleCrypto, candidate.m_IsIncompatibleCrypto);
		swap (m_StoreLeases, candidate.m_StoreLeases);
		swap (m_Leases, candidate.m_Leases);
		swap (m_ExpirationTime, candidate.m_ExpirationTime);
		swap (m_EarliestLeaseDate, candidate.m_EarliestLeaseDate);
		swap (m_Identity, candidate.m_Identity);
		swap (m_EncryptionKey, candidate.m_EncryptionKey);
		swap (m_Buffer, candidate.m_Buffer);
		swap (m_BufferLen, candidate.m_BufferLen);
	}

	/*
	 * @brief Parse an LS1 (or the legacy layout) from the stored buffer.
	 * @param readIdentity re-read the identity prefix instead of reusing
	 *                     it.
	 * @param verifySignature verify the trailing signature over the signed
	 *                        body.
	 *
	 * A reused object must not keep a previous verdict, so validity and
	 * the earliest-lease date are reset on entry. The order is identity,
	 * the two key fields, the lease count and the lease block, with each
	 * step bounds-checked against the remaining bytes before it is read.
	 * Lease timestamps are checked against the Java windows (earliest not
	 * too old, latest not too far in the future) before any lease is
	 * stored, so a forged far-future LS1 cannot occupy a netDb slot. When
	 * the signature is verified, trailing bytes outside the signed body
	 * are trimmed so every node stores and serves one canonical form.
	 */
	void LeaseSet::ReadFromBuffer (bool readIdentity, bool verifySignature)
	{
		// Reused objects must not keep a previous valid flag or lease date if
		// this buffer is malformed; every successful path sets them again.
		m_IsValid = false;
		m_EarliestLeaseDate = 0;
		if (readIdentity || !m_Identity) m_Identity = netdb.NewIdentity (m_Buffer.get (), m_BufferLen);
		if (!m_Identity || !m_Identity->IsValid ())
		{
			LogPrint (eLogError, "LeaseSet: Can't read identity");
			return;
		}
		// Java's Kademlia facade rejects RSA destinations for LeaseSets even
		// though it can still verify legacy RSA RouterInfos. Keep that policy
		// explicit so a local RSA verifier does not widen LeaseSet
		// acceptance.
		if (m_Identity->IsRSA ())
		{
			LogPrint (eLogWarning, "LeaseSet: RSA destination signature type is not accepted");
			return;
		}
		const size_t identityLen = m_Identity->GetFullLen ();
		if (identityLen > m_BufferLen || identityLen + 256 > m_BufferLen)
		{
			LogPrint (
				eLogError, "LeaseSet: Identity length ", int (identityLen), " exceeds buffer size ", int (m_BufferLen));
			return;
		}
		size_t size = identityLen + 256 + m_Identity->GetSigningPublicKeyLen (); // keys
		if (size + 1 > m_BufferLen)
		{
			LogPrint (eLogError, "LeaseSet: ", int (size), " exceeds buffer size ", int (m_BufferLen));
			return;
		}
		uint8_t num = m_Buffer[size];
		size++; // num
		LogPrint (eLogDebug, "LeaseSet: Read num=", (int)num);
		if (!num || num > MAX_NUM_LEASES)
		{
			LogPrint (eLogError, "LeaseSet: Incorrect number of leases", (int)num);
			return;
		}
		if (size + static_cast<size_t> (num) * LEASE_SIZE > m_BufferLen)
		{
			LogPrint (eLogError, "LeaseSet: ", int (size), " exceeds buffer size ", int (m_BufferLen));
			return;
		}

		// KademliaNetworkDatabaseFacade.validate() rejects a lease set whose
		// earliest lease is more than 10 minutes old and whose latest lease
		// is more than CLOCK_FUDGE + MAX_LEASE_FUTURE ahead. Do this before
		// changing any stored leases so a forged far-future LS1 cannot occupy
		// a netDb entry indefinitely.
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		const size_t leasesOffset = size;
		const uint8_t * leases = m_Buffer.get () + leasesOffset;
		uint64_t earliestLease = UINT64_MAX, latestLease = 0;
		for (int i = 0; i < num; i++)
		{
			auto endDate = bufbe64toh (leases + i * LEASE_SIZE + 36);
			if (endDate > ts + LEASESET_MAX_LEASE_FUTURE + LEASESET2_CLOCK_FUDGE)
			{
				LogPrint (eLogWarning, "LeaseSet: Lease end date is too far in the future ", endDate);
				return;
			}
			if (endDate < earliestLease) earliestLease = endDate;
			if (endDate > latestLease) latestLease = endDate;
		}
		if (earliestLease + LEASESET_MAX_LEASE_AGE <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet: Earliest lease is too old ", earliestLease);
			return;
		}
		// NetDb allows the full Java clock fudge. Clients also need at
		// least one lease eligible for the local routing table.
		const auto margin = m_StoreLeases ? LEASE_ENDDATE_THRESHOLD : LEASESET2_CLOCK_FUDGE;
		if (latestLease + margin <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet: All leases are expired. Dropped");
			return;
		}
		const size_t signedSize = leasesOffset + static_cast<size_t> (num) * LEASE_SIZE;
		const size_t signatureLen = m_Identity->GetSignatureLen ();
		// The signature is a structural field even when its cryptographic
		// verification is skipped by a caller that already authenticated
		// the bytes.
		if (signatureLen > m_BufferLen - signedSize)
		{
			LogPrint (eLogError, "LeaseSet: Signature exceeds buffer size ", int (m_BufferLen));
			return;
		}
		if (verifySignature)
		{
			// Verify before touching leases or the buffer length so a forged
			// signature cannot install unauthenticated leases.
			if (!m_Identity->Verify (m_Buffer.get (), signedSize, m_Buffer.get () + signedSize))
			{
				LogPrint (eLogWarning, "LeaseSet: Verification failed");
				return;
			}
			// Java re-serializes an LS1 from its parsed structure and never
			// re-serves bytes outside the signed body. Trim trailing
			// unauthenticated padding so floodfills store and serve one
			// canonical representation.
			SetBufferLen (signedSize + signatureLen);
		}
		m_EarliestLeaseDate = earliestLease;
		m_ExpirationTime = latestLease + LEASE_ENDDATE_THRESHOLD;
		UpdateLeasesBegin ();
		if (m_StoreLeases)
		{
			if (!m_EncryptionKey) m_EncryptionKey = std::make_unique<uint8_t[]> (256);
			memcpy (m_EncryptionKey.get (), m_Buffer.get () + identityLen, 256);
			for (int i = 0; i < num; i++)
			{
				const auto * p = leases + i * LEASE_SIZE;
				Lease lease { };
				lease.tunnelGateway = p;
				lease.tunnelID = bufbe32toh (p + 32);
				lease.endDate = bufbe64toh (p + 36);
				UpdateLease (lease, ts);
			}
		}
		UpdateLeasesEnd ();
		m_IsValid = true;
	}

	void LeaseSet::UpdateLeasesBegin ()
	{
		// reset existing leases
		if (m_StoreLeases)
			for (auto & it : m_Leases) it->isUpdated = false;
		else
			m_Leases.clear ();
	}

	void LeaseSet::UpdateLeasesEnd ()
	{
		// delete old leases
		if (m_StoreLeases)
		{
			for (auto it = m_Leases.begin (); it != m_Leases.end ();)
			{
				if (!(*it)->isUpdated)
				{
					(*it)->endDate = 0; // somebody might still hold it
					m_Leases.erase (it++);
				}
				else
					++it;
			}
		}
	}

	void LeaseSet::UpdateLease (const Lease & lease, uint64_t ts)
	{
		// Only update routing handles. LS1 derives expiry from all lease
		// dates above and LS2 must retain the signed header expiry.
		if (ts < lease.endDate + LEASE_ENDDATE_THRESHOLD)
		{
			if (m_StoreLeases)
			{
				auto ret = m_Leases.insert (i2p::data::netdb.NewLease (lease));
				if (!ret.second) (*ret.first)->endDate = lease.endDate; // update existing
				(*ret.first)->isUpdated = true;
			}
		}
		else
			LogPrint (eLogWarning, "LeaseSet: Lease is expired already");
	}

	uint64_t LeaseSet::ExtractExpirationTimestamp (const uint8_t * buf, size_t len) const
	{
		if (!buf || !len || !m_Identity) return 0;
		size_t size = m_Identity->GetFullLen ();
		if (size > len) return 0;
		size += 256; // encryption key
		size += m_Identity->GetSigningPublicKeyLen (); // unused signing key
		if (size >= len) return 0; // need at least the num leases byte
		uint8_t num = buf[size];
		size++; // num
		if (size + num * LEASE_SIZE > len) return 0;
		uint64_t timestamp = 0;
		for (int i = 0; i < num; i++)
		{
			size += 36; // gateway (32) + tunnelId(4)
			auto endDate = bufbe64toh (buf + size);
			size += 8; // end date
			if (!timestamp || endDate < timestamp) timestamp = endDate;
		}
		return timestamp;
	}

	bool LeaseSet::IsNewer (const uint8_t * buf, size_t len) const
	{
		return ExtractExpirationTimestamp (buf, len) > ExtractExpirationTimestamp (m_Buffer.get (), m_BufferLen);
	}

	bool LeaseSet::ExpiresSoon (const uint64_t dlt, const uint64_t fudge) const
	{
		auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (fudge) now += i2p::crypto::RandomBelow (static_cast<uint32_t> (fudge));
		if (now >= m_ExpirationTime) return true;
		return m_ExpirationTime - now <= dlt;
	}

	const std::vector<std::shared_ptr<const Lease>> LeaseSet::GetNonExpiredLeases (bool withThreshold) const
	{
		return GetNonExpiredLeasesExcluding ([] (const Lease &) -> bool { return false; }, withThreshold);
	}

	bool LeaseSet::ContainsLease (const Lease & lease) const
	{
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (!IsValid () || now >= m_ExpirationTime || !lease.endDate
			|| (now >= lease.endDate && now - lease.endDate >= LEASE_ENDDATE_THRESHOLD)) return false;
		return std::any_of (m_Leases.begin (), m_Leases.end (), [&lease] (const auto & member)
			{
				return member && member->tunnelID == lease.tunnelID && member->tunnelGateway == lease.tunnelGateway
					&& member->endDate == lease.endDate;
			});
	}

	const std::vector<std::shared_ptr<const Lease>> LeaseSet::GetNonExpiredLeasesExcluding (
		LeaseInspectFunc exclude, bool withThreshold) const
	{
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		std::vector<std::shared_ptr<const Lease>> leases;
		if (!IsValid () || ts >= m_ExpirationTime) return leases;
		for (const auto & it : m_Leases)
		{
			const auto endDate = it->endDate;
			const bool usable = withThreshold ? (ts < endDate || ts - endDate < LEASE_ENDDATE_THRESHOLD)
											  : (ts < endDate && endDate - ts > LEASE_ENDDATE_THRESHOLD);
			if (endDate && usable && !exclude (*it)) leases.push_back (it);
		}
		return leases;
	}

	bool LeaseSet::HasExpiredLeases () const
	{
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		for (const auto & it : m_Leases)
			if (ts >= it->endDate) return true;
		return false;
	}

	bool LeaseSet::IsExpired () const
	{
		if (!IsValid ()) return true;
		// Only LS1 derives expiry from its lease list. LS2 (standard,
		// encrypted outer or Meta) has a signed header expiry even when no
		// leases were stored.
		if (m_StoreLeases && IsEmpty () && GetStoreType () == NETDB_STORE_TYPE_LEASESET) return true;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		return ts >= m_ExpirationTime;
	}

	bool LeaseSet::HasSameElGamalKey (const LeaseSet & previous) const
	{
		if (!IsValid () || !previous.IsValid () || !GetIdentity () || !previous.GetIdentity ()
			|| GetIdentHash () != previous.GetIdentHash ()
			|| GetEncryptionType () != CRYPTO_KEY_TYPE_ELGAMAL || previous.GetEncryptionType () != CRYPTO_KEY_TYPE_ELGAMAL)
			return false;
		const auto * selected = GetElGamalKey ();
		const auto * old = previous.GetElGamalKey ();
		return selected && old && !memcmp (selected, old, 256);
	}

	bool LeaseSet::Encrypt (const uint8_t * data, uint8_t * encrypted) const
	{
		if (!m_Identity || !m_EncryptionKey || !data || !encrypted) return false;
		auto encryptor = m_Identity->CreateEncryptor (m_EncryptionKey.get ());
		return encryptor && encryptor->Encrypt (data, encrypted);
	}

	uint8_t * LeaseSet::SetBuffer (const uint8_t * buf, size_t len)
	{
		if (len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet: Buffer is too long ", len);
			len = MAX_LS_BUFFER_SIZE;
		}
		if (m_Buffer && len > m_BufferLen)
		{
			m_Buffer.reset ();
		}
		if (!m_Buffer) m_Buffer = std::make_unique<uint8_t[]> (len);
		m_BufferLen = len;
		if (len) memcpy (m_Buffer.get (), buf, len);
		return m_Buffer.get ();
	}

	void LeaseSet::SetBufferLen (size_t len)
	{
		if (len <= m_BufferLen)
			m_BufferLen = len;
		else
			LogPrint (eLogError, "LeaseSet2: Actual buffer size ", int (len), " exceeds full buffer size ",
				int (m_BufferLen));
	}

	LeaseSet2::LeaseSet2 (uint8_t storeType, bool storeLeases, CryptoKeyType preferredCrypto)
		: LeaseSet (storeLeases)
		, m_StoreType (storeType)
		, m_EncryptionType (0)
		, m_PreferredEncryptionType (preferredCrypto)
	{
	}

	LeaseSet2::LeaseSet2 (uint8_t storeType, const uint8_t * buf, size_t len, bool storeLeases,
		std::shared_ptr<LocalDestination> dest, CryptoKeyType preferredCrypto)
		: LeaseSet (storeLeases)
		, m_StoreType (storeType)
		, m_EncryptionType (0)
		, m_PreferredEncryptionType (preferredCrypto)
	{
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Invalid buffer length ", len);
			return;
		}
		// CreateLeaseSet2 appends private keys after the signed body.
		// Parsing narrows the logical length without reallocating this
		// outer copy. Erase any suffix, or the whole copy on failure.
		auto * copy = SetBuffer (buf, len);
		size_t retained = 0;
		auto wipe = i2p::modern::ScopeExit ([copy, len, &retained] () noexcept
			{
				if (retained < len) OPENSSL_cleanse (copy + retained, len - retained);
			});
		if (storeType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
			ReadFromBufferEncrypted (GetBuffer (), GetBufferLen (), nullptr, dest, nullptr);
		else
			ReadFromBuffer (GetBuffer (), GetBufferLen (), dest);
		if (IsValid ()) retained = GetBufferLen ();
	}

	LeaseSet2::LeaseSet2 (const uint8_t * buf, size_t len, std::shared_ptr<const BlindedPublicKey> key,
		std::shared_ptr<LocalDestination> dest, const uint8_t * secret, CryptoKeyType preferredCrypto,
		uint8_t expectedAuth)
		: LeaseSet (true)
		, m_StoreType (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		, m_EncryptionType (0)
		, m_PreferredEncryptionType (preferredCrypto)
	{
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Invalid encrypted buffer length ", len);
			return;
		}
		SetBuffer (buf, len);
		ReadFromBufferEncrypted (GetBuffer (), GetBufferLen (), key, dest, secret, expectedAuth);
	}

	void LeaseSet2::ClearEncryptionState ()
	{
		m_EncryptionType = 0;
		m_Encryptor.Store (std::shared_ptr<i2p::crypto::CryptoKeyEncryptor> { });
	}

	void LeaseSet2::Update (
		const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest, bool verifySignature)
	{
		if (!buf || !len || len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Updated buffer length ", len, " is invalid. Not changed");
			return;
		}
		// The layout of the new buffer follows this object's outer layer,
		// not GetStoreType(): after a successful decryption that accessor
		// reports the inner type while the object still receives type-5
		// buffers keyed by the blinded store hash.
		const bool encryptedOuter = m_IsEncryptedOuter || m_StoreType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
		LeaseSet2 candidate (encryptedOuter ? static_cast<uint8_t> (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2) : m_StoreType,
			IsStoreLeases (), m_PreferredEncryptionType);
		candidate.SetBuffer (buf, len);
		if (encryptedOuter)
			// A floodfill cannot decrypt type 5 and has no secret/blinded key
			// here. Validate and keep the outer layer instead of leaving the
			// previous buffer's validity and leases in place.
			candidate.ReadFromBufferEncrypted (
				candidate.GetBuffer (), candidate.GetBufferLen (), nullptr, dest, nullptr);
		else
			candidate.ReadFromBuffer (candidate.GetBuffer (), candidate.GetBufferLen (), dest, false, verifySignature);
		if (!candidate.IsValid ())
		{
			LogPrint (eLogWarning, "LeaseSet2: Updated LeaseSet is invalid. Not changed");
			return;
		}
		if (encryptedOuter)
		{
			if (m_HasStoreHash && (!candidate.m_HasStoreHash || candidate.m_StoreHash != m_StoreHash))
			{
				LogPrint (eLogWarning, "LeaseSet2: Updated encrypted LeaseSet has another store key. Not changed");
				return;
			}
		}
		else
		{
			const auto identity = GetIdentity ();
			const auto candidateIdentity = candidate.GetIdentity ();
			if (identity && (!candidateIdentity || candidateIdentity->GetIdentHash () != identity->GetIdentHash ()))
			{
				LogPrint (eLogWarning, "LeaseSet2: Updated LeaseSet belongs to another destination. Not changed");
				return;
			}
		}
		if (IsValid () && candidate.GetPublishedTimestamp () <= m_PublishedTimestamp)
		{
			LogPrint (eLogDebug, "LeaseSet2: Updated LeaseSet is not newer. Not changed");
			return;
		}
		// Commit the validated base state and the derived LS2 fields only
		// after every check passed. The old snapshot is retired through the
		// atomic encryptor pointer and destroyed with the candidate.
		CommitUpdate (candidate);
		using std::swap;
		swap (m_StoreType, candidate.m_StoreType);
		swap (m_PublishedTimestamp, candidate.m_PublishedTimestamp);
		swap (m_IsPublic, candidate.m_IsPublic);
		swap (m_IsPublishedEncrypted, candidate.m_IsPublishedEncrypted);
		swap (m_IsEncryptedOuter, candidate.m_IsEncryptedOuter);
		swap (m_ClientAuthType, candidate.m_ClientAuthType);
		swap (m_BlindingAuthorization, candidate.m_BlindingAuthorization);
		swap (m_ClientGrant, candidate.m_ClientGrant);
		swap (m_ClientAuthRun, candidate.m_ClientAuthRun);
		swap (m_ClientAuthEnvelope, candidate.m_ClientAuthEnvelope);
		swap (m_RequiresBlindingSecret, candidate.m_RequiresBlindingSecret);
		swap (m_PreviousDailyStore, candidate.m_PreviousDailyStore);
		swap (m_TransientVerifier, candidate.m_TransientVerifier);
		swap (m_EncryptionType, candidate.m_EncryptionType);
		auto retiredEncryptor = m_Encryptor.Exchange (candidate.m_Encryptor.Load ());
		candidate.m_Encryptor.Store (std::move (retiredEncryptor));
		swap (m_EncryptionKeys, candidate.m_EncryptionKeys);
		swap (m_StoreHash, candidate.m_StoreHash);
		swap (m_HasStoreHash, candidate.m_HasStoreHash);
		swap (m_Properties, candidate.m_Properties);
	}

	bool LeaseSet2::IsNewer (const uint8_t * buf, size_t len) const
	{
		uint64_t expiration;
		return ExtractPublishedTimestamp (buf, len, expiration) > m_PublishedTimestamp;
	}

	void LeaseSet2::ReadFromBuffer (const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest,
		bool readIdentity, bool verifySignature)
	{
		// The same object is reused by Update(). Do not inherit validity,
		// offline verifier, flags or encryption keys from the old buffer.
		SetIsValid (false);
		m_TransientVerifier = nullptr;
		m_IsPublic = true;
		m_IsPublishedEncrypted = false;
		m_PublishedTimestamp = 0;
		ClearEncryptionState ();
		SetIsIncompatibleCrypto (false);
		SetEarliestLeaseDate (0);
		m_EncryptionKeys.clear ();
		m_Properties.CleanUp ();
		auto rejectParsed = [this] ()
		{
			SetIsValid (false);
			SetExpirationTime (0);
			SetEarliestLeaseDate (0);
			ClearEncryptionState ();
			m_EncryptionKeys.clear ();
			UpdateLeasesBegin ();
			UpdateLeasesEnd ();
			m_Properties.CleanUp ();
		};

		// standard LS2 header
		std::shared_ptr<const IdentityEx> identity;
		if (readIdentity || !GetIdentity ())
		{
			identity = netdb.NewIdentity (buf, len);
			if (!identity || !identity->IsValid () || !identity->GetFullLen ()) return;
			SetIdentity (identity);
		}
		else
			identity = GetIdentity ();
		// Match Java's destination policy: RSA LeaseSet signatures are not
		// accepted, while legacy RSA RouterInfo verification remains enabled.
		if (identity && identity->IsRSA ())
		{
			LogPrint (eLogWarning, "LeaseSet2: RSA destination signature type is not accepted");
			return;
		}
		size_t offset = identity->GetFullLen ();
		if (offset + 8 > len) return;
		m_PublishedTimestamp = bufbe32toh (buf + offset);
		offset += 4; // published timestamp (seconds)
		uint16_t expires = bufbe16toh (buf + offset);
		offset += 2; // expires (seconds)
		SetExpirationTime ((static_cast<uint64_t> (m_PublishedTimestamp) + expires) * 1000LL); // in milliseconds
		uint16_t flags = bufbe16toh (buf + offset);
		offset += 2; // flags
		if (flags & LEASESET2_FLAG_OFFLINE_KEYS)
		{
			// transient key
			m_TransientVerifier = ProcessOfflineSignature (identity, buf, len, offset, false);
			if (!m_TransientVerifier)
			{
				LogPrint (eLogError, "LeaseSet2: Offline signature failed");
				return;
			}
		}
		if (flags & LEASESET2_FLAG_UNPUBLISHED_LEASESET) m_IsPublic = false;
		// 0x04 (Java FLAG_BLINDED) only says that a future publication of
		// this unencrypted LS2 will be blinded/encrypted. It must not clear
		// the UNPUBLISHED flag: Java's getReceivedAsPublished() is
		// super && !isUnpublished(), so a 0x06 LS2 stays unpublished.
		if (flags & LEASESET2_FLAG_PUBLISHED_ENCRYPTED) m_IsPublishedEncrypted = true;
		// type specific part. Type 7 (Meta LS2) shares the standard LS2
		// header but has MetaLease entries (proposal 123, MetaLeaseSet.java).
		size_t s = 0;
		switch (m_StoreType)
		{
		case NETDB_STORE_TYPE_STANDARD_LEASESET2:
			s = ReadStandardLS2TypeSpecificPart (buf + offset, len - offset, dest);
			if (!s)
			{
				rejectParsed ();
				return;
			}
			break;
		case NETDB_STORE_TYPE_META_LEASESET2: s = ReadMetaLS2TypeSpecificPart (buf + offset, len - offset); break;
		default: LogPrint (eLogWarning, "LeaseSet2: Store type ", (int)m_StoreType, " is not supported"); return;
		}
		if (!s)
		{
			rejectParsed ();
			return;
		}
		offset += s;
		// The signature is part of the structure even when the caller already
		// verified it (Update/PopulateLeases). Reject a truncated trailing
		// signature before marking the object valid.
		auto signatureLen
			= m_TransientVerifier ? m_TransientVerifier->GetSignatureLen () : identity->GetSignatureLen ();
		if (offset > len || signatureLen > len - offset)
		{
			LogPrint (eLogWarning, "LeaseSet2: short buffer: wanted ", int (offset + signatureLen), " bytes, have ",
				int (len));
			rejectParsed ();
			return;
		}
		if (verifySignature || m_TransientVerifier)
		{
			// verify signature
			bool verified = m_TransientVerifier ? VerifySignature (m_TransientVerifier, buf, len, offset)
												: VerifySignature (identity, buf, len, offset);
			SetIsValid (verified);
		}
		else
			SetIsValid (true);
		if (!IsValid ())
			rejectParsed ();
		else
		{
			offset += signatureLen;
			SetBufferLen (offset);
		}
	}

	template <typename Verifier>
	bool LeaseSet2::VerifySignature (Verifier & verifier, const uint8_t * buf, size_t len, size_t signatureOffset)
	{
		auto signatureLen = verifier->GetSignatureLen ();
		if (signatureOffset > len || signatureLen > len - signatureOffset) return false;
		// The signed data is the canonical store type followed by the buffer.
		// Do not write buf[-1]: callers may pass a buffer that has no
		// preceding byte (for example the inner layer extracted from I2CP)
		// and the previous implementation performed an out-of-bounds store.
		// This scratch copy may contain a decrypted inner destination.
		SecureBytes signedData (signatureOffset + 1);
		signedData[0] = m_StoreType;
		std::copy_n (buf, signatureOffset, signedData.begin () + 1);
		bool verified = verifier->Verify (signedData.data (), signedData.size (), buf + signatureOffset);
		if (!verified) LogPrint (eLogWarning, "LeaseSet2: Verification failed");
		return verified;
	}

	size_t LeaseSet2::ReadStandardLS2TypeSpecificPart (
		const uint8_t * buf, size_t len, std::shared_ptr<LocalDestination> dest)
	{
		size_t offset = 0;
		// properties
		if (offset + 2 > len) return 0;
		uint16_t propertiesLen = bufbe16toh (buf + offset);
		if (propertiesLen > len - offset - 2) return 0;
		if (!ReadProperties (buf + offset, len - offset, propertiesLen, m_Properties)) return 0;
		offset += propertiesLen + 2;
		// key sections (LeaseSet2.java rejects 0 or more than MAX_KEYS)
		CryptoKeyType newEncryptionType = 0;
		std::shared_ptr<i2p::crypto::CryptoKeyEncryptor> newEncryptor;
		bool preferredKeyFound = false;
		if (offset + 1 > len) return 0;
		int numKeySections = buf[offset];
		offset++;
		if (numKeySections <= 0 || numKeySections > MAX_NUM_ENCRYPTION_KEYS)
		{
			LogPrint (eLogWarning, "LeaseSet2: Bad key count ", numKeySections);
			return 0;
		}
		m_EncryptionKeys.reserve (numKeySections);
		for (int i = 0; i < numKeySections; i++)
		{
			if (offset + 4 > len) return 0;
			uint16_t keyType = bufbe16toh (buf + offset);
			offset += 2; // encryption key type
			uint16_t encryptionKeyLen = bufbe16toh (buf + offset);
			offset += 2;
			if (offset + encryptionKeyLen > len) return 0;
			// LeaseSet2.java carries the explicit encLen on the wire. Use the
			// LS2 wire length (EC_P256 is 64 bytes), not the legacy key-file
			// size, so valid EC_P256 sections are not discarded.
			auto expectedKeyLen = GetLS2PublicKeyLen (keyType);
			if (expectedKeyLen && expectedKeyLen != encryptionKeyLen)
			{
				// Java PublicKey(type, data) rejects a known key type whose
				// explicit length does not match the type. Silently skipping
				// it used to make a malformed section part of a valid LS2.
				LogPrint (eLogWarning, "LeaseSet2: Key type ", keyType, " has length ", encryptionKeyLen, ", expected ",
					expectedKeyLen);
				return 0;
			}
			// Preserve every section in wire order, including an unknown type.
			// Java LeaseSet2 keeps every advertised key in a List and only
			// rejects a known type whose explicit length does not match, so
			// GetNumEncryptionKeys()/IsEncryptionKey() must see unknown types
			// too. They are retained inert: no encryptor is created for them
			// because IsSelectableLS2EncryptionKeyType() refuses every type
			// without a local implementation. Overwriting an earlier entry
			// would also make IsEncryptionKey() reject a key the publisher
			// (and the peer's ratchet) actually advertised.
			m_EncryptionKeys.push_back (
				{ keyType, std::vector<uint8_t> (buf + offset, buf + offset + encryptionKeyLen) });
			if (IsStoreLeases () && !preferredKeyFound && expectedKeyLen && // create encryptor with leases only
				IsSelectableLS2EncryptionKeyType (keyType) && (!dest || dest->SupportsEncryptionType (keyType)))
			{
				// Prefer the locally configured type (or the type the peer's
				// ratchet session selected), otherwise keep the first
				// supported key in the publisher's preference order without
				// advancing (proposal 123, "Encryption Key Preference").
				if (!newEncryptor || keyType == m_PreferredEncryptionType)
				{
					auto encryptor = i2p::data::IdentityEx::CreateEncryptor (keyType, buf + offset);
					if (encryptor)
					{
						newEncryptor = encryptor;
						newEncryptionType = keyType;
						preferredKeyFound = keyType == m_PreferredEncryptionType;
					}
				}
			}
			offset += encryptionKeyLen;
		}
		if (newEncryptor)
		{
			m_EncryptionType = newEncryptionType;
			m_Encryptor.Store (newEncryptor);
			SetIsIncompatibleCrypto (false);
		}
		else
		{
			ClearEncryptionState ();
			SetIsIncompatibleCrypto (true);
		}

		// leases
		if (offset + 1 > len) return 0;
		int numLeases = buf[offset];
		offset++;
		if (numLeases <= 0 || numLeases > MAX_NUM_LEASES)
		{
			LogPrint (eLogWarning, "LeaseSet2: Bad lease count ", numLeases);
			return 0;
		}
		if ((size_t)numLeases * LEASE2_SIZE > len - offset) return 0;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		// Deliberate divergence from Java 2.14.1: Java's standard LS2
		// validation checks the individual leases and does not enforce the
		// signed header `expires` on receipt. This node also rejects a header
		// that has already expired and caps one that is too far in the
		// future, because IsExpired()/cleanup are header-based here and a
		// stored entry that never expires would keep being served. Do not
		// relax these two checks without replacing the expiry rule used for
		// storage and serving. KademliaNetworkDatabaseFacade.MAX_LEASE_FUTURE
		// plus clock fudge. The old 12-minute check rejected valid LS2s from
		// peers whose clock was a few minutes fast.
		if (GetExpirationTime () > ts + LEASESET_MAX_LEASE_FUTURE + LEASESET2_CLOCK_FUDGE)
		{
			LogPrint (eLogWarning, "LeaseSet2: Expiration time is from future ", GetExpirationTime () / 1000LL);
			return 0;
		}
		if (GetExpirationTime () + LEASESET2_CLOCK_FUDGE <= ts)
		{
			// LeaseSet expiration is authoritative
			// (KademliaNetworkDatabaseFacade.validate)
			LogPrint (eLogWarning, "LeaseSet2: Expiration time is in the past ", GetExpirationTime () / 1000LL);
			return 0;
		}
		// Java validates the individual leases, not the published timestamp,
		// for a standard LS2: earliest > now - 10 min, latest > now - fudge,
		// latest <= now + CLOCK_FUDGE + MAX_LEASE_FUTURE. A stale published
		// timestamp with current leases is therefore still valid.
		uint64_t earliestLease = UINT64_MAX, latestLease = 0;
		for (int i = 0; i < numLeases; i++)
		{
			uint64_t endDate = static_cast<uint64_t> (bufbe32toh (buf + offset + i * LEASE2_SIZE + 36)) * 1000LL;
			if (endDate > ts + LEASESET_MAX_LEASE_FUTURE + LEASESET2_CLOCK_FUDGE)
			{
				LogPrint (eLogWarning, "LeaseSet2: Lease end date is from future ", endDate);
				return 0;
			}
			if (endDate < earliestLease) earliestLease = endDate;
			if (endDate > latestLease) latestLease = endDate;
		}
		if (earliestLease + LEASESET_MAX_LEASE_AGE <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet2: Earliest lease is too old ", earliestLease);
			return 0;
		}
		if (latestLease + LEASESET2_CLOCK_FUDGE <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet2: All leases are expired");
			return 0;
		}
		SetEarliestLeaseDate (earliestLease);
		if (IsStoreLeases ()) UpdateLeasesBegin ();
		for (int i = 0; i < numLeases; i++)
		{
			Lease lease { };
			lease.tunnelGateway = buf + offset;
			offset += 32; // gateway
			lease.tunnelID = bufbe32toh (buf + offset);
			offset += 4; // tunnel ID
			lease.endDate = bufbe32toh (buf + offset) * 1000LL;
			offset += 4; // end date
			if (IsStoreLeases ()) UpdateLease (lease, ts);
		}
		if (IsStoreLeases ()) UpdateLeasesEnd ();

		return (offset > len ? 0 : offset);
	}

	size_t LeaseSet2::ReadMetaLS2TypeSpecificPart (const uint8_t * buf, size_t len)
	{
		// Proposal 123, Meta LS2. Same layout as MetaLeaseSet.java:
		// properties, one byte entry count, MetaLease entries (40 bytes), one
		// byte revocation count, 32-byte revocations, then the standard
		// signature.
		size_t offset = 0;
		// properties
		if (offset + 2 > len) return 0;
		uint16_t propertiesLen = bufbe16toh (buf + offset);
		if (propertiesLen > len - offset - 2) return 0;
		if (!ReadProperties (buf + offset, len - offset, propertiesLen, m_Properties)) return 0;
		offset += propertiesLen + 2;
		// entries
		if (offset + 1 > len) return 0;
		uint8_t numEntries = buf[offset++];
		// MetaLeaseSet.readBytes() adds every entry through
		// LeaseSet.addLease(), which enforces MAX_LEASES (16); a 17th entry
		// throws.
		if (numEntries > MAX_NUM_LEASES)
		{
			LogPrint (eLogWarning, "LeaseSet2: Too many Meta leases ", (int)numEntries);
			return 0;
		}
		if ((size_t)numEntries * META_LEASE_SIZE > len - offset) return 0;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		uint64_t expiration = GetExpirationTime ();
		// Meta LS2 may live for hours (proposal 123: max 18.2 hours).
		if (expiration + LEASESET2_CLOCK_FUDGE <= ts
			|| expiration > ts + LEASESET2_META_MAX_FUTURE + LEASESET2_CLOCK_FUDGE)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta expiration time is invalid ", expiration / 1000LL);
			return 0;
		}
		if (m_PublishedTimestamp * 1000LL + LEASESET_MAX_LEASE_AGE <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta published time is too old ", m_PublishedTimestamp);
			return 0;
		}
		if (numEntries == 0)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta LeaseSet has no entries");
			return 0;
		}
		uint64_t earliestEntry = UINT64_MAX, latestEntry = 0;
		bool hasCurrentEntry = false;
		for (int i = 0; i < numEntries; i++)
		{
			const uint8_t * entry = buf + offset;
			// flags at entry[32..33], type at entry[34], cost at entry[35],
			// 4-byte expiration at entry[36..39]. Java's MetaLease.readBytes()
			// skips the flags and writeBytes() always emits zero, so a signed
			// entry with non-zero flags cannot re-serialise to the same bytes.
			if (bufbe16toh (entry + 32) != 0)
			{
				LogPrint (eLogWarning, "LeaseSet2: Non-zero Meta lease flags are not canonical");
				return 0;
			}
			uint64_t endDate = bufbe32toh (entry + 36) * 1000LL;
			if (endDate < earliestEntry) earliestEntry = endDate;
			if (endDate > latestEntry) latestEntry = endDate;
			if (endDate + LEASESET2_CLOCK_FUDGE > ts) hasCurrentEntry = true;
			offset += META_LEASE_SIZE;
		}
		// Java's MetaLeaseSet.readBytes() adds every entry through
		// LeaseSet2.addLease(), which rewrites _expires to the latest entry,
		// and MetaLeaseSet.writeBytesWithoutSig() re-serialises the signed
		// header from that value. verifySignature() therefore compares the
		// received bytes with the re-serialised ones, so a Meta LS2 is only
		// accepted when the signed header `expires` equals
		// latestEntry - published exactly, in either direction. Clamping the
		// local copy instead let this node store, flood and serve a Meta LS2
		// that every Java peer rejects as a bad signature.
		if (expiration != latestEntry)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta expiration ", expiration / 1000LL,
				" doesn't match the latest entry ", latestEntry / 1000LL);
			return 0;
		}
		// Java's validate() uses min(earliest entry, published) for the age
		// check and min(latest entry, header expiration) for freshness. Both
		// bounds now agree by construction, so the canonical header value is
		// sufficient here.
		if (expiration > ts + LEASESET2_META_MAX_FUTURE + LEASESET2_CLOCK_FUDGE)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta latest lease/expiration is from future ", expiration);
			return 0;
		}
		if (earliestEntry + LEASESET_MAX_LEASE_AGE <= ts)
		{
			LogPrint (eLogWarning, "LeaseSet2: Earliest Meta lease is too old ", earliestEntry);
			return 0;
		}
		if (!hasCurrentEntry)
		{
			LogPrint (eLogWarning, "LeaseSet2: All Meta leases are expired");
			return 0;
		}
		// Java's MetaLeaseSet derives getEarliestLeaseDate() from its
		// entries, so cross-type LS1/Meta replacement must compare this value
		// rather than the zero sentinel used for encrypted outer layers.
		SetEarliestLeaseDate (earliestEntry);
		// writeBytesWithoutSig() always writes a zero revocation count, so
		// Java's re-serialisation cannot reproduce a signed buffer that
		// carries revocations and verifySignature() fails for any count > 0.
		// Java 2.14.1 also leaves revocation processing as a TODO. Refuse the
		// list rather than accepting a shape no peer can verify.
		if (offset + 1 > len) return 0;
		uint8_t numRevocations = buf[offset++];
		if (numRevocations)
		{
			LogPrint (eLogWarning, "LeaseSet2: Meta revocations are not accepted ", (int)numRevocations);
			return 0;
		}
		return offset;
	}

	void LeaseSet2::ReadFromBufferEncrypted (const uint8_t * buf, size_t len,
		std::shared_ptr<const BlindedPublicKey> key, std::shared_ptr<LocalDestination> dest, const uint8_t * secret,
		uint8_t expectedAuth)
	{
		// Reused objects (Update) must not keep the previous outer validity,
		// leases, keys or flags while parsing a new encrypted buffer.
		SetIsValid (false);
		UpdateLeasesBegin ();
		UpdateLeasesEnd ();
		SetExpirationTime (0);
		SetIdentity (nullptr); // an encrypted outer layer has no Destination
		m_StoreType = NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
		// Recorded before any field is read so Update()/IsNewer() keep using
		// the outer layout even after a successful decryption replaces
		// m_StoreType with the inner type.
		m_IsEncryptedOuter = true;
		m_ClientAuthType = 0;
		m_BlindingAuthorization.reset ();
		m_ClientGrant.reset ();
		m_ClientAuthRun.reset ();
		m_ClientAuthEnvelope.clear ();
		m_RequiresBlindingSecret = false;
		m_PreviousDailyStore.Fill (0);
		m_TransientVerifier = nullptr;
		m_HasStoreHash = false;
		m_IsPublic = true;
		m_IsPublishedEncrypted = false;
		m_EncryptionType = 0;
		ClearEncryptionState ();
		SetIsIncompatibleCrypto (false);
		SetEarliestLeaseDate (0);
		m_EncryptionKeys.clear ();
		m_Properties.CleanUp ();

		size_t offset = 0;
		// blinded key
		if (len < 2) return;
		const uint8_t * stA1 = buf + offset; // stA1 = blinded signature type, 2 bytes big endian
		uint16_t blindedKeyType = bufbe16toh (stA1);
		offset += 2;
		// Java LeaseSet2.verifySignature() rejects an RSA transient/blinded
		// signature type before any public-key operation. Otherwise every
		// untrusted type-5 store can force a 4096-bit RSA verify.
		if (IsRSASigningKeyType (blindedKeyType))
		{
			LogPrint (eLogWarning, "LeaseSet2: RSA blinded signature type is not accepted");
			return;
		}
		std::unique_ptr<i2p::crypto::Verifier> blindedVerifier (i2p::data::IdentityEx::CreateVerifier (blindedKeyType));
		if (!blindedVerifier) return;
		auto blindedKeyLen = blindedVerifier->GetPublicKeyLen ();
		if (offset + blindedKeyLen > len) return;
		const uint8_t * blindedPublicKey = buf + offset;
		blindedVerifier->SetPublicKey (blindedPublicKey);
		{
			// Proposal 123: store key = SHA256(blinded sig type || blinded
			// public key).
			std::vector<uint8_t> hashInput (2 + blindedKeyLen);
			memcpy (hashInput.data (), stA1, 2);
			memcpy (hashInput.data () + 2, blindedPublicKey, blindedKeyLen);
			uint8_t hash[32];
			if (!SHA256 (hashInput.data (), hashInput.size (), hash)) return;
			memcpy (m_StoreHash, hash, 32);
			m_HasStoreHash = true;
		}
		offset += blindedKeyLen;
		// expiration
		if (offset + 8 > len) return;
		const uint8_t * publishedTimestamp = buf + offset;
		m_PublishedTimestamp = bufbe32toh (publishedTimestamp);
		offset += 4; // published timestamp (seconds)
		uint16_t expires = bufbe16toh (buf + offset);
		offset += 2; // expires (seconds)
		SetExpirationTime ((static_cast<uint64_t> (m_PublishedTimestamp) + expires) * 1000LL); // in milliseconds
		// Java validates the encrypted outer layer using published as
		// earliest and expires as latest. Enforce this for every reader,
		// including client updates without a netDb store.
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		if (m_PublishedTimestamp * 1000ULL + LEASESET_MAX_LEASE_AGE <= now
			|| GetExpirationTime () + LEASESET2_CLOCK_FUDGE <= now
			|| GetExpirationTime () > now + LEASESET_MAX_LEASE_FUTURE + LEASESET2_CLOCK_FUDGE)
			return;
		uint16_t flags = bufbe16toh (buf + offset);
		offset += 2; // flags
		// Java's getReceivedAsPublished() excludes unpublished entries for
		// every LS2 type, including encrypted LS2.
		if (flags & LEASESET2_FLAG_UNPUBLISHED_LEASESET) m_IsPublic = false;
		if (flags & LEASESET2_FLAG_PUBLISHED_ENCRYPTED) m_IsPublishedEncrypted = true;
		if (flags & LEASESET2_FLAG_OFFLINE_KEYS)
		{
			// transient key
			m_TransientVerifier = ProcessOfflineSignature (blindedVerifier, buf, len, offset, false);
			if (!m_TransientVerifier)
			{
				LogPrint (eLogError, "LeaseSet2: Offline signature failed");
				return;
			}
		}
		// outer ciphertext
		if (offset + 2 > len) return;
		uint16_t lenOuterCiphertext = bufbe16toh (buf + offset);
		offset += 2;
		// EncryptedLeaseSet.MIN_ENCRYPTED_SIZE is 8 + 16 = 24. The layer 1
		// plaintext still needs a salt and a flag byte, but that is checked
		// below once the outer signature has been authenticated.
		if (lenOuterCiphertext < 24 || lenOuterCiphertext > len - offset) return;
		const uint8_t * outerCiphertext = buf + offset;
		offset += lenOuterCiphertext;
		// verify signature
		bool verified = m_TransientVerifier ? VerifySignature (m_TransientVerifier, buf, len, offset)
											: VerifySignature (blindedVerifier, buf, len, offset);
		SetIsValid (verified);
		// handle ciphertext
		if (verified && key)
		{
			// We must verify the inner LeaseSet again in Layer 2. Once a key
			// is supplied a too-short ciphertext is malformed, not merely an
			// outer-only entry that a floodfill would store.
			SetIsValid (false);
			if (lenOuterCiphertext < 33) // outerSalt(32) + layer 1 flags(1)
			{
				LogPrint (eLogError, "LeaseSet2: Encrypted payload is too short ", lenOuterCiphertext);
				return;
			}
			if (blindedKeyType == key->GetBlindedSigType ())
			{
				// verify blinding
				char date[9];
				i2p::util::GetDateString (m_PublishedTimestamp, date);
				std::vector<uint8_t> blinded (blindedKeyLen);
				if (key->GetBlindedKey (date, blinded.data ()) != blindedKeyLen
					|| memcmp (blindedPublicKey, blinded.data (), blindedKeyLen))
				{
					LogPrint (eLogError, "LeaseSet2: Blinded public key doesn't match");
					return;
				}
			}
			else
			{
				LogPrint (eLogError, "LeaseSet2: Unexpected blinded key type ", blindedKeyType, " instead ",
					key->GetBlindedSigType ());
				return;
			}
			// Remember the outer metadata. The inner layer must not make the
			// object appear newer or valid for longer than the signed outer
			// expiry that the netDb store rules validated.
			const uint32_t outerPublishedTimestamp = m_PublishedTimestamp;
			const uint64_t outerExpirationTime = GetExpirationTime ();
			const bool outerIsPublic = m_IsPublic;
			// outer key
			// outerInput = subcredential || publishedTimestamp
			uint8_t subcredential[36] { }, keys[64] { }, innerInput[68] { };
			auto clearSecrets = i2p::modern::ScopeExit (
				[&] () noexcept
				{
					OPENSSL_cleanse (subcredential, sizeof (subcredential));
					OPENSSL_cleanse (keys, sizeof (keys));
					OPENSSL_cleanse (innerInput, sizeof (innerInput));
				});
			key->GetSubcredential (blindedPublicKey, blindedKeyLen, subcredential);
			memcpy (subcredential + 32, publishedTimestamp, 4);
			// outerSalt = outerCiphertext[0:32]
			// keys = HKDF(outerSalt, outerInput, "ELS2_L1K", 44)
			if (!i2p::crypto::HKDF (outerCiphertext, subcredential, 36, "ELS2_L1K", keys)) return;
			// decrypt Layer 1
			// outerKey = keys[0:31]
			// outerIV = keys[32:43]
			size_t lenOuterPlaintext = lenOuterCiphertext - 32;
			SecureBytes outerPlainText (lenOuterPlaintext);
			i2p::crypto::ChaCha20 (outerCiphertext + 32, lenOuterPlaintext, keys, keys + 32, outerPlainText.data ());
			if (expectedAuth && (outerPlainText.empty () || (outerPlainText[0] & 15) != expectedAuth)) return;
			// inner key
			// innerInput = authCookie || subcredential || publishedTimestamp
			// innerSalt = innerCiphertext[0:32]
			// keys = HKDF(innerSalt, innerInput, "ELS2_L2K", 44)
			size_t authDataLen
				= ExtractClientAuthData (outerPlainText.data (), lenOuterPlaintext, secret, subcredential, innerInput);
			if (authDataLen == static_cast<size_t> (-1))
			{
				LogPrint (eLogError, "LeaseSet2: Invalid or undecryptable client auth data");
				return;
			}
			if (lenOuterPlaintext
				< authDataLen + 34) // flag + authData + inner salt + at least one byte of inner plaintext
			{
				LogPrint (eLogError, "LeaseSet2: Outer plaintext is too short ", lenOuterPlaintext);
				return;
			}
			if (authDataLen > 0)
			{
				memcpy (innerInput + 32, subcredential, 36);
				if (!i2p::crypto::HKDF (outerPlainText.data () + 1 + authDataLen, innerInput, 68, "ELS2_L2K", keys))
					return;
			}
			else
			// no authData presented, innerInput = subcredential ||
			// publishedTimestamp skip 1 byte flags
			{
				if (!i2p::crypto::HKDF (outerPlainText.data () + 1, subcredential, 36, "ELS2_L2K", keys)) return;
			}
			// decrypt Layer 2
			// innerKey = keys[0:31]
			// innerIV = keys[32:43]
			size_t lenInnerPlaintext = lenOuterPlaintext - 32 - 1 - authDataLen;
			SecureBytes innerPlainText (lenInnerPlaintext);
			i2p::crypto::ChaCha20 (outerPlainText.data () + 32 + 1 + authDataLen, lenInnerPlaintext, keys, keys + 32,
				innerPlainText.data ());
			if (innerPlainText[0] == NETDB_STORE_TYPE_STANDARD_LEASESET2
				|| innerPlainText[0] == NETDB_STORE_TYPE_META_LEASESET2)
			{
				// Keep the decrypted bytes in temporary storage until the
				// inner signature and its destination binding both pass.
				m_StoreType = innerPlainText[0];
				m_TransientVerifier = nullptr; // Layer 2 has a signer of its own
				// parse and verify Layer 2
				ReadFromBuffer (innerPlainText.data () + 1, lenInnerPlaintext - 1, dest);
				// A separately signed inner object must belong to the
				// requested unblinded signing key. Its transient signer
				// does not replace the destination identity. Preserve
				// Java's acceptance of authenticated inner padding.
				auto identity = GetIdentity ();
				if (!IsValid () || !identity || GetBufferLen () > lenInnerPlaintext - 1
					|| identity->GetSigningKeyType () != key->GetSigType ()
					|| identity->GetSigningPublicKeyLen () != key->GetPublicKeyLen ()
					|| !identity->GetSigningPublicKeyBuffer ()
					|| memcmp (identity->GetSigningPublicKeyBuffer (), key->GetPublicKey (), key->GetPublicKeyLen ()))
				{
					SetIsValid (false);
					SetBufferLen (0);
					SetIdentity (nullptr);
					SetExpirationTime (0);
					SetEarliestLeaseDate (0);
					m_TransientVerifier = nullptr;
					ClearEncryptionState ();
					m_EncryptionKeys.clear ();
					UpdateLeasesBegin ();
					UpdateLeasesEnd ();
					m_Properties.CleanUp ();
					return;
				}
				// ReadFromBuffer reduced the length to the canonical
				// signed body. Never retain authenticated padding.
				SetBuffer (innerPlainText.data () + 1, GetBufferLen ());
				// Keep the outer timestamp/flags for IsNewer/IsPublic and do
				// not extend the lifetime beyond the signed outer expiry.
				m_PublishedTimestamp = outerPublishedTimestamp;
				if (GetExpirationTime () > outerExpirationTime) SetExpirationTime (outerExpirationTime);
				m_IsPublic = outerIsPublic;
				m_ClientAuthType = authDataLen ? static_cast<uint8_t> (outerPlainText[0] & 15) : 0;
				m_RequiresBlindingSecret = key->HasSecret ();
				if (m_RequiresBlindingSecret && outerPublishedTimestamp >= 86400)
				{
					char previousDate[9] { };
					i2p::util::GetDateString (outerPublishedTimestamp - 86400, previousDate);
					if (previousDate[0]) m_PreviousDailyStore = key->GetStoreHash (previousDate);
				}
				// Preserve the inner PUBLISHED_ENCRYPTED bit. Streaming uses
				// IsPublishedEncrypted() to decide whether a refresh must ask
				// for the blinded LeaseSet after the decrypted leases expire.
				// Only the outer public/expiry metadata is authoritative.
			}
			else
				LogPrint (eLogError, "LeaseSet2: Unexpected LeaseSet type ", (int)innerPlainText[0],
					" inside encrypted LeaseSet");
		}
		else
		{
			// we set actual length of encrypted buffer
			offset
				+= m_TransientVerifier ? m_TransientVerifier->GetSignatureLen () : blindedVerifier->GetSignatureLen ();
			if (offset > len) return;
			SetBufferLen (offset);
		}
	}

	void LeaseSet2::SetClientAuthHKDFFailureForTesting (bool fail) noexcept
	{
		g_ClientAuthHKDFFailure.store (fail, std::memory_order_relaxed);
	}

	bool LeaseSet2::TakeClientAuthHKDFFailureForTesting () noexcept
	{
		return g_ClientAuthHKDFFailure.exchange (false, std::memory_order_relaxed);
	}

	// helper for ExtractClientAuthData
	static inline bool GetAuthCookie (
		const uint8_t * authClients, int numClients, const uint8_t * okm, uint8_t * authCookie)
	{
		// try to find clientCookie_i for clientID_i = okm[44:51]
		for (int i = 0; i < numClients; i++)
		{
			if (!memcmp (okm + 44, authClients + i * 40, 8)) // clientID_i
			{
				// clientKey_i = okm[0:31]
				// clientIV_i = okm[32:43]
				i2p::crypto::ChaCha20 (authClients + i * 40 + 8, 32, okm, okm + 32, authCookie); // clientCookie_i
				return true;
			}
		}
		return false;
	}

	/*
	 * @brief Decode per-client authorization data and derive the auth
	 *        cookie.
	 * @return bytes consumed, 0 when the message declares no client auth,
	 *         or size_t(-1) on any validation or derivation failure.
	 *
	 * The secret never leaves this function: it is used as the DH private
	 * key or hashed into the PSK input and is never logged. Both
	 * derivation inputs bind the recipient's key/PSK to the subcredential
	 * and the salt/ephemeral key, so a cookie from another destination or
	 * another blinded period cannot be replayed. The client entry list is
	 * bounded by the remaining buffer before it is walked, and a client
	 * identifier match is the only way the cookie is produced.
	 *
	 * Secret-derived intermediate buffers are cleansed on every return.
	 */
	size_t LeaseSet2::ExtractClientAuthData (const uint8_t * buf, size_t len, const uint8_t * secret,
		const uint8_t * subcredential, uint8_t * authCookie) const
	{
		static constexpr size_t AUTH_DATA_FAILED = static_cast<size_t> (-1);
		if (len < 1) return AUTH_DATA_FAILED;
		size_t offset = 0;
		uint8_t flag = buf[offset];
		offset++; // flag
		// Bits 3-1 describe the auth scheme only when bit 0 is set.
		uint8_t scheme = flag & 0x0E;
		if (!(flag & 0x01)) // no per-client auth
			return scheme ? AUTH_DATA_FAILED : 0;
		if (scheme == 0x00) // DH
		{
			if (offset + 34 > len) // ephemeralPublicKey(32) + numClients(2)
			{
				LogPrint (eLogError, "LeaseSet2: Buffer too short for DH auth data header");
				return AUTH_DATA_FAILED;
			}
			const uint8_t * ephemeralPublicKey = buf + offset;
			offset += 32; // ephemeralPublicKey
			uint16_t numClients = bufbe16toh (buf + offset);
			offset += 2; // clients
			const uint8_t * authClients = buf + offset;
			offset += (size_t)numClients * 40; // authClients
			if (offset > len)
			{
				LogPrint (eLogError, "LeaseSet2: Too many clients ", numClients, " in DH auth data");
				return AUTH_DATA_FAILED;
			}
			if (!numClients)
			{
				LogPrint (eLogError, "LeaseSet2: DH auth data has no clients");
				return AUTH_DATA_FAILED;
			}
			if (!secret)
			{
				// Java throws DataFormatException rather than continuing with
				// an uninitialised authCookie.
				LogPrint (eLogError, "LeaseSet2: Can't calculate authCookie: csk_i is not provided");
				return AUTH_DATA_FAILED;
			}
			i2p::crypto::X25519Keys ck (secret, nullptr); // derive cpk_i from csk_i
			uint8_t authInput[100];
			auto cleanseAuthInput
				= i2p::modern::ScopeExit ([&authInput] () { OPENSSL_cleanse (authInput, sizeof (authInput)); });
			if (!ck.Agree (ephemeralPublicKey, authInput)) // sharedSecret is first 32 bytes of authInput
			{
				LogPrint (eLogError, "LeaseSet2: DH auth key agreement failed");
				return AUTH_DATA_FAILED;
			}
			memcpy (authInput + 32, ck.GetPublicKey (), 32); // cpk_i
			memcpy (authInput + 64, subcredential, 36);
			uint8_t okm[64]; // 52 actual data
			auto cleanseOKM = i2p::modern::ScopeExit ([&okm] () { OPENSSL_cleanse (okm, sizeof (okm)); });
			if (TakeClientAuthHKDFFailureForTesting ()
				|| !i2p::crypto::HKDF (ephemeralPublicKey, authInput, 100, "ELS2_XCA", okm))
				return AUTH_DATA_FAILED;
			if (!GetAuthCookie (authClients, numClients, okm, authCookie))
			{
				LogPrint (eLogError, "LeaseSet2: Client cookie DH not found");
				return AUTH_DATA_FAILED;
			}
		}
		else if (scheme == 0x02) // PSK
		{
			if (offset + 34 > len) // authSalt(32) + numClients(2)
			{
				LogPrint (eLogError, "LeaseSet2: Buffer too short for PSK auth data header");
				return AUTH_DATA_FAILED;
			}
			const uint8_t * authSalt = buf + offset;
			offset += 32; // authSalt
			uint16_t numClients = bufbe16toh (buf + offset);
			offset += 2; // clients
			const uint8_t * authClients = buf + offset;
			offset += (size_t)numClients * 40; // authClients
			if (offset > len)
			{
				LogPrint (eLogError, "LeaseSet2: Too many clients ", numClients, " in PSK auth data");
				return AUTH_DATA_FAILED;
			}
			if (!numClients)
			{
				LogPrint (eLogError, "LeaseSet2: PSK auth data has no clients");
				return AUTH_DATA_FAILED;
			}
			if (!secret)
			{
				LogPrint (eLogError, "LeaseSet2: Can't calculate authCookie: psk_i is not provided");
				return AUTH_DATA_FAILED;
			}
			uint8_t authInput[68];
			auto cleanseAuthInput
				= i2p::modern::ScopeExit ([&authInput] () { OPENSSL_cleanse (authInput, sizeof (authInput)); });
			memcpy (authInput, secret, 32);
			memcpy (authInput + 32, subcredential, 36);
			uint8_t okm[64]; // 52 actual data
			auto cleanseOKM = i2p::modern::ScopeExit ([&okm] () { OPENSSL_cleanse (okm, sizeof (okm)); });
			if (TakeClientAuthHKDFFailureForTesting () || !i2p::crypto::HKDF (authSalt, authInput, 68, "ELS2PSKA", okm))
				return AUTH_DATA_FAILED;
			if (!GetAuthCookie (authClients, numClients, okm, authCookie))
			{
				LogPrint (eLogError, "LeaseSet2: Client cookie PSK not found");
				return AUTH_DATA_FAILED;
			}
		}
		else
		{
			LogPrint (eLogError, "LeaseSet2: Unknown client auth type ", (int)flag);
			return AUTH_DATA_FAILED;
		}
		return offset - 1;
	}

	bool LeaseSet2::Encrypt (const uint8_t * data, uint8_t * encrypted) const
	{
		if (!encrypted) return false;
		auto encryptor = m_Encryptor.Load ();
		return encryptor && encryptor->Encrypt (data, encrypted);
	}

	const uint8_t * LeaseSet2::GetElGamalKey () const
	{
		if (IsIncompatibleCrypto ()) return nullptr;
		const uint8_t * selected = nullptr;
		for (const auto & section : m_EncryptionKeys)
		{
			if (section.type != CRYPTO_KEY_TYPE_ELGAMAL) continue;
			// A repeated type with different keys does not prove which
			// encryptor was installed. Start a fresh session in that case.
			if (section.key.size () != 256 || (selected && memcmp (selected, section.key.data (), 256)))
				return nullptr;
			selected = section.key.data ();
		}
		return selected;
	}

	bool LeaseSet2::IsEncryptionKey (CryptoKeyType type, const uint8_t * key) const
	{
		if (!key) return false;
		// Do not assume X25519: ML-KEM and future key types have other
		// lengths. Compare against the stored LS2 wire section instead of a
		// computed length so an unknown type is matched with the opaque
		// length the publisher advertised, exactly like Java's List
		// comparison. Whether the type is usable is a separate question (see
		// IsSelectableLS2EncryptionKeyType). Every advertised section is
		// kept, including a repeated type. Java's List may contain the same
		// type twice and either key can be the one the peer's ratchet
		// selected, so match any section rather than only the last one.
		for (const auto & section : m_EncryptionKeys)
		{
			if (section.type != type || section.key.empty ()) continue;
			if (!memcmp (section.key.data (), key, section.key.size ())) return true;
		}
		return false;
	}

	bool LeaseSet2::IsStoreKey (const IdentHash & key) const
	{
		if (!IsValid () || key.IsZero ()) return false;
		if (m_HasStoreHash) return m_StoreHash == key;
		auto identity = GetIdentity ();
		return identity && identity->GetIdentHash () == key;
	}

	std::shared_ptr<LeaseSet2> LeaseSet2::MakeInnerSnapshot () const
	{
		const auto identity = GetIdentity ();
		if (!IsValid () || !m_IsEncryptedOuter || !m_HasStoreHash || !identity || !GetExpirationTime ()
			|| (m_StoreType != NETDB_STORE_TYPE_STANDARD_LEASESET2 && m_StoreType != NETDB_STORE_TYPE_META_LEASESET2))
			return nullptr;
		auto inner = std::make_shared<LeaseSet2> (m_StoreType, GetBuffer (), GetBufferLen (), false);
		if (!inner->IsStoreKey (identity->GetIdentHash ())) return nullptr;
		// Re-parsing exposes the inner publication time for ordering.
		// It must not extend local use beyond the enclosing record.
		inner->SetExpirationTime (std::min (inner->GetExpirationTime (), GetExpirationTime ()));
		return inner;
	}

	uint64_t LeaseSet2::ExtractExpirationTimestamp (const uint8_t * buf, size_t len) const
	{
		uint64_t expiration = 0;
		ExtractPublishedTimestamp (buf, len, expiration);
		return expiration;
	}

	uint64_t LeaseSet2::ExtractPublishedTimestamp (const uint8_t * buf, size_t len, uint64_t & expiration) const
	{
		if (!buf || len < 8) return 0;
		if (m_IsEncryptedOuter || m_StoreType == NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
		{
			// encrypted LS2. The object's buffer may already hold the
			// decrypted inner layer, so this is decided by the outer layer
			// this object was created for, not by GetStoreType().
			size_t offset = 0;
			uint16_t blindedKeyType = bufbe16toh (buf + offset);
			offset += 2;
			if (IsRSASigningKeyType (blindedKeyType)) return 0;
			std::unique_ptr<i2p::crypto::Verifier> blindedVerifier (
				i2p::data::IdentityEx::CreateVerifier (blindedKeyType));
			if (!blindedVerifier) return 0;
			auto blindedKeyLen = blindedVerifier->GetPublicKeyLen ();
			if (offset + blindedKeyLen + 6 > len) return 0;
			offset += blindedKeyLen;
			uint32_t timestamp = bufbe32toh (buf + offset);
			offset += 4;
			uint16_t expires = bufbe16toh (buf + offset);
			offset += 2;
			expiration = (static_cast<uint64_t> (timestamp) + expires) * 1000LL;
			return timestamp;
		}
		else
		{
			auto identity = GetIdentity ();
			if (!identity) return 0;
			size_t offset = identity->GetFullLen ();
			if (offset + 6 > len) return 0;
			uint32_t timestamp = bufbe32toh (buf + offset);
			offset += 4;
			uint16_t expires = bufbe16toh (buf + offset);
			offset += 2;
			expiration = (static_cast<uint64_t> (timestamp) + expires) * 1000LL;
			return timestamp;
		}
	}

	LocalLeaseSet::LocalLeaseSet (std::shared_ptr<const IdentityEx> identity, const uint8_t * encryptionPublicKey,
		std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> tunnels)
		: m_ExpirationTime (0)
		, m_Identity (identity)
		, m_BufferLen (0)
	{
		if (!m_Identity || !encryptionPublicKey)
		{
			LogPrint (eLogError, "LeaseSet: Can't create a local LeaseSet without identity and encryption key");
			return;
		}
		int num = static_cast<int> (tunnels.size ());
		if (num > MAX_NUM_LEASES) num = MAX_NUM_LEASES;
		// identity
		auto signingKeyLen = m_Identity->GetSigningPublicKeyLen ();
		m_BufferLen
			= m_Identity->GetFullLen () + 256 + signingKeyLen + 1 + num * LEASE_SIZE + m_Identity->GetSignatureLen ();
		if (m_BufferLen > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet: Local LeaseSet buffer is too long ", m_BufferLen);
			m_BufferLen = 0;
			return;
		}
		m_Buffer = std::make_unique<uint8_t[]> (m_BufferLen);
		auto offset = m_Identity->ToBuffer (m_Buffer.get (), m_BufferLen);
		memcpy (m_Buffer.get () + offset, encryptionPublicKey, 256);
		offset += 256;
		memset (m_Buffer.get () + offset, 0, signingKeyLen);
		offset += signingKeyLen;
		// num leases
		auto numLeasesPos = offset;
		m_Buffer[offset] = static_cast<uint8_t> (num);
		offset++;
		// leases
		m_Leases = m_Buffer.get () + offset;
		auto currentTime = i2p::util::GetMillisecondsSinceEpoch ();
		int skipped = 0;
		for (int i = 0; i < num; i++)
		{
			if (!tunnels[i])
			{
				skipped++;
				continue;
			}
			uint64_t ts = tunnels[i]->GetCreationTime () + i2p::tunnel::TUNNEL_EXPIRATION_TIMEOUT
				- i2p::tunnel::TUNNEL_EXPIRATION_THRESHOLD; // 1 minute before expiration
			ts *= 1000; // in milliseconds
			if (ts <= currentTime)
			{
				// already expired, skip
				skipped++;
				continue;
			}
			if (ts > m_ExpirationTime) m_ExpirationTime = ts;
			// make sure leaseset is newer than previous, but adding some time to
			// expiration date
			ts += (currentTime - tunnels[i]->GetCreationTime () * 1000LL) * 2
				/ i2p::tunnel::TUNNEL_EXPIRATION_TIMEOUT; // up to 2 secs
			memcpy (m_Buffer.get () + offset, tunnels[i]->GetNextIdentHash (), 32);
			offset += 32; // gateway id
			htobe32buf (m_Buffer.get () + offset, tunnels[i]->GetNextTunnelID ());
			offset += 4; // tunnel id
			htobe64buf (m_Buffer.get () + offset, ts);
			offset += 8; // end date
		}
		if (skipped > 0)
		{
			// adjust num leases
			if (skipped > num) skipped = num;
			num -= skipped;
			m_BufferLen -= skipped * LEASE_SIZE;
			m_Buffer[numLeasesPos] = static_cast<uint8_t> (num);
		}
		// we don't sign it yet. must be signed later on
	}

	LocalLeaseSet::LocalLeaseSet (std::shared_ptr<const IdentityEx> identity, const uint8_t * buf, size_t len)
		: m_ExpirationTime (0)
		, m_Identity (identity)
		, m_BufferLen (0)
	{
		if (buf && len && len <= MAX_LS_BUFFER_SIZE)
		{
			m_BufferLen = len;
			m_Buffer = std::make_unique<uint8_t[]> (m_BufferLen);
			memcpy (m_Buffer.get (), buf, len);
		}
		else
		{
			m_Buffer.reset ();
			m_BufferLen = 0;
		}
	}

	bool LocalLeaseSet::IsExpired () const
	{
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		return ts >= m_ExpirationTime;
	}

	bool LeaseSetBufferValidate (const uint8_t * ptr, size_t sz, uint64_t & expires)
	{
		expires = 0;
		if (!ptr || !sz || sz > MAX_LS_BUFFER_SIZE) return false;
		// I2CP retains the supplied span in full. Require the exact signed
		// LS1 body even though the netDb reader can trim trailing padding.
		const LeaseSet parsed (ptr, sz, false);
		if (!parsed.IsValid () || parsed.GetBufferLen () != sz
			|| parsed.GetExpirationTime () <= LEASE_ENDDATE_THRESHOLD)
			return false;
		expires = parsed.GetExpirationTime () - LEASE_ENDDATE_THRESHOLD;
		return true;
	}

	LeaseSetServiceRecords::LeaseSetServiceRecords (const i2p::util::Mapping * params)
	{
		if (!params) return;
		i2p::util::Mapping records;
		size_t index = 0;
		// Mapping iteration sorts the single-digit suffixes. Reject
		// gaps, duplicate public keys and an eleventh record.
		for (const auto & [option, pair] : params->GetOptions ())
		{
			if (!option.starts_with (Prefix)) continue;
			const auto split = pair.find ('=');
			if (index >= 10 || option.size () != Prefix.size () + 1 || option.back () != static_cast<char> ('0' + index)
				|| !split || split == pair.npos || pair.size () > 255)
				throw std::invalid_argument ("Invalid LeaseSet service record");
			++index;
			const auto key = std::string_view (pair).substr (0, split);
			const auto value = std::string_view (pair).substr (split + 1);
			std::string lower;
			for (unsigned char c : key)
			{
				if (c <= 0x20 || c >= 0x7f || c == '"' || c == '\\')
					throw std::invalid_argument ("Invalid LeaseSet service key");
				lower.push_back (static_cast<char> (c >= 'A' && c <= 'Z' ? c + 32 : c));
			}
			for (unsigned char c : value)
				if (c < 0x20 || c == 0x7f) throw std::invalid_argument ("Invalid LeaseSet service value");
			if (lower.starts_with ("i2cp.") || lower.starts_with ("sam.") || lower.find ("password") != lower.npos
				|| lower.find ("secret") != lower.npos || lower.find ("token") != lower.npos
				|| lower.find ("privatekey") != lower.npos || !records.Insert (key, value))
				throw std::invalid_argument ("Reserved or duplicate LeaseSet service key");
		}
		if (!index) return;
		const auto size = records.EncodedSize ();
		if (!size || *size > 2048) throw std::invalid_argument ("LeaseSet service records exceed budget");
		m_Encoded.resize (*size);
		if (records.ToBufferExact (m_Encoded) != size) throw std::invalid_argument ("Invalid LeaseSet service records");
	}

	LocalLeaseSet2::LocalLeaseSet2 (uint8_t storeType, const i2p::data::PrivateKeys & keys,
		const EncryptionKeys & encryptionKeys, const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels,
		bool isPublic, uint64_t publishedTimestamp, bool isPublishedEncrypted, const LeaseSetServiceRecords & records)
		: LocalLeaseSet (keys.GetPublic (), nullptr, 0)
	{
		auto identity = keys.GetPublic ();
		if (!identity || !identity->IsValid ()) return;
		if (storeType != NETDB_STORE_TYPE_STANDARD_LEASESET2)
		{
			LogPrint (eLogError, "LeaseSet2: Local builder supports only standard LeaseSet2");
			return;
		}
		// assume standard LS2
		int num = static_cast<int> (tunnels.size ());
		if (num > MAX_NUM_LEASES) num = MAX_NUM_LEASES;
		// Build the key section list once. GetLS2PublicKeyLen() is the wire
		// length (EC_P256 is 64 bytes, legacy EC_P256 key files are 256);
		// skipping a key whose stored public material is shorter prevents
		// publishing a section that every peer must reject as malformed.
		struct KeySection
		{
			const i2p::crypto::LocalEncryptionKey * key;
			size_t len;
		};
		std::vector<KeySection> keySections;
		keySections.reserve (std::min<size_t> (encryptionKeys.size (), MAX_NUM_ENCRYPTION_KEYS));
		for (const auto & it : encryptionKeys)
		{
			if (keySections.size () >= MAX_NUM_ENCRYPTION_KEYS)
			{
				LogPrint (eLogWarning, "LeaseSet2: Truncating ", encryptionKeys.size (), " encryption keys to ",
					MAX_NUM_ENCRYPTION_KEYS);
				break;
			}
			auto keyLen = GetLS2PublicKeyLen (it->keyType);
			if (!keyLen || it->pub.size () < keyLen)
			{
				LogPrint (eLogWarning, "LeaseSet2: Skipping unusable local encryption key type ", (int)it->keyType,
					" with ", it->pub.size (), " public bytes, expected ", keyLen);
				continue;
			}
			keySections.push_back ({ it.get (), keyLen });
		}
		if (keySections.empty ())
		{
			// LeaseSet2.java rejects numKeys == 0.
			LogPrint (eLogError, "LeaseSet2: No usable local encryption keys");
			return;
		}
		size_t keySectionsLen = 0;
		for (const auto & section : keySections) keySectionsLen += 2 /*key type*/ + 2 /*key len*/ + section.len /*key*/;
		auto numKeys = keySections.size ();
		m_BufferLen = identity->GetFullLen ()
			+ 4 /*published*/ + 2 /*expires*/ + 2 /*flag*/ + records.Encoded ().size ()
			+ 1 /*num keys*/ + keySectionsLen + 1 /*num leases*/ + num * LEASE2_SIZE + keys.GetSignatureLen ();
		uint16_t flags = 0;
		if (keys.IsOfflineSignature ())
		{
			flags |= LEASESET2_FLAG_OFFLINE_KEYS;
			m_BufferLen += keys.GetOfflineSignature ().size ();
		}
		if (isPublishedEncrypted)
		{
			// The inner LeaseSet of an encrypted publication is never served
			// directly. Java writes UNPUBLISHED | PUBLISHED_ENCRYPTED (0x06),
			// which keeps a floodfill from serving the extracted destination.
			flags |= LEASESET2_FLAG_PUBLISHED_ENCRYPTED | LEASESET2_FLAG_UNPUBLISHED_LEASESET;
		}
		else if (!isPublic)
			flags |= LEASESET2_FLAG_UNPUBLISHED_LEASESET;

		if (m_BufferLen > MAX_LS_BUFFER_SIZE)
		{
			m_BufferLen = 0;
			return;
		}
		m_Buffer = std::make_unique<uint8_t[]> (m_BufferLen + 1);
		m_Buffer[0] = storeType;
		// LS2 header
		auto offset = identity->ToBuffer (m_Buffer.get () + 1, m_BufferLen) + 1;
		htobe32buf (m_Buffer.get () + offset, static_cast<uint32_t> (publishedTimestamp));
		offset += 4; // published timestamp (seconds)
		uint8_t * expiresBuf = m_Buffer.get () + offset;
		offset += 2; // expires, fill later
		htobe16buf (m_Buffer.get () + offset, flags);
		offset += 2; // flags
		if (keys.IsOfflineSignature ())
		{
			// offline signature
			const auto & offlineSignature = keys.GetOfflineSignature ();
			memcpy (m_Buffer.get () + offset, offlineSignature.data (), offlineSignature.size ());
			offset += offlineSignature.size ();
		}
		memcpy (m_Buffer.get () + offset, records.Encoded ().data (), records.Encoded ().size ());
		offset += records.Encoded ().size ();
		// keys
		m_Buffer[offset] = (uint8_t)numKeys;
		offset++; // 1 key
		for (const auto & section : keySections)
		{
			htobe16buf (m_Buffer.get () + offset, section.key->keyType);
			offset += 2; // key type
			htobe16buf (m_Buffer.get () + offset, static_cast<uint16_t> (section.len));
			offset += 2; // key len
			memcpy (m_Buffer.get () + offset, section.key->pub.data (), section.len);
			offset += section.len; // key
		}
		// leases
		uint32_t expirationTime = 0; // in seconds
		int skipped = 0;
		auto numLeasesPos = offset;
		m_Buffer[offset] = static_cast<uint8_t> (num);
		offset++; // num leases
		for (int i = 0; i < num; i++)
		{
			auto ts = tunnels[i]->GetCreationTime () + i2p::tunnel::TUNNEL_EXPIRATION_TIMEOUT
				- i2p::tunnel::TUNNEL_EXPIRATION_THRESHOLD; // in seconds, 1 minute before expiration
			if (ts <= publishedTimestamp)
			{
				// already expired, skip
				skipped++;
				continue;
			}
			if (ts > expirationTime) expirationTime = ts;
			memcpy (m_Buffer.get () + offset, tunnels[i]->GetNextIdentHash (), 32);
			offset += 32; // gateway id
			htobe32buf (m_Buffer.get () + offset, tunnels[i]->GetNextTunnelID ());
			offset += 4; // tunnel id
			htobe32buf (m_Buffer.get () + offset, ts);
			offset += 4; // end date
		}
		if (skipped > 0)
		{
			// adjust num leases
			if (skipped > num) skipped = num;
			num -= skipped;
			m_BufferLen -= skipped * LEASE2_SIZE;
			m_Buffer[numLeasesPos] = static_cast<uint8_t> (num);
		}
		// update expiration
		if (expirationTime)
		{
			SetExpirationTime (expirationTime * 1000LL);
			auto expires = expirationTime > publishedTimestamp ? expirationTime - publishedTimestamp : 0;
			if (expires > 0xFFFF) expires = 0xFFFF; // 16-bit wire field, 18.2 hours
			htobe16buf (expiresBuf, static_cast<uint16_t> (expires));
		}
		else
		{
			// Zero tunnels serialize a signed withdrawal/unpublished record
			// with no leases and immediate expiry. Standard LeaseSet2
			// rejects numLeases == 0, so receivers reject this record; it
			// is not publishable.
			SetExpirationTime (publishedTimestamp * 1000LL);
			memset (expiresBuf, 0, 2); // expires immediately
		}
		// Include the store type. An unsigned candidate must remain
		// unavailable both to publication and to outer encryption.
		if (offset > m_BufferLen + 1
			|| !keys.SignVerified ({ m_Buffer.get (), offset }, { m_Buffer.get () + offset, m_BufferLen + 1 - offset }))
		{
			m_BufferLen = 0;
			m_Buffer.reset ();
		}
	}

	LocalLeaseSet2::LocalLeaseSet2 (
		uint8_t storeType, std::shared_ptr<const IdentityEx> identity, const uint8_t * buf, size_t len)
		: LocalLeaseSet (identity, nullptr, 0)
	{
		if (!buf) len = 0;
		if (len > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Local buffer is too long ", len);
			return;
		}
		m_BufferLen = len;
		m_Buffer = std::make_unique<uint8_t[]> (m_BufferLen + 1);
		if (len) memcpy (m_Buffer.get () + 1, buf, len);
		m_Buffer[0] = storeType;
		// Keep the signed LS2 header expiry for local records built from an
		// I2CP buffer. Encrypted outer records are parsed by the derived
		// class; outer expiry itself has a different header layout.
		if (identity
			&& (storeType == NETDB_STORE_TYPE_STANDARD_LEASESET2 || storeType == NETDB_STORE_TYPE_META_LEASESET2))
		{
			const size_t identityLen = identity->GetFullLen ();
			if (identityLen && m_BufferLen >= identityLen + 8)
			{
				const uint32_t published = bufbe32toh (buf + identityLen);
				const uint16_t expires = bufbe16toh (buf + identityLen + 4);
				SetExpirationTime ((static_cast<uint64_t> (published) + expires) * 1000LL);
			}
		}
	}

	LocalEncryptedLeaseSet2::LocalEncryptedLeaseSet2 (std::shared_ptr<const LocalLeaseSet2> ls,
		const i2p::data::PrivateKeys & keys, int authType, std::shared_ptr<std::vector<AuthPublicKey>> authKeys,
		std::string_view secret)
		: LocalLeaseSet2 (ls ? ls->GetIdentity () : nullptr)
		, m_InnerLeaseSet (ls)
	{
		if (!ls)
		{
			LogPrint (eLogError, "LeaseSet2: Can't encrypt a null inner LeaseSet");
			return;
		}
		if (!ls->GetIdentity () || !keys.GetPublic ()
			|| ls->GetIdentity ()->GetIdentHash () != keys.GetPublic ()->GetIdentHash ())
		{
			LogPrint (eLogError, "LeaseSet2: Wrong signing authority for encrypted LeaseSet");
			return;
		}
		if (!ls->GetBuffer () || !ls->GetBufferLen ())
		{
			LogPrint (eLogError, "LeaseSet2: Can't encrypt an uninitialised inner LeaseSet");
			return;
		}
		const uint8_t innerStoreType = ls->GetStoreType ();
		if (innerStoreType != NETDB_STORE_TYPE_STANDARD_LEASESET2 && innerStoreType != NETDB_STORE_TYPE_META_LEASESET2)
		{
			LogPrint (eLogError, "LeaseSet2: Unsupported inner LeaseSet type ", (int)innerStoreType);
			return;
		}
		// Java rejects per-client auth without client keys. Silently falling
		// back to AUTH_NONE publishes an unauthenticated LeaseSet even though
		// the operator requested restricted access.
		const auto authFlags = ClientAuthFlags (authType);
		if (!authFlags)
		{
			LogPrint (eLogError, "LeaseSet2: Unknown client auth type ", authType);
			return;
		}
		const uint8_t layer1Flags = *authFlags;
		size_t lenInnerPlaintext = ls->GetBufferLen () + 1, lenOuterPlaintext = lenInnerPlaintext + 32 + 1;
		if (layer1Flags)
		{
			if (!authKeys || authKeys->empty ())
			{
				LogPrint (eLogError, "LeaseSet2: Client auth type ", authType, " requires client keys");
				return;
			}
			if (authKeys->size () > 0xFFFF)
			{
				LogPrint (eLogError, "LeaseSet2: Too many client auth keys ", authKeys->size ());
				return;
			}
			lenOuterPlaintext += 32 + 2 + authKeys->size () * 40;
		}
		size_t lenOuterCiphertext = lenOuterPlaintext + 32;
		// lenOuterCiphertext is a 16-bit wire field and Java caps the
		// encrypted payload at 4096 bytes.
		if (lenOuterCiphertext > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Encrypted LeaseSet is too large ", lenOuterCiphertext);
			return;
		}

		BlindedPublicKey blindedKey (ls->GetIdentity (), false, secret);
		if (!blindedKey.IsValid () || (blindedKey.RequiresSecret () && !blindedKey.HasSecret ()))
		{
			LogPrint (eLogError, "LeaseSet2: Can't blind the LeaseSet destination");
			return;
		}
		auto timestamp = i2p::util::GetSecondsSinceEpoch ();
		char date[9];
		i2p::util::GetDateString (timestamp, date);
		OfflinePrivateKeys offlineKeys (keys, date);
		uint8_t blindedPriv[i2p::crypto::EDDSA25519_PRIVATE_KEY_LENGTH],
			blindedPub[i2p::crypto::EDDSA25519_PUBLIC_KEY_LENGTH]; // 32 and 32 max
		std::unique_ptr<i2p::crypto::Signer> blindedSigner;
		size_t publicKeyLen = 0;
		if (offlineKeys.IsOfflineSignature ())
			publicKeyLen
				= blindedKey.GetBlindedKey (date, blindedPub); // the transient is authorized by it, not blinded from it
		else if (!keys.IsOfflineSignature ())
		{
			auto clearPrivate
				= i2p::modern::ScopeExit ([&blindedPriv] { OPENSSL_cleanse (blindedPriv, sizeof (blindedPriv)); });
			publicKeyLen = blindedKey.BlindPrivateKey (keys.GetSigningPrivateKey (), date, blindedPriv, blindedPub);
			if (!publicKeyLen) return;
			blindedSigner.reset (i2p::data::PrivateKeys::CreateSigner (blindedKey.GetBlindedSigType (), blindedPriv));
		}
		if (!publicKeyLen || (!blindedSigner && !offlineKeys.IsOfflineSignature ()))
		{
			LogPrint (eLogError, "LeaseSet2: Can't sign an encrypted LeaseSet for ", date);
			return;
		}
		const auto & offlineSignature = offlineKeys.GetOfflineSignature ();
		m_BufferLen = 2 /*blinded sig type*/ + publicKeyLen
			+ 4 /*published*/ + 2 /*expires*/ + 2 /*flags*/ + offlineSignature.size ()
			+ 2 /*lenOuterCiphertext*/ + lenOuterCiphertext
			+ (blindedSigner ? 64 /*signature*/ : offlineKeys.GetSignatureLen ());
		if (m_BufferLen + 1 > MAX_LS_BUFFER_SIZE)
		{
			LogPrint (eLogError, "LeaseSet2: Encrypted LeaseSet buffer is too large ", m_BufferLen + 1);
			m_BufferLen = 0;
			return;
		}
		m_Buffer = std::make_unique<uint8_t[]> (m_BufferLen + 1);
		m_Buffer[0] = NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
		auto offset = 1;
		htobe16buf (m_Buffer.get () + offset, blindedKey.GetBlindedSigType ());
		offset += 2; // Blinded Public Key Sig Type
		memcpy (m_Buffer.get () + offset, blindedPub, publicKeyLen);
		offset += static_cast<int> (publicKeyLen); // Blinded Public Key
		htobe32buf (m_Buffer.get () + offset, static_cast<uint32_t> (timestamp));
		offset += 4; // published timestamp (seconds)
		// Java EncryptedLeaseSet.writeHeader() writes (_expires - _published)
		// / 1000 without capping the signed outer lifetime at the next UTC
		// midnight; the daily date only selects the blinding key. Preserve
		// the inner expiration and cap only at the representable 16-bit
		// wire maximum so a long lifetime cannot wrap to a tiny/zero expiry.
		const uint64_t expirationTime = ls->GetExpirationTime () / 1000LL;
		const uint64_t expires
			= expirationTime > timestamp ? std::min<uint64_t> (expirationTime - timestamp, 0xFFFF) : 0;
		// Keep the local deadline identical to the signed wire value.
		SetExpirationTime ((static_cast<uint64_t> (timestamp) + expires) * 1000LL);
		htobe16buf (m_Buffer.get () + offset, static_cast<uint16_t> (expires));
		offset += 2; // expires
		uint16_t flags = offlineKeys.IsOfflineSignature () ? LEASESET2_FLAG_OFFLINE_KEYS : 0;
		htobe16buf (m_Buffer.get () + offset, flags);
		offset += 2; // flags
		if (flags)
		{
			memcpy (m_Buffer.get () + offset, offlineSignature.data (), offlineSignature.size ());
			offset += static_cast<int> (offlineSignature.size ());
		}
		htobe16buf (m_Buffer.get () + offset, static_cast<uint16_t> (lenOuterCiphertext));
		offset += 2; // lenOuterCiphertext
		// outerChipherText
		// Layer 1
		uint8_t subcredential[36] { };
		auto clearSubcredential = i2p::modern::ScopeExit (
			[&subcredential] () noexcept { OPENSSL_cleanse (subcredential, sizeof (subcredential)); });
		blindedKey.GetSubcredential (blindedPub, 32, subcredential);
		// outerInput = subcredential || publishedTimestamp
		htobe32buf (subcredential + 32, static_cast<uint32_t> (timestamp));
		// keys = HKDF(outerSalt, outerInput, "ELS2_L1K", 44)
		uint8_t keys1[64] { }; // 44 bytes actual data
		auto cleanseKeys1 = i2p::modern::ScopeExit ([&keys1] () { OPENSSL_cleanse (keys1, sizeof (keys1)); });
		auto discardIncomplete = i2p::modern::ScopeExit (
			[this] () noexcept
			{
				// A partial record can contain unencrypted layer data.
				OPENSSL_cleanse (m_Buffer.get (), m_BufferLen + 1);
				m_BufferLen = 0;
				m_Buffer.reset ();
			});
		if (RAND_bytes (m_Buffer.get () + offset, 32) != 1) // outerSalt = CSRNG(32)
		{
			LogPrint (eLogError, "LeaseSet2: Can't generate the outer salt");
			return;
		}
		if (!i2p::crypto::HKDF (m_Buffer.get () + offset, subcredential, 36, "ELS2_L1K", keys1)) return;
		offset += 32; // outerSalt
		uint8_t * outerPlainText = m_Buffer.get () + offset;
		m_Buffer[offset] = layer1Flags;
		offset++; // layer 1 flags
		// auth data
		uint8_t innerInput[68] { }; // authCookie || subcredential || publishedTimestamp
		auto cleanseInnerInput
			= i2p::modern::ScopeExit ([&innerInput] () { OPENSSL_cleanse (innerInput, sizeof (innerInput)); });
		if (layer1Flags)
		{
			if (RAND_bytes (innerInput, 32) != 1) // authCookie
			{
				LogPrint (eLogError, "LeaseSet2: Can't generate the auth cookie");
				return;
			}
			if (!CreateClientAuthData (subcredential, authType, authKeys, innerInput, m_Buffer.get () + offset))
			{
				LogPrint (eLogError, "LeaseSet2: Can't create the client auth data");
				return;
			}
			offset += static_cast<int> (32 + 2 + authKeys->size () * 40); // auth clients
		}
		// Layer 2
		// keys = HKDF(outerSalt, outerInput, "ELS2_L2K", 44)
		uint8_t keys2[64] { }; // 44 bytes actual data
		auto cleanseKeys2 = i2p::modern::ScopeExit ([&keys2] () { OPENSSL_cleanse (keys2, sizeof (keys2)); });
		if (RAND_bytes (m_Buffer.get () + offset, 32) != 1) // innerSalt = CSRNG(32)
		{
			LogPrint (eLogError, "LeaseSet2: Can't generate the inner salt");
			return;
		}
		if (layer1Flags)
		{
			memcpy (innerInput + 32, subcredential, 36); // + subcredential || publishedTimestamp
			if (!i2p::crypto::HKDF (m_Buffer.get () + offset, innerInput, 68, "ELS2_L2K", keys2)) return;
		}
		else
		{
			if (!i2p::crypto::HKDF (m_Buffer.get () + offset, subcredential, 36, "ELS2_L2K", keys2)) return;
		}
		offset += 32; // innerSalt
		m_Buffer[offset] = ls->GetStoreType ();
		memcpy (m_Buffer.get () + offset + 1, ls->GetBuffer (), ls->GetBufferLen ());
		i2p::crypto::ChaCha20 (m_Buffer.get () + offset, lenInnerPlaintext, keys2, keys2 + 32,
			m_Buffer.get () + offset); // encrypt Layer 2
		offset += static_cast<int> (lenInnerPlaintext);
		i2p::crypto::ChaCha20 (outerPlainText, lenOuterPlaintext, keys1, keys1 + 32, outerPlainText); // encrypt Layer 1
		// The outer record uses the daily blinded authority or its
		// authorized transient, independently of the inner signature.
		if (offset < 0 || static_cast<size_t> (offset) > m_BufferLen + 1) return;
		auto record = std::span (m_Buffer.get (), m_BufferLen + 1);
		auto body = record.first (static_cast<size_t> (offset));
		auto signature = record.subspan (body.size ());
		if (blindedSigner)
		{
			std::unique_ptr<i2p::crypto::Verifier> verifier (
				IdentityEx::CreateVerifier (blindedKey.GetBlindedSigType ()));
			if (!verifier || verifier->GetPublicKeyLen () != publicKeyLen) return;
			verifier->SetPublicKey (blindedPub);
			if (!blindedSigner->SignVerified (body, signature, *verifier)) return;
		}
		else if (!offlineKeys.SignVerified (body, signature))
			return;
		// store hash
		m_StoreHash = blindedKey.GetStoreHash (date);
		discardIncomplete.dismiss ();
	}

	LocalEncryptedLeaseSet2::LocalEncryptedLeaseSet2 (std::shared_ptr<const IdentityEx> identity,
		const uint8_t * buf, size_t len, std::string_view secret, const Tag<32> * clientKey, int authType)
		: LocalLeaseSet2 (NETDB_STORE_TYPE_ENCRYPTED_LEASESET2, identity, buf, len)
	{
		const auto flags = ClientAuthFlags (authType);
		if (!identity || !GetBufferLen () || !flags || (*flags && !clientKey)) return;
		// fill inner LeaseSet2
		auto blindedKey = std::make_shared<BlindedPublicKey> (identity, false, secret);
		if (!blindedKey->IsValid () || (blindedKey->RequiresSecret () && !blindedKey->HasSecret ()))
		{
			LogPrint (
				eLogError, "LeaseSet2: Encrypted LeaseSet destination cannot be blinded with the configured secret");
			return;
		}
		i2p::data::LeaseSet2 ls (buf, len, blindedKey, nullptr, clientKey ? clientKey->data () : nullptr,
			CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, *flags);
		if (ls.IsValid () && ls.GetIdentity () && ls.GetIdentHash () == identity->GetIdentHash ())
		{
			auto inner = std::make_shared<LocalLeaseSet2> (
				ls.GetStoreType (), identity, ls.GetBuffer (), ls.GetBufferLen ());
			// A matching signing key alone does not establish the I2CP
			// session identity. Keep both views within both signed lifetimes.
			inner->SetExpirationTime (ls.GetExpirationTime ());
			SetExpirationTime (ls.GetExpirationTime ());
			m_InnerLeaseSet = std::move (inner);
			char date[9];
			i2p::util::GetDateString (ls.GetPublishedTimestamp (), date);
			m_StoreHash = blindedKey->GetStoreHash (date);
		}
		else
			LogPrint (eLogError, "LeaseSet2: Couldn't extract inner layer");
	}

	bool LocalEncryptedLeaseSet2::CreateClientAuthData (const uint8_t * subcredential, int authType,
		std::shared_ptr<std::vector<AuthPublicKey>> authKeys, const uint8_t * authCookie, uint8_t * authData) const
	{
		if (!subcredential || !authCookie || !authData || !authKeys || authKeys->empty ()) return false;
		if (authType == ENCRYPTED_LEASESET_AUTH_TYPE_DH)
		{
			i2p::crypto::X25519Keys ek;
			// A failed generation leaves a zeroed public key; the existing
			// zero check below then reports the failure to the caller.
			if (!ek.GenerateKeys ()) return false; // esk and epk
			if (i2p::data::Tag<32> (ek.GetPublicKey ()).IsZero ()) return false;
			memcpy (authData, ek.GetPublicKey (), 32);
			authData += 32; // epk
			htobe16buf (authData, static_cast<uint16_t> (authKeys->size ()));
			authData += 2; // num clients
			uint8_t authInput[100]; // sharedSecret || cpk_i || subcredential || publishedTimestamp
			auto cleanseAuthInput
				= i2p::modern::ScopeExit ([&authInput] () { OPENSSL_cleanse (authInput, sizeof (authInput)); });
			memcpy (authInput + 64, subcredential, 36);
			for (auto & it : *authKeys)
			{
				if (!ek.Agree (it, authInput)) return false; // sharedSecret = DH(esk, cpk_i)
				memcpy (authInput + 32, it, 32);
				uint8_t okm[64]; // 52 actual data
				auto cleanseOKM = i2p::modern::ScopeExit ([&okm] () { OPENSSL_cleanse (okm, sizeof (okm)); });
				if (!i2p::crypto::HKDF (ek.GetPublicKey (), authInput, 100, "ELS2_XCA", okm)) return false;
				memcpy (authData, okm + 44, 8);
				authData += 8; // clientID_i
				i2p::crypto::ChaCha20 (authCookie, 32, okm, okm + 32, authData);
				authData += 32; // clientCookie_i
			}
		}
		else // assume PSK
		{
			uint8_t authSalt[32];
			auto cleanseAuthSalt
				= i2p::modern::ScopeExit ([&authSalt] () { OPENSSL_cleanse (authSalt, sizeof (authSalt)); });
			if (RAND_bytes (authSalt, sizeof (authSalt)) != 1) return false;
			memcpy (authData, authSalt, 32);
			authData += 32; // authSalt
			htobe16buf (authData, static_cast<uint16_t> (authKeys->size ()));
			authData += 2; // num clients
			uint8_t authInput[68]; // authInput = psk_i || subcredential || publishedTimestamp
			auto cleanseAuthInput
				= i2p::modern::ScopeExit ([&authInput] () { OPENSSL_cleanse (authInput, sizeof (authInput)); });
			memcpy (authInput + 32, subcredential, 36);
			for (auto & it : *authKeys)
			{
				memcpy (authInput, it, 32);
				uint8_t okm[64]; // 52 actual data
				auto cleanseOKM = i2p::modern::ScopeExit ([&okm] () { OPENSSL_cleanse (okm, sizeof (okm)); });
				if (!i2p::crypto::HKDF (authSalt, authInput, 68, "ELS2PSKA", okm)) return false;
				memcpy (authData, okm + 44, 8);
				authData += 8; // clientID_i
				i2p::crypto::ChaCha20 (authCookie, 32, okm, okm + 32, authData);
				authData += 32; // clientCookie_i
			}
		}
		return true;
	}
}
}

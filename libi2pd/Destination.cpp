/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Destination.
 *
 * Implements the client-destination lifecycle: tunnel-pool
 * construction, LeaseSet generation and re-signing, floodfill
 * publication with retry and delivery verification, and remote LeaseSet
 * resolution. Garlic and delivery status messages are posted to the
 * destination's own asio service, while cached LeaseSets, publication
 * intervals and pending lookups are expired on the destination's
 * cleanup timer.
 *
 */

#include <algorithm>
#include <array>
#include <cassert>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <set>
#include <span>
#include <vector>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <future>
#include <limits>
#include <mutex>
#include <system_error>
#include <type_traits>
#include <utility>
#include <cstring>
#include <openssl/crypto.h>
#include "Base.h"
#include "Crypto.h"
#include "Modern.h"
#include "PostQuantum.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Log.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "PrivateInput.h"
#include "Timestamp.h"
#include "NetDb.hpp"
#include "I2NPProtocol.h"
#include "Destination.h"
#include "LeaseAccess.h"
#include "LeaseSetRefresh.h"

i2p::data::LeaseAccess & i2p::data::GetLeaseAccess ()
{
	static LeaseAccess access;
	return access;
}

namespace i2p
{
namespace client
{
	namespace
	{
		// Throttled diagnostics for the clove/data parse paths. A remote peer
		// controls the payloads, so a malformed message must not flood the
		// log.
		I2NPDropCounter g_CloveParseDrops;

		// Strict decimal CryptoKeyType token. std::stoi() ignores leading
		// whitespace and accepts a leading '+' plus trailing garbage, so
		// " 6", "+6" and "6x" all used to select type 6. Java's
		// ClientConnectionRunner rejects all three.
		bool ParseLeaseSetEncTypeToken (std::string_view token, uint16_t & value)
		{
			if (token.empty () || token.size () > 5) return false;
			uint32_t result = 0;
			for (char ch : token)
			{
				if (ch < '0' || ch > '9') return false;
				result = result * 10 + static_cast<uint32_t> (ch - '0');
				if (result > 0xFFFF) return false;
			}
			value = static_cast<uint16_t> (result);
			return true;
		}

		// Read privacy-sensitive options before allocating tunnels. Omitted
		// fields inherit the caller's policy. Invalid fields never narrow a
		// numeric prefix into a different, apparently valid policy.
		bool ReadPublicationOptions (const i2p::util::Mapping & params, int & type, int & auth, bool & hidden)
		{
			if ((params.Contains (I2CP_PARAM_DONT_PUBLISH_LEASESET)
					&& !params.Get (I2CP_PARAM_DONT_PUBLISH_LEASESET, hidden))
				|| (params.Contains (I2CP_PARAM_LEASESET_TYPE) && !params.Get (I2CP_PARAM_LEASESET_TYPE, type))
				|| (params.Contains (I2CP_PARAM_LEASESET_AUTH_TYPE)
					&& !params.Get (I2CP_PARAM_LEASESET_AUTH_TYPE, auth)))
				return false;
			if (type != i2p::data::NETDB_STORE_TYPE_LEASESET && type != i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2
				&& type != i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2
				&& type != i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
				return false;
			return auth == i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_NONE
				|| (type == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2
					&& (auth == i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_DH
						|| auth == i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_PSK));
		}

		bool ValidAccessOptions (const i2p::util::Mapping & params)
		{
			bool enabled = false;
			for (const auto * key : { I2CP_PARAM_ENABLE_ACCESS_LIST, I2CP_PARAM_ENABLE_BLACKLIST })
				if (params.Contains (key) && (params[key].size () > 10 || !params.Get (key, enabled))) return false;
			return true;
		}

		bool IsHybridCryptoKeyType (i2p::data::CryptoKeyType type)
		{
			switch (type)
			{
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM512_X25519_AEAD:
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD:
			case i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM1024_X25519_AEAD: return true;
			default: return false;
			}
		}

		// Strict UTF-8 and printable-text check for i2cp.leaseSetSecret.
		// Java decodes the base64 option as UTF-8 and treats the result as
		// a string; C0/DEL/C1 controls are refused before the value enters
		// publication state so a malformed option cannot be embedded in
		// logs or protocol text.
		bool IsValidLeaseSetSecretText (std::string_view value) noexcept
		{
			size_t i = 0;
			while (i < value.size ())
			{
				const uint8_t first = static_cast<uint8_t> (value[i]);
				uint32_t codePoint = 0;
				size_t length = 0;
				if (first < 0x80)
				{
					codePoint = first;
					length = 1;
				}
				else if (first >= 0xC2 && first <= 0xDF)
				{
					codePoint = first & 0x1F;
					length = 2;
				}
				else if (first >= 0xE0 && first <= 0xEF)
				{
					codePoint = first & 0x0F;
					length = 3;
				}
				else if (first >= 0xF0 && first <= 0xF4)
				{
					codePoint = first & 0x07;
					length = 4;
				}
				else
					return false;
				if (value.size () - i < length) return false;
				for (size_t j = 1; j < length; ++j)
				{
					const uint8_t next = static_cast<uint8_t> (value[i + j]);
					if ((next & 0xC0) != 0x80) return false;
					codePoint = (codePoint << 6) | (next & 0x3F);
				}
				// Reject overlong encodings, surrogates and out-of-range
				// scalar values that a strict UTF-8 decoder must refuse.
				if ((length == 3 && codePoint < 0x800) || (length == 4 && codePoint < 0x10000)
					|| (codePoint >= 0xD800 && codePoint <= 0xDFFF) || codePoint > 0x10FFFF)
					return false;
				if (codePoint < 0x20 || codePoint == 0x7F || (codePoint >= 0x80 && codePoint <= 0x9F)) return false;
				i += length;
			}
			return true;
		}
	} // namespace

	LeaseSetEncryptionTypes ParseLeaseSetEncryptionTypes (std::string_view value)
	{
		LeaseSetEncryptionTypes result;
		// Absent and empty are the same: the destination uses its provider
		// defaults, so there is nothing to validate.
		if (value.empty ()) return result;
		result.specified = true;
		result.valid = true;

		size_t numHybrid = 0;
		bool hasElGamal = false;
		size_t begin = 0;
		while (begin <= value.size () && result.valid)
		{
			const size_t end = value.find (',', begin);
			const auto token
				= value.substr (begin, end == std::string_view::npos ? std::string_view::npos : end - begin);
			uint16_t parsed = 0;
			if (!ParseLeaseSetEncTypeToken (token, parsed))
			{
				// SAM and I2CP supply this value. A malformed field may
				// contain credentials or control characters.
				LogPrint (eLogError, "Destination: Malformed i2cp.leaseSetEncType entry");
				result.valid = false;
				break;
			}
			const auto cryptoType = static_cast<i2p::data::CryptoKeyType> (parsed);
			if (cryptoType == i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)
				hasElGamal = true;
			else if (IsHybridCryptoKeyType (cryptoType))
				numHybrid++;
			if (i2p::data::IsSelectableLS2EncryptionKeyType (cryptoType))
			{
				if (!result.preferred) result.preferred = cryptoType;
				result.types.insert (cryptoType);
			}
			else
				LogPrint (eLogInfo, "Destination: LeaseSet2 encryption type ", parsed, " is not available");
			if (end == std::string_view::npos) break;
			begin = end + 1;
		}
		if (result.valid && numHybrid > 1)
		{
			LogPrint (eLogError, "Destination: i2cp.leaseSetEncType names more than one hybrid type");
			result.valid = false;
		}
		if (result.valid && numHybrid && hasElGamal)
		{
			LogPrint (eLogError, "Destination: i2cp.leaseSetEncType cannot combine ElGamal with a hybrid type");
			result.valid = false;
		}
		if (!result.valid)
		{
			// Fail closed: an operator-configured list that this build cannot
			// honour must not silently become a different, weaker set.
			result.types.clear ();
			result.preferred = 0;
		}
		return result;
	}

	bool ParseLeaseSetSecretOption (std::string_view encoded, SecureBytes & secret)
	{
		secret.clear ();
		if (encoded.empty ()) return true;
		constexpr size_t MAX_ENCODED_LENGTH = ((i2p::data::MAX_BLINDING_SECRET_LENGTH + 2) / 3) * 4;
		if (encoded.size () > MAX_ENCODED_LENGTH)
		{
			LogPrint (eLogWarning, "Destination: i2cp.leaseSetSecret is too long; parameter rejected");
			return false;
		}
		std::array<uint8_t, i2p::data::MAX_BLINDING_SECRET_LENGTH> decoded { };
		auto cleanseDecoded
			= i2p::modern::ScopeExit ([&decoded] () { OPENSSL_cleanse (decoded.data (), decoded.size ()); });
		const size_t len = i2p::data::Base64ToByteStream (encoded, decoded.data (), decoded.size ());
		if (!len || len > i2p::data::MAX_BLINDING_SECRET_LENGTH)
		{
			LogPrint (eLogWarning, "Destination: i2cp.leaseSetSecret is not valid base64 of at most ",
				i2p::data::MAX_BLINDING_SECRET_LENGTH, " bytes; parameter rejected");
			return false;
		}
		const std::string_view text (reinterpret_cast<const char *> (decoded.data ()), len);
		if (!IsValidLeaseSetSecretText (text))
		{
			LogPrint (eLogWarning, "Destination: i2cp.leaseSetSecret is not printable UTF-8 text; parameter rejected");
			return false;
		}
		secret.assign (text);
		return true;
	}

	bool ParseLeaseSetSecretOption (std::string_view encoded, std::string & secret)
	{
		if (!secret.empty ())
		{
			OPENSSL_cleanse (secret.data (), secret.size ());
			secret.clear ();
		}
		SecureBytes parsed;
		if (!ParseLeaseSetSecretOption (encoded, parsed)) return false;
		if (!parsed.empty ()) secret.assign (reinterpret_cast<const char *> (parsed.data ()), parsed.size ());
		return true;
	}

	LeaseSetDestination::LeaseSetDestination (
		boost::asio::io_context & service, bool isPublic, const i2p::util::Mapping * params)
		: m_Service (service)
		, m_IsPublic (isPublic)
		, m_LastSubmissionTime (0)
		, m_PublishTimer (m_Service)
		, m_CleanupTimer (m_Service)
		, m_LeaseSetType (DEFAULT_LEASESET_TYPE)
		, m_AuthType (i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_NONE)
	{
		int inLen = DEFAULT_INBOUND_TUNNEL_LENGTH;
		int inQty = DEFAULT_INBOUND_TUNNELS_QUANTITY;
		int outLen = DEFAULT_OUTBOUND_TUNNEL_LENGTH;
		int outQty = DEFAULT_OUTBOUND_TUNNELS_QUANTITY;
		int inVar = DEFAULT_INBOUND_TUNNELS_LENGTH_VARIANCE;
		int outVar = DEFAULT_OUTBOUND_TUNNELS_LENGTH_VARIANCE;
		int numTags = DEFAULT_TAGS_TO_SEND;
		bool isHighBandwidth = true;
		// Read both restrictions independently of optional numeric conversions.
		// A conversion error must never make a supplied list look absent.
		const auto explicitPeers = params ? (*params)[I2CP_PARAM_EXPLICIT_PEERS] : std::string_view { };
		const auto trustedRouters = params ? (*params)[I2CP_PARAM_TRUSTED_ROUTERS] : std::string_view { };
		if (params)
		{
			bool hidden = !isPublic;
			if (!ReadPublicationOptions (*params, m_RequestedLeaseSetType, m_AuthType, hidden))
				throw std::invalid_argument ("Invalid LeaseSet publication settings");
			m_PublicationDisabled = hidden && params->Contains (I2CP_PARAM_DONT_PUBLISH_LEASESET);
			m_IsPublic = !hidden;
			m_LeaseSetType = m_RequestedLeaseSetType;
			if (!ValidAccessOptions (*params)) throw std::invalid_argument ("Invalid Streaming access control");
			m_AuthKeys = ReadAuthKeys (m_AuthType, *params);
			const auto privateKey = (*params)[I2CP_PARAM_LEASESET_PRIV_KEY];
			if (!privateKey.empty ())
			{
				m_LeaseSetPrivKey.reset (new i2p::data::Tag<32> ());
				if (m_LeaseSetPrivKey->FromBase64 (privateKey) != i2p::data::Tag<32>::len)
					throw std::invalid_argument ("Invalid LeaseSet client key");
			}
			if (!ParseLeaseSetSecretOption ((*params)[I2CP_PARAM_LEASESET_SECRET], m_LeaseSetSecret))
				throw std::invalid_argument ("Invalid LeaseSet secret");
		}
		std::string_view inboundRandomKeyStr, outboundRandomKeyStr;
		try
		{
			if (params)
			{
				params->Get (I2CP_PARAM_INBOUND_TUNNEL_LENGTH, inLen);
				params->Get (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, outLen);
				params->Get (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, inQty);
				params->Get (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, outQty);
				params->Get (I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE, inVar);
				params->Get (I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE, outVar);
				params->Get (I2CP_PARAM_TAGS_TO_SEND, numTags);
				LogPrint (eLogInfo, "Destination: Parameters for tunnel set to: ", inQty, " inbound (", inLen,
					" hops), ", outQty, " outbound (", outLen, " hops), ", numTags, " tags");
				int ratchetsInboundTags = 0;
				if (params->Get (I2CP_PARAM_RATCHET_INBOUND_TAGS, ratchetsInboundTags))
				{
					if (ratchetsInboundTags && ratchetsInboundTags < i2p::garlic::ECIESX25519_MIN_NUM_GENERATED_TAGS)
						ratchetsInboundTags = i2p::garlic::ECIESX25519_MIN_NUM_GENERATED_TAGS;
					SetNumRatchetInboundTags (ratchetsInboundTags);
				}
				inboundRandomKeyStr = (*params)[I2CP_PARAM_INBOUND_RANDOM_KEY];
				outboundRandomKeyStr = (*params)[I2CP_PARAM_OUTBOUND_RANDOM_KEY];
				m_Nickname = (*params)[I2CP_PARAM_INBOUND_NICKNAME];
				if (m_Nickname.empty ()) // try outbound
					m_Nickname = (*params)[I2CP_PARAM_OUTBOUND_NICKNAME];
				// Start derives a missing nickname from the local address.
				int streamingProfile = 0;
				if (params->Get (I2CP_PARAM_STREAMING_PROFILE, streamingProfile))
					isHighBandwidth = streamingProfile != STREAMING_PROFILE_INTERACTIVE;
			}
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Destination: Unable to parse tunnel parameters");
		}
		SetNumTags (numTags);
		m_Pool = i2p::tunnel::tunnels.CreateTunnelPool (
			inLen, outLen, inQty, outQty, inVar, outVar, isHighBandwidth, explicitPeers, trustedRouters);
		if (!inboundRandomKeyStr.empty ())
		{
			std::array<uint8_t, 32> key { };
			auto wipe = i2p::modern::ScopeExit ([&key] { OPENSSL_cleanse (key.data (), key.size ()); });
			if (i2p::data::Base64ToByteStream (inboundRandomKeyStr, key) >= 16)
				m_Pool->SetInboundPeerOrderingKey (key.data ());
		}
		if (!outboundRandomKeyStr.empty ())
		{
			std::array<uint8_t, 32> key { };
			auto wipe = i2p::modern::ScopeExit ([&key] { OPENSSL_cleanse (key.data (), key.size ()); });
			if (i2p::data::Base64ToByteStream (outboundRandomKeyStr, key) >= 16)
				m_Pool->SetOutboundPeerOrderingKey (key.data ());
		}
		if (params)
		{
			int maxLatency = 0;
			if (params->Get (I2CP_PARAM_MAX_TUNNEL_LATENCY, maxLatency))
			{
				int minLatency = 0;
				if (params->Get (I2CP_PARAM_MIN_TUNNEL_LATENCY, minLatency))
				{
					if (minLatency > 0 && maxLatency > 0)
					{
						// set tunnel pool latency
						LogPrint (
							eLogInfo, "Destination: Requiring tunnel latency [", minLatency, "ms, ", maxLatency, "ms]");
						m_Pool->RequireLatency (minLatency, maxLatency);
					}
				}
			}
		}
	}

	LeaseSetDestination::~LeaseSetDestination ()
	{
		m_IsStopped.store (true, std::memory_order_release);
		// m_LeaseSetSecret owns a SecureBytes whose destructor wipes
		// the complete allocated capacity after this body returns.
		// The request map belongs to the service executor. Stop() may be
		// called off-thread, so final completion stays here after weak-owner
		// callbacks can no longer access the object.
		for (auto & it : m_LeaseSetRequests)
		{
			it.second->requestTimeoutTimer.cancel ();
			it.second->Complete (nullptr);
		}
		m_LeaseSetRequests.clear ();
		if (m_Pool) i2p::tunnel::tunnels.DeleteTunnelPool (m_Pool);
	}

	void LeaseSetDestination::Start ()
	{
		m_IsStopped.store (false, std::memory_order_release);
		m_NegativeCache.Clear ();
		if (m_Nickname.empty ())
			m_Nickname = i2p::data::GetIdentHashAbbreviation (GetIdentHash ()); // set default nickname
		LoadTags ();
		StartPublishing ();
		m_IncomingMsgsQueue.Start ();
		m_Pool->SetLocalDestination (shared_from_this ());
		m_Pool->SetActive (true);
		m_CleanupTimer.expires_after (std::chrono::seconds (DESTINATION_CLEANUP_TIMEOUT));
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		m_CleanupTimer.async_wait (
			[weak] (const boost::system::error_code & ecode)
			{
				if (auto self = weak.lock ()) self->HandleCleanupTimer (ecode);
			});
	}

	void LeaseSetDestination::Stop ()
	{
		m_IsStopped.store (true, std::memory_order_release);
		m_NegativeCache.Clear ();
		m_IncomingMsgsQueue.Stop ();
		// Pending lookups are retired below, but the remote LeaseSet cache
		// is retained across Stop/Start as before; cleanup owns expiry and
		// capacity trimming.
		m_CleanupTimer.cancel ();
		// Complete every pending lookup on its owner thread (or inline when
		// the service is already stopped). Retire the map first so a
		// reentrant RequestDestination cannot see or resurrect an old entry.
		std::vector<std::shared_ptr<LeaseSetRequest>> pending;
		pending.reserve (m_LeaseSetRequests.size ());
		for (auto & it : m_LeaseSetRequests)
		{
			it.second->requestTimeoutTimer.cancel ();
			pending.push_back (it.second);
		}
		m_LeaseSetRequests.clear ();
		for (auto & request : pending) request->Complete (nullptr);
		StopPublishing ();
		if (m_Pool)
		{
			m_Pool->SetLocalDestination (nullptr);
			i2p::tunnel::tunnels.StopTunnelPool (m_Pool);
		}
		SaveTags ();
		CleanUp (); // GarlicDestination
	}

	bool LeaseSetDestination::MatchesPeerPolicy (const i2p::util::Mapping & params) const
	{
		auto pool = GetTunnelPool ();
		auto supplied = [&params] (std::string_view key) -> std::optional<std::string_view>
		{
			if (!params.Contains (key)) return std::nullopt;
			return params[key];
		};
		return pool && pool->MatchesPeerLists (supplied (I2CP_PARAM_EXPLICIT_PEERS), supplied (I2CP_PARAM_TRUSTED_ROUTERS));
	}

	bool LeaseSetDestination::MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure) const
	{
		int type = m_RequestedLeaseSetType, auth = m_AuthType;
		const bool wasHidden = !IsPublic ();
		bool hidden = wasHidden;
		if (!ReadPublicationOptions (params, type, auth, hidden) || auth != m_AuthType
			|| (type != m_RequestedLeaseSetType && type != m_LeaseSetType) || (!reconfigure && hidden != wasHidden)
			|| !ValidAccessOptions (params) || !MatchesAuthKeys (params))
			return false;
		if (params.Contains (I2CP_PARAM_LEASESET_SECRET))
		{
			SecureBytes secret;
			if (!ParseLeaseSetSecretOption (params[I2CP_PARAM_LEASESET_SECRET], secret)
				|| secret.size () != m_LeaseSetSecret.size ()
				|| (!secret.empty () && CRYPTO_memcmp (secret.data (), m_LeaseSetSecret.data (), secret.size ())))
				return false;
		}
		if (params.Contains (I2CP_PARAM_LEASESET_PRIV_KEY))
		{
			const auto encoded = params[I2CP_PARAM_LEASESET_PRIV_KEY];
			if (encoded.empty ()) return !m_LeaseSetPrivKey;
			i2p::data::Tag<32> key { };
			auto wipe = i2p::modern::ScopeExit ([&key] { key.Wipe (); });
			if (!m_LeaseSetPrivKey || key.FromBase64 (encoded) != key.len
				|| CRYPTO_memcmp (key.data (), m_LeaseSetPrivKey->data (), key.len))
				return false;
		}
		return true;
	}

	bool LeaseSetDestination::Reconfigure (const i2p::util::Mapping & params)
	{
		if (!MatchesPeerPolicy (params) || !MatchesLeaseSetPolicy (params, true)) return false;
		auto pool = GetTunnelPool ();
		bool dontPublishLeaseSet = !m_IsPublic;
		auto numTags = GetNumTags ();
		auto numRatchetInboundTags = GetNumRatchetInboundTags ();
		auto inLen = pool->GetNumInboundHops ();
		auto outLen = pool->GetNumOutboundHops ();
		auto inQuant = pool->GetNumInboundTunnels ();
		auto outQuant = pool->GetNumOutboundTunnels ();
		int minLatency = 0, maxLatency = 0;
		// An invalid field must not commit the rest of a signed update.
		const auto read = [&params] (std::string_view name, auto & target)
		{ return !params.Contains (name) || params.Get (name, target); };
		if (!read (I2CP_PARAM_DONT_PUBLISH_LEASESET, dontPublishLeaseSet)
			|| !read (I2CP_PARAM_TAGS_TO_SEND, numTags) || !read (I2CP_PARAM_RATCHET_INBOUND_TAGS, numRatchetInboundTags)
			|| !read (I2CP_PARAM_INBOUND_TUNNEL_LENGTH, inLen) || !read (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, outLen)
			|| !read (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, inQuant)
			|| !read (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, outQuant)
			|| !read (I2CP_PARAM_MIN_TUNNEL_LATENCY, minLatency) || !read (I2CP_PARAM_MAX_TUNNEL_LATENCY, maxLatency))
			return false;

		if (!pool->Reconfigure (inLen, outLen, inQuant, outQuant)) return false;
		m_IsPublic = !dontPublishLeaseSet;
		SetNumTags (numTags);
		SetNumRatchetInboundTags (numRatchetInboundTags);
		pool->RequireLatency (minLatency, maxLatency);
		return true;
	}

	namespace
	{
		// Java isNewer(): two LS2 entries compare published timestamps;
		// an LS1/LS2 mix compares earliest lease dates.
		bool IsRemoteLeaseSetNewer (const i2p::data::LeaseSet & candidate, const i2p::data::LeaseSet & stored)
		{
			return candidate.IsFresherThan (stored);
		}
	}

	size_t LeaseSetDestination::GetRemoteLeaseSetCapLocked () const
	{
		return m_RemoteLeaseSetCapOverride ? m_RemoteLeaseSetCapOverride : MAX_REMOTE_LEASESETS;
	}

	void LeaseSetDestination::EraseRemoteLeaseSetLocked (const i2p::data::IdentHash & ident)
	{
		auto it = m_RemoteLeaseSets.find (ident);
		if (it == m_RemoteLeaseSets.end ()) return;
		m_RemoteLeaseSetOrder.erase (std::make_pair (it->second.sequence, ident));
		m_RemoteLeaseSets.erase (it);
	}

	void LeaseSetDestination::InstallRemoteLeaseSetLocked (const i2p::data::IdentHash & ident,
		std::shared_ptr<i2p::data::LeaseSet> leaseSet, const i2p::data::LeaseSetReceipt & receipt)
	{
		const uint64_t sequence = ++m_RemoteLeaseSetNextSequence;
		auto it = m_RemoteLeaseSets.find (ident);
		if (it == m_RemoteLeaseSets.end ())
		{
			it = m_RemoteLeaseSets.emplace (ident, RemoteLeaseSetEntry { leaseSet, receipt, sequence }).first;
		}
		else
		{
			m_RemoteLeaseSetOrder.erase (std::make_pair (it->second.sequence, ident));
			it->second.leaseSet = std::move (leaseSet);
			it->second.receipt = receipt;
			it->second.sequence = sequence;
		}
		m_RemoteLeaseSetOrder.emplace (sequence, ident);
	}

	void LeaseSetDestination::MergeRemoteLeaseSetReceiptLocked (const i2p::data::IdentHash & ident,
		const i2p::data::LeaseSetReceipt & incoming, const std::shared_ptr<i2p::data::LeaseSet> & leaseSet)
	{
		auto it = m_RemoteLeaseSets.find (ident);
		if (it != m_RemoteLeaseSets.end () && it->second.leaseSet)
			it->second.receipt = i2p::data::MergeLeaseSetReceipt (it->second.receipt, incoming);
		if (!leaseSet) return;
		// Native encrypted entries share one object under store-key and
		// identity-alias keys, so keep both wrappers' receipts aligned.
		for (auto & entry : m_RemoteLeaseSets)
		{
			if (entry.first == ident) continue;
			if (entry.second.leaseSet == leaseSet)
				entry.second.receipt = i2p::data::MergeLeaseSetReceipt (entry.second.receipt, incoming);
		}
	}

	void LeaseSetDestination::PurgeRemoteLeaseSetsLocked (uint64_t ts)
	{
		for (auto it = m_RemoteLeaseSets.begin (); it != m_RemoteLeaseSets.end ();)
		{
			if (!it->second.leaseSet || it->second.leaseSet->IsEmpty ()
				|| ts >= it->second.leaseSet->GetExpirationTime ())
			{
				LogPrint (eLogDebug, "Destination: Cached remote LeaseSet expired");
				m_RemoteLeaseSetOrder.erase (std::make_pair (it->second.sequence, it->first));
				it = m_RemoteLeaseSets.erase (it);
			}
			else
				++it;
		}
	}

	void LeaseSetDestination::TrimRemoteLeaseSetsLocked ()
	{
		const size_t limit = GetRemoteLeaseSetCapLocked ();
		while (m_RemoteLeaseSets.size () > limit)
		{
			bool removed = false;
			for (auto order = m_RemoteLeaseSetOrder.begin (); order != m_RemoteLeaseSetOrder.end (); ++order)
			{
				const auto & ident = order->second;
				auto it = m_RemoteLeaseSets.find (ident);
				if (it == m_RemoteLeaseSets.end ()) continue;
				if (it->second.receipt.receivedAsReply) continue;
				EraseRemoteLeaseSetLocked (ident);
				removed = true;
				break;
			}
			if (!removed) return;
		}
	}

	bool LeaseSetDestination::FindPeerBlinding (i2p::data::SigningKeyType type, std::span<const uint8_t> key,
		std::optional<i2p::data::BlindCacheEntry> & result) const
	{
		result.reset ();
		if (m_ConnectionBlinding && !m_ConnectionBlinding (type, key, result)) return false;
		auto shared = i2p::data::netdb.FindBlindingInfoBySigningKey (type, key);
		if (!result)
			result = std::move (shared);
		else if (shared)
		{
			// A connection can add a requirement. It cannot override
			// an existing binding to a different identity or credential.
			if (shared->destination)
			{
				if (result->destination && result->destinationHash != shared->destinationHash) return false;
				result->destination = shared->destination;
				result->destinationHash = shared->destinationHash;
			}
			if (shared->authType != i2p::data::BLIND_CACHE_AUTH_NONE
				&& (result->authType != shared->authType || result->authKey.size () != shared->authKey.size ()
					|| shared->authKey.empty ()
					|| CRYPTO_memcmp (result->authKey.data (), shared->authKey.data (), shared->authKey.size ())))
				return false;
			if (shared->secretRequired
				&& (!result->secretRequired || result->secret.size () != shared->secret.size ()
					|| shared->secret.empty ()
					|| CRYPTO_memcmp (result->secret.data (), shared->secret.data (), shared->secret.size ())))
				return false;
		}
		return !result || ((!result->secretRequired || !result->secret.empty ())
			&& (result->authType == i2p::data::BLIND_CACHE_AUTH_NONE || result->authKey.size () == 32));
	}

	bool LeaseSetDestination::MatchesConfiguredPeer (const i2p::data::LeaseSet2 & record) const
	{
		// Recheck the full destination and any stronger requirement
		// installed since decryption. A reverse cache hash rolls at
		// midnight, so compare a secret on the signed publication day.
		const auto identity = record.GetIdentity ();
		if (!identity || !identity->GetSigningPublicKeyBuffer ()) return false;
		std::optional<i2p::data::BlindCacheEntry> entry;
		if (!FindPeerBlinding (identity->GetSigningKeyType (),
				{ identity->GetSigningPublicKeyBuffer (), identity->GetSigningPublicKeyLen () }, entry))
			return false;
		// Expiry, eviction and replacement retire the original grant,
		// even if a successor uses the same authentication scheme.
		if (record.m_BlindingAuthorization && (!entry || entry->authorization != record.m_BlindingAuthorization))
			return false;
		if (record.m_ClientAuthRun)
		{
			const auto run = record.m_ClientAuthRun->lock ();
			if (!run || run != ReplyKeyGeneration ()) return false;
		}
		if (record.m_ClientGrant)
		{
			const i2p::data::BlindedPublicKey key (identity, true,
				entry ? entry->secret.as_string_view () : std::string_view { });
			const auto grant = i2p::data::GetLeaseAccess ().Acquire (GetIdentHash (), key, record.m_StoreHash);
			if (!grant || grant != record.m_ClientGrant->lock () || grant->label.flag != record.m_ClientAuthType)
				return false;
		}
		if (record.RequiresClientAuth () && !record.m_ClientAuthRun && !record.m_ClientGrant
			&& (!entry || entry->authType == i2p::data::BLIND_CACHE_AUTH_NONE)) return false;
		if (!entry) return true;
		if ((entry->destination && entry->destination->GetIdentHash () != identity->GetIdentHash ())
			|| (entry->authType != i2p::data::BLIND_CACHE_AUTH_NONE
				&& (!record.m_BlindingAuthorization || entry->authType != record.m_ClientAuthType))
			|| (m_ConnectionBlinding && entry->authorization != record.m_BlindingAuthorization))
			return false;
		if (!entry->secretRequired) return entry->secret.empty ();
		if (entry->secret.empty () || !record.RequiresBlindingSecret ()) return false;
		char date[9] { };
		i2p::util::GetDateString (record.GetPublishedTimestamp (), date);
		if (!date[0]) return false;
		if (entry->derivationDate == date)
			return !entry->blindedStoreHash.IsZero () && record.IsStoreKey (entry->blindedStoreHash);
		const i2p::data::BlindedPublicKey configured (identity, record.RequiresClientAuth (), entry->secret.as_string_view ());
		if (!configured.IsValid ()) return false;
		const auto store = configured.GetStoreHash (date);
		return !store.IsZero () && record.IsStoreKey (store);
	}

	bool LeaseSetDestination::IsLeaseSetAuthorized (const i2p::data::LeaseSet & record) const
	{
		if (!record.IsValid ()) return false;
		const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (&record);
		return !ls2 || !ls2->HasEncryptedOuter () || MatchesConfiguredPeer (*ls2);
	}

	bool LeaseSetDestination::IsCurrentRemoteLeaseSet (const i2p::data::IdentHash & key,
		const std::shared_ptr<const i2p::data::LeaseSet> & expected) const
	{
		if (!expected || !IsLeaseSetAuthorized (*expected)) return false;
		std::lock_guard lock (m_RemoteLeaseSetsMutex);
		const auto it = m_RemoteLeaseSets.find (key);
		return it != m_RemoteLeaseSets.end () && it->second.leaseSet == expected && !expected->IsExpired ();
	}

	std::shared_ptr<i2p::data::LeaseSet> LeaseSetDestination::FindLeaseSet (const i2p::data::IdentHash & ident)
	{
		return FindLeaseSet (ident, false);
	}

	std::shared_ptr<i2p::data::LeaseSet> LeaseSetDestination::FindLeaseSet (
		const i2p::data::IdentHash & ident, bool requireBlinded)
	{
		return FindLeaseSet (ident, requireBlinded, true);
	}

	std::shared_ptr<i2p::data::LeaseSet> LeaseSetDestination::FindLeaseSet (
		const i2p::data::IdentHash & ident, bool requireBlinded, bool refresh)
	{
		return FindRemoteLeaseSet (ident, requireBlinded, refresh, false);
	}

	bool LeaseSetDestination::HasBlindedAlias (const i2p::data::IdentHash & ident) const
	{
		std::lock_guard lock (m_RemoteLeaseSetsMutex);
		const auto it = m_RemoteLeaseSets.find (ident);
		if (it == m_RemoteLeaseSets.end ()) return false;
		const auto & record = it->second.leaseSet;
		return record && record->GetIdentity () && record->GetIdentHash () == ident
			&& NeedsBlindedRefresh (record.get (), ident);
	}

	std::shared_ptr<i2p::data::LeaseSet> LeaseSetDestination::FindRemoteLeaseSet (
		const i2p::data::IdentHash & ident, bool requireBlinded, bool refresh, bool checkExplicitKey)
	{
		// Select and erase the same expired entry under one lock. Keep its
		// last owner alive until after unlocking. Refresh is posted without
		// holding the cache lock.
		std::shared_ptr<i2p::data::LeaseSet> remoteLS;
		bool expired;
		{
			std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
			auto it = m_RemoteLeaseSets.find (ident);
			if (it == m_RemoteLeaseSets.end ()) return nullptr;
			remoteLS = it->second.leaseSet;
			if (!remoteLS)
			{
				EraseRemoteLeaseSetLocked (ident);
				return nullptr;
			}
			expired = remoteLS->IsExpired ();
			if (expired) EraseRemoteLeaseSetLocked (ident);
		}
		if (expired)
		{
			LogPrint (eLogWarning, "Destination: Remote LeaseSet expired");
			return nullptr;
		}
		const auto * encrypted = dynamic_cast<const i2p::data::LeaseSet2 *> (remoteLS.get ());
		if ((!checkExplicitKey && encrypted && !encrypted->m_ClientAuthEnvelope.empty ())
			|| !IsLeaseSetAuthorized (*remoteLS))
			return nullptr;

		// The alias of a blinded publication can already hold a newer
		// public record. Check the original identity even when a caller
		// selected the daily store hash instead of that alias.
		if (requireBlinded)
		{
			if (!remoteLS->GetIdentity () || !NeedsBlindedRefresh (remoteLS.get (), remoteLS->GetIdentHash ()))
				return nullptr;
			return remoteLS;
		}
		// A decrypted entry needs its original blinding authority.
		// Never refresh it with an unblinded request that could also
		// absorb the next encrypted lookup for the same store hash.
		if (refresh && remoteLS->ExpiresSoon () && !NeedsBlindedRefresh (remoteLS.get (), ident)
			&& remoteLS->GetIdentity () && remoteLS->GetIdentHash () == ident)
		{
			LogPrint (eLogDebug, "Destination: Lease Set expires soon, updating before expire");
			// DatabaseStore processing owns freshness and publication.
			RequestDestination (ident);
		}
		return remoteLS;
	}

	std::shared_ptr<const i2p::data::LocalLeaseSet> LeaseSetDestination::GetLeaseSet ()
	{
		if (!m_Pool) return nullptr;
		if (!GetLeaseSetMt ()) UpdateLeaseSet ();
		auto ls = GetLeaseSetMt ();
		return (ls && ls->GetInnerLeaseSet ()) ? ls->GetInnerLeaseSet () : ls; // always non-encrypted
	}

	std::shared_ptr<const i2p::data::LocalLeaseSet> LeaseSetDestination::GetLeaseSetMt () const
	{
		std::lock_guard<std::mutex> l (m_LeaseSetMutex);
		if (m_SignedUntil && m_SignedUntil <= i2p::util::GetSecondsSinceEpoch ()) return { };
		return m_LeaseSet;
	}

	std::shared_ptr<const i2p::data::LocalLeaseSet> LeaseSetDestination::GetInstalledLeaseSet () const
	{
		return GetLeaseSetMt ();
	}

	bool LeaseSetDestination::IsPublicationTokenReserved (uint32_t token)
	{
		if (!token) return true;
		std::lock_guard lock (m_PublishMutex);
		if (auto publication = m_Publication.Load (); publication && publication->token == token) return true;
		return std::find (m_RecentPublishTokens.begin (), m_RecentPublishTokens.end (), token)
			!= m_RecentPublishTokens.end ();
	}

	void LeaseSetDestination::SetLeaseSet (
		std::shared_ptr<const i2p::data::LocalLeaseSet> newLeaseSet, uint32_t signedUntil)
	{
		{
			std::lock_guard<std::mutex> l (m_LeaseSetMutex);
			m_LeaseSet = newLeaseSet;
			m_SignedUntil = signedUntil;
		}
		NotifyLeaseSetChange (newLeaseSet);
	}

	void LeaseSetDestination::NotifyLeaseSetChange (
		const std::shared_ptr<const i2p::data::LocalLeaseSet> & newLeaseSet)
	{
		i2p::garlic::GarlicDestination::SetLeaseSetUpdated ();
		if (auto run = m_PublicationRun.Load (); run && m_IsPublic)
		{
			std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
			std::weak_ptr<const i2p::data::LocalLeaseSet> submitted = newLeaseSet;
			boost::asio::post (m_Service,
				[weak, run, submitted] ()
				{
					auto s = weak.lock ();
					auto current = submitted.lock ();
					if (!s || !current) return;
					std::lock_guard lock (s->m_PublishMutex);
					if (run != s->m_PublicationRun.Load () || current != s->GetLeaseSetMt ()) return;
					// A receipt for an older version cannot confirm this one.
					s->m_Publication.Store (nullptr);
					s->m_PublishTimer.cancel ();
					s->m_ExcludedFloodfills.clear ();
					s->PublishLocked ();
				});
		}
	}

	void LeaseSetDestination::UpdateLeaseSet ()
	{
		const auto run = m_PublicationRun.Load ();
		if (m_IsStopped.load () || IsIdling ()) return;
		int numTunnels = m_Pool->GetNumInboundTunnels () + 2; // 2 backup tunnels
		if (numTunnels > i2p::data::MAX_NUM_LEASES) numTunnels = i2p::data::MAX_NUM_LEASES; // 16 tunnels maximum
		auto tunnels = m_Pool->GetInboundTunnels (numTunnels);
		if (run != m_PublicationRun.Load ()) return;
		if (!tunnels.empty ())
			CreateNewLeaseSet (tunnels);
		else
			LogPrint (eLogInfo, "Destination: No inbound tunnels for LeaseSet");
	}

	std::shared_ptr<const void> LeaseSetDestination::ReplyKeyGeneration () const
	{
		if (m_IsStopped.load (std::memory_order_acquire) || IsIdling ()) return {};
		return m_PublicationRun.Load (std::memory_order_acquire);
	}

	bool LeaseSetDestination::SubmitSessionKey (const uint8_t * key, const uint8_t * tag)
	{
		// The tag map serializes publication. An executor post could both
		// retain the raw key and report success before a collision or stop.
		auto run = ReplyKeyGeneration ();
		return run && AddSessionKey (key, tag, run);
	}

	bool LeaseSetDestination::SubmitECIESx25519Key (const uint8_t * key, uint64_t tag)
	{
		auto run = ReplyKeyGeneration ();
		return run && AddECIESx25519Key (key, tag, run);
	}

	void LeaseSetDestination::ProcessGarlicMessage (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg) return;
		static I2NPDropCounter queueDropLogs;
		auto weak = weak_from_this ();
		if (weak.expired ()) return;
		const auto dropped = m_IncomingMsgsQueue.Push (std::move (msg),
			[&] (IncomingGarlicQueue::Ticket ticket)
			{
				boost::asio::post (m_Service,
					[weak, ticket]
					{
						if (auto self = weak.lock ())
							self->m_IncomingMsgsQueue.Drain (
								ticket, [&self] (auto message) { self->HandleGarlicMessage (std::move (message)); });
					});
			});
		if (dropped && queueDropLogs.Record ())
			LogPrint (eLogWarning, "Destination: Incoming garlic queue is full, dropped the oldest message (", dropped,
				" dropped)");
	}

	void LeaseSetDestination::ProcessDeliveryStatusMessage (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg || msg->GetLength () < I2NP_HEADER_SIZE || !IsValidDeliveryStatusPayload (msg->GetPayloadLength ()))
		{
			if (g_CloveParseDrops.Record ())
				LogPrint (eLogWarning, "Destination: DeliveryStatus message is not ", DELIVERY_STATUS_SIZE, " bytes");
			return;
		}
		uint32_t msgID = bufbe32toh (msg->GetPayload () + DELIVERY_STATUS_MSGID_OFFSET);
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[weak, msgID, run = m_PublicationRun.Load (), received = m_Publication.Load ()]
			{
				if (auto self = weak.lock (); self && !self->m_IsStopped.load () && run == self->m_PublicationRun.Load ())
					self->HandleDeliveryStatusMessage (msgID, received);
			});
	}

	void LeaseSetDestination::HandleI2NPMessage (const uint8_t * buf, size_t len)
	{
		if (len < I2NP_HEADER_SIZE)
		{
			if (g_CloveParseDrops.Record ()) LogPrint (eLogWarning, "Destination: I2NP message is too short ", len);
			return;
		}
		I2NPMessageType typeID = (I2NPMessageType)(buf[I2NP_HEADER_TYPEID_OFFSET]);
		uint32_t msgID = bufbe32toh (buf + I2NP_HEADER_MSGID_OFFSET);
		const size_t messageLength = GetI2NPMessageLength (buf, len);
		if (messageLength < I2NP_HEADER_SIZE || messageLength > len)
		{
			if (g_CloveParseDrops.Record ())
				LogPrint (eLogError, "Destination: Invalid I2NP clove length ", messageLength);
			return;
		}
		// Preserve the full header expiration for types reconstructed by the
		// clove handler (ShortTunnelBuildReply) instead of assigning now+8s,
		// and retain the ElGamal path's enclosing clove origin.
		I2NPCloveOriginScope cloveOriginScope (IsCurrentI2NPCloveFromTunnel ());
		I2NPCloveExpirationScope cloveExpirationScope (bufbe64toh (buf + I2NP_HEADER_EXPIRATION_OFFSET));
		LeaseSetDestination::HandleCloveI2NPMessage (
			typeID, buf + I2NP_HEADER_SIZE, messageLength - I2NP_HEADER_SIZE, msgID, nullptr);
	}

	bool LeaseSetDestination::HandleCloveI2NPMessage (I2NPMessageType typeID, const uint8_t * payload, size_t len,
		uint32_t msgID, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		if (!payload) return false;
		switch (typeID)
		{
		case eI2NPData: HandleDataMessage (payload, len, from); break;
		case eI2NPDeliveryStatus:
			// Java DeliveryStatusMessage is exactly msgID (4) + timestamp (8).
			if (len == DELIVERY_STATUS_SIZE)
				HandleDeliveryStatusMessage (
					bufbe32toh (payload + DELIVERY_STATUS_MSGID_OFFSET), m_Publication.Load ());
			else if (g_CloveParseDrops.Record ())
				LogPrint (eLogWarning, "Destination: DeliveryStatus clove is ", len, " bytes instead of ",
					DELIVERY_STATUS_SIZE);
			break;
		case eI2NPTunnelTest:
			if (m_Pool && len == TUNNEL_TEST_SIZE)
				m_Pool->ProcessTunnelTest (bufbe32toh (payload + TUNNEL_TEST_MSGID_OFFSET),
					bufbe64toh (payload + TUNNEL_TEST_TIMESTAMP_OFFSET));
			break;
		case eI2NPDatabaseStore: HandleDatabaseStoreMessage (payload, len, from); break;
		case eI2NPDatabaseSearchReply: HandleDatabaseSearchReplyMessage (payload, len); break;
		case eI2NPShortTunnelBuildReply: // might come as garlic encrypted
		{
			auto msg = CreateI2NPMessage (typeID, payload, len, msgID, GetCurrentI2NPCloveExpiration ());
			if (!msg)
			{
				if (g_CloveParseDrops.Record ())
					LogPrint (eLogError, "Destination: Can't allocate clove message of ", len, " bytes");
				return false;
			}
			msg->fromClove = true;
			msg->fromTunnel = IsCurrentI2NPCloveFromTunnel ();
			i2p::HandleI2NPMessage (msg);
			break;
		}
		default:
			if (g_CloveParseDrops.Record ())
				LogPrint (eLogWarning, "Destination: Unexpected I2NP message type ", typeID);
			return false;
		}
		return true;
	}

	void LeaseSetDestination::HandleDatabaseStoreMessage (
		const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		// Reached only from the destination service (garlic/data dispatch),
		// so m_LeaseSetRequests is deliberately unguarded here and in
		// RequestLeaseSet/CancelDestinationRequest/HandleRequestTimeoutTimer:
		// all of them run on that one executor. Only m_RemoteLeaseSets is
		// shared, because FindLeaseSet() is called from streaming, datagram
		// and torrent threads. A candidate that fails validation keeps the
		// previous snapshot installed, so readers are never left without a
		// usable LeaseSet.
		if (len < DATABASE_STORE_HEADER_SIZE)
		{
			LogPrint (eLogError, "Destination: Database store msg is too short ", len);
			return;
		}
		uint32_t replyToken = bufbe32toh (buf + DATABASE_STORE_REPLY_TOKEN_OFFSET);
		size_t offset = DATABASE_STORE_HEADER_SIZE;
		if (replyToken)
		{
			LogPrint (eLogInfo, "Destination: Reply token is ignored for DatabaseStore");
			offset += 36;
		}
		if (offset > len || len > i2p::data::MAX_LS_BUFFER_SIZE + offset)
		{
			LogPrint (eLogError, "Destination: Database store message is too long ", len);
			return;
		}
		i2p::data::IdentHash key (buf + DATABASE_STORE_KEY_OFFSET);
		if (auto pending = m_LeaseSetRequests.find (key); pending != m_LeaseSetRequests.end ())
		{
			if (!pending->second->run || pending->second->run != ReplyKeyGeneration ()) return;
			// A store can arrive before the first retry or timeout. Once
			// the last waiter has left, its key cannot authorize decryption
			// or a received-as-reply receipt.
			if (!pending->second->PruneWaiters ())
			{
				RetireLookup (key, pending->second->run, false);
				return;
			}
			if (pending->second->blinded && !pending->second->blinded->IsCurrent (*this))
			{
				RetireLookup (key, pending->second->run, true);
				return;
			}
		}
		std::shared_ptr<i2p::data::LeaseSet> leaseSet;
		std::shared_ptr<LeaseSetRequest> request;
		// DatabaseStoreMessage masks the upper four type bits. Future option
		// bits must not make an otherwise valid store disappear at the client
		// layer; the router-level handler already masks them.
		const uint8_t storeType = buf[DATABASE_STORE_TYPE_OFFSET] & 0x0f;
		// An authenticated ECIES session must publish a LeaseSet2 whose
		// static encryption key can be bound to that session. LeaseSet1 has
		// no such key; reject it before parsing or replacing cached state.
		if (storeType == i2p::data::NETDB_STORE_TYPE_LEASESET && from)
		{
			LogPrint (eLogWarning, "Destination: LeaseSet1 rejected from ECIES session");
			return;
		}
		switch (storeType)
		{
		case i2p::data::NETDB_STORE_TYPE_LEASESET: // 1
		case i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2: // 3
		{
			auto pending = m_LeaseSetRequests.find (key);
			if (pending != m_LeaseSetRequests.end () && pending->second->blinded) return;
			const bool matchedPending = pending != m_LeaseSetRequests.end ();
			LogPrint (eLogDebug, "Destination: Remote LeaseSet");
			// Build and validate a candidate outside the cache lock instead of
			// mutating a LeaseSet that streaming/datagram readers may hold.
			auto makeLeaseSet = [&] () -> std::shared_ptr<i2p::data::LeaseSet>
			{
				if (storeType == i2p::data::NETDB_STORE_TYPE_LEASESET)
				{
					auto ls = std::make_shared<i2p::data::LeaseSet> (buf + offset, len - offset);
					if (!SupportsEncryptionType (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL))
						ls->SetIsIncompatibleCrypto (true);
					return ls;
				}

				const auto remoteKey = from ? from->GetRemoteStaticKeyIdentity ()
											: i2p::garlic::RatchetSessionKey { GetPreferredCryptoType (), nullptr };
				auto ls = std::make_shared<i2p::data::LeaseSet2> (
					storeType, buf + offset, len - offset, true, shared_from_this (), remoteKey.keyType);
				if (from && !ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
				{
					LogPrint (eLogError, "Destination: Remote LeaseSet static key mismatch");
					return nullptr;
				}
				return ls;
			};

			auto candidate = makeLeaseSet ();
			if (!candidate || !candidate->IsValid () || candidate->GetIdentHash () != key || candidate->IsExpired ())
			{
				// Invalid candidates never merge receipt flags or complete a
				// pending lookup with a null reply; keep the previous snapshot.
				LogPrint (eLogDebug, "Destination: Remote LeaseSet candidate rejected");
				return;
			}
			if (candidate->GetIdentHash () == GetIdentHash ())
			{
				LogPrint (eLogDebug, "Destination: Own remote LeaseSet dropped");
				leaseSet = candidate;
				break;
			}
			// A session with a verified destination cannot introduce a
			// second identity, even if both entries advertise the same key.
			// The ratchet may dispatch under its state lock. Never enter
			// that lock from inside the remote LeaseSet cache.
			if (from)
			{
				const auto bound = from->GetDestinationIdentity ();
				if (bound && *bound != key) return;
			}
			// Java client sub-DB store job never marks entries published.
			// Candidate validation above precedes receipt mutation; receivedBy
			// is unset because the owning destination is implicit.
			const i2p::data::LeaseSetReceipt incomingReceipt
				= i2p::data::MakeLeaseSetDatabaseStoreReceipt (matchedPending, false);
			{
				std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
				auto it = m_RemoteLeaseSets.find (key);
				bool existingUsable = it != m_RemoteLeaseSets.end () && it->second.leaseSet
					&& it->second.leaseSet->IsValid () && !it->second.leaseSet->IsExpired ();
				if (existingUsable && !PreservesBlindedPolicy (it->second.leaseSet.get (), candidate.get ())) return;
				if (existingUsable && !IsRemoteLeaseSetNewer (*candidate, *it->second.leaseSet))
				{
					// Valid duplicate or older store: merge flags and keep the
					// cached object, pointer, order and expiry. Return the
					// cached valid object so a pending lookup completes.
					MergeRemoteLeaseSetReceiptLocked (key, incomingReceipt, it->second.leaseSet);
					leaseSet = it->second.leaseSet;
					LogPrint (eLogDebug, "Destination: Remote LeaseSet is older. Not updated");
				}
				else
				{
					PurgeRemoteLeaseSetsLocked (i2p::util::GetMillisecondsSinceEpoch ());
					InstallRemoteLeaseSetLocked (key, candidate, incomingReceipt);
					TrimRemoteLeaseSetsLocked ();
					leaseSet = candidate;
					LogPrint (eLogDebug, "Destination: Remote LeaseSet added");
				}
			}
			if (from && leaseSet == candidate && !from->MatchOrSetDestination (key)) return;
			break;
		}
		case i2p::data::NETDB_STORE_TYPE_META_LEASESET2:
		{
			// Meta carries no session encryption key. It cannot bind an
			// ECIES peer or answer a request for a blinded store key.
			auto pending = m_LeaseSetRequests.find (key);
			if (from || pending == m_LeaseSetRequests.end () || pending->second->blinded) return;
			auto meta = std::make_shared<i2p::data::LeaseSet2> (storeType, buf + offset, len - offset, false);
			if (!meta->IsValid () || meta->GetBufferLen () != len - offset || meta->GetIdentHash () != key
				|| meta->IsExpired ())
				return;
			// Never publish indirect destinations in the routing cache.
			leaseSet = std::move (meta);
			break;
		}
		case i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2: // 5
		{
			std::shared_ptr<const i2p::data::IdentityEx> attachDestination;
			auto installEncrypted
				= [&] (const std::shared_ptr<i2p::data::LeaseSet2> & ls2, const i2p::data::LeaseSetReceipt & receipt)
			{
				// Validate before merging receipt flags into cache wrappers.
				if (!ls2 || !ls2->HasEncryptedOuter () || !ls2->IsStoreKey (key) || ls2->IsExpired ()
					|| !IsLeaseSetAuthorized (*ls2)) return false;
				const auto * lookup = request && request->blinded ? &*request->blinded : nullptr;
				if (lookup && !lookup->Address ().Covers (ls2->GetPublishedTimestamp ())) return false;
				const bool requireAuth = lookup && (lookup->Key ()->RequiresClientAuth () || !request->authSecret.empty ());
				const bool requireSecret = lookup && lookup->Key ()->RequiresSecret ();
				if ((requireAuth && !ls2->RequiresClientAuth ()) || (requireSecret && !ls2->RequiresBlindingSecret ()))
					return false;
				const bool isMeta = ls2->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2;
				bool notNewer = false;
				bool installed = false;
				{
					// Both outer-only and decrypted parses preserve the signed
					// outer published timestamp, so an authentic older replay
					// must not roll the cache back. Duplicate/older valid
					// stores merge receipt flags and return the cached object.
					std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
					auto cached = m_RemoteLeaseSets.find (key);
					bool cachedUsable = cached != m_RemoteLeaseSets.end () && cached->second.leaseSet
						&& cached->second.leaseSet->IsValid () && !cached->second.leaseSet->IsExpired ();
					if (cachedUsable && !PreservesBlindedPolicy (cached->second.leaseSet.get (), ls2.get ())) return false;
					if (const auto identity = ls2->GetIdentity ())
					{
						// Daily store keys change. Check the identity alias before
						// publishing either cache entry or its receipt.
						auto alias = m_RemoteLeaseSets.find (identity->GetIdentHash ());
						if (alias != m_RemoteLeaseSets.end () && alias->second.leaseSet
							&& !alias->second.leaseSet->IsExpired ()
							&& !PreservesBlindedPolicy (alias->second.leaseSet.get (), ls2.get ()))
							return false;
					}
					if (cachedUsable && !IsRemoteLeaseSetNewer (*ls2, *cached->second.leaseSet))
					{
						const auto * previous = dynamic_cast<const i2p::data::LeaseSet2 *> (cached->second.leaseSet.get ());
						if (!previous || !previous->HasEncryptedOuter () || !previous->IsStoreKey (key)
							|| (lookup && !lookup->Address ().Covers (previous->GetPublishedTimestamp ()))
							|| (requireAuth && !previous->RequiresClientAuth ())
							|| (requireSecret && !previous->RequiresBlindingSecret ()))
							return false;
						// A reply opened with a new credential cannot vouch for
						// a different, newer cached publication. An identical
						// signed inner record can be reattached only through a
						// fresh, verified outer record with the same lifetime.
						const bool sameAuthority = previous->m_BlindingAuthorization == ls2->m_BlindingAuthorization
							&& previous->m_ClientAuthType == ls2->m_ClientAuthType
							&& previous->m_ClientAuthEnvelope == ls2->m_ClientAuthEnvelope
							&& previous->m_ClientAuthRun.has_value () == ls2->m_ClientAuthRun.has_value ()
							&& (!previous->m_ClientAuthRun || previous->m_ClientAuthRun->lock () == ls2->m_ClientAuthRun->lock ())
							&& previous->m_ClientGrant.has_value () == ls2->m_ClientGrant.has_value ()
							&& (!previous->m_ClientGrant || previous->m_ClientGrant->lock () == ls2->m_ClientGrant->lock ());
						if (!sameAuthority)
						{
							if (!SameEncryptedPublication (*previous, *ls2)) return false;
							auto alias = m_RemoteLeaseSets.find (ls2->GetIdentHash ());
							if (alias != m_RemoteLeaseSets.end () && alias->second.leaseSet == cached->second.leaseSet)
							{
								alias->second.leaseSet = ls2;
								alias->second.receipt = receipt;
							}
							cached->second.leaseSet = ls2;
							cached->second.receipt = receipt;
							leaseSet = ls2;
							attachDestination = ls2->GetIdentity ();
							installed = true;
						}
						else
						{
							notNewer = true;
							if (!isMeta) MergeRemoteLeaseSetReceiptLocked (key, receipt, cached->second.leaseSet);
							leaseSet = cached->second.leaseSet;
						}
					}
					else if (isMeta)
					{
						// MetaLeaseSet is pending-only; never cache indirect
						// destinations in the client sub-DB.
						leaseSet = ls2;
						if (const auto identity = ls2->GetIdentity ()) attachDestination = identity;
						installed = true;
					}
					else
					{
						leaseSet = ls2;
						PurgeRemoteLeaseSetsLocked (i2p::util::GetMillisecondsSinceEpoch ());
						// The ident alias must not overwrite a newer entry
						// either: a decrypted LeaseSet2 carries the real
						// destination hash, which can already hold a newer
						// standard LS1/LS2 for the same destination. Native
						// aliases share one object/receipt, unlike Java's
						// separate outer and inner sub-DB entries.
						if (const auto identity = ls2->GetIdentity ())
						{
							attachDestination = identity;
							auto identKey = identity->GetIdentHash ();
							if (identKey != key)
							{
								auto alias = m_RemoteLeaseSets.find (identKey);
								bool aliasUsable = alias != m_RemoteLeaseSets.end () && alias->second.leaseSet
									&& alias->second.leaseSet->IsValid () && !alias->second.leaseSet->IsExpired ();
								// LS1 has no publication timestamp. Compare its
								// earliest lease with the decrypted inner leases.
								if (!aliasUsable || IsRemoteLeaseSetNewer (*ls2, *alias->second.leaseSet))
									InstallRemoteLeaseSetLocked (identKey, ls2, receipt);
								else if (alias->second.leaseSet == ls2)
									MergeRemoteLeaseSetReceiptLocked (identKey, receipt, ls2);
								else
									alias->second.receipt
										= i2p::data::MergeLeaseSetReceipt (alias->second.receipt, receipt);
							}
						}
						// Insert the store-key entry after the alias so cap
						// pressure evicts the alias first and keeps the
						// canonical store-key object reachable.
						InstallRemoteLeaseSetLocked (key, ls2, receipt);
						TrimRemoteLeaseSetsLocked ();
						installed = true;
					}
				}
				if (notNewer) LogPrint (eLogDebug, "Destination: Remote encrypted LeaseSet2 is not newer. Not updated");
				return installed || notNewer;
			};
			auto decryptFromCache
				= [&] (std::shared_ptr<i2p::data::LeaseSet2> & result, std::shared_ptr<i2p::data::LeaseSet2> & inner)
			{
				result.reset ();
				inner.reset ();
				auto entry = i2p::data::netdb.FindBlindingInfoByBlindedStoreHash (key);
				if (!entry) return false;
				if (!i2p::data::DecryptLeaseSet2FromCache (
						buf + offset, len - offset, *entry, result, inner, GetPreferredCryptoType ()))
				{
					result.reset ();
					inner.reset ();
					return false;
				}
				result->m_BlindingAuthorization = entry->authorization;
				return true;
			};
			auto it2 = m_LeaseSetRequests.find (key);
			if (it2 != m_LeaseSetRequests.end ())
			{
				// Only a validated reply may retire the pending lookup.
				// Other floodfills may still supply a usable answer.
				if (from) return;
				request = it2->second;
				if (request->blinded)
				{
					const auto & lookup = *request->blinded;
					std::optional<i2p::data::BlindCacheEntry> entry;
					if (lookup.StoreHash () != key || !lookup.Resolve (*this, request->authSecret.view (), entry))
						return;
					// Prefer the per-destination client-auth material from the
					// I2CP BlindingInfo; fall back to the session-wide
					// i2cp.leaseSetPrivKey when the request carried none.
					const uint8_t * authSecret = nullptr;
					const uint8_t expectedAuth = entry ? entry->authType : i2p::data::BLIND_CACHE_AUTH_NONE;
					std::shared_ptr<const i2p::data::LeaseAccess::Entry> access;
					if (request->authSecret.size () == 32)
						authSecret = request->authSecret.data ();
					else if (m_LeaseSetPrivKey)
					{
						authSecret = m_LeaseSetPrivKey->data ();
						if (expectedAuth && CRYPTO_memcmp (entry->authKey.data (), authSecret, entry->authKey.size ()))
							return;
					}
					else if (expectedAuth)
						authSecret = entry->authKey.data ();
					else if (lookup.m_ClientGrant)
					{
						// Only the daily grant selected before posting may open
						// this reply. Reimporting the same key creates a new grant.
						access = i2p::data::GetLeaseAccess ().Acquire (GetIdentHash (), *lookup.Key (), key);
						if (!access || access != lookup.m_ClientGrant->lock ()) return;
						authSecret = access->secret.data ();
					}
					auto ls2 = std::make_shared<i2p::data::LeaseSet2> (buf + offset, len - offset,
						lookup.m_Key, shared_from_this (), authSecret, GetPreferredCryptoType (),
						access ? access->label.flag : expectedAuth);
					if (!ls2->IsValid () || !ls2->IsStoreKey (key) || ls2->IsExpired ()) return;
					ls2->m_BlindingAuthorization = lookup.m_Authorization;
					if (access) ls2->m_ClientGrant.emplace (access);
					else if (!expectedAuth && ls2->RequiresClientAuth ())
					{
						ls2->m_ClientAuthRun.emplace (lookup.m_Run);
						if (!request->authSecret.empty ()) ls2->m_ClientAuthEnvelope.assign (buf + offset, buf + len);
					}
					if (!request->PruneWaiters ())
					{
						RetireLookup (key, request->run, false);
						return;
					}
					if (!installEncrypted (ls2, i2p::data::MakeLeaseSetDatabaseStoreReceipt (true, false)))
						return;
				}
				else
				{
					// Publication verification has no client lookup key.
					auto localLeaseSet = GetLeaseSetMt ();
					if (!localLeaseSet || localLeaseSet->GetStoreType () != storeType
						|| localLeaseSet->GetStoreHash () != key || localLeaseSet->GetBufferLen () != len - offset
						|| !localLeaseSet->GetBuffer ()
						|| std::memcmp (localLeaseSet->GetBuffer (), buf + offset, len - offset))
						return;
					auto ls = std::make_shared<i2p::data::LeaseSet2> (storeType, buf + offset, len - offset, false);
					if (!ls->IsValid () || !ls->IsStoreKey (key) || ls->IsExpired ()) return;
					leaseSet = ls;
				}
				m_LeaseSetRequests.erase (it2);
			}
			else
			{
				std::shared_ptr<i2p::data::LeaseSet2> cached, inner;
				if (decryptFromCache (cached, inner))
					installEncrypted (cached, i2p::data::MakeLeaseSetDatabaseStoreReceipt (false, false));
				else
					LogPrint (eLogWarning, "Destination: Couldn't find request for encrypted LeaseSet2");
			}
			if (attachDestination && !m_ConnectionBlinding)
				i2p::data::netdb.SetBlindedDestination (std::move (attachDestination), false);
			break;
		}
		default:
			LogPrint (eLogError, "Destination: Unexpected client's DatabaseStore type ", storeType, ", dropped");
			return;
		}

		if (leaseSet && leaseSet->IsValid ())
		{
			m_NegativeCache.RecordSuccess (key);
			if (leaseSet->GetIdentity ())
			{
				m_NegativeCache.RecordSuccess (leaseSet->GetIdentity ()->GetIdentHash ());
				// A negative entry retains the full destination, without
				// the authority that opened a private outer publication.
				if (leaseSet->IsIncompatibleCrypto () && storeType != i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
					m_NegativeCache.RecordBadDestination (*leaseSet->GetIdentity ());
			}
		}
		if (!request)
		{
			auto it1 = m_LeaseSetRequests.find (key);
			if (it1 != m_LeaseSetRequests.end ())
			{
				request = it1->second;
				m_LeaseSetRequests.erase (it1);
			}
		}
		if (request)
		{
			request->requestTimeoutTimer.cancel ();
			request->Complete (leaseSet, weak_from_this ());
		}
	}

	void LeaseSetDestination::HandleDatabaseSearchReplyMessage (const uint8_t * buf, size_t len)
	{
		i2p::DatabaseSearchReply reply;
		if (!i2p::ParseDatabaseSearchReply (buf, len, reply, i2p::data::NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES))
		{
			LogPrint (eLogWarning, "Destination: Malformed database search reply, ", len, " bytes");
			return;
		}
		if (reply.from.IsZero ())
		{
			LogPrint (eLogWarning, "Destination: Database search reply has zero sender hash");
			return;
		}
		LogPrint (eLogDebug, "Destination: DatabaseSearchReply with ", reply.peers.size (), " referrals");
		auto it = m_LeaseSetRequests.find (reply.key);
		if (it != m_LeaseSetRequests.end ())
		{
			auto request = it->second;
			if (!request->run || request->run != ReplyKeyGeneration ()) return;
			if (!request->PruneWaiters ())
			{
				RetireLookup (reply.key, request->run, false);
				return;
			}
			if (request->blinded && !request->blinded->IsCurrent (*this))
			{
				RetireLookup (reply.key, request->run, true);
				return;
			}
			if (!request->ConsumeReferral (reply.from))
			{
				LogPrint (eLogDebug, "Destination: Unmatched or late DatabaseSearchReply");
				return;
			}
			for (auto peer = reply.peers.cbegin (); peer != reply.peers.cend (); ++peer)
			{
				const auto & peerHash = *peer;
				if (peerHash.IsZero () || peerHash == i2p::context.GetIdentHash () || peerHash == reply.from
					|| request->excluded.contains (peerHash) || std::find (reply.peers.cbegin (), peer, peerHash) != peer
					|| i2p::data::netdb.FindRouter (peerHash))
					continue;
				i2p::data::netdb.RequestDestination (peerHash, nullptr, false); // through exploratory
			}
			SendNextLeaseSetRequest (reply.key, request, true);
		}
		else
			LogPrint (eLogDebug, "Destination: No active lookup for DatabaseSearchReply");
	}

	void LeaseSetDestination::SendNextLeaseSetRequest (
		const i2p::data::IdentHash & key, std::shared_ptr<LeaseSetRequest> request, bool receivedReply)
	{
		if (!request || !IsCurrentLeaseSetAttempt (key, request, request->attempt)) return;
		if (!request->PruneWaiters ())
		{
			RetireLookup (key, request->run, false);
			return;
		}
		if (request->blinded && !request->blinded->IsCurrent (*this))
		{
			RetireLookup (key, request->run, true);
			return;
		}
		const auto storeTargetKind = request->blinded ? i2p::data::StoreTargetKind::EncryptedLeaseSet2
																  : i2p::data::StoreTargetKind::LeaseSet2;
		if (request->excluded.size () < MAX_NUM_FLOODFILLS_PER_REQUEST)
		{
			auto floodfill = i2p::data::netdb.GetClosestFloodfill (key, request->excluded, false, storeTargetKind);
			if (floodfill)
			{
				LogPrint (eLogDebug, "Destination: Trying another floodfill");
				if (SendLeaseSetRequest (key, floodfill, request)) return;
				// Local envelope, key or tunnel admission failed.
				receivedReply = false;
			}
		}
		LogPrint (eLogInfo, "Destination: LeaseSet lookup exhausted after ", request->attempt, " attempts");
		if (receivedReply && request->attempt > 0 && !request->missingTunnels)
			m_NegativeCache.RecordFailure (key, i2p::util::GetMonotonicMilliseconds ());
		m_LeaseSetRequests.erase (key);
		request->requestTimeoutTimer.cancel ();
		request->Complete (nullptr);
	}

	void LeaseSetDestination::StartPublishing ()
	{
		std::lock_guard lock (m_PublishMutex);
		if (!m_PublicationRun.Load ()) m_PublicationRun.Store (std::make_shared<PublicationRun> ());
	}

	void LeaseSetDestination::StopPublishing ()
	{
		std::lock_guard lock (m_PublishMutex);
		m_PublicationRun.Store (nullptr);
		m_Publication.Store (nullptr);
		m_PublishTimer.cancel ();
		m_ExcludedFloodfills.clear ();
		m_LastSubmissionTime = 0;
	}

	void LeaseSetDestination::HandleDeliveryStatusMessage (uint32_t msgID, const PublicationPtr & received)
	{
		if (msgID && received && received->phase == PublishPhase::Pending && received->token == msgID)
		{
			std::lock_guard lock (m_PublishMutex);
			if (received != m_Publication.Load ()) return;
			m_ExcludedFloodfills.clear ();
			ArmPublication (PublishPhase::Verify,
				std::chrono::seconds (
					PUBLISH_VERIFICATION_TIMEOUT + GetRng () () % PUBLISH_VERIFICATION_TIMEOUT_VARIANCE));
			return;
		}
		i2p::garlic::GarlicDestination::HandleDeliveryStatusMessage (msgID);
	}

	void LeaseSetDestination::SetLeaseSetUpdated (bool post)
	{
		if (post)
		{
			std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
			auto run = m_PublicationRun.Load ();
			if (!run) return;
			boost::asio::post (m_Service,
				[weak, run] ()
				{
					if (auto self = weak.lock (); self && run == self->m_PublicationRun.Load ())
						self->UpdateLeaseSet ();
				});
		}
		else
			UpdateLeaseSet ();
	}

	void LeaseSetDestination::PublishLocked ()
	{
		if (!m_PublicationRun.Load () || !m_IsPublic || m_Publication.Load ()) return;
		auto leaseSet = GetLeaseSetMt ();
		if (!leaseSet || !m_Pool) return;
		auto ts = i2p::util::GetMonotonicMilliseconds ();
		constexpr uint64_t minimum = PUBLISH_MIN_INTERVAL * 1000ULL;
		if (m_LastSubmissionTime && ts < m_LastSubmissionTime + minimum)
		{
			ArmPublication (PublishPhase::Retry, std::chrono::milliseconds (m_LastSubmissionTime + minimum - ts));
			return;
		}
		const auto storeTargetKind = leaseSet->GetStoreType () == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2
			? i2p::data::StoreTargetKind::EncryptedLeaseSet2
			: i2p::data::StoreTargetKind::LeaseSet2;
		auto floodfill = i2p::data::netdb.GetClosestFloodfill (
			leaseSet->GetStoreHash (), m_ExcludedFloodfills, false, storeTargetKind);
		if (!floodfill)
		{
			LogPrint (eLogError, "Destination: Can't publish LeaseSet, no more floodfills found");
			m_ExcludedFloodfills.clear ();
			// try again later
			SchedulePublishRetry ();
			return;
		}
		auto outbound = m_Pool->GetNextOutboundTunnel (nullptr, floodfill->GetCompatibleTransports (false));
		auto inbound = m_Pool->GetNextInboundTunnel (nullptr, floodfill->GetCompatibleTransports (true));
		if (!outbound || !inbound)
		{
			if (m_Pool->HasInboundTunnels () && m_Pool->HasOutboundTunnels ())
			{
				LogPrint (eLogInfo, "Destination: No compatible tunnels. Trying another floodfill");
				m_ExcludedFloodfills.insert (floodfill->GetIdentHash ());
				floodfill = i2p::data::netdb.GetClosestFloodfill (
					leaseSet->GetStoreHash (), m_ExcludedFloodfills, false, storeTargetKind);
				if (floodfill)
				{
					outbound = m_Pool->GetNextOutboundTunnel (nullptr, floodfill->GetCompatibleTransports (false));
					if (outbound)
					{
						inbound = m_Pool->GetNextInboundTunnel (nullptr, floodfill->GetCompatibleTransports (true));
						if (!inbound) LogPrint (eLogError, "Destination: Can't publish LeaseSet. No inbound tunnels");
					}
					else
						LogPrint (eLogError, "Destination: Can't publish LeaseSet. No outbound tunnels");
				}
				else
					LogPrint (eLogError, "Destination: Can't publish LeaseSet, no more floodfills found");
			}
			else
				LogPrint (eLogDebug, "Destination: No tunnels in pool");

			if (!floodfill || !outbound || !inbound)
			{
				SchedulePublishRetry ();
				return;
			}
		}
		m_ExcludedFloodfills.insert (floodfill->GetIdentHash ());
		// StoreJob.sendStore uses a nonzero token. Zero on the wire
		// omits the reply tunnel, so a zero draw cannot be sent.
		uint32_t token = 0;
		if (RAND_bytes (reinterpret_cast<uint8_t *> (&token), sizeof (token)) != 1 || !IsFreshPublishToken (token))
		{
			SchedulePublishRetry ();
			return;
		}
		uint64_t publishConfirmationTimeout = PUBLISH_CONFIRMATION_TIMEOUT;
		publishConfirmationTimeout += inbound->LatencyIsKnown ()
			? (uint64_t)(inbound->GetMeanLatency ()) / 1000LL
			: inbound->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
		publishConfirmationTimeout += outbound->LatencyIsKnown ()
			? (uint64_t)(outbound->GetMeanLatency ()) / 1000LL
			: outbound->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
		auto msg = PreparePublication (
			token, i2p::CreateDatabaseStoreMsg (leaseSet, token, inbound),
			[this, &floodfill] (auto store) { return WrapMessageForRouter (floodfill, std::move (store)); },
			std::chrono::milliseconds (publishConfirmationTimeout));
		if (!msg) return;
		if (leaseSet != GetLeaseSetMt ())
		{
			m_Publication.Store (nullptr);
			m_PublishTimer.cancel ();
			return;
		}
		outbound->SendTunnelDataMsgTo (floodfill->GetIdentHash (), 0, msg);
		m_LastSubmissionTime = ts;
	}

	bool LeaseSetDestination::IsFreshPublishToken (uint32_t token) const
	{
		// Retain the recent wire IDs across Stop/Start. A local
		// callback also carries the exact publication identity.
		return token != 0 && std::ranges::find (m_RecentPublishTokens, token) == m_RecentPublishTokens.end ();
	}

	std::shared_ptr<I2NPMessage> LeaseSetDestination::PreparePublication (uint32_t token,
		std::shared_ptr<I2NPMessage> store,
		const std::function<std::shared_ptr<I2NPMessage> (std::shared_ptr<I2NPMessage>)> & wrap,
		std::chrono::milliseconds timeout)
	{
		// No routing session or encryption failure may leave a
		// pending receipt or cause transmission of the bare store.
		auto msg = store ? wrap (std::move (store)) : nullptr;
		if (!msg)
		{
			SchedulePublishRetry ();
			return nullptr;
		}
		auto event = ArmPublication (PublishPhase::Pending, timeout, token);
		m_RecentPublishTokens[m_NextPublishToken++ % m_RecentPublishTokens.size ()] = token;
		msg->onDrop = [weak = weak_from_this (), event] ()
		{
			if (auto s = weak.lock ())
				boost::asio::post (s->GetService (),
					[weak, event] ()
					{
						if (auto self = weak.lock ()) self->HandlePublicationEvent (event);
					});
		};
		return msg;
	}

	void LeaseSetDestination::SchedulePublishRetry ()
	{
		m_ExcludedFloodfills.clear ();
		ArmPublication (PublishPhase::Retry, std::chrono::milliseconds (PUBLISH_RETRY_INTERVAL));
	}

	LeaseSetDestination::PublicationPtr LeaseSetDestination::ArmPublication (
		PublishPhase phase, std::chrono::milliseconds delay, uint32_t token)
	{
		assert ((phase == PublishPhase::Pending) == (token != 0));
		m_Publication.Store (nullptr);
		auto event = std::make_shared<const Publication> (Publication { phase, token });
		m_PublishTimer.expires_after (delay);
		m_PublishTimer.async_wait (
			[weak = weak_from_this (), event] (const boost::system::error_code & ec)
			{
				if (ec == boost::asio::error::operation_aborted) return;
				if (auto self = weak.lock ()) self->HandlePublicationEvent (event);
			});
		m_Publication.Store (event);
		return event;
	}

	void LeaseSetDestination::HandlePublicationEvent (const PublicationPtr & event)
	{
		std::unique_lock lock (m_PublishMutex);
		if (!event || event != m_Publication.Load ()) return;
		if (event->phase != PublishPhase::Verify || !m_IsPublic)
		{
			m_Publication.Store (nullptr);
			m_PublishTimer.cancel ();
			PublishLocked ();
			return;
		}

		auto ls = GetLeaseSetMt ();
		if (!ls)
		{
			m_Publication.Store (nullptr);
			return;
		}
		// Cancellation without notification can remove the shared
		// request. Give verification its own deadline before lookup,
		// which may also complete inline when there is no floodfill.
		auto lookup = ArmPublication (PublishPhase::Lookup, std::chrono::milliseconds (MAX_LEASESET_REQUEST_TIMEOUT));
		const auto run = m_PublicationRun.Load ();
		lock.unlock ();
		RequestLeaseSet (ls->GetStoreHash (), run,
			[weak = weak_from_this (), lookup, ls] (std::shared_ptr<const i2p::data::LeaseSet> leaseSet)
			{
				auto s = weak.lock ();
				if (!s) return;
				std::lock_guard guard (s->m_PublishMutex);
				if (lookup != s->m_Publication.Load ()) return;
				if (s->m_IsPublic && ls == s->GetLeaseSetMt () && leaseSet && *ls == *leaseSet)
					s->ArmPublication (
						PublishPhase::Verify, std::chrono::seconds (PUBLISH_REGULAR_VERIFICATION_INTERNAL));
				else
				{
					s->m_Publication.Store (nullptr);
					s->m_PublishTimer.cancel ();
					s->PublishLocked ();
				}
			});
	}

	bool LeaseSetDestination::RequestDestination (const i2p::data::IdentHash & dest, RequestComplete requestComplete)
	{
		return RequestDestination (dest, std::move (requestComplete), { });
	}

	bool LeaseSetDestination::RequestDestination (
		const i2p::data::IdentHash & dest, RequestComplete requestComplete, std::stop_token cancel)
	{
		return RequestDestinationForSend (dest, { std::move (requestComplete), { }, { }, std::move (cancel) });
	}

	bool LeaseSetDestination::RequestDestinationForSend (const i2p::data::IdentHash & dest, LookupCompletion completion,
		const BlindedLookup * lookup, SecureBytes && secret)
	{
		if (completion.cancel.stop_requested ()) return false;
		const auto run = lookup ? lookup->m_Run : ReplyKeyGeneration ();
		const bool ready = run && (!lookup || (lookup->IsCurrent (*this) && lookup->StoreHash () == dest))
			&& m_Pool && IsReady ();
		if (m_Service.stopped ())
		{
			// A stopped executor never runs the posted completion. Deliver it
			// directly instead of leaving the caller waiting forever, without
			// moving completion before the live post below.
			if (completion.onNoTunnels)
				completion.onNoTunnels ();
			else if (completion.complete)
				completion.complete (nullptr);
			return false;
		}
		// Pin the caller's UTC day before the post. A destination-bearing
		// mapping can be removed while queued. Its disappearance cannot
		// authorize a public lookup for the original destination hash.
		const auto requestedAt = i2p::util::GetSecondsSinceEpoch ();
		const bool checkMapping = ready && !lookup && secret.empty ();
		bool mappedAtAdmission = checkMapping && HasBlindedAlias (dest);
		std::shared_ptr<const i2p::data::BlindAuthorization> authorization;
		if (checkMapping)
		{
			if (const auto entry = i2p::data::netdb.FindBlindingInfoByDestinationHash (dest))
			{
				mappedAtAdmission = true;
				authorization = entry->authorization;
			}
		}
		// Moving SecureBytes can allocate. Keep handler moves
		// nonthrowing and plain lookups free of key allocations.
		std::unique_ptr<SecureBytes> queuedKey;
		if (!secret.empty ())
		{
			queuedKey = std::make_unique<SecureBytes> ();
			queuedKey->swap (secret);
		}
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[weak, run, dest, ready, requestedAt, mappedAtAdmission, authorization, completion = std::move (completion),
				blinded = lookup ? std::optional { *lookup } : std::nullopt,
				queuedKey = std::move (queuedKey)] () mutable
			{
				if (completion.cancel.stop_requested ()) return;
				auto self = weak.lock ();
				if (self && run == self->m_PublicationRun.Load () && ready && self->IsReady ())
				{
					i2p::data::IdentHash lookupDest = dest;
					SecureBytes authKey;
					if (queuedKey) authKey.swap (*queuedKey);
					// A destination-bearing cache entry maps an unblinded
					// destination hash to its current blinded store key.
					// Key-only entries are not indexed by destination hash.
					if (!blinded && authKey.empty ())
					{
						auto entry = i2p::data::netdb.FindBlindingInfoByDestinationHash (dest);
						if (entry || mappedAtAdmission || self->HasBlindedAlias (dest))
						{
							std::shared_ptr<const i2p::data::BlindedPublicKey> mapped;
							if (!entry || !entry->destination || entry->destination->GetIdentHash () != dest
								|| (mappedAtAdmission && entry->authorization != authorization)
								|| !i2p::data::BuildBlindingKeyFromCache (*entry, mapped, authKey))
							{
								if (completion.complete)
									completion.complete (nullptr);
								else if (completion.onNoTunnels)
									completion.onNoTunnels ();
								return;
							}
							blinded = BlindedLookup (*self, std::move (mapped), run, requestedAt);
							lookupDest = blinded->StoreHash ();
							if (blinded->m_Authorization != entry->authorization || !blinded->IsCurrent (*self))
							{
								if (completion.complete)
									completion.complete (nullptr);
								else if (completion.onNoTunnels)
									completion.onNoTunnels ();
								return;
							}
							// The signer can belong to more than one full
							// destination. Keep the requested identity even if
							// the mapping expires while awaiting the store.
							if (completion.complete)
								completion.complete = [dest, check = self->BindBlindedReply (*blinded, !authKey.empty ()),
									complete = std::move (completion.complete)] (std::shared_ptr<i2p::data::LeaseSet> reply)
								{
									if (reply && (!check (reply) || reply->GetIdentHash () != dest)) reply.reset ();
									complete (std::move (reply));
								};
						}
					}
					self->RequestLeaseSet (lookupDest, run, std::move (completion.complete), blinded ? &*blinded : nullptr,
						std::move (authKey), std::move (completion.onMeta), std::move (completion.onNoTunnels),
						std::move (completion.cancel));
				}
				else if (completion.onNoTunnels)
					completion.onNoTunnels ();
				else if (completion.complete)
					completion.complete (nullptr);
			});
		return ready;
	}

	LeaseSetDestination::BlindedLookup::BlindedLookup (const LeaseSetDestination & owner,
		std::shared_ptr<const i2p::data::BlindedPublicKey> key,
		std::shared_ptr<const void> run, uint64_t requestedAt, std::optional<uint32_t> previous)
		: m_Key (std::move (key))
		, m_Run (std::move (run))
	{
		if (!m_Key || !m_Key->IsValid () || (m_Key->RequiresSecret () && !m_Key->HasSecret ())) return;
		std::optional<i2p::data::BlindCacheEntry> entry;
		if (!owner.FindPeerBlinding (m_Key->GetSigType (), { m_Key->GetPublicKey (), m_Key->GetPublicKeyLen () }, entry))
			return;
		m_Address = previous ? i2p::data::BlindedRenewal (*m_Key, *previous, requestedAt)
							 : i2p::data::BlindedRenewal (*m_Key, requestedAt);
		if (m_Key->RequiresClientAuth () && !owner.m_LeaseSetPrivKey
			&& (!entry || entry->authType == i2p::data::BLIND_CACHE_AUTH_NONE))
		{
			if (auto grant = i2p::data::GetLeaseAccess ().Acquire (owner.GetIdentHash (), *m_Key, StoreHash ()))
				m_ClientGrant.emplace (grant);
		}
		if (!entry) return;
		if (entry->secretRequired)
		{
			const auto configured = m_Key->WithSecret (entry->secret.as_string_view ());
			if (!m_Key->HasSecret () || !configured || !m_Address.MatchesKey (*configured))
			{
				m_Address = { };
				return;
			}
		}
		m_Authorization = entry->authorization;
	}

	bool LeaseSetDestination::BlindedLookup::IsCurrent (const LeaseSetDestination & owner) const
	{
		std::optional<i2p::data::BlindCacheEntry> entry;
		return Resolve (owner, { }, entry);
	}

	bool LeaseSetDestination::BlindedLookup::Resolve (const LeaseSetDestination & owner,
		std::span<const uint8_t> supplied, std::optional<i2p::data::BlindCacheEntry> & entry) const
	{
		if (!m_Key || StoreHash ().IsZero () || !m_Run || m_Run != owner.ReplyKeyGeneration ()
			|| (!supplied.empty () && supplied.size () != i2p::data::BLIND_CACHE_AUTH_KEY_LENGTH)
			|| !owner.FindPeerBlinding (m_Key->GetSigType (), { m_Key->GetPublicKey (), m_Key->GetPublicKeyLen () }, entry))
			return false;
		if (m_ClientGrant && supplied.empty ())
		{
			const auto grant = i2p::data::GetLeaseAccess ().Acquire (owner.GetIdentHash (), *m_Key, StoreHash ());
			if (!grant || grant != m_ClientGrant->lock ()) return false;
		}
		if (!entry) return !m_Authorization;
		if (entry->authorization != m_Authorization) return false;
		return supplied.empty () || entry->authType == i2p::data::BLIND_CACHE_AUTH_NONE
			|| (entry->authKey.size () == supplied.size ()
				&& !CRYPTO_memcmp (entry->authKey.data (), supplied.data (), supplied.size ()));
	}

	LeaseSetDestination::BlindedLookup LeaseSetDestination::PrepareBlindedLookup (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest) const
	{
		if (!dest) return { *this, nullptr, nullptr, 0 };
		const auto run = ReplyKeyGeneration ();
		return { *this, std::move (dest), run, i2p::util::GetSecondsSinceEpoch () };
	}

	LeaseSetDestination::BlindedLookup LeaseSetDestination::PrepareBlindedRenewal (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, std::shared_ptr<const void> run, uint32_t previous) const
	{
		return { *this, std::move (dest), std::move (run), i2p::util::GetSecondsSinceEpoch (), previous };
	}

	LeaseSetDestination::BlindedReplyCheck LeaseSetDestination::BindBlindedReply (
		const BlindedLookup & lookup, bool suppliedAuth) const
	{
		const auto * key = lookup.Key ();
		const bool requireAuth = suppliedAuth || (key && key->RequiresClientAuth ());
		const bool requireSecret = key && key->RequiresSecret ();
		return [weak = weak_from_this (), run = lookup.m_Run, address = lookup.Address (),
			authorization = lookup.m_Authorization, grant = lookup.m_ClientGrant, suppliedAuth, requireAuth, requireSecret]
			(const std::shared_ptr<const i2p::data::LeaseSet> & reply)
		{
			const auto * record = dynamic_cast<const i2p::data::LeaseSet2 *> (reply.get ());
			if (!record || !record->HasEncryptedOuter () || !address.Covers (record->GetPublishedTimestamp ())
				|| !record->IsStoreKey (address.Current ()) || (requireAuth && !record->RequiresClientAuth ())
				|| (requireSecret && !record->RequiresBlindingSecret ())
				|| (!suppliedAuth && !record->m_ClientAuthEnvelope.empty ())
				|| (!suppliedAuth && (grant.has_value () != record->m_ClientGrant.has_value ()
					|| (grant && grant->lock () != record->m_ClientGrant->lock ())))
				|| authorization != record->m_BlindingAuthorization) return false;
			const auto owner = weak.lock ();
			return owner && run && run == owner->ReplyKeyGeneration ()
				&& owner->IsCurrentRemoteLeaseSet (address.Current (), reply);
		};
	}

	LeaseSetDestination::BlindedReplyCheck LeaseSetDestination::BindDestinationReply (
		const i2p::data::IdentHash & peer) const
	{
		return [weak = weak_from_this (), run = ReplyKeyGeneration (), peer]
			(const std::shared_ptr<const i2p::data::LeaseSet> & reply)
		{
			const auto * record = dynamic_cast<const i2p::data::LeaseSet2 *> (reply.get ());
			if (record && !record->m_ClientAuthEnvelope.empty ()) return false;
			auto owner = weak.lock ();
			return owner && run && run == owner->ReplyKeyGeneration () && reply && reply->GetIdentity ()
				&& reply->GetIdentHash () == peer && owner->IsCurrentRemoteLeaseSet (peer, reply);
		};
	}

	bool LeaseSetDestination::RequestDestinationWithEncryptedLeaseSet (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, RequestComplete requestComplete,
		const uint8_t * secret, size_t secretLen)
	{
		return RequestDestinationWithEncryptedLeaseSet (
			PrepareBlindedLookup (std::move (dest)), std::move (requestComplete), secret, secretLen);
	}

	bool LeaseSetDestination::RequestDestinationWithEncryptedLeaseSet (const BlindedLookup & lookup,
		RequestComplete requestComplete, const uint8_t * secret, size_t secretLen)
	{
		return RequestBlindedLeaseSet (lookup, std::move (requestComplete), secret, secretLen, nullptr);
	}

	bool LeaseSetDestination::RequestDestinationWithEncryptedLeaseSet (const BlindedLookup & lookup,
		RequestComplete requestComplete, const uint8_t * secret, size_t secretLen, std::stop_token cancel)
	{
		return RequestBlindedLeaseSet (lookup, std::move (requestComplete), secret, secretLen, nullptr, std::move (cancel));
	}

	std::shared_ptr<i2p::data::LeaseSet2> LeaseSetDestination::FindBlindedLeaseSet (
		const i2p::data::IdentHash & storeHash, bool requireSecret, bool requireAuth, const i2p::data::LeaseSet * previous)
	{
		auto cached = std::dynamic_pointer_cast<i2p::data::LeaseSet2> (FindRemoteLeaseSet (storeHash, true, false, true));
		// A probe or handover needs a newer record. Echoing the same
		// cache entry would suppress the actual blinded renewal.
		if (!cached || (previous && !cached->IsFresherThan (*previous)
				&& (!SameEncryptedPublication (*previous, *cached) || IsLeaseSetAuthorized (*previous)))
			|| !cached->HasEncryptedOuter ()
			|| !cached->IsStoreKey (storeHash) || (requireSecret && !cached->RequiresBlindingSecret ())
			|| (requireAuth && !cached->RequiresClientAuth ()))
			return nullptr;
		return cached;
	}

	std::shared_ptr<i2p::data::LeaseSet2> LeaseSetDestination::FindBlindedLeaseSet (const BlindedLookup & lookup,
		std::span<const uint8_t> supplied, const i2p::data::LeaseSet * previous)
	{
		std::optional<i2p::data::BlindCacheEntry> entry;
		if (!lookup.Resolve (*this, supplied, entry)) return nullptr;
		auto cached = FindBlindedLeaseSet (lookup.StoreHash (), lookup.Key ()->RequiresSecret (),
			lookup.Key ()->RequiresClientAuth () || !supplied.empty (), previous);
		if (!cached || !lookup.Address ().Covers (cached->GetPublishedTimestamp ())
			|| cached->m_BlindingAuthorization != lookup.m_Authorization) return nullptr;
		if (supplied.empty () && (lookup.m_ClientGrant.has_value () != cached->m_ClientGrant.has_value ()
			|| (lookup.m_ClientGrant && lookup.m_ClientGrant->lock () != cached->m_ClientGrant->lock ()))) return nullptr;
		if (entry && entry->authType != i2p::data::BLIND_CACHE_AUTH_NONE)
		{
			if (supplied.empty () && m_LeaseSetPrivKey
				&& CRYPTO_memcmp (entry->authKey.data (), m_LeaseSetPrivKey->data (), entry->authKey.size ()))
				return nullptr;
			return cached;
		}
		const auto & envelope = cached->m_ClientAuthEnvelope;
		if (supplied.empty ()) return envelope.empty () ? cached : nullptr;
		// A bare key has no registration to compare. Require the exact
		// signed envelope to open with this caller's key, outside the
		// cache lock. A different client's valid record is no proof.
		if (envelope.empty ()) return nullptr;
		const i2p::data::LeaseSet2 verified (envelope.data (), envelope.size (), lookup.m_Key, shared_from_this (),
			supplied.data (), GetPreferredCryptoType (), cached->m_ClientAuthType);
		if (!verified.RequiresClientAuth () || !verified.IsStoreKey (lookup.StoreHash ()) || verified.IsExpired ()
			|| verified.GetPublishedTimestamp () != cached->GetPublishedTimestamp () || !(verified == *cached))
			return nullptr;
		return cached;
	}

	bool LeaseSetDestination::RequestBlindedLeaseSet (const BlindedLookup & lookup, RequestComplete requestComplete,
		const uint8_t * secret, size_t secretLen, const i2p::data::LeaseSet * previous, std::stop_token cancel)
	{
		if (cancel.stop_requested ()) return false;
		std::optional<i2p::data::BlindCacheEntry> entry;
		if ((secretLen && (!secret || secretLen != 32)) || !lookup.Resolve (*this, { secret, secretLen }, entry)
			|| m_Service.stopped () || !m_Pool || !IsReady ())
		{
			if (requestComplete)
			{
				if (m_Service.stopped ())
					requestComplete (nullptr);
				else
					boost::asio::post (m_Service,
						[requestComplete, cancel] { if (!cancel.stop_requested ()) requestComplete (nullptr); });
			}
			return false;
		}
		entry.reset ();
		if (requestComplete)
		{
			// A coalesced waiter's callback can replace the record or
			// stop the destination before the next waiter is notified.
			requestComplete = [check = BindBlindedReply (lookup, secretLen != 0),
				complete = std::move (requestComplete)] (std::shared_ptr<i2p::data::LeaseSet> reply)
			{
				if (reply && !check (reply)) reply.reset ();
				complete (std::move (reply));
			};
		}
		if (auto cached = FindBlindedLeaseSet (lookup, { secret, secretLen }, previous))
		{
			if (requestComplete)
			{
				if (m_Service.stopped ())
				{
					requestComplete (nullptr);
					return false;
				}
				boost::asio::post (m_Service, [complete = std::move (requestComplete), cached, cancel]
					{ if (!cancel.stop_requested ()) complete (cached); });
			}
			return true;
		}
		if (m_Service.stopped ())
		{
			if (requestComplete) requestComplete (nullptr);
			return false;
		}
		// Copy only an exact DH private key or PSK on cache miss.
		std::unique_ptr<SecureBytes> queuedKey;
		if (secret && secretLen == 32) queuedKey = std::make_unique<SecureBytes> (secret, secretLen);
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[weak, lookup, requestComplete = std::move (requestComplete), cancel = std::move (cancel),
				queuedKey = std::move (queuedKey)] () mutable
			{
				if (cancel.stop_requested ()) return;
				if (auto self = weak.lock ())
				{
					if (!lookup.IsCurrent (*self) || !self->IsReady ())
					{
						if (requestComplete) requestComplete (nullptr);
					}
					else
					{
						SecureBytes authKey;
						if (queuedKey) authKey.swap (*queuedKey);
						self->RequestLeaseSet (lookup.StoreHash (), lookup.m_Run, std::move (requestComplete),
							&lookup, std::move (authKey), { }, { }, std::move (cancel));
					}
				}
				else if (requestComplete)
					requestComplete (nullptr);
			});
		return true;
	}

	void LeaseSetDestination::RetireLookup (
		const i2p::data::IdentHash & dest, const std::shared_ptr<const void> & run, bool notify)
	{
		if (!run || run != m_PublicationRun.Load ()) return;
		const auto it = m_LeaseSetRequests.find (dest);
		if (it == m_LeaseSetRequests.end () || it->second->run != run) return;
		auto request = std::move (it->second);
		m_LeaseSetRequests.erase (it);
		request->requestTimeoutTimer.cancel ();
		if (!notify) request->requestComplete.clear ();
		request->Complete (nullptr);
	}

	void LeaseSetDestination::CancelDestinationRequest (const i2p::data::IdentHash & dest, bool notify)
	{
		auto run = m_PublicationRun.Load ();
		if (!run || m_Service.stopped ()) return;
		boost::asio::post (m_Service, [dest, notify, weak = weak_from_this (), run]
			{ if (auto owner = weak.lock ()) owner->RetireLookup (dest, run, notify); });
	}

	void LeaseSetDestination::CancelDestinationRequestWithEncryptedLeaseSet (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, bool notify)
	{
		auto run = m_PublicationRun.Load ();
		if (!run || !dest || !dest->IsValid () || m_Service.stopped ()) return;
		std::optional<i2p::data::BlindCacheEntry> entry;
		if (!FindPeerBlinding (dest->GetSigType (), { dest->GetPublicKey (), dest->GetPublicKeyLen () }, entry)) return;
		boost::asio::post (m_Service, [dest = std::move (dest), notify, weak = weak_from_this (), run,
			authorization = entry ? entry->authorization : nullptr]
		{
			auto owner = weak.lock ();
			if (!owner || run != owner->m_PublicationRun.Load ()) return;
			// A key alone cannot distinguish simultaneous requests for
			// adjacent days. Never recalculate the hash using today's date
			// or arbitrarily choose one of the two groups.
			std::optional<i2p::data::IdentHash> match;
			for (const auto & [hash, request] : owner->m_LeaseSetRequests)
			{
				if (request->run != run || !request->blinded || request->blinded->m_Authorization != authorization) continue;
				const auto * key = request->blinded->Key ();
				if (!key || key->GetSigType () != dest->GetSigType ()
					|| key->RequiresClientAuth () != dest->RequiresClientAuth ()
					|| key->RequiresSecret () != dest->RequiresSecret ()
					|| key->GetPublicKeyLen () != dest->GetPublicKeyLen ()
					|| std::memcmp (key->GetPublicKey (), dest->GetPublicKey (), key->GetPublicKeyLen ())
					|| !request->blinded->Address ().MatchesKey (*dest)) continue;
				if (match) return;
				match = hash;
			}
			if (match) owner->RetireLookup (*match, run, notify);
		});
	}

	void LeaseSetDestination::RequestLeaseSet (const i2p::data::IdentHash & dest, const std::shared_ptr<const void> & run,
		RequestComplete requestComplete, const BlindedLookup * lookup, SecureBytes && authSecret,
		std::function<void (const i2p::data::IdentHash &)> onMeta, std::function<void ()> onNoTunnels,
		std::stop_token cancel)
	{
		if (cancel.stop_requested ()) return;
		// Expired or revoked waiters cannot absorb a fresh lookup. Detach
		// before callbacks, then recheck the run in case one stopped us.
		const auto nowMono = i2p::util::GetMonotonicMilliseconds ();
		if (run && run == ReplyKeyGeneration ())
		{
			auto it = m_LeaseSetRequests.find (dest);
			if (it != m_LeaseSetRequests.end ()
				&& (it->second->run != run || nowMono - it->second->requestTime >= MAX_LEASESET_REQUEST_TIMEOUT
					|| (it->second->blinded && (!it->second->blinded->IsCurrent (*this)
						|| (!it->second->requestComplete.empty () && !it->second->PruneWaiters ())))))
			{
				auto retired = it->second;
				m_LeaseSetRequests.erase (it);
				retired->requestTimeoutTimer.cancel ();
				retired->Complete (nullptr);
			}
		}
		// Retirement can reenter a caller that owns this new waiter.
		if (cancel.stop_requested ()) return;
		std::optional<i2p::data::BlindCacheEntry> entry;
		if (!run || run != ReplyKeyGeneration ()
			|| (lookup && (lookup->StoreHash () != dest || !lookup->Resolve (*this, authSecret.view (), entry)))
			|| (!authSecret.empty () && (!lookup || authSecret.size () != 32)))
		{
			if (requestComplete)
				requestComplete (nullptr);
			else if (onNoTunnels)
				onNoTunnels ();
			return;
		}
		if (m_NegativeCache.IsSuppressed (dest, nowMono)
			|| (!lookup && m_NegativeCache.IsBadDestination (dest)))
		{
			if (requestComplete)
				requestComplete (nullptr);
			else if (onNoTunnels)
				onNoTunnels ();
			return;
		}
		if (auto it = m_LeaseSetRequests.find (dest); it != m_LeaseSetRequests.end ())
		{
			auto pending = it->second;
			// A publishing verification and a blinded client lookup may
			// address the same store hash with different authority.
			if (pending->run != run || bool (lookup) != bool (pending->blinded)
				|| (lookup && (lookup->m_Authorization != pending->blinded->m_Authorization
					|| lookup->m_ClientGrant.has_value () != pending->blinded->m_ClientGrant.has_value ()
					|| (lookup->m_ClientGrant && lookup->m_ClientGrant->lock () != pending->blinded->m_ClientGrant->lock ())
					|| lookup->Key ()->RequiresClientAuth () != pending->blinded->Key ()->RequiresClientAuth ()
					|| lookup->Key ()->RequiresSecret () != pending->blinded->Key ()->RequiresSecret ()))
				|| pending->authSecret.size () != authSecret.size ()
				|| (!authSecret.empty () && CRYPTO_memcmp (pending->authSecret.data (), authSecret.data (), authSecret.size ())))
			{
				if (requestComplete) requestComplete (nullptr);
				return;
			}
			if (requestComplete)
			{
				if (pending->requestComplete.size () >= MAX_LOOKUP_WAITERS)
				{
					pending->PruneWaiters ();
					if (pending->requestComplete.size () >= MAX_LOOKUP_WAITERS)
					{
						requestComplete (nullptr);
						return;
					}
				}
				pending->requestComplete.push_back (
					{ std::move (requestComplete), std::move (onMeta), std::move (onNoTunnels), std::move (cancel) });
			}
			else
				pending->background = true;
			return;
		}
		if (m_LeaseSetRequests.size () >= MAX_DESTINATION_LOOKUPS)
		{
			// Refuse locally without charging the remote peer or evicting
			// another application's pending lookup.
			if (requestComplete) requestComplete (nullptr);
			else if (onNoTunnels) onNoTunnels ();
			return;
		}
		std::unordered_set<i2p::data::IdentHash> excluded;
		const auto storeTargetKind = lookup ? i2p::data::StoreTargetKind::EncryptedLeaseSet2
											: i2p::data::StoreTargetKind::LeaseSet2;
		auto floodfill = i2p::data::netdb.GetClosestFloodfill (dest, excluded, false, storeTargetKind);
		if (floodfill)
		{
			auto request = std::make_shared<LeaseSetRequest> (m_Service, run);
			if (lookup) request->blinded = *lookup;
			request->authSecret.swap (authSecret);
			if (requestComplete)
				request->requestComplete.push_back (
					{ std::move (requestComplete), std::move (onMeta), std::move (onNoTunnels), std::move (cancel) });
			else
				request->background = true;
			request->requestTime = i2p::util::GetMonotonicMilliseconds ();
			m_LeaseSetRequests.emplace (dest, request);
			if (!SendLeaseSetRequest (dest, floodfill, request))
			{
				LogPrint (eLogWarning, "Destination: LeaseSet request unavailable, trying another floodfill");
				request->excluded.insert (floodfill->GetIdentHash ());
				floodfill = i2p::data::netdb.GetClosestFloodfill (dest, request->excluded, false, storeTargetKind);
				if (!SendLeaseSetRequest (dest, floodfill, request))
				{
					LogPrint (eLogWarning, "Destination: LeaseSet request was not sent");
					m_LeaseSetRequests.erase (dest);
					request->Complete (nullptr);
				}
			}
		}
		else
		{
			LogPrint (eLogError, "Destination: Can't request LeaseSet, no floodfills found");
			if (requestComplete) requestComplete (nullptr);
		}
	}

	bool LeaseSetDestination::SendLeaseSetRequest (const i2p::data::IdentHash & dest,
		std::shared_ptr<const i2p::data::RouterInfo> nextFloodfill, std::shared_ptr<LeaseSetRequest> request)
	{
		// A failed first attempt may have excluded the last floodfill.
		if (!nextFloodfill || !request->run || request->run != ReplyKeyGeneration () || !request->PruneWaiters ())
			return false;
		// The reply path is a fresh inbound tunnel plus a throw-away ECIES
		// key/tag pair registered before the lookup leaves: the floodfill
		// answers through that tunnel to a destination-only garlic clove, so
		// the key must already exist or the reply is undecryptable. A dropped
		// outbound message (onDrop) retries with the next floodfill instead
		// of failing the request, and the timeout is re-armed from the real
		// tunnel latency so a slow path is not mistaken for a missing
		// LeaseSet.
		if (!request->replyTunnel || !request->replyTunnel->IsEstablished ())
			request->replyTunnel = m_Pool->GetNextInboundTunnel (
				nullptr, nextFloodfill->GetCompatibleTransports (false)); // outbound from floodfill
		if (!request->replyTunnel)
			LogPrint (eLogWarning, "Destination: Can't send LeaseSet request, no compatible inbound tunnels found");
		if (!request->outboundTunnel || !request->outboundTunnel->IsEstablished ())
			request->outboundTunnel = m_Pool->GetNextOutboundTunnel (
				nullptr, nextFloodfill->GetCompatibleTransports (true)); // inbound from floodfill
		if (!request->outboundTunnel)
			LogPrint (eLogWarning, "Destination: Can't send LeaseSet request, no compatible outbound tunnels found");

		request->missingTunnels = !request->replyTunnel || !request->outboundTunnel;
		if (!request->missingTunnels)
		{
			request->excluded.insert (nextFloodfill->GetIdentHash ());
			request->referralPeer.reset ();
			request->requestTimeoutTimer.cancel ();
			const auto attempt = ++request->attempt;

			uint8_t replyKey[32] {};
			uint64_t replyTag = 0;
			auto cleanseReplyKey = i2p::modern::ScopeExit ([&replyKey, &replyTag]
			{
				OPENSSL_cleanse (replyKey, sizeof (replyKey));
				OPENSSL_cleanse (&replyTag, sizeof (replyTag));
			});
			// Publish neither key nor tag if the provider cannot supply
			// fresh randomness. The caller completes the failed request.
			if (RAND_bytes (replyKey, sizeof (replyKey)) != 1
				|| RAND_bytes ((uint8_t *)&replyTag, sizeof (replyTag)) != 1)
			{
				LogPrint (eLogError, "Destination: Lookup randomness unavailable");
				return false;
			}
			auto lookup
				= CreateLeaseSetDatabaseLookupMsg (dest, request->excluded, request->replyTunnel, replyKey, replyTag);
			if (!lookup) return false;
			auto msg = WrapMessageForRouter (nextFloodfill, std::move (lookup));
			if (!msg) return false;
			std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
			std::weak_ptr<LeaseSetRequest> weakRequest = request;
			msg->onDrop = [weak, dest, weakRequest, attempt] ()
			{
				if (auto s = weak.lock ())
					boost::asio::post (s->GetService (),
						[weak, dest, weakRequest, attempt] ()
						{
							auto self = weak.lock ();
							auto current = weakRequest.lock ();
							if (self && self->IsCurrentLeaseSetAttempt (dest, current, attempt))
								self->SendNextLeaseSetRequest (dest, current);
						});
			};
			// Publish only after lookup and envelope construction.
			if (!AddECIESx25519Key (replyKey, replyTag, request->run)) return false;
			request->referralPeer = nextFloodfill->GetIdentHash ();
			request->outboundTunnel->SendTunnelDataMsgs ({ i2p::tunnel::TunnelMessageBlock {
				i2p::tunnel::eDeliveryTypeRouter, nextFloodfill->GetIdentHash (), 0, msg } });

			uint64_t requestLeaseSetTimeout = LEASESET_REQUEST_TIMEOUT;
			requestLeaseSetTimeout += request->replyTunnel->LatencyIsKnown ()
				? (uint64_t)(request->replyTunnel->GetMeanLatency ()) / 1000LL
				: request->replyTunnel->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
			requestLeaseSetTimeout += request->outboundTunnel->LatencyIsKnown ()
				? (uint64_t)(request->outboundTunnel->GetMeanLatency ()) / 1000LL
				: request->outboundTunnel->GetNumHops () * (uint64_t)(i2p::tunnel::HIGH_LATENCY_PER_HOP) / 1000LL;
			request->requestTimeoutTimer.expires_after (std::chrono::milliseconds (requestLeaseSetTimeout));
			request->requestTimeoutTimer.async_wait (
				[weak, dest, weakRequest, attempt] (const boost::system::error_code & ecode)
				{
					if (ecode == boost::asio::error::operation_aborted) return;
					auto self = weak.lock ();
					auto current = weakRequest.lock ();
					if (self && self->IsCurrentLeaseSetAttempt (dest, current, attempt))
						self->HandleRequestTimeoutTimer (ecode, dest);
				});
		}
		else
			return false;
		return true;
	}

	bool LeaseSetDestination::IsCurrentLeaseSetAttempt (
		const i2p::data::IdentHash & dest, const std::shared_ptr<LeaseSetRequest> & request, uint64_t attempt) const
	{
		// Both callbacks run on the destination service when inspecting the
		// registry. A reused key or rearmed timer cannot authorize old work.
		auto it = m_LeaseSetRequests.find (dest);
		return request && request->run && request->run == ReplyKeyGeneration ()
			&& it != m_LeaseSetRequests.end () && it->second == request && request->attempt == attempt;
	}

	void LeaseSetDestination::HandleRequestTimeoutTimer (
		const boost::system::error_code & ecode, const i2p::data::IdentHash & dest)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto it = m_LeaseSetRequests.find (dest);
			if (it != m_LeaseSetRequests.end ())
			{
				if (!it->second->PruneWaiters ())
				{
					RetireLookup (dest, it->second->run, false);
					return;
				}
				if (it->second->blinded && !it->second->blinded->IsCurrent (*this))
				{
					RetireLookup (dest, it->second->run, true);
					return;
				}
				bool done = false;
				bool remoteFailure = false;
				const auto ts = i2p::util::GetMonotonicMilliseconds ();
				if (ts - it->second->requestTime < MAX_LEASESET_REQUEST_TIMEOUT)
				{
					const auto storeTargetKind = it->second->blinded
						? i2p::data::StoreTargetKind::EncryptedLeaseSet2
						: i2p::data::StoreTargetKind::LeaseSet2;
					auto floodfill
						= i2p::data::netdb.GetClosestFloodfill (dest, it->second->excluded, false, storeTargetKind);
					if (floodfill)
					{
						// reset tunnels, because one them might fail
						it->second->outboundTunnel = nullptr;
						it->second->replyTunnel = nullptr;
						done = !SendLeaseSetRequest (dest, floodfill, it->second);
						// Failure to submit a retry is local, even after a timeout.
					}
					else
					{
						done = true;
						remoteFailure = it->second->attempt > 0 && !it->second->missingTunnels;
					}
				}
				else
				{
					LogPrint (eLogWarning, "Destination: LeaseSet lookup timed out after ",
						MAX_LEASESET_REQUEST_TIMEOUT, " milliseconds");
					done = true;
					remoteFailure = it->second->attempt > 0 && !it->second->missingTunnels;
				}

				if (done)
				{
					auto requestComplete = it->second;
					if (remoteFailure) m_NegativeCache.RecordFailure (dest, i2p::util::GetMonotonicMilliseconds ());
					m_LeaseSetRequests.erase (it);
					if (requestComplete) requestComplete->Complete (nullptr);
				}
			}
		}
	}

	void LeaseSetDestination::HandleCleanupTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			try
			{
				CleanupExpiredTags ();
				CleanupRemoteLeaseSets ();
				CleanupDestination ();
			}
			catch (const std::exception &)
			{
				LogPrint (eLogError, "Destination: Cleanup failed; rearming timer");
			}
			catch (...)
			{
				LogPrint (eLogError, "Destination: Cleanup failed; rearming timer");
			}
			m_CleanupTimer.expires_after (std::chrono::seconds (
				DESTINATION_CLEANUP_TIMEOUT + GetRng () () % DESTINATION_CLEANUP_TIMEOUT_VARIANCE));
			std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
			m_CleanupTimer.async_wait (
				[weak] (const boost::system::error_code & timerError)
				{
					if (auto self = weak.lock ()) self->HandleCleanupTimer (timerError);
				});
		}
	}

	void LeaseSetDestination::CleanupRemoteLeaseSets ()
	{
		m_NegativeCache.Prune (i2p::util::GetMonotonicMilliseconds ());
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		std::lock_guard<std::mutex> lock (m_RemoteLeaseSetsMutex);
		PurgeRemoteLeaseSetsLocked (ts);
		TrimRemoteLeaseSetsLocked ();
	}

	ClientDestination::ClientDestination (boost::asio::io_context & service, const i2p::data::PrivateKeys & keys,
		bool isPublic, const i2p::util::Mapping * params)
		: LeaseSetDestination (service, isPublic, params)
		, m_Keys (std::make_shared<KeyGeneration> (KeyGeneration { std::make_shared<i2p::data::PrivateKeys> (keys), { } }))
		, m_ServiceRecords (params)
		, m_PreferredCryptoType (0)
		, m_StreamingAckDelay (DEFAULT_INITIAL_ACK_DELAY)
		, m_StreamingOutboundSpeed (DEFAULT_MAX_OUTBOUND_SPEED)
		, m_StreamingInboundSpeed (DEFAULT_MAX_INBOUND_SPEED)
		, m_StreamingMaxConcurrentStreams (DEFAULT_MAX_CONCURRENT_STREAMS)
		, m_StreamingMaxConnsPerMinute (DEFAULT_MAX_CONNS_PER_MINUTE)
		, m_StreamingMaxConnsPerHour (DEFAULT_MAX_CONNS_PER_HOUR)
		, m_StreamingMaxConnsPerDay (DEFAULT_MAX_CONNS_PER_DAY)
		, m_StreamingMaxTotalConnsPerMinute (DEFAULT_MAX_TOTAL_CONNS_PER_MINUTE)
		, m_StreamingMaxTotalConnsPerHour (DEFAULT_MAX_TOTAL_CONNS_PER_HOUR)
		, m_StreamingMaxTotalConnsPerDay (DEFAULT_MAX_TOTAL_CONNS_PER_DAY)
		, m_StreamingMaxWindowSize (i2p::stream::MAX_WINDOW_SIZE)
		, m_StreamingMaxResends (i2p::stream::MAX_NUM_RESEND_ATTEMPTS)
		, m_StreamingConnectionThrottle (std::make_shared<i2p::stream::StreamingConnectionThrottle> ())
		, m_IsStreamingAnswerPings (DEFAULT_ANSWER_PINGS)
		, m_IsStreamingDontSign (DEFAULT_DONT_SIGN)
		, m_RefCounter (0)
		, m_LastPublishedTimestamp (0)
		, m_ReadyChecker (service)
	{
		if (GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
			throw std::invalid_argument ("MetaLeaseSet publication requires an I2CP producer");
		if (params)
		{
			// I2CP clients can sign their own record. A native publisher
			// needs the complete authorization list before generating keys.
			if (IsPerClientAuth () != static_cast<bool> (m_AuthKeys))
				throw std::invalid_argument ("Invalid LeaseSet client authorization list");
			ApplyStreamingAdmissionOptions (*params, false);
		}
		if (!m_ServiceRecords.Empty () && GetLeaseSetType () != i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2
			&& GetLeaseSetType () != i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
			throw std::invalid_argument ("Service records require a standard or encrypted LeaseSet2");
		if (params && params->Contains (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE))
		{
			auto limit = i2p::stream::ParseStreamingMessageSize ((*params)[I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE]);
			if (!limit) throw std::invalid_argument ("Invalid Streaming payload ceiling");
			m_StreamingMessageSize = *limit;
		}
		if (keys.IsOfflineSignature () && GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_LEASESET)
			SetLeaseSetType (
				i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2); // offline keys can be published with LS2 only

		// extract encryption type params for LS2
		std::set<i2p::data::CryptoKeyType> encryptionKeyTypes;
		bool encryptionTypesSpecified = false;
		// Parsed once so the policy is testable without constructing a
		// destination (see ParseLeaseSetEncryptionTypes()).
		LeaseSetEncryptionTypes encTypeConfig = ParseLeaseSetEncryptionTypes (
			params ? std::string_view ((*params)[I2CP_PARAM_LEASESET_ENCRYPTION_TYPE]) : std::string_view ());
		encryptionTypesSpecified = encTypeConfig.specified;
		m_PreferredCryptoType = encTypeConfig.preferred;
		encryptionKeyTypes = std::move (encTypeConfig.types);
		// If no encryption type was specified use the provider defaults. An
		// explicitly configured list that is malformed or wholly unsupported
		// must fail closed instead of silently publishing a weaker set.
		if (encryptionKeyTypes.empty ())
		{
			if (encryptionTypesSpecified)
			{
				if (encTypeConfig.valid)
					LogPrint (eLogError, "Destination: no configured leaseSetEncType is supported by this provider");
				else
					LogPrint (eLogError,
						"Destination: invalid leaseSetEncType configuration; no LeaseSet2 encryption key will be "
						"installed");
			}
			else
			{
				encryptionKeyTypes.insert ({ GetIdentity ()->GetCryptoKeyType (),
#if OPENSSL_PQ
					i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD,
#endif
					i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD });
#if OPENSSL_PQ
				m_PreferredCryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_MLKEM768_X25519_AEAD;
#else
				m_PreferredCryptoType = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
#endif
			}
		}

		auto initial = std::make_shared<KeyGeneration> (*m_Keys.Load ());
		for (auto & it : encryptionKeyTypes)
		{
			// Hybrid encryption types are LeaseSet keys, not identity types.
			// Re-check at creation time in case the provider changed between
			// parsing and key generation.
			if (!i2p::data::IsSelectableLS2EncryptionKeyType (it)) continue;
			auto encryptionKey = std::make_shared<i2p::crypto::LocalEncryptionKey> (it);
			if (!(IsPublic () ? PersistTemporaryKeys (*encryptionKey) : encryptionKey->GenerateKeys ()))
			{
				// Never install (and therefore publish) a zeroed key section.
				LogPrint (eLogError, "Destination: could not load or generate LeaseSet encryption key type ", (int)it);
				continue;
			}
			encryptionKey->CreateDecryptor ();
			if (!encryptionKey->decryptor)
			{
				// A destination can only advertise a key it can actually use.
				LogPrint (eLogError, "Destination: no decryptor for LeaseSet2 encryption key type ", (int)it);
				continue;
			}
			if (it > i2p::data::CRYPTO_KEY_TYPE_ELGAMAL && GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_LEASESET)
				SetLeaseSetType (i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2); // Only DSA can use LeaseSet1
			initial->sections.emplace (it, std::move (encryptionKey));
		}
		// The preferred type must name a key that was actually installed. A
		// provider without ML-KEM-768 falls back to the strongest available
		// key instead of selecting a type with no local private key.
		if (m_PreferredCryptoType && !initial->sections.contains (m_PreferredCryptoType))
			m_PreferredCryptoType = initial->sections.empty () ? 0 : initial->sections.rbegin ()->first;
		m_Keys.Store (std::move (initial));

		if (IsPublic ()) LogPrint (eLogInfo, "Destination: Local destination created");

		try
		{
			if (params)
			{
				// extract streaming params
				params->Get (I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY, m_StreamingAckDelay);
				// The estimate also seeds an unsigned interval. Keep the
				// first ACK within the initial retransmission deadline.
				m_StreamingAckDelay = m_StreamingAckDelay < 0 ? DEFAULT_INITIAL_ACK_DELAY
					: std::min (m_StreamingAckDelay, i2p::stream::INITIAL_RTO);
				// Zero disables pacing. Invalid rates use the configured
				// default before either stream computes an interval.
				params->Get (I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED, m_StreamingOutboundSpeed);
				if (m_StreamingOutboundSpeed < 0 || m_StreamingOutboundSpeed > DEFAULT_MAX_OUTBOUND_SPEED)
					m_StreamingOutboundSpeed = DEFAULT_MAX_OUTBOUND_SPEED;
				params->Get (I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED, m_StreamingInboundSpeed);
				if (m_StreamingInboundSpeed < 0 || m_StreamingInboundSpeed > DEFAULT_MAX_INBOUND_SPEED)
					m_StreamingInboundSpeed = DEFAULT_MAX_INBOUND_SPEED;
				params->Get (I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS, m_StreamingMaxConcurrentStreams);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, m_StreamingMaxConnsPerMinute);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_HOUR, m_StreamingMaxConnsPerHour);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_DAY, m_StreamingMaxConnsPerDay);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_MINUTE, m_StreamingMaxTotalConnsPerMinute);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_HOUR, m_StreamingMaxTotalConnsPerHour);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_DAY, m_StreamingMaxTotalConnsPerDay);
				if (params->Get (I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, m_StreamingMaxWindowSize))
					m_StreamingMaxWindowSize = std::clamp (m_StreamingMaxWindowSize,
						i2p::stream::MIN_WINDOW_SIZE, i2p::stream::MAX_WINDOW_SIZE);
				params->Get (I2CP_PARAM_STREAMING_ANSWER_PINGS, m_IsStreamingAnswerPings);
				params->Get ("i2p.streaming.shareEstimates", m_ShareEstimates);
				params->Get (I2CP_PARAM_STREAMING_DONT_SIGN, m_IsStreamingDontSign);
				params->Get (I2CP_PARAM_STREAMING_MAX_RESENDS, m_StreamingMaxResends);
				m_StreamingMaxResends = std::max (0, m_StreamingMaxResends);
			}
		}
		catch (const std::exception &)
		{
			LogPrint (eLogCritical, "Destination: Unable to parse client parameters");
		}
	}

	ClientDestination::~ClientDestination () { }

	bool ClientDestination::Reconfigure (const i2p::util::Mapping & i2cpOpts)
	{
		if (!LeaseSetDestination::Reconfigure (i2cpOpts)) return false;
		ApplyStreamingAdmissionOptions (i2cpOpts, true);
		return true;
	}

	std::shared_ptr<const i2p::stream::StreamingAccessPolicy> ClientDestination::GetStreamingAccessPolicy () const
	{
		std::lock_guard<std::mutex> lock (m_StreamingPolicyMutex);
		return m_StreamingAccessPolicy;
	}

	i2p::stream::StreamingRejectionPolicy ClientDestination::GetStreamingRejectionPolicy () const
	{
		std::lock_guard<std::mutex> lock (m_StreamingPolicyMutex);
		return m_StreamingRejectionPolicy;
	}

	std::pair<std::shared_ptr<const i2p::stream::StreamingAccessPolicy>, i2p::stream::StreamingRejectionPolicy>
	ClientDestination::GetStreamingAdmissionPolicy () const
	{
		std::lock_guard<std::mutex> lock (m_StreamingPolicyMutex);
		return { m_StreamingAccessPolicy, m_StreamingRejectionPolicy };
	}

	void ClientDestination::ApplyStreamingAdmissionOptions (const i2p::util::Mapping & params, bool reconfigure)
	{
		std::lock_guard updateLock (m_StreamingPolicyUpdateMutex);
		bool accessEnabled = false, blacklistEnabled = false;
		std::string accessList;
		i2p::stream::StreamingRejectionPolicy rejection;
		if (reconfigure)
		{
			std::lock_guard<std::mutex> lock (m_StreamingPolicyMutex);
			accessEnabled = m_StreamingAccessListEnabled;
			blacklistEnabled = m_StreamingBlackListEnabled;
			accessList = m_StreamingAccessList;
			rejection = m_StreamingRejectionPolicy;
		}
		else
		{
			rejection.action = i2p::stream::StreamAdmission::eReset;
			rejection.actionConfigured = false;
		}
		bool accessChanged = false, rejectionChanged = false;
		auto readBool = [&] (const char * key, bool & target)
		{
			if (!params.Contains (key)) return;
			// ValidAccessOptions runs before either entry point mutates state.
			if (!params.Get (key, target)) throw std::invalid_argument ("Invalid Streaming access control");
			accessChanged = true;
		};
		readBool (I2CP_PARAM_ENABLE_ACCESS_LIST, accessEnabled);
		readBool (I2CP_PARAM_ENABLE_BLACKLIST, blacklistEnabled);
		if (params.Contains (I2CP_PARAM_ACCESS_LIST))
		{
			accessList.assign (params[I2CP_PARAM_ACCESS_LIST]);
			accessChanged = true;
		}
		if (params.Contains (I2CP_PARAM_STREAMING_LIMIT_ACTION))
		{
			i2p::stream::StreamingRejectionPolicy parsed;
			if (!i2p::stream::ParseStreamingLimitAction (params[I2CP_PARAM_STREAMING_LIMIT_ACTION], parsed))
			{
				LogPrint (eLogWarning, "Destination: invalid i2p.streaming.limitAction; using reset");
				parsed = i2p::stream::StreamingRejectionPolicy { };
				parsed.action = i2p::stream::StreamAdmission::eReset;
				parsed.actionConfigured = true;
			}
			rejection = std::move (parsed);
			rejectionChanged = true;
		}
		std::shared_ptr<const i2p::stream::StreamingAccessPolicy> policy;
		if (accessChanged)
		{
			policy = std::make_shared<i2p::stream::StreamingAccessPolicy> (
				i2p::stream::ParseStreamingAccessPolicy (accessEnabled, blacklistEnabled, accessList));
			if (policy->invalidEntries)
				LogPrint (eLogWarning, "Destination: ignored ", policy->invalidEntries,
					" invalid streaming peer-list entries");
			if (policy->oversized)
				LogPrint (eLogWarning, "Destination: streaming peer-list exceeds bounds; access denied");
		}
		std::shared_ptr<const i2p::stream::StreamingAccessPolicy> accessCopy;
		i2p::stream::StreamingRejectionPolicy rejectionCopy;
		{
			std::lock_guard<std::mutex> lock (m_StreamingPolicyMutex);
			if (accessChanged)
			{
				m_StreamingAccessListEnabled = accessEnabled;
				m_StreamingBlackListEnabled = blacklistEnabled;
				m_StreamingAccessList = std::move (accessList);
				m_StreamingAccessPolicy = std::move (policy);
			}
			if (rejectionChanged) m_StreamingRejectionPolicy = std::move (rejection);
			accessCopy = m_StreamingAccessPolicy;
			rejectionCopy = m_StreamingRejectionPolicy;
		}
		if (accessChanged || rejectionChanged) PropagateStreamingAdmissionPolicy (accessCopy, rejectionCopy);
	}

	void ClientDestination::PropagateStreamingAdmissionPolicy (
		const std::shared_ptr<const i2p::stream::StreamingAccessPolicy> & accessPolicy,
		const i2p::stream::StreamingRejectionPolicy & rejectionPolicy)
	{
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> targets;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) targets.push_back (m_StreamingDestination);
			for (const auto & item : m_StreamingDestinationsByPorts) targets.push_back (item.second);
		}
		for (auto & target : targets)
		{
			target->SetAccessPolicy (accessPolicy);
			target->SetDestinationRejectionPolicy (rejectionPolicy);
		}
	}

	void ClientDestination::Start ()
	{
		// Idempotent: a second Start() on a running destination must not
		// re-create m_StreamingDestination (orphaning the live one) nor
		// re-arm leaseset/pool. A listener that was registered before
		// Start still needs the LeaseSet service and its own Start, so
		// presence of the default listener is not the started flag.
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> targets;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingStarted) return;
			m_StreamingStarted = true;
			if (!m_StreamingDestination)
				m_StreamingDestination = std::make_shared<i2p::stream::StreamingDestination> (GetSharedFromThis ());
			m_StreamingStopped = false;
			targets.push_back (m_StreamingDestination);
			for (auto & it : m_StreamingDestinationsByPorts) targets.push_back (it.second);
		}
		try
		{
			LeaseSetDestination::Start ();
			for (auto & it : targets) it->Start ();
		}
		catch (...)
		{
			// Restore the LeaseSet service without calling Stop() on the
			// streaming destinations: StopInternal() clears any acceptor
			// registered before Start(), losing a caller-owned listener.
			// StartInternal() is idempotent, so a retry resumes any target
			// that already started; an explicit caller Stop() still retires
			// every listener.
			try
			{
				LeaseSetDestination::Stop ();
			}
			catch (...)
			{
			}
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			m_StreamingStarted = false;
			m_StreamingStopped = false;
			throw;
		}
	}

	void ClientDestination::Stop ()
	{
		// Close admission synchronously. An already posted stop must not
		// tear down a successor if this executor restarts after the wait.
		SessionRun run;
		{
			std::lock_guard refs (m_ServiceRefsMutex);
			run = GetSessionRun ();
			m_IsStopped.store (true, std::memory_order_release);
			m_Suspension.reset ();
		}
		// Stop may be called from any thread, while the service thread is
		// still inside handlers of this destination, so the teardown goes
		// there. A stopped service would never run it, in that case there is
		// nobody left to race with and it is done right here
		auto & service = GetService ();
		if (!service.stopped () && !service.get_executor ().running_in_this_thread ())
		{
			// the promise is shared because the wait below is bounded: a service
			// stopped right after the check would never run the handler, and a
			// stack promise would be gone by then
			auto done = std::make_shared<std::promise<void>> ();
			auto future = done->get_future ();
			std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
			boost::asio::post (service,
				[weak, run, done] ()
				{
					if (auto self = weak.lock (); self && self->GetSessionRun () == run) self->StopInternal ();
					done->set_value ();
				});
			if (future.wait_for (std::chrono::seconds (STOP_ON_SERVICE_TIMEOUT)) == std::future_status::ready) return;
			LogPrint (
				eLogError, "Destination: Service didn't stop the destination in ", STOP_ON_SERVICE_TIMEOUT, " seconds");
			return;
		}
		StopInternal ();
	}

	void ClientDestination::StopInternal ()
	{
		{
			std::lock_guard refs (m_ServiceRefsMutex);
			m_IsStopped.store (true, std::memory_order_release);
			m_Suspension.reset ();
		}
		LogPrint (eLogDebug, "Destination: Stopping destination");
		m_ReadyChecker.cancel ();
		LogPrint (eLogDebug, "Destination: -> Stopping Streaming Destination");
		decltype (m_StreamingDestination) primary;
		decltype (m_StreamingDestinationsByPorts) ports;
		decltype (m_DatagramDestination) datagrams;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) m_StreamingDestination->Retire ();
			for (const auto & it : m_StreamingDestinationsByPorts) it.second->Retire ();
			// Detach all registrations together without allocating a second
			// container after retirement has begun.
			primary.swap (m_StreamingDestination);
			ports.swap (m_StreamingDestinationsByPorts);
			datagrams.swap (m_DatagramDestination);
			m_StreamingStarted = false;
			m_StreamingStopped = true;
		}
		// A client can still own the datagram object after this map
		// swap. Retire its waits before stream callbacks can reenter.
		if (datagrams) datagrams->Stop ();
		if (primary) primary->Stop ();
		for (const auto & it : ports) it.second->Stop ();
		LeaseSetDestination::Stop ();
		{
			std::lock_guard refs (m_ServiceRefsMutex);
			m_RetiringIdle = false;
			m_RestoreAfterRetirement = false;
			if (IsIdling ()) RestoreSharedDemandLocked ();
		}
		LogPrint (eLogDebug, "Destination: -> Stopping done");
	}

	void LeaseSetDestination::ScheduleSessionResponseTimer (
		std::shared_ptr<i2p::garlic::ECIESX25519AEADRatchetSession> session)
	{
		const auto run = m_PublicationRun.Load ();
		if (!session || !run || m_IsStopped.load () || IsIdling () || !session->ArmResponseTimer ()) return;
		// Transfer the arm to the pending operation. An allocation failure,
		// a canceled wait and an undelivered handler must all release it.
		auto rollback = i2p::modern::ScopeExit ([&session] { session->DisarmResponseTimer (); });
		struct ResponseWait
		{
			explicit ResponseWait (boost::asio::io_context & service): timer (service) { }
			~ResponseWait ()
			{
				if (pending) pending->DisarmResponseTimer ();
			}
			boost::asio::steady_timer timer;
			std::shared_ptr<i2p::garlic::ECIESX25519AEADRatchetSession> pending;
		};
		auto wait = std::make_shared<ResponseWait> (GetService ());
		wait->pending = session;
		rollback.dismiss ();
		wait->timer.expires_after (std::chrono::milliseconds (CLIENT_RATCHETS_RESPONSE_TIMEOUT));
		wait->timer.async_wait (
			[weak = weak_from_this (), wait, run] (const boost::system::error_code & ecode)
			{
				const auto current = std::exchange (wait->pending, nullptr);
				current->DisarmResponseTimer ();
				if (ecode || current->IsTerminated () || !current->IsResponseRequired ()) return;
				const auto self = weak.lock ();
				const auto active = [&]
				{
					return self && run == self->m_PublicationRun.Load () && !self->m_IsStopped.load () && !self->IsIdling ();
				};
				if (!active ()) return;
				const auto peer = current->GetDestinationIdentity ();
				if (!peer || current->GetOwner () != self.get ()) return;
				const auto pool = self->GetTunnelPool ();
				if (!pool) return;
				// A delayed reply has no authority to initiate a new public
				// lookup. Pin the exact signed publication for the wrap.
				const auto cached = [&] () -> std::shared_ptr<const i2p::data::LeaseSet>
				{
					return self->FindLeaseSet (*peer, false, false);
				};
				const auto ls = cached ();
				const auto key = current->GetRemoteStaticKeyIdentity ();
				if (!ls || !ls->IsValid () || ls->IsExpired () || !ls->GetIdentity () || ls->GetIdentHash () != *peer
					|| !ls->IsEncryptionKey (key.keyType, key.publicKey.data ()))
					return;
				const auto leases = ls->GetNonExpiredLeases (false);
				if (leases.empty ()) return;
				const auto lease = leases[self->GetRng () () % leases.size ()];
				const auto tunnel = pool->GetNextOutboundTunnel ();
				if (!tunnel || !tunnel->IsEstablished () || !current->IsResponseRequired ()) return;
				auto garlic = current->WrapSingleMessage (nullptr);
				if (!garlic || !active () || current->IsTerminated () || current->GetOwner () != self.get ()
					|| !current->MatchesRemoteStaticKey (key) || ls != cached () || !ls->ContainsLease (*lease)
					|| !tunnel->IsEstablished ())
					return;
				self->SendRatchetResponse (std::move (garlic), tunnel, lease);
			});
	}

	void LeaseSetDestination::SendRatchetResponse (std::shared_ptr<I2NPMessage> garlic,
		std::shared_ptr<i2p::tunnel::OutboundTunnel> tunnel, std::shared_ptr<const i2p::data::Lease> lease)
	{
		tunnel->SendTunnelDataMsgTo (lease->tunnelGateway, lease->tunnelID, garlic);
	}

	void ClientDestination::RestoreSharedDemandLocked ()
	{
		m_Suspension.reset ();
		if (m_RetiringIdle)
		{
			// A teardown callback can itself acquire or release a service.
			// Do not expose old sessions to that caller or wait on it.
			m_RestoreAfterRetirement = true;
			return;
		}
		if (auto pool = GetTunnelPool ()) pool->SetDemand (i2p::tunnel::PoolDemand::Active);
		SetIsIdling (false);
	}

	std::optional<ClientDestination::IdleReplacement> ClientDestination::PrepareIdleReplacement (
		const SuspensionPtr & suspension)
	{
		const auto run = GetSessionRun ();
		if (!suspension || !run || m_IsStopped.load () || GetService ().stopped ()
			|| !GetService ().get_executor ().running_in_this_thread ())
			return std::nullopt;
		{
			std::lock_guard refs (m_ServiceRefsMutex);
			if (suspension != m_Suspension || m_RetiringIdle || m_RefCounter != 1) return std::nullopt;
		}
		auto previous = m_Keys.Load ();
		if (IsPublic () || !IsIdling () || !previous || !previous->signing || previous->sections.empty ()
			|| previous->signing->IsOfflineSignature ())
			return std::nullopt;
		auto streaming = GetDefaultStreamingDestination ();
		if (!streaming || streaming->IsAcceptorSet ()) return std::nullopt;
		const auto identity = previous->signing->GetPublic ();
		if (!identity || !identity->IsValid ()) return std::nullopt;
		auto next = std::make_shared<KeyGeneration> ();
		next->signing = std::make_shared<i2p::data::PrivateKeys> (i2p::data::PrivateKeys::CreateRandomKeys (
			identity->GetSigningKeyType (), identity->GetCryptoKeyType (), true));
		const auto publicKey = next->signing->GetPublic ();
		if (!publicKey || !publicKey->IsValid () || identity->GetSigningKeyType () != publicKey->GetSigningKeyType ()
			|| identity->GetCryptoKeyType () != publicKey->GetCryptoKeyType ()
			|| identity->GetIdentHash () == publicKey->GetIdentHash ())
			return std::nullopt;
		// Prove the exact signer that will be published, including any
		// provider state rebuilt while copying the newly generated keys.
		const auto & hash = publicKey->GetIdentHash ();
		std::vector<uint8_t> proof (next->signing->GetSignatureLen ());
		if (proof.empty () || !next->signing->SignVerified ({ hash.data (), i2p::data::IdentHash::len }, proof))
			return std::nullopt;
		for (const auto & entry : previous->sections)
		{
			if (!entry.second || !i2p::data::IsSelectableLS2EncryptionKeyType (entry.first)) return std::nullopt;
			auto key = std::make_shared<i2p::crypto::LocalEncryptionKey> (entry.first);
			if (!key->GenerateKeys ()) return std::nullopt;
			key->CreateDecryptor ();
			if (!key->decryptor || key->pub.empty () || key->pub == entry.second->pub) return std::nullopt;
			next->sections.emplace (entry.first, std::move (key));
		}
		// Prepare an independent stream registry. A delayed callback that
		// still has the old streaming object must never see it restart.
		auto nextStreaming
			= std::make_shared<i2p::stream::StreamingDestination> (GetSharedFromThis (), 0, streaming->m_Gzip);
		nextStreaming->Start ();
		return IdleReplacement { std::move (previous), std::move (next), suspension, run,
			std::make_shared<PublicationRun> (), std::make_shared<IncomingGarlicQueue::Run> (),
			std::move (streaming), std::move (nextStreaming) };
	}

	bool ClientDestination::CommitIdleReplacement (const IdleReplacement & replacement)
	{
		// The registry lock precedes references, stream registration,
		// publication and the signed record. Never invoke a callback here.
		std::lock_guard refs (m_ServiceRefsMutex);
		if (m_RefCounter != 1 || !IsIdling () || IsPublic () || m_IsStopped.load () || GetService ().stopped ()
			|| m_RetiringIdle || !m_Suspension || replacement.suspension != m_Suspension)
			return false;
		std::lock_guard streams (m_StreamingDestinationsMutex);
		if (m_StreamingStopped || !m_StreamingDestination || m_StreamingDestination != replacement.streaming
			|| !replacement.nextStreaming || !replacement.incoming || !m_StreamingDestinationsByPorts.empty ())
			return false;
		// A policy update between staging and publication may already
		// have propagated to the old registration. Copy it before commit.
		replacement.nextStreaming->ApplyOwnerPolicy ();
		std::lock_guard admission (m_StreamingDestination->m_AcceptorMutex);
		if (!m_StreamingDestination->CanAdmit () || m_StreamingDestination->m_Acceptor
			|| !m_StreamingDestination->m_ArmedAcceptors.empty ())
			return false;
		std::lock_guard publish (m_PublishMutex);
		if (!replacement.run || replacement.run != GetSessionRun () || !replacement.nextRun) return false;
		std::lock_guard record (m_LeaseSetMutex);
		auto expected = replacement.previous;
		if (!m_Keys.CompareExchangeStrong (expected, replacement.next)) return false;
		m_RetiringIdle = true;
		m_StreamingDestination->Retire ();
		m_StreamingDestination = replacement.nextStreaming;
		m_PublicationRun.Store (replacement.nextRun);
		m_LeaseSet.reset ();
		m_SignedUntil = 0;
		m_LastPublishedTimestamp = 0;
		return true;
	}

	void ClientDestination::RetireIdleSessions (const IdleReplacement & replacement)
	{
		// Detach the old work before any callbacks can stop or restart
		// this destination. A queued retry checks the exact request object.
		decltype (m_LeaseSetRequests) pending;
		pending.swap (m_LeaseSetRequests);
		auto finishLookups = [&pending]
		{
			for (auto & entry : pending)
			{
				try
				{
					entry.second->requestTimeoutTimer.cancel ();
				}
				catch (const boost::system::system_error &)
				{
					// Removal from the request map already revoked the wait.
				}
				entry.second->Complete (nullptr);
			}
		};
		{
			// A teardown exception leaves demand suspended until Stop, but
			// every detached lookup must still receive its terminal outcome.
			auto finish = i2p::modern::ScopeExit (finishLookups);
			m_IncomingMsgsQueue.Stop ();
			if (auto pool = GetTunnelPool ()) pool->DetachTunnels ();
			CleanUp ();
			m_IncomingMsgsQueue.Start (replacement.incoming);
			replacement.streaming->Stop ();
		}
		std::lock_guard refs (m_ServiceRefsMutex);
		if (replacement.nextRun != GetSessionRun ()) return;
		m_RetiringIdle = false;
		if (std::exchange (m_RestoreAfterRetirement, false)) RestoreSharedDemandLocked ();
	}

	bool ClientDestination::UpdateOfflineSignature (const i2p::data::PrivateKeys & keys)
	{
		return ApplyOfflineSignature (keys, false);
	}

	bool ClientDestination::AcceptSharedKeys (const i2p::data::PrivateKeys & keys)
	{
		return ApplyOfflineSignature (keys, true);
	}

	bool ClientDestination::ApplyOfflineSignature (const i2p::data::PrivateKeys & keys, bool shared)
	{
		auto run = m_PublicationRun.Load ();
		if (!run || m_IsStopped.load ()) return false;
		auto current = m_Keys.Load ();
		if (shared)
		{
			// Check the authority used by the final compare-exchange. Only a
			// configured file renewal may replace the outer delegation.
			if (!current || !current->signing || !current->signing->GetPublic () || !keys.GetPublic ()
				|| current->signing->GetPublic ()->GetIdentHash () != keys.GetPublic ()->GetIdentHash ())
				return false;
			const bool renew = keys.IsOfflineSignature ()
				&& keys.GetOfflineSignature () != current->signing->GetOfflineSignature ();
			const auto & supplied = keys.GetB33OfflineKeys ();
			const auto & active = current->signing->GetB33OfflineKeys ();
			if ((supplied.GetLen () || renew) && (supplied.GetLen () != active.GetLen ()
					|| (supplied.GetLen () && CRYPTO_memcmp (active.GetBuffer (), supplied.GetBuffer (), supplied.GetLen ()))))
				return false;
			if (!renew) return m_Keys.Load () == current && m_PublicationRun.Load () == run && !m_IsStopped.load ();
		}
		if (!keys.IsOfflineSignature ()) return false;
		auto successor = current->signing->RenewOffline (keys, i2p::util::GetSecondsSinceEpoch ());
		if (!successor) return false;
		if (IsEncryptedLeaseSet ())
		{
			// A valid inner signature cannot authorize the blinded
			// outer layer. Prove today's signer before replacing it.
			char date[9];
			i2p::util::GetDateString (i2p::util::GetSecondsSinceEpoch (), date);
			i2p::data::OfflinePrivateKeys daily (*successor, date);
			if (!daily.IsOfflineSignature ()) return false;
			std::vector<uint8_t> proof (daily.GetSignatureLen ());
			if (!daily.SignVerified (daily.GetOfflineSignature ().view (), proof)) return false;
		}
		std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
		std::weak_ptr<const i2p::data::PrivateKeys> authority = successor;
		auto next = std::make_shared<KeyGeneration> (*current);
		next->signing = std::move (successor);
		// Arm the rebuild before publication. Its callback waits for
		// commit under this same gate. A failed enqueue, stopped run
		// or stale read cannot replace the last usable signer.
		std::lock_guard lock (m_PublishMutex);
		if (m_IsStopped.load () || m_PublicationRun.Load () != run
			|| next->signing->OfflineExpiration () <= i2p::util::GetSecondsSinceEpoch ())
			return false;
		boost::asio::post (GetService (),
			[weak, run, authority]
			{
				auto self = weak.lock ();
				if (!self) return;
				{
					std::lock_guard gate (self->m_PublishMutex);
					if (run != self->m_PublicationRun.Load () || authority.lock () != self->GetPrivateKeysSnapshot ())
						return;
				}
				self->UpdateLeaseSet ();
			});
		std::lock_guard record (m_LeaseSetMutex);
		return m_Keys.CompareExchangeStrong (current, std::move (next));
	}

	void ClientDestination::HandleDataMessage (
		const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		if (len < 14) // 4-byte length prefix, then fromPort/toPort/protocol read at offsets up to 9 past it
		{
			if (g_CloveParseDrops.Record ()) LogPrint (eLogWarning, "Destination: Data message is too short ", len);
			return;
		}
		uint32_t length = bufbe32toh (buf);
		// Java DataMessage.readMessage() requires the declared length to be
		// the whole payload: trailing bytes would otherwise be silently
		// ignored by every protocol handler below.
		if (!IsValidDataMessageLength (length, len))
		{
			if (g_CloveParseDrops.Record ())
				LogPrint (eLogError, "Destination: Data message length ", length, " does not match payload ", len - 4);
			return;
		}
		buf += 4;
		// we assume I2CP payload
		uint16_t fromPort = bufbe16toh (buf + 4), // source
			toPort = bufbe16toh (buf + 6); // destination
		switch (buf[9])
		{
		case PROTOCOL_TYPE_STREAMING:
		{
			// A SAM session can replace the listener between consecutive
			// packets on the same port. Never cache the previous dispatch.
			if (auto target = GetIncomingStreamingDestination (toPort))
				target->HandleDataMessagePayload (fromPort, toPort, buf, length, from);
			else
				LogPrint (eLogError, "Destination: Missing streaming destination");
		}
		break;
		case PROTOCOL_TYPE_DATAGRAM:
		case PROTOCOL_TYPE_RAW:
		case PROTOCOL_TYPE_DATAGRAM2:
		case PROTOCOL_TYPE_DATAGRAM3:
		// A SAM RAW session may register any I2CP protocol number; unknown
		// protocols are dispatched to its raw receiver instead of being
		// dropped.
		default:
			// datagram protocol
			if (const auto datagrams = GetDatagramDestination ())
				datagrams->HandleDataMessagePayload (fromPort, toPort, buf, length, buf[9], from);
			else
				LogPrint (eLogError, "Destination: Missing datagram destination");
			break;
		}
	}

	bool ClientDestination::DeliverLocalI2CPPayload (const uint8_t * payload, size_t len)
	{
		if ((!payload && len) || len < 10 || len > i2p::I2NP_MAX_MESSAGE_SIZE - 4) return false;
		const auto run = GetSessionRun ();
		if (!IsCurrentSession (run) || GetService ().stopped ()) return false;
		const uint16_t toPort = bufbe16toh (payload + 6);
		const uint8_t protocol = payload[9];
		if (protocol == PROTOCOL_TYPE_STREAMING)
		{
			if (!GetIncomingStreamingDestination (toPort)) return false;
		}
		else if (!GetDatagramDestination ())
			return false;
		try
		{
			if (GetService ().get_executor ().running_in_this_thread ())
			{
				std::vector<uint8_t> framed (4 + len);
				htobe32buf (framed.data (), static_cast<uint32_t> (len));
				memcpy (framed.data () + 4, payload, len);
				HandleDataMessage (framed.data (), framed.size (), nullptr);
				return true;
			}
			std::vector<uint8_t> copy (payload, payload + len);
			std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
			boost::asio::post (GetService (),
				[weak, run, data = std::move (copy)] () mutable
				{
					auto self = weak.lock ();
					if (!self || !self->IsCurrentSession (run)) return;
					std::vector<uint8_t> framed (4 + data.size ());
					htobe32buf (framed.data (), static_cast<uint32_t> (data.size ()));
					memcpy (framed.data () + 4, data.data (), data.size ());
					self->HandleDataMessage (framed.data (), framed.size (), nullptr);
				});
			return true;
		}
		catch (...)
		{
			return false;
		}
	}

	LeaseSetDestination::RequestComplete ClientDestination::BindStreamRequest (
		const SessionRun & run, StreamRequestComplete complete, uint16_t port, std::stop_token cancel)
	{
		std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
		return [weak, run, complete = std::move (complete), port, cancel = std::move (cancel)]
			(std::shared_ptr<i2p::data::LeaseSet> remote)
		{
			if (cancel.stop_requested ()) return;
			auto owner = weak.lock ();
			if (owner && owner->IsCurrentSession (run) && remote && !remote->IsIncompatibleCrypto ())
				complete (owner->CreateStream (std::move (remote), port));
			else
				complete (nullptr);
		};
	}

	void ClientDestination::CreateStream (
		StreamRequestComplete streamRequestComplete, const i2p::data::IdentHash & dest, uint16_t port)
	{
		CreateStream (std::move (streamRequestComplete), dest, port, { });
	}

	void ClientDestination::CreateStream (StreamRequestComplete streamRequestComplete,
		const i2p::data::IdentHash & dest, uint16_t port, std::stop_token cancel)
	{
		if (cancel.stop_requested ()) return;
		if (!streamRequestComplete)
		{
			LogPrint (eLogError, "Destination: Request callback is not specified in CreateStream");
			return;
		}
		const auto run = GetSessionRun ();
		if (!IsCurrentSession (run) || GetService ().stopped ())
		{
			streamRequestComplete (nullptr);
			return;
		}
		auto complete = BindStreamRequest (run, std::move (streamRequestComplete), port, cancel);
		auto leaseSet = FindLeaseSet (dest);
		if (leaseSet)
		{
			// Even a cached result must return through the original run on
			// the destination executor.
			boost::asio::post (GetService (),
				[complete = std::move (complete), check = BindDestinationReply (dest), leaseSet]
				{ complete (check (leaseSet) ? leaseSet : nullptr); });
		}
		else
			RequestDestination (dest, std::move (complete), std::move (cancel));
	}

	void ClientDestination::CreateStream (StreamRequestComplete streamRequestComplete,
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port)
	{
		CreateStream (std::move (streamRequestComplete), std::move (dest), port, { });
	}

	void ClientDestination::CreateStream (StreamRequestComplete streamRequestComplete,
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port, std::stop_token cancel)
	{
		if (cancel.stop_requested ()) return;
		if (!streamRequestComplete)
		{
			LogPrint (eLogError, "Destination: Request callback is not specified in CreateStream");
			return;
		}
		const auto run = GetSessionRun ();
		if (!dest || !IsCurrentSession (run) || GetService ().stopped ())
		{
			streamRequestComplete (nullptr);
			return;
		}
		auto complete = BindStreamRequest (run, std::move (streamRequestComplete), port, cancel);
		const auto lookup = PrepareBlindedLookup (std::move (dest));
		RequestBlindedLeaseSet (lookup, std::move (complete), nullptr, 0, nullptr, std::move (cancel));
	}

	namespace
	{
		// Heap-owned completion state for the legacy synchronous stream API.
		// The wait is sliced so a stopped executor or a bounded deadline can
		// never leave the caller blocked forever. Each caller retires
		// its own wait without canceling a shared destination lookup.
		class StreamRequestWait
		{
		public:
			StreamRequestWait (boost::asio::io_context & service, std::chrono::steady_clock::time_point deadline)
				: m_Service (service)
				, m_Deadline (deadline)
			{
			}
			void notify_all () { m_Changed.notify_all (); }
			template <typename Lock, typename Predicate> void wait (Lock & l, Predicate done)
			{
				while (!done ())
				{
					if (m_Service.stopped () || std::chrono::steady_clock::now () >= m_Deadline)
						return;
					m_Changed.wait_until (l,
						std::min (m_Deadline, std::chrono::steady_clock::now () + std::chrono::milliseconds (100)),
						done);
				}
			}

		private:
			boost::asio::io_context & m_Service;
			std::chrono::steady_clock::time_point m_Deadline;
			std::condition_variable m_Changed;
		};
	}

	template <typename Dest>
	std::shared_ptr<i2p::stream::Stream> ClientDestination::CreateStreamSync (const Dest & dest, uint16_t port)
	{
		// Completion is posted back to this executor. Waiting here from
		// one of its handlers would prevent the completion from running.
		if (GetService ().get_executor ().running_in_this_thread ())
		{
			LogPrint (eLogError, "Destination: Synchronous stream creation requires an external caller");
			return nullptr;
		}
		struct State
		{
			State (boost::asio::io_context & service, std::chrono::steady_clock::time_point deadline)
				: waiter (service, deadline)
			{
			}
			std::mutex mutex;
			StreamRequestWait waiter;
			bool done = false;
			std::shared_ptr<i2p::stream::Stream> stream;
		};
		auto state = std::make_shared<State> (GetService (),
			std::chrono::steady_clock::now () + std::chrono::milliseconds (MAX_LEASESET_REQUEST_TIMEOUT + 1000));
		std::stop_source wait;
		CreateStream (
			[weak = std::weak_ptr (state)] (std::shared_ptr<i2p::stream::Stream> s)
			{
				if (auto pending = weak.lock ())
				{
					std::lock_guard lock (pending->mutex);
					if (!pending->done)
					{
						pending->stream = std::move (s);
						pending->done = true;
						pending->waiter.notify_all ();
						return;
					}
				}
				// Registration finished after this waiter timed out.
				// The destination executor still owns the stream.
				if (s) s->Terminate ();
			},
			dest, port, wait.get_token ());
		// Publish both the result and completion under one mutex. Volatile
		// does not synchronize a caller with the destination's executor.
		auto & streamRequestComplete = state->waiter;
		std::unique_lock<std::mutex> l (state->mutex);
		auto & done = state->done;
		streamRequestComplete.wait (l, [&done] { return done; });
		// A hash can address coalesced requests or a successor run.
		// It also changes at midnight for a blinded destination.
		done = true;
		auto result = std::move (state->stream);
		l.unlock ();
		wait.request_stop ();
		return result;
	}

	std::shared_ptr<i2p::stream::Stream> ClientDestination::CreateStream (
		const i2p::data::IdentHash & dest, uint16_t port)
	{
		return CreateStreamSync (dest, port);
	}

	std::shared_ptr<i2p::stream::Stream> ClientDestination::CreateStream (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port)
	{
		return CreateStreamSync (dest, port);
	}

	std::shared_ptr<i2p::stream::Stream> ClientDestination::CreateStream (
		std::shared_ptr<const i2p::data::LeaseSet> remote, uint16_t port)
	{
		const auto run = GetSessionRun ();
		auto streaming = GetDefaultStreamingDestination ();
		if (!streaming || !IsCurrentSession (run) || GetService ().stopped ()) return nullptr;
		try
		{
			return streaming->CreateNewOutgoingStream (remote, port);
		}
		catch (const i2p::stream::StreamingDestination::RegistrationError &)
		{
			// Refusal is a completed request, including after asynchronous
			// LeaseSet lookup. Do not catch the caller's completion callback.
			return nullptr;
		}
	}

	void ClientDestination::SendPing (const i2p::data::IdentHash & to, uint16_t fromPort, uint16_t toPort)
	{
		if (auto s = GetDefaultStreamingDestination ())
		{
			auto leaseSet = FindLeaseSet (to);
			if (leaseSet)
				s->SendPing (leaseSet, fromPort, toPort);
			else
			{
				RequestDestination (to,
					[weak = std::weak_ptr<i2p::stream::StreamingDestination> (s), fromPort, toPort] (
						std::shared_ptr<const i2p::data::LeaseSet> ls)
					{
						if (auto streaming = weak.lock (); streaming && ls) streaming->SendPing (ls, fromPort, toPort);
					});
			}
		}
	}

	void ClientDestination::SendPing (
		std::shared_ptr<const i2p::data::BlindedPublicKey> to, uint16_t fromPort, uint16_t toPort)
	{
		auto s = GetDefaultStreamingDestination ();
		if (!s) return;
		RequestDestinationWithEncryptedLeaseSet (to,
			[weak = std::weak_ptr<i2p::stream::StreamingDestination> (s), fromPort, toPort] (
				std::shared_ptr<const i2p::data::LeaseSet> ls)
			{
				if (auto streaming = weak.lock (); streaming && ls) streaming->SendPing (ls, fromPort, toPort);
			});
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::GetStreamingDestination (uint16_t port) const
	{
		std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
		if (port)
		{
			auto it = m_StreamingDestinationsByPorts.find (port);
			if (it != m_StreamingDestinationsByPorts.end ()) return it->second;
			return nullptr;
		}
		return m_StreamingDestination; // if port is zero, use default destination
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::GetDefaultStreamingDestination () const
	{
		return GetStreamingDestination ();
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::GetIncomingStreamingDestination (
		uint16_t port) const
	{
		std::lock_guard lock (m_StreamingDestinationsMutex);
		if (port)
		{
			auto it = m_StreamingDestinationsByPorts.find (port);
			if (it != m_StreamingDestinationsByPorts.end ()) return it->second;
		}
		return m_StreamingDestination;
	}

	void ClientDestination::AcceptStreams (const i2p::stream::StreamingDestination::Acceptor & acceptor)
	{
		if (auto streaming = GetDefaultStreamingDestination ()) streaming->SetAcceptor (acceptor);
	}

	void ClientDestination::StopAcceptingStreams (uint16_t port)
	{
		auto destination = GetStreamingDestination (port);
		if (destination) destination->ResetAcceptor ();
	}

	bool ClientDestination::IsAcceptingStreams () const
	{
		auto streaming = GetDefaultStreamingDestination ();
		return streaming ? streaming->IsAcceptorSet () : false;
	}

	void ClientDestination::AcceptOnce (const i2p::stream::StreamingDestination::Acceptor & acceptor)
	{
		if (!acceptor) return;
		auto streaming = GetDefaultStreamingDestination ();
		if (!streaming || !streaming->AcceptOnce (acceptor)) acceptor (nullptr);
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::CreateStreamingDestination (
		uint16_t port, bool gzip)
	{
		return RegisterStreamingDestination (port, gzip, false);
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::TryCreateStreamingDestination (
		uint16_t port, bool gzip)
	{
		return RegisterStreamingDestination (port, gzip, true);
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::RegisterStreamingDestination (
		uint16_t port, bool gzip, bool exclusive)
	{
		// Take the admission policy snapshot while publication is serialized
		// with reconfiguration. No callback runs under the registry lock.
		std::lock_guard lock (m_StreamingDestinationsMutex);
		if (m_StreamingStopped || m_IsStopped.load ()) return nullptr;
		if (port)
		{
			auto it = m_StreamingDestinationsByPorts.find (port);
			if (it != m_StreamingDestinationsByPorts.end ()) return exclusive ? nullptr : it->second;
		}
		else if (m_StreamingDestination)
			return exclusive ? nullptr : m_StreamingDestination;
		auto dest = std::make_shared<i2p::stream::StreamingDestination> (GetSharedFromThis (), port, gzip);
		if (port)
			m_StreamingDestinationsByPorts.emplace (port, dest);
		else
			m_StreamingDestination = dest;
		return dest;
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::RemoveStreamingDestination (uint16_t port)
	{
		return RemoveStreamingDestination (port, GetStreamingDestination (port));
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::RemoveStreamingDestination (
		uint16_t port, const std::shared_ptr<i2p::stream::StreamingDestination> & expected)
	{
		if (!port || !expected) return nullptr;
		std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
		auto it = m_StreamingDestinationsByPorts.find (port);
		if (it == m_StreamingDestinationsByPorts.end () || it->second != expected) return nullptr;
		auto ret = it->second;
		ret->Retire ();
		m_StreamingDestinationsByPorts.erase (it);
		return ret;
	}

	std::shared_ptr<i2p::datagram::DatagramDestination> ClientDestination::CreateDatagramDestination (
		bool gzip, i2p::datagram::DatagramVersion version)
	{
		std::lock_guard lock (m_StreamingDestinationsMutex);
		if (m_StreamingStopped || m_IsStopped.load (std::memory_order_acquire)) return nullptr;
		if (!m_DatagramDestination)
		{
			// Datagram endpoints share their destination with Streaming,
			// DHT and trackers. Only configuration owns the receive window.
			// Ratchet sessions resolve an unset value to the Java default.
			m_DatagramDestination
				= std::make_shared<i2p::datagram::DatagramDestination> (GetSharedFromThis (), gzip, version);
		}
		return m_DatagramDestination;
	}

	std::vector<std::shared_ptr<const i2p::stream::Stream>> ClientDestination::GetAllStreams () const
	{
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> destinations;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) destinations.push_back (m_StreamingDestination);
			for (auto & it : m_StreamingDestinationsByPorts) destinations.push_back (it.second);
		}
		std::vector<std::shared_ptr<const i2p::stream::Stream>> ret;
		for (auto & it : destinations)
		{
			auto streams = it->GetStreamsList ();
			ret.insert (ret.end (), streams.begin (), streams.end ());
		}
		return ret;
	}

	bool ClientDestination::PersistTemporaryKeys (i2p::crypto::LocalEncryptionKey & keys)
	{
		using namespace i2p::data;
		try
		{
			const auto name = GetIdentHash ().ToBase32 () + "." + std::to_string (keys.keyType);
			const auto selector = std::string (DESTINATION_KEY_INPUT_PREFIX) + name + ".dat";
			if (!IsDestinationKeyInput (selector)) return false;
			// A refused or partial read is never a request to rotate keys.
			// Both readers synthesize DK00 only for a missing final leaf.
			enum class KeyRead { Missing, Loaded, Invalid };
			const auto status = i2p::fs::ReadPrivateLeaf (selector.c_str (), DESTINATION_KEY_LIMIT,
				[&keys] (std::string_view pair)
				{
					if (pair == DESTINATION_KEY_ABSENT) return KeyRead::Missing;
					return keys.LoadPersisted (pair) ? KeyRead::Loaded : KeyRead::Invalid;
				});
			if (status != KeyRead::Missing) return status == KeyRead::Loaded;
			if (!keys.GenerateKeys ()) return false;
			SecureBytes blob;
			blob.reserve (keys.pub.size () + keys.priv.size ());
			blob.append (keys.pub.data (), keys.pub.size ());
			blob.append (keys.priv.data (), keys.priv.size ());
			// Publish only after the storage authority confirms a new file.
			// A concurrent creator or an uncertain commit requires a reload.
			return WriteArtifact (StorageArtifact::DestinationKeys, name, blob.view ());
		}
		catch (const std::exception &)
		{
			// The caller reports the key type without paths or identities.
			return false;
		}
	}

	std::optional<uint64_t> ClientDestination::NextLeaseSetTimestamp (uint64_t now, uint64_t previous)
	{
		constexpr auto last = (std::numeric_limits<uint32_t>::max) ();
		if (now > last || previous >= last) return std::nullopt;
		const auto next = std::max (now, previous + 1);
		if (next - now > i2p::data::LEASESET2_CLOCK_FUDGE / 1000) return std::nullopt;
		return next;
	}

	void ClientDestination::CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels)
	{
		const auto run = GetSessionRun ();
		const auto generation = m_Keys.Load ();
		// Lazy creation may race an executor update. Do not retain the
		// builder or record lock during session notification.
		std::unique_lock builder (m_LeaseSetBuildMutex);
		if (!IsCurrentSession (run) || generation != m_Keys.Load ()) return;
		// Lazy creation can select tunnels before an identity change and
		// reach the builder after it. Never sign the detached paths with
		// the successor's keys.
		const auto pool = GetTunnelPool ();
		for (const auto & tunnel : tunnels)
			if (!pool || !tunnel || tunnel->GetTunnelPool () != pool) return;
		uint64_t publishedTimestamp = 0;
		const auto & signing = generation->signing;
		const auto & sections = generation->sections;
		const auto identity = signing->GetPublic ();
		if (!identity) return;
		auto signedUntil = signing->OfflineExpiration ();
		if (signing->IsOfflineSignature () && signedUntil <= i2p::util::GetSecondsSinceEpoch ()) return;
		// One immutable LeaseSet object per call: the previous one stays
		// readable through GetLeaseSetMt() until SetLeaseSet() swaps the
		// pointer, so no reader ever observes a half-built or unsigned
		// buffer. LS2 key sections are published highest-type-first with the
		// local preferred type moved to the front, and the published
		// timestamp is forced strictly increasing: a second update within the
		// same second would otherwise be rejected as an older store by every
		// receiver (types 1/3 compare it before replacing).
		std::shared_ptr<i2p::data::LocalLeaseSet> leaseSet;
		if (GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_LEASESET)
		{
			auto it = sections.find (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL);
			if (it != sections.end () && it->second && it->second->decryptor && !it->second->pub.empty ())
			{
				// The LS1 wire signature field is sized by the identity's
				// signing key, but Sign() uses the b33/offline transient
				// signer when one is present. If the two lengths differ, the
				// signature write would run past the buffer and no peer could
				// verify the record either; refuse the LS1 instead of
				// publishing an invalid one.
				if (signing->GetSignatureLen () != identity->GetSignatureLen () || signing->IsOfflineSignature ())
				{
					LogPrint (eLogError,
						"Destination: The LS1 signature length does not match the identity; refusing to publish it");
					return;
				}
				leaseSet
					= std::make_shared<i2p::data::LocalLeaseSet> (identity, it->second->pub.data (), tunnels);
				// Sign this concrete LS1 object through the base accessors.
				// A virtual GetBuffer()/GetBufferLen() call here makes GCC
				// consider a derived LS2 layout for a base allocation and
				// emit a false array-bounds warning.
				uint8_t * leaseSetBuffer = leaseSet->LocalLeaseSet::GetBuffer ();
				const size_t leaseSetBufferLen = leaseSet->LocalLeaseSet::GetBufferLen ();
				const size_t signatureLen = leaseSet->GetSignatureLen ();
				if (!leaseSetBuffer || leaseSetBufferLen < signatureLen
					|| !signing->SignVerified ({ leaseSetBuffer, leaseSetBufferLen - signatureLen },
						{ leaseSetBuffer + leaseSetBufferLen - signatureLen, signatureLen }))
				{
					LogPrint (eLogError, "Destination: LS1 signing failed");
					return;
				}
			}
			else
				LogPrint (eLogError, "Destinations: Wrong encryption key type for LeaseSet type 1");
		}
		else
		{
			// standard LS2 (type 3) first
			if (sections.empty ())
			{
				LogPrint (eLogError, "Destinations: No encryption keys");
				return;
			}

			i2p::data::LocalLeaseSet2::EncryptionKeys keySections;
			std::shared_ptr<const i2p::crypto::LocalEncryptionKey> preferredSection;
			for (const auto & it : sections)
			{
				// Do not publish a key whose generation or decryptor creation
				// failed: peers would select it and the handshake could not
				// complete.
				if (!it.second || !it.second->decryptor || it.second->pub.empty ())
				{
					LogPrint (eLogWarning, "Destination: Skipping unusable encryption key type ", (int)it.first);
					continue;
				}
				if (it.first == m_PreferredCryptoType)
					preferredSection = it.second;
				else
					keySections.push_front (it.second); // higher key type should appear first
			}
			if (preferredSection) keySections.push_front (preferredSection); // make preferred first
			if (keySections.empty ())
			{
				LogPrint (eLogError, "Destinations: No usable encryption keys");
				return;
			}

			{
				std::lock_guard record (m_LeaseSetMutex);
				const auto next = NextLeaseSetTimestamp (i2p::util::GetSecondsSinceEpoch (), m_LastPublishedTimestamp);
				if (!next) return;
				publishedTimestamp = *next;
			}
			bool isPublishedEncrypted = GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
			auto ls2
				= std::make_shared<i2p::data::LocalLeaseSet2> (i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2, *signing,
					keySections, tunnels, IsPublic (), publishedTimestamp, isPublishedEncrypted, m_ServiceRecords);
			if (isPublishedEncrypted) // encrypt if type 5
			{
				if (signedUntil)
				{
					char date[9];
					i2p::util::GetDateString (i2p::util::GetSecondsSinceEpoch (), date);
					i2p::data::OfflinePrivateKeys daily (*signing, date);
					const auto & authorization = daily.GetOfflineSignature ();
					if (!daily.IsOfflineSignature () || authorization.size () < 4) return;
					signedUntil = std::min (signedUntil, bufbe32toh (authorization.data ()));
					if (signedUntil <= i2p::util::GetSecondsSinceEpoch ()) return;
				}
				ls2 = std::make_shared<i2p::data::LocalEncryptedLeaseSet2> (
					ls2, *signing, GetAuthType (), m_AuthKeys, GetLeaseSetSecret ());
			}
			if (!ls2->GetBuffer () || !ls2->GetBufferLen ())
			{
				LogPrint (eLogError, "Destinations: Couldn't serialize local LeaseSet2");
				return;
			}
			leaseSet = ls2;
		}
		if (!leaseSet || !leaseSet->GetBuffer ())
		{
			LogPrint (eLogError, "Destinations: Couldn't create local LeaseSet");
			return;
		}
		if (signedUntil && leaseSet->GetExpirationTime () >= static_cast<uint64_t> (signedUntil) * 1000) return;
		{
			// A renewed offline delegation shares the same public identity.
			// Compare the entire generation while publishing the record.
			std::lock_guard record (m_LeaseSetMutex);
			if (generation != m_Keys.Load () || !IsCurrentSession (run)) return;
			m_LeaseSet = leaseSet;
			m_SignedUntil = signedUntil;
			if (publishedTimestamp) m_LastPublishedTimestamp = publishedTimestamp;
		}
		builder.unlock ();
		NotifyLeaseSetChange (leaseSet);
	}

	void ClientDestination::CleanupDestination ()
	{
		if (const auto datagrams = GetDatagramDestination ()) datagrams->CleanUp ();
	}

	bool ClientDestination::Decrypt (
		const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType preferredCrypto) const
	{
		// A type selected by the peer (ratchet static key type or
		// ElGamal/AES) must map to the same local key type. Falling back to
		// another type would combine a shared secret from the wrong static
		// key (or, worse, run the ElGamal and ratchet decoders on each
		// other's encodings).
		const auto generation = m_Keys.Load ();
		auto it = generation->sections.find (preferredCrypto);
		if (it == generation->sections.end () || !it->second || !it->second->decryptor)
		{
			LogPrint (eLogError, "Destination: No decryptor for encryption type ", (int)preferredCrypto);
			return false;
		}
		return it->second->decryptor->Decrypt (encrypted, data);
	}

	bool ClientDestination::SupportsEncryptionType (i2p::data::CryptoKeyType keyType) const
	{
		const auto generation = m_Keys.Load ();
		auto it = generation->sections.find (keyType);
		// A key whose generation or decryptor creation failed must not be
		// advertised as supported: peers would select it and we could not
		// complete the handshake.
		return it != generation->sections.end () && it->second && it->second->decryptor && !it->second->pub.empty ();
	}

	i2p::data::CryptoKeyType ClientDestination::GetRatchetsHighestCryptoType () const
	{
		// std::map is ordered by type ascending. Skip types that are not
		// usable for ratchets (ElGamal) or whose key/decryptor is missing.
		const auto generation = m_Keys.Load ();
		for (auto it = generation->sections.rbegin (); it != generation->sections.rend (); ++it)
		{
			if (it->first < i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) return 0;
			if (it->second && it->second->decryptor && !it->second->pub.empty ()) return it->first;
		}
		return 0;
	}

	const uint8_t * ClientDestination::GetEncryptionPublicKey (i2p::data::CryptoKeyType keyType) const
	{
		// Preserve the borrowed-pointer interface without retaining any
		// private key on this thread. Valid until the next call here.
		thread_local std::array<uint8_t, 256> snapshot { };
		const auto generation = m_Keys.Load ();
		auto it = generation->sections.find (keyType);
		if (it == generation->sections.end () || !it->second || !it->second->decryptor || it->second->pub.empty ()
			|| it->second->pub.size () > snapshot.size ())
			return nullptr;
		snapshot.fill (0);
		std::copy (it->second->pub.begin (), it->second->pub.end (), snapshot.begin ());
		return snapshot.data ();
	}

	std::shared_ptr<std::vector<i2p::data::AuthPublicKey>> LeaseSetDestination::ReadAuthKeys (
		int type, const i2p::util::Mapping & params)
	{
		// Java RequestLeaseSetMessageHandler reads zero-based indices.
		// Check the full set before decoding anything, even with no auth
		// selected. Silently ignoring the wrong group changes who has access.
		constexpr size_t maxClients = 32;
		std::array<std::string_view, maxClients> encoded { };
		size_t count = 0;
		for (const auto & [name, value] : params.GetOptions ())
		{
			std::string_view suffix (name);
			const bool dh = suffix.starts_with (I2CP_PARAM_LEASESET_CLIENT_DH);
			if (!dh && !suffix.starts_with (I2CP_PARAM_LEASESET_CLIENT_PSK)) continue;
			if (type != (dh ? i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_DH : i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_PSK))
				throw std::invalid_argument ("LeaseSet client key group conflicts with authentication type");
			suffix.remove_prefix (dh ? sizeof (I2CP_PARAM_LEASESET_CLIENT_DH) - 1
									 : sizeof (I2CP_PARAM_LEASESET_CLIENT_PSK) - 1);
			if (!suffix.starts_with ('.')) throw std::invalid_argument ("Missing LeaseSet client key index");
			suffix.remove_prefix (1);
			size_t index = 0;
			const auto end = suffix.data () + suffix.size ();
			const auto result = std::from_chars (suffix.data (), end, index);
			if (result.ec != std::errc { } || result.ptr != end || index >= maxClients
				|| (suffix.size () > 1 && suffix.front () == '0') || !encoded[index].empty ())
				throw std::invalid_argument ("Invalid LeaseSet client key index");
			std::string_view key (value);
			const auto colon = key.find (':');
			if (colon != std::string_view::npos) key.remove_prefix (colon + 1);
			if (key.empty ()) throw std::invalid_argument ("Missing LeaseSet client key");
			encoded[index] = key;
			++count;
		}
		if (!count) return nullptr;

		// PSKs share the existing vector interface with public DH keys.
		// Decode into the final allocation. The alias keeps its wiping
		// owner alive through serialization and partial parse failures.
		struct ClientKeys
		{
			std::vector<i2p::data::AuthPublicKey> values;
			~ClientKeys ()
			{
				for (auto & key : values) key.Wipe ();
			}
		};
		auto keys = std::make_shared<ClientKeys> ();
		keys->values.resize (count);
		for (size_t i = 0; i < count; ++i)
			if (encoded[i].empty () || keys->values[i].FromBase64 (encoded[i]) != i2p::data::AuthPublicKey::len)
				throw std::invalid_argument ("Invalid or missing LeaseSet client key");
		return { keys, &keys->values };
	}

	bool ClientDestination::MatchesLeaseSetPolicy (const i2p::util::Mapping & params, bool reconfigure) const
	{
		if (!LeaseSetDestination::MatchesLeaseSetPolicy (params, reconfigure)) return false;
		if (!reconfigure)
		{
			// A shared identity has one admission policy across its ports.
			// Only an explicit reconfiguration may replace that policy.
			std::lock_guard lock (m_StreamingPolicyMutex);
			bool enabled = false;
			if ((params.Get (I2CP_PARAM_ENABLE_ACCESS_LIST, enabled) && enabled != m_StreamingAccessListEnabled)
				|| (params.Get (I2CP_PARAM_ENABLE_BLACKLIST, enabled) && enabled != m_StreamingBlackListEnabled)
				|| (params.Contains (I2CP_PARAM_ACCESS_LIST) && params[I2CP_PARAM_ACCESS_LIST] != m_StreamingAccessList))
				return false;
		}
		return true;
	}

	bool LeaseSetDestination::MatchesAuthKeys (const i2p::util::Mapping & params) const
	{
		try
		{
			const auto keys = ReadAuthKeys (GetAuthType (), params);
			if (!keys) return true; // An omitted list inherits the live authorization set.
			if (!m_AuthKeys || keys->size () != m_AuthKeys->size ()) return false;
			for (size_t i = 0; i < keys->size (); ++i)
				if (CRYPTO_memcmp ((*keys)[i].data (), (*m_AuthKeys)[i].data (), i2p::data::AuthPublicKey::len))
					return false;
			return true;
		}
		catch (const std::invalid_argument &)
		{
			return false;
		}
	}

	bool ClientDestination::DeleteStream (uint32_t recvStreamID)
	{
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> destinations;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) destinations.push_back (m_StreamingDestination);
			for (auto & it : m_StreamingDestinationsByPorts) destinations.push_back (it.second);
		}
		for (auto & it : destinations)
			if (it->DeleteStream (recvStreamID)) return true;
		return false;
	}

	RunnableClientDestination::RunnableClientDestination (
		const i2p::data::PrivateKeys & keys, bool isPublic, const i2p::util::Mapping * params)
		: RunnableService ("Destination")
		, ClientDestination (GetIOService (), keys, isPublic, params)
	{
		if (!GetNickname ().empty ()) RunnableService::SetName (GetNickname ());
	}

	RunnableClientDestination::~RunnableClientDestination ()
	{
		if (IsRunning ()) Stop ();
	}

	void RunnableClientDestination::Start ()
	{
		if (!IsRunning ())
		{
			ClientDestination::Start ();
			StartIOService ();
		}
	}

	void RunnableClientDestination::Stop ()
	{
		if (IsRunning ())
		{
			ClientDestination::Stop (); // takes care of the thread it runs on
			StopIOService ();
		}
	}

}
}

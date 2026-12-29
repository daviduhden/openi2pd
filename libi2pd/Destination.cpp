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
#include <mutex>
#include <system_error>
#include <type_traits>
#include <cstring>
#include "Base.h"
#include "Crypto.h"
#include "Modern.h"
#include "PostQuantum.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Log.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "Timestamp.h"
#include "NetDb.hpp"
#include "I2NPProtocol.h"
#include "Destination.h"
#include "LeaseAccess.h"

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

		bool EqualsIgnoreCaseAscii (std::string_view text, std::string_view expected)
		{
			if (text.size () != expected.size ()) return false;
			for (size_t i = 0; i < text.size (); ++i)
			{
				char a = text[i], b = expected[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char> (a + ('a' - 'A'));
				if (b >= 'A' && b <= 'Z') b = static_cast<char> (b + ('a' - 'A'));
				if (a != b) return false;
			}
			return true;
		}

		// Accept Java's case-insensitive true/false and the historical
		// Mapping integer form (1/0).
		bool ParseStreamingBoolOption (std::string_view text, bool & value)
		{
			if (EqualsIgnoreCaseAscii (text, "true"))
			{
				value = true;
				return true;
			}
			if (EqualsIgnoreCaseAscii (text, "false"))
			{
				value = false;
				return true;
			}
			if (text.empty () || text.size () > 10) return false;
			int parsed = 0;
			const auto result = std::from_chars (text.data (), text.data () + text.size (), parsed);
			if (result.ec != std::errc { } || result.ptr != text.data () + text.size ()) return false;
			value = parsed != 0;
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
				LogPrint (eLogError, "Destination: Malformed i2cp.leaseSetEncType entry ", token);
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
				// otherwise we set default nickname in Start when we know local
				// address
				bool dontPublishLeaseSet = true;
				if (params->Get (I2CP_PARAM_DONT_PUBLISH_LEASESET, dontPublishLeaseSet))
					m_IsPublic = !dontPublishLeaseSet; // override isPublic
				params->Get (I2CP_PARAM_LEASESET_TYPE, m_LeaseSetType);
				if (m_LeaseSetType == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
				{
					// authentication for encrypted LeaseSet
					int authType = 0;
					if (params->Get (I2CP_PARAM_LEASESET_AUTH_TYPE, authType))
					{
						if (authType >= i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_NONE
							&& authType <= i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_PSK)
							m_AuthType = authType;
						else
							LogPrint (eLogError, "Destination: Unknown auth type: ", authType);
					}
				}
				auto leaseSetPrivKey = (*params)[I2CP_PARAM_LEASESET_PRIV_KEY];
				if (!leaseSetPrivKey.empty ())
				{
					m_LeaseSetPrivKey.reset (new i2p::data::Tag<32> ());
					if (m_LeaseSetPrivKey->FromBase64 (leaseSetPrivKey) != 32)
					{
						// The parameter carries a private key: log only the
						// failure class, never the value.
						LogPrint (eLogCritical,
							"Destination: i2cp.leaseSetPrivKey is not a valid base64 32-byte key; parameter rejected");
						m_LeaseSetPrivKey.reset (nullptr);
					}
				}
				const auto leaseSetSecret = (*params)[I2CP_PARAM_LEASESET_SECRET];
				if (!leaseSetSecret.empty ())
				{
					SecureBytes decodedSecret;
					if (ParseLeaseSetSecretOption (leaseSetSecret, decodedSecret))
					{
						// The temporary receives the old secret and its
						// destructor wipes that full capacity.
						m_LeaseSetSecret.swap (decodedSecret);
					}
					else
					{
						m_LeaseSetSecretInvalid = true;
						LogPrint (eLogCritical,
							"Destination: i2cp.leaseSetSecret was rejected; encrypted LeaseSet publication is "
							"disabled");
					}
				}
				int streamingProfile = 0;
				if (params->Get (I2CP_PARAM_STREAMING_PROFILE, streamingProfile))
					isHighBandwidth = streamingProfile != STREAMING_PROFILE_INTERACTIVE;
			}
		}
		catch (std::exception & ex)
		{
			LogPrint (eLogError, "Destination: Unable to parse parameters for destination: ", ex.what ());
		}
		SetNumTags (numTags);
		m_Pool = i2p::tunnel::tunnels.CreateTunnelPool (
			inLen, outLen, inQty, outQty, inVar, outVar, isHighBandwidth, explicitPeers, trustedRouters);
		if (!inboundRandomKeyStr.empty ())
		{
			uint8_t key[32]; // might be 32 bytes, but only first 16 bytes are used
			if (i2p::data::Base64ToByteStream (inboundRandomKeyStr, key, 32) >= 16)
				m_Pool->SetInboundPeerOrderingKey (key);
		}
		if (!outboundRandomKeyStr.empty ())
		{
			uint8_t key[32]; // might be 32 bytes, but only first 16 bytes are used
			if (i2p::data::Base64ToByteStream (outboundRandomKeyStr, key, 32) >= 16)
				m_Pool->SetOutboundPeerOrderingKey (key);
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

	bool LeaseSetDestination::Reconfigure (const i2p::util::Mapping & params)
	{
		if (!MatchesPeerPolicy (params)) return false;
		auto pool = GetTunnelPool ();
		bool dontPublishLeaseSet = !m_IsPublic;
		params.Get (I2CP_PARAM_DONT_PUBLISH_LEASESET, dontPublishLeaseSet);
		auto numTags = GetNumTags ();
		params.Get (I2CP_PARAM_TAGS_TO_SEND, numTags);
		auto numRatchetInboundTags = GetNumRatchetInboundTags ();
		params.Get (I2CP_PARAM_RATCHET_INBOUND_TAGS, numRatchetInboundTags);
		auto inLen = pool->GetNumInboundHops ();
		params.Get (I2CP_PARAM_INBOUND_TUNNEL_LENGTH, inLen);
		auto outLen = pool->GetNumOutboundHops ();
		params.Get (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, outLen);
		auto inQuant = pool->GetNumInboundTunnels ();
		params.Get (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, inQuant);
		auto outQuant = pool->GetNumOutboundTunnels ();
		params.Get (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, outQuant);
		int minLatency = 0;
		params.Get (I2CP_PARAM_MIN_TUNNEL_LATENCY, minLatency);
		int maxLatency = 0;
		params.Get (I2CP_PARAM_MAX_TUNNEL_LATENCY, maxLatency);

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
			if (candidate.GetStoreType () != i2p::data::NETDB_STORE_TYPE_LEASESET
				&& stored.GetStoreType () != i2p::data::NETDB_STORE_TYPE_LEASESET)
				return candidate.GetPublishedTimestamp () > stored.GetPublishedTimestamp ();
			return candidate.GetEarliestLeaseDate () > stored.GetEarliestLeaseDate ();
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
				|| ts > it->second.leaseSet->GetExpirationTime ())
			{
				LogPrint (eLogDebug, "Destination: Remote LeaseSet ", it->first.ToBase64 (), " expired");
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

	std::shared_ptr<i2p::data::LeaseSet> LeaseSetDestination::FindLeaseSet (const i2p::data::IdentHash & ident)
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

		// A decrypted entry needs its original blinding authority.
		// Never refresh it with an unblinded request that could also
		// absorb the next encrypted lookup for the same store hash.
		auto ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (remoteLS.get ());
		if (remoteLS->ExpiresSoon () && (!ls2 || (ls2->IsStoreKey (ident) && ls2->GetIdentHash () == ident)))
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
		int numTunnels = m_Pool->GetNumInboundTunnels () + 2; // 2 backup tunnels
		if (numTunnels > i2p::data::MAX_NUM_LEASES) numTunnels = i2p::data::MAX_NUM_LEASES; // 16 tunnels maximum
		auto tunnels = m_Pool->GetInboundTunnels (numTunnels);
		if (!tunnels.empty ())
			CreateNewLeaseSet (tunnels);
		else
			LogPrint (eLogInfo, "Destination: No inbound tunnels for LeaseSet");
	}

	bool LeaseSetDestination::SubmitSessionKey (const uint8_t * key, const uint8_t * tag)
	{
		struct
		{
			uint8_t k[32], t[32];
		} data;
		memcpy (data.k, key, 32);
		memcpy (data.t, tag, 32);
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[weak, data] (void)
			{
				if (auto self = weak.lock ()) self->AddSessionKey (data.k, data.t);
			});
		return true;
	}

	void LeaseSetDestination::SubmitECIESx25519Key (const uint8_t * key, uint64_t tag)
	{
		struct
		{
			uint8_t k[32];
			uint64_t t;
		} data;
		memcpy (data.k, key, 32);
		data.t = tag;
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[weak, data] (void)
			{
				if (auto self = weak.lock ()) self->AddECIESx25519Key (data.k, data.t);
			});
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
			[weak, msgID, received = m_Publication.Load ()]
			{
				if (auto self = weak.lock ()) self->HandleDeliveryStatusMessage (msgID, received);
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
		LeaseSetDestination::HandleCloveI2NPMessage (
			typeID, buf + I2NP_HEADER_SIZE, messageLength - I2NP_HEADER_SIZE, msgID, nullptr);
	}

	bool LeaseSetDestination::HandleCloveI2NPMessage (I2NPMessageType typeID, const uint8_t * payload, size_t len,
		uint32_t msgID, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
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
			if (m_Pool && len >= TUNNEL_TEST_SIZE)
				m_Pool->ProcessTunnelTest (bufbe32toh (payload + TUNNEL_TEST_MSGID_OFFSET),
					bufbe64toh (payload + TUNNEL_TEST_TIMESTAMP_OFFSET));
			break;
		case eI2NPDatabaseStore: HandleDatabaseStoreMessage (payload, len, from); break;
		case eI2NPDatabaseSearchReply: HandleDatabaseSearchReplyMessage (payload, len); break;
		case eI2NPShortTunnelBuildReply: // might come as garlic encrypted
		{
			auto msg = CreateI2NPMessage (typeID, payload, len, msgID);
			if (!msg)
			{
				if (g_CloveParseDrops.Record ())
					LogPrint (eLogError, "Destination: Can't allocate clove message of ", len, " bytes");
				return false;
			}
			msg->fromClove = true;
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
			if (pending != m_LeaseSetRequests.end () && pending->second->requestedBlindedKey) return;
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
					if (from) from->SetDestination (key);
					LogPrint (eLogDebug, "Destination: Remote LeaseSet added");
				}
			}
			break;
		}
		case i2p::data::NETDB_STORE_TYPE_META_LEASESET2:
		{
			// Meta carries no session encryption key. It cannot bind an
			// ECIES peer or answer a request for a blinded store key.
			auto pending = m_LeaseSetRequests.find (key);
			if (from || pending == m_LeaseSetRequests.end () || pending->second->requestedBlindedKey) return;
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
				if (!ls2 || !ls2->IsValid () || !ls2->IsStoreKey (key) || ls2->IsExpired ()) return false;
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
					if (cachedUsable
						&& cached->second.leaseSet->GetPublishedTimestamp () >= ls2->GetPublishedTimestamp ())
					{
						notNewer = true;
						if (!isMeta) MergeRemoteLeaseSetReceiptLocked (key, receipt, cached->second.leaseSet);
						leaseSet = cached->second.leaseSet;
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
								if (!aliasUsable)
									InstallRemoteLeaseSetLocked (identKey, ls2, receipt);
								else if (alias->second.leaseSet->GetPublishedTimestamp ()
									< ls2->GetPublishedTimestamp ())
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
				return installed;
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
				return true;
			};
			auto it2 = m_LeaseSetRequests.find (key);
			if (it2 != m_LeaseSetRequests.end ())
			{
				// Only a validated reply may retire the pending lookup.
				// Other floodfills may still supply a usable answer.
				if (from) return;
				request = it2->second;
				if (request->requestedBlindedKey)
				{
					// Prefer the per-destination client-auth material from the
					// I2CP BlindingInfo; fall back to the session-wide
					// i2cp.leaseSetPrivKey when the request carried none.
					const uint8_t * authSecret = nullptr;
					std::shared_ptr<const i2p::data::LeaseAccess::Entry> access;
					if (request->authSecret.size () == 32)
						authSecret = request->authSecret.data ();
					else if (m_LeaseSetPrivKey)
						authSecret = (const uint8_t *)*m_LeaseSetPrivKey;
					else
					{
						access = i2p::data::GetLeaseAccess ().Acquire (
							GetIdentHash (), *request->requestedBlindedKey, key);
						if (access) authSecret = access->secret.data ();
					}
					auto ls2 = std::make_shared<i2p::data::LeaseSet2> (buf + offset, len - offset,
						request->requestedBlindedKey, shared_from_this (), authSecret, GetPreferredCryptoType (),
						access ? access->label.flag : uint8_t { 0 });
					if (!ls2->IsValid () || !ls2->IsStoreKey (key) || ls2->IsExpired ())
					{
						// A pending request without usable auth material may
						// still decrypt through the router-wide blind cache.
						if (!authSecret)
						{
							std::shared_ptr<i2p::data::LeaseSet2> cached, inner;
							if (decryptFromCache (cached, inner)) ls2 = std::move (cached);
						}
						if (!ls2->IsValid () || !ls2->IsStoreKey (key) || ls2->IsExpired ()) return;
					}
					installEncrypted (ls2, i2p::data::MakeLeaseSetDatabaseStoreReceipt (true, false));
				}
				else
				{
					// publishing verification doesn't have requestedBlindedKey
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
			if (attachDestination) i2p::data::netdb.SetBlindedDestination (std::move (attachDestination), false);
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
				if (leaseSet->IsIncompatibleCrypto ()) m_NegativeCache.RecordBadDestination (*leaseSet->GetIdentity ());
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
			request->Complete (leaseSet);
		}
	}

	void LeaseSetDestination::HandleDatabaseSearchReplyMessage (const uint8_t * buf, size_t len)
	{
		i2p::DatabaseSearchReply reply;
		if (!i2p::ParseDatabaseSearchReply (buf, len, reply))
		{
			LogPrint (eLogWarning, "Destination: Malformed database search reply, ", len, " bytes");
			return;
		}
		if (reply.from.IsZero ())
		{
			LogPrint (eLogWarning, "Destination: Database search reply has zero sender hash");
			return;
		}
		LogPrint (
			eLogDebug, "Destination: DatabaseSearchReply for ", reply.key.ToBase64 (), " num=", reply.peers.size ());
		auto it = m_LeaseSetRequests.find (reply.key);
		if (it != m_LeaseSetRequests.end ())
		{
			auto request = it->second;
			// A DSRM is matched to the queried peer, not merely to the public
			// destination hash. Accept one reply per peer to bound replays.
			if (!request->requestedPeers.count (reply.from))
			{
				LogPrint (eLogWarning, "Destination: DatabaseSearchReply from a peer that was not queried");
				return;
			}
			if (!request->repliedPeers.insert (reply.from).second)
			{
				LogPrint (eLogDebug, "Destination: Duplicate DatabaseSearchReply from ", reply.from.ToBase64 ());
				return;
			}
			size_t followed = 0;
			for (const auto & peerHash : reply.peers)
			{
				if (followed >= i2p::data::NETDB_MAX_NUM_SEARCH_REPLY_PEER_HASHES) break;
				if (peerHash.IsZero () || peerHash == i2p::context.GetIdentHash () || peerHash == reply.from
					|| request->excluded.count (peerHash) || request->requestedPeers.count (peerHash)
					|| i2p::data::netdb.FindRouter (peerHash))
					continue;
				LogPrint (eLogInfo, "Destination: Found new floodfill, request it");
				i2p::data::netdb.RequestDestination (peerHash, nullptr, false); // through exploratory
				++followed;
			}
			SendNextLeaseSetRequest (reply.key, request);
		}
		else
			LogPrint (eLogWarning, "Destination: Request for ", reply.key.ToBase64 (), " not found");
	}

	void LeaseSetDestination::SendNextLeaseSetRequest (
		const i2p::data::IdentHash & key, std::shared_ptr<LeaseSetRequest> request)
	{
		bool found = false;
		const auto storeTargetKind = request->requestedBlindedKey ? i2p::data::StoreTargetKind::EncryptedLeaseSet2
																  : i2p::data::StoreTargetKind::LeaseSet2;
		if (request->excluded.size () < MAX_NUM_FLOODFILLS_PER_REQUEST)
		{
			auto floodfill = i2p::data::netdb.GetClosestFloodfill (key, request->excluded, false, storeTargetKind);
			if (floodfill)
			{
				LogPrint (eLogInfo, "Destination: Requesting ", key.ToBase64 (), " at ",
					floodfill->GetIdentHash ().ToBase64 ());
				if (SendLeaseSetRequest (key, floodfill, request)) found = true;
			}
		}
		if (!found)
		{
			LogPrint (eLogInfo, "Destination: ", key.ToBase64 (), " was not found on ", MAX_NUM_FLOODFILLS_PER_REQUEST,
				" floodfills");
			if (request->attempt > 0 && !request->missingTunnels)
				m_NegativeCache.RecordFailure (key, i2p::util::GetMonotonicMilliseconds ());
			m_LeaseSetRequests.erase (key);
			request->Complete (nullptr);
		}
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
		lock.unlock ();
		RequestLeaseSet (ls->GetStoreHash (),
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
		return RequestDestinationForSend (dest, { std::move (requestComplete), { } });
	}

	bool LeaseSetDestination::RequestDestinationForSend (const i2p::data::IdentHash & dest, LookupCompletion completion,
		std::shared_ptr<const i2p::data::BlindedPublicKey> blinded, SecureBytes && secret)
	{
		const bool ready = !m_IsStopped.load (std::memory_order_acquire) && m_Pool && IsReady ();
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
			[weak, dest, ready, completion = std::move (completion), blinded = std::move (blinded),
				queuedKey = std::move (queuedKey)] () mutable
			{
				auto self = weak.lock ();
				if (self && !self->m_IsStopped.load (std::memory_order_acquire) && ready && self->IsReady ())
				{
					i2p::data::IdentHash lookupDest = dest;
					SecureBytes authKey;
					if (queuedKey) authKey.swap (*queuedKey);
					// A destination-bearing cache entry maps an unblinded
					// destination hash to its current blinded store key.
					// Key-only entries are not indexed by destination hash.
					if (!blinded && authKey.empty ())
					{
						if (auto entry = i2p::data::netdb.FindBlindingInfoByDestinationHash (dest))
						{
							std::shared_ptr<const i2p::data::BlindedPublicKey> mapped;
							if (!i2p::data::BuildBlindingKeyFromCache (*entry, mapped, authKey))
							{
								if (completion.complete)
									completion.complete (nullptr);
								else if (completion.onNoTunnels)
									completion.onNoTunnels ();
								return;
							}
							lookupDest = mapped->GetStoreHash ();
							if (lookupDest.IsZero ())
							{
								if (completion.complete)
									completion.complete (nullptr);
								else if (completion.onNoTunnels)
									completion.onNoTunnels ();
								return;
							}
							blinded = std::move (mapped);
						}
					}
					self->RequestLeaseSet (lookupDest, std::move (completion.complete), std::move (blinded),
						std::move (authKey), std::move (completion.onMeta), std::move (completion.onNoTunnels));
				}
				else if (completion.onNoTunnels)
					completion.onNoTunnels ();
				else if (completion.complete)
					completion.complete (nullptr);
			});
		return ready;
	}

	bool LeaseSetDestination::RequestDestinationWithEncryptedLeaseSet (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, RequestComplete requestComplete,
		const uint8_t * secret, size_t secretLen)
	{
		if (!dest || m_IsStopped.load (std::memory_order_acquire) || !m_Pool || !IsReady ())
		{
			if (requestComplete)
			{
				if (m_Service.stopped ())
					requestComplete (nullptr);
				else
					boost::asio::post (m_Service, [requestComplete] (void) { requestComplete (nullptr); });
			}
			return false;
		}
		auto storeHash = dest->GetStoreHash ();
		auto leaseSet = FindLeaseSet (storeHash);
		if (leaseSet)
		{
			if (requestComplete)
			{
				if (m_Service.stopped ())
					requestComplete (leaseSet);
				else
					boost::asio::post (m_Service, [requestComplete, leaseSet] (void) { requestComplete (leaseSet); });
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
			[weak, storeHash, requestComplete = std::move (requestComplete), dest,
				queuedKey = std::move (queuedKey)] () mutable
			{
				if (auto self = weak.lock ())
				{
					if (self->m_IsStopped.load (std::memory_order_acquire))
					{
						if (requestComplete) requestComplete (nullptr);
					}
					else
					{
						SecureBytes authKey;
						if (queuedKey) authKey.swap (*queuedKey);
						self->RequestLeaseSet (
							storeHash, std::move (requestComplete), std::move (dest), std::move (authKey));
					}
				}
				else if (requestComplete)
					requestComplete (nullptr);
			});
		return true;
	}

	void LeaseSetDestination::CancelDestinationRequest (const i2p::data::IdentHash & dest, bool notify)
	{
		std::weak_ptr<LeaseSetDestination> weak = weak_from_this ();
		boost::asio::post (m_Service,
			[dest, notify, weak] (void)
			{
				auto s = weak.lock ();
				if (!s) return;
				auto it = s->m_LeaseSetRequests.find (dest);
				if (it != s->m_LeaseSetRequests.end ())
				{
					auto requestComplete = it->second;
					s->m_LeaseSetRequests.erase (it);
					if (notify && requestComplete) requestComplete->Complete (nullptr);
				}
			});
	}

	void LeaseSetDestination::CancelDestinationRequestWithEncryptedLeaseSet (
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, bool notify)
	{
		if (dest) CancelDestinationRequest (dest->GetStoreHash (), notify);
	}

	void LeaseSetDestination::RequestLeaseSet (const i2p::data::IdentHash & dest, RequestComplete requestComplete,
		std::shared_ptr<const i2p::data::BlindedPublicKey> requestedBlindedKey, SecureBytes && authSecret,
		std::function<void (const i2p::data::IdentHash &)> onMeta, std::function<void ()> onNoTunnels)
	{
		if (m_IsStopped.load (std::memory_order_acquire))
		{
			if (requestComplete)
				requestComplete (nullptr);
			else if (onNoTunnels)
				onNoTunnels ();
			return;
		}
		const auto nowMono = i2p::util::GetMonotonicMilliseconds ();
		if (m_NegativeCache.IsSuppressed (dest, nowMono)
			|| (!requestedBlindedKey && m_NegativeCache.IsBadDestination (dest)))
		{
			if (requestComplete)
				requestComplete (nullptr);
			else if (onNoTunnels)
				onNoTunnels ();
			return;
		}
		std::unordered_set<i2p::data::IdentHash> excluded;
		const auto storeTargetKind = requestedBlindedKey ? i2p::data::StoreTargetKind::EncryptedLeaseSet2
														 : i2p::data::StoreTargetKind::LeaseSet2;
		auto floodfill = i2p::data::netdb.GetClosestFloodfill (dest, excluded, false, storeTargetKind);
		if (floodfill)
		{
			auto request = std::make_shared<LeaseSetRequest> (m_Service);
			request->requestedBlindedKey = requestedBlindedKey; // for encrypted LeaseSet2
			request->authSecret.swap (authSecret);
			if (requestComplete)
				request->requestComplete.push_back (
					{ std::move (requestComplete), std::move (onMeta), std::move (onNoTunnels) });
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			auto ret = m_LeaseSetRequests.insert (
				std::pair<i2p::data::IdentHash, std::shared_ptr<LeaseSetRequest>> (dest, request));
			if (ret.second) // inserted
			{
				request->requestTime = ts;
				if (!SendLeaseSetRequest (dest, floodfill, request))
				{
					// try another
					LogPrint (eLogWarning, "Destination: Couldn't send LeaseSet request to ",
						floodfill->GetIdentHash ().ToBase64 (), ". Trying another");
					request->excluded.insert (floodfill->GetIdentHash ());
					floodfill = i2p::data::netdb.GetClosestFloodfill (dest, request->excluded, false, storeTargetKind);
					if (!SendLeaseSetRequest (dest, floodfill, request))
					{
						// request failed
						LogPrint (eLogWarning, "Destination: LeaseSet request for ", dest.ToBase32 (), " was not sent");
						m_LeaseSetRequests.erase (ret.first);
						request->Complete (nullptr);
					}
				}
			}
			else // duplicate
			{
				LogPrint (eLogInfo, "Destination: Request of LeaseSet ", dest.ToBase64 (), " is pending already");
				auto pending = ret.first->second;
				pending->requestComplete.splice (pending->requestComplete.end (), request->requestComplete);
				if (ts > pending->requestTime + MAX_LEASESET_REQUEST_TIMEOUT)
				{
					// Retire before invoking either kind of waiter. A callback
					// may immediately request the same destination again.
					m_LeaseSetRequests.erase (ret.first);
					pending->requestTimeoutTimer.cancel ();
					pending->Complete (nullptr);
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
		if (!nextFloodfill) return false;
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
			request->requestedPeers.insert (nextFloodfill->GetIdentHash ());
			request->requestTimeoutTimer.cancel ();
			const auto attempt = ++request->attempt;

			uint8_t replyKey[32];
			uint64_t replyTag;
			auto cleanseReplyKey
				= i2p::modern::ScopeExit ([&replyKey] () { OPENSSL_cleanse (replyKey, sizeof (replyKey)); });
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
			AddECIESx25519Key (replyKey, replyTag);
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
		return request && it != m_LeaseSetRequests.end () && it->second == request && request->attempt == attempt;
	}

	void LeaseSetDestination::HandleRequestTimeoutTimer (
		const boost::system::error_code & ecode, const i2p::data::IdentHash & dest)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto it = m_LeaseSetRequests.find (dest);
			if (it != m_LeaseSetRequests.end ())
			{
				bool done = false;
				bool remoteFailure = false;
				uint64_t ts = i2p::util::GetMillisecondsSinceEpoch ();
				if (ts < it->second->requestTime + MAX_LEASESET_REQUEST_TIMEOUT)
				{
					const auto storeTargetKind = it->second->requestedBlindedKey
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
						remoteFailure = done && it->second->attempt > 0 && !it->second->missingTunnels;
					}
					else
					{
						done = true;
						remoteFailure = it->second->attempt > 0 && !it->second->missingTunnels;
					}
				}
				else
				{
					LogPrint (eLogWarning, "Destination: ", dest.ToBase64 (), " was not found within ",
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
		, m_Keys (std::make_shared<i2p::data::PrivateKeys> (keys))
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
		, m_LastPort (0)
		, m_RefCounter (0)
		, m_LastPublishedTimestamp (0)
		, m_ReadyChecker (service)
	{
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

		for (auto & it : encryptionKeyTypes)
		{
			// Hybrid encryption types are LeaseSet keys, not identity types.
			// Re-check at creation time in case the provider changed between
			// parsing and key generation.
			if (!i2p::data::IsSelectableLS2EncryptionKeyType (it)) continue;
			auto encryptionKey = std::make_shared<i2p::crypto::LocalEncryptionKey> (it);
			if (IsPublic ())
				PersistTemporaryKeys (encryptionKey);
			else if (!encryptionKey->GenerateKeys ())
			{
				// Never install (and therefore publish) a zeroed key section.
				LogPrint (eLogError, "Destination: failed to generate LeaseSet2 encryption key of type ", (int)it);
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
			m_EncryptionKeys.emplace (it, encryptionKey);
		}
		// The preferred type must name a key that was actually installed. A
		// provider without ML-KEM-768 falls back to the strongest available
		// key instead of selecting a type with no local private key.
		if (m_PreferredCryptoType && m_EncryptionKeys.find (m_PreferredCryptoType) == m_EncryptionKeys.end ())
			m_PreferredCryptoType = m_EncryptionKeys.empty () ? 0 : m_EncryptionKeys.rbegin ()->first;

		if (IsPublic ()) LogPrint (eLogInfo, "Destination: Local address ", GetIdentHash ().ToBase32 (), " created");

		try
		{
			if (params)
			{
				// extract streaming params
				params->Get (I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY, m_StreamingAckDelay);
				params->Get (I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED, m_StreamingOutboundSpeed);
				if (m_StreamingOutboundSpeed > DEFAULT_MAX_OUTBOUND_SPEED)
					m_StreamingOutboundSpeed = DEFAULT_MAX_OUTBOUND_SPEED;
				params->Get (I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED, m_StreamingInboundSpeed);
				if (m_StreamingInboundSpeed > DEFAULT_MAX_INBOUND_SPEED)
					m_StreamingInboundSpeed = DEFAULT_MAX_INBOUND_SPEED;
				params->Get (I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS, m_StreamingMaxConcurrentStreams);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, m_StreamingMaxConnsPerMinute);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_HOUR, m_StreamingMaxConnsPerHour);
				params->Get (I2CP_PARAM_STREAMING_MAX_CONNS_PER_DAY, m_StreamingMaxConnsPerDay);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_MINUTE, m_StreamingMaxTotalConnsPerMinute);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_HOUR, m_StreamingMaxTotalConnsPerHour);
				params->Get (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_DAY, m_StreamingMaxTotalConnsPerDay);
				if (params->Get (I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, m_StreamingMaxWindowSize)
					&& (m_StreamingMaxWindowSize < i2p::stream::MIN_WINDOW_SIZE))
					m_StreamingMaxWindowSize = i2p::stream::MIN_WINDOW_SIZE;
				params->Get (I2CP_PARAM_STREAMING_ANSWER_PINGS, m_IsStreamingAnswerPings);
				params->Get ("i2p.streaming.shareEstimates", m_ShareEstimates);
				params->Get (I2CP_PARAM_STREAMING_DONT_SIGN, m_IsStreamingDontSign);
				params->Get (I2CP_PARAM_STREAMING_MAX_RESENDS, m_StreamingMaxResends);
				ApplyStreamingAdmissionOptions (*params, false);

				if (GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2)
				{
					// authentication for encrypted LeaseSet
					auto authType = GetAuthType ();
					if (authType > 0)
					{
						m_AuthKeys = std::make_shared<std::vector<i2p::data::AuthPublicKey>> ();
						if (authType == i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_DH)
							ReadAuthKey (I2CP_PARAM_LEASESET_CLIENT_DH, params);
						else if (authType == i2p::data::ENCRYPTED_LEASESET_AUTH_TYPE_PSK)
							ReadAuthKey (I2CP_PARAM_LEASESET_CLIENT_PSK, params);
						else
							LogPrint (eLogError, "Destination: Unexpected auth type: ", authType);
						if (m_AuthKeys->size ())
							LogPrint (eLogInfo, "Destination: ", m_AuthKeys->size (), " auth keys read");
						else
						{
							LogPrint (eLogCritical, "Destination: No auth keys read for auth type: ", authType);
							m_AuthKeys = nullptr;
						}
					}
				}
			}
		}
		catch (std::exception & ex)
		{
			LogPrint (eLogCritical, "Destination: Unable to parse parameters for destination: ", ex.what ());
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
			bool value = false;
			if (!ParseStreamingBoolOption (params[key], value))
			{
				LogPrint (eLogWarning, "Destination: invalid ", key, " value; using false");
				value = false;
			}
			target = value;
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
		// re-arm leaseset/pool.
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> targets;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) return;
			LeaseSetDestination::Start ();
			m_StreamingDestination
				= std::make_shared<i2p::stream::StreamingDestination> (GetSharedFromThis ()); // TODO:
			targets.push_back (m_StreamingDestination);
			for (auto & it : m_StreamingDestinationsByPorts) targets.push_back (it.second);
		}
		for (auto & it : targets) it->Start ();
	}

	void ClientDestination::Stop ()
	{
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
				[weak, done] ()
				{
					if (auto self = weak.lock ()) self->StopInternal ();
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
		LogPrint (eLogDebug, "Destination: Stopping destination ", GetIdentHash ().ToBase32 (), ".b32.i2p");
		m_ReadyChecker.cancel ();
		LogPrint (eLogDebug, "Destination: -> Stopping Streaming Destination");
		std::vector<std::shared_ptr<i2p::stream::StreamingDestination>> targets;
		{
			std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
			if (m_StreamingDestination) targets.push_back (std::move (m_StreamingDestination));
			m_StreamingDestination = nullptr;
			LogPrint (eLogDebug, "Destination: -> Stopping Streaming Destination by ports");
			for (auto & it : m_StreamingDestinationsByPorts) targets.push_back (std::move (it.second));
			m_StreamingDestinationsByPorts.clear ();
			m_LastStreamingDestination = nullptr;
		}
		for (auto & it : targets) it->Stop ();

		if (m_DatagramDestination)
		{
			LogPrint (eLogDebug, "Destination: -> Stopping Datagram Destination");
			m_DatagramDestination = nullptr;
		}
		LeaseSetDestination::Stop ();
		LogPrint (eLogDebug, "Destination: -> Stopping done");
	}

	void ClientDestination::ScheduleSessionResponseTimer (
		std::shared_ptr<i2p::garlic::ECIESX25519AEADRatchetSession> session)
	{
		if (!session || !session->ArmResponseTimer ()) return;
		auto timer = std::make_shared<boost::asio::steady_timer> (GetService ());
		timer->expires_after (std::chrono::milliseconds (CLIENT_RATCHETS_RESPONSE_TIMEOUT));
		std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
		timer->async_wait (
			[session, weak, timer] (const boost::system::error_code & ecode)
			{
				session->DisarmResponseTimer ();
				if (ecode == boost::asio::error::operation_aborted || session->IsTerminated ()
					|| !session->IsResponseRequired () || !session->GetDestinationPtr ())
					return;
				auto s = weak.lock ();
				if (!s) return;
				auto pool = s->GetTunnelPool ();
				if (!pool) return;
				auto ls = s->FindLeaseSet (*session->GetDestinationPtr ());
				if (!ls) return;
				auto garlic = session->WrapSingleMessage (nullptr);
				if (!garlic) return;
				auto leases = ls->GetNonExpiredLeases (false);
				if (leases.empty ()) return;
				auto remoteLease = leases[s->GetRng () () % leases.size ()];
				auto outboundTunnel = pool->GetNextOutboundTunnel ();
				if (outboundTunnel)
				{
					LogPrint (eLogDebug, "Destination: Sending ratchets session response");
					outboundTunnel->SendTunnelDataMsgTo (remoteLease->tunnelGateway, remoteLease->tunnelID, garlic);
				}
			});
	}

	void ClientDestination::SetPrivateKeys (const i2p::data::PrivateKeys & keys)
	{
		auto streaming = GetDefaultStreamingDestination ();
		if (streaming) streaming->Stop (); // close all streams
		CleanUp (); // delete sessions and tags
		auto pool = GetTunnelPool ();
		if (pool) pool->DetachTunnels ();
		m_Keys.Store (std::make_shared<i2p::data::PrivateKeys> (keys));
		if (m_DatagramDestination) m_DatagramDestination->RefreshIdentity ();
		// update static keys
		for (auto it : m_EncryptionKeys)
			if (it.second)
			{
				if (!it.second->GenerateKeys ())
				{
					// A failed regeneration must not leave the previous key
					// installed; GenerateKeys() zeroed the material, so drop
					// the decryptor and let the next publication rebuild it.
					LogPrint (eLogError, "Destination: failed to regenerate LeaseSet2 encryption key of type ",
						(int)it.second->keyType);
					it.second->decryptor.reset ();
					continue;
				}
				it.second->CreateDecryptor ();
			}
		if (streaming) streaming->Start ();
	}

	bool ClientDestination::UpdateOfflineSignature (const i2p::data::PrivateKeys & keys)
	{
		auto run = m_PublicationRun.Load ();
		if (!run || !keys.IsOfflineSignature ()) return false;
		auto current = GetPrivateKeysSnapshot ();
		auto successor = current->RenewOffline (keys, i2p::util::GetSecondsSinceEpoch ());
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
		// Arm the rebuild before publication. Its callback waits for
		// commit under this same gate. A failed enqueue, stopped run
		// or stale read cannot replace the last usable signer.
		std::lock_guard lock (m_PublishMutex);
		if (m_PublicationRun.Load () != run || successor->OfflineExpiration () <= i2p::util::GetSecondsSinceEpoch ())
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
		return m_Keys.CompareExchangeStrong (current, std::move (successor));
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
			// streaming protocol
			if (toPort != m_LastPort || !m_LastStreamingDestination)
			{
				m_LastStreamingDestination = GetStreamingDestination (toPort);
				if (!m_LastStreamingDestination)
					m_LastStreamingDestination
						= GetDefaultStreamingDestination (); // if no destination on port use default
				m_LastPort = toPort;
			}
			if (m_LastStreamingDestination)
				m_LastStreamingDestination->HandleDataMessagePayload (fromPort, toPort, buf, length, from);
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
			if (m_DatagramDestination)
				m_DatagramDestination->HandleDataMessagePayload (fromPort, toPort, buf, length, buf[9], from);
			else
				LogPrint (eLogError, "Destination: Missing datagram destination");
			break;
		}
	}

	bool ClientDestination::DeliverLocalI2CPPayload (const uint8_t * payload, size_t len)
	{
		if ((!payload && len) || len < 10 || len > i2p::I2NP_MAX_MESSAGE_SIZE - 4) return false;
		if (GetService ().stopped ()) return false;
		const uint16_t toPort = bufbe16toh (payload + 6);
		const uint8_t protocol = payload[9];
		if (protocol == PROTOCOL_TYPE_STREAMING)
		{
			if (!GetStreamingDestination (toPort) && !GetDefaultStreamingDestination ()) return false;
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
				[weak, data = std::move (copy)] () mutable
				{
					auto self = weak.lock ();
					if (!self) return;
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

	void ClientDestination::CreateStream (
		StreamRequestComplete streamRequestComplete, const i2p::data::IdentHash & dest, uint16_t port)
	{
		if (!streamRequestComplete)
		{
			LogPrint (eLogError, "Destination: Request callback is not specified in CreateStream");
			return;
		}
		if (GetService ().stopped ())
		{
			streamRequestComplete (nullptr);
			return;
		}
		auto leaseSet = FindLeaseSet (dest);
		if (leaseSet)
		{
			// Creating the outgoing stream belongs on the destination
			// executor, not on a subscription or proxy caller thread.
			std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
			boost::asio::post (GetService (),
				[weak, streamRequestComplete, leaseSet, port] ()
				{
					auto s = weak.lock ();
					if (s && leaseSet && !leaseSet->IsIncompatibleCrypto ())
						streamRequestComplete (s->CreateStream (leaseSet, port));
					else
						streamRequestComplete (nullptr);
				});
		}
		else
		{
			std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
			RequestDestination (dest,
				[weak, streamRequestComplete, port] (std::shared_ptr<const i2p::data::LeaseSet> ls)
				{
					auto s = weak.lock ();
					if (s && ls && !ls->IsIncompatibleCrypto ())
						streamRequestComplete (s->CreateStream (ls, port));
					else
						streamRequestComplete (nullptr);
				});
		}
	}

	void ClientDestination::CreateStream (StreamRequestComplete streamRequestComplete,
		std::shared_ptr<const i2p::data::BlindedPublicKey> dest, uint16_t port)
	{
		if (!streamRequestComplete)
		{
			LogPrint (eLogError, "Destination: Request callback is not specified in CreateStream");
			return;
		}
		std::weak_ptr<ClientDestination> weak = GetSharedFromThis ();
		RequestDestinationWithEncryptedLeaseSet (dest,
			[weak, streamRequestComplete, port] (std::shared_ptr<i2p::data::LeaseSet> ls)
			{
				auto s = weak.lock ();
				if (s && ls && !ls->IsIncompatibleCrypto ())
					streamRequestComplete (s->CreateStream (ls, port));
				else
					streamRequestComplete (nullptr);
			});
	}

	namespace
	{
		// Heap-owned completion state for the legacy synchronous stream API.
		// The wait is sliced so a stopped executor or a bounded deadline can
		// never leave the caller blocked forever, while a late completion
		// still owns its result and never touches a stack frame.
		class StreamRequestWait
		{
		public:
			StreamRequestWait (boost::asio::io_context & service, std::chrono::steady_clock::time_point deadline)
				: m_Service (service)
				, m_Deadline (deadline)
			{
			}
			void notify_all () { m_Changed.notify_all (); }
			void abort ()
			{
				m_Aborted.store (true, std::memory_order_release);
				m_Changed.notify_all ();
			}
			template <typename Lock, typename Predicate> void wait (Lock & l, Predicate done)
			{
				while (!done ())
				{
					if (m_Aborted.load (std::memory_order_acquire) || m_Service.stopped ()
						|| std::chrono::steady_clock::now () >= m_Deadline)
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
			std::atomic<bool> m_Aborted { false };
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
		CreateStream (
			[state] (std::shared_ptr<i2p::stream::Stream> s)
			{
				std::lock_guard<std::mutex> l (state->mutex);
				state->stream = std::move (s);
				state->done = true;
				// Keep notification inside the lock while the completion owns
				// the heap state.
				state->waiter.notify_all ();
			},
			dest, port);
		// Publish both the result and completion under one mutex. Volatile
		// does not synchronize a caller with the destination's executor.
		auto & streamRequestComplete = state->waiter;
		std::unique_lock<std::mutex> l (state->mutex);
		auto & done = state->done;
		streamRequestComplete.wait (l, [&done] { return done; });
		const bool completed = done;
		auto stream = completed ? state->stream : nullptr;
		l.unlock ();
		if (!completed)
		{
			if constexpr (std::is_same_v<std::decay_t<Dest>, i2p::data::IdentHash>)
				CancelDestinationRequest (dest, false);
			else
				CancelDestinationRequestWithEncryptedLeaseSet (dest, false);
		}
		return stream;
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
		auto streaming = GetDefaultStreamingDestination ();
		if (!streaming) return nullptr;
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
		std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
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
		if (auto streaming = GetDefaultStreamingDestination ()) streaming->AcceptOnce (acceptor);
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::CreateStreamingDestination (
		uint16_t port, bool gzip)
	{
		auto dest = std::make_shared<i2p::stream::StreamingDestination> (GetSharedFromThis (), port, gzip);
		std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
		if (port)
			m_StreamingDestinationsByPorts[port] = dest;
		else // update default
			m_StreamingDestination = dest;
		return dest;
	}

	std::shared_ptr<i2p::stream::StreamingDestination> ClientDestination::RemoveStreamingDestination (uint16_t port)
	{
		if (!port) return nullptr;
		std::lock_guard<std::mutex> lock (m_StreamingDestinationsMutex);
		auto it = m_StreamingDestinationsByPorts.find (port);
		if (it == m_StreamingDestinationsByPorts.end ()) return nullptr;
		auto ret = it->second;
		m_StreamingDestinationsByPorts.erase (it);
		return ret;
	}

	std::shared_ptr<i2p::datagram::DatagramDestination> ClientDestination::CreateDatagramDestination (
		bool gzip, i2p::datagram::DatagramVersion version)
	{
		if (!m_DatagramDestination)
		{
			if (!GetNumRatchetInboundTags ())
				SetNumRatchetInboundTags (
					i2p::garlic::ECIESX25519_MAX_NUM_GENERATED_TAGS); // set max tags if not specified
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

	void ClientDestination::PersistTemporaryKeys (std::shared_ptr<i2p::crypto::LocalEncryptionKey> keys)
	{
		if (!keys) return;
		std::string ident = GetIdentHash ().ToBase32 ();
		std::string path = i2p::fs::DataDirPath ("destinations", ident + "." + std::to_string (keys->keyType) + ".dat");
		std::ifstream f (path, std::ifstream::binary);
		if (f)
		{
			size_t len = 0;
			if (keys->keyType == i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)
				len = 512;
			else if (keys->keyType == i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD)
			{
				f.seekg (0, std::ios::end);
				len = f.tellg ();
				f.seekg (0, std::ios::beg);
			}

			if (len == 512)
			{
				std::array<uint8_t, 256> pub { }, priv { };
				auto wipePriv = i2p::modern::ScopeExit ([&priv] { OPENSSL_cleanse (priv.data (), priv.size ()); });
				f.read (reinterpret_cast<char *> (pub.data ()), pub.size ());
				memcpy (keys->pub.data (), pub.data (), keys->pub.size ());
				f.read (reinterpret_cast<char *> (priv.data ()), priv.size ());
				memcpy (keys->priv.data (), priv.data (), keys->priv.size ());
			}
			else
			{
				f.read ((char *)keys->pub.data (), keys->pub.size ());
				f.read ((char *)keys->priv.data (), keys->priv.size ());
			}
			if (f)
				return;
			else
				LogPrint (eLogWarning, "Destination: Can't read keys from ", path);
		}

		LogPrint (eLogInfo, "Destination: Creating new temporary keys of type ", keys->keyType, " for address ", ident,
			".b32.i2p");
		keys->priv.assign (keys->priv.size (), 0);
		std::fill (keys->pub.begin (), keys->pub.end (), 0);
		if (!keys->GenerateKeys ())
		{
			// Persisting a zeroed pair would make the failure permanent and
			// publish an unusable key section on the next startup.
			LogPrint (eLogError, "Destination: failed to generate temporary keys of type ", (int)keys->keyType,
				" for address ", ident, ".b32.i2p");
			return;
		}

		// Keep the exact pub||priv layout the read path above expects. The
		// destination key file is secret material, so the writer replaces it
		// atomically with mode 0600 and a failed write leaves the previous
		// pair intact instead of truncating it.
		SecureBytes blob;
		blob.reserve (keys->pub.size () + keys->priv.size ());
		blob.append (keys->pub.data (), keys->pub.size ());
		blob.append (keys->priv.data (), keys->priv.size ());
		const auto artifactName = ident + "." + std::to_string (keys->keyType);
		const bool persisted
			= i2p::data::WriteArtifact (i2p::data::StorageArtifact::DestinationKeys, artifactName, blob.view ());
		if (!persisted)
			LogPrint (eLogError, "Destination: Can't persist temporary keys of type ", keys->keyType, " for address ",
				ident, ".b32.i2p");
	}

	void ClientDestination::CreateNewLeaseSet (const std::vector<std::shared_ptr<i2p::tunnel::InboundTunnel>> & tunnels)
	{
		const auto signing = GetPrivateKeysSnapshot ();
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
			if (SupportsEncryptionType (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL))
			{
				auto it = m_EncryptionKeys.find (i2p::data::CRYPTO_KEY_TYPE_ELGAMAL);
				// The LS1 wire signature field is sized by the identity's
				// signing key, but Sign() uses the b33/offline transient
				// signer when one is present. If the two lengths differ, the
				// signature write would run past the buffer and no peer could
				// verify the record either; refuse the LS1 instead of
				// publishing an invalid one.
				if (signing->GetSignatureLen () != GetIdentity ()->GetSignatureLen () || signing->IsOfflineSignature ())
				{
					LogPrint (eLogError,
						"Destination: The LS1 signature length does not match the identity; refusing to publish it");
					return;
				}
				leaseSet
					= std::make_shared<i2p::data::LocalLeaseSet> (GetIdentity (), it->second->pub.data (), tunnels);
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
			if (m_EncryptionKeys.empty ())
			{
				LogPrint (eLogError, "Destinations: No encryption keys");
				return;
			}

			i2p::data::LocalLeaseSet2::EncryptionKeys keySections;
			std::shared_ptr<const i2p::crypto::LocalEncryptionKey> preferredSection;
			for (const auto & it : m_EncryptionKeys)
			{
				// Do not publish a key whose generation or decryptor creation
				// failed: peers would select it and the handshake could not
				// complete.
				if (!SupportsEncryptionType (it.first))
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

			auto publishedTimestamp = i2p::util::GetSecondsSinceEpoch ();
			if (publishedTimestamp <= m_LastPublishedTimestamp)
			{
				LogPrint (eLogDebug, "Destination: LeaseSet update at the same second");
				publishedTimestamp++; // force newer timestamp
			}
			bool isPublishedEncrypted = GetLeaseSetType () == i2p::data::NETDB_STORE_TYPE_ENCRYPTED_LEASESET2;
			auto ls2
				= std::make_shared<i2p::data::LocalLeaseSet2> (i2p::data::NETDB_STORE_TYPE_STANDARD_LEASESET2, *signing,
					keySections, tunnels, IsPublic (), publishedTimestamp, isPublishedEncrypted, m_ServiceRecords);
			if (isPublishedEncrypted) // encrypt if type 5
			{
				if (m_LeaseSetSecretInvalid)
				{
					LogPrint (eLogError,
						"Destination: refusing encrypted LeaseSet publication because i2cp.leaseSetSecret was invalid");
					return;
				}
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
			m_LastPublishedTimestamp = publishedTimestamp;
		}
		if (!leaseSet || !leaseSet->GetBuffer ())
		{
			LogPrint (eLogError, "Destinations: Couldn't create local LeaseSet");
			return;
		}
		if (signedUntil && leaseSet->GetExpirationTime () >= static_cast<uint64_t> (signedUntil) * 1000) return;
		if (signing == GetPrivateKeysSnapshot ()) SetLeaseSet (leaseSet, signedUntil);
	}

	void ClientDestination::CleanupDestination ()
	{
		if (m_DatagramDestination) m_DatagramDestination->CleanUp ();
	}

	bool ClientDestination::Decrypt (
		const uint8_t * encrypted, uint8_t * data, i2p::data::CryptoKeyType preferredCrypto) const
	{
		// A type selected by the peer (ratchet static key type or
		// ElGamal/AES) must map to the same local key type. Falling back to
		// another type would combine a shared secret from the wrong static
		// key (or, worse, run the ElGamal and ratchet decoders on each
		// other's encodings).
		auto it = m_EncryptionKeys.find (preferredCrypto);
		if (it == m_EncryptionKeys.end () || !it->second || !it->second->decryptor)
		{
			LogPrint (eLogError, "Destination: No decryptor for encryption type ", (int)preferredCrypto);
			return false;
		}
		return it->second->decryptor->Decrypt (encrypted, data);
	}

	bool ClientDestination::SupportsEncryptionType (i2p::data::CryptoKeyType keyType) const
	{
		auto it = m_EncryptionKeys.find (keyType);
		// A key whose generation or decryptor creation failed must not be
		// advertised as supported: peers would select it and we could not
		// complete the handshake.
		return it != m_EncryptionKeys.end () && it->second && it->second->decryptor && !it->second->pub.empty ();
	}

	i2p::data::CryptoKeyType ClientDestination::GetRatchetsHighestCryptoType () const
	{
		// std::map is ordered by type ascending. Skip types that are not
		// usable for ratchets (ElGamal) or whose key/decryptor is missing.
		for (auto it = m_EncryptionKeys.rbegin (); it != m_EncryptionKeys.rend (); ++it)
		{
			if (it->first < i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD) return 0;
			if (it->second && it->second->decryptor && !it->second->pub.empty ()) return it->first;
		}
		return 0;
	}

	const uint8_t * ClientDestination::GetEncryptionPublicKey (i2p::data::CryptoKeyType keyType) const
	{
		auto it = m_EncryptionKeys.find (keyType);
		if (it != m_EncryptionKeys.end () && it->second && !it->second->pub.empty ()) return it->second->pub.data ();
		return nullptr;
	}

	void ClientDestination::ReadAuthKey (const std::string & group, const i2p::util::Mapping * params)
	{
		// Match Java RequestLeaseSetMessageHandler: the option names are
		// `i2cp.leaseSetClient.dh.<index>` or `...psk.<index>` starting at
		// zero with no gaps. Each value is base64 of a 32-byte auth key and
		// may carry a `name:` prefix. Reject malformed or unknown suffixes
		// without ever logging key material.
		constexpr size_t MAX_AUTH_KEYS = 32;
		const auto & options = params->GetOptions ();
		std::vector<i2p::data::AuthPublicKey> parsed;
		parsed.reserve (MAX_AUTH_KEYS);
		const std::string prefix = group + ".";
		for (const auto & option : options)
		{
			if (!option.first.starts_with (prefix)) continue;
			const std::string_view suffix (
				option.first.data () + prefix.size (), option.first.size () - prefix.size ());
			if (suffix.empty () || suffix.size () > 2 || (suffix.size () > 1 && suffix[0] == '0')
				|| std::any_of (suffix.begin (), suffix.end (), [] (char c) { return c < '0' || c > '9'; }))
			{
				LogPrint (eLogWarning, "Destination: Unexpected auth key option suffix");
				return;
			}
			const unsigned index = (suffix.size () == 2
					? 10u * static_cast<unsigned> (suffix[0] - '0') + static_cast<unsigned> (suffix[1] - '0')
					: static_cast<unsigned> (suffix[0] - '0'));
			if (index >= MAX_AUTH_KEYS)
			{
				LogPrint (eLogWarning, "Destination: Auth key option index exceeds the bound");
				return;
			}
		}
		for (size_t index = 0; index < MAX_AUTH_KEYS; ++index)
		{
			const std::string key = prefix + std::to_string (index);
			auto it = options.find (key);
			if (it == options.end ()) break;
			std::string_view value = it->second;
			const auto colon = value.find (':');
			if (colon != std::string_view::npos) value = value.substr (colon + 1);
			i2p::data::AuthPublicKey pubKey { };
			if (value.empty () || pubKey.FromBase64 (value) != i2p::data::AuthPublicKey::len)
			{
				// Reject the complete auth-key set: silently dropping one
				// entry would publish a different authorization set.
				LogPrint (eLogWarning, "Destination: Invalid auth key at option index ", index);
				return;
			}
			parsed.push_back (pubKey);
		}
		// Reject gaps or keys beyond the contiguous prefix (for example
		// dh.0 followed by dh.2) rather than silently ignoring them.
		for (const auto & option : options)
		{
			if (!option.first.starts_with (prefix)) continue;
			bool covered = false;
			for (size_t index = 0; index < parsed.size (); ++index)
			{
				if (option.first == prefix + std::to_string (index))
				{
					covered = true;
					break;
				}
			}
			if (!covered)
			{
				LogPrint (eLogWarning, "Destination: Auth key options must be contiguous from index zero");
				return;
			}
		}
		m_AuthKeys->insert (m_AuthKeys->end (), parsed.begin (), parsed.end ());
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

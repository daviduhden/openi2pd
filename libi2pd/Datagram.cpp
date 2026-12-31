/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Datagram.
 *
 * Serialises datagram1, datagram2 and datagram3 payloads into I2NP Data
 * messages and dispatches inbound Data, raw and protocol-specific
 * payloads to (protocol, port)-keyed receivers. Datagram2 signatures
 * cover the remote hash, flags, options, offline section and payload;
 * Datagram3 options use a bounded 16-bit-length-prefixed Mapping, and
 * per-peer sessions handle routing paths, LeaseSet refresh, send queues
 * and idle cleanup. The framing version is selected per send, and the
 * session queue/routing state is mutex-guarded for SAM sends from its
 * own socket threads.
 *
 */

#include <string.h>
#include <algorithm>
#include <span>
#include "Crypto.h"
#include "Log.h"
#include "TunnelBase.h"
#include "RouterContext.h"
#include "Destination.h"
#include "LeaseSetRefresh.h"
#include "Datagram.h"
#include <stdexcept>

namespace i2p
{
namespace datagram
{
	namespace
	{
		// All receiver tables are addressed by (protocol, port). SAM 3.3 keys
		// a subsession on its listen protocol so two subsessions may share a
		// port; the protocol is the high half to keep the map key bounded.
		// Protocol 0 is the catch-all on every table.
		constexpr uint32_t MakeReceiverKey (uint8_t protocol, uint16_t port)
		{
			return (static_cast<uint32_t> (protocol) << 16) | port;
		}

		// Retire replaced/removed slots outside registry locks. A
		// replacement deactivates without blocking so it cannot form a
		// callback/owner lock cycle; the in-flight dispatch already owns
		// a shared slot reference, so dropping the local vector cannot
		// release the callback target under the running invocation.
		template <typename SlotPtr> void DeactivateReplacedSlots (std::vector<SlotPtr> & slots)
		{
			for (auto & slot : slots)
				if (slot) slot->Deactivate ();
			slots.clear ();
		}

		// Destruction needs a stronger barrier than replacement: existing
		// slots are joined outside every lock, except when destruction runs
		// from inside a receiver callback where waiting would cycle.
		template <typename SlotPtr, typename Map> void DrainDestroyedSlots (SlotPtr & fallback, Map & slots)
		{
			if (fallback) fallback->DeactivateAndWait ();
			for (auto & entry : slots)
				if (entry.second && entry.second != fallback) entry.second->DeactivateAndWait ();
		}

		// Datagram2 offline section: expires(4) || transient key type(2) ||
		// transient public key || long-term signature (PrivateKeys::
		// CreateOfflineKeys). A shorter section cannot be parsed by the
		// receiver, so it is dropped instead of published as an unverifiable
		// datagram.
		bool IsCompleteOfflineSection (std::span<const uint8_t> offline, size_t ownerSignatureLen)
		{
			if (offline.size () < i2p::data::OFFLINE_SIGNATURE_HEADER_LENGTH) return false;
			std::unique_ptr<i2p::crypto::Verifier> verifier (i2p::data::IdentityEx::CreateVerifier (
				static_cast<i2p::data::SigningKeyType> (bufbe16toh (offline.data () + 4))));
			if (!verifier) return false;
			const size_t expected
				= i2p::data::OFFLINE_SIGNATURE_HEADER_LENGTH + verifier->GetPublicKeyLen () + ownerSignatureLen;
			return offline.size () >= expected;
		}

		// Signing failures are locally generated, but a broken provider would
		// otherwise log once per datagram.
		i2p::I2NPDropCounter g_SignatureFailures;
		// An unsupported framing request is a caller error; keep it
		// observable without letting a misbehaving subsession flood the log.
		i2p::I2NPDropCounter g_UnsupportedFraming;
		i2p::I2NPDropCounter g_InvalidOptions;

		// CreateDataMessage reserves 2 bytes for the NTCP header, writes
		// the 16-byte I2NP header and a 4-byte DataMessage length field,
		// then wraps the datagram in a gzip member. Verify the 61 KiB
		// direct ceiling fits the local 62708-byte I2NP message both for
		// the stored gzip form (23 bytes overhead) and for the zlib
		// worst-case compressed envelope (header + deflate bound).
		constexpr size_t DATAGRAM_DATA_MESSAGE_HEADER = 2 + I2NP_HEADER_SIZE + 4;
		constexpr size_t DATAGRAM_DEFLATE_BOUND (size_t len) noexcept
		{
			return len + (len >> 12) + (len >> 14) + (len >> 25) + 32;
		}
		static_assert (DATAGRAM_MAX_WIRE_SIZE + 23 + DATAGRAM_DATA_MESSAGE_HEADER <= I2NP_MAX_MESSAGE_SIZE,
			"The direct datagram wire ceiling must fit the stored DataMessage envelope");
		static_assert (
			DATAGRAM_DEFLATE_BOUND (DATAGRAM_MAX_WIRE_SIZE) + DATAGRAM_DATA_MESSAGE_HEADER <= I2NP_MAX_MESSAGE_SIZE,
			"The direct datagram wire ceiling must fit the compressed DataMessage envelope");
	}

	std::optional<size_t> DatagramPayloadLimit (
		DatagramVersion version, const i2p::data::PrivateKeys & keys, size_t identityBytes, size_t optionsBytes)
	{
		// Every framing is checked against the complete encoded wire
		// datagram ceiling, not just the payload length. Java checks the
		// final buffer after writing the signature (Datagram2), after
		// writing the payload (Datagram3) or after appending the payload
		// to Destination+Signature (I2PDatagramMaker).
		if (optionsBytes && optionsBytes < 2) return std::nullopt;
		if (version == eDatagramV3)
		{
			if (optionsBytes > DATAGRAM3_OPTIONS_CAPACITY) return std::nullopt;
			constexpr size_t header = 32 + 2; // fromHash + flags
			if (header > DATAGRAM_MAX_WIRE_SIZE || optionsBytes > DATAGRAM_MAX_WIRE_SIZE - header) return std::nullopt;
			return DATAGRAM_MAX_WIRE_SIZE - header - optionsBytes;
		}
		if (version != eDatagramV1 && version != eDatagramV2) return std::nullopt;
		if (version == eDatagramV1 && (keys.IsOfflineSignature () || optionsBytes)) return std::nullopt;
		if (optionsBytes > DATAGRAM2_OPTIONS_CAPACITY) return std::nullopt;
		if (!identityBytes || identityBytes > DATAGRAM_MAX_WIRE_SIZE) return std::nullopt;
		size_t overhead = identityBytes;
		const auto signature = keys.GetSignatureLen ();
		if (!signature || signature > DATAGRAM_MAX_WIRE_SIZE - overhead) return std::nullopt;
		overhead += signature;
		if (version == eDatagramV2)
		{
			// flags are always present; options include their 2-byte
			// Mapping length prefix, and the offline section precedes
			// the payload in both wire and signed data.
			if (DATAGRAM_MAX_WIRE_SIZE - overhead < 2) return std::nullopt;
			overhead += 2;
			if (optionsBytes > DATAGRAM_MAX_WIRE_SIZE - overhead) return std::nullopt;
			overhead += optionsBytes;
			if (keys.IsOfflineSignature ())
			{
				const auto offline = keys.GetOfflineSignature ().size ();
				if (offline > DATAGRAM_MAX_WIRE_SIZE - overhead) return std::nullopt;
				overhead += offline;
			}
		}
		return DATAGRAM_MAX_WIRE_SIZE - overhead;
	}

	uint64_t GetDatagramOptionRejections ()
	{
		return g_InvalidOptions.GetCount ();
	}

	// Datagram2/3 options are a Mapping prefixed by its 16-bit length. A
	// zero-length Mapping is valid (Java reads the length, then only
	// parses properties when it is non-zero). Java DataHelper.readProperties
	// with enforceOrder=true rejects truncated entries, empty or
	// non-increasing keys (String.compareTo on decoded UTF-16 units) and
	// duplicate keys, so validate the bytes strictly instead of using
	// Mapping::FromBuffer's permissive parser.
	bool ParseDatagramOptions (i2p::util::Mapping & options, const uint8_t * buf, size_t len, size_t & offset)
	{
		if (!buf || offset > len || len - offset < 2) return false;
		const size_t optionsLen = bufbe16toh (buf + offset);
		if (optionsLen > len - offset - 2) return false;
		i2p::util::Mapping parsed;
		const uint8_t * data = buf + offset + 2;
		size_t pos = 0;
		std::string_view previous;
		bool havePrevious = false;
		while (pos < optionsLen)
		{
			const size_t keyLen = data[pos++];
			if (keyLen > optionsLen - pos) return false;
			const std::string_view key (reinterpret_cast<const char *> (data + pos), keyLen);
			pos += keyLen;
			if (pos >= optionsLen || data[pos++] != '=') return false;
			if (pos >= optionsLen) return false;
			const size_t valueLen = data[pos++];
			if (valueLen > optionsLen - pos) return false;
			const std::string_view value (reinterpret_cast<const char *> (data + pos), valueLen);
			pos += valueLen;
			if (pos >= optionsLen || data[pos++] != ';') return false;
			// Java starts with an empty previous key, so the first key must
			// also be non-empty, and every following key strictly greater in
			// Java String.compareTo (UTF-16 code unit) order.
			if (key.empty () || (havePrevious && i2p::util::CompareUTF16 (previous, key) >= 0)) return false;
			if (!parsed.Insert (key, value)) return false;
			previous = key;
			havePrevious = true;
		}
		if (pos != optionsLen) return false;
		options = std::move (parsed);
		offset += 2 + optionsLen;
		return true;
	}

	DatagramDestination::DatagramDestination (
		std::shared_ptr<i2p::client::ClientDestination> owner, bool gzip, DatagramVersion version)
		: m_Owner (owner)
		, m_Gzip (gzip)
		, m_Version (version)
	{
		if (m_Gzip) m_Deflator.reset (new i2p::data::GzipDeflator);
	}

	DatagramDestination::~DatagramDestination ()
	{
		// Deactivate and drain receivers before session teardown so an
		// in-flight callback cannot race the maps being destroyed.
		// The last strong reference is gone. Registrations can no longer
		// promote their weak owner. Drain in place without allocating.
		DrainDestroyedSlots (m_DefaultReceiver, m_ReceiversByProtocolPorts);
		DrainDestroyedSlots (m_DefaultHashReceiver, m_HashReceiversByProtocolPorts);
		DrainDestroyedSlots (m_DefaultRawReceiver, m_RawReceiversByProtocolPorts);
		Stop ();
	}

	void DatagramDestination::Stop ()
	{
		// A SAM socket can retain both the old destination and a session.
		// Retire that generation even when neither destructor can run yet.
		decltype (m_Sessions) retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			m_Stopped.store (true, std::memory_order_release);
			for (auto & item : m_Sessions) item.second->Retire ();
			retired.swap (m_Sessions);
		}
	}

	bool DatagramDestination::SendDatagramTo (const uint8_t * payload, size_t len,
		const i2p::data::IdentHash & identity, uint16_t fromPort, uint16_t toPort, DatagramVersion version,
		DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return false;
		auto session = GetSession (identity);
		const bool admitted = SendDatagram (session, payload, len, fromPort, toPort, nullptr, version, delivery);
		FlushSendQueue (session);
		return admitted;
	}

	bool DatagramDestination::SendRawDatagramTo (const uint8_t * payload, size_t len,
		const i2p::data::IdentHash & identity, uint16_t fromPort, uint16_t toPort, uint8_t protocol,
		DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return false;
		auto session = ObtainSession (identity);
		const bool admitted = SendRawDatagram (session, payload, len, fromPort, toPort, protocol, delivery);
		FlushSendQueue (session);
		return admitted;
	}

	std::shared_ptr<DatagramSession> DatagramDestination::GetSession (const i2p::data::IdentHash & ident)
	{
		return ObtainSession (ident);
	}

	bool DatagramDestination::SendDatagram (std::shared_ptr<DatagramSession> session, const uint8_t * payload,
		size_t len, uint16_t fromPort, uint16_t toPort, const i2p::util::Mapping * options, DatagramVersion version,
		DatagramDelivery delivery)
	{
		if (m_Stopped.load (std::memory_order_acquire) || (!payload && len) || len > MAX_DATAGRAM_SIZE
			|| delivery.Expired ()) return false;
		// Empty datagrams are valid; signing backends still receive a
		// backed pointer so their empty-range operations remain defined.
		static constexpr uint8_t emptyPayload = 0;
		if (!payload) payload = &emptyPayload;
		if (session)
		{
			// The framing is selected per send. The session's version is only
			// the default: a DATAGRAM3 SAM subsession must not inherit the
			// Datagram1 framing that created the shared destination.
			const auto framing = ResolveDatagramVersion (version, session->GetVersion ());
			if (!IsDatagramVersionSupported (framing))
			{
				if (g_UnsupportedFraming.Record ())
					LogPrint (eLogError, "Datagram: datagram type ", (int)framing, " is not supported (",
						g_UnsupportedFraming.GetCount (), " such sends dropped)");
				return false;
			}
			// Datagram1 has no options block (I2PDatagramMaker), and
			// Datagram2/3 omit empty options. Reject non-empty options for
			// Datagram1 instead of silently dropping them; a nonempty map
			// must fit in full before signing or building a message.
			if (framing == eDatagramV1 && options && !options->IsEmpty ())
			{
				if (g_InvalidOptions.Record ())
					LogPrint (eLogWarning, "Datagram: rejected options (", g_InvalidOptions.GetCount (), " drops)");
				return false;
			}
			std::vector<uint8_t> optionsBuf;
			if (framing != eDatagramV1 && options && !options->IsEmpty ())
			{
				optionsBuf.resize (framing == eDatagramV2 ? DATAGRAM2_OPTIONS_CAPACITY : DATAGRAM3_OPTIONS_CAPACITY);
				const auto bytes = options->ToBufferExact (optionsBuf);
				if (!bytes)
				{
					if (g_InvalidOptions.Record ())
						LogPrint (eLogWarning, "Datagram: rejected options (", g_InvalidOptions.GetCount (), " drops)");
					return false;
				}
				optionsBuf.resize (*bytes);
			}
			// A cached sender can outlive an idle identity rotation. Frame
			// the sender and sign the payload from one immutable snapshot.
			const auto signing = m_Owner->GetPrivateKeysSnapshot ();
			if (!signing) return false;
			const auto & keys = *signing;
			const auto sender = keys.GetPublic ();
			if (!sender || sender->GetIdentHash () != session->m_LocalIdent || session->m_LocalDestination != m_Owner)
				return false;
			const auto limit = DatagramPayloadLimit (framing, keys, sender->GetFullLen (), optionsBuf.size ());
			if (!limit || len > *limit) return false;
			std::vector<uint8_t> from;
			if (framing != eDatagramV3)
			{
				from.resize (sender->GetFullLen ());
				if (from.empty () || sender->ToBuffer (from.data (), from.size ()) != from.size ()) return false;
			}
			std::shared_ptr<I2NPMessage> msg;
			switch (framing)
			{
			case eDatagramV3:
			{
				uint8_t flags[] = { 0x00, 0x03 }; // datagram3, no options
				if (!optionsBuf.empty ())
				{
					flags[1] |= DATAGRAM3_FLAG_OPTIONS;
					msg = CreateDataMessage ({ { sender->GetIdentHash (), 32 }, { flags, 2 },
												 { optionsBuf.data (), optionsBuf.size () }, { payload, len } },
						fromPort, toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3, false); // datagram3
				}
				else
					msg = CreateDataMessage (
						{ { sender->GetIdentHash (), 32 }, { flags, 2 }, { payload, len } }, fromPort,
						toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3, false); // datagram3
				break;
			}
			case eDatagramV1:
			{
				// Java I2PDatagramMaker rejects offline destinations: Datagram1 has
				// no offline signature section (I2PDatagramMaker.java:49-52).
				if (keys.IsOfflineSignature ())
				{
					LogPrint (eLogError, "Datagram: datagram1 doesn't support offline signature");
					break;
				}
				std::vector<uint8_t> signature (keys.GetSignatureLen ());
				if (signature.empty ())
				{
					LogPrint (eLogError, "Datagram: no usable signing key for datagram1");
					break;
				}
				std::span<const uint8_t> message (payload, len);
				uint8_t hash[32];
				if (keys.GetPublic ()->GetSigningKeyType () == i2p::data::SIGNING_KEY_TYPE_DSA_SHA1)
				{
					if (!SHA256 (payload, len, hash)) break;
					message = hash;
				}
				if (!keys.SignVerified (message, signature))
				{
					if (g_SignatureFailures.Record ())
						LogPrint (eLogError, "Datagram: datagram1 signing failed, message dropped (",
							g_SignatureFailures.GetCount (), " failures)");
					break;
				}
				msg = CreateDataMessage (
					{ { from.data (), from.size () }, { signature.data (), signature.size () }, { payload, len } },
					fromPort, toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM, !session->IsRatchets ()); // datagram1
				break;
			}
			case eDatagramV2:
			{
				// Datagram2.java make(): Destination || flags || options || offline
				// section || payload || signature. The signature covers toHash ||
				// flags || options || offline section || payload; the toHash is not
				// transmitted.
				bool isOfflineSignature = keys.IsOfflineSignature ();
				uint8_t flags[2]
					= { 0x00, (uint8_t)(0x02 | (isOfflineSignature ? DATAGRAM2_FLAG_OFFLINE_SIGNATURE : 0)) };
				if (!optionsBuf.empty ()) flags[1] |= DATAGRAM2_FLAG_OPTIONS;
				i2p::SecureBytes offlineSignature;
				if (isOfflineSignature)
				{
					offlineSignature = keys.GetOfflineSignature ();
					if (!IsCompleteOfflineSection (offlineSignature.view (), keys.GetPublic ()->GetSignatureLen ()))
					{
						LogPrint (eLogError, "Datagram: malformed offline signature section");
						break;
					}
				}
				std::vector<uint8_t> signedData;
				signedData.reserve (32 + 2 + optionsBuf.size () + offlineSignature.size () + len);
				signedData.insert (
					signedData.end (), session->GetRemoteIdent ().data (), session->GetRemoteIdent ().data () + 32);
				signedData.insert (signedData.end (), flags, flags + 2);
				signedData.insert (signedData.end (), optionsBuf.begin (), optionsBuf.end ());
				signedData.insert (signedData.end (), offlineSignature.begin (), offlineSignature.end ());
				if (len) signedData.insert (signedData.end (), payload, payload + len);
				std::vector<uint8_t> signature (keys.GetSignatureLen ());
				if (!signature.empty ())
				{
					if (!keys.SignVerified (signedData, signature))
					{
						if (g_SignatureFailures.Record ())
							LogPrint (eLogError, "Datagram: datagram2 signing failed, message dropped (",
								g_SignatureFailures.GetCount (), " failures)");
						break;
					}
					msg = CreateDataMessage (
						{ { from.data (), from.size () }, { flags, 2 }, { optionsBuf.data (), optionsBuf.size () },
							{ offlineSignature.data (), offlineSignature.size () }, { payload, len },
							{ signature.data (), signature.size () } },
						fromPort, toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM2, false); // datagram2
				}
				break;
			}
			default: LogPrint (eLogError, "Datagram: datagram type ", (int)framing, " is not supported");
			}
			return msg && session->SendMsg (std::move (msg), delivery);
		}
		return false;
	}

	bool DatagramDestination::SendRawDatagram (std::shared_ptr<DatagramSession> session, const uint8_t * payload,
		size_t len, uint16_t fromPort, uint16_t toPort, uint8_t protocol, DatagramDelivery delivery)
	{
		if (m_Stopped.load (std::memory_order_acquire) || (!payload && len) || len > MAX_DATAGRAM_SIZE
			|| delivery.Expired ()) return false;
		static constexpr uint8_t emptyPayload = 0;
		if (!payload) payload = &emptyPayload;
		if (session && session->m_LocalDestination == m_Owner)
		{
			// Protocol 0 (I2CP "any") is a valid per-message value and must not
			// be rewritten to 18; callers that want the default pass
			// DATAGRAM_RAW_PROTOCOL explicitly.
			auto msg = CreateDataMessage ({ { payload, len } }, fromPort, toPort, protocol, !session->IsRatchets ());
			return msg && session->SendMsg (std::move (msg), delivery);
		}
		return false;
	}

	void DatagramDestination::FlushSendQueue (std::shared_ptr<DatagramSession> session)
	{
		if (session && session->m_LocalDestination == m_Owner && !m_Stopped.load (std::memory_order_acquire))
			session->FlushSendQueue ();
	}

	std::shared_ptr<const i2p::data::LeaseSet> DatagramDestination::FindSenderLeaseSet (
		const i2p::data::IdentHash & ident) const
	{
		const auto session = FindSession (ident);
		auto previous = session ? session->GetRemoteLeaseSet () : nullptr;
		const bool blinded = i2p::client::NeedsBlindedRefresh (previous.get (), ident);
		auto current = m_Owner->FindLeaseSet (ident, blinded, false);
		if (i2p::client::CanUsePeerLeaseSet (*m_Owner, previous.get (), current.get ())
			&& current->GetIdentHash () == ident)
			return current;
		return previous && !previous->IsExpired () && m_Owner->IsLeaseSetAuthorized (*previous) ? previous : nullptr;
	}

	void DatagramDestination::HandleDatagram (uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len,
		i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		// Datagram1 authentication is two-sided and deliberately strict. A
		// ratchet session that already proved the sender is accepted only
		// when its static key is the one the cached LeaseSet advertises;
		// otherwise the embedded identity's own signature over the payload is
		// the only authority. A static-key mismatch is fatal rather than
		// falling back to the signature, because then the LeaseSet and the
		// live session disagree about who the peer is. A newly observed peer
		// inherits the framing of this datagram; an existing session keeps
		// its own outgoing version.
		i2p::data::IdentityEx identity;
		size_t identityLen = identity.FromBuffer (buf, len);
		if (!identityLen) return;
		const uint8_t * signature = buf + identityLen;
		size_t headerLen = identityLen + identity.GetSignatureLen ();
		if (headerLen > len) return;

		std::shared_ptr<const i2p::data::LeaseSet> ls;
		bool verified = false;
		if (from)
		{
			if (auto sender = from->GetDestinationIdentity (); sender && *sender != identity.GetIdentHash ()) return;
			ls = FindSenderLeaseSet (identity.GetIdentHash ());
			if (ls)
			{
				const auto remoteKey = from->GetRemoteStaticKeyIdentity ();
				if (ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ())
					&& from->MatchOrSetDestination (identity.GetIdentHash ()))
					verified = true;
				else
				{
					LogPrint (eLogError, "Datagram: Datagram1 sender does not match the ratchet session");
					return;
				}
			}
		}
		if (!verified)
		{
			if (identity.GetSigningKeyType () == i2p::data::SIGNING_KEY_TYPE_DSA_SHA1)
			{
				uint8_t hash[32];
				SHA256 (buf + headerLen, len - headerLen, hash);
				verified = identity.Verify (hash, 32, signature);
			}
			else
				verified = identity.Verify (buf + headerLen, len - headerLen, signature);
		}

		if (verified)
		{
			auto session = ObtainSession (identity.GetIdentHash (), eDatagramV1);
			if (!session)
			{
				LogPrint (eLogWarning, "DatagramDestination: session table is full, dropping Datagram1");
				return;
			}
			if (ls) session->SetRemoteLeaseSet (ls);
			session->Ack ();
			// Datagram1 framing is carried by protocol 17, so a receiver
			// registered for another style on the same port is not eligible.
			auto r = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM);
			if (r)
				r->Invoke (identity, i2p::client::PROTOCOL_TYPE_DATAGRAM, fromPort, toPort,
					buf + headerLen, len - headerLen, nullptr);
			else
				LogPrint (eLogWarning, "DatagramDestination: no receiver for port ", toPort);
		}
		else
			LogPrint (eLogWarning, "Datagram signature verification failed");
	}

	void DatagramDestination::HandleRawDatagram (uint8_t protocol, uint16_t fromPort, uint16_t toPort,
		const uint8_t * buf, size_t len, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		// I2CP forwards the payload protocol byte verbatim, and the OS-level
		// "unspecified" value 0xff reaches us from a peer or a local UDP
		// client. Java maps it to PROTO_UNSPECIFIED (0) before selecting a
		// listener.
		if (protocol == 0xff) protocol = 0;
		// Streaming (6) and the typed datagram protocols are never raw
		// payloads. Java's SAM 3.3 PrimarySession refuses to route them to a
		// RAW subsession and a catch-all (protocol 0) registration must not
		// capture them either.
		if (IsReservedRawProtocol (protocol))
		{
			LogPrint (eLogWarning, "DatagramDestination: protocol ", (int)protocol, " is not a raw payload");
			return;
		}
		auto r = FindRawReceiver (toPort, protocol);
		if (r)
		{
			// RAW has no sender field. Only a previously bound inbound
			// session can supply the peer, and its lock must be released
			// before entering a receiver callback.
			const auto peer = from ? from->GetDestinationIdentity () : std::nullopt;
			r->Invoke (peer ? &*peer : nullptr, protocol, fromPort, toPort, buf, len);
		}
		else
			LogPrint (eLogWarning, "DatagramDestination: no receiver for raw datagram protocol ", (int)protocol,
				" port ", toPort);
	}

	void DatagramDestination::HandleDatagram2 (uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len,
		i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		// Datagram2.java MIN_DGRAM_SIZE = 387 + 2 + 40
		if (len < 429)
		{
			LogPrint (eLogWarning, "Datagram: datagram2 is too short ", len);
			return;
		}
		i2p::data::IdentityEx identity;
		size_t identityLen = identity.FromBuffer (buf, len);
		if (!identityLen || identityLen + 2 > len) return;
		const uint8_t * flags = buf + identityLen;
		if ((flags[1] & 0x0f) != 0x02) // Datagram2.java VERSION_MASK/VERSION
		{
			LogPrint (eLogWarning, "Datagram: datagram2 bad version ", (int)(flags[1] & 0x0f));
			return;
		}

		std::shared_ptr<const i2p::data::LeaseSet> ls;
		if (from)
		{
			if (auto sender = from->GetDestinationIdentity (); sender && *sender != identity.GetIdentHash ()) return;
			ls = FindSenderLeaseSet (identity.GetIdentHash ());
			const auto remoteKey = from->GetRemoteStaticKeyIdentity ();
			if (ls && !ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
			{
				LogPrint (eLogError, "Datagram: Datagram2 sender does not match the ratchet session");
				return;
			}
		}

		size_t offset = identityLen + 2;
		bool hasOptions = false;
		// Per-call options: the receiver may hold the pointer for the
		// duration of the callback only, and a member would be overwritten by
		// the next datagram while the callback still runs.
		i2p::util::Mapping options;
		if (flags[1] & DATAGRAM2_FLAG_OPTIONS)
		{
			if (!ParseDatagramOptions (options, buf, len, offset))
			{
				LogPrint (eLogWarning, "Datagram: datagram2 can't read options");
				return;
			}
			// Java Datagram2.load() leaves options null for a zero-length
			// options block.
			hasOptions = !options.IsEmpty ();
		}
		if (offset > len)
		{
			LogPrint (eLogWarning, "Datagram: datagram2 is too short ", len, " expected ", offset);
			return;
		}

		// The offline section is part of the signed data and must be
		// validated even when the ratchet session's static key already
		// matched the sender's LeaseSet. Datagram2.java always verifies it
		// and rejects expired delegations.
		std::shared_ptr<i2p::crypto::Verifier> transientVerifier;
		if (flags[1] & DATAGRAM2_FLAG_OFFLINE_SIGNATURE)
		{
			transientVerifier = i2p::data::ProcessOfflineSignature (&identity, buf, len, offset, true);
			if (!transientVerifier)
			{
				LogPrint (eLogWarning, "Datagram: datagram2 offline signature failed");
				return;
			}
		}
		size_t signatureLen = transientVerifier ? transientVerifier->GetSignatureLen () : identity.GetSignatureLen ();
		if (offset > len || signatureLen > len - offset)
		{
			LogPrint (eLogWarning, "Datagram: datagram2 is too short ", len, " expected ", offset + signatureLen);
			return;
		}
		// signed data = destination hash (not transmitted) || flags ||
		// options || offline section || payload
		if (len < identityLen + signatureLen) return;
		std::vector<uint8_t> signedData (32 + len - identityLen - signatureLen);
		memcpy (signedData.data (), m_Owner->GetIdentity ()->GetIdentHash (), 32);
		memcpy (signedData.data () + 32, buf + identityLen, len - identityLen - signatureLen);
		const uint8_t * signature = buf + len - signatureLen;
		bool verified = transientVerifier
			? transientVerifier->Verify (signedData.data (), signedData.size (), signature)
			: identity.Verify (signedData.data (), signedData.size (), signature);
		if (!verified)
		{
			LogPrint (eLogWarning, "Datagram: datagram2 signature verification failed");
			return;
		}

		if (ls && from && !from->MatchOrSetDestination (identity.GetIdentHash ())) return;
		auto session = ObtainSession (identity.GetIdentHash (), eDatagramV2);
		if (session)
		{
			if (ls) session->SetRemoteLeaseSet (ls);
			session->Ack ();
		}
		auto r = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM2);
		if (r)
			r->Invoke (identity, i2p::client::PROTOCOL_TYPE_DATAGRAM2, fromPort, toPort,
				buf + offset, len - offset - signatureLen, hasOptions ? &options : nullptr);
		else
			LogPrint (eLogWarning, "DatagramDestination: no receiver for port ", toPort);
	}

	void DatagramDestination::HandleDatagram3 (uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len,
		i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		if (len < 34)
		{
			LogPrint (eLogWarning, "Datagram: datagram3 is too short ", len);
			return;
		}
		// Datagram3 is explicitly unauthenticated (proposal 163 / datagrams
		// spec). When it arrives through a ratchet session the router can
		// additionally validate the sender, but legacy/raw delivery must
		// still hand the hash to a HashReceiver. Datagram3.java load() itself
		// does not require a session or a cached LeaseSet.
		const uint8_t * flags = buf + 32;
		if ((flags[1] & 0x0f) != 0x03) // Datagram3.java VERSION_MASK/VERSION
		{
			LogPrint (eLogWarning, "Datagram: datagram3 bad version ", (int)(flags[1] & 0x0f));
			return;
		}
		i2p::data::IdentHash ident (buf);
		// If the ratchet session already established the peer destination,
		// the unauthenticated sender hash must not contradict it. Read the
		// destination as one value snapshot rather than a borrowed pointer.
		if (from)
		{
			if (const auto destination = from->GetDestinationIdentity ())
			{
				if (*destination != ident)
				{
					LogPrint (eLogError, "Datagram: Datagram3 sender hash mismatch");
					return;
				}
			}
		}
		size_t offset = 34;
		bool hasOptions = false;
		i2p::util::Mapping options;
		if (flags[1] & DATAGRAM3_FLAG_OPTIONS)
		{
			if (!ParseDatagramOptions (options, buf, len, offset))
			{
				LogPrint (eLogWarning, "Datagram: datagram3 can't read options");
				return;
			}
			// Java Datagram3.load() leaves options null for a zero-length
			// options block.
			hasOptions = !options.IsEmpty ();
		}
		if (offset > len)
		{
			LogPrint (eLogWarning, "Datagram: datagram3 is too short ", len, " expected ", offset);
			return;
		}

		// First contact has no cached LeaseSet. Datagram3 deliberately
		// carries only an unauthenticated sender hash, so deliver it to the
		// HashReceiver without forcing a lookup; a cached LeaseSet (or a
		// ratchet session) can still be used for the optional extra checks
		// above.
		std::shared_ptr<DatagramSession> session;
		auto ls = from ? FindSenderLeaseSet (ident) : nullptr;
		if (from && ls)
		{
			const auto remoteKey = from->GetRemoteStaticKeyIdentity ();
			if (!ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ())
				|| !from->MatchOrSetDestination (ident))
			{
				LogPrint (eLogError, "Datagram: Datagram3 sender does not match the ratchet session");
				return;
			}
			session = ObtainSession (ident, eDatagramV3);
			if (session) session->SetRemoteLeaseSet (ls);
		}

		auto r = FindHashReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3);
		if (r)
			r->Invoke (ident, fromPort, toPort, buf + offset, len - offset, hasOptions ? &options : nullptr);
		else
		{
			// Internal consumers such as the torrent tracker still use the
			// full-identity callback. Promote only after ratchet-session
			// authentication; a cached LeaseSet or hash alone is never proof
			// of the sender's identity.
			auto receiver = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3);
			if (receiver && from && ls)
				receiver->Invoke (*ls->GetIdentity (), i2p::client::PROTOCOL_TYPE_DATAGRAM3, fromPort, toPort,
					buf + offset, len - offset, hasOptions ? &options : nullptr);
			else
				LogPrint (eLogWarning, "DatagramDestination: no hash receiver or cached identity for port ", toPort);
		}
		if (session) session->Ack ();
	}

	DatagramDestination::ProtocolReceiver DatagramDestination::IgnoreProtocol (const Receiver & receiver)
	{
		if (!receiver) return { };
		return [receiver] (const i2p::data::IdentityEx & from, uint8_t, uint16_t fromPort, uint16_t toPort,
				   const uint8_t * buf, size_t len, const i2p::util::Mapping * options) {
			receiver (from, fromPort, toPort, buf, len, options);
		};
	}

	DatagramDestination::PeerRawReceiver DatagramDestination::IgnoreRawPeer (const RawReceiver & receiver)
	{
		if (!receiver) return { };
		return [receiver] (const i2p::data::IdentHash *, uint8_t protocol, uint16_t fromPort, uint16_t toPort,
				   const uint8_t * buf, size_t len) { receiver (protocol, fromPort, toPort, buf, len); };
	}

	std::pair<DatagramDestination::ReceiverRegistration, DatagramDestination::ReceiverRegistration>
	DatagramDestination::ClaimTunnelReceivers (const Receiver & receiver, const RawReceiver & raw, uint16_t port)
	{
		return ClaimTunnelReceiversWithPeer (IgnoreProtocol (receiver), IgnoreRawPeer (raw), port);
	}

	std::pair<DatagramDestination::ReceiverRegistration, DatagramDestination::ReceiverRegistration>
	DatagramDestination::ClaimTunnelReceiversWithPeer (
		const ProtocolReceiver & receiver, const PeerRawReceiver & raw, uint16_t port)
	{
		auto owner = weak_from_this ();
		if (owner.expired () || !receiver || !raw) throw std::logic_error ("Invalid UDP tunnel owner");
		auto slot = std::make_shared<detail::ReceiverSlot<ProtocolReceiver>> (receiver, true);
		auto plain = std::make_shared<detail::ReceiverSlot<PeerRawReceiver>> (raw, true);
		const auto key = MakeReceiverKey (0, port);
		{
			std::lock_guard lock (m_ReceiversMutex);
			if (m_Stopped.load (std::memory_order_acquire)) throw std::logic_error ("Datagram destination stopped");
			const auto samePort = [port] (const auto & entry) { return (entry.first & 0xffffU) == port; };
			if ((!port && (m_DefaultReceiver || m_DefaultRawReceiver || m_DefaultHashReceiver))
				|| std::ranges::any_of (m_ReceiversByProtocolPorts, samePort)
				|| std::ranges::any_of (m_RawReceiversByProtocolPorts, samePort)
				|| std::ranges::any_of (m_HashReceiversByProtocolPorts, samePort))
				throw std::logic_error ("UDP tunnel receiver in use");
			const auto inserted = m_RawReceiversByProtocolPorts.emplace (key, plain);
			if (port)
			{
				try
				{
					m_ReceiversByProtocolPorts.emplace (key, slot);
				}
				catch (...)
				{
					m_RawReceiversByProtocolPorts.erase (inserted.first);
					throw;
				}
			}
			else
			{
				m_DefaultReceiver = slot;
				m_DefaultRawReceiver = plain;
			}
		}
		return { ReceiverRegistration (owner, slot, port, ReceiverRegistration::Kind::Identity),
			ReceiverRegistration (owner, plain, port, ReceiverRegistration::Kind::Raw) };
	}

	bool DatagramDestination::TunnelClaimedLocked (uint16_t port) const
	{
		const auto key = MakeReceiverKey (0, port);
		if (!port && m_DefaultReceiver && m_DefaultReceiver->IsTunnel ()) return true;
		const auto identity = m_ReceiversByProtocolPorts.find (key);
		if (identity != m_ReceiversByProtocolPorts.end () && identity->second->IsTunnel ()) return true;
		const auto raw = m_RawReceiversByProtocolPorts.find (key);
		return raw != m_RawReceiversByProtocolPorts.end () && raw->second->IsTunnel ();
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::SetReceiver (
		const Receiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterReceiver (receiver, port, protocol, false);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::ClaimReceiver (
		const Receiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterReceiver (receiver, port, protocol, true);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::RegisterReceiver (
		const Receiver & receiver, uint16_t port, uint8_t protocol, bool exclusive)
	{
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		if (exclusive && !receiver) return { };
		auto slot = std::make_shared<detail::ReceiverSlot<ProtocolReceiver>> (IgnoreProtocol (receiver), false, exclusive);
		std::vector<ReceiverSlotPtr> retired;
		{
			std::lock_guard<std::mutex> lock (m_ReceiversMutex);
			if (m_Stopped.load (std::memory_order_acquire) || TunnelClaimedLocked (port)) return { };
			// A resolver accepts every verified identity framing.
			// A style-specific listener must not divert its replies.
			if (port && exclusive && !protocol && std::ranges::any_of (m_ReceiversByProtocolPorts,
					[port] (const auto & entry) { return (entry.first & 0xffffU) == port; }))
				return { };
			if (port && protocol)
			{
				const auto all = m_ReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
				if (all != m_ReceiversByProtocolPorts.end () && all->second->IsExclusive ()) return { };
			}
			if (port || protocol)
			{
				// A (protocol, port) registration stays keyed by both fields. It
				// is never promoted to the destination-wide fallback: Java only
				// falls back to an explicitly registered (PROTO_ANY, PORT_ANY)
				// listener, and promoting would disclose one subsession's traffic
				// to another.
				const auto key = MakeReceiverKey (protocol, port);
				auto it = m_ReceiversByProtocolPorts.find (key);
				if (it != m_ReceiversByProtocolPorts.end ())
				{
					if (exclusive || it->second->IsExclusive ()) return { };
					retired.push_back (std::move (it->second));
				}
				m_ReceiversByProtocolPorts[key] = slot;
			}
			else
			{
				if (m_DefaultReceiver && (exclusive || m_DefaultReceiver->IsExclusive ())) return { };
				if (m_DefaultReceiver) retired.push_back (std::move (m_DefaultReceiver));
				m_DefaultReceiver = slot;
			}
		}
		DeactivateReplacedSlots (retired);
		return ReceiverRegistration (std::move (owner), slot, port, ReceiverRegistration::Kind::Identity, protocol);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::SetHashReceiver (
		const HashReceiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterHashReceiver (receiver, port, protocol, false);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::ClaimHashReceiver (
		const HashReceiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterHashReceiver (receiver, port, protocol, true);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::RegisterHashReceiver (
		const HashReceiver & receiver, uint16_t port, uint8_t protocol, bool exclusive)
	{
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		if (exclusive && !receiver) return { };
		auto slot = std::make_shared<detail::ReceiverSlot<HashReceiver>> (receiver, false, exclusive);
		std::vector<HashReceiverSlotPtr> retired;
		{
			std::lock_guard lock (m_ReceiversMutex);
			if (m_Stopped.load (std::memory_order_acquire) || TunnelClaimedLocked (port)) return { };
			if (port || protocol)
			{
				const auto key = MakeReceiverKey (protocol, port);
				auto it = m_HashReceiversByProtocolPorts.find (key);
				if (it != m_HashReceiversByProtocolPorts.end ())
				{
					if (exclusive || it->second->IsExclusive ()) return { };
					retired.push_back (std::move (it->second));
				}
				m_HashReceiversByProtocolPorts[key] = slot;
			}
			else
			{
				if (m_DefaultHashReceiver && (exclusive || m_DefaultHashReceiver->IsExclusive ())) return { };
				if (m_DefaultHashReceiver) retired.push_back (std::move (m_DefaultHashReceiver));
				m_DefaultHashReceiver = slot;
			}
		}
		DeactivateReplacedSlots (retired);
		return ReceiverRegistration (std::move (owner), slot, port, ReceiverRegistration::Kind::Hash, protocol);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::SetRawReceiver (
		const RawReceiver & receiver, uint16_t port)
	{
		// Retain the historical fallback for replaceable listeners.
		return SetRawReceiver (receiver, port, 0);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::SetRawReceiver (
		const RawReceiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterRawReceiver (receiver, port, protocol, false);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::ClaimRawReceiver (
		const RawReceiver & receiver, uint16_t port, uint8_t protocol)
	{
		return RegisterRawReceiver (receiver, port, protocol, true);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::RegisterRawReceiver (
		const RawReceiver & receiver, uint16_t port, uint8_t protocol, bool exclusive)
	{
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		if (exclusive && !receiver) return { };
		if (IsReservedRawProtocol (protocol))
		{
			// Streaming and the typed datagram protocols are consumed by their
			// own handlers, so such a registration could never receive
			// anything; refusing it keeps the rejection observable to SAM.
			LogPrint (eLogWarning, "DatagramDestination: protocol ", (int)protocol, " is not a raw receiver protocol");
			return { };
		}
		auto slot = std::make_shared<detail::ReceiverSlot<PeerRawReceiver>> (IgnoreRawPeer (receiver), false, exclusive);
		RawReceiverSlotPtr retired;
		{
			std::lock_guard lock (m_ReceiversMutex);
			if (m_Stopped.load (std::memory_order_acquire) || TunnelClaimedLocked (port)) return { };
			const auto key = MakeReceiverKey (protocol, port);
			auto it = m_RawReceiversByProtocolPorts.find (key);
			if (it != m_RawReceiversByProtocolPorts.end ())
			{
				if (exclusive || it->second->IsExclusive ()) return { };
				retired = std::move (it->second);
			}
			m_RawReceiversByProtocolPorts[key] = slot;
			// An exclusive RAW listener with LISTEN_PROTOCOL=0 still
			// owns only its port. An explicit wildcard supersedes an
			// implicit fallback without retiring its exact port.
			if (!protocol && (!port || (!exclusive && (!m_DefaultRawReceiver
					|| retired == m_DefaultRawReceiver || !m_DefaultRawReceiver->HasCallback ()))))
				m_DefaultRawReceiver = slot;
		}
		if (retired) retired->Deactivate ();
		return ReceiverRegistration (std::move (owner), slot, port, ReceiverRegistration::Kind::Raw, protocol);
	}

	bool DatagramDestination::ReceiverRegistration::Reset () const
	{
		if (auto destination = m_Destination.lock ()) return destination->ResetRegistration (*this);
		return true;
	}

	bool DatagramDestination::ResetRegistration (const ReceiverRegistration & registration)
	{
		// Teardown of one registration, identified by its token rather than
		// by the map key: a replacement installed later under the same
		// (protocol, port) must never be removed by the previous owner's
		// reset. The registry entry is erased under its own mutex and the
		// slot is then deactivated outside every registry lock;
		// DeactivateAndWait() returns false when this runs inside a receiver
		// callback, and the caller must not treat that as a destruction
		// barrier or free the callback target on it.
		auto identity = registration.m_Slot.lock ();
		if (!identity) return true;
		bool drained = false;
		switch (registration.m_Kind)
		{
		case ReceiverRegistration::Kind::Identity:
		{
			auto slot = std::static_pointer_cast<detail::ReceiverSlot<ProtocolReceiver>> (identity);
			{
				std::lock_guard<std::mutex> lock (m_ReceiversMutex);
				if (registration.m_Port || registration.m_Protocol)
				{
					auto it = m_ReceiversByProtocolPorts.find (
						MakeReceiverKey (registration.m_Protocol, registration.m_Port));
					if (it != m_ReceiversByProtocolPorts.end () && it->second.get () == identity.get ())
					{
						m_ReceiversByProtocolPorts.erase (it);
					}
				}
				else if (m_DefaultReceiver.get () == identity.get ())
				{
					m_DefaultReceiver.reset ();
				}
			}
			if (slot) drained = slot->DeactivateAndWait ();
			break;
		}
		case ReceiverRegistration::Kind::Hash:
		{
			auto slot = std::static_pointer_cast<detail::ReceiverSlot<HashReceiver>> (identity);
			{
				std::lock_guard lock (m_ReceiversMutex);
				if (registration.m_Port || registration.m_Protocol)
				{
					auto it = m_HashReceiversByProtocolPorts.find (
						MakeReceiverKey (registration.m_Protocol, registration.m_Port));
					if (it != m_HashReceiversByProtocolPorts.end () && it->second.get () == identity.get ())
					{
						m_HashReceiversByProtocolPorts.erase (it);
					}
				}
				else if (m_DefaultHashReceiver.get () == identity.get ())
				{
					m_DefaultHashReceiver.reset ();
				}
			}
			if (slot) drained = slot->DeactivateAndWait ();
			break;
		}
		case ReceiverRegistration::Kind::Raw:
		{
			auto slot = std::static_pointer_cast<detail::ReceiverSlot<PeerRawReceiver>> (identity);
			{
				std::lock_guard lock (m_ReceiversMutex);
				auto it = m_RawReceiversByProtocolPorts.find (
					MakeReceiverKey (registration.m_Protocol, registration.m_Port));
				if (it != m_RawReceiversByProtocolPorts.end () && it->second.get () == identity.get ())
				{
					m_RawReceiversByProtocolPorts.erase (it);
				}
				if (m_DefaultRawReceiver.get () == identity.get ())
				{
					m_DefaultRawReceiver.reset ();
				}
			}
			if (slot) drained = slot->DeactivateAndWait ();
			break;
		}
		}
		return drained;
	}

	DatagramDestination::ReceiverSlotPtr DatagramDestination::FindReceiver (uint16_t port, uint8_t protocol)
	{
		std::lock_guard<std::mutex> lock (m_ReceiversMutex);
		if (m_Stopped.load (std::memory_order_acquire)) return nullptr;
		if (TunnelClaimedLocked (port))
		{
			if (!port) return m_DefaultReceiver;
			const auto slot = m_ReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
			return slot != m_ReceiversByProtocolPorts.end () ? slot->second : nullptr;
		}
		// Fallback order (Java PrimarySession): the exact (protocol, port)
		// pair, the protocol-0 catch-all on that port, the protocol wildcard,
		// and only then the explicitly registered destination-wide fallback.
		if (protocol)
		{
			auto it = m_ReceiversByProtocolPorts.find (MakeReceiverKey (protocol, port));
			if (it != m_ReceiversByProtocolPorts.end ()) return it->second;
			if (port)
			{
				it = m_ReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
				if (it != m_ReceiversByProtocolPorts.end ()) return it->second;
			}
			it = m_ReceiversByProtocolPorts.find (MakeReceiverKey (protocol, 0));
			if (it != m_ReceiversByProtocolPorts.end ()) return it->second;
		}
		else if (port)
		{
			auto it = m_ReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
			if (it != m_ReceiversByProtocolPorts.end ()) return it->second;
		}
		return m_DefaultReceiver;
	}

	DatagramDestination::HashReceiverSlotPtr DatagramDestination::FindHashReceiver (uint16_t port, uint8_t protocol)
	{
		std::lock_guard lock (m_ReceiversMutex);
		// A wildcard hash listener must not consume a tunnel's Datagram3
		// before the authenticated full-identity dispatch below it.
		if (m_Stopped.load (std::memory_order_acquire) || TunnelClaimedLocked (port)) return nullptr;
		if (protocol)
		{
			auto it = m_HashReceiversByProtocolPorts.find (MakeReceiverKey (protocol, port));
			if (it != m_HashReceiversByProtocolPorts.end ()) return it->second;
			if (port)
			{
				it = m_HashReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
				if (it != m_HashReceiversByProtocolPorts.end ()) return it->second;
			}
			it = m_HashReceiversByProtocolPorts.find (MakeReceiverKey (protocol, 0));
			if (it != m_HashReceiversByProtocolPorts.end ()) return it->second;
		}
		else if (port)
		{
			auto it = m_HashReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
			if (it != m_HashReceiversByProtocolPorts.end ()) return it->second;
		}
		return m_DefaultHashReceiver;
	}

	DatagramDestination::RawReceiverSlotPtr DatagramDestination::FindRawReceiver (uint16_t port, uint8_t protocol)
	{
		// Defence in depth: registration already refuses these, and no typed
		// protocol may be forwarded to a raw receiver even if one exists.
		if (IsReservedRawProtocol (protocol)) return nullptr;
		std::lock_guard lock (m_ReceiversMutex);
		if (m_Stopped.load (std::memory_order_acquire)) return nullptr;
		if (TunnelClaimedLocked (port))
		{
			const auto slot = m_RawReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
			return slot != m_RawReceiversByProtocolPorts.end () ? slot->second : nullptr;
		}
		// Java's SAM 3.3 routing prefers an exact protocol match on the
		// addressed port, then the protocol-0 catch-all on that port, then
		// the port wildcards, and finally the destination-wide fallback.
		if (protocol)
		{
			auto it = m_RawReceiversByProtocolPorts.find (MakeReceiverKey (protocol, port));
			if (it != m_RawReceiversByProtocolPorts.end ()) return it->second;
			if (port)
			{
				it = m_RawReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
				if (it != m_RawReceiversByProtocolPorts.end ()) return it->second;
			}
			it = m_RawReceiversByProtocolPorts.find (MakeReceiverKey (protocol, 0));
			if (it != m_RawReceiversByProtocolPorts.end ()) return it->second;
		}
		else if (port)
		{
			auto it = m_RawReceiversByProtocolPorts.find (MakeReceiverKey (0, port));
			if (it != m_RawReceiversByProtocolPorts.end ()) return it->second;
		}
		return m_DefaultRawReceiver;
	}

	void DatagramDestination::HandleDataMessagePayload (uint16_t fromPort, uint16_t toPort, const uint8_t * buf,
		size_t len, uint8_t protocolType, i2p::garlic::ECIESX25519AEADRatchetSession * from)
	{
		if (m_Stopped.load (std::memory_order_acquire)) return;
		// I2CP passes the payload protocol byte through unchanged and a peer
		// (or a local UDP client) can send the OS-level "unspecified" value
		// 0xff. Java maps it to PROTO_UNSPECIFIED (0) before listener
		// selection.
		if (protocolType == 0xff) protocolType = 0;
		// unzip it. A valid gzip stream may produce zero bytes; only a
		// decompression failure or output beyond the direct wire ceiling
		// is dropped. Use one bounded heap buffer per dispatch instead of
		// a 61 KiB stack frame; the inflator keeps per-call zlib state and
		// must not be shared across concurrent deliveries.
		constexpr size_t maxCompressedSize = I2NP_MAX_MESSAGE_SIZE - DATAGRAM_DATA_MESSAGE_HEADER;
		if (!buf || len > maxCompressedSize)
		{
			LogPrint (eLogWarning, "Datagram: compressed payload size ", len, " is out of bounds");
			return;
		}
		std::vector<uint8_t> uncompressed (DATAGRAM_MAX_WIRE_SIZE);
		size_t uncompressedLen = 0;
		bool inflated;
		{
			std::lock_guard<std::mutex> lock (m_InflatorMutex);
			inflated
				= m_Inflator.InflateChecked (buf, len, uncompressed.data (), uncompressed.size (), uncompressedLen);
		}
		if (!inflated || uncompressedLen > DATAGRAM_MAX_WIRE_SIZE)
		{
			LogPrint (eLogWarning, "Datagram: decompression failed");
			return;
		}
		if (m_Stopped.load (std::memory_order_acquire)) return;
		switch (protocolType)
		{
		case i2p::client::PROTOCOL_TYPE_RAW:
			HandleRawDatagram (protocolType, fromPort, toPort, uncompressed.data (), uncompressedLen, from);
			break;
		case i2p::client::PROTOCOL_TYPE_DATAGRAM3:
			HandleDatagram3 (fromPort, toPort, uncompressed.data (), uncompressedLen, from);
			break;
		case i2p::client::PROTOCOL_TYPE_DATAGRAM:
			HandleDatagram (fromPort, toPort, uncompressed.data (), uncompressedLen, from);
			break;
		case i2p::client::PROTOCOL_TYPE_DATAGRAM2:
			HandleDatagram2 (fromPort, toPort, uncompressed.data (), uncompressedLen, from);
			break;
		default: // SAM RAW sessions can register arbitrary I2CP protocols
			HandleRawDatagram (protocolType, fromPort, toPort, uncompressed.data (), uncompressedLen, from);
		};
	}

	std::shared_ptr<I2NPMessage> DatagramDestination::CreateDataMessage (
		const std::vector<std::pair<const uint8_t *, size_t>> & payloads, uint16_t fromPort, uint16_t toPort,
		uint8_t protocolType, bool checksum)
	{
		size_t size;
		// The pool is thread-safe (SAM sends on its socket thread while
		// inbound Acks release messages on the destination service); the
		// deflator holds one zlib stream and is serialized here.
		auto msg = m_I2NPMsgsPool.AcquireSharedMt ();
		uint8_t * buf = msg->GetPayload ();
		buf += 4; // reserve for length
		msg->len += 4; // account for the reserved length before deflating

		{
			std::lock_guard<std::mutex> lock (m_DeflatorMutex);
			if (m_Gzip && m_Deflator)
				size = m_Deflator->Deflate (payloads, buf, msg->maxLen - msg->len);
			else
				size = i2p::data::GzipNoCompression (payloads, buf, msg->maxLen - msg->len);
		}

		if (size)
		{
			htobe32buf (msg->GetPayload (), static_cast<uint32_t> (size)); // length
			htobe16buf (buf + 4, fromPort); // source port
			htobe16buf (buf + 6, toPort); // destination port
			buf[9] = protocolType; // raw or datagram protocol
			msg->len += size;
			msg->FillI2NPMessageHeader (eI2NPData, m_Owner->GetRng () (), checksum);
		}
		else
			msg = nullptr;
		return msg;
	}

	void DatagramDestination::CleanUp ()
	{
		auto now = i2p::util::GetMillisecondsSinceEpoch ();
		std::unique_lock<std::mutex> lock (m_SessionsMutex);
		if (m_Sessions.empty ()) return;
		LogPrint (eLogDebug, "DatagramDestination: clean up sessions");
		// for each session ...
		for (auto it = m_Sessions.begin (); it != m_Sessions.end ();)
		{
			// check if expired
			const auto last = it->second->LastActivity ();
			if (!it->second->MatchesIdentity () || (now >= last && now - last >= DATAGRAM_SESSION_MAX_IDLE))
			{
				LogPrint (eLogDebug, "DatagramDestination: expiring session");
				it->second->Retire ();
				it = m_Sessions.erase (it); // we are expired
			}
			else
				it++;
		}
	}

	std::shared_ptr<DatagramSession> DatagramDestination::ObtainSession (
		const i2p::data::IdentHash & identity, DatagramVersion observed)
	{
		std::shared_ptr<DatagramSession> session = nullptr;
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		if (m_Stopped.load (std::memory_order_relaxed)) return nullptr;
		auto itr = m_Sessions.find (identity);
		if (itr != m_Sessions.end () && !itr->second->MatchesIdentity ())
		{
			itr->second->Retire ();
			m_Sessions.erase (itr);
			itr = m_Sessions.end ();
		}
		if (itr == m_Sessions.end ())
		{
			if (m_Sessions.size () >= DATAGRAM_SESSIONS_MAX_SIZE)
			{
				// Datagram3 first contact names an unauthenticated hash before any
				// LeaseSet exists, so never let these create unbounded state.
				// Reclaim idle entries if possible, otherwise refuse the new one.
				auto now = i2p::util::GetMillisecondsSinceEpoch ();
				for (auto it = m_Sessions.begin (); it != m_Sessions.end ();)
				{
					const auto last = it->second->LastActivity ();
					if (!it->second->MatchesIdentity () || (now >= last && now - last >= DATAGRAM_SESSION_MAX_IDLE))
					{
						it->second->Retire ();
						it = m_Sessions.erase (it);
					}
					else
						++it;
				}
				if (m_Sessions.size () >= DATAGRAM_SESSIONS_MAX_SIZE)
				{
					LogPrint (eLogWarning, "Datagram: session table is full (", m_Sessions.size (), ")");
					return nullptr;
				}
			}
			// not found, create new session
			session = std::make_shared<DatagramSession> (m_Owner, identity);
			// Only the first admission can supply the outgoing version.
			// Publish it before another sender can obtain this session.
			const auto version = ResolveDatagramVersion (observed, m_Version);
			session->SetVersion (IsDatagramVersionSupported (version) ? version : eDatagramV1);
			session->Start ();
			m_Sessions.emplace (identity, session);
		}
		else
			session = itr->second;
		return session;
	}

	std::shared_ptr<DatagramSession> DatagramDestination::FindSession (const i2p::data::IdentHash & ident) const
	{
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		auto it = m_Sessions.find (ident);
		if (it != m_Sessions.end () && it->second->MatchesIdentity ()) return it->second;
		return nullptr;
	}

	std::shared_ptr<DatagramSession::Info> DatagramDestination::GetInfoForRemote (const i2p::data::IdentHash & remote)
	{
		if (auto session = FindSession (remote))
			return std::make_shared<DatagramSession::Info> (session->GetSessionInfo ());
		return nullptr;
	}

	DatagramSession::DatagramSession (
		std::shared_ptr<i2p::client::ClientDestination> localDestination, const i2p::data::IdentHash & remoteIdent)
		: m_LocalDestination (localDestination)
		, m_LocalIdent (localDestination->GetIdentHash ())
		, m_RemoteIdent (remoteIdent)
	{
	}

	void DatagramSession::Start ()
	{
		m_LastUse.store (i2p::util::GetMillisecondsSinceEpoch (), std::memory_order_relaxed);
	}

	void DatagramSession::Stop ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_RequestingLS.reset ();
		m_SendQueue.clear ();
	}

	void DatagramSession::Retire ()
	{
		std::lock_guard lock (m_Mutex);
		m_Retired = true;
		m_RequestingLS.reset ();
		m_SendQueue.clear ();
		m_RemoteLeaseSet.reset ();
		m_RoutingSession.reset ();
		m_PendingRoutingSessions.clear ();
	}

	bool DatagramSession::MatchesIdentity () const
	{
		return m_LocalIdent == m_LocalDestination->GetIdentHash ();
	}

	bool DatagramSession::CanSendLocked () const
	{
		return !m_Retired && !m_LocalDestination->IsIdling () && MatchesIdentity ();
	}

	bool DatagramSession::IsRatchets () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return IsRatchetsLocked ();
	}

	void DatagramSession::SetRemoteLeaseSet (std::shared_ptr<const i2p::data::LeaseSet> ls)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!CanSendLocked () || ls == m_RemoteLeaseSet || !InstallLeaseSetLocked (std::move (ls))) return;
		m_RequestingLS.reset ();
		FlushSendQueueLocked (false);
	}

	bool DatagramSession::PinBlindedLeaseSet (std::shared_ptr<const i2p::data::LeaseSet> ls)
	{
		return AttachBlindedPeer (std::move (ls), false);
	}

	bool DatagramSession::BindBlindedPeer (const std::shared_ptr<const i2p::data::LeaseSet> & previous)
	{
		return AttachBlindedPeer (previous, true);
	}

	bool DatagramSession::AttachBlindedPeer (std::shared_ptr<const i2p::data::LeaseSet> record, bool configured)
	{
		const auto * ls2 = dynamic_cast<const i2p::data::LeaseSet2 *> (record.get ());
		if (!ls2 || !ls2->HasEncryptedOuter () || !ls2->GetIdentity () || ls2->GetIdentHash () != m_RemoteIdent
			|| ls2->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
			return false;
		std::unique_lock lock (m_Mutex);
		if (!CanSendLocked ()) return false;
		const auto current = m_RemoteLeaseSet;
		if (current == record)
			return configured || (!record->IsExpired () && m_LocalDestination->IsLeaseSetAuthorized (*record));
		// A UDP tunnel presents its original binding on every send.
		// Its session may already hold a newer publication. A one-shot
		// SAM send must instead pin the exact record it resolved.
		const bool keep = configured && i2p::client::NeedsBlindedRefresh (current.get (), m_RemoteIdent)
			&& !record->IsFresherThan (*current) && m_LocalDestination->IsLeaseSetAuthorized (*current);
		const auto & earlier = keep ? record : current;
		const auto & later = keep ? current : record;
		std::optional<i2p::data::BlindedRenewal> receipt;
		const auto * prior = dynamic_cast<const i2p::data::LeaseSet2 *> (earlier.get ());
		if (prior && prior->RequiresBlindingSecret ()
			&& later->GetPublishedTimestamp () / 86400 > prior->GetPublishedTimestamp () / 86400 + 1)
		{
			// Only explicit reattachment can consult local credentials
			// across a gap in signed days. Do not retain the secret or
			// use it to initiate a network lookup here.
			lock.unlock ();
			{
				SecureBytes secret;
				const auto key = i2p::client::ResolvePeerBlinding (*prior, m_RemoteIdent, secret);
				if (!key) return false;
				receipt.emplace (*key, prior->GetPublishedTimestamp (), later->GetPublishedTimestamp ());
			}
			lock.lock ();
			if (!CanSendLocked () || current != m_RemoteLeaseSet) return false;
		}
		const auto * renewal = receipt ? &*receipt : nullptr;
		if (keep)
			return (!current->IsExpired () || record->IsExpired ())
				&& m_LocalDestination->IsLeaseSetAuthorized (*current)
				&& i2p::client::PreservesBlindedPolicy (record.get (), current.get (), renewal);
		if (record->IsExpired ())
		{
			// A new session needs a hint for RefreshPeerLeaseSet. Never
			// demote a live record or send via the expired leases.
			if (!configured || (current && (!current->IsExpired () || !record->IsFresherThan (*current)))
				|| !i2p::client::PreservesBlindedPolicy (current.get (), record.get (), renewal)) return false;
			m_RoutingSession.reset ();
			m_PendingRoutingSessions.clear ();
			m_RemoteLeaseSet = record;
		}
		else if (!InstallLeaseSetLocked (record, renewal))
			return false;
		m_RequestingLS.reset ();
		return true;
	}

	bool DatagramSession::InstallLeaseSetLocked (std::shared_ptr<const i2p::data::LeaseSet> ls,
		const i2p::data::BlindedRenewal * renewal)
	{
		if (!i2p::client::CanUsePeerLeaseSet (*m_LocalDestination, m_RemoteLeaseSet.get (), ls.get (), renewal)
			|| ls->GetIdentHash () != m_RemoteIdent
			|| ls->GetStoreType () == i2p::data::NETDB_STORE_TYPE_META_LEASESET2)
			return false;
		if (m_RemoteLeaseSet)
		{
			if (m_RemoteLeaseSet == ls) return true;
			m_RoutingSession.reset ();
			m_PendingRoutingSessions.clear ();
		}
		m_RemoteLeaseSet = std::move (ls);
		m_LoggedIncompatibleLeaseSet = false;
		return true;
	}

	std::shared_ptr<const i2p::data::LeaseSet> DatagramSession::GetRemoteLeaseSet () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_RemoteLeaseSet;
	}

	void DatagramSession::DropSharedRoutingPath ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (CanSendLocked () && m_RoutingSession
			&& m_RoutingSession->ClearSharedRoutingPath (m_RoutingSession->GetSharedRoutingPath ()))
			m_NumPathDrops.fetch_add (1, std::memory_order_relaxed);
	}

	void DatagramSession::SetSendObserverForTesting (std::function<void (const I2NPMessage &)> observer)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_SendObserver = std::move (observer);
	}

	size_t DatagramSession::GetSendQueueSizeForTesting () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_SendQueue.size ();
	}

	bool DatagramSession::SendMsg (std::shared_ptr<I2NPMessage> msg, DatagramDelivery delivery)
	{
		if (!msg || delivery.Expired ()) return false;
		// Read the observer under the lock, then invoke it outside so a test
		// callback can inspect the message without re-entering the lock.
		std::function<void (const I2NPMessage &)> observer;
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (!CanSendLocked ()) return false;
			observer = m_SendObserver;
		}
		if (observer)
		{
			observer (*msg);
			return true;
		}
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!CanSendLocked ()) return false;
		return SendMsgLocked (std::move (msg), delivery);
	}

	void DatagramSession::PruneExpiredLocked (DatagramDelivery::Clock::time_point now)
	{
		std::erase_if (m_SendQueue, [now] (const QueuedMessage & item) { return item.delivery.Expired (now); });
	}

	bool DatagramSession::SendMsgLocked (std::shared_ptr<I2NPMessage> msg, DatagramDelivery delivery)
	{
		const auto admitted = DatagramDelivery::Clock::now ();
		PruneExpiredLocked (admitted);
		if (delivery.Expired (admitted) || m_SendQueue.size () >= DATAGRAM_SEND_QUEUE_MAX_SIZE) return false;
		// we used this session
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		m_LastUse.store (now, std::memory_order_relaxed);
		const bool ackOnly = !msg && m_SendQueue.empty ();
		if (msg || m_SendQueue.empty ()) m_SendQueue.push_back ({ msg, delivery });
		// flush queue right away if full
		if (!msg || m_SendQueue.size () >= DATAGRAM_SEND_QUEUE_MAX_SIZE
			|| now > m_LastFlush + DATAGRAM_MAX_FLUSH_INTERVAL)
		{
			// A second cache read for an ACK must also be passive.
			FlushSendQueueLocked (!ackOnly);
			m_LastFlush = now;
		}
		return true;
	}

	DatagramSession::Info DatagramSession::GetSessionInfo () const
	{
		const auto activity = m_LastUse.load (std::memory_order_relaxed);
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> routingSession;
		std::shared_ptr<const i2p::data::LeaseSet> leaseSet;
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			if (!CanSendLocked ()) return DatagramSession::Info (nullptr, nullptr, activity);
			routingSession = m_RoutingSession;
			leaseSet = m_RemoteLeaseSet;
		}
		if (!routingSession || !leaseSet || !m_LocalDestination->IsLeaseSetAuthorized (*leaseSet))
			return DatagramSession::Info (nullptr, nullptr, activity);

		auto routingPath = routingSession->GetSharedRoutingPath ();
		if (!routingPath || !routingPath->MatchesLeaseSet (*leaseSet))
			return DatagramSession::Info (nullptr, nullptr, activity);
		return DatagramSession::Info (routingPath->remoteLease->tunnelGateway,
			routingPath->outboundTunnel->GetEndpointIdentHash (), activity);
	}

	void DatagramSession::Ack ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!CanSendLocked ()) return;
		m_LastUse.store (i2p::util::GetMillisecondsSinceEpoch (), std::memory_order_relaxed);
		// Inbound traffic alone cannot authorize a clear lookup.
		// A configured b33 peer may have lost its session while
		// the application still holds the blinded record.
		auto path = GetSharedRoutingPath (false);
		if (!path) return;
		m_RoutingSession->TouchSharedRoutingPath (path);
		if (IsRatchetsLocked ()) SendMsgLocked (nullptr);
	}

	std::shared_ptr<const i2p::garlic::GarlicRoutingPath> DatagramSession::GetSharedRoutingPath (
		bool allowLookup, bool retry)
	{
		if (!CanSendLocked ()) return nullptr;
		// A replacement can revoke the current route before its deadline.
		// Preserve the prior publication mode through a cache miss, and
		// leave a pending refresh intact when the cache still holds it.
		auto current = m_LocalDestination->FindLeaseSet (m_RemoteIdent,
			i2p::client::NeedsBlindedRefresh (m_RemoteLeaseSet.get (), m_RemoteIdent), allowLookup);
		if (current != m_RemoteLeaseSet && InstallLeaseSetLocked (std::move (current))) m_RequestingLS.reset ();
		if (!m_RemoteLeaseSet || m_RemoteLeaseSet->IsExpired () || m_RemoteLeaseSet->IsEmpty ()
			|| !m_LocalDestination->IsLeaseSetAuthorized (*m_RemoteLeaseSet))
		{
			// A refused alias must retire even a live ratchet route. Retain
			// the peer's signed binding for a blinded renewal only.
			m_RoutingSession.reset ();
			m_PendingRoutingSessions.clear ();
			if (allowLookup) RequestLeaseSetLocked ();
			return nullptr;
		}

		// LS2 needs a usable advertised encryptor. The LS1 flag only
		// describes local inbound ElGamal support.
		if (m_RemoteLeaseSet->GetStoreType () != i2p::data::NETDB_STORE_TYPE_LEASESET
			&& m_RemoteLeaseSet->IsIncompatibleCrypto ())
		{
			if (!m_LoggedIncompatibleLeaseSet)
			{
				LogPrint (eLogError, "Datagram: Remote LeaseSet has no usable encryption key");
				m_LoggedIncompatibleLeaseSet = true;
			}
			return nullptr;
		}
		m_LoggedIncompatibleLeaseSet = false;

		if (!m_RoutingSession || m_RoutingSession->IsTerminated () || !m_RoutingSession->IsReadyToSend ()
			|| (m_RoutingSession->GetLastActivityTimestamp ()
				&& m_RoutingSession->IsInactive (i2p::util::
						GetSecondsSinceEpoch ()))) // request new garlic session if established session became inactive
		{
			bool found = false;
			if (!m_PendingRoutingSessions.empty ())
			{
				std::vector<std::weak_ptr<i2p::garlic::GarlicRoutingSession>> tmp;
				for (auto & it : m_PendingRoutingSessions)
				{
					auto s = it.lock ();
					if (s)
					{
						if (s->IsTerminated ()) continue;
						if (s->GetOwner () && s->IsReadyToSend ()) // found established session
						{
							m_RoutingSession = s;
							tmp.clear ();
							found = true;
							break;
						}
						tmp.push_back (s);
					}
				}
				m_PendingRoutingSessions.swap (tmp);
			}
			if (!found)
			{
				m_RoutingSession = m_LocalDestination->GetRoutingSession (m_RemoteLeaseSet, true);
				if (m_RoutingSession)
				{
					m_RoutingSession->SetAckRequestInterval (DATAGRAM_SESSION_ACK_REQUEST_INTERVAL);
					if (!m_RoutingSession->GetOwner () || !m_RoutingSession->IsReadyToSend ())
					{
						if (m_PendingRoutingSessions.size () == DATAGRAM_SEND_QUEUE_MAX_SIZE)
							m_PendingRoutingSessions.erase (m_PendingRoutingSessions.begin ());
						m_PendingRoutingSessions.push_back (m_RoutingSession);
					}
				}
			}
		}

		if (!m_RoutingSession || m_RoutingSession->IsTerminated ()
			|| m_RoutingSession->GetOwner () != m_LocalDestination.get ()) return nullptr;
		auto shared = m_RoutingSession->GetSharedRoutingPath ();
		if (shared && m_RoutingSession->IsRatchets () && m_RoutingSession->CleanupUnconfirmedTags ())
		{
			m_RoutingSession->ClearSharedRoutingPath (shared);
			m_RoutingSession.reset ();
			return retry ? GetSharedRoutingPath (allowLookup, false) : nullptr;
		}

		// A path shared with Streaming still belongs to the exact
		// signed record that selected it. Never update a shared lease
		// or tunnel in place, even when only changing the handover.
		if (shared)
		{
			if (!shared->MatchesLeaseSet (*m_RemoteLeaseSet))
				m_RoutingSession->ClearSharedRoutingPath (shared);
			else if (!shared->remoteLease->ExpiresWithin (DATAGRAM_SESSION_LEASE_HANDOVER_WINDOW))
				return shared;
		}

		auto leases = m_RemoteLeaseSet->GetNonExpiredLeases (false);
		if (leases.empty ()) leases = m_RemoteLeaseSet->GetNonExpiredLeases (true);
		if (leases.empty ())
		{
			if (allowLookup) RequestLeaseSetLocked ();
			return nullptr;
		}
		auto pool = m_LocalDestination->GetTunnelPool ();
		if (!pool) return nullptr;
		auto path = std::make_shared<i2p::garlic::GarlicRoutingPath> ();
		path->remoteLease = leases[i2p::crypto::RandomBelow (static_cast<uint32_t> (leases.size ()))];
		path->leaseSetExpiry = m_RemoteLeaseSet->GetExpirationTime ();
		const auto router = i2p::data::netdb.FindRouter (path->remoteLease->tunnelGateway);
		path->outboundTunnel = pool->GetNextOutboundTunnel (nullptr,
			router ? router->GetCompatibleTransports (false)
				   : static_cast<i2p::data::RouterInfo::CompatibleTransports> (i2p::data::RouterInfo::eAllTransports));
		if (!path->outboundTunnel || !path->outboundTunnel->IsEstablished ()) return nullptr;
		if (auto cached = m_RoutingSession->SetSharedRoutingPath (path)) return cached;
		// The final LS1 clock margin applies to a single dispatch.
		// It does not extend the lifetime of a shared route.
		return path;
	}

	void DatagramSession::RequestLeaseSetLocked (std::optional<DatagramDelivery> refresh)
	{
		auto & service = m_LocalDestination->GetService ();
		if (!CanSendLocked () || service.stopped () || (refresh && refresh->Expired ())) return;
		if (m_RequestingLS)
		{
			// A newer probe supersedes an older probe. Keep an
			// independent refresh when coalescing a scoped request.
			auto & current = m_RequestingLS->explicitRefresh;
			if (refresh && (!current || !current->IsDefault ())) current = std::move (refresh);
			return;
		}
		try
		{
			// RequestDestination may complete synchronously at shutdown.
			// The executor must own initiation before it can call back.
			auto wait = std::make_shared<LeaseWait> ();
			wait->explicitRefresh = std::move (refresh);
			boost::asio::post (service, [weak = weak_from_this (), wait]
				{
					if (auto self = weak.lock ()) self->StartLookup (wait);
				});
			m_RequestingLS = std::move (wait);
		}
		catch (...)
		{
			LogPrint (eLogWarning, "Datagram: Failed to schedule LeaseSet refresh");
		}
	}

	void DatagramSession::StartLookup (const std::shared_ptr<LeaseWait> & wait)
	{
		std::shared_ptr<const i2p::data::LeaseSet> previous;
		{
			std::lock_guard lock (m_Mutex);
			if (wait != m_RequestingLS) return;
			const auto now = DatagramDelivery::Clock::now ();
			PruneExpiredLocked (now);
			const auto & refresh = wait->explicitRefresh;
			if (!CanSendLocked () || (m_SendQueue.empty () && (!refresh || refresh->Expired (now))))
			{
				m_RequestingLS.reset ();
				m_SendQueue.clear ();
				return;
			}
			previous = m_RemoteLeaseSet;
		}
		auto complete = [weak = weak_from_this (), wait] (std::shared_ptr<i2p::data::LeaseSet> ls,
			const i2p::data::BlindedRenewal * renewal)
		{
			if (auto self = weak.lock ()) self->HandleLeaseSetUpdated (wait, std::move (ls), renewal);
		};
		try
		{
			if (i2p::client::RefreshPeerLeaseSet (*m_LocalDestination, m_RemoteIdent, previous, complete)) return;
		}
		catch (...)
		{
			LogPrint (eLogWarning, "Datagram: Failed to request LeaseSet refresh");
		}
		complete (nullptr, nullptr);
	}

	void DatagramSession::HandleLeaseSetUpdated (const std::shared_ptr<LeaseWait> & wait,
		std::shared_ptr<i2p::data::LeaseSet> ls, const i2p::data::BlindedRenewal * renewal)
	{
		std::lock_guard lock (m_Mutex);
		if (m_RequestingLS != wait) return;
		m_RequestingLS.reset ();
		// Expiration or revocation can race the reply even after the
		// lookup started. Only a remaining sender or an independent
		// refresh may change this session's routing authority.
		const auto now = DatagramDelivery::Clock::now ();
		PruneExpiredLocked (now);
		if (!CanSendLocked ())
		{
			m_SendQueue.clear ();
			return;
		}
		if (m_SendQueue.empty () && (!wait->explicitRefresh || wait->explicitRefresh->Expired (now))) return;
		InstallLeaseSetLocked (std::move (ls), renewal);
		FlushSendQueueLocked (false);
	}

	void DatagramSession::RequestUpdatedLeaseSet ()
	{
		RequestUpdatedLeaseSet ({ });
	}

	void DatagramSession::RequestUpdatedLeaseSet (const DatagramDelivery & delivery)
	{
		std::lock_guard lock (m_Mutex);
		RequestLeaseSetLocked (delivery);
	}

	void DatagramSession::FlushSendQueue (bool waitForLeaseSet)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		FlushSendQueueLocked (waitForLeaseSet);
	}

	void DatagramSession::FlushSendQueueLocked (bool waitForLeaseSet)
	{
		// Batch V3 only when every entry uses default delivery.
		// A shared garlic cannot represent different bundling
		// choices or expire just one clove after wrapping.
		// Without a usable path the queue is dropped and counted in
		// m_NumDroppedNoPath rather than retried forever; waitForLeaseSet
		// only defers that decision while a LeaseSet request is genuinely
		// outstanding (HandleLeaseSetUpdated then re-enters here). Called
		// with m_Mutex held.
		PruneExpiredLocked (DatagramDelivery::Clock::now ());
		if (m_SendQueue.empty ()) return;
		auto routingPath = GetSharedRoutingPath (waitForLeaseSet);
		if (!routingPath && waitForLeaseSet && m_RequestingLS) return; // defer to HandleLeaseSetUpdated
		// if we don't have a routing path we will drop all queued messages
		if (routingPath && routingPath->outboundTunnel && routingPath->remoteLease)
		{
			// Wrapping can cross a delivery deadline, LeaseSet expiry or
			// identity change. A prepared message is never rewrapped or
			// retried under a successor identity.
			const auto canDispatch = [&]
			{
				if (!CanSendLocked () || !m_RemoteLeaseSet || !m_RoutingSession || m_RoutingSession->IsTerminated ()
					|| !m_LocalDestination->IsLeaseSetAuthorized (*m_RemoteLeaseSet)
					|| m_RoutingSession->GetOwner () != m_LocalDestination.get ()) return false;
				if (routingPath->updateTime)
					return m_RoutingSession->GetSharedRoutingPath () == routingPath
						&& routingPath->MatchesLeaseSet (*m_RemoteLeaseSet);
				return routingPath->outboundTunnel->IsEstablished ()
					&& m_RemoteLeaseSet->ContainsLease (*routingPath->remoteLease);
			};
			// A later wrap or tunnel handoff may throw. Detach the
			// batch first so accepted messages can never be replayed.
			auto outgoing = std::exchange (m_SendQueue, { });
			const bool defaults = std::all_of (outgoing.begin (), outgoing.end (),
				[] (const QueuedMessage & item) { return item.delivery.IsDefault (); });
			if (defaults && m_Version.load (std::memory_order_relaxed) == eDatagramV3)
			{
				std::vector<std::shared_ptr<const I2NPMessage>> batch;
				batch.reserve (outgoing.size ());
				for (const auto & item : outgoing) batch.push_back (item.message);
				auto msgs = m_RoutingSession->WrapMultipleMessages (batch);
				if (!msgs.empty () && canDispatch ())
					routingPath->outboundTunnel->SendTunnelDataMsgsTo (
						routingPath->remoteLease->tunnelGateway, routingPath->remoteLease->tunnelID, msgs);
			}
			else
			{
				// for compatibility with older versions
				std::vector<i2p::tunnel::TunnelMessageBlock> send;
				for (const auto & [msg, delivery] : outgoing)
				{
					if (delivery.Expired ()) continue;
					auto m = m_RoutingSession->WrapSingleMessage (msg, delivery.garlic);
					if (!m) continue;
					send.push_back (i2p::tunnel::TunnelMessageBlock { i2p::tunnel::eDeliveryTypeTunnel,
						routingPath->remoteLease->tunnelGateway, routingPath->remoteLease->tunnelID, m });
					if (!defaults)
					{
						if (!delivery.Expired () && canDispatch ()) routingPath->outboundTunnel->SendTunnelDataMsgs (send);
						send.clear ();
					}
				}
				if (!send.empty () && canDispatch ()) routingPath->outboundTunnel->SendTunnelDataMsgs (send);
			}
			outgoing.clear ();
			m_SendQueue.swap (outgoing);
		}
		else
		{
			const auto dropped = static_cast<uint32_t> (m_SendQueue.size ());
			const auto total = m_NumDroppedNoPath.fetch_add (dropped, std::memory_order_relaxed) + dropped;
			LogPrint (eLogWarning, "Datagram: No routing path, dropped ", m_SendQueue.size (), " messages, ", total,
				" total");
		}
		m_SendQueue.clear ();
	}
}
}

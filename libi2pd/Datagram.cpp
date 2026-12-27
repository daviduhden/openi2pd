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
		template <typename SlotPtr> void DrainDestroyedSlots (std::vector<SlotPtr> & slots)
		{
			for (auto & slot : slots)
			{
				if (!slot) continue;
				if (!slot->DeactivateAndWait ())
				{
					// Callback context: future dispatch stays blocked and
					// the active Invoke owns the slot until it returns.
				}
			}
			slots.clear ();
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
	// parses properties when it is non-zero); Mapping::FromBuffer alone
	// cannot distinguish that from a parse failure.
	bool ParseDatagramOptions (i2p::util::Mapping & options, const uint8_t * buf, size_t len, size_t & offset)
	{
		if (offset > len || len - offset < 2) return false;
		size_t optionsLen = bufbe16toh (buf + offset);
		if (optionsLen > len - offset - 2) return false;
		if (optionsLen && !options.FromBuffer (optionsLen, buf + offset + 2, optionsLen)) return false;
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

		auto identityLen = m_Owner->GetIdentity ()->GetFullLen ();
		m_From.resize (identityLen);
		m_Owner->GetIdentity ()->ToBuffer (m_From.data (), identityLen);
	}

	DatagramDestination::~DatagramDestination ()
	{
		// Deactivate and drain receivers before session teardown so an
		// in-flight callback cannot race the maps being destroyed.
		// Collect slots under their registry locks and release/join
		// them outside every lock, as ResetRegistration() does.
		std::vector<ReceiverSlotPtr> identitySlots;
		std::vector<HashReceiverSlotPtr> hashSlots;
		std::vector<RawReceiverSlotPtr> rawSlots;
		{
			std::lock_guard<std::mutex> lock (m_ReceiversMutex);
			if (m_DefaultReceiver) identitySlots.push_back (std::move (m_DefaultReceiver));
			for (auto & item : m_ReceiversByProtocolPorts) identitySlots.push_back (std::move (item.second));
			m_ReceiversByProtocolPorts.clear ();
		}
		{
			std::lock_guard<std::mutex> lock (m_HashReceiversMutex);
			if (m_DefaultHashReceiver) hashSlots.push_back (std::move (m_DefaultHashReceiver));
			for (auto & item : m_HashReceiversByProtocolPorts) hashSlots.push_back (std::move (item.second));
			m_HashReceiversByProtocolPorts.clear ();
		}
		{
			std::lock_guard<std::mutex> lock (m_RawReceiversMutex);
			if (m_DefaultRawReceiver) rawSlots.push_back (std::move (m_DefaultRawReceiver));
			for (auto & item : m_RawReceiversByProtocolPorts) rawSlots.push_back (std::move (item.second));
			m_RawReceiversByProtocolPorts.clear ();
		}
		DrainDestroyedSlots (identitySlots);
		DrainDestroyedSlots (hashSlots);
		DrainDestroyedSlots (rawSlots);
		// A session can outlive this destination while a SAM socket or an
		// outstanding LeaseSet callback still holds it. Stop each one before
		// the map is released so its bounded send queue does not keep the
		// queued I2NP messages (and their payloads) alive after shutdown.
		// m_SessionsMutex -> DatagramSession::m_Mutex is the documented lock
		// order, so holding the map lock across Stop() is safe.
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		for (auto & item : m_Sessions) item.second->Stop ();
		m_Sessions.clear ();
	}

	void DatagramDestination::RefreshIdentity ()
	{
		auto identity = m_Owner ? m_Owner->GetIdentity () : nullptr;
		if (!identity) return;
		const auto len = identity->GetFullLen ();
		std::vector<uint8_t> from (len);
		identity->ToBuffer (from.data (), len);
		std::lock_guard<std::mutex> l (m_FromMutex);
		m_From.swap (from);
	}

	void DatagramDestination::SendDatagramTo (const uint8_t * payload, size_t len,
		const i2p::data::IdentHash & identity, uint16_t fromPort, uint16_t toPort, DatagramVersion version,
		DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return;
		auto session = GetSession (identity);
		SendDatagram (session, payload, len, fromPort, toPort, nullptr, version, delivery);
		FlushSendQueue (session);
	}

	void DatagramDestination::SendRawDatagramTo (const uint8_t * payload, size_t len,
		const i2p::data::IdentHash & identity, uint16_t fromPort, uint16_t toPort, uint8_t protocol,
		DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return;
		auto session = ObtainSession (identity);
		SendRawDatagram (session, payload, len, fromPort, toPort, protocol, delivery);
		FlushSendQueue (session);
	}

	std::shared_ptr<DatagramSession> DatagramDestination::GetSession (const i2p::data::IdentHash & ident)
	{
		return ObtainSession (ident);
	}

	void DatagramDestination::SendDatagram (std::shared_ptr<DatagramSession> session, const uint8_t * payload,
		size_t len, uint16_t fromPort, uint16_t toPort, const i2p::util::Mapping * options, DatagramVersion version,
		DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return;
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
				return;
			}
			// Datagram2/3 omit empty options. A nonempty map must
			// fit in full before signing or building a message.
			std::vector<uint8_t> optionsBuf;
			if (framing != eDatagramV1 && options && !options->IsEmpty ())
			{
				optionsBuf.resize (framing == eDatagramV2 ? DATAGRAM2_OPTIONS_CAPACITY : DATAGRAM3_OPTIONS_CAPACITY);
				const auto bytes = options->ToBufferExact (optionsBuf);
				if (!bytes)
				{
					if (g_InvalidOptions.Record ())
						LogPrint (eLogWarning, "Datagram: rejected options (", g_InvalidOptions.GetCount (), " drops)");
					return;
				}
				optionsBuf.resize (*bytes);
			}
			std::vector<uint8_t> from;
			{
				std::lock_guard<std::mutex> l (m_FromMutex);
				from = m_From;
			}
			const auto signing = m_Owner->GetPrivateKeysSnapshot ();
			const auto & keys = *signing;
			const auto limit = DatagramPayloadLimit (framing, keys, from.size (), optionsBuf.size ());
			if (!limit || len > *limit) return;
			std::shared_ptr<I2NPMessage> msg;
			switch (framing)
			{
			case eDatagramV3:
			{
				uint8_t flags[] = { 0x00, 0x03 }; // datagram3, no options
				if (!optionsBuf.empty ())
				{
					flags[1] |= DATAGRAM3_FLAG_OPTIONS;
					msg = CreateDataMessage ({ { keys.GetPublic ()->GetIdentHash (), 32 }, { flags, 2 },
												 { optionsBuf.data (), optionsBuf.size () }, { payload, len } },
						fromPort, toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3, false); // datagram3
				}
				else
					msg = CreateDataMessage (
						{ { keys.GetPublic ()->GetIdentHash (), 32 }, { flags, 2 }, { payload, len } }, fromPort,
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
			if (msg) session->SendMsg (msg, delivery);
		}
	}

	void DatagramDestination::SendRawDatagram (std::shared_ptr<DatagramSession> session, const uint8_t * payload,
		size_t len, uint16_t fromPort, uint16_t toPort, uint8_t protocol, DatagramDelivery delivery)
	{
		if ((!payload && len) || len > MAX_DATAGRAM_SIZE || delivery.Expired ()) return;
		static constexpr uint8_t emptyPayload = 0;
		if (!payload) payload = &emptyPayload;
		if (session)
		{
			// Protocol 0 (I2CP "any") is a valid per-message value and must not
			// be rewritten to 18; callers that want the default pass
			// DATAGRAM_RAW_PROTOCOL explicitly.
			auto msg = CreateDataMessage ({ { payload, len } }, fromPort, toPort, protocol, !session->IsRatchets ());
			if (msg) session->SendMsg (std::move (msg), delivery);
		}
	}

	void DatagramDestination::FlushSendQueue (std::shared_ptr<DatagramSession> session)
	{
		if (session) session->FlushSendQueue ();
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

		std::shared_ptr<i2p::data::LeaseSet> ls;
		bool verified = false;
		if (from)
		{
			ls = m_Owner->FindLeaseSet (identity.GetIdentHash ());
			if (ls)
			{
				const auto remoteKey = from->GetRemoteStaticKeyIdentity ();
				if (ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
					verified = true;
				else
				{
					LogPrint (eLogError, "Datagram: Remote LeaseSet static key mismatch for datagram from ",
						identity.GetIdentHash ().ToBase32 ());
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
			const bool hadSession = FindSession (identity.GetIdentHash ()) != nullptr;
			auto session = ObtainSession (identity.GetIdentHash ());
			if (!session)
			{
				LogPrint (eLogWarning, "DatagramDestination: session table is full, dropping Datagram1");
				return;
			}
			if (!hadSession) session->SetVersion (eDatagramV1);
			if (ls) session->SetRemoteLeaseSet (ls);
			session->Ack ();
			// Datagram1 framing is carried by protocol 17, so a receiver
			// registered for another style on the same port is not eligible.
			auto r = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM);
			if (r)
				r->Invoke (identity, fromPort, toPort, buf + headerLen, len - headerLen, nullptr);
			else
				LogPrint (eLogWarning, "DatagramDestination: no receiver for port ", toPort);
		}
		else
			LogPrint (eLogWarning, "Datagram signature verification failed");
	}

	void DatagramDestination::HandleRawDatagram (
		uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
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
			r->Invoke (protocol, fromPort, toPort, buf, len);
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

		std::shared_ptr<i2p::data::LeaseSet> ls;
		if (from)
		{
			ls = m_Owner->FindLeaseSet (identity.GetIdentHash ());
			const auto remoteKey = from->GetRemoteStaticKeyIdentity ();
			if (ls && !ls->IsEncryptionKey (remoteKey.keyType, remoteKey.publicKey.data ()))
			{
				LogPrint (eLogError, "Datagram: Remote LeaseSet static key mismatch for datagram2 from ",
					identity.GetIdentHash ().ToBase32 ());
				return;
			}
		}

		size_t offset = identityLen + 2;
		bool isOptions = false;
		// Per-call options: the receiver may hold the pointer for the
		// duration of the callback only, and a member would be overwritten by
		// the next datagram while the callback still runs.
		i2p::util::Mapping options;
		if (flags[1] & DATAGRAM2_FLAG_OPTIONS)
		{
			isOptions = true;
			if (!ParseDatagramOptions (options, buf, len, offset))
			{
				LogPrint (eLogWarning, "Datagram: datagram2 can't read options");
				return;
			}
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

		const bool hadSession = FindSession (identity.GetIdentHash ()) != nullptr;
		auto session = ObtainSession (identity.GetIdentHash ());
		if (session)
		{
			// Do not mutate an existing session's outgoing version based on
			// the received datagram. Only a newly observed peer inherits the
			// protocol version that created it.
			if (!hadSession) session->SetVersion (eDatagramV2);
			if (ls) session->SetRemoteLeaseSet (ls);
			session->Ack ();
		}
		auto r = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM2);
		if (r)
			r->Invoke (
				identity, fromPort, toPort, buf + offset, len - offset - signatureLen, isOptions ? &options : nullptr);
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
					LogPrint (eLogError, "Datagram: datagram3 sender hash mismatch for ", ident.ToBase32 ());
					return;
				}
			}
		}
		size_t offset = 34;
		bool isOptions = false;
		i2p::util::Mapping options;
		if (flags[1] & DATAGRAM3_FLAG_OPTIONS)
		{
			isOptions = true;
			if (!ParseDatagramOptions (options, buf, len, offset))
			{
				LogPrint (eLogWarning, "Datagram: datagram3 can't read options");
				return;
			}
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
		auto session = FindSession (ident);
		bool acknowledgeSession = false;
		bool authenticated = false;
		std::shared_ptr<const i2p::data::LeaseSet> ls;
		if (session) ls = session->GetRemoteLeaseSet ();
		if (ls && ls->IsExpired ()) ls = nullptr;
		if (!ls) ls = m_Owner->FindLeaseSet (ident);
		if (ls)
		{
			std::optional<i2p::garlic::RatchetSessionKey> remoteKey;
			if (from)
			{
				remoteKey = from->GetRemoteStaticKeyIdentity ();
				if (!ls->IsEncryptionKey (remoteKey->keyType, remoteKey->publicKey.data ()))
				{
					LogPrint (eLogError, "Datagram: Remote LeaseSet static key mismatch for datagram3 from ",
						ident.ToBase32 ());
					return;
				}
			}
			// Datagram3 itself is unauthenticated. Only a ratchet session whose
			// destination matches, or whose static key is present in the cached
			// LeaseSet, may create/refresh a reply session. Hash-only delivery
			// below remains available without authentication.
			if (from)
			{
				if (const auto destination = from->GetDestinationIdentity ())
					authenticated = *destination == ident;
				else if (remoteKey)
					authenticated = ls->IsEncryptionKey (remoteKey->keyType, remoteKey->publicKey.data ());
			}
			if (authenticated)
			{
				if (from && !from->MatchOrSetDestination (ident))
				{
					LogPrint (eLogWarning, "Datagram: datagram3 session destination changed for ", ident.ToBase32 ());
				}
				else
				{
					if (!session)
					{
						session = ObtainSession (ident);
						if (session) session->SetVersion (eDatagramV3);
					}
					if (session) session->SetRemoteLeaseSet (ls);
					acknowledgeSession = session != nullptr;
				}
			}
			else
				LogPrint (eLogWarning, "Datagram: unauthenticated datagram3 will not create a reply session");
		}

		auto r = FindHashReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3);
		if (r)
			r->Invoke (ident, fromPort, toPort, buf + offset, len - offset, isOptions ? &options : nullptr);
		else
		{
			// Internal consumers such as the torrent tracker still use the
			// full-identity callback. Promote only after ratchet-session
			// authentication; a cached LeaseSet or hash alone is never proof
			// of the sender's identity.
			auto receiver = FindReceiver (toPort, i2p::client::PROTOCOL_TYPE_DATAGRAM3);
			if (receiver && ls && authenticated)
				receiver->Invoke (
					*ls->GetIdentity (), fromPort, toPort, buf + offset, len - offset, isOptions ? &options : nullptr);
			else
				LogPrint (eLogWarning, "DatagramDestination: no hash receiver or cached identity for port ", toPort);
		}
		if (acknowledgeSession && session) session->Ack ();
	}

	std::pair<DatagramDestination::ReceiverRegistration, DatagramDestination::ReceiverRegistration>
	DatagramDestination::ClaimTunnelReceivers (const Receiver & receiver, const RawReceiver & raw, uint16_t port)
	{
		auto owner = weak_from_this ();
		if (owner.expired () || !receiver || !raw) throw std::logic_error ("Invalid UDP tunnel owner");
		auto slot = std::make_shared<detail::ReceiverSlot<Receiver>> (receiver);
		auto plain = std::make_shared<detail::ReceiverSlot<RawReceiver>> (raw);
		const auto key = MakeReceiverKey (0, port);
		{
			std::scoped_lock lock (m_ReceiversMutex, m_RawReceiversMutex);
			if (m_RawReceiversByProtocolPorts.contains (key)
				|| (port ? m_ReceiversByProtocolPorts.contains (key) : (m_DefaultReceiver || m_DefaultRawReceiver)))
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

	DatagramDestination::ReceiverRegistration DatagramDestination::SetReceiver (
		const Receiver & receiver, uint16_t port, uint8_t protocol)
	{
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		auto slot = std::make_shared<detail::ReceiverSlot<Receiver>> (receiver);
		std::vector<ReceiverSlotPtr> retired;
		{
			std::lock_guard<std::mutex> lock (m_ReceiversMutex);
			if (port || protocol)
			{
				// A (protocol, port) registration stays keyed by both fields. It
				// is never promoted to the destination-wide fallback: Java only
				// falls back to an explicitly registered (PROTO_ANY, PORT_ANY)
				// listener, and promoting would disclose one subsession's traffic
				// to another.
				const auto key = MakeReceiverKey (protocol, port);
				auto it = m_ReceiversByProtocolPorts.find (key);
				if (it != m_ReceiversByProtocolPorts.end ()) retired.push_back (std::move (it->second));
				m_ReceiversByProtocolPorts[key] = slot;
			}
			else
			{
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
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		auto slot = std::make_shared<detail::ReceiverSlot<HashReceiver>> (receiver);
		std::vector<HashReceiverSlotPtr> retired;
		{
			std::lock_guard<std::mutex> lock (m_HashReceiversMutex);
			if (port || protocol)
			{
				const auto key = MakeReceiverKey (protocol, port);
				auto it = m_HashReceiversByProtocolPorts.find (key);
				if (it != m_HashReceiversByProtocolPorts.end ()) retired.push_back (std::move (it->second));
				m_HashReceiversByProtocolPorts[key] = slot;
			}
			else
			{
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
		// Legacy callers (UDP tunnels, torrents) keep receiving every raw
		// protocol on the selected port through the protocol-0 catch-all.
		return SetRawReceiver (receiver, port, 0);
	}

	DatagramDestination::ReceiverRegistration DatagramDestination::SetRawReceiver (
		const RawReceiver & receiver, uint16_t port, uint8_t protocol)
	{
		auto owner = weak_from_this ();
		if (owner.expired ()) throw std::logic_error ("DatagramDestination receiver requires shared ownership");
		if (IsReservedRawProtocol (protocol))
		{
			// Streaming and the typed datagram protocols are consumed by their
			// own handlers, so such a registration could never receive
			// anything; refusing it keeps the rejection observable to SAM.
			LogPrint (eLogWarning, "DatagramDestination: protocol ", (int)protocol, " is not a raw receiver protocol");
			return { };
		}
		auto slot = std::make_shared<detail::ReceiverSlot<RawReceiver>> (receiver);
		std::vector<RawReceiverSlotPtr> retired;
		{
			std::lock_guard<std::mutex> lock (m_RawReceiversMutex);
			const auto key = MakeReceiverKey (protocol, port);
			auto it = m_RawReceiversByProtocolPorts.find (key);
			if (it != m_RawReceiversByProtocolPorts.end ()) retired.push_back (std::move (it->second));
			m_RawReceiversByProtocolPorts[key] = slot;
			// Only a catch-all registration participates in the historical
			// destination-wide fallback; a protocol-specific registration must
			// never capture unrelated raw protocols. The first registration (or
			// an explicit port-0 one) supplies that fallback, as before.
			if (!protocol && (!port || !m_DefaultRawReceiver || !m_DefaultRawReceiver->HasCallback ()))
			{
				if (m_DefaultRawReceiver) retired.push_back (std::move (m_DefaultRawReceiver));
				m_DefaultRawReceiver = slot;
			}
		}
		DeactivateReplacedSlots (retired);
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
			auto slot = std::static_pointer_cast<detail::ReceiverSlot<Receiver>> (identity);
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
				std::lock_guard<std::mutex> lock (m_HashReceiversMutex);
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
			auto slot = std::static_pointer_cast<detail::ReceiverSlot<RawReceiver>> (identity);
			{
				std::lock_guard<std::mutex> lock (m_RawReceiversMutex);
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
		std::lock_guard<std::mutex> lock (m_HashReceiversMutex);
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
		std::lock_guard<std::mutex> lock (m_RawReceiversMutex);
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
		switch (protocolType)
		{
		case i2p::client::PROTOCOL_TYPE_RAW:
			HandleRawDatagram (protocolType, fromPort, toPort, uncompressed.data (), uncompressedLen);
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
			HandleRawDatagram (protocolType, fromPort, toPort, uncompressed.data (), uncompressedLen);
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
			if (now - it->second->LastActivity () >= DATAGRAM_SESSION_MAX_IDLE)
			{
				LogPrint (eLogInfo, "DatagramDestination: expiring idle session with ", it->first.ToBase32 ());
				it->second->Stop ();
				it = m_Sessions.erase (it); // we are expired
			}
			else
				it++;
		}
	}

	std::shared_ptr<DatagramSession> DatagramDestination::ObtainSession (const i2p::data::IdentHash & identity)
	{
		std::shared_ptr<DatagramSession> session = nullptr;
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		auto itr = m_Sessions.find (identity);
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
					if (now - it->second->LastActivity () >= DATAGRAM_SESSION_MAX_IDLE)
					{
						it->second->Stop ();
						it = m_Sessions.erase (it);
					}
					else
						++it;
				}
				if (m_Sessions.size () >= DATAGRAM_SESSIONS_MAX_SIZE)
				{
					LogPrint (eLogWarning, "Datagram: session table is full (", m_Sessions.size (),
						"), dropping new session for ", identity.ToBase32 ());
					return nullptr;
				}
			}
			// not found, create new session
			session = std::make_shared<DatagramSession> (m_Owner, identity);
			// The destination default is normally V1/V2/V3; an unset or unknown
			// value must not leave every send unsupported.
			session->SetVersion (IsDatagramVersionSupported (m_Version) ? m_Version : eDatagramV1);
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
		if (it != m_Sessions.end ()) return it->second;
		return nullptr;
	}

	std::shared_ptr<DatagramSession::Info> DatagramDestination::GetInfoForRemote (const i2p::data::IdentHash & remote)
	{
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		for (auto & item : m_Sessions)
		{
			if (item.first == remote) return std::make_shared<DatagramSession::Info> (item.second->GetSessionInfo ());
		}
		return nullptr;
	}

	DatagramSession::DatagramSession (
		std::shared_ptr<i2p::client::ClientDestination> localDestination, const i2p::data::IdentHash & remoteIdent)
		: m_LocalDestination (localDestination)
		, m_RemoteIdent (remoteIdent)
	{
	}

	void DatagramSession::Start ()
	{
		m_LastUse.store (i2p::util::GetMillisecondsSinceEpoch (), std::memory_order_relaxed);
	}

	void DatagramSession::Stop ()
	{
		// Queued datagrams are dropped with the session: a stopped or
		// expired session has no routing path to flush them to. Stop() is
		// also the destructor path of DatagramDestination, so this is the
		// single place that releases the queue on shutdown; the counters
		// and the cached LeaseSet stay readable for a retained handle.
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_SendQueue.clear ();
	}

	bool DatagramSession::IsRatchets () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return IsRatchetsLocked ();
	}

	void DatagramSession::SetRemoteLeaseSet (std::shared_ptr<const i2p::data::LeaseSet> ls)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_RemoteLeaseSet = std::move (ls);
		m_LoggedIncompatibleLeaseSet = false;
	}

	std::shared_ptr<const i2p::data::LeaseSet> DatagramSession::GetRemoteLeaseSet () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_RemoteLeaseSet;
	}

	void DatagramSession::DropSharedRoutingPath ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (m_RoutingSession)
		{
			m_RoutingSession->SetSharedRoutingPath (nullptr);
			m_NumPathDrops.fetch_add (1, std::memory_order_relaxed);
		}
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

	void DatagramSession::SendMsg (std::shared_ptr<I2NPMessage> msg, DatagramDelivery delivery)
	{
		if (delivery.Expired ()) return;
		// Read the observer under the lock, then invoke it outside so a test
		// callback can inspect the message without re-entering the lock.
		std::function<void (const I2NPMessage &)> observer;
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			observer = m_SendObserver;
		}
		if (observer)
		{
			if (msg) observer (*msg);
			return;
		}
		std::lock_guard<std::mutex> lock (m_Mutex);
		SendMsgLocked (std::move (msg), delivery);
	}

	void DatagramSession::PruneExpiredLocked (DatagramDelivery::Clock::time_point now)
	{
		std::erase_if (m_SendQueue, [now] (const QueuedMessage & item) { return item.delivery.Expired (now); });
	}

	void DatagramSession::SendMsgLocked (std::shared_ptr<I2NPMessage> msg, DatagramDelivery delivery)
	{
		const auto admitted = DatagramDelivery::Clock::now ();
		PruneExpiredLocked (admitted);
		if (delivery.Expired (admitted) || m_SendQueue.size () >= DATAGRAM_SEND_QUEUE_MAX_SIZE) return;
		// we used this session
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		m_LastUse.store (now, std::memory_order_relaxed);
		if (msg || m_SendQueue.empty ()) m_SendQueue.push_back ({ msg, delivery });
		// flush queue right away if full
		if (!msg || m_SendQueue.size () >= DATAGRAM_SEND_QUEUE_MAX_SIZE
			|| now > m_LastFlush + DATAGRAM_MAX_FLUSH_INTERVAL)
		{
			FlushSendQueueLocked (true);
			m_LastFlush = now;
		}
	}

	DatagramSession::Info DatagramSession::GetSessionInfo () const
	{
		const auto activity = m_LastUse.load (std::memory_order_relaxed);
		std::shared_ptr<i2p::garlic::GarlicRoutingSession> routingSession;
		{
			std::lock_guard<std::mutex> lock (m_Mutex);
			routingSession = m_RoutingSession;
		}
		if (!routingSession) return DatagramSession::Info (nullptr, nullptr, activity);

		auto routingPath = routingSession->GetSharedRoutingPath ();
		if (!routingPath) return DatagramSession::Info (nullptr, nullptr, activity);
		auto lease = routingPath->remoteLease;
		auto tunnel = routingPath->outboundTunnel;
		if (lease)
		{
			if (tunnel)
				return DatagramSession::Info (lease->tunnelGateway, tunnel->GetEndpointIdentHash (), activity);
			else
				return DatagramSession::Info (lease->tunnelGateway, nullptr, activity);
		}
		else if (tunnel)
			return DatagramSession::Info (nullptr, tunnel->GetEndpointIdentHash (), activity);
		else
			return DatagramSession::Info (nullptr, nullptr, activity);
	}

	void DatagramSession::Ack ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_LastUse.store (i2p::util::GetMillisecondsSinceEpoch (), std::memory_order_relaxed);
		auto path = GetSharedRoutingPath ();
		if (path) path->updateTime = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		if (IsRatchetsLocked ())
			SendMsgLocked (nullptr); // send empty message in case if we don't have some data to send
	}

	std::shared_ptr<i2p::garlic::GarlicRoutingPath> DatagramSession::GetSharedRoutingPath ()
	{
		// Precondition: the caller holds m_Mutex (Ack(),
		// FlushSendQueueLocked() and the recursive re-entry at the end of
		// this function all do). The method mutates m_RemoteLeaseSet,
		// m_RequestingLS, m_RoutingSession and m_PendingRoutingSessions, and
		// it may rebuild the path once after a ratchet tag cleanup; holding
		// the lock is what makes that re-entry safe. It also performs a netDb
		// lookup and may start a LeaseSet request, so it must not be called
		// while a tunnel or session lock is already held.
		if (!m_RemoteLeaseSet || m_RemoteLeaseSet->IsExpired ())
		{
			m_RemoteLeaseSet = m_LocalDestination->FindLeaseSet (m_RemoteIdent);
			if (!m_RemoteLeaseSet)
			{
				if (!m_RequestingLS)
				{
					m_RequestingLS = true;
					m_LocalDestination->RequestDestination (m_RemoteIdent,
						std::bind (
							&DatagramSession::HandleLeaseSetUpdated, shared_from_this (), std::placeholders::_1));
				}
				return nullptr;
			}
		}

		if (m_RemoteLeaseSet)
		{
			// A standard LS2 that advertises no key type this destination can
			// use has no encryptor (LeaseSet2::IsIncompatibleCrypto). The
			// ElGamal/AES fallback in GetRoutingSession would then encrypt
			// with a null encryptor and send an uninitialised block. LS1 is
			// excluded because its incompatibility flag describes inbound
			// ElGamal support, while outbound encryption still uses the
			// advertised LS1 key.
			if (m_RemoteLeaseSet->GetStoreType () != i2p::data::NETDB_STORE_TYPE_LEASESET
				&& m_RemoteLeaseSet->IsIncompatibleCrypto ())
			{
				if (!m_LoggedIncompatibleLeaseSet)
				{
					LogPrint (eLogError, "Datagram: Remote LeaseSet has no usable encryption key for ",
						m_RemoteIdent.ToBase32 ());
					m_LoggedIncompatibleLeaseSet = true;
				}
				return nullptr;
			}
			m_LoggedIncompatibleLeaseSet = false;
		}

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
						m_PendingRoutingSessions.push_back (m_RoutingSession);
				}
			}
		}

		if (!m_RoutingSession) return nullptr;
		auto path = m_RoutingSession->GetSharedRoutingPath ();
		if (path && m_RoutingSession->IsRatchets () && m_RoutingSession->CleanupUnconfirmedTags ())
		{
			LogPrint (eLogDebug, "Datagram: path reset");
			m_RoutingSession->SetSharedRoutingPath (nullptr);
			m_RoutingSession = nullptr; // re-query garlic session, it gets restarted if inactive
			return GetSharedRoutingPath ();
		}

		if (path)
		{
			if (path->outboundTunnel && !path->outboundTunnel->IsEstablished ())
			{
				// bad outbound tunnel, switch outbound tunnel
				path->outboundTunnel
					= m_LocalDestination->GetTunnelPool ()->GetNextOutboundTunnel (path->outboundTunnel);
				if (!path->outboundTunnel) m_RoutingSession->SetSharedRoutingPath (nullptr);
			}

			if (path->remoteLease && path->remoteLease->ExpiresWithin (DATAGRAM_SESSION_LEASE_HANDOVER_WINDOW))
			{
				// bad lease, switch to next one
				if (m_RemoteLeaseSet)
				{
					auto ls = m_RemoteLeaseSet->GetNonExpiredLeasesExcluding (
						[&] (const i2p::data::Lease & l) -> bool { return l.tunnelID == path->remoteLease->tunnelID; });
					auto sz = ls.size ();
					if (sz)
					{
						int idx = -1;
						if (m_LocalDestination) idx = m_LocalDestination->GetRng () () % sz;
						if (idx < 0) idx = i2p::crypto::RandomBelow (static_cast<uint32_t> (sz));
						path->remoteLease = ls[idx];
					}
					else
						m_RoutingSession->SetSharedRoutingPath (nullptr);
				}
				else
				{
					// no remote lease set?
					LogPrint (
						eLogWarning, "DatagramSession: no cached remote lease set for ", m_RemoteIdent.ToBase32 ());
					m_RoutingSession->SetSharedRoutingPath (nullptr);
				}
			}
		}
		else
		{
			// no current path, make one
			path = std::make_shared<i2p::garlic::GarlicRoutingPath> ();

			if (m_RemoteLeaseSet)
			{
				// pick random next good lease
				auto ls = m_RemoteLeaseSet->GetNonExpiredLeases ();
				auto sz = ls.size ();
				if (sz)
				{
					int idx = -1;
					if (m_LocalDestination) idx = m_LocalDestination->GetRng () () % sz;
					if (idx < 0) idx = i2p::crypto::RandomBelow (static_cast<uint32_t> (sz));
					path->remoteLease = ls[idx];
				}
				else
					return nullptr;

				auto leaseRouter = i2p::data::netdb.FindRouter (path->remoteLease->tunnelGateway);
				path->outboundTunnel = m_LocalDestination->GetTunnelPool ()->GetNextOutboundTunnel (nullptr,
					leaseRouter ? leaseRouter->GetCompatibleTransports (false)
								: (i2p::data::RouterInfo::CompatibleTransports)i2p::data::RouterInfo::eAllTransports);
				if (!path->outboundTunnel) return nullptr;
			}
			else
			{
				// no remote lease set currently, bail
				LogPrint (eLogWarning, "DatagramSession: no remote lease set found for ", m_RemoteIdent.ToBase32 ());
				return nullptr;
			}
			m_RoutingSession->SetSharedRoutingPath (path);
		}
		return path;
	}

	void DatagramSession::HandleLeaseSetUpdated (std::shared_ptr<i2p::data::LeaseSet> ls)
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_RequestingLS = false;
		if (ls)
		{
			// only update lease set if found and newer than previous lease set
			uint64_t oldExpire = 0;
			if (m_RemoteLeaseSet) oldExpire = m_RemoteLeaseSet->GetExpirationTime ();
			if (ls && ls->GetExpirationTime () > oldExpire)
			{
				m_RemoteLeaseSet = ls;
				m_LoggedIncompatibleLeaseSet = false;
			}
		}
		FlushSendQueueLocked (false); // process deferred flush
	}

	void DatagramSession::RequestUpdatedLeaseSet ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		if (!m_RequestingLS)
		{
			m_RequestingLS = true;
			m_LocalDestination->RequestDestination (m_RemoteIdent,
				std::bind (&DatagramSession::HandleLeaseSetUpdated, shared_from_this (), std::placeholders::_1));
		}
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
		auto routingPath = GetSharedRoutingPath ();
		if (!routingPath && waitForLeaseSet && m_RequestingLS) return; // defer to HandleLeaseSetUpdated
		// if we don't have a routing path we will drop all queued messages
		if (routingPath && routingPath->outboundTunnel && routingPath->remoteLease)
		{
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
				if (!msgs.empty ())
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
						if (!delivery.Expired ()) routingPath->outboundTunnel->SendTunnelDataMsgs (send);
						send.clear ();
					}
				}
				if (!send.empty ()) routingPath->outboundTunnel->SendTunnelDataMsgs (send);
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

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SSU2Session.
 *
 * Implements the SSU2 handshake (SessionRequest/Created/Confirmed,
 * Retry, TokenRequest), data-phase packet encoding, ACK generation,
 * fragmentation and block handlers including relay, address, RouterInfo
 * and peer-test processing. Timers and the negotiated MTU govern
 * retransmission and payload sizing.
 *
 */

#include <string.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>
#include <utility>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include "Log.h"
#include "Modern.h"
#include "SecureBytes.h"
#include "Random.h"
#include "Blocklist.h"
#include "Transports.h"
#include "Gzip.h"
#include "NetDb.hpp"
#include "SSU2.h"
#include "SSU2Session.h"

namespace i2p
{
namespace transport
{
	namespace
	{
		bool HasDateTimeFirstBlock (const uint8_t * buf, size_t len)
		{
			// SSU2Payload.processPayload(..., isHandshake=true) requires the
			// first handshake block to be DateTime with exactly four data bytes.
			return len >= 7 && buf[0] == eSSU2BlkDateTime && bufbe16toh (buf + 1) == 4;
		}

		bool SamePeerTestAddress (const boost::asio::ip::address & left, const boost::asio::ip::address & right)
		{
			if (left.is_v4 () != right.is_v4 ()) return false;
			if (left.is_v4 ()) return left.to_v4 () == right.to_v4 ();
			// Java compares IPv6 PeerTest sources on the /64 prefix.
			const auto l = left.to_v6 ().to_bytes ();
			const auto r = right.to_v6 ().to_bytes ();
			return std::equal (l.begin (), l.begin () + 8, r.begin ());
		}

		// Build a DateTime-augmented data payload in out. Java
		// PacketBuilder2 inserts DateTime after ACKs/fragments/other blocks
		// and before padding when the pre-padding size plus 7 bytes fits the
		// current MTU payload budget. Returns the new length, or zero when the
		// payload shape or capacity cannot accept a DateTime block.
		size_t AppendPeriodicDateTime (
			uint8_t * out, size_t capacity, const uint8_t * buf, size_t len, uint32_t seconds)
		{
			if (!out || !buf || !len || len > SSU2_MAX_PACKET_SIZE || capacity < 8) return 0;
			capacity = std::min<size_t> (capacity, SSU2_MAX_PACKET_SIZE);
			size_t offset = 0, contentEnd = len;
			bool gotPadding = false, hasTermination = false;
			while (offset < len)
			{
				if (len - offset < 3) return 0;
				const uint8_t type = buf[offset];
				const size_t size = bufbe16toh (buf + offset + 1);
				if (size > len - offset - 3) return 0;
				if (gotPadding) return 0;
				if (type == eSSU2BlkTermination) hasTermination = true;
				if (type == eSSU2BlkPadding)
				{
					gotPadding = true;
					contentEnd = offset;
				}
				offset += 3 + size;
			}
			if (offset != len || hasTermination) return 0;
			if (contentEnd + 7 > capacity) return 0;
			const size_t padLen = len - contentEnd;
			const size_t padCapacity = capacity - contentEnd - 7;
			memcpy (out, buf, contentEnd);
			size_t outLen = contentEnd;
			out[outLen++] = eSSU2BlkDateTime;
			htobe16buf (out + outLen, 4);
			outLen += 2;
			htobe32buf (out + outLen, seconds);
			outLen += 4;
			if (padLen >= 3 && padCapacity >= 3)
			{
				const size_t oldPadSize = padLen - 3;
				const size_t newPadSize = std::min (oldPadSize, padCapacity - 3);
				out[outLen++] = eSSU2BlkPadding;
				htobe16buf (out + outLen, static_cast<uint16_t> (newPadSize));
				outLen += 2;
				if (newPadSize)
				{
					memcpy (out + outLen, buf + contentEnd + 3, newPadSize);
					outLen += newPadSize;
				}
			}
			return outLen >= 8 ? outLen : 0;
		}
	}

	bool SSU2IncompleteMessage::AttachNextFragment (const uint8_t * fragment, size_t fragmentSize)
	{
		if (!msg || !fragment) return false;
		if (msg->len + fragmentSize > I2NP_MAX_MESSAGE_SIZE)
		{
			LogPrint (eLogError, "SSU2: I2NP message exceeds maximum size ", I2NP_MAX_MESSAGE_SIZE);
			return false;
		}
		if (msg->len + fragmentSize > msg->maxLen)
		{
			LogPrint (eLogInfo, "SSU2: I2NP message size ", msg->maxLen, " is not enough");
			auto newMsg = NewI2NPMessage (msg->len + fragmentSize);
			if (!newMsg || newMsg->maxLen < msg->len + fragmentSize)
			{
				LogPrint (eLogError, "SSU2: I2NP message cannot grow to ", msg->len + fragmentSize);
				return false;
			}
			*newMsg = *msg;
			msg = newMsg;
		}
		if (msg->Concat (fragment, fragmentSize) < fragmentSize)
		{
			LogPrint (eLogError, "SSU2: I2NP buffer overflow ", msg->maxLen);
			return false;
		}
		nextFragmentNum++;
		return true;
	}

	bool SSU2IncompleteMessage::ConcatOutOfSequenceFragments ()
	{
		bool isLast = false;
		while (outOfSequenceFragments)
		{
			if (outOfSequenceFragments->fragmentNum == nextFragmentNum)
			{
				if (!AttachNextFragment (outOfSequenceFragments->buf, outOfSequenceFragments->len)) return false;
				// Release the same fixed slab that AddOutOfSequenceFragment()
				// charged, independently of the payload length.
				constexpr size_t slab = sizeof (SSU2IncompleteMessage::Fragment);
				outOfSequenceBytes -= std::min (outOfSequenceBytes, slab);
				if (numOutOfSequenceFragments) --numOutOfSequenceFragments;
				isLast = outOfSequenceFragments->isLast;
				if (isLast)
				{
					outOfSequenceFragments = nullptr;
					outOfSequenceBytes = 0;
					numOutOfSequenceFragments = 0;
				}
				else
					outOfSequenceFragments = outOfSequenceFragments->next;
			}
			else
				break;
		}
		return isLast;
	}

	void SSU2IncompleteMessage::AddOutOfSequenceFragment (std::shared_ptr<SSU2IncompleteMessage::Fragment> fragment)
	{
		if (!fragment || !fragment->fragmentNum) return; // fragment 0 not allowed
		if (fragment->fragmentNum < nextFragmentNum) return; // already processed
		// Java InboundMessageState.receiveFragment() rejects additional
		// fragments at or above an already-known last fragment. Do the same
		// so an attacker cannot make ConcatOutOfSequenceFragments() truncate
		// the message at a lower "last" fragment.
		if (lastFragmentNum >= 0 && (fragment->isLast || fragment->fragmentNum >= lastFragmentNum))
		{
			LogPrint (eLogWarning, "SSU2: Fragment ", fragment->fragmentNum, " after last fragment ", lastFragmentNum);
			return;
		}
		// Charge the fixed fragment slab, not the bytes it carries: every
		// queued Fragment already owns a full SSU2_MAX_PACKET_SIZE buffer, so
		// accounting for `len` would under-count the memory an attacker can
		// pin with tiny fragments. The per-message fragment count is also
		// bounded by what a reassembled I2NP message can need.
		constexpr size_t slab = sizeof (SSU2IncompleteMessage::Fragment);
		if (numOutOfSequenceFragments >= SSU2_MAX_FRAGMENTS_PER_MESSAGE
			|| numOutOfSequenceFragments >= SSU2_MAX_OUT_OF_SEQUENCE_FRAGMENTS
			|| outOfSequenceBytes + slab > SSU2_MAX_OUT_OF_SEQUENCE_BYTES)
		{
			LogPrint (eLogWarning, "SSU2: Out-of-sequence fragment budget exceeded for message");
			return;
		}
		if (!outOfSequenceFragments)
			outOfSequenceFragments = fragment;
		else
		{
			auto frag = outOfSequenceFragments;
			std::shared_ptr<Fragment> prev;
			do
			{
				if (fragment->fragmentNum < frag->fragmentNum) break; // found
				if (fragment->fragmentNum == frag->fragmentNum) return; // duplicate
				prev = frag;
				frag = frag->next;
			} while (frag);
			fragment->next = frag;
			if (prev)
				prev->next = fragment;
			else
				outOfSequenceFragments = fragment;
		}
		outOfSequenceBytes += slab;
		++numOutOfSequenceFragments;
		if (fragment->isLast) lastFragmentNum = fragment->fragmentNum;
	}

	// m_MaxPayloadSize starts from the IPv6 worst case (no IPv4 header)
	// and is replaced by AdjustMaxPayloadSize() once the local address,
	// MTU and negotiated version are known. Keep the initial value
	// conservative: the first packets are sized from it before the
	// address-specific MTU is applied, so it must never exceed what any
	// supported family can carry.
	SSU2Session::SSU2Session (SSU2Server & server, std::shared_ptr<const i2p::data::RouterInfo> in_RemoteRouter,
		std::shared_ptr<const i2p::data::RouterInfo::Address> addr)
		: TransportSession (in_RemoteRouter, SSU2_CONNECT_TIMEOUT)
		, m_Server (server)
		, m_Address (addr)
		, m_RemoteTransports (0)
		, m_RemotePeerTestTransports (0)
		, m_RemoteVersion (0)
		, m_DestConnID (0)
		, m_SourceConnID (0)
		, m_State (eSSU2SessionStateUnknown)
		, m_SendPacketNum (0)
		, m_HighestReceivedPacketNum (0)
		, m_IsDataReceived (false)
		, m_IsInvalidMessage (false)
		, m_ReceivedTermination (false)
		, m_RTT (SSU2_UNKNOWN_RTT)
		, m_RTTDeviation (0)
		, m_MsgLocalExpirationTimeout (I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_MAX)
		, m_MsgLocalSemiExpirationTimeout (I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_MAX / 2)
		, m_WindowSize (SSU2_MIN_WINDOW_SIZE)
		, m_RTO (SSU2_INITIAL_RTO)
		, m_RelayTag (0)
		, m_ConnectTimer (server.GetService ())
		, m_TerminationReason (eSSU2TerminationReasonNormalClose)
		, m_MaxPayloadSize (SSU2_MAX_PACKET_SIZE - IPV6_HEADER_SIZE - UDP_HEADER_SIZE - 32)
		, // max size
		m_LastResendTime (0)
		, m_LastResendAttemptTime (0)
		, m_NextRouterInfoResendTime (0)
		, m_LastFirewallPingTimestamp (0)
	{
		if (in_RemoteRouter) m_ShouldSendToken = ShouldSendSSU2Token (*in_RemoteRouter);
		if (in_RemoteRouter && m_Address)
		{
			// outgoing
			SetRemoteEndpoint (
				boost::asio::ip::udp::endpoint (m_Address->host, static_cast<uint16_t> (m_Address->port)));
			m_RemoteTransports = in_RemoteRouter->GetCompatibleTransports (false);
			m_RemoteVersion = in_RemoteRouter->GetVersion ();
			if (in_RemoteRouter->IsSSU2PeerTesting (true)) m_RemotePeerTestTransports |= i2p::data::RouterInfo::eSSU2V4;
			if (in_RemoteRouter->IsSSU2PeerTesting (false))
				m_RemotePeerTestTransports |= i2p::data::RouterInfo::eSSU2V6;
			try
			{
				i2p::crypto::FillRandomBytes (
					std::span { reinterpret_cast<uint8_t *> (&m_DestConnID), sizeof (m_DestConnID) });
				i2p::crypto::FillRandomBytes (
					std::span { reinterpret_cast<uint8_t *> (&m_SourceConnID), sizeof (m_SourceConnID) });
			}
			catch (const std::runtime_error &)
			{
				m_DestConnID = m_SourceConnID = 0;
				m_State = eSSU2SessionStateTerminated;
				m_Terminated.store (true, std::memory_order_release);
				LogPrint (eLogError, "SSU2: Session connection IDs unavailable");
			}
			AdjustMaxPayloadSize ();
		}
	}

	SSU2Session::~SSU2Session ()
	{
		OPENSSL_cleanse (m_KeyDataSend, sizeof (m_KeyDataSend));
		OPENSSL_cleanse (m_KeyDataReceive, sizeof (m_KeyDataReceive));
	}

	void SSU2Session::Connect ()
	{
		if (m_State == eSSU2SessionStateUnknown || m_State == eSSU2SessionStateTokenReceived)
		{
			LogPrint (eLogDebug, "SSU2: Connecting to ", GetRemoteEndpoint (), " (",
				i2p::data::GetIdentHashAbbreviation (GetRemoteIdentity ()->GetIdentHash ()), ")");
			ScheduleConnectTimer ();
			auto token = m_Server.FindOutgoingToken (m_RemoteEndpoint);
			if (token)
			{
				if (!SendSessionRequest (token)) Terminate ();
			}
			else
			{
				m_State = eSSU2SessionStateUnknown;
				SendTokenRequest ();
			}
		}
	}

	void SSU2Session::CancelConnectTimer ()
	{
		// cancel() cannot recall a success already queued for dispatch.
		++m_ConnectGeneration;
		m_ConnectTimer.cancel ();
	}

	void SSU2Session::ScheduleConnectTimer ()
	{
		CancelConnectTimer ();
		m_ConnectTimer.expires_after (std::chrono::seconds (SSU2_CONNECT_TIMEOUT));
		m_ConnectTimer.async_wait (
			[weak = weak_from_this (), generation = m_ConnectGeneration] (const boost::system::error_code & ec)
			{
				if (auto self = weak.lock ()) self->HandleConnectTimer (generation, ec);
			});
	}

	void SSU2Session::HandleConnectTimer (uint64_t generation, const boost::system::error_code & ecode)
	{
		if (!ecode && generation == m_ConnectGeneration && !IsTerminated () && !IsEstablished ())
		{
			// timeout expired
			if (m_State == eSSU2SessionStateIntroduced) // WaitForIntroducer
				LogPrint (eLogWarning, "SSU2: Session was not introduced after ", SSU2_CONNECT_TIMEOUT, " seconds");
			else
				LogPrint (eLogWarning, "SSU2: Session with ", m_RemoteEndpoint, " was not established after ",
					SSU2_CONNECT_TIMEOUT, " seconds");
			Terminate ();
		}
	}

	bool SSU2Session::SignControl (
		Purpose purpose, const uint8_t * other, std::span<const uint8_t> fields, SignedControl complete)
	{
		auto peer = GetRemoteIdentity ();
		const auto identity = i2p::context.GetIdentity ();
		if (!peer || !identity || !IsEstablished () || fields.size () > 32 || !complete) return false;
		const auto & local = identity->GetIdentHash ();
		const auto & bob = purpose == Purpose::BobReject ? local : peer->GetIdentHash ();
		const size_t prefix = other ? 64 : 32;
		std::array<uint8_t, 96> payload { };
		memcpy (payload.data (), bob.data (), 32);
		if (other) memcpy (payload.data () + 32, other, 32);
		memcpy (payload.data () + prefix, fields.data (), fields.size ());
		const auto input = i2p::data::SSU2SignatureInput::Decode (purpose, { payload.data (), prefix + fields.size () },
			{ local.data (), local.len }, i2p::util::GetSecondsSinceEpoch ());
		if (!input) return false;
		return m_Server.QueueSignature (*input,
			[weak = weak_from_this (), peer, endpoint = m_RemoteEndpoint, complete = std::move (complete),
				input = *input, prefix] (std::span<const uint8_t> signature)
			{
				auto self = weak.lock ();
				if (!self || !self->IsEstablished () || self->GetRemoteIdentity () != peer || self->RetiredByBan ()
					|| self->GetRemoteEndpoint () != endpoint
					|| self->m_Server.FindSession (peer->GetIdentHash ()) != self)
					return;
				const auto bytes = input.Payload ().subspan (prefix);
				std::vector<uint8_t> result (bytes.begin (), bytes.end ());
				result.insert (result.end (), signature.begin (), signature.end ());
				complete (*self, result);
			});
	}

	// RelayRequest (Alice to Bob) asks Bob to introduce this session to
	// Charlie, who answers with a HolePunch. The pending introduction is
	// keyed by a random nonce with a bounded lifetime and a per-role
	// expiry; the nonce also derives the pairwise connection IDs of the
	// new session, so the three parties agree on them without exchanging
	// them in the clear. The relay signature covers "RelayRequestData" ||
	// bhash || chash || the relay fields.
	bool SSU2Session::Introduce (std::shared_ptr<SSU2Session> session, uint32_t relayTag)
	{
		// we are Alice
		if (!session || !relayTag || session->GetState () != eSSU2SessionStateIntroduced) return false;
		// find local address to introduce
		auto localAddress = session->FindLocalAddress ();
		if (!localAddress || localAddress->host.is_unspecified () || !localAddress->port)
		{
			// can't introduce invalid endpoint
			LogPrint (eLogWarning, "SSU2: Can't find local address to introduce");
			return false;
		}
		// create nonce
		uint32_t nonce;
		try
		{
			i2p::crypto::FillRandomBytes (std::span { reinterpret_cast<uint8_t *> (&nonce), sizeof (nonce) });
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogError, "SSU2: Introduction randomness unavailable");
			return false;
		}
		if (m_RelaySessions.size () >= SSU2_MAX_RELAY_SESSIONS)
		{
			LogPrint (eLogWarning, "SSU2: Too many pending relay introductions ", m_RelaySessions.size ());
			return false;
		}
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		const auto charlie = session->GetRemoteIdentity ();
		if (!charlie) return false;
		std::array<uint8_t, 32> data { };
		htobe32buf (data.data (), nonce);
		htobe32buf (data.data () + 4, relayTag);
		htobe32buf (data.data () + 8, static_cast<uint32_t> (ts / 1000));
		data[12] = 2;
		const size_t asz = CreateEndpoint (data.data () + 14, 18,
			boost::asio::ip::udp::endpoint (localAddress->host, static_cast<uint16_t> (localAddress->port)));
		if (!asz) return false;
		data[13] = static_cast<uint8_t> (asz);
		return SignControl (Purpose::RelayRequest, charlie->GetIdentHash ().data (), { data.data (), 14 + asz },
			[weak = session->weak_from_this (), charlie, nonce] (
				SSU2Session & self, std::span<const uint8_t> signedFields)
			{
				auto target = weak.lock ();
				if (target && target->GetState () == eSSU2SessionStateIntroduced
					&& target->GetRemoteIdentity () == charlie)
					self.FinishIntroduction (target, nonce, signedFields);
			});
	}

	void SSU2Session::FinishIntroduction (
		const std::shared_ptr<SSU2Session> & session, uint32_t nonce, std::span<const uint8_t> signedFields)
	{
		const auto bob = GetRemoteIdentity ();
		if (!bob || signedFields.size () + 4 > m_MaxPayloadSize || m_RelaySessions.size () >= SSU2_MAX_RELAY_SESSIONS)
		{
			session->Terminate ();
			return;
		}
		const auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
		packet->payload[0] = eSSU2BlkRelayRequest;
		packet->payload[3] = 0;
		memcpy (packet->payload + 4, signedFields.data (), signedFields.size ());
		packet->payloadSize = 4 + signedFields.size ();
		htobe16buf (packet->payload + 1, static_cast<uint16_t> (packet->payloadSize - 3));
		packet->payloadSize
			+= CreatePaddingBlock (packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
		// send
		if (!m_RelaySessions.emplace (nonce, RelaySession { session, ts / 1000, eSSU2RelayRoleAlice }).second)
		{
			LogPrint (eLogWarning, "SSU2: Relay nonce ", nonce, " already exists");
			session->Terminate ();
			return;
		}
		session->m_Introducer = bob->GetIdentHash ();
		session->m_SourceConnID = htobe64 (((uint64_t)nonce << 32) | nonce);
		session->m_DestConnID = ~session->m_SourceConnID;
		if (!m_Server.AddSession (session))
		{
			m_RelaySessions.erase (nonce);
			session->Terminate ();
			return;
		}
		uint32_t packetNum = 0;
		if (!SendData (packet->payload, packet->payloadSize, 0, &packetNum))
		{
			m_RelaySessions.erase (nonce);
			session->Terminate ();
			return;
		}
		packet->sendTime = ts;
		m_SentPackets.emplace (packetNum, packet);
	}

	bool SSU2Session::WaitForIntroduction ()
	{
		if (IsTerminated () || m_State != eSSU2SessionStateUnknown) return false;
		// The signer retains only a weak target. Own and count this
		// attempt until AddSession transfers it to the connection table.
		if (!m_Server.m_Capacity.Admit (m_CapacitySlot, true))
		{
			Terminate ();
			return false;
		}
		m_Server.m_WaitingForIntroduction.insert (shared_from_this ());
		m_State = eSSU2SessionStateIntroduced;
		ScheduleConnectTimer ();
		return true;
	}

	void SSU2Session::ConnectAfterIntroduction ()
	{
		if (m_State == eSSU2SessionStateIntroduced)
		{
			// we are Alice keep ConnIDs used for introduction, because Charlie
			// waits for SessionRequest from us
			m_Introducer.reset ();
			m_State = eSSU2SessionStateTokenReceived;
			// move session to pending outgoing
			if (m_Server.AddPendingOutgoingSession (shared_from_this ()))
			{
				m_Server.RemoveSession (GetConnID (), shared_from_this ());
				// update endpoint in profile because we know it now
				auto identity = GetRemoteIdentity ();
				if (identity)
				{
					auto profile = i2p::data::GetRouterProfile (identity->GetIdentHash ());
					if (profile) profile->SetLastEndpoint (m_RemoteEndpoint);
				}
				// connect
				LogPrint (eLogDebug, "SSU2: Connecting after introduction to ", GetIdentHashBase64 ());
				Connect ();
			}
			else
			{
				LogPrint (eLogError, "SSU2: Session ", GetConnID (), " is already pending");
				Done ();
			}
		}
	}

	void SSU2Session::SendPeerTest ()
	{
		if (!IsEstablished () || IsTerminated ()) return;
		// A delayed test may use a migrated session or a new local IP.
		if (IsSSU2TestAddressTooClose (m_RemoteEndpoint.address ())) return;
		// we are Alice
		if (!m_Server.IsPeerTestSessionAdmissionAllowed ())
		{
			LogPrint (eLogWarning, "SSU2: Too many PeerTest sessions, not starting a test");
			return;
		}
		uint32_t nonce;
		try
		{
			i2p::crypto::FillRandomBytes (std::span { reinterpret_cast<uint8_t *> (&nonce), sizeof (nonce) });
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogError, "SSU2: PeerTest randomness unavailable");
			return;
		}
		auto localAddress = FindLocalAddress ();
		if (!localAddress || !localAddress->port || localAddress->host.is_unspecified ()
			|| localAddress->host.is_v4 () != m_RemoteEndpoint.address ().is_v4 ())
			return;
		std::array<uint8_t, 28> data { };
		data[0] = 2;
		htobe32buf (data.data () + 1, nonce);
		htobe32buf (data.data () + 5, static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ()));
		const auto asz = CreateEndpoint (data.data () + 10, 18,
			boost::asio::ip::udp::endpoint (localAddress->host, static_cast<uint16_t> (localAddress->port)));
		if (!asz) return;
		data[9] = static_cast<uint8_t> (asz);
		SignControl (Purpose::AliceTest, nullptr, { data.data (), 10 + asz },
			[nonce] (SSU2Session & self, std::span<const uint8_t> fields) { self.FinishPeerTest (nonce, fields); });
	}

	void SSU2Session::FinishPeerTest (uint32_t nonce, std::span<const uint8_t> signedFields)
	{
		if (!m_Server.IsPeerTestSessionAdmissionAllowed () || IsSSU2TestAddressTooClose (m_RemoteEndpoint.address ()))
			return;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
		packet->payloadSize = CreatePeerTestBlock (packet->payload, m_MaxPayloadSize, 1, eSSU2PeerTestCodeAccept,
			nullptr, signedFields.data (), signedFields.size ());
		if (!packet->payloadSize) return;
		// session for message 5
		auto session = std::make_shared<SSU2PeerTestSession> (m_Server, htobe64 (((uint64_t)nonce << 32) | nonce), 0);
		if (!m_Server.AddSession (session)
			|| !m_Server.AddRequestedPeerTest (nonce, session, shared_from_this (), ts / 1000))
		{
			LogPrint (eLogWarning, "SSU2: Could not register the PeerTest session for nonce ", nonce);
			session->Terminate ();
			return;
		}
		// peer test block
		{
			packet->payloadSize
				+= CreatePaddingBlock (packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
			uint32_t packetNum = 0;
			if (SendData (packet->payload, packet->payloadSize, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED, &packetNum))
			{
				packet->sendTime = ts;
				m_SentPackets.emplace (packetNum, packet);
			}
			else
			{
				m_Server.m_RequestedPeerTests.erase (nonce);
				session->Terminate ();
				return;
			}
			LogPrint (eLogDebug, "SSU2: PeerTest msg=1 sent to ",
				i2p::data::GetIdentHashAbbreviation (GetRemoteIdentity ()->GetIdentHash ()));
		}
	}

	void SSU2Session::SendKeepAlive ()
	{
		if (IsEstablished ())
		{
			uint8_t payload[20];
			size_t payloadSize = CreatePaddingBlock (payload, 20, 8);
			SendData (payload, payloadSize, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED);
		}
	}

	bool SSU2Session::SendFirewallPing (uint64_t nowMs)
	{
		// One Padding block, no immediate-ACK flag, no reliable state and
		// no retransmission. recordActivity=false keeps idle termination
		// authoritative even though the packet consumes a packet number
		// and normal server send budget.
		if (!IsEstablished () || !m_Address) return false;
		uint8_t payload[20];
		const size_t payloadSize = CreatePaddingBlock (payload, sizeof (payload), 8);
		if (!payloadSize) return false;
		// Keep the firewall ping padding-only even on a periodic packet
		// number so the peer's non-activity classifier remains valid.
		if (!SendData (payload, payloadSize, 0, nullptr, nullptr, false, false, false)) return false;
		m_LastFirewallPingTimestamp = nowMs;
		return true;
	}

	void SSU2Session::Terminate ()
	{
		if (m_Terminated.exchange (true, std::memory_order_acq_rel)) return;
		auto state = m_State.exchange (eSSU2SessionStateTerminated);
		OPENSSL_cleanse (m_KeyDataSend, sizeof (m_KeyDataSend));
		OPENSSL_cleanse (m_KeyDataReceive, sizeof (m_KeyDataReceive));
		if (state != eSSU2SessionStateTerminated)
		{
			CancelConnectTimer ();
			ClearOnEstablished ();
			if (m_RelayTag && !IsOutgoing ()) m_Server.RemoveRelay (m_RelayTag, shared_from_this ());
			// Only sessions that actually reached the data phase may feed the
			// hole-punch cache. A pre-auth handshake
			// (TokenRequest/SessionRequest or a failed SessionCreated) must not
			// publish an endpoint.
			if (state == eSSU2SessionStateEstablished || state == eSSU2SessionStateClosing
				|| state == eSSU2SessionStateClosingConfirmed)
				m_Server.AddConnectedRecently (m_RemoteEndpoint, GetLastActivityTimestamp ());
			m_SentHandshakePacket.reset (nullptr);
			m_InboundConfirmation.reset ();
			m_SessionConfirmedFragmentsOut.clear ();
			m_PathChallenge.reset (nullptr);
			// Release handshake secret state promptly instead of waiting
			// for the last deferred session owner to run its destructor.
			ResetHandshakeCryptoState ();
			{
				std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
				if (!m_IntermediateQueue.empty ()) m_SendQueue.splice (m_SendQueue.end (), m_IntermediateQueue);
			}
			for (auto & it : m_SendQueue) it->Drop ();
			m_SendQueue.clear ();
			SetSendQueueSize (0);
			m_SentPackets.clear ();
			m_Waiting.clear ();
			m_ReceivedPackets.reset ();
			m_SessionConfirmedFragments.clear ();
			m_SessionConfirmedNumFragments = 0;
			m_IncompleteMessages.clear ();
			m_RelaySessions.clear ();
			m_RecentRelayRequests.clear ();
			m_ReceivedI2NPMsgIDs.clear ();
			m_Server.m_WaitingForIntroduction.erase (shared_from_this ());
			m_Server.RemovePendingOutgoingSession (m_RemoteEndpoint, shared_from_this ());
			m_Server.RemoveSession (m_SourceConnID, shared_from_this ());
			m_CapacitySlot.Release ();
			ConfirmRetirement ();
			transports.PeerDisconnected (shared_from_this ());
			if (RetiredByBan ()) return;
			auto remoteIdentity = GetRemoteIdentity ();
			if (remoteIdentity)
				LogPrint (eLogDebug, "SSU2: Session with ", GetRemoteEndpoint (), " (",
					i2p::data::GetIdentHashAbbreviation (remoteIdentity->GetIdentHash ()), ") terminated");
			else
				LogPrint (eLogDebug, "SSU2: Session with ", GetRemoteEndpoint (), " terminated");
		}
	}

	void SSU2Session::RequestTermination (SSU2TerminationReason reason)
	{
		if (m_State == eSSU2SessionStateEstablished)
		{
			m_TerminationReason = reason;
			const bool sealed = SendTermination ();
			m_State = eSSU2SessionStateClosing;
			// Stop terminates synchronously after this call.
			if (reason == eSSU2TerminationReasonRouterShutdown) return;
			if (sealed)
			{
				try
				{
					m_Server.RememberClose (*this, i2p::util::GetMonotonicMilliseconds ());
				}
				catch (const std::bad_alloc &)
				{
					// Cache admission is optional under pressure.
					++m_Server.m_Refused;
				}
			}
		}
		Done ();
	}

	void SSU2Session::Established ()
	{
		// A stale completion cannot publish a replacement for a reused
		// connection ID, release queued data or invoke callbacks.
		const auto owner = m_Server.m_Sessions.find (m_SourceConnID);
		if (owner == m_Server.m_Sessions.end () || owner->second.get () != this || !GetRemoteIdentity ()
			|| IsTerminated () || RetiredByBan ())
		{
			Terminate ();
			return;
		}
		const bool ackConfirmed = m_State == eSSU2SessionStateSessionCreatedSent;
		if (!ackConfirmed && m_State != eSSU2SessionStateSessionConfirmedSent) return;
		m_PathMtu.Reset (m_MaxPayloadSize, m_RemoteEndpoint.address ().is_v6 (), GetVersion (), m_SendPacketNum, false);
		m_MaxPayloadSize = m_PathMtu.Current ();
		m_State = eSSU2SessionStateEstablished;
		m_Server.AddSessionByRouterHash (shared_from_this ());
		m_EphemeralKeys = nullptr;
		m_NoiseState.reset (nullptr);
		m_SessionConfirmedFragmentsOut.clear ();
		m_SessionConfirmedFragments.clear ();
		m_SessionConfirmedNumFragments = 0;
		m_SentHandshakePacket.reset (nullptr);
#if OPENSSL_PQ
		m_PQKeys.reset (nullptr);
#endif
		CancelConnectTimer ();
		SetTerminationTimeout (SSU2_TERMINATION_TIMEOUT);
		m_NextRouterInfoResendTime = i2p::util::GetMillisecondsSinceEpoch () + SSU2_ROUTERINFO_RESEND_INTERVAL
			+ m_Server.GetRng () () % SSU2_ROUTERINFO_RESEND_INTERVAL_VARIANCE;
		// Match PeerState2.sendAck0(). Send Bob's ACK and any granted
		// tag before queued messages or callbacks can spend packet zero.
		if (ackConfirmed)
		{
			if (m_InboundConfirmation)
			{
				const auto now = i2p::util::GetMonotonicMilliseconds ();
				m_InboundConfirmation->expires = now + SSU2_CONNECT_TIMEOUT * 1000;
				m_InboundConfirmation->next = now + SSU2_HANDSHAKE_RESEND_INTERVAL / 2;
			}
			SendQuickAck (true);
		}
		SendQueue ();
		if (!m_RemoteEndpoint.address ().is_unspecified ())
			RecentVersions ().Record (
				true, m_RemoteEndpoint.address ().is_v6 (), GetVersion (), i2p::util::GetMonotonicSeconds ());
		transports.PeerConnected (shared_from_this ());

		LogPrint (eLogDebug, "SSU2: Session with ", GetRemoteEndpoint (), " (",
			i2p::data::GetIdentHashAbbreviation (GetRemoteIdentity ()->GetIdentHash ()), ") established");
		// Consume callbacks with exchange() under the mutex. A callback that
		// appends another one while running is observed by the next
		// iteration; TakeOnEstablished() guarantees each function is invoked
		// only once.
		while (auto onEstablished = TakeOnEstablished ()) onEstablished ();
	}

	void SSU2Session::AddOnEstablished (OnEstablished e)
	{
		if (!e) return;
		OnEstablished late;
		{
			std::lock_guard<std::mutex> l (m_OnEstablishedMutex);
			if (IsTerminated ()) return;
			// Established() publishes the state before draining the callback
			// under this mutex. If it has already drained, run the late
			// callback on the SSU2 service thread instead of losing it (peer
			// tests/introduction callbacks are registered from transports).
			if (m_State.load () == eSSU2SessionStateEstablished)
				late = std::move (e);
			else if (!m_OnEstablished)
				m_OnEstablished = std::move (e);
			else
			{
				auto previous = std::move (m_OnEstablished);
				m_OnEstablished = [previous = std::move (previous), e = std::move (e)] () mutable
				{
					previous ();
					e ();
				};
			}
		}
		if (late)
			boost::asio::post (m_Server.GetService (), [weak = weak_from_this (), late = std::move (late)] ()
				{
					auto self = weak.lock ();
					if (self && self->IsEstablished () && !self->IsTerminated ()) late ();
				});
	}

	SSU2Session::OnEstablished SSU2Session::TakeOnEstablished ()
	{
		std::lock_guard<std::mutex> l (m_OnEstablishedMutex);
		return std::exchange (m_OnEstablished, nullptr);
	}

	void SSU2Session::ClearOnEstablished ()
	{
		OnEstablished retired;
		{
			std::lock_guard<std::mutex> l (m_OnEstablishedMutex);
			retired = std::exchange (m_OnEstablished, nullptr);
		}
		// A callback can retain the last session owner; release it only
		// after m_OnEstablishedMutex is unlocked.
	}

	void SSU2Session::Done ()
	{
		boost::asio::post (m_Server.GetService (), std::bind (&SSU2Session::Terminate, shared_from_this ()));
	}

	void SSU2Session::SendLocalRouterInfo (bool update)
	{
		if (update || !IsOutgoing ())
		{
			auto s = shared_from_this ();
			boost::asio::post (m_Server.GetService (),
				[s] ()
				{
					if (!s->IsEstablished ()) return;
					uint8_t payload[SSU2_MAX_PACKET_SIZE];
					size_t payloadSize = s->CreateRouterInfoBlock (
						payload, s->m_MaxPayloadSize - 32, i2p::context.CopyRouterInfoBuffer ());
					if (payloadSize)
					{
						if (payloadSize < s->m_MaxPayloadSize)
							payloadSize
								+= s->CreatePaddingBlock (payload + payloadSize, s->m_MaxPayloadSize - payloadSize);
						s->SendData (payload, payloadSize);
					}
					else
						s->SendFragmentedMessage (CreateDatabaseStoreMsg ());
				});
		}
	}

	void SSU2Session::SendI2NPMessages (std::list<std::shared_ptr<I2NPMessage>> & msgs)
	{
		if (msgs.empty ()) return;
		bool empty = false;
		{
			std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
			// Terminate drains this queue under the same lock. Never
			// admit a batch behind that final drain.
			if (!IsTerminated () && m_State != eSSU2SessionStateTerminated)
			{
				empty = m_IntermediateQueue.empty ();
				m_IntermediateQueue.splice (m_IntermediateQueue.end (), msgs);
			}
		}
		msgs.clear (); // release any refused batch outside the lock
		if (empty)
			boost::asio::post (m_Server.GetService (), std::bind (&SSU2Session::PostI2NPMessages, shared_from_this ()));
	}

	void SSU2Session::PostI2NPMessages ()
	{
		if (m_State == eSSU2SessionStateTerminated) return;
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		{
			std::lock_guard<std::mutex> l (m_IntermediateQueueMutex);
			m_IntermediateQueue.swap (msgs);
		}
		uint64_t mts = i2p::util::GetMonotonicMicroseconds ();
		bool isSemiFull = false;
		if (m_SendQueue.size ())
		{
			int64_t queueLag = (int64_t)mts - (int64_t)m_SendQueue.front ()->GetEnqueueTime ();
			isSemiFull = queueLag > m_MsgLocalSemiExpirationTimeout;
			if (isSemiFull)
			{
				LogPrint (eLogWarning, "SSU2: Outgoing messages queue to ",
					i2p::data::GetIdentHashAbbreviation (GetRemoteIdentity ()->GetIdentHash ()),
					" is semi-full (size = ", m_SendQueue.size (), ", lag = ", queueLag / 1000, ", rtt = ", (int)m_RTT,
					")");
			}
		}
		if (isSemiFull)
		{
			for (auto it : msgs)
			{
				if (it->onDrop)
					it->Drop (); // drop earlier because we can handle it
				else
				{
					it->SetEnqueueTime (mts);
					m_SendQueue.push_back (std::move (it));
				}
			}
		}
		else
		{
			for (auto & it : msgs) it->SetEnqueueTime (mts);
			m_SendQueue.splice (m_SendQueue.end (), msgs);
		}
		if (IsEstablished ())
		{
			SendQueue ();
			if (m_SendQueue.size () > 0) // windows is full
				Resend (i2p::util::GetMillisecondsSinceEpoch ());
		}
		SetSendQueueSize (m_SendQueue.size ());
	}

	void SSU2Session::MoveSendQueue (std::shared_ptr<SSU2Session> other)
	{
		if (!other || other.get () == this) return;
		// Transfer messages awaiting the service thread as well. Drop
		// callbacks and submission run outside the producer lock.
		{
			std::lock_guard lock (m_IntermediateQueueMutex);
			m_SendQueue.splice (m_SendQueue.end (), m_IntermediateQueue);
		}
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		for (auto it : m_SendQueue)
			if (!it->IsExpired (ts))
				msgs.push_back (it);
			else
				it->Drop ();
		m_SendQueue.clear ();
		SetSendQueueSize (0);
		if (!msgs.empty ()) other->SendI2NPMessages (msgs);
	}

	bool SSU2Session::SendGranted (const WaitingPacket & item)
	{
		uint32_t number = 0;
		const auto & packet = item.packet;
		if (!SendData (packet->payload, packet->payloadSize, item.flags, &number, packet.get (), true)) return false;
		packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
		m_SentPackets.emplace (number, packet);
		return true;
	}

	bool SSU2Session::SubmitReliable (const std::shared_ptr<SSU2SentPacket> & packet, uint8_t flags)
	{
		// At most 64 fixed-size packet slabs per session, including
		// fragments. Queued packets have no nonce or loss clock yet.
		if (m_Waiting.size () >= 64) return false;
		WaitingPacket item { packet, flags, { } };
		const auto result = transports.Budget (false).ReliableDatagram (packet->payloadSize + 32, item.ticket);
		if (result == TransportBudget::Result::Granted) return SendGranted (item);
		if (result == TransportBudget::Result::Refused) return false;
		m_Waiting.push_back (std::move (item));
		return true;
	}

	void SSU2Session::DrainWaiting ()
	{
		while (!m_Waiting.empty () && IsEstablished ())
		{
			auto & front = m_Waiting.front ();
			const auto result
				= transports.Budget (false).ReliableDatagram (front.packet->payloadSize + 32, front.ticket);
			if (result == TransportBudget::Result::Wait) break;
			auto item = std::move (front);
			m_Waiting.pop_front ();
			if (result == TransportBudget::Result::Granted) SendGranted (item);
		}
	}

	bool SSU2Session::SendQueue ()
	{
		if (!m_SendQueue.empty () && m_Waiting.empty () && m_SentPackets.size () < m_WindowSize && IsEstablished ())
		{
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			uint64_t mts = i2p::util::GetMonotonicMicroseconds ();
			auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			size_t ackBlockSize = CreateAckBlock (packet->payload, m_MaxPayloadSize);
			bool ackBlockSent = false;
			auto sendPacket = [this, ackBlockSize, &ackBlockSent] (
								  const std::shared_ptr<SSU2SentPacket> & p, uint8_t flags, bool containsAck) -> bool
			{
				if (!p || p->payloadSize < 8 || p->payloadSize > m_MaxPayloadSize)
				{
					LogPrint (eLogWarning, "SSU2: Refusing malformed outgoing data packet of ", p ? p->payloadSize : 0,
						" bytes");
					return false;
				}
				if (!SubmitReliable (p, flags))
				{
					LogPrint (eLogWarning, "SSU2: Failed to send data packet, message is dropped");
					return false;
				}
				if (containsAck && ackBlockSize) ackBlockSent = true;
				return true;
			};
			packet->payloadSize += ackBlockSize;
			while (!m_SendQueue.empty () && m_Waiting.empty () && m_SentPackets.size () < m_WindowSize)
			{
				auto msg = m_SendQueue.front ();
				if (!msg || msg->IsExpired (ts)
					|| msg->GetEnqueueTime () + I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_TRANSIT < mts)
				{
					// drop null or expired message
					if (msg) msg->Drop ();
					m_SendQueue.pop_front ();
					continue;
				}
				size_t len = msg->GetNTCP2Length () + 3;
				if (len > m_MaxPayloadSize) // message too long
				{
					m_SendQueue.pop_front ();
					if (SendFragmentedMessage (msg)) ackBlockSent = true;
				}
				else if (packet->payloadSize + len <= m_MaxPayloadSize)
				{
					m_SendQueue.pop_front ();
					const size_t added = CreateI2NPBlock (
						packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize, std::move (msg));
					if (!added)
					{
						LogPrint (eLogError, "SSU2: Failed to frame I2NP message, dropping it");
						continue;
					}
					packet->payloadSize += added;
				}
				else
				{
					// create new packet and copy ack block
					auto newPacket = m_Server.GetSentPacketsPool ().AcquireShared ();
					memcpy (newPacket->payload, packet->payload, ackBlockSize);
					newPacket->payloadSize = ackBlockSize;
					// complete current packet
					if (packet->payloadSize > ackBlockSize) // more than just ack block
					{
						// try to add padding
						if (packet->payloadSize + 16 < m_MaxPayloadSize)
							packet->payloadSize += CreatePaddingBlock (
								packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
						sendPacket (packet, 0, true);
					}
					else
					{
						// Do not expand an ACK block without writing valid ranges: the
						// old branch exposed uninitialized payload bytes as
						// acknowledgements. The message is more important; drop the ACK
						// and let a later packet carry it.
						packet->payloadSize = 0;
						// msg fits single packet
						m_SendQueue.pop_front ();
						const size_t added = CreateI2NPBlock (packet->payload + packet->payloadSize,
							m_MaxPayloadSize - packet->payloadSize, std::move (msg));
						if (!added)
						{
							LogPrint (eLogError, "SSU2: Failed to frame I2NP message, dropping it");
							packet = newPacket;
							continue;
						}
						packet->payloadSize += added;
						sendPacket (packet, 0, false);
					}
					packet = newPacket; // just ack block
				}
			};
			if (packet->payloadSize > ackBlockSize)
			{
				// last
				if (packet->payloadSize + 16 < m_MaxPayloadSize)
					packet->payloadSize += CreatePaddingBlock (
						packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
				sendPacket (packet, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED, true);
			}
			return ackBlockSent;
		}
		return false;
	}

	// Fragmentation policy: a message that fits is sent as a single I2NP
	// block, otherwise it is split into FIRSTFRAG plus FOLLOWON blocks of
	// at most m_MaxPayloadSize. The surplus capacity of the last fragment
	// (extraSize) is spread over the earlier fragments as a random
	// per-fragment shrinkage before the fragment is built. pickOffset()
	// bounds that shrinkage by both the remaining surplus and the minimum
	// room a valid fragment needs: a block header plus 10 bytes of
	// FIRSTFRAG payload, or 6 bytes of FOLLOWON payload, because the peer
	// rejects anything shorter as malformed. The returned value only
	// reports whether an ACK block was prepended for the surplus.
	bool SSU2Session::SendFragmentedMessage (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg || m_MaxPayloadSize < 16) return false;
		auto sendPacket = [this] (const std::shared_ptr<SSU2SentPacket> & packet, uint8_t flags) -> bool
		{
			if (!packet || packet->payloadSize < 8 || packet->payloadSize > m_MaxPayloadSize) return false;
			return SubmitReliable (packet, flags);
		};
		if (msg->GetNTCP2Length () + 3 <= m_MaxPayloadSize)
		{
			// non fragmented, send regular I2NP block
			auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			packet->payloadSize = CreateI2NPBlock (packet->payload, m_MaxPayloadSize, std::move (msg));
			return sendPacket (packet, 0);
		}
		const size_t payloadLen = msg->GetNTCP2Length () + 3;
		if (m_MaxPayloadSize <= 8) return false;
		size_t lastFragmentSize = (payloadLen - m_MaxPayloadSize) % (m_MaxPayloadSize - 8);
		size_t extraSize = m_MaxPayloadSize - lastFragmentSize;
		bool ackBlockSent = false;
		uint32_t msgID;
		memcpy (&msgID, msg->GetHeader () + I2NP_HEADER_MSGID_OFFSET, 4);
		auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
		if (extraSize >= 8)
		{
			packet->payloadSize = CreateAckBlock (packet->payload, extraSize);
			if (packet->payloadSize && packet->payloadSize + 12 < m_MaxPayloadSize)
			{
				if (!sendPacket (packet, 0)) return false;
				ackBlockSent = true;
				packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			}
			else
				extraSize -= packet->payloadSize;
		}
		// Leave room for at least a block header and 10 bytes of fragment
		// data; a 9-byte FIRSTFRAG data field is rejected by the peer.
		auto pickOffset = [this, &extraSize] (size_t minCapacity) -> size_t
		{
			if (!extraSize) return 0;
			size_t maxShave = extraSize - 1;
			size_t room = m_MaxPayloadSize > minCapacity ? m_MaxPayloadSize - minCapacity : 0;
			if (maxShave > room) maxShave = room;
			return maxShave ? m_Server.GetRng () () % (maxShave + 1) : 0;
		};
		size_t offset = pickOffset (13);
		auto size = CreateFirstFragmentBlock (packet->payload, m_MaxPayloadSize - offset, msg);
		if (!size) return false;
		extraSize -= std::min (extraSize, offset);
		packet->payloadSize = size;
		if (!sendPacket (packet, 0)) return false;
		uint8_t fragmentNum = 0;
		while (msg->offset < msg->len)
		{
			offset = pickOffset (9);
			packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			packet->payloadSize
				= CreateFollowOnFragmentBlock (packet->payload, m_MaxPayloadSize - offset, msg, fragmentNum, msgID);
			if (!packet->payloadSize)
			{
				LogPrint (
					eLogError, "SSU2: Could not create follow-on fragment ", (int)fragmentNum, " for message ", msgID);
				break;
			}
			extraSize -= std::min (extraSize, offset);
			uint8_t flags = 0;
			if (msg->offset >= msg->len && packet->payloadSize + 16 < m_MaxPayloadSize) // last fragment
			{
				packet->payloadSize += CreatePaddingBlock (
					packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
				if (fragmentNum > 2) // 3 or more fragments
					flags |= SSU2_FLAG_IMMEDIATE_ACK_REQUESTED;
			}
			if (!sendPacket (packet, flags)) break;
		}
		return ackBlockSent;
	}

	size_t SSU2Session::Resend (uint64_t ts)
	{
		if (m_InboundConfirmation && m_InboundConfirmation->expires
			&& i2p::util::GetMonotonicMilliseconds () >= m_InboundConfirmation->expires)
			m_InboundConfirmation.reset ();
		if (ts < m_LastResendAttemptTime + SSU2_RESEND_ATTEMPT_MIN_INTERVAL) return 0;
		m_LastResendAttemptTime = ts;
		if (!m_Waiting.empty ())
		{
			DrainWaiting ();
			if (m_Waiting.empty ()) SendQueue ();
			SetSendQueueSize (m_SendQueue.size () + m_Waiting.size ());
		}
		// resend handshake packet. Java backs off 1.25, 2.5, 5, ... seconds
		// (OutboundEstablishState.java:117,123) while the overall budget is
		// MAX_OB_ESTABLISH_TIME (EstablishmentManager.java:153).
		if (m_SentHandshakePacket)
		{
			int shift = std::min (m_SentHandshakePacket->numResends, 3);
			uint64_t interval = ((uint64_t)SSU2_HANDSHAKE_RESEND_INTERVAL) << shift;
			if (ts >= m_SentHandshakePacket->sendTime + interval)
			{
				LogPrint (eLogDebug, "SSU2: Resending ", (int)m_State);
				ResendHandshakePacket ();
				m_SentHandshakePacket->sendTime = ts;
				m_SentHandshakePacket->numResends++;
				return 0;
			}
		}
		// schedule resend local RouterInfo
		if (m_NextRouterInfoResendTime && ts > m_NextRouterInfoResendTime)
		{
			SendLocalRouterInfo (true);
			m_NextRouterInfoResendTime = ts + SSU2_ROUTERINFO_RESEND_INTERVAL
				+ m_Server.GetRng () () % SSU2_ROUTERINFO_RESEND_INTERVAL_VARIANCE;
		}
		// Drop an expired connection migration promptly. This only restores
		// the old endpoint; it never terminates the session.
		if (m_PathChallenge && IsSSU2PathChallengeExpired (ts, m_PathChallenge->startedTime, m_PathChallenge->numSends))
		{
			LogPrint (eLogInfo, "SSU2: Connection migration to ", m_PathChallenge->endpoint, " timed out; keeping ",
				m_RemoteEndpoint);
			CancelPathChallenge (false);
		}
		// Resend data packets. RFC 6298 section 5.5 requires exponential
		// backoff, and the SSU2 spec does not require tearing down the
		// session when one I2NP message's delivery eventually fails.
		if (m_SentPackets.empty ()) return 0;
		std::map<uint32_t, std::shared_ptr<SSU2SentPacket>> resentPackets;
		bool congestion = false;
		const auto nextPacket = m_SendPacketNum;
		std::optional<uint32_t> newestLoss;
		size_t smallest = SSU2_MAX_PACKET_SIZE, largest = 0;
		for (auto it = m_SentPackets.begin (); it != m_SentPackets.end ();)
		{
			const size_t shift = std::min<size_t> (it->second->numResends, 6);
			const uint64_t interval = (uint64_t)m_RTO << shift;
			if (ts < it->second->sendTime + interval)
			{
				++it;
				continue;
			}
			congestion = true;
			if (!m_PathChallenge && m_PathMtu.CurrentPath (it->first)) newestLoss = it->first;
			if (!m_PathChallenge && !it->second->numResends && m_PathMtu.CurrentPath (it->first)
				&& it->second->payloadSize <= m_PathMtu.Current ())
			{
				smallest = std::min (smallest, it->second->payloadSize);
				largest = std::max (largest, it->second->payloadSize);
			}
			if (it->second->numResends >= SSU2_MAX_NUM_RESENDS)
			{
				LogPrint (eLogInfo, "SSU2: Dropping packet after ", it->second->numResends,
					" retransmissions; the message may be lost");
				it = m_SentPackets.erase (it);
				continue;
			}
			uint32_t packetNum = 0;
			if (SendData (it->second->payload, it->second->payloadSize,
					it->second->numResends > 1 ? SSU2_FLAG_IMMEDIATE_ACK_REQUESTED : 0, &packetNum, it->second.get ()))
			{
				it->second->numResends++;
				it->second->sendTime = ts;
				resentPackets.emplace (packetNum, it->second);
			}
			else
				LogPrint (eLogWarning, "SSU2: Failed to retransmit data packet; dropping it");
			it = m_SentPackets.erase (it);
		}
		if (congestion)
		{
			m_LastResendTime = ts;
			if (!m_Server.m_ByteWindow)
				m_WindowSize = std::max (SSU2_MIN_WINDOW_SIZE, m_WindowSize / 2);
			else if (newestLoss)
				m_WindowSize = m_Congestion.Lost (
					*newestLoss, nextPacket, m_MaxPayloadSize, m_RTT, SSU2ByteWindow::Clock::now ());
		}
		if (largest)
		{
			m_PathMtu.Timeout (smallest, largest);
			m_MaxPayloadSize = m_PathMtu.Current ();
		}
		const auto sent = resentPackets.size ();
		m_SentPackets.merge (resentPackets);
		return sent;
	}

	void SSU2Session::ResendHandshakePacket ()
	{
		if (m_SentHandshakePacket)
		{
			m_Server.Send (m_SentHandshakePacket->header.buf, 16, m_SentHandshakePacket->headerX,
				m_SentHandshakePacket->headerXLen, m_SentHandshakePacket->payload, m_SentHandshakePacket->payloadSize,
				m_RemoteEndpoint);
			if (m_State == eSSU2SessionStateSessionConfirmedSent)
			{
				// Retransmit all SessionConfirmed fragments unchanged, including
				// fragment 1..n-1. The spec forbids re-splitting the jumbo frame.
				for (const auto & fragment : m_SessionConfirmedFragmentsOut)
				{
					if (!fragment) continue;
					m_Server.Send (
						fragment->header.buf, 16, fragment->payload, fragment->payloadSize, m_RemoteEndpoint);
				}
			}
		}
	}

	bool SSU2Session::ProcessFirstIncomingMessage (uint64_t connID, uint8_t * buf, size_t len)
	{
		if (!buf || len < 24 || len > SSU2_MAX_PACKET_SIZE || IsTerminated ()) return false;
		// we are Bob
		m_SourceConnID = connID;
		Header header;
		header.h.connID = connID;
		memcpy (header.buf + 8, buf + 8, 8);
		header.ll[1] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 12));
		switch (header.h.type)
		{
		case eSSU2SessionRequest: return ProcessSessionRequest (header, buf, len); break;
		case eSSU2TokenRequest: return ProcessTokenRequest (header, buf, len); break;
		case eSSU2PeerTest:
		{
			if (len < 56)
			{
				LogPrint (eLogWarning, "SSU2: PeerTest message too short ", len);
				break;
			}
			const uint8_t nonce[12] = { 0 };
			uint64_t headerX[2];
			m_Server.ChaCha20 (buf + 16, 16, i2p::context.GetSSU2IntroKey (), nonce, (uint8_t *)headerX);
			LogPrint (
				eLogWarning, "SSU2: Unexpected PeerTest message SourceConnID=", connID, " DestConnID=", headerX[0]);
			break;
		}
		case eSSU2HolePunch: LogPrint (eLogDebug, "SSU2: Late HolePunch for ", connID); break;
		default:
		{
			LogPrint (eLogWarning, "SSU2: Unexpected message type ", (int)header.h.type, " from ", m_RemoteEndpoint,
				" of ", len, " bytes");
			return false;
		}
		}
		return true;
	}

	void SSU2Session::ResetHandshakeCryptoState ()
	{
		// Noise state, the ephemeral X25519 pair and the ML-KEM key pair all
		// belong to the version of the rejected attempt. They must never
		// prefix a SessionRequest for a different version, and a stale
		// handshake hash would make the next attempt fail in a confusing way.
		m_NoiseState.reset ();
		m_EphemeralKeys.reset ();
#if OPENSSL_PQ
		m_PQKeys.reset ();
#endif
	}

	void SSU2Session::SelectOutgoingVersion ()
	{
#if OPENSSL_PQ
		if (m_IsVersionFallback)
		{
			// A Retry already selected a lower mutually supported version.
			// Do not negotiate back up on the next SessionRequest.
			SetVersion (m_Version);
			if (m_Version != 2 && m_Version != 3 && m_Version != 4) m_Version = 2;
		}
		else if (m_Server.GetVersion () > 2 && m_Address)
		{
			// Do not exceed the locally configured maximum, and use the best
			// version that both sides advertised in "pq". SetVersion() also
			// enforces the local MTU, so continue down the list if version 4
			// does not fit.
			bool selected = false;
			int localMax = std::min (m_Server.GetVersion (), 4);
			for (int version = localMax; version >= 3; --version)
			{
				if (m_Address->SupportsSSU2Version (version) && SetVersion ((uint8_t)version))
				{
					selected = true;
					break;
				}
			}
			if (!selected) m_Version = 2;
		}
		else
			m_Version = 2;
#else
		m_Version = 2;
#endif
	}

	bool SSU2Session::SendSessionRequest (uint64_t token)
	{
		// The old attempt cannot survive a failed replacement. Keep the new
		// packet private until every provider step and the send succeed.
		m_SentHandshakePacket.reset ();
		auto discardIncompleteHandshake = i2p::modern::ScopeExit ([this] { m_SentHandshakePacket.reset (); });
		// we are Alice
		if (!m_Address) return false;
		SelectOutgoingVersion ();
#if OPENSSL_PQ
		// A Retry may downgrade an existing attempt to version 2. The hybrid
		// key from the previous version must never prefix a non-hybrid
		// SessionRequest; every attempt regenerates fresh KEM material.
		m_PQKeys.reset ();
#endif
		m_EphemeralKeys = i2p::transport::transports.GetNextX25519KeysPair ();
		if (!m_EphemeralKeys) return false;
		// Never send an all-zero X because the provider failed to generate a
		// key for a pooled pair.
		if (!m_EphemeralKeys->HasPrivateKey () && !m_EphemeralKeys->GenerateKeys ())
		{
			LogPrint (eLogError, "SSU2: no usable ephemeral key for SessionRequest");
			return false;
		}
		m_SentHandshakePacket.reset (new HandshakePacket);
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		m_SentHandshakePacket->sendTime = ts;

		Header & header = m_SentHandshakePacket->header;
		uint8_t *headerX = m_SentHandshakePacket->headerX, *payload = m_SentHandshakePacket->payload;
		// fill packet
		header.h.connID = m_DestConnID; // dest id
		try
		{
			i2p::crypto::FillRandomBytes (std::span { header.buf + 8, 4 });
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogError, "SSU2: SessionRequest randomness unavailable");
			return false;
		}
		header.h.type = eSSU2SessionRequest;
		header.h.flags[0] = m_Version; // ver
		header.h.flags[1] = (uint8_t)i2p::context.GetNetID (); // netID
		header.h.flags[2] = 0; // flag
		memcpy (headerX, &m_SourceConnID, 8); // source id
		memcpy (headerX + 8, &token, 8); // token
		memcpy (headerX + 16, m_EphemeralKeys->GetPublicKey (), 32); // X
		// payload
		size_t payloadSize = 0, offset = 0;
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			i2p::data::CryptoKeyType cryptoType = (i2p::data::CryptoKeyType)(m_Version + 2);
			m_PQKeys = i2p::crypto::CreateMLKEMKeys (cryptoType);
			if (!m_PQKeys || !m_PQKeys->GenerateKeys ()) return false;
			offset = m_PQKeys->GetKeyLen () + 16;
			payloadSize += offset;
		}
#endif
		payload[payloadSize] = eSSU2BlkDateTime;
		htobe16buf (payload + payloadSize + 1, 4);
		htobe32buf (payload + payloadSize + 3, static_cast<uint32_t> ((ts + 500) / 1000));
		payloadSize += 7;
		if (GetRouterStatus () == eRouterStatusFirewalled && m_Address->IsIntroducer ())
		{
			if (!m_Server.IsMaxNumIntroducers (m_RemoteEndpoint.address ().is_v4 ())
				|| m_Server.GetRng () () & 0x01) // request tag with probability 1/2 if we have enough introducers
			{
				// relay tag request
				payload[payloadSize] = eSSU2BlkRelayTagRequest;
				memset (payload + payloadSize + 1, 0, 2); // size = 0
				payloadSize += 3;
			}
		}
		if (payloadSize <= m_MaxPayloadSize - 48)
			payloadSize += CreatePaddingBlock (
				payload + payloadSize, std::min (m_MaxPayloadSize - payloadSize - 48, (size_t)32));
		else
		{
			LogPrint (eLogError, "SSU2: SessionRequest max payload size is too small ", m_MaxPayloadSize);
			return false;
		}
		// create and init noise state
		if (!m_NoiseState) m_NoiseState.reset (new i2p::crypto::NoiseSymmetricState);
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			if (!InitNoiseXKStateMLKEM1 (*m_NoiseState, (i2p::data::CryptoKeyType)(m_Version + 2), m_Address->s))
			{
				LogPrint (eLogError, "SSU2: unsupported hybrid handshake version ", (int)m_Version);
				return false;
			}
			m_NoiseState->MixHash (GetRemoteIdentity ()->GetIdentHash (), 32); // h = SHA256(h || bhash)
		}
		else
#endif
			InitNoiseXKState1 (*m_NoiseState, m_Address->s);
		// KDF for session request
		m_NoiseState->MixHash ({ { header.buf, 16 }, { headerX, 16 } }); // h = SHA256(h || header)
		m_NoiseState->MixHash (m_EphemeralKeys->GetPublicKey (), 32); // h = SHA256(h || aepk)
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!m_EphemeralKeys || !m_Address || !m_EphemeralKeys->Agree (m_Address->s, sharedSecret)) return false;
		if (!m_NoiseState->MixKey (sharedSecret)) return false;
		secret.Clear ();
		// encrypt
#if OPENSSL_PQ
		if (m_Version > 2 && m_PQKeys)
		{
			size_t keyLen = m_PQKeys->GetKeyLen ();
			std::vector<uint8_t> encapsKey (keyLen);
			if (!m_PQKeys || !m_PQKeys->GetPublicKey (encapsKey.data ())) return false;
			if (!m_NoiseState->Encrypt (encapsKey.data (), payload, keyLen))
			{
				LogPrint (eLogWarning, "SSU2: SessionRequest ML-KEM encap_key frame AEAD encryption failed ");
				return false;
			}
			m_NoiseState->MixHash (payload, keyLen + 16); // h = SHA256(h || ciphertext)
		}
#endif
		if (!m_NoiseState->Encrypt (payload + offset, payload + offset, payloadSize - offset))
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest payload encryption failed ");
			return false;
		}
		payloadSize += 16;
		header.ll[0] ^= CreateHeaderMask (m_Address->i, payload + (payloadSize - 24));
		header.ll[1] ^= CreateHeaderMask (m_Address->i, payload + (payloadSize - 12));
		const uint8_t nonce[12] = { 0 }; // always 0
		m_Server.ChaCha20 (headerX, 48, m_Address->i, nonce, headerX);
		m_NoiseState->MixHash (payload + offset,
			payloadSize - offset); // h = SHA256(h || encrypted payload from Session Request) for SessionCreated
		m_SentHandshakePacket->payloadSize = payloadSize;
		// send
		const bool admitted = m_State == eSSU2SessionStateTokenReceived
			? m_Server.FindPendingOutgoingSession (m_RemoteEndpoint).get () == this
			: m_Server.AddPendingOutgoingSession (shared_from_this ());
		if (admitted)
		{
			m_State = eSSU2SessionStateSessionRequestSent;
			m_HandshakeInterval = ts;
			if (!m_Server.Send (header.buf, 16, headerX, 48, payload, payloadSize, m_RemoteEndpoint)) return false;
		}
		else
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest request to ", m_RemoteEndpoint, " already pending");
			return false;
		}
		discardIncompleteHandshake.dismiss ();
		return true;
	}

	bool SSU2Session::ProcessSessionRequest (Header & header, uint8_t * buf, size_t len)
	{
		// we are Bob
		if (len < 90)
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest message too short ", len);
			return false;
		}
		// Decrypt the long-header tail and X before validating the version,
		// so an incompatible-version Retry can carry the real Destination
		// Connection ID instead of the zero placeholder.
		const uint8_t nonce[12] = { 0 };
		uint8_t headerX[48];
		m_Server.ChaCha20 (buf + 16, 48, i2p::context.GetSSU2IntroKey (), nonce, headerX);
		memcpy (&m_DestConnID, headerX, 8);
		uint64_t token;
		memcpy (&token, headerX + 8, 8);
		// SSU2 spec, SessionRequest notes: Bob must drop the message if the
		// Source and Destination Connection IDs are identical. Java
		// InboundEstablishState2 throws for the same condition.
		if (!m_DestConnID || m_DestConnID == m_SourceConnID)
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest has invalid Connection IDs");
			return false;
		}
		if (header.h.flags[1] != i2p::context.GetNetID ())
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest has wrong network ID ", (int)header.h.flags[1]);
			return false;
		}
		if (m_TerminationReason == eSSU2TerminationReasonConnectionLimits)
		{
			// Inbound admission (SSU2Server::RejectInboundHandshake) rejected
			// this handshake before any session state was created. Answer with
			// a Retry carrying the connection-limit reason so the peer stops
			// retrying, and do not build or insert a session.
			SendRetry ();
			return true;
		}
		int version = header.h.flags[0];
		if (version < 2 || version > 4)
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest protocol version ", version, " is not supported");
			return false;
		}
#if OPENSSL_PQ
		if (version > 2 && len > 32)
		{
			// Java InboundEstablishState2 uses the SessionRequest size as the
			// MTU for the PQ SessionCreated response, capped by the local MTU,
			// with the SSU2 minimum MTU as a floor. The long header and MAC
			// account for 32 of the datagram bytes here.
			size_t packetPayload = len - 32;
			const size_t ipHeader = m_RemoteEndpoint.address ().is_v6 () ? IPV6_HEADER_SIZE : IPV4_HEADER_SIZE;
			size_t minPayload = SSU2_MIN_PACKET_SIZE - ipHeader - UDP_HEADER_SIZE - 32;
			if (version == 4 && minPayload < SSU2_MLKEM768_MIN_PAYLOAD_SIZE)
				minPayload = SSU2_MLKEM768_MIN_PAYLOAD_SIZE;
			size_t estimate = std::max (packetPayload, minPayload);
			// Never raise the local capability; SetVersion(4) checks this value.
			if (estimate < m_MaxPayloadSize) m_MaxPayloadSize = estimate;
		}
#endif
		bool compatible;
#if OPENSSL_PQ
		compatible = version <= m_Server.GetVersion () && SetVersion ((uint8_t)version);
#else
		compatible = version == 2;
#endif
		if (!compatible)
		{
			// Keep the requested version in the Retry header (Java does the
			// same in InboundEstablishState2.buildRetryPacket) but do not
			// initialize a handshake that this router cannot complete.
			m_Version = (uint8_t)version;
			m_TerminationReason = eSSU2TerminationReasonIncompatibleVersion;
			SendRetry ();
			return true;
		}
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen ((i2p::data::CryptoKeyType)(m_Version + 2));
			if (len < keyLen + 16 + 90)
			{
				LogPrint (eLogWarning, "SSU2: SessionRequest version ", (int)m_Version, " message too short ", len);
				return false;
			}
		}
#endif
		if (!token || token != m_Server.GetIncomingToken (m_RemoteEndpoint))
		{
			LogPrint (eLogDebug, "SSU2: SessionRequest token mismatch. Retry");
			SendRetry ();
			return true;
		}
		// SSU2 spec, Tokens: a token may only be used once. Java
		// EstablishmentManager.isInboundTokenValid() removes it on use.
		m_Server.RemoveIncomingToken (m_RemoteEndpoint);
		// create and init noise state
		if (!m_NoiseState) m_NoiseState.reset (new i2p::crypto::NoiseSymmetricState);
		const auto & staticKeys = i2p::context.GetSSU2StaticKeys ();
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			if (!InitNoiseXKStateMLKEM1 (
					*m_NoiseState, (i2p::data::CryptoKeyType)(m_Version + 2), staticKeys.GetPublicKey ()))
			{
				LogPrint (eLogError, "SSU2: unsupported hybrid handshake version ", (int)m_Version);
				return false;
			}
			m_NoiseState->MixHash (i2p::context.GetIdentHash (), 32); // h = SHA256(h || bhash)
		}
		else
#endif
			InitNoiseXKState1 (*m_NoiseState, staticKeys.GetPublicKey ());
		// KDF for session request
		m_NoiseState->MixHash ({ { header.buf, 16 }, { headerX, 16 } }); // h = SHA256(h || header)
		m_NoiseState->MixHash (headerX + 16, 32); // h = SHA256(h || aepk);
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!staticKeys.AgreeWithFreshContext (headerX + 16, sharedSecret)) return false;
		if (!m_NoiseState->MixKey (sharedSecret)) return false;
		secret.Clear ();
		// decrypt
		size_t offset = 64;
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			auto cryptoType = (i2p::data::CryptoKeyType)(m_Version + 2);
			auto keyLen = i2p::crypto::GetMLKEMPublicKeyLen (cryptoType);
			if (!i2p::crypto::IsMLKEMSupported (cryptoType) || offset + keyLen + 16 > len) return false;
			std::vector<uint8_t> encapsKey (keyLen);
			if (!m_NoiseState->Decrypt (buf + offset, encapsKey.data (), keyLen))
			{
				LogPrint (eLogWarning, "SSU2: SessionRequest ML-KEM ciphertext section AEAD decryption failed");
				return false;
			}
			m_NoiseState->MixHash (buf + offset, keyLen + 16);
			offset += keyLen + 16;
			m_PQKeys = i2p::crypto::CreateMLKEMKeys (cryptoType);
			if (!m_PQKeys || !m_PQKeys->SetPublicKey (encapsKey.data ())) return false;
		}
#endif
		if (offset + 16 > len)
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest message is too short ", len);
			return false;
		}
		uint8_t * payload = buf + offset;
		std::vector<uint8_t> decryptedPayload (len - offset - 16);
		if (!m_NoiseState->Decrypt (payload, decryptedPayload.data (), decryptedPayload.size ()))
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest AEAD verification failed ");
			return false;
		}
		m_NoiseState->MixHash (
			payload, len - offset); // h = SHA256(h || encrypted payload from Session Request) for SessionCreated
		// payload
		if (!HasDateTimeFirstBlock (decryptedPayload.data (), decryptedPayload.size ()))
		{
			LogPrint (eLogWarning, "SSU2: SessionRequest has no valid DateTime first block");
			return false;
		}
		m_State = eSSU2SessionStateSessionRequestReceived;
		HandlePayload (decryptedPayload.data (), decryptedPayload.size ());

		if (m_IsInvalidMessage || m_ReceivedTermination)
		{
			LogPrint (eLogWarning, "SSU2: Invalid or terminating block in SessionRequest");
			return false;
		}
		if (m_TerminationReason == eSSU2TerminationReasonNormalClose)
		{
			// Reserve the connection before issuing a relay grant or
			// sending a handshake that would have no receiving owner.
			if (!m_Server.AddSession (shared_from_this ()))
			{
				LogPrint (eLogError, "SSU2: Duplicate connection ID for SessionCreated");
				return false;
			}
			if (!SendSessionCreated (headerX + 16))
			{
				LogPrint (eLogError, "SSU2: Could not build SessionCreated for ", m_RemoteEndpoint);
				Terminate ();
				return false;
			}
		}
		else
			SendRetry ();
		return true;
	}

	bool SSU2Session::SendSessionCreated (const uint8_t * X)
	{
		m_SentHandshakePacket.reset ();
		auto discardIncompleteHandshake = i2p::modern::ScopeExit ([this] { m_SentHandshakePacket.reset (); });
		// we are Bob
		if (!m_NoiseState || m_MaxPayloadSize <= 48) return false;
		m_EphemeralKeys = i2p::transport::transports.GetNextX25519KeysPair ();
		if (!m_EphemeralKeys) return false;
		// A pooled pair whose generation failed would put an all-zero Y into
		// SessionCreated and derive a useless shared secret.
		if (!m_EphemeralKeys->HasPrivateKey () && !m_EphemeralKeys->GenerateKeys ())
		{
			LogPrint (eLogError, "SSU2: no usable ephemeral key for SessionCreated");
			return false;
		}
		m_SentHandshakePacket.reset (new HandshakePacket);
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		m_SentHandshakePacket->sendTime = ts;

		uint8_t kh2[32] {};
		const i2p::ScopedByteCleanse cleanseHeaderKey (kh2);
		if (!i2p::crypto::HKDF (m_NoiseState->m_CK, nullptr, 0, "SessCreateHeader", kh2, 32)) return false;
		// fill packet
		Header & header = m_SentHandshakePacket->header;
		uint8_t *headerX = m_SentHandshakePacket->headerX, *payload = m_SentHandshakePacket->payload;
		header.h.connID = m_DestConnID; // dest id
		try
		{
			i2p::crypto::FillRandomBytes (std::span { header.buf + 8, 4 });
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogError, "SSU2: SessionCreated randomness unavailable");
			return false;
		}
		header.h.type = eSSU2SessionCreated;
		header.h.flags[0] = m_Version; // ver
		header.h.flags[1] = (uint8_t)i2p::context.GetNetID (); // netID
		header.h.flags[2] = 0; // flag
		memcpy (headerX, &m_SourceConnID, 8); // source id
		memset (headerX + 8, 0, 8); // token = 0
		memcpy (headerX + 16, m_EphemeralKeys->GetPublicKey (), 32); // Y
		// KDF for SessionCreated
		m_NoiseState->MixHash ({ { header.buf, 16 }, { headerX, 16 } }); // h = SHA256(h || header)
		m_NoiseState->MixHash (headerX + 16, 32); // h = SHA256(h || bepk);
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!m_EphemeralKeys || !m_EphemeralKeys->Agree (X, sharedSecret)) return false;
		if (!m_NoiseState->MixKey (sharedSecret)) return false;
		secret.Clear ();
		// payload
		if (m_MaxPayloadSize < 48 + 7) return false;
		size_t maxPayloadSize = m_MaxPayloadSize - 48;
		size_t payloadSize = 0, offset = 0;
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			if (!m_PQKeys) return false;
			size_t cipherTextLen = m_PQKeys->GetCTLen ();
			if (maxPayloadSize < 23 || cipherTextLen > maxPayloadSize - 23) return false;
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			if (!m_PQKeys || !m_PQKeys->Encaps (kemCiphertext.data (), sharedSecret)) return false;
			if (!m_NoiseState->Encrypt (kemCiphertext.data (), payload, cipherTextLen))
			{
				LogPrint (eLogWarning, "SSU2: SessionCreated ML-KEM ciphertext section AEAD encryption failed");
				return false;
			}
			offset = cipherTextLen + 16;
			m_NoiseState->MixHash (payload, offset); // encrypt ML-KEM frame
			if (!m_NoiseState->MixKey (sharedSecret)) return false;
			secret.Clear ();
			payloadSize += offset;
		}
#endif
		payload[payloadSize] = eSSU2BlkDateTime;
		htobe16buf (payload + payloadSize + 1, 4);
		htobe32buf (payload + payloadSize + 3, static_cast<uint32_t> ((ts + 500) / 1000));
		payloadSize += 7;
		const size_t addressSize
			= CreateAddressBlock (payload + payloadSize, maxPayloadSize - payloadSize, m_RemoteEndpoint);
		if (!addressSize)
		{
			LogPrint (eLogError, "SSU2: SessionCreated address block cannot be built");
			return false;
		}
		payloadSize += addressSize;
		if (m_RelayTag)
		{
			if (payloadSize > maxPayloadSize) return false;
			const size_t tagSize = CreateRelayTagBlock (payload + payloadSize, maxPayloadSize - payloadSize);
			if (!tagSize) return false;
			payloadSize += tagSize;
		}
		const auto token = payloadSize <= maxPayloadSize && maxPayloadSize - payloadSize >= 15
			? m_Server.NewIncomingToken (m_RemoteEndpoint)
			: std::pair<uint64_t, uint32_t> { };
		if (token.first && SSU2Capacity::FreshReconnect (ts, token.second))
		{
			payload[payloadSize] = eSSU2BlkNewToken;
			htobe16buf (payload + payloadSize + 1, 12);
			htobe32buf (payload + payloadSize + 3, token.second - SSU2_TOKEN_EXPIRATION_THRESHOLD); // expires
			memcpy (payload + payloadSize + 7, &token.first, 8); // token
			payloadSize += 15;
		}
		if (payloadSize <= maxPayloadSize)
			payloadSize
				+= CreatePaddingBlock (payload + payloadSize, std::min (maxPayloadSize - payloadSize, (size_t)64));
		else
		{
			LogPrint (eLogError, "SSU2: SessionCreated max payload size is too small ", maxPayloadSize);
			return false;
		}
		// encrypt
		const uint8_t nonce[12] = { 0 }; // always zero
		if (!m_NoiseState->Encrypt (payload + offset, payload + offset, payloadSize - offset))
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated payload encryption failed ");
			return false;
		}
		payloadSize += 16;
		m_NoiseState->MixHash (
			payload + offset, payloadSize - offset); // h = SHA256(h || encrypted Noise payload from Session Created)
		header.ll[0] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), payload + (payloadSize - 24));
		header.ll[1] ^= CreateHeaderMask (kh2, payload + (payloadSize - 12));
		m_Server.ChaCha20 (headerX, 48, kh2, nonce, headerX);
		cleanseHeaderKey.Clear ();
		m_State = eSSU2SessionStateSessionCreatedSent;
		m_SentHandshakePacket->payloadSize = payloadSize;
		// send
		m_HandshakeInterval = ts;
		m_Server.Send (header.buf, 16, headerX, 48, payload, payloadSize, m_RemoteEndpoint);
		discardIncompleteHandshake.dismiss ();
		return true;
	}

	bool SSU2Session::ProcessSessionCreated (uint8_t * buf, size_t len)
	{
		if (!buf || len > SSU2_MAX_PACKET_SIZE || IsTerminated () || m_State != eSSU2SessionStateSessionRequestSent
			|| m_Server.FindPendingOutgoingSession (m_RemoteEndpoint).get () != this)
			return false;
		// we are Alice
		if (!m_NoiseState || !m_Address)
		{
			LogPrint (eLogWarning, "SSU2: Unexpected SessionCreated message");
			return false;
		}
		if (len < 88)
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated message too short ", len);
			return false;
		}
		// Once MixHash/MixKey has run, the Noise state is consumed. A failed
		// authentication must discard it so a Retry can reinitialize cleanly
		// and stale SessionCreated retransmissions fail cheaply.
		auto failHandshake = [this] () -> bool
		{
			m_NoiseState.reset ();
			m_EphemeralKeys.reset ();
			m_SentHandshakePacket.reset ();
#if OPENSSL_PQ
			m_PQKeys.reset ();
#endif
			return false;
		};
		Header header;
		memcpy (header.buf, buf, 16);
		header.ll[0] ^= CreateHeaderMask (m_Address->i, buf + (len - 24));
		uint8_t kh2[32] {};
		const i2p::ScopedByteCleanse cleanseHeaderKey (kh2);
		if (!i2p::crypto::HKDF (m_NoiseState->m_CK, nullptr, 0, "SessCreateHeader", kh2, 32)) return failHandshake ();
		header.ll[1] ^= CreateHeaderMask (kh2, buf + (len - 12));
		if (header.h.type != eSSU2SessionCreated)
			// this situation is valid, because it might be Retry with different
			// encryption
			return false;
		if (header.h.connID != m_SourceConnID)
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated has wrong Destination Connection ID");
			return false;
		}
		if (header.h.flags[0] != m_Version || header.h.flags[0] < 2 || header.h.flags[0] > 4)
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated version ", (int)header.h.flags[0], " does not match ",
				(int)m_Version);
			return false;
		}
		if (header.h.flags[1] != i2p::context.GetNetID ())
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated has wrong network ID ", (int)header.h.flags[1]);
			return false;
		}

		const uint8_t nonce[12] = { 0 };
		uint8_t headerX[48];
		m_Server.ChaCha20 (buf + 16, 48, kh2, nonce, headerX);
		cleanseHeaderKey.Clear ();
		if (memcmp (&headerX[0], &m_DestConnID, 8))
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated has wrong Source Connection ID");
			return false;
		}
		m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch () - m_HandshakeInterval;
		// KDF for SessionCreated
		m_NoiseState->MixHash ({ { header.buf, 16 }, { headerX, 16 } }); // h = SHA256(h || header)
		m_NoiseState->MixHash (headerX + 16, 32); // h = SHA256(h || bepk);
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!m_EphemeralKeys || !m_EphemeralKeys->Agree (headerX + 16, sharedSecret)) return failHandshake ();
		if (!m_NoiseState->MixKey (sharedSecret)) return failHandshake ();
		secret.Clear ();
		size_t offset = 64;
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			if (!m_PQKeys) return failHandshake ();
			i2p::data::CryptoKeyType cryptoType = (i2p::data::CryptoKeyType)(m_Version + 2);
			size_t cipherTextLen = i2p::crypto::GetMLKEMCipherTextLen (cryptoType);
			if (!i2p::crypto::IsMLKEMSupported (cryptoType) || offset + cipherTextLen + 16 > len)
				return failHandshake ();
			std::vector<uint8_t> kemCiphertext (cipherTextLen);
			if (!m_NoiseState->Decrypt (buf + offset, kemCiphertext.data (), cipherTextLen))
			{
				LogPrint (eLogWarning, "SSU2: SessionCreated ML-KEM ciphertext section AEAD decryption failed");
				return failHandshake ();
			}
			m_NoiseState->MixHash (buf + offset, cipherTextLen + 16);
			offset += cipherTextLen + 16;
			if (!m_PQKeys || !m_PQKeys->Decaps (kemCiphertext.data (), sharedSecret)) return failHandshake ();
			if (!m_NoiseState->MixKey (sharedSecret)) return failHandshake ();
			secret.Clear ();
		}
#endif
		// decrypt
		if (offset + 16 > len)
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated message is too short ", len);
			return failHandshake ();
		}
		uint8_t * payload = buf + offset;
		std::vector<uint8_t> decryptedPayload (len - offset - 16);
		if (!m_NoiseState->Decrypt (payload, decryptedPayload.data (), decryptedPayload.size ()))
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated AEAD verification failed");
			if (GetRemoteIdentity ())
				i2p::data::netdb.SetUnreachable (GetRemoteIdentity ()->GetIdentHash (), true); // assume wrong s key
			return failHandshake ();
		}
		m_NoiseState->MixHash (
			payload, len - offset); // h = SHA256(h || encrypted payload from SessionCreated) for SessionConfirmed
		// payload
		if (!HasDateTimeFirstBlock (decryptedPayload.data (), decryptedPayload.size ()))
		{
			LogPrint (eLogWarning, "SSU2: SessionCreated has no valid DateTime first block");
			return failHandshake ();
		}
		m_State = eSSU2SessionStateSessionCreatedReceived;
		m_AddressReceived = false;
		HandlePayload (decryptedPayload.data (), decryptedPayload.size ());
		if (m_IsInvalidMessage || m_ReceivedTermination)
		{
			LogPrint (eLogWarning, "SSU2: Invalid or terminating block in SessionCreated");
			return failHandshake ();
		}
		if (!m_AddressReceived)
		{
			// Java receiveSessionCreated() requires an Address block before
			// it sends SessionConfirmed.
			LogPrint (eLogWarning, "SSU2: SessionCreated has no Address block");
			return failHandshake ();
		}

		// The confirmation may only be sent by the registered owner.
		// Pending and promoted entries share one capacity slot.
		if (!m_Server.AddSession (shared_from_this ()))
		{
			LogPrint (eLogError, "SSU2: Duplicate connection ID for SessionConfirmed");
			Terminate ();
			return false;
		}
		if (!SendSessionConfirmed (headerX + 16))
		{
			LogPrint (eLogError, "SSU2: Could not build SessionConfirmed for ", m_RemoteEndpoint);
			Terminate ();
			return false;
		}
		// Only the mandatory first DateTime in a validated
		// SessionCreated qualifies. Retry is not authenticated
		// by the peer's static key.
		m_CreatedClockDelta = static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ())
			- static_cast<int64_t> (bufbe32toh (decryptedPayload.data () + 3));
		return true;
	}

	bool SSU2Session::SendSessionConfirmed (const uint8_t * Y)
	{
		// we are Alice
		if (!m_NoiseState || !m_Address || !Y || m_MaxPayloadSize < 80) return false;
		m_SentHandshakePacket.reset (new HandshakePacket);
		m_SentHandshakePacket->sendTime = i2p::util::GetMillisecondsSinceEpoch ();

		uint8_t kh2[32] {};
		const i2p::ScopedByteCleanse cleanseHeaderKey (kh2);
		if (!i2p::crypto::HKDF (m_NoiseState->m_CK, nullptr, 0, "SessionConfirmed", kh2, 32)) return false;

		// Fragment 0 carries the 32-byte static key (+16 MAC) after the short
		// header. The jumbo payload is one AEAD frame split over fragments.
		// Maximum ciphertext bytes in fragment 0 and in each later fragment
		// follow from the MTU budget (wire = 16 header + ciphertext, with the
		// 48-byte part 1 frame added to fragment 0).
		const size_t macLen = 16;
		const size_t part1Len = 48;
		const size_t firstChunkCapacity = m_MaxPayloadSize - 32; // m_MaxPayloadSize + 32 wire - 16 header - 48 part1
		const size_t additionalChunkCapacity = m_MaxPayloadSize + 16; // m_MaxPayloadSize + 32 wire - 16 header
		const size_t maxPlaintext
			= firstChunkCapacity + (SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS - 1) * additionalChunkCapacity - macLen;
		const size_t firstPlaintextCapacity = firstChunkCapacity - macLen;

		// The in-place Noise encryption appends a 16-byte MAC.
		std::vector<uint8_t> jumbo (maxPlaintext + macLen);
		auto riBuffer = i2p::context.CopyRouterInfoBuffer ();
		size_t payloadSize = CreateRouterInfoBlock (jumbo.data (), firstPlaintextCapacity, riBuffer);
		if (!payloadSize)
		{
			// A fragmented RouterInfo is gzipped if possible. Force the
			// compressor by offering only raw_size - 1 bytes, then fall back to
			// the uncompressed block if it does not help.
			const size_t rawSize = riBuffer ? riBuffer->GetBufferLen () : 0;
			size_t gzipCapacity = std::min (maxPlaintext, rawSize + 4);
			if (rawSize > 1000 && gzipCapacity > 5 && gzipCapacity < rawSize + 5)
				payloadSize = CreateRouterInfoBlock (jumbo.data (), gzipCapacity, riBuffer);
			if (!payloadSize) payloadSize = CreateRouterInfoBlock (jumbo.data (), maxPlaintext, riBuffer);
			if (!payloadSize)
			{
				LogPrint (eLogError, "SSU2: RouterInfo does not fit in 15 SessionConfirmed fragments");
				return false;
			}
		}

		size_t numFragments = 1;
		size_t lastChunk = 0;
		auto calculateFragments = [&] (size_t plaintextSize)
		{
			size_t ciphertextSize = plaintextSize + macLen;
			size_t firstChunk = std::min (ciphertextSize, firstChunkCapacity);
			size_t remaining = ciphertextSize - firstChunk;
			numFragments = 1 + (remaining + additionalChunkCapacity - 1) / additionalChunkCapacity;
			lastChunk = remaining ? remaining - (numFragments - 2) * additionalChunkCapacity : firstChunk;
		};
		calculateFragments (payloadSize);
		size_t paddingTotal = 0;
		int paddingAttempts = 0;
		while (numFragments > 1 && lastChunk < 24 && paddingAttempts++ < 32)
		{
			// The header mask reads the final 24 bytes of every fragment. Add a
			// single padding block to the jumbo plaintext and recompute.
			size_t need = 24 - lastChunk;
			if (!paddingTotal) need = std::max<size_t> (need, 3); // room for the block header
			if (payloadSize + paddingTotal + need > maxPlaintext)
			{
				LogPrint (eLogError, "SSU2: Cannot pad final SessionConfirmed fragment to 24 bytes");
				return false;
			}
			paddingTotal += need;
			calculateFragments (payloadSize + paddingTotal);
			if (numFragments > SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS)
			{
				LogPrint (eLogError, "SSU2: RouterInfo needs more than ", (int)SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS,
					" SessionConfirmed fragments");
				return false;
			}
		}
		if (numFragments > SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS)
		{
			LogPrint (eLogError, "SSU2: RouterInfo needs more than ", (int)SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS,
				" SessionConfirmed fragments");
			return false;
		}
		if (numFragments > 1 && lastChunk < 24)
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed final fragment cannot reach 24 bytes");
			return false;
		}
		if (paddingTotal)
		{
			jumbo[payloadSize] = eSSU2BlkPadding;
			htobe16buf (jumbo.data () + payloadSize + 1, static_cast<uint16_t> (paddingTotal - 3));
			memset (jumbo.data () + payloadSize + 3, 0, paddingTotal - 3);
			payloadSize += paddingTotal;
		}
		else if (numFragments == 1 && payloadSize < firstPlaintextCapacity)
		{
			payloadSize += CreatePaddingBlock (jumbo.data () + payloadSize, firstPlaintextCapacity - payloadSize);
		}
		calculateFragments (payloadSize);

		Header & header = m_SentHandshakePacket->header;
		header.h.connID = m_DestConnID; // dest id
		header.h.packetNum = 0; // always zero
		header.h.type = eSSU2SessionConfirmed;
		memset (header.h.flags, 0, 3);
		header.h.flags[0] = (numFragments == 1) ? 1 : ((uint8_t)numFragments);
		// KDF for Session Confirmed part 1
		m_NoiseState->MixHash (header.buf, 16); // h = SHA256(h || header)
		// Encrypt part 1
		uint8_t * part1 = m_SentHandshakePacket->headerX;
		const auto & staticKeys = i2p::context.GetSSU2StaticKeys ();
		if (!m_NoiseState->Encrypt (staticKeys.GetPublicKey (), part1, 32))
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed static key encryption failed");
			return false;
		}
		m_NoiseState->MixHash (part1, part1Len); // h = SHA256(h || ciphertext);
		// KDF for Session Confirmed part 2
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!staticKeys.AgreeWithFreshContext (Y, sharedSecret)) return false;
		if (!m_NoiseState->MixKey (sharedSecret)) return false;
		secret.Clear ();
		if (!m_NoiseState->Encrypt (jumbo.data (), jumbo.data (), payloadSize))
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed payload encryption failed");
			return false;
		}
		m_NoiseState->MixHash (jumbo.data (), payloadSize + macLen);

		const size_t ciphertextSize = payloadSize + macLen;
		const size_t firstChunk = std::min (ciphertextSize, firstChunkCapacity);
		if (firstChunk < 24)
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed first fragment is too short");
			return false;
		}
		m_SentHandshakePacket->payloadSize = firstChunk;
		memcpy (m_SentHandshakePacket->payload, jumbo.data (), firstChunk);
		header.ll[0] ^= CreateHeaderMask (m_Address->i, m_SentHandshakePacket->payload + (firstChunk - 24));
		header.ll[1] ^= CreateHeaderMask (kh2, m_SentHandshakePacket->payload + (firstChunk - 12));
		m_SessionConfirmedFragmentsOut.clear ();

		size_t offset = firstChunk;
		uint8_t fragmentIndex = 1;
		while (offset < ciphertextSize)
		{
			size_t chunkSize = std::min (additionalChunkCapacity, ciphertextSize - offset);
			if (chunkSize < 24)
			{
				LogPrint (eLogError, "SSU2: SessionConfirmed fragment ", (int)fragmentIndex, " is too short");
				m_SessionConfirmedFragmentsOut.clear ();
				return false;
			}
			auto fragment = std::make_unique<HandshakePacket> ();
			Header & fragmentHeader = fragment->header;
			fragmentHeader.h.connID = m_DestConnID;
			fragmentHeader.h.packetNum = 0;
			fragmentHeader.h.type = eSSU2SessionConfirmed;
			memset (fragmentHeader.h.flags, 0, 3);
			fragmentHeader.h.flags[0] = (uint8_t)((fragmentIndex << 4) | (numFragments & 0x0F));
			fragment->payloadSize = chunkSize;
			memcpy (fragment->payload, jumbo.data () + offset, chunkSize);
			fragmentHeader.ll[0] ^= CreateHeaderMask (m_Address->i, fragment->payload + (chunkSize - 24));
			fragmentHeader.ll[1] ^= CreateHeaderMask (kh2, fragment->payload + (chunkSize - 12));
			m_SessionConfirmedFragmentsOut.push_back (std::move (fragment));
			offset += chunkSize;
			fragmentIndex++;
		}
		cleanseHeaderKey.Clear ();
		if ((size_t)fragmentIndex != numFragments)
		{
			LogPrint (
				eLogError, "SSU2: SessionConfirmed fragment count mismatch ", (int)fragmentIndex, " != ", numFragments);
			m_SessionConfirmedFragmentsOut.clear ();
			return false;
		}

		if (!KDFDataPhase (m_KeyDataSend, m_KeyDataReceive))
		{
			m_SessionConfirmedFragmentsOut.clear ();
			m_SentHandshakePacket.reset ();
			return false;
		}
		m_State = eSSU2SessionStateSessionConfirmedSent;
		m_Server.Send (header.buf, 16, part1, part1Len, m_SentHandshakePacket->payload,
			m_SentHandshakePacket->payloadSize, m_RemoteEndpoint);
		for (const auto & fragment : m_SessionConfirmedFragmentsOut)
			m_Server.Send (fragment->header.buf, 16, fragment->payload, fragment->payloadSize, m_RemoteEndpoint);
		m_SendPacketNum++;
		return true;
	}

	void SSU2Session::RememberSessionConfirmed (const uint8_t * buf, size_t len)
	{
		// Repeating ACK 0 is optional. Its largest initial reply has
		// 32 framing, 7 DateTime, 8 ACK, 7 tag and 34 padding bytes.
		// Never reply with more bytes than the triggering datagram.
		m_InboundConfirmation.reset ();
		if (len < 88 || len > SSU2_MAX_PACKET_SIZE) return;
		auto receipt = std::make_unique<InboundConfirmation> ();
		receipt->wire.assign (buf, buf + len);
		m_InboundConfirmation = std::move (receipt);
	}

	bool SSU2Session::ProcessSessionConfirmed (uint8_t * buf, size_t len)
	{
		if (IsTerminated () || m_State != eSSU2SessionStateSessionCreatedSent || !buf || len > SSU2_MAX_PACKET_SIZE)
			return false;
		// we are Bob
		if (!m_NoiseState)
		{
			LogPrint (eLogWarning, "SSU2: Unexpected SessionConfirmed message");
			return false;
		}
		if (len < 40) // 16 byte header + 8 byte minimum ciphertext body/MAC
		{
			LogPrint (eLogWarning, "SSU2: SessionConfirmed message too short ", len);
			return false;
		}
		Header header;
		memcpy (header.buf, buf, 16);
		header.ll[0] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 24));
		uint8_t kh2[32] {};
		const i2p::ScopedByteCleanse cleanseHeaderKey (kh2);
		if (!i2p::crypto::HKDF (m_NoiseState->m_CK, nullptr, 0, "SessionConfirmed", kh2, 32)) return false;
		header.ll[1] ^= CreateHeaderMask (kh2, buf + (len - 12));
		cleanseHeaderKey.Clear ();
		if (header.h.connID != GetConnID ())
		{
			LogPrint (eLogWarning, "SSU2: SessionConfirmed has wrong Destination Connection ID");
			return false;
		}
		if (header.h.type != eSSU2SessionConfirmed)
		{
			LogPrint (eLogInfo, "SSU2: Unexpected message type ", (int)header.h.type, " instead ",
				(int)eSSU2SessionConfirmed);
			// TODO: queue up
			return true;
		}
		// packet num must be always zero
		if (header.h.packetNum)
		{
			LogPrint (eLogError, "SSU2: Non zero packet number in SessionConfirmed");
			return false;
		}
		// check if fragmented. The SSU2 count field permits up to 15
		// fragments; Java uses that range for SessionConfirmed with large
		// RouterInfos.
		std::vector<uint8_t> reconstructed;
		uint8_t numFragments = header.h.flags[0] & 0x0F;
		uint8_t index = header.h.flags[0] >> 4;
		if (!numFragments)
		{
			// Older Java development builds used 0/0 for "one fragment".
			if (index) return false;
			numFragments = 1;
		}
		if (numFragments == 1 && index)
		{
			LogPrint (eLogWarning, "SSU2: Invalid unfragmented SessionConfirmed index ", (int)index);
			return false;
		}
		if (numFragments > 1)
		{
			if (numFragments > SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS || len < 32 || index >= numFragments)
			{
				LogPrint (eLogError, "SSU2: Invalid SessionConfirmed fragment ", (int)index, " of ", (int)numFragments,
					" len ", len);
				m_SessionConfirmedFragments.clear ();
				m_SessionConfirmedNumFragments = 0;
				return false;
			}
			// Java rejects a changed total even when fragment 0 arrives last.
			if (m_SessionConfirmedNumFragments && m_SessionConfirmedNumFragments != numFragments)
			{
				LogPrint (eLogError, "SSU2: SessionConfirmed fragment count changed");
				m_SessionConfirmedFragments.clear ();
				m_SessionConfirmedNumFragments = 0;
				return false;
			}
			if (!m_SessionConfirmedNumFragments) m_SessionConfirmedNumFragments = numFragments;
			std::vector<uint8_t> fragmentData (buf + 16, buf + len);
			if (index == 0)
			{
				// Preserve the original fragment 0 header. A duplicate fragment
				// must not replace it while the stored ciphertext stays the same,
				// otherwise reassembly uses a different AD and cannot decrypt.
				if (!m_SessionConfirmedFragments.emplace (index, std::move (fragmentData)).second)
				{
					LogPrint (eLogWarning, "SSU2: Duplicate SessionConfirmed fragment 0");
					return true;
				}
				m_SessionConfirmedHeader = header;
				RememberSessionConfirmed (buf, len);
			}
			else if (!m_SessionConfirmedFragments.emplace (index, std::move (fragmentData)).second)
			{
				LogPrint (eLogDebug, "SSU2: Duplicate SessionConfirmed fragment ", (int)index);
				return true;
			}
			if (m_SessionConfirmedFragments.size () < m_SessionConfirmedNumFragments)
				return true; // still waiting for fragments
			if (m_SessionConfirmedHeader.h.type != eSSU2SessionConfirmed)
				return true; // hold until the first fragment arrives
			std::vector<uint8_t> assembled;
			for (uint8_t i = 0; i < m_SessionConfirmedNumFragments; i++)
			{
				auto it = m_SessionConfirmedFragments.find (i);
				if (it == m_SessionConfirmedFragments.end ()) return true;
				assembled.insert (assembled.end (), it->second.begin (), it->second.end ());
			}
			if (assembled.size () > SSU2_MAX_PACKET_SIZE * SSU2_MAX_SESSION_CONFIRMED_FRAGMENTS)
			{
				LogPrint (eLogError, "SSU2: SessionConfirmed reassembly is too large ", assembled.size ());
				m_SessionConfirmedFragments.clear ();
				m_SessionConfirmedNumFragments = 0;
				return false;
			}
			header = m_SessionConfirmedHeader;
			reconstructed.assign (16 + assembled.size (), 0);
			memcpy (reconstructed.data () + 16, assembled.data (), assembled.size ());
			buf = reconstructed.data ();
			len = reconstructed.size ();
			m_SessionConfirmedFragments.clear ();
			m_SessionConfirmedNumFragments = 0;
		}
		else
		{
			m_SessionConfirmedFragments.clear ();
			m_SessionConfirmedNumFragments = 0;
			RememberSessionConfirmed (buf, len);
		}
		if (len < 83) // 64 bytes header/part1 + 16 bytes MAC + at least 1 byte block type + 2 bytes block size
		{
			LogPrint (eLogWarning, "SSU2: SessionConfirmed message too short ", len);
			m_SessionConfirmedFragmentsOut.clear ();
			return false;
		}
		m_HandshakeInterval = i2p::util::GetMillisecondsSinceEpoch () - m_HandshakeInterval;
		// KDF for Session Confirmed part 1
		m_NoiseState->MixHash (header.buf, 16); // h = SHA256(h || header)
		// decrypt part1
		uint8_t S[32];
		if (!m_NoiseState->Decrypt (buf + 16, S, 32))
		{
			LogPrint (eLogWarning, "SSU2: SessionConfirmed part 1 AEAD verification failed ");
			m_SessionConfirmedFragmentsOut.clear ();
			return false;
		}
		m_NoiseState->MixHash (buf + 16, 48); // h = SHA256(h || ciphertext);
		// KDF for Session Confirmed part 2 and data phase
		uint8_t sharedSecret[32] {};
		const i2p::ScopedByteCleanse secret (sharedSecret);
		if (!m_EphemeralKeys || !m_EphemeralKeys->Agree (S, sharedSecret)) return false;
		if (!m_NoiseState->MixKey (sharedSecret)) return false;
		secret.Clear ();
		if (!KDFDataPhase (m_KeyDataReceive, m_KeyDataSend)) return false;
		// decrypt part2
		uint8_t * payload = buf + 64;
		std::vector<uint8_t> decryptedPayload (len - 80);
		if (!m_NoiseState->Decrypt (payload, decryptedPayload.data (), len - 80))
		{
			LogPrint (eLogWarning, "SSU2: SessionConfirmed part 2 AEAD verification failed ");
			m_SessionConfirmedFragmentsOut.clear ();
			return false;
		}
		m_NoiseState->MixHash (payload, len - 64); // h = SHA256(h || ciphertext);
		m_SessionConfirmedFragmentsOut.clear ();
		// payload
		// handle RouterInfo block that must be first
		if (decryptedPayload[0] != eSSU2BlkRouterInfo)
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed unexpected first block type ", (int)decryptedPayload[0]);
			return false;
		}
		size_t riSize = bufbe16toh (decryptedPayload.data () + 1);
		if (riSize + 3 > decryptedPayload.size ())
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed RouterInfo block is too long ", riSize);
			return false;
		}
		// The leading RouterInfo must be a single unfragmented block: the
		// frag field is `index << 4 | count` for fragments, but the SSU2 spec
		// only defines 1 (fragment 0 of 1) in SessionConfirmed. Reject
		// anything else instead of handing a fragment to the RouterInfo
		// parser.
		if (riSize < 2 || !IsSSU2RouterInfoFragmentAcceptable (decryptedPayload[4]))
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed RouterInfo is fragmented or too short");
			return false;
		}
		LogPrint (eLogDebug, "SSU2: RouterInfo in SessionConfirmed");
		auto ri = ExtractRouterInfo (decryptedPayload.data () + 3, riSize);
		if (!ri)
		{
			LogPrint (eLogError, "SSU2: SessionConfirmed malformed RouterInfo block");
			return false;
		}
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (ts > ri->GetTimestamp () + i2p::data::NETDB_MIN_EXPIRATION_TIMEOUT * 1000LL) // 90 minutes
		{
			LogPrint (eLogError, "SSU2: RouterInfo in SessionConfirmed is too old for ",
				(ts - ri->GetTimestamp ()) / 1000LL, " seconds");
			return false;
		}
		if (ts + i2p::data::NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL < ri->GetTimestamp ()) // 2 minutes
		{
			LogPrint (eLogError, "SSU2: RouterInfo in SessionConfirmed is from future for ",
				(ri->GetTimestamp () - ts) / 1000LL, " seconds");
			return false;
		}
		if (ri->GetVersion () < i2p::data::NETDB_MIN_ALLOWED_VERSION && !ri->IsHighBandwidth ())
		{
			LogPrint (eLogInfo, "SSU2: Router version ", ri->GetVersion (), " is too old in SessionConfirmed");
			return false;
		}
		// update RouterInfo in netdb
		auto ri1 = i2p::data::netdb.AddRouterInfo (
			ri->GetBuffer (), static_cast<int> (ri->GetBufferLen ())); // ri points to one from netdb now
		if (!ri1)
		{
			LogPrint (eLogError, "SSU2: Couldn't update RouterInfo from SessionConfirmed in netdb");
			return false;
		}

		bool isOlder = false;
		if (ri->GetTimestamp () + i2p::data::NETDB_EXPIRATION_TIMEOUT_THRESHOLD * 1000LL < ri1->GetTimestamp ())
		{
			// received RouterInfo is older than one in netdb
			isOlder = true;
			if (ri->HasProfile ())
			{
				auto profile = i2p::data::GetRouterProfile (ri->GetIdentHash ()); // retrieve profile
				if (profile && profile->IsDuplicated ()) return false;
			}
		}
		ri = ri1;

		const auto remoteAddress = m_RemoteEndpoint.address ();
		auto address = ri->SelectAddress (
			remoteAddress.is_v4 () ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6,
			&remoteAddress, S);
		if (!address)
		{
			LogPrint (eLogError, "SSU2: Address not found in SessionConfirmed from ",
				i2p::data::GetIdentHashAbbreviation (ri->GetIdentHash ()));
			return false;
		}
		SetAddress (address);
		if (address->published && m_RemoteEndpoint.address () != address->host
			&& (!m_RemoteEndpoint.address ().is_v6 ()
				|| memcmp (m_RemoteEndpoint.address ().to_v6 ().to_bytes ().data (),
					address->host.to_v6 ().to_bytes ().data (), 8))) // temporary address
		{
			if (isOlder) // older router?
				i2p::data::UpdateRouterProfile (ri->GetIdentHash (),
					[] (std::shared_ptr<i2p::data::RouterProfile> profile)
					{
						if (profile) profile->Duplicated (); // mark router as duplicated in profile
					});
			else
				LogPrint (eLogInfo, "SSU2: Host mismatch between published address ", address->host,
					" and actual endpoint ", m_RemoteEndpoint.address (), " from ",
					i2p::data::GetIdentHashAbbreviation (ri->GetIdentHash ()));
			return false;
		}
		if (memcmp (S, address->s, 32))
		{
			LogPrint (eLogError, "SSU2: Wrong static key in SessionConfirmed from ",
				i2p::data::GetIdentHashAbbreviation (ri->GetIdentHash ()));
			if (address->published) i2p::transport::transports.AddBan (m_RemoteEndpoint.address ());
			return false;
		}
		if (!address->published)
		{
			if (ri->HasProfile ())
				ri->GetProfile ()->SetLastEndpoint (m_RemoteEndpoint);
			else
				i2p::data::UpdateRouterProfile (ri->GetIdentHash (),
					[ep = m_RemoteEndpoint] (std::shared_ptr<i2p::data::RouterProfile> profile)
					{
						if (profile) profile->SetLastEndpoint (ep);
					});
		}
		SetRemoteIdentity (ri->GetRouterIdentity ());
		m_ShouldSendToken = ShouldSendSSU2Token (*ri);
		AdjustMaxPayloadSize ();
		m_RemoteTransports = ri->GetCompatibleTransports (false);
		m_RemotePeerTestTransports = 0;
		if (ri->IsSSU2PeerTesting (true)) m_RemotePeerTestTransports |= i2p::data::RouterInfo::eSSU2V4;
		if (ri->IsSSU2PeerTesting (false)) m_RemotePeerTestTransports |= i2p::data::RouterInfo::eSSU2V6;
		m_RemoteVersion = ri->GetVersion ();

		// handle other blocks
		HandlePayload (decryptedPayload.data () + riSize + 3, decryptedPayload.size () - riSize - 3);
		if (m_IsInvalidMessage || m_ReceivedTermination)
		{
			LogPrint (eLogError, "SSU2: Invalid block in SessionConfirmed from ",
				i2p::data::GetIdentHashAbbreviation (ri->GetIdentHash ()));
			if (address->published) i2p::transport::transports.AddBan (m_RemoteEndpoint.address ());
			return false;
		}

		// SessionConfirmed is packet 0 from Alice; a later data packet with
		// packet number 0 is a duplicate, not a new first data packet.
		if (!UpdateReceivePacketNum (0)) return false;
		Established ();
		if (!IsEstablished ()) return false;
		if (ri->GetCongestion () == i2p::data::RouterInfo::eRejectAll)
		{
			auto terminationTimeout = GetTerminationTimeout () / 2;
			if (terminationTimeout < SSU2_CONNECT_TIMEOUT) terminationTimeout = SSU2_CONNECT_TIMEOUT;
			SetTerminationTimeout (terminationTimeout);
		}
		return true;
	}

	bool SSU2Session::KDFDataPhase (uint8_t * keydata_ab, uint8_t * keydata_ba)
	{
		uint8_t keydata[64] {}, ab[64] {}, ba[64] {};
		const i2p::ScopedByteCleanse clearKeyData (keydata);
		const i2p::ScopedByteCleanse clearAB (ab);
		const i2p::ScopedByteCleanse clearBA (ba);
		const bool derived = i2p::crypto::HKDF (m_NoiseState->m_CK, nullptr, 0, "", keydata)
			&& i2p::crypto::HKDF (keydata, nullptr, 0, "HKDFSSU2DataKeys", ab)
			&& i2p::crypto::HKDF (keydata + 32, nullptr, 0, "HKDFSSU2DataKeys", ba);
		if (derived)
		{
			memcpy (keydata_ab, ab, sizeof (ab));
			memcpy (keydata_ba, ba, sizeof (ba));
		}
		return derived;
	}

	void SSU2Session::SendTokenRequest ()
	{
		// we are Alice
		if (!m_Address)
		{
			Terminate ();
			return;
		}
		m_SentHandshakePacket.reset ();
		auto discardIncompleteHandshake = i2p::modern::ScopeExit ([this] { m_SentHandshakePacket.reset (); });
		SelectOutgoingVersion ();
		Header header;
		uint8_t h[32], payload[41];
		// fill packet
		header.h.connID = m_DestConnID; // dest id
		try
		{
			i2p::crypto::FillRandomBytes (std::span { header.buf + 8, 4 });
		}
		catch (const std::runtime_error &)
		{
			Terminate ();
			return;
		}
		header.h.type = eSSU2TokenRequest;
		header.h.flags[0] = GetVersion (); // ver
		header.h.flags[1] = (uint8_t)i2p::context.GetNetID (); // netID
		header.h.flags[2] = 0; // flag
		memcpy (h, header.buf, 16);
		memcpy (h + 16, &m_SourceConnID, 8); // source id
		memset (h + 24, 0, 8); // zero token
		// payload
		payload[0] = eSSU2BlkDateTime;
		htobe16buf (payload + 1, 4);
		htobe32buf (payload + 3, static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000));
		size_t payloadSize = 7;
		payloadSize += CreatePaddingBlock (payload + payloadSize, 25 - payloadSize, 1);
		// encrypt
		uint8_t nonce[12];
		CreateNonce (be32toh (header.h.packetNum), nonce);
		// Fail closed: an unencrypted TokenRequest must never
		// reach the peer, and a failed send must not reserve the
		// pending-outgoing slot below. The capacity argument is
		// the real stack buffer, so the helper rejects an
		// out-of-range payload before writing.
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, payloadSize, h, 32, m_Address->i, nonce, payload, sizeof (payload), true))
		{
			LogPrint (eLogError, "SSU2: TokenRequest payload encryption failed");
			Terminate ();
			return;
		}
		payloadSize += 16;
		header.ll[0] ^= CreateHeaderMask (m_Address->i, payload + (payloadSize - 24));
		header.ll[1] ^= CreateHeaderMask (m_Address->i, payload + (payloadSize - 12));
		memset (nonce, 0, 12);
		m_Server.ChaCha20 (h + 16, 16, m_Address->i, nonce, h + 16);
		// send
		if (m_Server.FindPendingOutgoingSession (m_RemoteEndpoint) == shared_from_this ()
			|| m_Server.AddPendingOutgoingSession (shared_from_this ()))
		{
			// Keep the TokenRequest so the handshake resend timer can
			// retransmit a lost request; its second header part is 16
			// bytes rather than the 48 bytes of SessionRequest/Created.
			auto saved = std::make_unique<HandshakePacket> ();
			saved->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
			memcpy (saved->header.buf, header.buf, 16);
			memcpy (saved->headerX, h + 16, 16);
			saved->headerXLen = 16;
			memcpy (saved->payload, payload, payloadSize);
			saved->payloadSize = payloadSize;
			m_SentHandshakePacket = std::move (saved);
			if (!m_Server.Send (header.buf, 16, h + 16, 16, payload, payloadSize, m_RemoteEndpoint))
			{
				Terminate ();
				return;
			}
			discardIncompleteHandshake.dismiss ();
		}
		else
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest request to ", m_RemoteEndpoint, " already pending");
			Terminate ();
		}
	}

	bool SSU2Session::ProcessTokenRequest (Header & header, uint8_t * buf, size_t len)
	{
		// we are Bob
		if (len < 56)
		{
			LogPrint (eLogWarning, "SSU2: Incorrect TokenRequest len ", len);
			return false;
		}
		uint8_t nonce[12] = { 0 };
		uint8_t h[32];
		memcpy (h, header.buf, 16);
		m_Server.ChaCha20 (buf + 16, 16, i2p::context.GetSSU2IntroKey (), nonce, h + 16);
		memcpy (&m_DestConnID, h + 16, 8);
		if (!m_DestConnID || m_DestConnID == m_SourceConnID)
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest has invalid Connection IDs");
			return false;
		}
		if (header.h.flags[1] != i2p::context.GetNetID ())
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest has wrong network ID ", (int)header.h.flags[1]);
			return false;
		}
		if (m_TerminationReason == eSSU2TerminationReasonConnectionLimits)
		{
			// See ProcessSessionRequest(): refuse without creating state.
			SendRetry ();
			return true;
		}
		int version = header.h.flags[0];
		if (version < 2 || version > 4)
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest protocol version ", version, " is not supported");
			return false;
		}
		bool compatible;
#if OPENSSL_PQ
		compatible = version <= m_Server.GetVersion () && SetVersion ((uint8_t)version);
#else
		compatible = version == 2;
#endif
		if (!compatible)
		{
			// TokenRequest is symmetric-only, so a Retry can still be produced
			// before any Noise state exists. Mirror Java's version selection
			// and tell Alice not to continue with this version.
			m_Version = (uint8_t)version;
			m_TerminationReason = eSSU2TerminationReasonIncompatibleVersion;
			SendRetry ();
			return true;
		}
		// decrypt
		CreateNonce (be32toh (header.h.packetNum), nonce);
		uint8_t * payload = buf + 32;
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, len - 48, h, 32, i2p::context.GetSSU2IntroKey (), nonce, payload, len - 48, false))
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest AEAD verification failed ");
			return false;
		}
		if (!HasDateTimeFirstBlock (payload, len - 48))
		{
			LogPrint (eLogWarning, "SSU2: TokenRequest has no valid DateTime first block");
			return false;
		}
		// payload
		m_State = eSSU2SessionStateTokenRequestReceived;
		HandlePayload (payload, len - 48);
		if (m_IsInvalidMessage || m_ReceivedTermination)
		{
			LogPrint (eLogWarning, "SSU2: Invalid or terminating block in TokenRequest");
			return false;
		}
		SendRetry ();
		return true;
	}

	void SSU2Session::SendRetry ()
	{
		// we are Bob
		Header header;
		uint8_t h[32], payload[72];
		// fill packet
		header.h.connID = m_DestConnID; // dest id
		try
		{
			i2p::crypto::FillRandomBytes (std::span { header.buf + 8, 4 });
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogError, "SSU2: Retry randomness unavailable");
			return;
		}
		header.h.type = eSSU2Retry;
		header.h.flags[0] = GetVersion (); // ver
		header.h.flags[1] = (uint8_t)i2p::context.GetNetID (); // netID
		header.h.flags[2] = 0; // flag
		memcpy (h, header.buf, 16);
		memcpy (h + 16, &m_SourceConnID, 8); // source id
		uint64_t token = 0;
		if (m_TerminationReason == eSSU2TerminationReasonNormalClose)
		{
			token = m_Server.GetIncomingToken (m_RemoteEndpoint);
			if (!token) return;
		}
		memcpy (h + 24, &token, 8); // token
		// payload
		payload[0] = eSSU2BlkDateTime;
		htobe16buf (payload + 1, 4);
		htobe32buf (payload + 3, static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000));
		size_t payloadSize = 7;
		const size_t addressSize = CreateAddressBlock (payload + payloadSize, 56 - payloadSize, m_RemoteEndpoint);
		if (!addressSize)
		{
			LogPrint (eLogError, "SSU2: Retry address block cannot be built");
			return;
		}
		payloadSize += addressSize;
		if (m_TerminationReason != eSSU2TerminationReasonNormalClose)
			payloadSize += CreateTerminationBlock (payload + payloadSize, 56 - payloadSize);
		payloadSize += CreatePaddingBlock (payload + payloadSize, 56 - payloadSize);
		// encrypt
		uint8_t nonce[12];
		CreateNonce (be32toh (header.h.packetNum), nonce);
		// Fail closed: Retry carries the new token and, on a
		// refusal, the termination block, so a frame whose
		// encryption failed must not be sent with a zero tag.
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, payloadSize, h, 32, i2p::context.GetSSU2IntroKey (), nonce, payload, sizeof (payload), true))
		{
			LogPrint (eLogError, "SSU2: Retry payload encryption failed");
			return;
		}
		payloadSize += 16;
		header.ll[0] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), payload + (payloadSize - 24));
		header.ll[1] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), payload + (payloadSize - 12));
		memset (nonce, 0, 12);
		m_Server.ChaCha20 (h + 16, 16, i2p::context.GetSSU2IntroKey (), nonce, h + 16);
		// send
		m_Server.Send (header.buf, 16, h + 16, 16, payload, payloadSize, m_RemoteEndpoint);
	}

	bool SSU2Session::ProcessRetry (uint8_t * buf, size_t len)
	{
		if (IsTerminated () || (m_State != eSSU2SessionStateUnknown && m_State != eSSU2SessionStateSessionRequestSent)
			|| m_Server.FindPendingOutgoingSession (m_RemoteEndpoint).get () != this)
			return false;
		// we are Alice
		if (!m_Address) return false;
		if (!buf || len < 56 || len > SSU2_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SSU2: Invalid Retry message length ", len);
			return false;
		}
		Header header;
		memcpy (header.buf, buf, 16);
		header.ll[0] ^= CreateHeaderMask (m_Address->i, buf + (len - 24));
		header.ll[1] ^= CreateHeaderMask (m_Address->i, buf + (len - 12));
		if (header.h.type != eSSU2Retry)
		{
			LogPrint (eLogWarning, "SSU2: Unexpected message type ", (int)header.h.type, " instead ", (int)eSSU2Retry);
			return false;
		}
		if (header.h.connID != m_SourceConnID)
		{
			LogPrint (eLogWarning, "SSU2: Retry has wrong Destination Connection ID");
			return false;
		}
		if (header.h.flags[0] < 2 || header.h.flags[0] > 4)
		{
			LogPrint (eLogWarning, "SSU2: Retry protocol version ", (int)header.h.flags[0], " is not supported");
			return false;
		}
		if (header.h.flags[1] != i2p::context.GetNetID ())
		{
			LogPrint (eLogWarning, "SSU2: Retry has wrong network ID ", (int)header.h.flags[1]);
			return false;
		}
		uint8_t nonce[12] = { 0 };
		uint64_t headerX[2]; // sourceConnID, token
		m_Server.ChaCha20 (buf + 16, 16, m_Address->i, nonce, (uint8_t *)headerX);
		if (headerX[0] != m_DestConnID)
		{
			LogPrint (eLogWarning, "SSU2: Retry has wrong Source Connection ID");
			return false;
		}
		const auto address = GetAddress ();
		if (!address) return false;
		const uint8_t advertisedVersions = GetSSU2AdvertisedVersionMask (address->pqVersions);
		const uint8_t retryVersion = header.h.flags[0];
		const bool versionChanged = retryVersion != m_Version;
		uint64_t token = headerX[1];
		// decrypt and handle payload
		uint8_t * payload = buf + 32;
		CreateNonce (be32toh (header.h.packetNum), nonce);
		uint8_t h[32];
		memcpy (h, header.buf, 16);
		memcpy (h + 16, headerX, 16);
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, len - 48, h, 32, m_Address->i, nonce, payload, len - 48, false))
		{
			LogPrint (eLogWarning, "SSU2: Retry AEAD verification failed");
			return false;
		}
		if (!HasDateTimeFirstBlock (payload, len - 48))
		{
			LogPrint (eLogWarning, "SSU2: Retry has no valid DateTime first block");
			return false;
		}
		// Check every block before replacing version-bound crypto state.
		// A valid first DateTime cannot authorize a malformed later block.
		if (!ValidateSSU2PayloadBlocks (eSSU2SessionStateTokenReceived, payload, len - 48))
		{
			LogPrint (eLogWarning, "SSU2: Retry has an invalid block sequence");
			return false;
		}
		if (versionChanged)
		{
			// A malformed Retry must not cancel an in-flight attempt.
			// The introduction key is public. Require both the signed
			// RouterInfo and our configured maximum before trying the
			// provider and MTU checks in SetVersion().
			if (!IsSSU2RetryVersionAccepted (retryVersion, advertisedVersions, m_Server.GetVersion ()))
			{
				LogPrint (eLogWarning, "SSU2: Retry version outside local or advertised policy");
				Done ();
				return false;
			}
		}
		const auto previousState = GetState ();
		m_State = eSSU2SessionStateTokenReceived;
		m_TerminationReason = eSSU2TerminationReasonNormalClose;
		HandlePayload (payload, len - 48);
		if (m_IsInvalidMessage)
		{
			// A well-framed Retry can still fail the clock check. Leave the
			// in-flight SessionRequest and its version-bound state intact.
			m_State = previousState;
			LogPrint (eLogWarning, "SSU2: Invalid block in Retry");
			return false;
		}
		bool rejectedVersion = false;
		if (m_ReceivedTermination)
		{
			rejectedVersion = m_TerminationReason == eSSU2TerminationReasonIncompatibleVersion;
			if (!rejectedVersion)
			{
				LogPrint (eLogInfo, "SSU2: Retry contains a termination block");
				return false;
			}
		}
		if (versionChanged && !rejectedVersion)
		{
			const uint8_t previousVersion = m_Version;
			if (!SetVersion (retryVersion))
			{
				m_Version = previousVersion;
				LogPrint (eLogWarning, "SSU2: Retry version ", (int)retryVersion, " is not usable locally");
				Done ();
				return false;
			}
			m_IsVersionFallback = true;
			// The rejected attempt's Noise/KEM/ephemeral material belongs to
			// the old version and must never prefix the next SessionRequest.
			ResetHandshakeCryptoState ();
			LogPrint (eLogInfo, "SSU2: Retry selected advertised version ", (int)m_Version, " instead of ",
				(int)previousVersion);
		}
		if (rejectedVersion)
		{
			// A rejection concerns the version we sent. Even a changed
			// Retry header cannot raise the starting point for fallback.
			const int fallback = GetSSU2FallbackVersion (m_Version, advertisedVersions);
			if (!fallback)
			{
				LogPrint (eLogWarning, "SSU2: peer rejected version ", (int)m_Version,
					" and advertises no lower version; failing the handshake attempt");
				Done ();
				return false;
			}
			const uint8_t previousVersion = m_Version;
			if (!SetVersion (static_cast<uint8_t> (fallback)))
			{
				m_Version = previousVersion;
				LogPrint (eLogWarning, "SSU2: advertised fallback version ", fallback, " is not usable locally");
				Done ();
				return false;
			}
			LogPrint (eLogInfo, "SSU2: peer rejected version ", (int)previousVersion,
				"; retrying with advertised version ", (int)m_Version);
			m_IsVersionFallback = true;
			m_ReceivedTermination = false;
			ResetHandshakeCryptoState ();
		}
		if (!token)
		{
			// Even a zero token requires a fresh DateTime above.
			if (versionChanged || rejectedVersion)
			{
				// Only a transition in this Retry warrants a fresh token.
				// An earlier fallback cannot authorize repeated zero tokens.
				LogPrint (eLogInfo, "SSU2: Retry selected version ", (int)m_Version, "; requesting a new token");
				m_State = eSSU2SessionStateUnknown;
				// The validated version change retires the old wire packet.
				m_SentHandshakePacket.reset ();
				SendTokenRequest ();
				return !IsTerminated () && m_SentHandshakePacket;
			}
			LogPrint (eLogWarning, "SSU2: Retry token is zero");
			Done ();
			return false;
		}

		// This single-use Retry token goes directly to SessionRequest.
		// Caching it too would offer it again on a later connection.
		// Retire the previous attempt only after Retry validation. Local
		// provider failure must not leave its packet available for resend.
		m_SentHandshakePacket.reset ();
		if (!m_NoiseState) m_NoiseState.reset (new i2p::crypto::NoiseSymmetricState);
#if OPENSSL_PQ
		if (m_Version > 2)
		{
			if (!InitNoiseXKStateMLKEM1 (*m_NoiseState, (i2p::data::CryptoKeyType)(m_Version + 2), m_Address->s))
			{
				LogPrint (eLogError, "SSU2: unsupported hybrid handshake version ", (int)m_Version);
				Done ();
				return false;
			}
		}
		else
#endif
			InitNoiseXKState1 (*m_NoiseState, m_Address->s); // reset for the validated version

		m_TerminationReason = eSSU2TerminationReasonNormalClose;
		if (!SendSessionRequest (token))
		{
			// The validated peer input succeeded; local replacement failed.
			// Close without requiring an additional randomized response.
			Done ();
			return false;
		}
		return true;
	}

	static bool ValidateHolePunchBlocks (const uint8_t * buf, size_t len)
	{
		bool foundTime = false, foundResponse = false;
		size_t offset = 0;
		while (offset + 3 <= len)
		{
			uint8_t type = buf[offset++];
			size_t size = bufbe16toh (buf + offset);
			offset += 2;
			if (offset + size > len) return false;
			if (type == eSSU2BlkDateTime)
			{
				if (foundTime || size != 4) return false;
				foundTime = true;
				int64_t skew = (int64_t)bufbe32toh (buf + offset) - (int64_t)i2p::util::GetSecondsSinceEpoch ();
				if (skew > SSU2_RELAY_MAX_SKEW || skew < -SSU2_RELAY_MAX_SKEW) return false;
			}
			else if (type == eSSU2BlkRelayResponse)
			{
				if (foundResponse) return false;
				foundResponse = true;
			}
			else if (type == eSSU2BlkTermination)
				return false;
			offset += size;
		}
		return offset == len && foundTime && foundResponse;
	}

	bool SSU2Session::ProcessHolePunch (uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & from)
	{
		if (IsTerminated () || m_State != eSSU2SessionStateIntroduced) return false;
		if ((!m_RemoteEndpoint.address ().is_unspecified () && from.address () != m_RemoteEndpoint.address ())
			|| !IsValidPeerTestEndpoint (from) || !m_Server.IsSupported (from.address ()))
			return false;
		// we are Alice
		LogPrint (eLogDebug, "SSU2: HolePunch");
		if (!buf || len < 56 || len > SSU2_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SSU2: Invalid HolePunch message length ", len);
			return false;
		}
		Header header;
		memcpy (header.buf, buf, 16);
		header.ll[0] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 24));
		header.ll[1] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 12));
		if (header.h.connID != m_SourceConnID) return false;
		if (header.h.type != eSSU2HolePunch)
		{
			LogPrint (
				eLogWarning, "SSU2: Unexpected message type ", (int)header.h.type, " instead ", (int)eSSU2HolePunch);
			return false;
		}
		// The SSU2 spec fixes the HolePunch version to 2 and validates the
		// network ID exactly (Java PacketHandler does the same before
		// dispatch). A peer that already negotiated a post-quantum session
		// may still put its version in this long header, so accept 2..4 on
		// receive while continuing to send 2.
		if (!IsSSU2OutOfSessionVersionAccepted (header.h.flags[0]))
		{
			LogPrint (eLogWarning, "SSU2: HolePunch has wrong version ", (int)header.h.flags[0]);
			return false;
		}
		if (header.h.flags[1] != i2p::context.GetNetID ())
		{
			LogPrint (eLogWarning, "SSU2: HolePunch has wrong network ID ", (int)header.h.flags[1]);
			return false;
		}
		uint8_t nonce[12] = { 0 };
		uint64_t headerX[2]; // sourceConnID, token
		m_Server.ChaCha20 (buf + 16, 16, i2p::context.GetSSU2IntroKey (), nonce, (uint8_t *)headerX);
		if (headerX[0] != m_DestConnID)
		{
			LogPrint (eLogWarning, "SSU2: HolePunch has wrong Source Connection ID");
			return false;
		}
		// decrypt and handle payload
		uint8_t * payload = buf + 32;
		CreateNonce (be32toh (header.h.packetNum), nonce);
		uint8_t h[32];
		memcpy (h, header.buf, 16);
		memcpy (h + 16, &headerX, 16);
		if (!i2p::crypto::AEADChaCha20Poly1305 (
				payload, len - 48, h, 32, i2p::context.GetSSU2IntroKey (), nonce, payload, len - 48, false))
		{
			LogPrint (eLogWarning, "SSU2: HolePunch AEAD verification failed ");
			return false;
		}
		// Check the entire response before a signed block can start
		// a new handshake. The introduction key is public.
		if (!ValidateHolePunchBlocks (payload, len - 48))
		{
			LogPrint (eLogWarning, "SSU2: Invalid HolePunch timestamp or response");
			return false;
		}
		m_IsInvalidMessage = false;
		HandlePayload (payload, len - 48, &from);
		m_IsDataReceived = false;
		if (m_IsInvalidMessage)
		{
			LogPrint (eLogWarning, "SSU2: Invalid block in HolePunch");
			return false;
		}
		return true;
	}

	bool SSU2Session::ProcessPeerTest (
		uint8_t * /* buf */, size_t /* len */, const boost::asio::ip::udp::endpoint & /* sender */)
	{
		LogPrint (eLogWarning, "SSU2:  Unexpected peer test message for this session type");
		return false;
	}

	bool SSU2Session::SendData (const uint8_t * buf, size_t len, uint8_t flags, uint32_t * packetNum,
		const SSU2SentPacket * retry, bool granted, bool recordActivity, bool allowPeriodicDateTime)
	{
		return SendDataTo (GetRemoteEndpoint (), buf, len, flags, packetNum, retry, granted, recordActivity,
			allowPeriodicDateTime);
	}

	bool SSU2Session::SendDataTo (const boost::asio::ip::udp::endpoint & to, const uint8_t * buf, size_t len,
		uint8_t flags, uint32_t * packetNum, const SSU2SentPacket * retry, bool granted, bool recordActivity,
		bool allowPeriodicDateTime)
	{
		// Once the cache owns the next nonce even a queued retry
		// must never seal data using the old session.
		const auto state = GetState ();
		if (state == eSSU2SessionStateClosing || state == eSSU2SessionStateClosingConfirmed
			|| state == eSSU2SessionStateTerminated)
			return false;
		// Previously assembled fragments retain their exact layout.
		// A smaller probe budget only affects future packetization.
		const auto limit = retry && retry->payload == buf && retry->payloadSize == len && m_PathMtu.Ceiling ()
			? m_PathMtu.Ceiling ()
			: m_MaxPayloadSize;
		if (!m_Address || len < 8 || len > limit || len > SSU2_MAX_PACKET_SIZE - 32)
		{
			LogPrint (eLogWarning, "SSU2: Data message payload length ", (int)len, " is out of range");
			return false;
		}
		// Packet number 0 is the first valid data packet, so a failure must
		// not be reported as packet 0. Do not wrap around either; the spec
		// requires a new session well before the number space is exhausted.
		if (m_SendPacketNum == UINT32_MAX)
		{
			LogPrint (eLogError, "SSU2: Packet number space exhausted, terminating session");
			auto self = shared_from_this ();
			boost::asio::post (
				m_Server.GetService (), [self] () { self->RequestTermination (eSSU2TerminationReasonTimeout); });
			return false;
		}
		uint8_t adjustedPayload[SSU2_MAX_PACKET_SIZE];
		const uint8_t * plaintext = buf;
		size_t plaintextLen = len;
		if (allowPeriodicDateTime && ShouldSendSSU2DateTime (m_SendPacketNum))
		{
			const auto seconds
				= static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000);
			const size_t withDateTime
				= AppendPeriodicDateTime (adjustedPayload, limit, buf, len, seconds);
			if (withDateTime)
			{
				plaintext = adjustedPayload;
				plaintextLen = withDateTime;
			}
		}
		Header header;
		header.h.connID = m_DestConnID;
		header.h.packetNum = htobe32 (m_SendPacketNum);
		header.h.type = eSSU2Data;
		memset (header.h.flags, 0, 3);
		if (flags) header.h.flags[0] = flags;
		uint8_t nonce[12];
		CreateNonce (m_SendPacketNum, nonce);
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		if (!m_Server.AEADChaCha20Poly1305Encrypt (
				plaintext, plaintextLen, header.buf, 16, m_KeyDataSend, nonce, payload, SSU2_MAX_PACKET_SIZE))
		{
			LogPrint (eLogError, "SSU2: Data message AEAD encryption failed");
			return false;
		}
		// Commit before a potentially throwing transport handoff.
		const auto sealedNumber = m_SendPacketNum++;
		const auto firstMask = CreateHeaderMask (m_Address->i, payload + (plaintextLen - 8));
		const auto secondMask = CreateHeaderMask (m_KeyDataSend + 32, payload + (plaintextLen + 4));
		if (!firstMask || !secondMask) return false;
		header.ll[0] ^= firstMask;
		header.ll[1] ^= secondMask;
		const bool sent = granted ? m_Server.SendGranted (header.buf, 16, payload, plaintextLen + 16, to)
								  : m_Server.Send (header.buf, 16, payload, plaintextLen + 16, to);
		if (packetNum) *packetNum = sealedNumber;
		// Treat local UDP loss like network loss for reliable data.
		// Never reuse a packet number after sealing the payload. Firewall
		// keepalive pings opt out of activity/byte accounting.
		if (sent && recordActivity) UpdateNumSentBytes (plaintextLen + 32);
		return true;
	}

	void SSU2Session::ProcessData (uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & from)
	{
		const bool awaitingConfirmation = GetState () == eSSU2SessionStateSessionConfirmedSent;
		if (!IsEstablished () && !awaitingConfirmation) return;
		if (awaitingConfirmation && (from != m_RemoteEndpoint || !GetRemoteIdentity ())) return;
		// An ineligible path cannot consume a packet number or trigger
		// a challenge, even when it carries a valid delayed datagram.
		if (from != m_RemoteEndpoint
			&& (from.address ().is_v4 () != m_RemoteEndpoint.address ().is_v4 () || !IsValidSSU2PathEndpoint (from)))
			return;
		// Minimum wire size: 16 byte short header + 8 byte payload + 16 byte
		// MAC. The header mask also reads the final 24 bytes, so reject
		// before any header or AEAD processing.
		if (!buf || len < 40 || len > SSU2_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SSU2: Invalid Data message length ", len);
			return;
		}
		// A quiet responder may have no further Data to send after
		// ACK 0 is lost. Reply only to the exact original datagram
		// from its original endpoint, with a new Data packet number.
		// Never refresh activity or process the handshake again.
		if (m_InboundConfirmation && from == m_RemoteEndpoint && m_InboundConfirmation->wire.size () == len
			&& !std::memcmp (m_InboundConfirmation->wire.data (), buf, len))
		{
			const auto now = i2p::util::GetMonotonicMilliseconds ();
			if (now >= m_InboundConfirmation->expires)
				m_InboundConfirmation.reset ();
			else if (now >= m_InboundConfirmation->next && !RetiredByBan ())
			{
				m_InboundConfirmation->next = now + SSU2_HANDSHAKE_RESEND_INTERVAL;
				if (!--m_InboundConfirmation->remaining) m_InboundConfirmation.reset ();
				SendQuickAck (true, false);
			}
			return;
		}
		Header header;
		header.ll[0] = m_SourceConnID;
		memcpy (header.buf + 8, buf + 8, 8);
		header.ll[1] ^= CreateHeaderMask (m_KeyDataReceive + 32, buf + (len - 12));
		if (header.h.type != eSSU2Data)
		{
			// The type is read from the masked header before AEAD. Never turn
			// unauthenticated input into a handshake/RouterInfo retransmission:
			// that is a bounded-input/unbounded-output amplification path.
			LogPrint (eLogWarning, "SSU2: Unexpected message type ", (int)header.h.type, " instead ", (int)eSSU2Data);
			return;
		}
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		size_t payloadSize = len - 32;
		uint32_t packetNum = be32toh (header.h.packetNum);
		uint8_t nonce[12];
		CreateNonce (packetNum, nonce);
		// The capacity is the stack buffer, not the derived
		// plaintext length: the helper then rejects a payload
		// that would not fit, even if a future caller passes a
		// longer frame than the ProcessNextPacket() bound
		// allows.
		if (!m_Server.AEADChaCha20Poly1305Decrypt (
				buf + 16, payloadSize, header.buf, 16, m_KeyDataReceive, nonce, payload, sizeof (payload)))
		{
			LogPrint (eLogWarning, "SSU2: Data AEAD verification failed ");
			return;
		}
		if (UpdateReceivePacketNum (packetNum))
		{
			m_InboundConfirmation.reset ();
			// Duplicate or expired packets cannot refresh idle time or
			// request a new ACK. Preserve firewall ping accounting.
			if (!IsSSU2FirewallPingPayload (m_State.load (), payload, payloadSize, header.h.flags[0]))
			{
				UpdateNumReceivedBytes (len);
				if (header.h.flags[0] & SSU2_FLAG_IMMEDIATE_ACK_REQUESTED) m_IsDataReceived = true;
			}
			// Only a packet that passed AEAD and was accepted may trigger
			// connection migration. Java PeerState2 also requires the same
			// address family, so an IPv4/IPv6 change never starts migration.
			const auto now = i2p::util::GetMillisecondsSinceEpoch ();
			if (m_PathChallenge)
			{
				if (from == m_RemoteEndpoint)
				{
					// A valid packet from the old endpoint cancels the pending
					// migration and restores the previous MTU/window.
					LogPrint (eLogInfo, "SSU2: Connection migration to ", m_PathChallenge->endpoint,
						" cancelled by packet from ", from);
					CancelPathChallenge (false);
				}
				else if (from == m_PathChallenge->endpoint)
				{
					if (IsSSU2PathChallengeExpired (now, m_PathChallenge->startedTime, m_PathChallenge->numSends))
					{
						LogPrint (eLogInfo, "SSU2: Connection migration to ", m_PathChallenge->endpoint,
							" timed out; keeping ", m_RemoteEndpoint);
						CancelPathChallenge (false);
					}
					else if (now > m_PathChallenge->nextSendTime)
						RetransmitPathChallenge (now);
				}
				else
					LogPrint (
						eLogDebug, "SSU2: Ignoring packet from third address ", from, " during connection migration");
			}
			// A reordered packet cannot start a challenge. Keep the
			// old endpoint until the new path proves reachability.
			else if (m_State == eSSU2SessionStateEstablished && from != m_RemoteEndpoint
				&& packetNum == GetHighestReceivedPacketNum ())
			{
				LogPrint (eLogInfo, "SSU2: Remote endpoint update ", m_RemoteEndpoint, "->", from);
				SendPathChallenge (from);
			}
			m_IsInvalidMessage = false;
			HandlePayload (payload, payloadSize, &from);
			if (m_IsInvalidMessage)
			{
				LogPrint (eLogError, "SSU2: Invalid block in data phase, terminating");
				if (GetState () == eSSU2SessionStateSessionConfirmedSent) m_State = eSSU2SessionStateFailed;
				RequestTermination (eSSU2TerminationReasonPayloadFormatError);
			}
			else if (m_CreatedClockDelta && IsEstablished () && !m_ReceivedTermination && IsOutgoing ()
				&& from == m_RemoteEndpoint && m_Server.IsSyncClockFromPeers ())
			{
				if (auto peer = GetRemoteIdentity ())
					i2p::data::netdb.ObserveFloodfillClock (peer->GetIdentHash (), *m_CreatedClockDelta);
			}
			if (GetState () != eSSU2SessionStateSessionConfirmedSent) m_CreatedClockDelta.reset ();
		}
	}

	void SSU2Session::HandlePayload (const uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint * from)
	{
		m_IsInvalidMessage = false;
		m_ReceivedTermination = false;
		// Validate the complete block sequence before dispatching the first
		// handler. This guarantees that a payload containing a disallowed
		// block cannot mutate state through an allowed block that precedes
		// it.
		const auto state = GetState ();
		SSU2PayloadInfo info;
		if (!ValidateSSU2PayloadBlocks (state, buf, len, &info))
		{
			LogPrint (eLogWarning, "SSU2: Invalid block sequence in state ", (int)m_State.load ());
			m_IsInvalidMessage = true;
			return;
		}
		if (state == eSSU2SessionStateSessionConfirmedSent)
		{
			// Only ProcessData supplies the authenticated source. A valid
			// close can accompany ACK 0 and takes precedence over promotion.
			if (!len || !from || *from != m_RemoteEndpoint || !GetRemoteIdentity ()) return;
			if (info.termination)
			{
				m_ReceivedTermination = true;
				if (*info.termination != eSSU2TerminationReasonTerminationReceived)
				{
					m_TerminationReason = eSSU2TerminationReasonTerminationReceived;
					SendTermination ();
				}
				m_State = eSSU2SessionStateFailed;
				Done ();
				return;
			}
			// A later packet can be acknowledged before packet zero.
			// Retire any such data before callbacks may queue new sends.
			if (info.highestAck && !m_SentPackets.empty ())
			{
				for (size_t pos = 0; pos < len && !m_SentPackets.empty ();)
				{
					const size_t size = bufbe16toh (buf + pos + 1);
					if (buf[pos] == eSSU2BlkAck) HandleAck (buf + pos + 3, size);
					pos += 3 + size;
				}
			}
			if (!info.ConfirmsSession (m_SendPacketNum)) return;
			Established ();
			if (!IsEstablished ()) return;
		}
		size_t offset = 0;
		bool gotPadding = false, gotTermination = false;
		// the block header is three bytes: without all of them the size field
		// below would be read past the end of the payload
		while (offset + 3 <= len)
		{
			uint8_t blk = buf[offset];
			offset++;
			auto size = bufbe16toh (buf + offset);
			offset += 2;
			LogPrint (eLogDebug, "SSU2: Block type ", (int)blk, " of size ", size);
			// Check the message-type whitelist before dispatching any handler.
			// IsPayloadBlockAllowed() is the PeerTest-specific override; the
			// state table covers SessionRequest/SessionCreated/Retry/
			// TokenRequest/SessionConfirmed.
			if (!IsPayloadBlockAllowed (blk) || !IsSSU2PayloadBlockAllowedForState (m_State.load (), blk))
			{
				LogPrint (eLogWarning, "SSU2: Block type ", (int)blk, " is not valid in this payload context");
				m_IsInvalidMessage = true;
				return;
			}
			// SSU2Payload.processPayload() rejects everything after padding,
			// and everything except padding after a termination block.
			if (gotPadding || (gotTermination && blk != eSSU2BlkPadding))
			{
				LogPrint (eLogWarning, "SSU2: Block type ", (int)blk, " after padding/termination");
				m_IsInvalidMessage = true;
				return;
			}
			if (offset + size > len)
			{
				LogPrint (eLogError, "SSU2: Unexpected block length ", size);
				m_IsInvalidMessage = true;
				return;
			}
			switch (blk)
			{
			case eSSU2BlkDateTime:
				LogPrint (eLogDebug, "SSU2: Datetime");
				if (size != 4)
				{
					LogPrint (eLogWarning, "SSU2: Unexpected DateTime block size ", size);
					m_IsInvalidMessage = true;
					break;
				}
				HandleDateTime (buf + offset, size);
				if (m_IsInvalidMessage) return;
				break;
			case eSSU2BlkOptions: LogPrint (eLogDebug, "SSU2: Options"); break;
			case eSSU2BlkRouterInfo:
				LogPrint (eLogDebug, "SSU2: RouterInfo");
				if (size < 2)
				{
					LogPrint (eLogWarning, "SSU2: RouterInfo block is too short ", size);
					m_IsInvalidMessage = true;
					break;
				}
				HandleRouterInfo (buf + offset, size);
				break;
			case eSSU2BlkI2NPMessage:
			{
				LogPrint (eLogDebug, "SSU2: I2NP message");
				if (size < 9)
				{
					LogPrint (eLogWarning, "SSU2: I2NP message block size ", size, " is too short");
					m_IsInvalidMessage = true;
					break;
				}
				auto nextMsg = (buf[offset] == eI2NPTunnelData) ? NewI2NPTunnelMessage (true) : NewI2NPShortMessage ();
				if (nextMsg->offset + size + 7 > nextMsg->maxLen) // 7 more bytes for full I2NP header
				{
					LogPrint (eLogWarning, "SSU2: I2NP message block size ", size, " exceeds max message size ",
						nextMsg->maxLen);
					m_IsInvalidMessage = true;
					break;
				}
				nextMsg->len = nextMsg->offset + size + 7; // 7 more bytes for full I2NP header
				memcpy (nextMsg->GetNTCP2Header (), buf + offset, size);
				nextMsg->FromNTCP2 (); // SSU2 has the same format as NTCP2
				HandleI2NPMsg (std::move (nextMsg));
				m_IsDataReceived = true;
				break;
			}
			case eSSU2BlkFirstFragment:
				LogPrint (eLogDebug, "SSU2: First fragment");
				HandleFirstFragment (buf + offset, size);
				m_IsDataReceived = true;
				break;
			case eSSU2BlkFollowOnFragment:
				LogPrint (eLogDebug, "SSU2: Follow-on fragment");
				HandleFollowOnFragment (buf + offset, size);
				m_IsDataReceived = true;
				break;
			case eSSU2BlkTermination:
			{
				if (size >= 9)
				{
					gotTermination = true;
					m_ReceivedTermination = true;
					uint8_t rsn = buf[offset + 8]; // reason
					LogPrint (eLogDebug, "SSU2: Termination reason=", (int)rsn);
					if (IsEstablished () && rsn != eSSU2TerminationReasonTerminationReceived)
						RequestTermination (eSSU2TerminationReasonTerminationReceived);
					else if (!IsEstablished () && rsn == eSSU2TerminationReasonIncompatibleVersion)
					{
						// Handshake fallback: ProcessRetry consumes this hint and
						// retries at the next supported version. Do not schedule
						// Done() before it can act on the reason.
						m_TerminationReason = eSSU2TerminationReasonIncompatibleVersion;
					}
					else if (m_State != eSSU2SessionStateTerminated)
					{
						if ((IsEstablished () || m_State == eSSU2SessionStateClosing)
							&& rsn == eSSU2TerminationReasonTerminationReceived)
							m_State = eSSU2SessionStateClosingConfirmed;
						m_TerminationReason = (SSU2TerminationReason)rsn;
						Done ();
					}
					else
						m_TerminationReason = (SSU2TerminationReason)rsn;
				}
				else
				{
					LogPrint (eLogWarning, "SSU2: Unexpected termination block size ", size);
					m_IsInvalidMessage = true;
				}
				break;
			}
			case eSSU2BlkRelayRequest:
				LogPrint (eLogDebug, "SSU2: RelayRequest");
				HandleRelayRequest (buf + offset, size);
				m_IsDataReceived = true;
				break;
			case eSSU2BlkRelayResponse:
				LogPrint (eLogDebug, "SSU2: RelayResponse");
				HandleRelayResponse (buf + offset, size, from);
				m_IsDataReceived = true;
				break;
			case eSSU2BlkRelayIntro:
				LogPrint (eLogDebug, "SSU2: RelayIntro");
				HandleRelayIntro (buf + offset, size);
				m_IsDataReceived = true;
				break;
			case eSSU2BlkPeerTest:
				if (size >= 2)
					LogPrint (eLogDebug, "SSU2: PeerTest msg=", (int)buf[offset], " code=", (int)buf[offset + 1]);
				else
					LogPrint (eLogWarning, "SSU2: PeerTest block is too short ", size);
				HandlePeerTest (buf + offset, size, from);
				if (size >= 1 && buf[offset] < 5) m_IsDataReceived = true;
				break;
			case eSSU2BlkNextNonce: break;
			case eSSU2BlkAck:
				LogPrint (eLogDebug, "SSU2: Ack");
				if (state != eSSU2SessionStateSessionConfirmedSent) HandleAck (buf + offset, size);
				break;
			case eSSU2BlkAddress:
				LogPrint (eLogDebug, "SSU2: Address");
				HandleAddress (buf + offset, size);
				break;
			case eSSU2BlkIntroKey: break;
			case eSSU2BlkRelayTagRequest:
			{
				LogPrint (eLogDebug, "SSU2: RelayTagRequest");
				// The local introducer tag is minted on inbound sessions.
				// An outbound session stores the peer's tag in m_RelayTag,
				// so it must not echo that value back as our own.
				const bool localIntroducer = !IsOutgoing ();
				if (localIntroducer && !m_RelayTag)
				{
					if (i2p::context.AcceptsTunnels ())
					{
						auto addr = FindLocalAddress ();
						if (addr && addr->IsIntroducer ())
						{
							// A zero relay tag means "no tag" everywhere in this
							// implementation, so never mint one. A failing RNG
							// leaves us without a tag rather than publishing an
							// unusable one.
							const uint32_t tag = MintSSU2RelayTag (
								[] () -> uint64_t
								{
									uint32_t value = 0;
									try
									{
										i2p::crypto::FillRandomBytes (
											std::span { reinterpret_cast<uint8_t *> (&value), sizeof (value) });
									}
									catch (const std::runtime_error &)
									{
										LogPrint (eLogError, "SSU2: Relay tag randomness unavailable");
										return 0;
									}
									return value;
								});
							if (tag && m_Server.AddRelay (tag, shared_from_this ())) m_RelayTag = tag;
						}
					}
				}
				if (localIntroducer && m_RelayTag && IsEstablished () && m_Address && m_MaxPayloadSize >= 10)
				{
					// Handshake requests are answered in SessionCreated;
					// an established peer (for example Java PeerState2)
					// expects a RelayTag data block in response.
					uint8_t payload[20];
					const size_t limit = std::min (sizeof (payload), m_MaxPayloadSize);
					size_t payloadSize = CreateRelayTagBlock (payload, limit);
					if (!payloadSize) break;
					payloadSize += CreatePaddingBlock (payload + payloadSize, limit - payloadSize);
					SendData (payload, payloadSize);
				}
				break;
			}
			case eSSU2BlkRelayTag:
				LogPrint (eLogDebug, "SSU2: RelayTag");
				// Java accepts RelayTag only on an outbound session
				// (InboundEstablishState2.gotRelayTag ignores it).
				if (!IsOutgoing ())
				{
					LogPrint (eLogDebug, "SSU2: Ignoring RelayTag on inbound session");
					break;
				}
				if (size >= 4)
				{
					// First tag wins: a later RelayTag must not replace the tag
					// we already published to our introducers.
					const uint32_t tag = bufbe32toh (buf + offset);
					if (AcceptSSU2RelayTag (m_RelayTag, tag))
						m_RelayTag = tag;
					else
						LogPrint (eLogDebug, "SSU2: Ignoring RelayTag ", tag, " with current tag ", m_RelayTag);
				}
				else
				{
					LogPrint (eLogWarning, "SSU2: RelayTag block is too short ", size);
					m_IsInvalidMessage = true;
				}
				break;
			case eSSU2BlkNewToken:
			{
				if (from && *from != m_RemoteEndpoint) break;
				LogPrint (eLogDebug, "SSU2: New token");
				if (size >= 12)
				{
					uint64_t token;
					memcpy (&token, buf + offset + 4, 8);
					m_Server.UpdateOutgoingToken (m_RemoteEndpoint, token, bufbe32toh (buf + offset));
				}
				else
				{
					LogPrint (eLogWarning, "SSU2: NewToken block is too short ", size);
					m_IsInvalidMessage = true;
				}
				break;
			}
			case eSSU2BlkPathChallenge:
				LogPrint (eLogDebug, "SSU2: Path challenge");
				if (!IsSSU2PathChallengeResponseAllowed (m_State))
				{
					LogPrint (eLogWarning, "SSU2: PathChallenge in invalid state ", (int)m_State);
					break;
				}
				SendPathResponse (buf + offset, size);
				break;
			case eSSU2BlkPathResponse:
			{
				LogPrint (eLogDebug, "SSU2: Path response");
				// Java DataHelper.eq requires an exact 8-byte value; a
				// different length is ignored rather than moving the peer.
				if (size == 8 && m_PathChallenge)
				{
					const auto now = i2p::util::GetMillisecondsSinceEpoch ();
					if (from && *from == m_PathChallenge->endpoint
						&& buf64toh (buf + offset) == m_PathChallenge->challenge
						&& !IsSSU2PathChallengeExpired (now, m_PathChallenge->startedTime, m_PathChallenge->numSends))
					{
						LogPrint (eLogInfo, "SSU2: Connection migration to ", *from, " confirmed");
						CancelPathChallenge (true);
					}
					else
						LogPrint (eLogDebug, "SSU2: Ignoring PathResponse that does not complete migration");
				}
				break;
			}
			case eSSU2BlkFirstPacketNumber: break;
			case eSSU2BlkPadding:
				LogPrint (eLogDebug, "SSU2: Padding");
				gotPadding = true;
				break;
			default: LogPrint (eLogWarning, "SSU2: Unknown block type ", (int)blk);
			}
			offset += size;
		}
		if (offset < len)
		{
			LogPrint (eLogWarning, "SSU2: Truncated block header at ", offset, " of ", len);
			m_IsInvalidMessage = true;
		}
	}

	void SSU2Session::HandleDateTime (const uint8_t * buf, size_t len)
	{
		if (len < 4) return;
		int64_t offset = (int64_t)i2p::util::GetSecondsSinceEpoch () - (int64_t)bufbe32toh (buf);
		// Java adds half the measured RTT to the clock window on an
		// established path. m_RTT is in milliseconds and stays
		// SSU2_UNKNOWN_RTT (-1) until the first ACK sample, so an unmeasured
		// session keeps the plain SSU2_CLOCK_SKEW window.
		const double allowedSkew = SSU2_CLOCK_SKEW + (m_RTT > 0 ? m_RTT / 2000.0 : 0.0);
		switch (m_State)
		{
		case eSSU2SessionStateSessionRequestReceived:
		case eSSU2SessionStateTokenRequestReceived:
			if (std::abs (offset) > allowedSkew) m_TerminationReason = eSSU2TerminationReasonClockSkew;
			break;
		case eSSU2SessionStateSessionCreatedReceived:
		case eSSU2SessionStateTokenReceived:
			if (std::abs (offset) > allowedSkew)
			{
				// Java receiveSessionCreated()/receiveRetry() fail the
				// handshake attempt when the peer DateTime is outside
				// the allowed skew even when testing.
				LogPrint (eLogWarning, "SSU2: Handshake clock skew ", offset, " from ", m_RemoteEndpoint);
				m_IsInvalidMessage = true;
				break;
			}
			// Retry uses the public intro key. Its clock cannot count
			// as this router's observation or clear an existing one.
			if (m_State == eSSU2SessionStateTokenReceived) break;
			if ((m_RemoteEndpoint.address ().is_v4 () && i2p::context.GetTesting ())
				|| (m_RemoteEndpoint.address ().is_v6 () && i2p::context.GetTestingV6 ()))
			{
				if (m_Server.IsSyncClockFromPeers ())
				{
					if (std::abs (offset) > SSU2_CLOCK_THRESHOLD)
					{
						LogPrint (eLogWarning, "SSU2: Time offset ", offset, " from ", m_RemoteEndpoint);
						m_Server.AdjustTimeOffset (-offset, GetRemoteIdentity ());
					}
					else
						m_Server.AdjustTimeOffset (0, nullptr);
				}
				else if (std::abs (offset) > SSU2_CLOCK_SKEW)
				{
					LogPrint (eLogError, "SSU2: Clock skew detected ", offset, ". Check your clock");
					i2p::context.SetError (eRouterErrorClockSkew);
				}
			}
			break;
		case eSSU2SessionStateEstablished:
		{
			// PeerState2.gotDateTime() adjusts only the per-peer clock
			// observation. The data phase never terminates on skew and does
			// not feed the handshake's global time correction.
			const uint32_t peerSeconds = bufbe32toh (buf);
			const double peerMs = static_cast<double> (peerSeconds) * 1000.0;
			const double nowMs = static_cast<double> (i2p::util::GetMillisecondsSinceEpoch ());
			const double rttHalf = m_RTT > 0 ? m_RTT / 2.0 : 0.0;
			const double sample = nowMs - peerMs - rttHalf;
			if (!m_RemoteClockSkew)
				m_RemoteClockSkew = sample;
			else
				*m_RemoteClockSkew = 0.9 * *m_RemoteClockSkew + 0.1 * sample;
			break;
		}
		case eSSU2SessionStateIntroduced:
			// Java EstablishmentManager.receiveHolePunch() checks the DateTime
			// block skew before accepting the RelayResponse.
			if (std::abs (offset) > SSU2_RELAY_MAX_SKEW) m_IsInvalidMessage = true;
			break;
		default:;
		};
	}

	void SSU2Session::HandleRouterInfo (const uint8_t * buf, size_t len)
	{
		if (len < 2)
		{
			m_IsInvalidMessage = true;
			return;
		}
		// A data-phase RouterInfo block must be a single unfragmented RI. The
		// frag field is `index << 4 | count` for fragments, but the SSU2 spec
		// only defines 0x01 for a complete RouterInfo in this block.
		// Rejecting it here prevents a fragment being parsed as a complete
		// RouterInfo. SessionConfirmed already consumed its leading RI, so
		// a second RI in the same payload is also invalid (Java gotRI).
		if (!IsSSU2RouterInfoFragmentAcceptable (buf[1]))
		{
			LogPrint (eLogWarning, "SSU2: RouterInfo block frag ", (int)buf[1], " is not a single fragment");
			m_IsInvalidMessage = true;
			return;
		}
		if (m_State == eSSU2SessionStateSessionCreatedSent)
		{
			LogPrint (eLogWarning, "SSU2: Duplicate RouterInfo block in SessionConfirmed");
			m_IsInvalidMessage = true;
			return;
		}
		// not from SessionConfirmed, we must add it instantly to use in next
		// block
		std::shared_ptr<const i2p::data::RouterInfo> newRi;
		bool updated = false;
		size_t uncompressedSize = 0;
		if (buf[0] & SSU2_ROUTER_INFO_FLAG_GZIP) // compressed?
		{
			auto ri = ExtractRouterInfo (buf, len);
			if (ri)
			{
				uncompressedSize = ri->GetBufferLen ();
				newRi = i2p::data::netdb.AddRouterInfo (
					ri->GetBuffer (), static_cast<int> (ri->GetBufferLen ()), updated);
			}
		}
		else // use buffer directly (the single-fragment byte was checked above)
		{
			uncompressedSize = len - 2;
			newRi = i2p::data::netdb.AddRouterInfo (buf + 2, static_cast<int> (len - 2), updated);
		}

		if (newRi)
		{
			// PeerState2.gotRI honors the request-flood bit: only a newly
			// accepted/replaced RouterInfo whose decompressed size is below
			// 3 KiB is forwarded, and Java additionally requires
			// floodfillEnabled() plus a spare per-key FloodThrottler budget.
			// A replayed old RI must not cause repeated flooding.
			if (IsSSU2RouterInfoFloodAllowed (
					(buf[0] & SSU2_ROUTER_INFO_FLAG_REQUEST_FLOOD) != 0, updated, uncompressedSize))
				i2p::data::netdb.FloodRouterInfoConditional (newRi);
			auto remoteIdentity = GetRemoteIdentity ();
			if (remoteIdentity && remoteIdentity->GetIdentHash () == newRi->GetIdentHash ())
			{
				// peer's RouterInfo update
				SetRemoteIdentity (newRi->GetIdentity ());
				m_ShouldSendToken = ShouldSendSSU2Token (*newRi);
				const auto remoteAddress = m_RemoteEndpoint.address ();
				auto address = newRi->SelectAddress (
					remoteAddress.is_v4 () ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6,
					&remoteAddress, m_Address ? m_Address->s.data () : nullptr);
				if (address)
				{
					SetAddress (address);
					if (IsOutgoing () && m_RelayTag && !address->IsIntroducer ())
						m_RelayTag = 0; // not longer introducer
				}
			}
			i2p::transport::transports.UpdatePeerParams (newRi);
		}
	}

	void SSU2Session::HandleAck (const uint8_t * buf, size_t len)
	{
		// ValidateSSU2PayloadBlocks checked every range before dispatch.
		// Only acknowledge packets sent by this session. A NACK-only
		// range advances the cursor without retiring any packet.
		if (m_SentPackets.empty ()) return;
		const uint32_t through = bufbe32toh (buf);
		if (through >= m_SendPacketNum) return;
		uint32_t first = through - buf[4];
		HandleAckRange (first, through, i2p::util::GetMillisecondsSinceEpoch ());
		for (size_t i = 5; i < len && !m_SentPackets.empty (); i += 2)
		{
			first -= buf[i];
			const uint32_t acks = buf[i + 1];
			if (acks) HandleAckRange (first - acks, first - 1, 0);
			first -= acks;
		}
	}

	void SSU2Session::HandleAckRange (uint32_t firstPacketNum, uint32_t lastPacketNum, uint64_t ts)
	{
		if (firstPacketNum > lastPacketNum) return;
		auto it = m_SentPackets.lower_bound (firstPacketNum);
		if (it == m_SentPackets.end () || it->first > lastPacketNum) return; // not found
		auto it1 = it;
		size_t numPackets = 0, delivered = 0;
		while (it1 != m_SentPackets.end () && it1->first <= lastPacketNum)
		{
			if (!m_PathChallenge && !it1->second->numResends && m_PathMtu.CurrentPath (it1->first))
			{
				delivered += it1->second->payloadSize;
				m_PathMtu.Ack (it1->first, it1->second->payloadSize);
				m_MaxPayloadSize = m_PathMtu.Current ();
			}
			if (ts && !it1->second->numResends)
			{
				if (ts > it1->second->sendTime)
				{
					const double sample = (double)(ts - it1->second->sendTime);
					if (m_RTT != SSU2_UNKNOWN_RTT)
					{
						// RFC 6298: beta = 1/4, alpha = 1/8, K = 4.
						m_RTTDeviation = 0.75 * m_RTTDeviation + 0.25 * std::abs (sample - m_RTT);
						m_RTT = SSU2_RTT_EWMA_ALPHA * sample + (1.0 - SSU2_RTT_EWMA_ALPHA) * m_RTT;
					}
					else
					{
						m_RTT = sample;
						m_RTTDeviation = sample / 2;
					}
					m_RTO = (size_t)(m_RTT + 4.0 * m_RTTDeviation);
					m_MsgLocalExpirationTimeout = std::max (I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_MIN,
						std::min (I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_MAX,
							(unsigned int)(m_RTT * 1000 * I2NP_MESSAGE_LOCAL_EXPIRATION_TIMEOUT_FACTOR)));
					m_MsgLocalSemiExpirationTimeout = m_MsgLocalExpirationTimeout / 2;
					if (m_RTO < SSU2_MIN_RTO) m_RTO = SSU2_MIN_RTO;
					if (m_RTO > SSU2_MAX_RTO) m_RTO = SSU2_MAX_RTO;
				}
				ts = 0; // update RTT one time per range
			}
			it1++;
			numPackets++;
		}
		m_SentPackets.erase (it, it1);
		if (m_Server.m_ByteWindow)
		{
			if (delivered)
				m_WindowSize = m_Congestion.Delivered (delivered, m_MaxPayloadSize, SSU2ByteWindow::Clock::now ());
		}
		else if (numPackets > 0)
		{
			m_WindowSize += numPackets;
			if (m_WindowSize > SSU2_MAX_WINDOW_SIZE) m_WindowSize = SSU2_MAX_WINDOW_SIZE;
		}
	}

	void SSU2Session::HandleAddress (const uint8_t * buf, size_t len)
	{
		// Base sessions record and validate Address observations only in the
		// authenticated contexts where the protocol places them
		// (SessionCreated, Retry and the established data phase) and only
		// when the peer identity is known. RouterContext updates belong to
		// SSU2PeerTestSession::HandleAddress(), which corroborates the
		// observation through the PeerTest flow. The state whitelist already
		// excludes PeerTest and the pre-authentication states; this is the
		// independent defensive guard.
		if (!IsSSU2AddressBlockContextAllowed (m_State.load (), GetRemoteIdentity () != nullptr))
		{
			LogPrint (eLogWarning, "SSU2: Address block ignored in state ", (int)m_State.load ());
			return;
		}
		boost::asio::ip::udp::endpoint ep;
		if (ExtractEndpoint (buf, len, ep))
		{
			// An unspecified or zero-port observation is not a usable external
			// address; IsInReservedRange() returns false for unspecified, so
			// reject it before recording the observation.
			if (ep.address ().is_unspecified () || !ep.port ())
			{
				LogPrint (
					eLogWarning, "SSU2: Unexpected our external address ", ep, " received from ", m_RemoteEndpoint);
				return;
			}
			// The Address block reports the recipient's apparent endpoint, so it
			// must use the same address family as this session. Java only stores
			// the value (PeerState2.gotAddress(), SSU2Payload.java
			// BLOCK_ADDRESS); a cross-family observation cannot identify this
			// session's family and must not reach the PeerTest corroboration
			// path. The SSU2 spec also permits treating a new address in the
			// other family as invalid. Ignore the block rather than marking the
			// whole message invalid, matching Java's non-fatal handling.
			bool isV4 = ep.address ().is_v4 ();
			// m_Address identifies the peer's SSU2 address for this session. Use
			// its family when it is unambiguous; fall back to the UDP endpoint
			// family for a dual/unspecified address object.
			bool sessionV4 = m_RemoteEndpoint.address ().is_v4 ();
			if (m_Address && m_Address->IsV4 () != m_Address->IsV6 ()) sessionV4 = m_Address->IsV4 ();
			if (isV4 != sessionV4)
			{
				LogPrint (eLogWarning, "SSU2: Ignoring Address block for ", ep, " in ", sessionV4 ? "IPv4" : "IPv6",
					" session");
				return;
			}
			if (m_State == eSSU2SessionStateSessionCreatedReceived) m_AddressReceived = true;
			// Java PeerState2.gotAddress() only records the reported value for
			// NAT/PeerTest analysis; an ordinary SSU2 session cannot publish a
			// new external host. SSU2PeerTestSession overrides HandleAddress()
			// to keep the corroborated msg 7 observation.
			LogPrint (eLogDebug, "SSU2: Address observation ", ep, " ignored outside PeerTest");
		}
		else
		{
			// Java SSU2Payload BLOCK_ADDRESS rejects any length other than
			// 6 (IPv4) or 18 (IPv6) by throwing, so the packet is dropped.
			m_IsInvalidMessage = true;
		}
	}

	// Reassembly state is bounded per session and per message: at most
	// SSU2_MAX_NUM_INCOMPLETE_MESSAGES incomplete messages, 64 fragment
	// numbers per message, 512 out-of-sequence fragments and 128 KiB of
	// out-of-sequence payload charged by the fixed fragment slab rather
	// than by the claimed length. A repeated first fragment is ignored
	// instead of resetting progress (Java InboundMessageState), and a
	// message that already completed is never rebuilt from a late
	// fragment.
	void SSU2Session::HandleFirstFragment (const uint8_t * buf, size_t len)
	{
		if (len <= 9) // Java SSU2Payload: len <= 9 is invalid for FIRSTFRAG
		{
			LogPrint (eLogWarning, "SSU2: First fragment size ", len, " is too short");
			m_IsInvalidMessage = true;
			return;
		}
		auto msg = (buf[0] == eI2NPTunnelData) ? NewI2NPTunnelMessage (true) : NewI2NPShortMessage ();
		if (msg->offset + len + 7 > msg->maxLen)
		{
			LogPrint (eLogWarning, "SSU2: First fragment size ", len, " exceeds max message size ", msg->maxLen);
			m_IsInvalidMessage = true;
			return;
		}
		uint32_t msgID;
		memcpy (&msgID, buf + 1, 4);
		// same format as I2NP message block
		msg->len = msg->offset + len + 7;
		memcpy (msg->GetNTCP2Header (), buf, len);
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::shared_ptr<SSU2IncompleteMessage> m;
		bool found = false;
		auto it = m_IncompleteMessages.find (msgID);
		if (it != m_IncompleteMessages.end () && (!it->second || it->second->IsExpired (now)))
		{
			LogPrint (eLogWarning, "SSU2: message ", msgID, " was not completed in ",
				SSU2_INCOMPLETE_MESSAGES_CLEANUP_TIMEOUT, " seconds, deleted");
			m_IncompleteMessages.erase (it);
			return;
		}
		if (it != m_IncompleteMessages.end ())
		{
			found = true;
			m = it->second;
			if (m->msg)
			{
				// Java InboundMessageState.receiveFragment() ignores a repeated
				// fragment 0 instead of resetting reassembly progress.
				LogPrint (eLogDebug, "SSU2: Duplicate first fragment for message ", msgID);
				return;
			}
		}
		else
		{
			if (m_IncompleteMessages.size () >= SSU2_MAX_NUM_INCOMPLETE_MESSAGES)
			{
				LogPrint (eLogWarning, "SSU2: Too many incomplete messages ", m_IncompleteMessages.size ());
				m_IsInvalidMessage = true;
				return;
			}
			m = m_Server.GetIncompleteMessagesPool ().AcquireShared ();
			m->msg.reset ();
			m->nextFragmentNum = 0;
			m->lastFragmentNum = -1;
			m->firstFragmentInsertTime = static_cast<uint32_t> (now);
			m->outOfSequenceFragments.reset ();
			m->outOfSequenceBytes = 0;
			m->numOutOfSequenceFragments = 0;
			m_IncompleteMessages.emplace (msgID, m);
		}
		m->msg = msg;
		m->nextFragmentNum = 1;
		if (found && m->ConcatOutOfSequenceFragments ())
		{
			// we have all follow-on fragments already
			m->msg->FromNTCP2 ();
			HandleI2NPMsg (std::move (m->msg));
			m_IncompleteMessages.erase (it);
		}
	}

	void SSU2Session::HandleFollowOnFragment (const uint8_t * buf, size_t len)
	{
		if (len <= 5) // Java SSU2Payload: len <= 5 is invalid for FOLLOWON
		{
			LogPrint (eLogWarning, "SSU2: Follow-on fragment size ", len, " is too short");
			m_IsInvalidMessage = true;
			return;
		}
		if (len - 5 > SSU2_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SSU2: Follow-on fragment size ", len, " exceeds max packet size");
			m_IsInvalidMessage = true;
			return;
		}
		uint8_t fragmentNum = buf[0] >> 1;
		if (!fragmentNum || fragmentNum >= SSU2_MAX_NUM_FRAGMENTS)
		{
			LogPrint (eLogWarning, "SSU2: Invalid follow-on fragment num ", fragmentNum);
			m_IsInvalidMessage = true;
			return;
		}
		bool isLast = buf[0] & 0x01;
		uint32_t msgID;
		memcpy (&msgID, buf + 1, 4);
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		auto it = m_IncompleteMessages.find (msgID);
		if (it != m_IncompleteMessages.end () && (!it->second || it->second->IsExpired (now)))
		{
			LogPrint (eLogWarning, "SSU2: message ", msgID, " was not completed in ",
				SSU2_INCOMPLETE_MESSAGES_CLEANUP_TIMEOUT, " seconds, deleted");
			m_IncompleteMessages.erase (it);
			return;
		}
		if (it != m_IncompleteMessages.end ())
		{
			if (fragmentNum < it->second->nextFragmentNum) return; // duplicate
			if (it->second->nextFragmentNum == fragmentNum && fragmentNum < SSU2_MAX_NUM_FRAGMENTS && it->second->msg)
			{
				if (it->second->lastFragmentNum >= 0 && fragmentNum >= it->second->lastFragmentNum)
				{
					LogPrint (eLogWarning, "SSU2: Fragment ", fragmentNum, " after last fragment ",
						it->second->lastFragmentNum);
					return;
				}
				// in sequence
				if (!it->second->AttachNextFragment (buf + 5, len - 5))
				{
					m_IncompleteMessages.erase (it);
					return;
				}
				if (isLast)
				{
					it->second->lastFragmentNum = fragmentNum;
					it->second->msg->FromNTCP2 ();
					HandleI2NPMsg (std::move (it->second->msg));
					m_IncompleteMessages.erase (it);
				}
				else
				{
					if (it->second->ConcatOutOfSequenceFragments ())
					{
						// The completed message still carries the compact NTCP2
						// header used on the wire.
						it->second->msg->FromNTCP2 ();
						HandleI2NPMsg (std::move (it->second->msg));
						m_IncompleteMessages.erase (it);
					}
				}
				return;
			}
		}
		else
		{
			// follow-on fragment before first fragment
			if (m_IncompleteMessages.size () >= SSU2_MAX_NUM_INCOMPLETE_MESSAGES)
			{
				LogPrint (eLogWarning, "SSU2: Too many incomplete messages ", m_IncompleteMessages.size ());
				m_IsInvalidMessage = true;
				return;
			}
			auto msg = m_Server.GetIncompleteMessagesPool ().AcquireShared ();
			msg->msg.reset ();
			msg->nextFragmentNum = 0;
			msg->lastFragmentNum = -1;
			msg->firstFragmentInsertTime = static_cast<uint32_t> (now);
			msg->outOfSequenceFragments.reset ();
			msg->outOfSequenceBytes = 0;
			msg->numOutOfSequenceFragments = 0;
			it = m_IncompleteMessages.emplace (msgID, msg).first;
		}
		// insert new out of sequence fragment
		it->second->AddOutOfSequenceFragment (
			m_Server.GetFragmentsPool ().AcquireShared (buf + 5, len - 5, fragmentNum, isLast));
	}

	void SSU2Session::HandleRelayRequest (const uint8_t * buf, size_t len)
	{
		// we are Bob. Layout follows
		// IntroductionManager.receiveRelayRequest(): flag, nonce, relay tag,
		// timestamp, ver, asz, Alice endpoint, signature. The block must
		// carry at least the fixed fields and the flag.
		if (!IsEstablished ())
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest in non-established state ", (int)m_State);
			return;
		}
		// flag(1) + nonce(4) + relay tag(4) + timestamp(4) + ver(1) + asz(1)
		if (len < 15)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest too short ", len);
			return;
		}
		auto mts = i2p::util::GetMillisecondsSinceEpoch ();
		auto now = i2p::util::GetSecondsSinceEpoch ();
		uint32_t nonce = bufbe32toh (buf + 1); // nonce
		uint32_t relayTag = bufbe32toh (buf + 5); // relay tag
		uint32_t timestamp = bufbe32toh (buf + 9); // seconds
		// Java rejects stale/future relay requests before doing any lookup.
		int64_t skew = (int64_t)timestamp - (int64_t)now;
		if (skew > SSU2_RELAY_MAX_SKEW || skew < -SSU2_RELAY_MAX_SKEW)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest timestamp skew ", skew, " seconds");
			return;
		}
		if (buf[13] != 2) // ver, IntroductionManager.java:452-457
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest version ", (int)buf[13], " is not 2");
			return;
		}
		uint8_t asz = buf[14]; // 6 IPv4 or 18 IPv6
		if ((asz != 6 && asz != 18) || len < 15 + (size_t)asz)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest invalid endpoint size ", (int)asz);
			return;
		}
		auto alice = GetRemoteIdentity ();
		if (!alice)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest without Alice identity");
			return;
		}
		size_t sigLen = alice->GetSignatureLen ();
		if (len != 15 + (size_t)asz + sigLen)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest length ", len, " does not match endpoint/signature");
			return;
		}
		auto sendRelayResponse
			= [this, nonce] (SSU2RelayResponseCode code) { SendRelayResponse (code, nonce, { }, nullptr); };
		auto session = m_Server.FindRelaySession (relayTag);
		if (!session)
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest session with relay tag ", relayTag, " not found");
			sendRelayResponse (eSSU2RelayResponseCodeBobRelayTagNotFound);
			return;
		}
		// Recent relay nonces are bounded and drop duplicates. Java uses an
		// LHMCache(32) for this purpose (_recentRelaysAsBob).
		if (m_RecentRelayRequests.find (nonce) != m_RecentRelayRequests.end ())
		{
			LogPrint (eLogInfo, "SSU2: Duplicate RelayRequest nonce ", nonce, " ignored");
			return;
		}
		if (m_RecentRelayRequests.size () >= SSU2_MAX_RECENT_RELAY_REQUESTS)
		{
			auto oldest = m_RecentRelayRequests.begin ();
			for (auto it = m_RecentRelayRequests.begin (); it != m_RecentRelayRequests.end (); ++it)
				if (it->second < oldest->second) oldest = it;
			m_RecentRelayRequests.erase (oldest);
		}
		auto charlie = session->GetRemoteIdentity ();
		if (!charlie)
		{
			sendRelayResponse (eSSU2RelayResponseCodeBobUnspecified);
			return;
		}
		if (i2p::data::IsRouterBanned (charlie->GetIdentHash ())
			|| i2p::data::IsOperatorBlockedRouter (charlie->GetIdentHash ()))
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest relay tag belongs to a banned or blocked router");
			sendRelayResponse (eSSU2RelayResponseCodeBobRelayTagNotFound);
			return;
		}
		// RelayRequestData || bhash || chash || nonce, tag, timestamp, ver,
		// asz, Alice endpoint. Java validateSig(RELAY_REQUEST_PROLOGUE, ...).
		SignedData<192> s;
		s.Insert ((const uint8_t *)"RelayRequestData", 16); // prologue
		s.Insert (i2p::context.GetIdentHash (), 32); // bhash
		s.Insert (charlie->GetIdentHash (), 32); // chash
		s.Insert (buf + 1, 14 + (size_t)asz); // nonce, tag, timestamp, ver, asz, endpoint
		if (!s.Verify (alice, buf + 15 + asz))
		{
			LogPrint (eLogWarning, "SSU2: RelayRequest signature verification failed");
			sendRelayResponse (eSSU2RelayResponseCodeBobSignatureFailure);
			return;
		}
		// Record the nonce only after the signature and timestamp are valid.
		m_RecentRelayRequests.emplace (nonce, (uint32_t)now);
		if (session->m_RelaySessions.size () >= SSU2_MAX_RELAY_SESSIONS)
		{
			LogPrint (eLogWarning, "SSU2: Too many pending relay nonces for Charlie");
			sendRelayResponse (eSSU2RelayResponseCodeBobLimit);
			return;
		}
		if (session->m_RelaySessions
				.emplace (nonce, RelaySession { shared_from_this (), mts / 1000, eSSU2RelayRoleBob })
				.second)
		{
			// send relay intro to Charlie
			auto r = i2p::data::netdb.FindRouter (alice->GetIdentHash ()); // Alice's RI
			if (r && (r->IsUnreachable () || !i2p::data::netdb.PopulateRouterInfoBuffer (r))) r = nullptr;
			if (!r) LogPrint (eLogWarning, "SSU2: RelayRequest Alice's router info not found");

			auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			// RelayIntro needs a block header (3), flag (1), Alice hash (32) and
			// the RelayRequest data after its flag (len - 1): len + 35 bytes.
			size_t riMaxLen = (m_MaxPayloadSize > len + 35) ? m_MaxPayloadSize - len - 35 : 0;
			packet->payloadSize = r ? CreateRouterInfoBlock (packet->payload, riMaxLen, r) : 0;
			if (!packet->payloadSize && r) session->SendFragmentedMessage (CreateDatabaseStoreMsg (r));
			const size_t relayIntroSize = CreateRelayIntroBlock (
				packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize, buf + 1, len - 1);
			if (!relayIntroSize)
			{
				LogPrint (eLogWarning, "SSU2: RelayIntro does not fit with RouterInfo, dropping relay");
				session->m_RelaySessions.erase (nonce);
				return;
			}
			packet->payloadSize += relayIntroSize;
			if (packet->payloadSize < m_MaxPayloadSize)
				packet->payloadSize += CreatePaddingBlock (
					packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
			uint32_t packetNum = 0;
			if (!session->SendData (packet->payload, packet->payloadSize, 0, &packetNum))
			{
				session->m_RelaySessions.erase (nonce);
				return;
			}
			packet->sendTime = mts;
			// Charlie always responds with RelayResponse
			session->m_SentPackets.emplace (packetNum, packet);
		}
		else
			LogPrint (eLogInfo, "SSU2: Relay request nonce ", nonce, " already exists. Ignore");
	}

	void SSU2Session::HandleRelayIntro (const uint8_t * buf, size_t len, int attempts)
	{
		// we are Charlie
		if (!IsEstablished ())
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro in non-established state ", (int)m_State);
			return;
		}
		auto bob = GetRemoteIdentity ();
		if (!bob)
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro without Bob identity");
			return;
		}
		if (i2p::data::IsRouterBanned (bob->GetIdentHash ())
			|| i2p::data::IsOperatorBlockedRouter (bob->GetIdentHash ()))
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro from banned or operator-blocked Bob ignored");
			return;
		}
		// flag, Alice hash, nonce, tag, timestamp, ver, asz, endpoint,
		// signature. Java SSU2Payload requires at least the IPv4+DSA
		// minimum (93 bytes) before dispatching the handler.
		constexpr size_t minRelayIntroSize = 1 + 32 + 14 + 6 + 40;
		if (len < minRelayIntroSize) return;
		uint32_t timestamp = bufbe32toh (buf + 41);
		int64_t skew = (int64_t)timestamp - (int64_t)i2p::util::GetSecondsSinceEpoch ();
		if (skew > SSU2_RELAY_MAX_SKEW || skew < -SSU2_RELAY_MAX_SKEW)
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro timestamp skew ", skew, " seconds");
			return;
		}
		if (buf[45] != 2) // IntroductionManager.java:773-783
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro version ", (int)buf[45], " is not 2");
			return;
		}
		uint8_t asz = buf[46]; // 6 IPv4 or 18 IPv6
		if (asz != 6 && asz != 18)
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro invalid endpoint size ", (int)asz);
			return;
		}
		SSU2RelayResponseCode code = eSSU2RelayResponseCodeAccept;
		boost::asio::ip::udp::endpoint ep;
		std::shared_ptr<const i2p::data::RouterInfo::Address> addr;
		auto r = i2p::data::netdb.FindRouter (buf + 1); // Alice
		if (r)
		{
			size_t sigLen = r->GetIdentity ()->GetSignatureLen ();
			if (len != 47 + (size_t)asz + sigLen)
			{
				LogPrint (eLogWarning, "SSU2: Malformed RelayIntro len=", len);
				return;
			}
			SignedData<192> s;
			s.Insert ((const uint8_t *)"RelayRequestData", 16); // prologue
			s.Insert (bob->GetIdentHash (), 32); // bhash
			s.Insert (i2p::context.GetIdentHash (), 32); // chash
			s.Insert (buf + 33, 14); // nonce, relay tag, timestamp, ver, asz
			s.Insert (buf + 47, asz); // Alice Port, Alice IP
			const bool aliceBlocked = i2p::data::IsRouterBanned (r->GetIdentHash ())
				|| i2p::data::IsOperatorBlockedRouter (r->GetIdentHash ());
			if (aliceBlocked)
			{
				// A banned or operator-blocked router is never introduced, even
				// with a valid signature: no HolePunch and no fresh token are
				// produced for it.
				LogPrint (eLogInfo, "SSU2: RelayIntro Alice is banned or operator-blocked");
				code = eSSU2RelayResponseCodeCharlieAliceIsUnknown;
			}
			else if (s.Verify (r->GetIdentity (), buf + 47 + asz))
			{
				// obtain and check endpoint and address for HolePunch
				if (ExtractEndpoint (buf + 47, asz, ep))
				{
					if (IsValidPeerTestEndpoint (ep))
					{
						if (m_Server.IsSupported (ep.address ()))
						{
							const auto targetAddress = ep.address ();
							addr = r->SelectAddress (
								targetAddress.is_v4 () ? i2p::data::RouterInfo::eSSU2V4
													   : i2p::data::RouterInfo::eSSU2V6,
								&targetAddress);
							if (!addr)
							{
								LogPrint (eLogWarning, "SSU2: RelayIntro address for endpoint not found");
								code = eSSU2RelayResponseCodeCharlieAliceIsUnknown;
							}
						}
						else
						{
							LogPrint (eLogWarning, "SSU2: RelayIntro unsupported address");
							code = eSSU2RelayResponseCodeCharlieUnsupportedAddress;
						}
					}
					else
					{
						LogPrint (eLogWarning, "SSU2: RelayIntro invalid endpoint");
						code = eSSU2RelayResponseCodeCharlieAliceIsUnknown;
					}
				}
				else
				{
					LogPrint (eLogWarning, "SSU2: RelayIntro can't extract endpoint");
					code = eSSU2RelayResponseCodeCharlieAliceIsUnknown;
				}
			}
			else
			{
				LogPrint (eLogWarning, "SSU2: RelayIntro signature verification failed");
				code = eSSU2RelayResponseCodeCharlieSignatureFailure;
			}
		}
		else if (!attempts)
		{
			// RouterInfo might come in the next packet, try again
			auto vec = std::make_shared<std::vector<uint8_t>> (len);
			memcpy (vec->data (), buf, len);
			auto s = shared_from_this ();
			boost::asio::post (m_Server.GetService (),
				[s, vec, attempts] ()
				{
					LogPrint (eLogDebug, "SSU2: RelayIntro attempt ", attempts + 1);
					s->HandleRelayIntro (vec->data (), vec->size (), attempts + 1);
				});
			return;
		}
		else
		{
			LogPrint (eLogWarning, "SSU2: RelayIntro unknown router to introduce");
			code = eSSU2RelayResponseCodeCharlieAliceIsUnknown;
		}
		if (code == eSSU2RelayResponseCodeAccept && addr && !m_Server.AllowRelayHolePunch (ep))
		{
			LogPrint (eLogInfo, "SSU2: RelayIntro rate limit for ", ep);
			code = eSSU2RelayResponseCodeCharlieLimit;
		}
		SendRelayResponse (code, bufbe32toh (buf + 33), ep, addr);
	}

	void SSU2Session::SendRelayResponse (SSU2RelayResponseCode code, uint32_t nonce,
		const boost::asio::ip::udp::endpoint & ep, std::shared_ptr<const i2p::data::RouterInfo::Address> addr)
	{
		std::array<uint8_t, 28> fields { };
		htobe32buf (fields.data (), nonce);
		htobe32buf (fields.data () + 4, static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ()));
		fields[8] = 2;
		size_t size = 0;
		const bool accept = code == eSSU2RelayResponseCodeAccept;
		if (accept)
		{
			auto local = i2p::context.GetRouterInfo ().GetSSU2Address (ep.address ().is_v4 ());
			if (!local || !addr) return;
			size = CreateEndpoint (fields.data () + 10, 18,
				boost::asio::ip::udp::endpoint (local->host, static_cast<uint16_t> (local->port)));
			if (!size) return;
		}
		fields[9] = static_cast<uint8_t> (size);
		const auto purpose = accept ? Purpose::CharlieAccept : code >= 64 ? Purpose::CharlieReject : Purpose::BobReject;
		SignControl (purpose, nullptr, { fields.data (), 10 + size },
			[code, nonce, ep, addr] (SSU2Session & self, std::span<const uint8_t> bytes)
			{ self.FinishRelayResponse (code, nonce, ep, addr, bytes); });
	}

	void SSU2Session::FinishRelayResponse (SSU2RelayResponseCode code, uint32_t nonce,
		const boost::asio::ip::udp::endpoint & ep, std::shared_ptr<const i2p::data::RouterInfo::Address> addr,
		std::span<const uint8_t> signedFields)
	{
		const bool accept = code == eSSU2RelayResponseCodeAccept;
		if (accept && (!addr || !IsValidPeerTestEndpoint (ep))) return;
		auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
		const size_t offset = !accept && code < 64 ? CreateAckBlock (packet->payload, m_MaxPayloadSize) : 0;
		const size_t length = 2 + signedFields.size () + (accept ? 8 : 0);
		if (offset > m_MaxPayloadSize || 3 + length > m_MaxPayloadSize - offset) return;
		auto * block = packet->payload + offset;
		block[0] = eSSU2BlkRelayResponse;
		htobe16buf (block + 1, static_cast<uint16_t> (length));
		block[3] = 0;
		block[4] = static_cast<uint8_t> (code);
		memcpy (block + 5, signedFields.data (), signedFields.size ());
		packet->payloadSize = offset + 3 + length;
		const uint64_t incomingToken = accept ? m_Server.GetIncomingToken (ep) : 0;
		if (code == eSSU2RelayResponseCodeAccept && !incomingToken) return;
		if (accept)
		{
			memcpy (block + 5 + signedFields.size (), &incomingToken, 8);
			// send HolePunch
			auto holePunchSession = std::make_shared<SSU2HolePunchSession> (m_Server, nonce, ep, addr);
			if (m_Server.AddSession (holePunchSession))
				holePunchSession->SendHolePunch (packet->payload, packet->payloadSize); // relay response block
			else
			{
				LogPrint (eLogInfo, "SSU2: Relay intro nonce ", nonce, " already exists. Ignore");
				return;
			}
		}
		packet->payloadSize
			+= CreatePaddingBlock (packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
		uint32_t packetNum = 0;
		if (!SendData (packet->payload, packet->payloadSize, 0, &packetNum)) return;
		if (m_RemoteVersion >= SSU2_MIN_RELAY_RESPONSE_RESEND_VERSION)
		{
			// Older peers may not acknowledge RelayResponse.
			packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
			m_SentPackets.emplace (packetNum, packet);
		}
	}

	void SSU2Session::HandleRelayResponse (
		const uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint * from)
	{
		// flag, status, nonce, timestamp, ver, csz, endpoint, signature[,
		// token]. IntroductionManager.receiveRelayResponse() validates
		// time/version for every path before it looks up the nonce.
		// eSSU2SessionStateIntroduced is required here: Charlie's HolePunch
		// reply arrives while Bob is still waiting for the introducer's relay
		// response, and upstream 54068be9 only applies the established-state
		// guard after the Introduced branch has been handled. Rejecting it
		// earlier would break hole punching.
		if (!IsEstablished () && m_State != eSSU2SessionStateIntroduced)
		{
			LogPrint (eLogWarning, "SSU2: RelayResponse in invalid state ", (int)m_State);
			return;
		}
		if (m_IsInvalidMessage)
		{
			LogPrint (eLogWarning, "SSU2: RelayResponse after invalid block");
			return;
		}
		if (len < 12)
		{
			LogPrint (eLogWarning, "SSU2: RelayResponse too short ", len);
			return;
		}
		uint32_t nonce = bufbe32toh (buf + 2);
		uint32_t timestamp = bufbe32toh (buf + 6);
		int64_t skew = (int64_t)timestamp - (int64_t)i2p::util::GetSecondsSinceEpoch ();
		if (skew > SSU2_RELAY_MAX_SKEW || skew < -SSU2_RELAY_MAX_SKEW)
		{
			LogPrint (eLogWarning, "SSU2: RelayResponse timestamp skew ", skew, " seconds");
			return;
		}
		if (buf[10] != 2) // ver, IntroductionManager.java:919-929
		{
			LogPrint (eLogWarning, "SSU2: RelayResponse version ", (int)buf[10], " is not 2");
			return;
		}
		if (m_State == eSSU2SessionStateIntroduced)
		{
			// HolePunch from Charlie. The nonce must occupy both halves of the
			// connection ID we used for the introduction.
			if (htobe64 (((uint64_t)nonce << 32) | nonce) != m_SourceConnID)
			{
				LogPrint (eLogWarning, "SSU2: Relay response nonce mismatch ", nonce, " connID=", m_SourceConnID);
				return;
			}
			if (buf[1] != eSSU2RelayResponseCodeAccept)
			{
				LogPrint (eLogWarning, "SSU2: HolePunch response code ", (int)buf[1]);
				return;
			}
			uint8_t csz = buf[11];
			if (csz != 6 && csz != 18)
			{
				LogPrint (eLogWarning, "SSU2: HolePunch invalid endpoint size ", (int)csz);
				return;
			}
			auto charlie = GetRemoteIdentity ();
			if (!charlie)
			{
				LogPrint (eLogWarning, "SSU2: HolePunch without Charlie identity");
				return;
			}
			size_t sigLen = charlie->GetSignatureLen ();
			const size_t signedLen = 10 + static_cast<size_t> (csz);
			if (!from || len != 2 + signedLen + sigLen + 8)
			{
				LogPrint (eLogWarning, "SSU2: Invalid HolePunch source or response length");
				return;
			}
			// Charlie signs the selected Bob's hash. A different
			// introducer from the same RouterInfo cannot answer.
			bool verified = false;
			auto address = GetAddress ();
			if (m_Introducer && address && address->ssu)
			{
				const auto introducers = address->ssu->GetIntroducers ();
				for (const auto & introducer : introducers)
				{
					if (introducer.iH != *m_Introducer || !introducer.iTag
						|| introducer.iExp <= i2p::util::GetSecondsSinceEpoch ())
						continue;
					SignedData<192> s;
					s.Insert ((const uint8_t *)"RelayAgreementOK", 16); // prologue
					s.Insert (introducer.iH, 32); // bob hash
					s.Insert (buf + 2, signedLen);
					if (s.Verify (charlie, buf + 2 + signedLen))
					{
						verified = true;
						break;
					}
				}
			}
			if (!verified)
			{
				LogPrint (eLogWarning, "SSU2: HolePunch signature verification failed");
				return;
			}
			// The signed endpoint must be routable and match the HolePunch
			// source IP, like Java EstablishmentManager.receiveHolePunch().
			// The source port wins if it differs behind a symmetric NAT.
			boost::asio::ip::udp::endpoint signedEndpoint;
			if (!ExtractEndpoint (buf + 12, csz, signedEndpoint) || !IsValidPeerTestEndpoint (signedEndpoint)
				|| signedEndpoint.address () != from->address () || !address->IsCompatible (from->address ()))
			{
				LogPrint (eLogWarning, "SSU2: HolePunch invalid signed endpoint");
				return;
			}
			SetRemoteEndpoint (*from);
			// new token follows the signature
			uint64_t token;
			memcpy (&token, buf + 2 + signedLen + sigLen, 8);
			m_Server.UpdateOutgoingToken (m_RemoteEndpoint, token,
				static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + SSU2_TOKEN_EXPIRATION_TIMEOUT));
			ConnectAfterIntroduction ();
			return;
		}
		auto it = m_RelaySessions.find (nonce);
		if (it != m_RelaySessions.end ())
		{
			auto relaySession = it->second.session;
			const auto role = it->second.role;
			const auto now = i2p::util::GetSecondsSinceEpoch ();
			const int timeout
				= role == eSSU2RelayRoleAlice ? SSU2_RELAY_NONCE_EXPIRATION_ALICE : SSU2_RELAY_NONCE_EXPIRATION_BOB;
			const bool expired
				= now < it->second.timestamp || now > it->second.timestamp + static_cast<uint64_t> (timeout);
			m_RelaySessions.erase (it);
			// A HolePunch may have already advanced this attempt.
			// A late refusal cannot tear down the resulting session.
			if (role == eSSU2RelayRoleAlice && relaySession
				&& relaySession->GetState () != eSSU2SessionStateIntroduced)
				return;
			if (expired)
			{
				LogPrint (eLogDebug, "SSU2: RelayResponse for expired nonce ", nonce);
				if (relaySession && role == eSSU2RelayRoleAlice) relaySession->Done ();
				return;
			}
			if (!relaySession)
				LogPrint (eLogDebug, "SSU2: RelayResponse unknown session for nonce ", nonce);
			else if (role == eSSU2RelayRoleBob)
			{
				// we are Bob, message from Charlie. Branch on the stored role,
				// never on IsEstablished(): a session that closes between the
				// request and the response must not receive Alice's traffic.
				if (!relaySession->IsEstablished ())
				{
					LogPrint (eLogInfo, "SSU2: RelayResponse from Charlie has no established Alice session");
					return;
				}
				size_t maxPayloadSize = relaySession->GetMaxPayloadSize ();
				if (len + 3 > maxPayloadSize)
				{
					LogPrint (eLogWarning, "SSU2: RelayResponse block size ", len, " is too long");
					return;
				}
				auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
				uint8_t * payload = packet->payload;
				payload[0] = eSSU2BlkRelayResponse;
				htobe16buf (payload + 1, static_cast<uint16_t> (len));
				memcpy (payload + 3, buf, len); // forward to Alice as is
				packet->payloadSize = len + 3;
				packet->payloadSize
					+= CreatePaddingBlock (payload + packet->payloadSize, maxPayloadSize - packet->payloadSize);
				uint32_t packetNum = 0;
				if (relaySession->SendData (packet->payload, packet->payloadSize, 0, &packetNum)
					&& relaySession->m_RemoteVersion >= SSU2_MIN_RELAY_RESPONSE_RESEND_VERSION)
				{
					// sometimes Alice doesn't ack this RelayResponse in older versions
					packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
					relaySession->m_SentPackets.emplace (packetNum, packet);
				}
			}
			else
			{
				// we are Alice, message from Bob
				int code = buf[1];
				auto bob = GetRemoteIdentity ();
				auto charlie = relaySession->GetRemoteIdentity ();
				// code 1..63 is signed by Bob, 0 and >=64 by Charlie.
				auto signer = ((code > 0 && code < 64) ? bob : charlie);
				if (!bob || !signer)
				{
					LogPrint (eLogWarning, "SSU2: RelayResponse signer identity is unknown");
					relaySession->Done ();
					return;
				}
				size_t sigLen = signer->GetSignatureLen ();
				size_t signedLen;
				if (code == eSSU2RelayResponseCodeAccept)
				{
					uint8_t csz = buf[11];
					if (csz != 6 && csz != 18)
					{
						LogPrint (eLogWarning, "SSU2: RelayResponse invalid endpoint size ", (int)csz);
						relaySession->Done ();
						return;
					}
					if (len != 2 + 10 + (size_t)csz + sigLen + 8)
					{
						LogPrint (eLogWarning, "SSU2: Malformed RelayResponse len=", len);
						relaySession->Done ();
						return;
					}
					signedLen = 10 + (size_t)csz;
				}
				else
				{
					if (len < 2 + 10 + sigLen)
					{
						LogPrint (eLogWarning, "SSU2: Malformed RelayResponse rejection len=", len);
						relaySession->Done ();
						return;
					}
					signedLen = len - 2 - sigLen;
				}
				SignedData<192> s;
				s.Insert ((const uint8_t *)"RelayAgreementOK", 16); // prologue
				s.Insert (bob->GetIdentHash (), 32); // bhash
				s.Insert (buf + 2, signedLen); // nonce, timestamp, ver, csz and endpoint
				if (!s.Verify (signer, buf + 2 + signedLen))
				{
					LogPrint (eLogWarning, "SSU2: RelayResponse signature verification failed");
					relaySession->Done ();
					return;
				}
				if (code == eSSU2RelayResponseCodeAccept)
				{
					uint8_t csz = buf[11];
					if (relaySession->m_State == eSSU2SessionStateIntroduced) // HolePunch not received yet
					{
						// Validate Charlie's signed endpoint before changing the
						// target or minting a token (Java receiveRelayResponse
						// rejects invalid, too-close, blocklisted and Bob-IP
						// endpoints).
						boost::asio::ip::udp::endpoint endpoint;
						const auto targetAddress = relaySession->GetAddress ();
						if (!ExtractEndpoint (buf + 12, csz, endpoint))
						{
							LogPrint (eLogWarning, "SSU2: RelayResponse can't extract endpoint");
							relaySession->Done ();
							return;
						}
						const bool familyMatches = !targetAddress || targetAddress->IsV4 () == targetAddress->IsV6 ()
							|| endpoint.address ().is_v4 () == targetAddress->IsV4 ();
						if (!familyMatches || !IsValidPeerTestEndpoint (endpoint)
							|| !m_Server.IsSupported (endpoint.address ())
							|| endpoint.address () == GetRemoteEndpoint ().address ())
						{
							LogPrint (eLogWarning, "SSU2: RelayResponse invalid endpoint ", endpoint, " from Charlie");
							relaySession->Done ();
							return;
						}
						else
						{
							relaySession->SetRemoteEndpoint (endpoint);
							// update token, it follows the signature
							uint64_t token;
							memcpy (&token, buf + 2 + signedLen + sigLen, 8);
							m_Server.UpdateOutgoingToken (endpoint, token,
								static_cast<uint32_t> (
									i2p::util::GetSecondsSinceEpoch () + SSU2_TOKEN_EXPIRATION_TIMEOUT));
							// connect to Charlie, HolePunch will be ignored
							relaySession->ConnectAfterIntroduction ();
						}
					}
				}
				else
				{
					LogPrint (eLogInfo, "SSU2: RelayResponse status code=", code, " nonce=", nonce);
					relaySession->Done ();
				}
			}
		}
		else
			LogPrint (eLogDebug, "SSU2: RelayResponse unknown nonce ", nonce);
	}

	void SSU2Session::ReplyToPeerTest (uint32_t nonce, const i2p::data::IdentHash & alice,
		std::span<const uint8_t> newSignedData, std::span<const uint8_t> original)
	{
		if (newSignedData.size () < 10) return;
		const size_t asz = newSignedData[9];
		if ((asz != 6 && asz != 18) || newSignedData.size () < asz + 10) return;
		// send response (msg 3) back and msg 5 if accepted
		SSU2PeerTestCode code = eSSU2PeerTestCodeAccept;
		auto r = i2p::data::netdb.FindRouter (alice); // find Alice
		if (r)
		{
			size_t signatureLen = r->GetIdentity ()->GetSignatureLen ();
			if (original.size () == signatureLen)
			{
				SignedData<128> s;
				s.Insert ((const uint8_t *)"PeerTestValidate", 16); // prologue
				s.Insert (GetRemoteIdentity ()->GetIdentHash (), 32); // bhash
				s.Insert (newSignedData.data (), asz + 10); // signed data
				if (s.Verify (r->GetIdentity (), original.data ()))
				{
					// Never open a test toward Alice when her router hash is
					// excluded by the operator (reason 69, the existing
					// "Alice is banned" code).
					if (i2p::data::IsRouterBanned (r->GetIdentHash ())
						|| i2p::data::IsOperatorBlockedRouter (r->GetIdentHash ()))
					{
						LogPrint (eLogInfo, "SSU2: PeerTest msg 2 Alice is banned or operator-blocked");
						code = eSSU2PeerTestCodeCharlieAliceIsBanned;
					}
					else if (IsSSU2PeerTestFamilyAvailable (m_Server.FindSession (r->GetIdentHash ()), asz == 6))
					{
						boost::asio::ip::udp::endpoint ep;
						std::shared_ptr<const i2p::data::RouterInfo::Address> addr;
						const bool endpointValid
							= ExtractEndpoint (newSignedData.data () + 10, asz, ep) && IsValidPeerTestEndpoint (ep);
						if (endpointValid)
						{
							const auto aliceAddress = ep.address ();
							addr = r->SelectAddress (
								aliceAddress.is_v4 () ? i2p::data::RouterInfo::eSSU2V4
													  : i2p::data::RouterInfo::eSSU2V6,
								&aliceAddress);
						}
						const bool supported = endpointValid && m_Server.IsSupported (ep.address ());
						// This endpoint is where Charlie will send msg 5, so
						// it must be routable, supported and not blocked.
						if (AllowSSU2PeerTestTarget (
								endpointValid, supported, endpointValid && i2p::data::IsBlockedAddress (ep.address ()))
							&& addr && i2p::context.GetRouterInfo ().IsSSU2PeerTesting (ep.address ().is_v4 ()))
						{
							if (!m_Server.IsConnectedRecently (ep)) // no alive hole punch
							{
								if (!m_Server.IsPeerTestSessionAdmissionAllowed ())
								{
									LogPrint (eLogWarning,
										"SSU2: Too many PeerTest sessions, refusing msg 2 for nonce ", nonce);
									code = eSSU2PeerTestCodeCharlieLimitExceeded;
								}
								else
								{
									// send msg 5 to Alice
									auto session = std::make_shared<SSU2PeerTestSession> (
										m_Server, 0, htobe64 (((uint64_t)nonce << 32) | nonce));
									session->SetRemoteEndpoint (ep); // might be different
									if (m_Server.AddSession (session))
										session->SendPeerTest (5, newSignedData.data (), newSignedData.size (), addr);
									else
									{
										LogPrint (
											eLogWarning, "SSU2: Could not register PeerTest session for nonce ", nonce);
										code = eSSU2PeerTestCodeCharlieLimitExceeded;
									}
								}
							}
							else
								code = eSSU2PeerTestCodeCharlieAliceIsAlreadyConnected;
						}
						else
							code = eSSU2PeerTestCodeCharlieUnsupportedAddress;
					}
					else
						code = eSSU2PeerTestCodeCharlieAliceIsAlreadyConnected;
				}
				else
					code = eSSU2PeerTestCodeCharlieSignatureFailure;
			}
			else // malformed message
				code = eSSU2PeerTestCodeCharlieReasonUnspecified;
		}
		else
			code = eSSU2PeerTestCodeCharlieAliceIsUnknown;
		// send msg 3 back to Bob
		auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
		packet->payloadSize = CreatePeerTestBlock (
			packet->payload, m_MaxPayloadSize, 3, code, nullptr, newSignedData.data (), newSignedData.size ());
		if (!packet->payloadSize) return;
		packet->payloadSize
			+= CreatePaddingBlock (packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
		uint32_t packetNum = 0;
		if (SendData (packet->payload, packet->payloadSize, 0, &packetNum))
		{
			packet->sendTime = i2p::util::GetMillisecondsSinceEpoch ();
			m_SentPackets.emplace (packetNum, packet);
		}
	}

	SSU2PeerTestCode VerifySSU2PeerTestMsg1 (uint8_t messageType,
		const std::shared_ptr<const i2p::data::IdentityEx> & alice, const i2p::data::IdentHash & bob,
		std::span<const uint8_t> signedData, uint64_t now)
	{
		if (messageType != 1) return eSSU2PeerTestCodeBobSignatureFailure;
		if (!alice) return eSSU2PeerTestCodeBobReasonUnspecified;
		if (!signedData.data () || signedData.size () < 10) return eSSU2PeerTestCodeBobSignatureFailure;
		const size_t asz = signedData[9];
		if (asz != 6 && asz != 18) return eSSU2PeerTestCodeBobSignatureFailure;
		const size_t fieldsLen = 10 + asz;
		const size_t sigLen = alice->GetSignatureLen ();
		if (sigLen == 0 || signedData.size () != fieldsLen + sigLen) return eSSU2PeerTestCodeBobSignatureFailure;
		std::array<uint8_t, 32 + 10 + 18> payload { };
		memcpy (payload.data (), bob.data (), bob.len);
		memcpy (payload.data () + 32, signedData.data (), fieldsLen);
		const auto & aliceHash = alice->GetIdentHash ();
		const auto input = i2p::data::SSU2SignatureInput::Decode (i2p::data::SSU2SignatureInput::Purpose::AliceTest,
			{ payload.data (), 32 + fieldsLen }, { aliceHash.data (), aliceHash.len }, now);
		if (!input) return eSSU2PeerTestCodeBobSignatureFailure;
		if (!alice->Verify (input->Body ().data (), input->Body ().size (), signedData.data () + fieldsLen))
			return eSSU2PeerTestCodeBobSignatureFailure;
		return eSSU2PeerTestCodeAccept;
	}

	void SSU2Session::HandlePeerTest (
		const uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint * /* sender */)
	{
		// msgs 1-4. Layout: msg, code, flag [, 32-byte hash for 2/4],
		// ver, nonce, timestamp, asz, endpoint[, signature].
		// PeerTest blocks in this session type are data-phase only and are
		// forwarded to a third router. Never process them before the peer is
		// authenticated, and never dereference a missing identity.
		auto remoteIdentity = GetRemoteIdentity ();
		if (!IsSSU2EstablishedPayloadContext (m_State.load (), remoteIdentity != nullptr))
		{
			LogPrint (eLogWarning, "SSU2: PeerTest ignored in state ", (int)m_State.load ());
			return;
		}
		if (len < 3)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest block is too short ", len);
			return;
		}
		uint8_t msg = buf[0];
		if (msg < 1 || msg > 4)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest unexpected msg num ", (int)msg);
			return;
		}
		size_t offset = 3; // points to signed data
		if (msg == 2 || msg == 4) offset += 32; // hash is presented for msg 2 and 4 only
		if (len < offset + 10)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest block is too short for signed data ", len);
			return;
		}
		// PeerTest always sends version 2 (Java PacketBuilder2), but a peer
		// that negotiated a post-quantum session may advertise 3 or 4 here.
		if (!IsSSU2OutOfSessionVersionAccepted (buf[offset]))
		{
			LogPrint (eLogWarning, "SSU2: PeerTest has wrong version ", (int)buf[offset]);
			return;
		}
		uint8_t asz = buf[offset + 9];
		if (asz != 0 && asz != 6 && asz != 18)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest invalid endpoint size ", (int)asz);
			return;
		}
		if (len < offset + 10 + (size_t)asz)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest endpoint is truncated");
			return;
		}
		// PeerTestManager rejects a signed timestamp outside +/-2 minutes on
		// every message, before any state change or forwarding.
		const int64_t peerTestSkew = static_cast<int64_t> (bufbe32toh (buf + offset + 5))
			- static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch ());
		if (peerTestSkew > SSU2_RELAY_MAX_SKEW || peerTestSkew < -SSU2_RELAY_MAX_SKEW)
		{
			LogPrint (eLogWarning, "SSU2: PeerTest timestamp skew ", peerTestSkew, " seconds");
			return;
		}
		if (msg == 1)
		{
			boost::asio::ip::udp::endpoint testEndpoint;
			if (!ExtractEndpoint (buf + offset + 10, asz, testEndpoint) || !IsValidPeerTestEndpoint (testEndpoint)
				|| !SamePeerTestAddress (testEndpoint.address (), m_RemoteEndpoint.address ()))
			{
				LogPrint (eLogWarning, "SSU2: PeerTest msg 1 target does not match the authenticated source");
				return;
			}
		}
		if (msg == 1 || msg == 2)
		{
			if (buf[1] != 0)
			{
				LogPrint (eLogWarning, "SSU2: PeerTest msg ", (int)msg, " has non-zero status ", (int)buf[1]);
				return;
			}
			if (asz != 6 && asz != 18)
			{
				LogPrint (eLogWarning, "SSU2: PeerTest msg ", (int)msg, " has no test address");
				return;
			}
			// Java PeerTestManager admits 12 PeerTest msgs 1/2 per source
			// prefix (IPv4 /32, IPv6 /64) per 10 minutes. Charge it after the
			// fixed-field validation so malformed packets cannot exhaust the
			// budget of a legitimate peer.
			if (!m_Server.AllowPeerTestMessage (
					m_RemoteEndpoint.address (), static_cast<uint64_t> (i2p::util::GetSecondsSinceEpoch ())))
			{
				LogPrint (
					eLogWarning, "SSU2: PeerTest msg ", (int)msg, " rate limit for ", m_RemoteEndpoint.address ());
				return;
			}
		}
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		uint32_t nonce = bufbe32toh (buf + offset + 1);
		// Bob rejects a msg 1 with a msg 4 code and Alice's signed data
		// echoed back. Never evict another pending test to make room.
		auto sendPeerTest4Error = [this, ts, buf, len, offset] (SSU2PeerTestCode code)
		{
			auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
			uint8_t zeroHash[32] = { 0 };
			packet->payloadSize = CreatePeerTestBlock (
				packet->payload, m_MaxPayloadSize, 4, code, zeroHash, buf + offset, len - offset);
			if (!packet->payloadSize)
			{
				LogPrint (eLogError, "SSU2: PeerTest 4 error block does not fit");
				return;
			}
			packet->payloadSize
				+= CreatePaddingBlock (packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
			uint32_t packetNum = 0;
			if (SendData (packet->payload, packet->payloadSize, 0, &packetNum))
			{
				packet->sendTime = ts;
				m_SentPackets.emplace (packetNum, packet);
			}
		};
		switch (msg) // msg
		{
		case 1: // Bob from Alice
		{
			// Verify Alice's signed transcript before selecting a Charlie or
			// allocating Bob-side test state. Use the authenticated session
			// identity so no netDb or disk lookup is needed here.
			const auto localIdentity = i2p::context.GetIdentity ();
			const i2p::data::IdentHash bobHash
				= localIdentity ? localIdentity->GetIdentHash () : i2p::data::IdentHash { };
			const auto verification = VerifySSU2PeerTestMsg1 (
				msg, remoteIdentity, bobHash, { buf + offset, len - offset }, i2p::util::GetSecondsSinceEpoch ());
			if (verification != eSSU2PeerTestCodeAccept)
			{
				if (verification == eSSU2PeerTestCodeBobSignatureFailure)
					LogPrint (eLogWarning, "SSU2: Peer test 1 signature verification failed");
				else
					LogPrint (eLogWarning, "SSU2: Peer test 1 rejected without Alice identity");
				sendPeerTest4Error (verification);
				return;
			}
			auto session = m_Server.GetRandomPeerTestSession (
				static_cast<i2p::data::RouterInfo::CompatibleTransports> (
					(asz == 6) ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6),
				GetRemoteIdentity ()->GetIdentHash ());
			if (session) // session with Charlie
			{
				const auto admission = m_Server.AddPeerTest (nonce, shared_from_this (), session, ts / 1000);
				if (admission == SSU2PeerTestAdmission::Duplicate)
					LogPrint (eLogInfo, "SSU2: Peer test 1 nonce ", nonce, " already exists. Ignored");
				else if (admission == SSU2PeerTestAdmission::LimitExceeded)
				{
					LogPrint (eLogInfo, "SSU2: Too many pending peer tests, rejecting nonce ", nonce);
					sendPeerTest4Error (eSSU2PeerTestCodeBobLimitExceeded);
				}
				else
				{
					auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
					// Alice's RouterInfo is optional for forwarding. Use only
					// an already resident buffer: no disk I/O on the SSU2
					// service thread.
					auto r = i2p::data::netdb.FindRouter (GetRemoteIdentity ()->GetIdentHash ());
					if (r && !r->GetSharedBuffer ()) r = nullptr;
					size_t riMaxLen = (len + 32 < m_MaxPayloadSize) ? m_MaxPayloadSize - len - 32 : 0;
					packet->payloadSize = r ? CreateRouterInfoBlock (packet->payload, riMaxLen, r) : 0;
					if (!packet->payloadSize && r) session->SendFragmentedMessage (CreateDatabaseStoreMsg (r));
					if (packet->payloadSize + len + 48 > m_MaxPayloadSize)
					{
						// doesn't fit one message, send RouterInfo in separate message
						uint32_t packetNum = 0;
						if (session->SendData (
								packet->payload, packet->payloadSize, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED, &packetNum))
						{
							packet->sendTime = ts;
							session->m_SentPackets.emplace (packetNum, packet);
						}
						packet = m_Server.GetSentPacketsPool ().AcquireShared (); // new packet
					}
					// PeerTest to Charlie
					const size_t peerTestSize = CreatePeerTestBlock (packet->payload + packet->payloadSize,
						m_MaxPayloadSize - packet->payloadSize, 2, eSSU2PeerTestCodeAccept,
						GetRemoteIdentity ()->GetIdentHash (), buf + offset, len - offset);
					if (!peerTestSize)
					{
						LogPrint (eLogWarning, "SSU2: PeerTest 2 block does not fit in the data packet");
						break;
					}
					packet->payloadSize += peerTestSize;
					packet->payloadSize += CreatePaddingBlock (
						packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
					uint32_t packetNum = 0;
					if (session->SendData (
							packet->payload, packet->payloadSize, SSU2_FLAG_IMMEDIATE_ACK_REQUESTED, &packetNum))
					{
						packet->sendTime = ts;
						session->m_SentPackets.emplace (packetNum, packet);
					}
				}
			}
			else
			{
				// Charlie not found, send error back to Alice
				sendPeerTest4Error (eSSU2PeerTestCodeBobNoCharlieAvailable);
			}
			break;
		}
		case 2: // Charlie from Bob
		{
			// Bob (the authenticated session peer) must not be banned or
			// operator-blocked before Charlie signs anything on his behalf.
			auto bob = GetRemoteIdentity ();
			if (!bob)
			{
				LogPrint (eLogWarning, "SSU2: PeerTest msg 2 without a peer identity ignored");
				return;
			}
			if (i2p::data::IsRouterBanned (bob->GetIdentHash ())
				|| i2p::data::IsOperatorBlockedRouter (bob->GetIdentHash ()))
			{
				LogPrint (eLogWarning, "SSU2: PeerTest msg 2 from banned or operator-blocked Bob ignored");
				return;
			}
			// Keep Alice's public signature separate from the
			// signed fields. Her key type may differ from ours.
			const size_t length = 10 + static_cast<size_t> (asz);
			const auto tail = offset + length;
			if (len - tail > 512) return;
			SignControl (Purpose::CharlieTest, buf + 3, { buf + offset, length },
				[nonce, alice = i2p::data::IdentHash (buf + 3),
					original = std::vector<uint8_t> (buf + tail, buf + len)] (SSU2Session & self,
					std::span<const uint8_t> fields) { self.ReplyToPeerTest (nonce, alice, fields, original); });
			break;
		}
		case 3: // Bob from Charlie
		{
			auto aliceSession = m_Server.GetPeerTest (nonce, *this);
			if (aliceSession && aliceSession->IsEstablished ())
			{
				auto packet = m_Server.GetSentPacketsPool ().AcquireShared ();
				// Charlie's RouterInfo
				auto r = i2p::data::netdb.FindRouter (GetRemoteIdentity ()->GetIdentHash ());
				if (r && (r->IsUnreachable () || !i2p::data::netdb.PopulateRouterInfoBuffer (r))) r = nullptr;
				size_t riMaxLen = (len + 32 < m_MaxPayloadSize) ? m_MaxPayloadSize - len - 32 : 0;
				packet->payloadSize = r ? CreateRouterInfoBlock (packet->payload, riMaxLen, r) : 0;
				if (!packet->payloadSize && r) aliceSession->SendFragmentedMessage (CreateDatabaseStoreMsg (r));
				if (packet->payloadSize + len + 16 > m_MaxPayloadSize)
				{
					// doesn't fit one message, send RouterInfo in separate message
					uint32_t packetNum = 0;
					if (aliceSession->SendData (packet->payload, packet->payloadSize, 0, &packetNum))
					{
						packet->sendTime = ts;
						aliceSession->m_SentPackets.emplace (packetNum, packet);
					}
					packet = m_Server.GetSentPacketsPool ().AcquireShared ();
				}
				// PeerTest to Alice. Pass the remaining capacity, not the full
				// packet size, or a RouterInfo + fixed fields can overrun it.
				const size_t peerTestSize = CreatePeerTestBlock (packet->payload + packet->payloadSize,
					m_MaxPayloadSize - packet->payloadSize, 4, (SSU2PeerTestCode)buf[1],
					GetRemoteIdentity ()->GetIdentHash (), buf + offset, len - offset);
				if (!peerTestSize)
				{
					LogPrint (eLogWarning, "SSU2: PeerTest 4 does not fit in the data packet");
					return;
				}
				packet->payloadSize += peerTestSize;
				if (packet->payloadSize < m_MaxPayloadSize)
					packet->payloadSize += CreatePaddingBlock (
						packet->payload + packet->payloadSize, m_MaxPayloadSize - packet->payloadSize);
				uint32_t packetNum = 0;
				if (aliceSession->SendData (packet->payload, packet->payloadSize, 0, &packetNum))
				{
					packet->sendTime = ts;
					aliceSession->m_SentPackets.emplace (packetNum, packet);
				}
			}
			else
				LogPrint (eLogDebug, "SSU2: Unknown peer test 3 nonce ", nonce);
			break;
		}
		case 4: // Alice from Bob
		{
			auto session = m_Server.GetRequestedPeerTest (nonce, *this);
			if (session)
			{
				if (buf[1] == eSSU2PeerTestCodeAccept)
				{
					if (asz != 6 && asz != 18)
					{
						LogPrint (eLogWarning, "SSU2: Peer test 4 accept has no valid endpoint");
						session->Done ();
						return;
					}
					// Bob and Charlie must both be usable before Alice spends
					// any state or sends msg 6.
					auto bobIdentity = GetRemoteIdentity ();
					const i2p::data::IdentHash charlieHash (buf + 3);
					const auto & bobHash = bobIdentity->GetIdentHash ();
					if (i2p::data::IsRouterBanned (bobHash) || i2p::data::IsOperatorBlockedRouter (bobHash)
						|| i2p::data::IsRouterBanned (charlieHash) || i2p::data::IsOperatorBlockedRouter (charlieHash))
					{
						LogPrint (eLogInfo, "SSU2: Peer test 4 from banned or operator-blocked router ignored");
						session->Done ();
						return;
					}
					auto r = i2p::data::netdb.FindRouter (buf + 3); // find Charlie
					if (r && len >= offset + 10)
					{
						if (len < offset + asz + 10 + r->GetIdentity ()->GetSignatureLen ())
						{
							LogPrint (eLogWarning, "Malformed PeerTest 4 len=", len);
							session->Done ();
							return;
						}
						SignedData<128> s;
						s.Insert ((const uint8_t *)"PeerTestValidate", 16); // prologue
						s.Insert (GetRemoteIdentity ()->GetIdentHash (), 32); // bhash
						s.Insert (i2p::context.GetIdentity ()->GetIdentHash (), 32); // ahash
						s.Insert (buf + offset, asz + 10); // ver, nonce, ts, asz, Alice's endpoint
						if (s.Verify (r->GetIdentity (), buf + offset + asz + 10))
						{
							// Testing is published only for a signature-verified
							// msg 4 and cleared on every exit path below.
							if (GetRouterStatus () == eRouterStatusUnknown) SetTestingState (true);
							[[maybe_unused]] modern::ScopeExit clearTesting ([this] () { SetTestingState (false); });
							session->SetRemoteIdentity (r->GetIdentity ());
							// m_Address identifies this session's peer; fall back to
							// the UDP endpoint family if an older/testing session
							// has no RouterInfo-derived address yet.
							bool v4 = m_Address ? m_Address->IsV4 () : m_RemoteEndpoint.address ().is_v4 ();
							auto addr = r->GetSSU2Address (v4);
							if (addr && addr->IsPeerTesting ())
							{
								if (session->GetMsgNumReceived () >= 5)
								{
									// msg 5 already received and we know remote endpoint
									if (session->GetMsgNumReceived () == 5)
									{
										const auto charlieEndpoint = session->GetRemoteEndpoint ();
										if (!AllowSSU2PeerTestTarget (IsValidPeerTestEndpoint (charlieEndpoint),
												m_Server.IsSupported (charlieEndpoint.address ()),
												i2p::data::IsBlockedAddress (charlieEndpoint.address ())))
										{
											LogPrint (eLogWarning, "SSU2: PeerTest 4 Charlie endpoint ",
												charlieEndpoint, " is not acceptable");
											session->Done ();
											return;
										}
										if (!session->IsConnectedRecently () && !m_Server.IsForcedFirewalled (v4))
											SetRouterStatus (eRouterStatusOK);
										session->SetCharlieEndpoint (charlieEndpoint);
										// send msg 6 immediately
										session->SendPeerTest (6, buf + offset, len - offset, addr);
									}
									else
										LogPrint (eLogWarning, "SSU2: PeerTest 4 received, but msg ",
											session->GetMsgNumReceived (), " already received");
								}
								else
								{
									session->SetAddress (addr);
									if (GetTestingState ())
									{
										// schedule msg 6 with delay
										if (!addr->host.is_unspecified () && addr->port)
										{
											const boost::asio::ip::udp::endpoint charlieEndpoint (
												addr->host, static_cast<uint16_t> (addr->port));
											if (!AllowSSU2PeerTestTarget (IsValidPeerTestEndpoint (charlieEndpoint),
													m_Server.IsSupported (charlieEndpoint.address ()),
													i2p::data::IsBlockedAddress (charlieEndpoint.address ())))
											{
												LogPrint (eLogWarning, "SSU2: PeerTest 4 target ", charlieEndpoint,
													" is not acceptable");
												session->Done ();
												return;
											}
											session->SetRemoteEndpoint (charlieEndpoint);
											session->SetCharlieEndpoint (charlieEndpoint);
											session->SendPeerTest (6, buf + offset, len - offset, addr, true);
										}
										SetTestingState (false);
										if (i2p::context.GetError () == eRouterErrorFullConeNAT
											&& !m_Server.IsForcedFirewalled (v4))
											SetRouterStatus (eRouterStatusOK);
										else if (GetRouterStatus () != eRouterStatusFirewalled
											&& addr->IsPeerTesting ())
										{
											SetRouterStatus (eRouterStatusFirewalled);
											session->SetStatusChanged ();
											if (v4)
												m_Server.RescheduleIntroducersUpdateTimer ();
											else
												m_Server.RescheduleIntroducersUpdateTimerV6 ();
										}
									}
								}
								LogPrint (eLogDebug, "SSU2: Peer test 4 received from ",
									i2p::data::GetIdentHashAbbreviation (GetRemoteIdentity ()->GetIdentHash ()),
									" with information about ",
									i2p::data::GetIdentHashAbbreviation (i2p::data::IdentHash (buf + 3)));
							}
							else
							{
								LogPrint (eLogWarning, "SSU2: Peer test 4 address not found or not supported");
								session->Done ();
							}
						}
						else
						{
							LogPrint (eLogWarning, "SSU2: Peer test 4 signature verification failed");
							session->Done ();
						}
					}
					else
					{
						LogPrint (eLogWarning, "SSU2: Peer test 4 router not found");
						session->Done ();
					}
				}
				else
				{
					LogPrint (eLogInfo, "SSU2: Peer test 4 error code ", (int)buf[1], " from ",
						i2p::data::GetIdentHashAbbreviation (
							buf[1] < 64 ? GetRemoteIdentity ()->GetIdentHash () : i2p::data::IdentHash (buf + 3)));
					if (GetTestingState () && GetRouterStatus () != eRouterStatusFirewalled)
						SetRouterStatus (eRouterStatusUnknown);
					session->Done ();
				}
			}
			else
				LogPrint (eLogDebug, "SSU2: Unknown peer test 4 nonce ", nonce);
			break;
		}
		default: LogPrint (eLogWarning, "SSU2: PeerTest unexpected msg num ", (int)buf[0]);
		}
	}

	void SSU2Session::HandleI2NPMsg (std::shared_ptr<I2NPMessage> && msg)
	{
		if (!msg || !msg->HasHeader ()) return;
		// I2NP injection is a data-phase operation. Fragment reassembly calls
		// this too, so guard here as well as in HandlePayload and never queue
		// messages for an unauthenticated session.
		if (!IsSSU2EstablishedPayloadContext (m_State.load (), GetRemoteIdentity () != nullptr))
		{
			LogPrint (eLogWarning, "SSU2: I2NP message ignored in state ", (int)m_State.load ());
			return;
		}
		uint32_t msgID = msg->GetMsgID ();
		// m_LastActivityTimestamp is updated in ProcessData before
		if (!msg->IsExpired (GetLastActivityTimestamp () * 1000LL)) // to milliseconds
		{
			// Bound the duplicate-detection cache between CleanUp() runs; a peer
			// that sends many unique messages must not grow it without limit.
			if (m_ReceivedI2NPMsgIDs.size () >= SSU2_MAX_NUM_RECEIVED_I2NP_MSGIDS) m_ReceivedI2NPMsgIDs.clear ();
			if (m_ReceivedI2NPMsgIDs.emplace (msgID, (uint32_t)GetLastActivityTimestamp ()).second)
			{
				if (IsEstablished () && !RetiredByBan () && NeedsNetDbPeer (msg->GetTypeID ()))
				{
					msg->immediateTransport = weak_from_this ();
					msg->directPeer = GetRemoteIdentity ();
				}
				if (msg->GetTypeID () == eI2NPShortTunnelBuild || msg->GetTypeID () == eI2NPVariableTunnelBuild)
					msg->buildSender = GetRemoteIdentity ();
				m_Handler.PutNextMessage (std::move (msg));
			}
			else
				LogPrint (eLogDebug, "SSU2: Message ", msgID, " already received");
		}
		else
			LogPrint (eLogDebug, "SSU2: Message ", msgID, " expired");
	}

	bool SSU2Session::ExtractEndpoint (const uint8_t * buf, size_t size, boost::asio::ip::udp::endpoint & ep)
	{
		if (size < 2) return false;
		int port = bufbe16toh (buf);
		if (size == 6)
		{
			boost::asio::ip::address_v4::bytes_type bytes;
			memcpy (bytes.data (), buf + 2, 4);
			ep = boost::asio::ip::udp::endpoint (boost::asio::ip::address_v4 (bytes), static_cast<uint16_t> (port));
		}
		else if (size == 18)
		{
			boost::asio::ip::address_v6::bytes_type bytes;
			memcpy (bytes.data (), buf + 2, 16);
			ep = boost::asio::ip::udp::endpoint (boost::asio::ip::address_v6 (bytes), static_cast<uint16_t> (port));
		}
		else
		{
			LogPrint (eLogWarning, "SSU2: Address size ", int (size), " is not supported");
			return false;
		}
		return true;
	}

	size_t SSU2Session::CreateEndpoint (uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & ep)
	{
		if (len < 6) return 0;
		htobe16buf (buf, ep.port ());
		size_t size = 0;
		if (ep.address ().is_v4 ())
		{
			memcpy (buf + 2, ep.address ().to_v4 ().to_bytes ().data (), 4);
			size = 6;
		}
		else if (ep.address ().is_v6 ())
		{
			if (len < 18) return 0;
			memcpy (buf + 2, ep.address ().to_v6 ().to_bytes ().data (), 16);
			size = 18;
		}
		else
		{
			LogPrint (eLogWarning, "SSU2: Wrong address type ", i2p::util::net::FormatAddress (ep.address ()));
			return 0;
		}
		return size;
	}

	std::shared_ptr<const i2p::data::RouterInfo::Address> SSU2Session::FindLocalAddress () const
	{
		if (m_Address)
			return i2p::context.GetRouterInfo ().GetSSU2Address (m_Address->IsV4 ());
		else if (!m_RemoteEndpoint.address ().is_unspecified ())
			return i2p::context.GetRouterInfo ().GetSSU2Address (m_RemoteEndpoint.address ().is_v4 ());
		return nullptr;
	}

	void SSU2Session::AdjustMaxPayloadSize (size_t maxMtu)
	{
		auto addr = FindLocalAddress ();
		if (addr && addr->ssu)
		{
			int mtu = addr->ssu->mtu;
			if (!mtu) mtu = static_cast<int> (SSU2_MAX_PACKET_SIZE);
			if (mtu > (int)maxMtu) mtu = static_cast<int> (maxMtu);
			if (m_Address && m_Address->ssu && m_Address->ssu->mtu && (!mtu || m_Address->ssu->mtu < mtu))
				mtu = m_Address->ssu->mtu;
			if (mtu)
			{
				if (mtu > (int)SSU2_MAX_PACKET_SIZE) mtu = SSU2_MAX_PACKET_SIZE;
				// Keep the effective IPv6 MTU at or below 1488 bytes: the IPv6
				// header plus UDP header leaves no room above that inside a
				// 1500-byte path MTU, and Java PeerState2 uses the same cap.
				// The 1280 byte SSU2 floor still applies.
				if (addr->IsV6 () && mtu > SSU2_MAX_IPV6_MTU) mtu = SSU2_MAX_IPV6_MTU;
				if (mtu < (int)SSU2_MIN_PACKET_SIZE) mtu = SSU2_MIN_PACKET_SIZE;
				m_MaxPayloadSize = mtu - (addr->IsV6 () ? IPV6_HEADER_SIZE : IPV4_HEADER_SIZE) - UDP_HEADER_SIZE - 32;
				LogPrint (eLogDebug, "SSU2: Session MTU=", mtu, ", max payload size=", m_MaxPayloadSize);
			}
		}
	}

	RouterStatus SSU2Session::GetRouterStatus () const
	{
		if (m_Address)
		{
			if (m_Address->IsV4 ()) return i2p::context.GetStatus ();
			if (m_Address->IsV6 ()) return i2p::context.GetStatusV6 ();
		}
		return eRouterStatusUnknown;
	}

	void SSU2Session::SetRouterStatus (RouterStatus status) const
	{
		if (m_Address)
		{
			if (m_Address->IsV4 ())
				i2p::context.SetStatus (status);
			else if (m_Address->IsV6 ())
				i2p::context.SetStatusV6 (status);
		}
	}

	bool SSU2Session::GetTestingState () const
	{
		if (m_Address)
		{
			if (m_Address->IsV4 ()) return i2p::context.GetTesting ();
			if (m_Address->IsV6 ()) return i2p::context.GetTestingV6 ();
		}
		return false;
	}

	void SSU2Session::SetTestingState (bool testing) const
	{
		if (m_Address)
		{
			if (m_Address->IsV4 ())
				i2p::context.SetTesting (testing);
			else if (m_Address->IsV6 ())
				i2p::context.SetTestingV6 (testing);
		}
		if (!testing) m_Server.AdjustTimeOffset (0, nullptr); // reset time offset when testing is over
	}

	size_t SSU2Session::CreateAddressBlock (uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & ep)
	{
		if (len < 9 || !ep.port () || ep.address ().is_unspecified ()) return 0;
		buf[0] = eSSU2BlkAddress;
		size_t size = CreateEndpoint (buf + 3, len - 3, ep);
		if (!size) return 0;
		htobe16buf (buf + 1, static_cast<uint16_t> (size));
		return size + 3;
	}

	size_t SSU2Session::CreateRouterInfoBlock (
		uint8_t * buf, size_t len, std::shared_ptr<const i2p::data::RouterInfo> r)
	{
		if (!r || len < 5) return 0;
		return CreateRouterInfoBlock (buf, len, r->GetSharedBuffer ());
	}

	size_t SSU2Session::CreateRouterInfoBlock (
		uint8_t * buf, size_t len, std::shared_ptr<const i2p::data::RouterInfo::Buffer> riBuffer)
	{
		if (!riBuffer || len < 5) return 0;
		size_t size = riBuffer->GetBufferLen ();
		uint8_t flag = 0;
		if (size + 5 <= len)
		{
			memcpy (buf + 5, riBuffer->data (), size);
		}
		else
		{
			std::vector<uint8_t> compressed (len - 5);
			i2p::data::GzipDeflator deflator;
			deflator.SetCompressionLevel (9);
			size = deflator.Deflate (riBuffer->data (), riBuffer->GetBufferLen (), compressed.data (), compressed.size ());
			if (!size) return 0; // doesn't fit; leave the caller's buffer unchanged
			memcpy (buf + 5, compressed.data (), size);
			flag = SSU2_ROUTER_INFO_FLAG_GZIP;
		}
		buf[0] = eSSU2BlkRouterInfo;
		htobe16buf (buf + 1, static_cast<uint16_t> (size + 2)); // size
		buf[3] = flag;
		buf[4] = 1; // frag
		return size + 5;
	}

	// SSU2 ACK block. Walk backward from the highest accepted packet
	// through at most one receive window. Recompute the ranges for each
	// caller so a short piggyback ACK cannot truncate a later full ACK.
	size_t SSU2Session::CreateAckBlock (uint8_t * buf, size_t len) const
	{
		if (!buf || len < 8 || !m_ReceivedPackets[0]) return 0;
		const size_t last = std::min<size_t> (m_HighestReceivedPacketNum, m_ReceivedPackets.size () - 1);
		size_t distance = 1; // Ack Through accounts for bit 0
		auto countRun = [&] (bool received)
		{
			uint8_t count = 0;
			while (distance <= last && count < SSU2_MAX_NUM_ACNT && m_ReceivedPackets[distance] == received)
			{
				++distance;
				++count;
			}
			return count;
		};

		buf[0] = eSSU2BlkAck;
		htobe32buf (buf + 3, m_HighestReceivedPacketNum);
		buf[7] = countRun (true);
		size_t size = 8;
		for (int range = 0; range < SSU2_MAX_NUM_ACK_RANGES && distance <= last && size + 2 <= len; ++range)
		{
			// A run over 255 continues in a new pair with a zero
			// count for the opposite kind. Every pair consumes a bit.
			buf[size++] = countRun (false);
			buf[size++] = countRun (true);
		}
		htobe16buf (buf + 1, static_cast<uint16_t> (size - 3));
		return size;
	}

	size_t SSU2Session::CreatePaddingBlock (uint8_t * buf, size_t len, size_t minSize)
	{
		if (len < 3 || len < minSize) return 0;
		size_t paddingSize = m_Server.GetRng () () & 0x1F; // 0 - 31
		if (paddingSize + 3 > len)
			paddingSize = len - 3;
		else if (paddingSize + 3 < minSize)
			paddingSize = minSize - 3;
		buf[0] = eSSU2BlkPadding;
		htobe16buf (buf + 1, static_cast<uint16_t> (paddingSize));
		memset (buf + 3, 0, paddingSize);
		return paddingSize + 3;
	}

	size_t SSU2Session::CreateI2NPBlock (uint8_t * buf, size_t len, std::shared_ptr<I2NPMessage> && msg)
	{
		if (!msg || len < 3) return 0;
		msg->ToNTCP2 ();
		auto msgBuf = msg->GetNTCP2Header ();
		auto msgLen = msg->GetNTCP2Length ();
		// A truncated I2NP block is not a valid fragment. Callers must use
		// the fragmentation path when the message does not fit.
		if (msgLen + 3 > len) return 0;
		buf[0] = eSSU2BlkI2NPMessage;
		htobe16buf (buf + 1, static_cast<uint16_t> (msgLen)); // size
		memcpy (buf + 3, msgBuf, msgLen);
		return msgLen + 3;
	}

	size_t SSU2Session::CreateFirstFragmentBlock (uint8_t * buf, size_t len, std::shared_ptr<I2NPMessage> msg)
	{
		// 3 bytes block header plus a FIRSTFRAG data field. Java SSU2Payload
		// rejects data lengths <= 9, so require at least 10 data bytes.
		if (!msg || len < 13) return 0;
		msg->ToNTCP2 ();
		auto msgBuf = msg->GetNTCP2Header ();
		auto msgLen = msg->GetNTCP2Length ();
		if (msgLen + 3 <= len) return 0;
		msgLen = len - 3;
		buf[0] = eSSU2BlkFirstFragment;
		htobe16buf (buf + 1, static_cast<uint16_t> (msgLen)); // size
		memcpy (buf + 3, msgBuf, msgLen);
		msg->offset = (msgBuf - msg->buf) + msgLen;
		return msgLen + 3;
	}

	size_t SSU2Session::CreateFollowOnFragmentBlock (
		uint8_t * buf, size_t len, std::shared_ptr<I2NPMessage> msg, uint8_t & fragmentNum, uint32_t msgID)
	{
		// 3 bytes block header + frag/msgid + at least one byte of data. The
		// receiver rejects FOLLOWON data lengths <= 5.
		if (!msg || len < 9) return 0;
		if (fragmentNum >= SSU2_MAX_NUM_FRAGMENTS - 1) return 0; // next number would be rejected
		bool isLast = true;
		auto msgLen = msg->len - msg->offset;
		if (msgLen + 8 > len)
		{
			msgLen = len - 8;
			isLast = false;
		}
		if (!msgLen) return 0;
		buf[0] = eSSU2BlkFollowOnFragment;
		htobe16buf (buf + 1, static_cast<uint16_t> (msgLen + 5)); // size
		fragmentNum++;
		buf[3] = static_cast<uint8_t> (fragmentNum << 1);
		if (isLast) buf[3] |= 0x01;
		memcpy (buf + 4, &msgID, 4);
		memcpy (buf + 8, msg->buf + msg->offset, msgLen);
		msg->offset += msgLen;
		return msgLen + 8;
	}

	size_t SSU2Session::CreateRelayIntroBlock (
		uint8_t * buf, size_t len, const uint8_t * introData, size_t introDataLen)
	{
		if (len < 36 || (!introData && introDataLen)) return 0; // block header + flag + Alice hash
		auto remote = GetRemoteIdentity ();
		if (!remote) return 0;
		buf[0] = eSSU2BlkRelayIntro;
		size_t payloadSize = 1 /* flag */ + 32 /* Alice router hash */ + introDataLen;
		if (payloadSize + 3 > len) return 0;
		htobe16buf (buf + 1, static_cast<uint16_t> (payloadSize)); // size
		buf[3] = 0; // flag
		memcpy (buf + 4, remote->GetIdentHash ().data (), 32); // Alice router hash
		if (introDataLen) memcpy (buf + 36, introData, introDataLen);
		return payloadSize + 3;
	}

	size_t SSU2Session::CreatePeerTestBlock (uint8_t * buf, size_t len, uint8_t msg, SSU2PeerTestCode code,
		const uint8_t * routerHash, const uint8_t * signedData, size_t signedDataLen)
	{
		if (len < 6 || (!signedData && signedDataLen)) return 0; // block header + msg + code + flag
		buf[0] = eSSU2BlkPeerTest;
		size_t payloadSize = 3 /* msg, code, flag */ + signedDataLen;
		if (routerHash) payloadSize += 32; // router hash
		if (payloadSize + 3 > len) return 0;
		htobe16buf (buf + 1, static_cast<uint16_t> (payloadSize)); // size
		buf[3] = msg; // msg
		buf[4] = (uint8_t)code; // code
		buf[5] = 0; //flag
		size_t offset = 6;
		if (routerHash)
		{
			memcpy (buf + offset, routerHash, 32); // router hash
			offset += 32;
		}
		if (signedDataLen) memcpy (buf + offset, signedData, signedDataLen);
		return payloadSize + 3;
	}

	size_t SSU2Session::CreateTerminationBlock (uint8_t * buf, size_t len)
	{
		if (len < 12) return 0;
		buf[0] = eSSU2BlkTermination;
		htobe16buf (buf + 1, 9);
		// Java PacketBuilder2 uses the highest received packet (not merely
		// the contiguous receive point) here.
		htobe64buf (buf + 3, GetHighestReceivedPacketNum ());
		buf[11] = (uint8_t)m_TerminationReason;
		return 12;
	}

	std::shared_ptr<const i2p::data::RouterInfo> SSU2Session::ExtractRouterInfo (const uint8_t * buf, size_t size)
	{
		if (size < 2) return nullptr;
		// TODO: handle frag
		std::shared_ptr<const i2p::data::RouterInfo> ri;
		if (buf[0] & SSU2_ROUTER_INFO_FLAG_GZIP)
		{
			i2p::data::GzipInflator inflator;
			uint8_t uncompressed[i2p::data::MAX_RI_BUFFER_SIZE];
			size_t uncompressedSize = 0;
			if (inflator.InflateChecked (buf + 2, size - 2, uncompressed, sizeof (uncompressed), uncompressedSize)
				&& uncompressedSize)
				ri = std::make_shared<i2p::data::RouterInfo> (uncompressed, uncompressedSize);
			else
				LogPrint (eLogInfo, "SSU2: RouterInfo decompression failed ", uncompressedSize);
		}
		else if (size <= i2p::data::MAX_RI_BUFFER_SIZE + 2)
			ri = std::make_shared<i2p::data::RouterInfo> (buf + 2, size - 2);
		else
			LogPrint (eLogInfo, "SSU2: RouterInfo is too long ", size);
		return ri;
	}

	// Called only after authentication. A data retransmission uses a
	// fresh number. Slide past old gaps without acknowledging them and
	// reject both duplicates and packets older than the retained history.
	bool SSU2Session::UpdateReceivePacketNum (uint32_t packetNum)
	{
		if (packetNum > m_HighestReceivedPacketNum)
		{
			m_ReceivedPackets <<= packetNum - m_HighestReceivedPacketNum;
			m_HighestReceivedPacketNum = packetNum;
		}
		const size_t distance = m_HighestReceivedPacketNum - packetNum;
		if (distance >= m_ReceivedPackets.size () || m_ReceivedPackets[distance]) return false;
		m_ReceivedPackets[distance] = true;
		return true;
	}

	size_t SSU2Session::CreateRelayTagBlock (uint8_t * buf, size_t len) const
	{
		if (IsOutgoing () || !m_RelayTag || !buf || len < 7) return 0;
		buf[0] = eSSU2BlkRelayTag;
		htobe16buf (buf + 1, 4);
		htobe32buf (buf + 3, m_RelayTag);
		return 7;
	}

	void SSU2Session::SendQuickAck (bool includeRelayTag, bool recordActivity)
	{
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		size_t payloadSize = 0;
		// Periodic DateTime is inserted before padding in SendDataTo(),
		// matching Java PacketBuilder2.buildPacket() for every data packet.
		payloadSize += CreateAckBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		if (includeRelayTag)
			payloadSize += CreateRelayTagBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		if (payloadSize)
			payloadSize += CreatePaddingBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		else
			payloadSize += CreatePaddingBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize, 8);
		SendData (payload, payloadSize, 0, nullptr, nullptr, false, recordActivity);
	}

	bool SSU2Session::SendTermination ()
	{
		// The SSU2 spec recommends including an ACK block with Termination.
		// Java PacketBuilder2.buildSessionDestroyPacket() always does so and
		// adds a NewToken for the clean close reasons when the peer should
		// receive one.
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		// C++ IdleTimeout is Java REASON_TIMEOUT (2); C++ Timeout is Java
		// REASON_FRAME_TIMEOUT (14), which does not carry a NewToken.
		const bool tokenReason = m_TerminationReason == eSSU2TerminationReasonNormalClose
			|| m_TerminationReason == eSSU2TerminationReasonTerminationReceived
			|| m_TerminationReason == eSSU2TerminationReasonIdleTimeout;
		uint64_t token = 0;
		uint32_t tokenExpiry = 0;
		if (tokenReason && m_ShouldSendToken && m_MaxPayloadSize >= 12 + 15)
		{
			const auto tsMs = i2p::util::GetMillisecondsSinceEpoch ();
			const auto now = i2p::util::GetSecondsSinceEpoch ();
			auto existing = m_Server.m_IncomingTokens.find (m_RemoteEndpoint);
			if (existing != m_Server.m_IncomingTokens.end () && existing->second.first
				&& now + SSU2_TOKEN_EXPIRATION_THRESHOLD < existing->second.second)
			{
				token = existing->second.first;
				tokenExpiry = existing->second.second;
			}
			else
			{
				const auto fresh = m_Server.NewIncomingToken (m_RemoteEndpoint);
				if (fresh.first && SSU2Capacity::FreshReconnect (tsMs, fresh.second))
				{
					token = fresh.first;
					tokenExpiry = fresh.second;
				}
			}
		}
		const size_t reserved = 12 + (token ? 15 : 0);
		const size_t ackCapacity = m_MaxPayloadSize > reserved ? m_MaxPayloadSize - reserved : 0;
		size_t payloadSize = CreateAckBlock (payload, ackCapacity);
		if (token)
		{
			payload[payloadSize] = eSSU2BlkNewToken;
			htobe16buf (payload + payloadSize + 1, 12);
			htobe32buf (payload + payloadSize + 3, tokenExpiry - SSU2_TOKEN_EXPIRATION_THRESHOLD);
			memcpy (payload + payloadSize + 7, &token, 8);
			payloadSize += 15;
		}
		const size_t terminationSize = CreateTerminationBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		if (!terminationSize) return false;
		payloadSize += terminationSize;
		payloadSize += CreatePaddingBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		return SendData (payload, payloadSize);
	}

	void SSU2Session::SendPathResponse (const uint8_t * data, size_t len)
	{
		if (!IsEstablished () || !m_Address)
		{
			LogPrint (eLogWarning, "SSU2: PathResponse ignored outside an established data session");
			return;
		}
		if (len && !data) return;
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		size_t payloadSize = 0;
		// datetime block
		payload[0] = eSSU2BlkDateTime;
		htobe16buf (payload + 1, 4);
		htobe32buf (payload + 3, static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000));
		payloadSize += 7;
		// address block
		payloadSize += CreateAddressBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize, m_RemoteEndpoint);
		// path response
		if (payloadSize + len + 3 > m_MaxPayloadSize) // 3 bytes block header
		{
			LogPrint (eLogWarning, "SSU2: Incorrect data size for path response ", len);
			return;
		}
		payload[payloadSize] = eSSU2BlkPathResponse;
		htobe16buf (payload + payloadSize + 1, static_cast<uint16_t> (len));
		if (len) memcpy (payload + payloadSize + 3, data, len);
		payloadSize += len + 3;
		// ack block
		if (payloadSize < m_MaxPayloadSize)
			payloadSize += CreateAckBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		// padding
		if (payloadSize < m_MaxPayloadSize)
			payloadSize += CreatePaddingBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		SendData (payload, payloadSize);
	}

	void SSU2Session::SendPathChallenge (const boost::asio::ip::udp::endpoint & to)
	{
		if (m_PathChallenge) return; // one pending connection migration at a time
		const auto now = i2p::util::GetMillisecondsSinceEpoch ();
		auto state = std::make_unique<SSU2PathChallengeState> ();
		if (RAND_bytes ((uint8_t *)&state->challenge, 8) != 1)
		{
			LogPrint (eLogError, "SSU2: Can't generate PathChallenge value");
			return;
		}
		state->endpoint = to;
		state->startedTime = now;
		state->numSends = 1;
		state->nextSendTime = now + GetSSU2PathChallengeRetryDelay (state->numSends);
		state->previousWindowSize = m_WindowSize;
		state->previousMaxPayloadSize = m_MaxPayloadSize;

		AdjustMaxPayloadSize (SSU2_MIN_PACKET_SIZE); // reduce to minimum
		m_WindowSize = SSU2_MIN_WINDOW_SIZE; // reduce window to minimum
		if (!SendPathChallengePacket (*state))
		{
			// Do not leave a pending migration that was never sent.
			LogPrint (eLogWarning, "SSU2: Can't send PathChallenge to ", to);
			m_WindowSize = state->previousWindowSize;
			m_MaxPayloadSize = state->previousMaxPayloadSize;
			return;
		}
		m_PathChallenge = std::move (state);
	}

	bool SSU2Session::SendPathChallengePacket (const SSU2PathChallengeState & state)
	{
		uint8_t payload[SSU2_MAX_PACKET_SIZE];
		size_t payloadSize = 0;
		// datetime block
		payload[0] = eSSU2BlkDateTime;
		htobe16buf (payload + 1, 4);
		htobe32buf (payload + 3, static_cast<uint32_t> ((i2p::util::GetMillisecondsSinceEpoch () + 500) / 1000));
		payloadSize += 7;
		// address block with new address
		size_t addressSize = CreateAddressBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize, state.endpoint);
		if (!addressSize) return false;
		payloadSize += addressSize;
		// path challenge block, always 8 bytes, reused by every
		// retransmission
		if (payloadSize + 11 > m_MaxPayloadSize) return false;
		payload[payloadSize] = eSSU2BlkPathChallenge;
		htobe16buf (payload + payloadSize + 1, 8);
		htobuf64 (payload + payloadSize + 3, state.challenge);
		payloadSize += 11;
		// ack block
		if (payloadSize < m_MaxPayloadSize)
			payloadSize += CreateAckBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		// padding block
		if (payloadSize < m_MaxPayloadSize)
			payloadSize += CreatePaddingBlock (payload + payloadSize, m_MaxPayloadSize - payloadSize);
		// Send to the candidate endpoint without publishing it as the
		// session endpoint before the PathResponse proves reachability.
		return SendDataTo (state.endpoint, payload, payloadSize);
	}

	void SSU2Session::RetransmitPathChallenge (uint64_t now)
	{
		if (!m_PathChallenge) return;
		LogPrint (eLogInfo, "SSU2: Retransmitting PathChallenge to ", m_PathChallenge->endpoint, " (",
			m_PathChallenge->numSends + 1, " of ", SSU2_MAX_PATH_CHALLENGE_SENDS, ")");
		SendPathChallengePacket (*m_PathChallenge);
		m_PathChallenge->numSends++;
		m_PathChallenge->nextSendTime = now + GetSSU2PathChallengeRetryDelay (m_PathChallenge->numSends);
	}

	void SSU2Session::CancelPathChallenge (bool migrated)
	{
		if (!m_PathChallenge) return;
		if (migrated)
		{
			const auto endpoint = m_PathChallenge->endpoint;
			m_Server.RemoveIncomingToken (m_RemoteEndpoint);
			m_Server.m_OutgoingTokens.erase (m_RemoteEndpoint);
			SetRemoteEndpoint (endpoint);
			transports.PeerMigrated (shared_from_this (), endpoint.address ());
			// Start at the floor while retaining the new path
			// ceiling. ACKs for the old path cannot raise it.
			AdjustMaxPayloadSize ();
			m_PathMtu.Reset (m_MaxPayloadSize, endpoint.address ().is_v6 (), GetVersion (), m_SendPacketNum, true);
			m_MaxPayloadSize = m_PathMtu.Current ();
			m_Congestion = SSU2ByteWindow { };
			m_WindowSize = SSU2_MIN_WINDOW_SIZE;
		}
		else
		{
			// Expired or cancelled migration must not leave the reduced
			// MTU/window behind: keep using the old endpoint as before.
			m_WindowSize = m_PathChallenge->previousWindowSize;
			m_MaxPayloadSize = m_PathChallenge->previousMaxPayloadSize;
		}
		m_PathChallenge.reset (nullptr);
	}

	void SSU2Session::CleanUp (uint64_t ts)
	{
		// Java's MAX_RECEIVE_TIME is 10 s. Expiry is only observed on the
		// next server cleanup pass (SSU2_CLEANUP_INTERVAL), so the effective
		// bound is the timeout plus that interval; no per-message timer is
		// introduced.
		for (auto it = m_IncompleteMessages.begin (); it != m_IncompleteMessages.end ();)
		{
			if (!it->second || it->second->IsExpired (ts))
			{
				LogPrint (eLogWarning, "SSU2: message ", it->first, " was not completed in ",
					SSU2_INCOMPLETE_MESSAGES_CLEANUP_TIMEOUT, " seconds, deleted");
				it = m_IncompleteMessages.erase (it);
			}
			else
				++it;
		}
		if (m_ReceivedI2NPMsgIDs.size () > SSU2_MAX_NUM_RECEIVED_I2NP_MSGIDS
			|| ts > GetLastActivityTimestamp () + SSU2_DECAY_INTERVAL)
			// decay
			m_ReceivedI2NPMsgIDs.clear ();
		else
		{
			// delete old received msgIDs
			for (auto it = m_ReceivedI2NPMsgIDs.begin (); it != m_ReceivedI2NPMsgIDs.end ();)
			{
				if (ts > it->second + SSU2_RECEIVED_I2NP_MSGIDS_CLEANUP_TIMEOUT)
					it = m_ReceivedI2NPMsgIDs.erase (it);
				else
					++it;
			}
		}

		for (auto it = m_RelaySessions.begin (); it != m_RelaySessions.end ();)
		{
			// Bob answers immediately, Alice waits for Charlie's HolePunch or
			// Bob's RelayResponse. Expire per role on monotonic seconds.
			const int timeout = it->second.role == eSSU2RelayRoleAlice ? SSU2_RELAY_NONCE_EXPIRATION_ALICE
																	   : SSU2_RELAY_NONCE_EXPIRATION_BOB;
			if (ts > it->second.timestamp + static_cast<uint64_t> (timeout))
			{
				LogPrint (
					eLogInfo, "SSU2: Relay nonce ", it->first, " was not responded in ", timeout, " seconds, deleted");
				it = m_RelaySessions.erase (it);
			}
			else
				++it;
		}
		// Bob's RelayRequest replay cache is bounded by count as well as by a
		// monotonic window, so a peer cannot pin entries until restart.
		for (auto it = m_RecentRelayRequests.begin (); it != m_RecentRelayRequests.end ();)
		{
			if (ts > it->second + SSU2_RECENT_RELAY_REQUEST_EXPIRATION)
				it = m_RecentRelayRequests.erase (it);
			else
				++it;
		}
		if (m_PathChallenge
			&& IsSSU2PathChallengeExpired (
				i2p::util::GetMillisecondsSinceEpoch (), m_PathChallenge->startedTime, m_PathChallenge->numSends))
		{
			// A lost PathChallenge must not terminate the session. Java ends
			// only the pending migration and keeps the old endpoint.
			LogPrint (eLogInfo, "SSU2: Connection migration to ", m_PathChallenge->endpoint, " timed out; keeping ",
				m_RemoteEndpoint);
			CancelPathChallenge (false);
		}
	}

	void SSU2Session::FlushData ()
	{
		// A packet batch can terminate a session (Termination block or a bad
		// payload). Do not emit an ACK/resend afterwards from the flushed
		// state.
		if (!IsEstablished ()) return;
		bool sent = SendQueue (); // if we have something to send
		if (sent) SetSendQueueSize (m_SendQueue.size ());
		if (m_IsDataReceived)
		{
			if (!sent) SendQuickAck ();
			m_Handler.Flush ();
			m_IsDataReceived = false;
		}
		else if (!sent
			&& !m_SentPackets.empty ()) // if only acks received, nothing sent and we still have something to resend
			Resend (i2p::util::GetMillisecondsSinceEpoch ()); // than right time to resend
	}

	i2p::data::RouterInfo::SupportedTransports SSU2Session::GetTransportType () const
	{
		return GetRemoteAddress ().is_v4 () ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6;
	}

	bool SSU2Session::SetVersion (uint8_t version)
	{
#if OPENSSL_PQ
		switch (version)
		{
		case 3: m_Version = i2p::crypto::CanPublishPQ (3) ? 3 : 2; break;
		case 4:
			m_Version = (i2p::crypto::CanPublishPQ (4) && m_MaxPayloadSize >= SSU2_MLKEM768_MIN_PAYLOAD_SIZE) ? 4 : 2;
			break;
		default: m_Version = 2;
		}
#else
		(void)version;
		m_Version = 2;
#endif
		return m_Version == version;
	}
}
}

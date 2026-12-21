/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: TransitTunnel.
 *
 * Implements transit tunnel message dispatch and forwarding, gateway
 * buffering, endpoint cleanup and the transit tunnel manager thread,
 * including build-record handling, expiration and queue bounds.
 *
 */

#include <string.h>
#include <algorithm>
#include "I2PEndian.h"
#include "Crypto.h"
#include "Log.h"
#include "Identity.h"
#include "RouterInfo.h"
#include "RouterContext.h"
#include "I2NPProtocol.h"
#include "Garlic.h"
#include "ECIESX25519AEADRatchetSession.h"
#include "Tunnel.h"
#include "Transports.h"
#include "Timestamp.h"
#include "TransitTunnel.h"

namespace i2p
{
namespace tunnel
{
	namespace
	{
		// Java BuildHandler.java:101-104. ECIES long and short records carry
		// a request time in minutes, rounded down. ElGamal long records use
		// an hour timestamp and a 65 minute age, but that record format is
		// not decrypted by this file.
		constexpr int64_t BUILD_REQUEST_MAX_AGE_ECIES = 8; // minutes
		constexpr int64_t BUILD_REQUEST_MAX_FUTURE = 5; // minutes

		// Mirrors the request-time check in BuildHandler.handleReq(), lines
		// 774-807. Java reads, but does not enforce, the separate request
		// expiration field; it is intentionally ignored here so that future
		// variable-duration tunnels and slow builds remain valid.
		bool IsBuildRequestTimeValid (const uint8_t * clearText, size_t timeOffset, int recordIndex)
		{
			int64_t now = static_cast<int64_t> (i2p::util::GetSecondsSinceEpoch () / 60);
			int64_t requestTime = static_cast<int64_t> (bufbe32toh (clearText + timeOffset));
			int64_t timeDiff = now - requestTime;
			if (timeDiff > BUILD_REQUEST_MAX_AGE_ECIES)
			{
				LogPrint (eLogWarning, "TransitTunnel: Build request record ", recordIndex, " is too old (", timeDiff,
					" minutes), possible replay");
				return false;
			}
			if (timeDiff < -BUILD_REQUEST_MAX_FUTURE)
			{
				LogPrint (eLogWarning, "TransitTunnel: Build request record ", recordIndex,
					" is too far in the future (", -timeDiff, " minutes)");
				return false;
			}
			return true;
		}

		void SetBuildMessageExpiration (I2NPMessage & msg, uint64_t timeoutMs)
		{
			msg.SetExpiration (i2p::util::GetMillisecondsSinceEpoch () + timeoutMs);
		}
	}

	bool TransitBuildReplayFilter::CheckAndStore (const uint8_t * key, uint64_t nowMs)
	{
		if (!key) return false;
		// Decay: entries older than the window can no longer be replayed with
		// a valid request time.
		while (!m_Entries.empty () && m_Entries.front ().time + m_WindowMs <= nowMs)
		{
			m_Keys.erase (m_Entries.front ().key);
			m_Entries.pop_front ();
		}
		i2p::data::Tag<32> tag (key);
		if (m_Keys.count (tag)) return false; // replay
		if (m_Entries.size () >= m_MaximumEntries)
		{
			// Bounded table: evict the oldest entry, not the newest.
			m_Keys.erase (m_Entries.front ().key);
			m_Entries.pop_front ();
		}
		m_Entries.push_back ({ tag, nowMs });
		m_Keys.insert (tag);
		return true;
	}

	void TransitBuildReplayFilter::Clear ()
	{
		m_Entries.clear ();
		m_Keys.clear ();
	}

	TransitTunnel::TransitTunnel (uint32_t receiveTunnelID, const i2p::data::IdentHash & nextIdent,
		uint32_t nextTunnelID, const i2p::crypto::AESKey & layerKey, const i2p::crypto::AESKey & ivKey)
		: TunnelBase (receiveTunnelID, nextTunnelID, nextIdent)
		, m_LayerKey (layerKey)
		, m_IVKey (ivKey)
	{
	}

	void TransitTunnel::EncryptTunnelMsg (std::shared_ptr<const I2NPMessage> in, std::shared_ptr<I2NPMessage> out)
	{
		if (!m_Encryption)
		{
			m_Encryption.reset (new i2p::crypto::TunnelEncryption);
			m_Encryption->SetKeys (m_LayerKey, m_IVKey);
		}
		m_Encryption->Encrypt (in->GetPayload () + 4, out->GetPayload () + 4);
		i2p::transport::transports.UpdateTotalTransitTransmittedBytes (TUNNEL_DATA_MSG_SIZE);
	}

	std::string TransitTunnel::GetNextPeerName () const
	{
		return i2p::data::GetIdentHashAbbreviation (GetNextIdentHash ());
	}

	void TransitTunnel::SendTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> /* msg */)
	{
		LogPrint (eLogError, "TransitTunnel: We are not a gateway for ", GetTunnelID ());
	}

	void TransitTunnel::HandleTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> && /* tunnelMsg */)
	{
		LogPrint (eLogError, "TransitTunnel: Incoming tunnel message is not supported ", GetTunnelID ());
	}

	TransitTunnelParticipant::~TransitTunnelParticipant () { }

	void TransitTunnelParticipant::HandleTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> && tunnelMsg)
	{
		if (tunnelMsg->GetPayloadLength () != TUNNEL_DATA_MSG_SIZE)
		{
			LogPrint (eLogWarning, "TransitTunnel: Tunnel data message of ", tunnelMsg->GetPayloadLength (),
				" bytes instead of ", TUNNEL_DATA_MSG_SIZE, ", dropped");
			return;
		}
		if (!CheckAndStoreIV (tunnelMsg->GetPayload () + 4))
		{
			LogPrint (eLogWarning, "TransitTunnel: Dropped replayed tunnel message");
			return;
		}
		EncryptTunnelMsg (tunnelMsg, tunnelMsg);

		m_NumTransmittedBytes += tunnelMsg->GetLength ();
		htobe32buf (tunnelMsg->GetPayload (), GetNextTunnelID ());
		// update header, expiration and size remain the same
		tunnelMsg->SetMsgID (i2p::tunnel::tunnels.GetRng ()); // assign new msgID
		tunnelMsg->UpdateChks (); // new checksum TODO: remove later
		m_TunnelDataMsgs.push_back (tunnelMsg);
	}

	void TransitTunnelParticipant::FlushTunnelDataMsgs ()
	{
		if (!m_TunnelDataMsgs.empty ())
		{
			auto num = m_TunnelDataMsgs.size ();
			if (num > 1) LogPrint (eLogDebug, "TransitTunnel: ", GetTunnelID (), "->", GetNextTunnelID (), " ", num);
			if (!m_Sender) m_Sender = std::make_unique<TunnelTransportSender> ();
			m_Sender->SendMessagesTo (GetNextIdentHash (), m_TunnelDataMsgs); // send and clear
		}
	}

	std::string TransitTunnelParticipant::GetNextPeerName () const
	{
		if (m_Sender)
		{
			auto transport = m_Sender->GetCurrentTransport ();
			if (transport)
				return TransitTunnel::GetNextPeerName () + "-"
					+ i2p::data::RouterInfo::GetTransportName (transport->GetTransportType ());
		}
		return TransitTunnel::GetNextPeerName ();
	}

	void TransitTunnelGateway::SendTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> msg)
	{
		TunnelMessageBlock block;
		block.deliveryType = eDeliveryTypeLocal;
		block.data = msg;
		std::lock_guard<std::mutex> l (m_SendMutex);
		m_Gateway.PutTunnelDataMsg (block);
	}

	void TransitTunnelGateway::FlushTunnelDataMsgs ()
	{
		std::lock_guard<std::mutex> l (m_SendMutex);
		m_Gateway.SendBuffer ();
	}

	std::string TransitTunnelGateway::GetNextPeerName () const
	{
		const auto & sender = m_Gateway.GetSender ();
		if (sender)
		{
			auto transport = sender->GetCurrentTransport ();
			if (transport)
				return TransitTunnel::GetNextPeerName () + "-"
					+ i2p::data::RouterInfo::GetTransportName (transport->GetTransportType ());
		}
		return TransitTunnel::GetNextPeerName ();
	}

	void TransitTunnelEndpoint::HandleTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> && tunnelMsg)
	{
		if (tunnelMsg->GetPayloadLength () != TUNNEL_DATA_MSG_SIZE)
		{
			LogPrint (eLogWarning, "TransitTunnel: Endpoint tunnel data message of ", tunnelMsg->GetPayloadLength (),
				" bytes instead of ", TUNNEL_DATA_MSG_SIZE, ", dropped");
			return;
		}
		if (!CheckAndStoreIV (tunnelMsg->GetPayload () + 4))
		{
			LogPrint (eLogWarning, "TransitTunnel: Dropped replayed endpoint message");
			return;
		}
		auto newMsg = CreateEmptyTunnelDataMsg (true);
		EncryptTunnelMsg (tunnelMsg, newMsg);

		LogPrint (eLogDebug, "TransitTunnel: handle msg for endpoint ", GetTunnelID ());
		std::lock_guard<std::mutex> l (m_HandleMutex);
		if (!m_Endpoint) m_Endpoint = std::make_unique<TunnelEndpoint> (false); // transit endpoint is always outbound
		m_Endpoint->HandleDecryptedTunnelDataMsg (newMsg);
	}

	void TransitTunnelEndpoint::FlushTunnelDataMsgs ()
	{
		if (m_Endpoint)
		{
			std::lock_guard<std::mutex> l (m_HandleMutex);
			m_Endpoint->FlushI2NPMsgs ();
		}
	}

	void TransitTunnelEndpoint::Cleanup ()
	{
		if (m_Endpoint)
		{
			std::lock_guard<std::mutex> l (m_HandleMutex);
			m_Endpoint->Cleanup ();
		}
	}

	std::string TransitTunnelEndpoint::GetNextPeerName () const
	{
		if (!m_Endpoint) return "";
		auto hash = m_Endpoint->GetCurrentHash ();
		if (hash)
		{
			const auto & sender = m_Endpoint->GetSender ();
			if (sender)
			{
				auto transport = sender->GetCurrentTransport ();
				if (transport)
					return i2p::data::GetIdentHashAbbreviation (*hash) + "-"
						+ i2p::data::RouterInfo::GetTransportName (transport->GetTransportType ());
				else
					return i2p::data::GetIdentHashAbbreviation (*hash);
			}
		}
		return "";
	}

	std::shared_ptr<TransitTunnel> CreateTransitTunnel (uint32_t receiveTunnelID,
		const i2p::data::IdentHash & nextIdent, uint32_t nextTunnelID, const i2p::crypto::AESKey & layerKey,
		const i2p::crypto::AESKey & ivKey, bool isGateway, bool isEndpoint)
	{
		if (isEndpoint)
		{
			LogPrint (eLogDebug, "TransitTunnel: endpoint ", receiveTunnelID, " created");
			return std::make_shared<TransitTunnelEndpoint> (receiveTunnelID, nextIdent, nextTunnelID, layerKey, ivKey);
		}
		else if (isGateway)
		{
			LogPrint (eLogInfo, "TransitTunnel: gateway ", receiveTunnelID, " created");
			return std::make_shared<TransitTunnelGateway> (receiveTunnelID, nextIdent, nextTunnelID, layerKey, ivKey);
		}
		else
		{
			LogPrint (eLogDebug, "TransitTunnel: ", receiveTunnelID, "->", nextTunnelID, " created");
			return std::make_shared<TransitTunnelParticipant> (
				receiveTunnelID, nextIdent, nextTunnelID, layerKey, ivKey);
		}
	}

	bool TransitRequestBudget::Admit (const data::IdentHash * sender, size_t active, uint64_t nowMs)
	{
		// RequestThrottler uses one sixth of an eleven-minute lifetime.
		// Saturate before multiplication, including on 32-bit targets.
		if (!m_Total || nowMs < m_StartMs || nowMs - m_StartMs >= WindowMs)
		{
			Clear ();
			m_StartMs = nowMs;
		}
		if (m_Total >= MaxRequests) return false;
		const auto limit = std::clamp<size_t> (std::min<size_t> (active, 1350) * 2 / 100, 7, 27);
		auto * count = &m_Unknown;
		if (sender)
		{
			if (m_Counts.size () >= MaxPeers && !m_Counts.contains (*sender)) return false;
			count = &m_Counts[*sender];
		}
		if (*count >= limit) return false;
		++*count;
		++m_Total;
		return true;
	}

	void TransitRequestBudget::Clear ()
	{
		m_Counts.clear ();
		m_Unknown = m_Total = 0;
	}

	TransitParticipation::Reservation::~Reservation ()
	{
		if (!owner) return;
		const auto release = [this] (const auto & hop)
		{
			if (!hop) return;
			auto & count = (*hop)->second;
			count.excess = 0;
			if (!--count.active) owner->erase (*hop);
		};
		release (previous);
		release (next);
	}

	TransitAdmission TransitParticipation::Reserve (Reservation & slot, const data::IdentHash * previous,
		const data::IdentHash & next, bool gateway, bool endpoint, size_t active)
	{
		if (slot.owner || (gateway && endpoint)) return TransitAdmission::Drop;
		if (gateway) previous = nullptr;
		if (previous && !endpoint && *previous == next) return TransitAdmission::Drop;
		// Java counts a third of a lifetime per window. Here reservations
		// live for the actual tunnel lifetime, using the full 12..66 range.
		const auto limit = std::clamp<size_t> (std::min<size_t> (active, 2200) * 3 / 100, 12, 66);
		const auto check = [this, limit] (const data::IdentHash & peer)
		{
			auto it = m_Peers.find (peer);
			if (it == m_Peers.end () || it->second.active < limit) return TransitAdmission::Accept;
			auto & count = it->second;
			if (count.excess < limit) ++count.excess;
			return count.active + count.excess > limit * 9 / 8 ? TransitAdmission::Drop : TransitAdmission::Reject;
		};
		if (previous)
		{
			auto result = check (*previous);
			if (result != TransitAdmission::Accept) return result;
		}
		if (!endpoint)
		{
			auto result = check (next);
			if (result != TransitAdmission::Accept) return result;
		}
		// Stable map iterators let a partially populated list node
		// unwind its previous hop if allocating the next entry fails.
		slot.owner = &m_Peers;
		if (previous)
		{
			slot.previous = m_Peers.try_emplace (*previous).first;
			++(*slot.previous)->second.active;
		}
		if (!endpoint)
		{
			slot.next = m_Peers.try_emplace (next).first;
			++(*slot.next)->second.active;
		}
		return TransitAdmission::Accept;
	}

	TransitTunnels::TransitTunnels ()
		: m_IsRunning (false)
		, m_Rng (i2p::util::GetRngSeed ())
	{
	}

	TransitTunnels::~TransitTunnels ()
	{
		Stop ();
	}

	void TransitTunnels::Start ()
	{
		bool expected = false;
		if (!m_IsRunning.compare_exchange_strong (expected, true)) return;
		if (m_Thread)
		{
			m_IsRunning.store (false, std::memory_order_relaxed);
			return;
		}
		try
		{
			m_Thread = std::make_unique<std::thread> (std::bind (&TransitTunnels::Run, this));
		}
		catch (...)
		{
			m_IsRunning.store (false, std::memory_order_relaxed);
			throw;
		}
	}

	void TransitTunnels::Stop ()
	{
		{
			std::lock_guard lock (m_TransitTunnelsMutex);
			m_IsRunning.store (false, std::memory_order_relaxed);
			m_RequestBudget.Clear ();
		}
		m_TunnelBuildMsgQueue.WakeForStop ();
		if (m_Thread)
		{
			if (m_Thread->joinable ()) m_Thread->join ();
			m_Thread.reset ();
		}
		std::lock_guard<std::mutex> l (m_TransitTunnelsMutex);
		m_TransitTunnels.clear ();
		// Any queued build messages belong to the stopped instance.
		std::list<std::shared_ptr<I2NPMessage>> stale;
		m_TunnelBuildMsgQueue.GetWholeQueue (stale);
		m_TunnelBuildMsgQueue.ResetPressure ();
		// Replay state is per instance too: a restart must not inherit a
		// window that would silently drop legitimate first requests.
		m_BuildReplayFilter.Clear ();
	}

	void TransitTunnels::Run ()
	{
		i2p::util::SetThreadName ("TBM");
		uint64_t lastTs = 0;
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		while (m_IsRunning.load (std::memory_order_relaxed))
		{
			try
			{
				if (m_TunnelBuildMsgQueue.WaitForData (
						std::chrono::seconds (TRANSIT_TUNNELS_QUEUE_WAIT_INTERVAL), m_IsRunning))
				{
					m_TunnelBuildMsgQueue.GetWholeQueue (msgs);
					while (!msgs.empty () && m_IsRunning.load (std::memory_order_relaxed))
					{
						auto msg = msgs.front ();
						msgs.pop_front ();
						if (!msg) continue;
						uint8_t typeID = msg->GetTypeID ();
						switch (typeID)
						{
						case eI2NPShortTunnelBuild: HandleShortTransitTunnelBuildMsg (std::move (msg)); break;
						case eI2NPVariableTunnelBuild: HandleVariableTransitTunnelBuildMsg (std::move (msg)); break;
						default: LogPrint (eLogWarning, "TransitTunnel: Unexpected message type ", (int)typeID);
						}
						if (!m_IsRunning.load (std::memory_order_relaxed)) break;
					}
				}
				if (m_IsRunning.load (std::memory_order_relaxed))
				{
					uint64_t ts = i2p::util::GetSecondsSinceEpoch ();
					if (ts >= lastTs + TUNNEL_MANAGE_INTERVAL || ts + TUNNEL_MANAGE_INTERVAL < lastTs)
					{
						ManageTransitTunnels (ts);
						lastTs = ts;
					}
				}
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "TransitTunnel: Runtime exception: ", ex.what ());
			}
		}
	}

	void TransitTunnels::PostTransitTunnelBuildMsg (std::shared_ptr<I2NPMessage> && msg)
	{
		std::lock_guard lock (m_TransitTunnelsMutex);
		if (msg && m_IsRunning.load (std::memory_order_relaxed))
		{
			// Locally pending build replies have already been separated.
			// Charge the authenticated neighbor before queueing work.
			if (!m_RequestBudget.Admit (msg->GetBuildSender (), m_TransitTunnels.size (),
					i2p::util::GetMonotonicMilliseconds ())) return;
			if (!m_TunnelBuildMsgQueue.PutIfBelow (msg, TRANSIT_TUNNELS_BUILD_MSG_QUEUE_MAX_SIZE, TRANSIT_BUILD_QUEUE_LAG))
				m_TunnelBuildMsgQueue.WakeUp (); // tell TBM thread to process queue
		}
	}

	void TransitTunnels::HandleShortTransitTunnelBuildMsg (std::shared_ptr<I2NPMessage> && msg)
	{
		if (!msg) return;
		uint8_t * buf = msg->GetPayload ();
		size_t len = msg->GetPayloadLength ();
		if (!len)
		{
			LogPrint (eLogError, "TransitTunnel: Empty ShortTunnelBuild message");
			return;
		}
		int num = buf[0];
		LogPrint (eLogDebug, "TransitTunnel: ShortTunnelBuild ", num, " records");
		if (num > i2p::tunnel::MAX_NUM_RECORDS)
		{
			LogPrint (eLogError, "TransitTunnel: Too many records in ShortTunnelBuild message ", num);
			return;
		}
		if (!IsExactTunnelBuildMessageSize (len, num, true))
		{
			LogPrint (eLogError, "TransitTunnel: ShortTunnelBuild message of ", num, " records has ", len,
				" bytes instead of ", num > 0 ? GetShortTunnelBuildMessageSize (num) : 0);
			return;
		}
		const uint8_t * record = buf + 1;
		for (int i = 0; i < num; i++)
		{
			if (!memcmp (record, (const uint8_t *)i2p::context.GetRouterInfo ().GetIdentHash (), 16))
			{
				LogPrint (eLogDebug, "TransitTunnel: Short request record ", i, " is ours");
				uint8_t clearText[SHORT_REQUEST_RECORD_CLEAR_TEXT_SIZE];
				i2p::crypto::NoiseSymmetricState noiseState;
				if (!i2p::context.DecryptTunnelShortRequestRecord (
						record + SHORT_REQUEST_RECORD_ENCRYPTED_OFFSET, clearText, noiseState))
				{
					LogPrint (eLogWarning, "TransitTunnel: Can't decrypt short request record ", i);
					return;
				}
				const uint8_t flags = clearText[SHORT_REQUEST_RECORD_FLAG_OFFSET];
				const bool isEndpoint = flags & TUNNEL_BUILD_RECORD_ENDPOINT_FLAG;
				const bool isGateway = flags & TUNNEL_BUILD_RECORD_GATEWAY_FLAG;
				if (isEndpoint && isGateway)
				{
					// BuildHandler.handleReq() drops IBGW+OBEP requests.
					LogPrint (eLogWarning, "TransitTunnel: Short request record is both gateway and endpoint");
					return;
				}
				// BuildHandler.handleReq() rejects a zero receive or next tunnel
				// ID before installing a transit tunnel. The creator-side blank
				// record is never delivered to a hop.
				if (!bufbe32toh (clearText + SHORT_REQUEST_RECORD_RECEIVE_TUNNEL_OFFSET)
					|| !bufbe32toh (clearText + SHORT_REQUEST_RECORD_NEXT_TUNNEL_OFFSET))
				{
					LogPrint (eLogWarning, "TransitTunnel: Zero tunnel ID in short request record");
					return;
				}
				if (!IsBuildRequestTimeValid (clearText, SHORT_REQUEST_RECORD_REQUEST_TIME_OFFSET, i)) return;
				bool unsupportedLayerEncryption = clearText[SHORT_REQUEST_RECORD_LAYER_ENCRYPTION_TYPE] != 0;
				if (unsupportedLayerEncryption) // not AES
					LogPrint (eLogWarning, "TransitTunnel: Unknown layer encryption type ",
						clearText[SHORT_REQUEST_RECORD_LAYER_ENCRYPTION_TYPE], " in short request record");
				uint8_t replyKey[32]; // AEAD/Chacha20/Poly1305
				i2p::crypto::AESKey layerKey, ivKey; // AES
				if (!i2p::crypto::HKDF (noiseState.m_CK, nullptr, 0, "SMTunnelReplyKey", noiseState.m_CK)) return;
				memcpy (replyKey, noiseState.m_CK + 32, 32);
				if (!i2p::crypto::HKDF (noiseState.m_CK, nullptr, 0, "SMTunnelLayerKey", noiseState.m_CK)) return;
				memcpy (layerKey, noiseState.m_CK + 32, 32);
				// The reply key is unique per legitimate request (it is derived
				// from the request DH), so a repeat inside the window is a
				// replay. Reject it before creating a transit tunnel or a reply.
				if (!m_BuildReplayFilter.CheckAndStore (replyKey, i2p::util::GetMillisecondsSinceEpoch ()))
				{
					LogPrint (eLogWarning, "TransitTunnel: Replayed short build request record ", i, " dropped");
					return;
				}
				if (isEndpoint)
				{
					if (!i2p::crypto::HKDF (noiseState.m_CK, nullptr, 0, "TunnelLayerIVKey", noiseState.m_CK)) return;
					memcpy (ivKey, noiseState.m_CK + 32, 32);
				}
				else
				{
					if (!memcmp ((const uint8_t *)i2p::context.GetIdentHash (),
							clearText + SHORT_REQUEST_RECORD_NEXT_IDENT_OFFSET, 32)) // if next ident is now ours
					{
						LogPrint (eLogWarning, "TransitTunnel: Next ident is ours in short request record");
						return;
					}
					memcpy (ivKey, noiseState.m_CK, 32);
				}

				// check if we accept this tunnel
				std::shared_ptr<i2p::tunnel::TransitTunnel> transitTunnel;
				uint8_t retCode = unsupportedLayerEncryption ? 30 : 0;
				if (!retCode)
				{
					if (i2p::context.AcceptsTunnels () && !i2p::context.IsLimitedConnectivity ())
					{
						auto congestionLevel = i2p::context.GetCongestionLevel (false);
						if (congestionLevel < CONGESTION_LEVEL_FULL)
						{
							if (congestionLevel >= CONGESTION_LEVEL_MEDIUM)
							{
								// random reject depending on congestion level
								int level = m_Rng () % (CONGESTION_LEVEL_FULL - CONGESTION_LEVEL_MEDIUM)
									+ CONGESTION_LEVEL_MEDIUM;
								if (congestionLevel > level) retCode = 30;
							}
						}
						else
							retCode = 30;
					}
					else
						retCode = 30;
				}

				uint32_t availableBandwidth = 0;
				if (!retCode)
				{
					i2p::util::Mapping buildOptions;
					buildOptions.FromBuffer (clearText + SHORT_REQUEST_RECORD_TUNNEL_BUILD_OPTIONS_OFFSET,
						SHORT_REQUEST_RECORD_CLEAR_TEXT_SIZE - SHORT_REQUEST_RECORD_TUNNEL_BUILD_OPTIONS_OFFSET);
					uint32_t bw = 0, bwLimit = 0, bwUse = 0;
					if (buildOptions.Get (TRANSIT_TUNNEL_MINIMUM_BANDWIDTH, bw))
					{
						bwLimit = static_cast<uint32_t> (i2p::context.GetBandwidthLimit () * 1024); // in bytes
						bwUse = i2p::transport::transports.GetTransitBandwidth ();
						if ((uint64_t)bw * 1024 + bwUse
							> bwLimit) // bw comes from the request, 32-bit product overflows
							retCode = 30;
					}
					if (!retCode && buildOptions.Get (TRANSIT_TUNNEL_REQUESTED_BANDWIDTH, bw))
					{
						if (!bwLimit)
							bwLimit = static_cast<uint32_t> (i2p::context.GetBandwidthLimit () * 1024); // in bytes
						if (!bwUse) bwUse = i2p::transport::transports.GetTransitBandwidth ();
						if (bwUse < bwLimit)
						{
							availableBandwidth = bwLimit - bwUse;
							if ((uint64_t)bw * 1024 > availableBandwidth)
								availableBandwidth /= 1024;
							else
								availableBandwidth = bw; // reply with requested bandwidth
						}
						else
							retCode = 30;
					}
				}

				if (!retCode)
				{
					i2p::data::IdentHash nextIdent (clearText + SHORT_REQUEST_RECORD_NEXT_IDENT_OFFSET);
					if (isEndpoint || !i2p::data::IsRouterDuplicated (nextIdent))
					{
						// create new transit tunnel
						transitTunnel
							= CreateTransitTunnel (bufbe32toh (clearText + SHORT_REQUEST_RECORD_RECEIVE_TUNNEL_OFFSET),
								nextIdent, bufbe32toh (clearText + SHORT_REQUEST_RECORD_NEXT_TUNNEL_OFFSET), layerKey,
								ivKey, isGateway, isEndpoint);
						auto result = AddTransitTunnel (transitTunnel, msg->GetBuildSender (), isGateway, isEndpoint);
						if (result == TransitAdmission::Drop) return;
						if (result == TransitAdmission::Reject)
						{
							transitTunnel.reset ();
							retCode = 30;
						}
					}
					else
						// decline tunnel going to duplicated router
						retCode = 30;
				}

				// encrypt reply
				// Our own record is AEAD-sealed with the reply key and a
				// record-number nonce, while every other record is only ChaCha20
				// stream-encrypted with that same key: the creator can peel the
				// later records but can only authenticate the status for the hop it
				// addressed. The whole reply is then relayed as one message, so a
				// failure to encrypt our record aborts the reply rather than
				// forwarding a partially sealed one.
				uint8_t nonce[12];
				memset (nonce, 0, 12);
				uint8_t * reply = buf + 1;
				for (int j = 0; j < num; j++)
				{
					nonce[4] = static_cast<uint8_t> (j); // nonce is record #
					if (j == i)
					{
						i2p::util::Mapping replyOptions;
						if (!retCode && availableBandwidth)
							replyOptions.Put (TRANSIT_TUNNEL_AVAILABLE_BANDWIDTH, availableBandwidth);
						size_t optionsSize = replyOptions.ToBuffer (reply + SHORT_RESPONSE_RECORD_OPTIONS_OFFSET,
							SHORT_RESPONSE_RECORD_RET_OFFSET - SHORT_RESPONSE_RECORD_OPTIONS_OFFSET);
						if (SHORT_RESPONSE_RECORD_OPTIONS_OFFSET + optionsSize < SHORT_RESPONSE_RECORD_RET_OFFSET)
							memset (reply + SHORT_RESPONSE_RECORD_OPTIONS_OFFSET + optionsSize, 0,
								SHORT_RESPONSE_RECORD_RET_OFFSET - SHORT_RESPONSE_RECORD_OPTIONS_OFFSET - optionsSize);
						reply[SHORT_RESPONSE_RECORD_RET_OFFSET] = retCode;
						if (!i2p::crypto::AEADChaCha20Poly1305 (reply, SHORT_TUNNEL_BUILD_RECORD_SIZE - 16,
								noiseState.m_H, 32, replyKey, nonce, reply, SHORT_TUNNEL_BUILD_RECORD_SIZE,
								true)) // encrypt
						{
							LogPrint (eLogWarning, "TransitTunnel: Short reply AEAD encryption failed");
							return;
						}
					}
					else
						i2p::crypto::ChaCha20 (reply, SHORT_TUNNEL_BUILD_RECORD_SIZE, replyKey, nonce, reply);
					reply += SHORT_TUNNEL_BUILD_RECORD_SIZE;
				}
				// send reply
				auto onDrop = [transitTunnel] ()
				{
					if (transitTunnel)
					{
						LogPrint (eLogDebug, "TransitTunnel: Failed to send reply for transit tunnel ",
							transitTunnel->GetTunnelID ());
						auto t = transitTunnel->GetCreationTime ();
						if (t > i2p::tunnel::TUNNEL_EXPIRATION_TIMEOUT)
							// make transit tunnel expired
							transitTunnel->SetCreationTime (t - i2p::tunnel::TUNNEL_EXPIRATION_TIMEOUT);
					}
				};
				if (isEndpoint)
				{
					auto replyMsg = NewI2NPShortMessage ();
					replyMsg->Concat (buf, len);
					replyMsg->FillI2NPMessageHeader (
						eI2NPShortTunnelBuildReply, bufbe32toh (clearText + SHORT_REQUEST_RECORD_SEND_MSG_ID_OFFSET));
					// The creator waits for a full round trip through the reply
					// tunnel; 60 s not 8 s (Java BuildHandler).
					SetBuildMessageExpiration (*replyMsg, TUNNEL_BUILD_REPLY_EXPIRATION_MS);
					if (transitTunnel) replyMsg->onDrop = onDrop;
					if (memcmp ((const uint8_t *)i2p::context.GetIdentHash (),
							clearText + SHORT_REQUEST_RECORD_NEXT_IDENT_OFFSET, 32)) // reply IBGW is not local?
					{
						if (!i2p::crypto::HKDF (noiseState.m_CK, nullptr, 0, "RGarlicKeyAndTag", noiseState.m_CK))
						{
							onDrop ();
							return;
						}
						uint64_t tag;
						memcpy (&tag, noiseState.m_CK, 8);
						// we send it to reply tunnel
						i2p::transport::transports.SendMessage (clearText + SHORT_REQUEST_RECORD_NEXT_IDENT_OFFSET,
							CreateTunnelGatewayMsg (bufbe32toh (clearText + SHORT_REQUEST_RECORD_NEXT_TUNNEL_OFFSET),
								i2p::garlic::WrapECIESX25519Message (replyMsg, noiseState.m_CK + 32, tag)));
					}
					else
					{
						// IBGW is local
						uint32_t tunnelID = bufbe32toh (clearText + SHORT_REQUEST_RECORD_NEXT_TUNNEL_OFFSET);
						auto tunnel = i2p::tunnel::tunnels.GetTunnel (tunnelID);
						if (tunnel)
						{
							tunnel->SendTunnelDataMsg (replyMsg);
							tunnel->FlushTunnelDataMsgs ();
						}
						else
							LogPrint (
								eLogWarning, "I2NP: Tunnel ", tunnelID, " not found for short tunnel build reply");
					}
				}
				else
				{
					auto relayMsg = CreateI2NPMessage (eI2NPShortTunnelBuild, buf, len,
						bufbe32toh (clearText + SHORT_REQUEST_RECORD_SEND_MSG_ID_OFFSET));
					if (!relayMsg) return; // allocation/overflow: drop, never relay a partial message
					// A relayed request only has to reach the next hop; 25 s not
					// 8 s (Java BuildHandler).
					SetBuildMessageExpiration (*relayMsg, TUNNEL_BUILD_RELAY_EXPIRATION_MS);
					if (transitTunnel) relayMsg->onDrop = onDrop;
					i2p::transport::transports.SendMessage (
						clearText + SHORT_REQUEST_RECORD_NEXT_IDENT_OFFSET, relayMsg);
				}
				return;
			}
			record += SHORT_TUNNEL_BUILD_RECORD_SIZE;
		}
	}

	bool TransitTunnels::HandleBuildRequestRecords (
		int num, uint8_t * records, uint8_t * clearText, const data::IdentHash * previous)
	{
		for (int i = 0; i < num; i++)
		{
			uint8_t * record = records + i * TUNNEL_BUILD_RECORD_SIZE;
			if (!memcmp (record + BUILD_REQUEST_RECORD_TO_PEER_OFFSET,
					(const uint8_t *)i2p::context.GetRouterInfo ().GetIdentHash (), 16))
			{
				LogPrint (eLogDebug, "TransitTunnel: Build request record ", i, " is ours");
				i2p::crypto::NoiseSymmetricState noiseState;
				if (!i2p::context.DecryptTunnelBuildRecord (
						record + BUILD_REQUEST_RECORD_ENCRYPTED_OFFSET, clearText, noiseState))
				{
					LogPrint (eLogWarning, "TransitTunnel: Failed to decrypt tunnel build record");
					return false;
				}
				const uint8_t flags = clearText[ECIES_BUILD_REQUEST_RECORD_FLAG_OFFSET];
				const bool isEndpoint = flags & TUNNEL_BUILD_RECORD_ENDPOINT_FLAG;
				const bool isGateway = flags & TUNNEL_BUILD_RECORD_GATEWAY_FLAG;
				if (isEndpoint && isGateway)
				{
					// BuildHandler.handleReq() drops IBGW+OBEP requests.
					LogPrint (eLogWarning, "TransitTunnel: Tunnel build record is both gateway and endpoint");
					return false;
				}
				if (!bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_RECEIVE_TUNNEL_OFFSET)
					|| !bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_TUNNEL_OFFSET))
				{
					LogPrint (eLogWarning, "TransitTunnel: Zero tunnel ID in build request record");
					return false;
				}
				if (!IsBuildRequestTimeValid (clearText, ECIES_BUILD_REQUEST_RECORD_REQUEST_TIME_OFFSET, i))
					return false;
				// noiseState.m_CK is this record's reply key, unique per
				// legitimate request. Reject a replay before creating a tunnel.
				if (!m_BuildReplayFilter.CheckAndStore (noiseState.m_CK, i2p::util::GetMillisecondsSinceEpoch ()))
				{
					LogPrint (eLogWarning, "TransitTunnel: Replayed build request record ", i, " dropped");
					return false;
				}
				if (!isEndpoint && // if next ident is now ours
					!memcmp ((const uint8_t *)i2p::context.GetIdentHash (),
						clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_IDENT_OFFSET, 32))
				{
					LogPrint (eLogWarning, "TransitTunnel: Next ident is ours in tunnel build record");
					return false;
				}
				uint8_t retCode = 0;
				// decide if we should accept tunnel
				bool accept = i2p::context.AcceptsTunnels () && !i2p::context.IsLimitedConnectivity ();
				if (accept)
				{
					auto congestionLevel = i2p::context.GetCongestionLevel (false);
					if (congestionLevel >= CONGESTION_LEVEL_MEDIUM)
					{
						if (congestionLevel < CONGESTION_LEVEL_FULL)
						{
							// random reject depending on congestion level
							int level = m_Rng () % (CONGESTION_LEVEL_FULL - CONGESTION_LEVEL_MEDIUM)
								+ CONGESTION_LEVEL_MEDIUM;
							if (congestionLevel > level) accept = false;
						}
						else
							accept = false;
					}
				}

				if (accept)
				{
					i2p::data::IdentHash nextIdent (clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_IDENT_OFFSET);
					if (isEndpoint || !i2p::data::IsRouterDuplicated (nextIdent))
					{
						auto transitTunnel = CreateTransitTunnel (
							bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_RECEIVE_TUNNEL_OFFSET), nextIdent,
							bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_TUNNEL_OFFSET),
							clearText + ECIES_BUILD_REQUEST_RECORD_LAYER_KEY_OFFSET,
							clearText + ECIES_BUILD_REQUEST_RECORD_IV_KEY_OFFSET, isGateway, isEndpoint);
						auto result = AddTransitTunnel (transitTunnel, previous, isGateway, isEndpoint);
						if (result == TransitAdmission::Drop) return false;
						if (result == TransitAdmission::Reject) retCode = 30;
					}
					else
						// decline tunnel going to duplicated router
						retCode = 30;
				}
				else
					retCode = 30; // always reject with bandwidth reason (30)

				// replace record to reply
				memset (record + ECIES_BUILD_RESPONSE_RECORD_OPTIONS_OFFSET, 0, 2); // no options
				record[ECIES_BUILD_RESPONSE_RECORD_RET_OFFSET] = retCode;
				// encrypt reply
				// Same two-tier scheme as the short record path, but the other
				// records are CBC-encrypted with the reply key/IV carried in this
				// record. Order is preserved (record i, then every j), and any AEAD
				// failure returns false so the caller sends no reply at all.
				i2p::crypto::CBCEncryption encryption;
				for (int j = 0; j < num; j++)
				{
					uint8_t * reply = records + j * TUNNEL_BUILD_RECORD_SIZE;
					if (j == i)
					{
						uint8_t nonce[12];
						memset (nonce, 0, 12);
						if (!i2p::crypto::AEADChaCha20Poly1305 (reply, TUNNEL_BUILD_RECORD_SIZE - 16, noiseState.m_H,
								32, noiseState.m_CK, nonce, reply, TUNNEL_BUILD_RECORD_SIZE, true)) // encrypt
						{
							LogPrint (eLogWarning, "TransitTunnel: Reply AEAD encryption failed");
							return false;
						}
					}
					else
					{
						encryption.SetKey (clearText + ECIES_BUILD_REQUEST_RECORD_REPLY_KEY_OFFSET);
						encryption.Encrypt (reply, TUNNEL_BUILD_RECORD_SIZE,
							clearText + ECIES_BUILD_REQUEST_RECORD_REPLY_IV_OFFSET, reply);
					}
				}
				return true;
			}
		}
		return false;
	}

	void TransitTunnels::HandleVariableTransitTunnelBuildMsg (std::shared_ptr<I2NPMessage> && msg)
	{
		if (!msg) return;
		uint8_t * buf = msg->GetPayload ();
		size_t len = msg->GetPayloadLength ();
		if (!len)
		{
			LogPrint (eLogError, "TransitTunnel: Empty VariableTunnelBuild message");
			return;
		}
		int num = buf[0];
		LogPrint (eLogDebug, "TransitTunnel: VariableTunnelBuild ", num, " records");
		if (num > i2p::tunnel::MAX_NUM_RECORDS)
		{
			LogPrint (eLogError, "TransitTunnle: Too many records in VaribleTunnelBuild message ", num);
			return;
		}
		if (!IsExactTunnelBuildMessageSize (len, num, false))
		{
			LogPrint (eLogError, "TransitTunnel: VaribleTunnelBuild message of ", num, " records has ", len,
				" bytes instead of ", num > 0 ? GetVariableTunnelBuildMessageSize (num) : 0);
			return;
		}
		uint8_t clearText[ECIES_BUILD_REQUEST_RECORD_CLEAR_TEXT_SIZE];
		if (HandleBuildRequestRecords (num, buf + 1, clearText, msg->GetBuildSender ()))
		{
			const uint32_t sendMsgID = bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_SEND_MSG_ID_OFFSET);
			if (clearText[ECIES_BUILD_REQUEST_RECORD_FLAG_OFFSET]
				& TUNNEL_BUILD_RECORD_ENDPOINT_FLAG) // we are endpoint of outboud tunnel
			{
				// so we send it to reply tunnel
				auto replyMsg = CreateI2NPMessage (eI2NPVariableTunnelBuildReply, buf, len, sendMsgID);
				if (!replyMsg) return; // allocation/overflow: no reply
				// The creator waits for a full round trip through the reply
				// tunnel; 60 s not 8 s (Java BuildHandler).
				SetBuildMessageExpiration (*replyMsg, TUNNEL_BUILD_REPLY_EXPIRATION_MS);
				i2p::transport::transports.SendMessage (clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_IDENT_OFFSET,
					CreateTunnelGatewayMsg (
						bufbe32toh (clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_TUNNEL_OFFSET), replyMsg));
			}
			else
			{
				auto relayMsg = CreateI2NPMessage (eI2NPVariableTunnelBuild, buf, len, sendMsgID);
				if (!relayMsg) return; // allocation/overflow: drop
				// A relayed request only has to reach the next hop (Java 25 s).
				SetBuildMessageExpiration (*relayMsg, TUNNEL_BUILD_RELAY_EXPIRATION_MS);
				i2p::transport::transports.SendMessage (
					clearText + ECIES_BUILD_REQUEST_RECORD_NEXT_IDENT_OFFSET, relayMsg);
			}
		}
	}

	TransitAdmission TransitTunnels::AddTransitTunnel (std::shared_ptr<TransitTunnel> tunnel,
		const data::IdentHash * previous, bool gateway, bool endpoint)
	{
		if (!tunnel) return TransitAdmission::Reject;
		// Keep the transit-list -> global-tunnel lock order used by
		// ManageTransitTunnels()/Stop(). Taking the global tunnel map first
		// and the transit list second would deadlock against the cleanup
		// path.
		std::lock_guard<std::mutex> l (m_TransitTunnelsMutex);
		if (!m_IsRunning.load (std::memory_order_relaxed)) return TransitAdmission::Drop;
		// Prepare list storage before publishing the global ID. A
		// duplicate or allocation failure releases both hop slots.
		std::list<ActiveTunnel> candidate;
		auto & entry = candidate.emplace_back (tunnel);
		auto decision = m_Participation.Reserve (entry.reservation, previous, tunnel->GetNextIdentHash (),
			gateway, endpoint, m_TransitTunnels.size ());
		if (decision != TransitAdmission::Accept) return decision;
		if (!tunnels.AddTunnel (tunnel))
		{
			LogPrint (eLogError, "TransitTunnel: Tunnel with id ", tunnel->GetTunnelID (), " already exists");
			return TransitAdmission::Reject;
		}
		m_TransitTunnels.splice (m_TransitTunnels.end (), candidate);
		return TransitAdmission::Accept;
	}

	void TransitTunnels::ManageTransitTunnels (uint64_t ts)
	{
		std::lock_guard<std::mutex> l (m_TransitTunnelsMutex);
		for (auto it = m_TransitTunnels.begin (); it != m_TransitTunnels.end ();)
		{
			auto tunnel = it->tunnel;
			if (ts > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT
				|| ts + TUNNEL_EXPIRATION_TIMEOUT < tunnel->GetCreationTime ()
				|| (!tunnel->GetNumTransmittedBytes ()
					&& ts > tunnel->GetCreationTime () + 2 * TUNNEL_EXPIRATION_THRESHOLD)) // inactive?
			{
				LogPrint (eLogDebug, "TransitTunnel: Transit tunnel with id ", tunnel->GetTunnelID (),
					" expired or inactive");
				tunnels.RemoveTunnel (tunnel->GetTunnelID ());
				it = m_TransitTunnels.erase (it);
			}
			else
			{
				tunnel->Cleanup ();
				it++;
			}
		}
	}

	int TransitTunnels::GetTransitTunnelsExpirationTimeout ()
	{
		int timeout = 0;
		uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		std::lock_guard<std::mutex> l (m_TransitTunnelsMutex);
		for (const auto & it : m_TransitTunnels)
		{
			int t = it.tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT - ts;
			if (t > timeout) timeout = t;
		}
		return timeout;
	}
}
}

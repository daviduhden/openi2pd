/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Tunnel.
 *
 * Implements tunnel building, build-response validation and state
 * transitions, the outbound and inbound data paths including zero-hop
 * shortcuts, and the Tunnels manager loop that dispatches inbound
 * messages and manages pools.
 *
 */

#include <string.h>
#include <openssl/crypto.h>
#include "I2PEndian.h"
#include <random>
#include <thread>
#include <algorithm>
#include <vector>
#include "Crypto.h"
#include "Random.h"
#include "Modern.h"
#include "RouterContext.h"
#include "Log.h"
#include "Timestamp.h"
#include "MemoryPressure.h"
#include "I2NPProtocol.h"
#include "Transports.h"
#include "NetDb.hpp"
#include "Config.h"
#include "Profiling.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include <type_traits>
#include "util.h"
#include "ECIESX25519AEADRatchetSession.h"

namespace i2p
{
namespace tunnel
{
	Tunnel::Tunnel (std::shared_ptr<TunnelConfig> config)
		: TunnelBase (config->GetTunnelID (), config->GetNextTunnelID (), config->GetNextIdentHash ())
		, m_Config (config)
		, m_State (eTunnelStatePending)
		, m_FarEndTransports (i2p::data::RouterInfo::eAllTransports)
		, m_IsRecreated (false)
		, m_Latency (UNKNOWN_LATENCY)
		, m_NumBuildRecords (0)
		, m_TestStrikes (0)
	{
	}

	Tunnel::~Tunnel () { }

	TunnelBuildRecordPlan PlanTunnelBuildRecords (int numHops, bool isInbound)
	{
		TunnelBuildRecordPlan plan;
		plan.numHops = numHops;
		// The shuffled record map has exactly numRecords entries and the hop
		// loop indexes it once per real hop. Reject anything the table cannot
		// describe before a single byte is written.
		if (numHops <= 0 || numHops > MAX_NUM_RECORDS) return plan;
		plan.insertPhonyRecord = isInbound && numHops < MAX_NUM_RECORDS;
		const int hopsIncludingPhony = numHops + (plan.insertPhonyRecord ? 1 : 0);
		if (hopsIncludingPhony > MAX_NUM_RECORDS) return plan;
		plan.numRecords = (hopsIncludingPhony <= STANDARD_NUM_RECORDS) ? STANDARD_NUM_RECORDS : MAX_NUM_RECORDS;
		plan.valid = plan.numRecords >= hopsIncludingPhony;
		return plan;
	}

	void Tunnel::Build (uint32_t replyMsgID, std::shared_ptr<OutboundTunnel> outboundTunnel)
	{
		BuildForReplyPool (replyMsgID, outboundTunnel, GetTunnelPool (), i2p::garlic::WrapECIESX25519MessageForRouter);
	}

	void Tunnel::BuildForReplyPool (uint32_t replyMsgID, const std::shared_ptr<OutboundTunnel> & outboundTunnel,
		const std::shared_ptr<TunnelPool> & replyPool, RouterEnvelope wrap)
	{
		const int numHops = m_Config ? m_Config->GetNumHops () : 0;
		const auto plan = PlanTunnelBuildRecords (numHops, m_Config && numHops > 0 && m_Config->IsInbound ());
		if (!plan.valid)
		{
			LogPrint (eLogError, "Tunnel: Cannot build a tunnel with ", numHops, " hops, the build record table holds ",
				MAX_NUM_RECORDS);
			m_NumBuildRecords.store (0, std::memory_order_relaxed);
			SetState (eTunnelStateBuildFailed);
			return; // no message is composed and nothing is sent
		}
		bool completed = false, phony = plan.insertPhonyRecord;
		auto abortBuild = i2p::modern::ScopeExit (
			[&]
			{
				if (completed) return;
				// Provider exceptions must not retain a phony hop or leave the
				// pending tunnel looking like an outstanding usable build.
				if (phony) m_Config->DeletePhonyHop ();
				if (ClaimPendingBuild (eTunnelStateBuildFailed)) m_NumBuildRecords.store (0, std::memory_order_relaxed);
			});
		// Record construction may overlap a client restart. A reply
		// belongs to the service that started this build, even if its
		// destination object is reused after the restart.
		const auto replyDestination = !outboundTunnel && replyPool ? replyPool->GetLocalDestination () : nullptr;
		std::shared_ptr<const void> replyRun;
		if (replyDestination)
			replyRun = replyDestination->ReplyKeyGeneration ();
		else if (!outboundTunnel && !replyPool)
			replyRun = i2p::context.ReplyKeyGeneration ();
		if (plan.insertPhonyRecord) m_Config->CreatePhonyHop ();
		const int numRecords = plan.numRecords;
		auto msg = numRecords <= STANDARD_NUM_RECORDS ? NewI2NPShortMessage () : NewI2NPMessage ();
		if (!msg) return;
		*msg->GetPayload () = static_cast<uint8_t> (numRecords);
		msg->len += numRecords * SHORT_TUNNEL_BUILD_RECORD_SIZE + 1;
		// shuffle records
		std::vector<int> recordIndicies;
		for (int i = 0; i < numRecords; i++) recordIndicies.push_back (i);
		tunnels.Shuffle (recordIndicies.begin (), recordIndicies.end ());
		// create real records
		uint8_t * records = msg->GetPayload () + 1;
		TunnelHopConfig * hop = m_Config->GetFirstHop ();
		int i = 0;
		while (hop)
		{
			uint32_t msgID;
			if (hop->next && hop->next->ident) // we set replyMsgID for last non-phony hop only
				i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (&msgID), sizeof (msgID) });
			else
				msgID = replyMsgID;
			if (i >= numRecords)
			{
				// Unreachable while PlanTunnelBuildRecords() is the only
				// authority, but a corrupted hop chain must never index the
				// record map out of range.
				LogPrint (eLogError, "Tunnel: Hop ", i, " exceeds the ", numRecords, " build records");
				return;
			}
			hop->recordIndex = recordIndicies[i];
			i++;
			if (!hop->CreateBuildRequestRecord (records, static_cast<size_t> (numRecords), msgID))
			{
				// Fail closed: a record that could not be encrypted must not
				// be replaced by random bytes and sent to the next hop.
				LogPrint (eLogWarning, "Tunnel: Cannot create build request record ", hop->recordIndex);
				memset (records, 0, numRecords * SHORT_TUNNEL_BUILD_RECORD_SIZE);
				return; // no message is sent
			}
			hop = hop->next;
		}
		const int hopsWithPhony = plan.numHops + (plan.insertPhonyRecord ? 1 : 0);
		// fill up fake records with random data
		for (int j = hopsWithPhony; j < numRecords; j++)
		{
			int idx = recordIndicies[j];
			i2p::crypto::FillRandomBytes (
				{ records + idx * SHORT_TUNNEL_BUILD_RECORD_SIZE, SHORT_TUNNEL_BUILD_RECORD_SIZE });
		}

		// decrypt real records Peeling order is the reverse of the send
		// order: the last real hop's record is decrypted by every earlier
		// hop, so walking from last-1 to the first and decrypting each later
		// record leaves the last hop able to read its own record. The phony
		// record is removed only after this pass: it must still occupy its
		// shuffled slot while the layers are applied.
		hop = m_Config->GetLastHop ()->prev;
		while (hop)
		{
			// decrypt records after current hop
			TunnelHopConfig * hop1 = hop->next;
			while (hop1)
			{
				hop->DecryptRecord (records, hop1->recordIndex);
				hop1 = hop1->next;
			}
			hop = hop->prev;
		}
		// delete phony hop after encryption
		if (phony)
		{
			m_Config->DeletePhonyHop ();
			phony = false;
		}

		msg->FillI2NPMessageHeader (eI2NPShortTunnelBuild);
		auto s = shared_from_this ();
		msg->onDrop = [s] ()
		{
			if (s->ClaimPendingBuild (eTunnelStateBuildFailed))
				LogPrint (eLogInfo, "I2NP: Tunnel ", s->GetTunnelID (), " request was not sent");
		};

		// send message
		if (outboundTunnel)
		{
			auto ident = m_Config->GetFirstHop () ? m_Config->GetFirstHop ()->ident : nullptr;
			if (!ident) return;
			if (ident->GetIdentHash () != outboundTunnel->GetEndpointIdentHash ())
			{
				// A different endpoint may see only the garlic envelope.
				// A failed wrapper cannot authorize the original STBM.
				msg = wrap (std::move (msg), ident->GetEncryptionPublicKey ());
				if (!msg) return;
			}
			m_BuildSubmittedMs.store (i2p::util::GetMonotonicMilliseconds ());
			m_NumBuildRecords.store (numRecords, std::memory_order_release);
			outboundTunnel->SendTunnelDataMsgTo (GetNextIdentHash (), 0, msg);
			m_BuildHandedOff.store (true);
		}
		else
		{
			if (m_Config->GetLastHop ()
				&& m_Config->GetLastHop ()->ident->GetIdentHash () != m_Config->GetLastHop ()->nextIdent)
			{
				// A detached pool cannot give its reply to the router.
				// Complete registration before transport can return data.
				auto [key, tag] = m_Config->GetLastHop ()->GetGarlicKey ();
				auto cleanse = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (&tag, sizeof (tag)); });
				if (!replyRun) return;
				if (replyPool)
				{
					if (!replyDestination || !replyPool->IsActive () || replyDestination != replyPool->GetLocalDestination ()
						|| !replyDestination->AddECIESx25519Key (key, tag, replyRun)) return;
				}
				else if (!i2p::context.AddECIESx25519Key (key, tag, replyRun))
					return;
			}
			m_BuildSubmittedMs.store (i2p::util::GetMonotonicMilliseconds ());
			m_NumBuildRecords.store (numRecords, std::memory_order_release);
			m_BuildHandedOff.store (i2p::transport::transports.SendMessage (GetNextIdentHash (), msg).valid ());
		}
		completed = true;
	}

	bool Tunnel::HandleTunnelBuildResponse (uint8_t * msg, size_t len)
	{
		// Records were layered in hop order (each creator hop decrypts the
		// records after it, see Build()), so the reply is peeled in reverse:
		// the last hop's record is decrypted first, then the records
		// belonging to the hops before it. The advertised record count and
		// the exact length are checked against what Build() sent, because
		// decrypting a reply of a different size would use the wrong offsets
		// and could accept a forged status byte.
		if (!msg || !len)
		{
			LogPrint (eLogError, "Tunnel: Empty TunnelBuildResponse");
			return false;
		}
		int num = msg[0];
		LogPrint (eLogDebug, "Tunnel: TunnelBuildResponse ", num, " records.");
		if (num > MAX_NUM_RECORDS)
		{
			LogPrint (eLogError, "Tunnel: Too many records in TunnelBuildResponse", num);
			return false;
		}
		if (!m_Config)
		{
			LogPrint (eLogError, "Tunnel: TunnelBuildResponse for a tunnel that already completed its build");
			return false;
		}
		const int sentRecords = m_NumBuildRecords.load (std::memory_order_acquire);
		if (!sentRecords || num != sentRecords)
		{
			// A reply that does not answer the record count we advertised is
			// either stale or forged; decrypting it would use the wrong nonces.
			LogPrint (eLogError, "Tunnel: TunnelBuildResponse declared ", num, " records, request sent ", sentRecords);
			return false;
		}
		const size_t expectedLen = static_cast<size_t> (num) * m_Config->GetRecordSize () + 1;
		if (len != expectedLen)
		{
			LogPrint (eLogError, "Tunnel: TunnelBuildResponse of ", num, " records is ", len, " bytes instead of ",
				expectedLen);
			return false;
		}

		TunnelHopConfig * hop = m_Config->GetLastHop ();
		while (hop)
		{
			// decrypt current hop
			if (hop->recordIndex >= 0 && hop->recordIndex < msg[0])
			{
				if (!hop->DecryptBuildResponseRecord (msg + 1)) return false;
			}
			else
			{
				LogPrint (eLogWarning, "Tunnel: Hop index ", hop->recordIndex, " is out of range");
				return false;
			}

			// decrypt records before current hop
			TunnelHopConfig * hop1 = hop->prev;
			while (hop1)
			{
				auto idx = hop1->recordIndex;
				if (idx >= 0 && idx < num)
					hop->DecryptRecord (msg + 1, idx);
				else
					LogPrint (eLogWarning, "Tunnel: Hop index ", idx, " is out of range");
				hop1 = hop1->prev;
			}
			hop = hop->prev;
		}

		// All hop records authenticated. Measure here so the next
		// management tick cannot round a fast reply up to a second.
		const auto startMs = m_BuildSubmittedMs.load ();
		const auto nowMs = i2p::util::GetMonotonicMilliseconds ();
		if (nowMs >= startMs)
			m_ValidatedResponseMs.store (
				static_cast<uint32_t> (std::clamp<uint64_t> (nowMs - startMs, 1, TUNNEL_CREATION_TIMEOUT * 1000)));
		bool established = true;
		size_t numHops = 0;
		hop = m_Config->GetFirstHop ();
		while (hop)
		{
			uint8_t ret = hop->GetRetCode (msg + 1);
			LogPrint (eLogDebug, "Tunnel: Build response ret code=", (int)ret);
			if (hop->ident)
				i2p::data::UpdateRouterProfile (hop->ident->GetIdentHash (),
					[ret] (std::shared_ptr<i2p::data::RouterProfile> profile)
					{
						if (profile) profile->TunnelBuildResponse (ret);
					});
			if (ret)
				// if any of participants declined the tunnel is not established
				established = false;
			hop = hop->next;
			numHops++;
		}
		if (established)
		{
			// create tunnel decryptions from layer and iv keys in reverse order
			m_Hops.resize (numHops);
			hop = m_Config->GetLastHop ();
			int i = 0;
			while (hop)
			{
				m_Hops[i].ident = hop->ident;
				m_Hops[i].decryption.SetKeys (hop->layerKey, hop->ivKey);
				hop = hop->prev;
				i++;
			}
			m_FarEndTransports = m_Config->GetFarEndTransports ();
			m_Config = nullptr;
		}
		if (established) m_State = eTunnelStateEstablished;
		return established;
	}

	bool Tunnel::LatencyFitsRange (int lowerbound, int upperbound) const
	{
		auto latency = GetMeanLatency ();
		return latency >= lowerbound && latency <= upperbound;
	}

	void Tunnel::EncryptTunnelMsg (std::shared_ptr<const I2NPMessage> in, std::shared_ptr<I2NPMessage> out)
	{
		const uint8_t * inPayload = in->GetPayload () + 4;
		uint8_t * outPayload = out->GetPayload () + 4;
		for (auto & it : m_Hops)
		{
			it.decryption.Decrypt (inPayload, outPayload);
			inPayload = outPayload;
		}
	}

	void Tunnel::SendTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> /* msg */)
	{
		LogPrint (eLogWarning, "Tunnel: Can't send I2NP messages without delivery instructions");
	}

	std::vector<std::shared_ptr<const i2p::data::IdentityEx>> Tunnel::GetPeers () const
	{
		auto peers = GetInvertedPeers ();
		std::reverse (peers.begin (), peers.end ());
		return peers;
	}

	std::vector<std::shared_ptr<const i2p::data::IdentityEx>> Tunnel::GetInvertedPeers () const
	{
		// hops are in inverted order
		std::vector<std::shared_ptr<const i2p::data::IdentityEx>> ret;
		for (const auto & it : m_Hops) ret.push_back (it.ident);
		return ret;
	}

	bool Tunnel::IsEstablished () const
	{
		auto state = m_State.load ();
		return state == eTunnelStateEstablished || state == eTunnelStateTestFailed;
	}

	void Tunnel::SetState (TunnelState state)
	{
		m_State = state;
	}

	bool Tunnel::IsSlow () const
	{
		return LatencyIsKnown ()
			&& m_Latency.load (std::memory_order_relaxed)
			> HIGH_LATENCY_PER_HOP * GetNumHops () + i2p::transport::transports.GetLocalDelay () * 1000;
	}

	void Tunnel::VisitTunnelHops (TunnelHopVisitor v)
	{
		// hops are in inverted order, we must return in direct order
		for (auto it = m_Hops.rbegin (); it != m_Hops.rend (); it++) v ((*it).ident);
	}

	void InboundTunnel::HandleTunnelDataMsg (std::shared_ptr<I2NPMessage> && msg)
	{
		if (msg->GetPayloadLength () != TUNNEL_DATA_MSG_SIZE)
		{
			LogPrint (eLogWarning, "Tunnel: Inbound tunnel message of ", msg->GetPayloadLength (), " bytes instead of ",
				TUNNEL_DATA_MSG_SIZE, ", dropped");
			return;
		}
		// Traffic may promote a tunnel that is still waiting for its first
		// message, but it must never resurrect one the pool has already
		// failed (build failure or the test-strike ladder) or one that is
		// expiring: the pool has dropped those from service and would
		// republish them.
		const auto state = GetState ();
		if (state == eTunnelStatePending || state == eTunnelStateBuildReplyReceived)
		{
			// incoming messages means a tunnel is alive
			SetState (eTunnelStateEstablished);
			auto pool = GetTunnelPool ();
			if (pool)
			{
				// update LeaseSet
				auto dest = pool->GetLocalDestination ();
				if (dest) dest->SetLeaseSetUpdated (true);
			}
		}
		if (!CheckAndStoreIV (msg->GetPayload () + 4))
		{
			LogPrint (eLogWarning, "Tunnel: Dropped replayed inbound tunnel message");
			return;
		}
		EncryptTunnelMsg (msg, msg);
		msg->from = GetSharedFromThis ();
		m_Endpoint.HandleDecryptedTunnelDataMsg (msg);
	}

	void InboundTunnel::SampleThroughput (uint64_t now)
	{
		if (!GetNumHops ()) return;
		const auto previous = m_LastSample.exchange (now, std::memory_order_relaxed);
		const auto cells = m_Endpoint.TakeCheckedCells ();
		if (!previous || now <= previous || now - previous > 60 || now - previous < 5) return;
		const auto rate = static_cast<uint32_t> (cells / (now - previous));
		if (!rate) return;
		// Inbound delivery is a shared lower bound. Outbound
		// offered traffic cannot prove remote delivery.
		VisitTunnelHops (
			[rate, now] (auto peer)
			{
				if (peer)
					if (auto profile = i2p::data::GetRouterProfileIfExists (peer->GetIdentHash ()))
						profile->ObserveTunnel (0, rate, now);
			});
	}

	bool InboundTunnel::Recreate ()
	{
		if (!IsRecreated ())
		{
			auto pool = GetTunnelPool ();
			if (pool)
			{
				SetRecreated (true);
				pool->RecreateInboundTunnel (std::static_pointer_cast<InboundTunnel> (shared_from_this ()));
				return true;
			}
		}
		return false;
	}

	ZeroHopsInboundTunnel::ZeroHopsInboundTunnel ()
		: InboundTunnel (std::make_shared<ZeroHopsTunnelConfig> ())
		, m_NumReceivedBytes (0)
	{
	}

	void ZeroHopsInboundTunnel::SendTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> msg)
	{
		if (msg && ValidateFullI2NPMessage ({ msg->GetBuffer (), msg->GetLength () }, I2NPReadMode::ConvertOpaque))
		{
			m_NumReceivedBytes += msg->GetLength ();
			msg->from = GetSharedFromThis ();
			HandleI2NPMessage (msg);
		}
	}

	TunnelMessageBlock OutboundTunnel::CreateTunnelMessageBlock (const uint8_t * gwHash, uint32_t gwTunnel)
	{
		TunnelMessageBlock block;
		block.tunnelID = 0; // Initialize tunnelID to a default value

		if (gwHash)
		{
			block.hash = gwHash;
			if (gwTunnel)
			{
				block.deliveryType = eDeliveryTypeTunnel;
				block.tunnelID = gwTunnel; // Set tunnelID only if gwTunnel is non-zero
			}
			else
			{
				block.deliveryType = eDeliveryTypeRouter;
			}
		}
		else
		{
			block.deliveryType = eDeliveryTypeLocal;
		}
		return block;
	}

	void OutboundTunnel::SendTunnelDataMsgTo (
		const uint8_t * gwHash, uint32_t gwTunnel, std::shared_ptr<i2p::I2NPMessage> msg)
	{
		auto block = CreateTunnelMessageBlock (gwHash, gwTunnel);
		block.data = msg;
		SendTunnelDataMsgs ({ block });
	}

	void OutboundTunnel::SendTunnelDataMsgs (const std::vector<TunnelMessageBlock> & msgs)
	{
		std::unique_lock<std::mutex> l (m_SendMutex);
		for (auto & it : msgs) m_Gateway.PutTunnelDataMsg (it);
		m_Gateway.SendBuffer ();
	}

	void OutboundTunnel::SendTunnelDataMsgsTo (
		const uint8_t * gwHash, uint32_t gwTunnel, const std::vector<std::shared_ptr<i2p::I2NPMessage>> & msgs)
	{
		auto block = CreateTunnelMessageBlock (gwHash, gwTunnel);
		std::unique_lock<std::mutex> l (m_SendMutex);
		for (auto & it : msgs)
		{
			block.data = it;
			m_Gateway.PutTunnelDataMsg (block);
		}
		m_Gateway.SendBuffer ();
	}

	void OutboundTunnel::HandleTunnelDataMsg (std::shared_ptr<i2p::I2NPMessage> && /* tunnelMsg */)
	{
		LogPrint (eLogError, "Tunnel: Incoming message for outbound tunnel ", GetTunnelID ());
	}

	bool OutboundTunnel::Recreate ()
	{
		if (!IsRecreated ())
		{
			auto pool = GetTunnelPool ();
			if (pool)
			{
				SetRecreated (true);
				pool->RecreateOutboundTunnel (std::static_pointer_cast<OutboundTunnel> (shared_from_this ()));
				return true;
			}
		}
		return false;
	}

	ZeroHopsOutboundTunnel::ZeroHopsOutboundTunnel ()
		: OutboundTunnel (std::make_shared<ZeroHopsTunnelConfig> ())
		, m_NumSentBytes (0)
	{
	}

	void ZeroHopsOutboundTunnel::SendTunnelDataMsgs (const std::vector<TunnelMessageBlock> & msgs)
	{
		for (auto & msg : msgs)
		{
			if (!msg.data) continue;
			m_NumSentBytes += msg.data->GetLength ();
			switch (msg.deliveryType)
			{
			case eDeliveryTypeLocal: HandleI2NPMessage (msg.data); break;
			case eDeliveryTypeTunnel:
				i2p::transport::transports.SendMessage (msg.hash, i2p::CreateTunnelGatewayMsg (msg.tunnelID, msg.data));
				break;
			case eDeliveryTypeRouter: i2p::transport::transports.SendMessage (msg.hash, msg.data); break;
			default: LogPrint (eLogError, "Tunnel: Unknown delivery type ", (int)msg.deliveryType);
			}
		}
	}

	void ZeroHopsOutboundTunnel::SendTunnelDataMsgsTo (
		const uint8_t * gwHash, uint32_t gwTunnel, const std::vector<std::shared_ptr<i2p::I2NPMessage>> & msgs)
	{
		auto block = CreateTunnelMessageBlock (gwHash, gwTunnel);
		std::vector<TunnelMessageBlock> blocks;
		for (auto & it : msgs)
		{
			block.data = it;
			blocks.push_back (block);
		}
		SendTunnelDataMsgs (blocks);
	}

	std::shared_ptr<TunnelConfig> CreateOneHopInboundTunnelConfig (const i2p::data::RouterInfo & router)
	{
		// The far end of an inbound tunnel is its gateway, which is the only
		// hop here, and it accepts connections in the inbound direction.
		return std::make_shared<TunnelConfig> (
			std::vector<std::shared_ptr<const i2p::data::IdentityEx>> { router.GetRouterIdentity () },
			router.GetCompatibleTransports (true));
	}

	std::shared_ptr<TunnelConfig> CreateOneHopOutboundTunnelConfig (
		const i2p::data::RouterInfo & router, uint32_t replyTunnelID, const i2p::data::IdentHash & replyIdent)
	{
		// The far end of an outbound tunnel is the OBEP; it must be paired
		// with the reply tunnel's gateway, so the mask uses the outbound
		// direction.
		return std::make_shared<TunnelConfig> (
			std::vector<std::shared_ptr<const i2p::data::IdentityEx>> { router.GetRouterIdentity () }, replyTunnelID,
			replyIdent, router.GetCompatibleTransports (false));
	}

	std::shared_ptr<TunnelConfig> CreatePairedOutboundTunnelConfig (const InboundTunnel & inbound)
	{
		// The mirror tunnel reuses the same routers in reverse order, so the
		// far end is the same peer and keeps the mask of the inbound tunnel.
		return std::make_shared<TunnelConfig> (inbound.GetInvertedPeers (), inbound.GetNextTunnelID (),
			inbound.GetNextIdentHash (), inbound.GetFarEndTransports ());
	}

	Tunnels tunnels;

	void TunnelBuildWindow::Observe (Time now, uint32_t elapsedMs)
	{
		if (!elapsedMs) return;
		m_Samples[m_Cursor] = { now, std::min<uint32_t> (elapsedMs, TUNNEL_CREATION_TIMEOUT * 1000) };
		m_Cursor = (m_Cursor + 1) % m_Samples.size ();
	}

	void TunnelBuildWindow::Advance (Time now)
	{
		size_t count = 0;
		uint64_t total = 0;
		for (auto & sample : m_Samples)
		{
			if (!sample.ms) continue;
			if (now < sample.observed || now - sample.observed >= std::chrono::seconds (60))
			{
				sample = { };
				continue;
			}
			total += sample.ms;
			++count;
		}
		m_Status.samples = count;
		m_Status.meanMs = count ? static_cast<uint32_t> (total / count) : 0;
		// Java's 75 ms target measures request construction.
		// For network responses use a tenth of the build deadline.
		constexpr size_t targetMs = TUNNEL_CREATION_TIMEOUT * 100;
		const size_t target = count < 4 || m_Status.meanMs <= targetMs
			? MaxSlots
			: std::max<size_t> (1, MaxSlots * targetMs / m_Status.meanMs);
		if (target <= m_Status.limit)
		{
			m_Status.limit = target;
			m_NextIncrease = now + std::chrono::seconds (TUNNEL_POOLS_MANAGE_INTERVAL);
		}
		else if (now >= m_NextIncrease)
		{
			++m_Status.limit;
			m_NextIncrease = now + std::chrono::seconds (TUNNEL_POOLS_MANAGE_INTERVAL);
		}
		m_Status.reason = m_Status.limit < target ? Reason::Recovering
			: target < MaxSlots					  ? Reason::Slow
												  : Reason::Normal;
	}

	TunnelBuildWindow::Status TunnelBuildWindow::Snapshot (size_t ceiling) const
	{
		auto result = m_Status;
		if (ceiling < 2)
		{
			result.limit = 0;
			result.reason = Reason::Lag;
		}
		else
		{
			// Scale only the discretionary slots. Each class
			// retains one slot even at the bandwidth floor.
			const size_t extra = std::min (ceiling - 2, MaxSlots - 1);
			result.limit = 1 + extra * (result.limit - 1) / (MaxSlots - 1);
		}
		return result;
	}

	size_t TunnelBuildStatus::Limit (uint64_t outboundKiB, uint64_t lag, uint32_t uptime)
	{
		if (lag > 2000 && uptime > 300) return 0;
		return static_cast<size_t> (std::clamp<uint64_t> (outboundKiB / 6, 2, TunnelBuildWindow::MaxSlots + 1));
	}

	bool TunnelBuildStatus::Allows (bool exploration) const
	{
		if (pending >= limit || exploratory > pending) return false;
		const auto & window = exploration ? exploratoryWindow : clientWindow;
		return (exploration ? exploratory : pending - exploratory) < std::min (window.limit, limit - 1);
	}

	Tunnels::Tunnels ()
		: m_IsRunning (false)
		, m_Thread (nullptr)
		, m_NumDroppedTunnelMessages (0)
		, m_MaxNumTransitTunnels (DEFAULT_MAX_NUM_TRANSIT_TUNNELS)
		, m_TotalNumSuccesiveTunnelCreations (0)
		, m_TotalNumFailedTunnelCreations (0)
		, // for normal average
		m_TunnelCreationSuccessRate (TCSR_START_VALUE)
		, m_TunnelCreationAttemptsNum (0)
		, m_Rng (i2p::util::GetRngSeed ())
	{
		// Retiring tunnels may update profiles after the worker is joined.
		i2p::data::PrepareProfilesRuntime ();
	}

	Tunnels::~Tunnels ()
	{
		// The Run() thread reads the tunnel pools, so it must be stopped
		// before the exploratory pool is detached.
		Stop ();
		auto exploratoryPool = GetExploratoryPool ();
		m_ExploratoryPool.Store (std::shared_ptr<TunnelPool> { });
		DeleteTunnelPool (exploratoryPool);
	}

	uint32_t Tunnels::GetRng ()
	{
		std::lock_guard<std::mutex> l (m_RngMutex);
		return m_Rng ();
	}

	std::mt19937 Tunnels::GetRngSnapshot () const
	{
		std::lock_guard<std::mutex> l (m_RngMutex);
		return m_Rng;
	}

	std::shared_ptr<TunnelBase> Tunnels::GetTunnel (uint32_t tunnelID)
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		auto it = m_Tunnels.find (tunnelID);
		if (it != m_Tunnels.end ()) return it->second;
		return nullptr;
	}

	bool Tunnels::AddTunnel (std::shared_ptr<TunnelBase> tunnel)
	{
		if (!tunnel) return false;
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		return m_Tunnels.emplace (tunnel->GetTunnelID (), tunnel).second;
	}

	void Tunnels::RemoveTunnel (uint32_t tunnelID)
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		m_Tunnels.erase (tunnelID);
	}

	std::shared_ptr<InboundTunnel> Tunnels::GetPendingInboundTunnel (uint32_t replyMsgID)
	{
		std::lock_guard<std::mutex> l (m_PendingTunnelsMutex);
		return GetPendingTunnel (replyMsgID, m_PendingInboundTunnels);
	}

	std::shared_ptr<OutboundTunnel> Tunnels::GetPendingOutboundTunnel (uint32_t replyMsgID)
	{
		std::lock_guard<std::mutex> l (m_PendingTunnelsMutex);
		return GetPendingTunnel (replyMsgID, m_PendingOutboundTunnels);
	}

	template <class TTunnel>
	std::shared_ptr<TTunnel> Tunnels::GetPendingTunnel (
		uint32_t replyMsgID, const std::map<uint32_t, std::shared_ptr<TTunnel>> & pendingTunnels)
	{
		auto it = pendingTunnels.find (replyMsgID);
		if (it != pendingTunnels.end () && std::chrono::steady_clock::now () < it->second->m_BuildDeadline
			&& it->second->m_NumBuildRecords.load (std::memory_order_acquire) > 0
			&& it->second->ClaimPendingBuild (eTunnelStateBuildReplyReceived))
			return it->second;
		return nullptr;
	}

	template <typename TTunnel>
	std::shared_ptr<TTunnel> Tunnels::GetRandomTunnel (const std::list<std::shared_ptr<TTunnel>> & tunnels)
	{
		if (tunnels.empty ()) return nullptr;
		auto ind = GetRng () % tunnels.size ();
		auto it = tunnels.begin ();
		std::advance (it, ind);
		auto it1 = it;
		// try after
		while (it != tunnels.end ())
		{
			if ((*it)->IsEstablished ()) return *it;
			it++;
		}
		if (ind)
		{
			// try before
			it = tunnels.begin ();
			while (it != it1)
			{
				if ((*it)->IsEstablished ()) return *it;
				it++;
			}
		}
		return nullptr;
	}

	std::shared_ptr<InboundTunnel> Tunnels::GetNextInboundTunnel ()
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		return GetRandomTunnel (m_InboundTunnels);
	}

	std::shared_ptr<OutboundTunnel> Tunnels::GetNextOutboundTunnel ()
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		return GetRandomTunnel (m_OutboundTunnels);
	}

	std::shared_ptr<TunnelPool> Tunnels::CreateTunnelPool (int numInboundHops, int numOutboundHops,
		int numInboundTunnels, int numOutboundTunnels, int inboundVariance, int outboundVariance, bool isHighBandwidth)
	{
		return CreateTunnelPool (numInboundHops, numOutboundHops, numInboundTunnels, numOutboundTunnels,
			inboundVariance, outboundVariance, isHighBandwidth, { }, { });
	}

	std::shared_ptr<TunnelPool> Tunnels::CreateTunnelPool (int numInboundHops, int numOutboundHops,
		int numInboundTunnels, int numOutboundTunnels, int inboundVariance, int outboundVariance, bool isHighBandwidth,
		std::string_view explicitPeers, std::string_view trustedRouters)
	{
		auto pool = std::make_shared<TunnelPool> (numInboundHops, numOutboundHops, numInboundTunnels,
			numOutboundTunnels, inboundVariance, outboundVariance, isHighBandwidth, explicitPeers, trustedRouters);
		// The management thread may start a build as soon as the pool is visible.
		if (!pool->IsActive ()) return pool;
		std::unique_lock<std::mutex> l (m_PoolsMutex);
		m_Pools.push_back (pool);
		return pool;
	}

	void Tunnels::DeleteTunnelPool (std::shared_ptr<TunnelPool> pool)
	{
		if (pool)
		{
			StopTunnelPool (pool);
			{
				std::unique_lock<std::mutex> l (m_PoolsMutex);
				m_Pools.remove (pool);
			}
		}
	}

	void Tunnels::StopTunnelPool (std::shared_ptr<TunnelPool> pool)
	{
		if (pool)
		{
			pool->SetActive (false);
			pool->DetachTunnels ();
		}
	}

	void Tunnels::Start ()
	{
		std::lock_guard lifecycleLock (m_LifecycleMutex);
		// Replacing a joinable thread would call std::terminate, so a second
		// Start() without an intervening Stop() is a no-op. Publish the
		// running state under the admission lock immediately before creating
		// the worker; posts cannot enter until that worker has been created.
		if (m_IsRunning.load (std::memory_order_relaxed) || m_Thread) return;
		try
		{
			m_TransitTunnels.Start ();
			{
				std::lock_guard admissionLock (m_QueueAdmissionMutex);
				{
					std::lock_guard stateLock (m_WorkerStateMutex);
					m_WorkerReady = false;
				}
				m_IsRunning.store (true, std::memory_order_relaxed);
				try
				{
					m_Thread = std::make_unique<std::thread> (std::bind (&Tunnels::Run, this));
				}
				catch (...)
				{
					m_IsRunning.store (false, std::memory_order_relaxed);
					throw;
				}
			}
			// Publish readiness from the worker before returning. The worker
			// cannot be stopped concurrently because Start/Stop serialize on
			// m_LifecycleMutex.
			std::unique_lock stateLock (m_WorkerStateMutex);
			m_WorkerStateChanged.wait (stateLock, [this] { return m_WorkerReady; });
		}
		catch (...)
		{
			m_TransitTunnels.Stop ();
			throw;
		}
	}

	void Tunnels::Stop ()
	{
		std::lock_guard lifecycleLock (m_LifecycleMutex);
		{
			std::lock_guard admissionLock (m_QueueAdmissionMutex);
			m_IsRunning.store (false, std::memory_order_relaxed);
		}
		// Stop the transit worker first: it is the only producer that can add
		// transit tunnels to m_Tunnels from its own thread.
		m_TransitTunnels.Stop ();
		m_Queue.WakeForStop ();
		if (m_Thread)
		{
			if (m_Thread->joinable ()) m_Thread->join ();
			m_Thread.reset ();
		}
		{
			std::lock_guard stateLock (m_WorkerStateMutex);
			m_WorkerReady = false;
		}
		// Any messages left after the worker exits belong to the stopped
		// instance and must not be dispatched after a later Start().
		std::list<std::shared_ptr<I2NPMessage>> staleMessages;
		m_Queue.GetWholeQueue (staleMessages);

		// The exploratory pool is created lazily by the tunnel worker. Remove
		// it as part of Stop() so a later Start() builds a fresh pool and an
		// administrative reader cannot observe a stopped worker's pool.
		auto exploratoryPool = m_ExploratoryPool.Exchange (std::shared_ptr<TunnelPool> { });
		if (exploratoryPool) DeleteTunnelPool (exploratoryPool);

		// Drop every runtime reference so a later Start() cannot observe ids
		// from the previous instance. Pools keep their configuration and will
		// rebuild their tunnels once the worker runs again.
		std::vector<std::shared_ptr<TunnelPool>> pools;
		{
			std::lock_guard<std::mutex> l (m_PoolsMutex);
			pools.assign (m_Pools.begin (), m_Pools.end ());
		}
		for (auto & pool : pools)
			if (pool) pool->DetachTunnels ();

		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			m_InboundTunnels.clear ();
			m_OutboundTunnels.clear ();
			m_Tunnels.clear ();
		}
		{
			std::lock_guard<std::mutex> l (m_PendingTunnelsMutex);
			m_PendingInboundTunnels.clear ();
			m_PendingOutboundTunnels.clear ();
			m_LastClientBuild.reset ();
			m_BuildLagMs = m_BuildDeferrals = 0;
			m_ClientWindow = { };
			m_ExploratoryWindow = { };
		}
	}

	void Tunnels::Run ()
	{
		// Single worker thread: every tunnel/pool map mutation for this
		// manager happens here (transit tunnels are added from the TBM thread
		// through AddTransitTunnel, which takes the same locks). One queue
		// drain is processed in arrival order, with two optimisations that
		// are load-bearing: consecutive messages for the same tunnel reuse
		// the previous lookup, and the per-tunnel outbound buffer is flushed
		// before switching to another tunnel, so a batch keeps its ordering
		// on the wire. A drain keeps pulling until MAX_TUNNEL_MSGS_BATCH_SIZE
		// to avoid re-entering Wait() per message.
		i2p::util::SetThreadName ("Tunnels");
		// Queue dispatch only depends on this manager's own state. Managed
		// work below is gated explicitly by transports.IsOnline() and the
		// NetDb bootstrap check, so no startup sleep is needed. Publish
		// readiness once the loop can observe WakeForStop immediately.
		{
			std::lock_guard stateLock (m_WorkerStateMutex);
			m_WorkerReady = true;
		}
		m_WorkerStateChanged.notify_all ();

		uint64_t lastTs = 0, lastPoolsTs = 0, lastMemoryPoolTs = 0;
		auto nextWake = std::chrono::steady_clock::now () + std::chrono::seconds (1);
		std::list<std::shared_ptr<I2NPMessage>> msgs;
		while (m_IsRunning.load (std::memory_order_relaxed))
		{
			try
			{
				const auto queueReady = m_Queue.WaitForData (std::chrono::seconds (1), m_IsRunning);
				if (!m_IsRunning.load (std::memory_order_relaxed)) break;
				if (queueReady)
				{
					m_Queue.GetWholeQueue (msgs);
					auto mts = i2p::util::GetMillisecondsSinceEpoch ();
					int numMsgs = 0;
					uint32_t prevTunnelID = 0, tunnelID = 0;
					std::shared_ptr<TunnelBase> prevTunnel;
					while (!msgs.empty ())
					{
						auto msg = msgs.front ();
						msgs.pop_front ();
						if (!msg || msg->IsExpired (mts)) continue;
						std::shared_ptr<TunnelBase> tunnel;
						uint8_t typeID = msg->GetTypeID ();
						switch (typeID)
						{
						case eI2NPTunnelData:
						case eI2NPTunnelGateway:
						{
							if (msg->GetPayloadLength () < 4)
							{
								LogPrint (
									eLogError, "Tunnel: Truncated tunnel message, length ", msg->GetPayloadLength ());
								break;
							}
							tunnelID = bufbe32toh (msg->GetPayload ());
							if (tunnelID == prevTunnelID)
								tunnel = prevTunnel;
							else if (prevTunnel)
								prevTunnel->FlushTunnelDataMsgs ();

							if (!tunnel) tunnel = GetTunnel (tunnelID);
							if (tunnel)
							{
								if (typeID == eI2NPTunnelData)
									tunnel->HandleTunnelDataMsg (std::move (msg));
								else // tunnel gateway assumed
									HandleTunnelGatewayMsg (tunnel, msg);
							}
							else
								LogPrint (eLogWarning, "Tunnel: Tunnel not found, tunnelID=", tunnelID,
									" previousTunnelID=", prevTunnelID, " type=", (int)typeID);

							break;
						}
						case eI2NPShortTunnelBuild: HandleShortTunnelBuildMsg (msg); break;
						case eI2NPVariableTunnelBuild: HandleVariableTunnelBuildMsg (msg); break;
						case eI2NPShortTunnelBuildReply: HandleTunnelBuildReplyMsg (msg, true); break;
						case eI2NPVariableTunnelBuildReply: HandleTunnelBuildReplyMsg (msg, false); break;
						case eI2NPTunnelBuild:
						case eI2NPTunnelBuildReply:
							LogPrint (eLogWarning, "Tunnel: TunnelBuild is too old for ECIES router");
							break;
						default: LogPrint (eLogWarning, "Tunnel: Unexpected message type ", (int)typeID);
						}

						prevTunnelID = tunnelID;
						prevTunnel = tunnel;
						numMsgs++;

						if (msgs.empty ())
						{
							if (numMsgs < MAX_TUNNEL_MSGS_BATCH_SIZE && !m_Queue.IsEmpty ())
								m_Queue.GetWholeQueue (msgs); // try more
							else if (tunnel)
								tunnel->FlushTunnelDataMsgs (); // otherwise flush last
						}
					}
				}

				// Exclude the queue's normal one-second idle wait.
				// Expire reservations even while disconnected.
				const auto now = std::chrono::steady_clock::now ();
				{
					std::lock_guard lock (m_PendingTunnelsMutex);
					m_BuildLagMs = now > nextWake
						? static_cast<uint64_t> (
							  std::chrono::duration_cast<std::chrono::milliseconds> (now - nextWake).count ())
						: 0;
				}
				nextWake = now + std::chrono::seconds (1);
				ManagePendingTunnels (now);
				if (i2p::transport::transports.IsOnline ())
				{
					uint64_t ts = i2p::util::GetSecondsSinceEpoch ();
					// Keep maintenance alive while bootstrap waits on
					// the network. Do not retry builds against a
					// partially imported initial peer set.
					const bool ready = !i2p::data::netdb.IsBootstrapping ();
					if (ready && (ts - lastTs >= TUNNEL_MANAGE_INTERVAL || ts + TUNNEL_MANAGE_INTERVAL < lastTs))
					{
						ManageTunnels (ts);
						lastTs = ts;
					}
					if (ready
						&& (ts - lastPoolsTs >= TUNNEL_POOLS_MANAGE_INTERVAL
							|| ts + TUNNEL_POOLS_MANAGE_INTERVAL < lastPoolsTs))
					{
						ManageTunnelPools (ts);
						lastPoolsTs = ts;
					}
					if ((i2p::util::RouterMemoryPressure ().Current () >= i2p::util::MemoryPressure::Elevated
							&& ts - lastMemoryPoolTs >= 10)
						|| ts - lastMemoryPoolTs >= TUNNEL_MEMORY_POOL_MANAGE_INTERVAL
						|| ts + TUNNEL_MEMORY_POOL_MANAGE_INTERVAL < lastMemoryPoolTs)
					{
						m_I2NPTunnelEndpointMessagesMemoryPool.CleanUpMt ();
						m_I2NPTunnelMessagesMemoryPool.CleanUpMt ();
						lastMemoryPoolTs = ts;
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
				LogPrint (eLogError, "Tunnel: Runtime exception: ", ex.what ());
			}
		}
	}

	void Tunnels::HandleTunnelGatewayMsg (std::shared_ptr<TunnelBase> tunnel, std::shared_ptr<I2NPMessage> msg)
	{
		if (!tunnel)
		{
			LogPrint (eLogError, "Tunnel: Missing tunnel for gateway");
			return;
		}
		if (msg->GetPayloadLength () < TUNNEL_GATEWAY_HEADER_SIZE)
		{
			LogPrint (eLogError, "Tunnel: Truncated gateway header, length ", msg->GetPayloadLength ());
			return;
		}
		const uint8_t * payload = msg->GetPayload ();
		uint16_t len = bufbe16toh (payload + TUNNEL_GATEWAY_HEADER_LENGTH_OFFSET);
		if (len < I2NP_HEADER_SIZE || msg->offset + I2NP_HEADER_SIZE + TUNNEL_GATEWAY_HEADER_SIZE + len > msg->len)
		{
			LogPrint (eLogError, "Tunnel: Gateway payload ", (int)len, " exceeds message length ", (int)msg->len);
			return;
		}
		// Validate the contained I2NP expiration as well as the wrapper. Java
		// TunnelDispatcher checks both against the same clock-skew window.
		const uint8_t * inner = payload + TUNNEL_GATEWAY_HEADER_SIZE;
		if (!ValidateFullI2NPMessage ({ inner, len }, I2NPReadMode::ForwardOpaque)) return;
		const uint64_t innerExpiration = bufbe64toh (inner + I2NP_HEADER_EXPIRATION_OFFSET);
		const uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
		if (now > innerExpiration + I2NP_MESSAGE_CLOCK_SKEW || now < innerExpiration - 3 * I2NP_MESSAGE_CLOCK_SKEW)
		{
			LogPrint (eLogWarning, "Tunnel: Gateway inner I2NP message is expired or too far in the future");
			return;
		}
		// we make payload as new I2NP message to send
		msg->offset += I2NP_HEADER_SIZE + TUNNEL_GATEWAY_HEADER_SIZE;
		msg->len = msg->offset + len;
		auto typeID = msg->GetTypeID ();
		LogPrint (eLogDebug, "Tunnel: Gateway of ", (int)len, " bytes for tunnel ", tunnel->GetTunnelID (),
			", msg type ", (int)typeID);

		tunnel->SendTunnelDataMsg (msg);
	}

	void Tunnels::HandleShortTunnelBuildMsg (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg) return;
		auto tunnel = GetPendingInboundTunnel (msg->GetMsgID ()); // replyMsgID
		if (tunnel)
		{
			// endpoint of inbound tunnel
			LogPrint (eLogDebug, "Tunnel: ShortTunnelBuild reply for tunnel ", tunnel->GetTunnelID ());
			if (tunnel->HandleTunnelBuildResponse (msg->GetPayload (), msg->GetPayloadLength ()))
			{
				LogPrint (eLogInfo, "Tunnel: Inbound tunnel ", tunnel->GetTunnelID (), " has been created");
				tunnel->SetState (eTunnelStateEstablished);
				AddInboundTunnel (tunnel);
			}
			else
			{
				LogPrint (eLogInfo, "Tunnel: Inbound tunnel ", tunnel->GetTunnelID (), " has been declined");
				tunnel->SetState (eTunnelStateBuildFailed);
			}
			return;
		}
		else
			m_TransitTunnels.PostTransitTunnelBuildMsg (std::move (msg));
	}

	void Tunnels::HandleVariableTunnelBuildMsg (std::shared_ptr<I2NPMessage> msg)
	{
		auto tunnel = GetPendingInboundTunnel (msg->GetMsgID ()); // replyMsgID
		if (tunnel)
		{
			// endpoint of inbound tunnel
			LogPrint (eLogDebug, "Tunnel: VariableTunnelBuild reply for tunnel ", tunnel->GetTunnelID ());
			if (tunnel->HandleTunnelBuildResponse (msg->GetPayload (), msg->GetPayloadLength ()))
			{
				LogPrint (eLogInfo, "Tunnel: Inbound tunnel ", tunnel->GetTunnelID (), " has been created");
				tunnel->SetState (eTunnelStateEstablished);
				AddInboundTunnel (tunnel);
			}
			else
			{
				LogPrint (eLogInfo, "Tunnel: Inbound tunnel ", tunnel->GetTunnelID (), " has been declined");
				tunnel->SetState (eTunnelStateBuildFailed);
			}
		}
		else
			m_TransitTunnels.PostTransitTunnelBuildMsg (std::move (msg));
	}

	void Tunnels::HandleTunnelBuildReplyMsg (std::shared_ptr<I2NPMessage> msg, bool /* isShort */)
	{
		auto tunnel = GetPendingOutboundTunnel (msg->GetMsgID ()); // replyMsgID
		if (tunnel)
		{
			// reply for outbound tunnel
			LogPrint (eLogDebug, "Tunnel: TunnelBuildReply for tunnel ", tunnel->GetTunnelID ());
			if (tunnel->HandleTunnelBuildResponse (msg->GetPayload (), msg->GetPayloadLength ()))
			{
				LogPrint (eLogInfo, "Tunnel: Outbound tunnel ", tunnel->GetTunnelID (), " has been created");
				tunnel->SetState (eTunnelStateEstablished);
				AddOutboundTunnel (tunnel);
			}
			else
			{
				LogPrint (eLogInfo, "Tunnel: Outbound tunnel ", tunnel->GetTunnelID (), " has been declined");
				tunnel->SetState (eTunnelStateBuildFailed);
			}
		}
		else
			LogPrint (eLogWarning, "Tunnel: Pending tunnel for message ", msg->GetMsgID (), " not found");
	}

	void Tunnels::ManageTunnels (uint64_t ts)
	{
		std::vector<std::shared_ptr<Tunnel>> tunnelsToRecreate;
		ManageInboundTunnels (ts, tunnelsToRecreate);
		ManageOutboundTunnels (ts, tunnelsToRecreate);
		// rec-create in random order
		if (!tunnelsToRecreate.empty ())
		{
			if (tunnelsToRecreate.size () > 1) Shuffle (tunnelsToRecreate.begin (), tunnelsToRecreate.end ());
			for (auto & it : tunnelsToRecreate)
			{
				const auto pool = it->GetTunnelPool ();
				if (pool && pool->IsActive () && (!it->GetNumHops () || CanStartBuild (pool.get ()))) it->Recreate ();
			}
		}
	}

	void Tunnels::ManagePendingTunnels (std::chrono::steady_clock::time_point now)
	{
		std::lock_guard<std::mutex> l (m_PendingTunnelsMutex);
		ManagePendingTunnels (m_PendingInboundTunnels, now);
		ManagePendingTunnels (m_PendingOutboundTunnels, now);
		m_ClientWindow.Advance (now);
		m_ExploratoryWindow.Advance (now);
	}

	template <class PendingTunnels>
	void Tunnels::ManagePendingTunnels (PendingTunnels & pendingTunnels, std::chrono::steady_clock::time_point now)
	{
		// check pending tunnel. delete failed or timeout
		for (auto it = pendingTunnels.begin (); it != pendingTunnels.end ();)
		{
			auto tunnel = it->second;
			auto pool = tunnel->GetTunnelPool ();
			auto & window = tunnel->m_ExploratoryBuild ? m_ExploratoryWindow : m_ClientWindow;
			switch (tunnel->GetState ())
			{
			case eTunnelStatePending:
				if (now >= tunnel->m_BuildDeadline)
				{
					LogPrint (eLogDebug, "Tunnel: Pending build request ", it->first, " timeout, deleted");
					// update stats
					auto config = tunnel->GetTunnelConfig ();
					if (config)
					{
						auto numHops = config->GetNumHops ();
						auto hop = config->GetFirstHop ();
						while (hop)
						{
							if (hop->ident)
								i2p::data::UpdateRouterProfile (hop->ident->GetIdentHash (),
									[numHops] (std::shared_ptr<i2p::data::RouterProfile> profile)
									{
										if (profile) profile->TunnelNonReplied (numHops);
									});
							hop = hop->next;
						}
					}
					// delete
					it = pendingTunnels.erase (it);
					if (tunnel->m_BuildHandedOff.load ()) window.Observe (now, TUNNEL_CREATION_TIMEOUT * 1000);
					FailedTunnelCreation ();
					if (pool) pool->TunnelBuildFailed ();
				}
				else
					++it;
				break;
			case eTunnelStateBuildFailed:
				LogPrint (eLogDebug, "Tunnel: Pending build request ", it->first, " failed, deleted");
				it = pendingTunnels.erase (it);
				window.Observe (now, tunnel->m_ValidatedResponseMs.load ());
				FailedTunnelCreation ();
				if (pool) pool->TunnelBuildFailed ();
				break;
			case eTunnelStateBuildReplyReceived:
				// A thrown reply handler cannot hold a slot forever.
				if (now < tunnel->m_BuildDeadline)
					++it;
				else
				{
					it = pendingTunnels.erase (it);
					FailedTunnelCreation ();
					if (pool) pool->TunnelBuildFailed ();
				}
				break;
			default:
				// success
				it = pendingTunnels.erase (it);
				window.Observe (now, tunnel->m_ValidatedResponseMs.load ());
				SuccesiveTunnelCreation ();
				if (pool) pool->TunnelBuildSucceeded ();
			}
		}
	}

	void Tunnels::ManageOutboundTunnels (uint64_t ts, std::vector<std::shared_ptr<Tunnel>> & toRecreate)
	{
		// The list is snapshotted under m_TunnelsMutex and mutated
		// afterwards, because TunnelExpired()/AcceptsOutboundLength() reach
		// into the owning pool and must not run under the tunnel map lock.
		// Recreation is queued rather than started here so ManageTunnels()
		// can shuffle the batch; only tunnels whose hop count still matches a
		// possibly reconfigured pool are recreated, so an old-shape tunnel is
		// allowed to expire instead of being replaced by another old shape.
		// The tunnel is marked expiring before its last few minutes, which is
		// what removes it from selection.
		size_t numEstablishedOutboundTunnels = 0;
		std::vector<std::shared_ptr<OutboundTunnel>> snapshot;
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			snapshot.assign (m_OutboundTunnels.begin (), m_OutboundTunnels.end ());
		}
		std::vector<std::shared_ptr<OutboundTunnel>> expired;
		for (const auto & tunnel : snapshot)
		{
			if (tunnel->IsFailed () || ts > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT
				|| ts + TUNNEL_EXPIRATION_TIMEOUT < tunnel->GetCreationTime ())
			{
				LogPrint (eLogDebug, "Tunnel: Tunnel with id ", tunnel->GetTunnelID (), " expired or failed");
				auto pool = tunnel->GetTunnelPool ();
				if (pool) pool->TunnelExpired (tunnel);
				expired.push_back (tunnel);
			}
			else
			{
				if (tunnel->IsEstablished ())
				{
					if (!tunnel->IsRecreated ()
						&& ts + TUNNEL_RECREATION_THRESHOLD > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT)
					{
						auto pool = tunnel->GetTunnelPool ();
						// let it die if the tunnel pool has been reconfigured and this is
						// old
						if (pool && pool->AcceptsOutboundLength (tunnel->GetNumHops ())) toRecreate.push_back (tunnel);
					}
					if (ts + TUNNEL_EXPIRATION_THRESHOLD > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT)
						tunnel->SetState (eTunnelStateExpiring);
					numEstablishedOutboundTunnels++;
				}
			}
		}
		if (!expired.empty ())
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			for (const auto & tunnel : expired) m_OutboundTunnels.remove (tunnel);
		}

		if (numEstablishedOutboundTunnels < 3)
		{
			// trying to create one more outbound tunnel
			auto inboundTunnel = GetNextInboundTunnel ();
			auto router = i2p::transport::transports.RoutesRestricted ()
				? i2p::transport::transports.GetRestrictedPeer ()
				: i2p::data::netdb.GetRandomRouter (
					  i2p::context.GetSharedRouterInfo (), false, true, false); // reachable by us
			if (!inboundTunnel || !router) return;
			ComponentEvent (DiagnosticComponent::Tunnel, eLogDebug, "Tunnel: Creating one hop outbound tunnel");
			CreateTunnel<OutboundTunnel> (CreateOneHopOutboundTunnelConfig (*router, inboundTunnel->GetNextTunnelID (),
											  inboundTunnel->GetNextIdentHash ()),
				nullptr);
		}
	}

	void Tunnels::ManageInboundTunnels (uint64_t ts, std::vector<std::shared_ptr<Tunnel>> & toRecreate)
	{
		size_t numEstablishedInboundTunnels = 0;
		std::vector<std::shared_ptr<InboundTunnel>> snapshot;
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			snapshot.assign (m_InboundTunnels.begin (), m_InboundTunnels.end ());
		}
		std::vector<std::shared_ptr<InboundTunnel>> expired;
		for (const auto & tunnel : snapshot)
		{
			if (tunnel->IsFailed () || ts > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT
				|| ts + TUNNEL_EXPIRATION_TIMEOUT < tunnel->GetCreationTime ())
			{
				LogPrint (eLogDebug, "Tunnel: Tunnel with id ", tunnel->GetTunnelID (), " expired or failed");
				auto pool = tunnel->GetTunnelPool ();
				if (pool) pool->TunnelExpired (tunnel);
				RemoveTunnel (tunnel->GetTunnelID ());
				expired.push_back (tunnel);
			}
			else
			{
				if (tunnel->IsEstablished ())
				{
					if (!tunnel->IsRecreated ()
						&& ts + TUNNEL_RECREATION_THRESHOLD > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT)
					{
						auto pool = tunnel->GetTunnelPool ();
						// let it die if the tunnel pool was reconfigured and has
						// different number of hops
						if (pool && pool->AcceptsInboundLength (tunnel->GetNumHops ())) toRecreate.push_back (tunnel);
					}

					if (ts + TUNNEL_EXPIRATION_THRESHOLD > tunnel->GetCreationTime () + TUNNEL_EXPIRATION_TIMEOUT)
						tunnel->SetState (eTunnelStateExpiring);
					else // we don't need to cleanup expiring tunnels
						tunnel->Cleanup ();
					numEstablishedInboundTunnels++;
				}
			}
		}
		if (!expired.empty ())
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			for (const auto & tunnel : expired) m_InboundTunnels.remove (tunnel);
		}

		if (!numEstablishedInboundTunnels)
		{
			ComponentEvent (DiagnosticComponent::Tunnel, eLogDebug, "Tunnel: Creating zero hops inbound tunnel");
			CreateZeroHopsInboundTunnel (nullptr);
			CreateZeroHopsOutboundTunnel (nullptr);
			if (!GetExploratoryPool ())
			{
				int ibLen;
				i2p::config::GetOption ("exploratory.inbound.length", ibLen);
				int obLen;
				i2p::config::GetOption ("exploratory.outbound.length", obLen);
				int ibNum;
				i2p::config::GetOption ("exploratory.inbound.quantity", ibNum);
				int obNum;
				i2p::config::GetOption ("exploratory.outbound.quantity", obNum);
				auto exploratoryPool = CreateTunnelPool (ibLen, obLen, ibNum, obNum, 0, 0, false);
				exploratoryPool->SetLocalDestination (i2p::context.GetSharedDestination ());
				m_ExploratoryPool.Store (std::move (exploratoryPool));
			}
			return;
		}

		bool hasOutboundTunnels = false;
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			hasOutboundTunnels = !m_OutboundTunnels.empty ();
		}
		if (!hasOutboundTunnels || numEstablishedInboundTunnels < 3)
		{
			// trying to create one more inbound tunnel
			auto router = i2p::transport::transports.RoutesRestricted ()
				? i2p::transport::transports.GetRestrictedPeer ()
				:
				// should be reachable by us because we send build request directly
				i2p::data::netdb.GetRandomRouter (i2p::context.GetSharedRouterInfo (), false, true, false);
			if (!router)
			{
				LogPrint (eLogWarning, "Tunnel: Can't find any router, skip creating tunnel");
				return;
			}
			ComponentEvent (DiagnosticComponent::Tunnel, eLogDebug, "Tunnel: Creating one hop inbound tunnel");
			CreateTunnel<InboundTunnel> (CreateOneHopInboundTunnelConfig (*router), nullptr);
		}
	}

	std::vector<std::shared_ptr<TunnelPool>> Tunnels::GetBuildOrder ()
	{
		// Snapshot the pool list so a slow pool cannot block
		// CreateTunnelPool() or DeleteTunnelPool() from a destination thread.
		std::vector<std::shared_ptr<TunnelPool>> pools;
		{
			std::lock_guard<std::mutex> l (m_PoolsMutex);
			pools.assign (m_Pools.begin (), m_Pools.end ());
		}
		// Start after the last client that actually obtained a
		// slot. Full rounds cannot advance the cursor past waiters.
		std::shared_ptr<TunnelPool> last;
		{
			std::lock_guard lock (m_PendingTunnelsMutex);
			last = m_LastClientBuild.lock ();
		}
		if (last)
		{
			auto cursor = std::ranges::find (pools, last);
			if (cursor != pools.end ()) std::rotate (pools.begin (), cursor + 1, pools.end ());
		}
		return pools;
	}

	void Tunnels::ManageTunnelPools (uint64_t ts)
	{
		for (auto & pool : GetBuildOrder ())
		{
			if (pool && pool->IsActive ()) pool->ManageTunnels (ts);
		}
	}

	bool Tunnels::PostTunnelData (std::shared_ptr<I2NPMessage> msg)
	{
		if (!msg) return false;
		std::lock_guard admissionLock (m_QueueAdmissionMutex);
		if (!m_IsRunning.load (std::memory_order_relaxed)) return false;
		if (!m_Queue.PutIfBelow (std::move (msg), TUNNEL_MESSAGE_QUEUE_MAX_SIZE))
		{
			// A stalled worker must not let a transport thread grow the queue
			// without limit. Drop and count; the sender has no retry contract.
			m_NumDroppedTunnelMessages.fetch_add (1, std::memory_order_relaxed);
			return false;
		}
		return true;
	}

	bool Tunnels::PostTunnelData (std::list<std::shared_ptr<I2NPMessage>> & msgs)
	{
		std::lock_guard admissionLock (m_QueueAdmissionMutex);
		if (!m_IsRunning.load (std::memory_order_relaxed))
		{
			msgs.clear ();
			return false;
		}
		bool accepted = false;
		for (auto & msg : msgs)
		{
			if (!msg) continue;
			if (m_Queue.PutIfBelow (std::move (msg), TUNNEL_MESSAGE_QUEUE_MAX_SIZE))
				accepted = true;
			else
				m_NumDroppedTunnelMessages.fetch_add (1, std::memory_order_relaxed);
		}
		// The list overload consumes its input on both accepted and rejected
		// posts; a partial admission is still a successful post.
		msgs.clear ();
		return accepted;
	}

	template <class TTunnel>
	std::shared_ptr<TTunnel> Tunnels::CreateTunnel (std::shared_ptr<TunnelConfig> config,
		std::shared_ptr<TunnelPool> pool, std::shared_ptr<OutboundTunnel> outboundTunnel,
		std::shared_ptr<TunnelPool> owner)
	{
		auto newTunnel = std::make_shared<TTunnel> (config);
		newTunnel->SetTunnelPool (owner ? owner : pool);
		uint32_t replyMsgID;
		i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (&replyMsgID), sizeof (replyMsgID) });
		if (!AddPendingTunnel (replyMsgID, newTunnel)) return nullptr;
		try
		{
			newTunnel->BuildForReplyPool (
				replyMsgID, outboundTunnel, pool, i2p::garlic::WrapECIESX25519MessageForRouter);
		}
		catch (...)
		{
			// Publication must precede send so a synchronous reply can match.
			// Retire only this attempt if framing/provider work aborts.
			std::shared_ptr<Tunnel> retired;
			{
				std::lock_guard<std::mutex> lock (m_PendingTunnelsMutex);
				auto retireAttempt = [&] (auto & pending)
				{
					auto entry = pending.find (replyMsgID);
					if (entry != pending.end ()
						&& static_cast<const Tunnel *> (entry->second.get ())
							== static_cast<const Tunnel *> (newTunnel.get ()))
					{
						retired = std::move (entry->second);
						pending.erase (entry);
					}
				};
				retireAttempt (m_PendingInboundTunnels);
				retireAttempt (m_PendingOutboundTunnels);
			}
			// The detached owner and all final destructors run without the
			// pending-map mutex. Preserve the original provider exception.
			throw;
		}
		return newTunnel;
	}

	std::shared_ptr<InboundTunnel> Tunnels::CreateInboundTunnel (std::shared_ptr<TunnelConfig> config,
		std::shared_ptr<TunnelPool> pool, std::shared_ptr<OutboundTunnel> outboundTunnel)
	{
		if (pool && !pool->IsActive ()) return nullptr;
		if (config)
			return CreateTunnel<InboundTunnel> (config, pool, outboundTunnel);
		else
			return CreateZeroHopsInboundTunnel (pool);
	}

	std::shared_ptr<OutboundTunnel> Tunnels::CreateOutboundTunnel (
		std::shared_ptr<TunnelConfig> config, std::shared_ptr<TunnelPool> replyPool, std::shared_ptr<TunnelPool> owner)
	{
		if ((owner && !owner->IsActive ()) || (replyPool && !replyPool->IsActive ())) return nullptr;
		if (config)
			return CreateTunnel<OutboundTunnel> (config, replyPool, nullptr, owner);
		else
			return CreateZeroHopsOutboundTunnel (owner ? owner : replyPool);
	}

	TunnelBuildStatus Tunnels::GetBuildStatusLocked () const
	{
		TunnelBuildStatus status;
		status.lagMs = m_BuildLagMs;
		status.deferred = m_BuildDeferrals;
		status.limit
			= TunnelBuildStatus::Limit (i2p::context.GetBandwidthLimit (), status.lagMs, i2p::context.GetUptime ());
		status.clientWindow = m_ClientWindow.Snapshot (status.limit);
		status.exploratoryWindow = m_ExploratoryWindow.Snapshot (status.limit);
		status.limit = std::min (status.limit, status.clientWindow.limit + status.exploratoryWindow.limit);
		auto count = [&] (const auto & pending)
		{
			for (const auto & entry : pending)
			{
				if (entry.second->m_ExploratoryBuild) ++status.exploratory;
				++status.pending;
			}
		};
		count (m_PendingInboundTunnels);
		count (m_PendingOutboundTunnels);
		return status;
	}

	TunnelBuildStatus Tunnels::GetBuildStatus () const
	{
		std::lock_guard lock (m_PendingTunnelsMutex);
		return GetBuildStatusLocked ();
	}

	bool Tunnels::CanStartBuild (const TunnelPool * pool)
	{
		const auto exploratory = GetExploratoryPool ();
		std::lock_guard lock (m_PendingTunnelsMutex);
		if (pool && !pool->IsActive ()) return false;
		if (GetBuildStatusLocked ().Allows (!pool || pool == exploratory.get ())) return true;
		++m_BuildDeferrals;
		return false;
	}

	template <class TTunnel>
	bool Tunnels::AddPendingTunnel (uint32_t replyMsgID, const std::shared_ptr<TTunnel> & tunnel)
	{
		const auto pool = tunnel->GetTunnelPool ();
		const auto exploratory = GetExploratoryPool ();
		const bool exploration = !pool || pool == exploratory;
		std::lock_guard lock (m_PendingTunnelsMutex);
		if (pool && !pool->IsActive ()) return false;
		// Each map node owns one reservation. A collision never
		// overwrites another build, even across directions.
		if (!GetBuildStatusLocked ().Allows (exploration) || m_PendingInboundTunnels.contains (replyMsgID)
			|| m_PendingOutboundTunnels.contains (replyMsgID))
		{
			++m_BuildDeferrals;
			return false;
		}
		tunnel->m_ExploratoryBuild = exploration;
		if constexpr (std::is_same_v<TTunnel, InboundTunnel>)
			m_PendingInboundTunnels.emplace (replyMsgID, tunnel);
		else
			m_PendingOutboundTunnels.emplace (replyMsgID, tunnel);
		if (!exploration) m_LastClientBuild = pool;
		return true;
	}

	void Tunnels::AddOutboundTunnel (std::shared_ptr<OutboundTunnel> newTunnel)
	{
		// we don't need to insert it to m_Tunnels
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			m_OutboundTunnels.push_back (newTunnel);
		}
		auto pool = newTunnel->GetTunnelPool ();
		if (pool && pool->IsActive ())
			pool->TunnelCreated (newTunnel);
		else
			newTunnel->SetTunnelPool (nullptr);
	}

	void Tunnels::AddInboundTunnel (std::shared_ptr<InboundTunnel> newTunnel)
	{
		if (AddTunnel (newTunnel))
		{
			{
				std::lock_guard<std::mutex> l (m_TunnelsMutex);
				m_InboundTunnels.push_back (newTunnel);
			}
			auto pool = newTunnel->GetTunnelPool ();
			if (!pool)
			{
				// build symmetric outbound tunnel with the same far end
				CreateTunnel<OutboundTunnel> (
					CreatePairedOutboundTunnelConfig (*newTunnel), nullptr, GetNextOutboundTunnel ());
			}
			else
			{
				if (pool->IsActive ())
					pool->TunnelCreated (newTunnel);
				else
					newTunnel->SetTunnelPool (nullptr);
			}
		}
		else
			LogPrint (eLogError, "Tunnel: Tunnel with id ", newTunnel->GetTunnelID (), " already exists");
	}

	std::shared_ptr<ZeroHopsInboundTunnel> Tunnels::CreateZeroHopsInboundTunnel (std::shared_ptr<TunnelPool> pool)
	{
		auto inboundTunnel = std::make_shared<ZeroHopsInboundTunnel> ();
		inboundTunnel->SetTunnelPool (pool);
		inboundTunnel->SetState (eTunnelStateEstablished);
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			m_InboundTunnels.push_back (inboundTunnel);
		}
		AddTunnel (inboundTunnel);
		return inboundTunnel;
	}

	std::shared_ptr<ZeroHopsOutboundTunnel> Tunnels::CreateZeroHopsOutboundTunnel (std::shared_ptr<TunnelPool> pool)
	{
		auto outboundTunnel = std::make_shared<ZeroHopsOutboundTunnel> ();
		outboundTunnel->SetTunnelPool (pool);
		outboundTunnel->SetState (eTunnelStateEstablished);
		{
			std::lock_guard<std::mutex> l (m_TunnelsMutex);
			m_OutboundTunnels.push_back (outboundTunnel);
		}
		// we don't insert into m_Tunnels
		return outboundTunnel;
	}

	size_t Tunnels::GetNumPendingTunnels (const TunnelPool * pool, bool inbound) const
	{
		if (!pool) return 0;
		std::lock_guard<std::mutex> l (m_PendingTunnelsMutex);
		size_t count = 0;
		if (inbound)
		{
			for (const auto & it : m_PendingInboundTunnels)
				if (it.second && it.second->GetTunnelPool ().get () == pool) count++;
		}
		else
		{
			for (const auto & it : m_PendingOutboundTunnels)
				if (it.second && it.second->GetTunnelPool ().get () == pool) count++;
		}
		return count;
	}

	std::shared_ptr<I2NPMessage> Tunnels::NewI2NPTunnelMessage (bool endpoint)
	{
		if (endpoint)
		{
			// should fit two tunnel message + tunnel gateway header, enough for
			// one garlic encrypted streaming packet
			auto msg = m_I2NPTunnelEndpointMessagesMemoryPool.AcquireSharedMt ();
			msg->Align (6);
			msg->offset += TUNNEL_GATEWAY_HEADER_SIZE; // reserve room for TunnelGateway header
			return msg;
		}
		else
		{
			auto msg = m_I2NPTunnelMessagesMemoryPool.AcquireSharedMt ();
			msg->Align (12);
			return msg;
		}
	}

	int Tunnels::GetTransitTunnelsExpirationTimeout ()
	{
		return m_TransitTunnels.GetTransitTunnelsExpirationTimeout ();
	}

	size_t Tunnels::CountTransitTunnels () const
	{
		return m_TransitTunnels.GetNumTransitTunnels ();
	}

	size_t Tunnels::CountInboundTunnels () const
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		return m_InboundTunnels.size ();
	}

	size_t Tunnels::CountOutboundTunnels () const
	{
		std::lock_guard<std::mutex> l (m_TunnelsMutex);
		return m_OutboundTunnels.size ();
	}

	void Tunnels::SetMaxNumTransitTunnels (uint32_t maxNumTransitTunnels)
	{
		if (maxNumTransitTunnels > 0 && m_MaxNumTransitTunnels.load (std::memory_order_relaxed) != maxNumTransitTunnels)
		{
			LogPrint (eLogDebug, "Tunnel: Max number of transit tunnels set to ", maxNumTransitTunnels);
			m_MaxNumTransitTunnels.store (maxNumTransitTunnels, std::memory_order_relaxed);
		}
	}
}
}

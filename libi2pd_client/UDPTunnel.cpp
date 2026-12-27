/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: UDPTunnel.
 *
 * Implements UDP client and server tunnels over repliable and raw I2P
 * datagrams, multiplexing conversations by port. A reliability layer
 * provides RFC 6298 RTT/RTO estimation, a bounded in-flight window and
 * send-rate limiting, and expires stale sessions.
 *
 */

#include <string_view>
#include <algorithm>
#include <boost/system/system_error.hpp>
#include "Log.h"
#include "util.h"
#include "ClientContext.h"
#include "I2PTunnel.h" // for GetLoopbackAddressFor
#include "UDPTunnel.h"
#include "Modern.h"
#include <stdexcept>
#include <exception>

namespace i2p
{
namespace client
{
	namespace
	{
		void RevokeUDPPeriodicAdmission (const std::shared_ptr<UDPPeriodicAdmission> & state) noexcept
		{
			state->stopRequested.store (true);
			state->stopRequested.notify_all ();
			std::lock_guard lock (state->mutex);
			state->waits.fill (nullptr);
		}

		void CancelUDPPeriodicTimer (
			boost::asio::steady_timer * timer, const std::shared_ptr<UDPPeriodicAdmission> & state) noexcept
		{
			if (!timer) return;
			try
			{
				timer->cancel ();
			}
			catch (const boost::system::system_error & error)
			{
				std::lock_guard lock (state->mutex);
				state->cancellationError = error.code ();
			}
		}
	}

	std::span<const StreamrSubscriptions::Peer> StreamrSubscriptions::Live (Clock::time_point now)
	{
		std::erase_if (m_Peers, [now] (const auto & peer) { return peer.expires <= now; });
		return m_Peers;
	}

	bool StreamrSubscriptions::Apply (
		const i2p::data::IdentHash & peer, uint16_t port, std::span<const uint8_t> data, Clock::time_point now)
	{
		if (data.size () != 1 || data[0] > 1 || !port) return false;
		Live (now);
		auto it = std::ranges::find_if (
			m_Peers, [&] (const auto & entry) { return entry.identity == peer && entry.port == port; });
		if (data[0])
		{
			if (it == m_Peers.end ()) return false;
			m_Peers.erase (it);
			return true;
		}
		const auto expires = now + std::chrono::seconds (60);
		if (it != m_Peers.end ())
			it->expires = expires;
		else
		{
			if (m_Peers.size () >= m_Limit) return false;
			m_Peers.push_back ({ peer, port, expires });
		}
		return true;
	}

	bool StreamrSubscriptions::Charge (size_t bytes, size_t copies, Clock::time_point now)
	{
		if (!bytes || bytes > 16384 || !copies || copies > 10) return false;
		if (!m_Copies || now - m_Window >= std::chrono::seconds (1))
		{
			m_Window = now;
			m_Bytes = m_Copies = 0;
		}
		if (m_Bytes + bytes * copies > 1024 * 1024 || m_Copies + copies > 1024) return false;
		m_Bytes += bytes * copies;
		m_Copies += copies;
		return true;
	}

	struct StreamrTunnel::Run : std::enable_shared_from_this<Run>
	{
		using Clock = StreamrSubscriptions::Clock;
		explicit Run (StreamrTunnel & owner)
			: socket (owner.GetService ())
			, timer (owner.GetService ())
			, endpoint (owner.m_Endpoint)
			, sourcePort (owner.m_SourcePort)
			, servicePort (owner.m_ServicePort)
			, remote (owner.m_Remote)
			, datagrams (owner.GetLocalDestination ()->CreateDatagramDestination (false, i2p::datagram::eDatagramV1))
			, subscriptions (owner.SessionLimit ())
		{
		}

		void Start ()
		{
			socket.open (endpoint.protocol ());
			socket.bind (remote ? Endpoint (endpoint.address (), 0) : endpoint);
			socket.non_blocking (true);
			const auto weak = weak_from_this ();
			if (remote)
			{
				localPort = socket.local_endpoint ().port ();
				receiver = datagrams->SetRawReceiver (
					[weak] (uint8_t protocol, uint16_t from, uint16_t to, const uint8_t * data, size_t length)
					{
						auto self = weak.lock ();
						if (!self || !data || protocol != i2p::datagram::DATAGRAM_RAW_PROTOCOL) return;
						std::lock_guard lock (self->gate);
						if (!self->active || from != self->servicePort || to != self->localPort
							|| !self->subscriptions.Charge (length, 1, Clock::now ()))
							return;
						// Nonblocking UDP drops backpressure, never queues it.
						boost::system::error_code ignored;
						self->socket.send_to (boost::asio::buffer (data, length), self->endpoint, 0, ignored);
					},
					localPort, i2p::datagram::DATAGRAM_RAW_PROTOCOL);
			}
			else
			{
				receiver = datagrams->SetReceiver (
					[weak] (const i2p::data::IdentityEx & from, uint16_t port, uint16_t target, const uint8_t * data,
						size_t length, const i2p::util::Mapping *)
					{
						auto self = weak.lock ();
						if (!self || !data || length != 1) return;
						std::lock_guard lock (self->gate);
						if (self->active && target == self->servicePort)
							self->subscriptions.Apply (from.GetIdentHash (), port, { data, length }, Clock::now ());
					},
					servicePort, 17);
			}
			if (!receiver) throw std::runtime_error ("Streamr receiver refused");
			std::lock_guard lock (gate);
			active = true;
			if (remote)
				ScheduleLocked (std::chrono::seconds (0));
			else
			{
				ReceiveLocked ();
				ScheduleLocked (std::chrono::seconds (10));
			}
		}

		void ScheduleLocked (std::chrono::seconds delay)
		{
			timer.expires_after (delay);
			timer.async_wait (
				[weak = weak_from_this ()] (const boost::system::error_code & ec)
				{
					auto self = weak.lock ();
					if (!self || ec) return;
					std::lock_guard lock (self->gate);
					if (!self->active) return;
					if (self->remote)
					{
						const uint8_t control = 0;
						self->subscribed = true;
						self->datagrams->SendDatagramTo (
							&control, 1, *self->remote, self->localPort, self->servicePort, i2p::datagram::eDatagramV1);
						++self->subscribeRequests;
						self->ScheduleLocked (StreamrSubscribeDelay (self->subscribeRequests));
					}
					else
					{
						self->subscriptions.Live (Clock::now ());
						self->ScheduleLocked (std::chrono::seconds (10));
					}
				});
		}

		void ReceiveLocked ()
		{
			// A one-byte sentinel rejects oversized UDP messages even
			// on platforms which silently truncate the packet.
			struct Packet
			{
				std::array<uint8_t, 16385> bytes;
				Endpoint from;
			};
			auto packet = std::make_shared<Packet> ();
			socket.async_receive_from (boost::asio::buffer (packet->bytes), packet->from,
				[weak = weak_from_this (), packet] (const boost::system::error_code & ec, size_t count)
				{
					auto self = weak.lock ();
					if (!self || (ec && ec != boost::asio::error::message_size)) return;
					std::lock_guard lock (self->gate);
					if (!self->active) return;
					if (!ec && packet->from.address () == self->endpoint.address ()
						&& packet->from.port () == self->sourcePort)
					{
						const auto now = Clock::now ();
						auto peers = self->subscriptions.Live (now);
						if (self->subscriptions.Charge (count, peers.size (), now))
							for (const auto & peer : peers)
								self->datagrams->SendRawDatagramTo (
									packet->bytes.data (), count, peer.identity, self->servicePort, peer.port);
					}
					self->ReceiveLocked ();
				});
		}

		void Retire ()
		{
			{
				std::lock_guard lock (gate);
				active = false;
				boost::system::error_code ignored;
				socket.close (ignored);
			}
			// Reset may wait for a receiver trying to acquire gate.
			if (!receiver.Reset ())
			{
				// A reentrant receiver callback only deactivated its slot;
				// the callback owns the Run pin while it executes, so
				// destruction is deferred until it returns.
			}
			if (remote && subscribed)
			{
				try
				{
					const uint8_t control = 1;
					datagrams->SendDatagramTo (
						&control, 1, *remote, localPort, servicePort, i2p::datagram::eDatagramV1);
				}
				catch (...)
				{
					// The peer also expires silent subscriptions.
					LogPrint (eLogWarning, "Streamr: unsubscribe failed");
				}
			}
		}

		std::mutex gate;
		bool active = false, subscribed = false;
		size_t subscribeRequests = 0;
		boost::asio::ip::udp::socket socket;
		boost::asio::steady_timer timer;
		Endpoint endpoint;
		uint16_t sourcePort, servicePort, localPort = 0;
		std::optional<i2p::data::IdentHash> remote;
		std::shared_ptr<i2p::datagram::DatagramDestination> datagrams;
		i2p::datagram::DatagramDestination::ReceiverRegistration receiver;
		StreamrSubscriptions subscriptions;
	};

	StreamrTunnel::StreamrTunnel (std::shared_ptr<ClientDestination> local, std::string name, Endpoint endpoint,
		uint16_t sourcePort, uint16_t servicePort, std::optional<i2p::data::IdentHash> remote)
		: I2PService (local)
		, m_Name (std::move (name))
		, m_Endpoint (endpoint)
		, m_SourcePort (sourcePort)
		, m_ServicePort (servicePort)
		, m_Remote (remote)
	{
		if (!local || !endpoint.address ().is_loopback () || !endpoint.port () || (!remote && !sourcePort))
			throw std::invalid_argument ("Streamr requires a fixed loopback endpoint");
	}

	StreamrTunnel::~StreamrTunnel ()
	{
		try
		{
			Stop ();
		}
		catch (...)
		{
		}
	}

	void StreamrTunnel::Start ()
	{
		std::lock_guard lock (m_Lifecycle);
		if (m_Run) return;
		if (GetLocalDestination ()->GetRefCounter () > 1)
			throw std::logic_error ("Streamr requires a dedicated destination");
		auto run = std::make_shared<Run> (*this);
		try
		{
			I2PService::Start ();
			run->Start ();
			m_Run = std::move (run);
		}
		catch (...)
		{
			I2PService::Stop ();
			run->Retire ();
			throw;
		}
	}

	void StreamrTunnel::Stop ()
	{
		std::lock_guard lock (m_Lifecycle);
		if (!m_Run) return;
		I2PService::Stop ();
		auto retired = std::move (m_Run);
		retired->Retire ();
	}

	size_t StreamrTunnel::Subscribers () const
	{
		std::lock_guard lock (m_Lifecycle);
		if (!m_Run) return 0;
		std::lock_guard admission (m_Run->gate);
		return m_Run->subscriptions.Live (StreamrSubscriptions::Clock::now ()).size ();
	}

	constexpr std::string_view UDP_SESSION_SEQN { "seqn" };
	constexpr std::string_view UDP_SESSION_ACKED { "acked" };
	constexpr std::string_view UDP_SESSION_FLAGS { "flags" };

	constexpr uint8_t UDP_SESSION_FLAG_RESET_PATH = 0x01;
	constexpr uint8_t UDP_SESSION_FLAG_ACK_REQUESTED = 0x02;
	constexpr uint8_t UDP_SESSION_FLAG_RESET_SEQN = 0x04;

	void I2PUDPServerTunnel::HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
		const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
	{
		if (!m_LastSession || m_LastSession->Identity.GetLL ()[0] != from.GetIdentHash ().GetLL ()[0]
			|| (fromPort && fromPort != m_LastSession->RemotePort))
			m_LastSession = ObtainUDPSession (from, toPort, fromPort);
		m_LastSession->m_LastReceivedTime = i2p::util::GetMillisecondsSinceEpoch ();
		boost::system::error_code ec;
		if (len > 0) m_LastSession->IPSocket.send_to (boost::asio::buffer (buf, len), m_RemoteEndpoint, 0, ec);
		if (!ec)
			m_LastSession->LastActivity = i2p::util::GetMillisecondsSinceEpoch ();
		else
			LogPrint (eLogInfo, "UDP Server: Send exception: ", ec.message (), " to ", m_RemoteEndpoint);
		if (options)
		{
			uint32_t seqn = 0;
			if (options->Get (UDP_SESSION_SEQN, seqn) && seqn > m_LastSession->m_LastReceivedPacketNum)
				m_LastSession->m_LastReceivedPacketNum = seqn;
			uint8_t flags = 0;
			if (options->Get (UDP_SESSION_FLAGS, flags))
			{
				if (flags & UDP_SESSION_FLAG_RESET_PATH)
				{
					if (auto session = m_LastSession->GetDatagramSession ()) session->DropSharedRoutingPath ();
				}
				if ((flags & UDP_SESSION_FLAG_RESET_SEQN) && seqn) m_LastSession->m_LastReceivedPacketNum = seqn;
				if (flags & UDP_SESSION_FLAG_ACK_REQUESTED)
				{
					i2p::util::Mapping replyOptions;
					replyOptions.Put (UDP_SESSION_ACKED, m_LastSession->m_LastReceivedPacketNum);
					m_LastSession->m_Destination->SendDatagram (m_LastSession->GetDatagramSession (), nullptr, 0,
						m_LastSession->LocalPort, m_LastSession->RemotePort, &replyOptions); // Ack only, no payload
					m_LastSession->m_LastRepliableDatagramTime = i2p::util::GetMillisecondsSinceEpoch ();
				}
			}
			if (options->Get (UDP_SESSION_ACKED, seqn)) m_LastSession->Acked (seqn);
		}
	}

	void I2PUDPServerTunnel::HandleRecvFromI2PRaw (
		uint8_t /*protocol*/, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (m_LastSession && (fromPort != m_LastSession->RemotePort || toPort != m_LastSession->LocalPort))
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			auto it = m_Sessions.find (GetSessionIndex (fromPort, toPort));
			if (it != m_Sessions.end ())
				m_LastSession = it->second;
			else
				m_LastSession = nullptr;
		}
		if (!m_LastSession)
		{
			m_NumRawNoSession++;
			LogPrint (eLogWarning, "UDP Server: No session for raw datagram from port ", fromPort, " to ", toPort,
				", dropped, ", m_NumRawNoSession, " total");
		}
		if (m_LastSession)
		{
			boost::system::error_code ec;
			m_LastSession->IPSocket.send_to (boost::asio::buffer (buf, len), m_RemoteEndpoint, 0, ec);
			if (!ec)
				m_LastSession->LastActivity = i2p::util::GetMillisecondsSinceEpoch ();
			else
				LogPrint (eLogInfo, "UDP Server: Send exception: ", ec.message (), " to ", m_RemoteEndpoint);
		}
	}

	void I2PUDPServerTunnel::ExpireStale (const uint64_t delta)
	{
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
		auto itr = m_Sessions.begin ();
		while (itr != m_Sessions.end ())
		{
			if (now - itr->second->LastActivity >= delta)
			{
				if (m_LastSession == itr->second) m_LastSession.reset ();
				itr->second->Stop ();
				itr = m_Sessions.erase (itr);
			}
			else
				itr++;
		}
	}

	void I2PUDPClientTunnel::ExpireStale (const uint64_t delta)
	{
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		uint64_t now = i2p::util::GetMillisecondsSinceEpoch ();
		std::vector<uint16_t> removePorts;
		for (const auto & s : m_Sessions)
		{
			if (now - s.second->second >= delta) removePorts.push_back (s.first);
		}
		for (auto port : removePorts)
		{
			auto entry = m_Sessions.find (port);
			if (entry == m_Sessions.end ()) continue;
			if (m_LastSession == entry->second) m_LastSession.reset ();
			m_Sessions.erase (entry);
		}
	}

	UDPSessionPtr I2PUDPServerTunnel::ObtainUDPSession (
		const i2p::data::IdentityEx & from, uint16_t localPort, uint16_t remotePort)
	{
		auto ih = from.GetIdentHash ();
		auto idx = GetSessionIndex (remotePort, localPort);
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			auto it = m_Sessions.find (idx);
			if (it != m_Sessions.end ())
			{
				if (it->second->Identity.GetLL ()[0] == ih.GetLL ()[0])
				{
					LogPrint (eLogDebug, "UDPServer: Found session ", it->second->IPSocket.local_endpoint (), " ",
						ih.ToBase32 ());
					return it->second;
				}
				else
				{
					LogPrint (eLogWarning, "UDPServer: Session with from ", remotePort, " and to ", localPort,
						" ports already exists. But from different address. Removed");
					if (m_LastSession == it->second) m_LastSession.reset ();
					it->second->Stop ();
					m_Sessions.erase (it);
				}
			}
		}

		boost::asio::ip::address addr;
		/* create new udp session */
		if (m_IsUniqueLocal && m_LocalAddress.is_loopback ())
		{
			auto ident = from.GetIdentHash ();
			addr = GetLoopbackAddressFor (ident);
		}
		else
			addr = m_LocalAddress;

		auto s = std::make_shared<UDPSession> (
			boost::asio::ip::udp::endpoint (addr, 0), m_LocalDest, m_RemoteEndpoint, ih, localPort, remotePort);
		s->SetMaxWindow (m_MaxWindow);
		s->Receive ();
		std::lock_guard<std::mutex> lock (m_SessionsMutex);
		m_Sessions.emplace (idx, s);
		return s;
	}

	void UDPConnection::Start ()
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		CancelAckTimerLocked ();
		m_AckAdmission->stopped = false;
		m_AckAdmission->stopRequested.store (false);
	}

	void UDPConnection::Stop ()
	{
		// Reject rearm while waiting for an admitted action to leave.
		m_AckAdmission->stopRequested.store (true);
		m_AckAdmission->stopRequested.notify_all ();
		std::lock_guard lock (m_AckAdmission->mutex);
		m_AckAdmission->stopped = true;
		CancelAckTimerLocked ();
	}

	void UDPConnection::CancelAckTimer ()
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		CancelAckTimerLocked ();
	}

	boost::system::error_code UDPConnection::GetAckCancellationError () const
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		return m_AckAdmission->cancellationError;
	}

	void UDPConnection::CancelAckTimerLocked () noexcept
	{
		m_AckAdmission->wait.reset ();
		m_AckTimerSeqn = 0;
		// Revoke before cancellation. New Asio exposes only cancel(); its
		// failure must neither escape destruction nor replace an exception
		// from timer registration. Keep its code without allocating here.
		try
		{
			m_AckTimer.cancel ();
		}
		catch (const boost::system::system_error & error)
		{
			m_AckAdmission->cancellationError = error.code ();
		}
	}

	void UDPConnection::Acked (uint32_t seqn)
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		if (m_AckAdmission->stopped || m_AckAdmission->stopRequested.load ()) return;
		m_IsFirstPacket = false; // first packet confirmed
		if (m_AckTimerSeqn)
		{
			if (seqn >= m_AckTimerSeqn)
			{
				CancelAckTimerLocked ();
				m_NumAckTimeoutsInRow = 0;
			}
		}
		else if (!m_UnackedDatagrams.empty ())
			seqn = m_UnackedDatagrams.back ()
					   .first; // if we receive ack after path change, clear window and send new datagrams
		if (m_UnackedDatagrams.empty ())
		{
			CancelAckTimerLocked ();
			return;
		}
		if (seqn < m_UnackedDatagrams.front ().first) return;
		bool acknowledged = false;
		auto it = m_UnackedDatagrams.begin ();
		while (it != m_UnackedDatagrams.end ())
		{
			if (it->first > seqn) break;
			if (it->first == seqn && m_IsSendingAllowed) // ignore first ack after path change
			{
				auto ts = i2p::util::GetMillisecondsSinceEpoch ();
				UpdateRTT (ts - it->second, ts);
				m_NumAckTimeoutsInRow = 0;
				acknowledged = true;
			}
			it++;
		}
		m_UnackedDatagrams.erase (m_UnackedDatagrams.begin (), it);
		m_IsSendingAllowed = true; // if we receive ack after path change, now can send new datagrams
		if (m_UnackedDatagrams.empty ()) CancelAckTimerLocked ();
		if (!m_UnackedDatagrams.empty ())
		{
			// keep armed while anything is unacked, otherwise a full window
			// can't be unblocked
			if (acknowledged)
			{
				CancelAckTimerLocked ();
			}
			ScheduleAckTimerLocked (m_UnackedDatagrams.back ().first);
		}
	}

	void UDPConnection::UpdateRTT (uint64_t rtt, uint64_t ts)
	{
		if (m_RTT)
		{
			uint64_t diff = (rtt > m_RTT) ? rtt - m_RTT : m_RTT - rtt;
			m_RTTVar = ((I2P_UDP_RTT_VAR_BETA - 1) * m_RTTVar + diff) / I2P_UDP_RTT_VAR_BETA;
			m_RTT = ((I2P_UDP_RTT_ALPHA - 1) * m_RTT + rtt) / I2P_UDP_RTT_ALPHA;
		}
		else
		{
			m_RTT = rtt;
			m_RTTVar = rtt / 2; // rfc 6298 for the first measurement
		}
		if (!m_MinRTT || rtt < m_MinRTT)
		{
			m_MinRTT = rtt;
			m_MinRTTCandidate = rtt;
			m_MinRTTUpdateTime = ts;
		}
		else
		{
			if (!m_MinRTTCandidate || rtt < m_MinRTTCandidate) m_MinRTTCandidate = rtt;
			// windowed minimum, so queueing delay is not taken for path delay
			if (ts > m_MinRTTUpdateTime + I2P_UDP_MIN_RTT_EXPIRATION_TIMEOUT)
			{
				m_MinRTT = m_MinRTTCandidate;
				m_MinRTTCandidate = 0;
				m_MinRTTUpdateTime = ts;
			}
		}
	}

	void UDPConnection::UpdateSendRate (uint32_t numDatagrams, uint64_t ts)
	{
		m_NumSentSinceRateUpdate += numDatagrams;
		if (!m_SendRateUpdateTime)
		{
			m_SendRateUpdateTime = ts;
			return;
		}
		uint64_t interval = ts - m_SendRateUpdateTime;
		if (interval < I2P_UDP_SEND_RATE_INTERVAL) return;
		uint32_t rate = static_cast<uint32_t> (m_NumSentSinceRateUpdate * 1000 / interval);
		m_NumSentSinceRateUpdate = 0;
		m_SendRateUpdateTime = ts;
		// best rate of the last few seconds, a rate following every dip would
		// shrink the window
		if (rate >= m_SendRate || ts > m_SendRateMaxTime + I2P_UDP_SEND_RATE_EXPIRATION_TIMEOUT)
		{
			m_SendRate = rate;
			m_SendRateMaxTime = ts;
		}
	}

	size_t UDPConnection::GetMaxNumUnackedDatagrams () const
	{
		if (!m_MinRTT || !m_SendRate) return I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;
		// bandwidth-delay product for one path delay plus one repliable
		// interval
		size_t w = I2P_UDP_WINDOW_GAIN * m_SendRate * (m_MinRTT + I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL) / 1000;
		if (w < I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS) w = I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;
		if (w > m_MaxWindow) w = m_MaxWindow;
		return w;
	}

	bool UDPConnection::IsWindowFull () const
	{
		return !m_UnackedDatagrams.empty ()
			&& m_NextSendPacketNum > m_UnackedDatagrams.front ().first + GetMaxNumUnackedDatagrams ();
	}

	void UDPConnection::ExpireUnackedDatagrams (uint64_t ts)
	{
		// such an ack is never coming and would keep the window blocked
		while (
			!m_UnackedDatagrams.empty () && ts > m_UnackedDatagrams.front ().second + I2P_UDP_MAX_UNACKED_DATAGRAM_TIME)
			m_UnackedDatagrams.pop_front ();
	}

	uint64_t UDPConnection::GetRTO () const
	{
		if (!m_RTT) return I2P_UDP_MAX_UNACKED_DATAGRAM_TIME;
		uint64_t rto = m_RTT + I2P_UDP_RTO_K * m_RTTVar;
		if (rto < I2P_UDP_MIN_ACK_TIMEOUT) rto = I2P_UDP_MIN_ACK_TIMEOUT;
		if (rto > I2P_UDP_MAX_UNACKED_DATAGRAM_TIME) rto = I2P_UDP_MAX_UNACKED_DATAGRAM_TIME;
		return rto;
	}

	uint64_t UDPConnection::GetWindowProbeInterval () const
	{
		// an ack can't come back sooner than one rtt
		if (!m_RTT) return GetRTO ();
		return (m_RTT > I2P_UDP_MIN_WINDOW_PROBE_INTERVAL) ? m_RTT : I2P_UDP_MIN_WINDOW_PROBE_INTERVAL;
	}

	void UDPConnection::ScheduleAckTimer (uint32_t seqn)
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		ScheduleAckTimerLocked (seqn);
	}

	void UDPConnection::ScheduleAckTimerLocked (uint32_t seqn)
	{
		if (m_AckAdmission->stopped || m_AckAdmission->stopRequested.load () || m_AckAdmission->wait) return;
		m_AckTimerSeqn = seqn;
		uint32_t shift = m_NumAckTimeoutsInRow;
		if (shift > I2P_UDP_MAX_NUM_ACK_TIMEOUTS) shift = I2P_UDP_MAX_NUM_ACK_TIMEOUTS;
		uint64_t timeout = GetRTO () << shift;
		if (timeout > I2P_UDP_MAX_UNACKED_DATAGRAM_TIME) timeout = I2P_UDP_MAX_UNACKED_DATAGRAM_TIME;
		try
		{
			m_AckTimer.expires_after (std::chrono::milliseconds (timeout));
			m_AckTimer.async_wait (MakeAckHandlerLocked ());
		}
		catch (...)
		{
			CancelAckTimerLocked ();
			throw;
		}
	}

	UDPConnection::AckHandler UDPConnection::MakeAckHandlerLocked ()
	{
		auto wait = std::make_shared<const uint8_t> (0);
		AckHandler handler
			= [owner = weak_from_this (), admission = m_AckAdmission, wait] (const boost::system::error_code & error)
		{
			// Declare the owner before the lock: destruction may call Stop.
			auto connection = owner.lock ();
			if (!connection) return;
			std::lock_guard lock (admission->mutex);
			if (admission->stopped || admission->stopRequested.load () || admission->wait != wait) return;
			admission->wait.reset ();
			if (error)
			{
				connection->m_AckTimerSeqn = 0;
				return;
			}
			connection->HandleAckTimeout ();
		};
		m_AckAdmission->wait = wait;
		return handler;
	}

	void UDPConnection::HandleAckTimeout ()
	{
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		m_NumAckTimeouts++;
		m_NumAckTimeoutsInRow++;
		// timeouts happen under congestion, only silence means the path
		// is dead
		bool resetPath = m_NumAckTimeoutsInRow >= I2P_UDP_MAX_NUM_ACK_TIMEOUTS
			&& ts > m_LastReceivedTime + I2P_UDP_MAX_UNACKED_DATAGRAM_TIME;
		bool resetPeerPath = resetPath && ts > m_LastReceivedTime + I2P_UDP_PEER_PATH_RESET_TIMEOUT;
		LogPrint (eLogWarning, "UDP Connection: Packet ", m_AckTimerSeqn.load (), " was not acked, rtt ", m_RTT, "/",
			m_RTTVar, "ms, ", m_NumAckTimeoutsInRow, " in a row, ", m_NumAckTimeouts, " total",
			resetPath ? ", resetting path" : "");
		if (m_IsFirstPacket) m_IsSendingAllowed = false; // stop sending only if session is not established yet
		m_AckTimerSeqn = 0;
		// probe the peer, reset path only after several timeouts in a row
		uint8_t flags = UDP_SESSION_FLAG_ACK_REQUESTED;
		if (resetPeerPath) flags |= UDP_SESSION_FLAG_RESET_PATH | UDP_SESSION_FLAG_RESET_SEQN;
		i2p::util::Mapping options;
		options.Put (UDP_SESSION_FLAGS, flags);
		// without seqn the peer acks a stale one and a full window stays
		// blocked
		options.Put (UDP_SESSION_SEQN, m_NextSendPacketNum);
		m_NextSendPacketNum++;
		// probe only while real data is outstanding, otherwise probes
		// feed themselves
		if (!m_UnackedDatagrams.empty ()) ScheduleAckTimerLocked (0);
		auto session = GetDatagramSession ();
		if (session)
		{
			if (resetPath)
			{
				session->DropSharedRoutingPath ();
				session->RequestUpdatedLeaseSet (); // in case current leases are dead
				m_NumAckTimeoutsInRow = 0;
			}
			m_Destination->SendDatagram (session, nullptr, 0, 0, 0, &options);
		}
	}

	std::shared_ptr<i2p::datagram::DatagramSession> UDPConnection::GetDatagramSession ()
	{
		auto session = m_LastDatagramSession.lock ();
		if (!session && isIdentity)
		{
			session = m_Destination->GetSession (Identity);
			m_LastDatagramSession = session;
		}
		return session;
	}

	UDPSession::UDPSession (boost::asio::ip::udp::endpoint localEndpoint,
		const std::shared_ptr<i2p::client::ClientDestination> & localDestination,
		const boost::asio::ip::udp::endpoint & endpoint, const i2p::data::IdentHash & to, uint16_t ourPort,
		uint16_t theirPort)
		: UDPConnection (localDestination->GetService (), localDestination->GetDatagramDestination ())
		, IPSocket (localDestination->GetService (), localEndpoint)
		, SendEndpoint (endpoint)
		, LastActivity (i2p::util::GetMillisecondsSinceEpoch ())
		, LocalPort (ourPort)
		, RemotePort (theirPort)
	{
		SetIdentity (to);
		Start ();
		IPSocket.set_option (boost::asio::socket_base::receive_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
		IPSocket.set_option (boost::asio::socket_base::send_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
		IPSocket.non_blocking (true);
		// Receive is not called here: it takes a shared pointer to this
		// session, which does not exist yet while the constructor runs
	}

	void UDPSession::Stop ()
	{
		UDPConnection::Stop ();
		std::lock_guard lock (m_ReceiveMutex);
		m_ReceiveStopped = true;
		boost::system::error_code ignored;
		IPSocket.cancel (ignored);
		IPSocket.close (ignored);
	}

	void UDPSession::Receive ()
	{
		std::lock_guard lock (m_ReceiveMutex);
		ReceiveLocked ();
	}

	void UDPSession::ReceiveLocked ()
	{
		if (m_ReceiveStopped || !IPSocket.is_open ()) return;
		LogPrint (eLogDebug, "UDPSession: Receive");
		IPSocket.async_receive_from (boost::asio::buffer (m_Buffer, I2P_UDP_MAX_MTU), FromEndpoint,
			[s = std::static_pointer_cast<UDPSession> (shared_from_this ())] (
				const boost::system::error_code & ecode, std::size_t len) { s->HandleReceived (ecode, len); });
	}

	void UDPSession::HandleReceived (const boost::system::error_code & ecode, std::size_t len)
	{
		std::lock_guard lock (m_ReceiveMutex);
		if (m_ReceiveStopped) return;
		if (!ecode)
		{
			ExpireUnackedDatagrams (i2p::util::GetMillisecondsSinceEpoch ());
			bool isWindowFull = IsWindowFull ();
			if (isWindowFull
				&& i2p::util::GetMillisecondsSinceEpoch () < m_LastWindowProbeTime + GetWindowProbeInterval ())
			{
				// window is full, drop packet
				m_NumWindowDrops++;
				if (m_NumWindowDrops == 1 || !(m_NumWindowDrops % 100))
					LogPrint (eLogWarning, "UDP Server: Window full (front=", m_UnackedDatagrams.front ().first,
						" next=", m_NextSendPacketNum, "), dropped ", m_NumWindowDrops, " packets");
				ReceiveLocked ();
				return;
			}
			LogPrint (eLogDebug, "UDPSession: Forward ", len, "B from ", FromEndpoint);
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			if (isWindowFull) m_LastWindowProbeTime = ts;
			auto session = GetDatagramSession ();
			if (!session)
			{
				ReceiveLocked ();
				return;
			}
			uint64_t repliableDatagramInterval = I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL;
			if (m_RTT && m_RTT >= I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL
				&& m_RTT < I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL * 10)
				repliableDatagramInterval = m_RTT / 10; // 10 - 100 ms
			if (isWindowFull || ts > m_LastRepliableDatagramTime + repliableDatagramInterval)
			{
				if (session->GetVersion () == i2p::datagram::eDatagramV3)
				{
					uint8_t flags = 0;
					if (isWindowFull || !m_RTT || !m_AckTimerSeqn
						|| (!m_UnackedDatagrams.empty ()
							&& ts > m_UnackedDatagrams.back ().second + repliableDatagramInterval)) // last ack request
					{
						flags |= UDP_SESSION_FLAG_ACK_REQUESTED;
						m_UnackedDatagrams.push_back ({ m_NextSendPacketNum, ts });
						ScheduleAckTimer (m_NextSendPacketNum);
					}
					if (m_IsFirstPacket) flags |= UDP_SESSION_FLAG_RESET_SEQN;
					i2p::util::Mapping options;
					options.Put (UDP_SESSION_SEQN, m_NextSendPacketNum);
					if (m_LastReceivedPacketNum > 0) options.Put (UDP_SESSION_ACKED, m_LastReceivedPacketNum);
					if (flags) options.Put (UDP_SESSION_FLAGS, flags);
					m_Destination->SendDatagram (session, m_Buffer, len, LocalPort, RemotePort, &options);
					ScheduleAckTimer (m_NextSendPacketNum);
				}
				else
					m_Destination->SendDatagram (session, m_Buffer, len, LocalPort, RemotePort);
				m_LastRepliableDatagramTime = ts;
			}
			else
				m_Destination->SendRawDatagram (session, m_Buffer, len, LocalPort, RemotePort);
			size_t numPackets = 0;
			while (numPackets < i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE)
			{
				boost::system::error_code ec;
				size_t moreBytes = IPSocket.available (ec);
				if (ec || !moreBytes) break;
				len = IPSocket.receive_from (boost::asio::buffer (m_Buffer, I2P_UDP_MAX_MTU), FromEndpoint, 0, ec);
				if (ec) break;
				m_Destination->SendRawDatagram (session, m_Buffer, len, LocalPort, RemotePort);
				numPackets++;
			}
			if (numPackets > 0)
				LogPrint (eLogDebug, "UDPSession: Forward more ", numPackets, "packets B from ", FromEndpoint);
			m_NextSendPacketNum += static_cast<uint32_t> (numPackets + 1);
			UpdateSendRate (static_cast<uint32_t> (numPackets + 1), ts);
			m_Destination->FlushSendQueue (session);
			LastActivity = ts;
			ReceiveLocked ();
		}
		else
			LogPrint (eLogError, "UDPSession: ", ecode.message ());
	}

	I2PUDPServerTunnel::I2PUDPServerTunnel (const std::string & name,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, const boost::asio::ip::address & localAddress,
		const boost::asio::ip::udp::endpoint & forwardTo, uint16_t inPort, bool gzip)
		: m_IsUniqueLocal (true)
		, m_Name (name)
		, m_LocalAddress (localAddress)
		, m_RemoteEndpoint (forwardTo)
		, m_LocalDest (localDestination)
		, m_inPort (inPort)
		, m_Gzip (gzip)
	{
		// without a reference the destination counts as unused and a config
		// reload stops it, leaving the tunnel with a destination that
		// receives nothing
		if (m_LocalDest) m_LocalDest->Acquire ();
	}

	I2PUDPServerTunnel::~I2PUDPServerTunnel ()
	{
		Stop ();
		if (m_LocalDest) m_LocalDest->Release ();
	}

	UDPPeriodicHandler I2PUDPServerTunnel::MakePeriodicHandlerLocked (UDPPeriodicSlot slot, PeriodicAction action)
	{
		return MakeUDPPeriodicHandlerLocked<I2PUDPServerTunnel> (
			m_PeriodicAdmission, weak_from_this (), slot, std::move (action));
	}

	void I2PUDPServerTunnel::RetirePeriodicTimers () noexcept
	{
		RevokeUDPPeriodicAdmission (m_PeriodicAdmission);
		CancelUDPPeriodicTimer (m_StatsTimer.get (), m_PeriodicAdmission);
		CancelUDPPeriodicTimer (m_CleanupTimer.get (), m_PeriodicAdmission);
	}

	boost::system::error_code I2PUDPServerTunnel::GetPeriodicCancellationError () const
	{
		std::lock_guard lock (m_PeriodicAdmission->mutex);
		return m_PeriodicAdmission->cancellationError;
	}

	void I2PUDPServerTunnel::Start ()
	{
		StartImpl (nullptr);
	}

	void I2PUDPServerTunnel::StartImpl (void (*checkpoint) ())
	{
		if (m_IsStarted)
		{
			if (m_StartCleanupFailed) throw std::logic_error ("UDP startup cleanup requires Stop before retry");
			return;
		}
		m_StartCleanupFailed = false;
		try
		{
			if (weak_from_this ().expired ()) throw std::logic_error ("UDP server Start requires shared ownership");
			auto next = std::make_shared<UDPPeriodicAdmission> ();
			RetirePeriodicTimers ();
			next->cancellationError = GetPeriodicCancellationError ();
			m_PeriodicAdmission = std::move (next);

			m_IsStarted = true;
			m_LocalDest->Start ();

			auto dgram = m_LocalDest->CreateDatagramDestination (m_Gzip);
			const bool datagramDrained = !m_DatagramReceiver || m_DatagramReceiver.Reset ();
			const bool rawDrained = !m_RawReceiver || m_RawReceiver.Reset ();
			if (!datagramDrained || !rawDrained)
			{
				// Reentrant Start from a receiver callback is outside the
				// lifecycle contract; deactivation and the old admission's
				// stop flag still fence the previous generation.
			}
			auto weakOwner = weak_from_this ();
			auto weakAdmission = std::weak_ptr<UDPPeriodicAdmission> (m_PeriodicAdmission);
			const auto claimed = dgram->ClaimTunnelReceivers (
				[weakOwner, weakAdmission] (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
					const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || admission->stopRequested.load (std::memory_order_acquire)) return;
					owner->HandleRecvFromI2P (from, fromPort, toPort, buf, len, options);
				},
				[weakOwner, weakAdmission] (
					uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || admission->stopRequested.load (std::memory_order_acquire)) return;
					owner->HandleRecvFromI2PRaw (protocol, fromPort, toPort, buf, len);
				},
				m_inPort);
			m_DatagramReceiver = claimed.first;
			m_RawReceiver = claimed.second;
			if (checkpoint) checkpoint ();
			std::lock_guard admission (m_PeriodicAdmission->mutex);
			m_StatsTimer.reset (new boost::asio::steady_timer (m_LocalDest->GetService ()));
			ScheduleStatsTimer ();
			m_CleanupTimer.reset (new boost::asio::steady_timer (m_LocalDest->GetService ()));
			ScheduleCleanupTimer ();
		}
		catch (...)
		{
			auto startupFailure = std::current_exception ();
			try
			{
				Stop ();
			}
			catch (...)
			{
				// Preserve startup failure and keep cleanup retryable. Unexpected
				// platform synchronization failures cannot justify detaching a
				// resolver that borrows this owner.
				m_IsStarted = true;
				m_StartCleanupFailed = true;
			}
			std::rethrow_exception (startupFailure);
		}
	}

	void I2PUDPServerTunnel::ScheduleCleanupTimer ()
	{
		if (m_PeriodicAdmission->stopRequested.load ()) return;
		if (m_CleanupTimer)
		{
			auto & wait = m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Maintenance)];
			wait.reset ();
			auto failedWait = i2p::modern::ScopeExit ([&wait] { wait.reset (); });
			m_CleanupTimer->expires_after (std::chrono::seconds (I2P_UDP_SESSION_CLEANUP_INTERVAL));
			m_CleanupTimer->async_wait (MakePeriodicHandlerLocked (UDPPeriodicSlot::Maintenance,
				[] (I2PUDPServerTunnel & owner, const boost::system::error_code & error)
				{ owner.HandleCleanupTimer (error); }));
			failedWait.dismiss ();
		}
	}

	void I2PUDPServerTunnel::HandleCleanupTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			ExpireStale ();
			ScheduleCleanupTimer ();
		}
	}

	void I2PUDPServerTunnel::ScheduleStatsTimer ()
	{
		if (m_PeriodicAdmission->stopRequested.load ()) return;
		if (m_StatsTimer)
		{
			auto & wait = m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Stats)];
			wait.reset ();
			auto failedWait = i2p::modern::ScopeExit ([&wait] { wait.reset (); });
			m_StatsTimer->expires_after (std::chrono::seconds (10));
			m_StatsTimer->async_wait (MakePeriodicHandlerLocked (UDPPeriodicSlot::Stats,
				[] (I2PUDPServerTunnel & owner, const boost::system::error_code & error)
				{ owner.HandleStatsTimer (error); }));
			failedWait.dismiss ();
		}
	}

	void I2PUDPServerTunnel::HandleStatsTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			for (const auto & it : m_Sessions)
			{
				auto & s = it.second;
				auto session = s->GetDatagramSession ();
				LogPrint (eLogDebug, "UDP Server: stats port=", s->RemotePort, " rtt=", s->m_RTT, "/", s->m_RTTVar, "/",
					s->m_MinRTT, "ms rto=", s->GetRTO (), "ms rate=", s->m_SendRate,
					"/s window=", s->GetMaxNumUnackedDatagrams (), " unacked=", s->m_UnackedDatagrams.size (),
					" nextSeqn=", s->m_NextSendPacketNum, " lastRecvSeqn=", s->m_LastReceivedPacketNum,
					" winDrops=", s->m_NumWindowDrops, " ackTimeouts=", s->m_NumAckTimeouts,
					" ackCancelError=", s->GetAckCancellationError ().value (),
					" pathDrops=", session ? session->GetNumPathDrops () : 0,
					" noPathDrops=", session ? session->GetNumDroppedNoPath () : 0);
			}
			ScheduleStatsTimer ();
		}
	}

	void I2PUDPServerTunnel::Stop ()
	{
		// a config reload builds a second tunnel object and drops it when the
		// same one is already there. Its destructor must not reset the
		// receiver of the live tunnel: they share the datagram destination
		if (!m_IsStarted) return;
		RetirePeriodicTimers ();
		const bool datagramDrained = m_DatagramReceiver.Reset ();
		const bool rawDrained = m_RawReceiver.Reset ();
		if (!datagramDrained || !rawDrained)
		{
			// Called from a receiver callback: both slots are off; each
			// callback pins its owner through weak_from_this() before
			// touching tunnel state. The owner destructor waits for that
			// pin instead of treating Reset() as a drain.
		}
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			for (const auto & entry : m_Sessions) entry.second->Stop ();
			m_Sessions.clear ();
			if (m_LastSession) m_LastSession->Stop ();
			m_LastSession.reset ();
		}
		m_StartCleanupFailed = false;
		m_IsStarted = false;
	}

	std::vector<std::shared_ptr<DatagramSessionInfo>> I2PUDPServerTunnel::GetSessions ()
	{
		std::vector<std::shared_ptr<DatagramSessionInfo>> sessions;
		std::lock_guard<std::mutex> lock (m_SessionsMutex);

		for (const auto & it : m_Sessions)
		{
			auto s = it.second;
			if (!s->m_Destination) continue;
			auto info = s->m_Destination->GetInfoForRemote (s->Identity);
			if (!info) continue;

			auto sinfo = std::make_shared<DatagramSessionInfo> ();
			sinfo->Name = m_Name;
			sinfo->LocalIdent = std::make_shared<i2p::data::IdentHash> (m_LocalDest->GetIdentHash ().data ());
			sinfo->RemoteIdent = std::make_shared<i2p::data::IdentHash> (s->Identity.data ());
			sinfo->CurrentIBGW = info->IBGW;
			sinfo->CurrentOBEP = info->OBEP;
			sessions.push_back (sinfo);
		}
		return sessions;
	}

	I2PUDPClientTunnel::I2PUDPClientTunnel (std::string_view name, std::string_view remoteDest,
		const boost::asio::ip::udp::endpoint & localEndpoint,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, uint16_t remotePort, bool gzip,
		i2p::datagram::DatagramVersion datagramVersion)
		: UDPConnection (localDestination->GetService (), localDestination->GetDatagramDestination ())
		, m_Name (name)
		, m_RemoteDest (remoteDest)
		, m_LocalDest (localDestination)
		, m_LocalEndpoint (localEndpoint)
		, m_ResolveThread (std::nullopt)
		, m_LocalSocket (nullptr)
		, RemotePort (remotePort)
		, m_LastPort (0)
		, m_cancel_resolve (false)
		, m_Gzip (gzip)
		, m_DatagramVersion (datagramVersion)
	{
		if (m_LocalDest) m_LocalDest->Acquire ();
	}

	I2PUDPClientTunnel::~I2PUDPClientTunnel ()
	{
		Stop ();
		if (m_LocalDest) m_LocalDest->Release ();
	}

	UDPPeriodicHandler I2PUDPClientTunnel::MakePeriodicHandlerLocked (UDPPeriodicSlot slot, PeriodicAction action)
	{
		std::weak_ptr<I2PUDPClientTunnel> owner = std::static_pointer_cast<I2PUDPClientTunnel> (shared_from_this ());
		return MakeUDPPeriodicHandlerLocked<I2PUDPClientTunnel> (m_PeriodicAdmission, owner, slot, std::move (action));
	}

	void I2PUDPClientTunnel::RetirePeriodicTimers () noexcept
	{
		RevokeUDPPeriodicAdmission (m_PeriodicAdmission);
		CancelUDPPeriodicTimer (m_StatsTimer.get (), m_PeriodicAdmission);
		CancelUDPPeriodicTimer (m_KeepAliveTimer.get (), m_PeriodicAdmission);
	}

	boost::system::error_code I2PUDPClientTunnel::GetPeriodicCancellationError () const
	{
		std::lock_guard lock (m_PeriodicAdmission->mutex);
		return m_PeriodicAdmission->cancellationError;
	}

	void I2PUDPClientTunnel::Start ()
	{
		StartImpl (nullptr);
	}

	void I2PUDPClientTunnel::StartImpl (void (*checkpoint) ())
	{
		if (m_IsStarted)
		{
			if (m_StartCleanupFailed) throw std::logic_error ("UDP startup cleanup requires Stop before retry");
			return;
		}
		m_StartCleanupFailed = false;
		try
		{
			if (weak_from_this ().expired ()) throw std::logic_error ("UDP client Start requires shared ownership");
			auto next = std::make_shared<UDPPeriodicAdmission> ();
			RetirePeriodicTimers ();
			next->cancellationError = GetPeriodicCancellationError ();
			m_PeriodicAdmission = std::move (next);

			m_IsStarted = true;
			UDPConnection::Start ();
			// Reset flag in case of tunnel reload
			if (m_cancel_resolve.load ()) m_cancel_resolve.store (false);

			m_LocalSocket.reset (new boost::asio::ip::udp::socket (m_LocalDest->GetService (), m_LocalEndpoint));
			m_LocalSocket->set_option (boost::asio::socket_base::receive_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
			m_LocalSocket->set_option (boost::asio::socket_base::send_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
			m_LocalSocket->set_option (boost::asio::socket_base::reuse_address (true));
			m_LocalSocket->non_blocking (true);

			auto dgram = m_LocalDest->CreateDatagramDestination (m_Gzip, m_DatagramVersion);
			m_Destination = dgram;
			const bool datagramDrained = !m_DatagramReceiver || m_DatagramReceiver.Reset ();
			const bool rawDrained = !m_RawReceiver || m_RawReceiver.Reset ();
			if (!datagramDrained || !rawDrained)
			{
				// Reentrant Start from a receiver callback is outside the
				// lifecycle contract; deactivation and the old admission's
				// stop flag still fence the previous generation.
			}
			auto weakOwner = std::weak_ptr<I2PUDPClientTunnel> (
				std::static_pointer_cast<I2PUDPClientTunnel> (shared_from_this ()));
			auto weakAdmission = std::weak_ptr<UDPPeriodicAdmission> (m_PeriodicAdmission);
			const auto claimed = dgram->ClaimTunnelReceivers (
				[weakOwner, weakAdmission] (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
					const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || admission->stopRequested.load (std::memory_order_acquire)) return;
					owner->HandleRecvFromI2P (from, fromPort, toPort, buf, len, options);
				},
				[weakOwner, weakAdmission] (
					uint8_t protocol, uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || admission->stopRequested.load (std::memory_order_acquire)) return;
					owner->HandleRecvFromI2PRaw (protocol, fromPort, toPort, buf, len);
				},
				0);
			m_DatagramReceiver = claimed.first;
			m_RawReceiver = claimed.second;

			m_LocalDest->Start ();

			{
				std::lock_guard admission (m_PeriodicAdmission->mutex);
				RecvFromLocal ();
				if (m_KeepAliveInterval) ScheduleKeepAliveTimer ();
				m_StatsTimer.reset (new boost::asio::steady_timer (m_LocalDest->GetService ()));
				ScheduleStatsTimer ();
			}
			if (checkpoint) checkpoint ();
			// No fallible publication follows resolver construction. A failed
			// startup therefore never has a newly created borrowing thread.
			m_ResolveThread.emplace ([this] () { TryResolving (); });
		}
		catch (...)
		{
			auto startupFailure = std::current_exception ();
			try
			{
				Stop ();
			}
			catch (...)
			{
				// Preserve startup failure and keep cleanup retryable. Unexpected
				// platform synchronization failures cannot justify detaching a
				// resolver that borrows this owner.
				m_IsStarted = true;
				m_StartCleanupFailed = true;
			}
			std::rethrow_exception (startupFailure);
		}
	}

	void I2PUDPClientTunnel::Stop ()
	{
		if (!m_IsStarted) return; // see the comment in I2PUDPServerTunnel::Stop
		// Periodic actions can take ACK/session locks. Drain them first.
		RetirePeriodicTimers ();
		m_LocalReceive.reset ();
		UDPConnection::Stop ();

		const bool datagramDrained = m_DatagramReceiver.Reset ();
		const bool rawDrained = m_RawReceiver.Reset ();
		if (!datagramDrained || !rawDrained)
		{
			// Called from a receiver callback: both slots are off and
			// each callback pins its shared owner through
			// shared_from_this() before touching tunnel state. The owner
			// destructor waits for that pin instead of treating Reset()
			// as a drain.
		}
		{
			std::lock_guard lock (m_ResolveMutex);
			m_cancel_resolve.store (true);
		}
		m_ResolveWake.notify_one ();

		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			m_Sessions.clear ();
			m_LastSession.reset ();
			m_LastPort = 0;
		}

		boost::system::error_code closeError;
		if (m_LocalSocket) m_LocalSocket->close (closeError);
		if (closeError)
		{
			std::lock_guard admission (m_PeriodicAdmission->mutex);
			m_PeriodicAdmission->cancellationError = closeError;
		}

		if (m_ResolveThread)
		{
			if (m_ResolveThread->joinable ()) m_ResolveThread->join ();
			m_ResolveThread.reset ();
		}
		// The resolver is joined and socket, ACK and receiver
		// authority has drained. A restarted client may resolve a
		// different destination and must not reuse its old session.
		isIdentity.store (false);
		m_LastDatagramSession.reset ();
		m_UnackedDatagrams.clear ();
		m_NextSendPacketNum = 1;
		m_LastReceivedPacketNum = 0;
		m_LastRepliableDatagramTime = m_LastReceivedTime = 0;
		m_RTT = m_RTTVar = m_MinRTT = m_MinRTTCandidate = m_MinRTTUpdateTime = 0;
		m_SendRateUpdateTime = m_SendRateMaxTime = m_LastWindowProbeTime = 0;
		m_NumSentSinceRateUpdate = m_SendRate = m_NumAckTimeoutsInRow = 0;
		m_IsSendingAllowed = m_IsFirstPacket = true;
		m_StartCleanupFailed = static_cast<bool> (closeError);
		m_IsStarted = m_StartCleanupFailed;
	}

	void I2PUDPClientTunnel::RecvFromLocal ()
	{
		if (m_LocalReceive || m_PeriodicAdmission->stopRequested.load ()) return;
		auto receive = std::make_shared<LocalReceive> ();
		m_LocalReceive = receive;
		auto failedReceive = i2p::modern::ScopeExit ([this] { m_LocalReceive.reset (); });
		m_LocalSocket->async_receive_from (boost::asio::buffer (receive->buffer), receive->endpoint,
			[owner = std::weak_ptr<I2PUDPClientTunnel> (
				 std::static_pointer_cast<I2PUDPClientTunnel> (shared_from_this ())),
				receive, weakAdmission = std::weak_ptr<UDPPeriodicAdmission> (m_PeriodicAdmission)] (
				const boost::system::error_code & ecode, std::size_t transferred)
			{
				auto s = owner.lock ();
				if (!s) return;
				auto state = weakAdmission.lock ();
				if (!state) return;
				std::lock_guard admission (state->mutex);
				if (state->stopRequested.load () || s->m_LocalReceive != receive) return;
				s->m_LocalReceive.reset ();
				s->HandleRecvFromLocal (ecode, transferred, receive);
			});
		failedReceive.dismiss ();
	}

	void I2PUDPClientTunnel::HandleRecvFromLocal (
		const boost::system::error_code & ec, std::size_t transferred, const std::shared_ptr<LocalReceive> & receive)
	{
		if (m_cancel_resolve)
		{
			LogPrint (eLogDebug, "UDP Client: Ignoring incoming data: stopping");
			return;
		}
		if (ec)
		{
			LogPrint (eLogError, "UDP Client: Reading from socket error: ", ec.message (), ". Restarting listener...");
			RecvFromLocal (); // Restart listener and continue work
			return;
		}
		ForwardLocalDatagram (receive->buffer, transferred, receive->endpoint, true);
		RecvFromLocal ();
	}

	void I2PUDPClientTunnel::ForwardLocalDatagram (
		std::span<uint8_t> buffer, size_t transferred, boost::asio::ip::udp::endpoint sender, bool drainLocal)
	{
		if (!isIdentity)
		{
			LogPrint (eLogWarning, "UDP Client: Remote endpoint not resolved yet");
			return; // drop, remote not resolved
		}
		if (!m_IsSendingAllowed)
		{
			const auto ts1 = i2p::util::GetMillisecondsSinceEpoch ();
			if (!m_IsFirstPacket && ts1 > m_LastRepliableDatagramTime + I2P_UDP_SESSION_TIMEOUT)
			{
				//  reset session
				m_IsFirstPacket = true;
				m_IsSendingAllowed = true;
				m_UnackedDatagrams.clear ();
				CancelAckTimer ();
				m_RTT = 0;
			}
			if (!m_IsSendingAllowed)
			{
				if (!(m_IsFirstPacket && ts1 > m_LastRepliableDatagramTime + I2P_UDP_FIRST_PACKET_RESEND_INTERVAL))
				{
					return;
				}
				// else fall through and send new first packet, previous one wasn't
				// acked in time
			}
		}
		ExpireUnackedDatagrams (i2p::util::GetMillisecondsSinceEpoch ());
		bool isWindowFull = IsWindowFull ();
		if (isWindowFull && i2p::util::GetMillisecondsSinceEpoch () < m_LastWindowProbeTime + GetWindowProbeInterval ())
		{
			// window is full, drop packet
			m_NumWindowDrops++;
			if (m_NumWindowDrops == 1 || !(m_NumWindowDrops % 100))
				LogPrint (eLogWarning, "UDP Client: Window full (front=", m_UnackedDatagrams.front ().first,
					" next=", m_NextSendPacketNum, "), dropped ", m_NumWindowDrops, " packets");
			return;
		}
		auto remotePort = sender.port ();
		if (!m_LastPort || m_LastPort != remotePort)
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			auto itr = m_Sessions.find (remotePort);
			if (itr != m_Sessions.end ())
				m_LastSession = itr->second;
			else
			{
				m_LastSession = std::make_shared<UDPConvo> (boost::asio::ip::udp::endpoint (sender), 0);
				m_Sessions.emplace (remotePort, m_LastSession);
			}
			m_LastPort = remotePort;
		}
		// send off to remote i2p destination
		auto ts = i2p::util::GetMillisecondsSinceEpoch ();
		if (isWindowFull) m_LastWindowProbeTime = ts;
		LogPrint (eLogDebug, "UDP Client: Send ", transferred, " to ", Identity.ToBase32 (), ":", RemotePort);
		auto session = GetDatagramSession ();
		if (!session)
		{
			return;
		}
		uint64_t repliableDatagramInterval = I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL;
		if (m_RTT && m_RTT >= I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL && m_RTT < I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL * 10)
			repliableDatagramInterval = m_RTT / 10; // 10 - 100 ms
		if (isWindowFull || ts > m_LastRepliableDatagramTime + repliableDatagramInterval)
		{
			if (m_DatagramVersion == i2p::datagram::eDatagramV3)
			{
				uint8_t flags = 0;
				if (isWindowFull || !m_RTT || !m_AckTimerSeqn
					|| (!m_UnackedDatagrams.empty ()
						&& ts > m_UnackedDatagrams.back ().second + repliableDatagramInterval)) // last ack request
				{
					flags |= UDP_SESSION_FLAG_ACK_REQUESTED;
					m_UnackedDatagrams.push_back ({ m_NextSendPacketNum, ts });
					ScheduleAckTimer (m_NextSendPacketNum);
				}
				if (m_IsFirstPacket) flags |= UDP_SESSION_FLAG_RESET_SEQN;
				i2p::util::Mapping options;
				options.Put (UDP_SESSION_SEQN, m_NextSendPacketNum);
				if (m_LastReceivedPacketNum > 0) options.Put (UDP_SESSION_ACKED, m_LastReceivedPacketNum);
				if (flags) options.Put (UDP_SESSION_FLAGS, flags);
				m_Destination->SendDatagram (session, buffer.data (), transferred, remotePort, RemotePort, &options);
				if (m_IsFirstPacket) m_IsSendingAllowed = false; // send only one packet at the start and wait ack
			}
			else
				m_Destination->SendDatagram (session, buffer.data (), transferred, remotePort, RemotePort);
			m_LastRepliableDatagramTime = ts;
		}
		else
			m_Destination->SendRawDatagram (session, buffer.data (), transferred, remotePort, RemotePort);
		size_t numPackets = 0;
		while (drainLocal && numPackets < i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE)
		{
			boost::system::error_code drainEc;
			size_t moreBytes = m_LocalSocket->available (drainEc);
			if (drainEc || !moreBytes) break;
			transferred = m_LocalSocket->receive_from (
				boost::asio::buffer (buffer.data (), buffer.size ()), sender, 0, drainEc);
			if (drainEc) break;
			remotePort = sender.port ();
			// TODO: check remotePort
			m_Destination->SendRawDatagram (session, buffer.data (), transferred, remotePort, RemotePort);
			numPackets++;
		}
		if (numPackets)
			LogPrint (eLogDebug, "UDP Client: Sent ", numPackets, " more packets to ", Identity.ToBase32 ());
		m_NextSendPacketNum += static_cast<uint32_t> (numPackets + 1);
		UpdateSendRate (static_cast<uint32_t> (numPackets + 1), ts);
		m_Destination->FlushSendQueue (session);

		// mark convo as active
		if (m_LastSession) m_LastSession->second = ts;
	}

	std::vector<std::shared_ptr<DatagramSessionInfo>> I2PUDPClientTunnel::GetSessions ()
	{
		// TODO: implement
		std::vector<std::shared_ptr<DatagramSessionInfo>> infos;
		return infos;
	}

	void I2PUDPClientTunnel::TryResolving ()
	{
		i2p::util::SetThreadName ("UDP Resolver");
		LogPrint (eLogInfo, "UDP Tunnel: Resolving configured target");

		std::shared_ptr<const Address> remoteAddr;
		while (!m_cancel_resolve.load () && !(remoteAddr = context.GetAddressBook ().GetTunnelAddress (m_RemoteDest)))
		{
			LogPrint (eLogWarning, "UDP Tunnel: Failed to resolve configured target");
			std::unique_lock lock (m_ResolveMutex);
			m_ResolveWake.wait_for (lock, std::chrono::seconds (1), [this] { return m_cancel_resolve.load (); });
		}
		if (m_cancel_resolve.load ())
		{
			LogPrint (eLogError, "UDP Tunnel: Lookup canceled");
			return;
		}
		if (!remoteAddr)
		{
			LogPrint (eLogError, "UDP Tunnel: Target not found");
			return;
		}
		if (!remoteAddr->IsIdentHash ()) // TODO: handle B33
		{
			LogPrint (eLogError, "UDP Tunnel: Invalid target type");
			return;
		}
		LogPrint (eLogInfo, "UDP Tunnel: Target resolved");
		SetIdentity (remoteAddr->identHash);
	}

	void I2PUDPClientTunnel::HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint16_t fromPort, uint16_t toPort,
		const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
	{
		if (isIdentity && from.GetIdentHash () == Identity)
		{
			m_LastReceivedTime = i2p::util::GetMillisecondsSinceEpoch ();
			if (options)
			{
				uint32_t seqn = 0;
				if (options->Get (UDP_SESSION_SEQN, seqn) && seqn > m_LastReceivedPacketNum)
					m_LastReceivedPacketNum = seqn;
				uint8_t flags = 0;
				if (options->Get (UDP_SESSION_FLAGS, flags))
				{
					if ((flags & UDP_SESSION_FLAG_RESET_SEQN) && seqn) m_LastReceivedPacketNum = seqn;
					if (flags & UDP_SESSION_FLAG_ACK_REQUESTED)
					{
						i2p::util::Mapping replyOptions;
						replyOptions.Put (UDP_SESSION_ACKED, m_LastReceivedPacketNum);
						m_Destination->SendDatagram (GetDatagramSession (), nullptr, 0, m_LastPort, RemotePort,
							&replyOptions); // Ack only, no payload
						m_LastRepliableDatagramTime = i2p::util::GetMillisecondsSinceEpoch ();
					}
				}
				if (options->Get (UDP_SESSION_ACKED, seqn)) Acked (seqn);
			}
			if (len > 0) HandleRecvFromI2PRaw (i2p::client::PROTOCOL_TYPE_RAW, fromPort, toPort, buf, len);
		}
		else
			LogPrint (eLogWarning, "UDP Client: Unwarranted traffic from ", from.GetIdentHash ().ToBase32 ());
	}

	void I2PUDPClientTunnel::HandleRecvFromI2PRaw (
		uint8_t /*protocol*/, uint16_t /*fromPort*/, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		m_LastReceivedTime = i2p::util::GetMillisecondsSinceEpoch ();
		std::shared_ptr<UDPConvo> convo;
		{
			std::lock_guard<std::mutex> lock (m_SessionsMutex);
			auto itr = m_Sessions.find (toPort);
			// found convo ?
			if (itr != m_Sessions.end ()) convo = itr->second;
		}
		if (convo)
		{
			// found convo
			if (len > 0)
			{
				LogPrint (eLogDebug, "UDP Client: Got ", len, "B from ", isIdentity ? Identity.ToBase32 () : "");
				boost::system::error_code ec;
				m_LocalSocket->send_to (boost::asio::buffer (buf, len), convo->first, 0, ec);
				if (!ec)
					// mark convo as active
					convo->second = i2p::util::GetMillisecondsSinceEpoch ();
				else
					LogPrint (eLogInfo, "UDP Client: Send exception: ", ec.message (), " to ", convo->first);
			}
		}
		else
			LogPrint (eLogWarning, "UDP Client: Not tracking udp session using port ", (int)toPort);
	}

	void I2PUDPClientTunnel::SetKeepAliveInterval (uint32_t keepAliveInterval)
	{
		// Prepare before replacing authority; destroy the retired timer
		// after unlocking so its cancellation cannot invert admission.
		auto replacement
			= keepAliveInterval ? std::make_unique<boost::asio::steady_timer> (m_LocalDest->GetService ()) : nullptr;
		std::lock_guard admission (m_PeriodicAdmission->mutex);
		m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Maintenance)].reset ();
		m_KeepAliveInterval = keepAliveInterval;
		m_KeepAliveTimer.swap (replacement);
		if (m_IsStarted && m_KeepAliveInterval) ScheduleKeepAliveTimer ();
	}

	void I2PUDPClientTunnel::ScheduleKeepAliveTimer ()
	{
		if (m_PeriodicAdmission->stopRequested.load ()) return;
		if (m_KeepAliveTimer)
		{
			auto & wait = m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Maintenance)];
			wait.reset ();
			auto failedWait = i2p::modern::ScopeExit ([&wait] { wait.reset (); });
			m_KeepAliveTimer->expires_after (std::chrono::seconds (m_KeepAliveInterval));
			m_KeepAliveTimer->async_wait (MakePeriodicHandlerLocked (UDPPeriodicSlot::Maintenance,
				[] (I2PUDPClientTunnel & owner, const boost::system::error_code & error)
				{ owner.HandleKeepAliveTimer (error); }));
			failedWait.dismiss ();
		}
	}

	void I2PUDPClientTunnel::SendKeepAlive ()
	{
		std::optional<boost::asio::ip::udp::endpoint> sender;
		{
			std::lock_guard lock (m_SessionsMutex);
			if (m_LastSession) sender = m_LastSession->first;
		}
		// The pending receive owns its buffer and endpoint. A synthetic
		// empty packet uses only a completed conversation and never drains
		// or rearms the local socket.
		uint8_t empty = 0;
		if (sender) ForwardLocalDatagram (std::span<uint8_t> (&empty, 0), 0, *sender, false);
	}

	void I2PUDPClientTunnel::HandleKeepAliveTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			if (UDPKeepAliveDue (
					i2p::util::GetMillisecondsSinceEpoch (), m_LastRepliableDatagramTime, m_KeepAliveInterval))
				SendKeepAlive ();
			ScheduleKeepAliveTimer ();
		}
	}

	void I2PUDPClientTunnel::ScheduleStatsTimer ()
	{
		if (m_PeriodicAdmission->stopRequested.load ()) return;
		if (m_StatsTimer)
		{
			auto & wait = m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Stats)];
			wait.reset ();
			auto failedWait = i2p::modern::ScopeExit ([&wait] { wait.reset (); });
			m_StatsTimer->expires_after (std::chrono::seconds (10));
			m_StatsTimer->async_wait (MakePeriodicHandlerLocked (UDPPeriodicSlot::Stats,
				[] (I2PUDPClientTunnel & owner, const boost::system::error_code & error)
				{ owner.HandleStatsTimer (error); }));
			failedWait.dismiss ();
		}
	}

	void I2PUDPClientTunnel::HandleStatsTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto session = GetDatagramSession ();
			LogPrint (eLogDebug, "UDP Client: stats rtt=", m_RTT, "/", m_RTTVar, "/", m_MinRTT, "ms rto=", GetRTO (),
				"ms rate=", m_SendRate, "/s window=", GetMaxNumUnackedDatagrams (),
				" unacked=", m_UnackedDatagrams.size (), " nextSeqn=", m_NextSendPacketNum,
				" winDrops=", m_NumWindowDrops, " ackTimeouts=", m_NumAckTimeouts,
				" ackCancelError=", GetAckCancellationError ().value (),
				" pathDrops=", session ? session->GetNumPathDrops () : 0,
				" noPathDrops=", session ? session->GetNumDroppedNoPath () : 0);
			ScheduleStatsTimer ();
		}
	}
}
}

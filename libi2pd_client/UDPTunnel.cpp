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
#include <charconv>
#include <iterator>
#include <limits>
#include <stop_token>
#include <boost/system/system_error.hpp>
#include "Log.h"
#include "util.h"
#include "ClientContext.h"
#include "I2PTunnel.h" // for GetLoopbackAddressFor
#include "UDPTunnel.h"
#include "NetDb.hpp"
#include "SecureBytes.h"
#include "Modern.h"
#include "Timestamp.h"
#include <stdexcept>
#include <exception>

namespace i2p
{
namespace client
{
	namespace
	{
		// New payloads can wait through a cold LeaseSet lookup.
		// ACKs and probes have shorter conversation deadlines.
		i2p::datagram::DatagramDelivery UDPDelivery (const std::shared_ptr<std::atomic<bool>> & canceled,
			uint64_t lifetime = MAX_LEASESET_REQUEST_TIMEOUT + I2P_UDP_MAX_UNACKED_DATAGRAM_TIME)
		{
			i2p::datagram::DatagramDelivery delivery;
			delivery.deadline = i2p::datagram::DatagramDelivery::Clock::now () + std::chrono::milliseconds (lifetime);
			delivery.cancellation = canceled;
			return delivery;
		}

		void RevokeUDPPeriodicAdmission (const std::shared_ptr<UDPPeriodicAdmission> & state) noexcept
		{
			state->ready.store (false, std::memory_order_release);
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
		std::erase_if (m_Peers, [now] (const auto & peer)
			{
				if (peer.expires > now) return false;
				peer.canceled->store (true, std::memory_order_release);
				return true;
			});
		return m_Peers;
	}

	void StreamrSubscriptions::Retire ()
	{
		for (const auto & peer : m_Peers) peer.canceled->store (true, std::memory_order_release);
		m_Peers.clear ();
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
			it->canceled->store (true, std::memory_order_release);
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
			if (!datagrams) throw std::runtime_error ("Streamr destination stopped");
			socket.open (endpoint.protocol ());
			socket.bind (remote ? Endpoint (endpoint.address (), 0) : endpoint);
			socket.non_blocking (true);
			const auto weak = weak_from_this ();
			if (remote)
			{
				localPort = socket.local_endpoint ().port ();
				receiver = datagrams->ClaimRawReceiver (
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
				receiver = datagrams->ClaimReceiver (
					[weak] (const i2p::data::IdentityEx & from, uint16_t port, uint16_t target, const uint8_t * data,
						size_t length, const i2p::util::Mapping *)
					{
						auto self = weak.lock ();
						if (!self || !data || length != 1) return;
						std::lock_guard lock (self->gate);
						if (self->active && target == self->servicePort)
							self->subscriptions.Apply (from.GetIdentHash (), port, { data, length }, Clock::now ());
					},
					servicePort, PROTOCOL_TYPE_DATAGRAM);
			}
			if (!receiver) throw std::runtime_error ("Streamr receiver refused");
			std::lock_guard lock (gate);
			if (remote)
				ScheduleLocked (std::chrono::seconds (0));
			else
			{
				ReceiveLocked ();
				ScheduleLocked (std::chrono::seconds (10));
			}
			active = true;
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
						if (self->datagrams->SendDatagramTo (&control, 1, *self->remote, self->localPort,
								self->servicePort, i2p::datagram::eDatagramV1, UDPDelivery (self->canceled)))
							self->subscribed = true;
						if (self->subscribeRequests < 6) ++self->subscribeRequests;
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
							{
								auto delivery = UDPDelivery (peer.canceled);
								delivery.deadline = std::min (delivery.deadline, peer.expires);
								self->datagrams->SendRawDatagramTo (packet->bytes.data (), count, peer.identity,
									self->servicePort, peer.port, i2p::datagram::DATAGRAM_RAW_PROTOCOL, delivery);
							}
					}
					self->ReceiveLocked ();
				});
		}

		void Retire ()
		{
			{
				std::lock_guard lock (gate);
				active = false;
				canceled->store (true, std::memory_order_release);
				subscriptions.Retire ();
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
		std::shared_ptr<std::atomic<bool>> canceled = std::make_shared<std::atomic<bool>> (false);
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
		GetLocalDestination ()->Start ();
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

	namespace
	{
		constexpr bool Elapsed (uint64_t now, uint64_t since, uint64_t interval)
		{
			return now >= since && now - since >= interval;
		}

		constexpr i2p::datagram::DatagramVersion UDPVersion (uint8_t protocol)
		{
			switch (protocol)
			{
			case PROTOCOL_TYPE_DATAGRAM: return i2p::datagram::eDatagramV1;
			case PROTOCOL_TYPE_DATAGRAM2: return i2p::datagram::eDatagramV2;
			case PROTOCOL_TYPE_DATAGRAM3: return i2p::datagram::eDatagramV3;
			default: return i2p::datagram::eDatagramDefault;
			}
		}

		// A numeric prefix cannot authorize a path reset or ACK.
		template <typename T>
		bool ReadControlValue (const i2p::util::Mapping & options, std::string_view key, T & value)
		{
			if (!options.Contains (key)) return true;
			const auto text = options[key];
			if (text.empty ()) return false;
			const auto end = text.data () + text.size ();
			const auto result = std::from_chars (text.data (), end, value);
			return result.ec == std::errc () && result.ptr == end;
		}
	}

	void UDPConnection::ReceiveControl (const i2p::util::Mapping * options, i2p::datagram::DatagramVersion version)
	{
		if (m_AckAdmission->stopRequested.load ()) return;
		if (!options || version != i2p::datagram::eDatagramV3)
		{
			m_LastReceivedTime = i2p::util::GetMonotonicMilliseconds ();
			return;
		}
		uint32_t sequence = 0, ack = 0;
		uint8_t flags = 0;
		if (!ReadControlValue (*options, UDP_SESSION_SEQN, sequence)
			|| !ReadControlValue (*options, UDP_SESSION_ACKED, ack)
			|| !ReadControlValue (*options, UDP_SESSION_FLAGS, flags)
			|| (flags && !sequence)
			|| (flags & ~(UDP_SESSION_FLAG_RESET_PATH | UDP_SESSION_FLAG_ACK_REQUESTED | UDP_SESSION_FLAG_RESET_SEQN)))
			return;
		m_LastReceivedTime = i2p::util::GetMonotonicMilliseconds ();
		if (ack) Acked (ack);
		if (!sequence) return;
		// Compare serial numbers across wrap. A reset also admits a
		// restarted peer that begins numbering again at one.
		if (!m_LastReceivedPacketNum || (flags & UDP_SESSION_FLAG_RESET_SEQN)
			|| sequence - m_LastReceivedPacketNum < 0x80000000u)
			m_LastReceivedPacketNum = sequence;
		if (!(flags & (UDP_SESSION_FLAG_RESET_PATH | UDP_SESSION_FLAG_ACK_REQUESTED))) return;
		auto session = GetDatagramSession ();
		if (!session) return;
		if (flags & UDP_SESSION_FLAG_RESET_PATH) session->DropSharedRoutingPath ();
		if (flags & UDP_SESSION_FLAG_ACK_REQUESTED)
		{
			i2p::util::Mapping reply;
			reply.Put (UDP_SESSION_ACKED, m_LastReceivedPacketNum);
			if (m_Destination->SendDatagram (session, nullptr, 0, LocalPort, RemotePort, &reply, version,
					UDPDelivery (m_Canceled, I2P_UDP_MAX_UNACKED_DATAGRAM_TIME)))
				m_Destination->FlushSendQueue (session);
		}
	}

	UDPSessionPtr I2PUDPServerTunnel::FindSessionLocked (
		const i2p::data::IdentHash * peer, uint16_t fromPort, uint16_t toPort) const
	{
		auto [first, end] = m_Sessions.equal_range (GetSessionIndex (fromPort, toPort));
		UDPSessionPtr match;
		for (; first != end; ++first)
		{
			if (peer && first->second->Identity != *peer) continue;
			if (match) return nullptr; // unbound RAW cannot disambiguate two owners
			match = first->second;
		}
		return match;
	}

	void I2PUDPServerTunnel::HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint8_t protocol,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
	{
		const auto version = UDPVersion (protocol);
		if (!version || (m_inPort && m_inPort != toPort) || (len && !buf)) return;
		UDPSessionPtr route;
		if (!len && options && !options->IsEmpty ())
		{
			// Control packets neither open a replacement socket nor
			// keep an idle conversation alive. Only an empty packet
			// with no options is a keepalive.
			{
				std::lock_guard lock (m_SessionsMutex);
				route = FindSessionLocked (&from.GetIdentHash (), fromPort, toPort);
			}
			if (!route || version != route->replyVersion
				|| Elapsed (i2p::util::GetMonotonicMilliseconds (), route->LastActivity.load (), I2P_UDP_SESSION_TIMEOUT))
				return;
			route->ReceiveControl (options, version);
			return;
		}
		route = ObtainUDPSession (from, toPort, fromPort);
		if (!route || !route->Forward ({ buf, len })) return;
		if (route->replyVersion != version)
		{
			route->ResetWindow ();
			route->replyVersion = version;
		}
		route->ReceiveControl (options, version);
	}

	void I2PUDPServerTunnel::HandleRecvFromI2PRaw (const i2p::data::IdentHash * peer, uint8_t protocol,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (protocol != i2p::client::PROTOCOL_TYPE_RAW || !len || !buf || (m_inPort && m_inPort != toPort)) return;
		UDPSessionPtr match;
		{
			std::lock_guard lock (m_SessionsMutex);
			match = FindSessionLocked (peer, fromPort, toPort);
		}
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (match && !Elapsed (now, match->LastActivity.load (), I2P_UDP_SESSION_TIMEOUT))
		{
			if (match->Forward ({ buf, len }, peer != nullptr) && peer) match->m_LastReceivedTime = now;
		}
		else if (++m_NumRawNoSession == 1 || !(m_NumRawNoSession % 256))
			LogPrint (eLogWarning, "UDP Server: raw datagram without a unique route, dropped ", m_NumRawNoSession);
	}

	void I2PUDPServerTunnel::ExpireStale (const uint64_t delta)
	{
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		std::vector<UDPSessionPtr> retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			retired.reserve (m_Sessions.size ());
			for (auto it = m_Sessions.begin (); it != m_Sessions.end ();)
			{
				const auto last = it->second->LastActivity.load (std::memory_order_relaxed);
				if (delta && (now < last || now - last < delta))
				{
					++it;
					continue;
				}
				retired.push_back (it->second);
				it = m_Sessions.erase (it);
			}
		}
		// Never wait for a receive or an ACK while holding the registry.
		for (const auto & route : retired) route->Stop ();
	}

	void I2PUDPClientTunnel::ExpireStale (const uint64_t delta)
	{
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		std::vector<std::shared_ptr<UDPConvo>> retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			retired.reserve (m_Sessions.size ());
			for (auto it = m_Sessions.begin (); it != m_Sessions.end ();)
			{
				if (!ExpiredLocked (*it->second, now, delta))
				{
					++it;
					continue;
				}
				if (m_LastSession == it->second) m_LastSession.reset ();
				retired.push_back (it->second);
				it = m_Sessions.erase (it);
			}
		}
		for (const auto & route : retired) route->Stop ();
	}

	bool I2PUDPClientTunnel::ExpiredLocked (const UDPConvo & route, uint64_t now, uint64_t delta) const
	{
		if (!delta) return true;
		// Keep just the last admitted sender through its next idle
		// deadline. A missed send still has a finite grace period.
		if (delta == I2P_UDP_SESSION_TIMEOUT && &route == m_LastSession.get () && m_KeepAliveInterval)
			delta += static_cast<uint64_t> (m_KeepAliveInterval) * 1000;
		return Elapsed (now, route.lastActivity, delta);
	}

	UDPSessionPtr I2PUDPServerTunnel::ObtainUDPSession (
		const i2p::data::IdentityEx & from, uint16_t localPort, uint16_t remotePort)
	{
		const auto & identity = from.GetIdentHash ();
		bool expired = false;
		{
			std::lock_guard lock (m_SessionsMutex);
			if (auto match = FindSessionLocked (&identity, remotePort, localPort))
			{
				if (!Elapsed (i2p::util::GetMonotonicMilliseconds (), match->LastActivity.load (),
						I2P_UDP_SESSION_TIMEOUT))
					return match;
				expired = true;
			}
			else if (m_Sessions.size () >= i2p::datagram::DATAGRAM_SESSIONS_MAX_SIZE) return nullptr;
		}
		if (expired) ExpireStale ();
		const auto address = m_IsUniqueLocal && m_LocalAddress.is_v4 () && m_LocalAddress.is_loopback ()
			? GetLoopbackAddressFor (identity) : m_LocalAddress;
		try
		{
			auto route = std::make_shared<UDPSession> (boost::asio::ip::udp::endpoint (address, 0),
				m_LocalDest, m_RemoteEndpoint, identity, localPort, remotePort);
			route->SetMaxWindow (m_MaxWindow);
			std::lock_guard lock (m_SessionsMutex);
			if (auto match = FindSessionLocked (&identity, remotePort, localPort)) return match;
			if (m_Sessions.size () >= i2p::datagram::DATAGRAM_SESSIONS_MAX_SIZE) return nullptr;
			// Publish before a receive can retain the socket. Roll back
			// registration on failure so a subsequent packet can retry.
			const auto it = m_Sessions.emplace (GetSessionIndex (remotePort, localPort), route);
			auto rollback = i2p::modern::ScopeExit ([&] { m_Sessions.erase (it); });
			route->Receive ();
			rollback.dismiss ();
			return route;
		}
		catch (const boost::system::system_error & error)
		{
			LogPrint (eLogWarning, "UDP Server: local session unavailable, error ", error.code ().value ());
			return nullptr;
		}
	}

	void UDPConnection::Start ()
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		if (m_AckAdmission->stopped) ResetWindowLocked ();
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
		m_Canceled->store (true, std::memory_order_release);
		RevokeProbeLocked ();
		CancelAckTimerLocked ();
	}

	void UDPConnection::CancelAckTimer ()
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		RevokeProbeLocked ();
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
		if (!seqn || m_AckAdmission->stopped || m_AckAdmission->stopRequested.load ()) return;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		ExpireUnackedDatagramsLocked (now);
		// A probe can only cover data already outstanding when it
		// was sent. Never infer an ACK from a missing timer sequence.
		const bool probe = seqn == m_ProbeSequence;
		const auto through = probe ? m_ProbeThrough : seqn;
		const auto it = std::ranges::find_if (m_UnackedDatagrams,
			[through] (const auto & request) { return request.first == through; });
		if (it == m_UnackedDatagrams.end ()) return;
		if (!probe && m_IsSendingAllowed && now > it->second) UpdateRTT (now - it->second, now);
		const auto after = std::next (it);
		while (m_UnackedDatagrams.begin () != after) PopRequestLocked ();
		m_IsSendingAllowed = true;
		m_IsFirstPacket = false;
		m_NumAckTimeoutsInRow = 0;
		CancelAckTimerLocked ();
		if (!m_UnackedDatagrams.empty ()) ScheduleAckTimerLocked (m_UnackedDatagrams.front ().first);
	}

	void UDPConnection::ResetWindow ()
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		if (!m_AckAdmission->stopRequested.load ()) ResetWindowLocked ();
	}

	void UDPConnection::ResetWindowLocked ()
	{
		auto next = std::make_shared<std::atomic<bool>> (false);
		m_Canceled->store (true, std::memory_order_release);
		m_Canceled = std::move (next);
		RevokeProbeLocked ();
		CancelAckTimerLocked ();
		m_UnackedDatagrams.clear ();
		m_LastReceivedPacketNum = m_NumAckTimeoutsInRow = 0;
		m_LastReceivedTime = m_LastRepliableDatagramTime = m_LastWindowProbeTime = 0;
		m_RTT = m_RTTVar = m_MinRTT = m_MinRTTCandidate = m_MinRTTUpdateTime = 0;
		m_SendRateUpdateTime = m_SendRateMaxTime = 0;
		m_NumSentSinceRateUpdate = m_SendRate = 0;
		m_IsFirstPacket = m_IsSendingAllowed = true;
	}

	void UDPConnection::AdvanceSequence ()
	{
		if (++m_NextSendPacketNum == 0) ++m_NextSendPacketNum;
	}

	bool UDPConnection::SendPacket (const std::shared_ptr<i2p::datagram::DatagramSession> & session,
		std::span<const uint8_t> payload, i2p::datagram::DatagramVersion version, uint64_t now,
		bool fromClient, bool keepAlive)
	{
		if (!isIdentity || !m_Destination || !session || session->GetRemoteIdent () != Identity
			|| !i2p::datagram::IsDatagramVersionSupported (version)
			|| m_AckAdmission->stopRequested.load () || payload.size () > i2p::datagram::MAX_DATAGRAM_SIZE)
			return false;
		ExpireUnackedDatagrams (now);
		if (keepAlive)
		{
			// Keepalives never release a blocked first packet or
			// refresh an outstanding ACK request.
			if (!m_UnackedDatagrams.empty () || !payload.empty ()) return false;
			if (!m_Destination->SendDatagram (session, nullptr, 0, LocalPort, RemotePort, nullptr, version,
					UDPDelivery (m_Canceled)))
				return false;
			m_LastRepliableDatagramTime = now;
			return true;
		}
		if (!m_IsSendingAllowed && !Elapsed (now, m_LastRepliableDatagramTime, I2P_UDP_FIRST_PACKET_RESEND_INTERVAL))
			return false;
		const bool full = IsWindowFull ();
		if (full && (m_UnackedDatagrams.size () >= GetMaxNumUnackedDatagrams ()
				|| (m_LastWindowProbeTime && !Elapsed (now, m_LastWindowProbeTime, GetWindowProbeInterval ()))))
		{
			++m_NumWindowDrops;
			return false;
		}
		const auto interval = m_RTT >= I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL
				&& m_RTT < I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL * 10
			? m_RTT / 10 : I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL;
		// Java's I2PTunnelUDPServerBase subscribes only to protocol
		// 17. Its client base also accepts raw replies on protocol 18.
		const bool repliable = !m_LastRepliableDatagramTime || full || !m_IsSendingAllowed
			|| (fromClient && version == i2p::datagram::eDatagramV1)
			|| (fromClient && m_IsFirstPacket && version == i2p::datagram::eDatagramV3)
			|| Elapsed (now, m_LastRepliableDatagramTime, interval);
		if (!repliable)
		{
			if (!m_Destination->SendRawDatagram (session, payload.data (), payload.size (), LocalPort, RemotePort,
					i2p::datagram::DATAGRAM_RAW_PROTOCOL, UDPDelivery (m_Canceled)))
				return false;
		}
		else
		{
			i2p::util::Mapping options;
			const bool request = version == i2p::datagram::eDatagramV3;
			if (request)
			{
				options.Put (UDP_SESSION_SEQN, m_NextSendPacketNum);
				if (m_LastReceivedPacketNum) options.Put (UDP_SESSION_ACKED, m_LastReceivedPacketNum);
				uint8_t flags = UDP_SESSION_FLAG_ACK_REQUESTED;
				if (m_IsFirstPacket || m_NextSendPacketNum == 1) flags |= UDP_SESSION_FLAG_RESET_SEQN;
				options.Put (UDP_SESSION_FLAGS, flags);
			}
			if (!m_Destination->SendDatagram (session, payload.data (), payload.size (), LocalPort, RemotePort,
					request ? &options : nullptr, version, UDPDelivery (m_Canceled)))
				return false;
			// Refused submissions consume no sequence, timer, first
			// packet allowance or slot in the send window.
			if (request)
			{
				if (!m_LastReceivedTime) m_LastReceivedTime = now;
				m_UnackedDatagrams.emplace_back (m_NextSendPacketNum, now);
				ScheduleAckTimer (m_NextSendPacketNum);
				if (fromClient && m_IsFirstPacket) m_IsSendingAllowed = false;
			}
			if (full) m_LastWindowProbeTime = now;
			m_LastRepliableDatagramTime = now;
		}
		AdvanceSequence ();
		UpdateSendRate (1, now);
		return true;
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
			if (Elapsed (ts, m_MinRTTUpdateTime, I2P_UDP_MIN_RTT_EXPIRATION_TIMEOUT))
			{
				m_MinRTT = m_MinRTTCandidate;
				m_MinRTTCandidate = 0;
				m_MinRTTUpdateTime = ts;
			}
		}
	}

	void UDPConnection::UpdateSendRate (uint32_t numDatagrams, uint64_t ts)
	{
		constexpr auto maximum = std::numeric_limits<uint32_t>::max ();
		if (!m_SendRateUpdateTime || ts < m_SendRateUpdateTime)
		{
			m_NumSentSinceRateUpdate = numDatagrams;
			m_SendRateUpdateTime = ts;
			return;
		}
		m_NumSentSinceRateUpdate += std::min (numDatagrams, maximum - m_NumSentSinceRateUpdate);
		uint64_t interval = ts - m_SendRateUpdateTime;
		if (interval < I2P_UDP_SEND_RATE_INTERVAL) return;
		const auto perSecond = static_cast<uint64_t> (m_NumSentSinceRateUpdate) * 1000 / interval;
		const auto rate = static_cast<uint32_t> (std::min<uint64_t> (perSecond, maximum));
		m_NumSentSinceRateUpdate = 0;
		m_SendRateUpdateTime = ts;
		// best rate of the last few seconds, a rate following every dip would
		// shrink the window
		if (rate >= m_SendRate || Elapsed (ts, m_SendRateMaxTime, I2P_UDP_SEND_RATE_EXPIRATION_TIMEOUT))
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
		const auto window = static_cast<uint64_t> (I2P_UDP_WINDOW_GAIN) * m_SendRate
			* (m_MinRTT + I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL) / 1000;
		const auto limit = std::clamp (m_MaxWindow, I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS,
			I2P_UDP_MAX_NUM_UNACKED_DATAGRAMS);
		return static_cast<size_t> (std::clamp<uint64_t> (window, I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS, limit));
	}

	bool UDPConnection::IsWindowFull () const
	{
		if (m_UnackedDatagrams.empty ()) return false;
		const auto first = m_UnackedDatagrams.front ().first;
		// The zero sequence is skipped when crossing UINT32_MAX.
		const auto distance = m_NextSendPacketNum - first - (m_NextSendPacketNum < first ? 1u : 0u);
		return distance >= GetMaxNumUnackedDatagrams ();
	}

	void UDPConnection::ExpireUnackedDatagrams (uint64_t ts)
	{
		std::lock_guard lock (m_AckAdmission->mutex);
		ExpireUnackedDatagramsLocked (ts);
	}

	void UDPConnection::RevokeProbeLocked () noexcept
	{
		if (m_ProbeCanceled) m_ProbeCanceled->store (true, std::memory_order_release);
		m_ProbeCanceled.reset ();
		m_ProbeSequence = m_ProbeThrough = 0;
	}

	void UDPConnection::PopRequestLocked ()
	{
		if (m_UnackedDatagrams.front ().first == m_ProbeThrough) RevokeProbeLocked ();
		m_UnackedDatagrams.pop_front ();
	}

	void UDPConnection::ExpireUnackedDatagramsLocked (uint64_t now)
	{
		while (!m_UnackedDatagrams.empty ()
			&& Elapsed (now, m_UnackedDatagrams.front ().second, I2P_UDP_MAX_UNACKED_DATAGRAM_TIME))
			PopRequestLocked ();
		if (m_UnackedDatagrams.empty ())
		{
			if (m_AckAdmission->wait) CancelAckTimerLocked ();
			m_AckTimerSeqn = 0;
			m_NumAckTimeoutsInRow = 0;
			m_IsSendingAllowed = true;
		}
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
		// With no RTT sample the normal RTO equals the lifetime of
		// the data. Leave room for a first probe before expiry.
		const auto initial = m_RTT ? GetRTO () : I2P_UDP_FIRST_PACKET_RESEND_INTERVAL;
		uint64_t timeout = initial << shift;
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
		ProbeLocked (i2p::util::GetMonotonicMilliseconds ());
	}

	void UDPConnection::ProbeLocked (uint64_t ts)
	{
		ExpireUnackedDatagramsLocked (ts);
		if (m_UnackedDatagrams.empty ()) return;
		m_NumAckTimeouts++;
		m_NumAckTimeoutsInRow++;
		// timeouts happen under congestion, only silence means the path
		// is dead
		bool resetPath = m_NumAckTimeoutsInRow >= I2P_UDP_MAX_NUM_ACK_TIMEOUTS
			&& Elapsed (ts, m_LastReceivedTime, I2P_UDP_MAX_UNACKED_DATAGRAM_TIME);
		bool resetPeerPath = resetPath && Elapsed (ts, m_LastReceivedTime, I2P_UDP_PEER_PATH_RESET_TIMEOUT);
		LogPrint (eLogWarning, "UDP Connection: Packet ", m_AckTimerSeqn.load (), " was not acked, rtt ", m_RTT, "/",
			m_RTTVar, "ms, ", m_NumAckTimeoutsInRow, " in a row, ", m_NumAckTimeouts, " total",
			resetPath ? ", resetting path" : "");
		m_AckTimerSeqn = 0;
		// probe the peer, reset path only after several timeouts in a row
		uint8_t flags = UDP_SESSION_FLAG_ACK_REQUESTED;
		if (resetPeerPath) flags |= UDP_SESSION_FLAG_RESET_PATH | UDP_SESSION_FLAG_RESET_SEQN;
		i2p::util::Mapping options;
		options.Put (UDP_SESSION_FLAGS, flags);
		options.Put (UDP_SESSION_SEQN, m_NextSendPacketNum);
		// Keep the RTO cadence even when older entries expire in a
		// burst. Probes never become outstanding data.
		ScheduleAckTimerLocked (0);
		const auto last = m_UnackedDatagrams.back ().second;
		const auto age = ts > last ? ts - last : 0;
		// During a burst the latest real packet already requested
		// an ACK. Avoid sending a second request in the same interval.
		if (age >= I2P_UDP_MAX_UNACKED_DATAGRAM_TIME
			|| (!resetPath && age < I2P_UDP_REPLIABLE_DATAGRAM_INTERVAL)) return;
		auto session = GetDatagramSession ();
		if (session)
		{
			if (resetPath)
			{
				session->DropSharedRoutingPath ();
				m_NumAckTimeoutsInRow = 0;
			}
			auto pending = std::make_shared<std::atomic<bool>> (false);
			const auto delivery = UDPDelivery (pending, I2P_UDP_MAX_UNACKED_DATAGRAM_TIME - age);
			if (m_Destination->SendDatagram (session, nullptr, 0, LocalPort, RemotePort, &options,
					i2p::datagram::eDatagramV3, delivery))
			{
				RevokeProbeLocked ();
				m_ProbeCanceled = std::move (pending);
				if (resetPath) session->RequestUpdatedLeaseSet (delivery);
				m_ProbeThrough = m_UnackedDatagrams.back ().first;
				m_ProbeSequence = m_NextSendPacketNum;
				AdvanceSequence ();
				m_Destination->FlushSendQueue (session);
			}
		}
	}

	std::shared_ptr<i2p::datagram::DatagramSession> UDPConnection::GetDatagramSession ()
	{
		// A retained session can outlive eviction or destination rotation.
		// Only the destination can select a current session for this identity.
		if (!isIdentity || !m_Destination) return nullptr;
		auto session = m_Destination->GetSession (Identity);
		if (m_BlindedPeer && (!session || !session->BindBlindedPeer (m_BlindedPeer))) return nullptr;
		return session;
	}

	UDPSession::UDPSession (boost::asio::ip::udp::endpoint localEndpoint,
		const std::shared_ptr<i2p::client::ClientDestination> & localDestination,
		const boost::asio::ip::udp::endpoint & endpoint, const i2p::data::IdentHash & to, uint16_t ourPort,
		uint16_t theirPort)
		: UDPConnection (localDestination->GetService (), localDestination->GetDatagramDestination (), ourPort, theirPort)
		, IPSocket (localDestination->GetService (), localEndpoint)
		, SendEndpoint (endpoint)
		, BoundEndpoint (IPSocket.local_endpoint ())
		, LastActivity (i2p::util::GetMonotonicMilliseconds ())
	{
		SetIdentity (to);
		Start ();
		IPSocket.set_option (boost::asio::socket_base::receive_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
		IPSocket.set_option (boost::asio::socket_base::send_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
		IPSocket.non_blocking (true);
		// Receive is not called here: it takes a shared pointer to this
		// session, which does not exist yet while the constructor runs
	}

	bool UDPSession::Forward (std::span<const uint8_t> payload, bool bound)
	{
		std::lock_guard lock (m_ReceiveMutex);
		if (m_ReceiveStopped || !IPSocket.is_open ()) return false;
		if (!payload.empty ())
		{
			boost::system::error_code error;
			const auto sent = IPSocket.send_to (boost::asio::buffer (payload.data (), payload.size ()),
				SendEndpoint, 0, error);
			if (error || sent != payload.size ()) return false;
		}
		if (bound) LastActivity.store (i2p::util::GetMonotonicMilliseconds (), std::memory_order_relaxed);
		return true;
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
		if (!ecode && FromEndpoint != SendEndpoint)
		{
			// This socket belongs to one configured service, even when
			// other processes can send packets to its ephemeral port.
			ReceiveLocked ();
			return;
		}
		if (!ecode)
		{
			const auto ts = i2p::util::GetMonotonicMilliseconds ();
			auto session = GetDatagramSession ();
			if (len > sizeof (m_Buffer) || !SendPacket (session, { m_Buffer, len }, replyVersion, ts, false))
			{
				ReceiveLocked ();
				return;
			}
			for (size_t read = 1; !IsWindowFull () && read < i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE; ++read)
			{
				boost::system::error_code ec;
				size_t moreBytes = IPSocket.available (ec);
				if (ec || !moreBytes) break;
				len = IPSocket.receive_from (boost::asio::buffer (m_Buffer, I2P_UDP_MAX_MTU), FromEndpoint, 0, ec);
				if (ec || len > sizeof (m_Buffer)) break;
				if (FromEndpoint != SendEndpoint) continue;
				if (!SendPacket (session, { m_Buffer, len }, replyVersion, ts, false)) break;
			}
			m_Destination->FlushSendQueue (session);
			LastActivity = ts;
			ReceiveLocked ();
		}
		else if (ecode != boost::asio::error::operation_aborted && ecode != boost::asio::error::bad_descriptor)
		{
			// A single ICMP error need not disable the session until expiry.
			LogPrint (eLogInfo, "UDPSession: receive failed, error ", ecode.value ());
			ReceiveLocked ();
		}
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
			if (!dgram) throw std::runtime_error ("UDP server destination stopped");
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
			const auto claimed = dgram->ClaimTunnelReceiversWithPeer (
				[weakOwner, weakAdmission] (const i2p::data::IdentityEx & from, uint8_t protocol, uint16_t fromPort,
					uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || !admission->ready.load (std::memory_order_acquire)) return;
					std::lock_guard lock (admission->mutex);
					if (admission->stopRequested.load ()) return;
					owner->HandleRecvFromI2P (from, protocol, fromPort, toPort, buf, len, options);
				},
				[weakOwner, weakAdmission] (const i2p::data::IdentHash * peer, uint8_t protocol,
					uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || !admission->ready.load (std::memory_order_acquire)) return;
					std::lock_guard lock (admission->mutex);
					if (admission->stopRequested.load ()) return;
					owner->HandleRecvFromI2PRaw (peer, protocol, fromPort, toPort, buf, len);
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
			m_PeriodicAdmission->ready.store (true, std::memory_order_release);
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
				// Preserve startup failure and keep cleanup retryable.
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
				auto session = s->m_Destination ? s->m_Destination->FindSession (s->Identity) : nullptr;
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
		decltype (m_Sessions) retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			retired.swap (m_Sessions);
		}
		for (const auto & entry : retired) entry.second->Stop ();
		m_StartCleanupFailed = false;
		m_IsStarted = false;
	}

	std::vector<std::shared_ptr<DatagramSessionInfo>> I2PUDPServerTunnel::GetSessions ()
	{
		std::vector<UDPSessionPtr> routes;
		{
			std::lock_guard lock (m_SessionsMutex);
			routes.reserve (m_Sessions.size ());
			for (const auto & entry : m_Sessions) routes.push_back (entry.second);
		}
		std::vector<std::shared_ptr<DatagramSessionInfo>> sessions;
		sessions.reserve (routes.size ());
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		auto local = std::make_shared<const i2p::data::IdentHash> (m_LocalDest->GetIdentHash ());
		for (const auto & route : routes)
		{
			auto info = std::make_shared<DatagramSessionInfo> ();
			info->Name = m_Name;
			info->LocalIdent = local;
			info->RemoteIdent = std::make_shared<const i2p::data::IdentHash> (route->Identity);
			info->LocalEndpoint = route->BoundEndpoint;
			info->RemoteEndpoint = route->SendEndpoint;
			const auto last = route->LastActivity.load (std::memory_order_relaxed);
			info->idle = now > last ? now - last : 0;
			if (auto destination = route->m_Destination)
			{
				if (auto path = destination->GetInfoForRemote (route->Identity))
				{
					info->CurrentIBGW = path->IBGW;
					info->CurrentOBEP = path->OBEP;
				}
			}
			sessions.push_back (std::move (info));
		}
		return sessions;
	}

	// Requests may be coalesced by the destination. Stop revokes only
	// this wait, never another client's lookup for the same store key.
	// The callback borrows neither the tunnel nor the resolver stack.
	struct I2PUDPClientTunnel::BlindedQuery
	{
		void Finish (std::shared_ptr<const i2p::data::LeaseSet> value)
		{
			std::lock_guard lock (mutex);
			if (done) return;
			if (!value) waiter.request_stop ();
			result = std::move (value);
			done = true;
			wake.notify_one ();
		}

		std::shared_ptr<const i2p::data::LeaseSet> Wait ()
		{
			std::unique_lock lock (mutex);
			if (!wake.wait_for (lock, std::chrono::milliseconds (MAX_LEASESET_REQUEST_TIMEOUT),
					[this] { return done; }))
				waiter.request_stop ();
			done = true;
			return std::move (result);
		}

		std::mutex mutex;
		std::condition_variable wake;
		std::stop_source waiter;
		std::shared_ptr<const i2p::data::LeaseSet> result;
		bool done = false;
	};

	I2PUDPClientTunnel::I2PUDPClientTunnel (std::string_view name, std::string_view remoteDest,
		const boost::asio::ip::udp::endpoint & localEndpoint,
		std::shared_ptr<i2p::client::ClientDestination> localDestination, uint16_t remotePort, bool gzip,
		i2p::datagram::DatagramVersion datagramVersion)
		: m_Name (name)
		, m_RemoteDest (remoteDest)
		, m_LocalDest (localDestination)
		, m_LocalEndpoint (localEndpoint)
		, m_BoundEndpoint (localEndpoint)
		, m_ResolveThread (std::nullopt)
		, m_LocalSocket (nullptr)
		, RemotePort (remotePort)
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
		return MakeUDPPeriodicHandlerLocked<I2PUDPClientTunnel> (
			m_PeriodicAdmission, weak_from_this (), slot, std::move (action));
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
			// Reset flag in case of tunnel reload
			if (m_cancel_resolve.load ()) m_cancel_resolve.store (false);

			m_LocalSocket.reset (new boost::asio::ip::udp::socket (m_LocalDest->GetService (), m_LocalEndpoint));
			m_LocalSocket->set_option (boost::asio::socket_base::receive_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
			m_LocalSocket->set_option (boost::asio::socket_base::send_buffer_size (I2P_UDP_SOCKET_BUFFER_SIZE));
			m_LocalSocket->non_blocking (true);

			// Reopen destination admission before claiming this run's ports.
			m_LocalDest->Start ();
			auto dgram = m_LocalDest->CreateDatagramDestination (m_Gzip, m_DatagramVersion);
			if (!dgram) throw std::runtime_error ("UDP client destination stopped");
			{
				std::lock_guard lock (m_SessionsMutex);
				m_BoundEndpoint = m_LocalSocket->local_endpoint ();
				m_Destination = dgram;
			}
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
			const auto claimed = dgram->ClaimTunnelReceiversWithPeer (
				[weakOwner, weakAdmission] (const i2p::data::IdentityEx & from, uint8_t protocol, uint16_t fromPort,
					uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || !admission->ready.load (std::memory_order_acquire)) return;
					std::lock_guard lock (admission->mutex);
					if (admission->stopRequested.load ()) return;
					owner->HandleRecvFromI2P (from, protocol, fromPort, toPort, buf, len, options);
				},
				[weakOwner, weakAdmission] (const i2p::data::IdentHash * peer, uint8_t protocol,
					uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
				{
					auto owner = weakOwner.lock ();
					if (!owner) return;
					auto admission = weakAdmission.lock ();
					if (!admission || !admission->ready.load (std::memory_order_acquire)) return;
					std::lock_guard lock (admission->mutex);
					if (admission->stopRequested.load ()) return;
					owner->HandleRecvFromI2PRaw (peer, protocol, fromPort, toPort, buf, len);
				},
				0);
			m_DatagramReceiver = claimed.first;
			m_RawReceiver = claimed.second;

			std::lock_guard admission (m_PeriodicAdmission->mutex);
			RecvFromLocal ();
			if (m_KeepAliveInterval) ScheduleKeepAliveTimer ();
			m_StatsTimer.reset (new boost::asio::steady_timer (m_LocalDest->GetService ()));
			ScheduleStatsTimer ();
			if (checkpoint) checkpoint ();
			// No fallible publication follows resolver construction. A failed
			// startup therefore never has a newly created borrowing thread.
			m_ResolveThread.emplace ([this] () { TryResolving (); });
			m_PeriodicAdmission->ready.store (true, std::memory_order_release);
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
			if (m_ResolveQuery) m_ResolveQuery->Finish (nullptr);
		}
		m_ResolveWake.notify_one ();

		decltype (m_Sessions) retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			retired.swap (m_Sessions);
			m_LastSession.reset ();
		}
		for (const auto & entry : retired) entry.second->Stop ();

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
		{
			std::lock_guard lock (m_SessionsMutex);
			isIdentity.store (false, std::memory_order_release);
			m_BlindedPeer.reset ();
			m_Destination.reset ();
		}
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
			[owner = weak_from_this (),
				receive, weakAdmission = std::weak_ptr<UDPPeriodicAdmission> (m_PeriodicAdmission)] (
				const boost::system::error_code & ecode, std::size_t transferred)
			{
				auto s = owner.lock ();
				if (!s) return;
				auto state = weakAdmission.lock ();
				if (!state) return;
				std::lock_guard admission (state->mutex);
				if (!state->ready.load () || state->stopRequested.load () || s->m_LocalReceive != receive) return;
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
		ForwardLocalDatagram (receive->buffer, transferred, receive->endpoint);
		RecvFromLocal ();
	}

	void I2PUDPClientTunnel::ForwardLocalDatagram (
		std::span<uint8_t> buffer, size_t transferred, boost::asio::ip::udp::endpoint sender)
	{
		// The resolver already reports failure. A busy listener must
		// not generate a log entry for each dropped packet.
		if (!isIdentity) return;
		if (!m_Destination || transferred > buffer.size ()) return;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		std::shared_ptr<i2p::datagram::DatagramSession> session;

		// Treat each drained endpoint exactly like a separate receive.
		// Count reads independently so rejected packets also consume budget.
		bool sent = false;
		auto forward = [&] ()
		{
			if (transferred > i2p::datagram::MAX_DATAGRAM_SIZE) return;
			const auto route = SelectLocal (sender, now);
			if (!route) return;
			if (!session) session = route->GetDatagramSession ();
			if (!route->SendPacket (session, buffer.first (transferred), m_DatagramVersion, now, true))
				return;
			TrackLocal (route, now);
			sent = true;
		};
		forward ();
		for (size_t read = 1; m_LocalSocket && !m_PeriodicAdmission->stopRequested.load ()
				&& read < i2p::datagram::DATAGRAM_SEND_QUEUE_MAX_SIZE; ++read)
		{
			boost::system::error_code drainEc;
			if (!m_LocalSocket->available (drainEc) || drainEc) break;
			transferred = m_LocalSocket->receive_from (
				boost::asio::buffer (buffer.data (), buffer.size ()), sender, 0, drainEc);
			if (drainEc) break;
			if (transferred > buffer.size ()) break;
			forward ();
		}
		if (sent) m_Destination->FlushSendQueue (session);
	}

	std::shared_ptr<I2PUDPClientTunnel::UDPConvo> I2PUDPClientTunnel::SelectLocal (
		const boost::asio::ip::udp::endpoint & sender, uint64_t now)
	{
		if (!sender.port () || sender.address ().is_unspecified ()) return nullptr;
		std::shared_ptr<UDPConvo> retired;
		{
			std::lock_guard lock (m_SessionsMutex);
			auto it = m_Sessions.find (sender.port ());
			if (it != m_Sessions.end ())
			{
				// Only the port crosses I2P. A different local socket
				// cannot share its live reply route.
				if (!ExpiredLocked (*it->second, now, I2P_UDP_SESSION_TIMEOUT))
					return it->second->endpoint == sender ? it->second : nullptr;
				retired = std::move (it->second);
				if (m_LastSession == retired) m_LastSession.reset ();
				m_Sessions.erase (it);
			}
			if (m_Sessions.size () >= i2p::datagram::DATAGRAM_SESSIONS_MAX_SIZE) return nullptr;
		}
		if (retired) retired->Stop ();
		return std::make_shared<UDPConvo> (*this, sender);
	}

	void I2PUDPClientTunnel::TrackLocal (const std::shared_ptr<UDPConvo> & route, uint64_t now)
	{
		// No reply can target a newly selected sender until a packet
		// has actually entered the datagram queue.
		std::lock_guard lock (m_SessionsMutex);
		m_Sessions.try_emplace (route->LocalPort, route);
		route->lastActivity = now;
		m_LastSession = route;
	}

	std::vector<std::shared_ptr<DatagramSessionInfo>> I2PUDPClientTunnel::GetSessions ()
	{
		std::vector<std::shared_ptr<DatagramSessionInfo>> sessions;
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		std::shared_ptr<i2p::datagram::DatagramDestination> destination;
		std::shared_ptr<const i2p::data::IdentHash> remote;
		{
			std::lock_guard lock (m_SessionsMutex);
			if (!isIdentity.load (std::memory_order_acquire) || m_Sessions.empty ()) return sessions;
			destination = m_Destination;
			remote = std::make_shared<const i2p::data::IdentHash> (Identity);
			sessions.reserve (m_Sessions.size ());
			for (const auto & entry : m_Sessions)
			{
				auto info = std::make_shared<DatagramSessionInfo> ();
				info->Name = m_Name;
				info->RemoteIdent = remote;
				info->LocalEndpoint = m_BoundEndpoint;
				info->RemoteEndpoint = entry.second->endpoint;
				const auto last = entry.second->lastActivity;
				info->idle = now > last ? now - last : 0;
				sessions.push_back (std::move (info));
			}
		}
		// Querying the console must not construct a fresh session or
		// initiate resolution when a cached path has expired.
		const auto path = destination ? destination->GetInfoForRemote (*remote) : nullptr;
		auto local = std::make_shared<const i2p::data::IdentHash> (m_LocalDest->GetIdentHash ());
		for (auto & info : sessions)
		{
			info->LocalIdent = local;
			if (!path) continue;
			info->CurrentIBGW = path->IBGW;
			info->CurrentOBEP = path->OBEP;
		}
		return sessions;
	}

	std::shared_ptr<const i2p::data::LeaseSet> I2PUDPClientTunnel::ResolveBlinded (
		const std::shared_ptr<const i2p::data::BlindedPublicKey> & target)
	{
		if (!target || !target->IsValid () || !m_LocalDest) return nullptr;
		const auto lookup = m_LocalDest->PrepareBlindedLookup (target);
		if (!lookup.IsCurrent (*m_LocalDest)) return nullptr;
		SecureBytes secret;
		if (const auto entry = i2p::data::netdb.FindBlindingInfoBySigningKey (target->GetSigType (),
				{ target->GetPublicKey (), target->GetPublicKeyLen () }))
		{
			std::shared_ptr<const i2p::data::BlindedPublicKey> configured;
			if (!i2p::data::BuildBlindingKeyFromCache (*entry, configured, secret)
				|| !lookup.Address ().MatchesKey (*configured))
				return nullptr;
		}

		auto request = std::make_shared<BlindedQuery> ();
		{
			std::lock_guard lock (m_ResolveMutex);
			if (m_cancel_resolve.load ()) return nullptr;
			m_ResolveQuery = request;
		}
		i2p::modern::ScopeExit retire ([this] ()
			{
				std::lock_guard lock (m_ResolveMutex);
				m_ResolveQuery.reset ();
			});
		// In the absence of an explicit key, the destination still
		// checks its own scoped client authorization on receipt.
		const bool suppliedAuth = !secret.empty ();
		if (!m_LocalDest->RequestDestinationWithEncryptedLeaseSet (lookup,
				[weak = std::weak_ptr<BlindedQuery> (request)] (std::shared_ptr<i2p::data::LeaseSet> ls)
				{
					if (auto wait = weak.lock ()) wait->Finish (std::move (ls));
				}, secret.data (), secret.size (), request->waiter.get_token ()))
			return nullptr;
		secret.clear ();
		auto reply = request->Wait ();
		return AcceptBlindedReply (lookup, suppliedAuth, reply) ? reply : nullptr;
	}

	bool I2PUDPClientTunnel::AcceptBlindedReply (const LeaseSetDestination::BlindedLookup & lookup, bool suppliedAuth,
		const std::shared_ptr<const i2p::data::LeaseSet> & reply) const
	{
		// Stop, cache replacement or a destination restart can win
		// after the callback wakes the resolver.
		const auto * target = lookup.Key ();
		const auto & store = lookup.StoreHash ();
		const auto * record = dynamic_cast<const i2p::data::LeaseSet2 *> (reply.get ());
		if (!target || !m_LocalDest || m_cancel_resolve.load () || !record
			|| !record->HasEncryptedOuter () || !record->IsStoreKey (store) || record->IsExpired ()
			|| !lookup.Address ().Covers (record->GetPublishedTimestamp ())
			|| !lookup.IsCurrent (*m_LocalDest) || !m_LocalDest->BindBlindedReply (lookup, suppliedAuth) (reply)
			|| ((suppliedAuth || target->RequiresClientAuth ()) && !record->RequiresClientAuth ())
			|| (target->RequiresSecret () && !record->RequiresBlindingSecret ()))
			return false;
		const auto identity = record->GetIdentity ();
		if (!identity || identity->GetSigningKeyType () != target->GetSigType ()
			|| !identity->GetSigningPublicKeyBuffer () || identity->GetSigningPublicKeyLen () != target->GetPublicKeyLen ()
			|| !std::equal (target->GetPublicKey (), target->GetPublicKey () + target->GetPublicKeyLen (),
				identity->GetSigningPublicKeyBuffer ()))
			return false;
		return true;
	}

	void I2PUDPClientTunnel::TryResolving () noexcept
	{
		try
		{
			i2p::util::SetThreadName ("UDP Resolver");
			ResolveTarget ();
		}
		catch (...)
		{
			// A resolver failure leaves this listener without a peer.
			// Neither the configured name nor exception text belongs in logs.
			try
			{
				LogPrint (eLogError, "UDP Tunnel: Target resolution stopped");
			}
			catch (...)
			{
			}
		}
	}

	void I2PUDPClientTunnel::ResolveTarget ()
	{
		unsigned delay = 1;
		while (!m_cancel_resolve.load ())
		{
			const auto address = context.GetAddressBook ().GetTunnelAddress (m_RemoteDest);
			if (m_cancel_resolve.load ()) return;
			if (address && address->IsValid ())
			{
				const auto blinded = address->IsIdentHash () ? nullptr : ResolveBlinded (address->blindedPublicKey);
				if (address->IsIdentHash () || blinded)
				{
					std::lock_guard lock (m_SessionsMutex);
					if (m_cancel_resolve.load ()) return;
					Identity = blinded ? blinded->GetIdentHash () : address->identHash;
					m_BlindedPeer = blinded;
					isIdentity.store (true, std::memory_order_release);
					return;
				}
			}
			if (delay == 1) LogPrint (eLogWarning, "UDP Tunnel: Waiting for configured target");
			std::unique_lock lock (m_ResolveMutex);
			m_ResolveWake.wait_for (lock, std::chrono::seconds (delay), [this] { return m_cancel_resolve.load (); });
			delay = std::min (delay * 2, 30U);
		}
	}

	std::shared_ptr<I2PUDPClientTunnel::UDPConvo> I2PUDPClientTunnel::FindConversation (
		const i2p::data::IdentHash * peer, uint16_t fromPort, uint16_t toPort)
	{
		std::lock_guard lock (m_SessionsMutex);
		if (!isIdentity.load (std::memory_order_acquire) || (peer && *peer != Identity) || fromPort != RemotePort)
			return nullptr;
		auto it = m_Sessions.find (toPort);
		if (it == m_Sessions.end ()
			|| ExpiredLocked (*it->second, i2p::util::GetMonotonicMilliseconds (), I2P_UDP_SESSION_TIMEOUT))
			return nullptr;
		return it->second;
	}

	void I2PUDPClientTunnel::HandleRecvFromI2P (const i2p::data::IdentityEx & from, uint8_t protocol,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len, const i2p::util::Mapping * options)
	{
		const auto version = UDPVersion (protocol);
		const auto route = FindConversation (&from.GetIdentHash (), fromPort, toPort);
		if (!version || !route || (len && !buf)) return;
		if (version == m_DatagramVersion) route->ReceiveControl (options, version);
		if (len) Deliver (route, { buf, len }, true);
	}

	void I2PUDPClientTunnel::HandleRecvFromI2PRaw (const i2p::data::IdentHash * peer, uint8_t protocol,
		uint16_t fromPort, uint16_t toPort, const uint8_t * buf, size_t len)
	{
		if (protocol != i2p::client::PROTOCOL_TYPE_RAW || !len || !buf) return;
		if (const auto route = FindConversation (peer, fromPort, toPort))
		{
			if (peer) route->m_LastReceivedTime = i2p::util::GetMonotonicMilliseconds ();
			Deliver (route, { buf, len }, peer != nullptr);
		}
	}

	void I2PUDPClientTunnel::Deliver (
		const std::shared_ptr<UDPConvo> & conversation, std::span<const uint8_t> payload, bool bound)
	{
		// Stop drains receiver callbacks before closing the nonblocking
		// socket. The endpoint is immutable throughout the retained route.
		boost::system::error_code error;
		const auto sent = m_LocalSocket->send_to (
			boost::asio::buffer (payload.data (), payload.size ()), conversation->endpoint, 0, error);
		if (bound && !error && sent == payload.size ())
		{
			std::lock_guard lock (m_SessionsMutex);
			conversation->lastActivity = i2p::util::GetMonotonicMilliseconds ();
		}
	}

	void I2PUDPClientTunnel::SetKeepAliveInterval (uint32_t keepAliveInterval)
	{
		// Prepare before replacing authority; destroy the retired timer
		// after unlocking so its cancellation cannot invert admission.
		auto replacement
			= keepAliveInterval ? std::make_unique<boost::asio::steady_timer> (m_LocalDest->GetService ()) : nullptr;
		std::lock_guard admission (m_PeriodicAdmission->mutex);
		m_PeriodicAdmission->waits[static_cast<size_t> (UDPPeriodicSlot::Maintenance)].reset ();
		{
			std::lock_guard lock (m_SessionsMutex);
			m_KeepAliveInterval = keepAliveInterval;
		}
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
			uint64_t delay = static_cast<uint64_t> (m_KeepAliveInterval) * 1000;
			{
				std::lock_guard lock (m_SessionsMutex);
				const auto now = i2p::util::GetMonotonicMilliseconds ();
				if (m_LastSession && now >= m_LastSession->lastActivity)
				{
					// Activity between ticks shifts the next deadline.
					// A refused keepalive waits a full interval.
					const auto age = now - m_LastSession->lastActivity;
					if (age < delay) delay -= age;
				}
			}
			m_KeepAliveTimer->expires_after (std::chrono::milliseconds (delay));
			m_KeepAliveTimer->async_wait (MakePeriodicHandlerLocked (UDPPeriodicSlot::Maintenance,
				[] (I2PUDPClientTunnel & owner, const boost::system::error_code & error)
				{ owner.HandleKeepAliveTimer (error); }));
			failedWait.dismiss ();
		}
	}

	void I2PUDPClientTunnel::SendKeepAlive ()
	{
		SendKeepAliveAt (i2p::util::GetMonotonicMilliseconds ());
	}

	void I2PUDPClientTunnel::SendKeepAliveAt (uint64_t now)
	{
		if (!isIdentity || !m_Destination) return;
		std::shared_ptr<UDPConvo> route;
		{
			std::lock_guard lock (m_SessionsMutex);
			route = m_LastSession;
			if (!route || !UDPKeepAliveDue (now, route->lastActivity, m_KeepAliveInterval)
				|| ExpiredLocked (*route, now, I2P_UDP_SESSION_TIMEOUT))
				return;
		}
		// An idle probe borrows neither the pending socket read nor
		// its endpoint. It cannot create or switch conversations.
		auto session = route->GetDatagramSession ();
		if (route->SendPacket (session, { }, m_DatagramVersion, now, true, true))
		{
			m_Destination->FlushSendQueue (session);
			std::lock_guard lock (m_SessionsMutex);
			route->lastActivity = now;
		}
	}

	void I2PUDPClientTunnel::HandleKeepAliveTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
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
			ExpireStale ();
			std::shared_ptr<UDPConvo> route;
			{
				std::lock_guard lock (m_SessionsMutex);
				route = m_LastSession;
			}
			if (route)
			{
				auto session = m_Destination->FindSession (route->Identity);
				LogPrint (eLogDebug, "UDP Client: last route rtt=", route->m_RTT, "/", route->m_RTTVar, "/",
					route->m_MinRTT, "ms rto=", route->GetRTO (), "ms rate=", route->m_SendRate,
					"/s window=", route->GetMaxNumUnackedDatagrams (), " unacked=", route->m_UnackedDatagrams.size (),
					" nextSeqn=", route->m_NextSendPacketNum, " winDrops=", route->m_NumWindowDrops,
					" ackTimeouts=", route->m_NumAckTimeouts, " ackCancelError=", route->GetAckCancellationError ().value (),
					" pathDrops=", session ? session->GetNumPathDrops () : 0,
					" noPathDrops=", session ? session->GetNumDroppedNoPath () : 0);
			}
			ScheduleStatsTimer ();
		}
	}
}
}

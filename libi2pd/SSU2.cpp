/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: SSU2.
 *
 * Implements SSU2Server lifecycle, batched UDP receive and packet
 * dispatch, session/relay/peer-test bookkeeping with bounded caches,
 * introducer selection and timer-driven maintenance. Handshake and
 * data-phase packet handling live in the session classes.
 *
 */

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <mutex>
#include <random>
#include <stdexcept>
#include <cstring>
#include <openssl/crypto.h>
#include "I2PEndian.h"
#include "Log.h"
#include "Timestamp.h"
#include "RouterContext.h"
#include "Transports.h"
#include "NetDb.hpp"
#include "Config.h"
#include "util.h"
#include "Blocklist.h"
#include "SSU2.h"
#include "Modern.h"

namespace i2p
{
namespace transport
{
	SSU2Server::SSU2Server ()
		: RunnableServiceWithWork ("SSU2")
		, m_ReceiveService ("SSU2r")
		, m_SocketV4 (m_ReceiveService.GetService ())
		, m_SocketV6 (m_ReceiveService.GetService ())
		, m_AddressV4 (boost::asio::ip::address_v4 ())
		, m_AddressV6 (boost::asio::ip::address_v6 ())
		, m_TerminationTimer (GetService ())
		, m_CleanupTimer (GetService ())
		, m_ResendTimer (GetService ())
		, m_IntroducersUpdateTimer (GetService ())
		, m_IntroducersUpdateTimerV6 (GetService ())
		, m_FirewallKeepAliveTimer (GetService ())
		, m_IsPublished (true)
		, m_IsSyncClockFromPeers (true)
		, m_PendingTimeOffset (0)
		, m_PendingTimeOffsetAt (0)
		, m_Rng (i2p::util::GetRngSeed ())
		, m_Version (2)
		, m_IsThroughProxy (false)
		, m_ProxyAuthority (std::make_shared<ProxyAuthority> ())
	{
		m_ProxyAuthority->owner = this;
	}

	SSU2Server::~SSU2Server ()
	{
		StopSigning ();
		RevokeProxyAuthority ();
		if (m_Network) m_Network->Stop ();
	}

	namespace
	{
		DatagramAddress ToDatagramAddress (const boost::asio::ip::udp::endpoint & endpoint)
		{
			DatagramAddress address;
			address.port = endpoint.port ();
			address.v6 = endpoint.address ().is_v6 ();
			if (address.v6)
			{
				const auto v6 = endpoint.address ().to_v6 ();
				if (v6.scope_id () || v6.is_v4_mapped ()) address.port = 0;
				address.ip = v6.to_bytes ();
			}
			else
			{
				const auto bytes = endpoint.address ().to_v4 ().to_bytes ();
				std::copy (bytes.begin (), bytes.end (), address.ip.begin ());
			}
			return address;
		}

		boost::asio::ip::udp::endpoint FromDatagramAddress (const DatagramAddress & address)
		{
			if (address.v6) return { boost::asio::ip::address_v6 (address.ip), address.port };
			boost::asio::ip::address_v4::bytes_type bytes { };
			std::copy_n (address.ip.begin (), bytes.size (), bytes.begin ());
			return { boost::asio::ip::address_v4 (bytes), address.port };
		}

		using i2p::util::net::IsProxyUnicast;

		size_t ProxyHeaderSize (uint8_t type)
		{
			switch (type)
			{
			case SOCKS5_ATYP_IPV4: return SOCKS5_UDP_IPV4_REQUEST_HEADER_SIZE;
			case SOCKS5_ATYP_IPV6: return SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE;
			default: return 0; // No name resolution for a relay or an encapsulated peer.
			}
		}

		// Both UDP ASSOCIATE replies and UDP frames have ATYP at byte 3.
		// Only a control reply can substitute the TCP peer for a wildcard.
		std::optional<boost::asio::ip::udp::endpoint> DecodeProxyEndpoint (
			std::span<const uint8_t> header, const boost::asio::ip::address & control = { })
		{
			if (header.size () < 4 || header.size () != ProxyHeaderSize (header[3])) return std::nullopt;
			const auto port = bufbe16toh (header.data () + header.size () - 2);
			if (!port) return std::nullopt;
			boost::asio::ip::address address;
			if (header[3] == SOCKS5_ATYP_IPV4)
			{
				boost::asio::ip::address_v4::bytes_type bytes;
				std::copy_n (header.data () + 4, bytes.size (), bytes.data ());
				address = boost::asio::ip::address_v4 (bytes);
			}
			else
			{
				boost::asio::ip::address_v6::bytes_type bytes;
				std::copy_n (header.data () + 4, bytes.size (), bytes.data ());
				address = boost::asio::ip::address_v6 (bytes);
			}
			if (address.is_unspecified ()) address = control;
			if (!IsProxyUnicast (address)) return std::nullopt;
			return boost::asio::ip::udp::endpoint (address, port);
		}
	}

	void SSU2Server::Start ()
	{
		if (!IsRunning ())
		{
			// Never revive authority still referenced by an old
			// completion.
			if (!m_ProxyAuthority->owner)
			{
				m_ProxyAuthority = std::make_shared<ProxyAuthority> ();
				m_ProxyAuthority->owner = this;
			}
			if (i2p::context.DelegatesSigning ())
			{
				std::lock_guard lock (m_SigningMutex);
				m_SigningRun = std::make_shared<SigningRun> ();
				m_SigningPool = std::make_unique<boost::asio::thread_pool> (1);
			}
			i2p::config::GetOption ("ssu2.bytewindow", m_ByteWindow);
			m_IsPublished = !m_IsThroughProxy && i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
			int sessionLimit = 1024;
			i2p::config::GetOption ("ssu2.maxsessions", sessionLimit);
			m_Capacity.Configure (sessionLimit);
			i2p::config::GetOption ("nettime.frompeers", m_IsSyncClockFromPeers);
			++m_DialGeneration;
			StartIOService ();
			bool found = false;
			bool v4 = false, v6 = false;
			if (m_Network && m_IsThroughProxy) return;
			std::array<DatagramAddress, 2> local { };
			size_t count = 0;
			auto addresses = i2p::context.GetRouterInfo ().GetAddresses ();
			if (!addresses) return;
			for (const auto & address : *addresses)
			{
				if (!address) continue;
				if (address->transportStyle == i2p::data::RouterInfo::eTransportSSU2)
				{
					if (m_IsThroughProxy)
					{
						found = true;
						if (address->IsV6 ())
						{
							uint16_t mtu;
							i2p::config::GetOption ("ssu2.mtu6", mtu);
							if (!mtu || mtu > SSU2_MAX_PACKET_SIZE - SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE)
								mtu = SSU2_MAX_PACKET_SIZE - SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE;
							i2p::context.SetMTU (mtu, false);
						}
						else
						{
							uint16_t mtu;
							i2p::config::GetOption ("ssu2.mtu4", mtu);
							if (!mtu || mtu > SSU2_MAX_PACKET_SIZE - SOCKS5_UDP_IPV4_REQUEST_HEADER_SIZE)
								mtu = SSU2_MAX_PACKET_SIZE - SOCKS5_UDP_IPV4_REQUEST_HEADER_SIZE;
							i2p::context.SetMTU (mtu, true);
						}
						continue; // we don't need port for proxy
					}
					auto port = address->port;
					if (!port)
					{
						uint16_t ssu2Port;
						i2p::config::GetOption ("ssu2.port", ssu2Port);
						if (ssu2Port)
							port = ssu2Port;
						else
						{
							uint16_t p;
							i2p::config::GetOption ("port", p);
							if (p) port = p;
						}
					}
					if (port)
					{
						if (address->IsV4 ())
						{
							found = true;
							ComponentEvent (DiagnosticComponent::SSU2, eLogDebug, "SSU2: Opening IPv4 socket at Start");
							const boost::asio::ip::udp::endpoint bindAddress (
								m_AddressV4, static_cast<uint16_t> (port));
							if (m_Network)
							{
								if (count >= local.size ()) return;
								local[count++] = ToDatagramAddress (bindAddress);
							}
							else
							{
								OpenSocket (bindAddress);
								boost::asio::post (m_ReceiveService.GetService (), [this] () { Receive (m_SocketV4); });
							}
							v4 = true;
						}
						if (address->IsV6 ())
						{
							found = true;
							ComponentEvent (DiagnosticComponent::SSU2, eLogDebug, "SSU2: Opening IPv6 socket at Start");
							const boost::asio::ip::udp::endpoint bindAddress (
								m_AddressV6, static_cast<uint16_t> (port));
							if (m_Network)
							{
								if (count >= local.size ()) return;
								local[count++] = ToDatagramAddress (bindAddress);
							}
							else
							{
								OpenSocket (bindAddress);
								boost::asio::post (m_ReceiveService.GetService (), [this] () { Receive (m_SocketV6); });
							}
							v6 = true;
						}
					}
					else
						LogPrint (eLogCritical, "SSU2: Can't start server because port not specified");
				}
			}
			if (found && m_Network)
			{
				// Reuse the per-run receive gate. Stop revokes it
				// before joining the pump, outside the gate lock.
				auto receive = [weak = std::weak_ptr<ProxyAuthority> (m_ProxyAuthority)] (
								   const DatagramAddress & source, DatagramTransport::Bytes bytes)
				{
					auto authority = weak.lock ();
					if (!authority || bytes.size () < 32 || bytes.size () > SSU2_MAX_PACKET_SIZE) return;
					std::lock_guard admission (authority->mutex);
					auto owner = authority->owner;
					if (!owner) return;
					ReceiveHandler::PacketOwner packet (owner->m_PacketsPool.AcquireMt ());
					std::memcpy (packet->buf, bytes.data (), bytes.size ());
					packet->len = bytes.size ();
					packet->from = FromDatagramAddress (source);
					transports.UpdateReceivedBytes (bytes.size ());
					owner->InsertToReceivedPacketsQueue (std::move (packet));
				};
				if (!m_Network->Start ({ local.data (), count }, std::move (receive),
						[] (size_t size) { transports.UpdateSentBytes (size); }))
					return;
			}
			else if (found)
			{
				if (m_IsThroughProxy) ConnectToProxy ();
				m_ReceiveService.Start ();
			}
			// Start and Stop are serialized by the server owner. Finish
			// installing waits on the service thread before Start returns.
			boost::asio::post (GetService (), boost::asio::use_future ([this, v4, v6] () { StartTimers (v4, v6); }))
				.get ();
		}
	}

	bool SSU2Server::IsForcedFirewalled (bool v4) const
	{
		return i2p::context.IsForcedFirewalled (v4);
	}

	bool SSU2Server::QueueSignature (
		i2p::data::SSU2SignatureInput input, std::function<void (std::span<const uint8_t>)> complete)
	{
		if (!complete) return false;
		const auto identity = i2p::context.GetIdentity ();
		if (!identity) return false;
		const auto signatureLen = identity->GetSignatureLen ();
		if (!signatureLen) return false;
		if (!i2p::context.DelegatesSigning ())
		{
			std::vector<uint8_t> signature (signatureLen);
			if (!i2p::context.SignSSU2 (input, signature)) return false;
			complete (signature);
			return true;
		}
		// Delegated signing uses a one-thread pool per run: up to 16
		// tickets may wait and each must finish within 2 seconds. The
		// ticket keeps the run alive and is checked before signing and
		// again before posting completion to the SSU2 service executor.
		std::lock_guard lock (m_SigningMutex);
		if (!m_SigningPool || !m_SigningRun || m_SigningRun->pending.load () >= 16) return false;
		struct Ticket
		{
			explicit Ticket (std::shared_ptr<SigningRun> owner)
				: run (std::move (owner))
			{
				++run->pending;
			}
			~Ticket () { --run->pending; }
			std::shared_ptr<SigningRun> run;
			std::chrono::steady_clock::time_point deadline
				= std::chrono::steady_clock::now () + std::chrono::seconds (2);
			bool Live () const { return run->live.load () && std::chrono::steady_clock::now () < deadline; }
		};
		// Stop joins the pool before the borrowed executor retires.
		auto ticket = std::make_shared<Ticket> (m_SigningRun);
		boost::asio::post (*m_SigningPool,
			[ticket, executor = GetService ().get_executor (), input, complete = std::move (complete),
				signatureLen] () mutable
			{
				try
				{
					// SignSSU2 requires a span equal to the identity
					// signature length, not a fixed 64-byte Ed25519
					// assumption. Allocate that exact extent so other
					// router signing suites complete instead of failing
					// closed without a callback.
					std::vector<uint8_t> signature (signatureLen);
					if (!ticket->Live () || !i2p::context.SignSSU2 (input, signature) || !ticket->Live ()) return;
					boost::asio::post (executor,
						[ticket, signature = std::move (signature), complete = std::move (complete)] () mutable
						{
							if (ticket->Live () && signature.size () > 0) complete (signature);
						});
				}
				catch (...)
				{
					LogPrint (eLogWarning, "SSU2: Control signature unavailable");
				}
			});
		return true;
	}

	void SSU2Server::StopSigning ()
	{
		std::unique_ptr<boost::asio::thread_pool> pool;
		{
			std::lock_guard lock (m_SigningMutex);
			if (m_SigningRun) m_SigningRun->live.store (false);
			m_SigningRun.reset ();
			pool = std::move (m_SigningPool);
		}
		if (pool)
		{
			pool->stop ();
			pool->join ();
		}
	}

	void SSU2Server::Stop ()
	{
		++m_DialGeneration;
		StopSigning ();
		auto retireSessions = [this] (bool notify)
		{
			// Terminate removes its own indexes and drops queued messages.
			// Keep the owner alive and hold no registry lock across it.
			while (!m_Sessions.empty ())
			{
				const auto id = m_Sessions.begin ()->first;
				auto session = m_Sessions.begin ()->second;
				if (notify && session->IsEstablished ())
				{
					try
					{
						session->RequestTermination (eSSU2TerminationReasonRouterShutdown);
					}
					catch (const std::exception &)
					{
						LogPrint (eLogWarning, "SSU2: Unable to send shutdown notification");
					}
				}
				session->Terminate ();
				RemoveSession (id, session);
			}
			m_LastSession.reset ();
			decltype (m_PendingOutgoingSessions) pending;
			{
				std::lock_guard lock (m_PendingOutgoingSessionsMutex);
				pending.swap (m_PendingOutgoingSessions);
			}
			for (auto & entry : pending) entry.second->Terminate ();
			while (!m_WaitingForIntroduction.empty ())
			{
				auto target = m_WaitingForIntroduction.extract (m_WaitingForIntroduction.begin ());
				target.value ()->Terminate ();
			}
		};
		if (IsRunning ())
		{
			// Stop() is normally called from the transports thread while the
			// SSU2 service thread is still running. Shut the sessions down on
			// that thread and wait for it, otherwise RequestTermination()/Done()
			// race with the session map and the per-session send state.
			try
			{
				boost::asio::post (GetService (),
					boost::asio::use_future (
						[this, retireSessions] ()
						{
							StopTimers ();
							retireSessions (true);
						}))
					.get ();
			}
			catch (const std::exception & ex)
			{
				LogPrint (eLogError, "SSU2: Session shutdown error: ", ex.what ());
			}
		}
		// The last session ACK needs the association, including its TCP
		// control connection. Revoke it after the session shutdown barrier.
		RevokeProxyAuthority ();
		if (m_Network) m_Network->Stop ();
		m_ReceiveService.Stop ();
		// Join both service threads before closing direct sockets. A timer or
		// send handler that is still running must not use the sockets while
		// they are being closed from this thread.
		StopIOService ();

		// Receiving may have added a session between the posted shutdown and
		// the service stop; no service thread is running now.
		if (m_TimerRun) StopTimers ();
		retireSessions (false);
		m_IncomingTokens.clear ();
		m_OutgoingTokens.clear ();
		AdjustTimeOffset (0, nullptr);
		m_Closing.clear ();
		m_LastCloseSweep = 0;
		m_FirewallKeepAliveRunCount = 0;
		m_FirewallKeepAliveCursor = 0;

		CloseSocket (m_SocketV4);
		CloseSocket (m_SocketV6);

		{
			std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
			m_SessionsByRouterHash.clear ();
		}
		{
			std::lock_guard<std::mutex> l (m_ConnectedRecentlyMutex);
			m_ConnectedRecently.clear ();
		}
		m_Relays.clear ();
		m_PeerTests.clear ();
		m_Introducers.clear ();
		m_IntroducersV6.clear ();
		m_RequestedPeerTests.clear ();
		{
			std::lock_guard<std::mutex> l (m_PeerTestRateMutex);
			m_PeerTestRate.clear ();
		}

		m_PacketsPool.ReleaseMt (m_ReceivedPacketsQueue);
		m_ReceivedPacketsQueue.clear ();
	}

	void SSU2Server::SetLocalAddress (const boost::asio::ip::address & localAddress)
	{
		if (localAddress.is_unspecified ()) return;
		if (localAddress.is_v4 ())
		{
			m_AddressV4 = localAddress;
			uint16_t configured = 0;
			i2p::config::GetOption ("ssu2.mtu4", configured);
			int mtu = configured;
			if (!mtu) mtu = i2p::util::net::GetMTU (localAddress);
			i2p::context.SetMTU (ClampSSU2LocalMTU (mtu, false), true);
		}
		else if (localAddress.is_v6 ())
		{
			m_AddressV6 = localAddress;
			uint16_t configured = 0;
			i2p::config::GetOption ("ssu2.mtu6", configured);
			int mtu = configured;
			int discoveredCeiling = 0;
			if (!mtu)
			{
				discoveredCeiling = i2p::util::net::GetMaxMTU (localAddress.to_v6 ());
				mtu = i2p::util::net::GetMTU (localAddress);
			}
			// Clamp the published IPv6 MTU to the SSU2 IPv6 ceiling: IPv6 plus
			// UDP headers leave no room above 1488 inside a 1500-byte path MTU
			// (Java PeerState2.MAX_IPV6_MTU). The 1280 floor still applies.
			i2p::context.SetMTU (ClampSSU2LocalMTU (mtu, true, discoveredCeiling), false);
		}
	}

	bool SSU2Server::IsSupported (const boost::asio::ip::address & addr) const
	{
		std::lock_guard socketLock (m_SocketMutex);
		if (m_Network) return m_Network->Port (addr.is_v6 ()) != 0;
		if (m_IsThroughProxy) return m_ProxyRelayEndpoint != nullptr;
		if (addr.is_v4 ())
		{
			if (m_SocketV4.is_open ()) return true;
		}
		else if (addr.is_v6 ())
		{
			if (m_SocketV6.is_open ()) return true;
		}
		return false;
	}

	uint16_t SSU2Server::GetPort (bool v4) const
	{
		if (m_Network) return m_Network->Port (!v4);
		std::lock_guard socketLock (m_SocketMutex);
		if (m_IsThroughProxy)
		{
			if (!m_ProxyRelayEndpoint) return 0;
			v4 = m_ProxyRelayEndpoint->address ().is_v4 ();
		}
		boost::system::error_code ec;
		const auto ep = v4 ? m_SocketV4.local_endpoint (ec) : m_SocketV6.local_endpoint (ec);
		if (ec) return 0;
		return ep.port ();
	}

	bool SSU2Server::IsConnectedRecently (const boost::asio::ip::udp::endpoint & ep, bool max)
	{
		if (!ep.port () || ep.address ().is_unspecified ()) return false;
		std::lock_guard<std::mutex> l (m_ConnectedRecentlyMutex);
		auto it = m_ConnectedRecently.find (ep);
		if (it != m_ConnectedRecently.end ())
		{
			if (i2p::util::GetSecondsSinceEpoch ()
				<= it->second + (max ? SSU2_MAX_HOLE_PUNCH_EXPIRATION : SSU2_MIN_HOLE_PUNCH_EXPIRATION))
				return true;
			else if (max)
				m_ConnectedRecently.erase (it);
		}
		return false;
	}

	void SSU2Server::AddConnectedRecently (const boost::asio::ip::udp::endpoint & ep, uint64_t ts)
	{
		if (!ep.port () || ep.address ().is_unspecified ()
			|| i2p::util::GetSecondsSinceEpoch () > ts + SSU2_MAX_HOLE_PUNCH_EXPIRATION)
			return;
		std::lock_guard<std::mutex> l (m_ConnectedRecentlyMutex);
		auto it = m_ConnectedRecently.find (ep);
		if (it != m_ConnectedRecently.end ())
		{
			if (ts > it->second) it->second = ts; // renew timestamp of existing endpoint
			return;
		}
		if (m_ConnectedRecently.size () >= SSU2_MAX_CONNECTED_RECENTLY)
		{
			// Drop expired entries first; live sessions keep their endpoint.
			auto now = i2p::util::GetSecondsSinceEpoch ();
			for (auto i = m_ConnectedRecently.begin (); i != m_ConnectedRecently.end ();)
			{
				if (now > i->second + SSU2_MAX_HOLE_PUNCH_EXPIRATION)
					i = m_ConnectedRecently.erase (i);
				else
					++i;
			}
			if (m_ConnectedRecently.size () >= SSU2_MAX_CONNECTED_RECENTLY && !m_ConnectedRecently.empty ())
				m_ConnectedRecently.erase (m_ConnectedRecently.begin ());
		}
		m_ConnectedRecently.emplace (ep, ts);
	}

	void SSU2Server::AdjustTimeOffset (int64_t offset, std::shared_ptr<const i2p::data::IdentityEx> from)
	{
		// Requires a pending report from a different router identity
		// that agrees within SSU2_CLOCK_SKEW; only their average is
		// offered to the router clock, which applies its own live
		// bounds. A same-router report replaces the single pending
		// observation without adjusting the clock. A zero offset clears
		// the pending observation.
		if (!offset)
		{
			m_PendingTimeOffset = 0; // reset
			m_PendingTimeOffsetFrom = nullptr;
			m_PendingTimeOffsetAt = 0;
			return;
		}
		if (!from)
		{
			// An unauthenticated/missing identity cannot corroborate
			// another router's observation and must not poison the
			// pending slot.
			LogPrint (eLogWarning, "SSU2: Clock offset without peer identity ignored");
			return;
		}
		const auto now = i2p::util::GetMonotonicMilliseconds ();
		if (m_PendingTimeOffset)
		{
			if (!m_PendingTimeOffsetFrom || !m_PendingTimeOffsetAt || now < m_PendingTimeOffsetAt
				|| now - m_PendingTimeOffsetAt > SSU2_TIME_OFFSET_PENDING_TIMEOUT)
			{
				LogPrint (eLogDebug, "SSU2: Expired pending clock offset discarded");
				m_PendingTimeOffset = 0;
				m_PendingTimeOffsetFrom = nullptr;
				m_PendingTimeOffsetAt = 0;
			}
			else if (m_PendingTimeOffsetFrom->GetIdentHash () != from->GetIdentHash ())
			{
				if (std::abs (m_PendingTimeOffset - offset) < SSU2_CLOCK_SKEW)
				{
					offset = (m_PendingTimeOffset + offset) / 2; // average
					if (i2p::util::ObservePeerOffset (offset))
						LogPrint (eLogWarning, "SSU2: Clock correction scheduled");
					else
						LogPrint (eLogWarning, "SSU2: Clock correction outside live limit");
				}
				else
					LogPrint (eLogWarning, "SSU2: Time offsets are too different. Clock not adjusted");
				m_PendingTimeOffset = 0;
				m_PendingTimeOffsetFrom = nullptr;
				m_PendingTimeOffsetAt = 0;
				return;
			}
			else
				LogPrint (eLogWarning, "SSU2: Time offsets from same router. Clock not adjusted");
		}
		m_PendingTimeOffset = offset;
		m_PendingTimeOffsetFrom = std::move (from);
		m_PendingTimeOffsetAt = now;
	}

	boost::asio::ip::udp::socket & SSU2Server::OpenSocket (const boost::asio::ip::udp::endpoint & localEndpoint)
	{
		auto & socket = localEndpoint.address ().is_v6 () ? m_SocketV6 : m_SocketV4;
		uint64_t bufferSize = i2p::context.GetBandwidthLimit () * 1024 / 5;
		bufferSize = std::clamp (bufferSize, SSU2_SOCKET_MIN_BUFFER_SIZE, SSU2_SOCKET_MAX_BUFFER_SIZE);
		const int requested = static_cast<int> (bufferSize);
		boost::asio::socket_base::receive_buffer_size received;
		boost::asio::socket_base::send_buffer_size sent;
		std::string bindError;
		bool bound = false;
		boost::asio::ip::udp::endpoint actualEndpoint;
		boost::system::error_code endpointError;
		try
		{
			// Reopen and bind form one transaction against synchronous sends.
			// Logging happens after unlock so sinks cannot reenter this lock.
			std::lock_guard socketLock (m_SocketMutex);
			if (socket.is_open ()) socket.close ();
			socket.open (localEndpoint.protocol ());
			if (localEndpoint.address ().is_v6 ()) socket.set_option (boost::asio::ip::v6_only (true));
			socket.set_option (boost::asio::socket_base::receive_buffer_size (requested));
			socket.set_option (boost::asio::socket_base::send_buffer_size (requested));
			socket.get_option (received);
			socket.get_option (sent);
			socket.non_blocking (true);
			try
			{
				socket.bind (localEndpoint);
				bound = true;
			}
			catch (const std::exception & error)
			{
				bindError = error.what ();
				actualEndpoint = socket.local_endpoint (endpointError);
			}
		}
		catch (const std::exception & error)
		{
			LogPrint (eLogCritical, "SSU2: Failed to open socket on ", localEndpoint.address (), ": ", error.what ());
			ThrowFatal ("Unable to start SSU2 transport on ", localEndpoint.address (), ": ", error.what ());
			return socket;
		}
		const auto bufferLogLevel
			= received.value () == requested && sent.value () == requested ? eLogInfo : eLogWarning;
		LogPrint (
			bufferLogLevel, "SSU2: Socket receive buffer size: requested = ", requested, ", got = ", received.value ());
		LogPrint (bufferLogLevel, "SSU2: Socket send buffer size: requested = ", requested, ", got = ", sent.value ());
		if (bound)
			LogPrint (eLogInfo, "SSU2: Start listening on ", localEndpoint);
		else if (endpointError)
			LogPrint (eLogWarning, "SSU2: Failed to bind to ", localEndpoint, ": ", bindError);
		else
			LogPrint (eLogWarning, "SSU2: Failed to bind to ", localEndpoint, ": ", bindError, ". Actual endpoint is ",
				actualEndpoint);
		// A failed bind remains usable for firewalled outgoing traffic.
		return socket;
	}

	void SSU2Server::CloseSocket (boost::asio::ip::udp::socket & socket)
	{
		std::lock_guard socketLock (m_SocketMutex);
		boost::system::error_code ignored;
		socket.close (ignored);
	}

	boost::asio::ip::udp::socket & SSU2Server::ProxySocket (const ProxyRelay & relay)
	{
		return relay->address ().is_v6 () ? m_SocketV6 : m_SocketV4;
	}

	bool SSU2Server::OpenProxySocket (const ProxyRelay & relay)
	{
		if (!relay || !relay->port () || !IsProxyUnicast (relay->address ())) return false;
		std::lock_guard socketLock (m_SocketMutex);
		if (m_ProxyRelayEndpoint) return false;
		auto & socket = ProxySocket (relay);
		boost::system::error_code error;
		socket.open (relay->protocol (), error);
		if (error) return false;
		if (relay->address ().is_v6 ()) socket.set_option (boost::asio::ip::v6_only (true), error);
		if (!error) socket.non_blocking (true, error);
		// On Windows a receive cannot precede the first bind or send.
		if (!error) socket.bind (boost::asio::ip::udp::endpoint (relay->protocol (), 0), error);
		if (error)
		{
			boost::system::error_code ignored;
			socket.close (ignored);
			return false;
		}
		m_ProxyRelayEndpoint = relay;
		return true;
	}

	void SSU2Server::CloseProxySocket ()
	{
		std::lock_guard socketLock (m_SocketMutex);
		if (!m_ProxyRelayEndpoint) return;
		boost::system::error_code ignored;
		ProxySocket (m_ProxyRelayEndpoint).close (ignored);
		m_ProxyRelayEndpoint.reset ();
	}

	bool SSU2Server::IsCurrentProxyRelay (const ProxyRelay & relay) const
	{
		std::lock_guard socketLock (m_SocketMutex);
		return relay && relay == m_ProxyRelayEndpoint;
	}

	void SSU2Server::ReceiveHandler::operator() (const boost::system::error_code & error, size_t size)
	{
		if (!packet) return;
		// The completion path returns the packet to the live owner's pool.
		// Execution still borrows server/socket lifecycle authority; only
		// undelivered-handler destruction is independent of those owners.
		owner->HandleReceivedFrom (error, size, std::move (packet), *socket);
	}

	SSU2Server::ReceiveHandler SSU2Server::MakeReceiveHandler (boost::asio::ip::udp::socket & socket)
	{
		return { this, ReceiveHandler::PacketOwner (m_PacketsPool.AcquireMt ()), &socket };
	}

	void SSU2Server::Receive (boost::asio::ip::udp::socket & socket, const ProxyRelay & relay)
	{
		auto handler = MakeReceiveHandler (socket);
		std::lock_guard socketLock (m_SocketMutex);
		if (!socket.is_open ()) return;
		if (relay != m_ProxyRelayEndpoint || (m_IsThroughProxy && !relay)) return;
		handler.packet->relay = relay;
		// Bind views before moving ownership into Asio. Closed admission or
		// initiation failure destroys the packet without borrowing the pool.
		auto buffer = boost::asio::buffer (handler.packet->buf, SSU2_MAX_PACKET_SIZE);
		if (relay) buffer = boost::asio::buffer (handler.packet->buf);
		auto & endpoint = handler.packet->from;
		socket.async_receive_from (buffer, endpoint, std::move (handler));
	}

	void SSU2Server::HandleReceivedFrom (const boost::system::error_code & ecode, size_t bytes_transferred,
		ReceiveHandler::PacketOwner packet, boost::asio::ip::udp::socket & socket)
	{
		// A completion queued before close can arrive after this same
		// socket has been reused, even with an identical relay address.
		const auto relay = packet->relay;
		if (relay ? !IsCurrentProxyRelay (relay) : m_IsThroughProxy) return;
		if (relay && ecode == boost::asio::error::message_size)
		{
			// Some systems report truncation as an error. An oversized
			// datagram cannot force a new TCP association.
			m_PacketsPool.ReleaseMt (packet.release ());
			Receive (socket, relay);
			return;
		}
		// Runs on the receive service (m_ReceiveService), never on the SSU2
		// service. Check the size and relay source before handing packets
		// to the bounded queue, which the SSU2 service drains in
		// ProcessNextPacket(). available() is used to coalesce a burst into
		// one batch, capped at SSU2_MAX_NUM_PACKETS_PER_BATCH so one busy
		// socket cannot monopolise the thread. ICMP-induced errors are
		// treated as continue-reading, not as a reason to tear down the
		// socket.
		if (!ecode || ecode == boost::asio::error::connection_refused || ecode == boost::asio::error::connection_reset
			|| ecode == boost::asio::error::network_reset || ecode == boost::asio::error::network_unreachable
			|| ecode == boost::asio::error::host_unreachable
#ifdef _WIN32 // windows can throw WinAPI error, which is not handled by ASIO
			|| ecode.value () == boost::winapi::ERROR_CONNECTION_REFUSED_
			|| ecode.value () == boost::winapi::WSAENETRESET_ // 10052
			|| ecode.value () == boost::winapi::ERROR_NETWORK_UNREACHABLE_
			|| ecode.value () == boost::winapi::ERROR_HOST_UNREACHABLE_
#endif
		)
		// just try continue reading when received ICMP response otherwise
		// socket can crash, but better to find out which host were sent it
		// and mark that router as unreachable
		{
			i2p::transport::transports.UpdateReceivedBytes (bytes_transferred);
			if (bytes_transferred < SSU2_MIN_RECEIVED_PACKET_SIZE || bytes_transferred > SSU2_MAX_PACKET_SIZE
				|| (relay && (ecode || packet->from != *relay)))
			{
				m_PacketsPool.ReleaseMt (packet.release ());
				Receive (socket, relay);
				return;
			}
			packet->len = bytes_transferred;

			boost::system::error_code ec;
			size_t moreBytes;
			{
				std::lock_guard socketLock (m_SocketMutex);
				if (relay != m_ProxyRelayEndpoint) return;
				moreBytes = socket.available (ec);
			}
			if (!ec && moreBytes)
			{
				ReceiveBatch batch;
				AppendReceivedPacket (batch, packet);
				// Count discarded datagrams too, including other senders.
				for (size_t count = 1; moreBytes && count < SSU2_MAX_NUM_PACKETS_PER_BATCH; ++count)
				{
					packet.reset (m_PacketsPool.AcquireMt ());
					packet->relay = relay;
					{
						std::lock_guard socketLock (m_SocketMutex);
						if (relay != m_ProxyRelayEndpoint) return;
						const auto capacity = relay ? sizeof (packet->buf) : SSU2_MAX_PACKET_SIZE;
						packet->len = socket.receive_from (
							boost::asio::buffer (packet->buf, capacity), packet->from, 0, ec);
					}
					if (!ec)
					{
						i2p::transport::transports.UpdateReceivedBytes (packet->len);
						if (packet->len >= SSU2_MIN_RECEIVED_PACKET_SIZE && packet->len <= SSU2_MAX_PACKET_SIZE
							&& (!relay || packet->from == *relay))
							AppendReceivedPacket (batch, packet);
						else
							m_PacketsPool.ReleaseMt (packet.release ());
						{
							std::lock_guard socketLock (m_SocketMutex);
							if (relay != m_ProxyRelayEndpoint) return;
							moreBytes = socket.available (ec);
						}
						if (ec) break;
					}
					else
					{
						if (!relay || ec != boost::asio::error::message_size)
							LogPrint (eLogError, "SSU2: receive_from error: code ", ec.value (), ": ", ec.message ());
						m_PacketsPool.ReleaseMt (packet.release ());
						break;
					}
				}
				InsertToReceivedPacketsQueue (batch);
			}
			else
				InsertToReceivedPacketsQueue (std::move (packet));
			Receive (socket, relay);
		}
		else
		{
			m_PacketsPool.ReleaseMt (packet.release ());
			if (ecode != boost::asio::error::operation_aborted)
			{
				LogPrint (eLogError, "SSU2: Receive error: code ", ecode.value (), ": ", ecode.message ());
				if (m_IsThroughProxy)
				{
					std::lock_guard admission (m_ProxyAuthority->mutex);
					if (m_ProxyAuthority->owner && m_ProxyAuthority->current && IsCurrentProxyRelay (relay))
						ReconnectToProxy (m_ProxyAuthority->current);
				}
				else
				{
					boost::system::error_code lec;
					boost::asio::ip::udp::endpoint ep;
					{
						std::lock_guard socketLock (m_SocketMutex);
						ep = socket.local_endpoint (lec);
					}
					if (lec)
					{
						LogPrint (eLogError, "SSU2: Can't determine local endpoint: ", lec.message ());
						return;
					}
					LogPrint (eLogCritical, "SSU2: Reopening socket in HandleReceivedFrom: code ", ecode.value (), ": ",
						ecode.message ());
					OpenSocket (ep);
					Receive (socket);
				}
			}
		}
	}

	void SSU2Server::HandleReceivedPackets (std::list<Packet *> && packets)
	{
		if (packets.empty ()) return;
		// A parser or allocation failure must not leak the batch. Release
		// every borrowed Packet back to the pool on scope exit, including
		// exceptions.
		auto releasePackets = [this] (std::list<Packet *> * batch)
		{
			if (!batch) return;
			m_PacketsPool.ReleaseMt (*batch);
			batch->clear ();
		};
		std::unique_ptr<std::list<Packet *>, decltype (releasePackets)> guard (&packets, releasePackets);

		const auto processPacket = [this] (uint8_t * data, size_t len, const boost::asio::ip::udp::endpoint & from)
		{
			try
			{
				ProcessNextPacket (data, len, from);
			}
			catch (const std::exception &)
			{
				// A provider failure or malformed packet in one handler must
				// not abort the remaining batch. The packet fails closed.
				LogPrint (eLogError, "SSU2: Packet handling failed");
			}
			catch (...)
			{
				LogPrint (eLogError, "SSU2: Packet handling failed");
			}
		};
		if (m_IsThroughProxy)
		{
			for (auto packet : packets)
				if (const auto datagram = DecodeProxyDatagram (*packet))
					processPacket (datagram->payload.data (), datagram->payload.size (), datagram->source);
		}
		else
			for (auto it : packets) processPacket (it->buf, it->len, it->from);
		guard.reset (); // release before FlushData, matching the previous order
		// Re-check after processing: the last packet may have terminated the
		// session, and FlushData must not emit from a terminated session.
		try
		{
			if (m_LastSession && m_LastSession->GetState () != eSSU2SessionStateTerminated)
				m_LastSession->FlushData ();
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "SSU2: Session flush failed");
		}
		catch (...)
		{
			LogPrint (eLogError, "SSU2: Session flush failed");
		}
	}

	void SSU2Server::AppendReceivedPacket (ReceiveBatch & batch, ReceiveHandler::PacketOwner & packet)
	{
		if (m_ReceiveCheckpointForTesting) m_ReceiveCheckpointForTesting (ReceiveCheckpoint::BatchNode);
		batch.packets.push_back (packet.get ());
		packet.release (); // The new list node now owns this allocation.
	}

	void SSU2Server::InsertToReceivedPacketsQueue (ReceiveHandler::PacketOwner packet)
	{
		if (!packet) return;
		ReceiveBatch batch;
		AppendReceivedPacket (batch, packet);
		InsertToReceivedPacketsQueue (batch);
	}

	void SSU2Server::InsertToReceivedPacketsQueue (ReceiveBatch & batch)
	{
		if (batch.packets.empty ()) return;
		{
			std::lock_guard queueLock (m_ReceivedPacketsQueueMutex);
			const size_t used = m_ReceivedPacketsQueue.size ();
			const size_t available = used < SSU2_MAX_RECEIVED_QUEUE_SIZE ? SSU2_MAX_RECEIVED_QUEUE_SIZE - used : 0;
			const size_t admitted = std::min (available, batch.packets.size ());
			if (admitted)
			{
				if (!used)
				{
					// Posting may allocate. Do it before publication while the
					// consumer still waits on this same queue mutex. A failed
					// post leaves every packet in the caller's owning batch.
					if (m_ReceiveCheckpointForTesting) m_ReceiveCheckpointForTesting (ReceiveCheckpoint::QueueWake);
					boost::asio::post (GetService (), [this] () { HandleReceivedPacketsQueue (); });
				}
				auto end = batch.packets.begin ();
				for (size_t i = 0; i < admitted; ++i) ++end;
				m_ReceivedPacketsQueue.splice (
					m_ReceivedPacketsQueue.end (), batch.packets, batch.packets.begin (), end);
			}
		}
		// Overflow stays owned by the caller, including diagnostic failure.
		if (!batch.packets.empty ())
			LogPrint (eLogError, "SSU2: Receive queue at capacity; dropping ", batch.packets.size (), " packets");
	}

	void SSU2Server::HandleReceivedPacketsQueue ()
	{
		std::list<Packet *> receivedPackets;
		{
			std::lock_guard<std::mutex> l (m_ReceivedPacketsQueueMutex);
			m_ReceivedPacketsQueue.swap (receivedPackets);
		}
		HandleReceivedPackets (std::move (receivedPackets));
	}

	bool SSU2Server::AddSession (std::shared_ptr<SSU2Session> session)
	{
		if (!session || session->IsTerminated ()) return false;
		const auto connID = session->GetConnID ();
		auto existing = m_Sessions.find (connID);
		if (existing != m_Sessions.end ())
		{
			// A HolePunch session is registered before the following
			// SessionRequest promotes it into the same connection ID.
			// Re-admission of the same owner is idempotent; a different
			// session with the same connection ID is still rejected.
			if (existing->second != session) return false;
			m_Closing.erase (connID);
			return true;
		}
		if (!m_Capacity.Admit (session->m_CapacitySlot, session->IsOutgoing ())) return false;
		if (!m_Sessions.emplace (connID, session).second) return false;
		m_WaitingForIntroduction.erase (session);
		m_Closing.erase (connID);
		// Record a pending dial only if no other session owns the
		// identity. A successful handshake can replace that owner.
		if (session->GetState () != eSSU2SessionStatePeerTest) AddSessionByRouterHash (session);
		return true;
	}

	void SSU2Server::RemoveSession (uint64_t connID, const std::shared_ptr<SSU2Session> & owner)
	{
		auto it = m_Sessions.find (connID);
		if (it != m_Sessions.end () && (!owner || it->second == owner))
		{
			if (it->second->GetState () != eSSU2SessionStatePeerTest)
			{
				auto ident = it->second->GetRemoteIdentity ();
				if (ident)
				{
					std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
					auto it1 = m_SessionsByRouterHash.find (ident->GetIdentHash ());
					if (it1 != m_SessionsByRouterHash.end () && it->second == it1->second.lock ())
						m_SessionsByRouterHash.erase (it1);
				}
			}
			if (m_LastSession == it->second) m_LastSession = nullptr;
			m_Sessions.erase (it);
		}
	}

	void SSU2Server::RequestRemoveSession (uint64_t connID, const std::shared_ptr<SSU2Session> & owner)
	{
		const bool hasOwner = static_cast<bool> (owner);
		std::weak_ptr<SSU2Session> expected = owner;
		boost::asio::post (GetService (),
			[connID, this, expected, hasOwner] ()
			{
				if (!hasOwner)
				{
					RemoveSession (connID);
					return;
				}
				auto session = expected.lock ();
				if (session) RemoveSession (connID, session);
			});
	}

	void SSU2Server::AddSessionByRouterHash (std::shared_ptr<SSU2Session> session)
	{
		// One published session per router identity. A replacement must not
		// silently drop work that the old session still holds, so its unsent
		// messages are moved to the new session before the old one is
		// terminated through the service queue (terminating inline would
		// re-enter the session maps from the caller's context). PeerTest
		// sessions never reach this map.
		if (session && !session->IsTerminated ())
		{
			auto owner = m_Sessions.find (session->GetConnID ());
			if (owner == m_Sessions.end () || owner->second != session) return;
			auto ident = session->GetRemoteIdentity ();
			if (ident)
			{
				std::shared_ptr<SSU2Session> oldSession;
				{
					std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
					auto ret = m_SessionsByRouterHash.emplace (ident->GetIdentHash (), session);
					if (!ret.second)
					{
						oldSession = ret.first->second.lock ();
						if (oldSession == session) return;
						if (oldSession && !oldSession->IsTerminated () && !session->IsEstablished ()) return;
						ret.first->second = session;
					}
				}
				if (oldSession && oldSession != session)
				{
					// session already exists
					LogPrint (eLogWarning, "SSU2: Session to ", ident->GetIdentHash ().ToBase64 (), " already exists");
					// move unsent msgs to new session
					oldSession->MoveSendQueue (session);
					// terminate existing
					boost::asio::post (GetService (),
						std::bind (
							&SSU2Session::RequestTermination, oldSession, eSSU2TerminationReasonReplacedByNewSession));
				}
			}
		}
	}

	bool SSU2Server::AddPendingOutgoingSession (std::shared_ptr<SSU2Session> session)
	{
		if (!session || session->IsTerminated ()) return false;
		std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
		if (m_PendingOutgoingSessions.contains (session->GetRemoteEndpoint ())
			|| !m_Capacity.Admit (session->m_CapacitySlot, true))
			return false;
		if (!m_PendingOutgoingSessions.emplace (session->GetRemoteEndpoint (), session).second) return false;
		m_Closing.erase (session->GetConnID ());
		return true;
	}

	std::shared_ptr<SSU2Session> SSU2Server::FindSession (const i2p::data::IdentHash & ident)
	{
		std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
		auto it = m_SessionsByRouterHash.find (ident);
		if (it != m_SessionsByRouterHash.end ())
		{
			if (!it->second.expired ())
			{
				auto s = it->second.lock ();
				if (s && s->GetState () != eSSU2SessionStateTerminated) return s;
			}
			m_SessionsByRouterHash.erase (it);
		}
		return nullptr;
	}

	std::shared_ptr<SSU2Session> SSU2Server::FindPendingOutgoingSession (
		const boost::asio::ip::udp::endpoint & ep) const
	{
		std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
		auto it = m_PendingOutgoingSessions.find (ep);
		if (it != m_PendingOutgoingSessions.end ()) return it->second;
		return nullptr;
	}

	void SSU2Server::RemovePendingOutgoingSession (
		const boost::asio::ip::udp::endpoint & ep, const std::shared_ptr<SSU2Session> & owner)
	{
		std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
		auto it = m_PendingOutgoingSessions.find (ep);
		if (it != m_PendingOutgoingSessions.end () && (!owner || it->second == owner))
			m_PendingOutgoingSessions.erase (it);
	}

	std::shared_ptr<SSU2Session> SSU2Server::GetRandomPeerTestSession (
		i2p::data::RouterInfo::CompatibleTransports remoteTransports, const i2p::data::IdentHash & excluded)
	{
		if (m_Sessions.empty ()) return nullptr;
		// Charlie must not be banned or operator-blocked: the peer test would
		// forward Alice's signed data to an excluded router.
		auto isEligible = [&] (const std::shared_ptr<SSU2Session> & session) -> bool
		{
			if (!session->IsEstablished () || !(session->GetRemotePeerTestTransports () & remoteTransports)
				|| session->GetRemoteVersion () < i2p::data::NETDB_MIN_PEER_TEST_VERSION)
				return false;
			auto identity = session->GetRemoteIdentity ();
			if (!identity || identity->GetIdentHash () == excluded) return false;
			const auto & ident = identity->GetIdentHash ();
			const auto address = session->GetRemoteEndpoint ().address ();
			if (i2p::data::IsBlockedAddress (address) || IsSSU2TestAddressTooClose (address)) return false;
			return !i2p::data::IsRouterBanned (ident) && !i2p::data::IsOperatorBlockedRouter (ident);
		};
		int ind = static_cast<int> (m_Rng () % m_Sessions.size ());
		auto it = m_Sessions.begin ();
		std::advance (it, ind);
		while (it != m_Sessions.end ())
		{
			if (isEligible (it->second)) return it->second;
			it++;
		}
		// not found, try from beginning
		it = m_Sessions.begin ();
		while (it != m_Sessions.end () && ind)
		{
			if (isEligible (it->second)) return it->second;
			it++;
			ind--;
		}
		return nullptr;
	}

	bool SSU2Server::AddRelay (uint32_t tag, const std::shared_ptr<SSU2Session> & relay)
	{
		if (!tag || !relay || relay->IsOutgoing () || relay->IsTerminated ()) return false;
		auto [it, inserted] = m_Relays.try_emplace (tag, relay);
		if (!inserted)
		{
			auto owner = it->second.lock ();
			if (owner && !owner->IsTerminated ()) return owner == relay;
			it->second = relay;
		}
		return true;
	}

	void SSU2Server::RemoveRelay (uint32_t tag, const std::shared_ptr<SSU2Session> & owner)
	{
		auto it = m_Relays.find (tag);
		if (it != m_Relays.end () && it->second.lock () == owner) m_Relays.erase (it);
	}

	std::shared_ptr<SSU2Session> SSU2Server::FindRelaySession (uint32_t tag)
	{
		auto it = m_Relays.find (tag);
		if (it != m_Relays.end ())
		{
			// SessionCreated may already contain the granted tag. Reserve
			// it through confirmation but expose only established relays.
			auto session = it->second.lock ();
			if (!session || session->IsTerminated ())
				m_Relays.erase (it);
			else if (session->IsEstablished ())
				return session;
		}
		return nullptr;
	}

	SSU2PeerTestAdmission SSU2Server::AddPeerTest (uint32_t nonce, const std::shared_ptr<SSU2Session> & alice,
		const std::shared_ptr<SSU2Session> & charlie, uint64_t ts)
	{
		if (m_PeerTests.find (nonce) != m_PeerTests.end ()) return SSU2PeerTestAdmission::Duplicate;
		// Nonces come from msg 1 on an established session. Never evict a
		// live test to make room: Bob answers msg 4 with
		// eSSU2PeerTestCodeBobLimitExceeded instead (Java rejects at the cap
		// rather than silently dropping another test's state).
		if (IsSSU2PeerTestTableFull (m_PeerTests.size (), SSU2_MAX_PEER_TESTS))
			return SSU2PeerTestAdmission::LimitExceeded;
		if (!m_PeerTests.emplace (nonce, PendingPeerTest<SSU2Session> { alice, charlie, ts }).second)
			return SSU2PeerTestAdmission::Duplicate;
		return SSU2PeerTestAdmission::Accepted;
	}

	bool SSU2Server::AllowPeerTestMessage (const boost::asio::ip::address & source, uint64_t now)
	{
		const auto key = GetSSU2PeerTestRateKey (source);
		std::lock_guard<std::mutex> l (m_PeerTestRateMutex);
		auto it = m_PeerTestRate.find (key);
		if (it == m_PeerTestRate.end ())
		{
			if (m_PeerTestRate.size () >= SSU2_MAX_PEER_TEST_RATE_ENTRIES)
			{
				// Drop expired windows first; a source that keeps sending is
				// still admitted when its own window opens again.
				for (auto i = m_PeerTestRate.begin (); i != m_PeerTestRate.end ();)
				{
					if (!i->second.windowStarted || now < i->second.windowStarted
						|| now - i->second.windowStarted >= SSU2_PEER_TEST_RATE_WINDOW)
						i = m_PeerTestRate.erase (i);
					else
						++i;
				}
				if (m_PeerTestRate.size () >= SSU2_MAX_PEER_TEST_RATE_ENTRIES) return false;
			}
			it = m_PeerTestRate.emplace (key, SSU2PeerTestRateState { }).first;
		}
		return AllowSSU2PeerTestMessage (it->second, now);
	}

	size_t SSU2Server::GetNumPeerTestSessions () const
	{
		size_t count = 0;
		for (const auto & it : m_Sessions)
			if (it.second->GetState () == eSSU2SessionStatePeerTest) count++;
		return count;
	}

	bool SSU2Server::IsPeerTestSessionAdmissionAllowed () const
	{
		return m_Capacity.GetUsage ().CanAdmit (false)
			&& IsSSU2PeerTestSessionAdmissionAllowed (GetNumPeerTestSessions ());
	}

	size_t SSU2Server::GetNumInboundHandshakeSessions () const
	{
		size_t count = 0;
		for (const auto & it : m_Sessions)
			if (IsSSU2InboundHandshakeState (it.second->GetState ())) count++;
		return count;
	}

	bool SSU2Server::IsInboundAdmissionAllowed () const
	{
		return m_Capacity.GetUsage ().CanAdmit (false)
			&& IsInboundSessionAdmissionAllowed (GetNumInboundHandshakeSessions ());
	}

	void SSU2Server::RejectInboundHandshake (
		uint64_t connID, uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & senderEndpoint)
	{
		// Only a SessionRequest or TokenRequest still has a handshake context
		// that a Retry can answer; anything else is dropped without a reply.
		SSU2Session::Header header;
		header.h.connID = connID;
		memcpy (header.buf + 8, buf + 8, 8);
		header.ll[1] ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 12));
		if (!CanRejectInboundHandshakeWithRetry (header.h.type))
		{
			LogPrint (eLogWarning, "SSU2: Inbound session limit reached, dropping message type ", (int)header.h.type);
			return;
		}
		LogPrint (eLogWarning, "SSU2: Inbound session limit reached, rejecting handshake");
		// The temporary session is never inserted into m_Sessions, so the
		// admission cap holds. It only carries the parsed connection IDs so
		// ProcessSessionRequest()/ProcessTokenRequest() can build the Retry.
		auto session = std::make_shared<SSU2Session> (*this);
		session->SetRemoteEndpoint (senderEndpoint);
		session->AdjustMaxPayloadSize ();
		session->SetVersion (static_cast<uint8_t> (m_Version));
		// The handlers answer with a Retry carrying this reason and create no
		// further state.
		session->m_TerminationReason = eSSU2TerminationReasonConnectionLimits;
		session->ProcessFirstIncomingMessage (connID, buf, len);
	}

	std::shared_ptr<SSU2Session> SSU2Server::GetPeerTest (uint32_t nonce, const SSU2Session & charlie)
	{
		auto it = m_PeerTests.find (nonce);
		if (it != m_PeerTests.end ())
		{
			if (it->second.responder.lock ().get () != &charlie) return nullptr;
			std::shared_ptr<SSU2Session> s;
			if (!it->second.Expired (i2p::util::GetSecondsSinceEpoch ())) s = it->second.target.lock ();
			m_PeerTests.erase (it);
			return s;
		}
		return nullptr;
	}

	bool SSU2Server::AllowRelayHolePunch (const boost::asio::ip::udp::endpoint & ep)
	{
		constexpr uint64_t window = 5;
		constexpr size_t maximum = 20;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		std::lock_guard<std::mutex> l (m_RecentHolePunchesMutex);
		for (auto it = m_RecentHolePunches.begin (); it != m_RecentHolePunches.end ();)
		{
			if (now < it->second || now - it->second >= window)
				it = m_RecentHolePunches.erase (it);
			else
				++it;
		}
		auto it = m_RecentHolePunches.find (ep);
		if (it != m_RecentHolePunches.end ()) return false;
		if (m_RecentHolePunches.size () >= maximum) return false;
		m_RecentHolePunches.emplace (ep, now);
		return true;
	}

	bool SSU2Server::AddRequestedPeerTest (uint32_t nonce, const std::shared_ptr<SSU2PeerTestSession> & session,
		const std::shared_ptr<SSU2Session> & bob, uint64_t ts)
	{
		if (m_RequestedPeerTests.size () >= SSU2_MAX_REQUESTED_PEER_TESTS)
		{
			std::erase_if (m_RequestedPeerTests, [ts] (const auto & item) { return item.second.Expired (ts); });
			if (m_RequestedPeerTests.size () >= SSU2_MAX_REQUESTED_PEER_TESTS) return false;
		}
		return m_RequestedPeerTests.emplace (nonce, PendingPeerTest<SSU2PeerTestSession> { session, bob, ts }).second;
	}

	std::shared_ptr<SSU2PeerTestSession> SSU2Server::GetRequestedPeerTest (uint32_t nonce, const SSU2Session & bob)
	{
		auto it = m_RequestedPeerTests.find (nonce);
		if (it != m_RequestedPeerTests.end ())
		{
			if (it->second.responder.lock ().get () != &bob) return nullptr;
			std::shared_ptr<SSU2PeerTestSession> s;
			if (!it->second.Expired (i2p::util::GetSecondsSinceEpoch ())) s = it->second.target.lock ();
			m_RequestedPeerTests.erase (it);
			return s && s->GetState () == eSSU2SessionStatePeerTest ? s : nullptr;
		}
		return nullptr;
	}

	SSU2Server::Closing::~Closing ()
	{
		OPENSSL_cleanse (send, sizeof (send));
		OPENSSL_cleanse (receive, sizeof (receive));
		OPENSSL_cleanse (intro, sizeof (intro));
	}

	void SSU2Server::RememberClose (const SSU2Session & session, uint64_t now)
	{
		// Retain only the current owner of a closing connection ID with
		// a usable peer and endpoint. The entry copies the session keys
		// (wiped by Closing's destructor) so late packets can still be
		// authenticated and answered after the session leaves the map.
		const auto id = session.GetConnID ();
		const auto owner = m_Sessions.find (id);
		const auto address = session.GetAddress ();
		const auto endpoint = session.GetRemoteEndpoint ();
		if (owner == m_Sessions.end () || owner->second.get () != &session
			|| session.GetState () != eSSU2SessionStateClosing || session.m_SendPacketNum == UINT32_MAX || !address
			|| !endpoint.port () || endpoint.address ().is_unspecified ())
			return;
		const auto peer = owner->second->GetRemoteIdentity ();
		if (!peer || m_Closing.contains (id)) return;
		if (m_Closing.size () >= MaxClosing)
		{
			++m_Refused;
			return;
		}
		auto & entry = m_Closing.try_emplace (id).first->second;
		entry.endpoint = endpoint;
		entry.peer = peer->GetIdentHash ();
		entry.destination = session.m_DestConnID;
		entry.created = entry.lastReply = now;
		entry.next = session.m_SendPacketNum;
		entry.highest = session.GetHighestReceivedPacketNum ();
		entry.reason = static_cast<uint8_t> (session.m_TerminationReason);
		std::memcpy (entry.send, session.m_KeyDataSend, sizeof (entry.send));
		std::memcpy (entry.receive, session.m_KeyDataReceive, sizeof (entry.receive));
		std::memcpy (entry.intro, address->i.data (), sizeof (entry.intro));
		++m_Retained;
	}

	void SSU2Server::ExpireClosed (uint64_t now)
	{
		// Sweep at most once per second; a backwards clock expires the
		// entry immediately because the age comparison is checked both
		// ways.
		if (now >= m_LastCloseSweep && now - m_LastCloseSweep < 1000) return;
		m_LastCloseSweep = now;
		m_Expired += std::erase_if (m_Closing, [now] (const auto & item)
			{ return now < item.second.created || now - item.second.created >= CloseLifetimeMs; });
	}

	bool SSU2Server::HandleClosed (
		uint64_t id, const uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & sender, uint64_t now)
	{
		auto it = m_Closing.find (id);
		if (it == m_Closing.end ()) return false;
		auto & entry = it->second;
		// Consume every match, including malformed packets. Never
		// reinterpret a failed close as a fresh handshake.
		if (now < entry.created || now - entry.created >= CloseLifetimeMs)
		{
			m_Closing.erase (it);
			++m_Expired;
			return true;
		}
		auto refuse = [this]
		{
			++m_Refused;
			return true;
		};
		if (!buf || len < SSU2_MIN_RECEIVED_PACKET_SIZE || len > SSU2_MAX_PACKET_SIZE || sender != entry.endpoint
			|| transports.IsInReservedRange (sender.address ()) || transports.IsBanned (sender.address ())
			|| data::IsBlockedAddress (sender.address ()) || data::IsOperatorBlockedRouter (entry.peer)
			|| data::IsRuntimeRouterBanned (entry.peer))
			return refuse ();

		// ProcessNextPacket already recovered the first header
		// half. Authenticate the full short header and body before
		// spending any part of the response budget.
		SSU2Session::Header header;
		header.ll[0] = id;
		std::memcpy (header.buf + 8, buf + 8, 8);
		const auto receiveMask = CreateHeaderMask (entry.receive + 32, buf + len - 12);
		if (!receiveMask) return refuse ();
		header.ll[1] ^= receiveMask;
		const auto number = bufbe32toh (header.buf + 8);
		if (header.h.type != eSSU2Data || number <= entry.highest) return refuse ();
		uint8_t nonce[12], plain[SSU2_MAX_PACKET_SIZE];
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (plain, sizeof (plain)); });
		CreateNonce (number, nonce);
		const auto size = len - 32;
		if (!AEADChaCha20Poly1305Decrypt (buf + 16, size, header.buf, 16, entry.receive, nonce, plain, sizeof (plain))
			|| !ValidateSSU2PayloadBlocks (eSSU2SessionStateClosing, plain, size))
			return refuse ();
		bool respond = false;
		for (size_t offset = 0; offset < size;)
		{
			const auto type = plain[offset];
			const auto length = bufbe16toh (plain + offset + 1);
			offset += 3;
			if (type == eSSU2BlkTermination)
			{
				if (plain[offset + 8] == eSSU2TerminationReasonTerminationReceived)
				{
					m_Closing.erase (it);
					++m_Confirmed;
					return true;
				}
				entry.reason = eSSU2TerminationReasonTerminationReceived;
				respond = true;
			}
			else if ((type == eSSU2BlkI2NPMessage && length >= 9) || (type == eSSU2BlkFirstFragment && length > 9)
				|| (type == eSSU2BlkFollowOnFragment && length > 5))
				respond = true;
			offset += length;
		}
		entry.highest = number;
		if (!respond || now < entry.lastReply || now - entry.lastReply < 250) return refuse ();

		// ACK only the new packet. Do not claim any gaps. Spend
		// the nonce and budget even on local send failure.
		uint8_t reply[20] { eSSU2BlkAck, 0, 5 };
		htobe32buf (reply + 3, number);
		reply[8] = eSSU2BlkTermination;
		reply[10] = 9;
		htobe64buf (reply + 11, number);
		reply[19] = entry.reason;
		header.ll[0] = entry.destination;
		header.ll[1] = 0;
		htobe32buf (header.buf + 8, entry.next);
		header.h.type = eSSU2Data;
		CreateNonce (entry.next++, nonce);
		entry.lastReply = now;
		--entry.remaining;
		uint8_t sealed[sizeof (reply) + 16];
		if (!AEADChaCha20Poly1305Encrypt (
				reply, sizeof (reply), header.buf, 16, entry.send, nonce, sealed, sizeof (sealed)))
		{
			m_Closing.erase (it);
			return refuse ();
		}
		const auto firstMask = CreateHeaderMask (entry.intro, sealed + sizeof (sealed) - 24);
		const auto secondMask = CreateHeaderMask (entry.send + 32, sealed + sizeof (sealed) - 12);
		// The provider adapter wipes failed mask output. Reject
		// ambiguous zero masks instead of exposing a clear header.
		if (!firstMask || !secondMask)
		{
			m_Closing.erase (it);
			return refuse ();
		}
		header.ll[0] ^= firstMask;
		header.ll[1] ^= secondMask;
		if (!entry.remaining || entry.next == UINT32_MAX) m_Closing.erase (it);
		if (Send (header.buf, 16, sealed, sizeof (sealed), sender))
			++m_Replied;
		else
			++m_Refused;
		return true;
	}

	void SSU2Server::ProcessNextPacket (
		uint8_t * buf, size_t len, const boost::asio::ip::udp::endpoint & senderEndpoint)
	{
		// A frame longer than the receive buffer cannot be
		// trusted: the header mask and the AEAD helpers index
		// from both ends of the frame, and every caller sizes a
		// stack buffer from this length. The UDP path cannot
		// exceed it today, but the proxy path and any future
		// caller must be rejected here instead of downstream.
		if (len > SSU2_MAX_PACKET_SIZE)
		{
			LogPrint (eLogWarning, "SSU2: Oversized packet ", len);
			return;
		}
		if (!transports.Budget (true).Datagram (len)) return;
		// All SSU2 state (m_Sessions, m_LastSession,
		// m_PendingOutgoingSessions) is owned by the SSU2 service thread;
		// this function runs only there. The connection ID is demultiplexed
		// with the intro-key header mask, and m_LastSession caches the last
		// match so a burst for one session does not search the map per
		// packet. The close cache owns late traffic before and
		// after removal. No closed packet reaches payload
		// dispatch. An unknown ID is either a pending handshake
		// (SessionCreated/Retry are matched by remote endpoint, not by
		// connID) or a new inbound session, which is admitted only after the
		// address, blocklist and admission checks below.
		if (len < 24) return;
		uint64_t connID;
		memcpy (&connID, buf, 8);
		connID ^= CreateHeaderMask (i2p::context.GetSSU2IntroKey (), buf + (len - 24));
		if (!m_LastSession || m_LastSession->GetConnID () != connID)
		{
			if (m_LastSession) m_LastSession->FlushData ();
			auto it = m_Sessions.find (connID);
			if (it != m_Sessions.end ())
				m_LastSession = it->second;
			else
				m_LastSession = nullptr;
		}
		if ((!m_LastSession || m_LastSession->GetState () == eSSU2SessionStateClosing) && !m_Closing.empty ()
			&& HandleClosed (connID, buf, len, senderEndpoint, i2p::util::GetMonotonicMilliseconds ()))
			return;
		// Payload callbacks may remove their own connection and clear
		// the cache. Retain the selected owner until dispatch returns.
		if (auto session = m_LastSession)
		{
			switch (session->GetState ())
			{
			case eSSU2SessionStateEstablished:
			case eSSU2SessionStateSessionConfirmedSent: session->ProcessData (buf, len, senderEndpoint); break;
			case eSSU2SessionStateSessionCreatedSent:
				// Connection migration starts in the data phase. Ignore
				// other sources without disturbing pending fragments.
				if (senderEndpoint != session->GetRemoteEndpoint ()) break;
				if (!session->ProcessSessionConfirmed (buf, len))
				{
					session->Done ();
					m_LastSession = nullptr;
				}
				break;
			case eSSU2SessionStateIntroduced:
				session->ProcessHolePunch (buf, len, senderEndpoint);
				break;
			case eSSU2SessionStatePeerTest:
				session->ProcessPeerTest (buf, len, senderEndpoint);
				break;
			case eSSU2SessionStateHolePunch:
				if (senderEndpoint == session->GetRemoteEndpoint ())
					session->ProcessFirstIncomingMessage (connID, buf, len);
				break;
			case eSSU2SessionStateClosing:
			case eSSU2SessionStateClosingConfirmed:
			case eSSU2SessionStateTerminated: m_LastSession = nullptr; break;
			default: LogPrint (eLogWarning, "SSU2: Invalid session state ", (int)session->GetState ());
			}
		}
		else
		{
			// check pending sessions if it's SessionCreated or Retry
			std::shared_ptr<SSU2Session> pending;
			{
				std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
				auto it1 = m_PendingOutgoingSessions.find (senderEndpoint);
				if (it1 != m_PendingOutgoingSessions.end ()) pending = it1->second;
			}
			if (pending)
			{
				if (pending->GetState () == eSSU2SessionStateSessionRequestSent
					&& pending->ProcessSessionCreated (buf, len))
					RemovePendingOutgoingSession (senderEndpoint, pending);
				else
					pending->ProcessRetry (buf, len);
			}
			else if (!i2p::transport::transports.IsInReservedRange (senderEndpoint.address ()) && senderEndpoint.port ()
				&& !i2p::data::IsBlockedAddress (senderEndpoint.address ())
				&& !i2p::transport::transports.IsBanned (senderEndpoint.address ()))
			{
				// assume new incoming session
				size_t queueSize = 0;
				{
					std::lock_guard<std::mutex> l (m_ReceivedPacketsQueueMutex);
					queueSize = m_ReceivedPacketsQueue.size ();
				}
				if (queueSize >= SSU2_STOP_ACCEPTING_NEW_SESSIONS_QUEUE_SIZE)
				{
					LogPrint (eLogWarning, "SSU2: Incoming session dropped from ", senderEndpoint, ". Queue size ",
						queueSize, " exceeds ", SSU2_STOP_ACCEPTING_NEW_SESSIONS_QUEUE_SIZE);
				}
				else if (IsInboundAdmissionAllowed ())
				{
					auto incoming = std::make_shared<SSU2Session> (*this);
					incoming->SetRemoteEndpoint (senderEndpoint);
					incoming->AdjustMaxPayloadSize ();
					incoming->SetVersion (static_cast<uint8_t> (m_Version));
					incoming->ProcessFirstIncomingMessage (connID, buf, len);
				}
				else
					RejectInboundHandshake (connID, buf, len, senderEndpoint);
			}
			else
				LogPrint (
					eLogWarning, "SSU2: Incoming packet received from invalid or banned endpoint ", senderEndpoint);
		}
	}

	bool SSU2Server::QueueDatagram (const uint8_t * header, size_t headerLen, const uint8_t * extension,
		size_t extensionLen, const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to)
	{
		std::array<uint8_t, SSU2_MAX_PACKET_SIZE> packet;
		if (!header || !payload || (extensionLen && !extension) || headerLen > packet.size ()
			|| extensionLen > packet.size () - headerLen || payloadLen > packet.size () - headerLen - extensionLen)
			return false;
		std::memcpy (packet.data (), header, headerLen);
		if (extensionLen) std::memcpy (packet.data () + headerLen, extension, extensionLen);
		std::memcpy (packet.data () + headerLen + extensionLen, payload, payloadLen);
		return m_Network->Send (ToDatagramAddress (to), { packet.data (), headerLen + extensionLen + payloadLen });
	}

	bool SSU2Server::Send (const uint8_t * header, size_t headerLen, const uint8_t * payload, size_t payloadLen,
		const boost::asio::ip::udp::endpoint & to)
	{
		if (!transports.Budget (false).Datagram (headerLen + payloadLen)) return false;
		return SendGranted (header, headerLen, payload, payloadLen, to);
	}

	bool SSU2Server::SendGranted (const uint8_t * header, size_t headerLen, const uint8_t * payload, size_t payloadLen,
		const boost::asio::ip::udp::endpoint & to)
	{
		if (m_Network) return QueueDatagram (header, headerLen, nullptr, 0, payload, payloadLen, to);
		if (m_IsThroughProxy)
		{
			return SendThroughProxy (header, headerLen, nullptr, 0, payload, payloadLen, to);
		}

		std::vector<boost::asio::const_buffer> bufs { boost::asio::buffer (header, headerLen),
			boost::asio::buffer (payload, payloadLen) };

		boost::system::error_code ec;
		{
			std::lock_guard socketLock (m_SocketMutex);
			if (to.address ().is_v6 ())
			{
				if (!m_SocketV6.is_open ()) return false;
				m_SocketV6.send_to (bufs, to, 0, ec);
			}
			else
			{
				if (!m_SocketV4.is_open ()) return false;
				m_SocketV4.send_to (bufs, to, 0, ec);
			}
		}

		if (!ec)
			i2p::transport::transports.UpdateSentBytes (headerLen + payloadLen);
		else
		{
			LogPrint (ec == boost::asio::error::would_block ? eLogInfo : eLogError,
				"SSU2: Send exception: ", ec.message (), " to ", to);
		}
		return !ec;
	}

	bool SSU2Server::Send (const uint8_t * header, size_t headerLen, const uint8_t * headerX, size_t headerXLen,
		const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to)
	{
		if (!transports.Budget (false).Datagram (headerLen + headerXLen + payloadLen)) return false;
		if (m_Network) return QueueDatagram (header, headerLen, headerX, headerXLen, payload, payloadLen, to);
		if (m_IsThroughProxy)
		{
			return SendThroughProxy (header, headerLen, headerX, headerXLen, payload, payloadLen, to);
		}

		std::vector<boost::asio::const_buffer> bufs { boost::asio::buffer (header, headerLen),
			boost::asio::buffer (headerX, headerXLen), boost::asio::buffer (payload, payloadLen) };

		boost::system::error_code ec;
		{
			std::lock_guard socketLock (m_SocketMutex);
			if (to.address ().is_v6 ())
			{
				if (!m_SocketV6.is_open ()) return false;
				m_SocketV6.send_to (bufs, to, 0, ec);
			}
			else
			{
				if (!m_SocketV4.is_open ()) return false;
				m_SocketV4.send_to (bufs, to, 0, ec);
			}
		}

		if (!ec)
			i2p::transport::transports.UpdateSentBytes (headerLen + headerXLen + payloadLen);
		else
		{
			LogPrint (ec == boost::asio::error::would_block ? eLogInfo : eLogError,
				"SSU2: Send exception: ", ec.message (), " to ", to);
		}
		return !ec;
	}

	static bool IsValidSSU2DialAddress (const i2p::data::RouterInfo::Address & address)
	{
		// Check the full RouterInfo value before narrowing it to UDP.
		return address.port > 0 && address.port <= UINT16_MAX && address.IsCompatible (address.host)
			&& IsValidSSU2PathEndpoint ({ address.host, static_cast<uint16_t> (address.port) });
	}

	bool SSU2Server::QueuePeerTest (
		const std::shared_ptr<SSU2Session> & session, const i2p::data::IdentHash & peer, bool v4)
	{
		// Different identities may publish the same endpoint. An
		// endpoint match alone cannot authorize a test with that peer.
		const auto identity = session->GetRemoteIdentity ();
		const auto address = session->GetAddress ();
		if (!identity || identity->GetIdentHash () != peer || !address || !address->IsPeerTesting ()
			|| (v4 ? !address->IsV4 () : !address->IsV6 ()) || session->IsTerminated () || session->RetiredByBan ())
			return false;
		session->AddOnEstablished ([weak = session->weak_from_this (), peer, v4] ()
			{
				auto current = weak.lock ();
				if (!current || !current->IsEstablished () || current->RetiredByBan ()) return;
				const auto remote = current->GetRemoteIdentity ();
				if (remote && remote->GetIdentHash () == peer && current->GetRemoteAddress ().is_v4 () == v4
					&& current->GetServer ().FindSession (peer) == current)
					current->SendPeerTest ();
			});
		return true;
	}

	bool SSU2Server::QueueIntroduction (const std::shared_ptr<SSU2Session> & via,
		const std::shared_ptr<SSU2Session> & target, const i2p::data::RouterInfo::Introducer & introducer)
	{
		const auto identity = via->GetRemoteIdentity ();
		const auto address = via->GetAddress ();
		if (!identity || identity->GetIdentHash () != introducer.iH || !address || !address->IsIntroducer ()
			|| via->IsTerminated () || via->RetiredByBan () || !introducer.iTag
			|| introducer.iExp <= i2p::util::GetSecondsSinceEpoch ())
			return false;
		// The server owns both attempts. A queued callback must neither
		// keep them alive nor use an expired tag after a delayed dial.
		via->AddOnEstablished ([weak = via->weak_from_this (), waiting = target->weak_from_this (), introducer] ()
			{
				auto client = waiting.lock ();
				if (!client || client->GetState () != eSSU2SessionStateIntroduced) return;
				auto relay = weak.lock ();
				const auto peer = relay ? relay->GetRemoteIdentity () : nullptr;
				if (!peer || peer->GetIdentHash () != introducer.iH || !relay->IsEstablished () || relay->RetiredByBan ()
					|| relay->GetServer ().FindSession (introducer.iH) != relay
					|| introducer.iExp <= i2p::util::GetSecondsSinceEpoch ()
					|| !relay->Introduce (client, introducer.iTag))
					client->Terminate ();
			});
		return true;
	}

	bool SSU2Server::CreateSession (std::shared_ptr<const i2p::data::RouterInfo> router,
		std::shared_ptr<const i2p::data::RouterInfo::Address> address, bool peerTest)
	{
		if (router && address)
		{
			// SSU2 spec, MTU: a router must not enable SSU2 or use a peer's
			// published SSU2 address below 1280. Java OutboundEstablishState2
			// rejects the same address in its constructor.
			if (address->ssu && address->ssu->mtu && address->ssu->mtu < i2p::data::MIN_SSU2_MTU)
			{
				LogPrint (eLogWarning, "SSU2: Router ", i2p::data::GetIdentHashAbbreviation (router->GetIdentHash ()),
					" published SSU2 MTU ", address->ssu->mtu, " below ", i2p::data::MIN_SSU2_MTU);
				return false;
			}
			// check if no session
			auto existingSession = FindSession (router->GetIdentHash ());
			if (existingSession)
				return peerTest && QueuePeerTest (existingSession, router->GetIdentHash (), address->IsV4 ());
			// check is no pending session
			bool isValidEndpoint = !address->host.is_unspecified () && address->port;
			if (isValidEndpoint)
			{
				if (!IsValidSSU2DialAddress (*address)) return false;
				if (auto pending = FindPendingOutgoingSession ({ address->host, static_cast<uint16_t> (address->port) }))
					return peerTest && QueuePeerTest (pending, router->GetIdentHash (), address->IsV4 ());
			}

			auto session = std::make_shared<SSU2Session> (*this, router, address);
			if (session->IsTerminated ()) return false;
			// Resolve one non-creating profile snapshot on the network path;
			// lazy profile creation belongs to netDb/startup, not here.
			const auto profile = !isValidEndpoint ? router->GetProfileIfExists () : nullptr;
			if (profile && profile->HasLastEndpoint (address->IsV4 ()))
			{
				// router doesn't publish endpoint, but we connected before and hole
				// punch might be alive
				auto ep = profile->GetLastEndpoint ();
				// This cached endpoint was not in the offer. Recheck
				// policy before substituting it for an introduction.
				if (address->IsCompatible (ep.address ()) && IsValidSSU2PathEndpoint (ep)
					&& IsConnectedRecently (ep, false))
				{
					if (auto pending = FindPendingOutgoingSession (ep))
						return peerTest && QueuePeerTest (pending, router->GetIdentHash (), ep.address ().is_v4 ());
					session->SetRemoteEndpoint (ep);
					isValidEndpoint = true;
				}
			}
			if (!isValidEndpoint && !address->UsesIntroducer ()) return false;
			if (peerTest && !QueuePeerTest (session, router->GetIdentHash (), address->IsV4 ())) return false;
			QueueConnect (std::move (session), isValidEndpoint);
		}
		else
			return false;
		return true;
	}

	void SSU2Server::QueueConnect (std::shared_ptr<SSU2Session> session, bool direct)
	{
		// The attempt has no registry entry until this callback runs.
		// A reused executor must discard dials queued before shutdown.
		boost::asio::post (GetService (),
			[this, session = std::move (session), direct, generation = m_DialGeneration.load ()] ()
			{
				if (generation != m_DialGeneration.load () || session->IsTerminated ()) return;
				if (direct)
					session->Connect ();
				else
					ConnectThroughIntroducer (session);
			});
	}

	void SSU2Server::ConnectThroughIntroducer (std::shared_ptr<SSU2Session> session)
	{
		// The introducer list is an immutable snapshot taken under the
		// address mutex (netDb prunes the live vector from its own thread).
		// An existing session to any listed introducer with a live relay tag
		// is used directly; otherwise only introducers still published on a
		// transport we can reach are dialled, and the relay tag of the first
		// usable candidate is what the introduction is bound to. Everything
		// else triggers a RouterInfo request and gives up immediately instead
		// of waiting for the connect timeout.
		if (!session) return;
		auto address = session->GetAddress ();
		if (!address || !address->ssu)
		{
			session->Terminate ();
			return;
		}
		if (!session->WaitForIntroduction ()) return;
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		// Snapshot under the address mutex: the netDb maintenance thread
		// prunes or clears the live vector while this transport thread
		// iterates it.
		const auto introducers = address->ssu->GetIntroducers ();
		std::vector<int> indices;
		int i = 0;
		// try to find existing session first
		for (auto & it : introducers)
		{
			if (it.iTag && ts < it.iExp)
			{
				auto s = FindSession (it.iH);
				if (s)
				{
					if (QueueIntroduction (s, session, it)) return;
				}
				else
					indices.push_back (i);
			}
			i++;
		}
		// we have to start a new session to an introducer
		std::vector<i2p::data::IdentHash> newRouters;
		std::shared_ptr<i2p::data::RouterInfo> r;
		std::shared_ptr<const i2p::data::RouterInfo::Address> addr;
		const i2p::data::RouterInfo::Introducer * selected = nullptr;
		if (!indices.empty ())
		{
			if (indices.size () > 1) std::shuffle (indices.begin (), indices.end (), m_Rng);

			for (auto ind : indices)
			{
				const auto & introducer = introducers[ind];
				// introducer is not expired, because in indices
				r = i2p::data::netdb.FindRouter (introducer.iH);
				if (r)
				{
					if (r->IsPublishedOn (i2p::context.GetRouterInfo ().GetCompatibleTransports (false) & // outgoing
							(i2p::data::RouterInfo::eSSU2V4 | i2p::data::RouterInfo::eSSU2V6)))
					{
						selected = &introducer;
						addr = r->SelectAddress (address->IsV6 () ? i2p::data::RouterInfo::eSSU2V6
																 : i2p::data::RouterInfo::eSSU2V4);
						if (addr && addr->IsIntroducer () && IsValidSSU2DialAddress (*addr))
							break;
						else
						{
							// address is invalid or not introducer, try another SSU2 address
							// if exists
							if (address->IsV4 ())
							{
								if (i2p::context.SupportsV6 ())
									addr = r->SelectAddress (i2p::data::RouterInfo::eSSU2V6);
							}
							else
							{
								if (i2p::context.SupportsV4 ())
									addr = r->SelectAddress (i2p::data::RouterInfo::eSSU2V4);
							}
							if (addr && addr->IsIntroducer () && IsValidSSU2DialAddress (*addr))
								break;
							else
							{
								// all addresses are invalid, try next introducer
								selected = nullptr;
								addr = nullptr;
								r = nullptr;
							}
						}
					}
					else
						r = nullptr;
				}
				else if (!i2p::data::IsRouterBanned (introducer.iH))
					newRouters.push_back (introducer.iH);
			}
		}
		if (r)
		{
			if (selected && addr)
			{
				// introducer and tag found connect to it through SSU2
				auto s = FindPendingOutgoingSession (
					boost::asio::ip::udp::endpoint (addr->host, static_cast<uint16_t> (addr->port)));
				const bool dial = !s;
				if (dial) s = std::make_shared<SSU2Session> (*this, r, addr);
				if (!QueueIntroduction (s, session, *selected))
					session->Terminate ();
				else if (dial)
					s->Connect ();
			}
			else
				session->Done ();
		}
		else
		{
			// introducers not found, try to request them
			for (auto & it : newRouters) i2p::data::netdb.RequestDestination (it);
			session->Done (); // don't wait for connect timeout
		}
	}

	bool SSU2Server::StartPeerTest (std::shared_ptr<const i2p::data::RouterInfo> router, bool v4)
	{
		if (!router) return false;
		auto addr = router->SelectAddress (v4 ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6);
		if (!addr || IsSSU2TestAddressTooClose (addr->host)) return false;
		auto session = FindSession (router->GetIdentHash ());
		if (session) return QueuePeerTest (session, router->GetIdentHash (), v4);
		return CreateSession (router, addr, true);
	}

	void SSU2Server::StartTimers (bool v4, bool v6)
	{
		m_TimerRun = std::make_shared<TimerTarget> (*this);
		if (v4) ScheduleIntroducersUpdateTimer ();
		if (v6) ScheduleIntroducersUpdateTimerV6 ();
		ScheduleTermination ();
		ScheduleCleanup ();
		ScheduleResend (false);
		ScheduleFirewallKeepAlive (SSU2_FIREWALL_KEEPALIVE_INITIAL_DELAY_MS);
	}

	void SSU2Server::StopTimers ()
	{
		m_TimerRun.reset ();
		m_TerminationTimer.cancel ();
		m_CleanupTimer.cancel ();
		m_ResendTimer.cancel ();
		m_IntroducersUpdateTimer.cancel ();
		m_IntroducersUpdateTimerV6.cancel ();
		m_FirewallKeepAliveTimer.cancel ();
	}

	void SSU2Server::ScheduleTermination ()
	{
		m_TerminationTimer.expires_after (
			std::chrono::seconds (SSU2_TERMINATION_CHECK_TIMEOUT + m_Rng () % SSU2_TERMINATION_CHECK_TIMEOUT_VARIANCE));
		m_TerminationTimer.async_wait (BindRunTimer (&SSU2Server::HandleTerminationTimer));
	}

	void SSU2Server::HandleTerminationTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();

			std::vector<std::shared_ptr<SSU2Session>> expiredPending;
			{
				std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
				for (auto it = m_PendingOutgoingSessions.begin (); it != m_PendingOutgoingSessions.end ();)
				{
					if (it->second->IsTerminationTimeoutExpired (ts))
					{
						expiredPending.push_back (it->second);
						it = m_PendingOutgoingSessions.erase (it);
					}
					else
						it++;
				}
			}
			for (auto & session : expiredPending) session->Terminate ();

			for (auto it : m_Sessions)
			{
				auto state = it.second->GetState ();
				if (state == eSSU2SessionStateTerminated || state == eSSU2SessionStateClosing)
					it.second->Done ();
				else if (it.second->IsTerminationTimeoutExpired (ts))
				{
					if (it.second->IsEstablished ())
						it.second->RequestTermination (eSSU2TerminationReasonIdleTimeout);
					else
						it.second->Done ();
				}
				else
					it.second->CleanUp (ts);
			}

			ScheduleTermination ();
		}
	}

	void SSU2Server::ScheduleCleanup ()
	{
		m_CleanupTimer.expires_after (std::chrono::seconds (SSU2_CLEANUP_INTERVAL));
		m_CleanupTimer.async_wait (BindRunTimer (&SSU2Server::HandleCleanupTimer));
	}

	void SSU2Server::HandleCleanupTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			for (auto it = m_Relays.begin (); it != m_Relays.end ();)
			{
				if (it->second.expired ())
					it = m_Relays.erase (it);
				else
					it++;
			}

			for (auto it = m_PeerTests.begin (); it != m_PeerTests.end ();)
			{
				if (it->second.Expired (ts))
				{
					LogPrint (eLogInfo, "SSU2: Peer test nonce ", it->first, " was not responded in ",
						SSU2_PEER_TEST_EXPIRATION_TIMEOUT, " seconds or session invalid. Deleted");
					it = m_PeerTests.erase (it);
				}
				else
					it++;
			}

			for (auto it = m_IncomingTokens.begin (); it != m_IncomingTokens.end ();)
			{
				if (ts > it->second.second)
					it = m_IncomingTokens.erase (it);
				else
					it++;
			}

			for (auto it = m_OutgoingTokens.begin (); it != m_OutgoingTokens.end ();)
			{
				if (ts > it->second.second)
					it = m_OutgoingTokens.erase (it);
				else
					it++;
			}

			{
				std::lock_guard<std::mutex> l (m_ConnectedRecentlyMutex);
				for (auto it = m_ConnectedRecently.begin (); it != m_ConnectedRecently.end ();)
				{
					if (ts > it->second + SSU2_MAX_HOLE_PUNCH_EXPIRATION)
						it = m_ConnectedRecently.erase (it);
					else
						it++;
				}
			}

			for (auto it = m_RequestedPeerTests.begin (); it != m_RequestedPeerTests.end ();)
			{
				if (it->second.Expired (ts))
					it = m_RequestedPeerTests.erase (it);
				else
					it++;
			}

			{
				std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
				for (auto it = m_SessionsByRouterHash.begin (); it != m_SessionsByRouterHash.end ();)
				{
					if (it->second.expired ())
						it = m_SessionsByRouterHash.erase (it);
					else
						it++;
				}
			}

			m_PacketsPool.CleanUpMt ();
			m_SentPacketsPool.CleanUp ();
			m_IncompleteMessagesPool.CleanUp ();
			m_FragmentsPool.CleanUp ();
			ScheduleCleanup ();
		}
	}

	void SSU2Server::ScheduleResend (bool more)
	{
		m_ResendTimer.expires_after (std::chrono::milliseconds (more
				? (SSU2_RESEND_CHECK_MORE_TIMEOUT + m_Rng () % SSU2_RESEND_CHECK_MORE_TIMEOUT_VARIANCE)
				: (SSU2_RESEND_CHECK_TIMEOUT + m_Rng () % SSU2_RESEND_CHECK_TIMEOUT_VARIANCE)));
		m_ResendTimer.async_wait (BindRunTimer (&SSU2Server::HandleResendTimer));
	}

	void SSU2Server::HandleResendTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			size_t resentPacketsNum = 0;
			if (!m_Closing.empty ()) ExpireClosed (i2p::util::GetMonotonicMilliseconds ());
			auto ts = i2p::util::GetMillisecondsSinceEpoch ();
			for (auto it : m_Sessions)
			{
				if (ts >= it.second->GetLastResendTime () + SSU2_RESEND_CHECK_TIMEOUT)
					resentPacketsNum += it.second->Resend (ts);
				if (resentPacketsNum > SSU2_MAX_RESEND_PACKETS) break;
			}
			std::vector<std::shared_ptr<SSU2Session>> pendingSessions;
			{
				std::lock_guard<std::mutex> l (m_PendingOutgoingSessionsMutex);
				pendingSessions.reserve (m_PendingOutgoingSessions.size ());
				for (const auto & it : m_PendingOutgoingSessions) pendingSessions.push_back (it.second);
			}
			for (const auto & session : pendingSessions) session->Resend (ts);
			ScheduleResend (resentPacketsNum > SSU2_MAX_RESEND_PACKETS);
		}
	}

	void SSU2Server::ScheduleFirewallKeepAlive (int delayMs)
	{
		if (!IsRunning ()) return;
		m_FirewallKeepAliveTimer.expires_after (std::chrono::milliseconds (delayMs));
		m_FirewallKeepAliveTimer.async_wait (BindRunTimer (&SSU2Server::HandleFirewallKeepAliveTimer));
	}

	void SSU2Server::HandleFirewallKeepAliveTimer (const boost::system::error_code & ecode)
	{
		if (ecode == boost::asio::error::operation_aborted || !IsRunning ()) return;
		const uint64_t runCount = ++m_FirewallKeepAliveRunCount;
		const bool proxy = UsesProxy () || i2p::context.GetStatus () == eRouterStatusProxy
			|| i2p::context.GetStatusV6 () == eRouterStatusProxy;
		const bool limited = i2p::context.IsLimitedConnectivity () || i2p::context.GetStatusV6 () == eRouterStatusStan;
		if (!ShouldRunSSU2FirewallKeepAlive (transports.IsOnline (), proxy, transports.RoutesRestricted (), limited))
		{
			ScheduleFirewallKeepAlive (SSU2_FIREWALL_KEEPALIVE_LONG_INTERVAL_MS);
			return;
		}
		const uint16_t v4Port = GetPort (true);
		const uint16_t v6Port = GetPort (false);
		const bool v4Active = IsSSU2FirewallPingFamilyActive (i2p::context.GetStatus (), v4Port);
		const bool v6Active = IsSSU2FirewallPingFamilyActive (i2p::context.GetStatusV6 (), v6Port);
		const bool shouldPingFirewall = v4Active || v6Active;
		const auto usage = m_Capacity.GetUsage ();
		const bool lowCapacity = IsSSU2FirewallKeepAliveLowCapacity (usage.occupied, usage.limit);
		const bool floodfill = i2p::context.IsFloodfill ();
		const int intervalMs = GetSSU2FirewallKeepAliveIntervalMs (shouldPingFirewall, lowCapacity, floodfill);
		if (shouldPingFirewall && !m_Sessions.empty ())
		{
			auto localV4Address = i2p::context.GetRouterInfo ().GetSSU2V4Address ();
			const bool collapseIPv4 = ShouldCollapseSSU2IPv4FirewallPing (
				v4Active, i2p::context.GetError () == eRouterErrorSymmetricNAT, localV4Address.get (), v4Port);
			const size_t total = m_Sessions.size ();
			const size_t start = m_FirewallKeepAliveCursor % total;
			const size_t cap = std::min (total, SSU2_FIREWALL_KEEPALIVE_MAX_PER_TICK);
			std::vector<std::shared_ptr<SSU2Session>> snapshot;
			snapshot.reserve (cap);
			size_t scanned = 0;
			size_t index = 0;
			for (const auto & item : m_Sessions)
			{
				if ((index + total - start) % total < cap)
				{
					++scanned;
					if (item.second) snapshot.push_back (item.second);
				}
				++index;
			}
			m_FirewallKeepAliveCursor = (start + scanned) % total;
			const uint64_t nowMs = i2p::util::GetMillisecondsSinceEpoch ();
			const uint64_t nowSeconds = nowMs / 1000;
			bool pingedIPv4 = false;
			for (const auto & session : snapshot)
			{
				if (!session) continue;
				const auto endpoint = session->GetRemoteEndpoint ();
				const auto address = endpoint.address ();
				const bool isV4 = address.is_v4 ();
				const auto identity = session->GetRemoteIdentity ();
				SSU2FirewallKeepAliveCandidate candidate;
				candidate.runCount = runCount;
				candidate.sliceKey = session->GetConnID ();
				candidate.nowMs = nowMs;
				candidate.lastActivityMs = session->GetLastActivityTimestamp () * 1000ULL;
				candidate.lastFirewallPingMs = session->GetLastFirewallPingTimestamp ();
				candidate.familyPort = isV4 ? v4Port : v6Port;
				candidate.familyStatus = isV4 ? i2p::context.GetStatus () : i2p::context.GetStatusV6 ();
				candidate.isV4 = isV4;
				candidate.established = session->IsEstablished ();
				candidate.expired = session->IsTerminationTimeoutExpired (nowSeconds);
				candidate.terminated = session->IsTerminated ();
				const auto state = session->GetState ();
				candidate.closing = state == eSSU2SessionStateClosing || state == eSSU2SessionStateClosingConfirmed;
				candidate.migrating = session->IsMigrating ();
				candidate.retiredByBan = session->RetiredByBan ();
				candidate.blocked = i2p::data::IsBlockedAddress (address);
				candidate.operatorBanned = identity && i2p::data::IsOperatorBlockedRouter (identity->GetIdentHash ());
				candidate.runtimeBanned = identity && i2p::data::IsRuntimeRouterBanned (identity->GetIdentHash ());
				candidate.ipBanned = transports.IsBanned (address);
				candidate.endpointPresent = endpoint.port () != 0 && !address.is_unspecified ();
				candidate.pingedIPv4 = pingedIPv4;
				if (!ShouldPingSSU2FirewallSession (candidate)) continue;
				const bool sent = session->SendFirewallPing (nowMs);
				if (sent && collapseIPv4 && isV4) pingedIPv4 = true;
			}
		}
		ScheduleFirewallKeepAlive (intervalMs);
	}

	void SSU2Server::EvictIncomingToken (uint64_t now)
	{
		for (auto it = m_IncomingTokens.begin (); it != m_IncomingTokens.end ();)
		{
			if (now > it->second.second)
				it = m_IncomingTokens.erase (it);
			else
				++it;
		}
		if (m_IncomingTokens.size () >= SSU2_MAX_INCOMING_TOKENS && !m_IncomingTokens.empty ())
			m_IncomingTokens.erase (m_IncomingTokens.begin ());
	}

	void SSU2Server::EvictOutgoingToken (uint64_t now)
	{
		for (auto it = m_OutgoingTokens.begin (); it != m_OutgoingTokens.end ();)
		{
			if (now > it->second.second)
				it = m_OutgoingTokens.erase (it);
			else
				++it;
		}
		if (m_OutgoingTokens.size () >= SSU2_MAX_OUTGOING_TOKENS && !m_OutgoingTokens.empty ())
			m_OutgoingTokens.erase (m_OutgoingTokens.begin ());
	}

	void SSU2Server::UpdateOutgoingToken (const boost::asio::ip::udp::endpoint & ep, uint64_t token, uint32_t exp)
	{
		if (m_OutgoingTokens.find (ep) == m_OutgoingTokens.end ()
			&& m_OutgoingTokens.size () >= SSU2_MAX_OUTGOING_TOKENS)
			EvictOutgoingToken (i2p::util::GetSecondsSinceEpoch ());
		m_OutgoingTokens[ep] = { token, exp };
	}

	uint64_t SSU2Server::FindOutgoingToken (const boost::asio::ip::udp::endpoint & ep)
	{
		auto it = m_OutgoingTokens.find (ep);
		if (it != m_OutgoingTokens.end ())
		{
			if (i2p::util::GetSecondsSinceEpoch () + SSU2_TOKEN_EXPIRATION_THRESHOLD > it->second.second)
			{
				// token expired
				m_OutgoingTokens.erase (it);
				return 0;
			}
			// SSU2 spec, Tokens: a token may only be used once. Java
			// EstablishmentManager.getOutboundToken() removes it as well.
			uint64_t token = it->second.first;
			m_OutgoingTokens.erase (it);
			return token;
		}
		return 0;
	}

	void SSU2Server::RemoveIncomingToken (const boost::asio::ip::udp::endpoint & ep)
	{
		m_IncomingTokens.erase (ep);
	}

	uint64_t SSU2Server::GetIncomingToken (const boost::asio::ip::udp::endpoint & ep)
	{
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		auto it = m_IncomingTokens.find (ep);
		if (it != m_IncomingTokens.end ())
		{
			if (ts + SSU2_TOKEN_EXPIRATION_THRESHOLD <= it->second.second)
				return it->second.first;
			else // token expired
				m_IncomingTokens.erase (it);
		}
		// This path is reachable before the peer is authenticated (token
		// mismatch/SendRetry), so keep the cache bounded against spoofed
		// endpoints.
		uint64_t token = 0;
		if (RAND_bytes ((uint8_t *)&token, sizeof (token)) != 1)
		{
			LogPrint (eLogError, "SSU2: Incoming token randomness unavailable");
			return 0;
		}
		if (!token) token = 1; // token can't be zero
		if (m_IncomingTokens.size () >= SSU2_MAX_INCOMING_TOKENS) EvictIncomingToken (ts);
		m_IncomingTokens.try_emplace (ep, token, uint32_t (ts + SSU2_TOKEN_EXPIRATION_TIMEOUT));
		return token;
	}

	std::pair<uint64_t, uint32_t> SSU2Server::NewIncomingToken (const boost::asio::ip::udp::endpoint & ep)
	{
		const auto error = ep.address ().is_v4 () ? i2p::context.GetError () : i2p::context.GetErrorV6 ();
		if (!m_Capacity.OfferReconnect (error == eRouterErrorSymmetricNAT)
			|| (m_IncomingTokens.size () >= SSU2_MAX_INCOMING_TOKENS && !m_IncomingTokens.contains (ep)))
			return { };
		uint64_t token = 0;
		if (RAND_bytes ((uint8_t *)&token, sizeof (token)) != 1)
		{
			LogPrint (eLogError, "SSU2: New token randomness unavailable");
			return { 0, 0 };
		}
		if (!token) token = 1; // token can't be zero
		uint32_t expires
			= static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch () + SSU2_NEXT_TOKEN_EXPIRATION_TIMEOUT);
		auto [it, inserted] = m_IncomingTokens.try_emplace (ep, token, expires);
		if (!inserted) it->second = { token, expires }; // override
		return it->second;
	}

	std::vector<std::shared_ptr<SSU2Session>> SSU2Server::FindIntroducers (
		int maxNumIntroducers, bool v4, const std::unordered_set<i2p::data::IdentHash> & excluded)
	{
		std::vector<std::shared_ptr<SSU2Session>> ret;
		if (maxNumIntroducers <= 0 || m_Sessions.empty ()) return ret;

		std::vector<std::shared_ptr<SSU2Session>> eligible;
		eligible.reserve (m_Sessions.size () / 2);
		const auto local = transports.IsCheckReserved () ? context.GetSSU2Host (v4) : boost::asio::ip::address ();
		auto ts = i2p::util::GetSecondsSinceEpoch ();
		for (const auto & s : m_Sessions)
		{
			// Publish an introducer only for a session in the same address
			// family as the requested list (Java `cur.isIPv6() == ipv6`). The
			// advertised transport mask can include both families, so it is not
			// enough on its own.
			const auto address = s.second->GetRemoteEndpoint ().address ();
			const bool sessionV4 = address.is_v4 ();
			if (AreSSU2AddressesClose (local, address)) continue;
			if (!s.second->IsEstablished () || !s.second->GetRelayTag () || !s.second->IsOutgoing ()) continue;
			auto identity = s.second->GetRemoteIdentity ();
			if (!identity) continue; // established sessions normally have one
			if (sessionV4 == v4 && ts < s.second->GetCreationTime () + SSU2_TO_INTRODUCER_SESSION_DURATION / 2
				&& !excluded.count (identity->GetIdentHash ()))
				eligible.push_back (s.second);
		}

		if (eligible.size () <= (size_t)maxNumIntroducers)
			return eligible;
		else
			std::sample (eligible.begin (), eligible.end (), std::back_inserter (ret), maxNumIntroducers, m_Rng);
		return ret;
	}

	void SSU2Server::UpdateIntroducers (bool v4)
	{
		uint32_t ts = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		std::list<std::pair<i2p::data::IdentHash, uint32_t>> newList, impliedList;
		auto & introducers = v4 ? m_Introducers : m_IntroducersV6;
		std::unordered_set<i2p::data::IdentHash> excluded;
		for (const auto & [ident, tag] : introducers)
		{
			std::shared_ptr<SSU2Session> session = FindSession (ident);
			if (session) excluded.insert (ident);
			if (session)
			{
				const auto address = session->GetRemoteEndpoint ().address ();
				if (address.is_v4 () == v4 && !IsSSU2TestAddressTooClose (address) && session->IsEstablished ()
					&& session->GetRelayTag () && session->IsOutgoing () && // still session with introducer?
					ts < session->GetCreationTime () + SSU2_TO_INTRODUCER_SESSION_EXPIRATION)
				{
					session->SendKeepAlive ();
					if (ts < session->GetCreationTime () + SSU2_TO_INTRODUCER_SESSION_DURATION)
					{
						newList.push_back ({ ident, session->GetRelayTag () });
						if (tag != session->GetRelayTag ())
						{
							LogPrint (eLogDebug, "SSU2: Introducer session to  ", session->GetIdentHashBase64 (),
								" was replaced. iTag ", tag, "->", session->GetRelayTag ());
							i2p::context.UpdateSSU2Introducer (ident, v4, session->GetRelayTag (),
								session->GetCreationTime () + SSU2_TO_INTRODUCER_SESSION_EXPIRATION);
						}
					}
					else
					{
						impliedList.push_back (
							{ ident, session->GetRelayTag () }); // keep in introducers list, but not publish
						session = nullptr;
					}
				}
				else
					session = nullptr;
			}

			if (!session) i2p::context.RemoveSSU2Introducer (ident, v4);
		}
		int numOldSessions = 0;
		if (newList.size () < SSU2_MAX_NUM_INTRODUCERS)
		{
			auto sessions
				= FindIntroducers (static_cast<int> (SSU2_MAX_NUM_INTRODUCERS - newList.size ()), v4, excluded);
			if (sessions.empty () && !impliedList.empty ())
			{
				ComponentEvent (
					DiagnosticComponent::SSU2, eLogDebug, "SSU2: No new introducers found. Trying to reuse existing");
				for (const auto & it : impliedList)
				{
					auto session = FindSession (it.first);
					if (session)
					{
						if (std::find_if (newList.begin (), newList.end (),
								[&ident = it.first] (const auto & s) { return ident == s.first; })
							== newList.end ())
						{
							sessions.push_back (session);
							numOldSessions++;
						}
					}
				}
				impliedList.clear ();
			}

			for (const auto & it : sessions)
			{
				uint32_t tag = it->GetRelayTag ();
				uint32_t exp = it->GetCreationTime () + SSU2_TO_INTRODUCER_SESSION_EXPIRATION;
				if (!tag || ts >= exp) continue; // don't publish tagless or expired introducer
				const auto address = it->GetRemoteEndpoint ().address ();
				if (address.is_v4 () != v4 || IsSSU2TestAddressTooClose (address)) continue;
				auto identity = it->GetRemoteIdentity ();
				if (!identity) continue;
				i2p::data::RouterInfo::Introducer introducer;
				introducer.iTag = tag;
				introducer.iH = identity->GetIdentHash ();
				introducer.iExp = exp;
				excluded.insert (identity->GetIdentHash ());
				if (i2p::context.AddSSU2Introducer (introducer, v4))
				{
					LogPrint (eLogDebug, "SSU2: Introducer added ", it->GetRelayTag (), " at ",
						i2p::data::GetIdentHashAbbreviation (it->GetRemoteIdentity ()->GetIdentHash ()));
					newList.push_back ({ it->GetRemoteIdentity ()->GetIdentHash (), tag });
					it->SendKeepAlive ();
					if (newList.size () >= SSU2_MAX_NUM_INTRODUCERS) break;
				}
			}
		}
		introducers = newList;

		if (introducers.size () < SSU2_MAX_NUM_INTRODUCERS || numOldSessions)
		{
			// we need to create more sessions with relay tag

			// exclude all existing sessions
			excluded.clear ();
			{
				std::lock_guard<std::mutex> l (m_SessionsByRouterHashMutex);
				for (const auto & [ident, s] : m_SessionsByRouterHash) excluded.insert (ident);
			}

			// session about to expire are not counted
			for (auto i = introducers.size (); i < SSU2_MAX_NUM_INTRODUCERS + numOldSessions; i++)
			{
				auto introducer = i2p::data::netdb.GetRandomSSU2Introducer (v4, excluded);
				if (introducer)
				{
					auto address = introducer->SelectAddress (
						v4 ? i2p::data::RouterInfo::eSSU2V4 : i2p::data::RouterInfo::eSSU2V6);
					excluded.insert (introducer->GetIdentHash ());
					if (address && !IsSSU2TestAddressTooClose (address->host)) CreateSession (introducer, address);
				}
				else
				{
					ComponentEvent (DiagnosticComponent::SSU2, eLogDebug, "SSU2: Can't find more introducers");
					break;
				}
			}
		}
		introducers.splice (introducers.end (), impliedList); // insert non-published, but non-expired introducers back
	}

	void SSU2Server::ScheduleIntroducersUpdateTimer ()
	{
		if (m_IsPublished)
		{
			m_IntroducersUpdateTimer.expires_after (
				std::chrono::seconds (SSU2_KEEP_ALIVE_INTERVAL + m_Rng () % SSU2_KEEP_ALIVE_INTERVAL_VARIANCE));
			m_IntroducersUpdateTimer.async_wait (BindRunTimer (&SSU2Server::HandleIntroducersUpdateTimer, true));
		}
	}

	void SSU2Server::RescheduleIntroducersUpdateTimer ()
	{
		if (m_TimerRun && m_IsPublished)
		{
			m_IntroducersUpdateTimer.cancel ();
			i2p::context.ClearSSU2Introducers (true);
			m_Introducers.clear ();
			m_IntroducersUpdateTimer.expires_after (
				std::chrono::seconds ((SSU2_KEEP_ALIVE_INTERVAL + m_Rng () % SSU2_KEEP_ALIVE_INTERVAL_VARIANCE) / 2));
			m_IntroducersUpdateTimer.async_wait (BindRunTimer (&SSU2Server::HandleIntroducersUpdateTimer, true));
		}
	}

	void SSU2Server::ScheduleIntroducersUpdateTimerV6 ()
	{
		if (m_IsPublished)
		{
			m_IntroducersUpdateTimerV6.expires_after (
				std::chrono::seconds (SSU2_KEEP_ALIVE_INTERVAL + m_Rng () % SSU2_KEEP_ALIVE_INTERVAL_VARIANCE));
			m_IntroducersUpdateTimerV6.async_wait (BindRunTimer (&SSU2Server::HandleIntroducersUpdateTimer, false));
		}
	}

	void SSU2Server::RescheduleIntroducersUpdateTimerV6 ()
	{
		if (m_TimerRun && m_IsPublished)
		{
			m_IntroducersUpdateTimerV6.cancel ();
			i2p::context.ClearSSU2Introducers (false);
			m_IntroducersV6.clear ();
			m_IntroducersUpdateTimerV6.expires_after (
				std::chrono::seconds ((SSU2_KEEP_ALIVE_INTERVAL + m_Rng () % SSU2_KEEP_ALIVE_INTERVAL_VARIANCE) / 2));
			m_IntroducersUpdateTimerV6.async_wait (BindRunTimer (&SSU2Server::HandleIntroducersUpdateTimer, false));
		}
	}

	void SSU2Server::HandleIntroducersUpdateTimer (const boost::system::error_code & ecode, bool v4)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			// timeout expired
			if (v4)
			{
				if (i2p::context.GetTesting ())
				{
					// we still don't know if we need introducers
					ScheduleIntroducersUpdateTimer ();
					return;
				}
				if (i2p::context.GetStatus () != eRouterStatusFirewalled)
				{
					// we don't need introducers
					i2p::context.ClearSSU2Introducers (true);
					m_Introducers.clear ();
					return;
				}
				// we are firewalled
				auto addr = i2p::context.GetRouterInfo ().GetSSU2V4Address ();
				if (addr && addr->ssu && !addr->ssu->HasIntroducers ()) i2p::context.SetUnreachable (true, false); // v4

				UpdateIntroducers (true);
				ScheduleIntroducersUpdateTimer ();
			}
			else
			{
				if (i2p::context.GetTestingV6 ())
				{
					// we still don't know if we need introducers
					ScheduleIntroducersUpdateTimerV6 ();
					return;
				}
				if (i2p::context.GetStatusV6 () != eRouterStatusFirewalled)
				{
					// we don't need introducers
					i2p::context.ClearSSU2Introducers (false);
					m_IntroducersV6.clear ();
					return;
				}
				// we are firewalled
				auto addr = i2p::context.GetRouterInfo ().SelectAddress (i2p::data::RouterInfo::eSSU2V6);
				if (addr && addr->ssu && !addr->ssu->HasIntroducers ()) i2p::context.SetUnreachable (false, true); // v6

				UpdateIntroducers (false);
				ScheduleIntroducersUpdateTimerV6 ();
			}
		}
	}

	bool SSU2Server::AEADChaCha20Poly1305Encrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
		const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len)
	{
		return m_Encryptor.Encrypt (msg, msgLen, ad, adLen, key, nonce, buf, len);
	}

	bool SSU2Server::AEADChaCha20Poly1305Decrypt (const uint8_t * msg, size_t msgLen, const uint8_t * ad, size_t adLen,
		const uint8_t * key, const uint8_t * nonce, uint8_t * buf, size_t len)
	{
		return m_Decryptor.Decrypt (msg, msgLen, ad, adLen, key, nonce, buf, len);
	}

	void SSU2Server::ChaCha20 (
		const uint8_t * msg, size_t msgLen, const uint8_t * key, const uint8_t * nonce, uint8_t * out)
	{
		m_ChaCha20 (msg, msgLen, key, nonce, out);
	}

	void SSU2Server::SetVersion (int version)
	{
#if OPENSSL_PQ
		// Version 3/4 selects ML-KEM-512/768. Do not advertise a parameter
		// set that the active provider cannot create, including a
		// provider-enabled OpenSSL build where ML-KEM was disabled at
		// runtime. Cascade 4 -> 3 when only the smaller parameter set is
		// usable.
		const int selected = i2p::crypto::HighestSupportedPQVersion (version, 4);
		m_Version = selected ? selected : 2;
#else
		(void)version;
		m_Version = 2;
#endif
	}

	bool SSU2Server::SendThroughProxy (const uint8_t * header, size_t headerLen, const uint8_t * headerX,
		size_t headerXLen, const uint8_t * payload, size_t payloadLen, const boost::asio::ip::udp::endpoint & to)
	{
		if (!to.port () || !IsProxyUnicast (to.address ())) return false;
		// Build the SOCKS5 UDP header locally. Each control attempt
		// owns separate handshake bytes on the receive service; the
		// SSU2 send thread never mutates those bytes.
		uint8_t udpRequestHeader[SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE];
		memset (udpRequestHeader, 0, 3); // RSV
		size_t requestHeaderSize = 0;
		if (to.address ().is_v6 ())
		{
			udpRequestHeader[3] = SOCKS5_ATYP_IPV6;
			memcpy (udpRequestHeader + 4, to.address ().to_v6 ().to_bytes ().data (), 16);
			requestHeaderSize = SOCKS5_UDP_IPV6_REQUEST_HEADER_SIZE;
		}
		else
		{
			udpRequestHeader[3] = SOCKS5_ATYP_IPV4;
			memcpy (udpRequestHeader + 4, to.address ().to_v4 ().to_bytes ().data (), 4);
			requestHeaderSize = SOCKS5_UDP_IPV4_REQUEST_HEADER_SIZE;
		}
		htobe16buf (udpRequestHeader + requestHeaderSize - 2, to.port ());

		const auto room = SSU2_MAX_PACKET_SIZE - requestHeaderSize;
		if (headerLen > room || headerXLen > room - headerLen || payloadLen > room - headerLen - headerXLen
			|| (headerLen && !header) || (headerXLen && !headerX) || (payloadLen && !payload))
			return false;
		std::vector<boost::asio::const_buffer> bufs;
		bufs.push_back (boost::asio::buffer (udpRequestHeader, requestHeaderSize));
		bufs.push_back (boost::asio::buffer (header, headerLen));
		if (headerX) bufs.push_back (boost::asio::buffer (headerX, headerXLen));
		bufs.push_back (boost::asio::buffer (payload, payloadLen));

		boost::system::error_code ec;
		{
			std::lock_guard socketLock (m_SocketMutex);
			if (!m_ProxyRelayEndpoint) return false;
			// The relay family is independent of the encapsulated peer.
			ProxySocket (m_ProxyRelayEndpoint).send_to (bufs, *m_ProxyRelayEndpoint, 0, ec);
		}
		if (!ec)
			i2p::transport::transports.UpdateSentBytes (headerLen + headerXLen + payloadLen);
		else
			LogPrint (eLogError, "SSU2: Send exception: ", ec.message (), " to ", to);
		return !ec;
	}

	std::optional<SSU2Server::ProxyDatagram> SSU2Server::DecodeProxyDatagram (Packet & packet) const
	{
		// The queue can outlive an association. Admit each packet against
		// its original relay before passing any payload to SSU2.
		if (!IsCurrentProxyRelay (packet.relay) || packet.from != *packet.relay) return std::nullopt;
		if (packet.len > SSU2_MAX_PACKET_SIZE || packet.len < 4) return std::nullopt;
		const std::span<uint8_t> bytes (packet.buf, packet.len);
		if (bytes[0] || bytes[1] || bytes[2]) return std::nullopt; // RSV and FRAG
		const auto size = ProxyHeaderSize (bytes[3]);
		if (!size || bytes.size () < size + SSU2_MIN_RECEIVED_PACKET_SIZE) return std::nullopt;
		const auto source = DecodeProxyEndpoint (bytes.first (size));
		if (!source) return std::nullopt;
		return ProxyDatagram { *source, bytes.subspan (size) };
	}

	void SSU2Server::RetireProxyAttempt (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		if (!attempt) return;
		boost::system::error_code ignored;
		if (attempt->socket) attempt->socket->close (ignored);
		// Destroying these disposable timers cancels their pending waits.
		// No throwing cancel() may escape destructor-driven retirement.
		// Operation handlers retain inert buffers, not executor wrappers;
		// attempt authority still rejects already-queued completions.
		attempt->socket.reset ();
		attempt->deadline.reset ();
		attempt->retry.reset ();
	}

	void SSU2Server::RevokeProxyAuthority ()
	{
		auto authority = m_ProxyAuthority;
		std::shared_ptr<ProxyAttempt> retired;
		{
			std::lock_guard admission (authority->mutex);
			authority->owner = nullptr;
			retired = std::move (authority->current);
			CloseProxySocket ();
		}
		// No admitted callback can touch this attempt after revocation.
		// Final operation/state destruction happens outside the gate.
		RetireProxyAttempt (retired);
	}

	void SSU2Server::ConnectToProxy ()
	{
		std::lock_guard admission (m_ProxyAuthority->mutex);
		if (m_ProxyAuthority->owner) ConnectToProxyLocked ();
	}

	void SSU2Server::ConnectToProxyLocked ()
	{
		if (!m_ProxyEndpoint) return;
		CloseProxySocket ();
		auto slot = std::find_if (m_ProxyAttempts.begin (), m_ProxyAttempts.end (),
			[] (const auto & previous) { return previous.expired (); });
		if (slot == m_ProxyAttempts.end ())
		{
			auto previous = std::move (m_ProxyAuthority->current);
			RetireProxyAttempt (previous);
			LogPrint (eLogError, "SSU2: Too many undrained proxy attempts");
			return;
		}
		auto attempt = std::make_shared<ProxyAttempt> (m_ReceiveService.GetService ());
		*slot = attempt;
		auto previous = std::exchange (m_ProxyAuthority->current, attempt);
		RetireProxyAttempt (previous);
		try
		{
			ScheduleProxyHandshakeDeadline (attempt);
			attempt->socket->async_connect (*m_ProxyEndpoint,
				MakeProxyHandler (attempt,
					[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error)
					{
						if (error)
						{
							LogPrint (eLogError, "SSU2: Proxy connection failed: ", error.message ());
							owner.ReconnectToProxy (current);
						}
						else
							owner.HandshakeWithProxy (current);
					}));
		}
		catch (...)
		{
			m_ProxyAuthority->current.reset ();
			RetireProxyAttempt (attempt);
			throw;
		}
	}

	void SSU2Server::ScheduleProxyHandshakeDeadline (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		attempt->deadline->expires_after (std::chrono::seconds (SSU2_PROXY_HANDSHAKE_TIMEOUT));
		attempt->deadline->async_wait (MakeProxyHandler (attempt,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error)
			{
				if (error || current->handshakeComplete) return;
				LogPrint (eLogError, "SSU2: Proxy handshake deadline");
				owner.ReconnectToProxy (current);
			}));
	}

	void SSU2Server::CancelProxyHandshakeDeadline (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		// The handshake-complete flag rejects an already-queued success.
		// Timer destruction cancels pending waits without throwing cancel().
		attempt->deadline.reset ();
	}

	void SSU2Server::TransferProxyBytes (const std::shared_ptr<ProxyAttempt> & attempt, size_t size, size_t offset,
		bool write, ProxyCompletion completion)
	{
		// Only basic socket operations retain these bytes. Every
		// partial completion checks attempt authority before accessing
		// the wrapper again; closing and destroying a retired wrapper
		// is therefore safe.
		if (size > attempt->handshake.size () || offset >= size)
		{
			completion (*this, attempt, boost::asio::error::invalid_argument, offset);
			return;
		}
		auto handler = MakeProxyHandler (attempt,
			[size, offset, write, completion = std::move (completion)] (SSU2Server & owner, const auto & current,
				const boost::system::error_code & error, size_t transferred) mutable
			{
				if (error || !transferred || transferred > size - offset)
				{
					completion (owner, current, error ? error : boost::asio::error::eof, offset);
					return;
				}
				if (offset + transferred < size)
					owner.TransferProxyBytes (current, size, offset + transferred, write, std::move (completion));
				else
					completion (owner, current, { }, size);
			});
		auto buffer = boost::asio::buffer (attempt->handshake.data () + offset, size - offset);
		if (write)
			attempt->socket->async_write_some (buffer, std::move (handler));
		else
			attempt->socket->async_read_some (buffer, std::move (handler));
	}

	void SSU2Server::HandshakeWithProxy (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		attempt->handshake[0] = SOCKS5_VER;
		attempt->handshake[1] = 1;
		attempt->handshake[2] = 0; // No authentication is offered.
		TransferProxyBytes (attempt, 3, 0, true,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t)
			{
				if (error)
					owner.ReconnectToProxy (current);
				else
					owner.ReadHandshakeWithProxyReply (current);
			});
	}

	void SSU2Server::ReadHandshakeWithProxyReply (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		TransferProxyBytes (attempt, 2, 0, false,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t)
			{ owner.HandleProxyMethodReply (current, error); });
	}

	void SSU2Server::HandleProxyMethodReply (
		const std::shared_ptr<ProxyAttempt> & attempt, const boost::system::error_code & error)
	{
		if (error)
			ReconnectToProxy (attempt);
		else if (attempt->handshake[0] == SOCKS5_VER && !attempt->handshake[1])
			SendUDPAssociateRequest (attempt);
		else
		{
			// Refused methods retire their deadline without retry.
			LogPrint (eLogError, "SSU2: Invalid proxy method reply");
			m_ProxyAuthority->current.reset ();
			RetireProxyAttempt (attempt);
		}
	}

	void SSU2Server::SendUDPAssociateRequest (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		// The UDP endpoint is unknown until the proxy selects its relay.
		// Request a wildcard in the family of the TCP control connection.
		attempt->handshake.fill (0);
		attempt->handshake[0] = SOCKS5_VER;
		attempt->handshake[1] = SOCKS5_CMD_UDP_ASSOCIATE;
		attempt->handshake[3] = m_ProxyEndpoint->address ().is_v6 () ? SOCKS5_ATYP_IPV6 : SOCKS5_ATYP_IPV4;
		TransferProxyBytes (attempt, ProxyHeaderSize (attempt->handshake[3]), 0, true,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t)
			{
				if (error)
					owner.ReconnectToProxy (current);
				else
					owner.ReadUDPAssociateReply (current);
			});
	}

	void SSU2Server::ReadUDPAssociateReply (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		// Keep the original deadline and attempt across both exact reads.
		TransferProxyBytes (attempt, 4, 0, false,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t)
			{
				const auto size = ProxyHeaderSize (current->handshake[3]);
				if (error || current->handshake[0] != SOCKS5_VER || current->handshake[1]
					|| current->handshake[2] || !size)
				{
					owner.ReconnectToProxy (current);
					return;
				}
				owner.ReadUDPAssociateEndpoint (current, size);
			});
	}

	void SSU2Server::ReadUDPAssociateEndpoint (const std::shared_ptr<ProxyAttempt> & attempt, size_t size)
	{
		TransferProxyBytes (attempt, size, 4, false,
			[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t bytes)
			{
				if (error)
				{
					owner.ReconnectToProxy (current);
					return;
				}
				const auto endpoint = DecodeProxyEndpoint (
					{ current->handshake.data (), bytes }, owner.m_ProxyEndpoint->address ());
				if (!endpoint)
				{
					owner.ReconnectToProxy (current);
					return;
				}
				const auto relay = std::make_shared<const boost::asio::ip::udp::endpoint> (*endpoint);
				if (!owner.OpenProxySocket (relay))
				{
					owner.ReconnectToProxy (current);
					return;
				}
				try
				{
					owner.Receive (owner.ProxySocket (relay), relay);
					owner.ReadUDPAssociateSocket (current);
				}
				catch (...)
				{
					owner.ReconnectToProxy (current);
					throw;
				}
				current->handshakeComplete = true;
				owner.CancelProxyHandshakeDeadline (current);
			});
	}

	void SSU2Server::ReadUDPAssociateSocket (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		attempt->socket->async_read_some (boost::asio::buffer (attempt->drain),
			MakeProxyHandler (attempt,
				[] (SSU2Server & owner, const auto & current, const boost::system::error_code & error, size_t)
				{
					if (error)
						owner.ReconnectToProxy (current);
					else
						owner.ReadUDPAssociateSocket (current);
				}));
	}

	void SSU2Server::ReconnectToProxy (const std::shared_ptr<ProxyAttempt> & attempt)
	{
		CloseProxySocket ();
		RetireProxyAttempt (attempt);
		attempt->retrying = true;
		attempt->retry = std::make_unique<boost::asio::steady_timer> (m_ReceiveService.GetService ());
		attempt->retry->expires_after (std::chrono::seconds (SSU2_PROXY_CONNECT_RETRY_TIMEOUT));
		attempt->retry->async_wait (MakeProxyHandler (
			attempt,
			[] (SSU2Server & owner, const auto &, const boost::system::error_code & error)
			{
				if (!error) owner.ConnectToProxyLocked ();
			},
			true));
	}

	bool SSU2Server::SetProxy (const std::string & address, uint16_t port)
	{
		if (IsRunning () || m_Network || address.find ('\0') != std::string::npos
			|| address.find ('%') != std::string::npos)
			return false;
		boost::system::error_code ecode;
		auto addr = boost::asio::ip::make_address (address, ecode);
		if (!ecode && IsProxyUnicast (addr) && port)
		{
			m_ProxyEndpoint = std::make_unique<boost::asio::ip::tcp::endpoint> (addr, port);
			m_IsThroughProxy = true;
		}
		else
		{
			if (ecode) LogPrint (eLogError, "SSU2: Invalid proxy address: ", ecode.message ());
			return false;
		}
		return true;
	}
}
}

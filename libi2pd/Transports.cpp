/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Transports.
 *
 * Implements transport startup and shutdown, peer and session
 * management, message queueing with retry, ban-list maintenance,
 * bandwidth sampling and the X25519 key supplier, together with
 * periodic peer tests and RouterInfo updates.
 *
 */

#include <algorithm>
#include <set>
#include <boost/algorithm/string.hpp> // for boost::to_lower
#include "Log.h"
#include "Crypto.h"
#include "Random.h"
#include "Timestamp.h"
#include "MemoryPressure.h"
#include "RouterContext.h"
#include "RouterEvents.h"
#include "I2NPProtocol.h"
#include "NetDb.hpp"
#include "Tunnel.h"
#include "Transports.h"
#include "TransportConnector.h"
#include "PostQuantum.h"
#include "SSU2OutOfSession.h"
#include "Config.h"
#include "Profiling.h"
#include "Blocklist.h"
#include "util.h"

using namespace i2p::data;

namespace i2p::util
{
MemoryPressure & RouterMemoryPressure () noexcept
{
	static MemoryPressure state;
	return state;
}
}

namespace i2p
{
namespace transport
{
	namespace
	{
		// Mirror TransportConnectContext's address selection so an operator
		// blocklist entry can skip a single blocked transport without
		// dropping a router that is still reachable through an unblocked
		// address.
		std::shared_ptr<const i2p::data::RouterInfo::Address> GetConnectAddress (
			const i2p::data::RouterInfo & router, i2p::data::RouterInfo::SupportedTransports transport)
		{
			switch (transport)
			{
			case i2p::data::RouterInfo::eNTCP2V4: return router.GetPublishedNTCP2V4Address ();
			case i2p::data::RouterInfo::eNTCP2V6: return router.GetPublishedNTCP2V6Address ();
			case i2p::data::RouterInfo::eSSU2V4: return router.GetSSU2V4Address ();
			case i2p::data::RouterInfo::eSSU2V6: return router.SelectAddress (i2p::data::RouterInfo::eSSU2V6);
			case i2p::data::RouterInfo::eNTCP2V6Mesh: return router.GetYggdrasilAddress ();
			default: return nullptr;
			}
		}

		bool HybridAddress (const RouterInfo::Address & address, int version)
		{
#if OPENSSL_PQ
			if (version <= 2) return false;
			if (address.IsNTCP2 ()) return address.v > 2 && crypto::CanPublishPQ (address.v);
			for (int v = std::min (version, 4); v >= 3; --v)
				if (address.SupportsSSU2Version (v) && crypto::CanPublishPQ (v)) return true;
#else
			(void)address;
			(void)version;
#endif
			return false;
		}
	} // namespace
	X25519KeysPairSupplier::X25519KeysPairSupplier (int size)
		: m_QueueSize (size > 0 ? static_cast<size_t> (size) : 0)
	{
	}

	X25519KeysPairSupplier::~X25519KeysPairSupplier ()
	{
		Stop ();
	}

	void X25519KeysPairSupplier::Start ()
	{
		if (!m_QueueSize || m_Thread.joinable ()) return;
		std::lock_guard lock (m_AcquiredMutex);
		m_Thread = std::jthread ([this] (std::stop_token token) { Run (token); });
		m_AcceptReturns = true;
	}

	void X25519KeysPairSupplier::Stop ()
	{
		if (m_Thread.joinable ()) m_Thread.request_stop ();
		m_Acquired.notify_all ();
		if (m_Thread.joinable ()) m_Thread.join ();
		decltype (m_Queue) retired;
		{
			std::lock_guard lock (m_AcquiredMutex);
			m_AcceptReturns = false;
			retired.swap (m_Queue);
		}
	}

	void X25519KeysPairSupplier::Run (std::stop_token token)
	{
		i2p::util::SetThreadName ("Ephemerals");
		try
		{
			while (!token.stop_requested ())
			{
				{
					std::unique_lock lock (m_AcquiredMutex);
					if (!m_Acquired.wait (lock, token, [this] { return m_Queue.size () < m_QueueSize; })) break;
				}
				// Generate outside the queue lock. A concurrent return
				// may already have filled the last slot.
				auto pair = std::make_shared<i2p::crypto::X25519Keys> ();
				if (!pair->GenerateKeys ())
				{
					// A failed provider leaves the queue empty. A plain
					// wait for available space would spin indefinitely.
					std::unique_lock lock (m_AcquiredMutex);
					m_Acquired.wait_for (lock, token, std::chrono::seconds (1), [] { return false; });
					continue;
				}
				std::lock_guard lock (m_AcquiredMutex);
				if (m_Queue.size () < m_QueueSize) m_Queue.emplace_back (std::move (pair));
			}
		}
		catch (const std::bad_alloc &)
		{
			i2p::util::RouterMemoryPressure ().AllocationFailed ();
		}
	}

	std::shared_ptr<i2p::crypto::X25519Keys> X25519KeysPairSupplier::Generate (
		bool (*generate) (i2p::crypto::X25519Keys &))
	{
		for (int attempt = 0; attempt < 4; ++attempt)
		{
			auto pair = std::make_shared<i2p::crypto::X25519Keys> ();
			if (generate (*pair) && pair->HasPrivateKey ()) return pair;
		}
		return nullptr;
	}

	std::shared_ptr<i2p::crypto::X25519Keys> X25519KeysPairSupplier::Acquire ()
	{
		std::shared_ptr<i2p::crypto::X25519Keys> pair;
		{
			std::lock_guard lock (m_AcquiredMutex);
			if (!m_Queue.empty ())
			{
				pair = std::move (m_Queue.front ());
				m_Queue.pop_front ();
			}
		}
		if (pair)
		{
			m_Acquired.notify_one ();
			return pair;
		}
		return Generate ([] (i2p::crypto::X25519Keys & key) { return key.GenerateKeys (); });
	}

	void X25519KeysPairSupplier::Return (std::shared_ptr<i2p::crypto::X25519Keys> pair)
	{
		if (!pair || pair.use_count () != 1 || !pair->HasPrivateKey ()) return;
		std::lock_guard lock (m_AcquiredMutex);
		if (m_AcceptReturns && m_Queue.size () < 2 * m_QueueSize) m_Queue.emplace_back (std::move (pair));
	}

	void Peer::UpdateParams (std::shared_ptr<const i2p::data::RouterInfo> routerInfo)
	{
		if (routerInfo)
		{
			isHighBandwidth = routerInfo->IsHighBandwidth ();
			isEligible = (bool)routerInfo->GetCompatibleTransports (true) && // reachable
				routerInfo->GetCongestion () < i2p::data::RouterInfo::eHighCongestion
				&& // accepts tunnel and not overloaded
				routerInfo->IsECIES () && routerInfo->GetVersion () >= NETDB_MIN_HIGHBANDWIDTH_VERSION; // not too old
		}
	}

	Transports transports;

	Transports::Transports ()
		: m_IsOnline (true)
		, m_IsRunning (false)
		, m_IsNAT (true)
		, m_CheckReserved (true)
		, m_X25519KeysPairSupplier (NUM_X25519_PRE_GENERATED_KEYS)
		, m_TotalSentBytes (0)
		, m_TotalReceivedBytes (0)
		, m_TotalTransitTransmittedBytes (0)
		, m_InBandwidth (0)
		, m_OutBandwidth (0)
		, m_TransitBandwidth (0)
		, m_InBandwidth15s (0)
		, m_OutBandwidth15s (0)
		, m_TransitBandwidth15s (0)
		, m_InBandwidth5m (0)
		, m_OutBandwidth5m (0)
		, m_TransitBandwidth5m (0)
		, m_Rng (i2p::util::GetRngSeed ())
	{
		// Session teardown can report profile updates during destruction.
		i2p::data::PrepareProfilesRuntime ();
	}

	Transports::~Transports ()
	{
		Stop ();
		if (m_Service)
		{
			// timers must go before the io_context they are bound to
			m_PeerCleanupTimer.reset ();
			m_PeerTestTimer.reset ();
			m_UpdateBandwidthTimer.reset ();
			m_BanListCleanupTimer.reset ();
			m_Work.reset ();
			m_Service.reset ();
		}
	}

	void Transports::Start (bool enableNTCP2, bool enableSSU2, std::shared_ptr<DatagramTransport> network,
		std::shared_ptr<StreamTransport> stream)
	{
		// Recheck at the point of use as embedders may change options after
		// Finalize(). Direct transport workers cannot implement a proxy.
		using i2p::config::RouterTransport;
		using i2p::config::TransportProxy;
		const auto tcpProxy = enableNTCP2 ? TransportProxy::Read (RouterTransport::NTCP2) : TransportProxy { };
		const auto udpProxy = enableSSU2 ? TransportProxy::Read (RouterTransport::SSU2) : TransportProxy { };
		if (!tcpProxy || !udpProxy
			|| ((stream || i2p::context.SupportsMesh ()) && tcpProxy->kind != TransportProxy::Kind::Direct)
			|| (network && udpProxy->kind != TransportProxy::Kind::Direct))
		{
			LogPrint (eLogCritical, "Transports: Invalid or incompatible transport proxy configuration");
			return;
		}
		bool expected = false;
		if (!m_IsRunning.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
			return; // Start/Stop are single lifecycle calls; never replace a live thread
		i2p::util::SealInitialClock ();
		uint32_t inRate = 0, outRate = 0;
		i2p::config::GetOption ("transport.inboundkib", inRate);
		i2p::config::GetOption ("transport.outboundkib", outRate);
		const auto burst = i2p::config::TransportBurstKiB ();
		m_InBudget.Reset (inRate, burst);
		m_OutBudget.Reset (outRate, burst);
		if (m_Thread)
		{
			// A previous self-stop may have left a joinable worker. Join it
			// before replacing the thread object.
			if (m_Thread->joinable () && m_Thread->get_id () != std::this_thread::get_id ())
				m_Thread->join ();
			else if (m_Thread->joinable ())
				m_Thread->detach ();
			m_Thread.reset ();
		}
		if (!m_Service)
		{
			m_Service = std::make_shared<boost::asio::io_context> ();
			m_Work = std::make_unique<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> (
				m_Service->get_executor ());
			m_PeerCleanupTimer = std::make_unique<boost::asio::steady_timer> (*m_Service);
			m_PeerTestTimer = std::make_unique<boost::asio::steady_timer> (*m_Service);
			m_UpdateBandwidthTimer = std::make_unique<boost::asio::steady_timer> (*m_Service);
			m_BanListCleanupTimer = std::make_unique<boost::asio::steady_timer> (*m_Service);
		}
		else if (m_Service->stopped ())
			m_Service->restart (); // Android daemon restart and explicit Stop/Start

		bool ipv4;
		i2p::config::GetOption ("ipv4", ipv4);
		bool ipv6;
		i2p::config::GetOption ("ipv6", ipv6);
		i2p::config::GetOption ("nat", m_IsNAT);
		{
			std::lock_guard lock (m_PeersMutex);
			m_PeerEvents = std::make_shared<PeerEventTarget> (*this);
		}
		m_X25519KeysPairSupplier.Start ();
		// Publish the generation before any deferred handler of the previous
		// instance can run again (the io_context below is restarted, not
		// rebuilt, so its queued handlers survive Stop()).
		m_RunGeneration.fetch_add (1, std::memory_order_acq_rel);
		for (auto & slot : m_TestRequest) slot.store (0);
		for (auto & slot : m_LastTest) slot.store (0);
		m_PeerTestSelections.Reset ();
		m_Connectivity.Reset ();
		m_SelectedNTCP2 = m_SelectedSSU2 = m_SelectedMesh = 0;
		m_Reused = m_CapacityFallback = m_Saturated = 0;
		int ntcp2version = 2, ssu2version = 2;
#if OPENSSL_PQ
		i2p::config::GetOption ("ntcp2.version", ntcp2version);
#ifdef LIBRESSL_VERSION_NUMBER
		if (ntcp2version == 3) ntcp2version = 2; // ML-KEM-512 is unavailable
#endif
		i2p::config::GetOption ("ssu2.version", ssu2version);
#ifdef LIBRESSL_VERSION_NUMBER
		if (ssu2version == 3) ssu2version = 2; // ML-KEM-512 is unavailable
#endif
#endif
		// create NTCP2. TODO: move to acceptor
		if (enableNTCP2 || i2p::context.SupportsMesh ())
		{
			m_NTCP2Server = std::make_unique<NTCP2Server> ();
			m_NTCP2Server->SetStreamTransport (std::move (stream));
			m_HasNTCP2.store (true, std::memory_order_release);
			if (tcpProxy->kind != TransportProxy::Kind::Direct)
			{
				const auto type = tcpProxy->kind == TransportProxy::Kind::Http
					? NTCP2Server::eHTTPProxy : NTCP2Server::eSocksProxy;
				if (!m_NTCP2Server->UseProxy (type, tcpProxy->host, tcpProxy->port, tcpProxy->user, tcpProxy->password))
				{
					LogPrint (eLogCritical, "Transports: NTCP2 proxy unavailable");
					Stop ();
					return;
				}
				i2p::context.SetStatus (eRouterStatusProxy);
				if (ipv6) i2p::context.SetStatusV6 (eRouterStatusProxy);
			}
			m_NTCP2Server->SetVersion (ntcp2version);
		}

		// create SSU2 server
		if (enableSSU2)
		{
			m_SSU2Server = std::make_unique<SSU2Server> ();
			m_SSU2Server->SetNetworkTransport (std::move (network));
			m_HasSSU2.store (true, std::memory_order_release);
			m_SSU2Server->SetVersion (ssu2version);
			if (udpProxy->kind != TransportProxy::Kind::Direct)
			{
				if (!m_SSU2Server->SetProxy (udpProxy->host, udpProxy->port))
				{
					LogPrint (eLogCritical, "Transports: SSU2 proxy configuration rejected");
					Stop ();
					return;
				}
				i2p::context.SetStatus (eRouterStatusProxy);
				if (ipv6) i2p::context.SetStatusV6 (eRouterStatusProxy);
			}
		}

		// bind to interfaces
		if (ipv4)
		{
			std::string address;
			i2p::config::GetOption ("address4", address);
			if (!address.empty ())
			{
				boost::system::error_code ec;
				auto addr = boost::asio::ip::make_address (address, ec);
				if (!ec)
				{
					if (m_NTCP2Server) m_NTCP2Server->SetLocalAddress (addr);
					if (m_SSU2Server) m_SSU2Server->SetLocalAddress (addr);
				}
			}

			if (enableSSU2)
			{
				uint16_t mtu;
				i2p::config::GetOption ("ssu2.mtu4", mtu);
				if (mtu)
				{
					if (mtu < (int)SSU2_MIN_PACKET_SIZE) mtu = SSU2_MIN_PACKET_SIZE;
					if (mtu > (int)SSU2_MAX_PACKET_SIZE) mtu = SSU2_MAX_PACKET_SIZE;
					i2p::context.SetMTU (mtu, true);
				}
			}
		}

		if (ipv6)
		{
			std::string address;
			i2p::config::GetOption ("address6", address);
			if (!address.empty ())
			{
				boost::system::error_code ec;
				auto addr = boost::asio::ip::make_address (address, ec);
				if (!ec)
				{
					if (m_NTCP2Server) m_NTCP2Server->SetLocalAddress (addr);
					if (m_SSU2Server) m_SSU2Server->SetLocalAddress (addr);
				}
			}

			if (enableSSU2)
			{
				uint16_t mtu;
				i2p::config::GetOption ("ssu2.mtu6", mtu);
				if (mtu)
				{
					if (mtu < (int)SSU2_MIN_PACKET_SIZE) mtu = SSU2_MIN_PACKET_SIZE;
					if (mtu > (int)SSU2_MAX_PACKET_SIZE) mtu = SSU2_MAX_PACKET_SIZE;
					i2p::context.SetMTU (mtu, false);
				}
			}
		}

		bool ygg;
		i2p::config::GetOption ("meshnets.yggdrasil", ygg);
		if (ygg)
		{
			std::string address;
			i2p::config::GetOption ("meshnets.yggaddress", address);
			if (!address.empty ())
			{
				boost::system::error_code ec;
				auto addr = boost::asio::ip::make_address (address, ec);
				if (!ec && m_NTCP2Server && i2p::util::net::IsYggdrasilAddress (addr))
					m_NTCP2Server->SetLocalAddress (addr);
			}
		}

		uint64_t ts = i2p::util::GetMillisecondsSinceEpoch ();
		// Totals survive restart. Seed every window from one snapshot
		// so the previous run is never billed as new traffic.
		const auto received = m_TotalReceivedBytes.load ();
		const auto sent = m_TotalSentBytes.load ();
		const auto forwarded = m_TotalTransitTransmittedBytes.load ();
		for (int i = 0; i < TRAFFIC_SAMPLE_COUNT; i++)
		{
			m_TrafficSamples[i].Timestamp = ts - (TRAFFIC_SAMPLE_COUNT - i - 1) * 1000;
			m_TrafficSamples[i].TotalReceivedBytes = received;
			m_TrafficSamples[i].TotalSentBytes = sent;
			m_TrafficSamples[i].TotalTransitTransmittedBytes = forwarded;
		}
		m_TrafficSamplePtr = TRAFFIC_SAMPLE_COUNT - 1;
		m_History.Reset ();
		m_InBandwidth = m_OutBandwidth = m_TransitBandwidth = 0;
		m_InBandwidth15s = m_OutBandwidth15s = m_TransitBandwidth15s = 0;
		m_InBandwidth5m = m_OutBandwidth5m = m_TransitBandwidth5m = 0;

		// Every member a handler can observe (both servers, the bound
		// addresses and the MTU) is published before the transports thread
		// exists. A handler left over from the previous instance therefore
		// never races the unique_ptr assignment or reads a half configured
		// server.
		m_Thread = std::make_unique<std::thread> (std::bind (&Transports::Run, this));

		// start servers
		if (m_NTCP2Server) m_NTCP2Server->Start ();
		if (m_SSU2Server) m_SSU2Server->Start ();
		if (m_SSU2Server) DetectExternalIP ();

		m_PeerCleanupTimer->expires_after (std::chrono::seconds (5 * SESSION_CREATION_TIMEOUT));
		m_PeerCleanupTimer->async_wait (BindRunTimer (&Transports::HandlePeerCleanupTimer));

		m_UpdateBandwidthTimer->expires_after (std::chrono::seconds (1));
		m_UpdateBandwidthTimer->async_wait (BindRunTimer (&Transports::HandleUpdateBandwidthTimer));

		if (m_IsNAT)
		{
			m_PeerTestTimer->expires_after (
				std::chrono::seconds (PEER_TEST_INTERVAL + NextRandom () % PEER_TEST_INTERVAL_VARIANCE));
			m_PeerTestTimer->async_wait (BindRunTimer (&Transports::HandlePeerTestTimer));
		}
		m_BanListCleanupTimer->expires_after (
			std::chrono::seconds (BAN_LIST_CLEANUP_INTERVAL + NextRandom () % BAN_LIST_CLEANUP_INTERVAL_VARIANCE));
		m_BanListCleanupTimer->async_wait (BindRunTimer (&Transports::HandleBanListCleanupTimer));
	}

	void Transports::Stop ()
	{
		// The transport thread owns the timers and may be inside a handler
		// that re-arms one. Stop/join first, then cancel from this thread.
		m_IsRunning.store (false, std::memory_order_release);
		if (m_Service) m_Service->stop ();
		if (m_Thread)
		{
			if (m_Thread->joinable () && m_Thread->get_id () != std::this_thread::get_id ())
				m_Thread->join ();
			else if (m_Thread->joinable ())
				m_Thread->detach ();
			m_Thread.reset ();
		}

		if (m_PeerCleanupTimer) m_PeerCleanupTimer->cancel ();
		if (m_PeerTestTimer) m_PeerTestTimer->cancel ();
		if (m_UpdateBandwidthTimer) m_UpdateBandwidthTimer->cancel ();
		if (m_BanListCleanupTimer) m_BanListCleanupTimer->cancel ();

		// Stop and release the servers before dropping the last peer refs.
		// Each server drains its own service and destroys executor-bound
		// sessions while its io_context is still alive.
		if (m_SSU2Server)
		{
			m_HasSSU2.store (false, std::memory_order_release);
			m_SSU2Server->Stop ();
		}

		if (m_NTCP2Server)
		{
			m_HasNTCP2.store (false, std::memory_order_release);
			m_NTCP2Server->Stop ();
		}

		// Drop the peer table while both server io_contexts are still alive:
		// Peer::sessions owns executor-bound session objects.
		{
			std::lock_guard<std::mutex> l (m_PeersMutex);
			m_Peers.clear ();
			m_BanRetirements.clear ();
			m_PeerEvents.reset ();
			m_CorrectionBudget = { };
		}
		{
			std::lock_guard<std::mutex> l (m_ConnectedNetworksMutex);
			m_ConnectedNetworks.Clear ();
		}
		m_SSU2Server.reset ();
		m_NTCP2Server.reset ();

		m_X25519KeysPairSupplier.Stop ();
	}

	void Transports::Run ()
	{
		i2p::util::SetThreadName ("Transports");

		while (m_IsRunning && m_Service)
		{
			try
			{
				m_Service->run ();
			}
			catch (const std::bad_alloc &)
			{
				i2p::util::RouterMemoryPressure ().AllocationFailed ();
				break;
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "Transports: Runtime exception: ", ex.what ());
			}
		}
	}

	void Transports::UpdateBandwidthValues (
		int interval, std::atomic<uint64_t> & in, std::atomic<uint64_t> & out, std::atomic<uint64_t> & transit)
	{
		TrafficSample & sample1 = m_TrafficSamples[m_TrafficSamplePtr];
		TrafficSample & sample2
			= m_TrafficSamples[(TRAFFIC_SAMPLE_COUNT + m_TrafficSamplePtr - interval) % TRAFFIC_SAMPLE_COUNT];
		auto delta = (int64_t)sample1.Timestamp - (int64_t)sample2.Timestamp;
		if (delta <= 0)
		{
			LogPrint (
				eLogError, "Transports: Backward clock jump detected, got ", delta, " instead of ", interval * 1000);
			return;
		}
		const auto elapsed = static_cast<uint64_t> (delta);
		in = SampleBandwidth (sample1.TotalReceivedBytes - sample2.TotalReceivedBytes, elapsed);
		out = SampleBandwidth (sample1.TotalSentBytes - sample2.TotalSentBytes, elapsed);
		transit
			= SampleBandwidth (sample1.TotalTransitTransmittedBytes - sample2.TotalTransitTransmittedBytes, elapsed);
	}

	void Transports::HandleUpdateBandwidthTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			m_TrafficSamplePtr++;
			if (m_TrafficSamplePtr == TRAFFIC_SAMPLE_COUNT) m_TrafficSamplePtr = 0;

			TrafficSample & sample = m_TrafficSamples[m_TrafficSamplePtr];
			sample.Timestamp = i2p::util::GetMillisecondsSinceEpoch ();
			sample.TotalReceivedBytes = m_TotalReceivedBytes;
			sample.TotalSentBytes = m_TotalSentBytes;
			sample.TotalTransitTransmittedBytes = m_TotalTransitTransmittedBytes;
			auto age = [] (const auto & health) -> std::optional<uint64_t>
			{
				if (!health || health->oldest.count () < 0) return { };
				return static_cast<uint64_t> (health->oldest.count ());
			};
			m_History.Sample ({ sample.TotalReceivedBytes, sample.TotalSentBytes, sample.TotalTransitTransmittedBytes },
				TrafficHistory::Clock::now (), age (i2p::data::netdb.GetQueueHealth ()),
				age (i2p::tunnel::tunnels.GetQueueHealth ()));

			UpdateBandwidthValues (1, m_InBandwidth, m_OutBandwidth, m_TransitBandwidth);
			UpdateBandwidthValues (15, m_InBandwidth15s, m_OutBandwidth15s, m_TransitBandwidth15s);
			UpdateBandwidthValues (300, m_InBandwidth5m, m_OutBandwidth5m, m_TransitBandwidth5m);

			m_UpdateBandwidthTimer->expires_after (std::chrono::seconds (1));
			m_UpdateBandwidthTimer->async_wait (BindRunTimer (&Transports::HandleUpdateBandwidthTimer));
		}
	}

	int Transports::GetCongestionLevel (bool longTerm) const
	{
		auto bwLimit = i2p::context.GetBandwidthLimit () * 1024; // convert to bytes
		auto tbwLimit = i2p::context.GetTransitBandwidthLimit () * 1024; // convert to bytes

		if (tbwLimit == 0 || bwLimit == 0) return CONGESTION_LEVEL_FULL;

		uint64_t bw;
		uint64_t tbw;
		if (longTerm)
		{
			bw = std::max (m_InBandwidth5m.load (), m_OutBandwidth5m.load ());
			tbw = m_TransitBandwidth5m;
		}
		else
		{
			bw = std::max (m_InBandwidth15s.load (), m_OutBandwidth15s.load ());
			tbw = m_TransitBandwidth;
		}
		auto bwCongestionLevel = BandwidthCongestion (bw, bwLimit);
		auto tbwCongestionLevel = BandwidthCongestion (tbw, tbwLimit);
		return std::max (bwCongestionLevel, tbwCongestionLevel);
	}

	std::future<std::shared_ptr<TransportSession>> Transports::SendMessage (
		const i2p::data::IdentHash & ident, std::shared_ptr<i2p::I2NPMessage> msg)
	{
		// m_Service exists only after Start(). The online flag alone is not
		// enough: it defaults to true, so a caller that sends before the
		// transports start would dereference a null io_context. Such a send
		// is dropped, exactly like an offline one, instead of crashing.
		if (!msg) return { }; // nullable message factories refuse admission
		if (m_IsOnline && m_Service) return SendMessages (ident, { msg });
		return { }; // invalid future
	}

	std::future<std::shared_ptr<TransportSession>> Transports::SendMessages (
		const i2p::data::IdentHash & ident, std::list<std::shared_ptr<i2p::I2NPMessage>> && msgs)
	{
		// Retire refused factory results before any loopback, peer lookup or
		// session/queue publication. Mixed batches keep their valid entries.
		msgs.remove_if ([] (const auto & msg) { return !msg; });
		if (msgs.empty () || !m_Service) return { }; // nothing to send
		const auto generation = m_RunGeneration.load (std::memory_order_acquire);
		if (!IsRunning ()) return { };
		const std::weak_ptr<PeerEventTarget> target = m_LifetimeToken;
		const auto queued = util::OperationLatency::Clock::now ();
		return boost::asio::post (*m_Service,
			boost::asio::use_future (
				[target, generation, queued, ident,
					msgs = std::move (msgs)] () mutable -> std::shared_ptr<TransportSession>
				{
					// Only the joined transport thread borrows the owner.
					// A posted batch can survive a stopped executor.
					auto owner = target.lock ();
					if (!owner) return { };
					auto & manager = owner->get ();
					if (!manager.IsRunning () || generation != manager.m_RunGeneration.load ()) return { };
					util::OperationLatency::Operation timing (manager.m_DispatchLatency, queued);
					return manager.PostMessages (ident, msgs);
				}));
	}

	std::shared_ptr<TransportSession> Transports::PostMessages (
		const i2p::data::IdentHash & ident, std::list<std::shared_ptr<i2p::I2NPMessage>> & msgs)
	{
		// Runs on the transports thread (SendMessages posts here). The peer
		// table is the admission point: a peer record exists before its
		// session does, and messages for a connecting peer wait in
		// peer->delayedMessages. MAX_NUM_DELAYED_MESSAGES bounds that wait,
		// but past half of it messages are dropped (through onDrop when the
		// sender registered one) instead of being queued, so a peer that
		// never connects cannot hold a second half-queue of live callbacks. A
		// ban is re-checked exactly at the half-queue threshold, the last
		// point where the peer record can still be removed before the queue
		// grows.
		if (ident == i2p::context.GetRouterInfo ().GetIdentHash ())
		{
			// we send it to ourself
			for (auto & it : msgs) m_LoopbackHandler.PutNextMessage (std::move (it));
			m_LoopbackHandler.Flush ();
			return nullptr;
		}
		if (RoutesRestricted () && !IsRestrictedPeer (ident)) return nullptr;
		if (i2p::data::IsOperatorBlockedRouter (ident) || i2p::data::IsRuntimeRouterBanned (ident)) return nullptr;
		std::shared_ptr<Peer> peer;
		{
			std::lock_guard<std::mutex> l (m_PeersMutex);
			auto it = m_Peers.find (ident);
			if (it != m_Peers.end ())
			{
				peer = it->second;
				if (peer->isDone)
				{
					peer = nullptr;
					m_Peers.erase (it);
				}
			}
		}
		if (!peer)
		{
			// check if not banned
			if (i2p::data::IsRouterBanned (ident)) return nullptr; // don't create peer to unreachable router
			// try to connect
			bool connected = false;
			try
			{
				auto r = netdb.FindRouter (ident);
				if (r
					&& (r->IsUnreachable () || !r->IsReachableFrom (i2p::context.GetRouterInfo ())
						|| (r->GetVersion () < i2p::data::NETDB_MIN_ALLOWED_VERSION && !r->IsHighBandwidth ())))
					return nullptr; // router found but non-reachable or too old

				peer = std::make_shared<Peer> (r, i2p::util::GetSecondsSinceEpoch ());
				{
					std::lock_guard<std::mutex> l (m_PeersMutex);
					if (i2p::data::IsRuntimeRouterBanned (ident)) return nullptr;
					peer = m_Peers.emplace (ident, peer).first->second;
				}
				if (peer) connected = ConnectToPeer (ident, peer, msgs.empty () ? 0 : msgs.front ()->GetLength ());
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "Transports: PostMessages exception:", ex.what ());
			}
			if (!connected) return nullptr;
		}

		if (!peer) return nullptr;
		if (peer->IsConnected ())
		{
			auto session = peer->sessions.front ();
			if (session)
			{
				++m_Reused;
				session->SendI2NPMessages (msgs);
			}
			return session;
		}
		else
		{
			auto sz = peer->delayedMessages.size ();
			if (sz < MAX_NUM_DELAYED_MESSAGES)
			{
				if (sz < CHECK_PROFILE_NUM_DELAYED_MESSAGES && sz + msgs.size () >= CHECK_PROFILE_NUM_DELAYED_MESSAGES)
				{
					if (i2p::data::IsRouterBanned (ident))
					{
						LogPrint (eLogWarning, "Transports: Router ", ident.ToBase64 (), " is banned. Peer dropped");
						std::lock_guard<std::mutex> l (m_PeersMutex);
						m_Peers.erase (ident);
						return nullptr;
					}
				}
				if (sz > MAX_NUM_DELAYED_MESSAGES / 2)
				{
					for (auto & it1 : msgs)
						if (it1->onDrop)
							it1->Drop (); // drop earlier because we can handle it
						else
							peer->delayedMessages.push_back (it1);
				}
				else
					peer->delayedMessages.splice (peer->delayedMessages.end (), msgs);
			}
			else
			{
				LogPrint (eLogWarning, "Transports: Delayed messages queue size to ", ident.ToBase64 (), " exceeds ",
					MAX_NUM_DELAYED_MESSAGES);
				std::lock_guard<std::mutex> l (m_PeersMutex);
				m_Peers.erase (ident);
			}
		}
		return nullptr;
	}

	bool Transports::ConnectToPeer (const i2p::data::IdentHash & ident, std::shared_ptr<Peer> peer, size_t bytes)
	{
		// Peer priority is consumed monotonically: peer->numAttempts advances
		// through peer->priority and is only reset by SetPriority() (a new
		// RouterInfo) or by PeerConnected() after a successful connect. That
		// is what lets PeerConnected() learn which transports already failed
		// (priority[0 .. numAttempts-1]) and tell netDb to exclude them. A
		// per-transport blocklist entry only skips that address, so a router
		// reachable through another transport is not dropped. Operator
		// blocklist and runtime bans are terminal: do not request an RI and
		// do not retry. The historical profile-tier unreachable check is
		// deliberately NOT applied here: it has a decay window and the
		// original code still retried a peer that already had a RouterInfo.
		if (i2p::data::IsOperatorBlockedRouter (ident) || i2p::data::IsRuntimeRouterBanned (ident)
			|| (RoutesRestricted () && !IsRestrictedPeer (ident)))
		{
			LogPrint (eLogWarning, "Transports: Peer rejected by route policy");
			{
				std::lock_guard<std::mutex> l (m_PeersMutex);
				m_Peers.erase (ident);
			}
			peer->Done ();
			return false;
		}
		if (!peer->router) // reconnect
		{
			auto r = netdb.FindRouter (ident); // try to get new one from netdb
			if (r)
			{
				peer->SetRouter (r);
				r->CancelBufferToDelete ();
			}
		}
		if (peer->router) // we have RI already
		{
			if (peer->priority.empty ()) SetPriority (peer);
			const TransportConnectContext connectContext { peer->router, m_NTCP2Server.get (), m_SSU2Server.get (),
				IsCheckReserved () };
			if (!bytes && !peer->delayedMessages.empty () && peer->delayedMessages.front ())
				bytes = peer->delayedMessages.front ()->GetLength ();
			const auto tcp = m_NTCP2Server ? m_NTCP2Server->GetSessionUsage () : NTCP2SessionUsage { };
			const auto udp = m_SSU2Server ? m_SSU2Server->GetSessionUsage () : SSU2Capacity::Usage { };
			const auto first = static_cast<size_t> (peer->numAttempts.load ());
			while (first < peer->priority.size ())
			{
				TransportChoice choice;
				for (size_t i = first; i < peer->priority.size (); ++i)
				{
					const auto type = peer->priority[i];
					const auto * connector = FindTransportConnector (type);
					const auto address = GetConnectAddress (*peer->router, type);
					const bool mesh = type == RouterInfo::eNTCP2V6Mesh;
					if (!connector || !address || !TransportOffer::Matches (*address, type)
						|| (!mesh && connectContext.IsReserved (address->host))
						|| (!address->host.is_unspecified ()
							&& (IsBlockedAddress (address->host) || IsBanned (address->host))))
						continue;
					TransportOffer offer;
					offer.bytes = bytes;
					offer.compatible = true;
					offer.direct = !address->host.is_unspecified () && address->port;
					if (address->IsSSU2 ())
					{
						if (!m_SSU2Server) continue;
						auto family = address->host;
						if (family.is_unspecified () && type == RouterInfo::eSSU2V6)
							family = boost::asio::ip::address_v6 ();
						if (!m_SSU2Server->IsSupported (family)) continue;
						offer.pending = SSU2Connector::Pending (connectContext, *address);
						offer.proxy = m_SSU2Server->UsesProxy ();
						offer.hybrid = HybridAddress (*address, m_SSU2Server->GetVersion ());
						offer.occupied = udp.occupied;
						offer.limit = udp.limit;
					}
					else
					{
						if (!m_NTCP2Server || (mesh && m_NTCP2Server->UsingProxy ())) continue;
						offer.proxy = m_NTCP2Server->UsingProxy ();
						offer.hybrid = HybridAddress (*address, m_NTCP2Server->GetVersion ());
						offer.occupied = tcp.occupied;
						offer.limit = tcp.limit;
					}
					choice.Consider (i, *connector, offer);
				}
				const auto winner = choice.Best ();
				if (!winner)
				{
					if (choice.CapacityRefused ()) ++m_Saturated;
					peer->localRefusal = true;
					break;
				}
				// Only started attempts enter the history consumed
				// by HandlePeerConnected. Keep the remaining order.
				auto begin = peer->priority.begin () + static_cast<std::ptrdiff_t> (first);
				auto selected = peer->priority.begin () + static_cast<std::ptrdiff_t> (*winner);
				const auto type = *selected;
				const auto * connector = FindTransportConnector (type);
				if (connector && connector->TryConnect (connectContext, type))
				{
					std::rotate (begin, selected, selected + 1);
					++peer->numAttempts;
					if (choice.CapacityRefused ()) ++m_CapacityFallback;
					if (choice.Pending ())
						++m_Reused;
					else if (type == RouterInfo::eNTCP2V6Mesh)
						++m_SelectedMesh;
					else if (type == RouterInfo::eSSU2V4 || type == RouterInfo::eSSU2V6)
						++m_SelectedSSU2;
					else
						++m_SelectedNTCP2;
					return true;
				}
				peer->localRefusal = true;
				peer->priority.erase (selected);
			}

			LogPrint (eLogInfo, "Transports: No compatible addresses available");
			if (first && !peer->localRefusal && !i2p::context.IsLimitedConnectivity ()
				&& peer->router->IsReachableFrom (i2p::context.GetRouterInfo ()))
				i2p::data::netdb.SetUnreachable (
					ident, true); // we are here because all connection attempts failed but router claimed them
			{
				std::lock_guard<std::mutex> l (m_PeersMutex);
				m_Peers.erase (ident);
			}
			peer->Done ();
			return false;
		}
		else if (i2p::data::IsRouterBanned (ident))
		{
			LogPrint (eLogWarning, "Transports: Router ", ident.ToBase64 (), " is banned. Peer dropped");
			{
				std::lock_guard<std::mutex> l (m_PeersMutex);
				m_Peers.erase (ident);
			}
			peer->Done ();
			return false;
		}
		else // otherwise request RI
		{
			LogPrint (eLogInfo, "Transports: RouterInfo for ", ident.ToBase64 (), " not found, requested");
			i2p::data::netdb.RequestDestination (ident, MakeLookupCompletion (ident, peer));
		}
		return true;
	}

	void Transports::SetPriority (std::shared_ptr<Peer> peer)
	{
		// Freeze policy exclusions for this RouterInfo generation.
		// Preserve IPv6 preference and random protocol order for
		// equal quotes. Never randomize eligibility itself.
		static constexpr std::array ntcp2Priority = { i2p::data::RouterInfo::eNTCP2V6, i2p::data::RouterInfo::eNTCP2V4,
			i2p::data::RouterInfo::eSSU2V6, i2p::data::RouterInfo::eSSU2V4, i2p::data::RouterInfo::eNTCP2V6Mesh },
									ssu2Priority
			= { i2p::data::RouterInfo::eSSU2V6, i2p::data::RouterInfo::eSSU2V4, i2p::data::RouterInfo::eNTCP2V6,
				  i2p::data::RouterInfo::eNTCP2V4, i2p::data::RouterInfo::eNTCP2V6Mesh };
		if (!peer || !peer->router) return;
		auto compatibleTransports
			= context.GetRouterInfo ().GetCompatibleTransports (false) & peer->router->GetCompatibleTransports (true);
		auto directTransports = compatibleTransports & peer->router->GetPublishedTransports ();
		peer->numAttempts = 0;
		peer->localRefusal = false;
		peer->priority.clear ();

		std::shared_ptr<RouterProfile> profile;
		if (peer->router->HasProfile ()) profile = peer->router->GetProfile (); // only if in memory
		if (!profile && m_SSU2Server && (compatibleTransports & (RouterInfo::eSSU2V4 | RouterInfo::eSSU2V6)))
		{
			// A mixed classic/hybrid advertisement still needs
			// the profile check for its classic addresses.
			const auto v4 = peer->router->GetSSU2V4Address ();
			const auto v6 = peer->router->GetSSU2V6Address ();
			const auto version = m_SSU2Server->GetVersion ();
			if ((v4 && !HybridAddress (*v4, version)) || (v6 && !HybridAddress (*v6, version)))
				profile = peer->router->GetProfile ();
		}
		const bool isReal = !profile || profile->IsReal ();
		const auto & priority = isReal && (NextRandom () & 1) ? ssu2Priority : ntcp2Priority;
		if (directTransports)
		{
			// direct connections have higher priority
			if (!isReal && (directTransports & (i2p::data::RouterInfo::eNTCP2V4 | i2p::data::RouterInfo::eNTCP2V6)))
			{
				// Non-confirmed router and a NTCP2 direct connection is presented
				compatibleTransports &= ~directTransports; // exclude SSU2 direct connections
				directTransports &= ~(i2p::data::RouterInfo::eSSU2V4 | i2p::data::RouterInfo::eSSU2V6);
			}
			for (auto transport : priority)
				if (transport & directTransports) peer->priority.push_back (transport);
			compatibleTransports &= ~directTransports;
		}
		if (compatibleTransports)
		{
			// then remaining
			for (auto transport : priority)
				if (transport & compatibleTransports) peer->priority.push_back (transport);
		}
		if (peer->priority.empty ())
		{
			// try recently connected SSU2 if any
			auto supportedTransports = context.GetRouterInfo ().GetCompatibleTransports (false)
				& peer->router->GetCompatibleTransports (false);
			if (m_SSU2Server
				&& (supportedTransports & (i2p::data::RouterInfo::eSSU2V4 | i2p::data::RouterInfo::eSSU2V6))
				&& peer->router->HasProfile ())
			{
				auto ep = peer->router->GetProfile ()->GetLastEndpoint ();
				if (!ep.address ().is_unspecified () && ep.port ())
				{
					if (ep.address ().is_v4 ())
					{
						if ((supportedTransports & i2p::data::RouterInfo::eSSU2V4)
							&& m_SSU2Server->IsConnectedRecently (ep, false))
							peer->priority.push_back (i2p::data::RouterInfo::eSSU2V4);
					}
					else if (ep.address ().is_v6 ())
					{
						if ((supportedTransports & i2p::data::RouterInfo::eSSU2V6)
							&& m_SSU2Server->IsConnectedRecently (ep))
							peer->priority.push_back (i2p::data::RouterInfo::eSSU2V6);
					}
				}
			}
		}
	}

	Transports::LookupCompletion Transports::MakeLookupCompletion (
		const i2p::data::IdentHash & ident, const std::shared_ptr<Peer> & peer)
	{
		std::weak_ptr<boost::asio::io_context> executor = m_Service;
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		std::weak_ptr<Peer> pending = peer;
		return [executor, target, pending, ident, attempt = ++peer->lookupAttempt] (
				   std::shared_ptr<i2p::data::RouterInfo> router)
		{
			// NetDb may finish after Stop or destruction. Pin only
			// the executor here. The run and its sessions can only
			// be borrowed on the joined transport thread.
			if (target.expired () || pending.expired ()) return;
			if (auto io = executor.lock ())
				boost::asio::post (*io,
					[target, pending, ident, attempt, router = std::move (router)]
					{
						auto run = target.lock ();
						if (!run || !run->get ().IsRunning ()) return;
						if (auto waiting = pending.lock ())
							run->get ().HandleRequestComplete (router, ident, waiting, attempt);
					});
		};
	}

	void Transports::HandleRequestComplete (std::shared_ptr<const i2p::data::RouterInfo> r,
		const i2p::data::IdentHash & ident, const std::shared_ptr<Peer> & peer, uint64_t attempt)
	{
		{
			std::lock_guard lock (m_PeersMutex);
			auto it = m_Peers.find (ident);
			if (it == m_Peers.end () || it->second != peer || attempt != peer->lookupAttempt || peer->isDone
				|| peer->router || peer->IsConnected ())
				return;
			if (r && (!r->GetIdentity () || r->GetIdentHash () != ident)) return;
			if (!r) m_Peers.erase (it);
		}
		if (r)
		{
			LogPrint (eLogDebug, "Transports: RouterInfo for ", ident.ToBase64 (), " found, trying to connect");
			peer->SetRouter (r);
			ConnectToPeer (ident, peer);
		}
		else
		{
			LogPrint (eLogInfo, "Transports: RouterInfo not found, failed to send messages");
			peer->Done ();
		}
	}

	void Transports::DetectExternalIP ()
	{
		if (RoutesRestricted ())
		{
			LogPrint (eLogInfo, "Transports: Restricted routes enabled, not detecting IP");
			i2p::context.SetStatus (eRouterStatusOK);
			return;
		}
		if (m_SSU2Server)
			PeerTest ();
		else
			LogPrint (eLogWarning, "Transports: Can't detect external IP. SSU or SSU2 is not available");
	}

	static uint64_t TestClock ()
	{
		const auto ticks = std::chrono::steady_clock::now ().time_since_epoch ();
		return static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::seconds> (ticks).count ()) + 1;
	}

	uint64_t Transports::PeerTestAge (bool v4) const
	{
		const auto last = m_LastTest[v4 ? 0 : 1].load ();
		return last ? TestClock () - last + 1 : 0;
	}

	bool Transports::RequestPeerTest (bool v4)
	{
		if (!IsRunning () || !IsOnline () || !IsBoundSSU2 () || !m_Service || !m_SSU2Server
			|| m_SSU2Server->UsesProxy () || RoutesRestricted () || i2p::context.IsLimitedConnectivity ()
			|| (v4 ? !i2p::context.SupportsV4 () || i2p::context.GetTesting ()
				   : !i2p::context.SupportsV6 () || i2p::context.GetTestingV6 ()))
			return false;
		const auto generation = m_RunGeneration.load ();
		const std::weak_ptr<void> lifetime = m_LifetimeToken;
		auto & slot = m_TestRequest[v4 ? 0 : 1];
		auto last = slot.load ();
		const auto now = TestClock ();
		if ((last && (now <= last || now - last < 120)) || !slot.compare_exchange_strong (last, now)) return false;
		try
		{
			boost::asio::post (*m_Service,
				[this, lifetime, generation, now, v4]
				{
					if (lifetime.expired () || !IsRunning () || generation != m_RunGeneration.load () || !IsOnline ()
						|| TestClock () - now > 10 || (v4 ? i2p::context.GetTesting () : i2p::context.GetTestingV6 ()))
						return;
					PeerTest (v4, !v4);
				});
		}
		catch (...)
		{
			auto ticket = now;
			slot.compare_exchange_strong (ticket, last);
			return false;
		}
		return true;
	}

	void Transports::PeerTest (bool ipv4, bool ipv6)
	{
		if (!IsOnline ()) return;
		if (RoutesRestricted () || i2p::context.IsLimitedConnectivity () || !m_SSU2Server || m_SSU2Server->UsesProxy ())
			return;
		// The stagger timers below are bound to the transports io_context,
		// which Stop() only stops and Start() restarts. Capture the run
		// generation so a wait handler that survived a stop/start cycle is
		// discarded instead of starting a peer test on the new instance
		// (whose SSU2 server may not exist yet, or at all).
		const uint64_t generation = m_RunGeneration.load (std::memory_order_acquire);
		const std::weak_ptr<void> lifetime = m_LifetimeToken;
		if (ipv4 && i2p::context.SupportsV4 ())
		{
			LogPrint (eLogInfo, "Transports: Started peer test IPv4");
			std::unordered_set<i2p::data::IdentHash> excluded;
			excluded.insert (i2p::context.GetIdentHash ()); // don't pick own router
			int testDelay = 0;
			const bool eligible = m_PeerTestSelections.Run (true,
				[&]
				{
					auto router = i2p::data::netdb.GetRandomSSU2PeerTestRouter (true, excluded); // v4
					if (router)
					{
						excluded.insert (router->GetIdentHash ());
						const auto address = router->GetSSU2V4Address ();
						if (!address || IsSSU2TestAddressTooClose (address->host)) return false;
						if (!i2p::context.GetTesting ())
						{
							i2p::context.SetTesting (true);
							m_LastTest[0].store (TestClock ());
							// send first peer test immediately
							m_SSU2Server->StartPeerTest (router, true);
						}
						else
						{
							testDelay += PEER_TEST_DELAY_INTERVAL + NextRandom () % PEER_TEST_DELAY_INTERVAL_VARIANCE;
							if (m_Service)
							{
								auto delayTimer = std::make_shared<boost::asio::steady_timer> (*m_Service);
								delayTimer->expires_after (std::chrono::milliseconds (testDelay));
								delayTimer->async_wait (
									[this, router, generation, lifetime, delayTimer] (
										const boost::system::error_code & ecode)
									{
										if (ecode == boost::asio::error::operation_aborted) return;
										if (lifetime.expired ()) return;
										if (!IsPeerTestRunCurrent (generation,
												m_RunGeneration.load (std::memory_order_acquire),
												m_IsRunning.load (std::memory_order_acquire), m_SSU2Server != nullptr))
											return;
										if (IsOnline ()) m_SSU2Server->StartPeerTest (router, true);
									});
							}
						}
						return true;
					}
					return false;
				});
			if (!eligible) LogPrint (eLogWarning, "Transports: Can't find routers for peer test IPv4");
		}
		if (ipv6 && i2p::context.SupportsV6 ())
		{
			LogPrint (eLogInfo, "Transports: Started peer test IPv6");
			std::unordered_set<i2p::data::IdentHash> excluded;
			excluded.insert (i2p::context.GetIdentHash ()); // don't pick own router
			int testDelay = 0;
			const bool eligible = m_PeerTestSelections.Run (false,
				[&]
				{
					auto router = i2p::data::netdb.GetRandomSSU2PeerTestRouter (false, excluded); // v6
					if (router)
					{
						excluded.insert (router->GetIdentHash ());
						const auto address = router->GetSSU2V6Address ();
						if (!address || IsSSU2TestAddressTooClose (address->host)) return false;
						if (!i2p::context.GetTestingV6 ())
						{
							i2p::context.SetTestingV6 (true);
							m_LastTest[1].store (TestClock ());
							// send first peer test immediately
							m_SSU2Server->StartPeerTest (router, false);
						}
						else
						{
							testDelay += PEER_TEST_DELAY_INTERVAL + NextRandom () % PEER_TEST_DELAY_INTERVAL_VARIANCE;
							if (m_Service)
							{
								auto delayTimer = std::make_shared<boost::asio::steady_timer> (*m_Service);
								delayTimer->expires_after (std::chrono::milliseconds (testDelay));
								delayTimer->async_wait (
									[this, router, generation, lifetime, delayTimer] (
										const boost::system::error_code & ecode)
									{
										if (ecode == boost::asio::error::operation_aborted) return;
										if (lifetime.expired ()) return;
										if (!IsPeerTestRunCurrent (generation,
												m_RunGeneration.load (std::memory_order_acquire),
												m_IsRunning.load (std::memory_order_acquire), m_SSU2Server != nullptr))
											return;
										if (IsOnline ()) m_SSU2Server->StartPeerTest (router, false);
									});
							}
						}
						return true;
					}
					return false;
				});
			if (!eligible) LogPrint (eLogWarning, "Transports: Can't find routers for peer test IPv6");
		}
	}

	std::shared_ptr<i2p::crypto::X25519Keys> Transports::GetNextX25519KeysPair ()
	{
		return m_X25519KeysPairSupplier.Acquire ();
	}

	void Transports::ReuseX25519KeysPair (std::shared_ptr<i2p::crypto::X25519Keys> pair)
	{
		m_X25519KeysPairSupplier.Return (std::move (pair));
	}

	void ConnectedNetworks::Add (const Owner & owner, const Address & network)
	{
		if (owner.expired () || network.is_unspecified ()) return;
		auto [it, inserted] = m_Owners.emplace (owner, network);
		if (!inserted) return;
		try
		{
			++m_Counts[network];
		}
		catch (...)
		{
			m_Owners.erase (it);
			throw;
		}
	}

	void ConnectedNetworks::Remove (const Owner & owner)
	{
		auto it = m_Owners.find (owner);
		if (it == m_Owners.end ()) return;
		auto count = m_Counts.find (it->second);
		if (--count->second == 0) m_Counts.erase (count);
		m_Owners.erase (it);
	}

	void ConnectedNetworks::Migrate (const Owner & owner, const Address & network)
	{
		auto it = m_Owners.find (owner);
		if (it == m_Owners.end () || network.is_unspecified () || network == it->second) return;
		// Reserve before releasing the old charge. An allocation failure
		// leaves the old network and its owner intact.
		++m_Counts[network];
		auto count = m_Counts.find (it->second);
		if (--count->second == 0) m_Counts.erase (count);
		it->second = network;
	}

	void ConnectedNetworks::Prune ()
	{
		for (auto it = m_Owners.begin (); it != m_Owners.end ();)
		{
			auto current = it++;
			if (current->first.expired ()) Remove (current->first);
		}
	}

	size_t ConnectedNetworks::Count (const Address & network) const
	{
		auto it = m_Counts.find (network);
		return it == m_Counts.end () ? 0 : it->second;
	}

	size_t ConnectedNetworks::Count (const Owner & owner) const
	{
		auto it = m_Owners.find (owner);
		return it == m_Owners.end () ? 0 : Count (it->second);
	}

	void ConnectedNetworks::Clear ()
	{
		m_Owners.clear ();
		m_Counts.clear ();
	}

	bool Transports::HasNetDbSession (
		const i2p::data::IdentHash & peer, const std::weak_ptr<TransportSession> & source) const
	{
		std::lock_guard lock (m_PeersMutex);
		return HasNetDbSessionLocked (peer, source);
	}

	bool Transports::HasNetDbSessionLocked (
		const i2p::data::IdentHash & peer, const std::weak_ptr<TransportSession> & source) const
	{
		if (!IsRunning () || !IsOnline () || !m_PeerEvents || peer.IsZero () || source.expired ()) return false;
		auto it = m_Peers.find (peer);
		if (it == m_Peers.end () || !it->second || it->second->isDone) return false;
		// Stop clears the peer registry before releasing the servers.
		// Borrow its existing references so the netDb thread can never
		// become the last owner of an executor-bound session.
		for (const auto & session : it->second->sessions)
		{
			if (!session || source.owner_before (session) || session.owner_before (source)) continue;
			if (!session->IsEstablished () || session->RetiredByBan ()) return false;
			const auto remote = session->GetRemoteIdentity ();
			return remote && remote->GetIdentHash () == peer;
		}
		return false;
	}

	bool Transports::SendNetDbReply (const i2p::data::IdentHash & peer, std::weak_ptr<TransportSession> source,
		std::shared_ptr<i2p::I2NPMessage> reply, bool correctFloodfill)
	{
		if (!reply || !reply->HasHeader () || i2p::context.IsHidden () || i2p::context.IsFloodfill ()) return false;
		const auto type = reply->GetTypeID ();
		if (type != eI2NPDatabaseSearchReply && type != eI2NPDatabaseStore) return false;
		const bool correct = correctFloodfill && type == eI2NPDatabaseSearchReply;
		std::lock_guard admission (m_PeersMutex);
		if (m_PendingNetDbReplies >= NETDB_LOOKUP_QUEUE_LIMIT || !HasNetDbSessionLocked (peer, source) || !m_Service)
			return false;
		const auto generation = m_RunGeneration.load (std::memory_order_acquire);
		const std::weak_ptr<PeerEventTarget> target = m_LifetimeToken;
		const auto queued = util::OperationLatency::Clock::now ();
		boost::asio::post (*m_Service,
			[target, generation, queued, peer, source, reply = std::move (reply), correct] () mutable
			{
				auto owner = target.lock ();
				if (!owner) return;
				auto & manager = owner->get ();
				{
					std::lock_guard lock (manager.m_PeersMutex);
					--manager.m_PendingNetDbReplies;
					if (generation != manager.m_RunGeneration.load (std::memory_order_acquire)
						|| !manager.HasNetDbSessionLocked (peer, source))
						return;
				}
				util::OperationLatency::Operation timing (manager.m_DispatchLatency, queued);
				const auto local = i2p::context.GetIdentity ();
				if (!local || peer == local->GetIdentHash () || i2p::context.IsHidden () || i2p::context.IsFloodfill ()
					|| (manager.RoutesRestricted () && !manager.IsRestrictedPeer (peer))
					|| IsOperatorBlockedRouter (peer) || IsRuntimeRouterBanned (peer) || reply->IsExpired ())
					return;
				// Pin only on the joined service thread. PostMessages can
				// reconnect after retirement, which this route must never do.
				auto session = source.lock ();
				if (!session || !session->IsEstablished () || session->RetiredByBan ()) return;
				std::list<std::shared_ptr<I2NPMessage>> messages { std::move (reply) };
				++manager.m_Reused;
				session->SendI2NPMessages (messages);
				if (correct) manager.CorrectFloodfill (peer, source);
			});
		++m_PendingNetDbReplies;
		return true;
	}

	void Transports::CorrectFloodfill (const i2p::data::IdentHash & peer, std::weak_ptr<TransportSession> source)
	{
		const auto identity = i2p::context.GetIdentity ();
		if (!identity || peer == identity->GetIdentHash () || source.expired () || !IsRunning () || !IsOnline ()
			|| i2p::context.IsHidden () || i2p::context.IsFloodfill ())
			return;
		std::lock_guard admission (m_PeersMutex);
		if (!HasNetDbSessionLocked (peer, source) || !m_Service) return;
		if (!m_CorrectionBudget.Admit (peer, i2p::util::GetMonotonicSeconds ())) return;
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		boost::asio::post (*m_Service,
			[target, peer, source] ()
			{
				auto run = target.lock ();
				if (!run || !run->get ().IsRunning () || !run->get ().IsOnline () || i2p::context.IsHidden ()
					|| i2p::context.IsFloodfill () || i2p::data::IsRouterBanned (peer))
					return;
				// Pin only on the service thread. Stop joins it
				// before releasing either session's server.
				auto & manager = run->get ();
				if (manager.RoutesRestricted () && !manager.IsRestrictedPeer (peer)) return;
				auto session = source.lock ();
				if (!session || !manager.HasNetDbSession (peer, source)) return;
				const auto current = i2p::context.GetIdentity ();
				auto local = i2p::context.GetRouterInfoSnapshot ();
				if (!current || !local || local->IsUnreachable () || local->IsHidden () || local->IsDeclaredFloodfill ()
					|| local->GetIdentHash () != current->GetIdentHash ())
					return;
				auto message = i2p::CreateDatabaseStoreMsg (local);
				if (!message || message->GetLength () > 8192) return;
				std::list<std::shared_ptr<I2NPMessage>> messages { std::move (message) };
				session->SendI2NPMessages (messages);
			});
	}

	Transports::BanResult Transports::BanRouter (const i2p::data::IdentHash & ident)
	{
		std::lock_guard admission (m_PeersMutex);
		if (!i2p::data::AddRuntimeRouterBan (ident)) return BanResult::Full;
		return DisconnectBanned (ident) ? BanResult::Scheduled : BanResult::Failed;
	}

	bool Transports::DisconnectBanned (const i2p::data::IdentHash & ident)
	{
		if (!IsRunning () || !m_PeerEvents || !m_Service || !i2p::data::IsRuntimeRouterBanned (ident)) return false;
		if (auto found = m_BanRetirements.find (ident); found != m_BanRetirements.end ()) return !found->second->failed;
		if (m_BanRetirements.size () >= i2p::data::OPERATOR_BLOCKLIST_MAX_RUNTIME_BANS || m_LastBanTicket == UINT64_MAX)
			return false;
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		std::weak_ptr<Peer> authorized;
		try
		{
			std::set<std::weak_ptr<TransportSession>, std::owner_less<>> owners;
			if (auto current = m_Peers.find (ident); current != m_Peers.end ())
			{
				authorized = current->second;
				owners.insert (current->second->sessions.begin (), current->second->sessions.end ());
			}
			// Reserve before publication. A stopped service may
			// keep this callback but never a session or its timers.
			std::vector<std::shared_ptr<TransportSession>> retiring (owners.size ());
			auto ticket = std::make_shared<BanRetirement> (++m_LastBanTicket);
			m_BanRetirements.emplace (ident, ticket);
			boost::asio::post (*m_Service,
				[target, ident, authorized, ticket, owners = std::move (owners),
					retiring = std::move (retiring)] () mutable
				{
					auto run = target.lock ();
					if (!run || !run->get ().IsRunning ()) return;
					auto & manager = run->get ();
					std::shared_ptr<Peer> peer;
					{
						std::lock_guard lock (manager.m_PeersMutex);
						auto active = manager.m_BanRetirements.find (ident);
						if (active == manager.m_BanRetirements.end () || active->second != ticket) return;
						if (!i2p::data::IsRuntimeRouterBanned (ident))
						{
							manager.m_BanRetirements.erase (active);
							return;
						}
						auto it = manager.m_Peers.find (ident);
						if (it != manager.m_Peers.end () && it->second != authorized.lock ())
						{
							ticket->failed = true;
							return;
						}
						// Ordinary cleanup may already have detached a
						// session whose transport still has Done queued.
						size_t index = 0;
						for (const auto & owner : owners)
						{
							if (auto session = owner.lock ())
							{
								session->ObserveRetirement (ticket);
								retiring[index++] = std::move (session);
							}
						}
						if (it != manager.m_Peers.end ())
						{
							auto & sessions = it->second->sessions;
							sessions.remove_if ([&owners] (const auto & entry) { return owners.contains (entry); });
							if (sessions.empty ())
							{
								peer = std::move (it->second);
								manager.m_Peers.erase (it);
							}
							else
								ticket->failed = true;
						}
					}
					// One failed post must not strand the other transport.
					// Drops can reenter the registry. Never hold its lock.
					for (const auto & session : retiring)
					{
						if (!session) continue;
						try
						{
							session->Done ();
						}
						catch (...)
						{
							ticket->failed = true;
						}
					}
					ticket->dispatched = true;
					if (peer) peer->Done ();
				});
			return true;
		}
		catch (const std::exception &)
		{
			m_BanRetirements.erase (ident);
			return false;
		}
	}

	bool Transports::UnbanRouter (const i2p::data::IdentHash & ident)
	{
		std::lock_guard lock (m_PeersMutex);
		if (!i2p::data::RemoveRuntimeRouterBan (ident)) return false;
		m_BanRetirements.erase (ident);
		return true;
	}

	Transports::BanStatus Transports::InspectBan (const i2p::data::IdentHash & ident) const
	{
		std::lock_guard lock (m_PeersMutex);
		auto it = m_BanRetirements.find (ident);
		if (it == m_BanRetirements.end () || !i2p::data::IsRuntimeRouterBanned (ident)) return { };
		const auto & item = *it->second;
		return { item.ticket, item.admitted, item.closed.load (), item.dispatched.load (), item.failed.load () };
	}

	void Transports::PeerConnected (std::weak_ptr<TransportSession> session)
	{
		auto source = session.lock ();
		if (!source || !IsRunning () || !m_Service) return;
		// Read the endpoint on its owning transport before posting.
		const auto network
			= IsCheckReserved () ? GetNetworkAddress (source->GetRemoteAddress ()) : boost::asio::ip::address ();
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		boost::asio::post (*m_Service,
			[target, session, network] ()
			{
				auto run = target.lock ();
				if (!run || !run->get ().IsRunning ()) return;
				if (auto peer = session.lock ()) run->get ().HandlePeerConnected (peer, network);
			});
	}

	void Transports::HandlePeerConnected (
		const std::shared_ptr<TransportSession> & session, const boost::asio::ip::address & network)
	{
		if (session->RetiredByBan ()) return;
		auto remoteIdentity = session->GetRemoteIdentity ();
		if (!remoteIdentity) return;
		auto ident = remoteIdentity->GetIdentHash ();
		// Check both before starting and at publication. The
		// administrative thread can ban during profile updates.
		auto reject = [&] (std::unique_lock<std::mutex> & lock)
		{
			if (!i2p::data::IsRuntimeRouterBanned (ident)) return false;
			std::shared_ptr<BanRetirement> ticket;
			auto found = m_BanRetirements.find (ident);
			if (found != m_BanRetirements.end ())
			{
				ticket = found->second;
				session->ObserveRetirement (ticket);
			}
			lock.unlock ();
			try
			{
				session->Done ();
			}
			catch (...)
			{
				if (ticket) ticket->failed = true;
			}
			return true;
		};
		std::shared_ptr<Peer> peer;
		{
			std::unique_lock l (m_PeersMutex);
			if (reject (l)) return;
			auto it = m_Peers.find (ident);
			if (it != m_Peers.end ())
			{
				peer = it->second;
				if (std::find (peer->sessions.begin (), peer->sessions.end (), session) != peer->sessions.end ())
					return;
			}
		}
		if (peer)
		{
			if (peer->numAttempts > 1)
			{
				// exclude failed transports
				i2p::data::RouterInfo::CompatibleTransports excludeTransports = 0;
				int numExcluded = peer->numAttempts - 1;
				if (numExcluded > (int)peer->priority.size ()) numExcluded = static_cast<int> (peer->priority.size ());
				for (int i = 0; i < numExcluded; i++) excludeTransports |= peer->priority[i];
				i2p::data::netdb.ExcludeReachableTransports (ident, excludeTransports);
			}
			if (peer->router && peer->numAttempts)
			{
				auto transport = peer->priority[peer->numAttempts - 1];
				if (transport == i2p::data::RouterInfo::eNTCP2V4 || transport == i2p::data::RouterInfo::eNTCP2V6
					|| transport == i2p::data::RouterInfo::eNTCP2V6Mesh)
					i2p::data::UpdateRouterProfile (ident,
						[] (std::shared_ptr<i2p::data::RouterProfile> profile)
						{
							if (profile) profile->Connected (); // outgoing NTCP2 connection if always real
						});
				i2p::data::netdb.SetUnreachable (ident, false); // clear unreachable
			}
			bool sendDatabaseStore = true;
			if (peer->delayedMessages.size () > 0)
			{
				// check if first message is our DatabaseStore (publishing)
				auto firstMsg = peer->delayedMessages.front ();
				if (firstMsg && firstMsg->GetTypeID () == eI2NPDatabaseStore
					&& i2p::data::IdentHash (firstMsg->GetPayload () + DATABASE_STORE_KEY_OFFSET)
						== i2p::context.GetIdentHash ())
					sendDatabaseStore = false; // we have it in the list already
			}
			if (sendDatabaseStore)
				session->SendLocalRouterInfo ();
			else
				session->SetTerminationTimeout (
					10); // most likely it's publishing, no follow-up messages expected, set timeout to 10 seconds
			{
				std::unique_lock l (m_PeersMutex);
				if (reject (l)) return;
				peer->numAttempts = 0;
				++peer->lookupAttempt; // the connection supersedes any lookup
				peer->router = nullptr; // we don't need RouterInfo after successive connect
				peer->sessions.push_back (session);
				try
				{
					std::lock_guard<std::mutex> networks (m_ConnectedNetworksMutex);
					m_ConnectedNetworks.Add (session, network);
				}
				catch (...)
				{
					peer->sessions.pop_back ();
					throw;
				}
			}
			session->SendI2NPMessages (peer->delayedMessages); // send and clear
		}
		else // incoming connection or peer test
		{
			if (RoutesRestricted () && !IsRestrictedPeer (ident))
			{
				// not trusted
				LogPrint (eLogWarning, "Transports: Closing untrusted inbound connection from ", ident.ToBase64 ());
				session->Done ();
				return;
			}
			if (!session->IsOutgoing ()) // incoming
				session->SendLocalRouterInfo (); // send DatabaseStore
			auto r = i2p::data::netdb.FindRouter (ident); // router should be in netdb after SessionConfirmed
			i2p::data::UpdateRouterProfile (ident,
				[] (std::shared_ptr<i2p::data::RouterProfile> profile)
				{
					if (profile) profile->Connected ();
				});
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			auto newPeer = std::make_shared<Peer> (r, ts);
			newPeer->sessions.push_back (session);
			newPeer->router = nullptr;
			{
				std::unique_lock l (m_PeersMutex);
				if (reject (l)) return;
				auto [entry, inserted] = m_Peers.emplace (ident, newPeer);
				if (!inserted) return;
				try
				{
					std::lock_guard<std::mutex> networks (m_ConnectedNetworksMutex);
					m_ConnectedNetworks.Add (session, network);
				}
				catch (...)
				{
					m_Peers.erase (entry);
					throw;
				}
			}
		}
	}

	void Transports::PeerMigrated (std::weak_ptr<TransportSession> session, const boost::asio::ip::address & address)
	{
		if (!IsRunning () || !m_Service) return;
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		boost::asio::post (*m_Service,
			[target, session, network = GetNetworkAddress (address)] ()
			{
				auto run = target.lock ();
				if (!run || !run->get ().IsRunning ()) return;
				auto & manager = run->get ();
				std::lock_guard<std::mutex> networks (manager.m_ConnectedNetworksMutex);
				manager.m_ConnectedNetworks.Migrate (session, network);
			});
	}

	void Transports::PeerDisconnected (std::weak_ptr<TransportSession> session)
	{
		if (!IsRunning () || !m_Service) return;
		std::weak_ptr<PeerEventTarget> target = m_PeerEvents;
		boost::asio::post (*m_Service,
			[target, session] ()
			{
				auto run = target.lock ();
				if (!run || !run->get ().IsRunning ()) return;
				if (auto peer = session.lock ()) run->get ().HandlePeerDisconnected (peer);
			});
	}

	void Transports::HandlePeerDisconnected (const std::shared_ptr<TransportSession> & session)
	{
		{
			std::lock_guard<std::mutex> networks (m_ConnectedNetworksMutex);
			m_ConnectedNetworks.Remove (session);
		}
		// A detached owner's disconnection cannot discard the
		// successor's pending lookup after a rapid unban.
		if (session->RetiredByBan ()) return;
		auto remoteIdentity = session->GetRemoteIdentity ();
		if (!remoteIdentity) return;
		auto ident = remoteIdentity->GetIdentHash ();
		std::shared_ptr<Peer> peer;
		bool wasConnected = false;
		{
			std::lock_guard<std::mutex> l (m_PeersMutex);
			auto it = m_Peers.find (ident);
			if (it != m_Peers.end ())
			{
				peer = it->second;
				wasConnected = peer->IsConnected ();
				peer->sessions.remove (session);
			}
		}
		if (peer)
		{
			if (!peer->IsConnected ())
			{
				if (peer->delayedMessages.size () > 0)
				{
					if (wasConnected) // we had an active session before
						peer->numAttempts = 0; // start over
					ConnectToPeer (ident, peer);
				}
				else
				{
					{
						std::lock_guard<std::mutex> l (m_PeersMutex);
						m_Peers.erase (ident);
					}
					// delete buffer of just disconnected router
					auto r = i2p::data::netdb.FindRouter (ident);
					if (r && !r->IsUpdated ()) r->ScheduleBufferToDelete ();
				}
			}
		}
	}

	bool Transports::IsConnected (const i2p::data::IdentHash & ident) const
	{
		std::lock_guard<std::mutex> l (m_PeersMutex);
		return m_Peers.contains (ident);
	}

	size_t Transports::GetNumPeers () const
	{
		std::lock_guard<std::mutex> l (m_PeersMutex);
		return m_Peers.size ();
	}

	size_t Transports::GetNumConnectedPeers () const
	{
		std::lock_guard<std::mutex> l (m_PeersMutex);
		return static_cast<size_t> (std::ranges::count_if (
			m_Peers, [] (const auto & entry) { return entry.second && !entry.second->sessions.empty (); }));
	}

	std::vector<PeerSnapshot> Transports::GetPeersSnapshot (size_t max) const
	{
		std::vector<PeerSnapshot> peers;
		std::lock_guard<std::mutex> l (m_PeersMutex);
		peers.reserve (std::min (max, m_Peers.size ()));
		for (const auto & [ident, peer] : m_Peers)
		{
			if (peers.size () >= max) break;
			uint8_t activeTransports = 0;
			if (peer)
				for (const auto & session : peer->sessions)
					if (session) activeTransports |= session->GetTransportType ();
			peers.push_back (PeerSnapshot { ident, peer ? peer->numAttempts.load () : 0,
				peer ? peer->sessions.size () : 0, activeTransports, peer ? peer->isHighBandwidth.load () : false });
		}
		return peers;
	}

	std::vector<PeerSnapshot> Transports::GetConnectedPeersSnapshot (size_t max) const
	{
		std::vector<PeerSnapshot> peers;
		if (!max) return peers;
		std::lock_guard<std::mutex> l (m_PeersMutex);
		peers.reserve (std::min (max, m_Peers.size ()));
		for (const auto & [ident, peer] : m_Peers)
		{
			if (peers.size () >= max) break;
			if (!peer || peer->sessions.empty ()) continue;
			uint8_t activeTransports = 0;
			for (const auto & session : peer->sessions)
				if (session) activeTransports |= session->GetTransportType ();
			peers.push_back (PeerSnapshot { ident, peer->numAttempts.load (), peer->sessions.size (), activeTransports,
				peer->isHighBandwidth.load () });
		}
		return peers;
	}

	void Transports::UpdatePeerParams (std::shared_ptr<const i2p::data::RouterInfo> r)
	{
		if (!r) return;
		std::shared_ptr<Peer> peer;
		{
			std::lock_guard<std::mutex> l (m_PeersMutex);
			auto it = m_Peers.find (r->GetIdentHash ());
			if (it != m_Peers.end ()) peer = it->second;
		}
		if (peer) peer->UpdateParams (r);
	}

	void Transports::HandlePeerCleanupTimer (const boost::system::error_code & ecode)
	{
		// The peer table is swept under m_PeersMutex, but session and peer
		// objects are only moved into the two local lists there and destroyed
		// after the lock is released: a session destructor tears down
		// executor-bound state and must not run while the table lock is held.
		// An established peer is asked for a fresh RouterInfo on a jittered
		// interval instead of being touched on every tick.
		if (ecode != boost::asio::error::operation_aborted)
		{
			auto ts = i2p::util::GetSecondsSinceEpoch ();
			std::list<std::shared_ptr<TransportSession>> sessionsToRemove;
			std::list<std::shared_ptr<Peer>> peersToRemove;

			{
				std::lock_guard<std::mutex> l (m_PeersMutex);
				for (auto it = m_Peers.begin (); it != m_Peers.end ();)
				{
					auto peer = it->second;
					peer->sessions.remove_if (
						[&sessionsToRemove] (std::shared_ptr<TransportSession> session) -> bool
						{
							bool remove = false;
							if (session)
							{
								if (!session->IsEstablished ())
								{
									sessionsToRemove.emplace_back (
										session); // defer session destructor call after the loop
									remove = true;
								}
							}
							else
								remove = true;
							return remove;
						});
					if (!peer->IsConnected () && ts > peer->creationTime + SESSION_CREATION_TIMEOUT)
					{
						LogPrint (eLogWarning, "Transports: Session to peer ", it->first.ToBase64 (),
							" has not been created in ", SESSION_CREATION_TIMEOUT, " seconds");
						/*	if (!it->second.router)
						{
							// if router for ident not found mark it unreachable
							auto profile = i2p::data::GetRouterProfile (it->first);
							if (profile) profile->Unreachable ();
						}	*/
						peer->isDone = true;
						peersToRemove.emplace_back (peer); // defer peer destructor call after the loop
						it = m_Peers.erase (it);
					}
					else
					{
						if (ts > peer->nextRouterInfoUpdateTime)
						{
							auto session = (!peer->sessions.empty ()) ? peer->sessions.front () : nullptr;
							if (session) session->SendLocalRouterInfo (true);
							peer->nextRouterInfoUpdateTime = ts + PEER_ROUTER_INFO_UPDATE_INTERVAL
								+ NextRandom () % PEER_ROUTER_INFO_UPDATE_INTERVAL_VARIANCE;
						}
						++it;
					}
				}
			}

			{
				std::lock_guard<std::mutex> networks (m_ConnectedNetworksMutex);
				for (const auto & session : sessionsToRemove) m_ConnectedNetworks.Remove (session);
				m_ConnectedNetworks.Prune ();
			}
			bool ipv4Testing = i2p::context.GetTesting ();
			if (!ipv4Testing)
				ipv4Testing
					= i2p::context.GetRouterInfo ().IsSSU2V4 () && (i2p::context.GetStatus () == eRouterStatusUnknown);
			bool ipv6Testing = i2p::context.GetTestingV6 ();
			if (!ipv6Testing)
				ipv6Testing = i2p::context.GetRouterInfo ().IsSSU2V6 ()
					&& (i2p::context.GetStatusV6 () == eRouterStatusUnknown);
			// if still testing or unknown, repeat peer test
			if (ipv4Testing || ipv6Testing) PeerTest (ipv4Testing, ipv6Testing);
			m_PeerCleanupTimer->expires_after (
				std::chrono::seconds (2 * SESSION_CREATION_TIMEOUT + NextRandom () % SESSION_CREATION_TIMEOUT));
			m_PeerCleanupTimer->async_wait (BindRunTimer (&Transports::HandlePeerCleanupTimer));
			// cleanup and delete sessionsToRemove and peersToRemove here
			for (auto & it : peersToRemove) it->Done ();
		}
	}

	void Transports::HandlePeerTestTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			PeerTest ();
			m_PeerTestTimer->expires_after (
				std::chrono::seconds (PEER_TEST_INTERVAL + NextRandom () % PEER_TEST_INTERVAL_VARIANCE));
			m_PeerTestTimer->async_wait (BindRunTimer (&Transports::HandlePeerTestTimer));
		}
	}

	void Transports::HandleBanListCleanupTimer (const boost::system::error_code & ecode)
	{
		if (ecode != boost::asio::error::operation_aborted)
		{
			if (!m_BanList.empty ())
			{
				auto ts = i2p::util::GetMonotonicSeconds ();
				{
					std::lock_guard<std::mutex> l (m_BanListMutex);
					for (auto it = m_BanList.begin (); it != m_BanList.end ();)
					{
						if (ts < it->second)
							it++;
						else
							it = m_BanList.erase (it);
					}
				}
			}
			m_BanListCleanupTimer->expires_after (
				std::chrono::seconds (BAN_LIST_CLEANUP_INTERVAL + NextRandom () % BAN_LIST_CLEANUP_INTERVAL_VARIANCE));
			m_BanListCleanupTimer->async_wait (BindRunTimer (&Transports::HandleBanListCleanupTimer));
		}
	}

	template <typename Filter>
	std::shared_ptr<const i2p::data::RouterInfo> Transports::GetRandomPeer (
		Filter filter, i2p::data::PeerOrdering * peerOrdering, bool client) const
	{
		// m_Peers has no stable order. Selection starts at a random index,
		// then checks adjacent entries and finally both tails. This keeps the
		// common case cheap without scanning the full table under the lock.
		// Update lastSelectionTime under lock to prevent picks within the
		// minimum interval. Look up RouterInfo after unlocking;
		// netDb may evict or reload the entry.
		bool found = false;
		i2p::data::IdentHash foundIdent;
		{
			// Hold the peer lock while selecting: session lists and peers are
			// modified on the transports thread.
			std::lock_guard<std::mutex> l (m_PeersMutex);
			auto count = m_Peers.size ();
			if (!count) return nullptr;
			std::vector<std::pair<i2p::data::IdentHash, std::shared_ptr<Peer>>> peers;
			peers.reserve (count);
			peers.assign (m_Peers.begin (), m_Peers.end ());

			auto ts = i2p::util::GetSecondsSinceEpoch ();
			size_t inds[5];
			i2p::crypto::FillRandomBytes ({ reinterpret_cast<uint8_t *> (inds), sizeof (inds) });
			inds[0] %= count;
			auto & [ident, peer] = peers[inds[0]];
			// try random peer
			if (!peer->isDone && ts > peer->lastSelectionTime + PEER_SELECTION_MIN_INTERVAL)
			{
				bool eligibleForFirstHop = peerOrdering ? peerOrdering->IsFirstHop (ident) : true;
				if (eligibleForFirstHop && filter (peer))
				{
					auto selected = inds[0];
					const auto other = inds[3] % count;
					if (other != selected && TunnelPerformance::Compare (client, static_cast<uint32_t> (inds[4])))
					{
						const auto & [candidate, alternate] = peers[other];
						if (!alternate->isDone && ts > alternate->lastSelectionTime + PEER_SELECTION_MIN_INTERVAL
							&& (!peerOrdering || peerOrdering->IsFirstHop (candidate)) && filter (alternate))
						{
							// Only resident state is read under the
							// peer lock. Charge the winner alone.
							const auto now = i2p::util::GetMonotonicSeconds ();
							auto tier = [now] (const auto & id)
							{
								const auto profile = GetRouterProfileIfExists (id);
								return profile ? profile->Performance (now) : TunnelPerformance::Tier::Unknown;
							};
							if (tier (candidate) > tier (ident)) selected = other;
						}
					}
					foundIdent = peers[selected].first;
					peers[selected].second->lastSelectionTime = ts;
					found = true;
				}
			}
			if (!found)
			{
				// try some peers around
				if (inds[0])
				{
					// before
					inds[1] %= inds[0];
					inds[1] = (inds[1] + inds[0]) / 2;
				}
				else
					inds[1] = 0;
				if (inds[0] < peers.size () - 1)
				{
					// after
					inds[2] %= (peers.size () - 1 - inds[0]);
					inds[2] /= 2;
					inds[2] += inds[0];
				}
				else
					inds[2] = inds[0];
				// from inds[1] to inds[2]
				for (auto i = inds[1]; i < inds[2]; i++)
				{
					auto & [otherIdent, otherPeer] = peers[i];
					if (!otherPeer->isDone && ts > otherPeer->lastSelectionTime + PEER_SELECTION_MIN_INTERVAL)
					{
						bool eligibleForFirstHop = peerOrdering ? peerOrdering->IsFirstHop (otherIdent) : true;
						if (eligibleForFirstHop && filter (otherPeer))
						{
							foundIdent = otherIdent;
							otherPeer->lastSelectionTime = ts;
							found = true;
							break;
						}
					}
				}

				if (!found)
				{
					// still not found, try from the beginning to inds[1]
					for (size_t i = 0; i < inds[1]; i++)
					{
						auto & [otherIdent, otherPeer] = peers[i];
						if (!otherPeer->isDone && ts > otherPeer->lastSelectionTime + PEER_SELECTION_MIN_INTERVAL)
						{
							bool eligibleForFirstHop = peerOrdering ? peerOrdering->IsFirstHop (otherIdent) : true;
							if (eligibleForFirstHop && filter (otherPeer))
							{
								foundIdent = otherIdent;
								otherPeer->lastSelectionTime = ts;
								found = true;
								break;
							}
						}
					}

					if (!found)
					{
						// still not found, try from inds[2] to the end
						for (auto i = inds[2]; i < peers.size (); i++)
						{
							auto & [otherIdent, otherPeer] = peers[i];
							if (!otherPeer->isDone && ts > otherPeer->lastSelectionTime + PEER_SELECTION_MIN_INTERVAL)
							{
								bool eligibleForFirstHop = peerOrdering ? peerOrdering->IsFirstHop (otherIdent) : true;
								if (eligibleForFirstHop && filter (otherPeer))
								{
									foundIdent = otherIdent;
									otherPeer->lastSelectionTime = ts;
									found = true;
									break;
								}
							}
						}
					}
				}
			}
		}
		return found ? i2p::data::netdb.FindRouter (foundIdent) : nullptr;
	}

	std::shared_ptr<const i2p::data::RouterInfo> Transports::GetRandomPeer (
		bool isHighBandwidth, i2p::data::PeerOrdering * peerOrdering, bool client) const
	{
		const bool limited = i2p::context.IsLimitedConnectivity ();
		return GetRandomPeer (
			[isHighBandwidth, this] (std::shared_ptr<const Peer> peer) -> bool
			{
				using Reason = SelectionDecisions::Transport;
				auto reject = [] (Reason reason)
				{
					SelectionDecisions::Record (reason);
					return false;
				};
				if (!peer->IsConnected ()) return reject (Reason::Disconnected);
				if (!peer->isEligible) return reject (Reason::Ineligible);
				if (isHighBandwidth && !peer->isHighBandwidth) return reject (Reason::Bandwidth);
				auto session = peer->sessions.front ();
				if (session->GetSendQueueSize () > PEER_ROUTER_INFO_OVERLOAD_QUEUE_SIZE) return reject (Reason::Queue);
				if (session->IsSlow ()) return reject (Reason::Slow);
				if (session->IsBandwidthExceeded (peer->isHighBandwidth)) return reject (Reason::Quota);
				if (IsCheckReserved ())
				{
					// check if max num connections from subnet is not exceeded
					std::lock_guard<std::mutex> l (m_ConnectedNetworksMutex);
					if (m_ConnectedNetworks.Count (session) > MAX_NUM_CONNECTIONS_FROM_SUBNET_FOR_PEER)
						return reject (Reason::Subnet);
				}
				SelectionDecisions::Record (Reason::Accepted);
				return true;
			},
			limited ? nullptr : peerOrdering, client && !limited);
	}

	bool Transports::ConfigureTrustedRoutes (bool enabled, std::string_view families, std::string_view routers,
		const i2p::data::Families & registry)
	{
		// An absent list is optional, including for hidden-only configurations.
		// An empty field inside a supplied list is always an error.
		auto parseList = [] (std::string_view list, auto accept)
		{
			if (list.empty ()) return true;
			for (;;)
			{
				const auto comma = list.find (',');
				const auto token = list.substr (0, comma);
				if (token.empty () || !accept (token)) return false;
				if (comma == std::string_view::npos) return true;
				list.remove_prefix (comma + 1);
			}
		};
		decltype (m_TrustedFamilies) resolved;
		decltype (m_TrustedRouters) identities;
		if (enabled)
		{
			auto addFamily = [&] (std::string_view token)
			{
				if (token.size () > 64 || token.find ('\0') != std::string_view::npos
					|| token.find_first_of (" \t\r\n\v\f") != std::string_view::npos)
					return false;
				std::string name (token);
				boost::to_lower (name);
				const auto id = registry.GetRouteFamilyID (name);
				if (!id) return false;
				if (std::ranges::find (resolved, id) == resolved.end ()) resolved.push_back (id);
				return true;
			};
			auto hashes = i2p::data::ParseIdentHashes (routers);
			if (!hashes || !parseList (families, addFamily)) return false;
			identities.insert (hashes->begin (), hashes->end ());
		}
		// Disabled startup must also retire both lists after an in-process restart.
		std::scoped_lock lock (m_FamilyMutex, m_TrustedRoutersMutex);
		m_TrustedFamilies.swap (resolved);
		m_TrustedRouters.swap (identities);
		return true;
	}

	void Transports::RestrictRoutesToRouters (const std::vector<i2p::data::IdentHash> & routers)
	{
		std::lock_guard<std::mutex> lock (m_TrustedRoutersMutex);
		m_TrustedRouters.clear ();
		for (const auto & ri : routers) m_TrustedRouters.insert (ri);
	}

	bool Transports::RoutesRestricted () const
	{
		{
			std::lock_guard<std::mutex> routerslock (m_TrustedRoutersMutex);
			if (!m_TrustedRouters.empty ()) return true;
		}
		{
			std::lock_guard<std::mutex> famlock (m_FamilyMutex);
			if (!m_TrustedFamilies.empty ()) return true;
		}
		return false;
	}

	std::shared_ptr<const i2p::data::RouterInfo> Transports::GetRestrictedPeer ()
	{
		{
			std::lock_guard<std::mutex> l (m_FamilyMutex);
			i2p::data::FamilyID fam = 0;
			auto sz = m_TrustedFamilies.size ();
			if (sz > 1)
			{
				auto it = m_TrustedFamilies.begin ();
				std::advance (it, NextRandom () % sz);
				fam = *it;
			}
			else if (sz == 1)
			{
				fam = m_TrustedFamilies[0];
			}
			if (fam)
			{
				auto peer = i2p::data::netdb.GetRandomRouterInFamily (fam);
				if (peer) return peer;
			}
		}
		{
			std::lock_guard<std::mutex> l (m_TrustedRoutersMutex);
			auto sz = m_TrustedRouters.size ();
			if (sz)
			{
				auto it = m_TrustedRouters.begin ();
				if (sz > 1) std::advance (it, NextRandom () % sz);
				return i2p::data::netdb.FindRouter (*it);
			}
		}
		return nullptr;
	}

	bool Transports::IsTrustedRouter (const i2p::data::IdentHash & ih) const
	{
		// RestrictRoutesToRouters can replace this set while other threads
		// query it. Even an emptiness test must hold the mutex.
		std::lock_guard<std::mutex> l (m_TrustedRoutersMutex);
		return m_TrustedRouters.contains (ih);
	}

	bool Transports::IsRestrictedPeer (const i2p::data::IdentHash & ih) const
	{
		if (IsTrustedRouter (ih)) return true;

		{
			std::lock_guard<std::mutex> l (m_FamilyMutex);
			auto ri = i2p::data::netdb.FindRouter (ih);
			if (!ri) return false;
			for (const auto & fam : m_TrustedFamilies)
				if (ri->IsFamily (fam)) return true;
		}
		return false;
	}

	void Transports::SetOnline (bool online)
	{
		if (m_IsOnline.exchange (online) != online)
		{
			m_Connectivity.Reset ();
			i2p::util::Events ().Record (i2p::util::RouterEvents::Kind::Online, !online, online);
			if (online)
			{
				// Callers are the admin queue and the signal thread (SIGCONT),
				// never the transports thread. PeerTest() creates timers on and
				// reads transport state from the service, so marshal it there.
				// The posted handler holds the lifetime authority and the run
				// generation: it may run after Stop() (or never, if the owner
				// is destroyed with the queue still populated).
				if (m_Service)
				{
					const uint64_t generation = m_RunGeneration.load (std::memory_order_acquire);
					const std::weak_ptr<void> lifetime = m_LifetimeToken;
					boost::asio::post (*m_Service,
						[this, generation, lifetime] ()
						{
							if (lifetime.expired ()) return;
							if (!m_IsRunning.load (std::memory_order_acquire)) return;
							if (generation != m_RunGeneration.load (std::memory_order_acquire)) return;
							PeerTest ();
						});
				}
			}
			else
				i2p::context.SetError (eRouterErrorOffline);
		}
	}

	int Transports::GetLocalDelay () const
	{
		return (i2p::context.GetStatus () == eRouterStatusProxy) ? 1000 : 0; // 1 sec for proxy. TODO: implement param
	}

	bool Transports::IsInReservedRange (const boost::asio::ip::address & host) const
	{
		return IsCheckReserved () && i2p::util::net::IsInReservedRange (host);
	}

	bool Transports::IsBanned (const boost::asio::ip::address & addr)
	{
		std::lock_guard<std::mutex> l (m_BanListMutex);
		auto it = m_BanList.find (addr);
		if (it != m_BanList.end ())
		{
			if (it->second > i2p::util::GetMonotonicSeconds ())
				return true;
			else
				m_BanList.erase (it);
		}
		return false;
	}

	bool Transports::AddBan (const boost::asio::ip::address & addr)
	{
		auto ts = i2p::util::GetMonotonicSeconds () + IP_BAN_TIME + NextRandom () % IP_BAN_TIME_VARIANCE;
		std::lock_guard<std::mutex> l (m_BanListMutex);
		return m_BanList.emplace (addr, ts).second;
	}

	boost::asio::ip::address Transports::GetNetworkAddress (const boost::asio::ip::address & addr) const
	{
		if (!addr.is_unspecified ())
		{
			if (addr.is_v4 ())
				return boost::asio::ip::network_v4 (addr.to_v4 (), 24).network (); // /24
			else
			{
				if (i2p::util::net::IsYggdrasilAddress (addr))
				{
					// change to 2xx range
					auto bytes = addr.to_v6 ().to_bytes ();
					bytes[0] = 0x02;
					return boost::asio::ip::network_v6 (boost::asio::ip::address_v6 (bytes), 64).network (); // /64
				}
				return boost::asio::ip::network_v6 (addr.to_v6 (), 56).network (); // /56
			}
		}
		return boost::asio::ip::address ();
	}

	bool Transports::IsTooManyConnectionsFromSubnet (std::shared_ptr<const i2p::data::RouterInfo> r) const
	{
		if (!r || !IsCheckReserved ()) return false;
		auto addresses = r->GetAddresses ();
		if (!addresses) return false;
		for (auto & address : *addresses)
			if (address && !address->host.is_unspecified ())
			{
				auto networkAddr = GetNetworkAddress (address->host);
				if (!networkAddr.is_unspecified ())
				{
					std::lock_guard<std::mutex> l (m_ConnectedNetworksMutex);
					if (m_ConnectedNetworks.Count (networkAddr) > MAX_NUM_CONNECTIONS_FROM_SUBNET_FOR_PEER) return true;
				}
			}
		return false;
	}

	void InitAddressFromIface ()
	{
		bool ipv6;
		i2p::config::GetOption ("ipv6", ipv6);
		bool ipv4;
		i2p::config::GetOption ("ipv4", ipv4);

		// ifname -> address
		std::string ifname;
		i2p::config::GetOption ("ifname", ifname);
		if (ipv4 && i2p::config::IsDefault ("address4"))
		{
			std::string ifname4;
			i2p::config::GetOption ("ifname4", ifname4);
			if (!ifname4.empty ())
				i2p::config::SetOption ("address4",
					i2p::util::net::FormatAddress (i2p::util::net::GetInterfaceAddress (ifname4, false))); // v4
			else if (!ifname.empty ())
				i2p::config::SetOption ("address4",
					i2p::util::net::FormatAddress (i2p::util::net::GetInterfaceAddress (ifname, false))); // v4
		}
		if (ipv6 && i2p::config::IsDefault ("address6"))
		{
			std::string ifname6;
			i2p::config::GetOption ("ifname6", ifname6);
			if (!ifname6.empty ())
				i2p::config::SetOption ("address6",
					i2p::util::net::FormatAddress (i2p::util::net::GetInterfaceAddress (ifname6, true))); // v6
			else if (!ifname.empty ())
				i2p::config::SetOption ("address6",
					i2p::util::net::FormatAddress (i2p::util::net::GetInterfaceAddress (ifname, true))); // v6
		}
	}

	void InitTransports ()
	{
		bool ipv6;
		i2p::config::GetOption ("ipv6", ipv6);
		bool ipv4;
		i2p::config::GetOption ("ipv4", ipv4);
		bool ygg;
		i2p::config::GetOption ("meshnets.yggdrasil", ygg);
		uint16_t port;
		i2p::config::GetOption ("port", port);
		bool stan;
		i2p::config::GetOption ("stan", stan);

		boost::asio::ip::address_v6 yggaddr;
		if (ygg)
		{
			std::string yggaddress;
			i2p::config::GetOption ("meshnets.yggaddress", yggaddress);
			if (!yggaddress.empty ())
			{
				yggaddr = boost::asio::ip::make_address (yggaddress).to_v6 ();
				if (yggaddr.is_unspecified () || !i2p::util::net::IsYggdrasilAddress (yggaddr)
					|| !i2p::util::net::IsLocalAddress (yggaddr))
				{
					LogPrint (eLogWarning, "Transports: Can't find Yggdrasil address ", yggaddress);
					ygg = false;
				}
			}
			else
			{
				yggaddr = i2p::util::net::GetYggdrasilAddress ();
				if (yggaddr.is_unspecified ())
				{
					LogPrint (eLogWarning, "Transports: Yggdrasil is not running. Disabled");
					ygg = false;
				}
			}
		}

		bool ntcp2, ssu2;
		i2p::config::GetOption ("ntcp2.enabled", ntcp2);
		i2p::config::GetOption ("ssu2.enabled", ssu2);
		if (ipv6 && i2p::util::net::GetClearnetIPV6Address ().is_unspecified ())
		{
			std::string ntcp2proxy;
			i2p::config::GetOption ("ntcp2.proxy", ntcp2proxy);
			std::string ssu2proxy;
			i2p::config::GetOption ("ssu2.proxy", ssu2proxy);
			if ((!ntcp2 || ntcp2proxy.empty ()) && (!ssu2 || ssu2proxy.empty ()))
			{
				LogPrint (eLogWarning, "Transports: Clearnet ipv6 not found. Disabled");
				ipv6 = false;
			}
		}

		if (!i2p::config::IsDefault ("port"))
		{
			LogPrint (eLogInfo, "Transports: Accepting incoming connections at port ", port);
			i2p::context.UpdatePort (port);
		}
		i2p::context.SetSupportsV6 (ipv6);
		i2p::context.SetSupportsV4 (ipv4);
		i2p::context.SetSupportsMesh (ygg, yggaddr);

		if (ntcp2)
		{
			const bool published = i2p::config::PublishTransport (i2p::config::RouterTransport::NTCP2);
			int ntcp2version = 2;
#if OPENSSL_PQ
			i2p::config::GetOption ("ntcp2.version", ntcp2version);
#ifdef LIBRESSL_VERSION_NUMBER
			if (ntcp2version == 3) ntcp2version = 2; // ML-KEM-512 is unavailable
#endif
#endif
			if (published)
			{
				uint16_t ntcp2port;
				i2p::config::GetOption ("ntcp2.port", ntcp2port);
				if (!ntcp2port) ntcp2port = port; // use standard port
				i2p::context.PublishNTCP2Address (ntcp2port, true, ipv4, ipv6, false, ntcp2version); // publish
				if (ipv6)
				{
					std::string ipv6Addr;
					i2p::config::GetOption ("ntcp2.addressv6", ipv6Addr);
					auto addr = boost::asio::ip::make_address (ipv6Addr).to_v6 ();
					if (!addr.is_unspecified () && addr != boost::asio::ip::address_v6::any ())
						i2p::context.UpdateNTCP2V6Address (addr); // set ipv6 address if configured
				}
			}
			else
				i2p::context.PublishNTCP2Address (port, false, ipv4, ipv6, false, ntcp2version); // unpublish
		}
		if (ygg)
		{
			i2p::context.PublishNTCP2Address (port, true, false, false, true, 2);
			i2p::context.UpdateNTCP2V6Address (yggaddr);
			if (!ipv4 && !ipv6) i2p::context.SetStatus (eRouterStatusMesh);
		}
		if (ssu2 && i2p::config::IsDefault ("ssu2.enabled") && !ipv4 && !ipv6)
			ssu2 = false; // don't enable ssu2 for yggdrasil only router
		if (ssu2)
		{
			int ssu2version = 2;
#if OPENSSL_PQ
			i2p::config::GetOption ("ssu2.version", ssu2version);
#ifdef LIBRESSL_VERSION_NUMBER
			if (ssu2version == 3) ssu2version = 2; // ML-KEM-512 is unavailable
#endif
#endif
			uint16_t ssu2port;
			i2p::config::GetOption ("ssu2.port", ssu2port);
			if (!ssu2port && port) ssu2port = port;
			const bool published = i2p::config::PublishTransport (i2p::config::RouterTransport::SSU2);
			i2p::context.PublishSSU2Address (ssu2port, published, ipv4, ipv6, ssu2version);
		}
		if (stan) i2p::context.SetStatus (eRouterStatusStan);
	}
}
}

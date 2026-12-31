/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ClientContext.
 *
 * Orchestrates client startup and teardown: it creates the shared local
 * destination, starts the address book, proxies, configured tunnels,
 * SAM, BOB, I2CP and torrent RPC servers, and parses tunnel sections
 * and I2CP options on reload. Destinations and tunnels are tracked so
 * they can be replaced or stopped without dangling references.
 *
 */

#include <charconv>
#include <set>
#include <limits>
#include <type_traits>
#include <openssl/evp.h>
#include "Modern.h"
#include "PrivateLeaf.h"
#include "Random.h"
#include <iostream>
#include <sstream>
#include <utility>
#include <condition_variable>
#include <chrono>
#include "Timestamp.h"
#include <boost/property_tree/ptree.hpp>
#include "TunnelConfigInput.h"
#include "TunnelConfigParser.h"
#include "Config.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "Log.h"
#include "Identity.h"
#include "Crypto.h"
#include "util.h"
#include "ClientContext.h"
#include "HTTPProxy.h"
#include "SOCKS.h"
#include "MatchedDestination.h"
#include "TunnelDestinationCache.h"

namespace i2p
{
namespace client
{
	ClientContext context;

	namespace
	{
		// Resolve only names already present in the local address book,
		// including the local www. alias. Never trigger a lookup query.
		i2p::stream::StreamingPeerResolver MakeLocalPeerResolver (AddressBook & book)
		{
			return [&book] (std::string_view host) -> std::optional<i2p::data::IdentHash>
			{
				auto address = book.FindAddress (host);
				if (!address && host.size () > 4 && host.starts_with ("www."))
					address = book.FindAddress (host.substr (4));
				if (address && address->IsIdentHash ()) return address->identHash;
				return std::nullopt;
			};
		}
	} // namespace

	std::string_view ClientContext::OfflineState (uint32_t expiry, uint64_t now) noexcept
	{
		if (!expiry) return "online";
		if (expiry <= now) return "expired";
		if (expiry - now <= 11 * 60) return "urgent";
		if (expiry - now <= 30 * 24 * 60 * 60) return "soon";
		return "valid";
	}

	// The reader owns only its queue and the admission gate. A read
	// cannot retain a service, create keys or choose another source.
	struct ClientContext::OfflineRegistry
	{
		using Clock = std::chrono::steady_clock;
		struct Entry
		{
			std::string leaf;
			std::weak_ptr<void> owner;
			std::weak_ptr<ClientDestination> destination;
			std::function<bool ()> running;
			Clock::time_point next { }, earliest { };
			std::string_view previous;
			bool failed = false;
			bool revoked = false;
		};
		std::mutex lifecycle;
		std::condition_variable wake;
		std::map<std::string, std::shared_ptr<Entry>> entries;
		bool stopping = false;

		// Invalidate even a stop/start of the same owner. Only
		// the single reader may clear revocation on a new read.
		void Invalidate (const std::string & name)
		{
			const auto found = entries.find (name);
			if (found == entries.end ()) return;
			found->second->revoked = true;
			found->second->next = found->second->earliest;
			wake.notify_one ();
		}

		void Run ()
		{
			std::unique_lock gate (lifecycle);
			while (!stopping)
			{
				auto selected = std::min_element (entries.begin (), entries.end (),
					[] (const auto & a, const auto & b) { return a.second->next < b.second->next; });
				const auto now = Clock::now ();
				if (selected == entries.end () || selected->second->next > now)
				{
					const auto deadline
						= selected == entries.end () ? now + std::chrono::minutes (5) : selected->second->next;
					wake.wait_until (gate, deadline);
					continue;
				}
				const auto entry = selected->second;
				entry->earliest = now + std::chrono::seconds (15);
				entry->next = now + std::chrono::minutes (5);
				if (!entry->running ()) continue;
				entry->revoked = false;
				gate.unlock ();
				i2p::data::PrivateKeys candidate;
				bool parsed = false;
				try
				{
					if (!entry->leaf.empty ())
					{
						const auto spec = i2p::data::ClassifyPrivateInput (entry->leaf);
						parsed = ReadPrivateLeaf (entry->leaf.c_str (), spec.kind ? spec.limit : 65536,
							[&] (std::string_view bytes)
							{
								return candidate.FromBuffer (
										   reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ())
									== bytes.size ()
									&& candidate.IsOfflineSignature ();
							});
					}
				}
				catch (const std::exception &)
				{
				}
				gate.lock ();
				// A replacement may reuse both name and identity.
				// Only the same admission can finish this read.
				if (stopping || entry->revoked
					|| std::none_of (
						entries.begin (), entries.end (), [&] (const auto & item) { return item.second == entry; })
					|| !entry->running ())
					continue;
				auto destination = entry->destination.lock ();
				if (!destination) continue;
				bool accepted = false;
				try
				{
					const auto active = destination->GetPrivateKeysSnapshot ();
					accepted = parsed
						&& (candidate.GetOfflineSignature () == active->GetOfflineSignature ()
							|| destination->UpdateOfflineSignature (candidate));
				}
				catch (const std::exception &)
				{
				}
				if (!accepted && !entry->failed)
					LogPrint (eLogWarning, "Clients: Offline renewal unavailable, retaining current authorization");
				entry->failed = !accepted;
				const auto expiry = destination->GetPrivateKeysSnapshot ()->OfflineExpiration ();
				const auto state = OfflineState (expiry, i2p::util::GetSecondsSinceEpoch ());
				if (state != entry->previous && state != "valid" && state != "online")
					LogPrint (eLogWarning, "Clients: Offline tunnel signature status ", state);
				entry->previous = state;
			}
		}
	};

	template <typename Service>
	void ClientContext::WatchOffline (
		const std::string & name, const std::string & leaf, const std::shared_ptr<Service> & service)
	{
		// Called on successful installation under m_TunnelLifecycle.
		m_Offline->entries.erase (name);
		auto destination = service->GetLocalDestination ();
		if (!destination || !destination->GetPrivateKeysSnapshot ()->IsOfflineSignature ()) return;
		try
		{
			if (m_Offline->entries.size () >= 1024) throw std::length_error ("Offline watch capacity");
			auto entry = std::make_shared<OfflineRegistry::Entry> ();
			// Legacy paths outside the fixed private root remain
			// startup-only. Never borrow another artifact selector.
			const auto spec = i2p::data::ClassifyPrivateInput (leaf);
			const bool delegated = i2p::data::RequiresArtifactStorage ();
			if ((i2p::data::IsManagedLeaf (i2p::data::StorageArtifact::TunnelIdentity, leaf)
					|| (!spec.kind && !delegated))
				&& !leaf.empty () && leaf.size () <= 255 && leaf != "." && leaf != ".."
				&& leaf.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")
					== leaf.npos)
				entry->leaf = leaf;
			entry->owner = service;
			entry->destination = destination;
			entry->running = [weak = std::weak_ptr<Service> (service)]
			{
				auto owner = weak.lock ();
				return owner && owner->IsRunning ();
			};
			if (!m_OfflineReader.joinable ())
			{
				m_Offline->stopping = false;
				m_OfflineReader = std::jthread ([registry = m_Offline] { registry->Run (); });
			}
			m_Offline->entries.emplace (name, std::move (entry));
			m_Offline->wake.notify_one ();
		}
		catch (const std::exception &)
		{
			LogPrint (eLogWarning, "Clients: Offline tunnel monitor unavailable");
		}
	}

	template void ClientContext::WatchOffline<I2PServerTunnel> (
		const std::string &, const std::string &, const std::shared_ptr<I2PServerTunnel> &);

	void ClientContext::StopOfflineReader ()
	{
		{
			std::lock_guard gate (m_TunnelLifecycle);
			m_Offline->stopping = true;
			m_Offline->entries.clear ();
		}
		m_Offline->wake.notify_one ();
		if (m_OfflineReader.joinable ()) m_OfflineReader.join ();
	}

	ClientContext::ClientContext ()
		: m_SharedLocalDestination (nullptr)
		, m_Offline (std::make_shared<OfflineRegistry> ())
		, m_TunnelLifecycle (m_Offline->lifecycle)
	{
	}

	ClientContext::~ClientContext ()
	{
		StopOfflineReader ();
		// Clear published pointers before destroying any generation.
		// Runtime stopped generations are retained until full Stop() or
		// this destructor so a concurrent raw getter cannot observe freed
		// memory while runtime administration replaces a service.
		m_PublishedSamBridge.store (nullptr, std::memory_order_release);
		m_PublishedBobChannel.store (nullptr, std::memory_order_release);
		m_PublishedI2CPServer.store (nullptr, std::memory_order_release);
		// Preserve the historical destruction order (SAM, BOB, I2CP). Stop()
		// already resets these; the explicit resets keep the destructor
		// correct when the context is torn down without a preceding Stop().
		m_SamBridge.reset ();
		m_BOBCommandChannel.reset ();
		m_I2CPServer.reset ();
		for (size_t i = 0; i < m_RetiredSamCount; ++i) m_RetiredSamBridges[i].reset ();
		for (size_t i = 0; i < m_RetiredBobCount; ++i) m_RetiredBobChannels[i].reset ();
		for (size_t i = 0; i < m_RetiredI2CPCount; ++i) m_RetiredI2CPServers[i].reset ();
		m_RetiredSamCount = m_RetiredBobCount = m_RetiredI2CPCount = 0;
	}

	RuntimeServiceStates ClientContext::GetRuntimeServiceStates () const
	{
		RuntimeServiceStates states;
		bool configured = false;
		i2p::config::GetOption ("sam.enabled", configured);
		states.sam.configured = configured;
		configured = false;
		i2p::config::GetOption ("bob.enabled", configured);
		states.bob.configured = configured;
		configured = false;
		i2p::config::GetOption ("i2cp.enabled", configured);
		states.i2cp.configured = configured;
		states.sam.running = m_PublishedSamBridge.load (std::memory_order_acquire) != nullptr;
		states.bob.running = m_PublishedBobChannel.load (std::memory_order_acquire) != nullptr;
		states.i2cp.running = m_PublishedI2CPServer.load (std::memory_order_acquire) != nullptr;
		return states;
	}

	RuntimeServiceTransition ClientContext::StartSamRuntime (std::string & error)
	{
		if (m_PublishedSamBridge.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyRunning;
		if (m_RetiredSamCount >= MAX_RETIRED_RUNTIME_SERVICES)
		{
			error = "SAM runtime restart limit reached; restart the router";
			return RuntimeServiceTransition::Failed;
		}
		try
		{
			std::string samAddr;
			i2p::config::GetOption ("sam.address", samAddr);
			uint16_t samPortTCP = 0;
			i2p::config::GetOption ("sam.port", samPortTCP);
			uint16_t samPortUDP = 0;
			i2p::config::GetOption ("sam.portudp", samPortUDP);
			bool singleThread = false;
			i2p::config::GetOption ("sam.singlethread", singleThread);
			bool requireAuth = false;
			i2p::config::GetOption ("sam.auth", requireAuth);
			bool requireTLS = false;
			i2p::config::GetOption ("sam.tls", requireTLS);
			uint16_t pingInterval = 0;
			i2p::config::GetOption ("sam.pinginterval", pingInterval);
			auto policy = requireAuth ? LocalClientAuth::Load (LocalClientAuth::Service::SAM) : nullptr;
			auto tls = requireTLS ? LocalClientTLS::Load (LocalClientTLS::Service::SAM) : nullptr;
			auto candidate = std::make_unique<SAMBridge> (
				samAddr, samPortTCP, samPortUDP, singleThread, policy, tls, pingInterval);
			candidate->Start ();
			m_SamBridge = std::move (candidate);
			m_PublishedSamBridge.store (m_SamBridge.get (), std::memory_order_release);
			return RuntimeServiceTransition::Started;
		}
		catch (const std::exception & e)
		{
			error = e.what ();
		}
		catch (...)
		{
			error = "SAM service start failed";
		}
		return RuntimeServiceTransition::Failed;
	}

	RuntimeServiceTransition ClientContext::StopSamRuntime (std::string & error)
	{
		if (!m_PublishedSamBridge.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyStopped;
		if (!m_SamBridge)
		{
			m_PublishedSamBridge.store (nullptr, std::memory_order_release);
			return RuntimeServiceTransition::Stopped;
		}
		m_PublishedSamBridge.store (nullptr, std::memory_order_release);
		try
		{
			LogPrint (eLogInfo, "Clients: Stopping SAM bridge");
			m_SamBridge->Stop ();
		}
		catch (const std::exception & e)
		{
			m_PublishedSamBridge.store (m_SamBridge.get (), std::memory_order_release);
			error = e.what ();
			return RuntimeServiceTransition::Failed;
		}
		catch (...)
		{
			m_PublishedSamBridge.store (m_SamBridge.get (), std::memory_order_release);
			error = "SAM service stop failed";
			return RuntimeServiceTransition::Failed;
		}
		if (m_RetiredSamCount < MAX_RETIRED_RUNTIME_SERVICES)
			m_RetiredSamBridges[m_RetiredSamCount++] = std::move (m_SamBridge);
		else
			m_SamBridge.reset ();
		return RuntimeServiceTransition::Stopped;
	}

	RuntimeServiceTransition ClientContext::StartBobRuntime (std::string & error)
	{
		if (m_PublishedBobChannel.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyRunning;
		if (m_RetiredBobCount >= MAX_RETIRED_RUNTIME_SERVICES)
		{
			error = "BOB runtime restart limit reached; restart the router";
			return RuntimeServiceTransition::Failed;
		}
		try
		{
			std::string bobAddr;
			i2p::config::GetOption ("bob.address", bobAddr);
			uint16_t bobPort = 0;
			i2p::config::GetOption ("bob.port", bobPort);
			auto candidate = std::make_unique<BOBCommandChannel> (bobAddr, bobPort);
			candidate->Start ();
			m_BOBCommandChannel = std::move (candidate);
			m_PublishedBobChannel.store (m_BOBCommandChannel.get (), std::memory_order_release);
			return RuntimeServiceTransition::Started;
		}
		catch (const std::exception & e)
		{
			error = e.what ();
		}
		catch (...)
		{
			error = "BOB service start failed";
		}
		return RuntimeServiceTransition::Failed;
	}

	RuntimeServiceTransition ClientContext::StopBobRuntime (std::string & error)
	{
		if (!m_PublishedBobChannel.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyStopped;
		if (!m_BOBCommandChannel)
		{
			m_PublishedBobChannel.store (nullptr, std::memory_order_release);
			return RuntimeServiceTransition::Stopped;
		}
		m_PublishedBobChannel.store (nullptr, std::memory_order_release);
		try
		{
			LogPrint (eLogInfo, "Clients: Stopping BOB command channel");
			m_BOBCommandChannel->Stop ();
		}
		catch (const std::exception & e)
		{
			m_PublishedBobChannel.store (m_BOBCommandChannel.get (), std::memory_order_release);
			error = e.what ();
			return RuntimeServiceTransition::Failed;
		}
		catch (...)
		{
			m_PublishedBobChannel.store (m_BOBCommandChannel.get (), std::memory_order_release);
			error = "BOB service stop failed";
			return RuntimeServiceTransition::Failed;
		}
		if (m_RetiredBobCount < MAX_RETIRED_RUNTIME_SERVICES)
			m_RetiredBobChannels[m_RetiredBobCount++] = std::move (m_BOBCommandChannel);
		else
			m_BOBCommandChannel.reset ();
		return RuntimeServiceTransition::Stopped;
	}

	RuntimeServiceTransition ClientContext::StartI2CPRuntime (std::string & error)
	{
		if (m_PublishedI2CPServer.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyRunning;
		if (m_RetiredI2CPCount >= MAX_RETIRED_RUNTIME_SERVICES)
		{
			error = "I2CP runtime restart limit reached; restart the router";
			return RuntimeServiceTransition::Failed;
		}
		try
		{
			std::string i2cpAddr;
			i2p::config::GetOption ("i2cp.address", i2cpAddr);
			uint16_t i2cpPort = 0;
			i2p::config::GetOption ("i2cp.port", i2cpPort);
			bool singleThread = false;
			i2p::config::GetOption ("i2cp.singlethread", singleThread);
			bool requireAuth = false, strict = true;
			i2p::config::GetOption ("i2cp.auth", requireAuth);
			bool requireTLS = false;
			i2p::config::GetOption ("i2cp.tls", requireTLS);
			i2p::config::GetOption ("i2cp.authstrict", strict);
			auto policy = requireAuth ? LocalClientAuth::Load (LocalClientAuth::Service::I2CP) : nullptr;
			auto tls = requireTLS ? LocalClientTLS::Load (LocalClientTLS::Service::I2CP) : nullptr;
			auto candidate = std::make_unique<I2CPServer> (i2cpAddr, i2cpPort, singleThread, policy, strict, tls);
			candidate->Start ();
			m_I2CPServer = std::move (candidate);
			m_PublishedI2CPServer.store (m_I2CPServer.get (), std::memory_order_release);
			return RuntimeServiceTransition::Started;
		}
		catch (const std::exception & e)
		{
			error = e.what ();
		}
		catch (...)
		{
			error = "I2CP service start failed";
		}
		return RuntimeServiceTransition::Failed;
	}

	RuntimeServiceTransition ClientContext::StopI2CPRuntime (std::string & error)
	{
		if (!m_PublishedI2CPServer.load (std::memory_order_acquire)) return RuntimeServiceTransition::AlreadyStopped;
		if (!m_I2CPServer)
		{
			m_PublishedI2CPServer.store (nullptr, std::memory_order_release);
			return RuntimeServiceTransition::Stopped;
		}
		m_PublishedI2CPServer.store (nullptr, std::memory_order_release);
		try
		{
			LogPrint (eLogInfo, "Clients: Stopping I2CP");
			m_I2CPServer->Stop ();
		}
		catch (const std::exception & e)
		{
			m_PublishedI2CPServer.store (m_I2CPServer.get (), std::memory_order_release);
			error = e.what ();
			return RuntimeServiceTransition::Failed;
		}
		catch (...)
		{
			m_PublishedI2CPServer.store (m_I2CPServer.get (), std::memory_order_release);
			error = "I2CP service stop failed";
			return RuntimeServiceTransition::Failed;
		}
		if (m_RetiredI2CPCount < MAX_RETIRED_RUNTIME_SERVICES)
			m_RetiredI2CPServers[m_RetiredI2CPCount++] = std::move (m_I2CPServer);
		else
			m_I2CPServer.reset ();
		return RuntimeServiceTransition::Stopped;
	}

	RuntimeServiceTransition ClientContext::SetRuntimeService (
		RuntimeService service, bool enabled, std::string & error)
	{
		error.clear ();
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_Offline && m_Offline->stopping)
		{
			error = "router is stopping";
			return RuntimeServiceTransition::Failed;
		}
		switch (service)
		{
		case RuntimeService::Sam: return enabled ? StartSamRuntime (error) : StopSamRuntime (error);
		case RuntimeService::Bob: return enabled ? StartBobRuntime (error) : StopBobRuntime (error);
		case RuntimeService::I2CP: return enabled ? StartI2CPRuntime (error) : StopI2CPRuntime (error);
		default: error = "invalid runtime service"; return RuntimeServiceTransition::Failed;
		}
	}

	void ClientContext::Start ()
	{
		// shared local destination
		if (!GetSharedLocalDestination ()) CreateNewSharedLocalDestination ();

		// addressbook
		m_AddressBook.Start ();
		// Immutable router-wide i2p.streaming.blacklist startup snapshot.
		{
			std::string blacklist;
			i2p::config::GetOption (I2P_PARAM_STREAMING_BLACKLIST, blacklist);
			const auto stats
				= i2p::stream::ConfigureStreamingGlobalBlacklist (blacklist, MakeLocalPeerResolver (m_AddressBook));
			if (stats.invalidEntries)
				LogPrint (
					eLogWarning, "Clients: ignored ", stats.invalidEntries, " invalid streaming blacklist entries");
			if (stats.oversized)
				LogPrint (eLogWarning, "Clients: streaming blacklist exceeds bounds; all peers denied");
		}

		// Serialize initial registration with the offline reader.
		LoadManagedProfiles ();
		{
			std::lock_guard gate (m_TunnelLifecycle);
			m_Offline->stopping = false;
			ReadHttpProxy ();
			ReadSocksProxy ();
			if (!ReadTunnels ()) ThrowFatal ("Unable to load the tunnel configuration");
		}

		// SAM
		bool sam;
		i2p::config::GetOption ("sam.enabled", sam);
		if (sam)
		{
			std::string samAddr;
			i2p::config::GetOption ("sam.address", samAddr);
			uint16_t samPortTCP;
			i2p::config::GetOption ("sam.port", samPortTCP);
			uint16_t samPortUDP;
			i2p::config::GetOption ("sam.portudp", samPortUDP);
			LogPrint (eLogInfo, "Clients: Starting SAM bridge at ", samAddr, ":", samPortTCP);
			std::string error;
			const auto result = SetRuntimeService (RuntimeService::Sam, true, error);
			if (result != RuntimeServiceTransition::Started)
			{
				LogPrint (eLogCritical, "Clients: Exception in SAM bridge: ", error);
				ThrowFatal ("Unable to start SAM bridge at ", samAddr, ":[", samPortTCP, "|", samPortUDP, "]: ", error);
			}
		}

		// BOB
		bool bob;
		i2p::config::GetOption ("bob.enabled", bob);
		if (bob)
		{
			std::string bobAddr;
			i2p::config::GetOption ("bob.address", bobAddr);
			uint16_t bobPort;
			i2p::config::GetOption ("bob.port", bobPort);
			LogPrint (eLogInfo, "Clients: Starting BOB command channel at ", bobAddr, ":", bobPort);
			std::string error;
			const auto result = SetRuntimeService (RuntimeService::Bob, true, error);
			if (result != RuntimeServiceTransition::Started)
			{
				LogPrint (eLogCritical, "Clients: Exception in BOB bridge: ", error);
				ThrowFatal ("Unable to start BOB bridge at ", bobAddr, ":", bobPort, ": ", error);
			}
		}

		// I2CP
		bool i2cp;
		i2p::config::GetOption ("i2cp.enabled", i2cp);
		if (i2cp)
		{
			std::string i2cpAddr;
			i2p::config::GetOption ("i2cp.address", i2cpAddr);
			uint16_t i2cpPort;
			i2p::config::GetOption ("i2cp.port", i2cpPort);
			LogPrint (eLogInfo, "Clients: Starting I2CP at ", i2cpAddr, ":", i2cpPort);
			std::string error;
			const auto result = SetRuntimeService (RuntimeService::I2CP, true, error);
			if (result != RuntimeServiceTransition::Started)
			{
				LogPrint (eLogCritical, "Clients: Exception in I2CP: ", error);
				ThrowFatal ("Unable to start I2CP at ", i2cpAddr, ":", i2cpPort, ": ", error);
			}
		}

		m_AddressBook.StartResolvers ();

#ifndef NO_TORRENTS
		// start torrents RPC server
		for (const auto & server : GetTorrentsRPCServersSnapshot ()) server->Start ();
#endif
	}

	std::shared_ptr<I2PService> ClientContext::DetachHttpProxy ()
	{
		std::lock_guard<std::mutex> l (m_ProxyMutex);
		auto proxy = m_HttpProxy;
		m_HttpProxy = nullptr;
		return proxy;
	}

	std::shared_ptr<I2PService> ClientContext::DetachSocksProxy ()
	{
		std::lock_guard<std::mutex> l (m_ProxyMutex);
		auto proxy = m_SocksProxy;
		m_SocksProxy = nullptr;
		return proxy;
	}

	// Ordered client teardown. Every container is snapshotted and cleared
	// under its own lock, then the services are stopped outside the lock,
	// because a stop re-enters the registry (Done()/RemoveHandler). The
	// order matters: listeners and proxies first, then the protocol
	// servers that own destinations, then the address book and datagram
	// tunnels, and only then the destinations themselves. Reversing it
	// would let an acceptor publish a handler for a destination that is
	// already gone.
	void ClientContext::Stop ()
	{
		StopOfflineReader ();
		auto httpProxy = DetachHttpProxy ();
		if (httpProxy)
		{
			LogPrint (eLogInfo, "Clients: Stopping HTTP Proxy");
			httpProxy->Stop ();
		}

		auto socksProxy = DetachSocksProxy ();
		if (socksProxy)
		{
			LogPrint (eLogInfo, "Clients: Stopping SOCKS Proxy");
			socksProxy->Stop ();
		}

		std::vector<std::pair<boost::asio::ip::tcp::endpoint, std::shared_ptr<I2PService>>> clientTunnels;
		std::vector<std::pair<std::pair<i2p::data::IdentHash, int>, std::shared_ptr<I2PServerTunnel>>> serverTunnels;
		{
			std::lock_guard<std::mutex> l (m_ProxyMutex);
			clientTunnels.assign (m_ClientTunnels.begin (), m_ClientTunnels.end ());
			serverTunnels.assign (m_ServerTunnels.begin (), m_ServerTunnels.end ());
			m_ClientTunnels.clear ();
			m_ServerTunnels.clear ();
		}
		for (auto & it : clientTunnels)
		{
			LogPrint (eLogInfo, "Clients: Stopping I2P client tunnel on port ", it.first);
			if (it.second) it.second->Stop ();
		}
		for (auto & it : serverTunnels)
		{
			LogPrint (eLogInfo, "Clients: Stopping I2P server tunnel");
			if (it.second) it.second->Stop ();
		}
		// A later Start() rebuilds the inventory from the configuration
		// files.
		m_ServiceNames.Clear ();
		m_ActiveSections.clear ();
		m_PreviewSections.clear ();
		m_TunnelTypes.clear ();
		{
			std::lock_guard lock (m_ReportMutex);
			m_Report = { };
			m_Managed.clear ();
			m_ManagedOwners.clear ();
			m_ManagedState = ManagedState::Unloaded;
		}

		m_PublishedSamBridge.store (nullptr, std::memory_order_release);
		if (m_SamBridge)
		{
			LogPrint (eLogInfo, "Clients: Stopping SAM bridge");
			m_SamBridge->Stop ();
			m_SamBridge.reset ();
		}

		m_PublishedBobChannel.store (nullptr, std::memory_order_release);
		if (m_BOBCommandChannel)
		{
			LogPrint (eLogInfo, "Clients: Stopping BOB command channel");
			m_BOBCommandChannel->Stop ();
			m_BOBCommandChannel.reset ();
		}

		m_PublishedI2CPServer.store (nullptr, std::memory_order_release);
		if (m_I2CPServer)
		{
			LogPrint (eLogInfo, "Clients: Stopping I2CP");
			m_I2CPServer->Stop ();
			m_I2CPServer.reset ();
		}
		// A full client Stop retires the runtime generations too. The
		// daemon joins its progress monitor before entering Stop(), and
		// no IPC or admin command can publish a new reader after this.
		for (size_t i = 0; i < m_RetiredSamCount; ++i) m_RetiredSamBridges[i].reset ();
		for (size_t i = 0; i < m_RetiredBobCount; ++i) m_RetiredBobChannels[i].reset ();
		for (size_t i = 0; i < m_RetiredI2CPCount; ++i) m_RetiredI2CPServers[i].reset ();
		m_RetiredSamCount = m_RetiredBobCount = m_RetiredI2CPCount = 0;

		decltype (m_StreamrTunnels) streams;
		{
			std::lock_guard lock (m_ForwardsMutex);
			streams.swap (m_StreamrTunnels);
		}
		for (auto & item : streams) item.second->Stop ();

		LogPrint (eLogInfo, "Clients: Stopping AddressBook");
		m_AddressBook.Stop ();

		LogPrint (eLogInfo, "Clients: Stopping UDP Tunnels");
		std::vector<std::shared_ptr<I2PUDPClientTunnel>> clientForwards;
		std::vector<std::shared_ptr<I2PUDPServerTunnel>> serverForwards;
		{
			std::lock_guard<std::mutex> lock (m_ForwardsMutex);
			for (auto & it : m_ClientForwards)
				if (it.second) clientForwards.push_back (it.second);
			for (auto & it : m_ServerForwards)
				if (it.second) serverForwards.push_back (it.second);
			m_ClientForwards.clear ();
			m_ServerForwards.clear ();
		}
		for (const auto & forward : clientForwards) forward->Stop ();
		for (const auto & forward : serverForwards) forward->Stop ();

#ifndef NO_TORRENTS
		// A later start must not reopen an old port or reuse its routes.
		// Retire both registries together, then stop listeners first.
		decltype (m_TorrentsRPCServers) rpcServers;
		std::vector<std::shared_ptr<i2p::torrents::TorrentsTunnel>> torrentsTunnelsToStop;
		{
			std::lock_guard<std::mutex> l (m_TorrentsTunnelsMutex);
			torrentsTunnelsToStop.reserve (m_TorrentsTunnels.size ());
			for (const auto & it : m_TorrentsTunnels)
				if (it.second) torrentsTunnelsToStop.push_back (it.second);
			rpcServers.swap (m_TorrentsRPCServers);
			m_TorrentsTunnels.clear ();
			m_DisabledTorrents.clear ();
		}
		for (const auto & item : rpcServers) item.second->Stop ();
		for (const auto & torrentsTunnel : torrentsTunnelsToStop)
		{
			LogPrint (eLogInfo, "Clients: Stopping torrents tunnel");
			// Stop() waits on the per-run teardown completion handshake (or
			// completes synchronously when its service is already stopped),
			// so no fixed post-stop delay is needed before destinations go.
			torrentsTunnel->Stop ();
		}
		for (const auto & torrentsTunnel : torrentsTunnelsToStop)
		{
			if (!torrentsTunnel->IsStopComplete ())
				LogPrint (eLogError, "Clients: Torrents tunnel teardown remains unjoined on its service thread");
		}
#endif

		// Snapshot and clear under the lock, then stop/join outside it.
		std::vector<std::shared_ptr<ClientDestination>> destinations;
		std::shared_ptr<ClientDestination> sharedLocalDestination;
		{
			LogPrint (eLogInfo, "Clients: Stopping Destinations");
			std::lock_guard<std::mutex> lock (m_DestinationsMutex);
			destinations.reserve (m_Destinations.size ());
			for (auto & it : m_Destinations)
				if (it.second) destinations.push_back (it.second);
			LogPrint (eLogInfo, "Clients: Stopping Destinations - Clear");
			m_Destinations.clear ();
			m_PoolTickets.clear ();
			sharedLocalDestination = m_SharedLocalDestination;
			m_SharedLocalDestination = nullptr;
		}
		for (const auto & destination : destinations) destination->Stop ();

		LogPrint (eLogInfo, "Clients: Stopping SharedLocalDestination");
		if (sharedLocalDestination) sharedLocalDestination->Release ();
	}

	namespace
	{
		// Hash length-delimited fields. Do not retain a second
		// plaintext copy of credentials between reloads.
		std::array<unsigned char, 32> SectionDigest (const boost::property_tree::ptree & section)
		{
			std::array<unsigned char, 32> digest { };
			std::unique_ptr<EVP_MD_CTX, decltype (&EVP_MD_CTX_free)> md (EVP_MD_CTX_new (), EVP_MD_CTX_free);
			if (!md || EVP_DigestInit_ex (md.get (), EVP_sha256 (), nullptr) != 1)
				throw std::runtime_error ("Unable to compare tunnel configuration");
			for (const auto & item : section)
			{
				if (!item.second.empty ()) throw std::invalid_argument ("Nested tunnel field");
				for (const auto field : { std::string_view (item.first), std::string_view (item.second.data ()) })
				{
					const size_t size = field.size ();
					if (EVP_DigestUpdate (md.get (), &size, sizeof (size)) != 1
						|| EVP_DigestUpdate (md.get (), field.data (), size) != 1)
						throw std::runtime_error ("Unable to compare tunnel configuration");
				}
			}
			unsigned int size = 0;
			if (EVP_DigestFinal_ex (md.get (), digest.data (), &size) != 1 || size != digest.size ())
				throw std::runtime_error ("Unable to compare tunnel configuration");
			return digest;
		}

		// Only the daemon mutates these registries. A prepared
		// map node makes publication allocation-free. Readers
		// retain the last committed owner during the transition.
		template <typename Map>
		TunnelChange InstallTunnel (Map & registry, std::mutex & mutex, typename Map::key_type key,
			typename Map::mapped_type service, bool enabled)
		{
			const std::string_view name = service->GetName ();
			typename Map::mapped_type previous;
			{
				std::lock_guard lock (mutex);
				auto target = registry.find (key);
				if (target != registry.end () && target->second->GetName () != name) return TunnelChange::Failed;
				for (const auto & entry : registry)
					if (entry.second->GetName () == name) previous = entry.second;
			}
			Map prepared;
			prepared.emplace (std::move (key), service);
			const auto result = SwitchTunnel (previous.get (), *service, enabled);
			if (result == TunnelChange::Applied)
			{
				std::lock_guard lock (mutex);
				if (previous) std::erase_if (registry, [&] (const auto & item) { return item.second == previous; });
				registry.insert (prepared.extract (prepared.begin ()));
			}
			return result;
		}

		std::string FormatTcpEndpoint (const boost::asio::ip::tcp::endpoint & endpoint)
		{
			// Portable across the Boost 1.74 floor and current Asio: the
			// error_code overload never existed on ip::address, and Asio's
			// POSIX scope-ID path is the unsafe formatter avoided by
			// AddressFormat.h.
			auto address = i2p::util::net::FormatAddress (endpoint.address ());
			if (address.empty ()) address = "?";
			return address + ":" + std::to_string (endpoint.port ());
		}

		std::string JoinDestinations (const std::vector<std::string> & destinations)
		{
			std::string joined;
			for (const auto & destination : destinations)
			{
				if (!joined.empty ()) joined += ",";
				joined += destination;
			}
			return joined;
		}

		char ToLowerAscii (char ch)
		{
			return ch >= 'A' && ch <= 'Z' ? static_cast<char> (ch + ('a' - 'A')) : ch;
		}

		std::string ToLowerCopy (std::string_view text)
		{
			std::string lower;
			lower.reserve (text.size ());
			for (char ch : text) lower.push_back (ToLowerAscii (ch));
			return lower;
		}

		// A reused destination must keep one publication policy.
		void CheckStreamingProfile (
			const i2p::util::Mapping & options, const std::shared_ptr<ClientDestination> & destination)
		{
			if (destination && (!destination->MatchesLeaseSetPolicy (options) || !destination->MatchesPeerPolicy (options)))
				throw std::invalid_argument ("Tunnel policy conflicts with existing destination");
			if (destination && !destination->MatchesServiceRecords (options))
				throw std::invalid_argument ("LeaseSet service records conflict with existing destination");
			if (!options.Contains (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE)) return;
			const auto ceiling
				= i2p::stream::ParseStreamingMessageSize (options[I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE]);
			if (!destination || !ceiling || *ceiling != destination->GetStreamingMessageSize ())
				throw std::invalid_argument ("Streaming payload profile conflicts with existing destination");
		}

		bool ReadTunnelSocksIpMappings (
			const boost::property_tree::ptree & section, i2p::proxy::SocksIpMapping & mappings)
		{
			for (const auto & property : section)
			{
				if (!property.second.empty ()) continue; // not a leaf value
				bool matched = false;
				if (!mappings.AddOption (property.first, property.second.get_value<std::string> (), matched))
					return false;
			}
			return true;
		}

		// Bounded decimal port parser for the dotted tunnel option keys.
		bool ParseLocalPort (std::string_view text, uint16_t & port)
		{
			if (text.empty () || text.size () > 5) return false;
			uint32_t value = 0;
			for (char ch : text)
			{
				if (ch < '0' || ch > '9') return false;
				value = value * 10 + static_cast<uint32_t> (ch - '0');
			}
			if (!value || value > 65535) return false;
			port = static_cast<uint16_t> (value);
			return true;
		}
	}

	std::string NormalizeTunnelSectionType (std::string_view type)
	{
		if (type == "httpclient") return "httpproxy";
		if (type == "httpserver") return "http";
		if (type == "sockstunnel") return "socks";
		if (type == "socksirctunnel") return "socksirc";
		if (type == "ircserver") return "irc";
		return std::string (type);
	}

	std::string MakeTunnelServiceName (
		std::string_view configuredName, std::string_view sectionName, std::string_view type, std::string_view endpoint)
	{
		auto candidate = configuredName;
		if (candidate.empty ()) candidate = sectionName;
		if (candidate.empty ())
		{
			std::string fallback (type);
			fallback += "://";
			fallback += endpoint;
			return fallback;
		}
		return std::string (candidate);
	}

	bool IsValidTunnelServiceName (std::string_view name)
	{
		if (name.empty () || name.size () > I2P_TUNNEL_SERVICE_NAME_MAX_LENGTH) return false;
		for (char ch : name)
			if (static_cast<unsigned char> (ch) < 0x20 || ch == 0x7f) return false;
		return true;
	}

	bool ShouldStartTunnelOnLoad (bool enable, bool startOnLoad)
	{
		return enable && startOnLoad;
	}

	void TunnelServiceNameRegistry::Clear ()
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		m_Names.clear ();
	}

	bool TunnelServiceNameRegistry::Register (std::string_view name)
	{
		if (!IsValidTunnelServiceName (name)) return false;
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Names.emplace (name).second;
	}

	void TunnelServiceNameRegistry::Forget (const std::string & name)
	{
		std::lock_guard lock (m_Mutex);
		m_Names.erase (name);
	}

	size_t TunnelServiceNameRegistry::Size () const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Names.size ();
	}

	bool TunnelServiceNameRegistry::Contains (std::string_view name) const
	{
		std::lock_guard<std::mutex> lock (m_Mutex);
		return m_Names.find (std::string (name)) != m_Names.end ();
	}

	std::vector<ClientContext::ServiceAdapter> ClientContext::CollectServices (bool extended) const
	{
		std::vector<ServiceAdapter> services;
		const auto now = i2p::util::GetSecondsSinceEpoch ();
		auto expiry = [now] (TunnelServiceInfo & info, const auto & service)
		{
			if (auto local = service->GetLocalDestination ())
				info.offline = OfflineState (local->GetPrivateKeysSnapshot ()->OfflineExpiration (), now);
		};
		auto append = [&]<class T> (TunnelServiceInfo info, std::shared_ptr<T> service)
		{
			expiry (info, service);
			// TicketedServices also verifies shared receiver groups.
			if constexpr (std::is_base_of_v<I2PService, T>)
				info.controllable = true;
			else
				info.controllable = service->GetLocalDestination ()->GetRefCounter () == 1;
			services.push_back ({ std::move (info), service, [service] (bool start)
				{
					if (start)
						service->Start ();
					else if constexpr (std::is_same_v<T, I2PServerTunnel>)
						service->Stop (true);
					else
						service->Stop ();
					return service->IsRunning () == start;
				} });
			if constexpr (!std::is_base_of_v<I2PService, T>)
			{
				auto & member = services.back ();
				member.udp = service->GetLocalDestination ();
				member.generation = service->ReceiverGeneration ();
				member.port = service->ReceiverPort ();
			}
		};
		for (const auto & item : GetClientTunnelsSnapshot ())
		{
			const auto & service = item.second;
			if (!service) continue;
			TunnelServiceInfo info;
			info.name = service->GetName ();
			info.localEndpoint = FormatTcpEndpoint (item.first);
			info.running = service->IsRunning ();
			if (extended && info.running && service->HasIdlePolicy ())
			{
				switch (service->GetIdleDemand ())
				{
				case i2p::tunnel::PoolDemand::Active: info.demand = "active"; break;
				case i2p::tunnel::PoolDemand::Reduced: info.demand = "reduced"; break;
				case i2p::tunnel::PoolDemand::Suspended: info.demand = "suspended"; break;
				}
			}
			if (auto * acceptor = dynamic_cast<TCPIPAcceptor *> (service.get ()))
				info.localEndpoint = FormatTcpEndpoint (acceptor->GetLocalEndpoint ());
			if (auto * tunnel = dynamic_cast<I2PClientTunnel *> (service.get ()))
			{
				info.kind = tunnel->FiltersIRC () ? "ircclient" : "client";
				if (extended && tunnel->ListenerTLS ()) info.kind.insert (0, "tls");
				info.target = JoinDestinations (tunnel->GetDestinations ());
				info.destination = info.target;
			}
			else if (auto * http = dynamic_cast<i2p::proxy::HTTPProxy *> (service.get ()))
				info.kind = http->IsConnectOnly () ? "connectclient" : "httpproxy";
			else if (auto * socks = dynamic_cast<i2p::proxy::SOCKSProxy *> (service.get ()))
				info.kind = socks->FiltersIRC () ? "socksirc" : "socksproxy";
			else
				info.kind = "client";
			append (std::move (info), service);
		}

		for (const auto & item : GetServerTunnelsSnapshot ())
		{
			const auto & tunnel = item.second;
			if (!tunnel) continue;
			TunnelServiceInfo info;
			info.name = tunnel->GetName ();
			info.localEndpoint = "i2p:" + std::to_string (tunnel->GetLocalPort ());
			info.target = tunnel->GetAddress () + ":" + std::to_string (tunnel->GetPort ());
			info.running = tunnel->IsRunning ();
			if (auto localDestination = tunnel->GetLocalDestination ())
				info.destination = localDestination->GetIdentHash ().ToBase32 ();
			if (auto http = dynamic_cast<I2PServerTunnelHTTP *> (tunnel.get ()))
			{
				info.kind = http->ProxyPort () ? I2P_TUNNELS_SECTION_TYPE_BIDIR : I2P_TUNNELS_SECTION_TYPE_HTTP;
				if (extended) info.postDenied = http->GetPolicy ().PostDenied ();
			}
			else if (dynamic_cast<I2PServerTunnelIRC *> (tunnel.get ()))
				info.kind = "irc";
			else
				info.kind = "server";
			append (std::move (info), tunnel);
		}

		decltype (m_StreamrTunnels) streams;
		{
			std::lock_guard lock (m_ForwardsMutex);
			streams = m_StreamrTunnels;
		}
		for (const auto & [name, service] : streams)
		{
			TunnelServiceInfo info;
			info.name = name;
			info.kind = service->IsProducer () ? "streamrserver" : "streamrclient";
			info.running = service->IsRunning ();
			info.destination = service->GetLocalDestination ()->GetIdentHash ().ToBase32 ();
			const auto & endpoint = service->LocalEndpoint ();
			info.localEndpoint = FormatTcpEndpoint ({ endpoint.address (), endpoint.port () });
			info.subscribers = service->Subscribers ();
			append (std::move (info), service);
		}

		if (extended)
		{
			for (const auto & [endpoint, client] : GetClientForwardsSnapshot ())
			{
				TunnelServiceInfo info;
				info.kind = I2P_TUNNELS_SECTION_TYPE_UDPCLIENT;
				info.name = client->GetName ();
				info.localEndpoint = FormatTcpEndpoint ({ endpoint.address (), endpoint.port () });
				info.running = client->IsRunning ();
				append (std::move (info), client);
			}
			for (const auto & [endpoint, server] : GetServerForwardsSnapshot ())
			{
				TunnelServiceInfo info;
				info.kind = I2P_TUNNELS_SECTION_TYPE_UDPSERVER;
				info.name = server->GetName ();
				info.localEndpoint = "i2p:" + std::to_string (endpoint.second);
				info.destination = endpoint.first.ToBase32 ();
				info.running = server->IsRunning ();
				append (std::move (info), server);
			}
#ifndef NO_TORRENTS
			for (const auto & torrent : GetTorrentsTunnelsSnapshot ())
			{
				TunnelServiceInfo info;
				info.kind = I2P_TUNNELS_SECTION_TYPE_TORRENTS;
				info.name = torrent->GetName ();
				info.running = torrent->IsRunning ();
				expiry (info, torrent);
				services.push_back ({ std::move (info), torrent, { } });
			}
			std::lock_guard lock (m_TorrentsTunnelsMutex);
			for (const auto & disabled : m_DisabledTorrents)
				services.push_back ({ *disabled, disabled, { } });
#endif
		}
		std::sort (services.begin (), services.end (), [] (const ServiceAdapter & first, const ServiceAdapter & second)
			{ return first.info.name < second.info.name; });
		return services;
	}

	std::vector<TunnelServiceInfo> ClientContext::GetTunnelServices () const
	{
		std::vector<TunnelServiceInfo> rows;
		for (auto & adapter : CollectServices (false)) rows.push_back (std::move (adapter.info));
		return rows;
	}

	namespace
	{
		std::string NewTunnelIdentifier ()
		{
			std::array<uint8_t, 16> random { };
			i2p::crypto::FillRandomBytes (random);
			constexpr std::string_view hex = "0123456789abcdef";
			std::string value;
			for (const auto byte : random)
			{
				value.push_back (hex[byte >> 4]);
				value.push_back (hex[byte & 15]);
			}
			return value;
		}
	}

	void ClientContext::RevokePoolLocked (const i2p::data::IdentHash & key)
	{
		std::erase_if (m_PoolTickets, [&] (const auto & item) { return item.second.key == key; });
	}

	ClientDestination * ClientContext::ResolvePoolLocked (const PoolTicket & record) const
	{
		if (record.expires <= PoolClock::now ()) return nullptr;
		const auto it = m_Destinations.find (record.key);
		if (it == m_Destinations.end () || !it->second || record.owner.lock () != it->second) return nullptr;
		const auto pool = it->second->GetTunnelPool ();
		if (!pool || record.pool.lock () != pool) return nullptr;
		return it->second.get ();
	}

	std::vector<PoolInfo> ClientContext::PoolInventory (size_t offset, size_t limit)
	{
		std::vector<PoolInfo> rows;
		limit = std::min<size_t> (64, limit);
		std::lock_guard lock (m_DestinationsMutex);
		if (!limit || offset >= m_Destinations.size ()) return rows;
		const auto now = PoolClock::now ();
		std::erase_if (m_PoolTickets, [now] (const auto & item) { return item.second.expires <= now; });
		for (const auto & [key, owner] : m_Destinations)
		{
			if (rows.size () == limit) break;
			const auto pool = owner ? owner->GetTunnelPool () : nullptr;
			if (!pool) continue;
			if (offset)
			{
				--offset;
				continue;
			}
			const auto review = pool->Review (*owner);
			std::string token;
			auto oldest = m_PoolTickets.end ();
			for (auto it = m_PoolTickets.begin (); it != m_PoolTickets.end (); ++it)
			{
				const auto & item = it->second;
				if (item.desired) continue;
				if (item.key == key && item.generation == review.generation && item.owner.lock () == owner
					&& item.pool.lock () == pool)
				{
					token = it->first;
					break;
				}
				if ((oldest == m_PoolTickets.end () || item.expires < oldest->second.expires)
					&& std::none_of (
						rows.begin (), rows.end (), [&] (const auto & row) { return row.ticket == it->first; }))
					oldest = it;
			}
			if (token.empty ())
			{
				token = NewTunnelIdentifier ();
				if (m_PoolTickets.contains (token)) return { };
				// Paging can retire old views, never pending edits.
				if (m_PoolTickets.size () >= 256)
				{
					if (oldest == m_PoolTickets.end ()) return { };
					m_PoolTickets.erase (oldest);
				}
				m_PoolTickets.emplace (token,
					PoolTicket { key, owner, pool, review.generation, now + std::chrono::seconds (120), std::nullopt });
			}
			rows.push_back ({ std::move (token), review.active, review.editable, review.shape });
		}
		return rows;
	}

	std::string ClientContext::PreviewPool (std::string_view ticket, i2p::tunnel::PoolShape desired)
	{
		if (!ManagedTunnel::ValidId (ticket) || !desired.Valid ()) return { };
		std::lock_guard lock (m_DestinationsMutex);
		const auto it = m_PoolTickets.find (ticket);
		if (it == m_PoolTickets.end () || it->second.desired) return { };
		auto & record = it->second;
		const auto owner = ResolvePoolLocked (record);
		if (!owner) return { };
		const auto review = owner->GetTunnelPool ()->Review (*owner);
		if (!review.editable || review.generation != record.generation || desired == review.shape) return { };
		const auto now = PoolClock::now ();
		if (std::count_if (m_PoolTickets.begin (), m_PoolTickets.end (),
				[now] (const auto & item) { return item.second.desired && item.second.expires > now; })
			>= 64)
			return { };
		auto token = NewTunnelIdentifier ();
		if (m_PoolTickets.contains (token)) return { };
		auto prepared = record;
		prepared.expires = now + std::chrono::seconds (120);
		prepared.desired = desired;
		m_PoolTickets.emplace (token, std::move (prepared));
		m_PoolTickets.erase (it);
		return token;
	}

	bool ClientContext::ApplyPool (std::string_view ticket)
	{
		if (!ManagedTunnel::ValidId (ticket)) return false;
		std::lock_guard lock (m_DestinationsMutex);
		const auto it = m_PoolTickets.find (ticket);
		if (it == m_PoolTickets.end () || !it->second.desired) return false;
		const auto node = m_PoolTickets.extract (it);
		const auto & record = node.mapped ();
		const auto owner = ResolvePoolLocked (record);
		return owner && owner->GetTunnelPool ()->ApplyShape (*owner, record.generation, *record.desired);
	}

	std::vector<ClientContext::ServiceAdapter> ClientContext::TicketedServices ()
	{
		if (m_Offline->stopping) return { };
		auto services = CollectServices (true);
		std::map<ClientDestination *, std::vector<ServiceAdapter *>> groups;
		for (auto & service : services)
			if (service.udp) groups[service.udp.get ()].push_back (&service);
		for (const auto & [owner, members] : groups)
		{
			// Wildcards, a foreign user, or an unrepresentable
			// batch keep the entire shared destination read-only.
			bool safe = members.size () <= 16 && owner->GetRefCounter () == static_cast<int> (members.size ());
			std::set<uint16_t> ports;
			for (auto service : members)
				if ((members.size () > 1 && !service->port) || !ports.insert (service->port).second) safe = false;
			// Invalidate every sibling when even one socket,
			// member or external reference changed since review.
			const bool renew = std::any_of (members.begin (), members.end (),
				[&] (const auto * service)
				{
					auto old = m_ServiceTickets.find (service->info.name);
					if (old == m_ServiceTickets.end ()) return true;
					const auto & ticket = old->second;
					return !ticket.Matches (service->owner, service->info.running) || ticket.udp.lock () != service->udp
						|| ticket.members != members.size () || ticket.controllable != safe
						|| ticket.generation.owner_before (service->generation)
						|| service->generation.owner_before (ticket.generation);
				});
			for (auto service : members)
			{
				service->info.controllable = safe;
				service->members = members.size ();
				service->renew = renew;
			}
		}
		decltype (m_ServiceTickets) current;
		std::set<std::string> tokens;
		for (auto & service : services)
		{
			auto & info = service.info;
			const auto old = m_ServiceTickets.find (info.name);
			// A reload can reuse the label. Compare owners before
			// reusing the opaque identifier for this generation.
			if (!service.renew && old != m_ServiceTickets.end () && old->second.Matches (service.owner, info.running))
				info.ticket = old->second.token;
			else
				info.ticket = NewTunnelIdentifier ();
			if (!tokens.emplace (info.ticket).second
				|| !current
					.emplace (info.name,
						ServiceTicket { service.owner, info.running, info.ticket, service.udp, service.generation,
							service.members, info.controllable })
					.second)
				throw std::logic_error ("Ambiguous service inventory");
		}
		m_ServiceTickets.swap (current);
		return services;
	}

	std::string ClientContext::ApplicationRouteTicket (const i2p::app::ApplicationRoute & route)
	{
		using Kind = i2p::app::ApplicationRoute::Kind;
		if (!route.Valid ()) return { };
		const boost::asio::ip::tcp::endpoint expected (boost::asio::ip::address_v4::loopback (), route.local);
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_Offline->stopping) return { };
		std::shared_ptr<I2PClientTunnel> tunnel;
		{
			std::lock_guard registry (m_ProxyMutex);
			const auto service = m_ClientTunnels.find (expected);
			if (service == m_ClientTunnels.end ()) return { };
			tunnel = std::dynamic_pointer_cast<I2PClientTunnel> (service->second);
		}
		// Reject multi-destination tunnels, TLS listeners, proxies and
		// cross-protocol substitutions. Never resolve a supplied name.
		if (!tunnel || tunnel->ListenerTLS () || tunnel->FiltersIRC () != (route.kind == Kind::Irc)
			|| tunnel->GetDestinationPort () != route.remote || tunnel->GetDestinations ().size () != 1
			|| tunnel->GetDestinations ().front () != route.destination)
			return { };
		return tunnel->ListenerTicket (expected, NewTunnelIdentifier);
	}

	std::vector<TunnelServiceInfo> ClientContext::TunnelInventory ()
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		std::vector<TunnelServiceInfo> rows;
		for (auto & adapter : TicketedServices ()) rows.push_back (std::move (adapter.info));
		return rows;
	}

	std::string ClientContext::HTTPAgentState (
		std::string_view target, std::string_view route, std::string_view profile)
	{
		const bool global = target == "main";
		if ((global && !route.empty ()) || (!global && !ManagedTunnel::ValidId (target))
			|| (route.empty () != profile.empty ()) || (!route.empty () && route != "i2p" && route != "exit"))
			return { };
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_Offline->stopping) return { };
		std::lock_guard registry (m_ProxyMutex);
		auto inspect = [&] (const auto & service, ServiceTicket & record) -> std::string
		{
			auto proxy = std::dynamic_pointer_cast<i2p::proxy::HTTPProxy> (service);
			if (!proxy || proxy->IsConnectOnly () || !record.Matches (service, proxy->IsRunning ())) return { };
			if (!route.empty ())
			{
				if (!proxy->SelectUserAgent (route == "i2p", profile)) return { };
				record = ServiceTicket { };
				return "ok";
			}
			const auto policy = proxy->UserAgents ();
			return record.token + "|" + std::string (policy.Profile (true)) + "|"
				+ std::string (policy.Profile (false));
		};
		if (global)
		{
			if (!m_HttpProxy) return { };
			const bool active = m_HttpProxy->IsRunning ();
			if (!m_DefaultHTTPTicket.Matches (m_HttpProxy, active))
				m_DefaultHTTPTicket = ServiceTicket { m_HttpProxy, active, NewTunnelIdentifier () };
			return inspect (m_HttpProxy, m_DefaultHTTPTicket);
		}
		if (target == m_DefaultHTTPTicket.token) return inspect (m_HttpProxy, m_DefaultHTTPTicket);
		for (const auto & [endpoint, service] : m_ClientTunnels)
		{
			if (!service) continue;
			auto it = m_ServiceTickets.find (service->GetName ());
			if (it != m_ServiceTickets.end () && it->second.token == target) return inspect (service, it->second);
		}
		return { };
	}

	std::string ClientContext::HTTPCompressionState (std::string_view target, std::optional<bool> edit)
	{
		const bool global = target == "main";
		if ((global && edit) || (!global && !ManagedTunnel::ValidId (target))) return { };
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_Offline->stopping) return { };
		std::lock_guard registry (m_ProxyMutex);
		auto inspect = [&] (const auto & service, ServiceTicket & record) -> std::string
		{
			if (!service || !record.Matches (service, service->IsRunning ())) return { };
			const auto stats = service->HTTPCompression ();
			if (!stats) return { };
			if (edit)
			{
				if (!service->SetHTTPCompression (*edit)) return { };
				record = ServiceTicket { };
				return "ok";
			}
			return record.token + (stats->enabled.load () ? "|1|" : "|0|") + std::to_string (stats->plain.load ()) + "|"
				+ std::to_string (stats->encoded.load ());
		};
		if (global)
		{
			if (!m_HttpProxy) return { };
			const bool active = m_HttpProxy->IsRunning ();
			if (!m_DefaultHTTPTicket.Matches (m_HttpProxy, active))
				m_DefaultHTTPTicket = ServiceTicket { m_HttpProxy, active, NewTunnelIdentifier () };
			return inspect (m_HttpProxy, m_DefaultHTTPTicket);
		}
		if (target == m_DefaultHTTPTicket.token) return inspect (m_HttpProxy, m_DefaultHTTPTicket);
		auto find = [&] (const auto & entries) -> std::string
		{
			for (const auto & [key, service] : entries)
			{
				if (!service) continue;
				auto it = m_ServiceTickets.find (service->GetName ());
				if (it != m_ServiceTickets.end () && it->second.token == target) return inspect (service, it->second);
			}
			return { };
		};
		auto result = find (m_ClientTunnels);
		return result.empty () ? find (m_ServerTunnels) : result;
	}

	std::shared_ptr<I2PClientTunnel> ClientContext::FindTLSListener (std::string_view ticket)
	{
		if (!ManagedTunnel::ValidId (ticket) || m_Offline->stopping) return { };
		for (const auto & [endpoint, service] : GetClientTunnelsSnapshot ())
		{
			if (!service) continue;
			auto found = m_ServiceTickets.find (service->GetName ());
			if (found == m_ServiceTickets.end () || found->second.token != ticket) continue;
			const bool active = service->IsRunning ();
			if (!found->second.Matches (service, active)) continue;
			auto tunnel = std::dynamic_pointer_cast<I2PClientTunnel> (service);
			if (tunnel && tunnel->ListenerTLS ()) return tunnel;
		}
		return { };
	}

	i2p::data::TrustEntry ClientContext::ListenerCertificate (std::string_view ticket)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (auto tunnel = FindTLSListener (ticket)) return tunnel->ListenerTLS ()->Certificate ();
		return { };
	}

	std::string ClientContext::PreviewListenerTLS (std::string_view ticket)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		const auto tunnel = FindTLSListener (ticket);
		if (!tunnel || !tunnel->IsRunning ()) return { };
		const auto now = std::chrono::steady_clock::now ();
		std::erase_if (m_TLSReviews,
			[now] (const auto & entry) { return entry.second.expires <= now || entry.second.identity.expired (); });
		if (m_TLSReviews.size () >= 16) return { };
		try
		{
			auto current = tunnel->ListenerTLS ();
			auto candidate = TunnelListenerTLS::Load ();
			if (!current || !candidate || current->ChainStamp () == candidate->ChainStamp ()) return { };
			const auto leaf = candidate->Certificate ();
			if (!leaf.current || leaf.fingerprint.size () != 64) return { };
			const auto token = NewTunnelIdentifier ();
			auto response = token + leaf.fingerprint;
			if (!m_TLSReviews
					.emplace (token,
						TLSReview {
							std::string (ticket), current, candidate->ChainStamp (), now + std::chrono::seconds (120) })
					.second)
				return { };
			return response;
		}
		catch (const std::exception &)
		{
			return { };
		}
	}

	bool ClientContext::ApplyListenerTLS (std::string_view review)
	{
		if (!ManagedTunnel::ValidId (review)) return false;
		std::lock_guard lifecycle (m_TunnelLifecycle);
		auto it = m_TLSReviews.find (review);
		if (it == m_TLSReviews.end ()) return false;
		auto node = m_TLSReviews.extract (it);
		const auto & item = node.mapped ();
		const auto tunnel = FindTLSListener (item.service);
		auto expected = item.identity.lock ();
		if (!tunnel || !expected || !tunnel->IsRunning () || item.expires <= std::chrono::steady_clock::now ())
			return false;
		try
		{
			const auto ticket = m_ServiceTickets.find (tunnel->GetName ());
			if (ticket == m_ServiceTickets.end () || ticket->second.token != item.service) return false;
			auto candidate = TunnelListenerTLS::Load ();
			if (!candidate || candidate->ChainStamp () != item.chain
				|| item.expires <= std::chrono::steady_clock::now ()
				|| !tunnel->RotateListenerTLS (std::move (expected), std::move (candidate)))
				return false;
			m_ServiceTickets.erase (ticket);
			return true;
		}
		catch (const std::exception &)
		{
			return false;
		}
	}

	std::string ClientContext::BackendTLSStatus (std::string_view ticket)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (!ManagedTunnel::ValidId (ticket)) return { };
		for (const auto & [endpoint, tunnel] : GetServerTunnelsSnapshot ())
		{
			if (!tunnel) continue;
			auto found = m_ServiceTickets.find (tunnel->GetName ());
			if (found == m_ServiceTickets.end () || found->second.token != ticket) continue;
			const bool active = tunnel->IsRunning ();
			if (!found->second.Matches (tunnel, active)) continue;
			auto status = tunnel->BackendTLS ();
			return status ? status->Snapshot () : "backend|off|idle";
		}
		return { };
	}

	std::string ClientContext::OfflineStatus (std::string_view ticket, bool refresh)
	{
		std::lock_guard gate (m_TunnelLifecycle);
		if (!ManagedTunnel::ValidId (ticket)) return { };
		for (const auto & service : CollectServices (true))
		{
			const auto found = m_ServiceTickets.find (service.info.name);
			if (found == m_ServiceTickets.end () || found->second.token != ticket
				|| !found->second.Matches (service.owner, service.info.running))
				continue;
			if (!refresh) return service.info.offline;
			const auto item = m_Offline->entries.find (service.info.name);
			if (item == m_Offline->entries.end ()) return { };
			const auto & entry = item->second;
			if (entry->owner.owner_before (service.owner) || service.owner.owner_before (entry->owner)
				|| entry->owner.lock () != service.owner || !service.info.running || entry->leaf.empty ()
				|| entry->destination.expired ())
				return { };
			entry->next = entry->earliest;
			m_Offline->wake.notify_one ();
			return service.info.offline;
		}
		return { };
	}

	bool ClientContext::SetTunnelState (std::string_view ticket, bool start)
	{
		return ApplyTunnelBatch ({ &ticket, 1 }, start ? TunnelAction::Start : TunnelAction::Stop) == "a";
	}

	std::string ClientContext::ApplyTunnelBatch (std::span<const std::string_view> tickets, TunnelAction action)
	{
		if (tickets.empty () || tickets.size () > 16
			|| (action != TunnelAction::Start && action != TunnelAction::Stop && action != TunnelAction::Restart))
			return { };
		for (size_t i = 0; i < tickets.size (); ++i)
		{
			if (!ManagedTunnel::ValidId (tickets[i])) return { };
			for (size_t j = 0; j < i; ++j)
				if (tickets[j] == tickets[i]) return { };
		}
		std::lock_guard lifecycle (m_TunnelLifecycle);
		auto services = TicketedServices ();
		std::string result (tickets.size (), 's');
		// Freeze group admission before mutating the first socket.
		// Reload and retirement use the same lifecycle barrier.
		std::array<ServiceAdapter *, 16> admitted { };
		for (size_t i = 0; i < tickets.size (); ++i)
		{
			auto found = std::find_if (services.begin (), services.end (),
				[&] (const ServiceAdapter & item) { return item.info.ticket == tickets[i]; });
			if (found == services.end () || !found->info.controllable || !found->set) continue;
			if (found->udp && found->members > 1)
			{
				const auto missing = std::any_of (services.begin (), services.end (),
					[&] (const auto & item)
					{
						return item.udp == found->udp
							&& std::find (tickets.begin (), tickets.end (), item.info.ticket) == tickets.end ();
					});
				if (missing) continue;
			}
			if (found->info.running != (action == TunnelAction::Start)) admitted[i] = &*found;
		}
		for (size_t i = 0; i < tickets.size (); ++i)
		{
			auto found = admitted[i];
			if (!found) continue;
			// Consume before touching sockets. Failed starts may
			// leave a stopped owner requiring a new review.
			m_ServiceTickets.erase (found->info.name);
			m_Offline->Invalidate (found->info.name);
			result[i] = 'f';
			try
			{
				if (action == TunnelAction::Restart && !found->set (false)) continue;
				if (found->set (action != TunnelAction::Stop)) result[i] = 'a';
			}
			catch (const std::exception &)
			{
			}
		}
		return result;
	}

	bool ClientContext::StartTunnel (std::string_view name, std::string & error)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		error.clear ();
		if (!IsValidTunnelServiceName (name))
		{
			error = "invalid tunnel name";
			return false;
		}
		std::shared_ptr<I2PService> service;
		for (const auto & item : GetClientTunnelsSnapshot ())
			if (item.second && name == item.second->GetName ())
			{
				service = item.second;
				break;
			}
		if (!service)
			for (const auto & item : GetServerTunnelsSnapshot ())
				if (item.second && name == item.second->GetName ())
				{
					service = item.second;
					break;
				}
		if (!service)
		{
			std::lock_guard lock (m_ForwardsMutex);
			if (auto entry = m_StreamrTunnels.find (name); entry != m_StreamrTunnels.end ()) service = entry->second;
		}
		if (!service)
		{
			error = "unknown tunnel";
			return false;
		}
		// Idempotent: a running tunnel is left alone instead of binding
		// twice.
		if (service->IsRunning ()) return true;
		m_ServiceTickets.erase (std::string (name));
		m_Offline->Invalidate (std::string (name));
		try
		{
			service->Start ();
		}
		catch (const std::exception & ex)
		{
			error = ex.what ();
			return false;
		}
		if (!service->IsRunning ())
		{
			error = "tunnel did not start";
			return false;
		}
		return true;
	}

	bool ClientContext::StopTunnel (std::string_view name, std::string & error)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		error.clear ();
		if (!IsValidTunnelServiceName (name))
		{
			error = "invalid tunnel name";
			return false;
		}
		std::shared_ptr<I2PService> service;
		for (const auto & item : GetClientTunnelsSnapshot ())
			if (item.second && name == item.second->GetName ())
			{
				service = item.second;
				break;
			}
		if (!service)
			for (const auto & item : GetServerTunnelsSnapshot ())
				if (item.second && name == item.second->GetName ())
				{
					service = item.second;
					break;
				}
		if (!service)
		{
			std::lock_guard lock (m_ForwardsMutex);
			if (auto entry = m_StreamrTunnels.find (name); entry != m_StreamrTunnels.end ()) service = entry->second;
		}
		if (!service)
		{
			error = "unknown tunnel";
			return false;
		}
		if (!service->IsRunning ()) return true; // idempotent
		m_ServiceTickets.erase (std::string (name));
		m_Offline->Invalidate (std::string (name));
		// An administrative stop closes the live connections it owns, but it
		// only detaches this tunnel's acceptor (never another tunnel's).
		try
		{
			if (auto server = std::dynamic_pointer_cast<I2PServerTunnel> (service))
				server->Stop (true);
			else
				service->Stop ();
		}
		catch (const std::exception & ex)
		{
			error = ex.what ();
			return false;
		}
		if (service->IsRunning ())
		{
			error = "tunnel did not stop";
			return false;
		}
		return true;
	}

	TunnelReloadReport ClientContext::GetTunnelReloadReport () const
	{
		std::lock_guard lock (m_ReportMutex);
		return m_Report;
	}

	int32_t ClientContext::PreviewTunnelReload ()
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (!ReadTunnels (true, true)) return 0;
		std::lock_guard lock (m_ReportMutex);
		return m_Report.ticket;
	}

	bool ClientContext::ReloadConfig (int32_t expected)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		// A ticket applies only to its reviewed tunnel changes.
		if (!expected && i2p::proxy::HTTPProxy::AccountCount () && !i2p::proxy::HTTPProxy::ReloadAccounts ())
		{
			LogPrint (eLogError, "Clients: HTTP account reload rejected");
			return false;
		}
		// Process configuration is unchanged. Preserve both global
		// proxies, the shared identity and address book timers.
		const bool success = ReadTunnels (true, false, expected);
		if (!success) LogPrint (eLogError, "Clients: One or more tunnel changes failed");

		// delete unused destinations: collect under the lock, stop outside it
		std::vector<std::shared_ptr<ClientDestination>> unusedDestinations;
		{
			std::lock_guard<std::mutex> l (m_DestinationsMutex);
			for (auto it = m_Destinations.begin (); it != m_Destinations.end ();)
			{
				auto dest = it->second;
				if (!dest || dest->GetRefCounter () > 0)
					++it; // skip
				else
				{
					unusedDestinations.push_back (dest);
					RevokePoolLocked (it->first);
					it = m_Destinations.erase (it);
				}
			}
		}
		for (const auto & destination : unusedDestinations) destination->Stop ();
		return success;
	}

	bool ClientContext::LoadPrivateKeys (i2p::data::PrivateKeys & keys, std::string_view filename,
		i2p::data::SigningKeyType sigType, i2p::data::CryptoKeyType cryptoType)
	{
		if (filename.find ('\0') != filename.npos) return false;
		if (i2p::data::IsManagedLeaf (i2p::data::StorageArtifact::TunnelIdentity, filename))
		{
			const std::string leaf (filename);
			return ReadPrivateLeaf (leaf.c_str (), 4096,
				[&] (std::string_view bytes)
				{
					return keys.FromBuffer (reinterpret_cast<const uint8_t *> (bytes.data ()), bytes.size ())
						== bytes.size ();
				});
		}
		if (UsesTransientTunnelKeys (filename))
		{
			keys = i2p::data::PrivateKeys::CreateRandomKeys (sigType, cryptoType, true);
			LogPrint (eLogInfo, "Clients: New transient keys created");
			return true;
		}

		const auto fullPath = i2p::fs::DataDirPath (filename);
		try
		{
			const auto bytes = i2p::fs::ReadTunnelKeyInput (fullPath);
			if (!bytes.empty ())
			{
				if (keys.FromBuffer (bytes.data (), bytes.size ()) != bytes.size ())
				{
					LogPrint (eLogCritical, "Clients: Failed to load keyfile");
					return false;
				}
				LogPrint (eLogInfo, "Clients: Local keys loaded");
				return true;
			}
		}
		catch (const std::runtime_error &)
		{
			LogPrint (eLogCritical, "Clients: Cannot read keyfile safely");
			return false;
		}

		// A user-selected path grants no artifact authority. First use
		// must never replace a file published after the missing read.
		if (i2p::data::RequiresArtifactStorage ())
		{
			LogPrint (eLogCritical, "Clients: Delegated storage requires provisioned tunnel keys");
			return false;
		}
		const auto generated = i2p::data::PrivateKeys::CreateRandomKeys (sigType, cryptoType, true);
		const auto len = generated.GetFullLen ();
		if (!len || len > i2p::fs::MAX_TUNNEL_KEY_BYTES) return false;
		i2p::SecureBytes bytes (len);
		if (generated.ToBuffer (bytes.data (), len) != len
			|| !i2p::fs::AtomicCreatePrivate (fullPath, bytes.as_string_view ()))
		{
			LogPrint (eLogCritical, "Clients: Unable to persist private keys file");
			return false;
		}
		keys = generated;
		LogPrint (eLogInfo, "Clients: New private keys file created");
		return true;
	}

	std::vector<std::shared_ptr<DatagramSessionInfo>> ClientContext::GetForwardInfosFor (
		const i2p::data::IdentHash & destination)
	{
		std::vector<std::shared_ptr<DatagramSessionInfo>> infos;
		std::lock_guard<std::mutex> lock (m_ForwardsMutex);
		for (const auto & c : m_ClientForwards)
		{
			if (c.second->IsLocalDestination (destination))
			{
				for (auto & i : c.second->GetSessions ()) infos.push_back (i);
			}
		}
		for (const auto & s : m_ServerForwards)
		{
			if (std::get<0> (s.first) == destination)
			{
				for (auto & i : s.second->GetSessions ()) infos.push_back (i);
			}
		}
		return infos;
	}

	std::shared_ptr<ClientDestination> ClientContext::CreateNewLocalDestination (bool isPublic,
		i2p::data::SigningKeyType sigType, i2p::data::CryptoKeyType cryptoType, const i2p::util::Mapping * params)
	{
		i2p::data::PrivateKeys keys = i2p::data::PrivateKeys::CreateRandomKeys (sigType, cryptoType, true);
		auto localDestination = std::make_shared<RunnableClientDestination> (keys, isPublic, params);
		return AddLocalDestination (std::move (localDestination), params);
	}

	std::shared_ptr<ClientDestination> ClientContext::CreateNewLocalDestination (boost::asio::io_context & service,
		bool isPublic, i2p::data::SigningKeyType sigType, i2p::data::CryptoKeyType cryptoType,
		const i2p::util::Mapping * params)
	{
		i2p::data::PrivateKeys keys = i2p::data::PrivateKeys::CreateRandomKeys (sigType, cryptoType, true);
		auto localDestination = std::make_shared<ClientDestination> (service, keys, isPublic, params);
		return AddLocalDestination (std::move (localDestination), params);
	}

	std::shared_ptr<ClientDestination> ClientContext::CreateNewMatchedTunnelDestination (
		const i2p::data::PrivateKeys & keys, const std::string & name, const i2p::util::Mapping * params)
	{
		auto localDestination = std::make_shared<MatchedTunnelDestination> (keys, name, params);
		return AddLocalDestination (std::move (localDestination), params, &keys);
	}

	std::shared_ptr<ClientDestination> ClientContext::AddLocalDestination (std::shared_ptr<ClientDestination> localDestination,
		const i2p::util::Mapping * params, const i2p::data::PrivateKeys * keys)
	{
		// Serialize factory starts without holding the registry lock across
		// destination initialization or service-thread startup.
		std::lock_guard creationLock (m_DestinationCreationMutex);
		std::shared_ptr<ClientDestination> existing;
		{
			std::unique_lock<std::mutex> l (m_DestinationsMutex);
			auto [it, added] = m_Destinations.emplace (localDestination->GetIdentHash (), localDestination);
			if (!added) existing = it->second;
		}
		if (existing)
		{
			// A competing creator can win after the caller's first lookup.
			// Check the winner before restarting it or renewing its signer.
			if (params) CheckStreamingProfile (*params, existing);
			if (keys && !existing->AcceptSharedKeys (*keys))
				throw std::invalid_argument ("Shared destination authorization conflict");
			localDestination = std::move (existing);
		}
		localDestination->Start ();
		return localDestination;
	}

	void ClientContext::DeleteLocalDestination (std::shared_ptr<ClientDestination> destination)
	{
		if (!destination) return;
		bool removed = false;
		{
			std::unique_lock<std::mutex> l (m_DestinationsMutex);
			auto it = m_Destinations.find (destination->GetIdentHash ());
			if (it != m_Destinations.end () && it->second == destination)
			{
				RevokePoolLocked (it->first);
				m_Destinations.erase (it);
				removed = true;
			}
			else
			{
				// The registry key may have been replaced without mutating
				// the destination object (ReplaceLocalDestinationHash). Remove
				// by object identity so the replaced key cannot be orphaned.
				for (it = m_Destinations.begin (); it != m_Destinations.end (); ++it)
					if (it->second == destination)
					{
						RevokePoolLocked (it->first);
						m_Destinations.erase (it);
						removed = true;
						break;
					}
			}
		}
		if (removed) destination->Stop ();
	}

	bool ClientContext::CommitIdleIdentity (const std::shared_ptr<ClientDestination> & destination,
		const ClientDestination::IdleReplacement & replacement)
	{
		if (!destination || !replacement.previous || !replacement.next || !replacement.previous->signing
			|| !replacement.next->signing || replacement.previous->sections.empty ()
			|| replacement.previous->sections.size () != replacement.next->sections.size ())
			return false;
		const auto previous = replacement.previous->signing->GetPublic ();
		const auto next = replacement.next->signing->GetPublic ();
		if (!previous || !next) return false;
		const auto & oldHash = previous->GetIdentHash ();
		const auto & newHash = next->GetIdentHash ();
		std::lock_guard registry (m_DestinationsMutex);
		const auto current = m_Destinations.find (oldHash);
		if (current == m_Destinations.end () || current->second != destination || m_SharedLocalDestination == destination)
			return false;
		// Reserve the registry node before publishing any key. A conflicting
		// name, stale generation or renewed sharing leaves both maps intact.
		auto [provisional, inserted] = m_Destinations.emplace (newHash, destination);
		if (!inserted) return false;
		auto rollback = i2p::modern::ScopeExit ([&] { m_Destinations.erase (provisional); });
		if (!destination->CommitIdleReplacement (replacement)) return false;
		rollback.dismiss ();
		RevokePoolLocked (oldHash);
		m_Destinations.erase (current);
		return true;
	}

	bool ClientContext::ReplaceLocalDestinationHash (
		const i2p::data::IdentHash & oldIdentHash, const i2p::data::IdentHash & newIdentHash)
	{
		std::unique_lock<std::mutex> l (m_DestinationsMutex);
		auto it = m_Destinations.find (oldIdentHash);
		if (it == m_Destinations.end ()) return false;
		auto dest = it->second;
		if (!dest) return false;
		if (oldIdentHash == newIdentHash) return true;
		if (m_Destinations.contains (newIdentHash)) return false;
		m_Destinations.emplace (newIdentHash, dest);
		RevokePoolLocked (it->first);
		m_Destinations.erase (it);
		return true;
	}

	std::shared_ptr<ClientDestination> ClientContext::CreateNewLocalDestination (
		const i2p::data::PrivateKeys & keys, bool isPublic, const i2p::util::Mapping * params)
	{
		auto localDestination = std::make_shared<RunnableClientDestination> (keys, isPublic, params);
		return AddLocalDestination (std::move (localDestination), params, &keys);
	}

	std::shared_ptr<ClientDestination> ClientContext::CreateNewLocalDestination (boost::asio::io_context & service,
		const i2p::data::PrivateKeys & keys, bool isPublic, const i2p::util::Mapping * params)
	{
		auto localDestination = std::make_shared<ClientDestination> (service, keys, isPublic, params);
		return AddLocalDestination (std::move (localDestination), params, &keys);
	}

	void ClientContext::CreateNewSharedLocalDestination ()
	{
		i2p::util::Mapping params;
		ReadI2CPOptionsFromConfig ("shareddest.", params);
		params.Insert (I2CP_PARAM_OUTBOUND_NICKNAME, "SharedDest");

		auto localDestination = CreateNewLocalDestination (false, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
			i2p::data::CRYPTO_KEY_TYPE_ELGAMAL,
			&params); // non-public, EDDSA
		{
			std::lock_guard<std::mutex> l (m_DestinationsMutex);
			m_SharedLocalDestination = localDestination;
		}
		localDestination->Acquire ();
	}

	std::shared_ptr<ClientDestination> ClientContext::FindLocalDestination (
		const i2p::data::IdentHash & destination) const
	{
		std::lock_guard<std::mutex> l (m_DestinationsMutex);
		auto it = m_Destinations.find (destination);
		if (it != m_Destinations.end ()) return it->second;
		return nullptr;
	}

	template <typename Section, typename Type>
	std::string ClientContext::GetI2CPOption (
		const Section & section, const std::string & name, const Type & value) const
	{
		return section.second.get (boost::property_tree::ptree::path_type (name, '/'), std::to_string (value));
	}

	template <typename Section>
	std::string ClientContext::GetI2CPStringOption (
		const Section & section, const std::string & name, const std::string & value) const
	{
		return section.second.get (boost::property_tree::ptree::path_type (name, '/'), value);
	}

	template <typename Section>
	void ClientContext::ReadI2CPOptionsGroup (
		const Section & section, const std::string & group, i2p::util::Mapping & options) const
	{
		for (const auto & it : section.second)
		{
			std::string_view name = it.first;
			if (name.starts_with ("option.") && (group == I2CP_PARAM_LEASESET_CLIENT_DH
					|| group == I2CP_PARAM_LEASESET_CLIENT_PSK))
				name.remove_prefix (sizeof ("option.") - 1);
			if (name.starts_with (group) && !options.Insert (name, it.second.data ()))
				throw std::invalid_argument ("Duplicate LeaseSet option");
		}
	}

	template <typename Section>
	void ClientContext::ReadI2CPOptions (const Section & section, bool isServer, i2p::util::Mapping & options) const
	{
		options.Insert (I2CP_PARAM_INBOUND_TUNNEL_LENGTH,
			GetI2CPOption (section, I2CP_PARAM_INBOUND_TUNNEL_LENGTH, DEFAULT_INBOUND_TUNNEL_LENGTH));
		options.Insert (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH,
			GetI2CPOption (section, I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, DEFAULT_OUTBOUND_TUNNEL_LENGTH));
		options.Insert (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY,
			GetI2CPOption (section, I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, DEFAULT_INBOUND_TUNNELS_QUANTITY));
		options.Insert (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY,
			GetI2CPOption (section, I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, DEFAULT_OUTBOUND_TUNNELS_QUANTITY));
		options.Insert (I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE,
			GetI2CPOption (
				section, I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE, DEFAULT_INBOUND_TUNNELS_LENGTH_VARIANCE));
		options.Insert (I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE,
			GetI2CPOption (
				section, I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE, DEFAULT_OUTBOUND_TUNNELS_LENGTH_VARIANCE));
		options.Insert (
			I2CP_PARAM_TAGS_TO_SEND, GetI2CPOption (section, I2CP_PARAM_TAGS_TO_SEND, DEFAULT_TAGS_TO_SEND));
		options.Insert (I2CP_PARAM_MIN_TUNNEL_LATENCY,
			GetI2CPOption (section, I2CP_PARAM_MIN_TUNNEL_LATENCY, DEFAULT_MIN_TUNNEL_LATENCY));
		options.Insert (I2CP_PARAM_MAX_TUNNEL_LATENCY,
			GetI2CPOption (section, I2CP_PARAM_MAX_TUNNEL_LATENCY, DEFAULT_MAX_TUNNEL_LATENCY));
		options.Insert (I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_INITIAL_ACK_DELAY, DEFAULT_INITIAL_ACK_DELAY));
		options.Insert (I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_OUTBOUND_SPEED, DEFAULT_MAX_OUTBOUND_SPEED));
		options.Insert (I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_INBOUND_SPEED, DEFAULT_MAX_INBOUND_SPEED));
		options.Insert (I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_CONCURRENT_STREAMS, DEFAULT_MAX_CONCURRENT_STREAMS));
		options.Insert (I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_CONNS_PER_MINUTE, DEFAULT_MAX_CONNS_PER_MINUTE));
		options.Insert (I2CP_PARAM_STREAMING_MAX_CONNS_PER_HOUR,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_CONNS_PER_HOUR, DEFAULT_MAX_CONNS_PER_HOUR));
		options.Insert (I2CP_PARAM_STREAMING_MAX_CONNS_PER_DAY,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_CONNS_PER_DAY, DEFAULT_MAX_CONNS_PER_DAY));
		options.Insert (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_MINUTE,
			GetI2CPOption (
				section, I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_MINUTE, DEFAULT_MAX_TOTAL_CONNS_PER_MINUTE));
		options.Insert (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_HOUR,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_HOUR, DEFAULT_MAX_TOTAL_CONNS_PER_HOUR));
		options.Insert (I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_DAY,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_TOTAL_CONNS_PER_DAY, DEFAULT_MAX_TOTAL_CONNS_PER_DAY));
		options.Insert (I2CP_PARAM_STREAMING_ANSWER_PINGS,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_ANSWER_PINGS, isServer ? DEFAULT_ANSWER_PINGS : false));
		options.Insert (
			I2CP_PARAM_STREAMING_DONT_SIGN, GetI2CPOption (section, I2CP_PARAM_STREAMING_DONT_SIGN, DEFAULT_DONT_SIGN));
		options.Insert (I2CP_PARAM_STREAMING_PROFILE,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_PROFILE, DEFAULT_STREAMING_PROFILE));
		auto readRaw = [&section] (std::string_view key) -> std::optional<std::string_view>
		{
			const std::string name (key);
			const std::string alias = "option." + name;
			if (section.second.count (name) + section.second.count (alias) > 1)
				throw std::invalid_argument ("Duplicate destination option");
			if (auto it = section.second.find (name); it != section.second.not_found ()) return it->second.data ();
			if (auto it = section.second.find (alias); it != section.second.not_found ()) return it->second.data ();
			return std::nullopt;
		};
		if (auto value = readRaw (I2CP_PARAM_STREAMING_LIMIT_ACTION))
			options.Insert (I2CP_PARAM_STREAMING_LIMIT_ACTION, *value);
		if (auto value = readRaw (I2CP_PARAM_ENABLE_ACCESS_LIST))
			options.Insert (I2CP_PARAM_ENABLE_ACCESS_LIST, *value);
		if (auto value = readRaw (I2CP_PARAM_ENABLE_BLACKLIST)) options.Insert (I2CP_PARAM_ENABLE_BLACKLIST, *value);
		if (auto value = readRaw (I2CP_PARAM_ACCESS_LIST))
			options.Insert (I2CP_PARAM_ACCESS_LIST,
				i2p::stream::CanonicalizeStreamingPeerList (*value, MakeLocalPeerResolver (m_AddressBook)));
		if (section.second.count (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE))
		{
			const auto text = GetI2CPStringOption (section, I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE, "");
			if (!i2p::stream::ParseStreamingMessageSize (text))
				throw std::invalid_argument ("Invalid Streaming payload ceiling");
			options.Insert (I2CP_PARAM_STREAMING_MAX_MESSAGE_SIZE, text);
		}
		options.Insert (I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, i2p::stream::MAX_WINDOW_SIZE));
		if (auto value = readRaw (I2CP_PARAM_DONT_PUBLISH_LEASESET))
			options.Insert (I2CP_PARAM_DONT_PUBLISH_LEASESET, *value);
		if (auto value = readRaw (I2CP_PARAM_LEASESET_TYPE))
			options.Insert (I2CP_PARAM_LEASESET_TYPE, *value);
		ReadI2CPOptionsGroup (section, std::string (i2p::data::LeaseSetServiceRecords::Prefix), options);
		options.Insert (I2CP_PARAM_STREAMING_MAX_RESENDS,
			GetI2CPOption (section, I2CP_PARAM_STREAMING_MAX_RESENDS, i2p::stream::MAX_NUM_RESEND_ATTEMPTS));
#if OPENSSL_PQ
		// Hybrid + X25519. ElGamal cannot be combined with a hybrid type;
		// the strict parser enforces the same policy as Java.
		std::string encType = GetI2CPStringOption (section, I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, "6,4");
#else
		std::string encType
			= GetI2CPStringOption (section, I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, isServer ? "4" : "4,0");
#endif
		if (encType.length () > 0) options.Insert (I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, encType);
		// Preserve explicit zero, empty and conflicting settings. Only the
		// destination knows whether omitted fields inherit an active policy.
		for (const auto * key : { I2CP_PARAM_LEASESET_PRIV_KEY, I2CP_PARAM_LEASESET_SECRET,
				 I2CP_PARAM_LEASESET_AUTH_TYPE })
			if (auto value = readRaw (key)) options.Insert (key, *value);
		ReadI2CPOptionsGroup (section, I2CP_PARAM_LEASESET_CLIENT_DH, options);
		ReadI2CPOptionsGroup (section, I2CP_PARAM_LEASESET_CLIENT_PSK, options);
		std::string explicitPeers = GetI2CPStringOption (section, I2CP_PARAM_EXPLICIT_PEERS, "");
		if (explicitPeers.length () > 0) options.Insert (I2CP_PARAM_EXPLICIT_PEERS, explicitPeers);
		std::string trustedRouters = GetI2CPStringOption (section, I2CP_PARAM_TRUSTED_ROUTERS, "");
		if (trustedRouters.length () > 0) options.Insert (I2CP_PARAM_TRUSTED_ROUTERS, trustedRouters);
		std::string ratchetInboundTags = GetI2CPStringOption (section, I2CP_PARAM_RATCHET_INBOUND_TAGS, "");
		if (ratchetInboundTags.length () > 0) options.Insert (I2CP_PARAM_RATCHET_INBOUND_TAGS, ratchetInboundTags);
		for (const auto * key : { I2CP_PARAM_INBOUND_RANDOM_KEY, I2CP_PARAM_OUTBOUND_RANDOM_KEY })
			if (auto value = readRaw (key); value && !value->empty ()) options.Insert (key, *value);
	}

	template void ClientContext::ReadI2CPOptions<std::pair<const std::string, boost::property_tree::ptree>> (
		const std::pair<const std::string, boost::property_tree::ptree> &, bool, i2p::util::Mapping &) const;

	void ClientContext::ReadI2CPOptionsFromConfig (const std::string & prefix, i2p::util::Mapping & options) const
	{
		std::string value;
		if (i2p::config::GetOption (prefix + I2CP_PARAM_INBOUND_TUNNEL_LENGTH, value))
			options.Insert (I2CP_PARAM_INBOUND_TUNNEL_LENGTH, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, value))
			options.Insert (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE, value))
			options.Insert (I2CP_PARAM_INBOUND_TUNNELS_LENGTH_VARIANCE, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, value))
			options.Insert (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, value))
			options.Insert (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE, value))
			options.Insert (I2CP_PARAM_OUTBOUND_TUNNELS_LENGTH_VARIANCE, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_MIN_TUNNEL_LATENCY, value))
			options.Insert (I2CP_PARAM_MIN_TUNNEL_LATENCY, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_MAX_TUNNEL_LATENCY, value))
			options.Insert (I2CP_PARAM_MAX_TUNNEL_LATENCY, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_LEASESET_TYPE, value))
			options.Insert (I2CP_PARAM_LEASESET_TYPE, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, value))
			options.Insert (I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, value);
		// Copy credentials directly into the wiping Mapping. Reusing the
		// general option string can leave bytes from a longer credential.
		const auto & configured = i2p::config::m_Options;
		for (const auto * name : { I2CP_PARAM_LEASESET_PRIV_KEY, I2CP_PARAM_LEASESET_SECRET })
		{
			const auto found = configured.find (prefix + name);
			if (found == configured.end ()) continue;
			const auto & credential = found->second.as<std::string> ();
			if (!credential.empty ()) options.Insert (name, credential);
		}
		if (i2p::config::GetOption (prefix + I2CP_PARAM_STREAMING_PROFILE, value))
			options.Insert (I2CP_PARAM_STREAMING_PROFILE, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, value))
			options.Insert (I2CP_PARAM_STREAMING_MAX_WINDOW_SIZE, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_STREAMING_MAX_RESENDS, value))
			options.Insert (I2CP_PARAM_STREAMING_MAX_RESENDS, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_STREAMING_LIMIT_ACTION, value))
			options.Insert (I2CP_PARAM_STREAMING_LIMIT_ACTION, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_ENABLE_ACCESS_LIST, value))
			options.Insert (I2CP_PARAM_ENABLE_ACCESS_LIST, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_ENABLE_BLACKLIST, value))
			options.Insert (I2CP_PARAM_ENABLE_BLACKLIST, value);
		if (i2p::config::GetOption (prefix + I2CP_PARAM_ACCESS_LIST, value))
			options.Insert (I2CP_PARAM_ACCESS_LIST,
				i2p::stream::CanonicalizeStreamingPeerList (value, MakeLocalPeerResolver (m_AddressBook)));
	}

	IRCServerOptions ClientContext::ReadIRCServerOptions (const boost::property_tree::ptree & section) const
	{
		using Path = boost::property_tree::ptree::path_type;
		auto option = [&section] (const char * name) -> std::optional<std::string>
		{
			auto value = section.get_optional<std::string> (Path (name, '/'));
			if (!value) return std::nullopt;
			return *value;
		};
		IRCServerOptions options;
		bool methodSpecified = false;
		if (auto value = option (I2P_SERVER_TUNNEL_IRCSERVER_METHOD))
		{
			methodSpecified = true;
			if (!ParseIRCServerMethod (*value, options.method))
				throw std::invalid_argument ("Invalid IRC server method");
		}
		const std::string legacyPassword = section.get<std::string> (Path (I2P_SERVER_TUNNEL_WEBIRC_PASSWORD, '/'), "");
		if (auto value = option (I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_PASSWORD))
			options.webircPassword = *value;
		else
			options.webircPassword = legacyPassword;
		// Preserve the historical tunnel option: a nonempty webircpassword
		// selected WEBIRC unless the new method option is explicit.
		if (!methodSpecified && !legacyPassword.empty ()) options.method = IRCServerMethod::eWebirc;
		if (auto value = option (I2P_SERVER_TUNNEL_IRCSERVER_CLOAK_KEY)) options.cloakKey = *value;
		if (auto value = option (I2P_SERVER_TUNNEL_IRCSERVER_FAKE_HOSTNAME)) options.fakeHostname = *value;
		if (auto value = option (I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_SPOOF_IP)) options.webircSpoofIP = *value;
		std::string error;
		if (!ValidateIRCServerOptions (options, error)) throw std::invalid_argument (error);
		return options;
	}

	static size_t GetUDPTunnelMaxWindow (const boost::property_tree::ptree & section)
	{
		size_t w = section.get<size_t> (UDP_TUNNEL_MAX_WINDOW, I2P_UDP_DEFAULT_MAX_NUM_UNACKED_DATAGRAMS);
		if (w < I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS) w = I2P_UDP_MIN_MAX_NUM_UNACKED_DATAGRAMS;
		if (w > I2P_UDP_MAX_NUM_UNACKED_DATAGRAMS) w = I2P_UDP_MAX_NUM_UNACKED_DATAGRAMS;
		return w;
	}

	namespace
	{
		std::string ProfileLeaf (const ManagedTunnel & profile)
		{
			return "managed-" + profile.id + ".profile";
		}

		std::string IdentityLeaf (const ManagedTunnel & profile)
		{
			return "managed-" + profile.id + ".identity";
		}

		bool AllowedBackend (const ManagedTunnel & profile)
		{
			if (profile.Listener () && profile.kind != I2P_TUNNELS_SECTION_TYPE_BIDIR) return true;
			// A browser or local control client cannot publish an
			// arbitrary loopback service through the router.
			return ReadPrivateLeaf ("managed-server-ports", 1024,
				[&] (std::string_view ports)
				{
					const auto selected = std::to_string (profile.port);
					bool allowed = false;
					while (!ports.empty ())
					{
						const auto end = ports.find ('\n');
						const auto line = ports.substr (0, end);
						if (line.empty () || line.size () > 5 || line.find_first_not_of ("0123456789") != line.npos)
							return false;
						if (line == selected) allowed = true;
						if (end == ports.npos) break;
						ports.remove_prefix (end + 1);
					}
					return allowed;
				});
		}

		bool CreateManagedIdentity (const ManagedTunnel & profile)
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			std::array<uint8_t, 4096> bytes { };
			auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
			const auto len = keys.GetFullLen ();
			if (!len || len > bytes.size () || keys.ToBuffer (bytes.data (), bytes.size ()) != len) return false;
			return i2p::data::WriteArtifact (
				i2p::data::StorageArtifact::TunnelIdentity, IdentityLeaf (profile), { bytes.data (), len });
		}

		bool StoreManaged (const ManagedTunnel & profile, std::string_view data)
		{
			return i2p::data::WriteArtifact (i2p::data::StorageArtifact::TunnelProfile, ProfileLeaf (profile),
				{ reinterpret_cast<const uint8_t *> (data.data ()), data.size () });
		}

		bool MatchesManagedFile (const ManagedTunnel & profile)
		{
			return ReadPrivateLeaf (ProfileLeaf (profile).c_str (), 1024,
				[&] (std::string_view bytes) { return bytes == profile.Encode (); });
		}
	}

	std::vector<std::string> ClientContext::ManagedProfiles () const
	{
		std::lock_guard lock (m_ReportMutex);
		std::vector<std::string> result;
		for (const auto & item : m_Managed) result.push_back (item.second.Encode ());
		return result;
	}

	void ClientContext::LoadManagedProfiles ()
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_ManagedState != ManagedState::Unloaded) return;
		// Read only at startup. Manual edits invalidate subsequent
		// writes until the operator restarts the daemon.
		std::map<std::string, ManagedTunnel> profiles;
		try
		{
			for (const auto & entry : std::filesystem::directory_iterator (i2p::fs::GetDataDir ()))
			{
				const auto file = entry.path ().filename ().string ();
				if (!i2p::data::IsManagedLeaf (i2p::data::StorageArtifact::TunnelProfile, file)) continue;
				const auto record
					= ReadPrivateLeaf (file.c_str (), 1024, [] (std::string_view data) { return std::string (data); });
				if (record == "retired-v1") continue;
				auto profile = ManagedTunnel::Parse (record);
				if (!profile || !profile->revision || ProfileLeaf (*profile) != file || profiles.size () >= 128
					|| !profiles.emplace (profile->name, *profile).second)
					throw std::runtime_error ("Invalid managed tunnel profile");
			}
			std::lock_guard lock (m_ReportMutex);
			m_Managed.swap (profiles);
			m_ManagedState = ManagedState::Ready;
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Clients: Cannot load managed profiles, editing disabled");
		}
	}

	bool ClientContext::SaveManagedProfile (std::string_view draft)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_ManagedState != ManagedState::Ready) return false;
		try
		{
			auto profile = ManagedTunnel::Parse (draft);
			if (!profile || !AllowedBackend (*profile)) return false;
			auto prior = m_Managed.find (profile->name);
			const bool create = profile->revision == 0;
			if (create)
			{
				if (prior != m_Managed.end () || m_Managed.size () >= 128 || m_ServiceNames.Contains (profile->name)
					|| m_ActiveSections.contains (profile->name))
					return false;
				profile->id = NewTunnelIdentifier ();
				for (const auto & leaf : { ProfileLeaf (*profile), IdentityLeaf (*profile) })
					if (std::filesystem::symlink_status (i2p::fs::DataDirPath (leaf)).type ()
						!= std::filesystem::file_type::not_found)
						return false;
			}
			else
			{
				if (prior == m_Managed.end () || prior->second.id != profile->id
					|| prior->second.revision != profile->revision || prior->second.kind != profile->kind
					|| prior->second.dedicated != profile->dedicated || (prior->second.extended && !profile->extended)
					|| (prior->second.publication && !profile->publication) || (prior->second.idle && !profile->idle)
					|| profile->revision == std::numeric_limits<int32_t>::max () || !MatchesManagedFile (prior->second))
					return false;
			}
			for (const auto & [name, other] : m_Managed)
			{
				if (name == profile->name) continue;
				// Do not publish a managed proxy through another
				// managed listener, even if its port was authorized.
				const auto listener = profile->Listener ();
				const auto sibling = other.Listener ();
				if ((listener && (listener == sibling || listener == other.port))
					|| (sibling && sibling == profile->port))
					return false;
				if (profile->kind == I2P_TUNNELS_SECTION_TYPE_STREAMR_SERVER && other.kind == profile->kind
					&& other.port == profile->port)
					return false;
			}
			++profile->revision;
			if (!ManagedTunnel::Parse (profile->Encode ())) return false;
			auto next = m_Managed;
			next.insert_or_assign (profile->name, *profile);
			// A failed second commit leaves an unreferenced private
			// identity. Never retry by overwriting a retained one.
			if (create && profile->dedicated && !CreateManagedIdentity (*profile)) return false;
			// A failed acknowledgement may follow a committed
			// rename. Refuse further editing until the next scan.
			m_ManagedState = ManagedState::Uncertain;
			if (!StoreManaged (*profile, profile->Encode ())) return false;
			std::lock_guard lock (m_ReportMutex);
			m_Managed.swap (next);
			m_Report = { };
			m_PreviewSections.clear ();
			m_ManagedState = ManagedState::Ready;
			return true;
		}
		catch (const std::exception &)
		{
			return false;
		}
	}

	bool ClientContext::RetireManagedProfile (std::string_view record)
	{
		std::lock_guard lifecycle (m_TunnelLifecycle);
		if (m_ManagedState != ManagedState::Ready) return false;
		try
		{
			const auto profile = ManagedTunnel::Parse (record);
			if (!profile || !profile->revision) return false;
			const auto & name = profile->name;
			const auto current = m_Managed.find (name);
			if (current == m_Managed.end () || current->second.Encode () != record || !MatchesManagedFile (*profile))
				return false;
			const auto owner = m_ManagedOwners.find (name);
			if (owner != m_ManagedOwners.end () && owner->second != profile->id) return false;

			// Publish retirement before stop. A crash during drain
			// must never restart the service. An uncertain commit
			// prevents any further write until a fresh startup.
			m_ManagedState = ManagedState::Uncertain;
			{
				std::lock_guard lock (m_ReportMutex);
				m_PreviewSections.clear ();
				m_Report = { };
			}
			bool acknowledged = false;
			try
			{
				acknowledged = StoreManaged (*profile, "retired-v1");
			}
			catch (const std::exception &)
			{
			}
			if (!acknowledged)
			{
				// The rename may have completed. Only an exact
				// read through the configured backend justifies
				// keeping this revision active. Never replay.
				try
				{
					if (MatchesManagedFile (*profile)) return false;
				}
				catch (const std::exception &)
				{
				}
			}
			{
				std::lock_guard lock (m_ReportMutex);
				m_Managed.erase (current);
			}
			if (owner != m_ManagedOwners.end ())
			{
				m_ServiceTickets.erase (name);
				auto drain = [&] (auto & registry, std::mutex & mutex)
				{
					std::shared_ptr<I2PService> retired;
					{
						std::lock_guard lock (mutex);
						for (auto it = registry.begin (); it != registry.end (); ++it)
							if (name == it->second->GetName ())
							{
								retired = it->second;
								registry.erase (it);
								break;
							}
					}
					if (retired) retired->Stop ();
				};
				drain (m_ClientTunnels, m_ProxyMutex);
				drain (m_ServerTunnels, m_ProxyMutex);
				drain (m_StreamrTunnels, m_ForwardsMutex);
				m_ManagedOwners.erase (owner);
				m_ActiveSections.erase (name);
				m_Offline->entries.erase (name);
				m_TunnelTypes.erase (name);
			}
			if (!m_ActiveSections.contains (name)) m_ServiceNames.Forget (name);
			if (acknowledged) m_ManagedState = ManagedState::Ready;
			return acknowledged;
		}
		catch (const std::exception &)
		{
			return false;
		}
	}

	boost::property_tree::ptree ClientContext::ManagedSections () const
	{
		boost::property_tree::ptree sections;
		for (const auto & [name, profile] : m_Managed)
		{
			if (!AllowedBackend (profile) || !MatchesManagedFile (profile))
				throw std::runtime_error ("Managed profile policy changed");
			boost::property_tree::ptree fields;
			fields.put ("type", profile.kind);
			fields.put ("port", profile.port);
			fields.put ("address", "127.0.0.1");
			fields.put ("keys", profile.dedicated ? IdentityLeaf (profile) : "transient");
			fields.put ("startOnLoad", profile.start ? "true" : "false");
			if (auto client = std::get_if<ManagedTunnel::Client> (&profile.route))
			{
				fields.put ("destination", client->destination);
				fields.put ("destinationport", profile.remote);
			}
			else if (std::holds_alternative<ManagedTunnel::Server> (profile.route))
			{
				fields.put ("host", "127.0.0.1");
				fields.put ("inport", profile.remote);
			}
			if (profile.extended)
			{
				// I2CP dotted names are literal keys. The session
				// count also participates in the preview digest.
				using Path = boost::property_tree::ptree::path_type;
				fields.put ("managedsessions", profile.sessions);
				if (profile.idle)
				{
					fields.put (Path (I2P_CLIENT_TUNNEL_REDUCE_IDLE_TIME, '/'), profile.idle->reduceSeconds * 1000ULL);
					fields.put (Path (I2P_CLIENT_TUNNEL_CLOSE_IDLE_TIME, '/'), profile.idle->suspendSeconds * 1000ULL);
				}
				const auto options = profile.ServerOptions ();
				for (const auto & [key, value] : options.GetOptions ()) fields.put (Path (key, '/'), value);
				fields.put (Path (I2CP_PARAM_INBOUND_TUNNEL_LENGTH, '/'), profile.pool.inboundHops);
				fields.put (Path (I2CP_PARAM_OUTBOUND_TUNNEL_LENGTH, '/'), profile.pool.outboundHops);
				fields.put (Path (I2CP_PARAM_INBOUND_TUNNELS_QUANTITY, '/'), profile.pool.inboundQuantity);
				fields.put (Path (I2CP_PARAM_OUTBOUND_TUNNELS_QUANTITY, '/'), profile.pool.outboundQuantity);
				if (profile.tls == "listener") fields.put ("listentls", "true");
				if (profile.tls == "system") fields.put ("ssl", "true");
				if (profile.kind == I2P_TUNNELS_SECTION_TYPE_BIDIR)
				{
					fields.put ("proxyport", profile.auxiliary);
					fields.put ("shareidentity", "true");
				}
				if (profile.kind == I2P_TUNNELS_SECTION_TYPE_STREAMR_SERVER)
					fields.put ("sourceport", profile.auxiliary);
			}
			sections.push_back ({ name, fields });
		}
		return sections;
	}

	namespace
	{
		bool ConfiguredTunnelStart (const boost::property_tree::ptree & section)
		{
			return ShouldStartTunnelOnLoad (ReadTunnelBoolean (section, I2P_TUNNEL_ENABLE, true),
				ReadTunnelBoolean (section, I2P_TUNNEL_START_ON_LOAD, true));
		}

		// Import once per reload. The expanded bytes are part of
		// both the preview digest and the applied section snapshot.
		bool ExpandTunnelFilter (
			boost::property_tree::ptree & section, std::optional<std::string> & list, size_t & budget)
		{
			auto filter = section.get_optional<std::string> (I2P_SERVER_TUNNEL_FILTER_DEFINITION);
			if (!filter || !filter->starts_with ("java-v1:")
				|| filter->find (" file tunnel-filter.b32") == filter->npos)
				return true;
			if (!list)
				list = ReadPrivateLeaf (
					"tunnel-filter.b32", 16384, [] (std::string_view input) { return std::string (input); });
			const auto before = filter->size ();
			if (!FilterDefinition::ImportList (*filter, *list)) return false;
			const auto growth = filter->size () > before ? filter->size () - before : 0;
			if (growth > budget) return false;
			budget -= growth;
			section.put (I2P_SERVER_TUNNEL_FILTER_DEFINITION, *filter);
			return true;
		}
	}

	// Validate the full reload input before touching any service.
	bool ClientContext::ReadTunnels (bool reload, bool preview, int32_t expected)
	{
		if (m_ManagedState == ManagedState::Uncertain) return false;
		m_ApplyFailure = false;
		m_Reloading = reload;
		auto finish = i2p::modern::ScopeExit ([this] { m_Reloading = false; });
		Sections reviewed;
		{
			std::lock_guard lock (m_ReportMutex);
			if (expected && (!m_Report.preview || expected != m_Report.ticket)) return false;
			m_Report = { };
			reviewed.swap (m_PreviewSections);
		}
		int numClientTunnels = 0, numServerTunnels = 0;
		// Each section needs a unique administrative name; removed or renamed
		// tunnels release their names on reload.
		std::vector<boost::property_tree::ptree> snapshot;
		try
		{
			std::string tunConf, tunDir;
			i2p::config::GetOption ("tunconf", tunConf);
			if (tunConf.empty ()) tunConf = i2p::fs::DataDirPath ("tunnels.conf");
			i2p::config::GetOption ("tunnelsdir", tunDir);
			if (tunDir.empty ()) tunDir = i2p::fs::DataDirPath ("tunnels.d");

			// Read and expand everything before detaching a live filter.
			auto inputs = i2p::fs::ReadTunnelConfigInputs (tunConf, tunDir);
			snapshot.reserve (inputs.files.size () + 1);
			std::optional<std::string> list;
			size_t remaining = MAX_TUNNEL_CONFIG_SECTIONS;
			for (auto & file : inputs.files)
			{
				auto & sections = snapshot.emplace_back ();
				const auto mode = reload ? TunnelParseMode::Reload : TunnelParseMode::Startup;
				if (!ParseTunnelSections (file.bytes, mode, sections, remaining))
					LogPrint (eLogWarning, "Clients: Invalid tunnel file ", snapshot.size (),
						", recovered sections: ", sections.size ());
				remaining -= sections.size ();
				file.bytes.clear ();
				for (auto & section : sections)
				{
					// Reject an ambiguous authority before any tunnel starts,
					// including sections recovered from a malformed file.
					(void)ConfiguredTunnelStart (section.second);
					if (ReadTunnelDelayOpen (section.second))
					{
						const auto typeNode = section.second.find (I2P_TUNNELS_SECTION_TYPE);
						const std::string delayType = typeNode == section.second.not_found ()
							? std::string ()
							: NormalizeTunnelSectionType (typeNode->second.data ());
						if (delayType != I2P_TUNNELS_SECTION_TYPE_CLIENT
							&& delayType != I2P_TUNNELS_SECTION_TYPE_IRCCLIENT)
							throw std::invalid_argument ("delayOpen is not supported for this tunnel type");
					}
					const auto type = section.second.find (I2P_TUNNELS_SECTION_TYPE);
					if (type != section.second.not_found () && type->second.data () == I2P_TUNNELS_SECTION_TYPE_TORRENTS)
					{
						(void)IsolatedTorrentStorage (section.second);
						(void)ReadTunnelBoolean (section.second, TORRENTS_TUNNEL_RPC_AUTH, false);
						(void)ReadTunnelBoolean (section.second, TORRENTS_TUNNEL_DHT, true);
					}
					if (!ExpandTunnelFilter (section.second, list, inputs.remaining)) return false;
					if (!reload) continue;
					const auto filter = section.second.get_optional<std::string> (I2P_SERVER_TUNNEL_FILTER_DEFINITION);
					std::string error;
					if (filter && (filter->empty () || !FilterDefinition::Parse (*filter, error))) return false;
				}
			}
			snapshot.push_back (ManagedSections ());
			if (snapshot.back ().size () > remaining) return false;
		}
		catch (const std::exception &)
		{
			LogPrint (eLogError, "Clients: Cannot read or parse the full tunnel configuration within its limits");
			return false;
		}

		if (reload)
		{
			Sections desired;
			TunnelReloadReport report;
			try
			{
				for (const auto & file : snapshot)
					for (const auto & section : file)
					{
						const auto type
							= NormalizeTunnelSectionType (section.second.get<std::string> (I2P_TUNNELS_SECTION_TYPE));
						const auto name = MakeTunnelServiceName (
							section.second.get<std::string> (I2P_TUNNEL_NAME, ""), section.first, type, "");
						if (!IsValidTunnelServiceName (name) || desired.size () >= MAX_TUNNEL_CONFIG_SECTIONS) return false;
						if (type == I2P_TUNNELS_SECTION_TYPE_SOCKS || type == I2P_TUNNELS_SECTION_TYPE_SOCKSIRC)
						{
							i2p::proxy::SocksIpMapping mappings;
							if (!ReadTunnelSocksIpMappings (section.second, mappings)) return false;
						}
						const auto stamp = SectionDigest (section.second);
						if (!desired.emplace (name, stamp).second) return false;
						const auto current = m_ActiveSections.find (name);
						const auto action = current == m_ActiveSections.end () ? TunnelChange::Add
							: current->second.Matches (stamp) && !section.second.count ("sslca")
								&& !section.second.count ("listentls")
							? TunnelChange::Keep
							: TunnelChange::Replace;
						report.entries.emplace (name, action);
					}
				for (const auto & [name, stamp] : m_ActiveSections)
					if (!desired.contains (name))
					{
						if (m_TunnelTypes.at (name) == I2P_TUNNELS_SECTION_TYPE_TORRENTS) return false;
						report.entries.emplace (name, TunnelChange::Remove);
					}
			}
			catch (const std::exception &)
			{
				return false;
			}
			if (expected && reviewed != desired) return false;
			if (preview)
			{
				if (m_NextPreview == std::numeric_limits<int32_t>::max ()) return false;
				if (!m_NextPreview) m_NextPreview = static_cast<int32_t> (i2p::crypto::RandomBelow (1U << 30));
				report.ticket = ++m_NextPreview;
				report.preview = true;
				m_PreviewSections = std::move (desired);
			}
			{
				std::lock_guard lock (m_ReportMutex);
				m_Report = std::move (report);
			}
			if (preview) return true;
		}
		m_ServiceNames.Clear ();
		for (size_t i = 0; i < snapshot.size (); ++i)
			ApplyTunnelSections (snapshot[i], numClientTunnels, numServerTunnels, i + 1 == snapshot.size ());
		if (reload)
		{
			// A malformed rename must not retire the old service.
			if (!m_ApplyFailure) RemoveAbsentTunnels ();
			if (expected)
			{
				std::lock_guard lock (m_ReportMutex);
				m_Report.ticket = expected;
			}
			if (m_ApplyFailure) return false;
		}
		LogPrint (eLogInfo, "Clients: ", numClientTunnels, " I2P client tunnels created");
		LogPrint (eLogInfo, "Clients: ", numServerTunnels, " I2P server tunnels created");
		return true;
	}

	void ClientContext::ApplyTunnelSections (boost::property_tree::ptree & pt,
		int & numClientTunnels, int & numServerTunnels, bool managed)
	{
		TunnelDestinationCache<ClientDestination> destinations;
		auto needsPublication
			= [] (const std::shared_ptr<ClientDestination> & destination, const i2p::util::Mapping & options)
		{
			CheckStreamingProfile (options, destination);
			// A private server may share an explicitly unpublished identity.
			// Never turn that explicit choice into implicit publication.
			return !destination->IsPublic () && !destination->WasPublicationDisabled ()
				&& !options.Contains (I2CP_PARAM_DONT_PUBLISH_LEASESET);
		};
		auto publishIdentity
			= [&] (const std::shared_ptr<ClientDestination> & destination, const i2p::util::Mapping & options)
		{
			if (!needsPublication (destination, options)) return;
			if (m_Reloading) throw std::invalid_argument ("Private identity");
			destination->SetPublic (true);
		};
		for (auto & section : pt)
		{
			std::string name = section.first;
			TunnelChange outcome = TunnelChange::Failed;
			auto finish = i2p::modern::ScopeExit (
				[&]
				{
					if (outcome != TunnelChange::Keep && outcome != TunnelChange::Applied) m_ApplyFailure = true;
					if (!m_Reloading) return;
					std::lock_guard lock (m_ReportMutex);
					auto found = m_Report.entries.find (name);
					if (found != m_Report.entries.end ()) found->second = outcome;
				});
			try
			{
				std::string type
					= NormalizeTunnelSectionType (section.second.get<std::string> (I2P_TUNNELS_SECTION_TYPE));
				const auto configuredName = section.second.get<std::string> (I2P_TUNNEL_NAME, "");
				name = MakeTunnelServiceName (configuredName, section.first, type, "");
				if (!m_ServiceNames.Register (name))
				{
					LogPrint (eLogError, "Clients: Refusing duplicate or invalid service name");
					continue;
				}
				bool listenTLS = false;
				if (auto setting = section.second.get_optional<std::string> ("listentls"))
				{
					if ((type != I2P_TUNNELS_SECTION_TYPE_CLIENT && type != I2P_TUNNELS_SECTION_TYPE_IRCCLIENT)
						|| (*setting != "true" && *setting != "false"))
						throw std::invalid_argument ("Invalid listener TLS option");
					listenTLS = *setting == "true";
				}
				const auto digest = SectionDigest (section.second);
				auto current = m_ActiveSections.find (name);
				if (current != m_ActiveSections.end ())
				{
					if (managed != m_ManagedOwners.contains (name)) continue;
					if (current->second.Matches (digest) && !section.second.count ("sslca")
						&& !section.second.count ("listentls"))
					{
						outcome = TunnelChange::Keep;
						continue;
					}
					// Never migrate a registration across incompatible
					// registries or restart a transfer implicitly.
					if (m_TunnelTypes.at (name) != type || type == I2P_TUNNELS_SECTION_TYPE_TORRENTS) continue;
				}
				if (m_Reloading && type == I2P_TUNNELS_SECTION_TYPE_TORRENTS) continue;
				const bool enable = ConfiguredTunnelStart (section.second);
				auto configure = [&] (I2PService & service)
				{
					if (!managed) return;
					const auto & profile = m_Managed.at (name);
					if (!profile.extended) return;
					const auto local = service.GetLocalDestination ();
					const auto pool = local ? local->GetTunnelPool () : nullptr;
					// Never silently change a reused identity's
					// live pool during a fallible listener swap.
					if (!pool || pool->Review (*local).shape != profile.pool)
						throw std::invalid_argument ("Managed pool change requires restart");
					service.SetSessionLimit (profile.sessions);
					if (profile.idle) service.EnableIdleHandover ();
				};
				// Allocate the stamps before starting any replacement.
				const bool fresh = current == m_ActiveSections.end ();
				if (fresh)
				{
					if (managed) m_ManagedOwners.emplace (name, m_Managed.at (name).id);
					m_TunnelTypes.emplace (name, type);
					current = m_ActiveSections.emplace (name, ActiveSection { digest }).first;
				}
				auto publish = i2p::modern::ScopeExit (
					[&]
					{
						if (outcome != TunnelChange::Keep)
						{
							m_ServiceTickets.erase (name);
							m_Offline->Invalidate (name);
						}
						if (outcome == TunnelChange::Applied)
							current->second = ActiveSection { digest };
						else if (fresh)
						{
							m_TunnelTypes.erase (name);
							m_ManagedOwners.erase (name);
							m_ActiveSections.erase (current);
						}
						else if (outcome == TunnelChange::RecoveryFailed)
							current->second.needsRecovery = true;
					});
				const bool producer = type == I2P_TUNNELS_SECTION_TYPE_STREAMR_SERVER;
				if (producer || type == I2P_TUNNELS_SECTION_TYPE_STREAMR_CLIENT)
				{
					const auto address = section.second.get<std::string> ("address", "127.0.0.1");
					const auto port = section.second.get<uint16_t> ("port");
					const auto source = section.second.get<uint16_t> ("sourceport", 0);
					const auto servicePort = section.second.get<uint16_t> (producer ? "inport" : "destinationport", 0);
					const auto keys = section.second.get<std::string> ("keys", "transient");
					StreamrTunnel::Endpoint endpoint (boost::asio::ip::make_address (address), port);
					if (!endpoint.address ().is_loopback () || !port || (producer && (!source || source == port))
						|| keys.empty () || keys == "shareddest" || (!producer && !UsesTransientTunnelKeys (keys)))
						throw std::invalid_argument ("Invalid Streamr endpoint or identity policy");

					std::optional<i2p::data::IdentHash> remote;
					if (!producer)
					{
						const auto target = section.second.get<std::string> ("destination");
						const auto resolved = m_AddressBook.GetTunnelAddress (target);
						if (!resolved || !resolved->IsIdentHash ())
							throw std::invalid_argument ("Streamr requires an unblinded I2P destination");
						remote = resolved->identHash;
					}
					i2p::util::Mapping options;
					ReadI2CPOptions (section, producer, options);
					i2p::data::PrivateKeys identity;
					if (!LoadPrivateKeys (identity, keys, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
							i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD))
						continue;
					std::shared_ptr<StreamrTunnel> previous;
					{
						std::lock_guard lock (m_ForwardsMutex);
						auto entry = m_StreamrTunnels.find (name);
						if (entry != m_StreamrTunnels.end ()) previous = entry->second;
					}
					auto local = FindLocalDestination (identity.GetPublic ()->GetIdentHash ());
					if (local && (!previous || previous->GetLocalDestination () != local))
						throw std::invalid_argument ("Streamr requires an exclusive identity");
					if (!local) local = CreateNewLocalDestination (identity, true, &options);
					CheckStreamingProfile (options, local);
					// Never relax exclusive registration for a live
					// persistent Streamr destination during replacement.
					if (previous && previous->GetLocalDestination () == local) continue;
					auto stream = std::make_shared<StreamrTunnel> (local, name, endpoint, source, servicePort, remote);
					configure (*stream);
					outcome = InstallTunnel (m_StreamrTunnels, m_ForwardsMutex, name, stream, enable);
					if (outcome == TunnelChange::Applied) WatchOffline (name, keys, stream);
					if (!m_Reloading && outcome != TunnelChange::Applied)
						throw std::runtime_error ("Failed to register configured tunnel");
					if (enable && outcome == TunnelChange::Applied)
					{
						if (producer)
							++numServerTunnels;
						else
							++numClientTunnels;
					}
					continue;
				}
				const bool ircClient = type == I2P_TUNNELS_SECTION_TYPE_IRCCLIENT;
				const bool socksIRC = type == I2P_TUNNELS_SECTION_TYPE_SOCKSIRC;
				const bool connectOnly = type == I2P_TUNNELS_SECTION_TYPE_CONNECT;
				if (ircClient || socksIRC || type == I2P_TUNNELS_SECTION_TYPE_CLIENT
					|| type == I2P_TUNNELS_SECTION_TYPE_SOCKS || connectOnly
					|| type == I2P_TUNNELS_SECTION_TYPE_WEBSOCKS || type == I2P_TUNNELS_SECTION_TYPE_HTTPPROXY
					|| type == I2P_TUNNELS_SECTION_TYPE_UDPCLIENT)
				{
					// mandatory params
					std::string dest;
					if (ircClient || type == I2P_TUNNELS_SECTION_TYPE_CLIENT
						|| type == I2P_TUNNELS_SECTION_TYPE_UDPCLIENT)
						dest = section.second.get<std::string> (I2P_CLIENT_TUNNEL_DESTINATION);
					uint16_t port = section.second.get<uint16_t> (I2P_CLIENT_TUNNEL_PORT);
					// optional params
					bool matchTunnels = section.second.get (I2P_CLIENT_TUNNEL_MATCH_TUNNELS, false);
					std::string keys = section.second.get<std::string> (I2P_CLIENT_TUNNEL_KEYS, "transient");
					std::string address = section.second.get<std::string> (I2P_CLIENT_TUNNEL_ADDRESS, "127.0.0.1");
					uint16_t destinationPort = section.second.get<uint16_t> (I2P_CLIENT_TUNNEL_DESTINATION_PORT, 0);

					i2p::data::SigningKeyType sigType = section.second.get (
						I2P_CLIENT_TUNNEL_SIGNATURE_TYPE, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
					if (sigType > i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
						sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
					i2p::data::CryptoKeyType cryptoType
						= section.second.get (I2P_CLIENT_TUNNEL_CRYPTO_TYPE, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL);
					// I2CP
					i2p::util::Mapping options;
					ReadI2CPOptions (section, false, options);

					// Set I2CP name if not set
					if (!options.Contains (I2CP_PARAM_OUTBOUND_NICKNAME))
						options.Insert (I2CP_PARAM_OUTBOUND_NICKNAME, name);

					std::shared_ptr<ClientDestination> localDestination = nullptr;
					if (keys == "shareddest")
						localDestination = GetSharedLocalDestination ();
					else if (keys.length () > 0)
					{
						localDestination = destinations.Find (keys);
						if (!localDestination)
						{
							i2p::data::PrivateKeys k;
							if (!LoadPrivateKeys (k, keys, sigType, cryptoType)) continue;
							{
								localDestination = FindLocalDestination (k.GetPublic ()->GetIdentHash ());
								if (!localDestination)
								{
									if (matchTunnels)
										localDestination = CreateNewMatchedTunnelDestination (k, dest, &options);
									else
										localDestination = CreateNewLocalDestination (
											k, type == I2P_TUNNELS_SECTION_TYPE_UDPCLIENT, &options);
									destinations.Remember (keys, localDestination);
								}
								else
								{
									// A failed replacement must not change
									// another service's shared destination.
									CheckStreamingProfile (options, localDestination);
									if (!m_Reloading && !localDestination->Reconfigure (options))
										throw std::invalid_argument ("Shared destination refused tunnel options");
									destinations.Remember (keys, localDestination);
								}
							}
						}
					}

					CheckStreamingProfile (options, localDestination);
					const bool delayOpen = ReadTunnelDelayOpen (section.second);
					if (delayOpen && type != I2P_TUNNELS_SECTION_TYPE_CLIENT
						&& type != I2P_TUNNELS_SECTION_TYPE_IRCCLIENT)
						throw std::invalid_argument ("delayOpen is not supported for this tunnel type");
					if (type == I2P_TUNNELS_SECTION_TYPE_UDPCLIENT)
					{
						// udp client; the endpoint must be an IP literal, not a hostname
						boost::asio::ip::udp::endpoint end (boost::asio::ip::make_address (address), port);
						if (!localDestination) localDestination = GetSharedLocalDestination ();

						bool gzip = section.second.get (I2P_CLIENT_TUNNEL_GZIP, true);
						const int configuredVersion
							= section.second.get (UDP_CLIENT_TUNNEL_DATAGRAM_VERSION, (int)i2p::datagram::eDatagramV3);
						auto datagramVersion = i2p::datagram::ParseDatagramVersion (configuredVersion);
						if (!datagramVersion)
						{
							LogPrint (eLogError, "Clients: Invalid UDP datagram version in section ", name);
							continue;
						}
						auto clientTunnel = std::make_shared<I2PUDPClientTunnel> (
							name, dest, end, localDestination, destinationPort, gzip, *datagramVersion);
						clientTunnel->SetMaxWindow (GetUDPTunnelMaxWindow (section.second));

						uint32_t keepAlive = section.second.get<uint32_t> (I2P_CLIENT_TUNNEL_KEEP_ALIVE_INTERVAL, 0);
						if (keepAlive)
						{
							clientTunnel->SetKeepAliveInterval (keepAlive);
							LogPrint (eLogInfo, "Clients: UDP Client tunnel keep alive interval set to ", keepAlive);
						}

						outcome = InstallTunnel (m_ClientForwards, m_ForwardsMutex, end, clientTunnel, enable);
						if (outcome == TunnelChange::Applied) WatchOffline (name, keys, clientTunnel);
						if (!m_Reloading && outcome != TunnelChange::Applied)
							throw std::runtime_error ("Failed to register configured tunnel");
						if (enable && outcome == TunnelChange::Applied) ++numClientTunnels;
					}
					else
					{
						boost::asio::ip::tcp::endpoint clientEndpoint;
						std::shared_ptr<I2PService> clientTunnel;
						if (socksIRC || type == I2P_TUNNELS_SECTION_TYPE_SOCKS)
						{
							// socks proxy
							std::string outproxy = section.second.get ("outproxy", "");
							if (socksIRC && !outproxy.empty ())
							{
								LogPrint (eLogError, "Clients: SOCKS IRC does not allow an outproxy");
								continue;
							}
							i2p::proxy::SocksIpMapping ipMappings;
							if (!ReadTunnelSocksIpMappings (section.second, ipMappings))
							{
								LogPrint (eLogError, "Clients: invalid SOCKS ipmapping entry in tunnel ", name);
								continue;
							}
							auto tun = std::make_shared<i2p::proxy::SOCKSProxy> (name, address, port,
								!outproxy.empty (), outproxy, destinationPort, localDestination,
								section.second.get ("outproxytype", "auto"), i2p::proxy::ProxyAuthScope::Section);
							tun->SetIpMappings (ipMappings);
							if (socksIRC) tun->EnableIRCFilter ();
							using Path = boost::property_tree::ptree::path_type;
							auto literal = [&section] (const char * key) -> std::optional<std::string>
							{
								auto value = section.second.get_optional<std::string> (Path (key, '/'));
								return value ? std::optional<std::string> (*value) : std::nullopt;
							};
							bool authEnabled = false;
							if (auto value = literal ("auth.enabled"))
							{
								const auto setting = ToLowerCopy (*value);
								if (setting == "true" || setting == "1")
									authEnabled = true;
								else if (setting != "false" && setting != "0")
									throw std::invalid_argument ("Invalid SOCKS auth.enabled");
							}
							if (authEnabled)
							{
								if (auto authType = literal ("auth.type");
									authType && ToLowerCopy (*authType) != "basic")
									throw std::invalid_argument ("Unsupported SOCKS auth.type");
								tun->SetAuth (
									literal ("auth.username").value_or (""), literal ("auth.password").value_or (""));
							}
							clientTunnel = tun;
							clientEndpoint = tun->GetLocalEndpoint ();
						}
						else if (connectOnly || type == I2P_TUNNELS_SECTION_TYPE_HTTPPROXY)
						{
							// http proxy
							std::string outproxy = section.second.get ("outproxy", "");
							bool addresshelper = section.second.get ("addresshelper", true);
							bool senduseragent = section.second.get ("senduseragent", false);
							auto group = [&section] (const char * nameKey) -> std::optional<std::string>
							{
								if (auto value = section.second.get_optional<std::string> (nameKey)) return *value;
								return std::nullopt;
							};
							auto tun = std::make_shared<i2p::proxy::HTTPProxy> (name, address, port, outproxy,
								addresshelper, senduseragent, localDestination,
								section.second.get<bool> ("outproxyaffinity", false), group ("httpoutproxy"),
								group ("connectoutproxy"), i2p::proxy::ProxyAuthScope::Section);
							if (connectOnly)
								tun->SetConnectOnly ();
							else if (section.second.get<bool> ("browserreuse", false))
								tun->EnableBrowserReuse ();
							using Path = boost::property_tree::ptree::path_type;
							auto literal = [&section] (const char * key) -> std::optional<std::string>
							{
								auto value = section.second.get_optional<std::string> (Path (key, '/'));
								return value ? std::optional<std::string> (*value) : std::nullopt;
							};
							bool authEnabled = false;
							if (auto value = literal ("auth.enabled"))
							{
								const auto setting = ToLowerCopy (*value);
								if (setting == "true" || setting == "1")
									authEnabled = true;
								else if (setting != "false" && setting != "0")
									throw std::invalid_argument ("Invalid HTTP proxy auth.enabled");
							}
							if (authEnabled)
							{
								const auto authType = ToLowerCopy (literal ("auth.type").value_or ("basic"));
								tun->SetAuthRealm (
									literal ("auth.realm").value_or (std::string (i2p::proxy::HTTP_PROXY_AUTH_REALM)));
								if (authType == "digest")
								{
									tun->SetDigestAuth (literal ("auth.username").value_or (""),
										literal ("auth.password").value_or (""));
								}
								else if (authType == "basic")
								{
									tun->SetBasicAuth (literal ("auth.username").value_or (""),
										literal ("auth.password").value_or (""));
								}
								else
									throw std::invalid_argument ("Unsupported HTTP proxy auth.type");
								if (auto delay = literal ("auth.failuredelay"))
								{
									std::uint32_t milliseconds = 0;
									const auto parsed = std::from_chars (
										delay->data (), delay->data () + delay->size (), milliseconds);
									if (parsed.ec != std::errc () || parsed.ptr != delay->data () + delay->size ()
										|| milliseconds > i2p::proxy::HTTP_PROXY_AUTH_MAX_FAILURE_DELAY_MS)
										throw std::invalid_argument ("Invalid HTTP proxy auth.failuredelay");
									tun->SetAuthFailureDelay (milliseconds);
								}
							}
							if (section.second.get<bool> ("httpgzip", false)) tun->SetHTTPCompression (true);
							clientTunnel = tun;
							clientEndpoint = tun->GetLocalEndpoint ();
						}
						else if (type == I2P_TUNNELS_SECTION_TYPE_WEBSOCKS)
						{
							LogPrint (eLogWarning, "Clients: I2P Client tunnel websocks is deprecated, not starting ",
								name, " tunnel");
							continue;
						}
						else
						{
							// tcp client
							auto tun = std::make_shared<I2PClientTunnel> (
								name, dest, address, port, localDestination, destinationPort);
							tun->SetDelayOpen (delayOpen);
							if (listenTLS) tun->SetListenerTLS (TunnelListenerTLS::Load ());
							if (ircClient) tun->EnableIRCFilter ();
							clientTunnel = tun;
							clientEndpoint = tun->GetLocalEndpoint ();

							uint32_t keepAlive
								= section.second.get<uint32_t> (I2P_CLIENT_TUNNEL_KEEP_ALIVE_INTERVAL, 0);
							if (keepAlive)
							{
								tun->SetKeepAliveInterval (keepAlive);
								LogPrint (
									eLogInfo, "Clients: I2P Client tunnel keep alive interval set to ", keepAlive);
							}
						}

						uint32_t timeout = section.second.get<uint32_t> (I2P_CLIENT_TUNNEL_CONNECT_TIMEOUT, 0);
						if (timeout)
						{
							clientTunnel->SetConnectTimeout (timeout);
							LogPrint (eLogInfo, "Clients: I2P Client tunnel connect timeout set to ", timeout);
						}
						clientTunnel->SetReduceIdleTime (section.second.get<uint64_t> (
							boost::property_tree::ptree::path_type (I2P_CLIENT_TUNNEL_REDUCE_IDLE_TIME, '/'), 0));
						const auto closeIdleTime = section.second.get<uint64_t> (
							boost::property_tree::ptree::path_type (I2P_CLIENT_TUNNEL_CLOSE_IDLE_TIME, '/'), 0);
						if (closeIdleTime)
						{
							clientTunnel->SetCloseIdleTime (closeIdleTime);
							clientTunnel->SetNewDestOnResume (section.second.get (
								boost::property_tree::ptree::path_type (I2P_CLIENT_TUNNEL_NEW_DEST_ON_RESUME, '/'),
								false));
						}

						configure (*clientTunnel);
						outcome = InstallTunnel (m_ClientTunnels, m_ProxyMutex, clientEndpoint, clientTunnel, enable);
						if (outcome == TunnelChange::Applied) WatchOffline (name, keys, clientTunnel);
						if (!m_Reloading && outcome != TunnelChange::Applied)
							throw std::runtime_error ("Failed to register configured tunnel");
						if (enable && outcome == TunnelChange::Applied) ++numClientTunnels;
					}
				}

				else if (type == I2P_TUNNELS_SECTION_TYPE_SERVER || type == I2P_TUNNELS_SECTION_TYPE_HTTP
					|| type == I2P_TUNNELS_SECTION_TYPE_BIDIR || type == I2P_TUNNELS_SECTION_TYPE_IRC
					|| type == I2P_TUNNELS_SECTION_TYPE_UDPSERVER)
				{
					// mandatory params
					std::string host = section.second.get<std::string> (I2P_SERVER_TUNNEL_HOST);
					uint16_t port = section.second.get<uint16_t> (I2P_SERVER_TUNNEL_PORT);
					std::string keys = section.second.get<std::string> (I2P_SERVER_TUNNEL_KEYS);
					const bool paired = type == I2P_TUNNELS_SECTION_TYPE_BIDIR;
					uint16_t proxyPort = 0;
					if (paired
						&& (!section.second.get<bool> ("shareidentity", false) || keys.empty () || keys == "shareddest"
							|| !port || !ParseLocalPort (section.second.get<std::string> ("proxyport", ""), proxyPort)
							|| !proxyPort || proxyPort == port))
						throw std::invalid_argument ("Invalid paired proxy port or identity consent");
					// optional params
					uint16_t inPort = section.second.get<uint16_t> (I2P_SERVER_TUNNEL_INPORT, port);
					std::string accessList = section.second.get<std::string> (I2P_SERVER_TUNNEL_ACCESS_LIST, "");
					if (accessList == "")
						accessList = section.second.get<std::string> (I2P_SERVER_TUNNEL_WHITE_LIST, "");
					bool gzip = section.second.get (I2P_SERVER_TUNNEL_GZIP, false);
					i2p::data::SigningKeyType sigType = section.second.get (
						I2P_SERVER_TUNNEL_SIGNATURE_TYPE, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
					if (sigType > i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
						sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
					i2p::data::CryptoKeyType cryptoType
						= section.second.get (I2P_CLIENT_TUNNEL_CRYPTO_TYPE, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL);

					std::string address = section.second.get<std::string> (I2P_SERVER_TUNNEL_ADDRESS, "");
					bool isUniqueLocal
						= section.second.get (I2P_SERVER_TUNNEL_ENABLE_UNIQUE_LOCAL, (host == "::1") ? false : true);
					// A malformed TLS switch must never select plaintext.
					const auto tlsOption = section.second.get_optional<bool> (I2P_SERVER_TUNNEL_SSL);
					const bool ssl = tlsOption && *tlsOption;
					const auto caFile = section.second.get_optional<std::string> ("sslca");
					if ((!tlsOption && section.second.count (I2P_SERVER_TUNNEL_SSL))
						|| (caFile && (!ssl || caFile->empty ()))
						|| (ssl && type == I2P_TUNNELS_SECTION_TYPE_UDPSERVER))
					{
						LogPrint (eLogError, "Clients: Invalid server tunnel TLS options");
						continue;
					}
					// I2CP
					i2p::util::Mapping options;
					ReadI2CPOptions (section, true, options);

					// Set I2CP name if not set
					if (!options.Contains (I2CP_PARAM_INBOUND_NICKNAME))
						options.Insert (I2CP_PARAM_INBOUND_NICKNAME, name);

					std::shared_ptr<ClientDestination> localDestination = nullptr;
					if (keys == "shareddest")
						localDestination = GetSharedLocalDestination ();
					else
					{
						localDestination = destinations.Find (keys);
						if (localDestination)
						{
							publishIdentity (localDestination, options);
						}
						else
						{
							i2p::data::PrivateKeys k;
							if (!LoadPrivateKeys (k, keys, sigType, cryptoType)) continue;
							localDestination = FindLocalDestination (k.GetPublic ()->GetIdentHash ());
							if (!localDestination)
							{
								localDestination = CreateNewLocalDestination (k, true, &options);
								destinations.Remember (keys, localDestination);
							}
							else
								publishIdentity (localDestination, options);
						}
					}
					CheckStreamingProfile (options, localDestination);
					if (type == I2P_TUNNELS_SECTION_TYPE_UDPSERVER)
					{
						// udp server tunnel; the endpoint must be an IP literal, not a hostname
						boost::asio::ip::udp::endpoint endpoint (boost::asio::ip::make_address (host), port);
						if (address.empty ())
						{
							if (!endpoint.address ().is_unspecified () && endpoint.address ().is_v6 ())
								address = "::1";
							else
								address = "127.0.0.1";
						}
						auto localAddress = boost::asio::ip::make_address (address);
						auto serverTunnel = std::make_shared<I2PUDPServerTunnel> (
							name, localDestination, localAddress, endpoint, inPort, gzip);
						serverTunnel->SetMaxWindow (GetUDPTunnelMaxWindow (section.second));
						if (!isUniqueLocal)
						{
							LogPrint (eLogInfo, "Clients: Disabling loopback address mapping");
							serverTunnel->SetUniqueLocal (isUniqueLocal);
						}
						outcome = InstallTunnel (m_ServerForwards, m_ForwardsMutex,
							{ localDestination->GetIdentHash (), inPort }, serverTunnel, enable);
						if (outcome == TunnelChange::Applied) WatchOffline (name, keys, serverTunnel);
						if (!m_Reloading && outcome != TunnelChange::Applied)
							throw std::runtime_error ("Failed to register configured tunnel");
						if (enable && outcome == TunnelChange::Applied) ++numServerTunnels;
						continue;
					}

					std::shared_ptr<I2PServerTunnel> serverTunnel;
					if (paired || type == I2P_TUNNELS_SECTION_TYPE_HTTP)
					{
						std::string hostOverride
							= section.second.get<std::string> (I2P_SERVER_TUNNEL_HOST_OVERRIDE, "");
						bool i2pheaders = section.second.get (I2P_SERVER_TUNNEL_I2P_HEADERS, true);
						const bool keepAlive = section.second.get (
							boost::property_tree::ptree::path_type (I2P_SERVER_TUNNEL_KEEPALIVE, '/'), true);
						serverTunnel = std::make_shared<I2PServerTunnelHTTP> (name, host, port, localDestination,
							hostOverride, inPort, gzip, i2pheaders, proxyPort, keepAlive);
					}
					else if (type == I2P_TUNNELS_SECTION_TYPE_IRC)
					{
						IRCServerOptions ircOptions = ReadIRCServerOptions (section.second);
						serverTunnel = std::make_shared<I2PServerTunnelIRC> (
							name, host, port, localDestination, std::move (ircOptions), inPort, gzip);
					}
					else // regular server tunnel by default
						serverTunnel
							= std::make_shared<I2PServerTunnel> (name, host, port, localDestination, inPort, gzip);

					if (!address.empty ()) serverTunnel->SetLocalAddress (address);
					if (!isUniqueLocal)
					{
						LogPrint (eLogInfo, "Clients: Disabling loopback address mapping");
						serverTunnel->SetUniqueLocal (isUniqueLocal);
					}
					if (ssl) serverTunnel->EnableBackendTLS (caFile ? *caFile : std::string { });
					serverTunnel->SetDefaultAcceptor (
						section.second.get<bool> (I2P_SERVER_TUNNEL_DEFAULT_ACCEPTOR, false));
					if (double delayOpen = section.second.get<double> (I2P_SERVER_TUNNEL_DELAY_OPEN, 0.0);
						delayOpen > 0)
						LogPrint (eLogWarning, "Clients: delayOpen is not supported and is ignored for ", name);

					// targetForPort.&lt;port&gt;=host:port (bounded, Java compatible)
					const auto targetForPortPrefix = ToLowerCopy (I2P_SERVER_TUNNEL_TARGET_FOR_PORT);
					I2PServerTunnelTargetMap targets;
					bool invalidTarget = false;
					for (const auto & property : section.second)
					{
						if (!property.second.empty ()) continue; // not a leaf value
						const auto lower = ToLowerCopy (property.first);
						if (!lower.starts_with (targetForPortPrefix)) continue;
						uint16_t localPort = 0;
						std::string error;
						if (!ParseLocalPort (lower.substr (targetForPortPrefix.size ()), localPort)
							|| !targets.AddSpec (localPort, property.second.get_value<std::string> (), error))
						{
							std::string reason = error.empty () ? std::string ("invalid port") : error;
							LogPrint (eLogError, "Clients: invalid targetForPort entry for server tunnel ", name, ": ",
								reason);
							invalidTarget = true;
						}
					}
					// Never verify a default endpoint in place of a bad mapping.
					if ((ssl || paired || m_Reloading) && invalidTarget) continue;
					serverTunnel->SetTargets (targets);

					std::string filterDefinition
						= section.second.get<std::string> (I2P_SERVER_TUNNEL_FILTER_DEFINITION, "");
					std::string limitAction = section.second.get<std::string> (I2P_SERVER_TUNNEL_LIMIT_ACTION, "");
					if (section.second.count (I2P_SERVER_TUNNEL_FILTER_DEFINITION))
					{
						std::string error;
						auto definition
							= filterDefinition.empty () ? nullptr : FilterDefinition::Parse (filterDefinition, error);
						if (!definition)
						{
							// An invalid definition must not fall back to an
							// open tunnel; the section is skipped with a
							// non-secret description.
							LogPrint (eLogError, "Clients: invalid filterDefinition for server tunnel ", name, ": ",
								error, "; the tunnel is not started");
							continue;
						}
						serverTunnel->SetAccessFilter (definition, limitAction);
					}
					else
					{
						if (!accessList.empty ())
						{
							// Every entry is validated: a zero hash used to be
							// installed for an invalid value and then matched
							// nothing, silently dropping every peer. The list is
							// upgraded to an explicit filter so a denied peer is
							// refused before the SYNACK instead of after it, and a
							// value whose every entry is invalid denies every peer
							// rather than disabling the whitelist.
							size_t invalid = 0;
							auto definition = ParseLegacyAccessList (accessList, invalid);
							if (invalid)
								LogPrint (eLogWarning, "Clients: ", invalid, " accesslist entries of ", name,
									" are invalid and were skipped");
							serverTunnel->SetAccessFilter (definition, limitAction);
						}
						else
							serverTunnel->SetLimitAction (limitAction);
					}

					if (paired || type == I2P_TUNNELS_SECTION_TYPE_HTTP)
					{
						auto httpTunnel = std::static_pointer_cast<I2PServerTunnelHTTP> (serverTunnel);
						httpTunnel->SetHTTPCompression (section.second.get<bool> ("httpgzip", false));

						const auto spoofedHostPrefix = ToLowerCopy (I2P_SERVER_TUNNEL_SPOOFED_HOST);
						for (const auto & property : section.second)
						{
							if (!property.second.empty ()) continue;
							const auto lower = ToLowerCopy (property.first);
							if (!lower.starts_with (spoofedHostPrefix)) continue;
							uint16_t localPort = 0;
							std::string error;
							if (!ParseLocalPort (lower.substr (spoofedHostPrefix.size ()), localPort)
								|| !httpTunnel->SetSpoofedHost (
									localPort, property.second.get_value<std::string> (), error))
							{
								std::string reason = error.empty () ? std::string ("invalid port") : error;
								LogPrint (eLogError, "Clients: invalid spoofedHost entry for server tunnel ", name,
									": ", reason);
							}
						}

						httpTunnel->SetRejectInproxy (
							section.second.get<bool> (I2P_SERVER_TUNNEL_REJECT_INPROXY, false));
						httpTunnel->SetRejectReferer (
							section.second.get<bool> (I2P_SERVER_TUNNEL_REJECT_REFERER, false));
						const std::string rejectUserAgents
							= section.second.get<std::string> (I2P_SERVER_TUNNEL_REJECT_USER_AGENTS, "");
						const std::string rejectUserAgentList
							= section.second.get<std::string> (I2P_SERVER_TUNNEL_USER_AGENT_REJECT_LIST, "");
						// Java defines rejectUserAgents as a boolean and
						// userAgentRejectList as the pattern list. Accept
						// the previous native list-only form when the value
						// is neither boolean token.
						const std::string rejectSetting = ToLowerCopy (rejectUserAgents);
						std::string rejectPatterns;
						bool rejectEnabled = false;
						if (rejectSetting == "true" || rejectSetting == "false")
						{
							rejectEnabled = rejectSetting == "true";
							rejectPatterns = rejectUserAgentList;
						}
						else if (!rejectUserAgents.empty ())
						{
							rejectEnabled = true;
							rejectPatterns = rejectUserAgentList.empty () ? rejectUserAgents : rejectUserAgentList;
						}
						if (rejectEnabled && !rejectPatterns.empty ())
						{
							std::string error;
							if (!httpTunnel->SetRejectUserAgents (rejectPatterns, error))
								LogPrint (eLogError, "Clients: invalid rejectUserAgents for server tunnel ", name, ": ",
									error);
						}
						auto limit = [&section] (const char * optionName, int fallback)
						{
							if (!section.second.count (optionName)) return fallback;
							return section.second.get<int> (optionName);
						};
						const bool postConfigured = section.second.count ("maxPosts")
							|| section.second.count ("maxTotalPosts")
							|| section.second.count (I2P_SERVER_TUNNEL_POST_MAX);
						if (postConfigured)
							httpTunnel->SetPostPolicy (
								limit ("maxTotalPosts",
									limit (I2P_SERVER_TUNNEL_POST_MAX, I2P_SERVER_TUNNEL_DEFAULT_POST_MAX)),
								limit ("maxPosts", 0),
								limit ("postCheckTime", static_cast<int> (I2P_SERVER_TUNNEL_POST_WINDOW)),
								limit ("postBanTime", static_cast<int> (I2P_SERVER_TUNNEL_DEFAULT_POST_BAN)),
								limit (
									"postTotalBanTime", static_cast<int> (I2P_SERVER_TUNNEL_DEFAULT_POST_TOTAL_BAN)));
					}
					configure (*serverTunnel);
					outcome = InstallTunnel (m_ServerTunnels, m_ProxyMutex,
						{ localDestination->GetIdentHash (), inPort }, serverTunnel, enable);
					if (outcome == TunnelChange::Applied) WatchOffline (name, keys, serverTunnel);
					if (!m_Reloading && outcome != TunnelChange::Applied)
						throw std::runtime_error ("Failed to register configured tunnel");
					if (enable && outcome == TunnelChange::Applied) ++numServerTunnels;
				}
				else if (type == I2P_TUNNELS_SECTION_TYPE_TORRENTS)
				{
#ifndef NO_TORRENTS
					const bool isolated = IsolatedTorrentStorage (section.second);
					const bool auth = ReadTunnelBoolean (section.second, TORRENTS_TUNNEL_RPC_AUTH, false);
					// mandatory params
					std::string torrentsDir = section.second.get<std::string> (TORRENTS_TUNNEL_TORRENTS_DIR);
					auto limits
						= i2p::torrents::TransferLimits::Parse (section.second.get<std::string> ("downloadkib", "0"),
							section.second.get<std::string> ("uploadkib", "0"),
							section.second.get<std::string> ("uploadslots", "20"),
							section.second.get<std::string> ("maxfilespertorrent",
								std::to_string (i2p::torrents::DEFAULT_MAX_NUM_TORRENT_FILES)));
					auto layeredLimits = i2p::torrents::LayeredTransferLimits::Parse (
						section.second.get<std::string> ("torrentdownloadkib", "0"),
						section.second.get<std::string> ("torrentuploadkib", "0"),
						section.second.get<std::string> ("peerdownloadkib", "0"),
						section.second.get<std::string> ("peeruploadkib", "0"));
					if (!limits || !layeredLimits)
					{
						LogPrint (eLogError, "Clients: Invalid torrent transfer limits");
						continue;
					}
					const auto trackerPolicy
						= i2p::torrents::ParseTrackerPolicy (section.second.get<std::string> ("trackerpolicy", "flat"));
					const auto openTrackers
						= i2p::torrents::ParseOpenTrackers (section.second.get<std::string> ("opentrackers", "false"));
					if (!trackerPolicy || !openTrackers)
					{
						LogPrint (eLogError, "Clients: Invalid torrents tracker policy");
						continue;
					}
					if (!enable)
					{
						// A never-started engine has no isolated DHT writer.
						// Keep it out of RPC, control and engine teardown.
						auto row = std::make_shared<TunnelServiceInfo> ();
						row->name = name;
						row->kind = type;
						std::lock_guard lock (m_TorrentsTunnelsMutex);
						m_DisabledTorrents.push_back (std::move (row));
						outcome = TunnelChange::Applied;
						continue;
					}
					limits->explicitSlots = section.second.count ("uploadslots") != 0;
					// optional params

					std::string keys = section.second.get<std::string> (TORRENTS_TUNNEL_KEYS, "transient");
					std::string trackers = section.second.get<std::string> (TORRENTS_TUNNEL_TRACKERS, "");
					i2p::data::SigningKeyType sigType = section.second.get (
						TORRENTS_TUNNEL_SIGNATURE_TYPE, i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519);
					if (sigType > i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
						sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
					const bool dht = ReadTunnelBoolean (section.second, TORRENTS_TUNNEL_DHT, true);
					std::string dhtFileName = section.second.get<std::string> (TORRENTS_TUNNEL_DHT_FILE, "");
					const bool transient = ConfigureTorrentIdentity (keys, dhtFileName);

					// I2CP
					i2p::util::Mapping options;
					ReadI2CPOptions (section, true, options);

					// Set I2CP name if not set
					if (!options.Contains (I2CP_PARAM_INBOUND_NICKNAME))
						options.Insert (I2CP_PARAM_INBOUND_NICKNAME, name);

					auto localDestination = destinations.Find (keys);
					std::shared_ptr<ClientDestination> candidate;
					bool promote = false;
					// Release only an unused destination created by this attempt.
					// The engine drops its service reference before this guard runs.
					auto retire = i2p::modern::ScopeExit (
						[&]
						{
							if (!candidate) return;
							try
							{
								{
									std::lock_guard creation (m_DestinationCreationMutex);
									std::lock_guard registry (m_DestinationsMutex);
									const auto found = m_Destinations.find (candidate->GetIdentHash ());
									if (found == m_Destinations.end () || found->second != candidate
										|| candidate->GetRefCounter () != 0)
										return;
									RevokePoolLocked (found->first);
									m_Destinations.erase (found);
								}
								candidate->Stop ();
							}
							catch (...)
							{
								LogPrint (eLogError, "Clients: Cannot retire a failed torrent destination");
							}
						});
					if (!localDestination)
					{
						i2p::data::PrivateKeys k;
						if (!LoadPrivateKeys (k, keys, sigType, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL)) continue;
						localDestination = FindLocalDestination (k.GetPublic ()->GetIdentHash ());
						if (!localDestination)
						{
							// Prepare persistent key material under the requested policy.
							// Delay public advertisement until storage activation succeeds.
							candidate = std::make_shared<RunnableClientDestination> (k, true, &options);
							promote = candidate->IsPublic ();
							candidate->SetPublic (false);
							localDestination = AddLocalDestination (candidate, &options, &k);
							if (localDestination != candidate) candidate.reset ();
						}
					}
					// A null owner would make I2PService acquire an unrelated identity.
					if (!localDestination) throw std::runtime_error ("Missing torrent destination");
					if (!candidate) promote = needsPublication (localDestination, options);
					auto torrentsTunnel = std::make_shared<i2p::torrents::TorrentsTunnel> (name, localDestination,
						torrentsDir, trackers, dht, dhtFileName, isolated,
						*limits, transient, *layeredLimits, *trackerPolicy, *openTrackers);
					// Reserve the immutable key. Snapshots skip the empty
					// slot until activation and RPC setup have returned.
					const auto torrentIdentity = localDestination->GetIdentHash ();
					bool inserted = false;
					{
						std::lock_guard<std::mutex> l (m_TorrentsTunnelsMutex);
						inserted = m_TorrentsTunnels.try_emplace (torrentIdentity).second;
					}
					if (inserted)
					{
						auto rollback = i2p::modern::ScopeExit (
							[&]
							{
								{
									std::lock_guard lock (m_TorrentsTunnelsMutex);
									m_TorrentsTunnels.erase (torrentIdentity);
								}
								if (!torrentsTunnel->IsRunning ()) return;
								try
								{
									torrentsTunnel->Stop ();
								}
								catch (...)
								{
									LogPrint (eLogError, "Clients: Failed to retire a partial torrent startup");
								}
							});
						torrentsTunnel->Start ();
						if (!torrentsTunnel->IsRunning ()) continue;
						auto server = PrepareTorrentsRPCServer (section.second, torrentsTunnel, auth);
						{
							std::lock_guard lock (m_TorrentsTunnelsMutex);
							if (server) m_TorrentsRPCServers.try_emplace (server->GetEndpoint ().port (), server);
							m_TorrentsTunnels.at (torrentIdentity) = torrentsTunnel;
						}
						rollback.dismiss ();
						retire.dismiss ();
						outcome = TunnelChange::Applied;
						if (promote)
						{
							localDestination->SetPublic (true);
							// A LeaseSet built during activation was private.
							localDestination->SetLeaseSetUpdated (true);
						}
						destinations.Remember (keys, localDestination);
						WatchOffline (name, keys, torrentsTunnel);
					}
					else
						LogPrint (eLogError, "Clients: Refusing duplicate torrent identity");
#else
					LogPrint (eLogError, "Clients: Torrents tunnels are not supported. Compile without NO_TORRENTS");
#endif
				}
				else
					LogPrint (eLogError, "Clients: Unknown tunnel section type");
			}
			catch (const std::exception &)
			{
				LogPrint (eLogCritical, "Clients: Tunnel configuration or activation failed");
				if (!m_Reloading) ThrowFatal ("Unable to start configured tunnel");
			}
		}
	}

	void ClientContext::ReadHttpProxy ()
	{
		std::shared_ptr<ClientDestination> localDestination;
		bool httproxy;
		i2p::config::GetOption ("httpproxy.enabled", httproxy);
		if (httproxy)
		{
			std::string httpProxyKeys;
			i2p::config::GetOption ("httpproxy.keys", httpProxyKeys);
			std::string httpProxyAddr;
			i2p::config::GetOption ("httpproxy.address", httpProxyAddr);
			uint16_t httpProxyPort;
			i2p::config::GetOption ("httpproxy.port", httpProxyPort);
			std::string httpOutProxyURL;
			i2p::config::GetOption ("httpproxy.outproxy", httpOutProxyURL);
			bool affinity = false;
			i2p::config::GetOption ("httpproxy.outproxyaffinity", affinity);
			bool httpAddresshelper;
			i2p::config::GetOption ("httpproxy.addresshelper", httpAddresshelper);
			bool httpSendUserAgent;
			i2p::config::GetOption ("httpproxy.senduseragent", httpSendUserAgent);
			if (httpAddresshelper)
				i2p::config::GetOption (
					"addressbook.enabled", httpAddresshelper); // addresshelper is not supported without address book
			i2p::data::SigningKeyType sigType;
			i2p::config::GetOption ("httpproxy.signaturetype", sigType);
			if (sigType > i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
			LogPrint (eLogInfo, "Clients: Starting HTTP Proxy at ", httpProxyAddr, ":", httpProxyPort);
			if (httpProxyKeys == "shareddest")
				localDestination = GetSharedLocalDestination ();
			else if (httpProxyKeys.length () > 0)
			{
				i2p::data::PrivateKeys keys;
				if (LoadPrivateKeys (keys, httpProxyKeys, sigType))
				{
					i2p::util::Mapping params;
					ReadI2CPOptionsFromConfig ("httpproxy.", params);
					params.Insert (I2CP_PARAM_OUTBOUND_NICKNAME, "HTTPProxy");
					localDestination = CreateNewLocalDestination (keys, false, &params);
				}
			}
			// Passing a null owner creates a transient destination.
			if (!httpProxyKeys.empty () && !localDestination)
			{
				LogPrint (eLogCritical, "Clients: Failed to load HTTP Proxy key");
				ThrowFatal ("Unable to load configured HTTP Proxy identity");
				return;
			}
			try
			{
				// Publish after start so readers cannot see a partial proxy.
				auto group = [] (const char * key) -> std::optional<std::string>
				{
					std::string value;
					if (i2p::config::GetOption (key, value)) return value;
					return std::nullopt;
				};
				auto proxy = std::make_shared<i2p::proxy::HTTPProxy> ("HTTP Proxy", httpProxyAddr, httpProxyPort,
					httpOutProxyURL, httpAddresshelper, httpSendUserAgent, localDestination, affinity,
					group ("httpproxy.httpoutproxy"), group ("httpproxy.connectoutproxy"));
				bool httpGzip = false;
				i2p::config::GetOption ("httpproxy.httpgzip", httpGzip);
				proxy->SetHTTPCompression (httpGzip);
				uint64_t closeIdleTime = 0, reduceIdleTime = 0;
				i2p::config::GetOption ("httpproxy.i2cp.reduceIdleTime", reduceIdleTime);
				proxy->SetReduceIdleTime (reduceIdleTime);
				i2p::config::GetOption ("httpproxy.i2cp.closeIdleTime", closeIdleTime);
				if (closeIdleTime)
				{
					proxy->SetCloseIdleTime (closeIdleTime);
					bool newDestOnResume;
					i2p::config::GetOption ("httpproxy.i2cp.newDestOnResume", newDestOnResume);
					proxy->SetNewDestOnResume (newDestOnResume);
				}
				proxy->Start ();
				// A control prefix cannot alias a configured service.
				WatchOffline ("\001http", httpProxyKeys, proxy);
				std::lock_guard<std::mutex> l (m_ProxyMutex);
				m_HttpProxy = proxy;
			}
			catch (std::exception & e)
			{
				LogPrint (eLogCritical, "Clients: Exception in HTTP Proxy: ", e.what ());
				ThrowFatal ("Unable to start HTTP Proxy at ", httpProxyAddr, ":", httpProxyPort, ": ", e.what ());
			}
		}
	}

	void ClientContext::ReadSocksProxy ()
	{
		std::shared_ptr<ClientDestination> localDestination;
		bool socksproxy;
		i2p::config::GetOption ("socksproxy.enabled", socksproxy);
		if (socksproxy)
		{
			std::string httpProxyKeys;
			i2p::config::GetOption ("httpproxy.keys", httpProxyKeys);
			// we still need httpProxyKeys to compare with sockProxyKeys
			std::string socksProxyKeys;
			i2p::config::GetOption ("socksproxy.keys", socksProxyKeys);
			std::string socksProxyAddr;
			i2p::config::GetOption ("socksproxy.address", socksProxyAddr);
			uint16_t socksProxyPort;
			i2p::config::GetOption ("socksproxy.port", socksProxyPort);
			bool socksOutProxy;
			i2p::config::GetOption ("socksproxy.outproxy.enabled", socksOutProxy);
			std::string socksOutProxyAddr;
			i2p::config::GetOption ("socksproxy.outproxy", socksOutProxyAddr);
			uint16_t socksOutProxyPort;
			i2p::config::GetOption ("socksproxy.outproxyport", socksOutProxyPort);
			std::string socksOutType = "auto";
			i2p::config::GetOption ("socksproxy.outproxytype", socksOutType);
			i2p::data::SigningKeyType sigType;
			i2p::config::GetOption ("socksproxy.signaturetype", sigType);
			if (sigType > i2p::data::SIGNING_KEY_TYPE_REDDSA_SHA512_ED25519)
				sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
			LogPrint (eLogInfo, "Clients: Starting SOCKS Proxy at ", socksProxyAddr, ":", socksProxyPort);
			std::shared_ptr<I2PService> httpProxy;
			{
				std::lock_guard<std::mutex> l (m_ProxyMutex);
				httpProxy = m_HttpProxy;
			}
			if (socksProxyKeys == "shareddest")
				localDestination = GetSharedLocalDestination ();
			else if (httpProxyKeys == socksProxyKeys && httpProxy)
				localDestination = httpProxy->GetLocalDestination ();
			else if (socksProxyKeys.length () > 0)
			{
				i2p::data::PrivateKeys keys;
				if (LoadPrivateKeys (keys, socksProxyKeys, sigType))
				{
					i2p::util::Mapping params;
					ReadI2CPOptionsFromConfig ("socksproxy.", params);
					params.Insert (I2CP_PARAM_OUTBOUND_NICKNAME, "SOCKSProxy");
					localDestination = CreateNewLocalDestination (keys, false, &params);
				}
			}
			if (!socksProxyKeys.empty () && !localDestination)
			{
				LogPrint (eLogCritical, "Clients: Failed to load SOCKS Proxy key");
				ThrowFatal ("Unable to load configured SOCKS Proxy identity");
				return;
			}
			try
			{
				auto proxy = std::make_shared<i2p::proxy::SOCKSProxy> ("SOCKS", socksProxyAddr, socksProxyPort,
					socksOutProxy, socksOutProxyAddr, socksOutProxyPort, localDestination, socksOutType);
				uint64_t closeIdleTime = 0, reduceIdleTime = 0;
				i2p::config::GetOption ("socksproxy.i2cp.reduceIdleTime", reduceIdleTime);
				proxy->SetReduceIdleTime (reduceIdleTime);
				i2p::config::GetOption ("socksproxy.i2cp.closeIdleTime", closeIdleTime);
				if (closeIdleTime)
				{
					proxy->SetCloseIdleTime (closeIdleTime);
					bool newDestOnResume;
					i2p::config::GetOption ("socksproxy.i2cp.newDestOnResume", newDestOnResume);
					proxy->SetNewDestOnResume (newDestOnResume);
				}
				proxy->Start ();
				WatchOffline ("\001socks", socksProxyKeys, proxy);
				std::lock_guard<std::mutex> l (m_ProxyMutex);
				m_SocksProxy = proxy;
			}
			catch (std::exception & e)
			{
				LogPrint (eLogCritical, "Clients: Exception in SOCKS Proxy: ", e.what ());
				ThrowFatal ("Unable to start SOCKS Proxy at ", socksProxyAddr, ":", socksProxyPort, ": ", e.what ());
			}
		}
	}

	void ClientContext::RemoveAbsentTunnels ()
	{
		auto retire = [&] (auto & registry, auto & mutex)
		{
			using Registry = std::remove_reference_t<decltype (registry)>;
			Registry removed;
			{
				std::lock_guard lock (mutex);
				for (auto it = registry.begin (); it != registry.end ();)
				{
					if (m_ServiceNames.Contains (it->second->GetName ()))
						++it;
					else
						removed.insert (registry.extract (it++));
				}
			}
			for (auto & item : removed)
			{
				const auto * name = item.second->GetName ();
				item.second->Stop ();
				m_ActiveSections.erase (name);
				m_Offline->entries.erase (name);
				m_TunnelTypes.erase (name);
				std::lock_guard lock (m_ReportMutex);
				m_Report.entries.at (name) = TunnelChange::Applied;
			}
		};
		retire (m_ClientTunnels, m_ProxyMutex);
		retire (m_ServerTunnels, m_ProxyMutex);
		retire (m_StreamrTunnels, m_ForwardsMutex);
		retire (m_ClientForwards, m_ForwardsMutex);
		retire (m_ServerForwards, m_ForwardsMutex);
	}

#ifndef NO_TORRENTS
	std::shared_ptr<i2p::torrents::TorrentsRPCServer> ClientContext::PrepareTorrentsRPCServer (
		const boost::property_tree::ptree & section, const std::shared_ptr<i2p::torrents::TorrentsTunnel> & tunnel,
		bool auth)
	{
		const auto rpcPort = section.get<std::string> (TORRENTS_TUNNEL_RPC_PORT, "0");
		if (rpcPort == "0") return nullptr;
		uint16_t port = 0;
		if (!ParseLocalPort (rpcPort, port))
		{
			LogPrint (eLogError, "Clients: Invalid torrents RPC port");
			return nullptr;
		}
		const auto address = section.get<std::string> (TORRENTS_TUNNEL_RPC_ADDRESS, "127.0.0.1");
		boost::system::error_code error;
		const auto bindAddress = boost::asio::ip::make_address (address, error);
		if (error || !bindAddress.is_loopback ())
		{
			LogPrint (eLogError, "Clients: Torrents RPC requires a loopback address");
			return nullptr;
		}
		std::string user, pass;
		if (auth)
		{
			user = section.get<std::string> (TORRENTS_TUNNEL_RPC_USER, "");
			pass = section.get<std::string> (TORRENTS_TUNNEL_RPC_PASS, "");
			const auto valid = [] (std::string_view value)
			{
				return !value.empty () && value.size () <= 256 && value.find ('\0') == value.npos
					&& value.find_first_of ("\r\n") == value.npos;
			};
			if (!valid (user) || !valid (pass))
			{
				LogPrint (eLogError, "Clients: Invalid torrents RPC credentials");
				return nullptr;
			}
		}
		std::shared_ptr<i2p::torrents::TorrentsRPCServer> server;
		{
			std::lock_guard lock (m_TorrentsTunnelsMutex);
			auto it = m_TorrentsRPCServers.find (port);
			if (it != m_TorrentsRPCServers.end ()) server = it->second;
		}
		const auto path = section.get<std::string> (TORRENTS_TUNNEL_RPC_PATH, "");
		if (server)
		{
			if (server->GetEndpoint ().address () != bindAddress)
			{
				LogPrint (eLogError, "Clients: Torrents RPC port already uses another address");
				return nullptr;
			}
			// A second tunnel cannot replace the first route's credentials.
			const auto route = path.empty () ? std::string ("/rpc") : "/" + path + "/rpc";
			if (server->GetTunnel (route) || server->GetTunnel (route + "/"))
			{
				LogPrint (eLogError, "Clients: Duplicate torrents RPC path");
				return nullptr;
			}
		}
		else
		{
			try
			{
				server = std::make_shared<i2p::torrents::TorrentsRPCServer> (address, port);
			}
			catch (const std::exception &)
			{
				LogPrint (eLogError, "Clients: Cannot create torrents RPC server");
				return nullptr;
			}
		}
		server->AddTunnel (path, tunnel, auth, user, pass);
		return server;
	}
#endif
}
}

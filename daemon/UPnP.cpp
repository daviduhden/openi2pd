/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: UPnP.
 *
 * Implements IGD discovery, external-address publication and IPv4 port
 * mapping every 20 minutes on a dedicated Boost.Asio thread. Mapping
 * iterates an immutable RouterInfo snapshot so transport address
 * updates cannot race, every mapping is added with a three-hour lease
 * and renewed by the periodic pass, a same-host IGD is refused, and
 * Start/Stop support a clean restart. Public-address validation,
 * foreign-mapping preservation, bounded per-port status, permanent-
 * lease refusal and rate-limited IGD rediscovery keep NAT behavior
 * safe. A small status snapshot is published for administrative
 * readers.
 */

#ifdef USE_UPNP
#include <chrono>
#include <exception>
#include <functional>
#include <string>
#include <thread>

#include "Log.h"

#include "RouterContext.h"
#include "UPnP.h"
#include "NetDb.hpp"
#include "util.h"
#include "RouterInfo.h"
#include "Config.h"

#include <miniupnpc/miniupnpc.h>
#include <miniupnpc/upnpcommands.h>

namespace i2p
{
namespace transport
{
	namespace
	{
		constexpr uint8_t UPNP_STATE_STOPPED = 0;
		constexpr uint8_t UPNP_STATE_RUNNING = 1;
		constexpr uint8_t UPNP_STATE_STOPPING = 2;

		constexpr const char * UPNP_MAPPING_REMOTE_HOST = "";
	}

	UPnP::UPnP ()
		: m_State (UPNP_STATE_STOPPED)
		, m_Thread (nullptr)
		, m_Timer (m_Service)
	{
	}

	void UPnP::PublishObservation (bool mapped)
	{
		mappingObservation.store ((MappingSeconds () << 3) | (mapped ? 4U : 3U));
	}

	void UPnP::SetPortResult (UPnPProtocol protocol, uint16_t internalPort, uint16_t externalPort, bool mapped,
		UPnPStatusReason reason, int error)
	{
		std::lock_guard<std::mutex> lock (m_StatusMutex);
		RecordUPnPPortStatus (m_Status, protocol, internalPort, externalPort, mapped, reason, error);
		if (m_Status.enabled) PublishObservation (m_Status.mapped);
	}

	void UPnP::SetExternalAddressStatus (UPnPExternalAddressClass addressClass, UPnPStatusReason reason, int error)
	{
		std::lock_guard<std::mutex> lock (m_StatusMutex);
		m_Status.externalAddressClass = addressClass;
		m_Status.reason = reason;
		m_Status.lastError = error;
		if (m_Status.enabled) PublishObservation (m_Status.mapped);
	}

	void UPnP::SetDiscoveryFailure (int error, UPnPStatusReason reason)
	{
		std::lock_guard<std::mutex> lock (m_StatusMutex);
		m_Status.reason = reason;
		m_Status.lastError = error;
		m_Status.externalAddressClass = UPnPExternalAddressClass::Unknown;
		RecomputeUPnPStatus (m_Status);
		if (m_Status.enabled) PublishObservation (false);
	}

	void UPnP::SetReason (UPnPStatusReason reason)
	{
		std::lock_guard<std::mutex> lock (m_StatusMutex);
		m_Status.reason = reason;
		if (m_Status.enabled) PublishObservation (m_Status.mapped);
	}

	UPnPStatus UPnP::GetStatus () const
	{
		std::lock_guard<std::mutex> lock (m_StatusMutex);
		return m_Status;
	}

	void UPnP::Stop ()
	{
		std::lock_guard<std::mutex> lifecycleLock (m_LifecycleMutex);
		uint8_t expected = UPNP_STATE_RUNNING;
		if (!m_State.compare_exchange_strong (
				expected, UPNP_STATE_STOPPING, std::memory_order_acq_rel, std::memory_order_acquire))
			return;
		LogPrint (eLogInfo, "UPnP: Stopping");
		if (m_Thread && m_Thread->joinable ())
		{
			// Run teardown on the UPnP worker so no MiniUPnPc call runs on
			// the daemon thread. Run() keeps the service alive while the
			// state is Stopping, so this handler is always observed.
			boost::asio::post (m_Service,
				[this] ()
				{
					CloseMapping ();
					Close ();
					m_Service.stop ();
					m_State.store (UPNP_STATE_STOPPED, std::memory_order_release);
				});
			m_Thread->join ();
			m_Thread.reset (nullptr);
		}
		else
		{
			Close ();
			m_State.store (UPNP_STATE_STOPPED, std::memory_order_release);
		}
		// cancel() only retires a pending wait; the aborted handler is
		// discarded on the next restart by operation_aborted and the
		// run-generation check.
		m_Timer.cancel ();
		{
			std::lock_guard<std::mutex> lock (m_StatusMutex);
			m_Status.enabled = false;
			m_Status.reason = UPnPStatusReason::Stopped;
			for (auto & port : m_Status.ports)
			{
				if (!port.present) continue;
				port.mapped = false;
				if (port.reason == UPnPStatusReason::Mapped) port.reason = UPnPStatusReason::NotMapped;
			}
			RecomputeUPnPStatus (m_Status);
			m_Status.mapped = false;
			mappingObservation.store (1);
		}
	}

	void UPnP::Start ()
	{
		std::lock_guard<std::mutex> lifecycleLock (m_LifecycleMutex);
		uint8_t expected = UPNP_STATE_STOPPED;
		if (!m_State.compare_exchange_strong (
				expected, UPNP_STATE_RUNNING, std::memory_order_acq_rel, std::memory_order_acquire))
			return;
		LogPrint (eLogInfo, "UPnP: Starting");
		{
			std::lock_guard<std::mutex> lock (m_StatusMutex);
			m_Status.enabled = true;
			m_Status.mapped = false;
			m_Status.lastError = 0;
			m_Status.reason = UPnPStatusReason::Discovering;
			m_Status.externalAddressClass = UPnPExternalAddressClass::Unknown;
			m_Status.portCount = 0;
			m_Status.mappedPortCount = 0;
			m_Status.ports.fill (UPnPPortStatus { });
			mappingObservation.store (2);
		}
		{
			std::lock_guard<std::mutex> lock (m_MappingMutex);
			m_OwnedMappings.Clear ();
		}
		m_LastDiscoveryAttemptSeconds = 0;
		m_LastDiscoverySuccessSeconds = 0;
		m_LastMappingFailed = false;
		++m_RunGeneration;
		// Stop() leaves the io_context stopped; restart it so a second
		// Start() actually runs discovery again.
		m_Service.restart ();
		const uint64_t generation = m_RunGeneration;
		boost::asio::post (m_Service,
			[this, generation] ()
			{
				if (generation == m_RunGeneration) Discover ();
			});
		// Wait briefly for the first discovery attempt to notify, but do
		// not turn a timeout into a failed start: the worker keeps running
		// and retries discovery on its own tick.
		std::unique_lock<std::mutex> l (m_StartedMutex);
		m_Thread = std::make_unique<std::thread> (&UPnP::Run, this);
		m_Started.wait_for (l, std::chrono::seconds (5)); // 5 seconds maximum
	}

	UPnP::~UPnP ()
	{
		Stop ();
	}

	void UPnP::Run ()
	{
		i2p::util::SetThreadName ("UPnP");

		while (m_State.load (std::memory_order_acquire) != UPNP_STATE_STOPPED)
		{
			try
			{
				m_Service.run ();
			}
			catch (std::exception & ex)
			{
				LogPrint (eLogError, "UPnP: Runtime exception: ", ex.what ());
			}
			// A handler failure must not strand the periodic revalidation.
			if (m_State.load (std::memory_order_acquire) == UPNP_STATE_RUNNING)
				ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
		}
	}

	void UPnP::ScheduleTick (std::chrono::seconds delay)
	{
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) return;
		const uint64_t generation = m_RunGeneration;
		m_Timer.expires_after (delay);
		m_Timer.async_wait (
			[this, generation] (const boost::system::error_code & ecode)
			{
				if (ecode == boost::asio::error::operation_aborted) return;
				if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING || generation != m_RunGeneration)
					return;
				if (ecode)
				{
					LogPrint (eLogDebug, "UPnP: Revalidation timer error ", ecode.value ());
					ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
					return;
				}
				Tick ();
			});
	}

	void UPnP::Tick ()
	{
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) return;
		bool mappingFailed = m_LastMappingFailed;
		if (m_upnpUrlsInitialized)
			mappingFailed = PortMapping ();
		else
			mappingFailed = true;
		const auto now = MappingSeconds ();
		if (DecideUPnPRevalidation (
				m_upnpUrlsInitialized, mappingFailed, now, m_LastDiscoveryAttemptSeconds, m_LastDiscoverySuccessSeconds)
			== UPnPRevalidationDecision::Rediscover)
		{
			LogPrint (eLogInfo, "UPnP: Revalidating Internet Gateway Device");
			SetReason (UPnPStatusReason::RediscoveryPending);
			Discover ();
			return;
		}
		ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
	}

	void UPnP::Discover ()
	{
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) return;
		// Discard all state from the previous IGD before querying again.
		// Mappings on an old IGD are left to expire rather than being
		// deleted through replacement URLs that might now be foreign.
		Close ();
		{
			std::lock_guard<std::mutex> lock (m_MappingMutex);
			m_OwnedMappings.Clear ();
		}
		m_LastDiscoveryAttemptSeconds = MappingSeconds ();
		m_LastDiscoverySuccessSeconds = 0;
		m_LastMappingFailed = false;
		{
			std::lock_guard<std::mutex> lock (m_StatusMutex);
			m_Status.reason = UPnPStatusReason::Discovering;
			m_Status.lastError = 0;
			m_Status.externalAddressClass = UPnPExternalAddressClass::Unknown;
			m_Status.portCount = 0;
			m_Status.mappedPortCount = 0;
			m_Status.ports.fill (UPnPPortStatus { });
			RecomputeUPnPStatus (m_Status);
			if (m_Status.enabled) mappingObservation.store (2);
		}

		int err = UPNPDISCOVER_SUCCESS;
		m_Devlist = upnpDiscover (UPNP_RESPONSE_TIMEOUT, NULL, NULL, 0, 0, 2, &err);
		{
			// notify starting thread
			std::unique_lock<std::mutex> l (m_StartedMutex);
			m_Started.notify_all ();
		}
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING)
		{
			Close ();
			return;
		}

		if (err != UPNPDISCOVER_SUCCESS || !m_Devlist)
		{
			const int error = err != UPNPDISCOVER_SUCCESS ? err : UPNPDISCOVER_UNKNOWN_ERROR;
			LogPrint (eLogError, "UPnP: Unable to discover Internet Gateway Devices: error ", error);
			SetDiscoveryFailure (error, UPnPStatusReason::DiscoveryFailed);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}

		m_NetworkAddr[0] = '\0';
		m_externalIPAddress[0] = '\0';
#if (MINIUPNPC_API_VERSION >= 18)
		err = UPNP_GetValidIGD (m_Devlist, &m_upnpUrls, &m_upnpData, m_NetworkAddr, sizeof (m_NetworkAddr),
			m_externalIPAddress, sizeof (m_externalIPAddress));
#else
		err = UPNP_GetValidIGD (m_Devlist, &m_upnpUrls, &m_upnpData, m_NetworkAddr, sizeof (m_NetworkAddr));
#endif
		m_upnpUrlsInitialized = err != 0;
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING)
		{
			Close ();
			return;
		}
		if (err != UPNP_IGD_VALID_CONNECTED && err != UPNP_IGD_VALID_PRIVATE_IP)
		{
			LogPrint (eLogError, "UPnP: Unable to find valid Internet Gateway Device: error ", err);
			SetDiscoveryFailure (err, UPnPStatusReason::DiscoveryFailed);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}
#if (MINIUPNPC_API_VERSION < 18)
		err = UPNP_GetExternalIPAddress (m_upnpUrls.controlURL, m_upnpData.first.servicetype, m_externalIPAddress);
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING)
		{
			Close ();
			return;
		}
		if (err != UPNPCOMMAND_SUCCESS)
		{
			LogPrint (eLogError, "UPnP: Unable to get external address: error ", err);
			SetDiscoveryFailure (err, UPnPStatusReason::DiscoveryFailed);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}
#endif
		const auto externalClass = ClassifyUPnPExternalAddress (m_externalIPAddress);
		if (externalClass == UPnPExternalAddressClass::Empty)
		{
			LogPrint (eLogError, "UPnP: Found Internet Gateway Device doesn't know our external address");
			SetExternalAddressStatus (externalClass, UPnPStatusReason::ExternalAddressUnavailable, 0);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}
		if (externalClass == UPnPExternalAddressClass::Invalid)
		{
			LogPrint (eLogWarning, "UPnP: Ignoring an invalid IGD external address");
			SetExternalAddressStatus (externalClass, UPnPStatusReason::InvalidExternalAddress, 0);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}
		// An IGD that reports this host's own address is either a
		// misdetected device or the host itself: mapping would be
		// meaningless and could publish a private listener.
		if (IsSameHostIGD (m_externalIPAddress, m_NetworkAddr))
		{
			LogPrint (eLogWarning, "UPnP: Refusing a same-host Internet Gateway Device");
			SetExternalAddressStatus (externalClass, UPnPStatusReason::SameHostIGD, UPNP_IGD_INVALID);
			Close ();
			ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
			return;
		}
		LogPrint (eLogError, "UPnP: Found Internet Gateway Device ", m_upnpUrls.controlURL);
		if (externalClass != UPnPExternalAddressClass::Public)
		{
			// Private, CGNAT and other non-public reports indicate a
			// double NAT; keep mapping locally but never publish it.
			LogPrint (eLogWarning, "UPnP: Ignoring non-public IGD external address (",
				UPnPExternalAddressClassName (externalClass), ")");
			SetExternalAddressStatus (externalClass, UPnPStatusReason::DoubleNat, 0);
		}
		else
		{
			if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING)
			{
				Close ();
				return;
			}
			LogPrint (eLogDebug, "UPnP: IGD external address is publicly routable");
			SetExternalAddressStatus (externalClass, UPnPStatusReason::PublicAddress, 0);
			boost::system::error_code addressError;
			const auto parsed
				= boost::asio::ip::make_address (std::string (TrimUPnPValue (m_externalIPAddress)), addressError);
			if (!addressError) i2p::context.UpdateAddress (parsed);
		}
		m_LastDiscoverySuccessSeconds = MappingSeconds ();
		// port mapping
		m_LastMappingFailed = PortMapping ();
		ScheduleTick (std::chrono::minutes (UPNP_PORT_FORWARDING_INTERVAL));
	}

	bool UPnP::PortMapping ()
	{
		// UPnP runs on its own timer thread. Do not iterate the live local
		// RouterInfo while transport/address updates can replace its Address
		// vectors; use the immutable signed-buffer snapshot instead.
		auto snapshot = context.GetRouterInfoSnapshot ();
		if (!snapshot)
		{
			m_LastMappingFailed = false;
			return false;
		}
		auto a = snapshot->GetAddresses ();
		if (!a)
		{
			m_LastMappingFailed = false;
			return false;
		}
		bool failed = false;
		for (const auto & address : *a)
		{
			if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) break;
			if (address && !address->host.is_v6 () && address->port)
			{
				const auto transport = address->IsSSU2 () ? i2p::config::RouterTransport::SSU2
														  : i2p::config::RouterTransport::NTCP2;
				if (!i2p::config::PublishTransport (transport)) continue;
				if (!TryPortMapping (address)) failed = true;
			}
		}
		m_LastMappingFailed = failed;
		return failed;
	}

	bool UPnP::TryPortMapping (std::shared_ptr<i2p::data::RouterInfo::Address> address)
	{
		if (!m_upnpUrlsInitialized || !address) return false;
		if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) return false;
		const auto protocol = GetProtocol (address);
		const std::string strType (UPnPProtocolName (protocol));
		const uint16_t internalPort = address->port;
		const std::string strPort (std::to_string (internalPort));
		const std::string host (TrimUPnPValue (m_NetworkAddr));
		if (host.empty () || host.size () >= 16)
		{
			LogPrint (eLogError, "UPnP: Missing usable local address for port mapping");
			SetPortResult (
				protocol, internalPort, 0, false, UPnPStatusReason::MappingFailed, UPNPCOMMAND_UNKNOWN_ERROR);
			return false;
		}
		std::string strDesc;
		i2p::config::GetOption ("upnp.name", strDesc);
		if (strDesc.size () > 64) strDesc.resize (64);

		uint16_t ownedExternalPort = 0;
		bool hasOwned = false;
		{
			std::lock_guard<std::mutex> lock (m_MappingMutex);
			hasOwned = m_OwnedMappings.FindByTarget (protocol, host, internalPort, ownedExternalPort);
		}
		std::array<uint16_t, UPNP_MAX_EXTERNAL_PORT_ATTEMPTS> candidates { };
		size_t candidateCount = 0;
		auto appendCandidate = [&candidates, &candidateCount] (uint16_t port)
		{
			if (!port || candidateCount >= candidates.size ()) return;
			for (size_t i = 0; i < candidateCount; ++i)
				if (candidates[i] == port) return;
			candidates[candidateCount++] = port;
		};
		if (hasOwned) appendCandidate (ownedExternalPort);
		for (size_t attempt = 0; attempt < UPNP_MAX_EXTERNAL_PORT_ATTEMPTS && candidateCount < candidates.size ();
			++attempt)
		{
			const auto candidate = SelectUPnPExternalPort (internalPort, attempt);
			if (!candidate) break;
			appendCandidate (*candidate);
		}
		if (!candidateCount)
		{
			SetPortResult (protocol, internalPort, 0, false, UPnPStatusReason::MappingFailed, UPNPCOMMAND_INVALID_ARGS);
			return false;
		}

		int lastConflict = 0;
		for (size_t i = 0; i < candidateCount; ++i)
		{
			if (m_State.load (std::memory_order_acquire) != UPNP_STATE_RUNNING) return false;
			const uint16_t externalPort = candidates[i];
			const std::string strExternalPort (std::to_string (externalPort));
			char intClient[16] = { 0 };
			char intPort[6] = { 0 };
			char description[80] = { 0 };
			char enabled[4] = { 0 };
			char leaseDuration[16] = { 0 };
			const int queryError = UPNP_GetSpecificPortMappingEntry (m_upnpUrls.controlURL,
				m_upnpData.first.servicetype, strExternalPort.c_str (), strType.c_str (), UPNP_MAPPING_REMOTE_HOST,
				intClient, intPort, description, enabled, leaseDuration);
			const bool found = queryError == UPNPCOMMAND_SUCCESS;
			const bool hasAlternate = (i + 1) < candidateCount;
			const auto decision = DecideUPnPMapping (found, intClient, intPort, host, strPort, hasAlternate);
			if (decision == UPnPMappingDecision::ChooseAlternateExternalPort)
			{
				LogPrint (eLogWarning, "UPnP: External port ", strExternalPort,
					" is mapped to another host; trying another port");
				lastConflict = UPNP_MAPPING_CONFLICT_ERROR;
				{
					std::lock_guard<std::mutex> lock (m_MappingMutex);
					m_OwnedMappings.Remove (protocol, externalPort, host, internalPort);
				}
				// Never delete a mapping owned by another host or port.
				continue;
			}
			if (decision == UPnPMappingDecision::RefuseConflict)
			{
				LogPrint (eLogError, "UPnP: External port ", strExternalPort,
					" is mapped to another host; refusing to replace it");
				{
					std::lock_guard<std::mutex> lock (m_MappingMutex);
					m_OwnedMappings.Remove (protocol, externalPort, host, internalPort);
				}
				SetPortResult (protocol, internalPort, externalPort, false, UPnPStatusReason::MappingConflict,
					UPNP_MAPPING_CONFLICT_ERROR);
				return false;
			}
			const auto lease = FormatUPnPLeaseDuration ();
			const int addError = UPNP_AddPortMapping (m_upnpUrls.controlURL, m_upnpData.first.servicetype,
				strExternalPort.c_str (), strPort.c_str (), host.c_str (), strDesc.c_str (), strType.c_str (),
				UPNP_MAPPING_REMOTE_HOST, lease.c_str ());
			const auto result = ClassifyUPnPMappingResult (addError);
			if (result == UPnPMappingResult::Success)
			{
				bool recorded = false;
				{
					std::lock_guard<std::mutex> lock (m_MappingMutex);
					m_OwnedMappings.RemoveByTarget (protocol, host, internalPort);
					recorded = m_OwnedMappings.Record (protocol, externalPort, host, internalPort);
				}
				if (!recorded)
				{
					LogPrint (eLogError, "UPnP: Mapping ownership snapshot is full; removing new mapping");
					const int deleteError = UPNP_DeletePortMapping (m_upnpUrls.controlURL, m_upnpData.first.servicetype,
						strExternalPort.c_str (), strType.c_str (), UPNP_MAPPING_REMOTE_HOST);
					if (deleteError != UPNPCOMMAND_SUCCESS && deleteError != UPNP_MAPPING_NO_SUCH_ENTRY_ERROR)
						LogPrint (eLogError, "UPnP: DeletePortMapping failed for external port ", strExternalPort,
							": return code ", deleteError);
					SetPortResult (protocol, internalPort, externalPort, false, UPnPStatusReason::MappingLimit,
						UPNPCOMMAND_UNKNOWN_ERROR);
					return false;
				}
				LogPrint (eLogInfo, "UPnP: Port successfully forwarded (external ", strExternalPort, " type ", strType,
					" -> ", host, ":", strPort, ", lease ", lease, " s)");
				SetPortResult (protocol, internalPort, externalPort, true, UPnPStatusReason::Mapped, 0);
				return true;
			}
			if (result == UPnPMappingResult::PermanentLeaseUnsupported)
			{
				// Lease 0 would create a mapping that outlives this process;
				// refuse it rather than weakening the lease policy.
				LogPrint (eLogWarning,
					"UPnP: Internet Gateway Device supports permanent leases only; refusing a permanent mapping");
				SetPortResult (protocol, internalPort, externalPort, false, UPnPStatusReason::PermanentLeaseUnsupported,
					UPNP_MAPPING_PERMANENT_LEASE_ERROR);
				return false;
			}
			if (result == UPnPMappingResult::ConflictInMappingEntry)
			{
				LogPrint (
					eLogWarning, "UPnP: External port ", strExternalPort, " mapping conflict; trying another port");
				lastConflict = UPNP_MAPPING_CONFLICT_ERROR;
				if (hasAlternate) continue;
				SetPortResult (protocol, internalPort, externalPort, false, UPnPStatusReason::MappingConflict,
					UPNP_MAPPING_CONFLICT_ERROR);
				return false;
			}
			LogPrint (eLogError, "UPnP: Port forwarding failed for external port ", strExternalPort, " type ", strType,
				": return code ", addError);
			SetPortResult (protocol, internalPort, externalPort, false, UPnPStatusReason::MappingFailed, addError);
			return false;
		}
		SetPortResult (protocol, internalPort, candidates[candidateCount - 1], false, UPnPStatusReason::MappingConflict,
			lastConflict != 0 ? lastConflict : UPNP_MAPPING_CONFLICT_ERROR);
		return false;
	}

	void UPnP::CloseMapping ()
	{
		UPnPOwnedMappings snapshot;
		{
			std::lock_guard<std::mutex> lock (m_MappingMutex);
			snapshot = m_OwnedMappings;
			m_OwnedMappings.Clear ();
		}
		if (!m_upnpUrlsInitialized) return;
		for (size_t i = 0; i < snapshot.Size (); ++i)
		{
			const auto * mapping = snapshot.At (i);
			if (mapping) CloseMappingEntry (*mapping);
		}
	}

	bool UPnP::CloseMappingEntry (const UPnPOwnedMapping & mapping)
	{
		if (!m_upnpUrlsInitialized) return false;
		const std::string strType (UPnPProtocolName (mapping.protocol));
		const std::string strExternalPort (std::to_string (mapping.externalPort));
		const std::string host (UPnPOwnedMappingHost (mapping));
		const std::string strInternalPort (std::to_string (mapping.internalPort));
		char intClient[16] = { 0 };
		char intPort[6] = { 0 };
		char description[80] = { 0 };
		char enabled[4] = { 0 };
		char leaseDuration[16] = { 0 };
		const int queryError = UPNP_GetSpecificPortMappingEntry (m_upnpUrls.controlURL, m_upnpData.first.servicetype,
			strExternalPort.c_str (), strType.c_str (), UPNP_MAPPING_REMOTE_HOST, intClient, intPort, description,
			enabled, leaseDuration);
		if (queryError == UPNP_MAPPING_NO_SUCH_ENTRY_ERROR)
		{
			SetPortResult (
				mapping.protocol, mapping.internalPort, mapping.externalPort, false, UPnPStatusReason::NotMapped, 0);
			return true;
		}
		if (queryError != UPNPCOMMAND_SUCCESS)
		{
			LogPrint (eLogDebug, "UPnP: Could not query the mapping for external port ", strExternalPort,
				": return code ", queryError);
			SetPortResult (mapping.protocol, mapping.internalPort, mapping.externalPort, false,
				UPnPStatusReason::MappingFailed, queryError);
			return false;
		}
		if (!IsOwnUPnPMapping (intClient, intPort, host, strInternalPort))
		{
			LogPrint (eLogWarning, "UPnP: Refusing to delete external port ", strExternalPort,
				" mapping owned by another host");
			SetPortResult (mapping.protocol, mapping.internalPort, mapping.externalPort, false,
				UPnPStatusReason::MappingConflict, UPNP_MAPPING_CONFLICT_ERROR);
			return false;
		}
		const int deleteError = UPNP_DeletePortMapping (m_upnpUrls.controlURL, m_upnpData.first.servicetype,
			strExternalPort.c_str (), strType.c_str (), UPNP_MAPPING_REMOTE_HOST);
		if (deleteError == UPNPCOMMAND_SUCCESS)
		{
			LogPrint (eLogInfo, "UPnP: Removed port mapping for external port ", strExternalPort, " type ", strType);
			SetPortResult (
				mapping.protocol, mapping.internalPort, mapping.externalPort, false, UPnPStatusReason::NotMapped, 0);
			return true;
		}
		if (deleteError == UPNP_MAPPING_NO_SUCH_ENTRY_ERROR)
		{
			SetPortResult (
				mapping.protocol, mapping.internalPort, mapping.externalPort, false, UPnPStatusReason::NotMapped, 0);
			return true;
		}
		LogPrint (eLogError, "UPnP: DeletePortMapping failed for external port ", strExternalPort, " type ", strType,
			": return code ", deleteError);
		SetPortResult (mapping.protocol, mapping.internalPort, mapping.externalPort, false,
			UPnPStatusReason::MappingFailed, deleteError);
		return false;
	}

	void UPnP::Close ()
	{
		if (m_Devlist)
		{
			freeUPNPDevlist (m_Devlist);
			m_Devlist = 0;
		}
		if (m_upnpUrlsInitialized)
		{
			FreeUPNPUrls (&m_upnpUrls);
			m_upnpUrlsInitialized = false;
		}
		m_NetworkAddr[0] = '\0';
		m_externalIPAddress[0] = '\0';
	}

	UPnPProtocol UPnP::GetProtocol (std::shared_ptr<i2p::data::RouterInfo::Address> address) const
	{
		if (!address) return UPnPProtocol::Udp;
		return address->transportStyle == i2p::data::RouterInfo::eTransportNTCP2 ? UPnPProtocol::Tcp
																				 : UPnPProtocol::Udp;
	}
}
}
#else /* USE_UPNP */
namespace i2p
{
namespace transport
{
}
}
#endif /* USE_UPNP */

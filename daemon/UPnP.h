/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: UPnP.
 *
 * Declares the optional miniupnpc-backed IGD discovery and port-mapping
 * helper, with a compile-time stub when USE_UPNP is disabled. The
 * active interface exposes a threaded start/stop lifecycle and IPv4
 * mapping for router addresses. Pure policy helpers live above the
 * USE_UPNP guard so the regression can exercise them without IGD,
 * network or MiniUPnPc calls.
 *
 */

#ifndef __UPNP_H__
#define __UPNP_H__

// The compile-time stub logs through LogPrint; include the logger
// directly so the header does not depend on the includer's order.
#include "Log.h"
#include "util.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>

namespace i2p
{
namespace transport
{
	/*
	 * Mapping policy shared by the active implementation and its
	 * regression.
	 * An IGD lease is a decimal number of seconds; a mapping added without
	 * one is permanent and survives this process, so every mapping is
	 * time-limited and renewed by the periodic pass. A same-host IGD (one
	 * whose external address is this machine) is refused outright.
	 */
	inline constexpr unsigned UPNP_LEASE_DURATION_SECONDS = 3 * 60 * 60; // 3 hours
	inline constexpr unsigned UPNP_MAX_LEASE_DURATION_SECONDS = 7 * 24 * 60 * 60;

	inline constexpr size_t UPNP_MAX_OWNED_MAPPINGS = 8;
	inline constexpr size_t UPNP_MAX_STATUS_PORTS = 8;
	inline constexpr size_t UPNP_MAX_EXTERNAL_PORT_ATTEMPTS = 8;
	inline constexpr uint16_t UPNP_MIN_ALTERNATE_EXTERNAL_PORT = 1024;

	inline constexpr uint64_t UPNP_REDISCOVERY_INTERVAL_SECONDS = 6 * 60 * 60;
	inline constexpr uint64_t UPNP_REDISCOVERY_COOLDOWN_SECONDS = 30 * 60;

	inline constexpr int UPNP_MAPPING_CONFLICT_ERROR = 718;
	inline constexpr int UPNP_MAPPING_PERMANENT_LEASE_ERROR = 725;
	inline constexpr int UPNP_MAPPING_NO_SUCH_ENTRY_ERROR = 714;

	inline std::string FormatUPnPLeaseDuration (unsigned seconds = UPNP_LEASE_DURATION_SECONDS)
	{
		if (seconds == 0) seconds = UPNP_LEASE_DURATION_SECONDS;
		if (seconds > UPNP_MAX_LEASE_DURATION_SECONDS) seconds = UPNP_MAX_LEASE_DURATION_SECONDS;
		return std::to_string (seconds);
	}

	inline std::string_view TrimUPnPValue (std::string_view value) noexcept
	{
		while (!value.empty ()
			&& (value.front () == ' ' || value.front () == '\t' || value.front () == '\r' || value.front () == '\n'))
			value.remove_prefix (1);
		while (!value.empty ()
			&& (value.back () == ' ' || value.back () == '\t' || value.back () == '\r' || value.back () == '\n'))
			value.remove_suffix (1);
		return value;
	}

	// True when the discovered IGD reports an address that belongs to this
	// host, or no usable address at all.
	inline bool IsSameHostIGD (std::string_view externalAddress, std::string_view localAddress)
	{
		const auto external = TrimUPnPValue (externalAddress);
		const auto local = TrimUPnPValue (localAddress);
		if (external.empty ()) return true; // no address: do not claim a mapping
		if (external == "0.0.0.0" || external == "::" || external == "::1") return true;
		if (external == "127.0.0.1" || external == "localhost") return true;
		if (external.size () > 4 && external.substr (0, 4) == "127.") return true;
		return !local.empty () && external == local;
	}

	// True when an existing mapping already points at this exact target,
	// i.e. it can be renewed in place instead of being deleted first.
	inline bool IsOwnUPnPMapping (std::string_view mappingClient, std::string_view mappingPort,
		std::string_view ourAddress, std::string_view ourPort)
	{
		const auto client = TrimUPnPValue (mappingClient);
		const auto port = TrimUPnPValue (mappingPort);
		const auto address = TrimUPnPValue (ourAddress);
		const auto ourInternalPort = TrimUPnPValue (ourPort);
		return !client.empty () && !address.empty () && client == address && !port.empty () && port == ourInternalPort;
	}

	enum class UPnPProtocol : uint8_t
	{
		Tcp = 0,
		Udp = 1
	};

	inline constexpr const char * UPnPProtocolName (UPnPProtocol protocol) noexcept
	{
		return protocol == UPnPProtocol::Tcp ? "TCP" : "UDP";
	}

	enum class UPnPExternalAddressClass : uint8_t
	{
		Unknown = 0,
		Public,
		Empty,
		Invalid,
		Unspecified,
		Loopback,
		Private,
		CarrierGradeNat,
		LinkLocal,
		Multicast,
		Reserved,
		Nat64,
		Ipv4Mapped,
		Ipv4Compatible
	};

	inline constexpr const char * UPnPExternalAddressClassName (UPnPExternalAddressClass value) noexcept
	{
		switch (value)
		{
			case UPnPExternalAddressClass::Unknown: return "unknown";
			case UPnPExternalAddressClass::Public: return "public";
			case UPnPExternalAddressClass::Empty: return "empty";
			case UPnPExternalAddressClass::Invalid: return "invalid";
			case UPnPExternalAddressClass::Unspecified: return "unspecified";
			case UPnPExternalAddressClass::Loopback: return "loopback";
			case UPnPExternalAddressClass::Private: return "private";
			case UPnPExternalAddressClass::CarrierGradeNat: return "cgnat";
			case UPnPExternalAddressClass::LinkLocal: return "link-local";
			case UPnPExternalAddressClass::Multicast: return "multicast";
			case UPnPExternalAddressClass::Reserved: return "reserved";
			case UPnPExternalAddressClass::Nat64: return "nat64";
			case UPnPExternalAddressClass::Ipv4Mapped: return "ipv4-mapped";
			case UPnPExternalAddressClass::Ipv4Compatible: return "ipv4-compatible";
		}
		return "unknown";
	}

	/*
	 * Reject an IGD-reported external address that must not be published
	 * as this router's public address. The shared reserved-range policy is
	 * applied last so private, loopback, link-local, CGNAT, multicast,
	 * documentation, benchmark, NAT64 and IPv4-mapped/compatible forms are
	 * all refused consistently.
	 */
	inline UPnPExternalAddressClass ClassifyUPnPExternalAddress (std::string_view externalAddress)
	{
		const auto value = TrimUPnPValue (externalAddress);
		if (value.empty ()) return UPnPExternalAddressClass::Empty;
		boost::system::error_code ec;
		const auto address = boost::asio::ip::make_address (std::string (value), ec);
		if (ec) return UPnPExternalAddressClass::Invalid;
		if (address.is_v4 ())
		{
			const auto v4 = address.to_v4 ();
			const auto bytes = v4.to_bytes ();
			if (v4.is_unspecified ()) return UPnPExternalAddressClass::Unspecified;
			if (v4.is_loopback ()) return UPnPExternalAddressClass::Loopback;
			if (v4.is_multicast ()) return UPnPExternalAddressClass::Multicast;
			if (bytes[0] == 0) return UPnPExternalAddressClass::Reserved;
			if (bytes[0] == 10 || (bytes[0] == 172 && bytes[1] >= 16 && bytes[1] <= 31) || (bytes[0] == 192 && bytes[1] == 168))
				return UPnPExternalAddressClass::Private;
			if (bytes[0] == 100 && bytes[1] >= 64 && bytes[1] <= 127)
				return UPnPExternalAddressClass::CarrierGradeNat;
			if (bytes[0] == 169 && bytes[1] == 254) return UPnPExternalAddressClass::LinkLocal;
			// 198.18.0.0/15 benchmark range; checked explicitly here so
			// classification stays correct even if the shared table changes.
			if (bytes[0] == 198 && (bytes[1] & 0xfe) == 18) return UPnPExternalAddressClass::Reserved;
			if (i2p::util::net::IsInReservedRange (address)) return UPnPExternalAddressClass::Reserved;
			return UPnPExternalAddressClass::Public;
		}
		const auto v6 = address.to_v6 ();
		const auto bytes = v6.to_bytes ();
		if (v6.is_unspecified ()) return UPnPExternalAddressClass::Unspecified;
		if (v6.is_loopback ()) return UPnPExternalAddressClass::Loopback;
		if (v6.is_multicast ()) return UPnPExternalAddressClass::Multicast;
		if (bytes[0] == 0xfe && (bytes[1] & 0xc0) == 0x80) return UPnPExternalAddressClass::LinkLocal;
		if ((bytes[0] & 0xfe) == 0xfc) return UPnPExternalAddressClass::Private;
		if (v6.is_v4_mapped ()) return UPnPExternalAddressClass::Ipv4Mapped;
		bool zeroPrefix = true;
		for (size_t i = 0; i < 12; ++i)
		{
			if (bytes[i] != 0)
			{
				zeroPrefix = false;
				break;
			}
		}
		if (zeroPrefix) return UPnPExternalAddressClass::Ipv4Compatible;
		// NAT64 well-known 64:ff9b::/96 and local-use 64:ff9b:1::/48.
		if (bytes[0] == 0x00 && bytes[1] == 0x64 && bytes[2] == 0xff && bytes[3] == 0x9b)
			return UPnPExternalAddressClass::Nat64;
		if (i2p::util::net::IsInReservedRange (address)) return UPnPExternalAddressClass::Reserved;
		return UPnPExternalAddressClass::Public;
	}

	inline bool IsPubliclyRoutableUPnPExternalAddress (std::string_view externalAddress)
	{
		return ClassifyUPnPExternalAddress (externalAddress) == UPnPExternalAddressClass::Public;
	}

	enum class UPnPMappingDecision : uint8_t
	{
		AddNew = 0,
		RenewOwned,
		ChooseAlternateExternalPort,
		RefuseConflict
	};

	inline UPnPMappingDecision DecideUPnPMapping (bool existingMappingFound, std::string_view existingClient,
		std::string_view existingPort, std::string_view ourAddress, std::string_view ourPort,
		bool alternatePortAvailable)
	{
		if (!existingMappingFound) return UPnPMappingDecision::AddNew;
		if (IsOwnUPnPMapping (existingClient, existingPort, ourAddress, ourPort))
			return UPnPMappingDecision::RenewOwned;
		return alternatePortAvailable ? UPnPMappingDecision::ChooseAlternateExternalPort
									  : UPnPMappingDecision::RefuseConflict;
	}

	inline std::optional<uint16_t> SelectUPnPExternalPort (uint16_t internalPort, size_t attempt) noexcept
	{
		if (internalPort == 0 || attempt >= UPNP_MAX_EXTERNAL_PORT_ATTEMPTS) return std::nullopt;
		if (attempt == 0) return internalPort;
		constexpr uint32_t minPort = UPNP_MIN_ALTERNATE_EXTERNAL_PORT;
		constexpr uint32_t maxPort = 65535;
		constexpr uint32_t span = maxPort - minPort + 1;
		const uint32_t base = internalPort >= minPort ? internalPort : (minPort - 1);
		const uint32_t attemptOffset = static_cast<uint32_t> (attempt);
		const uint32_t offset = (base - (minPort - 1) + attemptOffset - 1) % span;
		return static_cast<uint16_t> (minPort + offset);
	}

	enum class UPnPMappingResult : uint8_t
	{
		Success = 0,
		ConflictInMappingEntry,
		PermanentLeaseUnsupported,
		Failed
	};

	inline UPnPMappingResult ClassifyUPnPMappingResult (int error) noexcept
	{
		if (error == 0) return UPnPMappingResult::Success;
		if (error == UPNP_MAPPING_CONFLICT_ERROR) return UPnPMappingResult::ConflictInMappingEntry;
		if (error == UPNP_MAPPING_PERMANENT_LEASE_ERROR) return UPnPMappingResult::PermanentLeaseUnsupported;
		return UPnPMappingResult::Failed;
	}

	enum class UPnPRevalidationDecision : uint8_t
	{
		KeepCurrent = 0,
		Rediscover
	};

	inline bool UPnPSecondsElapsed (uint64_t nowSeconds, uint64_t sinceSeconds, uint64_t intervalSeconds) noexcept
	{
		if (sinceSeconds == 0) return true;
		if (nowSeconds < sinceSeconds) return false;
		return nowSeconds - sinceSeconds >= intervalSeconds;
	}

	inline UPnPRevalidationDecision DecideUPnPRevalidation (bool hasValidIGD, bool mappingFailed, uint64_t nowSeconds,
		uint64_t lastDiscoveryAttemptSeconds, uint64_t lastDiscoverySuccessSeconds) noexcept
	{
		if (!hasValidIGD)
			return UPnPSecondsElapsed (nowSeconds, lastDiscoveryAttemptSeconds, UPNP_REDISCOVERY_COOLDOWN_SECONDS)
				? UPnPRevalidationDecision::Rediscover
				: UPnPRevalidationDecision::KeepCurrent;
		if (UPnPSecondsElapsed (nowSeconds, lastDiscoverySuccessSeconds, UPNP_REDISCOVERY_INTERVAL_SECONDS))
			return UPnPRevalidationDecision::Rediscover;
		if (mappingFailed
			&& UPnPSecondsElapsed (nowSeconds, lastDiscoveryAttemptSeconds, UPNP_REDISCOVERY_COOLDOWN_SECONDS))
			return UPnPRevalidationDecision::Rediscover;
		return UPnPRevalidationDecision::KeepCurrent;
	}

	struct UPnPOwnedMapping
	{
		UPnPProtocol protocol = UPnPProtocol::Udp;
		uint16_t externalPort = 0;
		uint16_t internalPort = 0;
		std::array<char, 16> internalHost { };
	};

	inline std::string_view UPnPOwnedMappingHost (const UPnPOwnedMapping & mapping) noexcept
	{
		size_t length = 0;
		while (length < mapping.internalHost.size () && mapping.internalHost[length] != '\0') ++length;
		return std::string_view (mapping.internalHost.data (), length);
	}

	// Bounded snapshot of mappings this process established or renewed.
	// Keys are (protocol, externalPort, internalHost, internalPort); a
	// foreign mapping is never recorded or deleted.
	class UPnPOwnedMappings
	{
	public:
		bool Record (UPnPProtocol protocol, uint16_t externalPort, std::string_view internalHost, uint16_t internalPort)
		{
			const auto host = TrimUPnPValue (internalHost);
			if (host.empty () || host.size () >= 16 || externalPort == 0 || internalPort == 0) return false;
			if (Contains (protocol, externalPort, host, internalPort)) return true;
			if (m_Count >= UPNP_MAX_OWNED_MAPPINGS) return false;
			auto & entry = m_Entries[m_Count++];
			entry.protocol = protocol;
			entry.externalPort = externalPort;
			entry.internalPort = internalPort;
			entry.internalHost.fill ('\0');
			for (size_t i = 0; i < host.size (); ++i) entry.internalHost[i] = host[i];
			return true;
		}

		bool Remove (UPnPProtocol protocol, uint16_t externalPort, std::string_view internalHost, uint16_t internalPort)
		{
			const auto host = TrimUPnPValue (internalHost);
			for (size_t i = 0; i < m_Count; ++i)
			{
				const auto & entry = m_Entries[i];
				if (entry.protocol == protocol && entry.externalPort == externalPort && entry.internalPort == internalPort
					&& UPnPOwnedMappingHost (entry) == host)
				{
					RemoveAt (i);
					return true;
				}
			}
			return false;
		}

		bool RemoveByTarget (UPnPProtocol protocol, std::string_view internalHost, uint16_t internalPort)
		{
			const auto host = TrimUPnPValue (internalHost);
			bool removed = false;
			size_t i = 0;
			while (i < m_Count)
			{
				const auto & entry = m_Entries[i];
				if (entry.protocol == protocol && entry.internalPort == internalPort
					&& UPnPOwnedMappingHost (entry) == host)
				{
					RemoveAt (i);
					removed = true;
				}
				else
					++i;
			}
			return removed;
		}

		bool Contains (UPnPProtocol protocol, uint16_t externalPort, std::string_view internalHost,
			uint16_t internalPort) const
		{
			const auto host = TrimUPnPValue (internalHost);
			for (size_t i = 0; i < m_Count; ++i)
			{
				const auto & entry = m_Entries[i];
				if (entry.protocol == protocol && entry.externalPort == externalPort && entry.internalPort == internalPort
					&& UPnPOwnedMappingHost (entry) == host)
					return true;
			}
			return false;
		}

		bool FindByTarget (UPnPProtocol protocol, std::string_view internalHost, uint16_t internalPort,
			uint16_t & externalPort) const
		{
			const auto host = TrimUPnPValue (internalHost);
			for (size_t i = 0; i < m_Count; ++i)
			{
				const auto & entry = m_Entries[i];
				if (entry.protocol == protocol && entry.internalPort == internalPort
					&& UPnPOwnedMappingHost (entry) == host)
				{
					externalPort = entry.externalPort;
					return true;
				}
			}
			return false;
		}

		size_t Size () const noexcept { return m_Count; }
		const UPnPOwnedMapping * At (size_t index) const noexcept
		{
			return index < m_Count ? &m_Entries[index] : nullptr;
		}
		void Clear () noexcept { m_Count = 0; }

	private:
		void RemoveAt (size_t index) noexcept
		{
			for (size_t i = index + 1; i < m_Count; ++i) m_Entries[i - 1] = m_Entries[i];
			--m_Count;
			m_Entries[m_Count] = UPnPOwnedMapping { };
		}

		std::array<UPnPOwnedMapping, UPNP_MAX_OWNED_MAPPINGS> m_Entries { };
		size_t m_Count = 0;
	};

	enum class UPnPStatusReason : uint8_t
	{
		None = 0,
		Stopped,
		Discovering,
		PublicAddress,
		Mapped,
		NotMapped,
		DiscoveryFailed,
		SameHostIGD,
		ExternalAddressUnavailable,
		InvalidExternalAddress,
		DoubleNat,
		MappingConflict,
		PermanentLeaseUnsupported,
		MappingFailed,
		MappingLimit,
		RediscoveryPending
	};

	struct UPnPPortStatus
	{
		bool present = false;
		bool mapped = false;
		UPnPProtocol protocol = UPnPProtocol::Udp;
		uint16_t internalPort = 0;
		uint16_t externalPort = 0;
		int error = 0;
		UPnPStatusReason reason = UPnPStatusReason::None;
	};

	struct UPnPStatus
	{
		bool enabled = false;
		bool mapped = false;
		int lastError = 0;
		UPnPStatusReason reason = UPnPStatusReason::None;
		UPnPExternalAddressClass externalAddressClass = UPnPExternalAddressClass::Unknown;
		uint8_t portCount = 0;
		uint8_t mappedPortCount = 0;
		std::array<UPnPPortStatus, UPNP_MAX_STATUS_PORTS> ports { };
	};

	inline void RecomputeUPnPStatus (UPnPStatus & status) noexcept
	{
		uint8_t count = 0;
		uint8_t mapped = 0;
		for (const auto & port : status.ports)
		{
			if (!port.present) continue;
			++count;
			if (port.mapped) ++mapped;
		}
		status.portCount = count;
		status.mappedPortCount = mapped;
		status.mapped = mapped != 0;
	}

	inline const UPnPPortStatus * FindUPnPPortStatus (const UPnPStatus & status, UPnPProtocol protocol,
		uint16_t internalPort) noexcept
	{
		for (const auto & port : status.ports)
		{
			if (port.present && port.protocol == protocol && port.internalPort == internalPort) return &port;
		}
		return nullptr;
	}

	inline bool RecordUPnPPortStatus (UPnPStatus & status, UPnPProtocol protocol, uint16_t internalPort,
		uint16_t externalPort, bool mapped, UPnPStatusReason reason, int error)
	{
		if (internalPort == 0) return false;
		UPnPPortStatus * slot = nullptr;
		for (auto & port : status.ports)
		{
			if (port.present && port.protocol == protocol && port.internalPort == internalPort)
			{
				slot = &port;
				break;
			}
		}
		if (!slot)
		{
			for (auto & port : status.ports)
			{
				if (!port.present)
				{
					slot = &port;
					break;
				}
			}
		}
		if (!slot)
		{
			for (auto & port : status.ports)
			{
				if (!port.mapped)
				{
					slot = &port;
					break;
				}
			}
		}
		if (!slot) slot = &status.ports[0];
		*slot = UPnPPortStatus { true, mapped, protocol, internalPort, externalPort, error, reason };
		status.lastError = error;
		RecomputeUPnPStatus (status);
		return true;
	}

	/// Process-wide observation from the single daemon mapper.
	/// 0 unavailable, 1 idle, 2 probing, 3 not mapped, 4 mapped.
#ifdef USE_UPNP
	inline std::atomic<uint64_t> mappingObservation { 1 };
#else
	inline std::atomic<uint64_t> mappingObservation { 0 };
#endif
	inline uint64_t MappingSeconds ()
	{
		return static_cast<uint64_t> (std::chrono::duration_cast<std::chrono::seconds> (
			std::chrono::steady_clock::now ().time_since_epoch ()).count ());
	}
}
}

#ifdef USE_UPNP
#include <atomic>
#include <string>
#include <thread>
#include <condition_variable>
#include <mutex>
#include <memory>

#include <miniupnpc/miniwget.h>
#include <miniupnpc/miniupnpc.h>
#include <miniupnpc/upnpcommands.h>
#include <miniupnpc/upnperrors.h>

#include <boost/asio.hpp>

namespace i2p
{
namespace transport
{
	const int UPNP_RESPONSE_TIMEOUT = 2000; // in milliseconds
	const int UPNP_PORT_FORWARDING_INTERVAL = 20; // in minutes

	enum
	{
		UPNP_IGD_NONE = 0,
		UPNP_IGD_VALID_CONNECTED = 1,
		UPNP_IGD_VALID_PRIVATE_IP = 2,
		UPNP_IGD_DISCONNECTED = 3,
		UPNP_IGD_INVALID = 4
	};

	class UPnP
	{
	public:
		UPnP ();
		~UPnP ();
		void Close ();

		void Start ();
		void Stop ();

	private:
		void Discover ();
		void Tick ();
		void ScheduleTick (std::chrono::seconds delay);
		bool PortMapping ();
		bool TryPortMapping (std::shared_ptr<i2p::data::RouterInfo::Address> address);
		void CloseMapping ();
		bool CloseMappingEntry (const UPnPOwnedMapping & mapping);

		void Run ();
		UPnPProtocol GetProtocol (std::shared_ptr<i2p::data::RouterInfo::Address> address) const;
		void SetPortResult (UPnPProtocol protocol, uint16_t internalPort, uint16_t externalPort, bool mapped,
			UPnPStatusReason reason, int error);
		void SetExternalAddressStatus (UPnPExternalAddressClass addressClass, UPnPStatusReason reason, int error);
		void SetDiscoveryFailure (int error, UPnPStatusReason reason);
		void SetReason (UPnPStatusReason reason);
		void PublishObservation (bool mapped);

	public:
		// Bounded administrative view: enabled, whether any per-port mapping
		// is currently believed to be installed, the last result code and
		// typed status plus bounded per-port details.
		UPnPStatus GetStatus () const;

	private:
		std::mutex m_LifecycleMutex;
		std::atomic<uint8_t> m_State;
		std::unique_ptr<std::thread> m_Thread;
		std::condition_variable m_Started;
		std::mutex m_StartedMutex;
		mutable std::mutex m_StatusMutex;
		mutable std::mutex m_MappingMutex;
		UPnPStatus m_Status;
		UPnPOwnedMappings m_OwnedMappings;
		uint64_t m_RunGeneration = 0;
		uint64_t m_LastDiscoveryAttemptSeconds = 0;
		uint64_t m_LastDiscoverySuccessSeconds = 0;
		bool m_LastMappingFailed = false;
		boost::asio::io_context m_Service;
		boost::asio::steady_timer m_Timer;
		bool m_upnpUrlsInitialized = false;
		struct UPNPUrls m_upnpUrls;
		struct IGDdatas m_upnpData;

		// For miniupnpc
		struct UPNPDev * m_Devlist = 0;
		char m_NetworkAddr[64] { };
		char m_externalIPAddress[40] { };
	};
}
}

#else // USE_UPNP
namespace i2p
{
namespace transport
{
	/* class stub */
	class UPnP
	{
	public:
		UPnP () { };
		~UPnP () { };
		void Start () { LogPrint (eLogWarning, "UPnP: this module was disabled at compile-time"); }
		void Stop () { };
		UPnPStatus GetStatus () const { return UPnPStatus { }; }
	};
}
}
#endif // USE_UPNP
#endif // __UPNP_H__

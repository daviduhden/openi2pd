/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: ClientContext.
 *
 * Declares the process-wide client context that owns destinations,
 * proxies, tunnel collections, the address book and optional
 * SAM/BOB/I2CP/torrent services. It exposes destination creation, key
 * loading and the tunnel configuration identifiers shared by the client
 * modules.
 *
 */

#ifndef CLIENT_CONTEXT_H__
#define CLIENT_CONTEXT_H__

#include <map>
#include <array>
#include <atomic>
#include <chrono>
#include <optional>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <set>
#include <utility>
#include <functional>
#include <span>
#include <mutex>
#include <thread>
#include <memory>
#include <algorithm>
#include <string>
#include <string_view>
#include <stdexcept>
#include <type_traits>
#include <boost/asio.hpp>
#include <boost/property_tree/ptree_fwd.hpp>
#include "Destination.h"
#include "ManagedTunnel.h"
#include "ApplicationRoute.h"
#include "I2PService.h"
#include "I2PTunnel.h"
#include "UDPTunnel.h"
#include "SAM.h"
#include "BOB.h"
#include "I2CP.h"
#include "AddressBook.h"
#include "TorrentsTunnel.h"
#include "TorrentsRPC.h"
#include "I18N_langs.h"

namespace i2p
{
namespace client
{
	const char I2P_TUNNELS_SECTION_TYPE[] = "type";
	const char I2P_TUNNELS_SECTION_TYPE_CLIENT[] = "client";
	const char I2P_TUNNELS_SECTION_TYPE_IRCCLIENT[] = "ircclient";
	const char I2P_TUNNELS_SECTION_TYPE_SOCKSIRC[] = "socksirc";
	const char I2P_TUNNELS_SECTION_TYPE_SERVER[] = "server";
	const char I2P_TUNNELS_SECTION_TYPE_HTTP[] = "http";
	const char I2P_TUNNELS_SECTION_TYPE_BIDIR[] = "httpbidirserver";
	const char I2P_TUNNELS_SECTION_TYPE_IRC[] = "irc";
	const char I2P_TUNNELS_SECTION_TYPE_STREAMR_CLIENT[] = "streamrclient";
	const char I2P_TUNNELS_SECTION_TYPE_STREAMR_SERVER[] = "streamrserver";
	const char I2P_TUNNELS_SECTION_TYPE_UDPCLIENT[] = "udpclient";
	const char I2P_TUNNELS_SECTION_TYPE_UDPSERVER[] = "udpserver";
	const char I2P_TUNNELS_SECTION_TYPE_SOCKS[] = "socks";
	const char I2P_TUNNELS_SECTION_TYPE_WEBSOCKS[] = "websocks";
	const char I2P_TUNNELS_SECTION_TYPE_CONNECT[] = "connectclient";
	const char I2P_TUNNELS_SECTION_TYPE_HTTPPROXY[] = "httpproxy";
	const char I2P_TUNNELS_SECTION_TYPE_TORRENTS[] = "torrents";
	const char I2P_CLIENT_TUNNEL_PORT[] = "port";
	const char I2P_CLIENT_TUNNEL_ADDRESS[] = "address";
	const char I2P_CLIENT_TUNNEL_DESTINATION[] = "destination";
	const char I2P_CLIENT_TUNNEL_KEYS[] = "keys";
	const char I2P_CLIENT_TUNNEL_GZIP[] = "gzip";
	const char I2P_CLIENT_TUNNEL_SIGNATURE_TYPE[] = "signaturetype";
	const char I2P_CLIENT_TUNNEL_CRYPTO_TYPE[] = "cryptotype";
	const char I2P_CLIENT_TUNNEL_DESTINATION_PORT[] = "destinationport";
	const char I2P_CLIENT_TUNNEL_MATCH_TUNNELS[] = "matchtunnels";
	const char I2P_CLIENT_TUNNEL_CONNECT_TIMEOUT[] = "connecttimeout";
	const char I2P_CLIENT_TUNNEL_KEEP_ALIVE_INTERVAL[] = "keepaliveinterval";
	const char I2P_CLIENT_TUNNEL_CLOSE_IDLE_TIME[] = "i2cp.closeIdleTime";
	const char I2P_CLIENT_TUNNEL_REDUCE_IDLE_TIME[] = "i2cp.reduceIdleTime";
	const char I2P_CLIENT_TUNNEL_NEW_DEST_ON_RESUME[] = "i2cp.newDestOnResume";
	const char I2P_SERVER_TUNNEL_HOST[] = "host";
	const char I2P_SERVER_TUNNEL_HOST_OVERRIDE[] = "hostoverride";
	const char I2P_SERVER_TUNNEL_I2P_HEADERS[] = "i2pheaders";
	const char I2P_SERVER_TUNNEL_PORT[] = "port";
	const char I2P_SERVER_TUNNEL_KEYS[] = "keys";
	const char I2P_SERVER_TUNNEL_SIGNATURE_TYPE[] = "signaturetype";
	const char I2P_SERVER_TUNNEL_INPORT[] = "inport";
	const char I2P_SERVER_TUNNEL_ACCESS_LIST[] = "accesslist";
	const char I2P_SERVER_TUNNEL_WHITE_LIST[] = "whitelist";
	const char I2P_SERVER_TUNNEL_FILTER_DEFINITION[] = "filterDefinition";
	const char I2P_SERVER_TUNNEL_LIMIT_ACTION[] = "limitAction";
	const char I2P_SERVER_TUNNEL_TARGET_FOR_PORT[] = "targetForPort.";
	const char I2P_SERVER_TUNNEL_SPOOFED_HOST[] = "spoofedHost.";
	const char I2P_SERVER_TUNNEL_DEFAULT_ACCEPTOR[] = "defaultacceptor";
	const char I2P_SERVER_TUNNEL_REJECT_INPROXY[] = "rejectInproxy";
	const char I2P_SERVER_TUNNEL_REJECT_REFERER[] = "rejectReferer";
	const char I2P_SERVER_TUNNEL_REJECT_USER_AGENTS[] = "rejectUserAgents";
	const char I2P_SERVER_TUNNEL_USER_AGENT_REJECT_LIST[] = "userAgentRejectList";
	const char I2P_SERVER_TUNNEL_POST_MAX[] = "postMax";
	const char I2P_SERVER_TUNNEL_DELAY_OPEN[] = "delayOpen";
	const char I2P_SERVER_TUNNEL_GZIP[] = "gzip";
	const char I2P_SERVER_TUNNEL_KEEPALIVE[] = "keepalive.i2p";
	const char I2P_SERVER_TUNNEL_WEBIRC_PASSWORD[] = "webircpassword";
	const char I2P_SERVER_TUNNEL_IRCSERVER_METHOD[] = "ircserver.method";
	const char I2P_SERVER_TUNNEL_IRCSERVER_CLOAK_KEY[] = "ircserver.cloakKey";
	const char I2P_SERVER_TUNNEL_IRCSERVER_FAKE_HOSTNAME[] = "ircserver.fakeHostname";
	const char I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_PASSWORD[] = "ircserver.webircPassword";
	const char I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_SPOOF_IP[] = "ircserver.webircSpoofIP";
	const char I2P_SERVER_TUNNEL_ADDRESS[] = "address";
	const char I2P_SERVER_TUNNEL_ENABLE_UNIQUE_LOCAL[] = "enableuniquelocal";
	const char I2P_SERVER_TUNNEL_SSL[] = "ssl";
	// Administrative lifecycle keys honoured by ReadTunnels.
	const char I2P_TUNNEL_NAME[] = "name";
	const char I2P_TUNNEL_ENABLE[] = "enable";
	const char I2P_TUNNEL_START_ON_LOAD[] = "startOnLoad";
	const char UDP_CLIENT_TUNNEL_DATAGRAM_VERSION[] = "datagramversion";
	const char UDP_TUNNEL_MAX_WINDOW[] = "maxwindow";
	const char TORRENTS_TUNNEL_KEYS[] = "keys";
	const char TORRENTS_TUNNEL_SIGNATURE_TYPE[] = "signaturetype";
	const char TORRENTS_TUNNEL_TORRENTS_DIR[] = "torrentsdir";
	const char TORRENTS_TUNNEL_TRACKERS[] = "trackers";
	const char TORRENTS_TUNNEL_RPC_PORT[] = "rpcport";
	const char TORRENTS_TUNNEL_RPC_PATH[] = "rpcpath";
	const char TORRENTS_TUNNEL_RPC_ADDRESS[] = "rpcaddress";
	const char TORRENTS_TUNNEL_RPC_AUTH[] = "rpcauth";
	const char TORRENTS_TUNNEL_RPC_USER[] = "rpcuser";
	const char TORRENTS_TUNNEL_RPC_PASS[] = "rpcpass";
	const char TORRENTS_TUNNEL_DHT[] = "dht";
	const char TORRENTS_TUNNEL_DHT_FILE[] = "dhtfile";

	constexpr int STOP_DESTINATIONS_TIMEOUT = 8; // in seconds
	constexpr size_t I2P_TUNNEL_SERVICE_NAME_MAX_LENGTH = 64;

	/// Local status row. The opaque ticket expires after two
	/// minutes and conveys no destination or service identifier.
	struct PoolInfo
	{
		std::string ticket;
		bool active, editable;
		i2p::tunnel::PoolShape shape;
	};

	// Administrative view of one configured client or server tunnel. Names
	// are unique across tunnels.conf and tunnels.d so the typed
	// StartTunnel and StopTunnel verbs have exactly one target.
	struct TunnelServiceInfo
	{
		std::string name;
		std::string kind; // client, httpproxy, socksproxy, server, http, irc
		// Server tunnels: the local destination in base32. Client tunnels:
		// the configured destination list, comma separated.
		std::string destination;
		// Client tunnels: the bound 127.0.0.1:&lt;port&gt;. Server tunnels:
		// i2p:&lt;inport&gt;, the port clients connect to.
		std::string localEndpoint;
		// Client tunnels: the configured destination list. Server tunnels:
		// the configured local host:port upstream.
		std::string target;
		bool running = false;
		size_t subscribers = 0;
		std::string ticket;
		bool controllable = false;
		/// Expiry only, computed from the listed service's signer.
		std::string offline = "online";
		/// Aggregate HTTP POST and PUT throttles. No peer labels.
		uint32_t postDenied = 0;
		/// Effective demand for a running client with idle thresholds.
		std::string demand { };
	};

	/// Closed set of built-in client protocol services controllable at runtime.
	enum class RuntimeService : uint8_t
	{
		Sam = 0,
		Bob,
		I2CP
	};

	/// Result of one idempotent runtime service transition.
	enum class RuntimeServiceTransition : uint8_t
	{
		Started = 0,
		Stopped,
		AlreadyRunning,
		AlreadyStopped,
		Failed
	};

	/// One service's running state and configured-at-boot state. Configured
	/// is informational; runtime changes never rewrite configuration.
	struct RuntimeServiceInfo
	{
		bool running = false;
		bool configured = false;
	};

	struct RuntimeServiceStates
	{
		RuntimeServiceInfo sam, bob, i2cp;
	};

	// Map legacy I2P Java tunnel type aliases to the canonical native
	// types: httpclient -> httpproxy, httpserver -> http,
	// sockstunnel -> socks, socksirctunnel -> socksirc and
	// ircserver -> irc. Every other value is returned unchanged.
	std::string NormalizeTunnelSectionType (std::string_view type);
	// Stable administrative service name: the configured `name=` value
	// when set, the INI section name otherwise and
	// `&lt;type&gt;://&lt;endpoint&gt;` as the last fallback for a
	// nameless section.
	std::string MakeTunnelServiceName (std::string_view configuredName, std::string_view sectionName,
		std::string_view type, std::string_view endpoint);
	// Rejects empty, over-long and control-character-bearing names.
	bool IsValidTunnelServiceName (std::string_view name);
	// `enable`/`startOnLoad` gate. Both default to true; a false `enable`
	// always wins so a disabled tunnel stays disabled regardless of
	// startOnLoad.
	bool ShouldStartTunnelOnLoad (bool enable, bool startOnLoad);

	// Tracks the configured service names of one configuration reload so a
	// duplicate is a configuration error instead of an ambiguous verb
	// target.
	class TunnelServiceNameRegistry
	{
	public:
		void Clear ();
		bool Register (std::string_view name);
		/// Release a retired service label under the registry lock.
		void Forget (const std::string & name);
		size_t Size () const;
		bool Contains (std::string_view name) const;

	private:
		mutable std::mutex m_Mutex;
		std::set<std::string> m_Names;
	};

	enum class TunnelChange
	{
		Keep,
		Add,
		Replace,
		Remove,
		Applied,
		Failed,
		Restored,
		RecoveryFailed
	};
	struct TunnelReloadReport
	{
		int32_t ticket = 0;
		bool preview = false;
		std::map<std::string, TunnelChange> entries;
	};

	/// The caller owns lifecycle serialization. Reserve publication
	/// storage before calling. The old object remains registered on
	/// failure so a failed rollback can be retried explicitly.
	template <typename Service> TunnelChange SwitchTunnel (Service * previous, Service & candidate, bool enable)
	{
		const bool restore = previous && previous->IsRunning ();
		if (restore)
		{
			try
			{
				previous->Stop ();
			}
			catch (...)
			{
				return TunnelChange::RecoveryFailed;
			}
			if (previous->IsRunning ()) return TunnelChange::RecoveryFailed;
		}
		std::shared_ptr<ClientDestination> previousDestination;
		bool releasedPreviousDestination = false;
		if constexpr (std::is_base_of_v<I2PService, Service>)
		{
			// A persistent identity is shared by the old and candidate
			// listeners. Release the old listener's reference before starting
			// the candidate so delayOpen can suspend an exclusive destination.
			if (previous)
			{
				previousDestination = previous->GetLocalDestination ();
				if (previousDestination && previousDestination == candidate.GetLocalDestination ())
				{
					previous->SetLocalDestination (nullptr);
					releasedPreviousDestination = true;
				}
			}
		}
		const auto restorePreviousDestination = [&]
		{
			if constexpr (std::is_base_of_v<I2PService, Service>)
			{
				if (!releasedPreviousDestination || !previous) return;
				try
				{
					previous->SetLocalDestination (previousDestination);
					releasedPreviousDestination = false;
				}
				catch (...)
				{
				}
			}
		};
		try
		{
			if (enable)
			{
				candidate.Start ();
				if (!candidate.IsRunning ()) throw std::runtime_error ("Tunnel startup failed");
			}
			return TunnelChange::Applied;
		}
		catch (...)
		{
			try
			{
				candidate.Stop ();
				if (candidate.IsRunning ())
				{
					restorePreviousDestination ();
					return TunnelChange::RecoveryFailed;
				}
			}
			catch (...)
			{
				restorePreviousDestination ();
				return TunnelChange::RecoveryFailed;
			}
		}
		restorePreviousDestination ();
		if (!restore) return TunnelChange::Failed;
		try
		{
			previous->Start ();
			if (previous->IsRunning ()) return TunnelChange::Restored;
		}
		catch (...)
		{
		}
		// A second listener may fail before IsRunning becomes true.
		// Always compensate the partially restored generation.
		try
		{
			previous->Stop ();
		}
		catch (...)
		{
		}
		return TunnelChange::RecoveryFailed;
	}

	/// Owns the client destination registry and configured client
	/// services. Registry snapshots retain shared objects after the lock
	/// is released, but do not guarantee that those objects are still
	/// running. Lifecycle changes stop services outside registry locks
	/// because shutdown can re-enter them.
	class ClientContext
	{
	public:
		ClientContext ();
		~ClientContext ();

		void Start ();
		void Stop ();

		/// Serialize changes with SIGHUP, JNI and service control.
		/// A nonzero preview must still match the full input.
		/// False includes partial changes.
		bool ReloadConfig (int32_t expected = 0);
		/// Parse without touching any service. The returned ticket
		/// is single-use, with zero indicating a rejected snapshot.
		int32_t PreviewTunnelReload ();
		/// Copy only the reviewed service names and outcomes.
		TunnelReloadReport GetTunnelReloadReport () const;
		/// Load managed profiles once after data directory
		/// initialization and before starting any services.
		/// An unsafe file disables editing until restart.
		void LoadManagedProfiles ();
		/// Return canonical profile records without any key bytes.
		/// The caller owns the snapshot. At most 128 are live.
		std::vector<std::string> ManagedProfiles () const;
		/// Persist a versioned draft without restarting services.
		/// False also covers ambiguous storage acknowledgments.
		bool SaveManagedProfile (std::string_view draft);
		/// Retire the exact reviewed record. Never delete an
		/// identity. On ambiguous storage failure return false,
		/// stop unless the old record is still readable, and
		/// require a restart before further profile changes.
		bool RetireManagedProfile (std::string_view record);

		std::shared_ptr<ClientDestination> GetSharedLocalDestination () const
		{
			std::lock_guard<std::mutex> l (m_DestinationsMutex);
			return m_SharedLocalDestination;
		};
		/// Factory overloads return the registered winner for an identity.
		/// Selection and Start are serialized across factory callers; Start
		/// runs without the registry mutex. An existing winner keeps its
		/// service and configuration. Initialization exceptions propagate and
		/// can leave a registered entry; Stop/reload need separate exclusion.
		std::shared_ptr<ClientDestination> CreateNewLocalDestination (bool isPublic = false, // transient
			i2p::data::SigningKeyType sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
			i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL,
			const i2p::util::Mapping * params = nullptr); // used by SAM only
		std::shared_ptr<ClientDestination> CreateNewLocalDestination (boost::asio::io_context & service,
			bool isPublic = false, i2p::data::SigningKeyType sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
			i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL,
			const i2p::util::Mapping * params = nullptr); // same as previous but on external io_service
		std::shared_ptr<ClientDestination> CreateNewLocalDestination (
			const i2p::data::PrivateKeys & keys, bool isPublic = true, const i2p::util::Mapping * params = nullptr);
		std::shared_ptr<ClientDestination> CreateNewLocalDestination (boost::asio::io_context & service,
			const i2p::data::PrivateKeys & keys, bool isPublic = true,
			const i2p::util::Mapping * params = nullptr); // same as previous but on external io_service
		std::shared_ptr<ClientDestination> CreateNewMatchedTunnelDestination (
			const i2p::data::PrivateKeys & keys, const std::string & name, const i2p::util::Mapping * params = nullptr);
		/// Remove and stop the exact registered destination object, including
		/// when its map key has been replaced. An unregistered object is
		/// ignored.
		void DeleteLocalDestination (std::shared_ptr<ClientDestination> destination);
		/// Atomically change a registered map key. An occupied target or
		/// missing source returns false without removing either entry.
		/// Allocation failure propagates while preserving the old key.
		bool ReplaceLocalDestinationHash (
			const i2p::data::IdentHash & oldIdentHash, const i2p::data::IdentHash & newIdentHash);
		std::shared_ptr<ClientDestination> FindLocalDestination (const i2p::data::IdentHash & destination) const;
		/// Load destination keys or generate a transient identity.
		/// Only absent operator-named files support create-only
		/// publication on first use without delegated storage.
		/// Invalid or unreadable ordinary files return false.
		/// Managed identities require a complete private read
		/// through the selected storage backend. Missing or
		/// unsafe managed inputs throw. Invalid keys return false.
		bool LoadPrivateKeys (i2p::data::PrivateKeys & keys, std::string_view filename,
			i2p::data::SigningKeyType sigType = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519,
			i2p::data::CryptoKeyType cryptoType = i2p::data::CRYPTO_KEY_TYPE_ELGAMAL);

		AddressBook & GetAddressBook () { return m_AddressBook; };
		const BOBCommandChannel * GetBOBCommandChannel () const
		{
			return m_PublishedBobChannel.load (std::memory_order_acquire);
		};
		const SAMBridge * GetSAMBridge () const { return m_PublishedSamBridge.load (std::memory_order_acquire); };
		const I2CPServer * GetI2CPServer () const { return m_PublishedI2CPServer.load (std::memory_order_acquire); };
		/// Borrow only while a service is published running. A runtime
		/// stopped generation stays retired until a full Stop() or
		/// ClientContext destruction so a concurrent raw getter cannot
		/// observe freed memory; the daemon joins its progress monitor
		/// before entering a full Stop().
		boost::asio::io_context * SAMExecutor ()
		{
			auto * service = m_PublishedSamBridge.load (std::memory_order_acquire);
			return service ? &service->GetService () : nullptr;
		}
		boost::asio::io_context * I2CPExecutor ()
		{
			auto * service = m_PublishedI2CPServer.load (std::memory_order_acquire);
			return service ? &service->GetService () : nullptr;
		}

		/// Snapshot running and configured-at-boot state without taking the
		/// lifecycle lock, so a slow stop cannot block status reads.
		RuntimeServiceStates GetRuntimeServiceStates () const;
		/// Start or stop one built-in service for this run only. Serialized
		/// with ReloadConfig and tunnel lifecycle by m_TunnelLifecycle.
		/// Does not modify configuration. On failure `error` receives a
		/// bounded non-secret description and the prior state is preserved.
		RuntimeServiceTransition SetRuntimeService (RuntimeService service, bool enabled, std::string & error);

		// --- administrative tunnel inventory and lifecycle
		// ------------------- Legacy TCP and Streamr service inventory.
		// UDP requires a ticket. Returns copies; callers never hold a
		// ClientContext lock.
		std::vector<TunnelServiceInfo> GetTunnelServices () const;
		/// Sorted full inventory. Tickets authorize one operation on
		/// the observed owner and state, never on a successor.
		std::vector<TunnelServiceInfo> TunnelInventory ();
		/// Return an opaque listener generation only on an exact match.
		std::string ApplicationRouteTicket (const i2p::app::ApplicationRoute & route);

		/// Inspect "main" or a current tunnel ticket. Returns
		/// ticket|enabled|plain|encoded. An edit requires the
		/// returned ticket, consumes it and returns "ok". Stale
		/// tickets and unsupported services return empty.
		std::string HTTPCompressionState (std::string_view target, std::optional<bool> edit = { });

		/// Read effective User-Agent IDs under the service lifecycle
		/// lock. A route edit consumes a current proxy ticket.
		/// Return ticket|i2p-profile|exit-profile, "ok" or empty.
		std::string HTTPAgentState (
			std::string_view target, std::string_view route = { }, std::string_view profile = { });

		/// Up to 64 registered destination pools per page. Offsets
		/// are for navigation only and never authorize mutation.
		std::vector<PoolInfo> PoolInventory (size_t offset = 0, size_t limit = 64);
		/// Bind an exact eligible shape to a fresh one-use ticket.
		/// An empty result means refusal. No builds are changed.
		std::string PreviewPool (std::string_view ticket, i2p::tunnel::PoolShape desired);
		/// Apply the reviewed runtime shape to future builds only.
		/// False includes stale, expired and already used previews.
		bool ApplyPool (std::string_view ticket);
		/// A stale ticket or non-TLS service returns an empty digest.
		/// No certificate or private key bytes cross this boundary.
		i2p::data::TrustEntry ListenerCertificate (std::string_view ticket);
		/// Review the fixed listener pair on the admin thread.
		/// Return 32 hex ticket characters and the public leaf
		/// digest (64 hex), or empty on failure. No key is cached.
		std::string PreviewListenerTLS (std::string_view ticket);
		/// Consume a review within 120 s. Recheck the file pair,
		/// owner and active context under the lifecycle barrier.
		/// Failure leaves the existing context in place.
		bool ApplyListenerTLS (std::string_view review);
		/// Inspect an existing server instance without probing it.
		/// Stale tickets return an empty result.
		std::string BackendTLSStatus (std::string_view ticket);
		/// Return online (no delegation), valid, soon (30 days),
		/// urgent (11 minutes) or expired for a current ticket.
		/// A requested refresh is coalesced and never waits for I/O.
		/// The result describes the current signer before refresh.
		/// Empty rejects stale tickets and unavailable refreshes.
		std::string OfflineStatus (std::string_view ticket, bool refresh = false);
		/// Compare UTC seconds without unsigned deadline wraparound.
		static std::string_view OfflineState (uint32_t expiry, uint64_t now) noexcept;
		/// Serialize a reviewed action with reload and consume the
		/// ticket on admission. False also covers stale tickets.
		bool SetTunnelState (std::string_view ticket, bool start);
		enum class TunnelAction
		{
			Start,
			Stop,
			Restart
		};
		/// Execute up to 16 distinct reviewed tickets in order. A
		/// result byte is a (applied), s (stale or ineligible) or
		/// f (failed). Invalid sets return empty without mutation.
		/// Shared UDP destinations require all current members and
		/// distinct nonzero ports. Admission is per group, execution
		/// outcomes are per member. No group rollback is implied.
		std::string ApplyTunnelBatch (std::span<const std::string_view> tickets, TunnelAction action);
		// Start or stop one configured tunnel by its unique service name.
		// Both are idempotent (starting a running tunnel succeeds without a
		// second bind) and never touch another tunnel that shares a
		// destination. `error` receives a non-secret description when the
		// call fails.
		bool StartTunnel (std::string_view name, std::string & error);
		bool StopTunnel (std::string_view name, std::string & error);

		std::vector<std::shared_ptr<DatagramSessionInfo>> GetForwardInfosFor (const i2p::data::IdentHash & destination);

		// i18n
		std::shared_ptr<const i2p::i18n::Locale> GetLanguage () { return m_Language; };
		void SetLanguage (const std::shared_ptr<const i2p::i18n::Locale> language) { m_Language = language; };

	private:
		friend struct TunnelInventoryTestAccess;
		friend struct AddressBookCadenceTestAccess;
		friend struct RuntimeServiceTestAccess;
		friend class I2PService;
		friend struct IdleIdentityTestAccess;
		/// The caller owns an active idle-resume operation. No stream
		/// callback or filesystem operation may run under the registry lock.
		bool CommitIdleIdentity (const std::shared_ptr<ClientDestination> & destination,
			const ClientDestination::IdleReplacement & replacement);
		static constexpr size_t MAX_RETIRED_RUNTIME_SERVICES = 8;
		RuntimeServiceTransition StartSamRuntime (std::string & error);
		RuntimeServiceTransition StopSamRuntime (std::string & error);
		RuntimeServiceTransition StartBobRuntime (std::string & error);
		RuntimeServiceTransition StopBobRuntime (std::string & error);
		RuntimeServiceTransition StartI2CPRuntime (std::string & error);
		RuntimeServiceTransition StopI2CPRuntime (std::string & error);
		struct ServiceAdapter
		{
			TunnelServiceInfo info;
			std::shared_ptr<void> owner;
			std::function<bool (bool)> set;
			std::shared_ptr<ClientDestination> udp { };
			std::weak_ptr<void> generation { };
			uint16_t port = 0;
			size_t members = 0;
			bool renew = false;
		};
		struct ServiceTicket
		{
			std::weak_ptr<void> owner;
			bool running = false;
			std::string token;
			std::weak_ptr<ClientDestination> udp { };
			std::weak_ptr<void> generation { };
			size_t members = 0;
			bool controllable = false;

			// The registry snapshot owns the live object. Compare both
			// control block and stored pointer to reject replacement
			// owners as well as a different alias of the same owner.
			template <typename T> bool Matches (const std::shared_ptr<T> & instance, bool active) const noexcept
			{
				if (!instance || running != active || owner.owner_before (instance) || instance.owner_before (owner))
					return false;
				const auto expected = owner.lock ();
				return expected && expected.get () == instance.get ();
			}
		};
		std::map<std::string, ServiceTicket> m_ServiceTickets;
		ServiceTicket m_DefaultHTTPTicket;
		struct TLSReview
		{
			std::string service;
			std::weak_ptr<TunnelListenerTLS> identity;
			std::array<uint8_t, 32> chain;
			std::chrono::steady_clock::time_point expires;
		};
		std::map<std::string, TLSReview, std::less<>> m_TLSReviews;
		// Caller holds m_TunnelLifecycle.
		std::shared_ptr<I2PClientTunnel> FindTLSListener (std::string_view ticket);
		std::vector<ServiceAdapter> CollectServices (bool extended) const;
		std::vector<ServiceAdapter> TicketedServices ();
		boost::property_tree::ptree ManagedSections () const;
		bool ReadTunnels (bool reload = false, bool preview = false, int32_t expected = 0);
		void ApplyTunnelSections (boost::property_tree::ptree & pt,
			int & numClientTunnels, int & numServerTunnels, bool managed = false);
		void ReadHttpProxy ();
		void ReadSocksProxy ();
		// take the proxy out under the lock, so it can be stopped without
		// holding it
		std::shared_ptr<I2PService> DetachHttpProxy ();
		std::shared_ptr<I2PService> DetachSocksProxy ();
		template <typename Section, typename Type>
		std::string GetI2CPOption (const Section & section, const std::string & name, const Type & value) const;
		template <typename Section>
		std::string GetI2CPStringOption (const Section & section, const std::string & name,
			const std::string & value) const; // GetI2CPOption with string default value
		template <typename Section>
		void ReadI2CPOptionsGroup (
			const Section & section, const std::string & group, i2p::util::Mapping & options) const;
		template <typename Section>
		void ReadI2CPOptions (
			const Section & section, bool isServer, i2p::util::Mapping & options) const; // for tunnels
		void ReadI2CPOptionsFromConfig (
			const std::string & prefix, i2p::util::Mapping & options) const; // proxy/shared config prefixes
		/// Parse and validate `ircserver.*` plus the legacy `webircpassword`
		/// for one IRC server-tunnel section. Secret values never reach a
		/// diagnostic; invalid values throw std::invalid_argument.
		IRCServerOptions ReadIRCServerOptions (const boost::property_tree::ptree & section) const;

		void RemoveAbsentTunnels ();

		void CreateNewSharedLocalDestination ();
		/// Publish and start the registry winner, serializing factory starts.
		/// Start runs outside the registry lock. This does not serialize Stop.
		std::shared_ptr<ClientDestination> AddLocalDestination (std::shared_ptr<ClientDestination> localDestination,
			const i2p::util::Mapping * params, const i2p::data::PrivateKeys * keys = nullptr);

#ifndef NO_TORRENTS
		/// The startup owner publishes a new listener only after adding
		/// its first route. An existing port requires the same address.
		std::shared_ptr<i2p::torrents::TorrentsRPCServer> PrepareTorrentsRPCServer (
			const boost::property_tree::ptree & section, const std::shared_ptr<i2p::torrents::TorrentsTunnel> & tunnel,
			bool auth);
#endif

	private:
		mutable std::mutex m_DestinationsMutex;
		// Registry before pool locks. No ticket owns a destination.
		using PoolClock = std::chrono::steady_clock;
		struct PoolTicket
		{
			i2p::data::IdentHash key;
			std::weak_ptr<ClientDestination> owner;
			std::weak_ptr<i2p::tunnel::TunnelPool> pool;
			uint64_t generation;
			PoolClock::time_point expires;
			std::optional<i2p::tunnel::PoolShape> desired;
		};
		std::map<std::string, PoolTicket, std::less<>> m_PoolTickets;
		void RevokePoolLocked (const i2p::data::IdentHash & key);
		ClientDestination * ResolvePoolLocked (const PoolTicket & record) const;
		// Factory publication/start lock precedes m_DestinationsMutex.
		std::mutex m_DestinationCreationMutex;
		std::map<i2p::data::IdentHash, std::shared_ptr<ClientDestination>> m_Destinations;
		std::shared_ptr<ClientDestination> m_SharedLocalDestination;

		// ReadI2CPOptions is const but resolves literal .i2p peer-list names
		// against the local index (no resolver query or clearnet lookup).
		mutable AddressBook m_AddressBook;

		mutable std::mutex m_ProxyMutex;
		std::shared_ptr<I2PService> m_HttpProxy, m_SocksProxy;
		std::map<boost::asio::ip::tcp::endpoint, std::shared_ptr<I2PService>>
			m_ClientTunnels; // local endpoint -> tunnel
		std::map<std::pair<i2p::data::IdentHash, int>, std::shared_ptr<I2PServerTunnel>>
			m_ServerTunnels; // <destination,port> -> tunnel

		mutable std::mutex m_ForwardsMutex;
		std::map<std::string, std::shared_ptr<StreamrTunnel>, std::less<>> m_StreamrTunnels;
		std::map<boost::asio::ip::udp::endpoint, std::shared_ptr<I2PUDPClientTunnel>>
			m_ClientForwards; // local endpoint -> udp tunnel
		std::map<std::pair<i2p::data::IdentHash, int>, std::shared_ptr<I2PUDPServerTunnel>>
			m_ServerForwards; // <destination,port> -> udp tunnel

		TunnelServiceNameRegistry m_ServiceNames;
		std::map<std::string, ManagedTunnel> m_Managed;
		// A scan cannot resolve ambiguous writes in a live
		// generation. Stop must first revoke service ownership.
		enum class ManagedState
		{
			Unloaded,
			Ready,
			Uncertain
		};
		ManagedState m_ManagedState = ManagedState::Unloaded;
		std::map<std::string, std::string> m_ManagedOwners;
		// The daemon owner alone touches stamps. They cover
		// credential-bearing fields and never cross IPC or logs.
		using SectionStamp = std::array<unsigned char, 32>;
		using Sections = std::map<std::string, SectionStamp>;
		// Keep the last published configuration distinct from
		// recovery state. A failed restoration requires a fresh
		// activation even when the file returns to the old digest.
		struct ActiveSection
		{
			SectionStamp stamp;
			bool needsRecovery = false;
			bool Matches (const SectionStamp & candidate) const noexcept
			{
				return !needsRecovery && stamp == candidate;
			}
		};
		std::map<std::string, ActiveSection> m_ActiveSections;
		Sections m_PreviewSections;
		std::map<std::string, std::string> m_TunnelTypes;
		int32_t m_NextPreview = 0;
		// SIGHUP and direct JNI calls can overlap the admin queue.
		// Always take lifecycle before registry and report locks.
		struct OfflineRegistry;
		std::shared_ptr<OfflineRegistry> m_Offline;
		std::mutex & m_TunnelLifecycle;
		std::jthread m_OfflineReader;
		void StopOfflineReader ();
		template <typename Service>
		void WatchOffline (
			const std::string & name, const std::string & leaf, const std::shared_ptr<Service> & service);
		mutable std::mutex m_ReportMutex;
		TunnelReloadReport m_Report;
		bool m_Reloading = false;
		bool m_ApplyFailure = false;

#ifndef NO_TORRENTS
		std::unordered_map<i2p::data::IdentHash, std::shared_ptr<i2p::torrents::TorrentsTunnel>>
			m_TorrentsTunnels; // local destination -> torrents tunnel
		// Disabled torrent engines have no runtime start verb. Keep
		// status rows without acquiring keys or storage authority.
		std::vector<std::shared_ptr<TunnelServiceInfo>> m_DisabledTorrents;
		mutable std::mutex m_TorrentsTunnelsMutex;
		std::unordered_map<uint16_t, std::shared_ptr<i2p::torrents::TorrentsRPCServer>> m_TorrentsRPCServers;
#endif

		// Published running pointers are atomic so status/metrics readers do
		// not race pointer replacement. Runtime stopped generations stay
		// retired (bounded count) until full Stop()/destruction to preserve
		// raw getter lifetime safety.
		std::atomic<SAMBridge *> m_PublishedSamBridge { nullptr };
		std::atomic<BOBCommandChannel *> m_PublishedBobChannel { nullptr };
		std::atomic<I2CPServer *> m_PublishedI2CPServer { nullptr };
		std::unique_ptr<SAMBridge> m_SamBridge;
		std::unique_ptr<BOBCommandChannel> m_BOBCommandChannel;
		std::unique_ptr<I2CPServer> m_I2CPServer;
		std::array<std::unique_ptr<SAMBridge>, MAX_RETIRED_RUNTIME_SERVICES> m_RetiredSamBridges { };
		std::array<std::unique_ptr<BOBCommandChannel>, MAX_RETIRED_RUNTIME_SERVICES> m_RetiredBobChannels { };
		std::array<std::unique_ptr<I2CPServer>, MAX_RETIRED_RUNTIME_SERVICES> m_RetiredI2CPServers { };
		size_t m_RetiredSamCount = 0, m_RetiredBobCount = 0, m_RetiredI2CPCount = 0;

		// i18n
		std::shared_ptr<const i2p::i18n::Locale> m_Language;

	public:
		// for HTTP; thread-safe snapshot, safe to iterate without holding any
		// lock
		std::vector<std::pair<i2p::data::IdentHash, std::shared_ptr<ClientDestination>>> GetDestinationsList () const
		{
			std::lock_guard<std::mutex> l (m_DestinationsMutex);
			return std::vector<std::pair<i2p::data::IdentHash, std::shared_ptr<ClientDestination>>> (
				m_Destinations.begin (), m_Destinations.end ());
		}
		// Legacy reference accessors. They are kept for source compatibility
		// with the read-only admin/TUI consumers, but a returned reference is
		// not safe while ReloadConfig()/Stop() can run. New code must use the
		// snapshot methods below, which copy under the corresponding mutex.
		const decltype (m_ClientTunnels) & GetClientTunnels () const { return m_ClientTunnels; };
		const decltype (m_ServerTunnels) & GetServerTunnels () const { return m_ServerTunnels; };
		const decltype (m_ClientForwards) & GetClientForwards () const { return m_ClientForwards; }
		const decltype (m_ServerForwards) & GetServerForwards () const { return m_ServerForwards; }

		std::vector<std::pair<boost::asio::ip::tcp::endpoint, std::shared_ptr<I2PService>>>
		GetClientTunnelsSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_ProxyMutex);
			return { m_ClientTunnels.begin (), m_ClientTunnels.end () };
		}
		std::vector<std::pair<std::pair<i2p::data::IdentHash, int>, std::shared_ptr<I2PServerTunnel>>>
		GetServerTunnelsSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_ProxyMutex);
			return { m_ServerTunnels.begin (), m_ServerTunnels.end () };
		}
		std::vector<std::pair<boost::asio::ip::udp::endpoint, std::shared_ptr<I2PUDPClientTunnel>>>
		GetClientForwardsSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_ForwardsMutex);
			return { m_ClientForwards.begin (), m_ClientForwards.end () };
		}
		std::vector<std::pair<std::pair<i2p::data::IdentHash, int>, std::shared_ptr<I2PUDPServerTunnel>>>
		GetServerForwardsSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_ForwardsMutex);
			return { m_ServerForwards.begin (), m_ServerForwards.end () };
		}
#ifndef NO_TORRENTS
		// Stable, sorted copy of activated torrent tunnels. Callers
		// iterate this without holding any ClientContext lock; the TUI
		// tunnel index is an index into this vector.
		std::vector<std::shared_ptr<i2p::torrents::TorrentsTunnel>> GetTorrentsTunnelsSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_TorrentsTunnelsMutex);
			std::vector<std::shared_ptr<i2p::torrents::TorrentsTunnel>> snapshot;
			snapshot.reserve (m_TorrentsTunnels.size ());
			for (const auto & it : m_TorrentsTunnels)
				if (it.second) snapshot.push_back (it.second);
			std::sort (snapshot.begin (), snapshot.end (),
				[] (const auto & first, const auto & second)
				{
					auto firstName = std::string_view (first->GetName ());
					auto secondName = std::string_view (second->GetName ());
					if (firstName != secondName) return firstName < secondName;
					return first.get () < second.get ();
				});
			return snapshot;
		}
		// Legacy reference accessor; see the tunnel accessors above.
		const decltype (m_TorrentsRPCServers) & GetTorrentsRPCServers () const { return m_TorrentsRPCServers; }
		std::vector<std::shared_ptr<i2p::torrents::TorrentsRPCServer>> GetTorrentsRPCServersSnapshot () const
		{
			std::lock_guard<std::mutex> l (m_TorrentsTunnelsMutex);
			std::vector<std::shared_ptr<i2p::torrents::TorrentsRPCServer>> snapshot;
			snapshot.reserve (m_TorrentsRPCServers.size ());
			for (const auto & item : m_TorrentsRPCServers)
				if (item.second) snapshot.push_back (item.second);
			return snapshot;
		}
#endif
		std::shared_ptr<const I2PService> GetHttpProxy () const
		{
			std::lock_guard<std::mutex> l (m_ProxyMutex);
			return m_HttpProxy;
		}
		std::shared_ptr<const I2PService> GetSocksProxy () const
		{
			std::lock_guard<std::mutex> l (m_ProxyMutex);
			return m_SocksProxy;
		}
	};

	extern ClientContext context;
}
}

#endif

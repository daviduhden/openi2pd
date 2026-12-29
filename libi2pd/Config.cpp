/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: Config.
 *
 * Defines and parses the Boost.Program_options command line and INI
 * configuration surface for router, proxy, transport, limit, reseed and
 * platform-specific settings. Options are registered once and stored
 * values are cleared on re-initialisation, and help text documents the
 * platform-specific default paths; missing or invalid configuration
 * terminates startup with a fatal diagnostic.
 *
 */

#include <algorithm>
#include <charconv>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <boost/asio/ip/address.hpp>
#if defined(_WIN32)
// GetStdHandle/GetFileType/SetLastError/WriteFile for the inherited
// standard-handle informational path; the SDK macros come from the
// libi2pd compile contract. Both entries convert the authoritative
// command line to UTF-8 before entering the shared option parser.
#include <windows.h>
#endif
#include <boost/program_options/cmdline.hpp>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/variables_map.hpp>

#include "Identity.h"
#include "Crypto.h"
#include "Config.h"
#include "HTTP.h"
#include "version.h"
#include "Log.h"

using namespace boost::program_options;

namespace i2p
{
namespace config
{
	options_description m_OptionsDesc;
	variables_map m_Options;

	std::optional<TransportProxy> TransportProxy::Parse (RouterTransport transport, std::string_view value)
	{
		if (value.empty ()) return TransportProxy { };
		// The transport consumes an authority, never a request target. Use
		// a fresh URL for each transport so optional fields cannot carry over.
		if (value.find_first_of ("?#\\") != std::string_view::npos
			|| std::any_of (value.begin (), value.end (),
				[] (unsigned char ch) { return ch <= 0x20 || ch == 0x7f; }))
			return std::nullopt;
		i2p::http::URL url;
		if (!url.parse (value) || url.host.empty () || !url.port || (!url.path.empty () && url.path != "/"))
			return std::nullopt;
		const bool tcp = transport == RouterTransport::NTCP2;
		const bool http = tcp && url.schema == "http";
		if (!http && url.schema != "socks") return std::nullopt;
		// Both SOCKS handshakes offer only the no-authentication method.
		const auto at = value.find ('@');
		if (at != std::string_view::npos
			&& (!http || (url.user.empty () && url.pass.empty ()) || value.rfind ('@') != at))
			return std::nullopt;
		if (url.ipv6 && (value.find ("]:") == std::string_view::npos || url.host.find ('%') != std::string::npos))
			return std::nullopt;

		boost::system::error_code ec;
		const auto address = boost::asio::ip::make_address (url.host, ec);
		if (ec)
		{
			// Only NTCP2 resolves a proxy hostname. Reject malformed IP
			// literals rather than giving them to a more permissive resolver.
			if (!tcp || url.ipv6 || url.host.find_first_not_of ("0123456789.") == std::string::npos
				|| url.host.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")
					!= std::string::npos)
				return std::nullopt;
		}
		else if (address.is_unspecified () || address.is_multicast () || address.is_v6 () != url.ipv6
			|| (address.is_v6 () && address.to_v6 ().is_v4_mapped ()))
			return std::nullopt;
		return TransportProxy { http ? Kind::Http : Kind::Socks, std::move (url.host), std::move (url.user),
			std::move (url.pass), url.port };
	}

	std::optional<TransportProxy> TransportProxy::Read (RouterTransport transport)
	{
		std::string value;
		GetOption (transport == RouterTransport::NTCP2 ? "ntcp2.proxy" : "ssu2.proxy", value);
		return Parse (transport, value);
	}

	bool PublishTransport (RouterTransport transport)
	{
		const bool tcp = transport == RouterTransport::NTCP2;
		bool enabled, published, stan;
		GetOption (tcp ? "ntcp2.enabled" : "ssu2.enabled", enabled);
		GetOption (tcp ? "ntcp2.published" : "ssu2.published", published);
		GetOption ("stan", stan);
		if (!enabled || !published || stan) return false;
		std::string proxy;
		GetOption (tcp ? "ntcp2.proxy" : "ssu2.proxy", proxy);
		return proxy.empty ();
	}

	std::optional<int> ParseBandwidthLimit (std::string_view text) noexcept
	{
		if (text.empty ()) return std::nullopt;
		std::uint64_t value = 0;
		const auto end = text.data () + text.size ();
		const auto [suffix, error] = std::from_chars (text.data (), end, value);
		if (error != std::errc { }) return std::nullopt;
		const auto unit = text.substr (static_cast<std::size_t> (suffix - text.data ()));
		std::uint64_t scale = 1;
		if (unit == "b")
			value /= 1000;
		else if (unit == "mb")
			scale = 1000;
		else if (unit == "gb")
			scale = 1000000;
		else if (!unit.empty () && unit != "kb")
			return std::nullopt;
		constexpr std::uint64_t maxLimit = (std::numeric_limits<int>::max) ();
		if (!value || value > maxLimit / scale) return std::nullopt;
		return static_cast<int> (value * scale);
	}

#if defined(_WIN32)
#define path_to_file(file) "%appdata%\\i2pd\\" #file
#elif defined(__OpenBSD__)
#define path_to_file(file) "~/.i2pd/" #file " or /var/i2pd/" #file
#else
#define path_to_file(file) "~/.i2pd/" #file " or /var/lib/i2pd/" #file
#endif

	/*
	 * @brief Register the option table and clear previously stored values.
	 *
	 * Registration happens once per process; a second call only drops the
	 * stored variables_map so a re-initialisation cannot keep values from
	 * an earlier parse. Options and the parsed map are process globals
	 * with no locking, so all of Init(), ParseCmdline(), ParseConfig() and
	 * Finalize() must run on the startup thread before any service reads a
	 * value. There is no runtime reload path: a changed configuration file
	 * takes effect only after a restart, and a component that needs a
	 * section reloaded must implement it explicitly.
	 */
	void Init ()
	{
		// register options once, they never change; drop stored values
		// because store() keeps the ones set by a previous Init
		m_Options.clear ();
		static bool optionsRegistered = false;
		if (optionsRegistered) return;
		optionsRegistered = true;

		options_description general ("General options");
		general.add_options () ("help", "Show this message") ("version", "Show openi2pd version") ("conf",
			value<std::string> ()->default_value (""),
			"Path to main i2pd config file (default: try " path_to_file (i2pd.conf) ")") ("tunconf",
			value<std::string> ()->default_value (""),
			"Path to config with tunnels list and options (default: try " path_to_file (tunnels.conf) ")") (
			"tunnelsdir", value<std::string> ()->default_value (""),
			"Path to extra tunnels' configs folder (default: " path_to_file (tunnels.d)) ("certsdir",
			value<std::string> ()->default_value (""),
			"Path to certificates used for verifying .su3, families (default: " path_to_file (certificates)) ("pidfile",
			value<std::string> ()->default_value (""),
			"Path to pidfile (default: " path_to_file (i2pd.pid)) ("log", value<std::string> ()->default_value (""),
			"Logs destination: stdout, file, syslog (stdout if not set)") ("logfile",
			value<std::string> ()->default_value (""), "Path to logfile (stdout if not set, autodetect if daemon)") (
			"loglevel", value<std::string> ()->default_value ("warn"),
			"Set the minimal level of log messages (debug, info, warn, error, none)") ("lang",
			value<std::string> ()->default_value (""), "UI language: en, es, ru, zh-Hans (empty follows locale)") (
			"logclftime", bool_switch ()->default_value (false),
			"Write full CLF-formatted date and time to log (default: disabled, write only time)") (
			"family", value<std::string> ()->default_value (""), "Specify a family, router belongs to") ("datadir",
			value<std::string> ()->default_value (""), "Path to storage of i2pd data (RI, keys, peer profiles, ...)") (
			"host", value<std::string> ()->default_value (""), "External IP") (
			"ifname", value<std::string> ()->default_value (""), "Network interface to bind to") (
			"ifname4", value<std::string> ()->default_value (""), "Network interface to bind to for ipv4") (
			"ifname6", value<std::string> ()->default_value (""), "Network interface to bind to for ipv6") ("nat",
			bool_switch ()->default_value (true), "Should we assume we are behind NAT? (default: enabled)") ("port",
			value<uint16_t> ()->default_value (0), "Port to listen for incoming connections (default: auto)") ("ipv4",
			bool_switch ()->default_value (true), "Enable communication through ipv4 (default: enabled)") ("address4",
			value<std::string> ()->default_value (""), "Local address to bind ipv4 transport sockets to") ("ipv6",
			bool_switch ()->default_value (false), "Enable communication through ipv6 (default: disabled)") ("address6",
			value<std::string> ()->default_value (""),
			"Local address to bind ipv6 transport sockets to") ("reservedrange", bool_switch ()->default_value (true),
			"Check remote RI for being in blacklist of reserved IP ranges (default: enabled)") ("tunneldiversity",
			bool_switch ()->default_value (true),
			"Require tunnel family and subnet diversity even on private networks (default: enabled)") (
			"netid", value<int> ()->default_value (I2PD_NET_ID), "Specify NetID. Main I2P is 2") ("daemon",
			bool_switch ()->default_value (false), "Router will go to background after start (default: disabled)") (
			"foreground", bool_switch ()->default_value (false),
			"Stay in the foreground even if the configuration enables daemon mode") ("service",
			bool_switch ()->default_value (false),
			"Router will use system folders like '/var/lib/i2pd' (default: disabled)") ("notransit",
			bool_switch ()->default_value (false),
			"Router will not accept transit tunnels at startup (default: disabled)") ("floodfill",
			bool_switch ()->default_value (false),
			"Router will be floodfill (default: disabled)") ("floodfillauto", bool_switch ()->default_value (false),
			"Allow automatic public floodfill participation (default: disabled)") ("netdb.adaptiveadmission",
			bool_switch ()->default_value (false), "Reduce unsolicited older RouterInfo stores under pressure") (
			"netdb.correctfloodfill", bool_switch ()->default_value (false), "Correct stale floodfill status") (
			"trafficarchive", bool_switch ()->default_value (false),
			"Keep local six-hour and daily traffic averages. Disable and restart to purge") ("bandwidth",
			value<std::string> ()->default_value (""),
			"Router bandwidth in KB/s or class: K (12), L (48), M (64), N (128), O (256), P (2048), X (1000000)") (
			"transport.inboundkib", value<uint32_t> ()->default_value (0), "Receive budget in KiB/s (0 unlimited)") (
			"transport.outboundkib", value<uint32_t> ()->default_value (0), "Send budget in KiB/s (0 unlimited)") (
			"transport.burstkib", value<uint32_t> ()->default_value (DEFAULT_TRANSPORT_BURST_KIB),
			"Burst per direction in KiB (128..65536)") ("share", value<int> ()->default_value (100),
			"Limit of transit traffic from max bandwidth in percents. (default: 100)") ("ntcp",
			bool_switch ()->default_value (false),
			"Ignored. Always false") ("ssu", bool_switch ()->default_value (false), "Ignored. Always false") (
			"ntcpproxy", value<std::string> ()->default_value (""), "Ignored")
#ifdef _WIN32
			("svcctl", value<std::string> ()->default_value (""), "Ignored") (
				"insomnia", bool_switch ()->default_value (false), "Prevent system from sleeping (default: disabled)") (
				"close", value<std::string> ()->default_value ("ask"), "Action on close: minimize, exit, ask")
#endif
				("stan", bool_switch ()->default_value (false), "Router has limited connectivity (default: false)");

		options_description limits ("Limits options");
		limits.add_options () ("limits.coresize", value<uint32_t> ()->default_value (0),
			"Maximum size of corefile in Kb (0 - use system limit)") ("limits.openfiles",
			value<uint16_t> ()->default_value (0), "Maximum number of open files (0 - use system default)") (
			"limits.transittunnels", value<uint32_t> ()->default_value (25000),
			"Maximum active transit tunnels (default:25000)") ("limits.zombies", value<double> ()->default_value (0),
			"Minimum percentage of successfully created tunnels under which tunnel cleanup is paused (default [%]: "
			"0.00)") ("limits.ntcpsoft", value<uint16_t> ()->default_value (0), "Ignored") ("limits.ntcphard",
			value<uint16_t> ()->default_value (0),
			"Ignored") ("limits.ntcpthreads", value<uint16_t> ()->default_value (1), "Ignored");

		options_description privsep ("Privilege-separation options (platform dependent)");
		privsep.add_options () ("privsep.enabled", value<bool> ()->default_value (false),
			"Enable isolated worker processes (log and opt-in storage) (default: false)") ("privsep.log",
			value<bool> ()->default_value (true),
			"Isolate log writing in a worker process") ("privsep.logrotate", value<bool> ()->default_value (false),
			"Enable acknowledged two-file rollover for an isolated POSIX log") ("privsep.routerstorage",
			value<bool> ()->default_value (false), "Delegate fixed router state writes to a storage worker") (
			"privsep.reseedverifier", value<bool> ()->default_value (false),
			"Require an isolated signed reseed extractor on Linux, OpenBSD, Windows or Android") (
			"privsep.routersigner", value<bool> ()->default_value (false),
			"Linux: delegate RouterInfo and enabled SSU2 control signing for pre-provisioned routers") (
			"privsep.network", value<bool> ()->default_value (false),
			"Delegate direct SSU2 datagrams to a Linux worker (default: disabled)") ("privsep.ntcp2",
			value<bool> ()->default_value (false),
			"Delegate direct NTCP2 connections and listeners to a Linux worker (default: disabled)") (
			"privsep.torrentroots", value<std::string> ()->default_value (""),
			"OpenBSD: comma-separated worker reservations relative to the data directory's torrents folder") (
			"privsep.artifacts", value<bool> ()->default_value (false),
			"With privsep.enabled, delegate router artifacts, tag files and fixed address-book state") ("privsep.user",
			value<std::string> ()->default_value (""),
			"Unprivileged account every privilege-separated worker runs as; resolved before the sandbox is installed "
			"(default: keep the daemon identity)") ("privsep.group", value<std::string> ()->default_value (""),
			"Group for privilege-separated workers; requires privsep.user (default: the account's primary group)");

		options_description tui ("Local TUI options");
#if defined(ANDROID)
		const bool tuiDefault = false; // the Android app does not ship i2pd-tui
#else
		const bool tuiDefault = true;
#endif
		tui.add_options () ("tui.enabled", value<bool> ()->default_value (tuiDefault),
			"Enable local TUI monitoring and administration over IPC") ("tui.socket",
			value<std::string> ()->default_value (""),
			"Local TUI IPC endpoint (default: datadir/i2pd-tui.sock; a named pipe is derived from it on Windows)");

		options_description httpproxy ("HTTP Proxy options");
		httpproxy.add_options () ("httpproxy.enabled", value<bool> ()->default_value (true),
			"Enable or disable HTTP Proxy") ("httpproxy.address", value<std::string> ()->default_value ("127.0.0.1"),
			"HTTP Proxy listen address") ("httpproxy.port", value<uint16_t> ()->default_value (4444),
			"HTTP Proxy listen port") ("httpproxy.keys", value<std::string> ()->default_value ("transient-proxy"),
			"File to persist HTTP Proxy keys. Transient by default") ("httpproxy.signaturetype",
			value<i2p::data::SigningKeyType> ()->default_value (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519),
			"Signature type for new keys. 7 (EdDSA) by default") ("httpproxy.inbound.length",
			value<std::string> ()->default_value ("3"),
			"HTTP proxy inbound tunnel length") ("httpproxy.outbound.length",
			value<std::string> ()->default_value ("3"), "HTTP proxy outbound tunnel length") (
			"httpproxy.inbound.quantity", value<std::string> ()->default_value ("5"),
			"HTTP proxy inbound tunnels quantity") ("httpproxy.outbound.quantity",
			value<std::string> ()->default_value ("5"), "HTTP proxy outbound tunnels quantity") (
			"httpproxy.inbound.lengthVariance", value<std::string> ()->default_value ("0"),
			"HTTP proxy inbound tunnels length variance") ("httpproxy.outbound.lengthVariance",
			value<std::string> ()->default_value ("0"), "HTTP proxy outbound tunnels length variance") (
			"httpproxy.latency.min", value<std::string> ()->default_value ("0"), "HTTP proxy min latency for tunnels") (
			"httpproxy.latency.max", value<std::string> ()->default_value ("0"), "HTTP proxy max latency for tunnels") (
			"httpproxy.outproxy", value<std::string> ()->default_value (""), "HTTP proxy upstream out proxy url") (
			"httpproxy.outproxyaffinity", value<bool> ()->default_value (false),
			"Keep bounded in-memory outproxy affinity per host and port") ("httpproxy.httpoutproxy",
			value<std::string> (), "HTTP outproxy list. Empty disables HTTP exits") ("httpproxy.connectoutproxy",
			value<std::string> (), "CONNECT outproxy list. Empty disables CONNECT exits") ("httpproxy.httpgzip",
			value<bool> ()->default_value (false), "Negotiate bounded x-i2p-gzip for direct public HTTP resources") (
			"httpproxy.addresshelper", value<bool> ()->default_value (true), "Enable or disable addresshelper") (
			"httpproxy.senduseragent", value<bool> ()->default_value (false),
			"Pass through user's User-Agent if enabled. Disabled by default") ("httpproxy.useragent.i2p",
			value<std::string> ()->default_value ("default"),
			"Internal User-Agent profile (default, anonymous, browser, omit)") ("httpproxy.useragent.exit",
			value<std::string> ()->default_value ("default"),
			"Exit User-Agent profile (default, anonymous, browser, omit)") ("httpproxy.auth.accounts",
			value<bool> ()->default_value (false),
			"Use local http.auth accounts (requires auth.enabled and default realm)") ("httpproxy.auth.enabled",
			value<bool> ()->default_value (false),
			"Require local proxy authentication (HTTP 407). Disabled by default") ("httpproxy.auth.type",
			value<std::string> ()->default_value ("basic"),
			"Local proxy authentication scheme: basic (RFC 7617) or digest (RFC 7616 qop=auth)") (
			"httpproxy.auth.username", value<std::string> ()->default_value (""),
			"Username accepted by the HTTP proxy. Empty with auth.enabled rejects every request") (
			"httpproxy.auth.password", value<std::string> ()->default_value (""),
			"Password accepted by the HTTP proxy. Never logged or forwarded to a destination") ("httpproxy.auth.realm",
			value<std::string> ()->default_value ("openi2pd"),
			"Realm shown by the HTTP proxy authentication challenge") ("httpproxy.auth.failuredelay",
			value<std::string> ()->default_value ("0"),
			"Non-blocking delay in milliseconds before answering a rejected credential (0..30000)") (
			"httpproxy.i2cp.leaseSetType", value<std::string> ()->default_value ("3"),
			"Local destination's LeaseSet type")
#if OPENSSL_PQ
			("httpproxy.i2cp.leaseSetEncType", value<std::string> ()->default_value ("6,4"),
				"Local destination's LeaseSet encryption type")
#else
			("httpproxy.i2cp.leaseSetEncType", value<std::string> ()->default_value ("4,0"),
				"Local destination's LeaseSet encryption type")
#endif
				("httpproxy.i2cp.leaseSetPrivKey", value<std::string> ()->default_value (""), "LeaseSet private key") (
					"httpproxy.i2cp.leaseSetSecret", value<std::string> ()->default_value (""),
					"Encrypted LeaseSet blinding secret (base64 UTF-8)") ("httpproxy.i2p.streaming.maxOutboundSpeed",
					value<std::string> ()->default_value ("1730000000"),
					"Max outbound speed of HTTP proxy stream in bytes/sec") ("httpproxy.i2p.streaming.maxInboundSpeed",
					value<std::string> ()->default_value ("1730000000"),
					"Max inbound speed of HTTP proxy stream in bytes/sec") ("httpproxy.i2p.streaming.profile",
					value<std::string> ()->default_value ("1"),
					"HTTP Proxy bandwidth usage profile. 1 - bulk(high), 2- interactive(low)") (
					"httpproxy.i2p.streaming.maxWindowSize", value<std::string> ()->default_value ("512"),
					"HTTP Proxy stream max window size. 512 by default") ("httpproxy.i2cp.reduceIdleTime",
					value<uint64_t> ()->default_value (0),
					"HTTP Proxy exclusive destination idle milliseconds before reducing to one tunnel per direction "
					"(0 disables, minimum 30000, must precede closure)") ("httpproxy.i2cp.closeIdleTime",
					value<uint64_t> ()->default_value (0),
					"HTTP Proxy idle timeout in milliseconds after which destination stops building tunnels. Disabled "
					"by default(0)") ("httpproxy.i2cp.newDestOnResume", value<bool> ()->default_value (false),
					"HTTP Proxy generate a new local destination when resuming from idle. false by default") (
					"httpproxy.i2p.streaming.limitAction", value<std::string> (),
					"HTTP proxy streaming limitAction (reset, drop, http, http503 or bounded custom response)") (
					"httpproxy.i2cp.enableAccessList", value<std::string> (),
					"HTTP proxy streaming access-list enable flag") ("httpproxy.i2cp.enableBlackList",
					value<std::string> (), "HTTP proxy streaming blacklist enable flag") (
					"httpproxy.i2cp.accessList", value<std::string> (), "HTTP proxy streaming peer list");

		options_description socksproxy ("SOCKS Proxy options");
		socksproxy.add_options () ("socksproxy.enabled", value<bool> ()->default_value (true),
			"Enable or disable SOCKS Proxy") ("socksproxy.address", value<std::string> ()->default_value ("127.0.0.1"),
			"SOCKS Proxy listen address") ("socksproxy.port", value<uint16_t> ()->default_value (4447),
			"SOCKS Proxy listen port") ("socksproxy.keys", value<std::string> ()->default_value ("transient-proxy"),
			"File to persist SOCKS Proxy keys. Transient by default") ("socksproxy.signaturetype",
			value<i2p::data::SigningKeyType> ()->default_value (i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519),
			"Signature type for new keys. 7 (EdDSA) by default") ("socksproxy.inbound.length",
			value<std::string> ()->default_value ("3"), "SOCKS proxy inbound tunnel length") (
			"socksproxy.outbound.length", value<std::string> ()->default_value ("3"),
			"SOCKS proxy outbound tunnel length") ("socksproxy.inbound.quantity",
			value<std::string> ()->default_value ("5"), "SOCKS proxy inbound tunnels quantity") (
			"socksproxy.outbound.quantity", value<std::string> ()->default_value ("5"),
			"SOCKS proxy outbound tunnels quantity") ("socksproxy.inbound.lengthVariance",
			value<std::string> ()->default_value ("0"), "SOCKS proxy inbound tunnels length variance") (
			"socksproxy.outbound.lengthVariance", value<std::string> ()->default_value ("0"),
			"SOCKS proxy outbound tunnels length variance") ("socksproxy.latency.min",
			value<std::string> ()->default_value ("0"), "SOCKS proxy min latency for tunnels") (
			"socksproxy.latency.max", value<std::string> ()->default_value ("0"),
			"SOCKS proxy max latency for tunnels") ("socksproxy.outproxy.enabled",
			value<bool> ()->default_value (false), "Enable or disable SOCKS outproxy") ("socksproxy.outproxy",
			value<std::string> ()->default_value ("127.0.0.1"), "Upstream outproxy address for SOCKS Proxy") (
			"socksproxy.outproxytype", value<std::string> ()->default_value ("auto"),
			"Upstream transport: auto, socks5 or connect (explicit modes require I2P)") ("socksproxy.outproxyport",
			value<uint16_t> ()->default_value (9050),
			"Upstream outproxy port for SOCKS Proxy") ("socksproxy.auth.enabled", value<bool> ()->default_value (false),
			"Require RFC 1929 username/password authentication on the SOCKS proxy. Disabled by default") (
			"socksproxy.auth.username", value<std::string> ()->default_value (""),
			"Username accepted by the SOCKS proxy. Empty with auth.enabled rejects every request") (
			"socksproxy.auth.password", value<std::string> ()->default_value (""),
			"Password accepted by the SOCKS proxy. Never logged or forwarded to a destination") (
			"socksproxy.i2cp.leaseSetType", value<std::string> ()->default_value ("3"),
			"Local destination's LeaseSet type")
#if OPENSSL_PQ
			("socksproxy.i2cp.leaseSetEncType", value<std::string> ()->default_value ("6,4"),
				"Local destination's LeaseSet encryption type")
#else
			("socksproxy.i2cp.leaseSetEncType", value<std::string> ()->default_value ("4,0"),
				"Local destination's LeaseSet encryption type")
#endif
				("socksproxy.i2cp.leaseSetPrivKey", value<std::string> ()->default_value (""), "LeaseSet private key") (
					"socksproxy.i2cp.leaseSetSecret", value<std::string> ()->default_value (""),
					"Encrypted LeaseSet blinding secret (base64 UTF-8)") ("socksproxy.i2p.streaming.maxOutboundSpeed",
					value<std::string> ()->default_value ("1730000000"),
					"Max outbound speed of SOCKS proxy stream in bytes/sec") (
					"socksproxy.i2p.streaming.maxInboundSpeed", value<std::string> ()->default_value ("1730000000"),
					"Max inbound speed of SOCKS proxy stream in bytes/sec") ("socksproxy.i2p.streaming.profile",
					value<std::string> ()->default_value ("1"),
					"SOCKS Proxy bandwidth usage profile. 1 - bulk(high), 2- interactive(low)") (
					"socksproxy.i2p.streaming.maxWindowSize", value<std::string> ()->default_value ("512"),
					"SOCKS Proxy stream max window size. 512 by default") ("socksproxy.i2cp.reduceIdleTime",
					value<uint64_t> ()->default_value (0),
					"SOCKS Proxy exclusive destination idle milliseconds before reducing to one tunnel per direction "
					"(0 disables, minimum 30000, must precede closure)") ("socksproxy.i2cp.closeIdleTime",
					value<uint64_t> ()->default_value (0),
					"SOCKS Proxy idle timeout in milliseconds after which destination stops building tunnels. Disabled "
					"by default(0)") ("socksproxy.i2cp.newDestOnResume", value<bool> ()->default_value (false),
					"SOCKS Proxy generate a new local destination when resuming from idle. false by default") (
					"socksproxy.i2p.streaming.limitAction", value<std::string> (),
					"SOCKS proxy streaming limitAction (reset, drop, http, http503 or bounded custom response)") (
					"socksproxy.i2cp.enableAccessList", value<std::string> (),
					"SOCKS proxy streaming access-list enable flag") ("socksproxy.i2cp.enableBlackList",
					value<std::string> (), "SOCKS proxy streaming blacklist enable flag") (
					"socksproxy.i2cp.accessList", value<std::string> (), "SOCKS proxy streaming peer list");

		options_description shareddest ("Shared local destination options");
		shareddest.add_options () ("shareddest.inbound.length", value<std::string> ()->default_value ("3"),
			"Shared local destination inbound tunnel length") ("shareddest.outbound.length",
			value<std::string> ()->default_value ("3"),
			"Shared local destination outbound tunnel length") ("shareddest.inbound.quantity",
			value<std::string> ()->default_value ("3"), "Shared local destination inbound tunnels quantity") (
			"shareddest.outbound.quantity", value<std::string> ()->default_value ("3"),
			"Shared local destination outbound tunnels quantity") ("shareddest.i2cp.leaseSetType",
			value<std::string> ()->default_value ("3"), "Shared local destination's LeaseSet type")
#if OPENSSL_PQ
			("shareddest.i2cp.leaseSetEncType", value<std::string> ()->default_value ("6,4"),
				"Shared local destination's LeaseSet encryption type")
#else
			("shareddest.i2cp.leaseSetEncType", value<std::string> ()->default_value ("4,0"),
				"Shared local destination's LeaseSet encryption type")
#endif
				("shareddest.i2cp.leaseSetSecret", value<std::string> ()->default_value (""),
					"Shared local destination encrypted LeaseSet blinding secret (base64 UTF-8)") (
					"shareddest.i2p.streaming.profile", value<std::string> ()->default_value ("2"),
					"Shared local destination bandwidth usage profile. 1 - bulk(high), 2- interactive(low)") (
					"shareddest.i2p.streaming.limitAction", value<std::string> (),
					"Shared destination streaming limitAction (reset, drop, http, http503 or bounded custom "
					"response)") ("shareddest.i2cp.enableAccessList", value<std::string> (),
					"Shared destination streaming access-list enable flag") ("shareddest.i2cp.enableBlackList",
					value<std::string> (), "Shared destination streaming blacklist enable flag") (
					"shareddest.i2cp.accessList", value<std::string> (), "Shared destination streaming peer list");

		options_description streaming ("Streaming options");
		streaming.add_options () ("i2p.streaming.blacklist", value<std::string> ()->default_value (""),
			"Router-wide immutable startup streaming peer blacklist (comma/semicolon/whitespace separated)");

		options_description sam ("SAM bridge options");
		sam.add_options () (
			"sam.enabled", value<bool> ()->default_value (true), "Enable or disable SAM Application bridge") (
			"sam.address", value<std::string> ()->default_value ("127.0.0.1"), "SAM listen address") ("sam.port",
			value<uint16_t> ()->default_value (7656),
			"SAM listen TCP port") ("sam.portudp", value<uint16_t> ()->default_value (0), "SAM listen UDP port") (
			"sam.tls", value<bool> ()->default_value (false), "Require TLS for SAM TCP connections") (
			"sam.auth", value<bool> ()->default_value (false), "Require SAM tokens from sam.auth") ("sam.pinginterval",
			value<uint16_t> ()->default_value (0),
			"Idle SAM 3.2+ session PING interval and reply timeout in seconds (0 disables, 30-3600)") (
			"sam.singlethread", value<bool> ()->default_value (true), "Sessions run in the SAM bridge's thread");

		options_description bob ("BOB options");
		bob.add_options () ("bob.enabled", value<bool> ()->default_value (false),
			"Enable or disable BOB command channel") ("bob.address", value<std::string> ()->default_value ("127.0.0.1"),
			"BOB listen address") ("bob.port", value<uint16_t> ()->default_value (2827), "BOB listen port") (
			"bob.allowgetkeys", value<bool> ()->default_value (false),
			"Allow the BOB getkeys command to return a destination's private keys. Disabled by default");

		options_description i2cp ("I2CP options");
		i2cp.add_options () ("i2cp.enabled", value<bool> ()->default_value (false), "Enable or disable I2CP") (
			"i2cp.tls", value<bool> ()->default_value (false), "Require TLS for I2CP TCP connections") ("i2cp.auth",
			value<bool> ()->default_value (false), "Require I2CP tokens from i2cp.auth") ("i2cp.authstrict",
			value<bool> ()->default_value (true), "Require I2CP authentication in GetDate") ("i2cp.address",
			value<std::string> ()->default_value ("127.0.0.1"),
			"I2CP listen address") ("i2cp.port", value<uint16_t> ()->default_value (7654), "I2CP listen port") (
			"i2cp.singlethread", value<bool> ()->default_value (true), "Destinations run in the I2CP server's thread") (
			"i2cp.maxconnections", value<uint32_t> ()->default_value (0),
			"Maximum concurrent I2CP control connections. 0 uses the default of 50, capped at 2048") (
			"i2cp.maxsessions", value<uint32_t> ()->default_value (0),
			"Maximum concurrent I2CP sessions. 0 uses the default of 512, capped at 4096") ("i2cp.inboundlimit",
			value<uint32_t> ()->default_value (0),
			"Client inbound limit in KBps to return in BandwidthLimitsMessage. Router's bandwidth by default") (
			"i2cp.outboundlimit", value<uint32_t> ()->default_value (0),
			"Client outbound limit in KBps to return in BandwidthLimitsMessage. Router's bandwidth by default");

		options_description i2pcontrol ("I2PControl options");
		i2pcontrol.add_options () (
			"i2pcontrol.enabled", value<bool> ()->default_value (false), "Enable or disable I2P Control Protocol") (
			"i2pcontrol.address", value<std::string> ()->default_value ("127.0.0.1"), "I2PCP listen address") (
			"i2pcontrol.port", value<uint16_t> ()->default_value (7650), "I2PCP listen port") ("i2pcontrol.password",
			value<std::string> ()->default_value ("itoopie"),
			"I2PCP access password; legacy input when the hashed i2pcontrol.passwd artifact is absent") (
			"i2pcontrol.cert", value<std::string> ()->default_value ("i2pcontrol.crt.pem"),
			"I2PCP connection certificate") ("i2pcontrol.key",
			value<std::string> ()->default_value ("i2pcontrol.key.pem"), "I2PCP connection certificate key");

		bool upnp_default = false;
#if (defined(USE_UPNP) && (defined(WIN32_APP) || defined(ANDROID)))
		upnp_default = true; // enable UPNP for windows GUI and android by default
#endif
		options_description upnp ("UPnP options");
		upnp.add_options () ("upnp.enabled", value<bool> ()->default_value (upnp_default),
			"Enable or disable UPnP: automatic port forwarding") ("upnp.name",
			value<std::string> ()->default_value ("openi2pd"), "Name openi2pd appears in UPnP forwarding list");

		options_description precomputation ("Precomputation options");
		precomputation.add_options () ("precomputation.elgamal",
#if (defined(_M_AMD64) || defined(__x86_64__))
			value<bool> ()->default_value (false),
#else
			value<bool> ()->default_value (true),
#endif
			"Enable or disable elgamal precomputation table");

		options_description reseed ("Reseed options");
		// Accept existing explicit true settings. The reseed reader
		// independently authenticates every SU3 bundle.
		reseed.add_options () ("reseed.verify", value<bool> ()->default_value (true),
			"Require SU3 signature (must be true)") ("reseed.disable", value<bool> ()->default_value (false),
			"Disable reseed: no automatic or administrative RouterInfo bootstrap") (
			"i2p.noReseed", value<bool> ()->default_value (false), "Alias for reseed.disable") ("reseed.threshold",
			value<uint16_t> ()->default_value (25), "Minimum number of known routers before requesting reseed") (
			"reseed.floodfill", value<std::string> ()->default_value (""), "Ignored. Always empty") ("reseed.file",
			value<std::string> ()->default_value (""),
			"Path to local .su3 file or HTTPS URL to reseed from") ("reseed.zipfile",
			value<std::string> ()->default_value (""), "Path to local .zip file to reseed from") ("reseed.proxy",
			value<std::string> ()->default_value (""), "url for reseed proxy, supports http/socks") ("reseed.urls",
			value<std::string> ()->default_value ("https://reseed.tidepeers.org/,"
												  "https://reseed2.i2p.net/,"
												  "https://reseed.diva.exchange/,"
												  "https://reseed-fr.i2pd.xyz/,"
												  "https://reseed.onion.im/,"
												  "https://reseed-pl.i2pd.xyz/,"
												  "https://www2.mk16.de/,"
												  "https://i2p.novg.net/,"
												  "https://reseed.stormycloud.org/,"
												  "https://reseed.sahil.world/,"
												  "https://i2p.diyarciftci.xyz/,"
												  "https://furland.horoshij.space/reseed/,"
												  "https://spiral.likogan.dev/,"
												  "https://i2p.ntp.poweredbyberlin.de/,"
												  "https://reseed2.i2pgit.org/,"
												  "https://reseed.kiota.ch/,"
												  "https://sto01.i2p-reseed.hosted-by.skhron.eu/,"
												  "https://waw01.i2p-reseed.hosted-by.skhron.eu/"),
			"Reseed URLs, separated by comma") ("reseed.yggurls",
			value<std::string> ()->default_value ("http://[324:71e:281a:9ed3::ace]:7070/,"
												  "http://[301:65b9:c7cd:9a36::1]:18801/,"
												  "http://[320:f09a:f09f:7acd::216]/,"
												  "http://[316:f9e0:f22e:a74f::216]/"),
			"Reseed URLs through the Yggdrasil, separated by comma") (
			"reseed.followredirect", value<bool> ()->default_value (false), "Follow redirects when reseeding");

		options_description blocklist ("Blocklist options");
		blocklist.add_options () ("blocklist.regions", value<std::string> ()->default_value (""),
			"Offline region exclusion codes (comma-separated, uppercase)") ("blocklist.regionsha256",
			value<std::string> ()->default_value (""), "Expected lowercase SHA-256 of local regions.txt");
		blocklist.add_options () ("blocklist.enable", value<bool> ()->default_value (true),
			"Enable the operator blocklist at startup and allow explicit reload (default: enabled)") ("blocklist.file",
			value<std::string> ()->default_value (""),
			"Operator blocklist file, relative to the data directory (default: blocklist.txt)") ("blocklist.detail",
			value<bool> ()->default_value (false), "Retain a bounded diagnostic sample of rejected blocklist reasons");

		options_description sybil ("Sybil analysis options");
		sybil.add_options () ("sybil.frequencyhours", value<uint32_t> ()->default_value (24),
			"Hours between bounded Sybil analyses; 0 disables (minimum: 1, default: 24)") ("sybil.threshold",
			value<double> ()->default_value (50.0),
			"Minimum Sybil score for reporting/opt-in blocking (minimum: 12.01, default: 50)") ("sybil.analyzeall",
			value<bool> ()->default_value (false),
			"Score all known routers instead of floodfills only (default: disabled)") ("sybil.enableblocking",
			value<bool> ()->default_value (false),
			"Opt in to timed router-hash and exact-address bans for high Sybil scores (default: disabled)") (
			"sybil.blockhours", value<uint32_t> ()->default_value (168),
			"Duration of Sybil bans in hours (1-720, default: 168)") ("sybil.persistreports",
			value<bool> ()->default_value (false),
			"Persist bounded gzipped analysis reports under the data directory (default: disabled)") (
			"sybil.retentionhours", value<uint32_t> ()->default_value (0),
			"Hours to retain persisted reports; 0 never deletes, nonzero clamps to 1-8760 (default: 0)") (
			"sybil.loadblocklist", value<bool> ()->default_value (false),
			"Load persisted Sybil blocklist entries at startup without DNS (default: disabled)") (
			"sybil.persistblocklist", value<bool> ()->default_value (false),
			"Persist accepted Sybil blocked entries when blocking is enabled (default: disabled)");

		options_description addressbook ("AddressBook options");
		addressbook.add_options () ("addressbook.enabled", value<bool> ()->default_value (true),
			"Enable address book lookups and subscriptions (default: enabled)") ("addressbook.defaulturl",
			value<std::string> ()->default_value (
				"http://shx5vqsw7usdaunyzr2qmes2fq37oumybpudrd4jjj4e4vk4uusa.b32.i2p/hosts.txt"),
			"AddressBook subscription URL for initial setup") ("addressbook.subscriptions",
			value<std::string> ()->default_value ("http://reg.i2p/hosts.txt"),
			"AddressBook subscriptions URLs, separated by comma") ("addressbook.hostsfile",
			value<std::string> ()->default_value (""), "File to dump addresses in hosts.txt format") (
			"addressbook.updateintervalhours", value<int> ()->default_value (ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT),
			"AddressBook subscription update interval in hours (1-168, default: 12)");

		options_description trust ("Trust options");
		trust.add_options () ("trust.enabled", value<bool> ()->default_value (false), "Enable explicit trust options") (
			"trust.family", value<std::string> ()->default_value (""), "Router Family to trust for first hops") (
			"trust.routers", value<std::string> ()->default_value (""), "Only Connect to these routers") (
			"trust.hidden", value<bool> ()->default_value (false), "Should we hide our router from other routers?");

		// Save deprecated websocket options for compatibility
		options_description websocket ("Websocket Options");
		websocket.add_options () ("websockets.enabled", value<bool> ()->default_value (false), "Deprecated option") (
			"websockets.address", value<std::string> ()->default_value (""), "Deprecated option") (
			"websockets.port", value<uint16_t> ()->default_value (0), "Deprecated option");

		options_description exploratory ("Exploratory Options");
		exploratory.add_options () (
			"exploratory.inbound.length", value<int> ()->default_value (2), "Exploratory inbound tunnel length") (
			"exploratory.outbound.length", value<int> ()->default_value (2), "Exploratory outbound tunnel length") (
			"exploratory.inbound.quantity", value<int> ()->default_value (3), "Exploratory inbound tunnels quantity") (
			"exploratory.outbound.quantity", value<int> ()->default_value (3), "Exploratory outbound tunnels quantity");

		options_description ntcp2 ("NTCP2 Options");
		ntcp2.add_options () ("ntcp2.enabled", value<bool> ()->default_value (true),
			"Enable NTCP2 (default: enabled)") ("ntcp2.published", value<bool> ()->default_value (true),
			"Publish NTCP2 (default: enabled)") ("ntcp2.port", value<uint16_t> ()->default_value (0),
			"Port to listen for incoming NTCP2 connections (default: auto)") ("ntcp2.addressv6",
			value<std::string> ()->default_value ("::"),
			"Address to publish NTCP2 with") ("ntcp2.proxy", value<std::string> ()->default_value (""),
			"Proxy URL for NTCP2 transport") ("ntcp2.maxsessions", value<int> ()->default_value (1024),
			"Maximum NTCP2 peer identities, including outbound attempts (1-8192, default: 1024)")
#if OPENSSL_PQ
			("ntcp2.version", value<int> ()->default_value (4),
				"Protocol version. 2 - standard, 3,4,5 - post quantum (default: 4)")
#else
			("ntcp2.version", value<int> ()->default_value (2),
				"Protocol version. 2 - standard, 3,4,5 - post quantum (default: 2)")
#endif
			;

		options_description ssu2 ("SSU2 Options");
		ssu2.add_options () ("ssu2.enabled", value<bool> ()->default_value (true), "Enable SSU2 (default: enabled)") (
			"ssu2.bytewindow", value<bool> ()->default_value (false),
			"Use experimental delivery-based SSU2 congestion control") ("ssu2.maxsessions",
			value<int> ()->default_value (1024), "Limit SSU2 sessions including pending connections (1-8192)") (
			"ssu2.published", value<bool> ()->default_value (true), "Publish SSU2 (default: enabled)") ("ssu2.port",
			value<uint16_t> ()->default_value (0), "Port to listen for incoming SSU2 packets (default: auto)") (
			"ssu2.mtu4", value<uint16_t> ()->default_value (0), "MTU for ipv4 address (default: detect)") (
			"ssu2.mtu6", value<uint16_t> ()->default_value (0), "MTU for ipv6 address (default: detect)") ("ssu2.proxy",
			value<std::string> ()->default_value (""),
			"Socks5 proxy URL for SSU2 transport") ("ssu2.firewalled4", value<bool> ()->default_value (false),
			"Set ipv4 network status to Firewalled even if OK (default: disabled)") ("ssu2.firewalled6",
			value<bool> ()->default_value (false),
			"Set ipv6 network status to Firewalled even if OK (default: disabled)")
#if OPENSSL_PQ
			("ssu2.version", value<int> ()->default_value (4),
				"Protocol version. 2 - standard, 3,4 - post quantum (default: 4)")
#else
			("ssu2.version", value<int> ()->default_value (2),
				"Protocol version. 2 - standard, 3,4 - post quantum (default: 2)")
#endif
			;

		options_description nettime ("Time sync options");
		nettime.add_options () ("nettime.enabled", value<bool> ()->default_value (false),
			"Enable NTP time sync (default: disabled)") ("nettime.ntpservers",
			value<std::string> ()->default_value ("0.pool.ntp.org,"
												  "1.pool.ntp.org,"
												  "2.pool.ntp.org,"
												  "3.pool.ntp.org"),
			"Comma separated list of NTP servers") ("nettime.ntpsyncinterval", value<int> ()->default_value (72),
			"NTP sync interval in hours (default: 72)") ("nettime.frompeers", value<bool> ()->default_value (true),
			"Sync clock from transport peers (default: enabled)");

		options_description persist ("Network information persisting options");
		persist.add_options () ("persist.profiles", value<bool> ()->default_value (true),
			"Persist peer profiles (default: true)") ("persist.addressbook", value<bool> ()->default_value (true),
			"Persist full addresses (default: true)") ("persist.netdbinterval", value<int> ()->default_value (60),
			"NetDb persist interval in seconds (default: 60)");

		options_description cpuext ("CPU encryption extensions options. Deprecated");
		cpuext.add_options () ("cpuext.aesni", bool_switch ()->default_value (true), "Deprecated option") ("cpuext.avx",
			bool_switch ()->default_value (false),
			"Deprecated option") ("cpuext.force", bool_switch ()->default_value (false), "Deprecated option");

		options_description meshnets ("Meshnet transports options");
		meshnets.add_options () ("meshnets.yggdrasil", bool_switch ()->default_value (false),
			"Support transports through the Yggdrasil (default: false)") (
			"meshnets.yggaddress", value<std::string> ()->default_value (""), "Yggdrasil address to publish");

#if defined(__linux__) || defined(__OpenBSD__)
		options_description unix_specific ("UNIX-specific options");
		unix_specific.add_options () ("unix.handle_sigtstp", bool_switch ()->default_value (false),
			"Handle SIGTSTP and SIGCONT signals (default: disabled)");
#endif

#ifdef __OpenBSD__
		options_description openbsd_specific ("OpenBSD specific options");
		openbsd_specific.add_options () ("openbsd.pledge_file", value<std::string> ()->default_value (""),
			"OpenBSD file with pledge rules") ("openbsd.unveil_file", value<std::string> ()->default_value (""),
			"OpenBSD file with unveil rules") ("openbsd.unveil_enabled", value<bool> ()->default_value (true),
			"use unveil rues") ("openbsd.pledge_enabled", value<bool> ()->default_value (true), "use pledge rules");
#endif

		m_OptionsDesc.add (general)
			.add (limits)
			.add (streaming)
			.add (privsep)
			.add (tui)
			.add (httpproxy)
			.add (socksproxy)
			.add (shareddest)
			.add (sam)
			.add (bob)
			.add (i2cp)
			.add (i2pcontrol)
			.add (upnp)
			.add (precomputation)
			.add (reseed)
			.add (blocklist)
			.add (sybil)
			.add (addressbook)
			.add (trust)
			.add (websocket) // deprecated
			.add (exploratory)
			.add (ntcp2)
			.add (ssu2)
			.add (nettime)
			.add (persist)
			.add (cpuext)
			.add (meshnets)
#if defined(__linux__) || defined(__OpenBSD__)
			.add (unix_specific)
#endif
#ifdef __OpenBSD__
			.add (openbsd_specific)
#endif
			;
	}

	namespace
	{
		/*
		 * Command-line parsing style shared by every parse site.
		 *
		 * Guessing of long option names is disabled so a typo cannot
		 * silently select a different option; long-option disguise is kept
		 * for the single-dash long options operators and init scripts use.
		 */
		int CommandLineStyle ()
		{
			auto style = boost::program_options::command_line_style::unix_style
				| boost::program_options::command_line_style::allow_long_disguise;
			style &= ~boost::program_options::command_line_style::allow_guessing;
			return style;
		}

		/*
		 * Whether the parsed command line carries proxy credentials.
		 *
		 * Credentials are configuration-file only: a command-line value
		 * would be visible in process listings and shell history. The one
		 * list is shared by the informational probe and the real parse so
		 * a version/help request cannot bypass the rejection by being
		 * answered earlier. Registered defaults are not supplied operands;
		 * an explicitly supplied empty string still counts as one.
		 */
		bool HasCommandLineCredential (const variables_map & options)
		{
			const char * secretOptions[] = { "httpproxy.auth.username", "httpproxy.auth.password",
				"socksproxy.auth.username", "socksproxy.auth.password" };
			for (const char * secret : secretOptions)
			{
				const auto found = options.find (secret);
				if (found != options.end () && !found->second.defaulted ()) return true;
			}
			for (const char * key : { "httpproxy.outproxy", "httpproxy.httpoutproxy", "httpproxy.connectoutproxy",
					 "ntcp2.proxy", "ssu2.proxy", "reseed.proxy", "socksproxy.outproxy" })
			{
				const auto found = options.find (key);
				if (found != options.end () && !found->second.defaulted ()
					&& found->second.as<std::string> ().find ('@') != std::string::npos)
					return true;
			}
			for (const auto & entry : options)
			{
				if (entry.second.defaulted ()) continue;
				const auto & key = entry.first;
				if (key.ends_with (".leaseSetSecret") || key.ends_with (".leaseSetPrivKey")
					|| key.ends_with (".webircPassword") || key == "webircpassword")
					return true;
			}
			return false;
		}

		/*
		 * Render the text of an informational request.
		 *
		 * One authority for both the early entry-point path and
		 * ParseCmdline(), so the banner and the option table cannot drift
		 * between them. The caller has already registered the option
		 * table with Init().
		 */
		std::string RenderInformationalResponse (CmdlineOutcome outcome)
		{
			std::ostringstream text;
			text << "openi2pd version " << I2PD_VERSION << " (" << I2P_VERSION << ")\n";
			if (outcome == CmdlineOutcome::Help)
			{
				text << m_OptionsDesc;
				return text.str ();
			}
			text << "Boost version " << BOOST_VERSION / 100000 << "." // maj. version
				 << BOOST_VERSION / 100 % 1000 << "." // min. version
				 << BOOST_VERSION % 100 // patch version
				 << "\n";
#if defined(OPENSSL_VERSION_TEXT)
			text << OPENSSL_VERSION_TEXT << "\n";
#endif
#if defined(LIBRESSL_VERSION_TEXT)
			text << LIBRESSL_VERSION_TEXT << "\n";
#endif
			return text.str ();
		}

#if defined(_WIN32)
		/*
		 * Write @a text completely to @a handle.
		 * @return false on the first failed or empty write.
		 *
		 * A synchronous write keeps the banner ahead of process
		 * termination without relying on CRT buffering or iostreams. The
		 * text is written in 16 KiB chunks, and only handle operations are
		 * used: no window, dialog or console state is touched.
		 */
		bool WriteAll (HANDLE handle, std::string_view text)
		{
			size_t offset = 0;
			while (offset < text.size ())
			{
				const DWORD chunk = static_cast<DWORD> (std::min<size_t> (text.size () - offset, 0x4000));
				DWORD written = 0;
				if (!WriteFile (handle, text.data () + offset, chunk, &written, nullptr) || written == 0) return false;
				offset += written;
			}
			return true;
		}

		/*
		 * Write @a text to one inherited standard handle.
		 * @param which STD_OUTPUT_HANDLE or STD_ERROR_HANDLE.
		 * @param text trusted text to publish.
		 * @return true when the handle accepted the whole text.
		 *
		 * A handle the caller did not provide is treated as absent: a
		 * console-less start can leave a stale console handle behind, and
		 * writing to it fails with a non-zero last error. Nothing is
		 * attached, allocated or reopened, so a missing or invalid handle
		 * cannot block the answer.
		 */
		bool WriteStandardHandle (DWORD which, std::string_view text)
		{
			const HANDLE handle = GetStdHandle (which);
			if (handle == nullptr || handle == INVALID_HANDLE_VALUE) return false;
			// GetFileType() does not clear the last error on success, so a
			// stale value from any earlier call must not decide this: only
			// an error this call sets marks the handle as unusable. A
			// FILE_TYPE_UNKNOWN with a clear error is a device we can still
			// write to.
			SetLastError (NO_ERROR);
			if (GetFileType (handle) == FILE_TYPE_UNKNOWN && GetLastError () != NO_ERROR) return false;
			return WriteAll (handle, text);
		}
#endif

		/*
		 * Publish @a text to the process standard output.
		 *
		 * The informational text is ASCII, so it renders identically under
		 * any console code page; this path runs before the Windows
		 * code-page setup in the daemon on purpose and must not depend on
		 * it.
		 *
		 * Only handles the caller inherited are used. A POSIX console build
		 * writes through stdio and flushes, because a caller may terminate
		 * without running exit-time flushes. The Windows router is a
		 * GUI-subsystem image: it writes synchronously to the inherited
		 * standard-output handle (a test-driver pipe, a shell redirection or
		 * a service manager provides one) and falls back to the inherited
		 * standard-error handle. It never attaches to or allocates a console
		 * and never opens CONOUT$: borrowing a console sends the answer to an
		 * invisible sink the caller cannot read, and console attachment is
		 * the one step that can wait on console state. A start with neither
		 * handle therefore publishes nothing, and the exit status is the
		 * only signal.
		 */
		void WriteStandardOutput (const std::string & text)
		{
#if defined(_WIN32)
			if (WriteStandardHandle (STD_OUTPUT_HANDLE, text)) return;
			WriteStandardHandle (STD_ERROR_HANDLE, text);
#else
			std::fwrite (text.data (), 1, text.size (), stdout);
			std::fflush (stdout);
#endif
		}

		// Parser outcomes use inherited stderr without CRT console state.
		// Call only with trusted labels, never rejected operands.
		void WriteParserError (std::string_view text)
		{
#if defined(_WIN32)
			WriteStandardHandle (STD_ERROR_HANDLE, text);
#else
			std::fwrite (text.data (), 1, text.size (), stderr);
			std::fflush (stderr);
#endif
		}

	} // namespace

	int PublishInformationalResponse (CmdlineOutcome outcome)
	{
		// Proceed is not an informational request: answering it with
		// success and no text would be a silent no-op, so report the
		// programming error through the exit status instead.
		if (outcome == CmdlineOutcome::Proceed) return EXIT_FAILURE;
		WriteStandardOutput (RenderInformationalResponse (outcome));
		return EXIT_SUCCESS;
	}

	CmdlineOutcome ClassifyInformationalRequest (int argc, char * argv[])
	{
		// Startup-only probe: Init resets process options before parsing
		// into a local map. Malformed input and explicit credentials must
		// reach the normal parser's refusal rather than publish a banner.
		Init ();
		try
		{
			variables_map options;
			store (parse_command_line (argc, argv, m_OptionsDesc, CommandLineStyle ()), options);
			if (HasCommandLineCredential (options)) return CmdlineOutcome::Proceed;
			if (options.count ("help") || options.count ("h")) return CmdlineOutcome::Help;
			if (options.count ("version")) return CmdlineOutcome::Version;
		}
		catch (const boost::program_options::error &)
		{
			// ParseCmdline() reports it with the platform-appropriate
			// diagnostic.
		}
		return CmdlineOutcome::Proceed;
	}

	/*
	 * @brief Parse the command line into the global option map.
	 *
	 * Guessing of long option names is disabled so a typo cannot silently
	 * select a different option. Proxy credentials are rejected here on
	 * purpose: a command line value is visible in the process list and in
	 * shell history and may also be echoed by a fatal parse diagnostic, so
	 * the credential options are configuration-file only. Only a standalone
	 * daemon owns process termination. The embedded parser reports failure
	 * to its caller without invoking the daemon's fatal error callback.
	 */
	void ParseCmdline (int argc, char * argv[], bool ignoreUnknown)
	{
		try
		{
			const int style = CommandLineStyle ();
			if (ignoreUnknown)
			{
				const auto parsed
					= command_line_parser (argc, argv).options (m_OptionsDesc).style (style).allow_unregistered ().run ();
				for (const auto & option : parsed.options)
					if (option.unregistered && option.string_key.starts_with ("privsep."))
						throw std::invalid_argument ("Unknown privilege separation option");
				store (parsed, m_Options);
			}
			else
				store (parse_command_line (argc, argv, m_OptionsDesc, style), m_Options);
		}
		catch (const boost::program_options::error &)
		{
			// Parser exception text can contain rejected operands.
			if (ignoreUnknown) throw std::invalid_argument ("Error while parsing arguments");
			ThrowFatal ("Error while parsing arguments");
			WriteParserError ("Error while parsing arguments\n");
			exit (EXIT_FAILURE);
		}

		// Credentials are configuration-file only: a command-line value would
		// be visible in process listings and shell history.
		if (HasCommandLineCredential (m_Options))
		{
			if (ignoreUnknown) throw std::invalid_argument ("Credentials are configuration-file only");
			ThrowFatal (
				"Proxy authentication credentials must be set in the configuration file, not on the command line");
			WriteParserError ("Proxy credentials are configuration-file only\n");
			// Reporting callbacks may return, including a Windows dialog.
			// Refusal must still precede informational output or startup.
			std::exit (EXIT_FAILURE);
		}

		if (!ignoreUnknown && (m_Options.count ("help") || m_Options.count ("h")))
		{
			// Nothing is acquired before this point, so skipping exit-time
			// teardown cannot leak a service or a worker; the publisher has
			// already written the response synchronously.
			std::_Exit (PublishInformationalResponse (CmdlineOutcome::Help));
		}
		else if (!ignoreUnknown && m_Options.count ("version"))
		{
			std::_Exit (PublishInformationalResponse (CmdlineOutcome::Version));
		}
	}

	static void ParseConfigFile (const std::string & path, bool embedded)
	{
		if (path == "") return;

		std::ifstream config (path, std::ios::in);

		if (!config.is_open ())
		{
			if (embedded) throw std::invalid_argument ("Missing or unreadable config file");
			ThrowFatal ("Missing or unreadable config file");
			WriteParserError ("Missing or unreadable config file\n");
			exit (EXIT_FAILURE);
		}

		try
		{
			const auto parsed = boost::program_options::parse_config_file (config, m_OptionsDesc);
			if (config.bad ()) throw boost::program_options::error ("Unreadable config file");
			store (parsed, m_Options);
		}
		catch (const boost::program_options::error &)
		{
			// A malformed line or value can itself carry credentials.
			if (embedded) throw std::invalid_argument ("Error while parsing config file");
			ThrowFatal ("Error while parsing config file");
			WriteParserError ("Error while parsing config file\n");
			exit (EXIT_FAILURE);
		}
	}

	void ParseConfig (const std::string & path)
	{
		ParseConfigFile (path, false);
	}

	void ParseEmbeddedConfig ()
	{
		std::string path;
		GetOption ("conf", path);
		if (!IsDefault ("conf") && path.empty ()) throw std::invalid_argument ("Missing config file path");
		ParseConfigFile (path, true);
		// Workers belong to the daemon supervisor. The embeddable core has
		// no inherited worker channels. Check explicit requests before any
		// filesystem initialization, key loading, logging or reseeding.
		for (const auto & [key, option] : m_Options)
		{
			if (!key.starts_with ("privsep.") || option.defaulted ()) continue;
			if (const auto * enabled = boost::any_cast<bool> (&option.value ()); enabled && !*enabled) continue;
			if (const auto * text = boost::any_cast<std::string> (&option.value ()); text && text->empty ()) continue;
			throw std::invalid_argument ("Privilege separation requires the daemon supervisor");
		}
	}

	bool IsValidAddressBookUpdateIntervalHours (int hours) noexcept
	{
		return hours >= ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MIN && hours <= ADDRESSBOOK_UPDATE_INTERVAL_HOURS_MAX;
	}

	int GetAddressBookUpdateIntervalHours ()
	{
		int hours = ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT;
		if (!GetOption ("addressbook.updateintervalhours", hours)) return ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT;
		return IsValidAddressBookUpdateIntervalHours (hours) ? hours : ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT;
	}

	void Finalize ()
	{
		notify (m_Options);
		bool enabled;
		if (GetOption ("ntcp2.enabled", enabled) && enabled)
		{
			const auto proxy = TransportProxy::Read (RouterTransport::NTCP2);
			if (!proxy)
				throw std::invalid_argument ("Invalid NTCP2 proxy. Use http://host:port or socks://host:port.");
			bool mesh;
			if (proxy->kind != TransportProxy::Kind::Direct && GetOption ("meshnets.yggdrasil", mesh) && mesh)
				throw std::invalid_argument ("The NTCP2 proxy cannot serve direct Yggdrasil connections.");
		}
		if (GetOption ("ssu2.enabled", enabled) && enabled && !TransportProxy::Read (RouterTransport::SSU2))
			throw std::invalid_argument ("Invalid SSU2 proxy. Use socks://numeric-address:port.");
		bool verify = true;
		if (GetOption ("reseed.verify", verify) && !verify)
			throw std::invalid_argument ("SU3 verification is mandatory. Remove reseed.verify or set it to true.");
		int interval = ADDRESSBOOK_UPDATE_INTERVAL_HOURS_DEFAULT;
		if (GetOption ("addressbook.updateintervalhours", interval)
			&& !IsValidAddressBookUpdateIntervalHours (interval))
			throw std::invalid_argument ("addressbook.updateintervalhours must be between 1 and 168 hours.");
	}

	bool IsDefault (const char * name)
	{
		if (!m_Options.count (name)) throw "try to check non-existent option";

		if (m_Options[name].defaulted ()) return true;
		return false;
	}

	bool GetOptionAsAny (const char * name, boost::any & value)
	{
		if (!m_Options.count (name)) return false;
		value = m_Options[name];
		return true;
	}

	bool GetOptionAsAny (const std::string & name, boost::any & value)
	{
		return GetOptionAsAny (name.c_str (), value);
	}

} // namespace config
} // namespace i2p

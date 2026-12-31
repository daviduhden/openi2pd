/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: tunnel input admission, recovery and budgets.
 */

#include <cassert>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <boost/property_tree/ptree.hpp>
#include "ClientContext.h"
#include "FS.h"
#include "PersistentStorage.h"
#include "TemporaryDirectory.h"
#include "TunnelConfigInput.h"
#include "libi2pd_client/TunnelConfigParser.h"

namespace i2p::client
{
	struct TunnelInventoryTestAccess
	{
		static bool ReadStartup (ClientContext & client)
		{
			std::lock_guard lock (client.m_TunnelLifecycle);
			return client.ReadTunnels ();
		}

#ifndef NO_TORRENTS
		static void CheckRefusedTorrent (bool share)
		{
			boost::asio::io_context service;
			ClientContext client;
			std::shared_ptr<ClientDestination> owner;
			if (share)
			{
				i2p::data::PrivateKeys keys;
				assert (client.LoadPrivateKeys (keys, "refused.identity"));
				owner = client.CreateNewLocalDestination (service, keys, false);
				assert (owner && !owner->IsPublic ());
			}
			// A regular file in place of the requested storage directory
			// prevents activation before a worker can start. The private
			// owner must survive, and a fresh owner must be retired.
			assert (ReadStartup (client) && client.m_ApplyFailure);
			assert (client.m_TorrentsTunnels.empty () && client.m_ActiveSections.empty ());
			assert (client.GetTorrentsRPCServersSnapshot ().empty () && client.TunnelInventory ().empty ());
			assert (client.GetDestinationsList ().size () == static_cast<std::size_t> (share));
			if (share)
			{
				assert (client.FindLocalDestination (owner->GetIdentHash ()) == owner);
				assert (!owner->IsPublic () && owner->GetRefCounter () == 0);
			}
			service.stop ();
			client.Stop ();
		}

		static void CheckTorrentRPC (const std::filesystem::path & root)
		{
			using namespace i2p::torrents;
			boost::asio::io_context service;
			ClientContext client;
			i2p::data::PrivateKeys keys;
			assert (client.LoadPrivateKeys (keys, "transient-rpc"));
			auto owner = std::make_shared<ClientDestination> (service, keys, false);
			auto tunnel = std::make_shared<TorrentsTunnel> ("rpc", owner, root.string (), "", false);
			auto server = std::make_shared<TorrentsRPCServer> ("127.0.0.1", 0);
			const auto port = server->GetEndpoint ().port ();
			client.m_TorrentsRPCServers.emplace (port, server);
			boost::property_tree::ptree section;
			auto prepare = [&] (bool auth)
			{
				std::lock_guard lock (client.m_TunnelLifecycle);
				return client.PrepareTorrentsRPCServer (section, tunnel, auth);
			};
			assert (!prepare (false));
			section.put ("rpcport", "-1");
			assert (!prepare (false));
			section.put ("rpcport", port);
			section.put ("rpcaddress", "127.0.0.2");
			assert (!prepare (false));
			section.put ("rpcaddress", "127.0.0.1");
			assert (!prepare (true));
			assert (!server->GetTunnel ("/rpc"));
			section.put ("rpcuser", "fixture");
			section.put ("rpcpass", "fixture");
			assert (prepare (true) == server);
			assert (!prepare (false));
			assert (server->GetTunnel ("/rpc") == tunnel && server->GetAuth ("/rpc").first);
			assert (server->GetTunnel ("/rpc/") == tunnel && server->GetAuth ("/rpc/").first);
			section.put ("rpcpath", "alternate");
			assert (prepare (false) == server);
			assert (server->GetTunnel ("/alternate/rpc") == tunnel && !server->GetAuth ("/alternate/rpc").first);
			assert (client.GetTorrentsRPCServersSnapshot ().size () == 1);
			client.Stop ();
			assert (client.GetTorrentsRPCServersSnapshot ().empty ());
		}
#endif
	};
}

namespace
{
	namespace fs = std::filesystem;
	using namespace i2p::fs;
	using namespace i2p::client;

	void Write (const fs::path & path, std::string_view text)
	{
		std::ofstream out (path, std::ios::binary | std::ios::trunc);
		if (!text.empty ()) out.write (text.data (), static_cast<std::streamsize> (text.size ()));
		out.close ();
		assert (out);
	}

	std::optional<std::string_view> Field (const boost::property_tree::ptree & section, std::string_view key)
	{
		for (const auto & entry : section)
			if (std::string_view (entry.first) == key && entry.second.empty ())
				return std::string_view (entry.second.data ());
		return std::nullopt;
	}

	std::string_view RequiredField (const boost::property_tree::ptree & section, std::string_view key)
	{
		const auto value = Field (section, key);
		assert (value);
		return *value;
	}

	void TestJavaImportCompatibility ()
	{
		i2p::SecureBytes source;
		boost::property_tree::ptree sections;
		auto parse = [&] (std::string_view text)
		{
			source.assign (text);
			assert (ParseTunnelSections (source, TunnelParseMode::Reload, sections, 16));
		};

		parse ("[client]\ntype=client\ninterface=127.0.0.2\nlistenPort=17001\n"
			   "targetDestination=example.i2p\nsharedClient=true\n"
			   "option.i2cp.delayOpen=true\n"
			   "option.i2cp.destination.sigType=EdDSA_SHA512_Ed25519\n"
			   "option.i2cp.leaseSetEncType=6,4\n"
			   "option.i2cp.reduceIdleTime=60000\noption.i2cp.closeIdleTime=120000\n"
			   "option.i2cp.newDestOnResume=true\noption.inbound.length=2\n"
			   "option.outbound.length=3\noption.i2p.streaming.maxWindowSize=16\n"
			   "option.crypto.tagsToSend=20\noption.i2cp.leaseSetOption.0=_http._tcp=80,service=web\n");
		auto & client = sections.get_child ("client");
		assert (RequiredField (client, "address") == "127.0.0.2");
		assert (RequiredField (client, "port") == "17001");
		assert (RequiredField (client, "destination") == "example.i2p");
		assert (RequiredField (client, "keys") == "shareddest");
		assert (RequiredField (client, "i2cp.delayOpen") == "true" && ReadTunnelDelayOpen (client));
		assert (RequiredField (client, "signaturetype") == "7");
		assert (RequiredField (client, "i2cp.leaseSetEncType") == "6,4");
		assert (RequiredField (client, "i2cp.reduceIdleTime") == "60000");
		assert (RequiredField (client, "i2cp.closeIdleTime") == "120000");
		assert (RequiredField (client, "i2cp.newDestOnResume") == "true");
		assert (RequiredField (client, "inbound.length") == "2");
		assert (RequiredField (client, "outbound.length") == "3");
		assert (RequiredField (client, "i2p.streaming.maxWindowSize") == "16");
		assert (RequiredField (client, "crypto.tagsToSend") == "20");
		assert (RequiredField (client, "i2cp.leaseSetOption.0") == "_http._tcp=80,service=web");
		for (const auto * alias : { "interface", "listenPort", "targetDestination", "sharedClient",
				 "option.i2cp.delayOpen", "option.i2cp.destination.sigType", "option.inbound.length" })
			assert (!Field (client, alias));

		// A persistent Java client key wins over sharedClient=true; DCC
		// opt-in is consumed because the native filter always refuses it.
		parse ("[irc]\ntype=ircclient\ninterface=127.0.0.1\nlistenPort=17002\n"
			   "targetDestination=chat.example.i2p\nprivKeyFile=client.dat\n"
			   "sharedClient=true\noption.persistentClientKey=true\n"
			   "option.i2ptunnel.ircclient.enableDCC=true\n");
		auto & irc = sections.get_child ("irc");
		assert (RequiredField (irc, "keys") == "client.dat");
		assert (!Field (irc, "sharedClient") && !Field (irc, "privKeyFile"));
		assert (!Field (irc, "i2ptunnel.ircclient.enableDCC")
			&& !Field (irc, "option.i2ptunnel.ircclient.enableDCC"));

		// Java client key file is ignored unless persistentClientKey is
		// true; the default remains a transient native identity.
		parse ("[ephemeral]\ntype=client\nlistenPort=17003\ntargetDestination=example.i2p\n"
			   "privKeyFile=ignored.dat\nsharedClient=false\noption.persistentClientKey=false\n");
		auto & ephemeral = sections.get_child ("ephemeral");
		assert (!Field (ephemeral, "keys") && !Field (ephemeral, "privKeyFile") && !Field (ephemeral, "sharedClient"));

		// Streamr client fields follow the same listener/destination
		// aliases but native Streamr requires transient keys.
		parse ("[streamr]\ntype=streamrclient\ntargetHost=127.0.0.1\nlistenPort=12030\n"
			   "targetDestination=stream.example.i2p\nprivKeyFile=ignored.dat\n"
			   "sharedClient=true\noption.persistentClientKey=true\n");
		auto & streamr = sections.get_child ("streamr");
		assert (RequiredField (streamr, "address") == "127.0.0.1");
		assert (RequiredField (streamr, "port") == "12030");
		assert (RequiredField (streamr, "destination") == "stream.example.i2p");
		assert (!Field (streamr, "keys") && !Field (streamr, "privKeyFile") && !Field (streamr, "sharedClient"));

		// Java useSSL maps to listener TLS for clients and backend TLS
		// for servers; unsupported proxy listener TLS fails closed.
		parse ("[tls-client]\ntype=client\nlistenPort=17004\ntargetDestination=example.i2p\n"
			   "option.useSSL=true\n");
		auto & tlsClient = sections.get_child ("tls-client");
		assert (RequiredField (tlsClient, "listentls") == "true" && !Field (tlsClient, "useSSL"));
		parse ("[tls-irc]\ntype=ircclient\nlistenPort=17005\ntargetDestination=example.i2p\n"
			   "useSSL=false\n");
		auto & tlsIrc = sections.get_child ("tls-irc");
		assert (RequiredField (tlsIrc, "listentls") == "false" && !Field (tlsIrc, "useSSL"));
		parse ("[tls-proxy-off]\ntype=httpclient\nlistenPort=17006\noption.useSSL=false\n");
		auto & tlsProxyOff = sections.get_child ("tls-proxy-off");
		assert (!Field (tlsProxyOff, "useSSL") && !Field (tlsProxyOff, "listentls")
			&& !Field (tlsProxyOff, "ssl"));
		parse ("[tls-web-false]\ntype=httpserver\ntargetHost=127.0.0.1\ntargetPort=80\n"
			   "option.useSSL=false\n");
		assert (RequiredField (sections.get_child ("tls-web-false"), "ssl") == "false");

		parse ("[case-delay]\ntype=client\nlistenPort=17007\ntargetDestination=example.i2p\n"
			   "option.I2CP.DelayOpen=TRUE\n");
		auto & caseDelay = sections.get_child ("case-delay");
		assert (RequiredField (caseDelay, "i2cp.delayOpen") == "TRUE" && ReadTunnelDelayOpen (caseDelay));
		assert (!Field (caseDelay, "option.I2CP.DelayOpen"));

		// Java server fields and HTTP options.
		parse ("[web]\ntype=httpserver\ntargetHost=127.0.0.1\ntargetPort=8080\n"
			   "spoofedHost=site.example\nprivKeyFile=site.dat\n"
			   "option.useSSL=true\noption.enableUniqueLocal=false\n"
			   "option.i2cp.accessList=peer.b32.i2p\n"
			   "option.postCheckTime=300\noption.postBanTime=1200\noption.postTotalBanTime=600\n"
			   "option.maxPosts=3\noption.maxTotalPosts=5\n"
			   "option.rejectInproxy=true\noption.rejectReferer=false\n"
			   "option.rejectUserAgents=true\noption.userAgentRejectList=BadBot\n"
			   "option.keepalive.i2p=false\noption.i2pheaders=false\n"
			   "option.i2ptunnel.gzip=false\n"
			   "option.targetForPort.443=127.0.0.1:8443\n"
			   "option.spoofedHost.443=secure.example\n");
		auto & web = sections.get_child ("web");
		assert (RequiredField (web, "host") == "127.0.0.1");
		assert (RequiredField (web, "port") == "8080");
		assert (RequiredField (web, "hostoverride") == "site.example");
		assert (RequiredField (web, "keys") == "site.dat");
		assert (RequiredField (web, "ssl") == "true");
		assert (RequiredField (web, "enableuniquelocal") == "false");
		assert (RequiredField (web, "i2cp.accessList") == "peer.b32.i2p");
		assert (RequiredField (web, "postCheckTime") == "300" && RequiredField (web, "postBanTime") == "1200"
			&& RequiredField (web, "postTotalBanTime") == "600");
		assert (RequiredField (web, "maxPosts") == "3" && RequiredField (web, "maxTotalPosts") == "5");
		assert (RequiredField (web, "rejectInproxy") == "true" && RequiredField (web, "rejectReferer") == "false");
		assert (RequiredField (web, "rejectUserAgents") == "true"
			&& RequiredField (web, "userAgentRejectList") == "BadBot");
		assert (RequiredField (web, "keepalive.i2p") == "false" && RequiredField (web, "i2pheaders") == "false");
		assert (RequiredField (web, "httpgzip") == "false");
		assert (RequiredField (web, "targetForPort.443") == "127.0.0.1:8443");
		assert (RequiredField (web, "spoofedHost.443") == "secure.example");
		for (const auto * alias : { "targetHost", "targetPort", "spoofedHost", "privKeyFile", "option.useSSL",
				 "option.maxPosts", "option.keepalive.i2p", "option.i2ptunnel.gzip", "option.targetForPort.443",
				 "option.spoofedHost.443" })
			assert (!Field (web, alias));

		// Java HTTP proxy/proxy auth and Java SOCKS mappings.
		parse ("[proxy]\ntype=httpclient\ninterface=127.0.0.1\nlistenPort=4445\n"
			   "proxyList=squid.i2p\nsharedClient=false\n"
			   "option.i2ptunnel.httpclient.sendUserAgent=true\n"
			   "option.i2ptunnel.httpclient.disableAddressHelper=true\n"
			   "option.i2ptunnel.gzip=true\n"
			   "option.proxyAuth=digest\noption.proxyUsername=user\noption.proxyPassword=pass\n"
			   "option.proxy.auth.user.sha256=hash\n");
		auto & proxy = sections.get_child ("proxy");
		assert (RequiredField (proxy, "address") == "127.0.0.1");
		assert (RequiredField (proxy, "port") == "4445");
		assert (RequiredField (proxy, "outproxy") == "squid.i2p");
		assert (RequiredField (proxy, "senduseragent") == "true");
		assert (RequiredField (proxy, "addresshelper") == "false");
		assert (RequiredField (proxy, "httpgzip") == "true");
		assert (RequiredField (proxy, "auth.enabled") == "true");
		assert (RequiredField (proxy, "auth.type") == "digest");
		assert (RequiredField (proxy, "auth.username") == "user");
		assert (RequiredField (proxy, "auth.password") == "pass");
		assert (RequiredField (proxy, "auth.realm") == "I2P HTTP Proxy");
		assert (Field (proxy, "option.proxy.auth.user.sha256") == "hash");

		parse ("[socks]\ntype=sockstunnel\ninterface=127.0.0.1\nlistenPort=14447\n"
			   "proxyList=proxy.i2p\noption.outproxyType=socks\n"
			   "option.proxyAuth=true\noption.proxyUsername=u\noption.proxyPassword=p\n"
			   "option.ipmapping.192.0.2.1=alias.example.i2p\noption.i2cp.dontPublishLeaseSet=true\n");
		auto & socks = sections.get_child ("socks");
		assert (RequiredField (socks, "address") == "127.0.0.1");
		assert (RequiredField (socks, "port") == "14447");
		assert (Field (socks, "proxyList") == "proxy.i2p" && !Field (socks, "outproxy"));
		assert (RequiredField (socks, "outproxytype") == "socks5");
		assert (RequiredField (socks, "auth.enabled") == "true");
		assert (RequiredField (socks, "auth.username") == "u");
		assert (RequiredField (socks, "auth.password") == "p");
		assert (RequiredField (socks, "ipmapping.192.0.2.1") == "alias.example.i2p");
		assert (RequiredField (socks, "i2cp.dontPublishLeaseSet") == "true");

		// Java bidir fields map to the paired proxy port and backend.
		parse ("[bidir]\ntype=httpbidirserver\ninterface=0.0.0.0\nlistenPort=4450\n"
			   "targetHost=127.0.0.1\ntargetPort=8080\nspoofedHost=site.example\nprivKeyFile=shared.dat\n");
		auto & bidir = sections.get_child ("bidir");
		assert (RequiredField (bidir, "host") == "127.0.0.1" && RequiredField (bidir, "port") == "8080");
		assert (RequiredField (bidir, "proxyport") == "4450");
		assert (RequiredField (bidir, "hostoverride") == "site.example");
		assert (!Field (bidir, "address") && Field (bidir, "interface") == "0.0.0.0");

		// Disabled Java proxy authentication drops stale credentials; an
		// enabled Digest config without plaintext credentials keeps
		// auth.enabled=true with no auth.password so the native proxy
		// rejects every request instead of falling back to an open one.
		parse ("[disabled-auth]\ntype=httpproxy\nlistenPort=4446\nproxyAuth=false\n"
			   "proxyUsername=stale\nproxyPassword=stale\n");
		auto & disabled = sections.get_child ("disabled-auth");
		assert (RequiredField (disabled, "auth.enabled") == "false");
		assert (!Field (disabled, "auth.username") && !Field (disabled, "auth.password"));
		parse ("[hash-only]\ntype=httpproxy\nlistenPort=4447\n"
			   "option.proxyAuth=digest\noption.proxy.auth.user.sha256=hash\n");
		auto & hashOnly = sections.get_child ("hash-only");
		assert (RequiredField (hashOnly, "auth.enabled") == "true");
		assert (RequiredField (hashOnly, "auth.type") == "digest");
		assert (RequiredField (hashOnly, "auth.realm") == "I2P HTTP Proxy");
		assert (!Field (hashOnly, "auth.username") && !Field (hashOnly, "auth.password"));

		// Equal canonical aliases collapse; conflicting aliases or
		// malformed mapped values fail the parse without echoing values.
		parse ("[equal]\ntype=client\ninterface=127.0.0.1\naddress=127.0.0.1\n"
			   "listenPort=12345\nport=12345\noption.i2p.streaming.maxWindowSize=16\n"
			   "i2p.streaming.maxWindowSize=16\n");
		auto & equal = sections.get_child ("equal");
		assert (RequiredField (equal, "address") == "127.0.0.1" && RequiredField (equal, "port") == "12345");
		assert (!Field (equal, "interface") && !Field (equal, "listenPort"));
		for (const auto text : { "[x]\ntype=client\ninterface=127.0.0.1\naddress=127.0.0.2\n",
				 "[x]\ntype=client\noption.i2cp.delayOpen=true\ni2cp.delayOpen=false\n",
				 "[x]\ntype=client\noption.i2cp.delayOpen=true\noption.I2CP.DelayOpen=false\n",
				 "[x]\ntype=client\noption.i2cp.delayOpen=maybe\n",
				 "[x]\ntype=client\ni2cp.delayOpen=maybe\n",
				 "[x]\ntype=server\ni2cp.delayOpen=maybe\n",
				 "[x]\ntype=client\noption.i2cp.destination.sigType=Unknown\n",
				 "[x]\ntype=httpclient\noption.useSSL=true\n",
				 "[x]\ntype=connectclient\nuseSSL=true\n",
				 "[x]\ntype=sockstunnel\noption.useSSL=true\n",
				 "[x]\ntype=client\noption.useSSL=maybe\n",
				 "[x]\ntype=httpserver\nuseSSL=maybe\n",
				 "[x]\ntype=httpproxy\nproxyAuth=true\noption.proxyAuth=false\n" })
		{
			source.assign (text);
			bool refused = false;
			try
			{
				(void)ParseTunnelSections (source, TunnelParseMode::Reload, sections, 16);
			}
			catch (const std::invalid_argument &)
			{
				refused = true;
			}
			assert (refused);
		}
	}

	void TestSelection ()
	{
		i2p::test::TemporaryDirectory temporary;
		const auto primary = temporary.Path () / "tunnels.conf";
		const auto fragments = temporary.Path () / "fragments";
		auto read = [&] { return ReadTunnelConfigInputs (primary.string (), fragments.string ()); };
		auto rejected = [&]
		{
			try
			{
				(void)read ();
				return false;
			}
			catch (const std::runtime_error &)
			{
				return true;
			}
		};
		assert (read ().files.empty ());
		assert (fs::create_directory (fragments));
		Write (primary, "");
		bool blocked = false;
		try
		{
			(void)ReadTunnelConfigInputs ((primary / "extra.conf").string (), fragments.string ());
		}
		catch (const std::runtime_error &)
		{
			blocked = true;
		}
		assert (blocked);
		Write (fragments / "ignored.conf.tmp", "[ignored]\nvalue=1");
		Write (fragments / "ignored.CONF", "[ignored]\nvalue=2");
		assert (read ().files.size () == 1);
		const auto native = fragments / fs::path (u8"\u2603.conf");
		Write (native, "[selected]\nvalue=3");
		{
			const auto snapshot = read ();
			assert (snapshot.files.size () == 2 && snapshot.files.back ().path == native);
			assert (snapshot.files.back ().bytes.as_string_view () == "[selected]\nvalue=3");
		}
		assert (fs::remove (native));
		Write (fragments / ".conf", "a=1");
		Write (fragments / ".hidden.conf", "b=1");
		Write (primary, std::string (MAX_TUNNEL_CONFIG_BYTES - 6, ' '));
		{
			auto snapshot = read ();
			assert (snapshot.remaining == 0 && snapshot.files.size () == 3);
			assert (snapshot.files.front ().bytes.size () == MAX_TUNNEL_CONFIG_BYTES - 6);
		}
		Write (fragments / "one.conf", "a");
		assert (rejected ());
		Write (primary, std::string { 'A', '\0', 'B' });
		assert (rejected ());
		Write (primary, "");
		for (std::size_t i = 4; i < MAX_TUNNEL_CONFIG_FILES; ++i)
			Write (fragments / (std::to_string (i) + ".conf"), "");
		assert (read ().files.size () == MAX_TUNNEL_CONFIG_FILES);
		Write (fragments / "extra.conf", "");
		assert (rejected ());
	}

	void TestRecovery ()
	{
		i2p::test::TemporaryDirectory temporary;
		const auto path = temporary.Path () / "tunnels.conf";
		Write (path, "[first]\r\nport=1\r\n[bad]\r\nbroken\r\n  [last]\nport=2");
		auto snapshot = ReadTunnelConfigInputs (path.string (), (temporary.Path () / "empty").string ());
		Write (path, "[replacement]\nport=3\n");
		auto & source = snapshot.files.front ().bytes;
		boost::property_tree::ptree sections;
		assert (!ParseTunnelSections (source, TunnelParseMode::Startup, sections, 2));
		assert (sections.size () == 2 && sections.get<int> ("first.port") == 1
			&& sections.get<int> ("last.port") == 2);
		bool refused = false;
		try
		{
			(void)ParseTunnelSections (source, TunnelParseMode::Reload, sections, 2);
		}
		catch (const boost::property_tree::ini_parser_error &)
		{
			refused = true;
		}
		assert (refused);
		refused = false;
		try
		{
			(void)ParseTunnelSections (source, TunnelParseMode::Startup, sections, 1);
		}
		catch (const std::length_error &)
		{
			refused = true;
		}
		assert (refused);
		source.clear ();
		assert (ParseTunnelSections (source, TunnelParseMode::Reload, sections, 0) && sections.empty ());
		source.assign ("[valid]\nport=4\n");
		assert (ParseTunnelSections (source, TunnelParseMode::Reload, sections, 1));
		assert (sections.size () == 1 && sections.get<int> ("valid.port") == 4);
	}

	void TestSectionLimit ()
	{
		std::string text = "[empty]\n; comment\n# another\n";
		for (std::size_t i = 0; i < MAX_TUNNEL_CONFIG_SECTIONS; ++i)
			text += "[section" + std::to_string (i) + "]\nport=4\n";
		i2p::SecureBytes source;
		source.assign (text);
		boost::property_tree::ptree sections;
		assert (ParseTunnelSections (source, TunnelParseMode::Reload, sections, MAX_TUNNEL_CONFIG_SECTIONS));
		assert (sections.size () == MAX_TUNNEL_CONFIG_SECTIONS);
		text += "[extra]\nport=5";
		source.assign (text);
		assert (!FitsTunnelSectionBudget (text, MAX_TUNNEL_CONFIG_SECTIONS));
		for (const auto mode : { TunnelParseMode::Startup, TunnelParseMode::Reload })
		{
			bool refused = false;
			try
			{
				(void)ParseTunnelSections (source, mode, sections, MAX_TUNNEL_CONFIG_SECTIONS);
			}
			catch (const std::length_error &)
			{
				refused = true;
			}
			assert (refused);
		}
	}

	void TestStoragePolicy ()
	{
		i2p::SecureBytes source;
		boost::property_tree::ptree sections;
		auto option = [&] (const std::string & fields)
		{
			source.assign ("[torrent]\ntype=torrents\n" + fields);
			assert (ParseTunnelSections (source, TunnelParseMode::Reload, sections, 1));
			return IsolatedTorrentStorage (sections.get_child ("torrent"));
		};
		assert (!option (""));
		for (const auto value : { "true", "1", "YeS", "TRUE" })
			assert (option (std::string ("\tIsolatedStorage = ") + value + "\r\n"));
		for (const auto value : { "false", "0", "NO", "False" })
			assert (!option (std::string ("isolatedstorage=") + value));
		for (const auto value : { "", "true-more", "1x", "yes # comment", "true\nIsolatedStorage=false" })
		{
			bool refused = false;
			try
			{
				(void)option (std::string ("isolatedstorage=") + value);
			}
			catch (const std::invalid_argument &)
			{
				refused = true;
			}
			assert (refused);
		}
		source.assign ("[invalid]\nbroken\n\v[torrent]\ntype=torrents\nIsolatedStorage=YeS\n");
		assert (!ParseTunnelSections (source, TunnelParseMode::Startup, sections, 1));
		assert (IsolatedTorrentStorage (sections.get_child ("torrent")));
	}

	void TestFilterBudget ()
	{
		// Exercise the real preview reader, including the fixed private
		// import. Both files expand the same list and spend one budget.
		const i2p::test::TemporaryDirectory temporary;
		const auto & root = temporary.Path ();
		DetectDataDir (root.string ());
		const auto primary = root / "tunnels.conf";
		const auto fragments = root / "tunnels.d";
		assert (fs::create_directory (fragments));
		const auto peer = std::string (52, 'a') + ".b32.i2p";
		assert (AtomicWritePrivate ((root / "tunnel-filter.b32").string (), peer + "\n"));
		const std::string original = "java-v1:deny default;3/5 file tunnel-filter.b32";
		const auto expanded = "java-v1:deny default;3/5 explicit " + peer;
		const auto growth = expanded.size () - original.size ();
		const auto fields = "\ntype=server\nfilterDefinition=" + original + "\n";
		const auto fragment = "[second]" + fields;
		Write (fragments / "more.conf", fragment);
		std::string main = "[first]" + fields + "#";
		main.resize (MAX_TUNNEL_CONFIG_BYTES - fragment.size () - 2 * growth, 'x');
		Write (primary, main);
		ClientContext client;
		assert (client.PreviewTunnelReload () > 0);
		assert (client.GetTunnelReloadReport ().entries.size () == 2);
		main += 'x';
		Write (primary, main);
		assert (client.PreviewTunnelReload () == 0);
		assert (client.GetTunnelReloadReport ().entries.empty ());
		Write (primary, "[torrent]\ntype=torrents\nIsolatedStorage=true-more\n");
		assert (client.PreviewTunnelReload () == 0);
	}

	void TestTunnelKeyInput ()
	{
		const i2p::test::TemporaryDirectory temporary;
		const auto & root = temporary.Path ();
		DetectDataDir (root.string ());
		const auto path = root / "operator.identity";
		assert (ReadTunnelKeyInput (path.string ()).empty ());
		ClientContext client;
		i2p::data::PrivateKeys keys;
		assert (client.LoadPrivateKeys (keys, "operator.identity"));
		const auto published = keys.GetPublic ()->GetIdentHash ();
		assert (!AtomicCreatePrivate (path.string (), "replacement"));
		assert (client.LoadPrivateKeys (keys, "operator.identity"));
		assert (keys.GetPublic ()->GetIdentHash () == published);
		assert (!client.LoadPrivateKeys (keys, std::string ("operator.identity") + '\0' + "suffix"));

		// Delegation permits existing operator-provisioned identities
		// but grants no arbitrary path write, even on a missing read.
		i2p::data::InstallArtifactStorage ({ }, [] (auto, auto) { return false; });
		assert (client.LoadPrivateKeys (keys, "operator.identity"));
		assert (keys.GetPublic ()->GetIdentHash () == published);
		assert (!client.LoadPrivateKeys (keys, "missing.identity"));
		assert (!fs::exists (root / "missing.identity"));
		i2p::data::ClearArtifactStorage ();

		const auto second = root / "second.identity";
		fs::create_hard_link (path, second);
		assert (!client.LoadPrivateKeys (keys, "operator.identity"));
		assert (fs::equivalent (path, second));
		assert (fs::remove (second));
		assert (client.LoadPrivateKeys (keys, "operator.identity"));
		assert (keys.GetPublic ()->GetIdentHash () == published);
		Write (path, "");
		assert (!client.LoadPrivateKeys (keys, "operator.identity"));
		assert (fs::file_size (path) == 0);
		Write (path, std::string (MAX_TUNNEL_KEY_BYTES, 'x'));
		assert (ReadTunnelKeyInput (path.string ()).size () == MAX_TUNNEL_KEY_BYTES);
		Write (path, std::string (MAX_TUNNEL_KEY_BYTES + 1, 'x'));
		assert (!client.LoadPrivateKeys (keys, "operator.identity"));
		assert (fs::file_size (path) == MAX_TUNNEL_KEY_BYTES + 1);
	}

	void TestDisabledTorrent ()
	{
		const i2p::test::TemporaryDirectory temporary;
		const auto & root = temporary.Path ();
		DetectDataDir (root.string ());
		const auto path = root / "tunnels.conf";
		const std::string settings = "[paused]\ntype=torrents\ntorrentsdir=" + root.string ()
			+ "\nkeys=paused.identity\nrpcport=9091\ndhtfile=paused.dht\nIsolatedStorage=YeS\n";
		for (const auto option : { "RPCAuth=true-extra", "RPCAuth=yes\nrpcauth=false", "dht=maybe", "DHT=no\ndht=1",
				"enable=maybe", "startOnLoad=no\nSTARTONLOAD=yes" })
		{
			// A damaged preceding section triggers startup recovery.
			// The recovered section still needs an unambiguous policy.
			Write (path, "[broken]\ninvalid\n" + settings + option);
			ClientContext client;
			assert (!TunnelInventoryTestAccess::ReadStartup (client));
			assert (client.GetDestinationsList ().empty ());
			Write (path, settings + option);
			assert (client.PreviewTunnelReload () == 0);
		}
#ifndef NO_TORRENTS
		assert (fs::create_directory (root / "destinations"));
		assert (fs::create_directory (root / "tags"));
		TunnelInventoryTestAccess::CheckTorrentRPC (root);
		Write (root / "not-a-directory", "regular");
		Write (path, "[refused]\ntype=torrents\ntorrentsdir=" + (root / "not-a-directory").string ()
			+ "\nkeys=refused.identity\nisolatedstorage=true\nrpcport=9091\ndht=false\n");
		TunnelInventoryTestAccess::CheckRefusedTorrent (true);
		TunnelInventoryTestAccess::CheckRefusedTorrent (false);
		for (const auto option : { "enable=false", "startOnLoad=0", "Enable=NO" })
		{
			Write (path, settings + "RPCAuth=yes\n" + option);
			ClientContext client;
			assert (TunnelInventoryTestAccess::ReadStartup (client));
			const auto rows = client.TunnelInventory ();
			assert (rows.size () == 1 && rows.front ().name == "paused" && !rows.front ().running);
			assert (!rows.front ().controllable && !client.SetTunnelState (rows.front ().ticket, true));
			assert (client.GetDestinationsList ().empty ());
			assert (client.GetTorrentsTunnelsSnapshot ().empty ());
			assert (client.GetTorrentsRPCServersSnapshot ().empty ());
			assert (!fs::exists (root / "paused.identity"));
			assert (!fs::exists (root / "torrents"));
		}
#endif
	}

	void TestTorrentIdentity ()
	{
		for (const auto marker : { "", "transient", "transient-client" })
		{
			std::string keys (marker), dht;
			assert (ConfigureTorrentIdentity (keys, dht));
			assert (keys == (*marker ? marker : "transient") && dht == std::string (1, '\0'));
			dht = "explicit.dht";
			assert (ConfigureTorrentIdentity (keys, dht) && dht == "explicit.dht");
		}
		std::string keys = "keys/transient.dat", dht;
		assert (!ConfigureTorrentIdentity (keys, dht) && keys == "keys/transient.dat" && dht.empty ());
	}
}

int main ()
{
	TestSelection ();
	TestRecovery ();
	TestSectionLimit ();
	TestStoragePolicy ();
	TestFilterBudget ();
	TestTunnelKeyInput ();
	TestTorrentIdentity ();
	TestDisabledTorrent ();
	TestJavaImportCompatibility ();
	return 0;
}

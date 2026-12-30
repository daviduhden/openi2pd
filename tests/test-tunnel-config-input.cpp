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
	return 0;
}

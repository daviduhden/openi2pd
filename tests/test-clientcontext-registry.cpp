/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test clientcontext registry.
 *
 * Exercises ClientContext destination registration, replacement and
 * deletion against concurrent snapshot readers, requiring complete
 * consistent views without starting a router or network.
 *
 */

#include <atomic>
#include <barrier>
#include <cassert>
#include <chrono>
#include <future>
#include <limits>
#include <span>
#include <string>
#include <openssl/crypto.h>
#include <memory>
#include <thread>
#include <vector>

#include <boost/asio.hpp>
#include <boost/property_tree/ptree.hpp>

#include "ClientContext.h"
#include "Config.h"
#include "HTTPProxy.h"
#include "Destination.h"
#include "Identity.h"
#include "Modern.h"
#include "PersistentStorage.h"
#include "Timestamp.h"

namespace i2p::client
{
struct TunnelInventoryTestAccess
{
	static void CheckAgentTickets (ClientContext & registry, const std::shared_ptr<ClientDestination> & owner)
	{
		auto proxy = std::make_shared<i2p::proxy::HTTPProxy> ("main", "127.0.0.1", 0, owner);
		registry.m_HttpProxy = proxy;
		const auto review = registry.HTTPAgentState ("main");
		const auto ticket = review.substr (0, 32);
		assert (ticket.size () == 32 && review == ticket + "|anonymous|browser");
		const auto accepted = proxy->UserAgents ();
		assert (registry.HTTPAgentState ("main", "i2p", "omit").empty ());
		assert (registry.HTTPAgentState (ticket, "exit", "original").empty ());
		assert (registry.HTTPAgentState (ticket, "i2p", "omit") == "ok");
		assert (registry.HTTPAgentState (ticket, "exit", "omit").empty ());
		assert (accepted.Profile (true) == "anonymous");
		const auto changed = registry.HTTPAgentState ("main");
		assert (changed.ends_with ("|omit|browser") && !changed.starts_with (ticket));
		auto replacement = std::make_shared<i2p::proxy::HTTPProxy> ("main", "127.0.0.1", 0, owner);
		registry.m_HttpProxy = replacement;
		assert (registry.HTTPAgentState (changed.substr (0, 32), "exit", "anonymous").empty ());
		assert (replacement->UserAgents ().Profile (false) == "browser");
		registry.m_HttpProxy.reset ();
	}

	static void CheckReload ()
	{
		const ClientContext::SectionStamp stamp {};
		ClientContext::ActiveSection last { stamp };
		assert (last.Matches (stamp));
		last.needsRecovery = true;
		assert (!last.Matches (stamp));
		last = ClientContext::ActiveSection { stamp };
		assert (last.Matches (stamp));
	}

	static void PutLiteral (boost::property_tree::ptree & tree, const std::string & key, const std::string & value)
	{
		boost::property_tree::ptree child;
		child.put_value (value);
		tree.push_back (std::make_pair (key, child));
	}

	static void CheckLeaseSetSecretOptions ()
	{
		using i2p::util::Mapping;
		const std::string encodedSecret = "Y2xpZW50LXNlY3JldC1tYXJrZXI=";
		auto set = [] (const char * name, const std::string & value)
		{
			i2p::config::m_Options.insert_or_assign (
				name, boost::program_options::variable_value (value, false));
		};
		const char * prefixes[] = {
			"httpproxy.i2cp.leaseSetSecret",
			"socksproxy.i2cp.leaseSetSecret",
			"shareddest.i2cp.leaseSetSecret"
		};
		for (const auto * key : prefixes) set (key, encodedSecret);
		ClientContext registry;
		Mapping http, socks, shared;
		registry.ReadI2CPOptionsFromConfig ("httpproxy.", http);
		registry.ReadI2CPOptionsFromConfig ("socksproxy.", socks);
		registry.ReadI2CPOptionsFromConfig ("shareddest.", shared);
		assert (std::string (http[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		assert (std::string (socks[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		assert (std::string (shared[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);

		// An empty/unset option is not forwarded as a present secret.
		set ("httpproxy.i2cp.leaseSetSecret", "");
		Mapping emptyConfig;
		registry.ReadI2CPOptionsFromConfig ("httpproxy.", emptyConfig);
		assert (!emptyConfig.Contains (I2CP_PARAM_LEASESET_SECRET));
		for (const auto * key : prefixes) i2p::config::m_Options.erase (key);

		// Tunnel-section parsing forwards the same option verbatim.
		boost::property_tree::ptree sectionTree;
		PutLiteral (sectionTree, I2CP_PARAM_LEASESET_SECRET, encodedSecret);
		std::pair<const std::string, boost::property_tree::ptree> section { "secret-tunnel", sectionTree };
		Mapping tunnel;
		registry.ReadI2CPOptions (section, true, tunnel);
		assert (std::string (tunnel[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		std::pair<const std::string, boost::property_tree::ptree> emptySection { "empty-tunnel", {} };
		Mapping noSecret;
		registry.ReadI2CPOptions (emptySection, true, noSecret);
		assert (!noSecret.Contains (I2CP_PARAM_LEASESET_SECRET));
	}

	static void CheckIRCServerOptions ()
	{
		ClientContext registry;
		auto reject = [&] (const boost::property_tree::ptree & section, const std::string & needle)
		{
			bool thrown = false;
			try
			{
				(void) registry.ReadIRCServerOptions (section);
			}
			catch (const std::invalid_argument & error)
			{
				thrown = true;
				assert (std::string (error.what ()).find (needle) != std::string::npos);
				assert (std::string (error.what ()).find ("secret-pass") == std::string::npos);
			}
			assert (thrown);
		};

		boost::property_tree::ptree defaults;
		auto options = registry.ReadIRCServerOptions (defaults);
		assert (options.method == IRCServerMethod::eUser);
		assert (options.webircPassword.empty () && options.cloakKey.empty ());
		assert (options.fakeHostname == "%f.b32.i2p");
		assert (options.webircSpoofIP == "127.0.0.1");

		// Legacy webircpassword keeps its historical WEBIRC selection.
		boost::property_tree::ptree legacy;
		PutLiteral (legacy, I2P_SERVER_TUNNEL_WEBIRC_PASSWORD, "legacy-pass");
		options = registry.ReadIRCServerOptions (legacy);
		assert (options.method == IRCServerMethod::eWebirc);
		assert (options.webircPassword == "legacy-pass");
		assert (options.cloakKey.empty ());

		// An explicit method wins over the legacy toggle.
		PutLiteral (legacy, I2P_SERVER_TUNNEL_IRCSERVER_METHOD, "user");
		options = registry.ReadIRCServerOptions (legacy);
		assert (options.method == IRCServerMethod::eUser);

		// New ircserver.* options are parsed and validated.
		boost::property_tree::ptree configured;
		PutLiteral (configured, I2P_SERVER_TUNNEL_IRCSERVER_METHOD, " WEBIRC ");
		PutLiteral (configured, I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_PASSWORD, "secret-pass");
		PutLiteral (configured, I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_SPOOF_IP, "203.0.113.9");
		PutLiteral (configured, I2P_SERVER_TUNNEL_IRCSERVER_FAKE_HOSTNAME, "%c.i2p");
		PutLiteral (configured, I2P_SERVER_TUNNEL_IRCSERVER_CLOAK_KEY, "cloak-pass");
		options = registry.ReadIRCServerOptions (configured);
		assert (options.method == IRCServerMethod::eWebirc);
		assert (options.webircPassword == "secret-pass");
		assert (options.webircSpoofIP == "203.0.113.9");
		assert (options.fakeHostname == "%c.i2p");
		assert (options.cloakKey == "cloak-pass");

		// Invalid combinations fail closed without echoing secrets.
		boost::property_tree::ptree badMethod;
		PutLiteral (badMethod, I2P_SERVER_TUNNEL_IRCSERVER_METHOD, "other");
		reject (badMethod, "Invalid IRC server method");
		boost::property_tree::ptree missingPassword;
		PutLiteral (missingPassword, I2P_SERVER_TUNNEL_IRCSERVER_METHOD, "webirc");
		reject (missingPassword, "requires webircPassword");
		boost::property_tree::ptree badPassword;
		PutLiteral (badPassword, I2P_SERVER_TUNNEL_IRCSERVER_METHOD, "webirc");
		PutLiteral (badPassword, I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_PASSWORD, "bad secret-pass");
		reject (badPassword, "invalid IRC webircPassword");
		boost::property_tree::ptree badHost;
		PutLiteral (badHost, I2P_SERVER_TUNNEL_IRCSERVER_FAKE_HOSTNAME, "bad host");
		reject (badHost, "invalid IRC fakeHostname");
		boost::property_tree::ptree badSpoof;
		PutLiteral (badSpoof, I2P_SERVER_TUNNEL_IRCSERVER_WEBIRC_SPOOF_IP, "not-an-ip");
		reject (badSpoof, "invalid IRC webircSpoofIP address");
	}

	static void CheckPool (ClientContext & registry, const std::shared_ptr<ClientDestination> & owner)
	{
		using Shape = i2p::tunnel::PoolShape;
		constexpr Shape desired { 4, 3, -2, 2, 2, 4 };
		static_assert (desired.Valid ());
		static_assert (Shape { 7, 8, 0, 0, 16, 16 }.Valid ());
		static_assert (!Shape { 7, 8, 1, 0, 1, 1 }.Valid ());
		static_assert (!Shape { 1, 1, 0, -1, 1, 1 }.Valid ());
		static_assert (!Shape { 1, 1, 0, 0, 1, 17 }.Valid ());
		static_assert (!Shape { 1, 1, std::numeric_limits<int>::max (), 0, 1, 1 }.Valid ());
		const auto pool = owner->GetTunnelPool ();
		const auto initial = registry.PoolInventory ().at (0);
		assert (initial.editable && initial.active && initial.ticket.size () == 32);
		assert (registry.PoolInventory (1).empty () && registry.PoolInventory (0, 0).empty ());
		assert (!registry.ApplyPool (initial.ticket));
		assert (registry.PreviewPool (initial.ticket, { 0, 1, 0, 0, 1, 1 }).empty ());
		assert (registry.PreviewPool (initial.ticket, initial.shape).empty ());
		const auto first = registry.PreviewPool (initial.ticket, desired);
		assert (first.size () == 32 && first != initial.ticket);
		assert (registry.PreviewPool (initial.ticket, desired).empty ());
		assert (pool->Review (*owner).shape == initial.shape);
		const auto other = registry.PreviewPool (registry.PoolInventory ().at (0).ticket, desired);
		assert (!other.empty () && registry.ApplyPool (first));
		assert (!registry.ApplyPool (first) && !registry.ApplyPool (other));
		assert (pool->Review (*owner).shape == desired);
		assert (pool->AcceptsInboundLength (2) && !pool->AcceptsInboundLength (1));
		assert (pool->AcceptsOutboundLength (5) && !pool->AcceptsOutboundLength (6));
		auto prepare = [&]
		{
			auto token = registry.PreviewPool (registry.PoolInventory ().at (0).ticket, initial.shape);
			assert (!token.empty ());
			return token;
		};
		const auto expired = prepare ();
		{
			std::lock_guard lock (registry.m_DestinationsMutex);
			registry.m_PoolTickets.at (expired).expires = ClientContext::PoolClock::now ();
		}
		assert (!registry.ApplyPool (expired));
		const auto suspended = prepare ();
		pool->SetActive (false);
		assert (!registry.PoolInventory ().at (0).editable);
		pool->SetActive (true);
		assert (!registry.ApplyPool (suspended));
		const auto revised = prepare ();
		assert (pool->Reconfigure (4, 3, 2, 4));
		assert (!registry.ApplyPool (revised));
		const auto moved = prepare ();
		auto key = owner->GetIdentHash ();
		auto alternate = key;
		alternate.Fill (0x4A);
		assert (registry.ReplaceLocalDestinationHash (key, alternate));
		assert (registry.ReplaceLocalDestinationHash (alternate, key));
		assert (!registry.ApplyPool (moved));
		const auto reduced = prepare ();
		pool->SetDemand (i2p::tunnel::PoolDemand::Reduced);
		assert (!registry.PoolInventory ().at (0).editable);
		pool->SetDemand (i2p::tunnel::PoolDemand::Active);
		assert (!registry.ApplyPool (reduced));
		assert (registry.ApplyPool (prepare ()));
		assert (pool->Review (*owner).shape == initial.shape);
	}

	static void CheckOffline ()
	{
		using namespace std::chrono_literals;
		using i2p::data::PrivateKeys;
		constexpr auto type = i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519;
		constexpr auto encryption = i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD;
		const auto now = static_cast<uint32_t> (i2p::util::GetSecondsSinceEpoch ());
		assert (ClientContext::OfflineState (0, now) == "online");
		assert (ClientContext::OfflineState (now + 2592001, now) == "valid");
		assert (ClientContext::OfflineState (now + 2592000, now) == "soon");
		assert (ClientContext::OfflineState (now + 660, now) == "urgent");
		assert (ClientContext::OfflineState (now, now) == "expired");
		assert (ClientContext::OfflineState (now, UINT64_MAX) == "expired");
		const auto root = PrivateKeys::CreateRandomKeys (type, encryption, true);
		const auto initial = root.CreateOfflineKeys (type, now + 3600);
		const auto replacement = root.CreateOfflineKeys (type, now + 7200);
		const auto later = root.CreateOfflineKeys (type, now + 10800);
		assert (initial.IsOfflineSignature () && replacement.IsOfflineSignature () && later.IsOfflineSignature ());
		assert (!initial.RenewOffline (replacement, now + 7200));
		boost::asio::io_context io;
		io.stop (); // Successful queued rebuilds can outlive Stop.
		auto local = std::make_shared<ClientDestination> (io, initial, false);
		local->Start ();
		const auto prior = local->GetPrivateKeysSnapshot ();
		const auto other = PrivateKeys::CreateRandomKeys (type, encryption, true).CreateOfflineKeys (type, now + 7200);
		assert (other.IsOfflineSignature () && !local->UpdateOfflineSignature (other));
		assert (!local->UpdateOfflineSignature (root));
		assert (!local->UpdateOfflineSignature (root.CreateOfflineKeys (type, now + 3600)));
		std::vector<uint8_t> bytes (replacement.GetFullLen ());
		auto wipe = i2p::modern::ScopeExit ([&] { OPENSSL_cleanse (bytes.data (), bytes.size ()); });
		assert (replacement.ToBuffer (bytes.data (), bytes.size ()) == bytes.size ());
		bytes.back () ^= 1;
		PrivateKeys corrupt;
		assert (corrupt.FromBuffer (bytes.data (), bytes.size ()) == bytes.size ());
		assert (!local->UpdateOfflineSignature (corrupt));
		assert (local->GetPrivateKeysSnapshot () == prior);

		ClientContext registry;
		auto tunnel = std::make_shared<I2PServerTunnel> ("site", "127.0.0.1", 8080, local, 1, false);
		registry.m_ServerTunnels[{ local->GetIdentHash (), 1 }] = tunnel;
		tunnel->Start ();
		const auto row = registry.TunnelInventory ().at (0);
		assert (row.offline == "soon" && registry.OfflineStatus (row.ticket) == "soon");
		const std::string leaf = "managed-" + std::string (32, 'a') + ".identity";
		std::promise<void> entered, resume;
		auto barrier = resume.get_future ();
		std::atomic<unsigned> reads { 0 };
		i2p::data::InstallArtifactStorage ({}, {}, [&] (std::string_view name, std::span<char> output) -> size_t
		{
			assert (name == leaf && output.size () == 4096);
			const auto read = ++reads;
			if (read == 2)
			{
				entered.set_value ();
				assert (barrier.wait_for (10s) == std::future_status::ready);
			}
			const auto & selected = read == 1 ? replacement : later;
			return selected.ToBuffer (reinterpret_cast<uint8_t *> (output.data ()), output.size ());
		});
		auto install = [&]
		{
			std::lock_guard gate (registry.m_TunnelLifecycle);
			registry.WatchOffline ("site", leaf, tunnel);
		};
		install ();
		const auto deadline = std::chrono::steady_clock::now () + 10s;
		while (local->GetPrivateKeysSnapshot () == prior && std::chrono::steady_clock::now () < deadline)
			std::this_thread::yield ();
		const auto active = local->GetPrivateKeysSnapshot ();
		assert (active->OfflineExpiration () == now + 7200);
		assert (active->GetPublic () == prior->GetPublic () && prior->OfflineExpiration () == now + 3600);
		assert (!local->UpdateOfflineSignature (initial));
		install ();
		assert (entered.get_future ().wait_for (10s) == std::future_status::ready);
		assert (registry.SetTunnelState (row.ticket, false));
		assert (registry.OfflineStatus (row.ticket, true).empty ());
		resume.set_value ();
		registry.StopOfflineReader ();
		i2p::data::ClearArtifactStorage ();
		assert (reads.load () == 2 && local->GetPrivateKeysSnapshot () == active);
		local->Stop ();
		assert (!local->UpdateOfflineSignature (later));
		io.restart ();
		io.poll ();
		assert (local->GetPrivateKeysSnapshot () == active);
	}
};
}

namespace
{
using namespace i2p::client;

bool Contains (const std::vector<std::pair<i2p::data::IdentHash, std::shared_ptr<ClientDestination>>> & list,
	const i2p::data::IdentHash & hash)
{
	for (const auto & item : list)
		if (item.first == hash) return true;
	return false;
}
} // namespace

int main ()
{
	i2p::client::TunnelInventoryTestAccess::CheckOffline ();
	i2p::client::TunnelInventoryTestAccess::CheckReload ();
	i2p::client::TunnelInventoryTestAccess::CheckLeaseSetSecretOptions ();
	i2p::client::TunnelInventoryTestAccess::CheckIRCServerOptions ();
	boost::asio::io_context service;
	auto work = boost::asio::make_work_guard (service);
	std::thread serviceThread ([&service] { service.run (); });

	ClientContext context;

	// Concurrent creators of one identity must all receive the started
	// registry winner, never an unregistered losing candidate.
	{
		auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
		std::vector<std::shared_ptr<ClientDestination>> results (8);
		std::vector<std::thread> creators;
		std::barrier ready (8);
		for (size_t index = 0; index < results.size (); ++index)
			creators.emplace_back (
				[&, index]
				{
					ready.arrive_and_wait ();
					results[index] = context.CreateNewLocalDestination (service, keys, false);
				});
		for (auto & creator : creators) creator.join ();
		const auto winner = context.FindLocalDestination (keys.GetPublic ()->GetIdentHash ());
		assert (winner);
		assert (winner->GetStreamingDestination ());
		for (const auto & result : results) assert (result == winner);
		assert (context.GetDestinationsList ().size () == 1);
		i2p::client::TunnelInventoryTestAccess::CheckAgentTickets (context, winner);
		i2p::client::TunnelInventoryTestAccess::CheckPool (context, winner);
		context.DeleteLocalDestination (winner);
		assert (context.PoolInventory ().empty ());
		assert (context.GetDestinationsList ().empty ());
	}

	auto keysA = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto keysB = i2p::data::PrivateKeys::CreateRandomKeys (
		i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ELGAMAL, true);
	auto destinationA = context.CreateNewLocalDestination (service, keysA, false);
	auto destinationB = context.CreateNewLocalDestination (service, keysB, false);
	auto hashA = destinationA->GetIdentHash ();
	auto hashB = destinationB->GetIdentHash ();
	assert (!(hashA == hashB));

	assert (context.FindLocalDestination (hashA) == destinationA);
	assert (context.FindLocalDestination (hashB) == destinationB);
	assert (Contains (context.GetDestinationsList (), hashA));
	assert (Contains (context.GetDestinationsList (), hashB));

	// A conflicting replacement must preserve both registrations. The
	// identity replacement is idempotent when the key already matches.
	assert (!context.ReplaceLocalDestinationHash (hashA, hashB));
	assert (context.FindLocalDestination (hashA) == destinationA);
	assert (context.FindLocalDestination (hashB) == destinationB);
	assert (context.ReplaceLocalDestinationHash (hashA, hashA));

	// Replacing the key is visible to both lookup styles and keeps the
	// same destination object.
	i2p::data::IdentHash replacement;
	replacement.Fill (0xA5);
	assert (context.ReplaceLocalDestinationHash (hashA, replacement));
	assert (context.FindLocalDestination (hashA) == nullptr);
	assert (context.FindLocalDestination (replacement) == destinationA);
	assert (!Contains (context.GetDestinationsList (), hashA));
	assert (Contains (context.GetDestinationsList (), replacement));

	// Concurrent readers must always see a complete snapshot, and a
	// deleted destination must disappear atomically.
	{
		std::atomic<bool> stop { false };
		std::atomic<int> snapshots { 0 };
		std::vector<std::thread> readers;
		std::barrier started (5);
		for (int i = 0; i < 4; i++)
			readers.emplace_back (
				[&]
				{
					// Take one snapshot before the main thread mutates the
					// registry. Thread creation alone does not guarantee that
					// this reader has been scheduled.
					{
						auto list = context.GetDestinationsList ();
						for (const auto & item : list) assert (item.second);
						assert (Contains (list, replacement));
						snapshots.fetch_add (1);
					}
					started.arrive_and_wait ();
					while (!stop.load ())
					{
						auto list = context.GetDestinationsList ();
						for (const auto & item : list) assert (item.second);
						assert (Contains (list, replacement));
						snapshots.fetch_add (1);
					}
				});

		// Every reader has observed a complete snapshot before deletion and
		// the subsequent stop. This proves execution without relying on a
		// scheduler delay or an arbitrary sleep.
		started.arrive_and_wait ();
		context.DeleteLocalDestination (destinationB);
		assert (context.FindLocalDestination (hashB) == nullptr);
		assert (!Contains (context.GetDestinationsList (), hashB));

		stop.store (true);
		for (auto & reader : readers) reader.join ();
		assert (snapshots.load () > 0);
	}

	context.DeleteLocalDestination (destinationA);
	assert (context.FindLocalDestination (replacement) == nullptr);
	assert (context.GetDestinationsList ().empty ());

	service.stop ();
	serviceThread.join ();
	return 0;
}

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

#include <algorithm>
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
#include "LeaseSet.h"
#include "Modern.h"
#include "PersistentStorage.h"
#include "Timestamp.h"
#include "Tunnel.h"
#include "TunnelPool.h"
#include "io-context-drain.h"

namespace i2p::client
{
struct IdleIdentityTestAccess
{
	static void Check (ClientContext & registry)
	{
		// Commit and teardown have the same executor ownership as a real
		// idle resume. No network thread or wall clock wait is involved.
		boost::asio::io_context service;
		bool completed = false;
		boost::asio::post (service, [&]
			{
				CheckOnExecutor (registry, service);
				completed = true;
			});
		i2p::test::DrainReadyHandlers (service);
		assert (completed);
	}

	static void CheckOnExecutor (ClientContext & registry, boost::asio::io_context & service)
	{
		using Demand = i2p::tunnel::PoolDemand;
		const auto create = [&]
		{
			auto keys = i2p::data::PrivateKeys::CreateRandomKeys (
				i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, true);
			return registry.CreateNewLocalDestination (service, keys, false);
		};
		auto owner = create ();
		auto other = create ();
		assert (owner && other && owner->Acquire () == 1);
		// A factory that lost registration must check the winner before
		// touching its signer or pool, even when the caller skipped lookup.
		const auto signer = owner->GetPrivateKeysSnapshot ();
		const auto originalRun = owner->GetSessionRun ();
		i2p::util::Mapping conflict { { I2CP_PARAM_ENABLE_ACCESS_LIST, "true" } };
		bool refused = false;
		try
		{
			(void)registry.CreateNewLocalDestination (service, *signer, false, &conflict);
		}
		catch (const std::invalid_argument &)
		{
			refused = true;
		}
		assert (refused && owner->GetPrivateKeysSnapshot () == signer && owner->GetSessionRun () == originalRun);
		assert (registry.FindLocalDestination (owner->GetIdentHash ()) == owner && !owner->GetStreamingAccessPolicy ());
		const auto prepare = [&] { return owner->PrepareIdleReplacement (owner->GetSuspension ()); };
		assert (!prepare ());
		const auto old = owner->GetIdentHash ();
		const auto occupied = other->GetIdentHash ();
		assert (owner->SetExclusiveDemand (Demand::Suspended, true));
		auto replacement = prepare ();
		assert (replacement && replacement->previous->sections.size () == replacement->next->sections.size ());
		const auto next = replacement->next->signing->GetPublic ()->GetIdentHash ();
		assert (next != old && next != occupied);
		for (const auto & [type, section] : replacement->next->sections)
		{
			const auto previous = replacement->previous->sections.at (type);
			assert (section && section->decryptor && previous && section->pub != previous->pub);
		}
		// Reserve the candidate hash in another registry record. Neither
		// the signer nor the old name may escape on a failed commit.
		assert (registry.ReplaceLocalDestinationHash (occupied, next));
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		assert (owner->GetIdentHash () == old && registry.FindLocalDestination (next) == other);
		assert (owner->GetDefaultStreamingDestination () == replacement->streaming && owner->IsIdling ());
		assert (owner->m_Keys.Load () == replacement->previous && registry.FindLocalDestination (old) == owner);
		assert (registry.ReplaceLocalDestinationHash (next, occupied));
		unsigned released = 0;
		const auto acceptor = replacement->streaming->SetAcceptorWithToken (
			[&released] (auto stream)
			{
				assert (!stream);
				++released;
			});
		assert (acceptor && !registry.CommitIdleIdentity (owner, *replacement));
		assert (!released && replacement->streaming->GetAcceptorToken () == acceptor);
		assert (replacement->streaming->RemoveAcceptor (acceptor) && released == 1);
		auto port = owner->TryCreateStreamingDestination (123);
		assert (port && !registry.CommitIdleIdentity (owner, *replacement));
		assert (owner->RemoveStreamingDestination (123, port) == port);
		port->Stop ();
		assert (owner->Acquire () == 2);
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		assert (!registry.FindLocalDestination (next) && owner->GetPrivateKeysSnapshot () == replacement->previous->signing);
		assert (owner->Release () == 1);
		assert (owner->SetExclusiveDemand (Demand::Suspended, true));
		// Returning to one owner and then to Suspended cannot restore an
		// earlier candidate. Restarting the destination also changes its run.
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		assert (!registry.FindLocalDestination (next) && owner->GetIdentHash () == old);
		replacement = prepare ();
		assert (replacement);
		owner->Stop ();
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		owner->Start ();
		const auto attach = [&]
		{
			auto tunnel = std::make_shared<i2p::tunnel::ZeroHopsInboundTunnel> ();
			tunnel->SetState (i2p::tunnel::eTunnelStateEstablished);
			tunnel->SetTunnelPool (owner->GetTunnelPool ());
			owner->GetTunnelPool ()->TunnelCreated (tunnel);
			return tunnel;
		};
		const auto priorTunnel = attach ();
		const auto priorRecord = owner->GetLeaseSet ();
		assert (priorRecord && priorRecord->GetIdentHash () == old);
		assert (owner->SetExclusiveDemand (Demand::Suspended, true));
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		assert (owner->GetInstalledLeaseSet () == priorRecord);
		replacement = prepare ();
		assert (replacement);
		const auto resumed = replacement->next->signing->GetPublic ()->GetIdentHash ();
		assert (registry.CommitIdleIdentity (owner, *replacement));
		assert (!registry.CommitIdleIdentity (owner, *replacement));
		assert (owner->GetIdentHash () == resumed && owner->GetPrivateKeysSnapshot () == replacement->next->signing);
		assert (replacement->previous->signing->GetPublic ()->GetIdentHash () == old);
		assert (!registry.FindLocalDestination (old) && registry.FindLocalDestination (resumed) == owner);
		assert (registry.FindLocalDestination (occupied) == other && owner->IsIdling ());
		assert (owner->GetDefaultStreamingDestination () == replacement->nextStreaming);
		assert (owner->GetSessionRun () == replacement->nextRun);
		assert (owner->Acquire () == 2 && owner->IsIdling ());
		owner->RetireIdleSessions (*replacement);
		assert (!owner->IsIdling () && owner->GetTunnelPool ()->GetDemand () == Demand::Active);
		assert (!priorTunnel->GetTunnelPool () && !owner->GetInstalledLeaseSet ());
		owner->CreateNewLeaseSet ({ priorTunnel });
		assert (!owner->GetInstalledLeaseSet ());
		attach ();
		const auto record = owner->GetLeaseSet ();
		assert (record && record->GetIdentHash () == resumed && priorRecord->GetIdentHash () == old);
		i2p::data::LeaseSet2 parsed (record->GetStoreType (), record->GetBuffer (), record->GetBufferLen (), false);
		assert (parsed.IsValid () && parsed.GetIdentHash () == resumed);
		assert (parsed.GetNumEncryptionKeys () == replacement->next->sections.size ());
		for (const auto & [type, section] : replacement->next->sections)
		{
			assert (parsed.IsEncryptionKey (type, section->pub.data ()));
			assert (!parsed.IsEncryptionKey (type, replacement->previous->sections.at (type)->pub.data ()));
		}
		assert (owner->Release () == 1);
		assert (owner->Release () == 0);
		registry.DeleteLocalDestination (owner);
		registry.DeleteLocalDestination (other);
		assert (registry.GetDestinationsList ().empty ());

		// An explicitly unusable encryption list must not be repaired by
		// silently installing a default section on resume.
		i2p::util::Mapping invalid;
		invalid.Insert (I2CP_PARAM_LEASESET_ENCRYPTION_TYPE, "invalid");
		auto missing = registry.CreateNewLocalDestination (service, false,
			i2p::data::SIGNING_KEY_TYPE_EDDSA_SHA512_ED25519, i2p::data::CRYPTO_KEY_TYPE_ECIES_X25519_AEAD, &invalid);
		const auto prior = missing->m_Keys.Load ();
		assert (prior->sections.empty () && missing->Acquire () == 1);
		assert (missing->SetExclusiveDemand (Demand::Suspended, true));
		assert (!missing->PrepareIdleReplacement (missing->GetSuspension ()));
		assert (missing->m_Keys.Load () == prior && missing->IsIdling ());
		assert (registry.FindLocalDestination (prior->signing->GetPublic ()->GetIdentHash ()) == missing);
		assert (missing->Release () == 0);
		registry.DeleteLocalDestination (missing);
		assert (registry.GetDestinationsList ().empty ());

		assert (ClientDestination::NextLeaseSetTimestamp (1000, 0) == 1000);
		assert (ClientDestination::NextLeaseSetTimestamp (1000, 1000) == 1001);
		assert (ClientDestination::NextLeaseSetTimestamp (1000, 1001) == 1002);
		const auto margin = i2p::data::LEASESET2_CLOCK_FUDGE / 1000;
		assert (ClientDestination::NextLeaseSetTimestamp (1000, 999 + margin) == 1000 + margin);
		assert (!ClientDestination::NextLeaseSetTimestamp (1000, 1000 + margin));
		constexpr uint64_t last = (std::numeric_limits<uint32_t>::max) ();
		assert (ClientDestination::NextLeaseSetTimestamp (last, last - 1) == last);
		assert (!ClientDestination::NextLeaseSetTimestamp (last + 1, 0));
		assert (!ClientDestination::NextLeaseSetTimestamp (1000, last));
	}
};

struct TunnelInventoryTestAccess
{
	static void CheckApplicationRoutes (ClientContext & registry, const std::shared_ptr<ClientDestination> & owner)
	{
		using Route = i2p::app::ApplicationRoute;
		// Bind real loopback listeners on ephemeral ports without opening
		// an I2P stream or consulting the address book.
		for (const bool irc : { false, true })
		{
			auto listener = std::make_shared<I2PClientTunnel> ("app", "synthetic.i2p", "127.0.0.1", 0, owner, 123);
			if (irc) listener->EnableIRCFilter ();
			listener->TCPIPAcceptor::Start ();
			const auto endpoint = listener->GetLocalEndpoint ();
			assert (registry.m_ClientTunnels.emplace (endpoint, listener).second);
			const Route route {
				irc ? Route::Kind::Irc : Route::Kind::Mail, endpoint.port (), 123, "synthetic.i2p"
			};
			const auto first = registry.ApplicationRouteTicket (route);
			assert (first.size () == 32 && registry.ApplicationRouteTicket (route) == first);
			assert (registry.TunnelInventory ().at (0).ticket != first);
			auto wrong = route;
			wrong.kind = irc ? Route::Kind::Mail : Route::Kind::Irc;
			assert (registry.ApplicationRouteTicket (wrong).empty ());
			wrong = route;
			wrong.remote = 0;
			assert (registry.ApplicationRouteTicket (wrong).empty ());
			wrong = route;
			wrong.destination = "other.i2p";
			assert (registry.ApplicationRouteTicket (wrong).empty ());
			listener->Stop ();
			assert (registry.ApplicationRouteTicket (route).empty ());
			listener->TCPIPAcceptor::Start ();
			const auto rebound = registry.ApplicationRouteTicket (route);
			assert (rebound.size () == 32 && rebound != first);
			listener->Stop ();
			registry.m_ClientTunnels.erase (endpoint);
			assert (registry.ApplicationRouteTicket (route).empty ());
		}
	}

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
		const ClientContext::SectionStamp stamp { };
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
		{ i2p::config::m_Options.insert_or_assign (name, boost::program_options::variable_value (value, false)); };
		const char * prefixes[]
			= { "httpproxy.i2cp.leaseSetSecret", "socksproxy.i2cp.leaseSetSecret", "shareddest.i2cp.leaseSetSecret" };
		for (const auto * key : prefixes) set (key, encodedSecret);
		const char * privateOption = "httpproxy.i2cp.leaseSetPrivKey";
		i2p::data::Tag<32> synthetic;
		synthetic.Fill (0x62);
		const auto encodedKey = synthetic.ToBase64 ();
		set (privateOption, encodedKey);
		ClientContext registry;
		Mapping http, socks, shared;
		registry.ReadI2CPOptionsFromConfig ("httpproxy.", http);
		registry.ReadI2CPOptionsFromConfig ("socksproxy.", socks);
		registry.ReadI2CPOptionsFromConfig ("shareddest.", shared);
		assert (std::string (http[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		assert (http[I2CP_PARAM_LEASESET_PRIV_KEY] == encodedKey && !socks.Contains (I2CP_PARAM_LEASESET_PRIV_KEY));
		assert (std::string (socks[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		assert (std::string (shared[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);

		// An empty/unset option is not forwarded as a present secret.
		set ("httpproxy.i2cp.leaseSetSecret", "");
		set (privateOption, "");
		Mapping emptyConfig;
		registry.ReadI2CPOptionsFromConfig ("httpproxy.", emptyConfig);
		assert (!emptyConfig.Contains (I2CP_PARAM_LEASESET_SECRET) && !emptyConfig.Contains (I2CP_PARAM_LEASESET_PRIV_KEY));
		i2p::config::m_Options.erase (privateOption);
		for (const auto * key : prefixes) i2p::config::m_Options.erase (key);

		// Tunnel-section parsing forwards the same option verbatim.
		boost::property_tree::ptree sectionTree;
		PutLiteral (sectionTree, I2CP_PARAM_LEASESET_SECRET, encodedSecret);
		std::pair<const std::string, boost::property_tree::ptree> section { "secret-tunnel", sectionTree };
		Mapping tunnel;
		registry.ReadI2CPOptions (section, true, tunnel);
		assert (std::string (tunnel[I2CP_PARAM_LEASESET_SECRET]) == encodedSecret);
		std::pair<const std::string, boost::property_tree::ptree> emptySection { "empty-tunnel", { } };
		Mapping noSecret;
		registry.ReadI2CPOptions (emptySection, true, noSecret);
		assert (!noSecret.Contains (I2CP_PARAM_LEASESET_SECRET));
		assert (!noSecret.Contains (I2CP_PARAM_LEASESET_AUTH_TYPE) && !noSecret.Contains (I2CP_PARAM_LEASESET_TYPE));

		// A configuration adapter must forward the complete policy, even
		// when the supplied key group conflicts with explicit no-auth.
		const auto clientKey = std::string (I2CP_PARAM_LEASESET_CLIENT_PSK) + ".0";
		PutLiteral (section.second, I2CP_PARAM_DONT_PUBLISH_LEASESET, "TrUe");
		PutLiteral (section.second, I2CP_PARAM_LEASESET_AUTH_TYPE, "0");
		PutLiteral (section.second, "option." + clientKey, "invalid");
		Mapping explicitSettings;
		registry.ReadI2CPOptions (section, true, explicitSettings);
		assert (explicitSettings[I2CP_PARAM_DONT_PUBLISH_LEASESET] == "TrUe");
		assert (explicitSettings[I2CP_PARAM_LEASESET_AUTH_TYPE] == "0" && explicitSettings.Contains (clientKey));
		PutLiteral (section.second, clientKey, "other");
		bool duplicate = false;
		try
		{
			Mapping conflicting;
			registry.ReadI2CPOptions (section, true, conflicting);
		}
		catch (const std::invalid_argument &)
		{
			duplicate = true;
		}
		assert (duplicate);
	}

	static void CheckIRCServerOptions ()
	{
		ClientContext registry;
		auto reject = [&] (const boost::property_tree::ptree & section, const std::string & needle)
		{
			bool thrown = false;
			try
			{
				(void)registry.ReadIRCServerOptions (section);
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
		assert (local->AcceptSharedKeys (initial) && !local->AcceptSharedKeys (other));
		// A second service can share a signer but cannot silently drop
		// its B33 delegation when presenting a new offline signature.
		{
			const auto size = initial.GetFullLen ();
			i2p::SecureBytes encoded (size + i2p::data::B33_OFFLINE_KEYS_HEADER_LENGTH);
			assert (initial.ToBuffer (encoded.data (), size) == size);
			encoded[size] = i2p::data::B33_OFFLINE_KEYS_VERSION;
			const auto & hash = root.GetPublic ()->GetIdentHash ();
			std::copy_n (hash.data (), hash.len, encoded.data () + size + 1);
			PrivateKeys bound;
			assert (bound.FromBuffer (encoded.data (), encoded.size ()) == encoded.size ());
			auto owner = std::make_shared<ClientDestination> (io, bound, false);
			owner->Start ();
			const auto generation = owner->GetPrivateKeysSnapshot ();
			assert (generation->GetB33OfflineKeys ().GetLen () == i2p::data::B33_OFFLINE_KEYS_HEADER_LENGTH);
			assert (owner->AcceptSharedKeys (bound) && !owner->AcceptSharedKeys (replacement));
			assert (owner->GetPrivateKeysSnapshot () == generation);
			owner->Stop ();
		}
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
		i2p::data::InstallArtifactStorage ({ }, { },
			[&] (std::string_view name, std::span<char> output) -> size_t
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
	i2p::client::IdleIdentityTestAccess::Check (context);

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
		i2p::client::TunnelInventoryTestAccess::CheckApplicationRoutes (context, winner);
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

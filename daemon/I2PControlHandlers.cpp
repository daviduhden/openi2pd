/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: I2PControlHandlers.
 *
 * Implements the JSON-RPC handler families for router info, network
 * settings, client-service info and local destinations, reading live
 * router, transport, tunnel and NetDb state. NetworkSetting applies
 * bandwidth changes, while destination lookups resolve address-book
 * entries and report their leasesets and streams.
 *
 */

#include <iomanip>
#include <limits>
#include <locale>
#include <boost/property_tree/json_parser.hpp>

#include <string>
#include <string_view>

#include "Config.h"
#include "Log.h"
#include "RouterContext.h"
#include "NetDb.hpp"
#include "Profiling.h"
#include "Timestamp.h"
#include "TuiServerCommon.h"
#include "Tunnel.h"
#include "Transports.h"
#include "version.h"
#include "ClientContext.h"
#include "I2PControl.h"

namespace i2p
{
namespace client
{
	namespace
	{
		int CountFastPeers ()
		{
			const auto self = i2p::context.GetIdentHash ();
			const auto now = i2p::util::GetMonotonicSeconds ();
			int count = 0;
			for (const auto & router : i2p::data::netdb.GetRouterInfosSnapshot (I2P_CONTROL_NETDB_PEER_SNAPSHOT_LIMIT))
			{
				if (!router || router->GetIdentHash () == self) continue;
				const auto profile = router->GetProfileIfExists ();
				if (!profile) continue;
				if (profile->Performance (now) == i2p::data::TunnelPerformance::Tier::Fast) ++count;
			}
			return count;
		}

		int CountHighCapacityPeers ()
		{
			const auto self = i2p::context.GetIdentHash ();
			int count = 0;
			for (const auto & router : i2p::data::netdb.GetRouterInfosSnapshot (I2P_CONTROL_NETDB_PEER_SNAPSHOT_LIMIT))
			{
				if (!router || router->GetIdentHash () == self || router->IsUnreachable ()) continue;
				if (router->IsHighBandwidth () || router->IsExtraBandwidth ()) ++count;
			}
			return count;
		}

		void ThrowNetworkSettingValidation (NetworkSettingValidation validation)
		{
			switch (validation)
			{
			case NetworkSettingValidation::InvalidBandwidth:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, "Invalid bandwidth limit");
			case NetworkSettingValidation::BandwidthOutOfRange:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, "Bandwidth limit out of range");
			case NetworkSettingValidation::InvalidShare:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, std::string (I2P_CONTROL_SHARE_INVALID));
			case NetworkSettingValidation::ShareOutOfRange:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, std::string (I2P_CONTROL_SHARE_OUT_OF_RANGE));
			case NetworkSettingValidation::InvalidPort:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, "Invalid transport port");
			case NetworkSettingValidation::InvalidBool:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, std::string (I2P_CONTROL_CONFIG_INVALID));
			case NetworkSettingValidation::RestartRequired:
				throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, std::string (I2P_CONTROL_CONFIG_RESTART));
			case NetworkSettingValidation::Ok:
			default: return;
			}
		}

		void RestoreBandwidth (uint64_t previous)
		{
			if (!previous || previous > static_cast<uint64_t> (std::numeric_limits<int>::max ())) return;
			try
			{
				i2p::context.SetBandwidth (static_cast<int> (previous));
			}
			catch (...)
			{
			}
		}

		void ApplyNetworkSettingPlan (const NetworkSettingPlan & plan)
		{
			const auto previousBandwidth = i2p::context.GetBandwidthLimit ();
			bool appliedBandwidth = false;
			try
			{
				if (plan.hasBandwidthLimit && plan.bandwidthLimit)
				{
					appliedBandwidth = true;
					i2p::context.SetBandwidth (static_cast<int> (plan.bandwidthLimit));
				}
				if (plan.hasShareRatio)
				{
					i2p::tui::AdminCommand command { i2p::tui::AdminCommandKind::Share,
						static_cast<int32_t> (plan.shareRatio), false };
					if (!IsControlShareApplyAccepted (i2p::tui::TryEnqueueAdminCommand (command)))
					{
						if (appliedBandwidth) RestoreBandwidth (previousBandwidth);
						throw I2PControlError (I2P_CONTROL_ERROR_INTERNAL, "Unable to apply bandwidth share");
					}
				}
			}
			catch (const I2PControlError &)
			{
				throw;
			}
			catch (...)
			{
				if (appliedBandwidth) RestoreBandwidth (previousBandwidth);
				throw I2PControlError (I2P_CONTROL_ERROR_INTERNAL, "Unable to apply network setting");
			}
		}
	}

	I2PControlHandlers::I2PControlHandlers ()
	{
		// RouterInfo
		m_RouterInfoHandlers["i2p.router.uptime"] = &I2PControlHandlers::UptimeHandler;
		m_RouterInfoHandlers["i2p.router.version"] = &I2PControlHandlers::VersionHandler;
		m_RouterInfoHandlers["i2p.router.status"] = &I2PControlHandlers::StatusHandler;
		m_RouterInfoHandlers["i2p.router.netdb.knownpeers"] = &I2PControlHandlers::NetDbKnownPeersHandler;
		m_RouterInfoHandlers["i2p.router.netdb.activepeers"] = &I2PControlHandlers::NetDbActivePeersHandler;
		m_RouterInfoHandlers["i2p.router.netdb.floodfills"] = &I2PControlHandlers::NetDbFloodfillsHandler;
		m_RouterInfoHandlers["i2p.router.netdb.leasesets"] = &I2PControlHandlers::NetDbLeaseSetsHandler;
		m_RouterInfoHandlers[std::string (I2P_CONTROL_NETDB_FAST_PEERS)] = &I2PControlHandlers::NetDbFastPeersHandler;
		m_RouterInfoHandlers[std::string (I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS)]
			= &I2PControlHandlers::NetDbHighCapacityPeersHandler;
		m_RouterInfoHandlers[std::string (I2P_CONTROL_NETDB_IS_RESEEDING)]
			= &I2PControlHandlers::NetDbIsReseedingHandler;
		m_RouterInfoHandlers["i2p.router.net.bw.inbound.1s"] = &I2PControlHandlers::InboundBandwidth1S;
		m_RouterInfoHandlers["i2p.router.net.bw.inbound.15s"] = &I2PControlHandlers::InboundBandwidth15S;
		m_RouterInfoHandlers["i2p.router.net.bw.outbound.1s"] = &I2PControlHandlers::OutboundBandwidth1S;
		m_RouterInfoHandlers["i2p.router.net.bw.outbound.15s"] = &I2PControlHandlers::OutboundBandwidth15S;
		m_RouterInfoHandlers["i2p.router.net.status"] = &I2PControlHandlers::NetStatusHandler;
		m_RouterInfoHandlers["i2p.router.net.status.v6"] = &I2PControlHandlers::NetStatusV6Handler;
		m_RouterInfoHandlers["i2p.router.net.error"] = &I2PControlHandlers::NetErrorHandler;
		m_RouterInfoHandlers["i2p.router.net.error.v6"] = &I2PControlHandlers::NetErrorV6Handler;
		m_RouterInfoHandlers["i2p.router.net.testing"] = &I2PControlHandlers::NetTestingHandler;
		m_RouterInfoHandlers["i2p.router.net.testing.v6"] = &I2PControlHandlers::NetTestingV6Handler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.participating"] = &I2PControlHandlers::TunnelsParticipatingHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.inbound"] = &I2PControlHandlers::TunnelsInboundHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.outbound"] = &I2PControlHandlers::TunnelsOutboundHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.successrate"] = &I2PControlHandlers::TunnelsSuccessRateHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.totalsuccessrate"]
			= &I2PControlHandlers::TunnelsTotalSuccessRateHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.queue"] = &I2PControlHandlers::TunnelsQueueHandler;
		m_RouterInfoHandlers["i2p.router.net.tunnels.tbmqueue"] = &I2PControlHandlers::TunnelsTBMQueueHandler;
		m_RouterInfoHandlers["i2p.router.net.total.received.bytes"] = &I2PControlHandlers::NetTotalReceivedBytes;
		m_RouterInfoHandlers["i2p.router.net.total.sent.bytes"] = &I2PControlHandlers::NetTotalSentBytes;
		m_RouterInfoHandlers["i2p.router.net.total.transit.bytes"] = &I2PControlHandlers::NetTotalTransitBytes;
		m_RouterInfoHandlers["i2p.router.net.bw.transit.15s"] = &I2PControlHandlers::TransitBandwidth15S;

		// NetworkSetting
		m_NetworkSettingHandlers["i2p.router.net.bw.in"] = &I2PControlHandlers::InboundBandwidthLimit;
		m_NetworkSettingHandlers["i2p.router.net.bw.out"] = &I2PControlHandlers::OutboundBandwidthLimit;
		m_NetworkSettingHandlers["i2p.router.net.bw.share"] = &I2PControlHandlers::BandwidthShareLimit;
		m_NetworkSettingHandlers["i2p.router.net.ntcp.port"] = &I2PControlHandlers::NtcpPortSetting;
		m_NetworkSettingHandlers["i2p.router.net.ssu.port"] = &I2PControlHandlers::SsuPortSetting;
		m_NetworkSettingHandlers["i2p.router.net.upnp"] = &I2PControlHandlers::UpnpSetting;

		// ClientServicesInfo
		m_ClientServicesInfoHandlers["I2PTunnel"] = &I2PControlHandlers::I2PTunnelInfoHandler;
		m_ClientServicesInfoHandlers["HTTPProxy"] = &I2PControlHandlers::HTTPProxyInfoHandler;
		m_ClientServicesInfoHandlers["SOCKS"] = &I2PControlHandlers::SOCKSInfoHandler;
		m_ClientServicesInfoHandlers["SAM"] = &I2PControlHandlers::SAMInfoHandler;
		m_ClientServicesInfoHandlers["BOB"] = &I2PControlHandlers::BOBInfoHandler;
		m_ClientServicesInfoHandlers["I2CP"] = &I2PControlHandlers::I2CPInfoHandler;
	}

	void I2PControlHandlers::InsertParam (std::ostringstream & ss, const std::string & name, int value) const
	{
		ss << json::Quote (name) << ":" << value;
	}

	void I2PControlHandlers::InsertParam (
		std::ostringstream & ss, const std::string & name, const std::string & value, bool quotes) const
	{
		ss << json::Quote (name) << ":";
		if (value.length () > 0)
		{
			if (quotes)
				// Escaped, never interpolated: a caller-supplied string (an
				// address, nickname or error message) must not be able to end
				// the value and add its own members to the reply.
				ss << json::Quote (value);
			else
				ss << value;
		}
		else
			ss << "null";
	}

	void I2PControlHandlers::InsertParam (std::ostringstream & ss, const std::string & name, double value) const
	{
		ss << json::Quote (name) << ":" << std::fixed << std::setprecision (2) << value;
	}

	void I2PControlHandlers::InsertParam (
		std::ostringstream & ss, const std::string & name, const boost::property_tree::ptree & value) const
	{
		std::ostringstream buf;
		boost::property_tree::write_json (buf, value, false);
		ss << json::Quote (name) << ":" << buf.str ();
	}

	// LocalDestinationInfo

	void I2PControlHandlers::LocalDestinationInfoHandler (
		const boost::property_tree::ptree & params, std::ostringstream & results)
	{
		auto & addressBook = i2p::client::context.GetAddressBook ();
		auto addr = addressBook.GetAddress (params.get<std::string> ("destination", ""));
		auto dest
			= addr && addr->IsIdentHash () ? i2p::client::context.FindLocalDestination (addr->identHash) : nullptr;
		if (!dest)
		{
			InsertParam (results, "error", std::string ("destination not found"));
			return;
		}
		InsertParam (results, "destination", addressBook.ToAddress (dest->GetIdentHash ()));

		// arrays are written by hand: write_json makes an array only below
		// the root
		results << ",\"leasesets\":[";
		bool first = true;
		for (const auto & it : dest->GetLeaseSetsList ())
		{
			if (!it) continue;
			boost::property_tree::ptree ls;
			ls.put ("address", addressBook.ToAddress (it->GetIdentHash ()));
			ls.put ("type", (int)it->GetStoreType ());
			ls.put ("encType", (int)it->GetEncryptionType ());
			if (!first) results << ",";
			first = false;
			boost::property_tree::write_json (results, ls, false);
		}
		results << "],\"streams\":[";
		first = true;
		for (const auto & it : dest->GetAllStreams ())
		{
			if (!it) continue;
			auto identity = it->GetRemoteIdentity ();
			boost::property_tree::ptree st;
			st.put ("id", it->GetRecvStreamID ());
			st.put ("destination", identity ? addressBook.ToAddress (identity->GetIdentHash ()) : "");
			st.put ("sent", it->GetNumSentBytes ());
			st.put ("received", it->GetNumReceivedBytes ());
			if (!first) results << ",";
			first = false;
			boost::property_tree::write_json (results, st, false);
		}
		results << "]";
	}

	// RouterInfo

	void I2PControlHandlers::GetRateHandler (const boost::property_tree::ptree & params, std::ostringstream & results)
	{
		const auto rate = ControlRate (params, i2p::transport::transports.GetHistory ());
		if (!rate) throw I2PControlError (I2P_CONTROL_ERROR_INVALID_PARAMS, "Unknown statistic or period");
		results.imbue (std::locale::classic ());
		results << "\"Result\":" << std::setprecision (17) << *rate;
	}

	void I2PControlHandlers::RouterInfoHandler (
		const boost::property_tree::ptree & params, std::ostringstream & results)
	{
		bool first = true;
		for (auto it = params.begin (); it != params.end (); it++)
		{
			if (it->first == "Token") continue;
			LogPrint (eLogDebug, "I2PControl: RouterInfo request");
			auto it1 = m_RouterInfoHandlers.find (it->first);
			if (it1 != m_RouterInfoHandlers.end ())
			{
				if (!first)
					results << ",";
				else
					first = false;
				(this->*(it1->second)) (results);
			}
			else
				LogPrint (eLogError, "I2PControl: RouterInfo unknown request");
		}
	}

	void I2PControlHandlers::UptimeHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.uptime", std::to_string (i2p::context.GetUptime () * 1000LL), false);
	}

	void I2PControlHandlers::VersionHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.version", VERSION);
	}

	void I2PControlHandlers::StatusHandler (std::ostringstream & results)
	{
		auto dest = i2p::client::context.GetSharedLocalDestination ();
		InsertParam (results, "i2p.router.status", (dest && dest->IsReady ()) ? "1" : "0");
	}

	void I2PControlHandlers::NetDbKnownPeersHandler (std::ostringstream & results)
	{
		const auto known = i2p::data::netdb.GetNumRouters ();
		InsertParam (results, "i2p.router.netdb.knownpeers",
			static_cast<int> (I2PControlKnownPeers (known > 0 ? static_cast<size_t> (known) : 0)));
	}

	void I2PControlHandlers::NetDbActivePeersHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.netdb.activepeers", (int)i2p::transport::transports.GetNumPeers ());
	}

	void I2PControlHandlers::NetDbFloodfillsHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.netdb.floodfills", i2p::data::netdb.GetNumFloodfills ());
	}

	void I2PControlHandlers::NetDbLeaseSetsHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.netdb.leasesets", i2p::data::netdb.GetNumLeaseSets ());
	}

	void I2PControlHandlers::NetDbFastPeersHandler (std::ostringstream & results)
	{
		RouterInfoNetDbStats stats;
		stats.fastPeers = CountFastPeers ();
		(void)AppendRouterInfoNetDbStat (results, I2P_CONTROL_NETDB_FAST_PEERS, stats);
	}

	void I2PControlHandlers::NetDbHighCapacityPeersHandler (std::ostringstream & results)
	{
		RouterInfoNetDbStats stats;
		stats.highCapacityPeers = CountHighCapacityPeers ();
		(void)AppendRouterInfoNetDbStat (results, I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS, stats);
	}

	void I2PControlHandlers::NetDbIsReseedingHandler (std::ostringstream & results)
	{
		RouterInfoNetDbStats stats;
		stats.isReseeding = i2p::data::netdb.IsReseeding ();
		(void)AppendRouterInfoNetDbStat (results, I2P_CONTROL_NETDB_IS_RESEEDING, stats);
	}

	void I2PControlHandlers::NetStatusHandler (std::ostringstream & results)
	{
		const bool hidden = i2p::context.IsHidden ();
		const auto router = i2p::context.GetRouterInfoSnapshot ();
		const bool hasInboundTcp = router && router->HasNTCP2Address ();
		const bool fast = router && (router->IsHighBandwidth () || router->IsExtraBandwidth ());
		InsertParam (results, "i2p.router.net.status",
			static_cast<int> (I2PControlNetworkStatusFor (static_cast<int> (i2p::context.GetStatus ()), hidden,
				hasInboundTcp, i2p::context.IsFloodfill (), fast)));
	}

	void I2PControlHandlers::NetStatusV6Handler (std::ostringstream & results)
	{
		const bool hidden = i2p::context.IsHidden ();
		const auto router = i2p::context.GetRouterInfoSnapshot ();
		const bool hasInboundTcp = router && router->HasNTCP2Address ();
		const bool fast = router && (router->IsHighBandwidth () || router->IsExtraBandwidth ());
		InsertParam (results, "i2p.router.net.status.v6",
			static_cast<int> (I2PControlNetworkStatusFor (static_cast<int> (i2p::context.GetStatusV6 ()), hidden,
				hasInboundTcp, i2p::context.IsFloodfill (), fast)));
	}

	void I2PControlHandlers::NetErrorHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.error", (int)i2p::context.GetError ());
	}

	void I2PControlHandlers::NetErrorV6Handler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.error.v6", (int)i2p::context.GetErrorV6 ());
	}

	void I2PControlHandlers::NetTestingHandler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.testing", (int)i2p::context.GetTesting ());
	}

	void I2PControlHandlers::NetTestingV6Handler (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.testing.v6", (int)i2p::context.GetTestingV6 ());
	}

	void I2PControlHandlers::TunnelsParticipatingHandler (std::ostringstream & results)
	{
		int transit = static_cast<int> (i2p::tunnel::tunnels.CountTransitTunnels ());
		InsertParam (results, "i2p.router.net.tunnels.participating", transit);
	}

	void I2PControlHandlers::TunnelsInboundHandler (std::ostringstream & results)
	{
		int inbound = static_cast<int> (i2p::tunnel::tunnels.CountInboundTunnels ());
		InsertParam (results, "i2p.router.net.tunnels.inbound", inbound);
	}

	void I2PControlHandlers::TunnelsOutboundHandler (std::ostringstream & results)
	{
		int outbound = static_cast<int> (i2p::tunnel::tunnels.CountOutboundTunnels ());
		InsertParam (results, "i2p.router.net.tunnels.outbound", outbound);
	}

	void I2PControlHandlers::TunnelsSuccessRateHandler (std::ostringstream & results)
	{
		int rate = i2p::tunnel::tunnels.GetTunnelCreationSuccessRate ();
		InsertParam (results, "i2p.router.net.tunnels.successrate", rate);
	}

	void I2PControlHandlers::TunnelsTotalSuccessRateHandler (std::ostringstream & results)
	{
		int rate = i2p::tunnel::tunnels.GetTotalTunnelCreationSuccessRate ();
		InsertParam (results, "i2p.router.net.tunnels.totalsuccessrate", rate);
	}

	void I2PControlHandlers::TunnelsQueueHandler (std::ostringstream & results)
	{
		int queue = static_cast<int> (i2p::tunnel::tunnels.GetQueueSize ());
		InsertParam (results, "i2p.router.net.tunnels.queue", queue);
	}

	void I2PControlHandlers::TunnelsTBMQueueHandler (std::ostringstream & results)
	{
		int queue = static_cast<int> (i2p::tunnel::tunnels.GetTBMQueueSize ());
		InsertParam (results, "i2p.router.net.tunnels.tbmqueue", queue);
	}

	void I2PControlHandlers::InboundBandwidth1S (std::ostringstream & results)
	{
		double bw = i2p::transport::transports.GetInBandwidth ();
		InsertParam (results, "i2p.router.net.bw.inbound.1s", bw);
	}

	void I2PControlHandlers::InboundBandwidth15S (std::ostringstream & results)
	{
		double bw = i2p::transport::transports.GetInBandwidth15s ();
		InsertParam (results, "i2p.router.net.bw.inbound.15s", bw);
	}

	void I2PControlHandlers::OutboundBandwidth1S (std::ostringstream & results)
	{
		double bw = i2p::transport::transports.GetOutBandwidth ();
		InsertParam (results, "i2p.router.net.bw.outbound.1s", bw);
	}

	void I2PControlHandlers::OutboundBandwidth15S (std::ostringstream & results)
	{
		double bw = i2p::transport::transports.GetOutBandwidth15s ();
		InsertParam (results, "i2p.router.net.bw.outbound.15s", bw);
	}

	void I2PControlHandlers::TransitBandwidth15S (std::ostringstream & results)
	{
		double bw = i2p::transport::transports.GetTransitBandwidth15s ();
		InsertParam (results, "i2p.router.net.bw.transit.15s", bw);
	}

	void I2PControlHandlers::NetTotalReceivedBytes (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.total.received.bytes",
			(double)i2p::transport::transports.GetTotalReceivedBytes ());
	}

	void I2PControlHandlers::NetTotalSentBytes (std::ostringstream & results)
	{
		InsertParam (
			results, "i2p.router.net.total.sent.bytes", (double)i2p::transport::transports.GetTotalSentBytes ());
	}

	void I2PControlHandlers::NetTotalTransitBytes (std::ostringstream & results)
	{
		InsertParam (results, "i2p.router.net.total.transit.bytes",
			(double)i2p::transport::transports.GetTotalTransitTransmittedBytes ());
	}

	// network setting
	void I2PControlHandlers::NetworkSettingHandler (
		const boost::property_tree::ptree & params, std::ostringstream & results)
	{
		NetworkSettingValues current;
		current.bandwidthLimit = i2p::context.GetBandwidthLimit ();
		current.shareRatio = i2p::context.GetShareRatio ();
		if (const auto * spec = FindControlNetworkSettingSpec ("i2p.router.net.ntcp.port");
			spec && !spec->configKey.empty ())
			i2p::config::GetOption (std::string (spec->configKey), current.ntcpPort);
		if (const auto * spec = FindControlNetworkSettingSpec ("i2p.router.net.ssu.port");
			spec && !spec->configKey.empty ())
			i2p::config::GetOption (std::string (spec->configKey), current.ssuPort);
		if (const auto * spec = FindControlNetworkSettingSpec ("i2p.router.net.upnp");
			spec && !spec->configKey.empty ())
			i2p::config::GetOption (std::string (spec->configKey), current.upnp);

		NetworkSettingPlan plan;
		const auto validation = StageNetworkSettingWrites (params, current, plan);
		if (validation != NetworkSettingValidation::Ok) ThrowNetworkSettingValidation (validation);

		NetworkSettingState state;
		for (auto it = params.begin (); it != params.end (); it++)
		{
			if (it->first == "Token") continue;
			LogPrint (eLogDebug, "I2PControl: NetworkSetting request");
			const auto handler = m_NetworkSettingHandlers.find (it->first);
			if (it->second.data () == "null")
			{
				if (handler != m_NetworkSettingHandlers.end ())
					(this->*(handler->second)) (current, state, results);
				else
					LogPrint (eLogError, "I2PControl: NetworkSetting unknown request");
			}
			else if (handler == m_NetworkSettingHandlers.end ())
				LogPrint (eLogError, "I2PControl: NetworkSetting unknown request");
		}
		ApplyNetworkSettingPlan (plan);
		// Native settings are runtime-only and never persisted to the
		// configuration file, so SettingsSaved stays false.
		state.settingsSaved = false;
		state.restartNeeded = false;
		state.AppendStatus (results);
	}

	void I2PControlHandlers::InboundBandwidthLimit (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.bw.in", std::to_string (current.bandwidthLimit));
	}

	void I2PControlHandlers::OutboundBandwidthLimit (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.bw.out", std::to_string (current.bandwidthLimit));
	}

	void I2PControlHandlers::BandwidthShareLimit (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.bw.share", std::to_string (current.shareRatio));
	}

	void I2PControlHandlers::NtcpPortSetting (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.ntcp.port", std::to_string (current.ntcpPort));
	}

	void I2PControlHandlers::SsuPortSetting (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.ssu.port", std::to_string (current.ssuPort));
	}

	void I2PControlHandlers::UpnpSetting (
		const NetworkSettingValues & current, NetworkSettingState & state, std::ostringstream & results)
	{
		state.AppendStringMember (results, "i2p.router.net.upnp", current.upnp ? "true" : "false");
	}

	// ClientServicesInfo

	void I2PControlHandlers::ClientServicesInfoHandler (
		const boost::property_tree::ptree & params, std::ostringstream & results)
	{
		bool first = true;
		for (auto it = params.begin (); it != params.end (); it++)
		{
			if (it->first == "Token") continue;
			LogPrint (eLogDebug, "I2PControl: ClientServicesInfo request");
			auto it1 = m_ClientServicesInfoHandlers.find (it->first);
			if (it1 != m_ClientServicesInfoHandlers.end ())
			{
				if (!first)
					results << ",";
				else
					first = false;
				(this->*(it1->second)) (results);
			}
			else
				LogPrint (eLogError, "I2PControl: ClientServicesInfo unknown request");
		}
	}

	void I2PControlHandlers::I2PTunnelInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;
		boost::property_tree::ptree client_tunnels, server_tunnels;

		// The control thread must not iterate the live containers:
		// ReloadConfig() and Stop() replace them while this handler runs.
		// Snapshot them first.
		for (const auto & entry : i2p::client::context.GetClientTunnelsSnapshot ())
		{
			const auto & service = entry.second;
			if (!service) continue;
			auto dest = service->GetLocalDestination ();
			if (!dest) continue;
			boost::property_tree::ptree ct;
			ct.put ("address", i2p::client::context.GetAddressBook ().ToAddress (dest->GetIdentHash ()));
			client_tunnels.add_child (service->GetName (), ct);
		}

		for (const auto & entry : i2p::client::context.GetServerTunnelsSnapshot ())
		{
			const auto & service = entry.second;
			if (!service) continue;
			auto dest = service->GetLocalDestination ();
			if (!dest) continue;
			boost::property_tree::ptree st;
			st.put ("address", i2p::client::context.GetAddressBook ().ToAddress (dest->GetIdentHash ()));
			st.put ("port", service->GetLocalPort ());
			server_tunnels.add_child (service->GetName (), st);
		}

		for (const auto & entry : i2p::client::context.GetClientForwardsSnapshot ())
		{
			const auto & service = entry.second;
			if (!service) continue;
			auto dest = service->GetLocalDestination ();
			if (!dest) continue;
			boost::property_tree::ptree ct;
			ct.put ("address", i2p::client::context.GetAddressBook ().ToAddress (dest->GetIdentHash ()));
			client_tunnels.add_child (service->GetName (), ct);
		}

		for (const auto & entry : i2p::client::context.GetServerForwardsSnapshot ())
		{
			const auto & service = entry.second;
			if (!service) continue;
			auto dest = service->GetLocalDestination ();
			if (!dest) continue;
			boost::property_tree::ptree st;
			st.put ("address", i2p::client::context.GetAddressBook ().ToAddress (dest->GetIdentHash ()));
			server_tunnels.add_child (service->GetName (), st);
		}

		pt.add_child ("client", client_tunnels);
		pt.add_child ("server", server_tunnels);

		InsertParam (results, "I2PTunnel", pt);
	}

	void I2PControlHandlers::HTTPProxyInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;

		auto httpProxy = i2p::client::context.GetHttpProxy ();
		if (httpProxy)
		{
			const auto ident = httpProxy->GetLocalDestination ()->GetIdentHash ();
			pt.put ("enabled", true);
			pt.put ("address", i2p::client::context.GetAddressBook ().ToAddress (ident));
		}
		else
			pt.put ("enabled", false);

		InsertParam (results, "HTTPProxy", pt);
	}

	void I2PControlHandlers::SOCKSInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;

		auto socksProxy = i2p::client::context.GetSocksProxy ();
		if (socksProxy)
		{
			const auto ident = socksProxy->GetLocalDestination ()->GetIdentHash ();
			pt.put ("enabled", true);
			pt.put ("address", i2p::client::context.GetAddressBook ().ToAddress (ident));
		}
		else
			pt.put ("enabled", false);

		InsertParam (results, "SOCKS", pt);
	}

	void I2PControlHandlers::SAMInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;
		auto sam = i2p::client::context.GetSAMBridge ();
		if (sam)
		{
			pt.put ("enabled", true);
			boost::property_tree::ptree sam_sessions;
			for (auto & it : sam->GetSessionsList ())
			{
				boost::property_tree::ptree sam_session, sam_session_sockets;
				auto & name = it.second->GetLocalDestination ()->GetNickname ();
				const auto ident = it.second->GetLocalDestination ()->GetIdentHash ();
				sam_session.put ("name", name);
				sam_session.put ("address", i2p::client::context.GetAddressBook ().ToAddress (ident));

				for (const auto & socket : sam->ListSockets (it.first))
				{
					const auto peer = socket->GetConnectedPeer ();
					const auto socketType = socket->GetSocketType ();
					if (!peer || socketType == SAMSocketType::eSAMSocketTypeTerminated) continue;
					boost::property_tree::ptree stream;
					stream.put ("type", static_cast<int> (socketType));
					stream.put ("peer", i2p::util::net::FormatEndpoint (*peer));

					sam_session_sockets.push_back (std::make_pair ("", stream));
				}
				sam_session.add_child ("sockets", sam_session_sockets);
				sam_sessions.add_child (it.first, sam_session);
			}

			pt.add_child ("sessions", sam_sessions);
		}
		else
			pt.put ("enabled", false);

		InsertParam (results, "SAM", pt);
	}

	void I2PControlHandlers::BOBInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;
		auto bob = i2p::client::context.GetBOBCommandChannel ();
		if (bob)
		{
			// Only availability is reported; no BOB session state is included.
			pt.put ("enabled", true);
		}
		else
			pt.put ("enabled", false);

		InsertParam (results, "BOB", pt);
	}

	void I2PControlHandlers::I2CPInfoHandler (std::ostringstream & results)
	{
		boost::property_tree::ptree pt;
		auto i2cp = i2p::client::context.GetI2CPServer ();
		if (i2cp)
		{
			// Only availability is reported; no I2CP session state is included.
			pt.put ("enabled", true);
		}
		else
			pt.put ("enabled", false);

		InsertParam (results, "I2CP", pt);
	}
}
}

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test i2pcontrol parity.
 *
 * Compile-free regression for the Java I2PControl parity additions:
 * RouterInfo NetDb field names and JSON types, supervised restart
 * method registration/refusal, the closed NetworkSetting model, share
 * validation and invalid operands.
 *
 */

#include <array>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include <boost/property_tree/json_parser.hpp>

#include "RouterContext.h"
#include "../daemon/I2PControlHandlers.h"
#include "../daemon/I2PControlCredential.h"

namespace
{
int failures = 0;

void Check (bool condition, const std::string & what)
{
	if (condition) return;
	std::cerr << "FAIL: " << what << std::endl;
	++failures;
}

bool Parses (const std::string & document, boost::property_tree::ptree * result = nullptr)
{
	std::istringstream stream (document);
	boost::property_tree::ptree tree;
	try
	{
		boost::property_tree::read_json (stream, tree);
	}
	catch (const std::exception &)
	{
		return false;
	}
	if (result) *result = tree;
	return true;
}

bool DocumentContains (const std::string & document, std::string_view expected)
{
	return document.find (expected) != std::string::npos;
}

const boost::property_tree::ptree * FindLiteralChild (const boost::property_tree::ptree & tree, std::string_view key)
{
	for (const auto & child : tree)
		if (child.first == key) return &child.second;
	return nullptr;
}

void PutLiteral (boost::property_tree::ptree & tree, std::string_view key, std::string_view value)
{
	boost::property_tree::ptree leaf;
	leaf.data () = std::string (value);
	tree.push_back (boost::property_tree::ptree::value_type (std::string (key), leaf));
}

using i2p::client::AppendRouterInfoNetDbStat;
using i2p::client::CanRequestControlRestart;
using i2p::client::ControlApiVersionResult;
using i2p::client::ControlNetworkSettingEffect;
using i2p::client::ControlNetworkSettingType;
using i2p::client::ControlUnsupportedApiMessage;
using i2p::client::ControlUnsupportedNegativeApiMessage;
using i2p::client::FindControlNetworkSettingSpec;
using i2p::client::I2P_CONTROL_MAX_SHARE_PERCENTAGE;
using i2p::client::I2P_CONTROL_METHODS;
using i2p::client::I2P_CONTROL_NETDB_FAST_PEERS;
using i2p::client::I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS;
using i2p::client::I2P_CONTROL_NETDB_IS_RESEEDING;
using i2p::client::I2P_CONTROL_NETWORK_SETTINGS;
using i2p::client::I2P_CONTROL_ROUTER_MANAGER_METHODS;
using i2p::client::I2P_CONTROL_ROUTER_MANAGER_RESTART;
using i2p::client::I2P_CONTROL_ROUTER_MANAGER_RESTART_GRACEFUL;
using i2p::client::I2PControlKnownPeers;
using i2p::client::I2PControlNetworkStatus;
using i2p::client::I2PControlNetworkStatusFor;
using i2p::client::IsControlShareApplyAccepted;
using i2p::client::NetworkSettingPlan;
using i2p::client::NetworkSettingState;
using i2p::client::NetworkSettingValidation;
using i2p::client::NetworkSettingValues;
using i2p::client::ParseControlBool;
using i2p::client::ParseControlPort;
using i2p::client::ParseShareRatio;
using i2p::client::RouterInfoNetDbStats;
using i2p::client::ShareRatioResult;
using i2p::client::StageNetworkSettingWrites;
using i2p::client::ValidateControlApiVersion;
using i2p::client::ValidateControlRequiredParameters;
using i2p::tui::AdminResultCode;

void CheckShare (std::string_view operand, ShareRatioResult expected, const std::string & what)
{
	unsigned ratio = 12345;
	const auto result = ParseShareRatio (operand, ratio);
	Check (result == expected, what);
	if (result == ShareRatioResult::Ok) Check (ratio <= I2P_CONTROL_MAX_SHARE_PERCENTAGE, what + " (range)");
}

void CheckPort (std::string_view operand, bool expected, const std::string & what)
{
	uint16_t port = 0;
	Check (ParseControlPort (operand, port) == expected, what);
}
}

int main ()
{
	// --- RouterManager restart registration ---------------------------
	{
		Check (I2P_CONTROL_ROUTER_MANAGER_RESTART == "Restart", "Restart method name");
		Check (I2P_CONTROL_ROUTER_MANAGER_RESTART_GRACEFUL == "RestartGraceful", "RestartGraceful method name");
		bool hasRestart = false, hasGraceful = false, hasUpdate = false;
		for (const auto method : I2P_CONTROL_ROUTER_MANAGER_METHODS)
		{
			if (method == "Restart") hasRestart = true;
			if (method == "RestartGraceful") hasGraceful = true;
			if (method == "FindUpdates" || method == "Update") hasUpdate = true;
		}
		Check (hasRestart, "Restart is registered");
		Check (hasGraceful, "RestartGraceful is registered");
		Check (!hasUpdate, "Update methods remain absent");
	}

	// --- Restart refusal semantics -------------------------------------
	{
		i2p::util::SupervisedRestart policy;
		Check (!CanRequestControlRestart (policy, true, true, 0), "Disabled restart policy refuses");
		policy.Enable (42);
		Check (!CanRequestControlRestart (policy, true, true, 0), "Starting policy refuses");
		policy.PublishReady ();
		Check (CanRequestControlRestart (policy, true, true, 0), "Ready supervised policy accepts");
		Check (!CanRequestControlRestart (policy, false, true, 0), "Stopped daemon refuses restart");
		Check (!CanRequestControlRestart (policy, true, false, 0), "Unsupported graceful platform refuses");
		Check (!CanRequestControlRestart (policy, true, true, 5), "Active drain refuses restart");
		Check (!policy.Arm ("43"), "Wrong generation cannot arm restart");
		Check (policy.Arm ("42"), "Ready generation arms restart");
		Check (!policy.Arm ("42"), "Duplicate arm of same generation refused");
		Check (!CanRequestControlRestart (policy, true, true, 0), "Pending restart refuses duplicate");
		policy.Cancel ();
		Check (CanRequestControlRestart (policy, true, true, 0), "Cancel restores readiness");
		policy.Stop ();
		Check (!CanRequestControlRestart (policy, true, true, 0), "Stopped policy refuses");
	}

	// --- RouterInfo NetDb field presence and JSON types ----------------
	{
		RouterInfoNetDbStats stats;
		stats.fastPeers = 7;
		stats.highCapacityPeers = 11;
		stats.isReseeding = true;
		std::ostringstream fields;
		bool first = true;
		for (const auto field :
			{ I2P_CONTROL_NETDB_FAST_PEERS, I2P_CONTROL_NETDB_HIGH_CAPACITY_PEERS, I2P_CONTROL_NETDB_IS_RESEEDING })
		{
			if (!first) fields << ",";
			first = false;
			Check (AppendRouterInfoNetDbStat (fields, field, stats), "Known NetDb field emitted");
		}
		const std::string document = "{" + fields.str () + "}";
		boost::property_tree::ptree parsed;
		Check (Parses (document, &parsed), "NetDb fields produce valid JSON");
		const auto * fastPeers = FindLiteralChild (parsed, "i2p.router.netdb.fastpeers");
		const auto * highCapacityPeers = FindLiteralChild (parsed, "i2p.router.netdb.highcapacitypeers");
		const auto * isReseeding = FindLiteralChild (parsed, "i2p.router.netdb.isreseeding");
		Check (fastPeers && fastPeers->get_value<int> () == 7, "fastpeers numeric value");
		Check (highCapacityPeers && highCapacityPeers->get_value<int> () == 11, "highcapacitypeers numeric value");
		Check (isReseeding && isReseeding->get_value<std::string> () == "true", "isreseeding boolean value");
		Check (DocumentContains (document, "\"i2p.router.netdb.isreseeding\":true"),
			"isreseeding is an unquoted JSON boolean");
		Check (DocumentContains (document, "\"i2p.router.netdb.fastpeers\":7"), "fastpeers is a JSON number");
		stats.isReseeding = false;
		std::ostringstream off;
		Check (AppendRouterInfoNetDbStat (off, I2P_CONTROL_NETDB_IS_RESEEDING, stats), "False state emitted");
		Check (off.str () == "\"i2p.router.netdb.isreseeding\":false", "False state is JSON false");
		Check (!AppendRouterInfoNetDbStat (off, "i2p.router.netdb.unknown", stats), "Unknown field refused");
		Check (I2PControlKnownPeers (0) == 0, "knownpeers empty table");
		Check (I2PControlKnownPeers (1) == 0, "knownpeers excludes only local router");
		Check (I2PControlKnownPeers (42) == 41, "knownpeers subtracts local router");
		Check (I2PControlNetworkStatusFor (0, false) == I2PControlNetworkStatus::Ok, "native OK maps to Java OK");
		Check (I2PControlNetworkStatusFor (1, false) == I2PControlNetworkStatus::Firewalled,
			"native Firewalled maps to Java Firewalled ordinal");
		Check (I2PControlNetworkStatusFor (2, false) == I2PControlNetworkStatus::Testing,
			"native Unknown maps to Java Testing");
		Check (I2PControlNetworkStatusFor (4, false) == I2PControlNetworkStatus::Ok, "native Mesh maps to Java OK");
		Check (I2PControlNetworkStatusFor (0, true) == I2PControlNetworkStatus::Hidden,
			"hidden router maps to Java Hidden");
		Check (I2PControlNetworkStatusFor (1, false, true, true, true)
				== I2PControlNetworkStatus::WarnFirewalledWithInboundTcp,
			"inbound TCP warning has Java priority");
		Check (I2PControlNetworkStatusFor (1, false, false, true, true)
				== I2PControlNetworkStatus::WarnFirewalledAndFloodfill,
			"floodfill firewalled warning maps");
		Check (
			I2PControlNetworkStatusFor (1, false, false, false, true) == I2PControlNetworkStatus::WarnFirewalledAndFast,
			"fast firewalled warning maps");
		Check (static_cast<int> (I2PControlNetworkStatus::Firewalled) == 2
				&& static_cast<int> (I2PControlNetworkStatus::Testing) == 1,
			"Java ordinals stay pinned");
	}

	// --- Closed NetworkSetting model -----------------------------------
	{
		Check (I2P_CONTROL_NETWORK_SETTINGS.size () == 6, "Exact supported setting count");
		const auto * shareSpec = FindControlNetworkSettingSpec ("i2p.router.net.bw.share");
		Check (shareSpec && shareSpec->type == ControlNetworkSettingType::ShareRatio, "share typed spec");
		Check (shareSpec && shareSpec->effect == ControlNetworkSettingEffect::Runtime, "share runtime effect");
		const auto * ntcpSpec = FindControlNetworkSettingSpec ("i2p.router.net.ntcp.port");
		Check (ntcpSpec && ntcpSpec->configKey == "ntcp2.port", "NTCP port maps to native key");
		Check (
			ntcpSpec && ntcpSpec->effect == ControlNetworkSettingEffect::RestartRequired, "NTCP port restart required");
		const auto * ssuSpec = FindControlNetworkSettingSpec ("i2p.router.net.ssu.port");
		Check (ssuSpec && ssuSpec->configKey == "ssu2.port", "SSU port maps to native key");
		const auto * upnpSpec = FindControlNetworkSettingSpec ("i2p.router.net.upnp");
		Check (upnpSpec && upnpSpec->configKey == "upnp.enabled", "UPnP maps to native key");
		Check (upnpSpec && upnpSpec->type == ControlNetworkSettingType::Bool, "UPnP is boolean");
		for (const auto unsupported : { "AdvancedSettings", "i2p.router.net.ntcp.hostname",
				 "i2p.router.net.ntcp.autoip", "i2p.router.net.ssu.hostname", "i2p.router.net.ssu.autoip",
				 "i2p.router.net.ssu.detectedip", "i2p.router.net.laptopmode", "config", "option" })
			Check (!FindControlNetworkSettingSpec (unsupported),
				std::string ("Unsupported setting refused: ") + unsupported);
		for (size_t i = 0; i < I2P_CONTROL_NETWORK_SETTINGS.size (); ++i)
			for (size_t j = i + 1; j < I2P_CONTROL_NETWORK_SETTINGS.size (); ++j)
				Check (I2P_CONTROL_NETWORK_SETTINGS[i].name != I2P_CONTROL_NETWORK_SETTINGS[j].name,
					"Duplicate setting name");
	}

	// --- Share validation ----------------------------------------------
	{
		CheckShare ("0", ShareRatioResult::Ok, "zero share accepted");
		CheckShare ("1", ShareRatioResult::Ok, "one percent accepted");
		CheckShare ("50", ShareRatioResult::Ok, "fifty percent accepted");
		CheckShare ("100", ShareRatioResult::Ok, "hundred percent accepted");
		CheckShare ("", ShareRatioResult::Invalid, "empty share rejected");
		CheckShare ("-1", ShareRatioResult::Invalid, "negative share rejected");
		CheckShare ("abc", ShareRatioResult::Invalid, "non-numeric share rejected");
		CheckShare ("1x", ShareRatioResult::Invalid, "trailing bytes rejected");
		CheckShare (" 5", ShareRatioResult::Invalid, "leading space rejected");
		CheckShare ("5 ", ShareRatioResult::Invalid, "trailing space rejected");
		CheckShare ("+5", ShareRatioResult::Invalid, "plus sign rejected");
		CheckShare ("101", ShareRatioResult::OutOfRange, "above maximum rejected");
		CheckShare ("999999999999999999999", ShareRatioResult::OutOfRange, "overflow rejected");
		unsigned share = 0;
		Check (ParseShareRatio ("73", share) == ShareRatioResult::Ok && share == 73, "share parsed exactly");
	}

	// --- Live RouterContext share getter/roundtrip ---------------------
	{
		const int previous = i2p::context.GetShareRatio ();
		i2p::context.SetShareRatio (37);
		Check (i2p::context.GetShareRatio () == 37, "share getter reflects runtime value");
		i2p::context.SetShareRatio (150);
		Check (i2p::context.GetShareRatio () == 100, "share setter clamps high value");
		i2p::context.SetShareRatio (-5);
		Check (i2p::context.GetShareRatio () == 0, "share setter clamps low value");
		i2p::context.SetShareRatio (previous);
		Check (i2p::context.GetShareRatio () == previous, "share restored");
	}

	// --- Transactional NetworkSetting staging --------------------------
	{
		NetworkSettingValues current;
		current.bandwidthLimit = 256;
		current.shareRatio = 100;
		current.ntcpPort = 1234;
		current.ssuPort = 2345;
		current.upnp = false;

		boost::property_tree::ptree invalid;
		PutLiteral (invalid, "i2p.router.net.bw.in", "512");
		PutLiteral (invalid, "i2p.router.net.bw.share", "101");
		NetworkSettingPlan plan;
		Check (StageNetworkSettingWrites (invalid, current, plan) == NetworkSettingValidation::ShareOutOfRange,
			"Invalid later share rejects combo");
		Check (!plan.hasBandwidthLimit && !plan.hasShareRatio, "Invalid combo stages no partial change");

		boost::property_tree::ptree invalidPort;
		PutLiteral (invalidPort, "i2p.router.net.bw.out", "512");
		PutLiteral (invalidPort, "i2p.router.net.ntcp.port", "70000");
		Check (StageNetworkSettingWrites (invalidPort, current, plan) == NetworkSettingValidation::InvalidPort,
			"Invalid later port rejects combo");
		Check (!plan.hasBandwidthLimit && !plan.hasShareRatio, "Invalid port combo stages no change");

		boost::property_tree::ptree restart;
		PutLiteral (restart, "i2p.router.net.bw.in", "256");
		PutLiteral (restart, "i2p.router.net.upnp", "true");
		Check (StageNetworkSettingWrites (restart, current, plan) == NetworkSettingValidation::RestartRequired,
			"Restart-required change rejects combo");
		Check (!plan.hasBandwidthLimit && !plan.hasShareRatio, "Restart refusal stages no change");

		boost::property_tree::ptree unchanged;
		PutLiteral (unchanged, "i2p.router.net.ntcp.port", "1234");
		PutLiteral (unchanged, "i2p.router.net.upnp", "false");
		Check (StageNetworkSettingWrites (unchanged, current, plan) == NetworkSettingValidation::Ok,
			"Unchanged restart settings validate");
		Check (!plan.hasBandwidthLimit && !plan.hasShareRatio, "Unchanged restart settings stage no writes");

		boost::property_tree::ptree valid;
		PutLiteral (valid, "i2p.router.net.bw.in", "512");
		PutLiteral (valid, "i2p.router.net.bw.share", "40");
		Check (StageNetworkSettingWrites (valid, current, plan) == NetworkSettingValidation::Ok,
			"Valid runtime combo stages");
		Check (plan.hasBandwidthLimit && plan.bandwidthLimit == 512, "Bandwidth staged value");
		Check (plan.hasShareRatio && plan.shareRatio == 40, "Share staged value");

		boost::property_tree::ptree conflictingBandwidth;
		PutLiteral (conflictingBandwidth, "i2p.router.net.bw.in", "256");
		PutLiteral (conflictingBandwidth, "i2p.router.net.bw.out", "512");
		NetworkSettingPlan conflictPlan;
		Check (StageNetworkSettingWrites (conflictingBandwidth, current, conflictPlan)
				== NetworkSettingValidation::InvalidBandwidth,
			"Conflicting in/out bandwidth rejected");
		Check (!conflictPlan.hasBandwidthLimit, "Conflicting bandwidth stages no change");

		boost::property_tree::ptree conflictingShare;
		PutLiteral (conflictingShare, "i2p.router.net.bw.share", "40");
		PutLiteral (conflictingShare, "i2p.router.net.bw.share", "80");
		NetworkSettingPlan sharePlan;
		Check (StageNetworkSettingWrites (conflictingShare, current, sharePlan) == NetworkSettingValidation::InvalidShare,
			"Conflicting share operands rejected");
		Check (!sharePlan.hasShareRatio, "Conflicting share stages no change");

		boost::property_tree::ptree tokenOnly;
		PutLiteral (tokenOnly, "Token", "authenticated-token");
		PutLiteral (tokenOnly, "i2p.router.net.bw.in", "256");
		NetworkSettingPlan tokenPlan;
		Check (StageNetworkSettingWrites (tokenOnly, current, tokenPlan) == NetworkSettingValidation::Ok,
			"Token is not treated as a setting operand");
		Check (tokenPlan.hasBandwidthLimit && tokenPlan.bandwidthLimit == 256, "Setting behind Token still stages");
	}

	// --- Async share dispatch classification ---------------------------
	{
		Check (IsControlShareApplyAccepted (AdminResultCode::Ok), "Queued share accepted");
		Check (IsControlShareApplyAccepted (AdminResultCode::Accepted), "Accepted share outcome accepted");
		Check (!IsControlShareApplyAccepted (AdminResultCode::QueueFull), "Full queue refused");
		Check (!IsControlShareApplyAccepted (AdminResultCode::Unavailable), "Stopped queue refused");
		Check (!IsControlShareApplyAccepted (AdminResultCode::Invalid), "Invalid share refused");
		Check (!IsControlShareApplyAccepted (AdminResultCode::Failed), "Failed share refused");
	}

	// --- Port and boolean validation -----------------------------------
	{
		CheckPort ("1", true, "minimum port accepted");
		CheckPort ("65535", true, "maximum port accepted");
		CheckPort ("", false, "empty port rejected");
		CheckPort ("0", false, "zero port rejected");
		CheckPort ("65536", false, "above port range rejected");
		CheckPort ("-1", false, "negative port rejected");
		CheckPort ("abc", false, "non-numeric port rejected");
		CheckPort (" 80", false, "port leading space rejected");
		CheckPort ("80 ", false, "port trailing space rejected");
		CheckPort ("999999999999999999999", false, "port overflow rejected");
		bool flag = true;
		Check (ParseControlBool ("true", flag) && flag, "true boolean accepted");
		Check (ParseControlBool ("false", flag) && !flag, "false boolean accepted");
		Check (!ParseControlBool ("", flag), "empty boolean rejected");
		Check (!ParseControlBool ("yes", flag), "word boolean rejected");
		Check (!ParseControlBool ("1", flag), "numeric boolean rejected");
		Check (!ParseControlBool ("TRUE", flag), "uppercase boolean rejected");
		Check (!ParseControlBool (" true", flag), "padded boolean rejected");
	}

	// --- NetworkSetting response semantics -----------------------------
	{
		NetworkSettingState state;
		std::ostringstream query;
		state.AppendStringMember (query, "i2p.router.net.bw.share", "100");
		state.AppendStatus (query);
		const std::string queryDoc = "{" + query.str () + "}";
		boost::property_tree::ptree parsed;
		Check (Parses (queryDoc, &parsed), "Query response valid JSON");
		const auto * share = FindLiteralChild (parsed, "i2p.router.net.bw.share");
		Check (share && share->get_value<std::string> () == "100", "Query returns string value");
		Check (parsed.get<std::string> ("SettingsSaved") == "false", "Query SettingsSaved false");
		Check (parsed.get<std::string> ("RestartNeeded") == "false", "Query RestartNeeded false");
		Check (DocumentContains (queryDoc, "\"SettingsSaved\":false"), "SettingsSaved is JSON boolean");
		Check (DocumentContains (queryDoc, "\"RestartNeeded\":false"), "RestartNeeded is JSON boolean");

		NetworkSettingState saved;
		saved.settingsSaved = true;
		std::ostringstream write;
		saved.AppendStatus (write);
		const std::string writeDoc = "{" + write.str () + "}";
		Check (Parses (writeDoc, &parsed), "Write response valid JSON");
		Check (parsed.get<std::string> ("SettingsSaved") == "true", "Status true encodes as boolean");
		Check (parsed.get<std::string> ("RestartNeeded") == "false", "Write RestartNeeded false");
		Check (!FindLiteralChild (parsed, "i2p.router.net.bw.share"), "Write does not echo setting");

		NetworkSettingState runtimeOnly;
		std::ostringstream runtimeOut;
		runtimeOnly.AppendStatus (runtimeOut);
		const std::string runtimeDoc = "{" + runtimeOut.str () + "}";
		Check (Parses (runtimeDoc, &parsed), "Runtime-only response valid JSON");
		Check (parsed.get<std::string> ("SettingsSaved") == "false", "Runtime-only SettingsSaved false");
		Check (parsed.get<std::string> ("RestartNeeded") == "false", "Runtime-only RestartNeeded false");

		NetworkSettingState restart;
		restart.restartNeeded = true;
		std::ostringstream restartOut;
		restart.AppendStatus (restartOut);
		const std::string restartDoc = "{" + restartOut.str () + "}";
		Check (Parses (restartDoc, &parsed), "Restart response valid JSON");
		Check (parsed.get<std::string> ("SettingsSaved") == "false", "Restart SettingsSaved false");
		Check (parsed.get<std::string> ("RestartNeeded") == "true", "Restart RestartNeeded true");
		Check (DocumentContains (restartDoc, "\"RestartNeeded\":true"), "RestartNeeded is unquoted boolean");
	}

	// --- Password response and default-password listener policy --------
	{
		bool first = false;
		std::ostringstream saved;
		saved << "\"i2pcontrol.password\":null";
		i2p::client::AppendI2PControlSettingsSaved (saved, first, true);
		const std::string savedDoc = "{" + saved.str () + "}";
		boost::property_tree::ptree parsed;
		Check (Parses (savedDoc, &parsed), "Password response valid JSON");
		Check (FindLiteralChild (parsed, "i2pcontrol.password") != nullptr, "Password response keeps legacy key");
		Check (parsed.get<std::string> ("SettingsSaved") == "true", "Saved password reports SettingsSaved true");
		Check (DocumentContains (savedDoc, "\"SettingsSaved\":true"), "Password SettingsSaved is boolean");
		Check (i2p::client::I2PControlAllowsDefaultPassword (true, true, false, true),
			"Default password loopback listener allowed");
		Check (!i2p::client::I2PControlAllowsDefaultPassword (true, false, false, true),
			"Default password non-loopback listener refused");
		Check (!i2p::client::I2PControlAllowsDefaultPassword (false, false, false, true),
			"Default password local listener without peer credentials refused");
		Check (i2p::client::I2PControlAllowsDefaultPassword (true, false, false, false),
			"Non-default password outside loopback allowed");
	}

	// --- Method registration catalog -----------------------------------
	{
		Check (I2P_CONTROL_METHODS.size () == 9, "Exact registered method count");
		bool hasAuthenticate = false, hasEcho = false, hasGetRate = false, hasRouterInfo = false;
		bool hasRouterManager = false, hasNetworkSetting = false, hasControl = false;
		bool hasClientServices = false, hasLocalDestination = false, hasAdvancedSettings = false;
		for (size_t i = 0; i < I2P_CONTROL_METHODS.size (); ++i)
		{
			const auto method = I2P_CONTROL_METHODS[i];
			Check (!method.empty (), "Registered method name is non-empty");
			if (method == "Authenticate") hasAuthenticate = true;
			if (method == "Echo") hasEcho = true;
			if (method == "GetRate") hasGetRate = true;
			if (method == "RouterInfo") hasRouterInfo = true;
			if (method == "RouterManager") hasRouterManager = true;
			if (method == "NetworkSetting") hasNetworkSetting = true;
			if (method == "I2PControl") hasControl = true;
			if (method == "ClientServicesInfo") hasClientServices = true;
			if (method == "LocalDestinationInfo") hasLocalDestination = true;
			if (method == "AdvancedSettings") hasAdvancedSettings = true;
			for (size_t j = i + 1; j < I2P_CONTROL_METHODS.size (); ++j)
				Check (method != I2P_CONTROL_METHODS[j], "Duplicate registered method name");
		}
		Check (hasAuthenticate && hasEcho && hasGetRate && hasRouterInfo && hasRouterManager && hasNetworkSetting
				&& hasControl && hasClientServices && hasLocalDestination,
			"Java handlers and native extensions are registered");
		Check (!hasAdvancedSettings, "Generic AdvancedSettings remains absent");
	}

	// --- Authenticate required parameters and API version --------------
	{
		boost::property_tree::ptree neither;
		auto problem = ValidateControlRequiredParameters (neither, std::array<std::string_view, 2> { "Password", "API" });
		Check (problem && *problem == "Missing parameter(s): Password,API",
			"Missing Password,API follows Java message");
		boost::property_tree::ptree onlyApi;
		PutLiteral (onlyApi, "API", "1");
		problem = ValidateControlRequiredParameters (onlyApi, std::array<std::string_view, 2> { "Password", "API" });
		Check (problem && *problem == "Missing parameter(s): Password", "Missing Password reported alone");
		boost::property_tree::ptree onlyPassword;
		PutLiteral (onlyPassword, "Password", "secret");
		problem = ValidateControlRequiredParameters (onlyPassword, std::array<std::string_view, 2> { "Password", "API" });
		Check (problem && *problem == "Missing parameter(s): API", "Missing API reported alone");
		boost::property_tree::ptree duplicate;
		PutLiteral (duplicate, "Password", "secret");
		PutLiteral (duplicate, "API", "1");
		PutLiteral (duplicate, "API", "1");
		problem = ValidateControlRequiredParameters (duplicate, std::array<std::string_view, 2> { "Password", "API" });
		Check (problem && *problem == "Duplicate parameter(s): API", "Duplicate API rejected");
		boost::property_tree::ptree complete;
		PutLiteral (complete, "Password", "secret");
		PutLiteral (complete, "API", "1");
		Check (!ValidateControlRequiredParameters (complete, std::array<std::string_view, 2> { "Password", "API" }),
			"Complete Authenticate parameters accepted");

		unsigned api = 99;
		Check (ValidateControlApiVersion ("1", api) == ControlApiVersionResult::Ok && api == 1,
			"API 1 accepted");
		Check (ValidateControlApiVersion ("2", api) == ControlApiVersionResult::Unsupported && api == 2,
			"Unsupported API number classified");
		Check (ValidateControlApiVersion ("0", api) == ControlApiVersionResult::Unsupported, "API 0 unsupported");
		Check (ValidateControlApiVersion ("-1", api) == ControlApiVersionResult::Unsupported,
			"Negative numeric API unsupported");
		Check (ValidateControlApiVersion ("abc", api) == ControlApiVersionResult::Unspecified,
			"Non-numeric API unspecified");
		Check (ValidateControlApiVersion ("", api) == ControlApiVersionResult::Unspecified,
			"Empty API unspecified");
		Check (ValidateControlApiVersion ("1.0", api) == ControlApiVersionResult::Unspecified,
			"Non-integer API unspecified");
		Check (ControlUnsupportedApiMessage (2)
				== "The provided API version '2' is not supported. The supported versions are, 1.",
			"Unsupported API message matches Java shape");
		Check (ControlUnsupportedNegativeApiMessage ("-1")
				== "The provided API version '-1' is not supported. The supported versions are, 1.",
			"Negative API message preserves operand");
	}

	if (failures)
	{
		std::cerr << failures << " I2PControl parity checks failed" << std::endl;
		return 1;
	}
	std::cout << "I2PControl parity checks passed" << std::endl;
	return 0;
}

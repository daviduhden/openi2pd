/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test tui live config.
 *
 * Exercises CONFIG snapshots, CONFIG-PREVIEW tickets and the
 * ADMIN CONFIG-APPLY delegation seam with a fake admin executor.
 * No configuration file is opened or written and no router service
 * starts.
 */

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "Config.h"
#include "Log.h"
#include "RouterContext.h"
#include "TuiProtocol.h"
#include "daemon/TuiServerCommon.h"

using namespace i2p::tui;

namespace
{
struct Executed
{
	AdminCommandKind kind = AdminCommandKind::Reseed;
	int32_t value = 0;
	bool enabled = false;
};

std::mutex g_Mutex;
std::vector<Executed> g_Executed;
unsigned g_ExecutorCalls = 0;
bool g_PublishEffects = true;

void SetMessage (AdminCommandResult & result, const char * text)
{
	std::snprintf (result.message, sizeof (result.message), "%s", text);
	result.messageLength = std::string_view (result.message).size ();
}

void FakeExecutor (const AdminCommand & command, AdminCommandResult & result)
{
	{
		std::lock_guard<std::mutex> lock (g_Mutex);
		g_Executed.push_back ({ command.kind, command.value, command.enabled });
		++g_ExecutorCalls;
	}
	result = AdminCommandResult { };
	result.code = AdminResultCode::Ok;
	result.value = command.value;
	result.enabled = command.enabled;
	switch (command.kind)
	{
	case AdminCommandKind::Bandwidth:
		if (g_PublishEffects)
		{
			const auto token = static_cast<char> (command.value);
			i2p::context.SetBandwidth (token);
		}
		SetMessage (result, "bandwidth class applied");
		break;
	case AdminCommandKind::Share:
		if (g_PublishEffects) i2p::context.SetShareRatio (command.value);
		SetMessage (result, "share ratio applied");
		break;
	case AdminCommandKind::Transit:
		if (g_PublishEffects) i2p::context.SetAcceptsTunnels (command.enabled);
		SetMessage (result, command.enabled ? "transit tunnels enabled" : "transit tunnels disabled");
		break;
	case AdminCommandKind::LogLevel:
		if (g_PublishEffects)
		{
			static constexpr const char * names[] = { "none", "critical", "error", "warn", "info", "debug" };
			if (command.value >= 0 && command.value < 6)
				i2p::log::Logger ().SetLogLevel (names[command.value]);
		}
		SetMessage (result, "daemon log level applied");
		break;
	default: SetMessage (result, "unexpected live handler"); break;
	}
}

struct Reply
{
	bool ok = false;
	ErrorCode error = ErrorCode::None;
	std::string payload;
};

Reply SendRequest (std::string_view line)
{
	const auto result = i2p::tui::Dispatch (line);
	Reply reply;
	const auto newline = result.response.find ('\n');
	assert (newline != std::string::npos);
	const auto header = ParseResponseHeader (std::string_view (result.response).substr (0, newline));
	assert (header.has_value ());
	reply.ok = header->status == ResponseStatus::Ok;
	reply.error = header->errorCode;
	reply.payload = result.response.substr (newline + 1, header->payloadSize);
	return reply;
}

std::map<std::string, std::string> Fields (const std::string & payload)
{
	std::map<std::string, std::string> fields;
	size_t start = 0;
	while (start < payload.size ())
	{
		const auto end = payload.find ('\n', start);
		const auto line = std::string_view (payload).substr (
			start, end == std::string::npos ? std::string::npos : end - start);
		const auto equals = line.find ('=');
		if (equals != std::string_view::npos && equals != 0)
			fields[std::string (line.substr (0, equals))] = UnescapeValue (line.substr (equals + 1));
		if (end == std::string::npos) break;
		start = end + 1;
	}
	return fields;
}

std::string OptionValue (const std::map<std::string, std::string> & fields, std::string_view suffix,
	std::string_view name)
{
	for (const auto & [key, value] : fields)
	{
		if (!key.starts_with ("config.option.") || !key.ends_with (suffix)) continue;
		const auto prefix = key.substr (0, key.size () - suffix.size ());
		const auto found = fields.find (prefix + ".name");
		if (found != fields.end () && found->second == name) return value;
	}
	return { };
}

void TestSnapshot ()
{
	const auto reply = SendRequest ("I2PDTUI/1 CONFIG");
	assert (reply.ok);
	const auto fields = Fields (reply.payload);
	assert (fields.at ("config.schema") == "1");
	assert (fields.at ("config.readonly") == "1");
	assert (fields.at ("config.count") == std::to_string (CONFIG_OPTION_COUNT));
	assert (OptionValue (fields, ".action", "bandwidth") == "live");
	assert (OptionValue (fields, ".action", "share") == "live");
	assert (OptionValue (fields, ".action", "notransit") == "live");
	assert (OptionValue (fields, ".action", "loglevel") == "live");
	assert (OptionValue (fields, ".action", "netid") == "restart-required");
	assert (OptionValue (fields, ".action", "port") == "restart-required");
	assert (OptionValue (fields, ".type", "share") == "int");
	assert (OptionValue (fields, ".type", "port") == "uint16");
	assert (!OptionValue (fields, ".value", "share").empty ());
	// Secrets, credentials, paths and URLs must stay outside the snapshot.
	for (const auto * forbidden : { "password", "privatekey", "private key", "secret", "token",
			"datadir", "logfile", "outproxy", "http://", "https://", "privsep.user", "auth." })
		assert (reply.payload.find (forbidden) == std::string::npos);
}

void TestPreviewAndApply ()
{
	SetConfigPreviewTicketClockForTesting ({ });
	i2p::context.SetShareRatio (10);
	i2p::context.SetAcceptsTunnels (true);
	i2p::log::Logger ().SetLogLevel ("info");
	assert (StartAdminCommandQueue (&FakeExecutor));

	// Preview compares against the effective runtime value.
	{
		const auto reply = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 50");
		assert (reply.ok);
		const auto fields = Fields (reply.payload);
		assert (fields.at ("config.preview.schema") == "1");
		assert (fields.at ("config.preview.key") == "share");
		assert (fields.at ("config.preview.current") == "10");
		assert (fields.at ("config.preview.proposed") == "50");
		assert (fields.at ("config.preview.action") == "live");
		assert (fields.at ("config.preview.changed") == "1");
		assert (fields.at ("config.preview.restart") == "0");
		assert (fields.at ("config.preview.notice") == "live");
		assert (ConfigTicket (fields.at ("config.preview.ticket")));
		assert (fields.at ("config.preview.ttl") == std::to_string (CONFIG_PREVIEW_TICKET_TTL_SECONDS));
	}

	// Restart-required, invalid and unknown previews never issue tickets.
	{
		auto reply = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW netid 42");
		assert (reply.ok);
		auto fields = Fields (reply.payload);
		assert (fields.at ("config.preview.action") == "restart-required");
		assert (fields.at ("config.preview.restart") == "1");
		assert (fields.at ("config.preview.notice") == "restart-required");
		assert (!fields.contains ("config.preview.ticket"));
		reply = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 101");
		assert (reply.ok);
		fields = Fields (reply.payload);
		assert (fields.at ("config.preview.action") == "invalid");
		assert (fields.at ("config.preview.notice") == "invalid");
		assert (!fields.contains ("config.preview.ticket"));
		reply = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW unknown 1");
		assert (!reply.ok && reply.error == ErrorCode::BadArgument);
		reply = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 50 trailing");
		assert (!reply.ok && reply.error == ErrorCode::BadArgument);
	}

	// Apply delegates to the typed Share handler and consumes the ticket.
	int configuredShare = 0;
	assert (i2p::config::GetOption ("share", configuredShare));
	std::string appliedTicket;
	{
		const auto preview = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 50");
		const auto ticket = Fields (preview.payload).at ("config.preview.ticket");
		const auto applied = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + ticket);
		assert (applied.ok);
		const auto fields = Fields (applied.payload);
		assert (fields.at ("admin") == "config-apply");
		assert (fields.at ("result") == "ok");
		assert (fields.at ("code") == "ok");
		assert (fields.at ("message") == "share ratio applied");
		assert (i2p::context.GetShareRatio () == 50);
		assert (g_ExecutorCalls == 1);
		assert (g_Executed.back ().kind == AdminCommandKind::Share && g_Executed.back ().value == 50);
		int after = 0;
		assert (i2p::config::GetOption ("share", after));
		assert (after == configuredShare);
		appliedTicket = ticket;
	}
	// The one-time ticket cannot be replayed.
	{
		const auto replay = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + appliedTicket);
		assert (replay.ok);
		const auto fields = Fields (replay.payload);
		assert (fields.at ("result") == "error");
		assert (fields.at ("code") == "invalid");
		assert (g_ExecutorCalls == 1);
	}
	// An unchanged live value returns a typed no-op without a handler call.
	{
		const auto preview = SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 50");
		const auto fields = Fields (preview.payload);
		assert (fields.at ("config.preview.changed") == "0");
		assert (fields.at ("config.preview.notice") == "unchanged");
		const auto noop = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + fields.at ("config.preview.ticket"));
		assert (noop.ok);
		const auto outcome = Fields (noop.payload);
		assert (outcome.at ("result") == "ok");
		assert (outcome.at ("outcome") == "noop");
		assert (g_ExecutorCalls == 1);
	}
	// A second applied edit invalidates earlier previews by revision.
	{
		const auto first = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 60").payload);
		const auto second = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 70").payload);
		const auto applied = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + second.at ("config.preview.ticket"));
		assert (applied.ok);
		assert (Fields (applied.payload).at ("result") == "ok");
		const auto stale = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + first.at ("config.preview.ticket"));
		assert (stale.ok);
		assert (Fields (stale.payload).at ("result") == "error");
		assert (g_ExecutorCalls == 2);
	}
	// An external runtime change invalidates the observed value.
	{
		const auto preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 80").payload);
		i2p::context.SetShareRatio (75);
		const auto stale = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (stale.ok);
		const auto fields = Fields (stale.payload);
		assert (fields.at ("result") == "error");
		assert (fields.at ("message").find ("changed") != std::string::npos);
		assert (g_ExecutorCalls == 2);
	}

	// Live mappings for transit, bandwidth and loglevel.
	{
		auto preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW notransit on").payload);
		assert (preview.at ("config.preview.action") == "live");
		auto applied = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (Fields (applied.payload).at ("result") == "ok");
		assert (g_Executed.back ().kind == AdminCommandKind::Transit && !g_Executed.back ().enabled);
		assert (!i2p::context.AcceptsTunnels ());
		bool configuredTransit = true;
		assert (i2p::config::GetOption ("notransit", configuredTransit));
		assert (!configuredTransit);

		preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW bandwidth P").payload);
		assert (preview.at ("config.preview.action") == "live");
		applied = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (Fields (applied.payload).at ("result") == "ok");
		assert (g_Executed.back ().kind == AdminCommandKind::Bandwidth
			&& g_Executed.back ().value == 'P');
		assert (i2p::context.GetBandwidthLimit () == i2p::data::EXTRA_BANDWIDTH_LIMIT);

		preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW loglevel debug").payload);
		assert (preview.at ("config.preview.action") == "live");
		applied = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (Fields (applied.payload).at ("result") == "ok");
		assert (g_Executed.back ().kind == AdminCommandKind::LogLevel && g_Executed.back ().value == 5);
	}

	// Stop/start changes the queue generation and invalidates tickets.
	{
		const auto preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 55").payload);
		StopAdminCommandQueue ();
		assert (StartAdminCommandQueue (&FakeExecutor));
		const auto stale = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (stale.ok);
		const auto fields = Fields (stale.payload);
		assert (fields.at ("result") == "error");
		assert (fields.at ("message").find ("generation") != std::string::npos);
		const auto before = g_ExecutorCalls;
		assert (before == 5);
	}
	// Restart-required and forged tickets are refused without a handler call.
	{
		const auto refused = SendRequest ("I2PDTUI/1 ADMIN CONFIG-APPLY " + std::string (32, 'b'));
		assert (refused.ok);
		const auto fields = Fields (refused.payload);
		assert (fields.at ("result") == "error");
		assert (fields.at ("code") == "invalid");
		assert (g_ExecutorCalls == 5);
	}
	// Ticket TTL uses the daemon clock and expires closed.
	{
		std::chrono::steady_clock::time_point now = std::chrono::steady_clock::time_point { }
			+ std::chrono::seconds (1000);
		SetConfigPreviewTicketClockForTesting ([&now] { return now; });
		const auto preview = Fields (SendRequest ("I2PDTUI/1 CONFIG-PREVIEW share 65").payload);
		now += std::chrono::seconds (CONFIG_PREVIEW_TICKET_TTL_SECONDS + 1);
		const auto expired = SendRequest (
			"I2PDTUI/1 ADMIN CONFIG-APPLY " + preview.at ("config.preview.ticket"));
		assert (expired.ok);
		const auto fields = Fields (expired.payload);
		assert (fields.at ("result") == "error");
		assert (g_ExecutorCalls == 5);
		SetConfigPreviewTicketClockForTesting ({ });
	}

	// No live apply rewrote the process option map.
	int finalShare = 0;
	assert (i2p::config::GetOption ("share", finalShare));
	assert (finalShare == configuredShare);
	bool finalTransit = true;
	assert (i2p::config::GetOption ("notransit", finalTransit));
	assert (!finalTransit);
	StopAdminCommandQueue ();
}
}

int main ()
{
	using i2p::config::ParseBandwidthLimit;
	assert (ParseBandwidthLimit ("48") == 48);
	assert (ParseBandwidthLimit ("1999b") == 1);
	assert (ParseBandwidthLimit ("256kb") == 256);
	assert (ParseBandwidthLimit ("100mb") == 100000);
	assert (ParseBandwidthLimit ("2147gb") == 2147000000);
	assert (ParseBandwidthLimit ("2147483647000b") == 2147483647);
	for (const auto value : {"", "0", "999b", "-1", "1kb!", "2148gb", "2147483648", "18446744073709551616b"})
		assert (!ParseBandwidthLimit (value));
	char arg0[] = "test-tui-live-config";
	char * argv[] = { arg0 };
	i2p::config::Init ();
	i2p::config::ParseCmdline (1, argv);
	i2p::config::Finalize ();

	TestSnapshot ();
	TestPreviewAndApply ();

	std::puts ("[tui-live-config] complete");
	return 0;
}

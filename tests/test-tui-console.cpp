/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * Single-operation grammar, public projections and receipt correlation.
 */
#include "tui/ConsoleOptions.h"
#include "tui/ConsoleReport.h"

#include <cassert>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace
{
using namespace i2p::tui;
using namespace i2p::tui::console;

void Options ()
{
	bool service = false;
	char program[] = "i2pd-tui", query[] = "--query=status", json[] = "--json", system[] = "--service";
	char apply[] = "--apply", action[] = "service:sam:off", watch[] = "--watch-progress";
	char * valid[] { program, system, json, query, apply, action };
	const auto options = ParseArguments (4, valid, service);
	assert (options && service && options->json && options->operation && !options->operation->IsWrite ());
	assert (options->operation->Wire () == "STATE");
	assert (!ParseArguments (6, valid, service));
	assert (!ParseArguments (3, valid, service));
	char * write[] { program, apply, action, watch };
	const auto command = ParseArguments (3, write, service);
	assert (command && command->operation && command->operation->IsWrite () && !service);
	assert (command->operation->Wire () == "ADMIN SERVICE-SET sam OFF");
	assert (!ParseArguments (4, write, service));

	for (const auto * name : { "status", "info", "peers", "tunnels", "stats", "diagnostics", "isolation", "services",
			 "netdb", "config", "destinations", "torrents", "torrents:0", "torrents:1:16:18446744073709551615" })
		assert (Operation::Parse (false, name) && !Operation::Parse (true, name));
	for (const auto * name : { "online:on", "transit:off", "share:0", "share:100", "bandwidth:X", "loglevel:warn",
			 "log-reopen", "peertest:6", "service:i2cp:on", "reload-http-accounts", "reload-sam-accounts",
			 "reload-blocklist", "torrent-stop:0:1:5", "torrent-start:1:18446744073709551615:2147483647" })
		assert (Operation::Parse (true, name) && !Operation::Parse (false, name));
	for (const auto * bad : { "", "ADMIN TRANSIT OFF", "online:ON", "status:", "loglevel:debug\nADMIN",
			 "share:-1", "share:101", "bandwidth:Y", "loglevel:other", "service:other:on", "peertest:5",
			 "log-reopen:", "torrents::1:2", "torrents:0:1", "torrents:0:1:0", "torrent-start:1:0:2",
			 "torrent-stop:1:5:0", "torrent-stop:1:5:1:2", "torrent-stop:1:18446744073709551616:1" })
		assert (!Operation::Parse (true, bad) && !Operation::Parse (false, bad));
}

void Projections ()
{
	const auto query = Operation::Parse (false, "peers");
	assert (query);
	const std::string fields = "protocol=1\nconnections.count=2\npeers.count=3\nnetdb.routers=19\nnetdb.floodfills=6\n";
	const auto report = Report::Read (*query, fields + "router.hash=hidden\nrestart.generation=secret\n");
	assert (report.Result () == Status::Ok);
	assert (report.Json (*query) == "{\"operation\":\"peers\",\"status\":\"ok\",\"fields\":"
		"{\"connections.count\":\"2\",\"netdb.floodfills\":\"6\",\"netdb.routers\":\"19\",\"peers.count\":\"3\"}}\n");
	for (const auto * tail : { "peers.count=9\n", "a=bad", "malformed\n", "foo=a\r\n", "result=error\n" })
		assert (Report::Read (*query, fields + tail).Result () == Status::Unknown);
	assert (Report::Read (*query, "peers.count=1\n").Result () == Status::Unknown);
	const auto config = Operation::Parse (false, "config");
	assert (config);
	const std::string snapshot = "config.schema=1\nconfig.readonly=1\nconfig.count=2\n"
		"config.option.0.name=ipv6\nconfig.option.0.type=bool\nconfig.option.0.value=1\n"
		"config.option.1.name=family\nconfig.option.1.type=string\nconfig.option.1.value=private\n";
	const auto settings = Report::Read (*config, snapshot);
	assert (settings.Values ().size () == 1 && settings.Values ().at ("ipv6") == "1");
	assert (Report::Read (*config, snapshot.substr (0, snapshot.find ("config.option.1"))).Result () == Status::Unknown);
	const auto services = Operation::Parse (false, "services");
	assert (services);
	const std::string inventory = "service=secret\nservice=secret2\nservice.count=2\nservice.truncated=0\n"
		"tunnel.service.count=0\ntunnel.service.truncated=0\nruntime.service=sam|1|0\nruntime.service=bob|0|0\n"
		"runtime.service=i2cp|0|1\nruntime.service=i2pcontrol|0|0\nruntime.service.count=4\n";
	const auto runtime = Report::Read (*services, inventory);
	assert (runtime.Values ().at ("sam.running") == "1" && runtime.Values ().at ("sam.configured") == "0");
	assert (runtime.Json (*services).find ("secret") == std::string::npos);
	assert (Report::Read (*services, inventory + "runtime.service=sam|1|0\n").Result () == Status::Unknown);
	assert (Report::Read (*services, inventory + "service=extra\n").Result () == Status::Unknown);
	assert (Report::Read (*services, inventory + "tunnel.service=extra\n").Result () == Status::Unknown);
	const auto destinations = Operation::Parse (false, "destinations");
	assert (destinations);
	const std::string totals = "destinations.count=1\ndestinations.total=1\ndestinations.truncated=0\n";
	const auto listed = Report::Read (*destinations, "destination=private\n" + totals);
	assert (listed.Result () == Status::Ok && listed.Json (*destinations).find ("private") == std::string::npos);
	assert (Report::Read (*destinations, totals).Result () == Status::Unknown);
	assert (Report::Read (*destinations, "destinations.count=0\ndestinations.total=0\ndestinations.truncated=1\n")
		.Result () == Status::Unknown);
	const auto tunnels = Operation::Parse (false, "torrents");
	assert (tunnels);
	const std::string list = "torrent.tunnels=1\ntorrent.tunnels.total=1\ntorrent.tunnels.truncated=0\n"
		"torrent.tunnel.0.name=private\ntorrent.tunnel.0.torrents=3\n";
	const auto valid = Report::Read (*tunnels, list + "torrent.tunnel.0.index=0\n");
	assert (valid.Result () == Status::Ok && valid.Json (*tunnels).find ("private") == std::string::npos);
	assert (Report::Read (*tunnels, list + "torrent.tunnel.0.index=1\n").Result () == Status::Unknown);
	assert (Report::Read (*tunnels, list).Result () == Status::Unknown);
}

void State ()
{
	const std::string snapshot = "protocol=1\nrouter.version=4.3.0\nrouter.i2p_version=0.9.71\nrouter.netid=2\n"
		"router.uptime=21\nconnections.count=2\nrouter.floodfill=0\nrouter.bandwidth_limit=48\n"
		"transport.online=1\ntransport.ntcp2=1\ntransport.ssu2=0\nrouter.accepts_tunnels=1\n"
		"network.v4=1\nnetwork.v6=0\nnetwork.status4=OK\nnetwork.status6=Unknown\n"
		"network.error4=none\nnetwork.error6=offline\nnetwork.testing4=0\nnetwork.testing6=0\n"
		"tunnels.inbound=2\ntunnels.outbound=3\ntunnels.transit=0\ntunnels.success=50\n"
		"tunnels.queue=0\ntunnels.build_queue=1\ntraffic.received=100\ntraffic.sent=200\ntraffic.transit=0\n"
		"bandwidth.in=1\nbandwidth.out=2\nbandwidth.transit=0\nbandwidth.in15=1\nbandwidth.out15=2\n"
		"router.signer=2\nrouter.signer.rejects=0\nrouter.signer.ssu2=0\nstorage.fixed.writer=0\n"
		"storage.artifact.writer=0\nsecurity.platform=Linux\nsecurity.isolation=partial\n"
		"security.core.network=1\nsecurity.core.persistent_write=1\nsecurity.worker.log=1\n"
		"security.worker.artifacts=0\nsecurity.worker.router_storage=0\nsecurity.worker.signer=0\n"
		"security.worker.reseed=0\nsecurity.worker.network_udp=0\nsecurity.worker.network_tcp=0\n"
		"log.level=3\nlog.dropped=0\nlog.local.dropped=0\nlog.worker.dropped=0\n"
		"log.worker.confirmed=0\nlog.worker.unknown=0\nadmin.queue.running=1\nadmin.queue.busy=0\n"
		"admin.queue.pending=1\nadmin.queue.capacity=8\nrestart.generation=private\nrouter.hash=private\n";
	for (const auto * name : { "status", "info", "tunnels", "stats", "diagnostics", "isolation" })
	{
		const auto operation = Operation::Parse (false, name);
		assert (operation);
		const auto report = Report::Read (*operation, snapshot);
		assert (report.Result () == Status::Ok && report.Json (*operation).find ("private") == std::string::npos);
		assert (Report::Read (*operation, snapshot + "protocol=1\n").Result () == Status::Unknown);
	}
	const auto isolation = Operation::Parse (false, "isolation");
	assert (isolation);
	assert (Report::Read (*isolation, snapshot + "storage.fixed.delegated=1\n").Result () == Status::Ok);
	assert (Report::Read (*isolation, snapshot + "storage.fixed.delegated=2\n").Result () == Status::Unknown);
	const auto security = Report::Read (*isolation, snapshot);
	assert (security.Result () == Status::Ok && security.Values ().at ("security.platform") == "Linux"
		&& security.Values ().at ("security.isolation") == "partial"
		&& security.Values ().at ("security.core.network") == "1"
		&& security.Values ().at ("security.worker.log") == "1"
		&& security.Values ().at ("security.worker.network_udp") == "0"
		&& security.Values ().at ("security.worker.network_tcp") == "0");
	auto replaceField = [&] (std::string payload, std::string_view from, std::string_view to)
	{
		const auto position = payload.find (from);
		assert (position != std::string::npos);
		payload.replace (position, from.size (), to);
		return payload;
	};
	for (const auto * platform :
		{ "Linux", "OpenBSD", "FreeBSD", "NetBSD", "Windows", "ReactOS", "Android", "macOS", "FreeDOS", "Unknown" })
	{
		const auto report = Report::Read (
			*isolation, replaceField (snapshot, "security.platform=Linux", std::string ("security.platform=") + platform));
		assert (report.Result () == Status::Ok && report.Values ().at ("security.platform") == platform);
	}
	assert (Report::Read (*isolation, replaceField (snapshot, "security.platform=Linux", "security.platform=Plan9"))
				.Result ()
		== Status::Unknown);
	// A delegated network worker is reported even while its listener is not
	// bound. OperationalMetrics network.udp/network.tcp retain the separate
	// 0/1/2 (absent/bound/delegated-unbound) detail.
	const auto noLog = replaceField (snapshot, "security.worker.log=1", "security.worker.log=0");
	const auto monolithic
		= Report::Read (*isolation, replaceField (noLog, "security.isolation=partial", "security.isolation=monolithic"));
	assert (monolithic.Result () == Status::Ok && monolithic.Values ().at ("security.isolation") == "monolithic"
		&& monolithic.Values ().at ("security.worker.log") == "0"
		&& monolithic.Values ().at ("security.worker.network_udp") == "0"
		&& monolithic.Values ().at ("security.worker.network_tcp") == "0");
	const auto unboundUDP
		= replaceField (noLog, "security.worker.network_udp=0", "security.worker.network_udp=1");
	const auto udpReport = Report::Read (*isolation, unboundUDP + "network.udp=2\nnetwork.tcp=2\n");
	assert (udpReport.Result () == Status::Ok && udpReport.Values ().at ("security.isolation") == "partial"
		&& udpReport.Values ().at ("security.worker.network_udp") == "1"
		&& udpReport.Values ().at ("security.worker.network_tcp") == "0");
	const auto unboundTCP
		= replaceField (noLog, "security.worker.network_tcp=0", "security.worker.network_tcp=1");
	const auto tcpReport = Report::Read (*isolation, unboundTCP);
	assert (tcpReport.Result () == Status::Ok && tcpReport.Values ().at ("security.isolation") == "partial"
		&& tcpReport.Values ().at ("security.worker.network_udp") == "0"
		&& tcpReport.Values ().at ("security.worker.network_tcp") == "1");
	assert (Report::Read (*isolation,
				replaceField (unboundUDP, "security.worker.network_udp=1", "security.worker.network_udp=2"))
				.Result ()
		== Status::Unknown);
	assert (Report::Read (*isolation, replaceField (snapshot, "security.isolation=partial", "security.isolation=unknown"))
				.Result ()
		== Status::Unknown);
	const auto legacyIsolation
		= Report::Read (*isolation,
			"protocol=1\nrouter.signer=0\nrouter.signer.rejects=0\nrouter.signer.ssu2=0\nstorage.fixed.writer=0\n"
			"storage.artifact.writer=0\nlog.worker.confirmed=0\nlog.worker.unknown=0\n");
	assert (legacyIsolation.Result () == Status::Ok);
	const auto netdb = Operation::Parse (false, "netdb");
	assert (netdb);
	const auto report = Report::Read (*netdb, "netdb.routers=3\nnetdb.floodfills=1\nnetdb.leasesets=3\n"
		"netdb.reseeding=0\nrouter.hidden=1\nrouter.floodfill=0\nrouter.family=private\n");
	assert (report.Result () == Status::Ok && report.Json (*netdb).find ("private") == std::string::npos);
}

void Receipts ()
{
	const auto command = Operation::Parse (true, "online:off");
	assert (command);
	assert (Report (Status::Unavailable).Json (*command)
		== "{\"operation\":\"online\",\"status\":\"unavailable\",\"fields\":{}}\n");
	const auto notice = RemoteDiagnostic ("denied\ntoken=private\r\nAuthorization: Bearer hidden");
	assert (notice.find ("private") == std::string::npos && notice.find ("hidden") == std::string::npos);
	assert (notice.find_first_of ("\r\n") == std::string::npos && notice.find ("<redacted>") != std::string::npos);
	assert (RemoteDiagnostic (std::string (8193, 'a')).size () <= 512);
	const auto read = [&] (std::string_view payload) { return Report::Read (*command, payload).Result (); };
	assert (read ("admin=online\nresult=ok\ncode=ok\nonline=0\n") == Status::Ok);
	assert (read ("admin=online\nresult=ok\ncode=ok\nonline=1\n") == Status::Unknown);
	assert (read ("admin=online\nresult=ok\ncode=ok\n") == Status::Unknown);
	assert (read ("admin=online\nresult=accepted\ncode=accepted\n") == Status::Pending);
	assert (read ("admin=online\nresult=accepted\ncode=accepted\nservice=sam\n") == Status::Unknown);
	assert (read ("admin=online\nresult=ok\ncode=ok\nonline=0\nbogus=1\n") == Status::Unknown);
	assert (read ("admin=online\nresult=error\ncode=queue-full\nbogus=1\n") == Status::Unknown);
	assert (read ("admin=online\nresult=error\ncode=queue-full\nservice=sam\n") == Status::Unknown);
	assert (read ("admin=online\nresult=error\ncode=queue-full\n") == Status::Rejected);
	assert (read ("admin=online\nresult=accepted\ncode=accepted\nvalue=0\n") == Status::Pending);
	assert (read ("admin=transit\nresult=ok\ncode=ok\n") == Status::Unknown);
	assert (read ("result=ok\n") == Status::Unknown);
	assert (read ("admin=online\nresult=ok\ncode=ok\nonline=0\noutcome=started\n") == Status::Unknown);
	auto receipt = [] (std::string_view action, std::string_view name, std::string_view fields)
	{
		const auto operation = Operation::Parse (true, action);
		assert (operation);
		std::string payload ("admin=");
		payload += name;
		payload += "\nresult=ok\ncode=ok\n";
		payload += fields;
		payload += "message=private\n";
		const auto result = Report::Read (*operation, payload);
		assert (result.Json (*operation).find ("private") == std::string::npos);
		return result.Result ();
	};
	assert (receipt ("transit:on", "transit", "value=0\ntransit=1\n") == Status::Ok);
	assert (receipt ("transit:on", "transit", "value=0\ntransit=0\n") == Status::Unknown);
	assert (receipt ("service:sam:on", "service-set", "service=sam\noutcome=started\nvalue=1\nrunning=1\n")
		== Status::Ok);
	assert (receipt ("service:i2cp:off", "service-set", "service=i2cp\noutcome=already-stopped\nvalue=0\nrunning=0\n")
		== Status::Ok);
	assert (receipt ("service:sam:on", "service-set", "outcome=started\nvalue=1\nrunning=1\n") == Status::Unknown);
	assert (receipt ("service:sam:on", "service-set", "service=bob\noutcome=started\nvalue=1\nrunning=1\n")
		== Status::Unknown);
	assert (receipt ("service:sam:on", "service-set", "service=sam\nservice=sam\noutcome=started\nvalue=1\nrunning=1\n")
		== Status::Unknown);
	const auto serviceOn = Operation::Parse (true, "service:sam:on");
	const auto serviceOff = Operation::Parse (true, "service:sam:off");
	const auto logReopen = Operation::Parse (true, "log-reopen");
	assert (serviceOn && serviceOff && logReopen);
	assert (Report::Read (*serviceOn,
				"admin=service-set\nresult=accepted\ncode=accepted\nservice=sam\nvalue=0\n")
				.Result ()
		== Status::Pending);
	assert (Report::Read (*serviceOff,
				"admin=service-set\nresult=accepted\ncode=accepted\nservice=sam\nrunning=1\n")
				.Result ()
		== Status::Unknown);
	assert (Report::Read (*serviceOn,
				"admin=service-set\nresult=accepted\ncode=accepted\nservice=bob\n")
				.Result ()
		== Status::Unknown);
	assert (Report::Read (*logReopen, "admin=log-reopen\nresult=accepted\ncode=accepted\nvalue=0\n")
				.Result ()
		== Status::Pending);
	assert (receipt ("online:on", "online", "service=sam\nonline=1\n") == Status::Unknown);
	assert (receipt ("online:on", "online", "value=0\nservice=sam\nonline=1\n") == Status::Unknown);
	assert (receipt ("loglevel:info", "loglevel", "value=4\nonline=1\n") == Status::Unknown);
	assert (receipt ("share:0", "share", "value=0\ntransit=0\n") == Status::Unknown);
	assert (receipt ("peertest:4", "peertest", "value=0\nrunning=0\n") == Status::Unknown);
	for (const auto * fields : { "running=0\n", "outcome=started\nvalue=0\nrunning=0\n",
			 "outcome=stopped\nvalue=1\nrunning=0\n", "outcome=stopped\nvalue=0\nrunning=1\n",
			 "outcome=noop\nvalue=0\nrunning=0\n" })
		assert (receipt ("service:bob:off", "service-set", std::string ("service=bob\n") + fields) == Status::Unknown);
	assert (receipt ("log-reopen", "log-reopen", "value=0\nreopened=1\n") == Status::Ok);
	assert (receipt ("log-reopen", "log-reopen", "value=0\nreopened=0\n") == Status::Unknown);
	assert (receipt ("loglevel:info", "loglevel", "value=4\n") == Status::Ok);
	assert (receipt ("loglevel:warn", "loglevel", "value=4\n") == Status::Unknown);
	assert (receipt ("share:0", "share", "value=0\n") == Status::Ok);
	assert (receipt ("share:100", "share", "value=10\n") == Status::Unknown);
	assert (receipt ("bandwidth:P", "bandwidth", "value=2048\n") == Status::Ok);
	assert (receipt ("bandwidth:P", "bandwidth", "value=80\n") == Status::Unknown);
	assert (receipt ("bandwidth:X", "bandwidth", "value=1000000\n") == Status::Ok);
	assert (receipt ("peertest:4", "peertest", "value=0\n") == Status::Pending);
	assert (receipt ("reload-sam-accounts", "sam-accounts-reload", "value=0\n") == Status::Pending);
	assert (receipt ("reload-http-accounts", "http-accounts-reload", "value=0\n") == Status::Ok);
	assert (receipt ("reload-blocklist", "blocklist-reload", "value=0\n") == Status::Ok);
	assert (receipt ("reload-http-accounts", "http-accounts-reload", "value=0\nonline=1\n") == Status::Unknown);
	assert (receipt ("reload-blocklist", "blocklist-reload", "value=0\nservice=sam\n") == Status::Unknown);
	const auto samReload = Operation::Parse (true, "reload-sam-accounts");
	assert (samReload);
	assert (Report::Read (*samReload,
				"admin=sam-accounts-reload\nresult=accepted\ncode=accepted\nvalue=0\n")
				.Result ()
		== Status::Pending);
	assert (Report::Read (*samReload,
				"admin=sam-accounts-reload\nresult=accepted\ncode=accepted\nvalue=0\nservice=sam\n")
				.Result ()
		== Status::Unknown);
	const std::string applied = "admin=tunnel-apply\nresult=ok\ncode=ok\nvalue=37\n";
	assert (ClientDisposition (applied, { }, "ADMIN TUNNEL-APPLY 37") == CommandDisposition::Ok);
	assert (ClientDisposition (applied, { }, "ADMIN TUNNEL-APPLY 38") == CommandDisposition::Unknown);
	RequestError remote { RequestErrorKind::Remote, { }, ErrorCode::Internal };
	assert (remote.MayHaveApplied ());
	remote.code = ErrorCode::ResponseTooLarge;
	assert (remote.MayHaveApplied ());
	remote.code = ErrorCode::BadArgument;
	assert (!remote.MayHaveApplied ());
	remote.kind = RequestErrorKind::Transport;
	assert (remote.MayHaveApplied ());
	remote.kind = RequestErrorKind::Local;
	assert (!remote.MayHaveApplied ());
}

void Torrents ()
{
	const auto query = Operation::Parse (false, "torrents:2:16:9");
	assert (query && query->Wire () == "TORRENT-PAGE 2 0 list 16 16 9");
	const std::string prefix = "torrent.tunnel.index=2\ntorrent.0.index=16\ntorrent.0.id=7\ntorrent.0.name=private\n"
		"torrent.0.status=downloading\ntorrent.0.wanted=16\ntorrent.0.have=0\ntorrent.0.total=30\ntorrent.count=1\n"
		"page.total=19\npage.offset=16\npage.count=1\npage.next=17\npage.stale=0\n";
	const auto page = Report::Read (*query, prefix + "page.revision=9\n");
	assert (page.Result () == Status::Ok && page.Values ().at ("page.next") == "17");
	assert (page.Json (*query).find ("private") == std::string::npos);
	assert (Report::Read (*query, prefix + "page.revision=10\n").Result () == Status::Unknown);
	assert (Report::Read (*query, "torrent.tunnel.index=2\npage.stale=1\n").Result () == Status::Rejected);
	const auto action = Operation::Parse (true, "torrent-start:2:9:7");
	assert (action && action->Wire () == "TORRENT-BATCH 2 9 start 7");
	const auto read = [&] (const std::string & result)
	{ return Report::Read (*action, "tunnel=2\nresult=ok\nbatch.revision=9\nbatch.outcomes=" + result).Result (); };
	assert (read ("7:unchanged\n") == Status::Ok);
	assert (read ("7:accepted\n") == Status::Pending);
	assert (read ("7:blocked\nbatch.failed=7\n") == Status::Rejected);
	assert (read ("7:unknown\nbatch.failed=7\n") == Status::Unknown);
	assert (read ("7:busy\nbatch.failed=6\n") == Status::Unknown);
	assert (read ("7:unchanged\nbatch.failed=7\n") == Status::Unknown);
	assert (read ("7:unchanged\nbatch.failed=\n") == Status::Unknown);
	assert (read ("7:missing\n") == Status::Unknown);
	assert (read ("6:accepted\n") == Status::Unknown);
	assert (read ("7:accepted 6:accepted\n") == Status::Unknown);
	assert (read ("7:accepted\ncommand.unknown=1\n") == Status::Unknown);
	const std::string mixed = "1:unchanged 2:blocked 3:accepted 4:unknown";
	const std::set<int> selected { 1, 2, 3, 4 };
	assert (BatchReceipt (mixed, 9, 9, selected, "2 4").size () == 4);
	assert (BatchReceipt (mixed, 9, 9, selected, std::nullopt).empty ());
	assert (BatchReceipt (mixed, 9, 9, selected, "2 3").empty ());
	assert (BatchReceipt (mixed, 9, 9, selected, "4 2").empty ());
	assert (BatchReceipt (mixed, 9, 10, selected, "2 4").empty ());
}
}

int main ()
{
	Options ();
	Projections ();
	State ();
	Receipts ();
	Torrents ();
}

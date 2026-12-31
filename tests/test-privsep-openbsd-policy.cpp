/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: test privsep openbsd policy.
 *
 * OpenBSD policy and negative-capability checks: per-role pledge/unveil
 * separation, the supervisor's pre-created-worker policy, the
 * disabled storage-broker role, the first/runtime promise relationship,
 * the single pledge-file parser and preopened descriptor validation.
 * Every role/configuration pair must emit only known pledge(2) promise
 * names and absolute, non-root unveil rules; "exec" and "error" are
 * forbidden. Roles that use the inherited connected channel carry stdio,
 * which permits sendmsg(2)/recvmsg(2) without an address or descriptor
 * passing; only Network needs unix for AF_UNIX/AF_INET socket creation,
 * with descriptor reception only for its opt-in socket handoff and no
 * sendfd grant. Forked children prove that the role channel still works
 * after pledge, that storage cannot use the network or fork, that the
 * supervisor cannot exec any image, and that unveil cannot be re-opened
 * after the lock.
 *
 */

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <span>
#include <stdlib.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "privsep/OpenBSDSandbox.h"
#if defined(__OpenBSD__)
#include "privsep/Supervisor.h"
#endif

using namespace i2p::privsep;

#if !defined(__OpenBSD__)
int main ()
{
	// The sandbox primitives exist only on OpenBSD; CTest treats 77 as
	// SKIP.
	return 77;
}
#else
namespace
{
OpenBSDPolicyConfig BaseConfig ()
{
	OpenBSDPolicyConfig config;
	config.preopenedStorageIpc = true;
	config.dataDir = "/var/empty";
	config.usePledge = true;
	return config;
}

bool HasPromiseText (std::string_view list, std::string_view name)
{
	size_t pos = 0;
	while (pos < list.size ())
	{
		while (pos < list.size () && list[pos] == ' ') ++pos;
		const size_t begin = pos;
		while (pos < list.size () && list[pos] != ' ') ++pos;
		if (begin != pos && list.substr (begin, pos - begin) == name) return true;
	}
	return false;
}

/*
 * Every generated token must be reviewable without applying the policy:
 * a promise name from the pledge(2) table, and an unveil rule naming an
 * absolute path below the filesystem root with a permission subset of
 * "rwc". A typo or a widened root is otherwise caught only at run time
 * on OpenBSD, where pledge(2) is EINVAL and unveil grants too much.
 */
void ExpectReviewablePolicy (const OpenBSDPolicy & policy)
{
	size_t pos = 0;
	while (pos < policy.pledge.size ())
	{
		while (pos < policy.pledge.size () && policy.pledge[pos] == ' ') ++pos;
		const size_t begin = pos;
		while (pos < policy.pledge.size () && policy.pledge[pos] != ' ') ++pos;
		if (begin == pos) continue;
		const std::string_view token (policy.pledge.data () + begin, pos - begin);
		assert (IsKnownPledgePromiseName (token));
	}
	for (const auto & rule : policy.unveil)
	{
		assert (!rule.path.empty ());
		assert (rule.path.front () == '/');
		assert (rule.path.find_first_not_of ('/') != std::string::npos);
		assert (rule.path.find ('\0') == std::string::npos);
		assert (!rule.permissions.empty ());
		for (char permission : rule.permissions)
			assert (std::string_view ("rwc").find (permission) != std::string_view::npos);
	}
}

template <typename Action> void ExpectPledgeViolation (OpenBSDWorkerRole role, Action action)
{
	const pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0)
	{
		OpenBSDPolicyConfig config = BaseConfig ();
		// The isolated log role requires an explicit syslog or file sink;
		// use syslog here so the probe can still reach its pledge action.
		if (role == OpenBSDWorkerRole::Log) config.logToSyslog = true;
		auto policy = BuildOpenBSDPolicy (role, config);
		if (!policy) _exit (2);
		if (!ApplyOpenBSDPolicy (*policy)) _exit (3);
		action ();
		_exit (0);
	}
	int status = 0;
	pid_t reaped;
	do reaped = waitpid (pid, &status, 0);
	while (reaped < 0 && errno == EINTR);
	assert (reaped == pid);
	// The policy was applied (the child got past the exit codes above) and
	// the forbidden operation was a pledge violation: an uncatchable
	// SIGABRT.
	assert (WIFSIGNALED (status));
	assert (WTERMSIG (status) == SIGABRT);
}

/* Keep irreversible kernel changes in a child and assert a clean exit. */
template <typename Body> void ExpectCleanExit (Body body)
{
	const pid_t pid = fork ();
	assert (pid >= 0);
	if (pid == 0) _exit (body ());
	int status = 0;
	pid_t reaped;
	do reaped = waitpid (pid, &status, 0);
	while (reaped < 0 && errno == EINTR);
	assert (reaped == pid);
	assert (WIFEXITED (status));
	assert (WEXITSTATUS (status) == 0);
}

/*
 * A worker's inherited AF_UNIX channel frames use sendmsg(2)/recvmsg(2)
 * without an address or SCM_RIGHTS; OpenBSD stdio permits that on the
 * already-open channel. Prove each buildable role can still exchange a
 * frame after the role policy is applied without granting unix to roles
 * that only inherit the connected socket.
 */
void ExpectRoleChannelIO (OpenBSDWorkerRole role)
{
	ExpectCleanExit ([role] () -> int
	{
		int pair[2] = { -1, -1 };
		if (socketpair (AF_UNIX, SOCK_SEQPACKET, 0, pair) != 0) return 2;
		OpenBSDPolicyConfig config = BaseConfig ();
		if (role == OpenBSDWorkerRole::Log) config.logToSyslog = true;
		if (role == OpenBSDWorkerRole::Storage)
		{
			// ValidateWorkerPolicy requires storage to carry at least one
			// unveil rule; /tmp is an existing absolute path and this test
			// never opens/stats payload files afterward.
			config.useUnveil = true;
			config.dataDir = "/tmp";
			config.certsDir = "/tmp";
		}
		auto policy = BuildOpenBSDPolicy (role, config);
		if (!policy) return 3;
		if (!ApplyOpenBSDPolicy (*policy)) return 4;
		char outgoing = 'x';
		char incoming = 0;
		struct iovec outIov { &outgoing, 1 };
		struct iovec inIov { &incoming, 1 };
		struct msghdr outMessage { };
		outMessage.msg_iov = &outIov;
		outMessage.msg_iovlen = 1;
		struct msghdr inMessage { };
		inMessage.msg_iov = &inIov;
		inMessage.msg_iovlen = 1;
		ssize_t sent;
		do sent = ::sendmsg (pair[1], &outMessage, 0);
		while (sent < 0 && errno == EINTR);
		if (sent != 1) return 5;
		ssize_t received;
		do received = ::recvmsg (pair[0], &inMessage, 0);
		while (received < 0 && errno == EINTR);
		if (received != 1 || incoming != outgoing) return 6;
		close (pair[0]);
		close (pair[1]);
		return 0;
	});
}

void TestPolicySeparation ()
{
	// The inherited channel's sendmsg(2)/recvmsg(2) frames are covered by
	// stdio; neither new sockets nor descriptor passing belong to storage.
	auto storage = BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, BaseConfig ());
	assert (storage.has_value ());
	assert (!storage->HasExternalNetwork ());
	assert (storage->HasPersistentWrite ());
	assert (!storage->HasProcessCreation ());
	assert (!storage->HasLocalIpc ());
	assert (storage->pledge == "stdio rpath wpath cpath");
	// The storage role must never carry an external-network promise, even
	// through a future configuration flag, nor descriptor passing.
	for (const char * promise : { "inet", "dns", "mcast", "route", "recvfd", "sendfd", "proc", "exec", "error" })
		assert (!HasPromiseText (storage->pledge, promise));
	auto storageFlags = BaseConfig ();
	storageFlags.socketHandoff = true;
	storageFlags.routeInfo = true;
	storageFlags.upnp = true;
	storageFlags.dnsLookup = true;
	auto storageWithFlags = BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, storageFlags);
	assert (storageWithFlags.has_value ());
	assert (storageWithFlags->pledge == "stdio rpath wpath cpath");
	assert (!HasPromiseText (storageWithFlags->pledge, "recvfd"));
	assert (!HasPromiseText (storageWithFlags->pledge, "sendfd"));
	auto missingRoot = BaseConfig ();
	missingRoot.useUnveil = true;
	missingRoot.dataDir.clear ();
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, missingRoot).has_value ());
	auto missingChannel = BaseConfig ();
	missingChannel.preopenedStorageIpc = false;
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, missingChannel));
	auto missingPledge = BaseConfig ();
	missingPledge.usePledge = false;
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, missingPledge));
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Supervisor, missingPledge));
	assert (!BuildOpenBSDPolicy (static_cast<OpenBSDWorkerRole> (255), BaseConfig ()));

	auto network = BuildOpenBSDPolicy (OpenBSDWorkerRole::Network, BaseConfig ());
	assert (network.has_value ());
	assert (network->HasExternalNetwork ());
	assert (!network->HasPersistentWrite ());
	assert (!network->HasProcessCreation ());
	assert (network->HasLocalIpc ());
	assert (network->pledge == "stdio unix inet dns");
	assert (!HasPromiseText (network->pledge, "recvfd"));
	assert (!HasPromiseText (network->pledge, "sendfd"));
	OpenBSDPolicyConfig handoff = BaseConfig ();
	handoff.socketHandoff = true;
	handoff.dnsLookup = false;
	handoff.routeInfo = true;
	auto networkHandoff = BuildOpenBSDPolicy (OpenBSDWorkerRole::Network, handoff);
	assert (networkHandoff.has_value ());
	assert (networkHandoff->pledge == "stdio unix inet recvfd route");
	assert (HasPromiseText (networkHandoff->pledge, "recvfd"));
	assert (!HasPromiseText (networkHandoff->pledge, "sendfd"));
	assert (HasPromiseText (networkHandoff->pledge, "route"));
	assert (!HasPromiseText (networkHandoff->pledge, "dns"));

	auto supervisor = BuildOpenBSDPolicy (OpenBSDWorkerRole::Supervisor, BaseConfig ());
	assert (supervisor.has_value ());
	assert (!supervisor->HasExternalNetwork ());
	assert (!supervisor->HasPersistentWrite ());
	assert (supervisor->HasProcessCreation ());
	// The inherited control and log-worker channels use sendmsg/recvmsg
	// covered by stdio; unix would allow new AF_UNIX sockets. Post-pledge
	// traffic carries no descriptors, so recvfd/sendfd stay absent
	// alongside proc for its pre-created children.
	assert (!supervisor->HasLocalIpc ());
	assert (supervisor->pledge == "stdio proc");
	assert (!HasPromiseText (supervisor->pledge, "recvfd"));
	assert (!HasPromiseText (supervisor->pledge, "sendfd"));
	assert (!supervisor->useUnveil);
	assert (supervisor->unveil.empty ());
	assert (!HasPromiseText (supervisor->pledge, "exec"));
	assert (!HasPromiseText (supervisor->pledge, "error"));
	assert (!HasPromiseText (supervisor->pledge, "id"));

	// The on-demand broker required fork/exec after its own sandbox and is
	// refused rather than granted the forbidden exec promise.
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::StorageBroker, BaseConfig ()).has_value ());

	auto crypto = BuildOpenBSDPolicy (OpenBSDWorkerRole::Crypto, BaseConfig ());
	assert (crypto.has_value ());
	assert (!crypto->HasExternalNetwork ());
	assert (!crypto->HasPersistentWrite ());
	assert (!crypto->HasProcessCreation ());
	// Key handles use pre-opened descriptors and the inherited channel;
	// stdio covers its sendmsg/recvmsg frames without granting new
	// AF_UNIX sockets, descriptor passing or pathname/network authority.
	assert (!crypto->HasLocalIpc ());
	assert (crypto->pledge == "stdio");
	assert (!HasPromiseText (crypto->pledge, "recvfd"));
	assert (!HasPromiseText (crypto->pledge, "sendfd"));
	assert (crypto->unveil.empty ());

	auto admin = BuildOpenBSDPolicy (OpenBSDWorkerRole::Admin, BaseConfig ());
	assert (admin.has_value ());
	assert (!admin->HasExternalNetwork ());
	assert (!admin->HasPersistentWrite ());
	assert (!admin->HasProcessCreation ());
	// Administrative frames use the inherited channel's sendmsg/recvmsg
	// covered by stdio, with no new sockets, descriptor passing or
	// path/network authority.
	assert (!admin->HasLocalIpc ());
	assert (admin->pledge == "stdio");
	assert (!HasPromiseText (admin->pledge, "recvfd"));
	assert (!HasPromiseText (admin->pledge, "sendfd"));
	assert (admin->unveil.empty ());

	// The single cross-role invariant: external network and persistent
	// writes never coexist in one process, for every buildable role.
	const OpenBSDWorkerRole roles[] = { OpenBSDWorkerRole::Supervisor, OpenBSDWorkerRole::Log,
		OpenBSDWorkerRole::Storage, OpenBSDWorkerRole::Network, OpenBSDWorkerRole::Crypto, OpenBSDWorkerRole::Admin };
	for (const auto role : roles)
	{
		OpenBSDPolicyConfig config = BaseConfig ();
		config.dataDir = "/var/i2pd";
		config.certsDir = "/var/i2pd/certificates";
		config.logPath = "/var/i2pd/i2pd.log";
		config.preopenedLog = role == OpenBSDWorkerRole::Log;
		auto policy = BuildOpenBSDPolicy (role, config);
		assert (policy.has_value ());
		assert (!(policy->HasExternalNetwork () && policy->HasPersistentWrite ()));
		// Only the supervisor owns already-created children.
		if (role != OpenBSDWorkerRole::Supervisor) assert (!policy->HasProcessCreation ());
		// Every role uses the inherited channel via stdio; only Network
		// creates sockets and needs unix. No default role receives a
		// descriptor grant.
		assert (HasPromiseText (policy->pledge, "stdio"));
		assert (HasPromiseText (policy->pledge, "unix") == (role == OpenBSDWorkerRole::Network));
		assert (!HasPromiseText (policy->pledge, "recvfd"));
		assert (!HasPromiseText (policy->pledge, "sendfd"));
		assert (!HasPromiseText (policy->pledge, "exec"));
		assert (!HasPromiseText (policy->pledge, "error"));
		std::string_view expected;
		switch (role)
		{
		case OpenBSDWorkerRole::Supervisor: expected = "stdio proc"; break;
		case OpenBSDWorkerRole::Log: expected = "stdio"; break;
		case OpenBSDWorkerRole::Storage: expected = "stdio rpath wpath cpath"; break;
		case OpenBSDWorkerRole::Network: expected = "stdio unix inet dns"; break;
		case OpenBSDWorkerRole::Crypto:
		case OpenBSDWorkerRole::Admin: expected = "stdio"; break;
		case OpenBSDWorkerRole::StorageBroker: assert (false); break;
		}
		assert (policy->pledge == expected);
	}

	// The promise table itself is the authority for both a generated
	// policy and an operator pledge file.
	assert (IsKnownPledgePromiseName ("stdio"));
	assert (IsKnownPledgePromiseName ("sendfd"));
	assert (IsKnownPledgePromiseName ("recvfd"));
	assert (!IsKnownPledgePromiseName (""));
	assert (!IsKnownPledgePromiseName ("stdio "));
	assert (!IsKnownPledgePromiseName ("STDIO"));
	assert (!IsKnownPledgePromiseName ("execve"));
	assert (!IsKnownPledgePromiseName ("exec"));
	assert (!IsKnownPledgePromiseName ("error"));
	assert (IsForbiddenPledgePromiseName ("exec"));
	assert (IsForbiddenPledgePromiseName ("error"));
	assert (!IsForbiddenPledgePromiseName ("stdio"));

	// Every role, with and without unveil, must produce only reviewable
	// tokens: known promise names and absolute non-root rules. The pair
	// loop is exhaustive so a new role or flag cannot silently emit an
	// untested promise.
	for (const auto role : roles)
	{
		for (int unveiled = 0; unveiled < 2; ++unveiled)
		{
			OpenBSDPolicyConfig config = BaseConfig ();
			config.useUnveil = unveiled != 0;
			config.dataDir = "/var/i2pd";
			config.certsDir = "/var/i2pd/certificates";
			config.logPath = "/var/i2pd/i2pd.log";
			config.preopenedLog = role == OpenBSDWorkerRole::Log;
			config.extraReadPaths = { "/etc/ssl" };
			config.extraWritePaths = { "/var/i2pd/torrents" };
			auto policy = BuildOpenBSDPolicy (role, config);
			if (role == OpenBSDWorkerRole::Storage && !config.useUnveil)
			{
				assert (!policy);
				continue;
			}
			assert (policy.has_value ());
			ExpectReviewablePolicy (*policy);
			assert (HasPromiseText (policy->pledge, "stdio"));
			assert (!HasPromiseText (policy->pledge, "recvfd"));
			assert (!HasPromiseText (policy->pledge, "sendfd"));
		}
	}

	// An all-slash path is the filesystem root, not a delegated root: the
	// builder refuses it instead of unveiling every tree to the role.
	auto rootConfig = BaseConfig ();
	rootConfig.useUnveil = true;
	rootConfig.dataDir = "/";
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());
	rootConfig.dataDir = "///";
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());
	for (const auto * alias : { "/.", "/var/..", "/var/../tmp", "/var/./i2pd", "/var//i2pd", "/var/i2pd/" })
	{
		rootConfig.dataDir = alias;
		assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig));
	}
	rootConfig.dataDir = "/var/i2pd";
	rootConfig.certsDir = "/";
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());
	rootConfig.certsDir = "/var/i2pd/certificates";
	rootConfig.extraReadPaths = { "/" };
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());
	rootConfig.extraReadPaths.clear ();
	rootConfig.extraWritePaths = { "//" };
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());
	rootConfig.extraWritePaths.clear ();
	assert (BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, rootConfig).has_value ());

	// Repeated storage rules for the same path union permissions instead
	// of allowing a later read-only rule to replace a broader one.
	{
		OpenBSDPolicyConfig overlapping = BaseConfig ();
		overlapping.useUnveil = true;
		overlapping.dataDir = "/var/i2pd/store";
		overlapping.certsDir = "/var/i2pd/store";
		overlapping.extraReadPaths = { "/var/i2pd/store", "/etc/ssl" };
		overlapping.extraWritePaths = { "/var/i2pd/store" };
		auto merged = BuildOpenBSDPolicy (OpenBSDWorkerRole::Storage, overlapping);
		assert (merged.has_value ());
		assert (merged->unveil.size () == 2);
		assert (merged->unveil[0].path == "/var/i2pd/store");
		assert (merged->unveil[0].permissions.find ('r') != std::string::npos);
		assert (merged->unveil[0].permissions.find ('w') != std::string::npos);
		assert (merged->unveil[0].permissions.find ('c') != std::string::npos);
		assert (merged->unveil[1].path == "/etc/ssl");
		assert (merged->unveil[1].permissions == "r");
	}

	// A log worker that owns its file has no process-creation or external
	// network power. Its inherited channel is covered by stdio and no
	// descriptor passing survives the pledge.
	OpenBSDPolicyConfig logConfig;
	logConfig.useUnveil = true;
	logConfig.logToSyslog = true;
	auto syslogPolicy = BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig);
	assert (syslogPolicy.has_value ());
	assert (!syslogPolicy->HasExternalNetwork ());
	assert (!syslogPolicy->HasPersistentWrite ());
	assert (!syslogPolicy->HasProcessCreation ());
	assert (!syslogPolicy->HasLocalIpc ());
	assert (syslogPolicy->pledge == "stdio");
	assert (!HasPromiseText (syslogPolicy->pledge, "recvfd"));
	assert (!HasPromiseText (syslogPolicy->pledge, "sendfd"));
	assert (syslogPolicy->unveil.empty ());
	logConfig.preopenedLog = true;
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig));

	logConfig = { };
	logConfig.useUnveil = true;
	logConfig.logPath = "/var/i2pd/i2pd.log";
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig));
	logConfig.preopenedLog = true;
	auto fdPolicy = BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig);
	assert (fdPolicy.has_value ());
	assert (!fdPolicy->HasPersistentWrite ());
	assert (!fdPolicy->HasLocalIpc ());
	assert (fdPolicy->pledge == "stdio");
	assert (!HasPromiseText (fdPolicy->pledge, "recvfd"));
	assert (!HasPromiseText (fdPolicy->pledge, "sendfd"));
	assert (fdPolicy->unveil.empty ());
	// Match LogWorker's formatting after pledge. Use a named zone so
	// reading the system localtime file alone cannot satisfy the probe.
	ExpectCleanExit ([&] () -> int
	{
		if (!ApplyOpenBSDPolicy (*fdPolicy)) return 2;
		if (setenv ("TZ", "America/New_York", 1) != 0) return 3;
		tzset ();
		const std::time_t epoch = 0;
		std::tm local { };
		char stamp[32] { };
		if (!localtime_r (&epoch, &local)) return 4;
		if (!std::strftime (stamp, sizeof (stamp), "%Y-%m-%d %H:%M:%S", &local)) return 5;
		return std::string_view (stamp) == "1969-12-31 19:00:00" ? 0 : 6;
	});

	// The worker's stdio is pinned to /dev/null, so the former foreground
	// stdout policy is refused instead of silently discarding records.
	logConfig = { };
	logConfig.useUnveil = true;
	assert (!BuildOpenBSDPolicy (OpenBSDWorkerRole::Log, logConfig).has_value ());

	// The supervisor no longer unveils or executes an image; the broker
	// is refused above, so there is no executable-path input to validate.
}

void TestPledgeWindows ()
{
	// The execpromises argument is pinned to null, and no policy may name
	// exec: a pre-created worker installs its own unveil+pledge after
	// fork/exec.
	static_assert (OPENBSD_PLEDGE_EXECPROMISES == nullptr, "pledge(2) must never be called with execpromises");
	assert (!IsPledgePromiseSubset ("recvfd", "stdio proc"));
	assert (IsPledgePromiseSubset ("stdio proc", "stdio proc"));

	for (unsigned mask = 0; mask < 16; ++mask)
	{
		OpenBSDPledgeWindow window;
		window.unveil = (mask & 1) != 0;
		window.upnp = (mask & 2) != 0;
		window.reapChildren = (mask & 4) != 0;
		window.descriptorReception = (mask & 8) != 0;
		const auto startup = BuildOpenBSDPledgePromises (OpenBSDPledgePhase::Startup, window);
		const auto runtime = BuildOpenBSDPledgePromises (OpenBSDPledgePhase::Runtime, window);
		// A promise can only be dropped: the runtime set is always a subset.
		assert (IsPledgePromiseSubset (runtime, startup));
		// No window may regain process execution, recoverable policy
		// violations, identity changes or descriptor sending.
		for (const auto & text : { startup, runtime })
		{
			assert (!HasPromiseText (text, "exec"));
			assert (!HasPromiseText (text, "error"));
			assert (!HasPromiseText (text, "id"));
			assert (!HasPromiseText (text, "sendfd"));
		}
		assert (!HasPromiseText (runtime, "unveil"));
		if (window.reapChildren)
		{
			assert (HasPromiseText (runtime, "proc"));
			assert (HasPromiseText (startup, "proc"));
		}
		else
		{
			assert (!HasPromiseText (runtime, "proc"));
			assert (!HasPromiseText (startup, "proc"));
		}
		if (window.descriptorReception)
		{
			assert (HasPromiseText (runtime, "recvfd"));
			assert (HasPromiseText (startup, "recvfd"));
		}
		else
		{
			assert (!HasPromiseText (runtime, "recvfd"));
			assert (!HasPromiseText (startup, "recvfd"));
		}
		if (window.unveil)
			assert (HasPromiseText (startup, "unveil"));
		else
			assert (!HasPromiseText (startup, "unveil"));
		assert (HasPromiseText (startup, window.upnp ? "mcast" : "stdio"));
		if (window.upnp) assert (HasPromiseText (runtime, "mcast"));
	}

	// The daemon's exact windows: the first set adds unveil, the runtime
	// keeps recvfd for the supervised storage handoff and proc only
	// for the log supervisor. Neither contains exec, error or id.
	OpenBSDPledgeWindow startup;
	startup.unveil = true;
	startup.descriptorReception = true;
	startup.reapChildren = true;
	const auto startupPromises = BuildOpenBSDPledgePromises (OpenBSDPledgePhase::Startup, startup);
	assert (HasPromiseText (startupPromises, "recvfd"));
	assert (HasPromiseText (startupPromises, "proc"));
	assert (HasPromiseText (startupPromises, "unveil"));
	assert (!HasPromiseText (startupPromises, "exec"));
	assert (!HasPromiseText (startupPromises, "error"));
	assert (!HasPromiseText (startupPromises, "id"));
	OpenBSDPledgeWindow runtime;
	runtime.descriptorReception = true;
	runtime.reapChildren = true;
	const auto runtimePromises = BuildOpenBSDPledgePromises (OpenBSDPledgePhase::Runtime, runtime);
	assert (HasPromiseText (runtimePromises, "recvfd"));
	assert (HasPromiseText (runtimePromises, "proc"));
	assert (!HasPromiseText (runtimePromises, "exec"));
	assert (!HasPromiseText (runtimePromises, "error"));
	assert (IsPledgePromiseSubset (runtimePromises, startupPromises));
}

std::string WriteTempPolicy (const std::string & content)
{
	char name[] = "/tmp/openi2pd-pledge-XXXXXX";
	const int fd = mkstemp (name);
	assert (fd >= 0);
	size_t written = 0;
	while (written < content.size ())
	{
		const ssize_t count = write (fd, content.data () + written, content.size () - written);
		if (count <= 0) break;
		written += static_cast<size_t> (count);
	}
	assert (written == content.size ());
	close (fd);
	return name;
}

std::vector<std::string_view> Views (const std::vector<std::string> & values)
{
	std::vector<std::string_view> views;
	views.reserve (values.size ());
	for (const auto & value : values) views.emplace_back (value);
	return views;
}

void TestPledgeFileParser ()
{
	OpenBSDPledgeWindow runtimeWindow;
	runtimeWindow.reapChildren = true;
	runtimeWindow.descriptorReception = true;
	const auto runtimeBase = OpenBSDPledgePromiseList (OpenBSDPledgePhase::Runtime, runtimeWindow);
	const auto runtimeAllowed = Views (runtimeBase);
	OpenBSDPledgeWindow startupWindow;
	startupWindow.unveil = true;
	startupWindow.descriptorReception = true;
	const auto startupBase = OpenBSDPledgePromiseList (OpenBSDPledgePhase::Startup, startupWindow);
	const auto startupAllowed = Views (startupBase);

	auto check = [] (const std::string & content, std::span<const std::string_view> allowed, OpenBSDPledgePhase phase)
	{
		const auto path = WriteTempPolicy (content);
		auto result = ParseOpenBSDPledgeFile (path, allowed, phase);
		unlink (path.c_str ());
		return result;
	};

	// Selecting from the base set is accepted; duplicates collapse.
	auto selectedResult = check ("stdio\nrecvfd\n", runtimeAllowed, OpenBSDPledgePhase::Runtime);
	assert (selectedResult.has_value ());
	assert (selectedResult->size () == 2);
	assert ((*selectedResult)[0] == "stdio" && (*selectedResult)[1] == "recvfd");
	auto duplicated = check ("stdio\nstdio stdio\n", runtimeAllowed, OpenBSDPledgePhase::Runtime);
	assert (duplicated.has_value () && duplicated->size () == 1);

	// Comments, blank lines, empty selections, unknown names and oversized
	// tokens are refused so a malformed file can never be read as a
	// silently different policy.
	assert (!check ("# stdio\n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("\n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("  \n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("", startupAllowed, OpenBSDPledgePhase::Startup).has_value ());
	assert (!check ("stdio # trailing\n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("frobnicate\n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check (std::string (40, 'x') + "\n", runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	// A single line above the 64 KiB file bound is refused without
	// materialising it first: the reader is bounded, not post-checked.
	assert (!check (std::string (64 * 1024 + 1, 'x'), runtimeAllowed, OpenBSDPledgePhase::Runtime).has_value ());

	// `proc` is selectable only when the configured runtime base already
	// contains it for child reaping; without an owned child it is not part
	// of the base and is refused.
	assert (HasPromiseText (BuildOpenBSDPledgePromises (OpenBSDPledgePhase::Runtime, runtimeWindow), "proc"));
	auto procOnly = check ("proc\n", runtimeAllowed, OpenBSDPledgePhase::Runtime);
	assert (procOnly.has_value () && procOnly->size () == 1 && (*procOnly)[0] == "proc");
	OpenBSDPledgeWindow noReapWindow;
	noReapWindow.descriptorReception = true;
	const auto noReapBase = OpenBSDPledgePromiseList (OpenBSDPledgePhase::Runtime, noReapWindow);
	const auto noReapAllowed = Views (noReapBase);
	assert (!check ("proc\n", noReapAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	// Identity, execution, recoverable-error and privileged promises remain
	// forbidden even when they are not in the base, and runtime identity /
	// privilege tokens stay rejected even if a caller supplies a wider
	// allowed list.
	assert (!check ("exec\n", startupAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("error\n", startupAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("id\n", startupAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("chown\n", startupAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	assert (!check ("settime\n", startupAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	const std::vector<std::string_view> wideAllowed { "stdio", "exec", "error", "id", "chown", "settime" };
	for (const char * forbidden : { "exec", "error", "id", "chown", "settime" })
	{
		const std::string line = std::string (forbidden) + "\n";
		assert (!check (line, wideAllowed, OpenBSDPledgePhase::Runtime).has_value ());
	}

	// A true runtime subset must retain the required floor: the core
	// stdio/filesystem promises plus descriptor reception, reaping and
	// UPnP multicast configured in the window.
	const auto required = OpenBSDRequiredRuntimePromises (runtimeWindow);
	for (const char * promise : { "stdio", "rpath", "wpath", "cpath", "fattr", "recvfd", "proc" })
		assert (std::find (required.begin (), required.end (), promise) != required.end ());
	assert (ValidateOpenBSDRuntimePromises (runtimeBase, runtimeWindow).has_value ());
	auto missingProc = runtimeBase;
	missingProc.erase (std::find (missingProc.begin (), missingProc.end (), "proc"));
	assert (!ValidateOpenBSDRuntimePromises (missingProc, runtimeWindow).has_value ());
	auto missingStdio = runtimeBase;
	missingStdio.erase (std::find (missingStdio.begin (), missingStdio.end (), "stdio"));
	assert (!ValidateOpenBSDRuntimePromises (missingStdio, runtimeWindow).has_value ());
	std::vector<std::string> emptySelection;
	assert (!ValidateOpenBSDRuntimePromises (emptySelection, runtimeWindow).has_value ());
	OpenBSDPledgeWindow upnpWindow = runtimeWindow;
	upnpWindow.upnp = true;
	const auto upnpRequired = OpenBSDRequiredRuntimePromises (upnpWindow);
	assert (std::find (upnpRequired.begin (), upnpRequired.end (), "mcast") != upnpRequired.end ());
	auto missingMulticast = OpenBSDPledgePromiseList (OpenBSDPledgePhase::Runtime, upnpWindow);
	missingMulticast.erase (std::find (missingMulticast.begin (), missingMulticast.end (), "mcast"));
	assert (!ValidateOpenBSDRuntimePromises (missingMulticast, upnpWindow).has_value ());

	// A startup file may not add anything outside the startup base set,
	// and may never add exec or error.
	assert (!check ("mcast\n", startupAllowed, OpenBSDPledgePhase::Startup).has_value ());
	assert (!check ("exec\n", startupAllowed, OpenBSDPledgePhase::Startup).has_value ());
	assert (!check ("error\n", startupAllowed, OpenBSDPledgePhase::Startup).has_value ());
	auto startupSelected = check ("unveil\n", startupAllowed, OpenBSDPledgePhase::Startup);
	assert (startupSelected.has_value () && startupSelected->size () == 1);

	// A missing file is an error, not an empty policy.
	auto missing
		= ParseOpenBSDPledgeFile ("/var/empty/openi2pd-pledge-missing", startupAllowed, OpenBSDPledgePhase::Startup);
	assert (!missing.has_value ());
}

void TestPreopenedSocketValidation ()
{
	const int datagram = socket (AF_INET, SOCK_DGRAM, 0);
	assert (datagram >= 0);
	assert (fcntl (datagram, F_SETFD, FD_CLOEXEC) == 0);
	assert (ValidatePreopenedSocket (datagram, SOCK_DGRAM, false).has_value ());
	assert (!ValidatePreopenedSocket (datagram, SOCK_STREAM, false).has_value ());
	close (datagram);

	const int stream = socket (AF_INET, SOCK_STREAM, 0);
	assert (stream >= 0);
	assert (fcntl (stream, F_SETFD, FD_CLOEXEC) == 0);
	assert (!ValidatePreopenedSocket (stream, SOCK_STREAM, true).has_value ());
	struct sockaddr_in address { };
	address.sin_len = sizeof (address);
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
	address.sin_port = 0;
	assert (bind (stream, reinterpret_cast<struct sockaddr *> (&address), sizeof (address)) == 0);
	assert (listen (stream, 1) == 0);
	assert (ValidatePreopenedSocket (stream, SOCK_STREAM, true).has_value ());
	close (stream);
}

void TestPreopenedDescriptorValidation ()
{
	auto directory = OpenPreopenedDirectory ("/tmp");
	assert (directory.has_value ());
	assert (ValidatePreopenedDescriptor (*directory, true).has_value ());
	assert (!ValidatePreopenedDescriptor (*directory, false).has_value ());
	close (*directory);

	assert (!ValidatePreopenedDescriptor (-1, false).has_value ());

	char name[] = "/tmp/openi2pd-privsep-XXXXXX";
	const int fd = mkstemp (name);
	assert (fd >= 0);
	// The inherited descriptor contract requires close-on-exec before the
	// descriptor can be accepted as a capability.
	assert (fcntl (fd, F_SETFD, 0) == 0);
	assert (!ValidatePreopenedDescriptor (fd, false).has_value ());
	assert (fcntl (fd, F_SETFD, FD_CLOEXEC) == 0);
	assert (ValidatePreopenedDescriptor (fd, false).has_value ());
	assert (!ValidatePreopenedDescriptor (fd, true).has_value ());
	close (fd);
	unlink (name);

	const int datagram = socket (AF_INET, SOCK_DGRAM, 0);
	assert (datagram >= 0);
	assert (fcntl (datagram, F_SETFD, 0) == 0);
	assert (!ValidatePreopenedSocket (datagram, SOCK_DGRAM, false).has_value ());
	assert (fcntl (datagram, F_SETFD, FD_CLOEXEC) == 0);
	assert (ValidatePreopenedSocket (datagram, SOCK_DGRAM, false).has_value ());
	close (datagram);

#ifdef O_PATH
	// A path-only descriptor can stat but cannot serve file I/O.
	const int pathOnly = open ("/tmp", O_PATH | O_DIRECTORY | O_CLOEXEC);
	assert (pathOnly >= 0);
	assert (!ValidatePreopenedDescriptor (pathOnly, true).has_value ());
	close (pathOnly);
#endif
}

void TestStorageRootPathIdentity ()
{
	char pattern[] = "/tmp/openi2pd-root-identity-XXXXXX";
	char * created = mkdtemp (pattern);
	assert (created);
	const std::string directory (created);
	const std::string link = directory + "-link";
	const std::string moved = directory + "-moved";
	const int fd = open (directory.c_str (), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	assert (fd >= 0);
	assert (VerifyOpenBSDStorageRootPath (fd, directory).has_value ());
#ifdef O_PATH
	// O_PATH carries no read authority and must not become a storage root.
	const int pathOnly = open (directory.c_str (), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	assert (pathOnly >= 0);
	assert (!VerifyOpenBSDStorageRootPath (pathOnly, directory).has_value ());
	close (pathOnly);
#endif
	// The path must be a concrete absolute path below the root, not a
	// relative spelling, the filesystem root or a trailing-slash alias.
	assert (!VerifyOpenBSDStorageRootPath (fd, "/").has_value ());
	assert (!VerifyOpenBSDStorageRootPath (fd, "relative").has_value ());
	assert (!VerifyOpenBSDStorageRootPath (fd, directory + "/").has_value ());
	assert (!VerifyOpenBSDStorageRootPath (fd, directory + "/."));
	assert (!VerifyOpenBSDStorageRootPath (fd, directory + std::string ("\0extra", 6)));
	assert (!OpenPreopenedDirectory ("/"));
	assert (!OpenPreopenedDirectory (directory + "/.."));
	// A permission downgrade on the same inode is still refused.
	assert (chmod (directory.c_str (), 0777) == 0);
	assert (!VerifyOpenBSDStorageRootPath (fd, directory).has_value ());
	assert (chmod (directory.c_str (), 0700) == 0);
	assert (VerifyOpenBSDStorageRootPath (fd, directory).has_value ());
	// A final symlink cannot substitute for the verified directory.
	assert (symlink (directory.c_str (), link.c_str ()) == 0);
	assert (!VerifyOpenBSDStorageRootPath (fd, link).has_value ());
	// A symlink in an ancestor must also fail when the leaf is genuine.
	const auto child = directory + "/child";
	assert (mkdir (child.c_str (), 0700) == 0);
	const auto childFd = OpenPreopenedDirectory (child);
	assert (childFd && VerifyOpenBSDStorageRootPath (*childFd, child));
	assert (!VerifyOpenBSDStorageRootPath (*childFd, link + "/child"));
	assert (!OpenPreopenedDirectory (link + "/child"));
	close (*childFd);
	assert (rmdir (child.c_str ()) == 0);
	assert (unlink (link.c_str ()) == 0);
	// Replacing the pathname with a different directory breaks identity.
	assert (rename (directory.c_str (), moved.c_str ()) == 0);
	assert (mkdir (directory.c_str (), 0700) == 0);
	assert (!VerifyOpenBSDStorageRootPath (fd, directory).has_value ());
	assert (rmdir (directory.c_str ()) == 0);
	assert (rename (moved.c_str (), directory.c_str ()) == 0);
	assert (VerifyOpenBSDStorageRootPath (fd, directory).has_value ());
	close (fd);
	assert (rmdir (directory.c_str ()) == 0);
}

void TestStorageCannotUseExternalNetwork ()
{
	ExpectPledgeViolation (OpenBSDWorkerRole::Storage,
		[]
		{
			const int fd = socket (AF_INET, SOCK_STREAM, 0);
			if (fd >= 0) close (fd);
		});
}

void TestLogCannotUseExternalNetwork ()
{
	ExpectPledgeViolation (OpenBSDWorkerRole::Log,
		[]
		{
			const int fd = socket (AF_INET, SOCK_STREAM, 0);
			if (fd >= 0) close (fd);
		});
}

void TestRoleCannotUseExternalNetwork (OpenBSDWorkerRole role)
{
	ExpectPledgeViolation (role,
		[]
		{
			const int fd = socket (AF_INET, SOCK_DGRAM, 0);
			if (fd >= 0) close (fd);
		});
}

void TestStorageCannotFork ()
{
	ExpectPledgeViolation (OpenBSDWorkerRole::Storage, [] { (void)fork (); });
}

void TestNetworkCannotWritePersistentFile ()
{
	char pattern[] = "/tmp/openi2pd-privsep-network-write-XXXXXX";
	const int original = mkstemp (pattern);
	assert (original >= 0);
	close (original);
	ExpectPledgeViolation (OpenBSDWorkerRole::Network,
		[&]
		{
			const int fd = open (pattern, O_WRONLY | O_NOFOLLOW);
			if (fd >= 0) close (fd);
		});
	assert (unlink (pattern) == 0);
}

/*
 * The supervisor holds only stdio/proc. With no exec promise,
 * attempting to execute any image is a pledge violation and aborts
 * the process.
 */
void TestSupervisorCannotExec ()
{
	ExpectPledgeViolation (OpenBSDWorkerRole::Supervisor,
		[]
		{
			char * const argv[] = { const_cast<char *> ("/bin/sh"), nullptr };
			char * const env[] = { nullptr };
			execve ("/bin/sh", argv, env);
		});
}
/*
 * The supervisor pledge has no unveil promise: re-opening unveil
 * aborts.
 */
void TestSupervisorCannotReopenUnveil ()
{
	ExpectPledgeViolation (OpenBSDWorkerRole::Supervisor, [] { (void)unveil ("/etc", "r"); });
}

/* After the explicit lock, a second unveil call is EPERM. */
void TestUnveilLockIsFinal ()
{
	// A malformed later rule must fail before an earlier rule can
	// irreversibly narrow this child. Widening /tmp would then fail.
	ExpectCleanExit ([] () -> int
	{
		OpenBSDPolicy malformed;
		malformed.role = OpenBSDWorkerRole::Storage;
		malformed.unveil = { { "/tmp", "r" } };
		malformed.pledge = "   ";
		if (ApplyOpenBSDPolicy (malformed)) return 3;
		malformed.pledge = "stdio rpath wpath cpath";
		malformed.unveil = { { "/tmp", "r" }, { "/etc", "x" } };
		if (ApplyOpenBSDPolicy (malformed)) return 4;
		malformed.unveil.back ().permissions = std::string ("r\0w", 3);
		if (ApplyOpenBSDPolicy (malformed)) return 5;
		malformed.unveil.pop_back ();
		malformed.usePledge = false;
		if (ApplyOpenBSDPolicy (malformed)) return 6;
		malformed.usePledge = true;
		malformed.useUnveil = false;
		if (ApplyOpenBSDPolicy (malformed)) return 7;
		malformed.useUnveil = true;
		for (const auto * extra : { "unix", "inet", "recvfd", "sendfd", "proc", "exec", "error", "unveil" })
		{
			malformed.pledge = std::string ("stdio rpath wpath cpath ") + extra;
			if (ApplyOpenBSDPolicy (malformed)) return 8;
		}
		malformed.role = OpenBSDWorkerRole::Log;
		malformed.pledge = "stdio unix";
		if (ApplyOpenBSDPolicy (malformed)) return 9;
		malformed.unveil.clear ();
		malformed.pledge = "stdio unix sendfd";
		if (ApplyOpenBSDPolicy (malformed)) return 10;
		// Every candidate above was rejected before the kernel lock/pledge;
		// unveil is still callable in this deliberately unapplied child.
		return unveil ("/tmp", "rwc") == 0 ? 0 : 11;
	});

	// Exercise the kernel lock independently. No worker role may
	// retain the unveil promise just to make a probe recoverable.
	ExpectCleanExit (
		[] () -> int
		{
			if (unveil ("/tmp", "r") != 0 || unveil (nullptr, nullptr) != 0) return 2;
			if (unveil ("/etc", "r") == 0) return 3;
			if (errno != EPERM) return 4;
			return 0;
		});
	// The log worker's own policy has no unveil promise at all, which is
	// the stronger form of the same guarantee: it cannot widen its rules
	// after ApplyOpenBSDPolicy returned, because any unveil call is a
	// violation.
	ExpectPledgeViolation (OpenBSDWorkerRole::Log, [] { (void)unveil ("/etc", "r"); });
}

/* The in-process spawn gate is per-process and cannot be cleared. */
void TestProcessCreationGate ()
{
	assert (!IsProcessCreationForbidden ());
	ForbidProcessCreation ();
	assert (IsProcessCreationForbidden ());
}

/* Hand-assembled policies are re-validated before any kernel change. */
void TestPolicyValidationRejects()
{
	ExpectCleanExit (
		[] () -> int
		{
			OpenBSDPolicy policy;
			policy.role = OpenBSDWorkerRole::Supervisor;
			policy.usePledge = true;
			policy.useUnveil = true;
			policy.pledge = "stdio proc";
			if (ApplyOpenBSDPolicy (policy)) return 2;
			policy.useUnveil = false;
			policy.pledge = "stdio proc unix sendfd";
			if (ApplyOpenBSDPolicy (policy)) return 3;

			policy.role = OpenBSDWorkerRole::Crypto;
			policy.pledge = "stdio unix sendfd";
			if (ApplyOpenBSDPolicy (policy)) return 4;
			policy.pledge = "stdio unix";
			if (ApplyOpenBSDPolicy (policy)) return 5;
			policy.pledge = "stdio";
			policy.useUnveil = true;
			policy.unveil = { { "/etc", "r" } };
			if (ApplyOpenBSDPolicy (policy)) return 6;

			policy.role = OpenBSDWorkerRole::Admin;
			policy.useUnveil = false;
			policy.unveil.clear ();
			policy.pledge = "stdio unix sendfd";
			if (ApplyOpenBSDPolicy (policy)) return 7;
			policy.pledge = "stdio unix recvfd";
			if (ApplyOpenBSDPolicy (policy)) return 8;
			policy.pledge = "stdio exec";
			if (ApplyOpenBSDPolicy (policy)) return 9;
			return 0;
		});
}
}

int main (int argc, char * argv[])
{
	(void)argc;
	(void)argv;
	TestPolicySeparation ();
	TestPledgeWindows ();
	TestPledgeFileParser ();
	TestPreopenedDescriptorValidation ();
	TestStorageRootPathIdentity ();
	TestPreopenedSocketValidation ();
	TestStorageCannotUseExternalNetwork ();
	TestStorageCannotFork ();
	TestLogCannotUseExternalNetwork ();
	TestRoleCannotUseExternalNetwork (OpenBSDWorkerRole::Crypto);
	TestRoleCannotUseExternalNetwork (OpenBSDWorkerRole::Admin);
	TestNetworkCannotWritePersistentFile ();
	TestSupervisorCannotExec ();
	TestSupervisorCannotReopenUnveil ();
	TestUnveilLockIsFinal ();
	TestProcessCreationGate ();
	TestPolicyValidationRejects ();
	for (const auto role : { OpenBSDWorkerRole::Supervisor, OpenBSDWorkerRole::Log, OpenBSDWorkerRole::Storage,
			 OpenBSDWorkerRole::Network, OpenBSDWorkerRole::Crypto, OpenBSDWorkerRole::Admin })
		ExpectRoleChannelIO (role);
	return 0;
}
#endif

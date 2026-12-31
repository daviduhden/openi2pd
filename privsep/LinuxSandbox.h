/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: LinuxSandbox.
 *
 * Declares the Linux worker policy classes and the Landlock, seccomp,
 * network-namespace, capability and cgroup-v2 helpers used to confine
 * workers. Profiles separate network, persistent-write, read-path,
 * socket-creation and namespace requirements; probing only reports
 * kernel support.
 *
 */

#ifndef I2PD_PRIVSEP_LINUX_SANDBOX_H__
#define I2PD_PRIVSEP_LINUX_SANDBOX_H__

#include <cstdint>
#include <string>
#include <vector>

#include "Expected.h"

namespace i2p::privsep
{
/*
 * Coarse process classes for the Linux worker sandbox. These are policy
 * classes, not a claim that every backend has already been split out of
 * the router core.
 */
enum class WorkerClass : uint8_t
{
	Log,
	Storage,
	Network,
	Crypto,
	Admin,
	Supervisor,
	FileLog
};

struct LinuxSandboxProfile
{
	bool allowNetwork = false;
	bool allowPersistentWrites = false;
	/*
	 * Restrict regular-file/directory reads to delegated writable
	 * roots and readablePaths. A missing Landlock build header fails
	 * the sandbox unconditionally; an unavailable kernel ABI fails
	 * closed here even when requireLandlock is false. */
	bool restrictFilesystemReads = false;
	/* Deny every new socket/socketpair, including AF_UNIX. */
	bool denySocketCreation = false;
	/* Only AF_UNIX may be created for IPC and local syslog. */
	bool denyInetSockets = false;
	/*
	 * Request a new empty network namespace. Failure is only fatal when
	 * requireNetworkNamespace is true; seccomp/Landlock remain the
	 * fallback.
	 */
	bool isolateNetworkNamespace = false;
	bool requireNetworkNamespace = false;
	bool requireLandlock = true;
	// Directories/files for which persistent writes are allowed. Empty
	// means no persistent write access. The paths must be absolute and
	// pre-resolved before the sandbox is applied.
	std::vector<std::string> writablePaths;
	// Read-only files/directories allowed when
	// restrictFilesystemReads is enabled. Paths must be
	// absolute and pre-resolved before the sandbox is
	// applied; a missing required path fails the sandbox.
	// Directories grant READ_FILE and READ_DIR; files
	// grant READ_FILE only. Execute, write and refer
	// rights are never granted.
	std::vector<std::string> readablePaths;
};

/*
 * Declared policy of one Linux worker class: the capabilities a role is
 * allowed to retain. It is the contract, not the enforcement; the
 * backend policy for a given platform must never grant more than this
 * profile, and the profile never implies that the role already runs in
 * its own process.
 * Log, Storage, direct SSU2 and direct NTCP2 Network workers exist.
 * The Crypto profile confines RouterInfo signing and the reseed
 * verifier. Admin is a policy only. The log supervisor uses
 * `ApplyLinuxSupervisorSandbox` so it can still launch replacements.
 * FileLog tightens the Log bootstrap profile after opening the sink.
 * Neither it nor a verifier may resize files using ftruncate or
 * fallocate. A file sink also cannot clear O_APPEND with F_SETFL.
 * Storage can still resize a delegated torrent descriptor. Final
 * storage, log and verifier filters deny metadata changes through
 * the chmod, chown, utime and extended attribute calls they cover.
 */
LinuxSandboxProfile GetLinuxSandboxProfile (WorkerClass workerClass);
#if defined(__linux__)
/// After binding UDP sockets, allow only datagram and IPC I/O,
/// memory management, time, signal return and process exit.
bool SealDatagramWorker ();
/// Permit only stream relays, outbound TCP and descriptor metadata
/// after listener setup.
bool SealStreamWorker ();
#endif
/*
 * Install the profile's Landlock domain and seccomp filter.
 *
 * `writablePaths` and `readablePaths` must be absolute and resolved
 * before this call. With read confinement enabled, empty path lists
 * deny new regular-file opens for reading and writing. Previously
 * opened descriptors can still be used. Read confinement fails closed when
 * Landlock is unavailable. A mechanism that the profile marks as
 * required (Landlock by default) fails closed when the kernel cannot
 * provide it, so a caller never silently continues with fewer
 * restrictions. This must run before the first untrusted frame is
 * parsed, and a delegated root the policy must include has to be
 * resolved first.
 * Both phases reject inconsistent profiles before changing process
 * state. Storage requires socket denial and read confinement. A role
 * without external networking must select a socket filter. A role with
 * external networking still receives the common side-channel/process
 * denial filter before its final transport allowlist is sealed. The
 * socket filter tracks each installed restriction bit and socket scope
 * independently on the worker thread; a later profile can only add
 * restrictions, and re-requesting an already-covered profile is a
 * no-op. On Landlock ABI 6
 * and newer, worker domains scope signals to the worker domain;
 * socket-denied and network roles also scope abstract UNIX sockets (the
 * local-socket log role keeps abstract syslog available).
 */
i2p::expected<void, std::string> ApplyLinuxSandbox (const LinuxSandboxProfile & profile);
// The log supervisor and its descendants may only create AF_UNIX
// sockets. It retains fork, exec and pidfd operations for replacements.
// The daemon spawns network workers independently. No filesystem
// confinement is claimed for this supervisor.
i2p::expected<void, std::string> ApplyLinuxSupervisorSandbox ();

/*
 * First capability stage in the forked child, **while it is still
 * privileged**: clear the ambient set, drop every bounding-set bit and
 * verify both with prctl read-back. The effective/permitted sets are
 * deliberately kept so the following `setgroups`/`setgid`/`setuid`
 * calls still have CAP_SETGID/CAP_SETUID. An unprivileged spawner cannot
 * clear its inherited bounding set; that is accepted only while
 * no-new-privileges is already set, which prevents new privilege gains.
 */
i2p::expected<void, std::string> PrepareCapabilitiesBeforeCredentialDrop ();
/*
 * Second capability stage, after `setuid`: zero the
 * effective/permitted/ inheritable sets, verify them with capget and
 * verify the ambient set is empty. Running this before the credential
 * drop would make setgid/setuid fail; running it only after the drop
 * (the old behaviour) left file capabilities in place.
 */
i2p::expected<void, std::string> ClearCapabilitiesAfterCredentialDrop ();

/*
 * Apply the part of a worker policy that needs no configuration and
 * must be in force before the first untrusted frame is parsed:
 * no-new-privs, an empty capability set and the role's
 * socket-creation/Internet seccomp filter. Landlock (which needs the
 * delegated writable/readable paths) is applied later and must take
 * effect before requests are served. File logging adds a second filter
 * to prohibit all new sockets once the sink is known.
 */
i2p::expected<void, std::string> ApplyLinuxIpcLockdown (const LinuxSandboxProfile & profile);
/*
 * Assert the post-exec preconditions before a worker serves a frame:
 * `PR_GET_NO_NEW_PRIVS == 1`, an empty effective/permitted/inheritable
 * capability set, an empty ambient set and, for a root process, an empty
 * capability bounding set (Linux only). A non-root process may retain
 * inherited bounding bits because dropping them requires CAP_SETPCAP;
 * no-new-privileges is the compensating invariant and is verified.
 */
i2p::expected<void, std::string> VerifyWorkerPrivileges ();

/*
 * Optional cgroup v2 limits. The path must name a delegated cgroup
 * directory (not an arbitrary filesystem path); traversal rejects
 * symlinks in every component and requires a cgroup2 filesystem mount.
 * Requested controls are opened before any limit is written, so a
 * missing controller or denied delegation fails closed without an
 * open/controller-delegation partial limit update. Each control value
 * is written as one complete write (no partial continuation). Writes
 * then run in memory.max, pids.max, cgroup.procs order; a failure after
 * an earlier limit was written leaves that limit applied, so a caller
 * must terminate the worker and use a fresh delegated cgroup instead of
 * retrying. The function writes only the known cgroup control files,
 * with O_NOFOLLOW/O_CLOEXEC, and can move the current process into the
 * cgroup after setting limits.
 *
 * A cgroup is not a substitute for Landlock/seccomp: it is a resource
 * boundary, not a pathname/network capability.
 */
struct LinuxCgroupV2Limits
{
	std::string path;
	uint64_t memoryMax = 0; // 0 leaves memory.max untouched
	uint32_t pidsMax = 0; // 0 leaves pids.max untouched
	bool moveSelf = true;
};

i2p::expected<void, std::string> ApplyLinuxCgroupV2Limits (const LinuxCgroupV2Limits & limits);

/*
 * Evaluation result for diagnostics and tests. It never enables a
 * capability; it only reports which mechanisms the running kernel can
 * enforce. A false field here is not a policy decision either: the
 * caller's profile still marks a mechanism as required or optional, and
 * a required one that is reported unavailable makes the sandbox
 * installation fail closed.
 */
struct LinuxIsolationSupport
{
	long landlockAbi = 0;
	bool filesystem = false;
	bool tcpNetwork = false;
	bool udpNetwork = false;
	// Landlock ABI 6 scopes signals and abstract UNIX sockets to the domain.
	bool scopedIpc = false;
	bool seccompFilter = false;
	bool capabilities = false;
	bool userNamespaces = false;
	bool networkNamespaces = false;
	bool cgroupV2 = false;
	// Root cgroup.controllers lists the controller; delegation to a child
	// cgroup still depends on subtree_control and file ownership.
	bool cgroupV2Memory = false;
	bool cgroupV2Pids = false;
};

LinuxIsolationSupport ProbeLinuxIsolation ();
}

#endif

/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: OpenBSDSandbox.
 *
 * Declares the OpenBSD role-based policy model: per-role pledge
 * promises, explicit unveil rules, the router core's own
 * startup/runtime pledge windows, the validated `openbsd.pledge_file`
 * subset parser and its required-promise floor. Builders reject
 * malformed paths and never add implicit broad rules.
 */

#ifndef I2PD_PRIVSEP_OPENBSD_SANDBOX_H__
#define I2PD_PRIVSEP_OPENBSD_SANDBOX_H__

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Expected.h"

namespace i2p::privsep
{
/*
 * Worker roles for the OpenBSD native sandbox. These are capability
 * classes, not a claim that every backend has already been moved out of
 * the router core. The policy builder is deliberately independent of
 * the IPC message codec so a worker can apply the policy before
 * entering its service loop.
 * Log, Storage and Supervisor match processes that exist today (the
 * log worker, the data/router/torrent storage workers and the log
 * supervisor). ReseedVerifier is a real worker but installs its own
 * stdio-only pledge directly rather than using a builder row here.
 * StorageBroker is retained as a disabled role identifier: it cannot be
 * built because spawning a worker after its own sandbox would require
 * the forbidden pledge(2) "exec" promise. Network, Crypto and Admin
 * are policy-builder-only: no process claims those roles yet, so a
 * reviewable policy row is not a backend.
 */
enum class OpenBSDWorkerRole : uint8_t
{
	Supervisor = 0,
	Log,
	Storage,
	Network,
	Crypto,
	Admin,
	/*
	 * Disabled torrent-storage broker role identifier.
	 *
	 * The former on-demand broker forked and exec'ed a storage worker
	 * after applying its own sandbox, which required the pledge(2)
	 * "exec" promise. This project forbids that promise, so the builder
	 * refuses the role. Isolated torrent storage uses pre-created
	 * workers and rejects requests without a matching reservation.
	 */
	StorageBroker
};

struct OpenBSDUnveilRule
{
	std::string path;
	std::string permissions;
};

struct OpenBSDPolicyConfig
{
	bool useUnveil = true;
	bool usePledge = true;
	// Storage requires the inherited channel, an unveiled root and
	// pledge. No new UNIX connections or descriptor reception.
	bool preopenedStorageIpc = false;

	/* Absolute data/certificate roots used by the storage policy. */
	std::string dataDir;
	std::string certsDir;

	/*
	 * The worker uses sendsyslog(2) or an already validated append
	 * descriptor. Both path and descriptor configuration must set
	 * preopenedLog after opening the file and before applying pledge.
	 * Worker stdio is pinned to /dev/null.
	 */
	std::string logPath;
	bool logToSyslog = false;
	bool preopenedLog = false;

	/* Network worker may request mcast only for explicit UPnP support. */
	bool upnp = false;
	/* Future transport worker receives sockets over SCM_RIGHTS. */
	bool socketHandoff = false;
	/* Worker needs route/interface data for MTU/address probing. */
	bool routeInfo = false;
	/*
	 * Proxy-less deployments may disable DNS; default preserves current
	 * policy. */
	bool dnsLookup = true;

	/*
	 * Extra paths are explicit configuration, never an implicit current
	 * directory rule. They are used only for the storage policy.
	 */
	std::vector<std::string> extraReadPaths;
	std::vector<std::string> extraWritePaths;
};

struct OpenBSDPolicy
{
	OpenBSDWorkerRole role = OpenBSDWorkerRole::Admin;
	bool useUnveil = true;
	bool usePledge = true;
	std::string pledge;
	std::vector<OpenBSDUnveilRule> unveil;

	/* True for inet/dns/mcast/route-style network promises. */
	bool HasExternalNetwork () const;
	/* True for wpath/cpath/fattr. */
	bool HasPersistentWrite () const;
	/* True when the policy carries proc. No policy carries exec. */
	bool HasProcessCreation () const;
	/*
	 * Local UNIX-socket IPC only; this is not external network
	 * capability. */
	bool HasLocalIpc () const;
};

const char * OpenBSDWorkerRoleName (OpenBSDWorkerRole role);

/*
 * True when @a name is a pledge(2) promise of a supported OpenBSD
 * release.
 *
 * The promise table is the authority for every generated policy and for
 * an operator `openbsd.pledge_file`. An unknown token is not a harmless
 * extra: pledge(2) answers EINVAL, so the caller aborts startup without
 * either promise, and a worker would reach its service loop with no
 * kernel policy at all. Builders and CI review code therefore check the
 * generated text (which is a plain space-separated list) against this
 * predicate instead of assuming the hand-written names are valid.
 */
bool IsKnownPledgePromiseName (std::string_view name);

/*
 * True for promises this project never permits in a policy.
 *
 * "exec" would let a restricted process start a new image; every worker
 * is created before its first pledge. "error" would turn a policy
 * violation into a recoverable errno and hide an incompatible
 * operation. Builders, the pledge-file parser and the applier all
 * refuse these names before pledge(2) can see them.
 */
bool IsForbiddenPledgePromiseName (std::string_view name);

/*
 * Build a least-privilege policy for a role.
 *
 * The caller supplies only paths it actually owns. `BuildOpenBSDPolicy`
 * requires absolute paths below the filesystem root with no empty
 * components, dot components or embedded NUL. Only read, write and
 * create permissions can appear on worker rules.
 */
i2p::expected<OpenBSDPolicy, std::string> BuildOpenBSDPolicy (
	OpenBSDWorkerRole role, const OpenBSDPolicyConfig & config);

/*
 * Apply unveil rules, lock the unveil list and then install pledge.
 *
 * pledge(2) is always called with a null execpromises argument, pinned
 * by `OPENBSD_PLEDGE_EXECPROMISES`. No policy grants "exec", so a
 * pledged process cannot reach an exec'ed image at all; a pre-created
 * worker installs its own unveil rules and pledge after fork/exec and
 * before it serves a frame.
 * The role's promise ceiling and complete rule list are checked before
 * the first unveil(2) call, even for a hand-assembled policy. Every
 * worker must pledge. Only storage can name paths and it must use unveil.
 * @return An error when any rule or the pledge itself fails, and on a
 *         non-OpenBSD build. A caller must abort the worker; continuing
 *         would mean serving frames with no sandbox at all.
 */
i2p::expected<void, std::string> ApplyOpenBSDPolicy (const OpenBSDPolicy & policy);

/*
 * Pin, not a configuration knob: the execpromises argument of every
 * pledge(2) call in this component. It is always null, and no policy
 * may name "exec", so a new image can never inherit a validated-looking
 * promise set from this process.
 */
inline constexpr const char * OPENBSD_PLEDGE_EXECPROMISES = nullptr;

/* Startup or runtime phase of the router core's own pledge. */
enum class OpenBSDPledgePhase : uint8_t
{
	/*
	 * First pledge, installed after every worker has been created and
	 * before unveil rules are added. It is the widest set the core ever
	 * holds and can only be reduced afterwards. It never carries exec or
	 * id: spawn helpers run while the core is still unpledged.
	 */
	Startup,
	/* After the unveil list is locked; drops unveil and any extra. */
	Runtime
};

/*
 * Which optional promises a pledge window needs. The router core is not
 * a worker: these flags describe the daemon's own startup/runtime
 * requirements.
 */
struct OpenBSDPledgeWindow
{
	/* The core installs unveil rules here during startup. */
	bool unveil = false;
	/* Multicast discovery is enabled for UPnP (both windows). */
	bool upnp = false;
	/*
	 * The core reaps/signals an owned supervisor. No window carries exec;
	 * every worker is created before this flag is used. */
	bool reapChildren = false;
	/* The core receives worker channels/roots by descriptor (recvfd). */
	bool descriptorReception = false;
};

/*
 * The fixed promise list for one phase, in canonical order.
 *
 * Pledge can only remove promises. The daemon uses
 * `IsPledgePromiseSubset` to reject a configuration that would add
 * a promise during the transition to the runtime list.
 */
std::vector<std::string> OpenBSDPledgePromiseList (OpenBSDPledgePhase phase, const OpenBSDPledgeWindow & window);
/*
 * Join `OpenBSDPledgePromiseList` into the space-separated pledge
 * argument. */
std::string BuildOpenBSDPledgePromises (OpenBSDPledgePhase phase, const OpenBSDPledgeWindow & window);

/* True when every promise in `subset` is present in `superset`. */
bool IsPledgePromiseSubset (std::string_view subset, std::string_view superset);

/*
 * Minimum promises the router core requires in the runtime window.
 *
 * An operator `openbsd.pledge_file` may narrow the runtime base set,
 * but it may not remove a promise needed by the selected configuration:
 * `stdio` and the core file/attribute promises are always required,
 * and descriptor reception, child reaping and UPnP multicast are
 * required when their window flags are set. A selection omitting one of
 * them fails startup with a bounded diagnostic instead of aborting later
 * with a pledge violation.
 */
std::vector<std::string> OpenBSDRequiredRuntimePromises (const OpenBSDPledgeWindow & window);

/*
 * Validate a runtime selection against `OpenBSDRequiredRuntimePromises`.
 *
 * Rejects an empty selection and any missing required promise. The
 * caller still validates each token against the runtime base set via
 * ParseOpenBSDPledgeFile() before applying the selection.
 */
i2p::expected<void, std::string> ValidateOpenBSDRuntimePromises (
	std::span<const std::string> selected, const OpenBSDPledgeWindow & window);

/*
 * Parse and validate an operator `openbsd.pledge_file`.
 *
 * Rules, all of them deliberately fail-closed:
 *  - the file is bounded (64 KiB) and so is every token;
 *  - only space/tab-separated promise names are accepted;
 *  - comments and blank lines are rejected, so a commented-out promise
 *    can never look active;
 *  - an empty selection is rejected: a policy file must name at least
 *    one promise;
 *  - unknown names are rejected;
 *  - a token that is not already in @a allowedPromises is rejected: a
 *    policy file may select from the validated base set, never widen it;
 *  - the runtime phase additionally rejects identity and privilege
 *    promises (`exec`, `error`, `id`, ...). `proc` is accepted only
 *    when it is already present in @a allowedPromises, which means the
 *    configured runtime window owns a supervisor or reseed verifier
 *    that must be reaped; selecting it there is still validated by
 *    ValidateOpenBSDRuntimePromises on the caller side;
 *  - duplicates are ignored.
 *
 * The returned list contains the accepted tokens without duplicates in
 * file order. Errors are bounded, non-secret diagnostics suitable for a
 * startup message.
 */
i2p::expected<std::vector<std::string>, std::string> ParseOpenBSDPledgeFile (
	const std::string & path, std::span<const std::string_view> allowedPromises, OpenBSDPledgePhase phase);

/*
 * Walk an absolute directory path below the filesystem root. Each
 * component is opened as a directory without following symlinks. The
 * descriptor is close-on-exec and belongs to the caller. The
 * worker still applies the storage policy; this helper only makes the
 * pre-opened object explicit.
 */
i2p::expected<int, std::string> OpenPreopenedDirectory (std::string_view path);

/*
 * Verify that @a path resolves without symlinks or dot components
 * to the same owned, non-group/world-writable directory as
 * @a directoryFd. Storage workers call this before installing an unveil
 * rule for a pre-opened root so a replaced pathname cannot widen the
 * policy. Errors are fixed bounded diagnostics and never contain the
 * path or other sensitive operands.
 */
i2p::expected<void, std::string> VerifyOpenBSDStorageRootPath (int directoryFd, std::string_view path);

/*
 * Validate a descriptor received through SCM_RIGHTS before it is used.
 * It must be close-on-exec and either a regular file or a directory.
 */
i2p::expected<void, std::string> ValidatePreopenedDescriptor (int fd, bool directory);

/*
 * Validate a socket received through SCM_RIGHTS before it is used by a
 * network/transport worker: close-on-exec, expected SOCK_* type and,
 * for a listening stream socket, SO_ACCEPTCONN.
 */
i2p::expected<void, std::string> ValidatePreopenedSocket (int fd, int expectedType, bool requireListening);

/*
 * Compile-time/runtime policy checks used by diagnostics and CI. They
 * inspect the policy text and never weaken or apply a policy
 * themselves.
 */
bool OpenBSDPolicyAllowsExternalNetwork (const OpenBSDPolicy & policy);
bool OpenBSDPolicyAllowsPersistentWrite (const OpenBSDPolicy & policy);
}

#endif

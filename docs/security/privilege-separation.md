<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: privilege separation.

Documents project documentation.

-->

# Privilege separation architecture

## Current state (implemented in this tree)

The router can delegate selected logging, storage, transport, signing
and reseed operations. **The core still holds keys, opens network
sockets and writes persistent data.** Check [process capabilities](process-capabilities.md)
before choosing a role and [worker prerequisites](../administration/README.md#check-worker-prerequisites)
before restarting a service. Current policy changes require manual validation on the target platform.

On Linux and OpenBSD, the daemon can launch a log supervisor before starting the
logger and transport threads. The supervisor launches the same
executable in log-worker mode. Anonymous `AF_UNIX/SOCK_SEQPACKET`
channels carry typed configuration, readiness checks and records.
For this supervised path the worker opens the file or uses syslog.
Each sender has five seconds for its configuration exchange, including
the readiness probe. The supervisor and worker also bound the initial
configuration wait. Early probes cannot extend that wait. File operations
and process launch can take additional time.
The core counts drops and bounds its queue to 8192 records of up to
8192 text bytes each. A failed sink never triggers a direct file
open by the logger.

- On OpenBSD the supervisor configures one active and one reserve
  worker before pledging `stdio proc`. Both workers have already
  installed their own policies. The supervisor can promote the
  reserve once. A dead supervisor cannot be replaced under the
  runtime sandbox. The operator must restart the service. Inherited
  connected channels need only `stdio` (addressless sendmsg/recvmsg);
  only Network grants `unix` for new socket creation, `recvfd` is opt-in
  for explicit handoff, and no role grants `sendfd`. The optional imsg
  adapter enables fd passing and is documented separately; production
  channels remain `SOCK_SEQPACKET`.
- On Linux the log supervisor applies no-new-privileges, drops
  capabilities and uses seccomp to restrict new sockets to
  `AF_UNIX`. It retains fork, exec, pidfd operations and its account's
  filesystem access. It can replace a dead log worker with exponential
  backoff from 250 ms to 30 s, up to eight consecutive attempts and a
  reset after 60 s of stable service. A separate daemon monitor can
  replace a failed supervisor. The daemon starts storage and transport
  workers independently.
- A Linux log worker denies new processes before accepting its
  configuration. It requires Landlock before handling records. File
  logging uses existing append descriptors and denies new sockets,
  descriptor resizing and `F_SETFL` without `O_APPEND`. Both file and
  syslog policies deny `fchmod` after setup. Syslog retains local
  socket creation. The only configured
  read exception is the optional system time zone at `/etc/localtime`.
  The Admin profile also restricts filesystem reads and denies new sockets;
  it keeps no filesystem authority.
- On Windows, `WindowsIpc` implements a message-mode local Named Pipe with a
  protected DACL, `PIPE_REJECT_REMOTE_CLIENTS`, peer PID/session/integrity and
  token SID checks, and an impersonated container-SID check where a role uses
  an AppContainer. `AcceptBound` reads one bounded role/nonce `WorkerHello`
  before impersonating the client, then validates the identity and hello
  before binding the role; `WindowsChannel` enforces the shared registry.
  Workers spawn suspended with only the three NUL standard handles allowlisted,
  reconnect by pipe name, repin stdio to NUL (read-only output fallback for
  low-integrity workers), and use a mandatory Job Object plus mitigation
  attributes. `WindowsIsolation.cpp` selects per-role AppContainer or
  restricted-token policy and rejects a role combining Internet capability
  with a write root; no weaker-token fallback is allowed.
  `WindowsWorkerSupervisor` has serialized lifecycle/channel snapshots and
  restart bounds, and opt-in Windows log and fixed-router-storage workers are
  wired. Policy-only Network/Crypto/Admin roles refuse before profile, pipe
  or process creation; accepted pipes require matching AppContainer LPAC
  status and reject SID-lookup failures; path grants refuse reparse points.
  Network/artifact backends and runtime AppContainer/LPAC, ACL and
  service-account validation remain pending.

## Optional desktop applications

Mail and IRC are standalone clients that do not link router archives or
the worker supervisor. On Unix they use the local console socket; on Windows
they use the protected named-pipe endpoint with bounded concurrent clients
and the shared private-storage backend. OTR remains optional and process-
local to `i2pd-irc`; libotr/libgcrypt are never linked into the router, TUI,
mail or Android JNI. On Windows the current GPGME OpenPGP binding runs inside
the standalone mail process (pending a reviewed separate helper), which is a
documented process-isolation difference. ReactOS inherits fail-closed
Windows capability checks; FreeDOS has no native process/ACL isolation and
remains experimental or blocked as described in the
[compatibility matrix](../platforms/compatibility.md).

## Experimental Unix ports

The [development builds](../development/README.md#experimental-unix-ports)
have different boundaries. On FreeBSD the daemon can delegate fixed
router files and data artifacts to two separate workers. They inherit
directory descriptors and enter Capsicum before receiving configuration.
The [process table](process-capabilities.md#experimental-unix-storage)
describes their remaining authority. The parent still controls the entire
data directory and networking. NetBSD and macOS have local terminal
authentication but no enabled isolation profile for daemon workers.
An unsupported isolation request prevents startup. The supplied service
templates leave the request in the administrator's configuration.

## Target architecture

```
supervisor
 ├── network worker      sockets only (none: wpath/cpath)
 ├── storage worker      filesystem only (none: inet/dns)
 ├── router core         network/computation/IPC only (none: wpath/cpath)
 ├── crypto worker       key use only (none: inet/wpath)
 ├── log worker          log file/syslog only (none: inet/dns)
 └── admin IPC/TUI       separate client; bounded reads + typed admin operations
```

The target invariants are:

1. Network-capable process cannot modify persistent files.
2. Persistence-capable process cannot open Internet sockets.
3. Supervisor never combines network and persistent-write capabilities.
4. Router core has no direct persistent writes (`wpath`/`cpath`); its target
   capability row retains `ExternalNetwork`, `FilesystemRead`, `Signal` and
   `Ipc`.
5. Per-worker identity and minimum OS permissions.
6. No unnecessary inherited descriptors.
7. IPC grants no additional capability implicitly.
8. Administrative operations cannot bypass the policy.
9. Worker failure does not automatically compromise peers.
10. No silent fallback to the monolithic model on OpenBSD.

## Capability matrix — current tree

| Component | Network | Persistent write | Long-term keys | Untrusted input | Status |
|---|---|---|---|---|---|
| `i2pd` core | Yes | Yes | Yes | Yes (packets/I2NP) | **Monolithic; target refactor pending** |
| Log worker | No Internet sockets | Open append descriptors or syslog | No | Structured log records | Optional. File and syslog policy tests pending. |
| Log supervisor | Local IPC | Linux retains account permissions. OpenBSD has no path promises. | Linux filesystem access may include keys | Worker lifecycle and log records | Separate Unix process. See the platform-specific restart limits above. |
| TUI client | Local socket or pipe | Local preferences | No delegated keys | IPC responses | Separate administrative client. |
| TUI server thread | Shares core | Shares core | Shares core | Local IPC | Runs in the daemon. |
| Router storage worker | No | Four fixed router files | Handles key files | Typed fixed-name requests | Optional `privsep.routerstorage`. |
| Data storage worker | No | Delegated artifacts | Handles private inputs | Typed resource requests | Optional `privsep.artifacts`. |
| Torrent storage worker | No | Delegated payload/state root | No | Typed payload/metadata requests | **Implemented / static; opt-in `isolatedstorage`** |
| Network worker | Direct UDP/TCP relay | None | No | Bounded datagram batches/stream relays | **Partially implemented / static** on Linux with `privsep.network`/`privsep.ntcp2`. Other sockets and transports remain in the core. |
| Crypto worker | — | — | Signing/verification worker | Typed RouterInfo/control/signature transcripts | **Optional Linux roles implemented statically (`privsep.routersigner`, `privsep.reseedverifier`); core still owns most keys** |

This is an **intermediate** stage, not the target architecture. The monolithic
core still performs general network I/O and most persistence, and it holds
long-term keys. Logging, opt-in router/data persistence, opt-in torrent payload
storage, Linux direct SSU2/NTCP2 relays, pre-provisioned router signing and
signed-reseed verification are split into separate roles; opt-in Windows log
and fixed-router-storage workers are wired statically. The core still combines
network access with persistent writes, so it does not satisfy the target
invariant and does not protect against a core compromise.

## Why not split everything at once

I2P session state, tunnel cryptography, netDb persistence and the event loop are
tightly coupled to the current in-process singletons. Splitting a state machine
between processes without defining ownership and event ordering risks nonce
reuse, lost retransmissions and inconsistent tunnel state. The staged migration
therefore starts with a component whose contract is simple and whose isolation
is independently testable: logging.

## Implemented components

- `privsep/Protocol.h` — versioned, length-prefixed message format, bounded
  fields, and the single `MessageSpec` registry for type direction, receiving
  roles, payload ceilings and descriptor policy.
- `privsep/Channel.{h,cpp}` — `AF_UNIX/SOCK_SEQPACKET`, `SOCK_CLOEXEC`,
  explicit spawner-set `PeerExpectation`, `Transport`/`Endpoint` enforcement
  modes, bounded deadline reads/writes and descriptor policy checks.
- `privsep/Worker.{h,cpp}` — fork/exec, async-signal-safe child setup,
  descriptor closing, eager pidfd on Linux, single-path reaping, bounded
  shutdown with SIGTERM/SIGKILL escalation.
- `privsep/LogWorker.{h,cpp}` — isolated writer, configure-once policy,
  OpenBSD policy from `OpenBSDSandbox`, Linux no-new-privs, sink reattach for
  restarts.
- `privsep/OpenBSDSandbox.{h,cpp}` — per-role pledge/unveil policy builder and
  pre-opened descriptor validation.
- `privsep/OpenBSDImsg.{h,cpp}` — OpenBSD `imsg` adapter over the versioned
  frame; adopted channels use `Endpoint` enforcement, validate the outer
  envelope on malformed payloads, and retain bounded deadlines/descriptor
  checks; it has a manual OpenBSD test lane but is not yet the production log
  transport.
- `privsep/RunWorker.{h,cpp}` — worker entrypoint with explicit channel fd
  argument, spawn-bound 25-byte hello validation on fd 5, socket-fd validation
  and euid-0 refusal.
- `privsep/DataStorage.*`, `RouterStorage.*`, `TorrentStorage.*`, `Network.*`,
  `RouterSigner.*`, `ReseedVerifier.*`, `Supervisor.*`, `WindowsIsolation.*`
  and `WindowsSupervisor.*` — typed role workers and platform supervisors;
  see [process capabilities](process-capabilities.md) for their limits.
- `daemon/i2pd.cpp` — internal `--privsep-worker` role dispatch before daemon
  init.
- `daemon/Daemon.cpp` — spawns/configure/stops the supervisor and opt-in
  workers and owns the shutdown-aware bounded restart monitor (joined before
  the sink is released).
- `libi2pd/Log.*` — external sink path (no local file write).

## Configuration

```ini
# Global Unix destination. Check command-line overrides first.
log = syslog

[privsep]
enabled = true
log = true
```

`privsep.enabled` is **off by default**. The first example assumes an
unprivileged Unix service. The packaged systemd command line explicitly
selects stdout. Follow the [override instructions](../service-management.md#systemd)
before enabling isolated logging. The second example shows an OpenBSD
service with additional storage roles.

```ini
log = syslog

[privsep]
enabled = true
log = true
# Delegate the netDb RouterInfo cache, peer profiles and destination private
# keys to the data-storage worker. Requires enabled = true. With this on, those
# runtime artifacts are written only by the worker; an installed-writer
# failure never falls back to a core filesystem write.
artifacts = true
# Delegate the four fixed router files (router.keys, router.info, NTCP2/SSU2
# keys) to the router-storage worker.
routerstorage = true
# Unprivileged account/group for every worker. Resolved once before the
# startup sandbox; workers drop in the forked child before execve and verify
# the identity from a 25-byte hello record. A root daemon with isolation
# enabled must set user; uid 0 is always rejected.
user = _i2pd
group = _i2pd
```

Start the daemon with an `argv[0]` containing `/` (service units use an
absolute path), because the worker executable is frozen from
`argv[0]`/`realpath` and never resolved through `$PATH` or `/proc`. The
`privsep.user`/`privsep.group` drop applies to forked workers only; the core
keeps its own identity and is not chrooted or dropped.

`privsep.user` is resolved with bounded `getpwnam_r`/`getgrnam_r` lookups and is
never retained as a name after resolution. If it is set, the delegated storage
root must be owned by that uid (not by a root core), because the worker checks
the root against its own post-drop identity. Supplementary groups are cleared
in the child when the core is root; an unprivileged core cannot clear them, so
such a deployment must start without supplementary groups.

`privsep.artifacts` routes selected operations through the
[data-storage worker](process-capabilities.md#data-storage-worker-implemented-opt-in).
This includes garlic tags and fixed address-book files. The core
still has filesystem permissions and receives sensitive input bytes
for some operations. The worker's API limits the requests it accepts.
Protect the whole delegated directory against other local processes.

## OpenBSD supervised start

The OpenBSD core creates every worker while it is still unpledged, then
installs a first pledge with `unveil` and drops it at runtime. No phase
contains `exec`, `error` or `id`; the supervisor pledges `stdio proc` and
promotes a pre-created reserve log worker without executing. Current core
startup and runtime windows both select `recvfd`. The runtime set is
rebuilt from the same table and startup aborts if it exceeds the startup set.
The [`proc` promise](https://man.openbsd.org/pledge.2) allows `fork` as
well as child management. The daemon's launch helpers enforce a separate
process-local gate once worker provisioning ends.
No `execpromises` is ever passed, and no worker relies on pledge or unveil
state surviving `execve`: each image installs its own policy before serving
frames. The on-demand torrent-storage broker is disabled because it required
`exec`. Isolated torrent storage claims a preconfigured reservation
and fails if no matching worker is available.

Descriptors are fixed: 3 channel, 4 inherited storage root (only for
`*-inherited` roles), 5 one-shot hello, 0/1/2 `/dev/null`, >=6 closed. A role
without a root closes fd 4; a terminal, rc.d log pipe or activation socket is
never writable. The supervisor pledges `stdio proc` and owns only
pre-created workers; no policy names `exec` or `error`. A worker accepts a
channel peer with its own uid or, when unprivileged, uid 0 (the delegating
root core); the channel is always an anonymous `socketpair`.

## Service-manager implications

Native Linux service definitions run the router as the unprivileged `i2pd`
account and keep the data, runtime and local-socket paths available. That is a
useful process identity and access boundary, but it is **not** the
multiprocess architecture above and not a claim of full sandboxing.

- Logging and opt-in router/torrent/data storage are isolated, and optional
  Linux direct SSU2/NTCP2, signer and reseed-verifier roles exist statically.
  The core still performs most network I/O, persistence and key operations;
  full network/crypto separation remains pending, and the core still combines
  other sockets with writes.
- systemd hardening (`ProtectSystem`, `ReadWritePaths`, `NoNewPrivileges`,
  namespace restrictions) must remain compatible with local `AF_UNIX`
  sockets, the TUI/IPC endpoint and persistence. It does not replace worker
  separation, and a hardened unit must not be documented as full privilege
  separation.
- Do not set `PrivateNetwork=true` for a router that must reach I2P, and do not
  add filesystem restrictions that omit the configured data, runtime, log or
  socket paths. If a worker sandbox needs namespace creation, a blanket
  namespace restriction blocks it.
- The systemd unit is `Type=exec` without `sd_notify`; service start state is
  not a router-readiness signal.
- The TUI is an interactive client over the local socket. It is not a service
  and must not be granted broader privileges than the account that needs to
  read the socket.

See [Service management](../service-management.md) for the manager-specific
commands and the pending runtime checks. Service definitions do not enable
`privsep.enabled` and do not change the status of the worker migration.

## OpenBSD policy

After configuration, a file worker holds the validated primary
descriptor and, if enabled, a second descriptor for `.next`. Syslog
uses [`sendsyslog(2)`](https://man.openbsd.org/sendsyslog.2).
Both destinations use the same final policy.

```text
unveil(NULL, NULL)
pledge("stdio", NULL)
```

Foreground stdout workers are not supported: worker stdio is pinned to
`/dev/null`, so `privsep.log` requires a file or syslog sink and rejects an
empty/stdout selection at startup (and in the worker configuration boundary).

The supervisor installs its own policy after both workers acknowledge
their configuration.

```text
pledge("stdio proc", NULL)
```

Storage broker: disabled; the on-demand role would require the forbidden
`exec` promise. Isolated torrent storage uses pre-created reserved workers and
fails closed when no compatible reservation exists.

**Current integration limit:** `DaemonUnix::start()` creates every worker
while the core is unpledged, then installs a first pledge with `unveil` and
locks the unveil list before dropping to runtime. `proc` is present only while
`privsep.log` or `privsep.reseedverifier` is active, for bounded
reaping/signalling of the owned supervisor or verifier child; no phase
contains `exec`, `error` or `id`. The core does not exec a replacement
supervisor after the sandbox is installed. The supervisor promotes its
pre-created reserve; after that reserve is exhausted, logging is dropped
rather than reopening a weaker path.

The core omits the dedicated logfile and `/dev/log` rules when a
worker owns logging. A broader grant on the data directory can
still cover a log file placed inside it. Use a private, dedicated
directory and review the service account's actual permissions.

`privsep/OpenBSDSandbox.{h,cpp}` defines the per-role policy profiles.
Storage workers require an inherited channel and root. They verify the
directory, unveil its path and pledge `stdio rpath wpath cpath`. Protect
all parent directories because checking the descriptor and unveiling the
path are separate kernel calls. The policy applier checks the complete
rule list and each role's maximum promises before applying any rule.
The network, general crypto and admin rows remain policy definitions.
Production worker channels use `SOCK_SEQPACKET`. The manual OpenBSD job
includes regressions for the [separate imsg adapter](ipc-protocol.md).

## Capability invariant and data storage

- **Role identity** combines a one-shot launch record with channel
  checks. The child writes its record after the credential change.
  The nonce stays out of arguments, environment and logs. A local
  process controlling the same account remains inside the trust
  boundary. See [transport and credential checks](ipc-protocol.md#transport).
- **Capability matrix:** `privsep/Capabilities.h` declares every role's
  capabilities and the invariant that no target role may combine
  `ExternalNetwork` with `PersistentWrite`. `CORE_TARGET_CAPABILITIES` keeps
  `ExternalNetwork`, `FilesystemRead`, `Signal` and `Ipc` and drops
  `PersistentWrite`; the legacy row adds the write bit so the remaining gap
  (residual core persistence while the core still owns transport sockets) is
  explicit. The coarse `Log` row records `PersistentWrite` and `Ipc` only; its
  limited access to time-zone data sits outside this coarse model.
- **Data-storage worker (opt-in, `privsep.artifacts`):** owns the netDb
  RouterInfo cache, peer profiles and destination private keys under a
  validated root, with canonical names, 8 staging slots, atomic no-follow
  replace and 0600 key files; no network capability. The installed writer is
  the only write path; a failure never falls back to a local write and an
  unavailable worker fails closed. Some startup reads still use core access.
- **Recovery:** storage clients are generation-fenced, restart with
  250 ms→30 s backoff with at most 8 consecutive unstable failures. A matched
  operation reply after at least 60 s in the same configured generation
  restores the budget; waiting, configuration and backoff do not. Exhaustion
  requires an explicit owner restart. These behaviors still require manual validation on the target platform.
  Clients return `Busy` at
  request-id exhaustion and never replay an ambiguous write. `router.info` /
  fixed-file save failures retain the last buffer. The supervisor retains
  bounded status in its own process. OpenBSD has no post-pledge respawn, so a lost storage worker is
  terminal there until restart.
- **Log records** use UTF-8 sanitization and key-name redaction before
  IPC and again before output. Keep secrets out of log messages even
  when these filters are active.
  The sender releases the logging mutex before sending. Each file
  has a [64 MiB limit](../administration/README.md#rotate-a-unix-log).

## Remaining implementation stages

1. Move the remaining persistent operations out of the core and
   restrict its actual filesystem authority. Track bootstrap reads,
   directory enumeration and private key use separately.
2. Extend transport delegation beyond the opt-in Linux UDP and TCP
   workers. Preserve session ownership and keep long-term keys out
   of transport processes.
3. Define recovery for storage, networking and signing without adding
   process creation after the OpenBSD runtime pledge. Review the
   filesystem authority retained for Linux log restarts.
4. Validate the [OpenBSD lifecycle](openbsd-validation.md), Linux
   kernel restrictions, [Windows process policy](windows-worker-ipc.md)
   and [Android UID boundaries](process-capabilities.md#android)
   separately. Linux delegated cgroup v2 limits are opt-in only through the
   `OPENI2PD_PRIVSEP_CGROUP*` environment contract (no configuration key,
   automatic subgroups or `cgroup.kill` yet), with non-transactional
   failure semantics described in
   [process capabilities](process-capabilities.md#linux-kernel-floors-and-failure-modes).

See the [capability inventory](process-capabilities.md),
[IPC contract](ipc-protocol.md) and [threat model](threat-model.md).

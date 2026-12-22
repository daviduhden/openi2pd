<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: privilege separation.

Documents project documentation.

-->

# Privilege separation architecture

## Current state (implemented in this tree)

The first production-shaped separation is **logging**:

- The router process prepares the initial supervisor/log worker before
  `Log::Start()` and before transport/netDb threads. On OpenBSD every worker
  is created while the core is unpledged; the first pledge is installed
  afterwards and the runtime policy drops `unveil`. No policy contains
  `exec` or `error`.
- The worker is a separate process created with `fork()` + `execv()` of the
  same executable (`--privsep-worker log <fd>`), connected by an anonymous
  `AF_UNIX/SOCK_SEQPACKET` socketpair.
- The router never opens the configured log file. It sends structured records
  over IPC; the worker opens/writes the file or syslog.
- A separate supervisor process owns and restarts the log worker with a
  bounded monitor: 250 ms exponential backoff capped at 30 s, at most eight
  consecutive attempts, and a reset after 60 s of stable operation. Outside the
  OpenBSD runtime sandbox the core can replace a dead supervisor; under that
  sandbox it has no `exec` and does not. The supervisor owns the log child and
  forwards structured records. It is a real process boundary; network and
  crypto workers are not yet under it.
- If restart attempts are exhausted, the supervisor exits. The core keeps a
  bounded logger queue (8192 records, 8192 bytes per record) and counts drops;
  it never reopens the log file and never falls back to a weaker transport.
- Linux evidence from a live run: the core process had no `router.log`
  descriptor; the worker had the only write descriptor.
- On OpenBSD every worker (supervisor/log and router/data storage) is spawned
  while the core is unpledged; the first pledge is installed after all spawns
  and adds `unveil`, then the runtime policy drops it. The log supervisor owns
  one active and one reserve log worker created before its own `stdio proc`
  pledge and promotes the reserve without executing a new image. The
  on-demand torrent-storage broker is disabled because it required fork/exec
  after its sandbox; isolated torrent storage relies on pre-created reserved
  workers and fails closed when no compatible pre-provisioned worker exists. Neither the supervisor nor any worker has
  `exec`, `error`, `unix`, a pathname read/write promise or an unvalidated
  descriptor. Workers apply their own policy after `execve`; failure is fatal.
- On Linux the log worker applies the full `LinuxSandbox` role policy:
  no-new-privs, capability/bounding-set drop, Landlock write restriction to the
  configured log file and read restriction to that file plus optional
  `/etc/localtime` (router keys, configuration and data paths are denied),
  AF_INET/AF_INET6-deny seccomp filter and optional empty network namespace.
  The filesystem domain is installed before any log record is accepted and
  fails closed if Landlock is unavailable.
  The supervisor only applies `ApplyLinuxSupervisorSandbox` (no-new-privs and
  capability/bounding-set drop). Landlock, seccomp and network namespaces are
  inherited across `fork`+`exec` and can only become stricter, so installing
  the supervisor's write-deny or AF_INET-deny domain there would permanently
  break its storage/network children. Each exec'ed child installs its own role
  policy. Parent death is detected through EOF on the channel rather than
  `PR_SET_PDEATHSIG`.
- The worker descriptor is passed as `--privsep-worker log <fd>` and the worker
  verifies that the descriptor is an inherited socket with a matching peer UID.
  The post-fork child uses only async-signal-safe calls before `execv`.
- On Windows, `WindowsIpc` implements a message-mode local Named Pipe with a
  protected DACL, `PIPE_REJECT_REMOTE_CLIENTS`, peer PID/session and token SID
  checks, and an impersonated container-SID check where a role uses an
  AppContainer. `AcceptBound` consumes a role/nonce `WorkerHello` before
  binding the role; `WindowsChannel` enforces the shared registry. Workers
  spawn suspended with only the three NUL standard handles allowlisted,
  reconnect by pipe name, and use a mandatory Job Object plus mitigation
  attributes. `WindowsIsolation.cpp` selects per-role AppContainer or
  restricted-token policy and rejects a role combining Internet capability
  with a write root; no weaker-token fallback is allowed.
  `WindowsWorkerSupervisor` has serialized lifecycle/channel snapshots and
  restart bounds, and opt-in Windows log and fixed-router-storage workers are
  wired. Network/artifact backends and runtime AppContainer/LPAC, ACL and
  service-account validation remain pending.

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
| Log worker | No | Log file/syslog (reads that file and optional `/etc/localtime` only) | No | Structured log records | **Implemented / runtime tested on Linux** |
| Supervisor process | No | No | No | Worker lifecycle + log records | **Implemented / static; fork/restart tests pending** |
| TUI client | No (local socket) | No | No | IPC responses | Implemented |
| TUI server thread | No | No | No | Local IPC | In daemon process |
| Router storage worker | No | Four fixed router files | No | Typed fixed-name requests | **Implemented / static; optional `privsep.routerstorage`** |
| Torrent storage worker | No | Delegated payload/state root | No | Typed payload/metadata requests | **Implemented / static; opt-in `isolatedstorage`** |
| Network worker | Direct UDP/TCP relay | None | No | Bounded datagram batches/stream relays | **Partially implemented / static** on Linux with `privsep.network`/`privsep.ntcp2`. Other sockets and transports remain in the core. |
| Crypto worker | — | — | Signing/verification worker | Typed RouterInfo/control/signature transcripts | **Optional Linux roles implemented statically (`privsep.routersigner`, `privsep.reseedverifier`); core still owns most keys** |
| Supervisor | No | No | No | Worker exit status/channel state | **Separate process for the log worker; OpenBSD on-demand storage broker disabled (`exec` forbidden)** |

This is an **intermediate** stage, not the target architecture. The monolithic
core still performs general network I/O and most persistence, and it holds
long-term keys. Logging, opt-in router/data persistence, opt-in torrent payload
storage, Linux direct SSU2/NTCP2 relays, pre-provisioned router signing and
signed-reseed verification are split into separate roles; opt-in Windows log
and fixed-router-storage workers are wired statically. The core still combines
network access with persistent writes, so it does not satisfy the target
invariant and does not protect against a core compromise. See `TODO.md`
`PRIVSEP-005`, `PRIVSEP-006` and `PRIVSEP-007`.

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
  frame; it has a manual OpenBSD test lane but is not yet the production log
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
[privsep]
# Enable the isolated log worker (default: false while the remaining
# components are migrated).
enabled = true
log = true
```

`privsep.enabled` is intentionally **off by default** until network, crypto and
core separation are complete; enabling it is safe for the log component but
does not yet satisfy all ten invariants. Do not describe it as full privilege
separation.

```ini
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

`privsep.artifacts` removes the runtime artifact-write capability from the
socket-owning core for the netDb cache, peer profiles and destination keys.
Startup reads, garlic tags, address book, torrent state, bootstrap keys and
configuration are still core-written; the invariant is therefore not yet
global.

## OpenBSD supervised start (2026-10-26)

The OpenBSD core creates every worker while it is still unpledged, then
installs a first pledge with `unveil` and drops it at runtime. No phase
contains `exec`, `error` or `id`; the supervisor pledges `stdio proc` and
promotes a pre-created reserve log worker without executing. The first set
includes `recvfd` because pledge can only remove promises; the runtime set is
rebuilt from the same table and startup aborts if it is not a strict subset.
No `execpromises` is ever passed, and no worker relies on pledge or unveil
state surviving `execve`: each image installs its own policy before serving
frames. The on-demand torrent-storage broker is disabled because it required
`exec`; isolated torrent storage fails closed.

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

Log file worker (after config):

```text
unveil("/etc/localtime", "r")   # timestamp formatting only
unveil(logfile, "rwc")
unveil(NULL, NULL)
pledge("stdio unix rpath wpath cpath fattr", NULL)
```

Pre-opened log descriptor worker:

```text
unveil("/etc/localtime", "r")
unveil(NULL, NULL)
pledge("stdio unix rpath", NULL)   # no wpath/cpath/fattr
```

Syslog worker:

```text
unveil("/dev/log", "w")
unveil(NULL, NULL)
pledge("stdio unix", NULL)
```

Foreground stdout workers are not supported: worker stdio is pinned to
`/dev/null`, so `privsep.log` requires a file or syslog sink and rejects an
empty/stdout selection at startup (and in the worker configuration boundary).

Supervisor (active and reserve log workers configured before this policy):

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

The core policy remains broad because storage, network and crypto migration is
incomplete; this is still not full privilege separation. The parent no longer
unveils the logfile or `/dev/log` when the log worker owns the sink, so the core
does not retain the log write capability. Runtime errors after sandbox lock may
be available only through the structured sink/stderr.

`privsep/OpenBSDSandbox.{h,cpp}` defines the per-role policy profiles; storage,
network, crypto and admin backends are pending. `privsep/OpenBSDImsg.{h,cpp}`
is an OpenBSD `imsg` adapter for the versioned frame and descriptor passing,
tested in the manual OpenBSD job; production worker channels remain
`SOCK_SEQPACKET` until the backends are migrated.

## 2026-10-26 increment: capability invariant and data storage

- **Role identity:** a worker role is bound to its spawner by a CSPRNG nonce
  delivered on a pre-fork pipe (child fd 5, closed before the channel or
  sandbox). The record is never on `argv`, `environ`, a log or the protocol
  channel, so a same-UID process cannot adopt a role with its own socketpair.
  Descriptor contract: 3 = channel, 4 = inherited storage root (OpenBSD),
  5 = one-shot identity, ≥6 closed.
- **Capability matrix:** `privsep/Capabilities.h` declares every role's
  capabilities and the invariant that no target role may combine
  `ExternalNetwork` with `PersistentWrite`. `CORE_TARGET_CAPABILITIES` keeps
  `ExternalNetwork`, `FilesystemRead`, `Signal` and `Ipc` and drops
  `PersistentWrite`; the legacy row adds the write bit so the remaining gap
  (residual core persistence while the core still owns transport sockets) is
  explicit. The coarse `Log` row records `PersistentWrite` and `Ipc` only; its
  confined read of the configured log file and optional `/etc/localtime` is
  not represented by the `FilesystemRead` bit.
- **Data-storage worker (opt-in, `privsep.artifacts`):** owns the netDb
  RouterInfo cache, peer profiles and destination private keys under a
  validated root, with canonical names, 8 staging slots, atomic no-follow
  replace and 0600 key files; no network capability. The installed writer is
  the only write path; a failure never falls back to a local write and an
  unavailable worker fails closed. Startup reads remain direct.
- **Recovery:** storage clients are generation-fenced, restart with
  250 ms→30 s backoff with at most 8 consecutive unstable failures. A matched
  operation reply after at least 60 s in the same configured generation
  restores the budget; waiting, configuration and backoff do not. Exhaustion
  requires an explicit owner restart. These changes remain pending manual CI.
  Clients return `Busy` at
  request-id exhaustion and never replay an ambiguous write. `router.info` /
  fixed-file save failures retain the last buffer. The supervisor publishes a
  bounded status; OpenBSD has no post-pledge respawn, so a lost worker is
  terminal there until restart.
- **Log worker:** UTF-8/C1 sanitisation, key-name redaction, 64 MiB file-sink
  cap without rotation, and send outside the logging mutex.

## Remaining implementation stages

1. Storage worker with typed, allowlisted operations; migrate `FS`/netDb/profile
   writes; remove `wpath/cpath` from core. *(NetDb/profile/destination-key
   writes are delegated when `privsep.artifacts` is enabled; startup reads, garlic
   tags, address book, torrent state and bootstrap keys remain core-written.)*
2. Network worker owning transport sockets; core receives normalized session
   events; no private keys in the network process. *(Next phase: listener-only
   handoff, then connect handoff; the audit ranks the full transport worker
   last because it needs a signing oracle/netDb-over-IPC.)*
3. Dedicated supervisor process with pidfd/`waitpid`, restart policy and
   channel ownership. The log worker is under it. The OpenBSD on-demand
   torrent-storage broker is disabled because it required the forbidden `exec`
   promise; isolated OpenBSD torrent storage uses pre-created reserved workers
   with preconfigured channels. Router storage and network/crypto workers are
   not yet under a single supervisor, and core replacement on supervisor
   failure remains pending.
4. Crypto worker for long-term signatures/key agreement if measurements show
   viable latency; otherwise document the boundary.
5. Linux seccomp/Landlock is implemented for the log worker and policy-ready
   for storage/network; the supervisor uses capability-only bootstrap so
   children can apply their own domains. Backends and cgroup/namespace
   deployment remain pending. Windows Named Pipe/token/Job primitives are
   implemented and tested statically; AppContainer/LPAC, the worker backends
   and daemon integration remain pending. Android process constraints also
   remain pending.
6. Negative capability tests and OpenBSD dynamic validation.

See `docs/security/process-capabilities.md`,
`docs/security/ipc-protocol.md`, `docs/security/threat-model.md`.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: process capabilities.

Documents project documentation.

-->

# Process capabilities and OS policies

## Daemon data directory ownership

The daemon and the embedded router acquire the same exclusive lock on
the empty `i2pd.lock` file before initializing identities or cleaning up
session tags. POSIX reserves a close-on-exec descriptor
above the worker bootstrap slots. Windows opens the file without sharing.
The lock survives the startup transaction and protects the final write
drain. A private, trusted directory is required. An advisory lock cannot
constrain a process that ignores it or prevent pathname replacement by
another writer. Keep `tags` and `destinations` as real subdirectories.
Startup refuses redirected children. Stopping services keeps the lock.
An embedding host must serialize lifecycle calls, stop services and
finish `TerminateI2P` before reusing the directory. A failed drain
retains the lock for a retry. The checked C functions report refusal
with zero. Go callers can pass an argument slice to `InitI2P` and must
include the program name when supplying options. Only an explicit
`--conf` selects a file. Use the daemon for worker policies.
See [upgrade precautions](../user-guide/install.md).

## Deferred child ownership continuation

Implemented / static; Pending CI compilation / Pending CI tests. POSIX ChildProcess owners
reserve one of 64 process-local slots before fork. Running and unreaped owned
children retain the reservation; destructor/move/Disown transfer a positive
PID/pidfd into deferred retirement without allocation or further signalling.
The deferred scan only uses waitpid(WNOHANG); `-1` with `ECHILD` is not
treated as proof of reap unless a pidfd confirms exit, and wait authority lost
without pidfd is retained without further numeric signalling. Metadata is
closed only after confirmed reap/exit. New admission, lifecycle calls,
supervisor iterations and the daemon's existing one-second tick drain it.
Channel-only detached workers remain reaped by init and use no reservation.
No new pledge promise, process-creation capability, network or file authority
is granted. Cgroup v2/cgroup.kill and real D-state coverage remain pending.

## Current implementation

| Process | OpenBSD pledge/unveil | Linux | Windows |
|---|---|---|---|
| Router core | Existing broad policy (`stdio rpath wpath cpath fattr inet dns unix flock`, optional `mcast`; `/dev/log` `w` only when the core owns syslog). When `privsep.log` or `privsep.reseedverifier` is active, `proc` is retained for bounded reaping/signalling of that owned child (supervisor or verifier); `exec` is absent | No seccomp/Landlock; normal process. With `privsep.artifacts`, netDb/profile/destination-key, tag and address-book writes go to the data-storage worker; the core keeps its direct write capability for the read path and remaining artifacts | Normal process |
| Log worker | `OpenBSDSandbox` policy: direct file `unveil(/etc/localtime,r)` + `unveil(logfile,rwc)` + `pledge("stdio unix rpath wpath cpath fattr")`; pre-opened descriptor `pledge("stdio unix rpath")` with no log path rule; syslog `unveil(/dev/log,w)` + `pledge("stdio unix")`. Foreground/stdout is rejected because worker stdio is `/dev/null`; `privsep.log` requires file or syslog. The worker is spawned before the parent runtime sandbox | `LinuxSandbox`: no-new-privs and capability teardown happen in the spawn child before `execve`; Landlock restricts writes to the configured log file and reads to that file plus optional `/etc/localtime` (never keys, configuration or data paths) with no `EXECUTE` or parent-directory reuse; Landlock is required and fails closed if unavailable; seccomp AF_INET/AF_INET6 deny (AF_UNIX kept for syslog) is installed **before** the configuration frame and the filesystem domain is installed before any `LogRecord` is accepted | Low-privilege AppContainer (no `internetClient`) with an append-only log handle delegated after authenticated pipe binding. Pending runtime checks |
| Supervisor (on-demand storage broker disabled) | The supervisor is a separate process owning one active and one reserve log worker created before its `pledge("stdio proc")`: no `exec`, `error`, `unix`, path read/write, descriptor reception or network. It promotes the reserve without executing. The on-demand storage broker is disabled because it required `exec`; isolated torrent storage consumes preconfigured channels only | `ApplyLinuxSupervisorSandbox`: no-new-privs and capability/bounding-set drop only. It deliberately installs no Landlock/seccomp/netns domain because those are inherited and cannot be relaxed for exec'ed storage/network children; each child applies its full role policy | Named pipes and Job Objects for supervised log and fixed-file workers |
| Network worker | `OpenBSDSandbox` policy builder: `stdio unix inet`, optional `dns`/`recvfd`/`route` (+ `mcast` only with UPnP), no `wpath/cpath/fattr`; backend migration pending | Optional direct SSU2 datagrams and NTCP2 TCP relays under Landlock/seccomp allowlists (`privsep.network`, `privsep.ntcp2`). Other sockets and transports remain in the core | AppContainer with `internetClient` + `privateNetworkClientServer`, no delegated write root and no persistent-write ACL; backend not migrated |
| Storage workers | Router-storage reads and writes the four fixed router files (v7 read family on Unix); the data-storage worker owns `netDb/r*/routerInfo-<b64>.dat`, `peerProfiles/p*/profile-<b64>.txt`, `destinations/<b32>.<type>.dat` and the fixed `i2pcontrol.passwd` credential leaf. Both use `OpenBSDSandbox`: `stdio rpath wpath cpath` (plus `unix`/`recvfd` only for the non-preopened path), unveiling only the delegated root; no `inet/dns`; torrent storage uses one preconfigured channel per reservation | Same roles under `LinuxSandbox`: capabilities are emptied in the spawn child; seccomp denies `socket`/`socketpair` **and** `connect`/`bind`/`listen`/`accept*`/`sendto`/`execve*`/`fork`/`clone`, installed before the configure frame; Landlock limits reads and writes to the delegated root and denies `EXECUTE`; an empty network namespace is attempted pre-exec when the core has `CAP_SYS_ADMIN` (best-effort; seccomp is the mandatory boundary); cgroup-v2 limits remain unwired | Low-privilege AppContainer (no `internetClient`) with no persistent directory ACL grant: the parent pins the file or root and delegates parent-backed per-operation handles after authentication (fixed-file staging, read and mapping handles). Protected pipe DACL; Job Object/mitigations. Fixed router writes only, with final replacement in the parent; `GrantAppContainerPath` is a standalone test helper with no production caller |
| Crypto worker | `OpenBSDSandbox` policy builder: `stdio unix`, no network/path write; key handles and backend pending | Optional `privsep.routersigner` for pre-provisioned RouterInfo signing and, with SSU2 enabled, relay and peer test control signatures; it requires delegated router storage and the v7 router read capability; optional `privsep.reseedverifier` verifies signed reseed bundles. The core retains general filesystem access | Supervised LPAC reseed-verifier worker is wired (`privsep.reseedverifier`); router-signer and other crypto role backends remain pending |
| TUI | Separate client; local UNIX socket 0600 | Same | Win32 console over a local named pipe |

The supervisor is spawned while the core is unpledged. Its active and reserve
log workers are created and configured before it applies `pledge("stdio
proc")`; the reserve is promoted without executing a new image. The core then
installs a first pledge with `unveil` and drops to runtime; `proc` is retained
only while `privsep.log` or `privsep.reseedverifier` is active so the core can
reap/signal its owned supervisor or verifier child. No phase contains `exec`
or `error`, and no worker relies on pledge or unveil state surviving `execve`.
The on-demand storage broker is disabled because it required fork/exec after
its sandbox. Use the bounded pre-pledge
[torrent storage pool](../torrent/storage-worker.md) for configured roots.
A dead supervisor is not replaced by the core when the runtime sandbox is
active.

The core no longer unveils a log file or `/dev/log` when the log worker owns
the sink. The log worker installs its own `/dev/log` rule before pledge; this
does not depend on the core's unveil state. Workers refuse to run with effective
UID 0; the packaged service is expected to run as `_i2pd`.

`privsep/OpenBSDSandbox.{h,cpp}` contains per-role policy construction and
runtime application. `BuildOpenBSDPolicy` is used by the log worker and
supervisor. Storage includes preconfigured torrent reservations. Network,
crypto and admin profiles alone do not provide OpenBSD delegation.
Linux and OpenBSD also support the optional `privsep.reseedverifier`
for signed reseed extraction. See the [IPC contracts](ipc-protocol.md).

`privsep/OpenBSDImsg.{h,cpp}` provides an OpenBSD `imsg` adapter that carries
the same versioned frame and supports `imsgbuf_allow_fdpass`/one descriptor.
It is exercised by the manual OpenBSD CI test; the current supervisor/log path
continues to use the portable `SOCK_SEQPACKET` channel until all backends are
migrated.

### Capability invariant and worker identity (2026-10-26)

`privsep/Capabilities.h` declares every process role and a small capability
set (`ExternalNetwork`, `PersistentWrite`, `FilesystemRead`, `Signal`, `Exec`,
`FdPassSend`, `FdPassReceive`, `Ipc`). The contract is: **no role may set both
`ExternalNetwork` and `PersistentWrite`**. The table records the current core
row explicitly with the write bit (`CORE_LEGACY_CAPABILITIES`), which adds
`PersistentWrite` to `CORE_TARGET_CAPABILITIES` (`ExternalNetwork`,
`FilesystemRead`, `Signal`, `Ipc`); the remaining gap is residual core
persistence, while the core's transport sockets remain part of its target
network capability. `IsRoleCapabilitySafe()` and `ValidateCapabilityMatrix()`
are compile-time/test-checked; every OS backend policy must be reviewable
against exactly one row. The coarse `Log` row sets `PersistentWrite` and `Ipc`
but not `FilesystemRead`; its OS policy nevertheless allows reading the
configured log file itself and optional `/etc/localtime` for timestamp
formatting, confined to those exact paths. That is a modelling gap, not
ambient filesystem-read authority.

A worker role is bound to its spawner: `SpawnWorker*` generates 16 bytes from
the platform CSPRNG and writes the 25-byte record
`[role-id u8 | nonce 16 | uid u32 BE | gid u32 BE]` into an anonymous pipe
before `fork()`. The child reads it from fd 5, closes fd 5, and only then
touches the channel or applies its policy. The record never appears in `argv`,
`environ`, a log line or the protocol channel, so a same-UID process cannot
invoke `--privsep-worker <role> 3` with its own socketpair and adopt the role.
Descriptor contract: 3 = channel, 4 = inherited storage root (OpenBSD),
5 = one-shot identity record, ≥6 closed.

### Data-storage worker (implemented, opt-in)

With `privsep.artifacts=true` the core installs a `DataStorageClient` as the
only writer for the netDb RouterInfo cache, peer profiles, destination key
artifacts, garlic tag files, fixed address-book state and the hashed
I2PControl credential. The worker validates
the delegated root and creates fixed `0700` directories before applying the storage
policy; it has no network capability. Names are canonical (44-character I2P
base64 identity hash, base32 or `<52-char b32>.<keyType>`), re-encoded and compared
before use; separators, NUL, `..`, drive colons, symlinked/hardlinked or
foreign-owned targets are rejected, and writes use fixed staging slots plus an
atomic no-follow replace.

The current IPC envelope is protocol version 8. Version 6 added the Linux
direct network workers, version 7 the Unix fixed-router-file read family on
the router-storage worker, and version 8 the data-storage Sybil report list
types 48/49 plus a 96-byte private-input selector ceiling (legacy v6/v7
private-input frames retain 49-byte selectors and 62/8,258-byte ceilings).
A configured router-storage worker or router signer requires the installed
router persistence reader and fails startup without it; a version-6 worker
rejects v7/v8 frames. The data-storage inventory includes artifact kind 14 /
class 21 for the fixed private `i2pcontrol.passwd` leaf (maximum 1,024
bytes), kind 15 / class 22 for `sybil-analysis/blocklist-sybil.txt` (1 MiB,
`SYB0` absence marker), kind 16 / class 23 for canonical
`sybil-analysis/results/sybil-<uint64>.txt.gz` reports (1 MiB), and
kind 17 / class 24 for the private 64 KiB `router.blindcache.dat` leaf
(`BLC0` absence marker). The worker synthesizes `I2P0`/`SYB0`/`BLC0`
absence markers only for `ENOENT` at their exact fixed leaves and rejects
an existing file containing those marker bytes, so a stored file cannot
spoof absence. Pending staged credential/blind-cache chunks and reply
buffers are cleansed on completion, cancellation and failure. The I2PControl TLS certificate/key pair is a separate
pre-provisioned input and is not part of kind 14. Report listing is bounded
to 1024 newest-first epochs after a 4096-entry scan; installed artifact
capabilities without a lister fail closed instead of scanning the core
filesystem.

On Linux and OpenBSD the artifact worker also serves the closed
`ReadPrivateLeaf` inventory. It covers managed tunnel profiles and
identities, server port mappings, SAM and I2CP authentication,
service TLS material, local family keys and the LeaseSet access
import. The worker opens one file per bounded snapshot and the
client verifies every chunk against the request and its generation.
The core receives the bytes needed by the consumer. This does not
isolate signing authority. RouterInfo and peer profile reads have
separate delegated operations; fixed router-file reads use the v7
router-storage family and never accept a path. Early network-plan loading, directory
enumeration and expiry metadata still use core access. A selected
delegated path cannot retry through the local filesystem.

`PersistentStorage` never falls back to a local write after an installed
writer fails, and an enabled-but-unavailable worker fails closed. Channels are
generation-fenced; a client death/restart bumps the generation, stale replies
are dropped, ambiguous writes are not replayed, and restart uses 250 ms→30 s
backoff (8 attempts in 60 s, stable reset after 60 s) where an exec'ed worker
can be respawned (Linux). OpenBSD has no post-pledge respawn in the core.

### Log worker hardening

The log record text is sanitised with a strict UTF-8 walk (C0 except TAB, DEL
and the C1 block including U+009B become spaces; invalid/truncated sequences
become one `?`; a cut at the 8 KiB bound never splits a sequence and appends a
truncation marker). Known secret keys (`password`, `privatekey`, `private key`,
`passphrase`, `secret`, `token`) have their value replaced with `<redacted>`
before the record is framed. The file sink stops appending at 64 MiB
(`MAX_LOG_SINK_BYTES`) with one stderr notice and no rotation. The client sends
from a snapshot of the channel outside the log mutex, so a wedged worker cannot
hold the router's logging lock for a full send timeout; drop counters remain
bounded and monotonic. A pre-opened log descriptor (`ConfigureLogFd`) is bound
to the configured path by dev/inode identity, owner and `st_nlink == 1` before
`fchmod` or sandboxing, so it cannot be an arbitrary same-UID writable file.
Frames are checked against the shared message registry: a serving endpoint
enforces the per-type descriptor policy and answers an attributable fault with
a typed `Error` (at most eight), and an idle receive timeout never closes the
Windows pipe.

### Windows AppContainer and supervisor (2026-10-26)

Windows has no per-process network/filesystem switch analogous to Landlock.
The documented boundary is an AppContainer: storage/log/crypto/admin run in a
low-privilege container with no `internetClient`, and network runs in a
container with `internetClient`/`privateNetworkClientServer`. Worker startup
never grants a persistent directory ACL: the parent pins the file or root and
delegates parent-backed per-operation file handles after authentication (an
append-only log handle; fixed-file staging, read and mapping handles).
`GrantAppContainerPath` is a standalone helper with no production caller and
is exercised only by the isolation test. The supervisor uses a restricted
token because it must spawn children. `WindowsIsolation.cpp` is the single
role authority and rejects any role that combines an Internet capability with
a write root; `SpawnWindowsWorker` refuses a container role without a
container, a container for a non-container role, or a persistent-write role
without a delegated root parameter.

The pipe is message-mode, `PIPE_REJECT_REMOTE_CLIENTS`, protected DACL (service
user, SYSTEM and the exact container SID), `FILE_FLAG_FIRST_PIPE_INSTANCE`, and
one frame per record. `AcceptBound` impersonates the client to read
`TokenUser`/`TokenIsAppContainer`/`TokenAppContainerSid`/`TokenIntegrityLevel`,
requires the spawned PID/session and, for a container role, the exact container
SID, then consumes one `WorkerHello` carrying the role and the 32-byte CSPRNG
nonce before binding the role. `WindowsChannel::Receive` enforces the shared
registry per role and answers one typed `Error` under the eight-violation
budget. A completed-during-cancel record is delivered rather than discarded.
The worker entry (`--privsep-worker`) connects bound to the parent PID/session,
sends the hello, binds its role and never initialises the router.

`WindowsWorkerSupervisor` owns one role, creates the per-generation pipe and
AppContainer identity, spawns and authenticates the child, restarts it under
the shared 250 ms→30 s / 8-in-60 s budget with a monotonic generation, and
terminates the Job Object within a bounded stop. The service drains
`Daemon.stop()` within a non-zero wait hint instead of reporting STOPPED while
the router runs. The opt-in file logger and fixed router writes use supervised workers.
Network and general artifact delegation still require integration.

### Linux backend hardening (2026-10-26)

- **Peer authentication:** Linux `SO_PEERCRED` is the **socket creator**, so it
  becomes stale when a root core drops a worker to `privsep.user`. Every
  production channel now carries an explicit `PeerExpectation`: the core
  requires the worker uid/gid and the direct child pid, a worker requires its
  own uid (or uid 0 for the delegating root core), and an adopted broker socket
  requires the worker uid. A socket with a pre-queued record is refused at
  adoption. `configured=false` keeps the creator comparison only for raw
  transport tests.
- **Capabilities:** the spawn child sets `PR_SET_NO_NEW_PRIVS` and clears the
  ambient and bounding sets while still privileged (effective/permitted are
  kept so `setgroups`/`setgid`/`setuid` still have CAP_SETGID/CAP_SETUID); after
  the credential drop it calls `capset(0)` and verifies with `capget`, then
  execs. Doing the whole teardown only in the exec'ed worker was a no-op
  (EPERM). `RunWorker` re-asserts `PR_GET_NO_NEW_PRIVS == 1` and an empty
  capability set before any role reads a frame. Ignored signal dispositions are
  reset to `SIG_DFL` in the child.
- **Seccomp/Landlock:** storage denies the whole connection lifecycle and
  process creation, not only `socket`; Landlock handles `EXECUTE` without
  granting it through a writable root; `Storage` restricts reads as well as
  writes to the delegated root and `Log` confines reads to its configured log
  file plus optional `/etc/localtime` (the coarse `Log` row in
  `Capabilities.h` does not set `FilesystemRead` for this confined read). The
  socket/capability lockdown is
  installed before the configure frame; Landlock (which needs the delegated
  paths) follows and must take effect before any record is accepted.
- **Executable identity:** the frozen path is checked at freeze time (regular,
  owner root/self, no group/world write, non-writable parent directory) and its
  dev/inode/size are re-checked immediately before `execve` on Linux.
- **Role/root pairing:** only `*-inherited` storage roles and the disabled
  on-demand broker protocol accept an inherited root; every other role refuses
  one, and the root must be a directory owned by the worker uid without
  group/world write. `RunWorker` closes fd 4 for any other role.
- **Residual:** cgroup-v2 limits and a global worker-admission cap are not
  wired; the empty network namespace is best-effort because it needs
  `CAP_SYS_ADMIN`; a same-uid sibling that already has the worker channel can
  still inject frames in the worker->core direction (the core->worker direction
  is pid-bound); the core itself is not sandboxed.

### Supervised start, worker identity and descriptors (2026-10-26)

The core installs a **first** pledge after every allowed worker exists:
`stdio rpath wpath cpath fattr inet dns unix flock recvfd`, plus `proc` only
while `privsep.log` or `privsep.reseedverifier` is active, and
`unveil`/`mcast` when configured. It contains no `exec`, `error` or `id`.
`recvfd` is present because pledge can only remove promises; without it the
runtime `recvfd` would be silently ignored and the first supervised worker
handoff would abort the core. The **runtime** set is rebuilt from the same
table and startup fails if it is not a strict subset. It never contains
`exec`, `error`, `id`, `chown` or `unveil`.

`privsep.user`/`privsep.group` select the worker identity. Names are resolved
once before the first pledge (bounded `getpwnam_r`/`getgrnam_r`), uid 0 is
rejected, and the pair is published process-wide. The forked child calls
`setgroups(0,nullptr)`, `setgid`, `setuid` before `execve` and verifies the
real/effective ids and an empty supplementary set; a root core with any
isolation feature enabled and no configured identity fails startup with an
explicit diagnostic. The core itself is not chrooted or dropped.

A worker is bound to its spawner by a 25-byte hello
`[role u8 | nonce 16 | uid u32 | gid u32]` on fd 5, written by the child after
the drop. `RunWorker` requires the role to match `argv`, the uid/gid to match
`geteuid()/getegid()`, a non-zero uid and one exact record (a trailing byte or
an open writer is rejected), then closes fd 5. A channel peer may be the same
uid or, for an unprivileged worker, uid 0 (the root core that delegates the
role); the channel is an anonymous `socketpair`, never a named socket.

Descriptor contract: 3 = channel, 4 = inherited storage root (only for
`*-inherited` roles), 5 = one-shot hello, 0/1/2 = `/dev/null`, >=6 closed. A
role without a root closes fd 4 explicitly; stdio is pinned even for a
directly invoked worker, so a terminal, rc.d log pipe or activation socket is
never writable. The executable path is frozen from `argv[0]`/`realpath` before
the sandbox (absolute, regular, owner root/self, no group/world write) and is
never resolved through `$PATH` or `/proc`.

## Target policies

### Log worker

- File: `stdio unix rpath wpath cpath fattr`; `unveil` the configured log path
  plus read-only `/etc/localtime` for timestamp formatting; no `inet`, `dns`.
- Pre-opened file descriptor: `stdio unix rpath`; no `wpath/cpath/fattr` and no
  rule for the log path. The descriptor must be close-on-exec and a regular
  file.
- Syslog: `stdio unix` with an explicit `/dev/log` `w` rule; no filesystem write
  except that local socket.
- Foreground stdout is unsupported: worker stdio is pinned to `/dev/null`,
  `privsep.log` requires `log = file` or `log = syslog`, and an empty-path
  policy/configuration is refused instead of building a dead sink.
- Configuration is accepted exactly once, before the restrictive policy is
  applied. The worker installs its own policy after `execve`; it does not rely
  on the parent's pledge/unveil state.
- No config/keys/netDb paths.

### Storage worker (scoped operations)

- `Unveil` only explicit absolute data/certificate roots and explicit absolute
  extra paths; no implicit current directory or whole-filesystem rule. A
  relative path is rejected rather than resolved under the worker's cwd.
- `pledge("stdio rpath wpath cpath")` with `unix`/`recvfd` only when the
  platform delivers a descriptor after exec; **no** `inet`, `dns`, `fattr`,
  `flock` or `sendfd`.
- Typed operations only (`ReadRouterInfo(hash)`, `WriteRouterInfo`,
  `ReadProfile`, `WriteProfile`, `ReadKey(role)` etc.), never arbitrary paths.
- Pre-opened roots are validated as close-on-exec directories before use;
  `SCM_RIGHTS` accepts at most one descriptor per operation.
- chroot optional; not a substitute for pledge/unveil.

### Network worker (policy implemented; backend pending)

- `pledge("stdio unix inet dns")` plus only required `mcast` for UPnP if
  applicable; **no** `wpath`, `cpath`, `fattr`.
- No key/config/log file descriptors; only the IPC channel and network sockets.
- Key operations delegated to crypto worker or pre-derived session material.

### Router core (planned)

- `pledge("stdio unix")` plus timer/queue syscalls covered by stdio.
- No `inet`, `dns`, `wpath`, `cpath`, `rpath` (except an explicitly needed
  immutable resource, if unavoidable and documented).
- All persistence and network via IPC.

### Crypto worker (planned)

- No network; minimal `stdio unix`.
- Key files read during initialization, then `unveil` locked/closed.
- Operation-specific key handles, no generic "sign arbitrary bytes with any
  key" API without caller/operation authorization.

### Supervisor

- **Current:** a separate supervisor process owns one active and one reserve
  log worker and forwards records. On OpenBSD both workers are created and
  configured before the supervisor applies `pledge("stdio proc")`; it has no
  `exec`, `error`, `unix`, pathname read/write or descriptor reception and
  never opens the log file. It promotes the reserve without executing. The
  on-demand storage broker is disabled because it required `exec`; isolated
  torrent storage must claim an existing reservation. The core does not
  retain `exec`; it keeps `proc` only while `privsep.log` or
  `privsep.reseedverifier` is active for bounded reaping/signalling of the
  owned supervisor or verifier child, and cannot replace a dead supervisor.
- **Planned:** move storage/network/crypto workers and core replacement under
  the same supervisor with typed channels and per-role policies. The supervisor
  must never combine network and persistent-write capabilities.

## Linux mechanisms

Current transport and lifecycle: `SOCK_SEQPACKET`, `SO_PEERCRED`,
`SO_PASSCRED`/mandatory `SCM_CREDENTIALS` per frame, one `SCM_RIGHTS` descriptor
with `FD_CLOEXEC`, `PR_SET_NO_NEW_PRIVS`, eager pidfd supervision where
available (waitpid fallback), `pidfd_send_signal` where available, async-
signal-safe post-fork setup, explicit reaping before a restart, and EOF-based
parent-death detection.

Current sandbox: `LinuxSandbox` implements full log/storage/network role
profiles. A full profile drops effective/permitted/ambient capabilities and the
capability bounding set, optionally creates an empty network namespace,
installs Landlock filesystem restrictions with explicit writable/readable
paths, and installs a seccomp-BPF socket filter. Storage denies every new
socket; log denies AF_INET/AF_INET6 while retaining AF_UNIX; networking keeps
sockets but has no persistent-write rule. The log worker applies its full
profile with reads limited to its configured file and optional
`/etc/localtime`. The supervisor uses only `ApplyLinuxSupervisorSandbox`
(no-new-privs and capability drop) because inherited Landlock/seccomp/netns
domains cannot be relaxed for children; each child applies its own role
profile. `LinuxCgroupV2Limits` can apply `memory.max`/`pids.max` to an
explicitly delegated cgroup v2 and move the current process there.

### Linux kernel floors and failure modes

| Mechanism | Minimum / condition | Behaviour on an older or restricted kernel |
|---|---|---|
| `SOCK_SEQPACKET` / `SO_PASSCRED` | Linux 2.6.x, `CONFIG_UNIX` | `CreatePair` fails; there is no stream fallback |
| `SOCK_CLOEXEC`, `MSG_CMSG_CLOEXEC` | 2.6.27 / 2.6.23 | Explicit `FD_CLOEXEC` pass runs; a failure is fatal |
| `close_range` | 5.9 | Bounded `close()` fallback; soft RLIMIT_NOFILE is used, with a documented 1,048,576 cap when it is `RLIM_INFINITY` |
| `seccomp` filter mode | 3.5, `CONFIG_SECCOMP_FILTER`; project filters x86_64/aarch64 | Unsupported architecture is a fatal storage/log sandbox error |
| `pidfd_open` / `pidfd_send_signal` | 5.3 / 5.5 | `waitpid`/`kill` fallback; no pidfd guarantee |
| Landlock filesystem | ABI 1 (5.13) | Storage and log reject if Landlock is unavailable; read confinement fails closed; no path fallback |
| Landlock network TCP | ABI 4 | Seccomp still filters AF_INET/AF_INET6 for non-network roles |
| Landlock network UDP | ABI 10 | Network-role UDP is not Landlock-confined; this is a documented residual, not a silent claim |
| `cgroup.kill` | 5.14 | Not currently wired; PID-scoped stop only |
| `SO_PEERPIDFD` | 6.5 | Not assumed; peer credentials remain uid/gid-bound |

Landlock network mediation starts at ABI 4 (TCP) and ABI 10 (UDP); older
kernels rely on seccomp for storage/log and are rejected for storage profiles
because Landlock is required. User namespaces are not created automatically;
`unshare(CLONE_NEWNET)` is optional and falls back to seccomp when EPERM.
cgroup delegation is deployment-specific and no call site currently applies the
cgroup helper. The sandbox does not protect against same-UID sibling processes
or a compromised core. TCP and direct filesystem paths remain in scope. memfd
sealing is not used for IPC: the versioned `SOCK_SEQPACKET` frame and one
`SCM_RIGHTS` descriptor are already bounded, so memfd would add descriptor
lifecycle and no isolation benefit.

Descriptor hygiene is best-effort on old Linux kernels: `close_range(2)` is
used when available; otherwise the child walks to the soft `RLIMIT_NOFILE`
(or a 1,048,576 cap when the limit is infinite). A descriptor above that
fallback cap could still leak on a pre-5.9 kernel. Pre-opened accepted sockets
or writable files are not mediated by Landlock at the write/open point, so
this is treated as a hardening residual, not only a tidiness issue.

## Windows mechanisms

`privsep/WindowsIpc.{h,cpp}` implements the local transport as a message-mode
Named Pipe (`PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE`), with
`PIPE_REJECT_REMOTE_CLIENTS`, `FILE_FLAG_FIRST_PIPE_INSTANCE`, one instance,
overlapped I/O deadlines and the common versioned frame. Pipe names must start
with `\\.\pipe\`; a remote UNC name is rejected. The protected DACL is built
from SDDL and grants only the process user and local `SYSTEM`; no Everyone,
Authenticated Users or anonymous ACE, and no inherited ACEs.

`SO_PEERCRED` has no Windows equivalent for a pipe; the server obtains the
client PID/session with `GetNamedPipeClientProcessId`/`SessionId`, opens the
client token, requires the same user SID and, when the role uses one, the exact
AppContainer SID plus session/container checks through `AcceptBound`. It
briefly impersonates the client to inspect the token, reverts, and consumes one
role/nonce `WorkerHello` before binding the role and applying the shared
`MessageSpec` registry. PID alone is never treated as authorization.

`WindowsIsolation.cpp` is the single role authority. Storage, log, crypto,
reseed verifier and admin roles use a low-privilege AppContainer (no
`internetClient`); network uses a non-low-privilege AppContainer with
`internetClient`/`privateNetworkClientServer`; the supervisor uses a restricted
token because it spawns children. Spawn requires a suspended process, a
mandatory Job Object, `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` admitting only the
three NUL standard handles, `PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES` with
the LPAC all-applications opt-out for containers, mitigation policy where
available, and a random per-spawn pipe name. Any role/root/container mismatch
fails closed; no restricted-token fallback is allowed for a container role.
The log worker receives a duplicated append handle after peer binding;
fixed router files use the staged handle protocol. Canceled overlapped I/O is
drained before buffers are released and timeouts close the channel. No
undocumented ALPC API is used. `ncalrpc` remains an evaluated alternative, not
a second implementation.

On Windows the parent creates the staging file and publishes the four
fixed router files after a successful worker reply. Network, torrent and
artifact workers remain pending backend integration. Runtime validation of
AppContainer/LPAC policy, service accounts, cross-user denial and per-operation
handle delegation remains pending manual CI; see
[windows-worker-ipc.md](windows-worker-ipc.md). No full Windows separation is
claimed.

## Android

The default process hosts the Activity, ViewModel and service client.
The `:router` process owns RouterService and JNI behind `IRouterControl`.
The `:torrent_storage` process owns SAF payload descriptors and applies
`no_new_privs` and socket restrictions. No payload descriptor crosses
Binder. The default, `:router` and `:torrent_storage` processes share the
UID, app storage, keystore access and INTERNET permission.
`Su3VerifierService` is a separate `isolatedProcess` `:su3_verifier`
service that accepts bounded `ISu3Verifier` chunks from the owner
UID/PID, denies INTERNET, claims the exclusive `Su3Verifier` role and
returns only extracted public records; its manifest combination,
native library loading and no-network behavior remain device-pending.
An isolated process would lose persisted URI grants, so SAF remains in
the same-UID broker. Process death and independent recovery need device
evidence. The Activity is not the router owner: `RouterService` is a
foreground service with `stopWithTask=false`, a persisted run intent
(`run_phase`/graceful deadline/generation) and a boot/package-replace
restart path. Do not claim global Android privilege separation.

## Linux build headers and Landlock ABI

The compile-time Linux UAPI version and the running kernel's Landlock ABI are
independent. `LinuxSandbox.cpp` uses the stable two-u64 extensible ruleset
layout, with runtime-gated REFER/TRUNCATE/TCP rights and compile-time assertions
against constants and offsets exposed by installed headers. Missing base
Landlock headers produce an explicit sandbox-installation error. They never
convert requested confinement into success. UDP rights remain conditional on
available build-header declarations. Old/new header and kernel combinations
are pending manual CI; see [build diagnostics](../BUILD-REGRESSIONS.md).

### Core write migration inventory

The current core role still has external networking and persistence.
Track one artifact family at a time through the existing scoped writer
seams. RouterContext fixed files, RouterInfo artifacts and profile writes
already have delegation paths under the applicable configuration. Startup
reads and writes through the legacy path still need separate accounting.
The [data-storage protocol](ipc-protocol.md) also handles private tag
records, address identities, ETags, indexes, backups, subscriptions,
tombstones and source mappings. The worker can see the persisted bytes,
including private session material. The core retains decryption and tag
selection. It loads a tag file only after confirming its removal.

With delegated writes, provision valid operator-named tunnel key files
before startup. Existing keys remain readable. The core refuses to generate
missing keys at operator paths and skips optional `addressbook.hostsfile`
exports with a warning. A configured pathname cannot authorize worker IO.
Use direct mode only when its broader authority is acceptable. Torrent state
and payload each have distinct worker or broker boundaries with separate
legacy paths. Keep these scopes separate when specifying the next typed
worker operations; the existing storage role does not authorize arbitrary
paths. Validate denied writes and restart behavior before changing a default.

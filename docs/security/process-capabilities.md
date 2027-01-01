<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: process capabilities.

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

## Child process ownership and retirement

Implemented in source; manual compilation and runtime validation remain pending. POSIX ChildProcess owners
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
is granted. Delegated cgroup v2 limits are opt-in through the
`OPENI2PD_PRIVSEP_CGROUP*` environment contract; `cgroup.kill`, automatic
subgroup creation and real D-state coverage remain pending.

## Current implementation

Use this table to identify the process that owns a resource. The rows
describe the source tree. Runtime evidence for the current policies
requires manual validation. Enabling one worker leaves unrelated operations in the
core. In particular, a service account with access to the data
directory remains inside the trust boundary.

The read-only TUI `STATE` snapshot and Status view expose
`security.platform`, `security.isolation` (`partial` when a worker role
marker is present, `monolithic` otherwise), the worker-role flags and the
legacy core `security.core.network`/`security.core.persistent_write` flags.
Worker flags reflect installed/delegated/confirmed state (`log` requires a
confirmed sink delivery or acknowledged slot; network UDP/TCP flags report
configured delegation even while unbound, while `OperationalMetrics`
network fields retain the bound/unbound distinction), not worker liveness
or an assertion that each kernel sandbox installed successfully. The
platform name recognizes `FreeDOS` on DJGPP builds. On Android the
About security status card reports build debuggability, backup extraction,
cleartext, exported-component, manifest process-isolation declarations,
screenshot and credential-storage status; it does not query native seccomp/
no-new-privs installation. These observations describe the current
configuration; they are not runtime validation.

| Process | OpenBSD pledge/unveil | Linux | Windows |
|---|---|---|---|
| Router core | Default runtime promises include `stdio rpath wpath cpath fattr inet dns unix flock recvfd`, plus `mcast` with UPnP. The core grants `/dev/log` `w` only when it owns syslog. An owned log supervisor or reseed verifier also requires `proc` for bounded reaping and signaling. No `exec`. | No seccomp/Landlock. With `privsep.artifacts`, netDb/profile/destination-key, tag and address-book writes go to the data-storage worker. The core keeps its direct write capability. | Normal process |
| Log worker | Locks unveil and pledges `stdio`. Writes through validated descriptors or `sendsyslog(2)`. No `unix`, `recvfd` or path promises after configuration. | Before configuration, seccomp allows only local socket creation. A file sink then denies all new sockets. Syslog keeps `AF_UNIX`. Required Landlock allows no new file writes and permits only the optional `/etc/localtime` read. | Low-privilege AppContainer without `internetClient`. The parent delegates an append handle after authenticating the pipe. |
| Log supervisor | Configures one active and one reserve worker before `pledge("stdio proc")`. Promotion uses the existing channel. | Worker startup applies delegated cgroup env limits; `ApplyLinuxSupervisorSandbox` drops capabilities, sets no-new-privileges, retries the optional empty network namespace best-effort and restricts new sockets to `AF_UNIX`. Retains fork, exec and pidfd operations. No Landlock domain here; each exec'ed log child installs its own after opening its sink. | Named pipes and Job Objects for supervised log and fixed-file workers. |
| Network worker | `OpenBSDSandbox` policy builder: `stdio unix inet`, optional `dns`/`recvfd`/`route` (+ `mcast` only with UPnP), no `wpath/cpath/fattr`; backend migration pending | Optional direct SSU2 datagrams and NTCP2 TCP relays under Landlock/seccomp allowlists (`privsep.network`, `privsep.ntcp2`). Other sockets and transports remain in the core | AppContainer with `internetClient` + `privateNetworkClientServer`, no delegated write root and no persistent-write ACL; backend not migrated |
| Storage workers | Router storage reads and writes four fixed files. Data storage handles selected netDb, profile, destination and credential files. Torrent storage uses one channel per reservation. All three inherit the channel and root, unveil the verified directory and pledge `stdio rpath wpath cpath`. | Seccomp denies new sockets, connection setup and process creation before configuration. Landlock confines file reads and writes to the delegated root and denies execution. The launcher attempts an empty network namespace when privileged. Optional delegated cgroup v2 limits use the opt-in `OPENI2PD_PRIVSEP_CGROUP*` environment contract rather than automatic wiring. | Low-privilege AppContainer without `internetClient` or a persistent directory ACL grant. The parent delegates handles for fixed router files after authentication and performs final replacement. `GrantAppContainerPath` has no production caller. |
| Crypto worker | `OpenBSDSandbox` policy builder: `stdio` (channel already connected; no new sockets), no network/path write; key handles and backend pending | Optional `privsep.routersigner` for pre-provisioned RouterInfo signing and, with SSU2 enabled, relay and peer test control signatures; it requires delegated router storage and the v7 router read capability; optional `privsep.reseedverifier` verifies signed reseed bundles, covering DSA-SHA1 (where provider policy permits), RSA, ECDSA and Ed25519/RedDSA SU3 signatures. The core retains general filesystem access | Supervised LPAC reseed-verifier worker is wired (`privsep.reseedverifier`); router-signer and other crypto role backends remain pending |
| TUI | Separate client; local UNIX socket 0600 | Same | Win32 console over a bounded local named pipe (eight clients) |
| Optional desktop clients | Mail/IRC use local Unix socket route guard; OTR/OpenPGP providers are separate optional components; OpenPGP helper forks with Linux/OpenBSD confinement | Same boundaries; no router archives or root worker | Mail/IRC use the same protected named pipe, console/VT and private DACL storage; OTR uses a dynamic provider inside `i2pd-irc`; Windows OpenPGP currently runs GPGME inside `i2pd-mail` and lacks the POSIX helper-process boundary. Passwords remain ephemeral in fixed buffers and are not persisted by default |

The OpenBSD supervisor starts while the core is unpledged. It configures
both log workers before applying `pledge("stdio proc")` and promotes its
reserve without executing a new image. The core installs a first pledge
with `unveil` and drops to runtime. It retains `proc` while `privsep.log`
or `privsep.reseedverifier` is active to signal and reap its child.
The [`proc` promise](https://man.openbsd.org/pledge.2) also permits
`fork`. The process-local `ForbidProcessCreation()` gate blocks later
launches through the project's spawn helpers. No phase contains `exec`
or `error`, and no worker relies on pledge or unveil state surviving `execve`.
The on-demand storage broker is disabled because it required fork/exec after
its sandbox. Use the bounded pre-pledge
[torrent storage pool](../torrent/storage-worker.md) for configured roots.
A dead supervisor is not replaced by the core when the runtime sandbox is
active.

When an OpenBSD worker owns logging, the core omits the dedicated
log file and `/dev/log` rules. An existing grant on an ancestor such
as the data directory can still cover the file. The worker uses
`sendsyslog(2)` for syslog. Workers reject effective UID 0. The
OpenBSD port runs the service under `_i2pd`.

`privsep/OpenBSDSandbox.{h,cpp}` contains per-role policy construction and
runtime application. `BuildOpenBSDPolicy` is used by the log worker and
supervisor. Storage includes preconfigured torrent reservations. Network,
crypto and admin profiles alone do not provide OpenBSD delegation.
Linux and OpenBSD also support the optional `privsep.reseedverifier`
for signed reseed extraction. See the [IPC contracts](ipc-protocol.md).

`privsep/OpenBSDImsg.{h,cpp}` provides an OpenBSD `imsg` adapter that carries
the same versioned frame and supports `imsgbuf_allow_fdpass`/one descriptor.
The manual OpenBSD CI job includes adapter regressions. Production
supervisor and worker channels use `SOCK_SEQPACKET`.

### Capability invariant and worker identity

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
against exactly one row. The coarse `Log` row models the sink as
`PersistentWrite` and `Ipc`. Read access for time-zone data is an
OS-specific exception. The table describes the intended authority.
Review the actual sandbox for each process, including the Linux
supervisor's inherited filesystem access.

The Unix launcher generates the 16-byte nonce before `fork()`. After
the identity change, the child writes the one-shot record into a
private pipe before executing the worker. The worker checks that
record and the channel independently. A process that already controls
the same account and descriptors remains trusted. See the
[transport contract](ipc-protocol.md#transport).

### Data-storage worker (implemented, opt-in)

With `privsep.artifacts=true` the core installs a `DataStorageClient` as the
only writer for the netDb RouterInfo cache, peer profiles, destination key
artifacts, garlic tag files, fixed address-book state and the hashed
I2PControl credential. The worker validates
the delegated root and creates fixed `0700` directories before applying the storage
policy; it has no network capability. Names are canonical (44-character I2P
base64 identity hash, base32 or `<52-char b32>.<keyType>`), re-encoded and compared
before use; separators, NUL, `..`, drive colons, symlinked/hardlinked or
foreign-owned targets are rejected. The worker uses fixed staging slots.
Mutable artifacts support replacement. Managed identities and destination
keys require create-only publication. On Linux the writer tries
`renameat2` with no replacement. The portable Unix path links the staged
file to the unused destination name before unlinking the staging name.
An interruption between these operations can leave two links. Stop the
service, preserve the files and check both names and ownership offline.
Loading refuses a multiply linked key. Never delete an identity as a
first response to a read error.

When assigning a separate storage account, provision the delegated root,
`destinations` and `tags` before startup. Check ownership and write access
as that account and exclude group and other write access. The daemon
initializes its directory layout before starting the worker.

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
buffers are cleansed on completion, cancellation and failure. The I2PControl TLS certificate/key pair is not part of
kind 14: delegated storage is read-only and requires a pre-provisioned
pair, while direct storage mode only creates a new self-signed pair when
both leaves are absent and never overwrites, replaces or completes an
existing or partial pair. Report listing is bounded
to 1024 newest-first epochs after a 4096-entry scan; installed artifact
capabilities without a lister fail closed instead of scanning the core
filesystem.

On Linux and OpenBSD the artifact worker also serves the closed
`ReadPrivateLeaf` inventory. It covers managed tunnel profiles and
identities, server port mappings, SAM and I2CP authentication,
service TLS material, local family keys and the LeaseSet access
import. [Read class 25](ipc-protocol.md#registered-private-inputs)
also serves registered destination encryption keys. The worker opens
one file per bounded snapshot and the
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
are dropped and ambiguous writes are never replayed. On Linux the delay
between attempts doubles from 250 ms to a maximum of 30 seconds. Eight
consecutive unstable failures exhaust the storage budget. A generation
must answer an operation after at least 60 seconds of ready service to
restore that budget. Time spent waiting or starting a replacement does
not count. OpenBSD has no post-pledge respawn in the core.

### Log worker hardening

The log record text is sanitized with a strict UTF-8 walk (C0 except TAB, DEL
and the C1 block including U+009B become spaces; invalid/truncated sequences
become one `?`; a cut at the 8 KiB bound never splits a sequence and appends a
truncation marker). Known secret keys (`password`, `privatekey`, `private key`,
`passphrase`, `secret`, `token`) have their value replaced with `<redacted>`
before the record is framed. The filter recognizes quoted field names,
escaped bytes inside quoted values and `=` or `:` separators. It discards
the unexamined tail after 64 replacements. The worker repeats the check
on receipt. A field-name filter cannot detect arbitrary secrets. Callers
must keep sensitive material out of diagnostics.

The worker checks the size of the active
descriptor before each append, including after an OpenBSD promotion.
Each file has a 64 MiB budget (`MAX_LOG_SINK_BYTES`). Optional Unix
[rotation](../administration/README.md#rotate-a-unix-log) provides a
second pre-opened file. At the final cap the worker keeps consuming
records and discards additional output. The client sends
from a snapshot of the channel outside the log mutex, so a wedged worker cannot
hold the router's logging lock for a full send timeout; drop counters remain
bounded and monotonic. Both a worker-opened file and a received
`ConfigureLogFd` descriptor must be regular, write-only and open for
append. The worker verifies device, inode, ownership and a link count
of one against the configured path before changing the mode to 0600.
Frames are checked against the shared message registry: a serving endpoint
enforces the per-type descriptor policy and answers an attributable fault with
a typed `Error` (at most eight), and an idle receive timeout never closes the
Windows pipe.

### Windows AppContainer and supervisor

Windows has no per-process network/filesystem switch analogous to Landlock.
The documented boundary is an AppContainer: storage/log/crypto/admin run in a
low-privilege container with no `internetClient`, and network runs in a
container with `internetClient`/`privateNetworkClientServer`. Worker startup
never grants a persistent directory ACL: the parent pins the file or root and
delegates parent-backed per-operation file handles after authentication (an
append-only log handle; fixed-file staging, read and mapping handles).
`GrantAppContainerPath` is a standalone helper with no production caller,
refuses reparse-point paths, and is exercised only by the isolation test.
The supervisor uses a restricted token because it must spawn children;
restricted worker tokens remove every parent privilege except the enabled
`SeChangeNotifyPrivilege` traversal privilege required by named-pipe
`CreateFile`.
`WindowsIsolation.cpp` is the single role authority and rejects any role
that combines an Internet capability with a write root; `SpawnWindowsWorker`
requires an absolute executable path without NUL/device ambiguity and refuses
a container role without a container, a container for a non-container role,
a persistent-write role without a delegated root parameter, and policy-only
roles without an implemented worker backend.

The pipe is message-mode, `PIPE_REJECT_REMOTE_CLIENTS`, protected DACL (service
user, SYSTEM and the exact container SID), `FILE_FLAG_FIRST_PIPE_INSTANCE`, and
one frame per record. `AcceptBound` reads one bounded first frame from the
connected pipe, then impersonates the client with `OpenThreadToken` using
`OpenAsSelf=TRUE` and `TOKEN_QUERY` to read
`TokenUser`/`TokenIsAppContainer`/`TokenAppContainerSid`/`TokenIntegrityLevel`,
requires the spawned PID/session, low mandatory integrity and, for a container
role, the expected container, exact container SID and matching
LPAC/less-privileged-AppContainer/capability set (a peer SID lookup failure
rejects the channel), and validates the already-read `WorkerHello` role and
32-byte CSPRNG nonce before binding the role. Malformed frames and mismatches
close without a protocol reply; the timeout retains the last rejection. The
same-process `AcceptBoundTestPeer()` test seam skips only the
container/low-integrity spawn checks and is never used in production.
`WindowsChannel::Receive` enforces the shared
registry per role and answers one typed `Error` under the eight-violation
budget. A completed-during-cancel record is delivered rather than discarded.
The worker entry (`--privsep-worker`) connects bound to the parent PID/session,
sends the hello, binds its role and never initialises the router.

`WindowsWorkerSupervisor` owns one role, creates the per-generation pipe and
AppContainer identity, spawns and authenticates the child, and terminates
the Job Object within a bounded stop. It allows up to eight restarts,
with delays from 250 ms to 30 seconds and a new generation each time.
The budget resets after 60 seconds of stable service. The service drains
`Daemon.stop()` within a non-zero wait hint instead of reporting STOPPED while
the router runs. The opt-in file logger and fixed router writes use supervised workers.
Network and general artifact delegation still require integration.

### Linux backend hardening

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
- **Seccomp and Landlock** restrict storage before and after the
  configuration exchange. The initial filter denies socket creation,
  connection setup and process creation. Landlock then grants reads
  and writes within the delegated root. Creation is limited to
  ordinary files and directories. No rule grants execution.
  Logging applies a second socket filter for file sinks after
  configuring the descriptors. The worker must complete confinement
  before accepting a record.
- **Executable identity:** the frozen path is checked at freeze time (regular,
  owner root/self, no group/world write, non-writable parent directory) and its
  dev/inode/size are re-checked immediately before `execve` on Linux.
- **Role/root pairing:** only `*-inherited` storage roles and the disabled
  on-demand broker protocol accept an inherited root; every other role refuses
  one, and the root must be a directory owned by the worker uid without
  group/world write. `RunWorker` closes fd 4 for any other role.
- **Residual:** delegated cgroup-v2 limits are opt-in only through
  `OPENI2PD_PRIVSEP_CGROUP*` (no configuration key or automatic subgroup
  creation), and a global worker-admission cap and `cgroup.kill` are not
  wired; the empty network namespace is best-effort because it needs
  `CAP_SYS_ADMIN`. The core checks the direct child's PID on incoming
  records. A worker checks its parent's allowed UID, so the endpoint
  must stay private. The core itself has no worker sandbox.

### Supervised start, worker identity and descriptors

The core installs a **first** pledge after every allowed worker exists:
`stdio rpath wpath cpath fattr inet dns unix flock recvfd`, plus `proc` only
while `privsep.log` or `privsep.reseedverifier` is active, and
`unveil`/`mcast` when configured. It contains no `exec`, `error` or `id`.
The daemon currently requires `recvfd` in both phases even with the
on-demand broker disabled. The **runtime** set is rebuilt from the same
table and startup fails if it exceeds the startup set. It never contains
`exec`, `error`, `id`, `chown` or `unveil`.

`privsep.user`/`privsep.group` select the worker identity. Names are resolved
once before the first pledge (bounded `getpwnam_r`/`getgrnam_r`), uid 0 is
rejected, and the pair is published process-wide. The forked child calls
`setgroups(0,nullptr)`, `setgid`, `setuid` before `execve` and verifies the
real/effective ids and an empty supplementary set; a root core with any
isolation feature enabled and no configured identity fails startup with an
explicit diagnostic. The core itself is not chrooted or dropped.

A worker checks the launcher's 25-byte hello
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

## Experimental Unix storage

The [FreeBSD development port](../packaging/FREEBSD.md) accepts two
inherited-root roles. Use a dedicated non-root service account and a
private directory owned by that identity. Each child checks the expected
UID and GID, its supplementary groups, the connected local socket and
the directory. After the one-time launch record, it closes standard
descriptors and all descriptors above 4. It checks the limits and
[capability mode](https://man.freebsd.org/cgi/man.cgi?query=cap_enter&sektion=2)
before accepting its first configuration.

| Process | Descriptors during service | Storage and key exposure | Restart and failure |
|---|---|---|---|
| Core | Listeners, directory lock and each worker's parent endpoint | Ambient account access to router files and keys, including network access | Owns startup and reaping. A required role failure prevents startup. |
| Router storage | 3 for IPC, 4 for the directory, temporary file descriptors beneath it | Reads and replaces the fixed identity, descriptor and transport files. Can see private keys. | Retain the directory binding across bounded retries. Confirm the new process before use. |
| Data storage | 3 for IPC, 4 for the directory, temporary files and subdirectories | Handles approved artifacts including private destinations. Has additional directory creation and link rights. | Refuse an unavailable role. Never retry a failed write through the core. |

Both workers use sequential staging and restrict the connected channel
to receive, send and event polling. They clear ioctl and fcntl command
rights. The directory capability limits access to a subtree. The list
of allowed leaf names is still enforced by the worker implementation,
so compromising a worker can expose more than a single logical file.
No independent UID or per-key boundary is implied. See the
[channel contract](ipc-protocol.md#freebsd-storage-records).

The [NetBSD](../packaging/NETBSD.md) and [macOS](../packaging/MACOS.md)
development ports reject these roles. Confirm the kernel, account and
restart behavior on each system before relying on these boundaries.

## Target policies

### Log worker

On OpenBSD the worker validates its file descriptors before locking
unveil and issuing `pledge("stdio", NULL)`. The same promise covers
syslog. OpenBSD permits libc to load system time-zone data under
[`stdio`](https://man.openbsd.org/pledge.2), including named zones
in `/usr/share/zoneinfo`. The worker needs no log path or named
socket rule. Its standard descriptors point to `/dev/null`, so
isolated logging requires `log = file` or `log = syslog`.

### Storage worker (scoped operations)

- Each unveil rule names an explicit absolute path below the filesystem
  root. Empty components, `.`, `..` and embedded NUL are refused.
  Before granting access to an inherited storage root, the worker
  opens each directory component with `O_NOFOLLOW` and checks that
  the resulting object still matches the owned descriptor. Keep
  parent directories protected against concurrent replacement.
- OpenBSD requires the inherited channel and an unveiled root. The
  `stdio rpath wpath cpath` ceiling excludes `unix`, `recvfd`, `inet`,
  `dns`, `fattr`, `flock` and `sendfd`. The policy applier checks the
  complete rule list and role ceiling before making any kernel change.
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

### Router core after full network delegation (proposal)

This would require changing the current `CORE_TARGET_CAPABILITIES`
row, which still includes `ExternalNetwork`.

- `pledge("stdio unix")` plus timer/queue syscalls covered by stdio.
- No `inet`, `dns`, `wpath`, `cpath`, `rpath` (except an explicitly needed
  immutable resource, if unavoidable and documented).
- All persistence and network via IPC.

### Crypto worker (planned)

- No network; minimal `stdio` (the connected IPC channel needs no socket creation; Admin likewise).
- Key files read during initialization, then `unveil` locked/closed.
- Operation-specific key handles, no generic "sign arbitrary bytes with any
  key" API without caller/operation authorization.

### Supervisor

- **Current OpenBSD behavior** uses a separate supervisor process with
  one active and one reserve log worker. Both workers are created and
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

The daemon launches transport and storage workers independently of
the log supervisor. The supervisor installs a seccomp filter that
survives fork and exec. It permits only `AF_UNIX` for new sockets and
socket pairs. This preserves the local log channel, syslog and
replacement launches. The supervisor retains the filesystem access
of its service account and has no Landlock policy.

The worker tightens the inherited filter before reading configuration.
It denies process creation, execution and pidfd operations. A file
sink then denies all new sockets, including `AF_UNIX`, and blocks
`ftruncate` and `fallocate`. The filter rejects
[`F_SETFL`](https://man7.org/linux/man-pages/man2/F_SETFL.2const.html)
without `O_APPEND`. Both file and syslog sinks require Landlock.
Neither grants new write access by
path. Existing file descriptors remain usable. The only configured
readable path is `/etc/localtime` when available. An explicit `TZ`
that requires a different zone file may be unavailable.

Storage denies all new sockets. Both storage and log workers deny
`truncate` by pathname regardless of the Landlock ABI. Torrent storage
retains `ftruncate` on a delegated file descriptor.

[`Landlock`](https://man7.org/linux/man-pages/man7/landlock.7.html)
leaves several metadata operations outside its filesystem rules.
The storage, logging and verifier seccomp filters block changes through
the `chmod`, `chown`, timestamp and extended attribute syscall families.
Log bootstrap retains `fchmod` to set the verified descriptors to 0600.
The final file and syslog filters remove that exception. For recent calls
including `fchmodat2` and `file_setattr`, the filter uses the native
[x86-64](https://github.com/torvalds/linux/blob/master/arch/x86/entry/syscalls/syscall_64.tbl)
and [AArch64](https://github.com/torvalds/linux/blob/master/scripts/syscall.tbl)
numbers even with older build headers. This denylist needs review as
kernel interfaces evolve.

Direct transport workers enforce
separate syscall allowlists after socket setup. Their Landlock
policies grant no persistent-write paths.

### Linux kernel floors and failure modes

| Mechanism | Minimum / condition | Behavior on an older or restricted kernel |
|---|---|---|
| `SOCK_SEQPACKET` / `SO_PASSCRED` | Linux 2.6.x, `CONFIG_UNIX` | `CreatePair` fails; there is no stream fallback |
| `SOCK_CLOEXEC`, `MSG_CMSG_CLOEXEC` | 2.6.27 / 2.6.23 | Explicit `FD_CLOEXEC` pass runs; a failure is fatal |
| `close_range` | 5.9 | Bounded `close()` fallback; soft RLIMIT_NOFILE is used, with a documented 1,048,576 cap when it is `RLIM_INFINITY` |
| `seccomp` filter mode | 3.5, `CONFIG_SECCOMP_FILTER`, native LP64 x86-64 or little-endian AArch64 | Unsupported architecture is a fatal storage/log sandbox error |
| `pidfd_open` / `pidfd_send_signal` | 5.3 / 5.5 | `waitpid`/`kill` fallback; no pidfd guarantee |
| Landlock filesystem | ABI 1 (5.13) | Storage and log reject if Landlock is unavailable; read confinement fails closed; no path fallback |
| Landlock network TCP | ABI 4 | Seccomp still filters AF_INET/AF_INET6 for non-network roles |
| Landlock network UDP | ABI 10 | Network-role UDP is not Landlock-confined; this is a documented residual, not a silent claim |
| `cgroup.kill` | 5.14 | Not currently wired; PID-scoped stop only |
| `SO_PEERPIDFD` | 6.5 | Not assumed; peer credentials remain uid/gid-bound |

Storage and logging require the Landlock filesystem ABI. They can run
without Landlock network rights because seccomp independently restricts
socket creation. TCP rules require ABI 4. UDP rules require ABI 10 and
corresponding build headers. User namespaces are not created automatically.
If the optional `unshare(CLONE_NEWNET)` returns `EPERM`, seccomp remains
mandatory.

Optional delegated cgroup v2 limits are configured only through the
process environment; there is no configuration key, automatic subgroup
creation or `cgroup.kill` support yet. `OPENI2PD_PRIVSEP_CGROUP` names an
absolute non-root delegated cgroup v2 directory; traversal rejects
symlinks in every component and requires a cgroup2 filesystem mount.
`OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX` is a positive decimal byte limit
and `OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX` a positive decimal task limit.
Wiring is disabled only when all three variables are unset. Any present
variable, including an empty value, opts in and must be complete and
valid: a missing path, malformed/zero limit, or failed open/write fails
closed before role code runs. Controls are pre-opened before any limit is
written, each value is written once, and the process then moves into the
delegated cgroup. Writes are non-transactional: a failure after an earlier
limit write leaves that limit applied, and a later Landlock or seccomp
failure leaves the cgroup limits and membership in place. Terminate the
failed worker and retry only with a fresh delegated cgroup rather than
reusing it or assuming rollback. Diagnostics never echo the configured
path or values. The supervisor receives the same contract at worker
startup; its optional empty network namespace is attempted by the
privileged pre-exec child and retried best-effort, while the supervisor
installs no Landlock domain because the exec'ed log child opens its sink
before installing its own role domain. Each log child remains responsible
for its Landlock confinement after sink setup.

The sandbox does not protect against same-UID sibling processes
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
from SDDL and grants the process user, local `SYSTEM` and the specific
container SID for a container worker. It excludes Everyone, Authenticated
Users and anonymous access. The pipe inherits no ACEs. For low-integrity or
container peers the mandatory label is applied after creation with
`SetSecurityInfo(..., LABEL_SECURITY_INFORMATION, ...)` on the first-instance
handle (which carries `WRITE_OWNER`), then read back before listening, rather
than depending on `SeSecurityPrivilege` for an object-creation SACL.

`SO_PEERCRED` has no Windows equivalent for a pipe; the server first reads one
bounded frame from the connected pipe, then obtains the client PID/session
with `GetNamedPipeClientProcessId`/`SessionId` and opens the identification
level client token with `OpenThreadToken(..., TOKEN_QUERY, TRUE, ...)`.
It requires the same user SID, low integrity and, when the role uses one, the
exact AppContainer SID plus session/container checks through `AcceptBound`.
It reverts before decoding the already-read role/nonce `WorkerHello` and
binding the role; a malformed frame or identity mismatch is rejected without a
protocol response and the timeout retains the last rejection. PID alone is
never treated as authorization.

`WindowsIsolation.cpp` is the single role authority. Storage, log, crypto,
reseed verifier and admin roles use a low-privilege AppContainer (no
`internetClient`); network uses a non-low-privilege AppContainer with
`internetClient`/`privateNetworkClientServer`; the supervisor uses a restricted
token because it spawns children. Spawn requires a suspended process, a
mandatory Job Object, `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` admitting only the
three NUL standard handles, `PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES` with
the LPAC all-applications opt-out for containers, mitigation policy where
available, and a random per-spawn pipe name. The worker entry pins stdio
to NUL and uses a read-only NUL handle for stdout/stderr or accepts validated
inherited non-console character-device handles when a low-integrity fresh
open of the unlabelled device is denied; stdio is never a worker log sink or
IPC channel. Any role/root/container mismatch
fails closed; no restricted-token fallback is allowed for a container role.
The log worker receives a duplicated append handle after peer binding;
fixed router files use the staged handle protocol. Canceled overlapped I/O is
drained before buffers are released and timeouts close the channel. No
undocumented ALPC API is used. `ncalrpc` remains an evaluated alternative, not
a second implementation.

On Windows the parent creates the staging file and publishes the four
fixed router files after a successful worker reply. Network, Crypto, Admin,
torrent and artifact workers remain pending backend integration; roles
without a backend fail closed with a typed refusal before creating an
AppContainer, pipe or process. Log, fixed-router-storage and ReseedVerifier
loops are wired. Windows spawn validates an absolute executable path without
NUL or device-namespace ambiguity; accepted pipes require the exact
AppContainer SID and matching LPAC status, and a failed peer SID lookup
rejects the channel. AppContainer path grants refuse reparse points.
Private reads pin the configured data directory and every intermediate
ancestor handle, including direct-leaf selectors, until the leaf read
completes. Runtime validation of
AppContainer/LPAC policy, service accounts, cross-user denial and per-operation
handle delegation requires manual validation; see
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
The optional [IRC session](../architecture/irc.md#android-session)
has a separate isolated UID with no document grant. It handles bounded
IRC messages. The user interface process retains the reviewed loopback
connection and can access conversation content. This split limits the
authority of the parser. It does not isolate a user from the chat server.
An isolated process would lose persisted URI grants, so SAF remains in
the same-UID broker. The manifest disables platform cleartext traffic
through a system-anchor-only network security config, excludes private
cloud/device-transfer backups, marks the foreground notification private
without timestamps and keeps PendingIntents explicit/immutable. About ->
Security status is a read-only UI view of these source/runtime flags and
the process/credential boundary; it exposes no keys. Process death and
independent recovery need device evidence. The Activity is not the router owner: `RouterService` is a
foreground service with `stopWithTask=false`, a persisted run intent
(`run_phase`/graceful deadline/generation) and a boot/package-replace
restart path. This layout is not a global Android privilege-separation boundary.

## Linux build headers and Landlock ABI

The compile-time Linux UAPI version and the running kernel's Landlock ABI are
independent. `LinuxSandbox.cpp` uses the stable two-u64 extensible ruleset
layout, with runtime-gated REFER/TRUNCATE/TCP rights and compile-time assertions
against constants and offsets exposed by installed headers. Missing base
Landlock headers produce an explicit sandbox-installation error. They never
convert requested confinement into success. UDP rights remain conditional on
available build-header declarations. Old/new header and kernel combinations
require manual validation; see [build diagnostics](../testing.md).

### Linux resource and descriptor hygiene

Linux workers now verify `PR_GET_NO_NEW_PRIVS`, effective/permitted/inheritable
capabilities, ambient capabilities and the inherited capability bounding set
before serving; a non-root process with an inherited bounding set is accepted
only with no-new-privs, while a privileged process must leave the bounding set
empty. Seccomp adds a bootstrap profile for network workers before
configuration parsing, denies io_uring/process-helper/mount/namespace family
calls, rejects contradictory network profiles and the x86_64 x32 ABI.
Seccomp restrictions are tracked as independent bits and a monotonic socket
scope so re-requesting a covered profile is a no-op while a stricter later
profile (for example local-only after a network bootstrap) is always applied.
Landlock uses the ABI-appropriate ruleset size and adds
signal/abstract-UNIX-socket scoping where available (preserving local syslog).
Vendor cgroup v2 controls (`memory.max`, `pids.max`, `cgroup.procs`) are
opt-in through `OPENI2PD_PRIVSEP_CGROUP`, `OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX`
and `OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX`. All three variables unset disables
wiring; any present variable, including empty, opts in and must be complete
and valid. The path must be an absolute non-root delegated cgroup v2
directory and the limits positive decimal values. Controls are pre-opened
via no-follow component traversal before any write and applied as a bounded
set; each control value must be written completely, and a failure after an
earlier control write leaves that limit in place rather than claiming
transactional rollback (terminate the worker and retry only with a fresh
delegated cgroup). No `cgroup.kill`, automatic subgroups or configuration
option is wired yet. Magic/controller probes report capability without
claiming enforcement. Worker spawn reserves an existing bounded ChildProcess slot
before nonce/socketpair/root setup and pins descriptors 0–5 while closing
unrelated descriptors with `close_range`/`closefrom`/bounded fallback.

### Core write migration inventory

The current core role still has external networking and persistence.
Migrate one artifact family at a time through the existing scoped writer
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

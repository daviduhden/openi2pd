---
name: openi2pd-linux-windows
description: Use when changing openi2pd Linux sandboxing or Windows local IPC, including seccomp, Landlock, capabilities, named pipes, DACLs, tokens, Jobs and Win32 console/service adapters, excluding the transport-neutral worker protocol and TUI presentation.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd Linux and Windows backends

Trace administratively requested stops into both Windows hosts. The
SCM dispatcher only posts control requests. `ServiceMain` owns status,
daemon lifecycle and the final persistence result. Keep the instance
alive through callbacks. Never block the dispatcher on a join or send
two `SERVICE_STOPPED` reports. In desktop mode check the daemon flag
with and without queued messages. Restore the original transit preference
only on a canceled graceful countdown. The desktop window procedure allows
`WM_QUERYENDSESSION` (`TRUE`) and on a committed `WM_ENDSESSION` requests one
immediate shutdown (`Daemon.RequestImmediateShutdown()`), closes the owner
window and lets `RunWin32App()` return to the single ordered `Daemon.stop()`
in the entry point; canceled queries and duplicate notifications do not close.
`DesktopSessionEnd` covers the pure state contract in
`test-win32-shutdown-deadline`. Review `test-win32-shutdown-deadline`,
`test-win32-com-contracts` and the static GUI and service guards together.

## Activate when

Use this skill for platform-specific IPC, sandbox and process mechanics on
Linux or Windows. Use `openi2pd-privsep` for the transport-neutral supervisor
contract and `openi2pd-tui` for console behavior; this skill owns the platform
adapter that implements them.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Never weaken a sandbox,
DACL or credential check to make a cross-platform build pass.

## Inspect first

- Linux: `privsep/LinuxSandbox.*`, `Channel.*`, `Worker.*`, `Supervisor.*`,
  `daemon/UnixDaemon.cpp`.
- Windows: `privsep/WindowsIpc.*`, `Worker.*`, `Supervisor.*`,
  `daemon/TuiServerWin32.cpp`, `tui/TuiWin32Ipc.*`,
  `tui/TerminalWin32.*`, `Win32/*`.
- [`../../../docs/security/windows-worker-ipc.md`](../../../docs/security/windows-worker-ipc.md),
  [`../../../docs/TUI-WINDOWS.md`](../../../docs/TUI-WINDOWS.md) and
  [`../../../docs/security/ipc-protocol.md`](../../../docs/security/ipc-protocol.md).
- The Linux/Windows conditional registration in `tests/CMakeLists.txt`.

## Reference sources

- [`../../../docs/security/windows-worker-ipc.md`](../../../docs/security/windows-worker-ipc.md)
  — transport, DACL/SDDL, peer identity, token/Job/AppContainer and limits.
- [`../../../docs/security/ipc-protocol.md`](../../../docs/security/ipc-protocol.md)
  — shared framing and failure behavior.
- [`../../../docs/TUI-WINDOWS.md`](../../../docs/TUI-WINDOWS.md) — Win32 console,
  named pipe, authorization and service-vs-interactive rules.
- [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md)
  — target capability matrix.
- [`references/platform-matrix.md`](references/platform-matrix.md) — platform
  mechanism and test map.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. the exact kernel/API mechanism and its failure path;
2. credential/peer identity checks and what happens on lookup failure;
3. descriptor/handle inheritance and closure;
4. sandbox application order and fallback behavior;
5. console/pipe lifecycle and cleanup;
6. platform-only tests and the manual workflow that runs them.

## Parallel implementation

- Linux and Windows backends are independent; do not let one agent edit both
  unless the change is a shared interface.
- Shared `privsep/Protocol.h`, `Channel.*`, `Worker.*` or
  `daemon/Daemon.*` changes require coordinator review.
- Keep Win32 console changes separate from service/DACL changes unless the
  same startup path is genuinely affected.
- Do not change a shared CMake condition from only one platform workstream.

## Conventions

### Linux

- Apply no-new-privs, capability/bounding-set drops, Landlock and seccomp in the
  documented order; fail closed if a requested layer cannot be applied.
- Use `pidfd`/waitpid ownership with one reaper; close descriptors on all
  paths.
- Do not add a broad `AF_INET` allowance to a UNIX-only worker.
- Keep namespace use optional and verified; no hidden dependency download.

### Windows

- Use message-mode local named pipes with a protected user/SYSTEM DACL,
  `PIPE_REJECT_REMOTE_CLIENTS` and peer SID/session checks. Worker startup
  delegates exactly three NUL standard handles through an explicit HANDLE_LIST;
  general handle inheritance remains forbidden.
- Spawn workers suspended, assign the Job Object/restricted token as designed,
  then resume. Treat AppContainer/LPAC probing as fail-closed.
- Keep pipe names local and derived from configuration; do not expose a
  network endpoint.
- Preserve console/VT behavior and clean up handles on service stop and
  interactive exit.
- Avoid `RemoveDirectoryA` macro collisions; use unambiguous names/APIs.
- Private files created by shared filesystem helpers require a protected DACL
  containing only the effective user and SYSTEM, non-inheritable handles and
  reparse-point rejection. Do not treat POSIX mode bits or an inherited
  datadir ACL as the Windows equivalent.

## Optional application adapters (Windows)

Optional mail/IRC clients use `applications/{LocalSocket,PrivateStorage,ConsoleRuntime,CredentialStore,PlatformCapabilities}.*`
and the named-pipe route guard without linking router archives. The Windows
TUI pipe is bounded to eight concurrent clients; keep the protected DACL,
`PIPE_REJECT_REMOTE_CLIENTS` and first-live-instance squatter guard. Private
directories pin non-reparse ancestors and require persistent NTFS ACLs;
created files use protected user/SYSTEM DACLs. Windows OpenPGP currently runs
in the mail process; OTR uses a dynamic same-toolchain provider. ReactOS is
experimental/fail-closed and FreeDOS is blocked; see `openi2pd-portability`.

## Known issues and decisions

- Protocol v7 adds the Unix router-storage fixed-file read family
  (`RouterStorageReadRequest` 46 / `RouterStorageReadReply` 47, 9-byte and
  14+32768-byte ceilings, no descriptors, generation/file-id echo). Linux
  installs `InstallRouterPersistenceReader` before router initialization and
  clears it before stopping the worker; a missing reader with delegated
  storage or signer configuration fails closed. The Unix reader accepts only
  fixed leaves 1..4, rejects links/non-regular/wrong-owner/oversized files
  before reading and scrubs buffers; Windows keeps the supervisor's own
  fixed-file `ReadRouterFile` path, not the v7 Unix frame.
- Linux `privsep.routersigner` requires delegated router storage in
  foreground, no-family, default-network mode. A failed/stopped worker is
  retired immediately with a bounded `Stop(500)` and `Disown()` fallback so
  the child is reaped and no stale owned pid remains; `RouterSignerWorkerPid`
  and `WorkerPid()` are diagnostics only, never readiness.
- I2PControl delegated storage uses `StorageArtifact::I2PControlCredential`
  kind 14 (`i2pcontrol.passwd`, max 1024, atomic private replace) and
  private input class 21 through `ReadPrivateInput`/`PrivateInputReply`.
  The worker's `I2P0` absence marker is synthesized only for ENOENT at that
  leaf and an existing file containing `I2P0` must be rejected; read buffers
  are cleansed and malformed/refused artifacts fail startup.
- Windows storage worker tests must exercise the fixed-file read transaction
  through the production supervisor and verify no replay/fallback after a
  malformed or timed-out reply; Linux transfer sessions use the same
  absolute deadline and descriptor-free authorization rules.

For the Windows SU3 worker, keep `WindowsWorkerRole::ReseedVerifier`
and its portable isolation mapping paired with the dedicated LPAC
profile. Confirm the supervisor performs no concurrent pump during a
batch. Trace `ReseedNext` through the final count acknowledgement in
`privsep/ReseedVerifier.cpp`, including the empty and refused cases.
The pipe test exercises a refusal and a bad close. It cannot establish
that the crypto provider starts inside an LPAC. Require separate
authenticated child-startup evidence with the installed provider.

The Windows log worker uses an append-only write-through handle.
Keep the ordered record, Ping and matching empty Pong on one pipe
under one deadline. IDs 1 and 2 belong to setup. A late reply
cannot confirm delivery on another channel. Classify ambiguity
separately from rejection and never replay an unconfirmed record.
When the byte budget is capped, the worker must answer the barrier
Ping with typed `Error(LogRecord, Busy)` instead of exiting; the
supervisor counts a drop and keeps the log worker Ready.

For Clang64 unused private fields, inspect the platform guard on
acquisition as well as transfer and destruction. In `PieceScratch`,
direct descriptor ownership is confined to Linux and OpenBSD. Keep
the worker handle independent of that guard so delegated requests
remain available without a local file descriptor.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main).
For PID lock review, check descriptor ownership, link count and inode
before modifying a prior file. Include a crash followed by restart in
the isolated Linux recovery lane. For Windows, verify signed executables
before archiving and preserve unrelated files on uninstall.

For hash-named cache discovery, use `HashedStorage::MatchesPath`.
Windows may enumerate `pB` for `pb` because both names address one
directory. Allow that single ASCII shard-letter difference only for
equivalent non-reparse directories. Keep the root, prefix and base64
leaf exact. Exercise this with a deterministic lowercase first letter,
including on Windows directories where both spellings can coexist.

Use `libi2pd/PrivateInput.h` for preinstalled private leaves under
trusted data-directory ancestors. Validate the name before calling
`i2p::fs::ReadPrivateLeaf` and consume the view synchronously. Its Windows
leaf check does not attest ancestor ACLs. The client header is an alias.

For a child under the UDP seccomp seal, stderr writes can fail. The
parent must retain the named probe, wait status, signal and shared
operation number. Keep filter construction and cleanup free of heap
dependencies. A phase marker alone cannot attribute a sanitizer abort.
For a sealed fork probe, compare the pre-seal and post-seal
`sigaltstack` query before reporting the result. Clang instruments
`_exit` as a no-return call, and LLVM 23.1.8 compiler-rt
`asan_posix.cpp::PlatformUnpoisonStacks` requires that query to
succeed. Keep the seal and the probe instrumented. After the probe
returns, use the allowed `exit_group` syscall in the forked child
and verify the final shared phase and exit code independently.
This fixture exit is not a replacement for daemon worker teardown.

Distinguish logger queue overflow from failed Windows IPC submissions.
`log.worker.dropped` counts the latter across supervisor replacements.
A successful send is not a disk acknowledgement. Keep the two counters
independent in `test-log-lifecycle` and never replay an ambiguous send.

- For each PageHeap parent image, check the standalone arming marker in
  its own CDB log after installing the exception filters. The echoed
  command is prefixed by the debugger prompt and does not witness execution.

- Compare console startup in the authority-free supervisor fixture.
  Both console modes share the same image, restricted token, Job and
  standard handle allowlist. Correlate debugger exits by the logged
  PID and retain the baseline status. A denied console-host child
  beside a subsystem attach failure is evidence for the comparison;
  it does not establish the internal initializer's cause.
  In child-following CDB, retain the first arming stop and change
  only subsequent loader initial breakpoints to notification.

After changing collector exit handling, inspect exact-run events before
calling a nonzero debugger exit a collector bug. An authority-free parent
can itself exit 1 after its worker fails. Deferred KERNELBASE symbols do
not prove a PDB; request fixed-module symbol loading without /i while
retaining the original probe deadline, containment and failure assertions.


A final process-exit debugger handler must not resume when no debuggee
remains. A closed sxn notification with the exit marker and last event
retains evidence without that resume. Capture KERNELBASE module identity
on its load event, before initializer failure unloads it; this does not
identify the failing internal operation or justify relaxing containment.


Loader snaps naming KERNELBASE DLL_PROCESS_ATTACH narrows the failure to
an initializer, not to an API or sandbox rule. Correlate each process ID and
exact module image before relating a conhost denial to worker startup. A
final debugger go with no runnable process is collector status, not the
worker exit; retain both without removing containment to change results.


- Interpret loader return addresses against matching OS PDBs and retained
  module identity. A local-only symbol path may resolve nearest exports,
  which cannot identify the failing initializer. CREATE_NO_WINDOW and a
  correlated conhost failure are independent observations, not proof of a
  startup correction. Match both exit records before selecting the console
  mode. Detached workers still require three usable NUL handles and the
  live worker must complete its authenticated handshake in CI. Keep
  diagnostic network lookups deadline-bounded.

- A suspended child exists before fallback Job assignment. Closing process
  handles is not termination: guard the entire post-CreateProcess interval,
  including nonce copies and allocating error construction. Retire through
  allocation-free bounded cleanup before handle owners unwind; release the
  guard only after successful resume/publication. This exception-safety fix
  does not attribute an unrelated native initializer exit.


- Initializer probes share contained process creation with production but
  use a closed, authority-free command line. The supervisor fixture's
  diagnostic parent must return before normal worker tests; otherwise CDB
  child tracing could record authenticated bootstrap arguments. Keep token,
  Job limits and mitigations unchanged. Job memory peaks alone do not prove
  why initialization failed, and commit limits do not imply job termination.

- STARTF_USESTDHANDLES transfers usable handles only with matching Win32
  inheritance settings. Delegate worker NUL handles through an explicit
  HANDLE_LIST on every spawn attempt, including job-attribute fallback;
  keep its backing array alive until process creation. Inspect startup
  handles before child stdio replacement can mask invalid parent values.
  A corrected handle contract does not attribute a pre-authentication DLL
  initializer failure without child evidence. A ConPTY test observer under
  redirected CTest stdout/stderr must set `STARTF_USESTDHANDLES` with null
  handles so the kernel does not duplicate the redirected pipes; let ConPTY
  supply the pseudo console standard handles.

- A worker exit before authentication, failed Ping or failed replacement is
  a failed live regression, not a generic capability skip. Only a directly
  observed native denial with matching topology may grant a fixture skip.
  Run the live lifecycle even if a separate Job backstop is denied; its
  failure takes precedence. Preserve cleanup and handle-count checks on
  every outcome. Nested UI reduction alone does not explain loader failure.

- Windows Until APIs retain one absolute deadline through accept, hello,
  send/read, typed refusals and graceful/forced shutdown. DWORD wrappers
  convert once; INFINITE is an explicit max-time-point sentinel and finite
  waits cap below it. Cancellation must still reap OVERLAPPED state after
  timeout; cleanup and supervisor lifecycle-lock admission are not a strict
  whole-call wall-clock guarantee. Preserve expired-read/reuse regressions.
- Endpoint refusal writes share the enclosing receive's remaining deadline.
  Keep the separate 250 ms refusal cap only when it is smaller, including
  infinite receives; a timeout-zero receive must not wait on a full reply
  queue. Cover both malformed framing and forbidden descriptors with a
  saturated reverse direction, and use source contracts for exact budget
  arithmetic rather than fragile scheduler-tight elapsed assertions.
- Authenticate nonempty seqpacket records before Decode and endpoint
  refusals. An attributable malformed frame is not yet an identified peer;
  sending Error or charging the violation budget before SCM_CREDENTIALS
  would let a rejected identity affect the serving endpoint. Retain FD
  cleanup on rejection and test silent wrong-identity faults followed by
  authenticated recovery, including forbidden descriptors.
- Linux seqpacket EOF can report POLLIN with hangup and recvmsg zero without
  SCM_CREDENTIALS. After rejecting ancillary/descriptor faults, classify
  terminal zero reads before authenticating live empty records. Nonempty
  buffered frames still require authentication before a later EOF; cover
  buffered success, wrong identity plus close and empty-record close.
- Malformed-frame fixtures must derive unknown types from the shared
  registry boundary, not a formerly unused numeric operation. Raw channels
  accept registered framing without endpoint payload authorization; test
  those layers separately and retain zero and upper wire-value rejection.
- A Windows heap exception after a test's completion marker may come from
  process teardown rather than that test's parser. PageHeap traced the
  profile callback-list free through NetDb::Stop and its static destructor.
  The profile runtime is constructed before NetDb, transport, tunnel and
  router owners finish construction, so it is destroyed after their cleanup.
  Keep the capture-release regression; neither skipping shutdown nor leaking
  the list repairs a cross-translation-unit destruction-order defect.
  A cached profile may outlive NetDb itself, so its recycler deleter retains
  shared pool authority. Clearing a cache alone cannot protect independent
  external owners; test their final release after the allocating NetDb dies.
- Proxy configuration may include credentials even when parsing fails.
  Transport diagnostics report only the rejected operation or scheme class,
  never the configured URL operand. Review sibling proxy branches together.

- PeerExpectation.configured selects explicit topology checks. A default
  expectation defers sender authentication to Receive's kernel credential
  path; its standalone predicate deliberately accepts synthetic arguments.
  Keep configured UID/GID rejection tests separate from this legacy path,
  and use designated fields rather than ambiguous trailing booleans.
- A failed wait on overlapped I/O does not release the kernel's ownership
  of the OVERLAPPED structure or data buffer. Capture the wait error before
  cancelling, then use blocking GetOverlappedResult to reap the operation
  before returning that original error. CancelIoEx returning ERROR_NOT_FOUND
  is a completion race, not permission to release pending stack storage.
  Review timeout and WAIT_FAILED branches together across pipe helpers.
- Accepted Windows pipe candidates own non-inheritable duplicates of the
  listener handle. Terminal decode/read failures may close a candidate,
  while the original listener stays valid for rejection and re-arm. Close
  the original without disconnecting only after authenticated admission;
  never wrap one HANDLE value in two owning objects and then attempt to
  repair a close with Release(). Pin malformed framing followed by a real
  WorkerHello on the same listener, not only wrong-role/nonce refusals.
- Windows worker admission shares one absolute deadline across listener
  waits, the bounded WorkerHello read, peer inspection and rejection backoff.
  Read the first message before calling `ImpersonateNamedPipeClient`; named
  pipe impersonation adopts the context of the last message read, and
  `OpenThreadToken` must use `OpenAsSelf=TRUE` for an identification-level
  client token while requesting only `TOKEN_QUERY`. Recompute the remaining
  budget, close an expired candidate before disarming the retained listener,
  and retain the last rejection in a timeout diagnostic. Connect retries must
  also cap their post-WaitNamedPipe backoff. A local timeout per phase would
  silently extend the caller's total allowance; test deadline propagation
  without relying on tight scheduler timing.
- A Windows test must not dereference `SupervisorStatus::Get()` (or any
  `std::optional`) without a check; the shared assertion helper keeps checks live but
  an empty optional is undefined behaviour. Use one checked accessor.
  `test-win32-shutdown-deadline` belongs in the MSVC target and `-R` lists.
- Configured I2PControl must fail the daemon start on POSIX (`ThrowFatal` has
  no throw function there) and on an unusable certificate/key pair; Android's
  lifecycle helper owns the single rollback stop. `SIGINT` drain goes through
  `BeginGracefulShutdown()` so `ADMIN SHUTDOWN CANCEL` restores the recorded
  transit policy.
- The GUI image may reach main or WinMain. Both must convert the complete
  GetCommandLineW argument vector and enter the shared parser before daemon
  state. A separate raw flag scan bypassed credential validation; it was
  removed. Keep inherited handles only, no AttachConsole or CRT-global
  fallback. Own CommandLineToArgvW storage across conversion exceptions,
  validate both UTF-8 conversion passes and retain argv's trailing null.
  An empty-output hang does not prove WinMain or application main was skipped.
  Set SetLastError(NO_ERROR) before GetFileType, which does not clear it.
- `CreateProcessW` may rewrite the mutable command-line buffer: build a fresh
  one per attempt. Containment is unconditional; refuse a policy without a
  Job Object and an invalid job handle.
- `UpdateProcThreadAttribute` stores a pointer: every value must live until
  `CreateProcess` returns. AppContainer profile SIDs are `FreeSid`-owned.
  A nested job cannot set UI limits; keep containment/resource limits, drop
  only UI restrictions, and retry without `JOB_LIST` once for a rejected job.
- Route Windows worker children through an explicit minimal
  `SystemDrive`/`SystemRoot`/`windir` environment and system working
  directory; never inherit the launcher environment or CWD. MSYS2 tests
  must stage the toolchain DLL closure beside their executables because the
  minimal environment intentionally has no `PATH`. The staging checker
  ignores unresolved `api-ms-win-*`/`ext-ms-win-*` API-set entries just as
  its PE import pass does, but fails on every other unresolved loader entry
  or malformed `ldd` line. The MSYS2 base environment may lack diffutils
  `cmp`; compare staged copies with `sha256sum` and place `sed -n` before
  `-e` expressions so the staging helper works in the CI shell. Repeated
  staging passes resolve already-copied DLLs beside an executable; require
  them to match `/clang64/bin/<name>` before restaging from the toolchain
  source so the second pass does not reject its own first-pass output. The
  startup-probe fixture returns distinct exit numbers for argument, handle
  and minimal-environment checks and prints the child status before its
  assertion so failures remain diagnosable through the NUL standard handles.
- Restricted worker tokens delete every parent privilege except the enabled
  benign `SeChangeNotifyPrivilege`, which Windows named-pipe `CreateFile`
  requires; reject any other retained privilege. They are validated by
  effective privileges, disabled/deny-only administrative groups, restricting
  SIDs, low integrity and the default DACL, not `TokenElevation`: `LUA_TOKEN`
  created from an elevated parent may retain `TokenElevation=1`. AppContainer
  capability SIDs must be
  an exact enabled, non-deny-only set. Pipe DACLs must parse and canonicalize
  SIDs and reject broad groups/capability SIDs parsed by SID, not only text.
  `CreateRestrictedToken` requires the `Attributes` members of
  `SidsToRestrict` to be zero; restricting SIDs are enabled by the API for
  access checks, and the resulting token is validated through its token
  information rather than by presetting attributes. Include Everyone and
  Restricted Code alongside the user and Builtin Users: the Windows loader
  needs them to open the world-readable `\KnownDlls` namespace, otherwise a
  low-integrity child exits with `0xC0000022` (STATUS_ACCESS_DENIED) before
  main; private pipe and default DACLs still exclude both SIDs. `RunWindowsWorker`
  pins stdio to NUL without retaining a terminal or service pipe; when a
  low-integrity write-up open of unlabelled `\Device\Null` is denied, use a
  read-only NUL handle, and when any fresh open is denied accept the
  supervisor's inherited handles only after validating all three as
  non-console character-device handles. Never weaken the integrity level.
- `AcceptBound()` requires the expected container for every AppContainer
  role, rejects a container for restricted-token roles and requires the peer
  low-integrity level. `AcceptBoundTestPeer()` is an explicit test-only
  same-process seam that skips only those spawn checks; never use it in
  production. Fixed router storage requires a protected directory DACL
  (`SE_DACL_PROTECTED`); update fixtures with private directory creation and
  document operator ACL preparation.
- Linux seccomp restrictions are tracked as independent bits plus a
  monotonic socket scope, not enum order; a network bootstrap must not
  suppress a later local-only/profile request. Cgroup-v2 paths reject `/`
  and all-slash aliases, control values are single complete writes, and
  failure after an earlier limit write is documented as non-transactional.
  `SO_ACCEPTCONN` can be unsupported on Darwin/NetBSD; fall back to a
  connected AF_UNIX peer proof rather than treating the getsockopt error as
  a listener.
- macOS credential protection reports `BLOCKED_BY_PLATFORM` until a
  validated Keychain/native adapter exists; keep mail/IRC secrets memory-only
  and do not infer support from source portability.

- `i2pd` is a GUI-subsystem (`WIN32`) executable. A headless CTest launch can
  block with no console; bound the wait and use the exit status, and keep man
  pages installed for the Windows components.
- A server-side rejection may race the client write (`ERROR_NO_DATA`); do not
  treat that as a channel defect or read an unauthenticated frame to avoid it.

- `AtomicWritePrivate` gives POSIX staging mode 0600 and Windows staging a
  protected effective-user/SYSTEM DACL, with reparse-target rejection and
  write-through replacement. Win32 pathname traversal retains a hostile-parent
  TOCTOU window; certificate and key replacements are individually atomic, not
  a two-file transaction. Platform CI must exercise DACL/reparse behavior.

- Linux build-header age and runtime Landlock ABI are independent. The sandbox
  uses the stable extensible two-u64 ruleset layout and runtime-gated rights,
  with compile-time checks against available UAPI declarations. Absent base
  Landlock headers reject sandbox installation rather than bypass it.
- Storage sources include `<stdio.h>` for POSIX `renameat`; do not depend on
  `<filesystem>` or string headers to declare it on another libc.
- Publish a Windows supervisor only after its single Start call succeeds.
  The log consumer serializes delivery and restart polling. Stop the logger
  before releasing the supervisor. Raw channel getters remain unsuitable
  for concurrent monitoring.
- Linux storage/log boundaries exist; network/router/verifier workers and
  complete storage authority remain pending. OpenBSD-only inherited-root roles
  are rejected on Linux.
- The Unix TUI now uses `std::jthread`; the Windows TUI still uses its own
  thread and stop event. Keep both backends behaviorally aligned.
- Cross-user, AppContainer, WFP and Windows service runtime tests remain
  pending.

- Linux `SO_PEERCRED` is the socket creator, not the live peer. After a root
  core drops a worker to `privsep.user`, per-frame `SCM_CREDENTIALS` must be
  checked against a spawner-set `PeerExpectation` (uid/gid/pid, root-parent
  allowance), never against `SO_PEERCRED`. The core binds the direct child pid;
  a worker accepts its own uid or uid 0; an adopted broker socket is uid-bound
  and must have an empty receive queue.
- Capability teardown has two stages in the forked child: `PR_SET_NO_NEW_PRIVS`
  and ambient/bounding clear while still privileged (keep effective/permitted
  for setgid/setuid), then gid/uid drop, then `capset(0)` + `capget` verify and
  exec. The whole teardown after the drop is an EPERM no-op; never tolerate it
  when euid 0.
- Storage seccomp denies `connect`/`bind`/`listen`/`accept*`/`sendto`/`execve*`/
  `fork`/`clone`, not only `socket`/`socketpair`; Landlock handles `EXECUTE`
  without granting it; `Storage` restricts reads to the delegated root. The
  socket/capability lockdown is installed before the configure frame.
- The network namespace is best-effort pre-exec (`CAP_SYS_ADMIN`) and seccomp is
  the mandatory boundary; the pre-exec role table includes Supervisor, while
  `ApplyLinuxSupervisorSandbox` requests the namespace mainly as a best-effort
  post-exec retry. Optional cgroup-v2 wiring reads
  `OPENI2PD_PRIVSEP_CGROUP`, `_MEMORY_MAX` and `_PIDS_MAX`: all three
  completely unset disables it, while any present variable (including empty)
  must form a complete valid absolute non-root delegated cgroup2 path with
  positive decimal limits and fails closed otherwise; diagnostics never echo
  configured values. Worker profiles apply cgroup limits after capability drop
  and before Landlock/seccomp. The supervisor bootstrap applies namespace,
  capability drop, cgroup limits and its AF_UNIX socket filter before launching
  children and makes no Landlock/read-confinement claim (each exec'ed child
  opens its sink then installs its own role domain). Cgroup writes are
  non-transactional: a later Landlock/seccomp/socket-filter failure leaves
  limits and membership applied, so terminate the worker and retry only with a
  fresh delegated cgroup. A global admission cap remains open.

- Windows transport is a message-mode Named Pipe with a protected DACL, a
  per-spawn random name and `FILE_FLAG_FIRST_PIPE_INSTANCE`. Apply the
  low-integrity mandatory label after creation with
  `SetSecurityInfo(..., LABEL_SECURITY_INFORMATION, ...)` on that first handle:
  its flag also grants `WRITE_OWNER`, while an object-creation SACL needs
  `SeSecurityPrivilege` and may be ignored. Read the mandatory label back
  with `GetSecurityInfo` before publishing the listener. `ncalrpc`/MIDL and
  raw ALPC/`Nt*` port APIs are rejected; do not introduce them.
- A worker proves its spawn with `WorkerHello` (protocol v5: role + 32-byte
  nonce) after `ConnectBound`; the server first reads that bounded first frame
  from the pipe, then impersonates the client and checks user SID,
  PID/session, integrity, AppContainer SID and the already-read role/nonce
  before binding the role. Decode no other frame before identity validation.
  `Accept()` is test-only; the nonce is not a secret on the command line.
- `AcceptBound()` consumes the initial `WorkerHello` before binding the
  accepted channel as the core endpoint. Reject any later `WorkerHello` there;
  send its typed `Error` response through the narrow reply-direction exception
  while keeping ordinary core sends request-direction only. A first-frame
  read, parse or identity failure closes the candidate without a protocol
  response and re-arms the listener.
- Keep IPC test expectations aligned with that endpoint orientation:
  `AcceptBound()` returns the core side, which receives worker replies such as
  `Pong` and storage replies. Bind the connecting peer with `SetRole()` when a
  test needs to exercise the worker's request-only receive policy.
- `WindowsIsolation.cpp` is the role authority: storage/log/crypto/admin are
  low-privilege AppContainers with no `internetClient`; network has Internet
  capability and no write root; supervisor uses a restricted token. Never
  grant Everyone/ALL APPLICATION PACKAGES. Keep directory ACL mutation
  outside worker launch. Fail closed when LPAC cannot start.
- Spawn is suspended with only preopened NUL std handles in an explicit
  inheritance list, Job-List + security-capabilities attributes, Job limits
  and mitigations. Stop terminates the Job Object within a budget. A
  completed-during-cancel record must be delivered; a timed-out write closes.
- Windows file logging duplicates an append-only capability after AcceptBound.
  Check the file identity and link count in WindowsLogSink and require
  Ping/Pong before publishing Ready. Keep the parent handle across restarts.
  The in-process duplicate test does not validate LPAC or service startup.
- WindowsRouterRead shares the write request counter and one authenticated
  generation. Distinguish an unavailable reader from a missing leaf and an
  empty output span from an empty file. The span requests metadata with
  no data access or mapping. Only a pinned parent lookup returning
  ERROR_FILE_NOT_FOUND plus a worker acknowledgement may report absence.
  Test a denied DuplicateHandle and lost reply with unchanged caller data.
  Review RouterContext::Load probes as well as key reads and RouterInfo.
- WindowsRouterWrite has two process-local objects. Keep the staging file
  and read-only input mapping alive through the correlated reply, revoke
  admission on unwind and terminate the Job after ambiguous transfers.
  Cover independent roots, lost acknowledgement and stale request rejection
  in test-privsep-windows-ipc. The parent still creates and publishes the
  fixed slot, so the daemon retains filesystem authority.

- The Windows TUI installs a console control handler for Ctrl-C/Break, close,
  logoff and shutdown; it only sets the TUI stop flag and the normal shutdown
  restores console modes. The daemon itself must remain independent of any
  terminal; no console allocation or input read belongs in the router process.
- Desktop router Windows session end is a separate router lifecycle path:
  `Win32/Win32App.*` returns `TRUE` for `WM_QUERYENDSESSION` without tearing
  down, and only committed `WM_ENDSESSION` (`wParam != 0`) requests one
  `Daemon.RequestImmediateShutdown()` plus window close so `RunWin32App()`
  returns to the entry point's single ordered `Daemon.stop()`. Canceled
  session end and duplicate committed messages are no-ops; `DesktopSessionEnd`
  is covered by `test-win32-shutdown-deadline`. Keep runtime logoff/shutdown
  validation pending manual Windows CI.


- The Windows worker handshake nonce is transported as `std::wstring` hex
  (`EncodeWindowsWorkerNonce`, `SpawnWindowsWorker`, `AcceptBound`). Tests and
  callers must keep the wide value; narrowing it back to `std::string` makes
  `AcceptBound` ill-formed. `DecodeWindowsWorkerNonce` takes the narrow ASCII
  hex, so a test helper may narrow explicitly for decoding only.
- Boost.Asio `basic_socket::native_handle()` is non-const; the local-control
  peer-credential overload must receive a mutable accepted socket even though
  the generic no-op overload can accept a const socket.


- `privsep/Worker.h` is included by the Windows daemon even though
  `ChildProcess` is POSIX-only. Do not declare POSIX-only `pid_t` fields
  unguarded: use the `worker_pid_t` alias (`int` on Windows, `pid_t`
  elsewhere) and guard `<sys/types.h>` (`CE-007`).


- MSVC reports C4996 for `getenv`, `strerror` and `_wopen`, plus C4244/C4267
  for narrowing conversions. Use `_dupenv_s`, `std::generic_category().message`
  and `_wsopen_s` with `_SH_DENYNO`; cast only after the existing bound check.
  Do not add `_CRT_SECURE_NO_WARNINGS` to hide the family wholesale.


- `WindowsChannel` direction checks must allow the typed `Error` reply in
  both directions: the core emits it for an attributable refusal of a worker
  frame. Keep requests core-to-worker and ordinary replies worker-to-core;
  test both directions. `WindowsWorkerSupervisor::Start` must validate a
  delegated write root before creating an AppContainer, otherwise a
  fail-closed test leaves one-time profile/runtime handles.
- Linux log workers use a preopened append-only sink or local syslog.
  The only new read allowed by the Landlock profile is an existing regular
  `/etc/localtime`. FileLog denies socket creation and truncation. Preserve
  the log supervisor's AF_UNIX filter across exec and the descriptor-only
  torrent sizing path. Check required Landlock rights at runtime.
- `WindowsWorkerSupervisor` no longer returns a raw channel pointer. Use
  `ChannelSnapshot()`, serialized `SendUntil`/`ReceiveUntil`/`CloseChannel`
  and snapshot accessors; `Start()` is single-use and serialized by
  `m_LifecycleMutex` with `Stop()`. Retired channels must not be touched.
  Daemon-owned log/storage supervisors use opt-in `StartMonitor()`, a
  single-use joinable monitor thread refused for the one-shot reseed
  verifier, joined under `m_MonitorMutex` before lifecycle/container/pipe
  reset (lock order monitor -> lifecycle; monitor never takes monitor mutex
  or calls Stop); `IsMonitorRunning()` exposes its state.
- Capability matrix: `NETWORK_CAPABILITIES` includes `FdPassSend` for the
  Linux stream relay and no `FdPassReceive`; `ProcessRole::Admin` is an
  explicit IPC-only row mapped from Windows admin workers. Preserve the
  legacy core network+write gap until the core lockdown slice.

- Windows `ConnectBound` must query the named-pipe server PID/session
  directly rather than opening the supervisor token from a low-privilege
  worker. The named-pipe receive buffer is exactly the maximum frame size;
  synchronous write/read failures and failed typed refusals close the
  channel. Linux network/stream workers validate canonical addresses,
  handle idle timeouts without exiting, and answer unauthorized/duplicate
  configuration with bounded typed refusals while preserving generation and
  descriptor fencing.
- Linux daemonization must not occur after process-owned storage workers
  have been spawned; their PID/wait authority would leave the final daemon.
  The Linux supervisor still lacks a live network/write sandbox, and
  OpenBSD/Windows close-on-exec and descriptor ownership rules remain
  platform-specific review points.
- The Linux stream-worker seccomp profile must allow descriptor-metadata
  syscalls (`fstat`/`newfstatat`) because
  `Channel::ValidateRegistryDescriptor()` checks anonymous socketpair
  metadata before `StreamSession` SCM_RIGHTS handoff. Keep those calls out
  of the descriptor-free datagram profile and do not widen the allowlist to
  opens, path operations, new sockets or unexpected connects.

- Windows Session 0 is a valid service session, not an error sentinel:
  `CurrentProcessSessionId()` distinguishes lookup failure, `AcceptBound`/
  spawn/parser accept explicit session 0, and peer-session lookup failure
  fails closed. On Unix, `ECHILD` is not confirmed reap authority without a
  pidfd exit indication; retain `HasLostWaitAuthority()` state and do not
  signal numeric PIDs afterward. `daemon/Daemon.cpp` rejects daemonization
  when init-time router/data-storage workers are configured.

## Do not

- Do not compile, configure, build, run CTest, sanitizers, console/pipe
  tests, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare compile-free checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not lower DACL protection, disable peer checks, inherit arbitrary handles
  or fall back to a weaker transport.
- Do not add a service that runs the TUI, a second router instance or an
  auto-start trigger.
- Do not claim Windows/Linux runtime validation from a cross-compile or static
  review.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Linux: `test-privsep-linux-ipc`, `test-privsep-linux-sandbox`,
  `test-privsep-log`, with `ipc;security;platform` labels; ASan/UBSan and TSan
  where relevant.
- Windows: `test-privsep-windows-ipc`, `test-tui-win32-pipe`,
  `test-tui-terminal`, `test-win32-shutdown-deadline`, `test-win32-com-contracts`,
  `test-application-platform` and the optional-client fixtures `test-mail`,
  `test-mail-imap`, `test-mail-pgp-mime`, `test-irc-protocol`,
  `test-irc-session`, `test-irc-workspace`, `test-irc-tunnel`; build both
  MSYS2/Clang64 and MSVC jobs as applicable.
- Keep platform-only tests registered only on their host.
- Prepare explicit denial cases: wrong SID/session, bad DACL, inherited handle,
  unavailable namespace, seccomp denial and AppContainer failure.
- Record results as pending until the manual Windows/Linux jobs pass.

- Windows token helpers must not share a name with a `TOKEN_INFORMATION_CLASS`
  enumerator (`TokenAppContainerSid`, `TokenIntegrityLevel`). Unqualified
  lookup inside the helper selects the function itself and the
  `GetTokenInformation` call fails to compile; qualify the enumerator with
  `::` or rename the helper.
- Asio's `remote_endpoint(error_code)` and `native_handle()` are non-const.
  A peer-identity helper that calls them must take a mutable socket reference;
  the caller normally already owns a mutable session socket.
- `privsep/Channel.cpp` consumes `struct ucred`, `SO_PASSCRED` and
  `SCM_CREDENTIALS`; define `_GNU_SOURCE` in the translation unit as
  `Worker.cpp` does, rather than relying on libstdc++ to predefine it.

## Tracking

Use `PRIVSEP`/M plus platform IDs. Record mechanism, sandbox order, credential
checks, fallback behavior, tests and the exact CI lane. Update
`docs/security/windows-worker-ipc.md` or the Linux/IPC document when behavior
changes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Platform mechanism matrix](references/platform-matrix.md)
- [Windows worker IPC](../../../docs/security/windows-worker-ipc.md)
- [Internal IPC protocol](../../../docs/security/ipc-protocol.md)
- [Global policy](../../../AGENTS.md)

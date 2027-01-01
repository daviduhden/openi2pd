<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: windows worker ipc.

Documents project documentation.

-->

# Windows worker IPC and process policy

**Status: statically reviewed with manual Windows CI evidence for 4.3.0.**
The 4.3.0 Windows MSVC, MSYS2 Clang64, compiled-manual and install lanes
passed on commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` in
[run 53074728533](https://github.com/daviduhden/openi2pd/actions/runs/53074728533),
including the authenticated restricted-token live worker. No service-account,
cross-user, AppContainer/LPAC, Job Object or kernel-ACL enforcement claim is
made by this document.

## Transport choice

The worker transport uses a **local message-mode Named Pipe**:

- `\\.\pipe\openi2pd-worker-<16 hex digits>`; the endpoint is hashed, not
  opened verbatim;
- `PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE`;
- `PIPE_REJECT_REMOTE_CLIENTS`;
- `FILE_FLAG_FIRST_PIPE_INSTANCE`;
- one instance and bounded 64 KiB buffers;
- overlapped `ReadFile`/`WriteFile` with an absolute deadline;
- the common `Protocol.h` frame is carried as one pipe message.

`ncalrpc` with `RPC_C_AUTHN_WINNT` is a valid alternative, but this tree does
not depend on an RPC IDL or an undocumented ALPC interface for worker IPC.
Named Pipes were chosen because the existing versioned frame and operation
allowlists remain unchanged across Linux, OpenBSD and Windows. No TCP or SMB
endpoint is used.

## DACL and SDDL

`WindowsServer::Create` builds an SDDL descriptor equivalent to:

```text
D:P(A;;GA;;;<process-user-SID>)(A;;GA;;;SY)
```

`D:P` marks the DACL protected, so parent inheritance cannot broaden it. The
DACL contains only the process user and local `SYSTEM`; there is no
`Everyone`, `Authenticated Users` or anonymous ACE. The pipe is created with
`bInheritHandle = FALSE`.

The pipe is not a cross-user administration endpoint. If a service runs as
`LocalSystem`, an interactive user cannot connect unless the deployment grants
that principal explicitly. Do not replace this with a `NULL` DACL or
`Everyone`.

## Authentication and authorization

- After `ConnectNamedPipe`, the server reads one bounded frame from the
  accepted pipe before impersonating the client: `ImpersonateNamedPipeClient`
  adopts the security context of the last message read from the pipe. The
  frame is decoded only as a `WorkerHello`; malformed or oversized frames close
  the candidate without dispatch or response.
- The server then obtains the client process ID and session ID, impersonates
  the client at the client-granted identification level, and opens the thread
  token with `OpenAsSelf=TRUE` and `TOKEN_QUERY` so the identification-level
  token is queryable without granting impersonation authority. It reads
  `TokenUser`/`TokenIsAppContainer`/`TokenAppContainerSid`/`TokenIntegrityLevel`
  and always calls `RevertToSelf` before returning; an unreadable or mismatched
  identity rejects the candidate.
- The client token user SID must equal the server's process user SID. The
  already-read `WorkerHello` role and 32-byte nonce must match the spawned role
  and nonce.
- `PIPE_REJECT_REMOTE_CLIENTS` rejects SMB/remote clients; the pipe name itself
  must start with `\\.\pipe\`.
- `WindowsAllowsOperation(role, type)` is derived from the shared registry and
  is enforced by `WindowsChannel::Receive` after the role is bound: a role may
  only receive the request-direction types the registry grants it, a
  `Required*` descriptor type is always refused (Windows has no descriptor
  channel), and a refusal is one typed `Error` under the eight-violation
  budget. `WorkerHello` is the only request the server reads before a role is
  bound; it carries the role and the 32-byte spawn nonce.
- `WindowsServer::AcceptBound()` requires the accepted client PID, session,
  user SID, low integrity and (when the role uses AppContainer) the exact
  container SID; it consumes the already-read `WorkerHello` with the expected
  role and nonce before returning the channel. Rejections close the candidate,
  re-arm with a bounded backoff (16 per accept), and retain the last rejection
  in timeout diagnostics so a same-user impostor cannot starve the real worker
  or hide the failure reason. `Accept()` is test-only.
- `WindowsChannel::ConnectBound()` authenticates the expected server PID and
  session. `MakeRandomPipeName()` uses `BCryptGenRandom` for a per-spawn name;
  the deterministic `MakePrivatePipeName()` remains test-only.
- The pipe DACL is protected and contains only the service user, SYSTEM and,
  when the role uses AppContainer, its exact container SID. There is no
  Everyone, Authenticated Users or ALL APPLICATION PACKAGES entry. Low
  integrity/AppContainer peers require the low-integrity no-write-up
  mandatory label `S:(ML;;NW;;;LW)`. The service does not rely on
  `SeSecurityPrivilege` being enabled for object-creation SACLs; after
  `CreateNamedPipe` it applies the label explicitly with
  `SetSecurityInfo(..., LABEL_SECURITY_INFORMATION, ...)` on the first
  instance's handle, whose `FILE_FLAG_FIRST_PIPE_INSTANCE` bit also grants
  `WRITE_OWNER`, and reads the mandatory label back before publishing the
  listener. Canonical SID parsing rejects broad groups and malformed package
  SIDs.
- An oversized or malformed message-mode record closes the pipe. The receive
  buffer is one byte over the maximum legal frame, so every larger record is
  terminal and cannot become a valid prefix plus a separate tail frame.
- Canceled overlapped I/O is reaped with `GetOverlappedResult` after
  `CancelIoEx`: a record that completed before the cancellation is delivered,
  not discarded. A timed-out write closes the channel instead of being retried
  on a new one.

The same-account process boundary is not a defense against a compromised user
account. A restricted token, not the pipe DACL alone, must carry the actual
worker restriction.

## Tokens, Jobs, AppContainer and mitigation

`CreateRestrictedWorkerToken` creates a `CreateRestrictedToken` handle and
deletes every privilege enumerated from the parent token (not merely disabling
already-enabled ones) except `SeChangeNotifyPrivilege`, which it keeps enabled
because Windows named-pipe `CreateFile` requires that traversal privilege.
No other privilege is retained. It adds `LUA_TOKEN` when the parent is
elevated. The `SidsToRestrict` entries carry zero attributes as required by
the API; the restricting SIDs (user, Builtin Users, Everyone and Restricted
Code) are enabled for access checks by Windows. Everyone and Restricted Code
are needed for the process loader to open the world-readable `\KnownDlls`
namespace; private pipe and default DACLs still exclude both. Startup and test
validation (`ValidateWindowsWorkerTokenForRole`) requires the enabled
change-notify privilege, rejects any other retained privilege, and checks
restricting SIDs, integrity and default DACL rather than trusting
`TokenElevation`.
`CreateWorkerJobObject` creates a Job Object with
`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, `DIE_ON_UNHANDLED_EXCEPTION`, optional
active-process/process/job memory limits and basic UI restrictions.
`SpawnWindowsWorker`:

- uses the role's restricted token/AppContainer and mandatory Job Object;
- creates the child suspended with inherited standard handles pinned to NUL
  and an explicit UTF-16 minimal environment (`SystemDrive`, `SystemRoot`,
  `windir`) plus the system working directory using
  `CREATE_UNICODE_ENVIRONMENT`; never inherits the caller's environment/CWD;
- allows only those three NUL handles in `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`
  on every spawn attempt, including the Job attribute fallback;
- passes the role, local pipe name, parent PID/session and a secret nonce on
  the worker command line; diagnostics must never print that command line;
- applies `PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY` where available (DEP,
  SEHOP, force-relocate images);
- assigns the process to the Job Object before resuming it.

No IPC, directory, token or service-console handle is inherited. The worker
reconnects by name; standard handles are an explicit startup capability,
not an IPC channel. The allowlist and its backing storage remain alive
until process creation completes. Failure to install it aborts the spawn.

`RunWindowsWorker` pins its standard handles to NUL before parsing the worker
arguments. A low-integrity worker may be denied a write-up open of an
unlabelled `\Device\Null`; stdout and stderr then use a read-only NUL handle
when a read-only open succeeds. If a fresh open is denied altogether, the
supervisor's inherited standard handles are accepted only when all three
validate as non-console character-device handles; the spawn handle allowlist
supplies NUL there. This remains fail-closed because workers never use stdio
as a log sink or IPC channel, so a console, pipe or file is rejected and
accidental output cannot reach an inherited terminal or service-manager pipe.

The 64 MiB process/job memory limit rejects excessive commit requests; it
does not automatically terminate the Job. A DLL initialization failure can
have many causes. A peak memory counter alone does not establish that this
limit caused a failed allocation.

### Nonsecret initializer diagnostic

The supervisor test image has two exact diagnostic entries:

- `--diagnose-worker-initialization` compares two contained launches of the
  same fixture image. The baseline uses `DETACHED_PROCESS`; the comparison
  uses `CREATE_NO_WINDOW`. They share a 15-second observation deadline,
  with up to two further seconds for forced termination after timeout.
  Process creation itself is a synchronous Windows API; the enclosing
  manual CI debugger also needs an outer deadline.
- The child receives only `--windows-startup-probe` and exits after checking
  startup standard handles and the minimal system environment/working
  directory. Distinct nonzero exit codes identify argument, handle and
  environment failures without printing environment data. It never connects
  to a pipe, generates a nonce or enters the worker protocol. Both entries
  return before ordinary tests.

`SpawnWindowsWorkerStartupProbe` uses the same contained creation path and
default supervisor policy as the live fixture: restricted token, Job limits,
mitigations and the three-handle NUL allowlist. Its interface accepts the
fixture executable and a closed console-mode selector. The diagnostic
records each PID for matching debugger events and preserves the baseline
exit result independently of the no-window comparison. The comparison
varies the console flag only; worker parsing, flags and authentication
remain in their existing path.

Child-following CDB may be used only with the parent diagnostic flag. Use
code-location output such as `.lastevent`, `ln @rip` and `kc 40`; do not emit
memory, registers, local variables, dumps or process-environment data. A
loader initial breakpoint in a followed child can stop CDB before that
child emits its result. After the parent arming marker, use `sxn ibp`
to report that event without stopping. Keep the existing crash filters.
A normal supervisor test spawns nonce-bearing children and must remain under
parent-only tracing. Retain the original live-test failure independently of
this probe's exit and artifacts. The workflow records image SHA/revision
and counter limits alongside separate debugger/stdout/stderr logs. A
successful probe covers initialization,
not authenticated IPC, restart or shutdown. Debugger instrumentation can
also change initialization behavior; record the exact image and settings.

`WindowsIsolation.cpp` is the role authority. Storage, log, crypto, reseed verifier and admin
use a low-privilege AppContainer (no `internetClient`); network uses a
non-low-privilege AppContainer with `internetClient` and
`privateNetworkClientServer`; the supervisor uses the restricted token because
it must spawn children. `CreateWindowsAppContainer` creates or derives the
durable per-role profile (`openi2pd.<role>`) and capability SIDs.
Worker startup never grants persistent directory ACLs. `GrantAppContainerPath`
is a standalone helper with no production caller; it refuses reparse-point
paths and only the isolation test exercises it. Storage and log workers
receive parent-pinned per-operation handle delegation after authentication,
not a directory grant. The role table rejects any role that combines an
Internet capability with a write root. `SpawnWindowsWorker` and the
supervisor require an absolute executable path without NUL/device ambiguity
and refuse a container role without a container, a container for a
non-container role, a persistent-write role without a delegated root
parameter, or a policy-only Network/Crypto/Admin role before creating a
profile, pipe or process, and use
`PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES` plus the LPAC all-applications
opt-out for containers. A restricted token is never
silently substituted for a role that requires a container. Profiles are durable
and are not deleted automatically; cleanup is an operator action.

## Signed reseed extraction

With `privsep.reseedverifier=true`, the daemon starts the same executable
in the dedicated `openi2pd.reseed-verifier` low-privilege AppContainer.
Only the authenticated pipe carries [signed reseed batches](ipc-protocol.md#signed-reseed-verifier).
The worker receives no network capability, write root, mirror URL or
delegated file handle. It must complete its hello and crypto initialization
before the core accepts its readiness reply. The worker rechecks the SU3
signature and extracts in memory. The core retains trust selection and
independently checks each candidate before admission.

A lost pipe or malformed terminal acknowledgement retires the generation.
Restart the daemon to restore verification. There is no replay or local
extraction fallback. Windows pipe tests cover role restrictions and
refused batches. Execution with the deployed provider and an actual
low-privilege AppContainer requires manual validation.

## File logging

Set `privsep.enabled=true`, `privsep.log=true` and `log=file` to delegate
appends. Use a private local `.log` file on a fixed drive. Existing files
must be owned by the service user, allow only that user or SYSTEM, have
one link and contain no reparse point in their path. The parent pins the
file across restarts without granting the log AppContainer a directory ACL.
After authentication, it duplicates only append, read-attributes and
synchronization rights into that process. The child checks the volume and
file index before acknowledging setup. The file stays open across worker
restarts. Rotate it externally while the service is stopped.

The logger consumer polls the supervisor on delivery. Each record gets
one bounded send. The worker redacts and sanitizes records before appending
a CRLF-terminated timestamp, numeric severity and text. A short write or
the 64 MiB ceiling terminates the worker. A successful send does not prove
disk persistence. Failed submissions count as drops, with no replay or
direct fallback. MSVC and MSYS2 validation of service accounts, LPAC
startup, denial outside the file, restart and stop remains pending.

The Windows TUI reports failed submissions in `log.worker.dropped`
across worker generations. The independent `log.dropped` counter tracks
queue overflow. Neither measures records lost after successful IPC.

## Networking and storage separation

The AppContainer capability set is the boundary:

- storage/log/crypto/admin/reseed-verifier: no `internetClient`; storage/log receive
  individual file handles after authentication. Crypto, admin and the verifier have no write root.
- network: `internetClient` and `privateNetworkClientServer`, no delegated
  write root; it can still write inside its own AppContainer profile folder,
  which is a documented residual;
- supervisor: restricted token, no container, no network/write capability.

### Fixed router files

`privsep.routerstorage=true` requires the storage worker. The supervisor
pins an existing local data directory on a fixed drive and all ancestors.
Use a trusted service-owned hierarchy without reparse points, aliases
or other writers. The data directory must have a **protected** DACL
(`SE_DACL_PROTECTED`) containing only explicit full-control allow ACEs
with at most object/container-inherit flags for the service user and
SYSTEM; an inherited or non-protected DACL is refused. Existing router
files must have a single link, be owned by the service user and have a
private ACL limited to the user and SYSTEM. Failed worker operations
never fall back to direct I/O.

The four identifiers select `router.keys`, `router.info`, `ntcp2.keys`
and `ssu2.keys`. For a write the process receives a writable staging file and
a read-only view of the 1–32768 byte input via two noninheritable
duplicates. It checks volume, file identity, empty size and link count,
writes, flushes, then releases both before sending a correlated reply.
The input mapping is wiped on return. No path or key bytes cross the pipe.
The daemon creates the private staging file and renames it by handle
after a successful reply within five seconds. The IPC deadline does not
bound filesystem calls in the daemon. A failed transaction retires the
worker and never replays automatically. If a crash leaves
`.openi2pd-<file>.new`, stop the service and inspect the private
staging file before removing it. Existing slots are never truncated.

For startup reads the daemon opens and pins the fixed leaf with no
write or delete sharing. It checks the owner, ACL, type, link count and
length. The LPAC worker receives a read handle and an anonymous writable
mapping. Metadata probes delegate file attributes alone without a mapping.
The worker checks the volume, file index and expected length before reading
or confirming the metadata. Key bytes and RouterInfo enter their normal
validation paths only after a correlated reply and a second file check.
The daemon clears the mapping on all exits. Only ERROR_FILE_NOT_FOUND
from the pinned directory permits an absence request, which still needs
an acknowledgement. A failed probe cannot authorize a new identity.
An empty, oversized or non-private file prevents startup in this mode.
Check the service ACLs before enabling the option on an existing directory.

Windows status reports `storage.fixed.delegated` for the four slots.
The TUI shows the selected policy in the log group. This indicates
the configured access path and does not attest worker health.

This is partial isolation. Opening, creation, publication and
long-term keys remain in the core. Artifact storage, torrent payloads
and network workers are not activated by this option. Different roots
receive distinct per-operation objects without cumulative directory
ACL grants. A common AppContainer profile is not a separate user or a
complete security boundary between mutually hostile workers.

## Tests

`tests/test-privsep-windows-ipc.cpp`, `test-privsep-windows-isolation.cpp` and
`test-privsep-windows-supervisor.cpp` are Windows-only CTest targets. They
cover:

- protected DACL inspection: no `Everyone`, `Authenticated Users`, anonymous
  or ALL APPLICATION PACKAGES ACE, canonical SID comparison and protected
  directory DACL rejection of inherited directories;
- local pipe-name generation, remote/UNC rejection and pre-created-name
  refusal;
- message-mode Ping round trip, role-bound per-operation refusal, exact
  maximum frame versus one byte over, and recovery after close;
- peer PID/SID/session/integrity inspection, wrong PID/session/nonce/role
  rejection, AppContainer/capability-SID matching, protected directory DACL
  validation and listener re-arm;
- first-frame read before impersonation, including a delayed client hello on an
  idle connected pipe and malformed-frame rejection before a replacement hello
  on the same listener;
- low-integrity worker startup through `RunWindowsWorker`, including NUL
  standard-handle repinning with the read-only fallback and the authenticated
  Ping, kill/restart and shutdown lifecycle;
- completed-during-cancel delivery and stale-write closure;
- in-process file and metadata delegation, independent roots, undersized
  buffers, duplicate denial, missing files, stale replies, link refusal
  and lost acknowledgement with unchanged output. The symlink case
  requires permission to create a symbolic link;
- restricted-token, AppContainer profile/SID, capability-set and delegated-root
  grant inspection;
- Job Object limits/mitigations, supervisor restart/backoff, worker kill and
  handle-leak checks, and the service stop budget.

It does not prove a second user's access denial, a Windows service account,
AppContainer/LPAC execution, mitigation enforcement, or a live storage/network
worker. Those require a dedicated Windows host and the manual workflow.

## Known limitations

- The 4.3.0 MSVC and MSYS2 CTest lanes passed on the final commit, including
  the restricted-token live worker, manual/install checks and desktop
  shutdown contract tests. Required service-account, cross-user,
  AppContainer/LPAC, optional-client and installer behavior still requires a
  dedicated Windows host and manual validation.
- Artifact, payload and network worker backends remain pending.
- AppContainer profiles are durable and operator-owned; the code never deletes
  one automatically.
- The nonce travels on the worker command line, so it is not a secret from a
  same-user process that can read the argument block; the protected DACL plus
  PID/session/container binding remain the primary boundary, and the nonce
  binds the connection to one spawn.
- A network AppContainer can write inside its own profile folder; only the
  delegated data root is protected.
- DACL/owner policy is same-account oriented; it is not an administrative
  boundary and does not protect against a compromised account or the service
  process itself.
- `ncalrpc` remains an evaluated alternative, not a second protocol
  implementation. No undocumented ALPC API is used.
- `SpawnWindowsWorker` uses a minimal environment (`SystemDrive`,
  `SystemRoot`, `windir`) and the system directory as CWD, with NUL standard
  handles; the parent environment and PATH are not inherited. MSYS2 manual
  tests therefore stage the toolchain DLL closure beside each test binary
  instead of weakening the worker environment. The staging checker ignores
  unresolved Windows API-set entries (`api-ms-win-*`/`ext-ms-win-*`)
  consistently with its PE import check; every other unresolved loader
  entry or malformed `ldd` line fails the job.
- The daemon starts optional file log and fixed router storage workers.

## Windows validation matrix

The Windows workflows are manual-only (`workflow_dispatch`, with
`workflow_call` only in dedicated reusable workflows invoked manually).
Maintainers dispatch these lanes explicitly on the reviewed revision:

| Lane | Check |
|---|---|
| MSYS2 CLANG64 | Configure/build, `test-privsep-windows-ipc`, random pipe names, server-bound connect, framed round trip, oversized/malformed termination |
| MSVC 2022 | Same tests with `/W4`; inspect Job/UI restrictions and restricted-token creation |
| Elevated parent | Restricted-token privileges are deleted; `LUA_TOKEN` path is exercised; worker cannot re-enable a deleted privilege |
| Standard user | `CreateProcessAsUser` privilege failure is reported explicitly, with no fallback worker |
| Second local user | Pipe DACL rejects connection; listener remains usable and accepts the real worker |
| Service account | Start/stop/restart ordering, Job `KILL_ON_JOB_CLOSE`, bounded stop and exit status |
| AppContainer/LPAC | Profile/SID/capability/root-grant inspection; storage has no socket, network has no write root; no silent downgrade to a restricted token |
| Overlapped stall | Stalled reader/writer returns a bounded timeout, closes the channel, and does not corrupt freed buffers |

## Transport decision: Named Pipes vs ncalrpc

Message-mode Named Pipes remain the worker transport. They preserve the shared
`Protocol.h` frame/codec, need no MIDL-generated stubs, build on both the MSYS2
and MSVC lanes, and already fail closed on remote/UNC names. `ncalrpc` provides
per-call SSPI identity and an explicit local-only interface flag, but rpcrt4 has
no documented handle transfer, requires MIDL/IDL or checked-in generated stubs,
and introduces a separate concurrency/cancellation model. Revisit ncalrpc only
as a second transport if a genuine cross-principal service/user or AppContainer
boundary is required; do not replace pipes merely to rename the primitive.

Microsoft's [CDB options](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/cdb-command-line-options)
define child following and shell restrictions. The
[initial breakpoint](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/initial-breakpoint)
occurs before DLL initialization; debugger instrumentation and breakpoint
handling must be recorded when interpreting startup evidence.

## Windows log confirmation

A batch contains one redacted record. The supervisor serializes its
submission and Ping on the authenticated channel. The worker processes
them in order and exits if the append fails. The empty matching Pong
must arrive within the same 100 ms I/O deadline. The parent opens the
file with [write-through](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew)
and delegates append access only, plus attribute read and synchronization.
A confirmation witnesses OS write completion. Hardware caches can
still lose data after power failure. This trades throughput for a
bounded unconfirmed set. A missing acknowledgment retires the channel
without replay. TUI counters separate rejected, confirmed and unknown
outcomes. The deadline excludes worker restart and Job cleanup.

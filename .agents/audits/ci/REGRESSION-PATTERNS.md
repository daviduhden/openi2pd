<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Regression patterns

## REL-400 startup and recovery controls

A PID lock acquired after initialization cannot protect first key creation.
Check contention before identity generation and after startup separately.
Verify that crash recovery preserves the original identity, each malformed
fixture fails without changing unrelated files and the restored directory
can start again. Distinguish a missing leaf from a failed read. Require
the expected status and observable signal handling after the soak.
These controls are prepared for manual CI and have no candidate result.

## Timer authority follows registration; failure still completes consumers

RT-122 reserves selection storage before moving callbacks and publishes
wait authority after async_wait. Failed rearm must not discard already
selected outcomes; pending callbacks get explicit failure outside the lock.
Witness initial allocation, registration, selection and rearm separately,
then verify retry and stale canceled-completion behavior.

RT-123 treats tracker registry admission, timer setup and HTTP construction/
dispatch as separate transactions. Rollback uses exact non-reused authority
and preserves an incumbent or successor. Tests retain a weak timer owner to
check reclamation and invoke old timeout authority after reuse. Existing
manual target labels/timeouts remain; expanded tests have not executed.


## Independent deadline and debugger-event mutations

TF-114 keeps separate GFlags/debugger/cleanup wait mutations and rejects
unknown, missing or repeated process waits through a closed literal grammar.
The analogous router-loader and worker-heap waits are reviewed separately;
a second occurrence cannot satisfy another role's contract. Each negative
control witnesses its own substitution before expecting refusal.

RT-121 preserves exit event evidence with notification rather than an
unconditional resume. Module-load identity is collected in the closed
authority-free probe before unload; no credential-bearing tracing, guessed
internal breakpoint, retry or containment relaxation is introduced.


## Complete admission includes the enclosing synchronous dispatcher

RT-120 follows inner callable allocation into Address creation and executor
dispatch. Carry exact run/ID/live-instance authority across that outer scope;
never execute completion as a destructor workaround. Negative controls must
preserve an incumbent and reject stale generations, wrong IDs and foreign
owners. Accepted asynchronous work remains deadline-bound separately.

TF-112 pins semantic transaction order inside a bounded function; TF-113
keeps a witness for every changed source mutation and independently removes
loader activation, shared budget and registry restoration. A checker passing
on the unmodified tree cannot establish that its mutation controls still run.


## Registration transactions extend beyond owning packets

RT-118 follows packet ownership into both destination indexes and their
consumers. A primary insert is not a complete admission; rollback must
retain a caller owner until locks release. Removal requires pointer identity
when keys can be reused. Commit backlog ownership before external callbacks;
an exception cannot undo already-delivered effects. Typed factory refusal
must still complete asynchronous callers. The new registered fixture uses
a witnessed second-index fault and stale-owner negative controls.
Prepared MSVC selection is 36 targets versus 35 executed on 4e524d06.



## Enclosing saved registries and per-entry expiry identity

RT-114 follows RT-110 outward from Stream into StreamingDestination. A raw
alias retained in a pre-SYN map can double-delete even when the consumer is
correct. Make each saved batch own its packets and timer, detach the whole map
entry before consumption, and remove one packet from batch ownership before
each call. Allocation and post-publication exceptions need separate controls.
A weak owner alone cannot distinguish two admissions with the same stream ID;
compare the exact batch identity on expiry, including an old successful
completion after replacement. Teardown without running the executor detects
retention that cancellation alone can miss. Public Start/Stop affinity remains
a separate lifecycle contract, not proved by the packet regression.


## Portable fault provenance and complete ownership transfer

TF-111 compares a dedicated exception type and immutable shared payload,
which survive legal exception copies. Test no-throw and unrelated failures;
never replace provenance with a broad bad_alloc catch alone. Search related
fault helpers globally when one platform exposes an invalid assumption.

RT-110 detaches a saved packet node before a consuming call can publish it to
the receive queue. Exercise failure before insertion and after publication:
allocation cleanup alone misses double ownership. Undelivered FIN/RST handlers
own packets independently and weakly reference their stream; test owner
release without ever draining the executor and stopped dispatch separately.
Do not infer send-state rollback from packet reclamation after partial sends.


## Read completion, tuple authority and deferred ownership

Manual cleanup after successful encoding does not cover provider refusal or
allocation unwind. Guard owned stack identity copies from declaration and
retain necessary output payloads separately; guard-removal mutations should
prove the source contract is effective.

TF-109 requires observing an actual callback, not assuming one poll drained
a successful loopback send. Retain a single absolute observation deadline
without resubmitting operations. RT-102 separates buffer lifetime from run,
attempt and retry-phase admission; composed operations can borrow wrappers
longer than a basic I/O callback.

Fast CANCEL must retain exact tuple authority until its terminal reply, or an
old Reject can retire a reused request. Local block leases retire once and
staging guards cover allocation failure before wire submission. An exception
after submission does not prove rollback. RT-103 similarly reserves retirement
capacity before creating the resource: a bounded stop alone is insufficient
if a destructor subsequently discards the retained PID/pidfd.


## Callback serialization does not protect pending I/O buffers

A timer that invokes a complete receive handler can silently arm a second
read while the first is pending. A callback mutex cannot serialize kernel
writes into borrowed buffers/endpoints. Separate send-only keepalive from real
receive completion, and verify one outstanding read per generation, including
unresolved/window-full early returns and rollback/retry. Review buffer lifetime
until completion independently of stale-result suppression.

## Symbols and prepend boundaries require independent controls

RT-087 nearest exports without OS PDBs cannot identify an internal initializer;
retain image/module identity and symbol provenance within the original probe
deadline. Conhost failure alone does not justify relaxing process restrictions.
RT-098 extends preserved-offset copying to prepend: validate complete geometry
before subtraction, reserve inner plus outer headers at allocation-tier edges,
and audit nullable results through every downstream asynchronous ingress.


## Formatting must preserve effective negative mutations

TF-106 demonstrates two distinct failures: exact source needles no longer
match formatter layout, and a negative fixture substitution becomes a no-op.
Require the mutation to change its intended final operand before interpreting
a passing checker. Scope whitespace tolerance to syntax between tokens;
never strip quoted literals globally or relax security command allowlists.
Review multiline PowerShell arrays, joined filters, shell case alternatives,
Perl call spacing and Java argument wrapping as one formatting seam family.
Retain ordering assertions, complete operands and focused negative coverage.


## Scope published regression success to the exercised failure boundary

At b001b969, RT-092/093 bounded copy and ElGamal controls pass, including
sanitizer lanes. Malformed-input and output-overlap tests do not inject a
provider allocation, digest or arithmetic failure. Keep those missing failure
seams explicit while extending ECIES checks; do not attribute the older
published tests to the new local code. For startup probes, require the script
marker and child initializer evidence before drawing conclusions from a
missing authenticated handshake or a debugger driver's own failure.


## Preserved geometry, failure publication and lifetime admission

- Allocation tier selection must include a preserved prefix, not just the
  logical payload. Bound source geometry and destination offset before
  subtraction. Test valid large offsets as well as malformed SIZE_MAX inputs;
  a well-formed source can still exceed a smaller destination's prefix space.
- Inspect each arithmetic intermediate through failure. Retire partial
  precomputed results, stage plaintext until integrity success and cleanse
  private-dependent context/point values before release. Positive round trips
  and input refusal tests do not substitute for provider/allocator injection.
- A failed debugger driver or a child exit code without a captured initializer
  stack leaves attribution open. Keep nonsecret probe authority distinct from
  normal authenticated workers, preserve required failure status and retain
  evidence before diagnosing tokens, mitigations or memory budgets.
- A weak generation token and stopping check are not owner admission. DHT/UDP
  timer redesign must cover per-wait correlation and Stop/restart barriers,
  while preserving independent disk-task ownership and reviewed lock order.
  These lifecycle changes remain Pending, not implemented in this increment.


## Deferred ownership, deterministic death and diagnostic privacy

- Compare a lifecycle assertion with its API ownership contract before
  changing product behavior. A retained PID after channel retirement requires
  later reap assertions, not hiding the PID or restoring fresh cleanup waits.
- Observe killed-child exit without consuming status before a failure RPC.
  A loop of mutating RPCs is neither a harmless liveness poll nor a fixed
  wall-clock budget; preserve the product's ownership of the wait status.
- CDB child tracing is allowed only for a closed nonsecret probe sharing
  production containment. Probe modes return before normal tests. Validate
  every command file, fixed argument list, deadlines and positive outcome;
  ordinary authenticated worker tests remain parent-only and mandatory.
- Factory tier selection must resist overhead overflow as well as append
  arithmetic. Oversized requests retain bounded fixed-capacity behavior;
  empty accepted input must not pass a null pointer to zero-byte memcpy.


## Storage deadline propagation and uncertain commits

Review Open/Begin, every chunk, final commit/release and abort under one outer
deadline; a bounded helper with two fresh phase budgets is still cumulative.
Until channel APIs retain immediate-at-expiry semantics, so RPC owners gate
expiry themselves and reject late success. Keep deferred child ownership while
revoking channel authority; do not introduce a fresh reap wait or claim rollback
when a commit acknowledgement is missing. Scope ordinary versus slow-peer and
allocator-injection coverage separately.

## Native success and platform startup remain separate

The 6d0127b7 Linux sanitizer successes cover executed ACK/CLI/storage controls;
they do not explain MSVC worker initialization. Inspect child startup handle
contracts against both CreateProcess paths and preserve an explicit allowlist
when transferring standard handles. Never infer absence of inherited secrets
from a comment or from merely supplying handle values in STARTUPINFO.
Capability skips retain exact artifact reasons and no post-skip claims.


## Entry parsing, explicit provenance and failure outcomes

- Resolve diagnostic PCs against the exact image/load base. A GUI subsystem
  does not establish whether main or WinMain ran; a modal stack is not proof
  of a loader/provider failure. Keep unrelated worker initialization separate.
- Registered defaults are not explicit CLI input. Test all credential keys,
  explicit empty values, flag order and help/version through one full parser.
  A reporter returning does not authorize continuing after refusal.
- Scan command/INI parse exceptions and unreadable-path diagnostics together.
  Require trusted outcomes and no synthetic sentinel in both output channels.
- Positive executable control plus exact refusal status prevents unrelated
  startup failures from masquerading as policy success. Sanitizer output fails
  even when its process returns the same code as deliberate refusal.
- Revoke timer authority before cancellation; preserve cancellation diagnostics
  without allocating during unwind. Guard expiry update and async registration
  as one transaction. Negative source fixtures vary names/whitespace/receiver
  spelling and retain valid socket controls. Execution remains pending CI.

## Transactional signing failure (RT-086)

Check every intermediate arithmetic result before publishing either component.
A successful zero nonce permits bounded retry; provider failure aborts. Cover
missing outputs and aliases without erasing borrowed inputs, and clear context
secrets before retiring the frame. Ordinary vectors and invalid-input tests
complement source contracts; they do not replace provider/allocation injection.

## Secret-state transitions and ACK admission

- Classify each intermediate at every arithmetic step. A final public scalar
  may contain private-dependent state on an earlier failure; clear-free its
  owner and keep verification's public inputs distinct in source guards.
- Retained timer success must carry owner authority and per-wait identity.
  Packet sequence zero cannot stand in for active admission. Test cancellation,
  successor waits, restart, final owner release without executor drain and Stop
  admission independently. Retire an empty ACK window's probe as well.
  Revoke fast-cache authority with registry removal; an ACK-stopped cached
  session must not be reused. Close socket receive admission before retirement
  completes, checking failed drains and nullable lookups in sibling paths.
- Stage allocating root metadata before publishing the corresponding file
  descriptor. Exercise both storage siblings; descriptor ownership alone does
  not guarantee coherent path/device/inode state after an exception.
- A failed dependency install does not exercise a prepared regression. Keep
  generator and package gaps pending while preserving passing sanitizer results.

## Provider, constructor and startup authority continuations

- When making a helper nullable, inspect initialization as well as parser
  callers. Reject missing coordinates before arithmetic; balance BN_CTX
  frames on every path and release constructor resources before throwing.
  Deep copies must be complete or empty, never partially authoritative.
- Test unsupported size/curve combinations with tiny real buffers, including
  SIZE_MAX. Invalid claimed lengths do not grant permission even to clear
  output. Keep positive supported-width controls and both provider branches.
- Extend exception reviews before the first IPC transaction: path conversion
  can throw after opening a directory capability. Scope the descriptor at
  acquisition and revoke partially adopted worker state on unwind, while
  preserving an already-running worker rejected before admission.
- A backtrace that drops addresses can hide every unresolved application
  frame. Preserve code return PCs with a closed diagnostic command list;
  negative fixtures must reject locals/arguments, child following, unbounded
  waits, absent caller PCs and lost CTest execution. Keep pre-prolog unwind
  limits and exact-image symbol resolution explicit.

All new execution and allocator-fault coverage remain pending manual CI.

## EA333 families requiring continued coverage

- Exercise invalid encoding inputs, non-invertible projective coordinates,
  null outputs and successful modern/historical encodings. A factory must
  reject invalid readiness rather than publish an object with zero key bytes.
  Keep output clearing and secret cleansing distinct from readiness.
- Trace remote handle admission through every subsequent allocation, including
  intervals between RPC exchanges. Exception retirement closes the channel
  before cleanup that can allocate, preserves the exception and cannot imply
  rollback. Source guards pin all four storage transaction seams; allocator
  fault injection remains a separate pending regression.
- Group repeated warnings by shared header/translation unit. Audit inherited
  methods across every backend when adding one override; constrain fixed-size
  OpenSSL int operands at compile time and reuse the bound for storage extents.
- Read JUnit skip entries before reporting execution counts. A successful
  root-run OpenBSD suite can omit worker authentication entirely. A Windows
  modal marker proves a dialog call, not its source caller or an RNG failure.


Use these patterns when a CI diagnostic is fixed; add a focused test rather
than relying on the original failure to recur.

## Source and compile regressions

- **Namespace ownership:** a test that uses domain constants must include the
  declaring header and import or qualify the actual namespace. Search sibling
  tests for the same symbol family.
- **Dependency formatter:** never call Asio `address::to_string()` directly on
  POSIX; route through `i2p::util::net::FormatAddress`/`FormatEndpoint` and
  add a compile-free search for direct calls.
- **Directional IPC:** pair every `Send` direction assertion with a matching
  `Receive` test for core-to-worker and worker-to-core traffic; the typed
  `Error` refusal must be sendable by both sides.
- **Doxygen:** comment-only edits need the source-docs lane; escape
  placeholders and keep `@param` names equal to declarations.

## Runtime and package regressions

- **Volatile publication:** inspect both the predicate and result under one
  mutex; volatile is not cross-thread synchronization. A callback notifying
  a caller-local CV must finish notification before the waiting caller can
  destroy that CV. Test both async-to-sync overloads with a live executor.
- **Stop notification:** an atomic stop flag plus a notify-only callback can
  still miss a wakeup between predicate evaluation and parking. Prefer the
  standard stop-token-aware wait and distinguish timeout from cancellation.
- **Accepted resource ownership:** a temporary channel cannot own the same
  HANDLE as a reusable listener. Exercise a terminal malformed-frame close
  followed by successful re-authentication; semantic role rejection alone
  does not reach the transport-close path.
- **Shared deadline:** peer inspection, first-frame authentication, rejection
  backoff and retry sleeps consume one original budget. Never grant a fresh
  phase timeout when the outer deadline is almost exhausted.
- **Failed provider output:** constructor candidates must remain private until
  entropy succeeds; persisted state must not revive failed initialization.
- **Package warnings:** inspect the exact archive, provide actual manuals,
  and test both alias and shared-target ownership. A successful Lintian step
  configured to fail only on errors may still report project warning debt.

- **Windows handle baseline:** a fail-closed test must validate configuration
  before creating profiles/tokens/jobs and compare handle counts after every
  terminal path.
- **Package remove/purge:** seed realistic state in a non-empty administrator
  subdirectory, assert before removal, then assert conffile and state survival;
  purge must remove only the owned persistent tree.
- **Sanitizer/fuzzer:** do not mark a suite passed merely because the process
  exited zero; scan the log for sanitizer reports and upload the exact
  artifact.
- **Shared test-support warning:** a warning in a translation unit linked by
  every test target can appear repeatedly without representing separate
  defects. Fix the owning helper once, search equivalent APIs in sibling
  helpers, and keep the warning pending until the matching compiler lane runs.
- **Platform hardening matrix:** when a manual job enables `WITH_HARDENING`,
  assert the compiler and linker mitigations for that platform, with
  architecture-specific flags guarded explicitly. The Windows contract must
  distinguish MinGW PE linker flags from MSVC stack/SDL/CFG and ASLR/DEP
  options; a configure warning indicates a missing security policy even when
  compilation succeeds.

## Process

Each correction records the exact run/job/SHA and the first diagnostic, then
searches for semantic equivalents across platforms, overloads, headers and
tests. Keep historical evidence separate from local static fixes; a skipped
target or a build that stopped early is not a pass.

## Patterns added by the `63c42ca4` batch

- **Component send before start:** any singleton that owns a service/context
  must reject work before that context exists. Pin it with a test that calls
  the send path on an unstarted instance and expects a dropped message rather
  than a crash, in addition to the offline flag.
- **Zero-hop paths:** an outbound path with no reply hop is created and
  recreated without an inbound tunnel. Assert the shared
  `OutboundPathNeedsInboundTunnel()` predicate in both directions, so a future
  refactor cannot reintroduce the inbound requirement in only one call site.
- **Buffer suffix writes:** a checksum/IV concatenation next to a fixed-size
  cell needs a negative test where the backing storage ends exactly at the
  payload and a positive test at the exact required boundary.
- **Address validity vs descriptor validity:** a signature-valid RouterInfo
  with no usable address is parseable and storable for the Java grace window.
  Assert `!HasValidAddresses()`, `!IsPublished()`, `!IsReachableBy()` rather
  than `IsUnreachable()`.
- **Artifact names:** every cache fixture builds the canonical name
  (`<shard>/routerInfo-<b64>.dat`, `profile-<b64>.txt`,
  `destinations/<b32>.<type>.dat`); the prefix-less spelling is asserted
  `Foreign`, never `Load`.
- **Direct fallback storage:** a test that exercises the no-follow atomic write
  must first call `i2p::fs::DetectDataDir`; otherwise the write fails before
  the behaviour under test and the case is vacuous.
- **Tribool:** read Boost `tribool` through `indeterminate()` plus an explicit
  `static_cast<bool>`, never through `!=`/`!`, and split "not indeterminate"
  from "is true" so a failure names the state.
- **CLI streams:** a tool validates every section before its first stdout byte;
  `-h` is stdout/0, usage and runtime errors are stderr/non-zero, and optional
  sections succeed with a stderr note instead of a failure.
- **Reserved-range admission in inspection tools:** a tool that reports what a
  file publishes disables the dialing admission policy for its process and
  keeps the public-endpoint policy only where it generates rules.
- **Windows first-frame impersonation race:** read the client's bounded first
  message before `ImpersonateNamedPipeClient`; impersonation adopts the context
  of the last message read and can fail with `ERROR_CANNOT_IMPERSONATE` on an
  idle connected pipe. Use `OpenThreadToken` with `OpenAsSelf=TRUE` and
  `TOKEN_QUERY` for an identification-level peer, reject malformed or
  mismatched frames without a response, and retain the last rejection in the
  timeout diagnostic. A delayed-hello connector is the regression fixture.
- **Service start/stop ordering:** serialize duplicate Start, concurrent
  Start/Stop, accept rearming and owner-thread teardown with one lifecycle
  state. A timeout must not fall back to mutating socket-owning session state
  from another thread; regressions should control the interleaving with
  barriers instead of relying on scheduler timing.
- **Perl checker subprocesses:** fail `check-vectors.pl` when any
  `UNEXPECTED-PASS` reveals a stale known-gap marker. Decode `waitpid` with
  `WIFEXITED`/`WIFSIGNALED`, retry `EINTR`, and report wait errors separately;
  shifting the status byte alone can map a crashed checker to success.
- **Restart ladder arithmetic:** quote the ladder total from one
  `TotalLadderDelay()` authority and pin the bounds; never hand-sum the
  constants in a test or a comment.

## Patterns added by the `dc5540ae` / `c1125a75` batch

- **Wire-form, not only round-trip:** a RouterInfo regression should assert the
  exact length-prefixed option bytes (`pq=4,3` as one value), so a future
  reader that tolerates a split encoding cannot hide a writer regression.
- **Fixture geometry:** a hand-sealed lease-set fixture asserts
  `buffer.size() == header + lenOuterCiphertext` before signing and includes a
  negative control that flips a ciphertext byte.
- **Capacity vs declared length:** a cell test covers the pool layout
  (`TUNNEL_GATEWAY_HEADER_SIZE` reserved), the received full-cell layout and a
  short declared length, so a guard cannot reject a legitimate transit cell.
- **Transactional parsers:** a truncated tracker response must leave the last
  known good peer list, and a fresh slot must stay empty; assert both.
- **Windows attribute ownership:** a spawn regression runs under an existing
  Job Object and pins that kill/die/process/memory limits are always set,
  that a missing root/image fails closed, that the SID survives reuse, heap
  churn, a move and a DACL grant, and that the reduced UI mitigation is
  reported rather than silently accepted.
- **Informational flags:** the version driver checks both `--version` and
  `--help`, requires termination and exit status on every platform, requires
  a captured banner to be complete, documents the Windows empty-answer
  observability limit, and keeps each probe's budget below the CTest
  timeout.
- **Digest nonce count:** every expected RFC 7616 response is computed for the
  `nc` it is used with, and an older `nc` with a valid digest is asserted
  `Replayed`.

## Doxygen comment regressions from the `41320539612` continuation

- A C/C++ documentation fixture now covers Javadoc inline tags
  (`{@code ...}` must be rejected, backticks accepted), balanced and
  unbalanced `@code`/`@verbatim` blocks, and a documented parameter name that
  the declaration does not have.
- Array parameters are a positive fixture (`char * argv[]` yields `argv`), so
  the completeness and undeclared-name rules stay compatible with `main`-like
  signatures.
- `check-build-system.cmake` pins the fixture markers, so the rules cannot lose
  their only static proof.

## Patterns added by the `4e776a39` batch

- **Byte-span helper:** a test that calls a byte-span API from string data
  keeps one borrowing helper and uses it at every call site, including
  temporaries, so the element-type boundary is explicit.
- **Fixture-name guard:** `test-tools-regressions` rejects a Win32 reserved
  device stem before running a tool, and every written fixture is pinned with
  `assert_file_hex` so a discarded write cannot look like a decode failure.
  Binary tool stdout goes to a file, never into a CMake variable.
- **Bounded container seams:** `test-tui-protocol` pins the wire-integer to
  tracker-tier index, the maximum tier table, and every protocol limit plus
  its terminator against the daemon's fixed `AdminCommand` arrays.
- **Live Windows worker:** the supervisor test spawns the test binary through
  `RunWindowsWorker` with the restricted-token supervisor role, exercises
  the nonce/role handshake, and checks the handle count on pass *and* skip.
- **Windows informational path:** the version driver probes both flags with
  bounded budgets; the Windows workflow prints subsystem/imports/ldd and a
  pre-CTest probe so a loader-level hang is distinguishable from a router
  start.

## Preventive regressions added by the 2026-11-01 audit

- **Channel refusal recovery:** `test-privsep-protocol` sends a header-only
  frame with a forbidden descriptor, requires a decodable request-id-correlated
  `Error`, then sends a maximum-size request and asserts it arrives intact
  (the old code shrank its buffer to 16 bytes). It also pins that an
  unknown-type frame is fatal with no answer.
- **Descriptor-free log sink:** `test-privsep-log` configures a real forked
  worker through `LogSink::Configure(true, "", …)` and requires the handshake
  to succeed, which fails if the sink sends `ConfigureLogFd` without a file.
- **Bounded stale drain:** `test-privsep-worker-identity` feeds
  `ClassifySupervisorReply` more stale ids than the budget and requires a
  `Busy` fault instead of an unbounded loop.
- **Remove-frame shape:** `test-datastorage-protocol` pins the exact 50-byte
  removal frame and that `Error` is receivable by the worker while a reply or
  a core-side request is not.
- **Transports lifecycle:** `test-transports-prestart-send` pins the
  generation truth table and drives a two-thread
  `RestrictRoutesToRouters`/`IsTrustedRouter` loop so TSan sees a
  re-introduced unsynchronised emptiness test.
- **Admin queue stop:** `test-tui-ipc-regression` blocks the executor, queues
  a second command, stops the queue, and requires the waiter to be released
  with `Unavailable` in under 10 s of a deliberately 30 s budget; it also
  pins `Start`/`Stop` idempotence and restart.
- **Windows text policy:** `test-tui-terminal` pins strict UTF-8 rejection,
  encoding and the column budget through the portable `TerminalText.h`, so
  the rule is checkable on every host, not only Windows.
- **Proxy classification:** `test-proxy-auth` pins v4-mapped/compatible IPv6
  spellings, the extended private table, and allowed public literals/names.
- **Jump-link validation:** `test-addressbook-merge` requires an undecodable
  `.b32.i2p` jump link to be neither stored nor persisted.
- **Android boot policy:** `BootResumePolicyTest` pins that a broadcast never
  resumes a stopped intent and that package-replace ignores the autostart
  marker; the instrumentation test sends an explicit `BOOT_COMPLETED` and
  requires the persisted intent to stay stopped.

- **Record signature authority:** the routerinfo transaction test round-trips
  an offline P-521 `router.keys`, requires `CreateBuffer` to install nothing,
  and requires `SaveToArtifact` to refuse a foreign/empty/non-hash name
  before touching the filesystem.
- **Encrypted outer layout:** the encrypted-freshness test keeps a decrypted
  type-5 object's outer marker, asserts freshness against the outer published
  time, and re-parses a new type-5 buffer as an outer layer.
- **SAM input secrecy:** the control-framing test pins the unexpected-message
  diagnostic (length/field count only) and the shared session-name rule.
- **Legacy accesslist:** the filter test requires an all-invalid value to
  produce the deny-by-default definition and a blank value to stay absent.
- **Tunnel resolver lifecycle:** the stop test arms a named upstream, stops,
  and restarts while checking that a stale completion cannot clear the new
  resolver.

## Patterns from the current sanitizer and platform batch (2026-11-02)

- **Borrowed parser results:** if a parser returns `string_view` or spans into
  its input, fixture storage must outlive every assertion on the parsed
  result. Keep a named input owner and search all tests retaining parsed
  objects constructed from temporary strings.
- **Integer-to-enum validation:** fuzz/configuration and rejection tests must
  pass the raw integer through a validator before constructing an enum. Do
  not create an invalid enum merely to reach a default switch branch.
- **Sanitizer stack triage:** record the first invalid access and complete
  stack per test. A sanitizer finding in one test does not classify other
  assertion failures in the same CTest lane; preserve their independent
  causes and evidence.
- **TSan lifecycle deadlines:** distinguish a timeout under TSan from a
  demonstrated data race. Capture lifecycle phases and executor state; do not
  raise timeout budgets or infer production races from `use_count()` alone.
- **Sequential `io_context::poll()` fixtures:** `poll()` drains all ready
  handlers and may leave the context stopped after the last work item. Before
  posting another operation, call `restart()` only if `stopped()` is true;
  do not use repeated fixed-count polls as a substitute. Pin completion and
  cancellation through explicit ready-queue drains (`TF-049`).
- **Concurrent reader tests:** thread creation does not prove a reader ran.
  Synchronize after its required snapshot/observation and before the writer
  mutates shared state or requests shutdown; do not use sleeps or iteration
  counts to manufacture overlap (`TF-058`).
- **EdDSA sanitizer failure:** preserve the current one-byte stack
  underflow as unresolved until a symbolized stack identifies the read and
  its caller. Keep valid-signature verification as a positive control and
  malformed-signature cases as separate negative controls.
- **IPC encode/decode symmetry:** semantic path constraints must be enforced
  by both the encoder and decoder. Pair positive absolute-path round trips
  with empty/relative rejection on both sides.
- **Ancillary data without a frame:** consume zero-length seqpacket records
  without treating them as EOF, but reject and close any descriptor attached
  to an empty record. Assert descriptor-count stability and a subsequent
  valid exchange on the same channel.
- **SOCK_SEQPACKET recovery bounds:** test frame-buffer restoration with the
  smallest record that exceeds the protocol header; do not use maximum
  protocol payloads to assume a kernel's maximum atomic Unix-socket record.
  Keep maximum encoded-payload checks at the codec layer (`TF-060`).
- **Append-only log sinks:** validate the opened handle, not a chmod-then-
  reopen pathname. Reject symlink/reparse, non-regular and multi-link targets;
  apply private mode/DACL on that same handle, and test rotation by reopening
  a distinct ordinary file without losing records (`SEC-034`).
- **Sanitizer source attribution:** retain the exact failing test executable
  with debug information and configure the matching LLVM symbolizer alongside
  CTest XML/logs. A stack frame's nearest stack object does not identify the
  source expression that accessed it; leave the cause unresolved until the
  exact artifact yields symbols (`RT-027`).
- **Filesystem identity tests:** keep the old socket descriptor alive while
  unlinking and rebinding its pathname so inode reuse cannot collapse the
  old and replacement identities into one fixture state.
- **Worker crash-loop backoff:** a setup handshake is not a stability
  interval. Preserve retry count/backoff across successful replacement
  handshakes; pin successive short-lived worker failures and a quiet-window
  reset separately.

### SHA-512 fixture output must own 64 bytes

RT-027/TF-069 exposed a test helper accepting an unbounded output pointer
while its caller grouped the digest with 32-byte public-key arrays. Return
an algorithm-sized array from reference hash helpers, and inspect both
provider output and downstream scalar-decoder lengths. An ASan location
beside a point object can originate in an adjacent undersized digest.
The corrected EdDSA fixture remains pending manual sanitizer/platform CI.

### Compare restart failures with the executed source revision

TF-068 repeated TF-053 because published `56f17c0f` still reset the restart
budget during configuration; the removal existed only in the local diff.
Check `git show SHA:path` before interpreting a repeat as evidence against
an unpublished fix. Elapsed backoff or an idle dead worker must not earn
stability credit; matched authenticated replies establish continued service.

### Destructor teardown cannot acquire its final shared owner

CONC-024 found `SocketsPipe` destruction calling `shared_from_this()` through
Terminate. The equivalent SOCKS destructor also called registry notification
that way. Split resource release from notification or use optional weak-self
locking; use error-code descriptor closure on destructor-reachable paths.
Prepare unstarted destruction and repeated termination coverage. These are
source findings, distinct from the unsymbolized historical leak reports.

### Isolate named-pipe exclusivity from instance capacity

A first-instance flag regression must leave capacity for a second ordinary
instance and verify that control succeeds without the flag. Capture the
failing API error immediately and print its numeric value before asserting
the documented denial. Do not broaden accepted errors when an exact-run
artifact omitted the value. Keep MSVC heap-corruption exits separate from
ordinary assertions; another toolchain passing does not close them.

### A callback queue bound must exist in the executor

The service SAF lane was documented as bounded but used an unbounded
single-thread executor. A blocked provider could retain arbitrarily many
URI and callback tasks. The new factory admits one running task and sixteen
queued tasks, rejects excess work and never runs provider code on the UI
submitter. The prepared JVM test holds the worker behind a latch and checks
rejection, recovery and shutdown. Interruption remains a request, not proof
that a provider stopped.

## Reused startup publication across generations

A condition-variable predicate left true after join can authorize the next
worker before its own running state is published. Trace reset, launch,
publication and first enqueue as separate events. Re-arm only after the old
worker has joined, under the same lock used by its wait. The logger's TF-070
fix prepares both repeated restart/destination assertions and a compile-free
source-order guard; neither substitutes for manual sanitizer execution.

## 2026-11-07 cross-component regression families

- RT-038: valid signatures can still violate deterministic known-answer
  output. Compare provider and fallback signers against the complete RFC
  vector; never weaken equality to hide nonce derivation differences.
- RT-039: every overlapped wait exit must either observe completion or cancel
  and reap before stack buffers/events disappear; WAIT_FAILED is an exit too.
- RT-040: stopped flags reused across restarts can revive old tasks. Use fresh
  authority and serialize already-admitted persistence before final snapshots.
  Exercise queued stale tasks and teardown, not only successful callbacks.
- RT-041: parser failure cannot double as container termination. Require a
  value after every dictionary key, including nested/list/metainfo consumers.
- TF-076: shifting a wait word discards signal failure. Check the complete
  status and test a producer that emits valid data before abnormal termination.
- TF-078: always-upload cannot recover files left inside a failed VM action.
  Inspect the pinned action's failure/copyback ordering and preserve exit codes.
- RT-032: phase-marker completion localizes detection, not the corrupting
  instruction. Require exact stack/image evidence before attributing heap
  damage or closing a historical sanitizer family.

## Post-publication lifetime and authority review

- Namespace-static containers called by another translation unit's destructor
  require explicit construction/destruction dependencies. Review all producer
  destructors, not only the first crash stack; keep persistence shutdown real.
- Moving a cache to longer-lived state also moves the lifetime of its values.
  Borrowing pool deleters must not reference a shorter-lived owner. Retain
  pool authority in external profile handles and test release after owner exit.
- Fixture teardown is part of the ownership graph. A registered streaming
  destination needs explicit Stop; a queued disk task needs a running/drained
  executor. Assert weak expiry without removing production ownership edges.
- Deferred cancellation may complete after lexical callback state disappears.
  Completion state must carry authority through buffer/stream destruction.
- Separate configured IPC topology rejection from the unconfigured predicate's
  deferred kernel authentication; keep negative tests for the explicit policy.
- A successful ratchet test cannot close an unrelated torrent leak. Preserve
  exact test names, allocator totals and stack origins when revisiting history.

- Byte-oriented fixtures must open output in raw mode on native Win32;
  implicit newline translation can invalidate catalogs before parsing starts.
- Core portability operations may throw unsupported stubs. Probe the narrow
  symlink operation, retain all other cases and record the capability reason.
  Do not convert a filename-encoding defect into a capability skip.
- Native path conversion is security-sensitive: decoded Git UTF-8 is not
  automatically a valid Win32 filesystem/process operand. Reject lossy
  question-mark substitutions and retain Unicode regressions while blocked.

## 2026-11-08 — Failure publication and parser transactions

- Separate callback skip semantics from recognized-field validation. A typed
  extractor's zero must record malformed state before generic fallback can
  skip it. Review metainfo, extension maps, trackers, DHT and PEX together.
- Parse negotiation and tracker responses into scratch state. Commit only
  after the entire document validates; malformed updates cannot consume the
  handshake slot or reset peer/failure accounting.
- A provider failure is not a valid random zero. Use independent readiness,
  wipe partial buffers and stop publication; never substitute a clock seed.
- Exercise byte-source failure per invocation, without a process-global
  provider hook. Pin exact result types so unsupported C API values cannot
  accidentally convert into success.
- Rejection samplers must propagate failure immediately. Do not require every
  sample from a finite random space to be unique in a regression.
- Stage nested framing/encryption randomness before publishing correlation
  and onDrop authority. Roll back only the matching pending owner on exception,
  and release final owners outside correlation mutexes.
- Allocating a phony hop must finish before exposing its raw chain link;
  failed allocation must leave the existing topology intact.
- A successful instrumented dependency lane supports attribution of an
  uninstrumented-library report, but does not certify a different matrix or
  prove that all races are absent. Keep full CTest coverage and exact images.

## 2026-11-08 — Ordering at transaction boundaries

- EOF is not an unauthenticated data frame. Reject ancillary anomalies first,
  classify terminal zero reads, then authenticate live records. Buffered data
  plus hangup must still follow the data-frame authentication path.
- Authenticate before a refusal response or violation-counter update. A
  deadline belongs to the whole receive operation, including error replies;
  nested sends must use its remaining budget, not a new fixed wait.
- Validate an entire Retry payload before version, crypto or token mutation.
  A valid first block does not authorize forbidden trailing blocks.
- Validate fixed-width peer ranges before updating any tracker statistics.
  Exercise malformed tails after a complete hash, empty input, valid multiple
  hashes and the same public API reached through both tracker transports.
- A correlation key is not callback authority. Retain a unique local attempt
  identity across delayed completions, match it on rollback/drop and refuse
  live key collisions. Reuse the same ID, peer pair and timestamp in the
  regression so correlated field comparisons cannot accidentally pass it.

## 2026-11-08 — Distinguish fixture admission from the tested transition

- Before asserting buffered-close authentication, send a registry-valid
  frame. Retain a rejection control for the previous invalid operand and
  prove the endpoint still accepts a valid record afterward.
- Test valid 32-byte compact peer records, rejected 20-byte info hashes,
  unchanged state after rejection and recovery through a later valid reply.
  Keep malformed tails distinct from scheduling floor/ceiling behavior.
- A debugger's explicit crash marker, a nonzero test exit and a worker
  capability skip are separate outcomes. Inspect exact artifacts before
  classifying a heap diagnostic; lack of a marker does not certify startup.
- Fetch retained history with pagination and record empty log responses as
  gaps. Large artifact download failures must not erase already recovered
  logs or turn missing evidence into a clean result.

- Saturation must precede a narrowing boundary, not follow it. Preserve a
  uint32_t tracker count through an int64_t API and compare HTTP/datagram
  behavior at INT_MAX+1 and UINT32_MAX using the actual wire operand type.
  Negative/internal callers need separate controls so a widening does not
  silently change their established clamp-to-zero behavior.

- Carry a finite deadline as an absolute steady-clock time point across
  nested encoding/refusal operations. Recomputing milliseconds remaining and
  then starting a fresh public relative timeout can rebase the caller's
  budget after preemption. Source guards can pin propagation; runtime queue
  saturation tests are still needed and do not prove arbitrary scheduling.

## 2026-11-08 — Ownership retirement and bounded composition

- Test final-deleter reentrance while the synchronization wrapper is alive.
  Both retired stored values and failed-CAS expected owners must release after
  unlock; pointer equality alone does not prove shared ownership identity.
- Pair signed-index rejection with valid masks at multiple fixed widths.
  Encoding extents need zero/short/full controls, oversized and converted-
  negative rejection, plus valid recovery without altered bytes.
- Preserve one absolute Windows deadline through composed operations. Keep
  expired-but-immediately-completable I/O distinct from newly permitted waits,
  and retain cancellation reaping even when cleanup exceeds the wait budget.
- An overall canceled run can include an earlier real build failure. An
  always-run diagnostic missing its binary after cancellation supplies no
  heap-crash evidence; inspect the actual artifact and executed steps.
- Extended Perl regex layout must retain literal replacement spaces and
  opaque inline-tag bodies containing hashes, spaces and angle brackets.
  Keep positive, CRLF, generic/vararg and negative diagnostic cases together.

## 2026-11-08 — Readiness, inventory and platform source identities

- RT-063: readiness thresholds are hints, not proof that a smaller
  nonblocking write cannot succeed. Exercise a one-record drain with zero
  budget alongside a genuinely saturated failure. Poll only after retryable
  write failure and retain one absolute deadline, including partial imsg
  progress. Do not extend the test timeout to conceal a send admission bug.
- TF-093: discover a new test source class independently before comparing
  explicit CMake syntax/style lists. Preserve exact equality and registration
  of every maintained script; do not solve a manifest failure by dropping
  the new helper from quality coverage.
- TF-094: path-gated source analysis must separate native filesystem operands
  from canonical repository identities. Exercise missing trusted labels in
  each terminal adapter and a rendered-data control that must stay outside
  catalog harvesting. Catalog parity alone cannot detect skipped source
  tables on Windows.
- Android Overdraw: give opaque content a single background owner, check
  light/dark and phone/tablet qualifiers, and retain the splash role. Resource
  parsing establishes structure; Lint and device rendering remain separate
  manual-CI validations.
- Successful selected suites do not cover skipped supervisor startup,
  optional UI, Perl quality or PageHeap paths. Retain exact capability reasons
  where present and record missing skip reasons as an evidence gap.

RT-064 extends copied-callback review to inbound torrent accepts. A weak
owner prevents use-after-destruction, but only a distinct generation rejects
callbacks from an earlier registration after restart. Share admission with
revocation through handler publication, and close registration synchronously
before queued teardown. Test the registration gap while m_Stopping is still
false as well as destruction after deferred work drains.

### Integral continuation: generations and transaction-wide budgets

- Detach readiness callbacks before invoking arbitrary completions. Reentrant
  registration must not mutate an iterated vector, and a canceled old wait
  must not consume a replacement wait's queue. Test both external executor
  drainage and destruction of an executor owned by the destination.
- Bound synchronous refusal as well as the admitted queue: posting one error
  callback for every rejected request merely moves unbounded state elsewhere.
- Carry absolute IPC deadlines through admission, output and stale-reply loops.
  A per-message count cap does not bound repeated relative waits in time.
- Share a transient-key classifier between identity creation and cache reuse;
  exact-literal filtering is insufficient when the loader accepts a prefix.
- Test provenance rejection before parsing/cache mutation using a signed
  positive control, including upper DatabaseStore option bits.
- Initial torrent discovery needs current-generation durable state, not merely
  successful insertion. Coalesce two immutable writes and prove the earlier
  acknowledgement cannot release the later generation's network authority.

## Admission and presentation-state regression seams

CE-089's portable gate regression checks held refusal, immediate admission,
release handoff and four-thread exclusion without scheduling sleeps. Keep
absolute steady deadlines through admission and the subsequent transaction.
Torrent interest tests must distinguish wanted availability from active
requests: selection withdrawal cannot invalidate responses in flight, while
stop/removal revokes authority. Exercise periodic and HAVE/BITFIELD consumers
as well as explicit selection changes; successful compilation alone does not
validate these state transitions.

## Controlled saturation and bounded phase propagation

TF-096 replaces elapsed-send inference with an actual zero-budget saturation
failure and a separately controlled peer drain. A successful small send and
POLLOUT readiness have different thresholds. Keep the production deadline,
join borrowing threads, and reap children before final fixture assertions.
RT-069 adds absolute child-stop phase boundaries, signal-interruption review
and nonblocking startup reads. Pair pure budget arithmetic with the existing
child-reap fixture and the source guard; no pure test proves kernel shutdown.
BITFIELD replacement regressions must start with already-set bits of the same
size; an initially empty bitfield cannot expose stale availability.

## Idle timer ownership and exact capability evidence

A cancellation request does not drain a stopped executor. Test owner and
destination expiration before polling, and discard queued work only after
proving release. Distinct wait tokens must reject old successful timer
completions after rearm and restart; weak ownership alone does not establish
that generation invariant. Test extreme timer durations without overflowing
steady-clock arithmetic.

Capability skips require their original branch conditions and a fixed
non-secret reason. Returning 77 must not be confused with subsequent worker
handshake success. A console control with a smaller link graph cannot rule
out static initializers or DLL faults in the GUI router; retain the exact
image/dependency closure before making that inference.

## Host emulation, physical containment and confidential diagnostics

Host interpreter, Git and executable-wrapper semantics form one closure.
Test real filename/symlink behavior; symlink success without -l/readlink can
be deepcopy emulation. Physical containment and original-path existence are
separate checks: normalizing missing/../existing must not validate it.

Negative confidentiality controls require a positive logger sentinel and
fixed-outcome assertion, so disabled logging cannot pass them vacuously.
Unknown tokens and malformed numeric operands are arbitrary bytes, not safe
closed labels. Inspect multiline sinks and remote error payloads globally;
retain a weak owner once rather than checking expired before lock use.
## Negative fixtures must enter the intended parser

TF-100 at 176aec32 repeats across nine lanes because reference-style links
are ignored by design. Preserve supported inline grammar and assert an
existing physical escape before malformed/missing-target variants. A failing
negative assertion does not establish that production validation ran.

## Admission identity survives cancellation and correlation-key reuse

RT-075 gives every tracker request a monotonic nonzero authority. A cancelled
operation can still have successful callbacks queued; matching infoHash and
tracker slot alone can retire the next request. Carry authority through dial,
write, read and deadline completion, reject stale successful bodies before
processing, and preserve counters across restart. Registry tests cover
release/reacquire and source contracts pin every production callback stage.

## Validate key pairs and classify worker failures before reporting success

CRY-236 pair tests distinguish modern keys, genuine historical scalar keys
and arbitrary mismatches. The old fixture deliberately accepted an unrelated
public key; replace that expectation with invalid-backend/cleared-output
assertions plus successful controls. Check serialized pair rejection too.

TF-102 reserves capability skips for observed native denial with matching
topology. A successful spawn followed by loader exit, failed Ping or failed
replacement must fail the regression. Run independent live work even after
a helper capability denial, let failures dominate skips, and drain ownership
before final handle assertions. A job returning green via 77 proves no
subsequent handshake/shutdown behavior.


### Admission evidence and socket object lifetime

A future observed before its worker reaches a lock does not prove that lock
blocks revocation. The proxy fixture now witnesses the actual held admission
mutex and verifies stale rejection after revocation; it does not claim the
scheduler timing proves a waiting thread. A separate SSU2 barrier stress
exercises actual synchronous send/close/reopen, while source contracts pin
nonblocking proxy setup. Callback owner authority and socket-object
synchronization require separate checks and retain separate open findings.


## Disposable timers and undelivered receive owners

Destruction cancels pending timer waits, while already-queued successful
callbacks still need operation authority. Test actual production retirement
and observe cancelled handlers under one deadline. For receive storage,
cancellation is insufficient if an executor never runs again: the operation
handler itself must own the allocation with a deleter independent of the
pool's lifetime. Preserve live-completion cache reuse and exercise final
handler destruction after the server and executor are gone. Keep execution
authority and exceptions after handoff as separately scoped obligations.
These controls are prepared; CE-088 prevented native execution at 5fafdcf1.


## Ownership extends through allocation and publication

A receive handler's owning pointer is insufficient if it releases before
fallible node allocation. Trace packet acquisition, local batch nodes, wake
allocation and final queue publication together. Pending owners survive each
failure; post before no-throw splice under the consumer mutex, and test exact
remaining capacity for the entire incoming batch. Streaming reinjection has
the same preparation/commit pattern and must preserve its prior queue on error.
Keep successful pool reuse distinct from default deletion during unwind.

A rollback fixture must witness its injected checkpoint and separately report
pre-checkpoint platform refusal through closed labels and numeric codes.
Its assertion does not identify an absent original exception. Kernel socket
limits are distinct from datagram sizes; review every consumer of a shared
buffer request. Current TF-110 attribution still needs its improved run output.
Native focused groups (10/3/9) are not Java differential execution; inspect the
actual command and --binary operand before describing interop evidence.

## Multi-index admission and cryptographic state transactions

RT-111 preserves chain, index, cache and caller output until derivation and
allocation finish. Compare cold and warm failed retries against a separate
uninterrupted reference; a successful return alone cannot detect key drift.
RT-112 must preserve incumbents at capacity, per-origin quotas and every
index after each failed preparation step. Total size alone misses orphan
entries. RT-113 keeps a remote handle under unwind ownership until local
registration commits, while its cleanup execution authority is still alive.

## Admission completion must preserve the enclosing ledger

RT-115 extends key transactions to receive-map publication and ElGamal
confirmation: compare failed retry against uninterrupted generation and verify
that a partial live prefix cannot survive an exception. RT-116 tracks acquired
references separately from index sizes, retaining the incumbent membership
until all replacement allocations finish. RT-117 follows authority across
Binder completion: cancellation can precede physical completion, so stale
results still need an exact-session releaser and a publication-failure guard.
Distinguish those helper controls from unexecuted device/provider races.

RT-119 extends the same admission rule to peer dial completion allocation.
The existing admission fixture witnesses failure before std::function
construction, verifies exact reservation rollback and consumed-ID behavior,
then exercises successful admission and null completion. No executor or
network is required by that prepared regression.

## Finite deadline fixtures

Use the same time input for selection and its witness. Verify that the
expired value differs from the never-expiring sentinel. Pair the expired
entry with a never-expiring sibling to distinguish timeout selection from
failure to rearm. Review zero-valued deadline assignments wherever timing
fixtures drive production selection directly.

## Audit follow-up for APK identity and diagnostic exit classification

RP-A5-01 is a preventive finding. The signing workflow used a package
regex before and after signing in which dots matched arbitrary bytes.
Both checks now use literal separators. A source contract mutates each
check independently in the existing manual maintenance suite.

RP-A5-02 follows RT-087. Review debugger wrappers for a closed child
status before interpreting the tool's exit: an armed debugger can
propagate the parent's failure while collecting usable evidence. Preserve
crash-marker precedence and a failing status in both cases. The manual
maintenance suite has a mutation that removes the child classification.

Both changes are implemented statically and pending CI.

## RP-7F-01 — deadline for diagnostics after device failure

The workflow sweep found one ADB logcat failure collector. Device diagnostic
commands must have their own kill deadline even after a bounded startup.
Retain the host-emulator log and any partial diagnostic output even if
the device never responds. The maintenance fixture removes the logcat
deadline and checks for the focused workflow diagnostic. Pending CI tests.

The startup contract also checks emulator process liveness and serial
binding. The maintenance suite removes the liveness check as a separate
negative control. Pair state polling with observation of the process that
must supply the state; retain early exit status and host-side logs.

### RP-36-01 — Verify generated emulator configuration through its consumer

Successful producer exit does not prove that a tool's consumer can locate
the result. Check both generated AVD files and the emulator's exact listing
using the same explicit lookup directory, before waiting for ADB. The
maintenance fixture removes the consumer check independently of the
existing timeout and liveness mutations. Pending CI tests.

### RP-38-01 — Check emulator acceleration before the native build

The workflow scan found one hosted Android KVM consumer. Grant access to
its runner user and check accelerator status before building JNI.
Retain the probe output independently of boot artifacts. The maintenance
fixture replaces owner-only mode changes with a world-writable grant
and expects rejection. Pending CI tests.

### POD, member lifetime and artifact ownership

Check executable module declarations independently of POD, including a
real import after =cut. For JNI conversion helpers, member lifetime
begins in declaration order; argument conversion writing to a string
must occur after that member is constructed. Bound the whole device
test before collecting failure evidence. For container artifacts,
provision runner-owned output directories before root-in-container
writes when a later host step must create manifests.

## Review each execution boundary

An Android JVM pass and native build can coexist with API 29 instrumentation
failures. Record the instrumentation count, test identity and report separately
from APK build and signing. A successful historical vector lane with no
differential binary supplies evidence for the vectors it ran. Record the
unexecuted differential cases separately. See
[48680786 outcomes](TEST-FAILURES.md#48680786-manual-batch).

A successful JUnit case can omit an entire capability branch by returning
success early. Compare the test's diagnostics with the claimed coverage.
For a credential-drop positive control, start the fixture under the
authority the operation requires and assert the effective IDs and group
set in the child. Exercise the non-root refusal separately.

## Validate fixture baselines against the current schema

A successful production source check can coexist with a failing synthetic
fixture. Run each fixture baseline before applying its mutation, require
the mutation to change the intended field and assert the corresponding
diagnostic. When a common fixture affects multiple platform suites, group
the failures by the shared source and retain each lane's result.
[TF-029-01](TEST-FAILURES.md#029ffd46-manual-batch)

## Distinguish Binder RPC failure from death

A failed synchronous capability RPC does not establish remote process
death. A replacement writer remains fenced while the old Binder is
alive. Compare explicit liveness and death notification independently
of a typed refusal or transport exception. Match the failure to the
same connection before retiring its state.

**RP-652-01.** A cache lookup that drops its lock before removing an
expired entry must revalidate the entry identity. In
`LeaseSetDestination::FindLeaseSet`, selection, expiry and removal now
share one lock, with the previous owner retained outside the mutex.
Verified DatabaseStore processing owns refresh publication. The
session test checks expiry and replacement without clock delays,
and the source contract pins the lock-scoped ordering. Static finding,
not a reported failure on 652024d2. Pending CI tests.

## Audit all caller cancellation exits

Timeout and interruption can leave the same remote SAF operation
in flight. Both paths cancel the local future and request advisory
cancellation for the matching operation. Preserve Java's interrupt status
and the typed outcome. Separate actual provider cancellation from the
wire and source-order tests.

**RP-AA78-01.** A destination key identifies a lookup slot. It can be
reused, and a retry can rearm the timer for the same request. Guard queued
LeaseSet timeout and drop callbacks on the service thread with both the
live request identity and the send attempt. Release completed ownership
before invoking external completion. Pending CI tests.

## Retain fixture authority through asynchronous retirement

A one-way retirement call has separate submission, admission and process
death phases. Review endpoint ownership and revocation across all
consumers. Use the exact test XML and its sibling outcomes before
classifying a timeout. Preserve the existing deadline while investigating.
[TF-586-01](TEST-FAILURES.md#58652c91-manual-batch)

## Own asynchronous diagnostic observers

A service connection's lifetime is distinct from an explicit Binder
death registration. For teardown checks, retain an exact death observer
through unbind and retire it on every outcome. When comparing contained
child startup, record each exit separately and let ordinary loader
breakpoints proceed without suppressing genuine exception events.

For a worker startup comparison, correlate each child PID with its own
terminal status under identical containment. Once a launch flag is
changed, require the production authentication and stop path to pass as
well as the isolated initialization probe. See RT-087.

For a deferred availability announcement, test the state after invalidation
at the actual send boundary; retain a positive announcement control.
For paired key exports, check each provider result independently before
either field becomes externally available.

The Android SAF binding fixture now measures callback arrival against
one absolute deadline. Instrumentation-thread scheduling after publication
of the binder cannot by itself invalidate a timely callback.

## ffc93c2e preventive review

At an asynchronous disk handoff, check that admitted data satisfies
the downstream verification unit and capture its generation together
with the eligibility decision (RT-FFC9-01). For opt-in platform probes,
check the individual scenario's result and instrument arming before
using an aggregate success to close a historical failure (TF-FFC9-01/02).

## Signed archive boundary (TF-ED77-01)

A deliberately short archive with a valid signature needs a bounded
content stream. Check the first truncated field independently of the
signer's output. Corrupt the signature, mutate a content byte and append
an envelope byte as separate negative controls. Remove deny-list files
before reusing a test directory across configuration variants.

## Negative workflow fixtures and cross-directory registrations (826f9b268)

For a Perl fixture, witness that the mutation changed the source bytes
before invoking the checker. `/x` discards literal spaces unless they
are character classes or escaped quoting; a prefix-only substring check
accepts `path: .workflow-stage-missing`; and a shared temporary workflow
modified by one fixture function must be restored before the next
function runs. For CMake registrations originating in `tools/`, use
`${PROJECT_ROOT}` for repository-root `tests/` files and keep syntax,
Critic and recursive-discovery inventories aligned. See TF-826F-01/02
and CE-826F-01..03.

## CI-1D89

Compare failed literal matches with the actual diagnostic before changing
a scanner. In Perl extended patterns, quote an interpolated diagnostic
and exercise a key that differs only in whitespace. Check the original
checker exit status separately.

## CI-CB8C

Exercise duplicate trigger keys, inline event lists, fake reusable
callers in comments and bare CTest commands independently. Preserve
physical YAML lines for trigger checks and join continued shell lines
only for commands. Check literal spacing after Perl /x conversions.

Check CTest evidence per command. A listing or a JUnit path in one
invocation cannot satisfy another invocation on the same shell line.
Preserve quoted separators in regular expressions and filenames.

For named native entry points, compare the Java package, source tree,
AIDL descriptors, native lookup strings and emitted JNI prefix. Check
the names of the synthetic report suites and the real suites together.
A matching application ID does not establish a matching class name.

## CI and IPC regressions after 4984bc2bf

For workflow shell snippets parsed as text, normalize backslash-newline
continuations before tokenizing and treat leading numeric redirections
(`2>`, `2>&1`, `1>log`) or embedded unquoted `<`/`>` as operators, not
report paths. Require `set -euo pipefail` in `if: always()` evidence
steps, avoid empty path components in `LD_LIBRARY_PATH`, and check the
resolved tool path instead of an always-true nonempty string.

For single-flight storage request completion, cancellation advice is
first-wins for the one pending slot; stale/replayed IDs consume the
same violation budget in every worker. Authorized flat DHT leaves
must use the same authority predicate for open, replace and remove.
Capture descriptor presence before closing/resetting a received `fd`.

Distribution container checks must distinguish package ownership from
filesystem extraction: official Arch/Artix images set pacman `NoExtract` for
`/usr/share/doc`, `/usr/share/man` and `/usr/share/info`, so verify those
paths through `pacman -Ql`/`pacman -Qlp` while still checking extracted
payload on disk. Fedora's default OpenSSL crypto policy sets
`rh-allow-sha1-signatures = no`; legacy DSA-SHA1 interoperability fixtures
need a `%check`-scoped temporary `OPENSSL_CONF` including
`/etc/ssl/openssl.cnf` and overriding `[evp_properties]` with
`rh-allow-sha1-signatures = yes`, not a package/system policy change.
For Fedora RPM checks, derive source checksum paths from `%{SOURCE0}`
rather than deprecated `%{_sourcedir}`, pass documented rpmlint filters with
`--rpmlintrc` instead of weakening checks, feed large text through grep
here-strings rather than filename operands, and budget for concurrent LTO
builds rather than treating a near-limit container timeout as a product
failure.

## Successful runs and diagnostic inventory

A successful build or test run can still hide warnings, capability skips
and external diagnostics. Review every successful job log (native,
sanitizer, packaging, Windows, OpenBSD, Android) for first-party warnings
and for `Skipped` outcomes; treat a selected count as passed + failed +
skipped, not all-passed. Record a clean-group rerun as separate evidence
only when the workflow actually executes it and rejects skips. Treat
expected CMake negative probes, Landlock ABI notices and toolchain
warnings as external, but keep fixing first-party warnings rather than
suppressing them.

## Type, language and template boundaries

- GCC 15/16 vector range insertion can trigger a false-looking
  `-Warray-bounds` in libstdc++ `stl_uninitialized`; allocate exact
  destination size and use bounded copies for the RSA fixture pattern.
- After migrating to no-argument Asio `cancel()`, remove unused
  `error_code` locals instead of suppressing unused-variable warnings.
- Make enum-to-byte conditionals explicit (`I2CP.cpp:3116`) and qualify
  project namespace constants in tests (`i2p::I2NP_MAX_MESSAGE_SIZE`).
- Use the existing typed test-access seam or explicit template
  instantiation definition for friend/test access rather than widening
  visibility (`NTCP2EstablishTestAccess`,
  `ClientContext::ReadI2CPOptions`). Cast a locked `weak_ptr` to the
  concrete derived type for derived-only methods and null-check it.
- Pinned documentation status tokens (`Implemented / static`, contract
  phrases) are source contracts; editing `docs/packaging/INIT-SYSTEMS.md`
  without the token broke Packaging run `51632966667`, fixed by
  `baefe79ca` and validated by `51635681118`.

## Torrent padding, storage and datagram admission

BEP 47 padding is layout-only: it must never open or create a filesystem
or SAF document, grant storage/selection authority, report a file
complete, select a piece, or be sent through a worker path. Padding
reads synthesize zero bytes and all-padding pieces hash zeros; preserve
the contiguous piece layout while withholding HAVE/serving/promotion.
Validate padding name/size/priority bounds before allocation.

Raw torrent datagrams arrive on the network thread. `RawDatagramAdmission`
must reserve both pending frame/byte count and final stats before
posting to the service thread; saturation drops without posting, and
unbounded pre-post copies are not allowed. The reservation must release
on post failure and clear on Stop; keep pre-post admission separate from
service-thread parsing and per-origin limits.

## Copy-on-write router snapshots and pool lifetime

RouterInfo mutators must clone the address snapshot, modify the clone,
and install it; never mutate a shared snapshot in place or mutate under
the SSU2 introducer mutex while calling `InstallAddresses` (which
recomputes reachability and can re-enter that mutex). Treat the returned
snapshot as owned by the caller.

`MemoryPool<T>` shared owners retain a `shared_ptr<State>` containing
the free list and mutex so deferred/deleter destruction remains valid
after the pool object itself is destroyed. Do not retain a raw pool
pointer in a deleter; destruction paths must not touch freed pool state
or run item destructors under the state lock.

## Windows Session 0 and explicit status

Windows session ID zero is the valid service session, not an error or
"disabled" sentinel. `AcceptBound`, `ConnectBound`, `Peer` and
`RunWindowsWorker` must require a nonzero PID, match session zero
exactly, and reject a failed session query instead of defaulting to
zero. Parse worker PID/session arguments separately so session zero is
accepted while malformed/omitted values and zero PID fail closed.

In storage path lookups, never infer idempotence from a stale `errno`
after a helper returns an error descriptor or value. Return an explicit
`ParentLookup::{Opened,NotFound,Failed}` (or equivalent) status, capture
`errno` immediately after the failing call, and keep source/target
lookup outcomes separate; this is the `TorrentStorage.cpp` recovery
contract.

## Admission skip, language drift and CI evidence

A skipped capability case is not a pass and does not establish the
skipped path. A Fedora `%check` selecting 211 tests with 8 skips is 203
passed + 8 skips without a clean-group rerun. CodeQL default setup can
fail a language with no source files (JavaScript/TypeScript on
`51494472215`); record that as language-configuration drift and keep
cancelled or push-triggered CodeQL-only runs separate from the manual
matrix. Also verify ticket/checker source literals before changing a
workflow diagnostic; `fd127dfa9` fixed the OpenBSD literal cases that
survived the Gradle/vcpkg Dependabot synchronization.

## Interop harness and async completion patterns (2026-12-24)

- A differential runner must hand the harness decoded wire bytes, never a
  `.hex` manifest with comments; keep an echo/negative fixture for the
  staging contract. Java identity interoperability must sign with generated
  CRT-backed signing keys, not a plain key reconstructed from a stream.
- An isolated loopback Java router must disable the installer-resource
  bogon blocklist (`127.0.0.0/8`); otherwise both NTCP2 and SSU2 terminate
  before negotiation. Wait for RouterInfo transport addresses/network ID and
  live TCP readiness before seeding, start Java before native, and make the
  sole peer selectable for native's default high-bandwidth pool.
- Never move an async completion into a helper lambda before the live post
  path; stopped-service delivery must be an inline branch or the posted
  handler sees a moved-from completion and callers silently stall. Cover
  both live and stopped executors.
- Unit fixtures that construct `RouterContext` must parse/finalize config
  defaults; `config::Init()` alone leaves `GetOption` false. Verify peer
  closure with `MSG_PEEK`/EOF rather than treating `Receive(0)` as timeout.
- Test source fixes must match production types: `TorrentFile::Save` takes
  `const uint8_t*`, range loops over `const char*` literals use pointer
  variables, and GCC 16 vector size warnings are avoided by constructing the
  final vector size directly.

## Loopback Java interop readiness and service admission (2026-12-25)

- Java NTCP `EventPumper` treats an inbound TCP connect/close as a failed
  probe and blocks the source IP for 43 minutes. Never check NTCP2
  readiness by opening and closing a socket; use Java's own service state
  and parsed published RouterInfo instead. For an isolated loopback test
  set `i2np.udp.status=ok` so the router does not withdraw reachable
  addresses without a third peer for SSU2 peer testing.
- `RouterThrottleImpl` clamps `rejectStartupTime` to 90 s. Wait out that
  window before starting native itself: `ManageInboundTunnels` and
  `ManageOutboundTunnels` create one-hop router bootstrap tunnels as soon
  as a peer is known, not only when the I2CP client starts. A declined
  bootstrap tunnel sets `IsDeclinedRecently` for 5.5 minutes. Start Java
  first, wait 100 s, then start native and the client; give the client
  360 s for native's probabilistic unproven-profile retries.
- The ant-built Java reference has no jbigi, so `SystemVersion.isSlow()`
  is true and RouterInfo caps include `D` (moderate congestion). Native
  rejects `D` for client tunnel pools but allows it for automatic one-hop
  bootstrap tunnels; load the reference's prebuilt `libjbigi` for the
  loopback harness so the Java peer advertises normal capabilities.
- `I2PService::AddHandler()` requires the base service's running gate.
  Fixtures that call `CreateInboundAcceptor()` directly must invoke the
  qualified base `I2PService::Start()`; setting only `m_Stopping` and the
  inbound-accept flag leaves handler publication refused.
- Never assign over, reset or erase the last `shared_ptr`/member that owns an
  object while holding a lock stored inside that same object. The assignment
  runs the object's destructor with its mutex locked; OpenBSD reports
  `pthread_mutex_destroy on mutex with waiters!` and the lock guard then
  unlocks freed memory (TF-1006). Move the old owner to a separate local
  declared outside the lock scope so destruction occurs after unlock; pin the
  pattern in a compile-free source contract and exercise the repeated
  lifecycle in a focused test. Apply it to callback containers
  (`SSU2Session::SetOnEstablished`/`ClearOnEstablished`) and to storage whose
  own mutex may be held by another caller (`AddressBook::m_Storage` is shared,
  snapshotted for `GetFullAddress`, and retired outside `Stop`'s lock).
- Add per-case stderr progress markers to crash-prone multi-case tests. CTest
  captures them and prints them on failure, letting a platform crash without a
  stack trace identify the active case; keep them when adding cases.
- In an isolated two-router loopback exchange native cannot complete an SSU2
  peer test, so it must be started with explicit trust restricted to the Java
  router (`trust.enabled=true`, `trust.routers=<hash>`). That makes
  `DetectExternalIP` publish reachable `R`, which Java's `allowAsIBGW` requires
  for client inbound tunnels; otherwise the Java client waits forever for a
  LeaseSet. Print seed-mode capabilities so a missing `R` is visible on failure.

## December 25 fixture lifetime and Windows absence (2026-12-25, static)

- `ClientDestination::CreateStreamingDestination()` registers a
  destination that retains its owner, so test fixtures must stop the
  destination/owner synchronously before destruction (stop the
  `io_context` first when no runner exists). Otherwise LeakSanitizer
  reports every registered destination and its zlib streams.
- `string_view` field vectors fed to `CreateDictionary()` must not hold
  inline `CreateInteger()` temporaries. Keep `p`, `upload_only` and
  `metadata_size` values in locals until serialization completes; the
  ASan stack-use-after-scope report points at the temporary `ref.tmp`.
- On Windows, opening a file under a missing directory returns
  `ERROR_PATH_NOT_FOUND`, not `ERROR_FILE_NOT_FOUND`. Absence handling
  for a validated fixed leaf must accept both; an existing link, reparse
  target or non-leaf failure remains `Invalid`.
- A stale torrent tracker request whose torrent stopped, was removed or
  no longer owns the slot must be retired without reporting a tracker
  failure or rearming its deadline. Keep the request object alive only
  until its timer/token reference is released.

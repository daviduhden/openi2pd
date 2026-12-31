---
name: openi2pd-privsep
description: Use when changing openi2pd supervisor/worker architecture, internal IPC framing, capability handoff, process lifecycle or privilege-separation policy, excluding platform-specific sandbox details owned by the OpenBSD and Linux/Windows skills.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd privilege separation

The daemon preflight and the configuration loader share file limits
and boolean parsing. They can still observe different revisions.
Repeat the platform and worker authorization check at use. Keep the
storage root bound across an exceptional retry and release it on a
failed first start. A diagnostic PID grants no authority to signal.
Require direct-child ownership and stable lifetime in exit fixtures.
Check `test-datastorage-client` and `test-freebsd-capsicum`.

For PORT-4502 follow `PermitsUnixWorker` from parent and exec through
`RunWorker.cpp`, `Channel.cpp` and `FreeBSDSandbox.cpp`. Only the two
inherited storage roles use Capsicum. Verify descriptor 4, the fixed
hello, `procctl`, persistent `SCM_CREDS2` with sender PID and role
rights before any request. Preserve the refusal of extra descriptors
in both directions. Check kernel rejection and every restart.
For PORT-4503 use pathname sockets in peer identity tests. NetBSD and
FreeBSD socket pairs cannot stand in for the pathname handshake. Never
infer sequenced packet support on Darwin from the type constant.

Before moving worker requests, trace `PreparePrivsepIdentity` through
role admission, the directory lock, startup cleanup, privilege drop and
the first configuration exchange. `WorkerPid()` is a diagnostic
snapshot only. Keep the lifecycle lock around changes to the child
handle and process observations. Separate failed initial binding from a
failed restart of an already authorized root. Check the real NetBSD,
FreeBSD and Darwin service templates for options overriding policy.

Hold the FS directory lock across daemon fork and final persistence.
Keep the lock descriptor above worker bootstrap slots. Embedded callers
share the lock but lack the daemon supervisor. Reject requested worker
policies before touching storage instead of silently running in process.

## Activate when

Use this skill for the supervisor/worker model, typed internal messages,
descriptor/capability handoff, restart and shutdown ordering, or the
capability boundary between core, logging, storage, network and crypto
components. Use `openi2pd-openbsd` or `openi2pd-linux-windows` for the actual
sandbox/IPC primitives.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The current tree is
**not** fully privilege-separated. The log worker and supervisor have a real
process boundary with historical Linux runtime evidence. The opt-in torrent
payload-storage, data-storage and router-storage workers are separate processes
implemented by static analysis; focused Linux/OpenBSD worker cases have passed
on recorded revisions, while negative tests and broader roles for the selected
candidate remain pending. The
Android SAF broker is a separate app-private process, not router-wide
separation. Do not describe the core or Android router service as fully
separated.

## Inspect first

- `privsep/Protocol.h`, `Channel.*`, `Worker.*`, `Supervisor.*`,
  `RunWorker.*`, `LogWorker.*`, `RouterStorage.*`, `TorrentStorage.*`.
- `daemon/i2pd.cpp`, `daemon/Daemon.*`, `daemon/UnixDaemon.cpp` and the
  platform server/worker entry points.
- `libi2pd/Log.*`, `libi2pd_client/TorrentStorageWorker.*` and any callback
  that crosses the process boundary.
- [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md)
  and [`../../../docs/security/ipc-protocol.md`](../../../docs/security/ipc-protocol.md).
- The current `PRIVSEP-*` rows in `.agents/tracking/TODO.md`; many are still implementation
  tasks, not test-only work.

## Reference sources

- [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md)
  — current capability matrix, target invariants and remaining stages.
- [`../../../docs/security/ipc-protocol.md`](../../../docs/security/ipc-protocol.md)
  — transport, frame, message types, authorization and failure behavior.
- [`../../../docs/security/process-capabilities.md`](../../../docs/security/process-capabilities.md)
  — per-process capability expectations.
- [`../../../docs/security/threat-model.md`](../../../docs/security/threat-model.md)
  — assets and failure scenarios.
- [`references/worker-checklist.md`](references/worker-checklist.md) — protocol
  and lifecycle review checklist.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. who creates, authorizes, descriptors and reaps each child;
2. every message type, direction, request-id rule and bound;
3. inherited descriptors and capability handoff before/after sandboxing;
4. restart, timeout, EOF and partial-write behavior;
5. every fallback to the monolithic path;
6. tests that exercise negative capabilities and cross-UID/peer checks.

## Parallel implementation

- Split by protocol message family or independent worker backend. Do not let
  two agents edit `Protocol.h`, `Channel.*`, `Worker.*`, `Daemon.*`,
  `RouterStorage.*` or `TorrentStorage.*` concurrently.
- Platform mechanisms belong to `openi2pd-openbsd` and
  `openi2pd-linux-windows`; this skill owns the transport-neutral contract.
- The coordinator reviews shared interfaces and any change to the daemon
  startup order.
- Keep storage/network/crypto migration separate from logging; do not bundle
  an unrelated worker into a logging fix.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to IPC authority, descriptor ownership, shutdown and worker boundaries.

- Version the protocol; reject unknown versions and types. No downgrade or
  “best effort” mode.
- Bound every frame, field, queue, request id and timeout before allocation.
- Use operation-specific descriptors, never a generic `write_file(path,data)`
  or arbitrary descriptor-passing API.
- Verify inherited descriptor type and peer credentials; reject manual or
  cross-UID invocation.
- Apply the child sandbox before accepting requests. Never send a directory
  descriptor after `pledge`; use the established inherited-root or
  supervisor-bootstrap design.
- No silent fallback to core file/network access when isolation was requested.
  Fail closed and report the failure.
- Preserve shutdown ordering: stop intake, drain bounded work, stop children,
  reap, release descriptors. Do not replay ambiguous writes.
- Document the current capability matrix honestly; implementation of one
  worker is not global separation.

## Optional desktop clients are not router workers

Mail/IRC clients, shared application support and provider adapters never
link `libi2pd`, `libi2pdclient` or `i2pd_privsep`. The POSIX OpenPGP helper
retains its forked confined process; the Windows binding currently runs
GPGME in standalone `i2pd-mail` and is documented as pending helper
isolation. Windows OTR stays inside `i2pd-irc` with its dynamic provider.
Do not reuse router worker roles without a separately reviewed role policy
and capability mapping.

## Known issues and decisions

Keep first-time DataStorage configuration transactional. An acknowledgment
must match the new generation, request ID, operation and zero artifact
kind. Refusal or failure releases the candidate root. A later recovery
keeps its existing root. Inspect CONC-4509 and the synthetic client cases
before changing process replacement, stop or diagnostic PID ownership.

The optional mail provider forks before terminal initialization and
credential input. Review `mail/OpenPgpWorker.cpp` separately from the
daemon supervisor. Check inherited descriptors, credentials, sequence,
bounded cancellation, retirement, EOF and import ambiguity. The helper
uses the local-socket filter on supported Linux targets. OpenBSD permits
a local GnuPG engine outside the router pledge. Do not equate the shared
desktop UID with distinct OS ownership or forward a private key.

For Windows rejection fixtures, queue the invalid hello before starting
the legitimate client. Retain the malformed peer until rearm so an
early disconnect cannot stand in for a decoding failure.
- Verify a monitor restart through `lastRestartGeneration` in the
  Ready snapshot. Polling a transient state can miss the whole backoff
  while the lifecycle lock is busy. Check the authenticated replacement
  separately with a live request.
- Check typed refusals against request ID, operation and nonzero
  error code. Never forward arbitrary worker detail to a client.
  Validate successful configuration reply bodies separately.

- Trace StorageRequestSequence from configuration through the first
  operation, a canceled ID, a replay and the next valid ID. Check
  private snapshot and staged artifact retirement independently.

- When extending StorageArtifact, update the exhaustive DirectPath
  switch in tests/test-artifact-storage.cpp alongside the worker and
  direct backends. Verify fixed root leaves, exact size boundaries,
  unchanged prior bytes after rejection and idempotent removal.
- The I2PControl credential is `StorageArtifact::I2PControlCredential`
  kind 14 with the fixed leaf `i2pcontrol.passwd`, max 1024 bytes,
  chunk-framed, atomic private replace and class 21 in
  `ClassifyPrivateInput`. The worker synthesizes the `I2P0` absence
  marker only for ENOENT at the fixed leaf and rejects an existing file
  whose content equals that marker. Pending credential buffers and the
  delegated read buffer must be cleansed. Direct and delegated writers
  must both go through `AtomicWritePrivate`/delegated storage; an
  unreadable or malformed credential fails startup rather than falling
  back to plaintext.
- Sybil persistence adds write kinds 15 (`SybilBlocklist`, fixed
  `sybil-analysis/blocklist-sybil.txt`, 1 MiB, `SYB0` absence marker,
  class 22) and 16 (`SybilReport`, canonical
  `sybil-analysis/results/sybil-<uint64>.txt.gz`, no leading zero, 1 MiB,
  class 23, no absence marker). The worker pre-creates both fixed
  directories owner-only before sandboxing; writes/removes/list validate
  intermediate directories without following links. Direct mode validates
  parent components and owner/mode (`0700` write, no group/world write
  read/list) and supports a bounded scan (4096 scanned/1024 returned,
  newest-first). `InstallArtifactStorage` takes an optional lister;
  installed artifact capabilities without a lister fail closed rather
  than scanning locally, and a lister-only installation never authorizes
  writes/reads. Tests for kinds 15/16 and classes 22/23 live in
  `test-artifact-storage`, `test-datastorage-*`, `private-input-worker-fixture`
  and `test-privsep-protocol`.
- Blind-cache persistence is `StorageArtifact::BlindCacheFile` kind 17 at
  the root leaf `router.blindcache.dat` (max 64 KiB, chunk-framed, private
  0600 atomic replacement, `BLC0` ENOENT-only absence marker, private input
  class 24). The worker rejects a stored marker file; direct
  `ReadBlindCacheStorage` requires a regular single-link private leaf with
  no-follow, validates size and cleanses output. An installed artifact
  capability without a reader fails closed and never falls back to the
  direct file. NetDb loads only after storage readiness, suppresses writes
  on read/parse damage for that generation, writes coalesced dirty
  revisions outside the cache lock, and never writes from Stop or the
  destructor.
- Family enrollment reads the reference with class 20, independently
  of the family key selector. Write/remove kind 13 only touches the
  fixed reference leaf. Reject short files that mimic absence. A lost
  write acknowledgment blocks new edits until startup resolves state.

- Traffic history uses separate write kind 12 and read class 19.
  Keep the exact private leaf and record size aligned with
  `TrafficHistory::Archive`. Exercise removal and distinguish the
  absence marker from a forged short file or an interrupted read.
  Keep file operations off transport callbacks
  and join the archive writer before revoking artifact authority.

- Address notes use private input class 17 and the existing
  AddressBookState writer. Return the initial version header only
  on ENOENT at the fixed leaf after validating its parent directory.
  Refuse a missing parent, empty file, link, oversized record set or
  worker failure. A refused read must never authorize creation.

- The limits-v1 leaf shares the fixed torrent state namespace.
  Keep its independent 11-byte ceiling on load and replace even
  when another fixed leaf admits larger catalog records.
- Keep startup-v1 in the fixed torrent state namespace. Apply
  its four-byte ceiling to both metadata open and replacement,
  independently of the caller's policy codec.
- The torrent Capacity query has no operands. Obtain availability
  only from the pinned root descriptor, round to whole MiB and
  preserve unknown separately from zero. Never retry by pathname.
- Torrent scratch uses a single anonymous inode under the delegated
  root. Exercise second-open rejection, the upper byte boundary, stale
  handles and ordinary payload operations on the same worker. A scratch
  handle never grants a path or promotion operation. Kernel support for
  unnamed temporary files is filesystem dependent on Linux.

A root CI run of test-i2pcontrol-socket must create the first socket
pair before dropping credentials in a child. Compare its refusal with
admission of a fresh pair after the drop. Same-UID tests alone cannot
establish rejection of a peer with a different UID.

Trace directory ownership across startup, daemon fork and shutdown.
The lock must precede key writes, survive rollback and outlive the last
router write. Check descriptor collisions with bootstrap slots 3..5
and ensure workers cannot retain the lock across exec. Drain persistence
while storage authority is still available.

- Check the platform table in process-capabilities.md against the
  actual role switch and daemon startup path. Record separately who
  opens, writes and publishes each file. A Windows staging handle
  delegates the write while replacement stays in the parent. Compare
  Android process claims with all manifest components and their UID.

- Trace `privsep/Network.cpp` from delegated SSU2 admission through
  the worker's post-bind filter, per-operation generation, sent mask
  and run retirement. Keep the 256-packet outbound queue separate
  from the eight-record transaction and the existing SSU2 receive
  queue. Test stale generation, partial batch and impossible sent
  masks in `test-privsep-protocol` and sealed loopback I/O plus denied
  socket and file creation in `test-privsep-linux-sandbox`.

Review direct file output in Log::Process and final flushing in Log::Stop
independently. Both switch on eLogFile but only the writer owns a message.

Direct file reopen must check the old stream identity after secure
open, including when both paths match. Verify the first complete write
separately. A delegated sink cannot acknowledge a local reopen or use
the direct file as a fallback.

- Stack worker-identity nonce/record copies use StackSecretWipe, including
  partial provider output and vector-allocation unwind. The prepared
  check-worker-secret-wipe.cmake contract pairs each local identity array
  with its guard and rejects guard-removal mutations. Returned authentication
  records keep their required payload; the guard owns only stack copies.

- A bounded Stop can leave a child alive. Reserve retirement capacity before
  fork and transfer the reservation with process ownership; destructor/move
  must publish retained PID/pidfd without allocation instead of discarding it.
  Disown also retains a positive child in the process-local reaper, rather
  than transferring wait authority to a second owner.
  Channel-only workers use AdoptChannel and consume no reap reservation.
  Deferred drains only reap/close, never signal; daemon/supervisor ticks
  prevent idle retained children from waiting for another spawn to be reaped.

- Resource-transfer review includes exceptions after child creation and
  before containment/publication. An owning process handle alone may close
  without terminating a suspended unassigned child. Keep a no-allocation
  rollback guard across metadata/error construction, assignment and resume;
  preserve the original exception and the cleanup outcome's evidence limits.


- A retired RPC channel can still own a child awaiting lifecycle cleanup.
  Diagnostic WorkerPid reports that ownership, not readiness. Fixtures must
  pin retained identity, then verify reaping on replacement and explicit
  Stop. Observe killed-child exit without consuming its wait status before
  issuing one failed RPC; polling by repeated writes can mutate live state
  and multiply the timeout by the retry count.

- Descriptor-bearing RPCs use the same absolute send/receive deadline as
  descriptor-free transactions. Carry metadata's outer deadline through
  begin/open, every chunk and final commit/release/abort. Channel Until APIs
  permit an immediate attempt at expiry, so mutation owners must reject
  expiry before calling them. Retire uncertain/late authority without a
  fresh cleanup RPC or claiming that a commit rolled back. Deferred child
  reaping, mutex admission and process startup are separate lifecycle bounds.

- A scoped descriptor alone does not make root publication transactional.
  Stage allocating path conversion before retiring the previous root, then
  commit the matching path with a nonallocating swap alongside descriptor,
  device and inode. RouterStorage and DataStorage share this boundary;
  subsequent worker configuration remains a separate failure interval.

- Failed-reap move assignment and destruction transfer to PRIVSEP-017's
  bounded process-local retirement registry. Keep phase-budget checks
  separate from deferred ownership/drain controls. The historical disabled
  on-demand broker has its own waitpid list; reactivating it requires one
  reap owner compatible with Disown, not two independent waiters.

- Capability fixtures emit a fixed non-secret reason through
  tests/capability-skip.h before return code 77. Distinguish root runners,
  missing account data and absent kernel controls. A reason improves evidence; it does not validate skipped
  worker handshake, resource transfer or shutdown paths.

- POSIX ChildStopBudget partitions one entry deadline across advisory send,
  graceful exit, TERM and final reap. Keep absolute Until APIs through each
  phase and retain PID/pidfd when final reaping fails. Nonblocking liveness
  probes defer after EINTR; startup hello reads become nonblocking before
  their first byte and share one deadline across partial records/signals.

- Supervisor admission must preserve its steady-clock transaction deadline
  across toolchains. GCC 14 libstdc++ timed_mutex instantiation under TSan
  can reference an unavailable clocklock member. Review the complete clock
  path and use the portable deadline gate, not wall-clock conversion or
  a fresh relative timeout. Keep gate wait and protected work separate.

- Composite broker operations pass one absolute deadline through timed
  admission, send and every stale-reply receive. Do not convert remaining
  time back into a fresh relative receive budget. Channel Until methods
  retain the existing immediate-at-expiry behavior; transaction owners
  check expiry before starting another mutation or draining another reply.

- SOCK_SEQPACKET readiness is conservative: after one record drains, a
  smaller send can succeed while POLLOUT remains false. Try MSG_DONTWAIT
  first and poll only after EAGAIN, preserving the original deadline.
  Pair the zero-budget success case with saturated-queue failure and
  unchanged-record assertions; a pre-send poll must not gate that attempt.

- POSIX refusal sends inherit a steady-clock time point through the private
  SendWithFdUntil path. Do not convert remaining time back into a relative
  public send: preemption can otherwise rebase the original receive budget.
  Keep the 250ms refusal cap and the earlier finite deadline together. The
  source contract pins direct absolute propagation; backpressure execution
  remains a separate runtime regression. Windows now has a separate Until
  path; its kernel-reaping and mutex-admission limits belong to the platform
  skill, not the POSIX deadline guarantee.

- Ping, Pong and Shutdown have zero-byte payload ceilings in the registry.
  A buffered EOF/authentication fixture must send an empty payload; its
  encoded header still supplies a nonempty transport record. Keep a negative
  send control and a valid same-channel send so registry rejection cannot
  prevent the test from reaching the intended EOF or identity check.

- Keep storage documentation precise about authority and failure. Payload
  Read/Write/Release use handles, but namespace and metadata operations can
  carry validated root-relative names. SafeStoragePath is lexical validation,
  not filesystem containment. A failed write or directory fsync can follow
  an actual mutation; a failure reply does not promise rollback. Decode
  validates framing without authenticating the transport peer or authorizing
  the endpoint operation.

- Capability vocabulary and allowed role masks are different contracts.
  Exec remains a named bit so parsers and policy reviews can reject it;
  its presence in the enum never requires granting it to a role. Matrix
  coverage tests must explicitly require zero Exec grants while retaining
  positive coverage for the other capabilities. Never satisfy a generic
  "every bit is used" assertion by broadening a sandbox's target mask.

- A Windows accept timeout alone cannot distinguish a loader or mitigation
  failure from an unauthenticated live worker. Sample the process handle
  with a zero-time wait before terminal cleanup, then retain only a numeric
  exit status or a fixed liveness outcome. Cleanup itself terminates the
  child, so sampling afterwards loses the original evidence. Never collect
  the command line or spawn nonce. A supervisor test skipped at this seam
  supplies no authenticated-worker or restart validation.
- Capability target masks are not universal live platform profiles. The
  exec-free supervisor target is enforced by OpenBSD's pre-created workers;
  Linux still forks/execs replacement log workers. Its implementation must
  be inspected separately before claiming target enforcement. The disabled
  OpenBSD storage-broker row likewise proves no live Linux provisioning
  boundary. Keep role descriptions explicit when changing either backend.

- A single-flight data-storage response must match type, decodable payload,
  request ID, worker generation and artifact kind. Typed Error must also name
  the pending operation. Any mismatch retires the channel before returning:
  a real reply left queued would desynchronize every following request.
  Never replay an ambiguous write/remove. Client Busy is not evidence that
  the channel survived; distinguish it from a correlated wire Busy refusal.
  The negative source contract pins this path; malformed worker reply
  injection remains a dynamic regression gap.

- Unix startup abort calls `StopPrivsepWorkers` after init may already
  have created artifact and router storage workers. Review this abort
  inventory alongside normal stop and DaemonInit rollback. Revoke each
  installed callback before reaping/resetting its client; router writes
  keep a rejecting callback and delegated artifacts fail closed without
  a backend. Stopping only the log worker leaves initialized authority
  and children alive after failed startup.
- A transport-neutral encode helper must enforce semantic path rules at
  construction as well as decoding. `EncodeConfigureDataStorage` rejects
  empty and relative roots before framing, matching its decoder's absolute
  path contract; keep positive and negative producer/consumer tests paired.
- An empty `SOCK_SEQPACKET` record without descriptors is consumed as an
  empty record, not EOF. An empty record carrying `SCM_RIGHTS` is invalid:
  close the received descriptor, return a protocol error, and prove the
  channel remains usable. Do not accept an untyped capability.
- A successful worker configuration handshake does not prove the process is
  stable. Preserve the shared restart backoff across rapid worker deaths;
  `StorageClientRestart::NoteReady()` starts a generation interval without
  replenishing its budget. Only a validated operation reply after 60 seconds
  may call `NoteStable()` to restore it. Failure observation, aggregate uptime
  across generations, setup latency and backoff waits never establish healthy
  service. Eight consecutive unstable failures stay terminal until explicit
  owner `Start()`; `CanAttempt()` is a pure deadline/budget query and cannot
  revive exhaustion. The same clock-only policy runs on every platform;
  Windows worker entry points remain fail-closed stubs. Failed replacement
  setup closes its child/channel before waiting again. Keep deterministic
  slow-crash, delayed-setup, stable-boundary and terminal-budget cases in
  `test-datastorage-protocol`, and real client recovery in
  `test-datastorage-client`; execution remains pending manual CI.
- A receive loop owns one fixed-capacity record buffer: a tolerated refusal
  continues the loop and must decode a `string_view` of the record. Never
  `resize` the storage, or the next frame is truncated and reported as a fatal
  ancillary-data fault. A typed `Error` may only name a type with a registry
  row (POSIX and Windows), otherwise the peer cannot decode its refusal.
- Keep `SOCK_SEQPACKET` recovery tests within portable atomic-record sizes.
  To detect a receive buffer accidentally left at the 16-byte IPC header, a
  17-byte frame is sufficient; maximum payload boundaries belong in codec
  tests, not a kernel-dependent socket send assertion (`TF-060`).
- Derive the frame type from the capability actually attached:
  `ConfigureLogFd` is `RequiredFile`, so a syslog sink or the supervisor proxy
  path must send the descriptor-free `ConfigureLog` or the worker rejects the
  frame before parsing it. Isolated log workers accept only syslog or an
  explicit file path; reject foreground/stdout because worker stdio is pinned
  to `/dev/null`. The supervisor stale-reply drain is bounded; `Cancel` stays
  advisory.
- A Windows worker is always inside its Job Object: refuse
  `useJobObject=false` and a non-valid job handle instead of skipping both
  `JOB_LIST` and assignment. Build one mutable command line per
  `CreateProcess` attempt, and release the listener/pipe name with the
  generation.
- A supervisor test must spawn through `RunWindowsWorker`; a hand-written
  Ping loop never sends `WorkerHello`, so `AcceptBound` times out and the
  test degrades to a skip.
- Windows spawn attributes are pointer-valued and must outlive
  `CreateProcess`; a block-local mitigation/capability struct yields
  `ERROR_INVALID_PARAMETER`. Profile SIDs from userenv use `FreeSid`.
  Nested jobs keep every containment/resource limit but cannot carry the UI
  restrictions; report the reduction and never fail a contained worker for it.

- Direction is a compile-time registry property. A request is received by
  workers only (the Windows pre-dispatch `WorkerHello` is the single
  exception); a reply reaches the requesting side and never a pure worker;
  the typed `Error` is receivable by every endpoint so a refused frame can be
  read instead of refused again. Only the core sends `Ping`.
  `ValidateDirectionInvariants()` must iterate the whole table.
- The shared restart ladder's eight waits total 61.75 s (the eighth is the
  30 s cap), so it spans more than one stable period. It is a count budget
  with a terminal state, not a rolling window; `NoteStable()` must not revive
  an exhausted budget.
- The Windows accepting side must read one bounded frame before
  `ImpersonateNamedPipeClient`, because named-pipe impersonation adopts the
  context of the last message read. Decode only that bounded `WorkerHello`
  and reject PID/session/identity/role/nonce mismatches before any dispatch
  or reply; a malformed frame closes without a response. Tests must cover a
  malformed frame followed by a valid hello on the same listener.

- Do not claim global privilege separation. The log worker has historical Linux
  evidence; payload storage, router storage and the Android SAF broker are
  static boundaries pending CI/device validation. Direct SSU2, RouterInfo
  signing and SU3 extraction are opt-in, with separate roles.
- Trace a signed reseed from the core's pinned key through
  `privsep/ReseedVerifier.cpp`, the worker's second verification and
  `Reseeder::Publish`. A partial upload or reply cannot reach admission.
  Preserve the 20-second batch deadline across chunks, post-fork setup,
  pre-pledge startup and absence of in-core fallback on channel failure.
  `test-router-storage` exercises the real worker on Linux and OpenBSD.
  `test-su3-bounds` also covers a verifier lost after authentication.
- Worker channels are descriptor 3; OpenBSD storage inherits the authorized root
  at fd4 and installs its own sandbox. Never send a directory FD after pledge.
- IPC bounds and typed errors are normative in
  `docs/security/ipc-protocol.md`; raising frame/text limits requires a threat
  model and migration review.
- Negative capability, storage failure, broker restart and sanitizer tests
  remain pending; see [`references/worker-checklist.md`](references/worker-checklist.md).
- `Channel::ReceiveWithFd` must keep ancillary parsing, the empty-record
  credential check and the empty-record budget inside the same retry loop as
  `poll`/`recvmsg`; a zero-length SOCK_SEQPACKET record is not terminal unless
  a hangup/error event accompanies it.

- `privsep/Capabilities.h` is the single role×capability authority: no target
  role may set `ExternalNetwork` **and** `PersistentWrite`. The core's legacy
  row keeps the write bit on purpose; never delete it to make the matrix
  "green" before the network/crypto split. A policy builder existing is not a
  backend.
- A worker role is bound to its spawner by `[role-id | 16-byte CSPRNG nonce]`
  on a pre-fork pipe, read from fd 5 and closed before the channel or sandbox.
  Never move that record to argv/environ/logs/the protocol channel. Descriptor
  contract: 3 channel, 4 inherited root (OpenBSD), 5 identity, ≥6 closed.
- `privsep.artifacts` delegates the netDb RouterInfo cache, peer profiles and
  destination private keys to the data-storage worker with canonical names,
  staging slots and no-follow publication. Destination keys and managed
  identities are create-only. Check `PublishNewPrivateFile` on Unix and
  the held Windows parent plus owner/SYSTEM DACL. Installation forbids
  local fallback, including after a worker retires. Exercise interruption
  between link and unlink and rejection of the resulting extra link.
  For private class 25 require the complete 71-byte v8 selector, canonical
  base32 and one supported type. Check the exact lengths and `DK00`
  rules in [the IPC inventory](../../../docs/security/ipc-protocol.md#registered-private-inputs).
  An opaque write name must never imply private-read authority.
  Audit private reads against `ClassifyPrivateInput` independently
  of write classes. Match every caller limit and leaf on both sides.
  Require one open snapshot, consecutive requests, full selector echo
  and exact extent before exposing any bytes. Exercise nested TLS reads
  after releasing the channel lock and deny local fallback on transport
  failure. Keep the bootstrap network plan outside this contract.
- Trace delegated RouterInfo bytes through startup, stored visits and
  lazy buffer restoration. Require the exact shard, hash, signature
  and, on restoration, the prior timestamp. Distinguish a failed
  read from a completed read of an invalid descriptor before removal.
  Check profile loads against a conflicting local file and observe
  removal refusal with expired fixtures. Reads and idempotent removals
  must leave missing shards absent. Directory enumeration and profile
  expiry metadata remain in the core.
  Review garlic tag retirement before publication, and
  preserve preprovisioned tunnel key reads without granting arbitrary
  creation. Trace identity, ETag, index, backup, tombstone, source and
  subscription changes through the same dispatcher. A hosts export
  has no delegated path. Other core writes still exist.
- For classes 4..8, distinguish a zero-byte removal from an eight-byte
  empty-state write. Pin the canonical extent, consecutive IDs, matching
  kind and name, contiguous offsets and shared deadline. Check aborted
  multi-frame work against a prior file and verify the original classes
  still use a single frame. Keep the worker link independent of libi2pd.
- `privsep/DataStorage.cpp` keeps standalone codecs for artifact names so the
  worker does not link the core library. I2P base64 uses its `-~` alphabet and
  `=` padding; the lower-case base32 encoding emits a zero-filled final
  five-bit symbol without `=` padding. Keep these details aligned with the
  core codec and its parity tests when changing artifact-name handling.
- Storage clients are generation-fenced and restartable; never replay an
  ambiguous write, and return `Busy` at request-id exhaustion instead of
  killing the client. OpenBSD cannot respawn an exec'ed worker after the
  runtime pledge, so a lost data worker is terminal there until restart.
- Log records are sanitised (UTF-8/C1), secrets are redacted by key name, the
  default sink stops at 64 MiB. Check the supervised ConfigureProxy
  path separately from legacy descriptor transfer. With logrotate,
  validate both worker-opened files before confinement. Recheck sizes
  on standby promotion. Match each delivery to its request under one
  deadline and never retry an ambiguous write. Confirmation means
  stdio flush, not durable storage. The UI shows the last observed
  file slot and installed callbacks, not current process health.

- `privsep/Protocol.h` is the single `MessageSpec` authority (min version,
  direction, receivers, per-type ceiling, descriptor policy). Do not add a
  second role switch in a worker, backend or test; change the row. A worker
  receives request-direction types only; the requesting side receives replies
  only. `Pong` is the worker-to-core reply; a non-core endpoint may receive
  `Error` and `TorrentStorageSupervisorReply` (the supervisor/broker issue
  their own requests).
- The Windows server reads and consumes the spawn `WorkerHello` inside
  `AcceptBound()` before impersonating the client and before setting the
  channel's core role. It uses `OpenThreadToken(..., TOKEN_QUERY, TRUE, ...)`
  so an identification-level client token can be queried without gaining
  impersonation authority. A later hello is a bounded typed refusal, not
  another identity transition; the core endpoint may send only that refusal's
  typed `Error` in addition to normal requests.
- Versioning is per type: `DataStorage*` requires v3, `Cancel` requires v4,
  Windows `WorkerHello` requires v5, direct UDP worker operations require v6,
  `RouterStorageReadRequest` (46)/`RouterStorageReadReply` (47) require v7,
  and current `PROTOCOL_VERSION = 8` adds `DataStorageListRequest` (48,
  5 bytes) and `DataStorageListReply` (49, `10 + 8*1024` bytes) while raising
  the private-input selector ceiling to 96 bytes (request 109, reply 8305).
  Legacy v6/v7 private-input frames retain the 49-byte selector / 62-byte
  request / 8258-byte reply ceilings and are rejected as `UnsupportedVersion`
  above them. Keep the per-type floors and ceilings in the registry; a newer
  type in an older header is `UnsupportedVersion`. Never reinterpret it or
  fall back to the 64 KiB frame maximum.
- Version 8 report listing is `u32 generation | u8 kind` (only kind 16),
  descriptor-free, received only by `DataStorage`; the reply is received
  only by `Core` and carries status/kind/generation/count/truncated/reserved(0)
  followed by strictly descending newest-first `u64` epochs (0..1024,
  max 8202 bytes). The worker scans at most 4096 directory entries, ignores
  invalid/unsafe report leaves, and replies Rejected on generation mismatch.
  `DataStorageClient::ListReports` is single-flight, generation/request-ID
  correlated, deadline-bounded, drains advisory cancellation and never
  replays; malformed/uncorrelated replies retire the channel.
- Version 7 router-file reads are `u32 generation | u8 file id (1..4) |
  u32 limit`, descriptor-free, received only by `RouterStorage`, with a
  9-byte request ceiling and a 14 + 32768-byte reply ceiling received only by
  `Core`. Zero limit is a length query; nonzero limits 1..32768 bytes. The
  worker pre-checks with `fstatat(AT_SYMLINK_NOFOLLOW)`, opens no-follow and
  rechecks regular owner/single-link/inode/size before reading; failure or
  read-short scrubs output. The client accepts only matching generation,
  file id and request id; an `Error`, malformed reply, stale generation or
  lost reply retires the channel and never replays. Unix worker reads use
  only the four fixed leaves; Windows keeps its supervisor read path.
- The daemon installs a router persistence reader before `RouterContext`
  initialization and clears it before stopping the router-storage worker.
  A configured `privsep.routerstorage` or `privsep.routersigner` without a
  reader fails closed. Linux router signing requires delegated router
  storage in foreground, no-family, default-network mode; a failed or
  stopped signer closes the channel, calls `Stop(500)` and falls back to
  `Disown()` on error so the child is reaped under the shared budget.
  `RouterSignerWorkerPid`/`WorkerPid` are diagnostics only, never readiness.
- Serving endpoints use `EnforcementPolicy::Endpoint`: registry descriptor
  presence/kind, a typed `Error` for an attributable fault, at most 8 tolerated
  faults. A frame is attributable only with magic+version+length agreement;
  credential failures stay fatal. A wrong-role frame is a bounded refusal, not
  a worker exit; a duplicate `ConfigureLog` is a refusal too.
- `Cancel` is advisory. Never treat it as a rollback, never replay an ambiguous
  request, and drain the outstanding reply. `Busy` is not a poison state.
- An idle receive timeout must never close a channel (the Windows pipe used to
  do so). A pre-opened log descriptor must be bound to the configured path by
  dev/inode, owner and single link count before use.
- `imsg` cannot carry a frame above 16 KiB (the OpenBSD adapter owns that
  ceiling); no explicit version-negotiation handshake exists yet. Do not claim
  either as implemented.
- The service manager signals the main router process only; workers are
  stopped inside the daemon's ordered stop. A group/cgroup-wide stop bypasses
  that ordering. The 600 s drain/660 s stop budgets and per-manager values are
  owned by `docs/service-management.md` and `openi2pd-packaging`; do not
  restate them here.
- New tests use `i2pd_add_test()`/the explicit `add_test()` contract: label,
  `TIMEOUT` (120 s, 300 s under sanitizers), `SKIP_RETURN_CODE 77` instead of a
  passing skip, and `RUN_SERIAL` for fork/sandbox/storage workers. Workflow
  guards are owned by `openi2pd-ci`.

- OpenBSD worker identity is resolved once (`privsep.user`/`privsep.group`,
  bounded NSS, uid 0 rejected) and dropped in the forked child with
  `setgroups(0,nullptr)`, `setgid`, `setuid` plus verification. A root core
  with isolation and no configured identity fails startup; it is not silently
  degraded. The core itself is not chrooted or dropped.
- The hello record is 25 bytes `[role|nonce16|uid|gid]` written after the drop
  on fd 5; require exact length, role/uid/gid agreement and uid != 0. Descriptor
  contract: 3 channel, 4 inherited root, 5 hello, 0/1/2 `/dev/null`, >=6 closed;
  close fd4 for roles without a root. The executable is frozen from
  `argv[0]`/`realpath`, never `$PATH` or `/proc`.
- A worker accepts a channel peer with its own uid or, when unprivileged, uid 0
  (the delegating root core). A delegated root must be owned by the worker uid.
  `AdoptValidated` on a broker-forwarded socket uses the worker uid.
- No OpenBSD policy may name `exec` or `error`. The supervisor pledges
  `stdio proc` only: one active and one reserve log worker are created and
  configured before the policy, and the reserve is promoted without exec. The
  on-demand storage broker is disabled because it needed fork/exec after its
  own sandbox. Torrent reservations are detached pre-pledge channels
  consumed by canonical path and descriptor identity. No waitable child,
  returned directory descriptor or post-pledge launcher is needed.
  Keep `OPENBSD_PLEDGE_EXECPROMISES = nullptr`; the
  first set adds `unveil` and must be a superset of runtime. No execpromises,
  no inherited unveil assumption.

- Linux channels use a `PeerExpectation` because `SO_PEERCRED` is the creator's
  snapshot. Set it in `CreatePair`/`Adopt`/`AdoptValidated`/spawn: core side
  worker uid/gid + child pid, worker side own uid or root, adopted broker socket
  worker uid with an empty receive queue.
- Drop capabilities in the spawn child before `setuid`/`execve`; verify
  `no_new_privs` and an empty capability set in `RunWorker`. Reset ignored
  signals. Do not reintroduce a post-drop-only `capset`.
- Linux storage seccomp denies connection/exec/fork syscalls and Landlock denies
  `EXECUTE`; install the socket/capability lockdown before the configure frame.
  Only `*-inherited` roles/broker accept a root; fd 4 is closed otherwise.
- Linux cgroup-v2 limits are optionally wired through
  `ApplyLinuxConfiguredCgroupV2Limits` in `RunWorker` and role profiles /
  `ApplyLinuxSupervisorSandbox`. The three environment variables
  `OPENI2PD_PRIVSEP_CGROUP`, `_MEMORY_MAX` and `_PIDS_MAX` disable wiring only
  when all are completely unset; any present malformed, empty, incomplete or
  non-delegated value fails closed without echoing configured values. Limits
  apply after the capability drop and before Landlock/seccomp. The supervisor is
  in the privileged pre-exec namespace role table and applies its bootstrap
  namespace, capability drop, cgroup limits and AF_UNIX filter before children,
  without claiming a Landlock domain for the exec'ed log child. Cgroup writes are
  non-transactional: a later failure leaves limits/membership applied, so
  terminate the worker and retry only with a fresh delegated cgroup. Global
  admission, supervisor-status IPC, unified stop/restart budgets and worker-side
  core-pid binding remain open (`PRIVSEP-031`).

- Windows worker IPC is a message-mode Named Pipe authenticated at accept by
  PID/session/user SID/integrity/AppContainer SID plus a `WorkerHello` nonce.
  The server reads the bounded first frame before impersonating the client,
  retains the last rejection in a timeout diagnostic, and binds the role only
  after the identity and hello proof, then `WindowsChannel::Receive` enforces
  the shared registry. `Accept()` is test-only. A completed-during-cancel read
  is delivered, not dropped.
- Windows separation is AppContainer-based: low-privilege containers without
  `internetClient` for storage/log/crypto/admin, an Internet-capable container
  for network, and no role with both an Internet capability and a write root.
  Grant only the delegated root to the container SID and refuse reparse-point
  grant paths. Supervisor uses a restricted token; never silently substitute
  it for a container role. Accepted pipe peers must match the requested
  AppContainer LPAC status and SID; a peer SID lookup failure rejects the
  channel. Worker spawn accepts only absolute executable paths without NUL,
  drive-relative prefixes or device-namespace ambiguity, and policy-only
  Network/Crypto/Admin roles fail before profile or process creation.
- `WindowsWorkerSupervisor` owns one role and restarts under the shared budget
  with generation fencing; `StartMonitor()` is an opt-in single-use
  `std::jthread` that observes idle worker death, is refused for the one-shot
  reseed verifier, and is joined under `m_MonitorMutex` before lifecycle,
  channel, container or pipe reset (lock order monitor -> lifecycle; monitor
  never takes monitor mutex or calls Stop). Daemon log/router-storage
  supervisors start it and call explicit `Stop()`. The service drains
  `Daemon.stop()` with non-zero wait hints. The opt-in file logger uses
  ConfigureWindowsLog after authentication. Keep the child-local handle and
  volume/index tuple together, refuse POSIX configuration on Windows and
  truncate at the redaction budget before either side can copy an unchecked
  tail. `NETWORK_CAPABILITIES` carries `FdPassSend` for the Linux stream relay
  only (no receive), and `ProcessRole::Admin` is an explicit IPC-only row
  mapped from Windows admin workers; the legacy core network+write violation
  stays explicit.

- Android is a two-process same-UID app: `:torrent_storage` is a SAF capability
  broker (containment, not privilege separation) and the default process hosts
  the router service. INTERNET and SAF grants are per UID; isolatedProcess is
  not usable for either role. Do not claim Android separation.
- The SAF broker authorizes every handle/root/operation/token by `(uid,pid)`,
  uses a handshake generation and one-shot export tokens, and never exports a
  file descriptor. Admission is typed, not exceptional; a slow provider cancels
  at 15 s and fences only at 30 s.
- Native process roles are one-shot (`Router`/`StorageBroker`/`Su3Verifier`);
  a conflict must fail closed. Router-only JNI entries require the exact
  `Router` role via `AdmitProcessRole`; role claim/query, ABI diagnostics, SAF
  broker and isolated SU3 are the closed exemptions. `initializeSu3Verifier`
  installs the shared `InstallAndroidProcessSandbox()` no-new-privs + TSYNC
  seccomp filter before crypto initialization and fails closed. The JNI string
  boundary, stop-token ordering and device/CheckJNI validation gap remain
  load-bearing.

- The SAF broker watchdog is armed only after the operation owns the provider
  lock, so a queued operation is not process-fenced for a stalled sibling. The
  15 s cancel / 30 s fence ordering, owner `(uid,pid)` binding and generation
  retirement are unchanged. Client bind recovery is bounded (6 attempts,
  250 ms→10 s; attempts restored only after a 30 s stable binding). AIDL v5
  adds bounded creation jobs (max 2, 8 MiB result, 16 KiB chunks, 30 min
  deadline, 30 s stall cancel/60 s job fence every 5 s, 120 s terminal TTL)
  bound to generation/owner/active control/token; provider IO runs in the
  broker creation executor under `ioLock`, a rebind cancels old-control jobs,
  and these creation fences never retire the broker or unrelated handles.
  Temporary URI grant leases are held by `RouterService`; ambiguous
  begin/read/status/finish operations are never replayed. Same-UID broker
  containment is not privilege separation; provider ignoring cancellation can
  hold `ioLock` until return.

- The daemon must not initialize ncurses, read stdin or require a TTY. The TUI
  is an optional local-IPC client; headless/session-0 operation and service
  mode must remain functional. Never add a browser/web console as an
  alternative administration surface.


- Keep the wide/narrow worker-nonce types straight: `EncodeWindowsWorkerNonce`
  and the spawn/accept APIs use `std::wstring`, while
  `DecodeWindowsWorkerNonce` consumes ASCII `std::string_view`. A narrowed
  nonce cannot be passed back to `AcceptBound`.
- Storage clients that inspect an ancillary descriptor must call
  `ReceiveWithFd()` and use `ReceivedMessage`; `Receive()` returns only the
  nested `Message`. Local descriptor RAII owners need an explicit release
  operation before transferring an authorized root into client state.
- `i2pd_privsep` is an exported archive and now publishes its `libi2pd`
  dependency; keep the link edge when adding a new supervisor/worker unit so
  installed consumers and the Windows tests resolve the core symbols.


- The public `Worker.h` must parse on Windows: `ChildProcess` declarations use
  `worker_pid_t`, not raw POSIX `pid_t`, and `<sys/types.h>` is non-Windows
  only. The Windows supervisor does not adopt a POSIX child, but the daemon
  includes the header for the worker-identity declarations.


- The earlier `CONC-029` Windows test expectation was misoriented:
  `AcceptBound()` returns a core-side channel, which may receive worker replies
  such as `DataStorageReply`; the connecting worker side receives requests
  only after `SetRole()`. Core-side typed `Error` refusals are an explicit
  send exception, not evidence that general core replies are allowed.


- A Windows core-side channel must be able to send the typed `Error` refusal;
  `Send` therefore permits `Error` in either direction. A supervisor
  configuration failure is handle-neutral only if it validates the delegated
  root before creating a profile/token/job.
- Retire the log callback before the worker. A callback already copied by
  the logger must still own its sink. Serialize `Shutdown` with a write
  or a replacement handshake, reject late writes and never replay an
  uncertain send. Anchor file paths before daemonization without following
  symlinks. Pass the original view to the bounded redactor so both POSIX
  and Windows keep the truncation marker.
- The Linux log worker fails closed without Landlock. Allow only an
  optional regular `/etc/localtime` for new reads. The file sink uses
  a preopened append-only descriptor. Recheck size before promotion.
  The log supervisor can still exec and reap, but its socket filter
  allows only AF_UNIX. Keep the final file worker's stricter socket,
  metadata, resize and flag restrictions. Configuration and readiness
  share a deadline. Verify shutdown and signal handling on each host.
  Preserve `libi2pd/LogText.h` at the producer and the receiving sinks.
- `UnixPeer.h` checks connection credentials on administrative channels.
  A listener generation issued by `APP-ROUTE` authorizes no mutation.
  A kernel peer snapshot never substitutes for per-frame verification
  after credential drops. Keep platform-specific checks in the channel.
- `WindowsWorkerSupervisor::Channel()` is removed: callers use
  `ChannelSnapshot()` and serialized `SendUntil`/`ReceiveUntil`/`CloseChannel`.
  `Start()` is one-shot under `m_LifecycleMutex`; snapshot accessors avoid
  returning references into state reset by `Stop()`/`ReleaseWorker()`.

- Endpoint channels now enforce descriptor presence/kind on both send and
  receive, reject pre-queued records with a nonblocking peek, and close the
  channel on violation-budget exhaustion. Keep `MessageSpec` validation and
  send-side checks synchronized with the registry; rejected decoded payloads
  are cleansed before discard. OpenBSD imsg `AdoptValidated()` applies the
  `Endpoint` policy and the malformed-payload refusal path validates the
  outer imsg envelope before replying; adoption rejects non-AF_UNIX,
  listening and pre-queued descriptors, and a received descriptor is
  detached before `imsg_free` and closed exactly once on decode failure.
  Production OpenBSD worker channels remain `SOCK_SEQPACKET` because the
  16 KiB imsg ceiling cannot carry 32 KiB router-storage replies.
- Windows `AcceptBound()` requires the expected container for AppContainer
  roles, no container for restricted-token roles and low peer integrity;
  `AcceptBoundTestPeer()` is an explicit test-only same-process seam and must
  not be used by production code. Protected directories/files require
  protected user/SYSTEM DACLs; inherited directory DACLs are refused, and
  the temporary/persistent storage helpers use `IsPrivateDirectoryInput()`.
- Windows `ConnectBound` verifies the server PID/session without opening the
  supervisor token from the container; pipe receives use exactly the max
  frame size, failed pipe I/O closes the channel, and worker standard
  handles are explicitly listed. Stream/network workers continue after idle
  timeouts and answer unauthorized/duplicate frames with bounded typed
  refusals. Daemonization with pre-spawned storage workers, isolated stdout
  logging, Linux supervisor confinement and Windows monitor/restart loops
  remain open review boundaries.

- `StorageRequestSequence` retains the first live pending cancellation;
  a lower/later future ID cannot overwrite it. Stale/replayed request
  IDs must charge the same `MAX_PROTOCOL_VIOLATIONS` budget in torrent
  and router workers as in data-storage. Authorized flat DHT metadata
  must use the same authority predicate for open, replace and remove.
  Capture descriptor presence before closing and resetting a received
  `fd`; never re-read the stale integer during reply validation, and
  reset `fd = -1` after every close path including stale/rejected
  replies. All workers charge stale-ID violations before sending a
  refusal so over-budget requests are dropped consistently.

- Worker credential resolution rejects both uid 0 and gid 0, accepts only a
  primary-group-only supplementary list after clearing groups, and
  `GetWorkerCredentials()` returns a value snapshot rather than a reference to
  thread-local state. SELinux `/proc/self/attr/current` open errors fail
  closed whenever the policy filesystem is present; confined spawn never
  falls back to the parent domain.
- The unconfigured worker identity also rejects foreign supplementary
  groups. Tests that spawn real workers must use `tests/capability-skip.h`
  to return the CTest skip code on such a runner, while Linux CI re-runs those
  cases under the same runner uid with `setpriv --clear-groups`; never drop
  the credential check to make a host-runner test pass.
- SELinux capability rules are core-only least privilege: `openi2pd_t` gets
  `setuid`/`setgid`/`setpcap` for root-core credential drop and
  `net_bind_service` only inside `openi2pd_bind_unreserved_ports`. Broad
  `/proc` write remains a documented residual (no distinct attr file type),
  and the disabled torrent-storage-supervisor role must not gain fork/socket
  permissions until its protocol is enabled and reviewed.

- December 2026 audit fixes: `Channel::ChargeProtocolViolation()` owns the one
  eight-fault budget shared by framing and worker semantic refusals; an
  `ECHILD` result is `ChildWaitResult::WaitAuthorityLost` unless pidfd confirms
  exit (never clear PID/admission or signal after lost authority). Windows
  Session 0 is valid and matched explicitly; only the parent PID is required
  nonzero. OpenBSD router/data storage verify the supplied pathname still
  matches the inherited root fd before unveil. Failed `RouterSigner::Load`
  rolls back the child/channel/generation, and Linux daemonization rejects
  init-time storage workers. A failed signer reply also retires and reaps
  the child immediately under the bounded stop budget and leaves no owned
  pid; never keep a failed generation usable. Never reintroduce duplicate
  worker violation counters or treat stale errno as a successful path
  operation.
- I2PControl delegated storage must read only class 21 through
  `ReadDelegatedInput`; missing `i2pcontrol.passwd` returns the
  `I2P_CONTROL_CREDENTIAL_ABSENT` marker, while malformed, oversized,
  non-private, symlinked, hardlinked or refused reads fail startup. A
  password change that cannot prove the prior artifact is intact must lock
  both authentication and further changes rather than emit a false success.
  The PBKDF2-HMAC-SHA256 format (not Java bcrypt) and `SettingsSaved`
  response contract are owned by `openi2pd-cryptography`/`openi2pd-i2p-interop`.
- After the receiving endpoint closes on the ninth protocol violation, the
  peer sees EOF/peer-close, which `Channel::Receive()` must report as an
  error rather than an empty timeout. Prove that no refusal bytes were queued
  with `recv(..., MSG_PEEK)` (EOF) instead of `Receive(0)`; mirror the
  existing Linux IPC helper on portable POSIX tests.
- AddressBookState artifact kind 6 includes the bounded
  `merge-conflicts.txt` leaf (header `#openi2pd-merge-conflicts-v1`, max
  512 KiB) alongside existing address-book files; canonical name/size
  validation comes from the shared `IsAddressBookState`/`ValidArtifactSize`
  predicates and delegated worker layout. Keep direct/delegated allowlists
  and tests synchronized when adding another address-book leaf.
- Validate the directory inventory and all address-book shards before
  allowing writes. Incomplete origin state prevents admission. A missing
  index revokes any stale source grants before fallback. Refuse further
  public writes after an uncertain index or authority acknowledgment.
  On restart read the actual files again through the same active storage
  authority. Keep refusal, absence and unconfirmed delivery distinct.

## Do not

- Do not compile, configure, build, run CTest, sanitizers, process tests,
  project scripts, validators or compiler `-fsyntax-only` locally. Prepare
  compile-free checks for manual-only CI and use only static source inspection
  and read-only Git checks locally.
- Do not weaken `pledge`/`unveil`, seccomp/Landlock, DACLs, peer checks,
  descriptor closure or worker authorization.
- Do not add a generic privileged RPC surface, an inherited directory fd after
  sandboxing or an unauthenticated restart path.
- Do not claim network/storage/crypto separation until those workers and
  negative tests exist.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Add protocol tests for malformed frames, oversized fields, wrong request ids,
  wrong types, EOF, timeout, cross-UID rejection and queue pressure.
- Register with `ipc`, `security` and `platform` labels; add a fuzz target for
  new framing (`fuzz-privsep-protocol` already covers the base protocol).
- Prepare negative capability tests for each platform backend; do not mark them
  passed until the Linux/OpenBSD/Windows jobs execute them.
- Include lifecycle tests for double start, restart exhaustion, parent death,
  child death and shutdown with an unresponsive worker.

## Tracking

Use `PRIVSEP`/M and the relevant platform IDs. Record the capability before and
after, protocol version, failure behavior, tests prepared and the exact
platform/CI lane still required. Update
`docs/security/privilege-separation.md` when the matrix changes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Worker/IPC checklist](references/worker-checklist.md)
- [Privilege-separation architecture](../../../docs/security/privilege-separation.md)
- [Internal IPC protocol](../../../docs/security/ipc-protocol.md)
- [Global policy](../../../AGENTS.md)

Artifact class 9 is a fixed network-plan-v1 leaf, at most 128 bytes.
Its numeric schema is validated again on startup. It cannot name the
primary configuration. Classes 10 and 11 accept only managed-
prefixed leaves with exactly 32 lowercase hex digits and the respective
.profile or .identity suffix. Reject deletion on both channel ends and
reject replacing a retained identity. Exercise the dedicated writer
failure path without direct fallback. A profile tombstone is a bounded
replacement, never a request to unlink a key.

Review Java interval list imports against private input class 16.
Expand the fixed leaf before the preview digest and reuse those
explicit rules on apply. Keep the native path grammar separate.
A malformed later entry must invalidate the entire candidate.

Every worker path walk rejects `..` components. Windows AppContainer
Network, Crypto and Admin roles have no process backend yet and must fail
closed with a typed refusal; only the Supervisor control loop, Log,
fixed-router-storage and ReseedVerifier loops are wired. Windows private
reads retain a no-delete
handle for the data directory and every intermediate component, including
direct-leaf selectors, until the leaf read completes. Supervisor and
direct IPC spawn refuse policy-only roles before creating an AppContainer,
pipe or process, and AppContainer path grants refuse reparse points.
Windows worker pipes use canonical SID validation and a low-integrity
no-write-up mandatory label when serving low-integrity/AppContainer peers.
Apply the label explicitly with
`SetSecurityInfo(..., LABEL_SECURITY_INFORMATION, ...)` on the first-instance
pipe handle (the `FILE_FLAG_FIRST_PIPE_INSTANCE` bit also grants `WRITE_OWNER`)
and read the label back before listening; object-creation SACLs require
`SeSecurityPrivilege`, which is not enabled. Restricted
tokens delete every parent privilege except the enabled
`SeChangeNotifyPrivilege`, which Windows named-pipe `CreateFile` requires;
validation rejects any other retained privilege, disables administrative
groups, checks the user/Builtin Users/Everyone/Restricted Code restricting
SID set (the last two let the loader open `\KnownDlls`; private DACLs still
exclude them), low integrity and a private default DACL rather than
`TokenElevation`.
`CreateProcessW`/`CreateProcessAsUserW` must include
`CREATE_UNICODE_ENVIRONMENT` with the minimal system-only environment and
system working directory. `RunWindowsWorker` pins stdio to NUL; when a
low-integrity worker cannot open the unlabelled device for write, it uses a
read-only NUL handle, and when a fresh open is denied altogether it may keep
the supervisor's inherited handles only after validating all three as
non-console character-device handles. Never retain a terminal, console, pipe
or file, and never weaken the integrity level. Real service-account SACL
acceptance and token layout remain manual Windows validation.
- On OpenBSD, `stdio` alone covers `sendmsg(2)`/`recvmsg(2)` on an inherited
  connected channel without an address or descriptor passing; do not grant
  `unix` to Supervisor/Log/Storage/Crypto/Admin roles that create no sockets.
  Keep `unix` only for Network, `recvfd` opt-in for socket handoff, and no
  `sendfd`. The imsg adapter enables fd passing and is documented separately
  from production `SOCK_SEQPACKET` channels. Keep O_PATH/close-on-exec checks
  on pre-opened roots and descriptors.

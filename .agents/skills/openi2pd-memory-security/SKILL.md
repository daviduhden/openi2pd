---
name: openi2pd-memory-security
description: Use when auditing untrusted-input parsers, concurrency, object lifetime, resource bounds or security-sensitive behavior in openi2pd, excluding general C++23 ownership refactors and cryptographic primitive selection.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd memory and security

For RouterInfo, check lengths at both ends of a buffer handoff.
`Buffer` records the initialized extent. Oversize or absent input must
never copy, including a zero-length copy from a null pointer. Confirm
the exact count before publishing or parsing a pooled buffer. Follow
`ReadFromArtifact`, JNI `CopyAddressSnapshot`, `ReadCacheFile` and
`routerinfo` with `test-routerinfo-update-transaction`, the persistence
fixture and `tools-smoke`. Never infer usable length from capacity.

Check `UnixSocketPath.h` with both a bound, pre-listen stream and a
full listener backlog. A refused connect does not prove a stale name.
Retain inode checks and fail closed on indeterminate probes. For
FreeBSD use variable-size, per-record `SCM_CREDS2` and reject unrequested
rights before decoding. Keep state publication inside the owner lock
and recheck a delegated backend after the last operation, including
inventory cleanup. A class 15 read refusal blocks profile writes for
that object. Only a genuine `PP00` absence receipt permits first use.

For Unix administrative IPC, review both halves of the exchange. Require
checked descriptor flags, the peer's effective UID, absolute deadlines,
per-connection authority and path cleanup tied to the bound inode.
Use concrete TCP and local stream overloads on `ssl::stream::next_layer`.
Asio's `lowest_layer` can lose the stream type. A generic allow overload
can bypass local peer checks. Pair listener construction and destruction,
including failed startup, and drain old completions before admitting a
new generation. Exercise the real transport in `test-i2pcontrol-socket`
and `test-tui-ipc-regression`. A poll loop can serialize dispatch while
keeping slow readers in independent bounded slots.

Require a complete current scan for route trust. Parse every router hash
to exactly 32 bytes and compare its canonical encoding. Install restrictions
before admitting pools and check local adjacency on custom and reused paths.
Never let an invalid list become an unrestricted policy on restart.

## Activate when

Use this skill for protocol-bounds review, integer/allocation hardening,
concurrency and lifetime analysis, shutdown races, descriptor ownership, secret
wiping or a security regression. It is a review-and-correction skill: when the
fix belongs to another subsystem, prepare the finding and regression there and
coordinate the production edit with that owner.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Never weaken a security
control to make a test or build pass.

## Inspect first

- The parser or concurrent component and all of its callers, not only the
  function named in a report.
- `tests/test-*-bounds.cpp`, `tests/test-crypto-audit-bounds.cpp`,
  `tests/test-*-race.cpp`, lifecycle tests and `tests/fuzz/`.
- The relevant section of
  [`../../../docs/security/memory-safety-2026.md`](../../../docs/security/memory-safety-2026.md),
  [`../../../docs/security/threat-model.md`](../../../docs/security/threat-model.md)
  and [`../../../docs/security/README.md`](../../../docs/security/README.md).
- The subsystem's own protocol or storage document before changing a format.

## Reference sources

- [`../../../docs/security/memory-safety-2026.md`](../../../docs/security/memory-safety-2026.md)
  — audited surfaces, confirmed findings and validation status.
- [`../../../docs/security/threat-model.md`](../../../docs/security/threat-model.md)
  — assets, adversaries and out-of-scope limits.
- [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md)
  — capability boundaries that a fix must not bypass.
- [`../../../docs/testing.md`](../../../docs/testing.md) — labels, sanitizer
  lanes and fuzz inventory.
- [`references/audit-matrix.md`](references/audit-matrix.md) — high-risk
  surfaces, invariants and regression names.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. Every path from untrusted bytes, a remote peer, a local IPC peer or a
   provider document to allocation, indexing, arithmetic and persistence.
2. Lock order, ownership, callback capture, thread affinity and shutdown
   ordering.
3. Existing bounds constants, error categories and fail-open/fail-closed
   branches.
4. Tests that already cover the path and gaps that need a focused regression.

Do not let reconnaissance agents edit, compile, execute tests or run scripts.

## Parallel implementation

- Security findings may be split by independent parser or component. Do not
  edit the same file from two workstreams.
- Hand production edits in `libi2pd/`, `libi2pd_client/`, `privsep/` or
  `android/` to the owning skill; this skill can own the corresponding
  regression and review.
- Keep a finding's test, code fix and documentation status in one reviewable
  slice.
- Escalate any change to trust boundaries, key handling, `pledge`/`unveil`,
  seccomp/Landlock, DACLs or authentication to the coordinator.

## Conventions

- Validate lengths, counts and arithmetic before allocation or indexing.
- Reject truncated, contradictory and oversized input explicitly; never treat
  corruption as an empty optional or silently fall back to a weaker path.
- Prefer bounded spans and checked conversions. Avoid narrowing casts that
  discard high bits.
- Use the project's existing constant-time comparison and signature/AEAD
  verification paths; do not invent a replacement.
- Establish and document lock order. Prefer immutable snapshots for data read
  by another thread; do not add unsynchronised container reads.
- Concurrency tests must not assume a newly created reader has run before the
  writer mutates state or requests shutdown. Use a barrier or condition
  variable to make the required observation deterministic; do not use sleeps
  or scheduler-speed assumptions as synchronization.
- Release descriptors, child processes, timers and allocations on every error
  and shutdown path. Wipe secrets with the existing helpers.
- Treat logs and error strings as persistence boundaries. Never include a
  password, private key, seed, token or complete credential-bearing operand;
  prepare a marker-based negative regression for every corrected leak.
- For event-loop services, audit admission count, handshake/header/body/write
  deadlines and every synchronous operation. A byte limit does not prevent a
  slow-client denial of service.
- Persist secrets through a single atomic private-file primitive. Pathname
  chmod followed by reopen is a symlink/TOCTOU defect, not a permission fix.
- Document a residual risk when a complete fix is not justified; do not claim
  the audit is complete.

## Known issues and decisions

For private draft copies, trace `mail/StoreDrafts.h` and
`mail/StoreAttachments.h` through `mail/main.cpp` and
`tests/test-mail-workspace.cpp`. Enforce separate private trees,
exact record consumption, account checks and review of the same
bytes. Do not silently drop Bcc or protection, copy credentials,
clear the delivery lock on load or retry an uncertain publication.
Check attachment budgets separately from whole-file limits.

Validate stored gzip lengths, complements and trailers before copying
even a prefix. Preserve I2CP metadata in MTIME and OS. Use checked
decompression for complete records and bound scatter lengths by
remaining space before addition.

Exercise empty wire fields with a default-constructed string view.
Even for zero bytes, a null source violates the memcpy contract.
Preserve the field length prefix and guard the payload copy.

For CIDR blocklists mask both ends of the range (`from = address & ~hostMask`,
`to = from | hostMask`), not only the low host bits. Parse chunked HTTP
strictly: require CRLF on every size/trailer line, validate the data
terminator and the final zero chunk before returning success. Accumulate
raw JSON control requests across reads up to the configured bound and
dispatch only a complete top-level document. Validate RouterInfo
candidates before duplicate/older return and before acknowledging own
publications so malformed payloads never receive DeliveryStatus. For POSIX private-directory creation, reopen the parent read-only before
`fsync()` so an `O_PATH` traversal descriptor does not fail with `EBADF`;
close it and propagate the sync result.

For SAM administration, retaining a socket owner does not serialize
Asio operations with close. Read the peer snapshot and atomic type.
Accepted sockets publish the endpoint before registration. Forwarded
sockets register before connect and publish only on success. Exercise
both the connected and absent peer cases in the lifecycle suite.

Check signedness at each SOCKS5 reply boundary. Exercise lengths 127,
128 and 255 with a trailing application byte and truncate the port in
negative controls. Trace the initial deadline through both success
writes. For transport timers, review first registration and rearm
together. A queued successful wait can outlive a stopped executor.

- For IncomingGarlicQueue review a throwing wake, eviction with a
  reentrant deleter, duplicate delivery and Stop inside a consumer.
  Retain a generation across restart to test explicit revocation.
  A detached batch remains bounded separately from pending messages.

- For negotiated HTTP gzip, compare Java HTTPResponseOutputStream and
  I2PTunnelHTTPServer with HTTPGzip.h. The I2P Content-Length counts
  decoded bytes. Java may compress the chunk framing too. Keep explicit
  positive consent, public server policy, one-member CRC/end checks and
  the ratio and absolute limits independent. Never reuse a browser
  connection or release validated output storage during an async write.
  Exercise the real split headers and codec in test-i2ptunnel-http.


- Embedded HTTP and paired tunnel proxies may be constructed without
  daemon options. GetOption clears its output on a miss. Select route
  defaults from its boolean result and keep explicit empty or unknown
  User-Agent profiles invalid. Exercise both routes without populating
  global options in test-i2ptunnel-stop.


- For tunnel replacement, record streaming registration as soon as
  acquisition succeeds and compensate both listeners even if Start
  never published a running flag. A failed restoration invalidates
  the unchanged-section shortcut in preview and apply. Exercise a
  busy second listener with an unrelated live default acceptor.

- Hosts export is a public snapshot. A revision change during
  preparation aborts the selection. After review, serve the same
  immutable bytes in sequential chunks even if the public index
  changes. Never resolve a name to export it. Report missing local
  identities and keep alternatives before their active primary for
  Java single-file importers. Test notes and private names separately.

- For reviewed hosts imports, bind an opaque CSPRNG ticket to the
  authenticated principal and session generation supplied by the
  adapter. A caller-selected owner is unsafe. Check expiry, the exact
  reviewed public revision and deleted patterns before installation.
  Keep the index as the commit point. A failed acknowledgment can
  leave staged public identities, so deleting them blindly is unsafe.
  Test stale plans separately from cross-owner attempts, which must
  leave the legitimate operator's review intact.

- `GetTunnelAddress` is reserved for configured tunnel targets. Never
  route proxy operands, SAM, I2CP, subscriptions or resolver answers
  through the private overlay. Test the same name in both layers and a
  damaged private file before trusting public fallback. The full private
  identities live only in `addressbook/private-v1.txt` (selector 18).
  Check cursor invalidation on either layer before allowing a shadow
  or revealing an underlying public destination.

- Treat an offline renewal as an admission owned by the configured
  service, even when two services share a destination. Read only the
  registered private leaf outside the lifecycle mutex. Check the same
  entry and revocation flag again under that mutex before activating
  a successor. Stop/start of the same object must revoke in-flight
  reads. Never call a load-or-create path during a refresh. Exercise
  this with the blocked delegated read in `test-clientcontext-registry`.
  Expiry in inventory comes from the actual service's signer even when
  a legacy path cannot be monitored.

- Address notes belong to an exact local (name, identity hash)
  binding. Promotion retains both notes. Removing an alternative
  must prune only that binding after committing the index. Retry
  unfinished pruning before another index replacement and reconcile
  on restart. A damaged sidecar disables editing without replacing
  the user's file. Exclude note text from feed, hosts export, logs,
  general listings and SAM. Reject controls and malformed UTF-8.

- Address-book reverse lookup is a local-only secondary index.
  Keep its name ordinals owned by the index and discard them
  when establishing the next search revision. Verify cursor
  membership for the exact hash and source before advancing.
  Recheck both inactive destinations and subscription source
  changes whenever an address-book mutation path changes.

- SAM account reload is a local, single-flight operation. Keep
  the owner gate until the SAM thread detaches revoked sessions
  and sockets, including pending STREAM ACCEPTs. Queue success
  is distinct from the revision advance. Never recycle a numeric
  principal when a name or verifier returns after removal. Keep
  the shared failure budget across swaps. The Perl rotator stages
  a fresh token before replacing the locked private policy under
  trusted ancestors. Archive that output before another change.

- Select the SOCKS exit transport before resolver dispatch. The
  I2P path owns one accept-to-handoff deadline, including method
  selection, CONNECT and the local reply. A late read owns its
  buffer separately from the handler. Keep upstream bytes after
  the reply distinct from pipelined browser bytes. Forward them
  in opposite directions and exercise both fragmented protocols
  in `test-proxy-auth`. Never answer upstream authentication with
  the browser's RFC 1929 credentials.

- Treat HTTP account HA1 as password-equivalent. Keep `http.auth`
  outside delegated input and reject worker mode. Its fixed realm
  and SHA-256 derivation must match `provision-client-auth.pl http`.
  A successful swap invalidates every shared challenge because
  per-user nonce counters are indexed by the old record order.
  A refused swap must preserve replay state. Test both outcomes and
  the request-target binding, including reused browser connections.

- RouterInfo persistence owns a signed snapshot independent of the
  netDb pool. Check producer quiescence before `DrainPersistence()`
  and keep the writer installed until it returns, including before
  fork. A ready future means worker completion, not durable storage.
  Preserve the latest snapshot on refusal or exception and retire only
  the matching write. Failed initialization joins and discards instead
  of retrying. Exercise both paths in `test-routercontext-update-race`.
  The lazily generated NTCP2/SSU2 static keys use `m_StaticKeysMutex`
  with lock-assuming `New*KeysLocked` helpers rather than
  `std::call_once`, so a failed persistence write can be retried without
  relying on the standard once-flag retry path under TSan.

- A pooled netDb request may outlive its message but must never
  outlive its pool. Lock weak drop references only on the request
  executor, after submission admission. Compare the active map entry
  and attempt, and ignore uncorrelated store refusals. Close admission
  and join before cancelling and draining all four timers.
  At the transport consumer, pin only the executor from other threads.
  Verify run, peer and attempt on dispatch before retiring delayed
  messages outside the peer lock. Cover both ends in
  `test-netdb-dsrm-correlation` and `test-transports-prestart-send`.

- RouterInfo publication retries share a weak per-attempt owner.
  Bind drops to the original executor and check attempt identity
  inside that executor, including for ready timers after cancellation.
  Zero means no DatabaseStore acknowledgement. Check failed creation
  and encryption before enabling a nonzero confirmation token.
  Use `test-routercontext-service-lifecycle` to exercise a queued drop
  across confirmation, token reuse and service replacement.

- For inbound short tunnel builds, require a garlic envelope whenever
  the carrier endpoint differs from the intended gateway. Exercise
  wrapper refusal and the same-endpoint exception independently.
  Publish the reply record count only at handoff. Reply admission and
  a delayed drop compete for the same pending state. Test both orders
  with the real outbound callback in `test-tunnel-build-records`.

- `RouterMemoryPressure()` in the core owns a run-scoped emergency
  latch. Reset it before workers start. Only the monitor samples queue
  occupancy and applies recovery hysteresis. Unknown samples never
  count as recovery. Trim free pool cells from the owner thread and
  reduce optional netDb exploration without clearing replay or lookup
  state. The outer netDb, transport and tunnel loops signal allocation
  failure without logging. This is not a process-wide allocator hook.
  Keep concurrent failures in `test-daemon-init-rollback`.

For Streaming size reviews, keep the full 3072-byte frame distinct
from the negotiated payload. Budget NACK bytes, identity, max-size
option, offline delegation and signature before serializing a SYN.
Recheck peer caps after route selection and use checked inflation:
the legacy stored-block reader can return a truncated prefix.

For Streaming close, separate the live stream and the retained FIN.
The final table reserves the local ID, control bytes and peer verification
material. Ordinary leases are weak. Keep a strong reference to a blinded
publication for the bounded FIN lifetime. An expired record constrains
replacement but cannot authenticate a packet or authorize a route. Use
the cache-only lookup during option verification. Match both IDs, ports
and exact sequence. Check timer tickets after key reuse and stop.
Do not reset the five-minute deadline on duplicate FIN or ACK.
See the [Streaming specification](https://i2p.net/en/docs/specs/streaming/)
for packet sequencing, zero-sequence ACKs and required CLOSE signatures.

For a paired HTTP server, check consent before creating an identity,
reject proxy ports reflected by default or mapped backends, bind on
loopback before installing the public acceptor and retire both roles.
Every ServiceAcceptor completion must still own its bind generation
under the same mutex used to detach the listener. Keep initial handler
setup nonblocking and free of synchronous lifecycle re-entry.

For Streamr, trace the signed protocol 17 subscription and reversed
port pair separately from the unauthenticated protocol 18 payload. Keep
the sink loopback-only, charge the full fanout before dispatch, and
drain receiver registrations outside the gate shared with callbacks.
Check stale completions against a fresh run on every restart.

Review tunnel reload by administrative name and registration key.
A preview ticket authorizes one matching configuration snapshot only.
The internal section digest covers credentials and stays private. Trace
candidate preparation, stop, startup and recovery independently. Registry
locks must be released before stopping services. Keep a live unrelated
listener in the conflict regression and check the old bound port after
rollback. A restored TCP listener needs a new keepalive timer identity.
Check SIGHUP, direct Android reloads and the admin queue together.
Only preview reports authorize apply. Results reuse the ticket for
read-only paging and must not authorize another change. On Android,
reject a different ticket, phase, offset or row count before offering
confirmation. A queued write is not a failed write and must not be
retried by a late Binder callback.

Managed record v2 is an explicit upgrade. Check the fully assigned
record again before saving and never accept a v1 downgrade. Validate
per-kind ports, identity and TLS modes, including the dedicated
bidirectional proxy. Apply TCP admission per listener and Streamr
limits per producer. Preserve dotted I2CP pool keys as literal fields.
Reject a mismatched live pool before detaching its listener. Both
Streamr modes require operator port approval and retirement must
remove the Streamr registration under the forwarding registry lock.

For managed profiles, trace the immutable ID, name, revision, type
and dedicated key choice through save, restart and reload. Test a
stale edit and refusal of an unlisted loopback backend. ReadPrivateLeaf
takes fixed or validated leaf names only. A missing identity must not
enter the legacy create-on-miss key path. An ambiguous profile write
disables editing until the daemon can re-read the committed revision.
The TUI wizard must keep the original ID and revision through every
prompt. A lost save reply requires a new lookup before retrying.
ManagedRecord checks framing only. The daemon validates semantics.
Retirement must also check the live registration's source and ID.
Publish the profile tombstone before draining and exercise replay
against a recreated service of the same name after restart.

For Android tunnel forms, use the saved record for retirement even
if the editor contains unsaved changes. Keep the revision inside the
canonical record and reject create-only IDs at the retirement boundary.
Retain one excess character on bounded numeric inputs so pasted values
do not select a different local service by prefix truncation.

For the service inventory, bind a generation ticket to the observed
owner and state, invalidate on mutation and test same-label replacement.
Shared UDP administration needs all current generation tickets, no
other destination users and distinct nonzero receiver ports. Renew
the whole group after replacement, restart or withdrawal. Claim raw
and identity slots together without promoting a specific port into
the fallback. Exercise restart with an undrained executor. Retire
the old resolver, receiver slots and ACK waits before clearing the
outbound identity and window.

Keep the seven-field TUNNEL-LIST decoder separate from legacy SERVICES.
Pin exact action and ticket grammar and confirm from the captured row.
Torrents only navigate to transfer controls. Client targets are absent
from the paged inventory, including configuration-supplied values.

Android inventory reads require both view and page authority before
updating rows. Keep UI navigation independent from the ticket action.
A late read must never authorize transferring a displayed name to an
operation on an unseen replacement, even across a Binder reconnect.

For a batch, validate all distinct generation tickets before the
first transition. Exercise an occupied UDP port between valid starts,
an unselected late registration, duplicate submission and restart of
a paused owner. A failed restart can leave that service stopped.
Resolver shutdown should wake the retry wait before joining.

For TUI batches, freeze the selected rows separately from refresh.
Validate the action, ticket count, grammar and uniqueness both at
ingress and before execution. Preserve outcome ordering across skips.
An accepted batch is never a list of confirmed results.

Android batch confirmation must retain the exact page selection through
nested dialogs and render ordered per-service results only when their
count matches. Keep the Binder action grammar synchronized with the
native parser, including empty elements and duplicate tickets.

For listentls on TCP clients, trace admission through the first
handshake, stream request, handler replacement and final writes.
The application gate serializes shutdown with transitions. The
transport mutex separately guards inner Asio socket initiations with
close. Test partial handshakes, timeout and concurrent stop. Keep the
fixed listener key pair separate from SAM, I2CP and backend trust.

For TUNNEL-CERT, use the listener ticket and inspect only the live
TLS context. Keep the public leaf digest out of recurring snapshots.
Do not confuse that digest with the input stamp, which covers secret
configuration and never crosses a UI boundary.

For hot renewal, keep the short-lived review in ClientContext.
Record the chain stamp and a weak context, never the candidate
private key. Resolve the service ticket again and reread the fixed
private files on apply. Compare the entire chain stamp and the
exact old context before publication. Test a mismatched key,
a retained handler and a second handshake trusting only the new
leaf in test-sam-stream-lifecycle.

For encrypted destination access on Android, trace the temporary
content grant from LEASE_IMPORT to the service SAF worker. No durable
grant or credential string is needed. LeaseDocument consumes one
bounded regular file and scrubs the overflow byte too. Check the
DaemonWrapper epoch again before JNI, wipe native scratch on every
path and keep list and revoke limited to public descriptors and opaque
tickets. Test stale owners, cancellation and exceptional cleanup.

Android router storage is internal-first (`getFilesDir()/open-i2pd`);
legacy external storage is selected only after owner and bounded-tree
validation (max 100k entries, 256 MiB, depth 32, 32 MiB snapshot) and is
migrated by `DaemonWrapper.DataDirPolicy` under a process monitor plus
cross-process `.open-i2pd-data-dir.lock` (O_NOFOLLOW/O_CLOEXEC regular
owner file). Reject symlinks, foreign owners, unsupported types, unsafe
stale staging and conflicting internal/external trees. Snapshot the
validated tree with `openi2pd-legacy-snapshot-v1` and per-file SHA-256 in
the `.open-i2pd-legacy-snapshot` sidecar, copy into `.open-i2pd-migrate-*`,
verify bytes, fsync files and
directories, write the snapshot atomically, verify both trees again,
then atomically rename the staging directory and sync its parent. On
copy failure keep the untouched validated external tree selected rather
than creating a second identity; clean the external copy only through
the verified `.open-i2pd-cleanup` tombstone and report pending cleanup
without dropping the snapshot. RouterConfigStore uses the same lock and
no-follow/atomic private write with directory fsync. Status and
sanitized data path propagate through RouterSnapshot/RouterControlCodec/
RouterService and About's worker fallback; malformed status tokens fail
closed. `RouterDataDirPolicyTest` is pure-JVM coverage only; Android
Context/device storage behavior remains unverified until manual device CI.

For service sharing, check the server-kind allowlist in the TUNNEL-LIST producer
and both views. The canonical 52-character hash ends in a or q.
Keep QR generation in RuntimeAdminFragment behind an explicit action.
Decode the rendered bitmap in RuntimeAdminParityTest and retain
negative controls for client rows, arbitrary URLs and nonzero pad bits.
Keep the APK license asset in sync with ZXing Core upgrades.

For browser reuse, keep each authenticated GET on its own I2P stream.
Pin the resolved address used by CreateStream as well as the authority.
Review fixed-length response framing before transforming headers. Only
the final browser write can transfer the socket to a fresh request
handler. A late read-ready event cannot revoke the next transaction.

For CONNECT-only profiles, check the exact method and authority on the
fully parsed request before helpers, resolution or upstream selection.
Preserve coalesced tunnel bytes across the asynchronous 200 response.
A failed or late response write cannot transfer a socket. Check ordinary
address-helper confirmations separately for single and multi-entry names.

For direct and SOCKS client handoffs, require the original handler
registration under the ClearHandlers mutex before activating a bridge.
Test replacement after stop and restart. Keep initial listener admission
and socket operation serialization separate from replacement authority.
The audit matrix records both IRC parser paths.

For multi-destination names, trace immutable primary swaps through
subscription merges, jump links, delayed resolver replies and file
retirement. A secondary identity still owns a reference. Load the
whole v2 index including its footer before exposing entries, and
preserve the previous version across unchanged shutdown saves.
A backup may include deleted names and requires explicit recovery.

For signed address-book changes, verify HostTxtEntry over properties sorted
by Java UTF-16 code units. The inner key signs without either signature and
the outer key includes `oldsig`. Removals have no prefix. Reject invalid `#!`
records before ordinary insertion. Ordinary property-bearing entries
(including `date`/`expires` metadata) require the canonical signature before
merge/conflict handling; verified properties are passive model data keyed by
name and primary identity hash, persisted as bounded `#prop` comment rows in
`entry-sources.txt`. Enforce key ≤255 and value ≤4096 UTF-8 bytes plus the
separate native 8 KiB line bound, drop malformed/stale/duplicate rows
individually and prune them without truncating a write, and never let
properties change origin, action, tombstone or export authority. Review
approval must recheck the original bindings including the whole removal set.
Keep the legacy feed delete restricted to its original source and destination.
Expiry and replay records are process-local and approvals are not durable
across restart. Exercise `test-addressbook-actions` and
`test-addressbook-persistence`.

For `java-v1:` tunnel filters, keep Java's Nth-attempt rejection,
inclusive millisecond window and first explicit match. Verify a copy
of each SYN before charging the announced identity. Saturation must
deny new timed peers without evicting live histories. Parse and use
the same INI snapshot on reload before detaching existing listeners.
Keep native record counters distinct from Java persistent recorders.

For HTTP streaming overload, inspect the detached SYN consumer before
the normal accept path. Charge the per-port attempt budget before
signature verification. Require a signed FROM, account for DELAY before
FROM, skip ACK scheduling and consult the live tunnel generation and
filter after authentication. Check the return port on wildcard listeners,
the signed SYN+CLOSE and silence for repeats, denied peers and 22/443.
Keep arbitrary operator-supplied response payloads out of this path.

For server-tunnel TLS, trace the configured target before DNS resolution
through each TCP, HTTP and IRC connection factory. Bind verification to
that target, including per-port mappings. Keep HTTP header overrides out
of SNI and certificate matching. Review reload from a plaintext handler
and trust-store replacement separately. The in-memory handshake matrix
in `tests/test-i2ptunnel-targets.cpp` exercises both IP and DNS identity
checks against a separately issued leaf and a temporary public root.
The loopback probe witnesses application handoff before and after CA
installation. Neither proves a sandbox admits a deployed CA path. Check
BackendTLSObservation::Finish against the current SSL session. The
atomic snapshot is shared across ports for display only and cannot
authorize another connection. Keep TUNNEL-CERT tied to the live owner
and restrict backend replies to trust profile and categorical result.
Read IsRunning from a checked registry snapshot before comparing weak
tickets. ServiceTicket::Matches checks both owner and stored pointer.
Combining weak promotion and a later atomic read in one condition
triggered GCC 16 stringop-overflow. Preserve the stale, expired and
aliased ticket cases in test-udp-ack-lifecycle when refactoring.

For readiness queues, publish wait authority after async registration
succeeds. Reserve selection capacity before moving callbacks; if rearm
fails, preserve selected outcomes and detach remaining callbacks by swap
for explicit failure outside the lock. Exercise reentrant registration,
retry and stale cancellation independently of initial timer admission.


For multi-index stream admission, retain the caller owner through rollback,
match both indexes by object identity on retirement, and commit backlog
ownership before external callbacks. Review typed refusal consumers separately
so asynchronous lookups complete even when registration is refused.


- Follow consuming packet ownership through the enclosing dispatcher too.
  StreamingDestination pre-SYN batches own packets and their expiry timer;
  draining retires the old map entry before entering Stream. Weak destination
  and exact batch identity distinguish an expired predecessor from a reused
  stream ID. Admission must prepare node/wait/table without stranding packets.
  Test post-publication unwind, stale successful expiry and undrained teardown.
  This service-thread contract does not establish public Start/Stop quiescence.

- Streaming packet admission guards must span parsing, node allocation and
  control posting. Detach saved nodes before a consumer can publish into the
  receive queue; snapshot flags before releasing a packet to a consuming call.
  Test failures both before insertion and after publication. FIN/RST callbacks
  own packets independently and weakly reference the stream; executor teardown
  must not require the stream/destination cycle to break itself. Memory cleanup
  is distinct from rollback of already-consumed send state or transport effects.

- SSU2 receive storage stays owning through handler and consumer preparation.
  ReceiveBatch covers node/acquisition unwind; queue admission posts before
  splice under the queue mutex and caps the whole batch by remaining space.
  Streaming PushBackReceived uses the same prepare/commit review boundary.
  Exercise first/later allocation failures, prior queue preservation and FIFO.
  Default deletion during unwind is independent of pool reuse on success;
  neither contract authorizes a borrowed-owner callback after teardown.


- Keep proxy UDP nonblocking. Publish, withdraw and use the SSU2 relay
  and socket under the same socket mutex. Take control authority first
  if both locks are needed. Recheck association identity at completion
  and queue drain, even when the endpoint bytes match. Send the terminal
  session ACK before revocation. Keep logging outside socket admission.


- A terminal SOCKS method refusal must retire its handshake deadline too.
  Proxy callbacks need run, attempt and retry-phase authority; retained I/O
  buffers alone do not authorize a successor socket. Basic partial-I/O pumps
  recheck authority before touching wrappers, which retire before executor
  teardown; composed operations can retain borrowing wrapper references.

- Serializing callbacks cannot protect buffers concurrently written by
  outstanding I/O. A timer must not impersonate a full receive completion
  that rearms reads or drains the same buffer. Separate send-only keepalive,
  stable completed-peer snapshots and per-generation read admission; trace
  operation-buffer lifetime until completion across failed-start retries.

- Prepend paths need the same complete backing/offset/length geometry as
  copies, before pointer subtraction or mutation. Reserve every nested header
  when choosing allocation tiers; test tier edges and serialized lengths.
  Trace nullable factory results through batch transport ingress before any
  asynchronous queue/session publication, preserving valid mixed-batch order.

- For shared tunnel timer owners, acquire the weak owner before its admission
  lock so final owner destruction follows unlock. A borrowed gate alone is
  insufficient when an admitted action calls shared_from_this. Per-wait
  identity and stopped generation checks remain independent of cancellation;
  drain periodic admission before ACK/session teardown and receiver reset.
  Configured seconds must widen before millisecond multiplication; compare
  elapsed time instead of adding a duration to a possibly extreme timestamp.

- Timer-generation state alone does not retain a uniquely owned service.
  Revoke borrowed-owner admission through the same mutex callbacks use,
  then cancel outside that gate. Per-wait identity rejects queued successful
  completions after rearm; release admission before receiver-reset or disk
  drain barriers to avoid teardown lock inversion. Review disk-task ownership
  separately rather than removing its retained state to break a timer cycle.


- A copy that preserves a source offset must size its destination for the
  complete occupied extent, not just payload length. Validate backed source
  geometry and destination offset before subtraction. Exercise tiny payloads
  at large offsets, empty copies and tier boundaries; nearby append paths
  with reset destination offsets require a separate geometry review.


- Audit factory tier selection alongside append bounds. Adding fixed header
  overhead before classifying an arbitrary size can wrap into a short tier;
  compare payload thresholds before addition and preserve the documented
  largest-tier behavior. Empty-input acceptance still requires avoiding a
  null zero-byte memcpy; check every raw/typed factory consumer.

- Bounded appenders must compare a request against remaining capacity;
  `used + requested` can wrap even when the destination is fixed-size.
  Review transcript insertion, message concatenation and alignment together.
  Reject null/unbacked geometry before pointer arithmetic, skip empty copies
  and retain truncation semantics. Oversized-length controls must still
  supply every source byte actually copied; a tiny source would invalidate
  the fixture rather than prove the destination bound.

- Program_options materializes defaults, including empty credentials.
  Credential admission uses find plus !defaulted, never map presence or
  nonempty-value checks. Explicit empty operands still refuse. Inspect
  command-line and INI parse exceptions together: their what() text can
  quote rejected operands. Child regressions require exact refusal status,
  trusted diagnostics and absence of sentinels/sanitizer output; WILL_FAIL
  alone can mistake a sanitizer failure for a successful rejection.

- Caller-provided lengths cannot authorize output clearing until they pass
  the API's supported geometry checks. Include SIZE_MAX and tiny output
  buffers in negative controls so integer wrap and premature reads/writes
  are distinguishable from ordinary provider rejection.
- When a native helper becomes nullable, inspect initialization callers as
  well as parsers. A constructor that throws must release resources already
  acquired because its class destructor will not run. Record unchanged
  allocation assumptions separately rather than extending a local guarantee.

- AddressBook cache waits have a separate leaf admission barrier from
  subscription re-arm posts. Start, ResetTimers and Stop serialize timer
  ownership through it; every wait captures fresh shared identity and
  rechecks that identity before owner access. The locked scheduling helper
  must not reacquire the gate. Storage CleanUpCache runs inside admission
  and must not reenter book lifecycle/reset operations; review overrides
  when changing that contract.

- An atomic alive token rejects stale callbacks but cannot retain the owner
  between the load and a member call. AddressBook re-arm posts instead own
  an immutable shared admission gate; Stop revokes owner access through
  that gate, and a separate generation token rejects pre-restart work.
  Review admission-before-subscription lock ordering in posts and timer
  waits. Replace the wait identity before cancellation. A successful wait
  already queued can arrive after reset. Detached downloads have a separate
  admission per run. Retire that admission on stop and reject completions
  from the previous owner after restart. Never reenter lifecycle operations
  under these gates.

- Raw failed destinations, unknown first tokens, ignored SAM fields and
  rejected numeric options can carry secrets. Use operation/outcome logs
  rather than assuming expected public schemas sanitize their operands.
  Pair negative source guards with a live logger sentinel so disabled
  diagnostics cannot make redaction tests pass vacuously.

- A self-retaining periodic timer can leak even when Stop cancels it if
  the executor never drains. Test immediate owner/destination release and
  use distinct wait identities to reject stale successful completions.
  Service-local gates do not synchronize destination-wide state by default.
  GarlicDestination's advisory idle flag uses atomic value access across
  service/tunnel threads; it does not publish other destination data. Bound
  timer units before duration conversion and absolute clock addition.
  Serialize the activity timestamp, demand restoration and wait
  replacement under the idle gate. Simple demand changes take the
  reference mutex last. Sharing restores both active demand and the idle
  flag. A reduction keeps one tunnel per direction and never rotates
  keys. For rotation after full suspension, check the idle generation
  again. Take gates in the order idle, readiness, registry, references,
  stream map and admission, publication, then record. Revoke admission
  before swapping keys. Release the gates before stream teardown can
  call back and defer reactivation until the previous sessions retire.

- Search EINTR loops when reviewing timeout rebasing. Polling again with
  the previous relative timeout renews the budget; partial startup reads
  can do the same. A zero-budget liveness probe should defer interruption
  to its next owner tick instead of looping indefinitely.

- Revoking a callback registration does not revoke copies already extracted
  by its dispatcher. Trace that copy across the dispatcher mutex, then pin
  weak lifetime authority and per-registration admission through shutdown.
  A queued teardown flag is not a synchronous registration barrier; check
  whether new registration can slip in before that flag becomes visible.

- Validate signed bit indices before converting to byte offsets. Tag::GetBit
  returns an MSB-first mask, not a bool; negative and upper-bound indices
  return zero. Preserve valid mask results while testing INT_MIN/INT_MAX and
  multiple tag widths. Tag prefix encoders reject lengths above their fixed
  extent before reading and preserve valid zero/short/full serialization.
  Publication locks must not run final owner destructors
  that can reenter the same storage; test both native and mutex backends.

- URL logging review must include invalid-input and download-start paths,
  not only parsed userinfo. Subscription, reseed and outproxy URLs may carry
  credentials in userinfo or queries; log operation/outcome without the
  source operand. Keep the multiline transport and client source guards
  alongside existing parser-level redaction regressions.

- Async-to-sync result bridges must publish both the result and completion
  predicate under one mutex, then use the predicate form of wait. Volatile
  does not synchronize the executor and caller; inspect related status
  flags such as address-book subscription completion for the same mistake.
  When the condition variable is caller-local, notify before releasing
  that lock so a waiter cannot destroy it before notification finishes.
  The stream-creation regression exercises both overloads on an unready
  destination so failures complete without network activity.
  A synchronous bridge must reject its own completion executor before
  posting work; handlers use callback overloads. The regression also
  invokes both sync overloads from that executor to pin fail-fast behavior.
- A stop callback that only notifies a condition variable can lose a wake
  between the predicate check and parking. Prefer the stop-token-aware
  condition_variable_any wait; its predicate result cannot distinguish a
  timed-out always-false predicate from cancellation, so inspect the token.
  This does not resolve blocking DNS or unrelated object teardown paths.

- SSU2 incoming-token RNG failures return zero (or {0, 0} with expiry)
  without caching a token. Review every consumer when changing this sentinel:
  Retry must not send a normal-close token, optional NewToken blocks must be
  omitted, and accepted relay introductions must stop before hole punching.
  A zero produced by a successful RNG call may follow the protocol's nonzero
  normalization; an RNG failure must never take that predictable fallback.
  Keep RNG failure injection pending CI and audit unchecked TunnelConfig and
  DHT generation separately rather than assuming capability probes cover it.

- SAM session creation must commit unique ID ownership at map insertion,
  not only at the socket's preliminary lookup. Return a typed duplicate
  failure and never the incumbent session to a competing creator. Transfer
  the destination Acquire only after insertion succeeds, under the registry
  lock; verify that failed candidate destruction cannot release or stop the
  incumbent destination. Exercise the insertion seam directly in lifecycle
  fixtures, including reference counts and the original session type.
- A guard placed after an early `return` is unreachable and its regression
  fails; move it before every exit and add a positive control that proves
  the branch is reached (the NAT64 classifier case in RT-025).
- A `shared_ptr` member read from a second thread is guarded by a leaf mutex
  and copied per use; `if (m_X)` is not synchronization. A stale resolver or
  completion must not clear a newer registration.
- A legacy whitelist that fails to parse must deny, not open the tunnel.
  Treat every configuration migration as fail-closed and pin it with a test.
- Java `TunnelConfig`/`option.*` import normalization runs before tunnel
  validation: equal aliases collapse; conflicting aliases or direct
  duplicates, malformed mapped booleans/signature types and unsupported
  `useSSL=true`/`delayOpen=true` types fail the parse/reload without echoing
  values. `option.i2cp.delayOpen`/`i2cp.delayOpen` (case-insensitive key,
  trimmed boolean) is accepted only for TCP/IRC client destinations: suspend
  an exclusive private destination's pool and defer keepalive/idle timers
  until the first local connection, keep shared/public destinations active,
  roll back on bind failure and restore demand on stop. Proxy/UDP/Streamr
  `delayOpen=true` rejects fail-closed. DCC opt-in is consumed while native
  IRC filters always refuse DCC/XDCC; residual unmapped options remain inert
  and must never create a direct DCC/reply path. Regression:
  `test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`.
- A `Stop()` that runs on its own event-loop thread keeps the thread object
  and lets the owner join; detaching is a lifetime defect. A deferred handler
  on an io_context that survives Stop/Start (only `Transports`) needs a weak
  lifetime token plus the run generation and must never see a replaced
  `unique_ptr`.
- A stateful provider cipher context is never shared between threads. The
  garlic destination keeps one AEAD encryptor/decryptor for all sessions, so
  the wrappers are stateless and use a thread-local context; secret tag files
  are replaced by one private atomic write.
- `Stream::UpdateCurrentRemoteLease()` stores lookup completions in the
  destination request registry. These closures weakly capture the stream:
  outgoing LeaseSet refresh and incoming SYNACK resolution may remain pending
  after stream shutdown. The control-security static contract pins this seam;
  live network behavior still requires manual CI.
- For local LS2 publication, encode only explicit contiguous
  `i2cp.leaseSetOption.0` through `.9` pairs. Size the signed inner
  record from its exact canonical mapping before encryption. Compare
  that mapping before publishing a reused destination, including when
  the incoming profile omitted all records.
- SAM naming service records come only from the verified LeaseSet on an
  explicit option request. A cached identity alone cannot satisfy that
  lookup. Escape complete values before appending, reject oversized
  replies as a unit and keep private metadata out of the response.
- Active SAM PING is opt-in on dedicated 3.2+ session sockets. Do not
  probe a connection that may become binary. Compare PONG before
  consuming the input view and keep the original deadline on mismatch.
  Exercise both rules in `test-sam-control-framing`.
- Review SAM and I2CP TLS from endpoint selection to the last write.
  A non-loopback bind requires both service-matched TLS and tokens.
  Keep TLS off the UDP/forwarding paths by disabling those paths.
  The TCP slot is charged before the handshake. Carry one absolute
  deadline into HELLO or the first I2CP frame and invalidate stale
  timer callbacks. Include a stalled TLS handshake during shutdown
  and check both protocols through `test-sam-stream-lifecycle`.
- Gate I2CP before dispatch. Strict mode accepts only GetDate first.
  Compatible CREATE authenticates the token before expensive work but
  publishes the principal only after verifying the original signed
  bytes. Parse credential-bearing mappings with LoginOptions. Keep
  these views inside the read callback and wipe its frame on return.
  Never share an authenticated connection's BlindingInfo or route a
  protected lookup through the process-wide destination. Exercise both
  policies in `test-i2cp-session-lifecycle`, including premature requests
  and a correct token paired with an invalid signature.
- Authenticated SAM accepts a principal only during HELLO. Keep the
  receive buffer borrowed during verification and wipe consumed bytes
  after compaction. Include the principal in session lookup, teardown,
  acceptor rearming, subsession registration and deferred callbacks.
  UDP has no authenticated socket binding. Leave it unopened, refuse
  forwarding and require a fresh HELLO on each STREAM socket. Never
  expose application tokens or verifier records through control IPC.
- I2CP multiplexing uses one primary socket and a bounded child array.
  Route only session-prefixed bodies through that connection's slots.
  Never use the server-wide lookup to select a child from client input.
  The primary chooses fastReceive and reliability. Children own distinct
  destinations, pending payloads and routing sessions. Compare the typed
  encryption key without padding, verify each signed SessionConfig, and
  bind the LeaseSet store key to its selected destination before installing
  private keys. Retired IDs stay unavailable on the same connection.
  Check stale callback refusal and primary teardown with outstanding
  children in both modes of `test-i2cp-session-lifecycle`.
- Derive HostReply identity and options inside the consumer of the
  retained LeaseSet. Moving that owner in one argument while reading
  it in another makes success depend on argument evaluation order.
  Compare cached and moved signed snapshots in `test-i2cp-blinding-info`.
- Each I2CP send owns its monotonic budget, including cache fallback.
  A shared LeaseSet lookup can serve callers with different deadlines.
  Arbitrate timeout, Meta, missing tunnels and ordinary completion once
  per caller, release the expired payload independently of the lookup,
  and check again at the tunnel handoff. Exercise both timer-first and
  completion-first order in `test-i2cp-session-lifecycle`.
- Carry I2CP delivery hints by value through the same admission and
  fallback callbacks. Apply the Java tag tables independently and
  only to ElGamal sessions. Use the same capped count for capacity
  and generation. Suppress only the optional LeaseSet clove and leave
  its update pending for the next eligible send. Check consecutive
  sends against the same ratchet in `test-eciesx25519-ratchet-session`.
  Count unsupported hints by category without retaining flags.
- Select HTTP outproxies after authentication and target checks.
  Keep affinity per listener and normalized host/port, expire on
  access and never persist or log the cache. Bind each result to
  its original pool and serial. A failed connect can influence a
  future request only. Exercise late results, POST, LRU pressure
  and cooldown in `test-http-proxy-limits`.
  HTTP and CONNECT inherit the common pool only if their list
  was omitted. An explicit empty list or cooldown exhaustion must
  never select another group. Keep I2P names, including .i2p.alt,
  out of the system resolver. Check URL userinfo refusal in both
  the informational and ordinary command-line paths.
- `proxy.i2p` is a reserved local proxy host with fixed replies and no
  lookup/helper/outproxy/mutation side effect. Keep local `/` 200,
  `/add` and bare `/b32` 409, invalid-query `/b32` 400, other paths 404,
  HEAD body suppression and CONNECT/connect-only 403. Outproxy exhaustion
  returns 503 with the correct reason phrase. Address-book misses classify
  ordinary and short `.b32.i2p` (<60 total)/`.b32.i2p.alt` (<64 total)
  hostnames as 502, a 52-character b32 label as 504 and malformed
  61..63-total-character `.b32.i2p` or other malformed b32 labels as 400
  after stripping trailing dots. Refuse single-label clearnet hosts (including
  trailing-dot forms) before any resolver; only dotted names or IPv6
  literals may reach an outproxy. Strip response `Set-Cookie` headers whose
  Domain is the shared `i2p`, `b32.i2p`, `i2p.alt` or `b32.i2p.alt` suffix
  while preserving ordinary site domains. Cleanse outproxy credentials
  after building auth headers. Regression: `test-http-proxy-limits`,
  `test-i2ptunnel-http`.
- SAM UDP port, protocol and delivery overrides commit together. An omitted
  operand inherits its default, but an invalid or repeated operand
  rejects the whole datagram before destination resolution. Exercise
  the shared parser in `test-sam-datagram-framing` with a valid first
  override followed by a malformed or duplicate field.
  Copy session defaults per subsession and again per packet. Use
  I2CP's code tables in the SAM adapter, convert EXPIRES seconds
  separately from clientMessageTimeout milliseconds and keep a
  disabled reply LeaseSet disabled. The core queue owns one local
  policy per message, never a Datagram2/3 wire option. Prune before
  admission and lookup, cap even a deferred queue, and batch only
  defaults. In `test-datagram-version-dispatch` verify independent
  expiry while the same LeaseSet request remains outstanding.
- I2CP inbound transfers reserve both a record and the complete framed
  size before posting from a destination. The reservation follows the
  pending payload through notification and expires on the server timer.
  Bind BEGIN/END to the session before extracting a record. A BEGIN
  consumes the payload once, so duplicate BEGIN and later END cannot
  redeliver it. Keep the explicit fastReceive path and idle expiry
  independent of the control socket read deadline. Exercise both modes
  in `test-i2cp-session-lifecycle` with a signed CREATE SESSION.
- `I2CPServer` owns its own `jthread` and shared executor. Lifecycle calls
  serialize on the control thread; admission and accept generations share a
  separate barrier. Stop joins before transferring exclusive executor
  ownership to drain teardown, never racing a live worker after a timeout.
  Keep an independent accepted-connection registry: clients awaiting their
  first protocol byte do not yet have assigned sessions. Owner-thread Stop
  requests shutdown; the controller joins before restart or destruction.
  Registered session snapshots may outlive the facade only after teardown;
  their executor authority must be destroyed after all timers and sockets.
  External session sends/termination pin the separate lifetime barrier through
  queue publication; shutdown acquires lifetime before admission, then releases
  both before joining. Executor-owned callbacks need no lifetime lock because
  the controller joins and drains before retiring the facade. Never hold that
  lock while stopping a destination: its producer may need it to finish a send.
  Directly constructed unregistered sessions still borrow their owner's
  lifetime. `test-i2cp-session-lifecycle` prepares duplicate start, silent
  connections, concurrent stop/start, queued duplicate stop, self-stop and
  retained-snapshot regressions. Compilation and execution remain pending CI.
- `Terminal.h`'s `Put(text, limit)` is a column budget. UTF-8 decoding and
  width live in `tui/TerminalText.h`; a second table in `main.cpp` or the
  backend drifts and tears the layout.
- `LineEditor` must cleanse full text capacity on Reset/destruction and
  wipe undo/redo stacks and the kill ring on Reset, destruction and bounded
  eviction. Secret fields never save undo snapshots or copy/yank into
  shared history, and public fields start without a previous field's
  history. Regression: `test-tui-line-editor` private-history controls;
  mail/IRC secret prompts rely on this boundary.
- TUI command registrations need bounded argument grammars, unique
  names/aliases, explicit `Scope`/`CanUse` gating and registered shortcuts
  so Help, palette and custom keymaps reach one typed handler. NetDb trust
  and lease-access panels own their keys through `AllowedInNetDbPanel`;
  directory operations must not fall through while a panel is open, and
  panel-only actions stay unavailable in the directory. Torrent list clearing
  uses `ClearProjection` to clear local search/filter/marks before
  session-wide actions and treats a changed selected identity as lost.
  Exercise `test-tui-workspace` registered operations and
  `test-tui-navigation` projection clearing.
- `0xc0000374`/SEGFAULT in a test whose sources and linked product units are
  unchanged, with clean audited ownership chains, needs PageHeap or a
  minidump before a fix is claimed. The Windows lane previously turned a
  `FreeSid`/`LocalFree` mismatch into a crash in whichever binary allocated
  next, so treat process-wide faults as one class (RT-012).
- For a fixed cell, capacity (`maxLen - offset`) is the memory-safety bound.
  A declared length may reserve a gateway header; give it a separate floor
  instead of rejecting a valid transit message.
- Parsers that commit into live containers must stage their result and swap
  only after full validation, so a truncated document cannot publish a
  partial state.

- Any singleton that owns a service/context must reject work before that
  context exists: `Transports::SendMessage`/`SendMessages` return an invalid
  future when `m_Service` is null. The online flag defaults to true, so a
  pre-start send would otherwise dereference null.
- A checksum/IV suffix written next to a fixed-size cell needs a capacity
  check before the copy (`TunnelEndpoint`), not only a documented
  precondition.

- Streaming lifetimes are now two-sided: a `Stream` holds a strong
  `StreamingDestination` (so pending timers still find valid packet pools) and
  `StreamingDestination::Stop()` marshals `StopInternal()` onto the owner's
  io_context with a bounded wait. SAM must not call `Stop()` directly from its
  control thread and `ClientDestination` must keep
  `m_StreamingDestinationsMutex` around every default/per-port lookup. Invoke
  the returned `shared_ptr` only after dropping the lock; callbacks re-enter
  the registry. This deliberately trades a possible owner/stream cycle (broken
  by `StopInternal()` clearing the map) for no dangling reference.
- SSU2 reassembly charges `outOfSequenceBytes`/`numOutOfSequenceFragments`
  when queuing and releases them on consumption. The caps are 64 fragments per
  message, 512 out-of-sequence fragments per incomplete message, 128 KiB per
  message and 32 incomplete messages per session; keep them together and reset
  the counters when a pooled `SSU2IncompleteMessage` starts a new first
  fragment. Do not collapse the per-message and per-session limits.
- Retire the SSU2 timer run on the service thread before canceling its
  six waits. Exercise an already successful old completion after the same
  executor restarts in `test-ssu2-socket-lifecycle`.
- `SSU2Server` declares its packet/message pools before `ReceiveService` so
  reverse member destruction stops/destroys the service before releasing the
  storage its handlers may reference. Preserve this order when adding or
  moving members.
- `RouterInfo::SSUExt` owns `mutex`; `GetIntroducers()`/`HasIntroducers()` are
  the only cross-thread readers. Do not iterate or index the live vector from
  SSU2, and do not call `UsesIntroducer()` while already holding the SSUExt
  lock (`UpdateIntroducers(address, …)` is the locked variant). Local
  `AddNativeIntroducer`-style helpers and `RouterContext` clears must take the
  same lock. Address-slot copy-on-write and SSU2 endpoint publication were
  closed statically by AUDIT-DEC24-03 (clone/install snapshots and endpoint
  mutex copies); remaining live RouterInfo state and SSU2 socket sharing
  remain SEC-025.
- `TorrentFile` serializes `Save`/`Load` with `OpenLocked`/`CloseLocked`;
  never call the public `Open()`/`Close()` from inside a locked disk path, and
  keep `GetFullFilePath()` by value. `InitTorrentFiles` now separates disk
  observation (`BuildTorrentInitPlan`, no live object mutation except
  storage-owned POSIX two-link recovery) from service commit
  (`CommitTorrentInitPlan`), which validates transfer generation, exact live
  instance/hash and stopping state before applying resume persistence, file
  paths/parts/payload capabilities, scratch adoption and the capacity gate as
  one service-thread publication. Scratch is tunnel-scoped; unused worker
  handles are released on the disk queue (`PieceScratch::ReleaseWorkerHandle`)
  and destructors perform no IPC. Preserve stale/malformed cleanup and the
  single capacity assignment on every path.
- Proxy handshakes are bounded: SOCKS stores pipelined bytes in
  `m_DeferredAuthInput` and resynthesizes the receive path from
  `SentSocksResponse`; do not parse request bytes before the RFC 1929 reply
  write completes. HTTP/SOCKS share the 30 s timeout shape; `ServiceAcceptor`
  caps concurrent handlers at `MAX_ACCEPTED_HANDLERS` and rejects, rather than
  queues, excess sockets.
- `I2PControlService::Stop()` must check
  `running_in_this_thread()` before `join()`; destruction from a control
  handler would self-deadlock. `I2PTunnelInfoHandler` uses lock-copied tunnel
  snapshots, never the legacy reference accessors.
- I2PControl now keeps only PBKDF2 credential material (never plaintext after
  bootstrap), wipes password/derived/encoded buffers, invalidates tokens on
  change and refuses authentication while the credential state is locked. A
  failed password write must verify the prior artifact through the same
  backend: an intact prior state reports `WriteFailed` and keeps auth
  working, while a missing/changed/unverifiable state locks auth and further
  changes until restart. The delegated path reads only class 21 and never
  falls back to local paths. Exercise malformed/oversized/wrong-owner/link
  artifacts, absent-marker spoofing, ambiguous write rollback and ambiguous
  lock in `test-i2pcontrol-credential`/`test-datastorage-worker`.
- I2PControl TLS (`SEC-4503`): leaves are provisioned input and are never replaced.
  Existing, partial or delegated leaves are read-only; only a direct-storage
  pair with both leaves absent may create via `AtomicCreatePrivate`
  (`WritePEMAtomically`). Reject symlinks, hardlinks, nonregular files, foreign
  owners, lax POSIX modes or non-private Windows DACLs, oversized/trailing or
  malformed PEM, encrypted keys, provider errors and read races. Windows leaf
  reads open with `FILE_SHARE_READ` plus `FILE_FLAG_OPEN_REPARSE_POINT` and
  recheck volume/file identity, attributes, link count, timestamps and private
  DACL after the read to close TOCTOU substitution. `ParseI2PControlCertificatePair`
  classifies malformed/trailing PEM as `InvalidPem` and parseable key mismatch
  as `Mismatched`; provisioning maps these to `InvalidArtifact` (or
  `PublicationFailure` for a malformed created pair) and `MismatchedPair`.
  Install the validated in-memory pair into `SSL_CTX` without reopening paths;
  diagnostics are fixed and never contain paths, key material or provider
  error text. Regression: `TestCertificateArtifactPolicy` in
  `test-i2pcontrol-credential` and `control-security-static` certificate-policy
  pins.
- HTTP server-tunnel keep-alive/pipelining is a bounded state machine:
  `I2PHTTPServerSession` retains coalesced bytes only in bounded pending/
  deferred buffers, re-parses every request and opens a fresh backend with
  forced close (except validated 101 upgrade). Client/backend writes are
  queued with explicit byte caps and weak-owner callbacks; timers carry
  sequence/token fences; Terminate closes backend and clears queues. Never
  forward pre-parsed trailing bytes to a backend, reuse a gzip response on a
  keep-alive connection, or let callbacks outlive the session/backend
  generation. Regression: `test-i2ptunnel-http`, `test-i2ptunnel-server-http`.
- I2CP per-message settlement uses a bounded pending table (256) keyed by a
  CSPRNG token and owner generation+nonce, with one timer for the earliest
  deadline. Reserve correlation only after the wrap succeeds and roll it back
  on failure; a token settles at most once, so late lookup/ACK completions
  after timeout or failure must emit nothing. Stop clears pending state and
  advances generation; local delivery precedes tunnel readiness (Loopback/
  LocalSuccess/LocalFailure), and `i2cp.messageReliability=none` suppresses
  all status emission while delivery continues. Regression:
  `test-i2cp-delivery-status`, `test-i2cp-session-lifecycle`.
- The Unix I2PControl socket cleanup compares device/inode while the
  listener's bound descriptor is still alive. A regression that closes the
  old descriptor before unlink/rebind can trigger filesystem inode reuse and
  falsely make the replacement look identical. Keep the original listener
  open through cleanup when modeling the service's replacement race.
- SAF `SafEnv` treats a failed `PushLocalFrame` as a failed call and clears the
  pending `OutOfMemoryError`; leaving it set corrupts the next JNI call on the
  same thread. Device evidence is still pending.

- BOB tunnel completions use weak derived ownership plus an atomic stopped
  state, a pending-receiver registry and a short admission mutex shared with
  handler publication; `STOP`/`CLEAR` may otherwise release the last owner or
  publish work after draining. I2PControl uses bounded admission, per-operation
  deadlines, asynchronous bounded HTTP reads, capped tokens/authentication and
  create-only TLS PEM provisioning without replacing existing leaves.
  `control-security-static` pins these seams; runtime TLS slow-client and BOB
  teardown coverage remains pending manual CI.

- CONC-011 registration tokens prevent stale teardown from removing another
  Datagram owner. External reset drains outside registry locks; callback reset
  returns false without waiting to avoid callback cycles. Do not destroy raw
  callback targets on that result. Per-caller ASan/TSan coverage remains pending.


- Queue admission checks must share a lock with enqueue and shutdown close;
  checking an atomic flag before `Put` alone leaves a post-after-drain race.
  Tunnel/netDb lifecycle locks remain separate from the short admission locks.
  Producers must stop across restart; no generation is carried in wire queues.
- Profile expiry only owns canonical encoded-hash filenames at their expected
  shard and regular non-symlink leaves. Preserve unknown/temp/backup leaves;
  process-local locking does not protect a hostile concurrent filesystem owner.


- CONC-010 uses immutable process-local profile-root authority and flushed
  same-directory replacement; storage IO/cleanup is serialized and shutdown
  drains postponed updates after producers stop. Cross-process ownership,
  abandoned staging cleanup and retained external mutators remain open.
  `test-router-profile-storage` is prepared, not executed.


- Profile lock order is map -> instance state, or instance IO -> state;
  instance methods never acquire the map mutex. The RNG mutex is released
  before taking profile state. Cache eviction requires sole map ownership;
  failed persistence must restore dirty state. `test-router-profile-race`
  covers object/publication/queue contracts; storage races use
  `test-router-profile-storage`.
- `Transports::Stop()` ordering is load-bearing: join the worker, cancel
  timers, stop servers, clear peers while both server `io_context`s are alive,
  then reset servers. Cross-thread `IsBound*` reads must use the `m_Has*`
  atomics, never `unique_ptr != nullptr`.
- `jthread` RAII does not close descriptors or unlink paths. `TuiServer` must
  `request_stop()` then `join()` before closing/unlinking, and all waits must
  be bounded; the Windows TUI still uses its own thread/stop event.
- Log text, writer queue and recent ring are independently bounded. Queue drops
  are counted, and the recent ring may contain a record the writer dropped.
- Cooperative cancellation, complete Android/Datagram caller lifecycle
  verification and the `Transports` detach fallback remain residual areas; see
  [`references/audit-matrix.md`](references/audit-matrix.md).
- Prepared seam regressions are `unit`-labelled; do not claim ASan/TSan or
  runtime coverage from them.

- The operator blocklist is published as an immutable
  `std::shared_ptr<const OperatorBlocklistSnapshot>`; readers
  (`IsOperatorBlockedAddress/Router`, netDb selection) must stay lock-free and
  must not mutate it. Explicit `ADMIN BLOCKLIST-RELOAD` validates a complete
  nonempty replacement and swaps the snapshot atomically, preserving the last
  snapshot on rejection and revoking reload at Stop. Runtime bans live in a
  separate bounded mutex-guarded set (1024, memory only). Do not add an
  automatic file watcher or per-query file access.
- Address-book subscription merges must preserve existing bindings and
  queue alternatives in the bounded `merge-conflicts.txt` sidecar.
  Keep the saturating counter separate from stored review rows. Limit
  streams before allocating lines. Reject truncated batches before any
  binding change. Keep the subscription mutex out of network I/O and call
  `RearmSubscriptionsTimer` on the destination io_context.

- NTCP2's AEAD-failure drain owns one fixed 1041-byte buffer per session and a
  single `m_ReadTimer`; nothing may be written while draining and the timer is
  cancelled in `Terminate()`. Do not allocate the drain size from input.
- SSU2 `m_Address` is read by the transports thread and written by the SSU2
  service thread; copy it only through the mutex-guarded accessors. Fragment
  reassembly charges `sizeof(Fragment)` (fixed 1500-byte slab), capped at 64
  fragments per message, 128 KiB per message and 32 incomplete messages per
  session; do not revert to payload-length accounting (it under-counts memory)
  or to 128 incomplete messages (12 MiB per session).

- Handshakes can outlive the X25519 supplier. Keep key ownership
  independent of queue storage and transfer only the last owner of a
  never-published pair for reuse. Return null after provider failure,
  back off an empty queue and retire its entries outside the lock.
  Exercise release after supplier destruction and failed NEXT_KEY
  acquisition. A retry must retain the old pair and reuse the same
  transition without advancing the key ID until it succeeds.
- Ed25519 `BN_free` is only for public values; blinded scalars and nonces use
  `BN_clear_free`. Off-curve point decoding returns an empty point.
- Ratchet NS/NSR stack secrets are cleansed with `OPENSSL_cleanse` on every
  exit. Unknown LS2 encryption-key sections are stored with their opaque wire
  length; `IsEncryptionKey` callers must pass a buffer at least that long.

- netDb selection filters and store validation must use
  `GetProfileIfExists`/`GetRouterProfileIfExists`; `GetProfile()` may create a
  profile and read it from disk and must never run under `m_RouterInfosMutex`,
  `m_FloodfillsMutex` or another netDb container lock.
- `AddRouterInfo` publishes an already-validated candidate generation instead of
  mutating the stored RouterInfo under the map lock; readers may retain an older
  `shared_ptr` snapshot by design.
- The netDb inbound queue is bounded (1024) and new RouterInfos are capped
  (1000/4000, updates/reseed exempt); keep `PutIfBelow` and the drop counter,
  and never add an unbounded `Put` path.
- DatabaseLookup parsing uses `ParseDatabaseLookupExcludedPeers` (0..512
  hashes, 16 KiB max; reject >512/truncated before allocation or throttle
  charging and never partially reset an existing set) and
  `ParseDatabaseLookupReplyKeyBlock`. The 0x12 form is structurally parsed as
  a 32-byte public key without tag count/tags, but `CanEncryptDatabaseLookupReply`
  keeps it non-encryptable: drop with fixed diagnostics and never answer
  cleartext or charge throttle. Cap exploratory/regular search replies at
  three referrals. Regression: `test-netdb-lookup-wire-bounds`,
  `test-netdb-store-lookup-hardening`, `test-i2np-dispatch-policy`.
- `NetDb::Stop` runs one bounded final persistence before clearing maps; do not
  remove it without an equivalent flush, and keep the persistence call after
  producers are quiesced.
- `Tunnel::Build` must never index the shuffled build-record map by an unplanned
  hop: `PlanTunnelBuildRecords()` validates first, and `ClampTunnelLength()`
  bounds config/reconfigure/selection (inbound reserves the phony slot).
  `CreateBuildRequestRecord()` zeroes failed records; an unwritten record must
  not be sent.
- The custom tunnel peer selector is a `TunnelPeerSelectorHandle` (pointer plus
  weak owner). `TrySelectPeers()` pins the owner for the whole call outside the
  pool mutex; a raw selector dereference after `expired()` is the old UAF.
- The inbound tunnel queue is bounded (`PutIfBelow`, 8192) with a drop counter,
  the destination garlic queue is bounded (256, oldest dropped), the transit
  build replay table is bounded (4096, 8-minute decay) and the clove replay
  filter is bounded too. Never add an unbounded post path fed by a transport
  thread.
- Clove dispatch validates framing/count, staleness, destination/router target,
  nested-garlic rejection and the targeted type allowlist before local or
  remote action. ROUTER-mode ECIES and ElGamal cloves deliver locally to the
  local router or forward remotely according to the enclosing garlic's tunnel/
  direct origin; keep compact expiration reconstruction (`seconds*1000+500`),
  +20 s minimum only for remote tunnel/origin forwarding, original local/direct
  expiration, compact writer rounding/saturation and atomic I2NP reconstruction.
  Bind reply/key authority only to direct transport ingress. Regression:
  `test-garlic-clove-policy`, `test-i2np-dispatch-policy`.
- Garlic session state takes `m_StateMutex`; the destination must snapshot
  `m_Sessions`/`m_ECIESx25519Sessions` and call sessions outside
  `m_SessionsMutex`. Holding the map lock while calling a state-locking session
  is an ABBA deadlock. `IsTerminated()`/`IsExhausted()` stay atomic so the
  tag-budget path needs no state lock.
- The provider `HKDFContext` is not reentrant: use the per-thread
  `GetThreadLocalHKDFContext()` and never share one instance across threads.
- `GarlicDestination::GetRng()` returns a per-thread `std::mt19937`; never
  restore a shared generator member, because the destination service, streaming,
  datagram, torrent and timer threads all request random selection.
- `StreamingDestination::AcceptStream(timeout)` must keep its state in a shared
  heap object and unregister on timeout: an acceptor lambda installed in
  `m_Acceptor` must never capture caller stack references. Acceptors are
  tokenised (`RemoveAcceptor`) and `ResetAcceptor()` completes every armed
  waiter with `nullptr`.
- The SAM and I2CP control planes are bounded and asynchronous: a connection/
  session cap with exactly-once release, cancellable handshake/header/body
  deadlines, and no blocking `available()`/`read()` on the service thread. An
  idle established control connection is not closed (Java disables the socket
  timeout after HELLO).
- `I2CPBlindingInfo::WipeSecrets()` cleanses and clears both the auth key and
  blinding-secret containers; copied/moved records wipe their temporaries so a
  cleared record has empty secret fields, not merely zero-filled lengths.
- Separate the SAM TCP payload ceiling from the UDP packet bound
  and the full inflated frame. Subtract the actual offline section,
  transient signature and encoded options before signing. Check both
  sides of each limit with uncompressed output. The extra byte on
  SAM UDP receive detects truncation and is never payload capacity.
  Test a full RAW payload with 1024 bytes of header, then move LF
  into the sentinel budget. For shorter payloads, exercise the
  independent 2048-byte opening line bound and binary NULs on
  both sides of LF in `test-sam-datagram-framing`.
- Datagram2/3 must omit empty options. For nonempty maps, preflight
  every 8-bit field and the complete 16-bit body before the first
  write. Keep the 512/256-byte sender budgets inclusive of the prefix.
  Use Mapping::ToBufferExact, never the prefix-only legacy encoder.
  Check the observer sees both complete boundary frames and no extra
  submission after rejection in `test-datagram-version-dispatch`.
- Datagram receivers are keyed by `(protocol, port)`; a port-specific
  registration is never promoted to the destination wildcard, because that
  would deliver an unaddressed port to another subsession. Options are per call
  and the (in)deflater plus the datagram session state are mutex-guarded.

- A stopped tunnel is a resource boundary: `I2PServiceHandler::Terminate()` is
  virtual, handler teardown snapshots under the mutex and terminates outside
  it, and `Stop(bool)` must close every accepted stream/socket. The old
  non-virtual call poisoned `m_Dead` and leaked connections for an hour.
- Server-tunnel admission is decided before a stream exists: the
  `StreamingDestination` admission predicate takes a lock-free snapshot and a
  denied SYN is dropped or answered with one signed RESET, never accepted then
  closed.
- Reseed is cancellable (`std::jthread`/`stop_token`) with per-phase and
  per-host I/O deadlines; an admin reseed must never block the admin thread,
  and `Stop()` cancels and joins it. Never delete cached RouterInfos from a
  downloaded bundle.
- Address-book files are written only with `fs::AtomicWrite`/
  `AtomicWritePrivate`; never reopen a pathname to write after checking it.
- BOB and I2PControl are local-control boundaries: bounded sessions/lines,
  same-UID peers where the platform exposes credentials, 0600 local sockets,
  escaped JSON and strict numeric parsing. NTP treats every reply as untrusted
  until source/mode/leap/stratum/origin validate and three servers agree.

- A worker role must be bound to its spawner (nonce on fd 5); a role selected
  only by `argv` can be adopted by any same-UID process with its own
  socketpair. Close fd 5 before parsing frames or applying the sandbox.
- Artifact writes delegated to a worker never fall back to a direct filesystem
  write; a failed installed writer and an unavailable worker both fail closed.
  Keep the last `router.info`/fixed-file buffer on failure instead of clearing
  the save flag and losing the update.
- Storage clients are generation-fenced: drop replies older than the current
  generation, return `Busy` on id exhaustion, and never auto-replay a write
  whose completion is unknown.

- The message registry is the only role/limit/version/descriptor authority; a
  duplicated allowlist is a security drift. A decoding fault must be answered
  only when the header is attributable (magic+version+length), and the fault
  budget is bounded; otherwise close.
- Descriptor policy is per type: a `None` type must reject a descriptor, a
  `Required*` type must reject a missing one, and a rejected descriptor is
  always closed. A pre-opened log fd is bound to the configured path identity,
  not just its kind.
- `Cancel` must never be treated as a rollback or a licence to replay; drain the
  reply and report failure. An idle timeout is not EOF.

- A per-frame credential check must use the declared peer expectation, not
  `SO_PEERCRED` of the socket creator; the latter is stale after a credential
  drop and both rejects legitimate frames and accepts the wrong reference.
- Capability teardown after `setuid` is a silent no-op (EPERM). Drop while
  privileged, verify with `capget`, and re-verify in the worker.
- Storage confinement must deny the connection lifecycle and process creation,
  not only socket creation; a writable Landlock root must not grant `EXECUTE`.
- Linux optional cgroup-v2 wiring reads `OPENI2PD_PRIVSEP_CGROUP`,
  `_MEMORY_MAX` and `_PIDS_MAX`: all three completely unset disables it;
  any present variable (including empty) requires a complete valid absolute
  non-root delegated cgroup2 path with positive decimal limits and fails
  closed without echoing configured values. Limits apply after the capability
  drop and before Landlock/seccomp in worker profiles and the supervisor
  bootstrap; the privileged pre-exec child creates the optional namespace,
  and the bootstrap claims no Landlock domain because each exec'ed child
  installs its own after opening its sink. Writes are non-transactional: a
  later failure leaves limits/membership applied, so terminate the worker and
  retry only with a fresh delegated cgroup. Regression:
  `test-privsep-linux-sandbox`.

- Torrent DHT input has split threading: repliable datagrams are queued and
  parsed on the tunnel service thread; raw sender-less frames are copied/posted
  by `TorrentsTunnel` and limited to 1024/60 s. Token state is a bounded FIFO
  with a per-node quota; routing caps two node IDs per destination. Treat any
  direct network-thread call into the DHT as a regression.

- Comment ingress is bounded twice: 40 new entries/60 s per connection and 80
  per torrent, independent of reconnect; only non-duplicate entries are
  charged. Anonymous entries have a separate visible quota, and normalization
  (whitespace/zero-width) must not rewrite stored text. Comment text, owner
  labels and keys are never logged.

- Sanitizer/fuzz CTest budgets are 300 s per test (the normal 120 s budget is
  too short under ASan/TSan). Sanitizer jobs run CTest serially (`-j 1`) to
  avoid TSan memory pressure; release/platform jobs may use `-j 2` only with
  `RUN_SERIAL`/`RESOURCE_LOCK` on fork, sandbox, storage and fixed-`/tmp`
  tests.
- A skipped/partial coverage path must not look like a pass. Return 77 with a
  registered `SKIP_RETURN_CODE` for a platform stub, or keep the assertion
  active; never print `skip:` and return 0. Fuzzer harnesses must compile
  their asserts through `i2pd_enable_test_assertions()` even in RelWithDebInfo;
  MSVC uses the early assertion header and GNU-style drivers use -UNDEBUG.

- Fuzz corpora are checked in under `tests/fuzz/corpus/<target>/`; every
  target has a small non-secret seed (≤64 KiB), a per-target `-max_len` and a
  per-target `-artifact_prefix`. CTest uses 1024 bytes for
  `fuzz-signature-der`, 16384 for `fuzz-(http|tui|sam|i2cp|privsep)` and 65536
  otherwise; the manual `validation.yml` fuzz loop currently passes one global
  `-max_len=65536`, so the per-target CTest bound is authoritative for the
  smoke pass. The static checker rejects an empty/orphan corpus,
  credential-like seed names and a target missing from either the build or run
  list. Do not rely on an empty `$RUNNER_TEMP` corpus.
- Fifteen fuzzers are current: the original eleven plus `fuzz-ntcp2-blocks`,
  `fuzz-sam-control`, `fuzz-i2cp-message` and `fuzz-i2np-database`. Fuzz
  targets compile with `-fno-sanitize-recover=all`; the fuzz job sets
  `ASAN_OPTIONS`/`UBSAN_OPTIONS` at job level and records a per-target
  pass/fail row and log.
- Keep ASan, UBSan, their combined run, standalone LSan and TSan distinct.
  CTest is serial with a 300 s per-test default. `test-ssu2-payload-blocks` is the pure
  negative framing matrix for `ValidateSSU2PayloadBlocks`. TSan findings are
  not suppressed; expected race residuals stay tracked instead of hidden by a
  suppression file.
- For a fixed local byte array, place `ScopedByteCleanse` in the same
  scope before the first provider call. Release its contents after the
  last use and preserve the destructor on failures and subsequent writes.
  Use `SecureBytes` for variable-length owners. Exercise partial writes,
  exception unwinding and adjacent canaries in `test-secure-bytes`.

- Pass `unsigned char` (or an explicit cast) to `<cctype>` functions such as
  `std::tolower`; a negative `char` is undefined behavior. The proxy header
  parser and log sanitizer both pin the cast, so a new byte classifier must
  do the same.

- Do not accumulate a bounded count in the narrow type used by the wire field.
  Use `size_t`, apply the limit guard, and cast once at serialization; a
  `uint8_t` NACK counter wrapped before its `>= 256` guard and could bypass the
  saved-packet cap (`SEC-033`, `libi2pd/Streaming.cpp`).


- Check `AtomicCreatePrivate` for destination keys and managed identities.
  Keep `AtomicWritePrivate` for mutable records. Preserve the last valid
  secret when reading, publishing or deleting fails. Check compact
  key generation against actual span lengths on provider failure.
  LeaseSet2 DH/PSK derivation buffers use scoped cleansing.
  `HashedStorage::Path` returns empty for an empty identifier.
  callers still must provide canonical encoded identities. Preserve
  no-follow/private atomic writes for new secrets. Direct log path sinks now
  use a validated append handle: POSIX walks parent components with
  `openat`/`O_NOFOLLOW`, validates inode/owner/link count, and applies mode
  0600 through the descriptor; Windows rejects reparse ancestors and applies
  a protected owner/SYSTEM DACL to the handle. `test-log-lifecycle` pins
  symlink/hardlink rejection, file privacy and rotation behavior. On the
  direct file route both daemon and embedding startup must check
  `TrySendTo` before loading identities. Keep the error path free of
  local paths and require the Linux `tests/daemon-recovery.pl` log alias
  case to leave both names and the original bytes intact. Worker sinks
  have separate admission checks. Manual CI is pending.
  `SecureBytes` provides the
  capacity-wipe contract for owned secret containers: full allocated capacity
  is cleansed on destruction, clear, assignment, resize/shrink, reallocation
  and move (including failure paths); bytes beyond `size()` stay zero, moves
  copy to fresh storage and cleanse the source, copies are independent,
  capacity is capped at 16 MiB, and `swap` transfers ownership without
  cleansing. Callers must bound inputs before constructing/converting,
  keep borrowed views valid only for the synchronous call, and avoid implicit
  vector/string copies; the compatibility `std::string`/`std::vector` secret
  APIs and config/auth strings remain residuals under CRY-237. Regression:
  `test-secure-bytes`.
- The December 25 sanitizer batch exposed a production variant of the
  temporary `string_view` bug: BEP 10 `SendExtendedMsg()` passed
  `CreateInteger()` results directly into a field vector and then read
  them after the full-expression temporaries died. Keep every encoded
  value in a local string until its consumer finishes, and check inline
  arguments in `emplace_back`/aggregate initializers as well as returned
  views.
- The 2026-11-02 sanitizer batch found two test-fixture lifetime bugs where a
  parser/decoder returned `string_view` into a temporary input (blocklist and
  torrent DHT). Keep backing strings alive for the full lifetime of returned
  views and search all tests for stored parser results from temporary strings.
- Boost.Asio `io_context::poll()` runs ready handlers and can leave the
  context stopped once no work remains, but one call is not guaranteed to
  run a handler posted by an earlier ready handler on every supported Boost
  version (Arch Boost.Asio 1.92 exposed `Stream::AsyncClose` posting `Close`
  which posts `Terminate`: a single `poll()` left the stream `New`). Drain
  ready handlers in a bounded loop (restart only when `stopped()`) via
  `tests/io-context-drain.h`, and audit every sequential poll-driven fixture
  when one exposes a missed callback (`TF-049`). Avoid fixed poll-count
  loops as a substitute for executor lifecycle management.
- A successful poll does not complete a half-closed stream's queued write.
  Test completion state must remain owned until cancellation/destruction,
  just as production callback state does. Exercise the deferred teardown
  with heap-owned completion state and a weak-expiry assertion.
- Fixtures that create registered streaming destinations must explicitly
  stop their ClientDestination before releasing it: the port registry and
  streaming owner retain each other until Stop removes the registrations.
  For a context without a runner, stop it first to select synchronous
  teardown, then restart/poll canceled callbacks before checking weak expiry.
  Do not weaken stream ownership to compensate for a missing fixture stop.
- A stopped member `io_context` may still own queued cancellation handlers.
  Member timers must not strongly capture their owning destination: canceling
  the timer and stopping its executor does not drain that queue. Capture a
  weak owner, lock it before invoking the callback, and test shutdown by
  dropping the external owner and observing weak-pointer expiry (`TF-056`).
  Extend the same ownership-graph review to `post` handlers, `onDrop`
  continuations, and stored request-completion functions. A pending request
  owner should be weak when the request map belongs to that owner; request
  callbacks complete with `nullptr` if the owner expires, and final pending
  request completion belongs in destruction after weak callbacks can no longer
  acquire it. Do not mutate an executor-owned request map from an external
  `Stop()` path. Operation-owned socket handlers may retain their session until
  actual I/O completion; classify that authority separately from a self-cycle.
  The `ClientDestination` session snapshot post also uses a weak owner so a
  queued snapshot cannot dereference a destroyed destination. Remaining I2CP
  server raw-`this` stop/start posts need a separate lifecycle review; this
  change does not prove those queues are drained. BOB's stored lookup/ping
  callbacks must not retain the command session that owns the same destination;
  BOB inbound lookups also weakly retain removable address receivers. SAM's
  b33 datagram send continuation must weakly retain `DatagramDestination`,
  because that destination owns the `LeaseSetDestination` whose request map
  stores the callback. The BOB cached-ping post and pong/timeout handlers also
  use weak session/streaming owners so a stopped queue or unanswered ping
  cannot retain the command session cycle. `check-control-security.cmake` pins
  these ownership seams; live protocol teardown evidence remains pending.
- CONC-029's trusted-router vector race and core-side Error response are
  implemented statically; the Windows console connect issue is still open.
  Confirm each item against TODO and current source before describing it as
  unresolved.

- Cleanup timers must cover their cleanup work in try/catch and always rearm
  with a fixed non-secret diagnostic; an allocation or tag-compaction failure
  must not stop future cleanup. Ratchet ACK obligations and timestamps commit
  only after complete wrapping, inbound ACK obligations use the dedicated
  monotonic 600-second bound, and tag cleanup uses the documented
  state -> tags -> tagset-leaf lock order with exception-safe shrinking.
- Parser and control hardening: invalid NTP offsets return `std::optional`
  (never a valid zero correction), receive/transmit ordering is
  rollover-aware, Destination auth-key options reject malformed/gapped sets,
  and I2PControl stages all NetworkSetting operands before applying and
  resends restart only after authoritative policy admission. Worker
  credentials reject uid 0 and gid 0 and return value snapshots; SELinux
  capability grants are core-only least privilege and unreadable confined
  contexts fail closed.
- Async client ownership: SAM STREAM FORWARD and SESSION CREATE/ADD UDP
  forward hostname resolution use generation/weak owners, deadline timers
  (60 s), a bounded pending-read probe for client teardown and cancellation
  in Terminate(); BOB `inhost`/`outhost` resolution uses an 8 s deadline,
  sequential hostname queries, one bounded read, a pending-session registry,
  nickname/proxy revalidation before commit and cancellation on
  stop/destruction. `.i2p`/`.i2p.alt` and invalid numeric/hex shorthand never
  reach the system resolver. The BOB command fixture uses a private test
  seam to own an idle resolver without arming a system lookup, so injected
  completion/timeout/teardown fixtures cannot race a real localhost result;
  the client-close fixture also pumps the service until an asynchronous peer
  FIN is observed or its bounded deadline expires.
  SOCKS UDP relay
  registrations are reset and the trusted port released once on teardown.
  NTCP2 establishment uses a total session deferred deadline, and SSU2
  fragment expiry uses immutable first-fragment time.

- 2026-12-24 preventive audit fixes: pool deleters retain shared state;
  SSU2 endpoint snapshots use a mutex; `RouterContext` publishes COW address
  snapshots; `TorrentsTunnel` raw datagrams reserve bounded frames/bytes
  before copy/post, BEP 47 padding never receives storage/SAF authority, and
  the startup recovery gate is exception-safe. `AddressBook` uses an explicit
  subscription worker with a stop source and shared receiver admission;
  `LeaseSetDestination::Stop` completes pending lookups; `GarlicOwnerLease`
  and ECIES `OwnerAuthority` retain owner lifetime without double loads;
  `I2PService` admits handlers by generation and serializes teardown on the
  destination executor, using the destination's owned-executor liveness and a
  bounded non-running fallback; I2PControl joins its worker before
  close/drain/restart.
  IPC uses one channel-owned violation budget and treats `ECHILD` as lost
  wait authority unless pidfd confirms exit. Keep BEP 47 padding,
  metainfo/C1 validation, and SSU2/NTCP2 timeout regressions in manual CI.
- Never move an async completion into a helper lambda before the live
  post path; `RequestDestinationForSend` must deliver stopped-service
  completions directly and move completion only into the posted handler.
  A moved-from lambda silently drops send/lookup status and can strand
  callers for the full deadline. Unit fixtures that construct
  `RouterContext` must run `Init` + `ParseCmdline` + `Finalize` so parsed
  config defaults (`ntcp2.enabled`, published flags) are present; `Init`
  alone leaves option lookups false.
- Never replace, reset or erase the last owner of an object while holding a
  mutex stored inside that same object. Destruction runs with the mutex
  locked; OpenBSD logs `pthread_mutex_destroy on mutex with waiters!`, and a
  lock guard then unlocks freed memory (TF-1006
  `TorrentsTunnel::ClaimStopCompletion`). Move the retired owner to a local
  declared outside the lock scope so it is destroyed after unlock; pin the
  pattern in a compile-free contract and exercise repeated lifecycle calls.
  Apply the same rule to callback storage (`SSU2Session::SetOnEstablished`
  and `ClearOnEstablished`) and to external storage holders
  (`AddressBook::m_Storage` is shared and snapshotted before use; `Stop`
  moves it to a retired local outside the book lock).
- The bounded Sybil report and destination negative cache keep all
  untrusted values inside fixed caps (4000 routers, 256 report entries,
  16 reasons, 160-byte reasons, 64 family/label bytes, 256 transient/128
  bad destinations). Analysis/blocking callbacks must run without the
  service mutex; `Stop()` sets a stopped gate before joining so no late
  report or hash ban is published. Negative entries never authorize
  send/route, and bad identities are canonical validated copies only.
  Reasons now retain per-reason points and pass `SanitizeSybilReason`
  (UTF-8 boundary truncation, C0/DEL/C1/LS/PS line separation, bidi/BOM
  stripping, invalid bytes replaced, no HTML interpretation).
  `SybilPersistence` is pure and bounded: strict gzip (4 MiB input,
  1024 members, 4 MiB/1 MiB report output caps), Java report parser
  (4096 entries, 64 KiB line, 16 reasons, canonical 44-char base64 hash,
  strict finite doubles, exact `&#x25;` handling), blocklist classifier
  (literal `make_address` only, no DNS, 1 MiB/1024-byte line/16384
  entries, canonical base64 hashes, 5-minute expiry grace with saturated
  deadline), deterministic sorted serializers and retention planner
  (nonpositive disables, max(age, 2*frequency), 60 s floor, 1024-delete
  cap). All serialized/cleansed temp buffers are wiped and no file I/O,
  clock, network, DNS or logging belongs in that module. Delegated
  storage adds kinds 15/16 and private classes 22/23 with fixed
  `sybil-analysis`/`results` directories created owner-only before
  sandboxing and revalidated no-follow on every write/remove/read/list;
  direct mode validates intermediate path components as real non-link
  owner/root directories with no group/world write. Installed artifact
  capabilities require a lister for report enumeration; a missing lister
  fails closed and never scans locally. Selector length is bounded to 96
  bytes in protocol v8 with legacy v6/v7 49-byte ceilings fenced; listing
  caps 4096 scanned and 1024 returned newest-first epochs.
- Address-book merge conflicts are a bounded sidecar (`merge-conflicts.txt`,
  header `#openi2pd-merge-conflicts-v1`, 200 rows/8 per name/512 KiB)
  keyed by name and validated offered hash, with host-only sanitized
  source labels (never URLs/HTML). Parsing is all-or-nothing and rejects
  malformed/duplicate rows; adopt shares the locked replace rollback and
  dismiss restores on sidecar failure.
- `BlindCache` returns owning snapshots by value, keeps secrets/auth keys
  in `SecureBytes`, performs crypto/derivation outside its mutex and
  rejects reverse/destination collisions instead of overwriting.
  `secretRequired`/empty-marker entries fail closed for derivation and
  store-hash reverse mapping; a non-empty secret requires the marker and
  the codec validates all invariants. The pure Java-format line codec is
  capped at 64 entries, 64 KiB file, 2048-byte lines, canonical I2P
  base64/keys/destinations, strict finite timestamp conversions and
  skips/counts malformed/unsupported/expired/colliding lines without
  logging contents; all temporary secret/auth buffers are cleansed and
  no file I/O belongs in `BlindCache.cpp`. Capture snapshots entries and
  `StateRevision` together under one lock and serialize outside it;
  empty required-secret markers fail serialization rather than being
  emitted unsecreted. `StateRevision` excludes date rollover so
  persistence will not churn on daily derives. NetDb owns the shared cache
  with lazy rollover/prune at helper boundaries, loads kind 17/class 24
  `router.blindcache.dat` only after storage readiness, suppresses writes
  on read/parse damage, retries dirty revisions outside the cache lock and
  never writes on Stop/destructor. Encrypted LeaseSet2 cache decryption in
  NetDb/Destination must install a fresh inner destination object and must
  not hold netDb/lease-set locks across decryption.
- POSIX namespace durability uses `i2p::fs::SyncDirectory()` only for
  directory descriptors: `EINVAL`, `ENOTSUP` and `EROFS` do not turn an
  already completed rename/link/unlink into failure, while file `fsync()`
  and every other error remain strict. Route new persistence helpers through
  this policy instead of hard-coding directory `fsync`.
- OTR asynchronous SMP frames must be merged with the requested operation
  result before any early return; validate malformed operation arguments
  before taking pending frames so a timeout abort is never dropped. Retiring
  or replacing a conversation during Start/query must not clear those queued
  abort frames; only an explicit Forget/reset retires them with the peer. In
  the IRC session, discard a bounded pending provider group when its peer is
  no longer eligible or output is temporarily full instead of disconnecting
  the whole session; malformed provider frames remain fatal.
- `mail/Mime.h` `Message` is move-only with `ClearContent` for body/attachment
  labels+bytes/protected wire and a full `Wipe` for from/subject/headers/reply
  metadata; move construction/assignment and destruction wipe both source and
  destination (and temporary attachment/header/parameter buffers) while
  `Submission`/MailContent RAII ownership remains intact. RFC 2231
  continuations must have contiguous indices from zero with homogeneous
  encoding and stay display-label-only; PGP/MIME security leaves are
  structurally decoded/cleansed without entering the exportable attachment
  list. POP3/IMAP accept zero-byte messages and selections without DELE or
  blind retry; SMTP accepts empty subject/body headers on wire (including an
  empty text part inside multipart) and never replays an uncertain send.
  Display/mailbox safety sanitizes controls, bidirectional overrides and
  U+2065 with visible replacements; prompt/mailbox predicates reject invalid
  UTF-8, controls, bidi, U+2065 and leading zero-width units, and quote
  helpers share that predicate. On Windows cancellation, wipe decrypted `Opened` bytes,
  and on OpenBSD use the libc `closefrom(3)` call rather than the worker
  helper type. Android safe HTML projection remains bounded plain text.
  Regression: `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`,
  `test-mail-workspace`.

## Do not

- Do not compile, configure, build, run CTest, sanitizers, fuzzers, Gradle,
  project scripts, validators or compiler `-fsyntax-only` locally. Prepare
  compile-free checks, including the shared agent-knowledge validator, for
  manual-only CI and use only static source inspection and read-only Git
  locally.
- Do not weaken bounds, signature/AEAD checks, `pledge`/`unveil`, sandbox
  policy, credential checks or resource limits.
- Do not add `continue-on-error`, ignore a sanitizer finding or delete a test
  to obtain a green result.
- Do not ship a new wire or persisted format without a specification,
  migration and compatibility test.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

Follow a published log record from `Log::Append` through the recent
ring, diagnostic sink, TUI and worker. Queue a filtered independent
snapshot, never an externally writable alias. Use `LogText.h` and
`TextScalar.h` for quoted fields and complete UTF-8 scalars. Exercise
escaped delimiters, truncated input, exhausted redaction budgets, a
retained producer pointer and a failing sink. Keep secrets out of the
original message even if the field is recognized.

For I2PControl HTTP requests, exercise one decimal Content-Length with
optional surrounding spaces or tabs. Cover zero, duplicates, signs,
overflow, folded fields and conflicting transfer coding separately from
JSON envelope checks. Preserve the independent header and body limits.

- Add deterministic regressions under `tests/` and register them with
  `memory` and/or `security` labels.
- Extend an existing fuzzer or add one under `tests/fuzz/` when the parser
  surface is not covered; register a one-input smoke target with the `fuzz`
  label.
- Identify the ASan+UBSan, TSan and fuzz jobs required for the changed path.
- Record expected failure behavior (reject, close channel, stop worker) in the
  test name or assertion, not only in prose.
- Distinguish static implementation from pending CI compilation/tests.

## Tracking

Use the security area (`SEC`/C) and the existing `MEM-*`, `NET-*`, `CRY-*`,
`PRIVSEP-*` or subsystem IDs. Record the exact finding, affected files,
regression, sanitizer/fuzz lane and residual risk. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Security audit matrix](references/audit-matrix.md)
- [Global policy](../../../AGENTS.md)
- [Memory-safety audit](../../../docs/security/memory-safety-2026.md)

### Destructor-reachable service teardown review

When a handler destructor calls its normal termination method, trace registry
notification as well as resource closure. `SocketsPipe` and `SOCKSHandler`
previously reached `shared_from_this()` after the final shared owner could be
gone. Keep destructor cleanup independent of shared ownership, and guard
optional owner notification and error-code socket closure. An unstarted pipe
is a useful regression because no pending callback masks the final-owner
case. This correction alone does not resolve cross-thread teardown races or
attribute historical LeakSanitizer stacks.


For deadline fault fixtures, check the finite expiry against the same
clock input used by production selection and against the disabled-deadline
sentinel. A rearm-failure test must witness which callbacks were selected
before asserting that the remaining callbacks received a failure.

- A Streaming echo is unauthenticated. Match its bounded data, ports,
  optional ratchet identity and random ID. Retire only the exact
  admission on timer expiry, and retain a BOB command on its own
  executor while a weak lookup and echo share the command deadline.

- RouterInfo copy-on-write introducer updates must release the cloned
  `SSUExt::mutex` before calling `InstallAddresses()`: reachability
  recomputation re-enters `UsesIntroducer()`/`HasIntroducers()` and locks
  the same non-recursive mutex, so returning from inside the lock
  self-deadlocks. `SSUExt` copies lock around both `mtu` and
  `introducers`; `LocalRouterInfo::m_Properties` still requires external
  serialization with `CreateBuffer()`/`WriteToStream()`.

For route-specific HTTP header substitution, verify cardinality
case-insensitively first. HTTPReq::UpdateHeader changes only the
first occurrence. Check the outer CONNECT separately from tunnel data.

The netDb LeaseSet cache is bounded by role (floodfill 1250,
non-floodfill 750) and evicts expired entries before the oldest remote
entry; local destinations live in `LeaseSetDestination`, not this map.
Keep the order index and map under `m_LeaseSetsMutex` only, and run
`ManageLeaseSets()` offline as well. Bound each NetDb worker pass to 64
messages / 20 ms while retaining the FIFO remainder; maintenance must
still run after every bounded batch.

Protected PGP/MIME content shares the 32-part tree budget with the outer
root and signature leaf; never parse a protected subtree with an
independent counter. Windows direct-leaf private reads must pin the
configured data directory even when the selector has no intermediate
directory. POSIX worker path walks reject `..` components instead of
passing them to `openat`.
- Ordinary logs must not interpolate full local paths; use
  `i2p::fs::LogPathLabel()` (validated leaf or `<path>`). Mail staging
  recovery accepts a crash-left `nlink==2` stage only when the unique other
  link is a private local leaf with the same inode in that store and then
  removes only the stage link. Sybil direct removal validates owner-only
  private directory/leaf mode, single link and fsync; Windows requires
  protected user/SYSTEM directory DACLs.

---
name: openi2pd-torrent
description: Use when changing the native openi2pd I2PSnark-compatible BitTorrent engine, torrent creation, DHT/PEX/tracker behavior, priorities, comments, local state or isolated payload storage.
---

## Maintenance & Continuous Learning

For shared datagram sessions inspect Java `dht/KRPC.java` and
`UDPTrackerClient.java` separately. Select protocols 17/18 for the first,
19/20 for outgoing tracker phases and 18 for incoming tracker replies.
Release a refused local send before any peer timeout accounting. Check
per-attempt grants when a transfer becomes private, retries or stops.

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd torrent engine

Inspect the enable and start-on-load policy before allocating a
destination. A disabled engine may contribute status metadata only.
Keep isolation and RPC authentication on the exact boolean parser.
Reserve the identity privately and publish only a running engine.
Check duplicate registration, worker refusal and restart against
`test-tunnel-config-input` and the platform storage cases. Verify
that stopping a disabled engine cannot write DHT state.

For `isolatedstorage` trace the daemon's early role scan and the
`ClientContext` parse. Both use `ReadTunnelConfigInputs`. Their snapshots
can differ if the administrator edits files during startup. The scan
cannot authorize a worker or its root. Keep the 256-file, 4 MiB and
1,024-section allowances consistent with reload, including imported
filters, and review the additional BSD and launchd template preconditions.

Opening a datagram endpoint must preserve the configured inbound tag
window. Only the ratchet consumer resolves zero to its effective default.
Avoid a temporary update followed by a stale restore on shared clients.
In piece selection, compare applied blocks across memory and scratch
storage after priority and rarity. A pending request alone does not count
as downloaded data. Retain the random tie breaker. For continuity on the
same peer check both the generation and a live request or contribution.
If all top-priority reservations fail, allow a lower-priority partial
piece to release its slot by completing. Never start a fresh low-priority
piece on that path. Recheck the epoch under the reservation lock.

In the mixed Snark fixture, bind roles across topics and stop markers
to the current stage. Wait for EOF after a stop response and require the
stationary seeder to drain its old peer list (Java seed peers or native
`detail.peers == 0`) before publishing the damaged payload. In Java-receiver
lanes remove the stopped `Snark` from its `SnarkManager` and re-add a fresh
one from the saved metainfo, keeping the manager destination for tracker
identity binding; keep the stopped receiver baseline in the aggregate
download counter and assert the fresh peer ID, piece count and stable
recheck. Clear the pinned Java bandwidth estimator between fixtures and
after each baseline without changing the 512 KB/s caps; if byte progress
stalls for ten seconds, resend outstanding requests and retry the pinned
peer request path so a transient 2.14.1 pipeline-zero response cannot
idle the connection until the streaming timeout. Once tracker discovery
has completed, when a stalled Java transfer has no connected peers,
re-add the tracker-recorded destination hash through the pinned
coordinator path with one initiator (the receiver, or the seed when the
receiver is native), throttled to ten seconds and clearing the Java
estimator, since the tracker floors announces at 15 minutes. Give the
final recheck 180 seconds within the
1,400-second application budget. Check final traffic, files and both stop
closures before recording a result. Compare `tests/check-snark-interop.cmake`
and the manual Linux job when an interop contract changes.

Legacy maggot topics share the bare BTIH confirmation path. Reject extra
fields and discard the optional digest. Preserve fallback after an unavailable
block lease when changing rarest-first ordering. Keep mixed swarm evidence
separate from native request tests.

## Activate when

Use this skill for `libi2pd_client/Torrents*`, the native torrent control
facade, DHT/PEX/tracker behavior, metainfo creation, file priorities,
comments, resume/state persistence or isolated payload storage. Use
`openi2pd-android` for the Java/AIDL/JNI SAF surface, `openi2pd-privsep` for the
worker/fd/capability contract, and `openi2pd-tui` for console presentation.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The torrent client is
I2P-only and must remain free of browser, JavaScript, Node/V8/QuickJS and
clearnet fallback paths.

## Inspect first

- Read the [Snark inventory](../../audits/interoperability/snark-compatibility.md)
  for historical proposal mappings. Keep the public compatibility page
  focused on peer behavior, limits and tested versions.

- Engine and surfaces: `Torrents.*`, `TorrentsTunnel.*`, `TorrentsControl.*`,
  `TorrentsDHT.*`, `TorrentsCreator.*`, `TorrentsComments.*`,
  `TorrentsState.*`, `TorrentsRPC.*`.
- Storage: `TorrentPayloadStorage.*`, `TorrentStorageWorker.*`,
  `privsep/TorrentStorage.*`, `daemon/Daemon.*` and the torrent tunnel config.
- Android SAF native contract: check `TorrentSafStorage*`,
  `TorrentSafCreator*`, `TorrentSafStorageService.*`, `TorrentDocumentReader.*`
  and AIDL/JNI only to confirm torrent semantics. Android owns the Java,
  AIDL/JNI and process implementation; do not edit it from this skill.
- [`../../../docs/torrent/architecture.md`](../../../docs/torrent/architecture.md)
  and the other torrent documents listed below.
- Current `SNARK-*`, `TORRENT-*` and `PARITY-*` rows in `.agents/tracking/TODO.md`.

## Reference sources

- [`../../../docs/torrent/architecture.md`](../../../docs/torrent/architecture.md)
  — layers, snapshot model, non-goals and staged process split.
- [`../../../docs/torrent/snark-compatibility.md`](../../../docs/torrent/snark-compatibility.md)
  — Java I2PSnark reference and functional/protocol matrices.
- [`../../../docs/torrent/local-state.md`](../../../docs/torrent/local-state.md)
  — versioned native state and atomic persistence.
- [`../../../docs/torrent/storage-worker.md`](../../../docs/torrent/storage-worker.md)
  — isolated payload/state operations and capability limits.
- [`../../../docs/torrent/saf-storage.md`](../../../docs/torrent/saf-storage.md)
  — Android SAF authority and recovery.
- [`../../../docs/torrent/ipc.md`](../../../docs/torrent/ipc.md) — typed TUI
  commands, response fields, queue/backpressure and engine-thread boundary.
- [`../../../docs/torrent/router-storage.md`](../../../docs/torrent/router-storage.md)
  — opt-in router persistence worker and its four fixed files.
- [`../../../docs/torrent/security.md`](../../../docs/torrent/security.md) and
  [`../../../docs/torrent/testing.md`](../../../docs/torrent/testing.md),
  [`../../../docs/torrent/console-matrix.md`](../../../docs/torrent/console-matrix.md)
  and [`../../../docs/torrent/tui.md`](../../../docs/torrent/tui.md).
- [`references/engine-checklist.md`](references/engine-checklist.md) — engine,
  storage and test map.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. engine/control ownership, service-thread snapshots and command queueing;
2. parsing, path containment, piece verification and persistence;
3. DHT/PEX/tracker and private-swarm policy;
4. SAF document/tree authority and Binder recovery;
5. existing torrent regressions and fuzz coverage.

Ask for exact file/function references and independent implementation slices.
Do not let them edit, build or run tests.

## Parallel implementation

- Split engine, storage, DHT/PEX, creator and comments into independent slices;
  do not edit `Torrents.h`, `TorrentsControl.h` or the TUI protocol
  concurrently without coordinator review.
- TUI presentation belongs to `openi2pd-tui`; Android UI, AIDL, JNI and SAF
  broker implementation belong to `openi2pd-android`; process/fd/capability
  semantics belong to `openi2pd-privsep`. The torrent owner defines the typed
  facade, engine semantics and bounds.
- Keep control-plane changes separate from payload I/O changes.
- Do not let two agents update the same compatibility-matrix row.

## Conventions

- The optional Transmission RPC accepts and writes on its own executor.
  Run the authenticated JSON request on the torrent executor. Keep the
  cross-executor reservation charged until the queued operation releases
  it, including after response timeout. Gate any reply under the same
  mutex that revokes the RPC executor on shutdown.
- Validate the complete tracker-add list before registering any URLs.
  Capacity failure after a successful insertion reports possible partial
  application. A response deadline before engine admission revokes the
  work. An already admitted request can have an unknown outcome.
- Resume verification completions borrow the tunnel and check the live
  torrent instance before applying recovered state. A subsequent disk
  cleanup rechecks that instance when admitted. This guard does not
  move all file preparation state to the service executor.

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to torrent state, bounded payload access and private-swarm behavior.

- Preserve v1 info bytes and infohash; pure v2 is unsupported and a hybrid only
  works through a valid v1 layout. Do not silently reinterpret unknown
  dictionaries.
- Validate bencode nesting/counts/lengths and metadata identity before applying
  paths, allocating pieces or announcing.
- Keep all peer/tracker/DHT transport on I2P. Never add clearnet DNS, UDP DHT,
  HTTP trackers or a browser bridge.
- Enforce no-follow containment and exact authorized roots; peer-originated
  input must never supply administrative paths.
- Run file I/O on the storage execution domain. With `isolatedstorage=true`,
  use the typed worker and fail closed; never fall back to parent writes.
- Preserve pending-write withholding: unflushed pieces must not appear in
  HAVE/bitfield/serving/promotion; a failed write invalidates the piece.
- Preserve private-swarm suppression of DHT/PEX/comments even if generic
  settings are enabled.
- Keep comments unauthenticated pseudonyms; do not claim author identity.
- Keep native control typed and bounded; no raw engine pointers or arbitrary
  filesystem paths cross IPC.

## Known issues and decisions

For MEM-4504, trace `UsesTransientTunnelKeys` through destination
selection, idle eligibility and DHT persistence. Disabled sections
contribute status metadata only. Require a live destination and a
successful engine start before RPC publication. Inspect loopback address
and port sharing, duplicate path refusal and full stop across reloads
in `ClientContext.cpp` and `test-tunnel-config-input.cpp`.

- Validate removal against the displayed list revision under
  `m_TorrentsMutex`. Acquire the original storage grants before revoking
  owners. Queue the cleanup on the disk domain before shutdown drains it.
  A late UI callback cannot decide which grant to release. Check the
  backend before touching payload data. Release successful reservations
  only after disk cleanup and permission retirement. Incomplete cleanup
  leaves the hash quarantined. Review RPC, TUI and Android together.

- Replacing a resume claim must invalidate in-flight reads. Exercise
  both the service cache and the final provider read, including stale
  failure followed by a successful read on the replacement epoch.

- Keep SAF preview behind the storage role and `Torrent::PreviewMetainfo`.
  Run the same files, names and piece geometry checks as an import, then
  stop before peer ID generation, piece allocation or info hashing. Never
  log a rejected provider path. A preview grants no import authority.

- SelectOrdered takes sort keys once per query outside the
  registry lock and rechecks membership before slicing. Only
  the ordered IDs survive. Keep its cursor separate from the
  structural list revision used by batch edits. Test expiry
  and live rate/ratio changes across three or more windows.
  Expiry returns no rows and requires the original query.

- The comment-view policy consumes one digit 0..3 with
  detail.policyRevision. Read comments.view independently of
  comments.enabled. A zero rating in a text-only snapshot is a
  mask, not a withdrawal. Show no unrated marker in that mode.
  Reopen at offset zero after changing the visible set.

- TORRENT-SESSION admission diagnostics expose a per-session
  refusal total and a separate fault window in seconds. Never
  present the total as a rolling count or identify blocked
  destinations. An older daemon omits both fields.

- Use TorrentCommentStore::Present for local control rows. Snapshot
  retains private moderation state for storage, and Visible serves
  enabled exchanges. Test all four presentation masks without
  changing peer-facing revision or exchange consent. See
  docs/torrent/local-state.md for nested v2 downgrade and test
  compatibility under both outer settings versions.

- Keep bare import on the same BTIH decoder as magnet xt values.
  Bare input has no percent decoding, trimming or URL operands.
  Test a nonzero Base32 vector against its hex form and re-add a
  paused magnet by hash to check owner, hints and pause retention.
  This import shortcut never grants permission to export a magnet.

- ProtocolBackoff keys only the Streaming remote identity in
  the incoming session. Charge complete invalid handshakes or
  malformed fixed-width BEP 3/6 messages. Exclude unknown
  extensions, incomplete reads, unknown torrents, local caps
  and mixed-piece failures. Pin the fixed first-strike expiry
  under saturation, refusal without extension, and handler
  admission before allocation in test-torrents-security.

- Trace command spellings through the parser when updating
  docs/torrent/ipc.md. Both file selection forms share TorrentFileSet,
  and temporary and durable limits share TorrentLimits. Check the
  revision source and result fields for each form. Tracker rows use
  zero-based tiers but tracker edits use one-based tiers with zero
  reserved for keeping or appending.

- TORRENT-FILES-SET stages a complete priority vector before
  one revision change, shared-piece recomputation, capacity
  check and coalesced state write. Resolve a folder anchor by
  immutable metainfo components so dir cannot also match
  directory. Managed downloads refresh only after admission.

- Tracker replacements reserve all candidate slots while preserving
  the active membership. Test capacity refusal with the old slot
  still pinned. No endpoint, primary or tier change is live before
  the disk result. A failed result releases only the candidate and
  consumes the revision. Never round-trip a display label into the
  announce list. The outer rewrite borrows the original info bytes.

- VerifyPendingPayload reports mismatch only after a successful
  digest. Count short reads, missing files and provider failures
  separately from mismatched bytes. ApplyVerification accepts the
  pending piece once under matching epoch and job generation. Retire
  only that generation on failed handoff. Preserve the final sample
  for TORRENT-DETAIL and RPC recheckProgress without deriving HAVE
  from progress. Check the capture guards in
  tests/check-torrent-completion-lifetime.cmake on callback changes.

- TransferLimits uses limits-v1 (version 1, two big-endian
  uint32 KiB/s rates, one slot byte and one peer ceiling byte).
  Missing or invalid records keep configuration, flag invalid
  reads separately. A configured finite rate caps even unlimited
  requests. Only an explicit uploadslots caps the slot choice.
  Stage the effective values until storage acknowledges them.
  Failed writes rotate the revision without changing the source
  or active limits. Temporary changes leave the last record intact.

- Trace every file-authority change through both torrent identity and
  payload path. `TorrentsTunnel::PathLease` reserves hash-based state
  across sessions before insertion. Reserve the data subtree and
  sibling names only after metainfo validation. Retain both through
  serialized cleanup and quarantine failed removals. A rejected magnet
  must never acquire deletion authority. Check both file orders for a
  final name colliding with another file's unfinished sibling.
- Compare aliases of an existing storage root by filesystem identity
  at tunnel construction. The shared canonical key is for admission
  only. Keep the configured root for every I/O call. Before truncating,
  promoting or writing through a cached descriptor, check that the
  payload still has a single name. Only an interrupted promotion to
  the exact same sibling can resume with two names. Test worker and
  direct storage independently. Deletion iterates declared leaves and
  removes only empty parent directories. Never remove an entire tree.
- Exercise interrupted publication through `InitTorrentFiles` as well
  as the promotion helper. A final name with two links is a recovery
  candidate before normal single-link reads. Only the storage owner
  may finish the exact pair. Use `RecoverPromotion` in isolated mode
  and reject unknown or failed replies without falling back to ordinary
  promotion. Verify pieces after recovery. Keep SAF and Windows outside
  the POSIX link/unlink recovery path.
- Android grants can share a tree. Under the broker I/O lock retain
  three indexes through descriptor eviction. Reopening must match the
  same root and relative name, provider authority and document ID, and
  device and inode. Check both document and inode aliases before export
  truncation, extension and deletion. Never delete an unexpected
  provider result to undo a failed create. These reservations do not
  arbitrate independent daemons, external writers, unmounted roots or
  providers that change identity across broker generations.

- Sharing requires public metainfo. Keep the snapshot and optional
  JSON RPC on the minimal `BuildTorrentMagnet` path.
  An unresolved transfer may become private, so exporting it before
  resolution can leave a stale Android share action. Check the
  unresolved-to-private transition, removed rows, public round trips
  and omission of tracker URLs, including in the RPC table format.
  Only TORRENT-MAGNET may request an extended preview. Require live
  slots and a matching tracker revision. Recheck each exact URL
  against metainfo in CanShareTracker. A redacted TrackerLabel may
  hide a passkey, so never export a label or reconstruct a URL from
  it. Test whole-selection refusal, byte caps and stale edits. Keep
  Android's endpoint comparison in sync with query-value encoding.

Audit Piece::CoversPayload and its call in Piece::ReadVerifiedBlock
separately. Require exact fragment coverage before the cache fast path
and authentication of fresh bytes before copying or warming the cache.
Keep the method boundaries in check-torrent-upload-loads.cmake aligned
with source edits. A different caller cannot witness this admission.

Piece retirement must compare the expected block epoch and mutate the
piece under one lock. Keep stale-write and stale-recheck controls in
test-torrents-scheduler and the epoch operand in the upload source guard.

- Keep the admitted file order and cumulative exclusive ends immutable
  together. Empty files may share an end offset. Use upper_bound to locate
  a single piece and walk the two partitions once for full verification
  admission or progress. Never rescan all files per piece. Check a short
  last piece and a missing document on either side of a shared boundary.
- Local rechecks stream into the digest in 16 KiB chunks. A provider call
  must not hold the piece mutex or populate the upload cache. Verify the
  pending epoch both during the read and before service publication.
  Exercise provider reentry, exceptions, short reads and cancellation in
  test-torrents-scheduler and real fragment hashing in
  test-torrents-verify-parity.
- Save the whole verified layout under one block epoch. Move the buffer
  into the disk job before calling a provider. Return it to the cache
  only after the final fragment succeeds under that same epoch. A failed
  post or partial write must retire the matching saving state. Never
  replay an uncertain handle close from a later destructor. Exercise
  exception paths and read-only handle upgrades in
  test-torrent-payload-storage.

DHT rendezvous state borrows a weak torrent owner and a verification
epoch. Advance `SwarmEpoch` on payload invalidation, resume claims or a
recheck. Never rescan pieces for an incoming `noseed` filter. Check the
encoded list before refreshing the local announcement, then check the
next outbound seed bit independently. Keep `CanPublish` on deferred
query continuations and purge both lookups and announcements when
metadata discloses a private hash. Exercise actual nonempty tables in
`test-torrents-dht-protocol` and transitions in
`test-torrents-priorities`.

BEP 47 padding comes only from the file's byte-string attr containing
p. Synthesize zeros under the original lease without network credit or
HTTP lookup. Check the mixed block's full SHA-1 even if every byte is
padding. Do not infer this authority from a filename or file length.

For BEP 19, follow one leased block across file ranges in
`PlanTorrentWebBlock` and `FinishWebPart`. Verify authority after building
the origin-form path, exact 206 intervals and the shared verified write
through `PeerConnection::SaveVerifiedPiece`. File promotion must never
change the remote path. Keep web consent ephemeral and instance-bound.
For a source change, test an old completion after returning to the
same slot. Both the exact reader and the block job must still match.
Bind an asynchronous hash failure to the original source retry clock,
never the later selection. The web page exports only one-based slots,
HTTP authorities and waits under the policy revision. Check the first
and last page, a private torrent, a non-string in url-list, and the
absence of implicit failover after HTTP errors.
For a cross-file request, pass the same absolute deadline to every
reader and reject late delivery before advancing the lease. Verify
`TransferOrder::Next` with a full peer table and one block of credit.
The optional web row has the one-past-end index and participates only
in download turns. Never use that index to dereference a peer.

For direct Streaming imports, inspect `TorrentsHttp.h` and
`TorrentsTunnel::PreviewMetadata`. The timer spans resolution, send
and receipt. Check issuer identity again before publishing the preview,
and rotate the job on cancellation, expiry and confirmation. A successful
preview alone must never insert a torrent or schedule persistence.

Check idle demand at both periodic build and pre-expiry recreation.
A second service reference must restore the full target under the same
lock as a demand change. Exercise the peerless seed, DHT exclusion,
sharing and resume with no paths in `test-torrents-admission`. Never
stop the destination executor to suspend a torrent pool.
A pathless suspended pool remains in the waking state after switching
the idle policy off. Keep that negative control on a separate owner
from tracker construction fault injection. Witness tracker membership,
peer ID and wake readiness before expecting an allocation checkpoint.

Trace sequential ordering through shared-file priority, peer availability,
the 32-piece window and the endgame fallback. Exercise the local v3
settings downgrade through history clear, disable and sequence off.
Admission time belongs to full metadata under the volatile session
default. Do not backfill v1/v2 dates or infer completion on recheck.
Only a payload download followed by whole-swarm verified completion
may set that hour. Witness pending writes, invalidate and repair,
and clear while already seeding. Never replay a session total into
the persisted counter.

- Select each control window from the owner collection before copying
  any detail rows. Keep list, file, peer and tracker revisions separate.
  Exercise 201 transfers and 1001 files in `test-torrents-admission`
  with pending persistence, so the edit reaches the final file and a
  stale retry cannot mutate its priority.

- For live `TORRENT-LIMITS` edits, preserve credit at the prior rate
  before shrinking the bucket. Exercise the unlimited transition with
  demand already pending. Track the service generation separately from
  each timer wait identity so a queued success cannot rearm a second
  chain. See `test-torrents-scheduler` for credit and rate transitions.
  For grant fairness include two swarms and one slot. Alternate the
  reciprocal preference on cursor wrap, since alternating every fixed
  interval can give one swarm the same preference on every turn.

- Compare upload admission with the cold reader's whole-piece requirement.
  An available block in an incomplete piece cannot authorize a disk read
  whose failure invalidates the piece. Capture the complete piece epoch
  again when dequeuing, before reserving disk work.

- A pending DHT query is a named record keyed by transaction ID. Clang 17
  with libstdc++ 13 rejected the former tuple-valued insertion in the
  standard library's piecewise construction path. Keep insert-only
  admission before send and detach a completed record before continuing a
  lookup that can rehash the table. Validate changes with the distribution
  compiler lane and the existing DHT protocol regression.

Tracker admission includes its deadline allocation/registration and later
HTTP parameter, callable and stream-dispatch construction. Guard each
transaction with the registry's exact non-reused authority, release on
exception without invoking completion, and test incumbent preservation,
timer reclamation and stale timeout after key reuse.


The peer completion factory is not the end of dial admission: the caller
still allocates an Address and dispatches service work. Keep rollback across
that synchronous boundary with exact generation, dial ID and live torrent
instance checks. Do not run a completion during unwinding; asynchronous
acceptance and physical completion retain separate deadline ownership.


Peer dial admission includes allocating the completion callable. Keep exact
reservation rollback armed through std::function construction under the
admission gate; retain the attempt timestamp and consumed ID on failure.
A typed null completion and an allocation exception are separate paths.


- Review enclosing membership after fixing parallel tracker indexes. Reserve
  rollback bookkeeping before acquiring references, retain old membership until
  replacement allocation completes, and keep release allocation-free. Torrent
  hash/ID admission needs its own unwind owner; local map rollback does not
  prove scheduled storage, admin-state or DHT effects were undone.

- Transaction preparation bindings and later quota/eviction iterators need
  distinct role names. MSVC C4456 exposed an admission binding shadowed by
  the quota loop after RT-112; keep source-order guards synchronized when
  renaming, and preserve the same rollback/eviction regression coverage.

- Tracker parallel registries and DHT FIFO/token/per-node indexes must admit
  transactionally. Roll back failed preparation before any incumbent eviction;
  test full-capacity and same/new-origin failures so quota loss cannot hide
  behind a correct total size. Reused slots must preserve equal registry sizes.
  RPC tracker batches stage both bounded registry tables under one lock
  and publish only after every URL is admitted. Exercise a batch one
  slot over capacity and verify that a singleton can still use that slot.

- Outgoing CANCEL uses the exact request tuple and existing wire writer.
  Fast cancellation retains bounded authority until Piece/Reject, preventing
  an old terminal response from retiring a reused tuple. Release local leases
  once, require exact Reject lengths, and keep Fast choke distinct from
  legacy implicit rejection. For endgame, count one reservation per
  live ledger entry. Every release path drops one holder. A successful
  copy consumes all holders and retires siblings before sending CANCEL.
  Check stale epochs inside the copy mutex. Exercise the eight-piece,
  four-holder bounds and failing cancellation in `test-torrents-requests`.
  Piece::AcquireBlockRequest captures the epoch under its selection mutex;
  Torrent/PeerConnection propagate that lease through ledger insertion and
  batch staging; failure before wire submission must release every new lease.

- DHT timers borrow their owner through revocable generation admission and
  per-wait identity. Review every arm, Stop/restart and final destruction,
  including already-successful completions. Receiver reset and persistence
  waits occur after owner admission is revoked and unlocked. Disk work keeps
  its independent copied state/data/save authority; timer retirement does
  not imply cancellation or rollback of an admitted storage operation.


- Metadata RPC budgets begin after serialized client admission. Pass the
  outer deadline through cleanup as well as chunks; final commit failure
  can leave publication uncertain. A closed channel revokes client authority
  but does not prove rollback or child reaping. Preserve those separate
  limitations in operation contracts and timeout regression descriptions.

- DHT weak run state rejects observed stale generations but does not retain
  the owner between a stopping check and member access. Review all six
  timer callbacks together with rearming, Stop and destructor interleavings;
  service-thread shutdown sequencing is separate from structural admission.
  Do not document that state check as proof that torn-down entry is absent.

- Startup is also a storage transaction: opening the authorized directory
  precedes allocating path conversion, child adoption and configuration.
  Scope the root descriptor immediately and revoke partial child/channel
  authority on unwind. Both supervisor and direct-spawn transports borrow
  the local capability; reject an already running worker before installing
  the retirement guard. Ordinary passing lifecycle tests do not exercise
  allocator failure in this interval.

- Metadata handle admission precedes result allocation; replacement begins
  a remote temporary-file transaction before later throwing operations.
  Exception retirement must cover the full interval between exchanges,
  not only Exchange itself. Under the client mutex, close the channel and
  revoke readiness before bounded child cleanup; never serialize Release
  or Abort while unwinding. Preserve the original exception and the rule
  that lost commit replies do not imply rollback. Allocator fault injection
  remains separate from the source contract and ordinary worker tests.

- Outbound peer dials need a run admission distinct from inbound acceptor
  registration: a shared destination can already accept streams and have
  no tunnel inbound generation. Capture weak ownership plus the dial-run
  generation, validate its reservation/torrent, and hold admission through
  handler publication and Connect. Stop revokes the same gate. Dial IDs
  never reset or wrap into an older completion's reservation.

- Tracker infoHash/slot keys can be reused before old successful callbacks
  drain. Each registry admission carries nonzero monotonic authority through
  dial, write, read and deadline completion. Compare it before mutation or
  release, and discard stale successful bodies before stats/peer parsing.
  ReleaseAll/ReleaseTorrent must not reset authority; exhaustion fails closed.
  This is service-thread correlation authority, not general owner lifetime.

- BEP 15 error payloads are opaque remote data, not safe log strings.
  Match the stored transaction port before logging an outcome, retain
  the weak announce owner once, and keep only the existing bounded tracker
  report. RPC method/KRPC query names also remain arbitrary until matched
  against the closed dispatch vocabulary.

- BITFIELD is an authoritative replacement even when its size is unchanged;
  clear prior bits before decoding. HAVE_NONE reconciles interest at once,
  preserving outstanding-response authority. Rate sampling uses milliseconds
  while idle decay uses seconds; compare chrono durations in regressions.
  The upstream 2.5-second direct sample does not replace 30-second idle decay.

- Reconcile peer interest independently of scheduling and keep-alive
  traffic. Active requests retain interest until retirement; stop/removal
  overrides that authority. HAVE, BITFIELD, selection and periodic paths
  must agree, including pieces completed on another connection.

- Initial discovery belongs to the service-owned durability transaction.
  Wait for the current instance, loaded pause policy, latest successful
  state write, prepared files and completed resume verification. Magnets
  release only after their current immutable record is durable. Gate
  periodic/explicit paths too, consume initial authority before callbacks,
  and recheck private/removal state before DHT after tracker dispatch.

- Streaming may copy an acceptor before deregistration. Torrent inbound
  callbacks therefore borrow the tunnel weakly and retain a distinct
  registration generation. Stop closes registration synchronously and
  revokes admission under the same gate used for handler publication;
  waiting for service-thread m_Stopping alone leaves a registration gap.
  Exercise copied callbacks after stop/restart and owner release, plus
  concurrent revocation, in test-torrents-security without live listeners.
  Its accept-generation fixture must still establish the base
  `I2PService::Start()` admission state (qualified to avoid launching the
  tunnel disk workers): clearing only `m_InboundAcceptStopped` and
  `m_Stopping` leaves `I2PService::AddHandler()` refusing every live
  handler, so `CountPeerHandlers()` remains zero.

- Datagram tracker swarm counts arrive as uint32_t. Preserve that entire
  range through the int64_t HandleDatagramTrackerResponse boundary before
  ClampTrackerCount saturates statistics to 0..INT_MAX. Narrowing to int at
  the call boundary can turn a large valid wire count into zero. Keep HTTP/
  datagram parity cases at INT_MAX+1 and UINT32_MAX plus negative callers.

- Compact tracker peers carry 32-byte I2P destination hashes, while torrent
  info hashes are 20 bytes. Scheduling fixtures must use IdentHash for valid
  peers; preserve explicit wrong-width rejection, unchanged counters and
  subsequent valid recovery. A size derived from infoHash cannot establish
  a valid compact-peer record even when every byte is zero.

- Tracker scheduling tests must distinguish a valid out-of-range integer
  from a wrong bencode type. The former is clamped; the latter preserves
  previous tracker state and enters the failure ladder. Audit sibling tests
  when strengthening a shared parser contract.
- HTTP compact peer strings and datagram tracker ranges require a multiple
  of the 32-byte destination hash width before updating peers or statistics.
  Bound the public datagram consumer as well as its wire caller; retain
  empty replies, peer caps and zero-hash filtering. Cover truncated tails
  after complete hashes and prior-state preservation in both transports.

- Peer IDs require successful RAND_bytes generation; repeated RNG seeds or
  clock fallback destroy per-torrent unlinkability. Failure clears the ID,
  leaves the torrent stopped, and is sticky through error resets/resume.
  HasPeerID guards HTTP/BEP 15, peer handshakes and DHT publication; magnet
  insertion and IsValid also reject failure. Recreate after provider recovery.
  The private per-object source seam tests partial/unsupported generation
  without replacing the global provider or changing unrelated randomness.
  TorrentError appends the failure value without renumbering earlier errors;
  RPC still maps any local error to its existing code 3 and typed control
  snapshots carry the error text, not the internal enum.

- BEP 10 handshake fields stored as `string_view` must outlive
  `CreateDictionary`: keep encoded integers (`p`, `upload_only`,
  `metadata_size`) and connection metadata in local strings until
  serialization finishes. Temporary `CreateInteger()` operands leave
  dangling views that debug/sanitizer runs expose as stack-use-after-scope;
  `test-torrents-security` covers the metadata ceiling split.

- Bencode callbacks return zero to request generic skipping, not to reject
  a known field. Metainfo handlers must also set the malformed error when
  a recognized field has the wrong type; otherwise a string file length
  can become a valid-looking zero-byte file. Track field presence separately
  from successful extraction for length/files exclusion. Cover valid integer
  zero-byte files and ignored unknown fields alongside negative cases.
  The existing 2048-byte tracker URL cap also applies to the primary
  announce field; this is a local resource policy, not a BEP wire limit.
  Apply the same distinction to BEP 10's `m` dictionary, integer extension
  IDs/metadata_size/reqq and byte-string v, and to typed tracker response
  fields. Record malformation before fallback and commit scratch state only
  after the complete document validates. Rejected handshakes do not consume
  the write-once slot; rejected tracker types retain prior peers/stats and
  advance the failure ladder. Unknown fields, zero extension IDs and unusable
  opaque tracker IDs keep their existing tolerant behavior.

- Metadata-only RPC fixtures can still enqueue disk-domain work through
  AddTorrent. Run or drain that executor as well as the destination service;
  a member executor with an owner-retaining task can prevent destruction.
  Keep both domains available through tunnel Stop and final persistence,
  join disk work before stopping the destination service, and distinguish
  these fixture leaks from ratchet-session ownership reports.

- After a bencode dictionary key is consumed, failure to parse its value
  must return failure immediately. Breaking into delimiter handling can
  mistake an e in value position for the dictionary terminator. Cover
  partially populated dictionaries, nested/list fallback and otherwise
  valid metainfo with dangling ignored keys; failed extraction is empty/0.

- DHT Start creates fresh callback/persistence authority; never clear a
  retired generation's stopping flag. All six timer callbacks lock their
  generation before entering the service. Lifecycle mutations remain on the
  owner executor or a quiescent service; a weak state is not permission to
  destroy routing fields concurrently with a handler.
- A periodic DHT save rechecks revocation after taking its generation's
  persistence mutex. Stop revokes first and takes that barrier before its
  final snapshot, preventing an admitted old writer from winning afterward.
  Normal tunnel shutdown also drains the disk executor before restart; keep
  that separate from direct DHT restart and final-writer ordering. The DHT
  protocol regression drives old and new queued saves through real delegates
  without network or filesystem access. Failed submission releases its
  single-flight claim, and old callbacks release only their own claim.
- A DHT node ID is usable only after successful provider randomness and
  routing-table construction. The tunnel discards an uninitialized DHT,
  leaving its capability and ports absent; Start must reject that state
  before persisted-state loading, receiver publication or timer scheduling.
  A saved self record must not silently bypass an RNG initialization failure.
  Preserve the existing identity format and never substitute fixed entropy.
  Provider-failure injection and no-advertisement validation remain CI work.
- `UploadSlotPolicy` nominates eight interested peers and rotates on the first
  maintenance/interest event after 30 seconds. It preserves incumbents while
  filling vacancies, keys fairness by peer identity and resets on stop.
  Apply chokes before grants. Choke revokes disk publication and sends Fast
  rejections once while retaining load reservations until callbacks retire.
  `RunTransfers` grants the tunnel-wide slots across those nominations.
  Review optimistic rotation separately from recent-rate ranking. A
  payload budget is charged before block request or disk admission.
  Preserve the service-thread retry of waiting peers, including downloads
  that can recover a filesystem error. Never hold a piece reservation
  across a wait for credit or charge CANCEL and Fast rejections.
  Include snapshot, policy and choke-preparation allocations in failure
  boundaries: an exception must revoke former grants before propagation.
  Fallback teardown walks the registry without allocating a new snapshot.
- Cold upload reads use `UploadLoadLedger` tickets before disk publication.
  Queued requests, loads and sends share peer capacity; canceled/removed
  tickets retain process-wide count/byte reservations until their last
  callback releases them. The budget state is shared with tickets, so its
  mutex outlives queued work. BEP 6 cancellation still sends a rejection;
  legacy requests while choked are ignored and Fast requests rejected because
  no upload Allowed Fast set is advertised. Slot choice uses the policy above.
  Cached-send state uses ScopeExit across allocation and stream submission;
  an exception must not leave a piece permanently marked as sending.
- `Piece::ReadVerifiedBlock` validates complete fragment coverage and hashes
  private scratch before replacing the cache under its mutex and epoch
  checks. Partial/canceled reads must never leave trusted shared bytes. Warm
  the existing cache only after full success to avoid a full-piece reread for
  every wire block when CachePieceCredit permits retention. Exercise
  exhaustion separately from upload scratch. A verified block still
  serves when cache admission fails. DownloadPieceCredit reserves full
  geometry on the first request, follows detached bytes across writes
  and survives cancellation until actual retirement. Invalidate partial
  block maps with their bytes on inactivity or pause. Never hash an
  incomplete buffer allocated for overwrite.
- Distinguish restored running intent from network permission.
  startup-v1 is four bytes (version, pause, big-endian minutes).
  Missing keeps immediate recovery. Invalid holds pending owners.
  Carry the recovery origin through asynchronous admin reads and
  check magnets too. The transfer tick admits four at most after
  expiry. Pause must cancel release and stop must never announce
  an owner that was still held. Save intent before shutdown.
- Connection admission uses the effective PeerLimit, including
  pending dials in both directions. Check HTTP and datagram tracker
  numwant plus candidate drain against the same available slots.
  Preserve existing peers on reduction. A zero ceiling in a legacy
  SetLimits command preserves policy, while edits need limitsRevision.
  Keep the revision check independent of persistence. Both
  TORRENT-LIMITS-SET and TORRENT-LIMITS-SAVE use limitsRevision,
  but only SAVE may enqueue disk work. Exercise both via the shared
  TorrentLimits parser used by JNI and the terminal. The session
  page contains no torrent rows. Sum BEP 9 counts and effective
  min/max over the registry before selecting rows, including paused
  torrents. Zero/zero means empty and must hide the range.
- For BEP 9, trace ReplyMetadata separately from payload uploads.
  Count connection attempts before bandwidth admission, cap rejection
  frames, and debit only the actual dictionary slice from the shared
  bucket. Test a short tail and verify both tracker left and payload
  totals remain unchanged. Submission is not remote delivery.
- Trace capacity checks after persisted selection, re-selection,
  explicit resume and magnet conversion. Include all shared piece
  fragments, skip unrelated files and avoid treating POSIX sparse
  length as allocated storage. The worker reports whole MiB and SAF
  quota is unknown. A successful estimate never replaces handling
  actual allocation, write and sync failures.
- For pieces above 8 MiB, trace the scratch claim from first lease
  through the serialized disk queue. One slot per tunnel, 4 MiB of
  process-wide queued bytes, weak per-claim authority and exact written
  byte counts protect reuse. Require the complete digest before copying
  and again before publication. SAF, Windows and unsupported filesystems
  keep the bounded memory path. A worker refusal never authorizes an
  alternate filesystem. Treat disk hash mismatch separately from IO
  failure. Exercise an abandoned queued write and another claimant.
- Local verification uses weak tunnel ownership at every queued disk/service
  boundary. Compute selected completion on the service thread after disk
  persistence, never by reading mutable priorities on the disk worker. A
  canceled chain releases its atomic active-verification flag and leaves
  cursor/pending state available for a later explicitly admitted pass.
- Peer admission retires an idle registry entry before queuing `Close()`.
  Deferred teardown alone does not free capacity and lets bursts exceed the
  peer cap. Removal compares the current shared owner so an old close cannot
  erase a replacement with the same authenticated identity. The existing
  verify-parity regression exercises retirement without a running service.
- Completion snapshots file selection on the service thread and rechecks
  selection, verified pieces and exact torrent-instance membership before
  publishing. A same-hash replacement is a different authority. These checks
  do not cancel a filesystem operation already in progress; queued handlers
  must also avoid retaining the tunnel through its own stopped executors.

- Shared BEP 9 assembly remembers one competing metadata size. After
  progress stalls for a request interval, reserve a bounded opportunity
  for that offer even if the original-size peer renews first. Expire the
  preference if its advertiser disappears. This prevents timer ordering
  from pinning an unresponsive size; it does not authenticate a size
  before final info-hash verification. Keep live wire exchange pending.

- BEP 9 assembly is per torrent (`MetadataDownload`), not per connection.
  Keep the 8 MiB info-byte cap, 16 KiB blocks, one 30-second numeric-owner
  lease per peer, exact response lengths and matching negotiated total size.
  Only a complete SHA-1 match releases bytes for publication; a matching hash
  still requires one whole info dictionary. Disconnect releases that owner's
  lease; stop clears assembly on the service thread. `MarkRemoved()` may run
  on a control thread, so it must not mutate metadata assembly there: queued
  service-thread Stop performs that cleanup. Size disagreements use a bounded
  alternate preference after progress stalls. Hash failures clear
  state and delay another attempt by 30..300 seconds to bound reset abuse.
  The existing engine-interop target prepares multi-owner, exact-size,
  expiry/release, disagreement, hash recovery and stop regressions; peer-wire
  and sanitizer execution remain pending manual CI. Upstream `9b3e9b3` is
  adapted behavior, not an imported shared-buffer implementation.

- RPC `torrent-get` comment/creator fields use `GetMetaComment()` and
  `GetCreatedBy()` from metainfo, not peer comment/rating storage. Copy
  these views into owning JSON values on the torrent service thread.
  Keep missing metainfo fields empty, and exercise escaping and absence
  through the existing loopback RPC security regression.
- RPC `torrent-get` also reports real `isPrivate`, optional `dateCreated`
  and `peersFrom` connection origins; omit unsupported telemetry
  (`isStalled`, labels, queues, seed-ratio fields) instead of inventing
  defaults and keep omitted fields `null` in table format. `torrent-get`
  `files[].name` is derived lexically from validated metainfo layout with
  generic separators and never probes the mutable filesystem path;
  `trackerStats` omits unmodeled scrape/start/timeout fields and reports
  `announceState` only as observable 0/1 and `nextAnnounceTime` as 0 when
  overdue/unscheduled. `session-get` reports UTF-8 paths, the
  unknown-capacity `-1` sentinel, engine/tunnel peer bounds and
  `TORRENT_PORT`. `torrent-set` validates in the fixed order `trackerAdd`
  URL syntax, `ids` scope, unsupported fields, then one atomic
  common-tracker update; reject unsupported keys with fixed errors instead
  of ignoring them, and keep file priorities on the native administrative
  load gate. `tests/test-torrents-rpc.cpp` pins this
  contract and must stay in `I2PD_TORRENT_TESTS` with security/memory labels.
  Imported bencode byte strings may be invalid display text: share
  `IsValidTorrentMetaText` with editing validation and omit invalid RPC
  text without modifying the original metainfo or infohash. Metainfo
  names and components are UTF-8 bytes: convert them explicitly to a
  native path on Windows (`TorrentPathFromUtf8`/UTF-16) and render
  components with `u8string`, never implicit narrow `std::filesystem::path`
  conversion or `.string()` (host ANSI code page). Creation, parsing,
  tunnel root paths, control-file import paths, the creator and RPC generic
  names must agree on this conversion and reject failed conversion instead
  of substituting bytes.

- The per-torrent DHT peer cache keeps at most
  `MAX_DHT_PEERS_PER_TORRENT` evictable remote entries plus one protected
  local/rendezvous slot. A full cache admits a remote peer by evicting an
  expired entry first, then the oldest timestamp, with a deterministic hash
  tie-break; remote announcements cannot refresh or replace the local slot.
  Keep `TestPeerCacheEviction` aligned when changing admission.

- `TorrentsRPCServer` callbacks own an internal state instead of borrowing
  the facade. Sessions weakly reference it, admission is capped at 16, and
  read/write operations carry 30-second cancellable deadlines. Stop closes
  admission before joining the service, then closes sockets and drains
  canceled completions before restart; stopping an io_context alone does not
  drain its handlers. Keep lifecycle methods on the control thread. Routes
  replace tunnel and authentication together under one mutex; HTTP dispatch
  must copy both in one snapshot, never in separate lookups. The existing
  `test-torrents-security` target prepares cap, teardown, destructor and
  restart regressions; execution remains pending manual CI. Synchronous
  bounded engine-service waits can still delay timer delivery and shutdown.
- `TorrentsTunnel` inherits `I2PService`; passing a null destination creates
  a local destination through the service base. `TorrentsDHT::BuildStateSnapshot`
  therefore writes the self `NodeInfo` first, then routing-table peers. A
  persistence regression must check both records and malformed-load retention,
  not compare the saved bytes only to the peer fixture.
- Tracker `peers` parsing is transactional: parse into a scratch set and
  commit only after the complete bencode document validates and the response
  carried no failure. A truncated document keeps the last known good list.

- A tracker response that carries both `failure reason` and `interval` keeps
  the failure retry ladder: schedule the next request only in the success tail
  of `ParseTrackerResponse`, whatever the field order.
- Read `CreateBitfield()`'s Boost tribool with `indeterminate()` plus an
  explicit `static_cast<bool>`; `!=`/`!` yield another tribool and hide an
  indeterminate state.

- Asio/Beast completion callbacks must keep the required parameter types and
  lifetime captures, but omit names for values their body does not consume.
  Preserve a transferred-byte count when it is forwarded to another handler;
  removing that name can turn a warning cleanup into an undeclared identifier.

- `TorrentFile` now owns `m_Mutex`: `Save`/`Load`, `Open`/`Close`,
  `Complete`, path/root updates and payload-authority replacement all
  serialize. Keep the locked `OpenLocked`/`CloseLocked` helpers private and
  never call the public wrappers from an already locked path.
  `m_LastAccessTime` is atomic for the inactivity sweeper. The lock is held
  across bounded storage-worker IPC (5 s send + 5 s receive per frame) plus
  the 30 s metadata read/transaction deadline, so service-thread callers such
  as `Complete()`, the control snapshot and the RPC file list can wait behind
  a stuck worker; that is bounded and cycle-free but is a known residual, not
  a guarantee.
- `InitTorrentFiles` is split into a disk-domain observation plan and a
  service-domain commit. `BuildTorrentInitPlan` must not mutate `Torrent`,
  `TorrentFile` or `Piece` state (POSIX two-link promotion is the only
  storage mutation and remains storage-owned); it returns paths, presence,
  part flags, payload/scratch/resume observations, temporary scratch creation
  and error/generation markers. `CommitTorrentInitPlan` runs on the service
  thread, validates transfer generation, exact live instance/hash and stopping
  state, installs delegated resume persistence before file capabilities,
  applies all file paths/parts/payloads together, adopts scratch on the
  service thread, releases unused scratch worker handles on the disk queue,
  and sets the capacity gate once on every success/stale/malformed/error path.
  Local verification starts only from committed observations and hashed
  results; never claim files from a resume bitfield alone. `PieceScratch`
  destructors perform no IPC; `ReleaseWorkerHandle` releases delegated handles
  on the disk queue.
- `TorrentPayloadStorage` is a header-only interface implemented by
  `Torrents.cpp`; do not look for a separate implementation unit.
- Original info bytes, consent for `ut_comment`, private-swarm suppression and
  stopped/removed persistence guards are load-bearing. Pending writes are
  withheld from HAVE/bitfield/serving/promotion.
- SAF cancellation must not close another thread's descriptor; the worker owns
  the `AssetFileDescriptor`. Broker/process recovery stays generation-fenced.
- Isolated payload/router persistence is opt-in and not global separation.
  `SNARK-011`/`SNARK-012` remain `Implemented / static` or open as marked in
  `.agents/tracking/TODO.md`; live tracker/DHT/peer and device tests remain pending.
- DHT heard-from state is keyed by `NodeID`, while a pending query stores the
  destination peer `IdentHash`. A ping timeout must resolve the peer through
  `RoutingTable::FindNodeByPeer` before checking `m_HeardFrom`; the comparator
  is not transparent and peer hashes are not node IDs.
- Administrative `TorrentsTunnel` start/stop/reannounce methods post closures
  that capture `weak_from_this().lock()`, not raw `this`. Disk-worker file
  preparation still mutates session objects outside the service thread and
  remains tracked by CONC-005.
- `Piece::BlockReceived` reports whether the block was newly applied. Only an
  applied block may trigger completion, `VerifyHash`, disk persistence, HAVE
  publication or download accounting; duplicate/unsolicited blocks must not
  force a re-hash or `InvalidatePiece`. Keep the return value meaningful when
  adding callers.
- BEP 3 `cancel` (message id 8) removes a request only while it is still in
  `m_IncomingRequestsQueue`; an in-flight `SendPieceMsg` copy is not
  interrupted. The BEP 6 reject reply is gated on `m_IsFast` — a deliberate
  divergence from upstream, which answers unconditionally.
- `Torrent::m_Error` is atomic because `InitTorrentFiles` publishes
  `eTorrentErrorFilesystem` from the disk worker. Do not turn it into a plain
  field or report filesystem failures through a service-thread-only path. Every
  announce path (initial, periodic, start, reannounce) skips a torrent with a
  non-zero error; a later verified piece write clears a filesystem error. The
  add-time disk job and its announce continuation capture
  `weak_from_this().lock()`, never raw `this`.
- `DATAGRAM_TRACKER_DEFAULT_PORT` (6969) is applied when sending/connecting,
  never written back into `m_Trackers`; `IsTorrentTracker` compares the exact
  `URL::to_string()` identity of the stored announce URL.
- Java 2.14.0 persists unresolved magnet state in
  `SnarkManager.saveMagnetStatus()` and owns eight-uploader admission plus
  global/torrent/peer bandwidth queues (`PeerCoordinator`/
  `BandwidthManager`). Native unresolved magnets now use a separate bounded
  v1 `.magnet` record; peer-rate reporting still is not rate enforcement.
  Recovery scans pause authority before resolved metainfo and refuses
  automatic resolved recovery when that policy scan is incomplete. Retire
  fallback only after disk-domain success for both metainfo and settings,
  scoped to the same torrent instance. Never infer durability from a read.
  Keep advanced peer policy and dynamic recovery evidence open (`SNARK-012`);
  do not claim them from tracker `left`/`completed` parity alone.
- `PeerConnection::TorrentComplete()` owns end-of-torrent peer state: close
  seeds, reset stats, release outgoing requests and send *not interested*.
  `GetNextBlockToRequest` keeps interest while the peer still advertises
  wanted pieces, so a single in-flight block elsewhere does not clear it.
- `StopTorrent` closes every `TorrentFile` on the disk worker before
  `SaveTorrentResumeFile`; paused torrents must not hold payload/SAF handles
  until the inactivity sweep.
- Preserve the fork's requested-block admission checks for late torrent data:
  a block must match an active request epoch, aligned offset and exact expected
  length. Do not import upstream behavior that accepts unsolicited late
  blocks. Likewise, local verification remains piece-bounded and DHT
  transaction IDs use `RAND_bytes`, not a weaker convenience RNG.

- Keep DHT `announce_peer.seed`, the local rendezvous slot and tracker
  completion on `Torrent::IsSwarmSeed()`. Exercise both the encoded
  argument and a refreshed slot with `test-torrents-priorities`.
  `get_peers.noseed` filters wanted sources by local selection and must
  not become a whole-payload availability claim.

- Tracker announces separate local selection from swarm accounting: `left` and
  `event=completed` come from `Torrent::GetAnnounceProgress ()` (whole torrent,
  completed only after full verification), while `IsComplete`/status/promotion
  stay selection-based. `MIN_TRACKER_ANNOUNCE_INTERVAL` (900 s) floors
  tracker-advertised intervals; `MAX_TRACKER_FAILURE_BACKOFF` (1800 s) caps the
  internal retry ladder, which is independent of the advertised interval.
  `TrackerStats` carries a ninth private field for the failure ladder.

- A stalled outbound block is released by `PEER_REQUEST_TIMEOUT` (60 s) before
  the 95 s blanket keep-alive release; the release carries the request's piece
  epoch so a recheck/reset block cannot be resurrected. Transfer counters charge
  the real block length (the final block is short), and idle peer rates decay
  (half after 30 s, zero after 60 s). Outbound request filling uses the pure
  `PeerRequestPipeline` AIMD controller (`TorrentsPeerPipeline.h`): target
  starts at zero, bootstraps one request on the first eligible opportunity,
  slow-starts up to the negotiated 8..24 ceiling, uses Java 70%/90%/130%
  threshold rules when a tightest layered download limit is active (zero limit
  slow-starts), and deterministically backs off to floor zero on throttle,
  expiry, explicit cancellation, endgame sibling retirement and Fast reject.
  Applied blocks advance the target after updating the decayed peer rate;
  duplicates, stale epochs and unmatched completions release their slot
  without refill/advance. Choke resets the target, handshake ceiling changes
  reset maximum/target, and terminate resets everything. Preserve native 60 s
  expiry, epoch/tuple leases, Fast tombstones, endgame 8/4 and BEP 3 CANCEL.
  Documented Java divergences: 5..12/12 default vs native 8..24/8, ~7 min
  retransmit vs native 60 s retirement, per-peer rate vs torrent-wide rate and
  deterministic vs random throttle decrement.
- Per-file progress uses complete+verified+not-saving, matching promotion and
  HAVE/serving withholding. A failed payload write sets the atomic
  `eTorrentErrorFilesystem` from the disk worker; only a later verified write
  clears it. Corrupt-peer charging is bounded and best-effort (last applied
  contributor, 64-entry in-memory table, three strikes, no persisted ban).
- Tracker dispatch preserves the failure ladder; HTTP announces are
  single-flight per `(torrent, slot)` (cap 16) and registry slots are
  reference-counted/reused without renumbering. HTTP tracker phases use a
  45 s connect/header timeout, 60 s body inactivity reset by received chunks,
  and 5 s for a fast stopped connect; the same admission re-arms remaining
  phase budget instead of treating an intermediate wakeup as failure. BEP 15
  stays outside the HTTP registry and follows Java's retransmission ladder:
  15 s base doubled per consecutive failure to 120 s, at most three resends,
  60 s overall/45 s connect reserve and 5 s fast budget; resends reuse the
  exact transaction ID and bytes, stale/orphan replies and expired requests
  retire, connect timeout/error clears the connection ID and increments
  failures, announce timeout keeps a still-valid connection ID, and a
  successful connect response resets failure count. `[torrents]`
  `trackerpolicy` defaults to `flat` (announce-all, matching Java 2.14.1);
  opt-in `ordered` is a BEP 12 extension that shuffles tiers
  deterministically, dispatches only the active tier, suppresses lower
  tiers while a tier is healthy/unexhausted, advances monotonically after
  tier exhaustion, and resets on edit/remove/stop/metadata/start/catalog
  changes. Private torrents stay primary-only. `opentrackers` defaults
  false; true adds configured/common trackers only for metadata-validated
  public torrents with explicit trackers (never unresolved magnets or
  private torrents) and forms the final ordered fallback tier. Give each
  pending HTTP or datagram operation its own slot reference before
  publication. Test membership edits and catalog reset with a pending
  request, then duplicate admission, cancellation and timeout. Retire
  removed tracker IDs, peer lists and backoff before slot reuse. The BEP
  15 transaction map caps at MAX_NUM_TRACKERS and distinguishes connect
  from announce even after an owner expires. Check local port and action
  before retirement. Select datagram framing per send and keep raw tracker
  errors out of diagnostics and snapshots.
- Initial tracker announce jitter scales with the live torrent count in
  50-torrent batches (`TrackerInitialRequestVariance`, 31 s range per batch)
  rather than spreading every swarm uniformly over one 31 s window. A
  tracker's `lastUpdateTime` starts at 0 so never-announced stats are not
  reported as a current success; RPC `lastAnnounceResult` stays empty and
  `lastAnnounceSucceeded=false` until a real response. A full incoming upload
  queue sends the Fast reject and revokes the unchoked slot through
  `SetUploadAllowed(false)` (CHOKE plus queued/in-flight cancellation) instead
  of leaving queued work live. `torrent-get` table format always emits a
  stable header with one column per requested field even when the first row
  has null values. JSON paths use UTF-8 conversion including per-torrent
  `downloadDir`, which reports the tunnel torrents directory. Valid
  torrents gate start, stop, reannounce and discovery on a loaded admin
  settings state so RPC/facade work during the asynchronous load cannot
  overwrite unread priorities/comments/history or announce before pause
  policy is restored.
- A private-swarm discovery purges DHT peers, rendezvous state, tokens and
  outstanding queries; a bounded private-hash set refuses later inbound
  get_peers/announce_peer. Locally known stopped/removed/private swarms are
  also refused by the local DHT. `TORRENT-REMOVE-ALL` is the session-wide
  verb and `TORRENT-COMMENT-UNHIDE` must stay in both parser branches.
  Android's JNI allowlist must admit every verb its UI builds.
- After a fully validated successful HTTP/UDP public tracker response,
  the service thread admits at most 36 deterministic tracker-discovered
  32-byte I2P hashes into the local `DHTTorrent` record (`MAX_DHT_TRACKER_ADMIT_PEERS`,
  no wire/persisted format change) after filtering self, zero, connected,
  candidate/pending-dial duplicates and private/stopped/removed/invalid
  swarms. Existing TTL, refresh, private purge and `MaxPeer` bounds remain
  authoritative; tracker admission never runs on the network thread.
- Torrent transfer shaping has per-tunnel session budgets plus layered
  `torrentdownloadkib`/`torrentuploadkib`/`peerdownloadkib`/`peeruploadkib`
  defaults (0 unlimited) owned on the service thread. Check-and-charge is
  session -> torrent -> peer as one staged operation with no partial debit;
  web seeds charge session+torrent only; cancels retain the debit; peer
  budgets reset on teardown and torrent budgets on stop. `limits-v1` stays
  unchanged; these keys are config-only. `maxfilespertorrent` (default 2000,
  hard 10000) bounds metainfo admission/preview/creator traversal early;
  the default per-torrent peer ceiling is 24 (Java
  `I2PSnarkUtil.MAX_CONNECTIONS`) with explicit ceilings up to the hard 40
  preserved. Configuration is read from the section key
  `maxfilespertorrent`. Local verification pending blocks tracker announce,
  seed flags, DHT `CanAnnounce`/`CanPublish`/seed visibility and deferred
  discovery except explicit stopped/unannounce cleanup; completion resumes
  pending discovery. DHT lookup/announce requires an awake tunnel pool
  (`WakePool()`), and the periodic DHT schedule does not advance while the
  pool is waking. A daemon-wide cross-tunnel
  coordinator and runtime UI edits remain follow-up work.
- `SNARK-012` retains per-file recheck, typed results, global multi-tunnel
  coordination, exact Java torrent-wide rate semantics if desired, and live
  scheduling/interoperability evidence. Distinguish payload admission from
  measured network rates, metadata exchange and total router bandwidth.

- DHT datagrams are network-thread input: repliable frames are queued and
  parsed on the service thread; raw frames are copied/posted by
  `TorrentsTunnel` and protected by a global 1024/60 s budget. Never mutate
  routing/query/token state on the network thread and never reply to malformed
  raw frames.
- Tokens are 8 CSPRNG bytes in a bounded FIFO with a 16-token per-node quota,
  bound to node/destination/info-hash/query-port and 600 s. Routing admits at
  most two node IDs per destination; DHT ports are 1..65534. Error replies mark
  the node failed; dual `values`+`nodes` replies consume both.
- `DecodeDHTFrame` is the single KRPC envelope authority: closed unique-key
  envelope, `t` 1..16, one `a`/`r`, optional BEP 5 `v`. PEX/BEP 10 helpers are
  pure; repeated handshakes are rejected, private torrents omit
  `metadata_size`, and seed classification requires a received bitfield.
- For compile-time ranges in Clang/libFuzzer translation units, use
  `constexpr std::array` for a fixed enum sequence. A `constexpr auto` deduced
  from a braced initializer list can fail because its initializer-list backing
  storage is a temporary subobject; `fuzz-torrents-extensions` exercises both
  PEX and DHT candidate origins this way.
- PEX/DHT candidates use the bounded per-torrent table (TTL/backoff/failures,
  100/60 s per origin) and are purged on stop/remove/private. Tracker peers are
  not budgeted. Registered but not executed: `test-torrents-dht-protocol`,
  `test-torrents-pex`, `test-torrents-tracker-schedule`,
  `fuzz-torrents-krpc`, `fuzz-torrents-extensions`.
- Outgoing DHT `announce_peer` announces `"port": TORRENT_PORT` (6881) with
  the seed bit; `test-torrents-priorities` pins it. Open: incoming BEP 5
  `port`/`implied_port` interpretation and Java differential check,
  differential Java/native fixtures, live churn and peer bans. Ordered
  tiers are an opt-in BEP 12 extension; Java 2.14.1 itself deliberately
  ignores BEP 12, so preserve flat as default.

- Keep pending inbox bytes outside the transfer table. Approval requires
  a fresh queue revision and an explicit item index. A stop or toggle must
  discard late scan results without releasing the physical reservation
  before disk work finishes. A missing source never retracts a preview.
- InboxNext has no path operand. Validate both owned directories against
  the retained cursor each visit. A candidate is read through the ordinary
  bounded registration transaction. Keep the payload write, promotion and
  removal interfaces out of the state subtree, including catalog and inbox.
- Supplemental trackers are a fixed 16 KiB storage leaf. Reserve each
  slot before disk submission and publish only a successful result on
  the session thread. Each new trackerless swarm takes distinct references
  to its defaults. Catalog reset must not free a live swarm slot. Restore
  the catalog after startup admissions to avoid broadening old audiences.
  Keep configured defaults and explicit torrent lists separate.
  The authorized catalog-v1 leaf also accepts v2 content. Bind each
  creation selector to stable row ID plus the displayed revision.
  Legacy rows are common. A manual or private entry owns a registry
  reference but never counts as an implicit default. Exercise alias
  matching, persisted IDs, scope changes, SAF privacy switches and
  stale creation selections alongside registry rollback.
- Treat page revisions, transfer settings, inbox and fetch job IDs as
  opaque equality values. Their shared sequence starts at a checked
  random origin and can cross the positive Java long boundary immediately.
  Verify zero output, failure on either provider word, wrap and permanent
  exhaustion with a reduced range. Do not infer cross-process uniqueness
  or use a revision as authentication. Never narrow a revision to an int.
- Pin every selected owner under one list revision before dispatching
  a batch. Keep the 16-ID limit independent of page size, reject duplicate
  numeric IDs and test stale selections spanning multiple pages. Report
  uncertain outcomes per ID and never replay after a partial failure.
  Keep batch.failed for existing clients. Reserve both result vectors
  before the first change, correlate batch.outcomes with batch.revision
  and exercise highest-ID reuse with equal list sizes. A stale selection
  must leave both the replacement and every unchanged owner untouched.
  Android freezes a numeric ID set before confirmation. Require tunnel,
  revision and complete ordered outcomes before removing marks, even
  if an older daemon returns a successful envelope. Verify the ordered
  list cursor and structural revision independently on both frontends.
  Keep search terms out of printable request records and histories.
  Exercise direct page jumps, empty matches and cursor eviction while
  retaining selections only across the same collection revision.
  Re-read IsStopped after a resume because missing peer identity blocks
  the transition even with valid metadata.
- Comments stay disabled by default and private torrents never exchange them.
  `filter` is an ignored optimization hint regardless of its type, content
  or length; only the overall bencode/payload bound applies. Wire ages map
  negative values to now and floor pre-2005 results at Java's 2005 epoch
  (1104537600) with safe int32 saturation; TAB is normalized to a space and
  other C0/DEL/C1 controls are rejected. Dedupe uses a normalized owner/text
  key (whitespace collapse, zero-width removal) while storing the original
  text; peer replays cannot change a rating and content dedupe intentionally
  ignores timestamps. Only a revision-bound operator
  action on a visible record with the persisted local flag can edit a
  vote. Test spoofed owner labels, unhide and migration from multiple
  local ratings together. Anonymous entries have a
  separate 16-entry visible quota.
- A connection admits at most 40 new entries/60 s and a torrent 80/min;
  duplicates are free. Local operator adds bypass peer budgets but not store
  caps. A local change may refresh after a 10 s floor; the periodic cadence is
  600 s, and every content-changing hide/unhide/trim bumps the revision so the
  coalesced state writer saves. A future persisted timestamp clamps to the
  local clock instead of rejecting the state.
- `TORRENT-DETAIL <tunnel> <id> [offset] [limit]` pages comments (0..255 /
  1..16) and reports offset/count/total/visible/hidden/local/truncated; the
  default is the newest 16. Hidden text is retained and shown to the admin UI.

- Android inbox preview is independent of the desktop inbox switch.
  The broker reads at most eight previews under one 8 MiB scan budget.
  Charge duplicate or malformed documents before discarding them.
  The selector binds a session, row and broker generation. Never feed
  the native import until approval, a fresh matching content digest
  and exact contiguous chunk assembly. Review `TorrentDocumentReaderTest`
  and the AIDL version in `TorrentSafProtocolTest` together.
- SAF documents are probed at startup (`TorrentFile::ProbePayload`) and only
  exact-size present files are marked present; pieces fully backed by them are
  verified and pieces spanning missing/revoked documents stay downloadable.
  Never set all document files present or trust `.resume` for SAF. A POSIX
  final-name read-only handle must be closed/reopened writable after a hash
  failure forces re-download.
- All payload IO stays behind `TorrentPayloadStorage` (worker or SAF); no path
  fallback after selection. Zero-length files never open a document; no-seek
  providers and short writes fail closed without staging.

- Routine per-piece resume persistence is `UpdateTorrentResumeFile()` (120 s
  monotonic, injectable clock); stop, removal, completion and shutdown keep
  immediate `SaveTorrentResumeFile()`. A missing `.part` promotion sets
  `eTorrentErrorFilesystem`, invalidates covering pieces on the service thread
  and persists the corrected bitmap; never call `Complete()` on missing data.
- `CreateAvailableBitfield()` is a clamped union of established peers'
  advertised bitfields, exposed additively as RPC `piecesAvailable`; it is not
  local completion. A stopped datagram session clears its send queue.
- TUI torrent pause/resume and the footer use the exact `TorrentStatusToken`
  classifier. Never substring-match status; unknown sends no command.
- Do not adopt upstream connection replacement until `RemoveConnection` is
  identity-keyed, and do not port the intrusive receive queue without
  releasing the pooled source packet.
- Accept `info.private` as integer `0`/`1` or byte string `"0"`/`"1"`;
  malformed, empty, oversized or other values fail closed. Do not silently
  turn an ambiguous marker into a public swarm just to match Java's
  non-1-as-public behavior. Preserve the original info bytes and infohash
  across rewrites.
- The Java-aligned metadata constants are 64 MiB `MAX_PIECE_LENGTH`, 65536
  `MAX_NUM_TORRENT_PIECES` and 4 TiB `MAX_TORRENT_LENGTH`; `TorrentScratchLimit`
  binds to the piece limit. The eager per-block status budget
  (`MAX_TORRENT_BLOCKS`) remains a stricter native memory ceiling, so
  metadata above roughly 64 GiB is still rejected fail-closed. Update the
  static assertions, fuzzer bounds and storage-worker tests together.

- `TorrentCommentStore::Add` plans evictions before mutating rows;
  protected local/hidden entries may leave no room, in which case the
  refusal preserves rows, IDs and revision. With victims the vector
  keeps capacity so moving the new row cannot throw and counters update
  only after publication; keep the protected-row regression.

- UDP tracker connect is single-flight per tracker with a bounded pending
  announce queue; only a valid connect response dispatches queued announces
  and timeout/errors enter the failure ladder. Tracker peers accept compact,
  hash-list and Java dictionary forms; web seeds accept exact HTTP 200 range
  responses and fail over only for permanent statuses; comment discovery has
  its own bounded state and gating. DHT values responses collect tokens and
  announce once at lookup exhaustion; SUGGEST updates availability/bitfield
  without overriding request policy. RPC tracker tier preserves -1 and reads
  slot state under one registry lock.

- 2026-12-24 audit fixes: BEP 47 padding files are synthetic geometry only
  (never probe/open/create/promote/delete files or SAF documents; zero
  verification and whole-padding completion; visible RPC lists omit padding).
  Metainfo text rejects Cc controls including C1 and the single metadata
  ceiling is 8 MiB across peer/control/RPC/startup/isolated storage. Raw
  torrent datagrams reserve bounded frames/bytes before copy/post; the startup
  recovery guard starts before fallible policy/limits work. SAF export tokens
  prune before capacity, admission inspects before consuming, provider
  document ID queries fail closed, and control ownership is bound to exact
  `(uid,pid)`. Torrent inbound/outbound peer handlers must check
  `AddHandler`'s boolean and terminate the candidate on refusal so it cannot
  escape `ClearHandlers`/`Stop`. `TorrentsTunnel::InitTorrentFiles` now
  delegates disk observation to `BuildTorrentInitPlan` and applies state only
  through the generation/instance-checked service `CommitTorrentInitPlan`;
  keep `Torrent::m_Error` atomic because storage failures may still be
  recorded before the commit.

- Java 2.14.1 bounded tracker/peer rules (PROP-2056/2057): HTTP tracker
  connections default to port 80 and include an explicit URL port in
  `Host` without rewriting the stored announce URL (UDP default 6969);
  UDP connect/announce dispatch failure returns false and enters the
  failure ladder. Peer inactivity is 240 s (`MAX_SEED_INACTIVE`) only for
  an unwanted remote seed, otherwise 480 s (`MAX_INACTIVE`), using both
  send and receive activity with strict expiry. Legacy BEP 5 PORT type 9
  requires exactly two bytes with port 1..65534, an established
  authenticated non-private peer with DHT support, and the shared DHT hint
  throttle before sending a ping query.
- Extension handshake rules: advise `ut_metadata` for magnet acquisition,
  but emit `metadata_size` only when valid non-empty info exists (omit it
  for magnet mode; zero poisons Java `MagnetState`). BEP 9 peer metadata has
  the distinct Java ceiling `MAX_PEER_METADATA_SIZE = MAX_NUM_TORRENT_PIECES
  * 20 * 5 / 4 == 1,638,400` bytes (100 blocks); local parsing, import,
  creation, HTTP metadata fetch and persistence keep the 8 MiB
  `MAX_TORRENT_METADATA_SIZE`. Reject/clear incoming `metadata_size` outside
  1..1,638,400 and never advertise a larger info dict to peers. Emit `p`
  (6881) and `upload_only=1`
  only when `IsComplete() && !IsSwarmSeed()`. Private announce contacts
  only primary `announce` (ignores `announce-list`), announce parameters
  append to existing query strings, initial discovery sends
  `event=started`, and Android minimal magnets allow only optional `dn`
  and matching `xl`.
- `TorrentFile::Save`/`Load` accept `uint8_t*`: never pass
  `std::string::data()` directly; cast explicitly after proving the length.
  GCC 16 can emit `-Warray-bounds` for `std::vector<uint8_t> body { byte }; body.resize(...)`;
  construct the final size directly (`std::vector<uint8_t> body(size);`)
  instead of suppressing the warning. Keep status/error tests on the same
  explicit byte-pointer types.
- Android private-root torrent creation now sends `TORRENT-CREATE-V1`
  (single safe basename source, auto or power-of-two 16 KiB..64 MiB piece
  size, public/private, trackers as flat one-tier lines or explicit
  contiguous `tier:URL` rows from 0 without mixing/empty/gaps, max 100
  records, <=2048-byte token, <=4096-byte request line, private requires at
  least one tracker, existing I2P-only tracker validation) and offers an
  engine `TORRENT-CREATE-CANCEL` action separate from SAF creation cancel.
  The catalog selection is rechecked against the current session revision
  before submission; status/progress parsing clamps counters and uses the
  four Android catalogs. Do not widen the JNI command allowlist for these
  verbs (they are already admitted).
- Keep explicit residuals: per-file recheck, global multi-tunnel bandwidth
  coordination, live tracker/DHT/peer interoperability and Android
  device/UI validation. Layered per-tunnel shaping, ordered tracker tiers,
  tracker-to-DHT admission, BEP 9 1,638,400-byte peer ceiling, HTTP/UDP
  tracker deadlines and `InitTorrentFiles` split are Implemented / static
  only; no dynamic evidence exists.
- `test-torrents-security` prints a `[test] <case>` marker to stderr before
  every case. CTest captures it and shows it on failure, so a platform crash
  without a stack trace still identifies the executing case; keep the marker
  when adding cases.
- `TorrentsTunnel::ClaimStopCompletion` must move a completed
  `m_StopCompletion` into a retired local owner outside the completion-lock
  block before replacing it. Overwriting it while holding its own mutex
  destroyed a locked `std::mutex` and caused an OpenBSD
  `pthread_mutex_destroy on mutex with waiters!` crash on the second
  Stop/restart (TF-1006). Keep the retired owner until after unlock;
  `tests/check-control-security.cmake` pins the shape.
- Torrent creation always records a service-thread Unix-second `creation
  date`; optional `comment` (1024 UTF-8 bytes) and `created by` (255)
  are validated before source hashing. `TORRENT-CREATE-V2` uses strict
  lowercase even-length hex tokens with `-` for absence; `V3` appends
  `webSeedCount webSeedURL...` and keeps V1/V2 compatible at the shared
  64 MiB piece ceiling. Web seeds are validated by the I2P HTTP authority
  (up to 32 distinct 2048-byte URLs, raw `url-list` <= 16 KiB, no
  private combinations), validated before traversal/hashing/admission,
  emitted once through top-level extras and preserved on rewrites; never
  echo rejected URLs. TUI `N` uses the full 4096-byte request budget and
  sends V3. Android sends V3 (or V2 with no seeds); SAF creation uses the
  closed v3 tier envelope
  `!openi2pd-saf-meta-v3:<commentHex>:<createdByHex>:<counts>:<seeds>` with
  explicit contiguous tracker tiers, while legacy flat/v1/v2 inputs keep one
  tracker per tier. `buildTorrentMetadataTiered` takes trailing
  `jobjectArray webSeeds` and `jintArray trackerTiers`, admits only
  Router/StorageBroker roles, and revalidates bounds; `buildTorrentMetadata`
  remains a legacy flat wrapper. SAF provider hashing runs in the AIDL v5
  broker creation job, not RouterService. Test maps:
  `test-torrents-creator`, `test-tui-protocol`,
  `test-torrents-admission`, `TorrentControlTest`,
  `TorrentSafCreationTest`, `TorrentMetadataJniTest`; all static until
  manual CI.
- Peer transfer rates use a 10-second linear decaying average
  (`PEER_RATE_DECAY_TIME`, `DecayPeerRateByElapsed/At`,
  `AddPeerRateSample`) and commit actual downloaded/sent block lengths,
  never the nominal block size. Keep multiplication overflow-safe,
  preserve rates on clock regression and reset stale direction
  timestamps on choke/not-interested; `test-torrents-scheduler` pins the
  arithmetic.

## Do not

- Do not compile, run CTest, sanitizers, fuzzers, Gradle, project scripts,
  validators or compiler `-fsyntax-only` locally. Prepare compile-free
  structural checks for manual-only CI and use only static source inspection
  and read-only Git checks locally.
- Do not reintroduce the web console, HTML/CSS/JS, Node/V8/QuickJS, Python or a
  cleartext torrent path.
- Do not weaken bencode/path/piece/identity checks or resource caps.
- Do not claim complete I2PSnark or OS-level privilege separation.
- Do not change Java-compatible wire formats without a specification and
  compatibility test.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Register focused tests under `tests/` with the `torrent` label; include
  `test-torrents-*`, `test-torrent-*` and SAF-related Android tests. The read
  verbs `TORRENT-SESSION`/`TORRENT-DHT` are queries; `TORRENT-ADD-FILE` is
  TUI-only and deliberately absent from the Android command switch because no
  Java caller builds it. Adding it requires a SAF import path, not a local
  path.
- Use `fuzz-torrents-parsers`/`fuzz-torrents-krpc`/`fuzz-torrents-extensions`
  for new parser surfaces. A new fuzzer needs a checked-in
  `tests/fuzz/corpus/<target>/` seed (<=64 KiB, non-secret), a per-target
  `-max_len`/`-artifact_prefix`, and registration in `tests/CMakeLists.txt`,
  `validation.yml` and `docs/testing.md`. The manual workflow uses a global
  `-max_len=65536`; the CTest per-target cap is authoritative for smoke.
- Every new test states its label, timeout (120 s; 300 s under sanitizers) and
  parallel-safety decision; forked sandbox/storage tests use `RUN_SERIAL`,
  fixed-`/tmp` tests the `openi2pd-fixed-tmp` lock, and host skips use
  `SKIP_RETURN_CODE 77`.
- Prepare negative cases for path traversal, symlink/hardlink, identity
  mismatch, private-torrent leakage, malformed DHT/PEX, provider denial and
  worker write failure.
- Include Linux/OpenBSD storage-worker tests, Android unit/instrumentation
  lanes and a controlled Java I2PSnark exchange where applicable.
- Record tests as prepared until the manual CI/device run passes.

- `ParseList` and `ParseDictionary` return the consumed byte count
  (`size_t`); only `ExtractByteString`/`ExtractInteger`/`ExtractDictionary`
  return a pair. Do not apply `.second` to the parser helpers.
- `i2p::util::Mapping` declares a move constructor, so its copy assignment is
  implicitly deleted unless explicitly defaulted. Datagram-option copies rely
  on both assignments; keep them defaulted when changing the class.

## Tracking

Use `TORRENT`/N, `SNARK-*` and `PARITY-*`. Record engine vs storage vs SAF
scope, protocol/compatibility impact, tests, and the exact native/Android CI
lane. Update `docs/torrent/snark-compatibility.md` or the relevant design doc
when coverage changes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Torrent engine and storage checklist](references/engine-checklist.md)
- [Native torrent architecture](../../../docs/torrent/architecture.md)
- [I2PSnark compatibility](../../../docs/torrent/snark-compatibility.md)
- [Global policy](../../../AGENTS.md)

When initializing torrent files, carry existing-file observations and
a bounded resume bitfield together into one owner-executor completion.
Validate the live instance, apply both observations and only then schedule
verification. Existing bytes and resume claims remain unavailable until
hashed. Backend and path setup still belong to the current disk phase.

Compare resume bits, handshake availability, RPC pieces and incremental
HAVE delivery when auditing storage errors. A restored resume bit may
precede hashing. Recheck the piece at the queued announcement boundary.
`Torrent::AddPeerCandidate` takes the 32-byte
`i2p::data::IdentHash` router/destination identity, never the 20-byte
`Torrent::InfoHash`; fixtures that only need a nonzero peer must fill an
`IdentHash` (CE-5BDA-01). Stage parsed `private` markers and commit
`m_IsPrivate` only after the complete info document validates, including
the preview-only return path so `PreviewMetainfo` preserves a valid
string marker: a truncated `i1` can consume the enclosing dictionary
terminator, so the top-level constructor must also restore the previous
privacy flag when final document validation fails (TF-34FA-01).
Torrent admission requires a valid reservation root directory; to test
a later durability-write failure, keep the root valid and block its
`.openi2pd-state` child rather than making the root a regular file.
When a tracker datagram receiver or session is unavailable, report it
through the normal tracker failure/backoff path instead of dropping the
request silently. Torrent/resume/log diagnostics use `LogPathLabel()`
leaf labels or info-hash identifiers rather than full filesystem paths;
`DirectRemoveArtifact` for Sybil artifacts requires an owner-only private
directory/leaf and fsync, and `mail::workspace::PrivateFile::RemoveStage`
handles the two-link publication crash state only after verifying the
unique published leaf in the same store.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Android document payload storage.
Explains native piece IO, bounded Binder capabilities and remaining recovery work.
-->
# Android SAF payload storage

During selection or detach the client masks the affected root until
the preference commit succeeds and the cached authorization retires.
An ambiguous commit keeps that selection unavailable and freezes grant
mutations and deferred releases until process restart. Other selections
remain readable. The next process reads the persisted map. Operators
should check the resulting selection before retrying. Existing handles
are separate capabilities. Native reads, writes and closes require
membership in the issuing payload's live handle set.

The exact positional transfer pump is shared with framework-free JVM fixtures
in `TorrentSafTransfer`. It checks cancellation before each positive fragment,
rejects EOF/zero/invalid progress and never refreshes a deadline or retries a
failed call. The broker still owns authorization, the descriptor, IO lock,
operation deadline and write fsync. Failure can leave partial provider writes;
helper success alone is not commit acknowledgement. Deterministic JVM coverage
is prepared; real provider/device/permission-revocation tests remain pending.

Status: implemented by static analysis; pending CI compilation and CI tests.

The torrent details action selects a persistent read/write document tree for a
specific tunnel name and v1 infohash. A new selection is resolved on the next
document open; a cached handle that still points at the previous tree fails
closed and is reopened against the new selection. The URI stays in Android
preferences and ContentResolver, never becomes a native filesystem path. Grants
are reference-counted by URI, so removing one torrent does not revoke a tree
still used by another. A selected but revoked or unavailable tree returns storage
errors instead of falling back to the daemon's internal directory.

`TorrentPayloadStorage` supplies the same bounded Open/Read/Write/Close contract
used by the native payload worker. The JNI adapter calls the app-private
`ITorrentSafStorage` Binder service in `:torrent_storage`. The broker checks the
calling UID and persisted document permissions, creates validated descendants,
and owns all document descriptors. Peers receive neither URIs nor raw file
handles. Metainfo and administrative priorities remain in the existing internal
state directory; the provider holds payload files under their final names.

| Operation | Bounds and authority |
|---|---|
| Authorize tree | Persisted content tree permission; at most 128 roots. |
| Open | Root capability plus relative display-name path; at most 32 components, 8192 characters and 255 characters per component; no traversal or controls; `:` and `\` are legal display-name characters; at most 4096 handles and 1 TiB per file. |
| Read/write | Numeric handle, nonnegative offset and at most 16 KiB; range checked by subtraction. Every transfer rechecks the persisted grant, regular-file size and the document ID captured at open; replacement or truncation fails closed. Exact IO loops; writes sync before success. |
| Close/revoke | Release a handle or all handles belonging to one root. |

The backend requires a regular, seekable provider descriptor and positional IO.
A provider that returns a pipe, socket or any other sequential descriptor fails
closed at the initial `lseek`/`fstat` probe before a single byte is transferred:
there is no staging file, temporary copy, read-into-memory fallback or
"sequentially copy then rename" path, so such a document can never become
torrent payload storage. Providers remain a trust boundary: a cloud provider
can upload data according to its own behavior. Native BitTorrent traffic still
uses I2P only.

Startup schedules the same bounded local-verification chain used by POSIX, one
piece per disk job, including fragments crossing files. Zero-length files emit
no fragment and never require a provider document. A valid resume bitfield is
read from private state and still marked pending for hashing; invalid or
unreadable pieces become missing. Initialization does not block the single disk
A persisted tree grant may be read-only when the provider denies write. The
client then stores only the read permission, the broker records the root as
non-writable, and seeding existing documents works while any create/write
operation fails closed at the broker; the status line reports the read-only
mode. Re-selecting a writable tree restores download capability.

worker on a whole-tree rehash. Subsequent seeding reads rehash bytes before transmission. Pending
writes are excluded from HAVE/bitfield publication, serving and completion;
failed writes invalidate the piece and reacquire a capability on a later attempt.
The document provider, rather than native filesystem rename, controls publication
and deletion. Explicit delete-files removal now closes cached handles and requests deletion
of each exact document capability. The broker checks current permission,
regular-file type, nominal size and document descriptor identity before delete.
It never recursively deletes a selected tree; unrelated files remain.

Before publishing Binder, the broker requests a process-wide TSYNC seccomp filter,
closes inherited Internet sockets and denies socket creation/connections and
selected descriptor-recovery bypasses. Failure refuses binding. This policy needs
Android device validation; the service shares the application UID and is not an
Android isolatedProcess. The protocol/router process still retains persistent
write access: this is not global privilege separation.

Binder waits share one five-second deadline across connection, queue and IO. The
client retains bounded local root/file identities containing immutable URI,
relative path, nominal length and access mode. Remote capabilities are re-created
lazily after a verified broker generation change; stale replies cannot update
these mappings or acknowledge an operation. Cleanup of a dead generation drops
local entries immediately rather than waiting for a connection per file.

Death recipients and lifecycle callbacks fence the old Binder. A disconnected
or failed-authentication broker that remains alive is retired before rebind.
A transaction exception alone provides no evidence of process death. The
writer fence stays in place until the old Binder is observed dead. Before
sending a payload request, the IPC worker rechecks its absolute deadline,
interruption and binding after authentication. Retries use capped exponential
backoff with one call executor and one queued request. Hung calls never create
replacement pools. Bind failure and revoked permission remain errors, with no
native-path fallback. Native handles are now logical capabilities across broker
restart, not raw remote IDs.

Rebinding is bounded but never permanently disabled by a transient fault. The
client keeps one attempt budget (six attempts with 250 ms→10 s backoff) and a
30 s stability window. A successful `onServiceConnected` always clears the
exhausted latch; the attempt budget itself is restored only when the previous
binding lived for the whole window, so a broker that connects and immediately
dies still exhausts the budget instead of spawning and killing a process
forever. An explicit re-arm (`retryBinding()`, called by daemon start, by an
explicit tree selection and by the status refresh the UI performs) clears the
latch at most once per window. A selection or daemon start begins a fresh
episode. The status text distinguishes an exhausted budget ("reselect the
directory or restart the app") from a retry in progress ("reconnecting"), and a
refused bind or revoked permission never falls back to a native path.

AIDL IO includes operation tokens. `cancel` is scoped to one operation and does
not kill the broker; `retire` remains the explicit process-fence operation.
Tokens register before acquiring the IO lock, with at most eight active
operations. Provider queries and descriptor opens use CancellationSignal.
The AIDL is version 5. `handshake()` returns a CSPRNG broker generation.
Version 5 adds bounded creation jobs (`beginCreation`, `creationStatus`,
`readCreation`, `finishCreation`, `cancelCreation`) bound to the broker
generation, exact `(uid, pid)` caller, active control endpoint and a
one-shot token. At most two live jobs are permitted, with an 8 MiB metadata
result read in exact ordered `1..16384`-byte chunks, a 30-minute overall
deadline, a 30-second per-read stall cancel and 60-second stall job fence
checked every 5 seconds, and 120-second terminal tombstones. These creation
stall/deadline fences mark or cancel only the affected job and never retire
the broker process or unrelated payload handles. A provider that ignores
cancellation and never returns can still hold broker `ioLock` until it
returns; that residual requires device/provider validation.
The synchronous `openControl(generation)` call records the calling process
and returns a separate endpoint for oneway `cancel` and `retire`.
Only the latest endpoint is active. Cancellation matches the exact
endpoint and the owner captured at operation admission, because remote
oneway Binder transactions do not supply a calling PID.
`prepareExport` issues a one-shot owner-bound export token consumed by
`openExport(token)`, `retire(generation)` is a one-shot fence, and every root,
handle, operation and token is bound to the caller `(uid, pid)`. Admission
returns typed `0/false/null` instead of throwing; `cancel` is owner-scoped and
`closeFile`/`revokeTree` require the owner. `deleteByRelative` and
`removeEmptyDirectory` cover failed/partial documents. No `ParcelFileDescriptor`
is ever returned over Binder.

Operations also have a two-stage watchdog: at 15 seconds the broker cancels the
provider `CancellationSignal`; only if the same operation is still registered at
30 seconds does it retire the broker process. The deadlines are armed only after
the operation owns the IO lock, i.e. immediately before it can query, open,
read, write, sync or delete; an operation that is still queued behind another
one has not touched a provider, so it is never charged, aborted or fenced. A
single stalled document therefore cannot abort or kill the broker for the
operations that never reached it. `end()` cancels both stages on every
completion and exception path, and the 15 s→30 s ordering, owner `(uid, pid)`
checks and one-shot generation fence are unchanged. A provider may ignore
cancellation or block pread/pwrite/fsync; broker process death, rather than
cross-thread descriptor close, fences its local writers. The client waits for
actual death before recovering. It never repeats a write whose result is
ambiguous: the engine invalidates the piece and verifies/re-downloads on a later
attempt. A failed seed read also clears the torrent's seeding completion state,
so it can recover instead of remaining falsely complete.

A caller deadline or interruption cancels the local future and sends
advisory cancellation through the current broker control endpoint. The
interrupted caller retains its interrupt flag. Provider work that has
already started remains subject to the broker's deadlines.

SAF torrent creation runs as a bounded broker job in `:torrent_storage`:
provider enumeration, regular/seekable descriptor checks, incremental hashing
and native metadata serialization execute on the broker creation executor
under `ioLock` and the job's authority gate, never on `RouterService`'s SAF
worker or the main thread. `RouterService` holds only the temporary URI grant
lease, polls bounded status/chunks and publishes owner-epoch-fenced progress and
result callbacks; cancellation wakes the worker, which cancels the original
bound job and never replays provider work after broker death or rebind. Each
provider call rechecks the job deadline, grant and active control endpoint.
Creation does not apply the 15 s/30 s payload process-retirement watchdog and
never fences unrelated handles; a provider that ignores cancellation can still
hold `ioLock` for that job, so real slow-provider, revocation, death and rebind
coverage remains manual device/provider work. AIDL v5 creation job accounting
and the closed SAF tiered v3 envelope/`buildTorrentMetadataTiered` boundary are
Implemented / static, Pending CI compilation and Pending CI tests; the durable
SAF creation/export storage design remains separate.

External document providers remain outside this fence: their remote operations
may finish after client death. Immutable destination authority, exact offsets
and subsequent piece hashes remain necessary; no atomic provider rollback is
claimed. Restoring revoked document permission is still an explicit user action.
Selection and grants survive app death; provider process handles do not.

Prepared JVM tests cover export growth/commit size, range and chunk bounds,
document identity, grant reference counting, the nested path policy
(control characters, length limits, `..` and absolute paths), the
`canExtendExisting`/exact-size rules, the watchdog arming predicate and the
framework-free bind-retry budget (exhaustion, stability-gated reset, one
explicit re-arm per window). Prepared C++ tests cover cross-file and zero-length
piece planning plus final-name verification. Prepared instrumentation uses a
bounded fault `DocumentsProvider` with a nested multi-file catalog
(`torrent/part-00001.bin`, `torrent/sub/part-00002.bin`, a zero-length
`torrent/empty.bin`, and a legacy single `payload.bin`) and explicit modes for
cooperative cancellation, ignored signals, a nonseekable pipe, a sequential
socket, revoked permissions, revocation after the first open, deletion after the
first open, same-length replacement (new inode, different bytes) and a refused
write. The cases cover listing and exact-range read/write of nested documents,
the short final block, the zero-length skip, a deleted document failing closed,
explicit document deletion leaving sibling files in place,
replacement detection through device/inode identity, no-seek rejection without
staging, a failed write never being acknowledged as partial success, provider
cancellation wire checks, and the full typed broker surface after a retirement
and rebind. Documents live only in the test app's cache directory and the
catalog is bounded.

Broker-level payload IO across a rebind still needs a persisted tree grant from
a provider both the broker and the test process can reach; the in-tree fixture
is declared by the instrumentation APK under `MANAGE_DOCUMENTS`, so that
sequence, a real slow-provider 15 s/30 s escalation, persisted-grant revocation
in the middle of a transfer, ENOSPC on a real filesystem, detailed storage
errors and service-negative capability checks remain pending manual CI/device
validation. None of these tests has been executed and no Android runtime
behavior is claimed validated.

SAF metainfo export now runs in the same broker. The router persists the
picker's write grant for the duration of the export and releases it afterwards;
the exact output descriptor is transferred in 16 KiB chunks with operation
cancellation and the same deadlines. RouterService does not open the output
document itself. The broker truncates the target to zero before the first write
and allows progressive growth only up to the declared metadata length. A
successful `finishExport` requires exact size; a failed or cancelled export is
truncated back to zero. Unsupported random access fails explicitly. A broker
death or timeout during the final commit is ambiguous and may leave a partial
document; it is never automatically replayed. The UI exposes connection,
cancellation and revoked-permission status.

### Read-only torrent inbox

Use **Review torrents in a folder** to choose a tree for one explicit
scan. This request is independent of payload selection and never calls
`takePersistableUriPermission`. The app requests read access and the
broker opens documents only in read mode. Closing the review revokes
the inbox capability, including when leaving the view. Android handles
the lifetime of the transient system grant. The app does not revoke a
separate persisted payload grant to the same tree.

The broker scans direct children only, at most eight queries, 64 rows,
eight valid previews and 8 MiB of input including rejected and duplicate
content. A provider that ignores offsets cannot cause a repeated scan
of a seen ID. The broker reads one extra byte to detect overflow.
It discards duplicate content and declines path-like display names.
The native preview parser requires the storage role and returns only
the payload length and privacy flag. No tracker or peer is contacted.
The document name, payload size and privacy are displayed locally.
The provider controls the label, which grants no path authority.

Only one review is active in a broker. It expires after two minutes.
The broker retains IDs and SHA-256 digests under a caller-bound token.
An approval consumes one row, reads the exact document again, compares
its length and digest and transfers the matching snapshot in consecutive
16 KiB Binder chunks. The service checks its binding and the selected
tunnel startup revision before admitting the ordinary native import.
Changes, cancellation, stale replies and broker replacement require a
fresh selection. Closing cannot roll back an already admitted import.
The local scan or approval deadline is 30 seconds. Each broker transaction
retains its own five-second client timeout and normal provider watchdog.
Blocking, revoked, paged, duplicate and replaced-document scenarios
still require manual device coverage.

### Temporary document grant cleanup

Import, creation and export hold opaque process-wide leases through provider
IO. Every borrower receives a token, including a borrower needing no new
read/write modes. The bounded registry retains acquired modes until the last
borrower retires and also defers mapping-detach and failed-selection rollback
revocation. Pre-existing modes survive rollback. Acquisition, reference checks
and framework cleanup share payload-map mutation authority; busy retirement
waits for the next authority entry without blocking or a retry loop.

The registry admits 32 live/pending tokens with URI keys up to 8192
characters. JVM regressions cover overlapping owners, mode preservation,
mapping adoption, bounds and retirement; instrumentation covers contended
authority. These changes are Implemented / static, Pending CI compilation
and Pending CI tests. External-process grant consumers remain outside this
boundary. A framework cleanup failure retains the permission but discards
local cleanup state; a provider may still ignore cancellation or block its
calling worker.

### Creation input retention budgets

SAF creation bounds text before retaining provider-controlled inputs: relative
paths have an aggregate 8 MiB UTF-8 budget, and document IDs plus retained URI
text share another 8 MiB budget. Individual IDs and paths are limited to 8192
UTF-8 bytes; URI strings are limited to 8192 characters. Names follow the
native 255-byte UTF-8 component rule, including supplementary characters, and
unmatched UTF-16 surrogates are rejected instead of replacement-encoded.
Directory entries are charged as well as files, so these are conservative
creation-resource limits rather than guarantees that every source tree below
the final metainfo cap is admitted.

The JNI byte-array encoder independently bounds aggregate paths before byte
copying or native path allocation. Full and final partial-piece hashes share
the existing 5 MiB hash bound, while final bencoded metadata still has its
separate 8 MiB cap. JVM and JNI regressions are prepared; compilation/device
validation remains pending manual CI. Provider cursors can allocate a row
before returning it, and provider IO can still ignore cancellation; those
costs are outside the application's retained-text accounting.

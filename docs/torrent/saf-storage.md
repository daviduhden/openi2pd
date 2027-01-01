<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Android document grants and torrent payload storage.
-->

# Android SAF payload storage

Android's Storage Access Framework (SAF) supplies document and tree
grants. For the user steps, see [Torrents and storage](../user-guide/android/transfers.md).
This reference follows the development implementation from the picker
through the router service to the provider.

## Choose the right operation

| Operation | Who reads or writes | Authority and result |
|---|---|---|
| Import one `.torrent` | `RouterService` document worker and `TorrentDocumentReader` | Transient read access to one document. The engine receives bounded metainfo bytes. |
| Review a folder | `TorrentSafStorageService` inbox | Transient read access to direct children. A separate approval admits one verified document. |
| Download or seed | Native payload worker, JNI bridge and storage broker | A persistent tree grant bound to the tunnel name and v1 infohash. Only the broker opens payload descriptors. |
| Create from a SAF source | Broker creation executor and `TorrentSafCreator` | Temporary source access for enumeration and hashing. The resulting metainfo carries no source grant. |
| Export generated metainfo | Storage broker | Temporary access to the selected output and a one-use token for the exact document and length. |

A private-storage torrent can use the native backend. Once a payload
tree is selected, loss of the grant or broker causes a storage error.
The engine cannot silently switch to a private path. Selecting a new
tree leaves existing files in place. The service keeps administrative
state, priorities and metainfo separate from provider payload files.

## Process and protocol boundaries

`RouterService` runs in `:router`. `TorrentSafStorage` is its client for
the private `ITorrentSafStorage` AIDL service in `:torrent_storage`.
The two processes share the app UID and Android's URI grants. Before
publishing Binder the broker claims the `StorageBroker` native role,
sets up process-wide socket restrictions with TSYNC seccomp and closes
inherited Internet sockets. Failure prevents binding. An external
provider runs outside these restrictions and can synchronize content
using its own network access. See [process capabilities](../security/process-capabilities.md#android).

The broker reports protocol version 5. `handshake()` returns a random
process generation. `openControl(generation)` records the synchronous
caller's UID and PID and supplies a separate control endpoint. Only the
latest endpoint is active. The broker binds each operation, root, handle
and token to its owner. A foreign UID receives `SecurityException`.
A busy, stale or wrong-owner operation yields its typed failure. No
`ParcelFileDescriptor` crosses Binder.

The oneway control surface uses the endpoint and owner captured at
admission because the transaction can lack a reliable calling PID.
`cancel` targets one owned operation. `retire` consumes authority for
one broker generation. Control transactions stay independent of the
provider I/O lock.

## Select or retire a payload tree

1. Pause the transfer. The storage diagnostic remains available while
   it is running. The picker captures a `TorrentControl.PayloadTarget`
   with the tunnel index and name, numeric torrent ID, v1 infohash and
   list revision. The private router control operation `TREE` carries
   the index separately and five strings in order, the tunnel name,
   hash, tree URI, ID and positive decimal revision. A stopped view
   dismisses its confirmation dialogs. The system picker retains its
   original target across recreation and cannot inherit a new row.
2. On the document worker, the service reserves the torrent command
   slot. `beginSafMappingChange` obtains a native `TorrentGrant` ticket.
   The service rechecks the original row through `TORRENT-DETAIL` and
   compares `detail.listRevision` and the identity fields, and checks
   cancellation on both sides of that lookup. `prepareSafMappingChange`
   checks the ticket, revision, owner and saved pause again on the
   torrent service. A startup hold, uncommitted pause, pending payload
   write, capacity check or verification prevents a switch.
3. `TorrentSafStorage.select` requests persistent read and write modes.
   If write access is denied, it can retain read access for seeding.
   The SAF worker rechecks the persisted read permission and request
   lifetime before committing the mapping. Cancellation at this point
   retires only newly acquired modes that no other mapping or borrower
   needs. The broker rejects creation or writes under a read-only root.
4. The mapping writer masks the affected key, commits the URI to
   `torrent-saf-grants`, retires the cached authorization and then
   unmasks the key. It releases obsolete permissions only when other
   mappings and borrowers no longer need them.
5. The service releases the native ticket in a `finally` block.
   Completion requires the matching ticket and a successful mutation.
   The epoch advances even if the preference commit failed, because
   Android can update its in-memory preferences before durable storage.
6. With full metadata, keep the transfer paused and run **Force recheck**.
   A prepared change blocks resume, file promotion and removal with
   files until verification finishes. The disk worker resolves the
   backend again, checks for a stable, readable persisted grant and
   closes old handles. The service installs the
   document capability for every non-padding file and rechecks every
   piece, including incomplete ranges. A missing document leaves its
   pieces unavailable. A failed first selection can reuse the original
   private backend only after confirming that no grant exists. A lost
   document grant cannot authorize a private fallback. A paused magnet
   without metadata has no existing payload. Resume it after selection
   to resolve the backend when the metadata arrives.

An ambiguous commit leaves the affected key unavailable. Further grant
mutations and deferred releases wait for a new router process. Other
selections remain readable. Inspect the persisted selection after restart
before retrying a change. Existing handles carry their own immutable
authority. A later selection cannot redirect an open descriptor.

The native removal path reserves the tunnel and hash before marking
a torrent for removal. A mapping change excludes outstanding removals,
including removals from another control path or one whose reply was lost.
The disk worker compares the selected backend before deleting files and
releases a persisted mapping only after successful cleanup. A timed-out
UI request cannot release that grant. Shutdown drops abandoned work
without deleting files or revoking the persisted selection. No native
grant mutex or daemon lifecycle lock spans a provider call. The relevant
sources are `libi2pd_client/TorrentGrant.h`, `i2pd_android.cpp`,
`RouterService` and `TorrentControl`.

### Temporary document grant cleanup

`TorrentSafGrantLeases` tracks up to 32 live or pending borrower tokens
with URI strings up to 8,192 characters. Every borrower gets its own
token, including a borrower that acquires no extra permission. Imports
use transient read leases. Creation and export can retain temporary
modes across provider calls. The worker retires the lease when the
operation finishes.

Acquisition, mapping reference checks, failed-selection rollback and
mode release share the mapping writer. A busy cleanup leaves work for
the next entry. A mapped URI keeps its modes. For an unreferenced URI,
only acquired modes retire after the last borrower. A failed framework
release can leave a permission in place. The registry tracks local
borrowers and cannot coordinate unrelated external grant users.

## Payload I/O and identity

| Resource | Bound and validation |
|---|---|
| Admission | 8 concurrent operations, 128 authorized roots and 4,096 open handles per broker |
| Relative path | 1–8,192 UTF-16 units, at most 32 components of up to 255 units. Reject empty, dot, double-dot and control-character components. Android display names can contain a colon or backslash. |
| Directory lookup | At most 20,000 children. Reject ambiguous results. |
| Document | Regular, seekable descriptor. The nominal length must fit 0–1 TiB. Reads require the expected size. A permitted write can extend a shorter file. |
| Transfer | Up to 16 KiB per call, nonnegative offset and a subtraction-checked range within the authorized length |
| Document claims | Up to 65,536 claims and 4,194,304 retained text units across authority, document ID and relative name |

`DocumentClaims` associates three identities under the broker I/O lock.
The root and relative name, provider authority and document ID, and
descriptor device and inode must all agree on a reopen. The broker
rejects aliases and replacements across shared grants. A claim survives
descriptor eviction until the root is revoked or the exact document
is deleted. Export admission also checks for conflicts with payload
claims.

The broker validates the grant, descriptor and document identity before
access. `TorrentSafTransfer` loops over positive positional I/O fragments
and checks cancellation before the next fragment. Zero progress,
premature EOF and invalid counts fail the operation. Successful writes
require synchronization. A failed write can leave partial bytes in the
provider. The caller cannot treat those bytes as acknowledged.

A pipe, socket or sequential-only provider cannot supply random-access
payload storage. The broker has no whole-file staging fallback. The URI
stays on the Android side. Native code uses bounded relative display
names and logical handles registered with the issuing payload.

### Verification and deletion

At startup the engine probes available documents and verifies pieces
through the bounded disk queue. A resume bit alone cannot establish
a verified SAF piece. Pieces crossing file boundaries need every
fragment. Zero-length files contribute no fragment. Missing or invalid
pieces remain downloadable. A later seeding read rechecks the content
before serving it.

Pending writes stay out of HAVE, bitfield, serving and completion
decisions. A failed write invalidates the affected piece. A failed
seeding read can clear completion. Recheck the relevant bytes after
recovery. Reopening the same inode cannot detect every same-size edit.

Explicit deletion reopens the exact document and checks permission,
regular-file type, document ID, device and inode identity.
`deleteByRelative` also accepts partial documents, so a failed write
can be cleaned up despite a size mismatch. The separate
`removeEmptyDirectory` operation accepts only an empty child directory.
The broker never recursively deletes a selected tree. A provider can
fail after individual files have already changed.

## Timeouts and broker replacement

The layers have separate clocks. A caller timeout does not establish
that the provider stopped.

| Layer | Limit and consequence |
|---|---|
| Router client binding | `TorrentSafStorage.run` waits up to 5 seconds for a connection on a worker. It never waits on the main thread. |
| Client transaction | A separate 5-second budget covers the IPC queue, authentication and Binder operation. The client uses one call thread and one queued request. |
| Provider watchdog | After the operation acquires `ioLock`, request cancellation at 15 seconds. At 30 seconds, retire the broker if the same operation remains registered. |
| Rebind | Up to six attempts with exponential delays starting at 250 ms, capped at 10 seconds. A 30-second stability window limits repeated recovery. |
| Outer UI request | The [router control deadline](../android-jni-status.md#private-router-control) bounds a request independently of its broker calls. |

The broker registers operation tokens before acquiring the I/O lock.
An operation waiting behind another provider call has no provider
watchdog yet. Completion disarms both stages. A timeout or interruption
on the client cancels its future and requests advisory cancellation
through the current control endpoint. Interrupted callers keep their
interrupt status. Only the descriptor owner closes a file.

A busy queue or a client deadline can return a retryable failure.
A transaction exception alone cannot prove broker death. The client
waits for actual death before admitting a replacement writer. A verified
new generation can recreate remote capabilities lazily from the
immutable local root, path, length and access mode. Reject replies from
the retired binding. Never replay a write with an unknown outcome.

A short-lived connection cannot repeatedly replenish the recovery
budget. A stable binding restores the budget. A status refresh can
rearm an exhausted budget at most once per stability window. Explicit
selection or daemon startup starts a fresh episode. The UI distinguishes
reconnection, cancellation, exhaustion, revoked permission and a
read-only root. Only a fresh user grant can restore a revoked permission.

## Import and review

A single document import accepts a granted `content:` URI. The router's
document worker owns and closes the stream. `TorrentDocumentReader`
limits input to 8 MiB and reads one extra byte to detect overflow even
when a provider reports the wrong size. Stalled, empty and canceled
reads fail. The service requests cancellation after 20 seconds or
during teardown. A blocked provider can ignore the signal. JNI checks
the bytes again before admitting the ordinary torrent import.

### Read-only torrent inbox

`Review torrents in a folder` creates a transient read-only review. It
does not persist a tree permission or disturb an existing payload grant.
The broker scans direct children under limits of eight queries, 64 rows,
eight valid previews and 8 MiB of input including rejected and duplicate
content. It rejects path-like display names and avoids repeated document
IDs when a provider ignores paging.

The storage-role preview returns payload size and privacy locally.
It contacts no peers or trackers. One active review expires after two
minutes. On approval, the broker rereads the exact selected document,
compares length and SHA-256 digest and transfers the matching bytes in
consecutive 16 KiB chunks. The service checks the binding and original
session revision before importing. A changed document, lost broker or
stale approval needs a fresh review. Approval consumes the broker
preview; a failed provider read or refused import requires a fresh
review before retrying.

The local scan or approval deadline is 30 seconds. Each transaction
retains its own client deadline. Closing the review retires its capability.
An already admitted import can still finish.

## Create and export metainfo

Protocol version 5 adds `beginCreation`, `creationStatus`,
`readCreation`, `finishCreation` and `cancelCreation`. The broker allows
two live jobs. Each belongs to a caller, generation, control endpoint
and token. The creation executor enumerates and hashes a source under
the provider lock. It checks the grant, job lifetime and cancellation at
provider boundaries. The router holds the grant lease and publishes
progress and results for the current service owner. A replaced broker
requires a new creation request.

A creation job has a 30-minute overall deadline. The watchdog checks
for stalls every five seconds, requests cancellation after 30 seconds
of inactivity and fences the affected job at 60 seconds. Terminal records
expire after 120 seconds. Creation uses its own job-scoped deadlines.
A provider that ignores cancellation can retain the I/O lock and delay
unrelated work. Canceling a job leaves unrelated payload handles intact.

### Creation input retention budgets

| Input | Bound |
|---|---|
| Source | 10,000 files, 64 GiB total source bytes |
| Paths | 8 MiB aggregate UTF-8 bytes for relative paths |
| Document IDs and URI text | A separate 8 MiB aggregate UTF-8 budget |
| Individual inputs | 8,192 UTF-8 bytes per path or document ID, 8,192 characters per URI and 255 UTF-8 bytes per name |
| Piece hashes | 5 MiB combined, including the final partial piece |
| Result | 8 MiB encoded metainfo. Read consecutive chunks of 1–16,384 bytes. |

Directories also count toward the retained text budget. Reject unpaired
UTF-16 surrogates. JNI independently bounds paths before copying byte
arrays or allocating native path data. A provider can allocate a cursor
row before the app can charge it.

`buildTorrentMetadataTiered` validates contiguous tracker tiers, bounded
comments and creator text, piece sizes and optional I2P web seeds.
The flat wrapper retains one tracker per tier. Private torrents require
a tracker and reject web seeds. Creating metainfo gives no authority
to seed the selected source.

### Export one output document

`prepareExport` issues a caller-bound capability for one URI, document
identity and length. Up to eight prepared tokens can live for 30 seconds.
`openExport` consumes an admitted token once before truncating the
verified output. The broker writes in 16 KiB chunks. Each transaction
has its own budget. Growth cannot exceed the declared length.
`finishExport` requires the exact size on success and attempts to
truncate a failed export to zero. Death or a lost commit reply can
leave a partial document. Inspect the output before retrying.

## Evidence and remaining coverage

Review the policy, transfer, admission, grant, creation and protocol JVM
tests alongside `TorrentDocumentReaderTest` and `TorrentControlTest`.
Native coverage must include cross-file verification, zero-length files,
pending writes, removal races and late grant retirement. Review
`PayloadMappingReview` and `RemovalAdmission` in
`tests/test-torrents-admission.cpp` together with
`TorrentDialogLifecycleTest` and `RouterControlOpTest`.
`TorrentSafBrokerContractTest`, `TorrentSafProviderCancellationTest`,
`TorrentSafCancellationWireTest`, `TorrentSafStorageTest` and
`TorrentMetadataJniTest` exercise different instrumentation boundaries.

The fault provider uses synthetic cache documents. A complete recovery
test needs a real persisted tree available to the broker across process
death. Exercise revocation during I/O, read-only regrant, a provider
ignoring cancellation, identity replacement, overlapping grants, storage
exhaustion and consent lost during a picker. Record the revision,
provider and Android API level. Use the
[storage comparison cases](testing.md#compare-android-storage-behavior)
to reproduce the different failures. The
[validation matrix](../maintainers/continuous-integration.md) separates emulator
evidence from physical device and third-party provider coverage.

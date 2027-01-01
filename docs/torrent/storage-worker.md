<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd isolated torrent payload storage.

Describes the implemented process, capability IPC and remaining isolation work.
-->
# Isolated payload storage

Status: implemented by static analysis; pending CI compilation and tests.

A torrent tunnel can request `isolatedstorage=true` on Linux or OpenBSD. Failure
to start, authorize or sandbox the requested worker prevents that torrent
service from starting. Payload IO failures never fall back to direct filesystem
writes. Windows currently rejects this backend. Android uses the separate
[SAF Binder backend](saf-storage.md), rather than this exec-ed backend.

The root must exist, be owned by the unprivileged service identity and not be
writable by group or others. Linux delegates a directory descriptor over the
private inherited channel and confines reads/writes with Landlock and seccomp.
OpenBSD follows the supervisor bootstrap below. Workers close inherited standard
descriptors and apply their own restrictions before processing payload requests.
These guarantees still require the prepared negative CI tests.

## OpenBSD supervised startup

Enable `privsep.enabled`, pledge and unveil. Provision existing directories
below the canonical data directory's `torrents` folder, owned by the worker
UID without group or world write access. Configure `privsep.torrentroots`
as up to eight comma-separated relative directory names. Each occurrence
reserves one worker. Use canonical absolute paths for torrent tunnels.
A missing or invalid requested reservation fails daemon startup.

For example, `privsep.torrentroots=media,media,.` provides one worker
for `torrents/media`, one explicit replacement and one for the entire
`torrents` directory. DHT persistence requests that last directory on
each start. A parent directory grants access to its subtree. Use only
disjoint sibling roots with DHT disabled for separate payload domains.
The empty default grants no torrent workers.

Before the first pledge, the daemon creates each detached worker with its
individual directory at fd4 and authenticates a descriptor-free setup
reply after worker confinement. After the creation barrier a tunnel can
consume only a channel matching its path, device and inode. It checks
liveness once under the same deadline. A lost channel cannot return to
the pool. Unused channels close at shutdown. Exhaustion blocks isolated
startup until the daemon restarts. No write is replayed automatically.

This uses typed UNIX seqpacket IPC. There is no post-pledge broker,
directory transfer, process creation or additional pledge promise.
The separate imsg adapter's record ceiling is unchanged.

## Typed operations

The `IP2P` envelope is version 8 (older frames remain readable and are rejected per-type when their minimum version is newer). Version 6 added the Linux direct network workers; version 7 adds the Unix fixed-router-file read family on the separate router-storage worker, not on torrent storage; version 8 adds the data-storage Sybil report list family (types 48/49) and enlarged private-input selector ceilings, still not on torrent storage. Torrent storage uses these
typed local message types: `ConfigureTorrentStorage=7`,
`TorrentStorageRequest=8`, `TorrentStorageReply=9`,
`SpawnTorrentStorage=10`, `TorrentStorageSupervisorReply=11`,
`ConfigureTorrentStorageSupervised=16` and the shared typed `Error=15`. These are not I2P wire messages. Linux configuration carries
one root descriptor and its bounded administrative path; OpenBSD inherits the
root at exec and uses descriptor-free configuration. Later messages must
not carry descriptors. Request IDs are monotonically increasing; the worker
rejects a duplicate/out-of-order request without executing it, and responses
must match the expected type and ID. Operation failures use a typed `Error`
reply with a bounded detail string; success uses the operation-specific reply.

| Operation | Authority and bounds |
|---|---|
| Register | Validated root-relative path, nominal length <=1 TiB, explicit create flag. At most 4096 open handles. |
| Read | Numeric handle, offset and length <=16 KiB; exact length required. Read registration creates nothing. |
| Write | Writable numeric handle, offset and <=16 KiB bytes; bounded by registered file length, durable acknowledgement after sync. |
| Release | Closes one numeric handle. |
| Promote | Root-relative staging/final paths and exact nominal length; regular owned files, no-clobber link/unlink with same-inode interruption recovery. |
| RecoverPromotion | Startup uses the same operands as Promote. Require the exact final name and its `.part` sibling to be the only two links to one owned, regular, exact-length file. Sync the destination directory, unlink only staging and sync its parent. Never create a link. Older workers refuse the appended operation. |
| Remove | Exact-length owned regular file, or an empty directory; no recursive deletion. |
| Metadata begin/chunk/commit/abort | At most 8 MiB with sequential <=16 KiB chunks and fsync/atomic replace/parent sync. Root `.torrent`/`.resume` or `.openi2pd-state/<40-lowercase-hex>.state`. Magnet records and `.openi2pd-state/catalog-v1` have a 16 KiB ceiling. |
| Supplemental catalog | Fixed leaf `.openi2pd-state/catalog-v1`. Versioned content uses the [local state catalog format](local-state.md#supplemental-tracker-catalog). Missing or unreadable records grant no extra trackers. |
| InboxNext | A byte selects visit (1) or close (0). The fixed `.openi2pd-state/inbox` cursor visits at most 32 entries. A visit returns one read-only numeric handle and size for a nonhidden, singly linked, owner-controlled regular `.torrent` of 1 byte to 8 MiB. Zero handle and length mean no candidate. Payload registration, promotion and deletion reject the state subtree. |
| Scratch | Empty request. Return one writable anonymous handle, up to 64 MiB, under the delegated root. At most one handle per worker. Reads, writes and release use existing operations. No name or descriptor crosses IPC. The limit binds to `MAX_PIECE_LENGTH`. |
| Capacity | Empty request. Return available space in whole MiB as a big-endian unsigned 64-bit value. An unavailable estimate is unknown. A successful check cannot reserve disk blocks or guarantee later writes. |
| Metadata remove | Same narrow administrative namespace, missing files are idempotent success. |
| Ping / Shutdown | Empty payload only. Ping proves liveness; Shutdown is the bounded stop request. `MetadataAbort` is the explicit cancellation verb for an in-progress metadata transaction. |

Registration walks components without following symlinks and rejects special
files, hardlinks and ownership violations. A read-only registration requires
an existing exact-length file and cannot create directories, resize or write.
Create/write registration preserves existing bytes and can extend a sparse
payload. Peer-originated messages never contain these administrative paths.
`TorrentFile` retains the storage-root identity separately from its per-torrent
root so multi-file offsets cannot resolve into a different torrent directory.

One client transaction is in flight per worker, with five-second bounded send
and receive waits. Timeout or malformed framing poisons the channel and stops
the child. Full piece buffers remain in the engine; transfers are chunked into
bounded IPC blocks. Existing SHA-1 piece verification is unchanged.

## Explicit remaining boundary

This is a real payload IO process, not complete privilege separation. Payload allocation/promotion/removal, metainfo, resume and administrative state
writes now use the worker in isolated mode. Router and DHT persistence still have
parent-side operations. Native reads and path inspection also remain in the parent. The daemon retains persistent-write authority. Networking/session
and verification workers, platform-complete backends and removal of all remaining
parent writes are required before claiming that no process combines networking
with persistent writes. The default in-process mode remains available while
this integration is pending CI; it is not described as isolated.

The delegated root is per tunnel, not per torrent. The opt-in worker limits
files to 1 TiB and open handles to 4096; larger engine-supported torrents can
fail registration and must not be described as supported by this backend.

Metadata transactions have a 30-second client budget checked between bounded
exchanges; failure aborts staging and never switches to parent writes. Eight
exclusive temporary slots in each metadata directory bound crash-orphan space
to 64 MiB per directory. Normal abort/disconnect cleans staging; repeated
SIGKILL can exhaust the slots and requires explicit orphan cleanup. Existing
unknown slots are never overwritten. Payload deletion iterates only metainfo
files then removes empty directories, preserving unrelated contents.

## DHT persistence

Isolated tunnels now attach DHT load/save callbacks to a worker authorized for
the existing datadir/torrents root. Flat54-byte NodeInfo records and filenames
are preserved, with an8MiB bound and rejection of truncated records before state
mutation. ReadMetadata pins a read-only regular-file handle and reads16KiB
blocks with a transaction budget. Default `.dht` names and up to16 exact
administratively authorized legacy flat names are supported. Authorization
never grants directories or internal staging/state names. Delegated failures
have no parent writer fallback. Nested or external administrative DHT paths
remain outside this flat capability and are rejected explicitly.

## OpenBSD reservation display

Status group T shows the free count, total and creation-order map.
In the local `storage.slots` field a plus marks an unclaimed channel
and a minus marks an irrevocably consumed one, including a failed
adoption. A zero free count requires a restart for new claims.
The field is absent while busy, after cleanup or without reservations.
It carries no paths. It does not certify that the worker is alive.

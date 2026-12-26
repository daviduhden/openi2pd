<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: architecture.

Documents project documentation.

-->

# Native torrent architecture

Status: **partial implementation by static analysis; pending CI compilation
and pending CI tests.** This
document describes the boundaries and current implementation. It is not a
claim that the multi-process separation is complete.

## Scope

The existing C++23 BitTorrent engine is retained. The former browser console
(`contrib/torrents/web/index.html`, `main.js`, `rpc.js` and its CSS) has been
removed. The native control path is:

```
BitTorrent engine (libi2pd_client/Torrents*)
        │  public typed snapshot/command facade
        ▼
TorrentsTunnel control facade (service-thread snapshots)
        │
        ▼
daemon TuiServer (bounded local UNIX IPC, peer UID check)
        │  I2PDTUI/1 typed line messages
        ▼
i2pd-tui (ncursesw presentation model)
```

There is no JavaScript interpreter, Node/V8/QuickJS dependency, generated
JavaScript, browser renderer or web administration page.

## Layers

| Layer | Responsibility | Do not do |
|---|---|---|
| Engine | Bencode, torrent state, pieces, peers, trackers, DHT, I2P streams | Expose raw pointers/internal structs to the TUI |
| Control facade | Immutable snapshots, validated commands, bounded waits | Read mutable engine state from the IPC thread |
| Persistence | `.torrent`, `.part`, `.resume`, configured torrent directory | Accept arbitrary paths from the TUI |
| TUI IPC | Framed requests/responses, limits, local UID authorization | Dependency on HTTP/JSON-RPC |
| Presentation | ncursesw list/details/dialogs/formatting | Open peer connections or files directly |

The TUI receives only bounded scalar/record data. It never receives keys,
private identity material, file descriptors, raw storage paths, or a pointer
into the engine.

## Engine reuse

The following existing behavior is preserved rather than reimplemented:

- v1/hybrid torrent metadata and info-hash validation.
- Piece scheduling, block requests, SHA-1 verification, `.part` files and
  resume bitfields.
- I2P stream peer connections, I2P PEX/DHT extensions and UDP tracker
  datagrams over I2P.
- Tracker request scheduling (`flat` default or opt-in BEP 12 `ordered`
  tiers with optional open trackers), validated tracker-to-local-DHT peer
  seeding (at most 36 deterministic hashes on the service thread, with
  private/stopped/removed filtering and no persisted DHT format change),
  DHT peer discovery and session statistics.
- Transmission-compatible JSON-RPC operations (kept separately optional).

The browser console's presentation logic has been mapped to native
operations: table refresh, progress/status formatting, details, add
file/magnet, pause/resume/reannounce/delete, session stats and DHT stats. The
engine already performs the actual transfers; only browser-specific state and
DOM rendering are discarded.

## Snapshot model

The control facade defines immutable values for torrents, files, peers,
trackers, session counters and DHT counters (see
`libi2pd_client/TorrentsControl.h`). A snapshot is built on the torrents
service thread and returned through a bounded wait so the IPC thread does not
race mutable engine fields. Commands are queued to the same thread and return
an accepted/error result; completion is observed by the next snapshot.

## Process separation (staged)

The daemon still owns network, session control and persistent state; the
torrent TUI therefore uses a typed control API. Network/control and storage
callbacks run on distinct Asio execution domains, startup scans and all file
access are posted to storage, and the network thread performs only lexical path
checks. On Linux and OpenBSD an opt-in isolated payload storage worker handles
TorrentFile reads/writes, allocation, promotion, removal and metainfo/resume/
settings persistence when `isolatedstorage=true`; no fallback to parent writes
is used on worker failure. However, the requested OS-level invariant ("no
process can both connect to peers and write persistent storage") is **not yet
achieved** globally or for torrent network/session state. It depends on the
remaining process/worker work (`PRIVSEP-006`/`007` and `TORRENT-IPC-003`).

The intended split is:

1. Network worker: I2P streams/datagrams, peer protocol, piece receipt.
2. Storage worker: allowlisted read/write/rename/delete operations under the
   configured download root, never arbitrary paths.
3. Router core/control worker: torrent session state and validated commands.
4. Administrative endpoint: TUI/IPC only, with bounded queues and backpressure.

Until the network/session and remaining persistence boundaries exist and are
tested, the monolithic path must be stated as a residual risk rather than
presented as globally privilege-separated.

## Non-goals

- Reimplementing the transfer engine from scratch.
- Browser UI compatibility or HTML/JS export.
- Clearnet tracker/peer/DHT fallback.
- TUI direct filesystem or peer access.
- HTTP/JSON-RPC as the TUI transport.

## I2PSnark continuation

See [functional and protocol matrices](snark-compatibility.md) for exact scope.
Android now enables the bundled engine and a Material Views torrent panel using
private Binder control and bounded JNI dispatch in the router process.
Network/storage/verification workers and negative capability tests
are still required before claiming operating-system privilege separation.

Tracker edits require paused public torrents with complete metadata and
loaded settings. The TUI and Android use the revision-bound
[`TORRENT-TRACKER-EDIT` command](ipc.md#paused-torrent-tracker-administration).
The service prepares a candidate membership, reserves its registry slots
and queues immutable metainfo bytes for storage. The existing membership
remains active until storage confirms replacement. An edit can therefore
reach the registry limit even if its final membership would fit. Released
non-common slots are reusable once their last reference is gone. Slot
numbers of surviving trackers remain stable. Explicit tracker lists,
including an empty list, survive persistence without changing the original
info bytes. Editing tiers and the primary URL does not change the announce
scheduler.

## Current process and native UI increment

The [storage worker](storage-worker.md) is a real exec-ed process connected to
payload reads/writes when `isolatedstorage=true` is configured. This opt-in
path requires an unprivileged identity and a private, owned root; requested
backend failure stops that torrent service and never falls back to direct
payload IO. Allocation, promotion, exact removal, metainfo/resume/settings
replacement and fixed DHT/router files are delegated to the storage worker
when configured. The parent still owns network/session work, most client
state and global privilege separation; the Windows backend and full
network/router/verifier split remain pending.

[Local state version 1](local-state.md) documents pause, priorities and comment
persistence. Desktop priority/comment operations and advanced creation are now
connected over IPC. Android adds creation/export from SAF documents and trees,
with native v1 serialization, cancellation and progress. SAF tree payload download/seeding is connected through the shared
TorrentPayloadStorage interface and a separate-process Binder/JNI broker; see
[SAF storage](saf-storage.md). Provider/device coverage and transparent recovery
remain pending. All new paths are pending
manual CI compilation and tests.

## Recovery and current capability boundary

SAF Binder recovery uses logical local capabilities, generation/death fencing,
bounded backoff and cancellation outside data locks. Ambiguous writes are not
replayed. See [SAF storage](saf-storage.md). Native isolated torrent lifecycle
now delegates allocation, promotion, exact-file deletion, metainfo/resume and
settings persistence; no fallback writer is used on a worker error.

| Process | External network | Persistent writes | Current status |
|---|---|---|---|
| Native torrent storage worker | Denied by role sandbox | Delegated root only | Implemented statically; pending negative CI tests. |
| Android SAF broker | Native socket operations denied | Persisted document authority | Implemented statically; provider/device validation pending. |
| OpenBSD storage supervisor | Denied | Denied | Root-read/process/socket-handoff authority only; pending CI. |
| Router/engine parent | Present | Still present | Global invariant is NOT achieved. |
| Document provider | Outside project control | Provider controlled | Explicit trust boundary, may use its own network. |

The parent still persists router keys/configuration, netDb and DHT state. Moving
selected torrent operations does not establish global privilege separation.
Transport/network, router state, verifier and administrative process boundaries
remain implementation work, alongside cross-platform negative capability tests.

The next increment delegates isolated DHT persistence as well as the four fixed
router state files through [router storage](router-storage.md). This removes
those write paths, including initial identity creation when the option is
requested. NetDb/profile/config/client persistence and enforcement of the global
network-versus-persistent-write boundary remain implementation work. SAF export
and exact-document deletion are now broker operations.

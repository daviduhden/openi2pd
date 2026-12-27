<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Native torrent architecture

A torrent tunnel owns a BitTorrent session inside the router. The
desktop and Android clients issue commands and read snapshots. The
session owns the peer connections, decides which pieces to request
and coordinates verified writes. For setup, see [sharing files](../user-guide/torrents.md).
For the Java comparison, see [I2PSnark compatibility](snark-compatibility.md).

## Control paths

| Client | Request path | Access boundary |
|---|---|---|
| Unix `i2pd-tui` | ncursesw → local socket → daemon `TuiServer` | Socket permissions and matching effective UID |
| [Windows console](../TUI-WINDOWS.md) | Console → local named pipe → daemon | Pipe access policy for the local account |
| Android | Material Views → private Binder interface → router service → JNI | Same application UID across processes |

The desktop endpoints share the [I2PDTUI/1 protocol](ipc.md) and
`daemon/TuiServerCommon.cpp`. The terminal does not open torrent payload
files or connect to peers. An optional Transmission-compatible JSON-RPC
listener has its own access policy. Both desktop clients work without it.

## Snapshot model

`libi2pd_client/TorrentsControl.h` defines values for transfers, files,
peers, trackers, sessions and DHT counters. The session service thread
builds the snapshot. A bounded wait gives the caller a result or an error
without handing out a pointer to a mutable torrent. When a command only
acknowledges admission, refresh the snapshot to learn the outcome. A
timeout alone leaves the result unknown. Check the revision again before
applying changes to a [paged collection](ipc.md#collection-pages).

## Metadata and discovery

The engine reads v1 and hybrid metainfo, checks the info hash and
schedules block requests. It uses I2P streams for peers and I2P
datagrams for UDP trackers. Peer exchange and DHT discovery remain
inside I2P. The default tracker policy is `flat`. The optional
`ordered` policy uses BEP 12 tiers. Tracker replies may supply up to
36 destination hashes to the local DHT on the service thread. Private,
stopped and removed torrents are excluded from this path.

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

## Piece storage and recovery

A completed piece must pass its SHA-1 check. A pending write withholds
the piece from serving and availability announcements. A failed write
invalidates that piece. During recovery, distinguish a selected set of
completed files from the complete swarm payload. Review `.part` files,
resume bitfields and [local administration state](local-state.md)
together. Local priorities, pause state, comments and pending magnets
are separate from the shared info dictionary.

| Storage choice | Owner and failure handling |
|---|---|
| Default native directory | The router owns the files. A separate disk execution queue keeps blocking work away from session updates. Both queues run in the same process. |
| Linux or OpenBSD with `isolatedstorage=true` | A [storage worker](storage-worker.md) handles allocation, read/write, promotion, exact removal and metadata replacement under an authorized root. If the worker cannot start, the session cannot fall back to direct writes. OpenBSD requires preallocated worker slots, including the root for delegated DHT state. |
| Android document tree | A [SAF broker](saf-storage.md) uses persisted document grants and generation-bound handles. After a disconnect, wait for the old writer to retire. Never replay a write with an unknown outcome. A document provider can have its own network access. |

The dedicated [router storage worker](router-storage.md) serves four
fixed router files independently of torrent storage. Enabling one
backend does not delegate every write. The router process still has
network and persistence authority. Android process separation also
retains a shared app UID. Review the [capability matrix](../security/process-capabilities.md)
and [test cases](testing.md) before attributing guarantees to a platform.

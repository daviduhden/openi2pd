<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: security.

Documents project documentation.

-->

# Torrent security review

Status: **static review and hardening implemented; dynamic/fuzz/device tests
pending.** The torrent engine, network/session state and control remain in the
daemon process. An opt-in isolated payload storage worker exists on Linux and
OpenBSD, but the complete network/storage/verifier split is not implemented, so
this document distinguishes implemented controls from residual risk.

## Removed browser surface

- `contrib/torrents/web/index.html`, `main.js`, `rpc.js` and their CSS were
  deleted.
- The RPC server no longer serves files, HTML, CSS, JavaScript or `OPTIONS`
  preflight responses. Non-POST methods return `405`.
- There is no `web` tunnel option or `HandleWeb` code path.
- The ncurses TUI uses the local `I2PDTUI/1` socket, not HTTP/JSON-RPC.

## Bencode and torrent parsing

`libi2pd_client/Torrents.cpp` now enforces:

- exact byte-string/integer syntax, no leading zeroes, negative zero or
  trailing bytes after the top-level dictionary;
- bounded dictionary depth, key count and list item count;
- exact piece-hash count vs. total length/piece length, piece-count and
  piece-size caps;
- mutual exclusion of `length` and `files`, file-count and total-size caps;
- safe path components: no empty/`.`/`..`, absolute paths, separators, NUL,
  control characters, overlong components or duplicate/colliding file paths;
- valid UTF-8 bytes are preserved; unsafe bytes are rejected or sanitized.
  Windows converts metainfo components explicitly from UTF-8 to UTF-16 for
  native paths and renders generic names back as UTF-8 instead of using the
  host ANSI code page; failed conversion is rejected.

Tests in `tests/test-torrent-bencode.cpp` cover malformed/truncated metadata,
depth/bounds, traversal/absolute paths, duplicate/colliding paths, oversized
values and valid v1 single/multi-file metadata. They are deterministic and do
not need I2P network access.

## Filesystem containment

`TorrentsTunnel::IsContainedPath` checks lexical containment under
`torrentsdir`, rejects symlink metadata and non-directory intermediates.
`IsSafeRelativePath` rejects empty, absolute, `.`/`..`, root and NUL components.
The network/control thread uses only the purely lexical
`IsPathLexicallyWithinRoot`; the dedicated storage execution domain rechecks
with `IsPathWithinRoot` and the anchored no-follow helpers before any file is
opened, created, renamed or deleted.
Downloads, resume files, `.torrent` input and delete-local-data are rechecked
before use; delete-local-data remains an explicit command and requires a typed
TUI confirmation.

Open, create, read and write operations use anchored directory descriptors on
POSIX: `OpenNoFollowAt` walks every component below the trusted root with
`openat(O_NOFOLLOW)`, `CreateDirectoriesWithinRootNoFollow` uses
`mkdirat`/`openat`, and `TorrentFile` uses `pread`/`pwrite` with exact bounds.
This removes the ordinary symlink-leaf and intermediate-symlink redirects and
rejects FIFOs/devices. `SetTorrentPathWithinRoot` validates the sanitized
torrent root before it enters the session map. The `TORRENT-ADD-FILE` control
path reads the selected `.torrent` through the tunnel's dedicated disk service;
the network service thread only waits for a bounded result. That path is
user-selected and read-only: it may point outside `torrentsdir`, but it is
restricted to an existing regular non-symlink `.torrent` file, the read is
bounded, and a same-UID administrator can already read that file. It can never
be used as a write, delete or directory-enumeration primitive.

Residual risk: a same-UID attacker with write access to the download tree can
still race path checks, `rename`/`remove_all` and Windows pre-open checks;
hard links are not distinguishable portably. The resume writer now anchors
replacement at the torrent's parent directory and rejects spare-bit or
short bitfields, but the daemon still requires a non-shared/trusted torrent
directory and does not claim immunity to a same-UID TOCTOU attacker.

## I2P-only operation

The torrent engine is the existing I2P implementation:

- peers are I2P stream destinations; tracker HTTP and UDP datagrams go through
  I2P destinations;
- `IsI2PTrackerHost` accepts only well-formed `.i2p` hosts (case-insensitive,
  no port, credentials, separators or trailing dot); the tunnel constructor,
  `AddTracker`, `RequestTracker` and RPC `trackerAdd` all use it, and
  `CreateStream` resolves only I2P AddressBook destinations;
- clearnet/malformed announce URLs in `.torrent` metadata or magnets are
  stripped before the torrent enters the session and before the `.torrent` is
  persisted, so they cannot become a future tracker;
- DHT extensions and peer discovery are I2P-specific;
- no clearnet tracker/peer/DNS fallback was added;
- no public host IP address is advertised by the torrent control layer;
- the control snapshot exposes no keys or private identity material.

The static review found no new direct TCP/UDP or DNS path in the torrent code.
This must still be verified dynamically with traffic capture and a hostile
tracker/peer fixture.

## Peer/protocol and transfer integrity

Existing engine checks remain in force: bounded receive buffers, message
lengths, handshake/idle timeouts, piece SHA-1 verification, block request
bounds, resume-bitfield application and bounded connection queues. A malformed
peer message is rejected by the existing parser; the new control layer does not
bypass it. Fuzzing and TSan/ASan runs remain pending.

## Optional JSON-RPC

The Transmission-compatible RPC is retained as a separate compatibility surface,
not as the TUI transport:

- `rpcport` defaults to `0` (disabled);
- `rpcaddress` must be loopback (`127.0.0.1`/`::1`); non-loopback bind attempts
  are rejected before the acceptor is created;
- POST + `application/json` only, bounded body (32 MiB) and metadata (24 MiB);
- at most 16 accepted sessions, 8 KiB headers, and cancellable 30-second
  read/write timers; Stop closes admission, joins the worker, closes accepted
  sockets and drains canceled completions before restart;
- callbacks retain internal state rather than borrowing the server; route
  replacement publishes the weak tunnel and authentication together, and
  request handling takes one consistent route snapshot;
- no wildcard CORS or browser preflight; `Cache-Control: no-store`;
- Basic authentication if configured, constant-time comparison, bounded
  credentials; authentication is optional only because the listener is local;
- torrent IDs, tracker lists and magnet/metainfo inputs are validated;
- metainfo/magnet additions are marshalled to the torrents service thread
  (`AddTorrentFromRpc`/`AddMagnetFromRpc`) with a bounded wait, instead of
  mutating the session from an HTTP I/O thread;
- the same validated engine operations are used as the native TUI.

The RPC lifecycle changes and focused cap/stop/restart/destruction regressions
are implemented statically, pending manual CI. Timers run on the RPC executor:
existing synchronous engine-service waits can delay their dispatch and Stop.
The timers therefore do not establish a hard wall-clock shutdown bound while
an engine operation is in progress; asynchronous engine completions remain
follow-up work.

Documented incompatibility: a client that relied on the removed web files, on
CORS, on non-loopback binding, or on `application/x-www-form-urlencoded` must
be updated. Transmission-compatible JSON-RPC method names/fields are otherwise
preserved where the engine supports them.

## Privilege separation

The control API is typed and bounded. Torrent network work is dispatched on the
tunnel service, while directory scans, file reads, creation, resume and
deletion are dispatched on the dedicated storage service; `TORRENT-ADD-FILE`
uses the bounded storage-service read. Startup enumeration and reads also run
on storage, and the network service uses only lexical path checks. The daemon
still combines both services in one process, so `TORRENT-IPC-003` /
`PRIVSEP-006`/`007` remain open. The execution-domain separation is implemented
in-process, but the OS-level invariant "no process both connects to peers and
writes persistent storage" is **not** satisfied for torrents yet; do not treat
this document as a privilege-separation completion claim.

## Pending validation

- ASan/UBSan/TSan and fuzzing with malformed bencode/peer messages.
- Symlink/TOCTOU and permission tests on Linux and OpenBSD; the deterministic
  lexical/symlink cases in `test-torrents-security` are prepared but not executed.
- Traffic-capture test proving no clearnet DNS/TCP/UDP.
- RPC auth/loopback/body-limit integration test and a real Transmission client.
- TUI delete confirmation and path-containment tests.

RPC metainfo fields `comment` and `creator` are copied into owning JSON
strings on the torrent executor. They describe the metainfo itself, separate
from peer comment/rating exchange. Missing values remain empty. The prepared
loopback regression includes escaped text and absent values; manual CI remains
pending, and no wire or persisted format was changed.

### Cold upload admission and cancellation

Peer upload admission accounts queued requests, disk loads and active sends
before dispatch. CANCEL revokes publication while retaining the physical
read's reservation until its callbacks retire. Process-wide count and scratch
byte reservations survive peer removal, so reconnect/cancel cycles cannot
create an unbounded backlog. Their shared budget owner outlives every ticket;
logical removal is not permission to reuse capacity still held by queued work.

Cold reads validate exact full-piece fragment coverage and hash private scratch
before returning a requested block. Only fully verified scratch can warm the
existing piece cache under its epoch/mutex guards; failed or canceled reads
leave earlier cache data intact. Warming avoids rereading a whole piece per
wire block. Scratch reservations do not bound all cached pieces.

Download endgame uses up to four live holders of a block when at most
eight selected pieces remain. The service charges every redundant request
to the admission budget. This can increase traffic and reveal correlated
interest to peers already in the swarm. No new discovery, IPC authority
or persisted peer data is involved. Application requires an exact live
wire tuple and checks the piece epoch under its mutex. A valid winner
retires rival requests before CANCEL submission. Ambiguous sibling
writes disable further requests until the keep-alive sweep closes that
connection. Legacy peers have no terminal cancellation reply. Reusing an
identical tuple on such a connection cannot distinguish delayed bytes
from a later response, so whole-piece verification remains essential.

The implementation advertises no upload Allowed Fast set. A locally choked
legacy request is ignored; a negotiated Fast request is rejected. Exact
CANCEL for queued/loading work emits a Fast rejection once, while a wire frame
already in flight is not interrupted. References: [BEP 3](https://www.bittorrent.org/beps/bep_0003.html)
and [BEP 6](https://www.bittorrent.org/beps/bep_0006.html). Source and focused
scheduler/storage regressions are prepared; live wire/cancellation and
sanitizer validation remain pending manual CI.

The serving limits are 32 queued/load/send requests per peer and six active
sends/loads. Process-wide tickets reserve at most 1200 physical jobs and
64 MiB of conservative full-piece scratch, including canceled work from
removed peers. A maximum legal piece (64 MiB, matching Java I2PSnark's
`MAX_PIECE_SIZE`) still fits when capacity is free.
Capacity refusal uses the legacy peer retry timeout or negotiated Fast reject,
not an immediate retry loop. These bounds cover temporary serving work;
verified caches retained after ticket destruction use existing eviction policy.
Close revokes ledger admission synchronously, but does not interrupt a provider
call or cached send already admitted. Cached-send sending state has scope
cleanup across allocation/submission failure. All SHA1 call sites in the
native torrent unit now reject provider failure before trusting the output.

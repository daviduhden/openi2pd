<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: snark compatibility.

Documents project documentation.

-->

<!-- Copyright (c) 2026, David Uhden Collado -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->
# I2PSnark compatibility inventory

## Outgoing request cancellation continuation (2026-11-14)

Implemented / static; Pending CI compilation / Pending CI tests.
[BEP 3](https://www.bittorrent.org/beps/bep_0003.html) CANCEL is emitted as a
17-byte frame through the normal peer writer. Expiry and explicit retirement
notify once; closing/disconnected/stopped/removed peers remain silent.
[BEP 6](https://www.bittorrent.org/beps/bep_0006.html) Fast cancellation retains
bounded exact-tuple authority until Piece/Reject, and Fast choke keeps pending
requests. Reject requires its exact 12-byte payload and matching length.
A missing terminal reply closes the peer after another existing request window.

Piece selection now returns an epoch-bearing lease under the selection mutex.
Request/batch guards release local leases if admission fails before submission;
a thrown writer after submission cannot prove rollback. Canceled Piece replies
do not apply data/statistics or release another peer's successor lease.
The prepared test observes production WriteToStream bytes and state through a
private observer, not a live Java connection. Strict unsolicited
Fast-message closure and differential Java validation remain pending;
outgoing CANCEL and bounded metadata request/upload/reject accounting are
implemented statically.

Existing bounded magnet recovery and eight-uploader rotation were verified in
source during reconnaissance and are not reimplemented. Trusted TUI comment
labels already use four-language catalogs; arbitrary peer text is not translated.

Status: **implemented by static analysis where specified; pending CI
compilation and pending CI tests**. This is a source inventory, not a claim of
complete parity, live interoperability, or operating-system privilege separation.
No build, test, Java peer, Android device, public-network or sanitizer run
validates this revision.

## Reference and provenance

The current official I2P Java comparison target is `i2p-2.14.1` (peeled
commit `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`, release published
2026-11-06). The Snark source matrix below was audited against official
I2P Java `i2p-2.14.0`, peeled commit
`3c98503c5f14efe7bdd783528ba7f621f12d8081` (tag object
`9db233ed7241599eba76f29b8c334eaaf3db2e87`), at
[`apps/i2psnark/java/src/org/klomp/snark`](https://github.com/i2p/i2p.i2p/tree/i2p-2.14.0/apps/i2psnark/java/src/org/klomp/snark),
and retains that historical provenance. It has not been re-audited against
2.14.1; no complete 2.14.0/2.14.1 compatibility claim follows from a tag pin.

The historical source audit used I2P Java `i2p-2.13.0`, commit
`9134f808337b401e8e53c73734c81fab04280c9d`, under
[`apps/i2psnark/java/src/org/klomp/snark`](https://github.com/i2p/i2p.i2p/tree/i2p-2.13.0/apps/i2psnark/java/src/org/klomp/snark).
`/tmp/i2pjava` initially contained transport/SAM excerpts, not a complete Snark
checkout. Missing reference files were fetched explicitly from that tag for
read-only source inspection. They are not distributed with openi2pd.

On 2026-10-19, master HEAD was `8416c8771d9c62c24ac753706cd1746ad24d7ff3`
(197 commits ahead of the historical 2.13.0 reference). The comparison API also
shows new experimental `v2/` files; their presence is not evidence of complete
BEP 52 support. `master` versions of `dht/KRPC.java`, `dht/NodeInfo.java` and
`MetaInfo.java` were also inspected. This comparison covers these files only;
it is not a full review of every post-release Snark change. NodeInfo's compact
format is unchanged. KRPC changes include sorted outgoing dictionaries,
set-based lookup bookkeeping and Datagram1 compression policy. C++ dictionary
encoding already sorts keys. The inspected 2.13.0 and historical master
MetaInfo parsers both require v1 piece hashes; that master snapshot still has
BEP 52 implementation TODOs.

Directory `COPYING` points to the GPLv2 license. Individual `Comment.java`
and `CommentSet.java` declare public domain; licensing must be checked per file.
Java Snark sources include GPLv2 notices and file-specific provenance, including
relicensed zzzot-derived DHT code. They must not be copied into BSD project
sources. This work uses independent C++ implementations and source-derived
behavioral descriptions. No Java implementation is embedded or translated.
Any future code import requires a separate file-level license/provenance review;
being a protocol reference does not grant a BSD relicensing right.

## Functional matrix

Java paths below are relative to the reference directory. C++ paths are relative
to the repository. “Present” means source exists and still requires manual CI.
“Pending” remains an open implementation obligation.

| Capability | Java reference | C++ / native reference | Current coverage and remaining work |
|---|---|---|---|
| Torrent/session administration | `SnarkManager`, `Snark`, `PeerCoordinator` | `TorrentsTunnel.*`, `TorrentsControl.*` | Present: add, start/stop, explicit pause/resume, remove, bulk operations, snapshots; advanced queue policy pending. |
| `.torrent` import | `MetaInfo`, `SnarkManager` | `Torrent::Parse*`, `ReadTorrentFileBounded`, tunnel AddFile control | Present: bounded input, metadata and file-layout validation; malformed corpus and Java exchange pending. |
| Magnet import/share | `MagnetURI`, `MagnetState`, `ExtensionHandler.handleMetadata` | `ParseTorrentMagnet`, `BuildTorrentMagnet`, torrent metadata extension handlers | Present: btih hex/base32, display name, optional `&xl=<total>` and tracker validation, BEP 9 metadata. The Android share validator accepts only the daemon's minimal public magnet shape (optional `dn` and matching `xl`; no tracker hints) and does not duplicate `xl` when building the preview. Complete interoperability pending. |
| Torrent creation | `Storage`, `MetaInfo` construction, manager creation operations | `TorrentsCreator.*`, `Torrent::CreateV1`, service creation jobs | Implemented by static analysis: anchored directory traversal, streaming cross-file SHA-1, canonical v1 metainfo, automatic/explicit piece size, tracker tiers/private flag, automatic creation date, optional bounded comment/created-by through TORRENT-CREATE-V2 and optional BEP 19 web seeds through TORRENT-CREATE-V3 (V1/V2 stay compatible), cancellation and byte/file progress. Public creation accepts up to 32 distinct 1..2,048-byte I2P HTTP web-seed URLs whose encoded `url-list` fits the 16 KiB top-level-extra cap; private creation rejects non-empty seeds, and the list is emitted once and preserved across rewrites. TUI n/N/K and Android private-root creation are connected, including explicit options and separate engine cancellation; Android private-root creation sends V3 with optional comment/created-by/web seeds, and SAF creation carries validated metadata, contiguous tracker tiers and optional seeds through the closed v3 CREATE envelope and tiered JNI `buildTorrentMetadataTiered` boundary (legacy flat/v1/v2 remains one tracker per tier) with the automatic creation date; SAF provider hashing runs as an AIDL v5 broker creation job while RouterService only holds the temporary grant lease and epoch-fenced polling/progress callbacks. SAF creates and exports metainfo through native CreateV1; SAF source seeding is still pending. A public creation with no trackers now inherits the tunnel's common endpoints instead of setting an explicit empty list; a private creation without any tracker is rejected before hashing. |
| Trackers | `TrackerClient`, `SnarkManager`, `MetaInfo` | `TorrentsTunnel::AddTracker`, tracker request handlers, tracker snapshots | Multiple I2P trackers and announce lifecycle present; t/T add/remove paused-torrent trackers through typed IPC, preserving infohash and queuing persistence. Explicit lists override common trackers, including an explicitly empty list. A primary `announce` outside a non-empty `announce-list` is normalized into tier 0. Private torrents keep a fixed tracker list and reject admin mutation; private announces contact only the primary `announce` URL and ignore `announce-list`, matching Java `TrackerClient`. Tracker snapshots expose the tier (`-1` common). Announce parameters are appended to any pre-existing tracker query string (preserving passkeys and other parameters), and initial discovery announces `event=started`. HTTP tracker connections default to port 80 at the connection site and include an explicit URL port in the `Host` header without rewriting the stored URL; UDP tracker connections default to port 6969. Malformed, oversized, transport-failed and non-200 responses are failures with bounded error text and a short retry ladder capped at 30 minutes; a tracker-advertised `interval` is floored at 15 minutes and raised to a larger `min interval`, and a success without an interval re-bases at that floor. A dispatched request no longer overwrites the failure ladder with the advertised interval. HTTP announces are single-flight per `(torrent, slot)`, capped at 16 concurrent requests. The connect/header phase has a 45-second deadline (5 seconds for a fast stopped announce); after headers arrive, the response body uses a 60-second inactivity deadline reset by each received chunk rather than a fixed total-body timeout, with bounded parser/header limits. UDP BEP 15 transactions use a 15-second default resend timeout doubled per consecutive failure up to 120 seconds, at most three resends, a 60-second overall budget with 45 seconds reserved for connect, and a 5-second fast stopped budget. Retransmissions reuse the exact transaction ID and payload bytes; stale replies and deadlines retire without rearming. An optional BEP 15 response lifetime (16-bit seconds) overrides the local 60-second default, including shorter values. A connect timeout or error clears the BEP 15 connection ID, an announce timeout preserves a still-valid connection ID, a response success resets the failure ladder, and a remote error invalidates the connection. Dispatch failure returns false and records a tracker failure so the retry ladder advances instead of reporting success. Tracker registry slots are reference counted, reused lowest-free-first and never renumbered, so removed torrents release capacity without moving another torrent's statistics; configured common slots are never recycled. Tracker peer lists expire after max(2*interval, 30 min), capped at two hours. Datagram tracker transactions avoid ID collisions and validate the local reply port. Public torrents announce every eligible tracker in the default `flat` policy (Java 2.14.1 behavior); opt-in `trackerpolicy=ordered` adds a deterministic BEP 12 extension with active-tier dispatch, healthy-tier suppression, monotonic tier failure and reset on edit/remove/stop/restart, while private torrents remain primary-only. `opentrackers` defaults false and only opts validated public explicit-tracker torrents into configured/common trackers (never unresolved magnets or private torrents). Validated successful public HTTP/UDP responses seed at most 36 tracker peer hashes into the local I2P DHT record on the service thread, preserving TTL/purge/private suppression and the persisted DHT format. |
| Download and seed | `PeerState`, `PeerCoordinator`, `Storage` | `Torrent`, `Peer`, `TorrentsTunnel` | Native piece transfer, choke/request handling and seeding present. Accepted blocks refresh piece activity, avoiding the 22-second inactivity reset during a slow multi-megabyte piece, and each connection now releases its own outstanding block claims on legacy choke, keep-alive reset, exact reject or disconnect (Fast choke retains request authority) instead of leaking them until the inactivity sweep. A per-request 60-second deadline releases a stalled outbound block before the 95-second blanket keep-alive release, so one unresponsive peer cannot pin the pipeline. Peer/torrent transfer counters charge the real block length (including a short final block), and an idle peer's reported rate decays instead of keeping its last burst. Peer inactivity now matches Java `PeerCoordinator`: 240 s (`MAX_SEED_INACTIVE`) only for a remote seed we are not interested in, otherwise 480 s (`MAX_INACTIVE`), with both send and receive activity required and strict `>` expiry. A hash mismatch charges the connection that completed the piece; three charges disconnect it (bounded best-effort accounting, not a persisted ban). Legacy BEP 5 PORT message type 9 is handled as exactly two big-endian bytes in 1..65534, and only on an established authenticated non-private connection with DHT support; it shares the DHT hint throttle before issuing a DHT ping query. Selected completion stops peer dialing after the wanted set is verified. Session upload grants and bounded endgame scheduling are implemented statically. Peer blame, recovery tests and Java peer exchange remain pending. |
| Files and priorities | `Storage`, `PeerCoordinator` | `Torrent::SetFilePriority`, selected-byte accounting, `TorrentsState.*`, native controls | Implemented by static analysis: skip/normal/high, max selected priority for shared pieces, priority then rarity scheduling, dynamic refresh and persisted preferences. TUI f and Android dialogs connected. Local completion and promotion are selected-file based: a skipped file no longer prevents `Seeding`, selected files with every backing piece verified are promoted individually, and unselected `.part` files remain untouched. Per-file progress now uses the same complete+verified+not-saving rule as promotion, so a downloaded-but-unhashed or still-saving piece cannot report a finished file. Tracker `left` and `event=completed` are deliberately whole-torrent (Java `TrackerClient`): a partially selected torrent reports its missing bytes and never claims completion. `GetFullLeft()` supplies that accounting. Force recheck for a paused torrent is exposed as `TORRENT-RECHECK`/`V`/Android and hashes all pieces, including an incomplete bitmap-lost `.part`. Metainfo comment/created-by editing is exposed through `TORRENT-META-COMMENT`/`TORRENT-META-CREATED-BY` (TUI e/E, Android metadata dialog). A failed payload write now publishes `eTorrentErrorFilesystem` and suppresses announce/serving until a later verified write clears it. |
| Integrity and incomplete resume | `Storage`, `BitField` | torrent piece verification, torrent loading/storage domain | SHA-1 piece validation and existing-data checks present. Resume bitfields now require exactly `ceil(pieces/8)` bytes with zero padding; short/spare-bit files are discarded. Native resume replacement is atomic and removes a stale bitmap when no piece or every piece is complete. Startup hashes every piece fully backed by an existing final or `.part` file, so a mixed final/missing restart does not re-download intact files. Explicit recheck hashes all pieces, including incomplete `.part` ranges. Pending writes remain withheld from HAVE/serving. Crash/failure injection and partial-piece differential tests remain pending. |
| Statistics | `Peer`, `PeerCoordinator`, `Snark` | `TorrentInfo`, `TorrentPeerInfo`, `TorrentSessionInfo` | Torrent/peer progress, rates, transfer totals and state present; exact accounting semantics need differential review. |
| Limits | `BandwidthManager`, `Storage`, utility configuration, peer coordinator | `TransferBudget`, `TransferOrder`, `TorrentsTunnel::RunTransfers`, `Torrents.h` | Per-session payload admission and uploader cap implemented statically. Torrent metadata limits match Java `Storage` constants (64 MiB piece, 65536 pieces, 4 TiB total), while the eager per-block status budget keeps a stricter effective payload ceiling; the legacy BEP 27 byte-string `private` marker is accepted in the 0/1 domain. BEP 9 peer metadata has its distinct Java-aligned ceiling of 1,638,400 bytes; local metainfo parsing, import, creation, HTTP metadata fetch and persistence retain the separate 8 MiB ceiling, and metadata exchange neither advertises nor accepts a size above the peer cap. Saved UI changes and live validation remain pending; the metadata bounds above are static until CI. |
| Errors and state | `SnarkManager`, `Storage`, configuration persistence | `TorrentsState.*`, admin state loading/writing and bounded control facade | Versioned local stopped/priorities/comments state uses immutable snapshots and atomic no-follow replacement; startup gates announces until settings load. Bulk controls now respect pending state. Crash/failure injection and full magnet/session queue recovery remain pending. |
| DHT | `dht/KRPC`, `DHTNodes`, `DHTTracker`, `NodeInfo`, `Token`, `MsgID` | `TorrentsDHT.*` | Global XOR nearest nodes, empty opaque token presence, seed/noseed filtering, raw reply-port binding, per-origin budgets, bounded attempts and immediate correlated KRPC errors are implemented by static analysis. The rendezvous path reuses local peers and advertises our destination when the torrent hash is in our own k-bucket. Queries from a full foreign bucket still receive replies; responses are capped at k nodes/64 fresh peer values; query timeouts are 60 s and an authenticated response clears prior failure state; incoming announce tokens are bound to the queried infohash and old tokens are evicted at capacity. Tokens now live in a bounded FIFO with a per-node quota (16) so one destination cannot flush every other token, and validation still binds node/port/infohash/age. Inbound repliable datagrams are copied into a bounded queue and parsed on the tunnel service thread; raw (sender-less) frames get a global 1024/60 s budget and malformed frames are never answered. The routing table admits at most two node IDs per destination, binds the persisted DHT port to 1..65534 so `rport` cannot wrap, and marks an errored node failed before advancing a lookup. The KRPC envelope decoder is side-effect free, rejects duplicate/unknown keys and truncated or mixed frames, tolerates BEP 5 `v`, and both `nodes` and `values` are consumed when a reply carries both. State is still loaded before the receiver is published and saved atomically or by the delegated worker, and a periodic 15-minute save was added. Private/stopped/removed suppression and self-unannounce remain. Metadata that reveals a private swarm now purges the served peers, our rendezvous identity, issued tokens and outstanding get_peers queries for that hash, and inbound get_peers/announce_peer for a locally private hash are refused; the bounded private-hash set keeps a removed private hash unservable. DHT state filenames are validated, loads are capped, and non-delegated saves use atomic replacement before the receiver is published. Outgoing `announce_peer` includes `"port": TORRENT_PORT` (6881) and the `seed` flag; `test-torrents-priorities` asserts the encoded fields. Incoming `announce_peer` does not interpret `port` or `implied_port` (peer values are destination hashes): the peer port comes from the authenticated query port, and no `implied_port` handling exists. Whether Java expects `implied_port` or different port semantics remains a differential check. Live Java, churn and OS-separated DHT persistence remain pending. |
| Peer exchange | `ExtensionHandler.handlePEX/sendPEX` | `Torrents.h` I2P extension constants, peer extension handlers | I2P 32-byte destination hashes, not public compact IP peers. Inbound PEX is limited to two messages and 100 candidates per 60 s per connection and now also per torrent; zero/duplicate destinations are dropped, `added` must be a multiple of 32 and the whole dictionary must parse. Outgoing PEX announces only established non-seed peers, is rate-limited to 120 s even on the handshake path, and no longer misclassifies a peer that has not sent a bitfield as a seed. Extension IDs are positive and write-once; a repeated BEP 10 handshake is rejected instead of re-triggering metadata/PEX/DHT advertisement. The handshake emits `metadata_size` only when `ut_metadata` is advertised and valid non-empty info exists (magnet mode omits it because Java's metasize is `-1` and zero poisons `MagnetState`), emits the BEP 21 listening port as `p`, and sets `upload_only=1` when selected files are complete but the whole swarm is not (`IsComplete() && !IsSwarmSeed()`). Incoming `metadata_size` outside 1..1,638,400 bytes is rejected and clears the remote metadata size instead of issuing an invalid request. A DHT hint requires an established authenticated identity with a bounded 60 s window (a present-but-unrelated `rport` is tolerated for interop). PEX/DHT candidates now enter a bounded per-torrent table (256 entries, PEX 30 min / DHT 3 h TTL, 30 s to 900 s backoff, four failures) with per-origin 100/60 s admission instead of being dialed statelessly; the table is purged on stop/remove/private transition. Decoders are side-effect free and prepared for fuzzing. Malformed-extension regressions and Java differential runs remain pending CI. The BEP 9 peer metadata ceiling is now the Java-aligned 1,638,400 bytes while local metainfo keeps the separate 8 MiB ceiling. |
| Comments/ratings | `ExtensionHandler.handleComment/sendCommentReq/locked_sendComments`, `comments/Comment`, `CommentSet` | `TorrentsComments.*`, `PeerConnection`, admin state and native controls | Opt-in negotiated ut_comment exchange, bounded request/reply/ingress budgets, age timestamps, duplicate suppression, stable local moderation IDs, rating statistics and persistence are implemented by static analysis. The continuation adds a normalized dedupe key (whitespace collapse and zero-width removal), a separate anonymous visible quota, per-connection 40/min and per-torrent 80/min admitted-entry budgets, revision-aware immediate refresh after a local change, TAB-to-space normalization and tolerant `filter` hints, a clamp instead of whole-state rejection for a future timestamp, and revised-on-change hide/trim persistence. Comment pages are exposed through `TORRENT-DETAIL [offset] [limit]` with visible/hidden/local counts, a continuation TUI page with `[`/`]`, confirmed hide/unhide, aged timestamps, bidi stripping and a persistence-error line, and Android paging with age/local markers. TUI commands remain English; Android strings ship in all four catalogs. Java peer/differential validation remains pending. |
| Desktop UI | Java servlet administration is reference behavior only | `tui/main.cpp`, `TuiProtocol.h`, shared daemon dispatcher | Native torrent list/details, creation with options/progress/cancel, force recheck, file priorities, comments/ratings/moderation and tracker administration use only restricted IPC. Detail views show selected size, privacy and tracker tier; private tracker edits are refused before a prompt. Session-wide removal is a confirmed typed verb (`Ctrl-X` keep data, `Ctrl-D` with data). Metainfo comment/created-by editing and Android remove-with-data are connected. Advanced queueing/bandwidth settings and interaction CI remain pending. |
| Android UI | Java desktop servlet is not reused | `TorrentsFragment`, `TorrentSafCreator`, service/ViewModel and JNI | Material administration includes magnets, SAF torrent import, priorities, tracker edits, metainfo comment/created-by editing, remove-with-data, session-wide removal, explicit start/stop for one torrent, comments, private-root creation and SAF document/tree metainfo creation/export with options/cancel/progress. Android private-root creation now exposes explicit `TORRENT-CREATE-V3` options in its dialog: automatic or power-of-two 16 KiB..64 MiB pieces, public/private privacy, tracker entry as one flat URL-per-line tier or contiguous `tier:URL` lines, optional comment/created-by and public web-seed fields (disabled and cleared for private torrents), catalog revision checks, and a separate engine `TORRENT-CREATE-CANCEL` action distinct from SAF cancel. SAF creation carries the same metadata/web-seed/tiered tracker set in the closed v3 argument envelope (legacy v1/v2 accepted) through the tiered JNI builder and broker creation jobs. The creation tracker validator no longer requires a not-yet-existing torrent id. The list/detail marks private swarms and uses selected size for completion; private tracker edits are blocked. No URI-to-path conversion. SAF tree payload download/seeding is connected through a bounded separate-process Binder/JNI backend. Existing provider bytes are rehashed; unsupported seek fails closed. Device/provider and lifecycle validation remains pending. |
| Android autonomous router | Router/session integration in Java distribution | Android foreground service and native daemon/JNI | Router/native library packaging and service ownership exist; Activity closure must not stop router/torrents. External-router mode requires an explicit compatible transport design. |
| Storage isolation | Java storage behavior supplies semantic reference only | `TorrentStorageWorker.*`, `privsep/TorrentStorage.*`, native sandbox profiles | A real exec-ed storage process is connected to TorrentFile payload reads/writes when isolatedstorage=true on Linux. OpenBSD uses a pre-pledge supervisor, inherited root descriptor and socket-only capability handoff; see storage-worker.md. Authenticated inherited IPC, delegated root FD, numeric handles, bounded transfers and negative-capability regressions are prepared. Allocation, promotion/removal and metainfo/resume/settings writes are delegated in isolated mode; isolated DHT persistence is delegated and four fixed router files have an opt-in worker; other router persistence remains; network/session/verifier split and Windows backend remain pending; Android SAF uses its own app-private Binder storage process. No global isolation claim. |
| Security and privacy | Protocol and local policy analysis | bencode bounds, I2P tracker validation, contained no-follow storage helpers | No clearnet fallback is authorized. TOCTOU, resource saturation, lifecycle and privacy tests remain open until manual CI verifies them. |

## Protocol interoperability matrix

| Wire surface | Reference / format | Native implementation | Compatibility boundary |
|---|---|---|---|
| Piece ordering | Java 2.14.1 `Storage`, `SnarkManager` | `Torrent::SelectNextBlockToRequest` | Optional sequential selection considers the first 32 incomplete pieces offered per priority. Shared pieces take the highest selected priority. Rarest first remains the default. |
| Upload history | Java 2.14.1 `SnarkManager` | `TorrentHistory` | Opt-in upload bytes and activity hour use [native state](../../../docs/torrent/local-state.md) with separate session statistics. Both options await CI. |
| BitTorrent v1 | BEP 3; `MetaInfo`, `PeerState` | 20-byte SHA-1 infohash and piece hashes | Supported target. Hash the original encoded info dictionary, preserve interoperable byte sequences. |
| v2 and hybrids | BEP 52; historical 2.13.0/master `MetaInfo` pieces check | v1 parser/creator | Pure v2 is unsupported. A hybrid is eligible only through a valid v1 layout and v1 hash; no claim of SHA-256 Merkle validation or v2 exchange. Unknown dictionaries must not silently become v2 support. |
| Extension handshake | BEP 10; `ExtensionHandler.getHandshake` | Native peer extension maps | Use negotiated remote message IDs, bounded dictionaries and per-torrent privacy restrictions. |
| Magnet metadata | BEP 9; `MagnetState`, `ExtensionHandler.handleMetadata` | Native metadata chunk exchange | Verify assembled metadata against requested v1 infohash before applying paths or allocating pieces. |
| I2P tracker replies | `TrackerClient` | tunnel HTTP/Datagram tracker handling | I2P destinations/hashes only, validate tracker URLs at every ingress; no public UDP DHT or DNS fallback. |
| `i2p_dht` extension | `ExtensionHandler.handleDHT/sendDHT` | native extension handlers and `TorrentsDHT` | Bencoded `port` and `rport`; query port 1..65534, reply port query+1. |
| DHT transport | `KRPC.sendQuery/sendResponse/sendAnnouncePeer` | `SendDatagram`, `SendRawDatagram` | Repliable I2P queries; raw replies and token-authorized raw announce. Not conventional Internet UDP Kademlia. |
| Compact DHT node | `NodeInfo.LENGTH`, constructors, `verify` | `NodeInfo`, `Node::VerifyID` | Exactly 54 bytes: NID20 + destination hash32 + network-order query port2. NID first4 match destination hash, next2 XOR port. |
| DHT transactions | `MsgID` | pending-query map | CSPRNG 8-byte opaque outgoing IDs, no collision replacement, exact echoed length; incoming query IDs bounded at16 bytes. |
| DHT tokens | `Token`, `KRPC.receiveGetPeers/receiveAnnouncePeer` | opaque `GetPeersToken` and incoming token map | Locally issued cryptographic random8; remote present tokens of 0..64 bytes retained exactly; absence is represented separately. |
| DHT peer results | `KRPC.receivePeers`, `DHTTracker` | DHT values parsing | Each peer is a 32-byte destination hash; packet/state bounds apply. Configured Java response sizes need boundary reconciliation. |
| `i2p_pex` | `ExtensionHandler.handlePEX/sendPEX` | native PEX extension | `added` is concatenated32-byte destination hashes. Java does not implement `added.f` or `dropped`; never substitute IPv4/IPv6 compact peers. |
| `ut_comment` | `ExtensionHandler` comment methods | `TorrentsComments.*` codec/store and PeerConnection exchange | Extension negotiation, request/reply dictionaries and unsigned author labels described below; no invented compatible-looking replacement. |

## DHT changes in this revision

PROP-201 (Implemented / static, Pending CI compilation, Pending CI tests)
compares Java 2.14.1 at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`,
`TrackerClient.getPeersFromDHT`, `PeerCoordinator.completed` and
`Storage.complete`. A DHT announcement and local rendezvous refresh use
`Torrent::IsSwarmSeed()`, as do tracker completion and the control
snapshot. The whole payload must be verified with no pending writes or
torrent error. Local selection can reach seeding earlier. The outgoing
`noseed` filter follows local demand independently. Previously sent
announcements remain subject to peer refresh and expiry.
`test-torrents-priorities` checks encoded arguments and local refresh,
without sending datagrams. A live Java exchange is still pending.

The DHT pass replaces integer tokens with opaque bytes, uses cryptographic
randomness for generated tokens and transaction IDs, prevents transaction
collisions from replacing pending requests, and validates reply NID/destination/
query-port binding before consuming a pending request. Lookup replies also
match the selected node ID. Raw packets no longer mark arbitrary claimed node
IDs as heard-from before authorization. Announce tokens are checked for age
and issuing node identity; saturated token state refuses new grants.

Parsers require the entire dictionary, required IDs and transaction bounds,
exact compact-node framing, a required find-node target and bounded packets.
Invalid query ports and invalid persisted local node identities are rejected.
Prepared regression: `tests/test-torrents-dht-interop.cpp` exercises the compact
node vector, secure-ID binding, reserved ports and binary64-byte token retention.
It is not a network interoperability test.

Remaining DHT risks include routing policy under adversarial node churn,
live seed/noseed behavior, adversarial origin churn, persistence within the
current daemon and interoperability at the native 512-entry reply bound. Private
torrents must suppress DHT and PEX regardless of generic session settings.

## Comments and ratings: interoperable design boundary

Java negotiates `ut_comment`. A request has `msg_type=0`, optional `num`
(default20) and an outgoing64-byte `filter` placeholder. A reply has
`msg_type=1` and a `comments` list. Each entry contains `owner`, `text`, `like`
and `timestamp`. Timestamp is **age in seconds**, not Unix time. Java computes
local receive time minus nonnegative age (clamped to its 2005 epoch) and can
return up to 256 entries. Rating is clamped to0..5;0 can represent an unrated
comment. Association is the torrent's peer session, not a separate global
comment identifier.

`Comment` normalizes author labels to32 Java characters and comment text to512,
removes or replaces newlines, clamps future times and ratings, and records
local ownership separately. `CommentSet` bounds foreign entries at256 and
aggregate text at4096 Java characters, deduplicates entries, supports local
hiding/removal and tracks ratings. These are implementation behaviors, not
cryptographic author authentication. UTF-8 byte limits in C++ need an explicit
mapping to Java character bounds without splitting encoded characters.

The independent codec/store is integrated with PeerConnection negotiation,
periodic requests and bounded replies. It remains disabled by default and is
suppressed for private torrents. Duplicate detection normalizes ASCII
whitespace and strips U+200B/U+200C/U+200D/U+FEFF without rewriting the stored
text; ratings stay immutable for a normalized `(owner,text)`, and a separate
anonymous visible quota prevents an empty pseudonym from bypassing the
per-owner cap. `filter` is an ignored hint of 0..64 bytes, TAB is normalized to
a space, and other C0/DEL/C1 controls remain rejected for terminal safety.
Per-connection and per-torrent admitted-entry windows bound new content even
across reconnects, and a store revision allows one immediate refresh after a
local add/hide while retaining the 600 s cadence. A future persisted timestamp
is clamped to the local clock rather than rejecting the whole state file. `ut_comment` is omitted entirely when disabled
or private (never advertised as ID 0). A local add triggers a bounded
handshake/request instead of waiting for the next periodic cycle. Requests are
limited to one per 600 seconds, replies to one per 60 seconds; ingress is
limited to 8 messages/128 KiB per minute. The wire message cap is 16482 bytes
(Java's 16484-byte peer-message bound, excluding the type and extension ID),
and replies drop oldest selected entries until they fit. Replies publish
newest-first, may carry up to 256 entries, and skip a malformed entry without
discarding the rest. Content dedupe ignores the rating. Visible entries are
capped at 8 per non-empty pseudonym, hidden retention at 64 entries, and
capacity pressure evicts the oldest foreign visible entry rather than
permanently filling the store. CR/LF are
normalized to spaces; strict UTF-8/control validation otherwise remains.
Stable local IDs support hiding/unhiding while retaining duplicate suppression.
Native controls use explicit pseudonyms; no router, destination or device
identity is inferred. Local state is persisted separately from Java state and
peer-wire age timestamps.

The bencode encoder now retains empty strings as `0:` and sorts dictionary
keys, with duplicate-key rejection. This fixes rating-only/anonymous comments
and empty DHT tokens; original imported info bytes remain unchanged. Prepared
regressions include independent comment fields, empty owner/text, canonical
constructor output, malformed-entry isolation, newest-first selection, rating
dedupe, per-owner spam bounds, capacity eviction, unhide and TUI command
parsing. Publication, persistence and privacy behavior still require manual
Java/native interoperability validation.

## Required manual validation

Prepare and retain manual-only CI gates for bencode/magnet, creation/layout,
tracker policies, metadata identity, DHT/PEX wire vectors, piece corruption,
resume/crash recovery, comments, IPC authorization/limits, symlink/path attacks,
JNI and Android SAF/service lifecycle. Extend fuzz targets for nested bencode,
metadata extensions and DHT/comment packets; use ASan/UBSan/TSan where supported.

Re-audit Snark against the current pinned 2.14.1 source, then run controlled
Java 2.14.1/C++ exchanges with no public-network dependency. The matrix below
retains its historical 2.14.0/2.13.0 provenance. Cover:
trackerless metadata/download, DHT get/announce/retry, PEX-only discovery,
private-torrent suppression, seed behavior, malformed messages and future
comment fixtures. Native platforms require manual Linux/OpenBSD/Windows and
Android checks, including LibreSSL and negative worker-capability tests.
Earlier revision results do not validate these source changes. No task above
is “validated by CI” until a corresponding dispatched run passes.

## Current increment and remaining boundaries

The 2026-10-19 continuation began from clean `0cf32519`. Implementations already
in that checkout were reused rather than repeated. New work remains local,
pending CI compilation and pending CI tests. Earlier matrices understated the
existing creator, selection and comment-exchange code; this inventory now
reflects the real native interfaces.

SAF creation/export remains independent of payload authority. A selected download
tree supplies native piece reads/writes through Binder and JNI with exact bounded
positional IO, multi-file fragments and one-piece-per-disk-job startup
verification. A private resume bitfield is read but every restored piece is
rehashed before publication; large-torrent startup no longer blocks the disk
worker on an inline tree scan. Zero-length files never open a document. Providers denying
seek/write are rejected without staging. Read/write validate the persisted grant,
document ID and exact size before each transfer, so truncation or same-length
replacement fails closed; write mode may extend a shorter existing document
without trusting its bytes. Grant URIs are reference-counted across torrents, a
new selection is resolved on the next open, and cached native handles are closed
when the tree generation changes. Export grows progressively and commits only at
the declared exact size; failed/cancelled exports truncate to zero. Provider
timeouts or Binder death still trigger bounded, generation-fenced recovery.
Full cross-process grant/death/remapping and device provider-fault validation
remain open. See [SAF storage](../../../docs/torrent/saf-storage.md).

Per-file native promotion, complete bandwidth/queue controls, BEP 12 failover
and full multiprocess capability separation remain open. Tracker-slot
reclamation is implemented by reference counting; see the tracker row. No current change is described as dynamically validated.

The recovery increment additionally moves isolated native metainfo, resume and
settings writes plus promotion/removal into the storage worker. This reduces
parent authority without changing I2P wire or bencode formats. Router/DHT
persistence and a genuine network/core/verifier split still block the global
no-network-plus-persistent-write invariant.

Current additions: isolated DHT persistence preserves its binary format and
legacy flat names through explicit authorization; fixed router state has an
opt-in storage worker; SAF exact deletion and brokered cancelable export are
connected. Tests for these paths are prepared. Essential global process and
persistent-authority separation still needs implementation, not only CI.

The peer-discovery continuation adds bounded DHT responses, valid-query replies for full buckets, hash-bound/evicting tokens, longer query lifetimes, failure clearing, safe/atomic DHT state names and loads, tracker failure backoff/peer expiry/datagram transaction binding, and PEX/DHT hint receive budgets with write-once extension IDs. It remains I2P-only: no public DHT, clearnet DNS or clearnet peer/DHT fallback is introduced.

The 2026-10-21 piece/resume/selection continuation adds exact resume-bitfield
validation, atomic bitmap replacement, mixed final/`.part` startup verification,
all-piece explicit recheck, selected-file completion/promotion, selected tracker
`left`, per-connection request release, primary `announce` tier normalization,
private tracker immutability and public/private creation tracker policy. It
changes no peer-wire or Java-compatible metainfo format; original `info` bytes
and infohashes remain authoritative. Endgame, persisted/blame-based peer bans, BEP 12
failover, durable magnets and nested-root creation remain open. No dynamic validation is claimed.

The 2026-10-26 scheduler/tracker/privacy continuation changes no peer-wire or
Java-compatible metainfo format. It adds: per-request stall expiry, real block
length accounting, idle rate decay, verified-only per-file progress,
filesystem-error publication on failed writes, and bounded best-effort
corrupt-peer charging; single-flight HTTP tracker deadlines (later superseded by phase-specific
connect/body deadlines), a failure-ladder-preserving dispatch decision and reference-counted tracker
slots; private-hash DHT purging and inbound refusal; and typed
`TORRENT-REMOVE-ALL` with TUI confirmation, Android session removal and
single-torrent start/stop, plus the missing `COMMENT-UNHIDE` parse branch and
the Android creation-tracker validator. Prepared regressions are
`test-torrents-scheduler`, `test-torrents-tracker-dispatch` and the extended
`test-tui-protocol`; none was compiled or executed. Durable magnet/session
recovery, BEP 12 failover, upload grants, endgame scheduling and bandwidth
limits were open at that stage. See the later continuations below. No live Java
peer, tracker, DHT, PEX, device or CI run exists for this increment.


The 2026-10-26 DHT/PEX continuation adds no peer-wire or persisted-format change
except the stricter KRPC envelope (unknown/duplicate top-level keys are
rejected and optional BEP 5 `v` is accepted) and the local candidate table. It
adds the service-thread datagram queue, token store with per-node quota,
per-peer routing cap, raw-frame budget, periodic DHT save, port clamp,
error-reply failure marking, dual `nodes`/`values` parsing, handshake replay
rejection, private `metadata_size` suppression, seed-flag tracking, tolerant
`rport`, per-torrent PEX/DHT budgets and the peer candidate table. Prepared
regressions are `test-torrents-dht-protocol`, `test-torrents-pex`,
`fuzz-torrents-krpc` and `fuzz-torrents-extensions`; none was compiled or
executed. Outgoing `announce_peer` now emits `port` (`TORRENT_PORT`, 6881) and
the `seed` flag; incoming `implied_port` semantics, BEP 12 ordered tiers,
Java/native differential exchanges, live churn and OS-separated DHT persistence
remain open. No public DHT, DNS or clearnet fallback exists.

## Differential validation design (prepared, not executed)

The DHT/PEX changes need two distinct evidence tiers; parser vectors alone are
not an interoperability claim.

- **Tier A — offline parser vectors.** Feed the same bencoded bytes to
  `DecodeDHTFrame`, `DecodeCompactNodes`, `DecodeCompactPeers`,
  `DecodePEXAdded` and `DecodeDHTHint`, and on the Java side to the current
  `i2p-2.14.1` `dht/KRPC`, `NodeInfo`/`Token` and `ExtensionHandler` parsers.
  Compare accept/reject plus the extracted transaction, query, node, token and
  peer fields. Fixtures must be synthetic (random 20/32-byte hashes, random
  tokens, `*.i2p` names), stored with a manifest and generator revision, and
  must never contain real identities, keys or destinations.
- **Tier B — loopback I2P exchange.** Run one openi2pd router with a torrents
  tunnel bound to a private destination and attach a Java 2.14.1 harness to the
  same local router through loopback I2CP/SAM. Exchange KRPC get_peers,
  announce_peer, responses and `i2p_pex`/`i2p_dht` extension frames. No public
  DHT, DNS or clearnet socket is involved. Report results only as "observed
  against a local Java 2.14.1 client on a private router", never as
  public-network interoperability.

The open questions this must answer before any wire change: whether Java
requires `implied_port` in addition to the emitted `port`, whether it tolerates
the closed KRPC envelope and our always-present `noseed`, whether its `rport`
in `i2p_dht` follows `port`, and whether it treats a handshake without
`metadata_size` as valid. Outgoing `announce_peer` emits `port` as `TORRENT_PORT`
(6881); incoming `implied_port` is not interpreted. Until then, the prepared
C++ tests and fuzzers pin only our parser and encoder behavior and must not be
described as Java validation.


The 2026-10-26 comment continuation changes no wire format: request/reply
keys, `msg_type`, `num`, `filter`, `comments`, `owner`, `text`, `like` and
`timestamp`-as-age are unchanged. It adds local-only paging fields and
admission/normalization behavior; none of it is a Java interoperability claim.
Prepared regressions are the extended `test-torrents-comments`,
`test-torrents-state` and `test-tui-protocol`; they have not been compiled or
executed.

## Shared metadata continuation (2026-11-02, static)

BEP 9 metadata is assembled once per torrent from disjoint peer-owned block
leases, rather than in one full buffer per peer. The bound remains 8 MiB of
info bytes with 16 KiB blocks. Each response must match its live numeric owner,
requested index, negotiated total and exact final/non-final length. Only a
complete SHA-1 match and whole info dictionary reach publication. Disconnect
releases leases, service-thread stop clears assembly, and failed hashes reset
with 30..300-second cooldown. A stalled size gives one competing offer a
bounded opportunity so renewal order cannot pin the original size forever.

Reference: [BEP 9](https://www.bittorrent.org/beps/bep_0009.html), revision
`cfd7cd53addbea7e87363ae1a52e2e4b397df3a9`; selective upstream adaptation
`9b3e9b3218fe4bb80d92a56045a78be27f645c9f`. Engine regressions cover concurrent
owners, malformed lengths, expiry, disconnect, size disagreement and hash
failure. Compilation, sanitizer execution and live Java I2PSnark exchange
remain pending. Bounded queue and magnet persistence already exist.

## Endgame block requests (PROP-204)

Java 2.14.1 `PeerCoordinator.wantPiece` limits redundant requests to
eight remaining pieces and four peers. The native implementation applies
that policy at block granularity. A second connection can share a live
lease only after ordinary selection finds no other eligible work.
Each of the four possible holders consumes the usual connection slot and
payload admission credit. The first matching reply wins. A rejected or
expired request releases only its own share. The service cancels losing
tuples using BEP 3 and retains Fast terminal correlation under BEP 6.

`test-torrents-requests` covers the thresholds, missing alternatives,
unsolicited or late data, winner accounting, rejection, expiry, stale
epochs and allocation or cancellation failures. Its ownerless fixture
does not validate disk writes. CI, sanitizer runs and Java peer
interoperability remain pending.

## Native upload-slot continuation (static)

`UploadSlotPolicy` nominates up to eight interested established peers per
torrent and fills vacant nominations immediately. The identity cursor
rotates after 30 monotonic seconds when the next status/interest event runs;
there is no exact-period timer. Closing peers and stopped/removed torrents
lose grants. Choke is submitted before replacements are unchoked, and queued
or newly canceled disk requests receive Fast rejections once. Canceled reads
retain their count/byte reservation until their final callback retires.

Reference: Java 2.14.0, revision
`3c98503c5f14efe7bdd783528ba7f621f12d8081`, `PeerCoordinator.java` and
`PeerCheckerTask.java`, plus [BEP 6](https://www.bittorrent.org/beps/bep_0006.html).
The session scheduler below arbitrates between those nominees.

## Session transfer limits (PROP-202 and PROP-203)

Java 2.14.1 at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` uses
`BandwidthManager.shouldSend/shouldRequest`, `PeerCoordinator.allowedUploaders`
and `Snark.MAX_TOTAL_UPLOADERS`. The native approach keeps block queues and
turns in each tunnel's service domain. A `type=torrents` section can set
these unsigned decimal options at creation.

| Option | Default | Range and meaning |
|---|---|---|
| `downloadkib` | 0 | 0 to 1048576 KiB/s of requested payload, zero unlimited |
| `uploadkib` | 0 | 0 to 1048576 KiB/s of admitted upload payload, zero unlimited |
| `uploadslots` | 20 | 1 to 200 interested uploaders across the tunnel |
| `torrentdownloadkib` | 0 | Config-only per-torrent download layer, 0..1048576 KiB/s, zero unlimited |
| `torrentuploadkib` | 0 | Config-only per-torrent upload layer, 0..1048576 KiB/s, zero unlimited |
| `peerdownloadkib` | 0 | Config-only per-peer download layer, 0..1048576 KiB/s; web seeds skip it |
| `peeruploadkib` | 0 | Config-only per-peer upload layer, 0..1048576 KiB/s |

Invalid limits reject that tunnel section. Each direction has its own
monotonic bucket, initially full, with capacity of one second or one
16 KiB block, whichever is larger. Each turn waits for room for a full
block and charges its actual length, including short tails. Canceled or
failed work consumes admission credit. The limit covers admission, so
network arrivals and delayed disk completions may bunch together.
Metadata, headers and control frames are outside these budgets.

The [session command](../../../docs/torrent/ipc.md) changes the three session limits
(`downloadkib`, `uploadkib`, `uploadslots`) on the tunnel service thread.
The layered `torrent*`/`peer*` keys are config-only and are not persisted in
`limits-v1`. All charge checks are staged session -> torrent -> peer so a
lower-layer refusal debits nothing; web sources skip the peer layer;
canceled/failed work retains its debit. Per-peer layers reset on disconnect
and per-torrent layers on stop. Editing a session rate refills under the
previous rate first, then caps the remaining credit at the new capacity.
Repeated edits cannot mint credit. Removing a limit wakes deferred demand.
A cadence change replaces the pending timer and invalidates queued
completions from the previous wait. No settings file is rewritten.

Each limited tick checks demand every 100 ms and issues at most 200 turns
per direction, cycling by torrent and then by least recent peer turn.
With both rates unlimited, payload admission is immediate and the grant
timer runs once a second. Session grants use 30-second cohorts with
optimistic and recent-rate turns. Seeds give no preference to high rates.
Slot expiration and grant changes take effect on a service tick.
No peer ranking is persisted. This differs from Java's precise scoring.

`test-torrents-scheduler` covers configuration bounds, credit rollover,
short blocks, alternating torrents, reciprocity, expiry and vacancies.
Implemented / static. Pending CI compilation and Pending CI tests.
Live throughput, contention and Java peer behavior remain unmeasured.

## Resume replacement during upload

A new completion claim advances the block epoch before dropping cached
data. Cached service reads and disk reads check the admitted epoch under
the piece lock. A stale completion cannot publish verified bytes or mark
the replacement corrupt. The scheduler fixture replaces a claim during
the last provider read and checks recovery on a fresh epoch. Local
storage ownership changed without changing the piece wire format.
Pending CI compilation and Pending CI tests.


## Tracker deadline, peer metadata and initialization continuation (2026-12-25, static)

The current continuation replaces the fixed 8-second HTTP tracker deadline with
phase deadlines and adds the BEP 15 resend/backoff ladder described in the
Trackers row. It aligns the BEP 9 peer metadata ceiling to Java's 1,638,400
bytes while keeping the 8 MiB local metainfo ceiling. Torrent initialization
is split into a read-only disk observation plan (`BuildTorrentInitPlan`) and a
service-thread live-instance commit (`CommitTorrentInitPlan`) with one capacity
gate and stale-plan rejection. Android's private-root creation dialog now sends
`TORRENT-CREATE-V1` options and exposes engine cancellation separately from SAF
cancellation. All of this is Implemented / static, Pending CI compilation and
Pending CI tests; live tracker, Java peer, Android UI and device validation
remain pending.

## Tracker policy and request-pipeline continuation (2026-12-26, static)

The default tracker policy remains `flat` (announce every eligible tracker,
matching Java 2.14.1). Opt-in `trackerpolicy=ordered` adds BEP 12-style
deterministic tier shuffle, active-tier-only dispatch, healthy-tier
suppression, monotonic failover after tier exhaustion and reset on edit,
removal, stop, metadata arrival, restart or catalog/common-tracker revision
changes; private torrents remain primary-only. `opentrackers` defaults false
and adds configured/common trackers only for metadata-validated public
torrents with explicit trackers, never unresolved magnets or private swarms.
Validated successful public HTTP/UDP tracker responses may seed the local I2P
DHT record with at most 36 deterministic tracker-discovered peer hashes on the
service thread, preserving TTL/purge/private suppression and the persisted DHT
format.

Outbound request filling now uses `TorrentsPeerPipeline.h`'s pure AIMD
`PeerRequestPipeline` within the native 8..24 negotiated ceiling: first
eligible opportunity bootstraps one request, a zero/tightest layered limit
slow-starts, active limits apply Java-style 70%/90%/130% thresholds, and
throttle/expiry/cancel/endgame/Fast reject deterministically back off to floor
zero. Applied blocks advance after the decayed peer rate update; duplicate,
stale-epoch or unmatched blocks release their slot without refill/advance.
Choke and handshake ceiling changes reset appropriately, while the native
60-second lease expiry, epoch/tuple checks, Fast tombstones, endgame 8-piece/
4-holder bounds and BEP 3 CANCEL leases remain authoritative. Java differences
(5..12 default 12, ~7-minute retransmit, torrent-wide rate and random throttle)
are documented in source. Prepared tests: `test-torrents-tracker-dispatch`,
`test-torrents-dht-protocol`, `test-torrents-requests`,
`test-torrents-scheduler` and `check-control-security.cmake`. Implemented /
static, Pending CI compilation and Pending CI tests; no live tracker, DHT,
peer or Java differential evidence exists.

## Snark static interop and harness corrections (2026-12-31, static)

`5009f5ac6` replaced regex tab parsing with explicit tab slicing for Snark
scenario rows. The dirty worktree fixes the static helper variable-name
dereference that failed `snark-interop-static` in run `52887020976`, adds
Perl control-socket gid==rgid==egid validation, Java no-follow owner/mode
(`unix:uid`/`unix:mode`) checks for `lab`, `seed` and `sink` in
`InteropIsolation`/`SnarkExchange`, and corrects the scenario README to
distinguish Java-created `bundle` 128 KiB pieces from native-created
`bundle` and M metadata 256 KiB pieces. `tests/check-snark-interop.cmake`
pins these contracts. The later `abba4c8c3` diagnostic Snark runs exposed
two pinned-2.14.1 stalls: a Java receiver pipeline dropped to zero after
a transient over-limit rate estimate and stayed idle until the streaming
timeout, and a final native recheck occasionally exceeded its 60-second
stage. The harness keeps both 512 KB/s Java caps, clears the estimator
between fixtures and after each baseline, resends outstanding requests and
retries stalled peer requests after ten seconds without byte progress, and
allows 180 seconds for the final recheck within the 1,400-second application
budget. The `e811744a8` NJ OpenSSL 3.x run then exposed a Java receiver that
lost its native seed peer after eleven pieces; because pinned tracker
announces are floored at 15 minutes (`MIN_TRACKER_ANNOUNCE_INTERVAL`), the
harness now re-adds the tracker-recorded destination hash through the
pinned `PeerCoordinator.addPeer` path after tracker discovery when a
stalled Java transfer has no peers, using one initiator (the receiver, or
the seed when the receiver is native), throttled to ten seconds and
clearing the Java estimator on reconnect. The `1d1b572bd` rerun showed
that reconnecting before discovery changed the announced left count; the
`swarm.discovered` gate now prevents pre-discovery peer insertion. Status: static
only; Pending CI compilation/tests (REG-0489/REG-0490/REG-0514,
VALIDATION-4515/4536). No green Snark interop run exists; `52887020976`
is failure evidence for the helper dereference bug fixed in the dirty
worktree.

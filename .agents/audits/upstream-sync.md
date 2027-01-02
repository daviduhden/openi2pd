<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->

# Upstream provenance and synchronization

Current release state (2027-01-02): OpenI2Pd 4.3.1 is published from tag
`v4.3.1` on validated commit `ee73c813d375ebc586ac343dd6498cc00b90d658`;
the 4.3.0 release and the December 31 snapshot below remain historical.

## December 31, 2026 reconciliation disposition

Repository state at reconciliation: HEAD
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits, equal to
`origin/main`) through the committed series `de65aa36d`, `d968bb0f3`,
`aa8c42e0c`, `7cc373267`, `6a2e6d762` (UI/branding), `5009f5ac6` (Snark
static parse), `6de706c2a` (SEC-4503 TLS credentials), `d3a176029` (SU3
DSA-SHA1) and `ccf8b97d2` (test namespace compile fixes). The current
worktree is a dirty unpublished descendant; the final static reconciliation
snapshot has 212 paths (211 tracked modifications plus one untracked
Android test), with concurrent docs/skills/tracking writers potentially
still having been finishing when counted, so recheck `git status`. At that
historical snapshot the latest published release was v4.2.0; no `v4.3.0`
tag existed; `ccf8b97d2` was pushed to `origin/main` with uncommitted
changes pending.

- **Java stable target unchanged:** the comparison target remains
  `i2p-2.14.1` at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (annotated tag
  `1e85daffd1d5ab4add91a0fc7af30525dcca2808`). No Java tree is vendored,
  built or executed.
- **Java master `ad5c5e91` (post-2.14.1 hardening disposition, not a target
  change):** the dirty RouterInfo work selectively adopts `ad5c5e91`'s
  IPv4-mapped/embedded IPv6 host rejection (`::ffff:x.x.x.x` and other
  embedded-dotted forms, including legacy i2pd publications), multi-address
  candidate selection instead of first-slot-only lookup, and SSU2
  selection/transport exclusion of Yggdrasil hosts (legacy diagnostic slot
  retained for `routerinfo`). This is future-master hardening recorded as a
  post-2.14.1 disposition; stable Java 2.14.1 remains the target and the
  Java master finding does not change the target or create a Java gap.
- **Java 2.14.1 I2PTunnel config compatibility:** the dirty
  `TunnelConfigParser.h`/`I2PTunnel` work maps Java 2.14.1
  `tunnels.conf` type/field/`option.*` aliases fail-closed, including
  `useSSL`, proxy auth/outproxy, `targetForPort.*`/`spoofedHost.*`,
  `keepalive.i2p`, consumed DCC opt-in with native DCC rejection retained,
  and exclusive-private `delayOpen` lifecycle/reload. This is static
  compatibility work against stable 2.14.1 semantics, not an upstream
  import or target change; no mixed Java tunnel run exists.
- **PurpleI2P `openssl` tip unchanged:** still
  `2b9d7aec32d0db5d69321db43e1a155d03f56479` (authored 2026-12-30 UTC) as
  reviewed in the section below; the local saved-packet bound remains
  adapted statically. No newer upstream tip was inspected in this
  reconciliation.
- No dynamic validation exists for the dirty front; run `52887020976` on
  `ccf8b97d2` is failure evidence only (Snark static helper dereference and
  `test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile, fixed
  uncommitted); all rows remain pending authorized CI.

## UP-4501 review boundary on 2026-12-30

The [openssl branch](https://github.com/PurpleI2P/i2pd/tree/2b9d7aec32d0db5d69321db43e1a155d03f56479)
now points to `2b9d7aec32d0db5d69321db43e1a155d03f56479` (authored
2026-12-30 16:06:13 UTC, committed 16:07:58 UTC), one commit after
`27b219d8572f67720a93ba56717786ff85773ae9`. The [complete comparison](https://github.com/PurpleI2P/i2pd/compare/872581fae6e195fa3f6530bd4f61bcd9948747cf...2b9d7aec32d0db5d69321db43e1a155d03f56479)
reports 400 commits ahead of the parent of `18340106`. The seven GitHub
comparisons below reconcile the recorded SHA lists, including side branches
and merges. Each interval excludes its base and includes its tip. Use the
individual comparisons for enumeration. A first-parent log loses side
commits, and a shallow mirror may include unrelated earlier history.

| Base | Tip and GitHub comparison | Commits | Ledger sections |
|---|---|---:|---|
| `872581fae6e195fa3f6530bd4f61bcd9948747cf` | [`9725b8b227293a796c069ac270fa6b5b47cf9a13`](https://github.com/PurpleI2P/i2pd/compare/872581fae6e195fa3f6530bd4f61bcd9948747cf...9725b8b227293a796c069ac270fa6b5b47cf9a13) | 29 | October 18–21 UTC, 23 initial and six follow-up commits |
| `9725b8b227293a796c069ac270fa6b5b47cf9a13` | [`5bcf6101a456dc991e44d3d79cb69994c7bae484`](https://github.com/PurpleI2P/i2pd/compare/9725b8b227293a796c069ac270fa6b5b47cf9a13...5bcf6101a456dc991e44d3d79cb69994c7bae484) | 15 | October 22–25 UTC |
| `5bcf6101a456dc991e44d3d79cb69994c7bae484` | [`ba38945eefe28eec8d02d63241d4903a8c5145b1`](https://github.com/PurpleI2P/i2pd/compare/5bcf6101a456dc991e44d3d79cb69994c7bae484...ba38945eefe28eec8d02d63241d4903a8c5145b1) | 40 | October 25–31, including two February OpenRC commits merged October 26 |
| `ba38945eefe28eec8d02d63241d4903a8c5145b1` | [`988ef86e6f7790d119c66c53132b8ac223fc94f8`](https://github.com/PurpleI2P/i2pd/compare/ba38945eefe28eec8d02d63241d4903a8c5145b1...988ef86e6f7790d119c66c53132b8ac223fc94f8) | 55 | November 2–14, seven successive groups of 8, 7, 3, 2, 18, 2 and 15 |
| `988ef86e6f7790d119c66c53132b8ac223fc94f8` | [`fbae70efb8257a52140f6435b2520b9257696d35`](https://github.com/PurpleI2P/i2pd/compare/988ef86e6f7790d119c66c53132b8ac223fc94f8...fbae70efb8257a52140f6435b2520b9257696d35) | 213 | Numbered initial dispositions and subsequent corrections |
| `fbae70efb8257a52140f6435b2520b9257696d35` | [`a45a00000d22be160018bb94393f0770a806f09c`](https://github.com/PurpleI2P/i2pd/compare/fbae70efb8257a52140f6435b2520b9257696d35...a45a00000d22be160018bb94393f0770a806f09c) | 26 | December 24–26 reviews, 18 commits followed by four pairs |
| `a45a00000d22be160018bb94393f0770a806f09c` | [`2b9d7aec32d0db5d69321db43e1a155d03f56479`](https://github.com/PurpleI2P/i2pd/compare/a45a00000d22be160018bb94393f0770a806f09c...2b9d7aec32d0db5d69321db43e1a155d03f56479) | 22 | December 26–30, including two November Docker commits merged December 28 and the bounded saved-packet change |

These are source dispositions. The older tables preserve proposals and
observations at the time of each review. Apply later decisions first when
assessing today's consumers. In the historical working tree on top of
`13b3a4b64` (now committed through `ccf8b97d2`; current dirty descendant
disclaimed above), rows 035 (50-torrent initial tracker jitter batching),
092 (upload queue-full Fast reject plus `SetUploadAllowed(false)` CHOKE)
and 165/166 (reject nested garlic cloves before allocation, with a
documented hardening divergence from Java 2.14.1) are implemented
statically and need prepared CI cases VALIDATION-0449/VALIDATION-0452; the
December 30 second-pass rows remain the historical findings. The
[public guide](../../docs/upstream-sync.md)
describes current effects. The [reference register](../context/REFERENCES.md)
owns the Java target. GitHub's [latest stable release](https://github.com/i2p/i2p.i2p/releases/tag/i2p-2.14.1)
still identified `i2p-2.14.1`, annotated tag `1e85daffd1d5ab4add91a0fc7af30525dcca2808`
peeled to `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. Java master findings
remain separate. No runtime or bidirectional interoperability result follows
from a source comparison.

### Reconciled historical dispositions

- The October 18–21 UTC counts are 8, 9, 12 and 0. The October 21 check
  still saw `9725b8b2`. The 29 rows include `35e25db2`, which arrived via
  `8710fd89`. The local dates of `b31431ba`, `b77073bf` and `05d05ff6`
  fall on October 21 at UTC−04:00 and October 22 UTC.
- The HTTP tunnel parser bounds a header at 8192 bytes and 100 lines.
  The proxy has its own 1 MiB limit and 431 response. Rows 090 and 091 now
  use the HTTP tunnel state machine in `I2PTunnel.cpp`. A requested upgrade
  requires both a 101 response and the connection upgrade token. A tunnel
  parser change grants no browser administration or RPC access.
- The SSU2 state checks retain the introduced-session exception for a relay
  response. Rows 132–133 keep the detected MTU as an integer until clamping,
  and rows 173–174 retain the short TokenRequest for a bounded resend.
  The general and high-bandwidth peer floors remain 0.9.57 and 0.9.62.
  Reseeding rejects an explicit request to disable SU3 verification.
- Packaging rows `38cf542b`, `db761a54`, `2598a94e` and `86dd211a` now
  have separate consumers. CMake permits ProgramOptions 1.74 when torrents
  are disabled. Torrent builds and `debian/control` require Boost 1.81 for
  ProgramOptions, JSON and URL. Both RPM specs use the Fedora condition
  without the historical F43 upper bound. The legacy Makefile, quilt and
  browser package paths stay omitted.
- `9725b8b2` uses bounded public rendezvous registration with a reserved local
  slot and withdrawal on stop or removal. Keep private swarm suppression,
  instance retirement, pending-write withholding and the storage authority
  checks from the October torrent changes. `7aeec49e` now has native endgame
  scheduling with at most eight remaining pieces, four holders per block and
  sibling cancellation. `f88def67` and `2473f681` have periodic and event-driven
  interest refresh. Owner-checked removal exists, but replacing an active
  incoming peer unconditionally (`09af6d07`) remains deferred. The December
  `e44dd089` rate decay supersedes the earlier sampling interval.
- Rows 038, 042–043, 051 and 055 have a native BEP 47 adaptation. File
  offsets include padding. Synthetic ranges require no payload file, and a
  whole padding piece must match the zero-filled digest before completion.
  RPC file, wanted and priority lists skip padding. Preserve verification and
  the original file mapping when revisiting short final blocks.
- **003, `664bf6a1`, adapted.** `ClientDestination::CreateDatagramDestination`
  now leaves the tag setting alone for every caller. The previous request for
  800 was clamped to 320 and replaced an unset zero. The effective default
  and maximum are both 320. Removing the write preserves zero and configured
  sizes without a transient override or an increase in tag volume.
  `tests/test-torrents-dht-protocol.cpp` covers the default and explicit cases.
- **004, `50ccc552`, adapted.** `Piece::GetRequestRank` snapshots eligibility,
  peer count and actually received partial blocks under the piece mutex.
  A request, buffer allocation or scratch claim alone earns no preference.
  Count live requested blocks once across duplicate holders and retire the
  count on application or last release. This lets a partial piece reenter the
  first pass as soon as its last live request ends. Preserve the active piece
  at the highest eligible priority only for the current peer and epoch
  with a live request or real contribution. Then rank by rarity, partial
  progress and random tie break. When every preferred reservation fails,
  let a lower-priority partial piece finish and release the sole staging
  slot. Recheck the candidate epoch at reservation. Sequential selection,
  endgame, credit fallback, checksum
  and upload gates stay separate. The Java
  [piece comparator](https://github.com/i2p/i2p.i2p/blob/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/apps/i2psnark/java/src/org/klomp/snark/Piece.java)
  also orders by priority and then rarity. Its
  [peer coordinator](https://github.com/i2p/i2p.i2p/blob/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/apps/i2psnark/java/src/org/klomp/snark/PeerCoordinator.java)
  separately schedules partial pieces. Local selection has its own policy.
  `tests/test-torrents-requests.cpp` and `tests/test-torrent-storage-worker.cpp`
  cover memory and scratch-backed selection and request lifecycle.
- **040–041, `5ba569ed` and `69aad8a5`, adapted.** PROTO-4510 prevents a
  handshake retry limit from resetting a stream with later data buffered
  behind missing packet 1. Keep the unsigned sequence range distinct from
  the initial sentinel. Bound the NACK list and pace acknowledgments
  independently of system clock adjustments. See the saved-packet,
  stale wait, speed and retry cases in `tests/test-streaming-packet-ownership.cpp`.
  Retaining a stream owner
  through packet delivery in `a8f38618` addresses a separate lifetime issue.
- **210–211, `d3c13331` and `bc354259`, omit the literal type filter.**
  `ElGamalAESSession::CreateDeliveryStatusClove` can wrap a receipt in a
  Garlic message before tunnel delivery. Java 2.14.1
  [builds plain and wrapped receipts](https://github.com/i2p/i2p.i2p/blob/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/router/java/src/net/i2p/router/message/OutboundClientMessageJobHelper.java#L228-L260)
  and [routes tunnel cloves](https://github.com/i2p/i2p.i2p/blob/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7/router/java/src/net/i2p/router/message/HandleGarlicMessageJob.java#L114).
  Requiring an outer DeliveryStatus would drop a valid wrapped receipt.
  Keep PROTO-4503 open for origin, reply routing and nested local delivery
  (165–166), with separate positive and negative cases in each direction.
  This finding grants no additional forwarding authority.

### Continuation `a45a0000..27b219d8`

The following sixteen source commits and five merges complete the last
interval. Author and committer timestamps agree in UTC in this interval.

| Upstream SHA | UTC | Disposition and current consumer |
|---|---|---|
| `328104c57df62f0c7305f6e1053f1465a8a2949b` | 2026-11-01T21:58:20Z | Present. The Docker entrypoint preserves an existing certificate path. |
| `b69be845abfcc63fb8075f21deee1de85066a985` | 2026-11-01T22:31:04Z | Present. The separate symbolic-link predicate also preserves a dangling link. |
| `fc31300d1711972b4b90146c096bbdf32a60e437` | 2026-12-26T02:44:02Z | Superseded. `NetDbRequests::Explore` and `SelectExplorationPath` use a working tunnel pair even for a connected peer. A partial pair or a loss after first use defers exploration. Direct startup needs neither tunnel, an unrestricted router and a non-floodfill role. |
| `10833e5f9a4b911ac2a1c7b444a50f6f9f24c8b5` | 2026-12-26T14:20:09Z | Adapted in `25e8c451fa45c875277bb1fdeaa7610fc35bc813`. `QueueDiscoveredRouter` carries direct permission, intersects it on duplicate referrals and preserves the restriction through drain and coalescing. See `tests/test-netdb-dsrm-correlation.cpp`. |
| `740c15b6cce00c9bf4e680b5b7ec8775252b13d6` | 2026-12-26T21:48:31Z | Omitted. Global HTTP and SOCKS proxies survive `ClientContext::ReloadConfig`. Stopped tunnel destinations have separate cleanup. |
| `1eba799159223b18594a17ea0246768a98b713dc` | 2026-12-26T22:01:26Z | Merge of `740c15b6`. No additional proxy change. |
| `b98b7e6d6dc32290bdac048c4ef02daa99f63ce4` | 2026-12-27T21:20:35Z | Omitted. Immediate disconnection on lost interest would also retire optional comment and peer exchange connections. Keep `RefreshInterest`, `PeerInactiveTimeout` and private torrent restrictions. |
| `4d6eaeee1bf7f1033500184b27f35acab7c1d7a5` | 2026-12-27T23:02:43Z | Present through bounded `m_FileEnds` traversal and `CompletePadding` for all-padding pieces. |
| `73daff95003ab0b346bda31a7de4608a7a98d094` | 2026-12-28T01:43:47Z | Present. `Piece::BlockReceived` validates the request, epoch and range before accepting memory or staged bytes. |
| `be283ccc8cabb18b5b2f9e440107c688f5410c7d` | 2026-12-28T05:39:28Z | Partial. Omit XP and toolchain downloads. Defer Unicode round trips on supported MSVC and MinGW across `ParseConfig`, `ReadTunnels`, `ReadSU3File` and `ReadZIPFile` with `d2d2c482` and rows 208–209. Preserve the native magnet file format. |
| `f973a562a3b7a23a1072de39a7b90b87992fb98b` | 2026-12-28T05:43:03Z | Merge of `328104c5` and `b69be845`. Only create the link when both existence checks fail. |
| `4c2be0c8967653591bdd53f111715d64f09e432d` | 2026-12-28T13:48:31Z | Present. The torrent `GetInfo` accessor returns a const reference. |
| `a8f3861895a2d8b5c0352b6091360fc5f4ad8f71` | 2026-12-28T21:32:00Z | Present. Streaming keeps a shared stream owner across packet handling after map lookup and incoming stream setup. |
| `75468fe6ef58d5ca348fca117f782d1ac0fd9b57` | 2026-12-28T21:33:27Z | Merge of `a8f38618`. Same stream ownership decision. |
| `b8abc5a593482ff28be4ef891810309204394882` | 2026-12-29T01:17:21Z | Adapted in `0d4c1de96e7d31e56da56d3e3dcaf942716cc185`. Heapify eligible pieces within the torrent limit. Keep alternatives when credit or scratch reservation fails. No performance measurement. |
| `91a0e6e06a7daf6977523db565290b81e69a162f` | 2026-12-29T15:52:03Z | Present. Streaming allows up to 512 pending IDs before SYN and 64 packets per ID with an owner-bound timer. |
| `15ded2a63ca7ddd750bab20a12f14948c5bac68b` | 2026-12-29T21:28:11Z | Omit extra OpenBSD promises. `Torrents.cpp` and `privsep/TorrentStorage.cpp` use descriptor `ftruncate` under [stdio](https://man.openbsd.org/pledge.2#stdio). Preserve the worker's restricted profile and the core's separate key-file permissions. |
| `9117bfeef0cef2063c920395a856c3d13f4eac03` | 2026-12-29T21:44:44Z | Adapted. RouterInfo atomic publication and profile artifact writes already check failure. Direct removal, hashed enumeration and profile reads now preserve error outcomes across their callers. See the startup and removal decisions below. |
| `f2e7bf5ccbb5db48c6844cfe8afe82e5d0e15b19` | 2026-12-29T21:54:26Z | Merge of `9117bfee`. Same persistence and filesystem decisions. |
| `b2c629344aea1e07991543529db4e28de7b74680` | 2026-12-29T22:15:56Z | Present. `StreamingDestination::DeleteStream(uint32_t)` acquires the map mutex and posts closure with a strong stream owner and weak destination. |
| `27b219d8572f67720a93ba56717786ff85773ae9` | 2026-12-29T22:17:10Z | Merge of `b2c62934`. Same lock and owner requirements. |

### Continuation `27b219d8..2b9d7aec`

| Upstream SHA | UTC | Disposition and current consumer |
|---|---|---|
| `2b9d7aec32d0db5d69321db43e1a155d03f56479` | 2026-12-30T16:06:13Z (committer 16:07:58Z) | Present/adapted. `limit number of saved packets for incoming stream without SYN` is already enforced locally: `libi2pd/Streaming.h` sets `MAX_SAVED_PACKETS_PER_STREAM = 64`, `libi2pd/Streaming.cpp` `SaveIncomingPacket` bounds and rejects excess saved packets per receive stream ID, and `tests/test-streaming-destination-packets.cpp` checks the limit. The local source is current at this bound; no runtime result is claimed. |

### Storage error handling for `9117bfee`

- `FS.cpp` distinguishes a removal, an absent entry and a failed inspection
  or deletion. Direct artifact removal alone accepts absence as success.
  Keep the specialized destination key and Sybil paths and the installed
  worker's sole authority. Refuse nonregular and multiply linked leaves.
- `HashedStorage::Traverse` appends only complete inventories of the root
  and its single shard level. It rolls back appended paths on failure.
  Check construction, entry type, path conversion and every increment.
  Skip links and deeper directories. Visitor exceptions propagate. A
  permission error cannot be treated as an empty cache.
- `NetDb::PrepareRouterInfoStorage` precedes profile, blind-cache and blocklist
  startup. Failure returns to `Daemon.cpp` or `api.cpp` with bootstrap stopped,
  before a network reseed decision. `VisitStoredRouterInfos` and profile expiry
  decline an incomplete inventory. Filesystem diagnostics omit the path,
  identity and exception text. The regression in
  `tests/test-netdb-persistence.cpp` exercises both direct and delegated
  inventories, wrong-type roots and shards, missing records, symlinks,
  hard links, successful deletion and visitor exception propagation.
- Recheck a reloaded RouterInfo against its signed identity and date.
  Requeue refused writes only for the current object. Bound profile reads
  to 16 KiB and stop a failed scan before pruning. Row 021, `1a7c874c`,
  now uses native counts and saturates withdrawal accounting at zero.
  Follow STORE-4501 into address-book storage before changing the shared
  filesystem helper. An inaccessible record cannot authorize fallback.

All local adaptations above are Implemented / static. Pending CI compilation
and Pending CI tests apply to the corrected source. Linux and Windows runs
`52628963199` and `52628969197` succeeded at
`6a67a2fbdb7d25f0aadf25b4a0f148be5dee5824`. Debian packaging run
`52629030827` failed there. None covers the current worktree.

## Reviewed router-source commits `988ef86e..fbae70ef` (2026-11-14..2026-12-20, 213 commits)

The `openssl` branch advanced from the last audited source commit
`988ef86e6f7790d119c66c53132b8ac223fc94f8` to
`fbae70efb8257a52140f6435b2520b9257696d35`. Each of the 213 commits was
inspected read-only through the GitHub API against the current fork; no merge
or cherry-pick was used. This table records every SHA and its disposition.
Merge rows carry the disposition of their source commits; applicable rows name
the bounded local follow-up, and all local changes remain Implemented / static
until manual CI runs on the corrected revision.

| # | Upstream SHA | Subject | Decision | Evidence / local action |
|---|---|---|---|---|
| 001 | `e2b984b5c90e58afed2e01f3aad05e2ed3b32b62` | use std::vector for incoming msgs queue | Partially applicable | Not present: `libi2pd/Destination.h:381` still uses `std::list<std::shared_ptr<I2NPMessage>>`; `libi2pd/Destination.cpp:462-510` drains by swapping into a fresh local list. The fork deliberately added bounded drop-old... — Low-priority performance adaptation if combined with 002: use a vector with an explicit head/ring offset, or a deque, while preserving the 256-entry bound, oldest-drop counter, weak `post` and drain loop. Add a bounded queue drop-oldest/drain regression if a test seam is available; otherwise pin the bound and drop behavior with a static source check. No wire/persisted change. |
| 002 | `2000d774e80a63625fbc534822e5c892bbed1bf5` | dont's reallocate list of processed msgs | Partially applicable | Not present: `Destination.cpp:497-500` still constructs a new `std::list receivedMsgs` for each drain pass. The allocation optimization is relevant, but it is paired with 001 and must retain the local repeated-drain/d... — Pair with 001: add a persistent processed container/member, clear it after handling, and swap/reuse it so the drain loop does not allocate each pass. Preserve exception/weak-owner safety. Add a stress/concurrency regression if the drain seam exists; no wire/persisted change. |
| 003 | `664bf6a1e888df9d289a2de405cf31b4d5d14d9c` | don't generate excessive number of tags for DHT/tracker datagram destination | Applicable (small local adaptation) | Not present: `libi2pd/Destination.cpp:2068-2079` raises `GetNumRatchetInboundTags()` to `ECIESX25519_MAX_NUM_GENERATED_TAGS` when the first datagram destination is created. `libi2pd_client/TorrentsTunnel.cpp:326-333`... — In `TorrentsTunnel::Start`, save `GetNumRatchetInboundTags()` before the call and restore it after `CreateDatagramDestination` (ideally even on allocation failure via a scope guard), preserving configured/nonzero values and the zero-means-standard contract (`Garlic.h:512-527`). Add a regression with a destination/session asserting the tag count is unchanged and the datagram destination still exists; cover configured 0 and nonzero values. No wire format change; security/bounds positive (avoids excess tag generation). |
| 004 | `50ccc5526510e32345de8b24418053a3b2123c55` | give priority to partially downloaded piece | Applicable | Not present: `libi2pd_client/Torrents.cpp:4396-4421` sorts eligible pieces by `(index, numPeers, random)` only. Local pieces expose `HasData()` (`Torrents.cpp:2227-2231`) and may also be backed by a scratch claim (`Pi... — Change the third tuple key (or add a deterministic priority component) so pieces with partial buffered data sort ahead of untouched pieces within the highest priority and rare-piece ordering. Use a helper covering both `m_Data` and a scratch/claimed partial piece so large-piece scratch downloads are not demoted. Add a focused test in `test-torrents-requests` (eligible equal-rarity pieces, one with partial data) asserting the partially downloaded piece is selected first, with a clean control when both are empty/complete. No wire format change. |
| 005 | `55fde4b6344fef71963ebcd393c814879c153cef` | fix end address of 198.18.0.0/15 in reserved IPv4 ranges | Already present | Local matches the fix: `libi2pd/util.cpp:838` has `address_pair_v4("198.18.0.0", "198.19.255.255")`; the reserved-range classifier is pinned by `tests/test-routerinfo-firewall.cpp:85-86` (198.18.0.1 and 198.19.255.254... — No code change. Optional boundary strengthening: add 198.19.255.255 (blocked) and 198.20.0.0 (accepted) to `test-routerinfo-firewall.cpp`/`test-proxy-auth.cpp` to pin the exact upper end. |
| 006 | `5ba20005423cb3172fbd1f41bec2f237052eea8e` | Merge pull request #2636 from thomschlie/fix-reserved-range-198-18 | Already present (merge-only; carries 005) | Merge tree is identical to `55fde4b6` (verified via commit tree SHAs); the patch is the same one-line `util.cpp` change already present at line 838. No conflict resolution or independent behavior. — No action; disposition is carried by row 005. |
| 007 | `a467aaae0818fde10b68ffeb9fe5f551cf26e061` | restore blocks for completed but failed piece | Already present / stronger | Local `Piece::MarkCorruptLocked()` (`libi2pd_client/Torrents.cpp:2417-2426`) increments the epoch and allocates a fresh `std::vector<BlockStatus>(GetNumBlocks(m_Size), Missing)` even when `m_Blocks` was reset on compl... — No code change. Existing invalidation/verification tests (`test-torrents-verify-parity`, `test-torrents-requests`) cover corrupt/mismatch invalidation; optionally add a direct complete-piece failure test asserting mis... |
| 008 | `07e01ca79ca5e0211abe6f50aac44ff42f48cf4e` | turn on/turn off DHT through RPC | Adapted-required | Not present: local JSON-RPC registry (`libi2pd_client/TorrentsRPC.cpp:307-319`) has `session-get`/`session-stats`/`dht-stats` but no `session-set`; `HandleSessionGet` reports `dht-enabled` from `SupportsDHT()` (`351-4... — Implement `session-set` in the local RPC dispatch with strict JSON object/`dht-enabled` bool validation and typed errors (outer `HandleRequest` catches exceptions, but invalid arguments should not be treated as a parse error blindly). Add service-thread `StartDHT`/`StopDHT` using weak owners, transfer generation and `m_Stopping` checks; preserve the configured/persisted DHT filename (including transient `\0` semantics from `ClientContext.cpp:3004-3009`); when isolated storage is enabled create/attach the DHT storage worker before starting and retire it safely on stop/tunnel teardown; publish DHT enabled state atomically or behind the tunnel's synchronization for cross-thread `session-get`... |
| 009 | `3835d09efc722c92fa86c8c31930477315c1abb2` | resest datagram receiver on DHT stop | Already present / stronger | Local `TorrentsDHT::Stop()` (`libi2pd_client/TorrentsDHT.cpp:843-862`) calls `m_DatagramReceiver.Reset()` for the DHT's own token registration; `Start()` re-registers it (`786`, `813-832`). Unlike upstream's destinati... — No code change needed. Note in the 008 tests that DHT stop removes only DHT's registration and keeps the tunnel raw/tracker receiver intact; if adding dynamic StopDHT, assert no DHT receiver remains while tracker resp... |
| 010 | `1c2da56b5f990d2f23ba4187a49d9fc6c351a4ed` | fixed linker error | Incompatible/omitted | Changes `Makefile.mingw`; that legacy GNU make file does not exist in the fork (local build is CMake/Ninja via `build/CMakeLists.txt`). Windows bcrypt linkage is already handled by local CMake (see row 011). — No action; do not reintroduce GNU make. Ensure CMake Windows link coverage remains (row 011). |
| 011 | `05ec8e8902dc9c64ab62fe9dc0836b03e0fd9df0` | fixed linker error | Already present / stronger | Local CMake has no `MINGW_EXTRA` list; Windows `BCryptGenRandom` users are in `i2pd_privsep` (`privsep/WindowsIpc.cpp:1086`, `privsep/WindowsSupervisor.cpp:31`), and `i2pd_privsep` publicly links `advapi32 userenv bcr... — No code change. Optional static CMake contract check that every Windows target using BCrypt links `i2pd_privsep`/`bcrypt`; dynamic Windows link validation remains pending manual CI. |
| 012 | `01bb7cb7cb418129d8f4ee647346c4f5994569c7` | start and cancel torrent verification | Already present / stronger (superseded chain) | Local already has an asynchronous local-verification engine: `Torrent::RequestLocalVerification`/`RequestLocalVerificationForExistingFiles` (`Torrents.cpp:4020-4079`), `BeginLocalVerification`/`ApplyVerification`/`Nex... — No new verification engine or stop-token import needed. Keep local per-piece disk verification and status; implement the RPC start path in row 013. If desired, tests should continue pinning cooperative cancellation on... |
| 013 | `bfeb5bf1198b46e048a6fe3b1e11668bf5dae2bf` | torrent-verify RPC request | Adapted-required | Not present in RPC: `TorrentsRPC.cpp:310-319` lacks `torrent-verify` and `HandleTorrentVerify`; `recheckProgress` already returns `torrent->Verification().Fraction()` (`TorrentsRPC.cpp:744-745`). The local native/cont... — Add `torrent-verify` to `JSONRPCHandler::methods` and validate `arguments`/IDs using the bounded `GetTorrentIds`/RPC conventions; expose a tunnel method that resolves the weak torrent under `m_TorrentsMutex` and posts to the service thread with weak-owner/generation checks (no raw `this`). Adapt behavior to local policy: either require the local paused precondition or explicitly stop a running torrent on the service thread before verification and restore it after completion according to local admin-state semantics; do not copy upstream's unlocked `.at("arguments")` assumptions or TODO first-ID-only handling without bounded validation. Use local `RequestLocalVerification(true, true)` so pa... |
| 014 | `81b2609447df0b0f5526ab85dc1fd9845a93c90d` | use atomic for checke pieces counter | Already present / stronger | Local replaces upstream's unsynchronized counter with mutex-guarded `TorrentVerification { generation, total, checked, invalid, errors, active }` (`TorrentsControl.h:245-254`); reads copy under `m_VerificationMutex` (... — No code change; optionally extend the parity test to check concurrent `Verification()` reads but no raw atomic counter should be introduced. |
| 015 | `8cb84362699d37b1dabfb7caa409d48766c302f9` | fixed typo | Already present / equivalent (upstream bug absent) | Upstream typo was in `GetRecheckProgress()` and the raw-`this` async capture introduced by 012/013. Local has no `m_IsVerifying` flag or `GetRecheckProgress`; `Fraction()` is computed from mutex-protected counters and... — No change. Keep local progress calculation as the single authority. |
| 016 | `c49edb3d6c727919323aba4ee0623851ca656b65` | use jthread instead thread | Incompatible/omitted (superseded by 017) | Local `RunnableService` deliberately owns a `std::thread` with explicit join/detach/idempotent restart/idle-drain guards (`libi2pd/util.h:251-296`, `libi2pd/util.cpp:87-130`); replacing it with `std::jthread` would ch... — Do not import this experimental change; preserve the local explicit `std::thread` lifecycle. No test change. |
| 017 | `5abcd070b4102b08db1562c4dff003f1e967d5a2` | changed back to std::thread due to clang issues | Already present | Local uses `std::thread` in `RunnableService` (`util.cpp:98`, `util.h:296`), matching the final upstream state and the fork's safe lifecycle implementation. — No action. |
| 018 | `ed4f10a7fadd2da54e618e5073ecfcb5dea14423` | check .magnet file name size | Already present / stronger | Local bounded magnet recovery enumerates only `.openi2pd-state`, reads with `ReadFileBoundedNoFollow`, and requires exact 47-byte `<40-hex>.magnet` filenames and matching info hash (`libi2pd_client/TorrentsTunnel.cpp:... — No code change; upstream `stem().substr(0,40)` is unnecessary and would weaken local exact-name binding. Keep exact filename/hash validation. |
| 019 | `9fbc41c9bbbbbd6b5219f5ad505d8a088e1bf7c6` | SAM: send each datagram subsession with its own version | Already present / stronger | Local `DatagramDestination::SendDatagramTo` accepts a per-call `DatagramVersion` and `SendDatagram` resolves framing per send (`libi2pd/Datagram.cpp:153-160, 178-199`; `libi2pd/Datagram.h:461-468`), so no session-glob... — No code change. Preserve per-send version dispatch and tests. |
| 020 | `076529e90a57a2ac58dd7e664c82c4bbc3600ad4` | Merge pull request #2640 from pobregat0/sam-datagram-subsession-version | Already present (merge-only; carries 019) | Merge tree is identical to `9fbc41c9` (verified tree SHAs); no independent behavior or conflict resolution. — No action; disposition carried by row 019. |
| 021 | `1a7c874c5fa0af1fcf9c0cdea72a61b20b838f68` | check if number of deleted routers exceeds total number of routers | Applicable | Local still has signed `int updatedCount = 0, deletedCount = 0, deletedFloodfillsCount = 0;` and unclamped increments/unsigned subtractions (`libi2pd/NetDb.cpp:2140`, `2214-2215`, `2244-2248`). The local snapshot/pres... — Adapt to local `SaveUpdated`: use `size_t` counters and clamp increments to `total`/`totalFloodfills` before subtraction as upstream does; keep pressure accounting and `checkForExpiration` semantics coherent, and never let a clamp lie about removed entries (only count entries actually queued for removal). Add a focused regression (extend `test-netdb-router-admission`/`test-netdb-persistence` or factor a pure helper for the count arithmetic) covering deleted routers/floodfills at and beyond snapshot totals and ensuring no underflow; static source contract if no direct SaveUpdated seam exists. No wire/persisted format change. |
| 022 | `0b20dd6385de5ef0d2a7f6559b7c199653060101` | catch stoul exceptions in killstream and limittransit commands | Incompatible/omitted | Upstream modifies `daemon/HTTPServer.cpp`, which is deliberately absent in the fork (`docs/architecture.md:89-90`; `tests/check-build-system.cmake:329-331` asserts no removed HTTP console files); there are no `killstr... — No action; do not reintroduce the HTTP admin console. The local typed admin queue does not expose these browser commands. |
| 023 | `ad58b03255ba093769ba5d1e64edeff8c261e917` | Merge pull request #2641 from pobregat0/httpserver-stoul-guard | Incompatible/omitted (merge-only; carries 022) | Merge tree is identical to `0b20dd63` (verified tree SHAs); the only change is the removed `daemon/HTTPServer.cpp` file. No independent behavior. — No action; disposition carried by row 022. |
| 024 | `690315f7e1218075d69c561309fe461e4aaa02c9` | verify partially donwloaded torrents | Already present / stronger | Local per-piece verification already handles partial torrents and `.part` files: `TorrentFile::OpenLocked` appends `.part` while `m_IsPart` (`libi2pd_client/Torrents.cpp:1586`), startup discovery marks `.part`/final f... — No import of upstream's whole-torrent `Verify()` needed. Keep local per-piece/disk-service verification and `.part` handling. If row 013 adds RPC `torrent-verify`, preserve partial-torrent support (`includeIncomplete=... |
| 025 | `8a7e13ff99f75eb6297cae2522c3710dc2375907` | Add files via upload (PuszkaPandory family certificate) | Applicable (asset import; trust/inventory review required) | File is absent locally (`contrib/certificates/family/` has only gostcoin, i2pd-dev, i2p-dev, mca2-i2p, stormycloud, volatile). Inspected upstream certificate is self-signed ECDSA P-256 (`prime256v1`), CN/issuer `Puszk... — Add the exact upstream certificate bytes, add `contrib/certificates/family/PuszkaPandory.crt` to `docs/file-headers.md` and OpenBSD `PLIST` (and verify no other explicit inventory is missed). Treat this as a trust-anchor addition requiring maintainer/security acknowledgement; preserve upstream provenance and public-certificate-only handling. Add/update static packaging/documentation checks as needed; no binary code or wire-format change. |
| 026 | `f58f87ea548ecbf97a1944942e778c9073728d07` | Merge pull request #2642 from papuga69/add-puszkapandory-family | Applicable (merge-only; carries 025) | Merge tree is identical to `8a7e13ff` (verified tree SHAs); only the certificate file is added. — No independent action; apply row 025 and record provenance. |
| 027 | `9666bfa6263ff77b828f34ddf8bc2ab23c04b1da` | guard std::stoi in BOB outport, inport and newkeys handlers | Already present / stronger | Local BOB already uses non-throwing strict parsing: `ParseBOBPort` with `std::from_chars` and explicit `Empty/Invalid/OutOfRange/Ok` results (`libi2pd_client/BOB.cpp:112-126`), `ParseSmallUnsigned` for key types (`157... — No code change. Upstream's try/catch approach is superseded; keep `std::from_chars` and existing tests. |
| 028 | `6a3e2028acde2c0dcc6eaaea4790b46bb34792e1` | Merge pull request #2643 from pobregat0/bob-command-port-parse | Already present (merge-only; carries 027) | Merge tree is identical to `9666bfa6` (verified tree SHAs); no independent behavior. — No action; disposition carried by row 027. |
| 029 | `51facd601ee19475007164bb2e512d359f92cd26` | build/CMakeLists.txt: bump minimum cmake to 3.10 | Already present / stronger | Local requires CMake 3.24: `build/CMakeLists.txt:13`, `android/app/src/main/cpp/CMakeLists.txt:14`, `build/windows-manual/CMakeLists.txt:4`. — No code change; 3.24 floor supersedes upstream 3.10. |
| 030 | `16d0e0e167d069fea9cf7dbca88b3a8ef48ecbf8` | Merge pull request #2644 from fkobi/patch-2 | Already present (merge-only; carries 029) | Merge tree is identical to `51facd60` (verified tree SHAs); no independent behavior. — No action; disposition carried by row 029. |
| 031 | `ccab0ac0915fdcbf900580f1cca6d18e8ac054d8` | homebrew: fall back to openssl@4 when openssl@3.5 is not installed | Incompatible/omitted | Upstream edits `Makefile.homebrew`, which is absent locally (no GNU make). Local CMake/Homebrew workflows already select the OpenSSL branch explicitly: `.github/workflows/build-linux-openssl3.yml`, `build-linux-openss... — No action; do not reintroduce legacy Homebrew makefiles. Keep the manual branch workflow contract. |
| 032 | `9a7cc902aec271e6ebe0db03dbe07d81d095043c` | macos: fix data directory ignoring $home | Incompatible/omitted (different local path policy) | Upstream has a `MAC_OSX` branch that divides a string by `"/Library/Application Support"` (leading slash resets `dataDir` and ignores `$HOME`). Local `libi2pd/FS.cpp:298-318` has no `MAC_OSX` branch; on all non-Window... — No code change for this upstream fix. If desired, correct the stale FS.h path documentation separately without changing behavior; do not change persisted data paths without migration. |
| 033 | `f5ecba0d1fe26fd8e57458f353335115438b14a9` | Merge pull request #2645 from jpk68/homebrew-openssl-fallback | Incompatible/omitted (merge-only; carries 031) | Merge tree is identical to `ccab0ac0` (verified tree SHAs); only absent `Makefile.homebrew` changes. — No action; disposition carried by row 031. |
| 034 | `358369995ab9aa467e94934d52857afd559f5c96` | Merge pull request #2646 from jpk68/fix-macos-datadir | Incompatible/omitted (merge-only; carries 032) | Merge parents are `f5ecba0d` (which already includes homebrew change 031) and `9a7cc902`; the API patch against the first parent is only `FS.cpp` (032), and the merge tree combines both branches without conflict resol... — No independent action; disposition carried by row 032 and row 031 for the first-parent branch. |
| 035 | `3dede084a078d8e4a810c5df83e675de9960e2e7` | initial announce interval ranges depends on number of torrents | Applicable | Not present: local `libi2pd_client/TorrentsTunnel.cpp:4923-4929` still uses fixed `TRACKER_INITIAL_REQUEST_INTERVAL_VARIANCE` (`TorrentsTunnel.h:112-113`). The loop iterates a `GetTorrents()` snapshot (`TorrentsTunnel... — Add `TRACKER_INITIAL_REQUEST_BATCH_SIZE = 50` and scale the initial variance modulo by `count / batch + 1`, using a size_t/64-bit-safe computation and clamping if needed; derive `count` once from the same `GetTorrents()` snapshot used for the loop (not an unlocked mutable map). Add a focused regression or extract a pure helper tested with 0/1/50/51+ torrents, preserving immediate-request threshold behavior. No wire/persisted format change. |
| 036 | `aec25b35267b05b3078aa06001c6577ae4fdb4db` | libi2pd: check streaming option, tunnel clove lengths before reading | Already present / stronger | Local `Stream::ProcessOptions` already bounds option parsing with `optionOffset`/`optionSize`/`optionEnd` and `hasOption` guards before delay, FROM identity (`FromBuffer` + length), max packet size, offline signature... — No code change. Optional regression: extend `test-streaming-packet-ownership.cpp` (which already exercises `ProcessOptions`) with truncated DELAY/FROM/MAX_PACKET_SIZE/OFFLINE options and a short TunnelTest clove case... |
| 037 | `55538d493c17897167926391adff4a4869e2da78` | Merge pull request #2648 from jpk68/read-length | Already present (merge-only; carries 036) | Merge parents are `3dede084` and `aec25b35`; the API patch against the first parent is only the `Streaming.cpp`/`RouterContext.cpp` changes of 036, and the tree combines both branches without conflict resolution. — No independent action; disposition carried by row 036 (and row 035 for the first-parent branch). |
| 038 | `04a20a0d05a9480e71e8821cb98ba0c696145492` | recognize and don't write to padding files | Adapted-required | Partial: local already recognizes BEP 47 `attr=p` in `Torrent::ParseFiles` (`libi2pd_client/Torrents.cpp:3268-3279, 3401`), stores `TorrentFile::m_Padding` and exposes `IsPadding()` (`Torrents.h:506-510, 605, 628`), a... — Adapt to local storage/verification model: after validating offset/length bounds, make `TorrentFile::Save` return true without opening/creating and `Load` zero-fill and return true when `IsPadding()`; set padding files non-part (`m_IsPart = !m_Padding`) or skip them in startup `ProbePayload`/existence checks, capacity allocation, completion/promotion/rename and deletion; ensure `GetPieceFileFragments` still covers padding bytes and `VerifyPendingPayload`/`ReadVerifiedBlock`/`WriteVerifiedPayload` hash zeros through `Load`/no-op `Save`. Add tests using a multi-file torrent with whole-piece and tail padding blocks asserting no padding file is created/opened, verification succeeds with zeros... |
| 039 | `5e44ee4e72e44e7cee06bb82c52c879eca86a36b` | copy LeaseSet2 buffer to buffer with leading store type | Incompatible/omitted | Upstream changes only the removed browser HTTP console (`daemon/HTTPServer.cpp`), which does not exist locally. Local native TUI/reporting prints LeaseSet metadata fields directly (`daemon/TuiServerCommon.cpp:608-641`... — No action; do not reintroduce the browser console or web asset path. No equivalent local bug was found. |
| 040 | `5ba569ed2d859173042f8d995cd2c5a796f7fe06` | Do not drop active stream when packet 1 is lost | Applicable | Not present: local `Stream::HandleAckSendTimer` has the same condition `if (m_LastReceivedSequenceNumber == 0 && m_SequenceNumber == 1)` without checking whether out-of-order packets are already saved (`libi2pd/Stream... — Make the condition `... && m_SavedPackets.empty()` while preserving the SYNACK/attempt logic and service-thread access discipline. Add a focused regression in `tests/test-streaming-packet-ownership.cpp` (or a new registered streaming test) using the existing test-access/friend seam to set open stream state, save a packet with sequence 2 (`m_LastReceivedSequenceNumber==0, m_SequenceNumber==1`), trigger the ACK timer/condition, and assert the stream remains open and can continue; include the negative case with no saved packets still terminating after attempts. No wire format change; improves interoperability with lossy peers. |
| 041 | `69aad8a5164fd4eb94b8991a87b64f417bde4a8c` | Merge pull request #2649 from freeacetone/patch-1 | Applicable (merge-only; carries 040) | Merge tree is identical to `5ba569ed` (verified tree SHAs); only the one-line `Streaming.cpp` fix is carried. — No independent action; implement row 040 and record the merge provenance. |
| 042 | `c1a65ac87b578bb7f92b8380567a6fc0a80dac7d` | don't request blocks from padding files | Adapted-required | Not present in the required form: local has `TorrentFile::IsPadding` and HTTP plan awareness but no padding block initialization (`SetPaddingBlocks`/`SetPaddingBlock` absent). Local pieces use `std::vector<BlockStatus... — Adapt with local Piece API: add a mutex-guarded `SetPaddingBlock(offset)` that validates aligned range against `m_Size`, zeros `m_Data` (allocating the buffer if needed), marks the block `Available`/not `Missing` without creating peer requests, and handles piece completion; for a whole-padding piece verify the zero-byte SHA-1 against the metainfo hash and mark complete/verified only on match (do not silently mark unverified content complete, because local `IsSelectedComplete`/advertising require verification). Call `SetPaddingBlocks()` after files, `m_FileEnds` and pieces are all built in `ParseInfo`, preserving BEP 47 offsets and local epoch/thread-safety rules. Skip padding files in `Sa... |
| 043 | `48ca0f68e49741dbd6557651163f03eed7db8bd5` | fixed typo | Applicable (dependent correction for 042) | Local has not yet implemented `SetPaddingBlock`; upstream fixes the length calculation from `(offset + BLOCK >= m_Size) ? BLOCK : ...` to `<=` so the final short block gets the correct remaining length. This correctio... — Implement the corrected formula (`offset + REQUEST_BLOCK_SIZE <= m_Size ? REQUEST_BLOCK_SIZE : m_Size - offset`) as part of row 042, including the aligned-range precheck. Cover the final short/partial block in the row 042 padding tests; no separate wire/persisted impact. |
| 044 | `979a20745e5402cae2a2ca8ae79edb62cbb6de1c` | agree Bob's ephemeral keys with Alice's static key for follow-on NSRs if post-quantum crypto | Already present | Local ratchet rewritten around fresh-NSR splits: `ECIESX25519AEADRatchetSession.cpp:1312-1437` generates a fresh ephemeral (`GenerateEphemeralKeysAndEncode`), fresh ML-KEM `Encaps` (`1375`), then performs `AgreeNonZer... — No code change. Existing hybrid interop in `test-eciesx25519-ratchet-session.cpp:910-914` remains the regression (pending CI). If a Java interoperability mismatch is later observed, revisit as a protocol-parity task r... |
| 045 | `2aed0b7e219ce987514e6626878368faa2173817` | save post quantum cipher text block for next NSR | Already present | Local has no `m_NSRCK`/`m_EncryptedCT` reuse state; `ECIESX25519AEADRatchetSession.cpp:1369-1385` calls `Encaps` and `Encrypt` fresh for each reply and `RestoreNewSessionState()` (`1052-1058`) resets handshake state.... — No code change. Keep hybrid tagset/exhaustion and interop tests. |
| 046 | `77ffa86ecde8cc2ef30d4071c75f56a31cb98239` | store unencrypted cipher text for NSR | Already present | Local never stores/relays an unencrypted KEM ciphertext for a later NSR; each `CreateNewSessionReplyMessage()` (`ECIESX25519AEADRatchetSession.cpp:1372-1384`) creates and encrypts fresh ciphertext. No `m_NSRCT` member. — No code change. |
| 047 | `f0a9258b2ccb3909a67d068b6b3e75d07c80a3ef` | restore nonce together with CK | Already present | `RestoreNewSessionState()` at `ECIESX25519AEADRatchetSession.cpp:1052-1058` resets `m_N = 0` together with H/CK before each reply; no stored-CK swap exists. — No code change. |
| 048 | `dc10909f18993e79f7ca37bd537b5039572521d6` | convert base32 to lower case from magnet link | Already present | Local `ParseTorrentMagnet()` (`libi2pd_client/TorrentsControl.cpp:64-150`) folds lower-case base32 to upper-case bits (around `111-125`) and accepts a bare 32-char base32 topic; it rejects malformed input without logg... — No code change. Continue using `ParseTorrentMagnet`; do not import upstream raw magnet logging (can leak operand text). |
| 049 | `524b63d0de79fa0170038d73fa1097288e30e8a5` | verify only full piece | Already present | Local `Piece::CoversPayload()` (`libi2pd_client/Torrents.cpp:1948-1960`) requires every fragment to cover exactly `m_Size`, and `Piece::WriteVerifiedPayload()`/`VerifyPendingPayload()` (`1962-2000`, `2148+`) require f... — No code change. Existing scheduler/verify-parity tests cover incomplete/full piece separation. |
| 050 | `3bb0205ddc5dcf59bf5914af74b503d5a3edb867` | chore: fix compiler warnings | Already present | Local does not carry the warned code paths: ElGamal constants are `[[maybe_unused]]` (`libi2pd/Crypto.cpp:229-233`), `Timestamp.cpp:572-601` formats digits directly (no `sprintf`), and local `TorrentsTunnel.cpp` has n... — No code change. |
| 051 | `69448ca3e52ff1590a0628d4db3c189bd30c0c39` | exclude pad files from files response | **Applicable** | `libi2pd_client/TorrentsRPC.cpp:918-934` `JSONRPCHandler::GetFiles()` loops all `torrent->GetFiles()` and emits padding entries. `TorrentFile::IsPadding()` exists (`libi2pd_client/Torrents.h:605`); `wanted`/`prioritie... — Minimal local change: skip `it->IsPadding()` in `GetFiles()` while still advancing `ind` so `bytesCompleted` keeps the original file index. Coordinate with the earlier padding-write/request work (or record deferral for it) before claiming complete padding support. Regression: extend the existing RPC test in `tests/test-torrents-security.cpp` (around `1529-1620`) with a multi-file metainfo containing `attr: p`; assert `files` omits the padding entry and `bytesCompleted` matches the non-padding file. No I2P wire/persistence change; JSON-RPC response shape changes (client-visible), so keep native TUI/Android file-list consumers aligned. Risk: clients using `files` array position as file prio... |
| 052 | `dc62a86c51f473484878742ba2bebd861865c1b1` | Merge pull request #2651 from jpk68/fix-warnings | Merge-only | Merge of `3bb0205d`; API first-parent patch is identical to child, no conflict-resolution behavior. Disposition carried by index 050. — No action. |
| 053 | `86bf1cf7ce189c3c932e3cd6d82878bb8ead95ec` | eliminate extra copy of response | Incompatible/omitted | Changes `daemon/HTTPServer.cpp`/`.h` (`SendReply`, `m_Tokens`), which do not exist locally (browser console removed; only static prohibition references remain in `tests/check-build-system.cmake:329-331`). — No action; do not reintroduce HTTPServer/web assets. |
| 054 | `6575efa07aaa1c7ca4dd7bcc5b44c91101549a22` | don't update our external IP with unspecified address | **Applicable** | Local `SSU2Session::HandleAddress()` (`libi2pd/SSU2Session.cpp:3513-3565`) checks `transports.IsInReservedRange(ep.address())` before `i2p::context.UpdateAddress()`. Local `util.cpp:828` returns `false` for unspecifie... — Minimal change: reject `ep.address().is_unspecified()` (or a shared publishable-external-address predicate) before updating; log a non-secret warning with endpoint/source. Add focused regression in `tests/test-ssu2-control-plane.cpp` or `tests/test-ssu2-preauth.cpp` (helper or session fixture) proving unspecified and reserved endpoints do not change published address while a normal same-family PeerTest address still does. No wire change; Java 2.14.1 parity preserved. |
| 055 | `5e357d36f6859aa6723b568d60527adf51cccee7` | don't set padding block from completed pieces | Incompatible/omitted (dependency) | Local has no `SetPaddingBlocks()`/per-piece `SetPaddingBlock()` mechanism (`grep` confirms); padding is a `TorrentFile::m_Padding` flag set at parse (`Torrents.cpp:3268-3401`) and currently only consumed by `TorrentsH... — No direct code change. If the earlier padding-block port is approved, ensure padding markers are derived only for incomplete pieces and never from a completed-but-padding state; otherwise record as omitted with the pa... |
| 056 | `f8df1d13f50545672ebf951c9ef1828ea524719e` | fixed malformed log message | **Applicable** | Local `SSU2Session.cpp:1434` still passes `m_Version` (`uint8_t`) directly: `LogPrint (eLogWarning, "SSU2: SessionRequest version ", m_Version, " message too short ", len);`. Local `LogPrint` generic scalar path (`lib... — Minimal change: `static_cast<int>(m_Version)` (or `(int)m_Version`) and scan SSU2/NTCP2 for equivalent uncast byte operands in logs. Add a log-sink/regression assertion (use `tests/log-support.cpp` sink or a `test-ssu2-*` malformed-request fixture) that the version appears as decimal text, not a control byte. No wire/secret impact. |
| 057 | `1aee4bb30f894934046cb6624ec498c7bfca192a` | verify completed torrent | Already present (superseded) | Local has no `m_VerifyingTorrent` future / `VerifyAndCompleteTorrent`. Completion is gated by `TorrentsTunnel::CompleteTorrent()` requiring `torrent->AreAllSelectedPiecesVerified()` (`libi2pd_client/TorrentsTunnel.cpp... — No code change. Existing `test-torrents-verify-parity`, `test-torrents-scheduler`, `test-torrents-engine-interop` cover the invariant; if desired add one scheduler assertion that completion is withheld while any selec... |
| 058 | `2f19a1297c55dcb8a50c84e1642989f4d0121d87` | escape user strings in web console to prevent XSS | Incompatible/omitted | Browser console removed (`daemon/HTTPServer.cpp` absent). Local proxy pages already escape client-supplied host/path/jump via `HTTPProxy.cpp:486` `EscapeHTML` and uses it at `1706-1716`, `2196-2257`; no web console eq... — No action; retain local `EscapeHTML` and proxy escaping tests (`test-http-proxy-limits.cpp:357-385`). |
| 059 | `75b65746eb0cb8fcaa6f3d6dbe0e33bdba7b7348` | Merge pull request #2656 from pobregat0/console-escape-xss | Merge-only | Merge of `2f19a129`; no independent change; both touch only removed `daemon/HTTPServer.cpp`. — No action (same incompatible disposition as index 058). |
| 060 | `21090583d68365d2d0ede1e1dc76f0fcdf5d0b21` | use intrusive list for SSU2 packets list | Deferred | Local SSU2 receive ownership was deliberately redesigned: `SSU2.cpp:663-857` uses `ReceiveHandler::PacketOwner` (`unique_ptr`), `ReceiveBatch`, exception-guard release, capacity admission and `std::list<Packet *> m_Re... — Defer optional allocation optimization. No code change required for correctness. If ever pursued, add ownership/exception/queue-saturation regressions and audit pool free-list/lifetime rules first. |
| 061 | `eac81a09be253bde1ff3cc9dc6c26a9e64749123` | use format for GetDateString if available | Already present | Local `Timestamp.cpp:572-601` implements bounded manual digit formatting with `gmtime_r`/`gmtime_s` null checks and year range clamp; avoids `std::format` entirely (matches AGENTS: `std::format` not assumed on support... — No action. |
| 062 | `e395d06a8982a377a2c64194fa1c57724e919859` | fixed Mac OS X build | Incompatible/omitted | Only guards the `std::format` branch added by index 061 (`MAC_OSX`); local has no `std::format` branch or `MAC_OSX` conditional in `GetDateString`. — No action. If `std::format` is ever introduced, guard it under the project facility-availability policy instead. |
| 063 | `1032656cda8ad1fc478850df1ba86865fa0a0a0c` | fixed warning | Deferred | Fixes unused capture in upstream `util.h` intrusive `ReleaseMt` helper introduced by index 060; that helper does not exist locally. — No action unless index 060 is ported. |
| 064 | `3ae3c99b7d6e00fbd3b0dd2740dc997fabf55fc4` | don't recreate list for every processed packets batch | Deferred | Depends on index 060's intrusive `m_ProcessedPackets` design; local `HandleReceivedPacketsQueue()` swaps into a local `std::list<Packet *>` (`SSU2.cpp:843-853`) and releases through exception-safe `HandleReceivedPacke... — No code change. Keep local ownership model; if performance work is requested, benchmark allocation paths and add queue-saturation/exception tests. |
| 065 | `117364a0dc7b8cad861d61024707aa068f9d746c` | size DatabaseStore message to leaseset length | Already present | Local `I2NPProtocol.cpp:396-460` allocates `NewI2NPMessage(DATABASE_STORE_HEADER_SIZE + reply-token block + leaseSet->GetBufferLen())`, checks `required > m->maxLen`, and always writes the 36-byte reply-token block wh... — No action. Optional note: `required > m->maxLen` is checked after allocation; `NewI2NPMessage(size)` currently always returns a live buffer (throws on allocation failure), but moving the bound check before dereference... |
| 066 | `9feda69d08ebe646ae938b8e634b06ea88184e64` | Merge pull request #2660 from pobregat0/databasestore-leaseset-overflow | Merge-only | Merge of `117364a0`; same file/hunks, no independent conflict resolution. Disposition carried by index 065. — No action. |
| 067 | `a2cc539a1518b6d2898e0ee0f3bf1b2df45363d4` | make GOSTR3411_2012 incremental hash match single-shot result | Already present | Local `Gost.cpp:927-975` already buffers input in a vector and delegates Finish to `GOSTR3411_2012_512/256` (same fix, with null/empty guards). Local regression `tests/test-gost-hash-streaming.cpp` is registered at `t... — No action. |
| 068 | `53d30e84130eb344c9e889d7381ef1366d0af000` | Merge pull request #2661 from pobregat0/gost-incremental-hash | Merge-only | Merge of `a2cc539a`; no independent change. — No action. |
| 069 | `b0a9dc3737398f944bb19f15e885de1d5761b4fd` | libi2pd: don't throw on macos if socket isn't opened | Already present | Local `NTCP2.cpp` has no `MAC_OSX` `m_Socket.cancel()` branch; `Terminate()` uses `shutdown(..., ec)` then `close()` (`864-868`), `Close()` uses `close()` (`895-899`), so the throwing macOS cancel path cannot occur here. — No action. If a macOS cancel path is added later, use the error-code overload. |
| 070 | `a3acaaa42e7e515ea3adb8ca13317f006532e57f` | Merge pull request #2662 from jpk68/ntcp2-throw | Merge-only | Merge of `b0a9dc37`; no independent change. — No action. |
| 071 | `a4891998062733ac4adbade8b960b598e37abd00` | libi2pd: verify remote leaseset before updating it in place | Already present | Local `Destination.cpp:600-701` builds a candidate LeaseSet/LeaseSet2 first (`makeLeaseSet()` with store-type handling, static-key binding and validity checks), then publishes via `insert_or_assign` only after `IsVali... — No action. Existing `test-leaseset-encrypted-freshness`, `test-leaseset-netdb-2.13-freshness` and destination/leaseset tests cover publication. |
| 072 | `15c289bee56392437ffceaf736ca816ed49fb611` | httpproxy: validate and escape addresshelper output | Partially applicable | Local HTML escaping is already stronger and centralized in `HTTPProxy.cpp:486-...` (`EscapeHTML`), used for jump-service host (`1706-1716`) and all addresshelper/outproxy pages (`2196-2257`); no need to move it to `HT... — Apply only the validation hardening: in the `.b32.i2p` branch require `pos + 8 == jump.length()`, require canonical minimum b32 length >= 52 (regular 52 / blinded 56+), and reject empty base64/verify final destination with existing AddressBook label rules. Keep local `EscapeHTML`. Regression: add tests (extend `tests/test-http-proxy-limits.cpp` with a small exported/helper predicate, or a focused proxy test) for `evil.b32.i2p.example`, short b32, trailing chars, empty jump, valid 52/56-char label, and ordinary base64. No I2P wire change; proxy page output unchanged for valid inputs. |
| 073 | `6a8fb1cfde402b280cde7b4e71852094c5fe26a2` | ssu2: ignore address block from unauthenticated peers | Already present (stronger) | Local `SSU2Session.h:382-392` `IsSSU2AddressBlockContextAllowed()` requires a known remote identity and allows Address only in `Established`, `SessionCreatedReceived` and `TokenReceived`; `SSU2Session.cpp:3513-3524` r... — No action. |
| 074 | `517b7276eaada4151754e8c1c9290fa0ceeb72bb` | Merge pull request #2663 from jpk68/random-hardening | Merge-only | Merge of `a4891998`, `15c289be`, `6a8fb1cf`; first-parent tree diff matches the three children (HTTPServer removal, Destination/LeaseSet/HTTP/SSU2Session/HTTPProxy changes), no extra conflict fix. Dispositions carried... — No action beyond the partial index 072 validation fix. |
| 075 | `6420b66373405de554ad4db33ad164f8b440437d` | return false in ElGamalDecrypt when decrypted value exceeds the buffer | Already present (stronger) | Local `Crypto.cpp:693-731` evaluates `bn2buf(b, m, sizeof(m))` in the failure flag (`718`), zeroes the 222-byte plaintext on failure, cleanses temporaries and clears BIGNUMs. `bn2buf()` itself rejects oversized values... — No action. |
| 076 | `216630141ab77982c91179a0f9287a838c671957` | Merge pull request #2664 from pobregat0/elgamal-decrypt-uninit | Merge-only | Merge of `6420b663`; no independent change. — No action. |
| 077 | `0c55911d6cebe72458c1b0ab37ec71c4c79dd089` | don't recreate list for received packets | Deferred | Part of index 060/064 intrusive SSU2 packet-list reuse; local uses stack `ReceiveBatch` + `m_ReceivedPacketsQueue` and swaps into a local list (`SSU2.cpp:801-853`), with no `m_ReceivedPackets` member. Allocation reuse... — No code change. Keep safer local ownership; revisit only with a measured performance need and ownership/queue-saturation tests. |
| 078 | `722165679cdf6e88303149006c733b102d81e053` | torrents: remove only own connection | Already present (stronger) | Local `Torrent::RemoveConnection()` (`Torrents.cpp:4782-4789`) uses `RetirePeerConnection(m_Connections, *remoteIdentHash, conn)`, which compares the exact connection identity before retiring; `EvictIdleConnection()`... — No action. Existing torrent concurrency/scheduler tests cover identity-keyed retirement; keep this pattern. |
| 079 | `3f1bf9999ce7930d47ab1a526ad0bf5401479ea9` | Merge pull request #2667 from freeacetone/torrents-remove-connection | Merge-only | Merge of `72216567`; no independent change. — No action. |
| 080 | `94976b15068f6f1d5a09d0efe1e37a1f9d0258b5` | reseed: beast with deadlines | Incompatible/omitted (local stronger) | Local `Reseed.cpp` already uses `RunWithDeadline()` (`144-190`), `PhaseBudget()` (`281+`), `RESEED_PHASE_TIMEOUT {45s}`/`RESEED_HOST_TIMEOUT` (`Reseed.h`), and cooperative `stop_token` cancellation across DNS/connect/... — No code change; keep local Asio+deadline implementation. Optional regression: add a stalled-peer/redirect-depth test if coverage is missing (existing `test-reseed-lifecycle`/`test-reseed-redaction` remain the main lan... |
| 081 | `09b06bd4d55d1fb0e84817e0f16a1e65d3a3aac3` | Merge pull request #2666 from freeacetone/reseed-beast | Merge-only | Merge of `94976b15`; no independent change; same incompatible/omitted disposition. — No action. |
| 082 | `d6ebb185f2e3be5d926cc126563f5e788ad8dfa7` | some cleanup. remove magic numbers | Incompatible/omitted | Cleanup of the upstream Beast reseed code introduced by index 080; local has no corresponding Beast/magic-number block and already uses shared HTTP/URL helpers with named bounds (`Reseed.h`/`Reseed.cpp`). — No action. |
| 083 | `b3ce4906e0d66f638e700cb7cccaebbab1fba169` | release ban list cleanup timer before deleting the io_context | Already present | Local `Transports::~Transports()` (`libi2pd/Transports.cpp:224-236`) explicitly resets `m_PeerCleanupTimer`, `m_PeerTestTimer`, `m_UpdateBandwidthTimer` and `m_BanListCleanupTimer` before resetting `m_Work`/`m_Service... — No action. |
| 084 | `81af0e2a7e4d74f23a1aea778073088234380282` | Merge pull request #2668 from pobregat0/transports-banlist-timer-destroy-order | Merge-only | Merge of `b3ce4906`; no independent change. — No action. |
| 085 | `36748a276c373c3a541040d113047d8ba9b0163d` | limit the number of redirects followed when reseeding | Already present | Local `Reseed.h:39` defines `MAX_RESEED_REDIRECTS = 5`; `Reseed.cpp:1913-1921` rejects redirects when `redirects >= MAX_RESEED_REDIRECTS` and passes `redirects + 1` to `HttpsRequest`/`YggdrasilRequest` for both scheme... — No action. Optional test: add a redirect-depth fixture over the existing local hook/test seam (`SetFetchHookForTesting`) if not already covered; do not import upstream redirect logging that includes raw URL operands. |
| 086 | `e3ef28cbb4fb4d0978422ae8e1de546eaf20a43b` | Merge pull request #2669 from pobregat0/reseed-redirect-depth-limit | Merge-only | Merge of `36748a27`; no independent change. — No action. |
| 087 | `0eb817123122f8bbb39b100fab2147ef3a32874c` | send HTTP/1.1 request | Applicable | `libi2pd/Reseed.cpp:1813-1826` builds a custom `i2p::http::HTTPReq` without setting `version`; `libi2pd/HTTP.h:136-140` defaults it to `HTTP/1.0` and `libi2pd/HTTP.cpp:427-432` serializes that literal. Upstream change... — Minimal change in `Reseeder::ReseedRequest` (`Reseed.cpp`): set `req.version = "HTTP/1.1"` and add a `Host` header built from the parsed URL (bracket IPv6; include non-default port if local URL grammar permits; never include proxy credentials). Keep proxy CONNECT path unchanged (`Reseed.cpp:1591-1597` already sets 1.1). Add a pure request-composition regression (e.g. in `tests/test-reseed-netid-url.cpp` or a new helper/test registered in `tests/CMakeLists.txt` under the existing reseed label) asserting exact request line, Host for IPv4/IPv6, `Connection: close`, and no credential leak. Wire impact: HTTP reseed request only; no I2P wire or persisted format. Risks: HTTP/1.1 keep-alive/chunk... |
| 088 | `1ee0a5980c60b7e09f1e43b3a5e57b241e3492c3` | fixed build with older boost | Incompatible/omitted | This fixes a `boost::beast::http::field` conversion/lifetime in `Reseed.cpp` on older Boost. Local reseed uses `i2p::http::HTTPReq/HTTPRes`, not Beast HTTP; redirect location is copied as a value (`std::string locatio... — No action; local equivalent is already lifetime-safe and has no older-Boost Beast dependency. |
| 089 | `5e9435a7851f9592067fc83ff027f490aebb0dcd` | fixed build with older boost | Incompatible/omitted | Follow-up direct-initialization spelling (`std::string location (res[...])`) in the same removed Beast path. Local uses `HTTPRes::get_header` returning `std::string` (`Reseed.cpp:1906`). — No action; no code path or compatibility gap locally. |
| 090 | `bf6c704d6bf47965673cc0c9d675ae41a5f507ff` | i2ptunnel: hold client data until http upgrade is confirmed | Adapted-required | Missing locally. `libi2pd_client/I2PTunnelHTTP.h:152-159` appends bytes after the header into `Output` unconditionally; `I2PTunnelHTTP.h:296-303` preserves `Connection: Upgrade`; `libi2pd_client/I2PTunnel.cpp:771-819`... — Implement a bounded upgrade hold in the server HTTP connection, not the raw upstream patch: expose `UpgradeRequested()` (and header/body boundary or header-only output) from `I2PTunnelHTTPHeader` for `ServerRequest`; add connection state for bounded pending bytes (e.g. `std::string` capped by existing header/stream bounds; fail closed/terminate on overflow); send only the header initially, buffer coalesced body/subsequent `Write` bytes, and release once a bounded `ServerResponse` status is exactly 101; on non-101 close/terminate or explicitly drop further client data without unbounded memory retention. Preserve gzip/response filtering, async-write lifetimes and no secret logging. Tests: e... |
| 091 | `6b3088c6653c044c61974a8c1d82eae3c0400db1` | Merge pull request #2671 from jpk68/auth-header | Applicable — merge-only (carried by `bf6c704d`) | The API diff is identical to `bf6c704d6bf47965673cc0c9d675ae41a5f507ff`; first parent `5e9435a7`, second parent `bf6c704d`. No independent conflict resolution observed. — No separate implementation; disposition follows row 090. |
| 092 | `cc43e231b8c7f4d650b586121da4d0f14e9d6cfc` | send choke if incoming queue is full | Adapted-required | Missing locally. `libi2pd_client/Torrents.cpp:6099-6103` on queue-full only sends a Fast reject and returns; it does not send CHOKE or revoke queued work. Local has a stronger reservation/choke transaction in `PeerCon... — On queue-full, preserve the Fast reject for the incoming request then invoke the existing revocation/choke transaction (e.g. `SetUploadAllowed(false)` or a named helper sharing its exception/close boundary) when not already remote-choked, so queued/load reservations are properly handled and CHOKE is sent once. Do not copy upstream's bare `m_IsRemoteChoked=true; SendChokeMsg()` because it would leave local queued uploads/loads live. Update/extend the static upload contracts if new call text is added. Add regression in `tests/test-torrents-scheduler.cpp` or `test-torrents-requests.cpp` (both registered and security/memory labeled) using `PeerRequestLedgerTestAccess` to fill the queue, feed... |
| 093 | `c4c5ad15f893c49fc7c4fdfb421925ca17390da0` | Tunnel: 5-record builds for 4-hop tunnels and short-build cover | Adapted-required | Missing locally: `libi2pd/Tunnel.cpp:56-68` (`PlanTunnelBuildRecords`) emits only `STANDARD_NUM_RECORDS` (4) or `MAX_NUM_RECORDS` (8); `Tunnel::Build` uses `numRecords <= STANDARD_NUM_RECORDS ? NewI2NPShortMessage() :... — Treat 093, 103, 106 and 108 as one local design change through the single `PlanTunnelBuildRecords` authority: add `MEDIUM_NUM_RECORDS = 5` and a deterministic/injectable cover choice for the short class; select the Short I2NP message for counts <= MEDIUM (local short capacity `I2NP_MAX_SHORT_MESSAGE_SIZE=4096` at `I2NPProtocol.h:200` fits 5×218+1; local `TransitTunnel.cpp:499-516`/`TransitTunnel.h:219-239` already validate and handle any ShortTunnelBuild record count up to `MAX_NUM_RECORDS`). Update `tests/test-tunnel-build-records.cpp` expectations and add deterministic tests for cover rate, 4-hop inbound/outbound 5-record class, 8-record class, exact serialized length and build-response... |
| 094 | `1f91307c4b1a90096fc7a5b28604704dca7d7a9d` | Merge pull request #2672 from pobregat0/tbm-5-record-cover | Adapted-required — merge-only (carried by `c4c5ad15`) | Merge of `cc43e231` and `c4c5ad15`; diff matches the carried commit, no independent conflict change. — Disposition follows 093; coordinate with 103/106/108 so the merged feature is implemented once. |
| 095 | `42e58c15d4af935299255d93483f9496ad3993e7` | handle log messages in batch | Applicable | Local `Log::Run` drains one record per lock/loop (`libi2pd/Log.cpp:768-780`: `while ((msg = m_Queue.Get ())) Process (msg);`) and then flushes. Local `Queue` already provides `GetSize()`/`GetWholeQueue(list)` with hea... — Adapt `Log::Run` to take a batch via `GetSize()` + `GetWholeQueue(std::list<...>)` when more than one record is queued, process in FIFO order, then flush once; keep the existing stop drain loop (`Log.cpp:784-786`) and `GetWholeQueue`'s `RecordDrain` behavior. Note local `Process()` still flushes the file stream per record at `Log.cpp:728-733`, so this mainly removes repeated queue locking unless file-flush batching is separately reviewed. Add/extend ordering/drain coverage in `tests/test-log-lifecycle.cpp` (registered at `tests/CMakeLists.txt:162`) with a multi-record batch and concurrent producer/stop boundary; run existing log/static contracts. No wire/persisted impact. Risk: low; do no... |
| 096 | `212532190a177c36e6b1eb3df6e9d2ab82eba249` | Improve openrc script (#2626) | Incompatible/omitted | Local OpenRC runscript is a deliberate foreground `supervise-daemon` service (`contrib/openrc/i2pd.openrc:35-43,116-142`), sets `command_user`, `I2PD_OPTS`, private 0700/0600 logs and has no `/etc/default/i2pd`/`I2PD_... — No action; preserve local service architecture and checks. |
| 097 | `253b060a179bd8e8a8044e9da96b56eeeed685a5` | limit number of incomplete messages. Evict older if full | Already present (stronger local bound) | Local `SSU2_MAX_NUM_INCOMPLETE_MESSAGES = 32` and cleanup timeout 10 s are defined in `libi2pd/SSU2Session.h:86-93`; both first-fragment (`SSU2Session.cpp:3671-3678`) and follow-on insertion (`3763-3775`) reject at ca... — No change required for this window. If exact upstream eviction behavior is ever wanted, add expired-entry eviction before the capacity rejection as an explicit memory-policy change (never raise the 32-entry/128 KiB ca... |
| 098 | `f20c084e8cac498bc541faf88ba16784fae54970` | limit number of incomplete messages for follow-on fragments. Evict older if full | Already present (stronger local bound) | Same local bounded table covers follow-on-before-first insertion at `libi2pd/SSU2Session.cpp:3763-3775`; both insertion sites use `>= SSU2_MAX_NUM_INCOMPLETE_MESSAGES` (32), and cleanup at `5688-5696` bounds lifetime.... — No change required; dependency on 097 is already satisfied by the local design. Keep the 32-entry policy and future fragment regression coverage aligned; do not adopt 256/5 s thresholds without separate memory-budget... |
| 099 | `6a2aacde7574986e32b6802da9b425e9326bcee9` | don't create/delete files for malformed torrent | Already present (stronger) | `libi2pd_client/TorrentsTunnel.cpp:3314-3328` rejects `!torrent \|\| GetError()!=eTorrentErrorNoError \|\| !IsValid()` before path reservation/persistence/disk jobs. Removal (`3663-3750`) requires `hasMetadata` from a non... — No code change needed. Optionally add a focused regression asserting malformed content creates no `.torrent/.resume/.state/.magnet`/payload and invalid-path removal does not touch outside files (existing torrent secur... |
| 100 | `8f51358f96b95da985fcfb217d6158610dc10c14` | SSU2: call FromNTCP2 on message completed by out-of-sequence follow-on | Already present | `libi2pd/SSU2Session.cpp:3745-3753` calls `it->second->msg->FromNTCP2 ()` immediately before `HandleI2NPMsg` in the out-of-sequence completion branch; the first-fragment completion branch also calls it (`3686-3690`).... — No change required. Optionally add a focused FromNTCP2 dispatch-header assertion if that seam is touched again. Merge 104 carries this commit. |
| 101 | `6c11b662b1bbe72540957e4d01e5c9b993191c1a` | TunnelPool: re-clamp variance on Reconfigure to keep hops within bounds | Already present (stronger/refactored) | `libi2pd/TunnelPool.cpp:88-103` owns `ClampTunnelLength` including phony-slot reservation; `TunnelPool::Reconfigure` (`388-404`) clamps both `inHops/outHops` and stored variances at runtime; constructor/selection also... — No change required. Merge 102 carries this commit. |
| 102 | `fb00bfec7f74729ef01ae924229f987949c21314` | Merge pull request #2675 from pobregat0/tunnelpool-reconfigure-clamp-variance | Already present — merge-only (carried by `6c11b662`) | Merge diff matches `6c11b662` relative to first parent `6a2aacde`; no independent conflict resolution. — No separate implementation. |
| 103 | `d6f991a6f04d6cfb1f0121939eda408b71ed7546` | Tunnel: match Java record-count class (hops + 1) in both directions | Adapted-required | Local `PlanTunnelBuildRecords(numHops,isInbound)` (`libi2pd/Tunnel.cpp:56-68`) computes `hopsIncludingPhony` for inbound only and maps <=4 to 4, >4 to 8; outbound 4 hops stays 4 and inbound 4 hops becomes 8, unlike Ja... — Implement together with 093/106/108 through the single `PlanTunnelBuildRecords` seam: compute creator-inclusive class for both directions (inbound already includes the phony hop), use `MEDIUM_NUM_RECORDS=5` for class <=5, choose 4 with deterministic cover 5 for class <=4, and 8 above; ensure `Tunnel::Build` chooses `NewI2NPShortMessage` for <=5 and records exact payload count. Update `tests/test-tunnel-build-records.cpp` and add Java-class/direction/cover assertions; `test-tunnel-build-records` is registered/labeled. No I2P wire/persisted change (ShortTunnelBuild record count 5 already valid); privacy improvement reduces direction disclosure. Risk: covers 4-hop outbound too; keep `ClampTu... |
| 104 | `afc9d2a4d9c9b3497e332078c407f8a056f46f56` | Merge pull request #2676 from pobregat0/ssu2-followon-fromntcp2 | Already present — merge-only (carried by `8f51358f`) | Merge diff matches `8f51358f` relative to first parent `fb00bfec`; no independent conflict resolution. — No action; local behavior already present (row 100). |
| 105 | `9d0f5748ccef6f7487ebc9c28c84856a45b1ade8` | Merge pull request #2677 from pobregat0/tbm-outbound-5hop-class | Adapted-required — merge-only (carried by `d6f991a6`) | Merge diff matches `d6f991a6` relative to first parent `afc9d2a4`; no independent conflict resolution. — Disposition follows row 103; implement with 093/106/108. |
| 106 | `7132bd079037a8980b48123c93f276f319b2d8fb` | Tunnel: keep the chosen record count across rebuilds of the same path | Adapted-required | Local has no sticky chosen-count field: `TunnelConfig.h` has no `Get/SetNumRecords`; recreation constructs fresh configs at `libi2pd/TunnelPool.cpp:1347` (inbound) and `1448` (outbound). `Tunnel` stores only `m_NumBui... — After 093/103, keep a chosen-record-count field on `Tunnel` (or copy before config release), propagate it into recreated configs for the same validated path in both inbound/outbound recreation paths, and validate it against `hopsIncludingPhony`/allowed classes; do not rely on a freed `TunnelConfig`. Add deterministic regression that a covered 4-hop path retains its 4/5 choice across recreation, including a path whose config is established/freed; update `test-tunnel-build-records.cpp` or add a small helper test registered in `tests/CMakeLists.txt`. No persisted/wire format change beyond existing valid record-count byte. Risks: stale count after hop-count change (recalculate if invalid), va... |
| 107 | `c0b8f67d619f43bf64c10ef327c6247c48a1113c` | Merge pull request #2678 from pobregat0/tbm-sticky-record-count | Adapted-required — merge-only (carried by `7132bd07`) | Merge diff matches `7132bd07` relative to first parent `9d0f5748`; no independent conflict resolution. — Disposition follows row 106; must include 108 lifetime correction in the local implementation. |
| 108 | `e5c3ef3bc9a4ab443400902f5c0d7bfdb45ed2b5` | Tunnel: keep record count in the tunnel object, m_Config is freed after build | Adapted-required | This is the crash/lifetime correction to 106. Local confirms the hazard: `Tunnel::HandleTunnelBuildResponse` sets `m_Config = nullptr` at `libi2pd/Tunnel.cpp:331` after successful establishment, so a local implementat... — Implement the chosen count in `Tunnel` (not only `TunnelConfig`), propagate before/at recreation from the old `Tunnel`, and keep `TunnelConfig` setter only as a transient handoff where needed. Include tests for recreation after successful establishment and after failed build; no wire/persisted change. Depends on 103/106; merge 109 carries it. |
| 109 | `55adbe6d6766ec86772acddc57fd53d699b32403` | Merge pull request #2679 from pobregat0/tbm-sticky-count-crashfix | Adapted-required — merge-only (carried by `e5c3ef3b`) | Merge diff matches `e5c3ef3b` relative to first parent `c0b8f67d`; no independent conflict resolution. — Disposition follows row 108; do not adopt 106 without this lifetime fix. |
| 110 | `50e0702c4023422e93e47b3aa701b9003671cd84` | contrib/openrc: add `retry` | Incompatible/omitted | Local OpenRC already derives `retry` from `stopsig` (`contrib/openrc/i2pd.openrc:44-54`): `SIGINT/660` for graceful drain, `SIGTERM/30` prompt, matching `docs/service-management.md:339-345`; `tests/check-services.cmak... — No change; keep local retry derivation and submit any stop-budget change as a separate service-policy task with checker updates. |
| 111 | `634773e7a2313200231585330ce37cbfebbeac0e` | contrib/openrc: check if the logfile is writable | Partially applicable | Upstream changes `checkpath -f` to `checkpath -w`, saying `-f` only checks file presence and `-w` checks writability. Local `start_pre` uses `checkpath -f -m 0600 -o "${I2PD_USER}:${I2PD_GROUP}"` at `contrib/openrc/i2... — Verify OpenRC `checkpath` semantics before changing. If `-w` is required for explicit writability and still creates/owns the file/mode, update both log `checkpath` calls, `tests/check-services.cmake` strings, and docs consistently; if `-f -m/-o` already enforces the same result, record an omitted/verification note instead. No code/runtime validation was performed; manual packaging shell/check suite remains the validation lane. No wire/persisted impact. |
| 112 | `93d36084d6e53508d0bddde8d709953480daa5e9` | contrib/openrc: add `reload` & `graceful` commands | Incompatible/omitted | Local already provides `reload` via `supervise-daemon --signal HUP` (`contrib/openrc/i2pd.openrc:144-157`) and `reopenlogs` via USR1; graceful stop is selected by `stopsig=SIGINT` with 660 s retry, not by a `start-sto... — Preserve local `supervise-daemon` signal commands and stopsig model; do not add upstream's `start-stop-daemon` graceful command. Document/verify drain behavior through existing service matrix only. |
| 113 | `622dd889df81616c18a97124b8e743311794e757` | Merge pull request #2680 from fkobi/openrc | Incompatible/omitted — merge-only (carried by 110–112) | Merge patch relative to first parent `55adbe6d` combines the `retry`, writable-log and reload/graceful changes from `93d36084`; it is merge integration of those rows, with no independent local-applicable behavior. — No separate implementation; keep local OpenRC architecture. |
| 114 | `74b709a657837c267160cccf4b4f0b764eb78941` | contrib/openrc: log directly to /var/log | Incompatible/omitted | Verbatim changes local logfile to `/var/log/i2pd/i2pd.log` in upstream's shared `/var/log`. Local deliberately uses `/var/log/i2pd` (0700) and `/var/log/i2pd/i2pd.log` (0600) across service definitions; `contrib/openr... — No action; local path policy is stronger and consistent across systemd/OpenRC/SysV/Debian. |
| 115 | `361f8296e91dcde3705dce8e0249cef5244da220` | contrib/openrc: add `name`, move information for humans to the top | Already present (adapted) | Local already sets `name="i2pd"` and `description="openi2pd router"` at `contrib/openrc/i2pd.openrc:32-33`; helper messages interpolate `${name}` (`contrib/openrc/i2pd.openrc:149,161`; earlier window recorded remove-n... — No change; preserve local service name/description and ordering. |
| 116 | `539f23b540294849973ed7a12aa76d90484cefbf` | contrib/openrc: group OpenRC-required variables together first | Already present (style-only/superseded) | Local script already groups its OpenRC control variables at the top (`contrib/openrc/i2pd.openrc:18-54`) and `tests/check-services.cmake` checks textual policy. Upstream's cosmetic regrouping has no new behavior. — No action. |
| 117 | `a681fa223c5171917a06f5ea8130c23fad583189` | contrib/openrc: rename i2pd.openrc to i2pd.initd | Incompatible/omitted | Local build, checker, docs and workflow consistently use `contrib/openrc/i2pd.openrc`/`contrib/openrc/conf.d/i2pd` (`build/CMakeLists.txt`, `tests/check-build-system.cmake:386-387`, `tests/check-services.cmake:97-98`,... — No action; preserve local source names and install output. |
| 118 | `2f2c5c9b1fc8ffd7e6e73224c673417f899e4b33` | contrib/openrc: add a conf.d file | Already present (stronger) | Local already ships `contrib/openrc/conf.d/i2pd` (installed as `/etc/conf.d/i2pd`, documented in `contrib/openrc/README.md` and `docs/service-management.md:614-626`), covering account, paths, log destination/file, opt... — No action; upstream's minimal `DAEMON_OPTS` example is superseded by the local conf.d. |
| 119 | `e0e12a6ada4531fb1f4934dcac1f12abef2fe659` | contrib/openrc: add I2PD_LOGFILE config option | Already present (stronger) | Local defines `I2PD_LOGFILE` in `contrib/openrc/i2pd.openrc:29`, uses it for `--logfile` (`:79`) and stdout capture (`:86-87`), documents it in `conf.d/i2pd:34-38` and README, and tests enforce the path policy. — No action; preserve private log directory/file modes and local variable name. |
| 120 | `d81fdd461edf48b00672c6c23c77dd2b5c813ba3` | contrib/openrc: add I2PD_USER & I2PD_GROUP config options | Already present (stronger) | Local defaults and exposes `I2PD_USER`/`I2PD_GROUP` (`contrib/openrc/i2pd.openrc:18-19,35`), sets `i2pd:i2pd` in `conf.d/i2pd:12-13`, documents and checks them in `tests/check-services.cmake:333,373-375`. — No action. |
| 121 | `60633ccb242c46be7be7a44ac87f0f7d82709f67` | contrib/openrc: add I2PD_LOGLEVEL config variable | Deferred | Not present in local OpenRC script/conf.d; local `contrib/openrc/README.md:116` and `conf.d/i2pd` deliberately direct log level through `/etc/i2pd/i2pd.conf` or `I2PD_OPTS` and avoid duplicating daemon `--log` options... — Defer unless a separate service-config ergonomics decision is approved. If adopted, make it optional/empty-default or clearly precedence-documented, add `conf.d`/README/service docs, and extend `tests/check-services.c... |
| 122 | `3482a963012098f8bb5c5947254c0e5bde363302` | contrib/openrc: use i2pd group instead of the legacy adm one | Already present | Local defaults `I2PD_GROUP=i2pd` (`contrib/openrc/i2pd.openrc:19,35`, `conf.d/i2pd:13`), matching systemd and other service definitions; tests require `I2PD_GROUP`. — No action. |
| 123 | `65b326fef006bbbcdd7d03d7d0573fe20c137a11` | contrib/openrc: rename DAEMON_OPTS to I2PD_ARGS | Already present (adapted local naming) | Local uses `I2PD_OPTS` consistently (`contrib/openrc/i2pd.openrc:30,73,91-92`, `conf.d/i2pd:48`, README table and service docs); upstream's DAEMON_OPTS/I2PD_ARGS rename has no new behavior and renaming local variables... — No action; keep `I2PD_OPTS`. |
| 124 | `ed2aac8612c58c6c9ce5547107835d41b73b7405` | Merge pull request #2681 from fkobi/openrc | Already present — merge-only (carried by 118–123 equivalents) | Merge of `622dd889` and `65b326fe`; diff relative to first parent shows the conf.d/initd branch changes, all with local equivalents or deliberate incompatibilities already recorded in rows 118–123. No independent conf... — No separate implementation. |
| 125 | `9e3e5165e50f64ab20146c7f2907b52654742b24` | SetRecreated for outbound tunnel | Partially applicable | Local zero-hop `RecreateOutboundTunnel` already fixed the wrong-object publication: it checks `newTunnel->IsEstablished()` and calls `TunnelCreated(newTunnel)` (`libi2pd/TunnelPool.cpp:1427-1435`). However local real-... — Do not import the `SetRecreated(true)` assignment without defining/clearing outbound replacement semantics in `TunnelCreated(OutboundTunnel)` (or using a separate marker). Local zero-hop publication bug is already covered by `tests/test-tunnelpool-zero-hop.cpp`, registered at `tests/CMakeLists.txt:250`. If outbound replacement behavior is later requested, add explicit outbound clear/expiry tests; no current wire impact. |
| 126 | `ff9a00a5942a8fd5898b4988d3524852fd89d583` | Gost: check 0 < r,s < q in signature verification | Already present (stronger) | Local `GOSTR3410Curve::Verify` (`libi2pd/Gost.cpp:200-239`) rejects negative/non-finite keys, zero/negative digest, zero `r`/`s`, and `r>=q`/`s>=q` via `BN_cmp` at lines 216-217; `RecoverPublicKey` also checks zeros/o... — No action. Merge 127 carries this commit. |
| 127 | `e539b4efae199885d1ce4ded7c783f5f6256ffbb` | Merge pull request #2682 from pobregat0/gost-verify-range-check | Already present — merge-only (carried by `ff9a00a5`) | Merge diff matches `ff9a00a5` relative to first parent `9e3e5165`; no independent conflict resolution. — No action; local behavior already present (row 126). |
| 128 | `38c987d29c654cf022cc5f58f426b15ce55617a9` | ECDSA: check signing result in Sign to avoid NULL deref | Already present (stronger) | Local `ECDSASigner::Sign` has a fallible `bool` interface (`libi2pd/Signature.cpp:460-492`): validates key/output/length, checks `EVP_DigestSignInit`/`EVP_DigestSign`, checks `d2i_ECDSA_SIG`, checks both `bn2buf` enco... — No action; do not copy upstream's void-signature `memset` patch over the local fallible interface. Merge 129 carries this commit. |
| 129 | `a75bfb782da96fa5735da97d0b0371774cc00c47` | Merge pull request #2683 from pobregat0/ecdsa-sign-check-result | Already present — merge-only (carried by `38c987d2`) | Merge diff matches `38c987d2` relative to first parent `e539b4ef`; no independent conflict resolution. — No action; local behavior already present (row 128). |
| 130 | `c536494c6bd519e2f41b2095fa4ba431c4f5056c` | atomic pointer to m_Profile when possible | Already present (adapted locally) | Local uses the fork's portable `i2p::util::AtomicSharedPtr<RouterProfile>` (`libi2pd/RouterInfo.h:34,608`; `libi2pd/AtomicSharedPtr.h:29-33,41`), `GetProfile` loads/stores through the wrapper (`RouterInfo.cpp:1714-172... — No change. Local wrapper also provides the mutex fallback and explicit native/fallback tests (`test-atomic-shared-ptr`). |
| 131 | `2b2c3cf0bc11799d116676b95f47c340c1a9821f` | fixed gcc12 build | Already present / obsolete | Fixes the upstream `#ifdef __cpp_lib_atomic_shared_ptr` branch introduced by 130 (`DropProfile`). Local `DropProfile` already calls `m_Profile.Store` on both backends (`RouterInfo.h:505`); no upstream ifdef split exists. — No change. Compilation remains pending CI; no new test needed beyond existing atomic pointer coverage. |
| 132 | `77d589b6dc02fa70696f95341883018319b0f457` | SSU2: don't narrow GetMTU int result to uint16_t in SetLocalAddress | Applicable | Local still narrows: `SSU2.cpp:407-441` declares `uint16_t mtu`, reads `ssu2.mtu4/6` into it, and at lines 415/428 casts `GetMTU(...)` (returns `int`, `util.h:444`) to `uint16_t` before clamping. A loopback MTU such a... — Minimal: in both v4/v6 branches use a separate `uint16_t ssuMtu` for `GetOption` and `int mtu = ssuMtu;`; keep `GetMTU`/`GetMaxMTU` as `int`, clamp with `SSU2_MIN_PACKET_SIZE`, `SSU2_MAX_PACKET_SIZE`, and the existing IPv6 `SSU2_MAX_IPV6_MTU` (1488) before passing to `SetMTU`. Consider a pure MTU-clamp helper test seed. Add checks to `test-ssu2-control-plane` (existing per-family MTU section around lines 408-477) for detected 0/1280/1500/65536 and IPv6 1488, plus configured `ssu2.mtu4/6`. No wire/persisted format change; preserve IPv6 cap and published RouterInfo MTU bounds. |
| 133 | `d46f03c0ac5950b8f0a8ab1f8a150d9d78b77cac` | Merge pull request #2684 from pobregat0/ssu2-mtu-int | Applicable / merge-only (carries 132) | API and patch comparison against first/second parent: the merge changes only `SSU2.cpp` with the same 77d589b6 patch; tree differs from parents only because the PR branch was based earlier. Carries 132; no independent... — No separate implementation. Apply disposition of 132; no extra merge import. |
| 134 | `f9bfcaac85380c912ed56864ee29f85183868de0` | RouterInfo: copy-on-write SSU2 introducers to fix CreateBuffer race | Adapted-required (SEC-025 security/ownership) | Local has the earlier mutex mitigation for introducer snapshots (`SSUExt::mutex`, `RouterInfo.h:186-210,240`; `GetIntroducers` snapshot; `RouterInfo.cpp:2490-2552`, `RouterContext.cpp:1195-1207`), which closes the sna... — Adapt with local mutex and `SSUExt` copy semantics rather than importing verbatim: add `Address` copy construction/assignment that copies all local fields including `pqVersions`, clones `SSUExt` while locking `other.mutex` (copy `mtu` under that lock too), and add `SetAddresses` using `m_Addresses.Store`. Convert `LocalRouterInfo` introducer `Add/Remove/Update` and new `ClearSSU2Introducers` to copy-on-write and publish a new address array; have `RouterContext::ClearSSU2Introducers` call the COW method. Preserve local constraints: introducer tag > 0, max `MAX_RI_INTRODUCERS`, default `iExp`, family split and reachability bits. Keep remote `UpdateIntroducers` mutex protection. **Residual:*... |
| 135 | `f6f6d364ae63e61a27baceac48f2114d274e89f7` | Merge pull request #2686 from pobregat0/routerinfo-introducers-lock | Adapted-required / merge-only (carries 134) | Tree equals second parent (no conflict addition); changed files (`RouterContext.cpp`, `RouterInfo.cpp`, `RouterInfo.h`) match 134. Carries 134; merge-only. — No separate implementation; carry 134 disposition. |
| 136 | `9b119202c4b68a8e48ac4de98d28ac5ca0bad0a1` | RouterInfo: copy-on-write address mutators to avoid slot shared_ptr race | Adapted-required (SEC-025 security/ownership) | Upstream follow-up to 134; local has **no** equivalent. `RouterInfo::AddNTCP2Address` (both overloads, `RouterInfo.cpp:1366-1450`), `RemoveNTCP2Address` (`1452-1466`), `AddSSU2Address` (both, `1468-1541`), `RemoveSSU2... — Implement the full COW address-mutator set after/with 134, preserving local virtual factories (`NewAddresses`/`NewAddress`; `LocalRouterInfo` overrides avoid NetDb pool lifetime assumptions, base uses `NetDb` pools), local family-split/caps/Yggdrasil/Mesh logic, and local `pqVersions`. Either add variadic `NewRouterInfoAddress(args...)` for pooled clones or add a virtual copy factory; ensure every mutation clones the array and needed `Address` objects and calls `SetAddresses` once. Keep `Address` snapshots immutable for readers, `SSUExt` copy locking, and existing `UpdateSupportedTransports`/reachability recomputation. Tests: extend `test-routerinfo-update-transaction`/`test-routercontext... |
| 137 | `d1ec514dcf94503b8fdefe19deae18bf53b5250b` | Merge pull request #2687 from pobregat0/routerinfo-addresses-cow | Adapted-required / merge-only (carries 136) | Tree equals second parent; changed files (`NetDb.hpp`, `RouterInfo.cpp`) are exactly 136's patch. Carries 136; merge-only. — No separate implementation; carry 136 disposition. |
| 138 | `bd9ad9fb9cad2aa8fa24ecd7d68b962d171d1df1` | memory pool for log messages | Deferred (performance-only) | Local logger has a different architecture: bounded `Queue<std::shared_ptr<LogMsg>, 8192>` (`Log.h:108`), recent record ring and synchronous test sink (`Log.h:72-160`, `Log.cpp:756-846`), and still allocates messages v... — No required behavior/security fix. If adopted later: add `MemoryPoolMt<LogMsg>` to `Log` (or a lifetime-owned pool), add `NewLogMsg`, use it from `LogPrint`/`ComponentEvent`, and call `CleanUpMt` from the writer loop... |
| 139 | `6ae68325105f28c2ffd0b81fcf2a0fca8f8911f6` | use std::optional for  ssu in Address | Deferred / partially applicable (modernization only) | Local `RouterInfo::Address` uses `std::unique_ptr<SSUExt>` (`RouterInfo.h:240`) and `SSUExt` deliberately contains a `std::mutex` with custom copy constructor and deleted copy assignment (`RouterInfo.h:186-200`), so t... — Defer until 134/136 COW design settles. If modernized later, adapt with explicit `std::optional<SSUExt>`, preserve copy/assignment semantics and mutex locking (or remove the mutex only after all snapshots are immutable), update all `ssu` accesses and `CopyAddressForFamily`; test address copy/serialization in `test-routerinfo-update-transaction` and `test-ssu2-control-plane`. No wire/persisted impact. |
| 140 | `7c1b52b4ec37c5a695a1426322d1722a066b27e1` | Reject truncated b32/b33 addresses to avoid uninitialized key leak | Already present / stronger | Local `Address::Address` requires `identHash.FromBase32(b32) == identHash.len` and leaves `addressType` invalid otherwise (`AddressBook.cpp:1648-1656`). `BlindedPublicKey` validates decoded length 32..40, canonical Ba... — No change. Existing `test-blinding-b33-strict`, `test-addressbook` truncated-b33 checks, and `test-addressbook-case` cover the boundary; no wire change. |
| 141 | `147c693882354bf6b7f381e61a9b40de1248104f` | SOCKS: reject SOCKS5 greeting with zero authentication methods | Already present / stronger | `SOCKS.cpp:823-834` explicitly rejects empty method list, logs fixed outcome, sets `AUTH_UNACCEPTABLE`, calls `Socks5ChooseAuth()` and returns false (avoiding `m_parseleft` underflow). — No change beyond existing `test-socks-*`/proxy coverage; compile/tests pending manual CI. |
| 142 | `814bff01f776eda8c1cbf44a93bda5084b5cca0b` | AddressBook: match .b32.i2p as suffix, not substring, in GetAddress | Already present / stronger | `AddressBook.cpp:1861-1875` normalizes host (case folding; `.i2p.alt` alias), uses `normalized.ends_with(".b32.i2p")`, strips exactly 8, and validates the resulting `Address`; no substring path. — No change. Existing `test-addressbook-case`/`test-addressbook` cover case and suffix behavior; no wire change. |
| 143 | `dc5f7a1b71057e7d9593274685b2d2dd0790370e` | delete magnet file before checking torrent's path | Already present / adapted stronger | Local `TorrentsTunnel::RemoveTorrent` deletes hash-bound `.openi2pd-state/<hash>.state` and `.magnet` metadata before checking `hasMetadata`/`IsContainedPath` (`TorrentsTunnel.cpp:3707-3728`), through storage-worker o... — No change. Existing torrent removal/persistence tests cover metadata cleanup; no wire/persisted schema change. |
| 144 | `e83c2b920df13b08d01e0afbf43e5049ab07a5a2` | X25519: check Agree return values and reject all-zero shared secret | Already present / stronger | `X25519Keys::Agree` (`Crypto.cpp:526-553`) clears output first, validates context/key, checks `EVP_PKEY_derive_init`, `set_peer`, `derive` and length 32, rejects all-zero shared secret, zeroes output on every failure;... — No change. Existing crypto wire/validation and ratchet tests cover; no wire change. |
| 145 | `734f32749cdc5a66f219232c33fe066015e18d9b` | Merge pull request #2688 from pobregat0/addressbook-truncated-b32-leak | Already present / merge-only | First-parent patch is the combined two-file change of 140 and 142 (`Blinding.cpp`, `AddressBook.cpp`); no conflict-only behavior. Carries 140+142. — No separate implementation; carry both dispositions. |
| 146 | `0464f37a3dc101469dfc94d65d0e755af0cff34b` | Merge pull request #2689 from pobregat0/socks5-zero-authnum | Already present / merge-only | Changed file `SOCKS.cpp` patch matches 141; no additional change. Carries 141. — No separate implementation; carry 141. |
| 147 | `45518072d8b5b6913147d68d7f1a66ae1c4bfab9` | Merge pull request #2690 from pobregat0/x25519-agree-check-returns | Already present / merge-only | Changed file `Crypto.cpp` patch matches 144; no additional change. Carries 144. — No separate implementation; carry 144. |
| 148 | `4f468505c6de2a435c73689ddb942423e83bff0c` | I2CP: check HostLookup message length before reading fields | Already present / stronger | `I2CPSession::HostLookupMessageHandler` checks `len < 11` (`I2CP.cpp:2595-2601`), hash/LS2-options `< 43` (`2616-2622`), and address-length/truncation before reading (`2624+`); it returns a typed HostReply failure rat... — No change. Existing I2CP lifecycle/interop/fuzz coverage; no wire change. |
| 149 | `d5caeb066a5de7befa0f77c606019cc5bf7051c0` | Merge pull request #2691 from pobregat0/i2cp-hostlookup-length-check | Already present / merge-only | Changed file `I2CP.cpp` patch matches 148; no additional change. Carries 148. — No separate implementation; carry 148. |
| 150 | `7896049638e1846357a0b60c88788f769cacf7f0` | SSU2: reject I2NP and fragment blocks in handshake states | Already present / stronger | Local has complete-state payload validation before dispatch: `HandlePayload` calls `ValidateSSU2PayloadBlocks` (`SSU2Session.cpp:3019-3028`) and rechecks per-block state allowlist (`3040-3048`); `IsSSU2PayloadBlockAll... — No change. Existing SSU2 tests cover; no wire change. |
| 151 | `8d67491a2d645773f3cdb286883d01e459b57ab8` | Merge pull request #2692 from pobregat0/ssu2-handshake-block-gate | Already present / merge-only | Changed file `SSU2Session.cpp` patch matches 150; no additional change. Carries 150. — No separate implementation; carry 150. |
| 152 | `b14a4eb9a4d1c4c5232b145cb65fda744d7b889a` | SSU2: fix inverted minimum-interval check in Resend | Already present | `SSU2Session.cpp:991-994` now checks `if (ts < m_LastResendAttemptTime + SSU2_RESEND_ATTEMPT_MIN_INTERVAL) return 0;` exactly (with `SSU2_RESEND_ATTEMPT_MIN_INTERVAL` = 3 ms, `SSU2Session.h:86`). — No change; existing SSU2 tests and manual CI remain pending. |
| 153 | `b9a82e22e7611ad2196fbfe9858ecabde8755fc4` | NetDb: pass exploratory flag in direct lookup request | Already present / stronger | `RequestedDestination::CreateRequestMessage` direct path passes `m_IsExploratory` (`NetDbRequests.cpp:132-143`), and tunnel/request variants also pass it (`106-117`), with local identity-consistency checks. — No change; existing netDb lookup tests and fuzz coverage remain pending CI. |
| 154 | `63b4e7ab2cf00e8a023aa41da560cbe212b57e03` | Merge pull request #2693 from pobregat0/ssu2-resend-throttle-condition | Already present / merge-only | Changed file `SSU2Session.cpp` patch matches 152; no additional change. Carries 152. — No separate implementation; carry 152. |
| 155 | `94e38ff3b2487916af41476d89c91df360b9d973` | Merge pull request #2694 from pobregat0/netdb-exploratory-direct-lookup | Already present / merge-only | Changed file `NetDbRequests.cpp` patch matches 153; no additional change. Carries 153. — No separate implementation; carry 153. |
| 156 | `92ae568bb1364e7b55aa45f976bd707ff473b8ca` | SSU2: remove pending outgoing session on terminate | Already present / stronger | `SSU2Session::Terminate` removes the pending outgoing entry with its exact owner identity (`SSU2Session.cpp:539`: `RemovePendingOutgoingSession(m_RemoteEndpoint, shared_from_this())`; helper owner-check at `SSU2.cpp:9... — No change; identity-checked removal is stronger than upstream endpoint-only erase. Existing SSU2 lifecycle tests; no wire change. |
| 157 | `0ee3f7749445b45490529401ee592827b28e20bf` | Merge pull request #2695 from pobregat0/ssu2-remove-pending-on-terminate | Already present / merge-only | Changed file `SSU2Session.cpp` patch matches 156; no additional change. Carries 156. — No separate implementation; carry 156. |
| 158 | `336cadb77de9388c4a7699c89687c4429091a3d5` | Add SAMBridge::GetAcceptorEndpoint | Already present (equivalent API exists) | Local `SAMBridge::GetEndpoint()` returns `m_Acceptor.local_endpoint()` (`SAM.h:1390`) and is already used by `test-sam-stream-lifecycle.cpp:243,458,502,563`. It lacks upstream's separate name and `error_code` overload... — No functional gap for exposing the port. If desired for logging/diagnostics, add an `error_code` overload and use it for 159; otherwise no change. Tests already bind port 0 and compare endpoints. |
| 159 | `5e48b68adb9ae916f7e6bde8cb56578e0fd72ea6` | Log SAM bridge endpoint | Applicable (small adapted logging) | Local does **not** log the actual bound endpoint. `ClientContext.cpp:266` logs the configured `samAddr:samPortTCP` before construction, so port 0 logs `:0`, not the kernel-assigned port. `SAMBridge` constructor body h... — Add a fixed, non-secret `LogPrint(eLogInfo, "SAM: Bridge bound to TCP endpoint ", ep)` after successful listener construction (prefer `boost::system::error_code`/`local_endpoint(ec)` and log only if `!ec`, avoiding a throw path). Keep credentials/TLS material out; endpoint is local listener configuration. Extend `test-sam-stream-lifecycle` (which already constructs port-0 `SAMBridge`) to assert a resolved non-zero endpoint and, using the logger's synchronous sink or a small test seam, the fixed log outcome without user operands. No wire/persisted format change; no protocol behavior change. |
| 160 | `50676f2edde98779dad0cf19bf94e72c807b7edb` | Merge pull request #2696 from parsebulb/expose-sam-port | Applicable / merge-only (carries 158+159) | Tree equals second parent; changed files `SAM.cpp`/`SAM.h` are the combined 158+159 patches; no independent conflict resolution. Carries 158+159. — No separate implementation; carry both. |
| 161 | `dfe1ddd73dbb3d3b1c39e41d4882cc043d3f13e5` | LeaseSet: fix one-byte out-of-bounds read in ExtractExpirationTimestamp | Already present / stronger | `LeaseSet.cpp:360-369` uses `if (size >= len) return 0; // need at least the num leases byte`, then validates lease count/range. `tests/test-protocol-bounds.cpp:30-38` explicitly checks the 771-byte off-by-one case an... — No change; existing regression covers; compile/tests pending CI. |
| 162 | `5d082222e3d165d12a98734bdfaf64329d63e221` | SSU2: reject reserved-range endpoint in peer test before sending msg 5 | Already present / stronger | `SSU2Session::ReplyToPeerTest` (`SSU2Session.cpp:4369-4430`) parses the endpoint and requires `IsValidPeerTestEndpoint(ep)` (`4402-4404`) before sending msg 5; that predicate rejects reserved range, invalid port, bann... — No change; existing `test-ssu2-peertest-policy`/control-plane checks cover the policy; no wire change. |
| 163 | `7e18dd97b27e2c7d4e4115b8c3bc69cbb7a49d3b` | Merge pull request #2699 from pobregat0/ssu2-peertest-reject-reserved-endpoint | Already present / merge-only | Changed file `SSU2Session.cpp` patch matches 162; no additional change. Carries 162. — No separate implementation; carry 162. |
| 164 | `a05ee8dbf2a6717f91eb2aefe434ecb3aa7b1839` | Merge pull request #2698 from pobregat0/leaseset-expiration-oob-read | Already present / merge-only | Changed file `LeaseSet.cpp` patch matches 161; no additional change. Carries 161. — No separate implementation; carry 161. |
| 165 | `5ab332ddd907ea30958467c7c907f60b6381f5cf` | RouterContext: reject nested garlic clove to stop recursive processing | Applicable (security hardening) | Local `RouterContext::HandleCloveI2NPMessage` (`RouterContext.cpp:2114-2143`) has no `typeID == eI2NPGarlic` guard; `IsAllowedCloveMessageType` explicitly allows `eI2NPGarlic` (`I2NPProtocol.h:582-596`), and `test-net... — Add an immediate `if (typeID == eI2NPGarlic) return false;` (fixed-outcome/no-operand diagnostic if desired) in `RouterContext::HandleCloveI2NPMessage` before `CreateI2NPMessage`, matching upstream. Keep the generic clove allowlist unless a separate Java reference review changes it; verify all virtual consumers (`Garlic.cpp:1720`, `Destination.cpp:546`) still behave. Add a regression in `test-i2np-dispatch-policy` or `test-garlic-clove-policy` that calls the router clove handler with `eI2NPGarlic` (or a pure router-clove predicate seam) and asserts false/no dispatch, plus positive allowed-clove types. Existing `test-netdb-clove-origin` nested-origin assertion remains valid. No wire/persis... |
| 166 | `48d61c9009882ea2dd55ae57a640bf791355baa1` | Merge pull request #2700 from pobregat0/garlic-reject-nested-in-router | Applicable / merge-only (carries 165) | Changed file `RouterContext.cpp` patch matches 165; no additional change. Carries 165. — Apply 165; no separate merge import. |
| 167 | `7e4c9c99c96e51169dc63506ffa2a2f5750abe34` | I2CP: bound payload length before size check in SendMessage to avoid overflow | Already present / stronger | Local I2CP send parser was refactored to `ParseI2CPSendMessage` (`I2CP.cpp:203-242`): validates identity length, checks `len - offset < 4`, reads `payloadLen`, then uses subtraction `if ((size_t)payloadLen > len - off... — No change; existing `test-i2cp-blinding-info` (`TestSendMessageSeams` lines 551-603) and fuzzer cover malformed/trailing/truncated layouts. No wire change. |
| 168 | `550806d8c3ee7cbc4a12dbb56f5481a80901bb95` | Merge pull request #2702 from pobregat0/i2cp-sendmessage-payloadlen | Already present / merge-only | Changed file `I2CP.cpp` patch matches 167; no additional change. Carries 167. — No separate implementation; carry 167. |
| 169 | `2c2185616ab9dd65fbf3e2ead00e48b743658577` | Profiling: record per-transport session duration in stan section | Applicable (feature; adapted to local profile/storage ownership) | Local `RouterProfile` (`Profiling.h:128-205`, `Profiling.cpp:98-309, ...`) has no `stan` section/fields or `StanSession`; `NTCP2Session::Terminate` (`NTCP2.cpp:851-890`) and `SSU2Session::Terminate` (`SSU2Session.cpp:... — Adapt additively: add `PEER_PROFILE_SECTION_STAN`/keys and `m_StanNumSSU2/NTCP2`, `m_StanDurationSSU2/NTCP2` fields; implement `RouterProfile::StanSession(bool ssu2, int duration)` under `m_Mutex`, clamp negative duration, call `UpdateTime()` to mark dirty; snapshot/emit `[stan]` only when nonzero via existing `WriteArtifact` (optional INI section), and load it optionally with defaults. In local `Load`, also reset new fields on expiry/reuse and in commit; preserve existing `m_IoMutex`/`m_Mutex` order. In `NTCP2Session::Terminate`, capture `wasEstablished` before clearing and record when establishment occurred and status is Stan; in `SSU2Session::Terminate`, capture pre-terminated state an... |
| 170 | `f9384c55e2e1a401fe309ce64c43410b51d3cc77` | Merge pull request #2701 from pobregat0/stan-transport-accounting | Applicable / merge-only (carries 169) | Changed files `NTCP2.cpp`, `Profiling.cpp`, `Profiling.h`, `SSU2Session.cpp` exactly match 169; no additional change. Carries 169. — Apply 169; no separate merge import. |
| 171 | `4bf3dbf12f87d61c0273b2019ddb74d0413e5618` | SSU2: restore max payload size after a confirmed path response | Already present / stronger | Local PathResponse handling calls `CancelPathChallenge(true)` (`SSU2Session.cpp:3262-3279`); migrated branch calls `AdjustMaxPayloadSize()` at line 5665 before resetting `m_PathMtu`, congestion/byte-window and window... — No change; existing SSU2 path/MTU/control-plane tests cover; no wire change. |
| 172 | `72fb6af63a0e7702c7617c80fdeb64cd1fe60f3a` | Merge pull request #2703 from pobregat0/ssu2-restore-maxpayload-after-pathchallenge | Already present / merge-only | Tree equals second parent; changed file `SSU2Session.cpp` patch matches 171; no additional change. Carries 171. — No separate implementation; carry 171. |
| 173 | `9f30548f8c73077cf58e25502250fd41e1214729` | SSU2: retransmit a lost TokenRequest via the handshake resend timer | Applicable | Local `SendTokenRequest()` does not save a `HandshakePacket`, and `ResendHandshakePacket()` always sends 48 bytes of `headerX`; TokenRequest needs 16. Local has stronger fail-closed AEAD and `FindPendingOutgoingSessio... — Add `headerXLen` (default 48) and save TokenRequest after successful encryption/while retiring the pending slot; use `headerXLen` in `ResendHandshakePacket()`. Preserve local pending-session/retry behavior and `std::unique_ptr` cleanup. Add focused SSU2 regression (extend `tests/test-ssu2-control-plane.cpp` or new `test-ssu2-tokenrequest-resend`) registered with `security;memory;i2p` labels; verify 16-byte headerX resend and no send after state transition. No wire format change; no secrets in logs. Pending CI compilation/tests. |
| 174 | `b0e0f3212feb00f01436dc2104e66ee62f400a51` | Merge pull request #2704 from pobregat0/ssu2-resend-tokenrequest | Merge-only | Carries the identical patch of `9f30548f`; no independent tree change. — No separate implementation or test; disposition follows index 173. |
| 175 | `62ef92a92221891b348b1afbb3114a4db0bd2aaa` | raw pointers for log messages | Incompatible/omitted | Local logger deliberately uses a bounded `Queue<std::shared_ptr<LogMsg>, LOG_QUEUE_MAX_RECORDS>` with `PutIfBelow`, dropped counters, recent TUI ring, sink and lifecycle synchronization (`libi2pd/Log.h:108-128`, `libi... — Do not port this performance refactor. Retain local `tests/test-log-lifecycle.cpp` coverage; no new test needed. Pending local policy rationale in `docs/upstream-sync.md` when coordinator records the window. |
| 176 | `6a6739ef20947fcf01eb8797e1812aa4e34950fc` | Guard against null `m_StreamingDestination` in `ClientDestination::StopInternal` | Already present | Local `ClientDestination::StopInternal()` moves owned streaming destinations out under `m_StreamingDestinationsMutex`, sets pointers to null, and stops only non-null collected targets (`libi2pd/Destination.cpp:1674-16... — No change. Existing destination lifecycle/streaming tests cover teardown. |
| 177 | `3af9771ea6abdd03ea13d4eb30832e8eb714f5ca` | delete dropped log message | Already present | The leak being fixed is specific to the raw-pointer `Append()` introduced in index 175. Local `Log::Append(std::shared_ptr<LogMsg>&)` passes ownership into the bounded queue; a dropped record is released by the `share... — No change; c005 is obsolete would index 175 be ported. |
| 178 | `a47aa661da3a91c2ad07dc2510b1253dbd65d3b3` | util: zero-initialize ifreq before SIOCGIFMTU ioctl in GetMTUUnix | Already present | Local initializes the struct as `ifreq ifr { };` before `strncpy`/`ioctl` (`libi2pd/util.cpp:587`). — No change. Existing interface/MTU tests or manual CI cover; no new regression needed. |
| 179 | `2dc6760210a8b3a7f7385ee62e7809ead6ac5714` | Merge pull request #2706 from vmon/vmon/guard-null-streaming-destination-on-stop | Merge-only | Carries `6a6739ef`; no independent tree change. — No separate action; disposition follows index 176. |
| 180 | `c483ec400062c7472e8e893c036af7a5b652957e` | Merge pull request #2705 from pobregat0/mtu-init-ifreq | Merge-only | Carries `a47aa661`; no independent tree change. — No separate action; disposition follows index 178. |
| 181 | `4769fb45c5379c93ec0f8ba8a3190b6e18a42054` | [gha] disable winxp | Incompatible/omitted | Upstream modifies its Windows workflow's XP job. The fork's workflows are manual-only, fork-specific and contain no XP job (`build-windows.yml` uses MSVC/VS and MSYS2 Clang64; no `build-xp`). — Do not change workflows. Record omission in the sync table; no test. |
| 182 | `e5417697d2dbf47022f9b72012b96ed0f4c558b9` | contrib/openrc: do not `need mountall` | Already present | Local OpenRC runscript already has no `mountall`; it deliberately declares `need localmount` because packaged state/log paths live under `/var` (`contrib/openrc/i2pd.openrc:95-100`, also pinned by `tests/check-service... — No change; do not import upstream's no-mount dependency because it conflicts with the local service layout. |
| 183 | `be73ec96c8c9974994cb5d199df27124bf0d1e10` | Merge pull request #2708 from fkobi/openrc | Merge-only | Carries `e5417697`; no independent tree change. — No separate action; disposition follows index 182. |
| 184 | `7975b5fe09aae4fe3daa47cdfdaad4203a3f769a` | collect log messages before start | Already present | Local `Log::Append()` queues records independently of `m_IsRunning` using the bounded queue; `Start()` creates the writer and makes `Run()` wait for publication (`libi2pd/Log.cpp:526-575`, `756-803`); destructor calls... — No change. Optional add an explicit pre-Start queue drain assertion to `test-log-lifecycle.cpp`; existing code already satisfies the behavior. |
| 185 | `43d9bb15d376315f58184ac6c1bb675a327359fb` | use intrusive list for log messages queue | Incompatible/omitted | Upstream replaces its shared pointer queue with `boost::intrusive::list` and a pool. Local's bounded `Queue<shared_ptr<LogMsg>, LOG_QUEUE_MAX_RECORDS>` carries drop accounting, WaitForData stop notification, recent-ri... — Do not port. No regression needed; preserve `tests/test-log-lifecycle.cpp` and `tests/test-privsep-log.cpp`. |
| 186 | `38bf40e066b4d4c792eca3758a509165fc7ab818` | reject block with too big offset | Already present | Local `Piece::BlockReceived` checks `offset > m_Size` using subtraction-form bounds and exact expected length/alignment (`libi2pd_client/Torrents.cpp:2092-2111`), stricter than upstream's `offset > m_Size` one-line gu... — No change; existing torrent bounds/security tests cover. |
| 187 | `b9dfd6b523df509da84815ca744ccd811912c4b4` | local domain sockets support in SAM from cry4me | Adapted-required | Local SAM/I2PControl is substantially newer: `SAMSocket` uses `boost::asio::ip::tcp::socket` plus `LocalClientStream` for optional auth/TLS (`libi2pd_client/SAM.h:825-1030`, `LocalClientTLS.h`), `SAMBridge` is TCP-onl... — Implement `sam.socket` as a local-stream listener adapted to local SAM: add `PathToUTF8`/path handling compatible with local `std::string dataDir` (see previous window's `d2d2c482` note), restrict socket path length and stale-socket replacement to verified sockets, create with private permissions and preferably same-user peer handling, and keep `sam.auth`/`sam.tls` semantics explicit (adapt `LocalClientStream` to generic stream socket or define/reject TLS on local sockets). Store a printable peer string, update all `remote_endpoint()` consumers including `I2PControlHandlers.cpp:551` and `SAM.cpp` accept/connect paths, and reject DATAGRAM/RAW sessions plus STREAM FORWARD over local sockets... |
| 188 | `b4ad99dd4fa5f35a2fa73bf42f603cdc00c784ed` | fixed build with boost 1.93 | Partially applicable | Local CMake uses imported Boost targets and requests `program_options json url` plus optional `container` (`build/CMakeLists.txt:279-296`, `:968-970`; `build/cmake/i2pdConfig.cmake:28`), with static checks pinned in `... — Add optional `charconv` to the torrent Boost discovery and installed package discovery, link `Boost::charconv` when the target exists (including static builds), and update `build/cmake/i2pdConfig.cmake`, `tests/check-build-system.cmake` assertions and `docs/dependencies.md`. Do not import Makefile.mingw or unconditional quadmath. Add a compile-free CMake text contract test and require manual Linux/Windows CI builds against Boost 1.93 (current lanes may use older Boost). No wire/persisted-format impact; dependency-floor risk is confined to consumers with Boost < 1.93 where optional target is absent. Pending CI compilation/tests. |
| 189 | `dcf01e3a233fe8a3ec59dbb8cdf62b0ce7eb3722` | fixed clang windows build | Incompatible/omitted | Upstream restricts `quadmath` to GNU MinGW in its older CMake. Local CMake has no `quadmath` link and its Windows matrix is MSVC and MSYS2 Clang64 (`build/CMakeLists.txt` WIN32/MSVC branches; `.github/workflows/build-... — Do not port. If MinGW-GCC ever becomes a supported local lane, add the GNU-only guard together with index 188's charconv change; no current test. |
| 190 | `4d8206c596b2f0904998aab35f87b1bd87a77449` | don't link quadmath for clang | Incompatible/omitted | Patch is exclusively `Makefile.mingw`, which is not maintained in the fork (root `Makefile` is a POSIX CMake/Ninja front end). — Omit; no local build target or test. |
| 191 | `cef0a922f6309c16db8fc6ac05a5b4bc6e263116` | check if g++ is not a link to clang | Incompatible/omitted | Follow-up solely to `Makefile.mingw` quadmath detection; no local equivalent file or toolchain path. — Omit; no local test. |
| 192 | `dc161d1163bca40c587711cf9774cf5167539bb3` | [gha] windows: boost: build charconv dependency | Incompatible/omitted | Local manual Windows workflow installs MSYS2 packages or MSVC toolchain rather than building upstream's Boosts from source; the workflow is fork-specific and manual-only. — Omit workflow change. The dependency support belongs in local CMake (index 188); record the workflow omission. |
| 193 | `0f6c72a98c7577f1de5f9d4c2880b6e0fe5fd3a6` | correct line terminators | Incompatible/omitted | Diff is almost entirely CRLF-to-LF normalization of files introduced/touched by index 187; `Config.cpp` differs only by a trailing blank line on `--strip-trailing-cr` comparison. Local tree uses LF and does not need t... — Omit; when adapting index 187, write normal LF files. No test. |
| 194 | `da225e7e37fc7be3f8f1bbbd79c48310cdf43024` | correct line terminators | Incompatible/omitted | Pure CRLF-to-LF normalization of `daemon/HTTPServer.cpp` and `daemon/I2PControlHandlers.cpp`; semantic diff after stripping CR is empty. Local `HTTPServer.cpp` is intentionally absent and `I2PControlHandlers.cpp` alre... — Omit; no behavior or test. |
| 195 | `8e54fa11a4deeebd94c70f788ebb80062db1d1ec` | Show client tunnel destination and local endpoint in web console | Incompatible/omitted | Changes only the deliberately removed browser console (`daemon/HTTPServer.cpp` does not exist locally) plus virtual `GetRemoteDestination*` accessors. Local `I2PClientTunnel` exposes `GetDestinations()` (`libi2pd_clie... — Omit. If native TUI later needs destination display, implement a separate bounded TUI contract, not this web-console API; no test for the omitted change. |
| 196 | `0c83c8e51a47604c6cc622569080c18cbbaa7f97` | Merge pull request #2709 from pobregat0/webconsole-client-dest | Merge-only | Carries `8e54fa11`; no independent tree change. — No separate action; disposition follows index 195. |
| 197 | `92063e18c37482590aac3d1c043e495e8c7f9c9b` | check DatabaseStore key against LeaseSet ident or blinded key | Already present | Local `AddLeaseSet` verifies the constructed LeaseSet identity hash equals the store ident (`NetDb.cpp:1296-1330`), and `AddLeaseSet2` uses `LeaseSet2::IsStoreKey` (`NetDb.cpp:1331-1355`; `LeaseSet.cpp:1319-1324`). Lo... — No behavior change. Existing `tests/test-netdb-store-lookup-hardening.cpp` and LeaseSet tests cover key checks; if desired, add an encrypted-LS2 wrong-store-key negative regression, but do not weaken local actual-key-... |
| 198 | `01521a8a4a726499c81806f58622f2744bf50060` | set encrypted LeaseSet invalid until signature verification | Already present | Local `LeaseSet2::ReadFromBufferEncrypted` starts with `SetIsValid(false)` and resets leases/expiration/identity/crypto state before parsing (`LeaseSet.cpp:901-926`); validity is set only after outer signature verific... — No change. Existing LeaseSet encrypted freshness/signature tests cover. |
| 199 | `c7c422cdc16c12f7295a514dc29820a8d10b53c9` | print keys in base64 in keys mistmatch messages | Already present | Upstream adjusts log formatting for the two-key mismatch messages added by index 197. Local logs only a single `ident` in base32 for those failures (`NetDb.cpp:1313`, `:1354`), avoiding printing two hashes and avoidin... — No change; keep single-key bounded diagnostic. If future logs print two hashes, use `ToBase64()` consistently; no new test. |
| 200 | `3aac7dd287879ed0205574620c7de4e014f9fd68` | send PEX messages to all connections | Already present | Local handshake calls `NotifyPEXPeers()` for every established connection without an incoming-only condition (`Torrents.cpp:6533-6534`), `NotifyPEXPeers` checks private/stream/PEX support, throttles per connection and... — No change. Existing PEX/parser tests (`tests/test-torrents-pex.cpp`, `test-torrents-dht-protocol.cpp`) cover; no new test required. |
| 201 | `7ea73fd6ac29879b9b0f734f7d0ff542c0d92abb` | Don't recreate existing torrents tunnel on config reload | Already present | Local `ClientContext::ReadTunnels` explicitly skips torrent sections during reload (`if (m_Reloading && type == I2P_TUNNELS_SECTION_TYPE_TORRENTS) continue;` at `ClientContext.cpp:2430`) and also avoids type migration... — No change. Existing `tests/test-clientcontext-registry.cpp` reload coverage applies. |
| 202 | `578043b96feb2c560b3fca725bfeadb9a35ee660` | Merge pull request #2711 from pobregat0/torrents-reload-duplicate | Merge-only | Carries `7ea73fd6`; no independent tree change. — No separate action; disposition follows index 201. |
| 203 | `63f74ad6eb6c69a60f05d18f759d23226ea96b96` | Use shared_from_this for upstream proxy resolve and connect handlers | Already present | Local upstream SOCKS/HTTP request paths capture owned `self = shared_from_this()` for resolve/connect/SOCKS handshake callbacks (`HTTPProxy.cpp:2478-2492`, `:2597-2611`), and add `m_UpstreamAbandoned`/generation deadl... — No change. Existing HTTP proxy security/limits tests cover; no new test required. |
| 204 | `39c756cc4e36da996ab984c9bd0f2edc97bcbcf2` | limit number of peers to connect received from single source | Already present | Local bounds peer candidates and outbound dials much more tightly: `MAX_DIALS_PER_TORRENT=5`, `MAX_TOTAL_DIALS=32`, `MAX_PEERS_PER_TRACKER_RESPONSE=200`, candidate table 256 and per-origin admission 100/60 s (`libi2pd... — No change needed for the security bound. Optionally cap the diagnostic attempted-count/log in `ConnectToPeers`, but not required; existing torrent admission/security tests cover. |
| 205 | `dd880d6585c1df98a078403c2d97c12c7d72c6f8` | Merge pull request #2712 from pobregat0/httpproxy-outproxy-uaf | Merge-only | Carries `63f74ad6`; no independent tree change. — No separate action; disposition follows index 203. |
| 206 | `0946c3e2e4c33d4e6cf861a6bfc3d29a6c25c2a6` | limit number of peers to connect received from tracker | Already present | Same local bound analysis as index 204: tracker responses are capped at `MAX_PEERS_PER_TRACKER_RESPONSE=200` during parse (`Torrents.cpp` `ParsePeers`/`ParseTrackerResponse`), while dial creation is capped at 5 per to... — No change; optionally return the actually admitted count instead of iterating size for diagnostics, but current security behavior is stricter than upstream's 25. Existing tracker-dispatch/scheduler tests cover. |
| 207 | `7c0844d92132108f2d04a5b08c2cb3c69baa2601` | stop torrent if I/O error | Partially applicable | Local already sets `eTorrentErrorFilesystem` when `SaveVerifiedPiece`/`WriteVerifiedPayload` fails and clears it only on later verified write (`Torrents.cpp:5818-5840`), suppresses announcement/upload while error is s... — Adapt upstream intent to local staged/payload-storage model: propagate verification-read/storage error distinctly from hash mismatch and publish `eTorrentErrorFilesystem`; decide and implement the error transition in the status tick (stop/pause or keep suppressed with bounded retry) after reconciling the local recovery requirement that a later verified write clears the error. Do not copy upstream's synchronous `Piece::Dump`/`Load` hunks. Add focused regression in `tests/test-torrents-security.cpp` or `test-torrents-verify-parity` with an injected write/read failure, verifying error publication, no serve/announce, and stop/suppression behavior; register in `tests/CMakeLists.txt` with torre... |
| 208 | `65d6e077d474b6dff58388bc0b5f415ef2620261` | use std::filesystem::path for path | Applicable | Local `ParseConfig(const std::string&)` (`Config.h:134`, `Config.cpp:859`) and `ProcessSU3File`/`ProcessZIPFile`/`ReadSU3File`/`ReadZIPFile(const char*)` (`Reseed.h:190-198`, `Reseed.cpp:308-327,538-671`) still pass n... — Change the local interfaces to `const std::filesystem::path&` (or add path overloads while migrating callers), update `daemon/Daemon.cpp:1544` and test callers (`test-command-line-policy`, `test-addressbook-persistence`, `test-artifact-storage`, `test-reseed-outdated-bundle`, `test-reseed-zip-bounds`, `test-su3-bounds`), and keep `Config.cpp` empty-path no-op. Add/update path-object coverage and ensure Windows UTF-8 path conversion is tested in manual CI; no wire/persisted-format change. Pending CI compilation/tests. |
| 209 | `d6375db688d6d07d205873a820fd1c0e7670c75e` | don't pass c-strings to reseed functions | Applicable | Depends on index 208: local `Bootstrap()` does `su3FileName.substr(0, 8) == "https://"` and passes `.c_str()` to `ReadSU3File`/`ReadZIPFile` (`Reseed.cpp:308-327`). Local is C++23 and supports `starts_with`. — After index 208, use `starts_with("https://")` and pass paths directly to the updated file functions; update local tests to pass paths. No wire impact; regression is covered by existing reseed tests plus manual CI. Pending CI compilation/tests. |
| 210 | `d3c133319db2233d1a0c0cfe054cf227b9d3c730` | forward only DeliveryStatus for garlic tunnel delivery | Applicable | Local `Garlic.cpp` has two clove-dispatch paths, ElGamal (`HandleGarlicPayload`, tunnel branch at `:1190-1230`) and ECIES (`:1725-1775`); neither restricts the forwarded tunnel clove I2NP type to `eI2NPDeliveryStatus`... — Add a shared local predicate/check requiring `eI2NPDeliveryStatus` before constructing/forwarding a TUNNEL-delivery clove in both paths; check length/offset before reading the type byte, and keep logging to a fixed type/outcome (no payload or destination secrets). Preserve the local two-phase framing/staleness/duplicate checks and `fromTunnel` policy. Extend `tests/test-garlic-clove-policy.cpp` (or add a focused `test-garlic-tunnel-forward-policy`) with positive DeliveryStatus and negative arbitrary-type cases for both paths, and register with security/memory/i2p labels. Wire format is unchanged; this narrows malicious forwarding to Java-compatible ack forwarding. Also update operator-fac... |
| 211 | `bc3542591279be013de5b112d059887a9b732293` | Merge pull request #2714 from pobregat0/garlic-tunnel-delivery-status | Merge-only | Carries `d3c13331`; no independent tree change. — No separate action; disposition follows index 210. |
| 212 | `031d81f85c4fc8f59091629c81adc3d2ca6d429c` | support boost 1.93 | Incompatible/omitted | Patch is exclusively `Makefile.haiku` adding `-lboost_charconv -lquadmath`; fork does not maintain Haiku or `Makefile.haiku` (supported platform matrix excludes Haiku). — Omit; local CMake charconv support is covered by index 188. No local test. |
| 213 | `fbae70efb8257a52140f6435b2520b9257696d35` | create .part file upon first piece received | Incompatible/omitted | Local deliberately reserves missing `.part` files during the capacity/quota gate: `TorrentsTunnel::InitTorrentFiles` marks parts, `QueueCapacityCheck` computes needed space over missing paths and calls `CreateAndReser... — Do not port upstream's lazy `TorrentFile::CreateAndReserve` change. Keep local eager capacity-gated reservation; existing torrent admission/storage tests cover. Record rationale in the sync document. |


## openssl continuation through 988ef86e (2026-11-14)

This interval follows the review through `4f357490`. The official
[comparison of 4f357490 through 988ef86e](https://github.com/PurpleI2P/i2pd/compare/4f357490f7fed257e5a6a64750ebd8b8e5950bf2...988ef86e6f7790d119c66c53132b8ac223fc94f8)
contains fifteen commits. Each was inspected read-only; no merge or
cherry-pick was used. Decisions preserve local ownership, storage authority
and the removed browser-console boundary.

| Upstream SHA | Subject | Decision and local result |
|---|---|---|
| `d2d2c4826785b78c96dca416d7cc5ae3264c6c16` | use u8string for UTF8 on Windows | Applicable via adaptation, Pending. Local dataDir remains a string and its ACP conversion must be reviewed with typed-path consumers; importing a path-only expression is not a complete migration. |
| `1aab89dd44ba59ab8eb3b67fb6dfcc3c85fafc48` | drop upload rate if no requests for a while | Existing equivalent idle-rate decay and uninterested-peer reset are retained; the fork's independent 30-second policy is not silently replaced. |
| `fb1dbd56c511a55e2dd0eecef5aa8a8d2e3a7357` | calculate download/upload rate as average with previous sample | Deferred behavioral change. Local direct sampling was deliberately adapted from the preceding window; averaging requires a separate rate/scheduler review. |
| `cc1dc4201a0970a6a6541f2a60ef2b659a237d57` | fixed typo | Obsolete without the preceding averaging import: fixes a missing division by two in that new upload-rate formula. Local direct sampling has no corresponding sum. |
| `1cb7b46a4258c5e8709782a7478fa1b8915787bb` | excluded boost::filesystem | Already implemented in the fork's CMake/std::filesystem direction; no upstream build-file replacement is appropriate. |
| `e2e735cb3f42134125f6b4cad5811c53b29dc0f4` | save magnet without metaInfo in .magnet file | Existing bounded native magnet persistence/startup loading provides this capability. Do not import generic INI pathname writes across the fork's storage authority. |
| `d2bac487fff3a3b9ac8579a01d4991fd344bf37f` | restart RPC acceptor if error | Already implemented: local accept rearms non-aborted errors under state admission. Resource-exhaustion retry/backoff remains a separate review; success is not inferred for that path. |
| `4071778be67fe2ab8481aacd5e2efadda5aab53b` | fixed windows build | Obsolete here: changes the newly added upstream magnet INI reader from path to path.string(); the fork does not use that reader. |
| `fd436b145141cb8324e6f65b63b858d6baa9a13e` | intrusive list for m_NACKedPackets | Deferred ownership/performance change. Local NACK entries borrow sent packets; intrusive hooks must be reviewed with receive-queue ownership before any container migration. |
| `bcad29f8c7e48d5a7594487c350a9dd8ffa94ae6` | piece block size and incomplete-piece requests | Already implemented with stronger exact expected-block lengths, subtraction-based bounds and piece availability checks. |
| `99719200ea8976b396cae16ed75721a74e5696a8` | piece block offset alignment | Already implemented: offset modulo REQUEST_BLOCK_SIZE is checked before indexing or publication. |
| `9a284ac7e5e91b8bc9f37f0d75ca9093b006cf3f` | magnet hash without metaInfo in .magnet file | Existing fork magnet persistence uses validated 40-hex hash filenames and bounded metadata; no format change imported. |
| `0c8c0e85a782e25607ff7bfdffa1f09aaee22c4c` | RouterInfo store size-prefix bounds | Already implemented: NetDb checks the two-byte size field before extraction, then checks the compressed payload extent. |
| `de22c17044e0c5072e906133ad75f46633761da4` | I2CP, SOCKS and SAM overflows/crashes | Adapted I2CP capacity correction locally through one checked payload writer used by both send paths. SOCKS empty-DNS rejection, SAM control-line cap and pre-session I2CP reconfigure rejection already exist. |
| `988ef86e6f7790d119c66c53132b8ac223fc94f8` | merge client-crash fixes | Reviewed merge of the preceding correction; no additional behavior or history import. |

The [client-crash patch](https://github.com/PurpleI2P/i2pd/commit/de22c17044e0c5072e906133ad75f46633761da4)
exposed an incomplete earlier local guard: limiting payload to total buffer
size minus four omitted the existing I2NP header and two-byte reserved
prefix. Both fallback and direct sends now use actual remaining capacity,
checked with subtraction before writes; the helper also validates fresh
message geometry and the 16-bit outer size limit. Rejected fallback sends
retain their existing guaranteed-failure nonce response. No wire format or
Java session behavior changes.

`test-i2cp-blinding-info` gains canary-backed maximum/first-invalid capacity,
SIZE_MAX, null, short-prefix, fresh-message and serialized-length controls.
Implemented / static; Pending CI compilation / Pending CI tests. Existing
successful remote runs predate these local changes.

The official [latest Java release](https://github.com/i2p/i2p.i2p/releases/tag/i2p-2.14.1)
remains `i2p-2.14.1`, published 2026-11-06. Official tag object
`1e85daffd1d5ab4add91a0fc7af30525dcca2808` still peels to
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. The pinned interoperability
comparison matrix was pinned to 2.14.0 at that audit, while the current
approved comparison target is 2.14.1; this metadata/source audit does not
relabel prior fixtures or establish full 2.14.1 equivalence.

## Reviewed router-source commits (2026-11-04 continuation)

The `openssl` branch advanced from `e485e138c713dff2ff81bfba112c086da3fe7793`
to `2b92f2d487288304aafcf92d484ff322ec52e62b` (seven linear commits, nine
files). The comparison was read-only; no merge or cherry-pick was run.

| Upstream SHA | Subject | Decision and local result |
|---|---|---|
| `22c76b7eb50e8abc49e308f15fbe3a5fa127e8fc` | pass shared_from_this to RequestDestination | Already integrated and stronger: `DatagramSession` binds `shared_from_this()` and documents the `m_SessionsMutex -> m_Mutex` order. |
| `bfcb715741c3d26f1fee04c4a676c2bd3e0bd67e` | clear send queue on stop | Applied: `DatagramSession::Stop()` clears the bounded send queue and `~DatagramDestination` stops retained sessions before releasing the map. A test seam covers queued, stopped and externally retained sessions. |
| `09af6d07a865b6dd62efac6a75a128d9f57d1776` | replace incoming connection by new | Deferred: local connection removal is not identity-keyed, so adopting replacement before an identity-checked erase would let a superseded peer delete its successor. Java replaces only after the inactive-time threshold. |
| `989983d6dc90a82b2ae16c6d762cf9f1704ee527` | save .resume file with 2 minutes interval | Adapted: routine per-piece persistence uses a 120 s monotonic throttle while stop, removal, completion and final shutdown keep an immediate save. The existing no-follow/existence handling supersedes the upstream guard. |
| `3dfbc30c5444b69b31ba7a3e033192e0a100fb9b` | display bitfield | Incompatible: changes only the removed browser console. |
| `ff19d5e6fe4c88bc7123676aae8ba4fc778a2dbd` | boost::intrusive::list for receive queue | Rejected: upstream queues a copy and leaks the pooled source packet; local packets are pool-owned and spliced by pointer. |
| `2b92f2d487288304aafcf92d484ff322ec52e62b` | piecesAvailable param for torrent-get | Adapted additively: `Torrent::CreateAvailableBitfield()` unions established peers' advertised bitfields with per-peer clamping, and RPC exposes `piecesAvailable` beside the unchanged local `pieces` field. |

The datagram, resume-throttle and availability changes are Implemented / static;
manual compilation and CTest remain pending. Outgoing `announce_peer` now
includes `"port": TORRENT_PORT` (6881) alongside the seed bit; incoming
`port`/`implied_port` interpretation and a verified Java differential reference
remain open before any further wire change.

## Reviewed router-source commits (2026-11-02 continuation)

Read-only `git ls-remote` and GitHub's compare/commit API identified eight
commits after `ba38945eefe28eec8d02d63241d4903a8c5145b1`, through
`e485e138c713dff2ff81bfba112c086da3fe7793`. No merge or cherry-pick was run.
The local worktree already contained unrelated changes, which were preserved.

| Upstream SHA | Subject | Decision and local result |
|---|---|---|
| `7aeec49e27107fc4a586ac65a5b91ed7b3941d4a` | Implement endgame | Partially implemented locally; deferred adaptation. Native request epochs and active-request validation must retain duplicate ownership and CANCEL semantics before adopting duplicate requests for the last piece. |
| `62c013003233df3cc8ab6563563848ff3c316330` | Find the first missing block | Not directly applicable: fixes the dynamic-bitset endgame representation introduced by the preceding commit; local request state uses a different representation. |
| `b0ef3616a31a37321ef571f8d2d15414ba16a57e` | Flat map for tunnels | Not applicable: optional container optimization does not justify a dependency-floor change or a second version-dependent container API. |
| `152b59f8b450f878203e879452dc9564dbce3dc7` | DHT stats arguments | Incompatible/not needed: repairs the browser-oriented `torrentHashes` extension previously omitted by this fork; no corresponding native consumer is introduced. |
| `9b3e9b3218fe4bb80d92a56045a78be27f645c9f` | Metadata from multiple peers | Adapted independently: per-torrent `MetadataDownload`, numeric connection leases, exact block/total-size checks, hash-checked completion, bounded retry and alternate-size recovery. Prepared engine-interop regressions cover ownership, expiry, invalid lengths and hash failure. No upstream shared-buffer code was copied; compilation and live wire exchange remain pending CI. |
| `b760e40209ed2d28035751c93a2e4f6b1485db52` | Web sorting and metadata progress | Incompatible: changes only the deliberately removed browser assets. |
| `cca605c044d56d722689abd94abc2b02e6cb732b` | IPv6 host without port or path | Adapted: `URL::parse` slices the host using the closing-bracket position; regression covers authority-only literals with and without credentials and exact round-trip serialization. |
| `e485e138c713dff2ff81bfba112c086da3fe7793` | Merge IPv6 URL fix | Merge-only; behavior represented by `cca605c0`. |

The IPv6 correction is Implemented / static; compilation and tests remain
pending manual CI. Query/fragment-only authorities and malformed suffixes
need a separate full URI grammar review. GitHub's latest I2P Java release
endpoint still reported `i2p-2.14.0`; historical comparison provenance is
unchanged. These observations do not establish dynamic interoperability.

## Reviewed router-source commits (2026-10-25..31 continuation)

The `openssl` branch advanced from the last audited source commit
`5bcf6101a456dc991e44d3d79cb69994c7bae484` to
`ba38945eefe28eec8d02d63241d4903a8c5145b1`. The range contains 40 commit
objects (34 non-merge changes and six merge commits). The local comparison
baseline was `46738ddf6f0f9b8e01e31d7c28bc6396215f82e8`; changes below were
reviewed against the clean worktree at that revision. No upstream commit was
merged or cherry-picked.

| Upstream SHA | Subject | Decision and local result |
|---|---|---|
| `6083b362c332e65782453fad47cf6025257b51ba` | OpenRC `command_args_background` | Incompatible: upstream assumes daemonizing OpenRC commands; local `supervise-daemon` uses the foreground daemon. |
| `e4ae3b0fc4e6c9cfbf3f681993a55f3696cc92c3` | OpenRC remove `name` | Incompatible: local reload/reopen-log helper messages interpolate `${name}`. |
| `5c11f1adf9a8e8ab72747b4d6e2d0b99c3100e36` | Move Haiku daemon source | Incompatible: Haiku is outside the supported local platform matrix. |
| `8b7ebc6e774b2f64435b5233ff6d0a45e7e547ad` | Torrent verification | Already superseded: local verification is bounded to one piece per job rather than scanning whole torrents asynchronously. |
| `57d9087150cc29eda40e6d4fe625faf26497b63c` | Merge Haiku PR #2614 | Merge-only; its tree changes are represented by `5c11f1ad` and `58f44b0`. |
| `028d53dd331bc44fd6044416e909b8af5bf42149` | Check SU3 signature stream errors | Already integrated: reseed reads validate exact byte counts and stream state for content and signatures. |
| `58f44b06591239f2d87549405282cac852cf8a2b` | Fix Haiku build | Incompatible: Haiku remains unsupported by the local platform matrix. |
| `9d3825624474783126619cdbd6a0cb939b0a315d` | Merge reseed stream-error PR #2615 | Merge-only; disposition is carried by `028d53dd`. |
| `34e7dfd27d79103b6f17423d2fece2e5f52faf73` | Check torrent file read/write and reopen | Already superseded: serialized positional fd IO and exact IO results replace shared `fstream` recovery. |
| `bd2be5cd1c7e2e7a94f0a91b40bd9584026479d0` | Close torrent stream on error | Already superseded by the local fd/storage-worker ownership model and fail-closed IO results. |
| `8ca8189a9e5466a0be13cc68bdd625f95b7db4dc` | Report failed flush on next IO | Already superseded: local writes check completion directly and publish filesystem failure atomically. |
| `ab018c7cb5e938fc339c716334086acd1a1b924b` | Fix Makefile typo | Not applicable: no corresponding maintained upstream Makefile target. |
| `3042fe9d664d72aad65e3de85ecc711cfcb40dcb` | Web torrent table behavior | Incompatible: the browser console is deliberately removed; native TUI is maintained instead. |
| `c4ad7f2de74565593e9b8b71d7e33399272d81e5` | Merge OpenRC remove-name PR #2324 | Merge-only integration of `e4ae3b0f` (and web behavior from `3042fe9d`); the OpenRC hunk is incompatible because local helpers interpolate `${name}`. |
| `09c465d9df55a12cec25b6cf79c7b5a5d6c29a19` | Merge OpenRC command args PR #2265 | Merge-only; disposition is carried by `6083b362`. |
| `f879d4124b24fe8b303dd53cd4a498d2f8e97737` | Do not reannounce stopped torrent | Already integrated: `RequestTorrentTrackers` rejects stopped torrents. |
| `36c060fba39546534986d61999d8d4e225f6247f` | Send relative path in Referer | Applied: after same-origin validation, HTTP proxy rewrites `Referer` to `URL::to_string(true)`, which emits only path/query and avoids origin disclosure. |
| `398cd5b144171754d5f7440f958333480c4fea4a` | Parse DHT arguments as a field map | Already superseded: bounded `DecodeDHTFrame` validates the complete envelope and fields. |
| `4ac60de964745111702c8f0e2950238167710dcb` | Parse DHT response as a field map | Already superseded by the same strict local KRPC decoder and response validation. |
| `274e1518b79dde6cac311735989f73af465eb87c` | Destroy memory pools after messages | Applied: SSU2 pool members now precede `ReceiveService`, so reverse member destruction destroys the service before its backing pools. |
| `9a449ba7f788afc2e9e2c184f3ff427cc93ecf4e` | Delete SSU2/NTCP2 servers after transport thread | Already stronger locally: transport service and servers stop, peers clear while contexts live, then server owners reset. |
| `8dec29963d028ffb68ccc0285c5fbb04d9eb8eed` | Update legacy Makefiles | Not applicable: local build uses CMake/Ninja and a POSIX front-end; these legacy files are not maintained. |
| `67714be7efeeba8e7f54bb99e7a5666ca38ff70f` | Enable torrent RPC on Android | Already integrated: Android builds the native torrent RPC surface. |
| `bbfd34856fd8ec8a4fd0b401a650a256aa05a617` | Reset `from` before saving packet | Applied: stream-level reorder buffering clears the borrowed ratchet-session pointer before retaining a packet. |
| `0c52fc3116955748dd182c6e9ac75c3b55da49c0` | Merge torrent save-error PR #2616 | Merge-only; its torrent IO changes are represented by `34e7dfd`, `bd2be5cd` and `8ca8189a`. |
| `ac3ecb88152ecfe76853681144610d98f49662f8` | Use 64-bit RNG for DHT transaction IDs | Already stronger locally: transaction IDs and tokens use `RAND_bytes`. |
| `7761d85409bd508909f130f95815d575aa18b9f2` | Share KRPC parser for datagrams | Already superseded by the common bounded `DecodeDHTFrame` path. |
| `7bd4c2f43c999212429f2758e3c46c21b11f035d` | Pass infoHash instead of magnet | Incompatible/not needed: this extends the upstream browser-oriented RPC input; the fork has no browser console and retains its typed native control contract. |
| `6ba5fd5c1456f92b4ffb030dbc448bf0b9b7064d` | Return torrentHashes on request | Incompatible/not needed: browser-console statistics extension with no current native consumer. |
| `523c6a68de763edaaa931b8fcea6012b82c22a52` | Web context menu, hotkeys and selection | Incompatible: browser UI was deliberately removed. |
| `e81ffe8b593bb139cdcf2886b7860b92b19ecd12` | Erase previous tag before next message | Already integrated safely: tag/index are copied and erased under lock before callback dispatch. |
| `6ec6e320d8d73bb09a02fc46d18302e08b07daf7` | Use Boost flat map from 1.81 | Not applicable: local dependency declarations do not provide this API at the supported floor; no dependency bump for this optional optimization. |
| `5ddb01175083b9ca907ae3781c4920630d8695f3` | Require Boost 1.83 for flat map | Incompatible with the deliberately supported lower Boost floor; no required behavior depends on flat-map. |
| `7979231279bba9af4318211abc5e810c381731f0` | Dynamic bitset and reset request on reject | Already superseded by explicit request epochs and block state, which release rejected requests without adding a dependency. |
| `8208b890fb14499f004a6ccdbb26f98a1d8f4da6` | Handle late blocks | Incompatible as implemented upstream: fork rejects unsolicited/stale blocks using active request epoch, alignment and exact-length checks. |
| `f43cde419f3860ad2f6676557d52d6c0060b7437` | Revert I2CP reconfigure fix | Already reflected in local reconfigure behavior; absent options preserve current publication state. |
| `95d16ec8b72e32b0ff8b36b47ae00c1ee82f4216` | Merge I2CP revert PR #2623 | Merge-only; disposition is carried by `f43cde41` and `8971381b`. |
| `8971381bfa4611b233baa8825744d094746634d2` | Correct `dontPublishLeaseSet` reconfigure use | Already integrated: publication state changes only when the option is present and applied successfully. |
| `6b214f74d2c1b9d892cda29119f0942097cbfd85` | Avoid re-request after reject without replacement | Already superseded by local outgoing-request release and exact availability/request state checks. |
| `ba38945eefe28eec8d02d63241d4903a8c5145b1` | Use `find_first_off` with Boost 1.90 | Not applicable: optimization requires a newer Boost floor and its dynamic-bitset representation is not used locally. |

The three applied changes are source-level adaptations, not copied commits.
The torrent reorder fix has no isolated regression seam without exposing
private queue behavior; record this as a CI review item and add focused
coverage if the queue can be exercised without widening the public API.
All source changes remain pending manual CI compilation and relevant tests.
This range contains no distinct OpenSSL/LibreSSL, Java/Android, C++23
language-floor, or protocol wire-format change. No local build or tests were
run.

## Imported sources

| Project | URL | Branch | Commit | Imported into |
|---|---|---|---|---|
| Documentation | https://github.com/PurpleI2P/i2pd_docs_en | default (`master`) | comparison pin `3b734b1cc364ff6972fa37fa28c109ce773e81dd` (2026-12-30 verification) | `docs/` (earlier reviewed upstream snapshot plus fork edits and manually ported tunnel-example fixes) |
| Tools | https://github.com/PurpleI2P/i2pd-tools | default (`master`) | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | `tools/` (newer upstream master `75ced5002170d0224d619ed3c2930e149f991fa2` verified 2026-12-30 but not imported) |
| Router source | https://github.com/PurpleI2P/i2pd | `openssl` | reviewed through `2b9d7aec32d0db5d69321db43e1a155d03f56479` | Selective adaptation in the existing source tree |

## Reviewed router-source commits (2026-10-18/19/20 UTC)

The following commits were reviewed from `PurpleI2P/i2pd` branch `openssl`.
The window is expressed in UTC and grouped by the author timestamp; the
committer timestamp is used only when it differs, as noted below. Upstream
authors use `-04:00`, `+02:00` and `+03:00`, so a commit's local calendar date
is never a grouping key: the three SSU2 commits dated 18 October `-04:00` are
19 October UTC, while several 20 October `+02:00`/`+03:00` commits are
19 October UTC. `de32c8c3` was the observed branch tip at the end of the first
review; the continuation section below covers the later commits through
`9725b8b2`. This is a review record, not a merge base or a claim that the fork
is at upstream 3.0.0.

Enumerate the complete SHA interval before grouping by UTC. A committer-date
filter alone cannot recover author dates or earlier work on merged branches.
The first table contains **23 commits**, eight from October 18 and fifteen
from October 19–20. The six additional rows bring the total to 29.

| Upstream commit | UTC date | Subject | Local result |
|---|---|---|---|
| `18340106ec7623544e0811192c2acd8439d5d626` | 2026-10-18T01:19:38Z | Use `stringstream::view` and check `getline` EOF | Already present through local `9c54986d` in the request-side HTTP tunnel paths. |
| `475f40f8d925afc7519ffdfa59144a62b2a39017` | 2026-10-18T01:55:50Z | Use `view` in the server tunnel and count headers for the connection | Already present through local `9c54986d`; the fork keeps the member header counter and 8192-byte limit. |
| `7dfc05c098cc62a4e3144d2bb54cf985c14c2c68` | 2026-10-18T13:38:10Z | Do not save a piece of a removed torrent | Adapted: weak capture plus authoritative session-membership checks. The 2026-10-21 local follow-up adds irreversible instance tombstones, serialized cleanup and a hash reservation before re-add; regressions are prepared, pending manual CI. |
| `77ebf7516ea44cfe0960831c9161d20983f64130` | 2026-10-18T14:40:57Z | Do not save piece blocks for a stopped torrent | Applied through `Torrent::CanAcceptPieceBlock`, preserving the fork's exact offset/length checks; the piece-level mutex remains in `Piece::BlockReceived`. |
| `9c3a742dc0ae8e5aa4c104683f604185fa3639cb` | 2026-10-18T14:46:15Z | Allow connections from the Debian 12 i2pd package | Applied: the general peer floor is 0.9.57; `NETDB_MIN_HIGHBANDWIDTH_VERSION` remains 0.9.62. The policy is test-pinned; its rationale is recorded in this sync record. |
| `942d6907d2b2cfa73dceaf117457329d251f4191` | 2026-10-18T14:49:01Z | Display the torrents table after the first added torrent | Not applicable: upstream changes `contrib/torrents/web/main.js`; this fork deliberately removed the browser console. The native TUI already keeps the table visible and refreshes after commands. |
| `e3856a38fa0fe310726a39faa9df16f035c1bf69` | 2026-10-18T15:01:02Z | Use `stringstream::view` in the server response and IRC paths | Applied the response/IRC lifetime conversions; the incomplete-header compaction is covered by the `475f40f8` row. The 2026-10-21 local follow-up extracts the production HTTP header parser and prepares `test-i2ptunnel-http` plus fuzz coverage; socket/IRC validation remains pending. |
| `ec19bfb55d9fb8f4c9f35f3637c8b3c1ca33152c` | 2026-10-18T21:49:36Z | Upstream 3.0.0 release metadata | Not imported as-is. At that review the fork remained 2.61.0/0.9.70 and owns its Debian/RPM/changelog history; changing the advertised version was a separate release-identity decision. Published openi2pd 4.1.0 kept I2P 0.9.70; the current parity worktree advances `I2P_VERSION` to 0.9.71 to match Java 2.14.1's published netdb/API version without creating a release or tag. |
| `452da43bbee0bbf0cb14489bdacce7a08c1936e9` | 2026-10-19T01:21:14Z | Reject RelayRequest from a non-established SSU2 session | Already present and stronger: `HandleRelayRequest` requires `IsEstablished`, plus the fork's state whitelist and bounded validation. |
| `54068be9ca73bfb677617edc330b01eb8f983f37` | 2026-10-19T01:38:25Z | Reject RelayIntro, RelayResponse and PeerTest from a non-established session | Already present and stronger. RelayResponse deliberately permits the `Introduced` hole-punch state; PeerTest additionally requires a remote identity. |
| `472ef88b0eb3fbc3eba5fe8e0b9336a9b8df4499` | 2026-10-19T01:56:37Z | Reject PathChallenge from a non-established session | Adapted: explicit dispatch guard and state helper. `SendPathResponse()` keeps its independent established/address guard. |
| `37090fe09f7effbf65af371e71d3f4df0393514f` | 2026-10-19T11:51:09Z | Add Intel AMT ports to the reserved-port list | Applied: 16992-16995 added to `IsPortInReservedRange`; `test-routercontext-port-range` pins the complete table and the Intel AMT boundaries. |
| `38cf542b13c5d0a39ec42a38522fe08835f6cb71` | 2026-10-19T21:55:52Z | Lower the Debian Boost floor to 1.81 | Not applied as-is: the fork deliberately retains Boost.ProgramOptions 1.74 and already requires Boost.JSON/URL 1.81. Raising the program-options floor adds no needed API and would narrow supported Debian builds; GCC 13 remains the real Debian floor. |
| `f8a12d9dc757a4d225922d8c1b5ec63732ccbf4e` | 2026-10-19T22:14:46Z | Re-add pinned Boost 1.81 alternatives for bookworm | Not applicable: Debian bookworm ships GCC 12, below the fork's GCC 13/C++23 baseline. Alternative Boost package names do not solve the compiler floor. |
| `357fcc14d5b273fbaa67ef8e468a32a8d39ec7e4` | 2026-10-19T22:37:43Z | Add Ubuntu jammy packaging and refresh the UPnP patch | Omitted: `contrib/debian/` and `debian/patches/` were deliberately removed; the patch targets the old GNU make/`filelist.mk` build. Jammy's GCC 11 also cannot build this C++23 tree. The maintained Debian packaging is CMake/Ninja based. |
| `db761a5455e6ca89c1fcc6d135ff634cf17c5dd8` | 2026-10-19T23:31:36Z | Add a CMake torrents switch and RPM dependency gating | CMake half already present and stronger: `WITH_TORRENTS=ON`, target-scoped `NO_TORRENTS`, and Boost.JSON/URL gated on the option. RPM half adapted for Fedora `boost-json`/`boost-url`. The RHEL 9 `-DWITH_TORRENTS=OFF` branch is omitted: its default GCC 11 cannot build this C++23 tree and no validated `gcc-toolset-13` RPM path exists. |
| `a8915cd1d682d168d1a285a465fb2d8296176497` | 2026-10-19T23:56:57Z | `[rpm] fix typo` (missing line continuation) | Not applicable: the fork has no RHEL torrent block after the preceding omission; both specs retain valid `cmake --build` invocations and `build-system-static` rejects direct make/ninja macros. |
| `21ad7d43c81021877a1c01f1bb3e6dc0a11ab708` | 2026-10-20T01:35:49Z | Fix reseed defaults in the sample config | Partially adapted: the fork rejects the `reseed.verify=false` wording because it is fail-closed (`reseed.verify=true`, tested). Applied the built-in reseed-list wording and current URL example in `contrib/i2pd.conf` and `contrib/openbsd/i2pd.conf`; Android has no stale URL example. |
| `e34db4f7cbb3a2732d8742fe5874e8e7ff059e22` | 2026-10-20T01:53:51Z | Merge PR #2604 | Merge only; no tree change (`git diff e34db4f7 21ad7d43` is empty). Disposition is carried by the `21ad7d43` row. |
| `2598a94e4b64cf57eebb33987e6025beefe05b5e` | 2026-10-20T08:44:14Z (committer 08:44:37Z) | Require Boost.URL only on Fedora | Adapted in form: the fork declares Boost.URL only under a defined Fedora guard through F43. The 23-second author/committer skew is retained here; both timestamps are on the same UTC day. |
| `86dd211a08a12b982abab422925dd407f27e7936` | 2026-10-20T10:03:28Z | Do not install Boost.JSON/URL on Mageia | Covered by the Fedora-only Boost condition: Mageia does not install those separate packages. Mageia 9 is below the fork's GCC 13 floor regardless. |
| `233e5111ad5b9b0d4f8636fef6909435ab66dda5` | 2026-10-20T10:10:24Z | Use Ninja on Mageia 9+ | Omitted: the fork uses `cmake --build . --parallel`; it never invokes `make` or `ninja` directly. `%cmake` owns generator selection, and `build-system-static` rejects `_smp_mflags`, `%make_build`, `%ninja_build` and `%ninja` in both specs. |
| `de32c8c3f580c2c43ca09154ecfe6a20db80d19f` | 2026-10-20T10:18:46Z | Use Ninja on Mageia 9 and 11+ | Omitted for the same reason as `233e5111`; this was the previous review high-water mark. |

## Reviewed router-source commits (2026-10-20 UTC continuation)

The branch tip moved from `de32c8c3` to
`9725b8b227293a796c069ac270fa6b5b47cf9a13`. Six commits are in this
continuation. `35e25db2` is not a descendant of `de32c8c3`; its merge base is
`a8915cd1`, and it entered the branch through merge `8710fd89`. The merge
commit adds no independent tree change.

| Upstream commit | UTC date | Subject | Classification and local result |
|---|---|---|---|
| `35e25db2008a45c3beb6fba139976571999e17e3` | 2026-10-20T01:26:38Z (committer 01:30:58Z) | Use proper HTTP status codes for proxy errors | Adapted. Proxy-generated 400/500/502/504 pages use typed status codes. The fork's 1 MiB header-limit paths use 431 with `HTTPCodeToStatus(431)`. Host lookup and gateway failures map to 502, a missing I2P stream to 504 and a generic internal failure to 500. Preserve the nil-socket and bounded-buffer guards. |
| `137dde2f433b2142eec7a2307608d7d082be086f` | 2026-10-20T15:10:48Z | `[rpm] update release spec` | No applicable hunk. The Fedora-only Boost.JSON/URL guards predate this commit (`2598a94e`/`86dd211a`); the Ninja/Mageia matrix is obsolete under `%cmake` + `cmake --build`; the `0%{?rhel} <= 9` condition is false-positive when `%rhel` is undefined and incompatible with the Boost 1.81 torrent floor. |
| `c5e8e10a6ca88089756a306386bbed7bce761cac` | 2026-10-20T17:33:44Z | `[build] win: add torrent web ui files to package` | Incompatible and obsolete. It packages `contrib/torrents/web`, which the fork deliberately removed; there is no browser console or matching Windows installer structure to update. Copyright-year edits also conflict with the short LICENSE-reference header policy. |
| `8710fd894136e80afc769a30138ffe99ba461467` | 2026-10-20T19:07:44Z | Merge pull request #2603 from pobregat0/proxy-error-codes | Merge-only. Its tree change is exactly `35e25db2`; disposition is carried by that row. |
| `032b8a61cec906a01c728da2b9ee6135dac89e38` | 2026-10-20T19:55:14Z | Use `istarts_with` instead of `iequals` | Integrated (superseded by a stronger parser). The fork's `I2PTunnelHTTP.h` already uses an ASCII case-insensitive `StartsWith` and the bounded parser; mixed-case Host/Connection/Keep-Alive/X-I2P and lowercase Upgrade regressions were added to `test-i2ptunnel-http`. |
| `9725b8b227293a796c069ac270fa6b5b47cf9a13` | 2026-10-20T22:29:04Z | Get peers and announce torrent to our node if in our bucket | Applicable, implemented by static analysis with fork guards. `DHTTorrent::GetPeers()`/`RemovePeer()`, the reserved local rendezvous slot and `RoutingTable::IsInOurBucket()` empty-leaf fallback support the path; private/stopped/removed suppression, `MAX_DHT_TORRENTS`, per-torrent peer caps, unannounce-on-stop and the fork's seed bit for `noseed` queries are preserved. |

Dependency/impact review: the HTTP commit depends only on the existing
`HTTPRes`/`HTTPCodeToStatus` stack; the `istarts_with` cleanup is already
absorbed by the fork's header-only bounded parser; the DHT change reuses the
existing `TorrentsDHT`, `TorrentsTunnel`, identity and peer-origin APIs with no
new library or wire format. The RPM/Windows rows are packaging-only. The fork
keeps C++23, CMake/Ninja through `cmake --build`, native TUI/Android and no
browser console.

The source changes are implemented by static analysis only and are pending
manual CI compilation and tests. The previous continuation adds the Intel AMT
reserved-port table and its regression, adapts the reseed sample wording
without changing the fail-closed verification default, and carries the
applicable RPM Fedora Boost guard. The 2026-10-20 continuation adds the proxy
error status classification (including the fork-only 431 header-limit path),
the DHT rendezvous self-announce with fork caps/seed semantics, and mixed-case
HTTP tunnel header regressions. No upstream file was copied wholesale and no
merge or cherry-pick was used. [Changed files](files-changed.md) records the affected
local files. [Tracking](../tracking/TODO.md) covers the remaining NetDb, I2PTunnel, torrent,
packaging and device validation.

The pinned upstream documentation tree contains **46 files**: 39 Markdown
documents, the two branding images (`img/logo.png`, `img/favicon.ico`) and five
tutorial images, with **no `.html` or `.htm` files**. There is therefore no
HTML source to convert at this pin. The only inline HTML in the upstream tree
was the anchor form used by the torrent RPC reference; those anchors were
converted to Markdown heading attributes (`{#auth}`, `{#methods}`,
`{#torrent-fields}`, `{#peer-object}`, `{#file-object}`,
`{#file-stats-object}`, `{#tracker-entry}`, `{#tracker-stats-entry}` and
`{#units}`) and `attr_list` was added to the optional MkDocs configuration.

Coverage of the 46 upstream files is:

- **44 direct imports** under the same path;
- **2 renamed imports** for the nested BitTorrent guide and RPC reference:
  `tutorials/Filesharing/I2PD Built-in Torrent/` upstream maps to
  `tutorials/Filesharing/built-in-torrent/` locally. The mapping is recorded
  once in `contrib/upstream/docs-path-map.txt` and used by `sync.sh`;
- **74 fork-owned local paths** (61 Markdown pages plus 13 assets; C++23, IPC,
  TUI, torrent architecture, Android, CMake/POSIX make, Perl, OpenBSD, security,
  branding and reports) coexist in `docs/` but are not upstream imports.
  Together with the two renamed torrent pages they account for the 76
  local-only paths after the 44 direct imports.

The five tutorial diagrams under `tutorials/media/` are byte-identical to the
pinned upstream tree. `docs/img/logo.png` and `docs/img/favicon.ico` are
intentionally replaced by the official openi2pd assets; upstream branding is
not treated as the fork's identity. License text is preserved unchanged in
`LICENSE` and `about/license.md`.

The old flat `tutorials/Filesharing/built-inTorrent.md` page was removed; it
was a duplicate of the upstream nested guide. The current comparison page
`INTEROPERABILITY.md` replaces the earlier `interop-matrix.md`; the superseded
file was removed to avoid two competing matrices.

If a future upstream commit introduces HTML, convert it manually to Markdown
before importing, preserve headings, tables, diagrams/images, code blocks,
anchors and links, and record the source URL/commit in this document. Do not
add an HTML converter, JavaScript runtime or download step to the daemon build.

## Imported-file rules

- Upstream license and copyright notices are preserved:
  `docs/LICENSE`, `docs/about/license.md`,
  `tools/LICENSE`, and copyright headers in source files.
- Tool provenance, imported/local-only files and per-executable coverage are
  recorded in `docs/tools/provenance.md`; `tools/test-tools-inventory.cmake`
  checks the manifest and source inventory.
- Documentation provenance is split into three explicit inventories:
  `contrib/upstream/docs-files.txt` (upstream paths),
  `contrib/upstream/docs-path-map.txt` (renamed upstream paths) and
  `contrib/upstream/docs-extra-files.txt` (LICENSE/README/MkDocs). Fork-owned
  pages are not copied from upstream and must not be added to these manifests.
- The upstream `mkdocs.yml` was adapted to `docs_dir: .`, the fork name and the
  integrated navigation; MkDocs is optional for publishing static docs and is
  not a daemon, build or runtime dependency. It is not invoked by CMake, the
  router, the TUI or any test that the daemon needs to run.
- `tools/Makefile`, `tools/CMakeLists.txt`, `dependencies.sh`,
  `.gitmodules` and the `i2pd` submodule directory were **not** imported.
  `tools/CMakeLists.txt` is a new in-tree build definition.
- Tool sources were adapted to C++23 and the in-tree libraries. Functional
  changes are listed in `security-audit.md` and `files-changed.md`.
- Fork-specific user guides (C++23, multiprocess IPC, TUI, native BitTorrent,
  Android, CMake/POSIX make, Perl and OpenBSD) are maintained locally and are
  not overwritten by a bulk upstream copy.

## Fork documentation map

| Area | Local source of truth |
|---|---|
| C++23 and ownership | `docs/cpp23-migration.md`, `docs/devs/building/requirements.md` |
| Multiprocess IPC and privilege separation | `docs/security/privilege-separation.md`, `docs/security/ipc-protocol.md`, `docs/security/process-capabilities.md`, `docs/security/windows-worker-ipc.md` |
| TUI | `docs/tui-ipc.md`, `docs/TUI-WINDOWS.md`, `docs/user-guide/run.md`, `tui/` |
| BitTorrent | `docs/torrent/`, `docs/tutorials/Filesharing/built-in-torrent/`, `libi2pd_client/Torrents*` |
| Android | `docs/android-modernization.md`, `docs/android-java25.md`, `docs/android-jni-status.md`, `docs/devs/building/android.md`, `android/` |
| CMake and POSIX make | `docs/build-system.md`, `docs/dependencies.md`, `docs/devs/building/unix.md` |
| Perl | `docs/development/perl-migration.md`, `docs/tools/i2pdctl.md`, `tools/scripts/` |
| OpenBSD | `docs/security/openbsd-validation.md`, `contrib/openbsd/`, `privsep/OpenBSDSandbox.*` |
| Current Java interoperability | `.agents/audits/interoperability/INTEROPERABILITY.md` (the legacy `interop-matrix.md` was removed as a duplicate) |

## Reproducible comparison

Use read-only GitHub branch and SHA comparisons and the
[upstream checklist](../skills/openi2pd-upstream/references/sync-checklist.md).
Inspect each diff and the local callers manually. Resolve the docs and tools
pins independently of the router source. The manifests map imported paths
and preserve the local exceptions. The comparison script, coverage checks
and link validators require separate authorization under the
[static development policy](../workflows/STATIC-DEVELOPMENT.md).

### Link and content check

Review changed relative links, images, anchors and examples manually
against the current tree. Leave automated checks to authorized manual CI.

- `docs/about/contributing.md` and `docs/testing.md` describe the static checks.
- `docs/index.md` is the published documentation home and `docs/README.md` is its source-tree pointer; `docs/developer-guide/README.md`
  is the developer entry point; `docs/mkdocs.yml` is publication-only.
- The upstream pages that mention the removed web console are adapted locally
  to the TUI and optional loopback RPC. Do not restore a browser UI.
- Torrent pages must match `libi2pd_client/TorrentsRPC.cpp` and
  `libi2pd_client/TorrentsTunnel.cpp`: POST + `application/json`, loopback-only
  RPC, no CORS/preflight, no static web route and no clearnet fallback.
  `docs/torrent/ipc.md` must match `daemon/TuiServerCommon.cpp` and
  `libi2pd/TuiProtocol.h`.
- Check TUI keys and views against `tui/main.cpp` and the Default, Vi and
  Emacs bindings. Check English, Spanish, Russian and Simplified Chinese.
- Android build instructions must match `android/app/build.gradle`,
  `android/gradle/wrapper/gradle-wrapper.properties`, the Android CMake graph
  and `android/tools/java25-probe/check-config.sh`.
- C++23, IPC, Android, CMake, Perl and OpenBSD guides remain fork-owned; merge
  only upstream technical corrections that still apply.
- `docs/user-guide/install.md` must list only supported platforms
  (Linux, OpenBSD, Windows, Android); macOS, FreeBSD and Solaris are explicitly
  unsupported by the CMake entry point and are not advertised as installable.
- `docs/devs/building/requirements.md`, `docs/build-system.md` and
  `docs/devs/building/unix.md` are the CMake/toolchain source of truth. Do not
  reintroduce GNU make, the removed `[http]` console options or upstream
  submodule instructions.

## After a manual sync

1. Update the reviewed boundary and individual dispositions. Change the
   documentation or tools manifests only for actual import changes.
2. Record renamed paths in `contrib/upstream/docs-path-map.txt`. Preserve
   licenses, local adaptations, navigation and unique canonical pages.
3. Synchronize the [public guide](../../docs/upstream-sync.md),
   [attribution](../../docs/attribution-audit.md), [changed files](files-changed.md),
   applicable skills and coordinator-owned tracking.
4. Record outstanding checks and the exact revision of any historical
   evidence. Configuration, builds, tests and automated documentation
   checks belong to separately authorized manual CI.

## Post-high-water verification (2026-10-21)

The read-only October 21 check saw `9725b8b227293a796c069ac270fa6b5b47cf9a13`
as the `openssl` branch tip. The six commits in `de32c8c3..9725b8b2` form
the first continuation. No upstream file was copied wholesale and no merge
or cherry-pick was used.

The verification pass closed fork-side integration gaps exposed by that
continuation:

- `9725b8b2` now removes our own rendezvous peer on stop/remove
  (`DHTTorrent::RemovePeer`, `TorrentsDHT::Unannounce`), reserves one local
  slot when remote announcers fill `MAX_DHT_PEERS_PER_TORRENT`, checks
  `Torrent::IsRemoved`, and matches upstream's empty-bucket fallback in
  `RoutingTable::IsInOurBucket`. The DHT interop/security regressions pin the
  multi-bucket predicate, local reserved slot and removal.
- `35e25db2` status constants moved to `HTTPProxy.h` with
  `HTTPProxyFailureStatus()`; `test-http-proxy-limits` pins 400/431/500/502/504
  and `test-http-res` serializes each proxy-generated status line.
- The bounded `I2PTunnelHTTP` parser now rejects obsolete obs-fold
  (leading SP/HTAB) header continuations, with mixed-case
  `Proxy-Connection` and folded-header regressions.
- The 137dde2f row records why even its RHEL conditional is unsafe to copy
  (`0 <= 9` when undefined), not merely why this fork omits it.

These are static-only changes pending manual CI compilation/tests; no new
upstream commit or dynamic interoperability evidence is claimed.


## Continuation 9725b8b2..5bcf6101 (2026-10-22..25 UTC)

The 15 commits through `5bcf6101a456dc991e44d3d79cb69994c7bae484` include
`14261bb7`, authored October 22 at 21:00:42 UTC and committed at 21:14:42 UTC.
The range touches only seven
files (`Makefile.linux`, a Debian UPnP patch, `libi2pd/Signature.cpp` and the
`libi2pd_client/Torrents*` files); no SSU2/NTCP2/I2NP/netDb/Garlic change,
dependency-floor change, web-console restoration or bulk import is involved.
`git diff --stat 9725b8b2..5bcf6101` is 7 files, +128/-43. All rows below are
static dispositions; no workflow was dispatched.

| SHA | Subject | Disposition |
|---|---|---|
| `b31431ba` | check DSA signing result instead of dereferencing NULL signature | **Equivalent (fork stronger).** `Signature.cpp` already checks `MDCtxPtr`, `EVP_DigestSignInit`/`EVP_DigestSign`, DER decode, `r`/`s`, and zeroes the signature on every failure; the LibreSSL `DSA_do_sign` NULL path is guarded too. No hunk applied. |
| `b77073bf` | Merge PR #2606 | **Merge-only**; disposition carried by `b31431ba`. |
| `05d05ff6` | eliminate extra copy of block to send | **Integrated with adaptation.** `SendPieceMsg` now builds the 13-byte header in `std::array` and passes a header/payload buffer pair to `SendBuffer`, which copies once synchronously before `Stream::Send` posts the owning buffer. The caller's `Piece::CopyBlock` vector therefore still outlives only the call, as before. `m_NumPieces` and the completion/abort handler are unchanged; `PIECE_MSG_LENGTH` added. |
| `1a5c0bde` | handle cancel msg | **Integrated with fork divergence.** Added BEP 3 message id 8 and exact 12-byte parser; removes only a queued request and does not interrupt an in-flight send. Unlike upstream, the reject is gated on `m_IsFast` to preserve BEP 6 behavior. |
| `18a73d64` | send not interested when complete | **Integrated.** Added `PeerConnection::TorrentComplete()`: close seeds, reset stats, release outgoing requests and send *not interested* to remaining peers; the tunnel completion closure now calls it. |
| `e7660d0b` | not interested only if peer doesn't have more pieces | **Integrated.** `GetNextBlockToRequest` now checks `HasIncompletePieces(m_RemoteBitfield)`; choke and remote-not-interested handlers clear the corresponding rate. The fork's epoch-based `ReleaseOutgoingRequests()` remains the request-accounting implementation. |
| `c87decbe` | set datagram tracker port to 6969 if omitted | **Integrated with a deliberate difference.** Added `DATAGRAM_TRACKER_DEFAULT_PORT` and applies it at both datagram send/connect use sites. The stored tracker URL is not rewritten, because `IsTorrentTracker` compares the exact `URL::to_string()` identity against the torrent announce. |
| `bb302d89` | set filesystem error if can't create directories/part files | **Integrated with fork adaptation.** Added `eTorrentErrorFilesystem` and `"Filesystem error"`, made `Torrent::m_Error` atomic because `InitTorrentFiles` runs on the disk worker, and now checks `CreateAndReserveFile` failure (which also covers missing directories) without ever falling back to parent filesystem IO, and the initial tracker announce moved behind `InitTorrentFiles` on the disk worker so a torrent whose files could not be created is never announced as a live peer. A freshly created part file still does not mark its file `present`. The fork goes further than upstream: the add-time disk job and its announce continuation carry a `weak_from_this()` owner reference instead of raw `this`, every announce path (initial, periodic, start, reannounce) skips a torrent with a non-zero error, and a later verified piece write clears `eTorrentErrorFilesystem` so a transient preparation failure is not permanent. `TorrentErrorStr` stays English. |
| `a646ac2c` | check if received block was applied | **Integrated (security/memory).** `Piece::BlockReceived` now returns true only for a newly applied block; `HandlePieceMsg` gates completion/hash/save and download accounting on that result. This prevents duplicate/unsolicited blocks on a complete piece from forcing a re-hash, disk rewrite or invalidation. The fork's stricter alignment/length checks are retained. |
| `e64e5109` | close torrent's files on stop | **Integrated.** The existing disk-service resume post now closes every `TorrentFile` before `SaveTorrentResumeFile`; it captures the strong `shared_ptr<Torrent>` and never raw `this`. Payload/SAF handles are released on stop rather than waiting for the 90-second inactivity sweep. |
| `5bcf6101` | reset piece if not able to save | **Equivalent (fork stronger).** `Piece::Dump` already returns `bool`, refuses unverified writes and the caller invalidates the piece on failure. Only the small `m_UploadRate = 0` reset on remote *not interested* was adopted. |
| `14261bb7` | fix Makefile.linux logic | **Omitted: no GNU make.** `Makefile.linux` does not exist; GCC 13/Clang 17 are hard floors. Boost.JSON/URL, `NO_TORRENTS`, static-Boost discovery and atomics are already modelled in CMake, which fails configure instead of silently disabling torrents. Do not import the compiler-version heuristic. |
| `b1a30e99` | fix UPnP patch | **Omitted: obsolete packaging path.** `debian/patches/` was deliberately removed; CMake `WITH_UPNP` defaults ON and every maintained package supplies MiniUPnPc. `daemon/UPnP.cpp` and `FindMiniUPnPc.cmake` did not change in this window and already exceed the legacy patch. |
| `20e30320` | Merge PR #2610 | **Merge-only**; no independent tree change. |
| `597ef7a5` | Merge PR #2609 | **Merge-only**; no independent tree change. |

Fork guards retained in the adapted torrent paths: private-swarm/DHT/PEX
suppression, `IsStopped()`/`IsRemoved()` checks, pending-write withholding,
worker-mediated storage authority, bounded queues and the no-fallback rule for
isolated/SAF payload storage. The web console, browser RPC assets, GNU make and
the Debian quilt series remain absent. `b31431ba` confirms that a provider
without DSA can return a null signature; openi2pd already fails closed there.
(Superseded by later source state: `Signer::Sign` now returns `bool` with
`Signer::SignVerified`, `PrivateKeys`/`OfflinePrivateKeys` propagate failure,
and LeaseSet2/encrypted LeaseSet self-verify; CRY-236 is Implemented /
static.)

## Follow-up remote window reviewed on 2026-11-04

Read-only GitHub APIs resolved `openssl` to
`cbd314921d7a9a9638c749bb740f670def5a6d28`. No merge, cherry-pick or remote
validation was performed. Java's latest release endpoint still identifies
`i2p-2.14.0`; its peeled tag matches the pinned
`3c98503c5f14efe7bdd783528ba7f621f12d8081`.

| SHA | Decision |
|---|---|
| `2d67d3c14868267dfeec968823014bb9433c1bd4` | Already implemented: availability excludes peers without an advertised bitfield. Retain the fork's remote-only swarm semantics rather than substituting local completion. |
| `afcaa91959cc9cd3867cfc798a5c422e0b2a3ef3` | Already implemented: TunnelPool snapshots test state under its mutex and creates replacement tunnels in phase two outside pool locks. |
| `cbd314921d7a9a9638c749bb740f670def5a6d28` | Omitted container optimization: no demonstrated correctness need justifies changing the SSU2 map and dependency assumptions in this increment. |

The earlier `09af6d07` replacement deferral is narrower now: owner-checked
registry removal and synchronous idle retirement are implemented statically.
Incoming duplicate replacement policy itself remains deferred; a safe erase
alone does not establish Java's inactivity/replacement policy.

Follow-up verification during the executor/lease continuation again resolved
`openssl` to `cbd314921d7a9a9638c749bb740f670def5a6d28` and Java's latest
release to `i2p-2.14.0` (published 2026-10-22). No new upstream window or
additional imported change was found; the dispositions above remain in force.

## RPC diagnostic follow-up (2026-11-04, static)

A later read-only GitHub API lookup resolves `openssl` to
`4885bedfb490c42f0f831ae12ca4aab776c39021`. Java remains at the pinned
2.14.0 revision above. This window changes diagnostics only; no wire or
persisted format changes are imported.

| SHA | Decision |
|---|---|
| `328a56947e4821aa92b1abd2b01488afe5e73aae` | Adapted: duplicate torrent RPC requests now produce a warning with a fixed outcome, omitting the user-controlled torrent name. The second hunk reports missing browser files and has no applicable native-console path. |
| `4885bedfb490c42f0f831ae12ca4aab776c39021` | Merge-only: carries the diagnostic change above, with no separate adaptation. |

The negative source contract pins operand-free duplicate warnings. Compilation
and manual CI remain pending for the unpublished tree.

## Continuation `4885bedf..9702ba83` (2026-11-08, static)

The `openssl` head is now `9702ba83ee82e52a698f1568ae6aef35b17c81a9`.
The GitHub comparison contains eighteen commits after the prior audited
`4885bedfb490c42f0f831ae12ca4aab776c39021`. Exact API responses and patches
are retained outside the tree under `/var/tmp/openi2pd-upstream-nov8/`.
No merge or cherry-pick was performed. The following decisions describe the
current source review; adapted code remains Pending CI compilation/tests.

| SHA | Decision |
|---|---|
| `552d6f25d59f47310e273effce6f47f09e842991` | Adapted: a reload-local destination cache shares the key loader's complete transient-prefix policy. All client/server/torrent lookup and insertion sites skip transient identities while retaining file-backed reuse. Header-level regression prepared. |
| `8c7f3b20cf56caece2426c782593ced49ddb77e9` | Adapted: initial tracker/DHT discovery waits for durable current-generation state, file preparation and resume verification. Private swarms never enter DHT; initial authority is consumed once. Prepared policy and coalesced-write regressions, Pending CI. |
| `f88def67c6b826228cae6118a51bd67e5bed70fa` | Partially implemented: file-selection and request scheduling update interest; periodic refresh after remote availability changes remains pending. |
| `2473f681cfb128cdf170562b564fbcbbb16af8e4` | Partially implemented with the preceding interest change; any adaptation must preserve active-request ownership rather than blindly clear interest. |
| `642688e641ea5e25b1c2b4a1c7144c5b219a08b8` | Incompatible browser-console rendering; retain native TUI and typed presentation paths. |
| `2ad5c1a537193064070a63fc7ef8fe897663f364` | Already implemented through the fork's owned torrent/disk callback restructuring; no unused raw-this capture to import. |
| `dc8bdea1da7535b5aaaf03bffcca8e9a345e5ee7` | Already implemented: ParseTorrentMagnet accepts bounded 32-character base32 and 40-character hex infohashes. |
| `67cd6a0848c3e637e886654aee9564cb863fdbc2` | Adapted: fixed-extent borrowed alphabet spans and a span-based HashedStorage initializer migrate netDb, profiles, address book and persistence tests together. Exact alphabet/extent regressions prepared; encoded bytes and shard names are unchanged. |
| `bc849eafd6a4eded3e48dec88a7fb939f1814ae8` | Applicable via adaptation, Pending: RouterInfo path API must agree with fork storage authority and consumers. |
| `e20cf4c9608f99cc4ab61d324d259e11cea4dc00` | Applicable via adaptation, Pending: typed HashedStorage paths require coordinated no-follow/root-confined consumers. |
| `e7a1802bee3b87f4d33541cba194ae7258b5a566` | Obsolete without the preceding path import; fixes an upstream Windows call site absent from this interface revision. |
| `b89360354d356f7d468280c861a4102c019bf850` | Adapted: reject LeaseSet1 delivered through an ECIES session before parsing, cache replacement or peer binding. Signed plaintext positive and masked-type rejection controls prepared. |
| `b106bceb0f0c6ea03350fc33a4a89e5c19945f21` | Applicable via adaptation, Pending: logger paths must retain private no-reparse creation and rotation authority. |
| `ac289ff03a4528e961ba33da91e735259405a0b4` | Already equivalent bounded extension checks; ends_with modernization is optional and supplies no additional fix here. |
| `0eee25973810d3392bdf092f51fe1db1fd8e94cc` | Partially implemented: std::filesystem is already used; ReadDir interface migration remains pending. GNU Make changes are incompatible. |
| `9108cb88ea4c5800132c7c7741fc2ff0b6e47168` | Applicable via adaptation, Pending: central data/certificate path migration must omit removed HTTP administration paths. |
| `26cce428e2f6d5afd0605d30af832af0440a2e78` | Obsolete: the fork never imported the invalid string/path operator combination fixed for macOS. |
| `9702ba83ee82e52a698f1568ae6aef35b17c81a9` | Applicable via adaptation, Pending: final typed-path conversions belong to a coherent storage API migration, not isolated string replacements. |

Java's latest stable release is now `i2p-2.14.1`, published 2026-11-06.
Tag object `1e85daffd1d5ab4add91a0fc7af30525dcca2808` peels to
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. The fifteen-commit patch window
from pinned 2.14.0 was reviewed selectively. Java's NTCP2 PQ correction
`52456c82bd03cb44fa7b5dac9b43ddcfe6257531` has no demonstrated native
equivalent: the native public-key/ciphertext offsets, advertised lengths and
buffer static assertions already include the PQ segments. The Java
Destination-size correction is likewise absent from IdentityEx's actual
certificate-extent sizing. No speculative crypto or wire changes were made.
The 2.14.0 and 2.13.0 source pins and old dynamic evidence remain unchanged;
this metadata update does not establish full 2.14.1 interoperability.

## openssl continuation through 4f357490

The next two commits after 9702ba83 are reviewed individually. Implemented /
static, Pending CI compilation / Pending CI tests; no merge or cherry-pick.

| SHA | Decision |
|---|---|
| `026d9a99edec786e1827cacdfc76feb4bfa2369e` | Applicable via adaptation: use direct upload/download bandwidth samples instead of averaging with the previous rate. Its intermediate 250 ms period is superseded by the following commit. |
| `4f357490f7fed257e5a6a64750ebd8b8e5950bf2` | Applicable via adaptation: final sampling period is 2500 ms, despite the commit message's 3.5-second wording. Preserve the fork's independent 30-second idle decay. |

The scheduler regression now compares chrono durations rather than numeric
seconds against milliseconds. Neither change alters a wire or persisted
format, and live peer-performance parity remains unverified.

## December 22 recheck and local adaptations

The openssl tip remained `fbae70efb8257a52140f6435b2520b9257696d35`.
There were no later commits to classify. The initial dispositions in
the 213-commit table record the state at review time.

- Rows 001 and 002, `e2b984b5` and `2000d774`. Adapted locally using
  a 256-slot ring and a fixed drain batch. Reserve the wake before
  publishing the first item. Preserve oldest eviction, release outside
  the lock and reject retired wakes. Each new batch yields a service
  turn. A failed handler releases the rest of its detached batch.
- Rows 005 and 006, `55fde4b6` and `5ba20005`. The classifier already
  covered the benchmark network. Proxy and firewall tests now check
  198.19.255.255 and the adjacent 198.20.0.0 control.

Implemented / static. Pending CI compilation and Pending CI tests.

## December 24 continuation through 3919a967

The upstream `openssl` tip observed on 2026-12-24 is
`3919a967b8242556067ba30414aa8cb35d7a6873`, containing 18 commits after
`fbae70efb8257a52140f6435b2520b9257696d35`. The range is reviewed
commit by commit for applicability; merge commits are classified as
merge-only and never cherry-picked.

| Upstream commit | Local disposition |
|---|---|
| `0fa7b22bc9556e4beaa31c2841412c3a2345fd97` | Equivalent: openi2pd SSU2 block whitelist already rejects I2NP/fragment blocks in PeerTest/HolePunch states; regression test-ssu2-preauth extended. |
| `28fe5777df5ed771eaee743b31e0310ea2f878aa` | Equivalent: expired ratchet ACK requests already removed on cleanup; regression test-eciesx25519-ratchet-session extended. |
| `d0700fe25e199d2e337cfc04bd87512298e1fb17` | Equivalent: `CreateLeaseSet2MessageHandler` already checks each private-key length against `GetI2CPPrivateKeyLen` before staging or installing keys. |
| `c545402b6aa0b4b289308b5956b2f72948c09ee3` | Equivalent: session identifiers are selected from CSPRNG and rejected when `0xFFFF` or already assigned; atomic insertion retains the non-sentinel rule. |
| `7a6a0a7d08a4ceb67b3b801f620b6823b856c5ba` | Equivalent: forced-firewall state is preserved when clearing PeerTest NAT errors and status; regression coverage retained. |
| `00e95197dcae2f820bb77955749c277d6644b98c` | Adopted: NetDb persist interval ceiling raised to 7200 seconds (two hours) and configuration documentation updated. |
| `14051a72410893090f5bcddbde070b3fa4c26de0` | Equivalent (fork stricter): signing failures propagate and unpublished/failed LeaseSets are not published; `SignVerified` and ratchet ACK fixes harden the same path. |
| `07999a586b5d7f0ec425f6275b5f5dc8749fff30` | Adopted under the tag-map mutex: shrink an oversized ECIES tag map after expired/terminated tag removal. |
| `66958b7fe2f2c7b974cdc37fc1e280c7a44f55ef` | Equivalent: openi2pd `Log::Start` re-arms its start/running state under the lifecycle mutex; it has no separate stopped flag to leave stale. |
| `640f92a71793ca73ce5b6ff74411268e59f2baa6` | Deferred at that review: openi2pd already bounded up to eight pending reply splits with first-tag promotion and a three-minute pending timeout. The later 2026-12-25 static continuations adapted the Java master `0cf6cf3` single pending inbound ES tagset, 128 consumed-tag floor, first-tag promotion and 30 s old-tagset expiry while retaining the separate bounded NSR reply splits; see the Java master section below. |
| `8c84fee3a28882b833d65a8489d0c236ee27ea87` | Equivalent: `I2CPSession::Stop`/`Terminate` already post termination to the owner service thread when called from a destination or timer thread, avoiding self-join. |
| Merge commits `4ec5f544`, `1b697b8e`, `884e9dec`, `39f82803`, `164471a6`, `4eca961c`, `3919a967` | Merge-only; no additional source hunks beyond the classified commits above. |

Status: Implemented / static for the adopted persist ceiling and tag-map
rehash; Pending CI compilation and Pending CI tests. No dynamic upstream
comparison or new release is claimed.

## Continuation `3919a967..af5ec421` (2026-12-24, static)

The read-only GitHub comparison for `PurpleI2P/i2pd:openssl` resolved
the tip to `af5ec421baad000ac53c080e4f651529c3c81f05`; two commits
follow the previously reviewed `3919a967b8242556067ba30414aa8cb35d7a6873`.
Neither commit changes I2P wire or persisted formats, and no merge,
cherry-pick or workflow was performed.

| Upstream commit | Local disposition |
|---|---|
| `821ddf7799bc984fef8a3075971e3b700e0a9eac` | Equivalent / already stronger locally; no port. `libi2pd_client/Torrents.cpp` `ProcessUploadRequests` rejects a stale upload epoch, unavailable capacity, canceled duplicate and disk-load failure under `m_IsFast`. A `SendRequestedBlock` false result on a cache miss falls through to the bounded disk load, so upstream's unconditional reject-on-false would skip the fork's storage path. |
| `af5ec421baad000ac53c080e4f651529c3c81f05` | No port; local design is stronger. `GarlicDestination::AddECIESx25519SessionNextTagImpl` serializes prepare/commit and bounded eviction under `m_TagsMutex`; `GenerateMoreReceiveTags` keeps per-tag collision and capacity handling. Reserving `m_ECIESx25519Tags` outside that lock would regress the transactional contract. A future single-lock batch helper must preserve checkpoint/prepare/commit and `test-ratchet-tag-publication`; none is required for functional parity. |

Status: Implemented / static dispositions only; no source import or
dynamic upstream comparison is claimed.


## Continuation `af5ec421..711b026c` (2026-12-24..25, static)

The read-only upstream comparison advanced the `openssl` tip from
`af5ec421baad000ac53c080e4f651529c3c81f05` to
`711b026c34c27888631819e02edea2f12c166a0f`. The window contains two
commits after the previously reviewed tip. No merge, cherry-pick, workflow
dispatch or dynamic upstream comparison was performed.

| Upstream commit | Local disposition |
|---|---|
| `528eb669c3952de761295ca9e72300ecc10ce622` | `TunnelPool: clamp tunnel quantity in Reconfigure`. Already implemented and slightly stronger locally: `TunnelPool::Reconfigure()` clamps inbound/outbound quantities to the 16-tunnel maximum and rejects non-positive input without changing the existing pool; the constructor also clamps configured quantities to 1..16. `test-tunnelpool-build-backoff` covers the boundary behavior. No further source change was required for the upstream hunk. |
| `711b026c34c27888631819e02edea2f12c166a0f` | Merge pull request #2724 carrying `528eb669`; merge-only, no independent tree change or conflict resolution beyond the classified source commit. |

Status: Implemented / static; Pending CI compilation and Pending CI tests.
No local package, build, test or dynamic upstream comparison is claimed.

## Continuation `711b026c..faa9106` (2026-12-25, static)

The read-only upstream comparison advanced the `openssl` tip from
`711b026c34c27888631819e02edea2f12c166a0f` to
`faa91061690f7f404bc018d1d5c02379f6a3b83f` (merge of PR #2727). The
window contains one source commit after the previously reviewed tip.
No merge, cherry-pick, workflow dispatch or dynamic upstream comparison
was performed.

| Upstream commit | Local disposition |
|---|---|
| `e44dd089281c4436bb9a5253a356cb200f6d984d` | Adopted with bounds and wire-length accounting: `Torrents.h` now uses a linearly decaying peer rate (`PEER_RATE_DECAY_TIME = 10000` ms), `DecayPeerRateByElapsed`/`DecayPeerRateAt` and `AddPeerRateSample`; every applied downloaded block and every successfully sent piece commits the actual payload length to the decaying rate instead of waiting for a fixed sampling window. The helper splits multiplication to avoid overflow, preserves the last rate on a non-monotonic timestamp, and resets stale timestamps when choke/not-interested clears a direction. The old `UpdateIdleRates`, sampling counters and fields were removed; `test-torrents-scheduler` pins the decay arithmetic, actual-length contribution, clock regression and large-value bounds. |
| `faa91061690f7f404bc018d1d5c02379f6a3b83f` | Merge pull request #2727 carrying `e44dd08`; merge-only, no independent tree change or conflict resolution beyond the classified source commit. |

Status: Implemented / static; Pending CI compilation and Pending CI tests.
No upstream source tree is vendored, no release metadata changes and no
local package, build, test or dynamic upstream comparison is claimed.

## Java master reference review (`c594169`, 2026-12-25, static)

A read-only review compared the post-2.14.1 Java `master` tip
`c594169716a5f345061c6defda0f400c3b8e60ae` (146 commits after the stable
`i2p-2.14.1` commit `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`) for future and
experimental changes. This is a source-review record, not a new compatibility
target: stable Java remains `i2p-2.14.1`, and no Java tree is vendored or
executed.

The review informed the following static adaptations, all Implemented / static,
Pending CI compilation and Pending CI tests:

- **Reseed inventory (`e7d921e`, `306c56b`).** The default reseed list now
  starts with `https://reseed.tidepeers.org/`, adds
  `operator_at_tidepeers.org.crt`, and renews
  `creativecowpat_at_mail.i2p.crt`. The existing local fail-closed trust split,
  SU3 verification and anonymous archive bounds remain unchanged; the Java
  master size/timeout reductions were reviewed but are not claimed as a byte
  parity change here.
- **Tunnel quantity clamps (`70389f7`, `113ac0f`, `b049b37`).** Java master
  clamps tunnel quantities to 1..16 in settings parsing/reconfiguration. The
  native constructor and `Reconfigure()` enforce the same 1..16 bounds as
  described in the `528eb669` row above.
- **Ratchet inbound NEXT_KEY hygiene (`0cf6cf3`).** Native ratchet state now
  keeps one pending inbound ES tagset, requires at least 128 consumed tags on
  the current set before accepting a ratchet key, promotes the pending set on
  its first authenticated tag, shortens the superseded set's expiry to 30
  seconds, and rejects duplicate/early keys. The local eight-split pending NSR
  reply-tagset bound remains separate.

Other Java master entries reviewed in the window are mostly Jetty/Susimail/
console/eepsite/build, Android/i2psnark UI, and other hardening changes that do
not map to the current fork's native surfaces; they remain unported unless a
separate proposal is approved. No new release or tag was created.

## Java master reference review (`9b12ffe`, 2026-12-25, static)

A read-only follow-up reviewed `c594169716a5f345061c6defda0f400c3b8e60ae`
through `9b12ffe29ca966b70f12aa2004235d5bc5639161` (six single-parent
commits and no merge commits). The stable comparison target remains
`i2p-2.14.1` at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`; this window is
future and experimental context only. No Java tree is vendored, built or
executed, and no merge or cherry-pick was performed.

| Java master commit | Local disposition |
|---|---|
| `2d7e8653409a8196c95a7346cc30b7d17c9bdcd7` | Already equivalent: native `TunnelEndpoint` fragment reassembly owns messages through `shared_ptr` and a periodic cleanup sweep rather than Java's pooled-buffer manual release/per-message timer, so there is no double-free or throw path to port. |
| `3139cf963772037d697c85e17b30d4cf0a10ddce` | Web/eepsite-only Jetty SSL configuration is incompatible with the native no-web-console policy. The TLS protocol-exclusion portion is already equivalent: native reseed, address-book subscription, I2PControl, server-tunnel and local client TLS contexts set a TLS 1.2 floor and exclude legacy protocols. |
| `9e0c78aa8c6f2bb9b45a9524cc9a98cb7168448f` | Adaptation needed but not yet implemented (tracked as `PROP-2071`): Java's SSU2 firewall keepalive pings all IPv4 peers in slices when symmetric NATted, while native `SSU2Server` lacks the general firewall-keepalive loop. A later proposal must define status/family mapping, published-port checks, bounded slicing and a ping path that does not extend idle termination. |
| `3ee22ea2fc57cea1a16572dd0c9f1e3d05a21780` | Already equivalent / not applicable: native's only pre-generated key supplier is `X25519KeysPairSupplier`, which uses `std::jthread`/stop tokens and joins before clearing; the Java ML-KEM/ElGamal lazy key factories, `ECIESAEADEngine` and `RatchetSKM` do not exist natively. A future regression may pin immediate start/stop. |
| `7aa1d6a4a03d0b6b01c4ba49eb00d9eb9abd846c` | Already equivalent / not applicable: native graceful-shutdown draining is state on the daemon and has no dedicated shutdown-detector thread to interrupt. |
| `9b12ffe29ca966b70f12aa2004235d5bc5639161` | Adapted statically: Java now answers non-self cached RouterInfo lookups only when the router is floodfill (`answerAllQueries`), while own RouterInfo and LeaseSet replies remain unchanged. Native `ShouldAnswerCachedRouterInfo` now gates non-self cached RouterInfos on floodfill role plus the expiry delay; own RouterInfo, LeaseSet reply semantics and closest-router fall-through remain unchanged. `test-netdb-store-lookup-hardening` pins self/non-floodfill/floodfill/age/equality/future-timestamp boundaries. This is future-master hardening, not a 2.14.1 gap. |

Status: read-only review and dispositions only; no source change is claimed
by this upstream-sync entry and no dynamic validation exists.

## Continuation `faa9106..a45a0000` (2026-12-25, static)

The read-only upstream comparison advanced the `openssl` tip from
`faa91061690f7f404bc018d1d5c02379f6a3b83f` to
`a45a00000d22be160018bb94393f0770a806f09c`. The window contains two
source commits after the previously reviewed tip. No merge, cherry-pick,
workflow dispatch or dynamic upstream comparison was performed.

| Upstream commit | Local disposition |
|---|---|
| `7ef6f67ffb86f547ca2554a9a7c22c7bdc99c1ae` | Adopted statically: a pending inbound NEXT_KEY cannot be replaced within 30 monotonic seconds from its receive timestamp (missing, zero, same-second or backward timestamps reject). After 30 seconds a fully validated older pending tagset may be replaced with validate-before-mutate publication, preserving the 128-consumed-tag floor, single pending pointer, first-tag promotion and reverse-key rules. Promotion, reset and termination clear the timestamp. New deterministic ratchet timestamps tests cover equality, stale replacement and clearing. |
| `a45a00000d22be160018bb94393f0770a806f09c` | Adopted statically: `ShouldAnswerCachedRouterInfo` now also takes the requested router's floodfill capability. Own RouterInfo always answers; a non-floodfill router answers a fresh cached floodfill RouterInfo; a floodfill answers a fresh cached RouterInfo for either capability. Existing hidden/unreachable filtering and expiry-delay freshness remain enforced. Boundary tests cover all role combinations. |

Status: Implemented / static; Pending CI compilation and Pending CI tests.
No upstream source tree is vendored, no release metadata changes and no
local package, build, test or dynamic upstream comparison is claimed.

## Java master reference review (`9b12ffe..92abed93`, 2026-12-25, static)

A read-only follow-up compared Java `master` from
`9b12ffe29ca966b70f12aa2004235d5bc5639161` to
`92abed93060181d2ad0de91ee9364c859c119985` (four single-parent commits).
The stable comparison target remains Java `i2p-2.14.1`; this window is
future/experimental context only. No Java tree is vendored, built or
executed, and no merge or cherry-pick was performed.

| Java master commit | Local disposition |
|---|---|
| `fc56ea579083792dbc591b97acf090d1fa7cb239` | Already equivalent: native streaming pong-with-data handling already keeps exception handling and bounded send semantics; no port required. |
| `506520df9fc4a86cdfe8712715d2942dbd2d1aec` | Already equivalent: native SAM datagram hostname/b32 sends resolve through the bounded asynchronous lookup and fail closed on errors; no port required. |
| `76f23415a0cb1eb19cf1be061d83578fec2c0607` | Not applicable: native does not maintain Java's optional `blocklist.txt` missing-file startup log contract; operator blocklist state is reported through its own documented paths. |
| `92abed93060181d2ad0de91ee9364c859c119985` | Adapted statically (also matching upstream `a45a0000`): non-floodfill routers may answer a fresh cached floodfill RouterInfo lookup, while own RouterInfo, hidden/unreachable filtering and expiry-delay freshness remain. This refines the earlier `9b12ffe` floodfill-only disposition recorded above. |

Status: Implemented / static dispositions and the `92abed93` adaptation;
Pending CI compilation and Pending CI tests. No release or dynamic
validation is claimed.

## December 30 upstream pin and example review (static)

Read-only GitHub API inspection on 2026-12-30 confirmed the upstream tips:
`i2pd_docs_en` `master` at
`3b734b1cc364ff6972fa37fa28c109ce773e81dd` (2026-11-21) and
`i2pd-tools` `master` at
`75ced5002170d0224d619ed3c2930e149f991fa2` (2026-12-30). The
documentation comparison pin in `contrib/upstream/sync.sh` and
`docs/upstream-sync.md` now tracks the verified documentation tip; the
tools pin remains on the imported `ca7ece8d` snapshot until `tools/`,
`docs/tools/provenance.md`, `tools/README.md` and the import manifest are
refreshed together.

Local copied tunnel guides were synchronized with upstream fixes
`a7448684345d` and `0f5a0a9e7b86`: `signaturetype` spelling, comments on
their own lines because everything after `=` is part of the value, I2P
base64 PSK examples using `-` and `~`, a corrected HTTP proxy example and
trailing-space cleanup. `docs/tutorials/retroshare.md` received the same
own-line comment rule. The router `openssl` branch advanced by one commit
from `27b219d8572f67720a93ba56717786ff85773ae9` to
`2b9d7aec32d0db5d69321db43e1a155d03f56479` (`limit number of saved packets
for incoming stream without SYN`, 2026-12-30 UTC). The local tree already
adapts this bound through `MAX_SAVED_PACKETS_PER_STREAM = 64`,
`StreamingDestination::SaveIncomingPacket` and
`tests/test-streaming-destination-packets.cpp`; no runtime evidence is
claimed. No upstream tree was vendored, built or executed; all documentation
edits remain static and pending normal documentation checks.

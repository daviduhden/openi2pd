<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: upstream sync.

Documents project documentation.

-->

# Upstream provenance and synchronization


## openssl continuation through 988ef86e (2026-11-14)

The last audited router-source commit is the final `4f357490` section below,
not the older `2b92f2d4` section near the document's beginning. The official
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
manual compilation and CTest remain pending. `announce_peer` `port`/
`implied_port` still needs a verified Java reference before any wire change.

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
| Documentation | https://github.com/PurpleI2P/i2pd_docs_en | default (`master`) | `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e` | `docs/` (upstream files; fork reports coexist) |
| Tools | https://github.com/PurpleI2P/i2pd-tools | default (`master`) | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | `tools/` |
| Router source | https://github.com/PurpleI2P/i2pd | `openssl` | reviewed through `5bcf6101a456dc991e44d3d79cb69994c7bae484` | existing main tree; selective adaptation, no bulk import |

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

Do not enumerate the window with `git log --since/--until` alone: it filters
on the committer timestamp in the local timezone and reproduces the off-by-one
grouping. Use `%H %aI %cI %s`, convert both timestamps with `date -u`, and
account for merge commits separately. The table retains eight earlier
18 October rows for context; **15 commits** fall in this first table (21 in the
19–20 October UTC window once the continuation section is included).

| Upstream commit | UTC date | Subject | Local result |
|---|---|---|---|
| `18340106ec7623544e0811192c2acd8439d5d626` | 2026-10-18T01:19:38Z | Use `stringstream::view` and check `getline` EOF | Already present through local `9c54986d` in the request-side HTTP tunnel paths. |
| `475f40f8d925afc7519ffdfa59144a62b2a39017` | 2026-10-18T01:55:50Z | Use `view` in the server tunnel and count headers for the connection | Already present through local `9c54986d`; the fork keeps the member header counter and 8192-byte limit. |
| `7dfc05c098cc62a4e3144d2bb54cf985c14c2c68` | 2026-10-18T13:38:10Z | Do not save a piece of a removed torrent | Adapted: weak capture plus authoritative session-membership checks. The 2026-10-21 local follow-up adds irreversible instance tombstones, serialized cleanup and a hash reservation before re-add; regressions are prepared, pending manual CI. |
| `77ebf7516ea44cfe0960831c9161d20983f64130` | 2026-10-18T14:40:57Z | Do not save piece blocks for a stopped torrent | Applied through `Torrent::CanAcceptPieceBlock`, preserving the fork's exact offset/length checks; the piece-level mutex remains in `Piece::BlockReceived`. |
| `9c3a742dc0ae8e5aa4c104683f604185fa3639cb` | 2026-10-18T14:46:15Z | Allow connections from the Debian 12 i2pd package | Applied: the general peer floor is 0.9.57; `NETDB_MIN_HIGHBANDWIDTH_VERSION` remains 0.9.62. The policy is test-pinned; its rationale is recorded in this sync record. |
| `942d6907d2b2cfa73dceaf117457329d251f4191` | 2026-10-18T14:49:01Z | Display the torrents table after the first added torrent | Not applicable: upstream changes `contrib/torrents/web/main.js`; this fork deliberately removed the browser console. The native TUI already keeps the table visible and refreshes after commands. |
| `e3856a38fa0fe310726a39faa9df16f035c1bf69` | 2026-10-18T15:01:02Z | Use `stringstream::view` in the server response and IRC paths | Applied the response/IRC lifetime conversions; the incomplete-header compaction is covered by the `475f40f8` row. The 2026-10-21 local follow-up extracts the production HTTP header parser and prepares `test-i2ptunnel-http` plus fuzz coverage; socket/IRC validation remains pending. |
| `ec19bfb55d9fb8f4c9f35f3637c8b3c1ca33152c` | 2026-10-18T21:49:36Z | Upstream 3.0.0 release metadata | Not imported as-is. At that review the fork remained 2.61.0/0.9.70 and owns its Debian/RPM/changelog history; changing the advertised version was a separate release-identity decision. The product version is now 4.0.0 while the I2P protocol version remains 0.9.70. |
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
| `35e25db2008a45c3beb6fba139976571999e17e3` | 2026-10-20T01:26:38Z | Use proper HTTP status codes for proxy errors | Applicable, implemented by static analysis. Proxy-generated 400/500/502/504 pages now use typed status codes; the fork's 1 MiB header-limit paths use 431 and `HTTPCodeToStatus(431)` was added. `HostNotFound` is 502, upstream failures 502, missing I2 stream 504. `GenericProxyInfo` keeps the default 500 as upstream does. Existing nil-socket and bounded-buffer guards were preserved. |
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
merge or cherry-pick was used. `docs/files-changed.md` records the affected
local files; `TODO.md` tracks the remaining NetDb, I2PTunnel, torrent,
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
| Current Java interoperability | `docs/INTEROPERABILITY.md` (the legacy `interop-matrix.md` was removed as a duplicate) |

## Reproducible comparison

```sh
# Confirm whether the pinned upstream branch has moved (no tracked writes).
git ls-remote https://github.com/PurpleI2P/i2pd_docs_en HEAD refs/heads/master

# Router source: fetch into a read-only tracking ref without touching the
# worktree, then verify the pin used by this document.
git fetch --no-tags https://github.com/PurpleI2P/i2pd.git \
  openssl:refs/remotes/upstream/openssl
git rev-parse upstream/openssl

# Documentation only: coverage checks plus read-only diffs.
contrib/upstream/sync.sh --docs

# Tools only
contrib/upstream/sync.sh --tools

# Both
contrib/upstream/sync.sh --all
```

The script:

1. Clones the exact pinned commits into a temporary directory.
2. Checks that every file in the upstream `docs/` tree is represented in
   `docs-files.txt`; reports any new upstream file as `UNTRACKED UPSTREAM`.
3. Rejects a pin that contains `.html`/`.htm` files until they are converted
   manually to Markdown.
4. Resolves the two renamed BitTorrent paths through
   `contrib/upstream/docs-path-map.txt` and verifies every local target exists.
5. Prints a unified diff for every file listed in `docs-files.txt`,
   `docs-extra-files.txt` and `tools-files.txt`.
6. Removes the temporary directory on exit.
7. **Never writes to the repository.** It exits non-zero for an unclassified
   upstream file, an HTML source or a missing local target; normal content
   differences are printed for manual review and do not fail the run.

Review each diff manually. Upstream changes that conflict with fork-specific
requirements must be rejected or adapted. In particular, never reintroduce:

- GNU make files or submodule instructions;
- the HTTP administrative console, `[http]` options or browser torrent UI;
- C++17/C++20-only build paths;
- hidden downloads during configure/build;
- external `i2pd` copies instead of the in-tree libraries.

### Link and content check

The documentation is Markdown; `docs/mkdocs.yml` is an optional publication
configuration. Before accepting a sync, check relative links, images and local
heading/anchor fragments with the offline checker, and review code examples
against the local tree and the real source (MkDocs itself is not required):

```sh
perl tools/scripts/check-doc-links.pl docs
perl tools/scripts/validate-branding.pl
git diff --check -- docs contrib/upstream
```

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
- TUI keys and views must match `tui/main.cpp` (`TAB_NAMES`, `TAB_KEYS`,
  `HandleKey`): eleven views, `1`-`9`, `v` for Services and `0` for
  Connections, `t` transit confirmation, `l` local log threshold, `L` daemon
  log level, `n` NetDb directory and `/` filtering.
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

1. Update the commit hashes in this document and in
   `contrib/upstream/sync.sh`, then regenerate `docs-files.txt` from the pinned
   upstream tree. Do not add fork-owned pages to that manifest.
2. Add a row to `docs-path-map.txt` when an upstream path is renamed locally;
   remove stale rows. Run `contrib/upstream/sync.sh --docs` and require
   `Coverage OK`.
3. Re-apply C++23, CMake target, TUI, Android, BitTorrent, Perl and security
   changes. Keep the fork-specific pages listed above authoritative.
4. Remove duplicate upstream/locally adapted pages instead of retaining two
   sources of truth; update the MkDocs nav and every index link.
5. Run the relative-link/image check, branding validation and
   `git diff --check`. Review anchors after any heading rename.
6. Update `docs/files-changed.md`, `docs/attribution-audit.md`,
   `docs/android-modernization.md` (if Android changed), `ROADMAP.md`,
   `PROGRESS.md` and `TODO.md`.
7. Let manual CI perform configure/build/CTest and Markdown publication checks;
   automatic CI remains `workflow_dispatch` only. MkDocs is still optional and
   is not added to the daemon build or runtime.

## Post-high-water verification (2026-10-21)

A fresh read-only `git ls-remote` and clone check on 2026-10-21 confirmed that
`9725b8b227293a796c069ac270fa6b5b47cf9a13` was the `openssl` branch tip at
that time; the continuation section above supersedes this historical claim.
`git rev-list --all --not 9725b8b2 --count` was **0** at that time; fifteen
further commits now exist up to `5bcf6101` and are classified in the
continuation section above. The six commits in `de32c8c3..9725b8b2` remain the
first continuation table; no upstream file was copied wholesale and no
merge/cherry-pick was used.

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


## Continuation 9725b8b2..5bcf6101 (2026-10-21..24 UTC)

A fresh `git ls-remote https://github.com/PurpleI2P/i2pd refs/heads/openssl`
returns `5bcf6101a456dc991e44d3d79cb69994c7bae484`. `9725b8b2` is no longer
the tip: 15 commits are in the continuation. The range touches only seven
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
without DSA can return a null signature; openi2pd already fails closed there,
but `Signer::Sign` remains `void` and all-zero publication is still a tracked
future interface change rather than a validated fix.

The old "post-high-water verification (2026-10-21)" section below is retained
as history. Its tip claim is superseded by this continuation.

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

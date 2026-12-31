<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->

# Test native BitTorrent over I2P

Use a fresh build directory and the dependencies in the
[developer guide](../developer-guide/README.md). Run storage and
removal cases as an unprivileged user with disposable files. Use
synthetic data, distinct identities and a private I2P network for
peer tests. Keep production data and public routers out of the setup.

## Run focused native tests

From the repository root on a Unix development host, build the test
executables and select the torrent label and terminal protocol test.

```sh
cmake -S build -B out/torrent -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DWITH_TORRENTS=ON \
  -DI2PD_BUILD_TUI=ON -DBUILD_TESTING=ON
cmake --build out/torrent --parallel
ctest --test-dir out/torrent -L torrent --no-tests=error --output-on-failure
ctest --test-dir out/torrent -R '^test-tui-protocol$' --no-tests=error --output-on-failure
```

Check the actual list of tests and record skipped cases separately.
A capability skip leaves the corresponding isolation behavior untested.
To check builds without the engine, use another build directory with
`-DWITH_TORRENTS=OFF` and fuzzers disabled. The TUI must handle an
unavailable engine without trying to start a transfer.

## Choose a regression case

- `test-torrents-requests`: actual writer-observed CANCEL framing, Fast tuple
  retirement and choke semantics, exact Reject parsing, canceled responses,
  allocation rollback and atomic selection epochs. No live Java peer is used.
- `test-torrent-bencode`: valid v1 metadata; truncated/malformed bencode;
  oversized integer/length; excessive depth; bad piece/file counts; missing or
  empty root name; absolute, `..`, separator, control-character and colliding
  paths; bounded `.torrent` input checks (extension, regular file, symlink,
  empty/oversized file).
- `test-tui-protocol`: torrent commands including pause/resume, bounds,
  index/ID validation, request-line limits and field parsing.
- `test-torrents-comments`: request/reply codec, age timestamps, malformed
  entry isolation, newest-first bounded replies, rating/content dedupe,
  per-pseudonym spam limits, capacity eviction, hide/unhide and state
  round-trip; `test-tui-protocol` pins the comment command grammar.
- `test-torrents-security`: tracker-host validation, lexical root containment,
  anchored no-follow file operations, path traversal/symlink rejection and
  resume bounds; per-block request release returns a claim to the scheduler;
  `test-torrents-concurrency` covers piece/torrent publication.
- `test-torrents-verify-parity`: exact resume-bitfield length/padding rejection,
  final-name and mixed final/`.part` startup verification, explicit all-piece
  recheck, bounded pending-HAVE gating, tracker malformed-body rejection,
  exponential failure backoff, success interval reset and tracker-peer expiry.
- `test-torrents-priorities`: skip/normal/high boundary pieces, selected
  completion, selected `GetLeft` versus full `GetFullLeft`, file-complete
  promotion inputs and the selected-seeding status.
- `test-torrent-bencode` also pins UTF-8 metainfo path preservation through
  `generic_u8string()` so Windows ANSI conversion cannot hide a lossy path.
- `test-torrents-rpc`: loopback JSON-RPC `torrent-get` real-state fields and
  table formatting, `session-get` UTF-8 paths/limits/sentinel, strict
  unsupported `torrent-set` field rejection without partial mutation and
  `trackerAdd`/`ids` scope and error-order rules.
- `test-torrents-dht-interop`: secure compact nodes, token presence/expiry,
  XOR nearest selection, request/response caps, worst-case state filenames and
  bounded peer-value replies; `test-torrents-dht-persistence` covers delegated
  flat records and worker names.
- `test-torrents-creator` and `test-torrents-engine-interop`: multifile and
  zero-length entries, public tracker inheritance, private-without-tracker
  rejection, primary `announce` plus `announce-list` tier normalization and
  exact info-hash preservation.
- `test-torrents-dht-protocol` and `test-torrents-pex` exercise KRPC
  envelopes, token quotas, replay, expiry, peer hints and admission limits.
  The corresponding fuzz targets are `fuzz-torrents-krpc` and
  `fuzz-torrents-extensions`. See [testing](../testing.md).
- `test-torrent-payload-storage` exercises transfers across file
  boundaries, zero-length files and failed persistence. On Linux,
  inspect `test-torrent-storage-worker` and `test-torrent-storage-lifecycle`
  for access restrictions, staging limits and interrupted promotion.
  On OpenBSD, check the exact outcome of `test-torrent-storage-openbsd`
  before drawing conclusions about [worker reservations](storage-worker.md).

## Native TUI manual test

1. Configure a [torrent session](../user-guide/torrents.md) with
   `type = torrents`. Leave JSON-RPC disabled.
2. Open `i2pd-tui` and check Status, Peers, Tunnels, NetDb and Logs.
3. Check an empty list in Torrents. Add a magnet and a different
   local `.torrent`. Compare the displayed files, trackers and peers
   with the fixture and inspect the session and DHT counters.
4. Pause, resume and reannounce. Check the resulting state after refresh.
5. Remove one transfer and check that its payload remains. For the
   other, request deletion and check that only its files disappear
   after the explicit confirmation.
6. Resize the terminal with long Unicode names on screen. Check for
   broken characters and stale rows.
7. Stop the daemon while in Torrents. Check for a bounded error,
   then restart and reconnect.
8. Confirm the TUI never opens download files or peer sockets.

## Decentralized discovery differential cases

Manual Java/C++ comparison should feed the same recorded KRPC dictionaries to
both implementations and compare observable I2P-only decisions: get_peers
response size, node/value caps, token acceptance/expiry, seed/noseed filtering,
PEX added-hash handling, DHT hint port validation and tracker failure/backoff.
Negative cases must include zero destinations, oversized/truncated 54-byte
nodes, tokens replayed for another info_hash, unsolicited raw responses, wrong
reply ports, private torrents, stopped/removed torrents and injected clear-net
tracker/DHT URLs. No public DHT or clearnet fallback is permitted.

## Security checks

- Crafted `.torrent`: absolute path, `..`, `/`, `\`, NUL/control characters,
  duplicate paths, file/dir collisions, symlink in root/component, huge file
  count/piece count; verify rejection or containment.
- Delete-local-data with a symlink/crafted path: verify no outside deletion.
- RPC: non-loopback bind refused; no wildcard CORS; body limit; auth failure;
  unknown/malformed JSON; no remote admin by default.
- Confirm no clearnet DNS/TCP/UDP path in tracker/DHT/peer code.

## Compare Android storage behavior

Start with `TorrentControlTest`, `TorrentSafTransferTest`,
`TorrentSafPolicyTest` and `TorrentSafGrantsTest` for command parsing,
short transfers, document identity and shared grant accounting.
Check `TorrentMetadataJniTest` and `TorrentSafStorageTest` on a device.
Building the test APK alone gives no evidence about provider behavior.

Exercise interrupted imports, revoked permissions and same-size file
replacement with a disposable provider. Confirm that failed pieces stay
unavailable to peers until verified and that reconnecting does not
repeat an ambiguous write. Compare the observed storage status with
the [SAF recovery rules](saf-storage.md).

## Record exchange results

For each direction, record the router versions, initiating peer,
receiver, privacy mode and tracker policy. Compare the original info
hash and downloaded bytes, then interrupt the transfer and verify
resumption. Repeat with the roles reversed. Record metadata, payload,
comment and discovery outcomes separately. A native parser fixture
alone cannot demonstrate an exchange with Java I2PSnark.

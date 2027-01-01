<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: torrents rpc.

Documents project documentation.

-->

# Torrents JSON-RPC API (OpenI2Pd)

> **OpenI2Pd fork:** the former browser console and its static assets were
> removed. This page documents the optional, loopback-only,
> Transmission-compatible JSON-RPC surface. The native `i2pd-tui` Torrents view
> is the supported administration path. The RPC is not a web interface.

This document describes the JSON-RPC API implemented by
`libi2pd_client/TorrentsRPC.cpp` (`i2p::torrents::JSONRPCHandler`). It is
compatible in shape with the Transmission RPC, adapted to the torrents tunnel.

## 1. Endpoint

The RPC is attached to a **torrents tunnel**. When configured with a non-zero
`rpcport`, the server listens on `rpcaddress:rpcport` (default
`127.0.0.1:0`, i.e. disabled). Only loopback addresses are accepted.

Routes:

- `POST /<path>/rpc` and `POST /<path>/rpc/` — JSON-RPC calls (paths registered
  per tunnel; `<path>` is the configured `rpcpath`, empty by default).

Transport:

- HTTP/1.1, POST only. `GET`, `HEAD`, `OPTIONS` and other methods return
  `405 Method Not Allowed`.
- `Content-Type: application/json` (parameters such as `charset` may follow the
  media type). Form-encoded bodies and browser CORS preflight are not supported.
- Responses for JSON calls: `application/json; charset=UTF-8`, HTTP 200 on
  parse success (an application error is reported inside the JSON body, not via
  HTTP status). Invalid or oversized bodies are rejected with an HTTP error.
- If basic authentication is configured for a path, POST requests missing a
  valid `Authorization` header get HTTP `401 Unauthorized` with
  `WWW-Authenticate: Basic realm="i2pd torrents RPC"`.

## 2. Request / response envelope

Request (JSON object):

```json
{
  "method": "torrent-get",
  "arguments": { ... },
  "tag": 666
}
```

- `method` (string, required): one of the methods listed [in §5](#methods).
- `arguments` (object, required in practice): method-specific arguments. A missing/invalid
  body yields a `Parse error`.
- `tag` (int64, optional): echoed back unchanged in the response.

Response (JSON object):

```json
{
  "result": "success",
  "arguments": { ... },
  "tag": 666
}
```

- `result` is the string `"success"` on success, otherwise a human-readable error message.
- `arguments` is method-dependent (often an object or empty object).
- `tag` is present only if it was sent and non-zero.
- On parse failure: `{ "result": "Parse error", "arguments": {}, ... }`.

## 3. IDs and "all torrents"

- Torrent ids are integers (`int64`).
- For `torrent-stop`, `torrent-start`, `torrent-reannounce`: if `arguments.ids` is absent,
  the action applies to **all** torrents (server calls `StopAllTorrents()`, `StartAllTorrents()`,
  `ReannounceAllTorrents()` respectively). An empty array selects no torrents and is a no-op.
- For `torrent-remove`: if `ids` is absent, **all** torrents are removed; an empty array is a no-op.
- `ids` may be a single integer or an array of integers (`1..INT_MAX`, at most 1024 entries).
  Non-integer, out-of-range or oversized values return `"Invalid torrent ids"`.

## 4. Authentication (Basic Auth) {#auth}

Tunnel RPC paths can be configured with HTTP Basic Authentication. `AddTunnel` accepts
optional `auth`, `user`, and `pass` parameters; when `auth` is true, the server stores a
basic authorization string for that path.

- POST requests to an authenticated path must include the `Authorization: Basic <credentials>`
  header; otherwise the server responds with HTTP `401 Unauthorized` and
  `WWW-Authenticate: Basic realm="i2pd torrents RPC"`.
- `GetAuth(path)` returns `(required, authString)` so the session can check credentials.
- The listener remains loopback-only; do not expose the RPC port through a
  proxy or public interface.

## 5. Methods {#methods}

### 5.1 `torrent-add`

Add a torrent from a base64-encoded `.torrent` file or a magnet link.

Arguments:

- `metainfo` (string): base64-encoded torrent file content. Must have a length
  that is a multiple of 4 (standard base64) and is bounded. Exactly one of
  `metainfo` or `filename` must be present; supplying both or neither is an
  error.
- `filename` (string): a bounded `magnet:` URI. `AddMagnet` validates the
  info-hash and uses only I2P tracker/peer destinations; there is no clearnet
  fallback. Exactly one of `metainfo` or `filename` must be present.

Response `arguments`:

- `torrent-added` (object, on new torrent): `{ "id", "hashString", "name" }`
- `torrent-duplicate` (object, if already present): same fields.

Errors: `"invalid or corrupt torrent file"` if the torrent cannot be parsed / added.

### 5.2 `torrent-remove`

Arguments:

- `ids` (int or int[]): torrent ids to remove. If absent → remove **all**; an empty array is a no-op.
- `delete-local-data` (bool, default false): also delete local files.

Response `arguments`: empty object.

### 5.3 `torrent-get`

Retrieve torrent data.

Arguments:

- `fields` (array of strings, **required**): list of field names to include. `id` is
  always added by the server regardless of this list.
- `ids` (int or int[], optional): subset of torrents. If absent, **all**
  torrents are returned. A non-integer/array value (e.g. a string), an
  out-of-range ID, or more than the bounded ID count is rejected with
  `"Invalid torrent ids"`; an empty array returns only the table header in table format.
- `format` (string, optional): `"table"` to request tabular output
  (`torrents` is an array whose first element is the header array `["id", ...fields...]`
  and remaining elements are row arrays). Default format is an array of objects.

Response `arguments.torrents`: array of objects (default format) or array of arrays (table).

See [§6 Torrent fields](#torrent-fields).

### 5.4 `torrent-stop`

Arguments:

- `ids` (int or int[], optional): torrents to stop. If absent → stop **all** torrents; an empty array is a no-op.

Response `arguments`: empty object.

### 5.5 `torrent-start`

Arguments:

- `ids` (int or int[], optional): torrents to start. If absent → start **all** torrents; an empty array is a no-op.

Response `arguments`: empty object.

### 5.6 `torrent-set`

Limited implementation (Transmission-compatible names, but only `trackerAdd` and
`ids` are accepted).

Arguments (currently supported):

- `trackerAdd` (array of strings): tracker announce URLs to add as **common** trackers
  (they apply to all torrents; `AddTracker(announce, true)`). Non-I2P, malformed,
  port-bearing, credential-bearing or duplicate-invalid hosts are rejected with
  an error response; they are never contacted.
- `ids` (int or int[], optional): selection checked against the common-tracker
  scope. An empty array or an all-missing selection is a no-op; selecting every
  current torrent is accepted; a partial selection returns
  `"trackerAdd applies to all torrents"` without changing state.

Validation runs in a fixed order: `trackerAdd` syntax and I2P announce URL checks,
then `ids`, then unsupported keys. No branch mutates the tracker registry before
the complete request has been accepted. Every other key is rejected with a fixed
error message instead of being silently ignored: seeding ratio/idle limits, queues,
labels, per-torrent peer or transfer limits, relocation, per-torrent tracker edits,
sequential download and file selection/priority arrays are unsupported. File
priority changes remain on the native console/control path so the administrative
load gate, payload capacity checks and persisted state are preserved.

Response `arguments`: empty object.

### 5.7 `torrent-reannounce`

Arguments:

- `ids` (int or int[], optional): torrents to reannounce. If absent → reannounce **all** torrents; an empty array is a no-op.

Response `arguments`: empty object. Triggers an immediate tracker announce for the given torrents (or all torrents when `ids` is omitted).

### 5.8 `session-get`

Returns daemon/session metadata. No arguments required (the request must still carry an
`arguments` object, possibly `{}`). `ids`/`fields` are not used.

Response `arguments` is an object with the following keys. Unsupported
Transmission features stay at inert compatibility defaults with their enabling
flags off; the real-state fields report the active tunnel and engine values.

| Key | Type | Value / notes |
|---|---|---|
| `alt-speed-down` | int | 50 |
| `alt-speed-enabled` | bool | false |
| `alt-speed-time-begin` | int | 540 |
| `alt-speed-time-day` | int | 127 |
| `alt-speed-time-enabled` | bool | false |
| `alt-speed-time-end` | int | 1020 |
| `alt-speed-up` | int | 50 |
| `anti-brute-force-enabled` | bool | false |
| `anti-brute-force-threshold` | int | 100 |
| `blocklist-enabled` | bool | false |
| `blocklist-size` | int | 0 |
| `blocklist-url` | string | `""` |
| `cache-size-mb` | int | 4 |
| `config-dir` | string | i2pd data dir (`i2p::fs::GetUTF8DataDir()`) |
| `default-trackers` | string | `""` |
| `dht-enabled` | bool | `m_Tunnel->SupportsDHT()` |
| `download-dir` | string | UTF-8 path to the torrents directory of the tunnel |
| `download-dir-free-space` | int | `-1` when capacity is unknown |
| `download-queue-enabled` | bool | false (queues unsupported) |
| `download-queue-size` | int | 0 (queues unsupported) |
| `encryption` | string | `"required"` |
| `idle-seeding-limit` | int | 30 |
| `idle-seeding-limit-enabled` | bool | false |
| `incomplete-dir` | string | torrents directory |
| `incomplete-dir-enabled` | bool | false |
| `lpd-enabled` | bool | false |
| `peer-limit-global` | int | engine-wide connection bound (`MAX_TOTAL_PEERS`) |
| `peer-limit-per-torrent` | int | tunnel operator peer ceiling (`PeerCeiling()`) |
| `peer-port` | int | 6881 (`TORRENT_PORT`) |
| `peer-port-random-on-start` | bool | false |
| `pex-enabled` | bool | true |
| `port-forwarding-enabled` | bool | false |
| `queue-stalled-enabled` | bool | false |
| `queue-stalled-minutes` | int | 30 |
| `rename-partial-files` | bool | true |
| `rpc-version` | int | 17 |
| `rpc-version-minimum` | int | 14 |
| `rpc-version-semver` | string | `"5.3.0"` |
| `script-torrent-added-enabled` | bool | false |
| `script-torrent-added-filename` | string | `""` |
| `script-torrent-done-enabled` | bool | false |
| `script-torrent-done-filename` | string | `""` |
| `script-torrent-done-seeding-enabled` | bool | false |
| `script-torrent-done-seeding-filename` | string | `""` |
| `seed-queue-enabled` | bool | false (placeholder) |
| `seed-queue-size` | int | 10 (placeholder) |
| `seedRatioLimit` | int/float | 2 |
| `seedRatioLimited` | bool | false |
| `speed-limit-down` | int | 100 |
| `speed-limit-down-enabled` | bool | false |
| `speed-limit-up` | int | 100 |
| `speed-limit-up-enabled` | bool | false |
| `start-added-torrents` | bool | true |
| `tcp-enabled` | bool | true |
| `trash-original-torrent-files` | bool | false |
| `units` | object | see [Units](#units) |
| `utp-enabled` | bool | true |
| `version` | string | build version (`I2PD_VERSION`) |

### 5.9 `session-stats`

Aggregate session statistics. No arguments.

Response `arguments`:

| Key | Type | Notes |
|---|---|---|
| `torrentCount` | int | total torrents |
| `pausedTorrentCount` | int | stopped torrents |
| `activeTorrentCount` | int | `torrentCount - pausedTorrentCount` |
| `current-stats` | object | see below |
| `cumulative-stats` | object | same object instance/values (per implementation) |

Stats object:

| Key | Type |
|---|---|
| `downloadedBytes` | size (uint64) summed over torrents: `Torrent::GetDownloaded()` |
| `uploadedBytes` | size (uint64): `GetUploaded()` |
| `downloadSpeed` | size/s (uint64): summed `GetDownloadRate()` |
| `uploadSpeed` | size/s (uint64): summed `GetUploadRate()` |
| `sessionCount` | int (1) |
| `filesAdded` | int (0, TODO) |
| `secondsActive` | int (0, TODO) |

### 5.10 `dht-stats`

Arguments: none.

Response `arguments`:

| Key | Type | Notes |
|---|---|---|
| `supported` | bool | `m_Tunnel->SupportsDHT()` |
| `numNodes` | int | (only if supported) |
| `numBuckets` | int | |
| `numTorrents` | int | |
| `numHeardFrom` | int | |
| `numFailedPeers` | int | |

When DHT is not supported only `supported: false` is returned.

## 6. Torrent fields (torrent-get) {#torrent-fields}

Pass these names in `arguments.fields`. Each is added to the torrent object only if the
server returns a non-null value. `id` is always present. Unknown/invalid fields yield
`null` (skipped).

### Core / progress

| Field | Type | Description |
|---|---|---|
| `id` | int | (always added by server) |
| `name` | string | torrent name |
| `hashString` | string | hex info-hash (SHA-1) |
| `magnetLink` | string | generated magnet link (`magnet:?xt=urn:btih:<hex>&dn=...&tr=...`) |
| `status` | int | see enum below |
| `isFinished` | bool | `Torrent::IsComplete()` |
| `isPrivate` | bool | metainfo privacy marker (`Torrent::IsPrivate()`) |
| `dateCreated` | int | metainfo creation date when present; omitted in object format and `null` in table format otherwise |
| `sizeWhenDone` | size | selected wanted bytes (`GetSelectedWantedBytes()`) |
| `totalSize` | size | `GetLength()` |
| `leftUntilDone` | size | `GetLeft()` |
| `haveValid` | size | selected verified bytes (`GetSelectedVerifiedBytes()`) |
| `percentDone` | float (0..1) | selected verified bytes / selected wanted bytes, or 0 if none wanted |
| `metadataPercentComplete` | float | 1.0 if length>0 else 0.0 |
| `downloadedEver` | size | `GetDownloaded()` |
| `uploadedEver` | size | `GetUploaded()` |
| `uploadRatio` | float | uploaded/downloaded (1.0 if nothing downloaded) |
| `rateDownload` | size/s | download rate |
| `rateUpload` | size/s | upload rate |
| `eta` | int (seconds) | estimated seconds remaining, or -2 if not downloading |
| `error` | int | 3 if a local error (`GetError()!=0`) else 0 |
| `errorString` | string | Local error description from `GetErrorStr()` |
| `recheckProgress` | float (0..1) | current verification progress |
| `downloadDir` | string | The tunnel's configured torrents directory |
| `pieces` | string | Base64 bitfield of pieces this client holds |
| `piecesAvailable` | string | Base64 union of established peers' advertised bitfields, clamped to the local piece count |
| `comment` | string | Metainfo `comment`, or empty when absent or invalid display text |
| `creator` | string | Metainfo `created by`, or empty when absent or invalid display text |
| `webseedsSendingToUs` | int | 0 (i2p has no web seeds) |

Status enum (`TorrentStatus`):

| Value | Name |
|---|---|
| 0 | STOPPED |
| 1 | QUEUED TO VERIFY |
| 2 | VERIFYING |
| 3 | QUEUED TO DOWNLOAD |
| 4 | DOWNLOADING |
| 5 | QUEUED TO SEED |
| 6 | SEEDING |

### Peers

| Field | Type | Description |
|---|---|---|
| `peers` | array of objects | see [Peer object](#peer-object) |
| `peersConnected` | int | `GetConnections().size()` |
| `peersGettingFromUs` | int | `GetNumUploadingToPeers()` |
| `peersSendingToUs` | int | `GetNumDownloadingFromPeers()` |
| `peersFrom` | object | live connection counts by known origin: `fromTracker`, `fromIncoming`, `fromPex`, `fromDht`; `fromLpd` and `fromManual` stay zero |

#### §6.1 Peer object (from `GetPeers`) {#peer-object}

| Key | Type | Notes |
|---|---|---|
| `address` | string | first 4 chars of the remote ident hash (base64) |
| `port` | int | 6881 (`TORRENT_PORT`) |
| `identHash` | string | full remote destination ident hash (base64) |
| `clientName` | string | remote torrent client name, or recognized name from peer id |
| `isDownloadingFrom` | bool | server passes `it->IsDownloading()` |
| `isUploadingTo` | bool | `IsUploading()` |
| `rateToClient` | size/s | rate peer→us |
| `rateToPeer` | size/s | rate us→peer |
| `isIncoming` | bool | whether the underlying stream is incoming |
| `clientIsChoked` | bool | `IsChoked()` (we choked the remote) |
| `peerIsChoked` | bool | `IsRemoteChoked()` |
| `clientIsInterested` | bool | `IsInterested()` |
| `peerIsInterested` | bool | `IsRemoteInterested()` |
| `flagStr` | string | a Transmission-style flag string built from various states (D/d/K, U/u/?, I/X/H) |
| `progress` | float (0..1) | ratio of pieces the remote has |

Only established connections are included.

### Pieces

| Field | Type | Description |
|---|---|---|
| `pieces` | string | base64-encoded bitfield (`CreateBitfield()`). Size = number of pieces / 8 bytes (rounded). |
| `pieceCount` | int | `GetNumPieces()` |
| `pieceSize` | size | `GetPieceLength()` |
| `wanted` | array of int | per non-padding file `1` when its priority is positive, otherwise `0`; one entry when the torrent has no files |
| `priorities` | array of int | per non-padding file priority `0`, `1` or `2`; one entry when the torrent has no files |

### Files

| Field | Type | Description |
|---|---|---|
| `files` | array of objects | see [File object](#file-object); one entry per non-padding file |
| `fileStats` | array of objects | see [File stats object](#file-stats-object); aligns one-to-one with `files` |

#### §6.2 File object {#file-object}

| Key | Type | Notes |
|---|---|---|
| `name` | string | path derived lexically from the validated metainfo layout (generic `/` separators; no filesystem probe) |
| `length` | size | file size |
| `bytesCompleted` | size | bytes completed (from `GetFilesCompleted()`) |

#### §6.3 File stats object {#file-stats-object}

| Key | Type |
|---|---|
| `bytesCompleted` | size |
| `priority` | int (`-1` skip, `0` normal, `1` high) |
| `wanted` | bool (`priority > 0` in the engine selection) |

### Trackers

| Field | Type | Description |
|---|---|---|
| `trackers` | array of objects | see [Tracker entry](#tracker-entry) (global trackers known to the tunnel where this torrent is registered) |
| `trackerStats` | array of objects | see [Tracker stats entry](#tracker-stats-entry) |

#### §6.4 Tracker entry (quick) {#tracker-entry}

| Key | Type | Notes |
|---|---|---|
| `id` | int | tracker index |
| `announce` | string | announce URL |
| `tier` | int | zero-based announce-list tier index, or -1 for a primary announce outside the tier list (tiers are metainfo membership metadata) |

Trackers are included by the engine's membership rule: the torrent must reference the tracker slot (or a private swarm's secondary tiers are excluded) and the announce URL must be non-empty; paused torrents still list their explicit membership.

#### §6.5 Tracker stats entry {#tracker-stats-entry}

| Key | Type | Notes |
|---|---|---|
| `id` | int | tracker index |
| `announce` | string | announce URL |
| `host` | string | parsed host of the announce URL |
| `announceState` | int | 0 when stopped/unavailable or 1 waiting for a future schedule; queued/active are not invented |
| `hasAnnounced` | bool | true after a real announce timestamp is recorded |
| `isBackup` | bool | false |
| `downloadCount` | int | -1 |
| `tier` | int | zero-based announce-list tier index, or -1 outside the tier list |
| `seederCount` | int | `GetNumSeeders(trackerID)` |
| `leecherCount` | int | `GetNumLeechers(trackerID)`; may be -1/sentinel-ish upstream value |
| `lastAnnouncePeerCount` | int | `GetNumPeers(trackerID)` |
| `lastAnnounceResult` | string | `GetTrackerError()` when failed, `""` before the first response, otherwise `"Success"` |
| `lastAnnounceSucceeded` | bool | true only after a real success with no current error |
| `nextAnnounceTime` | int (unix seconds) | future scheduled announce time rounded down, or 0 when overdue/unscheduled |
| `lastAnnounceTime` | int (unix seconds) | `GetLastTrackerUpdateTime()`, 0 until the first real announce |

The engine does not store scrape results or per-announce start/timeout state,
so `scrapeState`, `hasScraped`, `lastScrape*`, `nextScrapeTime`,
`lastAnnounceStartTime` and `lastAnnounceTimedOut` are omitted rather than
fabricated. `torrent-set` accepts only `ids` and `trackerAdd`; unsupported
fields are rejected atomically with fixed category messages.

## 7. Units (`session-get` → `units`) {#units}

```json
{
  "memory-bytes": 1024,
  "memory-units": ["KiB","MiB","GiB","TiB"],
  "size-bytes":   1000,
  "size-units":   ["kB","MB","GB","TB"],
  "speed-bytes":  1000,
  "speed-units":  ["kB/s","MB/s","GB/s","TB/s"]
}
```

Use 1000 as the base for sizes and speeds, 1024 for memory.

## 8. Errors and edge cases

- Unknown `method` → `result: "Method not found"`, HTTP 200.
- Invalid JSON → `result: "Parse error"`.
- Missing/wrong `Authorization` on an authenticated path → HTTP `401 Unauthorized`.
- `torrent-add` failures → `result: "invalid or corrupt torrent file"`, HTTP 200.
- `torrent-remove` with no ids removes **all** torrents.
- `torrent-get` with a non-array/non-integer, out-of-range or oversized `ids` value is rejected with `"Invalid torrent ids"` (the same bounded ID parser is used by the other torrent verbs).
- `torrent-stop`/`torrent-start`/`torrent-reannounce` with no `ids` act on **all** torrents.
- `torrent-set` only accepts `trackerAdd` and `ids`; every other key is rejected
  with a fixed error and no state mutation. Unsupported telemetry in `torrent-get`
  (`isStalled`, `labels`, `queuePosition`, `seedRatioMode`, `seedRatioLimit`) is
  omitted in object format and `null` in table format.
- Field names are case-sensitive. Duplicate field keys in the server map: `errorString`
  appears twice; `std::map` keeps the first insertion, so the value is `GetErrorStr()` in practice.
  Rely on `errorString` only as a best-effort message.
- Tracker *list* (`trackers`) is the same for every torrent of a tunnel (global trackers).

## 9. Fork differences from the upstream web RPC

- The browser UI, static HTML/CSS/JavaScript assets and `GET /web/...` route
  are removed. Do not configure a `web` tunnel option; it is not read.
- No wildcard CORS headers and no `OPTIONS` preflight. A browser cannot use
  this endpoint as a cross-origin administration API.
- The listener is loopback-only and the body/metadata sizes are bounded.
- `i2pd-tui` uses the local `I2PDTUI/1` socket, not this HTTP endpoint.
- The same validated engine operations are used by both surfaces.

## 10. Example

```bash
curl -s -X POST http://127.0.0.1:PORT/PATH/rpc \
  -H 'Content-Type: application/json' \
  -d '{"method":"torrent-get","arguments":{"fields":["id","name","status","percentDone","rateDownload","rateUpload"]},"tag":1}'

curl -s -X POST http://127.0.0.1:PORT/PATH/rpc \
  -H 'Content-Type: application/json' \
  -d '{"method":"torrent-add","arguments":{"filename":"magnet:?xt=urn:btih:..."},"tag":2}'

curl -s -X POST http://127.0.0.1:PORT/PATH/rpc \
  -H 'Content-Type: application/json' \
  -d '{"method":"session-stats","arguments":{},"tag":3}'

# With basic auth (when the tunnel RPC path is configured with auth):
curl -s -X POST http://127.0.0.1:PORT/PATH/rpc \
  -H 'Content-Type: application/json' \
  -H 'Authorization: Basic dXNlcjpwYXNz' \
  -d '{"method":"torrent-get","arguments":{"fields":["id","name","status"]},"tag":4}'
```

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: ipc.

Documents project documentation.

-->

# Torrent control IPC

Status: **source implementation complete; dynamic validation pending.** The
protocol is local, versioned and independent of HTTP/JSON-RPC. This document is the contract for the daemon
`TuiServer` and the `i2pd-tui` client; exact parser/code details are in
`libi2pd/TuiProtocol.h` and `daemon/TuiServer.cpp`.

## Transport and authorization

- UNIX-domain stream socket in the router data directory.
- Socket permissions `0600`, socket path identity checked on shutdown.
- Linux `SO_PEERCRED` / BSD `getpeereid`; peer must have the daemon's effective
  UID.
- Bounded receive/send timeouts; one request at a time per connection.
- Requests are line framed; response payload lengths are explicit and bounded.
- No TCP listener, no browser origin, no wildcard CORS, no remote admin by
  default.

## Framing

```
I2PDTUI/1 <COMMAND> [args]\n
I2PDTUI/1 OK <payload-length>\n<payload>
I2PDTUI/1 ERR <code> <message-length>\n<message>
```

Payload fields are `key=escaped-value\n`; escaping covers backslash, newline
and carriage return. Numeric fields are parsed with `from_chars` and bounded.
Lists have per-request limits. The protocol does not carry file descriptors,
raw pointers or piece payloads. The native control envelope is version 1; the
separate privileged IPC registry is at version 8 (see
[IPC protocol](../security/ipc-protocol.md)); version 6 added direct
network workers, version 7 Unix fixed-router-file reads and version 8
data-storage Sybil report listing plus the 96-byte private-input selector
ceiling. The storage workers accept an advisory `Cancel` that is never a
rollback.

## Torrent commands

```
TORRENT-TUNNELS
TORRENTS <tunnel-index> [limit]
TORRENT-DETAIL <tunnel-index> <torrent-id> [comment-offset] [comment-limit]
TORRENT-START <tunnel-index> <torrent-id>
TORRENT-STOP <tunnel-index> <torrent-id>
TORRENT-PAUSE <tunnel-index> <torrent-id>
TORRENT-RESUME <tunnel-index> <torrent-id>
TORRENT-REANNOUNCE <tunnel-index> <torrent-id>
TORRENT-RECHECK <tunnel-index> <torrent-id>
TORRENT-META-COMMENT <tunnel-index> <torrent-id> <text>
TORRENT-META-CREATED-BY <tunnel-index> <torrent-id> <text>
TORRENT-TRACKER-ADD <tunnel-index> <torrent-id> <url>
TORRENT-TRACKER-REMOVE <tunnel-index> <torrent-id> <url>
TORRENT-TRACKER-EDIT <tunnel-index> <torrent-id> <revision> <slot> <tier> <action> [url]
TORRENT-CREATE <tunnel-index> <name>
TORRENT-CREATE-V1 <tunnel-index> <pieceBytes> public|private <trackerCount> <tier:URL...> <source>
TORRENT-CREATE-V2 <tunnel-index> <pieceBytes> public|private <trackerCount> <tier:URL...> <commentHex|-> <createdByHex|-> <source>
TORRENT-CREATE-V3 <tunnel-index> <pieceBytes> public|private <trackerCount> <tier:URL...> <commentHex|-> <createdByHex|-> <webSeedCount> <webSeedURL...> <source>
TORRENT-CREATE-CANCEL <tunnel-index>
TORRENT-FILE-PRIORITY <tunnel-index> <torrent-id> <file-index> <0|1|2>
TORRENT-COMMENTS <tunnel-index> <torrent-id> ON|OFF
TORRENT-COMMENT-ADD <tunnel-index> <torrent-id> <rating> <text>
TORRENT-COMMENT-HIDE <tunnel-index> <torrent-id> <comment-id>
TORRENT-COMMENT-UNHIDE <tunnel-index> <torrent-id> <comment-id>
TORRENT-REMOVE <tunnel-index> <torrent-id> [if-revision <list-revision>] [files]
TORRENT-REMOVE-ALL <tunnel-index> [if-revision <list-revision>] [files]
TORRENT-START-ALL <tunnel-index>
TORRENT-STOP-ALL <tunnel-index>
TORRENT-REANNOUNCE-ALL <tunnel-index>
TORRENT-ADD-MAGNET <tunnel-index> <magnet>
TORRENT-MAGNET <tunnel-index> <id> <tracker-revision> <slot> [slot ...]
TORRENT-ADD-FILE <tunnel-index> <path>
TORRENT-SESSION <tunnel-index>
TORRENT-PAGE <tunnel-index> <id-or-zero> <list|files|peers|trackers|web> <offset> <limit> <revision>
TORRENT-PAGE <tunnel-index> 0 list <offset> <limit> <revision> <cursor> <order> <asc|desc> [filter]
TORRENT-FILE-SET <tunnel-index> <torrent-id> <revision> <absolute-index> <priority>
TORRENT-FILES-SET <tunnel-index> <torrent-id> <revision> files <index:priority> [index:priority ...]
TORRENT-FILES-SET <tunnel-index> <torrent-id> <revision> folder <index:priority>
TORRENT-BATCH <tunnel-index> <list-revision> <start|stop> <id> [<id> ...]
TORRENT-POLICY <tunnel-index> <torrent-id> <policy-revision> <action>
TORRENT-INBOX <tunnel-index> <revision> <on|off>
TORRENT-INBOX <tunnel-index> <revision> <approve|drop> <zero-based-index>
TORRENT-CATALOG <tunnel-index> <revision> add <endpoint>
TORRENT-CATALOG <tunnel-index> <revision> put <id> <scope> <label> <endpoint>
TORRENT-CATALOG <tunnel-index> <revision> remove <zero-based-index>
TORRENT-CATALOG <tunnel-index> <revision> reset
TORRENT-IDLE <tunnel-index> <idle-revision> <on|off>
TORRENT-FETCH <tunnel-index> <job> <http://host.i2p/path>
TORRENT-FETCH-CONFIRM <tunnel-index> <job>
TORRENT-FETCH-CANCEL <tunnel-index> <job>
TORRENT-LIMITS <tunnel-index> <downloadKiB> <uploadKiB> <uploadSlots>
TORRENT-LIMITS-SET <tunnel-index> <limits-revision> <downloadKiB> <uploadKiB> <uploadSlots> [peerCeiling]
TORRENT-LIMITS-SAVE <tunnel-index> <limits-revision> <downloadKiB> <uploadKiB> <uploadSlots> [peerCeiling]
TORRENT-STARTUP <tunnel-index> <startup-revision> <pause|minutes|history-on|history-off>
TORRENT-DHT <tunnel-index>
```

`TORRENT-SESSION` includes `session.downloadKiB`, `session.uploadKiB`,
`session.uploadSlots` and `session.activeUploadSlots`. The latter counts
active grants at the last scheduling pass. `TORRENT-LIMITS` replaces
both rates and the grant cap together for this session. Use unsigned
decimal rates of 0 to 1048576 KiB/s (0 means unlimited) and 1 to 200
slots. Use `TORRENT-LIMITS-SAVE` with `session.limitsRevision` to keep
the adjustment across restarts. A finite configured rate caps even
an unlimited request. An explicit `uploadslots` caps the grant count.
The default of 20 slots alone imposes no extra cap. The TUI uses **L**
on the torrent tab. Android uses **Session limits**.

`TORRENT-LIMITS-SET` performs a temporary adjustment using the same
revision check as the saved form. Both accept a final per-torrent
peer ceiling from 1 through 40. Omission retains the current ceiling.
`session.peerCeiling` is the policy value. The range
`session.minEffective` through `session.maxEffective` spans all
retained torrents, including paused ones. Both are zero when empty.
`detail.effectivePeers` is the individual admission limit. Existing
connections may exceed a reduced limit while they drain.

`session.metadataUploaded` and `session.metadataRejected` sum BEP 9
bytes sent and rejection replies over the same retained torrents.
Removing a torrent removes its contribution. The corresponding
`detail.metadataUploaded` and `detail.metadataRejected` describe one
torrent. These counters exclude regular payload traffic.

Read `session.limitsPending` and `session.limitsError` after submission.
The old values remain in effect until the write succeeds. A completed
write attempt changes the revision, including on failure. The fields
`session.limitsConfigured` and `session.limitsPersisted` identify the
origin. Both are zero for a temporary adjustment. A set
`session.limitsClamped` indicates a reduction by configuration. Saving
persists the effective values. An unreadable record restores the
configuration and sets the error flag.

Use `session.startupRevision` with `TORRENT-STARTUP`. The separate
`history-on` and `history-off` actions change `session.historyDefault`
for future registrations of full metadata until restart. This permits
local upload totals and hours of admission, activity and completion.
Existing transfers retain individual consent until explicitly revoked.
Use L and `start history-on` or `start history-off` in the TUI, or the
startup dialog on Android. For startup scheduling, supply `pause`
or a delay of 0 through 1440 minutes measured from session startup.
The policy holds recovered transfers that were previously running.
An explicit pause survives release of the hold. Monitor
`session.startup`, `session.startupRemaining` (seconds),
`session.startupPending` and `session.startupError`. An absent record
keeps immediate recovery. An unreadable policy holds recovered jobs.

See the
[payload admission rules](snark-compatibility.md#session-transfer-limits).

### Review a removal

Use the list's `page.revision` for `if-revision`, a decimal value from
1 through 9223372036854775807. `TORRENT-DETAIL` echoes the same value as
`detail.listRevision` alongside the tunnel index, name, ID and infohash.
File, peer and tracker page revisions serve separate purposes. Adding
or removing a row, resolving a magnet into payload ownership or finishing
an Android grant edit expires an earlier review. This includes a failed
edit whose preference change might already be visible in memory.

The TUI and Android send the guard before the optional literal `files`.
The local daemon still accepts older unguarded v1 clients. Android JNI
requires the guard. On `page.stale=1`, reload the list and review the
selection again. Never retry by dropping the guard. `TORRENT-REMOVE-ALL`
covers every transfer in the session, including rows outside a filtered
page. Its success reply has `id=0`. A single removal echoes its ID.

`result=ok` acknowledges admission. The disk worker removes the transfer's
administrative state and, only with `files`, its registered payload. For
a reserved payload, `files` requires successful storage initialization
and completion of any pending mapping recheck. A magnet without a
payload reservation owns only hash-bound state. A timeout
before admission cancels queued work. Once admitted, the outcome can be
unknown to the caller. Refresh before deciding what to do next. Incomplete
cleanup blocks reuse of the hash and reserved paths for the lifetime
of that tunnel object.
An abandoned disk queue cannot regain deletion authority on restart.
See [Android grant ownership](saf-storage.md#select-or-retire-a-payload-tree).

### Transfer details and state

`COMMENT-UNHIDE`, `START`, `STOP` and `REANNOUNCE` accept the same
bounded per-torrent ID forms as their counterparts. `TORRENT-DETAIL` accepts
an optional comment page with `comment-offset` 0..255
(default 0) and `comment-limit` 1..16 (default 16). The response keeps
`comments.total` as the retained count, adds `comments.offset`,
`comments.visible`, `comments.hidden` and `comments.local`, and sets
`comments.count`/`comments.truncated` for the emitted slice. Pages are ordered
newest-first. A client that never pages still receives the newest 16 records.
Comment records keep the unchanged `id/owner/text/rating/time/hidden/local`
fields; `time` is the local epoch second while the wire timestamp is an age.

`PAUSE` maps to the engine
stop path (it announces the stop event and closes
peer connections), while `RESUME` maps to the start path (it clears the stopped
flag and announces the start event). `START`/`STOP` remain available for
compatibility. `magnet` and `path` are the bounded rest of the request line
(maximum 2048 bytes), not shell fragments. `tunnel-index` refers to a sorted snapshot of
configured torrents tunnels; IDs are per tunnel. All IDs/indexes must resolve;
unknown values return an error rather than creating state.

## Fetch and preview metainfo

Read `fetch.job` from `TORRENT-SESSION` before each action. Starting a
fetch rotates the job. The TUI w key and Android Fetch I2P metainfo button
open the input or show the current preview. Use W or Cancel to discard it.
After a failed read the same input can start a new job. Reopen or refresh
the Android dialog to inspect progress.

The service permits one pending or staged import per session, with at
least ten seconds between starts. The 2,048-byte HTTP URL must have a
named I2P authority and an absolute origin-form path. Optional numeric
ports and percent escapes are accepted. Credentials, queries, fragments,
redirects, compressed and chunked responses are unsupported. Direct I2P
Streaming has a 60-second transaction deadline, 16 KiB HTTP header and
8 MiB metainfo bounds. Cancellation revokes publication even if a lookup
cannot be cancelled. The request tells the chosen I2P service which
resource the torrent destination requested.

`fetch.phase` is idle, reading, failed or ready. A ready preview reports
`fetch.host`, `fetch.hash`, `fetch.bytes` and `fetch.payload`. Verify
the infohash separately if source authenticity matters. Confirmation
within five minutes sends the staged bytes through the normal metainfo
import and storage path. It can start network discovery after persistence.
No path, metainfo bytes or filesystem capability appears in the response.

## Idle tunnel management

The TUI B command and Android Idle tunnel policy dialog read
`session.idleRevision`, `session.idleAvailable`, `session.idleEnabled`
and `session.demand`. A stale revision cannot toggle another session.
This session-only opt-in is available for an exclusive `keys=transient`
destination with DHT disabled. Sharing immediately restores full demand.

The `active` target follows the configured quantities. After 252 idle
seconds the `reduced` target is one tunnel each way. A peerless running
seed still counts as work. Only after 1,260 idle seconds without running
transfers may `suspended` stop new builds. Previously admitted builds may
finish and tunnels expire normally. New work restores demand before
discovery. Actual path availability depends on the network and pool
backoff. Tunnel length, identity and stored configuration stay unchanged.
Enabling the policy may reveal changes in activity to observers of the
destination. Leave it disabled where this matters.

## Optional BEP 19 source

Torrent detail key `g` and the Android I2P web seed selector show up to
32 distinct eligible I2P HTTP sources from `url-list`, in metainfo order.
In the TUI use `-` and `+` to page through sources, enter a visible
number to select it or enter `0` to revoke consent. On Android select a
source to enable it or tap the enabled source to disable it. Review
the authority before confirming. That source can associate requests
for file ranges with this I2P destination. A private torrent cannot
enable this option.

The `web` section of `TORRENT-PAGE` returns the transfer policy revision
and `web.<n>.index/slot/host/retry`. The one-based slot belongs to that
revision. Only the HTTP authority is displayed. The retry value is
the remaining wait in seconds. Use `TORRENT-POLICY` with that revision
and `web-select <slot>` to enable one source. Switching revokes the
old request and releases its lease. The older `web-on` enables the
current candidate, initially the first. Use `web-off` to revoke.
`detail.webSlot`, `detail.webTotal`, `detail.webHost`, `detail.webEnabled`
and `detail.webActive` report the candidate, count, authority, consent
and in-flight HTTP state. Consent is never persisted.

The shared direct reader requires HTTP 206 with an exact `Content-Range`,
file length and response length. Metainfo components are encoded separately
from local paths. Up to 16 consenting torrents rotate through one HTTP
slot per session. Its candidate participates in the download turn order
even when all peer slots are full. A candidate waiting for credit keeps
its place until selected or ineligible. One block may start per second.
All file ranges for a block share a single 60-second deadline. A block
crossing more than 16 nonempty files stays peer-only.
A failed source waits five minutes before retry. Another source can be
selected explicitly during that interval. Switching back does not
shorten the wait. Partial
blocks are discarded and the usual piece digest gates storage and serving.
The source is never silently replaced by another URL.

## Per-torrent transfer settings

Read `detail.policyRevision` from a detail snapshot. A nonzero value binds
one edit to a resolved, loaded torrent. Use `rating <comment-id> <0..5>`
on a visible local entry with comments enabled outside private swarms
(TUI detail key `j` or Android Edit my rating). Zero removes that vote
and hides an otherwise empty entry. A positive value replaces any earlier
local vote. Unhiding a rated local entry restores it as the sole local
vote. Peers may retain a prior rating or comment. On loading legacy
settings the newest visible rated local ID takes precedence. The wire
format and peer replay rules are unchanged.

Other actions include `sequence-on`,
`sequence-off`, `history-on`, `history-off` and `history-clear`. A successful
edit changes the revision. A stale revision requires a fresh read and user
confirmation. Inspect `detail.inOrder`, `detail.historyEnabled`,
`detail.uploadedHistory`, `detail.activityHour`, `detail.addedHour` and
`detail.completedHour`. Zero means unknown for dates. Acknowledgement covers
the in-memory edit. Check `detail.settingsPending` and `detail.settingsError`
for write status. See [local storage and downgrade](local-state.md).

In TUI torrent details, I toggles order, J toggles history and Y resets
history while keeping it enabled. Android offers the same choices under
Download order and history.

## Collection pages

Create a private `.openi2pd-state/inbox` beneath the configured torrent
root. Publish complete files by renaming to a nonhidden `.torrent` name.
On POSIX both directories and each file must belong to the storage user
with no group or other write access. Links, oversized files and nested
directories are skipped. The scanner is disabled at startup. TUI `u`
opens the queue. Type `*` to toggle scanning, Esc then `u` to cycle,
`+` to approve the displayed hash or `-` to skip it. Confirm the
action. Android keeps its explicit document picker.

`TORRENT-SESSION` includes `inbox.revision`, `inbox.enabled`, `inbox.error`,
`inbox.full`, `inbox.count` and `inbox.N.hash/length/private`. One visit
per ten seconds examines up to 32 entries and reads at most one candidate
of 8 MiB. The paused queue retains up to eight parsed candidates and
16 MiB of metainfo. A 256-hash deduplication set lasts until shutdown.
Approval admits the exact reviewed bytes through normal import and can
activate the network. Until approval, no transfer or payload is created.
Disabling scanning or removing a source preserves pending previews.
Dropping a preview never deletes the source. Neither previews nor consent
survive restart. After a later opt-in, a dropped source may reappear.

Open the supplemental catalog with TUI `k` (Esc, then `k` cycles through
entries) or Android Supplemental trackers. `TORRENT-SESSION` returns
`catalog.revision`, `catalog.pending`, `catalog.error`, `catalog.count` and
zero-based `catalog.N` endpoint entries with `.id`, `.scope` and `.label`.
Use a fresh nonzero revision for each add, put, remove or reset. An accepted
edit reserves stable registry slots. Reopen
the catalog to check the disk result before adding transfers. Failed writes
leave the runtime list unchanged. A lost commit reply cannot prove rollback
on disk.

These supplemental defaults are separate from configured and RPC defaults.
Reset clears only the supplement. Use up to 16 canonical HTTP or UDP I2P
URLs with path `/` or `/announce`, no credentials, query or fragment,
and at most 384 bytes each. In `put`, ID 0 requests a new entry. IDs 1–16
identify an existing row across edits until removal. The TUI accepts
`ID scope label URL`, for example `0 manual Library http://test.i2p/announce`.
A bare URL (`add`) keeps the old public default behavior. Labels are
unique case-sensitive UTF-8 words of at most 48 bytes.

Only `common` entries are defaults for new public transfers without
explicit trackers. Use `manual` for explicit selection and `private`
for private creation only. In advanced creation replace a tracker URL
with the displayed `@ID:revision`, for example `0:@4:123` for tier zero.
Changed revisions invalidate selections. Android SAF creation filters
the catalog by privacy and checks the revision again before submitting
the export. Standalone SAF export without a selected tunnel has no
session catalog. These scopes govern catalog selection and editing.
They cannot classify an unrelated URL or authenticate an imported
torrent's publisher. Existing transfers retain their old memberships
until removed or explicitly edited. Startup recovery deliberately does not
grant supplemental endpoints to recovered transfers. An unresolved magnet
cannot send to a supplemental tracker before valid public metadata arrives.

Use `TORRENT-BATCH` with 1 to 16 distinct IDs across pages of one list
revision. A stale selection rejects the entire request. An accepted
request reports any unconfirmed IDs in `batch.failed` separated by spaces.
It also echoes `batch.revision` and returns `batch.outcomes` as one
space-separated `id:status` per selected ID in ascending order. The
closed statuses are `accepted`, `unchanged`, `missing`, `busy`, `blocked`
(resume refused) and `unknown` (an exception after admission). Only the
first two confirm the requested state. Correlate every ID and the
revision before clearing marks. An older daemon may omit the detailed
report. Refresh before deciding whether to retry because a change
may have taken effect before an error. Acceptance does not confirm
durable writes.

The local torrent service filters and sorts before paging. Mark transfers with
TUI `m` (clear with `M`) or Android checkboxes, then confirm the count
with `+` or `-` or the Start selected and Stop selected buttons. Changing
the filter or list revision clears marks. No batch removal action exists.

Ordered lists start with zero cursor, offset and revision. The optional
filter occupies the rest of the first command, up to 256 UTF-8 bytes.
It goes only to the local service. Match names and hexadecimal info hashes
with ASCII case folding. Order by `id`, `name`, `status`, `progress`,
`size`, `ratio`, `down`, `up` or `peers`. Reuse the returned
`page.cursor`, order, direction and revision without repeating the
filter. Row values can change while the order stays fixed. A session
retains four ID lists for up to 120 seconds and allows 24 new queries
per minute. Each query covers up to 8192 transfers, 8 MiB of name data
and 4194304 file and piece entries for progress sorting. A stale
ordered reply is empty. Restart from zero with the intended filter.

Start `TORRENT-PAGE` with offset and revision zero. Use ID zero only
for `list`. Other sections take a positive torrent ID. Limit is 1 to 16.
Each reply includes `page.total`, `page.offset`, `page.count`,
`page.next`, `page.revision` and `page.stale`. Continue with the same
revision and the next offset until `page.next` is zero. For ordinary
pages without a cursor, when stale is 1,
replace all old rows with the returned first page. A missing target
requires refreshing the list. Revisions are process-local and must be
discarded on reconnect.

The numeric suffix in each row prefix indexes the reply. Its `.index`
field is the absolute position. Pass that position, the file revision and
priority 0, 1 or 2 to `TORRENT-FILE-SET`. A stale edit returns an error
with `page.stale=1` before changing anything. The older
`TORRENT-FILE-PRIORITY` command accepts an absolute index without a
revision for older clients. `TORRENT-DETAIL` is a preview of up to 16
files, peers and trackers, with independent comment paging.

The TUI uses comma and period on the transfer list, and square brackets
in a detail section. Android supports direct page jumps as well as
Previous/Next. Both displays retain the
file leaf when shortening a relative label longer than 2048 bytes.
No absolute filesystem path or durable peer token is issued.

Use `TORRENT-FILES-SET` for one atomic selection change. The `files`
form accepts 1 to 128 distinct absolute indexes and priorities across
pages of one file revision. The `folder` form accepts one file index
and applies the priority to its parent folder and all descendants.
Selecting a top-level file in folder mode affects the whole torrent.
Only original metainfo path components define membership. Priority 0
skips a file, 1 selects normal and 2 selects high. Shared pieces take
the highest overlapping priority. A successful response confirms the
selection in memory. Refresh the page revision and check
`detail.settingsPending` and `detail.settingsError` for the separate
settings write.

## Response fields

- Tunnel list: `torrent.tunnels` (count) and
  `torrent.tunnel.<n>.name/torrents/index`.
- Torrent list: `torrent.<n>.id/name/status/error/hash/magnet/total/wanted/
  have/private/downloaded/uploaded/downRate/upRate/peers/seeders/leechers/
  percent/eta`. `wanted` is the selected-file size; `percent` compares
  selected verified bytes with `wanted`; `private` disables DHT/PEX/comments.
- Details: `detail.*`, `file.<n>.*`, `peer.<n>.*`,
  `tracker.<n>.announce/slot/shareable/primary/tier/peers/seeders/leechers/lastResult/lastAnnounce/
  nextAnnounce` (`tier=-1` is a common tunnel endpoint).
- Comments: `comments.enabled/total/count/ratingCount/average/
  persistenceError/truncated` and `comment.<n>.id/owner/text/rating/time/
  hidden/local`; `count` is the bounded emitted set, newest first including
  hidden entries (clients must inspect `hidden`), `total` is retained state,
  and `0` rating means unrated.
- Comment commands: `TORRENT-COMMENTS <tunnel> <id> ON|OFF`,
  `TORRENT-COMMENT-ADD <tunnel> <id> <rating> <owner|text>`,
  `TORRENT-COMMENT-HIDE <tunnel> <id> <localId>` and
  `TORRENT-COMMENT-UNHIDE <tunnel> <id> <localId>`. Private torrents refuse
  enable/add; authors are unauthenticated pseudonyms.
- Session: `session.downloaded/uploaded/active/paused`.
- DHT: `dht.supported/numNodes/numBuckets/numTorrents/numHeardFrom/
  numFailedPeers`.
- Commands: `result=ok|error`, `message`, `id`, `tunnel`.

No field contains private keys, identity secrets, raw engine structures or
arbitrary filesystem paths. The TUI displays only what the daemon explicitly
publishes.

## Engine-thread boundary

Snapshots and commands are executed on the torrents tunnel's Asio service
thread. The IPC thread waits with a short timeout; it never iterates mutable
`Torrent` or `PeerConnection` containers directly. A timeout returns a bounded
error to the TUI and leaves the engine running.

Torrent initialization is split across that boundary. The disk service builds
`TorrentInitPlan` by reading paths, existing files and resume state without
mutating a live `Torrent`, its files or pieces; the only disk-side storage
mutation is POSIX two-link recovery performed by the storage owner. The service
revalidates the transfer generation and exact live instance, then commits
resume persistence, file paths, payload/storage capabilities, `.part` state and
scratch installation in one service-thread publication. Early planning and
commit failures clear the capacity-pending gate through the single
`SetTorrentInitCapacity` authority; stale plans cannot mutate a replacement
instance. Unused disk-created scratch handles are released through the disk
queue after a failed or stale commit.

## Queue and backpressure

Control requests are serialized per client and bounded by the socket timeout.
Snapshots are immutable copies with capped torrent/file/peer/tracker counts.
Large piece data is not sent over this channel. Future worker IPC must add
bounded queues and explicit rejection/backpressure rather than unbounded
buffering.

## Worker separation

Network/control callbacks and storage callbacks already use separate Asio
execution domains: startup enumeration, reads, creation, resume and deletion
run on the storage service, while the network thread performs only lexical path
checks and never opens the torrent directory. This is **not** an OS process
boundary. The daemon remains monolithic and does not yet satisfy the invariant
that no process both connects to peers and writes persistent storage. That
remains `TORRENT-IPC-003` / `PRIVSEP-006/007` and must not be claimed as
completed until implemented and validated on each platform.

### Sharing a public torrent

List and detail snapshots and the optional JSON RPC expose a minimal
magnet link only after public v1 metainfo is available. The link carries
the lower-case v1 info hash, optional percent-encoded display name and,
when the length is known and nonzero, `&xl=<total>`. It excludes all
tracker hints. The Android share path accepts only this exact shape
(optional `dn`, optional matching `xl`), plus the selected preview
trackers appended in request order.

For a separate preview, pass `TORRENT-MAGNET` the current
`detail.trackerRevision` and 1 to 16 distinct one-based slots with
`shareable=1`. The user must confirm that these trackers are public.
The service rechecks each live slot and requires a canonical HTTP or
UDP I2P endpoint in the torrent's explicit tracker list. Only paths
`/` and `/announce` qualify. User information, query strings, percent
escapes, custom paths and fragments disqualify an endpoint. Redacted
labels and implicit session defaults never grant export authority.

On success `magnet.state=ok` accompanies `magnet.id`, `magnet.hash`,
`magnet.revision` and the complete `magnet.uri`. This preview includes
the total byte length as `xl` and one percent-encoded `tr` per selected
endpoint in request order. The service returns `too-long` for links
over 2048 bytes and `rejected` for a stale or invalid selection. Neither
response includes a partial link. A preview has no persistence or
network side effect.

### Paused torrent tracker administration

`TORRENT-TRACKER-ADD <tunnel> <id> <URL>` and
`TORRENT-TRACKER-REMOVE <tunnel> <id> <URL>` use the same authenticated local
transport and bounded argument parser. The service validates I2P HTTP/UDP
URLs, complete metadata, paused state and quotas. Explicit tracker membership
replaces fallback to common trackers. An empty explicit list remains empty on
reload. Success means the update and immutable persistence job were queued;
it is not a durability acknowledgement. These commands do not create a new
wire or persisted torrent format (outer BEP 12 dictionary only). Rewrites
preserve comment, created-by, creation date, url-list, encoding and unknown
top-level extension keys within a bounded retention budget; exceeding it fails
the rewrite instead of dropping data.

The TUI and Android use `TORRENT-TRACKER-EDIT` for a paused public
transfer with loaded settings and no recovery hold. Supply the current
`detail.trackerRevision` and a one-based `.slot` from its tracker rows.
Slot 0 adds a new URL. Omit the URL to keep the endpoint in an existing
slot. An `.announce` display label omits the path and query and cannot
reconstruct a tracker URL. The command tier is one-based, whereas
the reply tier starts at zero. Tier 0 keeps the current tier or appends
a new tier on addition. Action 0 edits without selecting a new primary,
1 selects the edited endpoint as primary, and 2 removes an existing
endpoint with tier 0 and no URL. Removing the primary selects the first
remaining endpoint if present.

One edit can be pending per tunnel. Check `detail.trackerPending` and
match `detail.lastTrackerEdit` to the submitted revision before reading
`detail.trackerError`. A successful storage result publishes the new
membership. A failed result preserves the old membership in memory.
Either result advances the revision. Refresh before retrying an edit
whose outcome is unknown.

### Force recheck

`TORRENT-RECHECK <tunnel> <id>` requests a full local re-hash through the
queued torrent control path. The torrent must be paused and have complete
metadata; a running torrent is rejected instead of reading a moving data set.
The operation does not publish availability for a piece until the storage
service has verified it.

Poll `TORRENT-DETAIL` and correlate `detail.checkJob` while
`detail.checkActive` is set. Compare `detail.checkDone` with
`detail.checkTotal` to detect an interrupted pass. The checked
piece count includes both digest mismatches (`detail.checkInvalid`)
and operation failures (`detail.checkErrors`). Progress alone cannot
establish piece availability.

### Metainfo editing

`TORRENT-META-COMMENT <tunnel> <id> <text>` and
`TORRENT-META-CREATED-BY <tunnel> <id> <text>` edit the outer metainfo fields
of a paused, complete torrent. The service validates UTF-8, control characters
and a 1024/255-byte bound, preserves the original info bytes and infohash, and
queues the atomic `.torrent` replacement. Empty text is rejected by the
version-1 parser; use the normal tracker edit path for tracker changes.

### Creation options, progress and cancellation

`TORRENT-CREATE-V1 <tunnel> <pieceBytes> <public|private> <trackerCount>
<tier:URL>... <source>` adds explicit creation options. `TORRENT-CREATE-V2`
adds two strict metadata tokens between the trackers and the source:
`<commentHex|-> <createdByHex|->`. Each token is lowercase even-length hex of
validated UTF-8 metadata (at most 1,024 bytes decoded for comment and 255
bytes for created-by); a single `-` means absent. Decoded text is validated by
the same metainfo policy as editing, and errors never echo the token.
`TORRENT-CREATE-V3` preserves V1/V2 fields and adds `<webSeedCount>
<webSeedURL...>` between the metadata tokens and `<source>`: the count is
0..32, each distinct URL is 1..2,048 bytes of the I2P HTTP resource grammar
(lowercase `http://`, `.i2p` host without credentials, origin-form path, no
query/fragment/control bytes), the encoded BEP 19 `url-list` must fit the
16 KiB raw top-level-extra cap, and a private torrent requires count 0. The
engine revalidates the list before traversal or hashing and emits `url-list`
once as a BEP 19 byte-string list, preserving it on rewrites. Errors are
generic and never echo a rejected URL. V1, V2 and V3 always record an
automatic integer `creation date` (Unix seconds) captured once at service
admission; no client may set the date. Invalid metadata or web seeds fail
before source hashing. `pieceBytes=0` selects automatically;
otherwise it must be a supported power of two from 16 KiB through 64 MiB.
Tiers start at zero, are contiguous and remain bounded (at most 100 tracker
records, 2,048-byte tokens and the 4,096-byte request-line limit). Sources
remain single safe basenames immediately under the authorized root. URL
authority is validated by the engine as I2P HTTP/UDP only; private creation
requires at least one tracker. `TORRENT-CREATE-CANCEL <tunnel>` requests
cooperative cancellation of the one outstanding engine job. Session fields
`creation.bytesDone/totalBytes/filesDone/totalFiles` expose bounded progress.
Android private-root creation sends `TORRENT-CREATE-V3` with optional comment,
created-by and web-seed fields (V1/V2 remain accepted); SAF creation carries
the same bounded metadata, contiguous tracker tiers and optional web seeds
through the closed v3 CREATE argument envelope
(`!openi2pd-saf-meta-v3:<commentHex>:<createdByHex>:<tierCounts>:<seeds>`)
while legacy flat/v1/v2 arguments remain one tracker per tier. Provider
enumeration/read/hash/encoding runs in the AIDL v5 storage-broker creation
job; `RouterService` holds only the temporary URI grant lease and bounded
polling/progress callbacks. The tiered JNI `buildTorrentMetadataTiered`
validates matching contiguous tier arrays and admits only Router/StorageBroker
roles; `buildTorrentMetadata` remains a legacy flat wrapper with automatic
creation date. Legacy clients can continue using V1 without metadata.

The Android private-root creation dialog sends `TORRENT-CREATE-V3` with piece
size Auto or 16 KiB through 64 MiB, public/private privacy, trackers entered
as one flat URL-per-line tier or contiguous `tier:URL` lines from zero (mixing
forms, empty lines and tier gaps are rejected), optional metainfo fields and
an optional public web-seed list (one URL per line; disabled and cleared for
private torrents). The SAF dialog carries the same fields in the closed CREATE
envelope; the `v2` metadata token is emitted only when web seeds are present.
When the session catalog is used, the dialog checks its revision and selection
before submission. Android also exposes a separate engine
`TORRENT-CREATE-CANCEL` action distinct from SAF creation cancellation; the
SAF export keeps its own provider-side cancel.

File-priority and comment operations are `TORRENT-FILE-PRIORITY tunnel id
index priority`, `TORRENT-COMMENTS tunnel id ON|OFF`, `TORRENT-COMMENT-ADD
tunnel id rating owner|text`, `TORRENT-COMMENT-HIDE tunnel id localId` and
`TORRENT-COMMENT-UNHIDE tunnel id localId`.
Administrative success queues immutable persistence; it is not a durability
acknowledgement. The [worker protocol](storage-worker.md) is a separate private
capability channel, never exposed directly to the terminal or peers.

## Android payload capabilities

The app-private AIDL service accepts only authorized tree capabilities, validated
relative names and numeric file handles. Engine creation commands and SAF
creation cancellation are distinct operations; cancelling SAF metainfo
export never cancels an engine job. Positional IO is exact and limited to
16 KiB per call, with bounded client waits and no raw descriptor export. JNI
implements the common native payload backend; the native TUI continues to use
only administrative IPC. See [SAF storage](saf-storage.md) for authority, failure
and restart boundaries. All paths are pending manual CI and device validation.

SAF IO now carries operation tokens; oneway cancel/retire bypass the provider IO
lock. Stable local capabilities remap only after actual Binder death. Replies
from stale generations are discarded and writes with uncertain results are not
replayed. Native storage IPC now includes narrow metadata transactions and
nonrecursive promotion/removal operations, documented in storage-worker.md.

Private envelope message types 12/13/14 configure/request/reply for fixed router
persistence. The request carries only a fixed file enum plus <=32KiB bytes.
Torrent storage adds read-only bounded metadata reads and explicit exact-name
DHT authorization. These are local additive IPC changes; I2P wire formats and
state serialization remain unchanged.

## See also

- [tui ipc](../tui-ipc.md)
- [ipc protocol](../security/ipc-protocol.md)
- [console matrix](console-matrix.md)
- [testing](testing.md)

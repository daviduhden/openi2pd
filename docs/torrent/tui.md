<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: tui.

Documents project documentation.

-->

# Torrent TUI

Status: **source implementation complete; dynamic validation pending.** The
console uses ncursesw and the local `I2PDTUI/1` administrative socket. It has no
browser dependency.

## Navigation

The main TUI retains Status, Peers, Tunnels, NetDb, Destinations, Logs,
Services, Config, Connections and Help and adds a Torrents section. Key
assignments are implemented in `tui/main.cpp` and mirrored in the help screen;
the model is:

| Key | Action |
|---|---|
| `1`..`9`, `v`, `0` | switch main view (Torrents is `4`, Services is `v`, Connections is `0`) |
| `Tab` / arrows | move between views/fields |
| `Up`/`Down`, PgUp/PgDn, Home/End | select/scroll |
| `Enter` | open details / confirm |
| `a` | add magnet |
| `A` | add `.torrent` by local path |
| `w` / `W` | fetch I2P metainfo / confirm import or cancel fetch |
| `n` / `N` / `K` | create from file or directory / advanced creation options / cancel creation |
| `t` / `T` | add / remove a tracker on a paused non-private torrent |
| `V` | force recheck a paused complete torrent |
| `L` | edit session rates, upload slots, startup delay or history until restart |
| `p` | pause/resume selected torrent |
| `R` | reannounce selected torrent (`Ctrl-R` reannounces all) |
| `d` | remove torrent |
| `D` | remove torrent and local data (explicit confirmation) |
| `Ctrl-X` / `Ctrl-D` | remove all torrents / remove all with local data (confirmation) |
| `x` / `z` | start all / stop all |
| `/` | search by name or info hash from the first page |
| `,` / `.` | previous / next page, skipping pages without matches |
| `m` / `M` | toggle the selected row / clear all marks |
| `+` / `-` | confirm start / stop for up to 16 marked transfers |
| `s` / `S` | cycle sort column / reverse direction |
| `Esc` | close details/dialog |
| `q` | quit TUI (router keeps running) |

## Torrent table

Search matches ASCII letters without regard to case. Other UTF-8 bytes
match exactly. The local service filters and sorts the entire collection
before paging. A cursor holds this order for at most two minutes, even
when speeds change. Press `c` to clear the filter and selection. Changing the list
revision also invalidates the selection. Whole-session start, stop,
reannounce and removal are unavailable while filtering or marking rows.

A selected start or stop displays a result for each ID. Scroll with
Up and Down, then press Enter to close. Unconfirmed IDs stay marked
until you clear them or the selection becomes stale. Check the current
state before retrying an uncertain change.

The table shows name, state, total size, progress, downloaded/uploaded,
download/upload rate, peers (seeders/leechers), ratio/ETA and the relevant
error. A status line summarizes the filtered rows (shown/total, active count,
have/total size and aggregate rates). Long names are truncated by display
width without splitting UTF-8 sequences. States are distinguishable by
text/symbol as well as color.

Empty states:

- no torrents tunnel configured;
- torrents tunnel configured but no torrents;
- daemon disconnected or IPC error;
- a torrent whose metadata is still being fetched (magnet).

## Details

The details view is tabbed or sectioned by:

- general: id, name, info hash, magnet, metainfo comment/created-by, status,
  error, size, pieces;
- files: path, length, completed, remaining;
- peers: identity, client, flags, progress, rates;
- trackers: announce URL, peers/seeders/leechers, last result/times;
- session and DHT counters when provided by the engine;
- diagnostics/errors.

Unsupported engine capabilities are shown as unavailable, not fabricated.
The details view is refreshed at a bounded interval and does not block drawing.

## Sharing a public torrent

The general view uses a minimal magnet without trackers. To include
sources for recipients without DHT, open the Trackers section and press
`M`. Enter one to sixteen space-separated slot numbers marked `+` on
the current page. Select only trackers you know are public. The marker
indicates URL eligibility and does not establish a tracker's policy.

Copy the complete preview from the terminal and press Enter to close
it. If it does not fit, enlarge the terminal or choose fewer sources.
The client never writes to the system clipboard automatically. Android
offers **Include trackers** from its share preview and retains the
checked slots while paging. The final confirmation opens the system
share sheet with plain text.

## Actions and safety

- Add file sends a local path to the daemon; the daemon validates that it is a
  regular, bounded `.torrent` file and reads it itself.
- Add magnet sends the bounded magnet string to the daemon.
- Remove and remove-with-files are distinct commands. Local-data removal
  requires a second explicit confirmation and is bounded to the configured
  torrents directory.
- All commands show a result/error in the footer. No shell commands are
  executed from the TUI.
- The TUI never opens a peer connection, writes a download, or reads private
  keys.

## Refresh and performance

Snapshots are requested at a bounded cadence when the Torrents view is active.
Lists are capped by the protocol. Rendering only iterates the visible rows and
uses ncurses `erase`/targeted writes; there is no unbounded log/torrent
accumulation in the client. A slow or disconnected daemon keeps the last
snapshot and reports the connection error.

## Validation

Prepared tests cover protocol parsing, action serialization, empty/error
states, key handling and long names. Live terminal tests (resize, Unicode,
reconnect, large torrent lists) remain to be run by the user; see
`docs/torrent/architecture.md` and `TODO.md` for status.

Tracker editing: select a torrent, pause it, then press `t` to add an I2P
tracker URL or `T` to remove one. Complete metadata is required. Resume after
editing. Changes queue persistence; errors are reported through the bounded
local IPC. Editing an endpoint means removing its old URL and adding its new
URL. The infohash stays unchanged and top-level metainfo (comment, created-by,
creation date, url-list, encoding and extension keys) is preserved.

Pause a torrent and use `e`/`E` in the details view to edit the metainfo comment
or created-by. Empty prompts are rejected; the daemon applies the same pause
and UTF-8/size validation. Rewrites that would exceed the bounded unknown-key
retention fail closed instead of silently dropping metadata.

## Complete native controls in this increment

`n` creates from a file/directory directly below the authorized torrent root;
the engine records an automatic `creation date`. `N` accepts advanced
`TORRENT-CREATE-V3` options: `pieceBytes public|private trackerCount
tier:URL... commentHex|- createdByHex|- webSeedCount webSeedURL... source`.
Metadata tokens are strict lowercase UTF-8 hex (at most 1,024 comment bytes
and 255 created-by bytes); `-` omits a field. `webSeedCount` is 0..32 distinct
public I2P HTTP web-seed URLs (each at most 2,048 bytes; encoded `url-list`
at most 16 KiB; rejected for private torrents). Zero selects automatic piece
size; tiers start at zero and are contiguous. `K` requests cancellation.
Session details show hashed bytes and file counts. Example: `0 private 2
0:http://first.i2p/a 1:http://second.i2p/a - - 0 payload`.

Pause a complete torrent and press `V` to force a local recheck. The torrent
service re-hashes local data through the storage path and keeps availability
conservative until each piece is verified.

The Files detail tab shows file indices and priorities. `f` accepts `index
priority`, with 0 skipped, 1 normal and 2 high. The same prompt accepts batch
inputs after confirmation: `+ index` toggles a mark on a visible file (up to
128 marks), `* priority` applies a priority to all marked files, and `d index
priority` applies one to that file's folder and all subfolders. Batch edits
require the current file-page revision and are sent as one `TORRENT-FILES-SET`
request. Shared pieces use the highest selected priority; all bytes of those
pieces are verified. Selected completion does not announce a partially
selected torrent as a full seeder.

The Comments tab shows local IDs, ratings, labels, time and rating statistics.
`c` switches comments ON/OFF, `C` submits `rating owner|text` (empty owner is
allowed), `j` submits `comment-id rating` for my own rating (`0` removes it),
`H` hides a local ID and `U` unhides one (both require `[y/N]` confirmation),
`o` and `O` toggle comment-text and ratings display, and `[`/`]` page
comments. Prompts remain tied to the captured tunnel, torrent ID and infohash.
All operations use authenticated bounded IPC; the TUI opens no payloads, peer
sockets or engine objects.

<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Share files over I2P

The native BitTorrent client exchanges peer traffic, tracker requests and
discovery messages inside I2P. Ordinary Internet trackers and public BitTorrent
DHT nodes cannot supply peers. An Internet magnet may have no reachable copies.
Share only material you have permission to distribute. A download can upload
verified pieces before it finishes.

## Set up a session

On [Android](android.md), open Torrents after starting the router. On desktop
you need a build with torrent support. Create a private directory writable by
the router account and outside any public file tree. Add the following to
`tunnels.conf`, replacing the absolute directory with your own.

```ini
[downloads]
type = torrents
torrentsdir = /path/to/private/downloads
keys = downloads.dat
dht = true
downloadkib = 512
uploadkib = 128
uploadslots = 4
```

Check the [storage worker requirements](../torrent/storage-worker.md) if you
use isolation. Restart the router, open [Torrents](terminal-interface.md)
with `4` and use `[` or `]` to select the session. An empty list is normal.
If the session is missing, check the router logs for the directory, key or
storage error. The console works without enabling JSON-RPC.

The example limits the session to 512 KiB/s down and 128 KiB/s up with four
upload slots. Zero for either rate removes that rate limit. Use `L` for
temporary session changes. See [torrent tunnel settings](tunnels.md) for
persistent limits, per-peer limits and tracker policy.

## Add, select and verify files

| Task | Action in the torrent list | Expected result |
|---|---|---|
| Import metainfo | Press `A` and enter an absolute path to a readable regular file ending in `.torrent`. Avoid symlinks. | The router reads the file using its own account. Check the name and info hash. |
| Add a magnet | Press `a` and paste the link. Retain the intended I2P tracker parameters. | Metadata may remain pending until an I2P peer supplies it. |
| Import a legacy topic | Press `a` or use the Android magnet dialog and paste a [maggot link](../interoperability/torrents.md). | Review the displayed hash before allowing discovery. The optional digest adds no tracker. |
| Fetch metainfo | Use `w` for an I2P HTTP URL. Press `w` again when ready to review the hash, source and size. `W` cancels a pending fetch. | The transfer appears only after you confirm the import. |
| Inspect progress | Press Enter and cycle through the details with Tab. | Check file completion, peers, tracker results, transfer rates and errors. |
| Pause or resume | Return to the list and press `p` on the selected row. | Check that the state changed. An active complete torrent can seed. |
| Verify local data | Pause a complete transfer, then press `V`. | Wait for verification to finish before resuming. Missing or invalid pieces need downloading again. |

In **Files**, press `f` and enter the displayed file index followed by
`0` to skip, `1` for normal or `2` for high priority. For example, `3 2`
raises file index 3 to high priority. Restore it with `3 1`. Pieces spanning
files can still contain bytes from skipped files. Completing your selection
does not give you every file in the swarm.

In the transfer list, use `,` for the previous page and `.` for the next.
Inside a transfer, `[` and `]` page through details instead of switching
sessions. For a batch, mark up to 16 transfers with `m` and press `+` or
`-` to review starting or stopping them. Read each result. Press Esc or
Enter to close the report. Clear the filter and marks with `c` before
using `x` to start or `z` to stop the whole session.

## Create and distribute a torrent

Place the source file or directory inside the session root. Review everything
in a directory before sharing it. Leave the source unchanged during hashing.
Use `n` for ordinary creation or `N` for advanced creation with a piece size
in bytes (0 for automatic), privacy and tracker tiers. Use `K` to cancel
creation. Check the resulting info hash before sharing the metainfo.
For the full field order and sharing controls, see the [torrent console](../torrent/tui.md).

For public torrents, trackers, I2P DHT and peer exchange (PEX) can supply
peers. A trackerless transfer still needs reachable peers. Press `R` to
reannounce. To change trackers on a public torrent with metadata, pause it,
use `t` or `T` to add or remove a tracker, then resume. The default `flat`
policy and optional `ordered` tier failover have different announce behavior.

For private torrents, supply the intended I2P tracker at creation and share
the original metainfo only with authorized peers. Private mode restricts
discovery and disables comments. It cannot stop recipients from copying data.

## Manage comments and storage

In the Comments tab, `c` changes participation, `C` adds a comment and
`j` edits your rating. Pseudonyms are unverified. When exchange is enabled,
other peers may retain your text. `H` hides a record locally and `U` restores
it. Hiding a comment cannot recall copies elsewhere.

Press `d` to remove a transfer while keeping its payload. Capital `D` requests
data deletion and requires typing `YES`. Avoid bulk removal while recovering
a session. For a storage move, stop the router, back up the entire root
including hidden state, metainfo and resume files, and preserve the session
key separately. Copy to an authorized directory and update `torrentsdir`
and any worker reservations. Keep the original until the restored selection
and verified data match. This is an offline migration, with no promise of
live relocation or Java resume-file compatibility.

## Optional JSON-RPC

A torrents tunnel can also expose the optional loopback-only
Transmission-compatible JSON-RPC endpoint described in the
[Torrents JSON-RPC API](../tutorials/Filesharing/built-in-torrent/torrents-rpc.md).
It is disabled by default and is not needed for the console. Only `POST` with
`application/json` is accepted; non-loopback binding, browser CORS and
clearnet discovery are absent.

`torrent-get` returns only fields backed by engine state. In addition to the
documented transfer, file, peer and tracker fields, `isPrivate` reports the
metainfo privacy marker, `dateCreated` reports the metainfo creation date
when present, and `peersFrom` counts live connections by their known engine
origin (`fromTracker`, `fromIncoming`, `fromPex`, `fromDht`; LPD and manual
peer sources do not exist in the engine and stay zero). Unsupported
Transmission telemetry (`isStalled`, `labels`, `queuePosition`,
`seedRatioMode`, `seedRatioLimit`) and unknown fields are omitted in object
format and remain `null` in `table` format instead of returning invented
defaults.

`session-get` reports the tunnel's UTF-8 download and incomplete directories,
`download-dir-free-space: -1` when capacity is unknown, `dht-enabled` from
the listening I2P DHT, `peer-limit-global` from the engine bound,
`peer-limit-per-torrent` from the tunnel's configured operator ceiling, the
torrent protocol `peer-port`, and the configured data directory, version and
units. Settings for unsupported Transmission features stay at inert
compatibility defaults with their enabling flags off.

`torrent-set` accepts only `trackerAdd` and optional `ids`. `trackerAdd`
checks every bounded I2P HTTP/UDP announce URL before one atomic tunnel-wide
common-tracker update; clearnet hosts, credentials and malformed entries are
rejected. Because common trackers apply to all torrents, an empty `ids` array
or an all-missing selection is a no-op, selecting every current torrent is
accepted, and a partial selection is rejected. Every other key is rejected
rather than silently ignored: seeding ratio/idle limits, queues, labels,
per-torrent peer or transfer limits, relocation, per-torrent tracker edits,
sequential download and file selection/priority arrays are unsupported. Use
the native console or Android controls for file priorities and local
settings. A failed request does not change the tracker registry or torrent
state.

## Differences from Java I2PSnark

The native client uses its own engine, console, Android screens and local
storage. It does not import Java I2PSnark resume or configuration files.
Plan a fresh verification when moving existing payload data. Trackers,
discovery and peers are I2P-only; clearnet trackers and public BitTorrent DHT
nodes are rejected or ignored. The default tracker policy is flat; the
opt-in `ordered` policy and I2P DHT/PEX behavior are described in the
[tunnel settings](tunnels.md#torrents-tunnels). Comments and ratings use
unverified pseudonyms and may be moderated or deduplicated differently from
Java. Android storage uses SAF grants and native app storage rather than a
Java desktop directory layout.

The native version and interoperability checks do not establish that every
Java I2PSnark feature or live swarm case behaves identically. Check the
[compatibility matrix](../torrent/snark-compatibility.md) for the technical
comparison, and see [troubleshooting](troubleshooting.md) for stalled
transfers.

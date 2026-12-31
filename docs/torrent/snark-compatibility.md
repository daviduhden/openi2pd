<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: snark compatibility.

Documents project documentation.

-->

<!-- Copyright (c) 2026, David Uhden Collado -->
<!-- SPDX-License-Identifier: BSD-3-Clause -->

# I2PSnark compatibility

[Legacy topic import](../interoperability/torrents.md) is a strict subset.
All 26 [isolated swarm cases](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/scenarios/snark.tsv)
remain unexecuted. Base32 topics, legacy topics and S-magnet recovery are
tracked separately from the hex magnet the current driver exercises.

See [using torrents](../user-guide/torrents.md) for ordinary transfers.
This comparison describes the native source and the
[Java reference](../compatibility/java-i2p.md). The native implementation has
its own storage, user interfaces and scheduling. A successful local
transfer cannot establish cross-client compatibility.

| Area | Native behavior | What to check with a Java peer |
|---|---|---|
| Metadata | v1 files, magnets and extension messages | Preserve original info bytes and verify the resulting hash. |
| Discovery | I2P trackers, DHT and PEX using I2P destinations | Check private-swarm suppression and discovery after restart. |
| Payloads | Requests, cancellation, piece verification and seeding | Compare the final short block and verify both directions after interruption. |
| Priorities | Local selection and progress | A file can be selected independently of the pieces shared with adjacent files. |
| Feedback | Optional comments and ratings | Author names are unverified. Local moderation and deduplication can differ. |
| Persistence | [Native state](local-state.md) and [Android storage](saf-storage.md) | Recheck payloads before seeding. Java resume files are not an upgrade path. |
| Android metadata import | Reject provider counts outside the requested chunk, except for EOF | Verify exact-limit files and partial reads locally before testing peer exchange. |

## Bidirectional file checks

The [manual Linux exchange](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md#isolated-i2psnark-file-exchange)
pairs Java 2.14.1 and openi2pd in each direction and includes Java-only
and native-only peer controls. A separate I2P tracker on an isolated
network returns only the registered seed. Each receiver starts empty.
The driver checks the original v1 info bytes, both clients' traffic,
piece verification and the reopened files against a synthetic byte stream.
The three transfers cover a private single file, a private directory
created by the seed and a directory fetched by magnet with the private
flag omitted. All exchanges stay inside the isolated network.

One additional check changes a byte in a stopped receiver's nested file.
Both clients must account for the replacement piece and the receiver must
restore the exact data after restarting that torrent. Recovery across a
process restart, public-discovery suppression, multi-peer behavior, comments,
ratings and device storage need [separate evidence](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/scenarios/README.md).
The prepared driver has no recorded transfer result yet. Static
interoperability checks pin scenario-row parsing, helper/Java isolation
expectations and the creator-recorded piece-size distinction (128 KiB for
Java-created `bundle`, 256 KiB for native-created `bundle` and the M metadata
fixture); they provide no runtime transfer evidence.

## Tracker selection

The default flat policy announces to eligible trackers. The optional
`trackerpolicy=ordered` uses tiers and fails over after a tier is exhausted.
Private torrents use the primary tracker. Leave `opentrackers` off to
avoid adding common trackers to eligible public torrents.

## Session transfer limits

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
| `maxfilespertorrent` | 2000 | 1 to 10000 files per torrent; default matches Java `i2psnark.maxFilesPerTorrent` and applies to loading existing torrents as well as new imports; raise it to load a previously accepted torrent above 2000 files, as in Java |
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

The [session command](ipc.md) changes the three session limits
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

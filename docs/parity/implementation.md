<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity implementation log.
-->

# Implementation log

Record implementation increments by proposal identifier, commit and
affected surface. Static implementation is distinct from validation;
see [validation.md](validation.md) for CI evidence.

## 2026-12-23 baseline

The preceding packaging and parity continuation is recorded in
`PROGRESS.md`, `docs/FEATURE-PARITY.md` and the `native-2026-12-21` /
`new-2026-12-23` proposal batches. It includes Android first-run setup
policy and torrent-intent handling, SSU2 PeerTest block filtering and
forced-firewall status preservation, legacy netDb TUI listing repair,
tracker tier accuracy in torrent RPC snapshots, and the full
multi-distribution packaging and CI-contract work.

## Active program

Implementation advances are added here with:

- proposal and feature IDs;
- commit SHA;
- changed components and interfaces;
- regression tests prepared;
- static risks and pending validation lanes.

No feature row is promoted to `EQUIVALENT` until its dynamic evidence is
linked in `validation.md`.

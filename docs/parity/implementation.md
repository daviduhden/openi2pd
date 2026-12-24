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

Current uncommitted static batch (`parity-2026-12-24`, proposals
`PROP-2001`, `PROP-2037`, `PROP-2040`, `PROP-2046`..`PROP-2057`; features
`FEAT-0001`, `FEAT-0004`, `FEAT-0005`, `FEAT-0006`, `FEAT-0012`,
`FEAT-0113`, `FEAT-0222`, `FEAT-0231`, `FEAT-0232`, `FEAT-0234`,
`FEAT-0235`, `FEAT-0243`, `FEAT-0244`, `FEAT-0272`, `FEAT-0320`,
`FEAT-0340`, `FEAT-0343`, `FEAT-0348`..`FEAT-0350`): interoperability
harnesses, wire/version alignment, I2PControl, address-book fail-closed
and comments, HostLookup timeout, garlic/tunnel options, reseed trust
split, compact dates and bounded I2PSnark tracker/peer/BEP9 rules. See
`docs/FEATURE-PARITY.md` and `PROGRESS.md` for exact components and
prepared tests. No commit SHA exists for this worktree batch; it remains
Implemented / static, Pending CI compilation and Pending CI tests.

No feature row is promoted to `EQUIVALENT` until its dynamic evidence is
linked in `validation.md`.

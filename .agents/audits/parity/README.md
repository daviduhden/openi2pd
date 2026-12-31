<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity program.
-->

# Functional parity program

This directory is the persistent, machine-readable register for the
openi2pd functional-parity program against the latest stable I2P Java
release. It complements [FEATURE-PARITY.md](../feature-parity/FEATURE-PARITY.md) with
per-feature identifiers, proposal dependencies, validation state and
continuation notes.

## Historical comparison baseline

Read [the handoff](../../tracking/CONTINUATION.md) for updated revisions.

- Reference: I2P Java `i2p-2.14.1`, peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`, published 2026-11-06.
- Reference checkout was external and read-only.
- Product version: openi2pd 4.2.0 is the latest published stable release;
  4.3.0 is the development candidate pending validation and publication with
  no tag or artifacts. This program does not create a release or tag.
- Current committed series reaches HEAD
  `ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits, equal to
  `origin/main`) through `de65aa36d`, `d968bb0f3`, `aa8c42e0c`,
  `7cc373267`, `6a2e6d762`, `5009f5ac6`, `6de706c2a`, `d3a176029` and
  `ccf8b97d2`; the current dirty descendant's final reconciliation
  snapshot has 212 paths (211 tracked modifications plus one untracked
  Android test; concurrent writers may still have been finishing when
  counted) and adds REG-0489–REG-0513 / VALIDATION-4515–VALIDATION-4535. `libi2pd/version.h` advertises I2P
  wire/API version `0.9.71` (matching Java 2.14.1 `PUBLISHED_VERSION`) on
  network ID 2. The historical 4.1.0 release used `0.9.70`; all worktree
  changes remain Implemented / static, Pending CI compilation and Pending CI
  tests until a fresh manual matrix passes.
- Current register: 153 features, 385 proposal rows / 264 unique IDs /
  19 batches, 88 test rows; `data/regressions.tsv` stops historically at
  REG-0043 and markdown BUILD-REGRESSIONS holds REG-0435–REG-0513.
- Upstream i2pd comparison: the reviewed `openssl` tip remains
  `2b9d7aec32d0db5d69321db43e1a155d03f56479`; earlier windows and
  per-commit dispositions are in [upstream-sync.md](../upstream-sync.md).
- Future/reference-only review: Java master `ad5c5e91` is recorded as a
  post-2.14.1 hardening disposition (RouterInfo IPv4-mapped/multi-address/
  Yggdrasil selection), not a target change; stable acceptance remains
  pinned to Java 2.14.1. All current worktree changes and prepared tests
  are Implemented / static, Pending CI compilation and Pending CI tests.
- Interoperability harnesses: `interop-vector-peer` (CTest
  `interop-vectors`) runs production I2NP/I2CP/SAM parsers over the
  checked-in vectors without Java; `interop-identity` verifies Java- and
  native-signed destinations in both directions; the opt-in
  `java_mixed_interop` manual job runs isolated Java 2.14.1 and native
  routers exchanging I2CP payloads on private network ID 42. None of
  these has been executed for this worktree.

## Register layout

| Document | Purpose |
|---|---|
| [reference.md](../feature-parity/reference.md) | Verified reference identity, sources and comparison rules |
| [inventory.md](inventory.md) | Feature inventory summary and TSV schema |
| [proposals.md](proposals.md) | Proposal lifecycle, priority and approval rules |
| [dependencies.md](dependencies.md) | Integration ordering and dependency graph |
| [implementation.md](implementation.md) | Implementation evidence and commit mapping |
| [validation.md](validation.md) | Static checks, CI lanes and pending dynamic evidence |
| [exceptions.md](exceptions.md) | Architecture-specific items and deliberate decisions |
| [platforms.md](platforms.md) | Platform and packaging parity status |
| [coverage.md](coverage.md) | Coverage counters derived from the TSV files |
| [remaining-work.md](remaining-work.md) | Highest-priority unconverted work |
| [CONTINUATION.md](../../tracking/CONTINUATION.md) | Session handoff and next concrete tasks |

Machine-readable records live in `data/`:

- `data/features.tsv` - one row per feature (`FEAT-####`).
- `data/proposals.tsv` - append-only proposal batches (`PROP-####`).
- `data/tests.tsv` - prepared and executed validation mapping
  (`TEST-####`, when present).
- `data/regressions.tsv` - regression records (`REG-####`, when
  present).

## Status vocabulary

Feature status values are `DISCOVERED`, `NOT_EVALUATED`, `MISSING`,
`PARTIAL`, `DIFFERENT`, `IMPLEMENTED`, `STATICALLY_REVIEWED`,
`TESTS_PREPARED`, `CI_PENDING`, `CI_FAILED`, `VALIDATED`,
`EQUIVALENT`, `SUPERIOR`, `BLOCKED`, `OBSOLETE`,
`ARCHITECTURE_SPECIFIC` and `EXPERIMENTAL`.

A code change is `IMPLEMENTED` only when it is wired into its consumer
and documented. `STATICALLY_REVIEWED` records source inspection only.
`CI_PENDING` and `CI_FAILED` distinguish manual workflow evidence from
local static checks. `EQUIVALENT` and `SUPERIOR` require dynamic
evidence and documented observable behavior; a green build alone never
closes a feature row.

## Working rules

1. Do not mark a feature equivalent because a class or file exists.
2. Do not silently shrink the denominator or discard architecture-specific
   items; classify them explicitly.
3. Keep Java references exact (file and line or symbol) and native
   references concrete.
4. Every new feature or gap receives a stable `FEAT-####` identifier;
   every approved change receives a `PROP-####` identifier.
5. Update the TSV files before claiming progress in Markdown.
6. All builds, tests, sanitizers, fuzzers, package builds and service
   runs happen in manual GitHub Actions workflows only.

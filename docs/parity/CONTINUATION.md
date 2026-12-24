<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity continuation.
-->

# Continuation state

## Objective

Reach verified native functional equivalence with stable I2P Java
(2.14.1) while preserving openi2pd's C++23, multiprocess isolation,
OpenBSD/Linux/Windows/Android architecture, native TUI, no-web-console
policy and no-desktop-JVM rule.

## Reference

- Java `i2p-2.14.1`, peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`; clone at
  `/tmp/opencode/i2p-java-2.14.1`.
- Latest stable release remains openi2pd 4.1.0 (no release/tag change
  authorized here).
- Upstream i2pd `openssl` remote tip observed 2026-12-24:
  `3919a967b8242556067ba30414aa8cb35d7a6873`; classification pending.

## Current baseline

- Main branch before this program's parity commits: `e182b2f72`.
- The packaging/Android/TUI/SSU2 continuation is committed separately in
  early parity-program commits on `main`; see `git log`.
- Structured register: 107 features, 198 unique proposals in 248 batch
  rows. Existing TSV files are `docs/parity/data/features.tsv` and
  `docs/parity/data/proposals.tsv`.
- The 2026-12-23 manual CI batch failures were static packaging/test
  issues (SELinux checker regex, Perl inventory registration,
  Windows MSYS2 permission skip, OpenBSD i2pdctl fixture UTF-8 write)
  and are corrected in the worktree; fresh manual CI is required.

## Active fronts

Subagents were launched for: full Java app/console inventory, router/
netDb/transports, client protocols/I2PTunnel, I2PSnark and apps, admin
TUI/Android/CLI, crypto/PQ, plus prior packaging research. Findings are
integrated into new proposal rows and commits as they return.

## Next concrete tasks

1. Commit the parity register and push the coherent packaging/parity
   baseline, then dispatch manual workflows and triage failures.
2. Turn subagent findings into `FEAT-####` / `PROP-####` rows and pick
   implementable P0/P1 fixes with disjoint file ownership.
3. Implement high-impact gaps with focused regression tests, update
   affected docs/skills/TSV, and run independent review agents before
   committing and dispatching affected CI lanes.
4. Review newer upstream `openssl` commits (after `fbae70ef`) and record
   per-commit dispositions in `docs/upstream-sync.md`.

## Constraints

- No local C++/Java/CMake/package/SELinux compilation or test runs.
- Commits/push/manual workflows are authorized; no tags, releases,
  force pushes or version branches.
- Use only the configured Git identity; no agent attribution trailers.
- Never discard existing worktree changes.

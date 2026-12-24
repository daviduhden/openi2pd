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
- Structured register: 135 features, 227 unique proposals in 299 batch
  rows (latest status: PARTIAL 156, IMPLEMENTED 49, DISCOVERED 22).
  Data files: `docs/parity/data/{features,proposals,tests,regressions}.tsv`.
- The 2026-12-23 manual CI batch failures were static packaging/test
  issues (SELinux checker regex, Perl inventory registration,
  Windows MSYS2 permission skip, OpenBSD i2pdctl fixture UTF-8 write)
  and are corrected in the worktree; fresh manual CI is required.

## Active fronts

The December 24 static continuation integrated RSA, secret-blinded b33,
I2PControl, address-book IDN/cadence, router/tunnel/netDb/transport,
SOCKS/SAM/Streaming/IRC/datagram, I2PSnark tracker/peer/DHT fixes, static
audit hardening (`PROP-2045`) and multi-distribution packaging remediation.
All are Implemented / static, Pending CI compilation and Pending CI tests.
No dynamic validation exists for these changes; the published 4.1.0 matrix
is historical evidence only.

## Next concrete tasks

1. Commit the integrated worktree in coherent English commits, push `main`,
   and dispatch the affected manual Linux/OpenBSD/Windows/Android/Validation/
   Packaging/Fedora/Debian-derivatives/Arch-Artix/AppArmor/Homebrew/metadata
   workflows; triage only fresh run evidence.
2. Keep open implementation work explicit: `PROP-2034` I2CP DeliveryStatus/
   reliability, `PROP-2037` HostLookup request.timeout, `PROP-2040`
   subscription HTTPS/redirect/comments, I2PSnark durable/session/endgame
   gaps, `TorrentsTunnel::InitTorrentFiles` disk-domain mutation,
   `NET-172`/`SEC-025` residuals and Android device/SAF checks.
3. Continue Java differential fixtures and manual validation for RSA,
   secret-blinded b33, I2CPControl, streaming/IRC, SAM/SOCKS and I2PSnark;
   never equate source-contract tests with live interoperability.
4. Review newer upstream `openssl` commits after `3919a967` and record
   per-commit dispositions in `docs/upstream-sync.md`.

## Constraints

- No local C++/Java/CMake/package/SELinux compilation or test runs.
- Commits/push/manual workflows are authorized; no tags, releases,
  force pushes or version branches.
- Use only the configured Git identity; no agent attribution trailers.
- Never discard existing worktree changes.

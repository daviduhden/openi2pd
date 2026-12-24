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
- Latest complete default manual matrix passed on `main@79cf34a95` on
  2026-12-24 (Linux, both OpenSSL branches, OpenBSD, Windows, Android,
  Validation, TSan diagnostic, Packaging, Debian derivatives, Arch/Artix,
  Fedora RPM/Mock/SELinux compile, Homebrew, AppArmor/reproducibility,
  Packaging metadata, Security, Agent Knowledge and CodeQL; see
  `docs/BUILD-REGRESSIONS.md` for exact runs/scope). The published 4.1.0
  tag/release remains historical validated evidence, not a new release.
- Follow-up commits: `d58a7106c` documentation/tracking packaging status;
  `baefe79ca` restored the pinned `Implemented / static` token and
  Packaging `51635681118` passed; `75e774327`/`491cd7b95`/`a5361a4e0`
  changed the 19-skill coordination inventory/checker and tracking/docs
  (not purely documentation-only). No manual matrix is recorded on
  `a5361a4e0`; only push-triggered CodeQL `51639288238` is successful
  there.
- Structured register: 135 features, 227 unique proposals in 299 batch
  rows (latest status: PARTIAL 156, IMPLEMENTED 49, DISCOVERED 22).
  Data files: `docs/parity/data/{features,proposals,tests,regressions}.tsv`.

## Active fronts

The December 24 static continuation integrated RSA, secret-blinded b33,
I2PControl, address-book IDN/cadence, router/tunnel/netDb/transport,
SOCKS/SAM/Streaming/IRC/datagram, I2PSnark tracker/peer/DHT fixes, static
audit hardening (`PROP-2045`) and multi-distribution packaging remediation.
The historical matrix on `79cf34a95` validated that earlier state; the
uncommitted B1-B17 audit fixes (warnings, I2CP HostLookup/lease-set
staging, SSU2/RouterContext/NTCP2/IPC/torrent/Android hardening) remain
Implemented / static, Pending CI compilation and Pending CI tests. Do not
claim current-worktree validation; `79cf34a95` is historical evidence.

## Next concrete tasks

1. Commit the integrated worktree in coherent English commits, push `main`,
   and dispatch the affected manual Linux/OpenBSD/Windows/Android/Validation/
   Packaging/Fedora/Debian-derivatives/Arch-Artix/AppArmor/Homebrew/metadata
   workflows; triage only fresh run evidence. Manual Agent Knowledge/
   Validation lanes must also cover the 19-skill coordination checker on
   the committed HEAD.
2. Keep open implementation work explicit: `PROP-2034` I2CP DeliveryStatus/
   reliability, `PROP-2037` HostLookup request.timeout, `PROP-2040`
   subscription HTTPS/redirect/comments, I2PSnark durable/session/endgame
   gaps, `TorrentsTunnel::InitTorrentFiles` disk-domain mutation,
   `NET-172`/`SEC-025` residuals, warning strict-mode cleanup and Android
   device/SAF checks.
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

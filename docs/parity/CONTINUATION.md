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
  authorized here). Java 2.14.1 publishes I2P API/netdb version `0.9.71`;
  the current worktree `libi2pd/version.h` now advertises `0.9.71` on
  network ID 2, while historical 4.1.0 artifacts used `0.9.70`.
- Upstream i2pd `openssl` reviewed tip: `af5ec421baad000ac53c080e4f651529c3c81f05`.
  The two commits after `3919a967` are classified in
  [upstream-sync.md](../upstream-sync.md); no applicable import was needed.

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
- Structured register: 138 features, 239 unique proposals in 315 batch
  rows (latest status: PARTIAL 156, IMPLEMENTED 63, DISCOVERED 20).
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

The December 24 interoperability-harness and wire-parity follow-up
(`PROP-2001`, `PROP-2037`, `PROP-2046`..`PROP-2057`) adds the
`interop-vector-peer` parser harness, bidirectional Java/native signed
destination verification with strict RSA DigestInfo default, the opt-in
`java_mixed_interop` manual job, and small Java alignment fixes: SOCKS5
RESOLVE reply port 1, server-tunnel `rejectUserAgents`/
`userAgentRejectList` and disabled-by-default POST throttling, I2PControl
knownpeers self-exclusion and NETWORK_STATUS ordinals, address-book
HTTPS fail-closed plus subscription comments, I2CP HostLookup timeout,
garlic clove delay and tunnel-endpoint extended options, reseed
certificates/revocations directory split, I2NP compact-date rounding,
torrent handshake/private-announce/tracker-query/started-event rules,
HTTP tracker default port/Host header and UDP dispatch failure ladder,
peer inactivity 240/480 s, legacy BEP5 PORT type 9, invalid BEP9
metadata_size rejection and the Android minimal-magnet shape. It also
corrects stale tracking:
`Signer::Sign` is fallible (`bool` plus `SignVerified`) and
LeaseSet2 self-verification exists; `I2P-016` client MetaLeaseSet
resolution is not a Java 2.14.1 gap (Java reports the status without
following Meta). Everything in this follow-up remains Implemented /
static, Pending CI compilation and Pending CI tests.

## Next concrete tasks

1. Commit the integrated worktree in coherent English commits, push `main`,
   and dispatch the affected manual Linux/OpenBSD/Windows/Android/Validation/
   Packaging/Fedora/Debian-derivatives/Arch-Artix/AppArmor/Homebrew/metadata
   workflows; triage only fresh run evidence. Include the opt-in
   `java_mixed_interop` input only when an isolated Java 2.14.1/native
   loopback router run is intended. Manual Agent Knowledge/Validation lanes
   must also cover the 19-skill coordination checker on the committed HEAD.
2. Keep open implementation work explicit: `PROP-2034` I2CP
   DeliveryStatus/reliability, `PROP-2018` I2PControl hashed password
   persistence, `PROP-2040` address-book TLS/redirect implementation beyond
   the new HTTPS fail-closed and comment parsing, HTTP server-tunnel
   pipelining second-request policy, Streaming per-destination
   access/limitAction options, I2PSnark durable/session/endgame gaps,
   tracker deadlines, UDP transaction retransmission/backoff and the
   Java 1,638,400-byte BEP9 peer ceiling vs native unified 8 MiB,
   `TorrentsTunnel::InitTorrentFiles` disk-domain mutation,
   `NET-172`/`SEC-025` residuals, warning strict-mode cleanup, Android UI
   torrent creation commands (V1 options/cancel) and Android device/SAF
   checks.
3. Continue Java differential fixtures and manual validation for RSA,
   secret-blinded b33, I2CPControl, streaming/IRC, SAM/SOCKS and I2PSnark;
   never equate source-contract tests with live interoperability. The
   mixed Java/native router harness and bidirectional identity exchange
   still require a manual CI run before any live-interoperability claim.
4. Keep evaluating global privilege separation, Android device/UI,
   SELinux/AppArmor enforcing and package runtime evidence; the historical
   `79cf34a95` matrix does not validate the current worktree.
5. Keep reviewing newer upstream `openssl` commits after `af5ec421` and
   record per-commit dispositions in `docs/upstream-sync.md`.

## Constraints

- No local C++/Java/CMake/package/SELinux compilation or test runs.
- Commits/push/manual workflows are authorized; no tags, releases,
  force pushes or version branches.
- Use only the configured Git identity; no agent attribution trailers.
- Never discard existing worktree changes.

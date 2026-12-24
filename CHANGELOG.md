<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Changelog.
-->

# Changelog

## Unreleased

### Multi-distribution packaging, AppArmor, reproducibility and compatibility (Implemented / static; Pending CI compilation; Pending CI tests)

- Added the packaging documentation index (`docs/packaging/README.md`),
  Debian/Devuan/Ubuntu pages for the common `debian/` source package,
  AppArmor router/TUI/container profile documentation, Arch/Artix
  packaging and the Pacman `PKGBUILD`/`.SRCINFO` contract, reproducibility
  limits and the per-distribution compatibility matrix. The packaging
  navigation and install guides now cover the full matrix with explicit
  status vocabulary; no new router release was created and the product
  version remains 4.1.0.
- Documented the preserved technical identifiers and paths (`i2pd`,
  `i2pd-tui`, `i2pd-tools`, `i2pd.service`, `/etc/i2pd`, `/var/lib/i2pd`,
  `/run/i2pd`, `/var/log/i2pd`, `/usr/share/i2pd`) and confirmed that no
  `/etc/openi2pd` migration is introduced. `/etc/i2pd/subscriptions.txt`
  is documented as a packaged sample, not the live daemon subscription
  path.
- Added Arch Linux recipes under `contrib/arch/` (stable `openi2pd` and
  rolling `openi2pd-git`) and Artix recipes under `contrib/artix/` for
  OpenRC, runit, s6 and dinit without requiring systemd/libsystemd; the
  packages use `openi2pd` names with conflicts/provides for upstream
  `i2pd`. No AUR, official Arch repository, Artix repository or package
  publication exists.
- Updated `tools/scripts/update-packaging-metadata.pl` to validate and
  synchronize Arch/Artix `PKGBUILD`/`.SRCINFO` metadata alongside RPM,
  Homebrew, OpenBSD, man pages and `i2pdctl`, including
  `SOURCE_DATE_EPOCH`/Debian changelog date handling. PKGBUILD/pkgrel
  rules, `.pacnew`/`.pacsave` behavior and package-split expectations are
  documented in `docs/packaging/PACMAN.md`.
- Updated Fedora, Fedora Atomic, SELinux and Homebrew guidance for the
  historical manual run findings (`51415543068` Fedora `pkgconfig(systemd)`,
  SELinux `portcon` compile and missing KVM; `51415543679` seven Homebrew
  style offenses; `51415564251` service-contract SELinux checker CMake
  regex and Agent Skills perl-portcritic inventory). Static corrections
  await fresh manual CI. Fedora Atomic guidance now forbids `/usr/etc`
  authoring, explains `/etc` three-way merge and `etc.transient`, cleans
  bootc build residue before `bootc container lint --fatal-warnings`, and
  qualifies rollback as unvalidated by the single-boot helper. SELinux
  `openi2pd_core_state_writes=false` lock/TUI-socket write contradiction is
  documented as pending correction/validation.
- Documented the Docker runtime's dedicated `i2pd` group/account, private
  `0700` data volume, root-owned read-only image configuration and
  `umask 077` entrypoint; OpenBSD's root-owned read-only
  `subscriptions.txt` sample and `_i2pd` `0700` state directory; and that
  static packages may omit AppArmor/SELinux policy as a pending decision.
- Expanded AGENTS packaging policy, the packaging/release/tooling/CI skills
  and references, TODO/ROADMAP/PROGRESS rows and the CI/regression
  inventories for the multi-distribution continuation. All changes are
  implemented by static analysis only; no local compile, package build,
  service start, VM, AppArmor/SELinux enforcing, lintian/autopkgtest,
  makepkg/pacman or workflow dispatch validation was performed. The
  historical 4.1.0 release and its validated artifacts remain unchanged.

### Packaging, SELinux and Homebrew (Implemented / static; pending manual CI)

- Added Fedora 44/45/Rawhide RPM packaging guidance and updated the `contrib/rpm`
  package split for `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and
  `i2pd-doc`. The recipe uses CMake/Ninja `%cmake`/`%cmake_build`/`%cmake_install`,
  `%autosetup`, RelWithDebInfo debuginfo/debugsource, unit-labeled `%check`
  tests, declarative sysusers/tmpfiles account and directory creation, no
  package-owned `/var` payload or symlinks, no imperative useradd and no service
  start on installation. Existing `i2pd` identifiers, paths and the
  `open-i2pd` journal identifier remain unchanged; `/etc/openi2pd` and similar
  renamed paths were not introduced.
- Documented Fedora Atomic (Silverblue, Kinoite, Sway/Budgie Atomic, CoreOS,
  Universal Blue, Secureblue) and `rpm-ostree`/`bootc` use: layered or baked
  RPMs, overrides/rebase/rollback, preserving `/etc` configuration and `/var`
  state, declarative service enablement and SELinux policy rebuild on
  deployment.
- Added the `contrib/selinux` `openi2pd` policy design and `i2pd-selinux`
  subpackage documentation: `openi2pd_t` core, `openi2pd_tui_t` TUI and worker
  domains for supervisor, log, router/data/torrent storage, network, signer
  and reseed verifier; per-role `/proc/self/attr/exec` transitions with
  `nnp_transition`; port types for HTTP, SOCKS, SAM, BOB, I2CP, I2PControl and
  SAM UDP; and booleans for unreserved ports, privileged ports, syslog, UPnP
  and legacy core state writes. The core still combines network and persistent
  writes by default, so this is not a claim of global privilege separation.
- Added documentation and tap guidance for the Linux-only
  `daviduhden/homebrew-openi2pd` formula: v4.1.0 release source asset build,
  Linux x86_64/arm64 CMake/Ninja dependencies, prefix `etc/i2pd`/`var` paths,
  `post_install_steps` configuration preservation, `brew services` user operation,
  `brew services stop` SIGTERM semantics, conflicts with the upstream core
  `i2pd` formula, and a prepared manual-only bottle workflow. macOS Apple
  Silicon/Intel remains unsupported; use the upstream formula there. No
  bottles are published or validated.
- Added the Packaging documentation section (Fedora RPM, Fedora Atomic and
  bootc, SELinux policy and Homebrew on Linux), updated installation,
  platform and dependency/build-system documentation, removed the stale
  "Fedora through 43" wording in favor of the unconditional Fedora
  Boost.JSON/URL guard, and recorded packaging dependencies for Fedora and
  Linux Homebrew. These changes are implemented statically and await manual CI
  validation; no Fedora repository, RPM assets or Homebrew bottles are
  published by this entry, and the 4.1.0 release history above is unchanged.

## 4.1.0 — 2026-12-23

A hardening and stability release on the 4.0.0 baseline. Product version
4.1.0 keeps I2P protocol 0.9.70, network ID 2, IPC protocol v6 and existing
wire and persisted formats; configuration keys and data paths remain
compatible. The pinned Java comparison target remains I2P Java 2.14.1
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`), with historical 2.13.0 and
2.14.0 provenance retained. See the [release notes](RELEASE.md) and the
[4.1.0 readiness register](docs/release/4.1.0-readiness.md). The release
was validated by the complete manual CI matrix and published from immutable
tag `v4.1.0` on commit `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`; the
register records the exact runs, artifacts, digests and retained limits.

### Transports, protocols and cryptography

- NTCP2 handshake ownership and validation, options/padding snapshots,
  initial deadlines, fail-state handling and proxy sequencing hardened.
- SSU2 handshake and session state, relay, PeerTest and HolePunch policy,
  signature handling and out-of-session behavior hardened within existing
  bounds.
- Post-Quantum key handling uses RAII backends and spans; identity,
  Ed25519/RedDSA, ratchet/tag and ML-KEM/X25519 failure paths fail closed.
  No new provider capability is advertised.
- netDb, RouterInfo and LeaseSet updates stage validation, expiration, key
  and option checks, lookup/store correlation and atomic persistence
  replacement more strictly.
- Reseed lifecycle and cancellation, bounded sources and bundles,
  address-book artifact staging/persistence and destination matching
  hardened.
- Tunnels, I2NP and garlic handling bound queue wakeups and batch ownership
  and tighten message/delivery validation and failure paths.
- Streaming and Datagram parsing, options, authenticated Datagram3
  promotion and tunnel inbound-queue handling hardened.
- SAM, I2CP and BOB command/framing/session lifecycle handling, independent
  directional I2CP burst limits, blinding-info validation and shutdown
  paths corrected.
- HTTP/SOCKS proxies and services received framing, header, limit and
  target/filter hardening, Gzip and URL decoding fixes, and clean proxy
  handoff teardown; clearnet/private-target and credential boundaries
  remain enforced.

### Process isolation and IPC

- Channel and endpoint registry handling, typed refusal correlation,
  configuration acknowledgment, cancellation and stale-reply handling
  hardened across POSIX and Windows channels.
- Worker identity and credential checks, startup descriptor handling,
  Linux/OpenBSD/Windows sandbox plumbing and OpenBSD imsg ownership
  corrected. These remain scoped roles, not global privilege separation.
- Packaging and service contracts were synchronized, including static
  Debian Pre-Depends, entrypoint handling and install metadata.

### I2PSnark, TUI, Android, localization, tools and build

- I2PSnark engine, creation, state and comment handling hardened; upload
  reads bind to the current resume claim, comment eviction and DHT/PEX,
  tunnel timer, storage-worker and RPC handling were corrected. I2P-only
  transport remains mandatory.
- Native TUI and daemon TUI IPC hardened: recycled command slots and
  restart sequence identity, protocol validation, IPC servers, terminal
  control sanitization and Windows pipe handling.
- Android native bridge, service lifecycle, control channel, SAF broker,
  dialogs, ratings, JUnit reports and Spanish plural forms were hardened.
  Java, AIDL and JNI packages moved to `dev.uhden.i2pd.router` while
  applicationId `dev.uhden.i2pd`, Intent vocabulary and the production
  signing certificate remain unchanged. versionName is `4.1.0`; arm64
  versionCode is `4010003` (from `4000003` in 4.0.0).
- Native en/es/ru/zh-Hans catalogs, plural handling, trusted-label
  harvesting and catalog validation were corrected; Android en/es/ru/zh-CN
  parity and plural arity checks were extended.
- Tool CLI validation, shared helpers, private key writes and regression
  coverage hardened. CMake capability probes, dependency propagation,
  helper assertions and bundled notices were corrected; workflow parsing,
  manual-only gates, sanitizer/Ninja evidence and Android probes were
  tightened.
- Windows COM network-state, tray-icon and service lifecycle fixes were
  applied. Requirement, security, architecture, testing, branding, user
  and release documentation were refreshed with updated regression
  inventories.

### Validation status

- Validated by CI on commit `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`
  with the complete manual matrix listed in the
  [4.1.0 readiness register](docs/release/4.1.0-readiness.md), including
  strict compiler lanes, platform tests, Android signing/UI, sanitizers,
  fuzzing, packaging, recovery soak, security/SBOM and agent checks. The
  historical 4.0.0 manual validation applies only to the 4.0.0 tag and is
  not evidence for 4.1.0.

## 4.0.0 — 2026-12-21

The first stable release under the openi2pd name. See the
[release notes](RELEASE.md) for installation, checksum verification,
requirements and known limitations, and the
[readiness register](docs/release/4.0.0-readiness.md) for validation
evidence and scope limits. The historical upstream and fork chronology
remains in [ChangeLog](ChangeLog).

### Router, transports and protocols

- C++23 native router with CMake/Ninja primary build and a POSIX Make
  front-end; no GNU Make requirement for the native build.
- NTCP2 and SSU2 over IPv4/IPv6, IPv6 path handling, hardened handshake
  bounds, PeerTest and relay validation, ACK/retransmission state,
  bounded fragment reassembly, and provider-capability gating for hybrid
  post-quantum modes (ML-KEM) with fail-closed X25519/Ed25519 probes.
- netDb cache and maintenance bounds, role-aware LeaseSet limits, atomic
  RouterInfo/profile persistence, bounded lookup budgets, signed SU3
  reseeding with trust-anchor validity checks, and address-book/subscription
  hardening including signed Proposal 112 entries in the explicit review
  queue.
- SAM 3.2/3.3, I2CP, Streaming and Datagram1/2/3 support with bounded
  framing, authentication/TLS/LISTEN_PROTOCOL/direction handling and
  compressed-input limits.
- Local HTTP and SOCKS proxies with HTTP Basic/Digest and SOCKS5
  authentication, clearnet target refusal, response-header stripping and
  bounded handshake/response deadlines; server-tunnel filtering,
  per-tunnel administration and non-blocking reseed.
- Bounded typed administration over local IPC for TUI and Android, with
  no browser administration console and no generic configuration writer.

### Process isolation and persistence

- Data-directory lock reserved before key creation; atomic no-follow
  persistence and startup/restart validation of identities and transport
  keys.
- Optional Linux logging, storage/data/torrent, direct SSU2/NTCP2,
  router-signer and reseed-verifier workers with Landlock, seccomp,
  capability and namespace controls; supervised log worker restart
  budgets.
- OpenBSD pledge/unveil worker policies with pre-created workers and
  inherited descriptors; Windows supervised local Named Pipe workers with
  token/Job Object restrictions; Android separate same-UID router,
  torrent-storage and SU3-verifier processes. These boundaries are not a
  claim of global privilege separation.

### TUI, I2PSnark and Android

- Native ncursesw POSIX TUI and Windows console/VT TUI using the local
  typed endpoint; no HTTP admin console.
- Native C++23 I2PSnark with torrent creation, magnets, tracker tiers,
  priorities, verification/resume, I2P-only DHT/PEX, optional
  comments/ratings and local moderation, plus delegated storage and
  Android SAF payload access.
- Android Java 25/Material 3 Views application with JNI, Binder/AIDL,
  SAF, bounded SAF provider recovery, four localized UI catalogs and
  production signing through the existing authorized release identity.

### Localization, tools and distribution

- English, Spanish, Russian and Simplified Chinese catalogs for native
  and Android UI with English fallback; Traditional Chinese falls back to
  English.
- Native tools, firewall renderer/router inspection, Perl `i2pdctl`, and
  CMake/Debian/RPM/OpenBSD/static/container/service packaging metadata.
- Release metadata and artifacts use product version 4.0.0 while keeping
  I2P protocol 0.9.70, network ID 2, IPC version 6 and persisted formats
  compatible. Release tags are immutable `vX.Y.Z` tags on `main`; no
  release branches are created.

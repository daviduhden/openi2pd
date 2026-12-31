<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Changelog.
-->

# Changelog

## Unreleased

### 4.2.0 release scope

- **Router and clients.** Advertise I2P 0.9.71, check reply tunnel IDs,
  persist blinded lookup data and correlate I2CP delivery receipts.
  Verify HTTPS subscriptions and recheck each pipelined HTTP request.
- **Operations.** Preview supported live changes, inspect Sybil reports
  and compare identity patterns in native interfaces. Upgrade daemon
  and workers together for IPC 8. Back up credentials before upgrading
  because I2PControl can migrate the legacy password on first use.
- **Torrents and Android.** Configure tunnel and peer rates, choose
  ordered tracker tiers and cancel brokered torrent creation. Use the
  existing application ID and a higher build code for in-place updates.
- **Distribution.** Prepare Debian 4.2.0-1, Fedora specs, OpenBSD port
  metadata and local Gentoo, Guix and Nix templates. Keep the published
  archive digest separate from temporary CI source archives.

See the [upgrade instructions and known limits](../../docs/releases/4.2.0.md).
Release validation and publication remain pending.

### Database routing and Android storage (Implemented / static)

- Reject invalid reply tunnels, bound LeaseSet store serialization
  and scrub queued encrypted lookup credentials on retirement.
- Keep ambiguous SAF selections unavailable until process restart
  and check document ownership before native reads, writes and closes.

### December 26 I2PTunnel and proxy parity continuation (Implemented / static; Pending CI compilation; Pending CI tests)

- Added token-owned persistent streaming acceptors and owner-scoped
  admission/HTTP/rejection policy published atomically with the acceptor,
  migrating I2PServerTunnel and SAM forwards to revoke only their own
  registration, clear stale/consumed policy and tokens, and preserve
  successor defaults and armed acceptors.
- Isolated explicit HTTP/SOCKS tunnel-section authentication from global
  proxy credentials/accounts (including literal dotted `auth.*` keys with
  Basic/Digest realm and failure delay), added bounded Java
  `ipmapping.<ip>=<domain>` SOCKS mappings without DNS, accepted Java tunnel
  type aliases, and replaced synchronous SOCKS upstream-success sends with
  deadline-bounded async writes and safe handoff, with POSIX loopback async
  regression paths.
- Added a prepared isolated Java 2.14.1/native I2PTunnel/proxy interop matrix
  covering six HTTP/TCP/proxy/client directions plus twelve negative
  loopback/private/documentation-clearnet controls, with a manual opt-in CI
  job, shell-syntax/static isolation pins and transient Java HTTP proxy
  identity. No workflow or test was executed locally.

### December 26 static parity and hardening continuation (Implemented / static; Pending CI compilation; Pending CI tests)

- Adapted reviewed upstream `7ef6f67f` (30-second monotonic pending inbound
  NEXT_KEY replacement with validate-before-mutate and timestamp clearing)
  and `a45a0000`/Java master `92abed93` (non-floodfill fresh cached
  floodfill RouterInfo replies) with deterministic tests; stable target
  remains Java 2.14.1.
- Added Windows `WindowsWorkerSupervisor::StartMonitor()` background monitor
  wiring and explicit `Admin` / Network `FdPassSend` capability rows while
  retaining the legacy core network+write gap.
- Added Android router-only JNI process-role admission with closed
  exemptions, shared no-new-privs/TSYNC seccomp installed before isolated
  SU3 crypto initialization, and SAF broker reuse of the sandbox helper.
- Added read-only native POP3 listing/header metadata (`Pop3Session`,
  `ListMailbox`), bounded CAPA/STAT/LIST/UIDL/TOP-to-RETR handling,
  sanitized MIME headers and inert attachment descriptors; no DELE, HTML,
  resource fetch, attachment disk write or retained credentials.
- Indexed pending LeaseSet lookups in main NetDb with bounded generations,
  deadlines, replay fences and RAR/RAP receipt classification; added I2CP
  bounded GetDate version tracking, Java VersionComparator and legacy
  type-21 vs type-37 LeaseSet request selection.
- Persisted BlindCache through private artifact kind 17/class 24
  (`router.blindcache.dat`, 64 KiB, `BLC0` ENOENT marker) with revisioned
  fail-closed codec, Start-only load, damage write suppression, coalesced
  maintenance writes outside the cache lock and no Stop/destructor write.
- Added bounded SSU2 firewall keepalive policy/timer with non-activity
  padding pings that preserve idle termination.
- Added per-tunnel layered torrent shaping (`torrentdownloadkib`,
  `torrentuploadkib`, `peerdownloadkib`, `peeruploadkib`), opt-in ordered
  BEP 12 tracker policy and public open-tracker selection, bounded <=36
  tracker-to-local-DHT seeding, and an AIMD peer request pipeline within
  the native 8..24 negotiated ceiling.
- Brokerized Android SAF torrent creation through AIDL v5 bounded creation
  jobs (owner/generation/control/token binding, chunked results, separate
  deadline/stall fences, no replay or process retirement) and added the
  closed SAF v3 tiered envelope, flat/`tier:URL` UI and tiered JNI builder.
- Added local Gentoo/Portage, Nix/NixOS and GNU Guix packaging templates,
  Windows packaging contract documentation and blocked FreeBSD/macOS
  portability records with expanded compile-free checkers and mutation
  tests; no fabricated hashes, manifests, lockfiles or downloads.
- Corrected static audit findings in mail MIME qualification, NetDb
  duplicate-order testing, identity visual matcher forms and focused MSVC
  Sybil coverage; synchronized AGENTS/skills/.agents/audits/feature-parity/tracking and
  `check-control-security.cmake` source contracts. All changes remain
  Implemented / static, Pending CI compilation and Pending CI tests; no
  compiler, test runner, package manager or workflow was executed, and push
  remains pending while remote CodeQL default setup is configured.

### Functional parity completion and hardening (Implemented / static; Pending CI compilation; Pending CI tests)

- Added the native versioned I2PControl credential artifact
  (`openi2pd-i2pcontrol-v1`, PBKDF2-HMAC-SHA256 with fresh salted,
  bounded iterations and constant-time verification), legacy plaintext
  migration only while absent, token invalidation, `SettingsSaved`
  reporting, fail-closed ambiguous-write locking, and delegated artifact
  kind 14/private-input class 21 with the `I2P0` absence marker. It is
  deliberately not byte-compatible with Java bcrypt. Disabled default
  credentials still require loopback or peer-authenticated local sockets.
- Made address-book HTTPS subscription fetching verify TLS 1.2+ with
  system trust plus optional bounded `certificates/ssl` anchors, SNI and
  hostname checks, and at most five I2P-only redirects without HTTPS
  downgrade or cross-host metadata leakage; no CRL processing is done
  and Java 2.14.1 itself does not perform verified `.i2p` HTTPS.
- Implemented I2CP delivery-status parity: full status table 0..23,
  `reliability=none` suppression, bounded 256-entry pending delivery
  table with CSPRNG tokens and generation/nonce fencing, ElGamal and
  ECIES/ratchet ACK correlation, local/loopback statuses, single
  terminal settlement and timeout, and publication-token separation.
- Added typed live configuration `CONFIG-PREVIEW`/`ADMIN CONFIG-APPLY`
  with 30-second single-use CSPRNG tickets bound to queue generation,
  live revision and observed value, `live`/`restart-required` actions,
  delegation only to existing typed bandwidth/share/notransit/loglevel
  handlers, noop for unchanged values, and no generic config writer.
- Added `SecureBytes` full-capacity secret cleansing for B33 offline
  keys, identity private keys, local encryption keys, destination
  lease-set secrets and streaming blinding auth secrets, with documented
  residual compatibility string/vector holders.
- Completed I2PSnark bounded parity: HTTP tracker connect/body-inactivity
  phases and BEP 15 retransmission/backoff budgets, stable transaction
  payloads, distinct Java 1,638,400-byte BEP 9 peer metadata ceiling
  (local metainfo remains 8 MiB), disk-plan/service-commit split for
  `TorrentsTunnel::InitTorrentFiles`, and Android private-root
  `TORRENT-CREATE-V1` options plus `TORRENT-CREATE-CANCEL` UI with
  localized strings.
- Implemented HTTP server-tunnel keep-alive/pipelined second-request
  policy with per-request policy/header evaluation, strict framing,
  bounded pipeline and request caps, phase deadlines and no raw
  forwarding of coalesced bytes.
- Added Streaming per-destination/session access-list, blacklist,
  immutable startup blacklist and `limitAction` options with silent
  access denials, bounded Java peer-token parsing and per-port overrides.
- Guarded ratchet inbound NEXT_KEY with current/pending tagset tracking,
  a 128 consumed-tag floor, first-authenticated-tag promotion, weak
  references and 30-second non-extending previous-tagset expiry.
- Extended IPC to protocol 7 with descriptor-free fixed-router-file reads
  (types 46/47, fixed ids, 32 KiB cap, generation echo, scrubbed
  failure/absence, fail-closed delegated-storage reader guards and
  bounded signer worker retirement/disown/signature cleansing).
- Aligned reviewed Java master reseed anchors/default source
  (`operator@tidepeers.org`, renewed `creativecowpat@mail.i2p`,
  `https://reseed.tidepeers.org/` and OpenBSD PLIST), clamped tunnel
  quantities to 1..16, keyed Yggdrasil `0200::/7` NTCP2 admission peers
  by `/128`, and made SSU2 endpoint substitution use a non-creating
  profile snapshot. Upstream `openssl` `af5ec421..711b026c` was reviewed
  with `528eb669` already implemented; stable target remains Java 2.14.1.
- Prepared new regressions `test-i2pcontrol-credential`,
  `test-addressbook-subscription-tls`,
  `test-addressbook-subscription-redirects`,
  `test-i2ptunnel-server-http`, `test-secure-bytes`,
  `test-tui-live-config` and `test-i2cp-delivery-status`, plus extended
  protocol/storage/ratchet/streaming/torrent/address-book/TUI/Android
  tests and `check-control-security.cmake` source-contract pins, and
  synchronized parity/tracking registers. All items are Implemented /
  static, Pending CI compilation and Pending CI tests; no compiler,
  CTest, sanitizer, Gradle/device, Java peer, package or workflow ran for
  this worktree, and the historical 4.1.0 release remains unchanged.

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
2.14.0 provenance retained. See the [release notes](../../RELEASE.md) and the
[4.1.0 readiness register](../../docs/release/4.1.0-readiness.md). The release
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
  [4.1.0 readiness register](../../docs/release/4.1.0-readiness.md), including
  strict compiler lanes, platform tests, Android signing/UI, sanitizers,
  fuzzing, packaging, recovery soak, security/SBOM and agent checks. The
  historical 4.0.0 manual validation applies only to the 4.0.0 tag and is
  not evidence for 4.1.0.

## 4.0.0 — 2026-12-21

The first stable release under the openi2pd name. See the
[release notes](../../RELEASE.md) for installation, checksum verification,
requirements and known limitations, and the
[readiness register](../../docs/release/4.0.0-readiness.md) for validation
evidence and scope limits. The historical upstream and fork chronology
remains in [ChangeLog](../../ChangeLog).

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

## Unreleased static parity continuation (December 25b)

- Added bounded deterministic native Sybil analysis, daemon scheduler,
  typed `SYBIL`/`ADMIN SYBIL-RUN [ALL]`, `sybil.*` options, opt-in timed
  memory-only hash bans and TUI summary/confirmation (`PROP-2002`, static;
  profile persistence and Android UI pending).
- Added bounded client destination negative cache and I2CP unsupported
  LeaseSet/bad-destination classification (`PROP-2007`, static).
- Added typed runtime `ADMIN SERVICE-SET` lifecycle for SAM, BOB, I2CP and
  I2PControl with additive `runtime.service` rows and TUI toggle
  (`PROP-2019`, static; Android UI pending).
- Added pure deterministic Identicon/RandomArt renderers with MIT/OpenSSH
  provenance and legal notice updates (`PROP-2026`, static; UI surfaces
  pending).
- Fixed BEP 10 field string lifetime, registered streaming fixture
  cleanup, Windows missing-parent credential absence and stale tracker
  timer retirement.
- All items remain Implemented / static, Pending CI compilation and Pending
  CI tests until the full manual matrix passes on the corrected revision.

## Unreleased static parity continuation (December 25d)

- Adopted upstream `e44dd08` as a 10-second linearly decaying peer
  transfer rate with actual block-length accounting, overflow-safe helpers
  and monotonic timestamp guards (`PROP-2069`, static).
- Added automatic torrent creation dates and bounded optional
  comment/created-by through `TORRENT-CREATE-V2` strict lowercase hex,
  preserving V1 compatibility and wiring TUI advanced creation, Android
  private-root V2 and SAF/JNI metadata (`PROP-2015`, static; optional
  web-seed creation residual).
- Added bounded peer-profile first-heard/24-hour lookup counters and
  floodfill Sybil score points plus timed exact literal-address bans
  enforced across transport/NTCP2/SSU2/netDb without DNS or hostname
  blocking (`PROP-2002` partial, static).
- Added generation-fenced I2CP local LeaseSet request receipts, a
  five-failure exponential retry ladder, unchanged-lease suppression and
  Java LS1/LS2 timestamp fudge (`PROP-2006` partial, static).
- Added bounded address-book merge-conflict sidecar persistence,
  revision-fenced adopt/dismiss authority, typed `ADDRESS-CONFLICTS` /
  `ADMIN ADDRESS-CONFLICT-*` IPC and TUI Destinations reconciliation
  (`PROP-2024` partial, static; Android view pending).
- Added the bounded memory-only BlindCache core module with explicit UTC
  rollover, deterministic eviction and `SecureBytes` secret/auth storage
  (`PROP-2005` partial, static; NetDb/Destination/I2CP integration and
  persistence pending).
- Added supervisor approval/interoperability topic documentation,
  pending-validation/validation-matrix/regression-history indexes, owning
  skill updates and static security/source contract pins.
- All items remain Implemented / partially implemented static, Pending
  CI compilation and Pending CI tests until the manual matrix passes on
  the published revision.

- Integrated the bounded memory-only blind-data cache across NetDb,
  Destination and I2CP for shared BlindingInfo storage, lazy UTC
  rollover/prune, cached encrypted LeaseSet2 decryption into inner
  destination entries, FLAG_BLINDED mappings and destination-hash send
  forwarding (`PROP-2005` partial, static; b33 default entries and
  cached-destination HostReply shortcut wired; Java `router.blindcache.dat`
  persistence and empty-secret marker residual).

### December 25e static continuation (Implemented / static; Pending CI compilation; Pending CI tests)

- Added optional BEP 19 torrent creation web seeds through
  `TORRENT-CREATE-V3`, TUI V3 fields, Android V3 and SAF v1/v2 metadata
  envelopes, and the extended JNI `buildTorrentMetadata` builder.
- Exposed address-book conflict review and confirmed adopt/keep actions in
  Android with a closed review allowlist, revision fencing, all-or-nothing
  snapshot parsing and four localized catalogs.
- Preserved explicit empty `FLAG_SECRET` markers fail-closed and wire
  blind types, and added a pure bounded Java `router.blindcache.dat`
  codec with `StateRevision`; artifact lifecycle wiring remains pending.
- Added immutable LeaseSet receipt metadata, RAP-only lookup answers,
  RAR-preserving cache caps, encrypted inner all-false receipts, a
  750-entry destination cap and duplicate/older pending completion
  recovery; added the future-master non-floodfill RouterInfo lookup gate.
- Added bounded Java-compatible Sybil gzip report and blocklist persistence,
  protocol v8 report listing (types 48/49), artifact kinds 15/16 and
  private classes 22/23, and opt-in daemon persistence/retention/load/
  merge controls with stop-gated callbacks and fail-closed artifact I/O.
- Added read-only TUI and Android identity visual aids (`IDENTITY-ART` /
  `IDENTITY-ICON`) with fixed-width RandomArt, Canvas Identicon rendering,
  trust wording, fallback states and four localized catalogs.
- Synchronized `AGENTS.md`, IPC/process-capability/configuration/TUI/torrent/
  interoperability docs, parity registers and owning skills; protocol
  version is now 8. No dynamic validation exists for these changes.

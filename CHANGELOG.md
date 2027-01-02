<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Changelog.
-->

# Changelog

## 4.3.1 — 2027-01-01

- **Display name.** Use the exact visible product name `OpenI2Pd` across
  CLI/TUI/mail/IRC/Windows text, terminal marks, accessible SVG titles,
  manual pages, desktop/AppStream entries, PE metadata, installer labels,
  Android labels and all four localized catalogs/Fastlane metadata, service
  descriptions and current documentation while preserving lowercase
  technical identifiers, executables, package/artifact/path/URL names,
  services, IPC/protocol formats, Android IDs/actions/storage/signing, the
  legacy `open-i2pd` token and historical records. Canonical vector wordmark
  artwork and `logo-original.png` remain unchanged.
- **Version and packaging metadata.** Advance product, Android, manual,
  `i2pdctl`, Windows resource source and distribution recipes to 4.3.1;
  Android uses `versionName "4.3.1"`, base `versionCode 4030100` with
  arm64-v8a `4030103`, x86_64 `4030104` and universal `4030105`. Keep
  Arch/Artix/Homebrew/RPM source pins on the verified 4.3.0 archive until
  the post-publication metadata write uses the real 4.3.1 digest, and
  update the release-preparation recovery baseline to v4.3.0.
- **Validation maintenance since 4.3.0.** Include the post-4.3.0
  deterministic visual/Android device/Windows PE validation workflows,
  tests and script fixes, optional packaging validation-lane prerequisite
  fixes and Android shortcut device-test corrections. Extend
  `validation.yml` `visual-assets` to render the canonical GitHub social
  preview SVG to a 1280×640 PNG artifact in Actions for manual upload.
  Restore GitHub-managed CodeQL default setup scanning for `actions`,
  `c-cpp`, `go`, `java-kotlin` and `ruby` (default query suite) while
  repository-owned workflows remain manual-only. Correct the validator
  regexes for Perl::Critic, replace the `std::fclose` deleter template in
  `irc/Otr.cpp` to remove the GCC `-Wignored-attributes` warning, and
  rename the IMAP mailbox quoting helper to `QuoteImapFolder` to resolve
  the CodeQL mailbox-name heuristic alert without suppression. No I2P
  0.9.71/network 2/worker IPC 8/TUI protocol 1/ABI or dependency floor
  changes.

## 4.3.0 — 2027-01-01

- **Native Unix applications.** Add optional `i2pd-mail` (POP3, read-only
  IMAP, SMTP, MIME attachments, saved plain drafts, per-account contacts,
  multi-term search and interrupted-staging recovery, plus optional
  OpenPGP) and `i2pd-irc` (multi-network IRCv3/CAP/NAMES, `cap-notify`,
  `message-tags`, reconnect and optional OTRv3 with shared-secret SMP).
  Both stay opt-in build profiles; NickServ/ChanServ password commands
  remain blocked by the workspace privacy policy.
- **Windows optional source paths.** Add shared private-storage, console,
  local-socket, credential and capability adapters plus opt-in native
  Windows mail/IRC paths, a bounded eight-client TUI pipe pool, and
  experimental ReactOS/FreeDOS fail-closed gates. Windows optional
  clients are statically reviewed only, are not staged by the Windows
  release helper, and require manual Windows validation.
- **Terminal workspace.** Extend the TUI with split/zoom details,
  command palette, semantic commands with panel ownership and direct
  shortcut hints, search/filter/sort, bookmarks, themes (`contrast` and
  `terminal` alongside `light`/`dark`/`mono`), `NO_COLOR` text cues,
  compact and accessible layouts, privacy screen, custom preferences and
  Default, Vi and Emacs profiles. Wipe line-editor fields and
  undo/redo/kill-ring histories on field close and secret/public
  transitions. Add `--query`, `--apply`, `--json` and
  `--watch-progress` CLI modes.
- **Android.** Modernize to Material 3 Expressive adaptive views,
  canonical high-contrast/OLED overlays and surface-container tokens,
  static launcher shortcuts (Home, Torrents, Mail, IRC, Settings)
  localized in all four catalogs, live traffic history, appearance
  controls, optional mail/IRC screens, resilient off-thread autostart
  settings, SAF improvements and localized Fastlane store metadata for
  the four UI locales while retaining Java 25, the existing application
  ID and production signing identity. Default router data to app-internal
  storage with one-time validated bounded legacy-external migration,
  cleanup-pending/fail-closed status, port `auto`/leading-zero
  normalization, worker write recovery and local-ZIP reseed guidance.
  Version name 4.3.0, base version code 4030000. Bundled IRC and Telegram
  tunnel examples stay commented out until the operator reviews and
  enables them. Device, migration, icon and shortcut validation remain
  pending.
- **Router and protocols.** Start pre-registered destination listeners,
  preserve direct-garlic netDb authority and non-floodfill go-away
  replies, reject nested garlic cloves, apply targeted ROUTER/TUNNEL
  clove allowlists/origin-aware forwarding, cap DatabaseLookup exclusions
  and search referrals, answer eligible fresh cached RouterInfo lookups,
  parse reply key `0x12` fail-closed, select all valid RouterInfo
  candidates while excluding embedded-IPv4 and Yggdrasil SSU2 entries,
  and harden SSU2 proxy/provider failures, blinded lookups, Streaming
  windows/ACKs/options, Datagram2/3 UTF-16 option ordering, SAM options,
  bounded asynchronous SAM/BOB local hostname resolution and tunnel
  reload bounds.
- **Proxy, address book and configuration interoperability.** Align HTTP
  proxy reserved `proxy.i2p` fixed non-mutating replies, single-label
  clearnet refusal, b32 502/504/400 mapping, missing-outproxy 503 and
  supercookie `Set-Cookie` stripping with Java. Require canonical
  signatures for ordinary property-bearing address-book entries and
  persist verified properties as bounded `#prop` comment rows without
  granting them authority. Import Java 2.14.1 tunnel field/`option.*`
  aliases fail-closed, including private-exclusive `delayOpen`, supported
  `useSSL` mappings, proxy auth/outproxy and inert DCC/residual options.
  Accept DSA-SHA1 SU3 reseed signatures where the provider permits them.
  These are static adaptations; mixed Java validation remains pending.
- **Isolation and stability.** Expand Linux/OpenBSD/Windows/FreeBSD
  sandbox, IPC, credential and worker hardening; fail closed on policy-
  only Windows roles; add opt-in delegated Linux cgroup v2 limits and
  optional supervisor network namespace; handle Windows desktop
  `WM_QUERYENDSESSION`/ordered committed `WM_ENDSESSION` shutdown; validate
  and preserve pre-provisioned I2PControl TLS leaves; harden I2PControl
  HTTP Host/JSON-RPC params, IDs, envelopes, required operands and
  conflicting settings; cleanse transient payloads and mail/TUI owned
  memories; add PIE/RELRO/noexec checks and an independent LeakSanitizer
  lane.
- **BitTorrent and RPC.** Preview legacy I2PSnark topics, rank rare
  pieces within priorities, batch initial tracker jitter, revoke the
  upload slot on a full queue, stabilize `torrent-get` table output and
  UTF-8 paths, report real privacy/creation-date/peer-origin fields,
  reject unsupported `torrent-set` keys atomically, preserve
  never-announced tracker stats and gate RPC/facade actions on the admin
  settings load. Static Snark interoperability checks now pin
  scenario-row parsing, helper/Java isolation expectations and
  creator-recorded piece-size distinctions without claiming a live
  transfer result.
- **Branding, accessibility and presentation.** Add high-contrast
  wordmark/symbol variants, canonical application icons sharing the navy
  plate and additive badge geometry, 48-icon scalable/monochrome semantic
  families, canonical light/dark/high-contrast/OLED color theme sets and
  documentation typography CSS. Embed canonical terminal brand marks and
  `NO_COLOR`/theme behavior in the TUI, localize Android launcher
  shortcuts and AppStream metadata for all four UI languages, attach
  Windows per-executable VERSIONINFO resources with conditional
  installer shortcuts/icon fallbacks, and correct artwork attribution.
  Static validators and prepared tests do not establish rendered,
  visual, icon or device verification; those remain pending.
- **Platform and packaging.** Update Debian/Fedora/RPM/OpenBSD recipes
  and local Gentoo/Guix/Nix templates for 4.3.0, including the NixOS
  exit-75 restart contract and canonical service hardening. Install
  localized AppStream metadata with the TUI component and add only
  `ca-certificates`/`logrotate` recommendations to static package
  metadata without optional client/provider dependencies. Keep
  Arch/Artix stable recipes, the Linux Homebrew formula and the RPM
  source checksum pinned to the verified 4.2.0 archive until the
  published 4.3.0 archive and post-publication metadata update are
  verified. Keep manual-only CI approval guards, four UI languages and
  experimental Unix port evidence separate.

- Independent static audit follow-up: derive torrent RPC file lists without
  filesystem I/O and omit fabricated tracker telemetry; ignore the comment
  filter hint and align 2005 timestamp floors; evict bounded DHT peers with
  a protected local slot; default torrent files to 2000 and peers to 24,
  with configurable `maxfilespertorrent` and verification-pending discovery
  gates; harden Android SAF cancellation/length and UI lifecycle/accessibility;
  correct HTTP/SOCKS canonical IPv6/embedded forms, SAM pipelined resolution,
  SSU2/LeaseSet2/NTCP2/OTR protocol edges, directory durability, TUI status/
  i18n and packaging/Windows/upstream static contracts. REG-0465–REG-0480,
  VALIDATION-4508; all runtime/device evidence remains pending.
- Start destinations whose streaming listeners were registered before
  startup, so LeaseSet publication and per-port listeners become active.
- Accept a valid final address-book origin line without a trailing newline
  instead of disabling name resolution.
- Bind direct-garlic netDb lookups and search replies to the authenticated
  outer peer, restore non-floodfill go-away RouterInfo replies, and keep
  hidden and own-key stores excluded.
- Handle CSPRNG failures in SSU2 retry, peer-test and hole-punch paths and in
  tunnel tests without aborting unrelated received packets.
- Reject fields belonging to another administrative verb in TUI receipts;
  keep Android autostart usable during configuration loading or failure.
- Enforce one 32-part PGP/MIME tree limit including the signature leaf.
- Pin the Windows data directory for direct private reads, reject `..` in
  worker log paths and account for missing tracker datagram receivers.
- Include hidden files except `.git` in experimental Unix port archives and
  register the new TUI and worker shell checks in CI inventories.
- Save explicit plain mail drafts in a private Unix directory with
  `--drafts`. Restoring a saved copy requires a delivery check before
  another submission.
- Keep unreadable tunnel identities intact. A disabled BitTorrent
  service no longer needs to open a destination or RPC listener.
- Honor authorized stop requests in the Windows desktop and service
  loops. Keep desktop notifications independent of diagnostic text.
  The desktop and installer include translated labels.
- Keep shared transport keys read-only during simultaneous handshakes
  and clear temporary provider output on early returns.
- Apply IRC capability and roster changes to the intended connection.
  Ignore replies that began before the client finished its request.
- Extend optional native hardening and provide a separate LeakSanitizer
  build for supported Unix development systems.
- Fix the I2PControl credential test certificate fixture to use an owned
  subject name and set both subject and issuer; extend SAM AUTH rejection
  coverage to check fixed errors without credential echo; tighten Snark
  scenario-row and helper/Java isolation checks. These are prepared test
  sources and static checks only.

- Apply the tunnel reload limits at startup. Check the main file and
  all `.conf` fragments before use and recover readable sections from
  the same input after a startup syntax error. Review the
  [tunnel limits](docs/user-guide/tunnels.md) before upgrading.
- Reject malformed or incomplete RouterInfo snapshots. Limit firewall
  output to selected published endpoints and report invalid inputs by
  position. Inspect the [address policy](docs/tools/routerinfo.md)
  before using saved output.
- Add opt-in source builds for FreeBSD, NetBSD and macOS. Their
  [service templates](docs/service-management.md#experimental-unix-services)
  remain outside installation. FreeBSD can delegate two storage roles
  to Capsicum workers. Native platform testing is pending.

- Hold the router directory lock during initialization, cleanup and
  final writes in both daemon and embedded use. Report configuration
  failures to embedding hosts and support argument slices in Go.
- Handle numeric IPv4 and IPv6 SOCKS5 relays for SSU2. Discard packets
  from retired associations and avoid advertising direct proxy routes.
- Keep restrictive referral paths and choose the floodfill's encryption
  type for tunneled router lookups.

- Reject unresolved route restrictions at startup and incompatible peer
  options during session creation. Check existing settings before upgrading.
- Preserve tunnel routing for queued exploratory referrals and align SAM
  numeric version bounds with the Java bridge.
- Preview legacy I2PSnark topics in the terminal and Android app. Rank new
  pieces by rarity within the selected file priority.
- Preserve later Streaming packets while waiting for missing data, bound
  receive windows and retire superseded acknowledgment timers. Stopping a
  subscription leaves other clients' destination requests active.
- Keep blinded lookups on the original UTC date across retries. Reject
  replies after a destination restart or a change to the required grant.
- Distinguish an empty router cache from an incomplete directory scan.
  Protect existing peer profiles and address book bindings after failed
  storage reads. Restore address book metadata and entries together.

See the [release notes](docs/releases/4.3.0.md) for upgrade instructions,
checksum verification and known limits. Published 2027-01-01 as
stable/latest from signed annotated tag `v4.3.0` (object
`f10597a4aa577bb576b607ceaa308306e1ce0616`) on validated main commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; all 18 required manual
workflows passed on that commit and all 104 public assets were verified.
Residual manual visual/PE-resource/installer, device-only Android and
optional-lane checks remain pending and are not claimed as runtime evidence.

## 4.2.0 — 2026-12-27

- **Proxy connections.** Handle long SOCKS5 bound names without
  consuming application data. Reject invalid versions and reserved
  fields. Keep one deadline through the upstream success reply.
- **Traffic limits.** Check numeric bandwidth settings before scaling,
  preserve wide transit limits and compute congestion without 32-bit
  multiplication overflow. Invalid nonempty rates fall back to class L.
  Limit transit tunnel offers to the remaining shared bandwidth.
- **Interface guidance.** Describe TUI administrative access in daemon help
  and direct Android users to refresh unavailable torrent sessions
  before checking startup and storage logs.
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
- **Distribution.** Ship Debian-family, Fedora, Arch and Artix packages,
  Linux and OpenBSD archives, Windows ZIP and the signed Android arm64 APK.
  Gentoo, Guix and Nix templates remain experimental.

See the [upgrade instructions and known limits](docs/releases/4.2.0.md).
The [release](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0)
uses signed tag `v4.2.0` at `083c2f2357a6ffb9a871787410053f7f80e20a60`.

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

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd 4.3.0

**Published 2027-01-01.** These notes describe the changes since
[4.2.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0).
The signed annotated tag `v4.3.0` (object
`f10597a4aa577bb576b607ceaa308306e1ce0616`) points to commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. The
[release checklist](docs/releases/RELEASE-CHECKLIST.md) tracks acceptance;
run links, artifact checksums and remaining manual validation limits are
recorded below.

## Highlights

openi2pd 4.3.0 adds optional native Unix mail and IRC clients, a wider
terminal workspace with Default, Vi and Emacs profiles, an Android
Material 3 Expressive interface with static launcher shortcuts and
internal-first storage migration, a refreshed branding and accessibility
system, and broader platform isolation, interoperability and stability
hardening. Existing configuration, identity, data directories and
persisted formats remain compatible subject to the validation caveats
below.

## Optional Unix applications

- `i2pd-mail` provides POP3 and read-only IMAP inbox access plus SMTP
  submission over local I2P tunnels, with MIME attachments, bounded
  folders, saved-draft selection, interrupted-staging recovery and
  per-account contacts. Inbox and draft filters accept multiple terms.
  Drafts stay locked until an explicit delivery check; optional OpenPGP
  uses GPGME when built with provider support. Zero-byte messages and
  empty subject/body are valid, safe RFC 2231 filename continuations are
  display-only, and moving or discarding a message wipes owned metadata,
  body, attachment labels/bytes and protected MIME images (memory
  hygiene, not secure erasure of drafts, exports, scrollback or sent
  copies).
- `i2pd-irc` provides multi-network IRC with capability and roster
  handling, IRCv3 `cap-notify`/`message-tags`, reconnect and protected
  profiles. Optional OTRv3 uses libotr when enabled, supports shared-secret
  SMP verification and never silently falls back to plaintext when
  encryption is required. NickServ/ChanServ identification stays blocked
  because passwords and authentication commands are not entered or logged
  through the IRC workspace.
- Both clients remain opt-in CMake and packaging profiles
  (`I2PD_BUILD_MAIL`, `I2PD_BUILD_IRC`, `I2PD_WITH_OPENPGP`,
  `I2PD_WITH_OTR`). Installations without those providers keep the
  router and default packages usable.
- On Android, optional mail and IRC screens connect to the same router
  control surface. IRC uses an isolated service for its network session.

## Router and I2P compatibility

The router advertises I2P version 0.9.71 on network 2. The comparison
target remains I2P Java 2.14.1 at
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. Internal worker IPC remains
version 8 and the TUI protocol remains version 1.

For new tunnels connecting to Java 2.14.1 Streaming, keep the default
256-byte destination encryption key field (`cryptotype=0`). Java's
Streaming signature check fails with a 32-byte type-4 identity key;
LeaseSet2 encryption may still use X25519. Keep existing keys intact
because changing a destination identity changes its address.

- Destination listeners registered before startup now activate the
  LeaseSet service and port listeners once. Failed starts preserve
  caller-owned listeners and allow a retry.
- Direct-garlic netDb lookups and store replies retain the authenticated
  outer sender; non-floodfill go-away replies are restored after
  structural DatabaseStore validation. Nested garlic cloves are rejected
  across clove delivery paths as a documented hardening divergence from
  Java.
- SSU2 proxy association, reply source checks, shutdown ordering and
  provider-failure handling were tightened. Tunnel-test preparation and
  received-packet batch flushing fail closed without aborting unrelated
  work.
- Blinded lookups retain the original UTC date and revalidate grants
  across retries. Streaming preserves later packets while waiting for
  missing data, bounds windows and retires superseded acknowledgements.
- SAM validates peer options and version bounds, logs the actual bound
  TCP endpoint after port-0 resolution, and resolves local UDP forward
  `HOST` names asynchronously with a bounded deadline while still rejecting
  I2P destination names. BOB resolves `inhost`/`outhost` hostnames
  asynchronously on the channel executor with the same I2P-name refusal.
- HTTP proxy local handling follows Java target policy: reserved
  `proxy.i2p` returns fixed non-mutating 200/409/400/404 replies and refuses
  CONNECT, single-label clearnet names are refused before resolution,
  failed b32 lookups map to 502/504/400, a missing outproxy returns 503,
  and `Set-Cookie` supercookies scoped to `i2p`, `b32.i2p`, `i2p.alt` or
  `b32.i2p.alt` are stripped. The fixed non-mutating helper replies are a
  documented divergence; the tightened mixed proxy probe passed in the 4.3.0
Linux run `53074756065` with OpenSSL 3 and 4.
- Targeted ROUTER/TUNNEL clove dispatch uses Java's stricter allowlist and
  origin-aware forwarding with bounded expiry extension; nested garlic
  remains rejected in every path. DatabaseLookup accepts 0-512 excluded
  hashes and fails closed above that bound, search replies cap referrals
  at three, ordinary routers may answer fresh cached RouterInfo within the
  one-hour delay, and reply key `0x12` is parsed structurally but remains
  parse-only, fails closed without an encrypted reply and never falls back
  to cleartext.
- RouterInfo retains all bounded valid address candidates and skips
  IPv4-mapped/embedded-IPv4 IPv6 literals for transport selection;
  Yggdrasil SSU2 entries remain diagnostic-only and never selectable.
  These adapt Java post-2.14.1 `ad5c5e91` statically while the stable
  comparison target remains Java 2.14.1, where the 4.3.0 mixed exchange
  passed; mixed validation against `ad5c5e91` remains pending.
- Ordinary property-bearing address-book entries, including `date`/
  `expires` metadata, now require the canonical Java signature before
  merge or conflict counting. Verified properties use UTF-16 code-unit
  ordering, per-key 255-byte/per-value 4096-byte bounds and a native 8 KiB
  line bound, persist as bounded backward-compatible `#prop` comment rows
  in `entry-sources.txt`, and never drive actions, origin, tombstones,
  trust or export authority. Custom storages may keep them in memory only.
- Datagram2/3 option mappings must be complete, duplicate-free and strictly
  ordered by Java UTF-16 comparison (zero-length mappings are valid);
  Datagram1 rejects non-empty options, and outgoing mappings use the same
  order. Streaming SYN without `MAX_PACKET_SIZE` defaults the peer limit to
  1730 bytes; configured destination message sizes below 512 clamp to 512
  and values above 1812 are rejected.
- Java 2.14.1 `tunnels.conf` field and `option.*` spellings are normalized
  fail-closed before tunnel construction, including `interface`,
  `listenPort`, target fields, proxy auth/outproxy, signature options,
  `useSSL`, compression, per-port and HTTP/post/keepalive options.
  Conflicting aliases and malformed mapped values reject without echoing
  values; `delayOpen=true` is limited to exclusive private TCP/IRC client
  destinations with deferred pool/keepalive lifecycle, unsupported
  `useSSL=true`/proxy combinations fail closed, DCC opt-in stays inert,
  and residual unmapped options cannot open direct paths. This is static
  parser configuration import only; mixed native/Java runtime migration
  and validation remain pending.
- SU3 reseed verification accepts canonical DSA-SHA1 signatures and
  certificates where the provider permits SHA-1/DSA, failing closed when
  the provider refuses them; existing RSA, ECDSA and Ed25519/RedDSA paths
  remain intact.

## Security, isolation and reliability

- Linux worker hardening includes PIE/RELRO/noexec build checks, admin
  filesystem-read confinement, credential and IPC validation, and an
  independent LeakSanitizer configuration.
- Windows private reads pin every ancestor directory handle. Spawn
  requires absolute executable paths without NUL or device ambiguity;
  policy-only Network, Crypto and Admin roles fail before profile,
  pipe or process creation. Accepted worker pipes verify the expected
  AppContainer SID and privilege class when a container policy is
  supplied; AppContainer/LPAC worker token creation remains unavailable
  and refuses before spawn, and AppContainer path grants refuse reparse
  points.
- OpenBSD retains pledge/unveil and LibreSSL support; imsg local copies
  and decoded payloads are cleansed on error paths. FreeBSD Capsicum
  storage workers and experimental NetBSD/macOS source builds remain
  opt-in.
- Shared transport handshakes keep key material read-only; temporary
  provider output and private buffers are cleansed on early returns and
  failures. PGP/MIME enforces one shared 32-part tree budget including
  the signature leaf.
- TUI receipts validate the closed field set for each administrative
  verb, including accepted and error replies, and timeout-accepted
  replies omit unapplied state fields.
- Startup directory locking, tunnel configuration byte/section limits
  and untrusted parser bounds fail closed. Keep backups before changing
  tunnel files or upgrading mixed-version workers.
- Linux supervisor startup now requests an optional empty network
  namespace best-effort in the privileged pre-exec child (retried after
  exec). Delegated cgroup v2 limits are opt-in only through
  `OPENI2PD_PRIVSEP_CGROUP`, `_MEMORY_MAX` and `_PIDS_MAX`: all-unset
  disables wiring, any present value (including empty) must be complete
  and valid for an absolute non-root cgroup2 directory with positive
  decimal limits, and setup fails closed before role code. Writes are
  non-transactional and diagnostics omit configured values; there is no
  configuration key, automatic subgroup creation or `cgroup.kill`. The
  supervisor installs no Landlock domain; each log child installs its own
  after sink setup.
- Windows desktop logoff or shutdown allows `WM_QUERYENDSESSION` and, on
  a committed `WM_ENDSESSION`, requests immediate shutdown and closes the
  owner window so the entry point performs the single ordered daemon
  stop; canceled queries and duplicate notifications do not close again.
- Pre-provisioned I2PControl TLS certificate/key leaves are validated in
  memory and never replaced or completed. Only direct storage with both
  leaves absent may create a create-only self-signed pair; delegated
  storage is read-only, OpenBSD unveil reduces existing leaves to read,
  and partial, foreign-owned, linked, malformed, encrypted-key or
  mismatched input fails closed with fixed diagnostics.
- I2PControl HTTP requests with a present `Host` header must name
  localhost or an IP literal (DNS-rebinding guard); JSON-RPC accepts named
  params objects only, preserves scalar request IDs and echoes `API:1` in
  result and error envelopes, validates required operands in Java order
  (password before API; `Echo` operand), distinguishes a raw null password
  member from the literal string, ignores `Token` in iterated method
  handlers, and rejects conflicting bandwidth/share-ratio operands.
- Mail message ownership wipes owned headers, reply addresses, labels,
  body, attachment bytes and protected MIME bytes on destruction, move,
  failure and protected parse release; this is memory hygiene, not secure
  erasure of saved drafts, exported files, scrollback or sent copies.
  TUI line-editor fields and undo/redo/kill-ring histories are wiped on
  field close and secret/public transitions, and mailbox display
  validation rejects U+2065 and leading zero-width units.

## Terminal, command line and Android

- The TUI adds a split workspace, command palette, semantic commands with
  panel ownership and direct shortcut hints, search/filter/sort,
  bookmarks, themes (`contrast`, `terminal`, `light`, `dark`, `mono`),
  `NO_COLOR` text cues, compact and accessible layouts, privacy
  protection, mouse/paste handling and Default, Vi and Emacs profiles.
  Embedded terminal brand marks match the canonical text files with ASCII
  fallback. Existing terminal and Windows console behavior remains
  available.
- The CLI supports read-only `--query` reports, bounded `--apply`
  actions, `--json` projections, `--watch-progress` and explicit exit
  codes. `i2pdctl` continues to use the local control interface.
- Android uses Java 25, Material 3 Expressive Views and adaptive layouts
  for phones, tablets, foldables, multi-window, large text and right-to-left
  presentation. It adds live traffic history, appearance options
  (including canonical high-contrast and OLED overlays), optional mail/IRC
  screens, static launcher shortcuts for Home/Torrents/Mail/IRC/Settings
  localized in the four UI locales, SAF storage improvements, off-thread
  autostart marker reads and localized Fastlane store metadata for the
  four UI locales. Router data now defaults to app-internal storage, with
  a one-time validated migration from the legacy external directory
  (bounded snapshot/staging, atomic publish, cleanup-pending status and
  fail-closed unsafe/conflicting trees); About reports the selected
  path/status. Settings normalizes automatic/leading-zero listen ports,
  recovers worker write failures and documents `reseed.zipfile` as a
  local ZIP path only. The application ID and production signing identity
  remain unchanged; `versionName` is 4.3.0 and the base version code is
  4030000 (arm64-v8a split 4030003). Bundled IRC and Telegram tunnel
  examples remain commented out until the operator reviews and enables
  them. Device, migration, icon and shortcut validation remain pending.

## Native BitTorrent

- Legacy I2PSnark topics can be previewed locally in the terminal and
  Android app. New-piece selection ranks rarer pieces within the active
  priority group.
- Tracker initial announce jitter scales in 50-torrent batches;
  never-announced tracker stats are distinguished from real failures;
  RPC table headers stay aligned and JSON paths use UTF-8. A full upload
  queue sends a Fast reject and revokes the slot with CHOKE.
- RPC and facade start, stop and reannounce wait for the asynchronous
  administrative settings load before mutating a valid torrent.
  `torrent-get` reports real privacy, creation-date and peer-origin fields
  and omits unsupported telemetry; `session-get` reports real paths,
  limits and an unknown-capacity sentinel; `torrent-set` rejects
  unsupported keys with fixed errors before any mutation.
- Discovery and transfers remain I2P-only. Private swarms keep tracker,
  DHT and exchange restrictions. Live tracker, peer and Java I2PSnark
  shifts remain subject to the validation matrix.
- Static Snark interoperability checks pin scenario-row parsing,
  helper/Java isolation expectations and creator-recorded piece-size
  distinctions (128 KiB Java-created versus 256 KiB native-created
  bundles); they provide no runtime transfer evidence.

## Branding, accessibility and desktop presentation

- The canonical identity pack adds high-contrast and monochrome variants
  (`wordmark-light`, `wordmark-monochrome`,
  `logo-horizontal-monochrome-light`, `logo-horizontal-high-contrast` and
  `symbol-high-contrast`) and updates the six application icons to share
  the 64x64 navy plate, canonical symbol geometry and an additive badge.
- The scalable and monochrome semantic icon families expand to 48 icons
  each, adding `dashboard`, `more`, `search`, `reload`, `battery`,
  `check`, `info`, `graceful`, `logs-empty`, `contacts` and `transfers`.
- Canonical palette and design-token exports now define `light`, `dark`,
  `high-contrast` and `oled` theme sets; Android maps its surface-container
  roles to the canonical tokens and applies the high-contrast/OLED
  overlays. Documentation CSS consumes canonical typography tokens as
  resizable `rem` values without remote fonts.
- Android registers five static launcher shortcuts (Home, Torrents, Mail,
  IRC and Settings) with localized short/long labels in all four catalogs;
  `MainActivity` consumes each action once and persists one pending action
  across rotation/setup decisions. No home-screen app widget is added.
- Windows builds attach per-executable English `VERSIONINFO` resources
  (`Win32/Resource*.rc2`) derived from `libi2pd/version.h`, with interim
  `Win32/openi2pd.ico` icon fallback; the installer registers conditional
  Mail/IRC Start menu entries and prefers distinct per-application ICOs
  when present. Distinct `Win32/openi2pd-{tui,mail,irc}.ico` files remain
  pending generation.
- AppStream metadata is installed with the TUI component and now includes
  Spanish, Russian and Simplified Chinese summaries/descriptions alongside
  English; Debian/Ubuntu, Fedora/RPM, Pacman and OpenBSD recipe consumers
  are aligned.
- Legal attribution clarifies that `assets/branding` identity artwork is
  openi2pd-provided (not upstream i2pd assets), the supplied
  `logo-original.png` remains unchanged with its C2PA/generative-origin
  metadata, vector masters are normalized reconstructions, and the
  documentation mirror shares the same provenance.
- Static validators and prepared tests cover inventories, token sets,
  mirror equality, resource scripts, shortcut metadata and NO_COLOR/theme
  seams. They do not render SVGs, inspect pixels, or verify launcher,
  notification, icon, TalkBack, high-contrast or AppStream rendering;
  manual visual and device checks remain pending and are not claimed.

## Upgrading from 4.2.0

1. Stop the service and allow outstanding writes to finish. Back up
   configuration, router and transport keys, destinations, address book
   (including `entry-sources` metadata), Sybil artifacts, torrent
   metainfo/resume/settings and payloads, and optional mail/IRC/TUI
   preferences together. Preserve ownership and permissions. Keep the
   zero-length `i2pd.lock` in place, include `i2pcontrol.passwd`,
   operator-provisioned I2PControl TLS certificate/key leaves and opt-in
   `sybil-analysis/` files in the private backup and treat them as
   secrets, and preserve `%APPDATA%\i2pd` on Windows and app data plus
   provider grants on Android. Keep the data directory exclusive.
2. Review tunnel configuration and any explicit proxy settings before
   startup. Unsupported proxy or peer options now fail closed, and the
   startup tunnel reader applies the configured file and byte limits to
   the main file and `.conf` fragments. Java `tunnels.conf` field and
   `option.*` aliases are normalized fail-closed, but this is static
   parser import only; private key files and other Java state are not
   converted automatically.
3. Install matching daemon, worker, tool and TUI packages. Worker IPC
   remains version 8, but do not mix worker binaries from different
   releases. Restart the service after upgrading.
4. On Android, install only a build signed by the existing production
   certificate for `dev.uhden.i2pd`. Keep application data and provider
   grants. The signed arm64-v8a split uses version code 4030003. The
   release defaults new router data to app-internal storage and
   performs a one-time validated migration from a legacy external app
   directory; back up router keys before clearing app storage, keep the
   existing installation until About reports a verified status, and treat
   unsafe/conflicting trees as fail-closed. Device migration validation
   remains pending.
5. Rollback requires stopping the new software and restoring the matching
   binaries and offline backup together. Optional client data and
   providers may require separate backup.

## Packaging and known limits

The release carries Debian-family, Fedora/RPM, Arch/Artix, OpenBSD,
Linux/Windows/Android release recipes, and local Gentoo, Guix and Nix
templates. Optional clients are explicit build profiles and are not
implied to be present in every package. Static package metadata adds only
`ca-certificates`/`logrotate` recommendations (`contrib/static/debian/control`
recommends both; `contrib/static/i2pd.spec` requires `logrotate` and
recommends `ca-certificates`) and no optional mail/IRC/OpenPGP/OTR
provider dependencies. Static-musl and Debian package builds, service
contracts and install-layout checks passed in the 4.3.0 packaging run
`53075788053`; clean-host installation remains pending.
The release installs localized AppStream metadata (`openi2pd.metainfo.xml`
in English, Spanish, Russian and Simplified Chinese) with the TUI component
and aligns Debian/Ubuntu, Fedora/RPM, Pacman and OpenBSD recipe consumers;
AppStream and desktop rendering remains pending validation. The
post-publication metadata workflow (`53097192859`) updated Arch/Artix
stable recipes, the Linux Homebrew formula and the RPM `source.sha256`
manifest to the verified 4.3.0 source archive; Debian, Fedora/RPM, OpenBSD
and local Gentoo/Guix/Nix templates target 4.3.0. The NixOS module also carries the canonical exit-75
restart contract and service hardening, pending host evaluation.
FreeBSD/NetBSD/macOS remain experimental source builds without stable
binary release claims. Windows Network/Crypto/Admin worker backends
remain unavailable and fail closed; the Windows installer and additional
Android ABIs are not claimed as stable assets. Windows build and installer
sources now attach per-executable `VERSIONINFO` resources and conditional
optional-client shortcuts with interim icon fallback; distinct
`Win32/openi2pd-{tui,mail,irc}.ico` binaries remain pending generation and
Windows PE/resource/installer validation remains manual. The source tree
also contains opt-in native Windows mail/IRC paths and shared
private-storage, console, credential, socket and capability adapters; they
are statically reviewed only, are not staged by the Windows release
helper, and still require manual Windows validation. Windows OpenPGP
remains in-process, and Windows OTR requires a dynamic same-UCRT
libotr/libgcrypt provider. ReactOS remains an experimental source gate;
FreeDOS and remote-client-only builds remain blocked and fail closed.
Package builds do not establish enforcing AppArmor/SELinux or booted
Atomic behavior.

## Validation

Every required manual workflow succeeded on commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; see the
[4.3.0 release evidence](docs/releases/4.3.0.md#release-evidence) for the
18 run links and residual limits. Optional Fedora VM/Atomic, Arch
clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs were
skipped; Debian stable upgrade lifecycle passed. Source archive SHA-256
`bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`
was independently reproduced. The Android APK certificate SHA-256 is
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
Manual visual/PE-resource/installer/device-only Android and optional
Windows-client checks remain pending and are not claimed.

## Downloads and verification

Download `SHA256SUMS` and `SHA512SUMS` from the same release as each file,
compare the downloaded file before extraction (`sha256sum -c SHA256SUMS`;
`sha512sum -c SHA512SUMS`, or PowerShell `Get-FileHash`), and compare each
matching `.BUILDINFO` revision with the tagged commit. Verify the signed tag
(`git tag -v v4.3.0`), source archive and Android signing certificate
separately. Verify the Android APK with
`apksigner verify --verbose --print-certs` and compare the certificate
SHA-256 with
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
Do not use 4.2.0 checksums for 4.3.0 artifacts.

## Release evidence

The [stable release](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0)
uses signed tag `v4.3.0` (object `f10597a4aa577bb576b607ceaa308306e1ce0616`) on
main commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. The source archive
SHA-256 is `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`;
the independently generated archive matched. The arm64 APK SHA-256 is
`db1346de09cf284ca2a03a42f4c4d176c9fb88463ce800f3fc2c0b053d303093`;
it passed production signing after protected approval with v2/v3 signatures.

### Public download verification

All 104 assets were downloaded after publication. Both `SHA256SUMS`
(digest `97445176f600b758edd1cd0e4680373ebf11afbd8ad859f4b6816a94d255068c`)
and `SHA512SUMS`
(digest `aa85a2d784e00cef22d2e83c119e85cf3191a0ab819e510b092b750000075fe7`)
matched all 102 listed files.

### Distribution after publication

The [metadata update](https://github.com/daviduhden/openi2pd/actions/runs/53097192859)
used the verified source archive digest and updated the Arch/Artix
recipes, Homebrew formula and RPM `source.sha256` manifest. The resulting
post-release commit `4aed8768cbf81c0885303bfe98f0daf7a8383727` was pushed to `main` without moving
`v4.3.0`; packaging-metadata check
([53098103552](https://github.com/daviduhden/openi2pd/actions/runs/53098103552)),
Homebrew formula validation
([53098398827](https://github.com/daviduhden/openi2pd/actions/runs/53098398827)),
Arch/Artix packaging validation
([53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079))
and Fedora RPM validation
([53098443070](https://github.com/daviduhden/openi2pd/actions/runs/53098443070))
all passed on that commit. The Homebrew tap was synchronized at commit
`961eda9e565704097937ad268c14cd5a29733c4d` and its formula validation run `53114167482` passed.

## Full changelog

See the [change summary](CHANGELOG.md) and the
[tag comparison](https://github.com/daviduhden/openi2pd/compare/v4.2.0...v4.3.0)
after publication.

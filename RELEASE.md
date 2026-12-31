<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd 4.3.0

**Publication pending.** These notes describe the changes since
[4.2.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0).
The [release checklist](docs/releases/RELEASE-CHECKLIST.md) tracks acceptance. Final
tag, commit, artifact checksums and run links are added after the manual
validation campaign completes.

## Highlights

openi2pd 4.3.0 adds optional native Unix mail and IRC clients, a wider
terminal workspace with Default, Vi and Emacs profiles, an Android
Material 3 Expressive interface, and broader platform isolation and
stability hardening. Existing configuration, identity, data directories
and persisted formats remain compatible.

## Optional Unix applications

- `i2pd-mail` provides POP3 and read-only IMAP inbox access plus SMTP
  submission over local I2P tunnels, with MIME attachments, bounded
  folders, saved-draft selection, interrupted-staging recovery and
  per-account contacts. Inbox and draft filters accept multiple terms.
  Drafts stay locked until an explicit delivery check; optional OpenPGP
  uses GPGME when built with provider support.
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
- SAM validates peer options and version bounds, and logs the actual
  bound TCP endpoint after port-0 resolution.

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

## Terminal, command line and Android

- The TUI adds a split workspace, command palette, search/filter/sort,
  bookmarks, themes, compact and accessible layouts, privacy protection,
  mouse/paste handling and Default, Vi and Emacs profiles. Existing
  terminal and Windows console behavior remains available.
- The CLI supports read-only `--query` reports, bounded `--apply`
  actions, `--json` projections, `--watch-progress` and explicit exit
  codes. `i2pdctl` continues to use the local control interface.
- Android uses Java 25, Material 3 Expressive Views and adaptive layouts
  for phones, tablets, foldables, multi-window, large text and right-to-left
  presentation. It adds live traffic history, appearance options,
  optional mail/IRC screens, SAF storage improvements and off-thread
  autostart marker reads and localized Fastlane store metadata for the
  four UI locales. The application ID and production signing identity
  remain unchanged; `versionName` is 4.3.0 and the base version code is
  4030000 (arm64-v8a split 4030003). Bundled IRC and Telegram tunnel
  examples remain commented out until the operator reviews and enables them.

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

## Upgrading from 4.2.0

1. Stop the service and allow outstanding writes to finish. Back up
   configuration, router and transport keys, destinations, address book,
   Sybil artifacts, torrent metainfo/resume/settings and payloads, and
   optional mail/IRC/TUI preferences together. Preserve ownership and
   permissions. Keep the zero-length `i2pd.lock` in place, include
   `i2pcontrol.passwd` and opt-in `sybil-analysis/` files in the private
   backup and treat them as secrets, and preserve `%APPDATA%\i2pd` on
   Windows and app data plus provider grants on Android. Keep the data
   directory exclusive.
2. Review tunnel configuration and any explicit proxy settings before
   startup. Unsupported proxy or peer options now fail closed, and the
   startup tunnel reader applies the configured file and byte limits to
   the main file and `.conf` fragments.
3. Install matching daemon, worker, tool and TUI packages. Worker IPC
   remains version 8, but do not mix worker binaries from different
   releases. Restart the service after upgrading.
4. On Android, install only a build signed by the existing production
   certificate for `dev.uhden.i2pd`. Keep application data and provider
   grants. The signed arm64-v8a split uses version code 4030003.
5. Rollback requires stopping the new software and restoring the matching
   binaries and offline backup together. Optional client data and
   providers may require separate backup.

## Packaging and known limits

The tree carries Debian-family, Fedora/RPM, Arch/Artix, OpenBSD,
Linux/Windows/Android release recipes, and local Gentoo, Guix and Nix
templates. Optional clients are explicit build profiles and are not
implied to be present in every package. Arch/Artix stable recipes, the
Linux Homebrew formula and the RPM `source.sha256` manifest remain pinned
to the verified 4.2.0 source archive until the published 4.3.0 archive is
verified and the post-publication metadata update is reviewed; Debian,
Fedora/RPM, OpenBSD and local Gentoo/Guix/Nix templates target 4.3.0.
FreeBSD/NetBSD/macOS remain experimental source builds without stable
binary release claims. Windows Network/Crypto/Admin worker backends
remain unavailable and fail closed; the Windows installer and additional
Android ABIs are not claimed as stable assets. The source tree also
contains opt-in native Windows mail/IRC paths and shared private-storage,
console, credential, socket and capability adapters; they are statically
reviewed only, are not staged by the Windows release helper, and still
require manual Windows validation. Windows OpenPGP remains in-process,
and Windows OTR requires a dynamic same-UCRT libotr/libgcrypt provider.
ReactOS remains an experimental source gate; FreeDOS and remote-client-only
builds remain blocked and fail closed. Package builds do not establish
enforcing AppArmor/SELinux or booted Atomic behavior.

## Validation

Publication requires fresh manual GitHub Actions evidence for the exact
candidate commit: Linux GCC/Clang floor toolchains and Java mixed
interoperability, Linux OpenSSL 3.x and 4.x, OpenBSD, Windows, Android
(with protected production signing), sanitizers and fuzz smoke, Perl
quality, packaging/install/reproducibility checks, release preparation
and security review. Results from 4.2.0 do not validate this tree.
As of release preparation, no fresh manual GitHub Actions result is
recorded for the final 4.3.0 candidate, and no `v4.3.0` tag or release
exists. Final run IDs, artifact digests and skips are recorded below
only after they exist.

## Downloads and verification

After publication, download `SHA256SUMS` and `SHA512SUMS` from the same
release as each file, compare the downloaded file before extraction
(`sha256sum -c SHA256SUMS`; `sha512sum -c SHA512SUMS`, or PowerShell
`Get-FileHash`), and compare each matching `.BUILDINFO` revision with the
tagged commit. Verify the signed tag (`git tag -v v4.3.0`), source archive
and Android signing certificate separately. Verify the Android APK with
`apksigner verify --verbose --print-certs` and compare the certificate
SHA-256 with `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
Do not use 4.2.0 checksums for 4.3.0 artifacts.

## Release evidence

Publication pending. No final asset names, sizes, checksums or run IDs are
claimed yet.

### Public download verification

Pending publication. Record the downloaded asset count, `SHA256SUMS` and
`SHA512SUMS` coverage, and APK signer verification after the release is
published.

### Distribution after publication

Pending publication. Record the metadata update, recipe/formula checks
and Homebrew tap synchronization only after those runs exist.

## Full changelog

See the [change summary](CHANGELOG.md) and the
[tag comparison](https://github.com/daviduhden/openi2pd/compare/v4.2.0...v4.3.0)
after publication.

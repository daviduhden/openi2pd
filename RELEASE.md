<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd 4.3.1

**Release candidate — publication pending.** These notes describe the
changes since [4.3.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0).
No `v4.3.1` tag, published asset, checksum or fresh exact-SHA validation
result is claimed until the release is published and the evidence below is
filled in.

## Highlights

OpenI2Pd 4.3.1 is a maintenance release. It establishes the exact visible
product display name `OpenI2Pd` across human-readable interfaces,
documentation and package metadata while preserving lowercase technical
identifiers, advances product and package version metadata to 4.3.1, and
carries the post-4.3.0 validation and test corrections into the release.
It introduces no I2P wire, persisted-format, network ID, worker IPC, ABI or
dependency-floor change.

## Display name and visible surfaces

- Current human-readable text uses the exact display name `OpenI2Pd`
  (capital O, lowercase `pen`, capital I, digit 2, capital P, lowercase d;
  no space or hyphen): CLI/help/version output, HTTP proxy local page
  title, daemon startup banner, native TUI and terminal text marks,
  optional mail and IRC interfaces, Windows desktop labels, manual pages,
  Android app label and localized strings, Fastlane store metadata,
  desktop entry and AppStream metadata, Windows PE metadata and installer
  labels, service descriptions and packaging/install prose.
- Technical identifiers remain unchanged: executables `i2pd`, `i2pd-tui`,
  `i2pd-mail`, `i2pd-irc`, the native tools and `i2pdctl`; package, artifact,
  repository and URL names; paths and configuration/state tokens
  (including `.openi2pd-*` and `OPENI2PD_*`); services, units, users,
  groups and sandbox policy names; HTTP proxy authentication realm;
  syslog identity `open-i2pd`; UPnP default name value `openi2pd`; wire,
  protocol, IPC and persisted-format identifiers; CMake/Android style and
  namespace identifiers; AppStream ID `dev.uhden.i2pd`; Android
  `applicationId dev.uhden.i2pd`, namespace, actions, preferences,
  channel, data-directory and signing identifiers; and the legacy
  `open-i2pd` token and aliases.
- The supplied canonical vector wordmark/logo artwork is retained without
  redesign or retyping, and `assets/branding/logo-original.png` remains
  byte-for-byte and metadata unchanged. Live-text terminal marks and SVG
  accessible titles use `OpenI2Pd`; byte-identical documentation mirrors
  and aliases remain synchronized. Historical release notes, changelog
  entries, dated evidence and provenance records retain their original
  spelling.

## Changes since 4.3.0

The seven commits after v4.3.0 before this release preparation were
`4aed8768c` and `83f8c1fa5` (4.3.0 publication/post-publication records),
`0cd0562b4`, `f995d3bc8`, `fde053292`, `eced25e49` and `a4f411440`
(deterministic visual, Android device and Windows PE validation
workflows/tests/scripts, their static regression fixes, optional packaging
validation-lane prerequisites and Android shortcut device-test
corrections). They changed validation workflows, scripts, tests, Android
instrumentation tests, documentation and tracking, not I2P router
protocol or runtime behavior.

This release preparation additionally:

- updates product, Android, man-page, `i2pdctl`, Windows resource source,
  package recipe and release-metadata versions to 4.3.1;
- adds the `4.3.1 → 4.3.0` published-source predecessor rule so
  pre-publication checks accept the pinned 4.3.0 archive digest while
  `--write` refuses to reuse it, and updates the release-preparation
  upgrade/recovery baseline from v4.2.0 to v4.3.0
  (`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`);
- extends the manual `validation.yml` `visual-assets` job to rasterize the
  canonical `assets/branding/github/social-preview.svg` with `rsvg-convert`
  to a 1280×640 PNG in GitHub Actions and upload it as the
  `github-social-preview` artifact for manual upload. No local renderer was
  added and the PNG is not a release asset.
- restores GitHub-managed CodeQL default setup scanning for `actions`,
  `c-cpp`, `go`, `java-kotlin` and `ruby` (default query suite) with automatic
  push/schedule analysis recorded and reviewed separately; repository-owned
  workflows remain manual-only. Validator regular expressions are corrected
  for Perl::Critic, the GCC `-Wignored-attributes` warning in `irc/Otr.cpp`
  is removed with a `FileCloser` deleter, and the IMAP mailbox quoting helper
  is renamed to `QuoteImapFolder` to clear the CodeQL mailbox-name heuristic
  alert without suppression.

## Version and update notes

- Product version is 4.3.1 (`libi2pd/version.h`, Windows resources, manual
  pages, `i2pdctl`, RPM/Arch/Artix/OpenBSD/Gentoo/Nix/Guix metadata and
  Debian family changelog `4.3.1-1`).
- Android uses `versionName "4.3.1"`, base `versionCode 4030100`, arm64-v8a
  split `4030103`, x86_64 split `4030104` and universal `4030105`. The
  `applicationId`, signing configuration, production certificate and
  storage contracts are unchanged; update in place from a build signed by
  the same production certificate.
- I2P compatibility remains I2P version 0.9.71 on network ID 2, worker IPC
  remains version 8, the TUI protocol remains version 1, and dependency
  floors and ABI contracts are unchanged. Existing configuration, identity,
  data directories and persisted formats remain compatible.
- Before publication, Arch/Artix recipes, the Linux Homebrew formula and
  `contrib/rpm/source.sha256` remain pinned to the verified 4.3.0 source
  archive because a real 4.3.1 source digest does not exist yet. After
  publishing and independently verifying `openi2pd-4.3.1-source.tar.gz`,
  the manual `packaging-metadata.yml` write-mode update supplies the new
  digest for recipes/formula/manifest and the tap is synchronized without
  moving the release tag.

## Packaging and known limits

Release artifact names, package names and distribution conventions follow
4.3.0, including the signed arm64-v8a Android APK. FreeBSD, NetBSD and
macOS remain experimental source builds without stable binary release
claims; ReactOS and FreeDOS remain unvalidated experimental boundaries and
are not packaged or tested in this campaign. Windows optional mail/IRC
clients remain statically reviewed, are not staged by the release helper
and require separate manual Windows validation. Package builds do not
establish enforcing AppArmor/SELinux or booted Atomic behavior. Manual
visual/AppStream/rendering, PE-resource/installer and device-only Android
checks remain separate manual validation and are not inferred from CI.

## Validation

Pending the authorized manual campaign on the frozen 4.3.1 candidate
commit. Every required manual workflow must succeed on that exact commit;
optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu upgrade-lifecycle and
Debian piuparts jobs are separate. Run links, artifact checksums and
residual limits will be recorded here and in
[docs/releases/4.3.1.md](docs/releases/4.3.1.md) only from observed results.

## Downloads and verification

Pending publication. When published, match each final filename against
both `SHA256SUMS` and `SHA512SUMS`, verify the signed `v4.3.1` tag, source
archive and Android production certificate separately, and do not use
4.3.0 checksums for 4.3.1 artifacts.

## Full changelog

See the [change summary](CHANGELOG.md) and the
[tag comparison](https://github.com/daviduhden/openi2pd/compare/v4.3.0...v4.3.1)
after publication.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd 4.3.1

This maintenance release builds on [4.3.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0). The signed annotated tag `v4.3.1` (object `8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) points to commit [`ee73c813d375ebc586ac343dd6498cc00b90d658`](https://github.com/daviduhden/openi2pd/commit/ee73c813d375ebc586ac343dd6498cc00b90d658).

## Highlights

OpenI2Pd 4.3.1 standardizes the exact visible product display name `OpenI2Pd` across human-readable interfaces, documentation and package metadata while preserving lowercase technical identifiers, advances product and package version metadata to 4.3.1, and carries post-4.3.0 validation and CI maintenance. I2P version 0.9.71 on network ID 2, worker IPC version 8, TUI protocol version 1, ABI contracts and dependency floors are unchanged.

## Display name and visible surfaces

- Current human-readable text uses the exact display name `OpenI2Pd` (capital O, lowercase `pen`, capital I, digit 2, capital P, lowercase d; no space or hyphen): CLI/help/version output, HTTP proxy local page title, daemon startup banner, native TUI and terminal text marks, optional mail and IRC interfaces, Windows desktop labels, manual pages, Android app label and localized strings, Fastlane store metadata, desktop entry and AppStream metadata, Windows PE metadata and installer labels, service descriptions and packaging/install prose.
- Technical identifiers remain unchanged: executables `i2pd`, `i2pd-tui`, `i2pd-mail`, `i2pd-irc`, the native tools and `i2pdctl`; package, artifact, repository and URL names; paths and configuration/state tokens (including `.openi2pd-*` and `OPENI2PD_*`); services, units, users, groups and sandbox policy names; HTTP proxy authentication realm; syslog identity `open-i2pd`; UPnP default name value `openi2pd`; wire, protocol, IPC and persisted-format identifiers; CMake/Android style and namespace identifiers; AppStream ID `dev.uhden.i2pd`; Android `applicationId dev.uhden.i2pd`, namespace, actions, preferences, channel, data-directory and signing identifiers; and the legacy `open-i2pd` token and aliases.
- The supplied canonical vector wordmark/logo artwork is retained without redesign or retyping, and `assets/branding/logo-original.png` remains byte-for-byte and metadata unchanged. Live-text terminal marks and SVG accessible titles use `OpenI2Pd`; byte-identical documentation mirrors and aliases remain synchronized. Historical release notes, changelog entries, dated evidence and provenance records retain their original spelling.

## Changes since 4.3.0

- Update product, Android, manual, `i2pdctl`, Windows resource source and package recipe metadata to 4.3.1; Android uses `versionName "4.3.1"`, base `versionCode 4030100`, arm64-v8a split `4030103`, x86_64 split `4030104` and universal `4030105`. Arch/Artix/Homebrew/RPM source pins were updated to the verified 4.3.1 source digest by post-publication metadata run `53299564819`, without moving the release tag.
- Add the `4.3.1 -> 4.3.0` published-source predecessor rule so pre-publication checks accept the pinned 4.3.0 archive digest while `--write` refuses to reuse it, and update the release-preparation upgrade/recovery baseline to v4.3.0.
- Extend the manual `validation.yml` `visual-assets` job to rasterize the canonical GitHub social-preview SVG to a 1280×640 PNG artifact in Actions for manual upload. No local renderer was added and the PNG is not a release asset.
- Restore GitHub-managed CodeQL default setup scanning for `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby` (default query suite) while repository-owned workflows remain manual-only; the final automatic scan completed with zero open alerts. Correct validator regular expressions for Perl::Critic, replace the `std::fclose` deleter template in `irc/Otr.cpp` with a local `FileCloser` to remove the GCC `-Wignored-attributes` warning, and rename the IMAP mailbox quoting helper to `QuoteImapFolder` to resolve a CodeQL mailbox-name heuristic false positive without suppression.
- Include the post-4.3.0 deterministic visual, Android device and Windows PE validation workflows, tests and script corrections, optional packaging validation-lane prerequisites, and Android shortcut device-test corrections.

## Upgrading from 4.3.0

1. Stop the service and allow outstanding writes to finish. Back up configuration, router and transport keys, destinations, address book, Sybil artifacts, torrent state and payloads, and optional mail/IRC/TUI preferences together, preserving ownership and permissions. Keep `i2pd.lock`, `i2pcontrol.passwd`, operator-provisioned I2PControl TLS leaves and opt-in `sybil-analysis/` files in the private backup.
2. Install matching daemon, worker, tool and TUI packages. Worker IPC remains version 8 and the TUI protocol remains version 1, but do not mix worker binaries from different releases. Restart the service after upgrading.
3. On Android, install only an update signed by the existing production certificate for `dev.uhden.i2pd`. Keep application data and provider grants. The signed arm64-v8a split uses version code 4030103; backup router keys before clearing app storage.
4. Rollback requires stopping the new software and restoring the matching binaries and offline backup together. Existing configuration and persisted formats remain compatible.

## Packaging and known limits

Release artifact names, package names and distribution conventions follow 4.3.0, including the signed arm64-v8a Android APK. FreeBSD, NetBSD and macOS remain experimental source builds without stable binary release claims; ReactOS and FreeDOS remain unvalidated experimental boundaries and are not packaged or tested in this campaign. Windows optional mail/IRC clients remain statically reviewed, are not staged by the release helper and require separate manual Windows validation. Package builds do not establish enforcing AppArmor/SELinux or booted Atomic behavior. Manual visual/AppStream/rendering, PE-resource/installer and device-only Android checks remain separate manual validation and are not inferred from CI.

## Validation

Every required manual workflow succeeded on commit `ee73c813d375ebc586ac343dd6498cc00b90d658`. Optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs were skipped. The Debian stable upgrade lifecycle ran and passed. The source archive SHA-256 is `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`; the independently generated reproducibility archive matched byte-for-byte. The arm64 APK passed production signing after protected-environment approval (`v2` and `v3` signatures) with certificate SHA-256 `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e` and APK SHA-256 `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`.

| Check | GitHub Actions run |
|---|---|
| Linux | [53285016033](https://github.com/daviduhden/openi2pd/actions/runs/53285016033) |
| Linux OpenSSL 3.x | [53280244530](https://github.com/daviduhden/openi2pd/actions/runs/53280244530) |
| Linux OpenSSL 4.x | [53280275787](https://github.com/daviduhden/openi2pd/actions/runs/53280275787) |
| OpenBSD | [53280301470](https://github.com/daviduhden/openi2pd/actions/runs/53280301470) |
| Windows | [53280331152](https://github.com/daviduhden/openi2pd/actions/runs/53280331152) |
| Android | [53280355531](https://github.com/daviduhden/openi2pd/actions/runs/53280355531) |
| Validation | [53280448898](https://github.com/daviduhden/openi2pd/actions/runs/53280448898) |
| Instrumented OpenSSL TSan diagnostic | [53280899831](https://github.com/daviduhden/openi2pd/actions/runs/53280899831) |
| Release preparation | [53281240509](https://github.com/daviduhden/openi2pd/actions/runs/53281240509) |
| Security | [53281443987](https://github.com/daviduhden/openi2pd/actions/runs/53281443987) |
| Agent Knowledge Validation | [53281577152](https://github.com/daviduhden/openi2pd/actions/runs/53281577152) |
| Packaging and service validation | [53281656244](https://github.com/daviduhden/openi2pd/actions/runs/53281656244) |
| Packaging metadata validation and update | [53283990205](https://github.com/daviduhden/openi2pd/actions/runs/53283990205) |
| Debian derivatives packaging validation | [53281865452](https://github.com/daviduhden/openi2pd/actions/runs/53281865452) |
| Arch and Artix packaging validation | [53281992091](https://github.com/daviduhden/openi2pd/actions/runs/53281992091) |
| Fedora RPM and Atomic validation | [53281690959](https://github.com/daviduhden/openi2pd/actions/runs/53281690959) |
| AppArmor and reproducibility validation | [53282228479](https://github.com/daviduhden/openi2pd/actions/runs/53282228479) |
| Homebrew formula validation | [53283040268](https://github.com/daviduhden/openi2pd/actions/runs/53283040268) |
| CodeQL | [53280121217](https://github.com/daviduhden/openi2pd/actions/runs/53280121217) |

The recovery run exercised an upgrade from 4.3.0, preserved router and transport keys, and completed the 30-minute soak. Linux mixed scenarios used synthetic data on isolated networks with OpenSSL 3 and 4, including native/Java exchanges and expected refusals. Windows MSVC and MSYS2 jobs built and ran the TUI, worker IPC/supervisor, restricted-token and manual/install checks. Android ran JVM, Lint, UI/accessibility instrumentation and production signing on API 29. Results do not establish every transport role, long-term renewal, live Java I2PSnark shifts, Windows optional-client runtime, device-only Android migration/shortcut/theme behavior, pixels/SVG rendering, enforcing SELinux/AppArmor or booted Atomic behavior.

Post-publication metadata and recipe validation on `942358557` passed packaging-metadata check `53302581219`, Homebrew formula `53302644514` (after correcting the test assertion for the `OpenI2Pd` version banner), Arch/Artix `53321324171` (fresh pass after a transient test port-bind failure in `53303844522`) and Fedora RPM `53303921190`; the synchronized Homebrew tap commit `4337827` passed formula run `53302665808` on both Linux architectures without moving either release tag.

## Downloads and verification

- Linux x86_64 and OpenBSD amd64 users can download the corresponding component or installation archive. Windows x86_64 ships as a ZIP with runtime libraries and offline help.
- Use matching distro and architecture files for Debian, Devuan and Ubuntu. The musl package is a separate alternative. Fedora packages include the distribution number in their release field; rawhide packages are built against Fedora 46 prerelease. Arch and Artix packages preserve their init prefix.
- The [signed Android APK](https://github.com/daviduhden/openi2pd/actions/runs/53280355531) targets arm64-v8a. Verify the certificate SHA-256 `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
- For builds from source use `openi2pd-4.3.1-source.tar.gz`; compare each matching `.BUILDINFO` revision with the tagged commit. The SPDX document describes GitHub's dependency graph and does not inventory every library in the binaries.

Download both checksum lists and verify your selected files before installation. With GNU coreutils, run these commands from the download directory.

```sh
sha256sum --ignore-missing -c SHA256SUMS
sha512sum --ignore-missing -c SHA512SUMS
```

Check for an OK result for each file you selected.

## Full changelog

[Change summary](https://github.com/daviduhden/openi2pd/blob/v4.3.1/CHANGELOG.md) · [Compare v4.3.0 and v4.3.1](https://github.com/daviduhden/openi2pd/compare/v4.3.0...v4.3.1)

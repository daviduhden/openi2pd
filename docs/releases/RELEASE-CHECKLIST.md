<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Stable release checklist

See the [4.3.0 release record](4.3.0.md#release-evidence) for the previous
published run IDs, skipped jobs and exact scope. This checklist tracks
the OpenI2Pd 4.3.1 release on the exact validated commit; manual visual,
PE-resource/installer, device-only Android and optional-lane residual checks
remain pending and are not claimed.
Tags are immutable annotated `vX.Y.Z` tags on validated `main`; create no
release branches. Use the [release process](../maintainers/release-process.md)
and [reproducible builds](../maintainers/reproducible-builds.md) for the
full procedure and verification limits.

## Current status (2027-01-02)

OpenI2Pd 4.3.1 is published as stable/latest at
<https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1>, with 104
assets and signed annotated tag `v4.3.1` (object
`8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) on validated main commit
`ee73c813d375ebc586ac343dd6498cc00b90d658`. The previous release
`v4.3.0` remains immutable at tag object
`f10597a4aa577bb576b607ceaa308306e1ce0616` on
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. The 4.3.1 source archive
SHA-256 is `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`.
Post-publication metadata, recipe/formula validation and Homebrew tap
synchronization completed on post-release commit `942358557` and tap commit `4337827`, recorded under `VALIDATION-4542`.

## Freeze the candidate

- [x] Record the latest public stable tag, peeled commit and release
  inventory. The 4.3.1 baseline was v4.3.0 at
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` with 104 assets and source
  archive SHA-256
  `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`.
- [x] Inspect staged content and review required branch protections and
  managed CodeQL scans before publishing main. Automatic push/schedule
  CodeQL runs are expected repository scanning and recorded/reviewed
  separately from manual validation; automatic run `53280121217` on the
  release commit succeeded with zero open alerts.
- [x] Confirm `validation.yml` has no Perl::Critic findings and Linux
  logs have no first-party compiler warnings; only external Java and
  runner Landlock notices remained. A fresh Linux dispatch
  `53285016033` passed after an earlier transient I2PSnark recheck
  timeout.
- [x] Verify origin/main, freeze the full SHA
  `ee73c813d375ebc586ac343dd6498cc00b90d658` and require it in every
  manual run. The metadata update ran after publication without moving
  the tag.
- [x] Review candidate changelog/release notes, legal attribution,
  branding/design-token assets and AppStream/Windows/Android resource
  changes. Static validators passed on the final SHA; manual visual,
  PE-resource/installer and device checks remain pending and are not
  claimed as rendered/device evidence.

## Required manual workflows

Use the following workflow filenames under `.github/workflows/`.
Review successful jobs and failures. Missing evidence keeps the gate open.

- [x] `build-linux.yml` with `linux_floor_toolchains=true`,
  `java_mixed_interop=true` and `snark_interop=true`; successful run
  `53285016033`.
- [x] `build-linux-openssl3.yml`, `build-linux-openssl4.yml`,
  `build-openbsd.yml` and `build-windows.yml` with
  `warnings_as_errors=true`; runs `53280244530`, `53280275787`,
  `53280301470` and `53280331152`.
- [x] `validation.yml` with `perl_style=true`, all sanitizer lanes and
  fuzz smoke, `crypto-tsan.yml` and repository contract checks; runs
  `53280448898` and `53280899831`. The `visual-assets` job rendered and
  uploaded a valid 1280×640 `github-social-preview` PNG (not a release
  asset); manual visual review of logos, icons, terminal themes/`NO_COLOR`,
  AppStream metadata and legal attribution remains pending.
- [x] `build-android.yml` with `android_ui=true` and `sign_release=true`;
  run `53280355531`. JVM, Lint, API 29 emulator UI/accessibility and
  production signing completed after protected-environment approval; the
  arm64 certificate matches
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
  Disposable-device validation of launcher shortcuts, high-contrast/OLED
  appearance and internal-first storage migration remains open and is not
  claimed.
- [x] `packaging.yml`, `rpm-distribution.yml`, `debian-derivatives.yml`,
  `arch-artix.yml`, `apparmor-reproducibility.yml`,
  `packaging-metadata.yml` in check mode and `homebrew-formula.yml`;
  runs `53281656244`, `53281690959`, `53281865452`, `53281992091`,
  `53282228479`, `53283990205` and `53283040268`. The pre-publication
  Homebrew formula run tested the previous 4.3.0 archive by design;
  post-publication metadata/formula/recipe validation is recorded below.
- [x] `release-preparation.yml` with `long_soak=true` and `security.yml`
  from v4.3.0 to the candidate; runs `53281240509` and `53281443987`.
  Confirmed upgrade from v4.3.0, recovery, nondefault bandwidth,
  router/NTCP2/SSU2 key preservation, source archive reproducibility,
  SBOM scope and source digest.

Track experimental templates, optional bottles and platform-specific VM
coverage separately under the [support matrix](../packaging/COMPATIBILITY.md).
Require positive evidence before advertising enforcing policies, immutable
upgrades or live Java torrent exchanges. Optional Fedora VM/Atomic, Arch
clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs were
skipped and remain separate. The Windows workflow does not enable or
validate optional Windows mail/IRC clients; that validation remains
pending and those clients are not staged by the release helper.

## Publish and verify

- [x] Independent static review and artifact checks resolved critical
  findings before creation of the signed annotated tag on validated main;
  remote tag absence was verified and only the signed `v4.3.1` tag was
  pushed. An independent audit confirmed 104 clean assets, consistent
  metadata, checksums and signed APK contents; manual visual checks
  remain required and pending.
- [x] Matched each extracted deliverable to its run and `BUILDINFO`,
  inspected for keys/logs/private data/build leftovers, and preserved
  native package names. Both checksum lists were computed on final bytes
  over all 102 payload/metadata files.
- [x] Created draft with `--verify-tag`, verified the target and asset
  inventory, published stable/latest as `OpenI2Pd 4.3.1`, and downloaded
  and hash-verified all 104 public assets and both manifests.
- [x] Ran `packaging-metadata.yml` write mode with the verified 4.3.1
  source archive SHA-256 (run `53299564819`), reviewed its patch, and
  applied it on `main` without moving `v4.3.1`; refreshed the rolling
  Arch/Artix `openi2pd-git` recipe pin to reviewed main commit
  `3d8f7e374` and updated its adjacent package READMEs.
- [x] Post-publication validation on `9423585571c9fb8d45bcf1b8ecaa3e04d1bfe19d`:
  `packaging-metadata.yml` check mode `53302581219`, `homebrew-formula.yml`
  `53302644514`, `arch-artix.yml` `53321324171` and `rpm-distribution.yml`
  `53303921190` passed. Homebrew run `53301174348` failed only the obsolete
  lowercase banner assertion, fixed in `942358557`; Arch/Artix run
  `53303844522` failed one transient `test-clientcontext-registry`
  port-bind job, with nine jobs passing and a fresh dispatch `53321324171`
  passing all ten. Optional Fedora VM/Atomic and Arch clean-chroot jobs were
  skipped. The synchronized tap commit
  `4337827967f7861dabe9277d9f08ecceab71a857` passed its manual formula run
  `53302665808` on both Linux architectures; `v4.3.0` and `v4.3.1` did not
  move.

## Downloads and verification

After publication, verify:
`git tag -v v4.3.1`;
`sha256sum --ignore-missing -c SHA256SUMS`;
`sha512sum --ignore-missing -c SHA512SUMS`;
and the Android certificate against
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
The published tag, run links, source/reproducibility evidence, APK digest,
manifest digests and public-download verification are recorded in the
[4.3.1 release notes](4.3.1.md#release-evidence). Do not use 4.3.0
checksums for 4.3.1 artifacts.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Stable release checklist

See the [4.3.0 release record](4.3.0.md#release-evidence) for the previous
published run IDs, skipped jobs and exact scope. This checklist tracks
the OpenI2Pd 4.3.1 release on the exact validated commit; every unchecked
box remains open because its manual/residual check is still pending. Tags
are immutable annotated `vX.Y.Z` tags on validated `main`; create no
release branches. Use the [release process](../maintainers/release-process.md)
and [reproducible builds](../maintainers/reproducible-builds.md) for the
full procedure and verification limits.

## Current status (2027-01-02)

OpenI2Pd 4.3.1 is in release preparation. The latest published
stable/latest release remains `v4.3.0` at
<https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0>, with 104
assets and signed annotated tag `v4.3.0` (object
`f10597a4aa577bb576b607ceaa308306e1ce0616`) on main commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. No `v4.3.1` tag, asset,
checksum or fresh exact-SHA validation result is claimed yet. The
validator regex, GCC `-Wignored-attributes` and CodeQL mailbox-name
heuristic corrections are integrated for the final candidate campaign;
GitHub-managed CodeQL default setup is enabled and its automatic runs
and alerts are reviewed separately from manual validation.

## Freeze the candidate

- [ ] Record the latest public stable tag, peeled commit and release
  inventory. For 4.3.1 the baseline is v4.3.0 at
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` with 104 assets and source
  archive SHA-256
  `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`.
- [ ] Inspect staged content and review required branch protections and
  managed CodeQL scans before publishing main. Automatic push/schedule
  CodeQL runs are expected repository scanning and must be recorded and
  reviewed separately from manual validation; resolve open alerts.
- [ ] Confirm `validation.yml` has no Perl::Critic findings and Linux
  logs have no first-party compiler warnings; record external runner/Java
  notices separately.
- [ ] Verify origin/main, freeze the full SHA and require it in every
  manual run. The metadata update must run after publication without
  moving the tag.
- [ ] Review candidate changelog/release notes, legal attribution,
  branding/design-token assets and AppStream/Windows/Android resource
  changes. Static validators must pass on the final SHA; manual visual,
  PE-resource/installer and device checks remain pending unless separately
  performed and are not claimed as rendered/device evidence.

## Required manual workflows

Use the following workflow filenames under `.github/workflows/`.
Review successful jobs and failures. Missing evidence keeps the gate open.

- [ ] `build-linux.yml` with `linux_floor_toolchains=true`,
  `java_mixed_interop=true` and `snark_interop=true`.
- [ ] `build-linux-openssl3.yml`, `build-linux-openssl4.yml`,
  `build-openbsd.yml` and `build-windows.yml` with
  `warnings_as_errors=true`.
- [ ] `validation.yml` with `perl_style=true`, all sanitizer lanes and
  fuzz smoke, `crypto-tsan.yml` and repository contract checks. Confirm
  the `visual-assets` job renders and uploads the `github-social-preview`
  PNG artifact from `assets/branding/github/social-preview.svg`; manual
  visual review of logos, icons, terminal themes/`NO_COLOR`, AppStream
  metadata and legal attribution remains pending.
- [ ] `build-android.yml` with `android_ui=true` and `sign_release=true`.
  Confirm JVM, Lint, API 29 emulator UI/accessibility and production
  signing after protected-environment approval, and verify the arm64
  certificate matches
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
  Disposable-device validation of launcher shortcuts, high-contrast/OLED
  appearance and internal-first storage migration remains open and is not
  claimed.
- [ ] `packaging.yml`, `rpm-distribution.yml`, `debian-derivatives.yml`,
  `arch-artix.yml`, `apparmor-reproducibility.yml`,
  `packaging-metadata.yml` in check mode and `homebrew-formula.yml`.
  Before publication the Linux Homebrew formula tests the previous
  release by design; repeat metadata/formula/recipe validation after the
  post-publication update.
- [ ] `release-preparation.yml` with `long_soak=true` and `security.yml`
  from v4.3.0 to the candidate. Confirm upgrade, recovery, nondefault
  bandwidth, router/NTCP2/SSU2 key preservation, source archive
  reproducibility, SBOM scope and source digest.

Track experimental templates, optional bottles and platform-specific VM
coverage separately under the [support matrix](../packaging/COMPATIBILITY.md).
Require positive evidence before advertising enforcing policies, immutable
upgrades or live Java torrent exchanges. Optional Fedora VM/Atomic, Arch
clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs are
separate. The Windows workflow does not enable or validate optional
Windows mail/IRC clients; that validation remains pending and those
clients are not staged by the release helper.

## Publish and verify

- [ ] Independent static review and artifact checks resolve critical
  findings before creation of the signed annotated tag on validated main;
  verify remote tag absence and push only the signed `v4.3.1` tag.
- [ ] Match each extracted deliverable to its run and `BUILDINFO`, inspect
  for keys/logs/private data/build leftovers, and preserve under native
  package names. Compute both checksum lists on final bytes over all
  payload/metadata files.
- [ ] Create draft with `--verify-tag`, replace candidate text with
  verified results, review and publish stable/latest as `v4.3.1`. Download
  all public assets and verify both manifests and the public APK digest.
- [ ] Post-publication metadata review and tap synchronization. Run
  `packaging-metadata.yml` in write mode with the verified 4.3.1 source
  archive SHA-256, apply its patch on `main` without moving the tag,
  validate metadata/Homebrew/Arch/Artix/Fedora, and synchronize the
  Homebrew tap.

## Downloads and verification

After publication, record the signed tag object, peeled validated commit,
asset count, source archive SHA-256, both manifest digests, APK SHA-256,
production certificate SHA-256, run links, post-release commit and tap
commit from observed results only. Verify:
`git tag -v v4.3.1`; `sha256sum -c SHA256SUMS`; `sha512sum -c SHA512SUMS`;
and `apksigner verify --verbose --print-certs` against
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
Do not use 4.3.0 checksums for 4.3.1 artifacts.

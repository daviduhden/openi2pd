<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Stable release checklist

See the [4.2.0 release record](4.2.0.md#release-evidence) for the previous
published run IDs, skipped jobs and exact scope. This checklist tracked
the 4.3.0 release on the exact validated commit; every unchecked box remains
open because its manual/residual check is still pending. Tags are immutable annotated
`vX.Y.Z` tags on validated `main`; create no release branches. Use the
[release process](../maintainers/release-process.md) and
[reproducible builds](../maintainers/reproducible-builds.md) for the full
procedure and verification limits.

## Current status (2027-01-01)

Published as stable/latest `v4.3.0` at
<https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0>. The signed
annotated tag `v4.3.0` (object `f10597a4aa577bb576b607ceaa308306e1ce0616`)
points to validated main commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. All 104 published assets were
downloaded and both checksum manifests verified all 102 listed files.
Every required manual workflow succeeded on that commit; optional Fedora
VM/Atomic, Arch clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts
jobs were skipped. Manual PE-resource/installer, visual/AppStream/rendering,
Windows optional-client and device-only Android migration/shortcut/theme
checks remain pending and are not claimed.

## Freeze the candidate

- [x] Record the latest public stable tag, peeled commit and release
  inventory. For 4.3.0 the baseline is v4.2.0 at
  `083c2f2357a6ffb9a871787410053f7f80e20a60` with 104 assets.
- [x] Inspect staged content and review required branch protections and
  any managed CodeQL scans before publishing main. Checked 2027-01-01:
  branch protection is not configured and CodeQL default setup is
  `not-configured`; administrator settings were left unchanged.
- [x] Verify origin/main, freeze the full SHA and require it in every
  manual run. Final SHA `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; all
  18 required workflows succeeded on it with recorded attempts, jobs,
  skips, warning disposition and artifacts. The metadata update ran
  after publication without moving the tag.
- [x] Review candidate changelog/release notes, legal attribution,
  branding/design-token assets and AppStream/Windows/Android resource
  changes. Static validators passed on the final SHA; manual visual,
  PE-resource/installer and device checks remain pending and are not
  claimed as rendered/device evidence.

## Required manual workflows

Use the following workflow filenames under `.github/workflows/`.
Review successful jobs and failures. Missing evidence keeps the gate open.

- [x] `build-linux.yml` with `linux_floor_toolchains=true` and
  `java_mixed_interop=true` ([53074756065](https://github.com/daviduhden/openi2pd/actions/runs/53074756065)).
  Isolated mixed exchanges passed in both directions with expected negative
  controls; reduced, compiler-floor and all eight Snark roles passed.
- [ ] `build-linux-openssl3.yml`, `build-linux-openssl4.yml`,
  `build-openbsd.yml` and `build-windows.yml` with
  `warnings_as_errors=true`. Automated lanes passed
  ([53074789501](https://github.com/daviduhden/openi2pd/actions/runs/53074789501),
  [53074818856](https://github.com/daviduhden/openi2pd/actions/runs/53074818856),
  [53074699610](https://github.com/daviduhden/openi2pd/actions/runs/53074699610),
  [53074728533](https://github.com/daviduhden/openi2pd/actions/runs/53074728533)),
  including Windows daemon/manual/install and desktop shutdown contract
  tests. Manual inspection of per-executable PE `VERSIONINFO`/icon
  resources and installer conditional optional-client shortcuts/icons
  remains open; optional Windows clients are not staged.
- [x] `validation.yml` with `perl_style=true`, all sanitizer lanes and
  fuzz smoke ([53074840331](https://github.com/daviduhden/openi2pd/actions/runs/53074840331)),
  `crypto-tsan.yml`
  ([53074977042](https://github.com/daviduhden/openi2pd/actions/runs/53074977042))
  and repository contract checks passed. Static validators cover branding
  and asset-mirror checks; manual visual review of logos, icons, terminal
  themes/`NO_COLOR`, AppStream metadata and legal attribution remains
  pending.
- [ ] `build-android.yml` with `android_ui=true` and `sign_release=true`
  ([53074670621](https://github.com/daviduhden/openi2pd/actions/runs/53074670621)).
  Same-run JVM, Lint, API 29 emulator UI/accessibility and production
  signing passed after protected-environment approval; the arm64
  certificate matched the previous production certificate. Disposable-device
  validation of launcher shortcuts, high-contrast/OLED appearance and
  internal-first storage migration remains open and is not claimed.
- [x] `packaging.yml`, `rpm-distribution.yml`, `debian-derivatives.yml`,
  `arch-artix.yml`, `apparmor-reproducibility.yml`,
  `packaging-metadata.yml` in check mode and `homebrew-formula.yml`
  passed on the final SHA
  ([53075788053](https://github.com/daviduhden/openi2pd/actions/runs/53075788053),
  [53075895259](https://github.com/daviduhden/openi2pd/actions/runs/53075895259),
  [53075190207](https://github.com/daviduhden/openi2pd/actions/runs/53075190207),
  [53075127925](https://github.com/daviduhden/openi2pd/actions/runs/53075127925),
  [53075101219](https://github.com/daviduhden/openi2pd/actions/runs/53075101219),
  [53074944577](https://github.com/daviduhden/openi2pd/actions/runs/53074944577),
  [53075064470](https://github.com/daviduhden/openi2pd/actions/runs/53075064470)).
  The pre-publication Homebrew run tested the previous release by design;
  post-publication metadata/formula/recipe validation passed on
  `4aed8768c` ([53098103552](https://github.com/daviduhden/openi2pd/actions/runs/53098103552),
  [53098398827](https://github.com/daviduhden/openi2pd/actions/runs/53098398827),
  [53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079),
  [53098443070](https://github.com/daviduhden/openi2pd/actions/runs/53098443070)).
- [x] `release-preparation.yml` with `long_soak=true`
  ([53074643554](https://github.com/daviduhden/openi2pd/actions/runs/53074643554))
  and `security.yml` from v4.2.0 to the candidate
  ([53074923896](https://github.com/daviduhden/openi2pd/actions/runs/53074923896))
  passed. Upgrade, recovery, nondefault bandwidth and router/NTCP2/SSU2 key
  preservation passed; source archive copies and reproducibility matched
  `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`.

Track experimental templates, optional bottles and platform-specific VM
coverage separately under the [support matrix](../packaging/COMPATIBILITY.md).
Require positive evidence before advertising enforcing policies, immutable
upgrades or live Java torrent exchanges. Optional Fedora VM/Atomic, Arch
clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs were
skipped. The Windows workflow does not enable or validate optional Windows
mail/IRC clients; that validation remains pending and those clients are not
staged by the release helper.

## Publish and verify

- [x] Independent static review and artifact checks resolved critical
  findings before creation of the signed annotated tag on validated main;
  remote tag absence was verified and only the signed `v4.3.0` tag was
  pushed (`f10597a4aa577bb576b607ceaa308306e1ce0616`). Manual visual
  checks remain pending.
- [x] Each extracted deliverable was matched to its run and `BUILDINFO`,
  inspected for keys/logs/private data/build leftovers, and preserved under
  native package names. Both checksum lists were computed on final bytes
  over all 102 payload/metadata files.
- [x] Draft created with `--verify-tag`, body replaced with verified results,
  reviewed and published stable/latest at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0>. All 104
  public assets were downloaded and both manifests verified all 102 listed
  files; the public APK digest matched the signed artifact.
- [x] Post-publication metadata review and tap synchronization. The
  metadata workflow ran in write mode
  ([53097192859](https://github.com/daviduhden/openi2pd/actions/runs/53097192859))
  and updated the Arch/Artix recipes, Homebrew formula and RPM source
  checksum to the verified 4.3.0 archive. The resulting post-release
  commit `4aed8768cbf81c0885303bfe98f0daf7a8383727` was pushed to `main` without moving the tag;
  packaging-metadata check
  ([53098103552](https://github.com/daviduhden/openi2pd/actions/runs/53098103552)),
  Homebrew formula
  ([53098398827](https://github.com/daviduhden/openi2pd/actions/runs/53098398827)),
  Arch/Artix
  ([53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079))
  and Fedora RPM
  ([53098443070](https://github.com/daviduhden/openi2pd/actions/runs/53098443070))
  validation passed on it. The Homebrew tap was synchronized at commit
  `961eda9e565704097937ad268c14cd5a29733c4d` and validated in run `53114167482`.

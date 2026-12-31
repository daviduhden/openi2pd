<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Stable release checklist

See the [4.2.0 release record](4.2.0.md#release-evidence) for the previous
published run IDs, skipped jobs and exact scope. This checklist tracks
the 4.3.0 candidate; every unchecked box remains open until fresh
evidence exists for the exact candidate SHA. Tags are immutable annotated
`vX.Y.Z` tags on validated `main`; create no release branches. Use the
[release process](../maintainers/release-process.md) and
[reproducible builds](../maintainers/reproducible-builds.md) for the full
procedure and verification limits.

## Current status (2026-12-31)

Publication pending. The candidate source tree identifies itself as 4.3.0;
the latest published stable release remains v4.2.0. No `v4.3.0` tag,
release, asset or checksum exists yet. The candidate includes static
changes added after the last recorded candidate run, and no fresh manual
workflow result exists for the current candidate. Earlier candidate
failures do not satisfy any checkbox below. Every unchecked item remains
open, and branding visual/AppStream/desktop/device checks are pending.

## Freeze the candidate

- [x] Record the latest public stable tag, peeled commit and release
  inventory. For 4.3.0 the baseline is v4.2.0 at
  `083c2f2357a6ffb9a871787410053f7f80e20a60` with 104 assets.
- [ ] Inspect staged content and review required branch protections and
  any managed CodeQL scans before publishing main.
  Leave administrator settings unchanged.
- [ ] Verify origin/main, freeze the full SHA and require it in every
  manual run. Record run ID, attempt, job, architecture, toolchain,
  provider, skips, warning disposition and artifact digest. Repeat the
  final campaign after any candidate change.
- [ ] Review candidate changelog/release notes, legal attribution,
  branding/design-token assets and AppStream/Windows/Android resource
  changes. Confirm static validators pass and record the still-pending
  manual visual and device checks; static validation is not rendered or
  device evidence.

## Required manual workflows

Use the following workflow filenames under `.github/workflows/`.
Review successful jobs and failures. Missing evidence keeps the gate open.

- [ ] `build-linux.yml` with `linux_floor_toolchains=true` and
  `java_mixed_interop=true`. Inspect the isolated exchanges in each
  direction separately. Require real payloads and negative controls.
- [ ] `build-linux-openssl3.yml`, `build-linux-openssl4.yml`,
  `build-openbsd.yml` and `build-windows.yml` with
  `warnings_as_errors=true`. Check daemon startup, worker admission,
  installed consumers, terminal tools and Windows Help. On Windows also
  inspect per-executable PE `VERSIONINFO`/icon resources, installer
  conditional optional-client shortcut/icon fallback and desktop
  `WM_QUERYENDSESSION`/committed `WM_ENDSESSION` shutdown; leave this open
  until Windows evidence exists.
- [ ] `validation.yml` with `perl_style=true`, all sanitizer lanes and
  fuzz smoke. Inspect leak reports, source documentation and catalogs.
  Include `crypto-tsan.yml` and the repository contract checks. Include
  branding/asset-mirror validators and prepare manual visual review of
  logos, icons, terminal themes/`NO_COLOR`, AppStream metadata and legal
  attribution; static checks do not render SVGs, inspect pixels or verify
  launcher/device/theme behavior.
- [ ] `build-android.yml` with `android_ui=true` and `sign_release=true`.
  Leave `expected_commit` and both unsigned IDs empty for a same-run
  build and signature. For a separate signing run supply all three
  together (`unsigned_artifact_id`, `unsigned_run_id`, `expected_commit`)
  and require the build and signing dispatch to share one main SHA.
  Check GitHub run and artifact metadata before download. Respect protected
  reviewer approval. Verify JNI, Lint, emulator reports and the production
  arm64 certificate against the previous signed APK. On a disposable device
  exercise the static launcher shortcuts, high-contrast/OLED appearance and
  internal-first storage/migration status; source/JVM checks are not device
  evidence.
- [ ] `packaging.yml`, `rpm-distribution.yml`, `debian-derivatives.yml`,
  `arch-artix.yml`, `apparmor-reproducibility.yml`,
  `packaging-metadata.yml` in check mode and `homebrew-formula.yml`.
  Check each package's architecture, install, upgrade, conffile behavior,
  worker permissions and service shutdown. A same-version revision test
  leaves the previous-release upgrade unverified. Before publication the
  Homebrew formula still tests the previous release.
- [ ] `release-preparation.yml` with `long_soak=true` and `security.yml`
  from the previous tag to the candidate. Confirm source archive commit,
  reproducibility, notices, SBOM scope and recovery results.
  Require both the upgrade and recovery success markers. The upgrade
  runs a build of the pinned 4.2.0 commit, then the candidate twice in
  the same isolated data directory. Check that the nondefault bandwidth
  takes effect and that configuration and router, NTCP2 and SSU2 keys
  remain intact. This leaves package migrations, paused downloads and
  Android in-place updates to separate checks.

Track experimental templates, optional bottles and platform-specific VM
coverage separately under the [support matrix](../packaging/COMPATIBILITY.md).
Require positive evidence before advertising enforcing policies, immutable
upgrades or live Java torrent exchanges. Keep failures in required jobs
blocking throughout the campaign. The current Windows workflow does not
enable or validate optional Windows mail/IRC clients; that validation
remains pending and those clients are not staged by the release helper.

## Publish and verify

- [ ] Obtain independent code, upgrade and artifact review, including the
  branding/accessibility and legal-attribution changes; manual visual
  checks remain required. Resolve critical findings before creating the
  signed annotated tag on validated main. Check remote tag absence and
  push only that tag.
- [ ] Match each extracted deliverable to its run and BUILDINFO. Inspect
  contents for keys, logs, personal data and build leftovers. Preserve
  native package names. Compute both checksum lists on final bytes.
- [ ] Prepare a draft with `gh release create --verify-tag`. Replace
  pending text in the release body with verified results, final asset
  names, limitations and upgrade instructions. Verify the draft, publish
  as stable and check latest status. Download and hash every public file.
- [ ] Use the verified source SHA-256 with the metadata workflow in write
  mode. Review its patch on main, validate the updated formula and
  recipes, then synchronize the project tap. Never move the release tag.
  Record release URL, final SHA, runs, checksums and residual risks.

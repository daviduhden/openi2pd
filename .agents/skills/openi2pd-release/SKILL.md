---
name: openi2pd-release
description: Use when preparing, validating or publishing an openi2pd stable release, version metadata, tags, release artifacts, checksums or GitHub Releases, excluding non-release subsystem changes or local build/test execution.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd stable releases

## Activate when

Use this skill for version metadata, release notes, release-readiness
records, immutable Git tags, reproducible source archives, platform
artifacts, checksums, signatures or GitHub Release publication. Read
[`../../../AGENTS.md`](../../../AGENTS.md#stable-releases-on-main) first;
it owns the permanent main-only version policy.

Only the coordinator performs commits, pushes, tags, publications or GitHub
Release operations, and only after explicit user authorization for that
specific operation in the active prompt; authorization does not carry over.
Subagents may inspect or prepare changes but report them without creating any
Git object or remote operation, and never attribute authorship or
co-authorship to an agent. Local compilation, packaging, tests, project
scripts, validators and compiler `-fsyntax-only` remain forbidden; prepare
validation for manually dispatched GitHub Actions only.

For coordinated multi-step or parallel work, follow the
[sequential prompt execution and subagent coordination policy](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
and the [openi2pd-agent-coordination](../openi2pd-agent-coordination/SKILL.md) skill.

## Inspect first

- `libi2pd/version.h`, `build/cmake_modules/Version.cmake`,
  `build/CMakeLists.txt`, `build/windows-manual/`, `Win32/Resource.rc2`,
  `build/win_installer.iss`, `android/app/build.gradle` and
  `android/tools/java25-probe/check-config.sh`.
- `RELEASE.md`, `docs/releases/4.3.1.md`, `docs/releases/4.3.0.md`,
  `docs/releases/4.2.0.md`,
  `CHANGELOG.md`, `ChangeLog`, `SECURITY.md`, `.github/SECURITY.md`,
  `README.md`, `docs/release/4.1.0-readiness.md`,
  `docs/release/4.0.0-readiness.md`, `docs/ci.md`, `.agents/audits/ci/*`,
  `.agents/audits/interoperability/INTEROPERABILITY.md`, `.agents/audits/feature-parity/FEATURE-PARITY.md` and
  `docs/upstream-sync.md`.
- `.github/workflows/release-preparation.yml`, the platform build and
  packaging workflows, `.github/actions/stage-candidate/` and the
  publication/signing inputs in `docs/android-release-signing.md`.
- `debian/changelog`, `contrib/rpm/*.spec`, `contrib/arch/**/PKGBUILD` and
  `.SRCINFO`, `contrib/artix/**/PKGBUILD` and `.SRCINFO`, the OpenBSD port
  template and the static/container manifests.
- `docs/packaging/README.md`, `COMPATIBILITY.md`, `REPRODUCIBILITY.md`,
  `DEBIAN.md`/`DEVUAN.md`/`UBUNTU.md`, `ARCH.md`/`ARTIX.md`/`PACMAN.md`,
  `FEDORA*.md`, `SELINUX.md`, `APPARMOR.md`, `HOMEBREW.md` and
  `INIT-SYSTEMS.md`; check status vocabulary and pending CI evidence.
- `git status --short --branch`, remotes, configured Git identity,
  `git tag --list`, `gh auth status`, `gh workflow list`, recent runs and
  `gh release list`.

## Reference sources

- [`../../../RELEASE.md`](../../../RELEASE.md) — release notes and the
  maintainer publication checklist.
- [`../../../docs/releases/4.3.1.md`](../../../docs/releases/4.3.1.md)
  — latest published 4.3.1 release record (exact runs, assets, digests and
  residual manual limits).
- [`../../../docs/releases/4.3.0.md`](../../../docs/releases/4.3.0.md)
  — previous published 4.3.0 evidence and artifact baseline.
- [`../../../docs/releases/4.2.0.md`](../../../docs/releases/4.2.0.md)
  — earlier published 4.2.0 evidence and artifact baseline.
- [`../../../docs/release/4.1.0-readiness.md`](../../../docs/release/4.1.0-readiness.md)
  — published 4.1.0 evidence register, artifacts and coverage limits.
- [`../../../docs/release/4.0.0-readiness.md`](../../../docs/release/4.0.0-readiness.md)
  — historical published evidence register, blockers and diagnostics.
- [`../../../docs/ci.md`](../../../docs/ci.md) — manual workflow matrix,
  artifact retention and triage rules.
- [`references/release-checklist.md`](references/release-checklist.md) —
  version, validation, artifact, checksum and publication checklist.
- [`../../../docs/design/SOCIAL-PREVIEW.md`](../../../docs/design/SOCIAL-PREVIEW.md)
  and [`../../../docs/design/BRAND-GUIDELINES.md`](../../../docs/design/BRAND-GUIDELINES.md)
  — social preview, README banner, store/screenshot and brand provenance
  rules for releases.

## Reconnaissance

Before implementing any change, including editing or publishing
preparation, follow the permanent preflight and multi-subagent
reconnaissance policy in
[AGENTS.md](../../../AGENTS.md#permanent-autonomous-development-policy):
consult .agents/tracking/TODO.md, ROADMAP.md, .agents/tracking/PROGRESS.md, AGENTS.md, applicable skills,
compatibility matrices/registers, current git status/diff and relevant
historical GitHub Actions results with read-only `gh`; launch several
read-only `explore` investigation subagents over independent areas when
subagents are available. At minimum cover version/metadata consistency,
historical compilation warnings and failures, test/runtime stability,
provider and platform coverage, interoperability, IPC/security,
torrent/storage, Android/SAF, packaging and documentation. Ask each for
exact commits, run IDs, job names, file paths and evidence; do not let them
compile, test, run project scripts/validators, use `-fsyntax-only`, dispatch
workflows, or modify tracked files.

For unavailable-subagent or concurrency-limit handling, follow
[AGENTS.md](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
and the [openi2pd-agent-coordination](../openi2pd-agent-coordination/SKILL.md)
skill without abandoning pending tasks.

## Parallel implementation

- The coordinator owns `AGENTS.md`, `.agents/skills/README.md`, version
  policy, tracking files and all Git/tag/release operations.
- Split independent fixes by owned files: platform/build, packaging,
  Android, documentation and tracking. Do not let two workstreams edit the
  same file.
- Every candidate edit must be validated by the owning manual workflow on
  the exact commit before it can become the tag target. Do not label a
  revision validated from a different commit.
- Keep source, staged install, packages, APKs, checksums and signatures
  bound to the same full commit SHA and run/attempt identifiers.

## Conventions

- Work only on `main`; never create `release/*`, `stable/*`, `beta/*`,
  `4.0.0`, `v4.0.0`, git-flow or other version branches.
- Stable tags are annotated `vX.Y.Z` tags on the exact manually validated
  main commit, signed whenever the configured identity exists. Never move,
  replace or delete a published tag; ship corrections as a new version.
- Keep the product version centralized in `libi2pd/version.h`. Do not
  change I2P wire version, network ID, IPC version, persisted formats,
  ABI/SOVERSION or dependency versions merely for a product bump.
- Git identity, no-agent-attribution, branch and publication rules are owned
  by [AGENTS.md](../../../AGENTS.md#stable-releases-on-main) and its Hard
  rules; follow those rules instead of duplicating them here.
- Entry workflows remain `workflow_dispatch`-only; `workflow_call` is allowed
  only in dedicated `reusable-*.yml` workflows referenced by manual dispatch.
  Shared steps remain composite actions under `.github/actions/`. A tag must
  not trigger automatic CI. Publication stays manual through GitHub CLI or a
  separately authorized publish workflow.
- Generate binary artifacts only through manually dispatched CI on the
  published candidate. Verify artifact provenance, file names, checksums,
  notices, signatures, APK certificates and absence of debug/test files.
- Build workflows emit per-bundle `SHA256SUMS` records only. Compute the
  aggregate `SHA256SUMS` and `SHA512SUMS` manifests from the exact validated
  downloaded files during release assembly and verify every entry before
  upload; never describe the workflows as producing the aggregate manifests.
- Use `gh release create --draft` first, attach every verified asset,
  inspect the asset list and checksums, then publish as a normal latest
  release; never publish a stable release as a prerelease.
- `stage-candidate` requires `refs/heads/main` and checks the existing
  checkout. For an authorized candidate campaign the workflow dispatch
  ref is `main`. Device signing uses only the existing protected environment
  and secrets. Windows candidate archives are `.zip`; Linux, OpenBSD and
  source archives remain `.tar.gz`.
- To regenerate a published Windows archive from its immutable tag,
  resolve the signed tag to a commit and use its full lowercase SHA as
  `source_ref`. Review that SHA and the workflow SHA independently before
  any authorized dispatch on `main`. Compare both SHAs and the attempt
  with approval, and check the compiled manual's artifact ID and digest.
  Record only actual MSVC test cases from `ctest-msvc.xml`. An older
  source uses its default targets. After tests and installation MSYS2
  overlays the staging action from the dispatched workflow commit, and
  `stage-candidate` verifies `HEAD` against `source_ref` before writing
  that commit to BUILDINFO and the archive name. Never relabel a build
  from a later unrelated commit as the tag.
- Keep historical diagnostics and old release entries intact. Update the
  current readiness, changelog, compatibility and security statements only
  with evidence tied to the candidate SHA.
- Use exact `OpenI2Pd` in current release titles, new release notes, changelog
  entries, visible labels, dialogs/notifications/About/accessibility text,
  localized strings/store metadata, documentation prose and man-page visible
  prose. Technical identifiers, executables (`i2pd`, `i2pd-tui`, `i2pd-mail`,
  `i2pd-irc`, `i2pdctl`), package names/revisions, artifact/archive names,
  paths, `OPENI2PD_*` variables, repository/workflow names, IDs,
  `dev.uhden.i2pd`, the frozen `open-i2pd` token and existing `OpenI2Pd`
  technical identifiers remain unchanged; never global-replace lowercase
  `openi2pd`. Historical prose, release notes, changelog entries,
  audit/provenance records, prior tags and artifacts retain original spelling.
  Keep the supplied canonical vector wordmark/logo artwork and
  `logo-original.png` unchanged (no vector-wordmark redesign or retyping in
  this release); terminal live-text marks and SVG accessible titles use
  `OpenI2Pd`. Generate social-preview raster artifacts only in authorized CI,
  never locally or in static-only sessions.
- Keep `RELEASE.md` and the GitHub release body unwrapped: one paragraph or
  list item per source line, with blank lines between blocks and code
  fences/tables preserved, so GitHub does not insert hard line breaks into
  rendered prose. Update the published release body from the same file.

## Known issues and decisions

- Release visual hygiene (2027-01-01, static): release/readme/social/store
  presentation uses canonical assets under `assets/branding/` and the
  byte-identical docs mirror, with no external tracking pixels, counters,
  external fonts/icon fonts, badge bloat or unverified claims. GitHub social
  preview source is `assets/branding/github/social-preview.svg` (1280×640);
  raster generation occurs only in authorized CI, never locally or in
  static-only sessions, and upload requires explicit authorization. Keep
  Fastlane title `OpenI2Pd` and sanitized current OpenI2Pd
  screenshots/metadata (no old purple i2pd web-console imagery or private
  data); editorial/store/platform visual acceptance remains pending until
  actually performed. Preserve the untouched supplied `logo-original.png`
  provenance/C2PA disclosure, canonical palette/lockup checks in manual CI
  and the supplied vector wordmark artwork unchanged.

Use sign_release=false for preliminary Android checks. The production
unsigned artifact requires sign_release=true. Dispatch the full signing
build on the unchanged SHA after the other required jobs pass.

Pin the previous release by its peeled commit in the recovery job.
Review both versions' startup markers and numeric bandwidth logs before
changing the fixture. Verify applied settings separately from file
digests across the first upgraded launch and the following restart.
Keep package and APK upgrades separate from the daemon-only result.

Follow [the release checklist](../../../docs/releases/RELEASE-CHECKLIST.md).
Keep isolated tunnel exchanges separate from router startup and static
vectors. Use the [4.3.1 published notes](../../../docs/releases/4.3.1.md),
the [4.3.0 previous evidence](../../../docs/releases/4.3.0.md#release-evidence)
and the [4.2.0 earlier evidence](../../../docs/releases/4.2.0.md#release-evidence)
for the Android certificate provenance and version-code progression;
4.3.1 uses `4030103` after `4030003` (4.3.0) and `4020003` (4.2.0).
Verify the signed APK digest independently of the artifact ZIP digest.
Select only base Pacman packages and prefix each filename by its
distribution and init variant before computing checksums. Identically named
Artix packages can have different bytes. Exclude upgrade fixtures and debug
packages. Optional Windows mail/IRC clients are source-reviewed only and not
staged by the Windows release helper; ReactOS/FreeDOS remain excluded from
release artifacts until separately validated. Arch/Artix stable recipes, the
Linux Homebrew formula and the RPM `source.sha256` manifest were updated to
the verified 4.3.1 archive by metadata run `53299564819`; the rolling
Arch/Artix `openi2pd-git` recipes were refreshed to reviewed main commit
`3d8f7e374`. Post-publication recipe/formula/tap validation under
`VALIDATION-4542` passed on `942358557` and tap commit `4337827`.
GitHub-managed CodeQL default setup is enabled
(restored 2027-01-02 with explicit user authorization) for `actions`, `c-cpp`,
`go`, `java-kotlin` and `ruby` with the default query suite; record and review
its automatic push/schedule runs and alerts separately from manual validation.
Repository-owned workflows remain manual-only; any future campaign still needs
per-prompt authorization and exact-SHA evidence.

- Current release state (2027-01-02): OpenI2Pd 4.3.1 is the latest
  published stable/latest release at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1>, with signed
  annotated tag `v4.3.1` object
  `8233b9c76f0738ccd7cdd90964629b202d9bb2ea` on validated commit
  `ee73c813d375ebc586ac343dd6498cc00b90d658`, 104 verified assets, source
  archive SHA-256
  `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`
  and arm64 APK SHA-256
  `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`.
  All 18 required manual workflows plus automatic CodeQL `53280121217`
  passed (zero open alerts); validation/Linux logs had no first-party
  warnings. Metadata write run `53299564819` updated Arch/Artix/Homebrew/RPM
  pins on `main` above `3d8f7e374` without moving either tag; post-publication
  recipe/formula validation and tap synchronization passed under
  `VALIDATION-4542` on `942358557` (packaging-metadata `53302581219`,
  Homebrew `53302644514`, Arch/Artix `53321324171`, Fedora `53303921190`)
  and tap commit `4337827` (`53302665808`). The previous `v4.3.0` remains immutable at tag object
  `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; preserve its historical
  evidence below. Residual manual visual/PE/installer/device and
  optional-lane checks remain pending and unclaimed.
- openi2pd 4.3.0 is the previous published baseline at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0> with 104
  assets; signed tag `v4.3.0` (object
  `f10597a4aa577bb576b607ceaa308306e1ce0616`) points to
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` (published 2027-01-01).
  See the [4.3.0 record](../../../docs/releases/4.3.0.md#release-evidence)
  for its exact run IDs, checksums and residual manual limits. The
  post-release metadata commit `4aed8768c` passed packaging metadata,
  Homebrew, Arch/Artix and Fedora validation; the tap is at
  `961eda9e565704097937ad268c14cd5a29733c4d` (run `53114167482`). It uses
  network ID 2, I2P 0.9.71, IPC 8 and Android base versionCode 4030000
  (arm64 split 4030003). Check ABI offsets and the production certificate
  before accepting an upgrade.
- openi2pd 4.2.0 is an earlier published baseline at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0> on
  `083c2f2357a6ffb9a871787410053f7f80e20a60`.
- openi2pd 4.1.0 is published at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0> with 24
  assets; immutable signed annotated tag `v4.1.0` (tag object
  `a477466f95ee11db67db3d26ebfbd8bfc53562a1`) points to validated `main`
  commit `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa` (published
  2026-12-23). The complete manual matrix passed on that commit: Linux
  `51190970289`, OpenSSL 3.x `51190974980`, OpenSSL 4.x `51190980762`,
  OpenBSD `51190985222`, Windows `51190990029`, Android `51190994599`
  (including protected production signer), Validation `51190964832`,
  Packaging `51190999793`, Release preparation `51191005202`, Security
  `51191011450`, Instrumented OpenSSL TSan `51191016554` and Agent
  Knowledge `51191021513`. At the published 4.1.0 tag, `libi2pd/version.h`
  defined 4.1.0 and I2P 0.9.70 with network ID 2, IPC version 6 and
  unchanged persisted/wire formats. The following Android evidence
  belongs to the published 4.1.0 release.
  Android retained `dev.uhden.i2pd` and namespace `dev.uhden.i2pd.router`
  with versionName 4.1.0, arm64-v8a signed versionCode 4010003, x86_64
  4010004 and universal 4010005 (verified but not published), and
  certificate `7d601c2b...`. The signed APK SHA-256 is
  `54bbc76b3bd6640d6b32eb6485052f8a2eb33c4938cef2b47a22a7566393bfce`.
- openi2pd 4.0.0 is historical at
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.0.0> with 23
  assets; immutable signed tag `v4.0.0` points to
  `993377e84384c33cde1e343edfdc34dce2fcc51b`. Post-tag workflow-only
  fixes on `main` corrected the Android signer without moving that tag.
  Future corrections require a new immutable version tag. Reconcile the
  README, public security policies and install guide against the
  [4.2.0 evidence](../../../docs/releases/4.2.0.md#release-evidence)
  before using any earlier APK code or package list.
- The manual `Release preparation` workflow reproduces the source archive
  and runs a bounded recovery soak; it does not publish or create a tag.
- Android production signing is opt-in through the protected
  `android-openi2pd-release` environment and the existing arm64 signer.
  Never generate replacement keys or publish unsigned/debug APKs. Build
  Tools 37 `aapt2 dump badging` reports the floor as
  `minSdkVersion:'29'`, not the older `sdkVersion:'29'`, and `apksigner
  verify --print-certs` prints `V3.0 Signer: certificate SHA-256 digest:`,
  not the older `Signer #1 certificate SHA-256 digest:` label. Pin both
  exact observations so signer inspection cannot stop on a cosmetic
  output-format mismatch.
- For a signing retry, verify the original Android workflow, repository,
  main ref, run and unexpired artifact against the signing SHA. A workflow
  fix changes that SHA and requires a fresh build. Otherwise use
  `sign_release=true`, `unsigned_run_id`, `unsigned_artifact_id` and
  `expected_commit` to sign that exact artifact without rebuilding. The
  build job is skipped, BUILDINFO version/platform/commit/run are
  checked against those inputs, and protected-environment approval
  remains mandatory. Pass `github.token` explicitly to
  `actions/download-artifact`; without it the action ignores `run-id`
  and searches only the current run. Never create a branch or move the
  published tag.
- When replacing a published asset format, rebuild from the immutable tag
  with the pinned `source_ref` path (Windows) or exact verified artifact,
  compare archive entries and BUILDINFO commit/run, replace only the
  affected asset(s), regenerate aggregate `SHA256SUMS` and `SHA512SUMS`,
  and re-verify every remote digest. Record the replacement without moving
  the tag.
- Some platform combinations have no maintained release build (for example
  Linux arm64, OpenBSD arm64 or static RPM); document that limitation rather
  than inventing artifacts. The static RPM spec/branch is maintained but
  unvalidated by the current manual packaging lane, and the static Debian
  package embeds bundled-component notices in its generated DEP-5 copyright
  rather than installing a separate notice file. A platform is claimed only
  after its artifact was generated and verified from the tagged commit.
- Do not force-push, rewrite published history, delete remote branches or
  bypass repository rulesets to complete a release.
- New packaging metadata for a release is synchronized with
  `tools/scripts/update-packaging-metadata.pl` (check by default; `--write`
  only after the release source asset SHA-256 is published and verified).
  Update the Fedora specs/source checksum, `contrib/homebrew/Formula/openi2pd.rb`
  and the tap copy, OpenBSD tag, Arch/Artix `PKGBUILD`/paired `.SRCINFO`,
  man pages and `i2pdctl` together; never invent checksums or update
  historical readiness/release records. `pkgrel` increments on packaging-only
  changes and resets on a new `pkgver`; do not add epochs casually. Archive
  and Artix packages use `openi2pd` names with conflicts/provides against
  upstream `i2pd`; no AUR, Arch/Artix repository, Fedora/COPR, Debian/PPA or
  bottle publication is part of release preparation. Manual pre-release RPM
  CI builds a deterministic archive from the current commit without altering
  the tracked release checksum. SELinux enforcing, AppArmor enforcing, Devuan
  SysV, Artix init variants and rpm-ostree/bootc multi-deployment behavior
  must be validated in real booted VMs/containers, not inferred from
  container builds, static metadata or historical runs. The Homebrew tap is
  Linux-only until upstream supports macOS; no macOS bottle is claimed.
  Source-archive reproducibility (`git archive` + `gzip -n`) does not imply
  reproducible binary packages; require pinned inputs, prefix maps and a
  two-build `diffoscope` report before claiming that.

- The 2026-12-24 audit found first-party warnings and capability skips in the
  successful `79cf34a95` matrix while strict warning inputs were off. Release
  preparation must require fresh manual CI on the exact candidate SHA with
  strict-warning lanes where claimed, treat successful-job warnings and
  skipped tests as open evidence, and never attribute historical remote-run
  results to unpublished worktree changes.

## Do not

- Do not create any version or release branch, tag a non-validated commit,
  move a published tag, or create a prerelease for a stable version.
- Do not modify `user.name`, `user.email`, signing settings, licenses or
  copyright notices to complete publication.
- Do not compile, run tests, Gradle, sanitizers, packaging, project scripts,
  validators or compiler `-fsyntax-only` locally; do not dispatch automatic
  triggers, publish without active-prompt authorization or expose secrets in
  logs/artifacts.
- Do not upload test executables, build caches, private keys, credentials
  or unsigned APKs as release assets.

## Prepare for CI

The complete manual matrix is listed in
[`references/release-checklist.md`](references/release-checklist.md).
Dispatch on the published candidate SHA, record run IDs, inspect failed
and successful-step warnings, verify all required gates, then create the
annotated signed tag and generate release assets from that exact commit.

## Tracking

Record candidate commits, run IDs/results, release decisions and remaining
blockers in `.agents/tracking/PROGRESS.md`, `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/audits/ci/` and
the [current checklist](../../../docs/releases/RELEASE-CHECKLIST.md).
Keep earlier readiness registers historical. Follow the coordinator-owned
tracking rules in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).

## References

- [Release checklist](references/release-checklist.md)
- [Stable release policy](../../../AGENTS.md#stable-releases-on-main)
- [Manual CI policy](../../../docs/ci.md)
- [Release notes](../../../RELEASE.md)

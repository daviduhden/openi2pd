<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: GitHub security integration.

Documents repository security features, local configuration and administrator actions.
-->

# GitHub security integration

The [4.3.0 release record](../releases/4.3.0.md#release-evidence) is the
current candidate record; its evidence section remains pending until the
manual validation campaign, signed `v4.3.0` tag and production signing
complete. The [4.2.0 release record](../releases/4.2.0.md#release-evidence)
identifies the signed `v4.2.0` tag, the Android signing job and the
checksums for the previous source archive and signed APK.

This page records the audited GitHub security configuration and the local
integration added to the repository. Local configuration is versioned here;
repository settings that require an administrator are listed separately and
are not changed by repository files. Remote observations below were read on
2026-12-19 and supplemented on December 24–30, 2026. They can change
without a local commit.

## Repository layout and dependency coverage

The project contains C++23, Java 25, AIDL, Android XML, Gradle, Perl, POSIX
shell, CMake, Docker, and packaging/service definitions. There are no
JavaScript, Python, Rust, .NET or Composer manifests. The root Go module
contains the cgo adapter and its link check with no third-party Go modules.
Ruby is limited to the
Homebrew formula (`contrib/homebrew/Formula/openi2pd.rb`).

| Surface | Files | GitHub coverage | Notes |
| --- | --- | --- | --- |
| C/C++23 | `libi2pd/`, `libi2pd_client/`, `privsep/`, `daemon/`, `tui/`, `tools/`, JNI, tests | CodeQL `c-cpp`; existing compiler/sanitizer/fuzzer lanes | System libraries are found through CMake, not a package lock. |
| Java 25 / Android | `android/` (`build.gradle`, Java, AIDL, XML) | Dependabot `gradle`; CodeQL `java-kotlin` | Android SDK/NDK/build-tools/CMake versions are build inputs, not Maven dependencies. |
| vcpkg manifest | `contrib/ci/android/vcpkg.json` | Dependabot `vcpkg` (`builtin-baseline` only) | The `build-android.yml` `VCPKG_COMMIT` env pin and both checkout steps use the same commit; update the manifest baseline, env pin and lockstep review together. |
| GitHub Actions | `.github/workflows/`, `.github/actions/` | Dependabot `github-actions`; CodeQL `actions` | All remote actions are SHA-pinned; Dependabot checks external references inside composite actions. |
| Ruby formula | `contrib/homebrew/Formula/openi2pd.rb` | CodeQL `ruby` | Ruby analysis covers the Linux Homebrew formula; the tap mirror remains synchronized manually and by the metadata checker. |
| Dockerfile | `contrib/docker/Dockerfile` | Dependabot `docker` | Only `FROM` tags are managed; `apk add` package versions remain manual. |
| CMake/system libraries | `build/CMakeLists.txt`, packaging specs | Not automatically detected by Dependabot/dependency graph | Boost, OpenSSL/LibreSSL, zlib, MiniUPnPc, ncurses, Perl, Debian/RPM/OpenBSD packages remain manual inputs tracked in `docs/dependencies.md`. |
| Perl, shell, CMake, AIDL, XML, packaging | Various | Not supported by CodeQL | Covered by existing compile-free contracts, ShellCheck, optional Perl::Critic, compiler warnings and sanitizer/fuzzer lanes. |

Dependency graph and Dependabot alerts/security updates are distinct features:
a versioned `dependabot.yml` configures version updates only. Dependency graph
is populated from supported manifests; C++ CMake finds are not detected, and
no artificial manifest is created for them. Gradle has no dependency lockfile
or verification metadata in this tree; adding one would be a separate build
change. vcpkg dependency submission is not enabled, so full transitive vcpkg
coverage is not claimed.

## Local configuration added

- `.github/SECURITY.md` documents supported versions, private reporting,
  scope, external dependencies, coordinated disclosure, and secret exposure.
- `.github/ISSUE_TEMPLATE/config.yml` keeps ordinary blank issues enabled and
  links security reports to GitHub Private Vulnerability Reporting.
- `.github/dependabot.yml` configures supported ecosystems present in the
  repository: `github-actions` at `/` and `/.github/actions/*`,
  `gradle` at `/android`, `docker` at
  `/contrib/docker`, and `vcpkg` at `/contrib/ci/android`. Version updates use
  a seven-day cooldown so a just-published release can be reviewed before a
  pull request opens; security updates are separate and are not disabled or
  ignored. Updates are grouped for minor/patch within official actions,
  third-party actions, Android runtime libraries, and Android test libraries;
  major updates and the Gradle wrapper/AGP stay separate for review. No
  security update is ignored.
- `.github/workflows/security.yml` is a manual-only (`workflow_dispatch`)
  dependency review workflow using `actions/dependency-review-action` with
  explicit `base_ref`/`head_ref` inputs, `license-check: false` because the
  project has no license policy, and `fail-on-severity: high`. Before the
  action runs, `git rev-parse`/a bounded `git fetch` resolves each input to a
  full 40-hex commit SHA and rejects malformed SHA-like values (including a
  39-character value), ambiguous refs, and unresolved refs with explicit
  diagnostics; only the resolved SHAs reach the action. Its independent `sbom`
  job exports the dependency graph SBOM through the asynchronous
  `generate-report`/`fetch-report` API, validates SPDX 2.3 JSON, writes
  `SHA256SUMS`, and uploads a short-retention artifact. It does not trigger on
  pull requests because this repository requires all workflows to be
  manual-only.
- `.gitignore` and `.dockerignore` ignore common local key, keystore, backup,
  and environment files. They do not exclude checked-in public certificates.
- Actions hardening updates are described under "Actions hardening" below.

## Remote security status observed on 2026-12-19 (supplemented 2026-12-24)

| Feature | Observed state | Action |
| --- | --- | --- |
| Security policy | Recognized at `security/policy` (`isSecurityPolicyEnabled: true`) | Keep the policy and entry links current. |
| Private Vulnerability Reporting | Enabled (`{"enabled":true}`) | No action; linked from policy and issue config. |
| Dependabot alerts | Enabled (`GET /vulnerability-alerts` returned 204) | No action. |
| Dependabot security updates | Enabled in repository `security_and_analysis` | No action. |
| Dependabot version updates | Active; update jobs succeeded and the initial Gradle Wrapper, Alpine and vcpkg baseline PRs were merged | Run manual CI on the merged revision; the vcpkg `VCPKG_COMMIT` pin has been synchronized with the merged baseline. |
| Secret scanning | Enabled | No action. |
| Push protection | Enabled | No action. |
| Secret scanning non-provider patterns | Disabled; repository API update did not change the state | No action; enable through the UI only if the plan provides it. |
| Secret scanning validity checks | Disabled; repository API update did not change the state | No action; enable through the UI only if the plan provides it. |
| Secret scanning alerts | No open alerts reported by read-only API query | Review any future alert individually; never dismiss without analysis. |
| Dependabot alerts | No open alerts reported by read-only API query | Review future alerts individually. |
| CodeQL default setup | Configured with `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`, default suite, weekly schedule; initial setup and push scans succeeded with 0 open alerts at observation, including push run `51827554483` on `3f38dff16` (2026-12-26). Run `51494472215` recorded a JavaScript/TypeScript (JS/TS, `javascript-typescript`) configuration anomaly and cancelled runs; cancelled runs are not validation evidence. | Retained as the single CodeQL mechanism; see CodeQL section. |
| Code scanning alerts | No open alerts reported by read-only API query | Review future alerts individually. |
| Repository security advisories | None listed | Use the procedure in [vulnerability management](vulnerability-management.md). |
| Default workflow token permissions | `read`; no GitHub Actions PR approval | Suitable; keep read-only defaults. |
| Fork PR workflow approval | First-time contributors require approval | Keep approval enabled; manual-only workflows already avoid fork execution. |
| Actions allowed / SHA pinning | All actions allowed; `sha_pinning_required: true` | Keep every remote action pinned to a full commit SHA. |
| Base image pinning | Dockerfile uses `alpine:3.25.1`; optional `packaging.yml` static digest input still names the reviewed `alpine:3.24.4` digest | Keep tag updates explicit; review and rotate the optional static digest separately. |
| Repository rulesets | Active ruleset `Protect main from deletion and force pushes` blocks branch deletion and non-fast-forward updates on `refs/heads/main` | Keep normal pushes available for the sole maintainer. |
| Branch protection on `main` | No classic branch protection; covered by the active repository ruleset | No additional required checks because CI is manual-only. |
| Release environment | `android-openi2pd-release` has required reviewer `daviduhden`, branch policy, `prevent_self_review: false`, admin bypass allowed | Keep signing secrets only in this environment; resolve the approval-policy mismatch before production signing. |
| Validation environment | `validation-supervisor` exists with no protection rules, `prevent_self_review: false` and `can_admins_bypass: true`; repository variables are pinned to `build-linux.yml` and `d309dd6ef8da1d821c13eb0cacbd357e8b04bb48` | Protected configuration is required by [SUPERVISOR-APPROVAL](../ci/SUPERVISOR-APPROVAL.md) before any campaign dispatch. |
| Release tags/assets | `v4.2.0` published December 27, 2026 with 104 assets, including a signed Android arm64-v8a APK, an SPDX SBOM, `SHA256SUMS` and `SHA512SUMS`. Previous releases include `v4.1.0` (24 assets) and `v4.0.0` (23 assets). | No Artifact Attestation or independent SBOM signature is published. Verify the signed tag and APK certificate separately. |

## Security advisories and private reporting

Use GitHub Private Vulnerability Reporting as the primary channel. The
maintainer procedure, version/changelog alignment, CVE request boundary, and
sensitive-data rules are in
[Vulnerability management and security advisories](vulnerability-management.md).
No advisory or CVE request is performed by repository configuration or by
unattended workflows.

## Dependabot behavior

- **Alerts** and **security updates** are repository settings; they are
  enabled remotely and are not controlled by `.github/dependabot.yml`.
- **Version updates** are controlled by `.github/dependabot.yml`. They are
  scheduled updates, not GitHub Actions workflows, so they do not add a
  workflow trigger. Because every build/test workflow is manual-only,
  Dependabot pull requests receive no automatic CI result; dispatch the
  relevant manual workflow on the published revision before merging a
  dependency update. Dependabot baseline updates for vcpkg must be paired
  with the `VCPKG_COMMIT`/workflow pin update in `build-android.yml`.
- Dependabot does not update CMake system libraries, Debian/RPM/OpenBSD
  packaging floors, Android SDK/NDK/CMake packages, or the paired vcpkg
  checkout refs. Update those in coordinated maintenance changes and keep
  `docs/dependencies.md` and the package metadata consistent.
- Dependabot uses its default labels (`dependencies`, an ecosystem label and
  SemVer labels when present) and creates the default labels as needed. No
  custom label override is configured because the repository has no
  dependency-specific labels; add `labels` only for labels that exist.
- Never add broad `ignore` rules to hide security updates. If an update is
  temporarily incompatible, document the exact blocker and follow-up.

## CodeQL and code scanning

GitHub's CodeQL default setup is configured remotely and performs
GitHub-managed scans of `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`.
The observed configuration uses the default query suite and a weekly schedule;
the initial setup scan and the scan of the published integration commit ran
with 0 open alerts at observation. The JavaScript/TypeScript (JS/TS,
`javascript-typescript`) configuration anomaly recorded in run `51494472215`
and its cancelled runs are not validation evidence; JavaScript/TypeScript is
not a maintained project language and is not one of the documented five CodeQL
languages. Default setup
automatically runs on pushes, pull requests, and a weekly schedule, which
conflicts with this repository's manual-only workflow policy; changing that
setting requires an explicit maintainer decision. The recorded decision for
this integration is to retain default setup because it provides verified
compiled-language coverage that a manual advanced workflow would have to
reproduce.

Do not add `.github/workflows/codeql.yml` while default setup is active:
GitHub documents default setup and advanced setup as mutually incompatible,
and default setup blocks CodeQL SARIF uploads that conflict with it. The
current tree therefore keeps CodeQL default setup as the single CodeQL
mechanism.

If the maintainer later decides that CodeQL must also be manual-only, switch
deliberately after reviewing the current CodeQL configurations:

1. Disable default setup in **Settings > Advanced Security > CodeQL analysis**
   (or `gh api --method PATCH repos/daviduhden/openi2pd/code-scanning/default-setup -f state=not-configured`).
2. Add a manual-only advanced workflow using SHA-pinned `github/codeql-action`
   steps and explicit C/C++ and Java build commands (the CMake entry point is
   `build/CMakeLists.txt`; Android requires JDK 25, SDK 37, NDK and vcpkg).
3. Check extraction of the Go adapter and its consumer separately from
   the Linux SWIG link. Ruby coverage is limited to the Homebrew formula.
4. Do not add Python setup or Python commands to workflows: the repository's
   compile-free policy rejects Python in workflow text.
5. Update `tools/scripts/check-workflows.pl` and the CI skill contracts before
   publishing the new workflow.

The code is compiled and tested by existing manual workflows; a CodeQL scan is
not a substitute for those builds, sanitizers, fuzzers, or static source
contracts:
- `openi2pd-memory-security` and kernel compiler warnings are the primary C++
  checks, together with ASan/UBSan/TSan and fifteen libFuzzer targets.
- Android Java 25, Lint, JVM tests, APK checks, and JNI ABI comparison run in
  the manual Android workflow.
- GitHub Actions syntax/security uses the repository's `check-workflows.pl`,
  and maintainers can run `actionlint`, `zizmor`, and `yamllint` locally as
  documented in `docs/ci.md`.

### SARIF and non-CodeQL languages

CodeQL does not support Perl, CMake, plain shell, AIDL, or packaging metadata.
No third-party SARIF uploader is added:

- ShellCheck and Perl::Critic are maintained linters used by the optional
  quality/service lanes, but they do not emit SARIF natively and are not
  specialized security analyzers.
- `zizmor` supports SARIF, but CodeQL `actions` analysis is already enabled
  and a second workflow-security scanner would duplicate diagnostics. Use
  `zizmor` locally as documented in `docs/ci.md`.
- Adding unmaintained converters or a new external service would violate the
  project's offline/reproducibility constraints. Revisit SARIF if a
  maintained analyzer produces uniquely valuable findings without overlap.

## Actions hardening

The existing workflows already use top-level `permissions: contents: read`,
SHA-pinned remote actions with version comments, `persist-credentials: false`
on every checkout, explicit job timeouts, and a manual-only trigger policy.
This change also:

- passes the OpenBSD `warnings_as_errors` dispatch input through a typed
  `ON`/`OFF` environment value and validates it in the VM shell, removing
  direct template interpolation from `run:` blocks;
- removes ShellCheck SC2337 pipefail races in the Android APK and Debian
  package assertions;
- records explicit retention on the remaining diagnostic/release uploads;
- includes the NDK/vcpkg pin and Android SDK CMake version in cache keys so
  toolchain updates cannot silently restore stale caches;
- corrects the Cygwin action version comment to `v7.0.0` and documents it in
  the CI skill;
- keeps fuzzer summaries free of raw stderr content, retaining full logs only
  in short-retention artifacts;
- makes the agent-maintenance concurrency group stable and non-cancelling.

The manual dependency review workflow uses a SHA-pinned dependency review
action and does not require pull-request event triggers.

## Supply-chain evaluation

- **Checksums and manifests:** packaging and Android release jobs already
  emit `SHA256SUMS` and reproduction/provenance records. These are CI
  records, not independent attestations.
- **Artifact attestations / SLSA:** useful when a real GitHub Release
  publication process is established. Do not add attestation steps to
  ordinary test builds or change the isolated signing job without explicit
  authorization; it currently has only `actions: read` for downloading the
  explicitly selected unsigned artifact and no repository checkout or write
  permission. The Android release signing guide documents manual artifact
  attachment and `build-provenance.json`.
- **OIDC:** no cloud registry or deployment target is configured, so no
  additional OIDC trust is introduced.
- **SBOM:** the manual `sbom` job in `.github/workflows/security.yml`
  requests a repository SBOM with `dependency-graph/sbom/generate-report`,
  fetches the ready SPDX 2.3 JSON through the returned `sbom_url`, validates
  the document and uploads it with `SHA256SUMS`. This uses the asynchronous
  flow after the synchronous SBOM API deprecation. It covers the supported
  ecosystems above, not CMake system libraries or packaging manifests; do not
  present it as a complete C++ dependency SBOM.
- **OpenSSF Scorecard:** not added. It requires a workflow/service integration
  that would add an automatic trigger or extra manual dependency for limited
  value while release attestations are not authorized. Review it when an
  attestation process exists.
- **Reproducible builds:** not claimed. Several manual lanes intentionally
  track moving toolchains or latest Homebrew/runner packages, and the vcpkg
  checkout and Docker base tags are pinned separately from package changes.

## Administrator actions

Repository files cannot change remote-only settings. The following actions
were applied to the repository configuration on 2026-12-19; remaining
follow-up is listed after them.

### Applied remote settings

- **Actions SHA pinning:** enabled
  `sha_pinning_required: true`; all remote workflows already use full SHA
  pins with version comments.
- **Main branch ruleset:** created active ruleset
  `Protect main from deletion and force pushes` targeting `refs/heads/main`
  with `deletion` and `non_fast_forward` rules. It allows normal fast-forward
  pushes by the sole maintainer and does not require automatic status checks.
- **Secret scanning optional features:** non-provider patterns and validity
  checks remain disabled after a repository API update attempt; availability
  appears to be plan-limited. No path exclusions or custom patterns were
  added.
- **CodeQL default setup decision:** retained as the single CodeQL mechanism
  with `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`; no incompatible
  advanced workflow or SARIF upload was added. Run `51494472215` is recorded
  for its JavaScript/TypeScript configuration anomaly and cancelled runs, not
  as validation evidence.
- **Dependabot labels:** Dependabot created its default `dependencies`,
  ecosystem and SemVer labels as needed. Custom label overrides remain
  unnecessary.
- **Release environment:** `android-openi2pd-release` retains its required
  reviewer and branch policy; signing secrets stay scoped to that environment.

### Remaining follow-up

1. **Validate the merged Dependabot updates manually.** Run the affected
   manual Android, Container and Packaging workflows on the merged revision.
   The vcpkg baseline update required and received a synchronized
   `VCPKG_COMMIT` change in `.github/workflows/build-android.yml`; every future
   baseline update must do the same.
2. **Dispatch the manual Security workflow** after publication to validate
   dependency review and the new SPDX SBOM export job:
   ```sh
   gh workflow run "Security" --ref main \
     -f base_ref=main -f head_ref=<reviewed-branch-or-sha>
   ```
3. **Run the normal manual validation workflows on each future published
   revision.** The default manual matrix on `79cf34a95` passed on
   2026-12-24: Linux `51612661346`, OpenSSL 3.x `51612666995`, OpenSSL 4.x
   `51612672699`, OpenBSD `51612678445`, Windows `51612683882`, Android
   `51612689906`, Validation `51612695801`, Packaging `51612650351`,
   Arch/Artix `51612639313`, Fedora `51612645099`, Homebrew `51614061005`,
   reproducibility `51612724948`, metadata `51612719187`, Security
   `51612745096`, Agent Knowledge `51612656071` and CodeQL `51612638714`.
   Opt-in VM, service-start, enforcing AppArmor/SELinux, clean-chroot/piuparts,
   Android UI/signing and Ubuntu upgrade lanes remained pending. The 4.0.0
   candidate matrix completed on
   `993377e84384c33cde1e343edfdc34dce2fcc51b`. The historical revision
   `a5361a4e0afafcd8ea3b89a0c8edd15f6bb6783b` had CodeQL-only status.
   For 4.2.0, [Security](https://github.com/daviduhden/openi2pd/actions/runs/52054832785)
   and [CodeQL](https://github.com/daviduhden/openi2pd/actions/runs/52054815684)
   passed on `083c2f235`. The Go extractor reported a missing Boost header
   for the legacy wrapper.
4. **Enable optional secret scanning features through the UI** only if the
   plan later offers them; do not add exclusions that hide credentials.
5. **Custom patterns:** none configured; the provider patterns cover standard
   credentials, while a project-specific PEM/key regex would flag the
   documented synthetic family key example and test fixtures and needs a
   narrower validated design first.
6. **Release supply chain.** The 4.2.0 checksum lists cover 102 files.
   They provide integrity checks. The SBOM describes the dependency graph
   and does not attest to the contents of each binary.

## Validation status

Review branch protection and scanning settings directly on GitHub.
Repository files describe intended settings. Record observed settings
separately from workflow results on the published revision.

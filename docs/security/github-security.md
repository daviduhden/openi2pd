<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: GitHub security integration.

Documents repository security features, local configuration and administrator actions.
-->

# GitHub security integration

This page records the audited GitHub security configuration and the local
integration added to the repository. Local configuration is versioned here;
repository settings that require an administrator are listed separately and
are not changed by repository files. Remote observations below were read on
2026-12-19 and can change without a local commit.

## Repository layout and dependency coverage

The project contains C++23, Java 25, AIDL, Android XML, Gradle, Perl, POSIX
shell, CMake, Docker, and packaging/service definitions. There are no
JavaScript, Python, Rust, Go module, Ruby, .NET, or Composer manifests. The
only Go file is unwired legacy wrapper code with no `go.mod`.

| Surface | Files | GitHub coverage | Notes |
| --- | --- | --- | --- |
| C/C++23 | `libi2pd/`, `libi2pd_client/`, `privsep/`, `daemon/`, `tui/`, `tools/`, JNI, tests | CodeQL `c-cpp`; existing compiler/sanitizer/fuzzer lanes | System libraries are found through CMake, not a package lock. |
| Java 25 / Android | `android/` (`build.gradle`, Java, AIDL, XML) | Dependabot `gradle`; CodeQL `java-kotlin` | Android SDK/NDK/build-tools/CMake versions are build inputs, not Maven dependencies. |
| vcpkg manifest | `contrib/ci/android/vcpkg.json` | Dependabot `vcpkg` (`builtin-baseline` only) | The `build-android.yml` `VCPKG_COMMIT` env pin and both checkout steps use the same commit; update the manifest baseline, env pin and lockstep review together. |
| GitHub Actions | `.github/workflows/`, `.github/actions/` | Dependabot `github-actions`; CodeQL `actions` | All remote actions are SHA-pinned; local actions are ignored by Dependabot. |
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
  repository: `github-actions` at `/`, `gradle` at `/android`, `docker` at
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
  project has no license policy, and `fail-on-severity: high`. It does not
  trigger on pull requests because this repository requires all workflows to
  be manual-only.
- `.gitignore` and `.dockerignore` ignore common local key, keystore, backup,
  and environment files. They do not exclude checked-in public certificates.
- Actions hardening updates are described under "Actions hardening" below.

## Remote security status observed on 2026-12-19

| Feature | Observed state | Action |
| --- | --- | --- |
| Private Vulnerability Reporting | Enabled (`{"enabled":true}`) | No action; linked from policy and issue config. |
| Dependabot alerts | Enabled (`GET /vulnerability-alerts` returned 204) | No action. |
| Dependabot security updates | Enabled in repository `security_and_analysis` | No action. |
| Secret scanning | Enabled | No action. |
| Push protection | Enabled | No action. |
| Secret scanning non-provider patterns | Disabled | Administrator may enable if available for the plan. |
| Secret scanning validity checks | Disabled | Administrator may enable if available for the plan. |
| Secret scanning alerts | No open alerts reported by read-only API query | Review any future alert individually; never dismiss without analysis. |
| Dependabot alerts | No open alerts reported by read-only API query | Review future alerts individually. |
| CodeQL default setup | Configured; initial GitHub-managed setup run succeeded for `c-cpp`, `java-kotlin`, `actions`, and `go` with 0 open code-scanning alerts at observation | See CodeQL section before switching setup type. |
| Code scanning alerts | No open alerts reported by read-only API query | Review future alerts individually. |
| Repository security advisories | None listed | Use the procedure in [vulnerability management](vulnerability-management.md). |
| Default workflow token permissions | `read`; no GitHub Actions PR approval | Suitable; keep read-only defaults. |
| Fork PR workflow approval | First-time contributors require approval | Keep approval enabled; manual-only workflows already avoid fork execution. |
| Actions allowed / SHA pinning | All actions allowed; `sha_pinning_required: false` | Administrator can enable full-length SHA pinning enforcement. |
| Base image pinning | `FROM alpine:3.24.4` tags; optional pinned digests in `packaging.yml` | Keep tag updates explicit; pinned static images remain opt-in. |
| Branch protection on `main` | Not protected (404) | Administrator decision; no required checks exist because CI is manual-only. |
| Repository rulesets | None | Administrator decision; avoid rules that block the sole maintainer. |
| Release environment | `android-openi2pd-release` has required reviewer `daviduhden`, branch policy, admin bypass allowed | Verify approver policy and keep signing secrets only in this environment. |
| Release tags/assets | None published | No attestation or SBOM release gate yet. |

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

GitHub's CodeQL default setup is currently configured remotely and performs
GitHub-managed scans of the languages it detects. Default setup automatically
runs on pushes, pull requests, and a weekly schedule, which conflicts with this
repository's manual-only workflow policy; however, changing that setting is an
administrative action and is not performed by this change.

Do not add `.github/workflows/codeql.yml` while default setup is active:
GitHub documents default setup and advanced setup as mutually incompatible,
and default setup blocks CodeQL SARIF uploads that conflict with it. The
current local tree therefore keeps CodeQL default setup as the single CodeQL
mechanism.

If the maintainer decides that CodeQL must also be manual-only, switch
deliberately after reviewing the current CodeQL configurations:

1. Disable default setup in **Settings > Advanced Security > CodeQL analysis**
   (or `gh api --method PATCH repos/daviduhden/openi2pd/code-scanning/default-setup -f state=not-configured`).
2. Add a manual-only advanced workflow using SHA-pinned `github/codeql-action`
   steps and explicit C/C++ and Java build commands (the CMake entry point is
   `build/CMakeLists.txt`; Android requires JDK 25, SDK 37, NDK and vcpkg).
3. Keep `language: actions` and `go` only if valuable; the Go file is unwired.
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
  authorization; it currently has `permissions: {}` and no repository
  checkout. The Android release signing guide documents manual artifact
  attachment and `build-provenance.json`.
- **OIDC:** no cloud registry or deployment target is configured, so no
  additional OIDC trust is introduced.
- **SBOM:** GitHub dependency graph can export an SPDX SBOM on demand
  (`gh api repos/daviduhden/openi2pd/dependency-graph/sbom`). It covers the
  supported ecosystems above, not CMake system libraries or packaging
  manifests; do not present it as a complete C++ dependency SBOM.
- **OpenSSF Scorecard:** not added. It requires a workflow/service integration
  that would add an automatic trigger or extra manual dependency for limited
  value while releases are not published. Review it when a release/attestation
  process exists.
- **Reproducible builds:** not claimed. Several manual lanes intentionally
  track moving toolchains or latest Homebrew/runner packages, and the vcpkg
  checkout and Docker base tags are pinned separately from package changes.

## Administrator actions

The following settings are remote-only; repository files cannot change them.
They are listed in priority order for the repository owner and are not executed
by this task.

1. **Review CodeQL default setup vs manual-only policy.** Use **Settings >
   Advanced Security > CodeQL analysis** and decide whether to retain default
   setup or switch to a manual advanced workflow. Verify the languages list
   and wait for the initial analysis to finish before interpreting alerts.
2. **Enable Actions SHA pinning enforcement.** In **Settings > Actions >
   General > Actions permissions**, enable **Require actions to be pinned to a
   full-length commit SHA**, or run:
   ```sh
   gh api --method PUT repos/daviduhden/openi2pd/actions/permissions \
     -F enabled=true -F allowed_actions=all -F sha_pinning_required=true
   ```
   The repository already SHA-pins all actions; this prevents a future
   unpinned action from running.
3. **Decide on `main` protection/rulesets.** Currently `main` is unprotected
   and no ruleset exists. For a single-maintainer manual-only repository,
   useful low-friction protections are blocking force pushes and branch
   deletion while allowing the owner to merge directly. Avoid requiring
   status checks from automatic PR workflows that do not exist, and avoid
   mandatory review requirements that would block the sole maintainer. Commit
   signing and linear history are optional policy choices, not prerequisites
   for the current manual workflow. Configure via
   **Settings > Branches/Rulesets**, then verify:
   ```sh
   gh api repos/daviduhden/openi2pd/branches/main/protection
   gh api repos/daviduhden/openi2pd/rulesets
   ```
4. **Optionally enable advanced secret scanning features.** If available for
   the repository plan, enable non-provider patterns and validity checks in
   **Settings > Code security and analysis**. Do not add path exclusions that
   hide real credentials; review alerts individually. Custom patterns are not
   configured: the provider patterns cover standard credentials, while a
   project-specific PEM/key regex would flag the documented synthetic family
   key example and test fixtures and needs a narrower validated design first.
5. **Optionally customize Dependabot labels.** Dependabot creates its default
   `dependencies`, ecosystem and SemVer labels when needed. If the repository
   adopts custom dependency labels, create them first and then add them to
   `labels` in each `.github/dependabot.yml` update entry.
6. **Verify the release environment.** The `android-openi2pd-release`
   environment has a required reviewer and branch policy; confirm that only
   the intended owner can approve releases and that secrets are scoped to
   that environment.
7. **Commit and push the local security files, then manually dispatch the
   affected workflows.** Do not dispatch from uncommitted code or treat an
   earlier run as validation of this change. Run:
   ```sh
   gh workflow run "Security" --ref main \
     -f base_ref=main -f head_ref=<reviewed-branch-or-sha>
   ```
   and the normal manual validation workflows on the published revision.

## Validation status

Local validation is limited to static checks as required by `AGENTS.md`.
`git diff --check`, YAML parsing/linting, `actionlint`, `zizmor`, the workflow
policy checker, documentation link/navigation checks, and the compile-free
security integration checker are run without compiling or executing project
tests. Remote settings observed through read-only GitHub API calls are not
re-verified by a workflow dispatch, and no public advisory or CVE was
requested or published.

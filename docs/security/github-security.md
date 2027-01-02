<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: GitHub security integration.

Documents repository security features, local configuration and
administrator checks.
-->

# GitHub security integration

This page explains the repository's public security configuration for the
latest published `v4.3.1` release and the current source tree, and the
parts a maintainer or repository administrator must verify
on GitHub. Repository settings are not stored in Git and can change without
a commit; verify them directly on the repository rather than treating this
page as live status. Operational audit logs, run inventories and internal
review coordination records belong in the repository's maintainer audit
records, not in this public guide.

## Repository layout and dependency coverage

The project contains C++23, Java 25, AIDL, Android XML, Gradle, Perl, POSIX
shell, CMake, Docker and packaging/service definitions. There are no
JavaScript, Python, Rust, .NET or Composer manifests. The root Go module
contains the cgo adapter and its link check with no third-party Go modules.
Ruby is limited to the Homebrew formula
(`contrib/homebrew/Formula/openi2pd.rb`).

| Surface | Files | GitHub coverage | Notes |
| --- | --- | --- | --- |
| C/C++23 | `libi2pd/`, `libi2pd_client/`, `privsep/`, `daemon/`, `tui/`, `tools/`, JNI, tests | CodeQL `c-cpp`; compiler, sanitizer and fuzzer lanes | System libraries are found through CMake, not a package lock. |
| Java 25 / Android | `android/` (`build.gradle`, Java, AIDL, XML) | Dependabot `gradle`; CodeQL `java-kotlin` | Android SDK/NDK/build-tools/CMake versions are build inputs, not Maven dependencies. |
| vcpkg manifest | `contrib/ci/android/vcpkg.json` | Dependabot `vcpkg` (`builtin-baseline` only) | The `build-android.yml` `VCPKG_COMMIT` env pin and both checkout steps use the same commit; update the manifest baseline, env pin and lockstep review together. |
| GitHub Actions | `.github/workflows/`, `.github/actions/` | Dependabot `github-actions`; CodeQL `actions` | Remote actions are SHA-pinned; Dependabot checks external references inside composite actions. |
| Ruby formula | `contrib/homebrew/Formula/openi2pd.rb` | CodeQL `ruby` | Ruby analysis covers the Linux Homebrew formula; the tap mirror remains synchronized manually and by the metadata checker. |
| Dockerfile | `contrib/docker/Dockerfile` | Dependabot `docker` | Only `FROM` tags are managed; `apk add` package versions remain manual. |
| CMake/system libraries | `build/CMakeLists.txt`, packaging specs | Not automatically detected by Dependabot or the dependency graph | Boost, OpenSSL/LibreSSL, zlib, MiniUPnPc, ncurses, Perl, Debian/RPM/OpenBSD packages remain manual inputs tracked in `docs/dependencies.md`. |
| Perl, shell, CMake, AIDL, XML, packaging | Various | Not supported by CodeQL | Covered by compile-free contracts, ShellCheck, optional Perl::Critic, compiler warnings and sanitizer/fuzzer lanes. |

The dependency graph and Dependabot alerts/security updates are distinct
features: a versioned `dependabot.yml` configures version updates only.
The dependency graph is populated from supported manifests; C++ CMake
`find` calls are not detected, and no artificial manifest is created for
them. Gradle has no dependency lockfile or verification metadata in this
tree; adding one would be a separate build change. vcpkg dependency
submission is not enabled, so full transitive vcpkg coverage is not
claimed.

## Local configuration

- `.github/SECURITY.md` documents supported versions, private reporting,
  scope, external dependencies, coordinated disclosure and secret
  exposure.
- `.github/ISSUE_TEMPLATE/config.yml` keeps ordinary blank issues enabled
  and links security reports to GitHub Private Vulnerability Reporting.
- `.github/dependabot.yml` configures supported ecosystems present in the
  repository: `github-actions` at `/` and `/.github/actions/*`, `gradle`
  at `/android`, `docker` at `/contrib/docker`, and `vcpkg` at
  `/contrib/ci/android`. Version updates use a seven-day cooldown so a
  just-published release can be reviewed before a pull request opens;
  security updates are separate and are not disabled or ignored. Updates
  are grouped for minor/patch within official actions, third-party
  actions, Android runtime libraries and Android test libraries; major
  updates and the Gradle wrapper/AGP stay separate for review. No security
  update is ignored.
- `.github/workflows/security.yml` is a manual-only (`workflow_dispatch`)
  dependency review workflow using `actions/dependency-review-action`
  with explicit `base_ref`/`head_ref` inputs, `license-check: false`
  because the project has no license policy, and `fail-on-severity: high`.
  Before the action runs, `git rev-parse` and a bounded `git fetch`
  resolve each input to a full 40-hex commit SHA and reject malformed
  SHA-like values, ambiguous refs and unresolved refs with explicit
  diagnostics; only the resolved SHAs reach the action. Its independent
  `sbom` job exports the dependency graph SBOM through the asynchronous
  `generate-report`/`fetch-report` API, validates SPDX 2.3 JSON, writes
  `SHA256SUMS` and uploads a short-retention artifact. It does not trigger
  on pull requests because all project workflows remain manual-only.
- `.gitignore` and `.dockerignore` ignore common local key, keystore,
  backup and environment files. They do not exclude checked-in public
  certificates.
- All remote actions are pinned to a full commit SHA with a version
  comment. Checkouts use `persist-credentials: false`, workflows declare
  read-only default token permissions, jobs have explicit timeouts and
  release signing runs in a protected environment separate from build
  steps.

## Settings a maintainer should verify on GitHub

GitHub enforces these settings remotely; repository files cannot enforce or
inspect them. Confirm the current value in **Settings → Security** and the
repository ruleset view before relying on this table.

| Feature | Expected state | Maintainer check |
| --- | --- | --- |
| Security policy | Recognized from `.github/SECURITY.md` | Keep the policy and entry links current. |
| Private Vulnerability Reporting | Enabled | Linked from policy, issue config and security docs. |
| Dependabot alerts and security updates | Enabled | Review alerts individually; never disable to hide a finding. |
| Dependabot version updates | Active, driven by `.github/dependabot.yml` | Dispatch affected manual workflows on the merged revision before merging a dependency update. |
| Secret scanning and push protection | Enabled | Review alerts individually; never dismiss without analysis. |
| Secret scanning optional features | Non-provider patterns and validity checks depend on the GitHub plan | Enable through the UI when available; do not add path exclusions that hide credentials. |
| Code scanning alerts | CodeQL default setup enabled (`actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`; default query suite); automatic push/schedule scans expected | Review CodeQL runs and alerts individually; never disable scanning or dismiss alerts merely to clear a push. Manual workflows and static contracts remain additional checks. |
| Repository security advisories | Published advisories only after coordinated disclosure | Follow [vulnerability management](vulnerability-management.md). |
| Default workflow token permissions | Read-only | Keep read-only defaults; grant write only to a specific trusted job. |
| Fork pull request workflow approval | First-time contributors require approval | Keep approval enabled; manual-only workflows avoid fork execution. |
| Actions allowed / SHA pinning | `sha_pinning_required: true`; every remote action uses a full SHA | Update pins with an explicit reviewed dependency change. |
| Base image pinning | Dockerfile `FROM` tag and optional static digest input are independent | Keep tag updates explicit and rotate the optional static digest separately. |
| Repository ruleset on `main` | Blocks branch deletion and non-fast-forward updates on `refs/heads/main` | Keep normal fast-forward pushes available for the maintainer; no release branches. |
| Release signing environment | Protected environment with required reviewer and branch policy | Keep signing secrets only in that environment; verify approval policy before production signing. |

### CodeQL default setup and manual workflows

GitHub-managed CodeQL default setup is enabled (restored on 2027-01-02 with
explicit user authorization to fix repository scanning) for `actions`,
`c-cpp`, `go`, `java-kotlin` and `ruby` with the default query suite. Automatic
push and scheduled CodeQL analysis is expected repository security scanning;
it does not change the manual-only policy for repository-owned build and test
workflows, and no `.github/workflows/codeql.yml` is included. Review every
CodeQL run and alert; never disable scanning or dismiss an alert merely to
unblock a push.

The first automatic run after restoration, `53275401993` on
`54e3c4da9e11390462d67637db7bf93804b31e17`, completed successfully for
all five languages and reported one heuristic
`cpp/cleartext-transmission` alert (#7) on the numeric loopback mail
client socket because the helper name `QuoteMailbox` matched the query's
private-data function-name heuristic on the `email` substring, while the
value is an IMAP folder name sent only to `127.0.0.1` for forwarding
through the I2P tunnel. The helper was renamed to `QuoteImapFolder`
(REG-0515); the automatic run `53280121217` on the published 4.3.1 commit
`ee73c813d375ebc586ac343dd6498cc00b90d658` completed successfully for all
five languages with zero open code-scanning alerts.

If a manual-only advanced CodeQL workflow were ever chosen instead of default
setup, pin `github/codeql-action` by SHA, provide explicit C++/Android build
commands, verify Go and Ruby extraction, and update workflow contract checks
before publishing. Do not add Python setup or commands to workflows. A CodeQL
scan is not a substitute for manual builds, sanitizers, fuzzers or static
source contracts:

- C++ compiler warnings and sanitizer/fuzzer lanes are the primary C++
  checks.
- Android Java 25, Lint, JVM tests, APK checks and JNI ABI comparison run
  in the manual Android workflow.
- GitHub Actions syntax and security checks use the repository's
  workflow checker; maintainers can also run `actionlint`, `zizmor` and
  `yamllint` locally as documented in [CI](../ci.md).

CodeQL does not support Perl, CMake, plain shell, AIDL or packaging
metadata. ShellCheck and Perl::Critic are maintained linters but do not
emit SARIF natively. `zizmor` supports SARIF, but CodeQL `actions`
analysis already covers workflow security and a second uploader would
duplicate diagnostics; use it locally. Adding unmaintained converters or
a third-party service would conflict with the offline/reproducibility
constraints.

## Dependabot behavior

- **Alerts** and **security updates** are repository settings; enable both
  remotely. **Version updates** are controlled by
  `.github/dependabot.yml`. They are scheduled updates, not GitHub Actions
  workflows, so they do not add a workflow trigger. Because every
  build/test workflow is manual-only, Dependabot pull requests receive no
  automatic CI result; dispatch the relevant manual workflow on the
  published revision before merging a dependency update.
- Dependabot baseline updates for vcpkg must be paired with the
  `VCPKG_COMMIT`/workflow pin update in `build-android.yml`.
- Dependabot does not update CMake system libraries, Debian/RPM/OpenBSD
  packaging floors, Android SDK/NDK/CMake packages or the paired vcpkg
  checkout refs. Update those in coordinated maintenance changes and keep
  `docs/dependencies.md` and package metadata consistent.
- Dependabot uses its default labels and creates them as needed. Add a
  custom `labels` override only for labels that exist.
- Never add broad `ignore` rules to hide security updates. If an update
  is temporarily incompatible, document the exact blocker and follow-up.

## Supply-chain evaluation

- **Checksums and manifests:** packaging and Android release jobs emit
  `SHA256SUMS` and reproduction/provenance records. These provide
  integrity checks against the published list; they are not independent
  attestations.
- **Artifact attestations / SLSA:** useful when a stable GitHub Release
  publication process defines attestations. Do not add attestation steps
  to ordinary test builds. The isolated Android signing job runs without
  repository checkout or write permission and consumes one explicitly
  selected unsigned artifact; the
  [Android release signing guide](../android-release-signing.md)
  documents manual artifact attachment and `build-provenance.json`.
- **OIDC:** no cloud registry or deployment target is configured, so no
  additional OIDC trust is introduced.
- **SBOM:** the manual `sbom` job in `.github/workflows/security.yml`
  requests a repository SBOM through the asynchronous dependency-graph
  API, validates the SPDX 2.3 JSON and uploads it with `SHA256SUMS`. It
  covers the supported ecosystems above, not CMake system libraries or
  packaging manifests; it is not a complete C++ dependency SBOM.
- **OpenSSF Scorecard:** not added. It requires an integration that would
  add automatic triggers or an external service dependency; revisit when
  an attestation process and its maintenance model exist.
- **Reproducible builds:** not claimed for binaries. Several manual lanes
  intentionally track moving toolchains or latest Homebrew/runner
  packages, and the vcpkg checkout and Docker base tags are pinned
  separately from package changes. Source-archive reproducibility is
  tracked separately in [reproducible builds](../maintainers/reproducible-builds.md).

## Administrator actions

Repository files cannot change remote-only settings. A repository
administrator should confirm the following through the GitHub UI or API:

1. Enable Private Vulnerability Reporting and confirm
   `.github/SECURITY.md` is recognized as the security policy.
2. Enable Dependabot alerts, security updates, secret scanning and push
   protection. Keep CodeQL default setup enabled for `actions`, `c-cpp`, `go`,
   `java-kotlin` and `ruby` with the default query suite, and review every
   CodeQL run and alert rather than hiding it with an ignore rule, path
   exclusion or disabled scanning.
3. Enable `sha_pinning_required` and keep the `main` ruleset active with
   deletion and non-fast-forward protection. Do not add required
   automatic status checks that contradict manual-only CI; maintainers
   record manual run results instead.
4. Keep signing secrets in a protected release environment with a
   required reviewer and branch policy. Verify the approval policy
   matches the repository plan before production signing.
5. Review optional secret-scanning features when the plan provides them.
   Do not add a broad project-specific key regex without a narrower
   validated design; documentation examples and test fixtures contain
   synthetic keys.
6. After a dependency update, dispatch the affected manual workflows on
   the merged revision. For example:

   ```sh
   gh workflow run "Security" --ref main \
     -f base_ref=main -f head_ref=<reviewed-branch-or-sha>
   ```

   Record the full commit, workflow inputs, run and job results, skips
   and artifact digests. Review branch protection and scanning settings
   directly on GitHub; record observations separately from workflow
   results on a published revision.

## Validation status

Source files and this guide describe intended configuration and
technical limits. They do not prove current remote settings, scan
results or artifact provenance. Verify each remote setting and each
release artifact on the published revision, and keep internal audit and
campaign records outside this public page.

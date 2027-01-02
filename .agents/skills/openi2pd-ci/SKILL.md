---
name: openi2pd-ci
description: Use when changing openi2pd manual GitHub Actions workflows, CTest label integration, sanitizer or fuzzer jobs, or examining historical CI errors, warnings and failures with GitHub CLI.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd manual CI

Treat `build-unix-ports.yml` as development evidence only. Keep the
shared approval job, exact attempt check and immutable provider revisions
on each platform. Inspect the VM's inputs and what comes back to the
runner. Install dependencies before the unprivileged build. The named
test inventory, CTest selection, verdict parser, host-side summaries,
`tests/check-build-system.cmake` and workflow mutation fixtures must
agree. Fail missing, skipped and duplicate cases. Keep raw guest data
and key material out of public summaries and uploads. An SDK build
alone never licenses a package or service claim.

The Android full build requires `--require-applications` in both JUnit
lanes. Keep method names, synthetic negative reports, JNI headers,
symbols, APK library sets and the signing comparison in sync. The
standalone IRC library never depends on `libi2pd.so`. A desktop parser
fixture gives no evidence about the Android service's effective UID.

For the opt-in Linux system compiler lane, inspect both PIE links and
each named JSON test outcome. A zero exit from the host can bypass Go
assertions. Keep command guards, negative fixtures and artifact paths
in sync. Only the supervisor can authorize the selected revision.

Every manual entry calls `reusable-supervisor.yml` before checkout. Keep
the runner job's first two keys as `needs` and `if`. Check the gate result,
current attempt and any listed opt-in together, including on signing jobs.
Review the [external rules](../../../.agents/audits/ci/SUPERVISOR-APPROVAL.md),
`VALIDATION_WORKFLOW`, `VALIDATION_SHA` and the optional distinct Windows
`VALIDATION_WORKFLOW_SHA` without authorizing or dispatching a campaign.
Select both Linux opt-ins when comparing full CTest with the SAM TSV.
Require `jobs.review.outputs.attempt` to come from the approved step,
after both SHA comparisons. A job that reuses the result of an earlier
attempt must skip. Review CHM producer and consumer together. Windows
checks the manual's ID, attempt and digest as well as the three source
checkouts. Compare MSVC CTest XML against the targets in the selected
source, especially for a rebuild from an older commit.

## Activate when

Use this skill for `.github/workflows/**`, CTest label/workflow integration,
CI-only checks, sanitizer/fuzzer configuration or `gh` triage. Dynamic
execution is always manual and requires explicit authorization from the
human supervisor.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The static-only policy
applies: an implementation agent may edit workflows and prepare tests, but may
not compile, configure, run CTest, invoke sanitizers/fuzzers, execute project
scripts/validators or invoke compiler `-fsyntax-only` locally. Read-only `gh`
inspection of historical runs, jobs, logs and artifacts is part of mandatory
triage, including successful-job warnings; never dispatch, rerun, cancel,
publish or mutate remote state without explicit authorization in the active
prompt for that operation.

For coordinated multi-step or parallel work, follow the
[sequential prompt execution and subagent coordination policy](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
and the [openi2pd-agent-coordination](../openi2pd-agent-coordination/SKILL.md) skill.

## Inspect first

- `.github/workflows/build-linux.yml`, `build-android.yml`,
  `validation.yml`, `build-linux-openssl3.yml`, `build-linux-openssl4.yml`,
  `build-openbsd.yml`, `build-windows.yml`, `packaging.yml`,
  `debian-derivatives.yml`, `arch-artix.yml`, `apparmor-reproducibility.yml`,
  `rpm-distribution.yml`, `homebrew-formula.yml`,
  `packaging-metadata.yml`, `release-preparation.yml`,
  `agent-maintenance.yml`, `crypto-tsan.yml` and `security.yml`; the local
  composite actions under `.github/actions/`; `.github/dependabot.yml`,
  `.github/SECURITY.md`, `.github/ISSUE_TEMPLATE/config.yml` and
  `docs/security/github-security.md`.
- Packaging docs/checkers: `docs/packaging/README.md`,
  `COMPATIBILITY.md`, `REPRODUCIBILITY.md` and distribution pages;
  `tests/check-{packaging,services,selinux-policy,legal-metadata,build-system}.cmake`,
  `scripts/packaging/check-packaging-inventory.pl`/`tools/tests/packaging-inventory.t`,
  `tools/scripts/check-workflows.pl`,
  `tools/scripts/update-packaging-metadata.pl`/`update-packaging-metadata.t`,
  `check-doc-links.pl`/`check-doc-nav.pl` and `tools/tests/perl-portability.t`
  workflow command coverage.
  Packaging changes remain Implemented / static and Pending CI until the
  relevant manual run passes; do not infer package/service/VM/AppArmor/
  SELinux validation from a static contract or from the historical 4.1.0
  release evidence.
- `tests/CMakeLists.txt` as a read-only input for registration/labels;
  `openi2pd-build` owns CMake-side edits. Also inspect `tests/fuzz/`,
  `tests/check-*.cmake`, `.agents/skills/README.md`, `tools/*test*.cmake`,
  `tools/tests/` and `android/tools/`.
- [`../../../docs/ci.md`](../../../docs/ci.md),
  [`../../../docs/testing.md`](../../../docs/testing.md) and
  [`../../../docs/build-system.md`](../../../docs/build-system.md).
- Current `CI-*`/`GOV-*` rows in `.agents/tracking/TODO.md` and the last `.agents/tracking/PROGRESS.md` entry.

## Reference sources

- [Public CI overview](../../../docs/ci.md) and [test guide](../../../docs/testing.md) cover developer-facing workflows and targets.
- [CI triage](../../workflows/CI-POLICY.md), [job history](../../audits/ci.md)
  and [test inventory](../../audits/testing.md) preserve operational evidence.
- [`references/ci-matrix.md`](references/ci-matrix.md) — jobs, labels and triage
  checklist.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. every workflow trigger, permission, action pin and checkout credential;
2. the configure/build/test commands and platform/toolchain assumptions;
3. CTest label inventory and platform-only registration;
4. packaging/service/Android steps and their dependencies;
5. existing run IDs/logs and whether they predate the current revision.

Ask for line references and exact job names, and require historical run/job
evidence tied to each executed SHA. Read-only `gh` log inspection is
permitted and expected; never let reconnaissance agents dispatch or mutate a
workflow, build or test.

## Parallel implementation

- The coordinator owns workflow files. CMake-side test registration/labels
  belong to `openi2pd-build`; CI owns workflow job wiring and verifying the
  registered label inventory.
- Split Android, packaging and platform jobs only with explicit file
  ownership. Do not edit the same workflow from two workstreams.
- Keep a fix to one failure class per change; do not hide multiple failures in
  one broad rewrite.
- Build/packaging/Android owners provide the commands; CI owns the job wiring.

## Conventions

- Before modifying related code, inspect relevant historical runs, jobs,
  logs and artifacts read-only with `gh`, including failed, cancelled and
  successful sibling jobs. Record exact SHA/run/job IDs and outcomes; never
  treat a cancelled run as validation or claim no workflow was dispatched
  without checking history. Before any authorized push, check
  `gh api repos/<owner>/<repo>/code-scanning/default-setup` read-only.
  GitHub-managed CodeQL default setup is enabled (restored 2027-01-02 with
  explicit user authorization for `actions`, `c-cpp`, `go`, `java-kotlin` and
  `ruby`, default query suite); automatic push/schedule CodeQL runs are
  expected repository security scanning and must be recorded and reviewed,
  while repository-owned workflows remain manual-only.
- If a run-level log download is empty, query job IDs and retrieve each
  `gh run view RUN_ID --job JOB_ID --log` before declaring a retention gap.
  Keep partial artifacts and full logs distinct; large debug archives can
  exhaust /tmp, so retrieve targeted evidence under a sufficiently sized
  private temporary directory and record missing artifacts explicitly.

- Documentation-lane comments must distinguish retained evidence from a
  passing generator. The source-docs always-upload step can retain partial
  Doxygen output after failure; a TODO scan with no matches is valid, while
  other rg errors remain failures. The skills-static job also runs Perl
  contract tests, so do not describe that entire lane as text-only parsing.

- Source-documentation generation and checks follow the
  [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  and run in manual CI; report generator coverage and unresolved warnings.

- Every workflow, including the compile-free `agent-maintenance.yml` gate,
  remains manual-only (`workflow_dispatch`, plus `workflow_call` only in
  dedicated `reusable-*.yml` workflows called by manual dispatch). The
  maintenance gate runs the Perl
  validator contract and structural checks, never native/JVM builds or product
  tests. `check-workflows.pl` rejects every other trigger, so adding one needs
  an explicit policy and checker update.
- Include a newline-bearing Git path and a diagnostic containing a tab
  in the supervised Perl checks. Verify the raw path only after decoding
  JSON. Text output must identify the character without printing it.
  Keep the Windows file name skip count aligned with the path assertions.
- Pin third-party actions to commit SHAs with a version comment; set
  `persist-credentials: false` on checkout. The reviewed pins are
  `actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1` (v7.0.1),
  `actions/upload-artifact@cf430e030ddbb5b0abf93d22962f4752f3646cd9`
  (v7.0.2), `actions/download-artifact@9000827ccba6bdab643e8b6fd33ac0654aef8333`
  (v8.0.2), `actions/cache@55cc8345863c7cc4c66a329aec7e433d2d1c52a9`
  (v6.1.0), `actions/setup-java@d1374f8ac74474200d16ef8ecee22c7ae7a51880`
  (v6.3.0), `actions/dependency-review-action@bbc44d14a204704ccc493733616cd1e93a0321ec`
  (v5.0.1), `cygwin/cygwin-install-action@5a1b0cd107181fa6bb6bf3f90d500f4fb3132f18`
  (v7.0.0), `msys2/setup-msys2@44f5200f40cc9c28b5d3fdc83540783f92d61f5e`
  (v2.35.0), and `vmactions/openbsd-vm@e134fcc94e49365caeaf8934e490b79381d4b1b4`
  (v1.5.0). Resolve a replacement tag with
  `git ls-remote https://github.com/OWNER/REPO refs/tags/TAG`, review the
  upstream release notes, and change the SHA and comment together. Do not
  replace the manual-only OpenBSD/Windows images: `windows-2022` supplies
  the documented Visual Studio 2022 generator. Use `ubuntu-latest` for
  Linux hosts. The system OpenSSL floor job runs inside an Ubuntu 24.04
  container to keep GCC 13, Clang 17 and system OpenSSL 3.0 available.
- Android signing downloads one verified same-commit artifact by ID via
  `actions/download-artifact`. Keep digest mismatch fatal and verify the
  extracted `SHA256SUMS` before inspecting or signing the APK.
- Invoke the SDK-pinned CMake by absolute path in both Android native lanes.
  Match Gradle’s `c++_shared` setting and retain each lane’s CMake configure
  log even when configuration fails before tests or APK creation.
- The optional `packaging.yml` static digest input still names the reviewed
  `alpine:3.24.4` digest, while the Dockerfile builder and runtime stages use
  `alpine:3.25.1`; rotate the reviewed digest separately after validation.
  Keep builder and runtime stages on the same Alpine tag so the linked Boost,
  OpenSSL and zlib set stays consistent. Android SDK components stay aligned
  with `android/app/build.gradle`: `build-tools;37.0.0`,
  `ndk;30.0.16248370`, and `cmake;4.1.2` are deliberate build inputs, not
  independently upgradable workflow tools. When Dependabot updates the Gradle
  wrapper, update `android/tools/java25-probe/check-config.sh` to the new
  wrapper distribution name as well.
- Do not add `continue-on-error`, ignore a failing test or suppress warnings to
  make a job green.
- Never interpolate a `workflow_dispatch` input directly into a `run:` block.
  Pass it through `env:` and validate its shape first; the fuzz lane accepts
  only digits in `FUZZ_SECONDS`, and the OpenBSD VM receives
  `STRICT_WARNINGS` through `envs:` and checks `ON|OFF`.
- `security.yml` is the manual dependency-review and SBOM-export lane. It
  accepts required `base_ref` and `head_ref` inputs, pins
  `actions/dependency-review-action`, sets `license-check: false` because the
  project defines no license policy, and must keep `fail-on-severity: high`.
  Its independent `sbom` job uses the asynchronous
  `dependency-graph/sbom/generate-report` and `sbom_url` flow, validates
  `spdxVersion == "SPDX-2.3"`, writes `SHA256SUMS` and uploads a
  short-retention `spdx-sbom` artifact. Do not add `pull_request`, `push`, or
  `schedule` triggers to it; dispatch it with `gh workflow run "Security"` on
  a published revision after the workflow exists on the default branch.
- `.github/dependabot.yml` configures version updates only, for the present
  `github-actions`, `gradle`, `docker`, and `vcpkg` surfaces. Dependabot
  alerts and security updates are separate repository settings. Version
  updates do not receive automatic CI because all workflows are manual; do
  not add broad `ignore` rules. Keep the vcpkg manifest `builtin-baseline`,
  the `VCPKG_COMMIT` env pin and both checkout steps synchronized. CMake
  system libraries, packaging manifests, and Android SDK/NDK/CMake versions
  are manual maintenance inputs.
- CodeQL default setup is enabled remotely (`state=configured`, restored
  2027-01-02 with explicit user authorization) for `actions`, `c-cpp`, `go`,
  `java-kotlin` and `ruby` with the default query suite; automatic
  push/schedule CodeQL runs are expected and recorded/reviewed, while
  repository-owned workflows remain manual-only and no
  `.github/workflows/codeql.yml` is committed. Never disable CodeQL or
  dismiss alerts merely to unblock a push; use manual workflow dispatch for
  repository-owned validation and review CodeQL results separately. The
  first automatic run `53275401993` on `54e3c4da9` succeeded for all five
  languages and surfaced heuristic `cpp/cleartext-transmission` alert #7:
  the helper name `QuoteMailbox` matched the private-data `email` name
  heuristic while the value is an IMAP folder name on a numeric loopback
  I2P client socket; rename to `QuoteImapFolder` (REG-0515) and verify
  zero open alerts on the final automatic run (`VALIDATION-4539`).
- Private vulnerability reporting is the supported security channel and is
  linked from `.github/SECURITY.md`, `.github/ISSUE_TEMPLATE/config.yml`, and
  the documentation entry points. Keep ordinary issues enabled; never put
  security report details or secrets into a public issue or workflow log.
  Repository secret scanning, push protection, Dependabot alerts/security
  updates, and the release environment are administrator-visible settings;
  verify them read-only with `gh api` rather than assuming a local file
  enabled them.
- `zizmor` must report zero findings in regular, pedantic and auditor modes
  (validated locally with 1.33.1 on 2026-12-19; the earlier 1.32.0 checkpoint
  was also clean). Current justified exceptions are all inline and
  rule-specific:
  `self-repository` on `uses: ./.github/actions/*` because actionlint 1.7.12
  rejects GitHub's `$/` syntax; `github-env` on the Homebrew composite action
  because it writes only validated formula/prefix values from a manual
  workflow; and `misfeature` for the `setup-msys2` and
  `vmactions/openbsd-vm` custom shells they require. Do not add a global
  `zizmor.yml` disable or a repository-wide ignore list.
- The sanitizer matrix passes `matrix.flags` and `matrix.name` through
  `SANITIZER_FLAGS`/`SANITIZER_NAME`; keep them out of the `run:` body.
- Composite actions also pass expression inputs through quoted environment
  operands. Keep the OpenSSL formula/major allowlists at the action boundary.
  Narrow lint exceptions must identify the tool limitation and why the
  affected construct is required, such as vmactions' copyback shell or
  actionlint's lack of self-repository action syntax; do not broaden them
  into a workflow-wide diagnostic suppression.
- Do not attribute a run to a revision it did not build. Local uncommitted
  changes are not validated by an earlier remote run.
- For every compiler or linker warning, inspect successful and failed job
  logs, trace inlining/template output to the owning source or dependency, and
  search semantically equivalent code across targets and platform branches.
  Keep first-party, dependency, toolchain and runner messages distinct in the
  compilation warning inventory; preserve corrected historical findings.
- A warning fix is pending until the same supported toolchain lane runs on a
  revision containing the change. A job stopped before a target cannot certify
  that target as warning-free.
- Keep jobs reproducible: pinned toolchains/dependencies where practical, no
  hidden downloads into the source tree, bounded timeouts.
- Add negative/failure-path tests, not only smoke checks.
- Keep `fuzz-smoke` and sanitizer jobs manual and separate; do not fold them into a
  push-triggered job.
- Keep `agent-skills-static` (frontmatter, required sections, links, reference
  closure and policy pointers), `language-modernization-static` (AGENTS.md
  policy, C++23/Java 25 levels, availability matrix and seam inventory) and
  `i18n-static` (native/Android catalog wiring) in the compile-free
  `ci;docs;static` gate; do not execute a skill or compile to validate them.
- The manual maintenance workflow checks the checked-out worktree. Review
  publication changes separately with the validator's explicit base/head
  range mode to enforce substantive instruction updates across commits. The
  validator checks structure and local paths, not semantic relevance; review must
  record the reason the knowledge update is reusable.
- Before publishing a composite-action extraction, parse its YAML as well as
  running source guards. Review the complete action boundary: substring
  checks can pass when a duplicated workflow tail makes the YAML invalid.

## Authorization and triage

- Do not run `gh workflow run`, `gh run watch` or any remote mutation without
  explicit coordinator authorization in the active prompt for that specific
  operation; authorization does not carry over.
- When authorized, dispatch only the published revision and record workflow
  name, ref, run id and revision.
- Download logs to a private temporary path; classify failures by job/step and
  first error. Do not paste secrets or full logs into tracking files.
- For each relevant run, capture the full SHA and job IDs with `gh run view
  RUN_ID --json headSha,headBranch,createdAt,conclusion,jobs,url`; use
  `gh run view RUN_ID --job JOB_ID --log` for one job and
  `gh run download RUN_ID -D /tmp/openi2pd-ci/RUN_ID` for artifacts. Compare a
  repeated diagnostic with earlier SHAs, and inspect install/package artifacts
  before changing CMake component assignments or Debian file expectations.
  Keep generated-output assertions tied to discovered artifacts rather than
  assuming a build-tool output directory.
- Fix causes, not symptoms. Re-run after the correction only with explicit
  authorization in the active prompt for that rerun.
- Use `gh` read-only for relevant historical runs, jobs, logs and artifacts
  before modifying related code and during triage; never use it to mutate
  commits, releases, secrets or remote state without active-prompt
  authorization for that specific operation.
- A CTest job that reaches the end can still report sanitizer defects in
  failed tests. Read every named failure and its adjacent stack before
  classifying the suite; keep assertion failures, ASan/UBSan/TSan findings,
  test-fixture lifetime bugs, and runner/tool warnings as separate records.
  The 2026-11-02 SHA `56f17c0f` run demonstrated this: ASan/TSan identified
  borrowed-view test inputs, while other sanitizer cases remained unresolved.
- When a warning repeats once per test executable, check whether a shared test
  support translation unit is linked into every target before filing duplicate
  findings. MSVC's C4996 on the test logger showed that fixing the shared
  environment lookup once removes a matrix-wide first-party warning; keep
  intentional assertion-enabling D9025 separate from source warnings.
- Read successful packaging and consumer logs for Lintian, CMake policy,
  action-runtime and runner-capability warnings. A successful package job can
  still expose package-quality debt, and Landlock ABI below the requested
  policy is a coverage limitation rather than proof of full sandboxing.

## Known issues and decisions

For containerized Go builds, distinguish a Git status failure during
VCS stamping from a compiler or linker diagnostic. Keep the floor
adapter offline and check the uploaded source SHA for both compilers.

When a source check stops at the first literal mismatch, inspect the
remaining checks against the formatted sources. For wrapped calls, limit
normalization to whitespace at the affected argument boundary and include
a negative fixture with reordered arguments.

Keep inline permission explanations with their YAML keys. The Android
signer permission block is matched literally in check-workflows.pl.
Review its negative mutation in maintenance-checkers.t whenever the
comment changes. Check local composite actions alongside workflows.

Inspect CodeQL extraction logs even on success. A cgo translation unit
may fail before SWIG bindings can link. Compare the Linux floor link
with the selected compiler, archive path and required exported symbol.
Check the Go import path against the root module even when the adapter
linked in an earlier GOPATH build. Record extraction warnings separately
from the workflow conclusion.

When adding an MSVC test, align the build targets, literal filter,
parser inventory and omission fixtures. Check the service contracts job
even when the Windows compiler has yet to reach the new target.
- The ten-row Arch/Artix container matrix is the long pole (~80 minutes)
  because each row builds the full split package in a disposable image;
  dispatch it early and verify both `namcap` diagnostics and the self-test
  after any helper change. When a later commit changes only CI/packaging
  metadata, record production-source validation at its exact code commit
  and rerun the affected Arch/Packaging/Validation/Agent/Security lanes on
  the helper commit rather than attributing earlier results to it.
- The Linux mixed-router and I2PTunnel/proxy jobs are opt-in through the
  `java_mixed_interop` workflow input (default false). A plain
  `gh workflow run Linux --ref main` skips those jobs and is not
  mixed-interoperability evidence; dispatch the final matrix with
  `-f java_mixed_interop=true` when claiming bidirectional Java/native
  validation, and keep the separate default dispatch only for the standard
  lanes. `tunnel-proxy-interop` builds Java `buildI2PTunnelJars` and runs the
  loopback-only HTTP/SOCKS/client-tunnel matrix with a 1200 s outer deadline;
  a skipped matrix is not evidence for it.
- Packaging continuation historical runs: `51415543404` metadata check
  succeeded; `51415543679` Homebrew failed with seven formula style offenses
  fixed statically; `51415543068` Fedora failed missing `pkgconfig(systemd)`,
  SELinux `portcon` compile, Mock timeout/exit 137 and Atomic VM missing
  `/dev/kvm`; `51415564251` hit the service-contracts SELinux checker CMake
  regex error; `51415562961` failed the Agent Skills perlcritic inventory.
  Record these as historical evidence in `.agents/audits/ci.md`/`.agents/audits/build-regressions/BUILD-REGRESSIONS.md`,
  require fresh runs on the published revision after static corrections, and
  never invent outcomes for in-progress/unavailable runs or treat a successful
  sibling/metadata job as package validation. The complete default manual
  matrix on `79cf34a95` (2026-12-24) then passed: Linux/OpenSSL 3/4,
  OpenBSD, Windows, Android, Validation, TSan, Packaging, Debian
  derivatives (Ubuntu 26.04/26.10 and Devuan autopkgtest included),
  Arch/Artix all ten rows, Fedora 44/45/Rawhide plus Mock and SELinux
  compile, Homebrew x86_64/arm64, AppArmor/reproducibility, metadata,
  Security, Agent Knowledge and CodeQL. Opt-in VM/bootc/UI/signing/piuparts/
  clean-chroot/Perl lanes, service starts, enforcing security and package
  publication remain pending or blocked; record exact run IDs
  (`51612639313`, `51612645099`, `51612707008`, `51614061005`,
  `51612724948`, native `51612661346`/`51612666995`/`51612672699`/
  `51612678445`/`51612683882`/`51612689906`/`51612695801`,
  `51612701332`, `51612650351`, `51612719187`, `51612745096`,
  `51612656071`, CodeQL `51612638714`) rather than generalizing.

- Ninja jobs can gather independent compiler failures with -- -k 0.
  Preserve pipeline failure propagation and gate CTest on a successful
  build. Never forward generator-specific options to MSBuild.

- Inspect the Test::More summary and Perl::Critic artifact independently.
  Compare the reduced Linux job with full builds for unused helpers
  whose callers disappear under NO_TORRENTS.

- Compare successful jobs within each run. A signing-only Android run
  skips both compilation and instrumentation. A new reduced build may
  have no successful predecessor even when the workflow does.

The control-log-privacy-static test covers both JSON-RPC dispatch
units. When changing field iteration, adjust the rejected operand
examples alongside the scanner. Inspect parse exceptions separately
from error codes sent back over the authorized connection.

Reconcile each CTest skip by case name with the unprivileged Linux
and OpenBSD results. Check the privileged drop separately. A Windows
POSIX-only skip has no Windows counterpart. For Android, check both
Lint reports and count unit and emulator XML results separately.
Record each rerun at its own SHA when a pending dispatch is superseded.

Hosted Linux runners carry supplementary groups, so real worker-spawn
tests are capability-skipped in the ordinary CTest pass. Re-run the eight
worker/storage cases after `sudo setpriv --reuid="$(id -u)"
--regid="$(id -g)" --clear-groups --no-new-privs`, preserving the runner
identity and binary ownership; reject a `Skipped` result and preserve the
separate JUnit/log artifact. Do not weaken the production credential
precondition or treat a skipped worker case as handshake evidence.
Standalone `cmake -P` checkers have no `cmake_minimum_required()` policy
floor: set policies explicitly when using newer grammar (for example
CMP0057 for `IN_LIST`) or older distribution CMake (Ubuntu 24.04 CMake
3.28) interprets the operator as text and fails the static contract.

The manual validation workflow runs check-control-security.cmake in
skills-static as well as native CTest. Inspect its first failing include.
A stale source check can mask later contracts even when native tests
succeed. Retain all platform runs for the updated source contract.

For compiler-floor jobs compare floor-ctest.xml and floor-root-Testing
with build-floor/Testing/floor-unprivileged.xml. Require a unique run
for each of the eight named cases after dropping privileges. CTest exit
zero alone can include a skip. Keep binary and registration ownership
unchanged when transferring the results directory.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main)
and the [release procedure](../openi2pd-release/SKILL.md). Never create
version branches (`release/*`, `stable/*`, `beta/*`, `4.0.0`, `v4.0.0` or
git-flow equivalents); releases are immutable tags on validated `main`.
For a main candidate, correlate each job with the full commit and run
attempt. Review failed and successful logs before accepting the
stage-candidate manifests. Stage-candidate emits ZIP archives on Windows
and tar.gz elsewhere; a pinned Windows rebuild passes `source_ref` and
must verify that checked-out HEAD and BUILDINFO match that exact commit.
For a supervisor-approved release campaign, include release-preparation.yml
with long_soak enabled and never retain the
private daemon directory from tests/daemon-recovery.pl. Publication stays
separate from every build workflow and is performed manually by the
coordinator after explicit authorization in the active prompt for that
publication operation.
Current operational release state: OpenI2Pd 4.3.1 is the latest published
release from tag `v4.3.1` (object `8233b9c7`) on validated commit
`ee73c813d375ebc586ac343dd6498cc00b90d658`; all 18 required manual workflows
plus automatic CodeQL `53280121217` passed and 104 public assets were
verified. The previous 4.3.0 release remains immutable on `089cd1795`;
post-publication metadata write `53299564819` updated distribution pins and
`VALIDATION-4542` tracks remaining recipe/formula/tap validation. Preserve
historical evidence and do not infer validation on later commits.
Use exact `OpenI2Pd` in current human-readable transition/release text,
documentation and visible labels; keep workflow names, action/artifact names,
commands, repository/tag names, technical identifiers and existing `OpenI2Pd`
identifiers unchanged; never global-replace lowercase `openi2pd`; historical
CI/release evidence retains original spelling. Supplied vector wordmark/logo
artwork and `logo-original.png` remain unchanged. Social-preview raster
artifact generation occurs only in authorized CI on manual dispatch, never
locally, in static-only sessions or via automatic triggers; upload requires
explicit authorization.

- When Android Lint stalls, inspect the arm64 JUnit XML separately.
  Compare both delayed samples in `android-lint-stacks.txt` for repeated
  analyzer frames and CPU progress. A missing sample, a zero VM count
  or a failed attach cannot identify a blocker. Keep the sampler inside
  the isolated Lint step, filter JVMs against its starting inventory and
  stream only bounded frame/state data. Never retain raw thread dumps.
  The final wait must return the original timeout or Gradle exit.

- For GCC diagnostics emitted from atomic_base.h, retain the first
  project caller in the inlining chain. Check the floor toolchain,
  container image, static musl and Debian logs for the same caller
  even when only a strict compiler job failed.

- The Linux interop job must validate the external Java commit before
  compiling the ephemeral test endpoint. Keep annotation processing
  off and class output outside the checkout. The CTest deadline owns
  blocked pipe reads. Publish only verdicts, never the temporary Java
  profile, keys or transcript bytes.

- For generated signed fixtures, check signer success and the complete
  envelope extent before changing the signature. Locate the field by
  its actual width and witness the changed byte. GCC 16 can reject an
  unchecked last-byte mutation after a vector copy under strict warnings.

A successful module-load lmvm can still report deferred symbols. When
exact evidence needs PDB provenance, force loading for that fixed module
with .reload /f before lmvm under the existing collection deadline. Keep
mismatch acceptance (/i) forbidden and distinguish unresolved symbols from
missing module identity or a proved internal initializer failure.


A witnessed deadline mutation can still expose a checker false pass when
another process retains the same API substring. Bind every wait to its
receiver and full argument grammar, with exact per-step and global call
inventory; independently mutate GFlags, debugger, cleanup and other lanes.
Use notification-only exit commands when no resume is needed, and collect
module identity at load before a failed initializer unloads it.


When a diagnostic command changes, update the checker and every mutation
operand together. A negative fixture must first witness its substitution;
then independently reject loss of the shared budget, loader activation and
exact registry restoration. Distinguish collector exit-command errors from
the worker's original initialization failure.


For pre-entry Windows loader failures, arm documented per-image loader
snaps before creating the closed authority-free probe. Snapshot and restore
the exact GlobalFlag value, registry type and absence in finally; bound
setup and debugger collection by one absolute deadline. An armed debugger
and termination stack still do not identify the failing initializer.


- Historical evidence completeness needs one record per run, not a directory
  count. Reuse exact-run cached logs, fetch remaining run logs and fall back to
  job logs for empty/canceled runs. A gh API refusal of ANSI control output is
  not retention expiry; use its explicit escape-output option before recording
  an evidence gap. Report selected/passed/skipped counts independently, retaining
  capability-skip reasons even when CTest reports zero failures.

- Fault provenance must survive legal exception copies. Use a dedicated
  exception type carrying a shared immutable token, with no-throw and unrelated
  failure controls; exception_ptr equality pins object identity instead of
  propagation. Keep allocation fixtures on MSVC as well as sanitizer lanes.

- Successful jobs can emit own script-mode policy warnings: inspect helper
  stacks as well as compiler output. CW-034's empty configuration list needs
  a policy-free regression, not suppression. Linux 10/3/9 groups are focused
  native controls; differential evidence requires --binary and recorded
  completed differential cases, not the command alone. Report registry
  TSan (1/1) separately from broad provider-failure coverage.


- Run the timer API checker and its mutation contract in skills-static,
  independently of native compilation. A checker included only by native
  CTest is hidden by a shared compile blocker. Classify older-Boost package
  successes separately from modern-header regression builds and preserve
  missing test images as phase gaps, not sanitizer or startup evidence.

- The same skills-static lane runs `tests/check-security-integration.cmake`
  for the security policy, private reporting, Dependabot, manual
  dependency-review workflow and secret-ignore contracts. It is a source
  check only; it does not prove remote repository settings or execute the
  dependency review action. Keep `.github/workflows/security.yml` manual-only
  with explicit `base_ref`/`head_ref` inputs and `license-check: false`.


- The nonce-free Windows loader probe may retain code disassembly around
  its failing return alongside image/PDB identity. Avoid raw stack memory,
  locals and command lines; predecessor instructions narrow attribution but
  do not by themselves establish which loader initialization failed.


- TF-109 follows the reactor-observation policy in
  [AGENTS.md](../../workflows/CI-POLICY.md#ci-is-the-only-dynamic-validator).
  The UDP fixture observes m_LocalReceive replacement; the new SSU2 fixture
  observes a partial callback before supplying remaining bytes. Distinguish
  these from polls that drain already-posted work or canceled operations.

- A nearest-export loader name is not an internal initializer attribution.
  For the nonce-free startup probe, retain local PDBs first and the explicit
  Microsoft HTTPS symbol store with RUNNER_TEMP cache; preserve the original
  debugger deadline. Require ntdll module metadata in its closed command
  grammar. Do not add symbol/module commands to authenticated worker traces.

- A failed contract can hide later stale source needles. Review all source
  languages and mutation fixtures after formatter changes. The shared MSVC
  pattern reader accepts bounded literal concatenation only, validates its
  CTest consumer and retains the complete anchored selection. The worker-list
  negative fixture must actually remove its final item before checking refusal.
- Once a probe is armed, names-only loader stacks remain limited evidence.
  Resolve the direct return address with ln @$ra only in the closed probe;
  a conhost access-denied exit does not by itself explain worker DLL failure.


- Lint workflows and local actions together with yamllint, actionlint and
  regular/pedantic/auditor zizmor. Wrap long PowerShell regexes by concatenating
  unchanged fragments and keep CTest coverage identical. Multi-line allowlisted
  diagnostic inventories require matching source-checker updates; YAML line
  wrapping must not loosen debugger privacy or change dispatched commands.


- A standalone tool probe must use the dependency actually resolved by its
  build, not the first version in a shared cache. Android exports AGP's R8
  artifact path before the Java 25 probe; keep task, report consumer and
  artifact retention synchronized. An APK build can succeed before a stale
  standalone D8 fails, so retain their distinct step-level evidence.
- Debugger script presence is not script execution. Require an early armed
  marker and preserve it before classifying debugger exit. The contained
  worker probe stops initially and resumes in its script; do not add global
  initial/final breakpoint suppression that conflicts with its event filters.


- A native initialization exit can bypass exception filters. Preserve the
  probe's original termination and collect code-only termination context
  separately from exception context. Keep child-following restricted to the
  authority-free probe and its exact command allowlist; parent telemetry or
  low memory peaks alone cannot identify which mitigation caused failure.


- The MSVC workflow builds an explicit target subset and filters CTest by
  name. Adding a native regression to tests/CMakeLists alone does not run
  it there; update both the MSVC build target list and test expression,
  including child-process wrapper entries that exercise the router binary.

- A restored compile lane requires a fresh complete runtime review. Mark
  only exact executed regressions validated, retain capability-skip reasons
  from artifacts, and inspect successful Android Lint output independently
  of the workflow conclusion. Native compiler silence cannot close Lint,
  optional analyzer or worker initializer findings.

- Resolve a raw Windows return PC against the exact retained PE image and
  its load base before attributing a hang. The c25 diagnostic mapped the
  modal to ParseCmdline's credential refusal through main, not a loader or
  provider failure. The MSVC worker initialization failure is separate.
  Recheck prior compiler families after refactors: CE-088 recurred because
  a timer guard covered only a fixed source list and missed UDPTunnel.

- Dependency DNS failures can affect documentation, service checks and
  packaging together before product commands run. Group the failed apt
  mirror/job evidence, retain successful sanitizer siblings, and mark the
  missing generator/install checks pending. A cancelled package build has
  no regular-package artifact; an unrelated static package cannot validate
  its maintainer scripts. Do not turn this classification into retry policy.

- CDB @$exentry marks the PE/CRT entry, not WinMain or application main.
  A reached entry marker does not exclude static initialization. Modal
  attribution uses MessageBoxA/W breakpoints with code-only stacks, never
  argument or message-text collection. Recompute offsets from the exact
  retained image if adding application-entry breakpoints; do not reuse an
  earlier build's RVAs. A deadline log does not provide a stalled stack.
  Plain `k 20` preserves return PCs when MinGW symbols are unresolved;
  `kc` removes those addresses and can reduce useful frames to `0x0`.
  At modal entry, `? @$ra` records the direct caller without operands.
  Keep argument-printing backtrace variants outside the command allowlist;
  a prolog-entry backtrace alone can be incomplete. Scope ordered source
  guards to their function when common cleanup names recur elsewhere;
  first-match searches across a translation unit can bind unrelated code.

- Identify what an executed diagnostic actually runs. The focused OpenSSL
  TSan workflow executes the client-context registry test, not every crypto
  target. Reference/provenance and vector interoperability jobs do not prove
  live Java handshakes. Use exact test names and retain optional-lane skips.

- CLANG64 startup diagnostics use installed CDB with loader and executable
  entry markers, code-only exception stacks and a 20-second process-tree
  deadline. They remain opt-in via heap_diagnostics and cannot replace
  ordinary CTest. A timeout marker does not include a stalled-thread stack;
  preserve that attribution limit. Pin both debugger command lists with
  the workflow checker, including parent-only tracing and no shell escape.

- A repeated negative-fixture failure across compilers can be a shared
  input-schema defect. Compare generated fixture bytes with the checker's
  documented grammar before changing production containment. Separate
  successful compilation from the later TAP failure in every lane.

- Pair MSYS Perl with MSYS Git: native Git sees physical special-filename
  mappings rather than the POSIX names used by Perl. Record both selected
  executables and pass the Git cache path explicitly. Strict native-link
  mode prevents deepcopy emulation from masquerading as symlink coverage.

- CLANG64 host tooling explicitly selects MSYS /usr/bin/perl.exe. An
  incidental native Strawberry Perl has different Unicode filesystem
  semantics. Keep native MSWin32 coverage distinct from this MSYS lane.
  Retain the GUI image, resolved CLANG64 DLLs, PE table and CMake cache;
  the TUI version control links a different library closure.

- Read artifact JUnit counts when promoting prepared regressions to CI
  evidence. A LastTest.log "Passed" marker can accompany return-code-77
  capability skips; retain the JUnit/run skip state and absence of startup
  diagnostics. A successful Android JVM lane does not cover skipped devices.
  CTest's aggregate "100% tests passed" includes skipped entries: subtract
  JUnit skipped counts before describing executed coverage, and retain each
  worker's exact startup reason.

- A toolchain template failure before executable creation leaves earlier
  runtime findings unresolved. Record the instantiated clock/API and group
  repeated targets by source cause; inspect successful sibling steps and
  exact artifacts before claiming warning or sanitizer coverage.

- Retained workflow names are not stable identities: renamed workflows can
  contribute several names to one workflow_id. Count both explicitly when
  refreshing historical inventories. A skipped optional quality/device job
  cannot validate its analyzer or runtime even when its siblings succeed.

- Treat an overall cancellation separately from completed failing steps.
  The Android UI triplet can fail before cleanup is canceled; a canceled
  MSVC build can leave no binary for the always-run heap diagnostic. Inspect
  the actual artifact before attributing a missing target to a heap crash.

- Successful MSVC jobs can still emit one D9025 warning per test target.
  Review the shared assertion setup across normal tests, tools and fuzzers,
  and retain the dedicated Release assertion regression in the selective
  MSVC build and CTest expression. A passing selected suite is not evidence
  that assertions evaluated unless that source contract is exercised.

- `crypto-tsan.yml` isolates the OpenSSL 4.1.1 commit
  `e6d19b7ea82019f3b12f1dc6c291e4d7bda36e39` for crypto race diagnosis.
  Its library and providers use the same Clang TSan as the focused project
  regression, with assembly disabled and explicit library paths. All
  dependency builds/installations stay in RUNNER_TEMP; upstream Make is
  diagnostic tooling, not a project build dependency. Keep the regular
  bottle matrix intact and compare exact image IDs without suppressions.
  Retain the focused executable and matching shared libraries/providers
  with their logs for later symbolization; these are CI artifacts only.
  Run focused CTest serially and stage artifacts into the workspace from
  the temporary build before upload, including failure-time evidence.
  Instrumented dependency libraries need the matching TSan runtime in
  configure-time executable probes too. Set the diagnostic executable
  linker flags explicitly; target sanitizer options are applied later
  and cannot resolve those probe symbols. Preserve the API link probe.
  Clang 23 also predefines __SANITIZE_THREAD__; the diagnostic applies
  only the guard hunk from OpenSSL f99bbcd5afff69840f2bfed92458cd5ac092cf91.
  Keep its context-checking patch and exact diff/hash artifacts together;
  do not redefine or suppress the compiler macro in build flags.
  The local tsan-openssl composite owns this source build for both the
  focused diagnostic and only the TSan row of the full sanitizer matrix.
  Keep ASan/UBSan and normal branch bottles unchanged; forward its prefix
  explicitly and retain the full CTest selection and failure artifacts.

- CDB's `q` command has no exit-code operand. Keep exception markers in
  its code-only log and classify them independently of debugger exit
  status; missing logs must fail too. Pin both command syntax and marker
  classification so successful debugger shutdown cannot hide a crash.
  Real worker tests stay parent-only with `-noshell`: child debugger
  output can disclose the bootstrap nonce independently of stack commands.
  Child tracing is restricted to the fixed startup-probe entry, which
  creates no pipe or nonce and returns before ordinary tests. Its failure
  capture follows failed MSVC CTest without replacing that outcome. Check
  every command file independently and keep its closed file/launch inventory
  synchronized when adding diagnostics. Require successful probe output;
  debugger exit zero alone is insufficient. Memory peaks support hypotheses,
  not initializer attribution; loader snaps are not a fallback.

- When a source-policy test reports an unsafe invocation, inspect the
  matched operand as well as the executable source. Invocation guards
  must match whole keywords, not prefixes in quoted platform names;
  retain unsafe fixtures beside the source exposing a false positive.

- The pinned OpenBSD action's run input throws before final copyback on
  failure. Prepare its rsync VM, then run builds in the named OpenBSD
  custom shell: that wrapper pulls artifacts after a failed command and
  returns the original status. Keep action setup, custom-shell execution
  and always-run host upload as separate source-guard boundaries. Do not
  replace failure propagation with a successful VM exit or retry.

- A manual heap-diagnostic run can be cancelled before its target exists.
  Inspect the build step and exact artifact before interpreting a later
  missing-binary helper failure. Preserve cancellation as an evidence gap;
  never infer a bad output path, a clean test or an allocator cause from it.

- Preserve configure and build streams separately from CTest artifacts.
  An early native compile error can leave no Testing directory: the Linux
  OpenSSL composite retains configure.log, build.log and CMake configure
  evidence under its always-run upload. Keep stderr merged and pipefail
  explicit when tee captures diagnostics; never turn a failed build green.
  The two manual OpenSSL workflows expose warnings_as_errors (default false)
  through the shared action's validated ON/OFF input. Keep it opt-in until
  the selected compiler lane is clean; do not infer cleanliness from the
  existence of the switch or from a build stopped at an earlier error.
  The workflow checker and negative fixtures pin the complete input,
  forwarding, environment and CMake option chain so a visible UI switch
  cannot silently stop reaching the compiler policy.
- Successful compile-free steps can emit CMake developer warnings before a
  later step fails. Script-mode checks do not inherit project policies:
  inspect recursive inventories for CMP0009 and quoted discriminator names
  for CMP0054. Select NEW behavior explicitly, rather than suppressing dev
  warnings, and review symlink traversal and literal comparisons together.
- Interpreter metadata queries and file-based syntax checks do not need
  embedded programs. The maintenance gate uses the native version banner;
  its suite and validator still enforce the Perl floor. Source scans cover
  workflow run blocks and composite actions as well as standalone Shell.
  Register the shell-policy check separately from its negative Test::More
  fixtures so structural inspection never launches tests or package builds.

- Agent-maintenance uses the repository Perl validator and Test::More suite,
  not setup-python or an interpreter bootstrap. Keep the same suite in the
  manual validation lane; syntax/critic inventories include `scripts/lib/`
  modules and the contract fixture copies that complete tree. A clean
  checkout's worktree scan checks structure, while fixture/range cases cover
  change gating. Do not mistake the former for evidence of the latter.

- Raw sanitizer PCs cannot be attributed using a later rebuild. Preserve the
  exact failing executable with the run SHA and its SHA-256 digest. The
  sanitizer artifact includes the EdDSA, tunnel stop/targets, ratchet and
  service/I2CP lifecycle reproducers; missing binaries are listed explicitly
  when a build stopped early. These are code artifacts, not memory dumps or
  credentials. Keep this inventory in the workflow/checker pair synchronized
  when a new unsymbolized reproducer is investigated.

- Windows `heap_diagnostics` is an opt-in reproduction after ordinary
  CTest, using installed x64 CDB/GFlags only. Missing SDK debuggers are
  infrastructure limitations, not a clean heap result. PageHeap is per
  allowlisted test image and disabled in `finally`; each debugger process
  has a deadline. Preserve Release EXE/PDB and code-only traces in the
  workspace artifact. Do not collect process memory, arguments or locals;
  `check-workflows.pl` pins the command-file allowlist. A diagnostic rerun
  never replaces the ordinary CTest result or resolves an unsymbolized
  historical report by itself.
- The branch verifier must not call plain `brew`: `brew-toolchain` evaluates
  `brew shellenv` only in its own shell. Resolve
  `/home/linuxbrew/.linuxbrew/bin/brew` with a PATH fallback and fail
  explicitly; a suppressed stderr turns a PATH miss into a false "formula
  not installed" and skips the whole build (CI-003).
- The `4e776a39` batch leaves Linux/OpenBSD/sanitizers at CE-069, MSYS2 at
  tools-regressions/tunnel-endpoint/i2pd-version, and MSVC at intermittent
  access violations (the same-SHA rerun passed). A preventive audit then added
  RT-013..RT-021; none has CI evidence yet.
- Manual CI is split by concern: `build-linux.yml` (install/consumer and
  interop), `build-android.yml` (arm64 and opt-in API 29 UI), and
  `validation.yml` (Doxygen, skills-static, opt-in Perl quality, sanitizers,
  fuzzing). The Linux compiler/CTest matrix stays in
  `build-linux-openssl3.yml`/`build-linux-openssl4.yml`, each passing
  `I2PD_OPENSSL_EXPECT_MAJOR`. `check-workflows.pl` requires each job to stay
  in its owning workflow, refuses a reintroduced aggregate `build.yml`/
  `fuzz.yml`, scans composite actions and rejects source-built OpenSSL.
- Latest batch `4e776a39`: Fuzzing/Packaging pass; Linux/OpenBSD stop at
  CE-069; Windows MSYS2 leaves tools-regressions (Win32 `nul.*` fixture),
  tunnel-endpoint count and i2pd-version; MSVC leaves TUI/privsep access
  violations. The Windows workflow now prints subsystem/imports/ldd and a
  pre-CTest version probe before CTest.
- Linux builds are split into `build-linux-openssl3.yml` and
  `build-linux-openssl4.yml` (GCC/Clang matrix), sharing
  `.github/actions/linux-openssl-build`. They install the latest Homebrew
  bottle via `brew-toolchain`'s `openssl` input, verify formula == binary and
  the branch, and must not source-build OpenSSL; `check-workflows.pl` pins
  both files and rejects the old pinned-download markers.
- The per-test stderr echo (`tests/log-support.cpp`) is what named the
  SSU2 `pq` writer and ELS2 fixture defects. Keep it; an aborting assert
  otherwise leaves only the signal.
- `doxygen-static` now also rejects duplicate `@param` from a member's
  declaration plus definition; the source-docs lane aborts on the first such
  warning.
- `doxygen-static` (`tools/scripts/check-doxygen-params.pl`) runs in the
  static Perl block and the workflow Perl step. It catches the recurring
  partial-`@param` source-docs failure without invoking Doxygen; the manual
  `source_docs` lane remains the only dynamic evidence.
- A failed `assert()` aborts without unwinding, so a ring-based log dump at
  the end of a test is never reached. Every `i2pd_add_test()` target therefore
  links `tests/log-support.cpp`, which installs a synchronous stderr echo on
  the product logger (`SetSynchronousSink`) before `main`. Keep the sink
  non-throwing and lock-free with respect to logger mutexes, and keep fuzz
  targets out of it. `test-log-diagnostic-sink` pins the contract and
  `tests/check-build-system.cmake` pins the linkage; the level is selected by
  `OPENI2PD_TEST_LOG_LEVEL` (default `info`).

- The first batch that actually executed the new suites is more informative
  than any earlier green build: see `.agents/audits/ci/TEST-FAILURES.md` TF-001..TF-035.
  A lane that stopped at compile time proves nothing about its CTest targets.
- A Windows GUI-subsystem binary launched by headless CTest can block with no
  output. Use `tests/check-binary-version.cmake` (bounded wait, captured
  output, exit status authoritative) instead of `add_test(... i2pd --version)`.
- Child-output capture on Windows must merge stderr into one stream; Win32
  `select()` accepts sockets only. Repository-relative path comparisons need
  one `/`-normalising helper (case-fold on Windows), and `.gitattributes` must
  pin LF or a runner's `core.autocrlf` turns the catalogs into CRLF.
- An existence check inside a 0700 service-owned directory needs `sudo`;
  permission denied is not "file deleted".

- Retained run logs may outlive neither the run metadata nor its artifacts.
  Record inaccessible job IDs and artifact retention explicitly; missing
  evidence does not establish a clean target. The current multi-run coverage
  and missing-log IDs are summarized in `.agents/audits/ci/COMPILATION-WARNINGS.md`.
- For package Lintian failures in generated maintainer scripts, download the
  exact-run package artifact and inspect its `control.tar.*` script before
  changing source hooks. The regular and static Debian package trees have
  distinct postrm files; `dh_installinit` can add its own `update-rc.d` purge
  call at `#DEBHELPER#` expansion.
- A `set -e` workflow step with several silent `test` assertions can report
  only exit 1, not which lifecycle condition failed. Label destructive package
  phases and emit a specific failure message for each preservation/removal
  assertion before changing hooks based on ambiguous logs.

- The manual packaging service-contract job ShellChecks maintenance scripts
  as well as init scripts. Its fake-`nc` SAM regression checks mismatch exit
  status without a live bridge; it establishes no live SAM compatibility.
- Ubuntu does not publish an `openrc` binary package, so the static service
  job installs `shellcheck` and `ksh`; it validates OpenRC/runit files with
  `sh -n` and the OpenBSD rc.d template with `ksh -n`. The latter
  is outside the packaging workflow's ShellCheck lists. Never start
  a service manager in that job.


- CONC-010 uses immutable process-local profile-root authority and flushed
  same-directory replacement; storage IO/cleanup is serialized and shutdown
  drains postponed updates after producers stop. Cross-process ownership,
  abandoned staging cleanup and retained external mutators remain open.
  `test-router-profile-storage` is prepared, not executed.


- The Linux focused profile/Android-lifecycle/firewall step runs the same
  registered host targets as full CTest. The full sanitizer matrix includes
  profile concurrency. Host Android transition results do not substitute for
  JNI linking or actual device startup/restart evidence.
- The installed-consumer lane links `i2pd::libi2pdclient` and calls compiled
  Boost.JSON/URL APIs; merely including a core header misses dependency
  closure failures. MSYS2 also enables `WITH_HARDENING` to exercise PE flags.
- Manual dispatch must target the published revision. Remote results never
  validate the local uncommitted worktree; record revision, run ID and outcome.
- `skills-static` runs the Agent Skills and language-modernization checks
  without a compiler, has no `needs:` relationship to builds, and manual runs
  use `cancel-in-progress: false` so older evidence is preserved.
- `language-modernization-static` pins literal policy phrases and seam names;
  a wording or file move can fail the job even when code is unchanged. Update
  the checker and the owning skill/docs together.
- No `continue-on-error`, deleted tests or suppressed failures. Dynamic
  validation remains pending until the relevant manual job passes.

- Every executing CTest step uses `-j` (2 for release/platform, 1 for
  sanitizers), `--no-tests=error` and `--output-junit`; JUnit/`Testing` logs
  are uploaded. `tools/scripts/check-workflows.pl` (CTest `workflow-static` and the
  `skills-static` job) rejects other triggers, `continue-on-error` and any ctest
  line without those flags.
- Sanitizer diagnostics with raw PCs need a symbolizer and the exact test
  executable with debug information. The validation lane sets
  `ASAN_SYMBOLIZER_PATH` when `llvm-symbolizer` exists and uploads the EdDSA
  reproducer binary alongside XML/CTest logs; if symbolization is unavailable,
  preserve that limitation and do not guess a source-level cause.
- Linux and sanitizer test builds pass `-DI2PD_REQUIRE_PERL=ON`; a missing
  interpreter must unregister tests loudly, not silently turn a lane green.
  OpenBSD base Perl satisfies the same requirement.
- The fuzzer inventory is fifteen targets across `tests/fuzz/*.cpp`,
  `tests/CMakeLists.txt`, `validation.yml` and `docs/testing.md`; the doc list,
  checked-in corpus, per-target cap and dual build/run registration are
  enforced by `check-build-system.cmake`. The sanitizer matrix covers ASan,
  UBSan, combined ASan/UBSan, standalone LSan and TSan. The fuzz job runs from `tests/fuzz/corpus/<target>/`
  with a per-target log and artifact directory.
- `contrib/ci/linux-worker-tests.sh` repeats the full eight worker cases
  after dropping supplementary groups. Reduced builds omit only DHT
  persistence. Keep TSan's provider environment alive in both passes.
  Require a positive JUnit verdict per name. Discovering a subset from
  the build directory lets missing registrations pass.
- SIGPIPE under `pipefail` can turn a matching `grep -q` pipeline into status
  141 (false pass) or a failing check (false fail). Capture `javap`,
  `strings`, `file` or `nm` output to a temporary file before grepping.
- Review trigger parsing against the current AGENTS policy, including
  reusable events: a dispatch declaration must not let a second event pass
  unchecked. Allow `workflow_call` only in dedicated `reusable-*.yml` files
  referenced by a manual `workflow_dispatch` workflow; keep a negative fixture
  that adds `workflow_call` to an otherwise valid entry workflow and reject
  `secrets: inherit`. Manual results never validate an unpublished local
  tree.


- Start a compile-failure triage with the real manual runs:
  `gh run list`, `gh run view RUN_ID`, `gh run view RUN_ID --log-failed`,
  `gh run view --job JOB_ID --log`. Record the run ID, SHA and first
  diagnostic in `.agents/audits/ci/COMPILATION-ERRORS.md`; do not count cancelled jobs or
  cascaded messages as independent causes.
- The source-docs lane runs Doxygen with warnings as errors and needs
  `mkdir -p docs/generated/source-api` first. The service-contract job runs
  bare `shellcheck -s sh`; a compatibility helper may need an explicit
  `SC2317`/`SC2329` disable with a reason.
- When a large fixture insertion stops with `expected '}' at end of input`
  at the final line across GCC, Clang and platform lanes, check balanced
  namespace/block delimiters around the insertion before blaming platform
  headers. In `tests/test-streaming-destination-packets.cpp` the
  `namespace i2p::stream` closing brace was lost while adding helpers.
  Restore the structure and require a fresh full build; the failed job
  never compiled any later target (CE-11E9-01).


- After fixing first errors, re-filter the same logs by warning class; a
  failed build hides warnings from translation units that never compiled.
  Keep the warning inventory in `.agents/audits/ci/COMPILATION-ERRORS.md` and do not
  call a build warning-free until a new manual run on the corrected revision
  reports it.
- `boost::program_options::variables_map::operator[]` exposes a const mapped
  value; fixture setup for an option that may not exist must use
  `insert_or_assign`, not assignment through `operator[]`.
- Windows worker tests must preserve message direction: the core sends
  requests and the worker sends replies. Restart backoff sums are not worker
  uptime; compare each generation's ready interval with `STABLE_PERIOD`.
  `RunWindowsWorker` exit codes 10-18 identify pre-authentication startup
  failures without exposing command-line secrets; `PinWorkerStandardHandles`
  must use a read-only NUL stdout/stderr fallback when a low-integrity write-up
  open is denied. `AcceptBound` must read one bounded first frame before
  `ImpersonateNamedPipeClient` and retain the last rejection on timeout.
- ShellCheck SC2015 can reject `[ A ] && [ B ] || fail` under the manual
  service-contract lane; express multi-field validation with an explicit
  `if`. Static-musl verification must recognize `file`'s `static-pie linked`
  wording without dropping the static-link requirement.


- Windows MSVC fail-fast exits (`0xc0000409`) from assertions are test
  failures, not crashes to suppress: read the assertion line and the exact
  run/job, then fix the direction/fixture/handle contract. Debian remove
  fixtures must seed realistic state in a non-package-owned subdirectory
  (`netDb/...`), not an unowned root-level file that dpkg may prune with an
  empty package-owned directory.

- GitHub security integration decisions (2026-12-19, static; CodeQL state
  superseded 2026-12-31 and restored 2027-01-02): CodeQL default setup was
  then active remotely with `actions`, `c-cpp`, `go` and `java-kotlin`,
  default suite and weekly schedule, and was incompatible with an advanced
  workflow; no CodeQL workflow or SARIF upload was added then. Default setup
  was disabled on 2026-12-31 (`state=not-configured`) and restored on
  2027-01-02 with explicit user authorization for `actions`, `c-cpp`, `go`,
  `java-kotlin` and `ruby` (default query suite); treat earlier disabled and
  partial language lists as historical.
  Dependency review is exposed only through manual `security.yml` because
  automatic pull-request triggers violate the repository policy. That workflow
  also exports a manual SPDX SBOM through the asynchronous generate/fetch
  report API; the synchronous endpoint is deprecated. Dependabot version
  updates cover only present ecosystems and receive no automatic CI; the
  vcpkg baseline must move with `VCPKG_COMMIT` and both checkout steps. When
  a Dependabot baseline PR is merged externally, synchronize `VCPKG_COMMIT`
  in `build-android.yml` before dispatching manual validation; the
  security-integration static contract rejects a mismatch. Actions SHA
  pinning and a minimal main ruleset blocking deletion and
  non-fast-forward updates are enabled remotely. Optional secret-scanning
  non-provider patterns and validity checks remain disabled because the
  repository API update did not change plan-gated state. PVR, alerts, secret
  scanning, push protection, and environment protection were verified
  read-only. `security-integration-static` checks the file-level contracts;
  new manual workflow runs must be recorded separately from local checks.

- Fixing an early compile stop exposes previously unbuilt test
  translation units. Qualify project namespace helpers at every test
  call site, split hex escapes from following identifier letters, guard
  nonempty vectors before `.back()`, never use Windows macros such as
  `near`/`far` as locals, and choose MinGW-present enum bits. MSVC `/WX`
  makes C4456 shadowing fatal; rename inner locals.
- Workflow text checkers must join shell backslash-newline
  continuations before parsing lists, reject numeric/embedded shell
  redirections as JUnit paths (strip quoted spans first so
  `"report">log` is still refused while `"a>b.xml"` stays legal),
  require `set -euo pipefail` in evidence steps, check resolved tool
  paths, and never append an empty `LD_LIBRARY_PATH` component.
  Perl::Critic rejects ambiguous names such as `record`; use a domain
  name such as `identity_step`. Windows headers reserve legacy
  `small`/`hyper` along with `near`/`far`, so avoid all four as test
  local identifiers. Reset received descriptor fields to `-1` after
  close and charge stale/replay violation budgets before refusing in
  every storage worker.

- When a checker parses workflow shell lists, distinguish host paths from
  container-invoked paths (for example `/ci/debian-derivative-test.sh` in
  apparmor-reproducibility). `tests/check-build-system.cmake` string escapes
  need literal quotes around `DESTINATION "${CMAKE_INSTALL_SYSCONFDIR}/..."`
  needles, and Linux component smoke tests must assert the current
  `i2pd.conf` sysusers/tmpfiles names. Skill/tooling contracts must allow the
  exact Fedora package token without admitting interpreter invocations.
- A source-contract failure is not compiler evidence: inspect script syntax
  and regexes statically, prepare the compile-free checks for manual CI and
  await authorized supervisor dispatch rather than executing them locally.
  Keep cancelled or early-stopped lanes open.

- 2026-12-24 audit records: successful logs can still contain first-party
  warnings and capability skips; scan full successful job logs and report
  Fedora `%check` as 211 selected = 203 passed + 8 capability skips (no
  clean-group rerun), never 211/211. At that historical point CodeQL default
  setup had five languages including `ruby` (later disabled 2026-12-31,
  `state=not-configured`, later restored 2027-01-02); `51494472215` was a
  remote JS/TS configuration anomaly, not a code failure. The dependency-review failure used a malformed
  39-character SHA, not full-SHA incompatibility; `security.yml` resolves
  existing refs (including all-hex names) before SHA classification and passes
  only resolved commits to the action. `check-workflows.pl` enforces block scalars,
  `github.event.inputs`, inline write permissions, CTest `-j`, YAML markers,
  non-cancelling concurrency, per-job timeouts, action shells and the expanded
  static command manifest; `maintenance-checkers.t` carries negative fixtures.

- Opt-in gates are source contracts: `build-linux.yml` `system-openssl-floor`
  requires `linux_floor_toolchains`, `mixed-interop` and
  `tunnel-proxy-interop` require `java_mixed_interop` (default false);
  `build-android.yml` `android-ui`/`android-sign` require `android_ui`/
  `sign_release`; `validation.yml` `perl-quality` requires `perl_style`.
  `check-workflows.pl` pins these gates; never remove an `if:` or enable an
  opt-in lane by default.
- The Linux `interop` job builds `interop-vector-peer`, runs the pinned
  reference/vector/identity/Hybrid/SU3 CTest set, and runs
  `tests/interop/check-ctest-verdicts.pl` to require exactly the named
  testcases with `status=run` and no failure/error/skipped/disabled element.
  The opt-in `mixed-interop` job compiles pinned Java 2.14.1 and native
  `i2pd`, then invokes `mixed-router-exchange.sh` under a 900 s timeout on
  private netid 42 loopback with exact bidirectional I2CP payloads; it has no
  credential or public-network access. The opt-in `tunnel-proxy-interop` job
  builds `buildI2PTunnelJars` and runs the prepared loopback HTTP proxy,
  SOCKS and client-tunnel matrix with per-side negative loopback/clearnet
  controls under a 1200 s outer deadline. A skipped opt-in job is not
  evidence of the lane passing.
- `interop-reference-vectors` now passes `--binary interop-vector-peer`, so
  fixture provenance checks and production-parser expectations compile in
  the same manual job. Keep `FAIL_REGULAR_EXPRESSION` on interop tests and
  do not add Java to the default build/runtime graph.

- The December 25 continuation prepared `test-sybil-analysis`,
  `test-destination-negative-cache`, `test-identicon-render`,
  `test-runtime-services`, and extended `test-blocklist-enforce`,
  `test-tui-protocol`, `test-destination-leaseset-session` consumers and
  `check-control-security.cmake`. `test-runtime-services` compiles
  `daemon/TuiServerCommon.cpp` with the daemon include path;
  `test-sybil-analysis`/negative-cache/renderer link only `libi2pd`.
  `check-legal-metadata.cmake` pins the Identicon MIT and RandomArt
  OpenSSH provenance in `NOTICE`. Keep the new callback/provider source
  boundaries and no-IO/no-HTML contract pins synchronized when those
  modules move.

- The Android continuation extended `RuntimeAdminPolicyTest` for closed
  `runtime-services`/`service-set`/`sybil`/`sybil-run` operands, bounded
  parser/sanitization limits and four-catalog localization; keep
  `check-android-jni-symbols.pl` and `check-android-locales.pl` passing
  when touching `i2pd_android.cpp`, `RouterControlOp` or strings.

- The December 25e continuation registers `test-sybil-persistence` and
  `test-sybil-integration` (the latter compiles `daemon/SybilAdapter.cpp`
  and `daemon/SybilService.cpp` and carries `i2p;security;memory` labels)
  and extends protocol-v8/storage/blind-cache/LeaseSet/TUI/Android
  tests. `tests/check-control-security.cmake` pins protocol version 8,
  Sybil artifact/private/list and daemon persistence wiring, LeaseSet
  receipts, blind-cache codec/marker, web-seed V3/SAF v2/JNI, Android
  conflict review and identity visual payloads. Keep `tests/CMakeLists.txt`
  target/source/label entries synchronized with any new daemon-owned test
  and leave its execution Pending CI until the manual matrix passes.
- Supervisor approval and pending validation tracking live in
  `.agents/workflows/SUPERVISOR-APPROVAL.md`, `.agents/tracking/PENDING-VALIDATIONS.md`,
  `.agents/audits/ci/VALIDATION-MATRIX.md` and `.agents/audits/ci/REGRESSION-HISTORY.md`.
  Environment rules (required reviewers/branch policy) are external
  GitHub settings that static files cannot prove; workflows remain
  `workflow_dispatch` and agents never dispatch, rerun or watch runs.
  Record exact run IDs/SHAs/artifacts and keep historical validation
  separate from current worktree state.
  Manual-only repository workflows do not prove a push is quiet: verify
  read-only `gh api repos/<owner>/<repo>/code-scanning/default-setup`
  before publishing. CodeQL default setup is enabled (restored 2027-01-02
  with explicit user authorization for `actions`, `c-cpp`, `go`,
  `java-kotlin` and `ruby`, default query suite); automatic push/schedule
  CodeQL runs are expected repository security scanning and must be recorded
  and reviewed, while repository-owned workflows stay manual-only. Never
  disable or reconfigure remote security scanning without authorization.

## Do not

- Do not compile, configure, run CTest, sanitizers, fuzzers, Gradle, project
  scripts, validators or compiler `-fsyntax-only` locally. Prepare
  compile-free structural checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not dispatch, rerun, cancel, watch or otherwise mutate workflows or
  GitHub state, or publish artifacts/packages, without explicit authorization
  in the active prompt for that specific operation. Read-only `gh`
  examination of relevant historical errors, warnings, failures, cancellations
  and successful jobs is required before modifying related code and during
  triage; never copy secrets or full logs into the tree. Record failed,
  cancelled and successful runs distinctly; cancelled runs are not validation.
- Do not add `push`, `pull_request`, `schedule`, `repository_dispatch` or
  other automatic triggers. Keep entry workflows `workflow_dispatch`-only and
  restrict `workflow_call` to dedicated `reusable-*.yml` files referenced by a
  manual workflow. GitHub-managed CodeQL default setup is a separate
  repository security-scanning setting (enabled 2027-01-02), not a committed
  workflow; dependency-review remains manual with explicit inputs instead of
  automatic pull-request triggers.
- Do not hide a failure by deleting a test, weakening an assertion or
  suppressing warnings.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Linux OpenSSL 3/4 and OpenBSD check Android configuration and maintenance
  fixtures on the Ubuntu host before provisioning. Keep these checks free
  of build dependencies and retain the target-side CTest coverage.

- Verify tests registered by `openi2pd-build` carry the correct labels; keep
  the workflow label inventory complete. Add a new gate-relevant label to the
  explicit workflow loop.
- Add the job to the manual workflow and document the required toolchain.
- Include platform-specific registration and a negative capability test.
- Prepare evidence retention: run id, revision, commands, tool versions and
  failure logs.
- Record status as pending CI compilation/tests until the authorized run passes.

- Keep uploaded evidence inside `GITHUB_WORKSPACE`; `upload-artifact` v4 does
  not follow absolute paths outside it (for example `/tmp/static-file`).
- Compile-free test scripts are still CMake programs: an invalid escape such
  as `\.`, `\[` or `\0` in `string(REGEX REPLACE)` or `file(WRITE)` can fail
  the whole CTest lane even when no compiler runs.

## Tracking

Early compiler evidence must survive in every job family, not only the
ordinary Linux action. Sanitizer lanes retain separate configure/build
stderr logs, CMake cache and probe YAML even when tests never start.
Review capture with pipefail and unconditional artifact publication as
separate boundaries; negative fixtures must remove upload entries while
leaving tee intact. Missing binaries or logs before their phase starts
are evidence gaps, not clean runtime results. The workflow source guard
and `tools/tests/maintenance-checkers.t` cover this cross-job seam.

Use `CI`/J and `GOV-*`. Record workflow/job, revision, run id, result, first
failure and correction. Keep historical runs clearly separated from current
changes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [CI job and triage matrix](references/ci-matrix.md)
- [CI policy](../../../docs/ci.md)
- [Testing plan](../../../docs/testing.md)
- [Global policy](../../../AGENTS.md)

### APK identity and startup diagnostics

The workflow source guard checks both signing steps separately for literal
package separators. Mutate one guard at a time in the maintenance fixture
so a valid check in the other step cannot satisfy it. For Windows CDB
evidence, correlate the closed probe's console status record with the
loader transcript and image identity before interpreting the debugger exit.

### Failed device and documentation jobs

Inspect step timestamps and completed sibling logs when a whole run is
still active. Treat a log endpoint that has not produced a job archive as
an evidence gap. For a failed emulator, retain the host log and bound ADB
diagnostics separately. For source docs, gate the TODO scan on successful
tool setup and allow it to run after the generator fails.

When a device discovery timeout is confirmed, bind ADB to the emulator's
assigned port and watch its process through transport and boot readiness.
For compile-free readers, check read and close independently. A slurp
returning undef at EOF is a valid empty input where the checker allows it.

After an AVD discovery failure, compare the avdmanager output directory
with the emulator's lookup environment. Check generated files and
emulator-side enumeration before diagnosing boot latency or hardware
acceleration; keep the failure artifact even when instrumentation is skipped.

After successful AVD discovery, distinguish an inaccessible KVM device
from failed guest boot. Keep the bounded acceleration probe and its upload
ahead of instrumentation, and grant access to the hosted job's runner user.

For OpenBSD credential coverage, preserve the root CTest run and use a
private throwaway account and test directory for the focused non-root
run. Require JUnit entries for worker identity, credentials and pre-pledge
torrent storage. Check both the staged binary loop and result loop whenever
this inventory changes. Reject whole-test skips. The credentials test can
still omit its supplementary-group-sensitive subsection; inspect that
diagnostic before claiming coverage. Keep the standalone XML artifact.

Keep distribution compatibility checks opt-in alongside the rolling
compiler/provider matrix. Invoke the selected system compiler explicitly,
verify OpenSSL configuration against the selected system binary, and
retain package versions and JUnit. A patched OpenSSL 3.0.x run does not
establish the exact 3.0.2 floor.

Record the C++ standard library as part of a compiler-floor lane. The
Clang 17 distribution lane deliberately selects the GCC 13 install
directory instead of accepting whichever libstdc++ the runner detects.

Exclude POD from Perl import inventories and keep a verified source import
after the documentation boundary. On a distro CMake failure inspect
script-mode policy defaults. For bind-mounted package outputs, establish
runner directory ownership before container execution when host-side
checksums or provenance must be written.

For a successful interop job, inspect whether the differential runner was
given a binary and record which vectors or source checks actually ran.
Record the Test::More and Perl::Critic outcomes separately when both commands
share a job. An API 29 result is separate from JVM, APK and signing outcomes.

In shell cleanup guards, quote literal dot and dot-dot case alternatives.
They retain their POSIX matching behavior and avoid a false source-command
match in `checkbashisms`. Record ShellCheck and portability outcomes
separately.

After a configuration checker changes, search the Test::More fixture builders
as well as the real configuration. A broad root CTest failure can block
later platform-only probes in the same guest step. Inventory the skipped
evidence by phase and require XML from every phase actually attempted.

Let the optional Perl::Critic step run after successful tooling installation
even if Test::More fails. Keep both outcomes visible in the job and retain
the Test::More transcript with the independent critic report.

When API 29 Gradle dependency resolution receives HTTP 429, compare
the job's cache keys and actual hits before changing the workflow.
The UI job can restore the arm64 Gradle cache for the same dependency
inputs, while native vcpkg caches keep distinct triplet keys.

For Android, compare release ABI selection against the separately
configured emulator build before classifying ABI lint. For Windows
loader snaps, retain the exact DLL attach line and image identity.
A nearby child-process exit supplies a comparison variable, not causal
evidence. Record strict-warning input values when reviewing a lane.

When a source-contract failure repeats after successful compilation,
group the affected jobs by the failing guard. Compare literal fixture
operands with the guard before modifying compiler settings. In a
multi-child startup diagnostic, record each child's own result and
distinguish the debugger's initial breakpoint from a product trap.

When a documentation job compiles several manual pages serially, inspect
its uploaded build transcript for the exact staged page and diagnostics.
Track renderer, help compiler and archive verification separately until
the job reaches each stage.

For the OpenBSD POSIX Make phase, check the dispatch flag in CMAKE_FLAGS
and its own build-make.log upload. The direct Ninja phase has a separate
cache and transcript.

When a translation-view error moves with an unrelated feature, match
the overload and both operands at the failing SHA before assigning a
new incident. A sanitizer configuration that stops building the TUI
does not supply a runtime finding for the router.

A single Gradle invocation covering host tests and lint cannot
attribute an interrupted build to either phase. Keep independent
deadlines and test boundary events without logging application streams.
Inspect the specific ARM64 step separately from the emulator result.

For concurrent manual batches, budget API calls across all watchers.
Check the quota reset on the failed Actions response. After an API
interruption recover the original run IDs and job logs before
classifying any watch exit as a job failure.

For a missing source expression after a time-unit change, inspect
the helper and its consumer independently. Require ordering within
the specific sender from clock capture to guarded serialization.

Run `perl tools/tests/perl-portability.t` in both the validation
`skills-static` lane and `agent-maintenance.yml`; a change confined to
workflow or script files must not wait for an optional build lane to
enforce the host-language policy. Keep the step name free of the
forbidden interpreter token because `check-workflows.pl` scans active
step text as well as commands.

For pinned Windows rebuilds, overlay the complete
`.github/actions/stage-candidate` action (`action.yml` and
`version.cmake`), not only the action entry point. Keep the exact
`.workflow-stage/.github/actions/stage-candidate/action.yml` marker
that `check-workflows.pl` pins while copying every helper file.

Interoperability peer executables must call
`i2pd_enable_sanitizers()` and every interop CTest must carry
`FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}"`; otherwise the
peer links an instrumented archive without runtime flags or a child
sanitizer report cannot fail the test.

A selected Win32 regression belongs in the CMake registration, MSVC
filter, PageHeap list, uploaded executable artifacts and the
compile-free `skills-static` step together. Keep the expected regex in
`tests/read-msvc-test-pattern.cmake` byte-for-byte synchronized with the
workflow filter.

The static-musl verification accepts both `statically linked` and
`static-pie linked` from `file`; pin both spellings in
`tests/check-packaging.cmake`. The agent-knowledge validator's
infrastructure exemption names the real `.github/workflows/
agent-maintenance.yml` file; a nonexistent historical workflow name
does not exempt maintenance-only changes.

The manual Linux workflow includes a `no-torrents` reduced build and
test job. Keep `WITH_TORRENTS=OFF` in a real manual lane because
`NO_TORRENTS` guard holes compile only in that configuration.

For Android APK verification, inspect every `classes*.dex` in both
debug and release APKs for the DEX header/version and forbidden Java 25
bootstraps, and compare the packaged `libi2pd.so` exported `Java_*`
symbols against the complete checked-in JNI header list. The Java 25
probe stays API-29-safe, requires `od`, accepts the app's sealed,
record, enum-switch and `case null` forms, and scans its D8/R8 DEX
outputs. `check-config.sh` rejects reflection/method-reference/API
forms that evade simple member-call patterns.

Keep the tool hardening and catalog-fixture tests registered where both
CTest and Perl lanes discover them: `tools-common`, `tools-hardening`,
`i18n-catalog-fixtures` and `control-log-privacy-static`. Validate
workflow input shapes and bounds before use, give every entry workflow a
non-cancelling `concurrency` block, and keep the compile-free static
checker synchronized when workflow step names or evidence markers move.

The Android JUnit checker requires the current unit suites
(`RouterControlOpTest`, `CommentPresentationTest`) and device suites
(`RouterComponentAuthorityTest`, `RouterControlClientDeviceTest`) in
addition to SAF broker coverage; a generic "some test ran" report is not
enough. Sanitizer and distribution-floor builds enable
`I2PD_BUILD_MAIL=ON` so `test-mail` is part of the matrix. The HTTP fuzzer
covers all five tunnel transformer modes and the privsep fuzzer covers
network/stream batch parsing.

The system OpenSSL floor needs evidence of the full GPGME vendor revision
and a separate `floor-openpgp.xml`. Require both named non-root provider
tests to run, in addition to the eight general worker cases. A skipped
OpenPGP result cannot replace either case. Do not archive disposable
provider homes, keys, message bytes or the helper environment.

Keep two plain mail cases in `mail.txt` for `debian-stable-clients`
and `debian-stable-otr`. Require four cases in `openpgp.txt` for
`debian-stable-openpgp` (GPGME 1.x) and `debian-testing-openpgp`
(GPGME 2.x). Check `contrib/ci/debian-derivative-test.sh` for the
expected ABI and fixture UID before accepting any report.

Negative fixtures for `check-workflows.pl` must witness each substitution
before asserting rejection. Under Perl `/x`, literal spaces in workflow
tokens need character classes or escaped quoting; use full-line markers
where a prefix would satisfy a mutation (such as the pinned
`.workflow-stage` path), and restore shared temporary workflows like
`agent-maintenance.yml` before the next fixture function runs. The OpenSSL
branch and OpenBSD lanes run `tools/tests/maintenance-checkers.t` before
compiling, so stale fixtures stop those jobs before any native diagnostic.
Cross-directory fixture paths in `tools/CMakeLists.txt` use
`${PROJECT_ROOT}` rather than `${CMAKE_CURRENT_SOURCE_DIR}`; otherwise
`tools/tests/perl-portability.t` and the optional Perl::Critic inventory
disagree with recursive discovery. The OpenBSD VM host can be several times
slower than Ubuntu runners; `perl-maintenance-checkers` keeps its full fixture
suite with a 300-second CTest timeout instead of skipping assertions or
reducing coverage.

A Windows MSVC build compiles translation units in parallel, so a failed
job log can disclose multiple independent compile defects even after the
first library error. Read the complete failed job log and correct every
reported translation unit rather than stopping at the first error.

When newly executed fixtures fail across several lanes, inspect the
production contract before relaxing expectations: a RouterInfo introducer
mutator held `SSUExt::mutex` across `InstallAddresses()` (reachability
re-enters the same lock), and the Linux stream-worker seccomp profile
denied `fstat`/`newfstatat` needed by descriptor validation before
SCM_RIGHTS handoff. Conversely, distinguish real defects from fixture
mistakes: SAM deadline clamps and separators, LeaseSet2 zero-lease
withdrawal records, the raw 16-peer DSRM cap, async close races, and
`poll()` returning EOF after peer close are test-contract errors. Check
all parallel lanes for the same root cause, and never weaken a valid
liveness/security assertion to hide a failing product path. An Asio
default-constructed steady_timer has epoch expiry (`time_point{}`), not
`time_point::max()`; test resend scheduling by comparing against epoch.
Shell checkers shared with OpenBSD must use POSIX ERE instead of GNU
`\b` word boundaries.

Keep `.agents/audits/ci/PENDING-VALIDATIONS.md` on the
`ID/Component/SHA/Workflow/Platform/Priority/Reason/Status` columns and
default new cases to `AWAITING_SUPERVISOR_APPROVAL`. Split Perl regular
expressions under `RegularExpressions::ProhibitComplexRegexes` into short
named `qr//` chunks instead of suppressing the policy. Unix port source
archives must include hidden repository files except `.git`, and every new
shell helper or required TUI test belongs to the syntax, checker and
verdict inventories.
- The manual Linux `interop` job requires Perl, selects `interop-static` and
  `snark-interop-static`, and lists both in `check-ctest-verdicts.pl`;
  `validation.yml` `skills-static` runs `check-snark-interop.cmake`.
  `snark.tsv` currently has 26 explicit rows (TEST-4701–4726, with 4724–4726
  open magnet variants). CMake list variables split on semicolons: protect
  semicolons in scenario rows before line splitting (TEST-4725 contains
  them), and check the real `-P "${CMAKE_CURRENT_SOURCE_DIR}/..."` inventory
  spelling. Keep `TEST-4801` for the SAM stream report, not TEST-0439.
  The static checker's helper functions dereference named CMake variables,
  pins private-directory/no-follow uid+mode checks, Perl control-socket
  pid/uid/gid equality, the creator-recorded M piece sizes (128 KiB Java
  `bundle` and 256 KiB native `bundle`/M metadata fixture) and forbids
  PASS/FAIL scenario verdicts. Checking those strings is not a Snark exchange
  result; the latest historical Linux run `52772305414` failed five I2PSnark
  jobs and does not validate the current tree. Keep fresh exact-revision
  manual evidence separate.
- Historical 4.2.0 proxy evidence emitted `PROXY_PROBE_OK socks-negative
  reply=2`; the tightened probe requires Java `reply=2,4` plus exact EOF and
  passed on the 4.3.0 commit `089cd1795` in run `53074756065` with OpenSSL 3
  and 4. Parser fixtures remain historical 2.13.0 provenance; never cite them
  as 2.14.1 validation.

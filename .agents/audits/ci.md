<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: ci.

Documents project documentation.

-->

# CI policy and workflow linting

## Candidate validation on main

The distribution compiler matrix retains its root suite and repeats
eight worker and storage cases after dropping privileges. The second
JUnit report must contain one executed success per selected case.
Compare both reports before diagnosing a capability gap.

Run `release-preparation.yml` manually with `long_soak` enabled.
Its read-only source job compares two gzip archives and checks the Git
commit, header and notices. A separate Linux job builds the Debug daemon
without the TUI and runs `tests/daemon-recovery.pl` as the runner user
inside a loopback-only network namespace. The short mode holds for 60
seconds. The full mode holds for 1,800 seconds. Never upload the private
directory, router identity, raw process arguments or daemon logs.

Run both Linux OpenSSL branches, the distro compiler floor and Java
differential, Windows, OpenBSD, Android with UI, packaging with pinned
images, validation including Perl, sanitizers and fuzzing, crypto TSan,
agent maintenance and security. Keep Android signing disabled during
preparation. Verify workflow inputs and the full SHA on every job.

The `stage-candidate` composite action labels successful main builds with
version, target and commit. Windows candidate trees are archived as
`.zip`, while Linux, OpenBSD and source archives remain `.tar.gz`. Passing
`source_ref` to the Windows workflow requires the exact lowercase source
commit. Resolve any tag before submitting it. After CTest and installation
the workflow overlays the reviewed staging action, which verifies HEAD
before recording that commit. Check the manual artifact ID, digest and
attempt separately. Source, staged installation, regular Debian, static Debian and
unsigned APK artifacts have distinct scopes. The workflow-specific
evidence uploads retain their diagnostic names. Check every archive
against its SHA256SUMS and BUILDINFO independently. A successful sibling
job can still produce artifacts in a failed run. The
[4.1.0 release gate](../../docs/release/4.1.0-readiness.md) records the complete
published matrix on the tagged commit; the historical
[4.0.0 readiness register](../../docs/release/4.0.0-readiness.md) records the previous
published validation. The workflows themselves have no publication step.

Every entry workflow is **manual-only** (`workflow_dispatch`), including
`.github/workflows/agent-maintenance.yml`, which runs compile-free agent/skill
synchronization checks on demand. A dedicated `reusable-*.yml` workflow may
declare `workflow_call` only when referenced by a manual `workflow_dispatch`
workflow; `secrets: inherit` is forbidden. No workflow runs automatically;
`push`, `pull_request`, `schedule` and `repository_dispatch` triggers are not
allowed.

The c25a0b08 audit separates passing native/sanitizer suites from runner DNS
failures before source documentation and service/package validation. See
[the exact-run inventory](ci/TEST-FAILURES.md) for TF-103 and skipped coverage.
Prepared `test-udp-ack-lifecycle` joins the normal native CTest list and full
manual sanitizer suites; registration does not establish compilation or
execution. The Windows caller-PC diagnostic remains a separate manual run.

The Linux build matrix is two workflows, one per OpenSSL branch:
`build-linux-openssl3.yml` and `build-linux-openssl4.yml`. Each installs the
latest Homebrew `openssl@3`/`openssl@4` bottle plus the precompiled GCC, LLVM,
CMake, Ninja, Boost, zlib, MiniUPnPc and ncurses bottles, verifies that the
installed keg reports the same version as the formula, and then builds and
tests with both GCC and Clang. Keep source-built dependencies out of those
branch lanes. The separate `crypto-tsan.yml` diagnostic builds a pinned
OpenSSL revision with TSan to investigate synchronization inside providers;
an uninstrumented bottle cannot supply that evidence. It retains the same
Clang across library and project builds, checks linked paths and uploads
matching images/logs. Run 42422405960 passed the focused diagnostic on
9f5320b2409003cf05df3b1d8968a7a3ebe6949e. This does not validate the full
sanitizer matrix or subsequent local changes. The shared TSan dependency
action and compiler-macro patch are prepared for both the diagnostic and
the full TSan row; ASan/UBSan and the branch bottle lanes remain separate.

The remaining manual lanes are split by concern so a dispatch does not pay
for unrelated jobs:

- `build-linux.yml` runs the component install/consumer check, an opt-in
  Ubuntu GCC 13/Clang 17 distribution-floor lane with eight unprivileged worker
  cases, a reduced `WITH_TORRENTS=OFF` build/test job, the pinned Java
  interop-reference/vector/identity job, and opt-in `java_mixed_interop` jobs
  (OpenSSL 3.x/4.x matrix) that stage isolated Java 2.14.1 and native routers
  on private network ID 42 for bidirectional I2CP payload exchange and for the
  prepared I2PTunnel/proxy HTTP/SOCKS/client-tunnel matrix. `check-workflows.pl`
  requires the opt-in job gates.
- `build-android.yml` runs the arm64-v8a and x86_64 build/unit/Lint/APK lanes
  and, opt-in through `android_ui`, the API 29 emulator UI/accessibility lane;
  `android-sign` is enabled only by the explicit release-signing input.
- `validation.yml` merges C++ source documentation, the compile-free agent
  skills, opt-in Perl quality, the ASan+UBSan/UBSan/TSan matrix and the
  bounded libFuzzer smoke pass. `check-workflows.pl` requires each job to
  stay in its owning workflow and refuses a reintroduced aggregate
  `build.yml` or `fuzz.yml`.
- `security.yml` is a manual-only dependency review over explicit `base_ref`
  and `head_ref` inputs. It uses `actions/dependency-review-action` with
  `fail-on-severity: high` and `license-check: false` because the project has
  no license policy; it deliberately has no pull-request trigger. Its
  independent `sbom` job exports the Dependency Graph SBOM through the
  asynchronous `generate-report`/`fetch-report` API, validates SPDX 2.3 JSON,
  writes `SHA256SUMS` and uploads a seven-day artifact. Dependabot alerts,
  security updates, private vulnerability reporting, CodeQL default setup and
  administrator-only repository settings are documented in
  [GitHub security integration](../../docs/security/github-security.md).

`validation.yml` always generates C++ API HTML with `docs/Doxyfile.source`;
Android Javadoc runs with the Android lane, which already provides the debug
Java compiler's Android SDK, dependency and generated-class paths, JDK 25 and
package-private APIs. Doxygen checks
documented parameter and reference syntax, and Javadoc runs doclint with
warnings treated as errors. Missing comments are not counted as successful
coverage: the documentation audit remains open until each subsystem is
reviewed. The C++ job also uploads a list of TODO/FIXME/XXX candidates for
human comparison with `TODO.md`; a textual match can include a string literal
and does not establish that a marker is tracked. External specification URLs
still require review. Generated reports are CI artifacts, not installed files.
Source documentation passed in Validation run
[42056754181](https://github.com/daviduhden/openi2pd/actions/runs/42056754181)
at `01960093aeff480d24ed8507878355a643da168f`; that result does not establish
complete documentation coverage or validate later local changes. The
language-specific comment conventions, Doxygen/Javadoc/POD rules and the
review checklist are in [source documentation](../../docs/source-documentation.md).

## Historical diagnostics and regression patterns

The source inventories preserve observed evidence separately from static
risks and unresolved causes:

- [Compilation errors](ci/COMPILATION-ERRORS.md)
- [Compiler and tool warnings](ci/COMPILATION-WARNINGS.md)
- [Runtime and sanitizer findings](ci/RUNTIME-ERRORS.md)
- [Test and integration failures](ci/TEST-FAILURES.md)
- [Compilation patterns](ci/COMPILATION-PATTERNS.md)
- [Regression patterns](ci/REGRESSION-PATTERNS.md)

Each record identifies the published revision and lane, preserves the
diagnostic, distinguishes cause from hypothesis, and states whether a
correction has static review or CI evidence. Search semantically related
callers and platform branches before closing a finding.

Configure and build evidence must survive a failure before CTest starts.
The OpenSSL composite and sanitizer jobs capture merged stderr/stdout with
pipefail, then always upload the named logs, CMake cache and configure-probe
report. Negative source fixtures independently pin capture, failure
propagation and upload; no missing test binary is interpreted as a clean run.

## Hardening applied

- All third-party actions are pinned to commit SHAs with a version comment.
- Every `actions/checkout` uses `persist-credentials: false`, preventing the
  job token from being left in the workspace for later steps/artifacts.
- Dispatch inputs pass through typed environment values and shell validation
  rather than direct template expansion in `run:` blocks; the OpenBSD strict
  warning input follows this rule. Artifact uploads keep short retention,
  cache keys include toolchain pins, and the fuzzer step summary never embeds
  raw crash stderr. `security-integration-static` checks the policy, private
  reporting, Dependabot, manual security workflow and secret-hygiene files.
- Workflow files start with `---` and pass `yamllint`.
- `.yamllint.yml` allows the `on` key used by GitHub Actions and a bounded
  line length for long shell commands.
- Linux CI is a manual Clang/GCC matrix. Test jobs configure with
  `BUILD_TESTING=ON` and `I2PD_BUILD_TUI=ON`, build the complete target graph,
  run the full CTest suite and validate `i2pd --version`; the install job
  deliberately uses `BUILD_TESTING=OFF` and validates components and the
  exported consumer package. The Perl syntax,
  Python-free portability, branding, documentation-link, `i2pdctl`,
  JNI-symbol, native-catalog, install-layout and static
  interoperability-fixture checks run in the same jobs. The Homebrew toolchain action installs the latest Homebrew Perl and
  exposes both `perl` and `prove` ahead of the runner Perl, so CMake's
  `find_package(Perl)` and the shell checks use one interpreter. A
  `ctest -N -L` inventory also verifies that the docs, i2p, security, memory,
  IPC, TUI, torrent, tools, Perl, interop, platform and Android groups are
  registered. `.perlcriticrc` is prepared for an opt-in style pass
  (`-DI2PD_PERL_CRITIC=ON`); Perl::Critic is not a required dependency, and the
CMake target is registered only when `perlcritic` is already installed. A
dispatch-only `perl_style` input installs the distribution
`libperl-critic-perl` package, compiles every maintained script, runs the
Test::More suites and the critic profile without CPAN. The
Linux lane also runs the optional style pass when the executable is present;
the component-install lane checks every tool binary, `i2pdctl` and
`LICENSE.i2pd-tools`.
- Android CI runs the compile-free Java 25 toolchain guard, JVM unit tests,
  `lintDebug` and `lintRelease`, Javadoc and JNI-symbol parity, native
  arm64-v8a and x86_64 JNI links, the AGP-selected D8/R8 `--min-api 29` probe,
  a class-file-major-69 assertion and standalone debug and unsigned release
  APK builds for both ABIs. The APK steps assert each ABI's `libi2pd.so` and
  `libc++_shared.so`, every exported JNI symbol against the checked-in header,
  every `classes*.dex` DEX 039/header and forbidden Java 25 bootstrap absence,
  the bundled configuration and the exact reseed/family certificate count.
  The APKs use the vcpkg-installed arm64-android and x64-android prefixes,
  c++_shared and the runner's NDK; no dependency is downloaded into the source
  tree. The default Android lane runs JVM unit tests; the opt-in `android_ui`
  API 29 emulator lane executes the instrumentation suite, and only the arm64
  release split is eligible for production signing.
- The `interop` job checks the current comparison target `i2p-2.14.1` with
  `check-reference.sh`. A separate read-only `i2p-2.13.0` checkout validates
  the historical vectors' source-line provenance using `check-vectors.pl`.
  Both checkouts are temporary and external to the source tree. The job also
  builds `interop-vector-peer` (production I2NP/I2CP/SAM parsers), runs
  `interop-vectors` and `interop-reference-vectors`, exercises
  `identity-peer` in both directions against Java-generated Ed25519, P-256,
  P-384, P-521 and RSA-2048 destinations, and passes the JUnit XML through
  `tests/interop/check-ctest-verdicts.pl` to require exactly the named
  successful testcases. Neither reference verification nor historical fixture
  checks establish 2.14.1 interoperability. The job never contacts a live I2P
  peer or publishes. The opt-in CMake target `hybrid-peer` compiles the Java
  endpoint outside the checkout. CTest `interop-hybrid` uses anonymous pipes
  for 22 exchanges and uploads only the verdict XML. This target
  requires ML-KEM on the selected Linux OpenSSL provider.
- The opt-in `mixed-interop` job (input `java_mixed_interop`, default false)
  clones the pinned Java 2.14.1 tag, builds its router, compiles
  `MixedRouterExchange.java`, builds the native `i2pd`, and runs
  `mixed-router-exchange.sh` with a 900-second outer timeout. The script uses
  loopback only, private network ID 42, loopback NTCP2/SSU2/I2CP ports,
  disabled proxy/SAM/BOB/TUI/I2PControl, seeds each router's signed
  `router.info` into the other's canonical netDb shard, and verifies exact
  bidirectional I2CP datagram payloads. It reads no credentials, starts no web
  console and makes no public-network contact. No result exists for the
  current worktree until that manual job is dispatched.
- The opt-in `tunnel-proxy-interop` job (same `java_mixed_interop` gate,
  OpenSSL 3.x/4.x matrix, 1200-second outer deadline) builds Java 2.14.1
  `buildI2PTunnelJars` and native `i2pd`, compiles `I2PTunnelExchange.java`,
  and runs `tunnel-proxy-exchange.sh` with `proxy-service-probe.pl` on the
  same loopback/private-netid isolation. It tests native HTTP/SOCKS/client
  tunnels to Java-published HTTP/TCP services and Java HTTP/SOCKS/client
  tunnels to native services, plus loopback/clearnet negative controls. The
  matrix is prepared and not executed for this worktree; the script owns
  fixed loopback ports and deletes its temporary keys/state.
- The sanitizer matrix builds ASan+UBSan, UBSan-only and TSan configurations
  separately and runs the full CTest suite serially with 300 s per-test
  budgets. Sanitizer failures are not suppressed.
- A compile-free, independent `skills-static` job (no `needs:` relation to the
  build matrix) runs the Agent Skills, language-modernization, control/security,
  i18n, tools, legal, upstream-pin, service, build-system, packaging,
  documentation-link/navigation/branding/Doxygen, Android static
  locale/javadoc/JNI and maintenance-checker contracts, plus
  `arch-build-test.sh --self-test`; drift fails without a compiler or service.
  Its failure still fails the workflow but does not cancel or block parallel
  build jobs.
- The `Validation` workflow's fuzzing job builds all fifteen libFuzzer targets, runs
  the one-input `ctest -L fuzz` entries, then runs a bounded per-target pass
  (dispatch input `fuzz_seconds`, default 30) from the checked-in corpus. Every executing CTest call uses `-j` where safe, `--no-tests=error`
  and `--output-junit`, and uploads the JUnit/CTest logs as evidence. Fuzzers are not part of the default build; the generated corpora and
  crash reproducers are uploaded as short-retention artifacts. The workflow
  does not claim a long-running corpus campaign.
- A compile-free `workflow-static` check (`tools/scripts/check-workflows.pl`)
  requires `workflow_dispatch` for entry workflows, allows `workflow_call`
  only in dedicated `reusable-*.yml` files referenced by a manual entry
  workflow, rejects `push`, `pull_request`, `schedule`, `repository_dispatch`,
  `secrets: inherit` and any `continue-on-error`, enforces `-j` and
  `--no-tests=error`/`--output-junit` on executing CTest calls, detects
  block-scalar/`github.event.inputs` interpolation and inline write
  permissions, and checks YAML markers, non-cancelling concurrency, job
  timeouts, action shells, security ref resolution and the required static
  command manifest. It runs in `skills-static` and as a CTest target;
  negative fixtures live in `tools/tests/maintenance-checkers.t`.
- The manual `Packaging and service validation` workflow runs the service and
  packaging static contracts (`check-services.cmake`,
  `check-build-system.cmake`, `check-selinux-policy.cmake`,
  `check-packaging.cmake`, `check-workflows.pl`, `check-shell-policy.pl`,
  `check-packaging-inventory.pl`, `update-packaging-metadata.pl --check`,
  `check-doc-links.pl` and `check-doc-nav.pl`), OpenRC/runit shell checks,
  `ksh -n` for the OpenBSD rc.d template and `shellcheck` (no service manager
  is installed or started). A separate `service-install-matrix` job configures
  each selectable manager, installs only the `Service` component into a
  staging prefix, checks the documented files (including `finish`,
  `log/config`, `timeout-finish` and `dependencies.d/base`), asserts no
  `notification-fd`, and rejects the dinit/Upstart samples. It never starts
  the router or the manager. The Debian lane installs `apparmor`,
  `apparmor-utils` and `desktop-file-utils`, validates both the router and
  TUI profiles with `apparmor_parser -Q -T`, checks the desktop entry, the
  docs/branding/man-page payload, the sysusers/tmpfiles modes, the exact
  `/etc/apparmor.d/usr.bin.i2pd-tui` TUI ownership and the
  `Breaks`/`Replaces` split, then builds both Debian binary packages, runs
  lintian, verifies the installed unit and manifests, preserves a conffile
  across reinstall, runs `autopkgtest`, and checks remove/purge data
  preservation. The same workflow builds a fully static musl router, packages
  it as a Debian artifact and builds the multi-stage container image. The
  service-contracts job also runs the compile-free SELinux policy contract and
  maintenance shell checks. The OpenBSD port, live Devuan/Ubuntu service runs,
  Arch/Artix clean-chroot validation and enforcing AppArmor/SELinux service
  runs remain separate pending targets; Arch/Artix pacman lifecycle
  validation did pass on `79cf34a95` (`51612639313`), while a source-only
  service contract never claims package validation.
- The packaging documentation and metadata continuation adds the
  `docs/packaging/` matrix (overview, Debian/Devuan/Ubuntu, AppArmor, Arch,
  Artix, Pacman, Fedora, Atomic/bootc, SELinux, Homebrew, reproducibility,
  compatibility and init-system index) plus compile-free
  `check-doc-links.pl`/`check-doc-nav.pl` metadata checks. No new package
  repository, PPA, AUR entry, RPM/DEB/Pacman artifact or Homebrew bottle is
  published by any workflow. The Arch/Artix recipes passed the manual
  `makepkg`/pacman lifecycle on `79cf34a95` (`51612639313`), and the
  remaining clean-chroot/optional lanes stay separate; later worktree
  packaging edits remain static/pending.
- `Debian derivatives packaging validation` is a manual workflow covering
  Debian stable/testing/unstable, Devuan stable/testing/unstable (now with
  autopkgtest requested) and Ubuntu 24.04/26.04/26.10 containers, with
  `actions: read` for the piuparts artifact download. It asserts the Ubuntu
  `universe` component, installs `systemd` where available without starting
  services, runs the smoke test after reinstall/upgrade, supports optional
  Debian and Ubuntu upgrade lifecycle jobs plus host piuparts, and chowns
  container outputs to the runner before finalization.
- `Arch and Artix packaging validation` is a manual workflow covering Arch
  and Artix OpenRC/runit/s6/dinit containers and the Arch/Artix
  `openi2pd-git` recipes. The helper compares rendered PKGBUILD/
  `makepkg --printsrcinfo` metadata with the checked-in `.SRCINFO`, validates
  package payloads, dotted `pkgrel` upgrades, non-systemd Artix package
  purity, init files and runner-owned output finalization.
- `Fedora RPM and Atomic validation` is a manual-only workflow with
  `rpm-build` (Fedora 44, 45 and Rawhide), `selinux-policy` (policy compile
  with `selinux-policy-devel` and static contract), `mock-build`,
  `fedora-vm-validation` (Fedora Cloud VM: install, SELinux enforcing,
  service start/stop, sysusers/tmpfiles, AVC audit and upgrade/remove
  preservation) and `fedora-atomic-vm` (bootc/rpm-ostree immutable VM).
  `pinned_images` selects verified Fedora and bootc image digests, the
  Atomic lane has an explicit opt-in `atomic_tcg` fallback for runners
  without KVM, and the Mock lane has a larger timeout with container log
  capture and an explicit no-RPMs diagnostic. The pre-release jobs reuse
  `prepare-source-archive.sh` and build a deterministic archive from the
  checked-out commit without changing the tracked release source checksum;
  the stable v4.1.0 archive lacks the SELinux packaging files and the spec
  `%prep` fails clearly instead of silently dropping the SELinux subpackage.
  Container jobs validate build metadata and payload; the default Fedora
  44/45/Rawhide RPM, Mock and SELinux compile lanes passed on `79cf34a95`
  (`51612645099`; `%check` selected 211 tests = 203 passed + 8 capability
  skips, with no clean-group rerun). SELinux enforcing, systemd service
  behavior and immutable-host semantics require the real opt-in VMs and
  remain pending until dispatched.
- `Homebrew formula validation` is a manual Linux x86_64/arm64 workflow
  checking the tap formula with `--tap-formula`, canonical `i2pd` paths
  (rejecting noncanonical `openi2pd` paths), formula style, strict online
  audit, source install, test, linkage, service metadata, installed layout
  and optional source bottle artifacts (never published). The canonical
  formula is `contrib/homebrew/Formula/openi2pd.rb`; the public tap is
  `daviduhden/homebrew-openi2pd`.
- `Packaging metadata validation and update` is a manual workspace-only
  workflow for `tools/scripts/update-packaging-metadata.pl`; it validates
  current metadata including versioned `.SRCINFO` `depends`/`provides`, and
  with explicit inputs updates owned surfaces atomically, validates
  `--changelog-date` round-trip, requires Debian/Android version
  preconditions, and uploads a patch including newly created files via
  intent-to-add without committing or pushing. Historical run `51415543404`
  succeeded for the metadata check; that result applies only to the revision
  it ran and does not validate the local packaging changes.
- The Windows workflow has three manual jobs: `windows-manual` builds the
  compiled offline CHM, MSYS2/Clang64 builds the complete target graph and
  runs all registered Windows tests, and the native MSVC job remains
  TUI/API-focused, builds the TUI tests and verifies installation.
  Dependencies are build-time only; the installed product downloads nothing.
- Build/test/package and maintenance workflows are all
  manual-only; the maintenance gate runs no build or test. Entry workflows use
  `workflow_dispatch`; dedicated `reusable-*.yml` workflows may use
  `workflow_call` only when called by a manual entry workflow, and
  `secrets: inherit` is rejected. The static guard rejects every automatic
  trigger. `cancel-in-progress: false` keeps an in-progress run but GitHub may
  still replace a pending run in the same concurrency group when a newer
  dispatch is queued. CTest logs, package outputs, Android reports and fuzz
  corpora are archived as short-retention artifacts.

## Validation commands

`check-workflows.pl` is the manual CI/agent-maintenance static guard. The
extra workflow linters below are optional maintainer-local checks; no manual
workflow installs or runs `zizmor`, `yamllint` or `actionlint`.

```sh
perl -c tools/scripts/check-workflows.pl
perl tools/scripts/check-workflows.pl
# Optional local-only linters (not a CI dependency):
zizmor --offline --persona=regular .
zizmor --offline --persona=pedantic .
zizmor --offline --persona=auditor .
yamllint -f parsable .github/workflows .github/actions
actionlint .github/workflows/*.yml
```

Manual dispatch and log collection use the published revision only:

```sh
gh workflow run "Linux OpenSSL 3.x" --ref main
gh workflow run "Linux OpenSSL 4.x" --ref main
gh workflow run "Linux" --ref main
gh workflow run "Android" --ref main
gh workflow run "Validation" --ref main
gh workflow run "Security" --ref main -f base_ref=main -f head_ref=<reviewed-ref-or-sha>
gh workflow run "Windows" --ref main
gh workflow run "OpenBSD" --ref main
gh workflow run "Packaging and service validation" --ref main
gh workflow run "Fedora RPM and Atomic validation" --ref main
gh workflow run "Homebrew formula validation" --ref main
gh workflow run "Packaging metadata validation and update" --ref main
gh workflow run "Release preparation" --ref main -f long_soak=true
gh workflow run "Agent Knowledge Validation" --ref main
gh workflow run "Instrumented OpenSSL TSan diagnostic" --ref main
gh run watch <run-id> --compact --exit-status
gh run view <run-id> --log > /tmp/openi2pd-ci.log
```

The workflows are published on `main`; dispatches always run the remote
revision, never the local uncommitted worktree.

At the 2026-12-19 local static checkpoint, `zizmor` 1.33.1 reports no findings
in regular, pedantic and auditor modes; the earlier 2026-11-07 1.32.0
checkpoint was also clean. The only auditor-level items are inline,
rule-specific and justified: `self-repository` for the local
`./.github/actions/*` calls that actionlint 1.7.12 cannot express with
GitHub's `$/` syntax; `github-env` for the Homebrew composite action, which
writes only a validated formula and trusted prefix paths from manual
workflows; and `misfeature` for the custom `setup-msys2` and
`vmactions/openbsd-vm` shells those actions require. `yamllint` and
`actionlint` are clean. These are static checks; they do not replace a GitHub
Actions run.

## 2026-10-19 dispatch audit

These runs were dispatched with `gh` against published `main@800c8627`; they
do not exercise the local uncommitted tree:

| Run | Revision | Result | Failure observed |
|---|---|---|---|
| `39189489953` Linux and Android | `800c8627` | failure | Linux: `PayloadWriter::U64` in `test-privsep-protocol`; Android: `UnixDaemon.cpp` compiled against `DaemonAndroid` |
| `39189492769` Windows | `800c8627` | failure | MSYS2: `tools-smoke` could not find `routerinfo`; `test-tui-win32-pipe` assertion/DACL. MSVC: `Visual Studio 17 2022` generator not found on `windows-latest` |
| `39189495752` OpenBSD | `800c8627` | failure | `privsep/Worker.cpp` uses undeclared `getexecname()`; OpenBSD VM exited with code 1 |

Logs were downloaded for triage; corrected-revision reruns remain blocked by
the no-commit/no-push constraint. The local fixes for these old-revision
failures are recorded in `TODO.md` and `PROGRESS.md`, not attributed to the
published runs.

## 2026-10-21 dispatch against current `main`

These runs were started with `gh` against the remote `main` revision
`284544a5256043755b197f61e42aee56dbf65032`; they do not include the local
uncommitted tree. Logs were downloaded for the completed jobs.

| Workflow | Run id | Revision | State |
|---|---|---|---|
| Linux and Android | `39688898520` | `284544a5` | failure: `libi2pd/Transports.cpp:693` parse error in Linux GCC/Clang, Android and both sanitizer jobs; interop success |
| Windows | `39688906891` | `284544a5` | failure: both MSYS2 and MSVC failed at the same `Transports.cpp:693` parse error |
| OpenBSD | `39688913964` | `284544a5` | failure: same `Transports.cpp:693` parse error |
| Fuzzing | `39688921868` | `284544a5` | failure: same `Transports.cpp:693` parse error before fuzz execution |
| Packaging and service validation | `39688929467` | `284544a5` | Debian package build failed at `Transports.cpp:693`; service contracts success |

## 2026-12-23 packaging continuation runs (historical evidence)

The following manual runs were inspected read-only for the multi-distribution
packaging continuation. They were executed against published revisions, not
against the local uncommitted packaging changes, and none validates the
current tree:

| Run | Workflow / job family | Observed outcome |
|---|---|---|
| `51415543404` | Packaging metadata validation and update | Success for the metadata check; evidence is limited to that run's revision and does not establish package builds or the new Arch/Artix recipes. |
| `51415543679` | Homebrew formula validation | Failed style checks with seven formula offenses; the formula was corrected statically and awaits a fresh manual Linux x86_64/arm64 run. |
| `51415543068` | Fedora RPM and Atomic validation | Failed builds/lanes: missing RPM `pkgconfig(systemd)` build dependency, SELinux policy `portcon` module compile error, Mock rebuild timeout/exit 137, and the Fedora Atomic VM lane requiring `/dev/kvm` unavailable on the hosted runner; the Cloud VM was not independently validated after the earlier build failures. Static corrections are pending fresh CI. |
| `51415564251` | Packaging/service static lane | Service-contracts SELinux checker hit a CMake regex error; checker corrections were prepared statically and await fresh manual runs. |
| `51415562961` | Agent Skills Perl inventory | Agent Skills Perl::Critic inventory failed; inventory corrections were prepared statically and await fresh manual runs. |

Other dispatched runs that were still in progress, cancelled or unavailable at
the time of this note have no inferred outcome; do not treat missing results
as success. No local compile, package build, service start, VM run,
AppArmor/SELinux enforcing test, lintian/autopkgtest or workflow dispatch was
performed for this documentation continuation. These December 23 runs are
historical and superseded by the December 24 matrix on `79cf34a95`; later
worktree packaging/CI fixes remain **Implemented / static**, **Pending CI
compilation** and **Pending CI tests** until a fresh run on the exact
published revision passes.

## Pending

- Repeat the complete manual matrix, including Android API 29 emulator
  tests and signed-release artifact verification where authorized, for
  each future stable candidate. The published 4.1.0 matrix is recorded in
  the [4.1.0 readiness register](../../docs/release/4.1.0-readiness.md); the
  historical 4.0.0 candidate matrix and signed APK recovery are recorded in
  the [4.0.0 readiness register](../../docs/release/4.0.0-readiness.md).
- Keep unresolved platform/product limitations in the
  [4.1.0 readiness register](../../docs/release/4.1.0-readiness.md), historical
  [4.0.0 readiness register](../../docs/release/4.0.0-readiness.md) and feature
  register while they remain outside tested scope.
- Keep the action SHAs updated deliberately; do not switch back to mutable
  tags.

## See also

- [testing](testing.md)
- [build system](../../docs/build-system.md)
- [Developer guide](../../docs/developer-guide/README.md)
- [Supervisor approval model](../workflows/SUPERVISOR-APPROVAL.md)
- [Pending validations](../tracking/PENDING-VALIDATIONS.md)
- [Validation matrix](../../.agents/audits/ci/VALIDATION-MATRIX.md)
- [Regression history](ci/REGRESSION-HISTORY.md)
- [Interoperability program](../../docs/interoperability/README.md)

## Timer and command-line regression controls

CE-088 recurred at 74d49559 because the timer source guard omitted a new file.
The read-only timer/deadline-name checker now scans native components; its
negative CTest fixtures vary operands, whitespace and pointer access while
retaining valid socket controls. Name matching is not complete type analysis.
Native command-line controls distinguish defaults from explicit credentials.
Isolated children and real-router probes require exact refusal status and a
trusted outcome, reject secret/sanitizer output and never use WILL_FAIL.
Existing manual full suites consume the new registrations. Compilation and
execution of these local controls remain pending; no workflow trigger changed.

## Targeted Windows heap evidence

The manual Windows workflow accepts `heap_diagnostics=true`. After ordinary
CTest, its MSVC lane can reproduce three affected test images under installed
x64 CDB/GFlags with per-image PageHeap and bounded debugger processes. No SDK
or debugger download is performed; missing tools fail this optional diagnostic
step explicitly. The ordinary CTest result remains authoritative.

The CLANG64 startup diagnostic also retains the router image and its DLL
closure. Its closed CDB command list keeps plain `k` return addresses and
records `@$ra` at MessageBoxA/W entry: `kc` discards the raw addresses needed
to resolve application callers when MinGW symbols are unavailable. Resolve
code PCs against that exact image; a pre-prolog stack can be incomplete.
Arguments, dialog text, locals, memory dumps and child tracing remain outside
the diagnostic boundary. Executed c25 diagnostic 43055686363 resolved the
CLANG64 modal caller to the credential parser through main; see RT-083 in
[the runtime inventory](ci/RUNTIME-ERRORS.md). That evidence does not validate
local entry/parser corrections or explain the separate MSVC worker failure.

MSVC Release now retains EXE/PDB artifacts through CMP0141/ProgramDatabase
(CMake 3.25+ in this CI lane) and optimized `/DEBUG:FULL /OPT:REF /OPT:ICF`
linking. The project floor remains CMake 3.24. The debugger command allowlist
prints exception events and code locations only, with no memory dumps,
argument or local-variable commands. The maintenance regression rejects such
commands. PageHeap is disabled in `finally`; evidence remains pending until a
published revision actually runs this option.

Procedures follow [Microsoft's PageHeap documentation](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/gflags-and-pageheap),
[CDB command-line reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/cdb-command-line-options)
and [CMake's symbol-format reference](https://cmake.org/cmake/help/latest/variable/CMAKE_MSVC_DEBUG_INFORMATION_FORMAT.html).

### Exact sanitizer reproduction artifacts

The manual sanitizer lane retains the EdDSA, tunnel stop/targets, ratchet and
RunnableService/I2CP lifecycle executables with its logs. A manifest records
the tested Git revision and SHA-256 of each available image; an explicit list
identifies images not produced by a failed build. Use those exact images for
raw-PC symbolization, never a locally rebuilt replacement. No memory dump or
credential-bearing runtime snapshot is collected. This artifact extension is
prepared statically and awaits a published manual run.

The agent-maintenance gate now uses the system Perl interpreter, the shared
Test::More validator contract and `--scope worktree`; it has no PR range
inputs. There is no setup-python action. The manual Validation skills lane
runs the same contract plus the compile-free workflow, source-policy,
portability, log-privacy and catalog-fixture checks; CMake also registers
`perl-agent-knowledge-contract` when Perl is available. Syntax and optional
Critic inventories include the validator's modules. A clean checkout scan
alone does not exercise changed-file gating; the black-box fixtures do that.
The Perl migration evidence is recorded per published revision in the
manual run ledgers; static contract success alone does not establish
runtime behavior on a new candidate.

## Published 6d0127b7 follow-up

The latest-ten matrix has nine successful workflows and an MSVC worker
runtime failure; full job/run mapping and capability skips are retained in
[the test inventory](ci/TEST-FAILURES.md#published-6d0127b7-audit). Current
local corrections have no remote validation: worker handle transfer, GOST
verification/recovery, bounded append/alignment and compact Android vectors.
The vector producer's default read-only check now runs in Android manual CI
and the portable CTest `android-vector-geometry` entry; `--write` is an
explicit maintenance command, never a CI step. Existing manual native and
sanitizer selections include the new bounds fixture. ABI, provider fault
injection and broader lifetime/deadline gaps remain tracked separately.

## Published fdfb1162 and contained startup evidence

The [exact matrix](ci/TEST-FAILURES.md#published-fdfb1162-audit) has five passing
workflows and five failures after successful native compilation. TF-104 and
TF-105 are expected-inventory/fixture contracts; MSVC initialization remains
RT-087. Android VectorPath removal is confirmed by retained Lint XML, while
ABI/device gaps remain.

The Windows workflow prepares a failure-only contained initializer probe.
Only its fixed, nonsecret test entry may use CDB child tracing; normal worker
tests remain parent-only. Every exception command file is allowlisted. The
probe retains SHA/revision, code-location logs and nonsecret counters with a
60-second debugger deadline inside a two-minute diagnostic step. Its success
cannot override CTest or establish IPC/restart coverage. This local workflow
has not run. CMake is unavailable locally; no configure/build/test or tool
installation was attempted. Source-only Perl checks do not substitute for
those pending CMake contracts or native CI.


The prepared Validation skills-static lane runs the timer cancellation source
checker and its mutation contract independently of native builds. CE-088 at
5fafdcf1 showed that including a guard only from native CTest hides it behind
the very compiler error it should prevent. The checker is lexical: concrete
same-stem declarations supplement timer/deadline names, without AST or alias
resolution claims. This local workflow change has not executed remotely.


At published 35da66ad the independent timer guard and its mutations execute,
but successful script-mode jobs disclose CMP0007 from the project's probe
helper. The prepared policy-free child treats developer warnings as errors
without changing dependency/header diagnostics. Source tests that pass still
require full log review; their native focused counts do not imply execution
of the separate Java differential harness without its --binary operand.

### Native package evidence

The standard and static Debian jobs upload SHA256SUMS alongside the
staged packages and a build-provenance.txt record with the source revision
and run identity. Check the run result and revision before using these
artifacts, then run sha256sum -c SHA256SUMS in the extracted directory.
A failure-time upload can contain intermediate packages. The static job
records the resolved Alpine and Debian image identities and uses those
identities for its container commands. Package-index snapshots and
independent release attestations remain pending.

Select pinned_static_images on a manual packaging dispatch to use the
reviewed Alpine and Debian digests from successful run 44946764807.
Default dispatch still tests the moving tags. Rotate the pinned digests
after reviewing and validating a refreshed build.

### Distribution compiler compatibility

The Linux workflow accepts linux_floor_toolchains on manual dispatch.
The two jobs run on `ubuntu-latest` using an Ubuntu 24.04 container and
exercise GCC 13 and Clang 17 with the system OpenSSL 3.0 series. Clang uses the installed GCC 13 standard library,
so the compiler and standard library choices are explicit. Both jobs
record installed package versions, build logs and CTest JUnit. Ubuntu
security updates remain enabled. The exact OpenSSL 3.0.2 floor, native
MSVC minimum, additional standard libraries and an immutable dependency
snapshot remain separate.

### Strict Windows and OpenBSD builds

Select `warnings_as_errors` in either manual workflow to enable the same
first-party CMake warning target used by the Linux OpenSSL workflows.
This adds `/WX` in the MSVC lane and `-Werror` in the Clang lanes. Release
and dependency options remain those of their existing jobs.

### Source contracts and documentation tool failures

Review static-contract failures by their first assertion, even when
they appear inside sanitizer or packaging jobs. The
[2d04e42e matrix](ci/TEST-FAILURES.md#2d04e42e-manual-batch) records
which jobs reached that assertion and which actually reported runtime
test failures. Windows Help tool output is retained separately from
the native compiler diagnostics.

The Linux OpenSSL 3.x and 4.x matrices and the OpenBSD build run the Android
configuration check and Perl maintenance fixtures immediately after checkout.
Failures at this step concern the source tree on the Ubuntu host. No compiler
or VM result is available yet. Both contracts still run under CTest.

### December 24 final validation on 79cf34a95

The default manual matrix on `79cf34a95` passed on 2026-12-24: Linux
`51612661346`, Linux OpenSSL 3.x `51612666995`, Linux OpenSSL 4.x
`51612672699`, OpenBSD `51612678445`, Windows `51612683882`, Android
`51612689906`, Validation `51612695801`, TSan `51612701332`, Packaging
`51612650351`, Debian derivatives `51612707008`, Arch/Artix `51612639313`
(all ten rows), Fedora RPM/Mock/SELinux compile `51612645099`, Homebrew
`51614061005` (x86_64/arm64; the earlier arm64 transient SIGILL run
`51612713299` passed on rerun), AppArmor/reproducibility `51612724948`,
Packaging metadata `51612719187`, Security `51612745096`, Agent Knowledge
`51612656071` and CodeQL `51612638714`. The passed default matrix did not
enable the manual `warnings_as_errors` input and still emitted first-party
warnings `CW-DEC24-01` through `CW-DEC24-05`; see
[COMPILATION-WARNINGS.md](ci/COMPILATION-WARNINGS.md). Opt-in
VM/bootc/UI/signing, clean-chroot, piuparts, Ubuntu upgrade, Perl-quality
and enforcing-security lanes either were not selected or remain pending;
see [BUILD-REGRESSIONS.md](build-regressions/BUILD-REGRESSIONS.md) for the exact scope.

Packaging/service follow-up: `d58a7106c` Packaging run `51632966667`
failed Service contracts job `159596589372` on the pinned status token in
`docs/packaging/INIT-SYSTEMS.md`; `baefe79ca` restored it and Packaging
`51635681118` passed. The later commits `75e774327`, `491cd7b95` and
`a5361a4e0` are not purely documentation-only relative to `79cf34a95`:
they change `.agent-knowledge-validator.toml`, `.agents/skills/**`
and `tests/check-agent-skills.cmake` (19-skill inventory/coordination
contracts), AGENTS/tracking and `docs/testing.md`. No manual matrix is
recorded on `a5361a4e0`; only push-triggered CodeQL default-setup run
`51639288238` completed successfully there. Do not attribute the
`79cf34a95` matrix to `a5361a4e0` or to the uncommitted B1-B17 worktree.

## Manual CI triage continuation (2026-12-24, static)

Manual runs on `76cd4c1e9`, `1b1484553` and `3968f3cd1` exposed decoded
vector staging, Java RSA identity signing, loopback blocklist/readiness,
moved-from async completion and reduced-build fixture issues. Corrections
through `0ab2d8347` are recorded in `.agents/audits/ci/COMPILATION-ERRORS.md`,
`.agents/audits/ci/TEST-FAILURES.md` and `PROGRESS.md`; final manual matrix
validation is pending for the current revision. Historical `v4.1.0` and
`79cf34a95` evidence remains unchanged.

## December 31, 2026 current-series CI triage (failure evidence only)

At that historical snapshot, HEAD was
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits, equal to
`origin/main`); the worktree was a dirty unpublished descendant whose final
reconciliation snapshot had 212 paths (211 tracked modifications plus one
untracked Android test; concurrent docs/skills/tracking writers may still
have been finishing when counted, so recheck `git status`). The latest
published release was then v4.2.0 and no `v4.3.0` tag existed. Run
`52887020976` on `ccf8b97d2` is not a green campaign:
supervisor and install-component jobs succeeded, but OpenSSL 3.x/4.x Java
interop failed only `snark-interop-static` on the old Snark helper
variable-name dereference (fixed in the dirty worktree, REG-0489) and the
reduced build failed `test-i2pcontrol-credential.cpp:128` on the const
`X509_NAME` compile error (fixed in the dirty worktree, REG-0491). Earlier
run `52883791508` failed compile errors addressed by `ccf8b97d2` and the
Snark parsing commit `5009f5ac6`. No new workflow was dispatched; all dirty
fixes remain pending authorized exact-SHA CI (REG-0489–REG-0513,
VALIDATION-4515–VALIDATION-4535).

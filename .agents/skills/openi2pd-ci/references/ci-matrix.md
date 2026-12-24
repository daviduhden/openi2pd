<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd CI job and triage matrix.
-->
# CI job and triage matrix

Use with `SKILL.md`. All jobs are manual; no result here validates a revision.

## Workflows

| Workflow | Jobs | Main coverage |
|---|---|---|
| `build-linux-openssl3.yml` | Linux Clang/GCC | latest Homebrew `openssl@3` bottle, full graph/CTest + labels; branch/version verified before build |
| `build-linux-openssl4.yml` | Linux Clang/GCC | latest Homebrew `openssl@4` bottle, full graph/CTest + labels; branch/version verified before build |
| `build-linux.yml` | system-openssl-floor (opt-in), no-torrents, install-components, interop | distribution floor + unprivileged worker cases; reduced `WITH_TORRENTS=OFF` build/CTest; component staging/consumer; pinned Java reference |
| `build-android.yml` | android, android-ui (opt-in), android-sign (opt-in) | Java 25/JNI/APK, unit/Lint, Javadoc; API 29 emulator UI/accessibility; isolated signing |
| `validation.yml` | source-docs, skills-static, perl-quality (opt-in), sanitizers, fuzz-smoke | Doxygen; compile-free skills/workflow/service/packaging/legal/upstream checks; optional Perl::Critic; ASan+UBSan, UBSan-only and TSan; fifteen libFuzzer targets + bounded smoke |
| `crypto-tsan.yml` | crypto-tsan | shared tsan-openssl composite builds pinned crypto/providers with Clang TSan; focused registry test, linked paths and images retained; full sanitizer TSan row reuses the composite |
| `build-openbsd.yml` | OpenBSD | LibreSSL build, full CTest, platform tests |
| `build-windows.yml` | windows-manual, build (MSYS2/Clang64), build-msvc | compiled CHM; full Windows graph/CTest; TUI/API/install |
| `packaging.yml` | service-contracts, service-install-matrix, static-musl, container-image, Debian | static contracts including SELinux policy and maintenance shell checks; Service staging; static Debian package; container image; Debian lintian/autopkgtest, conffile reinstall, remove/purge; no Devuan/Ubuntu/Arch/Artix or AppArmor-enforcing VM lane yet |
| `rpm-distribution.yml` | rpm-build, selinux-policy, mock-build, fedora-vm-validation, fedora-atomic-vm | Fedora 44/45/Rawhide SRPM/RPM/rpmlint, SELinux policy compile, Mock, Fedora Cloud VM and bootc/rpm-ostree VM; historical `51415543068` failed on `pkgconfig(systemd)`, `portcon`, missing KVM; static corrections pending fresh CI; pre-release commit archive, manual-only |
| `homebrew-formula.yml` | formula-linux | Linux x86_64/arm64 style/audit/source install/test/linkage/service metadata and optional evidence bottles; historical `51415543679` failed seven style offenses fixed statically; never publishes |
| `packaging-metadata.yml` | metadata | package version/spec/source checksum/formula/OpenBSD/Arch/Artix PKGBUILD/.SRCINFO/man/`i2pdctl` check or workspace patch artifact; historical `51415543404` succeeded; never commits or pushes |
| `release-preparation.yml` | source, recovery | manual pre-publication archive/evidence and loopback recovery soak |
| `agent-maintenance.yml` | instruction-sync | compile-free validator, skills, workflow and portability contracts |
| `security.yml` | dependency-review (manual range), sbom | explicit `base_ref`/`head_ref` dependency review; high-severity threshold; no license policy; asynchronous SPDX SBOM export with SHA-256 and artifact retention; no automatic pull-request trigger |

Entry workflows use `workflow_dispatch`; dedicated `reusable-*.yml` workflows
may use `workflow_call` only when called by a manual workflow, and
`secrets: inherit` is forbidden. The compile-free agent-maintenance gate is a
manual workflow. Actions are
SHA-pinned and checkout credentials are not persisted. `.github/dependabot.yml`
controls version updates for `github-actions`, `gradle`, `docker`, and `vcpkg`;
alerts and security updates are separate repository settings. Dependabot
version-update PRs have no automatic CI and require manual workflow dispatch
on the published revision. CodeQL default setup is remote-managed with
`actions`, `c-cpp`, `go` and `java-kotlin`; do not add an advanced CodeQL
workflow while it is configured. Actions SHA pinning is required and a
minimal main ruleset blocks deletion and non-fast-forward updates. Security
reporting uses `.github/SECURITY.md` and GitHub Private Vulnerability
Reporting; maintainer procedures and administrator decisions are in
[`../docs/security/github-security.md`](../../../../docs/security/github-security.md)
and [`../docs/security/vulnerability-management.md`](../../../../docs/security/vulnerability-management.md).

The interop job verifies the current Java 2.14.1 reference separately from
historical 2.13.0 fixture provenance. Use `I2P_JAVA_REFERENCE` for the current
target checker and `I2P_JAVA_FIXTURE_REFERENCE` for the existing corpus
checker. The corresponding CMake options are `I2PD_INTEROP_REFERENCE` and
`I2PD_INTEROP_FIXTURE_REFERENCE`. A reference pin check is not a source audit
or a dynamic compatibility result.

## CTest labels

`unit`, `i2p`, `security`, `memory`, `ipc`, `tui`, `torrent`, `tools`,
`docs`, `perl`, `interop`, `platform`, `android`, `fuzz`, `ci`, `static`,
`smoke`, `packaging`, `install`, `services`, `reference`, `cli`,
`integration`, `binary`, `workflow`; `critic` is optional.

The Linux label gate enumerates `i2p security memory ipc tui torrent tools perl
docs interop platform android ci static packaging services unit install smoke
cli integration`.
`fuzz`, `reference` and `critic` remain outside the normal-build gate. Add a
new gate-relevant label to that explicit loop; `agent-skills-static` is part of
the `ci;static` gate. `selinux-policy-static` (label
`ci;packaging;security;static`) reads policy sources, worker transitions,
service unit, RPM integration and README; it does not compile or load policy.

## Packaging validation boundaries

- `Fedora RPM and Atomic validation` container jobs verify rpmbuild/SRPM/
  debuginfo-debugsource/rpmlint/Mock/payload contracts only. SELinux
  enforcing, systemd service start/stop, upgrade preservation and
  rpm-ostree/bootc immutable-host behavior require the real VM jobs; a plain
  container is not evidence for those. The validation source archive is a
  deterministic `git archive` of the checked-out commit, while the tracked
  `contrib/rpm/source.sha256` continues to pin the published release asset.
- `Homebrew formula validation` is Linux-only because upstream CMake rejects
  macOS; no macOS bottles or support are claimed. `brew services` is a user
  service and does not replace the packaged systemd unit, sysusers/tmpfiles
  or SELinux policy.
- `Packaging metadata validation and update` never writes Git history; it
  validates or prepares a workspace patch for release publication, including
  Arch/Artix `PKGBUILD`/`.SRCINFO` metadata.
- The multi-distribution packaging docs and `check-doc-nav.pl`/
  `check-doc-links.pl` are compile-free contracts; no manual lane currently
  validates Devuan SysV/Excalibur, Ubuntu universe/`.ddeb`, Arch/Artix
  `makepkg`/namcap/clean-chroot/pacman, dinit service startup or
  AppArmor-enforcing behavior. Do not mark them validated based on a recipe
  or static check.
- Historical packaging runs `51415543068` (Fedora `pkgconfig(systemd)`,
  SELinux `portcon`, missing KVM), `51415543679` (seven Homebrew style
  offenses), `51415564251` (service-contract SELinux checker CMake regex and
  Agent Skills perl-portcritic inventory) and `51415543404` (metadata
  success) are recorded in `docs/ci.md` and `docs/BUILD-REGRESSIONS.md`; they
  predate the static corrections and do not validate the current tree.

Platform-only tests register only on their host:
`test-privsep-openbsd-*`, `test-torrent-storage-openbsd`,
`test-privsep-linux-*`, `test-privsep-windows-ipc`, `test-tui-win32-pipe`.

## Before dispatch

The Linux OpenSSL branch action also explicitly selects `test-i2ptunnel-http`,
`test-addressbook-case` and `test-torrents-security` for the 2026-10-21
client/persistence continuation. These remain in the full CTest and sanitizer
suites; `fuzz-http-parser` also feeds the production HTTP tunnel transformer
and compares whole-buffer versus fragmented delivery. Registration does not
mean these checks have run.

- Workflow is present on the published revision.
- The tree is committed/pushed only if the coordinator explicitly authorized
  it; local changes are not remotely tested.
- Required tools/dependencies are pinned and available.
- Trigger is still manual; no `continue-on-error`; no suppressed failure.
- Artifacts are staged inside the workspace and uploaded with short retention.
- A manual dispatch targets the published revision; never attribute it to the
  local uncommitted worktree.
- Expected test labels/jobs are documented.

## Triage sequence

1. Record workflow, job, revision, run id and command.
2. Find the first failing step, not the last cascade.
3. Classify: toolchain/config, compile, link, test assertion, timeout,
   dependency download, environment, or packaging/device setup.
4. Compare with the current tree; do not attribute an old-revision failure to
   local changes.
5. Fix the cause in the owning subsystem; add a regression or static check.
6. Re-run only after explicit authorization.
7. Record result and evidence; update status only when the relevant job passes.

## Prohibited

- Local compile/CTest/sanitizer/fuzz/Gradle execution.
- Dispatched workflows without explicit authorization.
- Hidden downloads, mutable action tags, persisted checkout credentials,
  cleartext secrets or full log dumps in tracked files.
- Claiming “CI green” from a subset of jobs or an older revision.

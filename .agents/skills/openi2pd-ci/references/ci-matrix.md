<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd CI job and triage matrix.
-->
# CI job and triage matrix

Use with `SKILL.md`. All jobs are manual; no result here validates a revision.
Current operational state: OpenI2Pd 4.3.1 is latest published from tag
`v4.3.1` object `8233b9c7` on validated commit `ee73c813d375ebc586ac343dd6498cc00b90d658`;
all 18 required manual workflows plus automatic CodeQL `53280121217` passed,
104 public assets were verified, and post-publication metadata write
`53299564819` was applied in `a60879e25` (post-publication recipe/formula/tap
validation passed under `VALIDATION-4542` on `942358557` and tap `4337827`).
The previous 4.3.0 release remains
immutable on `089cd1795`; preserve historical evidence below. Current
human-readable release text uses
`OpenI2Pd`, while workflow/artifact/tag/technical identifiers keep existing
spelling and history retains original spelling.

## Workflows

| Workflow | Jobs | Main coverage |
|---|---|---|
| `build-linux-openssl3.yml` | Linux Clang/GCC | latest Homebrew `openssl@3` bottle, full graph/CTest + labels; branch/version verified before build |
| `build-linux-openssl4.yml` | Linux Clang/GCC | latest Homebrew `openssl@4` bottle, full graph/CTest + labels; branch/version verified before build |
| `build-linux.yml` | system-openssl-floor (opt-in), no-torrents, install-components, interop, mixed-interop (opt-in), tunnel-proxy-interop (opt-in) | distribution floor + unprivileged worker cases; reduced `WITH_TORRENTS=OFF` build/CTest; component staging/consumer; pinned Java reference/vectors; isolated loopback Java/native I2CP and I2PTunnel/proxy matrices |
| `build-android.yml` | android, android-ui (opt-in), android-sign (opt-in) | Java 25/JNI/APK, unit/Lint, Javadoc; API 29 emulator UI/accessibility; isolated signing |
| `validation.yml` | source-docs, skills-static, perl-quality (opt-in), sanitizers, fuzz-smoke | Doxygen, compile-free skills/workflow/service/packaging/legal/upstream checks, optional Perl::Critic, ASan, UBSan, combined ASan/UBSan, standalone LSan, TSan and fifteen bounded fuzz targets |
| `crypto-tsan.yml` | crypto-tsan | shared tsan-openssl composite builds pinned crypto/providers with Clang TSan; focused registry test, linked paths and images retained; full sanitizer TSan row reuses the composite |
| `build-openbsd.yml` | OpenBSD | LibreSSL build, full CTest, platform tests |
| `build-windows.yml` | windows-manual, build (MSYS2/Clang64), build-msvc | compiled CHM; full Windows graph/CTest; TUI/API/install |
| `packaging.yml` | service-contracts, service-install-matrix, static-musl, container-image, Debian | static contracts including SELinux policy, packaging inventory, metadata, doc-link/nav, workflow/shell checks and maintenance shell checks; Service staging including dinit; static Debian package; container image; Debian lintian/autopkgtest, conffile reinstall, remove/purge; TUI AppArmor exact-path manifest check; no enforcing VM lane |
| `debian-derivatives.yml` | debian-derivatives, debian-upgrade-lifecycle, ubuntu-upgrade-lifecycle (opt-in), piuparts (opt-in) | Debian stable/testing/unstable, Devuan stable/testing/unstable (autopkgtest requested), Ubuntu 24.04/26.04/26.10; universe assertion, optional systemd unit validation, smoke after reinstall/upgrade, lintian/install/remove/purge, AppArmor parse, `actions: read` for artifact download; run `51612707008` on `79cf34a95` passed the default matrix and Debian stable upgrade lifecycle, with Ubuntu upgrade/piuparts opted out; manual-only |
| `arch-artix.yml` | arch-artix, arch-clean-chroot | Arch/Artix stable and `openi2pd-git` recipes; makepkg/namcap, generated vs checked-in `.SRCINFO`, dotted pkgrel upgrade, pacman lifecycle, no `/var` payload, Artix no systemd/libsystemd; official container `NoExtract` docs/man/info paths checked via pacman ownership and shell init scripts via portable `sh -n` detection; base build/tests plus dotted-pkgrel upgrade rebuild (`--nocheck`, `BUILD_TESTING=OFF`) under LTO contention use a 4.5-hour container/5-hour job budget; run `51612639313` on `79cf34a95` passed all ten rows with clean-chroot opted out; manual-only |
| `rpm-distribution.yml` | vm-capability, rpm-build, selinux-policy, mock-build, fedora-vm-validation, fedora-atomic-vm | Fedora 44/45/Rawhide SRPM/RPM/rpmlint, SELinux policy compile, Mock (larger timeout, container log capture, explicit no-RPMs failure), Fedora Cloud VM and bootc/rpm-ostree VM; `pinned_images` pins Fedora+bootc digests, explicit `atomic_tcg`; historical `51415543068` failed on `pkgconfig(systemd)`, `portcon`, Mock timeout/exit 137, Atomic missing KVM; `%check` temporary OpenSSL config enables SHA-1 signing for legacy DSA fixtures under Fedora crypto policy; RPM and Mock container timeouts allow concurrent LTO builds; rpmlint runtime-log filter passed via `--rpmlintrc` while technical spellings are absent from descriptions for cross-version compatibility; pre-release commit archive reuses helper; stable v4.1.0 archive fails clearly on missing SELinux files; run `51612645099` on `79cf34a95` passed Fedora 44/45/Rawhide RPM/Mock/SELinux compile with opt-in VM jobs skipped; manual-only |
| `homebrew-formula.yml` | formula-linux | Linux x86_64/arm64 tap-copy `--tap-formula` metadata check, canonical i2pd path enforcement, style/audit/source install/test/linkage/service metadata and optional evidence bottles; run `51614061005` on `79cf34a95` passed both architectures after a transient arm64 `i2pd --version` SIGILL rerun; never publishes |
| `packaging-metadata.yml` | metadata | package version/spec/source checksum/formula/OpenBSD/Arch/Artix PKGBUILD/.SRCINFO (including versioned depends/provides)/man/i2pdctl check or workspace patch artifact via intent-to-add; Debian/Android preconditions and date round-trip; historical `51415543404` succeeded; never commits or pushes |
| `apparmor-reproducibility.yml` | apparmor, debian-reproducibility | memory-only `apparmor_parser -Q -T` + anchored/brace/comment-stripped static contracts; two-build Debian SHA-256/diffoscope comparison failing on tool failure/timeout; runner-owned outputs; evidence only; run `51612724948` on `79cf34a95` passed both jobs; manual-only |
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
on the published revision. GitHub-managed CodeQL default setup is enabled
(restored 2027-01-02 with explicit user authorization) for `actions`,
`c-cpp`, `go`, `java-kotlin` and `ruby` with the default query suite; automatic
push/schedule CodeQL runs are expected repository security scanning and must
be recorded and reviewed separately from manual validation evidence. Do not
add an advanced CodeQL workflow without updating policy/checkers. Before any
authorized push, verify `gh api
repos/<owner>/<repo>/code-scanning/default-setup` read-only; never disable
remote scanning to unblock a push. Actions SHA pinning is required and a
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
  deterministic archive prepared by `prepare-source-archive.sh` from the
  checked-out commit, while the tracked `contrib/rpm/source.sha256` continues
  to pin the published release asset. The published v4.1.0 asset predates
  the SELinux packaging files and fails the spec `%prep` guard clearly.
- `Homebrew formula validation` is Linux-only because upstream CMake rejects
  macOS; no macOS bottles or support are claimed. `brew services` is a user
  service and does not replace the packaged systemd unit, sysusers/tmpfiles
  or SELinux policy. The metadata check validates the tap copy and canonical
  `etc/i2pd`/`share/i2pd`/`var/lib/i2pd` paths only.
- `Packaging metadata validation and update` never writes Git history; it
  validates or prepares a workspace patch for release publication, including
  Arch/Artix `PKGBUILD`/`.SRCINFO` versioned metadata and newly created files
  through `git add -N`. Explicit Debian/Android version preconditions and
  date round-trip fail clearly because those unmanaged surfaces are not
  rewritten.
- The multi-distribution packaging docs and `check-doc-nav.pl`/
  `check-doc-links.pl` are compile-free contracts; no manual lane has passed
  for Devuan SysV/Excalibur, Ubuntu `.ddeb`/upgrade lifecycle, Arch/Artix
  `makepkg`/namcap/clean-chroot/pacman, dinit service startup or
  AppArmor-enforcing behavior on the current revision. Do not mark them
  validated based on a recipe, workflow definition or static check.
- Historical packaging runs `51415543068` (Fedora `pkgconfig(systemd)`,
  SELinux `portcon`, Mock timeout/exit 137, Atomic missing KVM),
  `51415543679` (seven Homebrew style offenses), `51415564251` (service-contract
  SELinux checker CMake regex), `51415562961` (Agent Skills Perl inventory)
  and `51415543404` (metadata success) are recorded in `.agents/audits/ci.md` and
  `.agents/audits/build-regressions/BUILD-REGRESSIONS.md`; they predate the static corrections and do not
  validate the current tree.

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
- The tree is committed/pushed only if the coordinator is explicitly
  authorized for that specific operation in the active prompt; authorization
  does not carry over. Local changes are not remotely tested.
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
6. Re-run only after explicit authorization in the active prompt for that
   rerun.
7. Record result and evidence; update status only when the relevant job passes.

## Prohibited

- Local compile/CTest/sanitizer/fuzz/Gradle execution, project scripts,
  validators, generators or compiler `-fsyntax-only`; prepare checks for
  manual CI and inspect sources read-only.
- Dispatched workflows, reruns, cancellations, publications or remote mutations
  without explicit authorization for that operation in the active prompt.
- Hidden downloads, mutable action tags, persisted checkout credentials,
  cleartext secrets or full log dumps in tracked files.
- Claiming “CI green” from a subset of jobs, cancelled runs or an older
  revision.

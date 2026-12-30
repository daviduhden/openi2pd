<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: manual validation matrix.
-->

# Manual validation matrix

For changes after the release, use the [individual cases](PENDING-VALIDATIONS.md),
including the December 30 static corrections REG-0439 through REG-0452 in
[BUILD-REGRESSIONS](../BUILD-REGRESSIONS.md) and their cases VALIDATION-0439
through VALIDATION-0452 (earlier passes were uncommitted on top of
`13b3a4b64`; the current release-candidate work is committed locally on
top of `d309dd6ef8da1d821c13eb0cacbd357e8b04bb48` and not pushed, and no
`v4.3.0` tag or release exists). Push and campaign dispatch remain blocked
by managed CodeQL default setup and the unprotected `validation-supervisor`
environment.
The Linux system compiler lane must link both the adapter and the test
binary as PIE. Inspect the argument, configuration and directory lease
cases individually. A successful link cannot establish host behavior.

Review [approval requirements](SUPERVISOR-APPROVAL.md), [pending cases](PENDING-VALIDATIONS.md)
and [historical scope](REGRESSION-HISTORY.md) before selecting any jobs.

See [CI](../ci.md) for workflow selection and how to interpret results.
The historical [4.2.0 release record](../releases/4.2.0.md#release-evidence)
links each result to a run on `083c2f235`. The
[4.3.0 candidate record](../releases/4.3.0.md#release-evidence) is pending
and claims no run, digest or artifact. A successful workflow covers
only the jobs and cases that ran on that commit. Check optional skips
before applying a result to another configuration.

## Build and test lanes

The separate `build-unix-ports.yml` workflow is for the
[experimental source builds](../development/README.md#experimental-unix-ports).
It targets FreeBSD 14.5 and 15.2 on amd64, NetBSD 11.0 on amd64 and
macOS on Apple Silicon and Intel. Each lane needs a fresh result for
the selected revision. Record the guest or host identity and the last
phase reached. A dependency or runner failure leaves later stages
untested. Compare each required test name with the summary. Missing,
duplicate, failed or skipped cases cannot establish a passing lane.
Keep the raw JUnit data, home directories and generated identities
out of published artifacts. A successful build would still leave
service installation, upgrade and release qualification open.
The unprivileged control socket test cannot cover a privileged
different-UID operation. On Darwin the protocol test checks refusal of
the unavailable sequenced packet transport. It cannot demonstrate a
working worker session there.

After 4.2.0, the Linux `linux_floor_toolchains` option also links
`tests/cgo/main.go` with SWIG and the just-built core. Build the package
from the root module with the module proxy disabled. The link requires
`C_RunPeerTest` without executing it. The temporary probe omits Go VCS
stamping. Each compiler artifact includes `floor-source.sha` for comparison
with the dispatch revision. For external Linux builds, set
`CGO_LDFLAGS` to include the archive directory with `-L`.
The historical results below predate this check.

The optional Unix applications have separate checks in the development
tree. Compare the candidate SHA, installed provider and exact case list
before interpreting the reports.

| Workflow and selection | Expected evidence |
|---|---|
| `build-linux.yml`, system OpenSSL floor | Worker results and `floor-openpgp.xml` with both unprivileged provider cases. Keep the distribution package revision with the report. |
| `debian-derivatives.yml`, `debian-stable-clients` and `debian-stable-otr` | `mail.txt` with the MIME and workspace results for a build without OpenPGP. |
| `debian-derivatives.yml`, `debian-stable-openpgp` and `debian-testing-openpgp` | `openpgp.txt` with those two cases plus `test-mail-pgp-worker` and `test-mail-openpgp`. Check GPGME 1.x and 2.x respectively and the installed dependency floor. |

Use the [Debian profiles](../packaging/DEBIAN.md#optional-build-profiles)
to reproduce the package selection. A skipped case leaves the associated
behavior untested. Keep the temporary key homes and messages out of
artifacts.

### Native Linux evidence after 4.2.0

`validation.yml` schedules [five independent sanitizer configurations](../testing.md)
on manual dispatch. The sanitizer and OpenSSL jobs repeat eight mandatory
cases with supplementary groups and capabilities cleared. The reduced
Linux build repeats seven. Only DHT persistence depends on the BitTorrent
client. A missing, duplicated, failed or skipped case fails the job.
The reduced and branch builds use the same test selection as the
sanitizer jobs, subject to that one difference. TSan keeps its instrumented
provider in both passes.

The distribution toolchain job inspects the Linux router, terminal and
optional client images. The install job inspects the installed router,
terminal and `routerinfo`. The reduced job checks the router. Both
OpenSSL branch jobs check the router, terminal, mail client and
`routerinfo`. Retain the configuration, linked image
inspection and test results together when evaluating a revision.

### Historical release evidence

| Lane | Workflow | Scope | 4.2.0 workflow result |
|---|---|---|---|
| Linux full | `build-linux.yml` | GCC/Clang, reduced no-BitTorrent build, component install/consumer, optional system OpenSSL 3.0 | Passed |
| Linux OpenSSL 3.x | `build-linux-openssl3.yml` | GCC/Clang against OpenSSL 3.x bottle | Passed |
| Linux OpenSSL 4.x | `build-linux-openssl4.yml` | GCC/Clang against OpenSSL 4.x bottle | Passed |
| OpenBSD | `build-openbsd.yml` | Clang/libc++, LibreSSL, pledge/unveil | Passed |
| Windows | `build-windows.yml` | MSVC/MSYS2, Win32 IPC, manual Windows documentation | Passed |
| Android | `build-android.yml` | arm64/x86_64 build, JVM tests, Lint, opt-in API 29 UI | Passed |
| Validation | `validation.yml` | Source docs, repository checks, ASan/UBSan, TSan, fuzzing | Passed |
| Crypto TSan | `crypto-tsan.yml` | Instrumented OpenSSL TSan diagnostic | Passed |
| Packaging | `packaging.yml`, `debian-derivatives.yml`, `arch-artix.yml`, `rpm-distribution.yml`, `homebrew-formula.yml`, `apparmor-reproducibility.yml` | Package definitions, service contracts and static artifacts | Passed with optional skips. The tagged Homebrew formula used 4.1.0. |
| Metadata | `packaging-metadata.yml` | Synchronized version/checksum/recipe metadata | Passed |
| Release preparation | `release-preparation.yml` | Deterministic source archives, soak and staging | Passed |
| Security | `security.yml` | Dependency review, SBOM and policy contracts | Passed |
| Repository maintenance | `agent-maintenance.yml` | Compile-free validator and skill contracts | Passed |

Gentoo, Nix and Guix host installs and
Windows installer upgrades require separate host validation.

## Interoperability and platform-specific evidence

| Area | Lane / prerequisite | Status |
|---|---|---|
| Java 2.14.1 <-> openi2pd mixed router | `build-linux.yml` with `java_mixed_interop=true` | I2CP round trips passed with OpenSSL 3 and 4 |
| Java 2.14.1 <-> openi2pd I2PTunnel HTTP/SOCKS/client-tunnel matrix | `build-linux.yml` with `java_mixed_interop=true` (`tunnel-proxy-interop`) | 18 cases per provider passed, including 12 expected refusals |
| Production parser vectors | `interop-vectors` CTest target | Passed with OpenSSL 3 and 4 |
| Identity signing exchange | `tests/interop` Java/native fixtures | Passed with OpenSSL 3 and 4 |
| Android API 29 UI and SAF | `build-android.yml` `android_ui` input | Emulator job passed in run `52054829465`. Physical devices and third-party providers need separate evidence. |
| Android signing | Isolated `android-openi2pd-release` environment | Signed arm64-v8a APK in run `52060925355` |
| Enforcing AppArmor/SELinux | Privileged/VM manual lanes | Pending real enforcing evidence |
| Package install/upgrade/service | Manual distribution and VM lanes | See [package coverage](../packaging/COMPATIBILITY.md) for container and service limits. |

## Reading a result

Match the run to the commit and inspect the selected inputs, matrix entries
and job conclusions. For example, an Android run with `android_ui` off can
still produce an APK without exercising an emulator. An interop job that
checks a fixture alone cannot establish that two routers exchanged data.

For each release asset, record the producing run and job, target platform,
build inputs and digest. Compare the published file with that digest.
See the [release checklist](../releases/RELEASE-CHECKLIST.md) for the
remaining distribution checks.

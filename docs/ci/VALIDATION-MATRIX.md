<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: manual validation matrix.
-->

# Manual validation matrix

For changes after the release, use the [individual cases](PENDING-VALIDATIONS.md).
The Linux system compiler lane must link both the adapter and the test
binary as PIE. Inspect the argument, configuration and directory lease
cases individually. A successful link cannot establish host behavior.

Review [approval requirements](SUPERVISOR-APPROVAL.md), [pending cases](PENDING-VALIDATIONS.md)
and [historical scope](REGRESSION-HISTORY.md) before selecting any jobs.

See [CI](../ci.md) for workflow selection and how to interpret results.
The [4.2.0 release record](../releases/4.2.0.md#release-evidence)
links each result to a run on `083c2f235`. A successful workflow covers
only the jobs and cases that ran on that commit. Check optional skips
before applying a result to another configuration.

## Build and test lanes

After 4.2.0, the Linux `linux_floor_toolchains` option also links
`tests/cgo/main.go` with SWIG and the just-built core. Build the package
from the root module with the module proxy disabled. The link requires
`C_RunPeerTest` without executing it. The temporary probe omits Go VCS
stamping. Each compiler artifact includes `floor-source.sha` for comparison
with the dispatch revision. For external Linux builds, set
`CGO_LDFLAGS` to include the archive directory with `-L`.
The historical results below predate this check.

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

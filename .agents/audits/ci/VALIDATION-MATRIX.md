<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: manual validation matrix.
-->

# Manual validation matrix

## Published 4.3.1 matrix (2027-01-02)

All 18 required manual workflows passed on validated main commit
`ee73c813d375ebc586ac343dd6498cc00b90d658` (Linux `53285016033`, OpenSSL
3.x `53280244530`, OpenSSL 4.x `53280275787`, OpenBSD `53280301470`,
Windows `53280331152`, Android `53280355531`, Validation `53280448898`,
TSan `53280899831`, Release preparation `53281240509`, Security
`53281443987`, Agent Knowledge `53281577152`, Packaging `53281656244`,
metadata check `53283990205`, Debian derivatives `53281865452`, Arch/Artix
`53281992091`, Fedora `53281690959`, AppArmor/reproducibility
`53282228479` and Homebrew `53283040268`). Automatic CodeQL
`53280121217` passed for all five languages with zero open alerts. Signed
annotated tag `v4.3.1` (object
`8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) was published stable/latest with
104 verified assets; the source archive SHA-256 is
`3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd` and the
signed arm64 APK SHA-256 is
`7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`
(production certificate
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`).
Post-publication metadata write `53299564819` was applied in `a60879e25`
above `3d8f7e374` without moving either tag, and `942358557` fixed the
Homebrew `OpenI2Pd` version-banner assertion. Validation on `942358557`
passed packaging-metadata `53302581219`, Homebrew `53302644514`, Arch/Artix
`53321324171` and Fedora `53303921190`; tap commit `4337827` passed formula
`53302665808` (`VALIDATION-4542`). Optional Fedora
VM/Atomic, Arch clean-chroot, Ubuntu lifecycle and Debian piuparts jobs
were skipped; manual visual/PE/installer/device and optional-client checks
remain pending. See
[4.3.1 release evidence](../../../docs/releases/4.3.1.md#release-evidence)
and [VALIDATION-4538](../../tracking/PENDING-VALIDATIONS.md#published-431-exact-sha-evidence-2027-01-02).

## Historical published 4.3.0 matrix (2027-01-01)

All 18 required manual workflows passed on final commit
`089cd1795af0a3ed90bff25fcda3a1b0bda32d08`, and `v4.3.0` was published as
stable/latest with 104 verified assets. See
[release evidence](../../../docs/releases/4.3.0.md#release-evidence) and
[VALIDATION-4536](../../tracking/PENDING-VALIDATIONS.md#published-430-exact-sha-evidence-2027-01-01).
The paragraphs and historical rows below describe the predecessor
`ccf8b97d2`/4.2.0 snapshots and remain historical context, not current
release status.

For changes after the release, use the [individual cases](PENDING-VALIDATIONS.md).
They cover the static corrections REG-0439 through REG-0513 in
[BUILD-REGRESSIONS](../build-regressions/BUILD-REGRESSIONS.md): REG-0439 through REG-0452 map
to VALIDATION-0439 through VALIDATION-0452 (earlier passes were prepared on
historical baselines such as `13b3a4b64`, now committed through
`ccf8b97d2`), REG-0453 through REG-0464 map to
VALIDATION-4505 through VALIDATION-4507 (with VALIDATION-4504 covering
Windows optional apps and experimental boundaries), REG-0465 through
REG-0480 map to VALIDATION-4508, the mail/IRC modernization pass
REG-0481 through REG-0484 maps to VALIDATION-4509, netDb/LeaseSet/I2CP
parity corrections REG-0485 map to VALIDATION-4510, selectable IMAP/OpenPGP
packaging work maps to VALIDATION-4511, documentation/skills/comment
review maps to VALIDATION-4512, TUI/Android redesign corrections
REG-0486/REG-0487 map to VALIDATION-4513, branding/design-system/packaging
corrections REG-0488 map to VALIDATION-4514, the current dirty-front
corrections REG-0489 through REG-0506 map to VALIDATION-4515 through
VALIDATION-4528 (Snark helper/harness, SEC-4503 TLS credentials, SU3
DSA-SHA1, test compile fixes, clove/I2NP/RouterInfo/NetDb, AddressBook
signed properties, Android data-dir migration, HTTP proxy, Linux
namespace/cgroup, TUI commands/history, I2PControl parity, mail wipe/
zero-byte, Streaming/Datagram UTF-16 options and docs/skills sync), and
the final delta REG-0507 through REG-0513 maps to VALIDATION-4529 through
VALIDATION-4535 (I2PTunnel Java config parity, Windows desktop session
shutdown, static package Recommends, Android inverse-audit port/reseed/
data-dir fixes, RouterInfo diagnostic/NetDb final review, final
mail/Streaming/TUI/I2PControl/docs-skills sweep and final integration scan
fixes for HTTP interop negative expectations, I2PTunnel compression
fixtures and RouterInfo legacy NTCP2 IPv4 fallback).
Earlier rows VALIDATION-0424 through VALIDATION-0438 and VALIDATION-4501
also remain pending. The committed series through
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (HEAD == `origin/main`, 1850
commits) includes `de65aa36d`/`d968bb0f3`/`aa8c42e0c`/`7cc373267`/
`6a2e6d762` (UI/branding), `5009f5ac6`, `6de706c2a`, `d3a176029` and
`ccf8b97d2`; the current dirty snapshot is an unpublished descendant whose
final reconciliation snapshot has 212 paths (211 tracked
modifications plus one untracked Android test; concurrent writers may
still have been finishing when counted). At that December 31 snapshot the
latest published release was v4.2.0 and no `v4.3.0` tag or release existed;
the 2027-01-01 final campaign superseded that snapshot as described above.
Existing run `52887020976` on `ccf8b97d2` is failure evidence only:
supervisor/install components succeeded; OpenSSL 3/4 Java interop failed
only `snark-interop-static` on the old Snark helper dereference (fixed
uncommitted, REG-0489) and reduced build failed
`test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile (fixed
uncommitted, REG-0491). Earlier `52883791508` failed compile errors fixed
by `ccf8b97d2`/`5009f5ac6`. Do not claim green.
CodeQL default setup was disabled on 2026-12-31 with explicit user
authorization, so push scanning is inactive while workflows remain
manual-only; campaign dispatch remains blocked by the unprotected
`validation-supervisor` environment and missing exact-candidate campaign
variables.
The Linux system compiler lane must link both the adapter and the test
binary as PIE. Inspect the argument, configuration and directory lease
cases individually. A successful link cannot establish host behavior.

Review [approval requirements](SUPERVISOR-APPROVAL.md), [pending cases](PENDING-VALIDATIONS.md)
and [historical scope](REGRESSION-HISTORY.md) before selecting any jobs.

See [CI](../../../docs/ci.md) for workflow selection and how to interpret results.
The historical [4.2.0 release record](../../../docs/releases/4.2.0.md#release-evidence)
links each result to a run on `083c2f235`; those results do not validate the
current source. The [4.3.0 release record](../../../docs/releases/4.3.0.md#release-evidence)
now records the exact final runs, digests and residual limits. A successful workflow covers
only the jobs and cases that ran on that commit. Check optional skips
before applying a result to another configuration.

## Build and test lanes

The separate `build-unix-ports.yml` workflow is for the
[experimental source builds](../../../docs/development/README.md#experimental-unix-ports).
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

Use the [Debian profiles](../../../docs/packaging/DEBIAN.md#optional-build-profiles)
to reproduce the package selection. A skipped case leaves the associated
behavior untested. Keep the temporary key homes and messages out of
artifacts.

### Native Linux evidence after 4.2.0

`validation.yml` schedules [five independent sanitizer configurations](../../../docs/testing.md)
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

The rows below are historical 4.2.0 evidence on `083c2f235` unless marked
pending; the final 4.3.0 evidence is linked in the release record above.

| Area | Lane / prerequisite | Status |
|---|---|---|
| Java 2.14.1 <-> openi2pd mixed router | `build-linux.yml` with `java_mixed_interop=true` | 4.3.0 run `53074756065` on `089cd1795`: OpenSSL 3 and 4 mixed-router exchange jobs passed. |
| Java 2.14.1 <-> openi2pd I2PTunnel HTTP/SOCKS/client-tunnel matrix | `build-linux.yml` with `java_mixed_interop=true` (`tunnel-proxy-interop`) | 4.3.0 run `53074756065` on `089cd1795`: tightened native/Java probes passed with OpenSSL 3 and 4, including negative controls and Java `reply=2,4`/EOF behavior. |
| Production parser vectors | `interop-vectors` CTest target | Historical 4.2.0 pass used the checked-in 2.13.0-derived corpus on `083c2f235`; no 2.14.1 fixture re-derivation or current-source differential run exists. Pending formats are listed in [validation](../../../docs/interoperability/validation.md#current-target-and-fixture-statuses). |
| Identity signing exchange | `tests/interop` Java/native fixtures | Historical 4.2.0 pass with OpenSSL 3 and 4; current source pending. |
| Android API 29 UI and SAF | `build-android.yml` `android_ui` input | 4.3.0 emulator UI/accessibility job passed in run `53074670621`; physical devices and third-party providers remain pending. |
| Android signing | Isolated `android-openi2pd-release` environment | 4.3.0 signed arm64-v8a APK released in run `53074670621` after protected approval; certificate `7d601c2b...30332e`, APK SHA-256 `db1346de...303093`. |
| Enforcing AppArmor/SELinux | Privileged/VM manual lanes | Pending real enforcing evidence |
| Package install/upgrade/service | Manual distribution and VM lanes | See [package coverage](../../../docs/packaging/COMPATIBILITY.md) for container and service limits. |

Pending mixed-role and migration scenarios (transports/NTCP2/SSU2 role
swap, proxy and relay; floodfill/LeaseSet/tunnel renewal and go-away; SAM
FORWARD/ACCEPT/RAW and Datagram2/3; I2CP HostLookup/BlindingInfo; Android
device mixed-peer/SAF recovery; native/Java migration of keys,
configuration, metainfo and resume state) are explicit rows in
[parity validation](../feature-parity/validation.md#pending-mixed-role-and-migration-scenarios).
None has been executed and no pass is claimed.

## Reading a result

Match the run to the commit and inspect the selected inputs, matrix entries
and job conclusions. For example, an Android run with `android_ui` off can
still produce an APK without exercising an emulator. An interop job that
checks a fixture alone cannot establish that two routers exchanged data.

For each release asset, record the producing run and job, target platform,
build inputs and digest. Compare the published file with that digest.
See the [release checklist](../../../docs/releases/RELEASE-CHECKLIST.md) for the
remaining distribution checks.

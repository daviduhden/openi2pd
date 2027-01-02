# Compilation and lint warning inventory

## REL-400 Android dependency roots

[Android 50772250131](https://github.com/daviduhden/openi2pd/actions/runs/50772250131/job/156677579222)
on `25b1d680904fbfc748fdf7ee211b19332d13f6f9` reported four unused
command-line variable warnings. Each ABI consumed only its own prefix.
Compare the two resolved roots before selecting one for package lookup.
Single-prefix configurations retain the existing ABI checks.

## Release baseline 1974183a

OpenBSD 50738391747 job 156567730774 recorded SSH guest host-key
notices and expected unsupported OpenSSL capability probes on LibreSSL.
Both builds completed. The runner notices are external.

The [run table](../../../docs/release/4.0.0-readiness.md) identifies the exact
revision and matrix. No project C++ compiler warning was identified in
the reviewed GCC, Clang and MSVC logs. Keep these diagnostics separate.

- Android 50738398897 job 156567752824 reports ChromeOsAbiSupport in
  debug and release at app/build.gradle lines 89 and 109. The arm64-only
  build excluded the x86_64 ABI. The candidate builds both ABIs and checks
  packaged native libraries. Recheck Lint, split IDs and the API 29 APK.
  Gradle Configuration.setVisible and protobuf Unsafe notices require
  toolchain follow-up.
- Java differential jobs 156567721028 and 156567721433 in 50738388038
  report external dep-ann notices in MLKEMGenerator.java line 34 and
  MLKEMPrivateKeyParameters.java line 122 and CPUID native access.
  Keep the reference unchanged.
- Distinguish Debian DEP8 apt --force-yes (50738406052), MSYS2 package
  advisories and debugger checksum diagnostics (50738395362) from build
  warnings. Linux Landlock ABI 8 cannot establish all ABI 10 denials.
  Retain runner capability gaps even after successful execution.

## 4e6aed8d: executed native logs remain free of own warnings

No own native compiler warning was found in complete latest logs.
Android 44749053668/job 136331855047 retains two ChromeOsAbiSupport
warnings in each Debug/Release variant and builtInKotlin=false deprecation;
187 JVM tests pass. Lifecycle notices remain absent. External apt
--force-yes and MSYS2 package advisories remain separate. Perl quality
and Android API29 UI are skipped, not evidence of clean quality/device lanes.
No suppression or ABI-coverage claim is introduced by this audit.


## dab02eb3: own native warnings absent in executed logs

No own native compiler warning was found in complete latest job logs.
Android run 44743740590/job 136313616369 passes 187 JVM tests; Debug
and Release each retain two ChromeOsAbiSupport warnings. Lifecycle
notices remain absent; builtInKotlin=false deprecation remains open.
Successful Debian DEP8 still emits deprecated --force-yes, and MSYS2
package installation advises closing other programs. These external/toolchain
diagnostics do not justify project suppression flags. Device UI and Perl
quality are skipped; their earlier findings remain open.


## ad9514b5: prior own warning correction observed

CW-036 C4389 is absent from successful MSVC compilation in run
[44734750922](https://github.com/daviduhden/openi2pd/actions/runs/44734750922),
job 136283218498, SHA ad9514b5. No own native compiler warning was found
in complete latest logs. This statement is limited to executed toolchains.
Android run 44734727435/job 136283140327 no longer emits Lifecycle
GradleDependency notices after both 2.11.1 pins; Debug/Release each retain
two ChromeOsAbiSupport warnings. builtInKotlin=false deprecation and
Debian DEP8 --force-yes remain toolchain/external warnings, not cleared
by successful execution. Perl quality and device UI were skipped.


## Successful Android and package diagnostics on 4e524d06

Android run 44728029797, job 136260347188: Debug and Release each report
four Lint warnings. Two GradleDependency notices identify Lifecycle
ViewModel/LiveData 2.11.0 to 2.11.1; both pins and dependency documentation
are updated after reviewing the official stable release notes:
https://developer.android.com/jetpack/androidx/releases/lifecycle#2.11.1 .
Implemented / static; Gradle/Lint/device validation pending. The two
ChromeOsAbiSupport sites and builtInKotlin=false deprecation remain open.
Successful Debian DEP8 emits deprecated --force-yes (external tooling).
Skipped Perl quality cannot resolve historical Critic/ShellCheck debt.



## CW-036: conditional fixture counts compare signed and unsigned types

[Windows 44728051011](https://github.com/daviduhden/openi2pd/actions/runs/44728051011),
MSVC job 136260420057, SHA `4e524d06ef37a4031610c21a24213155e7a6ce67`:
the successful build step emits C4389 at
`tests/test-streaming-destination-packets.cpp:98`. An unsigned observed count
was compared with `(fault ? 1 : 0)`, whose type is signed int. The later
worker startup failure is independent; successful build exit does not remove
this own warning. The published CW-035 iterator warning is absent.

Use unsigned observation literals and std::size_t expected container counts,
with direct cstddef includes. Equivalent nonnegative size conditionals were
corrected in this fixture (saved/receive counts) and
`test-streaming-packet-ownership.cpp`. Global review distinguished signed JSON
and small promoted protocol fields rather than casting arbitrary operands.
Assertions and exception-fault witnesses remain unchanged; no suppression or
unsafe cast was added. Existing two ownership targets are regressions.
Implemented / static; Pending CI compilation and Pending CI tests on MSVC.



## 0b882952 warning and infrastructure review

The full latest logs contain one own native warning family, CW-035 below.
Android repeats the `builtInKotlin=false` deprecation four times and two
`ChromeOsAbiSupport` sites at build.gradle:89/109 in debug/release. Those
remain open even though Android and its 179 JVM tests succeed. Ubuntu apt
503/timeouts are CI-NOV19-APT infrastructure diagnostics, not documentation
warnings or a reason to suppress failure. Successful Debian/static-musl and
MSYS2 package messages are reviewed separately. Skipped Perl quality cannot
clear historical Critic/ShellCheck findings. See the current exact-run table
in [TEST-FAILURES](TEST-FAILURES.md#0b882952-previous-allocation-regressions-pass-infrastructure-blocks-three-jobs).

## CW-035: transactional DHT admission shadows its quota iterator

Observed in [Windows 44524027363](https://github.com/daviduhden/openi2pd/actions/runs/44524027363),
MSVC job 135559751720, SHA `0b882952006e36755458a1876b6821108f51186e`,
MSVC 19.44 / OpenSSL 3.6.5. The successful build step reports
`TorrentsDHT.cpp(448,9): warning C4456: declaration of 'node' hides previous
local declaration`; the earlier declaration is the structured binding at 436.
This is an own compiler warning even though the later test job fails for an
independent worker startup fault.

Root cause: the RT-112 preparation binding and later quota loop shared an
identifier after the transaction refactor. Rename the admission binding to
`admittedNode` / `admittedNodeInserted`, preserving rollback and eviction
ordering. Global review of the adjacent store/erase/quota paths found one
demonstrated same-scope shadow. The source-order contract follows the renamed
consumer; `test-torrents-admission` remains the behavioral regression.
Implemented / static; Pending CI compilation and Pending CI tests. Do not
suppress C4456 or infer zero warnings from a successful compile exit.


## 6fbe50c1 warning review

Complete logs for the [ten current runs](TEST-FAILURES.md#6fbe50c1-nine-successful-workflows-three-msvc-test-failures)
contain no new own native compiler/link warning and no CMP0007 diagnostic.
CW-034's published correction is Validated by CI in the executed static lanes,
including the policy-free child contract. Preserve its historical diagnosis
below. Android still emits `builtInKotlin=false` deprecation and
`ChromeOsAbiSupport` at build.gradle:89/109 in debug/release; successful
Android compilation does not close them. MSYS2 package process notices are
infrastructure diagnostics. Optional Perl quality did not execute; earlier
932 Critic and eleven OpenBSD ShellCheck findings are not cleared by silence.
No blanket zero-warning or complete supported-matrix claim is justified.


## CW-034 — Successful source checks emit CMP0007 warnings

At SHA `35da66ad6bfdca2210f0b4e8cb582c6ef88e4368`, service contracts job 132749773962
in [43693783386](https://github.com/daviduhden/openi2pd/actions/runs/43693783386)
and Skills job 132749782003 in
[43693785901](https://github.com/daviduhden/openi2pd/actions/runs/43693785901)
each emit 22 warnings (44 console occurrences) from
`build/cmake/OpenSSLProbeStamp.cmake:26 list(REMOVE_DUPLICATES)`.
The diagnostic names unset CMP0007 and list
`[;;DEBUG;RELEASE;RELWITHDEBINFO;MINSIZEREL]`.

Cause: the shared probe fixture enters script-mode policy context with empty
build/try-compile configurations. Quoted empty operands were passed to list
operations. The local v3 stamp constructs a nonempty configuration list and
omits empty names before de-duplication, without setting caller policies or
suppressing warnings. A prepared child deliberately has no policy setup and
runs with -Werror=dev, checking that empty configuration elements preserve
identity. [CMake policy contract](https://cmake.org/cmake/help/latest/policy/CMP0007.html).
Implemented / static; Pending CI tests, including this child's execution.

Full logs contain no new own native compiler/link warning family or sanitizer
report; that does not close static risks. Android repeats builtInKotlin=false
deprecation and two ChromeOsAbiSupport findings. Java 25 cannot be lowered or
ABI filters broadened without real dependency/build coverage to hide them.
The skipped Perl-quality lane does not clear existing Critic/ShellCheck debt.

## e1d1b7a6 partial completed-job review

The [scoped completed jobs](TEST-FAILURES.md#e1d1b7a6-completed-lanes-and-openbsd-observation-failure)
contain no new own compiler or sanitizer diagnostic. Final completed GCC/Clang
Linux matrices and all three sanitizer logs retain that scoped observation. OpenBSD's later failure
is a fixture assertion after successful compilation, not a compiler warning.
Android ChromeOS ABI/Kotlin deprecation, MSYS2 upgrade advice, external
autopkgtest --force-yes and Landlock ABI8 coverage warnings remain separate.
A still-running or skipped lane supplies no clean-result evidence. Existing
932 Perl::Critic and 11 OpenBSD framework ShellCheck findings remain open.


## a1a02a05 warning review

Full logs for the [exact matrix](TEST-FAILURES.md#published-a1a02a05-audit)
contain no new own native compiler warning or actual sanitizer report.
Android debug/release Lint each retain two ChromeOsAbiSupport warnings;
builtInKotlin=false remains deprecated, without recurrent VectorPath warnings.
Device/configuration-cache coverage is not established. Debian job
132482828254 repeats external autopkgtest --force-yes deprecation; a global
source search finds no repository invocation. MSYS2 upgrade advice and
Landlock ABI 8 versus 10 remain runner/tool coverage messages. The skipped
Perl quality job supplies no evidence closing 932 Perl::Critic findings;
11 OpenBSD framework ShellCheck findings also remain tracked.


## cfc15d644: successful steps remain warning evidence

Review of full Validation 43595095702 and instrumented OpenSSL 43595090827
logs found no new own-code compiler warning or actual sanitizer diagnostic.
Their failed feature probes are expected configuration checks; TF-106 failures
are source-contract assertions. The [job matrix](TEST-FAILURES.md#published-cfc15d644-audit)
records successful documentation/fuzz/instrumented jobs alongside failures.
This scoped review does not establish that unavailable historical lanes were
warning-free. Android still reports builtInKotlin/Gradle deprecation debt;
CE-091 is a classpath-report failure before D8, not a compiler warning.
Preserve prior Lint, package and sandbox-capability warning families separately.


## Local formatting and static lint pass

This is local lint evidence over the existing working tree, not a CI run or
compiler/test result. The published b001b969 evidence below remains separate.

- clang-format 23.1.5 uses the checked-in Cpp/Java styles: 490 maintained
  native inputs and 94 Java inputs; the generated JNI header is excluded.
  Full formatter dry-runs pass. Snapshot comparison preserves native/Java
  tokens and literal contents, allowing harmless using-declaration ordering.
- perltidy 20260826 formats 30 maintained Perl files. Perl::Critic 1.156 with
  .perlcriticrc still reports 932 findings: 706 extended-format regexes,
  54 complex regexes, 33 explicit undef returns, 22 complex subroutines,
  20 brief-open scope findings, 19 negative-unless forms, 15 carping,
  13 main-code complexity, 10 punctuation-variable localization, eight mixed
  boolean forms, seven capture checks and six final-return findings. They
  are Pending; formatter success does not resolve them. No profile weakening,
  suppressions or automatic semantic regex rewrites were introduced.
- shfmt 3.14.1 formats 25 maintained Shell scripts; its final diff list is
  empty. ShellCheck 0.11.0 reports 11 diagnostics only in the OpenBSD rc.d
  adapter: ten framework variables appear unused and /etc/rc.d/rc.subr is
  unavailable to local source following. These remain platform-bound review
  findings, not a claim of a fully clean ShellCheck result.
- yamllint 1.38.0, actionlint 1.7.12 and zizmor 1.32.0 regular/pedantic/auditor
  checks pass for ten workflows and three composite actions. Existing narrow
  zizmor exceptions remain; no new suppression was added. Three overlong
  workflow lines were wrapped without changing Perl suite lists, Windows
  CTest selection or the heap diagnostic inventory.

Detailed local reports remain outside the repository under
/var/tmp/openi2pd-style. Native exact-source contract expectations are reviewed
alongside formatting; their dynamic/manual CI execution is still pending.


## b001b969: successful native siblings and Android probe failure

The [exact latest matrix](TEST-FAILURES.md#published-b001b969-audit) retains
successful compiler, package, documentation and sanitizer jobs alongside the
two failing workflows. No new own-code compiler warning was identified in
this latest native log review; that does not close older unavailable lanes.
Android's separate major-69 D8 probe error is CE-090, not a warning or proof
that AGP's successful compilation used the fallback SDK tool.

Keep Android ChromeOsAbiSupport/Gradle deprecation debt, MSYS2 upgrade advice,
OpenBSD SSH host-key notices, package tooling advice and runner sandbox
capability skips separate from own-code diagnostics. A successful native
suite supplies no missing Android device or OpenBSD worker authority evidence.
New ECIES/DHT local changes remain Pending CI compilation / Pending CI tests.


## 519c0386: native compiler review and remaining warning families

Full successful and failed sibling logs show no observed first-party native
compiler/linker warning. Scope is the exact published revision and reached
targets in [the matrix](TEST-FAILURES.md#published-519c0386-audit). OpenSSL 3
run 43523872446 uses GCC 16.2.0 / Clang 23.1.5, Boost 1.92.0 and OpenSSL
3.5.9; OpenSSL 4 run 43523876608 uses the same compiler/Boost family with
OpenSSL 4.1.0. OpenBSD 43523886074 records Clang 22.1.6 / LibreSSL 4.4.0.
Windows 43523891709 records Clang 23.1.5 or MSVC 19.44.35230.0 and OpenSSL
3.6.5. Passing compilation does not imply complete platform runtime coverage.

Android 43523867631, job 132224656840, succeeds with Clang 21.0.0 / OpenSSL
3.6.5. Both debug/release Lint output repeat exactly two ChromeOsAbiSupport
warnings at build.gradle:89 and :109; VectorPath does not recur. Real x86_64
native dependencies/build/APK coverage remain Pending. The builtInKotlin=false
opt-out and Gradle 9.8.1 deprecation notices remain toolchain debt, not native
compiler warnings; no suppression or Java target reduction is introduced.

External autopkgtest --force-yes advice remains in packaging run 43523901724.
Homebrew tooling reports runner Landlock ABI 8 versus required ABI 10 in
43523872446, and MSYS advises terminating other programs during upgrade in
43523891709. These package/runner messages remain distinct from project
warnings and from sanitizer diagnostics. No new actual sanitizer report was
found in the complete latest-ten logs.


## fdfb1162: native warning review and observed Android improvement

Full latest-ten logs show no observed own native compiler/linker warning.
OpenSSL lanes use GCC 16.2.0 / Clang 23.1.5, OpenSSL 3.5.9/4.1.0; Windows uses
Clang 23.1.5 or MSVC 19.44.35229.0 with OpenSSL 3.6.5. Native success does not
validate skipped devices, optional analyzers or new unpublished corrections.

CW-003 VectorPath correction: Validated by CI Lint at Android 43125835856,
job 130877553010, exact SHA fdfb116216058ddd1003981ebebc8901d7777621.
Both retained Lint XML reports contain zero VectorPath findings and only two
ChromeOsAbiSupport warnings at build.gradle:89/109. JVM tests, Javadoc,
46-declaration JNI parity, class major 69 and the DEX/probe checks pass.
Java 25.0.5+8, NDK 30.0.16248370 / Clang 21.0.0 and OpenSSL 3.6.5 are recorded
in the exact job. Pixel-level/device rendering remains unexecuted. Real
x86_64 dependency prefixes/build/APK coverage remains Pending for the two ABI
findings; builtInKotlin=false deprecation remains separate toolchain debt.

External autopkgtest --force-yes, runner Landlock ABI 8 versus 10 and MSYS
upgrade advice remain separate known diagnostics. TF-104 inventory failures
are not compiler warnings; no suppression or lower language target is used.


## 6d0127b7: successful builds still expose warning debt

Full latest-ten logs contain no observed first-party native compiler/linker
warning. OpenSSL 3.5.9/4.1.0 lanes use GCC 16.2.0 or Clang 23.1.5;
OpenBSD uses Clang 22.1.6 / LibreSSL 4.4.0. This observation is scoped to
executed targets, not proof that every platform/configuration is warning-free.

Android run 43115913175, job 130843735271, succeeds but debug/release Lint
still report fourteen findings each: twelve VectorPath and two
ChromeOsAbiSupport. The four branding vectors repeat three long paths
(3445/3427/3591 characters); ABI filters restrict two DSL locations. Review
all generated resources and producer scripts together; preserve geometry and
real ABI packaging rather than suppressing diagnostics. Java 25 remains set.

External package `autopkgtest --force-yes`, MSYS upgrade advice and runner
Landlock ABI 8 versus required ABI 10 remain separate tooling/capability
messages. Passing suites do not erase these known limitations. No new actual
sanitizer report was found; command-line sanitizer options are not reports.


### CW-003 follow-up: VectorPath correction (static)

A reviewed exact-hundredth conversion from absolute to relative curve/line
commands reduces repeated path lengths to 2690/2683/2825 characters, below
the reviewed AOSP 3000-character limit. This goes beyond the historical
whitespace/decimal-only compression considered insufficient. The four Android
resources keep canonical contours, evenOdd holes, transforms and colors.
`android/tools/compact-vector-paths.pl` checks absolute-command equivalence to
`assets/branding/symbol.svg` and deterministic compact literals; only explicit
`--write` regenerates pathData. Native masters are untouched. Its read-only
check is registered in CTest and Android manual CI. Expected removal of twelve
warnings is Pending CI tests/Lint/rendering, not an observed clean result.
The two ChromeOS ABI warnings remain Pending real x86_64 dependency/build/APK
coverage; no filter-only change or diagnostic suppression was introduced.

## 74d49559 — blocked targets are not warning-clean evidence

Reviewed full latest-ten logs and successful siblings at
`74d495596815075002f633e105affc62be14ad1c`. No new first-party compiler
warning was observed before CE-088 stops the current Boost lanes. This does
not establish warning cleanliness of the unbuilt targets or new regressions.

Packaging 43059250963 succeeds for container 130657001436 and static musl
130657001682 with Boost 1.84.0 / GCC 15.2 / OpenSSL 3.5.9. Debian 130657001503
uses Boost 1.83 / GCC 13.3 / OpenSSL 3.0.13 and passes package smoke/lifecycle
checks. Reviewed successful output has no new native compiler warning.
External autopkgtest --force-yes deprecation remains third-party debt.

Android 43059287277 stops in native compilation. JVM, Lint, Javadoc,
class/DEX probes, JNI parity and APK steps are skipped; no current reports or
APK artifact exist. The prior fourteen Lint findings remain historical debt,
not a fresh clean or failing Lint result. Documentation/service DNS failures
also supply no new diagnostics from their unexecuted validators.

## c25a0b08 — native warning review and unchanged Android debt

Reviewed all ten full logs, including successful steps in failed workflows,
at `c25a0b081aa3d3b968e043d968b904a40b48e4f6`. No new first-party native
GCC/Clang/MSVC compiler or linker warning was observed; CW-031/032 remain
absent in executed lanes. Failed feature probes are capability detection.

OpenSSL 3 run 43037679443 uses Clang job 130580792543 / GCC 130580793026;
OpenSSL 4 run 43037685671 uses GCC 130580814605 / Clang 130580815136.
Selected libraries are 3.5.9 / 4.1.0 with GCC 16.2.0 and Clang 23.1.5.
OpenBSD 43037659437 job 130580718405 uses Clang 22.1.6 / LibreSSL 4.4.0.

Android 43037693624 job 130580862404 retains fourteen Lint warnings per
report: twelve VectorPath and two ChromeOsAbiSupport. The builtInKotlin=false
notice remains toolchain debt. JVM/JNI parity success does not replace
skipped device validation or justify geometry changes/ABI filters alone.
Infrastructure TF-103 does not establish that skipped source-documentation
or service/package diagnostics are clean. Existing historical warnings and
runner/toolchain classifications below remain open where not superseded.

## Revision 830c65ab: CW-031/032 absent in executed lanes

Reviewed all ten full logs for published
`830c65ab1aaed6db9d6edeb7d0a91918ac446e21`, including successful steps inside
failed Windows jobs. CW-031 missing overrides and CW-032 C4267 are absent;
no new first-party native GCC/Clang/MSVC compiler warning was observed.
Their corrections are Validated by CI for the executed lanes, not every
possible compiler/backend combination.

- [OpenSSL 3 run 42843157728](https://github.com/daviduhden/openi2pd/actions/runs/42843157728):
  GCC job 129923464005 and Clang 129923464466, OpenSSL 3.5.9.
- [OpenSSL 4 run 42843164455](https://github.com/daviduhden/openi2pd/actions/runs/42843164455):
  GCC job 129923487225 and Clang 129923487479, OpenSSL 4.1.0.
  These lanes use GCC 16.2.0 / Clang 23.1.5.
- [OpenBSD 42843137520](https://github.com/daviduhden/openi2pd/actions/runs/42843137520),
  job 129923394440, explicitly selects LibreSSL 4.4.0 with Clang 22.1.6.
  FindOpenSSL's compatibility version is not the selected library version.
- [Windows 42843132412](https://github.com/daviduhden/openi2pd/actions/runs/42843132412),
  jobs 129923376820/129923377257: earlier warning families are absent despite
  the later runtime failures.
- [Android 42843171562](https://github.com/daviduhden/openi2pd/actions/runs/42843171562),
  job 129923514053: native warning removal is separate from fourteen Lint
  warnings per debug/release report (twelve VectorPath, two ChromeOsAbiSupport).
  Compound evenOdd paths cannot be split blindly without filling holes.
  Adding an ABI filter alone cannot supply its native dependency closure.
  The builtInKotlin=false deprecation and Gradle notice remain toolchain debt.
- [Packaging 42843143279](https://github.com/daviduhden/openi2pd/actions/runs/42843143279),
  Debian job 129923412115: deprecated --force-yes originates in external
  autopkgtest tooling, not repository invocation; no broader allow flag added.
- Linux consumer 42843178138, job 129923534333: Landlock ABI 8 versus the
  policy's ABI 10 requirement remains a runner coverage limit (CW-029).

Historical warning records below are retained. Constructor-size and decoder
findings in RT-079/080 are preventive source defects, not new CI warnings.

## ea333584: CW-031 and CW-032 observed in successful builds

All latest-ten runs execute `ea3335843fc9073fbbaa0c5d3530c9e9387b85b8`.
Nine workflows succeed, but two first-party warning families remain. Local
corrections below are Implemented / static; Pending CI compilation / Pending
CI tests. No warning suppression, diagnostic-disable flag or unsafe cast added.

### CW-031: incomplete override annotation in the signature hierarchy

Original diagnostic: `Signature.h:499:8: warning: 'Sign' overrides a member
function but is not marked 'override' [-Winconsistent-missing-override]`.
The new IsValid override exposes the existing unannotated Sign override in
EDDSA25519phSigner. This shared header is compiled into many targets: 1,106
emissions occur in the reviewed OpenSSL/validation logs, not 1,106 independent
source defects. Android, OpenBSD, instrumented TSan and MSYS2 repeat it.

Evidence: [OpenSSL 3 run 42739900479](https://github.com/daviduhden/openi2pd/actions/runs/42739900479)
Clang job 129578081991; [OpenSSL 4 run 42739905544](https://github.com/daviduhden/openi2pd/actions/runs/42739905544)
Clang job 129578098622; [Validation 42739919919](https://github.com/daviduhden/openi2pd/actions/runs/42739919919)
jobs 129578145770/129578145727/129578145841 and fuzz 129578145382.
Linux Clang is 23.1.5, with OpenSSL 3.5.9/4.1.0 respectively. OpenBSD
job 129578038587 uses base Clang 22.1.6 and LibreSSL. Android native job
129578113713 and Windows CLANG64 job 129578023517 are affected too.

Global hierarchy review covers matching Sign, Verify, SetPublicKey, size
getters and destructors in both OpenSSL/LibreSSL branches, Ed25519/ph,
GOST and RedDSA. Constructors, hash helpers and nonvirtual public-key getters
are excluded. Each actual override is annotated; a source guard rejects
unannotated inherited API shapes. Existing functional regressions remain.
Fresh CI is needed to establish warning removal in every affected lane.

### CW-032: fixed RSA buffer length narrows at an OpenSSL API

[Windows run 42739881700](https://github.com/daviduhden/openi2pd/actions/runs/42739881700),
MSVC job 129578023254, emits C4267 at
`tests/test-signature-identity-hardening.cpp(353,62)`:
`conversion from 'size_t' to 'int', possible loss of data` in BN_bin2bn.
Toolchain: MSVC 19.44.35229.0, Release x64, vcpkg OpenSSL 3.6.5.

The buffer is a fixed 256-byte array. One constexpr int now defines both
its extent and the API operand. Equivalent calls in test-routerinfo-rsa-reject
use the same fixed int-domain RSA constants. LibreSSL ECDSA component/digest
lengths and GOST digest/scalar lengths are statically constrained before
conversion; size_t-capacity APIs such as bn2buf remain unchanged. Runtime
assertions are not used to justify narrowing in Release. Source contracts pin
the bounded fixture operands. Execution and warning removal remain pending CI.

## Revision 176aec32 warning review

Full latest-ten logs, including successful sibling steps, reveal no project
compiler warning in reviewed output. Android run 42690756912 succeeds:
127 WrongCommentType findings are absent; twelve VectorPath and two
ChromeOsAbiSupport Lint findings remain, plus builtInKotlin option
deprecation. These are distinct from native compiler cleanliness. Linux
Landlock ABI 8 messages describe coverage limits. MSYS package setup asks
that other MSYS processes terminate; it is not a source warning. Optional
Perl-quality and Android API 29 device jobs are skipped, not clean.

This file records warning diagnostics from GitHub Actions separately from
compile errors. Repeated header inclusions and template instantiations are
grouped by cause, not counted as independent defects. A successful build can
still contain warnings, and a job stopped by an earlier failure says nothing
about later targets.

## History coverage

The 2026-11-05 snapshot adds eight runs: **263 runs / 52 SHAs / 16 workflow
names**, with 171 failures, 62 cancellations and 30 successes. The eight full
new logs supplement the previous 252 complete logs, one partial and two
unavailable. Successful Android, Linux and packaging logs were reviewed too.
Exact new jobs and SHAs are in [the error inventory](COMPILATION-ERRORS.md).
Raw evidence is under `/tmp/openi2pd-audit-20261105`; larger Windows and
package artifacts are under `/var/tmp/openi2pd-ci-20261105` after a temporary
download hit the `/tmp` quota. No artifact is installed, executed or checked in.

### CW-020 — MSVC captures and cleanup locals shadow existing names

- **Observed:** Windows [42056732400](https://github.com/daviduhden/openi2pd/actions/runs/42056732400),
  MSVC `127347034968`, SHA `01960093aeff480d24ed8507878355a643da168f`:
  C4458 at `Destination.cpp:1087` (`weak` hides a closure member) and C4457 at
  `ECIESX25519AEADRatchetSession.cpp:1059` (`receive` hides a parameter).
- **Correction:** rename the nested verification owner to `verificationWeak`
  and the cleanup lock to `expiredReceive`. Preserve all captures, lock
  boundaries and retention of receive owners until after mutex release.
- **Global review:** inspected sibling nested callbacks and ratchet cleanup
  scopes; separate methods/branches are legitimate scopes. Implemented /
  static; Pending MSVC CI compilation. No cast or suppression was added.

### CW-021 — Successful Android configure emitted wrapper warnings

- **Observed:** Android [42056748811](https://github.com/daviduhden/openi2pd/actions/runs/42056748811),
  `127347095759`, same SHA: no direct `project()` and minimum-version ordering
  warnings, plus five unused legacy Boost include/library cache hints.
- **Correction:** declare `project(OpenI2PdAndroid LANGUAGES C CXX)` immediately
  after the wrapper's minimum version. Remove unused hints from both arm64
  and x86_64 workflow environments; retain prefix/root config discovery.
  Reviewed other CMake entrypoints and kept genuine subdirectories unchanged.
- **Regression/state:** the Java-25 configuration source guard pins the
  project declaration. Implemented / static; Pending Android CI compilation.
  The old successful APK/Javac/dex/lint result does not validate this change,
  and its optional API 29 device lane was skipped.

### CW-022 — Successful Debian package lacked native-tool manuals

- **Observed:** Packaging [42056737144](https://github.com/daviduhden/openi2pd/actions/runs/42056737144),
  Debian `127347051009`, same SHA: fifteen `no-manual-page` warnings and
  `wrong-name-for-upstream-changelog` for `ChangeLog.gz`.
- **Artifact:** exact uploaded `.deb` archive has only router/i2pdctl pages
  and uppercase `ChangeLog.gz`, alongside `changelog.Debian.gz`. Missing
  content and the install graph are the cause, not a guessed helper failure.
- **Correction/global review:** add a native-tool reference and fifteen
  command aliases, install together in Tools, and align Debian and both RPM
  manifests. Install source ChangeLog as canonical lowercase `changelog`;
  keep original source/provenance and adapt package smoke expectations.
- **Regressions/state:** component install checks now require every command
  alias plus its shared target; Debian source contracts and smoke cover the
  payload. Implemented / static; Pending CI tests and package validation.
  External debugedit DWARF, autopkgtest `--force-yes` and action-runtime
  deprecations remain distinct unresolved dependency diagnostics (CW-015).

The 2026-11-04 refresh paginated the complete accessible API: **255 runs**,
**51 SHAs**, **16 current/former workflow names**, dated 2026-10-17 through
2026-11-04 (166 failed, 62 cancelled, 27 successful). Retrieved full logs for
252 runs, including successful siblings and successful steps in failed jobs.
Run `39058430980` has partial logs but job `117472356821` is unavailable;
`39058841124` and `39058346321` have no retrievable logs. These retention
gaps are not clean evidence. Logs and paginated
metadata remain outside Git under `/tmp/openi2pd-audit-20261104`.

The eight newest runs use `d7e8491ce31f46912103e761c6d5ec2cd7f747cf`; see
[exact jobs and results](COMPILATION-ERRORS.md). Validation artifacts contain
source documentation and three sanitizer evidence manifests. Packaging has
no downloadable artifacts; generated packages were not inspected for that run.
Historical findings below remain preserved.

### CW-016 — I2CP callback indentation misrepresented its guard

- **Observed:** [Packaging 41921782301](https://github.com/daviduhden/openi2pd/actions/runs/41921782301),
  container `126895843200` and musl `126895843550`, at the SHA above:
  `I2CP.cpp:890`, `-Wmisleading-indentation`.
- **Correction:** align two lambda-body statements following an early return;
  control flow and lifetime authority are unchanged.
- **Equivalent review:** early-return/deeper-indentation seams across native
  core, clients, daemon and privsep; no further demonstrated instance found.
  Status: Implemented / static; Pending CI compilation.

### CW-017 — Standalone CMake checks relied on unset policies

- **Observed:** [Validation 41921782009](https://github.com/daviduhden/openi2pd/actions/runs/41921782009),
  `126895844279`: legal-metadata passed with CMP0009 warning; upstream-pins
  passed with three CMP0054 warnings before the later CE-075 failure.
- **Correction/global review:** set CMP0009 NEW in recursive legal-metadata,
  build-system and packaging inventories, preventing directory-symlink
  traversal. Set CMP0054 NEW in upstream-pins so quoted discriminator names
  remain literals even when same-named variables exist. Script mode does not
  inherit the project's policy baseline.
- **Validation:** these four compile-free source checks pass locally without
  these warnings. Remote CMake lanes remain Pending CI tests. No diagnostic
  suppression or global policy change was introduced.

### CW-018 — JNI definition parameters named but unused

- **Observed:** [Android 41364864089](https://github.com/daviduhden/openi2pd/actions/runs/41364864089),
  job `125022760915`, SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`:
  33 `-Wunused-parameter` diagnostics for `jclass clazz` in
  `i2pd_android.cpp`. The newest Android run stops before this target and
  therefore does not establish that these warnings disappeared.
- **Correction/global review:** inspect JNI definition bodies, omit unused
  class parameter names while preserving the JNI parameter types and ABI,
  and adjust the one affected Doxygen description. Declaration-only names
  do not trigger this diagnostic and remain valid.
- **State:** Implemented / static; Pending CI compilation. Native/JNI, Java,
  Android lint, D8/R8 and API 29 device coverage are still pending.

### CW-019 — Historical logger initialization order and date truncation

- **Observed:** successful [Packaging 39220635893](https://github.com/daviduhden/openi2pd/actions/runs/39220635893),
  SHA `b5fa95529f3b78fd925702485f6c904b635dec3d`, Debian job logs:
  `Log.h:105` / `Log.cpp:78` initialization order (`-Wreorder`), and
  `Timestamp.cpp:314` `%04i` into a nine-byte date buffer
  (`-Wformat-truncation`). Success did not imply warning-free compilation.
- **Current disposition:** logger initializer order matches declarations;
  the date formatter bounds the year and explicitly writes eight digits.
  Preserve these causes as historical evidence; no additional source patch
  is justified by the old diagnostic. Broader current matrix validation
  remains pending and these observations do not validate future revisions.

### External diagnostics remaining open

Latest Android/OpenBSD/package logs include action-runtime `punycode` and
`url.parse()` deprecations; Windows includes an MSYS2 updater instruction to
terminate other programs. These are dependency/runtime messages, not native
compiler warnings. Successful historical packaging `41364876230` also exposes
Node 20 action metadata and autopkgtest `--force-yes` deprecations (CW-015).
They remain external debt; no global installation or suppression was changed.
Expected negative CMake feature probes are capability detection, not product
compilation failures.

`I2PD_WARNINGS_AS_ERRORS=ON` now requests `-Werror` or `/WX` on project targets.
Default OFF remains appropriate until lane-specific cleanliness is demonstrated.
Imported dependency builds are unaffected; headers included in project units
can still emit diagnostics. This option supplies no clean-matrix evidence.
Both manual OpenSSL workflows expose `warnings_as_errors` with default false;
the shared action validates its ON/OFF value before passing it to CMake.
The workflow source guard and prepared negative fixtures pin the complete
forwarding chain and the separate configure/build capture and upload paths.

On 2026-10-31, GitHub Actions retained 206 runs across 11 current and former
workflow names, 43 distinct commit SHAs, dated 2026-10-17 through
2026-10-31. Complete logs were retrieved for 202 completed runs. Logs for
job IDs `39058841124`, `39058430980` and
`39058346321` were no longer available (`log not found`); the remaining three
older log retrievals completed without timeout. The newest Windows run
`41226168239` was still in progress at review time. The artifact API listed 54
unexpired artifacts from 30 runs. Relevant Android, source-documentation,
Windows CTest, Debian and fuzz artifacts were downloaded for inspection under
`/tmp/openi2pd-history/diagnostics/`; no CI artifacts are stored in the
repository.

The prior 201-run history is retained below. The five newest runs all used
published `main` SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`: Linux and
Android `41226171242`, Windows `41226168239`, OpenBSD `41226173721`, Fuzzing
`41226176399` and Packaging `41226179732`. Local changes below that SHA have
only static review; the recorded runs do not validate them.

## Current project warnings

### CW-001 — Nested block-comment openers

- **Evidence:** Windows [41222224440](https://github.com/daviduhden/openi2pd/actions/runs/41222224440), job `124599005640`; Linux and Android [41222227216](https://github.com/daviduhden/openi2pd/actions/runs/41222227216); OpenBSD [41222229438](https://github.com/daviduhden/openi2pd/actions/runs/41222229438), job `124599019529`; Fuzzing [41222231944](https://github.com/daviduhden/openi2pd/actions/runs/41222231944); Packaging [41222233937](https://github.com/daviduhden/openi2pd/actions/runs/41222233937).
- **Commit:** `45f5f739aa47ed87aa7462e9b040c0db601bc667`.
- **Diagnostics:** `-Wcomment` at `privsep/Protocol.h:449`,
  `privsep/WindowsSupervisor.h:304` and `tools/vanity.hpp:59`; all are
  repeated through their consumers. `tests/test-base-64.cpp:82` produced the
  same warning immediately before its unterminated-comment compile error.
- **Cause:** comment reflow left a second `/**` inside an open block. In the
  base64 test, the duplicate opener also comments out the test body and leaves
  the file unterminated.
- **Correction:** removed the duplicate openers and converted the base64
  explanation to a line comment. Added a compile-free Perl lexical scan with
  fixtures for nested comments, unterminated comments, quoted strings and raw
  strings; the manual Linux workflow runs it.
- **Status:** Corrected by static analysis; pending manual CI compilation and
  static regression validation.

### CW-002 — `-Wfree-nonheap-object` during LeaseSet2 signature buffer growth

- **Evidence:** static-musl/package and container jobs in Packaging run
  [41222233937](https://github.com/daviduhden/openi2pd/actions/runs/41222233937),
  SHA `45f5f739aa47ed87aa7462e9b040c0db601bc667`, GCC 15.2 / libstdc++ 15.2.
- **Diagnostic:** libstdc++ `new_allocator.h:172` warns that sized delete is
  called on a pointer with a nonzero offset. The inlining trace ends at
  `LeaseSet2::VerifySignature` in `libi2pd/LeaseSet.cpp:606-609`, specifically
  `vector::reserve()` followed by `push_back()` and range insertion. It repeats
  for verifier instantiations and package targets.
- **Cause:** under investigation. The input and signature bounds are checked;
  the warning appears during vector reallocation analysis, but the exact GCC
  false-positive status is not yet confirmed.
- **Correction:** construct the final-sized signed-data vector and copy the
  bounded message bytes into it, avoiding the reserve/reallocate/append path.
- **Status:** Corrected by static analysis; pending GCC 15 CI confirmation and
  existing LeaseSet2 signature regression results.

### CW-003 — Android Lint findings

- **Evidence:** Android Lint job in [41222227216](https://github.com/daviduhden/openi2pd/actions/runs/41222227216), SHA `45f5f739aa47ed87aa7462e9b040c0db601bc667`; recurring on [41207325363](https://github.com/daviduhden/openi2pd/actions/runs/41207325363), SHA `46738ddf6f0f9b8e01e31d7c28bc6396215f82e8`.
- **Artifact:** `android-arm64-reports`, artifact ID `13050747638`, contains
  `lint-results-debug.xml` with 51 warning instances across 17 issue IDs.
- **Static disposition:** 34 instances have been corrected or narrowly
  accounted for: lifecycle/context typing, localized string/plural use,
  genuinely unused resources, API-level annotations, typography, drawable
  composition, and the deliberate compact/wide navigation replacement.
  The pre-33 icon's monochrome warning is scoped because the API-33-qualified
  icon supplies the monochrome layer. No broad lint suppression was added.
- **Remaining observed findings:** 17 instances: `ChromeOsAbiSupport` (2),
  `VectorPath` (12), `NestedWeights` (1) and `Overdraw` (2). The ABI warning
  needs an x86_64 dependency prefix/artifact decision. Vector path geometry is
  retained to preserve the supplied brand. The nested weights and overdraw
  remain under review because layout changes could alter screen behavior or
  visual surfaces.
- **Status:** Other edits are corrected by static analysis; the 17 retained
  findings and all Android changes await Android CI. XML parsing, resource-key
  inspection and diff review do not substitute for Gradle/Lint/APK validation.

## External and infrastructure warnings

### CW-004 — OpenBSD linker reports Boost.Asio `strcat`

- **Evidence:** OpenBSD runs [41222229438](https://github.com/daviduhden/openi2pd/actions/runs/41222229438), job `124599019529`, SHA `45f5f739aa47ed87aa7462e9b040c0db601bc667`, and [41226173721](https://github.com/daviduhden/openi2pd/actions/runs/41226173721), job `124610671636`, SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`.
- **Diagnostic:** `ld` reports `strcat()` in
  `boost::asio::detail::socket_ops::inet_ntop`, instantiated in `SOCKS.cpp.o`.
- **Classification:** Boost.Asio's inline POSIX IPv6 scope-ID formatter
  contains an unconditional `strcat`, pulled in when first-party code
  instantiates Asio address/endpoint formatting. The project now routes
  POSIX formatting through `i2p::util::net::FormatAddress`/`FormatEndpoint`
  and `LogPrint` overloads and constrains the forwarding template so those
  types cannot select Asio's formatter. Do not patch installed Boost or
  suppress the linker warning.
- **Status:** Resolved for the published code at `ffeb657b` and later
  successful OpenBSD runs `42419360397`/`8ff1d1...`,
  `50738391747`/`1974183...` and `50860488255`/`993377e...` (including
  `warnings_as_errors=true`) had zero `socket_ops::inet_ntop` warnings.
  Current local changes remain pending a fresh manual OpenBSD dispatch;
  direct Asio address/endpoint `to_string()` or stream formatting must stay
  out of first-party POSIX code.

### CW-006 — Unused asynchronous completion parameters

- **Evidence:** Linux and Android [41226171242](https://github.com/daviduhden/openi2pd/actions/runs/41226171242), Linux OpenSSL 3 job `124610663647`; Windows [41226168239](https://github.com/daviduhden/openi2pd/actions/runs/41226168239), MSYS2 job `124610655800`; OpenBSD [41226173721](https://github.com/daviduhden/openi2pd/actions/runs/41226173721), job `124610671636`; successful Fuzzing [41226176399](https://github.com/daviduhden/openi2pd/actions/runs/41226176399); successful Debian, static-musl and Container build jobs in Packaging [41226179732](https://github.com/daviduhden/openi2pd/actions/runs/41226179732). All used SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`.
- **Diagnostics:** `-Wunused-parameter` in `TorrentsRPC.cpp:1116,1200,1218`, `TorrentsTunnel.cpp:2913,2915,2950`; OpenBSD also reports `BoostStream.h:116` (`role`).
- **Cause/search:** Asio/Beast completion signatures require these parameter types, but the handler bodies do not consume these values. The tracker write count at `TorrentsTunnel.cpp:2828` is consumed by a downstream completion and must remain named; do not remove it while fixing adjacent callbacks.
- **Correction:** Omit only unused parameter names while preserving callback types, captures, shared ownership and the one forwarded byte count.
- **Status:** Corrected by static analysis in the current worktree; pending CI compilation on Linux, OpenBSD, Windows, fuzz and package lanes.

### CW-007 — CMake warns that CMP0167 is unset

- **Evidence:** Debian build job `124610688820` in Packaging [41226179732](https://github.com/daviduhden/openi2pd/actions/runs/41226179732), SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`; configure log at `build/CMakeLists.txt:255`.
- **Diagnostic:** The Debian runner's CMake emits a developer warning because policy CMP0167 is unset around `find_package(Boost)`; CMP0167 removes the legacy `FindBoost` module in favor of Boost's config package.
- **Cause:** The project minimum is CMake 3.24, predating the policy, while current Debian CI uses a newer CMake.
- **Correction:** Set CMP0167 to NEW only when the policy exists. Old supported CMake versions retain their bundled module; newer versions use Boost's maintained config package.
- **Status:** Corrected by static analysis; pending CMake configure validation across Debian, OpenBSD, Windows and Android dependency environments.

### CW-008 — Unused Win32 console callback argument

- **Evidence:** Windows [41226168239](https://github.com/daviduhden/openi2pd/actions/runs/41226168239), MSYS2 job `124610655800`, SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`.
- **Diagnostic:** Clang `-Wunused-parameter` at `tui/main.cpp:68` for the `DWORD type` argument to `HandleConsoleEvent`.
- **Cause/search:** Win32 requires the callback's `DWORD` signature, but the handler intentionally treats every console event identically and only sets the stop flag. Other Win32 service callbacks consume their event codes in dispatch.
- **Correction:** Keep the ABI-required parameter type and omit only its unused name.
- **Status:** Corrected by static analysis; pending Windows CI compilation and TUI validation.

### CW-009 — POSIX-only address-book test helpers compiled on Windows

- **Evidence:** Windows [41226168239](https://github.com/daviduhden/openi2pd/actions/runs/41226168239), MSYS2 job `124610655800`, SHA `abe09136c84d1a4df487306dad6a7eb8e2034806`.
- **Historical recurrence:** MSYS2 runs [40532395786](https://github.com/daviduhden/openi2pd/actions/runs/40532395786) and [40594544850](https://github.com/daviduhden/openi2pd/actions/runs/40594544850) reported the same unused `VICTIM_CONTENT`/`WriteFile` definitions in earlier revisions. The current guard correction addresses that repeated platform-conditional pattern.
- **Diagnostics:** Clang reports `VICTIM_CONTENT` as an unused constant and `WriteFile` as an unused function in `tests/test-addressbook-persistence.cpp:35,44`.
- **Cause/search:** These helpers only support POSIX symlink checks but were outside the existing `_WIN32` guard, so the Windows test translation unit compiled unused definitions. No equivalent fixture helper outside this test was found.
- **Correction:** Place both helpers under the same non-Windows guard as their symlink-only consumers; shared persistence coverage remains enabled on Windows.
- **Status:** Corrected by static analysis; pending Windows and POSIX CTest validation.

### CW-005 — Toolchain and runner messages

The retained logs also contain MSYS2 package reinstall notices, `libtool
--finish`, archive creation notices, Docker Buildx output-cache advice,
OpenBSD SSH host-key notices, Debian `update-alternatives` and
`dpkg-shlibdeps` warnings, and GitHub Actions Node runtime notices. These are
not compiler warnings from project sources. Keep them classified by their
origin; update pinned actions or runner configuration only when a supported
replacement is available and the message is actionable.

### Static first-party string API sweep (2026-10-31)

The source scan for `strcat`, `strcpy`, `sprintf` and `strncpy` found no direct
first-party C/C++ calls to the first three. The only match was
`std::strncpy` in `tests/test-privsep-linux-sandbox.cpp:368`, which copies a
short fixed test socket path into a value-initialized `sockaddr_un` buffer with
an explicit `sizeof - 1` bound. No corresponding CI warning was observed, and
the path fits supported POSIX `sun_path` sizes; no behavior change is justified.

## Historical project warnings and disposition

| Pattern | Historical evidence | Current source disposition |
|---|---|---|
| Deprecated free `atomic_load/store/exchange(shared_ptr)` | Repeated GCC/libstdc++ warnings across Linux, Windows and OpenBSD runs `39207577253` through `39222156302`, on older SHAs including `4dfba879` and `0cf32519`. | No free shared-pointer atomic calls remain in the current tree; ownership now uses the project `AtomicSharedPtr` wrapper/specialization. Historical warning resolved by later modernization. |
| `uint8_t` compared against 256 | Clang `-Wtautological-constant-out-of-range-compare` in `libi2pd/Reseed.cpp:344`, runs `392075...` through `405945...`. | Current parser no longer uses that comparison. Historical warning resolved; do not apply the obsolete line-number fix. |
| OpenSSL EC low-level APIs in `famtool` | GCC deprecation warnings in runs `39211573349` through `39222148542`. | Modern OpenSSL feature paths use EVP APIs; low-level EC access remains in compatibility fallbacks. No current warning evidence on the latest SHA; retain fallback until OpenBSD/LibreSSL coverage proves replacement parity. |
| OpenSSL X.509 subject accessor | `X509_NAME_get_text_by_NID` warnings in runs `40411690766`, `40411695544` and `40411709057`, SHA `88ac1e9297e2`. | Replaced by the capability-aware `GetX509NameTextByNID` helper; historical warning resolved. |
| `DaemonInitPhase::DataStorage` omitted from test switch | `-Wswitch` in Linux and Windows runs `40504357198`, `40504365634`, `40532383635`, `40532395786` and `40594540028`, older source. | The current enum added `DataStorage` after those diagnostics; the regression switch now explicitly rolls back the phase and tests its LIFO position. Pending CI confirmation. |
| Unsigned Win32 countdown compared with zero | Successful MinGW CMake jobs inside run `39057882152`, job `117469523419`, SHA `2146ee127fbd59ab116bfcff84d44ab16db1a53e`; warning at old `Win32App.cpp:396`. | The same ineffective comparison remained in current code. Replaced with bounded modulo tick arithmetic and a portable regression for expiry and counter wrap. Pending Windows CI. |

Older logs also report unused helpers/captures and an unused HTTP reverse-match
helper. Keep these historical until each exact-SHA source comparison is
complete; do not count repeated inclusions as separate warnings. The newest
Linux/OpenBSD/MSYS2 builds stop at a shared test namespace error; their earlier
compiler output and successful sibling Fuzzing/container/static-musl builds
still expose the warning families above. No partial or failed job establishes
that skipped downstream targets are warning-free.

| Direct Asio address formatting (`strcat` linker warning) | OpenBSD run `41229377388`, `libi2pdclient.a(SOCKS.cpp)` referencing `boost::asio::detail::socket_ops::inet_ntop`; historical warning in `SSU2.cpp` and `SOCKS.cpp`. | `LogPrint` excludes Asio endpoint types and SOCKS uses `i2p::util::net::FormatAddress`; direct `to_string()` calls must be searched globally. Pending OpenBSD CI. |
| Windows core-side typed Error send | MSVC run `41229371203`, `test-privsep-windows-ipc` direction assertion. | `WindowsChannel::Send` already permitted `Error` from both directions; the frame-bound test was corrected to send requests from the core. Pending Windows CI. |

## Warning-policy status

`i2pd_warnings` currently uses GCC/Clang `-Wall -Wextra -Wpedantic` and MSVC
`/W4 /permissive-`. It previously disabled `-Wunused-parameter` and
`-Wuninitialized` across all non-MSVC targets; those broad suppressions have
been removed so newly exposed diagnostics can be addressed at their sources.
Format-security remains an explicit error under the existing hardening flags.
There is no general `-Werror` or MSVC `/WX` policy yet: recent CI contains
unresolved project and external warnings, so a global warnings-as-errors gate
would currently obscure classification by turning every warning into an
untriaged build failure. Reassess after a full matrix reports zero owned
warnings, then enable strict enforcement without applying it to third-party
headers.

## Third/fourth batch current warnings (`00929cd1`)

- **SOCKS Asio formatter:** OpenBSD run 41229377388 reported `strcat()` from
  `libi2pdclient.a(SOCKS.cpp)`'s Boost.Asio `inet_ntop`; two direct
  `address_v4/address_v6::to_string()` calls now use
  `i2p::util::net::FormatAddress`. Pending OpenBSD CI.
- **MSVC D9025 (`/DNDEBUG` overridden by `/UNDEBUG`):** intentional for the
  assert-based Windows test lane; not a source defect. The test target keeps
  assertions and documents the override.
- **Lintian `no-manual-page` for native tools:** observed in Debian run
  41229383879 for the fifteen tools. These are real documentation gaps, not
  suppressed: track them as packaging documentation debt and add man pages or
  an explicit release decision before declaring the packaging lane
  warning-free.
- **Static package changelog warnings:** `wrong-name-for-upstream-changelog`
  and `syntax-error-in-debian-changelog` come from shipping the repository
  `ChangeLog` in the standalone package. The static-package override now
  records this intentional upstream-changelog choice.
- **`shared-library-lacks-prerequisites` on the static binary:** the workflow
  verifies `statically linked`; the static-package override now records the
  self-contained-binary classification. Revisit if the artifact inspection
  shows a real missing dependency.
- **Autopkgtest `--force-yes` deprecation:** external tool output from the
  released autopkgtest, not a project source warning. Track the runner/tool
  upgrade rather than changing package behavior.

No current compiler warning is claimed fixed by CI until a new manual dispatch
reports it absent. Lintian and autopkgtest messages are kept in the packaging
category.

### CE-053 — Remaining MSVC narrowing/macro warnings

- **Run/job:** Windows 41229371203, MSVC job 124620132332.
- **Diagnostics:** `std::tuple<uint32_t,uint32_t,uint32_t>` initialized from
  `size_t` in `Torrents.cpp:3082`; `uint64_t` to `uint8_t` for
  `SetFilePriority`; `int64_t` to `long` in `tui/main.cpp`; `wchar_t` to
  `char` in `test-privsep-windows-ipc.cpp`; `WIN32_LEAN_AND_MEAN`/`NOMINMAX`
  redefinition in `test-tui-win32-pipe.cpp`.
- **Correction:** explicit bounded casts at the wire/test sites, `NarrowHex`
  for ASCII nonce hex, `long` for `time_t`, and macro guards.
- **State:** corrected by static analysis; Pending Windows CI.

## Batch `63c42ca4` (2026-10-31)

- **MSYS2 (`41232676139`):** the build completed and its log contains no
  warning from first-party C++ sources. That covers the GCC/Clang warning
  classes corrected in the `00929cd1` batch (tuple/narrowing conversions,
  macro redefinition, Asio formatter) on that lane.
- **Linux (`41232673150`):** every job stopped at CE-055, so the lanes after
  the failing test target were not compiled; a green warning summary cannot be
  claimed for them.
- **OpenBSD (`41232678782`):** stopped at the same error.
- No new warning class was observed in the inspected logs; this is a
  "nothing new observed" statement, not a warning-free proof.

## Batch `dc5540ae` (2026-11-01)

- `test-privsep-worker-identity.cpp` produced `-Wunused-parameter` (`argv0`,
  Linux) and `-Wunused-variable` (`buffer`, OpenBSD) because the platform
  branch that uses each was not the only place it existed. Both are fixed in
  CE-066; no suppression was added.
- The MSYS2 build log contains no first-party warning. Linux/OpenBSD did not
  reach the compiler for later targets (CE-066), so their warning summaries
  are not evidence.

## Batch `4e776a39` (2026-11-01)

No first-party compiler warning was observed: the Windows MSYS2 build is
clean and the Linux/OpenBSD/sanitizer lanes stopped at CE-069 before the
compiler could report later targets. This is not a warning-free proof for
those lanes.

## Preventive review of the uncommitted 2026-11-01 tree

No new first-party warning is known, but the audit found warning-adjacent
risks that a stricter lane would report: a missing direct `<chrono>` include
in `SSU2.cpp` (fixed), missing `<functional>` in `daemon/UPnP.cpp` and
`<sys/time.h>` in `tui/TuiClient.cpp` (fixed), a `-Wshadow` lambda parameter
in `Torrents.cpp::ParseTrackerResponse`, and `EAGAIN`/`EWOULDBLOCK` in
`daemon/TuiServer.cpp` (now reduced to `EAGAIN`; identical on Linux, only
`-Wlogical-op`). No suppression or
cast was added. The Windows `-W4` lane and the GCC/Clang `-Wall -Wextra
-Wpedantic` contract remain the evidence; nothing in this entry is compiled.

## Batch `4f76f65f` (2026-11-02)

### CW-010 — Android compiled out the only use of `isService`

- **Run/job:** Linux and Android `41359794983`, `android` job, before the
  CE-070 stop: `libi2pd/FS.cpp:124: warning: unused parameter 'isService'`.
- **Cause:** `DetectDataDir` guards the entire service branch with
  `#if !defined(ANDROID)`, so the parameter has no use in an Android build.
  The shared signature is required, and no suppression is appropriate.
- **Correction:** mark the parameter `[[maybe_unused]]` with the platform
  reason. The non-Android path still uses it.
- **Files:** `libi2pd/FS.cpp`.
- **State:** Corrected by static analysis; **Pending CI compilation**. This
  is a warning only: the tree has no `-Werror` (only
  `-Werror=format-security`), so it did not stop the build. A compiler
  stopped by CE-070 reported no later warnings, so Android targets after
  `FS.cpp` remain unverified.

### CW-011 — CMake package-consumer policy warnings

- **Evidence:** successful Linux workflow [41364861389](https://github.com/daviduhden/openi2pd/actions/runs/41364861389), install/consumer job; same policy warning also appears in Linux/OpenSSL 3/4 runs `41364855256` and `41364858202`, SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`.
- **Diagnostic:** project configure reports CMP0144 unset at `build/CMakeLists.txt:262`; the installed-package consumer reports CMP0144 and CMP0167 from `i2pdConfig.cmake`'s Boost dependency lookup.
- **Cause:** the project and exported dependency config do not select the relevant CMake policy behavior. The consumer still configures and builds successfully, so this is a developer warning, not a compiler failure.
- **Correction:** set CMP0144 when the project CMake supports it and scope CMP0144/CMP0167 selection to the installed package-config include so Boost discovery matches the project without changing the caller's surrounding policy state. The minimum CMake version remains 3.24.
- **State:** corrected by static analysis; the build-system static contract pins both policy guards. **Pending CI configure and installed-consumer validation** on the current tree.

### CW-012 — Android DSL option deprecation

- **Evidence:** Android [41364864089](https://github.com/daviduhden/openi2pd/actions/runs/41364864089), job `125022760915`, SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`.
- **Diagnostic:** `android.builtInKotlin=false` is deprecated under AGP 9.4.1. Javac failed later with CE-072; no Lint result exists.
- **Cause/state:** Gradle DSL deprecation, not a Java compiler warning. This option is pinned by two toolchain probes; verify behavior before removing it and update both probes together.

## Batch `56f17c0f` (2026-11-02)

GitHub API pagination returned 247 accessible runs across the retained
workflow history (160 failures, 60 cancellations, 27 successes), from
2026-10-17 through 2026-11-02. This is the accessible run count, not a claim
that every historical job log remains available. Current successful sibling
logs were inspected alongside failed jobs; local changes after the published
SHA remain unvalidated.

### CW-013 — MSVC deprecates `getenv` in shared test logging support

- **Evidence:** Windows MSVC run [41364870388](https://github.com/daviduhden/openi2pd/actions/runs/41364870388), job `125022780835`, SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`; the successful MSVC sibling [41325980409](https://github.com/daviduhden/openi2pd/actions/runs/41325980409), job `124905881821`, SHA `4e776a39ac8498faceda52d1337e16324ae535f4`, also reported it.
- **Diagnostic:** MSVC C4996 at `tests/log-support.cpp:80` for `std::getenv`, repeated while compiling each test executable that links this shared source.
- **Cause/search:** the test-only environment setting was read through the portable CRT spelling that MSVC marks deprecated. This helper is common to the C++ test targets, so one source warning fans out across the target matrix; no product call site is implicated.
- **Correction:** use `_dupenv_s` with `unique_ptr`/`free` ownership on Windows and retain `std::getenv` on POSIX. The selected value and default behavior are unchanged.
- **State:** Implemented / static; **Pending CI compilation** on MSVC. No local build or test was run.

### CW-014 — MSVC hardening option reports an unsupported implementation

- **Evidence:** Windows MSVC run [41364870388](https://github.com/daviduhden/openi2pd/actions/runs/41364870388), job `125022780835`, SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`.
- **Diagnostic:** CMake warns that `WITH_HARDENING` is not implemented for MSVC and asks for explicit MSVC linker flags; the workflow configures this option as ON.
- **Cause:** the Unix hardening flag set is not compatible with MSVC, and the Windows lane requested the option without an equivalent policy. This was a first-party build/security configuration warning, not a compiler diagnostic.
- **Correction:** the MSVC branch now adds `/GS`, `/sdl` and `/guard:cf` at compile time, `/guard:cf /DYNAMICBASE /NXCOMPAT` at link time, and `/HIGHENTROPYVA` for 64-bit targets. The compile-free build-system contract pins all three groups.
- **State:** Implemented / static; **Pending CI compilation** with MSVC 19.35+ and the Windows target matrix. This does not claim binary mitigation verification.

### CW-015 — Successful packaging logs still contain non-compiler warnings

- **Evidence:** successful Packaging [41364876230](https://github.com/daviduhden/openi2pd/actions/runs/41364876230) and Linux [41364861389](https://github.com/daviduhden/openi2pd/actions/runs/41364861389), SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`.
- **Diagnostics:** Lintian warns that installed tools lack manual pages and the upstream changelog filename is `ChangeLog.gz`; Debian DEP-8 emits deprecated `apt --force-yes`. GitHub action runtimes report Node 20 and transitive `punycode`/`url.parse` deprecations. The Linux sandbox reports Landlock ABI 8 where full network denial requires ABI 10.
- **Classification:** package-quality, test-command, action-runtime and runner-capability messages; none is a first-party compiler warning. Lintian findings remain package-quality follow-up; the Landlock result means that runner did not validate the full deny-network policy.
- **State:** external/tooling findings remain classified; package and sandbox coverage limits must remain visible in CI reports.

Successful Linux/packaging jobs also contain Node.js 20 action-runtime notices
and Node `punycode`/`url.parse()` deprecations from action tooling. They are
third-party/runtime notices, not first-party C++ warnings. Do not count them as
compiler-clean evidence or suppress them in project compiler flags.

## 2026-11-07 exact-run warning follow-up

All runs below use `14f224e6c7776619c13449759523a87298d4f63a`;
see the compilation inventory for exact job IDs and links.

- **CW-023:** Windows 42402984632 reports `NOMINMAX` redefinition in
  `tests/test-log-lifecycle.cpp`. Added an `#ifndef` guard; inspected the
  other 23 macro definitions for equivalent unguarded definitions.
  Implemented / static; Pending CI compilation.
- **CW-024:** OpenBSD 42402987408 reports a copied range-loop string in
  `tests/test-privsep-openbsd-policy.cpp`. Use a const reference without
  changing test semantics. Implemented / static; Pending CI compilation.
- **CW-003 follow-up:** Android 42402998875 has 19 Lint findings, including
  two `UseCompatTextViewDrawableXml` diagnostics in `fragment_logs.xml`.
  Converted the view to AppCompat with compat drawable attributes. The other
  17 findings (vector paths, ChromeOS ABI, nested weights and overdraw) remain
  open; no suppressions or unsupported ABI claims were introduced. Device
  validation was skipped. Pending CI tests.
- **CW-021 follow-up:** the previous Gradle wrapper warning is absent from
  the successful Android job; this is limited to that executed revision.
- **CW-022 follow-up:** packaging 42402990302 succeeds. Its exact uploaded
  Debian archive includes all 15 tool aliases, the shared manual and canonical
  changelog; uploaded `lintian.log` is empty. This validates that package lane,
  not unexecuted package variants. Sixteen debugedit unknown-DWARF diagnostics
  remain external (debugedit 1:5.0-5build2 / GCC 13.3).
- External action Node-runtime/deprecation notices, autopkgtest force-yes
  debt and Landlock ABI 8 versus runner ABI 10 coverage remain separately
  identified; a successful job does not close them.

## Follow-up on published `68c16e10`

Exact runs/jobs are tabulated in COMPILATION-ERRORS.md. CW-023 NOMINMAX and
CW-024 loop-copy diagnostics are absent from the reviewed new platform logs;
their earlier warnings remain historical evidence. Android 42414230020 has
zero errors and 17 Lint warnings: 12 VectorPath, two ChromeOsAbiSupport, one
NestedWeights and two Overdraw. The two compat-drawable warnings are absent.
Do not remove branded geometry, an inset/background owner or add an ABI
without the corresponding rendering/native artifact evidence. API 29 UI was
skipped, so these source suggestions are not device validation.

Packaging 42414221469 again emits 16 external debugedit unknown-DWARF
messages and an autopkgtest `--force-yes` deprecation. Gradle deprecation and
Node DEP0040/DEP0169/runtime notices remain tool/dependency debt. No warning
suppression was added. Concurrent action-version and container-image edits
by another session are preserved; this audit does not attribute or validate
those independent changes.

## 2026-11-08 — Successful siblings and instrumented dependency

The latest batch uses SHA `8ffd1ad8`; exact run/job links are in the error
inventory. OpenBSD and all four OpenSSL branch builds expose no new project
compiler warning in the reviewed logs. Android 42419370092 retains 17 Lint
warnings: 12 VectorPath, two ChromeOS ABI, one NestedWeights and two Overdraw.
The earlier compat drawable warnings remain absent; API 29 UI is skipped.
Packaging 42419362861 retains the 16 external debugedit DWARF diagnostics and
`--force-yes` debt. These are not first-party C++ compiler diagnostics.

### CW-025 — Clang predefined TSan macro redefined by OpenSSL

Instrumented run 42419378836 emits 18 warnings from
`include/internal/threads_common.h:17`: Clang 23 already defines
`__SANITIZE_THREAD__`, while OpenSSL 4.1.0 defines it empty again. The
subsequent successful 42422405960 still contains the warning because the
patch is not in its SHA. Apply only the matching guard hunk from
[OpenSSL f99bbcd5afff69840f2bfed92458cd5ac092cf91](https://github.com/openssl/openssl/commit/f99bbcd5afff69840f2bfed92458cd5ac092cf91)
to the pinned temporary source tree. Preserve the compiler's value and TSan
annotations, record the applied diff/hash, and keep unrelated upstream changes
out. No global installation or warning suppression is modified.
Implemented / static; Pending CI compilation for the patched library.

## 2026-11-08 — Shared MSVC assertion configuration

### CW-026 — Release assertions caused repeated D9025 command diagnostics

Windows run 42426220784, successful MSVC job 128564962837, SHA c115d386,
emits nine `D9025: overriding '/DNDEBUG' with '/UNDEBUG'` warnings. The
common test helper, libFuzzer targets and tools-getopt all used the same
command-macro override. The older classification as intentional records
historical intent; it does not resolve the warning under the clean-build goal.

The shared test assertion helper now force-includes a source header on MSVC
that undefines NDEBUG before including cassert. Other drivers retain -UNDEBUG.
No compiler diagnostic is disabled, and assertion operands must still execute
in Release. New test-release-assertions is registered in common CTest and the
selective MSVC build/expression. No PCH setup exists; introducing one requires
renewed force-include ordering review. Implemented / static; Pending CI
compilation and Pending CI tests for the changed configuration.

The exact OpenBSD, four OpenSSL lanes, sanitizer and focused crypto logs show
no new compiler warning in the reviewed output. CW-025's macro redefinition
is absent with the applied upstream guard. Android still emits 17 Lint
findings on c115d386; a local wide-layout measurement fix targets only one
NestedWeights finding. Twelve VectorPath, two ChromeOS ABI and two Overdraw
findings remain. Removing root paints would change the theme's color roles.
Debian retains 16 external debugedit diagnostics and deprecated --force-yes;
Gradle and runner capability notices remain separately classified debt.

## 2026-11-08 — c3f5df53 successful-build diagnostics

### CW-027 — Signed peer count compared with a size-derived expectation

OpenSSL 3 run [42431822974](https://github.com/daviduhden/openi2pd/actions/runs/42431822974),
GCC job 128582202338, and OpenSSL 4 run
[42431807205](https://github.com/daviduhden/openi2pd/actions/runs/42431807205),
GCC job 128582150723, emit `-Wsign-compare` at
`tests/test-torrents-verify-parity.cpp:679` on c3f5df53. GetNumPeers returns
int while a peer-byte-length quotient is size_t. Use std::cmp_equal instead
of narrowing either operand. Equivalent count/size comparisons and I2CP key
count types were inspected; no additional demonstrated instance required a
change. Existing parity tests retain their registration. Implemented / static;
Pending CI compilation and Pending CI tests. No diagnostic is suppressed.

### CW-028 — Optional Perl quality lane exposes unresolved profile debt

Validation run [42431903303](https://github.com/daviduhden/openi2pd/actions/runs/42431903303),
job 128582436852, SHA c3f5df53 passes 1230 Test::More assertions in seven
files, then Perl::Critic exits 2. The exact Critic step has 910 reported policy
occurrences across 23 families, including 662 extended-format regex findings,
46 complex regexes and 35 uninitialized localized variables. These are Perl
analyzer diagnostics, not C++ compiler errors or failed functional tests.

All 35 slurp scopes in 17 maintained scripts/test helpers now explicitly set
`local $/ = undef`, preserving whole-file reads and dynamic restoration.
Three diagnostic accumulators unpack arguments and explicitly return the
previous push count; two helper paths have explicit returns, and an unused
catalog hash is removed. Equivalent helper patterns were searched globally.
No /x modifier was added mechanically: literal spaces, hashes and captured
text need individual semantic review. No policy, severity or CI lane was
weakened. The remaining analyzer debt is Correction pending; the implemented
subset is Pending CI tests and has not been rescanned with Perl::Critic.

Android's exact latest Lint artifact reports zero errors and 16 warnings:
12 VectorPath, two ChromeOS ABI and two Overdraw. NestedWeights is absent
in this executed revision. This does not validate later local resource edits.
MSVC D9025 is absent in the latest reviewed job, which now executes the
assertion regression; its separate heap diagnostic still fails (RT-057).

### CW-029 — Successful runner tooling reports unavailable Landlock ABI

Successful Linux run [42431921178](https://github.com/daviduhden/openi2pd/actions/runs/42431921178),
consumer job 128582491902, and focused instrumented run
[42431861964](https://github.com/daviduhden/openi2pd/actions/runs/42431861964),
job 128582316585, report a runner/tool Landlock ABI 10 requirement versus
available ABI 8. Validation build jobs, including the successful fuzz lane,
also emit the notice. This is external runner/tool hardening coverage debt,
not a first-party compiler warning or proof of a daemon sandbox failure.
No global runner installation or suppression was changed. A compatible
runner/tool combination remains Pending; passing product tests do not close
this capability notice. Existing package and Android Lint debt stays open.

## 2026-11-08 — Warning review on 0b7f0ab4

Exact run/job metadata is in COMPILATION-ERRORS.md. Successful sibling jobs,
completed steps in canceled jobs and failed-job build prefixes were reviewed.
New actual configurations include GNU 16.2 / Clang 23.1.5 with OpenSSL 3.5.9
and 4.1.0 Release, OpenBSD Clang 22.1.6 / LibreSSL 4.4.0 Release and Android
Clang 21 / OpenSSL 3.6.5 Release. This is not explicit OpenSSL 4.0.x evidence.

CW-028 repeats in Validation 42440586281, job 128608768953: Test::More passes
1270 assertions across seven files, then Critic exits 2 with 896 occurrences
across 20 families. The prior 35 localized-initialization, three argument-
unpacking and unused-variable findings are absent. Extended-format regex
findings now number 690 as new checker code expanded the reviewed surface;
complex-regex and other analyzer debt remain open.

A bounded local continuation manually reviews 29 Javadoc regex operands,
using extended layout without changing captures or literal replacement
spaces. The new eight-assertion Javadoc corpus covers hashes, whitespace,
inline tags, generic/vararg declarations and negative diagnostics. It is wired
into CTest, syntax/Critic inventories and the manual Perl-quality lane.
No local Critic run or clean-analyzer claim is made. Remaining CW-028 debt is
Correction pending; this subset is Implemented / static, Pending CI tests.

ASN1_STRING_length / SSL_set1_host deprecation and missing mlkem.h diagnostics
in retained configure artifacts occur inside negative feature probes. They
are not new first-party translation-unit warnings. Successful Linux consumer
128608760333 still reports CW-029's external Landlock ABI 10 versus host ABI 8
capability gap. No runner policy or warning suppression was changed.

Android Lint/Java/APK steps were skipped after native/triplet failures, and
MSVC was canceled during compilation. Their earlier Lint, startup and heap
coverage debt remains unresolved; no clean result is inferred from absent
later output. The parity translation unit does compile in OpenSSL 3/4 GCC
jobs 128608740834/128608746972 without CW-027's repeated sign comparison.
That warning correction has executed compilation evidence on 0b7f0ab4;
CE-086 still prevents a successful whole build or parity link/test claim.

## 2026-11-08 — Successful-step warning review on `6390fdea`

The ten new full logs include successful siblings and successful build steps
inside failed jobs. No new first-party native compiler diagnostic or
sanitizer-report marker was found in the reviewed output. Expected negative
feature probes are not source warnings; failed CTest jobs are not clean
matrix results. Exact run/job references are in COMPILATION-ERRORS.md.

Android 42492811416, job 128768636472, still reports zero Lint errors and
16 warnings: twelve VectorPath, two ChromeOsAbiSupport and two Overdraw.
Both activity roots painted colorSurface over a theme window background.
The theme now owns colorSurface and phone/tablet roots are transparent;
Android 12 splash retains its distinct brand background. A prepared device
contract checks both night modes and both layout widths. Implemented /
static; Pending CI compilation and Pending CI tests. Existing executed
Lint output remains at sixteen until CI runs the correction.

The twelve long brand paths cannot be eliminated safely by optional
whitespace removal alone; lossless compaction still exceeds the reported
length threshold. Splitting contours can change fill/hole semantics, and
rasterization or redesign is not an accepted warning fix. The two ABI
warnings need a coherent multi-ABI artifact/dependency strategy, not removal
of ABI checks. Those fourteen findings remain Correction pending.

The same Gradle job repeats `android.builtInKotlin=false` deprecation three
times. The opt-out avoids the documented AGP/Kotlin task-creation failure for
Java 25 even without Kotlin sources. Removing it without a compatible
upstream toolchain would regress the build; no suppression was introduced.
The optional Perl quality job skips, so CW-028's unresolved Critic families
have no new validation. The eight-assertion Javadoc regression does execute
in ordinary CTest, which is separate from passing Perl::Critic.

Debian job 128768602097 succeeds and its Lintian log is empty; external
autopkgtest still emits deprecated `--force-yes`. Repository search found
no maintained invocation with that flag. MSYS2's package updater warns to
terminate other MSYS2 programs. Both are tooling/runner messages, not project
compiler warnings. Existing external and capability findings remain open.

## 70f66977 retrospective: blocked warning coverage

Ten additional runs bring the accessible inventory to 342 runs on 61 SHAs.
Successful sibling steps and full logs were inspected, including packaging,
documentation and agent knowledge. No new own-code compiler warning family
was identified in those logs. CE-088/089 prevent later native coverage;
this is not evidence of a warning-free matrix. Packaging run 42512607518
passes five jobs, with empty Lintian output; external autopkgtest
`--force-yes` deprecation remains historical debt. Earlier Android Lint and
optional quality-lane findings remain open.

## 9f2934f8 warning review

The accessible inventory is 352 runs on 62 SHAs: 222 failures, 64 successes
and 66 cancellations. All ten new full logs and successful sibling steps
were retrieved. No fresh own-code native compiler-warning family was found.
Android arm64 job 128929903685 succeeds with 14 Lint warnings: two
ChromeOsAbiSupport and twelve VectorPath findings; previous Overdraw
warnings are absent. Device job 128929904898 skips. External AGP built-in
Kotlin opt-out deprecation and autopkgtest --force-yes debt remain open.
Packaging's five jobs pass and exact-artifact lintian.log is empty. These
facts do not establish a globally clean warning matrix or eliminate skipped
quality/worker capability coverage.

## 80a487d5 successful-job warning review

History now contains 362 retained runs on 63 SHAs (223 failures, 73
successes, 66 cancellations), with fifteen workflow IDs and eighteen names.
All ten latest full logs, failed logs, metadata and artifact inventories
were retrieved. No fresh own-code native compiler-warning family or
sanitizer signature was identified in these logs.

Android job 128952775574 still reports zero Lint errors and fourteen
warnings (two ChromeOsAbiSupport, twelve VectorPath). Device 128952776731
and optional Critic 128952795496 skip. Packaging passes five jobs and its
exact Lintian file is empty; external autopkgtest --force-yes and MSYS2
updater diagnostics persist. No warning suppression or speculative vector
geometry change was introduced.

### CW-030: documentation coverage after opener-only changes (static)

HEAD fb974bbe changes 1,633 documentation openers from /** to /* across
219 files. This preserves executable tokens but removes Doxygen/Javadoc
recognition. Both parameter checkers harvest documentation blocks only;
Doxyfile disables undocumented-member warnings. Their pass can therefore
coexist with lost API coverage. No generator result at this SHA establishes
coverage. The user's existing style change is preserved; resolving the
coverage policy and checking generated API output remain Pending CI tests.

## d63b6b90: CW-030 becomes an observed Android Lint family

Inventory: 372 retained runs, 64 SHAs, fifteen workflow IDs/eighteen names;
229 failures, 77 successes, 66 cancellations. All ten latest full/failed
logs, metadata and artifact inventories were retrieved, including successful
siblings. No fresh own-code native compiler-warning or sanitizer signature
was identified in the executed configurations.

[Android 42667603361](https://github.com/daviduhden/openi2pd/actions/runs/42667603361),
job 129335343363, succeeds but both debug/release Lint XML report 141
warnings: 127 WrongCommentType, twelve VectorPath and two
ChromeOsAbiSupport. The 127 findings are ordinary comments containing
Javadoc links/block tags, across forty Java files. This is Android Lint,
not Checkstyle. Local correction restores only those 127 openers; all
Java prose, license headers and executable statements are preserved.
The source checker now rejects hidden tags on non-private APIs, with
positive legal/private/code-only comment controls. Implemented / static;
Pending CI tests and doclint. The fourteen other warnings remain open.

Source-documentation job 129335384749 passes, but does not establish native
API coverage after opener demotion. CW-030's C++ coverage remains separate
and unresolved; no broad rollback of the existing style change was made.
Android device 129335345378 skips. Packaging passes five jobs; external
updater/autopkgtest debt and optional analyzer coverage retain their scope.

## Revision 02901127: successful-run warning and coverage review

Historical metadata now totals 392 runs / 66 SHAs / 18 workflow names:
239 failure, 87 success, 66 cancelled. All ten new full logs, failed logs,
job metadata and artifact inventories were retrieved, including successful
sibling steps. Thirteen relevant archives were downloaded and indexed.
No project compiler diagnostic was found in reviewed latest build output.

Android run 42698984401, job 129438362009, passes 174 JVM tests; debug and
release Lint each report the same fourteen warnings: twelve VectorPath and
two ChromeOsAbiSupport. Vector paths contain 3445/3427/3591 characters in
four derived resources; spelling compression alone cannot meet the threshold.
Any optimization must preserve source geometry and even-odd holes. ChromeOS
coverage requires real x86_64 dependencies/builds, not just an ABI filter.
The builtInKotlin=false deprecation remains tied to the documented AGP Java
25 incompatibility. Removing that workaround without a supported toolchain
is not a fix. API 29 job 129438364608 is skipped.

Debian job 129438237508 in run 42698948530 emits deprecated --force-yes
during autopkgtest dependency installation. Repository-wide search finds no
use of that flag; classify it as autopkgtest/apt debt, not project compiler
output. Logs identify Ubuntu autopkgtest 5.55~24.04.1 but no exact upstream
source line. Lintian output is empty and the smoke test passes. Landlock
ABI 8 versus required 10 messages in eight Linux/fuzz/sanitizer jobs describe
runner coverage limits. MSYS updater and OpenBSD SSH notices are external.


### CW-033 — Request-ledger fixture shadowing (static)

Preventive review of unpublished `test-torrents-requests.cpp` identified an
observer argument hiding its constructor argument and a factory local hiding
a Fixture member. Renamed both and checked the piece index's representability
and range before its signed API conversion. This is a static warning risk,
not a diagnostic attributed to any remote run. The prepared MSVC target uses
the real request ledger; Pending CI compilation / Pending CI tests.


## 5fafdcf1 warning review

Full successful and failed job logs were retrieved for all ten workflows.
No new own compiler-warning family was observed before CE-088 stopped native
compilation; later units and tests cannot be called warning-free. Successful
packaging and source-documentation jobs supply only their executed scopes.
External Landlock ABI 8 versus required 10 and MSYS2 process advice recur.
Missing report/artifact warnings follow early build failure. Historical
ChromeOS/Kotlin warnings remain unverified because Android's later phases
were skipped; Perl quality was skipped, retaining 932 Critic findings and
11 OpenBSD ShellCheck diagnostics. Exact runs/jobs are linked in
[the current run table](COMPILATION-ERRORS.md#ce-088-recurrence-at-5fafdcf1-disposable-proxy-timers).

## c9e81108 warning review

No new first-party native compiler warning was identified in the batch.
Android run 44757371046, job 136360539543, retains two ChromeOS ABI warnings
per variant. Debian DEP8 retains the external apt force-yes deprecation.

## a5ebd51d successful-job diagnostics

CW-A5-01: [Android arm64 job 136889600811](https://github.com/daviduhden/openi2pd/actions/runs/44918640081/job/136889600811)
on `a5ebd51de0aedb04c0b3335a196a1af3502d987b` reported two
`Missing x86_64 ABI support for ChromeOS [ChromeOsAbiSupport]` warnings
(`android/app/build.gradle:89,109`). The production lane targets arm64
and the opt-in emulator lane uses x86_64. The same successful job emitted
`The option setting 'android.builtInKotlin=false' is deprecated.` and the
aggregate Gradle 10 incompatibility notice. Retain the Java 25 workaround
and collect detailed warnings across both Android jobs using
`--warning-mode all`. Pending CI evidence for attribution.

No first-party C++ compiler warning was found in the recovered batch logs.
Homebrew reported Landlock ABI 8 below its required ABI 10. MSYS2 reported
an installer notice about terminating other programs. The OpenBSD VM
reported SSH known-hosts setup messages. These are environment notices;
check sandbox coverage independently of successful compilation.

## 7f563d3a warning follow-up

CW-A5-01 recurred on [Android arm64](https://github.com/daviduhden/openi2pd/actions/runs/44923749708/job/136905201907):
both Lint variants reported ChromeOsAbiSupport, and Gradle again reported
the built-in Kotlin workaround and Gradle 10 deprecation summary.
Detailed warning mode was only in the local tree. Homebrew Landlock ABI
notices recurred on Linux. No own native compiler warning was identified
in the recovered logs. Windows and Android runtime evidence is tracked
separately.

## 36ae883e Gradle deprecation attribution

CW-36-01. [Android arm64 job](https://github.com/daviduhden/openi2pd/actions/runs/44927502281/job/136916729528)
on `36ae883e` exposed 11 distinct first-party Groovy DSL properties using
deprecated generated assignment syntax. `android/app/build.gradle` now
uses explicit assignments and the Java 25 config guard checks those
spellings. The remaining Gradle 11 Configuration.setVisible warning has
no matching call in maintained Gradle source. Kotlin opt-out and arm64
ChromeOS ABI warnings also persist. Pending CI tests.

## 38a3debd warning follow-up

CW-36-01's 11 Groovy property-assignment diagnostics were absent in the
successful Android arm64 job. The Kotlin opt-out, Configuration.setVisible
and ChromeOS ABI notices remain. Linux dependency setup repeated the
Homebrew Landlock capability warning. No native compiler warning was
identified in the latest logs.
[Android arm64 job](https://github.com/daviduhden/openi2pd/actions/runs/44930404273/job/136925561650)

## 076ddcb7 compatibility warnings

CW-076-01. [GCC 13 job 136983194711](https://github.com/daviduhden/openi2pd/actions/runs/44949202640/job/136983194711)
reported CMP0057 unset at tools/test-tools-inventory.cmake:76. See
TF-076-02 for the failed check and portable source correction. The
Android arm64 Kotlin opt-out/ChromeOS notices persist. The UI job
reported Java Unsafe use inside third-party protobuf-java 3.25.5.
The warning does not identify the instrumentation stall.

## 48680786 warning review

Full native build logs in the [exact run matrix](TEST-FAILURES.md#48680786-manual-batch)
provide no new first-party compiler or linker warning matching the
reviewed diagnostic forms. This is scoped to the jobs and flags in that batch.
Android Lint reported `ChromeOsAbiSupport` on the arm64 Gradle variants.
The API 29 job uses an x86_64 emulator build, which does not establish
x86_64 production APK coverage.
[Android arm64 job](https://github.com/daviduhden/openi2pd/actions/runs/44999485666/job/137137652257)

The MSYS2 update issued its restart warning and a Windows diagnostic reported
an unverified executable checksum. These are tool diagnostics. OpenBSD's
root suite emitted the disposable account's missing-home warning, and SSH
emitted guest host-key registration notices.
[Windows](https://github.com/daviduhden/openi2pd/actions/runs/44999485726)
[OpenBSD](https://github.com/daviduhden/openi2pd/actions/runs/44999485867)

The local OpenBSD credential fixture now assigns the existing system
`/var/empty` as the disposable user's non-writable home and checks it
as that user before CTest. This removes the missing-home cause without
creating another directory or broadening write authority. Pending CI tests.

Android toolchain output also notes the AGP built-in Kotlin opt-out
and a transitive protobuf 3.25.5 Unsafe deprecation. The Java 25 source
target and AGP workaround stay in place. Recheck them against the AGP
classpath when its toolchain advances.

## 029ffd46 warning review

The Android arm64 Lint report retains the two `ChromeOsAbiSupport`
warnings because the production variants still select arm64. The AGP
`android.builtInKotlin=false` deprecation and Android SDK manifest waits
are separate toolchain diagnostics. Keep the Java 25 and supported ABI
requirements explicit while investigating them.
[Android run](https://github.com/daviduhden/openi2pd/actions/runs/45487509934)

The optional Perl job stopped at Test::More and did not run Perl::Critic.
Carry the previous lint findings forward until their profile executes.
[Validation run](https://github.com/daviduhden/openi2pd/actions/runs/45487510039)

**CW-029-01.** The successful Debian job reported sixteen
`debugedit: Unknown DWARF DW_FORM_0x1f20/0x1f21` diagnostics during
`dh_strip`, after `dh_dwz`. Artifact 14965597841 records debugedit
1:5.0-5build2, dwz 0.15-1build6 and debhelper 13.14.1ubuntu5. The forms
are GNU alternate-reference and alternate-string entries emitted in
DWZ multifile processing. The normal packages passed their checks.
The artifact contains no debug-symbol package to establish the effect
on its contents. Track the packaging-tool interaction separately.
[Debian job](https://github.com/daviduhden/openi2pd/actions/runs/45487509869/job/138776710975)
[elfutils DWARF extension registry](https://sourceware.org/elfutils/DwarfExtensions)

## 652024d2 warning review

The Android arm64 variants still report two ChromeOsAbiSupport
diagnostics because the APK coverage is arm64. AGP's built-in Kotlin
opt-out deprecation and protobuf's use of Unsafe appear in tool output.
The native log scan found no new first-party compile warning. MSYS2
emitted its updater diagnostic. The Debian debugedit issue CW-029-01
recurs after dwz, although ordinary package checks passed.
[Exact run matrix](TEST-FAILURES.md#652024d2-manual-batch)

Artifact 15043457584 retains the Debian `.changes` manifest. It lists
both generated debug packages (daemon 108621534 bytes, TUI 2113264 bytes).
The previous artifact excluded those archives. The local workflow now
retains the build transcript and uploads the debug packages with SHA-256
checksums separately. Successful builds require nonempty debug evidence.
The compatibility of the packaged debug information remains pending.
[Debian workflow run](https://github.com/daviduhden/openi2pd/actions/runs/45654904135)
[DWZ alternate debug formats](https://sourceware.org/elfutils/DwarfExtensions)

## aa78fa46 warning review

The published native build logs carry no new matching first-party
compiler warning. The MSYS2 updater and provider runner still report
tool diagnostics. Android arm64 continues to emit ChromeOsAbiSupport.
The AGP built-in Kotlin opt-out, Gradle configuration visibility
deprecation and protobuf Unsafe warning remain build-tool diagnostics.
[Android job](https://github.com/daviduhden/openi2pd/actions/runs/45662813093/job/139376892795)

CW-029-01 repeated with sixteen debugedit warnings after DWZ. Successful
Debian job 139376889668 now retains both .ddeb archives and checksums
in artifact 15046948432. Standard packages and lintian checks passed.
[Debian job](https://github.com/daviduhden/openi2pd/actions/runs/45662812845/job/139376889668)

Both debug archive checksums matched. Inspection found a shared DWZ
file and sixteen build-ID files in the daemon archive. The TUI archive
contains one build-ID file and no shared DWZ file. Only the daemon
package emitted the warnings. The local Debian override uses
`dh_dwz --no-dwz-multifile` to retain per-image optimization and debug
splitting while avoiding the rejected GNU alternate forms. Manual CI
requires both debug packages and fails on the previously observed
diagnostic. Losing cross-image deduplication can increase archive size.
Pending CI tests.
[Debhelper dh_dwz manual](https://manpages.debian.org/bookworm/debhelper/dh_dwz.1.en.html)
[GNU DWARF alternate forms](https://sourceware.org/elfutils/DwarfExtensions)

## 58652c91 warning follow-up

**CW-586-01.** The successful arm64 Android job repeats
`ChromeOsAbiSupport` at `android/app/build.gradle:88` and `:108`.
This reports the arm64 publication ABI selection. The separate x86_64
emulator build does not give the published APK x86_64 coverage. The AGP
built-in Kotlin opt-out and protobuf-java 3.25.5 Unsafe notices remain
toolchain diagnostics. No warning suppression was added.
[Android arm64 job](https://github.com/daviduhden/openi2pd/actions/runs/45671626049/job/139408138095)

**CW-586-02.** Successful Linux jobs report the runner's Landlock ABI 8
and partial network restrictions. OpenBSD logs SSH host enrollment and
MSYS2 reports package-manager process shutdown. These identify runner
capabilities or tooling, separately from first-party compiler warnings.

## 2d04e42e warning follow-up

**CW-2D04-01.** Windows compiled manual emitted mandoc warnings
`blank line in fill mode, using .sp` and `new sentence, new line` at
`source-i2pd-tui.1:8:1` and `:58:48`. Artifact 15054766851 retains the
diagnostics. Removed the same preamble blank line in `i2pd-tui.1`,
`i2pd.1` and `i2pdctl.1`, and split the sentence at its existing stop.
All four canonical pages were checked for matching patterns. Retained
fatal mandoc diagnostics. HHC and CHM verification remain pending CI.
[Windows run](https://github.com/daviduhden/openi2pd/actions/runs/45681532960)

The published arm64 lint and AGP/protobuf notices recur (CW-586-01).
Runner Landlock capability notices recur (CW-586-02). The reviewed
native logs showed no new first-party compiler warning.

## CW-49AE-01 — Tools manual ordering

The [compiled manual job](https://github.com/daviduhden/openi2pd/actions/runs/45688629580/job/139467831042)
at `49aee384ffa934cf6e620fb1b83f2facce627053` retained both warnings in
`windows-manual-evidence/manual-evidence/build.txt`. Cygwin mandoc reported
`Sh FILES` out of conventional order at line 270 and `i2pd-tui after
i2pdctl` at line 280 of the staged tools page. The canonical source is
`man/openi2pd-tools.1`. Keep the strict warning threshold and rerun the
manual target through HHC and archive verification.

### CW-49AE-02 — Historical Windows channel initializer ordering

The [MSYS2 build](https://github.com/daviduhden/openi2pd/actions/runs/40389743711/job/121807307977)
on `b9cbdaa8abea9d7efa511aa02b90c7e8ef06869a` reported
`-Wreorder-ctor` for the move constructor initializing `m_ReadBuffer`
ahead of `m_Role` in its list. Revision `b6d93f8e` aligned the list
with the member declarations in WindowsIpc.h. The current MSYS2 build
passed without that diagnostic. CW-019 covers a separate logger case.

## Android toolchain follow-up at 49aee384

The [Android job](https://github.com/daviduhden/openi2pd/actions/runs/45688629426)
still reports two ChromeOsAbiSupport warnings for the release ABI selection,
the AGP built-in Kotlin opt-out deprecation and protobuf 3.25.5 Unsafe use.
The x86_64 emulator job covers its own build variant.

Protobuf upstream distinguishes standard generated Java code from
Lite paths in its Unsafe migration. Confirm the Gradle tool dependency
that resolves 3.25.5 before overriding any classpath. [Upstream tracking](https://github.com/protocolbuffers/protobuf/issues/20760)

The local Java-only module uses `enableKotlin = false` and removes the
deprecated global flag. The setter exists in the pinned AGP 9.4.1 API.
Confirm class-file target 69, dexing and warning removal on the next
Android build. [Android Gradle plugin migration timeline](https://developer.android.com/build/releases/gradle-plugin-roadmap)

## CW-FFC9-01 — Android host-tool deprecations and ABI lint

On `ffc93c2e` the [API 29 job](https://github.com/daviduhden/openi2pd/actions/runs/45706593762/job/139530053208)
reports Gradle 9.8.1's deprecation of Configuration.setVisible(boolean)
from AGP's built-in Kotlin services. The project-wide Kotlin opt-out
warning no longer appears. Gradle schedules the API's removal for 11.
Track the plugin's migration before switching Gradle major versions.
[Gradle migration guide](https://docs.gradle.org/9.8.1/userguide/upgrading_version_9.html#deprecate-visible-property)

The release ABI selection still produces ChromeOsAbiSupport in debug
and release lint at app/build.gradle:89 and :109. The x86_64 emulator
build is separate. Host instrumentation still uses protobuf's deprecated
Unsafe path; changing app runtime dependencies would not address the
host classpath. [Protobuf upstream issue](https://github.com/protocolbuffers/protobuf/issues/20760)

Windows debugger output also contains a module checksum lookup warning.
The CHM artifact digest and HHC verification are separate evidence.
No new project native compiler warning was identified in the batch.

## CW-ED77-01 Debian service fields

[Debian packages, job 156434371179](https://github.com/daviduhden/openi2pd/actions/runs/50696179559/job/156434371179)
succeeded at ed775217f2dfea7fa13151f92b79c971a3f29aec. GCC 15 emitted
two `-Wstringop-overflow` diagnostics in char_traits after inlining
BuildServices at daemon/TuiServerCommon.cpp:609-616. Both stem from
resizing and returning a string by value. No runtime overwrite was
observed. Bound the view before allocation in both TUI and JNI.
The TUI regression covers separators and split UTF-8. Pending CI.

## External Java interoperability diagnostics on ad573228

[Linux job 156447586636](https://github.com/daviduhden/openi2pd/actions/runs/50698197577/job/156447586636)
emitted javac dep-ann warnings at MLKEMPrivateKeyParameters.java:122
and MLKEMGenerator.java:34 inside the upstream Bouncy Castle sources.
JDK 25 also warned about System.loadLibrary in the upstream CPUID
class. The native peer adapter emitted no observed compiler warning.
Keep the reference unchanged. Recheck upstream on the next pin.

### CW-C716-01 — TUI metric mask width

[Windows MSVC 156458556643](https://github.com/daviduhden/openi2pd/actions/runs/50701411394/job/156458556643)
at c7168832f5ea32f941e74f392b13c0a3b87372e5, tui/main.cpp 4347 and
4364. C4334 caused C2220. Both ToU64 consumers need 64-bit masks
before shifting. The producer uses unsigned flags throughout.
C2664 at 5657 and 5734 is the separate CE-C716-02 prompt issue.
The compiled manual passed. MSYS2 stopped earlier at CE-38B7-01.

### CW-0A7C-01 — generated Debian pre-dependencies

Packaging 50710583344, job 156479938653 at 0a7c0695. Lintian warned
on postinst:135 and prerm:10. The uploaded i2pd_2.61.0-5_amd64.deb
control archive contains both generated invoke-rc.d calls with
--skip-systemd-native and no Pre-Depends field. Debhelper
13.31ubuntu1 left the existing substitution empty. Preserve that
substitution and require init-system-helpers explicitly. Inspect the
built package field in CI. The same two warnings occurred in 50696179559,
50698207867, 50699951021, 50704366865, 50706115406 and 50708157426.
This is package metadata, separate from compiler diagnostics.

### CW-7769-01 — Windows manual

Run 50713835239 at 7769da7a, job 156492370391. Cygwin mandoc
1.14.6-1 stopped on source-i2pd-tui.1:65:30 before CHM generation.
Artifact 17402290257 confirms the dashboard text from c68b8ca4 put
two sentences on one source line. Split them in man/i2pd-tui.1 and
guard prose in all 19 manual pages in build-system-static. Leave
the mandoc warning threshold and roff control lines intact.

### CW-7769-02 — TLS ticket warning in successful jobs

The same ClientContext.cpp:713 diagnostic as CE-7769-01 appeared
with GCC 13 in 50713828373 job 156490220419 and GCC 15 in
50713842096 jobs 156490375342, 156490375420 and 156490375542.
All four jobs succeeded on 7769da7a. Compare them to 5949ae4b
or a descendant before claiming a clean build. The DEP-8
force-yes warning comes from the packaging toolchain.

### CW-D272-01 — Android display formatting and library versions

Android 50729304841 on d2720725, job 156539284691. Each Lint
variant reported eleven warnings. AboutFragment:84 concatenated a
summary. NetworkFragment:137 and TorrentsFragment:1577 prefilled
decimal editors with display-independent digits. The editors require
ASCII input. strings.xml:478 formatted two independent byte counts
with one unit spelling. Line 556 retained address_book_replaced after
the action changed. Commit 93c6c1fa uses a positional resource,
explicit root-locale input formatting and localized exact byte values,
and removes the unused label in all four catalogs.

The other six were four library update notices and two ABI warnings
on the arm64-only artifact. The x86_64 emulator uses its own native
prefix. Keep that coverage separate from the ABIs shipped in an APK.
Commit 96e77d70 updates AndroidX Core, Activity, Fragment and ZXing.
The tagged Apache license asset is unchanged. The Gradle protobuf
UnsafeUtil warning originates in the toolchain.

Android 50732314092 on 10968cb9, job 156553204529, passed the locale
regression. Both uploaded Lint reports have zero errors and only
ChromeOsAbiSupport at build.gradle lines 89 and 109. The Gradle
protobuf warning remains. No detector was disabled.

### CW-4951-01 — ElGamal session overrides

Manual crypto TSan run 50798199581, job 156765335142, commit
49515aaa167063b25b7980e02e93ecc800e5280f passed the focused test.
Clang reported inconsistent missing overrides in Garlic.h at 388,
390 and 425. Marking the wrapping method exposed three implicit
overrides in the same class. The repeated reports share that header.
Declare the overrides explicitly and retain the virtual signatures.
Pending CI compilation with warnings as errors.

## CW-E144 - Android Lint

On e144e43a2d7869eeb8be366215cd1cf5a736fef9, 50808759448 job
156801173087 failed Lint at AddressBookFragment.java:603. The content
capture method and its field require API 30. Keep the existing secure
window on API 29. Also address the tracker tier default formatting,
the unused edit label and the count-dependent English piece label
with a dashboard heading before the fraction. No Lint baseline change.

### CW-A696-01

CE-A696-02 is an exhaustive switch warning promoted to an error on
the strict Linux matrix. Repair both missing cases in the fixture.
Android emulator output about unmapping a protected range on
50819346740/156840895082 is separate from the javac failure.

The successful Clang 17 distribution job 50819341276/156837517571
also emitted CW-A696-01. It reached 286 tests with eight initial
capability skips and passed the eight-test follow-up.

## CW-1D89 / BUILD-039

On the revision and jobs listed under [BUILD-039](COMPILATION-ERRORS.md),
Clang reported inconsistent missing overrides at SAM.h lines 1582 and
1583. Mark the destination hooks and corresponding single and master
session overrides explicitly. GCC in musl and container builds reported
an enum and byte conditional at I2CP.cpp line 3049. The initialized
authType already defaults to eI2CPBlindingAuthNone on lookup miss.
Both corrections await CI.

Successful Java interoperability jobs 157998740110 and 157998740164
reported upstream MLKEM annotation, UPnP finalizer and CPUID native
access warnings and disabled NTP. Keep those upstream diagnostics
visible. Runner Landlock ABI 8 coverage, MSYS2 package notices and
absent downstream artifacts are separate from compiler warnings.

## CW-CB8C on cb8c329087afc5b1e6d8fd4dc4477a1c08b93544

Linux 51162557113 exposed two first-party warnings before CE-CB8C-01.

- GCC 13 job 158011360300 reported possible uninitialized shared
  ownership in shared_ptr_base.h while assigning the expected result
  initialized at SAM.cpp line 1168. Construct the actual result once
  inside the exception boundary. The warning alone does not establish
  an invalid memory access.
- Reduced job 158011360507 reported unused makeQuery at
  TuiServerCommon.cpp line 2084. Compile it under the same torrent
  feature guard as its callers and share the response size check.

Pending CI compilation. Keep the external notices visible. Android
51162574397 reaches Configuration.setVisible through Android Gradle
Plugin internals and reports a Vulkan unmap warning on emulator exit.
Debian DEP-8 job 158011481270 in successful 51162592439 reports
deprecated --force-yes outside the maintained commands. Java jobs
158011360218 and 158011360444 still show the upstream annotation,
finalizer, native access and NTP notices from CW-1D89. Runner ABI 8
limits Landlock coverage and MSYS2 emits package update notices.

## CW-1383 on 138364f51

[Android job 158033442276](https://github.com/daviduhden/openi2pd/actions/runs/51168935674/job/158033442276)
reported four Spanish MissingQuantity warnings in logs_summary,
torrent_session_count, torrent_count and runtime_admin_reseed_status.
The current Lint requires many. Update both Perl fixture generators
and retain the unsupported-category control with few. The earlier
SAM and reduced TUI diagnostics did not recur in the available logs.
See [external notices](../build-regressions/BUILD-REGRESSIONS.md). Pending CI tests.

## CW-4984 warnings on 4984bc2bf and static follow-up

Confirmed by CI on the observed revision; corrections await manual CI.

- CW-4984-01 (GCC 13 floor). `libi2pd/NTCP2.h:340` emitted
  `-Warray-bounds` while inlining `NTCP2BlockReader::Next()` for a
  two-byte fixture. The subtraction-based check could also underflow
  for an inconsistent cursor. Check `m_Payload.size()` before
  subtracting the header width and read through a bounded `.first<3>()`
  subspan. The nonzero-cursor regression in
  `tests/test-ntcp2-session-confirmed-payload.cpp` covers a short
  suffix after a complete Options block.
- CW-4984-02 (MSVC /WX C4456). `libi2pd/TuiProtocol.h:2292,2313`
  shadowed `separator`/`id`; renamed as recorded in CE-4984-05.
- CW-4984-03 (GCC OpenSSL 4 `-Werror=array-bounds`).
  `tests/test-leaseset2-java213-regression.cpp:257,302`; see
  CE-4984-04.
- CW-4984-04 (hex escape sequence out of range).
  `tests/test-torrents-comments.cpp:576,635`; split the adjacent
  string literals as recorded in CE-4984-03.
- External tooling notices remain distinct: Landlock ABI 8 versus 10
  on the runner, MSYS2 package advisories and Android Gradle/Lint
  dependency notices are not project compiler warnings. No suppression
  flag was added.

## CW-DEC24 - Current confirmed warnings on 79cf34a95

The complete default manual matrix on `79cf34a95` passed on
2026-12-24, but successful native, sanitizer, distribution and
packaging jobs still emitted first-party warnings. The default matrix
did not enable the manual `warnings_as_errors` strict-warning input, so
a green run is not a warning-free build. The B1/B2/B5/B7/B10 source
corrections listed below are Implemented / static, Pending CI
compilation and Pending CI tests; they are not validated by this
matrix.

Evidence runs on `79cf34a95`: Linux `51612661346`; Linux OpenSSL 3.x
`51612666995` (GCC job 159528555458, Clang 159528555847); Linux
OpenSSL 4.x `51612672699` (GCC 159528579377, Clang 159528579805);
OpenBSD `51612678445` (job 159528594753); Windows `51612683882`
(MSYS2 job 159529290809, MSVC and manual jobs); Android `51612689906`
(job 159528634406); Validation `51612695801` (ASan+UBSan
159528653520, fuzz 159528653552, UBSan 159528653635, TSan
159528653754); Packaging `51612650351` (service-install 159528505139,
container 159528505688, service-contracts 159528505788, static-musl
159528505834, Debian 159528505848); Debian derivatives `51612707008`;
Arch/Artix `51612639313`; Fedora `51612645099`; and Homebrew
`51614061005`.

- **CW-DEC24-01 - `Timestamp.cpp:46` unused function.** GCC and Clang
  emit `-Wunused-function` and MSVC C4505 for
  `i2p::util::GetLocalSecondsSinceEpoch` (the function has no caller).
  Observed in all native lanes on `79cf34a95`, including Linux GCC,
  Clang and reduced/no-torrent builds, both OpenSSL branches, OpenBSD,
  Android JNI builds, Windows MSYS2 and MSVC, Debian, Fedora, Arch/Artix,
  container and static-musl builds, and again in Packaging run
  `51635681118` on `baefe79ca` (job 159605670724 Debian and the
  container/static-musl jobs). B1 removes the unreferenced helper;
  Implemented / static, Pending CI compilation. No warning suppression.
- **CW-DEC24-02 - `SAM.cpp:234/1855` unused `ignored`.** Clang emits
  `-Wunused-variable` for the local `boost::system::error_code ignored`
  left after timer/resolver `cancel()` no longer takes an error-code
  argument. Observed in Clang OpenSSL 3.x/4.x jobs 159528555847 and
  159528579805, OpenBSD 159528594753, Android 159528634406, Windows
  MSYS2 159529290809, sanitizer/TSan 159528653754 and fuzz
  159528653552. B7 removes both locals; Implemented / static, Pending CI
  compilation.
- **CW-DEC24-03 - `I2CP.cpp:3116` enum/uint8 conditional.** GCC emits
  `-Wextra` "enumerated and non-enumerated type in conditional
  expression" at the assignment/lookup conditional. Observed in GCC
  OpenSSL 3.x/4.x jobs 159528555458 and 159528579377, Debian
  159528505848, container 159528505688, static-musl 159528505834,
  Fedora 44/45/Rawhide jobs 159529601557, 159529601254 and
  159529602091, and the Arch/Artix jobs. B2 makes the enum/byte
  conversion explicit; Implemented / static, Pending CI compilation.
- **CW-DEC24-04 - `test-rsa-identity.cpp:89/158` GCC 15/16
  `-Warray-bounds`.** GCC 15 (Ubuntu reduced job 159143091948 in run
  `51496041346`) and GCC 16 (Homebrew OpenSSL 4 job 159149451272 in
  run `51496049300`, OpenSSL 3 job 159153021976 in run `51496045245`,
  and Fedora 44 job 159529601557) report `-Warray-bounds` from the inlined libstdc++
  `stl_uninitialized.h` range insert/memcpy path for the digest
  `std::vector` insert. B1 builds the exact-size vector and copies with
  bounds-checked `memcpy` instead of range insert; Implemented /
  static, Pending CI compilation and tests.
- **CW-DEC24-05 - Android Lint `InconsistentLayout`.** Android run
  `51612689906`, job 159528634406 reports
  `layout-w600dp/activity_main.xml:108` `nav_rail_divider` missing from
  the `layout` configuration (`InconsistentLayout`). B1 marks the
  layout-only divider with `tools:ignore="InconsistentLayout"`; the
  warning remains visible until fresh Android CI. Other Lint/DEX gates
  passed the same run.
- **CW-DEC24-06 - Packaging, Lintian, rpmlint, namcap and toolchain
  diagnostics classification.** These are not project compiler
  warnings and were not suppressed:
  - Fedora `51612645099` rpmlint reports 7/8 warnings on 44/45/Rawhide:
    `tmpfile-not-in-filelist` for `/var/lib/i2pd`, `/run/i2pd` and
    `/var/log/i2pd`; `specfile-warning` for the container locale; and
    four `i2pd-selinux` `dangerous-command-in-%*` warnings. Packaging
    status is Pending P1/docs reconciliation, not a code-compiler
    warning.
  - Arch/Artix `51612639313` namcap reports empty
    `usr/src/debug/.../cmake-build` and `usr/share/doc/i2pd/.agents/audits/feature-parity/
    data` directories, `$srcdir` references, uninstalled `perl`/`sh`
    shell dependencies, optional-dependency warnings and the recorded
    `openi2pd-tui E: Dependency hicolor-icon-theme` diagnostic. The
    helper classifies the E line separately; no blanket namcap pass is
    claimed.
  - Debian/derivatives `51612650351`/`51612707008` emit Lintian
    `custom-compression-in-debian-rules`, `missing-license-paragraph-
    in-dep5-copyright apache-2.0`,
    `unnecessary-testsuite-autopkgtest-field`, `no-nmu-in-changelog`,
    `source-nmu-has-incorrect-version-number` and
    `debian-news-entry-has-unknown-version` warnings, plus
    `dpkg-shlibdeps: warning: diversions involved` and the DEV-8
    `--force-yes` deprecation in Debian stable. These are packaging
    debt tracked for P1, not compiler warnings.
  - Runner/toolchain notices: Landlock ABI 10 required, found ABI 8
    (network restrictions remain partial); Gradle 9.9.4
    `Configuration.setVisible(boolean)` deprecation reached through
    Android Gradle Plugin internals (recurring from earlier Android
    jobs); protobuf/UnsafeUtil and AGP/Gradle dependency notices; and
    expected CMake negative probes such as
    `I2PD_HAVE_OPENSSL_MLKEM_H - Failed` and OpenSSL 3.0/LibreSSL
    `I2PD_HAVE_SSL_SET1_DNSNAME - Failed`. Negative probes select
    compile-time fallbacks and are not failed project features.

Historical items remain distinct: the Windows MSVC/Clang
`TorrentsTunnel.cpp:5792 missing-field-initializers` warning on
`9c136ecb7` (OpenBSD run `51491340019`) was resolved by `d6152fb14`,
which initializes the queued datagram-tracker request; later
`79cf34a95` builds do not show it. Gradle 9.9.4
`Configuration.setVisible(boolean)` recurrence on `79cf34a95` is an
external toolchain notice and stays visible; no flag or detector was
disabled. The formerly reported `GCC array-bounds` on
`tests/test-leaseset2-java213-regression.cpp` is a historical
`4984bc2bf` entry, not a current `79cf34a95` warning.


## January 2, 2027 — OpenI2Pd 4.3.1 candidate warning review

Linux run `53275594792` on `54e3c4da9e11390462d67637db7bf93804b31e17`
reported one first-party compiler warning in the GCC 13 floor job
`164986190726`: `irc/Otr.cpp:442:67: warning: ignoring attributes on
template argument 'int (*)(FILE*)' [-Wignored-attributes]` from
`std::unique_ptr<std::FILE, decltype (&std::fclose)>`. Replacing it with
the local `FileCloser` deleter removes the warning without a suppression
flag (REG-0515). The Linux OpenSSL 3.x/4.x runs and the available
validation logs contained no first-party compiler warning; `javac`
deprecation/dep-ann notices from pinned I2P Java 2.14.1, Homebrew runner
Landlock ABI 8 notices and test-only diagnostics are external/toolchain
notices recorded separately. No local compile, test or validator ran at
that review point; the final published confirmation below supersedes the
provisional instruction to inspect the next exact-SHA logs.

Final published 4.3.1 confirmation: the fresh Linux run `53285016033` on
`ee73c813d375ebc586ac343dd6498cc00b90d658` passed all jobs after the earlier
transient `53280173572` I2PSnark recheck timeout, and Validation run
`53280448898` passed on the same commit. Reviewed logs contain no first-party
compiler warnings; only external pinned Java `javac` notices and Homebrew
runner Landlock ABI 8 diagnostics remain. Automatic CodeQL run
`53280121217` succeeded with zero open alerts. Manual visual/PE/device and
optional Windows-client checks remain pending.

## December 30, 2026 local warning/compile audit

Static read-only audit at `9384257dc2d97b192881d5a84d9073f1a1fe3d30`
found no remaining historically observed first-party compiler warning after
the local corrections, but identified new definite compile/link blockers
and warning risks not reached by the latest successful matrix:

- Windows optional mail OpenPGP used `std::condition_variable::wait_for`
  with a `std::stop_token`; that overload belongs to
  `std::condition_variable_any`. Corrected in `mail/OpenPgpWorkerWin32.cpp`
  (REG-0453).
- `tests/test-application-platform.cpp` passed a brace-comma to `assert`
  without outer parentheses; corrected (REG-0453).
- `applications/CredentialStore.cpp` declared aliases named `CredWrite`,
  `CredRead` and `CredDelete`, colliding with Windows SDK macros (`C4459`
  under `/WX`); renamed to `*Function` aliases (REG-0453).
- `applications/ConsoleRuntime.cpp` uses `std::wcslen`; `PrivateStorage.cpp`
  uses `std::intptr_t`; `WindowsSupervisor.h` includes `<tuple>` directly
  (REG-0453).
- `tests/CMakeLists.txt` now compiles `applications/PrivateStorage.cpp` for
  `test-tui-ipc-regression` because `RouteGuard` references
  `IsAbsoluteLocalPath` (REG-0453).
- POSIX private directory creation now fsyncs a readable parent descriptor
  instead of an `O_PATH` descriptor (REG-0454).
- Android setup deferred completion and worker exception recovery were
  corrected with static contract coverage (REG-0455).

The Windows optional application targets are still not built by the
ordinary manual Windows workflow; a fresh authorized lane and a real MSVC
and MSYS2 build are required before claiming either warning-free builds or
optional-client validation. MSYS2's `tmpfile` deprecation annotation and
Windows extended-path `FileRenameInfo` behavior remain runtime/SDK checks,
not confirmed compiler failures. No local compile, test, lint, script or
workflow execution was performed; remote publication remains blocked by
managed CodeQL default setup and the unprotected `validation-supervisor`.

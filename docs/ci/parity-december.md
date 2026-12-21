# December 21 parity validation

## 21abfaea97ccb40fe7b1f6dc972780ccd80164da

| Workflow | Manual run | Evidence |
|---|---|---|
| agent | [50793808676](https://github.com/daviduhden/openi2pd/actions/runs/50793808676) | Knowledge check and contract passed |
| val | [50793813705](https://github.com/daviduhden/openi2pd/actions/runs/50793813705) | ASan with UBSan, UBSan and TSan each passed 286 tests. Fuzz smoke passed 15 |
| bsd | [50793818874](https://github.com/daviduhden/openi2pd/actions/runs/50793818874) | OpenBSD 8.0 passed 282 including four initial skips rerun separately with four passes |
| soak | [50793824148](https://github.com/daviduhden/openi2pd/actions/runs/50793824148) | Source archive and loopback recovery passed for 1800 seconds |
| android | [50793829189](https://github.com/daviduhden/openi2pd/actions/runs/50793829189) | 226 host and 66 API 29 tests passed. Lint reported no issues |
| linux | [50793833626](https://github.com/daviduhden/openi2pd/actions/runs/50793833626) | GCC 13 and Clang 17 passed 286 including eight root skips rerun unprivileged. Six interoperability checks per provider |
| ssl3 | [50793838349](https://github.com/daviduhden/openi2pd/actions/runs/50793838349) | OpenSSL 3 GCC and Clang passed 286 each |
| ssl4 | [50793842891](https://github.com/daviduhden/openi2pd/actions/runs/50793842891) | OpenSSL 4 GCC and Clang passed 286 each |
| win | [50793848062](https://github.com/daviduhden/openi2pd/actions/runs/50793848062) | MSVC 36 passes. MSYS2 269 selected, POSIX socket case skipped |
| pack | [50793852455](https://github.com/daviduhden/openi2pd/actions/runs/50793852455) | Packaging and service jobs passed |
| crypto | [50793858050](https://github.com/daviduhden/openi2pd/actions/runs/50793858050) | Instrumented provider concurrency passed |
| sec | [50793863278](https://github.com/daviduhden/openi2pd/actions/runs/50793863278) | Dependency review and SBOM jobs passed |

The Java interoperability lane does not prove complete live hybrid
exchanges. Android emulator results cover the selected device image.
Retain MSYS package and Node Buffer deprecation notices, OpenBSD
guest SSH host-key notices, apt force-yes, Java provider and JNI
loading diagnostics, Gradle visibility and protobuf Unsafe warnings
as external diagnostics. Linux package sandbox setup reported
Landlock ABI 8 instead of 10. This limits package sandbox assurance.
Do not infer worker isolation from that installer output.

## Batch 2

Revision `3d3e8fedfde7d7089296c81a7de1472e0d23bc81`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Agent Knowledge Validation | [50795288180](https://github.com/daviduhden/openi2pd/actions/runs/50795288180) | success | None |
| Validation | [50795293534](https://github.com/daviduhden/openi2pd/actions/runs/50795293534) | success | None |
| Linux | [50795299140](https://github.com/daviduhden/openi2pd/actions/runs/50795299140) | success | None |
| Windows | [50795304268](https://github.com/daviduhden/openi2pd/actions/runs/50795304268) | success | None |
| OpenBSD | [50795309637](https://github.com/daviduhden/openi2pd/actions/runs/50795309637) | success | None |
| Android | [50795314864](https://github.com/daviduhden/openi2pd/actions/runs/50795314864) | success | 156781075482 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50795320213](https://github.com/daviduhden/openi2pd/actions/runs/50795320213) | success | None |
| Linux OpenSSL 4.x | [50795325890](https://github.com/daviduhden/openi2pd/actions/runs/50795325890) | success | None |
| Packaging and service validation | [50795332036](https://github.com/daviduhden/openi2pd/actions/runs/50795332036) | success | None |

All nine dispatches completed successfully. Android reports contained
226 host and 66 API 29 tests. Production signing was deliberately
excluded. The platform-specific skips and external diagnostics described
in batch 1 remain distinct from failed project tests. No recovery,
security or standalone crypto dispatch is claimed for this revision.

## Batch 3

Revision `49515aaa167063b25b7980e02e93ecc800e5280f`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Linux | [50798178220](https://github.com/daviduhden/openi2pd/actions/runs/50798178220) | failure | 156771851244 gcc-13 and system OpenSSL 3.0 failure, 156771851424 clang-17 and system OpenSSL 3.0 failure |
| Packaging and service validation | [50798183603](https://github.com/daviduhden/openi2pd/actions/runs/50798183603) | success | None |
| Linux OpenSSL 4.x | [50798188996](https://github.com/daviduhden/openi2pd/actions/runs/50798188996) | failure | 156779033788 Linux (gcc, OpenSSL 4.x) failure, 156779034184 Linux (clang, OpenSSL 4.x) failure |
| Agent Knowledge Validation | [50798194173](https://github.com/daviduhden/openi2pd/actions/runs/50798194173) | success | None |
| Instrumented OpenSSL TSan diagnostic | [50798199581](https://github.com/daviduhden/openi2pd/actions/runs/50798199581) | success | None |
| Release preparation | [50798205423](https://github.com/daviduhden/openi2pd/actions/runs/50798205423) | success | None |
| Security | [50798211000](https://github.com/daviduhden/openi2pd/actions/runs/50798211000) | success | None |
| Windows | [50798688670](https://github.com/daviduhden/openi2pd/actions/runs/50798688670) | failure | 156780500014 Windows MSYS2 Clang64 build and tests failure |
| Android | [50798693669](https://github.com/daviduhden/openi2pd/actions/runs/50798693669) | success | 156794296899 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50798699327](https://github.com/daviduhden/openi2pd/actions/runs/50798699327) | failure | 156780980522 Linux (clang, OpenSSL 3.x) failure, 156780981237 Linux (gcc, OpenSSL 3.x) failure |
| Validation | [50799198524](https://github.com/daviduhden/openi2pd/actions/runs/50799198524) | failure | 156784878489 Sanitizers (asan-ubsan) failure, 156784878541 Sanitizers (tsan) failure, 156784878577 Sanitizers (ubsan) failure |
| OpenBSD | [50800630720](https://github.com/daviduhden/openi2pd/actions/runs/50800630720) | failure | 156789183244 OpenBSD 8.0 build and tests failure |

See CE-4951-01 and CW-4951-01 for the shared Clang override
diagnostics (corrected in 44e85f9cb). Linux floor builds, GCC
branches and all three sanitizer lanes hit TF-4951-01. UBSan
identified the null identity at Identity.h:364. TSan also reported
a segmentation fault in the same fixture. Each sanitizer suite
failed one of 286 tests. This was not a race diagnosis. The standalone
provider job is independent. See RT-4951-01 for details. Android
completed 226 host and 66 device tests despite the override warnings.

## Batch 4

Revision `0d0595e9690a64accab68735f093cd2bcfe0fd36`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Agent Knowledge Validation | [50806542513](https://github.com/daviduhden/openi2pd/actions/runs/50806542513) | success | None |
| Validation | [50806547888](https://github.com/daviduhden/openi2pd/actions/runs/50806547888) | failure | 156805932725 Agent Skills static contract failure, 156805932790 Sanitizers (ubsan) failure, 156805932816 Sanitizers (asan-ubsan) failure, 156805932846 Perl quality (Test::More and Perl::Critic) failure, 156805932875 Sanitizers (tsan) failure |
| Linux | [50806553712](https://github.com/daviduhden/openi2pd/actions/runs/50806553712) | failure | 156793731215 gcc-13 and system OpenSSL 3.0 failure, 156793731777 clang-17 and system OpenSSL 3.0 failure |
| Windows | [50806559514](https://github.com/daviduhden/openi2pd/actions/runs/50806559514) | failure | 156795347230 Windows MSVC build and tests failure, 156796093726 Windows MSYS2 Clang64 build and tests failure |
| Android | [50806566166](https://github.com/daviduhden/openi2pd/actions/runs/50806566166) | failure | 156794297430 Android arm64 and x86_64 builds and unit tests failure, 156794297981 Android API 29 UI and accessibility failure, 156797091312 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50806572057](https://github.com/daviduhden/openi2pd/actions/runs/50806572057) | failure | 156793756856 Linux (clang, OpenSSL 3.x) failure, 156793757378 Linux (gcc, OpenSSL 3.x) failure |
| Linux OpenSSL 4.x | [50806577589](https://github.com/daviduhden/openi2pd/actions/runs/50806577589) | failure | 156793772407 Linux (gcc, OpenSSL 4.x) failure, 156793772992 Linux (clang, OpenSSL 4.x) failure |
| Packaging and service validation | [50806583053](https://github.com/daviduhden/openi2pd/actions/runs/50806583053) | success | None |
| Instrumented OpenSSL TSan diagnostic | [50806587966](https://github.com/daviduhden/openi2pd/actions/runs/50806587966) | success | None |
| Release preparation | [50806593408](https://github.com/daviduhden/openi2pd/actions/runs/50806593408) | success | None |
| Security | [50806599496](https://github.com/daviduhden/openi2pd/actions/runs/50806599496) | success | None |
| OpenBSD | [50806604524](https://github.com/daviduhden/openi2pd/actions/runs/50806604524) | failure | 156793863696 OpenBSD 8.0 build and tests failure |

JNI policy dispatch was misplaced on both ABIs (05ca3296b).
A duplicate local in the streaming fixture blocked native builds and
all three sanitizer jobs (bd688b16). MSYS2 also diagnosed an unused
POSIX descriptor (e144e43a2). The security source contract expected
the previous SSU2 token comparison (6e95ad85c). Perl::Critic reported
complexity 29 for change_sam (8a0e73987). See CE-0D05-01 through 03.
The passing 15 fuzz smoke tests do not establish sanitizer matrix
coverage. Packaging repeated the external apt force-yes warning.
JVM native access and MSYS2 environment notices remain external.

## Batch 5

Revision `e144e43a2d7869eeb8be366215cd1cf5a736fef9`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Agent Knowledge Validation | [50808741821](https://github.com/daviduhden/openi2pd/actions/runs/50808741821) | success | None |
| Linux | [50808747209](https://github.com/daviduhden/openi2pd/actions/runs/50808747209) | failure | 156801134611 gcc-13 and system OpenSSL 3.0 failure, 156801134906 clang-17 and system OpenSSL 3.0 failure |
| Windows | [50808753700](https://github.com/daviduhden/openi2pd/actions/runs/50808753700) | failure | 156811733548 Windows MSYS2 Clang64 build and tests failure |
| Android | [50808759448](https://github.com/daviduhden/openi2pd/actions/runs/50808759448) | failure | 156801173087 Android arm64 and x86_64 builds and unit tests failure, 156809000781 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50808765501](https://github.com/daviduhden/openi2pd/actions/runs/50808765501) | failure | 156802841280 Linux (clang, OpenSSL 3.x) failure, 156802841861 Linux (gcc, OpenSSL 3.x) failure |
| Linux OpenSSL 4.x | [50808772367](https://github.com/daviduhden/openi2pd/actions/runs/50808772367) | failure | 156801738907 Linux (gcc, OpenSSL 4.x) failure, 156801739544 Linux (clang, OpenSSL 4.x) failure |
| Packaging and service validation | [50808779343](https://github.com/daviduhden/openi2pd/actions/runs/50808779343) | success | None |
| Instrumented OpenSSL TSan diagnostic | [50808785671](https://github.com/daviduhden/openi2pd/actions/runs/50808785671) | success | None |
| Release preparation | [50808792922](https://github.com/daviduhden/openi2pd/actions/runs/50808792922) | success | None |
| Security | [50808799537](https://github.com/daviduhden/openi2pd/actions/runs/50808799537) | success | None |
| OpenBSD | [50808805906](https://github.com/daviduhden/openi2pd/actions/runs/50808805906) | failure | 156801331066 OpenBSD 8.0 build and tests failure |
| Validation | [50810319803](https://github.com/daviduhden/openi2pd/actions/runs/50810319803) | failure | 156816611654 Sanitizers (asan-ubsan) failure, 156816611853 Sanitizers (ubsan) failure, 156816611859 Agent Skills static contract failure, 156816611929 Perl quality (Test::More and Perl::Critic) failure, 156816612008 Sanitizers (tsan) failure |

The three sanitizer jobs and the native Linux, OpenBSD and MSYS2
suites reached CTest. The shared failures were control-security-static
and i18n-static. The sanitizer logs identify these contracts rather
than a sanitizer finding. See 6e95ad85c and 35665a5e. The Perl
complexity finding is addressed by 8a0e73987. Android lint on job
156801173087 found an API floor error and four warnings, corrected in
a5f74e2e8. MSVC skipped the local I2PControl socket test. OpenBSD
reran the four capability tests. The runner Landlock ABI warning
remains relevant to the effective restrictions.

## Batch 6

Revision `193727aec74545662d3f61cc184ffb2317bab8e0`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Agent Knowledge Validation | [50812506016](https://github.com/daviduhden/openi2pd/actions/runs/50812506016) | success | None |
| Linux | [50812512245](https://github.com/daviduhden/openi2pd/actions/runs/50812512245) | failure | 156813971137 gcc-13 and system OpenSSL 3.0 failure, 156813971234 Install components and consumer package failure, 156813971356 clang-17 and system OpenSSL 3.0 failure |
| Windows | [50812518361](https://github.com/daviduhden/openi2pd/actions/runs/50812518361) | failure | 156824817483 Windows MSVC build and tests failure, 156825816823 Windows MSYS2 Clang64 build and tests failure |
| Android | [50812524168](https://github.com/daviduhden/openi2pd/actions/runs/50812524168) | success | 156825715668 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50812529725](https://github.com/daviduhden/openi2pd/actions/runs/50812529725) | failure | 156814547671 Linux (gcc, OpenSSL 3.x) failure, 156814548199 Linux (clang, OpenSSL 3.x) failure |
| Linux OpenSSL 4.x | [50812535407](https://github.com/daviduhden/openi2pd/actions/runs/50812535407) | failure | 156815949278 Linux (clang, OpenSSL 4.x) failure, 156815950106 Linux (gcc, OpenSSL 4.x) failure |
| Packaging and service validation | [50812541493](https://github.com/daviduhden/openi2pd/actions/runs/50812541493) | failure | 156814078528 Debian packages failure |
| Instrumented OpenSSL TSan diagnostic | [50812547005](https://github.com/daviduhden/openi2pd/actions/runs/50812547005) | success | None |
| Release preparation | [50812552233](https://github.com/daviduhden/openi2pd/actions/runs/50812552233) | success | None |
| Security | [50812557455](https://github.com/daviduhden/openi2pd/actions/runs/50812557455) | success | None |
| OpenBSD | [50812562704](https://github.com/daviduhden/openi2pd/actions/runs/50812562704) | failure | 156818946935 OpenBSD 8.0 build and tests failure |
| Validation | [50813339662](https://github.com/daviduhden/openi2pd/actions/runs/50813339662) | failure | 156836584310 Sanitizers (tsan) failure, 156836584884 Sanitizers (asan-ubsan) failure, 156836585182 Agent Skills static contract failure, 156836585451 Sanitizers (ubsan) failure |

CE-1937-01 affected both distribution toolchains, the Linux install
consumer, both OpenSSL branches, Debian, OpenBSD, both Windows builds
and all sanitizer builds. The missing install, debug symbol and MSVC
Testing artifacts followed the build stop. The static validation job
also caught TF-2105-01. Android's reports contain 234 host tests and
66 API 29 tests without failures, errors or skips. Lint reported no
issues. This evidence predates the later Android export and archive.

## Batch 7

Revision `21053c0647ad0f06987b9a22ba367dfb34347022`

| Workflow | Run | Conclusion | Exceptions by job |
|---|---|---|---|
| Agent Knowledge Validation | [50815100942](https://github.com/daviduhden/openi2pd/actions/runs/50815100942) | success | None |
| Linux | [50815107024](https://github.com/daviduhden/openi2pd/actions/runs/50815107024) | failure | 156822963558 gcc-13 and system OpenSSL 3.0 failure, 156822963689 clang-17 and system OpenSSL 3.0 failure |
| Android | [50815114255](https://github.com/daviduhden/openi2pd/actions/runs/50815114255) | success | 156840892887 Sign Android production APK skipped |
| Linux OpenSSL 3.x | [50815121169](https://github.com/daviduhden/openi2pd/actions/runs/50815121169) | failure | 156823002844 Linux (clang, OpenSSL 3.x) failure, 156823003319 Linux (gcc, OpenSSL 3.x) failure |
| Linux OpenSSL 4.x | [50815127238](https://github.com/daviduhden/openi2pd/actions/runs/50815127238) | failure | 156823028521 Linux (gcc, OpenSSL 4.x) failure, 156823029129 Linux (clang, OpenSSL 4.x) failure |
| Packaging and service validation | [50815133137](https://github.com/daviduhden/openi2pd/actions/runs/50815133137) | success | None |
| Instrumented OpenSSL TSan diagnostic | [50815140442](https://github.com/daviduhden/openi2pd/actions/runs/50815140442) | success | None |
| Release preparation | [50815146613](https://github.com/daviduhden/openi2pd/actions/runs/50815146613) | success | None |
| Security | [50815153053](https://github.com/daviduhden/openi2pd/actions/runs/50815153053) | success | None |
| OpenBSD | [50815159259](https://github.com/daviduhden/openi2pd/actions/runs/50815159259) | failure | 156824117803 OpenBSD 8.0 build and tests failure |
| Windows | [50815859169](https://github.com/daviduhden/openi2pd/actions/runs/50815859169) | failure | 156843677951 Windows MSYS2 Clang64 build and tests failure |
| Validation | [50819203857](https://github.com/daviduhden/openi2pd/actions/runs/50819203857) | failure | 156846850668 Sanitizers (asan-ubsan) failure, 156846850930 Sanitizers (ubsan) failure, 156846850933 Sanitizers (tsan) failure, 156846850951 Agent Skills static contract failure |

The GCC, Clang, OpenBSD, MSYS2 and three sanitizer suites hit the
uninitialized proxy options in test-i2ptunnel-stop and the countdown
catalog mismatch in i18n-static. The latter also blocked static validation.
See 809458610 and 54845bcaa. The MSVC selection passed 36 tests.
The Windows I2PControl UNIX socket case was skipped. OpenBSD passed
the separate four-case and single-case reruns. Both Java interoperability
jobs passed six exchanges. Android passed 238 JVM and 66 API 29 tests
with clean lint. External installation, JDK and Java dependency warnings
continued. These successes do not close either suite failure.

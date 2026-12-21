<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: December 21 parity validation.
-->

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

## Later December 21 batches (partial and failed evidence)

These batches are recorded separately from the completed batches above.
They do not validate the selected final candidate until its own matrix is run.

Revision `a6964c16b2ba6df26e145f7a608e8887055a5aeb`:
- Android [50819346740](https://github.com/daviduhden/openi2pd/actions/runs/50819346740) failed compiling `RouterControlEndpoint.java`; corrected by `e5139e296`.
- Linux [50819341276](https://github.com/daviduhden/openi2pd/actions/runs/50819341276) reached 286 tests with eight capability skips and passed the eight-case follow-up.
- Linux OpenSSL 3/4 [50819350744](https://github.com/daviduhden/openi2pd/actions/runs/50819350744)/[50819356689](https://github.com/daviduhden/openi2pd/actions/runs/50819356689), OpenBSD [50819390191](https://github.com/daviduhden/openi2pd/actions/runs/50819390191) and Windows [50821032740](https://github.com/daviduhden/openi2pd/actions/runs/50821032740) failed on the same test switch; corrected by `3d881c301`.
- Packaging [50819362095](https://github.com/daviduhden/openi2pd/actions/runs/50819362095), Release preparation [50819377367](https://github.com/daviduhden/openi2pd/actions/runs/50819377367), Security [50819383868](https://github.com/daviduhden/openi2pd/actions/runs/50819383868), crypto TSan [50819369730](https://github.com/daviduhden/openi2pd/actions/runs/50819369730) and Agent Knowledge [50819334437](https://github.com/daviduhden/openi2pd/actions/runs/50819334437) succeeded for that revision.

Revision `31beac8abf5e1595c23cc52347db0ac220fafff7`:
- Android [50823264941](https://github.com/daviduhden/openi2pd/actions/runs/50823264941) failed Lint format contract (CE-31BE-01) after 249 host and 67 device tests passed; correction `a807e59e2` requires a fresh Android run.
- Linux [50823259196](https://github.com/daviduhden/openi2pd/actions/runs/50823259196), OpenSSL 3/4 [50823271351](https://github.com/daviduhden/openi2pd/actions/runs/50823271351)/[50823277967](https://github.com/daviduhden/openi2pd/actions/runs/50823277967), OpenBSD [50823309111](https://github.com/daviduhden/openi2pd/actions/runs/50823309111), Windows [50825861197](https://github.com/daviduhden/openi2pd/actions/runs/50825861197), Packaging [50823284290](https://github.com/daviduhden/openi2pd/actions/runs/50823284290), Release preparation [50823297009](https://github.com/daviduhden/openi2pd/actions/runs/50823297009), Security [50823303273](https://github.com/daviduhden/openi2pd/actions/runs/50823303273), crypto TSan [50823289931](https://github.com/daviduhden/openi2pd/actions/runs/50823289931) and Agent Knowledge [50823253129](https://github.com/daviduhden/openi2pd/actions/runs/50823253129) succeeded.

Revision `dc4cd4e22be1b722c7b05ae57acd999fcbd12a89`:
- Linux [50829669315](https://github.com/daviduhden/openi2pd/actions/runs/50829669315), Android [50829674161](https://github.com/daviduhden/openi2pd/actions/runs/50829674161), OpenBSD [50829725062](https://github.com/daviduhden/openi2pd/actions/runs/50829725062), Linux OpenSSL 3 [50829680633](https://github.com/daviduhden/openi2pd/actions/runs/50829680633), Debian [50829698887](https://github.com/daviduhden/openi2pd/actions/runs/50829698887) and Release preparation [50829712145](https://github.com/daviduhden/openi2pd/actions/runs/50829712145) failed at `RouterContext.cpp:571` (`SigningResult` conversion, CE-DC4C-01); corrected in the following revision. Security [50829718815](https://github.com/daviduhden/openi2pd/actions/runs/50829718815) succeeded.

Revision `11e900024874b2a4029cf4ea185997a159adab14` (pre-release audit candidate):
- Agent Knowledge Validation [50836728907](https://github.com/daviduhden/openi2pd/actions/runs/50836728907), Security [50836783819](https://github.com/daviduhden/openi2pd/actions/runs/50836783819), Instrumented OpenSSL TSan [50836791469](https://github.com/daviduhden/openi2pd/actions/runs/50836791469), Packaging [50836777516](https://github.com/daviduhden/openi2pd/actions/runs/50836777516) and Android [50836764636](https://github.com/daviduhden/openi2pd/actions/runs/50836764636) succeeded; the Android production signer and API 29 emulator jobs were not selected.
- Linux [50836734681](https://github.com/daviduhden/openi2pd/actions/runs/50836734681), Linux OpenSSL 3 [50836741535](https://github.com/daviduhden/openi2pd/actions/runs/50836741535), Linux OpenSSL 4 [50836746644](https://github.com/daviduhden/openi2pd/actions/runs/50836746644), OpenBSD [50836751562](https://github.com/daviduhden/openi2pd/actions/runs/50836751562) and Windows MSYS2 in [50836757307](https://github.com/daviduhden/openi2pd/actions/runs/50836757307) stopped at CE-11E9-01 in `tests/test-streaming-destination-packets.cpp`; their CTest, sanitizer and packaging evidence was not reached. The Linux Java interoperability and install-components jobs passed independently. The fixture namespace closure is corrected for the release-preparation candidate; no result from this revision validates the corrected tree.

Revision `120b432f6d3fbf5b35296cc3ea97335c63d782af` (release preparation):
- Agent Knowledge Validation [50841646105](https://github.com/daviduhden/openi2pd/actions/runs/50841646105), Security [50841704077](https://github.com/daviduhden/openi2pd/actions/runs/50841704077) and Instrumented OpenSSL TSan [50841709827](https://github.com/daviduhden/openi2pd/actions/runs/50841709827) succeeded.
- Linux OpenSSL 3/4 [50841658326](https://github.com/daviduhden/openi2pd/actions/runs/50841658326)/[50841664895](https://github.com/daviduhden/openi2pd/actions/runs/50841664895) and OpenBSD [50841670877](https://github.com/daviduhden/openi2pd/actions/runs/50841670877) failed the maintenance-checker fixture TF-120B-01 before toolchain setup.
- Validation [50841689426](https://github.com/daviduhden/openi2pd/actions/runs/50841689426) failed Agent Skills at TF-120B-02 (`check-control-security.cmake` JNI attachment count) and Perl quality at TF-120B-01; its remaining jobs were cancelled with the other in-progress workflows on this revision.
- Android [50841683722](https://github.com/daviduhden/openi2pd/actions/runs/50841683722) had passed the API 29 UI job before cancellation; Release preparation source had passed; Linux interoperability/components had passed before cancellation. No cancelled job supplies final matrix evidence; corrected candidate `5bda875de114dbf88ae28013bbd8bef0e45150f2` requires a fresh complete run.

## Final 4.0.0 candidate and publication

Revision `993377e84384c33cde1e343edfdc34dce2fcc51b` is the validated
release commit. Every manual workflow dispatched on that revision passed:

| Workflow | Run | Result and scope |
|---|---|---|
| Agent Knowledge Validation | [50860467103](https://github.com/daviduhden/openi2pd/actions/runs/50860467103) | success; knowledge contract passed |
| Linux | [50860472205](https://github.com/daviduhden/openi2pd/actions/runs/50860472205) | success; GCC 13/Clang 17 floor, components/consumer and Java interoperability both providers. Eight root capability skips passed the separate unprivileged eight-case follow-up |
| Linux OpenSSL 3.x | [50860477886](https://github.com/daviduhden/openi2pd/actions/runs/50860477886) | success; GCC and Clang full suites |
| Linux OpenSSL 4.x | [50860483251](https://github.com/daviduhden/openi2pd/actions/runs/50860483251) | success; GCC and Clang full suites |
| OpenBSD | [50860488255](https://github.com/daviduhden/openi2pd/actions/runs/50860488255) | success; OpenBSD 8.0/Clang/LibreSSL, four root capability skips passed separate unprivileged credential checks, POSIX Make and staged install/port checks |
| Windows | [50860493416](https://github.com/daviduhden/openi2pd/actions/runs/50860493416) | success; MSYS2/Clang64 full graph and tests, MSVC selected tests/install and CHM; POSIX control socket skipped |
| Android | [50860498805](https://github.com/daviduhden/openi2pd/actions/runs/50860498805) | success; arm64/x86_64 builds, JVM tests, Lint, Javadoc/JNI and API 29 emulator UI; production signer skipped as expected |
| Validation | [50860503916](https://github.com/daviduhden/openi2pd/actions/runs/50860503916) | success; source docs, skills static, Perl quality, ASan+UBSan, UBSan, TSan and bounded fuzz smoke |
| Packaging and service validation | [50860509179](https://github.com/daviduhden/openi2pd/actions/runs/50860509179) | success; services, Debian, lintian/autopkgtest, remove/purge, static musl and container |
| Release preparation | [50860514581](https://github.com/daviduhden/openi2pd/actions/runs/50860514581) | success; reproducible source archive and 30-minute recovery soak |
| Security | [50860519661](https://github.com/daviduhden/openi2pd/actions/runs/50860519661) | success; dependency review and SPDX SBOM |
| Instrumented OpenSSL TSan diagnostic | [50860524669](https://github.com/daviduhden/openi2pd/actions/runs/50860524669) | success; provider concurrency |

Successful-run logs contained no project compiler warnings or errors.
The root skips and follow-up checks, Windows POSIX control-socket skip,
and external Java/MSYS2/native-access/Node Buffer notices remain recorded
in the readiness register. The source tar commit ID matched the tagged
commit.

### Android signing after the tag

The unsigned production artifact was built from the tagged commit in
Android run [50868011069](https://github.com/daviduhden/openi2pd/actions/runs/50868011069)
(artifact `android-production-unsigned`, ID `17469507360`). The attached
signer failed on a stale Build Tools 37 `aapt2` badge label. Because the
published tag is immutable, workflow-only fixes landed on `main` after
tagging and reused that exact verified unsigned artifact:

| Workflow commit | Run | Outcome |
|---|---|---|
| `993377e84384c33cde1e343edfdc34dce2fcc51b` | [50868011069](https://github.com/daviduhden/openi2pd/actions/runs/50868011069) | Unsigned build passed; signer failed because `aapt2` reports `minSdkVersion:'29'` |
| `28b5c5ca3` | [50874990042](https://github.com/daviduhden/openi2pd/actions/runs/50874990042) | Failed: cross-run artifact download required explicit `github.token` |
| `6b1a9d320` | [50875193365](https://github.com/daviduhden/openi2pd/actions/runs/50875193365) | Download/signing passed; verification failed on Build Tools 37 `apksigner` label `V3.0 Signer: certificate SHA-256 digest:` |
| `7a858af5d` | [50875465763](https://github.com/daviduhden/openi2pd/actions/runs/50875465763) | Success: signed artifact `openi2pd-android-release` ID `17470101399`, provenance revision `993377e84384c33cde1e343edfdc34dce2fcc51b`, unsigned run `50868011069`, unsigned artifact ID `17469507360` |

The signed APK (SHA-256
`3e4c4e26c8c164626960238646ba1a8615e0a78883a84bab889a0be179db26f9`,
certificate SHA-256
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`)
passed v2/v3 verification, package/version/API/ABI checks and is not
debuggable. The release was published at
<https://github.com/daviduhden/openi2pd/releases/tag/v4.0.0> with 23
assets; the tag remains `v4.0.0` (tag object
`fb72c5f3b4cbf0961fc3acc3f9b7ad767230045b`) on commit
`993377e84384c33cde1e343edfdc34dce2fcc51b`. No branch was created. The
post-tag workflow-only commits and this tracking documentation were
checked with compile-free workflow/knowledge checks; no full platform
matrix is claimed for them.

### Windows ZIP regeneration after publication

Commit `92cd75e73591bc26a60104cafb947dc316d3e5eb` changed Windows
candidate staging to `.zip`, added a pinned `source_ref` rebuild path
and unwrapped `RELEASE.md`. Windows run
[50918152805](https://github.com/daviduhden/openi2pd/actions/runs/50918152805)
was dispatched on that commit with
`source_ref=993377e84384c33cde1e343edfdc34dce2fcc51b` and
`warnings_as_errors=true`. All three jobs succeeded:

| Job | Result |
|---|---|
| Windows compiled manual | success; verified manual and CHM |
| Windows MSYS2 Clang64 build and tests | success; full graph/tests passed, POSIX control socket skipped |
| Windows MSVC build and tests | success; 36/36 selected tests passed |

The MSYS2 job verified checked-out `HEAD` against `source_ref` before
building, overlaid the current staging action and produced
`openi2pd-4.0.0-windows-x86-64-clang-install-993377e84384c33cde1e343edfdc34dce2fcc51b.zip`
(artifact ID `17489602653`, BUILDINFO run `50918152805`, commit
`993377e84`). Its 417 entries match the previous verified tag archive
except the non-ZIP tar root entry, and no test or debug executable is
present. The release replaced
`openi2pd-4.0.0-windows-x86_64.tar.gz` with
`openi2pd-4.0.0-windows-x86_64.zip` (SHA-256
`8ac33c36f0956792866e3ffb022079da3d7112517443be7707117727928be4de`),
updated its BUILDINFO (SHA-256
`2b3df8ebc2d440d46728669a9e058fed156bee261184a1aaf67c524d0db7c2be`)
and aggregate `SHA256SUMS` (SHA-256
`16e83741dadf96d77ba26c4f5eb98628f8a80eb95b4a705ea4c4a2c4f72da72b`).
All 23 remote digests matched local verification and the old tar.gz
download returned 404. The release body now matches the unwrapped
`RELEASE.md` text with no unintended intra-paragraph line breaks. The
tag remains `v4.0.0` on `993377e84384c33cde1e343edfdc34dce2fcc51b`; no
branch was created.

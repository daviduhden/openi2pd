---
name: openi2pd-build
description: Use when changing the openi2pd CMake graph, POSIX Make front-end, dependency floors, compiler/platform options, test registration or sanitizer configuration.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd build system

The [development ports](../../../docs/development/README.md#experimental-unix-ports)
use `I2PD_EXPERIMENTAL_UNIX` only on FreeBSD, NetBSD and Darwin. Keep
`build/cmake/UnixPort.cmake` linked probes separate from worker startup
and native test evidence. Check the real wide ncurses header, byte order,
peer credentials and kernel rights. Keep ELF flags off Apple link lines.
Use Ninja on the BSD hosts. No service is selected implicitly.
Keep the port driver and named Unix cases aligned. The CTest driver
needs `--tests-from-file` in addition to the project's CMake floor.
On Windows keep explicit GDI linkage on the desktop target and preserve
the separate service path.

Trace `I2PD_BUILD_MAIL` and `I2PD_BUILD_IRC` with the admin TUI disabled.
Applications must never pull in the router archives. Check optional
provider discovery against the target package database. Keep libotr out
of the router, Android JNI and the mail process. A no-provider build must
refuse protected sends. Insist on the actual optional executable and its
registered test in lanes which request a particular provider.
Packagers can require selected components with `I2PD_APPLICATIONS_REQUIRED`.
For `I2PD_WITH_OPENPGP` check worker-before-backend archive order,
`i2pd_mail_api` usage requirements and the independent synthetic worker
link. A pkg-config version cannot establish a GPGME 1.x security backport.
Check the full distribution revision before selecting `I2PD_GPGME_BACKPORT`.
Review the strict branch even when optional features would normally skip.
Check the executable and manual under the same isolated install prefix for
`Mail` and `Irc`. Verify `build/cmake/WindowsManual.cmake` and
`tests/check-build-system.cmake` for every new `man/` input, including
pages for commands available only on Unix.

For Android, `i2pd.irc` controls `I2PD_BUILD_IRC` and `i2pd_irc_jni`.
Keep `IrcSessionAndroid.cpp` separate from the router JNI target.
Include `IsolatedSession.cpp` for the installed chat library and desktop
test builds. Check the `--irc` declaration mode, generated header, exported
symbols and 16 KiB alignment. Review the disabled variant independently.

Check the SWIG bridge at both ends. C argv entries require C storage
and a null sentinel. Keep the Go slice wrapper distinct from SWIG's
pointer bindings. Link Go in PIE mode when the host linker requires it
and keep read-only relocation diagnostics fatal in the Linux floor lane.

## Activate when

Use this skill for `build/CMakeLists.txt`, the root `Makefile`,
`tests/CMakeLists.txt`, `tools/CMakeLists.txt`, Android JNI CMake, dependency
floors, component/install graph, sanitizer options or test labels. Use
`openi2pd-ci` for workflow dispatch and job triage; use
`openi2pd-packaging` for distro package scripts.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. CMake remains the single
source of build rules; the root Makefile is a POSIX front-end using Ninja.

## Inspect first

For the optional Linux cgo link, match the import in `tests/cgo/main.go`
to the root module. Preserve offline resolution and the external linker's
required symbol when changing the adapter or core archive.
Only the disposable link probe uses `-buildvcs=false`. Match its
`floor-source.sha` to the workflow head before recording a result.

- `build/CMakeLists.txt`, root `CMakeLists.txt` if present, root `Makefile`,
  the `tests/Makefile` forwarding shim, `tests/CMakeLists.txt`,
  `tools/CMakeLists.txt` and `build/CMakePresets.json`.
- `android/app/src/main/cpp/CMakeLists.txt` and the Android vcpkg triplet when
  the native graph is shared.
- Relevant workflow configure lines in `.github/workflows/`.
- [`../../../docs/build-system.md`](../../../docs/build-system.md),
  [`../../../docs/dependencies.md`](../../../docs/dependencies.md) and
  [`../../../docs/testing.md`](../../../docs/testing.md).

## Reference sources

- [`../../../docs/build-system.md`](../../../docs/build-system.md) — components,
  options, generator compatibility, service selection and validation status.
- [`../../../docs/dependencies.md`](../../../docs/dependencies.md) — dependency
  floors, removed branches and OpenBSD notes.
- [`../../../docs/testing.md`](../../../docs/testing.md) — CTest labels,
  sanitizer/fuzz lanes and manual CI matrix.
- [`../../../docs/ci.md`](../../../docs/ci.md) — manual workflow policy.
- [`references/build-matrix.md`](references/build-matrix.md) — targets, options
  and platform lanes.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. target/component membership and explicit source lists;
2. option defaults, dependency checks and platform conditionals;
3. test registration/labels and platform-only tests;
4. install components, service selection and packaging consumers;
5. workflow configure/build commands that would consume the change.

Ask for exact target names and line references. Do not let them configure or
build.

## Parallel implementation

- The coordinator owns `build/CMakeLists.txt` and shared target interfaces.
  This skill owns CMake-side test registration; `openi2pd-ci` owns workflow
  wiring and label-gate verification.
- Split independent component/option changes; do not edit the same CMake
  target from two workstreams.
- Keep test registration changes with the test source change, but do not
  duplicate labels or register a platform-only test on the wrong host.
- Packaging and CI follow-up edits belong to their skills; build owns the
  graph they consume.

## Conventions

- Keep sources explicit; do not reintroduce `file(GLOB ...)`.
- Preserve target boundaries: `libi2pd`, `libi2pdclient`, `libi2pdlang`,
  `i2pd_privsep`, `i2pd`, `i2pd-tui`, tools, tests, Android JNI.
- Defaults: `WITH_TORRENTS=ON`, `WITH_UPNP=ON`, `I2PD_BUILD_TUI=ON`,
  `I2PD_BUILD_TOOLS=ON`, `BUILD_TESTING=OFF`; allow
  `-DWITH_TORRENTS=OFF` on Linux, OpenBSD and Windows without breaking the
  graph.
- Keep `I2PD_BUILD_JNI=OFF` outside Android; reject unsupported combinations
  clearly.
- The root POSIX Make front-end must use only portable constructs and Ninja;
  no GNU make fragments, `?=`, `wildcard`, `shell`, `patsubst`, `ifeq` or
  includes. `tests/Makefile` only forwards to the root file; keep a single
  CMake configuration and build directory.
- Keep each target recipe within checkmake's five-line `maxbodylength`
  default. For shell guards, compact related branches into one POSIX shell
  command per recipe line without changing the guarded operation or failure
  status; avoid blanket linter-rule suppression.
- Do not add configure-time downloads, submodules, in-tree globs, hidden
  checkouts or absolute install prefixes.
- Preserve dependency floors and fail with a clear message when a required
  version is absent. No silent fallback to an old API.
- When a toolchain warning names an inlined standard-library operation,
  inspect the originating project call and its size/lifetime invariants before
  classifying it as a toolchain false positive. For a warning-policy change,
  remove suppressions only by diagnosing newly exposed warnings; do not add a
  global warnings-as-errors gate while supported first-party lanes still have
  unresolved warnings. Keep the run/SHA and disposition in
  `.agents/audits/ci/COMPILATION-WARNINGS.md` and follow the repo-wide search procedure
  in `.agents/audits/ci/COMPILATION-PATTERNS.md`.
- Install exactly one service manager through the `Service` component; do not
  let packaging install competing definitions.

## Optional Windows applications and experimental gates

`i2pd_application_support` owns shared loopback sockets, private storage,
console startup, credential adapters and capability probes; `i2pd-mail` and
`i2pd-irc` use it on Unix and Windows without linking router archives.
`i2pd_otr_provider`/`i2pd_gpgme_provider` are optional interface targets and
`I2PD_APPLICATIONS_REQUIRED` fails when a selected provider is absent.
`I2PD_EXPERIMENTAL_REACTOS` is a Win32-only source gate; FreeDOS and
remote-client-only options currently fail closed with concrete reasons. Do
not create toolchain files or release claims for unvalidated platforms.

## Known issues and decisions
Trace each native build to its generator before forwarding Ninja
keep-going arguments. Check pipeline status and artifact retention
independently of the test prerequisite.

For a multi-ABI Android build, verify the dependency prefix selected for
each ANDROID_ABI, all three native libraries (`libi2pd.so`,
`libopeni2pd_irc.so`, `libc++_shared.so`) in each APK and the separate
arm64-only signing input. Keep the emulator build selection independent.

Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main).
Keep the product triple on `main` under immutable `vX.Y.Z` tags; never
create version branches. Use set_version in build/cmake_modules/Version.cmake
for the product triple and derive user-visible version strings from
`libi2pd/version.h` instead of hardcoded release or commit literals.
Exercise the standalone Windows help build and compare captured daemon
banners against that same header. Review ABI and RouterInfo declarations
separately.

For native and fuzz CTest entries, apply the shared sanitizer report
patterns to captured output. Forked cases can leave their diagnostics
on inherited stderr even when the enclosing test exits successfully.
Match report headers to allow ordinary sanitizer startup banners.

- Gate the OpenSSL branch action's full and focused CTest, version,
  label and Perl checks on the native build outcome. A broad CTest
  failure must remain fatal while still producing the independent
  test evidence for successfully built targets.

When adding a selected Windows regression, update the CMake registration,
security-memory classification, MSVC build list, closed literal filter
parser and fixture, and uploaded executable inventory together. Distinguish
the prepared target count from the exact published run count.


- Destination packet and tag-publication controls are independent native
  targets. Add each to the common inventory, security/memory labels and the
  explicit MSVC build/filter/parser/artifact set together. Selected counts must
  distinguish real execution from capability skips; optional PageHeap coverage
  is a separate targeted inventory, not implied by ordinary CTest selection.
  Independent targets distinguish fixture failures from production ownership
  or transactional-state regressions.

- Probe stamp v3 filters empty configuration names before list operations.
  Standalone source checks may lack native-configure policy settings; the
  prepared policy-free child treats developer warnings as errors and checks
  empty-element identity. Preserve policy independence rather than adding
  -Wno-dev. MSVC's local explicit inventory includes streaming-sendstate.


- The SSU2 receive-lifecycle fixture belongs to common native suites and
  sanitizer labels, plus MSVC's explicit build/filter/artifact inventory.
  Its retained-handler control deliberately never restarts the executor;
  it proves allocation ownership, not full nonproxy callback authority.


- Keep included source-contract fixture variables in a function scope.
  The project supports CMake 3.24; `block()` requires 3.25 and cannot
  replace functions merely because newer CI runners accept it. Review
  command availability separately from preset schema requirements.


- OpenSSL probe cache identity lives in build/cmake/OpenSSLProbeStamp.cmake.
  Include selected SSL/Crypto files and effective toolchain, runtime and
  compile/link inputs, not only headers/version. The length-prefixed v2
  hash prevents delimiter ambiguity; its pure contract is included by the
  existing build-system-static test. Real reconfiguration remains CI-only.

- MSVC filter source contracts share tests/read-msvc-test-pattern.cmake.
  Keep its restricted literal grammar, unique consuming -R option, full
  anchored membership and negative fixtures synchronized with PowerShell
  wrapping. Do not evaluate workflow expressions to discover test selection.


- Perl producer registration also has a separately maintained expected
  inventory in tools/tests/perl-portability.t. Review that consumer when
  updating syntax/Critic inputs; registering a script twice in CMake does
  not establish discovery parity. Keep compile-free seam checks alongside
  the full manual-CI portability suite. From `tools/CMakeLists.txt`, paths
  under repository-root `tests/` must use `${PROJECT_ROOT}`;
  `${CMAKE_CURRENT_SOURCE_DIR}` resolves to `tools/` and makes both syntax
  and Critic inventories fail before native compilation.

- Workflow selection guards should evaluate whether the actual CTest
  expression selects the required regression. Closing-group literals become
  stale when wrapper alternatives are added despite preserving coverage;
  keep the explicit build-target check separate from regex membership.

- A new Perl producer/checker must join both explicit syntax/critic source
  inventories and its owning read-only CTest/manual workflow registration.
  Keep write modes explicit; CI geometry checks must not regenerate assets.

- Boost timer cancellation accepts only cancel() on current Asio; socket
  and acceptor error-code overloads are independent. An older Boost package
  passing does not validate the newer API. The name-based native source
  checker and renamed/multiline/pointer negative fixtures live in
  tests/check-timer-cancellation.cmake and its contract driver; they do not
  replace compilation. Do not limit recurrence checks to a few known files.

- Network-free callback lifecycle fixtures belong in the normal native
  target list with memory/security labels. Full manual sanitizer suites
  consume that list without another workflow; optional or platform-minimal
  jobs must retain their distinct coverage limits. Source registration is
  preparation, not evidence that the new executable compiled or ran.

- Successful builds can repeat one shared-header warning across hundreds
  of targets. Group those emissions by source cause and inspect complete
  override families before adding annotations. At OpenSSL int boundaries,
  use one bounded constant for both fixed buffer extent and API length;
  template conversions need compile-time constraints, not Release asserts.

- The CMake entry point lives in build/, so PROJECT_SOURCE_DIR names that
  directory rather than the repository. Source-inspection CTest commands
  must pass PROJECT_ROOT for native sources. Review the registered argv
  as well as direct workflow calls: a correct $PWD invocation does not
  validate a separately registered argument. The build-system contract
  pins the AddressBook registration against this root mismatch.

- MSYS host-tool closure includes Git as well as Perl. Pin GIT_EXECUTABLE
  for native CMake and retain PATH command evidence for scripts invoking
  bare git; a CMake cache setting alone does not select that subprocess.

- Host interpreter closure includes test wrappers as well as CMake's
  find_package result. The MSYS workflow pins its interpreter path and
  i2pdctl TAP tests share it; native MSWin32 Unicode remains a separate
  platform limitation, not validated by MSYS execution.

- Pure shutdown-budget tests cover boundary partitioning without starting
  workers. Pair them with the production Until source contract and actual
  child-reap regression; pure arithmetic is not shutdown runtime evidence.

- Deadline admission regressions must receive concurrency, IPC and security
  labels so full sanitizer jobs exercise the portable primitive. Do not
  infer template compatibility from a platform that did not instantiate
  the clock-specific operation.

- Header-level cache tests and client readiness/session tests belong in
  common CTest as well as the selective MSVC inventory. When extending that
  inventory, keep build targets, selection regex, PageHeap images and
  retained executables aligned; ordinary Linux success misses that seam.

- AtomicSharedPtr's false template backend keeps portable synchronization
  regressions executable on every host without feature-macro or ODR changes.
  Add its test to common CTest and the selective MSVC build/filter, PageHeap
  image list and artifacts together. Language level does not imply libc++
  supplies every C++20 specialization used by that C++23 translation unit.

- When documenting package discovery, read the installed config and its
  install component together. The config/export belongs to Development;
  missing headers after a copied or partial install are not a guarantee that
  Libraries-only discovery works. Current config logic rejects any explicit
  Development request when include roots are missing, even an optional one.
  Trace Make prerequisites separately from make-driver command sequencing.

- libi2pdlang publishes Threads::Threads for its atomic selection and
  once-only numeric initialization. Keep the dependency on the standalone
  catalog target; incidental router/tool linkage is not an export contract.

- Release tests and fuzzers must evaluate assert operands. The shared
  TestAssertions.cmake helper retains -UNDEBUG for GNU-style drivers and
  force-includes tests/TestAssertions.h for MSVC, before any source header.
  Do not combine MSVC /DNDEBUG and /UNDEBUG: the override causes D9025 even
  in passing lanes. The preprocessing and operand-evaluation regression is
  test-release-assertions. No precompiled headers currently precede this
  seam; review forced-include/PCH ordering if that build policy changes.

- The profile static-lifetime regression must run through normal process
  exit, not _Exit, to exercise ordered global teardown and retained pool
  deleters. Keep it in the common CTest list and the selective MSVC build,
  CTest expression and optional PageHeap image/artifact inventory together.
  Header-only ownership review does not replace the exit-path regression.

- Perl-enabled test builds require Git 2.28+ for isolated validator
  fixtures. CMake resolves Git before registering that contract and adds
  its directory to the test PATH; OpenBSD's VM must install Git explicitly.
  Runtime-only builds do not acquire this dependency. Reconcile installed
  filename assertions with exact install artifacts after payload renames;
  the consumer lane checks lowercase changelog, matching CMake's rename.
- Platform feature macros can already come from dependency headers or
  compiler definitions. Guard local NOMINMAX/Windows lean declarations
  with ifndef instead of changing their value or suppressing redefinition
  warnings; inspect sibling platform test translation units as well.

- Native tool man pages and their shared reference belong to Tools, even
  with I2PD_INSTALL_DOCS=OFF. The install regression checks each command's
  alias and its shared target on all host platforms. Install the upstream
  ChangeLog under the canonical documentation name changelog; Debian smoke
  expects the compressed name after debhelper processes the staged file.
  When one install statement lists shared manuals, inspect its actual closing
  delimiter rather than a fixed-size lookahead that can miss its component.

- `I2PD_WARNINGS_AS_ERRORS` defaults to `OFF`. Explicit manual matrix
  configurations may enable it to add `/WX` or `-Werror` through
  `i2pd_warnings`; do not set global compiler flags or export this policy
  to installed consumers. Imported dependencies are not rebuilt with this
  option, but their headers can still produce diagnostics in project
  translation units. Keep opt-in matrix validation pending until executed.
- Standalone recursive inventory contracts explicitly select CMP0009 NEW
  so directory symlinks cannot expand the inspected source tree. A script
  run with `cmake -P` does not inherit the build's minimum-version policies.
- The POSIX Make front-end delegates to `build/make-driver.sh`; preserve the
  prerequisite graph and pass expanded CMake flags as trailing argv, never
  reparse an environment string with eval. Keep cleanup refusal and prefix/
  DESTDIR handling in the helper. Debian and OpenBSD ports retain their own
  framework dialects; they are not evidence that the native build needs GNU
  make. Mock-driver regressions must verify argv and ordering without a build.

- Validator syntax/critic registration explicitly lists the entry point, its
  core module tree and the Test::More contract. Compare the module list with
  recursive portability discovery; do not introduce CMake source globs.
  Keep the workflow lane aligned; `.pm` files need strict/warnings
  and a Perl floor, not an executable shebang. CTest registration must provide
  a direct Perl fallback when `prove` is unavailable on a base system.

- The MSVC CI lane retains optimized Release symbols using CMP0141 NEW,
  ProgramDatabase and /DEBUG:FULL with /OPT:REF and /OPT:ICF. That CI
  symbol property needs CMake 3.25+, independently of the project's 3.24
  floor. Keep exact test EXE/PDB artifacts with heap reproduction logs;
  a PDB from a different build is not evidence for a crash address.
- When dependency-policy warnings appear only in installed consumers, review
  both the project `find_package()` and exported `find_dependency()` calls.
  Guard policy selection with `if(POLICY ...)` for the supported minimum and
  keep package-config policy changes local to the included config scope.
- A checker run with `cmake -P` has no `cmake_minimum_required()`. With
  CMP0012 OLD, `while(TRUE)`/`if(TRUE)` treats `TRUE` as an undefined
  variable and a TRUE-valued variable as an undefined name; use
  `while(1)`/`if(1)` and declare `cmake_policy(SET CMP0012 NEW)` before any
  boolean-valued branch. A Debian CMake 3.x packaging job can fail or
  silently weaken a checker that passes under a newer local CMake (CE-071).
- `tests/check-build-system.cmake` anchors each `add_test(NAME)` to its own
  `set_tests_properties` call, detects the two-statement
  `temp_directory_path()` form, accepts `RUN_SERIAL` as well as the shared
  resource lock, and pins `I2PD_OPENSSL_EXPECT_MAJOR`. `string(FIND)` has no
  start offset; slice the suffix and convert the relative match.
- The manual Linux platform lanes are two branch workflows: latest Homebrew
  `openssl@3` and `openssl@4`, each with GCC and Clang. They consume bottled
  dependencies and verify the installed OpenSSL matches the formula; there is
  no pinned source-built OpenSSL lane anymore.

- Man pages belong to their component on every non-Android platform. The
  install rules are guarded by `NOT ANDROID`, not `UNIX`, and
  `tests/check-build-system.cmake` rejects a UNIX-only guard.

- In `install(TARGETS ...)`, assign named components on each `ARCHIVE`,
  `LIBRARY` and `RUNTIME` artifact group when consumers install components
  separately. The exported target can otherwise refer to a static archive
  that was omitted from the selected component; the installed-consumer lane
  must inspect both the staged files and the imported target closure.
- `tests/check-build-system.cmake` also pins the `Expected.h` include-interface
  rationale in `build/CMakeLists.txt`. When reflowing that comment, preserve
  the recognizable `Expected.h lives in libi2pd` marker or update the checker
  in the same change; a failed marker check is not itself a compiler error.
- Keep platform-specific test fixtures and helper functions inside the same
  preprocessor branch as their consumers. Windows Clang warns on POSIX-only
  symlink helpers compiled outside `_WIN32` guards even when those helpers are
  never called on Windows.
- CMake 3.30+ warns when CMP0167 is unset at `find_package(Boost)`. Set the
  policy to NEW only when `POLICY CMP0167` exists; this selects Boost's config
  package on newer CMake while preserving the bundled `FindBoost` path on the
  supported CMake 3.24 floor. Keep Boost component and target closure checks.

- `i2pd_apply_dialect()` is the single compile contract for capability macros,
  `BOOST_ASIO_HAS_SNPRINTF` and the Windows SDK macros. `libi2pd` publishes it,
  `i2pd_privsep`/`i2pd-tui` consume it privately. `libi2pd` exposes one merged
  Windows import list (`ws2_32 mswsock iphlpapi shell32 advapi32`); `i2pd` adds
  only `user32 ole32 uuid` and `WIN32_APP`. Do not reintroduce `wsock32`,
  `crypt32` or per-tool copies of the WSA libraries.
- `WITH_STATIC` is rejected with sanitizer options and the Android JNI library.
  The static library-suffix override is restored after dependency discovery so
  tools/tests/TUI keep their normal search suffixes. `CheckAtomic` reports
  `I2PD_ATOMIC_LIBRARIES` and restores `CMAKE_REQUIRED_LIBRARIES`.
- Boost.Container is an optional component of the torrent graph: static
  Boost.JSON needs its compiled `pmr` symbols, shared builds normally resolve
  it transitively. Keep it optional in both `build/CMakeLists.txt` and the
  installed `i2pdConfig.cmake`.
- `i2pd_privsep` is exported because static `libi2pdclient` records a
  `LINK_ONLY` edge. Its headers are installed under `include/privsep/` and its
  include interface is PUBLIC; do not drop the export without replacing that
  static-link edge.
- `i2pdConfig.cmake` requests the `Libraries`/`Development` package components,
  keeps the zlib and Boost floors, requests both OpenSSL components and treats
  a missing Development component as a normal not-found result instead of a
  fatal `set_and_check` abort. It preserves whether the producer linked
  `Boost::Container` by adding it to required components instead of leaving it
  only optional.
- The `default`/`portable`/`ci-linux` presets use schema 5 (CMake 3.25) and
  expose install presets; `portable` disables tests. Keep presets in sync with
  the documented option defaults.

- `test-datagram-receiver-lifecycle` and `test-netdb-stop-admission` join the
  full manual CTest/sanitizer inventory with i2p/security/memory labels. The
  NetDb fixture opens admission with no worker, avoiding reseed/network startup;
  it does not establish full daemon restart correctness.


- CONC-010 uses immutable process-local profile-root authority and flushed
  same-directory replacement; storage IO/cleanup is serialized and shutdown
  drains postponed updates after producers stop. Cross-process ownership,
  abandoned staging cleanup and retained external mutators remain open.
  `test-router-profile-storage` is prepared, not executed.


- `routerinfo-fixture` is a BUILD_TESTING-only helper outside the installed
  tools inventory. Its production serializer signs only public test data in
  the CI work directory. Pass its exact target path to `tools-smoke`; keep
  `test-router-profile-race` and `test-android-daemon-lifecycle` in host CTest.
- Boost.JSON and Boost.URL require compiled implementations: torrent builds
  link `Boost::json`/`Boost::url`, and the installed config re-finds the same
  enabled components. Header discovery alone cannot establish link closure.
  `test-boost-linkage` and the manual installed-consumer lane cover both paths.
- Windows SDK macros are PUBLIC core usage requirements; `WIN32_APP` remains
  PRIVATE. MinGW hardening uses PE flags, MSVC uses `/GS`, `/sdl`, `/guard:cf`,
  `/DYNAMICBASE`, `/NXCOMPAT` and 64-bit `/HIGHENTROPYVA`, while Unix uses ELF
  `-z` flags. Keep the supported compiler floor and static build-system
  contract aligned when changing this matrix.
- OpenBSD base ncurses is wide-character capable but installs `ncurses.h`
  directly and exposes `libncursesw` as a link to `libcurses`; CMake's
  `CURSES_NEED_WIDE` search only accepts the `ncursesw/` header layout. The
  build clears the cached Curses finder results before the retry, probes the
  first resolved `CURSES_LIBRARIES` entry for `wadd_wch`, and unsets
  `CURSES_NEED_*` afterwards.
  The OpenBSD workflow must not `pkg_add ncurses` (no such package).
- Windows platform modules normally enable RC themselves. The explicit
  `include(CheckLanguage)`/`check_language(RC)` probe is defensive because
  `enable_language(... OPTIONAL)` is only a placeholder in CMake and still
  errors when no resource compiler exists; the resource is added only when
  `CMAKE_RC_COMPILER` is set, and `${LIBI2PD_DIR}` lets `Resource.rc2` include
  `version.h`.
- OpenSSL probe results are cache entries. `I2PD_OPENSSL_PROBE_STAMP` records
  the selected include dir/kind/version and clears every `I2PD_HAVE_*` when it
  changes. One combined link probe checks the actual headers+libraries; do not
  turn all probes back into compile-only checks. Both `SSL_set1_dnsname` and
  `SSL_set1_host` are probed; neither is optional at configure time.
- Every `I2PD_HAVE_*` OpenSSL capability macro has an `#ifndef … #define 0`
  fallback in `Crypto.h`. Keep `I2PD_HAVE_SSL_SET1_DNSNAME` and
  `I2PD_HAVE_OPENSSL_MLKEM_H` there: the former selects OpenSSL 4's
  replacement for the deprecated `SSL_set1_host`, the latter gates LibreSSL
  ML-KEM on the separate header.
- `language-modernization-static` is a compile-free but literal contract: it
  pins C++23/Java 25 levels, `minSdk 29`, the availability matrix and named
  seams (`Modern.h`, `ITransportConnector`, `jthread`/`stop_token`,
  `GetSigningKeySizes`, `RouterCommand`, `LogLevel`, `switch (command)`).
  Renaming or moving a seam requires updating the check in the same change.
- Keep the `Tui`/`Runtime`/`Libraries`/`Development`/`Tools`/`Documentation`
  components and exclusive `Service` selection coherent with packaging.
- CMake is primary and Ninja is the default; the root Makefile remains a POSIX
  front-end. Do not reintroduce GNU make or hidden source globs/downloads.
- Missing Perl announces that the static interop/doc/i2pdctl checks are not
  registered; `I2PD_REQUIRE_PERL=ON` makes that a configure error. Likewise
  `I2PD_PERL_CRITIC=ON` now fails when `perlcritic` is unavailable instead of
  silently skipping the requested check.
- `i18n-static` pins native catalog registration, TUI `libi2pdlang` linkage and
  Android locale metadata; a new language/catalog must update it and its CTest
  registration in the same change.
- Android defaults to the arm64-v8a ABI because only that vcpkg prefix is
  maintained; `-Pi2pd.abis=` overrides it. Gradle passes
  `-DANDROID_STL=c++_shared` and the wrapper sets
  `CMAKE_FIND_ROOT_PATH_MODE_{LIBRARY,INCLUDE,PACKAGE}=BOTH`; the JNI target no
  longer compiles the AF_UNIX TUI server.
- Configure/build/CTest, component consumers and OpenSSL/LibreSSL lanes remain
  pending manual CI.

- Android Java 25: `sourceCompatibility`/`targetCompatibility` 25 and the exact
  JDK 25 toolchain are pinned. The Java probe must dex **all** classes and
  require DEX 039 at `--min-api 29`; the packaged DEX must not contain
  `java/lang/Record`, `ObjectMethods`, `SwitchBootstraps` or `MatchException`.
  AGP's D8/R8 artifact is unpinned and remains a manual-CI assumption, as do
  Lint class-file-69 handling and platform-37 resolution. Never lower Java to
  make Kotlin/AGP pass; use the documented built-in-Kotlin disablement.

- CTest registration goes through `i2pd_add_test()`; every C++ test gets
  `TIMEOUT ${I2PD_TEST_TIMEOUT}` (120 s, 300 s with any sanitizer). Tests that
  fork a sandbox/privileged worker or own a storage worker are
  `RUN_SERIAL`; the remaining fixed `/tmp` tests share the
  `openi2pd-fixed-tmp` resource lock so `ctest -j` is safe. Do not add a new
  test without a label, a timeout and a parallel-safety decision.
- Every executing CTest invocation in a workflow uses `-j` (where safe),
  `--no-tests=error` and `--output-junit`; JUnit/CTest logs are uploaded as
  evidence. `tools/scripts/check-workflows.pl` (CTest `workflow-static`)
  rejects other triggers, `continue-on-error` and any ctest command missing
  those flags.
- `i2pd_enable_test_assertions()` is mandatory for assert-based executables, including
  `test-tools-getopt` and the libFuzzer harnesses built with
  `RelWithDebInfo`; its source-header policy keeps MSVC Release assertions
  active without conflicting command-line macros. Use
  `i2pd_enable_sanitizers()` for the sanitizer flags;
  do not hand-roll a second sanitizer matrix.
- `test-x25519-rfc7748` is the provider-independent RFC 7748 KAT. Keep
  known-answer tests free of generated identities and wall-clock/network
  dependencies; a random fixture cannot pin a wire vector. The pure
  `ValidateSSU2PayloadBlocks`/`ParseDatabaseSearchReply` seams are the model
  for socket-free negative matrices; do not require a router for a parser
  contract.
- Keep ASan, UBSan, combined ASan/UBSan, standalone LSan and TSan in
  separate trees. `build/cmake/Hardening.cmake` checks that LSan links
  and rejects other sanitizers in that configuration. Sanitizer CTest is
  serial (`-j 1`) with 300 s per-test budgets, release/platform lanes may use
  `-j 2` only with `RUN_SERIAL`/`RESOURCE_LOCK`. `tools-regressions` has its
  own 600 s budget and `tools-inventory` 30 s, so the 120 s default is not a
  universal cap.
- Trace `WITH_HARDENING` through `i2pd_warnings` on libraries and
  executables. Keep architecture probes local to supported toolchains
  and honor distribution fortification levels. Check the ELF policy
  against the linked Linux application and installed images. Do not
  infer hardware enforcement from a flag or an SDK declaration.
  Include the reduced job with the directory PIC default off. After
  a successful PIE probe the explicit hardening policy takes precedence.
  Pass probe-only warning flags to `check_linker_flag` itself on 3.24.
- The fuzzer inventory is a four-way contract: `tests/fuzz/*.cpp`,
  `tests/CMakeLists.txt`, `.github/workflows/validation.yml` and the target list in
  `docs/testing.md` (enforced by `check-build-system.cmake`). Fifteen targets
  are current; adding one requires all four places plus a CTest smoke entry,
  a checked-in `tests/fuzz/corpus/<target>/` seed (<=64 KiB, non-secret), a
  per-target `-max_len`/`-artifact_prefix` and a `validation.yml` run-loop entry.
  The manual workflow applies one global `-max_len=65536`; do not treat it as
  a substitute for the per-target CTest bound (notably `fuzz-signature-der`).


- Preset schema 5 uses `installPresets`, which requires CMake 3.25 even though
  the project configures at the 3.24 floor. Keep
  `CMakePresets.cmakeMinimumRequired.minor` at 25 and document the split.
- A compile-only OpenSSL probe cannot see a missing header for a type used
  later in the same snippet. The combined linked probe must include every
  header it calls into (`<openssl/bn.h>` for `BIGNUM`/`BN_free`,
  `<openssl/kdf.h>` for the KDF surface) or every OpenSSL lane fails
  configure with a misleading "no linked modern API" error.
- `libi2pd` owns `${I2PD_EXTRA_LIBS}` (libatomic when the host needs it);
  `i2pd_privsep` and both TUI backends use atomics too and must inherit it.
  The exported `i2pd_privsep` archive also needs its PUBLIC `libi2pd` edge so
  an installed consumer links the core symbols.
- Install each file from exactly one component. `tools/LICENSE` is installed
  as `LICENSE.i2pd-tools` by `Documentation` when docs are enabled and by
  `Tools` only when `I2PD_INSTALL_DOCS=OFF`; two rules for one destination
  make per-component installs race.


- Static archives are single-pass: list the dependent `libssl` before
  `libcrypto` in `CMAKE_REQUIRED_LIBRARIES`, and keep the order in both probe
  stages. Shared builds hide the defect; only the Alpine `WITH_STATIC` lane
  exposes it (`CE-004`).
- Save and restore `CMAKE_REQUIRED_INCLUDES`, `CMAKE_REQUIRED_LIBRARIES`,
  `CMAKE_REQUIRED_LINK_OPTIONS` and the original
  `CMAKE_TRY_COMPILE_TARGET_TYPE` around the linked probe. Do not re-read
  variables after unsetting them; later `check_library_exists` must still use
  an executable probe.
- Boost.Asio API floor: use the project's address-format helpers instead
  of depending on deprecated `to_string(error_code&)` overloads.
  For `basic_waitable_timer`, use the
  non-deprecated `cancel()`/`cancel_one()` API: Boost 1.74 documented a
  deprecated error-code overload, but newer releases remove it. Use
  `i2p::util::net::FormatAddress`/`FormatEndpoint` and `cancel()` directly
  (`CE-002`, `CE-008`).
  Compare the [1.74 timer reference](https://www.boost.org/doc/libs/1_74_0/doc/html/boost_asio/reference/basic_waitable_timer/cancel.html)
  with the [current timer reference](https://www.boost.org/doc/libs/latest/doc/html/boost_asio/reference/basic_waitable_timer/cancel.html)
  when reviewing compatibility. Socket `cancel(error_code&)` remains a
  separate API; do not remove its nonthrowing error path indiscriminately.
- The manual source-docs job must create the gitignored
  `docs/generated/source-api` before Doxygen. `WARN_AS_ERROR` turns a missing
  output directory into a job failure (`CE-003`).


- Doxygen treats `<word>` in comments as an XML/HTML tag under
  `WARN_AS_ERROR`. Escape placeholders as `&lt;...&gt;` (or avoid angle
  brackets) in headers/protocol prose; comments-only edits can otherwise fail
  the source-docs lane (CE-012).

- The combined linked OpenSSL probe must reference every selected
  capability branch (`ASN1_STRING_get0_data`/`ASN1_STRING_length`,
  `EVP_EC_gen`, the chosen `SSL_set1_*` hostname setter and SipHash when
  probed), not only provider fetches. When the producer links
  `Boost::Container`, append it to the exported required Boost
  components instead of leaving it only optional in the installed
  package config. Helper test executables and interop peers must receive
  `i2pd_enable_test_assertions()`; the static RPM must install
  `contrib/static/BUNDLED-NOTICES`. Escape literal CMake variable
  references (`\${...}`) inside checker needles so they are not expanded
  before matching.
- Installed `i2pdConfig.cmake` must enforce the same OpenSSL/LibreSSL
  backend kind and version floor as the producer by reading the selected
  `${OPENSSL_INCLUDE_DIR}/openssl/opensslv.h`; never rely on
  `FindOpenSSL`'s reported version alone (LibreSSL reports 2.0.0). Use the
  imported `OpenSSL::SSL`/`OpenSSL::Crypto` targets in linked probes so
  transitive platform/thread/dl dependencies are preserved, and keep the
  compile-only static-library probe independent. `WindowsManual.cmake` uses
  an explicit checked-in man-page inventory, not configure-time globs; the
  static checker must scan every `build/cmake/*.cmake` module too. Static
  Debian copyright fragments appended by `package.sh` must form a complete
  DEP-5 `Files` stanza with `Copyright`/`License` and matching license
  paragraph.

- December 2026 audit follow-up: `test-tools-getopt` links `i2pd_warnings`
  like other first-party targets; the `Documentation` component excludes internal TSV tables;
  Android Gradle accepts only `arm64-v8a`/`x86_64`; fuzzer inventory checks
  parse build-target and run-loop lists separately; OpenSSL 4.1 is recorded
  in moving 4.x lanes while 4.0.x remains a coverage gap. Expected negative
  OpenSSL/LibreSSL probes (for example LibreSSL-only ML-KEM header) are not
  compiler warnings.

## Do not

- Do not configure, build, run CTest, `make`, Ninja, Gradle, sanitizers,
  fuzzers, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare compile-free structural checks for manual-only CI and use only
  static source inspection and read-only Git checks locally.
- Do not reintroduce GNU make, the HTTP console, web assets, submodules or
  hidden downloads.
- Do not weaken hardening/sanitizer checks or suppress warnings to force a
  build.
- Do not make an option silently change a wire/persisted format or a security
  boundary.
- Keep every workflow, including the compile-free `agent-maintenance.yml`
  gate, manual-only (`workflow_dispatch`; `workflow_call` only in dedicated
  reusable workflows invoked manually). Use `openi2pd-ci` for workflow trigger policy
  and validation.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Keep `build-system-static` assertions coherent for source lists, dependency
  floors, removed fallbacks, test inventory, install components and options.
  Keep `agent-skills-static` coherent when a test or workflow path is referenced
  by a skill, and `language-modernization-static` coherent when a modernization
  seam/path is renamed or moved.
- Register tests with the correct labels and platform conditions.
- Verify configure lines by inspection for Linux/Clang, Linux/GCC, OpenBSD,
  Windows/MSYS2, MSVC, Android and sanitizer jobs.
- Add a CTest smoke or static check when the graph change is not exercised by
  an existing target.
- Record compilation/tests as pending until the manual workflows pass.

## Tracking

Use `BUILD`/`DEPS`/D or the architecture area. Record target/option changes,
consumers, test registration and platform lanes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

`WITH_FUZZERS=ON` requires `WITH_TORRENTS=ON` as well as
`BUILD_TESTING=ON`, ASan and UBSan. The three torrent fuzz targets
compile to no-op stubs under `NO_TORRENTS`; reject that configuration
instead of accepting false coverage. The Android configuration in the
top-level CMake graph must match the Gradle wrapper: host libraries,
tools, tests and binaries are disabled, Torrents and UPnP are enabled,
and the wrapper prepends its dependency prefix instead of discarding a
caller-provided `CMAKE_PREFIX_PATH`.

Compile-free recursive inventories set `CMP0009 NEW` before
`file(GLOB_RECURSE ...)`, including helper scripts included from other
static checks, so directory symlinks are not followed.

## References

- [Build matrix](references/build-matrix.md)
- [Build system](../../../docs/build-system.md)
- [Dependencies](../../../docs/dependencies.md)
- [Global policy](../../../AGENTS.md)

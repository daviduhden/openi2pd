# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check build system.
#
# Static CMake check of the build-system contract: POSIX make syntax,
# Ninja defaults, dependency floors and the absence of hidden downloads,
# globs, hardcoded prefixes and removed compatibility branches.
#

# Standalone scripts run with `cmake -P` have no
# cmake_minimum_required(). CMP0012 OLD treats TRUE/FALSE as
# variable names, so a boolean-valued condition would silently
# take the wrong branch on a CMake 3.x host.
cmake_policy(SET CMP0012 NEW)
# Recursive source inventories must not follow directory symlinks.
cmake_policy(SET CMP0009 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing build-system file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(assert_absent text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: found forbidden '${needle}'")
  endif()
endfunction()

function(assert_present text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing required '${needle}'")
  endif()
endfunction()

set(root_makefile "${PROJECT_ROOT}/Makefile")
set(test_makefile "${PROJECT_ROOT}/tests/Makefile")
set(top_cmake "${PROJECT_ROOT}/build/CMakeLists.txt")
set(tools_cmake "${PROJECT_ROOT}/tools/CMakeLists.txt")
set(tests_cmake "${PROJECT_ROOT}/tests/CMakeLists.txt")
set(android_cmake "${PROJECT_ROOT}/android/app/src/main/cpp/CMakeLists.txt")
set(mingw_helper "${PROJECT_ROOT}/build/build_mingw.cmd")
set(miniupnpc_module "${PROJECT_ROOT}/build/cmake_modules/FindMiniUPnPc.cmake")
set(check_atomic "${PROJECT_ROOT}/build/cmake_modules/CheckAtomic.cmake")
set(crypto_header "${PROJECT_ROOT}/libi2pd/Crypto.h")
set(crypto_source "${PROJECT_ROOT}/libi2pd/Crypto.cpp")
set(famtool_source "${PROJECT_ROOT}/tools/famtool.cpp")
set(endian_header "${PROJECT_ROOT}/libi2pd/I2PEndian.h")
set(sam_source "${PROJECT_ROOT}/libi2pd_client/SAM.cpp")
set(timestamp_source "${PROJECT_ROOT}/libi2pd/Timestamp.cpp")
set(util_source "${PROJECT_ROOT}/libi2pd/util.cpp")
set(win32_netstate "${PROJECT_ROOT}/Win32/Win32NetState.cpp")
set(upnp_source "${PROJECT_ROOT}/daemon/UPnP.cpp")
set(rpm_spec "${PROJECT_ROOT}/contrib/rpm/i2pd.spec")
set(rpm_git_spec "${PROJECT_ROOT}/contrib/rpm/i2pd-git.spec")
set(presets_file "${PROJECT_ROOT}/build/CMakePresets.json")
set(fuzz_workflow "${PROJECT_ROOT}/.github/workflows/validation.yml")
set(openbsd_imsg_source "${PROJECT_ROOT}/privsep/OpenBSDImsg.cpp")

read_required("${root_makefile}" root_make)
read_required("${test_makefile}" test_make)
read_required("${top_cmake}" top_cmake_text)
read_required("${tools_cmake}" tools_cmake_text)
read_required("${tests_cmake}" tests_cmake_text)
read_required("${PROJECT_ROOT}/build/cmake/Hardening.cmake" protections)
read_required("${PROJECT_ROOT}/build/cmake/HardenedHeaders.h" hardened_headers)
read_required("${PROJECT_ROOT}/tests/check-elf-hardening.cmake" elf_policy)
read_required("${PROJECT_ROOT}/contrib/ci/linux-worker-tests.sh" worker_recheck)
read_required("${PROJECT_ROOT}/.github/workflows/build-linux.yml" linux_image_ci)
read_required("${PROJECT_ROOT}/.github/actions/linux-openssl-build/action.yml" linux_branch_ci)
read_required("${fuzz_workflow}" sanitizer_ci)
foreach(contract IN ITEMS "i2pd_extend_hardening(i2pd_warnings)" "i2pd_check_leak_sanitizer()"
    "option(WITH_LEAKSANITIZER" [=[target_link_options(${target} PRIVATE -fsanitize=leak)]=])
  assert_present("${top_cmake_text}" "${contract}" "Target hardening and sanitizer integration")
endforeach()
assert_absent("${top_cmake_text}" "INTERFACE _FORTIFY_SOURCE=2" "Preserve distribution fortification levels")
assert_present("${hardened_headers}" "(_FORTIFY_SOURCE + 0) < 2" "Preserve stronger definitions")
foreach(contract IN ITEMS [=[check_linker_flag(CXX "${probe_options}" ${answer})]=]
    "list(APPEND probe_options /WX)" [=[list(APPEND probe_options "LINKER:--fatal-warnings")]=]
    [=[target_link_options(${target} INTERFACE "${option}")]=]
    "check_cxx_compiler_flag(" "check_pie_supported(LANGUAGES CXX"
    [=[unset(${answer})]=] [=[unset(${answer} CACHE)]=]
    "set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)" "unset(I2PD_HAVE_STANDALONE_LSAN)"
    "set(CMAKE_POSITION_INDEPENDENT_CODE ON PARENT_SCOPE)"
    [=[set(CMAKE_CXX_LINK_PIE_SUPPORTED "${CMAKE_CXX_LINK_PIE_SUPPORTED}" PARENT_SCOPE)]=]
    "$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include" "$<COMPILE_LANGUAGE:CXX>:"
    "INTERFACE_POSITION_INDEPENDENT_CODE ON" "CMAKE_CURRENT_FUNCTION_LIST_DIR" "-z,noexecstack"
    "-mbranch-protection=standard" "-fcf-protection=full" "/CETCOMPAT" "LINKER:--high-entropy-va"
    "-fstack-clash-protection" "-ftrivial-auto-var-init=zero" "CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=leak"
    "__lsan_do_recoverable_leak_check()" "if(NOT I2PD_HAVE_STANDALONE_LSAN)")
  assert_present("${protections}" "${contract}" "Toolchain protection capability checks")
endforeach()
foreach(contract IN ITEMS "elf-hardening-policy" "test-openssl-capabilities-restricted"
    "COMMAND test-openssl-capabilities --restricted-provider")
  assert_present("${tests_cmake_text}" "${contract}" "Hardening regression registration")
endforeach()
foreach(contract IN ITEMS "GNU_STACK" "GNU_RELRO" "BIND_NOW" "TEXTREL" "writable_code"
    "executable_code" "interpreter" "PIE" "Flags: NOW PIE" "Shared library: [(BIND_NOW)]")
  assert_present("${elf_policy}" "${contract}" "Linked ELF policy")
endforeach()
foreach(contract IN ITEMS "-DWITH_HARDENING=ON -DWITH_TORRENTS=ON"
    "-DWITH_LIBRARY=ON -DWITH_BINARY=ON -DWITH_HARDENING=ON"
    "-DWITH_HARDENING=ON -DCMAKE_POSITION_INDEPENDENT_CODE=OFF"
    [=[-DIMAGE="$PWD/build-floor/$name" -P tests/check-elf-hardening.cmake]=]
    [=[-DIMAGE="$PWD/build-no-torrents/i2pd" -P tests/check-elf-hardening.cmake]=]
    [=[-DIMAGE="$prefix/bin/$name" -P tests/check-elf-hardening.cmake]=]
    "steps.floor_build.outcome == 'success'" "steps.floor_results.outcome == 'success'"
    "steps.reduced_build.outcome == 'success'"
    "linux-worker-tests.sh build-no-torrents reduced")
  assert_present("${linux_image_ci}" "${contract}" "Linux installed binaries and reduced worker checks")
endforeach()
foreach(contract IN ITEMS "-DWITH_HARDENING=ON" "linux-worker-tests.sh build-output full"
    [=[-DIMAGE="$PWD/build-output/$name" -P tests/check-elf-hardening.cmake]=])
  assert_present("${linux_branch_ci}" "${contract}" "OpenSSL branch executable and worker checks")
endforeach()
foreach(contract IN ITEMS
    "name: asan\n            flags: \"-DWITH_ADDRSANITIZER=ON\""
    "name: asan-ubsan\n            flags: \"-DWITH_ADDRSANITIZER=ON -DWITH_UNDEFSANITIZER=ON\""
    "name: lsan\n            flags: \"-DWITH_LEAKSANITIZER=ON\""
    "name: ubsan\n            flags: \"-DWITH_UNDEFSANITIZER=ON\""
    "name: tsan\n            flags: \"-DWITH_THREADSANITIZER=ON\""
    [=[LSAN_OPTIONS: ${{ matrix.lsan_options }}]=] "detect_leaks=1:exitcode=23"
    [=[export OPENSSL_ROOT_DIR="$TSAN_OPENSSL_PREFIX"]=]
    [=[export OPENSSL_MODULES="$TSAN_OPENSSL_PREFIX/lib/ossl-modules"]=]
    [=[export LD_LIBRARY_PATH="$TSAN_OPENSSL_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"]=]
    [=[--output-junit "$PWD/ctest-sanitizers-${SANITIZER_NAME}.xml" || suite_status=$?]=]
    "linux-worker-tests.sh build-sanitizers full" [=[exit "$suite_status"]=])
  assert_present("${sanitizer_ci}" "${contract}" "Separate sanitizer and unprivileged runs")
endforeach()
foreach(contract IN ITEMS "--clear-groups" "--no-new-privs" "--bounding-set=-all" "--summary-junit"
    "test-privsep-worker-identity" "test-privsep-credentials" "test-torrent-storage-worker"
    "test-torrent-storage-lifecycle" "test-router-storage" "test-datastorage-worker"
    "test-datastorage-client" [=[full) set -- "$@" test-torrents-dht-persistence]=]
    "reduced)" [=[LSAN_OPTIONS="${LSAN_OPTIONS:-}"]=] [=[TSAN_OPTIONS="${TSAN_OPTIONS:-}"]=]
    [=[OPENSSL_MODULES="$OPENSSL_MODULES"]=] [=[LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}"]=]
    [=[--no-tests=error --output-junit "$raw" || result=$?]=]
    [=[perl tests/interop/check-ctest-verdicts.pl --summary-junit "$raw" "$@" > "$summary"]=]
    [=[exit "$result"]=])
  assert_present("${worker_recheck}" "${contract}" "Linux worker recheck coverage")
endforeach()
assert_absent("${worker_recheck}" "present+=" "A missing worker test is a failure")
assert_present("${top_cmake_text}" "target_link_libraries(i2pd PRIVATE user32 ole32 uuid gdi32)"
  "Windows desktop window and font APIs require explicit system libraries")

# Experimental ports must opt in explicitly and link against the target
# SDK. A header-only or archive-only probe cannot certify these calls.
read_required("${PROJECT_ROOT}/build/cmake/UnixPort.cmake" unix_probes)
read_required("${PROJECT_ROOT}/.github/workflows/build-unix-ports.yml" unix_ci)
read_required("${PROJECT_ROOT}/contrib/ci/unix-port-test.sh" unix_driver)
read_required("${PROJECT_ROOT}/tests/interop/check-ctest-verdicts.pl" unix_verdicts)
foreach(contract IN ITEMS
    [=[option(I2PD_EXPERIMENTAL_UNIX "Allow development builds on FreeBSD, NetBSD and macOS" OFF)]=]
    [=[if(NOT I2PD_EXPERIMENTAL_UNIX OR NOT CMAKE_SYSTEM_NAME MATCHES "^(FreeBSD|NetBSD|Darwin)$")]=]
    [=[if(I2PD_UNIX_PORT AND NOT I2PD_SERVICE_MANAGER STREQUAL "none")]=]
    "i2pd_check_unix_port()" "i2pd_check_port_terminal(_i2pd_has_wide_ncurses)"
    "privsep/FreeBSDSandbox.cpp")
  assert_present("${top_cmake_text}" "${contract}" "Unix port admission or target contract")
endforeach()
foreach(contract IN ITEMS
    "set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)" "i2p::ipc::HasUnixPeerCredentials"
    "cap_enter()" "cap_ioctls_limit(" "cap_fcntls_limit(" "LOCAL_CREDS_PERSISTENT"
    "if(NOT I2PD_PORT_HAS_UNIX_PEER)" "if(NOT I2PD_PORT_HAS_CAPSICUM)"
    "wadd_wch(" "wget_wch(")
  assert_present("${unix_probes}" "${contract}" "Unix port API probes")
endforeach()
foreach(contract IN ITEMS
    "test-unix-port-policy" "test-freebsd-capsicum" "test-unix-peer"
    "test-unix-interfaces" "test-tunnel-storage-scan" "test-tunnel-config-input"
    "test-routerinfo-update-transaction" "unix-services-static")
  assert_present("${tests_cmake_text}" "${contract}" "Unix port regression registration")
  assert_present("${unix_verdicts}" "${contract}" "Unix port verdict inventory")
endforeach()
foreach(contract IN ITEMS "entry: build-unix-ports.yml"
    "uses: ./.github/workflows/reusable-supervisor.yml"
    "needs.supervisor.outputs.attempt == github.run_attempt"
    "persist-credentials: false" "fail-fast: false")
  assert_present("${unix_ci}" "${contract}" "Unix port campaign approval or visibility")
endforeach()
foreach(contract IN ITEMS "--unix-tests" "--tests-from-file" "--no-tests=error" "--output-junit" "--summary-junit")
  assert_present("${unix_driver}" "${contract}" "Unix port mandatory tests and summary")
endforeach()

# The CMake project starts in build/, not at the repository root.
# Pin the registered invocation as well as the direct workflow command.
assert_present("${tests_cmake_text}"
  "add_test(NAME addressbook-rearm-lifetime-static\n  COMMAND \"\${CMAKE_COMMAND}\"\n    \"-DSOURCE_DIR=\${PROJECT_ROOT}\""
  "AddressBook lifetime registration must read repository sources")
read_required("${PROJECT_ROOT}/docs/testing.md" testing_doc_text)
read_required("${android_cmake}" android_cmake_text)
read_required("${mingw_helper}" mingw_text)
read_required("${miniupnpc_module}" miniupnpc_text)
read_required("${check_atomic}" check_atomic_text)
read_required("${crypto_header}" crypto_header_text)
read_required("${crypto_source}" crypto_source_text)
read_required("${famtool_source}" famtool_text)
read_required("${endian_header}" endian_header_text)
read_required("${sam_source}" sam_text)
read_required("${timestamp_source}" timestamp_text)
read_required("${util_source}" util_text)
read_required("${win32_netstate}" win32_netstate_text)
read_required("${upnp_source}" upnp_text)
read_required("${rpm_spec}" rpm_text)
read_required("${rpm_git_spec}" rpm_git_text)
read_required("${presets_file}" presets_text)
read_required("${fuzz_workflow}" fuzz_workflow_text)
read_required("${PROJECT_ROOT}/build/cmake/WindowsManual.cmake" windows_manual_text)

# POSIX make has no ?= or GNU pattern/functions. The front-end must be
# usable with BSD make on OpenBSD.
foreach(make_text IN ITEMS "${root_make}" "${test_make}")
  assert_absent("${make_text}" "?=" "POSIX makefile uses non-POSIX conditional assignment")
  assert_absent("${make_text}" "wildcard(" "POSIX makefile uses GNU wildcard")
  assert_absent("${make_text}" "$(wildcard" "POSIX makefile uses GNU wildcard")
  assert_absent("${make_text}" "patsubst" "POSIX makefile uses GNU patsubst")
  assert_absent("${make_text}" "$(patsubst" "POSIX makefile uses GNU patsubst")
  assert_absent("${make_text}" "shell(" "POSIX makefile uses GNU shell")
  assert_absent("${make_text}" "$(shell" "POSIX makefile uses GNU shell")
  assert_absent("${make_text}" "ifeq" "POSIX makefile uses GNU ifeq")
  assert_absent("${make_text}" "ifneq" "POSIX makefile uses GNU ifneq")
endforeach()

foreach(target IN ITEMS "configure:" "build:" "test:" "install:" "tools:" "check:")
  string(FIND "${root_make}" "${target}" target_position)
  if(target_position EQUAL -1)
    message(FATAL_ERROR "Root POSIX Makefile is missing target '${target}'")
  endif()
endforeach()
foreach(target IN ITEMS "all:" "configure:" "build:" "test:" "check:" "clean:")
  string(FIND "${test_make}" "${target}" target_position)
  if(target_position EQUAL -1)
    message(FATAL_ERROR "tests/Makefile shim is missing target '${target}'")
  endif()
endforeach()
assert_present("${test_make}" "\"\${MAKE}\" -C \"..\" "
  "tests/Makefile must forward to the root front-end instead of duplicating configuration")
assert_absent("${test_make}" "CMAKE_GENERATOR = Ninja"
  "tests/Makefile must not carry a second CMake configuration")
string(FIND "${root_make}" "CMAKE_GENERATOR = Ninja" root_generator)
if(root_generator EQUAL -1)
  message(FATAL_ERROR "POSIX Makefile must default to the Ninja CMake generator")
endif()

# No configure-time downloads, globs or hidden source trees in any
# maintained CMake entry point.
foreach(cmake_text IN ITEMS "${top_cmake_text}" "${tools_cmake_text}" "${tests_cmake_text}" "${android_cmake_text}"
    "${miniupnpc_text}")
  assert_absent("${cmake_text}" "file(DOWNLOAD" "CMake fetches files")
  assert_absent("${cmake_text}" "ExternalProject" "CMake uses ExternalProject")
  assert_absent("${cmake_text}" "FetchContent" "CMake uses FetchContent")
  assert_absent("${cmake_text}" "git clone" "CMake clones a repository")
  assert_absent("${cmake_text}" "file(GLOB" "CMake uses a source glob")
endforeach()

# Maintained helper CMake modules follow the same rule. The Windows
# manual once discovered its inputs with a configure-time recursive
# glob outside the list above.
file(GLOB _i2pd_module_cmake_files
  "${PROJECT_ROOT}/build/cmake/*.cmake"
  "${PROJECT_ROOT}/build/cmake_modules/*.cmake")
foreach(_module_cmake IN LISTS _i2pd_module_cmake_files)
  read_required("${_module_cmake}" _module_cmake_text)
  assert_absent("${_module_cmake_text}" "file(DOWNLOAD"
    "Helper CMake module fetches files")
  assert_absent("${_module_cmake_text}" "ExternalProject"
    "Helper CMake module uses ExternalProject")
  assert_absent("${_module_cmake_text}" "FetchContent"
    "Helper CMake module uses FetchContent")
  assert_absent("${_module_cmake_text}" "git clone"
    "Helper CMake module clones a repository")
  assert_absent("${_module_cmake_text}" "file(GLOB"
    "Helper CMake module uses a source glob")
  assert_absent("${_module_cmake_text}" "string(TIMESTAMP"
    "Helper CMake module embeds a build timestamp")
  assert_absent("${_module_cmake_text}" "file(TIMESTAMP"
    "Helper CMake module reads a build timestamp")
endforeach()

# Platform-independent dependency discovery: no injected prefixes.
foreach(path_needle IN ITEMS "/usr/include" "/usr/local/include" "/opt/local/include" "SystemDrive" "C:\\msys64")
  assert_absent("${miniupnpc_text}" "${path_needle}" "MiniUPnPc finder hardcodes an installation path")
  assert_absent("${top_cmake_text}" "${path_needle}" "Top-level CMake hardcodes an installation path")
  assert_absent("${tools_cmake_text}" "${path_needle}" "Tools CMake hardcodes an installation path")
  assert_absent("${tests_cmake_text}" "${path_needle}" "Tests CMake hardcodes an installation path")
  assert_absent("${android_cmake_text}" "${path_needle}" "Android CMake hardcodes an installation path")
endforeach()
# Reproducibility and caller-controlled search paths: the project must not
# embed the current clock or force dependency prefixes into a build.
foreach(_reproducible_text IN ITEMS "${top_cmake_text}" "${miniupnpc_text}")
  assert_absent("${_reproducible_text}" "string(TIMESTAMP"
    "CMake embeds a build timestamp")
  assert_absent("${_reproducible_text}" "file(TIMESTAMP"
    "CMake reads a build timestamp")
endforeach()
assert_absent("${top_cmake_text}" "set(CMAKE_PREFIX_PATH"
  "top-level CMake must not force dependency prefixes")
assert_absent("${top_cmake_text}" "set(CMAKE_FIND_ROOT_PATH"
  "top-level CMake must not force dependency search roots")

# Dependency floors and removed compatibility branches are part of the
# maintained contract. These are compile-free source checks.
foreach(required IN ITEMS "OpenSSL 3.0.2" "LibreSSL 4.0" "cmake_minimum_required(VERSION 3.24)" "I2PD_LIBRESSL_VERSION" "LIBRESSL_VERSION_TEXT"
    "I2PD_OPENSSL_KIND" "I2PD_OPENSSL_VERSION"
    "cmake_policy(SET CMP0144 NEW)" "cmake_policy(SET CMP0167 NEW)"
    "I2PD_OPENSSL_EXPECT" "I2PD_OPENSSL_EXPECT_MAJOR" "I2PD_HAVE_EVP_PKEY_IS_A" "I2PD_HAVE_EVP_KDF_FETCH"
    "I2PD_HAVE_EVP_EC_GEN" "I2PD_HAVE_SSL_SET1_DNSNAME" "I2PD_HAVE_SSL_SET1_HOST"
    "I2PD_HAVE_OPENSSL_MLKEM_H" "I2PD_OPENSSL_PROBE_STAMP" "I2PD_OPENSSL_LINK_OK"
    "check_language(RC)" "enable_language(RC)" "CMAKE_RC_COMPILER"
    "list(GET CURSES_LIBRARIES 0 _i2pd_curses_probe)"
    "check_library_exists(\"\${_i2pd_curses_probe}\" wadd_wch" "I2PD_CURSES_HAS_WIDE_ENTRY"
    "i2pd_apply_dialect(i2pd_privsep PRIVATE)" "i2pd_apply_dialect(libi2pd PUBLIC)"
    "Expected.h lives in libi2pd" "MiniUPnPc 2.2.6" "I2PD_ATOMIC_LIBRARIES"
    "WITH_STATIC cannot be combined" "I2PD_REQUIRE_PERL"
    "I2PD_PERL_CRITIC requires BUILD_TESTING=ON"
    "configure with -DWITH_UPNP=OFF"
    "OPENSSL_SSL_LIBRARY};\${OPENSSL_CRYPTO_LIBRARY")
  string(FIND "${top_cmake_text}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "CMake is missing dependency-floor marker '${required}'")
  endif()
endforeach()
foreach(required IN ITEMS "MINIUPNPC_API_VERSION" "LESS 17")
  string(FIND "${miniupnpc_text}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "MiniUPnPc finder is missing API-floor marker '${required}'")
  endif()
endforeach()

# Windows PE resources: every maintained executable target has its own
# VERSIONINFO block derived from version.h, and the resource scripts are
# only attached below the WIN32/RC guard. Distinct application ICOs are
# pending; the existing openi2pd.ico is the interim fallback.
foreach(required IN ITEMS
    "function(i2pd_attach_windows_resource"
    "if(NOT WIN32 OR NOT CMAKE_RC_COMPILER)"
    "LANGUAGE RC"
    "i2pd_attach_windows_resource(i2pd-tui"
    "Win32/ResourceTui.rc2"
    "i2pd_attach_windows_resource(i2pd-mail"
    "Win32/ResourceMail.rc2"
    "i2pd_attach_windows_resource(i2pd-irc"
    "Win32/ResourceIrc.rc2")
  assert_present("${top_cmake_text}" "${required}"
    "Windows executable resource attachment")
endforeach()
assert_present("${top_cmake_text}"
  "OBJECT_DEPENDS \"\${PROJECT_ROOT}/Win32/openi2pd.ico;\${PROJECT_ROOT}/Win32/Resource.rc2;\${PROJECT_ROOT}/libi2pd/version.h;\${PROJECT_ROOT}/Win32/resource.h;\${PROJECT_ROOT}/Win32/winres.h\""
  "Windows router resource must track its icon, nested version resource and headers")

set(windows_resource_specs
  "Resource.rc2|i2pd.exe|openi2pd I2P router|i2pd|I2PD_APP_ICON_ROUTER"
  "ResourceTui.rc2|i2pd-tui.exe|openi2pd terminal user interface|i2pd-tui|I2PD_APP_ICON_TUI"
  "ResourceMail.rc2|i2pd-mail.exe|openi2pd mail client|i2pd-mail|I2PD_APP_ICON_MAIL"
  "ResourceIrc.rc2|i2pd-irc.exe|openi2pd IRC client|i2pd-irc|I2PD_APP_ICON_IRC")
foreach(spec IN LISTS windows_resource_specs)
  string(REPLACE "|" ";" fields "${spec}")
  list(GET fields 0 resource_name)
  list(GET fields 1 original_filename)
  list(GET fields 2 file_description)
  list(GET fields 3 internal_name)
  list(GET fields 4 app_icon_define)
  read_required("${PROJECT_ROOT}/Win32/${resource_name}" windows_resource)
  assert_present("${windows_resource}"
    "PRODUCTVERSION I2PD_VERSION_MAJOR,I2PD_VERSION_MINOR,I2PD_VERSION_MICRO,I2PD_VERSION_PATCH"
    "Windows ${resource_name} product version")
  assert_present("${windows_resource}" [=[VALUE "CompanyName", "openi2pd"]=]
    "Windows ${resource_name} company identity")
  assert_present("${windows_resource}" [=[VALUE "ProductName", "openi2pd"]=]
    "Windows ${resource_name} product identity")
  assert_present("${windows_resource}" "VALUE \"FileDescription\", \"${file_description}\""
    "Windows ${resource_name} file description")
  assert_present("${windows_resource}" "VALUE \"InternalName\", \"${internal_name}\""
    "Windows ${resource_name} internal name")
  assert_present("${windows_resource}" "VALUE \"OriginalFilename\", \"${original_filename}\""
    "Windows ${resource_name} original filename")
  assert_present("${windows_resource}"
    [=[VALUE "LegalCopyright", "Copyright (C) 2013-2026, The PurpleI2P Project; Copyright (C) 2026, David Uhden Collado"]=]
    "Windows ${resource_name} legal copyright")
  assert_present("${windows_resource}" "VALUE \"ProductVersion\", I2PD_VERSION"
    "Windows ${resource_name} product version string")
  if(NOT resource_name STREQUAL "Resource.rc2")
    string(REPLACE "i2pd" "openi2pd" app_icon "${internal_name}")
    assert_present("${windows_resource}" [=[MAINICON ICON "openi2pd.ico"]=]
      "Windows ${resource_name} interim icon fallback")
    assert_present("${windows_resource}" "MAINICON ICON \"${app_icon}.ico\""
      "Windows ${resource_name} distinct icon path")
    assert_present("${windows_resource}" "defined(${app_icon_define})"
      "Windows ${resource_name} distinct icon selector")
  endif()
endforeach()
set(windows_installer_text "")
read_required("${PROJECT_ROOT}/build/win_installer.iss" windows_installer_text)
foreach(required IN ITEMS
    [=[#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-tui.ico"]=]
    [=[#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-mail.ico"]=]
    [=[#ifexist AddBackslash(SourcePath) + "..\Win32\openi2pd-irc.ico"]=]
    [=[#define I2Pd_TuiIcon "{app}\i2pd.exe"]=]
    [=[#define I2Pd_MailIcon "{app}\i2pd.exe"]=]
    [=[#define I2Pd_IrcIcon "{app}\i2pd.exe"]=]
    [=[IconFilename: {#I2Pd_TuiIcon}]=]
    [=[IconFilename: {#I2Pd_MailIcon}]=]
    [=[IconFilename: {#I2Pd_IrcIcon}]=])
  assert_present("${windows_installer_text}" "${required}"
    "Windows installer application icon selection")
endforeach()

assert_present("${root_make}" ".PHONY:" "POSIX Makefile must declare phony targets")
assert_present("${root_make}" "install: build" "POSIX make install must build first")
assert_present("${presets_text}" "\"generator\": \"Ninja\"" "CMake presets must default to Ninja")
assert_present("${presets_text}" "\"version\": 5" "CMake presets must use the CMake 3.25 schema")
assert_present("${presets_text}" "\"minor\": 25" "Preset schema 5 requires CMake 3.25 (installPresets)")
assert_present("${presets_text}" "\"installPresets\"" "CMake presets must expose the install path")
assert_present("${top_cmake_text}" "include(GNUInstallDirs)"
  "install destinations must use GNUInstallDirs")
assert_absent("${top_cmake_text}" "CMAKE_INSTALL_RUNSTATEDIR"
  "CMake must not reference or install into the service-managed runtime directory")
# Every default install destination is relative to the configured prefix
# (DESTDIR-compatible); absolute host paths belong only to explicit
# service-directory overrides supplied by the caller.
foreach(_absolute_destination IN ITEMS
    "DESTINATION /usr" "DESTINATION /etc" "DESTINATION /var"
    "DESTINATION \"/usr" "DESTINATION \"/etc" "DESTINATION \"/var")
  assert_absent("${top_cmake_text}" "${_absolute_destination}"
    "CMake install destinations must be relative to CMAKE_INSTALL_PREFIX")
endforeach()
assert_present("${top_cmake_text}" "COMPONENT Development" "development installs need a component")
assert_present("${top_cmake_text}"
  "ARCHIVE DESTINATION \${CMAKE_INSTALL_LIBDIR} COMPONENT Libraries"
  "static library archives must be assigned to the Libraries component")
assert_present("${top_cmake_text}"
  "LIBRARY DESTINATION \${CMAKE_INSTALL_LIBDIR} COMPONENT Libraries"
  "shared library artifacts must be assigned to the Libraries component")
assert_present("${top_cmake_text}" "COMPONENT Tui" "the TUI needs a separate install component")
assert_present("${top_cmake_text}"
  "install(FILES \"\${PROJECT_ROOT}/contrib/openi2pd.metainfo.xml\"\n    DESTINATION \${CMAKE_INSTALL_DATADIR}/metainfo\n    COMPONENT Tui)"
  "the TUI AppStream metadata must install with the Tui component")
assert_present("${top_cmake_text}" "COMPONENT Runtime" "the router needs a Runtime component")
assert_present("${top_cmake_text}" "COMPONENT Tools" "the tools need a Tools component")
assert_present("${top_cmake_text}" "COMPONENT Documentation"
  "documentation needs a Documentation component")
assert_present("${top_cmake_text}" "COMPONENT Service" "service files need a separate install component")
assert_present("${top_cmake_text}" "configure_package_config_file"
  "the package config must use configure_package_config_file")
assert_present("${top_cmake_text}" "DESTINATION \${CMAKE_INSTALL_INCLUDEDIR}/privsep"
  "the exported privsep archive must install matching headers")
assert_present("${top_cmake_text}" "PATH_VARS CMAKE_INSTALL_INCLUDEDIR"
  "the package config must derive the include path from PATH_VARS")
assert_present("${top_cmake_text}" "COMPATIBILITY ExactVersion"
  "the installed internal headers must not promise a stable major ABI")
assert_present("${top_cmake_text}" "lib/systemd/system" "systemd units need an architecture-independent path")
assert_absent("${top_cmake_text}" "CMAKE_INSTALL_LIBDIR}/systemd/system"
  "systemd unit destination must not use multiarch LIBDIR")
# Security/AppArmor is an explicit, Linux-only opt-in with its own
# install component. The maintained daemon and TUI profiles are installed;
# the container sample remains an operator-copied file.
assert_present("${top_cmake_text}"
  "option(I2PD_INSTALL_APPARMOR \"Install the AppArmor daemon profile\"        OFF)"
  "AppArmor profile installation must default to OFF")
assert_present("${top_cmake_text}" "I2PD_INSTALL_APPARMOR is only supported on Linux"
  "AppArmor installation must reject non-Linux targets")
assert_present("${top_cmake_text}" "contrib/apparmor/usr.bin.i2pd"
  "CMake must install the maintained AppArmor daemon profile")
assert_present("${top_cmake_text}" "contrib/apparmor/usr.bin.i2pd-tui"
  "CMake must install the AppArmor TUI profile when the TUI target exists")
assert_present("${top_cmake_text}"
  "DESTINATION \"\${CMAKE_INSTALL_SYSCONFDIR}/apparmor.d\""
  "AppArmor profiles must install under the system configuration directory")
assert_present("${top_cmake_text}" "COMPONENT Security"
  "AppArmor profiles need a separate Security install component")
assert_absent("${top_cmake_text}" "contrib/apparmor/docker-i2pd"
  "the container AppArmor sample must stay an operator-copied file")
# Declarative sysusers/tmpfiles policy can be staged independently of the
# systemd unit; defaults remain OFF to avoid duplicating Debian's copies.
assert_present("${top_cmake_text}"
  "option(I2PD_INSTALL_SYSUSERS \"Install sysusers.d policy without a systemd service definition\" OFF)"
  "sysusers.d policy needs an explicit opt-in for non-systemd managers")
assert_present("${top_cmake_text}"
  "option(I2PD_INSTALL_TMPFILES \"Install tmpfiles.d policy without a systemd service definition\" OFF)"
  "tmpfiles.d policy needs an explicit opt-in for non-systemd managers")
assert_present("${top_cmake_text}"
  "if(I2PD_SERVICE_MANAGER STREQUAL \"systemd\" OR I2PD_INSTALL_SYSUSERS)"
  "sysusers.d policy must be installed for systemd or explicit opt-in")
assert_present("${top_cmake_text}"
  "if(I2PD_SERVICE_MANAGER STREQUAL \"systemd\" OR I2PD_INSTALL_TMPFILES)"
  "tmpfiles.d policy must be installed for systemd or explicit opt-in")
assert_present("${top_cmake_text}" "DESTINATION \"lib/sysusers.d\""
  "sysusers.d policy must use the non-multiarch lib/sysusers.d path")
assert_present("${top_cmake_text}" "DESTINATION \"lib/tmpfiles.d\""
  "tmpfiles.d policy must use the non-multiarch lib/tmpfiles.d path")
assert_present("${top_cmake_text}" "RENAME i2pd.conf"
  "sysusers/tmpfiles policy must be installed as i2pd.conf")
assert_absent("${top_cmake_text}" "openi2pd.conf"
  "CMake must not install the policy under the old openi2pd.conf name")
assert_present("${top_cmake_text}"
  "I2PD_INSTALL_SYSUSERS/I2PD_INSTALL_TMPFILES are only supported on "
  "sysusers/tmpfiles installation must reject non-Linux targets")
assert_present("${top_cmake_text}" "option(I2PD_S6RC_BASE_DEPENDENCY"
  "the s6-rc base dependency must be selectable for distributions without it")
assert_present("${top_cmake_text}" "COMPONENTS program_options json url"
  "torrent builds require the compiled Boost.JSON/URL components")
assert_present("${top_cmake_text}" "OPTIONAL_COMPONENTS container"
  "static Boost.JSON needs the optional compiled Container library")
assert_present("${top_cmake_text}" "target_link_libraries(libi2pdclient PRIVATE Boost::json Boost::url)"
  "torrent RPC must link the Boost.JSON/URL implementations")
read_required("${PROJECT_ROOT}/build/cmake/i2pdConfig.cmake" package_config_text)
assert_present("${package_config_text}" "cmake_policy(SET CMP0144 NEW)"
  "installed Boost discovery must honor CMP0144 without warning")
assert_present("${package_config_text}" "cmake_policy(SET CMP0167 NEW)"
  "installed Boost discovery must select package config mode without warning")
read_required("${PROJECT_ROOT}/android/app/src/main/cpp/CMakeLists.txt" android_wrapper_text)
read_required("${PROJECT_ROOT}/android/app/build.gradle" android_gradle_text)
assert_present("${android_wrapper_text}" "CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH"
  "the Android wrapper must search vcpkg prefixes outside the NDK sysroot")
assert_present("${android_gradle_text}" "-DANDROID_STL=c++_shared"
  "the Android JNI build must use the vcpkg c++_shared STL")
assert_present("${android_gradle_text}" [=[gradleProperty("i2pd.abis").getOrElse("arm64-v8a")]=]
  "local Android builds must default to the arm64 dependency prefix")
foreach(abi_selector IN ITEMS abiFilters include)
  assert_present("${android_gradle_text}"
    "${abi_selector}(*['arm64-v8a', 'x86_64'].intersect(i2pdAbis))"
    "native and packaged Android ABI selections must match the 64-bit allowlist")
endforeach()
assert_present("${android_gradle_text}"
  "def i2pdAbiCodes = ['arm64-v8a': 3, 'x86_64': 4]"
  "Android ABI version codes must remain limited to the 64-bit splits")
assert_absent("${android_gradle_text}" "armeabi-v7a"
  "32-bit ARM Android ABI must not return to the native selection")
assert_absent("${android_gradle_text}" "'x86':"
  "32-bit x86 Android ABI must not return to the version-code table")
assert_present("${top_cmake_text}" "WITH_FUZZERS requires WITH_TORRENTS=ON"
  "fuzzer configuration must reject torrent-disabled no-op stub targets")
foreach(required IN ITEMS
    "tests/test-tools-common.cpp" "add_test(NAME tools-common"
    "tests/test-tools-hardening.cmake" "add_test(NAME tools-hardening")
  assert_present("${tools_cmake_text}" "${required}"
    "tool regression registration is missing: ${required}")
endforeach()
assert_present("${top_cmake_text}" "set(I2PD_BUILD_TOOLS OFF CACHE BOOL \"Build i2pd auxiliary tools\" FORCE)"
  "top-level Android configuration must disable host-only tools like the wrapper")
assert_present("${android_wrapper_text}" [=[list(PREPEND CMAKE_PREFIX_PATH "${_i2pd_prefix}")]=]
  "the Android wrapper must preserve caller dependency prefixes")
assert_present("${android_wrapper_text}" [=[file(REAL_PATH "${I2PD_ANDROID_ARM64_PREFIX}" _i2pd_arm64_root)]=]
  "resolve the arm64 dependency root before comparing ABI prefixes")
assert_present("${android_wrapper_text}" [=[file(REAL_PATH "${I2PD_ANDROID_X64_PREFIX}" _i2pd_x64_root)]=]
  "resolve the x86_64 dependency root before comparing ABI prefixes")
assert_present("${android_wrapper_text}" "if(_i2pd_arm64_root STREQUAL _i2pd_x64_root)"
  "reject shared Android dependency roots")
assert_present("${android_wrapper_text}" [=[set(_i2pd_prefix "${I2PD_ANDROID_ARM64_PREFIX}")]=]
  "arm64 JNI dependency mapping missing")
assert_present("${android_wrapper_text}" [=[set(_i2pd_prefix "${I2PD_ANDROID_X64_PREFIX}")]=]
  "x86_64 JNI dependency mapping missing")
assert_present("${package_config_text}" "@I2PD_BOOST_MIN_VERSION@"
  "installed consumers must discover the configured Boost floor")
assert_present("${package_config_text}" "COMPONENTS @I2PD_BOOST_COMPONENTS@"
  "installed consumers must discover the configured Boost components")
assert_present("${package_config_text}"
  "set(_i2pd_boost_optional_components \"@I2PD_BOOST_OPTIONAL_COMPONENTS@\")"
  "installed consumers must preserve the producer's optional Boost components")
assert_present("${package_config_text}"
  "OPTIONAL_COMPONENTS \${_i2pd_boost_optional_components}"
  "installed consumers must discover optional Boost components when present")
assert_present("${top_cmake_text}" "list(APPEND I2PD_BOOST_COMPONENTS container)"
  "producer must export Boost.Container when it links the static dependency")
assert_present("${package_config_text}" "find_dependency(OpenSSL COMPONENTS Crypto SSL)"
  "the package config must request both OpenSSL components")
foreach(required IN ITEMS
    "@I2PD_OPENSSL_KIND@"
    "@I2PD_OPENSSL_VERSION@"
    "set(_i2pd_expected_openssl_kind \"@I2PD_OPENSSL_KIND@\")"
    "set(_i2pd_expected_openssl_version \"@I2PD_OPENSSL_VERSION@\")"
    "set(_i2pd_opensslv_path \"\${OPENSSL_INCLUDE_DIR}/openssl/opensslv.h\")"
    "LIBRESSL_VERSION_TEXT"
    "OPENSSL_VERSION_STR"
    "OPENSSL_VERSION_TEXT"
    "VERSION_LESS 4.0"
    "VERSION_LESS 3.0.2"
    "NOT _i2pd_openssl_kind STREQUAL _i2pd_expected_openssl_kind"
    "set(i2pd_FOUND FALSE)")
  assert_present("${package_config_text}" "${required}"
    "installed consumers must verify the producer's OpenSSL/LibreSSL backend and floor")
endforeach()
assert_absent("${package_config_text}" "find_package(OpenSSL"
  "the package config must use find_dependency for OpenSSL")
assert_present("${package_config_text}" "find_dependency(ZLIB 1.2.11)"
  "the package config must keep the zlib floor")
assert_absent("${top_cmake_text}" "set(CMAKE_MODULE_PATH"
  "CMake module path must be prepended rather than overwritten")
# OpenBSD 7.7-7.9 expose imsg_get(); 8.0 replaced it with imsgbuf_get().
assert_present("${top_cmake_text}" "check_symbol_exists(imsgbuf_get"
  "the OpenBSD imsg API must be probed instead of hard-coding a release")
read_required("${openbsd_imsg_source}" openbsd_imsg_text)
assert_present("${openbsd_imsg_text}" "imsg_get (m_Buffer"
  "the OpenBSD adapter must keep the pre-8.0 imsg_get() fallback")
assert_present("${openbsd_imsg_text}" "imsgbuf_get (m_Buffer"
  "the OpenBSD adapter must support the 8.0 imsgbuf_get() API")
assert_present("${top_cmake_text}" "CMAKE_GENERATOR MATCHES \"Makefiles"
  "OpenBSD must reject the Unix Makefiles generator")
assert_present("${top_cmake_text}" "BOOST_ASIO_HAS_SNPRINTF=1"
  "Boost.Asio scope-ID formatting must select the bounded snprintf path")
assert_present("${top_cmake_text}" "target_link_libraries(libi2pd PUBLIC ws2_32 mswsock iphlpapi shell32 advapi32)"
  "Windows static consumers need one merged import-library contract")
assert_absent("${top_cmake_text}" "wsock32" "obsolete Winsock 1.1 import library")
assert_absent("${top_cmake_text}" "crypt32" "unused crypt32 import library")
assert_present("${top_cmake_text}" "-Wl,--dynamicbase -Wl,--nxcompat"
  "MinGW hardening must use PE rather than ELF linker options")
assert_present("${top_cmake_text}"
  "option(I2PD_WARNINGS_AS_ERRORS \"Treat project target warnings as errors\"    OFF)"
  "strict diagnostics must remain an explicit opt-in")
assert_present("${top_cmake_text}" [=[if(I2PD_WARNINGS_AS_ERRORS)
  if(MSVC)
    target_compile_options(i2pd_warnings INTERFACE "$<$<COMPILE_LANGUAGE:C,CXX>:/WX>")
  else()
    target_compile_options(i2pd_warnings INTERFACE "$<$<COMPILE_LANGUAGE:C,CXX>:-Werror>")
  endif()
endif()]=]
  "strict diagnostics must apply through the project warning interface")
assert_present("${top_cmake_text}" [=["$<$<COMPILE_LANGUAGE:C,CXX>:/GS;/sdl;/guard:cf>"]=]
  "MSVC hardening must enable stack checks, SDL checks and Control Flow Guard")
assert_present("${top_cmake_text}"
  [=["$<$<COMPILE_LANGUAGE:C,CXX>:-fstack-protector-strong;-Wformat;-Wformat-security;-Werror=format-security>"]=]
  "GNU-style hardening must exclude the Windows resource compiler")
assert_present("${top_cmake_text}" "target_link_options(i2pd_warnings INTERFACE /guard:cf /DYNAMICBASE /NXCOMPAT)"
  "MSVC hardening must enable Control Flow Guard, ASLR and DEP")
assert_present("${top_cmake_text}" "target_link_options(i2pd_warnings INTERFACE /HIGHENTROPYVA)"
  "64-bit MSVC hardening must enable high-entropy ASLR")
assert_present("${tests_cmake_text}" "test-boost-linkage"
  "compiled Boost.JSON/URL dependencies need a link regression")
assert_absent("${top_cmake_text}" "OPENSSL_SUPPRESS_DEPRECATED"
  "CMake still suppresses OpenSSL deprecation diagnostics")
assert_absent("${famtool_text}" "OPENSSL_SUPPRESS_DEPRECATED"
  "famtool still suppresses OpenSSL deprecation diagnostics")
assert_absent("${crypto_header_text}" "OPENSSL_VERSION_NUMBER != 0x030000000"
  "Crypto.h still excludes the OpenSSL 3.0.0 SipHash regression")
assert_absent("${crypto_source_text}" "LIBRESSL_VERSION_NUMBER < 0x4000000fL"
  "Crypto.cpp still carries the pre-LibreSSL-4.0 in-place workaround")
assert_absent("${check_atomic_text}" "LLVM_HAS_ATOMICS"
  "CheckAtomic.cmake still probes legacy LLVM atomics")
assert_present("${check_atomic_text}" "I2PD_ATOMIC_LIBRARIES"
  "CheckAtomic.cmake must report the required atomic library")
assert_present("${check_atomic_text}" "set(CMAKE_REQUIRED_LIBRARIES \"\${_i2pd_saved_required_libraries}\")"
  "CheckAtomic.cmake must restore the probe library state")
assert_absent("${sam_text}" "sprintf_s" "SAM.cpp still uses the MSVC-only sprintf_s path")
assert_absent("${timestamp_text}" "sprintf_s" "Timestamp.cpp still uses the MSVC-only sprintf_s path")
assert_absent("${util_text}" "inet_pton_xp" "util.cpp still contains the Windows XP inet_pton fallback")
assert_absent("${util_text}" "inet_ntop_xp" "util.cpp still contains the Windows XP inet_ntop fallback")
assert_absent("${win32_netstate_text}" "0x0501" "Win32NetState still carries the Windows XP branch")
string(FIND "${upnp_text}" "MINIUPNPC_API_VERSION >= 18" upnp_api18)
if(upnp_api18 EQUAL -1)
  message(FATAL_ERROR "UPnP.cpp lost the API-18 UPNP_GetValidIGD capability check")
endif()
foreach(removed IN ITEMS "MINIUPNPC_API_VERSION >= 14" "MINIUPNPC_API_VERSION >= 10" "MINIUPNPC_API_VERSION >= 8")
  assert_absent("${upnp_text}" "${removed}" "UPnP.cpp still carries an old MiniUPnPc API branch")
endforeach()
foreach(required IN ITEMS "std::endian" "std::byteswap")
  string(FIND "${endian_header_text}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "I2PEndian.h is missing C++23 endian marker '${required}'")
  endif()
endforeach()

# Windows packaging must not assume an installation drive/directory or
# pull the worktree from a remote during a local build.
foreach(mingw_needle IN ITEMS "C:\\msys64" "C:\\PROGRA~2" "git pull")
  assert_absent("${mingw_text}" "${mingw_needle}" "Windows helper hardcodes or downloads")
endforeach()

# The retired administrative web console must not reappear in the source
# graph. HTTP proxy/tunnel and reseed services are separate and
# retained.
foreach(removed IN ITEMS
    "${PROJECT_ROOT}/contrib/webconsole"
    "${PROJECT_ROOT}/contrib/torrents/web"
    "${PROJECT_ROOT}/daemon/HTTPServer.cpp"
    "${PROJECT_ROOT}/daemon/HTTPServer.h"
    "${PROJECT_ROOT}/daemon/HTTPServerResources.h")
  if(EXISTS "${removed}")
    message(FATAL_ERROR "Retired administrative web console asset is present: ${removed}")
  endif()
endforeach()

# CMake remains the source of truth for C++23, components and tests.
foreach(required IN ITEMS
    "CMAKE_CXX_STANDARD 23"
    "CMAKE_CXX_EXTENSIONS OFF"
    "I2PD_BUILD_TUI"
    "I2PD_BUILD_TOOLS"
    "I2PD_BUILD_JNI"
    "I2PD_INSTALL_DOCS"
    "I2PD_INSTALL_CONFIG"
    "I2PD_INSTALL_APPARMOR"
    "I2PD_INSTALL_SYSUSERS"
    "I2PD_INSTALL_TMPFILES"
    "I2PD_S6RC_BASE_DEPENDENCY"
    "I2PD_PERL_CRITIC"
    "BUILD_TESTING"
    "i2pd_privsep"
    "WITH_BINARY"
    "WITH_LIBRARY"
    "WITH_TORRENTS"
    "I2PD_SERVICE_MANAGER"
    "I2PD_SERVICE_DIR"
    "I2PD_SERVICE_CONFDIR")
  string(FIND "${top_cmake_text}" "${required}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "CMake is missing required component marker '${required}'")
  endif()
endforeach()

# Service-manager installation is opt-in and exclusive. Each canonical
# source must occur exactly once in the top-level install graph, so a
# second unconditional install cannot silently ship every init system.
string(FIND "${top_cmake_text}" "set(I2PD_SERVICE_MANAGER \"none\" CACHE STRING" service_default)
if(service_default EQUAL -1)
  message(FATAL_ERROR "I2PD_SERVICE_MANAGER must default to none")
endif()
foreach(manager IN ITEMS none systemd openrc runit s6 s6-rc shepherd sysvinit dinit)
  string(FIND "${top_cmake_text}" "\"${manager}\"" manager_position)
  if(manager_position EQUAL -1)
    message(FATAL_ERROR "I2PD_SERVICE_MANAGER is missing supported value '${manager}'")
  endif()
endforeach()
# dinit is a selectable manager installed as a plain /etc/dinit.d/i2pd
# description. Upstart remains an unselected sample definition.
assert_present("${top_cmake_text}"
  "set(_i2pd_service_dir \"\${CMAKE_INSTALL_SYSCONFDIR}/dinit.d\")"
  "dinit services must default to \${CMAKE_INSTALL_SYSCONFDIR}/dinit.d")
assert_present("${top_cmake_text}"
  "elseif(I2PD_SERVICE_MANAGER STREQUAL \"dinit\")"
  "dinit needs an install branch")
assert_absent("${top_cmake_text}" "upstart"
  "I2PD_SERVICE_MANAGER must not offer the uninstalled Upstart sample")
foreach(service_source IN ITEMS
    "contrib/i2pd.service"
    "contrib/sysvinit/i2pd"
    "contrib/openrc/i2pd.openrc"
    "contrib/openrc/conf.d/i2pd"
    "contrib/runit/i2pd/run"
    "contrib/runit/i2pd/finish"
    "contrib/runit/i2pd/log/run"
    "contrib/runit/i2pd/log/config"
    "contrib/s6/i2pd/run"
    "contrib/s6/i2pd/finish"
    "contrib/s6/i2pd/down-signal"
    "contrib/s6/i2pd/timeout-kill"
    "contrib/s6/i2pd/timeout-finish"
    "contrib/s6-rc/source/i2pd/run"
    "contrib/s6-rc/source/i2pd/finish"
    "contrib/s6-rc/source/i2pd/type"
    "contrib/s6-rc/source/i2pd/down-signal"
    "contrib/s6-rc/source/i2pd/timeout-kill"
    "contrib/s6-rc/source/i2pd/timeout-finish"
    "contrib/s6-rc/source/i2pd/dependencies.d/base"
    "contrib/shepherd/i2pd.scm"
    "contrib/dinit/i2pd"
    "contrib/sysusers.d/i2pd.conf"
    "contrib/tmpfiles.d/i2pd.conf")
  string(REGEX MATCHALL "${service_source}" service_matches "${top_cmake_text}")
  list(LENGTH service_matches service_match_count)
  if(NOT service_match_count EQUAL 1)
    message(FATAL_ERROR
      "CMake must install ${service_source} from exactly one service-manager "
      "branch (found ${service_match_count} references)")
  endif()
endforeach()

# Distribution payload ownership: documentation, licences and man pages
# are installed by the component that owns the binary, not only when the
# optional documentation tree is enabled.
foreach(payload IN ITEMS
    "RENAME LICENSE.i2pd-tools"
    "man/i2pd.1"
    "man/i2pd-tui.1"
    "man/i2pd-mail.1"
    "man/i2pd-irc.1"
    "man/i2pdctl.1")
  string(FIND "${top_cmake_text}" "${payload}" payload_position)
  if(payload_position EQUAL -1)
    message(FATAL_ERROR "CMake install graph is missing ${payload}")
  endif()
endforeach()

# Catch consecutive prose sentences before the Windows CHM build.
# Roff control lines can legitimately contain ellipses and macros.
file(GLOB manual_pages "${PROJECT_ROOT}/man/*.1")
foreach(page IN LISTS manual_pages)
  file(STRINGS "${page}" joined_sentences REGEX "^[A-Za-z].*[a-z][.] +[A-Z]")
  if(NOT "${joined_sentences}" STREQUAL "")
    message(FATAL_ERROR "Start each manual sentence on a new line in ${page}")
  endif()
endforeach()

# The Windows CHM dependency graph uses an explicit maintained page
# inventory rather than configure-time discovery. Keep it identical to
# the checked-in manual tree and preserve the generated input manifest.
assert_absent("${windows_manual_text}" "file(GLOB"
  "Windows manual generation must not discover pages with a source glob")
assert_absent("${windows_manual_text}" "CONFIGURE_DEPENDS"
  "Windows manual generation must not depend on configure-time page discovery")
assert_present("${windows_manual_text}" "set(I2PD_WINDOWS_MANUAL_PAGES"
  "Windows manual generation must maintain an explicit page inventory")
assert_present("${windows_manual_text}" "set(inventory \"\${CMAKE_CURRENT_BINARY_DIR}/windows-manual-inputs.txt\")"
  "Windows manual generation must keep its input inventory path")
assert_present("${windows_manual_text}" "string(REPLACE \";\" \"\\n\" inventory_content \"\${manuals}\")"
  "Windows manual generation must keep the input inventory content")
assert_present("${windows_manual_text}"
  "file(GENERATE OUTPUT \"\${inventory}\" CONTENT \"\${inventory_content}\\n\")"
  "Windows manual generation must emit the input inventory")
assert_present("${windows_manual_text}"
  "DEPENDS \"\${generator}\" \"\${manuals}\" \"\${inventory}\""
  "Windows manual generation must depend on the explicit page inventory")
string(REGEX MATCH "set\\(I2PD_WINDOWS_MANUAL_PAGES([^)]*)\\)"
  _manual_inventory_block "${windows_manual_text}")
if(_manual_inventory_block STREQUAL "")
  message(FATAL_ERROR "Windows manual page inventory block is missing")
endif()
string(REGEX REPLACE "set\\(I2PD_WINDOWS_MANUAL_PAGES([^)]*)\\)" "\\1"
  _manual_inventory_entries "${_manual_inventory_block}")
string(REGEX MATCHALL "[A-Za-z0-9_.+-]+" _declared_manual_pages
  "${_manual_inventory_entries}")
file(GLOB_RECURSE _actual_manual_pages LIST_DIRECTORIES false
  RELATIVE "${PROJECT_ROOT}/man" "${PROJECT_ROOT}/man/*")
list(SORT _declared_manual_pages)
list(SORT _actual_manual_pages)
if(NOT "${_declared_manual_pages}" STREQUAL "${_actual_manual_pages}")
  message(FATAL_ERROR
    "Windows manual page inventory differs from man/: declared "
    "[${_declared_manual_pages}], actual [${_actual_manual_pages}]")
endif()

# Every executable component owns its man page on every platform that has
# components, not only on UNIX: the Windows/MSVC install builds the same
# Runtime/Tui/Tools components and tools/test-perl-install.cmake checks
# share/man/man1/i2pdctl.1 in the Tools component there. A UNIX-only guard
# is therefore a defect, and Android (an APK, no man tree) is the single
# exclusion. The component is read from the install rule itself, so a page
# cannot drift to another package.
foreach(page_owner IN ITEMS
    "man/i2pd.1|Runtime"
    "man/i2pd-tui.1|Tui"
    "man/i2pd-mail.1|Mail"
    "man/i2pd-irc.1|Irc"
    "man/i2pdctl.1|Tools")
  string(REPLACE "|" ";" page_pair "${page_owner}")
  list(GET page_pair 0 page_name)
  list(GET page_pair 1 page_component)
  string(FIND "${top_cmake_text}" "${page_name}" page_position)
  if(page_position EQUAL -1)
    message(FATAL_ERROR "CMake install graph is missing ${page_name}")
  endif()
  # Read to this install statement's closing delimiter. A shared tool
  # manual list may span more than an arbitrary fixed lookahead window.
  string(SUBSTRING "${top_cmake_text}" ${page_position} -1 page_tail)
  string(FIND "${page_tail}" ")" page_rule_end)
  if(page_rule_end EQUAL -1)
    message(FATAL_ERROR "Unterminated man-page install rule: ${page_name}")
  endif()
  string(SUBSTRING "${page_tail}" 0 ${page_rule_end} page_rule)
  string(FIND "${page_rule}" "COMPONENT ${page_component}" page_component_position)
  if(page_component_position EQUAL -1)
    message(FATAL_ERROR
      "${page_name} must be installed by the ${page_component} component")
  endif()
  # The 400 characters before the rule are its guard context: a UNIX-only
  # condition there would silently drop the page from a Windows install.
  set(context_start 0)
  if(page_position GREATER 400)
    math(EXPR context_start "${page_position} - 400")
  endif()
  math(EXPR context_length "${page_position} - ${context_start}")
  string(SUBSTRING "${top_cmake_text}" ${context_start} ${context_length}
    page_context)
  string(FIND "${page_context}" "if(UNIX AND NOT ANDROID)" unix_page_guard)
  if(NOT unix_page_guard EQUAL -1)
    message(FATAL_ERROR
      "${page_name} is installed under a UNIX-only guard; man pages belong to "
      "every platform component and only Android is excluded")
  endif()
endforeach()
# The sample configuration is a hard prerequisite of the packaged
# services.
string(FIND "${top_cmake_text}"
  "I2PD_SERVICE_MANAGER=\${I2PD_SERVICE_MANAGER} requires " config_guard)
if(config_guard EQUAL -1)
  message(FATAL_ERROR "CMake must reject a service manager without I2PD_INSTALL_CONFIG")
endif()
# The packaged service definitions start the router binary, so selecting
# a manager without building it is rejected as well.
assert_present("${top_cmake_text}"
  "I2PD_SERVICE_MANAGER=\${I2PD_SERVICE_MANAGER} requires WITH_BINARY=ON; "
  "CMake must reject a service manager without WITH_BINARY")
# The new packaging/component options are documented with the same names
# as the cache entries.
read_required("${PROJECT_ROOT}/docs/build-system.md" build_system_doc_text)
foreach(_documented IN ITEMS
    "I2PD_INSTALL_APPARMOR" "Security" "I2PD_INSTALL_SYSUSERS"
    "I2PD_INSTALL_TMPFILES" "I2PD_S6RC_BASE_DEPENDENCY" "dinit"
    "CMAKE_INSTALL_RUNSTATEDIR")
  assert_present("${build_system_doc_text}" "${_documented}"
    "docs/build-system.md must document the build-system option/component")
endforeach()
read_required("${PROJECT_ROOT}/docs/dependencies.md" dependencies_doc_text)
foreach(_documented IN ITEMS
    "Devuan" "Ubuntu" "Artix" "Arch" "AppArmor" "dinit" "SOURCE_DATE_EPOCH")
  assert_present("${dependencies_doc_text}" "${_documented}"
    "docs/dependencies.md must document the packaging/dependency contract")
endforeach()

string(FIND "${root_make}" "CMAKE_GENERATOR = Ninja" generator_position)
if(generator_position EQUAL -1)
  message(FATAL_ERROR "The POSIX front-end must default to the Ninja generator")
endif()

# Every checked-in regression source must be named in
# tests/CMakeLists.txt. Platform-specific sources may still be
# conditionally registered, but a new file cannot silently fall out of
# the suite.
file(GLOB _i2pd_test_sources RELATIVE "${PROJECT_ROOT}/tests" "${PROJECT_ROOT}/tests/test-*.cpp")
foreach(_source IN LISTS _i2pd_test_sources)
  string(REGEX REPLACE "\\.cpp$" "" _test_name "${_source}")
  # Match a complete token, not a prefix such as test-addressbook inside
  # test-addressbook-admin. CMake list entries are separated by
  # whitespace.
  string(FIND "${tests_cmake_text}" "\n  ${_test_name}\n" _test_line)
  string(FIND "${tests_cmake_text}" " ${_test_name} " _test_inline)
  string(FIND "${tests_cmake_text}" " ${_test_name}\n" _test_eol)
  string(FIND "${tests_cmake_text}" " ${_test_name})" _test_paren)
  if(_test_line EQUAL -1 AND _test_inline EQUAL -1 AND _test_eol EQUAL -1 AND _test_paren EQUAL -1)
    message(FATAL_ERROR "tests/CMakeLists.txt does not register ${_test_name} as a complete target name")
  endif()
endforeach()

# Every unit test echoes the product's own records to stderr; otherwise a
# failing assertion aborts with its diagnostics still only in the
# administrative ring, invisible to CTest.
file(READ "${PROJECT_ROOT}/libi2pd/Log.h" log_header_text)
file(READ "${PROJECT_ROOT}/libi2pd/Log.cpp" log_source_text)
string(FIND "${tests_cmake_text}" "log-support.cpp" _test_log_support)
string(FIND "${log_header_text}" "SetSynchronousSink" _test_log_api)
string(FIND "${log_source_text}" "m_SynchronousSink" _test_log_append)
string(FIND "${testing_doc_text}" "OPENI2PD_TEST_LOG_LEVEL" _test_log_doc)
if(_test_log_support EQUAL -1 OR _test_log_api EQUAL -1 OR _test_log_append EQUAL -1 OR _test_log_doc EQUAL -1)
  message(FATAL_ERROR
    "unit tests must link tests/log-support.cpp, whose synchronous logger sink "
    "is documented in docs/testing.md")
endif()

# Each executing native registration needs the sanitizer output gate.
# A parent can consume a worker's exit status as an expected refusal.
foreach(_registration IN ITEMS
    [=[set_property(TEST ${name} PROPERTY FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")]=]
    [=[set_property(TEST fuzz-smoke-${fuzzer} PROPERTY FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")]=])
  string(FIND "${tests_cmake_text}" "${_registration}" _sanitizer_property)
  if(_sanitizer_property EQUAL -1)
    message(FATAL_ERROR "Missing sanitizer output check: ${_registration}")
  endif()
endforeach()

include("${PROJECT_ROOT}/build/cmake/SanitizerReports.cmake")
foreach(_diagnostic IN ITEMS
    "==42==ERROR: AddressSanitizer: heap-use-after-free"
    "==42==ERROR: LeakSanitizer: detected memory leaks"
    "WARNING: ThreadSanitizer: data race"
    "source.cpp:10:11: runtime error: signed integer overflow"
    "SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior"
    "AddressSanitizer:DEADLYSIGNAL")
  set(_recognized 0)
  foreach(_pattern IN LISTS I2PD_SANITIZER_REPORT)
    if(_diagnostic MATCHES "${_pattern}")
      set(_recognized 1)
    endif()
  endforeach()
  if(NOT _recognized)
    message(FATAL_ERROR "Unrecognized sanitizer report header: ${_diagnostic}")
  endif()
endforeach()
set(_ordinary_banner "AddressSanitizer Init done")
i2pd_require_clean_stderr(_ordinary_banner)

# The compile-free Doxygen parameter guard must stay registered: the
# source-docs lane is the only place Doxygen itself runs, so a static lane
# is what catches the recurring partial-@param defect before it.
foreach(_marker IN ITEMS "doxygen-static" "check-doxygen-params.pl")
  string(FIND "${tests_cmake_text}" "${_marker}" _doxygen_marker)
  if(_doxygen_marker EQUAL -1)
    message(FATAL_ERROR "tests/CMakeLists.txt must register the ${_marker} contract")
  endif()
endforeach()

# The duplicate-@param rules (one block, and a definition repeating its
# header declaration) are proven only by the Perl fixture suite. Match
# the literal diagnostic operands independently of regex formatting.
file(READ "${PROJECT_ROOT}/tools/tests/maintenance-checkers.t" _doxygen_fixtures)
foreach(_marker IN ITEMS "duplicate @param documentation for Load"
    "in one documentation block" "unresolved @ref target 'mutex'"
    "Javadoc inline tag in a C/C++ comment" "unbalanced @verbatim")
  string(FIND "${_doxygen_fixtures}" "${_marker}" _doxygen_fixture)
  if(_doxygen_fixture EQUAL -1)
    message(FATAL_ERROR
      "tools/tests/maintenance-checkers.t must keep the doxygen duplicate check for '${_marker}'")
  endif()
endforeach()

# The fuzzer inventory is also explicit: adding a source without wiring
# it to both the manual Validation build target list and run loop must
# fail the static check. Each name must appear exactly once in each
# command, and every registered fuzzer needs its checked-in corpus.
function(fuzz_inventory_errors workflow_text registered_ids out_var)
  set(_errors "")
  string(ASCII 10 _newline)
  string(ASCII 13 _carriage_return)
  string(ASCII 92 _backslash)
  string(REPLACE "${_carriage_return}${_newline}" "${_newline}"
    _normalized "${workflow_text}")
  string(REPLACE "${_backslash}${_newline}" " " _joined "${_normalized}")
  set(_not_newline "[^${_newline}]")
  set(_build_list "")
  string(REGEX MATCH "cmake[ \t]+--build[ \t]+build-fuzz${_not_newline}*"
    _build_command "${_joined}")
  if(_build_command STREQUAL "")
    list(APPEND _errors "validation.yml has no build-fuzz command")
  else()
    string(FIND "${_build_command}" "--target" _target_position)
    if(_target_position EQUAL -1)
      list(APPEND _errors "validation.yml build-fuzz command lacks --target")
    else()
      string(SUBSTRING "${_build_command}" ${_target_position} -1 _target_tail)
      string(REGEX REPLACE "^--target[ \t]+" "" _target_tail "${_target_tail}")
      string(REGEX MATCHALL "[A-Za-z0-9_.-]+" _build_list "${_target_tail}")
    endif()
  endif()
  set(_run_list "")
  string(REGEX MATCH "for[ \t]+fuzzer[ \t]+in[ \t]+([^${_newline}]*)"
    _run_loop "${_joined}")
  if(_run_loop STREQUAL "")
    list(APPEND _errors "validation.yml has no fuzzer run loop")
  else()
    set(_run_words "${CMAKE_MATCH_1}")
    string(REGEX REPLACE "[ \t]*do[ \t]*$" "" _run_words "${_run_words}")
    string(REGEX MATCHALL "[A-Za-z0-9_.-]+" _run_list "${_run_words}")
  endif()
  foreach(_fuzzer IN LISTS registered_ids)
    set(_build_count 0)
    foreach(_entry IN LISTS _build_list)
      if(_entry STREQUAL _fuzzer)
        math(EXPR _build_count "${_build_count} + 1")
      endif()
    endforeach()
    if(NOT _build_count EQUAL 1)
      list(APPEND _errors
        "validation.yml build --target list must name ${_fuzzer} exactly once (found ${_build_count})")
    endif()
    set(_run_count 0)
    foreach(_entry IN LISTS _run_list)
      if(_entry STREQUAL _fuzzer)
        math(EXPR _run_count "${_run_count} + 1")
      endif()
    endforeach()
    if(NOT _run_count EQUAL 1)
      list(APPEND _errors
        "validation.yml fuzzer run loop must name ${_fuzzer} exactly once (found ${_run_count})")
    endif()
  endforeach()
  foreach(_entry IN LISTS _build_list)
    list(FIND registered_ids "${_entry}" _registered_index)
    if(_registered_index EQUAL -1)
      list(APPEND _errors
        "validation.yml build --target list names unregistered fuzzer ${_entry}")
    endif()
  endforeach()
  foreach(_entry IN LISTS _run_list)
    list(FIND registered_ids "${_entry}" _registered_index)
    if(_registered_index EQUAL -1)
      list(APPEND _errors
        "validation.yml fuzzer run loop names unregistered fuzzer ${_entry}")
    endif()
  endforeach()
  set(${out_var} "${_errors}" PARENT_SCOPE)
endfunction()

function(assert_fuzz_inventory_errors label workflow_text registered_ids expected)
  fuzz_inventory_errors("${workflow_text}" "${registered_ids}" _errors)
  if(_errors STREQUAL "")
    message(FATAL_ERROR "fuzz inventory fixture '${label}' unexpectedly passed")
  endif()
  string(FIND "${_errors}" "${expected}" _position)
  if(_position EQUAL -1)
    message(FATAL_ERROR
      "fuzz inventory fixture '${label}' did not report '${expected}': ${_errors}")
  endif()
endfunction()

file(GLOB _i2pd_fuzz_sources RELATIVE "${PROJECT_ROOT}/tests/fuzz" "${PROJECT_ROOT}/tests/fuzz/*.cpp")
set(_fuzz_registered_ids "")
foreach(_source IN LISTS _i2pd_fuzz_sources)
  string(REGEX REPLACE "\\.cpp$" "" _fuzzer_name "${_source}")
  list(APPEND _fuzz_registered_ids "${_fuzzer_name}")
  string(FIND "${tests_cmake_text}" "\n  ${_fuzzer_name}\n" _fuzzer_line)
  string(FIND "${tests_cmake_text}" " ${_fuzzer_name} " _fuzzer_inline)
  string(FIND "${tests_cmake_text}" " ${_fuzzer_name}\n" _fuzzer_eol)
  string(FIND "${tests_cmake_text}" " ${_fuzzer_name})" _fuzzer_paren)
  if(_fuzzer_line EQUAL -1 AND _fuzzer_inline EQUAL -1 AND _fuzzer_eol EQUAL -1 AND _fuzzer_paren EQUAL -1)
    message(FATAL_ERROR "tests/CMakeLists.txt does not register ${_fuzzer_name}")
  endif()
  if(NOT IS_DIRECTORY "${PROJECT_ROOT}/tests/fuzz/corpus/${_fuzzer_name}")
    message(FATAL_ERROR "fuzzer has no checked-in corpus directory: ${_fuzzer_name}")
  endif()
  string(FIND "${testing_doc_text}" "${_fuzzer_name}" _fuzz_doc_position)
  if(_fuzz_doc_position EQUAL -1)
    message(FATAL_ERROR "docs/testing.md does not document ${_fuzzer_name}")
  endif()
endforeach()
string(ASCII 10 _fuzz_newline)
string(ASCII 92 _fuzz_backslash)
fuzz_inventory_errors("${fuzz_workflow_text}" "${_fuzz_registered_ids}" _fuzz_workflow_errors)
if(NOT _fuzz_workflow_errors STREQUAL "")
  string(REPLACE ";" "${_fuzz_newline}" _fuzz_error_text "${_fuzz_workflow_errors}")
  message(FATAL_ERROR "${_fuzz_error_text}")
endif()
string(REPLACE ";" " " _fuzz_joined_names "${_fuzz_registered_ids}")
string(CONCAT _fuzz_fixture_workflow
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      do${_fuzz_newline}")
fuzz_inventory_errors("${_fuzz_fixture_workflow}" "${_fuzz_registered_ids}" _fixture_errors)
if(NOT _fixture_errors STREQUAL "")
  message(FATAL_ERROR "fuzz inventory fixture baseline failed: ${_fixture_errors}")
endif()
list(GET _fuzz_registered_ids 0 _fuzz_first)
set(_fuzz_missing_names "")
foreach(_name IN LISTS _fuzz_registered_ids)
  if(NOT _name STREQUAL _fuzz_first)
    list(APPEND _fuzz_missing_names "${_name}")
  endif()
endforeach()
string(REPLACE ";" " " _fuzz_missing_names "${_fuzz_missing_names}")
string(CONCAT _fuzz_missing_build
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_missing_names}${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      do${_fuzz_newline}")
assert_fuzz_inventory_errors("missing build" "${_fuzz_missing_build}"
  "${_fuzz_registered_ids}"
  "build --target list must name ${_fuzz_first} exactly once (found 0)")
string(CONCAT _fuzz_duplicate_build
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names} ${_fuzz_first}${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      do${_fuzz_newline}")
assert_fuzz_inventory_errors("duplicate build" "${_fuzz_duplicate_build}"
  "${_fuzz_registered_ids}"
  "build --target list must name ${_fuzz_first} exactly once (found 2)")
string(CONCAT _fuzz_missing_run
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_missing_names}${_fuzz_newline}"
  "      do${_fuzz_newline}")
assert_fuzz_inventory_errors("missing run" "${_fuzz_missing_run}"
  "${_fuzz_registered_ids}"
  "fuzzer run loop must name ${_fuzz_first} exactly once (found 0)")
string(CONCAT _fuzz_duplicate_run
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names} ${_fuzz_first}${_fuzz_newline}"
  "      do${_fuzz_newline}")
assert_fuzz_inventory_errors("duplicate run" "${_fuzz_duplicate_run}"
  "${_fuzz_registered_ids}"
  "fuzzer run loop must name ${_fuzz_first} exactly once (found 2)")
string(CONCAT _fuzz_unknown_target
  "steps:${_fuzz_newline}"
  "  - run: |${_fuzz_newline}"
  "      cmake --build build-fuzz --parallel 2 --target ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names} fuzz-unregistered-probe${_fuzz_newline}"
  "      for fuzzer in ${_fuzz_backslash}${_fuzz_newline}"
  "        ${_fuzz_joined_names}${_fuzz_newline}"
  "      do${_fuzz_newline}")
assert_fuzz_inventory_errors("unknown target" "${_fuzz_unknown_target}"
  "${_fuzz_registered_ids}"
  "build --target list names unregistered fuzzer fuzz-unregistered-probe")

# Reproducible corpus contract: each registered fuzzer has at least one
# checked-in seed, no orphan corpus directory exists, every seed is
# small and no seed is named like private key material.
file(GLOB _fuzz_corpus_dirs LIST_DIRECTORIES true
  "${PROJECT_ROOT}/tests/fuzz/corpus/*")
foreach(_corpus_dir IN LISTS _fuzz_corpus_dirs)
  get_filename_component(_corpus_name "${_corpus_dir}" NAME)
  string(FIND "${tests_cmake_text}" " ${_corpus_name}" _corpus_registered)
  if(_corpus_registered EQUAL -1)
    message(FATAL_ERROR "fuzz corpus directory has no registered target: ${_corpus_name}")
  endif()
  file(GLOB _corpus_files "${_corpus_dir}/*")
  list(LENGTH _corpus_files _corpus_count)
  if(_corpus_count EQUAL 0)
    message(FATAL_ERROR "fuzz corpus directory is empty: ${_corpus_name}")
  endif()
  foreach(_seed IN LISTS _corpus_files)
    get_filename_component(_seed_name "${_seed}" NAME)
    string(TOLOWER "${_seed_name}" _seed_lower)
    if(_seed_lower MATCHES "private|secret|\\.key$|\\.dat$|\\.pem$|^id_")
      message(FATAL_ERROR "fuzz corpus seed looks like credential material: ${_seed}")
    endif()
    file(SIZE "${_seed}" _seed_size)
    if(_seed_size GREATER 65536)
      message(FATAL_ERROR "fuzz corpus seed exceeds 64 KiB: ${_seed}")
    endif()
  endforeach()
endforeach()
# Every registered fuzzer must have a seed directory so a clean clone
# starts from a reproducible corpus instead of an empty temporary
# directory.
file(GLOB _registered_fuzzers RELATIVE "${PROJECT_ROOT}/tests/fuzz"
  "${PROJECT_ROOT}/tests/fuzz/fuzz-*.cpp")
foreach(_source IN LISTS _registered_fuzzers)
  string(REGEX REPLACE "\\.cpp$" "" _fuzzer "${_source}")
  if(NOT IS_DIRECTORY "${PROJECT_ROOT}/tests/fuzz/corpus/${_fuzzer}")
    message(FATAL_ERROR "fuzzer has no checked-in corpus directory: ${_fuzzer}")
  endif()
endforeach()

# Each registered test needs an explicit timeout. Fixtures that share
# resources must also specify how concurrent runs are isolated.
# `i2pd_add_test()` owns the shared budget while each direct
# registration states its own. A test that creates a fixed path below the
# system temporary directory (no per-run suffix and no mkdtemp template)
# must also be serialised through RUN_SERIAL or the shared
# openi2pd-fixed-tmp resource lock, otherwise two CTest workers race for
# the same tree.
#
# Each registration is anchored on its own name and on the
# set_tests_properties() call for that name, because a positional window
# would let the next registration's TIMEOUT mask a test that states none.
set(_add_test_prefix "add_test(NAME ")
string(LENGTH "${_add_test_prefix}" _add_test_prefix_length)
set(_properties_prefix "set_tests_properties(")
string(LENGTH "${_properties_prefix}" _properties_prefix_length)
# Offsets: (1) the first character after "add_test(NAME " starts the
# registered name, and (2) string(FIND) has no start offset, so each
# iteration searches the remaining suffix and converts the relative match
# back to an absolute position.
set(_add_test_offset 0)
set(_add_test_search "${tests_cmake_text}")
set(_add_test_count 0)
while(1)
  string(FIND "${_add_test_search}" "${_add_test_prefix}" _add_test_relative)
  if(_add_test_relative EQUAL -1)
    break()
  endif()
  math(EXPR _add_test_position "${_add_test_offset} + ${_add_test_relative}")
  math(EXPR _add_test_name_offset "${_add_test_position} + ${_add_test_prefix_length}")
  # A length of -1 is not "up to the last byte": it returns the remainder
  # of the string, which is exactly the suffix this scan needs.
  string(SUBSTRING "${tests_cmake_text}" ${_add_test_name_offset} -1 _add_test_name_tail)
  string(REGEX MATCH "^[^ \t\r\n)]+" _add_test_name "${_add_test_name_tail}")
  if(_add_test_name STREQUAL "")
    message(FATAL_ERROR
      "tests/CMakeLists.txt has an add_test(NAME) registration without a name")
  endif()
  math(EXPR _add_test_count "${_add_test_count} + 1")
  string(FIND "${tests_cmake_text}" "${_properties_prefix}${_add_test_name}"
    _add_test_properties)
  if(_add_test_properties EQUAL -1)
    message(FATAL_ERROR
      "tests/CMakeLists.txt registers '${_add_test_name}' without "
      "set_tests_properties(); every registration must state its own TIMEOUT")
  endif()
  # The property call ends where the next statement starts; cutting the
  # slice there keeps a neighbouring registration or property call from
  # supplying the TIMEOUT.
  math(EXPR _add_test_properties_body "${_add_test_properties} + ${_properties_prefix_length}")
  string(SUBSTRING "${tests_cmake_text}" ${_add_test_properties_body} -1
    _add_test_properties_tail)
  set(_add_test_properties_length -1)
  foreach(_boundary IN ITEMS "${_properties_prefix}" "${_add_test_prefix}")
    string(FIND "${_add_test_properties_tail}" "${_boundary}" _boundary_offset)
    if(NOT _boundary_offset EQUAL -1)
      if(_add_test_properties_length EQUAL -1 OR _boundary_offset LESS _add_test_properties_length)
        set(_add_test_properties_length ${_boundary_offset})
      endif()
    endif()
  endforeach()
  string(SUBSTRING "${_add_test_properties_tail}" 0 ${_add_test_properties_length}
    _add_test_properties_call)
  string(FIND "${_add_test_properties_call}" "TIMEOUT" _add_test_timeout)
  if(_add_test_timeout EQUAL -1)
    message(FATAL_ERROR
      "tests/CMakeLists.txt registers '${_add_test_name}' without an "
      "explicit TIMEOUT in its set_tests_properties() call; do not fall back "
      "to the CTest default")
  endif()
  math(EXPR _add_test_offset "${_add_test_position} + ${_add_test_prefix_length}")
  string(SUBSTRING "${tests_cmake_text}" ${_add_test_offset} -1 _add_test_search)
endwhile()
if(_add_test_count EQUAL 0)
  message(FATAL_ERROR "tests/CMakeLists.txt registers no tests")
endif()

string(FIND "${tests_cmake_text}" "RESOURCE_LOCK openi2pd-fixed-tmp" _fixed_tmp_lock)
if(_fixed_tmp_lock EQUAL -1)
  message(FATAL_ERROR
    "tests/CMakeLists.txt must keep the openi2pd-fixed-tmp RESOURCE_LOCK assignment")
endif()
# Collect the text around both isolation mechanisms, because either makes a
# fixed-fixture test safe: RUN_SERIAL keeps a test out of every parallel
# slot, and the resource lock excludes the tests that are already known to
# share one. A slice around only the lock would reject a test that chose
# the other mechanism.
set(_serialised_text "")
foreach(_marker IN ITEMS "RESOURCE_LOCK openi2pd-fixed-tmp" "RUN_SERIAL TRUE")
  string(FIND "${tests_cmake_text}" "${_marker}" _marker_position)
  if(_marker_position EQUAL -1)
    continue()
  endif()
  math(EXPR _serialised_begin "${_marker_position} - 1400")
  if(_serialised_begin LESS 0)
    set(_serialised_begin 0)
  endif()
  math(EXPR _serialised_length "${_marker_position} - ${_serialised_begin}")
  string(SUBSTRING "${tests_cmake_text}" ${_serialised_begin} ${_serialised_length} _serialised_slice)
  string(APPEND _serialised_text "\n${_serialised_slice}")
endforeach()

file(GLOB _cpp_test_sources RELATIVE "${PROJECT_ROOT}/tests" "${PROJECT_ROOT}/tests/test-*.cpp")
foreach(_test_source IN LISTS _cpp_test_sources)
  file(READ "${PROJECT_ROOT}/tests/${_test_source}" _test_source_text)
  set(_fixed_fixture FALSE)
  string(REGEX MATCHALL "temp_directory_path \\(\\)[^;]*" _temp_calls "${_test_source_text}")
  foreach(_temp_call IN LISTS _temp_calls)
    if(_temp_call MATCHES "to_string|getpid|GetCurrentProcessId")
      continue()
    endif()
    if(_temp_call MATCHES "\"")
      set(_fixed_fixture TRUE)
    endif()
  endforeach()
  # A bare `auto base = temp_directory_path ();` carries no per-run suffix,
  # so a later `base / "name"` is the same fixed path in a second
  # statement. A computed leaf (`base / ("name" + std::to_string (...))`)
  # is intentionally not matched here.
  #
  # The scan advances manually with REGEX MATCH instead of collecting a
  # MATCHALL list: a match that ends at the statement's semicolon would be
  # split into two list elements, so the "bare statement" test would pass
  # for `root = temp_directory_path () / ("per-run" + ...)` and flag the
  # per-run fixtures.
  set(_temp_base_rest "${_test_source_text}")
  while(1)
    string(REGEX MATCH
      "([A-Za-z_][A-Za-z0-9_]*) = (std::filesystem::|fs::|)temp_directory_path \\(\\)[ \t\r\n]*;"
      _temp_base "${_temp_base_rest}")
    if(_temp_base STREQUAL "")
      break()
    endif()
    string(REGEX REPLACE "^([A-Za-z_][A-Za-z0-9_]*) = .*$" "\\1" _temp_base_name "${_temp_base}")
    if(NOT _temp_base_name STREQUAL "")
      string(FIND "${_test_source_text}" "${_temp_base_name} / \"" _temp_base_leaf)
      if(NOT _temp_base_leaf EQUAL -1)
        set(_fixed_fixture TRUE)
      endif()
    endif()
    string(LENGTH "${_temp_base}" _temp_base_length)
    string(FIND "${_temp_base_rest}" "${_temp_base}" _temp_base_position)
    if(_temp_base_position EQUAL -1)
      break()
    endif()
    math(EXPR _temp_base_next "${_temp_base_position} + ${_temp_base_length}")
    string(SUBSTRING "${_temp_base_rest}" ${_temp_base_next} -1 _temp_base_rest)
  endwhile()
  string(REGEX MATCHALL "char [A-Za-z0-9_]+\\[\\] = \"/tmp/[^\"]*\"" _tmp_buffers "${_test_source_text}")
  foreach(_tmp_buffer IN LISTS _tmp_buffers)
    if(NOT _tmp_buffer MATCHES "XXXXXX")
      set(_fixed_fixture TRUE)
    endif()
  endforeach()
  if(_fixed_fixture)
    string(REGEX REPLACE "\\.cpp$" "" _fixed_test_name "${_test_source}")
    string(FIND "${_serialised_text}" "${_fixed_test_name}" _serialised_test)
    if(_serialised_test EQUAL -1)
      message(FATAL_ERROR
        "${_fixed_test_name} creates a fixed temporary path but is neither RUN_SERIAL "
        "nor locked by openi2pd-fixed-tmp; use a per-run name or add the lock")
    endif()
  endif()
endforeach()

# The RPM specs build through the Fedora CMake macros and Ninja, with
# the project's build/ entry point selected through the vpath source
# directory. Some Fedora releases package the required Boost.JSON/URL
# libraries separately, so the guarded build requirements must keep a
# defined distro-macro test. Source specs use the standard RPM macros,
# declarative sysusers/tmpfiles, no imperative account scriptlets and no
# packaged /var directory payload.
foreach(_rpm_text IN ITEMS "${rpm_text}" "${rpm_git_text}")
  assert_absent("${_rpm_text}" "_smp_mflags" "RPM spec uses make/ninja directly")
  assert_absent("${_rpm_text}" "%make_build" "RPM spec uses %make_build")
  assert_absent("${_rpm_text}" "%ninja_build" "RPM spec uses %ninja_build")
  assert_absent("${_rpm_text}" "%ninja" "RPM spec uses a Ninja macro")
  assert_absent("${_rpm_text}" "useradd " "RPM spec must not run useradd in a scriptlet")
  assert_absent("${_rpm_text}" "groupadd " "RPM spec must not run groupadd in a scriptlet")
  assert_absent("${_rpm_text}" "Requires(pre): %{_sbindir}/useradd"
    "RPM spec must rely on sysusers instead of a shadow-utils %pre")
  assert_present("${_rpm_text}" "BuildRequires: cmake >= 3.24"
    "RPM spec lacks the CMake 3.24 floor")
  assert_present("${_rpm_text}" "BuildRequires: ninja-build"
    "RPM spec lacks the Ninja build dependency")
  assert_present("${_rpm_text}" "_cmake_generator Ninja"
    "RPM spec does not pin the Ninja generator")
  assert_present("${_rpm_text}" "%global _vpath_srcdir build"
    "RPM spec does not select the build/ CMake entry through _vpath_srcdir")
  assert_present("${_rpm_text}" "%cmake" "RPM spec must use the Fedora CMake macro")
  assert_present("${_rpm_text}" "%cmake_build" "RPM spec must use %cmake_build")
  assert_present("${_rpm_text}" "%cmake_install" "RPM spec must use %cmake_install")
  assert_present("${_rpm_text}" "%ctest" "RPM spec must use %ctest")
  assert_present("${_rpm_text}" "%autosetup" "RPM spec must use %autosetup")
  assert_present("${_rpm_text}" "0%{?fedora}"
    "RPM spec lacks the Fedora Boost.JSON/URL requirement guard")
  assert_absent("${_rpm_text}" "0%{?fedora} <= 43"
    "RPM spec still caps the Boost.JSON/URL requirement at Fedora 43")
  assert_present("${_rpm_text}" "boost-json"
    "RPM spec lacks the Boost.JSON build dependency")
  assert_present("${_rpm_text}" "boost-url"
    "RPM spec lacks the Boost.URL build dependency")
  assert_present("${_rpm_text}" "%{_sysusersdir}/i2pd.conf"
    "RPM spec lacks declarative sysusers policy")
  assert_present("${_rpm_text}" "%{_tmpfilesdir}/i2pd.conf"
    "RPM spec lacks declarative tmpfiles policy")
  assert_present("${_rpm_text}" "%systemd_post i2pd.service"
    "RPM spec lacks the systemd post macro")
  assert_present("${_rpm_text}" "%systemd_preun i2pd.service"
    "RPM spec lacks the systemd preun macro")
  assert_present("${_rpm_text}" "%systemd_postun_with_restart i2pd.service"
    "RPM spec lacks the systemd restart macro")
  assert_present("${_rpm_text}" "%config(noreplace)" "RPM spec lacks noreplace config files")
  assert_present("${_rpm_text}" "%license" "RPM spec lacks license files")
  assert_absent("${_rpm_text}" "%dir %attr(0700,i2pd,i2pd) %{_sharedstatedir}"
    "RPM spec must not package /var state directories")
  assert_absent("${_rpm_text}" "%dir %attr(0700,i2pd,i2pd) %{_localstatedir}/log"
    "RPM spec must not package /var log directories")
  assert_present("${_rpm_text}" "%{name}-selinux"
    "RPM spec lacks SELinux policy subpackage")
endforeach()

# Keep first-party source free of the unbounded C string functions. The
# token boundary prevents std::snprintf from matching;
# Boost/OpenSSL/system headers are excluded.
file(GLOB_RECURSE _i2pd_format_sources
  "${PROJECT_ROOT}/libi2pd/*.cpp" "${PROJECT_ROOT}/libi2pd/*.h" "${PROJECT_ROOT}/libi2pd/*.hpp"
  "${PROJECT_ROOT}/libi2pd_client/*.cpp" "${PROJECT_ROOT}/libi2pd_client/*.h"
  "${PROJECT_ROOT}/libi2pd_client/*.hpp" "${PROJECT_ROOT}/daemon/*.cpp"
  "${PROJECT_ROOT}/daemon/*.h" "${PROJECT_ROOT}/privsep/*.cpp" "${PROJECT_ROOT}/privsep/*.h"
  "${PROJECT_ROOT}/tui/*.cpp" "${PROJECT_ROOT}/tui/*.h" "${PROJECT_ROOT}/tools/*.cpp"
  "${PROJECT_ROOT}/tools/*.hpp" "${PROJECT_ROOT}/i18n/*.cpp" "${PROJECT_ROOT}/i18n/*.h"
  "${PROJECT_ROOT}/tests/*.cpp" "${PROJECT_ROOT}/tests/*.h"
  "${PROJECT_ROOT}/android/app/src/main/cpp/*.cpp" "${PROJECT_ROOT}/Win32/*.cpp"
  "${PROJECT_ROOT}/Win32/*.h")
foreach(_format_source IN LISTS _i2pd_format_sources)
  file(READ "${_format_source}" _format_text)
  string(REGEX MATCH
    "(^|[^A-Za-z0-9_])(sprintf|vsprintf|strcat|strncat|strcpy|strncpy)[ \t\r\n]*[(]"
    _unsafe_match "${_format_text}")
  if(_unsafe_match)
    message(FATAL_ERROR "unsafe C string function in ${_format_source}: ${_unsafe_match}")
  endif()
endforeach()

# Every OpenSSL/LibreSSL capability probe must be exported as a compile
# definition and have a Crypto.h fallback, so a target that includes the
# header without CMake's definitions cannot silently select a different
# branch.
file(READ "${PROJECT_ROOT}/libi2pd/Crypto.h" crypto_feature_text)
file(READ "${PROJECT_ROOT}/privsep/Worker.h" worker_header_text)
assert_present("${worker_header_text}" "worker_pid_t"
  "public Worker.h must alias the POSIX pid type for Windows parsers")
string(REGEX MATCH "set\\(I2PD_OPENSSL_PROBES[^)]*\\)" openssl_probes_block "${top_cmake_text}")
string(REGEX MATCHALL "I2PD_HAVE_[A-Z0-9_]+" crypto_probe_names "${openssl_probes_block}")
list(REMOVE_DUPLICATES crypto_probe_names)
foreach(probe_name IN LISTS crypto_probe_names)
  string(FIND "${top_cmake_text}" "${probe_name}=$<BOOL:" probe_definition)
  if(probe_definition EQUAL -1)
    message(FATAL_ERROR "CMake probe ${probe_name} is not exported as a compile definition")
  endif()
  string(FIND "${crypto_feature_text}" "#ifndef ${probe_name}" probe_fallback)
  if(probe_fallback EQUAL -1)
    message(FATAL_ERROR "Crypto.h has no fallback for probe ${probe_name}")
  endif()
endforeach()

string(FIND "${top_cmake_text}" "set(_i2pd_openssl_link_probe" link_probe_begin)
string(FIND "${top_cmake_text}"
  "check_cxx_source_compiles(\"\${_i2pd_openssl_link_probe}\"" link_probe_end)
if(link_probe_begin EQUAL -1 OR link_probe_end LESS_EQUAL link_probe_begin)
  message(FATAL_ERROR "combined OpenSSL link probe block is missing")
endif()
math(EXPR link_probe_length "${link_probe_end} - ${link_probe_begin}")
string(SUBSTRING "${top_cmake_text}" ${link_probe_begin} ${link_probe_length}
  openssl_link_probe_text)
foreach(required_symbol IN ITEMS
    "ASN1_STRING_get0_data" "ASN1_STRING_length"
    "EVP_PKEY_is_a" "EVP_PKEY_get_group_name" "EVP_PKEY_get_bn_param"
    "EVP_MD_fetch" "EVP_CIPHER_fetch" "EVP_KDF_fetch" "EVP_EC_gen"
    "SSL_set1_dnsname" "SSL_set1_host" "EVP_PKEY_SIPHASH")
  assert_present("${openssl_link_probe_text}" "${required_symbol}"
    "combined OpenSSL link probe must reference required symbol ${required_symbol}")
endforeach()
assert_present("${top_cmake_text}"
  "set(CMAKE_REQUIRED_LIBRARIES OpenSSL::SSL OpenSSL::Crypto)"
  "combined OpenSSL link probe must link the imported targets for transitive dependencies in libssl-before-libcrypto order")
assert_present("${top_cmake_text}" "i2pd_openssl_probe_stamp(_i2pd_probe_stamp)"
  "OpenSSL cache identity must include selected link inputs")
read_required("${PROJECT_ROOT}/tests/check-openssl-probe-stamp.cmake" probe_fixture)
assert_present("${probe_fixture}" "function(check_openssl_probe_stamp_fixture)"
  "Probe fixture isolation must retain the CMake 3.24 command floor")
assert_absent("${probe_fixture}" "block(" "Probe fixture must not require CMake 3.25")
assert_present("${probe_fixture}" "-Werror=dev"
  "Standalone probe policy warnings must fail the prepared regression")
include("${PROJECT_ROOT}/tests/check-openssl-probe-stamp.cmake")

file(READ "${PROJECT_ROOT}/.github/workflows/validation.yml" build_workflow_text)
assert_present("${build_workflow_text}" "mkdir -p docs/generated/source-api"
  "source-docs job must create the gitignored Doxygen output directory")

# Release assertions must survive without conflicting MSVC command macros.
read_required("${PROJECT_ROOT}/build/cmake/TestAssertions.cmake" assertion_helper)
assert_present("${assertion_helper}" "/FI\${PROJECT_ROOT}/tests/TestAssertions.h"
  "MSVC tests need source-level assertion initialization")
assert_present("${assertion_helper}" "PRIVATE -UNDEBUG"
  "GNU-style test drivers must preserve Release assertions")
read_required("${PROJECT_ROOT}/tests/TestAssertions.h" assertion_header)
assert_present("${assertion_header}" "#undef NDEBUG"
  "MSVC assertion header must revoke the Release macro")
assert_present("${assertion_header}" "#include <cassert>"
  "MSVC assertion header must initialize assertions after undefining NDEBUG")
foreach(consumer tests/CMakeLists.txt tools/CMakeLists.txt)
  read_required("${PROJECT_ROOT}/${consumer}" assertion_consumer)
  assert_present("${assertion_consumer}" "i2pd_enable_test_assertions("
    "Test assertion helper must cover ${consumer}")
endforeach()
foreach(helper IN ITEMS routerinfo-fixture)
  assert_present("${tools_cmake_text}" "i2pd_enable_test_assertions(${helper})"
    "Assertion helper must cover tools test fixture ${helper}")
endforeach()
foreach(helper IN ITEMS hybrid-peer identity-peer su3-peer interop-vector-peer)
  assert_present("${tests_cmake_text}" "i2pd_enable_test_assertions(${helper})"
    "Assertion helper must cover interop peer ${helper}")
endforeach()
read_required("${PROJECT_ROOT}/tests/test-release-assertions.cpp" assertion_regression)
assert_present("${assertion_regression}" "assert (++evaluations == 1);"
  "Release regression must evaluate an assertion operand")
read_required("${PROJECT_ROOT}/.github/workflows/build-windows.yml" assertion_workflow)
assert_present("${assertion_workflow}" "test-profile-static-lifetime test-release-assertions"
  "Selective MSVC builds must produce the assertion regression")
assert_present("${assertion_workflow}" "test-sybil-persistence test-sybil-integration"
  "Selective MSVC builds must produce both Sybil regressions")
# Resolve the closed literal grammar without evaluating PowerShell.
include("${PROJECT_ROOT}/tests/read-msvc-test-pattern.cmake")
read_msvc_test_pattern("${assertion_workflow}" assertion_filter filter_error)
if(filter_error)
  message(FATAL_ERROR "Selective MSVC CTest filter: ${filter_error}")
endif()
foreach(required_test IN ITEMS
    test-tui-protocol test-tui-terminal test-tui-pipe-name test-tui-win32-pipe
    test-tui-line-editor test-tui-workspace test-tui-console test-tui-navigation test-tui-pty test-tui-snapshot-channel test-tui-preference-store
    test-privsep-windows-ipc test-privsep-windows-isolation test-privsep-windows-supervisor
    test-win32-com-contracts test-win32-shutdown-deadline test-profile-static-lifetime test-i2p-service-readiness
    test-tunnel-destination-cache test-destination-leaseset-session test-deadline-mutex
    test-child-stop-budget test-atomic-shared-ptr test-kad-dht test-udp-ack-lifecycle
    test-ssu2-proxy-lifecycle test-ssu2-socket-lifecycle test-ssu2-receive-lifecycle test-streaming-sendstate test-streaming-packet-ownership test-streaming-destination-packets test-streaming-registration test-ratchet-tag-publication test-ratchet-key-transaction test-torrents-admission test-torrent-grant test-torrents-requests test-torrents-rpc test-eddsa
    test-signature-identity-hardening test-crypto-audit-bounds test-signed-data-bounds
    test-command-line-policy test-release-assertions test-sybil-persistence
    test-sybil-integration test-routercontext-static-keys command-line-policy-rejections
    i2pd-command-line-policy)
  if(NOT "${required_test}" MATCHES "${assertion_filter}")
    message(FATAL_ERROR "Selective MSVC CTest excludes ${required_test}")
  endif()
endforeach()

# Prepared text-only parser regressions run with this contract in CI.
set(valid_filter_fixture "$testPattern = '^' + '(test-(tui-protocol|tui-terminal|tui-line-editor|tui-workspace|tui-console|tui-navigation|tui-pty|tui-snapshot-channel|tui-preference-store|tui-pipe-name|tui-win32-pipe|privsep-windows-(ipc|isolation|supervisor)|win32-com-contracts|win32-shutdown-deadline|profile-static-lifetime|i2p-service-readiness|tunnel-destination-cache|destination-leaseset-session|deadline-mutex|child-stop-budget|atomic-shared-ptr|kad-dht|udp-ack-lifecycle|ssu2-proxy-lifecycle|ssu2-socket-lifecycle|ssu2-receive-lifecycle|streaming-sendstate|streaming-packet-ownership|streaming-destination-packets|streaming-registration|ratchet-tag-publication|ratchet-key-transaction|torrents-admission|torrent-grant|torrents-requests|torrents-rpc|eddsa|signature-identity-hardening|crypto-audit-bounds|signed-data-bounds|command-line-policy|release-assertions|sybil-persistence|sybil-integration|routercontext-static-keys)|command-line-policy-rejections|i2pd-command-line-policy)' + '$'\nctest -R $testPattern\n")
read_msvc_test_pattern("${valid_filter_fixture}" fixture_pattern fixture_error)
if(fixture_error OR NOT fixture_pattern STREQUAL assertion_filter)
  message(FATAL_ERROR "MSVC literal concatenation fixture failed")
endif()
foreach(mutation IN ITEMS variable command no_consumer release-assertions torrent-grant
    sybil-persistence sybil-integration routercontext-static-keys duplicate_consumer chained_consumer)
  set(mutated_filter "${valid_filter_fixture}")
  if(mutation STREQUAL variable)
    string(REPLACE " + '$'" " + $unexpected" mutated_filter "${mutated_filter}")
  elseif(mutation STREQUAL command)
    string(REPLACE " + '$'" " + $(Get-Content secret)" mutated_filter "${mutated_filter}")
  elseif(mutation STREQUAL no_consumer)
    string(REPLACE "-R $testPattern" "-R '.*'" mutated_filter "${mutated_filter}")
  elseif(mutation MATCHES "^(release-assertions|torrent-grant|sybil-persistence|sybil-integration|routercontext-static-keys)$")
    string(REPLACE "|${mutation}" "" mutated_filter "${mutated_filter}")
  elseif(mutation STREQUAL duplicate_consumer)
    string(REPLACE "-R $testPattern" "-R $testPattern -R '.*'" mutated_filter "${mutated_filter}")
  else()
    string(REPLACE "-R $testPattern" "-R $testPattern; Get-Content secret" mutated_filter "${mutated_filter}")
  endif()
  if(mutated_filter STREQUAL valid_filter_fixture)
    message(FATAL_ERROR "MSVC filter mutation did not change its input: ${mutation}")
  endif()
  read_msvc_test_pattern("${mutated_filter}" fixture_pattern fixture_error)
  if(NOT fixture_error OR fixture_pattern)
    message(FATAL_ERROR "MSVC filter mutation was accepted: ${mutation}")
  endif()
endforeach()

# Compile-free guards for Asio and ownership patterns that already broke
# target builds: free async_read_some is not an Asio function, and the
# I2PService weak owner is not convertible to a derived weak_ptr.
read_required("${PROJECT_ROOT}/libi2pd/NTCP2.cpp" ntcp2_source)
assert_absent("${ntcp2_source}" "boost::asio::async_read_some"
  "NTCP2 length read must use the stream member async_read_some")
read_required("${PROJECT_ROOT}/libi2pd_client/TorrentsTunnel.cpp" torrents_tunnel_source)
assert_absent("${torrents_tunnel_source}"
  "const std::weak_ptr<TorrentsTunnel> owner = weak_from_this"
  "TorrentsTunnel must cast its I2PService weak owner explicitly")
read_required("${PROJECT_ROOT}/libi2pd_client/TorrentsControl.h" torrents_control_header)
string(FIND "${torrents_control_header}" "#ifndef NO_TORRENTS" torrents_guard_position)
string(FIND "${torrents_control_header}"
  "inline constexpr size_t MAX_TORRENT_METADATA_SIZE" torrents_metadata_position)
if(torrents_guard_position EQUAL -1 OR torrents_metadata_position EQUAL -1
    OR torrents_metadata_position GREATER torrents_guard_position)
  message(FATAL_ERROR
    "MAX_TORRENT_METADATA_SIZE must be visible before the NO_TORRENTS guard")
endif()

read_required("${PROJECT_ROOT}/tests/interop/check-vectors.pl" vector_runner)
assert_present("${vector_runner}" "File::Temp->new("
  "Vector runner must stage decoded fixture bytes in a private temporary file")
assert_present("${vector_runner}" "run_binary( $binary, $c, $bytes )"
  "Vector runner must pass decoded bytes to the harness")
read_required("${PROJECT_ROOT}/tests/interop/IdentityExchange.java" identity_exchange)
assert_present("${identity_exchange}" "generateSigningKeys(type)"
  "Identity exchange must sign with a generated CRT-compatible keypair")
assert_absent("${identity_exchange}" "keyBytes.length - signingPrivateLen"
  "Identity exchange must not reconstruct an RSA plain key from a key stream")
read_required("${PROJECT_ROOT}/tests/interop/MixedRouterExchange.java" mixed_exchange)
assert_present("${mixed_exchange}" "router.blocklist.enable"
  "Loopback Java interop router must disable the bogon blocklist")
assert_present("${mixed_exchange}" "router.forceBandwidthClass"
  "Loopback Java interop router must advertise a high-bandwidth class")
assert_present("${mixed_exchange}" "i2np.udp.status"
  "Loopback Java interop router must preserve reachable status without a peer test")
assert_present("${mixed_exchange}" "commSystem().isRunning()"
  "Mixed-router readiness must use the Java router service state")
assert_present("${mixed_exchange}" "clientManager().isAlive()"
  "Mixed-router readiness must wait for the Java client manager")
assert_absent("${mixed_exchange}" "portOpen("
  "Mixed-router readiness must not probe Java NTCP2 with connect/close")
assert_present("${mixed_exchange}" "i2p.streaming.profile"
  "Mixed-router I2CP session options must select interactive peer policy")
read_required("${PROJECT_ROOT}/tests/interop/mixed-router-exchange.sh" mixed_script)
assert_present("${mixed_exchange}" "new net.i2p.sam.SAMBridge"
  "Mixed exchange must start the reference SAM listener")
assert_present("${mixed_script}" "sam-version-probe.pl\" 28657 28656"
  "Probe Java and native SAM endpoints in that order")
assert_present("${mixed_script}" "sleep $((100 - elapsed))"
  "Mixed-router script must wait out Java's startup tunnel throttle before native")
assert_present("${mixed_script}" "libjbigi-linux-none_64.so"
  "Mixed-router script must load reference jbigi to avoid Java slow-mode congestion")
assert_present("${mixed_script}" "java.library.path"
  "Mixed-router script must pass the jbigi library path to the Java router")
assert_present("${mixed_script}" "--trust.enabled=true --trust.routers=\"$java_hash\""
  "Mixed-router native must trust the sole Java peer so it publishes reachable status")
read_required("${PROJECT_ROOT}/tests/interop/I2PTunnelExchange.java"
  tunnel_proxy_exchange)
foreach(tunnel_proxy_pin IN ITEMS
    "props.setProperty(\"targetPort\", \"1\")"
    "props.setProperty(\"option.targetForPort.\" + destinationPort, \"127.0.0.1:\" + backendPort)"
    "routeServicePort(httpServerProps, httpDestPort, httpBackendPort)"
    "routeServicePort(tcpServerProps, tcpDestPort, tcpBackendPort)"
    "router.networkID"
    "router.reseedDisable"
    "router.blocklist.enable"
    "i2np.allowLocal"
    "i2np.udp.status"
    "props.setProperty(\"option.shouldBundleReplyInfo\", \"true\")"
    "TunnelController"
    "httpserver"
    "httpclient"
    "sockstunnel"
    "destinationB32")
  assert_present("${tunnel_proxy_exchange}" "${tunnel_proxy_pin}"
    "I2PTunnel interop helper must retain isolated Java tunnel setup")
endforeach()
assert_absent("${tunnel_proxy_exchange}" "portOpen("
  "I2PTunnel interop helper must not probe Java NTCP2 with connect/close")
read_required("${PROJECT_ROOT}/tests/interop/tunnel-proxy-exchange.sh"
  tunnel_proxy_script)
foreach(tunnel_proxy_script_pin IN ITEMS
    "run_direction native\nrun_direction java"
    "--netid=42"
    "reseed.disable = true"
    "addressbook.enabled = false"
    "--httpproxy.enabled=0 --socksproxy.enabled=0"
    "--trust.enabled=true --trust.routers=\"$java_hash\""
    "TUNNEL_PROXY_OK")
  assert_present("${tunnel_proxy_script}" "${tunnel_proxy_script_pin}"
    "I2PTunnel interop script must keep loopback isolation and matrix verdict")
endforeach()
read_required("${PROJECT_ROOT}/tests/interop/proxy-service-probe.pl"
  tunnel_proxy_probe)
foreach(tunnel_proxy_probe_pin IN ITEMS
    "read_to_eof( $sock, $deadline, $buffer, int($length) )"
    "defined read_to_eof( $sock, $deadline, $buffer, 0 )"
    "read_pong( $sock, $deadline, $buffer, $token )"
    "read_pong( $sock, $deadline, '', $token )"
    "PeerAddr => '127.0.0.1'"
    "valid_b32"
    "http-negative"
    "socks-negative"
    "PROXY_PROBE_OK")
  assert_present("${tunnel_proxy_probe}" "${tunnel_proxy_probe_pin}"
    "I2PTunnel proxy probe must remain loopback-only and allowlisted")
endforeach()
read_required("${PROJECT_ROOT}/.github/workflows/build-linux.yml" build_linux_workflow)
read_required("${PROJECT_ROOT}/tests/interop/InteropIsolation.java" java_isolation)
read_required("${PROJECT_ROOT}/tests/interop/lib/Openi2pd/InteropIsolation.pm" perl_isolation)
foreach(pin IN ITEMS
    "Files.isSameFile(Path.of(\"/run/netns/interop\"), Path.of(\"/proc/self/ns/net\"))"
    "info.readBytes(input, true)"
    "info.getNetworkId() != NETWORK_ID"
    "readFixtureFile(source, RouterInfo.MAX_UNCOMPRESSED_SIZE)"
    "verifyPeer(javaRoot, nativeRoot)"
    "verifyPeer(nativeRoot, javaRoot)"
    "List.of(\"router.inboundPool.\", \"router.outboundPool.\")"
    "props.setProperty(pool + \"length\", \"1\")"
    "props.setProperty(pool + \"lengthVariance\", \"0\")"
    "props.setProperty(pool + \"quantity\", \"1\")")
  assert_present("${java_isolation}" "${pin}" "Require isolated Java peers and exploratory tunnels")
endforeach()
foreach(pin IN ITEMS
    "I2PClient.PROP_TCP_HOST + \"=127.0.0.1\""
    "I2PClient.PROP_TCP_PORT + \"=\" + i2cpPort"
    "StandardCharsets.UTF_8), 1234, 2345)"
    "StandardCharsets.UTF_8), 2345, 1234)")
  assert_present("${mixed_exchange}" "${pin}" "Pin the SAM bridge to the fixture and verify port reversal")
endforeach()
foreach(pin IN ITEMS "CapInh CapPrm CapEff CapBnd CapAmb" "NoNewPrivs" "/run/netns/interop"
    "/proc/self/ns/net" "check_privileges( read_snapshot" "check_interfaces( read_snapshot")
  assert_present("${perl_isolation}" "${pin}" "Require a loopback-only unprivileged process")
endforeach()
foreach(exchange IN ITEMS MixedRouterExchange I2PTunnelExchange)
  assert_present("${build_linux_workflow}" "tests/interop/${exchange}.java tests/interop/InteropIsolation.java"
    "Build both mixed runners with the isolation helper")
endforeach()
foreach(helper IN ITEMS mixed_exchange tunnel_proxy_exchange)
  foreach(pin IN ITEMS "InteropIsolation.requirePrivateNetwork()"
      "case \"seed\", \"verify\" -> InteropIsolation.runPeerInfo(args)"
      "InteropIsolation.configureExploratoryPools(props)" "InteropIsolation.prepareClientFiles(root)")
    assert_present("${${helper}}" "${pin}" "Every Java helper must enter the private topology")
  endforeach()
  assert_present("${${helper}}" "props.setProperty(\"time.disabled\", \"true\")"
    "Mixed Java routers must disable NTP")
  assert_present("${${helper}}" "props.setProperty(\"i2np.upnp.enable\", \"false\")"
    "Mixed Java routers must disable UPnP")
endforeach()
foreach(driver IN ITEMS mixed_script tunnel_proxy_script)
  assert_present("${${driver}}" "clients/sam-stream-exchange.pl\" --check-isolation"
    "Check isolation before starting either mixed driver")
  assert_present("${${driver}}" "nettime.enabled = false" "Disable native NTP")
  assert_present("${${driver}}" "upnp.enabled = false" "Disable native UPnP")
endforeach()
foreach(driver IN ITEMS mixed-router-exchange tunnel-proxy-exchange)
  string(REPLACE "\\\n" " " joined "${build_linux_workflow}")
  if(NOT joined MATCHES
      "sudo ip netns exec interop /usr/bin/setpriv [^\n]*--bounding-set=-all --inh-caps=-all --ambient-caps=-all [^\n]*--no-new-privs [^\n]*timeout --kill-after=30s [0-9]+s tests/interop/${driver}[.]sh")
    message(FATAL_ERROR "Run ${driver} unprivileged in the isolated network")
  endif()
endforeach()
foreach(tunnel_workflow_pin IN ITEMS
    "tunnel-proxy-interop:"
    "buildI2PTunnelJars"
    "tests/interop/tunnel-proxy-exchange.sh")
  assert_present("${build_linux_workflow}" "${tunnel_workflow_pin}"
    "Manual Linux workflow must build and run the I2PTunnel/proxy interop matrix")
endforeach()
read_required("${PROJECT_ROOT}/libi2pd/Destination.h" destination_header)
assert_present("${destination_header}" "void Start () override;"
  "RunnableClientDestination::Start must carry override")
assert_present("${destination_header}" "void Stop () override;"
  "RunnableClientDestination::Stop must carry override")
read_required("${PROJECT_ROOT}/libi2pd_client/AddressBook.h" addressbook_header)
assert_absent("${addressbook_header}" "AddressBook & m_Book;"
  "AddressBookSubscription must not retain an unused book reference")

message(STATUS "build-system-static: OK")

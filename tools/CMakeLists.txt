# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: CMakeLists.txt.
#
# Defines the auxiliary native tool executables and links them against
# libi2pd (autoconf_i2pd also against libi2pdlang). It installs
# i2pdctl and, under BUILD_TESTING with Perl, registers syntax,
# portability, branding, maintenance, comment-integrity and
# install-layout tests.
#

include("${PROJECT_ROOT}/build/cmake/TestAssertions.cmake")

set(I2PD_TOOLS
  autoconf_i2pd
  b33address
  b33offlinekeys
  famtool
  i2pbase64
  keygen
  keyinfo
  offlinekeys
  regaddr
  regaddr_3ld
  regaddralias
  routerinfo
  vain
  verifyhost
  x25519
)
string(REPLACE ";" "," I2PD_TOOLS_INVENTORY "${I2PD_TOOLS}")

# The getopt compatibility layer is only needed where the platform lacks
# <getopt.h>; on POSIX the translation unit is empty and libc provides it.
set(I2PD_TOOLS_GETOPT_SOURCE)
if(WIN32)
  set(I2PD_TOOLS_GETOPT_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/common/getopt.cpp")
endif()

foreach(tool IN LISTS I2PD_TOOLS)
  add_executable(${tool}
    "${CMAKE_CURRENT_SOURCE_DIR}/${tool}.cpp"
    ${I2PD_TOOLS_GETOPT_SOURCE})
  target_compile_features(${tool} PRIVATE cxx_std_23)
  # libi2pd publishes its own include directories. Only the tool-local
  # "common/..." headers need an extra search root.
  target_include_directories(${tool} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  # No tool includes a libi2pdclient header; linking it pulled Boost.JSON/URL
  # and the client graph into every auxiliary executable.
  target_link_libraries(${tool} PRIVATE libi2pd i2pd_warnings Threads::Threads)
  if(tool STREQUAL "autoconf_i2pd")
    # The interactive generator is the only translated tool.
    target_link_libraries(${tool} PRIVATE libi2pdlang)
  endif()
  i2pd_enable_sanitizers(${tool})
endforeach()

install(TARGETS ${I2PD_TOOLS}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT Tools)

# i2pdctl is a Perl client for the retained I2PControl service. It uses only
# core Perl modules plus the system openssl binary for the self-signed HTTPS
# fallback; it is not a dependency of the daemon. Runtime requirements are a
# Perl 5 interpreter and either IO::Socket::SSL or the openssl command.
install(PROGRAMS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/i2pdctl"
  DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT Tools)
# Every imported tool binary must travel with its BSD-3 attribution. When the
# documentation component is installed it owns the same file, so keep exactly
# one install rule to avoid two components racing on one destination.
if(NOT I2PD_INSTALL_DOCS)
  install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
    RENAME LICENSE.i2pd-tools COMPONENT Tools)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  # CI creates a signed public RouterInfo through the production serializer;
  # no binary fixture or private keys are installed or checked into the tree.
  add_executable(routerinfo-fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/routerinfo-fixture.cpp")
  target_compile_features(routerinfo-fixture PRIVATE cxx_std_23)
  target_include_directories(routerinfo-fixture PRIVATE "${LIBI2PD_DIR}")
  target_link_libraries(routerinfo-fixture PRIVATE
    libi2pd i2pd_warnings Threads::Threads)
  i2pd_enable_test_assertions(routerinfo-fixture)
  i2pd_enable_sanitizers(routerinfo-fixture)

  find_package(Perl)

  if(NOT PERL_EXECUTABLE)
    if(I2PD_REQUIRE_PERL)
      message(FATAL_ERROR "I2PD_REQUIRE_PERL=ON but no Perl interpreter was found")
    endif()
    message(STATUS "Perl not found: i2pdctl and Perl static checks are not registered")
  endif()
  if(PERL_EXECUTABLE)
    # The validator contract creates isolated Git fixtures. Resolve its
    # runtime dependency now instead of failing inside the first test.
    find_package(Git 2.28 REQUIRED)
    get_filename_component(I2PD_TEST_GIT_BINDIR "${GIT_EXECUTABLE}" DIRECTORY)
    add_test(NAME perl-i2pdctl-syntax
      COMMAND "${PERL_EXECUTABLE}" -c "${CMAKE_CURRENT_SOURCE_DIR}/scripts/i2pdctl")
    set_tests_properties(perl-i2pdctl-syntax PROPERTIES LABELS "perl;static" TIMEOUT 30)

    # Compile every other maintained Perl program/test without executing
    # it. This catches stale module names and accidental non-Perl syntax
    # before the regression tests run. i2pdctl is covered by the
    # dedicated target above and is therefore absent here.
    set(I2PD_PERL_SYNTAX_SCRIPTS
      "${PROJECT_ROOT}/build/windows-manual.pl"
      "${PROJECT_ROOT}/tests/android-javadoc-regex.t"
      "${PROJECT_ROOT}/scripts/validate-agent-knowledge.pl"
      "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_validator.t"
      "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_workstreams.t"
      "${PROJECT_ROOT}/tests/agent_knowledge_validator/fixtures/execution-marker.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doc-links.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doc-nav.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doxygen-params.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/validate-branding.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-workflows.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-shell-policy.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/provision-client-auth.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-packaging-metadata.pl"
      "${PROJECT_ROOT}/scripts/packaging/check-packaging-inventory.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/client-auth.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp-comment-integrity.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/i2pdctl.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/validate-branding.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/perl-portability.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/maintenance-checkers.t"
      "${PROJECT_ROOT}/tests/i18n-catalog-fixtures.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/make-drivers.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/interop-helpers.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/update-packaging-metadata.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging-inventory.t"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/record-build-command.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/vector-status-stub.pl"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/signal-child.pl"
      "${PROJECT_ROOT}/tests/daemon-recovery.pl"
      "${PROJECT_ROOT}/tests/interop/check-vectors.pl"
      "${PROJECT_ROOT}/tests/interop/check-ctest-verdicts.pl"
      "${PROJECT_ROOT}/tests/interop/hex-to-binary.pl"
      "${PROJECT_ROOT}/tests/interop/sam-stream-send.pl"
      "${PROJECT_ROOT}/tests/interop/clients/sam-stream-exchange.pl"
      "${PROJECT_ROOT}/tests/interop/clients/snark-exchange.pl"
      "${PROJECT_ROOT}/tests/interop/sam-version-probe.pl"
      "${PROJECT_ROOT}/tests/interop/reports/sam-report.pl"
      "${PROJECT_ROOT}/tests/interop/proxy-service-probe.pl"
      "${PROJECT_ROOT}/android/tools/compact-vector-paths.pl"
      "${PROJECT_ROOT}/android/tools/check-android-locales.pl"
      "${PROJECT_ROOT}/android/tools/check-android-javadoc.pl"
      "${PROJECT_ROOT}/android/tools/check-android-jni-symbols.pl"
      "${PROJECT_ROOT}/i18n/check-i18n-catalogs.pl")
    # Keep module build inputs explicit. The portability guard compares
    # this inventory with recursive source discovery to detect drift.
    set(I2PD_PERL_MODULES
      "${PROJECT_ROOT}/tests/interop/lib/Openi2pd/InteropIsolation.pm"
      "${PROJECT_ROOT}/scripts/lib/Openi2pd/AgentKnowledge/TOML.pm")
    list(APPEND I2PD_PERL_SYNTAX_SCRIPTS ${I2PD_PERL_MODULES})
    foreach(script IN LISTS I2PD_PERL_SYNTAX_SCRIPTS)
      get_filename_component(script_name "${script}" NAME)
      if(script MATCHES "[.]pm$")
        file(RELATIVE_PATH script_name "${PROJECT_ROOT}" "${script}")
        string(REPLACE "/" "-" script_name "${script_name}")
      endif()
      string(REPLACE "." "-" script_name "${script_name}")
      add_test(NAME "perl-syntax-${script_name}"
        COMMAND "${PERL_EXECUTABLE}" -c "${script}")
      set_tests_properties("perl-syntax-${script_name}" PROPERTIES LABELS "perl;static" TIMEOUT 30)
    endforeach()

    add_test(NAME perl-portability
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/perl-portability.t")
    add_test(NAME perl-agent-knowledge-contract
      COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_validator.t")
    add_test(NAME perl-agent-workstreams
      COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_workstreams.t")
    set_tests_properties(perl-agent-workstreams PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static;docs"
      TIMEOUT 30)
    set_tests_properties(perl-agent-knowledge-contract PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${I2PD_TEST_GIT_BINDIR}"
      LABELS "perl;static;docs"
      TIMEOUT 120)
    add_test(NAME shell-policy-static
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-shell-policy.pl")
    set_tests_properties(shell-policy-static PROPERTIES LABELS "perl;static;ci" TIMEOUT 60)
    add_test(NAME perl-interop-helpers
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/interop-helpers.t")
    set_tests_properties(perl-interop-helpers PROPERTIES LABELS "perl;interop;static" TIMEOUT 120)
    if(UNIX)
      add_test(NAME perl-client-auth
        COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/client-auth.t")
      set_tests_properties(perl-client-auth PROPERTIES LABELS "perl;tools;security" TIMEOUT 30)
      find_program(I2PD_POSIX_SHELL NAMES sh REQUIRED)
      if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME mixed-child-status
          COMMAND "${I2PD_POSIX_SHELL}" "${PROJECT_ROOT}/tests/interop/test-stop-process.sh")
        set_tests_properties(mixed-child-status PROPERTIES LABELS "interop;ci" TIMEOUT 60)
      endif()
      foreach(shell_source IN ITEMS tools/scripts/sync-branding-assets.sh
          build/make-driver.sh debian/build-driver.sh
          contrib/static/debian/install-payload.sh contrib/openbsd/port/install-examples.sh
          contrib/ci/unix-port-test.sh contrib/ci/linux-worker-tests.sh
          contrib/rc.d/i2pd-service
          contrib/freebsd/i2pd.rc contrib/netbsd/i2pd.rc
          tests/interop/stop-process.sh tests/interop/mixed-router-exchange.sh
          tests/interop/tunnel-proxy-exchange.sh tests/interop/snark-exchange.sh)
        string(REPLACE "/" "-" shell_name "${shell_source}")
        add_test(NAME "shell-syntax-${shell_name}"
          COMMAND "${I2PD_POSIX_SHELL}" -n "${PROJECT_ROOT}/${shell_source}")
        set_tests_properties("shell-syntax-${shell_name}" PROPERTIES LABELS "static;ci" TIMEOUT 30)
      endforeach()
      add_test(NAME perl-make-drivers
        COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/make-drivers.t")
      set_tests_properties(perl-make-drivers PROPERTIES LABELS "perl;static;packaging" TIMEOUT 120)
    endif()
    set_tests_properties(perl-portability PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static"
      TIMEOUT 60)

    add_test(NAME perl-validate-branding
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/validate-branding.t")
    set_tests_properties(perl-validate-branding PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static"
      TIMEOUT 60)

    # Negative fixtures for the maintenance checkers: a checker that silently
    # stops detecting a broken input must fail this suite.
    add_test(NAME perl-maintenance-checkers
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/maintenance-checkers.t")
    set_tests_properties(perl-maintenance-checkers PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static"
      TIMEOUT 120)

    # Compile-free scan of the maintained C/C++ tree for nested and
    # unterminated block comments. The suite takes no arguments and
    # derives the repository root from its own location.
    add_test(NAME perl-cpp-comment-integrity
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp-comment-integrity.t")
    set_tests_properties(perl-cpp-comment-integrity PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static"
      TIMEOUT 300)

    if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_BINDIR}")
      add_test(NAME perl-install-layout
        COMMAND "${CMAKE_COMMAND}"
          "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
          "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/perl-install"
          "-DPERL_EXECUTABLE=${PERL_EXECUTABLE}"
          "-DINSTALL_BINDIR=${CMAKE_INSTALL_BINDIR}"
          "-DINSTALL_DOCDIR=${CMAKE_INSTALL_DOCDIR}"
          "-DINSTALL_MANDIR=${CMAKE_INSTALL_MANDIR}"
          "-DTOOLS=${I2PD_TOOLS_INVENTORY}"
          "-DI2PD_INSTALL_DOCS=${I2PD_INSTALL_DOCS}"
          "-DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
          "-DINSTALL_CONFIG=$<CONFIG>"
          "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/test-perl-install.cmake")
      set_tests_properties(perl-install-layout PROPERTIES
        LABELS "perl;install"
        TIMEOUT 120)
    endif()
  endif()
  if(PERL_EXECUTABLE)
    # Use the selected interpreter for every TAP file. A separately found
    # prove wrapper can select another Perl through its shebang or BAT
    # launcher, mixing incompatible filesystem/process encodings.
    add_test(NAME perl-i2pdctl
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/i2pdctl.t")
    set_tests_properties(perl-i2pdctl PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;integration"
      TIMEOUT 120)
    add_test(NAME perl-update-packaging-metadata
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/update-packaging-metadata.t")
    set_tests_properties(perl-update-packaging-metadata PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;packaging;static"
      TIMEOUT 120)
    add_test(NAME perl-packaging-inventory
      COMMAND "${PERL_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging-inventory.t")
    set_tests_properties(perl-packaging-inventory PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;packaging;static"
      TIMEOUT 120)
  endif()

  # Perl::Critic is deliberately opt-in: it is not part of the OpenBSD base
  # Perl runtime and no CPAN or runtime download is permitted.
  if(I2PD_PERL_CRITIC)
    if(NOT PERL_EXECUTABLE)
      message(FATAL_ERROR "I2PD_PERL_CRITIC=ON but Perl is unavailable")
    else()
      find_program(PERLCRITIC_EXECUTABLE perlcritic)
    endif()
    if(PERL_EXECUTABLE AND NOT PERLCRITIC_EXECUTABLE)
      message(FATAL_ERROR "I2PD_PERL_CRITIC=ON but perlcritic is unavailable")
    elseif(PERL_EXECUTABLE)
    add_test(NAME perl-critic
      COMMAND "${PERLCRITIC_EXECUTABLE}"
        --profile "${PROJECT_ROOT}/.perlcriticrc"
        "${PROJECT_ROOT}/build/windows-manual.pl"
        "${PROJECT_ROOT}/tests/android-javadoc-regex.t"
        "${PROJECT_ROOT}/scripts/validate-agent-knowledge.pl"
        "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_validator.t"
        "${PROJECT_ROOT}/tests/agent_knowledge_validator/test_workstreams.t"
        "${PROJECT_ROOT}/tests/agent_knowledge_validator/fixtures/execution-marker.pl"
        ${I2PD_PERL_MODULES}
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/i2pdctl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doc-links.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doc-nav.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-doxygen-params.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/validate-branding.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-workflows.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-shell-policy.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/provision-client-auth.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/update-packaging-metadata.pl"
        "${PROJECT_ROOT}/scripts/packaging/check-packaging-inventory.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/client-auth.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp-comment-integrity.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/i2pdctl.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/validate-branding.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/perl-portability.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/maintenance-checkers.t"
        "${PROJECT_ROOT}/tests/i18n-catalog-fixtures.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/make-drivers.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/interop-helpers.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/update-packaging-metadata.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging-inventory.t"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/record-build-command.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/vector-status-stub.pl"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/signal-child.pl"
        "${PROJECT_ROOT}/tests/daemon-recovery.pl"
        "${PROJECT_ROOT}/tests/interop/check-vectors.pl"
        "${PROJECT_ROOT}/tests/interop/check-ctest-verdicts.pl"
        "${PROJECT_ROOT}/tests/interop/hex-to-binary.pl"
        "${PROJECT_ROOT}/tests/interop/sam-stream-send.pl"
        "${PROJECT_ROOT}/tests/interop/clients/sam-stream-exchange.pl"
        "${PROJECT_ROOT}/tests/interop/clients/snark-exchange.pl"
        "${PROJECT_ROOT}/tests/interop/sam-version-probe.pl"
        "${PROJECT_ROOT}/tests/interop/reports/sam-report.pl"
        "${PROJECT_ROOT}/tests/interop/proxy-service-probe.pl"
        "${PROJECT_ROOT}/android/tools/compact-vector-paths.pl"
        "${PROJECT_ROOT}/android/tools/check-android-locales.pl"
        "${PROJECT_ROOT}/android/tools/check-android-javadoc.pl"
        "${PROJECT_ROOT}/android/tools/check-android-jni-symbols.pl"
        "${PROJECT_ROOT}/i18n/check-i18n-catalogs.pl")
    set_tests_properties(perl-critic PROPERTIES
      WORKING_DIRECTORY "${PROJECT_ROOT}"
      LABELS "perl;static;critic"
      TIMEOUT 300)
    endif()
  endif()

  # Exercise the MSVC getopt shim on the host as well. Built with the test
  # macro so the implementation is compiled on POSIX too.
  add_executable(test-tools-getopt
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test-tools-getopt.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/common/getopt.cpp")
  target_compile_features(test-tools-getopt PRIVATE cxx_std_23)
  target_compile_definitions(test-tools-getopt PRIVATE I2PD_TOOLS_GETOPT_TEST)
  target_include_directories(test-tools-getopt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(test-tools-getopt PRIVATE i2pd_warnings)
  i2pd_enable_test_assertions(test-tools-getopt)
  i2pd_enable_sanitizers(test-tools-getopt)
  include("${PROJECT_ROOT}/build/cmake/SanitizerReports.cmake")
  add_test(NAME tools-getopt COMMAND test-tools-getopt)
  set_tests_properties(tools-getopt PROPERTIES LABELS "tools;cli;unit" TIMEOUT 30)

  add_executable(test-tools-common
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test-tools-common.cpp")
  target_compile_features(test-tools-common PRIVATE cxx_std_23)
  target_include_directories(test-tools-common PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(test-tools-common PRIVATE
    libi2pd i2pd_warnings Threads::Threads)
  i2pd_enable_test_assertions(test-tools-common)
  i2pd_enable_sanitizers(test-tools-common)
  add_test(NAME tools-common COMMAND test-tools-common)
  set_tests_properties(tools-common PROPERTIES
    LABELS "tools;security;unit" TIMEOUT 30)

  add_test(NAME tools-hardening
    COMMAND ${CMAKE_COMMAND}
      "-DTOOLS_DIR=$<TARGET_FILE_DIR:keygen>"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}"
      "-DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test-tools-hardening.cmake")
  set_tests_properties(tools-hardening PROPERTIES
    TIMEOUT 180 LABELS "tools;security;cli;integration")

  # Exact exit-code and stdout/stderr contracts, plus same-file and CRLF
  # regressions that the merged-stream smoke/regression scripts cannot see.
  add_test(NAME tools-cli
    COMMAND ${CMAKE_COMMAND}
      "-DTOOLS_DIR=$<TARGET_FILE_DIR:keygen>"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}"
      "-DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test-tools-cli.cmake")
  set_tests_properties(tools-cli PROPERTIES TIMEOUT 120 LABELS "tools;cli;integration")

  add_test(NAME tools-smoke
    COMMAND ${CMAKE_COMMAND}
      -DTOOLS_DIR=$<TARGET_FILE_DIR:keygen>
      "-DROUTERINFO_FIXTURE_HELPER=$<TARGET_FILE:routerinfo-fixture>"
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}
      -DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test-tools.cmake")
  set_tests_properties(tools-smoke PROPERTIES TIMEOUT 60 LABELS "tools;cli;integration")

  add_test(NAME tools-regressions
    COMMAND ${CMAKE_COMMAND}
      "-DTOOLS_DIR=$<TARGET_FILE_DIR:keygen>"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}"
      "-DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test-tools-regressions.cmake")
  set_tests_properties(tools-regressions PROPERTIES TIMEOUT 600 LABELS "tools;cli;integration")

  set_property(TEST tools-getopt tools-common tools-hardening
    tools-cli tools-smoke tools-regressions
    PROPERTY FAIL_REGULAR_EXPRESSION "${I2PD_SANITIZER_REPORT}")

  add_test(NAME tools-inventory
    COMMAND ${CMAKE_COMMAND}
      "-DTOOLS_DIR=$<TARGET_FILE_DIR:keygen>"
      "-DTOOLS=${I2PD_TOOLS_INVENTORY}"
      "-DTOOLS_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
      "-DTOOLS_UPSTREAM_MANIFEST=${PROJECT_ROOT}/contrib/upstream/tools-files.txt"
      "-DCMAKE_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/test-tools-inventory.cmake")
  set_tests_properties(tools-inventory PROPERTIES TIMEOUT 30 LABELS "tools;static")
endif()

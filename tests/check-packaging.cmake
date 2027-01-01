# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check packaging.
#
# Compile-free checks for the POSIX front-end and the maintained
# packaging files. This script never configures, builds, installs or
# runs a package.
#

# Repository inventories must not traverse directory symlinks.
cmake_policy(SET CMP0009 NEW)
# Compare quoted strings literally so variable names such as "destination"
# remain function parameter values only when dereferenced explicitly.
cmake_policy(SET CMP0054 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_file path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing packaging file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(assert_contains text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${needle}'")
  endif()
endfunction()

function(assert_absent text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: forbidden '${needle}'")
  endif()
endfunction()

read_file("${PROJECT_ROOT}/Makefile" root_make)
read_file("${PROJECT_ROOT}/build/make-driver.sh" make_driver)
read_file("${PROJECT_ROOT}/debian/build-driver.sh" debian_driver)
read_file("${PROJECT_ROOT}/contrib/static/debian/install-payload.sh" static_install_driver)
read_file("${PROJECT_ROOT}/contrib/static/debian/rules" static_debian_rules)
read_file("${PROJECT_ROOT}/contrib/openbsd/port/install-examples.sh" openbsd_install_driver)
read_file("${PROJECT_ROOT}/tests/Makefile" test_make)
read_file("${PROJECT_ROOT}/build/CMakeLists.txt" top_cmake)
read_file("${PROJECT_ROOT}/build/cmake/i2pdConfig.cmake" package_config)
read_file("${PROJECT_ROOT}/contrib/rpm/i2pd.spec" rpm)
read_file("${PROJECT_ROOT}/contrib/rpm/i2pd-git.spec" rpm_git)
read_file("${PROJECT_ROOT}/contrib/rpm/i2pd.rpmlintrc" rpm_rpmlintrc)
read_file("${PROJECT_ROOT}/contrib/ci/fedora-rpm-build.sh" fedora_rpm_build)
read_file("${PROJECT_ROOT}/contrib/static/package.sh" static_package)
read_file("${PROJECT_ROOT}/contrib/static/build-musl.sh" static_musl_build)
read_file("${PROJECT_ROOT}/contrib/static/BUNDLED-NOTICES" static_bundled_notices)
read_file("${PROJECT_ROOT}/contrib/static/debian/copyright-bundled" static_debian_copyright_bundled)
read_file("${PROJECT_ROOT}/contrib/static/i2pd.spec" static_rpm_spec)
read_file("${PROJECT_ROOT}/contrib/homebrew/Formula/openi2pd.rb" homebrew_formula)
read_file("${PROJECT_ROOT}/contrib/homebrew/README.md" homebrew_readme)
read_file("${PROJECT_ROOT}/contrib/selinux/README.md" selinux_readme)
read_file("${PROJECT_ROOT}/contrib/selinux/openi2pd.te" selinux_te)
read_file("${PROJECT_ROOT}/contrib/selinux/openi2pd.if" selinux_if)
read_file("${PROJECT_ROOT}/contrib/selinux/openi2pd.fc" selinux_fc)
read_file("${PROJECT_ROOT}/contrib/static/debian/control" static_debian_control)
read_file("${PROJECT_ROOT}/contrib/static/debian/source/format" static_source_format)
read_file("${PROJECT_ROOT}/contrib/openbsd/port/Makefile" openbsd_port_make)
read_file("${PROJECT_ROOT}/contrib/openbsd/port/PLIST" openbsd_plist)
read_file("${PROJECT_ROOT}/contrib/openbsd/port/pkg/DESCR" openbsd_descr)
read_file("${PROJECT_ROOT}/contrib/apparmor/usr.bin.i2pd" apparmor_profile)
read_file("${PROJECT_ROOT}/contrib/apparmor/usr.bin.i2pd-tui" apparmor_tui_profile)
read_file("${PROJECT_ROOT}/contrib/apparmor/docker-i2pd" apparmor_container_profile)
read_file("${PROJECT_ROOT}/contrib/docker/entrypoint.sh" docker_entrypoint)
read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.docs" static_debian_docs)
read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.manpages" static_debian_manpages)
read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.links" static_debian_links)
read_file("${PROJECT_ROOT}/libi2pd/version.h" version_header)
read_file("${PROJECT_ROOT}/docs/packaging/SELINUX.md" selinux_policy_doc)
read_file("${PROJECT_ROOT}/contrib/tunnels.conf" contrib_tunnels)
read_file("${PROJECT_ROOT}/contrib/tunnels.d/IRC-Ilita.conf" contrib_irc_ilita)
read_file("${PROJECT_ROOT}/contrib/tunnels.d/IRC-Irc2P.conf" contrib_irc_irc2p)
read_file("${PROJECT_ROOT}/android/app/src/main/assets/tunnels.conf" android_tunnels)
read_file("${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/IRC-Ilita.conf" android_irc_ilita)
read_file("${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/IRC-Irc2P.conf" android_irc_irc2p)
read_file("${PROJECT_ROOT}/debian/changelog" debian_changelog)
read_file("${PROJECT_ROOT}/debian/control" debian_control)
read_file("${PROJECT_ROOT}/debian/i2pd.install" debian_i2pd_install)
read_file("${PROJECT_ROOT}/debian/i2pd-tui.install" debian_tui_install)
read_file("${PROJECT_ROOT}/contrib/openi2pd.desktop" desktop_entry)
read_file("${PROJECT_ROOT}/contrib/openi2pd.metainfo.xml" appstream_metadata)
read_file("${PROJECT_ROOT}/contrib/artwork/README.md" artwork_readme)
read_file("${PROJECT_ROOT}/debian/i2pd.lintian-overrides" debian_i2pd_lintian)
read_file("${PROJECT_ROOT}/debian/i2pd-tui.lintian-overrides" debian_tui_lintian)
read_file("${PROJECT_ROOT}/.github/workflows/packaging.yml" packaging_workflow)
read_file("${PROJECT_ROOT}/.github/workflows/arch-artix.yml" arch_workflow)
read_file("${PROJECT_ROOT}/.github/workflows/rpm-distribution.yml" rpm_workflow)
read_file("${PROJECT_ROOT}/contrib/ci/arch-build-test.sh" arch_build_script)
read_file("${PROJECT_ROOT}/debian/rules" debian_rules)
read_file("${PROJECT_ROOT}/contrib/ci/debian-derivative-test.sh"
  debian_derivative_script)
read_file("${PROJECT_ROOT}/.agents/audits/feature-parity/README.md" parity_readme)
read_file("${PROJECT_ROOT}/debian/copyright" debian_copyright)
read_file("${PROJECT_ROOT}/debian/i2pd.preinst" debian_preinst)
read_file("${PROJECT_ROOT}/debian/postinst" debian_postinst)
read_file("${PROJECT_ROOT}/debian/postrm" debian_postrm)
read_file("${PROJECT_ROOT}/debian/i2pd.sysusers" debian_sysusers)
read_file("${PROJECT_ROOT}/debian/tests/control" debian_tests_control)
read_file("${PROJECT_ROOT}/debian/tests/smoke" debian_tests_smoke)
include("${PROJECT_ROOT}/tests/check-debian-openpgp.cmake")
read_file("${PROJECT_ROOT}/debian/watch" debian_watch)
read_file("${PROJECT_ROOT}/contrib/docker/Dockerfile" docker)

assert_contains("${root_make}" ".PHONY:" "POSIX make must declare phony targets")
assert_contains("${root_make}" "CMAKE_GENERATOR = Ninja" "POSIX make must default to Ninja")
assert_absent("${root_make}" "CMAKE_GENERATOR = Unix Makefiles"
  "POSIX make must not select Unix Makefiles")
assert_contains("${test_make}" ".PHONY:" "tests/Makefile shim must declare phony targets")
assert_contains("${test_make}" "\"\${MAKE}\" -C \"..\" "
  "tests/Makefile shim must forward to the root front-end")
assert_contains("${root_make}" "install: build" "install must build before staging")
assert_contains("${root_make}" "DESTDIR =" "install must expose DESTDIR")
assert_contains("${root_make}" "PREFIX =" "install must expose PREFIX")
assert_contains("${root_make}" "MAKE_DRIVER = sh build/make-driver.sh" "Make must name the source driver")
assert_contains("${root_make}" "\${MAKE_DRIVER} clean" "clean must delegate to its guarded driver")
assert_contains("${make_driver}" "refusing to remove unsafe BUILD_DIR" "clean must guard BUILD_DIR")
assert_contains("${make_driver}" "refusing to remove source root or its ancestor" "clean must reject physical source aliases")
assert_contains("${root_make}" "\${MAKE_DRIVER} install" "install must delegate prefix decisions")
assert_contains("${debian_rules}" "sh debian/build-driver.sh configure" "Debhelper must delegate configure logic")
assert_contains("${static_debian_rules}" "sh debian/install-payload.sh" "Static packages must delegate payload installation")
assert_contains("${static_install_driver}" "bin/i2pd-$architecture" "Static payload must retain its architecture identity")
foreach(phase IN ITEMS dirs data script)
  assert_contains("${openbsd_port_make}" "install-examples.sh\" ${phase}"
    "OpenBSD port must delegate each framework install phase")
endforeach()
assert_contains("${openbsd_port_make}" "\${.CURDIR}/install-examples.sh"
  "The port helper must travel with the external port, not an older distfile")
assert_absent("${openbsd_port_make}" "\${WRKDIST}/contrib/openbsd/port/install-examples.sh"
  "The existing release distfile must not need a newly added port helper")

assert_contains("${top_cmake}" "COMPONENT Development" "headers/export need a development component")
assert_contains("${top_cmake}" "configure_package_config_file"
  "the exported package config must use configure_package_config_file")
assert_contains("${package_config}" "@PACKAGE_INIT@"
  "the exported package config must initialize a relocatable prefix")
assert_contains("${package_config}" "check_required_components(i2pd)"
  "the exported package config must validate requested components")
assert_contains("${top_cmake}" "lib/systemd/system" "systemd units need a non-multiarch path")
assert_absent("${top_cmake}" "CMAKE_INSTALL_LIBDIR}/systemd/system"
  "systemd units must not use multiarch LIBDIR")

# A selected service manager must ship the configuration its units read
# and the router binary they start, and it is not offered on Windows or
# Android. CMake rejects the mismatches at configure time; pin those
# guards so a package cannot install a service that never starts.
assert_contains("${top_cmake}"
  "I2PD_INSTALL_CONFIG=ON; the packaged service reads /etc/i2pd/i2pd.conf."
  "service selection must require the installed configuration")
assert_contains("${top_cmake}" "requires WITH_BINARY=ON;"
  "service selection must require the router binary")
assert_contains("${top_cmake}" "Windows and Android are managed by their native"
  "service selection must be rejected on Windows and Android")

foreach(spec IN ITEMS "${rpm}" "${rpm_git}")
  assert_contains("${spec}" "BuildRequires: cmake >= 3.24" "RPM must require CMake 3.24")
  foreach(client IN ITEMS mail irc)
    assert_contains("${spec}" "%bcond_with ${client}" "RPM clients must be opt-in")
    if(client STREQUAL "mail")
      set(condition "%if %{with mail} && %{without openpgp}")
    else()
      set(condition "%if %{with ${client}}")
    endif()
    assert_contains("${spec}" "${condition}\n%package ${client}\n"
      "RPM client package must follow the selected build")
    assert_contains("${spec}"
      "${condition}\n%files ${client}\n%license LICENSE NOTICE\n%{_bindir}/i2pd-${client}\n%{_mandir}/man1/i2pd-${client}.1*\n%endif"
      "RPM client packages must own only their executable, manual and notices")
    string(TOUPPER "${client}" option)
    assert_contains("${spec}" "-DI2PD_BUILD_${option}=%{with ${client}}"
      "RPM must map each client independently")
  endforeach()
  foreach(token IN ITEMS "%bcond_with otr" "%if %{with otr} && %{without irc}"
      "%if %{with otr}\nBuildRequires: pkgconfig(libotr) >= 4.1.1\nBuildRequires: pkgconfig(libotr) < 5\nBuildRequires: pkgconfig(libgcrypt)\n%endif"
      "-DI2PD_WITH_OTR=%{with otr}" "-DI2PD_APPLICATIONS_REQUIRED=ON"
      "%if %{with irc} || %{with openpgp}"
      "-DCMAKE_EXPORT_COMPILE_COMMANDS=%{compile_commands}"
      [=[grep -Fq 'I2PD_HAVE_OTR=1' "%{_vpath_builddir}/compile_commands.json"]=]
      [=[test "$provider_status" -eq %{without otr}]=]
      "-DI2PD_BUILD_TUI=ON %{?client_flags}")
    assert_contains("${spec}" "${token}" "RPM provider and strict selection")
  endforeach()
  foreach(token IN ITEMS "%bcond_with openpgp"
      "%if %{with openpgp} && %{without mail}"
      "%{error:--with openpgp requires --with mail}"
      "%if %{with openpgp}\nBuildRequires: pkgconfig(gpgme) >= 2.3.1\nBuildRequires: pkgconfig(gpgme) < 3\nBuildRequires: gnupg2 >= 2.4.6\nBuildRequires: gnupg2 < 3\n%endif"
      "%if %{with mail} && %{with openpgp}\n%package mail-openpgp\n"
      "Requires: gnupg2 >= 2.4.6\nRequires: gnupg2 < 3"
      "Conflicts: %{name}-mail"
      "Conflicts: %{name}-mail-openpgp"
      "%if %{with mail} && %{with openpgp}\n%files mail-openpgp\n%license LICENSE NOTICE\n%{_bindir}/i2pd-mail\n%{_mandir}/man1/i2pd-mail.1*\n%endif"
      "-DI2PD_WITH_OPENPGP=%{with openpgp}"
      [=[grep -Fq 'I2PD_HAVE_OPENPGP=1' "%{_vpath_builddir}/compile_commands.json"]=]
      [=[grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' "%{_vpath_builddir}/compile_commands.json"]=]
      [=[test "$openpgp_status" -eq 0]=]
      [=[test "$import_status" -eq 0]=])
    assert_contains("${spec}" "${token}" "RPM OpenPGP provider contract")
  endforeach()
  assert_absent("${spec}" "-DI2PD_WITH_OPENPGP=ON"
    "RPM specs must switch OpenPGP through the build conditional only")
  assert_contains("${spec}" "BuildRequires: ninja-build" "RPM must require Ninja")
  assert_contains("${spec}" "BuildRequires: boost-json" "RPM must require Boost.JSON headers")
  assert_contains("${spec}" "BuildRequires: boost-url" "RPM must require Boost.URL headers")
  assert_absent("${spec}" "openssl-devel-engine" "RPM must not require the removed ENGINE package")
  assert_contains("${spec}" "_cmake_generator Ninja" "RPM must pin the Ninja generator")
endforeach()
foreach(spec IN ITEMS "${rpm}" "${rpm_git}")
  assert_contains("${spec}" "tools/LICENSE" "RPM specs must package the tools licence source")
  assert_contains("${spec}" "%{_licensedir}/%{name}-tools/LICENSE"
    "RPM tools subpackage must own its installed licence")
  assert_contains("${spec}" "%license" "RPM tools licence must use %license")
  assert_contains("${spec}" "Requires(postun): policycoreutils-python-utils"
    "RPM SELinux postun must require semanage tooling")
  assert_contains("${spec}" "Requires(postun): libselinux-utils"
    "RPM SELinux postun must require libselinux tooling")
  assert_contains("${spec}" "%selinux_modules_install"
    "RPM SELinux scriptlet must install the policy module")
  assert_contains("${spec}" "|| exit \$?"
    "RPM SELinux scriptlet must preserve module-install failure status")
  assert_contains("${spec}" "bzip2 -9 -c contrib/selinux/%{modulename}.pp"
    "RPM SELinux build must compress policy without modifying sources")
  assert_absent("${spec}" "bzip2 -9 contrib/selinux/"
    "RPM SELinux build must not destructively bzip2 source tree")
  assert_contains("${spec}" "contrib/selinux/%{modulename}.if"
    "RPM SELinux build must install policy interface")
  assert_absent("${spec}" "CC-BY-SA-4.0" "RPM metadata must not retain the replaced CC license")
  assert_contains("${spec}" "%{_datadir}/applications/openi2pd.desktop"
    "RPM %files must own the desktop entry")
  assert_contains("${spec}" "%{_datadir}/metainfo/openi2pd.metainfo.xml"
    "RPM %files must own the AppStream metadata")
  assert_contains("${spec}" "appstreamcli validate --no-net"
    "RPM %check must validate AppStream metadata when available")
  assert_contains("${spec}" "%{_datadir}/icons/hicolor/scalable/apps/openi2pd.svg"
    "RPM %files must own the scalable icon")
  assert_absent("${spec}" "%doc LICENSE NOTICE README.md tools/LICENSE"
    "RPM %doc must not collide on the tools LICENSE")
  assert_absent("${spec}" "%{_sharedstatedir}/i2pd"
    "RPM specs must not package /var state directories")
  assert_absent("${spec}" "%{_localstatedir}/log/i2pd"
    "RPM specs must not package /var log directories")
endforeach()
assert_contains("${rpm_git}" "%{_datadir}/i2pd/certificates"
  "i2pd-git must package read-only certificates under /usr/share/i2pd")
assert_absent("${rpm_git}" "%{_datadir}/%{name}/certificates"
  "i2pd-git must not create a dangling certificate link")
assert_contains("${rpm}" "contrib/selinux/openi2pd.te"
  "stable RPM %prep must require SELinux policy in the source archive")
assert_contains("${rpm}" "docs/packaging/SELINUX.md"
  "stable RPM %prep must require SELinux documentation in the source archive")
foreach(spec IN ITEMS "${rpm}" "${rpm_git}")
  assert_contains("${spec}" "contrib/selinux/openi2pd.te"
    "RPM %prep must verify the source archive contains SELinux policy")
endforeach()

assert_contains("${static_package}" "debian/i2pd.tmpfiles" "static package must copy tmpfiles")
assert_contains("${static_package}" "debian/i2pd.preinst" "static package must copy the certificate migration")
assert_contains("${static_package}" "SOURCE_DATE_EPOCH" "static package must honor SOURCE_DATE_EPOCH")
assert_contains("${static_bundled_notices}" "OpenSSL - Apache-2.0"
  "static bundled notices must list OpenSSL")
assert_contains("${static_bundled_notices}" "Boost (program_options, json, url, container) - BSL-1.0"
  "static bundled notices must list Boost")
foreach(component IN ITEMS
    "OpenSSL - Apache-2.0"
    "Boost (program_options, json, url, container) - BSL-1.0"
    "zlib - Zlib"
    "miniupnpc - BSD-3-Clause"
    "musl - MIT"
    "libstdc++ and libgcc - GPL-3.0-or-later with GCC Runtime Library Exception")
  assert_contains("${static_bundled_notices}" "${component}"
    "static bundled notices must list every statically linked component")
  assert_contains("${static_debian_copyright_bundled}" "${component}"
    "static Debian bundled copyright must list every bundled component")
endforeach()
assert_contains("${static_musl_build}" "-DWITH_HARDENING=ON"
  "static musl build must enable project hardening")
assert_contains("${static_package}"
  [=[cat "$SRC/debian/copyright" "$PKG/debian/copyright-bundled" >"$PKG/debian/copyright"]=]
  "static package must append the bundled DEP-5 stanza")
assert_contains("${static_package}" [=[rm "$PKG/debian/copyright-bundled"]=]
  "static package must not keep the standalone bundled copyright snippet")
assert_contains("${static_debian_copyright_bundled}" "Files: usr/bin/i2pd"
  "static Debian bundled copyright must describe the static binary")
assert_contains("${static_debian_copyright_bundled}"
  "Copyright: 2013-2026 The PurpleI2P Project"
  "static Debian bundled copyright must include the project copyright")
assert_contains("${static_debian_copyright_bundled}" "2026 David Uhden Collado"
  "static Debian bundled copyright must include the fork copyright")
assert_contains("${static_debian_copyright_bundled}"
  "License: BSD-3-Clause and bundled-third-party"
  "static Debian bundled copyright must declare the combined license")
assert_contains("${static_debian_copyright_bundled}"
  "\nLicense: bundled-third-party\n"
  "static Debian bundled copyright must define its stand-alone license stanza")
string(CONCAT generated_static_copyright
  "${debian_copyright}" "${static_debian_copyright_bundled}")
assert_contains("${generated_static_copyright}"
  "\n\nFiles: usr/bin/i2pd\nCopyright:"
  "the generated static copyright must keep a complete DEP-5 Files stanza")
assert_contains("${generated_static_copyright}"
  "License: BSD-3-Clause and bundled-third-party"
  "the generated static copyright must retain the bundled license field")
assert_contains("${static_rpm_spec}" "%{_licensedir}/i2pd/BUNDLED-NOTICES"
  "static RPM must ship the bundled notices")
assert_contains("${static_rpm_spec}" "%systemd_post i2pd.service"
  "static RPM must use the systemd post macro")
assert_contains("${static_rpm_spec}" "%systemd_preun i2pd.service"
  "static RPM must use the systemd preun macro")
assert_contains("${static_rpm_spec}" "%systemd_postun_with_restart i2pd.service"
  "static RPM must use the systemd restart macro")
assert_absent("${static_rpm_spec}" "systemctl " "static RPM must not call systemctl directly")
assert_contains("${static_rpm_spec}" "%{_sysusersdir}/i2pd.conf"
  "static RPM must ship sysusers policy")
assert_contains("${static_rpm_spec}" "%{_tmpfilesdir}/i2pd.conf"
  "static RPM must ship tmpfiles policy")
assert_absent("${static_rpm_spec}" "%dir %attr(0700,i2pd,i2pd)"
  "static RPM must not own /var directories")
assert_absent("${static_rpm_spec}" "useradd " "static RPM must not run useradd")
assert_absent("${static_rpm_spec}" "groupadd " "static RPM must not run groupadd")
assert_contains("${static_rpm_spec}" "%license %{_licensedir}/i2pd/BUNDLED-NOTICES"
  "static RPM must mark BUNDLED-NOTICES as a license")
assert_contains("${static_rpm_spec}" "Recommends: ca-certificates"
  "static RPM must recommend CA certificates")
assert_absent("${static_package}" "contrib/debian/i2pd.tmpfile" "static package must not use removed path")
assert_contains("${static_package}" "i2pd (%s)" "static package must use a native version")
assert_absent("${static_package}" "i2pd (%s-1)" "static native package must not add a Debian revision")
assert_contains("${static_source_format}" "3.0 (native)" "static source format must be native")
assert_contains("${static_debian_control}" "Rules-Requires-Root: no"
  "static package must not require root for binary targets")
assert_absent("${static_debian_control}" "Rules-Requires-Root: binary-targets"
  "static package still uses the obsolete binary-targets value")
assert_contains("${static_debian_control}" "Pre-Depends: \${misc:Pre-Depends}, init-system-helpers (>= 1.54~)"
  "static package must require init-system-helpers for generated maintainer scripts")
assert_contains("${static_debian_control}" "Recommends: ca-certificates, logrotate"
  "static package must recommend CA certificates and logrotate for its installed fragment")

assert_contains("${debian_control}" "Pre-Depends: \${misc:Pre-Depends}, init-system-helpers (>= 1.54~)"
  "main package must keep generated pre-dependencies and require invoke-rc.d flag support")
assert_absent("${debian_control}" "Pre-Depends: \${misc:Pre-Depends}, adduser"
  "main package must not put adduser in Pre-Depends")
assert_contains("${debian_control}" "\${perl:Depends}" "main package must use dh_perl substitution")
assert_contains("${debian_control}" "libboost-program-options-dev (>= 1.81)"
  "Debian package build requires the Boost 1.81 source floor")
assert_absent("${debian_control}" "Testsuite: autopkgtest"
  "obsolete Testsuite field must be declared through debian/tests/control")
assert_contains("${debian_tests_control}" "Tests: smoke"
  "DEP-8 control must declare the smoke test")
assert_contains("${debian_tests_control}" "Depends: i2pd, i2pd-tui"
  "DEP-8 must select the default packages explicitly")
assert_absent("${debian_tests_control}" "Depends: @"
  "DEP-8 cannot require both conflicting IRC variants")
foreach(package IN ITEMS i2pd-mail i2pd-irc i2pd-irc-otr)
  string(REGEX REPLACE "-otr$" "" binary "${package}")
  read_file("${PROJECT_ROOT}/debian/${package}.install" client_manifest)
  assert_contains("${client_manifest}" "usr/bin/${binary}\nusr/share/man/man1/${binary}.1"
    "Debian ${package} must include the executable and manual")
  assert_contains("${client_manifest}" "NOTICE usr/share/doc/${package}"
    "Debian ${package} must carry the notice")
  assert_absent("${debian_i2pd_install}" "usr/bin/${binary}" "Debian daemon split")
  assert_absent("${debian_tui_install}" "usr/bin/${binary}" "Debian TUI split")
endforeach()
assert_contains("${debian_tests_control}" "Restrictions: allow-stderr"
  "DEP-8 control must retain allow-stderr")
assert_contains("${debian_changelog}"
  "-- David Uhden Collado <david@uhden.dev>  Thu, 24 Dec 2026"
  "top Debian changelog entry must match the Maintainer identity")
assert_contains("${debian_i2pd_install}" "LICENSE.i2pd-tools"
  "daemon package must claim the tools licence notice")
assert_absent("${debian_i2pd_install}" "CC-BY-SA-4.0"
  "daemon package must not install a standalone CC notice")
assert_absent("${debian_i2pd_install}" "openi2pd.desktop"
  "daemon package must not own the TUI desktop entry")
assert_absent("${debian_i2pd_install}" "openi2pd.metainfo.xml"
  "daemon package must not own the TUI AppStream metadata")
assert_contains("${debian_tui_install}" "openi2pd.desktop"
  "TUI package must own the desktop entry")
assert_contains("${debian_tui_install}" "usr/share/metainfo/openi2pd.metainfo.xml"
  "TUI package must own the AppStream metadata")
assert_contains("${debian_tests_smoke}"
  "require_file /usr/share/metainfo/openi2pd.metainfo.xml"
  "Debian smoke test must check the installed AppStream metadata")
assert_contains("${debian_tests_smoke}" "appstreamcli validate --no-net"
  "Debian smoke test must validate AppStream metadata when available")
assert_contains("${debian_watch}" "archive/(?:refs/tags/)?v("
  "uscan must accept GitHub archive URLs")

# AppStream metadata and desktop/assets consistency. The reverse-DNS
# component ID uses the project application ID, the launchable selects
# contrib/openi2pd.desktop and the stock icon name matches, while the
# metadata must not invent screenshots or non-project links.
foreach(required IN ITEMS
    "<component type=\"desktop-application\">"
    "<id>dev.uhden.i2pd</id>"
    "<metadata_license>FSFAP</metadata_license>"
    "<project_license>BSD-3-Clause</project_license>"
    "<name>OpenI2Pd TUI</name>"
    "<summary>Monitor and control the running OpenI2Pd router in a terminal</summary>"
    "<launchable type=\"desktop-id\">openi2pd.desktop</launchable>"
    "<icon type=\"stock\">openi2pd</icon>"
    "<binary>i2pd-tui</binary>"
    "<url type=\"homepage\">https://github.com/daviduhden/openi2pd</url>"
    "See the LICENSE file at the top of the project tree")
  assert_contains("${appstream_metadata}" "${required}"
    "AppStream metadata must describe the TUI component factually")
endforeach()
assert_absent("${appstream_metadata}" "<screenshots"
  "AppStream metadata must not invent screenshots")
assert_absent("${appstream_metadata}" "<image"
  "AppStream metadata must not embed images")
assert_contains("${desktop_entry}" "Name=OpenI2Pd TUI"
  "desktop entry must use the OpenI2Pd display name")
assert_contains("${desktop_entry}"
  "Comment=Monitor and control the running OpenI2Pd router in a terminal"
  "desktop entry must use the OpenI2Pd visible description")
assert_contains("${desktop_entry}" "Exec=i2pd-tui"
  "desktop entry must launch i2pd-tui")
assert_contains("${desktop_entry}" "Icon=openi2pd"
  "desktop entry must use the openi2pd icon")
assert_contains("${top_cmake}" "contrib/openi2pd.metainfo.xml"
  "CMake must install the TUI AppStream metadata")
assert_contains("${top_cmake}" "DESTINATION \${CMAKE_INSTALL_DATADIR}/metainfo"
  "AppStream metadata must install under DATADIR/metainfo")
assert_contains("${artwork_readme}" "icons/hicolor/scalable/apps/openi2pd.svg"
  "artwork README must document the canonical installed SVG name")
assert_contains("${artwork_readme}" "raster fallback"
  "artwork README must identify the 256 PNG raster fallback")
assert_contains("${artwork_readme}" "not installed by CMake"
  "artwork README must mark the legacy SVG filename as uninstalled")
assert_absent("${artwork_readme}" "/tmp/openi2pd-*.png"
  "artwork regeneration must not use a broad temporary glob")

assert_contains("${openbsd_port_make}" "-DI2PD_SERVICE_MANAGER=none"
  "OpenBSD port must not install a second service through CMake")
assert_contains("${openbsd_port_make}" "-DI2PD_OPENSSL_EXPECT=LibreSSL"
  "OpenBSD port must pin the LibreSSL backend")
assert_contains("${openbsd_port_make}" "SEPARATE_BUILD = Yes"
  "OpenBSD port must use a separate build tree")
assert_contains("${openbsd_port_make}" "WRKBUILD = \${WRKDIST}/obj"
  "OpenBSD port must keep CMake artefacts outside build/")
assert_contains("${openbsd_install_driver}" "share/examples/var/i2pd/subscriptions.txt"
  "OpenBSD port must ship the subscriptions sample")
assert_contains("${openbsd_port_make}" "-DI2PD_INSTALL_CONFIG=OFF"
  "OpenBSD port should ship only its own configuration samples")
assert_contains("${openbsd_port_make}" "boost_container-mt"
  "OpenBSD port must list the Boost.Container library used by static Boost.JSON")
assert_absent("${openbsd_port_make}" "boost_atomic-mt"
  "OpenBSD port still requires the removed Boost.Atomic library")
assert_absent("${openbsd_port_make}" "boost_filesystem-mt"
  "OpenBSD port still requires the removed Boost.Filesystem library")
assert_contains("${openbsd_port_make}" "boost_json-mt"
  "OpenBSD port must list the compiled Boost.JSON library used by torrents")
assert_contains("${openbsd_port_make}" "boost_url-mt"
  "OpenBSD port must list the compiled Boost.URL library used by torrents")
assert_contains("${openbsd_port_make}" "ncursesw ssl util z"
  "OpenBSD port must list libutil used by the imsg worker transport")
assert_contains("${openbsd_port_make}" "CONFIGURE_STYLE ="
  "OpenBSD port must use the CMake module")
assert_contains("${openbsd_port_make}" "NO_TEST ="
  "OpenBSD port must state that CTest is not a package-build test")
assert_contains("${openbsd_port_make}" "-DWITH_HARDENING=ON"
  "OpenBSD package must enable hardening")
assert_contains("${openbsd_plist}" "@newgroup _i2pd:838"
  "OpenBSD PLIST must reserve the service group")
assert_contains("${openbsd_plist}" "@newuser _i2pd:838:838:i2pd:0:0:i2pd account:/var/i2pd:/sbin/nologin"
  "OpenBSD PLIST must reserve the service account with its login class")
assert_contains("${openbsd_plist}" "@rcscript"
  "OpenBSD PLIST must register the rc.d script")
assert_contains("${openbsd_plist}" "RCDIR"
  "OpenBSD PLIST must use the rc.d directory variable")
assert_contains("${openbsd_plist}" "@sample"
  "OpenBSD PLIST must preserve configuration as samples")
assert_contains("${openbsd_plist}" "SYSCONFDIR}/i2pd/i2pd.conf"
  "OpenBSD PLIST must sample the router configuration")
assert_contains("${openbsd_plist}" "share/i2pd/certificates"
  "OpenBSD PLIST must ship the certificate tree")
assert_contains("${openbsd_plist}" "share/applications/openi2pd.desktop"
  "OpenBSD PLIST must ship the TUI desktop launcher")
assert_contains("${openbsd_plist}" "share/metainfo/openi2pd.metainfo.xml"
  "OpenBSD PLIST must ship the TUI AppStream metadata")
assert_contains("${openbsd_plist}" "share/icons/hicolor/scalable/apps/openi2pd.svg"
  "OpenBSD PLIST must ship the scalable TUI icon")
assert_contains("${openbsd_plist}" "share/icons/hicolor/256x256/apps/openi2pd.png"
  "OpenBSD PLIST must ship the raster TUI icon")
assert_contains("${openbsd_descr}" "C++ implementation" "OpenBSD pkg/DESCR must describe the package")

# Debian manifests must describe what the CMake components actually
# install. dh_install prefers the current directory before debian/tmp,
# so a source-tree "docs" or "assets/branding" entry silently bypasses
# the CMake filters.
foreach(required IN ITEMS
    "usr/share/doc/i2pd/changelog"
    "usr/share/doc/i2pd/LICENSE"
    "usr/share/doc/i2pd/README.md"
    "usr/share/doc/i2pd/NOTICE"
    "usr/share/doc/i2pd/LICENSE.i2pd-tools"
    "usr/share/doc/i2pd/docs"
    "usr/share/doc/i2pd/assets"
    "usr/share/man/man1/i2pd.1"
    "usr/share/man/man1/i2pdctl.1")
  assert_contains("${debian_i2pd_install}" "${required}"
    "daemon install manifest must claim the CMake payload")
endforeach()
assert_absent("${debian_i2pd_install}" "docs usr/share/doc/i2pd"
  "daemon manifest must not copy the unfiltered source docs tree")
foreach(tool IN ITEMS autoconf_i2pd b33address b33offlinekeys famtool
    i2pbase64 keygen keyinfo offlinekeys regaddr regaddr_3ld regaddralias
    routerinfo vain verifyhost x25519)
  assert_contains("${debian_i2pd_install}" "usr/share/man/man1/${tool}.1"
    "native tool man page must be owned by the daemon package")
  file(READ "${PROJECT_ROOT}/man/${tool}.1" tool_man)
  assert_contains("${tool_man}" ".so man1/openi2pd-tools.1"
    "native tool man alias must resolve the shared reference")
endforeach()
assert_contains("${debian_i2pd_install}" "usr/share/man/man1/openi2pd-tools.1"
  "shared native tool reference must be packaged with its aliases")
assert_absent("${debian_i2pd_install}" "assets/branding usr/share/doc/i2pd"
  "daemon manifest must not copy the unfiltered source branding tree")
assert_contains("${debian_tui_install}" "usr/share/man/man1/i2pd-tui.1"
  "TUI package must own its man page")
assert_absent("${debian_i2pd_install}" "i2pd-tui.1"
  "daemon manifest must not claim the TUI man page")

# Man pages belong to the binary component that ships the program, not to
# the optional documentation tree, so a package built with
# -DI2PD_INSTALL_DOCS=OFF still installs them.
foreach(man_page IN ITEMS
    "man/i2pd[.]1|Runtime"
    "man/i2pd-tui[.]1|Tui"
    "man/i2pd-mail[.]1|Mail"
    "man/i2pd-irc[.]1|Irc"
    "man/openi2pd-tools[.]1|Tools"
    "man/i2pdctl[.]1|Tools")
  string(REPLACE "|" ";" man_parts "${man_page}")
  list(GET man_parts 0 man_path)
  list(GET man_parts 1 man_component)
  string(REGEX MATCH "${man_path}\"[^)]*COMPONENT ${man_component}[)]"
    man_rule "${top_cmake}")
  if(man_rule STREQUAL "")
    message(FATAL_ERROR
      "CMake must install ${man_path} with COMPONENT ${man_component}: "
      "man pages are not part of the optional documentation tree")
  endif()
endforeach()
assert_contains("${debian_i2pd_lintian}" "i2pd: possible-gpl-code-linked-with-openssl"
  "daemon Lintian override must be package-scoped")
assert_absent("${debian_i2pd_lintian}" "i2pd-tui:"
  "daemon Lintian overrides must not contain the TUI package")
assert_contains("${debian_tui_lintian}" "i2pd-tui: possible-gpl-code-linked-with-openssl"
  "TUI Lintian override must be in the TUI package file")
assert_contains("${packaging_workflow}" "grep -Eq 'statically linked|static-pie linked' static-file.txt"
  "static-musl verification must accept static and static PIE file descriptions")
foreach(required IN ITEMS
    "dpkg-buildpackage -us -uc -b 2>&1 | tee ../debian-build.log"
    "Unknown DWARF DW_FORM_0x1f2[01]"
    "for binary in i2pd i2pd-tui; do"
    "../i2pd*-dbgsym_*.ddeb ../i2pd*-dbgsym_*.deb"
    "test -s debug-symbol-output/SHA256SUMS"
    "name: debian-debug-symbols"
    "path: debug-symbol-output")
  assert_contains("${packaging_workflow}" "${required}"
    "Debian debug packaging must retain the build transcript and split debug archives")
endforeach()
assert_contains("${debian_rules}" "dh_dwz --no-dwz-multifile"
  "Debian per-image DWZ optimization must avoid alternate forms before dh_strip")
foreach(required IN ITEMS
    "Checking that remove preserves administrator data"
    "FAIL: remove deleted /etc/i2pd/i2pd.conf"
    "install -d -o i2pd -g i2pd -m 0700 /var/lib/i2pd/netDb"
    "install -o i2pd -g i2pd -m 0600 /dev/null /var/lib/i2pd/netDb/.ci-remove-preservation"
    "if ! sudo test -f /var/lib/i2pd/netDb/.ci-remove-preservation; then"
    "FAIL: remove deleted persistent netDb state under /var/lib/i2pd"
    "Purging packages and checking owned state cleanup"
    "FAIL: purge retained /etc/i2pd/i2pd.conf"
    "if sudo test -d /var/lib/i2pd; then"
    "FAIL: purge retained /var/lib/i2pd"
    "Checking the dpkg database after purge")
  assert_contains("${packaging_workflow}" "${required}"
    "Debian remove/purge lifecycle diagnostics must identify each failed check")
endforeach()
foreach(absent IN ITEMS
    "${PROJECT_ROOT}/debian/i2pd.1"
    "${PROJECT_ROOT}/debian/i2pd-tui.manpages")
  if(EXISTS "${absent}")
    message(FATAL_ERROR "duplicate source-tree manpage payload still exists: ${absent}")
  endif()
endforeach()

foreach(required IN ITEMS
    "-DI2PD_INSTALL_DOCS=ON"
    "-DI2PD_INSTALL_CONFIG=ON"
    "-DI2PD_APPLICATIONS_REQUIRED=ON"
    "-DI2PD_BUILD_MAIL=$build_mail"
    "-DI2PD_BUILD_IRC=$build_irc"
    "-DI2PD_WITH_OTR=$with_otr"
    "pkg.i2pd.otr requires pkg.i2pd.irc"
    "-DI2PD_OPENSSL_EXPECT=OpenSSL"
    "-DI2PD_SERVICE_MANAGER=none")
  assert_contains("${debian_driver}" "${required}" "Debian build driver")
endforeach()
foreach(required IN ITEMS "dh_apparmor --profile-name=usr.bin.i2pd -pi2pd"
    "dh_apparmor --profile-name=usr.bin.i2pd-tui -pi2pd-tui"
    "dh_missing --fail-missing")
  assert_contains("${debian_rules}" "${required}" "Debhelper authority")
endforeach()
foreach(required IN ITEMS "dpkg-buildflags --get CFLAGS" "dpkg-buildflags --get CPPFLAGS"
    "dpkg-buildflags --get CXXFLAGS" "dpkg-buildflags --get LDFLAGS"
    "DEB_BUILD_OPTIONS" "parallel=*)" "multiple parallel counts")
  assert_contains("${debian_driver}" "${required}" "Debian flag/parallel policy")
endforeach()
foreach(required IN ITEMS
    "dh-apparmor"
    "dh-sequence-installsysusers"
    "Breaks: i2pd (<< 2.61.0-3)"
    "Replaces: i2pd (<< 2.61.0-3)")
  assert_contains("${debian_control}" "${required}" "debian/control")
endforeach()
assert_contains("${debian_preinst}" ".dpkg-old"
  "preinst must preserve an existing certificate directory")
assert_contains("${debian_sysusers}" "u i2pd"
  "Debian sysusers policy must create the service account")

# Maintainer-script contracts. The scripts must create only missing
# paths with the packaged policy, never reset an administrator's
# ownership or mode, and never delete state outside purge.
foreach(required IN ITEMS
    "configure | reconfigure)"
    "abort-upgrade | abort-remove | abort-deconfigure | triggered)"
    "-mindepth 1 -maxdepth 1"
    "! -name certificates"
    "! -name 'certificates.dpkg-old*'"
    "dpkg-statoverride --list"
    "has_statoverride"
    "-m 0700")
  assert_contains("${debian_postinst}" "${required}"
    "postinst must create or repair the packaged paths idempotently")
endforeach()
foreach(forbidden IN ITEMS
    "chmod -R"
    "rm -rf"
    "systemctl start"
    "invoke-rc.d")
  assert_absent("${debian_postinst}" "${forbidden}"
    "postinst must not reset directories, delete state or start the service")
endforeach()
assert_contains("${debian_postrm}" "case \"$1\" in\npurge)"
  "postrm must remove state only in the purge branch")
assert_contains("${debian_postrm}" "rm -rf /var/lib/i2pd"
  "postrm must remove the private state directory on purge")
assert_contains("${debian_postrm}" "rm -f /etc/default/i2pd"
  "postrm must remove the SysV defaults file on purge")
assert_contains("${debian_postrm}" "rmdir /etc/i2pd"
  "postrm must remove only empty /etc/i2pd directories on purge")
assert_absent("${debian_postrm}" "rm -rf /etc/i2pd"
  "postrm must preserve administrator files under /etc/i2pd on purge")
assert_absent("${debian_postrm}" "chmod"
  "postrm must not modify permissions of surviving paths")
string(REGEX MATCHALL "rm -rf /var/lib/i2pd" postrm_state_removals "${debian_postrm}")
list(LENGTH postrm_state_removals postrm_state_removal_count)
if(NOT postrm_state_removal_count EQUAL 1)
  message(FATAL_ERROR
    "postrm must remove /var/lib/i2pd exactly once, in the purge branch; "
    "found ${postrm_state_removal_count} occurrences")
endif()
assert_contains("${debian_preinst}" "install | upgrade)"
  "preinst must act on install and upgrade only")
assert_absent("${debian_preinst}" "purge)"
  "preinst must never run the certificate migration during purge")
assert_absent("${debian_preinst}" "chmod"
  "preinst must rename the legacy certificate directory, never chmod it")
assert_contains("${debian_preinst}" "certificates.dpkg-old"
  "preinst must preserve existing certificate backup directories")
assert_contains("${debian_preinst}" ".dpkg-old.\$stamp"
  "preinst must choose a unique certificate backup name on collision")
foreach(token IN ITEMS [=[[ -L /var/lib/i2pd ]]=]
    [=[mv -nT -- "$CERTDIR" "$LEGACY"]=]
    [=[[ ! -d "$LEGACY" ] || [ -L "$LEGACY" ]]=]
    "refusing to replace a non-directory")
  assert_contains("${debian_preinst}" "${token}"
    "preserve administrator certificate paths before unpack")
endforeach()
foreach(required IN ITEMS
    "install -D -m 0644 debian/i2pd.sysusers"
    "debian/i2pd/usr/lib/sysusers.d/i2pd.conf"
    "install -D -m 0644 debian/i2pd.tmpfiles"
    "debian/i2pd/usr/lib/tmpfiles.d/i2pd.conf"
    "dh_installsystemd"
    "dh_installinit")
  assert_contains("${debian_rules}" "${required}"
    "debian/rules must keep the service, tmpfiles and sysusers integration")
endforeach()
assert_absent("${debian_rules}" "\tdh_installsysusers\n"
  "debian/rules must install sysusers directly instead of invoking dh_installsysusers")
assert_absent("${debian_rules}" "\tdh_installtmpfiles\n"
  "debian/rules must install tmpfiles directly instead of invoking dh_installtmpfiles")
assert_absent("${debian_rules}" "dh_installsystemd --no-start"
  "debian/rules must let dh_installsystemd generate standard service snippets")
assert_contains("${debian_driver}" "noopt"
  "Debian build driver must honor DEB_BUILD_OPTIONS=noopt")
assert_contains("${debian_driver}" "nodoc"
  "Debian build driver must document DEB_BUILD_OPTIONS=nodoc")
assert_contains("${debian_copyright}" "Files-Excluded: debian"
  "Debian copyright must exclude debian/ from the upstream orig tarball")
assert_contains("${debian_watch}" "Files-Excluded"
  "Debian watch notes must document the Files-Excluded repack")
assert_contains("${packaging_workflow}" [=[cmake -DPROJECT_ROOT="$PWD" -P tests/check-unix-services.cmake]=]
  "Packaging must inspect the experimental Unix service templates without installing them")
assert_contains("${packaging_workflow}" "check-packaging-inventory.pl"
  "packaging workflow must run the packaging inventory checker")
assert_contains("${packaging_workflow}" "update-packaging-metadata.pl --check"
  "packaging workflow must run the metadata checker")
assert_contains("${packaging_workflow}"
  "grep -vxE '/etc|/etc/apparmor\\.d|/etc/apparmor\\.d/usr\\.bin\\.i2pd-tui'"
  "packaging workflow must allow only the exact TUI AppArmor path in /etc")
assert_contains("${debian_tests_smoke}" "grep -vxE '/etc|/etc/apparmor\\.d|/etc/apparmor\\.d/usr\\.bin\\.i2pd-tui'"
  "Debian smoke test must ignore /etc directories and allow only the TUI profile")
assert_contains("${debian_rules}" "dh_builddeb -- -Zxz"
  "debian/rules must build xz .deb members for older lintian versions")
assert_contains("${debian_derivative_script}"
  "rm -f /etc/dpkg/dpkg.cfg.d/excludes"
  "derivative container validation must disable Ubuntu dpkg doc/man exclusions")
foreach(spec_text IN ITEMS "${rpm}" "${rpm_git}")
  assert_contains("${spec_text}" ".include = /etc/ssl/openssl.cnf"
    "Fedora %check OpenSSL config must include the system configuration")
  assert_contains("${spec_text}" "rh-allow-sha1-signatures = yes"
    "Fedora %check must allow legacy SHA1 DSA interoperability fixtures")
  assert_contains("${spec_text}" "export OPENSSL_CONF="
    "Fedora %check must scope the OpenSSL override to CTest")
endforeach()
assert_contains("${arch_build_script}" "package_owns_path"
  "Arch/Artix validation must check NoExtract paths through package ownership")
assert_contains("${arch_build_script}" "NoExtract"
  "Arch/Artix validation must document the container NoExtract constraint")
assert_contains("${arch_build_script}" "check_namcap_output"
  "Arch/Artix validation must classify namcap diagnostics")
assert_contains("${arch_build_script}" "NAMCAP_MAX_WARNINGS"
  "Arch/Artix validation must document the namcap warning budget")
assert_contains("${arch_build_script}" "namcap reported %d error(s)"
  "Arch/Artix validation must fail on namcap error diagnostics")
assert_contains("${arch_build_script}" "PATH=/usr/bin:/bin /usr/bin/namcap"
  "Arch/Artix validation must run namcap with canonical interpreter lookup")
assert_contains("${arch_build_script}" "is_known_namcap_false_positive"
  "Arch/Artix validation must classify Artix hook dependency false positives")
assert_contains("${arch_build_script}" "openi2pd-runit)"
  "Arch/Artix validation must keep init split package false positives scoped")
assert_contains("${arch_build_script}" "openi2pd-dinit)"
  "Arch/Artix validation must scope dinit split package false positives")
assert_contains("${arch_build_script}" "known_false_positives=%d"
  "Arch/Artix validation must report classified namcap false positives")
assert_contains("${arch_build_script}" "package_name_sets_match"
  "Arch/Artix validation must compare the built package set with the split")
assert_contains("${arch_build_script}" "payload_dir_contains_build_path"
  "Arch/Artix validation must scan package payload for build paths")
assert_contains("${arch_build_script}" "--self-test"
  "Arch/Artix validation must provide a negative self-test mode")
assert_contains("${arch_build_script}" "bsdtar -xf"
  "Arch/Artix validation must extract package payload for path checks")
assert_contains("${debian_derivative_script}" "assert_policy_rc_d"
  "derivative validation must assert policy-rc.d before package operations")
foreach(token IN ITEMS [=[export DEB_BUILD_PROFILES="${profiles[*]}"]=]
    [=[profile_args=(-P"${profiles[*]}")]=]
    [=[apt-get -y --no-install-recommends "${profile_args[@]}" build-dep ./]=]
    [=[dpkg-checkbuilddeps "${profile_args[@]}"]=]
    [=[dpkg-buildpackage -us -uc -sa "${profile_args[@]}"]=]
    [=[printf 'build_profiles=%s\n' "$DEB_BUILD_PROFILES"]=])
  assert_contains("${debian_derivative_script}" "${token}"
    "use the requested profiles for APT, dpkg, debhelper and build evidence")
endforeach()
assert_absent("${debian_derivative_script}" "mk-build-deps"
  "the build must not pull in the devscripts TLS dependency chain")
assert_absent("${debian_derivative_script}" "fakeroot lintian"
  "Lintian package resolution belongs after the build")
foreach(tree IN ITEMS src src-base)
  assert_contains("${debian_derivative_script}"
    "collect_artifacts \"$work_dir/${tree}\" \"$output_dir/base\"\n  install_lintian\n  run_lintian \"$work_dir/${tree}\""
    "preserve package evidence before the required Lintian check")
endforeach()
foreach(token IN ITEMS "fail \"required Lintian unavailable after build"
    "lintian-dependencies.txt" "libnet-ssleay-perl" "perl-openssl-defaults"
    "lintian --profile debian --fail-on error")
  assert_contains("${debian_derivative_script}" "${token}"
    "Lintian remains mandatory with separate resolver diagnostics")
endforeach()
foreach(token IN ITEMS "dh_listpackages differs from the requested client profiles"
    "binary package set differs from dh_listpackages"
    "lifecycle_packages+=(i2pd-mail)" "lifecycle_packages+=(i2pd-irc)"
    "lifecycle_packages+=(i2pd-irc-otr)" "pkg.i2pd.otr requires pkg.i2pd.irc"
    [=[select_packages "$work_dir/src-upgrade"]=]
    [=[ln -T -- "$fixture" /var/log/i2pd/i2pd.log]=]
    "package operation replaced or changed the administrator log"
    [=[apt-get remove -y "${lifecycle_packages[@]}"]=]
    [=[config-files) remaining+=("$package")]=]
    [=[apt-get purge -y "${remaining[@]}"]=])
  assert_contains("${debian_derivative_script}" "${token}"
    "check the selected package set throughout the installed lifecycle")
endforeach()
assert_absent("${debian_derivative_script}" [=[apt-get purge -y "${lifecycle_packages[@]}"]=]
  "APT cannot purge unknown local packages already removed by dpkg")
foreach(token IN ITEMS [=[timeout 30 "/usr/bin/$command_name" --help </dev/null]=]
    [=[if [ "$package" = i2pd-irc-otr ]; then]=]
    "expected an execline script"
    "for library in libotr libgcrypt" "does not own its executable" "does not own its manual")
  assert_contains("${debian_tests_smoke}" "${token}" "installed Debian client checks")
endforeach()
assert_contains("${debian_derivative_script}"
  [=[returned $status instead of 101]=]
  "derivative validation must require policy-rc.d to return 101")
assert_contains("${debian_derivative_script}" "cannot bump the Debian test NEWS version"
  "derivative upgrade fixture must keep NEWS aligned with the bumped changelog")
assert_absent("${arch_build_script}" "(?:"
  "Arch/Artix shell-shebang detection must use portable POSIX ERE")
foreach(recipe IN ITEMS
    "contrib/arch/openi2pd"
    "contrib/arch/openi2pd-git"
    "contrib/artix/openi2pd"
    "contrib/artix/openi2pd-git")
  read_file("${PROJECT_ROOT}/${recipe}/PKGBUILD" recipe_pkgbuild)
  read_file("${PROJECT_ROOT}/${recipe}/.SRCINFO" recipe_srcinfo)
  assert_contains("${recipe_pkgbuild}" "options=('!debug')"
    "${recipe} must disable the implicit debug package")
  assert_contains("${recipe_pkgbuild}" "hicolor-icon-theme"
    "${recipe} TUI package must depend on hicolor-icon-theme")
  foreach(prefix_flag IN ITEMS
      [=[-ffile-prefix-map=${srcdir}=/usr/src/openi2pd]=]
      [=[-fdebug-prefix-map=${srcdir}=/usr/src/openi2pd]=]
      [=[-fmacro-prefix-map=${srcdir}=/usr/src/openi2pd]=])
    assert_contains("${recipe_pkgbuild}" "${prefix_flag}"
      "${recipe} must map the temporary build path")
  endforeach()
  assert_contains("${recipe_srcinfo}" "options = !debug"
    "${recipe} .SRCINFO must record the non-debug split")
  assert_contains("${recipe_srcinfo}" "depends = hicolor-icon-theme"
    "${recipe} .SRCINFO TUI package must record hicolor-icon-theme")
endforeach()
assert_contains("${arch_workflow}" "timeout --kill-after=30s 16200s docker run"
  "Arch/Artix container timeout must allow base plus upgrade LTO rebuilds")
assert_contains("${arch_build_script}" "--nocheck"
  "Arch/Artix upgrade package build must skip the repeated CTest run")
assert_contains("${arch_build_script}" "-DBUILD_TESTING=OFF"
  "Arch/Artix upgrade package build must skip the repeated test build")
assert_contains("${arch_build_script}" "pacman_install -Syu"
  "Arch/Artix package installation must retry transient mirror failures")
assert_contains("${arch_workflow}" "timeout-minutes: 300"
  "Arch/Artix job timeout must exceed the container budget")
assert_contains("${rpm_workflow}" "timeout --kill-after=30s 12600s docker run"
  "Fedora Mock container timeout must allow concurrent LTO rebuilds")
assert_contains("${rpm_workflow}" "timeout-minutes: 300"
  "Fedora Mock job timeout must exceed the container budget")

assert_contains("${debian_tests_control}" "systemd"
  "autopkgtest must install the unit validator")
assert_contains("${debian_tests_control}" "apparmor-utils"
  "autopkgtest must install the AppArmor profile validator")
assert_contains("${debian_tests_control}" "desktop-file-utils"
  "autopkgtest must install the desktop entry validator")
foreach(required IN ITEMS
    "LICENSE.i2pd-tools"
    "docs/i18n.md"
    "apparmor_parser"
    "desktop-file-validate"
    "/usr/share/doc/i2pd/changelog.gz"
    "require_document /usr/share/doc/i2pd/README.md"
    "require_document /usr/share/doc/i2pd/docs/i18n.md"
    "require_document /usr/share/doc/i2pd/assets/branding/colors.md"
    "i2pd (= ")
  assert_contains("${debian_tests_smoke}" "${required}" "autopkgtest smoke")
endforeach()
assert_absent("${debian_tests_smoke}" "require_file /usr/share/doc/i2pd/ChangeLog\n"
  "autopkgtest must expect debhelper's compressed upstream changelog")
assert_absent("${debian_tests_smoke}" "require_file /usr/share/doc/i2pd/README.md\n"
  "autopkgtest must allow debhelper's compressed Markdown documentation")
assert_contains("${debian_tests_smoke}" "[ ! -f \"$1\" ] && [ ! -f \"$1.gz\" ]"
  "documentation lookup must reject a missing plain and compressed pair")

read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.postrm" static_debian_postrm)
assert_absent("${static_debian_postrm}" "update-rc.d i2pd remove"
  "static package postrm must delegate init cleanup to dh_installinit")

# Static-package maintainer scripts follow the same phase policy as the
# debhelper package: configure/reconfigure do the work, the abort and
# triggered phases are no-ops, and an unknown phase is a packaging error
# instead of a silent success. Every account and home expansion is
# quoted, which is also the ShellCheck SC2086 contract.
read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.postinst"
  static_debian_postinst)
read_file("${PROJECT_ROOT}/contrib/static/debian/i2pd.prerm"
  static_debian_prerm)
foreach(required IN ITEMS
    "configure | reconfigure)"
    "abort-upgrade | abort-remove | abort-deconfigure)"
    "triggered)"
    "\"$I2PDUSER\""
    "\"$I2PDHOME\""
    "-mindepth 1 -maxdepth 1"
    "! -name certificates"
    "-m 0700")
  assert_contains("${static_debian_postinst}" "${required}"
    "static postinst must keep the packaged phase and directory policy")
endforeach()
assert_contains("${static_debian_postinst}"
  "unknown argument '$1'\" >&2\n\texit 1"
  "static postinst must reject an unknown phase with a non-zero status")
assert_contains("${static_debian_postinst}" "--shell /usr/sbin/nologin"
  "static postinst must create a non-login service account")
assert_contains("${static_debian_postinst}" "certificates.dpkg-old*"
  "static postinst must ignore retained certificate backups when repairing state")
assert_contains("${static_debian_postinst}" "dpkg-statoverride --list"
  "static postinst must honor administrator statoverride entries")
assert_contains("${static_debian_postinst}" "has_statoverride"
  "static postinst must guard repair operations with statoverride checks")
foreach(script IN ITEMS debian_postinst static_debian_postinst)
  foreach(token IN ITEMS
      [=[[ -L "$directory" ]]=] [=[if [ "$attributes" != 0:0:755 ]]=]
      [=[entry=$(find "$directory" -mindepth 1 -maxdepth 1 "$@" -printf 1 -quit)]=]
      [=[prepare_directory "$I2PDHOME"]=]
      [=[prepare_directory "$LOGDIR"]=] [=[prepare_directory "$RUNDIR"]=])
    assert_contains("${${script}}" "${token}" "${script} private directory policy")
  endforeach()
  foreach(token IN ITEMS "LOGFILE" "i2pd.log" "/dev/null \"$")
    assert_absent("${${script}}" "${token}"
      "${script} must never create or change a service log file as root")
  endforeach()
endforeach()
assert_contains("${static_debian_rules}" "override_dh_installtmpfiles:"
  "avoid reapplying tmpfiles modes during static package upgrades")
assert_contains("${static_debian_rules}" "$(PKG)/usr/lib/tmpfiles.d/i2pd.conf"
  "static package must still ship its boot policy")
assert_absent("${static_debian_rules}" "\tdh_installtmpfiles\n"
  "the static package must not add tmpfiles postinst snippets")
assert_contains("${static_debian_postrm}" "#DEBHELPER#"
  "static postrm must run debhelper cleanup")
string(FIND "${static_debian_postrm}" "#DEBHELPER#" static_postrm_marker)
string(FIND "${static_debian_postrm}" [=[if [ "$1" = "purge" ]=] static_postrm_purge)
if(static_postrm_marker GREATER static_postrm_purge)
  message(FATAL_ERROR
    "static postrm must run debhelper cleanup before purge path deletion")
endif()
assert_absent("${static_debian_postinst}" "\${I2PDUSER}"
  "static postinst must not use an unquoted brace expansion")
assert_absent("${static_debian_postinst}" "\${I2PDHOME}"
  "static postinst must not use an unquoted brace expansion")
foreach(unquoted IN ITEMS
    "passwd $I2PDUSER"
    "groupadd -f $I2PDUSER"
    "--home $I2PDHOME $I2PDUSER"
    "-o $I2PDUSER"
    "-g $I2PDUSER"
    "chown $I2PDUSER")
  assert_absent("${static_debian_postinst}" "${unquoted}"
    "static postinst must quote every account and home expansion")
endforeach()
assert_absent("${static_debian_postinst}" "systemctl start"
  "static postinst must not start the service")
assert_absent("${static_debian_postinst}" "invoke-rc.d"
  "static postinst must not invoke a service manager")
assert_contains("${static_debian_postrm}" "if [ \"\$1\" = \"purge\" ]"
  "static postrm must remove state only during purge")
assert_absent("${static_debian_postrm}" "systemctl"
  "static postrm must leave service actions to debhelper")
assert_absent("${static_debian_postrm}" "invoke-rc.d"
  "static postrm must leave service actions to debhelper")
assert_contains("${static_debian_prerm}" "#DEBHELPER#"
  "static prerm must keep the debhelper insertion point")
assert_absent("${static_debian_prerm}" "systemctl"
  "static prerm must leave service actions to debhelper")
assert_absent("${static_debian_prerm}" "invoke-rc.d"
  "static prerm must leave service actions to debhelper")

# DEP-5 structure and the documentation licence split.
assert_contains("${debian_copyright}" "Files: contrib/certificates/*"
  "copyright must describe the bundled trust anchors")
assert_contains("${debian_copyright}" "Files: android/gradle/wrapper/*"
  "copyright must describe the binary Gradle wrapper")
assert_contains("${debian_copyright}" "\n\nLicense: Apache-2.0\n"
  "copyright must define the stand-alone Apache-2.0 license paragraph")
assert_contains("${debian_copyright}" "License: GPL-2"
  "copyright must distinguish the GPL-2 text from GPL-2+ code")
assert_absent("${debian_copyright}" "Files: debian/changelog debian/NEWS"
  "NEWS is first-party and must not be declared GPL-2+")
if(EXISTS "${PROJECT_ROOT}/CC-BY-SA-4.0")
  message(FATAL_ERROR "standalone CC-BY-SA notice file must be absent from the repository")
endif()
if(EXISTS "${PROJECT_ROOT}/docs/CC-BY-SA-4.0")
  message(FATAL_ERROR "standalone CC-BY-SA notice file must be absent from the repository")
endif()

# AppArmor profiles: anchored worker re-exec, sockets, log/runtime
# directories, narrow ancestors and TUI/container rules.
foreach(required IN ITEMS
    "flags=(attach_disconnected)"
    "/{usr/,}bin/i2pd mixr,"
    "/ r,"
    "/var/ r,"
    "/var/lib/ r,"
    "/var/log/ r,"
    "/var/lib/i2pd/ rwk,"
    "/var/lib/i2pd/** rwk,"
    "/var/log/i2pd/** rw,"
    "/{var/,}run/i2pd/*.sock rw,"
    "#include <abstractions/ssl_certs>"
    "include if exists <local/usr.bin.i2pd>")
  assert_contains("${apparmor_profile}" "${required}" "AppArmor profile")
endforeach()
assert_absent("${apparmor_profile}" "/{usr/,}bin/i2pd mr,"
  "AppArmor router profile must use mixr, not mr")
foreach(profile_text IN ITEMS "${apparmor_profile}" "${apparmor_tui_profile}"
    "${apparmor_container_profile}")
  foreach(forbidden IN ITEMS "complain" "unconfined" "permissive" "dontaudit")
    assert_absent("${profile_text}" "${forbidden}"
      "AppArmor profile must not use ${forbidden}")
  endforeach()
endforeach()
foreach(required IN ITEMS
    "profile i2pd-tui /{usr/,}bin/i2pd-tui flags=(attach_disconnected)"
    "/etc/i2pd/ r,"
    "/etc/i2pd/** r,"
    "owner @{HOME}/.i2pd/i2pd.conf r,"
    "owner @{HOME}/.i2pd/i2pd-tui.sock rw,"
    "owner @{HOME}/ r,"
    "owner @{HOME}/.openi2pd-tui.{conf,keys,tmp} rw,"
    "/var/lib/i2pd/i2pd-tui.sock rw,"
    "/dev/tty rw,"
    "#include if exists <local/usr.bin.i2pd-tui>")
  assert_contains("${apparmor_tui_profile}" "${required}" "TUI AppArmor profile")
endforeach()
assert_absent("${apparmor_tui_profile}" "/var/lib/i2pd/**"
  "TUI AppArmor profile must not grant router state access")
foreach(glob IN ITEMS "@{HOME}/*" "@{HOME}/.openi2pd-tui.*")
  assert_absent("${apparmor_tui_profile}" "${glob}"
    "TUI AppArmor home files must keep fixed, owner-scoped names")
endforeach()
assert_absent("${apparmor_tui_profile}" "abstractions/nameservice"
  "TUI AppArmor profile must not include nameservice/network abstractions")
foreach(required IN ITEMS
    "profile docker-i2pd flags=(attach_disconnected,mediate_deleted)"
    "/ r,"
    "/home/ r,"
    "/home/i2pd/ r,"
    "/home/i2pd/data/ rw,"
    "#include <abstractions/ssl_certs>"
    "deny /home/i2pd/data/i2pd.conf w,"
    "/home/i2pd/data/** rw,")
  assert_contains("${apparmor_container_profile}" "${required}"
    "container AppArmor profile")
endforeach()
foreach(profile_text IN ITEMS "${apparmor_profile}" "${apparmor_tui_profile}"
    "${apparmor_container_profile}")
  string(REGEX MATCHALL "\\{" profile_opens "${profile_text}")
  string(REGEX MATCHALL "\\}" profile_closes "${profile_text}")
  list(LENGTH profile_opens profile_open_count)
  list(LENGTH profile_closes profile_close_count)
  if(NOT profile_open_count EQUAL profile_close_count)
    message(FATAL_ERROR
      "AppArmor profile braces are unbalanced: "
      "${profile_open_count} open, ${profile_close_count} close")
  endif()
endforeach()
foreach(required IN ITEMS
    "contrib/apparmor/usr.bin.i2pd-tui etc/apparmor.d")
  assert_contains("${debian_tui_install}" "${required}"
    "TUI package must own its AppArmor profile")
endforeach()
foreach(required IN ITEMS
    "apparmor_parser -Q -T /etc/apparmor.d/usr.bin.i2pd"
    "apparmor_parser -Q -T /etc/apparmor.d/usr.bin.i2pd-tui"
    "/etc/apparmor.d/usr.bin.i2pd-tui"
    "owner @{HOME}/.i2pd/i2pd.conf r"
    "owner @{HOME}/.i2pd/i2pd-tui.sock rw"
    "owner @{HOME}/.openi2pd-tui.{conf,keys,tmp} rw"
    "#include <abstractions/ssl_certs>"
    "/var/lib/i2pd/ rwk")
  assert_contains("${debian_tests_smoke}" "${required}"
    "Debian smoke test AppArmor contract")
endforeach()

# Static package and container attribution.
assert_contains("${static_debian_docs}" "src/LICENSE" "static Debian docs")
assert_absent("${static_debian_docs}" "CC-BY-SA-4.0" "static Debian docs must not install a standalone CC notice")
assert_contains("${static_debian_manpages}" "src/man/i2pd.1" "static Debian manpage")
assert_absent("${static_debian_links}" "var/lib/i2pd/i2pd.conf"
  "static package must not recreate the removed configuration link")
assert_contains("${docker_entrypoint}" "[ -e \"$DATA_DIR/certificates\" ]"
  "container entrypoint must not fail on a persisted certificate link")
assert_contains("${docker_entrypoint}" "umask 077"
  "container entrypoint must keep persisted state private")
assert_contains("${docker_entrypoint}" "cd \"$DATA_DIR\" || exit 1"
  "container entrypoint must enter the data directory before exec")
assert_contains("${docker}" "-DWITH_HARDENING=ON"
  "container build must enable project hardening")
assert_contains("${docker}" "install -d -m 0700 -o i2pd -g i2pd /home/i2pd/data"
  "container image must create a private i2pd state directory")
assert_contains("${docker}" "addgroup -S i2pd"
  "container image must create the dedicated i2pd group")
assert_contains("${docker}" "WORKDIR /home/i2pd/data"
  "container image must set the persistent data working directory")
assert_absent("${docker}" "chown -R i2pd:nobody"
  "container image must not use the shared nobody group")
assert_absent("${docker}" "COPY --chown=i2pd:nobody"
  "container configuration must be root-owned and read-only")
assert_contains("${docker}" "usr/share/licenses/i2pd/NOTICE"
  "container image must ship NOTICE")
assert_contains("${docker}" "org.opencontainers.image.licenses=\"BSD-3-Clause\""
  "container license metadata must match project documentation")
assert_absent("${docker}" "CC-BY-SA-4.0"
  "container license metadata must not retain the replaced CC license")

# OpenBSD @sample targets resolve to share/examples/<absolute path>. The
# port must install the mirrored trees, create /var/i2pd from a sample,
# keep the configuration root-owned and ship the mandatory notices.
assert_contains("${openbsd_install_driver}" "share/examples/etc/i2pd"
  "OpenBSD port must install the /etc sample tree")
assert_contains("${openbsd_install_driver}" "share/examples/var/i2pd"
  "OpenBSD port must install the /var/i2pd sample directory")
assert_contains("${openbsd_install_driver}" "share/doc/i2pd/NOTICE"
  "OpenBSD port must install NOTICE")
assert_absent("${openbsd_install_driver}" "share/doc/i2pd/CC-BY-SA-4.0"
  "OpenBSD port must not install a standalone CC notice")
assert_contains("${openbsd_plist}" "@sample \${LOCALSTATEDIR}/i2pd/"
  "OpenBSD PLIST must sample the private state directory")
assert_contains("${openbsd_plist}" "share/examples/etc/i2pd/i2pd.conf"
  "OpenBSD PLIST must reference the mirrored /etc sample")
assert_contains("${openbsd_plist}" "share/examples/var/i2pd/README"
  "OpenBSD PLIST must package the state-directory sample marker")
assert_contains("${openbsd_plist}" "share/examples/var/i2pd/subscriptions.txt"
  "OpenBSD PLIST must package the subscriptions sample")
assert_contains("${openbsd_plist}" "@sample \${LOCALSTATEDIR}/i2pd/subscriptions.txt"
  "OpenBSD PLIST must sample subscriptions.txt")
assert_absent("${openbsd_plist}"
  "@mode 0640\n@owner _i2pd\n@group _i2pd\nshare/examples/var/i2pd/subscriptions.txt"
  "OpenBSD example subscriptions file must stay root-owned and read-only")

# Derived @sample contract: pkg_add resolves every "@sample <absolute
# path>" against share/examples/<absolute path>, so each target must have
# a packaged mirror in the PLIST and in the port's post-install recipe. A
# missing mirror installs no configuration or login class at all, which
# the rc.d script cannot detect at start.
string(REPLACE "\n" ";" openbsd_plist_lines "${openbsd_plist}")
set(openbsd_sample_count 0)
foreach(plist_line IN LISTS openbsd_plist_lines)
  if(NOT plist_line MATCHES "^@sample ")
    continue()
  endif()
  math(EXPR openbsd_sample_count "${openbsd_sample_count} + 1")
  string(REGEX REPLACE "^@sample " "" sample_target "${plist_line}")
  string(STRIP "${sample_target}" sample_target)
  string(REPLACE "\${LOCALSTATEDIR}" "var" sample_path "${sample_target}")
  string(REPLACE "\${SYSCONFDIR}" "etc" sample_path "${sample_path}")
  string(REPLACE "\${TRUEPREFIX}" "local" sample_path "${sample_path}")
  string(REGEX REPLACE "[/]+$" "" sample_path "${sample_path}")
  assert_contains("${openbsd_plist}" "share/examples/${sample_path}"
    "OpenBSD PLIST must package the mirror of @sample ${sample_target}")
  assert_contains("${openbsd_install_driver}" "share/examples/${sample_path}"
    "OpenBSD port must install the mirror of @sample ${sample_target}")
endforeach()
if(openbsd_sample_count LESS 5)
  message(FATAL_ERROR
    "OpenBSD PLIST must sample the state directory, subscriptions, the "
    "router and tunnel configuration, the tunnel README and the login "
    "class; found ${openbsd_sample_count} @sample entries")
endif()
assert_contains("${openbsd_plist}" "@sample \${SYSCONFDIR}/login.conf.d/i2pd"
  "OpenBSD PLIST must sample the i2pd login class")
assert_contains("${openbsd_plist}" "man/man1/i2pd.1"
  "OpenBSD PLIST must claim the router man page")
assert_contains("${openbsd_plist}" "man/man1/i2pd-tui.1"
  "OpenBSD PLIST must claim the TUI man page")
assert_contains("${openbsd_plist}" "@mode 0700"
  "OpenBSD state directory must be private")
assert_contains("${openbsd_plist}" "share/doc/i2pd/NOTICE"
  "OpenBSD PLIST must list NOTICE")
assert_contains("${openbsd_plist}" "share/doc/i2pd/LICENSE.i2pd-tools"
  "OpenBSD PLIST must list the tools licence")
assert_absent("${openbsd_plist}" "@sample \${LOCALSTATEDIR}/i2pd/certificates/"
  "certificates are read-only package files, not /var/i2pd samples")
assert_absent("${openbsd_plist}"
  "@mode 0640\n@owner _i2pd\n@group _i2pd\nshare/examples/etc/i2pd/i2pd.conf"
  "router configuration must not be writable by the service account")
assert_absent("${openbsd_descr}" "native tools"
  "OpenBSD DESCR must not claim tools that the port does not build")
foreach(sample IN ITEMS
    "contrib/openbsd/i2pd.conf"
    "contrib/tunnels.conf"
    "contrib/tunnels.d/README"
    "contrib/openbsd/i2pd.login"
    "contrib/openbsd/port/pkg/var-i2pd.README"
    "LICENSE"
    "NOTICE"
    "tools/LICENSE")
  if(NOT EXISTS "${PROJECT_ROOT}/${sample}")
    message(FATAL_ERROR "OpenBSD port sample source is missing: ${sample}")
  endif()
endforeach()

assert_contains("${docker}" " zlib " "container runtime must install zlib")
assert_contains("${docker}" "boost-json" "container runtime must install the Boost.JSON library")
assert_contains("${docker}" "boost-container" "builder must resolve the compiled Boost.Container dependency")
assert_contains("${docker}" "boost-url" "container runtime must install the Boost.URL library")

# IRC client examples must not share a destination identity across
# unrelated services or collide on the local listener port. Distributed
# examples may be active or commented out line by line, so each line
# allows optional leading whitespace and a comment marker before its
# section or key/value content. Values are compared exactly because the
# tunnel parser treats everything after '=' as the value.
function(validate_irc_example label source section destination port keys out_error)
  set(error "")
  set(current_section "")
  set(found_section FALSE)
  set(seen_destination FALSE)
  set(seen_port FALSE)
  set(seen_keys FALSE)
  string(REPLACE "\r" "" normalized "${source}")
  string(REPLACE "\n" ";" lines "${normalized}")
  foreach(line IN LISTS lines)
    string(STRIP "${line}" line)
    if(line STREQUAL "")
      continue()
    endif()
    if(line MATCHES "^#")
      string(REGEX REPLACE "^#[ \t]*" "" line "${line}")
      string(STRIP "${line}" line)
      if(line STREQUAL "")
        continue()
      endif()
    endif()
    if(line MATCHES "^\\[([^][]+)\\]$")
      set(current_section "${CMAKE_MATCH_1}")
      if(current_section STREQUAL section)
        if(found_section)
          string(APPEND error "${label} duplicates [${section}]\n")
        endif()
        set(found_section TRUE)
      endif()
      continue()
    endif()
    if(NOT current_section STREQUAL section)
      continue()
    endif()
    if(line MATCHES "^([A-Za-z0-9_.-]+)[ \t]*=[ \t]*(.*)$")
      set(key "${CMAKE_MATCH_1}")
      set(value "${CMAKE_MATCH_2}")
      string(STRIP "${value}" value)
      if(key STREQUAL "destination")
        if(seen_destination)
          string(APPEND error "${label} [${section}] defines destination more than once\n")
        endif()
        set(seen_destination TRUE)
        set(destination_value "${value}")
      elseif(key STREQUAL "port")
        if(seen_port)
          string(APPEND error "${label} [${section}] defines port more than once\n")
        endif()
        set(seen_port TRUE)
        set(port_value "${value}")
      elseif(key STREQUAL "keys")
        if(seen_keys)
          string(APPEND error "${label} [${section}] defines keys more than once\n")
        endif()
        set(seen_keys TRUE)
        set(keys_value "${value}")
        if(section STREQUAL "IRC-IRC2P" AND "${value}" STREQUAL "irc-keys.dat")
          string(APPEND error "${label} [${section}] must not reuse the ILITA key file\n")
        endif()
      endif()
    endif()
  endforeach()
  if(NOT found_section)
    string(APPEND error "${label} must contain [${section}]\n")
  else()
    if(NOT seen_destination)
      string(APPEND error "${label} [${section}] missing IRC example setting: destination = ${destination}\n")
    elseif(NOT destination_value STREQUAL destination)
      string(APPEND error "${label} [${section}] destination must be ${destination}, found ${destination_value}\n")
    endif()
    if(NOT seen_port)
      string(APPEND error "${label} [${section}] missing IRC example setting: port = ${port}\n")
    elseif(NOT port_value STREQUAL port)
      string(APPEND error "${label} [${section}] port must be ${port}, found ${port_value}\n")
    endif()
    if(NOT seen_keys)
      string(APPEND error "${label} [${section}] missing IRC example setting: keys = ${keys}\n")
    elseif(NOT keys_value STREQUAL keys)
      string(APPEND error "${label} [${section}] keys must be ${keys}, found ${keys_value}\n")
    endif()
  endif()
  set(${out_error} "${error}" PARENT_SCOPE)
endfunction()

function(check_irc_example path section destination port keys)
  file(READ "${path}" source)
  validate_irc_example("${path}" "${source}" "${section}"
    "${destination}" "${port}" "${keys}" error)
  if(NOT error STREQUAL "")
    message(FATAL_ERROR "${error}")
  endif()
endfunction()

# Prepared negative fixtures prove that the commented example format is
# parsed instead of skipped, and that wrong or reused values fail.
function(expect_invalid_irc_example label source section destination port keys expected)
  validate_irc_example("${label}" "${source}" "${section}"
    "${destination}" "${port}" "${keys}" error)
  if(error STREQUAL "")
    message(FATAL_ERROR "IRC example negative fixture was accepted: ${label}")
  endif()
  string(FIND "${error}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR
      "IRC example negative fixture failed for the wrong reason: ${label}: ${error}")
  endif()
endfunction()

validate_irc_example("indented commented fixture"
[=[
  # [IRC-ILITA]
  # destination = irc.ilita.i2p
  # port = 6668
  # keys = irc-keys.dat
]=]
  "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat" fixture_error)
if(NOT fixture_error STREQUAL "")
  message(FATAL_ERROR
    "Valid indented commented IRC fixture was rejected: ${fixture_error}")
endif()
expect_invalid_irc_example("comment-only example"
[=[
# No tunnel section remains.
]=]
  "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat"
  "must contain [IRC-ILITA]")
expect_invalid_irc_example("wrong destination example"
[=[
[IRC-ILITA]
destination = irc.ilita.i2p.example
port = 6668
keys = irc-keys.dat
]=]
  "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat"
  "destination must be irc.ilita.i2p")
expect_invalid_irc_example("wrong port example"
[=[
#[IRC-ILITA]
#destination = irc.ilita.i2p
#port = 6667
#keys = irc-keys.dat
]=]
  "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat"
  "port must be 6668")
expect_invalid_irc_example("reused key example"
[=[
#[IRC-IRC2P]
#destination = irc.postman.i2p
#port = 6669
#keys = irc-keys.dat
]=]
  "IRC-IRC2P" "irc.postman.i2p" "6669" "irc-irc2p-keys.dat"
  "must not reuse the ILITA key file")
expect_invalid_irc_example("wrong section example"
[=[
[IRC-OTHER]
destination = irc.ilita.i2p
port = 6668
keys = irc-keys.dat
]=]
  "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat"
  "must contain [IRC-ILITA]")
foreach(example IN ITEMS
    "${PROJECT_ROOT}/contrib/tunnels.conf"
    "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.conf")
  check_irc_example("${example}" "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat")
  check_irc_example("${example}" "IRC-IRC2P" "irc.postman.i2p" "6669" "irc-irc2p-keys.dat")
endforeach()
foreach(example IN ITEMS
    "${PROJECT_ROOT}/contrib/tunnels.d/IRC-Ilita.conf"
    "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/IRC-Ilita.conf")
  check_irc_example("${example}" "IRC-ILITA" "irc.ilita.i2p" "6668" "irc-keys.dat")
endforeach()
foreach(example IN ITEMS
    "${PROJECT_ROOT}/contrib/tunnels.d/IRC-Irc2P.conf"
    "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/IRC-Irc2P.conf")
  check_irc_example("${example}" "IRC-IRC2P" "irc.postman.i2p" "6669" "irc-irc2p-keys.dat")
endforeach()

include("${PROJECT_ROOT}/build/cmake_modules/Version.cmake")
set_version("${PROJECT_ROOT}/libi2pd/version.h" _version)
assert_contains("${selinux_policy_doc}" "i2pd-selinux-${_version}-1.fc44.noarch.rpm"
  "SELinux guide RPM example must match the current candidate version")
assert_absent("${selinux_policy_doc}" "i2pd-selinux-4.1.0-1.fc44.noarch.rpm"
  "SELinux guide must not reference the obsolete 4.1.0 subpackage name")

read_file("${PROJECT_ROOT}/android/app/build.gradle" android_product)
assert_contains("${android_product}" "versionName \"${_version}\"" "Android product version")
string(REPLACE "." ";" version_numbers "${_version}")
list(GET version_numbers 0 major)
list(GET version_numbers 1 minor)
list(GET version_numbers 2 micro)
math(EXPR android_base "${major} * 1000000 + ${minor} * 10000 + ${micro} * 100")
assert_contains("${android_product}" "versionCode ${android_base}" "Android version code")
assert_contains("${android_product}" "def i2pdBaseVersionCode = ${android_base}" "Android split base")
assert_contains("${android_product}"
  "def i2pdAbiCodes = ['arm64-v8a': 3, 'x86_64': 4]"
  "Android ABI version-code offsets")
assert_absent("${android_product}" "'armeabi-v7a'"
  "Unsupported 32-bit Android ABIs must remain rejected")
assert_absent("${android_product}" "'x86':"
  "Unsupported 32-bit Android x86 ABI must remain rejected")
assert_contains("${android_product}" "universalApk = true"
  "Android release splits must build the universal APK")
assert_contains("${android_product}"
  "output.versionCode.set(i2pdBaseVersionCode + i2pdAbiCodes.values().max() + 1)"
  "Universal APK must use the highest ABI-derived version code")
read_file("${PROJECT_ROOT}/.github/workflows/build-android.yml" android_workflow)
foreach(offset IN ITEMS 3 4)
  math(EXPR split_code "${android_base} + ${offset}")
  assert_contains("${android_workflow}" "versionCode='${split_code}' versionName='${_version}'" "APK product and ABI check")
endforeach()
# The universal APK receives the largest ABI offset (x86_64 = 4) plus
# one.
math(EXPR universal_code "${android_base} + 5")
assert_contains("${android_workflow}"
  "versionCode='${universal_code}' versionName='${_version}'"
  "Universal APK product and version-code check")
assert_contains("${android_workflow}" "i2pd-universal-release-unsigned.apk"
  "Workflow must verify the universal release APK")
math(EXPR arm64_signer_code "${android_base} + 3")
assert_contains("${android_workflow}"
  "versionCode='${arm64_signer_code}' versionName='${major}[.]${minor}[.]${micro}'"
  "Signed APK exact version assertion")
assert_contains("${rpm}" "Version:       ${_version}"
  "RPM spec version must match libi2pd/version.h")
assert_contains("${rpm_git}" "Version:       ${_version}"
  "Development RPM version must match the product")
assert_contains("${rpm}" "https://github.com/daviduhden/openi2pd/releases/download/v%{version}/openi2pd-%{version}-source.tar.gz"
  "Stable RPM sources must use the published release source archive")
assert_contains("${rpm}" "Source1:       source.sha256"
  "Stable RPM sources must verify the release source digest")
assert_absent("${rpm}" "%{_sourcedir}"
  "Stable RPM %prep must derive the source directory from Source0, not _sourcedir")
assert_contains("${rpm}" "sha256sum -c \"%{SOURCE1}\""
  "Stable RPM %prep must verify source.sha256")
assert_contains("${fedora_rpm_build}" "--rpmlintrc"
  "Fedora RPM validation must pass the maintained rpmlint filters")
assert_contains("${fedora_rpm_build}" "<<<\"$spec_text\""
  "Fedora RPM validation must feed the spec text to grep via stdin")
assert_contains("${rpm_rpmlintrc}" "logrotate-log-dir-not-packaged"
  "RPM rpmlint filters must document the runtime log directory exception")
assert_absent("${rpm_rpmlintrc}" "spelling-error"
  "RPM descriptions must avoid technical spellings instead of an unused filter")
assert_contains("${rpm}" "Summary:       Terminal TUI for the OpenI2Pd router"
  "RPM TUI summary must use the OpenI2Pd display name")
assert_contains("${rpm_git}" "Summary:       Terminal TUI for the OpenI2Pd router"
  "Git RPM TUI summary must use the OpenI2Pd display name")
read_file("${PROJECT_ROOT}/contrib/rpm/source.sha256" rpm_source_checksum)
string(STRIP "${rpm_source_checksum}" rpm_source_checksum_stripped)
assert_contains("${rpm}" "NR != 1 || NF != 2 || $2 != source"
  "RPM must reject a manifest for a different source archive")
string(REGEX REPLACE "  .*$" "" _rpm_source_digest "${rpm_source_checksum_stripped}")
string(LENGTH "${_rpm_source_digest}" _rpm_source_digest_length)
if(NOT _rpm_source_digest_length EQUAL 64 OR NOT _rpm_source_digest MATCHES "^[0-9a-f]+$")
  message(FATAL_ERROR
    "contrib/rpm/source.sha256 digest must be exactly 64 lowercase hex digits")
endif()
# The release archive cannot contain its own checksum. Accept only
# the pinned predecessor until its published source is superseded.
set(_archive_version "${_version}")
if(_version STREQUAL "4.2.0" AND _rpm_source_digest STREQUAL
    "c601f8efd91704612f5aa5cde4d1f575489a35f09d045e4676fbc8e709b0e6b3")
  set(_archive_version "4.1.0")
endif()
if(_version STREQUAL "4.3.0" AND _rpm_source_digest STREQUAL
    "23693e28c34145a35689c4b5aca848095f22ec30347a81df55da2f90fac42cd1")
  set(_archive_version "4.2.0")
endif()
if(_version STREQUAL "4.3.1" AND _rpm_source_digest STREQUAL
    "bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a")
  set(_archive_version "4.3.0")
endif()
if(NOT rpm_source_checksum_stripped STREQUAL
    "${_rpm_source_digest}  openi2pd-${_archive_version}-source.tar.gz")
  message(FATAL_ERROR "RPM source digest and archive version disagree")
endif()
assert_contains("${openbsd_port_make}" "GH_TAGNAME = v${_version}"
  "OpenBSD port tag must match libi2pd/version.h")
string(FIND "${debian_changelog}" "i2pd (${_version}-" _first_release)
if(NOT _first_release EQUAL 0)
  message(FATAL_ERROR "The first Debian changelog entry must match the product")
endif()
assert_absent("${debian_changelog}" "UNRELEASED"
  "Release Debian changelog must not remain UNRELEASED")
foreach(spec IN ITEMS "${rpm}" "${rpm_git}")
  assert_contains("${spec}" "- ${_version}-1" "RPM changelog must record the product release")
endforeach()
assert_contains("${rpm_git}" "archive/%{git_hash}/openi2pd-%{git_hash}.tar.gz"
  "Snapshot source and package revision must agree")
foreach(page IN ITEMS i2pd i2pd-tui i2pd-mail i2pd-irc i2pdctl openi2pd-tools)
  read_file("${PROJECT_ROOT}/man/${page}.1" manual)
  assert_contains("${manual}" ".Os OpenI2Pd ${_version}" "Manual product version")
  # Windows HTML Help treats mandoc section-order warnings as fatal.
  # FILES is optional (i2pdctl uses ENVIRONMENT instead).
  string(FIND "${manual}" "\n.Sh FILES\n" files_pos)
  string(FIND "${manual}" "\n.Sh EXIT STATUS\n" exit_pos)
  string(FIND "${manual}" "\n.Sh EXAMPLES\n" examples_pos)
  if(files_pos GREATER_EQUAL exit_pos OR exit_pos GREATER_EQUAL examples_pos)
    message(FATAL_ERROR "man/${page}.1 must order FILES (if present), EXIT STATUS and EXAMPLES")
  endif()
endforeach()
read_file("${PROJECT_ROOT}/tools/scripts/i2pdctl" ctl)
assert_contains("${ctl}" "my $VERSION = '${_version}'" "CLI user agent")
read_file("${PROJECT_ROOT}/libi2pd_client/TorrentsRPC.cpp" torrent_rpc_version)
assert_contains("${torrent_rpc_version}" "response[\"version\"] = I2PD_VERSION;"
  "Torrent RPC must derive the product version from version.h")
assert_absent("${torrent_rpc_version}" "280ace12f8"
  "Torrent RPC must not embed a stale commit literal")
read_file("${PROJECT_ROOT}/Win32/Resource.rc2" resource)
assert_contains("${resource}" "PRODUCTVERSION I2PD_VERSION_MAJOR,I2PD_VERSION_MINOR,I2PD_VERSION_MICRO,I2PD_VERSION_PATCH"
  "Windows product version must be independent of the wire version")
assert_contains("${resource}" "VALUE \"OriginalFilename\", \"i2pd.exe\""
  "Windows executable original filename must match i2pd.exe")
assert_contains("${resource}" "VALUE \"CompanyName\", \"OpenI2Pd\""
  "Windows company identity must use the OpenI2Pd display name")
assert_contains("${resource}" "VALUE \"ProductName\", \"OpenI2Pd\""
  "Windows product identity must remain OpenI2Pd")
read_file("${PROJECT_ROOT}/build/win_installer.iss" installer)
foreach(visible_label IN ITEMS
    "#define I2Pd_AppName \"OpenI2Pd\""
    "#define I2Pd_Publisher \"OpenI2Pd contributors\""
    "DefaultGroupName=OpenI2Pd"
    "Name: \"{group}\\OpenI2Pd\";"
    "Name: \"{group}\\OpenI2Pd TUI\";"
    "Name: \"{group}\\OpenI2Pd Mail\";"
    "Name: \"{group}\\OpenI2Pd IRC\";"
    "Name: \"{group}\\OpenI2Pd Manual\";")
  assert_contains("${installer}" "${visible_label}"
    "Windows installer must use the OpenI2Pd visible label")
endforeach()
assert_absent("${installer}" "filesandordirs; Name: {app}" "Preserve unrelated user files")

file(STRINGS "${PROJECT_ROOT}/build/win_installer.iss" user_files REGEX "^Source: .*DestDir: [{]userappdata[}]")
list(LENGTH user_files user_file_count)
if(user_file_count LESS 5)
  message(FATAL_ERROR "Missing Windows user configuration templates")
endif()
foreach(entry IN LISTS user_files)
  assert_contains("${entry}" "onlyifdoesntexist uninsneveruninstall"
    "Preserve operator configuration during installation and removal")
endforeach()
read_file("${PROJECT_ROOT}/build/build_mingw.cmd" helper)
assert_absent("${helper}" "git describe" "A candidate has no release tag yet")
assert_contains("${helper}" "verify /pa" "Verify Authenticode signatures")
read_file("${PROJECT_ROOT}/.github/workflows/release-preparation.yml" preparation)
foreach(check IN ITEMS "git get-tar-commit-id" "cmp 1.tar.gz 2.tar.gz" "sha256sum -c SHA256SUMS"
    "tests/daemon-recovery.pl" "refs/heads/main" "contents: read")
  assert_contains("${preparation}" "${check}" "Candidate preparation contract")
endforeach()

# Homebrew formula and Cargo-free Linux tap contract.
assert_contains("${homebrew_formula}" "class Openi2pd < Formula"
  "Homebrew formula class")
assert_contains("${homebrew_formula}" "desc \""
  "Homebrew formula description")
assert_contains("${homebrew_formula}" "homepage \"https://github.com/daviduhden/openi2pd\""
  "Homebrew formula homepage")
assert_contains("${homebrew_formula}"
  "url \"https://github.com/daviduhden/openi2pd/releases/download/v${_archive_version}/openi2pd-${_archive_version}-source.tar.gz\""
  "Homebrew formula release source URL")
assert_contains("${homebrew_formula}" "sha256 \"${_rpm_source_digest}\""
  "Homebrew formula source checksum must match contrib/rpm/source.sha256")
assert_contains("${homebrew_formula}" "license \"BSD-3-Clause\""
  "Homebrew formula license")
assert_contains("${homebrew_formula}" "depends_on :linux"
  "Homebrew formula must declare Linux-only support")
assert_contains("${homebrew_formula}" "depends_on \"cmake\" => :build"
  "Homebrew formula must declare CMake build dependency")
assert_contains("${homebrew_formula}" "depends_on \"ninja\" => :build"
  "Homebrew formula must declare Ninja build dependency")
assert_contains("${homebrew_formula}" "depends_on \"boost\""
  "Homebrew formula must declare Boost")
assert_contains("${homebrew_formula}" "depends_on \"openssl@4\""
  "Homebrew formula must declare OpenSSL")
assert_contains("${homebrew_formula}" "depends_on \"miniupnpc\""
  "Homebrew formula must declare MiniUPnPc")
assert_contains("${homebrew_formula}" "depends_on \"ncurses\""
  "Homebrew formula must declare ncurses")
assert_contains("${homebrew_formula}" "depends_on \"zlib-ng-compat\""
  "Homebrew formula must declare zlib-ng-compat")
assert_contains("${homebrew_formula}" "depends_on \"perl\""
  "Homebrew formula must declare Perl for i2pdctl")
assert_absent("${homebrew_formula}" "uses_from_macos"
  "Linux-only Homebrew formula must not use uses_from_macos")
assert_contains("${homebrew_formula}" "livecheck do"
  "Homebrew formula must configure livecheck")
assert_contains("${homebrew_formula}" "deny_network_access!"
  "Homebrew formula must deny network access during build")
assert_contains("${homebrew_formula}" "-DWITH_HARDENING=ON"
  "Homebrew formula must enable project hardening")
assert_contains("${homebrew_formula}" "post_install_steps do"
  "Homebrew formula must use declarative post-install steps")
assert_absent("${homebrew_formula}" "def post_install"
  "Homebrew formula audits reject new def post_install")
assert_contains("${homebrew_formula}" "service do"
  "Homebrew formula must provide brew services integration")
assert_contains("${homebrew_formula}" "stop_timeout 660"
  "Homebrew service must preserve the 660 second stop budget")
assert_contains("${homebrew_formula}" "test do"
  "Homebrew formula must provide a test block")
assert_contains("${homebrew_formula}" "conflicts_with \"i2pd\""
  "Homebrew formula must conflict with upstream i2pd")
assert_absent("${homebrew_formula}" "python" "Homebrew formula must not require Python")
assert_contains("${homebrew_readme}" "brew tap daviduhden/openi2pd"
  "Homebrew README must document the tap command")
assert_contains("${homebrew_readme}" "brew install daviduhden/openi2pd/openi2pd"
  "Homebrew README must document the installation command")

# SELinux policy source and packaging contract.
assert_contains("${selinux_te}" "policy_module(openi2pd"
  "SELinux policy module declaration")
foreach(_domain IN ITEMS openi2pd_t openi2pd_supervisor_t openi2pd_log_t
    openi2pd_router_storage_t openi2pd_data_storage_t
    openi2pd_torrent_storage_t openi2pd_network_t openi2pd_signer_t
    openi2pd_reseed_verifier_t openi2pd_tui_t)
  assert_contains("${selinux_te}" "type ${_domain};"
    "SELinux policy domain ${_domain}")
endforeach()
foreach(_port_type IN ITEMS openi2pd_http_port_t openi2pd_socks_port_t
    openi2pd_sam_port_t openi2pd_bob_port_t openi2pd_i2cp_port_t
    openi2pd_i2pcontrol_port_t openi2pd_sam_udp_port_t openi2pd_port_t)
  assert_contains("${selinux_te}" "${_port_type}"
    "SELinux policy port type ${_port_type}")
endforeach()
foreach(_boolean IN ITEMS openi2pd_bind_unreserved_ports
    openi2pd_bind_privileged_ports openi2pd_use_syslog openi2pd_use_upnp
    openi2pd_core_state_writes)
  assert_contains("${selinux_te}" "${_boolean}"
    "SELinux policy boolean ${_boolean}")
endforeach()
assert_absent("${selinux_te}" "permissive " "SELinux policy must not declare permissive domains")
assert_absent("${selinux_te}" "dontaudit " "SELinux policy must not hide denials")
assert_absent("${selinux_te}" "unconfined_domain"
  "SELinux policy must not make a domain unconfined")
assert_contains("${selinux_fc}" "/usr/bin/i2pd -- gen_context(system_u:object_r:openi2pd_exec_t,s0)"
  "SELinux file context for the router executable")
assert_contains("${selinux_fc}" "/usr/bin/i2pd-tui -- gen_context(system_u:object_r:openi2pd_tui_exec_t,s0)"
  "SELinux file context for the TUI executable")
assert_contains("${selinux_fc}" "/etc/i2pd(/.*)?"
  "SELinux file context for configuration")
assert_contains("${selinux_fc}" "openi2pd_var_lib_t"
  "SELinux file context for state")
assert_contains("${selinux_fc}" "openi2pd_var_run_t"
  "SELinux file context for runtime")
assert_contains("${selinux_fc}" "openi2pd_log_file_t"
  "SELinux file context for logs")
assert_contains("${selinux_te}" "type openi2pd_log_file_t;"
  "SELinux log file type must be distinct from the log worker domain")
assert_contains("${selinux_if}" "interface("
  "SELinux policy must export interfaces")
assert_contains("${selinux_readme}" "semanage fcontext"
  "SELinux README must document persistent custom directory labels")
assert_contains("${selinux_readme}" "restorecon"
  "SELinux README must document restorecon")
assert_contains("${selinux_readme}" "semanage port"
  "SELinux README must document custom port labels")
assert_absent("${selinux_readme}" "chcon "
  "SELinux README must not recommend chcon")
assert_contains("${selinux_readme}" "Enforcing"
  "SELinux README must document enforcing mode")
assert_contains("${selinux_readme}" "ausearch -m AVC"
  "SELinux README must document AVC diagnostics")
assert_contains("${selinux_readme}" "privilege separation"
  "SELinux README must state privilege-separation limits")
unset(_version)
unset(_rpm_source_digest)

# The public guide must stand alone in binary packages. Keep the
# underlying evidence in source distributions for repository checks.
assert_contains("${top_cmake}" "install(DIRECTORY \"\${PROJECT_ROOT}/docs/\""
  "documentation must install the public guides")
assert_contains("${top_cmake}" "FILES_MATCHING PATTERN \"*.md\""
  "documentation must include Markdown pages")
assert_contains("${top_cmake}" "PATTERN \"*.txt\""
  "documentation must include plain-text branding marks")
foreach(internal IN ITEMS ".agents" "AGENTS.md")
  assert_contains("${top_cmake}" "PATTERN \"${internal}\" EXCLUDE"
    "documentation must exclude agent instructions")
  assert_absent("${top_cmake}" "\${PROJECT_ROOT}/${internal}"
    "agent files must remain outside the installation manifest")
  assert_absent("${parity_readme}" "${internal}"
    "the public guide must not depend on operational instructions")
endforeach()
assert_absent("${top_cmake}" "PATTERN \"*.tsv\""
  "documentation must not install internal audit tables")
assert_absent("${parity_readme}" ".tsv"
  "the public guide must not reference uninstalled audit tables")
set(parity_root "${PROJECT_ROOT}/.agents/audits/parity/data")
foreach(parity_tsv IN ITEMS features proposals tests regressions)
  if(NOT EXISTS "${parity_root}/${parity_tsv}.tsv")
    message(FATAL_ERROR "missing source audit table: ${parity_tsv}.tsv")
  endif()
endforeach()
file(GLOB parity_data RELATIVE "${parity_root}" "${parity_root}/*")
foreach(parity_entry IN LISTS parity_data)
  if(NOT parity_entry MATCHES "[.]tsv$")
    message(FATAL_ERROR "unexpected parity audit data file: ${parity_entry}")
  endif()
endforeach()

# Local package expressions can use the development checkout. Activation
# still belongs to the service module, independently of client selection.
read_file("${PROJECT_ROOT}/contrib/nix/openi2pd.nix" nix_package)
read_file("${PROJECT_ROOT}/contrib/nix/nixos-module.nix" nix_module)
read_file("${PROJECT_ROOT}/contrib/guix/openi2pd.scm" guix_package)
read_file("${PROJECT_ROOT}/contrib/guix/openi2pd-service.scm" guix_service)
assert_contains("${guix_package}" "-DWITH_HARDENING=ON"
  "Guix package must enable project hardening")
foreach(package IN ITEMS "${nix_package}" "${guix_package}")
  foreach(setting IN ITEMS I2PD_BUILD_MAIL I2PD_BUILD_IRC I2PD_WITH_OTR
      I2PD_WITH_OPENPGP CMAKE_EXPORT_COMPILE_COMMANDS compile_commands.json
      I2PD_HAVE_OTR=1 I2PD_HAVE_OPENPGP=1 I2PD_HAVE_GPGME_IMPORT=1
      I2PD_APPLICATIONS_REQUIRED=ON I2PD_SERVICE_MANAGER=none
      I2PD_INSTALL_CONFIG=OFF BUILD_TESTING=OFF [=[".git" ".agents" "AGENTS.md"]=])
    assert_contains("${package}" "${setting}" "local package selection")
  endforeach()
endforeach()
foreach(token IN ITEMS "withMail ? false" "withOpenpgp ? false"
    "withIrc ? false" "withOtr ? false"
    "withOpenpgp requires withMail"
    "withOpenpgp requires pkg-config, gpgme and gnupg"
    [=[(lib.cmakeBool "I2PD_WITH_OPENPGP" withOpenpgp)]=]
    [=[(lib.cmakeBool "CMAKE_EXPORT_COMPILE_COMMANDS" (withIrc || withOpenpgp))]=]
    [=[test "$providerStatus" = ${if withOtr then "0" else "1"}]=]
    "!withOtr || withIrc" "lib.optional (withOtr || withOpenpgp) pkg-config"
    "lib.optionals withOtr [ libotr libgcrypt ]"
    "lib.optionals withOpenpgp [ gpgme gnupg ]"
    [=[grep -Fq 'I2PD_HAVE_OPENPGP=1' compile_commands.json || providerStatus=$?]=]
    [=[grep -Fq 'I2PD_HAVE_GPGME_IMPORT=1' compile_commands.json || importStatus=$?]=]
    [=[test "$importStatus" = 0]=])
  assert_contains("${nix_package}" "${token}" "Nix client dependencies")
endforeach()
foreach(token IN ITEMS "(mail? #f)" "(openpgp? #f)" "(irc? #f)" "(otr? #f)"
    [=[(equal? (status:exit-val status) (if #$otr? 0 1))]=]
    "(and openpgp? (not mail?))" [=[(error "OpenPGP requires the mail client")]=]
    "(and otr? (not irc?))" "(if (or otr? openpgp?)"
    "(if otr? (map specification->package '(\"libotr\" \"libgcrypt\"))"
    [=[#$(if openpgp? "-DI2PD_WITH_OPENPGP=ON" "-DI2PD_WITH_OPENPGP=OFF")]=]
    [=[#$(if (or irc? openpgp?) "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"]=]
    "(if openpgp? (list gpgme-2 gnupg) '())"
    "(gnu packages gnupg)"
    "Unexpected OpenPGP provider selection")
  assert_contains("${guix_package}" "${token}" "Guix client dependencies")
endforeach()
assert_absent("${guix_package}" "(specification->package \"gpgme\")"
  "Guix OpenPGP must select gpgme-2 instead of the 1.x gpgme alias")
assert_contains("${nix_module}" [=[ExecReload = "${pkgs.coreutils}/bin/kill -HUP $MAINPID";]=]
  "NixOS service reload must use a store executable")
foreach(token IN ITEMS [=[#$(file-append package "/share/i2pd/certificates")]=]
    "(service-extension activation-service-type openi2pd-activation)"
    "(openi2pd-configuration-log-directory config)" "(check-parent (dirname directory))"
    "(lstat directory)" "(chown directory uid gid)" "(chmod directory #o700)")
  assert_contains("${guix_service}" "${token}" "Guix path resolution and account activation")
endforeach()
foreach(service IN ITEMS "${nix_module}" "${guix_service}")
  foreach(binary IN ITEMS i2pd-mail i2pd-irc)
    assert_absent("${service}" "${binary}" "interactive applications cannot be services")
  endforeach()
endforeach()

# New static packaging templates/design docs are source contracts too:
# every page carries the static-only status wording and the key platform
# facts pinned by the inventory checker's mutation suite.
foreach(new_packaging_doc IN ITEMS
    GENTOO.md NIX.md GUIX.md WINDOWS.md FREEBSD.md NETBSD.md MACOS.md)
  read_file("${PROJECT_ROOT}/docs/packaging/${new_packaging_doc}"
    new_packaging_doc_text)
  foreach(required IN ITEMS
      "Source review only." "Build and runtime tests are pending")
    assert_contains("${new_packaging_doc_text}" "${required}"
      "packaging guidance must distinguish review from build and runtime tests")
  endforeach()
  assert_absent("${new_packaging_doc_text}" "validated by CI"
    "new packaging documentation must not claim CI validation")
  assert_absent("${new_packaging_doc_text}" "live validation passed"
    "new packaging documentation must not claim live validation")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/README.md" packaging_readme)
foreach(required IN ITEMS
    "I2PD_WITH_OPENPGP=ON" "--with openpgp"
    "withOpenpgp = true;" "#:openpgp? #t" "i2pd-mail-openpgp")
  assert_contains("${packaging_readme}" "${required}"
    "packaging overview must expose the OpenPGP selection")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/FEDORA.md" fedora_packaging_doc)
foreach(required IN ITEMS
    "--with openpgp" "pkgconfig(gpgme) >= 2.3.1" "gnupg2 >= 2.4.6"
    "i2pd-mail-openpgp" "2.0.1-6.fc44")
  assert_contains("${fedora_packaging_doc}" "${required}"
    "Fedora OpenPGP packaging contract")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/NIX.md" nix_packaging_doc)
foreach(required IN ITEMS
    "withOpenpgp = true;" "I2PD_HAVE_OPENPGP=1" "gpgme" "gnupg")
  assert_contains("${nix_packaging_doc}" "${required}"
    "Nix OpenPGP packaging contract")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/GUIX.md" guix_packaging_doc)
foreach(required IN ITEMS
    "#:openpgp? #t" "gpgme-2" "I2PD_HAVE_OPENPGP=1" "gnupg")
  assert_contains("${guix_packaging_doc}" "${required}"
    "Guix OpenPGP packaging contract")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/COMPATIBILITY.md" compatibility_doc)
foreach(required IN ITEMS
    "OpenPGP" "gpgme-2" "2.0.1-6.fc44")
  assert_contains("${compatibility_doc}" "${required}"
    "compatibility matrix must track OpenPGP packaging blockers")
endforeach()
read_file("${PROJECT_ROOT}/contrib/nix/README.md" nix_readme)
foreach(required IN ITEMS "withOpenpgp" "gpgme" "gnupg")
  assert_contains("${nix_readme}" "${required}"
    "Nix README must document OpenPGP selection")
endforeach()
read_file("${PROJECT_ROOT}/contrib/guix/README.md" guix_readme)
foreach(required IN ITEMS "#:openpgp?" "gpgme-2" "gnupg")
  assert_contains("${guix_readme}" "${required}"
    "Guix README must document OpenPGP selection")
endforeach()
read_file("${PROJECT_ROOT}/contrib/rpm/README.md" rpm_readme)
foreach(required IN ITEMS "--with openpgp" "2.3.1" "gnupg2" "i2pd-mail-openpgp")
  assert_contains("${rpm_readme}" "${required}"
    "RPM README must document OpenPGP selection")
endforeach()
read_file("${PROJECT_ROOT}/docs/packaging/WINDOWS.md" windows_packaging_doc)
foreach(required IN ITEMS
    "openi2pd.chm" "i2pdctl" "runtime-licenses" "%APPDATA%"
    "build_mingw.cmd" "Windows 10" "x86_64")
  assert_contains("${windows_packaging_doc}" "${required}"
    "Windows packaging contract")
endforeach()
read_file("${PROJECT_ROOT}/build/windows-runtime.sh" windows_runtime)
assert_contains("${windows_runtime}" "runtime-licenses" "Windows runtime staging")
assert_contains("${windows_runtime}" "PACKAGES" "Windows runtime package licences")
assert_contains("${windows_runtime}" "SHA256SUMS" "Windows runtime checksums")
assert_absent("${windows_runtime}" "curl " "Windows runtime helper must not download")
assert_absent("${windows_runtime}" "wget " "Windows runtime helper must not download")
assert_contains("${installer}" "#error Pass the generated openi2pd.chm path as I2Pd_Manual"
  "Windows installer must require the compiled manual")
assert_contains("${helper}" "openi2pd.chm" "Windows helper must stage the compiled manual")
assert_absent("${helper}" "i2pdctl" "Windows release helper must not package i2pdctl")
assert_absent("${installer}" "i2pdctl" "Windows installer must not package i2pdctl")

# The OpenBSD PLIST ships the certificate tree file by file. A new
# certificate must not silently break pkg_create with an unlisted file.
file(GLOB_RECURSE openbsd_certificate_files RELATIVE "${PROJECT_ROOT}/contrib/certificates"
  "${PROJECT_ROOT}/contrib/certificates/*.crt")
foreach(certificate IN LISTS openbsd_certificate_files)
  string(FIND "${openbsd_plist}" "share/i2pd/certificates/${certificate}" certificate_entry)
  if(certificate_entry EQUAL -1)
    message(FATAL_ERROR
      "OpenBSD PLIST is missing share/i2pd/certificates/${certificate}")
  endif()
endforeach()

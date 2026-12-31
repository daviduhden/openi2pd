# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check legal metadata.
#
# Compile-free consistency check for LICENSE, NOTICE, documentation
# licences, package metadata and the Windows version resource. It never
# reads git history or runs a packaging tool.
#

# Audit repository files without traversing directory symlinks.
cmake_policy(SET CMP0009 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing legal metadata file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(assert_present text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${needle}'")
  endif()
endfunction()

function(assert_absent text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: unexpected '${needle}'")
  endif()
endfunction()

read_required("${PROJECT_ROOT}/LICENSE" license)
read_required("${PROJECT_ROOT}/android/LICENSE" android_license)
read_required("${PROJECT_ROOT}/docs/LICENSE" docs_license)
read_required("${PROJECT_ROOT}/tools/LICENSE" tools_license)
read_required("${PROJECT_ROOT}/NOTICE" notice)
read_required("${PROJECT_ROOT}/debian/copyright" debian_copyright)
read_required("${PROJECT_ROOT}/Win32/Resource.rc2" win_resource)
read_required("${PROJECT_ROOT}/docs/about/license.md" docs_about_license)
read_required("${PROJECT_ROOT}/docs/file-headers.md" docs_file_headers)
read_required("${PROJECT_ROOT}/build/CMakeLists.txt" build_cmake)
read_required("${PROJECT_ROOT}/debian/i2pd.install" debian_install)
read_required("${PROJECT_ROOT}/contrib/rpm/i2pd.spec" rpm_spec)
read_required("${PROJECT_ROOT}/contrib/rpm/i2pd-git.spec" rpm_git_spec)
read_required("${PROJECT_ROOT}/contrib/homebrew/Formula/openi2pd.rb" homebrew_formula)
read_required("${PROJECT_ROOT}/contrib/static/debian/i2pd.docs" static_docs)
read_required("${PROJECT_ROOT}/contrib/rpm/i2pd-git.spec" rpm_git_spec_license)
read_required("${PROJECT_ROOT}/contrib/static/i2pd.spec" static_spec)
read_required("${PROJECT_ROOT}/contrib/docker/Dockerfile" dockerfile)
read_required("${PROJECT_ROOT}/build/win_installer.iss" win_installer)

file(GLOB_RECURSE repository_files LIST_DIRECTORIES FALSE "${PROJECT_ROOT}/*")
foreach(repository_file IN LISTS repository_files)
  if(repository_file MATCHES "/\\.git/")
    continue()
  endif()
  get_filename_component(repository_filename "${repository_file}" NAME)
  if(repository_filename STREQUAL "CC-BY-SA-4.0"
      OR repository_filename STREQUAL "LICENSE.i2pd-docs-en")
    message(FATAL_ERROR
      "${repository_filename} must be absent from the repository")
  endif()
endforeach()

# Project licensors must agree across the code, Android copy and package
# metadata.
foreach(label IN ITEMS root android)
  if(label STREQUAL "root")
    set(file_text "${license}")
  else()
    set(file_text "${android_license}")
  endif()
  assert_present("${file_text}" "The PurpleI2P Project" "${label} licence upstream holder")
  assert_present("${file_text}" "David Uhden Collado" "${label} licence fork holder")
  assert_present("${file_text}" "Redistribution and use" "${label} licence family")
endforeach()
string(FIND "${license}" "SPDX-License-Identifier: BSD-3-Clause" root_spdx_position)
if(NOT root_spdx_position EQUAL -1)
  message(FATAL_ERROR "root licence must remain plain text without an SPDX line")
endif()
assert_present("${android_license}" "SPDX-License-Identifier: BSD-3-Clause" "Android SPDX")
assert_present("${tools_license}" "SPDX-License-Identifier: BSD-3-Clause" "tools SPDX")
assert_present("${tools_license}" "Neither the name of i2pd-reseed" "upstream tools licence holder text")
assert_absent("${tools_license}" "David Uhden Collado" "tools/LICENSE must stay the upstream notice")
assert_present("${build_cmake}" "RENAME LICENSE.i2pd-tools" "CMake tools licence rename")
assert_present("${docs_license}" "2013-2026, The PurpleI2P Project" "documentation upstream holder")
assert_present("${debian_copyright}" "The PurpleI2P Project" "Debian upstream holder")
assert_present("${debian_copyright}" "David Uhden Collado" "Debian fork holder")
assert_absent("${debian_copyright}" "CC-BY-SA-4.0" "Debian metadata must not retain the replaced CC license")
foreach(package_metadata IN ITEMS "${rpm_spec}" "${rpm_git_spec}" "${static_spec}" "${dockerfile}" "${homebrew_formula}")
  assert_present("${package_metadata}" "BSD-3-Clause" "package BSD license metadata")
  assert_absent("${package_metadata}" "CC-BY-SA-4.0" "package metadata must not retain the replaced CC license")
endforeach()
assert_present("${homebrew_formula}" "license \"BSD-3-Clause\"" "Homebrew formula SPDX license")

# The Windows resources are legal notices, not build details. Every
# executable resource script must carry the same company/product
# identity, executable metadata, licence holders and version macros.
assert_present("${win_resource}" "The PurpleI2P Project" "Windows LegalCopyright upstream holder")
assert_present("${win_resource}" "David Uhden Collado" "Windows LegalCopyright fork holder")
assert_present("${win_installer}" "The PurpleI2P Project" "Windows installer copyright upstream holder")
assert_present("${win_installer}" "David Uhden Collado" "Windows installer copyright fork holder")

set(windows_resource_specs
  "Resource.rc2|i2pd|i2pd.exe|openi2pd I2P router"
  "ResourceTui.rc2|i2pd-tui|i2pd-tui.exe|openi2pd terminal user interface"
  "ResourceMail.rc2|i2pd-mail|i2pd-mail.exe|openi2pd mail client"
  "ResourceIrc.rc2|i2pd-irc|i2pd-irc.exe|openi2pd IRC client")
foreach(spec IN LISTS windows_resource_specs)
  string(REPLACE "|" ";" fields "${spec}")
  list(GET fields 0 resource_name)
  list(GET fields 1 internal_name)
  list(GET fields 2 original_filename)
  list(GET fields 3 file_description)
  read_required("${PROJECT_ROOT}/Win32/${resource_name}" windows_resource)
  assert_present("${windows_resource}"
    "See the LICENSE file at the top of the project tree"
    "Windows ${resource_name} short LICENSE reference")
  assert_absent("${windows_resource}" "SPDX-License-Identifier"
    "Windows ${resource_name} must use the short LICENSE reference")
  if(resource_name STREQUAL "Resource.rc2")
    assert_present("${windows_resource}" "#include \"version.h\""
      "Windows ${resource_name} version.h include")
  else()
    assert_present("${windows_resource}" "#include \"../libi2pd/version.h\""
      "Windows ${resource_name} version.h include")
  endif()
  assert_present("${windows_resource}"
    "FILEVERSION I2PD_VERSION_MAJOR,I2PD_VERSION_MINOR,I2PD_VERSION_MICRO,I2PD_VERSION_PATCH"
    "Windows ${resource_name} file version macros")
  assert_present("${windows_resource}"
    "PRODUCTVERSION I2PD_VERSION_MAJOR,I2PD_VERSION_MINOR,I2PD_VERSION_MICRO,I2PD_VERSION_PATCH"
    "Windows ${resource_name} product version macros")
  assert_present("${windows_resource}" [=[VALUE "CompanyName", "openi2pd"]=]
    "Windows ${resource_name} company identity")
  assert_present("${windows_resource}" [=[VALUE "ProductName", "openi2pd"]=]
    "Windows ${resource_name} product identity")
  assert_present("${windows_resource}"
    "VALUE \"FileDescription\", \"${file_description}\""
    "Windows ${resource_name} file description")
  assert_present("${windows_resource}" "VALUE \"InternalName\", \"${internal_name}\""
    "Windows ${resource_name} internal name")
  assert_present("${windows_resource}"
    "VALUE \"OriginalFilename\", \"${original_filename}\""
    "Windows ${resource_name} original filename")
  assert_present("${windows_resource}" [=[VALUE "FileVersion", I2PD_VERSION]=]
    "Windows ${resource_name} file version string")
  assert_present("${windows_resource}" [=[VALUE "ProductVersion", I2PD_VERSION]=]
    "Windows ${resource_name} product version string")
  assert_present("${windows_resource}"
    [=[VALUE "LegalCopyright", "Copyright (C) 2013-2026, The PurpleI2P Project; Copyright (C) 2026, David Uhden Collado"]=]
    "Windows ${resource_name} full legal copyright")
  assert_present("${windows_resource}" [=[VALUE "Translation", 0x409, 1200]=]
    "Windows ${resource_name} English translation block")
endforeach()

# The notice inventory and project license scope must stay explicit.
foreach(needle IN ITEMS "BSD-3-Clause" "tools/LICENSE" "android/LICENSE"
    "docs/LICENSE" "debian/copyright")
  assert_present("${notice}" "${needle}" "NOTICE inventory")
endforeach()
assert_present("${notice}" "NineBlockIdenticonRenderer2" "NOTICE Identicon MIT provenance")
assert_present("${notice}" "Markus Friedl" "NOTICE RandomArt OpenSSH provenance")
assert_present("${docs_about_license}" "NOTICE" "documentation licence page NOTICE link")
assert_absent("${notice}" "CC-BY-SA-4.0" "NOTICE must not list CC-licensed project documentation")
assert_absent("${docs_about_license}" "CC-BY-SA-4.0" "documentation licence page must not list the replaced CC license")
foreach(document IN ITEMS "docs/file-headers.md" "docs/torrent/snark-compatibility.md")
  read_required("${PROJECT_ROOT}/${document}" document_license_text)
  assert_present("${document_license_text}" "SPDX-License-Identifier: BSD-3-Clause"
    "${document} BSD SPDX")
  assert_absent("${document_license_text}" "CC-BY-SA-4.0"
    "${document} must not retain the replaced CC license")
endforeach()

# Every install path must ship the notice, not only the Debian manifest.
assert_present("${build_cmake}" "NOTICE" "CMake notice install")
assert_present("${debian_install}" "NOTICE" "Debian notice install")
assert_present("${rpm_spec}" "%license" "RPM license directive")
assert_present("${rpm_spec}" "LICENSE" "RPM license file")
assert_present("${rpm_spec}" "NOTICE" "RPM notice file")
assert_present("${rpm_git_spec}" "%license" "RPM git license directive")
assert_present("${rpm_git_spec}" "LICENSE" "RPM git license file")
assert_present("${rpm_git_spec}" "NOTICE" "RPM git notice file")
assert_present("${static_docs}" "src/NOTICE" "static package notice")
assert_present("${static_docs}" "src/LICENSE" "static package licence")
assert_present("${static_spec}" "contrib/static/BUNDLED-NOTICES"
  "static RPM must install the bundled third-party notice inventory")
assert_present("${static_spec}" "%license %{_licensedir}/i2pd/BUNDLED-NOTICES"
  "static RPM bundled notices must be marked as license")
assert_present("${rpm_git_spec_license}" "tools/LICENSE" "RPM tools licence source")
assert_present("${rpm_git_spec_license}" "%{_licensedir}/%{name}-tools/LICENSE"
  "RPM tools licence install path")
assert_absent("${build_cmake}" "docs/CC-BY-SA-4.0" "CMake must not install a standalone CC notice")
assert_absent("${static_docs}" "CC-BY-SA-4.0" "static package must not ship a CC notice")
assert_absent("${rpm_git_spec_license}" "CC-BY-SA-4.0" "RPM metadata must not retain the replaced CC license")

foreach(document IN ITEMS "docs/file-headers.md" "docs/torrent/snark-compatibility.md")
  if(NOT EXISTS "${PROJECT_ROOT}/${document}")
    message(FATAL_ERROR "BSD documentation file is missing: ${document}")
  endif()
endforeach()

# docs/file-headers.md is the documented exception inventory for formats
# that cannot carry a comment header. Use it to enforce the short LICENSE
# reference across maintained first-party source and configuration files
# and to reject duplicated project copyright/SPDX boilerplate. The
# checked-in javac-generated JNI header keeps its upstream/fork notice
# alongside the short project header.
assert_present("${docs_file_headers}" "| File | Reason for external header |"
  "docs/file-headers.md inventory table")
string(REGEX MATCHALL "[|][ \t]*`[^`]+`[ \t]*[|]"
  _header_exception_rows "${docs_file_headers}")
set(_documented_header_exceptions "")
foreach(_row IN LISTS _header_exception_rows)
  string(REGEX REPLACE "^[|][ \t]*`([^`]+)`[ \t]*[|].*$" "\\1" _exception "${_row}")
  list(APPEND _documented_header_exceptions "${_exception}")
endforeach()
list(REMOVE_DUPLICATES _documented_header_exceptions)
list(LENGTH _documented_header_exceptions _header_exception_count)
if(_header_exception_count LESS 10)
  message(FATAL_ERROR "docs/file-headers.md exception table could not be parsed")
endif()
list(FIND _documented_header_exceptions "LICENSE" _license_exception_index)
if(_license_exception_index EQUAL -1)
  message(FATAL_ERROR "docs/file-headers.md must document the LICENSE exception")
endif()
set(_header_scan_roots
  libi2pd libi2pd_client privsep daemon tui tools i18n tests scripts build
  android/app/src android/tools Win32 contrib debian .github man)
set(_header_scan_patterns
  "*.c" "*.cc" "*.cpp" "*.h" "*.hpp" "*.java" "*.aidl" "*.pl" "*.pm"
  "*.t" "*.sh" "*.cmake" "*.xml" "*.gradle" "*.yml" "*.yaml" "*.js"
  "*.css" "*.html" "*.pro" "*.rc" "*.rc2" "*.iss" "*.service" "*.conf"
  "*.mk" "*.spec" "*.1" "Makefile" "CMakeLists.txt" "PKGBUILD" "Dockerfile"
  "*.scm" "*.openrc" "*.install" "*.rules" "*.logrotate")
set(_header_source_files "")
foreach(_root IN LISTS _header_scan_roots)
  if(NOT IS_DIRECTORY "${PROJECT_ROOT}/${_root}")
    continue()
  endif()
  foreach(_pattern IN LISTS _header_scan_patterns)
    file(GLOB_RECURSE _matches LIST_DIRECTORIES false
      RELATIVE "${PROJECT_ROOT}" "${PROJECT_ROOT}/${_root}/${_pattern}")
    list(APPEND _header_source_files ${_matches})
  endforeach()
endforeach()
list(REMOVE_DUPLICATES _header_source_files)
list(SORT _header_source_files)
set(_header_checked 0)
foreach(_file IN LISTS _header_source_files)
  list(FIND _documented_header_exceptions "${_file}" _exception_index)
  if(NOT _exception_index EQUAL -1)
    continue()
  endif()
  file(READ "${PROJECT_ROOT}/${_file}" _source_prefix LIMIT 1024)
  string(FIND "${_source_prefix}"
    "See the LICENSE file at the top of the project tree" _license_reference)
  if(_license_reference EQUAL -1)
    message(FATAL_ERROR
      "${_file}: missing short LICENSE file header reference documented in docs/file-headers.md")
  endif()
  if(NOT _file STREQUAL
      "android/app/src/main/cpp/dev_uhden_i2pd_router_I2PD_JNI.h")
    string(REGEX MATCH "SPDX-License-Identifier|Copyright \\(c\\)"
      _duplicate_notice "${_source_prefix}")
    if(_duplicate_notice)
      message(FATAL_ERROR
        "${_file}: duplicated project copyright/SPDX boilerplate; use the short LICENSE reference")
    endif()
  endif()
  math(EXPR _header_checked "${_header_checked} + 1")
endforeach()
if(_header_checked LESS 100)
  message(FATAL_ERROR
    "source header scan checked too few first-party files (${_header_checked})")
endif()

message(STATUS "legal-metadata-static: licence, notice and package metadata agree")

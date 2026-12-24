# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: i2pdConfig.
#
# Installed package configuration that re-finds libi2pd's Boost,
# OpenSSL, Threads and zlib dependencies and loads the exported targets.
# The configure_package_config_file substitutions keep the prefix
# relocatable and handle multiarch LIBDIR/INCLUDEDIR layouts.
#

@PACKAGE_INIT@

# Match the project's dependency discovery policy inside this package
# include, without changing the consumer's surrounding policy scope.
if(POLICY CMP0144)
  cmake_policy(SET CMP0144 NEW)
endif()
if(POLICY CMP0167)
  cmake_policy(SET CMP0167 NEW)
endif()

include(CMakeFindDependencyMacro)
# Resolve dependency targets before importing their names through the
# exported link interfaces. Component lists below describe the producer
# build; they are not additional components requested by this consumer.
find_dependency(Threads)
set(_i2pd_boost_optional_components "@I2PD_BOOST_OPTIONAL_COMPONENTS@")
if(_i2pd_boost_optional_components)
  find_dependency(Boost @I2PD_BOOST_MIN_VERSION@
    COMPONENTS @I2PD_BOOST_COMPONENTS@
    OPTIONAL_COMPONENTS ${_i2pd_boost_optional_components})
else()
  find_dependency(Boost @I2PD_BOOST_MIN_VERSION@
    COMPONENTS @I2PD_BOOST_COMPONENTS@)
endif()
unset(_i2pd_boost_optional_components)
find_dependency(OpenSSL COMPONENTS Crypto SSL)

# Verify that the consumer resolved the same OpenSSL/LibreSSL backend
# and version floor that built this package. FindOpenSSL reports
# LibreSSL as 2.0.0, so read the selected opensslv.h directly, as the
# producer does. Do not search a different include prefix: headers and
# libraries must come from one install.
set(_i2pd_expected_openssl_kind "@I2PD_OPENSSL_KIND@")
set(_i2pd_expected_openssl_version "@I2PD_OPENSSL_VERSION@")
set(_i2pd_openssl_kind "")
set(_i2pd_openssl_version "")
if(NOT OPENSSL_INCLUDE_DIR)
  set(i2pd_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "OpenSSL headers were not reported by FindOpenSSL; set OPENSSL_ROOT_DIR consistently")
  return()
endif()
set(_i2pd_opensslv_path "${OPENSSL_INCLUDE_DIR}/openssl/opensslv.h")
if(NOT EXISTS "${_i2pd_opensslv_path}")
  set(i2pd_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "OpenSSL headers were not found at OPENSSL_INCLUDE_DIR='${OPENSSL_INCLUDE_DIR}'. Refusing to search another prefix; set OPENSSL_ROOT_DIR consistently.")
  return()
endif()
file(READ "${_i2pd_opensslv_path}" _i2pd_opensslv_text)
string(REGEX MATCH "LIBRESSL_VERSION_TEXT[ \t]+\"LibreSSL[ \t]+([0-9]+\\.[0-9]+(\\.[0-9]+)?)\""
  _i2pd_libressl_match "${_i2pd_opensslv_text}")
if(CMAKE_MATCH_1)
  set(_i2pd_openssl_kind "LibreSSL")
  set(_i2pd_openssl_version "${CMAKE_MATCH_1}")
else()
  string(REGEX MATCH "OPENSSL_VERSION_STR[ \t]+\"([0-9]+\\.[0-9]+\\.[0-9]+)\""
    _i2pd_openssl_str_match "${_i2pd_opensslv_text}")
  if(CMAKE_MATCH_1)
    set(_i2pd_openssl_version "${CMAKE_MATCH_1}")
  else()
    string(REGEX MATCH "OPENSSL_VERSION_TEXT[ \t]+\"OpenSSL[ \t]+([0-9]+\\.[0-9]+\\.[0-9]+)"
      _i2pd_openssl_text_match "${_i2pd_opensslv_text}")
    if(CMAKE_MATCH_1)
      set(_i2pd_openssl_version "${CMAKE_MATCH_1}")
    endif()
  endif()
  if(_i2pd_openssl_version)
    set(_i2pd_openssl_kind "OpenSSL")
  endif()
endif()
if(NOT _i2pd_openssl_kind)
  set(i2pd_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "Unable to determine OpenSSL/LibreSSL version from '${_i2pd_opensslv_path}'")
  return()
endif()
if(NOT _i2pd_openssl_kind STREQUAL _i2pd_expected_openssl_kind)
  set(i2pd_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "This i2pd package was built with @I2PD_OPENSSL_KIND@ @I2PD_OPENSSL_VERSION@, but the consumer selected ${_i2pd_openssl_kind} ${_i2pd_openssl_version}")
  return()
endif()
if(_i2pd_openssl_kind STREQUAL "LibreSSL")
  if(_i2pd_openssl_version VERSION_LESS 4.0)
    set(i2pd_FOUND FALSE)
    set(i2pd_NOT_FOUND_MESSAGE
      "LibreSSL 4.0 or newer is required (found LibreSSL ${_i2pd_openssl_version})")
    return()
  endif()
elseif(_i2pd_openssl_version VERSION_LESS 3.0.2)
  set(i2pd_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "OpenSSL 3.0.2 or newer is required (found ${_i2pd_openssl_version})")
  return()
endif()
unset(_i2pd_expected_openssl_kind)
unset(_i2pd_expected_openssl_version)
unset(_i2pd_openssl_kind)
unset(_i2pd_openssl_version)
unset(_i2pd_opensslv_path)
unset(_i2pd_opensslv_text)
unset(_i2pd_libressl_match)
unset(_i2pd_openssl_str_match)
unset(_i2pd_openssl_text_match)
find_dependency(ZLIB 1.2.11)

include("${CMAKE_CURRENT_LIST_DIR}/i2pd-targets.cmake")

# The install components are Runtime, Tui, Libraries, Development,
# Tools, Documentation and Service, plus the optional Security component
# when I2PD_INSTALL_APPARMOR installs the Linux profile. Only
# Libraries+Development provide a CMake package; report the other names
# as unsupported instead of pretending that a partially installed tree
# can satisfy them.
set(i2pd_Libraries_FOUND TRUE)
set(i2pd_Development_FOUND TRUE)

foreach(_i2pd_include libi2pd libi2pdclient libi2pdlang)
  if(EXISTS "@PACKAGE_CMAKE_INSTALL_INCLUDEDIR@/${_i2pd_include}")
    set(${_i2pd_include}_INCLUDE_DIR "@PACKAGE_CMAKE_INSTALL_INCLUDEDIR@/${_i2pd_include}")
  endif()
endforeach()
if(NOT libi2pd_INCLUDE_DIR OR NOT libi2pdclient_INCLUDE_DIR OR NOT libi2pdlang_INCLUDE_DIR)
  # A copied or partial package config may outlive its installed
  # headers. Record missing Development content instead of aborting
  # immediately. Any explicit Development request makes the package
  # unavailable here, including one listed as an optional component.
  # No-component discovery does not prove that a later consumer can
  # compile against this tree.
  set(i2pd_Development_FOUND FALSE)
  set(i2pd_NOT_FOUND_MESSAGE
    "The i2pd Development component is not installed under @PACKAGE_CMAKE_INSTALL_INCLUDEDIR@")
  list(FIND i2pd_FIND_COMPONENTS Development _i2pd_development_index)
  if(NOT _i2pd_development_index EQUAL -1)
    set(i2pd_FOUND FALSE)
  endif()
else()
  set(libi2pd_INCLUDE_DIRS "${libi2pd_INCLUDE_DIR};${libi2pdclient_INCLUDE_DIR};${libi2pdlang_INCLUDE_DIR}")
endif()

set(libi2pd_LIBRARIES i2pd::libi2pd)
set(libi2pdclient_LIBRARIES i2pd::libi2pdclient)
set(libi2pdlang_LIBRARIES i2pd::libi2pdlang)

check_required_components(i2pd)

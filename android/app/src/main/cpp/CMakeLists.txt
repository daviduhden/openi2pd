# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: CMakeLists.txt.
#
# Android CMake wrapper that enables the in-process JNI build with
# Torrents and UPnP while disabling host binaries, libraries, tools, TUI
# and tests.
#

# Android app entry point. The router itself is built by the main CMake
# graph. Gradle also selects I2PD_BUILD_IRC for the separate isolated
# session library. Neither JNI target builds the Unix terminal client.
cmake_minimum_required(VERSION 3.24)
project(OpenI2PdAndroid LANGUAGES C CXX)

# The router service loads the JNI library in the app process. The SAF
# broker loads the same library in a separate process under the app
# UID. Android uses Binder for that broker and excludes the native
# i2pd_privsep target.
set(I2PD_BUILD_JNI ON CACHE BOOL "" FORCE)
set(WITH_BINARY OFF CACHE BOOL "" FORCE)
set(WITH_LIBRARY OFF CACHE BOOL "" FORCE)
set(I2PD_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(I2PD_BUILD_TUI OFF CACHE BOOL "" FORCE)
set(WITH_TORRENTS ON CACHE BOOL "" FORCE)
# UPnP is part of the Android product: it is enabled by default in the
# bundled configuration and backed by MiniUPnPc from the Android vcpkg
# manifest. Keep the daemon/UPnP.cpp and daemon/Daemon.cpp sources in
# the JNI target so this is a real feature rather than a
# configuration-only default.
set(WITH_UPNP ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

# The NDK toolchain restricts find_path/find_library/find_package to the
# sysroot by default. vcpkg prefixes (Boost, OpenSSL, zlib, MiniUPnPc)
# live outside it, so use the same BOTH modes as the manual native CI
# build. Keep the sysroot first in the search order.
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

# Gradle configures a separate CMake tree per ABI with the same
# argument list. Keep the other architecture out of package lookup.
# Local single-ABI builds may still supply a conventional prefix.
if(DEFINED I2PD_ANDROID_ARM64_PREFIX OR DEFINED I2PD_ANDROID_X64_PREFIX)
  if(DEFINED I2PD_ANDROID_ARM64_PREFIX AND DEFINED I2PD_ANDROID_X64_PREFIX)
    file(REAL_PATH "${I2PD_ANDROID_ARM64_PREFIX}" _i2pd_arm64_root)
    file(REAL_PATH "${I2PD_ANDROID_X64_PREFIX}" _i2pd_x64_root)
    if(_i2pd_arm64_root STREQUAL _i2pd_x64_root)
      message(FATAL_ERROR "Android ABIs require distinct dependency roots")
    endif()
  endif()
  if(ANDROID_ABI STREQUAL "arm64-v8a")
    set(_i2pd_prefix "${I2PD_ANDROID_ARM64_PREFIX}")
  elseif(ANDROID_ABI STREQUAL "x86_64")
    set(_i2pd_prefix "${I2PD_ANDROID_X64_PREFIX}")
  else()
    message(FATAL_ERROR "No dependency prefix mapping for this Android ABI")
  endif()
  if(NOT IS_ABSOLUTE "${_i2pd_prefix}" OR
     NOT IS_DIRECTORY "${_i2pd_prefix}/include" OR
     NOT IS_DIRECTORY "${_i2pd_prefix}/lib")
    message(FATAL_ERROR "Missing dependency prefix for ${ANDROID_ABI}")
  endif()
  list(PREPEND CMAKE_PREFIX_PATH "${_i2pd_prefix}")
  if(NOT DEFINED BOOST_ROOT)
    set(BOOST_ROOT "${_i2pd_prefix}")
  endif()
  if(NOT DEFINED OPENSSL_ROOT_DIR)
    set(OPENSSL_ROOT_DIR "${_i2pd_prefix}")
  endif()
endif()

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../../../../build"
  "${CMAKE_BINARY_DIR}/i2pd")

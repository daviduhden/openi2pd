# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Additional protections are target- and toolchain-specific. Keep
# imported targets, library consumers and the base OpenBSD flags intact.
include(CMakePushCheckState)
include(CheckCXXCompilerFlag)
include(CheckLinkerFlag)
include(CheckPIESupported)
include(CheckCXXSourceCompiles)

function(i2pd_optional_protection target kind key option)
  cmake_push_check_state(RESET)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  # A build directory can survive an SDK update or a cross-compiler
  # change. Never apply the old result to a new link.
  set(answer "I2PD_PROTECTION_${key}")
  unset(${answer})
  unset(${answer} CACHE)
  if(kind STREQUAL "COMPILE")
    # Clang may accept an option but warn that this target ignores it.
    set(CMAKE_REQUIRED_FLAGS "-Werror")
    check_cxx_compiler_flag("${option}" ${answer})
    if(${answer})
      target_compile_options(${target} INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:${option}>")
    endif()
  elseif(kind STREQUAL "LINK")
    # CheckLinkerFlag replaces CMAKE_REQUIRED_LINK_OPTIONS. Supply the
    # warning policy as part of the probe, never the production link.
    set(probe_options "${option}")
    if(MSVC)
      list(APPEND probe_options /WX)
    else()
      # GNU ld accepts unknown -z flags with a warning.
      list(APPEND probe_options "LINKER:--fatal-warnings")
    endif()
    check_linker_flag(CXX "${probe_options}" ${answer})
    if(${answer})
      target_link_options(${target} INTERFACE "${option}")
    endif()
  else()
    message(FATAL_ERROR "Unknown hardening option type: ${kind}")
  endif()
  if(NOT ${answer})
    message(STATUS "Optional protection unavailable: ${option}")
  endif()
  cmake_pop_check_state()
endfunction()

function(i2pd_extend_hardening target)
  if(NOT WITH_HARDENING)
    return()
  endif()
  if(MSVC)
    # This flag marks compatible PE images. The host decides whether to
    # actually enforce shadow stacks. Keep ARM builds on the base policy.
    if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^(X86|x64)$")
      i2pd_optional_protection(${target} LINK CETCOMPAT /CETCOMPAT)
    endif()
    return()
  endif()

  # Preserve stronger distribution flags and avoid an unoptimized
  # _FORTIFY_SOURCE redefinition in Debug configurations.
  set(header "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HardenedHeaders.h")
  target_compile_options(${target} INTERFACE
    "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include \"${header}\">")
  if(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
      i2pd_optional_protection(${target} LINK HIGH_ENTROPY "LINKER:--high-entropy-va")
    endif()
    return()
  endif()

  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    i2pd_optional_protection(${target} COMPILE STACK_CLASH -fstack-clash-protection)
    i2pd_optional_protection(${target} COMPILE INIT_LOCALS -ftrivial-auto-var-init=zero)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|i[3-6]86)$")
      i2pd_optional_protection(${target} COMPILE CF_PROTECTION -fcf-protection=full)
    endif()
  endif()
  if((ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a") OR
      (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$"))
    i2pd_optional_protection(${target} COMPILE ARM_BRANCH -mbranch-protection=standard)
  endif()
  if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|NetBSD)$")
    i2pd_optional_protection(${target} LINK NO_EXEC_STACK "LINKER:-z,noexecstack")
  endif()
  if(NOT WITH_STATIC AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|FreeBSD|NetBSD)$")
    cmake_push_check_state(RESET)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    # CheckPIESupported tests DEFINED before linking. Clear both the
    # ordinary and cached values, including any toolchain defaults.
    foreach(result IN ITEMS CMAKE_CXX_LINK_PIE_SUPPORTED CMAKE_CXX_LINK_NO_PIE_SUPPORTED)
      unset(${result})
      unset(${result} CACHE)
    endforeach()
    check_pie_supported(LANGUAGES CXX OUTPUT_VARIABLE diagnostic)
    # The generator reads these at directory scope, after this function
    # returns. Do not let a stale normal variable hide the new cache entry.
    set(CMAKE_CXX_LINK_PIE_SUPPORTED "${CMAKE_CXX_LINK_PIE_SUPPORTED}" PARENT_SCOPE)
    set(CMAKE_CXX_LINK_NO_PIE_SUPPORTED "${CMAKE_CXX_LINK_NO_PIE_SUPPORTED}" PARENT_SCOPE)
    if(CMAKE_CXX_LINK_PIE_SUPPORTED)
      # Only in-tree targets consume this interface. The standard
      # POSITION_INDEPENDENT_CODE property selects PIC or PIE by type.
      set_property(TARGET ${target} PROPERTY INTERFACE_POSITION_INDEPENDENT_CODE ON)
      # An explicit OFF default would initialize each executable with
      # a property that conflicts with the hardening interface.
      if(DEFINED CMAKE_POSITION_INDEPENDENT_CODE AND NOT CMAKE_POSITION_INDEPENDENT_CODE)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON PARENT_SCOPE)
      endif()
    else()
      message(WARNING "Cannot add PIE through this toolchain: ${diagnostic}")
    endif()
    cmake_pop_check_state()
  endif()
endfunction()

# A compiler accepting the option is not sufficient. Require a link
# against the standalone runtime's public interface, without running it.
function(i2pd_check_leak_sanitizer)
  if(NOT WITH_LEAKSANITIZER)
    return()
  endif()
  if(WIN32 OR ANDROID OR WITH_STATIC OR WITH_ADDRSANITIZER OR WITH_THREADSANITIZER OR WITH_UNDEFSANITIZER)
    message(FATAL_ERROR "Standalone LeakSanitizer requires a separate dynamic Unix desktop build")
  endif()
  cmake_push_check_state(RESET)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
  set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=leak)
  unset(I2PD_HAVE_STANDALONE_LSAN)
  unset(I2PD_HAVE_STANDALONE_LSAN CACHE)
  check_cxx_source_compiles([=[
    #include <sanitizer/lsan_interface.h>
    int main() { return __lsan_do_recoverable_leak_check(); }
  ]=] I2PD_HAVE_STANDALONE_LSAN)
  cmake_pop_check_state()
  if(NOT I2PD_HAVE_STANDALONE_LSAN)
    message(FATAL_ERROR "Standalone LeakSanitizer failed to link for this target")
  endif()
endfunction()

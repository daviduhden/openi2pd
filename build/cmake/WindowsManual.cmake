# See the LICENSE file at the top of the project tree for copyright and
# license details.

function(i2pd_add_windows_manual version output)
  if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR "Microsoft HTML Help Workshop requires a Windows build host")
  endif()

  find_package(Perl REQUIRED)
  find_program(I2PD_MANDOC NAMES mandoc REQUIRED)
  find_program(I2PD_HHC NAMES hhc HINTS
    "$ENV{ProgramFiles}/HTML Help Workshop"
    "$ENV{ProgramFiles\(x86\)}/HTML Help Workshop" REQUIRED)
  find_program(I2PD_7ZIP NAMES 7z 7zz HINTS "$ENV{ProgramFiles}/7-Zip" REQUIRED)

  set(manual_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../man")
  set(generator "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../windows-manual.pl")
  set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/windows-manual")
  set(chm "${output_dir}/openi2pd.chm")
  # Explicit manual-page inventory. Configure-time discovery is
  # forbidden because a new or removed page must change the dependency
  # graph and the generated input manifest; the static build-system
  # contract compares this list with the checked-in man/ tree.
  set(I2PD_WINDOWS_MANUAL_PAGES
    autoconf_i2pd.1
    b33address.1
    b33offlinekeys.1
    famtool.1
    i2pbase64.1
    i2pd.1
    i2pd-irc.1
    i2pd-mail.1
    i2pd-tui.1
    i2pdctl.1
    keygen.1
    keyinfo.1
    offlinekeys.1
    openi2pd-tools.1
    regaddr.1
    regaddr_3ld.1
    regaddralias.1
    routerinfo.1
    vain.1
    verifyhost.1
    x25519.1
  )
  set(manuals "")
  foreach(_i2pd_manual_page IN LISTS I2PD_WINDOWS_MANUAL_PAGES)
    set(_i2pd_manual_path "${manual_root}/${_i2pd_manual_page}")
    if(NOT EXISTS "${_i2pd_manual_path}"
        OR IS_DIRECTORY "${_i2pd_manual_path}"
        OR IS_SYMLINK "${_i2pd_manual_path}")
      message(FATAL_ERROR
        "Windows manual page is missing or not a regular file: ${_i2pd_manual_path}")
    endif()
    list(APPEND manuals "${_i2pd_manual_path}")
  endforeach()
  # A removed page changes the inventory even when all remaining input
  # timestamps predate the CHM.
  set(inventory "${CMAKE_CURRENT_BINARY_DIR}/windows-manual-inputs.txt")
  string(REPLACE ";" "\n" inventory_content "${manuals}")
  file(GENERATE OUTPUT "${inventory}" CONTENT "${inventory_content}\n")
  add_custom_command(OUTPUT "${chm}"
    COMMAND "${PERL_EXECUTABLE}" "${generator}" "${manual_root}"
      "${version}" "${output_dir}" "${I2PD_MANDOC}" "${I2PD_HHC}" "${I2PD_7ZIP}"
    DEPENDS "${generator}" "${manuals}" "${inventory}" "${manual_root}/../libi2pd/version.h"
      "${I2PD_MANDOC}" "${I2PD_HHC}" "${I2PD_7ZIP}"
    COMMENT "Rendering and verifying the openi2pd Windows manual"
    VERBATIM)
  add_custom_target(windows-manual ALL DEPENDS "${chm}")
  set("${output}" "${chm}" PARENT_SCOPE)
endfunction()

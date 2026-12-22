# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: test tools hardening.
#
# Focused deterministic CLI regressions for the tool hardening changes:
# offline-key input refusal, 32-bit expiry overflow, output-path
# collisions, operand non-echo and canonical signature encoding. It runs
# only in the manual CTest job and never starts a network or long
# search.

include("${CMAKE_CURRENT_LIST_DIR}/../../build/cmake/SanitizerReports.cmake")
cmake_policy(SET CMP0012 NEW)

if(NOT DEFINED TOOLS_DIR)
  message(FATAL_ERROR "TOOLS_DIR is required")
endif()
if(NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "WORK_DIR is required")
endif()

set(EXE "${CMAKE_EXECUTABLE_SUFFIX}")
set(WORK "${WORK_DIR}/tools-hardening")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
if(UNIX)
  file(CHMOD "${WORK}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

function(fail message_text)
  file(REMOVE_RECURSE "${WORK}")
  message(FATAL_ERROR "${message_text}")
endfunction()

function(run_expect name expected_code)
  execute_process(
    COMMAND "${TOOLS_DIR}/${name}${EXE}" ${ARGN}
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    TIMEOUT 30)
  i2pd_require_clean_stderr(error)
  if(NOT "${result}" MATCHES "^-?[0-9]+$")
    fail("${name} did not exit normally (${result}):\n${output}${error}")
  endif()
  if(NOT "${result}" EQUAL ${expected_code})
    fail("${name} exited ${result}, expected ${expected_code}:\nstdout:\n${output}\nstderr:\n${error}")
  endif()
  set(LAST_OUT "${output}" PARENT_SCOPE)
  set(LAST_ERR "${error}" PARENT_SCOPE)
endfunction()

function(expect_contains text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: missing '${needle}' in:\n${text}")
  endif()
endfunction()

function(expect_lacks text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    fail("${description}: unexpectedly contains '${needle}' in:\n${text}")
  endif()
endfunction()

function(expect_empty text description)
  if(NOT "${text}" STREQUAL "")
    fail("${description}: expected empty, got:\n${text}")
  endif()
endfunction()

# --------------------------------------------------------------------
# offlinekeys: an already-offline key file cannot be chained and must
# not be rewritten as if a new batch had been created.
# --------------------------------------------------------------------
run_expect(keygen 0 keys.dat EDDSA-SHA512-ED25519)
run_expect(offlinekeys 0 offline.dat keys.dat EDDSA-SHA512-ED25519 30)
file(SHA256 "${WORK}/offline.dat" offline_hash)
run_expect(offlinekeys 4 rejected.dat offline.dat EDDSA-SHA512-ED25519 30)
expect_empty("${LAST_OUT}" "offlinekeys offline input stdout")
expect_contains("${LAST_ERR}" "holds offline keys" "offlinekeys offline input diagnostic")
if(EXISTS "${WORK}/rejected.dat")
  fail("offlinekeys created output for an offline input")
endif()
file(SHA256 "${WORK}/offline.dat" offline_hash_after)
if(NOT "${offline_hash}" STREQUAL "${offline_hash_after}")
  fail("offlinekeys modified its offline input")
endif()

# --------------------------------------------------------------------
# b33offlinekeys: a batch whose expiry overflows the 32-bit timestamp
# field is refused instead of silently wrapping.
# --------------------------------------------------------------------
run_expect(b33offlinekeys 6 overflow.dat keys.dat 65535)
expect_empty("${LAST_OUT}" "b33offlinekeys overflow stdout")
expect_contains("${LAST_ERR}" "expiry range" "b33offlinekeys overflow diagnostic")
if(EXISTS "${WORK}/overflow.dat")
  fail("b33offlinekeys wrote an overflowing batch")
endif()

# --------------------------------------------------------------------
# famtool: outputs must not collide with inputs or each other.
# --------------------------------------------------------------------
file(SHA256 "${WORK}/keys.dat" keys_hash)
run_expect(famtool 1 -g -n fam -c keys.dat -k keys.dat)
expect_empty("${LAST_OUT}" "famtool same key/cert stdout")
expect_contains("${LAST_ERR}" "refusing" "famtool same key/cert diagnostic")
file(SHA256 "${WORK}/keys.dat" keys_hash_after)
if(NOT "${keys_hash}" STREQUAL "${keys_hash_after}")
  fail("famtool overwrote a colliding key/certificate path")
endif()

run_expect(famtool 1 -s -n fam -k fam.pem -i same.info -f same.info)
expect_empty("${LAST_OUT}" "famtool same router key/info stdout")
expect_contains("${LAST_ERR}" "refusing to overwrite the router keys file" "famtool same router key/info diagnostic")
if(EXISTS "${WORK}/same.info")
  fail("famtool created a colliding router info output")
endif()

run_expect(famtool 1 -s -n fam -k fam.pem -i router.keys -f fam.pem)
expect_empty("${LAST_OUT}" "famtool info over family key stdout")
expect_contains("${LAST_ERR}" "refusing to overwrite the family private key file" "famtool info/family key diagnostic")
if(EXISTS "${WORK}/fam.pem")
  fail("famtool created a colliding family key output")
endif()

run_expect(famtool 1 -g -n fam -c fam.crt -k fam.pem -s -i fam.pem -f router.info)
expect_empty("${LAST_OUT}" "famtool generated key over router keys stdout")
expect_contains("${LAST_ERR}" "refusing to overwrite the router keys file" "famtool generated key/router keys diagnostic")

run_expect(famtool 1 -v -g -n fam -c "${WORK}/missing-fam-dir/fam.crt" -k "${WORK}/fam2.pem")
expect_empty("${LAST_OUT}" "famtool verbose failure stdout")
expect_contains("${LAST_ERR}" "cannot write family key/certificate" "famtool verbose failure diagnostic")

# --------------------------------------------------------------------
# CLI operand non-echo and strict option surfaces.
# --------------------------------------------------------------------
run_expect(b33address 1 --help extra)
expect_empty("${LAST_OUT}" "b33address help with extra stdout")
expect_contains("${LAST_ERR}" "Usage: b33address" "b33address help with extra diagnostic")

run_expect(keyinfo 2 keys.dat secret-extra)
expect_empty("${LAST_OUT}" "keyinfo extra operand stdout")
expect_contains("${LAST_ERR}" "unexpected extra argument" "keyinfo extra operand diagnostic")
expect_lacks("${LAST_ERR}" "secret-extra" "keyinfo extra operand echo")

run_expect(x25519 1 secret-option)
expect_empty("${LAST_OUT}" "x25519 unknown option stdout")
expect_contains("${LAST_ERR}" "Unknown option" "x25519 unknown option diagnostic")
expect_lacks("${LAST_ERR}" "secret-option" "x25519 unknown option echo")

run_expect(routerinfo 1 --firewall=secret-backend)
expect_empty("${LAST_OUT}" "routerinfo unknown backend stdout")
expect_contains("${LAST_ERR}" "unknown firewall backend" "routerinfo unknown backend diagnostic")
expect_lacks("${LAST_ERR}" "secret-backend" "routerinfo unknown backend echo")

run_expect(vain 1 aa bb)
expect_empty("${LAST_OUT}" "vain extra operand stdout")
expect_contains("${LAST_ERR}" "expects exactly one pattern" "vain extra operand diagnostic")

# --------------------------------------------------------------------
# regaddr_3ld: an embedded NUL in a step record is rejected before any
# signing or output.
# --------------------------------------------------------------------
run_expect(keygen 0 sub.keys EDDSA-SHA512-ED25519)
run_expect(keygen 0 old.keys EDDSA-SHA512-ED25519)
run_expect(regaddr_3ld 0 step1 sub.keys sub.example.i2p)
string(STRIP "${LAST_OUT}" step1)
file(WRITE "${WORK}/step1.txt" "${step1}")
file(WRITE "${WORK}/zero.b64" "AA==")
execute_process(
  COMMAND "${TOOLS_DIR}/i2pbase64${EXE}" -d zero.b64
  WORKING_DIRECTORY "${WORK}"
  RESULT_VARIABLE nul_result
  OUTPUT_FILE "${WORK}/zero.bin"
  ERROR_VARIABLE nul_error
  TIMEOUT 30)
i2pd_require_clean_stderr(nul_error)
if(NOT "${nul_result}" STREQUAL "0" OR NOT EXISTS "${WORK}/zero.bin")
  fail("could not create the NUL fixture")
endif()
file(SIZE "${WORK}/zero.bin" nul_size)
if(NOT nul_size EQUAL 1)
  fail("NUL fixture is ${nul_size} bytes, expected 1")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E cat step1.txt zero.bin
  WORKING_DIRECTORY "${WORK}"
  OUTPUT_FILE "${WORK}/step1-nul.txt"
  RESULT_VARIABLE concat_result
  ERROR_VARIABLE concat_error
  TIMEOUT 30)
i2pd_require_clean_stderr(concat_error)
if(NOT "${concat_result}" STREQUAL "0" OR NOT EXISTS "${WORK}/step1-nul.txt")
  fail("could not assemble the NUL step fixture")
endif()
run_expect(regaddr_3ld 2 step2 step1-nul.txt old.keys example.i2p)
expect_empty("${LAST_OUT}" "regaddr_3ld NUL step stdout")
expect_contains("${LAST_ERR}" "Failed to read step1 output or keyfile" "regaddr_3ld NUL step diagnostic")

# --------------------------------------------------------------------
# verifyhost: a non-canonical signature encoding that decodes to the
# same bytes is rejected.
# --------------------------------------------------------------------
run_expect(regaddr 0 old.keys example.i2p)
string(STRIP "${LAST_OUT}" record)
string(FIND "${record}" "#!sig=" sig_pos)
if(sig_pos EQUAL -1)
  fail("regaddr record has no signature marker: ${record}")
endif()
string(LENGTH "${record}" record_len)
if(record_len LESS 3)
  fail("regaddr record is too short")
endif()
math(EXPR last_data_index "${record_len} - 3")
string(SUBSTRING "${record}" ${last_data_index} 1 old_char)
set(alphabet "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-~")
string(FIND "${alphabet}" "${old_char}" old_value)
if(old_value LESS 0)
  fail("could not map the signature character '${old_char}'")
endif()
math(EXPR block "${old_value} / 16")
math(EXPR offset "${old_value} % 16")
if(offset EQUAL 15)
  set(new_offset 14)
else()
  math(EXPR new_offset "${offset} + 1")
endif()
math(EXPR new_value "${block} * 16 + ${new_offset}")
string(SUBSTRING "${alphabet}" ${new_value} 1 new_char)
if("${new_char}" STREQUAL "${old_char}")
  fail("could not construct a non-canonical signature character")
endif()
string(SUBSTRING "${record}" 0 ${last_data_index} record_prefix)
math(EXPR suffix_index "${last_data_index} + 1")
math(EXPR suffix_length "${record_len} - ${suffix_index}")
string(SUBSTRING "${record}" ${suffix_index} ${suffix_length} record_suffix)
set(noncanonical "${record_prefix}${new_char}${record_suffix}")
run_expect(verifyhost 0 "${record}")
expect_contains("${LAST_OUT}" "Valid destination" "verifyhost canonical record")
run_expect(verifyhost 1 "${noncanonical}")
expect_empty("${LAST_OUT}" "verifyhost non-canonical stdout")
expect_contains("${LAST_ERR}" "Invalid destination signature encoding." "verifyhost non-canonical diagnostic")

file(REMOVE_RECURSE "${WORK}")
message(STATUS "tools-hardening: all checks passed")

# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: test tools regressions.
#
# Deterministic per-tool CTest regressions for key types, offline/b33
# keys, registration records and firewall CLI errors. Each run is
# time-limited; network access, external interpreters and long-running
# searches are avoided, and ephemeral keys are removed.
#

include("${CMAKE_CURRENT_LIST_DIR}/../build/cmake/SanitizerReports.cmake")

# Standalone scripts run with `cmake -P` have no
# cmake_minimum_required(). CMP0012 OLD treats TRUE/FALSE as
# variable names, so a boolean-valued condition would silently
# take the wrong branch on a CMake 3.x host.
cmake_policy(SET CMP0012 NEW)

if(NOT DEFINED TOOLS_DIR)
  message(FATAL_ERROR "TOOLS_DIR is required")
endif()
if(NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "WORK_DIR is required")
endif()

set(EXE "${CMAKE_EXECUTABLE_SUFFIX}")
set(WORK "${WORK_DIR}/tools-regressions")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
if(UNIX)
  file(CHMOD "${WORK}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

function(fail message_text)
  file(REMOVE_RECURSE "${WORK}")
  message(FATAL_ERROR "${message_text}")
endfunction()

function(restrict_secret path)
  if(UNIX AND EXISTS "${path}")
    file(CHMOD "${path}" PERMISSIONS OWNER_READ OWNER_WRITE)
  endif()
endfunction()

# Windows resolves a DOS device name (NUL, CON, AUX, PRN, COM1..COM9,
# LPT1..LPT9) in every directory and with any extension, so a fixture
# called "nul.b64" is the null device rather than a file. A tool that
# opens such a name reads EOF, exits 0 and writes nothing, which looks
# exactly like a product defect that loses decoded bytes. Reject the name
# before a run so the fixture itself is the suspect. Fixtures whose whole
# point is a NUL payload need a compound stem ("nul-byte.b64").
function(assert_fixture_name path)
  get_filename_component(name "${path}" NAME)
  string(TOLOWER "${name}" lowered)
  string(REGEX REPLACE "\\..*$" "" stem "${lowered}")
  if("${stem}" MATCHES "^(nul|con|aux|prn|com[1-9]|lpt[1-9])$")
    fail("${path} uses the Win32 reserved device name '${stem}': every path with that stem is the device, not a file in ${WORK}")
  endif()
endfunction()

# Run one tool. TOOL_STDIN, when set to a non-empty path in the caller's
# scope, is connected to the process stdin. A per-process timeout keeps
# a regression from hanging a CI job even if a tool starts waiting for
# input.
function(run_tool name expect_success)
  if(DEFINED TOOL_STDIN AND NOT "${TOOL_STDIN}" STREQUAL "")
    execute_process(
      COMMAND "${TOOLS_DIR}/${name}${EXE}" ${ARGN}
      WORKING_DIRECTORY "${WORK}"
      INPUT_FILE "${TOOL_STDIN}"
      RESULT_VARIABLE result
      OUTPUT_VARIABLE output
      ERROR_VARIABLE error
      TIMEOUT 30)
  else()
    execute_process(
      COMMAND "${TOOLS_DIR}/${name}${EXE}" ${ARGN}
      WORKING_DIRECTORY "${WORK}"
      RESULT_VARIABLE result
      OUTPUT_VARIABLE output
      ERROR_VARIABLE error
      TIMEOUT 30)
  endif()
  i2pd_require_clean_stderr(error)
  if("${result}" STREQUAL "Process terminated due to timeout")
    fail("${name} exceeded the 30 s timeout")
  endif()
  if(NOT "${result}" MATCHES "^-?[0-9]+$")
    fail("${name} did not exit normally (${result}):\n${output}${error}")
  endif()
  if(expect_success)
    if(NOT "${result}" EQUAL 0)
      fail("${name} failed (${result}):\n${output}${error}")
    endif()
  elseif("${result}" EQUAL 0)
    fail("${name} accepted invalid input (exit 0):\n${output}${error}")
  endif()
  set(LAST_TOOL_OUTPUT "${output}" PARENT_SCOPE)
  set(LAST_TOOL_ERROR "${error}" PARENT_SCOPE)
  set(LAST_TOOL_RESULT "${result}" PARENT_SCOPE)
endfunction()

# Run one tool whose stdout is written to a file. Used for byte-exact
# binary comparisons so CMake never has to carry arbitrary bytes in a
# variable.
function(run_tool_to_file name output_file expect_success)
  assert_fixture_name("${output_file}")
  execute_process(
    COMMAND "${TOOLS_DIR}/${name}${EXE}" ${ARGN}
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result
    OUTPUT_FILE "${output_file}"
    ERROR_VARIABLE error
    TIMEOUT 30)
  i2pd_require_clean_stderr(error)
  if("${result}" STREQUAL "Process terminated due to timeout")
    fail("${name} exceeded the 30 s timeout")
  endif()
  if(NOT "${result}" MATCHES "^-?[0-9]+$")
    fail("${name} did not exit normally (${result}):\n${error}")
  endif()
  if(expect_success)
    if(NOT "${result}" EQUAL 0)
      fail("${name} failed (${result}):\n${error}")
    endif()
  elseif("${result}" EQUAL 0)
    fail("${name} accepted invalid input (exit 0):\n${error}")
  endif()
  set(LAST_TOOL_OUTPUT "" PARENT_SCOPE)
  set(LAST_TOOL_ERROR "${error}" PARENT_SCOPE)
  set(LAST_TOOL_RESULT "${result}" PARENT_SCOPE)
endfunction()

# Messages may be written to either stream; the tools are inconsistent
# about it, and both are part of the observable CLI contract.
function(assert_output_matches pattern description)
  if(NOT "${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${pattern}")
    fail("${description}: output does not match /${pattern}/\nstdout:\n${LAST_TOOL_OUTPUT}\nstderr:\n${LAST_TOOL_ERROR}")
  endif()
endfunction()

function(assert_output_contains needle description)
  string(FIND "${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: output does not contain '${needle}'\nstdout:\n${LAST_TOOL_OUTPUT}\nstderr:\n${LAST_TOOL_ERROR}")
  endif()
endfunction()

# A documented stream is part of the contract: data belongs on stdout
# and a rejection diagnostic on stderr. The merged helpers above
# deliberately accept either stream and must not be used where the
# stream is pinned.
function(assert_stdout_contains needle description)
  string(FIND "${LAST_TOOL_OUTPUT}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: stdout does not contain '${needle}'\nstdout:\n${LAST_TOOL_OUTPUT}\nstderr:\n${LAST_TOOL_ERROR}")
  endif()
endfunction()

function(assert_stderr_contains needle description)
  string(FIND "${LAST_TOOL_ERROR}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: stderr does not contain '${needle}'\nstdout:\n${LAST_TOOL_OUTPUT}\nstderr:\n${LAST_TOOL_ERROR}")
  endif()
endfunction()

function(assert_stdout_empty description)
  if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
    fail("${description}: expected empty stdout, got:\n${LAST_TOOL_OUTPUT}")
  endif()
endfunction()

function(assert_stderr_empty description)
  if(NOT "${LAST_TOOL_ERROR}" STREQUAL "")
    fail("${description}: expected empty stderr, got:\n${LAST_TOOL_ERROR}")
  endif()
endfunction()

function(assert_contains text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: value does not contain '${needle}'\nvalue:\n${text}")
  endif()
endfunction()

function(assert_value_matches value pattern description)
  if(NOT "${value}" MATCHES "${pattern}")
    fail("${description}: value does not match /${pattern}/\nvalue:\n${value}")
  endif()
endfunction()

function(assert_stripped_output_equals expected description)
  string(STRIP "${LAST_TOOL_OUTPUT}" stripped)
  if(NOT "${stripped}" STREQUAL "${expected}")
    fail("${description}: expected '${expected}', got '${stripped}'")
  endif()
endfunction()

function(extract_last_output pattern out_var description)
  if("${LAST_TOOL_OUTPUT}" MATCHES "${pattern}")
    set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  else()
    fail("${description}: cannot extract /${pattern}/ from:\n${LAST_TOOL_OUTPUT}")
  endif()
endfunction()

function(assert_file_nonempty path description)
  if(NOT EXISTS "${path}")
    fail("${description}: missing ${path}")
  endif()
  file(SIZE "${path}" size)
  if(size LESS 1)
    fail("${description}: ${path} is empty")
  endif()
endfunction()

function(assert_file_contains_literal path needle description)
  if(NOT EXISTS "${path}")
    fail("${description}: missing ${path}")
  endif()
  file(READ "${path}" content)
  string(FIND "${content}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: ${path} does not contain '${needle}'")
  endif()
endfunction()

function(assert_file_lacks_literal path needle description)
  if(NOT EXISTS "${path}")
    fail("${description}: missing ${path}")
  endif()
  file(READ "${path}" content)
  string(FIND "${content}" "${needle}" position)
  if(NOT position EQUAL -1)
    fail("${description}: ${path} unexpectedly contains '${needle}'")
  endif()
endfunction()

function(assert_file_hex path expected description)
  file(READ "${path}" actual HEX)
  if(NOT "${actual}" STREQUAL "${expected}")
    fail("${description}: expected hex '${expected}', got '${actual}'")
  endif()
endfunction()

# --------------------------------------------------------------------
# keyinfo: several signing-key types and every output option.
# --------------------------------------------------------------------
run_tool(keygen TRUE ed25519.keys EDDSA-SHA512-ED25519)
assert_output_contains("Signature type: ED25519-SHA512" "keygen ED25519")
restrict_secret("${WORK}/ed25519.keys")

run_tool(keygen TRUE mixed-case.keys eDdSa_sHa512_eD25519)
assert_output_contains("Signature type: ED25519-SHA512" "keygen normalizes case and underscores")
restrict_secret("${WORK}/mixed-case.keys")

run_tool(keygen TRUE --help)
assert_output_contains("Usage: keygen" "keygen --help")
if(EXISTS "${WORK}/--help")
  fail("keygen --help created a file named --help")
endif()

foreach(signature RSA-2048-SHA256 RSA-3072-SHA384 RSA-4096-SHA512 4 5 6)
  run_tool(keygen TRUE "rsa-${signature}.keys" "${signature}")
  assert_output_contains("Signature type: " "keygen generates RSA identity")
  restrict_secret("${WORK}/rsa-${signature}.keys")
endforeach()

# The atomic private writer is the only write path: a target that cannot
# become a regular file is refused with the path and reason on stderr,
# exit 3 and an empty stdout, so a rejected generation never looks like
# a created key.
run_tool(keygen FALSE "${WORK}" EDDSA-SHA512-ED25519)
if(NOT "${LAST_TOOL_RESULT}" EQUAL 3)
  fail("keygen unwritable output exited ${LAST_TOOL_RESULT}, expected 3")
endif()
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("keygen unwritable output wrote to stdout:\n${LAST_TOOL_OUTPUT}")
endif()
assert_contains("${LAST_TOOL_ERROR}" "Can't create " "keygen unwritable output")
assert_contains("${LAST_TOOL_ERROR}" "writable regular file" "keygen unwritable output reason")

run_tool(keygen TRUE reddsa.keys RED25519-SHA512)
assert_output_contains("Signature type: RED25519-SHA512" "keygen RedDSA")
restrict_secret("${WORK}/reddsa.keys")

run_tool(keygen TRUE p256.keys ECDSA-P256)
assert_output_contains("Signature type: ECDSA-P256" "keygen P-256")
restrict_secret("${WORK}/p256.keys")

run_tool(keyinfo TRUE -v ed25519.keys)
assert_output_matches("Signature Type: ED25519-SHA512" "keyinfo -v Ed25519 signature type")
assert_output_matches("Encryption Type: 0" "keyinfo -v encryption type")
assert_output_matches("Destination: [-A-Za-z0-9~]+=*" "keyinfo -v destination")
assert_output_matches("Destination Hash: [-A-Za-z0-9~]+=*" "keyinfo -v destination hash")
assert_output_matches("B32 Address: [a-z2-7]+\\.b32\\.i2p" "keyinfo -v b32 address")

run_tool(keyinfo TRUE ed25519.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" ED_B32)
assert_value_matches("${ED_B32}" "^[a-z2-7]+\\.b32\\.i2p$" "keyinfo default output")
string(REPLACE ".b32.i2p" "" ED_B32_HASH "${ED_B32}")
string(LENGTH "${ED_B32_HASH}" ED_B32_LENGTH)
if(NOT ED_B32_LENGTH EQUAL 52)
  fail("keyinfo default output is not a 52-character b32 address: ${ED_B32}")
endif()

run_tool(keyinfo TRUE -d ed25519.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" ED_DEST)
assert_value_matches("${ED_DEST}" "^[-A-Za-z0-9~]+=*$" "keyinfo -d destination encoding")

run_tool(keyinfo TRUE -p ed25519.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" ED_PRIVATE)
assert_value_matches("${ED_PRIVATE}" "^[-A-Za-z0-9~]+=*$" "keyinfo -p private encoding")
if("${ED_PRIVATE}" STREQUAL "${ED_DEST}")
  fail("keyinfo -p returned the public destination")
endif()

run_tool(keyinfo TRUE -b ed25519.keys)
assert_output_matches("b33 address: [a-z2-7]+\\.b32\\.i2p" "keyinfo -b Ed25519 b33 address")
assert_output_matches("Today's store hash: [-A-Za-z0-9~]+=*" "keyinfo -b store hash")
extract_last_output("b33 address: ([a-z2-7]+)\\.b32\\.i2p" ED_B33 "keyinfo -b Ed25519")
assert_value_matches("${ED_B33}" "^[a-z2-7]+$" "keyinfo -b b33 encoding")
# The offline-key batch is optional: a keygen key carries none, so the
# summary succeeds and reports the absence as a stderr note instead of
# failing with a data error.
assert_contains("${LAST_TOOL_ERROR}" "b33 offline keys: no batch" "keyinfo -b absent batch is a stderr note")
assert_contains("${LAST_TOOL_OUTPUT}" "b33 address: " "keyinfo -b summary stays on stdout")

run_tool(keyinfo TRUE -v -b ed25519.keys)
assert_output_contains("Signature Type: ED25519-SHA512" "keyinfo combined -v -b signature")
assert_output_contains("b33 address: " "keyinfo combined -v -b b33")

run_tool(keyinfo TRUE -v reddsa.keys)
assert_output_matches("Signature Type: RED25519-SHA512" "keyinfo -v RedDSA signature type")
run_tool(keyinfo TRUE -b reddsa.keys)
assert_output_matches("b33 address: [a-z2-7]+\\.b32\\.i2p" "keyinfo -b RedDSA b33 address")
extract_last_output("b33 address: ([a-z2-7]+)\\.b32\\.i2p" RED_B33 "keyinfo -b RedDSA")
if("${RED_B33}" STREQUAL "${ED_B33}")
  fail("keyinfo -b returned the same b33 address for different keys")
endif()

run_tool(keyinfo TRUE -v p256.keys)
assert_output_matches("Signature Type: ECDSA-P256" "keyinfo -v P-256 signature type")
run_tool(keyinfo FALSE -b p256.keys)
assert_output_matches("Invalid signature type ECDSA-P256" "keyinfo -b rejects non-blindable P-256")
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("keyinfo -b wrote to stdout before rejecting a non-blindable key:\n${LAST_TOOL_OUTPUT}")
endif()

run_tool(keyinfo TRUE -h)
assert_output_contains("usage:" "keyinfo -h")
run_tool(keyinfo FALSE)
assert_output_contains("usage:" "keyinfo without arguments")
run_tool(keyinfo FALSE -z ed25519.keys)
run_tool(keyinfo FALSE ed25519.keys extra)
assert_output_contains("unexpected extra argument" "keyinfo extra argument")
run_tool(keyinfo FALSE missing.keys)

file(WRITE "${WORK}/malformed.keys" "not a PrivateKeys file\n")
run_tool(keyinfo FALSE malformed.keys)
assert_output_contains("bad key file format" "keyinfo malformed file")
file(WRITE "${WORK}/empty.keys" "")
run_tool(keyinfo FALSE empty.keys)
assert_output_contains("bad key file format" "keyinfo empty file")

# --------------------------------------------------------------------
# b33address: Ed25519/RedDSA input, stdin, and invalid-input paths.
# --------------------------------------------------------------------
file(WRITE "${WORK}/ed25519.dest" "${ED_DEST}\n")
set(TOOL_STDIN "${WORK}/ed25519.dest")
run_tool(b33address TRUE)
unset(TOOL_STDIN)
assert_output_matches("b33 address: [a-z2-7]+\\.b32\\.i2p" "b33address Ed25519 address")
assert_output_matches("Today's store hash: [-A-Za-z0-9~]+=*" "b33address Ed25519 store hash")
extract_last_output("b33 address: ([a-z2-7]+)\\.b32\\.i2p" ADDRESS_B33 "b33address Ed25519")
assert_value_matches("${ADDRESS_B33}" "^[a-z2-7]+$" "b33address address encoding")

run_tool(keyinfo TRUE -d reddsa.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" RED_DEST)
file(WRITE "${WORK}/reddsa.dest" "${RED_DEST}\n")
set(TOOL_STDIN "${WORK}/reddsa.dest")
run_tool(b33address TRUE)
unset(TOOL_STDIN)
assert_output_matches("b33 address: [a-z2-7]+\\.b32\\.i2p" "b33address RedDSA address")

file(WRITE "${WORK}/invalid.dest" "this is not base64 !!!\n")
set(TOOL_STDIN "${WORK}/invalid.dest")
run_tool(b33address FALSE)
unset(TOOL_STDIN)
assert_output_contains("Invalid base64 address" "b33address invalid base64")

file(WRITE "${WORK}/empty.dest" "")
set(TOOL_STDIN "${WORK}/empty.dest")
run_tool(b33address FALSE)
unset(TOOL_STDIN)
assert_output_contains("Invalid base64 address" "b33address empty input")

run_tool(keyinfo TRUE -d p256.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" P256_DEST)
file(WRITE "${WORK}/p256.dest" "${P256_DEST}\n")
set(TOOL_STDIN "${WORK}/p256.dest")
run_tool(b33address FALSE)
unset(TOOL_STDIN)
assert_output_contains("Invalid signature type ECDSA-P256" "b33address rejects non-blindable P-256")

string(REPEAT "A" 5000 LONG_B64)
file(WRITE "${WORK}/long.dest" "${LONG_B64}\n")
set(TOOL_STDIN "${WORK}/long.dest")
run_tool(b33address FALSE)
unset(TOOL_STDIN)
assert_output_contains("input too long" "b33address rejects oversized stdin")

# --------------------------------------------------------------------
# b33offlinekeys: bounded day counts, output round trip and error paths.
# --------------------------------------------------------------------
# 30 days rather than 1: the outer offline signature expires at the next
# midnight for a one-day batch, so parsing it later in the same test run
# would be a (very unlikely) midnight race.
run_tool(b33offlinekeys TRUE b33-batch.dat ed25519.keys 30)
assert_output_matches("Address [a-z2-7]+\\.b32\\.i2p, 30 days" "b33offlinekeys output")
assert_file_nonempty("${WORK}/b33-batch.dat" "b33offlinekeys output file")
restrict_secret("${WORK}/b33-batch.dat")

run_tool(keyinfo TRUE -v b33-batch.dat)
assert_output_contains("Offline signature" "keyinfo reads b33offlinekeys offline signature")
assert_output_contains("Transient Signature Type: ED25519-SHA512" "keyinfo b33 transient type")
assert_output_contains("Expires: " "keyinfo b33 expiry")
run_tool(keyinfo TRUE -b b33-batch.dat)
assert_output_contains("b33 offline keys: 30 days" "keyinfo parses the b33 offline batch")
# A present batch is data: the day-count summary belongs to stdout.
assert_contains("${LAST_TOOL_OUTPUT}" "b33 offline keys: 30 days" "keyinfo b33 batch summary is stdout data")

run_tool(b33offlinekeys TRUE b33-default.dat ed25519.keys)
assert_output_matches("Address [a-z2-7]+\\.b32\\.i2p, 365 days" "b33offlinekeys default days")
assert_file_nonempty("${WORK}/b33-default.dat" "b33offlinekeys default output file")
restrict_secret("${WORK}/b33-default.dat")

run_tool(b33offlinekeys FALSE)
assert_output_contains("Usage: b33offlinekeys" "b33offlinekeys without arguments")
run_tool(b33offlinekeys FALSE bad.dat ed25519.keys 0)
assert_output_contains("days must be 1..65535" "b33offlinekeys zero days")
run_tool(b33offlinekeys FALSE bad.dat ed25519.keys 65536)
assert_output_contains("days must be 1..65535" "b33offlinekeys upper bound")
run_tool(b33offlinekeys FALSE bad.dat ed25519.keys -1)
assert_output_contains("days must be 1..65535" "b33offlinekeys negative days")
run_tool(b33offlinekeys FALSE bad.dat ed25519.keys abc)
assert_output_contains("days must be 1..65535" "b33offlinekeys non-numeric days")
run_tool(b33offlinekeys FALSE bad.dat ed25519.keys 1x)
assert_output_contains("days must be 1..65535" "b33offlinekeys trailing characters")

run_tool(b33offlinekeys FALSE bad.dat p256.keys 1)
assert_output_contains("has no b33 address" "b33offlinekeys rejects P-256")
run_tool(b33offlinekeys FALSE bad.dat b33-batch.dat 1)
assert_output_contains("holds offline keys" "b33offlinekeys rejects an offline key file")
run_tool(b33offlinekeys FALSE bad.dat missing.keys 1)
run_tool(b33offlinekeys FALSE bad.dat malformed.keys 1)
assert_output_contains("bad keys file format" "b33offlinekeys malformed key file")
run_tool(b33offlinekeys FALSE bad.dat empty.keys 1)
assert_output_contains("bad keys file format" "b33offlinekeys empty key file")
# Same atomic-writer contract as the other key tools: stderr diagnostic,
# documented non-zero status and no stdout data.
run_tool(b33offlinekeys FALSE "${WORK}" ed25519.keys 1)
if(NOT "${LAST_TOOL_RESULT}" EQUAL 9)
  fail("b33offlinekeys unwritable output exited ${LAST_TOOL_RESULT}, expected 9")
endif()
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("b33offlinekeys unwritable output wrote to stdout:\n${LAST_TOOL_OUTPUT}")
endif()
assert_contains("${LAST_TOOL_ERROR}" "Can't create " "b33offlinekeys unwritable output")
assert_contains("${LAST_TOOL_ERROR}" "writable regular file" "b33offlinekeys unwritable output reason")

# --------------------------------------------------------------------
# offlinekeys: defaults, limits, output parseability and invalid
# arguments.
# --------------------------------------------------------------------
run_tool(offlinekeys TRUE offline-batch.dat ed25519.keys EDDSA-SHA512-ED25519 30)
assert_output_contains("Signature type: ED25519-SHA512" "offlinekeys signature type")
assert_output_contains("Days: 30" "offlinekeys explicit days")
assert_file_nonempty("${WORK}/offline-batch.dat" "offlinekeys output file")
restrict_secret("${WORK}/offline-batch.dat")

run_tool(keyinfo TRUE -v offline-batch.dat)
assert_output_contains("Offline signature" "keyinfo reads offlinekeys output")
assert_output_contains("Transient Signature Type: ED25519-SHA512" "keyinfo offline transient type")
assert_output_contains("Expires: " "keyinfo offline expiry")

run_tool(offlinekeys TRUE offline-default.dat ed25519.keys)
assert_output_contains("Days: 365" "offlinekeys default days")
restrict_secret("${WORK}/offline-default.dat")

run_tool(offlinekeys TRUE offline-max.dat ed25519.keys EDDSA-SHA512-ED25519 3650)
assert_output_contains("Days: 3650" "offlinekeys maximum days")
restrict_secret("${WORK}/offline-max.dat")

run_tool(offlinekeys FALSE)
assert_output_contains("Usage: offlinekeys" "offlinekeys without arguments")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 0)
assert_output_contains("Days must be 1..3650" "offlinekeys zero days")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 3651)
assert_output_contains("Days must be 1..3650" "offlinekeys upper bound")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 -1)
assert_output_contains("Days must be 1..3650" "offlinekeys negative days")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 abc)
assert_output_contains("Days must be 1..3650" "offlinekeys non-numeric days")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 1x)
assert_output_contains("Days must be 1..3650" "offlinekeys trailing characters")
run_tool(offlinekeys FALSE bad.dat ed25519.keys EDDSA-SHA512-ED25519 999999999999999999999999)
assert_output_contains("Days must be 1..3650" "offlinekeys overflowing days")
run_tool(offlinekeys FALSE bad.dat ed25519.keys NOPE 1)
assert_output_contains("Incorrect signature type" "offlinekeys invalid signature type")
run_tool(offlinekeys FALSE bad.dat missing.keys)
run_tool(offlinekeys FALSE bad.dat malformed.keys)
assert_output_contains("bad keys file format" "offlinekeys malformed key file")
run_tool(offlinekeys FALSE bad.dat empty.keys)
assert_output_contains("bad keys file format" "offlinekeys empty key file")
# A directory cannot be replaced by the owner-only atomic writer. The
# diagnostic names the path and the rejected reason on stderr and nothing
# reaches stdout, so a failed write never resembles a created key file.
run_tool(offlinekeys FALSE "${WORK}" ed25519.keys EDDSA-SHA512-ED25519 1)
if(NOT "${LAST_TOOL_RESULT}" EQUAL 3)
  fail("offlinekeys unwritable output exited ${LAST_TOOL_RESULT}, expected 3")
endif()
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("offlinekeys unwritable output wrote to stdout:\n${LAST_TOOL_OUTPUT}")
endif()
assert_contains("${LAST_TOOL_ERROR}" "Can't create " "offlinekeys unwritable output")
assert_contains("${LAST_TOOL_ERROR}" "writable regular file" "offlinekeys unwritable output reason")

# --------------------------------------------------------------------
# regaddr / regaddr_3ld / regaddralias: records must verify with
# verifyhost and tampering must be rejected.
# --------------------------------------------------------------------
run_tool(keygen TRUE old.keys EDDSA-SHA512-ED25519)
restrict_secret("${WORK}/old.keys")
run_tool(keygen TRUE new.keys EDDSA-SHA512-ED25519)
restrict_secret("${WORK}/new.keys")
run_tool(keyinfo TRUE -d old.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" OLD_DEST)
run_tool(keyinfo TRUE -d new.keys)
string(STRIP "${LAST_TOOL_OUTPUT}" NEW_DEST)

run_tool(regaddr TRUE ed25519.keys example.i2p)
string(STRIP "${LAST_TOOL_OUTPUT}" REGADDR_RECORD)
assert_contains("${REGADDR_RECORD}" "example.i2p=${ED_DEST}#!sig=" "regaddr record")
assert_value_matches("${REGADDR_RECORD}" "^example\\.i2p=[-A-Za-z0-9~]+=*#!sig=[-A-Za-z0-9~]+=*$" "regaddr format")
run_tool(verifyhost TRUE "${REGADDR_RECORD}")
assert_stdout_contains("Valid destination" "verifyhost accepts regaddr")
assert_stderr_empty("verifyhost acceptance is silent on stderr")
string(REPLACE "example.i2p" "evil.i2p" TAMPERED_ADDR "${REGADDR_RECORD}")
run_tool(verifyhost FALSE "${TAMPERED_ADDR}")
assert_stdout_empty("verifyhost rejection writes no stdout data")
assert_stderr_contains("Invalid destination signature" "verifyhost rejects a tampered regaddr")

run_tool(regaddr FALSE)
assert_output_contains("Usage: regaddr" "regaddr without arguments")
run_tool(regaddr FALSE ed25519.keys)
assert_output_contains("Usage: regaddr" "regaddr missing address")
run_tool(regaddr FALSE missing.keys example.i2p)
assert_output_contains("Failed to load keyfile" "regaddr missing key file")
run_tool(regaddr FALSE malformed.keys example.i2p)
assert_output_contains("Failed to load keyfile" "regaddr malformed key file")

run_tool(regaddr_3ld TRUE step1 new.keys sub.example.i2p)
set(STEP1 "${LAST_TOOL_OUTPUT}")
assert_contains("${STEP1}" "sub.example.i2p=${NEW_DEST}#!action=addsubdomain" "regaddr_3ld step1")
file(WRITE "${WORK}/step1.txt" "${STEP1}")

run_tool(regaddr_3ld TRUE step2 step1.txt old.keys example.i2p)
set(STEP2 "${LAST_TOOL_OUTPUT}")
assert_contains("${STEP2}" "#olddest=${OLD_DEST}" "regaddr_3ld step2 old destination")
assert_contains("${STEP2}" "#oldname=example.i2p" "regaddr_3ld step2 old name")
assert_contains("${STEP2}" "#oldsig=" "regaddr_3ld step2 signature")
file(WRITE "${WORK}/step2.txt" "${STEP2}")

run_tool(regaddr_3ld TRUE step3 step2.txt new.keys)
set(STEP3 "${LAST_TOOL_OUTPUT}")
assert_contains("${STEP3}" "#sig=" "regaddr_3ld step3 signature")
string(STRIP "${STEP3}" STEP3_RECORD)
run_tool(verifyhost TRUE "${STEP3_RECORD}")
assert_stdout_contains("Valid destination" "verifyhost accepts regaddr_3ld")
assert_stderr_empty("verifyhost regaddr_3ld acceptance is silent on stderr")
string(REPLACE "sub.example.i2p" "evil.example.i2p" TAMPERED_3LD "${STEP3_RECORD}")
run_tool(verifyhost FALSE "${TAMPERED_3LD}")
assert_stdout_empty("verifyhost tampered regaddr_3ld writes no stdout data")
assert_stderr_contains("Invalid destination signature" "verifyhost rejects a tampered regaddr_3ld")

run_tool(regaddr_3ld FALSE)
assert_output_contains("Usage:" "regaddr_3ld without arguments")
run_tool(regaddr_3ld FALSE bogus new.keys sub.example.i2p)
assert_output_contains("Usage:" "regaddr_3ld unknown action")
run_tool(regaddr_3ld FALSE step1 new.keys)
assert_output_contains("Usage:" "regaddr_3ld step1 without address")
run_tool(regaddr_3ld FALSE step1 missing.keys sub.example.i2p)
assert_output_contains("Failed to load keyfile" "regaddr_3ld step1 missing keys")
run_tool(regaddr_3ld FALSE step1 malformed.keys sub.example.i2p)
assert_output_contains("Failed to load keyfile" "regaddr_3ld step1 malformed keys")
run_tool(regaddr_3ld FALSE step2 step1.txt old.keys)
assert_output_contains("Usage:" "regaddr_3ld step2 without old name")
run_tool(regaddr_3ld FALSE step2 missing.txt old.keys example.i2p)
assert_output_contains("Failed to read step1 output or keyfile" "regaddr_3ld step2 missing input")
run_tool(regaddr_3ld FALSE step2 step1.txt missing.keys example.i2p)
assert_output_contains("Failed to read step1 output or keyfile" "regaddr_3ld step2 missing keys")
run_tool(regaddr_3ld FALSE step3 step2.txt)
assert_output_contains("Usage:" "regaddr_3ld step3 without keys")
run_tool(regaddr_3ld FALSE step3 missing.txt new.keys)
assert_output_contains("Failed to read step2 output or keyfile" "regaddr_3ld step3 missing input")
run_tool(regaddr_3ld FALSE step3 step2.txt missing.keys)
assert_output_contains("Failed to read step2 output or keyfile" "regaddr_3ld step3 missing keys")

run_tool(regaddralias TRUE old.keys new.keys alias.i2p)
string(STRIP "${LAST_TOOL_OUTPUT}" ALIAS_RECORD)
assert_contains("${ALIAS_RECORD}" "alias.i2p=${NEW_DEST}#!action=adddest#olddest=${OLD_DEST}" "regaddralias destinations")
assert_contains("${ALIAS_RECORD}" "#oldsig=" "regaddralias old signature")
assert_contains("${ALIAS_RECORD}" "#sig=" "regaddralias new signature")
run_tool(verifyhost TRUE "${ALIAS_RECORD}")
assert_stdout_contains("Valid destination" "verifyhost accepts regaddralias")
assert_stderr_empty("verifyhost regaddralias acceptance is silent on stderr")
string(REPLACE "alias.i2p" "other.i2p" TAMPERED_ALIAS "${ALIAS_RECORD}")
run_tool(verifyhost FALSE "${TAMPERED_ALIAS}")
assert_stdout_empty("verifyhost tampered regaddralias writes no stdout data")
assert_stderr_contains("Invalid destination signature" "verifyhost rejects a tampered regaddralias")

run_tool(regaddralias FALSE)
assert_output_contains("Usage: regaddralias" "regaddralias without arguments")
run_tool(regaddralias FALSE old.keys new.keys)
assert_output_contains("Usage: regaddralias" "regaddralias missing address")
run_tool(regaddralias FALSE missing.keys new.keys alias.i2p)
assert_output_contains("Failed to load keyfile" "regaddralias missing old keys")
run_tool(regaddralias FALSE old.keys missing.keys alias.i2p)
assert_output_contains("Failed to load keyfile" "regaddralias missing new keys")
run_tool(regaddralias FALSE malformed.keys new.keys alias.i2p)
assert_output_contains("Failed to load keyfile" "regaddralias malformed old keys")

run_tool(verifyhost FALSE)
assert_stdout_empty("verifyhost usage writes no stdout data")
assert_stderr_contains("Usage: verifyhost" "verifyhost without arguments")
run_tool(verifyhost FALSE "not-a-record")
assert_stdout_empty("verifyhost malformed record writes no stdout data")
assert_stderr_contains("Invalid destination record" "verifyhost malformed record")

# --------------------------------------------------------------------
# famtool: certificate generation, name-length boundary and invalid
# options. No RouterInfo is available, so the positive sign/verify path
# is not run.
# --------------------------------------------------------------------
run_tool(famtool TRUE -h)
assert_output_contains("usage:" "famtool -h")
assert_output_contains("-g -n" "famtool help generation syntax")

run_tool(famtool FALSE)
assert_output_contains("usage:" "famtool without arguments")
run_tool(famtool FALSE --bogus)
assert_output_contains("usage:" "famtool unknown option")
run_tool(famtool FALSE -g -c x.crt -k x.pem)
assert_output_contains("no family name specified" "famtool generation without family name")

run_tool(famtool TRUE -g -n testfam -c testfam.crt -k testfam.pem)
assert_output_contains("family testfam made" "famtool generation")
assert_file_nonempty("${WORK}/testfam.crt" "famtool certificate file")
assert_file_nonempty("${WORK}/testfam.pem" "famtool private key file")
assert_file_contains_literal("${WORK}/testfam.crt" "BEGIN CERTIFICATE" "famtool certificate PEM")
assert_file_contains_literal("${WORK}/testfam.pem" "PRIVATE KEY" "famtool private key PEM")
restrict_secret("${WORK}/testfam.pem")

string(REPEAT "a" 18 FAMILY_18)
run_tool(famtool TRUE -g -n "${FAMILY_18}" -c family18.crt -k family18.pem)
assert_file_nonempty("${WORK}/family18.crt" "famtool 18-byte family certificate")
restrict_secret("${WORK}/family18.pem")

string(REPEAT "a" 19 FAMILY_19)
run_tool(famtool FALSE -g -n "${FAMILY_19}" -c family19.crt -k family19.pem)
# Generation validates the name before any certificate is built, so a
# 19-byte name is rejected by the charset/length guard (the signed family
# blob is 50 bytes: 32-byte identity hash + name).
assert_contains("${LAST_TOOL_ERROR}" "family name must use letters" "famtool rejects a 19-byte family name")
assert_contains("${LAST_TOOL_ERROR}" "fit 18 bytes" "famtool 19-byte family name length bound")
if(EXISTS "${WORK}/family19.crt")
  fail("famtool wrote a certificate for a rejected family name")
endif()

run_tool(famtool FALSE -V -n testfam -c testfam.crt)
assert_output_contains("no router info file specified" "famtool verify without RouterInfo")
run_tool(famtool FALSE -V -n testfam -f bogus.info)
assert_output_contains("no family certificate specified" "famtool verify without certificate")
run_tool(famtool FALSE -V -n testfam -c missing.crt -f bogus.info)
assert_output_contains("invalid certificate" "famtool verify missing certificate")
file(WRITE "${WORK}/bad.pem" "not a certificate\n")
run_tool(famtool FALSE -V -n testfam -c bad.pem -f bogus.info)
assert_output_contains("invalid certificate" "famtool verify malformed certificate")
file(WRITE "${WORK}/bogus.info" "not a RouterInfo\n")
run_tool(famtool FALSE -V -n testfam -c testfam.crt -f bogus.info)
run_tool(famtool FALSE -V -n testfam -c testfam.crt -f missing.info)

run_tool(famtool FALSE -s -n testfam -k testfam.pem -f bogus.info)
assert_output_contains("no router keys file specified" "famtool sign without router keys")
run_tool(famtool FALSE -s -n testfam -i ed25519.keys -f bogus.info)
assert_output_contains("no private key specified" "famtool sign without private key")
run_tool(famtool FALSE -s -n testfam -i ed25519.keys -k testfam.pem)
assert_output_contains("no router info file specified" "famtool sign without RouterInfo")
run_tool(famtool FALSE -s -n testfam -i missing.keys -k testfam.pem -f bogus.info)
run_tool(famtool FALSE -n testfam extra)
assert_output_contains("unexpected argument" "famtool unexpected positional argument")
# Certificate and key are installed through the in-memory atomic
# writers, so a path below a missing directory fails at the write, not
# at an fopen(): the diagnostic names the rejected write on stderr and
# stdout stays empty.
run_tool(famtool FALSE -g -n testfam -c "${WORK}/missing-dir/testfam.crt" -k "${WORK}/testfam.pem")
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("famtool unwritable certificate path wrote to stdout:\n${LAST_TOOL_OUTPUT}")
endif()
assert_contains("${LAST_TOOL_ERROR}" "cannot write family key/certificate" "famtool unwritable certificate path")

# --------------------------------------------------------------------
# i2pbase64: text, UTF-8, control bytes, embedded NULs and malformed
# input.
# --------------------------------------------------------------------
file(WRITE "${WORK}/text.bin" "hello i2pd tools\n")
file(READ "${WORK}/text.bin" TEXT_HEX HEX)
run_tool(i2pbase64 TRUE text.bin)
string(STRIP "${LAST_TOOL_OUTPUT}" TEXT_B64)
assert_value_matches("${TEXT_B64}" "^[-A-Za-z0-9~]+=*$" "i2pbase64 text encoding")
file(WRITE "${WORK}/text.b64" "${TEXT_B64}")
run_tool_to_file(i2pbase64 "${WORK}/text.out" TRUE -d text.b64)
assert_file_hex("${WORK}/text.out" "${TEXT_HEX}" "i2pbase64 text round trip")

set(TOOL_STDIN "${WORK}/text.bin")
run_tool(i2pbase64 TRUE)
unset(TOOL_STDIN)
string(STRIP "${LAST_TOOL_OUTPUT}" STDIN_B64)
if(NOT "${STDIN_B64}" STREQUAL "${TEXT_B64}")
  fail("i2pbase64 stdin encoding differs from file encoding")
endif()
file(WRITE "${WORK}/stdin.b64" "${TEXT_B64}")
set(TOOL_STDIN "${WORK}/stdin.b64")
run_tool(i2pbase64 TRUE -d)
unset(TOOL_STDIN)
assert_output_contains("hello i2pd tools" "i2pbase64 stdin decoding")

file(WRITE "${WORK}/unicode.txt" "line one\nlínea dos\n日本語 ✓\n")
file(READ "${WORK}/unicode.txt" UNICODE_HEX HEX)
run_tool(i2pbase64 TRUE unicode.txt)
string(STRIP "${LAST_TOOL_OUTPUT}" UNICODE_B64)
file(WRITE "${WORK}/unicode.b64" "${UNICODE_B64}")
run_tool_to_file(i2pbase64 "${WORK}/unicode.out" TRUE -d unicode.b64)
assert_file_hex("${WORK}/unicode.out" "${UNICODE_HEX}" "i2pbase64 UTF-8 round trip")

# Control bytes exercise the binary path; NUL is covered separately
# below because CMake cannot reliably carry a NUL inside a script
# string.
string(ASCII 1 2 3 7 8 11 12 31 127 BINARY_TEXT)
file(WRITE "${WORK}/binary.bin" "${BINARY_TEXT}")
file(READ "${WORK}/binary.bin" BINARY_HEX HEX)
run_tool(i2pbase64 TRUE binary.bin)
string(STRIP "${LAST_TOOL_OUTPUT}" BINARY_B64)
file(WRITE "${WORK}/binary.b64" "${BINARY_B64}")
run_tool_to_file(i2pbase64 "${WORK}/binary.out" TRUE -d binary.b64)
assert_file_hex("${WORK}/binary.out" "${BINARY_HEX}" "i2pbase64 binary round trip")

# A single padded quartet must decode to exactly one 0x00 byte. The
# fixture name must not be a Win32 reserved device name: "nul.b64" and
# "nul.bin" are the null device there, so the tool reads EOF, exits 0 and
# writes nothing. The written fixture is pinned so a discarded write
# cannot masquerade as a decode failure.
assert_fixture_name("${WORK}/nul-byte.b64")
assert_fixture_name("${WORK}/nul-byte.bin")
file(WRITE "${WORK}/nul-byte.b64" "AA==")
assert_file_hex("${WORK}/nul-byte.b64" "41413d3d" "i2pbase64 NUL fixture content")
run_tool_to_file(i2pbase64 "${WORK}/nul-byte.bin" TRUE -d nul-byte.b64)
assert_file_hex("${WORK}/nul-byte.bin" "00" "i2pbase64 decodes NUL")
file(SIZE "${WORK}/nul-byte.bin" NUL_DECODED_SIZE)
if(NOT NUL_DECODED_SIZE EQUAL 1)
  fail("i2pbase64 decoded 'AA==' to ${NUL_DECODED_SIZE} bytes, expected exactly one")
endif()
run_tool(i2pbase64 TRUE nul-byte.bin)
assert_stripped_output_equals("AA==" "i2pbase64 encodes NUL")

# Cross-read padding: the quartet that carries '=' straddles the 4096-byte
# read boundary, so the decoder must carry "AA" in its pending buffer and
# join it with the "==" of the next read. The prefix has only unpadded
# "qqqq" quartets, each decoding to three 0xaa bytes. The final "AA=="
# adds one 0x00 byte.
string(REPEAT "qqqq" 1023 SPLIT_PREFIX)
file(WRITE "${WORK}/split-padding.b64" "${SPLIT_PREFIX}\n\nAA==\n")
run_tool_to_file(i2pbase64 "${WORK}/split-padding.bin" TRUE -d split-padding.b64)
string(REPEAT "aa" 3069 SPLIT_HEX)
string(APPEND SPLIT_HEX "00")
assert_file_hex("${WORK}/split-padding.bin" "${SPLIT_HEX}" "i2pbase64 decodes padding split across reads")

file(WRITE "${WORK}/spaced.b64" "aGVs\n bG8g\td29y bGQ=\n")
file(WRITE "${WORK}/spaced.expected" "hello world")
file(READ "${WORK}/spaced.expected" SPACED_HEX HEX)
run_tool_to_file(i2pbase64 "${WORK}/spaced.out" TRUE -d spaced.b64)
assert_file_hex("${WORK}/spaced.out" "${SPACED_HEX}" "i2pbase64 ignores ASCII whitespace")

# The I2P alphabet uses '-' and '~' where standard base64 uses '+' and
# '/'.
file(WRITE "${WORK}/i2p-dash.b64" "-A==")
run_tool_to_file(i2pbase64 "${WORK}/i2p-dash.bin" TRUE -d i2p-dash.b64)
assert_file_hex("${WORK}/i2p-dash.bin" "f8" "i2pbase64 decodes the I2P '-' digit")
file(WRITE "${WORK}/i2p-tilde.b64" "~w==")
run_tool_to_file(i2pbase64 "${WORK}/i2p-tilde.bin" TRUE -d i2p-tilde.b64)
assert_file_hex("${WORK}/i2p-tilde.bin" "ff" "i2pbase64 decodes the I2P '~' digit")
file(WRITE "${WORK}/standard-alphabet.b64" "++==")
run_tool(i2pbase64 FALSE -d standard-alphabet.b64)
assert_output_contains("invalid base64 input" "i2pbase64 rejects the standard '+' digit")

file(WRITE "${WORK}/whitespace.b64" " \n\r\t\n")
run_tool(i2pbase64 TRUE -d whitespace.b64)
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("i2pbase64 produced output for whitespace-only input")
endif()
file(WRITE "${WORK}/empty.bin" "")
run_tool(i2pbase64 TRUE empty.bin)
if(NOT "${LAST_TOOL_OUTPUT}" STREQUAL "")
  fail("i2pbase64 produced output for an empty file")
endif()

run_tool(i2pbase64 TRUE -h)
assert_output_contains("usage:" "i2pbase64 -h")
file(WRITE "${WORK}/invalid.b64" "AA!A")
run_tool(i2pbase64 FALSE -d invalid.b64)
assert_output_contains("invalid base64 input" "i2pbase64 rejects invalid alphabet")
file(WRITE "${WORK}/truncated.b64" "AAA")
run_tool(i2pbase64 FALSE -d truncated.b64)
assert_output_contains("truncated base64 input" "i2pbase64 rejects a partial quartet")
file(WRITE "${WORK}/leading-padding.b64" "=AAA")
run_tool(i2pbase64 FALSE -d leading-padding.b64)
assert_output_contains("invalid base64 input" "i2pbase64 rejects leading padding")
file(WRITE "${WORK}/after-padding.b64" "AA==AAAA")
run_tool(i2pbase64 FALSE -d after-padding.b64)
# The specific protocol violation is named, not collapsed into the
# generic alphabet diagnostic: '=' terminates the value and a second
# quartet in the same read must not be decoded.
assert_contains("${LAST_TOOL_ERROR}" "data after padding" "i2pbase64 rejects data after padding")
# Streaming boundary: padding ends the first 4096-byte read and the
# extra characters arrive only in the second one, so the sawPadding
# latch, not the quartet loop, must produce the diagnostic. Decoded
# stdout is redirected to a file because the 3072 NUL bytes written
# before the violation must never pass through a CMake string.
string(REPEAT "A" 4092 PAD_PREFIX)
file(WRITE "${WORK}/after-padding-chunked.b64" "${PAD_PREFIX}AA==AAAA")
run_tool_to_file(i2pbase64 "${WORK}/after-padding-chunked.out" FALSE -d after-padding-chunked.b64)
assert_contains("${LAST_TOOL_ERROR}" "data after padding" "i2pbase64 rejects data after padding across reads")
# A single stray byte, not a whole quartet, arriving only in the read
# after the padding was accepted is the same violation.
file(WRITE "${WORK}/after-padding-stray.b64" "${PAD_PREFIX}AA==\nA")
run_tool_to_file(i2pbase64 "${WORK}/after-padding-stray.out" FALSE -d after-padding-stray.b64)
assert_contains("${LAST_TOOL_ERROR}" "data after padding" "i2pbase64 rejects a stray byte after padding across reads")
# A stray character after a complete padded quartet in the final read is
# data after padding, not a truncated value.
file(WRITE "${WORK}/after-padding-partial.b64" "AA==A")
run_tool(i2pbase64 FALSE -d after-padding-partial.b64)
assert_contains("${LAST_TOOL_ERROR}" "data after padding" "i2pbase64 stray byte after padding")
run_tool(i2pbase64 FALSE missing.bin)
run_tool(i2pbase64 FALSE text.bin extra.bin)
assert_output_contains("usage:" "i2pbase64 rejects extra arguments")
run_tool(i2pbase64 FALSE -x text.bin)
assert_output_contains("usage:" "i2pbase64 rejects unknown options")

# --------------------------------------------------------------------
# vain: bounds and invalid arguments only. A valid search is never
# started.
# --------------------------------------------------------------------
run_tool(vain FALSE)
assert_output_contains("vain pattern" "vain without arguments prints usage")
run_tool(vain TRUE --help)
assert_output_contains("--multiplymode" "vain --help multiply mode")
assert_output_contains("--threads" "vain --help threads")
assert_output_contains("--signature" "vain --help signature")

run_tool(vain FALSE -t 0 example)
assert_output_contains("Invalid thread count" "vain rejects zero threads")
run_tool(vain FALSE -t 1025 example)
assert_output_contains("Invalid thread count" "vain rejects more than 1024 threads")
run_tool(vain FALSE -t -1 example)
assert_output_contains("Invalid thread count" "vain rejects negative threads")
run_tool(vain FALSE -t abc example)
assert_output_contains("Invalid thread count" "vain rejects non-numeric threads")
run_tool(vain FALSE -t 4294967296 example)
assert_output_contains("Invalid thread count" "vain rejects overflowing threads")
run_tool(vain FALSE --threads=1025 example)
assert_output_contains("Invalid thread count" "vain rejects overflowing long thread option")
run_tool(vain FALSE -t)
assert_output_contains("Undefined argument" "vain missing -t argument")

run_tool(vain FALSE -s NOPE example)
assert_output_contains("Invalid signature type" "vain rejects an unknown signature name")
run_tool(vain FALSE -s ECDSA-P256 example)
assert_output_contains("only ED25519-SHA512" "vain rejects an unsupported signature type")

run_tool(vain FALSE -r "(")
assert_output_contains("Invalid regular expression" "vain rejects an invalid regex")
run_tool(vain FALSE -r "[")
assert_output_contains("Invalid regular expression" "vain rejects an unterminated regex class")
run_tool(vain FALSE -r)
assert_output_contains("vain pattern" "vain -r without a pattern prints usage")

run_tool(vain FALSE "NOT-BASE32")
assert_output_contains("Not correct prefix" "vain rejects an invalid base32 prefix")
run_tool(vain FALSE "abc0")
assert_output_contains("Not correct prefix" "vain rejects base32 digit 0")
string(REPEAT "a" 53 LONG_PREFIX)
run_tool(vain FALSE "${LONG_PREFIX}")
assert_output_contains("Not correct prefix" "vain rejects a prefix longer than 52 characters")

run_tool(vain FALSE -m)
assert_output_contains("vain pattern" "vain multiply mode without a pattern")
run_tool(vain FALSE -o)
assert_output_contains("Undefined argument" "vain missing -o argument")
run_tool(vain FALSE --bogus example)

# --------------------------------------------------------------------
# x25519 / b33address: strict option surfaces.
# --------------------------------------------------------------------
run_tool(x25519 FALSE --bogus)
assert_output_contains("Unknown option" "x25519 rejects unknown option")
run_tool(b33address TRUE --help)
assert_output_contains("Usage: b33address" "b33address help does not read stdin")

# --------------------------------------------------------------------
# autoconf_i2pd: deterministic non-interactive transcript. It writes a
# configuration file below WORK and never touches the real data
# directory.
# --------------------------------------------------------------------
# Exactly one answer per prompt: AskYN rejects a '-', so a well-formed
# transcript is required to keep the save name aligned with the prompt.
file(WRITE "${WORK}/autoconf.in"
  "en\n"          # language
  "1\n"           # clearnet
  "n\n"           # tunconf
  "n\n"           # tunnelsdir
  "n\n"           # certsdir
  "n\n"           # pidfile
  "n\n"           # loglevel
  "n\n"           # ipv6
  "y\n"           # ipv4
  "n\n"           # logclftime
  "n\n"           # daemon
  "-\n"           # family
  "n\n"           # floodfill
  "n\n"           # notransit
  "-\n"           # bandwidth
  "-\n"           # share
  "n\n"           # ntcp2 enabled
  "n\n"           # ntcp2 published
  "-\n"           # ntcp2 port
  "-\n"           # ntcp2 proxy
  "n\n"           # ssu2 enabled
  "-\n"           # ssu2 port
  "-\n"           # ssu2 proxy
)
file(READ "${WORK}/autoconf.in" AUTOCONF_ANSWERS)
file(APPEND "${WORK}/autoconf.in" "autoconf.conf\n")
set(TOOL_STDIN "${WORK}/autoconf.in")
run_tool(autoconf_i2pd TRUE)
unset(TOOL_STDIN)
assert_file_nonempty("${WORK}/autoconf.conf" "autoconf output")
assert_file_contains_literal("${WORK}/autoconf.conf" "[ntcp2]" "autoconf ntcp2 section")
assert_file_contains_literal("${WORK}/autoconf.conf" "[ssu2]" "autoconf ssu2 section")
assert_file_lacks_literal("${WORK}/autoconf.conf" "[http]" "autoconf removed http section")
assert_file_lacks_literal("${WORK}/autoconf.conf" "lang=" "autoconf removed web language")
assert_file_contains_literal("${WORK}/autoconf.conf" "ipv4=true" "autoconf ipv4 answer")
if(EXISTS "${WORK}/-")
  fail("autoconf transcript consumed a prompt answer as the save name")
endif()

set(TOOL_STDIN "${WORK}/autoconf.in")
# Replace the last answer (SSU proxy) so EOF immediately after a token
# tests the printed configuration without supplying a save name.
string(FIND "${AUTOCONF_ANSWERS}" "-\n" proxy_start REVERSE)
string(SUBSTRING "${AUTOCONF_ANSWERS}" 0 ${proxy_start} before_proxy)
foreach(length IN ITEMS 4095 4096 4097)
  string(REPEAT "x" ${length} token)
  foreach(ending IN ITEMS lf crlf space eof)
    set(name "limit-${length}-${ending}.conf")
    if(ending STREQUAL "eof")
      file(WRITE "${TOOL_STDIN}" "${before_proxy}${token}")
      run_tool(autoconf_i2pd FALSE)
      assert_output_contains("missing or unreadable file name" "${name}")
    else()
      set(delimiter "\n")
      if(ending STREQUAL "crlf")
        set(delimiter "\r\n")
      elseif(ending STREQUAL "space")
        set(delimiter " ignored\n")
      endif()
      file(WRITE "${TOOL_STDIN}" "${before_proxy}${token}${delimiter}${name}\n")
      run_tool(autoconf_i2pd TRUE)
      assert_file_contains_literal("${WORK}/${name}" "[ssu2]" "${name} save prompt")
    endif()
    if(length GREATER 4096)
      assert_output_contains("No correct input" "${name} overflow")
      if(LAST_TOOL_OUTPUT MATCHES "proxy=x")
        fail("${name}: oversized answer reached the configuration")
      endif()
    else()
      assert_output_contains("proxy=${token}" "${name} full answer")
    endif()
  endforeach()
endforeach()

file(WRITE "${WORK}/i2pd_.conf" "keep")
file(WRITE "${TOOL_STDIN}" "${AUTOCONF_ANSWERS}")
run_tool(autoconf_i2pd FALSE)
assert_output_contains("missing or unreadable file name" "EOF at save prompt")
assert_file_hex("${WORK}/i2pd_.conf" "6b656570" "EOF preserves the default file")

# Concatenate binary input outside CMake strings to preserve the NUL.
file(WRITE "${WORK}/before.bin" "${AUTOCONF_ANSWERS}existing.conf")
file(WRITE "${WORK}/after.bin" ".extra\n")
file(WRITE "${WORK}/existing.conf" "keep")
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat before.bin nul-byte.bin after.bin
  WORKING_DIRECTORY "${WORK}" OUTPUT_FILE "${TOOL_STDIN}"
  RESULT_VARIABLE concat_result)
if(NOT "${concat_result}" STREQUAL "0")
  fail("could not assemble binary autoconf transcript")
endif()
run_tool(autoconf_i2pd FALSE)
assert_output_contains("file name contains a NUL byte" "embedded NUL at save prompt")
assert_file_hex("${WORK}/existing.conf" "6b656570" "NUL preserves the prefix file")

string(REPEAT "x" 4097 TOO_LONG)
file(WRITE "${TOOL_STDIN}" "${AUTOCONF_ANSWERS}${TOO_LONG}\n")
run_tool(autoconf_i2pd FALSE)
assert_output_contains("file name too long" "oversized save name")
file(WRITE "${TOOL_STDIN}" "${AUTOCONF_ANSWERS}no-newline.conf")
run_tool(autoconf_i2pd TRUE)
assert_file_contains_literal("${WORK}/no-newline.conf" "[ntcp2]" "name ending at EOF")
file(WRITE "${TOOL_STDIN}" "${AUTOCONF_ANSWERS}\n")
run_tool(autoconf_i2pd TRUE)
assert_file_contains_literal("${WORK}/i2pd_.conf" "[ntcp2]" "explicit default name")
unset(TOOL_STDIN)

# --------------------------------------------------------------------
# Secret-blinded b33 tools: optional --secret-file input, fail-closed
# validation and no secret in output/logs or process arguments.
# --------------------------------------------------------------------
set(SECRET_MARKER "tool-secret-marker")
set(SECRET_BASE64 "dG9vbC1zZWNyZXQtbWFya2Vy")
file(WRITE "${WORK}/lease.secret" "${SECRET_BASE64}\n")
restrict_secret("${WORK}/lease.secret")
file(WRITE "${WORK}/bad.secret" "not-base64!\n")
restrict_secret("${WORK}/bad.secret")

if(NOT DEFINED ADDRESS_B33 OR NOT DEFINED ED_B33)
  fail("secret tool checks require ed25519 key fixtures")
endif()
set(TOOL_STDIN "${WORK}/ed25519.dest")
run_tool(b33address TRUE --secret-file lease.secret)
unset(TOOL_STDIN)
assert_output_matches("b33 address: [a-z2-7]+\\.b32\\.i2p" "b33address secret address")
extract_last_output("b33 address: ([a-z2-7]+)\\.b32\\.i2p" SECRET_B33 "b33address secret")
if("${SECRET_B33}" STREQUAL "${ADDRESS_B33}")
  fail("b33address --secret-file returned the unsecreted address")
endif()
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${SECRET_MARKER}|${SECRET_BASE64}")
  fail("b33address leaked the secret or base64 operand")
endif()
set(TOOL_STDIN "${WORK}/ed25519.dest")
run_tool(b33address TRUE --secret-file=lease.secret)
unset(TOOL_STDIN)
assert_output_matches("b33 address: ${SECRET_B33}\\.b32\\.i2p" "b33address --secret-file= form")
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${SECRET_MARKER}|${SECRET_BASE64}")
  fail("b33address leaked the secret or base64 operand")
endif()
set(TOOL_STDIN "${WORK}/ed25519.dest")
run_tool(b33address FALSE --secret-file bad.secret)
unset(TOOL_STDIN)
assert_stderr_contains("invalid leaseSetSecret encoding" "b33address rejects malformed secret")
assert_stdout_empty("b33address malformed secret stdout")
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "not-base64")
  fail("b33address echoed malformed secret operands")
endif()
run_tool(b33address FALSE --secret-file)
assert_stdout_empty("b33address missing secret path stdout")
assert_output_contains("Usage: b33address" "b33address missing secret path usage")

run_tool(keyinfo TRUE -b --secret-file lease.secret ed25519.keys)
assert_output_matches("b33 address: ${SECRET_B33}\\.b32\\.i2p" "keyinfo -b secret address")
extract_last_output("Today's store hash: ([-A-Za-z0-9~]+=*)" SECRET_HASH "keyinfo -b secret hash")
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${SECRET_MARKER}|${SECRET_BASE64}")
  fail("keyinfo -b leaked the secret or base64 operand")
endif()
run_tool(keyinfo FALSE --secret-file lease.secret ed25519.keys)
assert_stdout_empty("keyinfo secret without -b stdout")
assert_stderr_contains("secret file requires -b" "keyinfo secret requires -b")
run_tool(keyinfo TRUE -b ed25519.keys)
if("${LAST_TOOL_OUTPUT}" MATCHES "b33 address: ${SECRET_B33}\\.b32\\.i2p")
  fail("keyinfo -b without --secret-file printed the secret address")
endif()

run_tool(b33offlinekeys TRUE --secret-file lease.secret b33-secret-batch.dat ed25519.keys 30)
assert_output_matches("Address ${SECRET_B33}\\.b32\\.i2p, 30 days" "b33offlinekeys secret address")
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${SECRET_MARKER}|${SECRET_BASE64}")
  fail("b33offlinekeys leaked the secret or base64 operand")
endif()
assert_file_nonempty("${WORK}/b33-secret-batch.dat" "b33offlinekeys secret output")
restrict_secret("${WORK}/b33-secret-batch.dat")
run_tool(keyinfo TRUE -b --secret-file lease.secret b33-secret-batch.dat)
assert_output_contains("b33 offline keys: 30 days" "keyinfo parses secret b33 batch")
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "${SECRET_MARKER}|${SECRET_BASE64}")
  fail("keyinfo secret batch leaked the secret or base64 operand")
endif()
run_tool(b33offlinekeys FALSE --secret-file bad.secret bad-secret-batch.dat ed25519.keys 30)
if(NOT "${LAST_TOOL_RESULT}" EQUAL 10)
  fail("b33offlinekeys malformed secret exited ${LAST_TOOL_RESULT}, expected 10")
endif()
assert_stdout_empty("b33offlinekeys malformed secret stdout")
assert_stderr_contains("invalid leaseSetSecret encoding" "b33offlinekeys rejects malformed secret")
if(EXISTS "${WORK}/bad-secret-batch.dat")
  fail("b33offlinekeys created output for a malformed secret")
endif()
if("${LAST_TOOL_OUTPUT}${LAST_TOOL_ERROR}" MATCHES "not-base64|${SECRET_MARKER}|${SECRET_BASE64}")
  fail("b33offlinekeys echoed secret operands")
endif()

file(REMOVE_RECURSE "${WORK}")
message(STATUS "tools-regressions: all checks passed")

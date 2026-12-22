# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: test tools CLI.
#
# Focused command-line contracts: exact exit codes, stdout/stderr
# separation, refusal to overwrite key material and single-line
# registration records. It runs only in the manual CTest job; no network
# access and no long searches.
#

include("${CMAKE_CURRENT_LIST_DIR}/../build/cmake/SanitizerReports.cmake")

if(NOT DEFINED TOOLS_DIR)
  message(FATAL_ERROR "TOOLS_DIR is required")
endif()
if(NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "WORK_DIR is required")
endif()

set(EXE "${CMAKE_EXECUTABLE_SUFFIX}")
set(WORK "${WORK_DIR}/tools-cli")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
if(UNIX)
  file(CHMOD "${WORK}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

function(fail message_text)
  file(REMOVE_RECURSE "${WORK}")
  message(FATAL_ERROR "${message_text}")
endfunction()

function(run_cli name out_var err_var)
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
  if(NOT "${result}" MATCHES "^-?[0-9]+$")
    fail("${name} did not exit normally (${result})")
  endif()
  set("${out_var}" "${output}" PARENT_SCOPE)
  set("${err_var}" "${error}" PARENT_SCOPE)
  set(LAST_RESULT "${result}" PARENT_SCOPE)
endfunction()

function(expect_code expected description)
  if(NOT "${LAST_RESULT}" EQUAL ${expected})
    fail("${description}: expected exit ${expected}, got ${LAST_RESULT}")
  endif()
endfunction()

function(expect_contains text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    fail("${description}: missing '${needle}' in:\n${text}")
  endif()
endfunction()

function(expect_empty text description)
  if(NOT "${text}" STREQUAL "")
    fail("${description}: expected empty, got:\n${text}")
  endif()
endfunction()

function(secret_hash path out_var)
  file(SHA256 "${path}" hash)
  set("${out_var}" "${hash}" PARENT_SCOPE)
endfunction()

# --------------------------------------------------------------------
# vain: validation must finish without starting a probabilistic search.
# Help is the only successful invocation exercised by this contract.
# --------------------------------------------------------------------
run_cli(vain out err --help)
expect_code(0 "vain explicit help")
expect_contains("${out}" "vain pattern" "vain help stdout")
expect_empty("${err}" "vain help stderr")

run_cli(vain out err)
expect_code(1 "vain missing pattern")
expect_empty("${out}" "vain missing pattern stdout")
expect_contains("${err}" "vain pattern" "vain missing pattern stderr")

run_cli(vain out err -r)
expect_code(1 "vain regex option without pattern")
expect_empty("${out}" "vain missing regex stdout")
expect_contains("${err}" "vain pattern" "vain missing regex stderr")

run_cli(vain out err NOT-BASE32)
expect_code(1 "vain invalid prefix")
expect_empty("${out}" "vain invalid prefix stdout")
expect_contains("${err}" "Not correct prefix" "vain invalid prefix stderr")

run_cli(vain out err -s ECDSA-P256 example)
expect_code(1 "vain unsupported signature")
expect_empty("${out}" "vain unsupported signature stdout")
expect_contains("${err}" "only ED25519-SHA512" "vain signature stderr")

# --------------------------------------------------------------------
# keygen: explicit help succeeds; a bad invocation is a stderr usage
# error; a leading-dash filename is never created.
# --------------------------------------------------------------------
run_cli(keygen out err --help)
expect_code(0 "keygen --help")
expect_contains("${out}" "Usage: keygen" "keygen --help stdout")
expect_empty("${err}" "keygen --help stderr")
if(EXISTS "${WORK}/--help")
  fail("keygen --help created a file")
endif()

run_cli(keygen out err)
expect_code(1 "keygen without arguments")
expect_empty("${out}" "keygen usage stdout")
expect_contains("${err}" "Usage: keygen" "keygen usage stderr")

run_cli(keygen out err -x)
expect_code(1 "keygen leading-dash filename")
expect_contains("${err}" "Usage: keygen" "keygen leading-dash usage")
if(EXISTS "${WORK}/-x")
  fail("keygen created a file named -x")
endif()

# --------------------------------------------------------------------
# keyinfo: a read failure is stderr/exit 2; a non-blindable destination
# under -b is an error, not a successful partial listing.
# --------------------------------------------------------------------
run_cli(keyinfo out err missing.keys)
expect_code(2 "keyinfo missing file")
expect_empty("${out}" "keyinfo missing stdout")
expect_contains("${err}" "cannot open" "keyinfo missing stderr")

run_cli(keygen out err p256.keys ECDSA-P256)
expect_code(0 "keygen P-256")
run_cli(keyinfo out err -b p256.keys)
expect_code(3 "keyinfo -b non-blindable")
expect_contains("${err}" "Invalid signature type" "keyinfo -b stderr")
expect_empty("${out}" "keyinfo -b non-blindable stdout")

# A rejected request must not publish the private key material of a
# request the tool is about to refuse.
run_cli(keyinfo out err -p -b p256.keys)
expect_code(3 "keyinfo -p -b non-blindable")
expect_contains("${err}" "Invalid signature type" "keyinfo -p -b stderr")
expect_empty("${out}" "keyinfo -p -b non-blindable stdout")

# Explicit help stays on stdout with status 0; a usage error is stderr
# only and keeps the documented non-zero status. The synopsis starts
# with the executable path, so only its fixed part is compared.
run_cli(keyinfo out err -h)
expect_code(0 "keyinfo -h")
expect_contains("${out}" "usage:" "keyinfo -h stdout")
expect_contains("${out}" "[-v] [-d] [-p] [-b]" "keyinfo -h synopsis")
expect_empty("${err}" "keyinfo -h stderr")

run_cli(keyinfo out err)
expect_code(2 "keyinfo without arguments")
expect_empty("${out}" "keyinfo usage stdout")
expect_contains("${err}" "usage:" "keyinfo usage stderr")

# --------------------------------------------------------------------
# routerinfo: help on stdout, usage errors on stderr, no partial stdout.
# --------------------------------------------------------------------
run_cli(routerinfo out err --help)
expect_code(0 "routerinfo --help")
expect_contains("${out}" "usage:" "routerinfo help stdout")
expect_contains("${out}" "--firewall=iptables" "routerinfo synopsis")
expect_empty("${err}" "routerinfo help stderr")

run_cli(routerinfo out err)
expect_code(1 "routerinfo without operands")
expect_empty("${out}" "routerinfo usage stdout")
expect_contains("${err}" "usage:" "routerinfo usage stderr")

run_cli(routerinfo out err --firewall=bogus)
expect_code(1 "routerinfo unknown backend")
expect_empty("${out}" "routerinfo backend stdout")
expect_contains("${err}" "unknown firewall backend" "routerinfo backend stderr")

# --------------------------------------------------------------------
# Same-file refusal: the destination key file must survive unchanged.
# --------------------------------------------------------------------
run_cli(keygen out err source.keys EDDSA-SHA512-ED25519)
expect_code(0 "keygen source")
secret_hash("${WORK}/source.keys" before)

run_cli(offlinekeys out err source.keys source.keys)
expect_code(1 "offlinekeys same input and output")
expect_contains("${err}" "refusing" "offlinekeys same-file stderr")
secret_hash("${WORK}/source.keys" after)
if(NOT "${before}" STREQUAL "${after}")
  fail("offlinekeys modified its own input key file")
endif()

run_cli(b33offlinekeys out err source.keys source.keys)
expect_code(1 "b33offlinekeys same input and output")
expect_contains("${err}" "refusing" "b33offlinekeys same-file stderr")
secret_hash("${WORK}/source.keys" after)
if(NOT "${before}" STREQUAL "${after}")
  fail("b33offlinekeys modified its own input key file")
endif()

# --------------------------------------------------------------------
# b33address: a decoded NUL is rejected and never reaches stdout. "AAAA"
# base64-decodes to three NUL bytes; CMake strings cannot carry a
# literal NUL.
# --------------------------------------------------------------------
# A Win32 reserved device name ("nul.b64") is the null device in every
# directory, so the fixture would be empty on Windows and the rejection
# below would pass vacuously. Use a compound stem and pin the bytes that
# were actually written. No line terminator is needed; text-mode CMake
# output can expand LF to CRLF on Windows.
file(WRITE "${WORK}/nul-input.b64" "AAAA")
file(READ "${WORK}/nul-input.b64" NUL_INPUT_HEX HEX)
if(NOT NUL_INPUT_HEX STREQUAL "41414141")
  fail("b33address NUL fixture content is ${NUL_INPUT_HEX}, expected 41414141")
endif()
set(TOOL_STDIN "${WORK}/nul-input.b64")
run_cli(b33address out err)
unset(TOOL_STDIN)
expect_code(1 "b33address NUL input")
if(NOT "${out}" STREQUAL "")
  fail("b33address emitted data for a NUL input:\n${out}")
endif()

# --------------------------------------------------------------------
# i2pbase64: padding terminates the stream, even across a chunk
# boundary. A usage error is stderr only; -h stays on stdout.
# --------------------------------------------------------------------
file(WRITE "${WORK}/padding.txt" "AA==\nAAAA\n")
set(TOOL_STDIN "${WORK}/padding.txt")
run_cli(i2pbase64 out err -d)
unset(TOOL_STDIN)
expect_code(1 "i2pbase64 data after padding")
expect_contains("${err}" "after padding" "i2pbase64 padding stderr")
# The padded quartet and the trailing quartet arrive in the same read, so
# the violation is detected before any decoded byte is flushed.
expect_empty("${out}" "i2pbase64 data after padding stdout")

run_cli(i2pbase64 out err -h)
expect_code(0 "i2pbase64 -h")
expect_contains("${out}" "usage:" "i2pbase64 -h stdout")
expect_empty("${err}" "i2pbase64 -h stderr")

run_cli(i2pbase64 out err -x plain.bin)
expect_code(1 "i2pbase64 unknown option")
expect_empty("${out}" "i2pbase64 usage stdout")
expect_contains("${err}" "usage:" "i2pbase64 usage stderr")

# --------------------------------------------------------------------
# famtool: a mode is required, and usage errors stay on stderr.
# --------------------------------------------------------------------
run_cli(famtool out err -n family)
expect_code(1 "famtool missing mode")
expect_empty("${out}" "famtool missing mode stdout")
expect_contains("${err}" "no mode selected" "famtool missing mode stderr")

run_cli(famtool out err)
expect_code(1 "famtool without arguments")
expect_empty("${out}" "famtool usage stdout")
expect_contains("${err}" "usage:" "famtool usage stderr")

run_cli(famtool out err -h)
expect_code(0 "famtool -h")
expect_contains("${out}" "usage:" "famtool -h stdout")
expect_contains("${out}" "[-V -n family -c family.crt -f router.info]" "famtool -h verify synopsis")
expect_empty("${err}" "famtool -h stderr")

run_cli(famtool out err -V -c family.crt -f router.info)
expect_code(1 "famtool verify without family name")
expect_empty("${out}" "famtool verify without family name stdout")
expect_contains("${err}" "no family name specified" "famtool verify without family name stderr")

# --------------------------------------------------------------------
# regaddr_3ld: a CRLF step file signs exactly one LF-only record and the
# paired verifier accepts it. The tool has no help option, so its step
# grammar is a usage error and belongs on stderr.
# --------------------------------------------------------------------
run_cli(regaddr_3ld out err)
expect_code(1 "regaddr_3ld without arguments")
expect_empty("${out}" "regaddr_3ld usage stdout")
expect_contains("${err}" "Usage:" "regaddr_3ld usage stderr")

run_cli(keygen out err reg.keys EDDSA-SHA512-ED25519)
expect_code(0 "keygen registration key")
run_cli(regaddr_3ld out err step1 reg.keys example.i2p)
expect_code(0 "regaddr_3ld step1")
string(STRIP "${out}" step1)
file(WRITE "${WORK}/step1.txt" "${step1}\r\n")

run_cli(regaddr_3ld out err step2 step1.txt reg.keys old.i2p)
expect_code(0 "regaddr_3ld step2")
string(STRIP "${out}" step2)
string(FIND "${step2}" "\n" newline)
if(NOT newline EQUAL -1)
  fail("regaddr_3ld step2 emitted more than one record")
endif()
file(WRITE "${WORK}/step2.txt" "${step2}\n")

run_cli(regaddr_3ld out err step3 step2.txt reg.keys)
expect_code(0 "regaddr_3ld step3")
string(STRIP "${out}" step3)
string(FIND "${step3}" "\n" newline)
if(NOT newline EQUAL -1)
  fail("regaddr_3ld step3 emitted more than one record")
endif()
run_cli(verifyhost out err "${step3}")
expect_code(0 "verifyhost accepts the CRLF-normalized record")
expect_contains("${out}" "Valid destination" "verifyhost verdict is stdout data")
expect_empty("${err}" "verifyhost acceptance stderr")

# A rejection is a diagnostic, not data: it belongs on stderr so a
# caller that captures stdout never mistakes an error for a verdict.
set(tampered "${step3}")
string(REPLACE "example.i2p" "evil.i2p" tampered "${tampered}")
run_cli(verifyhost out err "${tampered}")
expect_code(1 "verifyhost rejects a tampered record")
expect_empty("${out}" "verifyhost rejection stdout")
expect_contains("${err}" "Invalid destination signature" "verifyhost rejection stderr")

# --------------------------------------------------------------------
# Registration names cannot forge extra record fields.
# --------------------------------------------------------------------
run_cli(regaddr out err reg.keys "bad#name.i2p")
expect_code(2 "regaddr rejects '#' in the name")
expect_contains("${err}" "address must not" "regaddr name stderr")

# Rejected record fields must explain every disallowed byte category,
# refuse before opening nonexistent key files and never echo the operand.
string(ASCII 127 record_del)
string(ASCII 92 record_backslash)
string(REPEAT "a" 256 record_too_long)
foreach(rejected IN ITEMS
    "rejected-name-secret-marker${record_del}"
    "rejected-name-secret-marker${record_backslash}.i2p"
    "${record_too_long}")
  if("${rejected}" STREQUAL "${record_too_long}")
    set(reason "255 bytes")
  elseif("${rejected}" MATCHES "${record_del}")
    set(reason "DEL")
  else()
    set(reason "backslash")
  endif()
  foreach(tool IN ITEMS regaddr regaddralias regaddr_3ld-step1 regaddr_3ld-step2)
    if(tool STREQUAL "regaddr")
      run_cli(regaddr out err missing-registration.keys "${rejected}")
    elseif(tool STREQUAL "regaddralias")
      run_cli(regaddralias out err missing-old.keys missing-new.keys "${rejected}")
    elseif(tool STREQUAL "regaddr_3ld-step1")
      run_cli(regaddr_3ld out err step1 missing-registration.keys "${rejected}")
    else()
      run_cli(regaddr_3ld out err step2 missing-step1.txt missing-registration.keys "${rejected}")
    endif()
    expect_code(2 "${tool} invalid registration name")
    expect_empty("${out}" "${tool} rejected-name stdout")
    expect_contains("${err}" "${reason}" "${tool} rejected-name reason")
    string(FIND "${err}" "rejected-name-secret-marker" operand)
    if(NOT operand EQUAL -1 OR "${err}" MATCHES "Failed to (load|read)")
      fail("${tool} echoed its operand or touched private-key input before rejection")
    endif()
  endforeach()
endforeach()

# Preserve an explicit empty argument instead of expanding the CLI helper.
execute_process(
  COMMAND "${TOOLS_DIR}/regaddr${EXE}" missing-registration.keys ""
  WORKING_DIRECTORY "${WORK}"
  RESULT_VARIABLE LAST_RESULT OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
i2pd_require_clean_stderr(err)
expect_code(2 "regaddr rejects an explicit empty name")
expect_empty("${out}" "regaddr empty-name stdout")
expect_contains("${err}" "must not be empty" "regaddr empty-name reason")

# The maximum byte-length boundary remains accepted by the grammar.
string(REPEAT "a" 251 record_label)
run_cli(regaddr out err reg.keys "${record_label}.i2p")
expect_code(0 "regaddr accepts a 255-byte record name")
expect_empty("${err}" "regaddr maximum-name stderr")
expect_contains("${out}" "${record_label}.i2p=" "regaddr maximum-name record")

file(REMOVE_RECURSE "${WORK}")
message(STATUS "tools-cli: all checks passed")

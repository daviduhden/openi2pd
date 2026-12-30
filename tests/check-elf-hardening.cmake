# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Inspect a dynamically linked Linux executable with GNU readelf.
# DYN alone also matches shared objects. Check interpreter, PIE and
# dynamic binding separately. Never load or execute the named image.
cmake_minimum_required(VERSION 3.20)

function(inspect_headers headers result)
  set(problems "")
  # Match dynamic tags at the start of their records. A shared library
  # name or a search path can contain the same parenthesized strings.
  set(tag "\n[ \t]*0x[0-9a-fA-F]+[ \t]+")
  if(NOT headers MATCHES "\n[ \t]*Type:[ \t]+DYN([ \t]|\n)")
    list(APPEND problems type)
  endif()
  if(NOT headers MATCHES "\n[ \t]*INTERP[ \t]")
    list(APPEND problems interpreter)
  endif()
  if(NOT headers MATCHES "${tag}\\(FLAGS_1\\)[^\n]*[ \t]PIE([ \t]|\n)")
    list(APPEND problems pie)
  endif()
  if(NOT headers MATCHES "\n[ \t]*GNU_RELRO[ \t]")
    list(APPEND problems relro)
  endif()
  if(NOT headers MATCHES "${tag}\\(BIND_NOW\\)" AND
      NOT headers MATCHES "${tag}\\(FLAGS\\)[^\n]*[ \t]BIND_NOW([ \t]|\n)" AND
      NOT headers MATCHES "${tag}\\(FLAGS_1\\)[^\n]*[ \t]NOW([ \t]|\n)")
    list(APPEND problems binding)
  endif()
  string(REGEX MATCHALL "\n[ \t]*GNU_STACK[ \t][^\n]*" stacks "${headers}")
  list(LENGTH stacks stack_count)
  if(NOT stack_count EQUAL 1 OR NOT stacks MATCHES "[ \t]RW[ \t]+0x[0-9a-fA-F]+[ \t]*$")
    list(APPEND problems stack)
  endif()
  if(NOT headers MATCHES "\n[ \t]*LOAD[ \t][^\n]*[ \t]R?W?E[ \t]+0x[0-9a-fA-F]+[ \t]*\n")
    list(APPEND problems executable_code)
  endif()
  if(headers MATCHES "\n[ \t]*LOAD[ \t][^\n]*[ \t]R?W[ \t]*E[ \t]")
    list(APPEND problems writable_code)
  endif()
  if(headers MATCHES "${tag}\\(TEXTREL\\)" OR
      headers MATCHES "${tag}\\(FLAGS\\)[^\n]*[ \t]TEXTREL([ \t]|\n)")
    list(APPEND problems relocations)
  endif()
  set(${result} "${problems}" PARENT_SCOPE)
endfunction()

if(SELF_TEST)
  set(sample [=[
ELF Header:
  Type: DYN (Position-Independent Executable file)
  INTERP    0x200
  LOAD      0x300 R E 0x1000
  GNU_RELRO 0x400
  GNU_STACK 0x0 0x0 0x0 0x0 0x0 RW 0x10
  0x1e (FLAGS) BIND_NOW
  0x6ffffffb (FLAGS_1) Flags: PIE
]=])
  inspect_headers("${sample}" baseline)
  if(baseline)
    message(FATAL_ERROR "Unexpected ELF policy failure for the valid fixture: ${baseline}")
  endif()
  function(expect_change from to expected)
    string(REPLACE "${from}" "${to}" modified "${sample}")
    if(modified STREQUAL sample)
      message(FATAL_ERROR "ELF fixture did not change for '${from}'")
    endif()
    inspect_headers("${modified}" problems)
    if(NOT "${problems}" STREQUAL "${expected}")
      message(FATAL_ERROR "Unexpected ELF policy result for '${to}': '${problems}'")
    endif()
  endfunction()
  expect_change("0x1e (FLAGS) BIND_NOW\n  0x6ffffffb (FLAGS_1) Flags: PIE"
    "0x000000006ffffffb (FLAGS_1) Flags: NOW PIE" "")
  expect_change("(FLAGS) BIND_NOW" "(NEEDED) Shared library: [(BIND_NOW)]" binding)
  expect_change("(FLAGS_1) Flags: PIE" "(NEEDED) Shared library: [(FLAGS_1) PIE ]" pie)
  expect_change("(FLAGS) BIND_NOW" "(FLAGS) BIND_NOW\n  0x1 (NEEDED) Shared library: [(TEXTREL)]" "")
  expect_change(" BIND_NOW" " TEXTREL" "binding;relocations")
  expect_change("DYN" "EXEC" type)
  expect_change("INTERP" "OTHER" interpreter)
  expect_change("Flags: PIE" "Flags: NOW" pie)
  expect_change("GNU_RELRO" "OTHER" relro)
  expect_change("GNU_STACK" "OTHER" stack)
  expect_change("RW 0x10" "RWE 0x10" stack)
  expect_change("RW 0x10" "RW 0x10\n  GNU_STACK 0x0 RW 0x10" stack)
  expect_change("LOAD" "OTHER" executable_code)
  expect_change("R E 0x1000" "RW 0x1000" executable_code)
  expect_change("R E 0x1000" "RWE 0x1000" writable_code)
  expect_change("R E 0x1000" "R E 0x1000\n  LOAD 0x700 W E 0x1000" writable_code)
  expect_change("(FLAGS) BIND_NOW" "(FLAGS_1) Flags: NOW" "")
  expect_change("(FLAGS) BIND_NOW" "(BIND_NOW)" "")
  expect_change("(FLAGS) BIND_NOW" "(TEXTREL)" "binding;relocations")
  return()
endif()

if(NOT IS_ABSOLUTE "${IMAGE}" OR NOT EXISTS "${IMAGE}" OR IS_DIRECTORY "${IMAGE}")
  message(FATAL_ERROR "An absolute path to the executable is required")
endif()
find_program(READELF_EXECUTABLE NAMES readelf REQUIRED)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env LC_ALL=C
    "${READELF_EXECUTABLE}" --wide --file-header --program-headers --dynamic "${IMAGE}"
  OUTPUT_VARIABLE report ERROR_VARIABLE diagnostic RESULT_VARIABLE status TIMEOUT 15)
if(NOT "${status}" STREQUAL "0" OR NOT "${diagnostic}" STREQUAL "")
  message(FATAL_ERROR "Unable to inspect ELF image (${status}): ${diagnostic}")
endif()
inspect_headers("${report}" failures)
get_filename_component(name "${IMAGE}" NAME)
if(failures)
  message(FATAL_ERROR "ELF policy failed for ${name}: ${failures}")
endif()
message(STATUS "${name} passed the Linux ELF executable policy")

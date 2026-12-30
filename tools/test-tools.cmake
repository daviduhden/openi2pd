# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: test tools.
#
# Offline CTest smoke test for the native tools: key generation, base64
# round-trip, host-record signing/verification and routerinfo firewall
# CLI validation. It runs in a temporary work directory and needs no
# network.
#

cmake_minimum_required(VERSION 3.24)
include("${CMAKE_CURRENT_LIST_DIR}/../build/cmake/SanitizerReports.cmake")

if(NOT DEFINED TOOLS_DIR)
  message(FATAL_ERROR "TOOLS_DIR is required")
endif()
if(NOT DEFINED ROUTERINFO_FIXTURE_HELPER OR NOT EXISTS "${ROUTERINFO_FIXTURE_HELPER}")
  message(FATAL_ERROR "ROUTERINFO_FIXTURE_HELPER must name the built fixture helper")
endif()
if(NOT IS_ABSOLUTE "${WORK_DIR}" OR NOT IS_DIRECTORY "${WORK_DIR}")
  message(FATAL_ERROR "WORK_DIR must name the existing absolute test directory")
endif()
set(EXE "${CMAKE_EXECUTABLE_SUFFIX}")
set(WORK "${WORK_DIR}/tools-smoke")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

function(run_tool name)
  execute_process(
    COMMAND "${TOOLS_DIR}/${name}${EXE}" ${ARGN}
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
  i2pd_require_clean_stderr(error)
  if(NOT result STREQUAL "0")
    # Native tools may have emitted key material before failing.
    message(FATAL_ERROR "${name} failed (${result})")
  endif()
  set(LAST_TOOL_OUTPUT "${output}" PARENT_SCOPE)
  set(LAST_TOOL_ERROR "${error}" PARENT_SCOPE)
endfunction()

run_tool(keygen keys.dat EDDSA-SHA512-ED25519)
if(NOT EXISTS "${WORK}/keys.dat")
  message(FATAL_ERROR "keygen did not create keys.dat")
endif()

run_tool(keyinfo -v keys.dat)
if(NOT LAST_TOOL_OUTPUT MATCHES "Signature Type: ED25519-SHA512")
  message(FATAL_ERROR "keyinfo did not report the generated key type")
endif()

run_tool(keyinfo -d keys.dat)
set(DESTINATION "${LAST_TOOL_OUTPUT}")
string(STRIP "${DESTINATION}" DESTINATION)

file(WRITE "${WORK}/plain.txt" "hello i2pd tools\n")
run_tool(i2pbase64 plain.txt)
file(WRITE "${WORK}/plain.b64" "${LAST_TOOL_OUTPUT}")
execute_process(
  COMMAND "${TOOLS_DIR}/i2pbase64${EXE}" -d plain.b64
  WORKING_DIRECTORY "${WORK}"
  RESULT_VARIABLE decode_result
  OUTPUT_VARIABLE decoded ERROR_VARIABLE decode_error)
i2pd_require_clean_stderr(decode_error)
if(NOT decode_result EQUAL 0 OR NOT decoded STREQUAL "hello i2pd tools\n")
  message(FATAL_ERROR "i2pbase64 round trip failed")
endif()

run_tool(regaddr keys.dat example.i2p)
set(RECORD "${LAST_TOOL_OUTPUT}")
string(STRIP "${RECORD}" RECORD)
execute_process(
  COMMAND "${TOOLS_DIR}/verifyhost${EXE}" "${RECORD}"
  WORKING_DIRECTORY "${WORK}"
  RESULT_VARIABLE verify_result
  OUTPUT_VARIABLE verify_output ERROR_VARIABLE verify_error)
i2pd_require_clean_stderr(verify_error)
if(NOT verify_result EQUAL 0)
  message(FATAL_ERROR "verifyhost rejected regaddr output")
endif()

run_tool(offlinekeys offline.dat keys.dat EDDSA-SHA512-ED25519 30)
if(NOT EXISTS "${WORK}/offline.dat")
  message(FATAL_ERROR "offlinekeys did not create its output")
endif()

run_tool(x25519)
if(NOT LAST_TOOL_OUTPUT MATCHES "PublicKey:" OR NOT LAST_TOOL_OUTPUT MATCHES "PrivateKey:")
  message(FATAL_ERROR "x25519 output is missing keys")
endif()

run_tool(routerinfo --help)
if(NOT LAST_TOOL_OUTPUT MATCHES "--firewall=iptables"
   OR NOT LAST_TOOL_OUTPUT MATCHES "--firewall=nftables"
   OR NOT LAST_TOOL_OUTPUT MATCHES "--firewall=windows"
   OR NOT LAST_TOOL_OUTPUT MATCHES "--firewall=pf"
   OR NOT LAST_TOOL_OUTPUT MATCHES "-f")
  message(FATAL_ERROR "routerinfo help does not document all backends and legacy -f")
endif()

# All profiles use the production LocalRouterInfo serializer and
# ephemeral keys. Only public descriptor bytes leave the helper.
function(make_routerinfo filename)
  execute_process(COMMAND "${ROUTERINFO_FIXTURE_HELPER}" "${WORK}/${filename}" ${ARGN}
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE fixture_result
    OUTPUT_VARIABLE fixture_output
    ERROR_VARIABLE fixture_error)
  i2pd_require_clean_stderr(fixture_error)
  if(NOT fixture_result STREQUAL "0" OR NOT EXISTS "${WORK}/${filename}")
    message(FATAL_ERROR "RouterInfo fixture helper failed (${fixture_result})")
  endif()
endfunction()
make_routerinfo(valid-routerinfo.dat)

# A withheld endpoint is still available for diagnostic inspection.
# Empty rule output must not even include the router hash comment.
foreach(profile IN ITEMS hidden unreachable private unpublished mesh)
  make_routerinfo("${profile}-routerinfo.dat" "${profile}")
  run_tool(routerinfo -6 -p "${profile}-routerinfo.dat")
  if(profile STREQUAL "hidden" OR profile STREQUAL "unreachable")
    if(NOT LAST_TOOL_OUTPUT MATCHES "192[.]0[.]2[.]10:12345" OR NOT LAST_TOOL_OUTPUT MATCHES "2001:db8::20:12348")
      message(FATAL_ERROR "The ${profile} fixture must retain concrete addresses")
    endif()
  elseif(profile STREQUAL "private")
    if(NOT LAST_TOOL_OUTPUT MATCHES "10[.]0[.]0[.]1:12345" OR NOT LAST_TOOL_OUTPUT MATCHES "fd00::1:12348")
      message(FATAL_ERROR "The private fixture must reach the firewall address policy")
    endif()
  elseif(profile STREQUAL "mesh")
    if(NOT LAST_TOOL_OUTPUT MATCHES "300::1:12350" OR LAST_TOOL_OUTPUT MATCHES "200::1:12349")
      message(FATAL_ERROR "The mesh slot must require explicit listing selection")
    endif()
  elseif(NOT LAST_TOOL_OUTPUT MATCHES "SSU2:")
    message(FATAL_ERROR "The unpublished fixture must retain an SSU2 slot")
  endif()
  run_tool(routerinfo -6 --firewall=pf "${profile}-routerinfo.dat")
  if(NOT LAST_TOOL_OUTPUT STREQUAL "" OR NOT LAST_TOOL_ERROR MATCHES "no endpoint matched")
    message(FATAL_ERROR "Unexpected ${profile} firewall output")
  endif()
endforeach()
run_tool(routerinfo -y -p mesh-routerinfo.dat)
if(NOT LAST_TOOL_OUTPUT MATCHES "NTCP2: 200::1:12349" OR LAST_TOOL_OUTPUT MATCHES "300::1")
  message(FATAL_ERROR "Mesh listing must work independently of ordinary IPv6")
endif()
run_tool(routerinfo -6 -y --firewall=pf mesh-routerinfo.dat)
if(NOT LAST_TOOL_OUTPUT MATCHES "pass out quick inet6 proto tcp to 200::1 port 12349"
    OR LAST_TOOL_OUTPUT MATCHES "300::1|proto udp")
  message(FATAL_ERROR "Mesh opt-in must select only the NTCP2 endpoint")
endif()

# Positive CLI coverage for IPv6 address selection and both
# legacy/explicit iptables output families. TOOL-012 intentionally keeps
# IPv4 -f bytes stable and prefixes IPv6 commands with ip6tables.
run_tool(routerinfo -6 -p valid-routerinfo.dat)
foreach(expected
    "NTCP2: 192.0.2.10:12345"
    "SSU2: 198.51.100.20:12346"
    "NTCP2: 2001:db8::10:12347"
    "SSU2: 2001:db8::20:12348")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo -6 -p omitted '${expected}'")
  endif()
endforeach()

# The listing reports published addresses even when they are outside
# public address space: it inspects a file, so the transports
# reserved-range admission policy must not hide the documentation ranges
# the fixture uses. -6 alone selects the IPv6 entries.
run_tool(routerinfo -p valid-routerinfo.dat)
foreach(expected "NTCP2: 192.0.2.10:12345" "SSU2: 198.51.100.20:12346")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo -p omitted '${expected}'")
  endif()
endforeach()
string(FIND "${LAST_TOOL_OUTPUT}" "2001:db8::" listing_ipv6)
if(NOT listing_ipv6 EQUAL -1)
  message(FATAL_ERROR "routerinfo listing selected IPv6 without -6")
endif()

run_tool(routerinfo -6 -f valid-routerinfo.dat)
foreach(expected
    " -A OUTPUT -p tcp -d 192.0.2.10 --dport 12345 -j ACCEPT"
    " -A OUTPUT -p udp -d 198.51.100.20 --dport 12346 -j ACCEPT"
    "ip6tables -A OUTPUT -p tcp -d 2001:db8::10 --dport 12347 -j ACCEPT"
    "ip6tables -A OUTPUT -p udp -d 2001:db8::20 --dport 12348 -j ACCEPT")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo -6 -f omitted '${expected}'")
  endif()
endforeach()

run_tool(routerinfo --firewall=iptables valid-routerinfo.dat)
foreach(expected
    "iptables -A OUTPUT -p tcp -d 192.0.2.10 --dport 12345 -j ACCEPT"
    "iptables -A OUTPUT -p udp -d 198.51.100.20 --dport 12346 -j ACCEPT")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo --firewall=iptables omitted '${expected}'")
  endif()
endforeach()
string(FIND "${LAST_TOOL_OUTPUT}" "2001:db8::" ipv6_position)
if(NOT ipv6_position EQUAL -1)
  message(FATAL_ERROR "routerinfo selected IPv6 without -6")
endif()

run_tool(routerinfo -6 --firewall=iptables valid-routerinfo.dat)
foreach(expected
    "iptables -A OUTPUT -p tcp -d 192.0.2.10 --dport 12345 -j ACCEPT"
    "iptables -A OUTPUT -p udp -d 198.51.100.20 --dport 12346 -j ACCEPT"
    "ip6tables -A OUTPUT -p tcp -d 2001:db8::10 --dport 12347 -j ACCEPT"
    "ip6tables -A OUTPUT -p udp -d 2001:db8::20 --dport 12348 -j ACCEPT")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo --firewall=iptables omitted '${expected}'")
  endif()
endforeach()

# Positive nftables, Windows and PF output, including the hash-derived
# comment/label and the family-specific fields.
run_tool(routerinfo --firewall=nftables valid-routerinfo.dat)
foreach(expected
    "nft add rule inet filter output ip daddr 192.0.2.10 tcp dport 12345 accept comment '\"openi2pd NTCP2 "
    "nft add rule inet filter output ip daddr 198.51.100.20 udp dport 12346 accept comment '\"openi2pd SSU2 ")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo --firewall=nftables omitted '${expected}'")
  endif()
endforeach()

run_tool(routerinfo -6 --firewall=nftables --nft-family=ip6 valid-routerinfo.dat valid-routerinfo.dat)
string(REGEX MATCHALL "nft add rule ip6 filter output ip6 daddr " nft_v6_rules "${LAST_TOOL_OUTPUT}")
list(LENGTH nft_v6_rules nft_v6_count)
if(NOT nft_v6_count EQUAL 2 OR LAST_TOOL_OUTPUT MATCHES " ip daddr "
   OR NOT LAST_TOOL_OUTPUT MATCHES "2001:db8::10 tcp dport 12347"
   OR NOT LAST_TOOL_OUTPUT MATCHES "2001:db8::20 udp dport 12348")
  message(FATAL_ERROR "IPv6 nftables output must contain exactly one rule per endpoint")
endif()

run_tool(routerinfo -6 --firewall=nftables --nft-family=ip --nft-family=ip
  --nft-table=i2p-peers --nft-chain=output.v2 valid-routerinfo.dat)
string(FIND "${LAST_TOOL_OUTPUT}" [=[nft add rule ip '"i2p-peers"' '"output.v2"' ip daddr 192.0.2.10 tcp dport 12345 accept comment '"openi2pd NTCP2 ]=] nft_custom)
if(nft_custom EQUAL -1 OR LAST_TOOL_OUTPUT MATCHES " ip6 daddr ")
  message(FATAL_ERROR "Custom nftables names and IPv4 selection must survive argument parsing")
endif()

run_tool(routerinfo --firewall=windows valid-routerinfo.dat)
foreach(expected
    "New-NetFirewallRule"
    "-Name 'openi2pd_NTCP2_v4_"
    "-DisplayName 'openi2pd NTCP2 v4 "
    "-Direction Outbound"
    "-Action Allow"
    "-Protocol TCP"
    "-RemoteAddress '192.0.2.10'"
    "-RemotePort 12345")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo --firewall=windows omitted '${expected}'")
  endif()
endforeach()

run_tool(routerinfo --firewall=pf valid-routerinfo.dat)
foreach(expected
    "pass out quick inet proto tcp to 192.0.2.10 port 12345 keep state label \"openi2pd NTCP2 "
    "pass out quick inet proto udp to 198.51.100.20 port 12346 keep state label \"openi2pd SSU2 ")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo --firewall=pf omitted '${expected}'")
  endif()
endforeach()

run_tool(routerinfo -6 --firewall=pf valid-routerinfo.dat)
foreach(expected
    "pass out quick inet6 proto tcp to 2001:db8::10 port 12347 keep state label \"openi2pd NTCP2 "
    "pass out quick inet6 proto udp to 2001:db8::20 port 12348 keep state label \"openi2pd SSU2 ")
  string(FIND "${LAST_TOOL_OUTPUT}" "${expected}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "routerinfo -6 --firewall=pf omitted '${expected}'")
  endif()
endforeach()

# All three profiles name the same endpoints. Only the public descriptor
# should contribute a header and labels, independent of file order.
set(public_rules "${LAST_TOOL_OUTPUT}")
run_tool(routerinfo -6 --firewall=pf hidden-routerinfo.dat valid-routerinfo.dat unreachable-routerinfo.dat)
if(NOT LAST_TOOL_OUTPUT STREQUAL public_rules OR NOT LAST_TOOL_ERROR STREQUAL "")
  message(FATAL_ERROR "Withheld addresses changed the selected public rules")
endif()

# These CLI refusals return 1. A signal or execution error is a defect.
function(require_rejection result scenario)
  if(NOT "${result}" STREQUAL "1")
    message(FATAL_ERROR "${scenario}: expected exit 1, received ${result}")
  endif()
endfunction()

# Usage errors go to stderr only; explicit help stays on stdout.
# The synopsis starts with argv[0], so compare only its fixed part: a
# needle containing the bare tool name would fail whenever the binary is
# addressed through a build path (Windows ".exe", MSYS2 prefix).
execute_process(COMMAND "${TOOLS_DIR}/routerinfo${EXE}"
  RESULT_VARIABLE usage_result OUTPUT_VARIABLE usage_output ERROR_VARIABLE usage_error)
i2pd_require_clean_stderr(usage_error)
if(NOT usage_result EQUAL 1)
  message(FATAL_ERROR "routerinfo without operands exited ${usage_result}")
endif()
if(NOT usage_output STREQUAL "")
  message(FATAL_ERROR "routerinfo usage error wrote to stdout")
endif()
string(FIND "${usage_error}" "usage: " usage_position)
if(usage_position EQUAL -1)
  message(FATAL_ERROR "routerinfo usage error did not reach stderr")
endif()
string(FIND "${usage_error}" "[-6] [-p] [-y] [--firewall=BACKEND] [NFT OPTIONS]" usage_synopsis)
if(usage_synopsis EQUAL -1)
  message(FATAL_ERROR "routerinfo usage error is missing the synopsis")
endif()

# Require the intended failure, not an unrelated input error. Never
# copy the child's operands, buffered output or diagnostics to the report.
function(reject_routerinfo diagnostic)
  execute_process(COMMAND "${TOOLS_DIR}/routerinfo${EXE}" ${ARGN}
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
  i2pd_require_clean_stderr(error)
  require_rejection("${result}" "routerinfo ${diagnostic}")
  if(NOT output STREQUAL "" OR NOT error STREQUAL "routerinfo: ${diagnostic}\n")
    message(FATAL_ERROR "Unexpected routerinfo refusal for ${diagnostic}")
  endif()
endfunction()

# Every backend and the address listing must discard a buffered success
# after an invalid second operand. A refused file is identified by index.
file(WRITE "${WORK}/malformed-routerinfo.dat" "not a RouterInfo\n")
make_routerinfo(bad-signature.dat bad-signature)
foreach(mode IN ITEMS -p -f --firewall=iptables --firewall=nftables --firewall=windows --firewall=pf)
  reject_routerinfo("malformed or invalid RouterInfo at input 2"
    "${mode}" valid-routerinfo.dat malformed-routerinfo.dat)
  reject_routerinfo("malformed or invalid RouterInfo at input 2"
    "${mode}" valid-routerinfo.dat bad-signature.dat)
endforeach()
file(WRITE "${WORK}/empty-routerinfo.dat" "")
string(REPEAT "x" 4097 oversized)
file(WRITE "${WORK}/oversized-routerinfo.dat" "${oversized}")
reject_routerinfo("cannot read input 1" --firewall=pf empty-routerinfo.dat)
foreach(file IN ITEMS empty-routerinfo.dat oversized-routerinfo.dat missing-routerinfo.dat .)
  reject_routerinfo("cannot read input 2" --firewall=pf valid-routerinfo.dat "${file}")
endforeach()
if(UNIX)
  file(CREATE_LINK "${WORK}/valid-routerinfo.dat" "${WORK}/symlink.dat" SYMBOLIC)
  if(NOT IS_SYMLINK "${WORK}/symlink.dat" OR NOT EXISTS "${WORK}/symlink.dat")
    message(FATAL_ERROR "RouterInfo symlink must point to a readable fixture")
  endif()
  file(COPY_FILE "${WORK}/valid-routerinfo.dat" "${WORK}/copy.dat")
  file(CREATE_LINK "${WORK}/copy.dat" "${WORK}/hardlink.dat")
  foreach(file IN ITEMS symlink.dat hardlink.dat)
    reject_routerinfo("cannot read input 2" --firewall=pf valid-routerinfo.dat "${file}")
  endforeach()
endif()

reject_routerinfo("unknown firewall backend" --firewall=bogus)
reject_routerinfo("conflicting firewall backends" --firewall=pf --firewall=windows valid-routerinfo.dat)
reject_routerinfo("-f cannot be combined with --firewall" -f --firewall=pf valid-routerinfo.dat)
reject_routerinfo("-f cannot be combined with --firewall" -f --firewall=pf)
reject_routerinfo("nftables options cannot be combined with -f" -f --nft-family=ip valid-routerinfo.dat)
reject_routerinfo("-y firewall rules require -6" -y --firewall=pf valid-routerinfo.dat)
reject_routerinfo("nftables options require --firewall=nftables" --nft-family=ip valid-routerinfo.dat)
reject_routerinfo("nftables options require --firewall=nftables"
  --firewall=pf --nft-chain=output valid-routerinfo.dat)
reject_routerinfo("--nft-family=ip6 requires -6" --firewall=nftables --nft-family=ip6 valid-routerinfo.dat)
reject_routerinfo("nft family must be inet, ip or ip6" --firewall=nftables --nft-family=inet6 valid-routerinfo.dat)
reject_routerinfo("invalid nft table or chain name" --firewall=nftables "--nft-table=bad\;name" valid-routerinfo.dat)
reject_routerinfo("invalid nft table or chain name" --firewall=nftables --nft-chain=input valid-routerinfo.dat)
reject_routerinfo("conflicting nftables options"
  -6 --firewall=nftables --nft-family=ip --nft-family=inet valid-routerinfo.dat)
reject_routerinfo("conflicting nftables options"
  --firewall=nftables --nft-table=filter --nft-table=other valid-routerinfo.dat)
reject_routerinfo("conflicting nftables options"
  --firewall=nftables --nft-chain=output --nft-chain=other valid-routerinfo.dat)

execute_process(COMMAND "${TOOLS_DIR}/routerinfo${EXE}" --unknown=private-operand
  WORKING_DIRECTORY "${WORK}"
  RESULT_VARIABLE unknown_result OUTPUT_VARIABLE unknown_output ERROR_VARIABLE unknown_error)
i2pd_require_clean_stderr(unknown_error)
require_rejection("${unknown_result}" "unknown routerinfo option")
if(NOT unknown_output STREQUAL "" OR NOT unknown_error MATCHES "^usage: " OR unknown_error MATCHES "private-operand")
  message(FATAL_ERROR "Unknown options must give usage without reflecting the operand")
endif()

# vain: help and validation paths only; never start a search in the
# smoke test.
run_tool(vain --help)
if(NOT LAST_TOOL_OUTPUT MATCHES "--multiplymode" OR NOT LAST_TOOL_OUTPUT MATCHES "--threads")
  message(FATAL_ERROR "vain help is incomplete")
endif()

execute_process(COMMAND "${TOOLS_DIR}/vain${EXE}" -t 0 example
  RESULT_VARIABLE bad_threads)
require_rejection("${bad_threads}" "zero thread count")

execute_process(COMMAND "${TOOLS_DIR}/vain${EXE}" -r "("
  RESULT_VARIABLE bad_regex)
require_rejection("${bad_regex}" "invalid regular expression")

execute_process(COMMAND "${TOOLS_DIR}/vain${EXE}" "NOT-BASE32"
  RESULT_VARIABLE bad_prefix)
require_rejection("${bad_prefix}" "invalid base32 prefix")

execute_process(COMMAND "${TOOLS_DIR}/vain${EXE}" -s ECDSA-P256 example
  RESULT_VARIABLE bad_signature)
require_rejection("${bad_signature}" "unsupported signature type")

file(REMOVE_RECURSE "${WORK}")

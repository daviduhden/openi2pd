# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: guard JSON-RPC diagnostic boundaries.
#
# Field names and parse exceptions can contain caller-supplied data.

set(unsafe [=[LogPrint[ \t]*[(][^;]*(\*method|it(->|[.])first|ex[.]what|params[.])]=])
foreach(operand IN ITEMS "*method" "it.first" "it->first" "ex.what ()" "params.data ()")
  set(example "LogPrint (eLogError, \"Rejected field\", ${operand})")
  if(NOT example MATCHES "${unsafe}")
    message(FATAL_ERROR "Control log guard missed a synthetic operand")
  endif()
endforeach()
foreach(unit IN ITEMS I2PControl I2PControlHandlers)
  file(READ "${PROJECT_ROOT}/daemon/${unit}.cpp" source)
  if(source MATCHES "${unsafe}")
    message(FATAL_ERROR "${unit} logs an untrusted request operand")
  endif()
endforeach()

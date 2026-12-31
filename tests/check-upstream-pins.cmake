# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check upstream pins.
#
# Compile-free equality check between the synchronization script, the
# documentation tables and the interoperability reference checker. It
# never clones, fetches or executes anything.
#

# Quoted field names are literals, even when variables share their names.
cmake_policy(SET CMP0054 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing upstream pin file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(extract text pattern description out_var)
  string(REGEX REPLACE ".*${pattern}.*" "\\1" value "${text}")
  if(value STREQUAL text OR value STREQUAL "")
    message(FATAL_ERROR "cannot extract ${description}")
  endif()
  string(LENGTH "${value}" value_length)
  if(NOT value_length EQUAL 40)
    message(FATAL_ERROR "${description} is not a 40-character commit: ${value}")
  endif()
  set(${out_var} "${value}" PARENT_SCOPE)
endfunction()

read_required("${PROJECT_ROOT}/contrib/upstream/sync.sh" sync)
read_required("${PROJECT_ROOT}/docs/upstream-sync.md" sync_doc)
read_required("${PROJECT_ROOT}/docs/tools/provenance.md" tools_doc)
read_required("${PROJECT_ROOT}/tests/interop/check-reference.sh" interop)
read_required("${PROJECT_ROOT}/tests/interop/FIXTURES.md" fixtures)
read_required("${PROJECT_ROOT}/.agents/audits/interoperability/INTEROPERABILITY.md" interop_doc)

extract("${sync}" "DOCS_COMMIT=([0-9a-f]+)" "DOCS_COMMIT" docs_commit)
extract("${sync}" "TOOLS_COMMIT=([0-9a-f]+)" "TOOLS_COMMIT" tools_commit)
extract("${interop}" "\\$commit\" = \"([0-9a-f]+)\"" "Java commit" java_commit)

foreach(doc IN ITEMS sync_doc tools_doc)
  if(doc STREQUAL "sync_doc")
    set(text "${sync_doc}")
    set(label "upstream-sync.md")
  elseif(doc STREQUAL "interop_doc")
    set(text "${interop_doc}")
    set(label "INTEROPERABILITY.md")
  elseif(doc STREQUAL "fixtures")
    set(text "${fixtures}")
    set(label "tests/interop/FIXTURES.md")
  else()
    set(text "${tools_doc}")
    set(label "docs/tools/provenance.md")
  endif()
  if(label STREQUAL "docs/tools/provenance.md")
    string(FIND "${text}" "${tools_commit}" position)
    if(position EQUAL -1)
      message(FATAL_ERROR "${label} does not pin i2pd-tools ${tools_commit}")
    endif()
  else()
    string(FIND "${text}" "${docs_commit}" position)
    if(position EQUAL -1)
      message(FATAL_ERROR "${label} does not pin i2pd-docs ${docs_commit}")
    endif()
  endif()
endforeach()

read_required("${PROJECT_ROOT}/.github/workflows/build-linux.yml" linux_workflow)
read_required("${PROJECT_ROOT}/.agents/audits/feature-parity/FEATURE-PARITY.md" parity_doc)
extract("${interop}" "\\$tag_object\" = \"([0-9a-f]+)\"" "Java tag object" java_object)

function(require_pin source needle)
  string(FIND "${${source}}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${source} is missing the active pin ${needle}")
  endif()
endfunction()

set(java_tag "i2p-2.14.1")
require_pin(interop "\ntag=${java_tag}\n")
require_pin(linux_workflow "refs/tags/${java_tag}:refs/tags/${java_tag}\n")
require_pin(linux_workflow "checkout --detach refs/tags/${java_tag}\n")
foreach(source IN ITEMS interop_doc parity_doc)
  require_pin(${source} "| Current target tag | `${java_tag}` |")
  require_pin(${source} "| Target commit (peeled tag) | `${java_commit}` |")
  require_pin(${source} "| Tag object | `${java_object}` |")
endforeach()
require_pin(fixtures "current compatibility target is I2P Java `${java_tag}`, commit\n`${java_commit}`")

# Java 2.14.1 publishes I2P API/netdb version 0.9.71. Keep the source
# constant and the parity reference agreement compile-free pinned.
read_required("${PROJECT_ROOT}/libi2pd/version.h" version_header)
read_required("${PROJECT_ROOT}/.agents/audits/feature-parity/reference.md" parity_reference)
require_pin(version_header "#define I2P_VERSION_MAJOR 0\n")
require_pin(version_header "#define I2P_VERSION_MINOR 9\n")
require_pin(version_header "#define I2P_VERSION_MICRO 71\n")
require_pin(parity_reference "| Published I2P API/netdb version | `0.9.71`")

message(STATUS "upstream-pins-static: docs ${docs_commit}, tools ${tools_commit}, Java ${java_tag} ${java_commit}, I2P 0.9.71")

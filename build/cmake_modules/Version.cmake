# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: Version.
#
# Configures build and manual CI integration.
#

# Read the product triple independently of the I2P wire version.
function(set_version version_file output_var)
    set(parts "")
    foreach(field IN ITEMS MAJOR MINOR MICRO)
        file(STRINGS "${version_file}" rows REGEX "^#define I2PD_VERSION_${field} ")
        list(LENGTH rows count)
        if(NOT count EQUAL 1 OR NOT rows MATCHES "^#define I2PD_VERSION_${field} (0|[1-9][0-9]*)$")
            message(FATAL_ERROR "Missing, duplicate or invalid product ${field}")
        endif()
        list(APPEND parts "${CMAKE_MATCH_1}")
    endforeach()
    list(JOIN parts "." product)
    set(${output_var} "${product}" PARENT_SCOPE)
endfunction()

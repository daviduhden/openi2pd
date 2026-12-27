/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: api.
 * cgo compiles capi.cpp alongside the SWIG bindings. Supply the CMake
 * archive directory in CGO_LDFLAGS (for example -L/opt/i2pd/lib).
 * Linux consumers need the same Boost.Program_options, OpenSSL and
 * zlib installations as the native build.
 *
 */

package api

/*
#cgo CXXFLAGS: -std=c++23 -Wall -Wextra -pedantic
#cgo LDFLAGS: -li2pd -lboost_program_options -lssl -lcrypto -lz -lpthread -lstdc++
#cgo linux LDFLAGS: -latomic
*/
import "C"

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
#include <limits.h>
#include <stdlib.h>
#include "capi.h"
*/
import "C"

import (
	"errors"
	"strings"
	"unsafe"
)

func validCount(n int) bool {
	// Reserve the null terminator even on a 32-bit Go host.
	return n >= 0 && n < C.INT_MAX
}

// InitI2P initializes one embedded router. If args is nonempty, its first
// entry is the program name. Pass nil for the default configuration.
// No argument or provider diagnostic is copied into the returned error.
func InitI2P(args []string, name string) error {
	if !validCount(len(args)) || name == "" || strings.IndexByte(name, 0) >= 0 {
		return errors.New("invalid router initialization arguments")
	}
	for _, arg := range args {
		if strings.IndexByte(arg, 0) >= 0 {
			return errors.New("router argument contains an embedded NUL")
		}
	}

	// The vector contains only C allocations and its trailing nil. The
	// synchronous C call neither retains the vector nor any of its entries.
	argv := make([]*C.char, len(args)+1)
	defer func() {
		for _, arg := range argv[:len(args)] {
			C.free(unsafe.Pointer(arg))
		}
	}()
	for i, arg := range args {
		argv[i] = C.CString(arg)
	}
	app := C.CString(name)
	defer C.free(unsafe.Pointer(app))
	if C.C_TryInitI2P(C.int(len(args)), &argv[0], app) != 1 {
		return errors.New("router initialization failed")
	}
	return nil
}

// C_InitI2P preserves the legacy SWIG signature. argv must point to the
// first of argc contiguous Go strings for the duration of this call.
// Deprecated: use InitI2P for bounds checking and error reporting.
func C_InitI2P(argc int, argv *string, appName string) {
	if !validCount(argc) || (argc != 0 && argv == nil) {
		return
	}
	_ = InitI2P(unsafe.Slice(argv, argc), appName)
}

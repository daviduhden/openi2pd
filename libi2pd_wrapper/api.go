/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: api.
 *
 * Go cgo package that supplies the compile and link flags for the C++
 * libi2pdwrapper, libi2pd and libi2pdlang static archives. The flags
 * expect those archives at the repository root, a C++23 compiler with
 * the repository headers, and host Boost, OpenSSL, zlib and libstdc++
 * libraries. Keep this list synchronized with library dependencies and
 * use capi.h/api.swigcxx as the stable C ABI boundary.
 *
 */

package api

/*
#cgo CXXFLAGS: -std=c++23 -I${SRCDIR}/../i18n -I${SRCDIR}/../libi2pd_client -I${SRCDIR}/../libi2pd -g -Wall -Wextra -Wno-unused-parameter -pedantic -Wno-psabi -fPIC -D__AES__ -maes
#cgo LDFLAGS: ${SRCDIR}/../libi2pdwrapper.a ${SRCDIR}/../libi2pd.a ${SRCDIR}/../libi2pdlang.a -latomic -lssl -lcrypto -lz -lboost_system -lboost_date_time -lboost_filesystem -lboost_program_options -lpthread -lstdc++
*/
import "C"

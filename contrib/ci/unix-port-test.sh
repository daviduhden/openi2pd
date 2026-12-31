#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Run as the disposable build user. Keep everything except named case
# verdicts and the last build phase in private scratch space.

set -eu
umask 077
# Disable core dumps where the platform supports the XSI form.
# shellcheck disable=SC3045
ulimit -c 0
[ "$#" -eq 2 ]
[ "$(id -u)" -ne 0 ]
[ "$(uname -s)" = "$1" ]
system=$1
reports=$2
case "$reports" in
  /*) mkdir "$reports" ;;
  *) exit 2 ;;
esac
phase=setup
finish_port_build() {
  result=$?
  trap - 0
  printf '{"system":"%s","phase":"%s","exit":%s}\n' "$system" "$phase" "$result" > "$reports/status.json"
  exit "$result"
}
trap finish_port_build 0

source_tree=$(pwd -P)
# Keep the full build and staged install off a guest's memory-backed /tmp.
work=$(mktemp -d "$HOME/port.XXXXXXXX")
work=$(cd "$work" && pwd -P)
HOME="$work/home"
TMPDIR="$work/tmp"
export HOME TMPDIR
mkdir "$HOME" "$TMPDIR"
export TERM=xterm-256color
case "$system" in
  FreeBSD)
    PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
    CC=clang
    CXX=clang++
    CMAKE_PREFIX_PATH=/usr/local
    PKG_CONFIG_PATH=/usr/local/libdata/pkgconfig:/usr/local/lib/pkgconfig
    OPENSSL_ROOT_DIR=/usr
    ;;
  NetBSD)
    # NetBSD 11 has GCC 12 in base. Select pkgsrc GCC 14 for C++23
    # and keep its runtime visible after CMake replaces the build RPATH.
    PATH=/usr/pkg/gcc14/bin:/usr/pkg/bin:/usr/bin:/bin:/usr/sbin:/sbin
    CC=/usr/pkg/gcc14/bin/gcc
    CXX=/usr/pkg/gcc14/bin/g++
    CMAKE_PREFIX_PATH=/usr/pkg
    PKG_CONFIG_PATH=/usr/pkg/lib/pkgconfig
    OPENSSL_ROOT_DIR=/usr/pkg
    LDFLAGS="-Wl,-rpath,/usr/pkg/gcc14/lib -Wl,-rpath,/usr/pkg/lib"
    export LDFLAGS
    ;;
  Darwin)
    CC=clang
    CXX=clang++
    OPENSSL_ROOT_DIR=$(brew --prefix openssl@3)
    curses=$(brew --prefix ncurses)
    boost=$(brew --prefix boost)
    CMAKE_PREFIX_PATH=$curses:$OPENSSL_ROOT_DIR:$boost
    PKG_CONFIG_PATH=$curses/lib/pkgconfig:$OPENSSL_ROOT_DIR/lib/pkgconfig
    ;;
  *) exit 2 ;;
esac
export CC CXX PATH CMAKE_PREFIX_PATH PKG_CONFIG_PATH OPENSSL_ROOT_DIR
# The project accepts CMake 3.24. This campaign needs the exact-name
# selector introduced in CTest 3.29 before it can run any tests.
ctest --help > "$work/ctest-help"
if ! grep -q -e '--tests-from-file' "$work/ctest-help"; then
  printf '%s\n' 'Experimental Unix tests require CTest 3.29 or newer' >&2
  exit 2
fi
build=$work/build
stage=$work/stage
phase=configure
cmake -S "$source_tree/build" -B "$build" -G Ninja \
  -DI2PD_EXPERIMENTAL_UNIX=ON -DI2PD_SERVICE_MANAGER=none \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_INSTALL_MANDIR=share/man \
  -DI2PD_OPENSSL_EXPECT=OpenSSL -DOPENSSL_ROOT_DIR="$OPENSSL_ROOT_DIR" \
  -DI2PD_BUILD_TUI=ON -DI2PD_TUI_REQUIRED=ON -DWITH_UPNP=OFF \
  -DWITH_TORRENTS=ON -DI2PD_BUILD_MAIL=ON -DI2PD_BUILD_IRC=ON \
  -DI2PD_APPLICATIONS_REQUIRED=ON -DI2PD_REQUIRE_PERL=ON \
  -DBUILD_TESTING=ON -DWITH_HARDENING=ON
phase=build
cmake --build "$build" --parallel 2
phase=stage
DESTDIR="$stage" cmake --install "$build"
for program in i2pd i2pd-tui i2pd-mail i2pd-irc; do
  test -x "$stage/usr/local/bin/$program"
  test -s "$stage/usr/local/share/man/man1/$program.1"
done

# This native selection is deliberately separate from the full
# supported-platform suites. A skip or an omitted target fails it.
phase=ctest
perl "$source_tree/tests/interop/check-ctest-verdicts.pl" --unix-tests "$system" > "$work/required-tests"
test -s "$work/required-tests"
test_result=0
# Keep captured output in private scratch even on a failed assertion.
unset CTEST_OUTPUT_ON_FAILURE
ctest --test-dir "$build" -j 1 --no-tests=error \
  --tests-from-file "$work/required-tests" --output-junit "$work/cases.xml" || test_result=$?
# An early CTest failure can leave no XML. Retain its status and also
# reject a successful return without a complete report.
verdict_result=1
if [ -s "$work/cases.xml" ]; then
  phase=verdicts
  verdict_result=0
  perl "$source_tree/tests/interop/check-ctest-verdicts.pl" --summary-junit \
    "$work/cases.xml" --unix-tests "$system" > "$reports/ctest.xml" || verdict_result=$?
fi
if [ "$test_result" -ne 0 ]; then
  phase=ctest
  exit "$test_result"
fi
[ "$verdict_result" -eq 0 ] || exit "$verdict_result"
test -s "$reports/ctest.xml"
phase=complete

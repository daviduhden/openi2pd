#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Recheck every mandatory worker case without supplementary groups.
# This entry point is for ephemeral Linux runners with passwordless sudo.

set -eu
umask 077
# Disable core dumps where the platform supports the XSI form.
# shellcheck disable=SC3045
ulimit -c 0
[ "$#" -eq 3 ]
build=$1
profile=$2
summary=$3
uid=$(id -u)
gid=$(id -g)
[ "$uid" -ne 0 ] && [ "$gid" -ne 0 ] || exit 2
ctest_bin=$(command -v ctest)
case "$ctest_bin" in
  /*) ;;
  *) exit 2 ;;
esac
# WITH_TORRENTS=OFF removes the client and DHT fixture. The storage role,
# IPC and lifecycle tests are still built in that configuration.
set -- test-privsep-worker-identity test-privsep-credentials \
  test-torrent-storage-worker test-torrent-storage-lifecycle \
  test-router-storage test-datastorage-worker test-datastorage-client
case "$profile" in
  full) set -- "$@" test-torrents-dht-persistence ;;
  reduced) ;;
  *) exit 2 ;;
esac
pattern=$(IFS='|'; printf '%s' "$*")
raw=$(mktemp "${RUNNER_TEMP:?}/worker-verdict.XXXXXXXX")
trap 'rm -f "$raw"' 0
# Drop privilege before restoring the selected toolchain environment.
# The same runtime paths must be used by both TSan passes. Leave an
# unset modules path unset so OpenSSL uses its compiled-in directory.
result=0
sudo -n /usr/bin/setpriv --reuid="$uid" --regid="$gid" \
  --clear-groups --bounding-set=-all --inh-caps=-all --ambient-caps=-all \
  --no-new-privs /usr/bin/env -i PATH="$PATH" HOME="$HOME" \
  TMPDIR="${TMPDIR:-/tmp}" \
  OPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-}" \
  LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}" \
  ${OPENSSL_MODULES:+OPENSSL_MODULES="$OPENSSL_MODULES"} \
  ASAN_OPTIONS="${ASAN_OPTIONS:-}" UBSAN_OPTIONS="${UBSAN_OPTIONS:-}" \
  TSAN_OPTIONS="${TSAN_OPTIONS:-}" LSAN_OPTIONS="${LSAN_OPTIONS:-}" \
  ASAN_SYMBOLIZER_PATH="${ASAN_SYMBOLIZER_PATH:-}" \
  "$ctest_bin" --test-dir "$build" -j 1 --output-on-failure \
  -R "^($pattern)$" --no-tests=error --output-junit "$raw" || result=$?
# CTest can return success for a skipped test or an incomplete selection.
# Keep the CTest result even if the XML supplied all expected names.
perl tests/interop/check-ctest-verdicts.pl --summary-junit "$raw" "$@" > "$summary"
exit "$result"

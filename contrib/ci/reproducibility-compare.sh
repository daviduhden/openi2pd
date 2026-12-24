#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: compare two independent package artifact directories.
#
# Compares package artifacts by SHA-256 and runs diffoscope for every matched
# package artifact pair. It writes a machine-readable comparison report and
# exits non-zero when any package artifact differs, never claiming
# reproducibility from a partial run.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'reproducibility-compare: %s\n' "$*" >&2
  exit 1
}

if [ "$#" -ne 3 ]; then
  fail "usage: reproducibility-compare.sh DIR_A DIR_B REPORT_DIR"
fi

dir_a=$1
dir_b=$2
report_dir=$3
[ -d "$dir_a" ] || fail "missing first artifact directory: $dir_a"
[ -d "$dir_b" ] || fail "missing second artifact directory: $dir_b"
case "$report_dir" in
  /*) ;;
  *) report_dir="$PWD/$report_dir" ;;
esac
mkdir -p "$report_dir"
report_dir="$(cd "$report_dir" && pwd)"
command -v diffoscope >/dev/null 2>&1 ||
  fail "diffoscope is required for reproducibility comparison"

is_artifact() {
  # .changes and .buildinfo carry dpkg-genbuildinfo's wall-clock Build-Date
  # (and .changes embeds the buildinfo checksum), so compare the actual
  # binary and source package artifacts instead.
  case "$1" in
    *.deb | *.ddeb | *.udeb | *.dsc | \
      *.orig.tar.* | *.debian.tar.* | *.tar.gz | *.tar.xz | *.tar.zst)
      return 0
      ;;
  esac
  return 1
}

list_artifacts() {
  local directory=$1 relative
  while IFS= read -r relative; do
    if is_artifact "$relative"; then
      printf '%s\n' "$relative"
    fi
  done < <(
    cd "$directory"
    find . -type f -printf '%P\n' | LC_ALL=C sort
  )
}

list_artifacts "$dir_a" >"$report_dir/artifacts-a.txt"
list_artifacts "$dir_b" >"$report_dir/artifacts-b.txt"
[ -s "$report_dir/artifacts-a.txt" ] ||
  fail "no package artifacts found in $dir_a"
if ! diff -u "$report_dir/artifacts-a.txt" "$report_dir/artifacts-b.txt" \
  >"$report_dir/artifact-list.diff"; then
  fail "artifact sets differ between the two builds"
fi

overall=identical
diffoscope_failures=0
: >"$report_dir/comparison.txt"
: >"$report_dir/SHA256SUMS.a"
: >"$report_dir/SHA256SUMS.b"
while IFS= read -r relative; do
  [ -n "$relative" ] || continue
  file_a="$dir_a/$relative"
  file_b="$dir_b/$relative"
  sha_a="$(sha256sum "$file_a" | awk '{print $1}')"
  sha_b="$(sha256sum "$file_b" | awk '{print $1}')"
  safe_name="${relative//\//_}"
  report_file="$report_dir/diffoscope-$safe_name.txt"
  if timeout --kill-after=30s 900s diffoscope --text "$report_file" \
    "$file_a" "$file_b" >/dev/null 2>"$report_file.stderr"; then
    diffoscope_status=0
  else
    diffoscope_status=$?
  fi
  if [ "$diffoscope_status" -eq 1 ] && [ "$sha_a" = "$sha_b" ]; then
    diffoscope_status=1
  fi
  if [ "$sha_a" = "$sha_b" ]; then
    status=identical
  else
    status=different
    overall=different
  fi
  if [ "$diffoscope_status" -ne 0 ]; then
    diffoscope_failures=$((diffoscope_failures + 1))
    if [ "$status" = identical ]; then
      overall=unverified
    fi
  fi
  printf 'file=%s status=%s sha256_a=%s sha256_b=%s diffoscope_status=%s\n' \
    "$relative" "$status" "$sha_a" "$sha_b" "$diffoscope_status" \
    >>"$report_dir/comparison.txt"
  printf '%s  %s\n' "$sha_a" "$relative" >>"$report_dir/SHA256SUMS.a"
  printf '%s  %s\n' "$sha_b" "$relative" >>"$report_dir/SHA256SUMS.b"
done <"$report_dir/artifacts-a.txt"

diffoscope_version="$(diffoscope --version 2>&1 | head -n 1 || true)"
{
  printf 'reproducibility=%s\n' "$overall"
  printf 'diffoscope=%s\n' "$diffoscope_version"
  printf 'diffoscope_failures=%s\n' "$diffoscope_failures"
  printf 'scope=package-artifacts-only\n'
} >>"$report_dir/comparison.txt"
if [ "$overall" = different ]; then
  fail "package artifacts differ between the two builds"
fi
if [ "$diffoscope_failures" -ne 0 ]; then
  fail "diffoscope failed or timed out for $diffoscope_failures package artifact pair(s)"
fi

printf 'reproducibility-compare: all package artifacts are identical\n'

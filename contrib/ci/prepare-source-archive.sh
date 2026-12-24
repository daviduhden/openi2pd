#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: deterministic source archive preparation for manual packaging.
#
# Builds the checked-out commit as two byte-identical git archive streams,
# compares them, writes the source archive, matching temporary checksum
# manifest and reproducibility record, and exports the metadata through
# GITHUB_ENV when running in Actions. It never downloads a release asset and
# never modifies the tracked contrib/rpm/source.sha256 manifest.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'prepare-source-archive: %s\n' "$*" >&2
  exit 1
}

output_arg="${1:-dist}"
output_dir="$output_arg"
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$repo_root"

revision="$(git rev-parse HEAD)"
if [ -n "${GITHUB_SHA:-}" ]; then
  [ "$revision" = "$GITHUB_SHA" ] ||
    fail "checkout HEAD $revision does not match GITHUB_SHA $GITHUB_SHA"
fi

version="$(
  awk '
    /^#define I2PD_VERSION_MAJOR[[:space:]]/ { major = $3 }
    /^#define I2PD_VERSION_MINOR[[:space:]]/ { minor = $3 }
    /^#define I2PD_VERSION_MICRO[[:space:]]/ { micro = $3 }
    END {
      if (major == "" || minor == "" || micro == "") exit 1
      print major "." minor "." micro
    }
  ' libi2pd/version.h
)" || fail "cannot determine product version from libi2pd/version.h"
case "$version" in
  *[!0-9.]* | *..* | .* | *.) fail "invalid product version: $version" ;;
esac

case "$output_dir" in
  /*) ;;
  *) output_dir="$repo_root/$output_dir" ;;
esac
prefix="openi2pd-$version"
mkdir -p "$output_dir"
archive_rel="$output_arg/$prefix-source.tar.gz"
work_dir="$(mktemp -d "${RUNNER_TEMP:-/tmp}/openi2pd-source.XXXXXX")"
cleanup() {
  local rc=$?
  trap - EXIT
  rm -rf -- "$work_dir"
  exit "$rc"
}
trap cleanup EXIT

for copy in 1 2; do
  git archive --format=tar --prefix="$prefix/" HEAD |
    gzip -n >"$work_dir/$copy.tar.gz"
done
cmp "$work_dir/1.tar.gz" "$work_dir/2.tar.gz"
gzip -t "$work_dir/1.tar.gz"

archive="$output_dir/$prefix-source.tar.gz"
mv -- "$work_dir/1.tar.gz" "$archive"
sha="$(sha256sum "$archive" | awk '{print $1}')"
case "$sha" in
  '' | *[!0-9a-f]*) fail "unexpected sha256sum output for source archive" ;;
esac
if [ "${#sha}" -ne 64 ]; then
  fail "unexpected sha256sum length for source archive"
fi
printf '%s  %s\n' "$sha" "$(basename "$archive")" \
  >"$output_dir/source.sha256"

gzip -dc "$archive" >"$work_dir/commit-check.tar"
tar_commit="$(git get-tar-commit-id <"$work_dir/commit-check.tar")"
[ "$tar_commit" = "$revision" ] ||
  fail "archive commit id $tar_commit does not match HEAD $revision"

epoch="$(git show -s --format=%ct HEAD)"
case "$epoch" in
  '' | *[!0-9]*) fail "invalid commit timestamp: $epoch" ;;
esac

cat >"$output_dir/source-reproducibility.txt" <<EOF
source_origin=checked-out-commit-archive
source_revision=$revision
source_archive=$(basename "$archive")
source_archive_sha256=$sha
source_date_epoch=$epoch
archive_prefix=$prefix
archive_copies_identical=yes
EOF

{
  printf 'I2PD_VERSION=%s\n' "$version"
  printf 'SOURCE_ARCHIVE=%s\n' "$archive_rel"
  printf 'SOURCE_SHA256_FILE=%s\n' "$output_arg/source.sha256"
  printf 'SOURCE_REVISION=%s\n' "$revision"
  printf 'SOURCE_DATE_EPOCH=%s\n' "$epoch"
} >>"${GITHUB_ENV:-/dev/null}"

printf 'prepare-source-archive: %s sha256=%s commit=%s\n' \
  "$archive" "$sha" "$revision"

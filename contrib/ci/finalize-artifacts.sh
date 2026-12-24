#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: packaging artifact finalization.
#
# Writes BUILDINFO and SHA256SUMS for a packaging evidence directory and
# verifies the checksums. The helper records run provenance only; it never
# uploads, signs or publishes a package.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'finalize-artifacts: %s\n' "$*" >&2
  exit 1
}

if [ "$#" -lt 3 ] || [ "$#" -gt 4 ]; then
  fail "usage: finalize-artifacts.sh OUTPUT_DIR PLATFORM VARIANT [IMAGE]"
fi

output_dir=$1
platform=$2
variant=$3
image=${4:-unavailable}

case "$platform" in
  *[!A-Za-z0-9._-]* | '') fail "invalid platform label: $platform" ;;
esac
case "$variant" in
  *[!A-Za-z0-9._-]* | '') fail "invalid variant label: $variant" ;;
esac

original_pwd=$PWD
case "$output_dir" in
  /*) ;;
  *) output_dir="$original_pwd/$output_dir" ;;
esac
mkdir -p "$output_dir"
output_dir="$(cd "$output_dir" && pwd)"

mkdir -p "$output_dir"
source_archive_sha=unavailable
if [ -n "${SOURCE_ARCHIVE:-}" ]; then
  case "$SOURCE_ARCHIVE" in
    /*) source_archive_path="$SOURCE_ARCHIVE" ;;
    *) source_archive_path="$original_pwd/$SOURCE_ARCHIVE" ;;
  esac
  if [ -f "$source_archive_path" ]; then
    source_archive_sha="$(sha256sum "$source_archive_path" | awk '{print $1}')"
  fi
fi

{
  printf 'package=i2pd\n'
  printf 'version=%s\n' "${I2PD_VERSION:-unavailable}"
  printf 'platform=%s\n' "$platform"
  printf 'variant=%s\n' "$variant"
  printf 'image=%s\n' "$image"
  printf 'revision=%s\n' "${GITHUB_SHA:-unavailable}"
  printf 'source_revision=%s\n' "${SOURCE_REVISION:-${GITHUB_SHA:-unavailable}}"
  printf 'source_archive=%s\n' "${SOURCE_ARCHIVE:-unavailable}"
  printf 'source_archive_sha256=%s\n' "$source_archive_sha"
  printf 'source_date_epoch=%s\n' "${SOURCE_DATE_EPOCH:-unavailable}"
  printf 'repository=%s\n' "${GITHUB_REPOSITORY:-unavailable}"
  printf 'workflow=%s\n' "${GITHUB_WORKFLOW:-unavailable}"
  printf 'run_id=%s\n' "${GITHUB_RUN_ID:-unavailable}"
  printf 'run_attempt=%s\n' "${GITHUB_RUN_ATTEMPT:-unavailable}"
  printf 'publication=evidence-only\n'
} >"$output_dir/BUILDINFO"

(
  cd "$output_dir"
  mapfile -d '' -t files < <(
    find . -type f ! -name SHA256SUMS -printf '%P\0' | LC_ALL=C sort -z
  )
  ((${#files[@]} > 0)) || fail "no artifacts to checksum in $output_dir"
  sha256sum -- "${files[@]}" >SHA256SUMS
  sha256sum -c SHA256SUMS >/dev/null
)

chmod -R a+rX "$output_dir"
printf 'finalize-artifacts: %s (%s/%s) checksummed\n' \
  "$output_dir" "$platform" "$variant"

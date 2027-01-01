#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Fedora RPM build and metadata validation.
#
# Runs inside a Fedora container as root. Installs the build tools with
# dnf, verifies the locally supplied source archive against the supplied
# source SHA-256 manifest, builds the source and binary RPMs from
# contrib/rpm/i2pd.spec, verifies the package split, payload ownership,
# config(noreplace), systemd scriptlets and checksums, runs rpmlint, and
# writes evidence plus SHA256SUMS and BUILDINFO under OUTPUT_DIR. The
# workflow prepares the pre-release archive from the checked-out commit;
# it never downloads the old release asset or modifies the repository
# source.sha256, and it never publishes packages.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
original_pwd="$PWD"

fail() {
  printf 'fedora-rpm-build: %s\n' "$*" >&2
  exit 1
}

assert_text() {
  local description=$1
  local pattern=$2
  local text=$3
  if ! grep -Eq -- "$pattern" <<<"$text"; then
    fail "$description"
  fi
}

assert_fixed_text() {
  local description=$1
  local pattern=$2
  local text=$3
  if ! grep -Fq -- "$pattern" <<<"$text"; then
    fail "$description"
  fi
}

if [ "$(id -u)" -ne 0 ]; then
  fail "must run as root inside the Fedora build container"
fi

[ -n "${SOURCE_ARCHIVE:-}" ] || fail "SOURCE_ARCHIVE is required"
case "$SOURCE_ARCHIVE" in
  /*) archive_file="$SOURCE_ARCHIVE" ;;
  *) archive_file="$original_pwd/$SOURCE_ARCHIVE" ;;
esac
[ -f "$archive_file" ] || fail "source archive not found: $archive_file"
archive_file="$(cd "$(dirname "$archive_file")" && pwd)/$(basename "$archive_file")"

mode="${MODE:-full}"
case "$mode" in
  full | srpm-only) ;;
  *) fail "MODE must be full or srpm-only" ;;
esac

build_upgrade="${BUILD_UPGRADE_RPM:-0}"
case "$build_upgrade" in
  0 | 1) ;;
  *) fail "BUILD_UPGRADE_RPM must be 0 or 1" ;;
esac
skip_test_build="${SKIP_TEST_BUILD:-0}"
case "$skip_test_build" in
  0 | 1) ;;
  *) fail "SKIP_TEST_BUILD must be 0 or 1" ;;
esac

if [ -n "${OUTPUT_DIR:-}" ]; then
  case "$OUTPUT_DIR" in
    /*) output_dir="$OUTPUT_DIR" ;;
    *) output_dir="$original_pwd/$OUTPUT_DIR" ;;
  esac
else
  output_dir="$original_pwd/rpm-out/fedora-${FEDORA_RELEASE:-local}"
fi

fedora_release="${FEDORA_RELEASE:-}"
if [ -z "$fedora_release" ]; then
  fedora_release="$(
    awk -F= '$1 == "VERSION_ID" { gsub(/"/, "", $2); print $2; exit }' \
      /etc/os-release 2>/dev/null || true
  )"
fi
fedora_release="${fedora_release:-unknown}"
os_release="$(
  awk -F= '$1 == "PRETTY_NAME" { gsub(/"/, "", $2); print $2; exit }' \
    /etc/os-release 2>/dev/null || true
)"
os_release="${os_release:-unknown}"

cd "$repo_root"

[ -n "${SOURCE_SHA256_FILE:-}" ] ||
  fail "SOURCE_SHA256_FILE is required for the supplied source archive"
case "$SOURCE_SHA256_FILE" in
  /*) source_manifest="$SOURCE_SHA256_FILE" ;;
  *) source_manifest="$original_pwd/$SOURCE_SHA256_FILE" ;;
esac
[ -f "$source_manifest" ] ||
  fail "source SHA-256 manifest not found: $source_manifest"
source_manifest="$(cd "$(dirname "$source_manifest")" && pwd)/$(basename "$source_manifest")"
spec_file="$repo_root/contrib/rpm/i2pd.spec"
[ -f "$spec_file" ] || fail "missing $spec_file"
rpmlintrc_file="$repo_root/contrib/rpm/i2pd.rpmlintrc"
[ -f "$rpmlintrc_file" ] || fail "missing $rpmlintrc_file"

version="$(
  awk '
    /^#define I2PD_VERSION_MAJOR[[:space:]]/ { major = $3 }
    /^#define I2PD_VERSION_MINOR[[:space:]]/ { minor = $3 }
    /^#define I2PD_VERSION_MICRO[[:space:]]/ { micro = $3 }
    END {
      if (major == "" || minor == "" || micro == "") exit 1
      print major "." minor "." micro
    }
  ' "$repo_root/libi2pd/version.h"
)" || fail "cannot determine product version from libi2pd/version.h"

archive_name="$(basename "$archive_file")"
expected_sha="$(
  awk -v name="$archive_name" '
    /^[[:space:]]*#/ || NF == 0 { next }
    {
      hash = $1
      fname = $2
      sub(/^\*/, "", fname)
      if (NF >= 2 && fname == name && hash ~ /^[0-9a-fA-F]{64}$/) {
        found = 1
        print tolower(hash)
        exit
      }
      if (NF == 1 && hash ~ /^[0-9a-fA-F]{64}$/) {
        sole = tolower(hash)
      }
    }
    END {
      if (!found && sole != "") {
        found = 1
        print sole
      }
      if (!found) exit 1
    }
  ' "$source_manifest"
)" || fail "source archive $archive_name is not listed in the supplied source.sha256 manifest"
assert_text "invalid expected SHA-256 in the supplied source.sha256 manifest" \
  '^[0-9a-f]{64}$' "$expected_sha"
actual_sha="$(sha256sum "$archive_file" | awk '{print $1}')"
[ "$actual_sha" = "$expected_sha" ] ||
  fail "source archive SHA-256 mismatch for $archive_name"
gzip -t "$archive_file" || fail "source archive is not a valid gzip stream"
printf 'fedora-rpm-build: verified %s sha256=%s\n' \
  "$archive_name" "$actual_sha"

source_date_epoch="${SOURCE_DATE_EPOCH:-}"
if [ -z "$source_date_epoch" ]; then
  source_date_epoch="$(stat -c %Y "$archive_file")"
fi
case "$source_date_epoch" in
  '' | *[!0-9]*) fail "SOURCE_DATE_EPOCH must be an integer" ;;
esac
export SOURCE_DATE_EPOCH="$source_date_epoch"

source_basename="$(
  awk '
    /^Source0:[[:space:]]*/ {
      line = $0
      sub(/^Source0:[[:space:]]*/, "", line)
      if (index(line, "#/") > 0) {
        sub(/^.*#\//, "", line)
      } else {
        sub(/^.*\//, "", line)
      }
      print line
      exit
    }
  ' "$spec_file"
)"
[ -n "$source_basename" ] || fail "cannot determine Source0 basename from spec"
source_basename="$(
  printf '%s\n' "$source_basename" |
    sed -e "s/%{version}/$version/g" \
      -e 's/%{name}/i2pd/g' -e 's/%{srcname}/openi2pd/g'
)"
case "$source_basename" in
  *'%{'*) fail "unexpanded macro in Source0 basename: $source_basename" ;;
esac

if [ -d "$output_dir" ]; then
  if [ -n "$(find "$output_dir" -mindepth 1 -maxdepth 1 -print -quit)" ]; then
    fail "output directory must be empty: $output_dir"
  fi
else
  mkdir -p "$output_dir"
fi

dnf -y --setopt=install_weak_deps=False install \
  rpm-build rpmdevtools redhat-rpm-config rpmlint cmake ninja-build \
  gcc-c++ zlib-devel boost-devel boost-json boost-url openssl-devel \
  miniupnpc-devel ncurses-devel systemd-rpm-macros systemd systemd-devel \
  perl-generators perl-interpreter git-core git gzip tar checkpolicy \
  selinux-policy selinux-policy-devel policycoreutils make gawk m4 \
  desktop-file-utils cpio bzip2

topdir="$repo_root/rpm-build-topdir"
if [ -e "$topdir" ]; then
  fail "refusing to reuse existing rpmbuild topdir: $topdir"
fi
work_dir="$(mktemp -d "${TMPDIR:-/tmp}/openi2pd-rpm.XXXXXX")"

cleanup() {
  local rc=$?
  trap - EXIT
  if [ -n "${HOST_UID:-}" ] && [ -n "${HOST_GID:-}" ] &&
    [ -d "$output_dir" ]; then
    chown -R "$HOST_UID:$HOST_GID" "$output_dir" 2>/dev/null || true
  fi
  rm -rf -- "$work_dir" "$topdir" || true
  exit "$rc"
}
trap cleanup EXIT

mkdir -p "$topdir/SPECS" "$topdir/SOURCES" "$topdir/RPMS" "$topdir/SRPMS" \
  "$topdir/BUILD" "$topdir/BUILDROOT"
cp -- "$spec_file" "$topdir/SPECS/i2pd.spec"
cp -- "$archive_file" "$topdir/SOURCES/$source_basename"
cp -- "$source_manifest" "$topdir/SOURCES/source.sha256"

rpmbuild_common=(
  --define "_topdir $topdir"
  --define "_buildhost openi2pd-ci"
  --define "use_source_date_epoch_as_buildtime 1"
  --define "clamp_mtime_to_source_date_epoch 1"
  --define "_debugsource_packages 1"
  --define "_debuginfo_subpackages 1"
)
rpmbuild_extra=()
if [ "$skip_test_build" = 1 ]; then
  sed -i 's/-DBUILD_TESTING=ON/-DBUILD_TESTING=OFF/' "$topdir/SPECS/i2pd.spec"
  grep -Fq -- '-DBUILD_TESTING=OFF' "$topdir/SPECS/i2pd.spec" ||
    fail "cannot disable test compilation for the validation-only RPM build"
  rpmbuild_extra+=(--nocheck)
  printf 'fedora-rpm-build: SKIP_TEST_BUILD=1 (test binaries and %%check omitted for VM validation)\n'
fi

write_buildinfo() {
  {
    printf 'package=i2pd\n'
    printf 'version=%s\n' "$version"
    printf 'fedora_release=%s\n' "$fedora_release"
    printf 'fedora_image=%s\n' "${FEDORA_IMAGE:-unavailable}"
    printf 'mode=%s\n' "$mode"
    printf 'source_archive=%s\n' "$archive_name"
    printf 'source_archive_sha256=%s\n' "$actual_sha"
    printf 'source_origin=%s\n' "${SOURCE_ORIGIN:-provided-archive}"
    printf 'source_revision=%s\n' \
      "${SOURCE_REVISION:-${GITHUB_SHA:-unavailable}}"
    printf 'revision=%s\n' "${GITHUB_SHA:-unavailable}"
    printf 'repository=%s\n' "${GITHUB_REPOSITORY:-unavailable}"
    printf 'workflow=%s\n' "${GITHUB_WORKFLOW:-unavailable}"
    printf 'run_id=%s\n' "${GITHUB_RUN_ID:-unavailable}"
    printf 'run_attempt=%s\n' "${GITHUB_RUN_ATTEMPT:-unavailable}"
    printf 'source_date_epoch=%s\n' "$source_date_epoch"
    printf 'rpm_version=%s\n' "$(rpm --version)"
    printf 'os_release=%s\n' "$os_release"
  } >"$output_dir/BUILDINFO"
}

if [ "$mode" = srpm-only ]; then
  rpmbuild -bs "${rpmbuild_common[@]}" "$topdir/SPECS/i2pd.spec"
  mkdir -p "$output_dir/SRPMS"
  mapfile -d '' -t srpms < <(
    find "$topdir/SRPMS" -type f -name '*.src.rpm' -print0 | sort -z
  )
  ((${#srpms[@]} > 0)) || fail "no SRPM was produced"
  for srpm in "${srpms[@]}"; do
    install -m 0644 -- "$srpm" "$output_dir/SRPMS/"
  done
  write_buildinfo
  (
    cd "$output_dir"
    sha256sum SRPMS/*.src.rpm BUILDINFO >SHA256SUMS
    sha256sum -c SHA256SUMS
  )
  chmod -R a+rX "$output_dir"
  printf 'fedora-rpm-build: complete (srpm-only); artifacts in %s\n' "$output_dir"
  exit 0
fi

rpmbuild -ba "${rpmbuild_common[@]}" "${rpmbuild_extra[@]}" "$topdir/SPECS/i2pd.spec"

mkdir -p "$output_dir/RPMS" "$output_dir/SRPMS"
mapfile -d '' -t built_bin_rpms < <(
  find "$topdir/RPMS" -type f -name '*.rpm' -print0 | sort -z
)
mapfile -d '' -t built_srpms < <(
  find "$topdir/SRPMS" -type f -name '*.src.rpm' -print0 | sort -z
)
((${#built_bin_rpms[@]} > 0)) || fail "no binary RPMs were produced"
((${#built_srpms[@]} > 0)) || fail "no SRPM was produced"
for rpm in "${built_bin_rpms[@]}"; do
  install -m 0644 -- "$rpm" "$output_dir/RPMS/"
done
for srpm in "${built_srpms[@]}"; do
  install -m 0644 -- "$srpm" "$output_dir/SRPMS/"
done

mapfile -d '' -t bin_rpms < <(
  find "$output_dir/RPMS" -type f -name '*.rpm' -print0 | sort -z
)
mapfile -d '' -t srpms < <(
  find "$output_dir/SRPMS" -type f -name '*.src.rpm' -print0 | sort -z
)
((${#srpms[@]} == 1)) || fail "expected exactly one SRPM, found ${#srpms[@]}"
srpm="${srpms[0]}"

{
  for rpm in "${bin_rpms[@]}"; do
    printf '== %s ==\n' "$(basename "$rpm")"
    rpm -qp --qf \
      'name=%{NAME}\nversion=%{VERSION}\nrelease=%{RELEASE}\narch=%{ARCH}\n' \
      "$rpm"
    rpm -qpl "$rpm"
  done
} >"$output_dir/package-files.txt"

{
  for rpm in "${bin_rpms[@]}"; do
    printf '== %s ==\n' "$(basename "$rpm")"
    printf -- '-- provides --\n'
    rpm -qp --provides "$rpm"
    printf -- '-- requires --\n'
    rpm -qp --requires "$rpm"
  done
} >"$output_dir/provides-requires.txt"

{
  for rpm in "${bin_rpms[@]}"; do
    printf '== %s ==\n' "$(basename "$rpm")"
    rpm -qp --scripts "$rpm"
  done
} >"$output_dir/package-scripts.txt"

rpm_for_pkg() {
  local name=$1
  local rpm
  for rpm in "${bin_rpms[@]}"; do
    if [ "$(rpm -qp --qf '%{NAME}' "$rpm")" = "$name" ]; then
      printf '%s\n' "$rpm"
      return 0
    fi
  done
  return 1
}

require_pkg_path() {
  local description=$1
  local rpm=$2
  local pattern=$3
  local listing
  listing="$(rpm -qpl "$rpm")"
  if ! grep -Eq -- "$pattern" <<<"$listing"; then
    fail "$description: $(basename "$rpm") lacks path matching $pattern"
  fi
}

forbid_pkg_path() {
  local description=$1
  local rpm=$2
  local pattern=$3
  local listing
  listing="$(rpm -qpl "$rpm")"
  if grep -Eq -- "$pattern" <<<"$listing"; then
    fail "$description: $(basename "$rpm") unexpectedly owns $pattern"
  fi
}

for name in i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc \
  i2pd-debuginfo i2pd-debugsource; do
  rpm_for_pkg "$name" >/dev/null ||
    fail "missing expected binary package: $name"
done

main_rpm="$(rpm_for_pkg i2pd)"
tui_rpm="$(rpm_for_pkg i2pd-tui)"
tools_rpm="$(rpm_for_pkg i2pd-tools)"
selinux_rpm="$(rpm_for_pkg i2pd-selinux)"
doc_rpm="$(rpm_for_pkg i2pd-doc)"

rpm -qp --configfiles "$main_rpm" >"$output_dir/config-files.txt"
grep -Fxq '/etc/i2pd/i2pd.conf' "$output_dir/config-files.txt" ||
  fail "i2pd.conf is not marked as a configuration file"

all_paths="$(
  for rpm in "${bin_rpms[@]}"; do
    rpm -qp --qf '[%{FILENAMES}\n]' "$rpm"
  done
)"
while IFS= read -r path; do
  case "$path" in
    /var | /var/*)
      fail "package payload must not own any /var path: $path"
      ;;
  esac
done <<<"$all_paths"

require_pkg_path "i2pd daemon binary" "$main_rpm" '^/usr/bin/i2pd$'
require_pkg_path "i2pd unit" "$main_rpm" \
  '^/usr/lib/systemd/system/i2pd\.service$'
require_pkg_path "i2pd sysusers policy" "$main_rpm" \
  '^/usr/lib/sysusers\.d/[^/]+\.conf$'
require_pkg_path "i2pd tmpfiles policy" "$main_rpm" \
  '^/usr/lib/tmpfiles\.d/[^/]+\.conf$'
require_pkg_path "i2pd config" "$main_rpm" '^/etc/i2pd/i2pd\.conf$'
require_pkg_path "i2pd tunnels config" "$main_rpm" '^/etc/i2pd/tunnels\.conf$'
require_pkg_path "i2pd manual" "$main_rpm" \
  '^/usr/share/man/man1/i2pd\.1(\.gz)?$'
require_pkg_path "i2pd license" "$main_rpm" \
  '^/usr/share/licenses/[^/]+/(LICENSE|NOTICE|COPYING|LICENSE\.i2pd-tools)$'
require_pkg_path "i2pd-tui binary" "$tui_rpm" '^/usr/bin/i2pd-tui$'
require_pkg_path "i2pd-tui desktop entry" "$tui_rpm" \
  '^/usr/share/applications/openi2pd\.desktop$'
require_pkg_path "i2pd-tui AppStream metadata" "$tui_rpm" \
  '^/usr/share/metainfo/openi2pd\.metainfo\.xml$'
require_pkg_path "i2pd-tui icon" "$tui_rpm" \
  '^/usr/share/icons/hicolor/.+/openi2pd\.(svg|png)$'
require_pkg_path "i2pd-tui manual" "$tui_rpm" \
  '^/usr/share/man/man1/i2pd-tui\.1'
require_pkg_path "i2pd-tools i2pdctl" "$tools_rpm" '^/usr/bin/i2pdctl$'
require_pkg_path "i2pd-tools famtool" "$tools_rpm" '^/usr/bin/famtool$'
require_pkg_path "i2pd-tools manual" "$tools_rpm" \
  '^/usr/share/man/man1/(openi2pd-tools|i2pdctl)\.1'
require_pkg_path "i2pd-selinux module" "$selinux_rpm" '\.pp(\.bz2)?$'
require_pkg_path "i2pd-doc documentation" "$doc_rpm" \
  '^/usr/share/(doc|licenses)/'

forbid_pkg_path "i2pd must not own TUI binary" "$main_rpm" \
  '^/usr/bin/i2pd-tui$'
forbid_pkg_path "i2pd must not own tools binary" "$main_rpm" \
  '^/usr/bin/famtool$'
forbid_pkg_path "i2pd-tui must not own daemon config" "$tui_rpm" \
  '^/etc/i2pd/'
forbid_pkg_path "i2pd-tui must not own systemd unit" "$tui_rpm" \
  '^/usr/lib/systemd/system/'
forbid_pkg_path "i2pd-tui must not own sysusers policy" "$tui_rpm" \
  '^/usr/lib/(sysusers|tmpfiles)\.d/'
forbid_pkg_path "i2pd-tools must not own daemon config" "$tools_rpm" \
  '^/etc/i2pd/'
forbid_pkg_path "i2pd-tools must not own systemd unit" "$tools_rpm" \
  '^/usr/lib/systemd/system/'
forbid_pkg_path "i2pd-selinux must not own daemon binary" "$selinux_rpm" \
  '^/usr/bin/i2pd$'

file_flags="$(rpm -qp --qf '[%{FILEFLAGS:fflags} %{FILENAMES}\n]' "$main_rpm")"
if ! awk -v target='/etc/i2pd/i2pd.conf' \
  '$2 == target && $1 ~ /c/ && $1 ~ /n/ { found = 1 } END { exit !found }' \
  <<<"$file_flags"; then
  fail "i2pd.conf is not marked config(noreplace)"
fi

main_provides="$(rpm -qp --provides "$main_rpm")"
assert_text "i2pd must provide its package name" \
  '^i2pd([[:space:]]*=|$)' "$main_provides"
assert_fixed_text "i2pd must provide user(i2pd)" 'user(i2pd)' "$main_provides"
assert_fixed_text "i2pd must provide group(i2pd)" 'group(i2pd)' "$main_provides"
main_requires="$(rpm -qp --requires "$main_rpm")"
assert_text "i2pd must require systemd" '^systemd([[:space:]]|$)' "$main_requires"
selinux_requires="$(rpm -qp --requires "$selinux_rpm")"
assert_text "i2pd-selinux must require selinux-policy" \
  '^selinux-policy[^[:space:]]*([[:space:]]|$)' "$selinux_requires"

spec_text="$(cat "$spec_file")"
assert_fixed_text "spec must use %systemd_post" \
  '%systemd_post i2pd.service' "$spec_text"
assert_fixed_text "spec must use %systemd_preun" \
  '%systemd_preun i2pd.service' "$spec_text"
assert_fixed_text "spec must use %systemd_postun_with_restart" \
  '%systemd_postun_with_restart i2pd.service' "$spec_text"
assert_fixed_text "spec must require pkgconfig(systemd) for %{?selinux_requires}" \
  'BuildRequires: pkgconfig(systemd)' "$spec_text"
assert_fixed_text "spec must require systemd-devel for systemd headers" \
  'BuildRequires: systemd-devel' "$spec_text"
assert_fixed_text "spec must keep %{?selinux_requires}" \
  '%{?selinux_requires}' "$spec_text"
if grep -Eq '^%ghost([[:space:]]|$)' <<<"$spec_text"; then
  fail "spec must not declare %ghost payload entries"
fi
scripts_text="$(rpm -qp --scripts "$main_rpm")"
assert_text "i2pd scriptlets lack postinstall" 'postinstall' "$scripts_text"
assert_text "i2pd scriptlets lack preuninstall" 'preuninstall' "$scripts_text"
assert_text "i2pd scriptlets lack postuninstall" 'postuninstall' "$scripts_text"
assert_text "i2pd scriptlets must expand systemd macros" 'systemd' "$scripts_text"
if grep -Fq -- 'systemctl disable --now' <<<"$scripts_text"; then
  fail "i2pd scriptlets contain raw systemctl disable --now"
fi
selinux_scripts="$(rpm -qp --scripts "$selinux_rpm")"
assert_fixed_text "i2pd-selinux scriptlets must label default ports" \
  'openi2pd_http_port_t' "$selinux_scripts"
assert_fixed_text "i2pd-selinux scriptlets must use semanage port" \
  'semanage port' "$selinux_scripts"

srpm_listing="$(rpm -qpl "$srpm")"
assert_text "SRPM must include the spec" '\.spec$' "$srpm_listing"
assert_text "SRPM must include the source archive" \
  'openi2pd-.*\.tar\.gz$' "$srpm_listing"

all_rpms=("${bin_rpms[@]}" "${srpms[@]}")
if [ "$build_upgrade" = 1 ]; then
  awk '
    BEGIN { changed = 0 }
    {
      line = $0
      if (line ~ /^Release:/) {
        rest = line
        sub(/^Release:/, "", rest)
        sub(/^[[:space:]]*/, "", rest)
        if (substr(rest, 1, 9) == "1%{?dist}") {
          rest = "2%{?dist}" substr(rest, 10)
          line = "Release:       " rest
          changed = 1
        }
      }
      print line
    }
    END { if (!changed) exit 3 }
  ' "$topdir/SPECS/i2pd.spec" >"$work_dir/i2pd-upgrade.spec" ||
    fail "cannot derive release 2 spec; expected Release: 1%{?dist}"
  rm -rf -- "$topdir/RPMS" "$topdir/SRPMS" "$topdir/BUILD" "$topdir/BUILDROOT"
  mkdir -p "$topdir/RPMS" "$topdir/SRPMS" "$topdir/BUILD" "$topdir/BUILDROOT"
  rpmbuild -bb "${rpmbuild_common[@]}" "${rpmbuild_extra[@]}" "$work_dir/i2pd-upgrade.spec"
  mkdir -p "$output_dir/upgrade-rpms"
  mapfile -d '' -t upgrade_rpms < <(
    find "$topdir/RPMS" -type f -name '*.rpm' -print0 | sort -z
  )
  ((${#upgrade_rpms[@]} > 0)) || fail "upgrade build produced no RPMs"
  for rpm in "${upgrade_rpms[@]}"; do
    install -m 0644 -- "$rpm" "$output_dir/upgrade-rpms/"
  done
  for name in i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc; do
    found=0
    for rpm in "${upgrade_rpms[@]}"; do
      if [ "$(rpm -qp --qf '%{NAME}' "$rpm")" = "$name" ]; then
        release="$(rpm -qp --qf '%{RELEASE}' "$rpm")"
        case "$release" in
          2*) ;;
          *) fail "upgrade package $name has unexpected release: $release" ;;
        esac
        found=1
        break
      fi
    done
    [ "$found" -eq 1 ] || fail "upgrade build missing package: $name"
  done
  mapfile -d '' -t upgrade_rpms_out < <(
    find "$output_dir/upgrade-rpms" -type f -name '*.rpm' -print0 | sort -z
  )
  all_rpms+=("${upgrade_rpms_out[@]}")
fi

: >"$output_dir/rpm-verify.txt"
for rpm in "${all_rpms[@]}"; do
  rpm -K --nosignature "$rpm" 2>&1 | tee -a "$output_dir/rpm-verify.txt"
done

rpmlint_status=0
rpmlint --rpmlintrc "$rpmlintrc_file" "${all_rpms[@]}" \
  >"$output_dir/rpmlint.log" 2>&1 || rpmlint_status=$?
cat "$output_dir/rpmlint.log"
if grep -Eq '(^|: )[Ee]:' "$output_dir/rpmlint.log"; then
  fail "rpmlint reported errors; see rpmlint.log"
fi
if [ "$rpmlint_status" -ge 2 ]; then
  fail "rpmlint failed with status $rpmlint_status"
fi
if [ "$rpmlint_status" -ne 0 ] &&
  ! grep -Eq '(^|: )[Ww]:' "$output_dir/rpmlint.log"; then
  fail "rpmlint exited with status $rpmlint_status without diagnostics"
fi

desktop_dir="$work_dir/desktop"
mkdir -p "$desktop_dir"
(
  cd "$desktop_dir"
  rpm2cpio "$tui_rpm" | cpio -idm --quiet --no-absolute-filenames
)
desktop_file="$desktop_dir/usr/share/applications/openi2pd.desktop"
[ -f "$desktop_file" ] ||
  fail "desktop entry missing from i2pd-tui RPM payload"
desktop-file-validate "$desktop_file" 2>&1 |
  tee "$output_dir/desktop-file-validate.log"
metadata_file="$desktop_dir/usr/share/metainfo/openi2pd.metainfo.xml"
[ -f "$metadata_file" ] ||
  fail "AppStream metadata missing from i2pd-tui RPM payload"
if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate --no-net "$metadata_file" 2>&1 |
    tee "$output_dir/appstreamcli-validate.log"
fi

write_buildinfo

(
  cd "$output_dir"
  mapfile -d '' -t checksum_files < <(
    find RPMS SRPMS -type f -name '*.rpm' -print0 | sort -z
  )
  if [ -d upgrade-rpms ]; then
    mapfile -d '' -t upgrade_files < <(
      find upgrade-rpms -type f -name '*.rpm' -print0 | sort -z
    )
    checksum_files+=("${upgrade_files[@]}")
  fi
  for metadata in BUILDINFO appstreamcli-validate.log config-files.txt \
    desktop-file-validate.log package-files.txt package-scripts.txt \
    provides-requires.txt rpmlint.log rpm-verify.txt; do
    if [ -f "$metadata" ]; then
      checksum_files+=("$metadata")
    fi
  done
  ((${#checksum_files[@]} > 0)) || fail "no files to checksum"
  sha256sum "${checksum_files[@]}" >SHA256SUMS
  sha256sum -c SHA256SUMS
)

chmod -R a+rX "$output_dir"
printf 'fedora-rpm-build: complete; artifacts in %s\n' "$output_dir"

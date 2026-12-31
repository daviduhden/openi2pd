#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Debian/Devuan/Ubuntu container package validation.
#
# Runs inside an official Debian-derivative container as root. It verifies
# the supplied deterministic source archive and checksum manifest, installs
# the distribution's official Debian build and audit tools, builds the source
# and binary packages from a clean extraction, inspects metadata, lints the
# changes file, installs the packages, verifies installed files, init script
# syntax and AppArmor parsing, exercises reinstall/remove/purge and writes
# build evidence. MODE=upgrade-lifecycle additionally builds and installs a
# bumped-revision upgrade; MODE=repro-build only emits package artifacts for
# reproducibility comparison. It never starts the router service, loads
# AppArmor into the kernel, or publishes packages.
# DEB_BUILD_PROFILES selects optional clients for a disposable build.

set -euo pipefail

export LC_ALL=C
export TZ=UTC
export DEBIAN_FRONTEND=noninteractive

fail() {
  printf 'debian-derivative-test: %s\n' "$*" >&2
  exit 1
}

assert_policy_rc_d() {
  [ -x /usr/sbin/policy-rc.d ] ||
    fail "/usr/sbin/policy-rc.d is missing or not executable"
  local status=0
  /usr/sbin/policy-rc.d >/dev/null 2>&1 || status=$?
  [ "$status" -eq 101 ] ||
    fail "/usr/sbin/policy-rc.d returned $status instead of 101"
}

if [ "$(id -u)" -ne 0 ]; then
  fail "must run as root inside the disposable derivative container"
fi

# Official Ubuntu container images install a dpkg path-exclude list that
# suppresses /usr/share/doc and /usr/share/man while dpkg still records
# those paths as owned by the package. This disposable validation container
# must verify the real payload, so remove the exclusion list before any
# package is installed.
rm -f /etc/dpkg/dpkg.cfg.d/excludes

mode="${MODE:-full}"
case "$mode" in
  full | upgrade-lifecycle | repro-build) ;;
  *) fail "MODE must be full, upgrade-lifecycle or repro-build" ;;
esac

orig_pwd="$PWD"
distro_id="${DISTRO_ID:-debian-local}"
derivative_image="${DEBIAN_IMAGE:-unavailable}"
run_autopkgtest="${RUN_AUTOPKGTEST:-0}"
case "$run_autopkgtest" in
  0 | 1) ;;
  *) fail "RUN_AUTOPKGTEST must be 0 or 1" ;;
esac

# Check the requested split independently of debhelper. A missing
# Build-Profiles field must fail even when the archives agree with
# dh_listpackages. APT takes a comma list and dpkg exports spaces.
declare -a lifecycle_packages=(i2pd i2pd-tui) local_debs=() profile_args=()
mail=0
openpgp=0
select_profiles() {
  local profile irc=0 otr=0 expected
  local -a profiles=()
  local requested="${DEB_BUILD_PROFILES:-}"
  [[ "$requested" != *$'\n'* ]] || fail "invalid multiline profile selection"
  read -r -a profiles <<<"$requested"
  for profile in "${profiles[@]}"; do
    case "$profile" in
      pkg.i2pd.mail) mail=1 ;;
      pkg.i2pd.openpgp) openpgp=1 ;;
      pkg.i2pd.irc) irc=1 ;;
      pkg.i2pd.otr) otr=1 ;;
      *) fail "unknown Debian validation profile" ;;
    esac
  done
  if [ "$openpgp" = 1 ]; then
    [ "$mail" = 1 ] || fail "pkg.i2pd.openpgp requires pkg.i2pd.mail"
    lifecycle_packages+=(i2pd-mail-openpgp)
  elif [ "$mail" = 1 ]; then
    lifecycle_packages+=(i2pd-mail)
  fi
  if [ "$otr" = 1 ]; then
    [ "$irc" = 1 ] || fail "pkg.i2pd.otr requires pkg.i2pd.irc"
    lifecycle_packages+=(i2pd-irc-otr)
  elif [ "$irc" = 1 ]; then
    lifecycle_packages+=(i2pd-irc)
  fi
  # A dropped or misrouted workflow variable must not turn a named
  # profile job into another successful default build.
  case "$distro_id" in
    debian-stable | debian-testing) expected="i2pd i2pd-tui" ;;
    debian-stable-clients) expected="i2pd i2pd-tui i2pd-mail i2pd-irc" ;;
    debian-stable-otr) expected="i2pd i2pd-tui i2pd-mail i2pd-irc-otr" ;;
    debian-stable-openpgp | debian-testing-openpgp)
      expected="i2pd i2pd-tui i2pd-mail-openpgp" ;;
    *) expected="${lifecycle_packages[*]}" ;;
  esac
  [ "${lifecycle_packages[*]}" = "$expected" ] ||
    fail "client profiles do not match the requested matrix job"
  export DEB_BUILD_PROFILES="${profiles[*]}"
  if ((${#profiles[@]} > 0)); then
    local IFS=,
    profile_args=(-P"${profiles[*]}")
  fi
}
select_profiles

[ -n "${SOURCE_ARCHIVE:-}" ] || fail "SOURCE_ARCHIVE is required"
[ -n "${SOURCE_SHA256_FILE:-}" ] || fail "SOURCE_SHA256_FILE is required"
[ -n "${SOURCE_DATE_EPOCH:-}" ] || fail "SOURCE_DATE_EPOCH is required"
case "$SOURCE_DATE_EPOCH" in
  *[!0-9]*) fail "SOURCE_DATE_EPOCH must be an integer" ;;
esac
[ -n "${I2PD_VERSION:-}" ] || fail "I2PD_VERSION is required"

resolve_path() {
  local value=$1
  case "$value" in
    /*) printf '%s\n' "$value" ;;
    *) printf '%s\n' "$orig_pwd/$value" ;;
  esac
}

archive="$(resolve_path "$SOURCE_ARCHIVE")"
manifest="$(resolve_path "$SOURCE_SHA256_FILE")"
[ -f "$archive" ] || fail "source archive not found: $archive"
[ -f "$manifest" ] || fail "source checksum manifest not found: $manifest"
archive="$(cd "$(dirname "$archive")" && pwd)/$(basename "$archive")"
manifest="$(cd "$(dirname "$manifest")" && pwd)/$(basename "$manifest")"

output_dir="$(resolve_path "${OUTPUT_DIR:-deb-out/$distro_id}")"
mkdir -p "$output_dir"
output_dir="$(cd "$output_dir" && pwd)"

archive_name="$(basename "$archive")"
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
      if (!found && sole != "") print sole
    }
  ' "$manifest"
)" || fail "cannot read source checksum manifest"
[ -n "$expected_sha" ] ||
  fail "source archive $archive_name is not listed in $manifest"
actual_sha="$(sha256sum "$archive" | awk '{print $1}')"
[ "$actual_sha" = "$expected_sha" ] ||
  fail "source archive SHA-256 mismatch: expected $expected_sha got $actual_sha"
gzip -t "$archive" || fail "source archive is not a valid gzip stream"

if [ "$mode" = repro-build ]; then
  umask 022
  work_dir="$orig_pwd/build-work"
  rm -rf -- "$work_dir"
  mkdir -p "$work_dir"
  export DEB_BUILD_OPTIONS="${DEB_BUILD_OPTIONS:-parallel=1}"
else
  work_dir="$(mktemp -d "${TMPDIR:-/tmp}/openi2pd-deb.XXXXXX")"
fi
fixture_dir=
cleanup() {
  local rc=$?
  trap - EXIT
  if [ -n "${HOST_UID:-}" ] && [ -n "${HOST_GID:-}" ] &&
    [ -d "$output_dir" ]; then
    chown -R "$HOST_UID:$HOST_GID" "$output_dir" 2>/dev/null || true
  fi
  if [ -n "$fixture_dir" ]; then
    rm -rf -- "$fixture_dir"
  fi
  rm -rf -- "$work_dir"
  exit "$rc"
}
trap cleanup EXIT

# Always replace any image-provided policy-rc.d so package operations
# cannot fall back to invoke-rc.d service actions, then assert the
# contract before any package operation.
policy_rc_tmp="$(mktemp /usr/sbin/.policy-rc.d.XXXXXX)"
printf '#!/bin/sh\nexit 101\n' >"$policy_rc_tmp"
chmod 0755 "$policy_rc_tmp"
rm -f /usr/sbin/policy-rc.d
mv -f -- "$policy_rc_tmp" /usr/sbin/policy-rc.d
assert_policy_rc_d

printf 'debian-derivative-test: %s archive=%s sha256=%s mode=%s\n' \
  "$distro_id" "$archive_name" "$actual_sha" "$mode"

if grep -q '^ID=ubuntu$' /etc/os-release 2>/dev/null; then
  if ! grep -RhsqE '(^|[[:space:]])universe([[:space:]]|$)' \
    /etc/apt/sources.list /etc/apt/sources.list.d 2>/dev/null; then
    if [ -f /etc/apt/sources.list ] &&
      grep -Eq '^deb[[:space:]]' /etc/apt/sources.list; then
      sed -i -E '/^deb[[:space:]]/ { / universe/! s/$/ universe/ }' \
        /etc/apt/sources.list
    fi
    for source_file in /etc/apt/sources.list.d/*.sources; do
      [ -f "$source_file" ] || continue
      if grep -q '^Components:' "$source_file"; then
        sed -i -E '/^Components:/ { / universe/! s/$/ universe/ }' \
          "$source_file"
      fi
    done
  fi
  grep -RhsqE '(^|[[:space:]])universe([[:space:]]|$)' \
    /etc/apt/sources.list /etc/apt/sources.list.d ||
    fail "Ubuntu universe component is not enabled"
fi

apt-get -o Acquire::Retries=3 update -qq
apt-get install -y --no-install-recommends \
  build-essential ca-certificates dpkg-dev debhelper \
  fakeroot apparmor apparmor-utils desktop-file-utils \
  git openssl perl shellcheck

if [ "$run_autopkgtest" = 1 ] && ! command -v autopkgtest >/dev/null 2>&1; then
  if ! apt-get install -y --no-install-recommends autopkgtest \
    >"$output_dir/apt-optional-autopkgtest.log" 2>&1; then
    fail "RUN_AUTOPKGTEST=1 requires the autopkgtest package"
  fi
fi
if ! command -v systemd-analyze >/dev/null 2>&1; then
  if ! grep -q '^ID=devuan$' /etc/os-release 2>/dev/null &&
    command -v apt-cache >/dev/null 2>&1 &&
    apt-cache show systemd >/dev/null 2>&1; then
    if ! apt-get install -y --no-install-recommends systemd \
      >"$output_dir/apt-optional-systemd.log" 2>&1; then
      printf 'systemd=unavailable\n' >>"$output_dir/tools-unavailable.txt"
    fi
  else
    printf 'systemd=unavailable\n' >>"$output_dir/tools-unavailable.txt"
  fi
fi

{
  for tool in dpkg-buildpackage debuild sbuild pbuilder autopkgtest \
    piuparts; do
    if command -v "$tool" >/dev/null 2>&1; then
      printf '%s=%s\n' "$tool" "$("$tool" --version 2>&1 | head -n 1 || true)"
    else
      printf '%s=unavailable\n' "$tool"
    fi
  done
  printf 'os_release=%s\n' "$(
    awk -F= '$1 == "PRETTY_NAME" { gsub(/"/, "", $2); print $2; exit }' \
      /etc/os-release 2>/dev/null || printf unknown
  )"
  printf 'kernel=%s\n' "$(uname -srm)"
} >"$output_dir/tools.txt"

prepare_tree() {
  local label=$1 parent=$2
  local extract="$work_dir/extract-$label"
  mkdir -p "$extract"
  tar -xzf "$archive" -C "$extract"
  local top="$extract/openi2pd-$I2PD_VERSION"
  [ -d "$top" ] || fail "archive lacks top directory openi2pd-$I2PD_VERSION"
  [ -d "$top/debian" ] || fail "source tree lacks debian/ packaging"
  [ -f "$top/debian/changelog" ] || fail "source tree lacks debian/changelog"

  local product_version
  product_version="$(
    awk '
      /^#define I2PD_VERSION_MAJOR[[:space:]]/ { major = $3 }
      /^#define I2PD_VERSION_MINOR[[:space:]]/ { minor = $3 }
      /^#define I2PD_VERSION_MICRO[[:space:]]/ { micro = $3 }
      END { print major "." minor "." micro }
    ' "$top/libi2pd/version.h"
  )"
  [ "$product_version" = "$I2PD_VERSION" ] ||
    fail "version.h product version $product_version does not match $I2PD_VERSION"

  TREE_SOURCE="$(dpkg-parsechangelog -l "$top/debian/changelog" -S Source)"
  TREE_VERSION="$(dpkg-parsechangelog -l "$top/debian/changelog" -S Version)"
  case "$TREE_VERSION" in
    *-*) TREE_UPSTREAM="${TREE_VERSION%-*}" ;;
    *) fail "Debian version must include a revision: $TREE_VERSION" ;;
  esac
  [ -n "$TREE_SOURCE" ] || fail "cannot determine Debian source name"
  [ -n "$TREE_UPSTREAM" ] || fail "cannot determine Debian upstream version"

  mkdir -p "$parent"
  TREE="$parent/${TREE_SOURCE}-${TREE_UPSTREAM}"
  mv -- "$top" "$TREE"
  tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" \
    --owner=0 --group=0 --numeric-owner \
    --exclude="${TREE_SOURCE}-${TREE_UPSTREAM}/debian" \
    -cf - -C "$parent" "${TREE_SOURCE}-${TREE_UPSTREAM}" |
    gzip -n >"$parent/${TREE_SOURCE}_${TREE_UPSTREAM}.orig.tar.gz"
}

install_build_deps() {
  local tree=$1
  if ! (
    cd "$tree" || exit 1
    # Resolve the local control file without pulling in the devscripts suite.
    apt-get -y --no-install-recommends "${profile_args[@]}" build-dep ./ &&
      dpkg-checkbuilddeps "${profile_args[@]}"
  ) >"$output_dir/build-deps.log" 2>&1; then
    cat "$output_dir/build-deps.log" >&2
    fail "cannot install Debian build dependencies"
  fi
}

build_source_and_binary() {
  local tree=$1 log=$2
  if ! (
    cd "$tree" || exit 1
    dpkg-buildpackage -us -uc -sa "${profile_args[@]}"
  ) 2>&1 | tee "$log"; then
    fail "dpkg-buildpackage failed; see $(basename "$log")"
  fi
}

collect_artifacts() {
  local from=$1 to=$2
  mkdir -p "$to"
  mapfile -d '' -t artifacts < <(
    find "$from" -maxdepth 1 -type f \( \
      -name '*.deb' -o -name '*.ddeb' -o -name '*.dsc' \
      -o -name '*.changes' -o -name '*.buildinfo' \
      -o -name '*.orig.tar.*' -o -name '*.debian.tar.*' \
      \) -print0 | LC_ALL=C sort -z
  )
  ((${#artifacts[@]} > 0)) ||
    fail "no Debian source or binary artifacts found under $from"
  local file
  for file in "${artifacts[@]}"; do
    cp -- "$file" "$to/"
  done
}

write_metadata() {
  local parent=$1 tree=$2
  {
    printf 'distro_id=%s\n' "$distro_id"
    printf 'image=%s\n' "$derivative_image"
    printf 'mode=%s\n' "$mode"
    printf 'build_profiles=%s\n' "$DEB_BUILD_PROFILES"
    printf 'source_name=%s\n' "$TREE_SOURCE"
    printf 'source_version=%s\n' "$TREE_VERSION"
    printf 'debian_version=%s\n' \
      "$(dpkg-parsechangelog -l "$tree/debian/changelog" -S Version)"
    printf 'source_archive=%s\n' "$archive_name"
    printf 'source_archive_sha256=%s\n' "$actual_sha"
    printf 'source_revision=%s\n' "${SOURCE_REVISION:-unavailable}"
    printf 'source_date_epoch=%s\n' "$SOURCE_DATE_EPOCH"
    printf 'product_version=%s\n' "$I2PD_VERSION"
  } >"$output_dir/metadata.txt"
  {
    mapfile -d '' -t changes_files < <(
      find "$parent" -maxdepth 1 -type f -name '*.changes' -print0 |
        LC_ALL=C sort -z
    )
    ((${#changes_files[@]} > 0)) ||
      fail "no .changes file produced for metadata inspection"
    for changes in "${changes_files[@]}"; do
      printf '== %s ==\n' "$(basename "$changes")"
      sed -n '1,120p' "$changes"
    done
  } >>"$output_dir/metadata.txt"
  {
    mapfile -d '' -t debs < <(
      find "$parent" -maxdepth 1 -type f -name '*.deb' -print0 |
        LC_ALL=C sort -z
    )
    ((${#debs[@]} > 0)) || fail "no binary .deb files produced"
    for deb in "${debs[@]}"; do
      printf '== %s ==\n' "$(basename "$deb")"
      dpkg-deb --field "$deb"
      printf -- '-- contents --\n'
      dpkg-deb --contents "$deb"
    done
  } >"$output_dir/package-files.txt"
}

# Lintian can depend on the same Perl TLS ABI as devscripts. Resolve it
# only after preserving the package metadata and binaries. A broken suite
# must still fail validation, even if the build itself succeeded.
install_lintian() {
  local status=0
  apt-get install -y --no-install-recommends --no-remove lintian 2>&1 |
    awk '!/:\/\// && !/@/ && /Depends:|Conflicts:|Breaks:|^E: |is selected for install|no choices/' \
      >"$output_dir/apt-lintian.log" || status=$?
  if [ "$status" -ne 0 ] || ! command -v lintian >/dev/null 2>&1; then
    printf 'lintian=unavailable\n' >>"$output_dir/tools.txt"
    # Keep package names and ABI metadata in the summary, without
    # printing repository URLs or the full resolver transcript.
    apt-cache show lintian libwww-mechanize-perl libwww-perl \
      liblwp-protocol-https-perl libio-socket-ssl-perl libnet-ssleay-perl \
      perl-openssl-defaults 2>/dev/null |
      grep -E '^(Package|Version|Depends|Provides):' \
        >"$output_dir/lintian-dependencies.txt" || true
    fail "required Lintian unavailable after build (apt status $status); see apt-lintian.log and lintian-dependencies.txt"
  fi
  printf 'lintian=%s\n' "$(lintian --version)" >>"$output_dir/tools.txt"
}

run_lintian() {
  local parent=$1 log=$2 build_log=$3
  local changes
  changes="$(find "$parent" -maxdepth 1 -type f -name '*.changes' -print -quit)"
  [ -n "$changes" ] || fail "no .changes file for lintian"
  if ! lintian --profile debian --fail-on error "$changes" 2>&1 | tee "$log"; then
    fail "lintian reported an error; see $(basename "$log")"
  fi
  if grep -Eq 'debugedit: .*Unknown DWARF DW_FORM_0x1f2[01]' "$build_log" \
    2>/dev/null; then
    fail "debugedit rejected DWZ alternate references"
  fi
}

# Check every base or upgrade build against the same selection.
select_packages() {
  local parent=$1
  local selected expected deb package actual
  local -a packages=()
  expected="$(printf '%s\n' "${lifecycle_packages[@]}" | LC_ALL=C sort)"
  selected="$(cd "$TREE" && dh_listpackages | LC_ALL=C sort)"
  [ "$selected" = "$expected" ] ||
    fail "dh_listpackages differs from the requested client profiles"
  mapfile -d '' -t local_debs < <(
    find "$parent" -maxdepth 1 -type f -name '*.deb' \
      ! -name '*dbgsym*' -print0 | LC_ALL=C sort -z
  )
  ((${#local_debs[@]} > 0)) || fail "no installable .deb files found"
  for deb in "${local_debs[@]}"; do
    package="$(dpkg-deb --field "$deb" Package)"
    packages+=("$package")
  done
  actual="$(printf '%s\n' "${packages[@]}" | LC_ALL=C sort)"
  [ "$actual" = "$selected" ] ||
    fail "binary package set differs from dh_listpackages"
}

install_packages() {
  select_packages "$1"
  apt-get install -y --no-install-recommends "${local_debs[@]}"
}

# Only the manual container job builds these cases, after the packages
# are complete. Keep the executable copies root-owned, start each one
# without privileges and retain only package versions and exit codes.
check_mail() {
  local tree=$1 build="$1/build-debian" report="$output_dir/mail.txt"
  local name status runtime rejected version fixture_uid fixture_gid
  local -a cases=(test-mail-pgp-mime test-mail-workspace)
  local -a drop=(setpriv --reuid=nobody --regid=nogroup --clear-groups --no-new-privs)
  if [ "$openpgp" = 1 ]; then
    report="$output_dir/openpgp.txt"
    cases+=(test-mail-pgp-worker test-mail-openpgp)
    status=0
    rejected=$(cd "$tree" && DEB_BUILD_PROFILES=pkg.i2pd.openpgp \
      sh debian/build-driver.sh configure 2>&1) || status=$?
    [ "$status" -ne 0 ] || fail "OpenPGP without mail was accepted"
    [[ "$status" = 2 && "$rejected" == *"pkg.i2pd.openpgp requires pkg.i2pd.mail"* ]] ||
      fail "OpenPGP without mail failed for the wrong reason"
    version=$(dpkg-query -W -f='${Version}' libgpgme-dev)
    case "$version" in
      1.*) runtime=libgpgme11t64 ;;
      2.*) runtime=libgpgme45 ;;
      *) fail "unexpected GPGME development package" ;;
    esac
    case "$distro_id:$runtime" in
      debian-stable-openpgp:libgpgme45 | debian-testing-openpgp:libgpgme11t64)
        fail "GPGME ABI does not match the requested matrix job" ;;
    esac
    dpkg-query -W -f='${binary:Package} ${Version} ${Architecture}\n' \
      libgpgme-dev "$runtime" gpg gpg-agent gpgconf >"$report"
  else
    printf 'OpenPGP=OFF\n' >"$report"
  fi
  cmake -S "$tree/build" -B "$build" -DBUILD_TESTING=ON
  cmake --build "$build" --parallel 2 --target "${cases[@]}"
  # The workspace fixture accepts or rejects the keyring option according
  # to its own compile definitions. Check that it tested the right branch.
  ninja -C "$build" -t commands test-mail-workspace |
    awk -v enabled="$openpgp" '/ -c .*test-mail-workspace[.]cpp$/ {
           found=1
           provider=($0 ~ /-DI2PD_HAVE_OPENPGP=1 /)
         }
         END { exit (!found || provider != enabled) }' ||
    fail "mail workspace fixture does not match the requested profile"
  if [ "$openpgp" = 1 ]; then
    # Older providers exercise refusal. Both Debian jobs must exercise
    # actual public import, including a repeated, unchanged certificate.
    ninja -C "$build" -t commands test-mail-openpgp |
      awk '/-DI2PD_HAVE_GPGME_IMPORT=1 / && / -c .*test-mail-openpgp[.]cpp$/ { found=1 }
           END { exit !found }' || fail "public import fixture was compiled out"
  fi
  fixture_dir=$(mktemp -d /tmp/openi2pd-mail-tests.XXXXXXXX)
  chgrp nogroup "$fixture_dir"
  chmod 0750 "$fixture_dir"
  install -d -m 0700 -o nobody -g nogroup "$fixture_dir/home"
  fixture_uid=$("${drop[@]}" id -u)
  fixture_gid=$("${drop[@]}" id -g)
  [ "$fixture_uid" -gt 0 ] || fail "mail fixtures require a non-root user"
  [ "$fixture_gid" -gt 0 ] || fail "mail fixtures require a non-root group"
  for name in "${cases[@]}"; do
    install -m 0550 -g nogroup "$build/tests/$name" "$fixture_dir/$name"
    status=0
    (
      cd "$fixture_dir" || exit 1
      ulimit -c 0 || exit 1
      timeout --kill-after=5s 150s "${drop[@]}" env -i PATH=/usr/bin:/bin LC_ALL=C \
        HOME="$fixture_dir/home" "$fixture_dir/$name" </dev/null >/dev/null 2>&1
    ) || status=$?
    printf '%s exit=%d\n' "$name" "$status" >>"$report"
    [ "$status" -eq 0 ] || fail "$name failed or skipped (status $status)"
  done
}

validate_installed() {
  local tree=$1
  local log=$2
  local run_autopkgtest_now=${3:-1}
  local run_smoke_now=${4:-1}
  command -v apparmor_parser >/dev/null 2>&1 ||
    fail "apparmor_parser is required for profile parsing"
  apparmor_parser -Q -T /etc/apparmor.d/usr.bin.i2pd \
    >"$output_dir/apparmor-parse.log" 2>&1 ||
    fail "apparmor_parser rejected the installed daemon profile"
  apparmor_parser -Q -T /etc/apparmor.d/usr.bin.i2pd-tui \
    >"$output_dir/apparmor-parse-tui.log" 2>&1 ||
    fail "apparmor_parser rejected the installed TUI profile"
  desktop-file-validate /usr/share/applications/openi2pd.desktop \
    >"$output_dir/desktop-file-validate.log" 2>&1 ||
    fail "desktop-file-validate rejected the TUI launcher"
  [ -f /usr/share/metainfo/openi2pd.metainfo.xml ] ||
    fail "AppStream metadata is missing from i2pd-tui"
  if command -v appstreamcli >/dev/null 2>&1; then
    appstreamcli validate --no-net /usr/share/metainfo/openi2pd.metainfo.xml \
      >"$output_dir/appstreamcli-validate.log" 2>&1 ||
      fail "appstreamcli rejected the AppStream metadata"
  fi
  sh -n /etc/init.d/i2pd || fail "/etc/init.d/i2pd has invalid shell syntax"
  sh -n /var/lib/dpkg/info/i2pd.postinst ||
    fail "i2pd postinst has invalid shell syntax"
  sh -n /var/lib/dpkg/info/i2pd.postrm ||
    fail "i2pd postrm has invalid shell syntax"
  [ "$(stat -c '%U:%G %a' /etc/i2pd/i2pd.conf)" = "root:root 644" ] ||
    fail "/etc/i2pd/i2pd.conf has unexpected ownership or mode"
  [ "$(stat -c '%U:%G %a' /var/lib/i2pd)" = "i2pd:i2pd 700" ] ||
    fail "/var/lib/i2pd has unexpected ownership or mode"
  [ "$(stat -c '%U:%G %a' /run/i2pd)" = "i2pd:i2pd 700" ] ||
    fail "/run/i2pd has unexpected ownership or mode"
  if command -v systemd-analyze >/dev/null 2>&1; then
    local unit
    for candidate in /usr/lib/systemd/system/i2pd.service \
      /lib/systemd/system/i2pd.service; do
      if [ -f "$candidate" ]; then
        unit=$candidate
        break
      fi
    done
    [ -n "${unit:-}" ] || fail "missing i2pd systemd unit"
    systemd-analyze verify --man=no "$unit" \
      >"$output_dir/systemd-analyze.log" 2>&1 ||
      fail "systemd-analyze rejected $unit"
  fi
  local package version installed
  version="$(dpkg-parsechangelog -l "$tree/debian/changelog" -S Version)"
  {
    for package in "${lifecycle_packages[@]}"; do
      printf '== installed %s ==\n' "$package"
      installed=$(dpkg-query -W -f='${db:Status-Status} ${Version}' "$package")
      [ "$installed" = "installed $version" ] ||
        fail "$package is missing or does not match $version"
      dpkg-query -W -f='${Package} ${Version} ${Architecture}\n' "$package"
      dpkg-query -L "$package"
    done
  } >"$output_dir/$log"
  if [ "$run_smoke_now" = 1 ]; then
    if ! sh "$tree/debian/tests/smoke" \
      >"$output_dir/smoke-$log" 2>&1; then
      cat "$output_dir/smoke-$log" >&2
      fail "installed package smoke test failed"
    fi
  fi
  if [ "$run_autopkgtest" = 1 ] && [ "$run_autopkgtest_now" = 1 ]; then
    local changes
    changes="$(
      find "$tree/.." -maxdepth 1 -type f -name '*.changes' -print -quit
    )"
    [ -n "$changes" ] || fail "no .changes file for autopkgtest"
    if ! autopkgtest --timeout=600 "$changes" -- null \
      2>&1 | tee "$output_dir/autopkgtest.log"; then
      fail "autopkgtest failed"
    fi
  fi
}

mark_admin_state() {
  local fixture
  printf '\n# openi2pd ci conffile marker\n' >>/etc/i2pd/i2pd.conf
  install -d -o i2pd -g i2pd -m 0700 /var/lib/i2pd/netDb
  install -o i2pd -g i2pd -m 0600 /dev/null \
    /var/lib/i2pd/netDb/.ci-preserve
  chmod 0750 /var/log/i2pd
  # With starts denied, no log should exist. Link a private fixture
  # from a root-owned parent without replacing any destination.
  fixture=$(mktemp /var/log/.i2pd-admin.XXXXXXXX)
  printf 'synthetic administrator log\n' >"$fixture"
  ln -T -- "$fixture" /var/log/i2pd/i2pd.log ||
    fail "an inactive installation unexpectedly created a log file"
  rm -- "$fixture"
  admin_log=$(stat -c '%d:%i:%u:%g:%a:%h:%s' /var/log/i2pd/i2pd.log)
}

check_admin_log() {
  [ "$(stat -c '%d:%i:%u:%g:%a:%h:%s' /var/log/i2pd/i2pd.log)" = "$admin_log" ] ||
    fail "package operation replaced or changed the administrator log"
}

check_admin_state() {
  grep -Fq '# openi2pd ci conffile marker' /etc/i2pd/i2pd.conf ||
    fail "package operation lost the administrator conffile marker"
  [ -f /var/lib/i2pd/netDb/.ci-preserve ] ||
    fail "package operation removed persistent router state"
  [ "$(stat -c '%U:%G %a' /var/lib/i2pd/netDb/.ci-preserve)" = \
    "i2pd:i2pd 600" ] || fail "state file ownership or mode changed"
  [ "$(stat -c '%a' /var/log/i2pd)" = "750" ] ||
    fail "package operation reset the administrator log directory mode"
  check_admin_log
}

remove_and_verify() {
  local package state binary status
  local -a remaining=()
  apt-get remove -y "${lifecycle_packages[@]}"
  # With no conffiles or postrm, dpkg removes the package record
  # entirely. Such a local-only package may be unknown to APT now.
  for package in "${lifecycle_packages[@]}"; do
    status=0
    state="$(dpkg-query -W -f='${db:Status-Status}' "$package" 2>/dev/null)" || status=$?
    [ "$status" -le 1 ] || fail "cannot read dpkg state after removal"
    case "$state" in
      config-files) remaining+=("$package") ;;
      not-installed | '') ;;
      *) fail "unexpected package state after removing $package" ;;
    esac
  done
  for binary in i2pd-mail i2pd-irc; do
    [ ! -e "/usr/bin/$binary" ] || fail "remove retained $binary"
    if [ -e "/usr/share/man/man1/$binary.1" ] ||
      [ -e "/usr/share/man/man1/$binary.1.gz" ]; then
      fail "remove retained the $binary manual"
    fi
  done
  [ -f /etc/i2pd/i2pd.conf ] ||
    fail "remove deleted /etc/i2pd/i2pd.conf"
  [ -f /var/lib/i2pd/netDb/.ci-preserve ] ||
    fail "remove deleted persistent state under /var/lib/i2pd"
  check_admin_log
  printf '# administrator file survives purge\n' \
    >/etc/i2pd/admin-kept.conf
  ((${#remaining[@]} > 0)) || fail "missing conffile records after remove"
  apt-get purge -y "${remaining[@]}"
  [ ! -e /etc/i2pd/i2pd.conf ] ||
    fail "purge retained package-owned /etc/i2pd/i2pd.conf"
  [ -f /etc/i2pd/admin-kept.conf ] ||
    fail "purge removed administrator file under /etc/i2pd"
  rm -f /etc/i2pd/admin-kept.conf
  rmdir /etc/i2pd 2>/dev/null || true
  [ ! -e /var/lib/i2pd ] || fail "purge retained /var/lib/i2pd"
  [ ! -e /var/log/i2pd ] || fail "purge retained /var/log/i2pd"
  [ ! -e /run/i2pd ] || fail "purge retained /run/i2pd"
  [ ! -e /etc/default/i2pd ] || fail "purge retained /etc/default/i2pd"
  audit_output="$(dpkg --audit 2>&1)"
  [ -z "$audit_output" ] ||
    fail "dpkg audit reported problems after purge: $audit_output"
}

if [ "$mode" = full ]; then
  prepare_tree base "$work_dir/src"
  install_build_deps "$TREE"
  build_source_and_binary "$TREE" "$output_dir/build.log"
  write_metadata "$work_dir/src" "$TREE"
  collect_artifacts "$work_dir/src" "$output_dir/base"
  install_lintian
  run_lintian "$work_dir/src" "$output_dir/lintian.log" "$output_dir/build.log"
  install_packages "$work_dir/src"
  validate_installed "$TREE" "installed-files.txt" 1
  if [ "$mail" = 1 ]; then
    check_mail "$TREE"
  fi
  mark_admin_state
  dpkg --force-confold -i "${local_debs[@]}"
  check_admin_state
  chmod 0700 /var/log/i2pd
  validate_installed "$TREE" "reinstalled-files.txt" 0 1
  remove_and_verify
  if [ -f "$output_dir/build.log" ]; then
    cp -- "$output_dir/build.log" "$output_dir/base/"
  fi
  if [ -f "$output_dir/lintian.log" ]; then
    cp -- "$output_dir/lintian.log" "$output_dir/base/"
  fi
elif [ "$mode" = upgrade-lifecycle ]; then
  prepare_tree base "$work_dir/src-base"
  install_build_deps "$TREE"
  build_source_and_binary "$TREE" "$output_dir/build.log"
  write_metadata "$work_dir/src-base" "$TREE"
  collect_artifacts "$work_dir/src-base" "$output_dir/base"
  install_lintian
  run_lintian "$work_dir/src-base" "$output_dir/lintian.log" "$output_dir/build.log"
  install_packages "$work_dir/src-base"
  validate_installed "$TREE" "base-installed-files.txt" 1
  mark_admin_state

  prepare_tree upgrade "$work_dir/src-upgrade"
  old_version="$TREE_VERSION"
  new_version="${old_version}+ci1"
  changelog="$TREE/debian/changelog"
  awk -v old="$old_version" -v new="$new_version" '
    NR == 1 {
      open_pos = index($0, "(")
      close_pos = index($0, ")")
      if (open_pos == 0 || close_pos <= open_pos ||
          substr($0, open_pos + 1, close_pos - open_pos - 1) != old) exit 2
      $0 = substr($0, 1, open_pos) new substr($0, close_pos)
    }
    { print }
  ' "$changelog" >"$changelog.tmp" ||
    fail "cannot bump the Debian test changelog version"
  mv -- "$changelog.tmp" "$changelog"
  news="$TREE/debian/NEWS"
  if [ -f "$news" ]; then
    awk -v old="$old_version" -v new="$new_version" '
      NR == 1 {
        open_pos = index($0, "(")
        close_pos = index($0, ")")
        if (open_pos == 0 || close_pos <= open_pos ||
            substr($0, open_pos + 1, close_pos - open_pos - 1) != old) exit 2
        $0 = substr($0, 1, open_pos) new substr($0, close_pos)
      }
      { print }
    ' "$news" >"$news.tmp" ||
      fail "cannot bump the Debian test NEWS version"
    mv -- "$news.tmp" "$news"
    grep -Fq "i2pd ($new_version)" "$news" ||
      fail "Debian test NEWS does not match the bumped version"
  fi
  build_source_and_binary "$TREE" "$output_dir/upgrade-build.log"
  collect_artifacts "$work_dir/src-upgrade" "$output_dir/upgrade"
  run_lintian "$work_dir/src-upgrade" "$output_dir/upgrade-lintian.log" \
    "$output_dir/upgrade-build.log"
  select_packages "$work_dir/src-upgrade"
  dpkg --force-confold -i "${local_debs[@]}"
  installed_version="$(dpkg-query -W -f='${Version}' i2pd)"
  [ "$installed_version" = "$new_version" ] ||
    fail "upgrade installed version $installed_version, expected $new_version"
  check_admin_state
  chmod 0700 /var/log/i2pd
  validate_installed "$TREE" "upgraded-files.txt" 0 1
  remove_and_verify
  if [ -f "$output_dir/build.log" ]; then
    cp -- "$output_dir/build.log" "$output_dir/base/"
  fi
  if [ -f "$output_dir/lintian.log" ]; then
    cp -- "$output_dir/lintian.log" "$output_dir/base/"
  fi
elif [ "$mode" = repro-build ]; then
  prepare_tree base "$work_dir/src"
  install_build_deps "$TREE"
  build_source_and_binary "$TREE" "$output_dir/build.log"
  write_metadata "$work_dir/src" "$TREE"
  collect_artifacts "$work_dir/src" "$output_dir"
fi

printf 'debian-derivative-test: complete (%s, mode=%s)\n' "$distro_id" "$mode"

#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Arch/Artix container package validation.
#
# Runs inside an official Arch Linux or Artix Linux container as root. It
# verifies the supplied deterministic source archive and checksum manifest,
# renders temporary copies of the checked-in PKGBUILD recipes with that
# local archive, builds split packages with makepkg, runs namcap, inspects
# package metadata, performs pacman install/reinstall/upgrade/remove checks
# and verifies init-service file syntax or static contracts. It never starts
# an init system or service, never enables a unit and never publishes a
# package.
#
# NAMCAP_MAX_WARNINGS is a per-package warning budget (default 0) for
# namcap W: diagnostics; raise it only after classifying every warning.
# Any namcap E: diagnostic fails. Package sets must match the recipe's
# pkgname list (no implicit -debug package), and built payloads must not
# retain the temporary build srcdir. --self-test exercises the helper
# predicates without root, build tools or repository mutation.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'arch-build-test: %s\n' "$*" >&2
  exit 1
}

pacman_install() {
  local attempt
  for attempt in 1 2 3 4; do
    if pacman "$@"; then
      return 0
    fi
    if ((attempt < 4)); then
      sleep "$((attempt * 10))"
    fi
  done
  fail "pacman $* failed after 4 attempts"
}

is_known_namcap_false_positive() {
  local package_name=$1 line=$2
  local prefix="$package_name W: "
  case "$package_name" in
    openi2pd | openi2pd-git)
      # Artix's esysusers/etmpfiles pacman hooks own the dependency;
      # namcap only inspects ELF/script references and cannot see hooks.
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('esysusers')" | \
          "$prefix""Dependency included, but may not be needed ('etmpfiles')")
          return 0
          ;;
      esac
      ;;
    openi2pd-tui | openi2pd-git-tui)
      # The TUI split is a client for the local router package; its
      # dependency is a package relationship, not an ELF library link.
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('openi2pd')" | \
          "$prefix""Dependency included, but may not be needed ('openi2pd-git')")
          return 0
          ;;
      esac
      ;;
    openi2pd-openrc)
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('openi2pd')" | \
          "$prefix""Dependency included, but may not be needed ('openrc')")
          return 0
          ;;
      esac
      ;;
    openi2pd-runit)
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('openi2pd')" | \
          "$prefix""Dependency included, but may not be needed ('runit')")
          return 0
          ;;
      esac
      ;;
    openi2pd-s6)
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('openi2pd')" | \
          "$prefix""Dependency included, but may not be needed ('execline')" | \
          "$prefix""Dependency included, but may not be needed ('s6')" | \
          "$prefix""Dependency included, but may not be needed ('s6-rc')")
          return 0
          ;;
      esac
      ;;
    openi2pd-dinit)
      case "$line" in
        "$prefix""Dependency included, but may not be needed ('openi2pd')" | \
          "$prefix""Dependency included, but may not be needed ('dinit')")
          return 0
          ;;
      esac
      ;;
  esac
  return 1
}

check_namcap_output() {
  local package_file=$1 log_file=$2 warning_budget=$3
  local package_name=${4:-fixture}
  local errors=0 warnings=0 known=0 line
  while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in
      "E: "* | *" E: "*)
        errors=$((errors + 1))
        printf 'arch-build-test: namcap error: %s\n' "$line" >&2
        ;;
      "W: "* | *" W: "*)
        if is_known_namcap_false_positive "$package_name" "$line"; then
          known=$((known + 1))
        else
          warnings=$((warnings + 1))
        fi
        ;;
    esac
  done <"$log_file"
  printf 'namcap: package=%s errors=%d warnings=%d known_false_positives=%d warning_budget=%d\n' \
    "$(basename "$package_file")" "$errors" "$warnings" "$known" "$warning_budget"
  if [ "$errors" -ne 0 ]; then
    printf 'arch-build-test: namcap reported %d error(s) for %s\n' \
      "$errors" "$(basename "$package_file")" >&2
    return 1
  fi
  if [ "$errors" -eq 0 ] && [ "$warnings" -gt "$warning_budget" ]; then
    printf 'arch-build-test: namcap reported %d warning(s) for %s (budget %d)\n' \
      "$warnings" "$(basename "$package_file")" "$warning_budget" >&2
    return 1
  fi
  return 0
}

package_name_sets_match() {
  [ "$1" = "$2" ]
}

payload_dir_contains_build_path() {
  local directory=$1 build_dir=$2
  local hits
  hits="$(
    grep -a -r -F -l \
      --exclude='.BUILDINFO' --exclude='.PKGINFO' \
      --exclude='.MTREE' --exclude='.INSTALL' \
      -e "$build_dir" \
      -e "/src/openi2pd-${I2PD_VERSION:-version}" \
      "$directory" 2>/dev/null || true
  )"
  if [ -n "$hits" ]; then
    printf '%s\n' "$hits"
    return 1
  fi
  return 0
}

self_test() {
  local directory
  directory="$(mktemp -d "${TMPDIR:-/tmp}/openi2pd-arch-selftest.XXXXXX")"
  printf 'fixture E: missing dependency\n' >"$directory/namcap-error.log"
  if check_namcap_output fixture "$directory/namcap-error.log" 0 \
    >/dev/null 2>&1; then
    fail "self-test accepted a namcap error diagnostic"
  fi
  printf 'fixture W: warning\n' >"$directory/namcap-warning.log"
  if check_namcap_output fixture "$directory/namcap-warning.log" 0 \
    >/dev/null 2>&1; then
    fail "self-test accepted a namcap warning beyond the zero budget"
  fi
  check_namcap_output fixture "$directory/namcap-warning.log" 1 \
    >/dev/null 2>&1 ||
    fail "self-test rejected a namcap warning within an explicit budget"
  printf "openi2pd W: Dependency included, but may not be needed ('esysusers')\nopeni2pd W: Dependency included, but may not be needed ('etmpfiles')\n" \
    >"$directory/namcap-known.log"
  check_namcap_output fixture "$directory/namcap-known.log" 0 openi2pd \
    >/dev/null 2>&1 ||
    fail "self-test rejected the classified Artix hook dependency warning"
  printf "openi2pd-runit W: Dependency included, but may not be needed ('runit')\n" \
    >"$directory/namcap-known-split.log"
  check_namcap_output fixture "$directory/namcap-known-split.log" 0 openi2pd-runit \
    >/dev/null 2>&1 ||
    fail "self-test rejected the classified init split dependency warning"
  printf "openi2pd-dinit W: Dependency included, but may not be needed ('dinit')\n" \
    >"$directory/namcap-known-dinit.log"
  check_namcap_output fixture "$directory/namcap-known-dinit.log" 0 openi2pd-dinit \
    >/dev/null 2>&1 ||
    fail "self-test rejected the classified dinit split dependency warning"
  printf "openi2pd W: Dependency included, but may not be needed ('systemd')\n" \
    >"$directory/namcap-unknown-hook.log"
  if check_namcap_output fixture "$directory/namcap-unknown-hook.log" 0 openi2pd \
    >/dev/null 2>&1; then
    fail "self-test accepted an unknown dependency warning"
  fi
  printf "openi2pd-runit W: Dependency included, but may not be needed ('esysusers')\n" \
    >"$directory/namcap-wrong-package.log"
  if check_namcap_output fixture "$directory/namcap-wrong-package.log" 0 openi2pd-runit \
    >/dev/null 2>&1; then
    fail "self-test accepted a classified warning for the wrong package"
  fi
  : >"$directory/namcap-clean.log"
  check_namcap_output fixture "$directory/namcap-clean.log" 0 \
    >/dev/null 2>&1 ||
    fail "self-test rejected clean namcap output"
  package_name_sets_match \
    'openi2pd openi2pd-doc openi2pd-tools openi2pd-tui ' \
    'openi2pd openi2pd-doc openi2pd-tools openi2pd-tui ' ||
    fail "self-test rejected matching package-name sets"
  if package_name_sets_match \
    'openi2pd openi2pd-doc openi2pd-tools openi2pd-tui ' \
    'openi2pd openi2pd-debug openi2pd-doc openi2pd-tools openi2pd-tui '; then
    fail "self-test accepted an extra debug package"
  fi
  mkdir -p "$directory/payload-clean" "$directory/payload-dirty"
  printf 'clean payload\n' >"$directory/payload-clean/file.txt"
  printf 'builddir = %s/src\n' "$directory" \
    >"$directory/payload-clean/.BUILDINFO"
  payload_dir_contains_build_path \
    "$directory/payload-clean" "$directory/src" >/dev/null ||
    fail "self-test flagged package metadata or a clean payload"
  printf '%s\n' "$directory/src/openi2pd-1.2.3/libi2pd/Foo.cpp" \
    >"$directory/payload-dirty/file.txt"
  if payload_dir_contains_build_path \
    "$directory/payload-dirty" "$directory/src" >/dev/null 2>&1; then
    fail "self-test missed an embedded build srcdir path"
  fi
  rm -rf -- "$directory"
}

if [ "${1:-}" = "--self-test" ]; then
  self_test
  printf 'arch-build-test: self-test passed\n'
  exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
  fail "must run as root inside the disposable Arch/Artix container"
fi

orig_pwd="$PWD"
repo_root="${PROJECT_ROOT:-$orig_pwd}"
distro_id="${DISTRO_ID:-arch-local}"
distro_name="${DISTRO_NAME:-Arch Linux}"
init_system="${INIT_SYSTEM:-systemd}"
arch_image="${ARCH_IMAGE:-unavailable}"
recipe_dirs="${RECIPE_DIRS:-contrib/arch/openi2pd}"
validate_upgrade="${VALIDATE_UPGRADE:-1}"
build_mode="${BUILD_MODE:-container}"
case "$init_system" in
  systemd | openrc | runit | s6 | dinit) ;;
  *) fail "unsupported INIT_SYSTEM: $init_system" ;;
esac
case "$validate_upgrade" in
  0 | 1) ;;
  *) fail "VALIDATE_UPGRADE must be 0 or 1" ;;
esac
case "$build_mode" in
  container | clean-chroot) ;;
  *) fail "BUILD_MODE must be container or clean-chroot" ;;
esac

[ -n "${SOURCE_ARCHIVE:-}" ] || fail "SOURCE_ARCHIVE is required"
[ -n "${SOURCE_SHA256_FILE:-}" ] || fail "SOURCE_SHA256_FILE is required"
[ -n "${SOURCE_DATE_EPOCH:-}" ] || fail "SOURCE_DATE_EPOCH is required"
case "$SOURCE_DATE_EPOCH" in
  *[!0-9]*) fail "SOURCE_DATE_EPOCH must be an integer" ;;
esac
[ -n "${I2PD_VERSION:-}" ] || fail "I2PD_VERSION is required"
namcap_max_warnings="${NAMCAP_MAX_WARNINGS:-0}"
case "$namcap_max_warnings" in
  '' | *[!0-9]*) fail "NAMCAP_MAX_WARNINGS must be a non-negative integer" ;;
esac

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

output_dir="$(resolve_path "${OUTPUT_DIR:-arch-out/$distro_id}")"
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

umask 022
work_dir="$(mktemp -d "${TMPDIR:-/tmp}/openi2pd-arch.XXXXXX")"
chmod 0755 "$work_dir"
cleanup() {
  local rc=$?
  trap - EXIT
  if [ -n "${HOST_UID:-}" ] && [ -n "${HOST_GID:-}" ] &&
    [ -d "$output_dir" ]; then
    chown -R "$HOST_UID:$HOST_GID" "$output_dir" 2>/dev/null || true
  fi
  rm -rf -- "$work_dir"
  exit "$rc"
}
trap cleanup EXIT

printf 'arch-build-test: %s (%s, init=%s) archive=%s sha256=%s\n' \
  "$distro_id" "$distro_name" "$init_system" "$archive_name" "$actual_sha"

pacman_install -Syu --noconfirm --needed \
  base-devel cmake ninja git perl boost boost-libs openssl zlib miniupnpc \
  ncurses namcap shadow

if pacman -Si devtools >/dev/null 2>&1; then
  pacman_install -S --noconfirm --needed devtools
elif [ "$build_mode" = clean-chroot ]; then
  fail "clean-chroot mode requires the Arch devtools package"
else
  printf 'devtools=unavailable\n' >>"$output_dir/tools-unavailable.txt"
fi
chroot_parent="$work_dir/chroot"
if [ "$build_mode" = clean-chroot ]; then
  mkdir -p "$chroot_parent"
  if ! mkarchroot -f "$chroot_parent/root" base-devel \
    >"$output_dir/mkarchroot.log" 2>&1; then
    fail "mkarchroot failed; clean-chroot requires mount/namespace privileges"
  fi
fi
case "$init_system" in
  systemd) pacman_install -S --noconfirm --needed systemd ;;
  openrc) pacman_install -S --noconfirm --needed openrc ;;
  runit) pacman_install -S --noconfirm --needed runit ;;
  s6)
    pacman_install -S --noconfirm --needed s6 execline s6-rc
    ;;
  dinit) pacman_install -S --noconfirm --needed dinit ;;
esac
if pacman -Si esysusers >/dev/null 2>&1 &&
  pacman -Si etmpfiles >/dev/null 2>&1; then
  pacman_install -S --noconfirm --needed esysusers etmpfiles
else
  printf 'esysusers_etmpfiles=unavailable-on-this-distribution\n' \
    >>"$output_dir/tools-unavailable.txt"
fi

if ! id -u builder >/dev/null 2>&1; then
  useradd -m -s /bin/bash builder
fi

{
  for tool in makepkg pacman namcap pkgctl makechrootpkg mkarchroot; do
    if command -v "$tool" >/dev/null 2>&1; then
      printf '%s=%s\n' "$tool" \
        "$("$tool" --version 2>&1 | head -n 1 || true)"
    else
      printf '%s=unavailable\n' "$tool"
    fi
  done
  printf 'os_release=%s\n' "$(
    awk -F= '$1 == "PRETTY_NAME" { gsub(/"/, "", $2); print $2; exit }' \
      /etc/os-release 2>/dev/null || printf unknown
  )"
  printf 'kernel=%s\n' "$(uname -srm)"
  printf 'init_system=%s\n' "$init_system"
  printf 'image=%s\n' "$arch_image"
} >"$output_dir/tools.txt"

# The checked-in recipes bind the last published archive. Only the
# disposable build tree may consume this job's verified source.
perl "$repo_root/tools/scripts/update-packaging-metadata.pl" --check \
  --tree "$repo_root" --version "$I2PD_VERSION" ||
  fail "published recipe metadata is inconsistent"
recipe_version="$(sed -nE 's/^[0-9a-f]{64}  openi2pd-([0-9]+[.][0-9]+[.][0-9]+)-source[.]tar[.]gz$/\1/p' "$repo_root/contrib/rpm/source.sha256")"
[[ "$recipe_version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] ||
  fail "invalid published archive version"
[ "$archive_name" = "openi2pd-$I2PD_VERSION-source.tar.gz" ] ||
  fail "candidate archive filename does not match product version"

render_recipe() {
  local recipe_rel=$1 dest=$2 pkgrel_override=${3:-}
  local recipe_dir="$repo_root/$recipe_rel"
  local source_pkgbuild="$recipe_dir/PKGBUILD"
  [ -f "$source_pkgbuild" ] ||
    fail "missing PKGBUILD for recipe $recipe_rel"
  mkdir -p "$dest"
  local entry
  for entry in "$recipe_dir"/* "$recipe_dir"/.[!.]*; do
    if [ -f "$entry" ]; then
      cp -- "$entry" "$dest/"
    fi
  done
  local source_pkgver base_pkgrel
  source_pkgver="$(
    awk -F= '/^pkgver=/ { value = $2; gsub(/["'\''[:space:]]/, "", value); print value; exit }' \
      "$source_pkgbuild"
  )"
  [ "$source_pkgver" = "$recipe_version" ] ||
    fail "PKGBUILD pkgver $source_pkgver differs from $recipe_version for $recipe_rel"
  base_pkgrel="$(
    awk -F= '/^pkgrel=/ { value = $2; gsub(/["'\''[:space:]]/, "", value); print value; exit }' \
      "$source_pkgbuild"
  )"
  case "$base_pkgrel" in
    '' | 0 | 0.* | *[!0-9.]* | *. | *..*)
      fail "invalid pkgrel '$base_pkgrel' in $recipe_rel/PKGBUILD"
      ;;
  esac
  if [ -z "$pkgrel_override" ]; then
    pkgrel_override="$base_pkgrel"
  fi
  # The temporary copy uses the deterministic archive in place of the
  # checked-in source. Git recipes keep pkgver= as a static product
  # version and derive it from .git metadata in pkgver(); disable that
  # hook and point _source_dir at the archive's versioned top directory.
  # The checked-in PKGBUILD and its VCS source/pin remain untouched.
  local git_recipe=0
  if grep -Eq "^_source_dir=['\"]openi2pd['\"]$" "$source_pkgbuild"; then
    git_recipe=1
  fi
  awk -v archive="$archive_name" -v sha="$actual_sha" \
    -v pkgrel="$pkgrel_override" -v pkgver="$I2PD_VERSION" \
    -v git_recipe="$git_recipe" '
    BEGIN { in_source = 0; in_sha = 0; in_pkgver = 0 }
    /^pkgver=/ { print "pkgver=" pkgver; next }
    /^pkgver\(\)[[:space:]]*\{/ {
      print "pkgver() {"
      print "\tprintf \047%s\\n\047 \"" pkgver "\""
      print "}"
      in_pkgver = 1
      next
    }
    in_pkgver {
      if ($0 ~ /^}/) in_pkgver = 0
      next
    }
    git_recipe == 1 && /^_source_dir=/ {
      print "_source_dir=\"openi2pd-" pkgver "\""
      next
    }
    /^source=\(/ {
      print "source=(\"" archive "\")"
      if ($0 !~ /\)/) in_source = 1
      next
    }
    in_source {
      if ($0 ~ /\)/) in_source = 0
      next
    }
    /^sha256sums=\(/ {
      print "sha256sums=(\047" sha "\047)"
      if ($0 !~ /\)/) in_sha = 1
      next
    }
    in_sha {
      if ($0 ~ /\)/) in_sha = 0
      next
    }
    /^pkgrel=/ { print "pkgrel=" pkgrel; next }
    { print }
  ' "$source_pkgbuild" >"$dest/PKGBUILD" ||
    fail "cannot render PKGBUILD for $recipe_rel"
  cp -- "$archive" "$dest/$archive_name"
  bash -n "$dest/PKGBUILD" ||
    fail "rendered PKGBUILD has invalid bash syntax for $recipe_rel"
  local install_file
  for install_file in "$dest"/*.install; do
    if [ -f "$install_file" ]; then
      bash -n "$install_file" ||
        fail "recipe install script has invalid bash syntax: $install_file"
    fi
  done
  chown -R builder:builder "$dest"
}

normalize_srcinfo() {
  awk -F= -v expected="$2" -v product="$I2PD_VERSION" '
    /^[[:space:]]*pkgver[[:space:]]*=/ {
      value = $2
      gsub(/[[:space:]]/, "", value)
      if (value != expected || ++versions > 1) exit 1
      print "\tpkgver = " product
      next
    }
    END { if (versions != 1) exit 1 }
    /^[[:space:]]*source[[:space:]]*=/ {
      print "\tsource = <local-archive>"
      next
    }
    /^[[:space:]]*sha256sums[[:space:]]*=/ {
      print "\tsha256sums = <local-checksum>"
      next
    }
    /^[[:space:]]*pkgrel[[:space:]]*=/ {
      print "\tpkgrel = <ci>"
      next
    }
    /^[[:space:]]*(depends|provides)[[:space:]]*=.*openi2pd/ {
      line = $0
      if (sub(/=[0-9]+\.[0-9]+\.[0-9]+(-[0-9]+([.][0-9]+)*)?[[:space:]]*$/, "=<ci-version>", line)) {
        print line
        next
      }
    }
    { print }
  ' "$1"
}

compare_checked_srcinfo() {
  local recipe_rel=$1 label=$2 generated=$3
  local checked_in="$repo_root/$recipe_rel/.SRCINFO"
  [ -f "$checked_in" ] ||
    fail "missing checked-in .SRCINFO for recipe $recipe_rel"
  local expected="$output_dir/srcinfo/$label.checked.SRCINFO"
  local actual="$output_dir/srcinfo/$label.generated.SRCINFO"
  normalize_srcinfo "$checked_in" "$recipe_version" >"$expected" ||
    fail "wrong checked-in .SRCINFO pkgver for $recipe_rel"
  normalize_srcinfo "$generated" "$I2PD_VERSION" >"$actual" ||
    fail "wrong generated .SRCINFO pkgver for $recipe_rel"
  if ! diff -u "$expected" "$actual" \
    >"$output_dir/srcinfo/$label.srcinfo.diff"; then
    fail "generated .SRCINFO differs from checked-in metadata for $recipe_rel"
  fi
}

build_recipe() {
  local recipe_rel=$1 parent=$2 pkgrel_override=${3:-}
  local label=${recipe_rel//\//_}
  local build_dir="$parent/$label"
  local pkgdest="$build_dir/pkgs"
  render_recipe "$recipe_rel" "$build_dir" "$pkgrel_override"
  if [ -n "$pkgrel_override" ] &&
    grep -Fq -- '-DBUILD_TESTING=ON' "$build_dir/PKGBUILD"; then
    # The dotted-pkgrel upgrade package installs the same payload as the
    # already tested base row; skip compiling the test executables and the
    # repeated CTest run to avoid a second full test build.
    sed -i 's/-DBUILD_TESTING=ON/-DBUILD_TESTING=OFF/' "$build_dir/PKGBUILD"
    grep -Fq -- '-DBUILD_TESTING=OFF' "$build_dir/PKGBUILD" ||
      fail "upgrade PKGBUILD lacks BUILD_TESTING=OFF for $recipe_rel"
    bash -n "$build_dir/PKGBUILD" ||
      fail "rendered upgrade PKGBUILD has invalid bash syntax for $recipe_rel"
  fi
  mkdir -p "$pkgdest"
  chown -R builder:builder "$build_dir"
  # Artix init packages depend on the split openi2pd package built in this
  # same run but not yet installed in pacman; verify names/versions via
  # .SRCINFO/pacman metadata and install the complete set together later.
  local makepkg_args=(--noconfirm --force --nodeps)
  local chroot_makepkg_args=(--noconfirm --nodeps)
  local suffix=base
  if [ -z "$pkgrel_override" ]; then
    makepkg_args+=(--cleanbuild)
  else
    makepkg_args+=(--nocheck)
    chroot_makepkg_args+=(--nocheck)
    suffix=upgrade
  fi
  local build_log="$output_dir/build-$label-$suffix.log"
  if [ "$build_mode" = clean-chroot ]; then
    if ! (
      cd "$build_dir"
      SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH" \
        PACKAGER='openi2pd CI <ci@users.noreply.github.com>' \
        PKGDEST="$pkgdest" \
        makechrootpkg -c -r "$chroot_parent" -- "${chroot_makepkg_args[@]}"
    ) 2>&1 | tee "$build_log"; then
      fail "makechrootpkg failed for recipe $recipe_rel"
    fi
  elif ! (
    cd "$build_dir"
    runuser -u builder -- env \
      HOME=/home/builder \
      LC_ALL=C \
      TZ=UTC \
      SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH" \
      PACKAGER='openi2pd CI <ci@users.noreply.github.com>' \
      PKGDEST="$pkgdest" \
      SRCDEST="$build_dir/src-cache" \
      LOGDEST="$build_dir/logs" \
      MAKEFLAGS="-j$(nproc)" \
      makepkg "${makepkg_args[@]}"
  ) 2>&1 | tee "$build_log"; then
    fail "makepkg failed for recipe $recipe_rel"
  fi
  mkdir -p "$output_dir/srcinfo"
  if ! (
    cd "$build_dir"
    runuser -u builder -- env HOME=/home/builder LC_ALL=C TZ=UTC \
      makepkg --printsrcinfo
  ) >"$output_dir/srcinfo/$label.SRCINFO"; then
    fail "makepkg --printsrcinfo failed for recipe $recipe_rel"
  fi
  [ -s "$output_dir/srcinfo/$label.SRCINFO" ] ||
    fail "empty .SRCINFO for recipe $recipe_rel"
  compare_checked_srcinfo "$recipe_rel" "$label" \
    "$output_dir/srcinfo/$label.SRCINFO"
  mkdir -p "$output_dir/packages/$suffix"
  mapfile -d '' -t built_packages < <(
    find "$pkgdest" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
      -print0 | LC_ALL=C sort -z
  )
  ((${#built_packages[@]} > 0)) ||
    fail "makepkg produced no package for recipe $recipe_rel"
  local expected_package_names actual_package_names
  expected_package_names="$(
    awk '/^pkgname = / { sub(/^pkgname = /, ""); print }' \
      "$output_dir/srcinfo/$label.SRCINFO" | LC_ALL=C sort | tr '\n' ' '
  )"
  actual_package_names="$(
    package_names_from_dir "$pkgdest" | LC_ALL=C sort | tr '\n' ' '
  )"
  package_name_sets_match \
    "$expected_package_names" "$actual_package_names" ||
    fail "built package set for $recipe_rel is '$actual_package_names', expected '$expected_package_names'"
  local package_file extract_dir
  for package_file in "${built_packages[@]}"; do
    extract_dir="$work_dir/payload-$label-$(basename "$package_file")"
    rm -rf -- "$extract_dir"
    mkdir -p "$extract_dir"
    if command -v bsdtar >/dev/null 2>&1; then
      bsdtar -xf "$package_file" -C "$extract_dir" ||
        fail "cannot extract $(basename "$package_file")"
    elif command -v zstd >/dev/null 2>&1; then
      zstd -dc -- "$package_file" | tar -xf - -C "$extract_dir" ||
        fail "cannot extract $(basename "$package_file")"
    else
      fail "cannot extract package payload: bsdtar and zstd are unavailable"
    fi
    if ! payload_dir_contains_build_path "$extract_dir" "$build_dir" \
      >"$work_dir/payload-hits.txt"; then
      rm -rf -- "$extract_dir"
      fail "$(basename "$package_file") embeds the build srcdir: $(head -n 1 "$work_dir/payload-hits.txt")"
    fi
    rm -rf -- "$extract_dir"
    cp -- "$package_file" "$output_dir/packages/$suffix/"
  done
  printf '%s\n' "$recipe_rel"
}

build_set() {
  local parent=$1 pkgrel_override=${2:-}
  local recipes=()
  read -r -a recipes <<<"$recipe_dirs"
  local recipe
  for recipe in "${recipes[@]}"; do
    build_recipe "$recipe" "$parent" "$pkgrel_override"
  done
}

package_name_from_file() {
  local package_file=$1
  pacman -Qip "$package_file" |
    awk -F: '
      $1 ~ /^Name[[:space:]]*$/ {
        value = $2
        gsub(/^[[:space:]]+|[[:space:]]+$/, "", value)
        print value
        exit
      }
    '
}

package_names_from_dir() {
  local directory=$1 package_file
  mapfile -d '' -t package_files < <(
    find "$directory" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
      -print0 | LC_ALL=C sort -z
  )
  for package_file in "${package_files[@]}"; do
    package_name_from_file "$package_file"
  done
}

inspect_packages() {
  local directory=$1 label=$2
  mapfile -d '' -t package_files < <(
    find "$directory" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
      -print0 | LC_ALL=C sort -z
  )
  ((${#package_files[@]} > 0)) || fail "no built packages in $directory"
  : >"$output_dir/$label-metadata.txt"
  : >"$output_dir/$label-namcap.log"
  local package_file
  for package_file in "${package_files[@]}"; do
    {
      printf '== %s ==\n' "$(basename "$package_file")"
      pacman -Qip "$package_file"
      printf -- '-- files --\n'
      pacman -Qlp "$package_file"
    } >>"$output_dir/$label-metadata.txt"
    if pacman -Qlp "$package_file" |
      awk '
        {
          path = $2
          if (path ~ /^\/var(\/|$)/ || path ~ /^\/run\/i2pd(\/|$)/) found = 1
        }
        END { exit !found }
      '; then
      fail "$(basename "$package_file") owns a /var or /run runtime path"
    fi
    if [ "$init_system" != systemd ]; then
      if pacman -Qlp "$package_file" |
        awk 'index($2, "/usr/lib/systemd/system/") == 1 { found = 1 }
          END { exit !found }'; then
        fail "$(basename "$package_file") installs a systemd unit on non-systemd Artix"
      fi
      if pacman -Qip "$package_file" |
        awk -F: '
          $1 ~ /^Depends On[[:space:]]*$/ {
            count = split($2, deps, /[[:space:],]+/)
            for (i = 1; i <= count; i++)
              if (deps[i] == "systemd" || deps[i] ~ /^libsystemd[0-9]*$/) found = 1
          }
          END { exit !found }
        '; then
        fail "$(basename "$package_file") depends on systemd/libsystemd on Artix"
      fi
    fi
    local namcap_log="$work_dir/namcap-current.log"
    local namcap_status=0
    : >"$namcap_log"
    # Root's PATH puts /usr/sbin before /usr/bin; on Arch /usr/sbin is a
    # symlink to /usr/bin, so namcap's `which perl` sees a symlink path
    # that the perl package does not own (namcap FS#66430). Use the
    # canonical bin directories so script interpreter ownership resolves.
    PATH=/usr/bin:/bin /usr/bin/namcap "$package_file" \
      >"$namcap_log" 2>&1 || namcap_status=$?
    cat "$namcap_log" >>"$output_dir/$label-namcap.log"
    cat "$namcap_log"
    [ "$namcap_status" -eq 0 ] ||
      fail "namcap failed for $(basename "$package_file") with status $namcap_status"
    check_namcap_output "$package_file" "$namcap_log" \
      "$namcap_max_warnings" "$(package_name_from_file "$package_file")" ||
      fail "namcap diagnostic check failed for $(basename "$package_file")"
  done
}

install_package_set() {
  local directory=$1
  mapfile -d '' -t install_files < <(
    find "$directory" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
      -print0 | LC_ALL=C sort -z
  )
  ((${#install_files[@]} > 0)) || fail "no packages to install from $directory"
  pacman -U --noconfirm "${install_files[@]}"
}

check_sh_script() {
  local path=$1 shebang
  [ -f "$path" ] || fail "missing init script: $path"
  shebang="$(head -n 1 "$path")"
  if [[ "$shebang" =~ ^#![[:space:]]*(/usr/bin/|/bin/)(env[[:space:]]+)?(sh|bash|dash|ksh)([[:space:]]|$) ]]; then
    sh -n "$path" || fail "invalid shell syntax in $path"
  fi
}

# Official Arch and Artix container images apply pacman NoExtract rules to
# /usr/share/doc, /usr/share/man and /usr/share/info. Such files remain in
# the package (and local package database) but are intentionally absent on
# disk, so validate those paths through package ownership instead.
package_owns_path() {
  local package_list=$1 path=$2 package_name
  local -a package_names=()
  read -r -a package_names <<<"$package_list"
  for package_name in "${package_names[@]}"; do
    if pacman -Ql "$package_name" |
      awk -v path="$path" '$2 == path { found = 1 } END { exit !found }'; then
      return 0
    fi
  done
  return 1
}

validate_init_assets() {
  local log=$1
  {
    printf 'init_system=%s\n' "$init_system"
    case "$init_system" in
      systemd)
        [ -f /usr/lib/systemd/system/i2pd.service ] ||
          fail "missing systemd unit at /usr/lib/systemd/system/i2pd.service"
        [ -f /usr/lib/sysusers.d/i2pd.conf ] ||
          fail "missing sysusers policy"
        [ -f /usr/lib/tmpfiles.d/i2pd.conf ] ||
          fail "missing tmpfiles policy"
        if command -v systemd-analyze >/dev/null 2>&1; then
          systemd-analyze verify --man=no \
            /usr/lib/systemd/system/i2pd.service \
            >"$output_dir/systemd-analyze.log" 2>&1 ||
            fail "systemd-analyze rejected the installed unit"
        fi
        if command -v systemd-sysusers >/dev/null 2>&1; then
          systemd-sysusers /usr/lib/sysusers.d/i2pd.conf \
            >"$output_dir/sysusers.log" 2>&1 ||
            fail "systemd-sysusers rejected the packed policy"
        fi
        if command -v systemd-tmpfiles >/dev/null 2>&1; then
          systemd-tmpfiles --create /usr/lib/tmpfiles.d/i2pd.conf \
            >"$output_dir/tmpfiles.log" 2>&1 ||
            fail "systemd-tmpfiles rejected the packed policy"
        fi
        grep -Fq 'KillMode=mixed' /usr/lib/systemd/system/i2pd.service ||
          fail "systemd unit lacks KillMode=mixed"
        grep -Fq 'TimeoutStopSec=660' /usr/lib/systemd/system/i2pd.service ||
          fail "systemd unit lacks the 660-second stop budget"
        ;;
      openrc)
        [ -x /etc/init.d/i2pd ] || fail "missing executable /etc/init.d/i2pd"
        [ -f /etc/conf.d/i2pd ] || fail "missing /etc/conf.d/i2pd"
        sh -n /etc/init.d/i2pd ||
          fail "invalid shell syntax in /etc/init.d/i2pd"
        sh -n /etc/conf.d/i2pd || fail "invalid shell syntax in /etc/conf.d/i2pd"
        grep -Fq 'supervise-daemon' /etc/init.d/i2pd ||
          fail "OpenRC script does not use supervise-daemon"
        grep -Fq 'retry:=SIGINT/660' /etc/init.d/i2pd ||
          fail "OpenRC script lacks the 660-second stop budget"
        grep -Fq 'checkpath -d -m 0700' /etc/init.d/i2pd ||
          fail "OpenRC script does not create private directories"
        grep -Fq -- "supervise-daemon \"\${RC_SVCNAME}\" --signal HUP" \
          /etc/init.d/i2pd ||
          fail "OpenRC script reload signal ordering changed"
        ;;
      runit)
        local runit_dir=
        for candidate in /etc/runit/sv/i2pd /etc/sv/i2pd; do
          if [ -d "$candidate" ]; then
            runit_dir=$candidate
            break
          fi
        done
        [ -n "$runit_dir" ] || fail "missing runit service directory"
        [ -x "$runit_dir/run" ] || fail "missing runit run script"
        [ -x "$runit_dir/finish" ] || fail "missing runit finish script"
        [ -x "$runit_dir/log/run" ] || fail "missing runit log/run script"
        [ -f "$runit_dir/log/config" ] || fail "missing runit log/config"
        check_sh_script "$runit_dir/run"
        check_sh_script "$runit_dir/finish"
        check_sh_script "$runit_dir/log/run"
        grep -Fq -- '--foreground' "$runit_dir/run" ||
          fail "runit run script lacks --foreground"
        ;;
      s6)
        local s6_dir=/etc/s6/sv/i2pd
        [ -d "$s6_dir" ] || fail "missing Artix s6-rc source directory $s6_dir"
        [ -x "$s6_dir/run" ] || fail "missing s6 run script"
        [ -x "$s6_dir/finish" ] || fail "missing s6 finish script"
        [ -f "$s6_dir/type" ] &&
          [ "$(tr -d '[:space:]' <"$s6_dir/type")" = longrun ] ||
          fail "s6 type must be longrun"
        [ -f "$s6_dir/timeout-kill" ] &&
          [ "$(tr -d '[:space:]' <"$s6_dir/timeout-kill")" = 660000 ] ||
          fail "s6 timeout-kill must be 660000"
        [ -f "$s6_dir/timeout-finish" ] &&
          [ "$(tr -d '[:space:]' <"$s6_dir/timeout-finish")" = 10000 ] ||
          fail "s6 timeout-finish must be 10000"
        [ -f "$s6_dir/down-signal" ] &&
          [ "$(tr -d '[:space:]' <"$s6_dir/down-signal")" = INT ] ||
          fail "s6 down-signal must be INT"
        [ ! -e "$s6_dir/notification-fd" ] ||
          fail "s6 service must not ship notification-fd"
        check_sh_script "$s6_dir/run"
        check_sh_script "$s6_dir/finish"
        grep -Fq -- '--foreground' "$s6_dir/run" ||
          fail "s6 run script lacks --foreground"
        grep -Fq 's6-softlimit -o 8192' "$s6_dir/run" ||
          fail "s6 run script lacks the descriptor budget"
        grep -Fq 's6-setuidgid i2pd' "$s6_dir/run" ||
          fail "s6 run script does not drop to i2pd"
        grep -Fq '/bin/sleep 5' "$s6_dir/finish" ||
          fail "s6 finish script lacks the five-second backoff"
        ;;
      dinit)
        [ -f /etc/dinit.d/i2pd ] || fail "missing /etc/dinit.d/i2pd"
        grep -Fq 'type = process' /etc/dinit.d/i2pd ||
          fail "dinit service lacks type = process"
        grep -Fq 'run-as = i2pd' /etc/dinit.d/i2pd ||
          fail "dinit service lacks run-as = i2pd"
        grep -Fq 'stop-timeout = 660' /etc/dinit.d/i2pd ||
          fail "dinit service lacks stop-timeout = 660"
        grep -Fq 'term-signal = INT' /etc/dinit.d/i2pd ||
          fail "dinit service lacks term-signal = INT"
        grep -Fq 'restart = on-failure' /etc/dinit.d/i2pd ||
          fail "dinit service lacks restart = on-failure"
        grep -Fq 'options: signal-process-only' /etc/dinit.d/i2pd ||
          fail "dinit service lacks signal-process-only"
        ;;
    esac
    if [ "$init_system" != systemd ]; then
      [ ! -e /usr/lib/systemd/system/i2pd.service ] ||
        fail "non-systemd installation must not include a systemd unit"
      [ ! -e /lib/systemd/system/i2pd.service ] ||
        fail "non-systemd installation must not include a systemd unit"
    fi
    printf 'service_files=verified-static-only\n'
    printf 'service_start=not-tested-in-container\n'
  } >"$output_dir/$log"
}

validate_installed() {
  local log=$1
  local package_list=$2
  for binary in i2pd i2pdctl autoconf_i2pd b33address b33offlinekeys famtool \
    i2pbase64 keygen keyinfo offlinekeys regaddr regaddr_3ld regaddralias \
    routerinfo vain verifyhost x25519 i2pd-tui; do
    [ -x "/usr/bin/$binary" ] || fail "missing installed binary: $binary"
  done
  i2pd --version >"$output_dir/version-i2pd.txt" 2>&1 ||
    fail "installed i2pd --version failed"
  i2pd-tui --version >"$output_dir/version-i2pd-tui.txt" 2>&1 ||
    fail "installed i2pd-tui --version failed"
  [ -f /etc/i2pd/i2pd.conf ] || fail "missing /etc/i2pd/i2pd.conf"
  [ -f /etc/i2pd/tunnels.conf ] || fail "missing /etc/i2pd/tunnels.conf"
  [ -f /etc/i2pd/subscriptions.txt ] ||
    fail "missing /etc/i2pd/subscriptions.txt"
  [ -f /usr/lib/sysusers.d/i2pd.conf ] ||
    fail "missing /usr/lib/sysusers.d/i2pd.conf"
  [ -f /usr/lib/tmpfiles.d/i2pd.conf ] ||
    fail "missing /usr/lib/tmpfiles.d/i2pd.conf"
  [ -d /usr/share/i2pd/certificates ] ||
    fail "missing /usr/share/i2pd/certificates"
  if [ ! -f /usr/share/doc/i2pd/docs/LICENSE ] &&
    ! package_owns_path "$package_list" /usr/share/doc/i2pd/docs/LICENSE; then
    fail "missing filtered documentation license"
  fi
  for manpage in i2pd.1 i2pd-tui.1 i2pdctl.1 openi2pd-tools.1; do
    if [ ! -e "/usr/share/man/man1/$manpage" ] &&
      [ ! -e "/usr/share/man/man1/$manpage.gz" ] &&
      ! package_owns_path "$package_list" "/usr/share/man/man1/$manpage" &&
      ! package_owns_path "$package_list" "/usr/share/man/man1/$manpage.gz"; then
      fail "missing installed man page: $manpage"
    fi
  done
  [ -f /usr/share/metainfo/openi2pd.metainfo.xml ] ||
    fail "missing installed AppStream metadata"
  if command -v appstreamcli >/dev/null 2>&1; then
    appstreamcli validate --no-net /usr/share/metainfo/openi2pd.metainfo.xml \
      >"$output_dir/appstreamcli-validate.log" 2>&1 ||
      fail "appstreamcli rejected the AppStream metadata"
  fi
  getent passwd i2pd >/dev/null || fail "missing i2pd account"
  getent group i2pd >/dev/null || fail "missing i2pd group"
  for dir in /var/lib/i2pd /run/i2pd; do
    [ -d "$dir" ] || fail "missing runtime/state directory: $dir"
    [ "$(stat -c '%U:%G %a' "$dir")" = "i2pd:i2pd 700" ] ||
      fail "$dir has unexpected ownership or mode"
  done
  [ -d /var/log/i2pd ] || fail "missing runtime/state directory: /var/log/i2pd"
  [ "$(stat -c '%U:%G' /var/log/i2pd)" = "i2pd:i2pd" ] ||
    fail "/var/log/i2pd has unexpected ownership"
  case "$(stat -c '%a' /var/log/i2pd)" in
    700 | 750) ;;
    *) fail "/var/log/i2pd has unexpected mode" ;;
  esac
  {
    printf '== installed packages ==\n'
    pacman -Q | LC_ALL=C sort
    printf '== package files ==\n'
    local package_names=()
    read -r -a package_names <<<"$package_list"
    local package_name
    for package_name in "${package_names[@]}"; do
      printf '== %s ==\n' "$package_name"
      pacman -Ql "$package_name"
    done
    printf '== versions ==\n'
    cat "$output_dir/version-i2pd.txt" "$output_dir/version-i2pd-tui.txt"
  } >"$output_dir/$log"
}

mark_admin_state() {
  printf '\n# openi2pd ci conffile marker\n' >>/etc/i2pd/i2pd.conf
  install -d -o i2pd -g i2pd -m 0700 /var/lib/i2pd/netDb
  install -o i2pd -g i2pd -m 0600 /dev/null \
    /var/lib/i2pd/netDb/.ci-preserve
  chmod 0750 /var/log/i2pd
  [ "$(stat -c '%a' /var/log/i2pd)" = "750" ] ||
    fail "cannot establish the administrator log directory mode"
}

check_admin_state() {
  local phase=$1
  local config_file=/etc/i2pd/i2pd.conf
  if [ ! -f "$config_file" ]; then
    if [ -f /etc/i2pd/i2pd.conf.pacnew ]; then
      config_file=/etc/i2pd/i2pd.conf.pacnew
    fi
  fi
  grep -Fq '# openi2pd ci conffile marker' "$config_file" ||
    fail "pacman lost the administrator conffile marker"
  [ -f /var/lib/i2pd/netDb/.ci-preserve ] ||
    fail "pacman removed persistent state"
  [ "$(stat -c '%U:%G %a' /var/lib/i2pd/netDb/.ci-preserve)" = \
    "i2pd:i2pd 600" ] || fail "state file ownership or mode changed"
  case "$phase" in
    pre)
      [ "$(stat -c '%a' /var/log/i2pd)" = "750" ] ||
        fail "administrator log directory mode was not established before package operation"
      ;;
    post)
      case "$(stat -c '%a' /var/log/i2pd)" in
        700 | 750) ;;
        *) fail "package operation left an unexpected log directory mode" ;;
      esac
      ;;
    *) fail "unknown admin-state phase: $phase" ;;
  esac
}

remove_packages() {
  local names=()
  read -r -a names <<<"$1"
  ((${#names[@]} > 0)) || fail "no package names supplied for removal"
  pacman -R --noconfirm "${names[@]}"
  [ ! -e /usr/bin/i2pd ] || fail "remove retained /usr/bin/i2pd"
  [ -f /var/lib/i2pd/netDb/.ci-preserve ] ||
    fail "remove deleted persistent state under /var/lib/i2pd"
  if [ -f /etc/i2pd/i2pd.conf ]; then
    grep -Fq '# openi2pd ci conffile marker' /etc/i2pd/i2pd.conf ||
      fail "remove modified the preserved configuration"
  elif [ -f /etc/i2pd/i2pd.conf.pacsave ]; then
    grep -Fq '# openi2pd ci conffile marker' /etc/i2pd/i2pd.conf.pacsave ||
      fail "remove modified the saved configuration"
  else
    fail "remove lost the configuration marker"
  fi
}

build_set "$work_dir/base"
base_names="$(package_names_from_dir "$output_dir/packages/base" | tr '\n' ' ')"
[ -n "$base_names" ] || fail "cannot determine base package names"
inspect_packages "$output_dir/packages/base" base
install_package_set "$output_dir/packages/base"
validate_init_assets "init-assets.txt"
validate_installed "installed-files.txt" "$base_names"
mark_admin_state
check_admin_state pre

install_package_set "$output_dir/packages/base"
check_admin_state post
validate_installed "reinstalled-files.txt" "$base_names"

derive_upgrade_pkgrel() {
  local base_rel=$1 major minor
  case "$base_rel" in
    *.*)
      major=${base_rel%%.*}
      minor=${base_rel#*.}
      printf '%s.%d\n' "$major" "$((minor + 1))"
      ;;
    *)
      printf '%d\n' "$((base_rel + 1))"
      ;;
  esac
}

if [ "$validate_upgrade" = 1 ]; then
  first_recipe=${recipe_dirs%% *}
  first_pkgbuild="$repo_root/$first_recipe/PKGBUILD"
  base_rel="$(
    awk -F= '/^pkgrel=/ { value = $2; gsub(/["'\''[:space:]]/, "", value); print value; exit }' \
      "$first_pkgbuild"
  )"
  case "$base_rel" in
    '' | 0 | 0.* | *[!0-9.]* | *. | *..*)
      fail "cannot determine valid recipe pkgrel for upgrade: '$base_rel'"
      ;;
  esac
  upgrade_rel="$(derive_upgrade_pkgrel "$base_rel")"
  build_set "$work_dir/upgrade" "$upgrade_rel"
  upgrade_names="$(
    package_names_from_dir "$output_dir/packages/upgrade" | tr '\n' ' '
  )"
  [ -n "$upgrade_names" ] || fail "cannot determine upgrade package names"
  inspect_packages "$output_dir/packages/upgrade" upgrade
  install_package_set "$output_dir/packages/upgrade"
  check_admin_state post
  upgrade_name_array=()
  read -r -a upgrade_name_array <<<"$upgrade_names"
  for package_name in "${upgrade_name_array[@]}"; do
    installed_version="$(pacman -Q "$package_name" | awk '{print $2}')"
    case "$installed_version" in
      *-"$upgrade_rel") ;;
      *) fail "upgrade installed unexpected version: $installed_version" ;;
    esac
  done
  validate_init_assets "upgrade-init-assets.txt"
  validate_installed "upgraded-files.txt" "$upgrade_names"
fi

remove_packages "$base_names"
printf 'installed_packages=%s\n' "$base_names" >"$output_dir/install-evidence.txt"
printf 'init_system=%s\n' "$init_system" >>"$output_dir/install-evidence.txt"
printf 'container_validation=package-install-static-init-only\n' \
  >>"$output_dir/install-evidence.txt"

printf 'arch-build-test: complete (%s, init=%s)\n' "$distro_id" "$init_system"

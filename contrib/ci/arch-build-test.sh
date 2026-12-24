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

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'arch-build-test: %s\n' "$*" >&2
  exit 1
}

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
cleanup() {
  local rc=$?
  trap - EXIT
  rm -rf -- "$work_dir"
  exit "$rc"
}
trap cleanup EXIT

printf 'arch-build-test: %s (%s, init=%s) archive=%s sha256=%s\n' \
  "$distro_id" "$distro_name" "$init_system" "$archive_name" "$actual_sha"

pacman -Syu --noconfirm --needed \
  base-devel cmake ninja git perl boost boost-libs openssl zlib miniupnpc \
  ncurses namcap shadow

if pacman -Si devtools >/dev/null 2>&1; then
  pacman -S --noconfirm --needed devtools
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
  systemd) pacman -S --noconfirm --needed systemd ;;
  openrc) pacman -S --noconfirm --needed openrc ;;
  runit) pacman -S --noconfirm --needed runit ;;
  s6)
    pacman -S --noconfirm --needed s6 execline s6-rc
    ;;
  dinit) pacman -S --noconfirm --needed dinit ;;
esac
if pacman -Si esysusers >/dev/null 2>&1; then
  pacman -S --noconfirm --needed esysusers etmpfiles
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
  local base_pkgrel
  base_pkgrel="$(
    awk -F= '/^pkgrel=/ { value = $2; gsub(/[^0-9]/, "", value); print value; exit }' \
      "$source_pkgbuild"
  )"
  case "$base_pkgrel" in
    '' | *[!0-9]*) fail "invalid pkgrel in $recipe_rel/PKGBUILD" ;;
  esac
  if [ -z "$pkgrel_override" ]; then
    pkgrel_override="$base_pkgrel"
  fi
  awk -v archive="$archive_name" -v sha="$actual_sha" \
    -v pkgrel="$pkgrel_override" '
    BEGIN { in_source = 0; in_sha = 0 }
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
      print "sha256sums=(\x27" sha "\x27)"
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

build_recipe() {
  local recipe_rel=$1 parent=$2 pkgrel_override=${3:-}
  local label=${recipe_rel//\//_}
  local build_dir="$parent/$label"
  render_recipe "$recipe_rel" "$build_dir" "$pkgrel_override"
  local makepkg_args=(--noconfirm --force)
  local suffix=base
  if [ -z "$pkgrel_override" ]; then
    makepkg_args+=(--cleanbuild)
  else
    suffix=upgrade
  fi
  local build_log="$output_dir/build-$label-$suffix.log"
  if [ "$build_mode" = clean-chroot ]; then
    if ! (
      cd "$build_dir"
      SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH" \
        PACKAGER='openi2pd CI <ci@users.noreply.github.com>' \
        PKGDEST="$build_dir/pkgs" \
        makechrootpkg -c -r "$chroot_parent" -- --noconfirm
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
      PKGDEST="$build_dir/pkgs" \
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
  mkdir -p "$output_dir/packages/$suffix"
  mapfile -d '' -t built_packages < <(
    if [ "$build_mode" = clean-chroot ]; then
      find "$build_dir" "$chroot_parent" -type f -name '*.pkg.tar.zst' \
        -print0 2>/dev/null | LC_ALL=C sort -z
    else
      find "$build_dir/pkgs" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
        -print0 | LC_ALL=C sort -z
    fi
  )
  ((${#built_packages[@]} > 0)) ||
    fail "makepkg produced no package for recipe $recipe_rel"
  local package_file
  for package_file in "${built_packages[@]}"; do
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
    namcap "$package_file" 2>&1 | tee -a "$output_dir/$label-namcap.log"
  done
}

package_names_from_dir() {
  local directory=$1 package_file
  mapfile -d '' -t package_files < <(
    find "$directory" -maxdepth 1 -type f -name '*.pkg.tar.zst' \
      -print0 | LC_ALL=C sort -z
  )
  for package_file in "${package_files[@]}"; do
    pacman -Qip "$package_file" |
      awk -F': ' '$1 == "Name" { gsub(/[[:space:]]+$/, "", $2); print $2 }'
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
  local path=$1
  [ -f "$path" ] || fail "missing init script: $path"
  if head -n 1 "$path" | grep -Eq '^#!.*\b(?:sh|bash|dash|ksh)\b'; then
    sh -n "$path" || fail "invalid shell syntax in $path"
  fi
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
        local s6_dir=
        for candidate in /etc/s6/service/i2pd /etc/s6/sv/i2pd \
          /etc/s6-rc/source/i2pd; do
          if [ -d "$candidate" ]; then
            s6_dir=$candidate
            break
          fi
        done
        [ -n "$s6_dir" ] || fail "missing s6 service directory"
        [ -x "$s6_dir/run" ] || fail "missing s6 run script"
        [ -x "$s6_dir/finish" ] || fail "missing s6 finish script"
        check_sh_script "$s6_dir/run"
        check_sh_script "$s6_dir/finish"
        if [ -f "$s6_dir/timeout-kill" ]; then
          [ "$(tr -d '[:space:]' <"$s6_dir/timeout-kill")" = 660000 ] ||
            fail "s6 timeout-kill must be 660000"
        fi
        if [ -f "$s6_dir/down-signal" ]; then
          [ "$(tr -d '[:space:]' <"$s6_dir/down-signal")" = INT ] ||
            fail "s6 down-signal must be INT"
        fi
        grep -Fq -- '--foreground' "$s6_dir/run" ||
          fail "s6 run script lacks --foreground"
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
        ;;
    esac
    printf 'service_files=verified-static-only\n'
    printf 'service_start=not-tested-in-container\n'
  } >"$output_dir/$log"
}

validate_installed() {
  local log=$1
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
  [ -d /usr/share/i2pd/certificates ] ||
    fail "missing /usr/share/i2pd/certificates"
  [ -f /usr/share/doc/i2pd/docs/LICENSE ] ||
    fail "missing filtered documentation license"
  for manpage in i2pd.1 i2pd-tui.1 i2pdctl.1 openi2pd-tools.1; do
    if [ ! -e "/usr/share/man/man1/$manpage" ] &&
      [ ! -e "/usr/share/man/man1/$manpage.gz" ]; then
      fail "missing installed man page: $manpage"
    fi
  done
  getent passwd i2pd >/dev/null || fail "missing i2pd account"
  getent group i2pd >/dev/null || fail "missing i2pd group"
  for dir in /var/lib/i2pd /var/log/i2pd /run/i2pd; do
    [ -d "$dir" ] || fail "missing runtime/state directory: $dir"
    [ "$(stat -c '%U:%G %a' "$dir")" = "i2pd:i2pd 700" ] ||
      fail "$dir has unexpected ownership or mode"
  done
  {
    printf '== installed packages ==\n'
    pacman -Q | LC_ALL=C sort
    printf '== package files ==\n'
    local package_names=()
    read -r -a package_names <<<"$1"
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
}

check_admin_state() {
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
  [ "$(stat -c '%a' /var/log/i2pd)" = "750" ] ||
    fail "pacman operation reset the administrator log directory mode"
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
validate_installed "$base_names"
mark_admin_state

install_package_set "$output_dir/packages/base"
check_admin_state
validate_installed "$base_names"

if [ "$validate_upgrade" = 1 ]; then
  base_rel=1
  first_recipe=${recipe_dirs%% *}
  first_pkgbuild="$repo_root/$first_recipe/PKGBUILD"
  base_rel="$(
    awk -F= '/^pkgrel=/ { value = $2; gsub(/[^0-9]/, "", value); print value; exit }' \
      "$first_pkgbuild"
  )"
  [ -n "$base_rel" ] || fail "cannot determine recipe pkgrel for upgrade"
  upgrade_rel=$((base_rel + 1))
  build_set "$work_dir/upgrade" "$upgrade_rel"
  upgrade_names="$(
    package_names_from_dir "$output_dir/packages/upgrade" | tr '\n' ' '
  )"
  [ -n "$upgrade_names" ] || fail "cannot determine upgrade package names"
  inspect_packages "$output_dir/packages/upgrade" upgrade
  install_package_set "$output_dir/packages/upgrade"
  check_admin_state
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
  validate_installed "$upgrade_names"
fi

remove_packages "$base_names"
printf 'installed_packages=%s\n' "$base_names" >"$output_dir/install-evidence.txt"
printf 'init_system=%s\n' "$init_system" >>"$output_dir/install-evidence.txt"
printf 'container_validation=package-install-static-init-only\n' \
  >>"$output_dir/install-evidence.txt"

printf 'arch-build-test: complete (%s, init=%s)\n' "$distro_id" "$init_system"

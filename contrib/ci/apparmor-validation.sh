#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: container AppArmor profile parse and static contract checks.
#
# Parses the packaged and container profiles with apparmor_parser in
# memory-only mode (-Q -T) and checks their static confinement invariants.
# It never loads a profile into the kernel and never claims enforcement.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'apparmor-validation: %s\n' "$*" >&2
  exit 1
}

output_dir="${1:-apparmor-out}"
project_root="${2:-$PWD}"
case "$output_dir" in
  /*) ;;
  *) output_dir="$PWD/$output_dir" ;;
esac
mkdir -p "$output_dir"
output_dir="$(cd "$output_dir" && pwd)"

if ! command -v apparmor_parser >/dev/null 2>&1; then
  if [ "$(id -u)" -ne 0 ]; then
    fail "apparmor_parser is unavailable and installing it requires root"
  fi
  apt-get -o Acquire::Retries=3 update -qq
  DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    apparmor apparmor-utils
fi

profiles=(
  "usr.bin.i2pd:$project_root/contrib/apparmor/usr.bin.i2pd"
  "usr.bin.i2pd-tui:$project_root/contrib/apparmor/usr.bin.i2pd-tui"
  "docker-i2pd:$project_root/contrib/apparmor/docker-i2pd"
)

for entry in "${profiles[@]}"; do
  name=${entry%%:*}
  profile=${entry#*:}
  [ -f "$profile" ] || fail "missing AppArmor profile: $profile"
  apparmor_parser -Q -T "$profile" \
    >"$output_dir/apparmor-parse-$name.log" 2>&1 ||
    fail "apparmor_parser rejected $profile"
done

packaged="$project_root/contrib/apparmor/usr.bin.i2pd"
tui="$project_root/contrib/apparmor/usr.bin.i2pd-tui"
container="$project_root/contrib/apparmor/docker-i2pd"
for needle in \
  'profile i2pd /{usr/,}bin/i2pd flags=(attach_disconnected)' \
  'mixr' \
  '/etc/i2pd/** r,' \
  '/var/lib/i2pd/** rwk,' \
  '/var/lib/i2pd/i2pd-tui.sock rwk,' \
  '/var/log/i2pd/** rw,' \
  '@include if exists <local/usr.bin.i2pd>'; do
  grep -Fq -- "$needle" "$packaged" ||
    fail "packaged profile lacks contract: $needle"
done
for needle in \
  'profile i2pd-tui /{usr/,}bin/i2pd-tui flags=(attach_disconnected)' \
  '/etc/i2pd/** r,' \
  '/var/lib/i2pd/i2pd-tui.sock rw,' \
  '/dev/tty rw,' \
  '@include if exists <local/usr.bin.i2pd-tui>'; do
  grep -Fq -- "$needle" "$tui" ||
    fail "TUI profile lacks contract: $needle"
done
if grep -v '^[[:space:]]*#' "$tui" |
  grep -Eq '(^|[[:space:]])(network|inet6?)([[:space:],]|$)'; then
  fail "TUI profile must not grant network access"
fi
for needle in \
  'profile docker-i2pd flags=(attach_disconnected,mediate_deleted)' \
  'deny /home/i2pd/data/i2pd.conf w,' \
  '/home/i2pd/data/** rw,'; do
  grep -Fq -- "$needle" "$container" ||
    fail "container profile lacks contract: $needle"
done
for profile in "$packaged" "$tui" "$container"; do
  if grep -Eq '(^|[[:space:]])(permissive|unconfined_domain|dontaudit)([[:space:];{]|$)' \
    "$profile"; then
    fail "profile contains a permissive, unconfined or dontaudit rule: $profile"
  fi
done

os_release=unknown
if [ -r /etc/os-release ]; then
  os_release="$(
    awk -F= '$1 == "PRETTY_NAME" { gsub(/"/, "", $2); print $2; exit }' \
      /etc/os-release
  )"
  os_release=${os_release:-unknown}
fi
kernel_apparmor=unavailable
if [ -r /sys/module/apparmor/parameters/enabled ]; then
  kernel_apparmor="$(cat /sys/module/apparmor/parameters/enabled)"
fi
parser_version="$(apparmor_parser --version 2>&1 | head -n 1 || true)"
{
  printf 'os_release=%s\n' "$os_release"
  printf 'parser_version=%s\n' "$parser_version"
  printf 'kernel_apparmor=%s\n' "$kernel_apparmor"
  printf 'enforcement=not-tested-in-container\n'
  printf 'load_mode=memory-only-skip-kernel-load\n'
  for entry in "${profiles[@]}"; do
    name=${entry%%:*}
    profile=${entry#*:}
    printf 'profile.%s=parsed\n' "$name"
    printf 'profile.%s.sha256=%s\n' "$name" \
      "$(sha256sum "$profile" | awk '{print $1}')"
  done
} >"$output_dir/apparmor-report.txt"

printf 'apparmor-validation: profiles parsed without kernel enforcement\n'

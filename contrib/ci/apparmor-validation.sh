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
strip_profile_comments() {
  sed -e 's/#.*$//' "$1"
}
for needle in \
  'profile i2pd /{usr/,}bin/i2pd flags=(attach_disconnected)' \
  '/ r,' \
  '/var/ r,' \
  '/var/lib/ r,' \
  '/var/log/ r,' \
  '/etc/i2pd/** r,' \
  '/var/lib/i2pd/ rwk,' \
  '/var/lib/i2pd/** rwk,' \
  '/var/lib/i2pd/i2pd-tui.sock rwk,' \
  '/var/log/i2pd/** rw,' \
  '#include <abstractions/ssl_certs>' \
  '#include if exists <local/usr.bin.i2pd>'; do
  grep -Fq -- "$needle" "$packaged" ||
    fail "packaged profile lacks contract: $needle"
done
if ! strip_profile_comments "$packaged" | awk '
  {
    line = $0
    sub(/^[[:space:]]+/, "", line)
    sub(/[[:space:]]+$/, "", line)
    if (line == "/{usr/,}bin/i2pd mixr,") found = 1
  }
  END { exit !found }
'; then
  fail "packaged profile lacks anchored /{usr/,}bin/i2pd mixr rule"
fi
for needle in \
  'profile i2pd-tui /{usr/,}bin/i2pd-tui flags=(attach_disconnected)' \
  '/etc/i2pd/ r,' \
  '/etc/i2pd/** r,' \
  '/var/lib/i2pd/i2pd-tui.sock rw,' \
  'owner @{HOME}/.i2pd/i2pd.conf r,' \
  'owner @{HOME}/.i2pd/i2pd-tui.sock rw,' \
  '/dev/tty rw,' \
  '#include if exists <local/usr.bin.i2pd-tui>'; do
  grep -Fq -- "$needle" "$tui" ||
    fail "TUI profile lacks contract: $needle"
done
if strip_profile_comments "$tui" |
  grep -Eq '(^|[[:space:]])(network|inet6?)([[:space:],]|$)'; then
  fail "TUI profile must not grant network access"
fi
for needle in \
  'profile docker-i2pd flags=(attach_disconnected,mediate_deleted)' \
  '/ r,' \
  '/home/ r,' \
  '/home/i2pd/ r,' \
  '/home/i2pd/data/ rw,' \
  '#include <abstractions/ssl_certs>' \
  'deny /home/i2pd/data/i2pd.conf w,' \
  '/home/i2pd/data/** rw,'; do
  grep -Fq -- "$needle" "$container" ||
    fail "container profile lacks contract: $needle"
done
for profile in "$packaged" "$tui" "$container"; do
  if strip_profile_comments "$profile" |
    grep -Eq '(^|[[:space:]])(permissive|unconfined_domain|complain|unconfined|dontaudit)([[:space:];{]|$)'; then
    fail "profile contains a permissive, complain, unconfined or dontaudit rule: $profile"
  fi
done
if strip_profile_comments "$tui" |
  grep -Eq '(^|[[:space:]])(/var/lib/i2pd/\*\*|abstractions/nameservice)'; then
  fail "TUI profile must not grant router state or nameservice access"
fi
if strip_profile_comments "$packaged" | awk '
  {
    line = $0
    sub(/^[[:space:]]+/, "", line)
    sub(/[[:space:]]+$/, "", line)
    if (line == "/{usr/,}bin/i2pd mr,") bad = 1
  }
  END { exit !bad }
'; then
  fail "packaged profile must use mixr, not mr, for the worker re-exec"
fi
for profile in "$packaged" "$tui" "$container"; do
  stripped="$(strip_profile_comments "$profile")"
  opens=$(printf '%s\n' "$stripped" | tr -cd '{' | wc -c)
  closes=$(printf '%s\n' "$stripped" | tr -cd '}' | wc -c)
  [ "$opens" -eq "$closes" ] ||
    fail "profile has unbalanced braces: $profile"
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

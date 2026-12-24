#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: traditional Fedora Cloud VM validation.
#
# Boots a real Fedora Cloud qcow2 image with QEMU (KVM when available,
# otherwise TCG), installs the locally built base RPMs, verifies SELinux
# enforcing mode, policy labels, the systemd unit, sysusers/tmpfiles
# directories and service start without AVCs, preserves config/state
# markers across a release-2 local upgrade, stops and removes the
# packages while preserving /var/lib/i2pd state, and stores guest
# evidence. It never publishes packages and never logs the temporary SSH
# private key.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'fedora-vm-test: %s\n' "$*" >&2
  exit 1
}

write_host_diagnostics() {
  {
    printf 'host=%s\n' "$(uname -a 2>/dev/null || true)"
    printf 'uid=%s user=%s\n' "$(id -u 2>/dev/null || true)" \
      "$(id -un 2>/dev/null || true)"
    printf 'fedora_release=%s\n' "${fedora_release:-unknown}"
    if [ -e /dev/kvm ]; then
      printf 'kvm_device=present\n'
      ls -l /dev/kvm 2>&1 || true
    else
      printf 'kvm_device=missing\n'
    fi
    printf 'kvm_readable=%s\n' "$([ -r /dev/kvm ] && echo yes || echo no)"
    printf 'kvm_writable=%s\n' "$([ -w /dev/kvm ] && echo yes || echo no)"
    printf 'cpu_virt=%s\n' \
      "$(grep -E -m1 '(^flags|^Features).*(vmx|svm)' /proc/cpuinfo 2>/dev/null || echo unavailable)"
    printf 'memory=%s\n' "$(free -m 2>/dev/null | sed -n '2p' || echo unavailable)"
    printf 'disk=%s\n' "$(df -h / "${RUNNER_TEMP:-/tmp}" 2>/dev/null || echo unavailable)"
    for tool in qemu-system-x86_64 cloud-localds genisoimage mkisofs \
      ssh curl; do
      if command -v "$tool" >/dev/null 2>&1; then
        printf '%s=%s\n' "$tool" "$(command -v "$tool")"
      else
        printf '%s=missing\n' "$tool"
      fi
    done
    qemu-system-x86_64 --version 2>&1 | head -n 1 || true
  } >"${evidence_dir:-/tmp}/host-diagnostics.txt" 2>&1 || true
}

rpm_dir="${RPM_DIR:-}"
[ -n "$rpm_dir" ] || fail "RPM_DIR is required"
[ -d "$rpm_dir/RPMS" ] || fail "missing RPM directory: $rpm_dir/RPMS"
[ -d "$rpm_dir/upgrade-rpms" ] ||
  fail "missing upgrade RPM directory: $rpm_dir/upgrade-rpms"
rpm_dir="$(cd "$rpm_dir" && pwd)"

fedora_release="${FEDORA_RELEASE:-45}"
evidence_dir="${EVIDENCE_DIR:-$PWD/vm-evidence/fedora-$fedora_release}"
mkdir -p "$evidence_dir"
evidence_dir="$(cd "$evidence_dir" && pwd)"
write_host_diagnostics

for command_name in curl ssh scp ssh-keygen qemu-system-x86_64 \
  cloud-localds sha256sum timeout awk find sort gzip; do
  command -v "$command_name" >/dev/null 2>&1 ||
    fail "missing required host command: $command_name (see $evidence_dir/host-diagnostics.txt)"
done
if ! command -v genisoimage >/dev/null 2>&1 &&
  ! command -v mkisofs >/dev/null 2>&1; then
  fail "missing cloud-localds ISO tool genisoimage or mkisofs"
fi

mapfile -d '' -t base_rpms < <(
  find "$rpm_dir/RPMS" -maxdepth 2 -type f -name '*.rpm' \
    ! -name '*-debuginfo-*.rpm' ! -name '*-debugsource-*.rpm' \
    -print0 | sort -z
)
mapfile -d '' -t upgrade_rpms < <(
  find "$rpm_dir/upgrade-rpms" -maxdepth 2 -type f -name '*.rpm' \
    ! -name '*-debuginfo-*.rpm' ! -name '*-debugsource-*.rpm' \
    -print0 | sort -z
)
((${#base_rpms[@]} > 0)) || fail "no base RPMs found under $rpm_dir/RPMS"
((${#upgrade_rpms[@]} > 0)) ||
  fail "no upgrade RPMs found under $rpm_dir/upgrade-rpms"

work_dir="$(mktemp -d "${RUNNER_TEMP:-/tmp}/openi2pd-fedora-vm.XXXXXX")"
qemu_pid=""
cleanup() {
  local rc=$?
  trap - EXIT
  if [ -n "$qemu_pid" ] && kill -0 "$qemu_pid" 2>/dev/null; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  rm -rf -- "$work_dir"
  exit "$rc"
}
trap cleanup EXIT

base_url="${FEDORA_CLOUD_BASE_URL:-https://dl.fedoraproject.org/pub/fedora/linux/releases/${fedora_release}/Cloud/x86_64/images}"
base_url="${base_url%/}"
listing="$work_dir/listing.html"
timeout --kill-after=10s 180s curl --fail --location --silent \
  --show-error --retry 3 --connect-timeout 20 --max-time 150 \
  -o "$listing" "$base_url/"

mapfile -t listing_names < <(
  grep -oE 'href="[^"]+"' "$listing" |
    sed -e 's/^href="//' -e 's/"$//' |
    grep -Ev '^(/|\.\.?/|\?)' |
    grep -E '^[A-Za-z0-9._+-]+$' |
    sort -u
)
[ "${#listing_names[@]}" -gt 0 ] ||
  fail "no downloadable files found in $base_url"

image_name=""
for pattern in \
  "^Fedora-Cloud-Base-Generic-${fedora_release}-.*x86_64\\.qcow2$" \
  "^Fedora-Cloud-Base-${fedora_release}-.*x86_64\\.qcow2$" \
  "^Fedora-Cloud-${fedora_release}-.*x86_64\\.qcow2$" \
  "^Fedora-Cloud-.*-${fedora_release}-.*x86_64\\.qcow2$"; do
  candidate="$(
    printf '%s\n' "${listing_names[@]}" |
      grep -E "$pattern" | sort -V | tail -n 1 || true
  )"
  if [ -n "$candidate" ]; then
    image_name="$candidate"
    break
  fi
done
[ -n "$image_name" ] || fail "no Fedora Cloud qcow2 image found in $base_url"

extract_expected_sha() {
  local checksum_file=$1
  local target=$2
  local sha_only=$3
  awk -v target="$target" -v sha_only="$sha_only" '
    function trim(value) {
      gsub(/^[[:space:]]+|[[:space:]]+$/, "", value)
      return value
    }
    /^SHA256[[:space:]]*\(/ {
      rest = $0
      sub(/^SHA256[[:space:]]*\(/, "", rest)
      close_index = index(rest, ")")
      if (close_index > 0) {
        fname = substr(rest, 1, close_index - 1)
        hash = substr(rest, close_index + 1)
        sub(/^[[:space:]]*=[[:space:]]*/, "", hash)
        if (fname == target) {
          print tolower(trim(hash))
          found = 1
          exit
        }
      }
    }
    NF >= 2 {
      fname = $2
      sub(/^\*/, "", fname)
      if (fname == target && $1 ~ /^[0-9a-fA-F]{64}$/) {
        print tolower($1)
        found = 1
        exit
      }
    }
    sha_only == "1" && NF == 1 && $1 ~ /^[0-9a-fA-F]{64}$/ {
      only = tolower($1)
    }
    END {
      if (!found && only != "") print only
    }
  ' "$checksum_file"
}

checksum_names=("${image_name}.sha256" CHECKSUM SHA256SUM SHA256SUMS)
for name in "${listing_names[@]}"; do
  case "$name" in
    *.sign | *.asc | *.manifest | *.qcow2) continue ;;
  esac
  case "$name" in
    *CHECKSUM* | *SHA256* | *.sha256) checksum_names+=("$name") ;;
  esac
done

expected_sha=""
checksum_url=""
checksum_name=""
declare -A seen_checksum=()
for candidate in "${checksum_names[@]}"; do
  case "$candidate" in
    *[!A-Za-z0-9._+-]*) continue ;;
  esac
  if [ -n "${seen_checksum[$candidate]:-}" ]; then
    continue
  fi
  seen_checksum["$candidate"]=1
  checksum_file="$work_dir/$candidate"
  if [ ! -f "$checksum_file" ]; then
    if ! timeout --kill-after=10s 120s curl --fail --location --silent \
      --show-error --retry 2 --connect-timeout 15 --max-time 90 \
      -o "$checksum_file" "$base_url/$candidate"; then
      continue
    fi
  fi
  sha_only=0
  case "$candidate" in
    *.sha256) sha_only=1 ;;
  esac
  candidate_sha="$(
    extract_expected_sha "$checksum_file" "$image_name" "$sha_only" ||
      true
  )"
  if grep -Eq '^[0-9a-f]{64}$' <<<"$candidate_sha"; then
    expected_sha="$candidate_sha"
    checksum_url="$base_url/$candidate"
    checksum_name="$candidate"
    break
  fi
done
[ -n "$expected_sha" ] ||
  fail "cannot find a SHA-256 entry for $image_name in checksum files at $base_url"

image_url="$base_url/$image_name"
image_path="$work_dir/$image_name"
timeout --kill-after=30s 1800s curl --fail --location --silent \
  --show-error --retry 3 --connect-timeout 30 --max-time 1700 \
  -o "$image_path" "$image_url"
actual_sha="$(sha256sum "$image_path" | awk '{print $1}')"
[ "$actual_sha" = "$expected_sha" ] ||
  fail "cloud image SHA-256 mismatch: expected $expected_sha got $actual_sha"
{
  printf 'base_url=%s\n' "$base_url"
  printf 'image_name=%s\n' "$image_name"
  printf 'image_sha256=%s\n' "$actual_sha"
  printf 'checksum_name=%s\n' "$checksum_name"
  printf 'checksum_url=%s\n' "$checksum_url"
  printf 'fedora_release=%s\n' "$fedora_release"
} >"$evidence_dir/image-source.txt"

ssh-keygen -q -t ed25519 -N '' -C 'openi2pd-ci' \
  -f "$work_dir/id_ed25519"
pubkey="$(cat "$work_dir/id_ed25519.pub")"
{
  printf '#cloud-config\n'
  printf 'users:\n'
  printf '  - name: ci\n'
  printf '    groups: wheel\n'
  printf '    sudo: ALL=(ALL) NOPASSWD:ALL\n'
  printf '    shell: /bin/bash\n'
  printf '    lock_passwd: true\n'
  printf '    ssh_authorized_keys:\n'
  printf '      - %s\n' "$pubkey"
  printf 'ssh_pwauth: false\n'
  printf 'disable_root: true\n'
} >"$work_dir/user-data"
printf 'instance-id: openi2pd-fedora-%s\nlocal-hostname: openi2pd-ci\n' \
  "$fedora_release" >"$work_dir/meta-data"
timeout --kill-after=5s 60s cloud-localds "$work_dir/seed.img" \
  "$work_dir/user-data" "$work_dir/meta-data"

cat >"$work_dir/guest-validate.sh" <<'GUEST_VALIDATE'
#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
fedora_release="${FEDORA_RELEASE:-unknown}"
evidence="/tmp/openi2pd-evidence"
base_dir="/tmp/openi2pd-ci/base"
upgrade_dir="/tmp/openi2pd-ci/upgrade"
mkdir -p "$evidence"

fail() {
  printf 'GUEST FAIL: %s\n' "$*" | tee -a "$evidence/failures.txt" >&2
  exit 1
}

capture() {
  local output=$1
  shift
  "$@" >"$evidence/$output" 2>&1 || true
}

finalize() {
  local rc=$?
  trap - EXIT
  rpm -qa >"$evidence/rpm-qa.txt" 2>&1 || true
  systemctl show i2pd.service >"$evidence/systemctl-show-final.txt" 2>&1 || true
  journalctl -b --no-pager >"$evidence/journal.txt" 2>&1 || true
  journalctl -u i2pd.service --no-pager >"$evidence/i2pd-journal.txt" 2>&1 || true
  ausearch -m AVC -ts recent >"$evidence/avc-final.txt" 2>&1 || true
  cp /var/log/audit/audit.log "$evidence/audit.log" 2>/dev/null || true
  exit "$rc"
}
trap finalize EXIT

capture os-release.txt cat /etc/os-release
printf 'guest started for Fedora %s\n' "$fedora_release"
if ! command -v ausearch >/dev/null 2>&1 \
  || ! command -v getenforce >/dev/null 2>&1 \
  || ! command -v semodule >/dev/null 2>&1; then
  dnf -y install --setopt=install_weak_deps=False \
    audit policycoreutils libselinux-utils \
    >"$evidence/install-selinux-tools.log" 2>&1 ||
    fail "cannot install audit/SELinux tools"
fi
if ! systemctl is-active --quiet auditd; then
  systemctl start auditd >"$evidence/auditd-start.log" 2>&1 || true
fi
systemctl is-active --quiet auditd ||
  fail "auditd is not active; cannot verify AVC absence"

mode="$(getenforce)"
printf '%s\n' "$mode" >"$evidence/selinux-mode.txt"
[ "$mode" = "Enforcing" ] ||
  fail "SELinux is not enforcing: $mode"
shopt -s nullglob
base_rpms=("$base_dir"/*.rpm)
upgrade_rpms=("$upgrade_dir"/*.rpm)
((${#base_rpms[@]} > 0)) || fail "no base RPM files were copied"
((${#upgrade_rpms[@]} > 0)) || fail "no upgrade RPM files were copied"

if ! dnf -y install --nogpgcheck "${base_rpms[@]}" \
  >"$evidence/dnf-install.log" 2>&1; then
  cat "$evidence/dnf-install.log" >&2
  fail "dnf install failed"
fi
if ! rpm -q i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc \
  >"$evidence/installed-packages.txt"; then
  cat "$evidence/installed-packages.txt" >&2
  fail "expected subpackages are not installed"
fi

capture selinux-modules.txt semodule -l
semodule -lfull >>"$evidence/selinux-modules.txt" 2>&1 || true
if ! grep -Eq '(^|[[:space:]])(i2pd|openi2pd)([[:space:]]|$)' \
  "$evidence/selinux-modules.txt"; then
  fail "i2pd SELinux policy module is not loaded"
fi

ls -Zd /usr/bin/i2pd /usr/bin/i2pd-tui \
  /usr/lib/systemd/system/i2pd.service /etc/i2pd /usr/share/i2pd \
  /var/lib/i2pd /var/log/i2pd >"$evidence/selinux-labels.txt" 2>&1 || true
for labeled in /usr/bin/i2pd /usr/bin/i2pd-tui; do
  context="$(ls -Z "$labeled" 2>/dev/null || true)"
  printf '%s\n' "$context" >>"$evidence/selinux-labels.txt"
  if ! grep -Eq ':[A-Za-z0-9_]*i2pd[A-Za-z0-9_]*_t:' <<<"$context"; then
    fail "unexpected SELinux context for $labeled: $context"
  fi
done
check_label() {
  local path=$1
  local expected=$2
  local context
  context="$(ls -Zd "$path" 2>/dev/null || true)"
  printf '%s: %s\n' "$path" "$context" >>"$evidence/selinux-labels.txt"
  if ! grep -Fq ":$expected:" <<<"$context"; then
    fail "unexpected SELinux context for $path: $context (expected $expected)"
  fi
}
check_label /etc/i2pd openi2pd_conf_t
check_label /usr/share/i2pd openi2pd_cert_t
check_label /var/lib/i2pd openi2pd_var_lib_t
check_label /var/log/i2pd openi2pd_log_file_t

command -v semanage >/dev/null 2>&1 ||
  fail "semanage is missing after installing i2pd-selinux"
semanage port -l >"$evidence/selinux-ports.txt" 2>&1 ||
  fail "semanage port -l failed"
port_has_label() {
  local proto=$1
  local port=$2
  local type=$3
  awk -v type="$type" -v proto="$proto" -v port="$port" '
    $1 == type && $2 == proto {
      for (i = 3; i <= NF; i++) {
        token = $i
        gsub(/,/, "", token)
        if (index(token, "-") > 0) {
          split(token, bounds, "-")
          if (port + 0 >= bounds[1] + 0 &&
              port + 0 <= bounds[2] + 0) found = 1
        } else if (token + 0 == port + 0) {
          found = 1
        }
      }
    }
    END { exit !found }
  ' "$evidence/selinux-ports.txt"
}
check_port_label() {
  local proto=$1
  local port=$2
  local type=$3
  local alternative=${4:-}
  if port_has_label "$proto" "$port" "$type"; then
    return 0
  fi
  if [ -n "$alternative" ] &&
    port_has_label "$proto" "$port" "$alternative"; then
    printf 'note: %s/%s remains on base label %s\n' \
      "$proto" "$port" "$alternative"
    return 0
  fi
  fail "missing SELinux port label $type for $proto/$port"
}
check_port_label tcp 4444 openi2pd_http_port_t kerberos_port_t
check_port_label tcp 4447 openi2pd_socks_port_t jboss_management_port_t
check_port_label tcp 7656 openi2pd_sam_port_t
check_port_label udp 7655 openi2pd_sam_udp_port_t
check_port_label tcp 2827 openi2pd_bob_port_t
check_port_label tcp 7654 openi2pd_i2cp_port_t
check_port_label tcp 7650 openi2pd_i2pcontrol_port_t

getent passwd i2pd >"$evidence/passwd-i2pd.txt" ||
  fail "i2pd user is missing"
getent group i2pd >"$evidence/group-i2pd.txt" ||
  fail "i2pd group is missing"
home_field="$(awk -F: '{print $6}' "$evidence/passwd-i2pd.txt")"
[ "$home_field" = "/var/lib/i2pd" ] ||
  fail "unexpected i2pd home directory: $home_field"
for dir in /var/lib/i2pd /var/log/i2pd; do
  [ -d "$dir" ] || fail "missing managed directory: $dir"
  printf '%s mode=%s owner=%s group=%s\n' "$dir" \
    "$(stat -c '%a' "$dir")" "$(stat -c '%U' "$dir")" \
    "$(stat -c '%G' "$dir")" >>"$evidence/package-directories.txt"
  [ "$(stat -c '%a' "$dir")" = "700" ] ||
    fail "$dir mode is not 0700"
  [ "$(stat -c '%U' "$dir")" = "i2pd" ] ||
    fail "$dir owner is not i2pd"
  [ "$(stat -c '%G' "$dir")" = "i2pd" ] ||
    fail "$dir group is not i2pd"
done

systemd-analyze verify /usr/lib/systemd/system/i2pd.service \
  >"$evidence/systemd-analyze-verify.log" 2>&1 || {
  cat "$evidence/systemd-analyze-verify.log" >&2
  fail "systemd-analyze verify failed"
}
enabled_state="$(systemctl is-enabled i2pd.service 2>/dev/null || true)"
printf '%s\n' "$enabled_state" >"$evidence/i2pd-enabled-before.txt"
[ "$enabled_state" = "disabled" ] ||
  fail "i2pd.service must be disabled by default, state=$enabled_state"

if ! systemctl start i2pd.service >"$evidence/start.log" 2>&1; then
  cat "$evidence/start.log" >&2
  fail "systemctl start i2pd.service failed"
fi
sleep 5
systemctl is-active --quiet i2pd.service ||
  fail "i2pd.service is not active after start"
systemctl show i2pd.service -p ActiveState -p SubState -p MainPID \
  -p FragmentPath -p User -p Group -p ExecMainStatus \
  >"$evidence/systemctl-show-active.txt"
[ -d /run/i2pd ] || fail "/run/i2pd was not created by RuntimeDirectory"
printf '/run/i2pd mode=%s owner=%s group=%s\n' \
  "$(stat -c '%a' /run/i2pd)" "$(stat -c '%U' /run/i2pd)" \
  "$(stat -c '%G' /run/i2pd)" >>"$evidence/package-directories.txt"
[ "$(stat -c '%a' /run/i2pd)" = "700" ] ||
  fail "/run/i2pd mode is not 0700"
[ "$(stat -c '%U' /run/i2pd)" = "i2pd" ] ||
  fail "/run/i2pd owner is not i2pd"
[ "$(stat -c '%G' /run/i2pd)" = "i2pd" ] ||
  fail "/run/i2pd group is not i2pd"
check_label /run/i2pd openi2pd_var_run_t
check_label /var/lib/i2pd/i2pd.lock openi2pd_lock_t
check_label /var/lib/i2pd/i2pd-tui.sock openi2pd_tui_sock_t
[ "$(stat -c '%a' /var/lib/i2pd/i2pd-tui.sock)" = "600" ] ||
  fail "TUI socket mode is not 0600"

ausearch -m AVC -ts recent >"$evidence/avc-after-start.txt" 2>&1 || true
if grep -Eiq 'i2pd|openi2pd' "$evidence/avc-after-start.txt"; then
  cat "$evidence/avc-after-start.txt" >&2
  fail "SELinux AVC found after starting i2pd"
fi

conf="/etc/i2pd/i2pd.conf"
marker="/var/lib/i2pd/ci-state-marker"
printf '\n# openi2pd-ci-upgrade-marker\n' >>"$conf"
grep -Fq '# openi2pd-ci-upgrade-marker' "$conf" ||
  fail "cannot add config upgrade marker"
install -o i2pd -g i2pd -m 0600 /dev/null "$marker"
printf 'state-marker\n' >"$marker"
[ "$(stat -c '%a' "$marker")" = "600" ] ||
  fail "state marker mode is not 0600"

rpm -q i2pd >"$evidence/rpm-before-upgrade.txt"
if ! dnf -y upgrade --nogpgcheck "${upgrade_rpms[@]}" \
  >"$evidence/dnf-upgrade.log" 2>&1; then
  cat "$evidence/dnf-upgrade.log" >&2
  fail "dnf upgrade failed"
fi
rpm -q i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc \
  >"$evidence/rpm-after-upgrade.txt"
release_after="$(rpm -q --qf '%{RELEASE}' i2pd)"
case "$release_after" in
  2*) ;;
  *) fail "release-2 upgrade is not installed: $release_after" ;;
esac
grep -Fq '# openi2pd-ci-upgrade-marker' "$conf" ||
  fail "upgrade did not preserve /etc/i2pd/i2pd.conf marker"
[ -f "$marker" ] ||
  fail "upgrade did not preserve /var/lib/i2pd state marker"

if ! timeout --kill-after=10s 720s systemctl restart i2pd.service \
  >"$evidence/restart.log" 2>&1; then
  cat "$evidence/restart.log" >&2
  fail "systemctl restart i2pd.service failed"
fi
sleep 5
systemctl is-active --quiet i2pd.service ||
  fail "i2pd.service is not active after upgrade restart"
ausearch -m AVC -ts recent >"$evidence/avc-after-upgrade.txt" 2>&1 || true
if grep -Eiq 'i2pd|openi2pd' "$evidence/avc-after-upgrade.txt"; then
  cat "$evidence/avc-after-upgrade.txt" >&2
  fail "SELinux AVC found after upgrade restart"
fi

if ! timeout --kill-after=10s 720s systemctl stop i2pd.service \
  >"$evidence/stop.log" 2>&1; then
  cat "$evidence/stop.log" >&2
  fail "systemctl stop i2pd.service failed"
fi
if systemctl is-active --quiet i2pd.service; then
  fail "i2pd.service remained active after stop"
fi

if ! dnf -y remove i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc \
  >"$evidence/dnf-remove.log" 2>&1; then
  cat "$evidence/dnf-remove.log" >&2
  fail "dnf remove failed"
fi
[ -d /var/lib/i2pd ] ||
  fail "remove deleted /var/lib/i2pd"
[ -f "$marker" ] ||
  fail "remove deleted /var/lib/i2pd state marker"
if command -v semanage >/dev/null 2>&1 &&
  semanage port -l 2>/dev/null | grep -q 'openi2pd_'; then
  fail "SELinux port labels remain after package removal"
fi
printf 'guest validation passed\n'
GUEST_VALIDATE
chmod 0755 "$work_dir/guest-validate.sh"

ssh_opts=(
  -i "$work_dir/id_ed25519"
  -p 0
  -o BatchMode=yes
  -o StrictHostKeyChecking=no
  -o UserKnownHostsFile=/dev/null
  -o IdentitiesOnly=yes
  -o ConnectTimeout=10
  -o LogLevel=ERROR
)
scp_opts=(
  -i "$work_dir/id_ed25519"
  -P 0
  -o BatchMode=yes
  -o StrictHostKeyChecking=no
  -o UserKnownHostsFile=/dev/null
  -o IdentitiesOnly=yes
  -o ConnectTimeout=10
  -o LogLevel=ERROR
)
ssh_port=$((20000 + RANDOM % 25000))
ssh_opts[3]=$ssh_port
scp_opts[3]=$ssh_port

accel="tcg"
cpu="max"
if [ -e /dev/kvm ] && [ -r /dev/kvm ] && [ -w /dev/kvm ]; then
  accel="kvm"
  cpu="host"
else
  printf 'fedora-vm-test: /dev/kvm unavailable; using TCG (slow)\n' >&2
fi
printf 'acceleration=%s\ncpu=%s\nssh_port=%s\n' \
  "$accel" "$cpu" "$ssh_port" >"$evidence_dir/qemu-config.txt"
qemu-system-x86_64 \
  -name "openi2pd-fedora-$fedora_release" \
  -machine "q35,accel=$accel" \
  -cpu "$cpu" \
  -smp 2 \
  -m "${VM_MEMORY_MB:-4096}" \
  -drive "file=$image_path,if=virtio,format=qcow2" \
  -drive "file=$work_dir/seed.img,if=virtio,format=raw" \
  -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:${ssh_port}-:22" \
  -device virtio-net-pci,netdev=net0 \
  -display none \
  -serial "file:$evidence_dir/serial.log" \
  -monitor none \
  -no-reboot \
  >"$evidence_dir/qemu-stderr.log" 2>&1 &
qemu_pid=$!

if [ -n "${VM_BOOT_TIMEOUT_SECONDS:-}" ]; then
  boot_timeout="$VM_BOOT_TIMEOUT_SECONDS"
elif [ "$accel" = tcg ]; then
  boot_timeout=2400
else
  boot_timeout=1200
fi
boot_deadline=$((SECONDS + boot_timeout))
booted=0
while [ "$SECONDS" -lt "$boot_deadline" ]; do
  if ! kill -0 "$qemu_pid" 2>/dev/null; then
    tail -n 80 "$evidence_dir/serial.log" >&2 2>/dev/null || true
    fail "QEMU exited before SSH became ready"
  fi
  if timeout --kill-after=5s 20s ssh "${ssh_opts[@]}" \
    ci@127.0.0.1 true >/dev/null 2>&1; then
    booted=1
    break
  fi
  sleep 5
done
if [ "$booted" -ne 1 ]; then
  tail -n 80 "$evidence_dir/serial.log" >&2 2>/dev/null || true
  fail "SSH did not become ready within ${boot_timeout}s"
fi

remote_dir="/tmp/openi2pd-ci"
timeout --kill-after=10s 120s ssh "${ssh_opts[@]}" ci@127.0.0.1 \
  "mkdir -p '$remote_dir/base' '$remote_dir/upgrade'"
timeout --kill-after=10s 300s scp "${scp_opts[@]}" "${base_rpms[@]}" \
  ci@127.0.0.1:"$remote_dir/base/"
timeout --kill-after=10s 300s scp "${scp_opts[@]}" "${upgrade_rpms[@]}" \
  ci@127.0.0.1:"$remote_dir/upgrade/"
timeout --kill-after=10s 120s scp "${scp_opts[@]}" \
  "$work_dir/guest-validate.sh" ci@127.0.0.1:"$remote_dir/guest-validate.sh"

guest_status=0
set +e
timeout --kill-after=15s 1800s ssh "${ssh_opts[@]}" ci@127.0.0.1 \
  "sudo env FEDORA_RELEASE='$fedora_release' bash $remote_dir/guest-validate.sh" \
  2>&1 | tee "$evidence_dir/guest-validation.log"
guest_status=${PIPESTATUS[0]}
set -e

mkdir -p "$evidence_dir/remote"
if ! timeout --kill-after=10s 180s scp -r "${scp_opts[@]}" \
  "ci@127.0.0.1:/tmp/openi2pd-evidence/." "$evidence_dir/remote/" \
  2>&1 | tee "$evidence_dir/evidence-collection.log"; then
  printf 'fedora-vm-test: guest evidence collection was incomplete\n' >&2
fi

timeout --kill-after=5s 60s ssh "${ssh_opts[@]}" ci@127.0.0.1 \
  'sudo poweroff' >/dev/null 2>&1 || true
shutdown_deadline=$((SECONDS + 60))
while [ "$SECONDS" -lt "$shutdown_deadline" ] &&
  kill -0 "$qemu_pid" 2>/dev/null; do
  sleep 1
done
if kill -0 "$qemu_pid" 2>/dev/null; then
  kill "$qemu_pid" 2>/dev/null || true
fi
wait "$qemu_pid" 2>/dev/null || true
qemu_pid=""

if [ "$guest_status" -ne 0 ]; then
  fail "guest validation failed with status $guest_status"
fi
printf 'fedora-vm-test: validation passed; evidence in %s\n' "$evidence_dir"

#!/usr/bin/env bash
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: Fedora bootc/rpm-ostree Atomic VM validation.
#
# Builds a derived bootc image from a Fedora bootc base image, installs
# the locally built base RPMs, runs bootc container lint, builds a qcow2
# disk with bootc-image-builder, boots it with KVM and a serial console,
# and asserts the validation oneshot's PASS/check markers. The validation
# checks immutable /usr, SELinux enforcing/labels, sysusers/tmpfiles
# directories, systemd unit verification, i2pd start/stop without AVCs
# and /etc plus /var/lib/i2pd writable state. It never publishes images
# and never logs credentials.

set -euo pipefail

export LC_ALL=C
export TZ=UTC

fail() {
  printf 'fedora-atomic-vm-test: %s\n' "$*" >&2
  exit 1
}

rpm_dir="${RPM_DIR:-}"
[ -n "$rpm_dir" ] || fail "RPM_DIR is required"
[ -d "$rpm_dir/RPMS" ] || fail "missing RPM directory: $rpm_dir/RPMS"
rpm_dir="$(cd "$rpm_dir" && pwd)"

fedora_release="${FEDORA_RELEASE:-45}"
evidence_dir="${EVIDENCE_DIR:-$PWD/atomic-vm-evidence/fedora-$fedora_release}"
mkdir -p "$evidence_dir"
evidence_dir="$(cd "$evidence_dir" && pwd)"

base_image="${BOOTC_BASE_IMAGE:-quay.io/fedora/fedora-bootc:$fedora_release}"
builder_image="${BOOTC_BUILDER_IMAGE:-quay.io/centos-bootc/bootc-image-builder:latest}"
for image_value in "$base_image" "$builder_image"; do
  if ! grep -Eq '^[A-Za-z0-9._/:@-]+$' <<<"$image_value"; then
    fail "unsupported container image reference: $image_value"
  fi
done

[ -e /dev/kvm ] ||
  fail "/dev/kvm is required for the bootc VM validation"
[ -r /dev/kvm ] && [ -w /dev/kvm ] ||
  fail "/dev/kvm is not readable and writable by $(id -un)"

for command_name in qemu-system-x86_64 timeout grep find sort sed tr awk; do
  command -v "$command_name" >/dev/null 2>&1 ||
    fail "missing required host command: $command_name"
done

if [ "$(id -u)" -eq 0 ]; then
  podman_cmd=(podman)
else
  command -v sudo >/dev/null 2>&1 ||
    fail "root or passwordless sudo is required for rootful podman"
  podman_cmd=(sudo podman)
fi
"${podman_cmd[@]}" --version >/dev/null 2>&1 ||
  fail "podman is not available"

if [ -z "${CI_RUNNER_CONTAINER_ROOT:-}" ]; then
  container_storage="/var/lib/containers/storage"
else
  container_storage="$CI_RUNNER_CONTAINER_ROOT"
fi

work_dir="$(mktemp -d "${RUNNER_TEMP:-/tmp}/openi2pd-bootc.XXXXXX")"
qemu_pid=""
cleanup() {
  local rc=$?
  trap - EXIT
  if [ -n "$qemu_pid" ] && kill -0 "$qemu_pid" 2>/dev/null; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  "${podman_cmd[@]}" rmi -f localhost/openi2pd-bootc:ci \
    >/dev/null 2>&1 || true
  if ! rm -rf -- "$work_dir" 2>/dev/null; then
    if [ "$(id -u)" -eq 0 ]; then
      rm -rf -- "$work_dir" || true
    else
      sudo rm -rf -- "$work_dir" || true
    fi
  fi
  exit "$rc"
}
trap cleanup EXIT

context="$work_dir/context"
mkdir -p "$context/rpms" "$work_dir/image-out"
mapfile -d '' -t rpms < <(
  find "$rpm_dir/RPMS" -maxdepth 2 -type f -name '*.rpm' \
    ! -name '*-debuginfo-*.rpm' ! -name '*-debugsource-*.rpm' \
    -print0 | sort -z
)
((${#rpms[@]} > 0)) || fail "no runtime RPMs found under $rpm_dir/RPMS"
for rpm in "${rpms[@]}"; do
  cp -- "$rpm" "$context/rpms/"
done

cat >"$context/openi2pd-bootc-validate.service" <<'SERVICE'
[Unit]
Description=Validate openi2pd bootc image integration
After=local-fs.target systemd-sysusers.service systemd-tmpfiles-setup.service

[Service]
Type=oneshot
ExecStart=/usr/local/sbin/openi2pd-bootc-validate.sh
TimeoutStartSec=300
StandardOutput=journal+console
StandardError=journal+console

[Install]
WantedBy=multi-user.target
SERVICE

cat >"$context/validate.sh" <<'GUEST_VALIDATE'
#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
exec >/dev/console 2>&1

fail() {
  printf 'OPENI2PD_BOOTC_ERROR: %s\n' "$*" >&2
  exit 1
}

check_ok() {
  printf 'OPENI2PD_BOOTC_CHECK_OK %s\n' "$1"
}

finalize() {
  local rc=$?
  trap - EXIT
  if [ "$rc" -eq 0 ]; then
    printf 'OPENI2PD_BOOTC_VALIDATION_PASS\n'
  else
    printf 'OPENI2PD_BOOTC_VALIDATION_FAIL\n'
  fi
  sync || true
  timeout 10s systemctl poweroff --force >/dev/null 2>&1 || true
  timeout 10s poweroff -f >/dev/null 2>&1 || true
  exit "$rc"
}
trap finalize EXIT

printf 'openi2pd bootc validation starting\n'
for pkg in i2pd i2pd-tui i2pd-tools i2pd-selinux i2pd-doc; do
  rpm -q "$pkg" >/dev/null ||
    fail "missing installed package: $pkg"
done
check_ok packages

runtime_checked=0
if command -v bootc >/dev/null 2>&1; then
  if ! timeout 30s bootc status >/tmp/openi2pd-bootc-status.txt 2>&1; then
    cat /tmp/openi2pd-bootc-status.txt >&2
    fail "bootc status failed"
  fi
  sed -n '1,80p' /tmp/openi2pd-bootc-status.txt
  runtime_checked=1
fi
if command -v rpm-ostree >/dev/null 2>&1; then
  if ! timeout 30s rpm-ostree status >/tmp/openi2pd-rpm-ostree-status.txt 2>&1; then
    cat /tmp/openi2pd-rpm-ostree-status.txt >&2
    fail "rpm-ostree status failed"
  fi
  sed -n '1,80p' /tmp/openi2pd-rpm-ostree-status.txt
  runtime_checked=1
fi
[ "$runtime_checked" -eq 1 ] ||
  fail "neither bootc nor rpm-ostree is available"
check_ok image-runtime

if touch /usr/.openi2pd-ci-write-test 2>/dev/null; then
  rm -f /usr/.openi2pd-ci-write-test || true
  fail "/usr is writable; expected an immutable system"
fi
check_ok readonly-usr

mode="$(getenforce)"
printf 'SELinux mode: %s\n' "$mode"
[ "$mode" = "Enforcing" ] ||
  fail "SELinux is not enforcing: $mode"
check_ok selinux-enforcing
semodule -lfull >/tmp/openi2pd-selinux-modules.txt 2>&1 || true
if ! grep -Eq '(^|[[:space:]])(i2pd|openi2pd)([[:space:]]|$)' \
  /tmp/openi2pd-selinux-modules.txt; then
  cat /tmp/openi2pd-selinux-modules.txt >&2
  fail "i2pd SELinux module is not loaded"
fi
check_ok selinux-module
context="$(ls -Z /usr/bin/i2pd 2>/dev/null || true)"
printf 'i2pd label: %s\n' "$context"
if ! grep -Eq ':[A-Za-z0-9_]*i2pd[A-Za-z0-9_]*_t:' <<<"$context"; then
  fail "unexpected SELinux context for /usr/bin/i2pd: $context"
fi
check_ok selinux-label

getent passwd i2pd >/tmp/openi2pd-passwd-i2pd.txt ||
  fail "i2pd user is missing"
getent group i2pd >/dev/null ||
  fail "i2pd group is missing"
home_field="$(awk -F: '{print $6}' /tmp/openi2pd-passwd-i2pd.txt)"
[ "$home_field" = "/var/lib/i2pd" ] ||
  fail "unexpected i2pd home directory: $home_field"
check_ok sysusers

for dir in /var/lib/i2pd /var/log/i2pd; do
  [ -d "$dir" ] || fail "missing managed directory: $dir"
  [ "$(stat -c '%a' "$dir")" = "700" ] ||
    fail "$dir mode is not 0700"
  [ "$(stat -c '%U' "$dir")" = "i2pd" ] ||
    fail "$dir owner is not i2pd"
  [ "$(stat -c '%G' "$dir")" = "i2pd" ] ||
    fail "$dir group is not i2pd"
done
check_ok tmpfiles

test -f /etc/i2pd/i2pd.conf ||
  fail "missing /etc/i2pd/i2pd.conf"
test -f /etc/i2pd/tunnels.conf ||
  fail "missing /etc/i2pd/tunnels.conf"
check_ok config-dir

printf '\n# openi2pd-bootc-ci-marker\n' >>/etc/i2pd/i2pd.conf
grep -Fq '# openi2pd-bootc-ci-marker' /etc/i2pd/i2pd.conf ||
  fail "cannot persist configuration marker in /etc"
install -o i2pd -g i2pd -m 0600 /dev/null /var/lib/i2pd/bootc-state-marker
printf 'state-marker\n' >/var/lib/i2pd/bootc-state-marker
[ "$(stat -c '%a' /var/lib/i2pd/bootc-state-marker)" = "600" ] ||
  fail "bootc state marker mode is not 0600"
check_ok etc-var-writable

systemd-analyze verify /usr/lib/systemd/system/i2pd.service \
  >/tmp/openi2pd-systemd-verify.log 2>&1 || {
  cat /tmp/openi2pd-systemd-verify.log >&2
  fail "systemd-analyze verify failed"
}
if command -v ausearch >/dev/null 2>&1; then
  if ! systemctl is-active --quiet auditd; then
    systemctl start auditd >/tmp/openi2pd-auditd-start.log 2>&1 || true
  fi
  systemctl is-active --quiet auditd ||
    fail "auditd is not active; cannot verify AVC absence"
fi
if ! timeout 30s systemctl start i2pd.service \
  >/tmp/openi2pd-start.log 2>&1; then
  cat /tmp/openi2pd-start.log >&2
  fail "systemctl start i2pd.service failed"
fi
sleep 5
systemctl is-active --quiet i2pd.service ||
  fail "i2pd.service is not active after start"
[ -d /run/i2pd ] || fail "/run/i2pd was not created by RuntimeDirectory"
[ "$(stat -c '%a' /run/i2pd)" = "700" ] ||
  fail "/run/i2pd mode is not 0700"
[ "$(stat -c '%U' /run/i2pd)" = "i2pd" ] ||
  fail "/run/i2pd owner is not i2pd"
check_ok i2pd-service-active

if command -v ausearch >/dev/null 2>&1; then
  ausearch -m AVC -ts recent >/tmp/openi2pd-avc.txt 2>&1 || true
  if grep -Eiq 'i2pd|openi2pd' /tmp/openi2pd-avc.txt; then
    cat /tmp/openi2pd-avc.txt >&2
    fail "SELinux AVC found for i2pd"
  fi
else
  kernel_journal="$(journalctl -k --no-pager 2>/dev/null || true)"
  if grep -Eiq 'avc:.*(i2pd|openi2pd)' <<<"$kernel_journal"; then
    fail "SELinux AVC found for i2pd in kernel journal"
  fi
fi
check_ok no-i2pd-avc

if ! timeout 30s systemctl stop i2pd.service \
  >/tmp/openi2pd-stop.log 2>&1; then
  cat /tmp/openi2pd-stop.log >&2
  fail "systemctl stop i2pd.service failed"
fi
if systemctl is-active --quiet i2pd.service; then
  fail "i2pd.service remained active after stop"
fi
check_ok i2pd-service-stopped

grep -Fq '# openi2pd-bootc-ci-marker' /etc/i2pd/i2pd.conf ||
  fail "configuration marker disappeared during validation"
test -f /var/lib/i2pd/bootc-state-marker ||
  fail "state marker disappeared during validation"
check_ok etc-var-state
printf 'openi2pd bootc validation finished\n'
GUEST_VALIDATE

chmod 0755 "$context/validate.sh"
{
  printf 'FROM %s\n' "$base_image"
  cat <<'CONTAINERFILE'
COPY rpms/ /tmp/openi2pd-rpms/
RUN dnf install -y --setopt=install_weak_deps=False /tmp/openi2pd-rpms/*.rpm audit policycoreutils libselinux-utils && dnf clean all && rm -rf /tmp/openi2pd-rpms /var/cache/dnf
COPY validate.sh /usr/local/sbin/openi2pd-bootc-validate.sh
COPY openi2pd-bootc-validate.service /etc/systemd/system/openi2pd-bootc-validate.service
RUN chmod 0755 /usr/local/sbin/openi2pd-bootc-validate.sh \
 && mkdir -p /etc/systemd/system/multi-user.target.wants \
 && ln -sf /etc/systemd/system/openi2pd-bootc-validate.service /etc/systemd/system/multi-user.target.wants/openi2pd-bootc-validate.service \
 && bootc container lint --fatal-warnings
CONTAINERFILE
} >"$context/Containerfile"
cp -- "$context/Containerfile" "$context/validate.sh" \
  "$context/openi2pd-bootc-validate.service" "$evidence_dir/"

timeout --kill-after=30s 1800s "${podman_cmd[@]}" pull "$base_image" \
  2>&1 | tee "$evidence_dir/pull-base.log"
timeout --kill-after=30s 1200s "${podman_cmd[@]}" pull "$builder_image" \
  2>&1 | tee "$evidence_dir/pull-builder.log"
{
  printf 'base_image=%s\n' "$base_image"
  "${podman_cmd[@]}" image inspect --format '{{.Id}} {{.RepoDigests}}' \
    "$base_image"
  printf 'builder_image=%s\n' "$builder_image"
  "${podman_cmd[@]}" image inspect --format '{{.Id}} {{.RepoDigests}}' \
    "$builder_image"
} >"$evidence_dir/image-provenance.txt"

timeout --kill-after=30s 3600s "${podman_cmd[@]}" build \
  --pull=never -t localhost/openi2pd-bootc:ci \
  -f "$context/Containerfile" "$context" \
  2>&1 | tee "$evidence_dir/bootc-build.log"
"${podman_cmd[@]}" image inspect --format \
  'local_image={{.Id}} repo_digests={{.RepoDigests}}' \
  localhost/openi2pd-bootc:ci | tee -a "$evidence_dir/image-provenance.txt"

timeout --kill-after=30s 3600s "${podman_cmd[@]}" run --rm --privileged \
  -v "$work_dir/image-out:/output" \
  -v "$container_storage:/var/lib/containers/storage" \
  "$builder_image" build --type qcow2 --local localhost/openi2pd-bootc:ci \
  2>&1 | tee "$evidence_dir/bootc-image-builder.log"

disk_source="$work_dir/image-out/qcow2/disk.qcow2"
if [ ! -s "$disk_source" ]; then
  find "$work_dir/image-out" -maxdepth 3 -type f -print >&2 || true
  fail "bootc-image-builder did not produce $disk_source"
fi
disk="$work_dir/disk.qcow2"
if [ -r "$disk_source" ]; then
  cp --sparse=always -- "$disk_source" "$disk"
else
  if [ "$(id -u)" -eq 0 ]; then
    cp --sparse=always -- "$disk_source" "$disk"
  else
    sudo cp --sparse=always -- "$disk_source" "$disk"
    sudo chown "$(id -u):$(id -g)" "$disk"
  fi
fi
ls -lh "$work_dir/image-out/qcow2/disk.qcow2" \
  >"$evidence_dir/disk-image.txt" 2>&1 || true

serial_log="$evidence_dir/serial.log"
qemu_status=0
timeout --kill-after=15s "${VM_TIMEOUT_SECONDS:-1200}s" \
  qemu-system-x86_64 \
  -name "openi2pd-bootc-$fedora_release" \
  -machine q35,accel=kvm \
  -cpu host \
  -smp 2 \
  -m "${VM_MEMORY_MB:-4096}" \
  -drive "file=$disk,if=virtio,format=qcow2" \
  -netdev user,id=net0 \
  -device virtio-net-pci,netdev=net0 \
  -nographic \
  -monitor none \
  -no-reboot \
  >"$serial_log" 2>&1 || qemu_status=$?
tr -d '\r' <"$serial_log" >"$evidence_dir/serial-normalized.log"
if [ "$qemu_status" -ne 0 ]; then
  tail -n 120 "$evidence_dir/serial-normalized.log" >&2 || true
  fail "QEMU exited with status $qemu_status"
fi
if grep -Fq 'OPENI2PD_BOOTC_VALIDATION_FAIL' \
  "$evidence_dir/serial-normalized.log"; then
  fail "bootc validation reported FAIL; see serial-normalized.log"
fi
grep -Fq 'OPENI2PD_BOOTC_VALIDATION_PASS' \
  "$evidence_dir/serial-normalized.log" ||
  fail "bootc validation PASS marker is missing"
for marker in packages image-runtime readonly-usr selinux-enforcing \
  selinux-module selinux-label sysusers tmpfiles config-dir \
  etc-var-writable i2pd-service-active no-i2pd-avc \
  i2pd-service-stopped etc-var-state; do
  if ! grep -Fq "OPENI2PD_BOOTC_CHECK_OK $marker" \
    "$evidence_dir/serial-normalized.log"; then
    fail "bootc validation check marker is missing: $marker"
  fi
done
{
  printf 'revision=%s\n' "${GITHUB_SHA:-unavailable}"
  printf 'repository=%s\n' "${GITHUB_REPOSITORY:-unavailable}"
  printf 'run_id=%s\n' "${GITHUB_RUN_ID:-unavailable}"
  printf 'run_attempt=%s\n' "${GITHUB_RUN_ATTEMPT:-unavailable}"
  printf 'fedora_release=%s\n' "$fedora_release"
  printf 'base_image=%s\n' "$base_image"
  printf 'builder_image=%s\n' "$builder_image"
} >"$evidence_dir/BUILDINFO"
printf 'fedora-atomic-vm-test: validation passed; evidence in %s\n' \
  "$evidence_dir"

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Linux security.

Documents Linux platform isolation.

-->

# Linux security and isolation

Linux workers use native unprivileged workers with `PR_SET_NO_NEW_PRIVS`,
empty effective/permitted/inheritable/ambient capability sets (a privileged
worker must also empty its bounding set; a non-root worker may retain
inherited bounding bits only while no-new-privs is set), seccomp-BPF
socket/process allowlists, Landlock filesystem restrictions and optional
unprivileged network namespaces where the kernel permits them.

Storage workers receive only a delegated root and cannot create external
sockets. Log workers use append descriptors or AF_UNIX syslog and deny new
sockets after configuration. Network, signer and reseed-verifier roles are
opt-in; policy definitions never combine external network access with
persistent writes, and an unavailable sandbox refuses the role rather than
falling back to an unrestricted process.

## Service hardening

Service units should run as an unprivileged account and apply compatible
systemd hardening when systemd is present. systemd, SELinux, AppArmor,
Landlock and namespaces are never mandatory for the core router. SELinux
and AppArmor policies are maintained defensively in `contrib/selinux` and
`contrib/apparmor`, and their enforcing/AVC behavior remains a manual
validation item. Do not set `PrivateNetwork=true` for a router that must
reach I2P or add filesystem restrictions that omit configured data,
runtime, log or socket paths; blanket namespace restrictions can also
block an optional worker sandbox.

## Worker restrictions

Workers verify no-new-privs and the capability state before serving
frames, use ABI-aware Landlock scoping (including signal and abstract-UNIX
socket restrictions where supported, while preserving local syslog), and
track independent seccomp restriction bits so a later profile can only add
and never skip a stricter request. Seccomp denies io_uring,
process-helper, mount and namespace operations and rejects the x32 ABI.
Delegated cgroup v2 limits are opt-in through `OPENI2PD_PRIVSEP_CGROUP*`:
wiring is disabled only when all three variables are unset, and any present
variable, including an empty value, opts in and must be valid or the worker
fails closed before role code runs. `OPENI2PD_PRIVSEP_CGROUP` must name an
absolute non-root delegated cgroup v2 directory, while
`OPENI2PD_PRIVSEP_CGROUP_MEMORY_MAX` and
`OPENI2PD_PRIVSEP_CGROUP_PIDS_MAX` are positive decimal values. Controls are
pre-opened with no-follow traversal and complete single-value writes before
the process moves into the cgroup. Writes are non-transactional: a failure
after an earlier limit write leaves that limit applied, and a later
Landlock or seccomp failure leaves the cgroup limits and membership in
place, so terminate the worker and retry only with a fresh delegated
cgroup. Diagnostics never echo the configured path or values. There is no
`cgroup.kill`, automatic subgroup creation or configuration option yet.
The supervisor's optional empty network namespace is attempted by the
privileged pre-exec child and retried best-effort; the supervisor installs
no Landlock domain because an inherited domain would block the exec'ed log
child from opening its sink, keeps its AF_UNIX-only seccomp filter and
fork/exec/pidfd authority, and each log child installs its own Landlock
domain after sink setup. Worker spawn reserves a bounded child slot before
setup, closes unrelated descriptors and pins descriptors 0–5. The worker is
single-threaded after sandbox installation; the client pump thread runs in
the parent.

POSIX persistence uses the shared directory-sync policy across
Sybil/mail/worker/torrent filesystem paths so an unsupported directory
`fsync` does not reverse a completed namespace change, while file
durability remains strict.

## Limits

The core still has legacy combined network/write authority and no worker
sandbox. Delegated cgroup v2 limits require explicit environment opt-in;
`cgroup.kill`, automatic subgroups, empty network namespaces where
`CAP_SYS_ADMIN` is absent, kernel-ABI differences and same-UID sibling
processes remain limitations. These behaviors require manual validation on
target kernels. Current capability and validation details are in
[process capabilities](../process-capabilities.md) and the
[threat model](../threat-model.md).

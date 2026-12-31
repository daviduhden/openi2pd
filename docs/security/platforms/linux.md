<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Linux security.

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
When cgroup v2 controls are delegated, the worker pre-opens bounded
memory/pids controls with root and all-slash path rejection, no-follow
traversal and complete single-value writes; an ordering failure leaves an
earlier limit in place rather than claiming rollback. Worker spawn reserves
a bounded child slot before setup, closes unrelated descriptors and pins
descriptors 0–5. The worker is single-threaded after sandbox installation;
the client pump thread runs in the parent.

POSIX persistence uses the shared directory-sync policy across
Sybil/mail/worker/torrent filesystem paths so an unsupported directory
`fsync` does not reverse a completed namespace change, while file
durability remains strict.

## Limits

The core still has legacy combined network/write authority and no worker
sandbox. cgroup-v2 enforcement, empty network namespaces where
`CAP_SYS_ADMIN` is absent, kernel-ABI differences and same-UID sibling
processes remain limitations. These behaviors require manual validation on
target kernels. Current capability and validation details are in
[process capabilities](../process-capabilities.md) and the
[threat model](../threat-model.md).

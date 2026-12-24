<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: SELinux policy.

Documents the targeted SELinux policy module, its roles, labels, ports,
booleans, administration and validation limits.
-->

# SELinux policy for openi2pd

This directory contains the Fedora targeted SELinux policy module
`openi2pd`. It confines the router core, the Linux
privilege-separation workers and the interactive `i2pd-tui` client.
The policy is implemented statically and awaits Fedora enforcing-mode
VM validation; do not treat a container-only check as security
validation.

## Scope and limitations

The core domain `openi2pd_t` still owns network access and most router
state persistence. The policy narrows the optional worker roles and the
TUI, but it does not establish complete global privilege separation. The
legacy core state-write authority is gated by `openi2pd_core_state_writes`
(default on) as an explicit record of that gap. The core still needs
narrow, always-on authority to create and lock `/var/lib/i2pd/i2pd.lock`
(`openi2pd_lock_t`) and to create or remove its TUI socket; that authority
is not part of the tunable so disabling `openi2pd_core_state_writes` does
not prevent the router from starting. Do not claim the target capability
split is complete until every state write is delegated to storage or
signer workers.

Worker domains correspond to the roles in `privsep/Worker.cpp`. SELinux
cannot select a domain from command-line arguments, so the spawner reads
`/proc/self/attr/current`; when its type starts with `openi2pd_`, it
replaces the type field with the role domain and writes the result to
`/proc/self/attr/exec` before `execve`. The policy allows the core to
spawn workers and the supervisor to spawn its log worker, both with
`nnp_transition` because the service and spawn child use
`no_new_privs`. On systems without SELinux or outside the confined
domains the hook is a no-op. A confined spawn that cannot enter its
role domain fails closed and does not run unconfined.

Worker domains are `openi2pd_supervisor_t`, `openi2pd_log_t`,
`openi2pd_router_storage_t`, `openi2pd_data_storage_t`,
`openi2pd_torrent_storage_t`, `openi2pd_network_t`,
`openi2pd_signer_t` and `openi2pd_reseed_verifier_t`. There are no
domains for OpenBSD-only or orphan broker roles. The I2PSnark torrent
engine runs inside the core process and therefore uses `openi2pd_t`.
The log worker domain is `openi2pd_log_t`; log files under
`/var/log/i2pd` use the separate file type `openi2pd_log_file_t`.

The TUI domain `openi2pd_tui_t` has terminal access, read-only access to
`/etc/i2pd` and a connection to the labeled TUI socket. It cannot read
`/var/lib/i2pd` state or keys, write user files, or open TCP/UDP
sockets. TUI hosts-file or reseed exports to arbitrary paths, and
reading a configuration file stored inside `/var/lib/i2pd`, are
deliberately denied; use `/etc/i2pd/i2pd.conf` with `--conf` or add a
reviewed site policy rather than a broad home-directory rule.

Network roles (`openi2pd_t` and `openi2pd_network_t`) have no
persistent file-write grant for workers; storage workers have no
TCP/UDP socket grant. The log worker has no TCP/UDP grant; its optional
AF_UNIX syslog path is controlled by a boolean. The supervisor has only
its child lifecycle and IPC, the signer only inherited key material
plus its control channel, and the reseed verifier only its control
channel and read-only crypto material.

## Build, install and verify

The RPM package `i2pd-selinux` uses the distribution SELinux devel
Makefile to compile the module. To build the same module manually on a
Fedora host with `selinux-policy-devel` installed:

```sh
make -C contrib/selinux \
  -f /usr/share/selinux/devel/Makefile \
  NAME=targeted openi2pd.pp
```

The RPM installs the module and its policy interface through the
standard `selinux_modules_install` macros. Load a manually built module
with `semodule -i` only for local testing, then verify:

```sh
getenforce
sudo semodule -l | grep openi2pd
sudo sestatus
ls -Z /usr/bin/i2pd /usr/bin/i2pd-tui /etc/i2pd /usr/share/i2pd \
  /var/lib/i2pd /run/i2pd /var/log/i2pd
sudo semanage fcontext -l | grep i2pd
sudo semanage port -l | grep i2pd
getsebool -a | grep openi2pd
```

`getenforce` must report `Enforcing` before confinement is active.
`Permissive` or `Disabled` provides no enforcement.

## Booleans

| Boolean | Default | Meaning |
|---|---|---|
| `openi2pd_bind_unreserved_ports` | on | Allows binding the unreserved transport-port range used by the default random NTCP2/SSU2 port. Disable only when using explicitly labeled fixed ports. |
| `openi2pd_bind_privileged_ports` | off | Allows binding TCP/UDP ports below 1024. The systemd unit also needs `CAP_NET_BIND_SERVICE` through a reviewed override. |
| `openi2pd_use_syslog` | off | Allows the isolated log worker (and the core legacy syslog sink) to use local AF_UNIX syslog. External network access stays denied. |
| `openi2pd_use_upnp` | off | Allows the UPnP SSDP/IGD client path when UPnP is built and enabled. Leave off when UPnP is unused. |
| `openi2pd_core_state_writes` | on | Allows the legacy core to write `/var/lib/i2pd` state and the legacy core file log sink. Disable only after every write is delegated to storage and log workers. |

Change a boolean persistently with `setsebool -P`, for example:

```sh
sudo setsebool -P openi2pd_use_syslog on
```

## File labels and custom paths

The policy labels `/usr/bin/i2pd` as `openi2pd_exec_t`,
`/usr/bin/i2pd-tui` as `openi2pd_tui_exec_t`, `/etc/i2pd` as
`openi2pd_conf_t`, `/usr/share/i2pd` as `openi2pd_cert_t`,
`/var/lib/i2pd` as `openi2pd_var_lib_t`,
`/var/lib/i2pd/i2pd.lock` as `openi2pd_lock_t`, `/run/i2pd` as
`openi2pd_var_run_t`, `/var/log/i2pd` as `openi2pd_log_file_t` and
both default local TUI socket locations
(`/var/lib/i2pd/i2pd-tui.sock` and `/run/i2pd/i2pd-tui.sock`) as
`openi2pd_tui_sock_t`. The policy deliberately does not label
`/var/lib/i2pd/certificates` through an old compatibility symlink.
Existing custom data directories that already contain an `i2pd.lock`
file labeled `openi2pd_var_lib_t` should be relabeled with
`semanage fcontext -a -t openi2pd_lock_t` and `restorecon` before
disabling `openi2pd_core_state_writes`.

For a custom data directory, add a persistent rule and restore the
label. Never use `chcon`; it does not survive a relabel or policy update.

```sh
sudo semanage fcontext -a -t openi2pd_var_lib_t "/srv/i2pd/data(/.*)?"
sudo restorecon -RFv /srv/i2pd/data
sudo chown -R i2pd:i2pd /srv/i2pd/data
sudo chmod 0700 /srv/i2pd/data
```

If the pattern already exists, modify it with `semanage fcontext -m`.
Use the corresponding `openi2pd_var_run_t`, `openi2pd_log_file_t`,
`openi2pd_torrent_t` or `openi2pd_conf_t` type for other custom paths,
and add matching systemd `ReadWritePaths=` and `ExecStart` overrides.
Keep the TUI socket out of `/tmp` because the packaged unit uses
`PrivateTmp=yes`. Verify labels with `ls -Z` and `restorecon -n` before
restarting the service.

## Ports

A loadable policy module cannot contain base-policy port label
statements, so the `.te` file defines the port types only. The RPM
`i2pd-selinux` scriptlet installs the default labels idempotently with
`semanage port -a` for `4444/tcp` (`openi2pd_http_port_t`), `4447/tcp`
(`openi2pd_socks_port_t`), `7656/tcp` (`openi2pd_sam_port_t`),
`7655/udp` (`openi2pd_sam_udp_port_t`), `2827/tcp`
(`openi2pd_bob_port_t`), `7654/tcp` (`openi2pd_i2cp_port_t`) and
`7650/tcp` (`openi2pd_i2pcontrol_port_t`). The scriptlet runs only when
`selinuxenabled` reports an enabled SELinux kernel and the matching
targeted store is available; it skips existing labels owned by another
type and warns without aborting installation if labeling fails. During
unsupported or disabled-SELinux container/image builds the labels may be
skipped; the default `openi2pd_bind_unreserved_ports=on` boolean still
permits the unreserved default ports. On Atomic and bootc images add the
labels in the image transaction with `semanage port` when disabling that
boolean. Uninstalling the policy removes only default labels that are
still assigned to the openi2pd port types. Remove custom port labels that
use openi2pd types before uninstalling the policy package so no local
port entry references a removed type.

Stock Fedora base policy already labels `4444/tcp` as
`kerberos_port_t` and `4447/tcp` as `jboss_management_port_t`. The
scriptlet leaves those pre-existing labels intact instead of overriding
another service's assignment, and the module explicitly allows the core
to use those base port types for the default HTTP and SOCKS proxy ports.
To use the dedicated `openi2pd_http_port_t` or `openi2pd_socks_port_t`
types instead, an administrator can relabel or move those services as
part of a reviewed host change.

The type `openi2pd_port_t` is for fixed configured router transport
ports; the default random NTCP2/SSU2 port is covered by
`openi2pd_bind_unreserved_ports`, not by a broad port range label.

For a custom service port, add or modify a persistent label, then
update the configuration and firewall:

```sh
sudo semanage port -a -t openi2pd_http_port_t -p tcp 8444
sudo semanage port -l | grep openi2pd
```

Use `semanage port -m` when changing an existing port label. For a
fixed router transport port use
`semanage port -a -t openi2pd_port_t -p tcp <port>` and the matching
`-p udp` rule as needed. A port below 1024 also requires
`openi2pd_bind_privileged_ports=on` and the systemd capability override;
the packaged unit otherwise runs with an empty capability set.

## TUI socket and logs

The default TUI socket is `/var/lib/i2pd/i2pd-tui.sock` with mode
`0600` and peer credential checks in the daemon. The policy also labels
`/run/i2pd/i2pd-tui.sock` as `openi2pd_tui_sock_t`; a custom socket path
must be labeled with `semanage fcontext -a -t openi2pd_tui_sock_t` and
`restorecon`. Run the TUI as the same account as the daemon, for example
`sudo -u i2pd i2pd-tui --service`. If you need the shared configuration
file, pass `--conf /etc/i2pd/i2pd.conf`. The TUI connects only through
the labeled socket and cannot read keys, netDb state or other data
files.

The packaged unit logs to the journal by default. For an isolated file
log, override `ExecStart` to remove `--log=stdout`, set `log = file` and
`logfile = /var/log/i2pd/i2pd.log`, and enable isolated logging if
desired. The log worker writes only the configured log file and reads
`/etc/localtime`; isolated logging requires `log = file` or
`log = syslog`, and syslog output additionally needs
`openi2pd_use_syslog=on`. The supplied logrotate fragment uses
`copytruncate` so the inode stays stable; the external `logrotate` domain
can manage files labeled through `logging_log_file` without giving the
daemon or worker broad write access. Label a custom log path with
`openi2pd_log_file_t` and verify rotation with `ausearch` rather than
suppressing denials.

## Enforcing diagnostics and troubleshooting

Inspect denials before changing policy:

```sh
sudo ausearch -m AVC -ts recent
sudo ausearch -m USER_AVC -ts recent
sudo journalctl -t audit -n 100
```

Check that SELinux is enforcing, the module is loaded, paths match the
file contexts, custom paths use `semanage fcontext` plus `restorecon`,
custom ports use `semanage port`, the relevant booleans match the
configuration, and the systemd unit's `ReadWritePaths=` and capability
settings match. Fix the label, port, boolean or path and retry.

Do not switch SELinux to permissive or disabled, run the router or TUI
as `unconfined_t`, add permissive domains, stack `dontaudit` rules, or
load generated `audit2allow` rules to hide denials. Preserve the AVC
evidence and fix the policy or configuration instead.

## Fedora Atomic, bootc and updates

On Fedora Atomic and bootc systems (including `rpm-ostree` deployments
and image builds), the SELinux module is part of the image or layered
deployment and is compiled and loaded through the deployment transaction.
A policy update takes effect after rebooting into the new deployment;
use `restorecon` for changed labels and `touch /.autorelabel` plus reboot
only when a full relabel is required. The port-label scriptlet is
idempotent and guarded for disabled SELinux and absent policy stores; on
image-based systems add any needed default or custom labels with
`semanage port` in the image or deployment. Do not edit `/usr` or copy
policy files into `/etc/selinux` by hand.

## Static residuals

The core and supervisor domains keep generic `proc_t:file` read/write
access because the role hook reads `/proc/self/attr/current` and writes
`/proc/self/attr/exec`; the shipped targeted policy macros do not expose
a narrower distinct `/proc/*/attr` type to a loadable module. This is a
documented residual to narrow if the base policy gains a suitable type.
The router, data and torrent storage workers share the
`openi2pd_var_lib_t` and `openi2pd_torrent_t` file types, so the domain
boundary separates their capabilities and networks but does not split
individual key and state files between storage workers; per-file type
separation would require additional labeled artifact classes. The core
also retains legacy network and state-write authority; this policy does
not claim global privilege separation.

## Validation status

The policy files, transitions, labels, ports and booleans are reviewed
statically. Historical manual run `51415543068` failed when the
loadable module carried a top-level port label statement and when the
RPM build required `pkgconfig(systemd)` without `systemd-devel`; those
defects are corrected statically with the scriptlet port labels and the
explicit build dependency. No fresh `semodule` load, enforcing-mode VM
run, AVC-free check, custom-port/custom-path test, worker-role
transition test, TUI socket test, lock-file test, logrotate test or
Atomic policy-update test has passed for this change. The VM helpers
report host KVM diagnostics; the Atomic helper requires KVM by default
and accepts `ATOMIC_VM_ALLOW_TCG=1` only as a slow explicit fallback.
Plain container tests can check file contents and RPM payload rules
only; they cannot establish enforcing-mode behavior. Host firewall,
systemd hardening, application IPC authentication and correct SELinux
labels remain complementary requirements.

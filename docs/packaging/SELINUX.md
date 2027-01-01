<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/SELINUX.

Documents the OpenI2Pd SELinux policy, its domains, paths, ports and
booleans, and enforcing-mode operation.

-->

# SELinux policy

The Fedora package `i2pd-selinux` installs the `openi2pd` SELinux domain
policy module maintained under `contrib/selinux` (`openi2pd.te`, `openi2pd.if`
and `openi2pd.fc` built for the Fedora `targeted` policy). The policy confines
the router core, its optional privilege-separation workers and the interactive
`i2pd-tui` client during Fedora enforcing-mode operation.

The policy, package integration and documentation compiled successfully
in the 4.3.0 Fedora run `53075895259` on `089cd1795` and historically in
`51612645099` on `79cf34a95` (SELinux policy compilation success alongside
Fedora 44/45/Rawhide RPMs and Mock). Fedora enforcing-mode VM validation was
skipped because the opt-in VM lanes were not selected; `semodule` load,
AVC-free operation, service lifecycle and custom-port/path tests remain
**Pending CI**. Do not infer an AVC-free or
fully enforced policy from compilation success. Historical run
`51415543068` reported a `portcon` module compile error; that compile
defect is resolved by the passing compilation. The
published 4.1.0 release predates these packaging additions; the stable RPM
`%prep` now fails clearly when its source archive lacks the SELinux files,
and pre-release CI supplies a deterministic current-commit archive without
inventing a new release or checksum. See the
[4.1.0 readiness register](../release/4.1.0-readiness.md). See also the
[packaging overview](README.md), [compatibility matrix](COMPATIBILITY.md)
and [reproducibility notes](REPRODUCIBILITY.md).

## Policy architecture

The policy module is loaded by the `i2pd-selinux` RPM. It labels the router
and TUI executables, runtime paths, sockets and ports, and supplies the
domain transitions and access rules described below.

### Domains and transitions

| SELinux type | Process/appearance | Role and confinement |
|---|---|---|
| `openi2pd_t` | Router core `/usr/bin/i2pd` | Core router domain. Network endpoints, configuration and certificate reads, TUI/worker IPC and, with `openi2pd_core_state_writes`, legacy router-state writes. |
| `openi2pd_supervisor_t` | `--privsep-worker supervisor` | Supervises/restarts worker lifecycle and forwards IPC; no filesystem writes and no network access. |
| `openi2pd_log_t` | `--privsep-worker log` | Writes log records/sink only; no external network. Optional `AF_UNIX` syslog access is gated by `openi2pd_use_syslog`. |
| `openi2pd_router_storage_t` | Router-storage worker | Reads/writes only the fixed RouterInfo and profile files delegated to it; no external network. |
| `openi2pd_data_storage_t` | Data-storage worker | Reads/writes the delegated data/key artifacts under the data directory; no external network. |
| `openi2pd_torrent_storage_t` | Torrent-storage worker | Reads/writes only delegated torrent payload, metadata and state roots; no external network. |
| `openi2pd_network_t` | Direct network worker | Performs only delegated socket I/O (direct SSU2/NTCP2); no persistent file writes, keys or configuration writes. |
| `openi2pd_signer_t` | Router-signer worker | Uses pre-provisioned signing material and its narrow control files; no external network. |
| `openi2pd_reseed_verifier_t` | Reseed-verifier worker | Verifies delegated signed SU3 batches with read-only certificate/input access; no external network. |
| `openi2pd_tui_t` | Interactive `/usr/bin/i2pd-tui` | Terminal I/O and local connection to the router TUI socket; no network and no persistent state writes. |

The systemd unit executes `/usr/bin/i2pd` with the confined executable label,
so the service starts in `openi2pd_t`. Interactive `i2pd-tui` has a labeled
executable transition from `unconfined_t` into `openi2pd_tui_t`; the policy
also exposes the corresponding interface for callers that need to launch the
TUI explicitly.

The TUI domain has no general home-directory write access. Check preference
and key-binding saves separately in enforcing mode. The optional `i2pd-mail`
and `i2pd-irc` executables have no dedicated transitions in this module.
Keep them under the interactive user's policy and avoid assigning them
the router or TUI executable type.

For worker roles, `privsep/Worker.cpp` selects the target domain in
`/proc/self/attr/exec` before `execve` when the routing process is currently
`openi2pd_t`. The spawned worker therefore enters its role domain through the
normal exec domain transition. Workers run with `no_new_privs`; the policy
must allow the transition under that setting (`nnp_transition`). If the
transition is unavailable, the worker must not silently run unconfined.

### Paths and file access

| Path | Purpose | Policy boundary |
|---|---|---|
| `/usr/bin/i2pd` | Router executable | Confined executable transition into `openi2pd_t`. |
| `/usr/bin/i2pd-tui` | TUI executable | Confined executable transition into `openi2pd_tui_t`. |
| `/etc/i2pd` | `i2pd.conf`, `tunnels.conf`, subscriptions and tunnel fragments | Read-only for the relevant confined domains; configuration is not a worker write target. |
| `/usr/share/i2pd` | Bundled certificates and shared data | Read-only certificate/data access; no domain writes here. |
| `/var/lib/i2pd` | Router keys, netDb, profiles, torrent state and TUI socket | Persistent state; credentials/keys are confined to the core, data-storage and signer domains. The core write rule is the remaining legacy gap gated by `openi2pd_core_state_writes`. |
| `/run/i2pd` | PID file and local IPC/runtime sockets | Runtime state for the daemon and approved local clients; not persistent storage. |
| `/var/log/i2pd` | Optional file log sink | Writable by the log worker, and by the legacy core log path while `openi2pd_core_state_writes` is enabled. |

The policy does not label the router's keys or the user's home directory as
general worker-accessible data. Configuration and certificates needed for
verification are read-only. Credential and key material stays under
`/var/lib/i2pd` and is restricted to the domains that actually own those
operations; it is not exposed to the network, log, supervisor or TUI
domains.

### Ports

| Service | Default port/protocol | SELinux port handling |
|---|---|---|
| HTTP proxy | `4444/tcp` | `openi2pd_http_port_t` |
| SOCKS proxy | `4447/tcp` | `openi2pd_socks_port_t` |
| SAM | `7656/tcp` | `openi2pd_sam_port_t` |
| BOB | `2827/tcp` | `openi2pd_bob_port_t` |
| I2CP | `7654/tcp` | `openi2pd_i2cp_port_t` |
| I2PControl | `7650/tcp` | `openi2pd_i2pcontrol_port_t` |
| SAM UDP | `7655/udp` | `openi2pd_sam_udp_port_t` |
| Router transport (NTCP2/SSU2) | Random by default in `9111-30776` (or configured `port`) | Unreserved/unlabeled transport binding is controlled by `openi2pd_bind_unreserved_ports`; pin and label an explicit port when disabling that boolean. |

The proxy, SAM, BOB and I2CP services are optional or disabled in the sample
configuration; their port labels do not require those services to be enabled.
On a Fedora base policy, `4444/tcp` may already be labeled
`kerberos_port_t` and `4447/tcp` `jboss_management_port_t`; the scriptlet
refuses to overwrite an existing non-reserved label and warns instead. Keep
those services on their original ports or move i2pd's HTTP/SOCKS ports and
label the chosen ports explicitly with `semanage port`. In immutable bootc
images, package scriptlet port labels also need verification or image-level
labeling; the scriptlet is not a substitute for a persistent image policy.
The router transport port is chosen randomly in the `9111-30776` range unless
a fixed `port` is configured. If a fixed transport port is used, label it
persistently with `semanage port` and update the host firewall as well.

### Booleans

| Boolean | Default | Meaning |
|---|---|---|
| `openi2pd_bind_unreserved_ports` | `on` (true) | Allows the router/network domains to bind the unreserved transport-port space used for the default random NTCP2/SSU2 port. Disable only when using explicitly labeled fixed ports, otherwise binding the random transport port is denied. |
| `openi2pd_bind_privileged_ports` | `off` (false) | Allows binding TCP/UDP ports below 1024. Enabling it is not sufficient by itself for the systemd unit: also grant `CAP_NET_BIND_SERVICE` or choose unprivileged ports. |
| `openi2pd_use_syslog` | `off` (false) | Allows the isolated log worker's `AF_UNIX` connection to the syslog socket when `log = syslog` is configured. File logging does not need this boolean and external network access remains denied. |
| `openi2pd_use_upnp` | `off` (false) | Allows the UPnP client path (SSDP/IGD discovery and port mapping) when `WITH_UPNP=ON` and UPnP is enabled. Leave off when UPnP is not used. |
| `openi2pd_core_state_writes` | `on` (true) | Allows the legacy `openi2pd_t` core process to write persistent router state under `/var/lib/i2pd` and the legacy core file log sink under `/var/log/i2pd`. This reflects the current core ownership of most state and legacy logging writes; disable it only after every write is delegated to storage/log/signer workers. The mandatory lock, default pidfile and TUI socket authorities remain always-on outside this tunable. |

This default is intentionally conservative in capability terms: the core
still combines network access with persistent state writes, so this policy is
not a claim of complete global privilege separation. The separate worker
domains narrow the optional roles that are already wired, but the core's
network and persistence authority remains. Setting
`openi2pd_core_state_writes=false` previously also removed mandatory lock and
TUI socket write permissions under `/var/lib/i2pd`, which conflicts with the
daemon's required state lock and local socket creation. The static policy now
keeps the lock, default pidfile and TUI socket authority outside the tunable;
enforcing-mode validation is still pending, so do not use the boolean as a
validated write-denial claim until a fresh enforcing run passes. See the
[privilege separation architecture](../security/privilege-separation.md) and
[process capabilities](../security/process-capabilities.md) for the boundary
and its open items.

## Installation and verification

The RPM package subpackage is `i2pd-selinux`. On an SELinux-enabled Fedora
host the package-set dependency installs it automatically; it can also be
installed explicitly from the locally built RPM set described in
[Fedora RPM packages](FEDORA.md):

```sh
sudo dnf install ./i2pd-selinux-4.3.1-1.fc44.noarch.rpm
```

Containers and minimal images that do not provide the SELinux policy base
packages do not pull this subpackage through the rich dependency. Fedora
Atomic and bootc images handle the policy store through the deployment
transaction; see [Fedora Atomic and bootc](FEDORA-ATOMIC.md).

Verify the active mode, module and labels:

```sh
getenforce
sudo semodule -l | grep openi2pd
ls -Z /usr/bin/i2pd /usr/bin/i2pd-tui /etc/i2pd /var/lib/i2pd \
  /run/i2pd /var/log/i2pd
sudo semanage fcontext -l | grep i2pd
sudo semanage port -l | grep i2pd
getsebool -a | grep openi2pd
```

`getsebool -a` shows the five booleans listed above. `getenforce` must report
`Enforcing` before the policy is providing enforcement; `Permissive` or
`Disabled` means the confinement is not active.

## Custom directories and labels

Use `semanage fcontext` to define a persistent labeling rule and
`restorecon` to apply it. Never use `chcon`, which does not persist across a
relabel or policy update.

For a custom data directory such as `/srv/i2pd/data`, label the tree with the
data type and update the systemd unit and configuration to match:

```sh
sudo semanage fcontext -a -t openi2pd_var_lib_t "/srv/i2pd/data(/.*)?"
sudo restorecon -RFv /srv/i2pd/data
sudo chown -R i2pd:i2pd /srv/i2pd/data
sudo chmod 0700 /srv/i2pd/data
```

If the label pattern already exists, adjust it with
`semanage fcontext -m ...` rather than adding a duplicate. For custom run and
log paths use the corresponding `openi2pd_var_run_t` and
`openi2pd_log_file_t` patterns, and observe the same ownership and mode. A
custom path also needs the systemd drop-in described in
[Fedora RPM packages](FEDORA.md): add
`ReadWritePaths=` for the path, update the relevant `ExecStart` arguments, and
keep the TUI socket out of `/tmp` because `PrivateTmp=yes` makes `/tmp` private
to the service. Verify the effective labels with `ls -Z` and `restorecon -n`
before restarting the service.

## Custom ports

Use `semanage port` to extend or change the port labels, then update the
service configuration and firewall. For example, to move the HTTP proxy to
`8444/tcp`:

```sh
sudo semanage port -a -t openi2pd_http_port_t -p tcp 8444
sudo semanage port -l | grep openi2pd
```

Use `-a` when adding a new port and `-m` when modifying an existing labeled
port or range. If the old port should no longer be usable by a different
service, adjust or remove its label explicitly as part of the same change.
For a custom UDP port, use `-p udp` and the matching SAM UDP/transport type.
A port below 1024 additionally needs
`openi2pd_bind_privileged_ports=on` and a systemd capability override granting
`CAP_NET_BIND_SERVICE`; enable the boolean persistently with:

```sh
sudo setsebool -P openi2pd_bind_privileged_ports on
```

The service's `CapabilityBoundingSet=` is empty by default. Do not weaken the
whole host by clearing SELinux enforcement to bind a privileged port.

## TUI socket and permissions

The router creates its local TUI socket under the data directory, by default
`/var/lib/i2pd/i2pd-tui.sock`, with mode `0600` and peer credentials checked by
the daemon. The TUI domain is allowed to connect to that local socket and use
the terminal, but has no network or persistent-write authority. Run the TUI as
the same account as the daemon (or with matching socket ownership):

```sh
sudo -u i2pd i2pd-tui --service
```

The labeled executable transition from `unconfined_t` to `openi2pd_tui_t`
applies when launching the TUI interactively. If a custom socket path is
configured, label it under the runtime/data directory with the policy's
socket label and keep it out of `/tmp`. Do not loosen the socket to world
access or change its label to a generic unconfined type.

## Logging and logrotate

The packaged unit logs to the journal by default and runs the router with
`--log=stdout`; the `i2pd.service` unit's `StandardOutput=journal` and
`SyslogIdentifier=open-i2pd` handle that path. To use a file log, override
`ExecStart` as described in [Fedora RPM packages](FEDORA.md), set
`log = file` and point `logfile` at `/var/log/i2pd/i2pd.log`, then enable
isolated logging if desired. Isolated logging (`privsep.log`) requires
`log = file` or `log = syslog`; a stdout/foreground sink is rejected. The log
worker writes the configured log file and does not receive external network
access; syslog output over the local syslog socket additionally requires
`openi2pd_use_syslog=on`.

The `/etc/logrotate.d/i2pd` fragment uses `copytruncate` on
`/var/log/i2pd/*.log`, retaining the inode so the writer does not need a
reopen. If a custom log path is used, label it with `openi2pd_log_file_t`, add
write access to the service drop-in, and verify logrotate can read and
truncate it. Check `sudo ausearch -m AVC -ts recent` after the first rotation;
fix the label or path rather than suppressing denials. The journal path needs
no logrotate rule.

## SELinux and systemd no-new-privileges

The packaged unit sets `NoNewPrivileges=yes`. The daemon also sets
`no_new_privs` for spawned workers before their exec transition. SELinux role
transitions in this mode require the policy's `nnp_transition` allowance; a
missing transition is a policy defect, not a reason to run the worker
unconfined. The core/TUI executable transitions and the worker role
transitions must all be present in the loaded `openi2pd` module. Verify with
`sudo semodule -l`, `ls -Z` and the service's process context
(`ps -eZ | grep i2pd`) after starting the daemon.

## Fedora Atomic and bootc updates

On Fedora Atomic and bootc systems, `i2pd-selinux` is part of the image or
layered transaction and its policy is compiled/loaded through the deployment.
A policy update becomes active after rebooting into the new deployment. If
files or labels were changed manually, apply `restorecon`; use
`sudo touch /.autorelabel` and reboot only when a full relabel is required by
the policy change and the rest of the deployment is consistent. Never edit
`/usr` or copy policy files into `/etc/selinux` by hand. See
[Fedora Atomic and bootc](FEDORA-ATOMIC.md) for deployment commands.

## Enforcing troubleshooting

Inspect denials before changing anything:

```sh
sudo ausearch -m AVC -ts recent
sudo ausearch -m USER_AVC -ts recent
sudo journalctl -t audit -n 100
```

Check the following in order: is `getenforce` `Enforcing`; is `i2pd-selinux`
installed and the module loaded; are the paths labeled with `ls -Z`; are
custom paths covered by persistent `semanage fcontext` plus `restorecon`; are
custom ports labeled with `semanage port`; are the booleans appropriate for
the configured services; and does the unit's filesystem/capability drop-in
match the configuration? Fix the label, port, boolean or path and retry.

**Do not** switch SELinux to permissive or disabled, run the router or TUI in
`unconfined_t`, add `permissive` domains, stack `dontaudit` rules, or generate
and load `audit2allow` rules to hide denials. Those actions remove the
security boundary instead of fixing it. If a denial exposes a gap in the
policy, preserve the AVC evidence and report the path, port, domain and
operation so the policy can be corrected; do not run the daemon or workers
unconfined as a workaround.

## Validation status and limitations

The 4.3.0 Fedora run `53075895259` on `089cd1795` and historical run
`51612645099` on `79cf34a95` compiled the policy module successfully in the
Fedora compile job (`51415543068` was the earlier `portcon` failure); the
Fedora 44/45/Rawhide RPM/rpmlint/Mock jobs also passed. The `openi2pd_core_state_writes` lock/TUI-socket authority remains
statically corrected but awaits enforcing validation. No Fedora
enforcing-mode VM test, `semodule` load check, AVC audit,
custom-port/custom-path test, worker role transition test, TUI socket test,
logrotate test or Atomic policy-update test has been run for this change;
the opt-in Cloud VM and bootc/Atomic VM lanes were skipped and the hosted
runner lacks KVM.

The policy confines only the domains described above and preserves the
current architecture where the core still owns most network and persistent
writes by default. It does not establish global privilege separation, does not
protect a system with SELinux disabled, and does not replace host firewall,
systemd hardening or the application's own IPC authentication. See the
[4.1.0 readiness register](../release/4.1.0-readiness.md) for validated
4.1.0 evidence and the [build regression guide](../testing.md)
for the limits of source review.

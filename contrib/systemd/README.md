<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: systemd unit notes.

Documents packaging, custom paths, privilege-separation enablement and
hardening notes for the canonical systemd unit.

-->

# systemd unit

The canonical unit is `contrib/i2pd.service`. The CMake `Service` component
with `I2PD_SERVICE_MANAGER=systemd` installs it as `i2pd.service`; Debian
installs the same file through `debian/i2pd.service` as a compatibility
symlink. Edit the canonical file, not an installed copy.

The unit uses `Type=exec` and has no readiness protocol: a successful start
reports only that the process was executed. Output goes to journald under
the frozen `SyslogIdentifier=open-i2pd`. The stop contract is
`KillSignal=SIGINT`, `KillMode=mixed` and `TimeoutStopSec=660`, matching the
daemon's 600 s transit-tunnel drain plus a 60 s ordered-stop margin.

## Drop-ins and custom paths

Use `systemctl edit i2pd.service` or a drop-in under
`/etc/systemd/system/i2pd.service.d/`. An `ExecStart` override must first
clear the packaged value with an empty `ExecStart=` assignment, then set the
complete replacement command line. Command-line options override
`i2pd.conf`.

The packaged unit allows writes only to `/var/lib/i2pd` and `/run/i2pd` under
`ProtectSystem=strict`. `StateDirectory`, `RuntimeDirectory` and
`LogsDirectory` add their configured directories automatically; paths from
`ExecStart` or `i2pd.conf` are not inferred. Add every custom writable path
to `ReadWritePaths`, for example:

```ini
[Service]
ReadWritePaths=/srv/i2pd /srv/i2pd-torrents
```

Include a custom `datadir`, the directory holding `--pidfile`, a custom
TUI/IPC socket directory, a `torrentsdir`, a custom `logfile` directory, the
`addressbook.hostsfile` directory when it is outside `datadir`, and the
directory holding `i2pcontrol.cert` and `i2pcontrol.key` when they are
created or rotated there. Keep the TUI socket outside `/tmp`: `PrivateTmp=yes`
makes that directory namespace-private, and `/var/lib/i2pd` already holds
the default socket.

## Logging and privilege separation

The packaged `ExecStart` passes `--log=stdout`. To use `log = file` and
`logfile = /var/log/i2pd/i2pd.log`, remove that option in the `ExecStart`
override and update the configuration; `LogsDirectory=i2pd` creates the
directory with mode 0700 and keeps it writable under `ProtectSystem=strict`.

Enabling `[privsep]` under this unit needs the same change for isolated
logging: `privsep.log` rejects a foreground/stdout sink, so either remove
`--log=stdout` and set `log = file` or `log = syslog`, or set
`privsep.log = false`. The service already runs as `i2pd`, so leave
`privsep.user` and `privsep.group` empty to use the service account or set
both to `i2pd`; the `_i2pd` account is the OpenBSD convention. An
unprivileged core cannot switch a worker child to a different uid/gid, and
only a root core clears supplementary groups for workers, so keep the `i2pd`
account out of additional supplementary groups when enabling workers.

## Hardening and SELinux

The unit enables `ProtectKernelLogs=yes`, `MemoryDenyWriteExecute=yes`,
`NoNewPrivileges=yes` and
`RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6 AF_NETLINK`. The family
list covers the local IPC/log sockets (`AF_UNIX`), I2P and local proxy
traffic (`AF_INET`, `AF_INET6`) and Linux interface discovery via
`getifaddrs` (`AF_NETLINK`); extend it only for a reviewed new use.
`PrivateDevices` is intentionally not enabled because `log = syslog` needs
`/dev/log`, and `SystemCallFilter` is intentionally unset because no tested
allow-list exists for OpenSSL, networking and the worker processes. Do not
add either without manual service validation.

On SELinux distributions the service domain must allow the
`NoNewPrivileges=yes` transition and the configured data, runtime, log and
socket paths. The distribution policy (the `i2pd-selinux` subpackage;
packaging notes in `docs/packaging/SELINUX.md`) is maintained separately
from this unit. On Fedora and ostree/Atomic hosts, keep configuration in
`/etc/i2pd` and state in `/var/lib/i2pd` and place drop-ins under
`/etc/systemd/system/i2pd.service.d/`; do not rely on writes below `/usr` or
`/home`.

The unit and policy have been checked only by static source contracts. No
`systemd-analyze verify`, `systemctl` start/stop, SELinux load or Fedora
package run has been performed for this revision.

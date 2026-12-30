<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents the runit service tree for the openi2pd router.

-->

# runit service

The service tree contains a foreground router service and a separate logger:

```text
contrib/runit/i2pd/
|-- run
|-- finish
`-- log/
    |-- run
    `-- config
```

Select it with `-DI2PD_SERVICE_MANAGER=runit`. CMake installs this tree as
`/etc/sv/i2pd` by default, with the executable bits intact; set
`-DI2PD_SERVICE_DIR=/etc/runit/sv` for Artix or another local service path.
`run` prepares the runtime and data directories as root, verifies the
account's configuration readability with `chpst`, changes to `/var/lib/i2pd`,
then uses `chpst` to drop to `i2pd:i2pd`, applies `RLIMIT_NOFILE=8192` and
replaces the shell with `/usr/bin/i2pd`. The router stays in the foreground
and writes to stdout.
`log/run` creates the log directory as root and refuses a symbolic link
there. It uses `chpst` to run both the policy copy and `svlogd -tt` as
`i2pd:i2pd`. The copy requires a readable `log/config` and
[GNU install](https://manpages.debian.org/trixie/coreutils/install.1.en.html)
with `-T` so `/var/log/i2pd/config` is a single file destination.
`finish` pauses five seconds after a non-zero exit or signal before
runsv retries; a clean exit returns immediately so `sv down` does not wait for
the backoff. A persistent configuration failure is still a slow, visible retry
instead of a hot loop.

## Install

The `i2pd` user and group must exist before the service starts. The run
script requires the account to be able to read `/etc/i2pd/i2pd.conf`,
`/etc/i2pd/tunnels.conf` and the `/etc/i2pd/tunnels.conf.d` directory
(read and search) as `i2pd`. Root-only readable configuration
fails the precheck.

After `cmake --install` has installed the tree at the default `/etc/sv/i2pd`,
link it into the active runsvdir:

```sh
# Void Linux (runsvdir /var/service):
ln -s /etc/sv/i2pd /var/service/i2pd

# Devuan runit (update-service manages /etc/service):
update-service --add /etc/sv/i2pd

# Generic runsvdir layout:
ln -s /etc/sv/i2pd /etc/service/i2pd
# or /etc/runit/runsvdir/default/i2pd
```

For Artix runit, pass `-DI2PD_SERVICE_DIR=/etc/runit/sv` so CMake installs
`/etc/runit/sv/i2pd`, then link it into the active runsvdir (commonly
`/run/runit/service/i2pd` or `/etc/runit/runsvdir/default/i2pd`). Remove the
link with `update-service --remove /etc/sv/i2pd` on Devuan or `rm` the
symlink on other layouts. Enable or start only one service definition for
the router. The `log` subdirectory is part of the same tree, so runsv starts
the logger automatically when the main service is linked.

The service uses the packaged paths:

- `/etc/i2pd/i2pd.conf`
- `/etc/i2pd/tunnels.conf`
- `/etc/i2pd/tunnels.conf.d`
- `/var/lib/i2pd` for router data and keys, and as the service working
  directory
- `/run/i2pd/i2pd.pid` for the daemon-owned pidfile
- `/var/log/i2pd` for `svlogd` and `/var/log/i2pd/config` for its policy

Keep the runtime, data and log directories dedicated to this service.
Both scripts reject links at those directory paths before setting modes.
`run` creates `/run/i2pd` and `/var/lib/i2pd` with mode `0700` and ownership
`i2pd:i2pd`. `log/run` creates `/var/log/i2pd` with mode `0700`, installs
`/var/log/i2pd/config` as `0600` `i2pd:i2pd`, and runs `svlogd` with umask
`077`, so `current` and every rotated file are created with mode `0600`. That
is the same log policy as the systemd `LogsDirectoryMode=`, the tmpfiles
entry, the Debian maintainer script and the SysV script. Both scripts must
remain root-owned and must not be writable by the `i2pd` account, because
they perform their preparation before dropping privileges.

## Control

```sh
sv status i2pd
sv start i2pd        # alias for `sv up`
sv stop i2pd         # alias for `sv down`
sv restart i2pd
sv reload i2pd       # SIGHUP: reload tunnel configuration
sv status i2pd/log   # or /var/service/i2pd/log
```

`sv stop` (or `sv down`) sends `SIGTERM` to the router and stops the supervised
service. `SIGTERM` performs the router's ordered stop: listeners close, state is
flushed, and the IPC workers are joined. This is the correct default for
runit. `sv restart` uses runsv's normal term/cont/up sequence.

runit has no per-service stop timeout and stock `runsv` has no `down-signal`
or `timeout-kill` file, so this tree deliberately ships no `down-signal`. A
`SIGINT` would start the ten-minute transit-tunnel drain, but runsv restarts an
exiting service unless it is down and offers no configurable window. For a
drain under runit, send `SIGINT` to the main PID, wait for it to exit, then
run `sv down`; do not add a `down-signal` file and expect a longer window.
`sv 1 i2pd` sends `SIGUSR1`, which only reopens a file log; this service uses
`--log=stdout`, so it is not useful here.

runsv supervises the process, not the router's internal readiness. A status of
`run` means the process is running, not that tunnels are built or reseeding has
finished. The pidfile is written and locked by the daemon for operators and
other tools; runsv does not need it, and it must not be pre-created or edited
by the service scripts. The daemon's lock and stale-file handling prevent a
second instance from starting.

The logger is an independent supervised service. `sv status i2pd/log` shows
its state, and `sv restart i2pd/log` restarts only `svlogd`. `svlogd` performs
its own rotation from `/var/log/i2pd/config` (1 MiB, ten files; refreshed from
the shipped `log/config` each start) and timestamping; do not add `logrotate`
handling for `/var/log/i2pd` on this installation. Editing the runtime
`/var/log/i2pd/config` persists until the next logger start overwrites it;
edit the shipped `log/config` in the service directory instead.

`finish` runs after every `run` exit. A clean exit (code 0, no signal) prints a
short notice and returns immediately; a non-zero exit or signal prints the
status and sleeps five seconds before runsv retries. It never removes the
daemon-owned pidfile.

runsv signals only its direct child. The router must therefore stop its own IPC
workers during the ordered stop; the service does not signal them directly.

## Security notes

The router runs as `i2pd:i2pd`; the configuration and tunnel files are
root-managed but must remain readable by the service account because the
precheck runs as `i2pd`. The optional log, storage, direct-network, signer and
reseed-verifier roles are separate processes where implemented; core
networking, crypto signing and most persistence remain in the core, so this
service provides no full isolation.

The TUI (`i2pd-tui`) is a separate on-demand client for the local read-only
IPC socket. It is not a service and must not be added to the service tree or
started by runsv.

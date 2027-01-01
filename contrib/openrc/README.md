<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: README.

Documents the OpenRC service integration for the OpenI2Pd router.

-->

# OpenRC service

`i2pd.openrc` is the native OpenRC runscript. Select it with
`-DI2PD_SERVICE_MANAGER=openrc`. CMake installs it as `/etc/init.d/i2pd`,
installs `conf.d/i2pd` as `/etc/conf.d/i2pd`, and `openrc-run` sources that
file before the runscript. The service runs the
router in the foreground under `supervise-daemon`; it does not use a manual
respawn loop or a self-daemonising mode.

## Requirements

The `i2pd` user and group must exist. Use dedicated directories for
the following paths.

| Path | Mode | Owner | Purpose |
|---|---|---|---|
| `/run/i2pd` | `0700` | `i2pd:i2pd` | runtime directory |
| `/var/lib/i2pd` | `0700` | `i2pd:i2pd` | router data and keys |
| `/var/log/i2pd` | `0700` | `i2pd:i2pd` | log directory (file or captured stdout logging) |
| `/var/log/i2pd/i2pd.log` | `0600` | `i2pd:i2pd` | log file (file or captured stdout logging) |

`start_pre` rejects links at directory paths and checks the result of
each `checkpath -d` call. The service opens its own log after the
privilege drop. The pidfile at `/run/i2pd/i2pd.pid` is deliberately not created
by the runscript: the daemon opens it with `O_NOFOLLOW`, restricts it to
`0600`, locks it, and removes it on a clean shutdown. `supervise-daemon` keeps
its own state under OpenRC's `RC_SVCDIR` (implementation-defined, commonly
`/run/openrc/supervise-daemon/`), so the two roles do not collide.

The packaged configuration is `/etc/i2pd/i2pd.conf`; tunnel definitions are
read from `/etc/i2pd/tunnels.conf` and `/etc/i2pd/tunnels.conf.d`. Both the
configuration and the tunnel directory are root-managed.

## Enable and control

```sh
rc-update add i2pd default
rc-service i2pd start
rc-service i2pd status
rc-service i2pd restart
rc-service i2pd stop
rc-update del i2pd default
```

Enablement is handled only by `rc-update`; there is no duplicate
`I2PD_ENABLED` switch in `conf.d`.

`supervise-daemon` restarts a crashed router after 5 seconds, gives up after 5
restarts within 300 seconds (matching the systemd start limit), and exposes the
native
`rc-service i2pd start|stop|restart|status` actions. A successful `start` or a
`status` of `started` means that the supervisor and process are running, not
that the router has built tunnels or completed reseeding; there is no readiness
notification.

`rc-update` enablement is enough for normal operation. The runscript also
adds two OpenRC commands. `supervise-daemon` receives the service name before
the `--signal` option (`supervise-daemon "${RC_SVCNAME}" --signal HUP`) because
the musl getopt build does not permute options after operands:

```sh
rc-service i2pd reload        # SIGHUP: reload tunnel configuration
rc-service i2pd reopenlogs    # SIGUSR1 requests a core file reopen
```

The default stop signal is `SIGTERM`, which performs the ordered shutdown
without the ten-minute transit-tunnel grace period. The default retry
budget is 660 seconds. To make `rc-service i2pd stop` request the
graceful `SIGINT` path instead, set `stopsig="SIGINT"` in
`/etc/conf.d/i2pd`; the runscript converts it to `retry="SIGINT/660"` (the
`supervise-daemon --retry` signal/timeout form) and unsets `stopsig` so OpenRC
does not warn that both variables are set. The daemon then has up to ten
minutes to drain before OpenRC escalates. A `retry` already set in
`/etc/conf.d/i2pd` is used as-is.

## Distribution layouts

The runscript and defaults file use the standard `/etc/init.d/i2pd` and
`/etc/conf.d/i2pd` paths, which match Artix OpenRC packages as well as
generic OpenRC installations; CMake's `-DI2PD_SERVICE_MANAGER=openrc` installs
both. On Devuan, OpenRC can run the LSB SysV script through its compatibility
layer, but install and enable only one of the two definitions. Confirm the
active paths and manager on the host before enabling the service; no OpenRC
service is validated by the static contracts.

The runscript defaults `rc_ulimit="-n 8192"`, applying the same descriptor
budget as the other managers before the process starts; `/etc/conf.d/i2pd` may
override it. A non-root invocation can only
select a value within the inherited hard limit.

## Configuration variables

`/etc/conf.d/i2pd` is the single place for service paths, the account, logging
and extra options:

| Variable | Default | Notes |
|---|---|---|
| `I2PD_USER`, `I2PD_GROUP` | `i2pd`, `i2pd` | passed to `supervise-daemon` as `command_user` |
| `I2PD_CONF` | `/etc/i2pd/i2pd.conf` | main configuration; must be readable |
| `I2PD_TUNCONF` | `/etc/i2pd/tunnels.conf` | main tunnel configuration |
| `I2PD_TUNNELSDIR` | `/etc/i2pd/tunnels.conf.d` | additional tunnel fragments |
| `I2PD_CERTSDIR` | `/usr/share/i2pd/certificates` | packaged trust certificates |
| `I2PD_DATADIR` | `/var/lib/i2pd` | router data and keys |
| `I2PD_RUNDIR` | `/run/i2pd` | private runtime directory |
| `I2PD_PIDFILE` | `/run/i2pd/i2pd.pid` | daemon-owned pidfile |
| `I2PD_LOG` | `file` | `file`, `syslog` or `stdout` |
| `I2PD_LOGDIR` | `/var/log/i2pd` | dedicated directory, forced to `0700` |
| `I2PD_LOGFILE` | `/var/log/i2pd/i2pd.log` | used by `file` and captured `stdout` |
| `I2PD_OPTS` | empty | extra command-line options |
| `rc_ulimit` | `-n 8192` | descriptor limit applied by the runscript |

Keep `I2PD_LOGFILE` directly inside `I2PD_LOGDIR` for both file modes.
With `I2PD_LOG=file`, the daemon or its isolated log worker creates a
private file. With `I2PD_LOG=stdout`, [supervise-daemon](https://github.com/OpenRC/openrc/blob/0.55/src/supervise-daemon/supervise-daemon.c#L422-L542)
opens the capture file after switching accounts. The [OpenRC service
helper](https://github.com/OpenRC/openrc/blob/0.55/sh/supervise-daemon.sh#L27-L41)
passes the `0077` mask. An existing capture file must be a regular,
single-link file owned by the service user with mode `0600`. This check
is a startup precondition. Keep the directory exclusive to the service.
Archive any old root-owned log with the service stopped and let the
writer create a new file.

With `I2PD_LOG=syslog`, the service skips log directory setup. The weak
`use logger` dependency orders startup after an available system logger.
Use `/etc/i2pd/i2pd.conf` or `I2PD_OPTS` for the log level and avoid
duplicate `--log` options.

`rc-service i2pd reopenlogs` applies only to a core-owned file stream.
Use `copytruncate` for captured stdout or an isolated log worker. Records
written between the copy and truncation can be lost.

## Security notes

`/etc/conf.d/i2pd` is root-controlled; extra options are visible in the process
list and must not contain secrets. The router process runs as `i2pd:i2pd` and
the log, data and runtime directories are not shared with other accounts. The
optional log, storage, direct-network, signer and reseed-verifier roles are
separate processes where implemented; core networking, crypto signing and most
persistence remain in the core, so this service provides no full isolation.

The TUI (`i2pd-tui`) is an on-demand client for the local read-only IPC socket.
It is not a service and must not be added to a runlevel.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents the native dinit service description for the openi2pd router.
-->

# openi2pd under dinit

`contrib/dinit/i2pd` is the native dinit service description. Select it
with `-DI2PD_SERVICE_MANAGER=dinit`; CMake installs it unchanged as
`${CMAKE_INSTALL_SYSCONFDIR}/dinit.d/i2pd`, normally
`/etc/dinit.d/i2pd`, in the `Service` component. The file name is the
service name, so there is no `.service` suffix. Installation does not
enable or start the service.

It is a foreground `type = process` service: dinit supervises the router
directly, captures stdout/stderr into a private log file, and has
no readiness protocol. There is no `sd_notify`, notification pipe or pidfile
based readiness check; a successful start means only that dinit executed
the process. The daemon still writes `/run/i2pd/i2pd.pid` for
administrative tools.

## Requirements

- dinit 0.19 or newer. `restart = on-failure` is supported from 0.19;
  earlier versions silently treat the value as disabled. The other
  settings used here (`log-type`, logfile ownership/permissions, restart
  limits, `smooth-recovery`, `rlimit-nofile` and
  `options: signal-process-only`) exist in 0.17 and later.
- dinit running as root for the system service, so it can open the log
  file and drop to `i2pd` with `run-as`. dinit has no separate group
  setting; it selects the account's primary group, so the primary group
  of `i2pd` must be `i2pd`.
- `/usr/bin/i2pd`, `/etc/i2pd/i2pd.conf`, `/etc/i2pd/tunnels.conf`, the
  `/etc/i2pd/tunnels.conf.d` directory and `/usr/share/i2pd/certificates`.
  Do not set `daemon = true`; the descriptor passes `--foreground` so a
  local setting cannot detach the supervised process.
- The `i2pd` account and these private directories before the first start:

  | Path | Mode | Owner | Purpose |
  |---|---|---|---|
  | `/var/lib/i2pd` | `0700` | `i2pd:i2pd` | keys, netDb, profiles, torrent state and working directory |
  | `/run/i2pd` | `0700` | `i2pd:i2pd` | pidfile and runtime sockets |
  | `/var/log/i2pd` | `0700` | `i2pd:i2pd` | captured stdout/stderr log |

  dinit does not create directories and the router runs as `i2pd`, so it
  cannot create `/run/i2pd` or `/var/log/i2pd` itself. The account and
  directory policy can be created by the package/installer, or shipped
  through a compatible sysusers/tmpfiles implementation using
  `contrib/sysusers.d/i2pd.conf` and `contrib/tmpfiles.d/i2pd.conf`
  (`I2PD_INSTALL_SYSUSERS=ON` / `I2PD_INSTALL_TMPFILES=ON`); do not assume
  systemd runs on every dinit host.

## Install, enable and control

```sh
sudo dinitctl enable i2pd
sudo dinitctl start i2pd
dinitctl status i2pd
sudo dinitctl restart i2pd
sudo dinitctl stop i2pd
sudo dinitctl disable i2pd
```

On Artix the description is installed at `/etc/dinit.d/i2pd` and
`dinitctl enable i2pd` adds it to the local boot dependency set; check the
installed dinit release's enable target if the local boot layout uses a
different target. `dinitctl stop` sends `SIGINT` (`term-signal = INT`) and
waits for the stop, which may include the router's transit-tunnel drain;
`stop-timeout = 660` bounds the wait before dinit escalates to `SIGKILL`.

The descriptor orders itself for Artix-style targets:

```text
depends-on = local.target
after = network.target
before = login.target
```

`local.target` supplies early filesystems and volatile directory setup;
`network.target` only orders the start when that target is also starting;
`login.target` waits for the router attempt to finish starting. These are
ordering/dependency hints, not readiness checks. Remove or replace them
on a dinit system that does not define those target services.

SIGHUP reloads tunnel configuration; there is no dedicated dinit reload
transition in this definition. Send the signal to the service process:

```sh
sudo dinitctl signal HUP i2pd
```

The router reads `i2pd.conf` only at startup, so stop/start or restart for
configuration changes. `SIGUSR1` (file log reopen) is only useful when the
router is changed to `log = file`.

## Logging

`command` passes `--log=stdout`; dinit captures stdout/stderr into
`/var/log/i2pd/i2pd.log`. `logfile-uid = i2pd`, `logfile-gid = i2pd` and
`logfile-permissions = 0600` keep the captured file private even when the
host default umask is permissive. dinit does not rotate the file; add a
`logrotate`/`newsyslog` rule for `/var/log/i2pd/i2pd.log` that preserves
the `0600` file mode and `0700` directory mode, and do not use `chmod` on a
path that another account can replace.

## Reliability and stop semantics

- `restart = on-failure` with `smooth-recovery = true` restarts a crashed
  router without stopping dependents; a clean `dinitctl stop` is not
  restarted.
- `restart-delay = 5`, `restart-limit-count = 5` and
  `restart-limit-interval = 300` mirror the packaged systemd start limit.
  After the limit dinit leaves the service stopped for an operator.
- `term-signal = INT` selects the daemon's ordered stop and transit-tunnel
  drain (up to 600 seconds); `SIGTERM` would stop promptly without the
  drain, and a second `SIGINT` ends the drain.
- `options: signal-process-only` keeps both the stop signal and the final
  `SIGKILL` on the main router process rather than the process group, so
  the daemon can stop its IPC workers in order. If the router hangs past
  `stop-timeout = 660`, dinit kills only the main process; a host that
  needs guaranteed cleanup of leftover workers should place the service
  in a cgroup or service cleanup policy rather than signalling workers
  early.
- `rlimit-nofile = 8192` matches the other service definitions.

## Known limitations

- dinit has no per-service umask setting. The descriptor cannot set
  `umask(0077)` the way systemd, OpenRC, runit, s6 and the SysV script do;
  the package must pre-create the `0700` directories and the router
  creates key/state files with private permissions. Do not point the
  service at a shared or group/world-writable data directory.
- `run-as` cannot select a secondary group; keep `i2pd` as the account's
  primary group.
- The `logfile` directory must exist before the start; see the table
  above. The router never opens the captured log file itself because it
  logs to stdout.
- This service does not provide the TUI. `i2pd-tui` is an interactive
  local-IPC client, not a service.
- The optional log, storage, direct-network, signer and reseed-verifier
  roles are separate processes where implemented; core networking, crypto
  signing and most persistence remain in the router core. The definition
  does not claim full privilege separation or full sandboxing.
- No dinit installation, `dinit-check`, service start or stop has been
  validated in this tree; the static contracts check the description
  text only.

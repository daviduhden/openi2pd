<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Running openi2pd

## Start, stop and reload

Start an installed personal instance with `i2pd --foreground`. Use a
separate terminal for the client and leave the first terminal open to read
startup diagnostics. Check `i2pd --help` for available options. For an
existing service, follow [service administration](../administration/README.md)
instead of launching another router against the same data directory.

On Unix the personal PID file normally lives at `~/.i2pd/i2pd.pid`. The
packaged systemd unit selects `/run/i2pd/i2pd.pid`. Verify the account and
main PID before sending a signal. For example, to reload tunnels in a
personal instance with the default data directory, use:

```sh
kill -HUP "$(cat "$HOME/.i2pd/i2pd.pid")"
```

Unix signal behavior depends on the state of the main process:

- **INT** — While accepting transit tunnels, the router stops accepting new
  ones and drains existing ones for up to 10 minutes. A second `INT` ends the
  drain. If transit is already disabled, the router stops promptly.
- **TERM** — Immediate ordered shutdown. The daemon skips the transit drain.
- **HUP** — Reload tunnel configuration files. A sandboxed process cannot add
  a new filesystem path through `HUP`; restart after changing a configured
  path.
- **USR1** — Reopen a file opened directly by the daemon. For a worker-owned
  file, see [log rotation](../administration/README.md#rotate-a-unix-log).
- **ABRT** — No handler: `abort()` and an external `SIGABRT` terminate with
  the default signal disposition, so a crash is not reported as a clean stop.
- **TSTP/CONT** — Disconnect from and restore the network when
  `unix.handle_sigtstp` is enabled.

Ordered shutdown stops the TUI and I2PControl listeners and then closes
worker channels as the daemon shuts down. A signal to the process group or
cgroup reaches the workers directly and bypasses that ordering. Signal only
the main PID when a clean worker drain matters. The daemon exits `0` after an
orderly stop, `1` for a startup or configuration failure, or `75` after a
successful [supervised restart](../service-management.md#restart-from-the-tui)
under the packaged systemd policy. A shell normally reports `128+N` for
termination by signal `N`.

For a managed service, use the service manager instead of signaling the
process directly; see [service management](../service-management.md).

## Terminal client

Start the optional terminal client as the same user as the daemon. For a
personal instance, use `i2pd-tui --datadir "$HOME/.i2pd"`. For the standard
packaged Linux service, use `sudo -u i2pd i2pd-tui --service`. The client
shows router status and can submit administrative commands over the private
socket. Check the selected instance before making changes. Use `:help` for
help and `:quit` to close the client in Default, Vi or Emacs keymaps.
Closing the TUI leaves the daemon running. See the
[terminal guide](terminal-interface.md) and
[command reference](tui/commands.md).

The 4.3.0 development tree adds non-interactive `--query`, `--apply`, `--json`
and `--watch-progress` modes. Use them only when `i2pd-tui --help` lists them;
see [single commands and JSON](command-line.md).

On Windows run `i2pd-tui.exe` from an interactive terminal (Windows Terminal
or a VT-enabled console) and pass the same data directory and configuration
as the router:

```powershell
i2pd.exe --datadir="C:\i2pd"
i2pd-tui.exe --datadir="C:\i2pd"
```

The two processes communicate over a local named pipe, not a TCP port. A
service running as `LocalSystem` and a desktop TUI running as another user
need an explicit service-account/DACL decision; the TUI is not a service.
On the Windows desktop router, a committed Windows logoff or shutdown request
stops the router immediately and closes the owner window so the entry point
runs one ordered daemon stop; a canceled session query leaves it running.
See [TUI on Windows](../TUI-WINDOWS.md) and
[Windows platform support](../platforms/windows.md#desktop-session-shutdown).

There is no HTTP administrative console at port 7070. Use the local terminal
client, or an explicitly configured private I2PControl endpoint if you
need a programmatic interface.

## Service managers

Select the definition appropriate for your
[service manager](../administration/README.md). The systemd unit passes
`--foreground` to keep the router under supervision. Use the following
commands on a systemd installation:

```sh
sudo systemctl start i2pd.service
sudo systemctl stop i2pd.service
sudo systemctl restart i2pd.service
sudo systemctl status i2pd.service
sudo systemctl reload i2pd.service
sudo systemctl enable --now i2pd.service
sudo systemctl disable --now i2pd.service
```

`reload` sends `SIGHUP` to reload tunnel configuration. The packaged unit
uses `KillSignal=SIGINT` with a 660-second stop timeout, so `systemctl stop`
requests the graceful transit-tunnel drain and may wait up to 10 minutes.
`SIGTERM` is a prompt ordered shutdown and is **not** the 10-minute path.
Inspect the installed unit with
`systemctl show -p KillSignal -p TimeoutStopUSec i2pd.service` and adjust a
drop-in if a different stop policy is wanted.

The packaged unit is `Type=exec` and does not use `sd_notify`; a successful
start means the process was executed, not that the router is ready for
traffic. Logs go to journald by default:

```sh
journalctl -u i2pd.service -f
```

There is no TUI service. `i2pd-tui` is a separate interactive client that
connects to the running router over its local socket. See
[service management](../service-management.md#systemd) for drop-ins,
hardening, local-socket compatibility and equivalent commands for OpenRC,
runit, s6/s6-rc, GNU Shepherd, dinit and SysVinit.

## Running a source build

After [building and installing](install.md#building-from-source), use the
installed executable and an empty, private directory for a new instance. From
the repository root on Linux, with no other router using the same ports, run:

```sh
umask 077
mkdir "$HOME/router-data" &&
  cp -R contrib/certificates "$HOME/router-data/" &&
  cp contrib/i2pd.conf "$HOME/router-data/" &&
  i2pd --foreground --datadir="$HOME/router-data"
```

For later starts, repeat only the final command. Use the same directory when
launching `i2pd-tui`. A different directory may create a new identity.

## Overriding service parameters

For systemd, use `systemctl edit i2pd.service` to create a drop-in under
`/etc/systemd/system/i2pd.service.d/`:

```ini
[Service]
LimitNOFILE=16384
```

Apply it with `sudo systemctl daemon-reload` and restart the service. The
daemon's `datadir`, `pidfile`, `log` and `logfile` options can also be
changed, but the service definition must use the same paths and grant the
service account access to them. [Service management](../service-management.md)
describes the equivalent native configuration for the other managers.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Connect to the router

Install the [desktop router](../install.md) and the terminal client.
Some distributions ship `i2pd-tui` as a separate package. The Android
app has its own [interface](../android.md). On desktop, run
`i2pd-tui --version` and `i2pd-tui --help` to check the client you have.
Both commands work without an active router or interactive screen.

## Choose the endpoint

[Start the router](../run.md). Open a UTF-8 terminal on that host and
use the account authorized to administer it. Start with a window of
80 columns by 24 rows or larger. Choose one command that matches the
router's setup.

| Router setup | Example client invocation |
|---|---|
| Current user's defaults | `i2pd-tui` |
| System service defaults | `i2pd-tui --service` |
| Service with a separate configuration file | `i2pd-tui --service --conf /etc/i2pd/i2pd.conf` |
| Custom data directory | `i2pd-tui --datadir /path/to/data` |
| Explicit Unix socket | `i2pd-tui --socket /path/to/i2pd-tui.sock` |
| Windows service | `i2pd-tui.exe --service` |

On Unix, the default directory is `$HOME/.i2pd`. Service mode selects
`/var/lib/i2pd`, or `/var/i2pd` on OpenBSD. The local socket normally
has mode `0600`. Use the daemon's effective user ID. On Windows,
`i2pd.conf` beside the executable selects that directory. Otherwise
the user default is `%APPDATA%\i2pd`. Service mode uses
`%PROGRAMDATA%\i2pd`. The two programs derive a local named pipe from
the endpoint. See [Windows authorization](../../TUI-WINDOWS.md#authorization-policy).

`--service` chooses a directory. It cannot grant permissions or start
the daemon. For a nonstandard installation, check the following order.

1. `--datadir` replaces the initial directory. The client looks there for
   `i2pd.conf` unless you give `--conf` or its alias `--config`.
2. A `datadir` in that file can change the effective directory. The
   client resolves a relative `socket` under `[tui]` against that
   directory. The default leaf is `i2pd-tui.sock`.
3. `--socket` takes precedence over that endpoint lookup. A relative
   command-line path starts in the client's working directory. Prefer
   an absolute path. On Windows supply the same logical endpoint as the
   daemon, even though no socket file appears.

The router's [local TUI settings](../configuration.md#local-tui)
control the listener. It is enabled by default on desktop. A daemon can
continue routing when its listener fails to start.

For example, the following section in the daemon's `i2pd.conf` enables
the default endpoint explicitly.

```ini
[tui]
enabled = true
```

Leave `socket` unset for the default. A relative `[tui] socket` in the
shared configuration starts at the effective data directory. Pass the
same `--datadir` to both programs. An explicit `i2pd-tui --socket` path
starts at the client's working directory. Prefer an absolute path when
connecting to an older daemon.

Use the global `lang` option for a shared language. Keep client-specific
theme and shortcut settings in private preferences.
Use `--lang es` for one run or save them in the [private preferences](customization.md).
The daemon rejects `tui.language`. A separate client-only configuration
read with `--conf` can include `language` under `[tui]`.

## First session

1. Wait for **IPC connected**. This confirms contact with the local
   daemon. Check the separate IPv4, IPv6, transport and reseeding
   indicators on Status to assess the router's network state.
2. On a first run the Welcome menu opens automatically; `:welcome` opens
   it again later. Use Up and Down to choose an entry. Press Enter to
   open it, Esc to close it, or `Ctrl-g` to cancel. Closing marks the
   welcome as seen for this session; use `:write` to keep that marker
   with your other private preferences.
3. Type `:peers` and press Enter. When rows are available, move to one
   and press `F6` to read its full details. Use `:close` to return to
   the table. Compare `:connections` for active sessions.
4. Press `F1` for shortcuts available in this context. Close the list
   with `Ctrl-g`. Press `F12` to browse named actions or `:` to type one.
5. Press `F10` from navigation to leave. If you have unsaved preferences,
   select **Save and quit** or **Quit without saving** and press Enter.
   **Cancel** returns to the console.

For a session that ignores private preferences and cannot overwrite them,
try `i2pd-tui --no-preferences --keymap default`. For a hidden startup,
add `--privacy`. Reveal with `F11` or `Ctrl-g` to allow connection attempts.
See [customization](customization.md) for persistent choices.

## Observe progress without a full screen

Use `i2pd-tui --watch-progress` with the same endpoint options. It
prints a state and sequence number to standard output when the state
changes. It never requests a restart. Stop the observer with Ctrl-C.
On Windows it may occupy the only pipe instance, so close it before
opening the interactive client.

| State | Interpretation |
|---|---|
| `sampling` | First usable sample or a lower sequence after a reset |
| `progress` | The sampler is within its timing limits with no reported service stall |
| `service-stalled` | A receipt reports a stalled service |
| `sampler-late` / `sampler-stalled` | The sequence has stayed unchanged for at least 10 / 30 seconds |
| `observer-gap` | The observer lost timing continuity, for example after more than six seconds between polls |
| `unavailable` | No usable receipt was available |

A gap or a missing sample alone cannot establish that the router stopped.
For a [one-time status query](../services.md#read-router-status-from-the-command-line),
check the separate I2PControl client and its configuration.

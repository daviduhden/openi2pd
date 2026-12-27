<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Use the terminal interface

Start the [router](getting-started.md), then run `i2pd-tui` in a UTF-8 terminal.
On Unix, the client uses ncursesw and a local socket owned by the daemon
account. On [Windows](../TUI-WINDOWS.md) it uses a console and a local named
pipe. The client can request changes, including shutdown. Keep access private.

| If the router uses… | Start the client with… |
|---|---|
| The current user's defaults | `i2pd-tui` |
| System service directories | `i2pd-tui --service` under the authorized account |
| A custom data directory | `i2pd-tui --datadir /path/to/data` |
| A socket configured in a file | `i2pd-tui --conf /path/to/i2pd.conf` with the matching data directory |
| An explicit Unix socket | `i2pd-tui --socket /path/to/i2pd-tui.sock` |

## Find a view

Press `?` for help or use Tab and the left and right arrows to cycle views.
Use the up and down arrows or Page Up and Page Down to scroll. Press `r`
to refresh. Letter case matters. A prompt takes precedence over shortcuts.
Press Enter to submit a field, or Esc to dismiss a prompt. Read the resulting
status and refresh before repeating a change after a disconnect.

| Key | View | What to look for or do |
|---|---|---|
| `1` | Status | Inspect connectivity and bandwidth history. Use `D` to arrange dashboard groups, `o` for online/offline and `H` for tunnel reload. |
| `2` | Peers | Inspect known peers. Use Connections for current sessions. |
| `3` | Tunnels | Inspect the router's I2P paths. Use Services to manage configured forwarding. |
| `4` | [Torrents](torrents.md) | Select a session with `[` or `]`. Press Enter on a transfer and cycle its detail tabs with Tab. |
| `5` | NetDb | Press `n` to switch between router records and LeaseSets. Check bootstrap progress before requesting a reseed with `e`. |
| `6` | Logs | Use `/` to filter, `c` to clear and `l` for a local display threshold. Uppercase `L` changes the daemon log level. |
| `7` | Help | Scroll the key reference. |
| `8` | Destinations | Review local addresses and [address book entries](services.md). |
| `9` | Config | Select a setting, then press Enter or `e`. A restart-required entry cannot be edited live. |
| `0` | Connections | Review established transports. `t` changes transit acceptance after confirmation. |
| `v` | Services | Select a configured tunnel. Use `s` to start, `x` to stop or `p` to inspect a public server address. |

In Config, edit the proposed value and read the preview before confirming.
Check the new value after refresh. For durable settings, consult the
[configuration reference](configuration.md) and check what the daemon loads
on restart. Keep the previous value so you can restore it.

## Work with lists and the dashboard

On the torrent list, `/` searches by name or hash, `s` changes the sort
column and `S` reverses the order. Mark individual rows with `m`, clear
marks with `M`, and use `+` or `-` to review starting or stopping up to
16 marked transfers. Check each outcome. Clearing the filter with `c`
also clears the selection. See the [complete transfer controls](../torrent/tui.md).

For a shorter dashboard, try `i2pd-tui --dashboard=RBT`. The available groups
are router (R), bandwidth (B), peers (P), tunnels (T), logs (L) and clock (C).
Enter `0` in the dashboard order prompt to restore the default. The terminal
selects a color mode automatically. Read the text labels and selection markers
if color is hard to distinguish. Widen the terminal to see truncated names.
Use `--lang en`, `--lang es`, `--lang ru` or `--lang zh-Hans` to select a language.
For plain progress reports, use `i2pd-tui --watch-progress` in a separate terminal.
For a [one-time status query](services.md#read-router-status-from-the-command-line),
check whether your installation includes the separate I2PControl client.

## Recover from an interrupted change

If the console disconnects after you submit a form, reconnect to the same
router and refresh that view. Look for the changed value or the operation
result before repeating it. If the daemon says the list has changed,
locate the item again by name and identity. Its old row number can now
refer to a different item. For connection failures, check the
[account and endpoint](troubleshooting.md).

Press `q` to return from torrent details or leave the client. The router
continues running. On Status, `s` requests a graceful shutdown, `c` cancels
a pending drain and `S` requests an immediate stop with a typed confirmation.
For managed services use the [service manager](../service-management.md).

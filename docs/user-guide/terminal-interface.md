<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Use the terminal interface

Start the [router](getting-started.md), then run `i2pd-tui` in a UTF-8
terminal on the same machine. For a service, use `i2pd-tui --service`
under an authorized account. If the header stays on **disconnected**,
check the [data directory, endpoint and account](tui/getting-started.md).

The instructions here cover the console with `--keymap` in
`i2pd-tui --help`. Use the manual shipped with your installation if its
options differ. The client can administer the router, including stopping
it. Keep the terminal and local IPC endpoint private.

Mail and IRC are separate optional clients (`i2pd-mail` and `i2pd-irc`),
with their own terminal guides and `--keymap` profiles. They are not views
or commands inside `i2pd-tui`; `:mail`, `:irc` and `:otr` are not registered
in the router console's palette or `M-x` command set.

## Find a view

Press `F1` for the shortcuts that apply here. Press `Ctrl-g` to close
the list. With the default profile, use Left and Right or Tab and
Shift-Tab to move between views. The second column works across all
three profiles. For a command, type the colon, the name and then Enter.

| Default key | All profiles | What to look for |
|---|---|---|
| `1` | `:dashboard` | Status, connectivity, bandwidth and alerts |
| `2` | `:peers` | Known peers |
| `3` | `:tunnels` | The router's I2P paths |
| `4` | `:torrents` | [Transfers](torrents.md) in the selected torrent service |
| `5` | `:netdb` | Router records, LeaseSets, reseeding and trust |
| `6` | `:logs` | Log records and router events |
| `v` | `:services` | Configured forwarding and local protocol services |
| `7` | `\ 7` | Searchable command reference |
| `8` | `:addressbook` | Destinations and [address book entries](services.md) |
| `9` | `:settings` | Router configuration and live changes |
| `0` | `:connections` | Established transport sessions |

For `\ 7`, press backslash followed by `7` in navigation. The space in
the notation separates keystrokes. The interactive `:help` command opens
the same contextual list as `F1`. In the Help view, Enter on a command
opens its reference without invoking it.

## Inspect a row

1. Open a view and press Up or Down to select a row marked `>`.
2. Press `F6` to read the details panel. Press it again to return to the
   list. Use `:close` to remove the panel.
3. Press `F3` to search the loaded rows. Type some text and press Enter.
   Use `:next` to find the next match or `:clear` to clear the local search.
   Use `:torrent filter` to filter across transfer pages.
4. Press `F5` to request fresh data. If a row has a `!` instead of `>`,
   check the new list and choose the intended item again.

Press `F2` to change the console's appearance or keyboard profile.
Press `F9` to inspect the router's settings. Review the current value,
proposed value and target before confirming a change. Some shortcuts
send requests immediately. If the connection drops, verify the result
after reconnecting before repeating the action.

Press `F10` in navigation to leave the console. The router keeps running.
In transfer details, `q` goes back to the list. For a managed router,
see [service management](../service-management.md).

Use the [complete terminal guide](tui/README.md) for
[default shortcuts](tui/default-keybindings.md), [Vi](tui/vi-mode.md),
[Emacs](tui/emacs-mode.md), [commands](tui/commands.md),
[preferences](tui/customization.md) and [troubleshooting](tui/troubleshooting.md).

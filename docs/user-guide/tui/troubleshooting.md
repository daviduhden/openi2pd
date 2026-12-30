<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Troubleshoot the terminal console

To separate saved settings from connection or display issues, start
`i2pd-tui --no-preferences --keymap default --theme mono --no-mouse`.
Keep your usual `--service`, `--datadir`, `--conf` or `--socket` option.
This session cannot overwrite your preferences. Avoid administrative
shortcuts while diagnosing a problem.

## The client cannot connect

1. Check that the [router is running](../run.md) and that you started
   the client on the same host. A router can run even if its local
   listener failed. Review startup messages privately and check
   `enabled` in the daemon's `[tui]` section.
2. Compare the [endpoint selection](getting-started.md#choose-the-endpoint)
   in both processes. Check any `datadir` inside the configuration.
   The client resolves a relative configured `socket` under the data
   directory and a relative `--socket` under the working directory.
   Use matching absolute paths for a custom Unix socket.
3. On Unix, check that the user matches the daemon's effective UID,
   the socket is private and the account can traverse its directory.
   Review the applicable service sandbox or mandatory access policy
   for a custom path. Keep ownership and permissions restrictive.
4. On Windows, compare service and desktop accounts and the logical
   endpoint. The daemon must be named `i2pd.exe`. If all pipe instances
   are busy, close an earlier client or progress observer. See
   [Windows troubleshooting](../../TUI-WINDOWS.md#troubleshooting).
5. Reveal a hidden console with `F11` or Ctrl-g. In navigation, press
   `F5` to retry. Connection attempts also resume automatically when
   the console is visible.

**IPC connected** means the local client reached the daemon. If traffic
still fails, check [router connectivity](../troubleshooting.md#the-router-runs-but-nothing-connects).
Opening a network port or enabling an HTTP service will not repair TUI IPC.

## The data or selection changed

A stale marker, failed refresh or disconnect means the last display
can be out of date. Wait for the new connection and press `F5`. Check
the active service and choose the item again by name and identity.
Old row numbers and approvals can refer to an earlier snapshot.

| Symptom | Recovery |
|---|---|
| No matching rows | Use `:clear` on the table. Check view-specific filters, current service and page. The default `c` on the transfer list also clears transfer marks. |
| A command is unavailable | Check its required view, connection and selection. Open Files or Comments first for actions tied to those tabs. Check whether the torrent is private or still loading. |
| A session action is blocked | Review all pages and marks. For a subset, use a marked action. For an entire session, clear both table and transfer filters and selections first. |
| `restart-required` | Change the appropriate [daemon configuration](../configuration.md) and follow its restart procedure. |
| A Config preview expires | Refresh, reselect the option and review a new proposal. A change to the live state can invalidate the preview before 30 seconds. |
| An operation is pending or the connection closed after submission | Check the next snapshot, group results or service status before retrying. The daemon may already have performed the action. |
| The router continues running after exit | This is expected. Use [service management](../../service-management.md) to manage the daemon. |

## Keys or text behave unexpectedly

- Check the footer for **COMMAND**, **SEARCH**, a form mode or an
  unfinished sequence. Press Ctrl-g to cancel. A form may need a second
  Ctrl-g after clearing a mark or prefix. If the **Privacy screen** is
  active, Ctrl-g reveals it.
- Check the profile. Vi reserves digits for counts and uses `?` for
  reverse search. Emacs uses Ctrl-p for Up. For the original view
  shortcut, press backslash first. Use `F1` or `:help default` to compare.
- If a chord expires, start it again. A late suffix can be discarded.
  Increase **Sequence timeout** in `F2` or use a
  [named command](commands.md).
- If Enter does nothing, check for **PgDn**, a rejected field or a
  pending prefix. Finish reviewing all prompt pages. After a resize,
  wait for a complete redraw. Delete clears rejected input.
- For missing keys, odd spacing, terminal initialization errors or paste
  problems, check [terminal compatibility](terminal-compatibility.md).
  Include the relevant `TERM` family and whether the problem occurs
  inside SSH or a multiplexer in a report.

## Preferences

| Message or symptom | What to check |
|---|---|
| Private preferences are disabled | Restart without `--no-preferences` when you are ready to use the file. |
| No saved preferences found | Check the [user file location](customization.md#file-locations). To create a profile, use `:write` in a normal session. |
| Check console preferences at line… | Inspect that line, section, spelling, range and shortcut conflicts. The whole file must be valid. A failed reload leaves active settings in place. |
| Cannot read or save | Check the user's home or local app data path, ownership, permissions, links and access policy. Keep the profile under 32 KiB. |
| Preferences changed on disk | Preserve any edits in the other copy. Use `:reload` after reconciling changes. It can discard unsaved in-memory settings. |
| Could not save | Check disk space and whether another console is saving. Review the private file and any `.openi2pd-tui.tmp` in its directory before retrying. Leave another process's staging file alone. |
| Export file already exists | Preserve the earlier `.openi2pd-tui.keys` under a different private name before trying another export. |
| The language is still English | Check ASCII mode first. Select `:language es`, `:language ru` or `:language zh-Hans` to leave it. Unsupported tags fall back to English. |

## Report a problem safely

Record the client and router versions, operating system, terminal,
window size, language, profile and the shortest sequence of actions
that reproduces the issue with synthetic data. Omit real destinations,
addresses, hashes, local paths, command values, clipboard contents,
credentials, raw logs and screenshots of private material. Follow the
[project's reporting guidance](../troubleshooting.md#request-help).

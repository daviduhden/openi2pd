<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Customize the console

Press **F2** or type `:preferences`. Move with Up and Down or Tab and
Shift-Tab. Change a value with Left or Right. Enter and Space also
advance a choice or toggle a switch. Changes apply immediately. Close
with `F2`, `q` or `Ctrl-g`. Closing this menu leaves the new settings
in effect for this session.

A star after the keyboard profile indicates unsaved changes. Press `s`
in preferences or use `:write` in navigation to keep them. The **Router
settings** entry opens [Config](navigation.md#review-a-live-router-setting),
where an edit can affect the running router.

## Try a temporary setup

```sh
i2pd-tui --no-preferences --keymap vi --theme contrast --compact --no-mouse
```

This ignores the private file and disables writing, reloading and
exporting for that session. You can still change the local display.
**Administrative actions remain available** when connected.

At startup, explicit `--keymap`, `--theme`, `--lang`, `--dashboard`,
`--mouse` or `--no-mouse`, `--compact` and `--ascii` override their saved
counterparts. A subsequent `:write` can save those effective values.
`--privacy` hides the initial screen without changing the saved startup
switch. A successful `:reload` reads a fresh profile from disk without
reapplying command-line overrides.

## Save, reload and export

| Action | Result |
|---|---|
| `:write` or `:w` | Save all current console settings and custom shortcuts. The file is rewritten in standard form. Handwritten comments and spacing are lost. |
| `:wq` | Save and exit if the save succeeds |
| `:reload` | Read the entire private configuration. If needed, confirm discarding unsaved changes first. |
| `:defaults` | After confirmation, remove all custom shortcut assignments across profiles. Display settings stay as they are. Save to keep the reset. |
| `:export` | Create a separate file with the active profile name and applicable global and profile-specific custom shortcuts. An existing export is never overwritten. |
| `:quit` or `F10` | If there are unsaved changes, choose Cancel, Save and quit or Quit without saving. The initial choice is Cancel. |

### File locations

| Platform | Preferences | Shortcut export |
|---|---|---|
| Unix | `$HOME/.openi2pd-tui.conf` | `$HOME/.openi2pd-tui.keys` |
| Windows | `%LOCALAPPDATA%\.openi2pd-tui.conf` | `%LOCALAPPDATA%\.openi2pd-tui.keys` |

These files belong to the user running the console, even in service
mode. The client's `--conf` option selects an [endpoint configuration](getting-started.md#choose-the-endpoint).
Keep private settings and keybindings out of the daemon's `i2pd.conf`.
Neither the router data directory nor `--socket` chooses a preference file.

Use `:write` once to create the file with the expected permissions.
On Unix it must be a regular, singly linked file owned by the current
user, mode `0600` for saving or `0400` for reading only. The client
requires an absolute, user-owned home directory without group or other
write access. It refuses symbolic links in that path and checks parent
ownership and permissions.

On Windows the client expects a local fixed drive with persistent
access controls, no reparse points along the path and a user-owned
profile directory. Files require a protected access list with explicit
access for the user and optionally SYSTEM. An editor that replaces
the file may change its permissions. Check them before reloading.

The export is a text file. Review its assignments and merge the desired
sections into your private file before `:reload`. It is never executed
or loaded automatically. Back up your private file before editing it
and keep backups private.

## Options

The configuration uses `key = value` lines under `[tui]`. Omit a setting
to use its default. Use lowercase `true` or `false` for switches.
For example, the following profile starts in English with time to
finish longer shortcuts.

```ini
[tui]
keymap = default
theme = auto
language = en
dashboard = RBT
sequence-timeout = 1000
show-key-hints = true
numbers = true
mouse = false
```

- `keymap` defaults to `default`. Other choices are [vi](vi-mode.md)
  and [emacs](emacs-mode.md).
- `theme` defaults to `auto`. See [themes and layout](themes.md) for all
  seven choices and the `dashboard` order, which defaults to `RBPTLC`.
- `language` accepts `en`, `es`, `ru` and `zh-Hans`. If omitted, the
  console uses the startup language from `--lang`, a dedicated client
  configuration or the process locale, with English fallback. The ASCII
  setting forces English until you disable it or choose a language in
  the console.
- `sequence-timeout` accepts 150 through 5000 milliseconds. The default
  is 500. The preferences menu adjusts this in 50 ms steps.

Use `:set` with the option name below to enable it. Prefix the name
with `no` to disable it. For example, `:set number` shows row numbers
and `:set nonumber` turns off ordinary numbers. If you also enabled
relative numbering, use `:set norelativenumber` to hide the number column.

| File setting | Default | Option after `:set` | Effect when enabled |
|---|---|---|---|
| `mouse` | false | `mouse` | Request pointer events |
| `show-key-hints` | true | `hints` | Show footer and pending-sequence hints |
| `show-mode` | true | `mode` | Show input mode labels |
| `command-palette` | true | `palette` | Enable the palette. The colon field remains available when off. |
| `numbers` | false | `number` | Number displayed rows from one |
| `relative-numbers` | false | `relativenumber` | Show distances from the selected row while retaining its absolute number |
| `ignore-case` | true | `ignorecase` | Fold supported letters in local table comparisons |
| `compact` | false | `compact` | Hide the navigation rail and give menus the available width |
| `reduce-motion` | false | `nomotion` | Suppress the default live bandwidth chart. Use `:set motion` to restore it. |
| `borders` | true | `borders` | Draw separators on the navigation rail and right panel |
| `ascii` | false | `ascii` | Use English and ASCII display |
| `privacy` | false | `privacy` | Start hidden on the next load of the saved profile |

`:privacy` hides the current screen immediately. `:set privacy` changes the
startup preference. Save it with `:write` if you want it on future starts.

## Custom shortcuts

Add binding sections to the same file. The following example makes
`F7` open Logs everywhere except in the Vi Peers view, where it opens
Connections. `F8` toggles log following in Logs. Uppercase `L` in the
default Logs view is disabled to avoid cycling the daemon's log level.

```ini
[tui.keybindings]
F7 = open-log-viewer

[tui.keybindings.vi.peers]
F7 = open-connections

[tui.keybindings.logs]
F8 = toggle-log-follow

[tui.keybindings.default.logs]
L = disabled

[tui.keybindings.emacs]
C-x p = open-preferences
```

Type `:reload` and inspect `F1` in each relevant view. Use `:key` followed
by `F7` to check the assignment without switching views. A remap affects
navigation. It leaves text fields, review prompts and confirmation rules
alone. Disabling a key does not prevent an authorized user from invoking
an action another way, including with the backslash prefix.

### Scope

Append dot-separated qualifiers to `tui.keybindings`. Use at most one
from each row. Omitted qualifiers match every applicable context.

| Qualifier | Values |
|---|---|
| Profile | `default`, `vi`, `emacs` |
| View | `dashboard`, `peers`, `tunnels`, `torrents`, `netdb`, `logs`, `services`, `help`, `addressbook`, `settings`, `connections`; optional mail/IRC clients are separate executables and have no router-console view qualifiers |
| Selection mode | `normal`, `visual`, `visual-line`, `mark` |
| Transfer context | `list`, `detail` |

Use `visual` and `visual-line` with Vi, and `mark` with Emacs.
`normal` means table navigation. Qualify `list` or `detail` with
`torrents` to distinguish the transfer list from transfer tabs.
The separate Details panel opened with `F6` does not count as a
transfer detail tab.

A matching custom assignment wins over a built-in one. For the same
sequence, the console gives a view qualifier the most weight, followed
by mode, list or detail, then profile. Equally specific overlapping
custom assignments are rejected.

### Key names and limits

- Use printable ASCII, `Space`, `Equal`, `Tab`, `S-Tab`, `Enter`, `Up`,
  `Down`, `Left`, `Right`, `Home`, `End`, `PgUp`, `PgDn`, `Backspace`,
  `Delete` or `F1` through `F12`. Use `C-` with a lowercase letter,
  `C-Space`, `C-@` or `C-_`. `S-a` means uppercase `A`. The console
  treats `C-i` as Tab, `C-j` and `C-m` as Enter, and `C-[` as Esc.
  Use `Equal` for the equals key. A leading `#` or `;` starts a comment.
- Separate strokes with one space. A short sequence of lowercase
  letters such as `gg` also works. A Meta stroke such as `M-f` in an
  Emacs section counts as Esc plus a second stroke. Use up to four
  strokes and 64 bytes per sequence.
- Map to one [registered command](commands.md) that accepts an empty
  argument, or to `disabled`. Bindings cannot supply values, chains or
  confirmations. For example, bind `switch-theme` to open a chooser.
- Keep `F1`, `F2`, `F10`, `F11`, `F12`, `:`, backslash, Esc, `C-c`
  and `C-g` free for recovery and built-in behavior. Emacs also reserves
  `M-x` and the `C-u` prefix. Vi reserves leading digits 1 through 9.
  These profile restrictions also apply to global bindings.
- An exact built-in sequence can often be replaced. A sequence cannot
  be a shorter prefix of another binding in an overlapping context,
  including built-ins. For example, Vi already uses `gg` and `gp`, so
  assigning `g` alone fails.

Use at most 128 custom assignments, 512 bytes per trimmed line and
32 KiB per file. Start a comment line with `#` or `;`. Avoid inline
comments, unknown settings and repeated setting names. A rejected file
cannot partially apply. See [save and reload problems](troubleshooting.md#preferences).

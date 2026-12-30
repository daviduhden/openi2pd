<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Vi mode

Start with `i2pd-tui --keymap vi`, enter `:keymap vi` in the console
or change **Keyboard profile** in `F2`. Use `:write` to keep the current
preferences. Enter `:keymap default` to switch back. Press `F1` for the
effective shortcuts in your current view.

The footer shows **NORMAL** in navigation. The same label in a form
refers to editing the single line under the prompt. Commands and table
searches have their own **COMMAND** and **SEARCH** fields.

## Try a read-only tour

Press `gp` for Peers. On a populated list, type `3j` to move down three
rows, `ma` to bookmark the location and `C-w v` to open Details. Press
`C-w q` to close the panel. Go to Connections with `gx`. Press the
single quote key followed by `a` to return to the bookmark. If the
peer has disappeared, locate the intended row again.

## Choose a view

| Keys | Destination | Keys | Destination |
|---|---|---|---|
| `gd` | Status | `gp` | Peers |
| `gt` | Tunnels | `gi` | Torrents |
| `gn` | NetDb | `gr` | Router information overlay |
| `gl` | Logs | `gs` | Services |
| `ga` | Destinations | `gc` | Config |
| `gx` | Connections | `gh` | Contextual shortcuts |

`h` and `l` move to the preceding and next view or transfer tab.
On the transfer list in normal navigation, **`l` opens the transfer**.
Use Right to go to the next main view from there. `C-o` visits the
previous location and **Tab** goes forward through history.

## Move in a table

| Keys | Action |
|---|---|
| `j`, `k` or `C-e`, `C-y` | Down or up |
| `gg`, `G` | First or last row. A count before either jumps to that row. |
| `H`, `M`, `L` | First, middle or last visible row |
| `C-d`, `C-u` | Half a page down or up |
| `C-f`, `C-b` | A page down or up |
| `0`, `^`, `$` | Reset horizontal scrolling or pan to the far end |
| `zz`, `zt`, `zb` | Position the selection near the center, top or bottom of the viewport |
| `/`, `?` | Search forward or backward |
| `n`, `N` | Repeat the search in the same or opposite direction |
| `*` | Find the next occurrence of the first token of the selected row label |
| `m a`, `' a` | Set or recall bookmark `a`. Any lowercase letter works. |

Counts start with `1` through `9` and stop at 9,999. Use them with row
moves, first or last, paging, panning and repeat search. For example,
`12G` selects row 12 within the displayed list. Counts cannot repeat
administrative actions. Press Esc or `C-g` to cancel an unfinished
sequence. If you regularly run out of time, adjust the
[sequence timeout](customization.md).

## Select rows and manage panels

- `v` starts a range of row labels. `V` starts a range of rows with
  extended detail where available. Move to extend, use `o` to swap
  ends and Esc to leave the region. Both use whole rows in a table.
- `y` copies an eligible selection into the [console register](accessibility.md#copy-and-history).
  Space toggles checks on the range. A table `d` is ignored, including
  `dd`. For a supported transfer action, use a named command such as
  `:torrent pause`.
- `C-w v` requests Details on the right, `C-w s` below.
  `C-w w`, `C-w j` and `C-w k` switch panel focus. `C-w o` expands
  or restores the focused panel and `C-w q` closes Details.
  `C-w h` and `C-w l` move between views or transfer tabs.

## Edit a form

Try the dashboard order without saving it. Press `gd`, then `\ D`
to open its field. It starts in **INSERT**. Press Esc, wait for
**NORMAL**, then type `0` and `cw`. Type `RBT`, press Esc and use
`u` to undo. Press `C-g` to cancel the form.

| In a form | Effect |
|---|---|
| Esc | Leave insert, replace or visual editing for normal mode. From normal mode with no pending command, cancel the form. |
| `h`, `l`, `0`, `^`, `$` | Move left, right, to the start, first nonspace or end |
| `w`, `b`, `e` | Next word, previous word or word end. Use `W`, `B`, `E` to group nonspace characters. |
| `i`, `a`, `I`, `A` | Insert before, after, at the first nonspace or at the end |
| `o`, `O` | Insert at the end or beginning of the same line |
| `r` then a character, `R` | Replace a character or enter replace mode |
| `x`, `X`, `D`, `C` | Delete here, delete before the cursor, delete through the end or change through the end |
| `d`, `c`, `y` followed by a motion | Delete, change or copy a span. Repeat the operator for the entire field. |
| `v`, `V` | Select characters or the whole field. Use `o` or `O` to swap ends, then `d`, `c` or `y` on the selection. |
| `p`, `P` | Put the field's most recent copied or deleted text after or before the cursor, or replace a selection |
| `u`, `C-r` | Undo or redo in an eligible field |

Field counts are capped at 256. Sensitive fields disable undo and copied
text. Field copies are local to the current editor. Enter submits a
complete value after you have reviewed the [prompt](navigation.md#edit-and-confirm-a-form).

The colon, palette, search and filter boxes use simple insertion in this
profile. In these boxes Esc cancels and Delete clears the line.

## Reach original actions

Numbers begin counts and `v` starts a selection. Use `gs` for Services,
`gi` for Torrents and `:help` for help. Most original view letters
require a backslash first, for example `\ p` to pause or resume on the
transfer list. In normal navigation, `q` and `Q` still work, as do
`[`, `]`, `,` and `.` where applicable in Torrents. Review the
[original actions](default-keybindings.md) before using the prefix.

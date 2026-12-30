<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Emacs mode

Select `i2pd-tui --keymap emacs`, `:keymap emacs` or **Keyboard
profile** in `F2`. Use `C-x C-s` to save your console preferences.
Switch back with `:keymap default`. **C** means Control and **M** means
Meta. If the terminal captures Alt, press Esc, release it and type the
next key before the sequence timeout. Use `C-g` to cancel immediately.

## Try a search

1. Press `M-x`, type `open-peer-list` and press Enter. The short form
   `:peers` reaches the same view.
2. On a populated table press `C-s` and type `NTCP2`. The selection
   follows literal matches. Press `C-s` again to advance or `C-r` to
   search backward. With an empty search, repeating a search key can
   recall the most recent eligible term.
3. Press Enter to keep the search or `C-g` to restore the prior view.
   Press `C-x 3` to inspect Details on the right, then `C-x 0` to close.

If a terminal consumes `C-s`, use `F3` or `:search`, followed by
`:next` and `:previous`. See [terminal compatibility](terminal-compatibility.md).

## Navigate and select

| Keys | In navigation |
|---|---|
| `C-n`, `C-p` | Move down or up one row |
| `C-f`, `M-f`, `C-b`, `M-b` | Pan right or left in eight-cell steps |
| `C-a`, `C-e` | Reset horizontal scrolling or pan to the end |
| `M-<`, `M->` | First or last row. Home and End also work. |
| `C-v`, `M-v` | Page down or up |
| `C-l` | Center the current row where space permits |
| `C-s`, `C-r` | Open forward or reverse search |
| `C-Space`, `C-x C-x` | Set or release the mark, or exchange the ends of the region |
| `M-w`, `C-w` | Copy eligible rows to the [console register](accessibility.md#copy-and-history). Both leave the underlying data intact. |
| Space | Toggle checks on the current row or marked region |
| `C-u` | Supply a repeat count. Each additional `C-u` multiplies by four. Digits replace the initial count. |

For example, `C-u C-n` moves down four rows and `C-u 12 C-p` moves
up twelve. Navigation counts stop at 9,999 and apply only to row moves,
first or last, paging, panning and repeat search. A count before first
or last addresses a row number. Use Enter to activate a row.

## Commands, help and panels

| Keys | Action |
|---|---|
| `M-x` or `:` | Enter a [command](commands.md) by long name or short alias |
| `C-x b` or `F12` | Open the command palette if enabled |
| `C-h k`, `C-h b`, `C-h f` | Describe the next key, list bindings or search the command reference |
| `C-x o` | Switch panel focus or open Details |
| `C-x 2`, `C-x 3` | Request Details below or to the right |
| `C-x 0`, `C-x k` | Close Details |
| `C-x 1` | Expand or restore the focused panel |
| `C-x C-s` | Save the [console preferences](customization.md) |
| `C-x C-c` | Request exit from the client |

In menus, `C-n` and `C-p` also move between entries. If `C-h` arrives
as Backspace, use `:key`, `:bindings` or `:describe`. A lone Esc waits
for a possible Meta suffix. After an expired prefix, start the sequence
again. A late letter can be discarded to avoid triggering a view action.

## Edit a line

In a field, text inserts at the cursor. The footer shows **EMACS** or
**MARK** in forms. Search and command boxes show their own mode names.
Control and Meta keys now operate on characters and words.

| Keys | In a field |
|---|---|
| `C-a`, `C-e` | Beginning or end of the line |
| `C-b`, `C-f`, `M-b`, `M-f` | Back or forward by character, or by word |
| Backspace, Delete or `C-d` | Delete the previous character, or the character at the cursor |
| `C-Space`, `C-x C-x` | Set a mark or exchange it with the cursor |
| `M-w`, `C-w` | Copy or cut the region. Without a mark, `C-w` removes the preceding word. |
| `C-k`, `M-d`, `M-Backspace` | Cut to the end, cut the next word or cut the preceding word |
| `C-y`, then `M-y` | Insert the latest kill and cycle through earlier entries immediately after insertion |
| `C-t`, `M-t` | Transpose adjacent characters or words |
| `M-u`, `M-l`, `M-c` | Uppercase, lowercase or capitalize words |
| `C-_` or `C-x u` | Undo |
| Enter | Submit the completed field once its prompt has been reviewed |

The field's kill ring holds up to eight entries and undo keeps up to
32 changes. Both reset for each new field and are disabled for sensitive
prompts. Field counts stop at 256. In forms `C-g` first clears a mark or
pending sequence, then cancels. In search and command boxes it closes
the box directly.

For a [view's original keys](default-keybindings.md), press backslash
first. For example, `\ 6` goes to Logs and `\ /` opens its message
filter. On the transfer list `C-r` searches backward, while `\ C-r`
requests a reannounce for **all** transfers in that session.

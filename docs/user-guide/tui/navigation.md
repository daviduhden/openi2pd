<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Navigation and forms

Read the two lines at the top first. They identify the connection to
the local router and the current view. An **Offline** router can still
have **IPC connected**. If the screen says **stale**, wait for fresh
data before relying on a value. The bottom lines carry notices, input
fields, the keyboard profile, pending keys and shortcuts that fit.

## Move around the workspace

Use [the view map](../terminal-interface.md#find-a-view) to go directly
to a view. Left and Right cycle through views, or through the five tabs
inside transfer details. Up, Down, Page Up, Page Down, Home and End move
within the focused list or panel. A page of rows on screen can be much
smaller than a page fetched from the router. For example, in Torrents
use `,` and `.` for the preceding and next transfer pages.

| Action | Result |
|---|---|
| `F6` or `:focus` | Open Details if needed, then switch focus between Details and the table |
| `:vsplit` or `:split` | Request Details on the right or below and give it focus |
| `:zoom` | Expand the focused panel or restore the layout |
| `:close` | Remove the Details panel and return to the table |
| `:pan-right`, `:pan-left` | Shift long row text by eight cells at a time |
| `:line-start`, `:line-end` | Return to the usual row display or pan toward the end |
| `:back`, `:forward` | Visit an earlier or later location |
| `:mark a`, `:jump a` | Remember and revisit a location under a lowercase letter from `a` to `z` |

Look for `> Details` and the Details indicator in the footer. While
Details has focus, scrolling there leaves the chosen table row in place.
The panel wraps the row's extended text and lists relevant commands.
It can move below the table or cover it in a small window. Transfer
details are a separate view within Torrents. Close that view with `q`.

The console keeps up to 32 locations in each direction and 26 bookmarks
in memory. A location can include a row, filter, search, sort order and
section. It cannot restore approval for a change. If a transfer has
changed, select it again in the correct service. Reconnecting or hiding
the screen clears this history.

## Follow the selection

The left margin distinguishes the current row (`>`), a selection that
needs review (`!`), a marked row (`+`) and a search hit (`*`). A mark
takes precedence over the match symbol. The position in the footer
counts displayed rows. Sorting, filtering and refreshes can change
positions. Use names and identifiers to recognize a target.

- Press Enter on a Status metric such as **Peers / connections** to
  visit the related view. Enter on a torrent service opens its transfers.
  Enter on a transfer opens its tabs. On a file, Enter opens its priority
  field. On other rows Enter can show the Details panel.
- Press `F4` to edit the current item where supported. For example,
  Services can prefill a managed name or a runtime service ID.
- Press Space to toggle a row or a [Vi](vi-mode.md) or
  [Emacs](emacs-mode.md) region. Ordinary table marks are local.
  Services, the transfer list and Files keep separate action selections
  of up to 64 services, 16 transfers and 128 files respectively. Check the
  full selection before applying an action, including marks on other pages.
- A refresh can cancel a region if the row order changes. When the
  console asks you to choose again, use Up or Down to select a row and
  verify the target. Scrolling horizontally cannot confirm a replacement.

## Search, filter and sort

Try this on Peers. Press `F3`, type `NTCP2` and watch the match count.
Press Enter to keep the result. Use `:next` and `:previous` to move
between matches, wrapping at either end. To keep only matching rows in
view, use `:filter NTCP2`. To restore the list, use `:clear`.

Search and filter use literal text from the label and extended details
of each loaded row. A match can be outside the visible columns.
Terms can contain up to 160 UTF-8 bytes. Case folding covers ASCII and
selected Latin and Cyrillic letters. Use `:set noignorecase` for exact
case. With an open search or filter, `Ctrl-g` restores the previous view
where the same rows still exist. Up and Down recall eligible recent terms.

| Scope | How to use it |
|---|---|
| Loaded table | `:search` moves to a hit. `:reverse` searches backward. `:filter` hides nonmatching rows. `:clear` resets these and ordinary table marks. |
| Whole transfer list | `:torrent filter` opens the name or hash filter across pages. Default `c` clears this filter and transfer marks. `:torrent unmark` clears only transfer marks. |
| Log messages | `:log-filter` narrows the local log records. Default `c` clears that filter. `:follow` pauses or resumes following logs. |
| Address book | `:find-name` opens a prefix prompt. Tab cycles public entries, subscriptions, entries without a known source and private entries. |
| Network database | Default `f` cycles the directory filter. Router records also have signature and encryption filters. |

`:sort` cycles ascending label order, descending order and the original
order in sortable local tables. The Torrents list cycles the daemon's
sort column instead. The action is unavailable on Status, Help and
transfer details. Searching or moving away from the latest log can pause
following. Press End in the log table to return to the end and follow.

## Edit and confirm a form

A form takes over keyboard input. Read the prompt at the top and the
field near the bottom. If **PgDn** appears, use Page Down to review all
pages of the prompt. Enter can submit only on the last page. In the
development console, changing the width or height restarts this review.
The console shows the selected service, settings or transfer details
above the confirmation field. If **Terminal too small** appears, enlarge
the window or cancel the operation.

In the default editor, Left and Right move the cursor, Home and End jump
to the ends, Backspace removes the preceding character and **Delete
clears the whole field**. The [Vi](vi-mode.md) and [Emacs](emacs-mode.md)
field editors use different deletion commands. Text is single-line UTF-8.
Most fields accept at most 4,096 bytes and many operations impose lower
limits. Rejected input stays blocked until you clear it with Delete or
cancel. See [paste support](terminal-compatibility.md#paste).

At a `[y/N]` question, type `y` and press Enter to agree. Enter alone
declines. A typed confirmation such as `SHUTDOWN`, `RESTART` or `YES`
requires the exact word shown. Use `Ctrl-g` to cancel. In a field it can
first clear a mark or unfinished edit, so press it again if needed.
Closing a form cannot recall a request already sent to the daemon.

## Review a live router setting

1. Press `F9` or enter `:settings`. Config lists a limited set of router
   options. Only `bandwidth`, `share`, `notransit` and `loglevel` support
   live changes here. For a restart-required row, use the
   [configuration guide](../configuration.md).
2. Select a live row and press Enter. Note the current value for recovery.
   Replace it with one value and press Enter to request a preview.
3. Compare the name and current and proposed values. For practice, cancel
   here. Confirm only a change you intend to apply. A live preview expires
   after 30 seconds and can become stale earlier if the router changes.
4. Read the result and press `F5` to check the effective value. If you see
   a pending result or lose the connection, verify the state before
   trying again. To revert, review a new change to the original value.

These live changes do not rewrite `i2pd.conf`. The console's `:write`
saves [private display and keyboard preferences](customization.md).

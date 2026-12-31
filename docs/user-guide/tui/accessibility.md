<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Accessibility and privacy

Everything needed to navigate, inspect a row and submit a form is
available from the keyboard. Use `F1` for the active shortcuts or type
`:bindings`. Use `F2` for local settings. If function keys are hard to
reach, type commands such as `:preferences`, `:focus` and `:quit`.
See [keyboard profiles and remapping](customization.md).

## Make the display easier to read

| Need | Try |
|---|---|
| Avoid relying on color | `:theme mono` or `:theme contrast` |
| Locate the active row | `:set number` for positions or `:set relativenumber` for distances |
| See the current input mode | `:set mode` and `:set hints` |
| Read long values | `F6` for wrapped Details, then `:zoom` and the page keys |
| Reduce changes on screen | `:set nomotion` on the default Status chart, `:follow` to pause following logs |
| Make room for a larger terminal font | `:set compact` and `:close` |
| Allow more time between keys | Increase **Sequence timeout** in preferences, up to 5,000 ms |
| Use a terminal with limited glyphs | `i2pd-tui --ascii` or `:set ascii` |

ASCII display selects English and substitutes question marks for
non-ASCII text. Distinct filenames or labels may look identical.
Switch back with `:set noascii` or select a [language](../../i18n.md)
and verify the full target before acting. ASCII display still needs
a UTF-8 session on Unix.

### Text cues

- `>` identifies the selected row or the focused Details heading.
  A `!` in the row margin means the selection needs review. Move to
  the intended row again. A `!` on a notice signals a problem.
- `+` marks a row or region and `*` marks a search match. A star beside
  the profile in the footer indicates unsaved preferences.
- A leading `-` on a command or menu entry indicates an unavailable
  item. Check the current view, selection and connection.
- Brackets around keys in the footer indicate a pending sequence.
  If **PgDn** appears above the input line, review the remaining
  prompt pages before submitting. See [forms](navigation.md#edit-and-confirm-a-form).

The console updates terminal cells as data changes. Screen reader
behavior depends on the terminal and assistive software. For plain
text, [progress monitoring](getting-started.md#observe-progress-without-a-full-screen)
prints state changes. A [one-time status query](../services.md#read-router-status-from-the-command-line)
uses a separate client and requires its own access.

## Copy and history

`:copy`, Vi `y` or Emacs `M-w` copies eligible rows to one in-memory
console register. Press Insert in a local search or an eligible text
field to insert that text. The register holds at most 4,096 bytes of
single-line text. Multiple rows are joined with spaces. Ordinary
table checks and active regions can determine what gets copied.
Administrative batch marks have a separate purpose.

Copying is disabled on Status, Logs, Config and the General and Trackers
tabs of a transfer. The console does not send its register to the desktop
clipboard. Vi field copies and the Emacs kill ring belong only to the
current field. A sensitive field can still show the text you enter.

The console keeps up to 16 recent command identifiers without arguments
and up to 12 eligible short search or filter terms in memory. It omits
pasted terms, terms from Logs or Config, terms over 32 bytes and terms
containing certain path or address characters. Avoid entering secrets.
`:messages` shows up to 24 recent built-in notices and omits messages
assembled from live data. It is an incomplete record of operations.

## Privacy screen

Press **F11** to hide the console, including during a prompt. In
navigation, `:privacy` also hides it. Use `--privacy` for a hidden start
or `:set privacy` followed by `:write` to start hidden in future sessions.

Hiding cancels unfinished forms and reviews, clears cached router,
tunnel, NetDb, log, torrent, service, destination, configuration and
address-book snapshots, and clears local selections, table searches and
filters, bookmarks, recent command and search history, notices and the
console register. It also detaches an in-flight snapshot consumer and
suspends new connection attempts and scheduled refreshes. The router and
work already submitted to it can continue. On reveal the console clears
stale status data and requests fresh snapshots before showing live rows.

**Anyone at the terminal can reveal the screen with F11 or Ctrl-g.**
Use your operating system's screen lock when leaving the machine.
The console cannot erase another program's recordings, clipboard,
scrollback or screenshots. You can request exit while hidden with
`F10` or `q`. After revealing, check the connection and fresh data
before resuming work.

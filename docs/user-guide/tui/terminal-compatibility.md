<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Terminal compatibility

The interactive console needs terminal input and output attached to the
same session. Begin with a UTF-8 terminal, a fixed-width font and an
80 by 24 window. Use `--help`, `--version` or
[`--watch-progress`](getting-started.md#observe-progress-without-a-full-screen)
for output that can be redirected. Interactive behavior depends on the
host, its key mappings and any intervening terminal multiplexer.

## Choose a terminal

| Environment | Requirements and limits |
|---|---|
| Unix console or terminal emulator | The ncursesw client needs a usable UTF-8 locale, terminal devices on standard input and output, and a terminfo entry matching `TERM`. It tries `C.UTF-8` and `en_US.UTF-8` when needed. |
| SSH on Unix | Allocate a pseudo-terminal on the router host. Run the client there as the authorized user. The router endpoint remains local. |
| tmux or screen | The host needs terminfo for the terminal type advertised inside the session. Check prefix keys, mouse forwarding and paste handling at each layer. |
| Windows | Use an attached console that supports virtual terminal output, such as Windows Terminal. Older hosts may provide only native input events. See [the Windows guide](../../TUI-WINDOWS.md). |
| Redirected, detached or service process | Run the router headlessly. Start the interactive client separately in a terminal. |

### Window size and text

The minimum interactive area is **40 columns by 6 rows**. Below that
size, an input prompt is suspended and Esc can cancel it. A useful
review can require more space. For example, a service group review needs
at least 11 rows, pool editing needs at least 68 by 12 and HTTP
User-Agent settings need 68 by 14. Widen or lengthen the window before
confirming any clipped preview. The display is capped at 4,096 columns
by 1,024 rows.

Resizing triggers a redraw. Wait for the new layout before continuing
an edit. A width change can return a long prompt to its first page.
Use Page Down to reach its last page again.

The console measures text in cells. Unix uses the locale's character
widths and Windows uses a built-in width table. Combining marks, emoji
modifiers and regional-indicator flag pairs are kept together when text
is truncated or wrapped. Format controls such as U+200D are sanitized to
a visible replacement rather than joining arbitrary text. Fonts and
terminal renderers can still disagree about emoji and wide glyphs. Use
`--ascii` for a diagnostic comparison. It forces English and can
hide distinctions in non-ASCII names. Try [another theme](themes.md)
if selection or warning text is hard to distinguish.

## Keys and modifiers

Function keys, Ctrl-Space, Ctrl-H and Alt combinations can be intercepted
by a terminal, desktop or multiplexer. Use `:key` in navigation to
inspect a registered shortcut. A key that never arrives cannot be
remapped inside the console.

| If this is hard to send | Use |
|---|---|
| F1, F2, F3 | `:bindings`, `:preferences`, `:search` |
| F4, F5, F6 | `:edit-selection`, `:refresh`, `:focus` |
| F9, F10 | `:settings`, `:quit` |
| F11 | `:privacy` to hide, Ctrl-g to reveal |
| F12 or Meta-x | `:` for command entry or `:palette` if enabled |
| Ctrl-Space or Ctrl-@ | `:set-mark` in a table |
| Ctrl-s or Ctrl-r in Emacs | `:search`, `:reverse`, then `:next` or `:previous` |

For Emacs Meta shortcuts, try Esc followed by the letter. On Windows,
Control plus Alt can represent AltGr text. Prefer Esc followed by the
letter if Alt is ambiguous. Increasing **Sequence timeout** in `F2`
gives more time between application keystrokes. It cannot change which
escape sequences a terminal generates or delivers.

## Mouse

Mouse input starts off. Request it with `--mouse`, `:mouse` or
**Mouse input** in preferences. Use `--no-mouse` or `:set nomouse`
to leave pointer handling to the terminal. An exclamation mark beside
the enabled preference means the active backend could not enable it.

Where supported, click a view on the left or a table row to select it.
Double-click a row to activate it, like Enter. Click Details to give
it focus. The wheel moves three lines at a time in the workspace or
one item in a menu. A double-click can cycle a preference. Mouse events
cannot submit commands or confirm a review. Use the keyboard for forms.

Unix mouse support depends on ncurses and terminal reports. Windows can
use native button and wheel records or virtual terminal reports. Drag,
modified clicks, horizontal wheel input and extra buttons have no
assigned console actions.

## Paste

**Only paste trusted single-line text into a field that accepts it.**
When a terminal sends bracketed paste markers, the console can treat
the enclosed text as one insertion. It rejects framed pastes in
navigation, command entry and confirmations. Terminals that omit the
markers can deliver pasted text as ordinary keystrokes, including Enter.
Never paste an untrusted command, transcript or multiline value.

On Unix, the client requests bracketed paste for `TERM` families
including `xterm`, `screen`, `tmux`, `rxvt`, `urxvt`, `foot`, `st`, `vte`,
`gnome`, `konsole`, `mlterm`, `contour`, `alacritty`, `wezterm`, `kitty`,
`ghostty`, `mintty` and `rio`, and for advertised `TERM_PROGRAM`,
`KONSOLE_VERSION`, `VTE_VERSION` or `WEZTERM_EXECUTABLE` hints. Basic
non-VT terminals stay excluded even when the surrounding environment
leaks a modern hint. On Windows it requests this mode when virtual
terminal input is available. A request cannot guarantee that the host
or every layer of a remote session preserves the markers.

Examples of eligible fields include local search and filter boxes,
magnet and torrent file input, tracker additions and Config values.
Use insert mode with no pending key sequence. Controls, line breaks,
invalid UTF-8 and overlong values can invalidate the entire field.
Delete clears a rejected field and Ctrl-g cancels it. If paste markers
were interrupted and input stops responding, close the affected
terminal session before entering further administrative commands.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd terminal design checklist.
-->
# Terminal design checklist

Use with `SKILL.md`. The normative protocol/role table is in
`docs/tui-ipc.md#theme-and-terminal-capabilities`.

## Themes and roles

| Theme | Behavior |
|---|---|
| `auto` | Light/dark from `COLORFGBG` final background index; dark fallback with explicit pairs |
| `dark`/`light` | Canonical dark/light semantic roles; explicit bar/selection pairs |
| `contrast` | Explicit high-contrast pairs, bold, underline/reverse cues; no dim, never default colors |
| `mono` | Bypasses color probing; bold/underline/reverse-video/text labels without color pairs |
| `terminal` | Opts into terminal default colors when available and basic eight-color roles |
| `compact` | Automatic colors; hides navigation rail; keeps chosen color theme behavior |

| Role | Foreground/background | Emphasis |
|---|---|---|
| Header/Status | `on-surface`/`surface-variant`, `on-surface-variant`/`surface-variant` | bold for title |
| Selected row/tab | `on-primary-container`/`selected`, `on-primary-container`/`primary-container` | bold |
| Focus | `on-secondary`/`focus` | bold, distinct from selection |
| Panel border | `outline`/terminal default | — |
| Primary/secondary/success/warning/error | corresponding semantic role | bold |
| Disabled/muted | `disabled`/`on-surface-variant` | dim or text cue |
| Log critical | light: `on-primary`/`error`; dark: `background`/`error` | bold |

## Capability fallback

1. Truecolor/direct only with guarded ncurses extended color support and
   `COLORS` capacity, or Win32 VT plus `COLORTERM`/`WT_SESSION` hint; fall back
   on initialization failure.
2. 256 colors: nearest xterm 6×6×6 cube or gray ramp.
3. 16 colors: ANSI 0–15 approximations.
4. 8 colors: ANSI 0–7 approximations.
5. Monochrome: reverse, bold, underline, dim and explicit labels.

- `NO_COLOR` non-empty disables color before backend probing; unset or empty
  permits color. `mono` also skips backend probing.
- `contrast` uses explicit high-contrast pairs and text cues; `NO_COLOR`
  suppresses its color while preserving bold/underline/reverse cues.
- Do not redefine terminal palette slots with `init_extended_color`.
- Pair allocation is bounded (`min(COLOR_PAIRS - 1, 63)`); pair failure falls
  back to monochrome attributes and clears default-color state.
- `use_default_colors()` failure uses explicit black/white pairs selected from
  the background hint. Default colors are used only when the background is
  known or the `terminal` preference explicitly opts in.

## Text marks and optional clients

- `assets/branding/terminal/{ascii-logo,unicode-logo,compact-ascii,compact-unicode}.txt`
  are optional plain-text marks; ASCII fallback is mandatory.
- `tui/Branding.h` embeds literals matching those files without the final
  newline; the TUI About/identity panel renders them with width/layout
  fallback, and `tests/test-tui-terminal.cpp` asserts the exact literals,
  dimensions and no-control/ASCII constraints.
- Terminal identity is live-text `OpenI2Pd` (exact product display name); no
  bitmap logo or external font. Technical executable/protocol names remain
  unchanged; supplied canonical vector wordmark/logo artwork and
  `logo-original.png` stay unchanged; SVG accessible titles and terminal
  live-text marks use `OpenI2Pd`; never global-replace lowercase `openi2pd`.
- Optional `i2pd-irc` uses `tui/Theme.h` with default `auto` initialization
  (honoring `NO_COLOR`) plus shared terminal/input profiles. Optional
  `i2pd-mail` uses shared terminal/input capabilities but its `UiScreen`
  renderer applies direct bold/reverse text markers without the full
  `Theme`/contrast/`NO_COLOR` palette fallback. Do not describe both clients
  as sharing full theme fallback.
- FreeDOS future front end: ASCII text only, 80×25/monochrome-safe, no Unicode/
  truecolor/bitmap/mouse requirements, no validated visual adaptation.

## Manual validation pending

- `TERM=vt100`/monochrome, `xterm` 8-color, `xterm-16color`, `xterm-256color`,
  `xterm-direct`, `NO_COLOR=1`, `COLORFGBG=0;15` and `15;0`, default-color-less
  terminfo.
- Log levels, selection/focus, torrent direction/progress, resize, locales
  (en/es/ru/zh-Hans), grapheme width/truncation, Windows Console Host/Windows
  Terminal and optional client screens (mail text-marker rendering separately
  from IRC `Theme`). Static test preparation is not runtime evidence.

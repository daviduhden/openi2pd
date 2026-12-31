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
| `contrast` | Strong contrast, bold and reverse video; avoid dim |
| `mono` | Bold/underline/reverse-video/text labels without color pairs |
| `terminal` | Terminal default colors and basic eight-color roles where supported |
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

- `NO_COLOR` (non-empty) disables color.
- Do not redefine terminal palette slots with `init_extended_color`.
- Pair allocation is bounded (`min(COLOR_PAIRS - 1, 63)`); pair failure falls
  back to monochrome attributes.
- `use_default_colors()` failure uses explicit black/white pairs selected from
  the background hint.

## Text marks and optional clients

- `assets/branding/terminal/{ascii-logo,unicode-logo,compact-ascii,compact-unicode}.txt`
  are optional plain-text marks; ASCII fallback is mandatory.
- Terminal identity is lowercase `openi2pd`; no bitmap logo or external font.
- Optional `i2pd-mail`/`i2pd-irc` share terminal abstraction, key profiles and
  fallback behavior.
- FreeDOS future front end: ASCII text only, 80×25/monochrome-safe, no Unicode/
  truecolor/bitmap/mouse requirements, no validated visual adaptation.

## Manual validation pending

- `TERM=vt100`/monochrome, `xterm` 8-color, `xterm-16color`, `xterm-256color`,
  `xterm-direct`, `NO_COLOR=1`, `COLORFGBG=0;15` and `15;0`, default-color-less
  terminfo.
- Log levels, selection/focus, torrent direction/progress, resize, locales
  (en/es/ru/zh-Hans), grapheme width/truncation, Windows Console Host/Windows
  Terminal and optional client screens.

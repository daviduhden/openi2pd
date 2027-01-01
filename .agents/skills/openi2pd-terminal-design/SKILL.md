---
name: openi2pd-terminal-design
description: Use when changing openi2pd terminal presentation rules, TUI theme roles, NO_COLOR or color-depth fallback, ASCII/Unicode text marks, monochrome or contrast cues, or optional client terminal identity, excluding local IPC protocol and credential mechanics.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd terminal design

The terminal live-text identity is `OpenI2Pd` (the exact product display
name; terminal marks are live text and use `OpenI2Pd`), rendered with semantic
roles and text cues. Optional plain-text marks live in
`assets/branding/terminal/` (`ascii-logo.txt`, `unicode-logo.txt`,
`compact-ascii.txt`, `compact-unicode.txt`). `tui/Branding.h` embeds matching
literals without the canonical files' final newline; the TUI About/identity
panel uses them with ASCII fallback and layout fallback. No bitmap or vector
logo is rendered in a terminal and no external font or icon font is required.
The supplied canonical vector wordmark/logo artwork and `logo-original.png`
remain unchanged; technical executable names (`i2pd-tui`, `i2pd-mail`,
`i2pd-irc`, `i2pd`), protocol/IPC tokens and historical records retain their
existing spelling, and lowercase `openi2pd` is never globally replaced.

## Activate when

Use this skill for TUI theme/color presentation changes, terminal fallback and
`NO_COLOR` behavior, monochrome/contrast/text cues, optional text-mark usage,
and terminal identity for `i2pd-tui`, `i2pd-mail`, `i2pd-irc` or a future
FreeDOS remote front end. Use `openi2pd-tui` for protocol/IPC/admin behavior,
`openi2pd-i18n` for translations and `openi2pd-portability` for experimental
platform boundaries.

Read [`../../../AGENTS.md`](../../../AGENTS.md) and
[`../openi2pd-tui/SKILL.md`](../openi2pd-tui/SKILL.md) first. Follow
[`AGENTS.md#permanent-autonomous-development-policy`](../../../AGENTS.md#permanent-autonomous-development-policy);
launch several read-only specialists and never run compilers, ncurses probes,
tests, scripts, validators or the local compiler `-fsyntax-only`.

## Inspect first

- `tui/Theme.h`, `tui/Branding.h`, `tui/Terminal.h`, `tui/TerminalUnix.cpp`,
  `tui/TerminalWin32.cpp`, `tui/TerminalText.h`, `tui/main.cpp`,
  `tui/Preferences.h`, `irc/main.cpp` (uses `Theme` with default `auto` init),
  `mail/UiScreen.h` and `mail/main.cpp` (direct terminal bold/reverse text
  markers, not the full `Theme` abstraction) and their shared terminal
  consumers under `applications/`.
- `assets/branding/colors.md`, `assets/branding/design-tokens.json`,
  `assets/branding/terminal/*.txt`.
- `docs/user-guide/tui/themes.md`, `docs/user-guide/tui/accessibility.md`,
  `docs/user-guide/tui/terminal-compatibility.md`, `docs/tui-ipc.md`
  (`#theme-and-terminal-capabilities`), `docs/TUI-WINDOWS.md`.
- `docs/design/BRAND-GUIDELINES.md#terminal-and-tui-rules`,
  `docs/design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities` and
  `docs/experimental/freedos-remote-client.md`.
- `tests/test-tui-terminal.cpp`, `tests/test-tui-workspace.cpp` and current
  pending validation notes.

## Reference sources

- [`references/terminal-design.md`](references/terminal-design.md) — role,
  fallback, text-mark and validation checklist.
- [`../../../docs/design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities`](../../../docs/design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities)
  — design-system terminal rules.
- [`../../../docs/user-guide/tui/themes.md`](../../../docs/user-guide/tui/themes.md)
  — user-facing themes and layout guidance.
- [`../../../docs/tui-ipc.md#theme-and-terminal-capabilities`](../../../docs/tui-ipc.md#theme-and-terminal-capabilities)
  — authoritative role and capability table.

## Reconnaissance

Apply the preflight with several read-only specialists and inspect:

1. semantic role resolution, light/dark selection and explicit bar/selection
   pairs;
2. capability detection and fallback order (truecolor, 256, 16, 8, mono) on
   Unix and Windows;
3. `NO_COLOR`, monochrome/contrast cues, `COLORFGBG` heuristic and pair limits;
4. optional text marks and ASCII/Unicode width/rendering behavior;
5. optional client terminal usage: IRC uses `Theme`/input profiles; mail uses
   shared terminal/input capabilities and text markers without the full
   `Theme`/contrast/`NO_COLOR` palette fallback; FreeDOS ASCII constraints;
6. docs/tests claims versus actual runtime evidence.

Do not let specialists run compilers, ncurses/TUI binaries, tests, scripts,
validators or `-fsyntax-only`.

## Parallel implementation

- Split `Theme.h`, platform terminal adapters, docs/presentation tests and
  optional-client callers by disjoint files; `tui/Terminal.h` and
  `libi2pd/TuiProtocol.h` are shared interfaces requiring coordinator review.
- Terminal color/fallback behavior stays in `Theme.h`/terminal adapters; views
  request semantic roles only. Do not add a second terminal backend/PDCurses.
- Branding/text-mark changes coordinate with `openi2pd-branding` and
  `openi2pd-design-system`; keep canonical text files mirrored via the
  authorized sync workflow.
- Report tracking proposals to the coordinator; do not edit tracking files.

## Conventions

- Use semantic roles from `tui/Theme.h`/`colors.md`, never raw `COLOR_*`,
  hardcoded brand hex or ad-hoc escape sequences in view code. `Focus` and
  `Selection` are distinct roles (`Focus` = `focus`/`on-secondary`); status
  aliases map to base roles.
- Preserve fallback order: direct/truecolor only when guarded ncurses/terminal
  support and a truecolor hint exist, then nearest 256-color xterm entry, 16,
  8 and monochrome; failed direct pair setup falls back safely. Do not redefine
  terminal palette slots with `init_extended_color`.
- A non-empty `NO_COLOR` disables color before backend probing; unset or empty
  permits color. `mono` also bypasses color probing. `contrast` allocates
  explicit high-contrast pairs with bold, underline and reverse cues and no
  dim attributes; `NO_COLOR` suppresses its color while preserving those text
  cues. `terminal` opts into default terminal colors when
  `use_default_colors()` succeeds; `contrast` never uses default colors.
  Monochrome and contrast modes use bold, underline, reverse video and
  explicit text labels; log levels, errors, warnings, selection, focus,
  progress and transfer direction remain distinguishable without color.
  `COLORFGBG` is a hint; bars/selected rows keep explicit readable pairs.
- The terminal identity is live-text `OpenI2Pd`; optional text files are plain
  ASCII/Unicode marks with ASCII degradation, must not displace status text or
  require Unicode box drawing/mouse graphics. `tui/Branding.h` literal lines
  must stay byte-equivalent to the canonical terminal files with only the
  trailing newline difference. Current visible TUI/About/help/accessibility
  text uses exact `OpenI2Pd`; never global-replace lowercase `openi2pd`
  technical identifiers/commands/paths, keep supplied vector wordmark artwork
  and `logo-original.png` unchanged, and preserve original spelling in
  historical records. Keep prefix/Indic width and grapheme handling in
  `TerminalText.h` intact.
- Optional `i2pd-irc` uses `tui/Theme.h` with default `auto` initialization
  (so `NO_COLOR` applies) and shared terminal/input profiles. Optional
  `i2pd-mail` uses the shared terminal abstraction and input profiles, but its
  `UiScreen` renderer applies bold/reverse directly with text markers and does
  not use the full `Theme`/contrast/`NO_COLOR` palette fallback. Do not claim
  both clients share the complete theme fallback, and do not add per-client
  bitmap logos or separate brand color systems.
- Desktop/TUI screenshots/docs must not include secrets, private data or old
  purple i2pd web-console imagery.
- ReactOS/FreeDOS experimental paths must not acquire truecolor/Unicode/icon
  requirements; FreeDOS text identity is ASCII only and no visual adaptation
  is validated.

## Known issues and decisions

- The current TUI `Theme.h` is header-only and selects light/dark from
  explicit preference or a `COLORFGBG` hint with dark fallback; explicit
  bar/selection pairs prevent a wrong heuristic from making summary rows
  unreadable. `Theme::Init` also accepts a deterministic test backend seam
  (`SystemTerminal` is the production backend).
- The TUI keeps `ThemeRole` status aliases and exact fallback roles documented
  in `docs/tui-ipc.md`; `tui/TerminalUnix.cpp` owns ncurses calls and
  `tui/TerminalWin32.cpp` owns Win32 VT output. Any change must keep this
  separation.
- `tests/test-tui-terminal.cpp` includes expanded prepared static coverage for
  unset/empty/non-empty `NO_COLOR`, `contrast` light/dark polarity and text
  cues, `mono`/`terminal`/`compact`, truecolor/256/16/8/monochrome
  degradation, pair-allocation failure, and exact `Branding.h` literals and
  widths. No live terminal run is claimed.
- Windows 256-color and truecolor selection requires VT output plus the
  documented environment hints (`COLORTERM=truecolor`/`24bit`, or Windows
  Terminal `WT_SESSION`); do not claim direct color from a generic terminal.
- `assets/branding/terminal/*.txt` are canonical text identity resources and
  `tui/Branding.h` mirrors them for the About/identity panel; the TUI keeps
  functional status primary and renders no bitmap/vector logo. Text marks
  must not replace functional content. The `docs/assets/branding/terminal/`
  mirror must be installed by the `*.txt` documentation pattern so packages do
  not contain an empty terminal-mark directory.
- Runtime terminal/compositor behavior is not validated by static inspection;
  record monochrome/8/16/256/truecolor, resize, Windows console and optional
  client checks as pending manual validation. In particular, mail's text-marker
  rendering does not inherit `Theme` contrast/fallback behavior.

## Do not

- Do not emit raw ANSI escape sequences from view code, call ncurses color
  functions outside the Unix adapter, or redefine user palette slots.
- Do not hardcode brand hex values, use color alone for state, or claim
  cross-terminal pixel/glyph equivalence.
- Do not add a second terminal backend, PDCurses, a bitmap/vector terminal logo
  or an external font/icon dependency.
- Do not modify IPC/auth/credential behavior in a presentation task; belonging
  interfaces remain with `openi2pd-tui`/platform owners.
- Do not run compilers, TUI binaries, tests, scripts, validators or
  `-fsyntax-only` locally; no Git writes/commits/push.

## Prepare for CI

- Prepare manual-CI runs of `test-tui-terminal`, `test-tui-workspace`, the
  terminal/workspace checks and docs/branding checks without executing them
  locally.
- Inspect role tables, `Theme::Init` fallback branches, `Branding.h` literals
  versus canonical terminal files, environment-variable handling, monochrome
  cues, mail/IRC differences, docs links/anchors and test expectations
  statically.
- Record dynamic checks (`TERM` 8/16/256/direct, `NO_COLOR`, `COLORFGBG`,
  Windows VT/Console Host, `i2pd-irc`/`i2pd-mail` screens, resize/locales) as
  pending.

## Tracking

Use the `TUI`/`BRAND`/`DOCS` ownership areas and report proposed rows to the
coordinator; do not edit tracking files directly. Keep static preparation
separate from terminal/device validation.

## References

- [Terminal design checklist](references/terminal-design.md)
- [TUI skill](../openi2pd-tui/SKILL.md)
- [Design system terminal section](../../../docs/design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities)
- [Brand guidelines](../../../docs/design/BRAND-GUIDELINES.md)
- [Global policy](../../../AGENTS.md)

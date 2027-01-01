<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: design system.

Central tokens, roles, component dimensions and platform mappings.
-->

# OpenI2Pd design system

This document maps the canonical brand palette and tokens to native, terminal,
Android, documentation and packaging surfaces. It is a specification for
static source and resource values, not a CSS or JavaScript runtime dependency.
The companion [brand guidelines](BRAND-GUIDELINES.md) and
[iconography](ICONOGRAPHY.md) define identity usage and icon families.

## Canonical token sources

| Layer | Canonical source | Consumers |
|---|---|---|
| Palette and contrast narrative | `assets/branding/colors.md` | Humans, platform owners, documentation |
| Machine-readable palette | `assets/branding/colors/palette.json`, `assets/branding/colors/palette.css` | Generated/static palette consumers and design tooling |
| Design token export | `assets/branding/design-tokens.json` | Cross-platform tokens, role maps, spacing, shape, motion and state definitions |
| Documentation CSS | `docs/stylesheets/brand.css` | MkDocs/Read the Docs theme, self-contained `--oi-*` colour and `--oi-font-*` typography variables |
| Android resources | `android/app/src/main/res/values*/` and vector drawables | Java 25 Material 3 Expressive Views |
| Terminal theme | `tui/Theme.h` and the terminal adapters | ncursesw POSIX and Win32 console/VT |
| Packaging assets | `contrib/artwork/`, `contrib/openi2pd.desktop`, `Win32/openi2pd.ico` | Linux hicolor/desktop and Windows installer |

All numeric color values must resolve to the palette rows in
`assets/branding/colors.md`. `palette.json`, `palette.css` and
`design-tokens.json` must agree with that file; never introduce a platform
literal that is absent from the canonical palette. Where a platform file
approximates a color because the backend has limited capability (8/16-color
ANSI or terminal attributes), document it as an approximation rather than a
brand token.

The documentation mirror `docs/assets/branding/` must remain byte-identical to
`assets/branding/`. Do not edit mirror copies independently. The design system
has no external font, icon font, CDN, JavaScript or network runtime dependency.
The machine-readable colour exports define four theme sets: `light`, `dark`,
`high-contrast` and `oled`.

## Color tokens

### Core logo palette

| Token | Value | Role |
|---|---|---|
| `openi2pd-teal` | `#00B2B4` | Network/tunnel accent, identity mark |
| `openi2pd-blue` | `#078DE4` | Interactive/action accent |
| `openi2pd-navy` | `#162737` | Primary text, dark surfaces |
| `openi2pd-white` | `#FFFFFF` | Node highlights, contrast |

The normalized teal and blue are graphic accents. They do not meet 4.5:1 text
contrast on white. Use the semantic roles below for text, icons and controls.

### Semantic roles — light theme

| Token | Value | Role |
|---|---|---|
| `primary` | `#007C7A` | Primary actions, selected controls, links |
| `on-primary` | `#FFFFFF` | Content on primary |
| `primary-container` | `#C8F5F2` | Filled selected states |
| `on-primary-container` | `#003735` | Content on primary container |
| `secondary` | `#0067B1` | Secondary actions and focus |
| `on-secondary` | `#FFFFFF` | Content on secondary |
| `secondary-container` | `#D3E9FF` | Secondary filled states |
| `on-secondary-container` | `#002F4F` | Content on secondary container |
| `tertiary` | `#162737` | Strong text, headers, dark surfaces |
| `on-tertiary` | `#FFFFFF` | Content on tertiary |
| `tertiary-container` | `#DCE7EF` | Neutral containers |
| `on-tertiary-container` | `#162737` | Content on neutral containers |
| `background` | `#F7FAFC` | App background |
| `surface` | `#FFFFFF` | Cards, sheets, dialogs |
| `on-background` | `#162737` | Text on background |
| `on-surface` | `#162737` | Primary text |
| `surface-variant` | `#DCE7EF` | Dividers, inactive fills |
| `on-surface-variant` | `#3F5263` | Secondary text |
| `outline` | `#5C6E7E` | Borders and outlines |
| `outline-variant` | `#DCE7EF` | Decorative dividers, inactive fills |
| `selected` | `#D6F4F1` | Selected rows and tabs |
| `focus` | `#0067B1` | Keyboard/accessibility focus |
| `disabled` | `#A7B5C0` | Disabled content |
| `error` | `#B3261E` | Errors |
| `on-error` | `#FFFFFF` | Content on error |
| `error-container` | `#FFDAD6` | Error containers |
| `on-error-container` | `#410002` | Content on error containers |
| `warning` | `#8A5A00` | Warnings |
| `success` | `#1E6B45` | Success/connected state |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#007C7A` | Download chart series |
| `chart-upload` | `#0067B1` | Upload chart series |
| `chart-grid` | `#DCE7EF` | Chart grid lines |
| `surface-container` | `#DCE7EF` | Mid container alias of `surface-variant` |
| `surface-container-lowest` | `#FFFFFF` | Lowest container |
| `surface-container-low` | `#FFFFFF` | Low container |
| `surface-container-high` | `#DCE7EF` | High container |
| `surface-container-highest` | `#DCE7EF` | Highest container |

### Semantic roles — dark theme

| Token | Value | Role |
|---|---|---|
| `primary` | `#59D8D4` | Primary actions, selected controls |
| `on-primary` | `#003735` | Content on primary |
| `primary-container` | `#00504E` | Filled selected states |
| `on-primary-container` | `#C8F5F2` | Content on primary container |
| `secondary` | `#7CC7FF` | Secondary actions and focus |
| `on-secondary` | `#002F4F` | Content on secondary |
| `secondary-container` | `#004A73` | Secondary filled states |
| `on-secondary-container` | `#D3E9FF` | Content on secondary container |
| `tertiary` | `#B7C7D6` | Strong secondary text |
| `on-tertiary` | `#1B2B3A` | Content on tertiary |
| `tertiary-container` | `#273746` | Neutral containers |
| `on-tertiary-container` | `#DCE7EF` | Content on neutral containers |
| `background` | `#0B141C` | App background |
| `surface` | `#101C26` | Cards, sheets, dialogs |
| `on-background` | `#E4EDF4` | Text on background |
| `on-surface` | `#E4EDF4` | Primary text |
| `surface-variant` | `#273746` | Dividers, inactive fills |
| `on-surface-variant` | `#C3D1DC` | Secondary text |
| `outline` | `#91A2B1` | Borders and outlines |
| `outline-variant` | `#273746` | Decorative dividers, inactive fills |
| `selected` | `#123B3A` | Selected rows and tabs |
| `focus` | `#7CC7FF` | Keyboard/accessibility focus |
| `disabled` | `#4A5A69` | Disabled content |
| `error` | `#FFB4AB` | Errors |
| `on-error` | `#690005` | Content on error |
| `error-container` | `#93000A` | Error containers |
| `on-error-container` | `#FFDAD6` | Content on error containers |
| `warning` | `#FFD48A` | Warnings |
| `success` | `#7ADFA0` | Success/connected state |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#59D8D4` | Download chart series |
| `chart-upload` | `#7CC7FF` | Upload chart series |
| `chart-grid` | `#273746` | Chart grid lines |
| `surface-container` | `#273746` | Mid container alias of `surface-variant` |
| `surface-container-lowest` | `#0B141C` | Lowest container |
| `surface-container-low` | `#101C26` | Low container |
| `surface-container-high` | `#273746` | High container |
| `surface-container-highest` | `#273746` | Highest container |

### Theme variant tokens

`colors.md`, `colors/palette.json`, `colors/palette.css` and
`design-tokens.json` provide the same complete semantic role set under the
four theme keys `light`, `dark`, `high-contrast` and `oled`. The canonical
tables in `assets/branding/colors.md` carry the exact values. `palette.css`
exposes the explicit variant blocks as `:root[data-theme="high-contrast"]` and
`:root[data-theme="oled"]` in addition to the light `:root` and
`prefers-color-scheme: dark` sets.

| Theme key | Role differences from the base light/dark sets |
|---|---|
| `light` | Base light palette above. |
| `dark` | Base dark palette above. |
| `high-contrast` | Dark-base Android `HighContrast` overlay mapping: stronger `primary` (`#C8F5F2`), `secondary` (`#D3E9FF`), `tertiary` (`#DCE7EF`), `outline`/`on-surface-variant` (`#E4EDF4`) and `focus` (`#D3E9FF`); low containers and surface collapse to `#0B141C`, while high containers and chart/status roles remain distinct. TUI `contrast` uses terminal white/black slots with bold/underline emphasis. |
| `oled` | Dark palette with pure-black `background`, `surface` and `surface-container-lowest` (`#000000`); raised containers (`#101C26`, `#273746`), outlines and semantic accents remain distinct. |

### Contrast and paired use

Light text pairs recorded in `assets/branding/colors.md` include
`on-surface`/`surface` (15.22:1), `on-surface-variant`/`surface-variant`
(6.43:1), `on-primary`/`primary` (5.04:1), `on-secondary`/`secondary`
(5.87:1), `error`/`surface` (6.54:1), `warning`/`surface` (5.93:1),
`success`/`surface` (6.47:1), `outline`/`surface` (5.27:1) and
`on-surface`/`selected` (13.10:1). Dark pairs include
`on-surface`/`surface` (14.57:1), `on-surface-variant`/`surface-variant`
(7.83:1), `on-primary`/`primary` (7.63:1), `on-secondary`/`secondary`
(7.55:1), `error`/`surface` (10.17:1), `warning`/`surface` (12.36:1),
`success`/`surface` (10.60:1), `outline`/`surface` (6.58:1) and
`on-surface`/`selected` (10.35:1). Disabled roles are inactive-only and
exempt from normal text contrast but must remain visibly distinct.

Design targets are WCAG 2.2 AA: 4.5:1 for normal text and 3:1 for large text,
UI components, focus rings and meaningful graphics. New pairs or custom
surfaces require a calculated check. Do not use `openi2pd-teal` or
`openi2pd-blue` for normal-size text on a light surface.

## Typography

OpenI2Pd uses platform typography with no bundled webfont or runtime font
dependency. The supplied canonical wordmark artwork keeps its existing
lowercase path geometry; do not retype, re-case or redesign it. The `OpenI2Pd`
display-name casing applies to live text, documentation and accessible
metadata such as SVG `<title>` strings.

| Surface | Family and fallback | Notes |
|---|---|---|
| Docs and desktop prose | `system-ui, -apple-system, "Segoe UI", Roboto, "Noto Sans", sans-serif` | Keep all text resizable; no artificial letter-spacing on body text. |
| Code and configuration | `ui-monospace, SFMono-Regular, Menlo, Consolas, "Liberation Mono", monospace` | Use tabular numerals where available for status and metrics. |
| Android | Platform Material typography (Roboto/Noto system fallback) | Honor font scale up to 200%; avoid fixed-height text containers. |
| Terminal | User's terminal font | Never assume a glyph width or Unicode repertoire. |
| Brand wordmark | Vector paths in SVG assets | Do not render the wordmark as live text or substitute a font. |

Reference type roles in `design-tokens.json`:

| Role | Size | Weight | Line height | Letter spacing |
|---|---|---|---|---|
| `display` | 32 px | 700 | 1.20 | 0 |
| `headline` | 26 px | 600 | 1.25 | 0 |
| `title` | 20 px | 600 | 1.30 | 0 |
| `body` | 15 px | 400 | 1.50 | 0 |
| `label` | 13 px | 600 | 1.35 | 0.01 em |
| `caption` | 12 px | 400 | 1.40 | 0.01 em |
| `mono` | 13 px | 400 | 1.45 | 0 |

Concrete sizes adapt to the platform (sp, dp, rem or terminal cells). Keep
heading levels hierarchical without skipping levels and never use color alone
to signal emphasis. `docs/stylesheets/brand.css` consumes these roles as
`--oi-font-sans`, `--oi-font-mono`, `--oi-font-size-*`, `--oi-font-weight-*`,
`--oi-line-height-*` and `--oi-letter-spacing-*` custom properties, without
importing any font or remote stylesheet.

## Spacing, dimensions and layout

Use a 4-unit base scale on logical platforms and whole character cells in the
terminal. The token spacing scale is 0 (0), 1 (4), 2 (8), 3 (12), 4 (16),
5 (20), 6 (24), 7 (32), 8 (40), 9 (48) and 10 (64) logical pixels/dp, or an
appropriate whole-cell approximation in the terminal. Touch and click targets
are at least 48 dp on Android where platform guidance applies and never below
the 24 CSS px minimum target for pointer surfaces.

| Element | Canonical dimension |
|---|---|
| Brand symbol | Square vector; clear space of one node diameter (~13% of symbol height) |
| Full lockup minimum | 96 px / 24 mm wide |
| Horizontal lockup minimum | 160 px / 40 mm wide |
| Wordmark minimum | 72 px / 18 mm wide; token `wordmarkViewBox` is `40 872 1176 296` |
| Symbol minimum | 16 px / 5 mm |
| Action/UI icon | 24×24 viewBox; sizes 16, 20, 24, 32, 48 and 64 px |
| Application icon | 64×64 viewBox; sizes 24, 32, 48, 64, 128, 256 and 512 px |
| Focus ring | 2 px width, 2 px offset |
| Border/divider/chart stroke | 1 px hairline/divider; 2 px chart stroke |
| Layout max width | 1280 px |
| Android launcher | Adaptive-icon layers on the canonical plate; 108 dp canvas with the 72 dp safe zone |
| Android notification/tile | Monochrome 24 dp status symbol with transparent padding |
| GitHub social preview | 1280×640 source (`assets/branding/github/social-preview.svg`) |
| README banner | 1280×360 source (`assets/branding/github/banner.svg`) |
| Docs header logo | Light-on-dark horizontal asset or a white contrast plate |

Layouts must reflow at large text sizes, support RTL and long translations,
and avoid depending on fixed widths for translated labels. The terminal
chooses a compact layout on narrow or short windows and keeps all actions
reachable through the command palette and key profiles.

## Shapes, borders and elevation

| Token class | Token values | Use |
|---|---|---|
| Radius none/xs/sm | 0 / 4 / 8 px | Sharp edges, inputs, compact chips |
| Radius md/lg/xl | 12 / 16 / 24 px | Buttons, cards, dialogs, sheets, large containers |
| Radius pill/circle | 9999 px / 50% | Switch tracks, chips, avatars, circular symbols |
| Border widths | 1 px hairline/default, 2 px strong | Dividers, outlines, focus/selected/high contrast |
| Border styles | solid default/focus; dashed disabled | State-specific borders |
| Border role colors | `outline-variant`, `outline`, `focus`, `error` | Default, interactive, focus and error borders |
| Elevation flat (0) | No shadow; tonal surface and outline | Docs, TUI, flat desktop surfaces |
| Elevation raised (1–4) | Card 1, dropdown 2, dialog 3, toast 4 (tonal/native shadow) | Material tonal elevation on Android; native system shadow on Windows |
| Icon stroke | 2 px round caps and joins | Scalable/monochrome icon families |

Brand assets themselves never use gradients, glows, drop shadows, bevels or
outer outlines. Elevation belongs to containers, not to the mark. Token
elevation definitions use translucent container shadows on supporting desktop
surfaces; docs/TUI stay flat and Android uses tonal elevation.

## Motion

Motion is optional and functional. Documentation has no decorative
animation. Terminal views redraw minimally and avoid unnecessary flicker.
Android motion requires animator capability and must stop when the app's
reduce-motion preference or the system animator scale disables it. The motion
token scale is instant 0 ms, fast 100 ms, standard 200 ms, emphasized 300 ms
and slow 500 ms, with standard `cubic-bezier(0.2, 0, 0, 1)`, decelerate
`cubic-bezier(0, 0, 0, 1)` and accelerate `cubic-bezier(0.3, 0, 1, 1)`.
There is no infinite decorative loop; reduced motion disables non-essential
transitions and preserves instant state changes. Indeterminate progress
indicators appear only during published transitions and only when motion is
enabled. Honor WCAG 2.2 2.3.3 and platform reduced-motion settings.

## State model

Each interactive and status role uses a paired foreground/background token and
a non-color cue where needed:

| State | Color roles | Non-color cue |
|---|---|---|
| Default | `on-surface`/`surface` | — |
| Hover/pressed (pointer) | `primary-container` or tonal surface | Cursor/focus feedback |
| Focus | `on-secondary`/`focus` | Visible 2 px ring/outline with offset |
| Selected row/tab | `on-primary-container`/`selected` or `primary-container` | Bold weight or indicator mark |
| Primary action | `on-primary`/`primary` | Label and shape |
| Secondary action | `on-secondary`/`secondary` | Label and outline/tonal treatment |
| Disabled | `disabled` on `surface` | Reduced emphasis; unavailable to input |
| Success/connected | `success` | Text label/icon shape |
| Warning/degraded | `warning` | Text label/icon shape |
| Error/failure | `error`/`error-container` | Text label/icon shape and, in monochrome, underline |
| Information/loading | `information` -> `secondary` | Text label/icon shape |
| Drag | `selected` | Drop indicator and text |

Functional aliases in `design-tokens.json` map status/network/transfer/trust
names (`connecting`, `connected`, `disconnected`, `degraded`, `verified`,
`unverified`, `encrypted`, `download`, `upload`, `information`, `text`,
`text-muted`, `selection`, `accent`) to these base light/dark roles; platform
files may use the alias only through the shared token export, not by adding
new hex values.

Do not use color alone to distinguish selected, focused, error, warning or
success states. Disabled content must not be the only way to learn a
constraint; explain the requirement in text.

## Role mapping to Android Material 3 Expressive

Android uses Java 25 and Material 3 Expressive Views. Map the canonical roles
to Material color attributes in the theme resources rather than duplicating
hex values in layouts.

| Material role/attribute | Canonical role | Notes |
|---|---|---|
| `colorPrimary` / `colorOnPrimary` | `primary` / `on-primary` | Brand accent for controls and selected states |
| `colorPrimaryContainer` / `colorOnPrimaryContainer` | `primary-container` / `on-primary-container` | Tonal selected/filled surfaces |
| `colorSecondary` / `colorOnSecondary` | `secondary` / `on-secondary` | Secondary actions and focus |
| `colorSecondaryContainer` / `colorOnSecondaryContainer` | `secondary-container` / `on-secondary-container` | Secondary tonal surfaces |
| `colorTertiary` / `colorOnTertiary` | `tertiary` / `on-tertiary` | Strong neutral/header content |
| `colorSurface`, `colorBackground` and `onSurface`/`onBackground` | `surface`, `background`, `on-surface`/`on-background` | Sheets, cards, screens |
| `colorSurfaceVariant` / `colorOnSurfaceVariant` | `surface-variant` / `on-surface-variant` | Dividers, secondary text, inactive fills |
| `colorOutline` / `colorOutlineVariant` | `outline` / `outline-variant` | Borders and decorative dividers |
| `colorError` / `colorOnError` | `error` / `on-error` | Errors and destructive confirmation |
| `colorSecondary` focus treatment | `focus` | Keyboard/D-pad/TalkBack focus; 3:1 contrast |
| `colorSurfaceContainer*` | `surface-container-*` | Tonal elevation/containers |
| `colorPrimary` selection | `selected` / `primary-container` | Selected rows/tabs and filters |

Appearance rules:

- Support system, light, dark and OLED black using the canonical `light`,
  `dark` and `oled` theme sets. OLED uses pure black backgrounds while
  keeping raised containers and outlines distinct.
- High contrast is a user-selectable palette using the canonical
  `high-contrast` theme set with stronger outlines and text, and takes
  precedence over optional dynamic color.
- Dynamic color, where the Android version supports it, may derive
  surrounding containers from the wallpaper but must retain the brand accent
  identity and must not weaken text, control, icon or focus contrast. It is
  optional and never a requirement for brand correctness.
- Adaptive icons, monochrome/themed icons, notification icons, Quick Settings
  tile icons, the splash screen and the About screen use assets derived from
  `assets/branding/`; static shortcut labels are localized and use existing
  theme-tinted Material-style destination vectors with `OPEN_*` actions routed
  by `MainActivity` (see
  [iconography](ICONOGRAPHY.md#platform-mapping)). No home-screen app widget
  exists.
- Track the launcher background, foreground and monochrome layers as distinct
  resources. Do not add legacy PNG mipmap fallbacks when the project minimum
  API and material guidance exclude them.
- Motion follows the app preference and system animator scale; the live
  charts and status indicators have static/text alternatives.

## TUI themes and terminal capabilities

`tui/Theme.h` resolves semantic roles through `tui/Terminal.h` and the
platform adapters. Views request roles, never raw `COLOR_*` constants or brand
hex values. The role table is documented in `docs/tui-ipc.md` and the
user-facing theme guide in `docs/user-guide/tui/themes.md`.

| TUI theme | Behavior |
|---|---|
| `auto` | Chooses light/dark from the terminal background hint (`COLORFGBG`, final index); falls back to dark with explicit pairs. |
| `dark` / `light` | Uses the canonical dark/light semantic roles with explicit bar/selection pairs. |
| `contrast` | Uses explicit high-contrast light/dark color pairs plus bold/underline/reverse cues; avoids dim text. `NO_COLOR` keeps those text cues and disables color. |
| `mono` | Uses bold, underline, reverse video and text labels with no color pairs; never reports default colors as installed. |
| `terminal` | Explicitly selects terminal default colors and basic eight-color roles even without `COLORFGBG` where supported. |
| `compact` | Automatic colors with navigation rail suppressed; does not change the color theme. |

Capability fallback:

| Capability | Rendering strategy |
|---|---|
| Truecolor / direct color | RGB pairs through guarded ncurses extended pairs or Win32 VT when advertised; falls back to 256/16/8/mono on failure. |
| 256 colors | Nearest xterm 6×6×6 cube or gray-ramp entry. |
| 16 colors | Standard ANSI 0–15 approximations. |
| 8 colors | Standard ANSI 0–7 approximations. |
| Monochrome | Bold, underline, reverse-video, dim and explicit text labels. |

`NO_COLOR` (any non-empty value) disables color regardless of the selected
theme. Do not redefine terminal palette slots with `init_extended_color`.
Errors, warnings, focus, selection, download/upload direction and log levels
must remain distinguishable in monochrome and 8-color modes. Reserved
monochrome attributes and text labels are part of the contract, not an
optional fallback.

Optional `i2pd-mail` and `i2pd-irc` clients share the terminal abstraction,
key profiles and fallback order. A separate terminal color scheme is not
introduced for each client. The terminal identity is live text `OpenI2Pd`
(visible labels `OpenI2Pd Mail` and `OpenI2Pd IRC` for the optional clients);
text marks under `assets/branding/terminal/` use `OpenI2Pd` and must degrade
to compact ASCII and never replace status content.

## Desktop, packaging and documentation surfaces

- **Linux desktop:** `contrib/openi2pd.desktop` keeps `Icon=openi2pd` and
  `Exec=i2pd-tui` technical identifiers; translated `Name` and `Comment`
  labels use `OpenI2Pd` with technical names `i2pd-tui` and `openi2pd`
  preserved where they are identifiers. Packages install `openi2pd.svg` (from
  `symbol.svg`) and the 256 px hicolor derivative.
- **Windows:** `Win32/openi2pd.ico` supplies shell, executable and installer
  icons derived from the symbol. Start menu labels use `OpenI2Pd`,
  `OpenI2Pd TUI`, `OpenI2Pd Mail`, `OpenI2Pd IRC`, `OpenI2Pd Manual` and
  `Readme`; the installer directory `Open I2Pd` and `setup_open-i2pd_v...`
  prefix remain frozen. Windows PE `ProductName`, `CompanyName` and
  `FileDescription` resources, installer app name, publisher, group and
  localized hints use `OpenI2Pd`.
- **Packaging:** install the canonical icon names and license/NOTICE files;
  do not rename binaries, units or `/etc/i2pd` paths for branding. Refer to
  `docs/packaging/README.md` for preserved identifiers.
- **Documentation CSS:** `docs/stylesheets/brand.css` is a static,
  self-contained stylesheet using `--oi-*` colour and `--oi-font-*` typography
  custom properties derived from the canonical palette and type roles. It
  supports `prefers-color-scheme: dark`, uses the documented
  surface/text/focus/error roles and adds no external font, CDN, `@import` or
  script dependency. It may add a white contrast plate for lockups on
  arbitrary surfaces, using a canonical palette variable rather than an
  unregistered literal.
- **MkDocs:** the theme logo on the navy sidebar is the light-on-dark asset
  (`assets/branding/logo-horizontal-light.svg`) or a canonical light plate;
  never the normal dark-wordmark lockup directly on navy. The favicon comes
  from the canonical symbol-derived icon.
- **GitHub:** README uses the banner or horizontal lockup with alt text using
  `OpenI2Pd`. Social preview source remains the canonical vector
  `assets/branding/github/social-preview.svg` (1280×640); authorized manual CI
  renders it into a downloadable `github-social-preview` artifact, and no
  local rasterizer is permitted. No remote badges, counters, tracking pixels
  or animations.
- **Inherited media:** old upstream tutorial screenshots are not current
  brand examples; see `docs/REBRANDING.md`. Screenshots must be sanitized and
  must not show private keys, identities, local paths or credentials.

## Experimental resources

ReactOS and FreeDOS remain non-validated experimental boundaries. Do not
create release icons, store art or color requirements for them. A future
FreeDOS remote client is plain-text ASCII only: use the `OpenI2Pd` display
name and, if desired, `assets/branding/terminal/compact-ascii.txt`. It must
not require Unicode box drawing, ANSI/truecolor, bitmap logos or mouse
graphics, and it must preserve UTF-8 data on the gateway separately from its
ASCII display. No FreeDOS visual adaptation is validated.

## Validation expectations

Static checks cover source/token consistency, expanded asset inventory and
recursive mirror equality, SVG vector/security constraints, alias and pinned
digest checks, palette/design-token JSON and CSS literals, platform palette
literals and localized launcher strings (including exact `OpenI2Pd` visible
labels and frozen identifiers). They do not render assets or prove runtime
appearance. Prepare and run the relevant checks only in authorized manual CI;
verify contrast, theme switching, monochrome/8/16/256/truecolor terminals,
Android adaptive/monochrome icons and device screens separately. Record source
review, prepared tests and visual/device validation as distinct states.

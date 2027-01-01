<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: colors.

Documents project documentation.

-->

# Colors

The canonical numeric palette and all semantic `light`, `dark`,
`high-contrast` and `oled` roles live in
[`assets/branding/colors.md`](../assets/branding/colors.md), with
machine-readable exports in
`assets/branding/colors/palette.json`,
`assets/branding/colors/palette.css` and
`assets/branding/design-tokens.json`. The copies under
`docs/assets/branding/` are the byte-identical documentation mirror. Platform
files consume the semantic tokens; they must not introduce independent brand
hex values.

The [design system](../design/DESIGN-SYSTEM.md#color-tokens) maps the palette
to Android Material 3 Expressive roles, the TUI theme roles, documentation CSS
and packaging.

## Core logo colors

| Name | Value | Role |
|---|---|---|
| OpenI2Pd teal (`openi2pd-teal`) | `#00B2B4` | Network/tunnel accent |
| OpenI2Pd blue (`openi2pd-blue`) | `#078DE4` | Interactive/action accent |
| OpenI2Pd navy (`openi2pd-navy`) | `#162737` | Text and dark surfaces |
| OpenI2Pd white (`openi2pd-white`) | `#FFFFFF` | Node highlights and light surfaces |

The normalized teal and blue are graphic accents and do not record literal
pixel samples from the supplied reference artwork. Do not use them as
normal-size text on white; use the semantic `primary`/`secondary` tokens from
the canonical file. That file also records the light/dark/high-contrast/OLED
error, warning, success, selection, focus, disabled and surface roles, 3:1
non-text guidance, contrast ratios and the machine-readable token exports.

## Contrast and accessibility

Target WCAG 2.2 AA contrast: 4.5:1 for normal text and 3:1 for large text, UI
components, focus indicators and meaningful graphics. The canonical file
includes verified light/dark pairs. New foreground/background pairs require
their own calculation. Never use color alone to signal state: pair it with
text labels, weight, shape, underline or another non-color cue, especially in
monochrome, high-contrast and 8/16-color terminal modes.

## Theme rules

- **Light/dark:** use the corresponding semantic role set; do not invert
  logo artwork automatically.
- **OLED black (Android):** use the explicit `oled` theme set; pure black
  applies to `background`, `surface` and `surface-container-lowest` while
  raised containers and outlines remain distinct and brand accents/text remain
  readable.
- **High contrast:** use the explicit `high-contrast` theme set with stronger
  text, controls and outlines; it takes precedence over optional dynamic color
  and matches the Android `HighContrast` overlay and TUI `contrast` policy.
- **Dynamic color (Android):** optional container/color derivation may retain
  the brand accent identity where supported, but must not weaken contrast,
  focus visibility or legibility. It is not required for correctness.
- **TUI/terminal:** resolve semantic roles through `tui/Theme.h`; support
  truecolor, 256, 16, 8 and monochrome fallback. A non-empty `NO_COLOR`
  disables color. ANSI approximations are not exact brand hex values.
- **Experimental ReactOS/FreeDOS:** do not require color, ANSI or truecolor.
  FreeDOS text identity is ASCII-only and has no validated visual adaptation.

## Platform mappings

| Platform | File |
|---|---|
| Android light theme | `android/app/src/main/res/values/colors.xml` |
| Android dark theme | `android/app/src/main/res/values-night/colors.xml` |
| Android launcher/vector marks | `android/app/src/main/res/drawable/ic_logo*.xml`, `ic_launcher_*.xml` |
| ncurses TUI | `tui/Theme.h` |
| Documentation CSS | `docs/stylesheets/brand.css` |
| Documentation active sidebar logo and retained header/favicon | MkDocs sidebar: `assets/branding/logo-horizontal-light.svg`; retained `docs/img/logo.png` (512×512 derived header raster), `docs/img/favicon.ico` |
| Windows executable/installer and optional-client icon resources | `Win32/openi2pd.ico`, `Win32/Resource.rc`, `Win32/Resource.rc2`, `Win32/ResourceTui.rc2`, `Win32/ResourceMail.rc2`, `Win32/ResourceIrc.rc2` |
| Desktop/packaging icons | `assets/branding/symbol.svg` (installed as `openi2pd.svg`), `contrib/artwork/openi2pd-256.png`; `contrib/artwork/open-i2pd-icon.svg` is a legacy byte-identical alias only |
| Application icon family | `assets/branding/icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` |
| Semantic UI icon set | `assets/branding/icons/scalable/*.svg`, `assets/branding/icons/monochrome/*.svg` |
| Machine-readable palette/design tokens | `assets/branding/colors/palette.json`, `assets/branding/colors/palette.css`, `assets/branding/design-tokens.json` |
| GitHub artwork sources | `assets/branding/github/social-preview.svg`, `assets/branding/github/banner.svg` |
| HTTP proxy information page | `libi2pd_client/HTTPProxy.cpp` |

`tools/scripts/validate-branding.pl` parses
`colors/palette.json`, `colors/palette.css` and `design-tokens.json` for the
required light, dark, high-contrast and OLED semantic roles and token groups,
checks CSS hex literals in `docs/stylesheets/brand.css` and `palette.css`, and
checks palette declarations
and brand-vector fills in the listed platform source files against the
canonical palette, rejecting values not listed in `colors.md`. The check is
static: binary icons are checked for existence and pinned dimensions, not
per-pixel colors, and rendering, on-device contrast and visual quality remain
manual checks. See [asset inventory and validation](assets.md#static-validation).

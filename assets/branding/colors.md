<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: colors.

Documents project documentation.

-->

# OpenI2Pd color tokens

This file is the canonical color source for OpenI2Pd. Platform files must
reference these values rather than introducing independent brand hex codes.

## Core logo palette

| Token | Value | Role |
|---|---|---|
| `openi2pd-teal` | `#00B2B4` | Network/tunnel accent, identity mark |
| `openi2pd-blue` | `#078DE4` | Interactive/action accent |
| `openi2pd-navy` | `#162737` | Primary text, dark surfaces |
| `openi2pd-white` | `#FFFFFF` | Node highlights, contrast |

The four canonical core values above are normalized six-digit uppercase sRGB
tokens derived from the supplied reference artwork and locked into the SVG
masters. They are not per-pixel extractions performed at validation time; the
reference `logo-original.png` is retained unchanged (SHA-256
`9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f`). The teal
and blue are graphic accents: they do **not** meet 4.5:1 contrast on white for
normal text. Use the derived semantic tokens below for text and controls.

## Semantic tokens — light theme

| Token | Value | Use |
|---|---|---|
| `primary` | `#007C7A` | Primary actions, selected controls, links |
| `on-primary` | `#FFFFFF` | Text/icons on primary |
| `primary-container` | `#C8F5F2` | Filled selected states |
| `on-primary-container` | `#003735` | Content on primary container |
| `secondary` | `#0067B1` | Secondary actions and focus |
| `on-secondary` | `#FFFFFF` | Text/icons on secondary |
| `secondary-container` | `#D3E9FF` | Secondary filled states |
| `on-secondary-container` | `#002F4F` | Content on secondary container |
| `tertiary` | `#162737` | Strong text, headers, dark surfaces |
| `on-tertiary` | `#FFFFFF` | Content on tertiary |
| `tertiary-container` | `#DCE7EF` | Neutral containers |
| `on-tertiary-container` | `#162737` | Content on neutral containers |
| `on-background` | `#162737` | Text on background |
| `outline-variant` | `#DCE7EF` | Decorative dividers, inactive fills |
| `on-error` | `#FFFFFF` | Content on error |
| `error-container` | `#FFDAD6` | Error containers (Material default) |
| `on-error-container` | `#410002` | Content on error containers |
| `surface-container-lowest` | `#FFFFFF` | Lowest container |
| `surface-container-low` | `#FFFFFF` | Low container |
| `surface-container-high` | `#DCE7EF` | High container |
| `surface-container-highest` | `#DCE7EF` | Highest container |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#007C7A` | Download chart series |
| `chart-upload` | `#0067B1` | Upload chart series |
| `chart-grid` | `#DCE7EF` | Chart grid lines |
| `background` | `#F7FAFC` | App background |
| `surface` | `#FFFFFF` | Cards, sheets, dialogs |
| `on-surface` | `#162737` | Primary text |
| `surface-variant` | `#DCE7EF` | Dividers, inactive fills |
| `on-surface-variant` | `#3F5263` | Secondary text |
| `outline` | `#5C6E7E` | Borders and outlines |
| `selected` | `#D6F4F1` | Selected rows/tabs |
| `focus` | `#0067B1` | Keyboard/accessibility focus |
| `disabled` | `#A7B5C0` | Disabled content |
| `error` | `#B3261E` | Errors |
| `warning` | `#8A5A00` | Warnings |
| `success` | `#1E6B45` | Success/connected state |

## Semantic aliases — light theme

These names expose the functional roles used by palette.json, palette.css,
design-tokens.json and the iconography metadata. They reuse existing canonical
values and introduce no new hex codes.

| Token | Value | Use |
|---|---|---|
| `accent` | `#007C7A` | Functional accent alias of primary |
| `text` | `#162737` | Primary text alias of on-surface |
| `text-muted` | `#3F5263` | Secondary text alias of on-surface-variant |
| `surface-container` | `#DCE7EF` | Mid container alias of surface-variant |
| `selection` | `#D6F4F1` | Selected state alias of selected |
| `information` | `#0067B1` | Informational status alias of secondary |
| `upload` | `#0067B1` | Upload status/series alias of chart-upload |
| `download` | `#007C7A` | Download status/series alias of chart-download |
| `connecting` | `#8A5A00` | Connecting/in-progress state alias of warning |
| `connected` | `#1E6B45` | Connected state alias of success |
| `disconnected` | `#5C6E7E` | Disconnected/inactive state alias of outline |
| `degraded` | `#8A5A00` | Degraded/caution state alias of warning |
| `verified` | `#1E6B45` | Verified status alias of success |
| `encrypted` | `#007C7A` | Encrypted/secure status alias of primary |
| `unverified` | `#B3261E` | Unverified/error status alias of error |

## Semantic tokens — dark theme

| Token | Value | Use |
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
| `on-background` | `#E4EDF4` | Text on background |
| `outline-variant` | `#273746` | Decorative dividers, inactive fills |
| `on-error` | `#690005` | Content on error |
| `error-container` | `#93000A` | Error containers (Material default) |
| `on-error-container` | `#FFDAD6` | Content on error containers |
| `surface-container-lowest` | `#0B141C` | Lowest container |
| `surface-container-low` | `#101C26` | Low container |
| `surface-container-high` | `#273746` | High container |
| `surface-container-highest` | `#273746` | Highest container |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#59D8D4` | Download chart series |
| `chart-upload` | `#7CC7FF` | Upload chart series |
| `chart-grid` | `#273746` | Chart grid lines |
| `background` | `#0B141C` | App background |
| `surface` | `#101C26` | Cards, sheets, dialogs |
| `on-surface` | `#E4EDF4` | Primary text |
| `surface-variant` | `#273746` | Dividers, inactive fills |
| `on-surface-variant` | `#C3D1DC` | Secondary text |
| `outline` | `#91A2B1` | Borders and outlines |
| `selected` | `#123B3A` | Selected rows/tabs |
| `focus` | `#7CC7FF` | Keyboard/accessibility focus |
| `disabled` | `#4A5A69` | Disabled content |
| `error` | `#FFB4AB` | Errors |
| `warning` | `#FFD48A` | Warnings |
| `success` | `#7ADFA0` | Success/connected state |

## Semantic aliases — dark theme

| Token | Value | Use |
|---|---|---|
| `accent` | `#59D8D4` | Functional accent alias of primary |
| `text` | `#E4EDF4` | Primary text alias of on-surface |
| `text-muted` | `#C3D1DC` | Secondary text alias of on-surface-variant |
| `surface-container` | `#273746` | Mid container alias of surface-variant |
| `selection` | `#123B3A` | Selected state alias of selected |
| `information` | `#7CC7FF` | Informational status alias of secondary |
| `upload` | `#7CC7FF` | Upload status/series alias of chart-upload |
| `download` | `#59D8D4` | Download status/series alias of chart-download |
| `connecting` | `#FFD48A` | Connecting/in-progress state alias of warning |
| `connected` | `#7ADFA0` | Connected state alias of success |
| `disconnected` | `#91A2B1` | Disconnected/inactive state alias of outline |
| `degraded` | `#FFD48A` | Degraded/caution state alias of warning |
| `verified` | `#7ADFA0` | Verified status alias of success |
| `encrypted` | `#59D8D4` | Encrypted/secure status alias of primary |
| `unverified` | `#FFB4AB` | Unverified/error status alias of error |

## Theme token sets

The machine-readable palette and design tokens provide four explicit theme
sets: `light`, `dark`, `high-contrast` and `oled`. Platform selectors must use
one of these sets rather than inventing a fifth theme. `docs/stylesheets/brand.css`
consumes the light and dark sets through `prefers-color-scheme` and records the
same canonical typography tokens.

### Semantic tokens — high-contrast theme

The `high-contrast` set records the stronger dark-base roles used by the
Android `ThemeOverlay.OpenI2Pd.HighContrast` overlay. It promotes
`on-*-container`/`on-surface`/`on-background` foregrounds, maps activated and
focused controls to the stronger primary/secondary roles, and collapses
low-elevation surfaces onto the darkest container while keeping high
containers and outlines distinct. On a light base the overlay resolves the
same mapping from the light `on-*-container` values; the TUI `contrast` theme
uses terminal white/black slots with bold and underline attributes rather than
introducing new hex literals.

| Token | Value | Use |
|---|---|---|
| `primary` | `#C8F5F2` | Strong primary actions and activated controls |
| `on-primary` | `#101C26` | Content on primary |
| `primary-container` | `#00504E` | Filled selected states |
| `on-primary-container` | `#C8F5F2` | Content on primary container |
| `secondary` | `#D3E9FF` | Strong secondary actions and focus |
| `on-secondary` | `#101C26` | Content on secondary |
| `secondary-container` | `#004A73` | Secondary filled states |
| `on-secondary-container` | `#D3E9FF` | Content on secondary container |
| `tertiary` | `#DCE7EF` | Strong neutral text |
| `on-tertiary` | `#101C26` | Content on tertiary |
| `tertiary-container` | `#273746` | Neutral containers |
| `on-tertiary-container` | `#DCE7EF` | Content on neutral containers |
| `accent` | `#C8F5F2` | Functional accent alias of primary |
| `background` | `#0B141C` | App background |
| `on-background` | `#E4EDF4` | Text on background |
| `surface` | `#0B141C` | Cards, sheets, dialogs |
| `on-surface` | `#E4EDF4` | Primary text |
| `surface-variant` | `#273746` | Dividers, inactive fills |
| `on-surface-variant` | `#E4EDF4` | Stronger secondary text |
| `surface-container` | `#0B141C` | Low-elevation container |
| `surface-container-lowest` | `#0B141C` | Lowest container |
| `surface-container-low` | `#0B141C` | Low container |
| `surface-container-high` | `#273746` | High container |
| `surface-container-highest` | `#273746` | Highest container |
| `outline` | `#E4EDF4` | Strong borders and outlines |
| `outline-variant` | `#91A2B1` | Decorative dividers |
| `text` | `#E4EDF4` | Primary text alias of on-surface |
| `text-muted` | `#E4EDF4` | Secondary text alias of on-surface-variant |
| `focus` | `#D3E9FF` | Keyboard/accessibility focus |
| `selected` | `#123B3A` | Selected rows/tabs |
| `selection` | `#123B3A` | Selected state alias of selected |
| `disabled` | `#4A5A69` | Disabled content |
| `success` | `#7ADFA0` | Success/connected state |
| `warning` | `#FFD48A` | Warnings |
| `error` | `#FFDAD6` | Errors |
| `on-error` | `#101C26` | Content on error |
| `error-container` | `#93000A` | Error containers |
| `on-error-container` | `#FFDAD6` | Content on error containers |
| `information` | `#D3E9FF` | Informational status alias of secondary |
| `upload` | `#7CC7FF` | Upload status/series alias of chart-upload |
| `download` | `#59D8D4` | Download status/series alias of chart-download |
| `connecting` | `#FFD48A` | Connecting/in-progress state alias of warning |
| `connected` | `#7ADFA0` | Connected state alias of success |
| `disconnected` | `#91A2B1` | Disconnected/inactive state alias of outline |
| `degraded` | `#FFD48A` | Degraded/caution state alias of warning |
| `verified` | `#7ADFA0` | Verified status alias of success |
| `encrypted` | `#C8F5F2` | Encrypted/secure status alias of primary |
| `unverified` | `#FFDAD6` | Unverified/error status alias of error |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#59D8D4` | Download chart series |
| `chart-upload` | `#7CC7FF` | Upload chart series |
| `chart-grid` | `#273746` | Chart grid lines |

### Semantic tokens — oled theme

The `oled` set records the Android OLED black overlay on the dark palette:
background, surface and the lowest container are pure black while raised
containers, outlines and semantic accents remain distinct.

| Token | Value | Use |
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
| `accent` | `#59D8D4` | Functional accent alias of primary |
| `background` | `#000000` | Pure black app background |
| `on-background` | `#E4EDF4` | Text on background |
| `surface` | `#000000` | Pure black cards, sheets, dialogs |
| `on-surface` | `#E4EDF4` | Primary text |
| `surface-variant` | `#273746` | Dividers, inactive fills |
| `on-surface-variant` | `#C3D1DC` | Secondary text |
| `surface-container` | `#273746` | Raised container |
| `surface-container-lowest` | `#000000` | Pure black lowest container |
| `surface-container-low` | `#101C26` | Raised low container |
| `surface-container-high` | `#273746` | High container |
| `surface-container-highest` | `#273746` | Highest container |
| `outline` | `#91A2B1` | Borders and outlines |
| `outline-variant` | `#273746` | Decorative dividers |
| `text` | `#E4EDF4` | Primary text alias of on-surface |
| `text-muted` | `#C3D1DC` | Secondary text alias of on-surface-variant |
| `focus` | `#7CC7FF` | Keyboard/accessibility focus |
| `selected` | `#123B3A` | Selected rows/tabs |
| `selection` | `#123B3A` | Selected state alias of selected |
| `disabled` | `#4A5A69` | Disabled content |
| `success` | `#7ADFA0` | Success/connected state |
| `warning` | `#FFD48A` | Warnings |
| `error` | `#FFB4AB` | Errors |
| `on-error` | `#690005` | Content on error |
| `error-container` | `#93000A` | Error containers |
| `on-error-container` | `#FFDAD6` | Content on error containers |
| `information` | `#7CC7FF` | Informational status alias of secondary |
| `upload` | `#7CC7FF` | Upload status/series alias of chart-upload |
| `download` | `#59D8D4` | Download status/series alias of chart-download |
| `connecting` | `#FFD48A` | Connecting/in-progress state alias of warning |
| `connected` | `#7ADFA0` | Connected state alias of success |
| `disconnected` | `#91A2B1` | Disconnected/inactive state alias of outline |
| `degraded` | `#FFD48A` | Degraded/caution state alias of warning |
| `verified` | `#7ADFA0` | Verified status alias of success |
| `encrypted` | `#59D8D4` | Encrypted/secure status alias of primary |
| `unverified` | `#FFB4AB` | Unverified/error status alias of error |
| `ic-launcher-background` | `#FFFFFF` | Android launcher/splash plate |
| `chart-download` | `#59D8D4` | Download chart series |
| `chart-upload` | `#7CC7FF` | Upload chart series |
| `chart-grid` | `#273746` | Chart grid lines |

## Contrast checks

The following pairs were calculated with the WCAG relative-luminance formula:

| Pair | Ratio |
|---|---|
| light `on-surface` / `surface` | 15.22:1 |
| light `on-surface-variant` / `surface-variant` | 6.43:1 |
| light `on-primary` / `primary` | 5.04:1 |
| light `on-secondary` / `secondary` | 5.87:1 |
| dark `on-surface` / `surface` | 14.57:1 |
| dark `on-surface-variant` / `surface-variant` | 7.83:1 |
| dark `on-primary` / `primary` | 7.63:1 |
| dark `on-secondary` / `secondary` | 7.55:1 |
| light `error` / `surface` | 6.54:1 |
| light `warning` / `surface` | 5.93:1 |
| light `success` / `surface` | 6.47:1 |
| light `outline` / `surface` | 5.27:1 |
| light `on-surface` / `selected` | 13.10:1 |
| dark `error` / `surface` | 10.17:1 |
| dark `warning` / `surface` | 12.36:1 |
| dark `success` / `surface` | 10.60:1 |
| dark `outline` / `surface` | 6.58:1 |
| dark `on-surface` / `selected` | 10.35:1 |
| light `disabled` / `surface` | 2.10:1 (inactive only; exempt) |
| dark `disabled` / `surface` | 2.43:1 (inactive only; exempt) |

Do not use `openi2pd-teal` or `openi2pd-blue` as normal-size text on a light
surface. For small teal/blue text, use the corresponding semantic token.

## Non-text contrast and accessibility

WCAG non-text contrast guidance applies to user-interface components,
boundaries, icons, charts and focus indicators: these should meet at least
3:1 against their adjacent colours. Normal-size text needs 4.5:1, and large
or bold text needs at least 3:1. The 2 px focus outline should use `focus`
with the documented offset and must remain visible in both themes. Do not
encode a state with colour alone: pair it with an icon, label or shape.
Inactive `disabled` content is exempt from the 4.5:1 text requirement but
must still be clearly distinguishable as inactive.

The contrast table records representative pairs calculated with the WCAG
relative-luminance formula; it is not an exhaustive matrix. Recompute the
ratio whenever a foreground/background pair is added or changed, and check
translucency, charts and platform tints separately.

## Palette provenance and machine-readable sources

The core palette was normalized from the supplied reference artwork into
six-digit uppercase sRGB hex values, then used to reconstruct the SVG masters
as cubic Bézier paths. The original supplied PNG is preserved unchanged,
including its embedded provenance/C2PA and generative-origin metadata, and
the reconstructed SVGs neither embed it nor any font. The light, dark,
high-contrast and OLED semantic roles and the alias tables above were derived
for accessible contrast and reuse existing values; only the OLED pure-black
surface adds the `#000000` token, and aliases add no new hex codes.

`assets/branding/colors/palette.json` and
`assets/branding/colors/palette.css` mirror the core palette and the four
theme sets in machine-readable and custom-property form.
`assets/branding/design-tokens.json` adds typography, spacing, dimensions,
shapes, borders, elevation, motion, interaction states, iconography metadata
and platform mappings. `tools/scripts/validate-branding.pl` checks their
presence, required themes/roles/groups and canonical hex membership; this
Markdown file remains canonical for exact token-to-value mapping.
The original reference digest is pinned in the validator. Derived binary PNG
and ICO files are checked for existence and fixed dimensions; only the supplied
original has a pinned digest, and none are checked for per-pixel colour equality.

## Platform mappings

The numeric palette above is the only source of brand values. Platform files
implement the semantic roles and must not introduce independent hex codes:

| Platform | File |
|---|---|
| Android light theme | `android/app/src/main/res/values/colors.xml` |
| Android dark theme | `android/app/src/main/res/values-night/colors.xml` |
| Android launcher/vector marks | `android/app/src/main/res/drawable/ic_logo*.xml`, `ic_launcher_*.xml` |
| ncurses TUI | `tui/Theme.h` |
| Documentation CSS | `docs/stylesheets/brand.css` |
| Documentation active sidebar logo and retained header/favicon | MkDocs sidebar: `assets/branding/logo-horizontal-light.svg`; retained `docs/img/logo.png` (512×512 derived header raster), `docs/img/favicon.ico` |
| Windows executable/installer icon | `Win32/openi2pd.ico` |
| Desktop/packaging icons | `assets/branding/symbol.svg` (installed as `openi2pd.svg`), `contrib/artwork/openi2pd-256.png`; `contrib/artwork/open-i2pd-icon.svg` is a legacy byte-identical alias only |
| Application icon family | `assets/branding/icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` |
| Semantic UI icon set | `assets/branding/icons/scalable/*.svg`, `assets/branding/icons/monochrome/*.svg` |
| Machine-readable palette/design tokens | `assets/branding/colors/palette.json`, `assets/branding/colors/palette.css`, `assets/branding/design-tokens.json` |
| GitHub artwork sources | `assets/branding/github/social-preview.svg`, `assets/branding/github/banner.svg` |
| HTTP proxy information page | `libi2pd_client/HTTPProxy.cpp` |

`tools/scripts/validate-branding.pl` checks the palette declarations and
brand-vector fills/strokes in those source files against this document and
rejects values that are not listed above. Binary icons are checked for
existence and pinned dimensions, not for per-pixel colours. The terminal
theme approximates these values for 8-, 16- and 256-colour terminals and
provides a monochrome fallback. The MkDocs mirror at
`docs/assets/branding/` must be byte-identical to `assets/branding/`, and
`tools/scripts/sync-branding-assets.sh` reproduces that mirror.

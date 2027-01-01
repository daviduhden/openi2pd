<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: logo usage.

Documents project documentation.

-->

# Logo usage

The [brand guidelines](../design/BRAND-GUIDELINES.md) are the complete visual
identity manual. This page summarizes placement for the assets in
`assets/branding/` and their `docs/assets/branding/` mirror.

## Variants and when to use them

| Variant | Assets | Use |
|---|---|---|
| Vertical lockup | `logo-vertical.svg`, retained `logo.svg` | Symbol above the supplied wordmark artwork (its vector paths retain lowercase letterforms and are not retyped or redesigned). Use when there is enough vertical space: README headers, splash/identity pages and release artwork. |
| Horizontal lockup | `logo-horizontal.svg` (transparent), `logo-horizontal-dark.svg` (light backgrounds), `logo-horizontal-light.svg` (dark backgrounds), `logo-horizontal-monochrome.svg`, `logo-horizontal-monochrome-light.svg` (dark backgrounds), `logo-horizontal-high-contrast.svg` | Wide headers, desktop packaging, documentation headers and banners. |
| Wordmark | `wordmark.svg`, `wordmark-light.svg` (dark backgrounds), `wordmark-monochrome.svg` | Text-forward layouts with a separate symbol placement. Do not render the wordmark below 72 px / 18 mm wide. |
| Symbol | `symbol.svg`, `symbol-dark.svg`, `symbol-light.svg`, `symbol-high-contrast.svg` | Small sizes, Android launcher/adaptive/themed icons, favicons, notification/tile icons and compact headers. Do not add text inside the symbol. |
| Monochrome | `logo-monochrome.svg`, `logo-monochrome-light.svg`, `logo-horizontal-monochrome.svg`, `logo-horizontal-monochrome-light.svg`, `symbol-monochrome.svg`, `symbol-monochrome-light.svg` | Single-ink reproduction, stamps, engraving, fax, high-contrast print or constrained surfaces. Use the light monochrome variants on dark stock. The static SVG masters use flat opaque ink fills (navy with white node openings for light backgrounds, white for dark backgrounds); transparent platform knockouts come from platform vector resources such as Android monochrome layers. |
| High contrast | `logo-high-contrast.svg`, `logo-horizontal-high-contrast.svg`, `symbol-high-contrast.svg` | High-contrast documentation, print or accessibility contexts where the accent colors are insufficient; uses the same navy/white monochrome geometry as the single-ink lockup. |
| Compact/small | `icon-small.svg` (64×64), `icon-distribution.svg` (512×512) | Small-size identity and package/store/installer generation inputs. |
| Application family | `icons/app/openi2pd-*.svg` | Router, TUI, CLI, torrents, mail and IRC application icons with the canonical palette. |
| GitHub art | `github/banner.svg` (1280×360), `github/social-preview.svg` (1280×640) | README banner and repository social-preview source; follow [social preview](../design/SOCIAL-PREVIEW.md). |
| Terminal text marks | `terminal/ascii-logo.txt`, `terminal/unicode-logo.txt`, `terminal/compact-ascii.txt`, `terminal/compact-unicode.txt` | Optional plain-text identity; ASCII fallback is mandatory where Unicode is unavailable. |
| Supplied reference | `logo-original.png` | Provenance reference only; never overwrite, recolor or claim exclusive authorship. |

The transparent `logo.svg` and `logo-horizontal.svg` masters are intended for
surfaces where the surrounding background already provides contrast. Use the
explicit light/dark/monochrome/high-contrast asset rather than applying CSS
filters or altering fills.

## Clear space

Keep at least the diameter of a node (about 13% of the symbol height) clear on
all sides. Do not place the lockup against a busy image without a solid
contrast panel. Do not place a dark-wordmark asset directly on navy or black
stock, or a light-wordmark asset directly on white stock, without a contrast
plate.

## Minimum sizes

- Vertical lockup: 96 px / 24 mm wide.
- Horizontal lockup: 160 px / 40 mm wide.
- Wordmark: do not render below 72 px / 18 mm wide.
- Standalone symbol: 16 px / 5 mm; use the standalone symbol or compact
  `icon-small.svg` below 24 px.
- Action/UI icons: 16 px minimum on the 24×24 design grid.

At very small sizes the wordmark becomes illegible. Use the standalone symbol
or compact mark; do not shrink the full lockup.

## Backgrounds and themes

- Use `logo-dark.svg` / `logo-horizontal-dark.svg` / `symbol-dark.svg` on
  white and light surfaces.
- Use `logo-light.svg` / `logo-horizontal-light.svg` / `symbol-light.svg` /
  `wordmark-light.svg` on navy and dark surfaces.
- Use monochrome (`wordmark-monochrome.svg`, `logo-horizontal-monochrome*.svg`,
  `symbol-monochrome*.svg`) or high-contrast (`logo-high-contrast.svg`,
  `logo-horizontal-high-contrast.svg`, `symbol-high-contrast.svg`) variants
  when color is unavailable or contrast is insufficient.
- Do not place blue-only or teal-only elements on a similar hue without a
  neutral container.
- Light, dark, OLED black, high-contrast and dynamic-color surfaces must
  preserve readable contrast; high contrast takes precedence over optional
  dynamic color on Android. Do not invert logo colors automatically.

## Prohibitions

Do not stretch, skew, rotate, recolor individual chevrons, remove or move
nodes, rearrange the layers, add gradients/shadows/outlines/glows, change the
supplied wordmark artwork's letterforms or casing, or place the wordmark on
top of the symbol. Do not replace the `OpenI2Pd` display name with `i2pd`,
`PurpleI2P`, `open-i2pd`, lowercase `openi2pd` or another casing such as
`Openi2pd` or `OpenI2PD` in user-facing identity; technical identifiers,
filenames, package/artifact/URL IDs, token keys and historical records are
separate. Technical identifiers (`i2pd` binary, protocol names, existing
configuration and data paths) remain unchanged for compatibility.

## Android, TUI and optional applications

- Android uses the standalone symbol and canonical `icons/app/` derivatives
  inside the adaptive-icon safe zone, with a separate monochrome layer for
  Android 13+ themed icons, a monochrome notification/tile icon, translated
  shortcut labels and a light/dark-aware toolbar/About lockup. Dynamic color
  and high contrast must not weaken the brand accent contrast or rely on
  color alone. See [brand guidelines](../design/BRAND-GUIDELINES.md#android-material-3-expressive-rules)
  and [iconography](../design/ICONOGRAPHY.md#platform-mapping).
- The TUI uses the live text `OpenI2Pd`, semantic color roles and
  text cues, not a bitmap logo. `terminal/*.txt` are optional text marks with
  ASCII and Unicode variants that use `OpenI2Pd`; respect `NO_COLOR`,
  monochrome/contrast themes and 8/16/256/truecolor fallbacks. See
  [TUI themes](../user-guide/tui/themes.md) and
  [TUI IPC](../tui-ipc.md#theme-and-terminal-capabilities).
- Optional `i2pd-mail` and `i2pd-irc` clients use the shared terminal and
  optional app-icon families. Their Windows Start menu labels are
  `OpenI2Pd Mail` and `OpenI2Pd IRC` with localized comments, conditional
  shortcut icons and an `#ifexist` fallback to `{app}\i2pd.exe` when the
  pending distinct ICO files are absent. They are optional applications
  available through 4.3.1 opt-in build profiles, not part of the default
  packages or older 4.2.0/4.3.0 packages, and do not invent a separate mark.
- ReactOS and FreeDOS are experimental, non-validated boundaries. FreeDOS text
  identity is ASCII only (`OpenI2Pd` / `terminal/compact-ascii.txt`); no
  Unicode, color, bitmap or validated adaptation is claimed.

## Static validation

The branding validator checks the expanded asset inventory and recursive
documentation mirror, SVG vector/security constraints and canonical fills,
documented aliases and pinned hashes, palette/design-token exports and
literals, platform palette literals and localized launcher strings
(including exact `OpenI2Pd` visible labels) according to its current source.
It does not render artwork or validate visual quality on Android, TUI,
desktop, MkDocs, store or social-preview surfaces. Authorized manual CI
renders the canonical social-preview SVG into a downloadable
`github-social-preview` artifact; no local rasterizer is allowed. See
[asset inventory and validation](assets.md#static-validation) for the current
coverage and pending visual checks.

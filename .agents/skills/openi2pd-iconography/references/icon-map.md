<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd iconography checklist.
-->
# Iconography checklist

Use with `SKILL.md`. The normative reference is
`docs/design/ICONOGRAPHY.md`.

## Families

| Family | Files | Grid/notes |
|---|---|---|
| Symbol/lockups | `symbol*.svg` including `symbol-high-contrast.svg`, `logo-*.svg` including `logo-horizontal-monochrome-light.svg` and `logo-horizontal-high-contrast.svg`, `wordmark.svg`, `wordmark-light.svg`, `wordmark-monochrome.svg` | Brand identity; not action icons |
| Small/distribution | `icon-small.svg` (64×64 compact symbol), `icon-distribution.svg` | Small identity and package/store inputs |
| App family | `icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` | 64×64 shared navy plate, canonical symbol geometry, one additive 20 px badge; optional mail/IRC badges additive |
| Scalable UI | `icons/scalable/*.svg` (48 icons) | 24×24 viewBox, 2-unit margin, consistent stroke/fill; includes 11 added semantic icons `battery`, `check`, `contacts`, `dashboard`, `graceful`, `info`, `logs-empty`, `more`, `reload`, `search`, `transfers` |
| Monochrome | `icons/monochrome/*.svg` (48 icons) | Tintable single-ink/status shapes matching the scalable set |
| Windows resources | `Win32/Resource{Tui,Mail,Irc}.rc2`, `Win32/openi2pd.ico` | Per-executable `VERSIONINFO`; interim `openi2pd.ico` icon. Distinct `Win32/openi2pd-{tui,mail,irc}.ico` files are pending generation from app SVGs; installer falls back to `i2pd.exe` icon |
| Android resources | `ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml`, `ic_logo*.xml`, `bg_logo_plate.xml`, `ic_*.xml` action drawables, `res/xml/shortcuts.xml` | Launcher/logo/monochrome vectors derive from `symbol.svg`; action/shortcut drawables are Material-style theme-tinted vectors and not all canonical family exports |
| Other derivatives | `contrib/artwork/*`, docs favicon | Generated from canonical masters |

## Required checks

- `<svg>` has `viewBox` and path/shape geometry; no `<image>`, `data:image`,
  `<text>`, `@font-face`, `font-family`, `<script>` or remote `xlink:href`.
- Brand fills use canonical palette values; monochrome uses approved tint or
  currentColor strategy; no gradients/shadows/glows. Android action drawables
  use theme attributes and generic `#FF000000`/tint placeholders, not
  independent brand colors.
- Sizes: 16/20/24/32/48 px action use; 48 dp Android touch target; 24 CSS px
  minimum pointer target; ICO 16/24/32/48/64/128/256 px; favicon 16/32/48/64.
- Platform mapping: Android adaptive safe zone/monochrome layer/notification/
  tile/toolbar/About; static shortcuts register localized labels in all four
  catalogs and reuse existing tinted drawables; `MainActivity` consumes and
  routes the `OPEN_*` actions once with rotation/setup handling. No
  home-screen app widget exists. Windows per-executable
  `VERSIONINFO`/icon resources and `i2pd.exe` fallback; Linux hicolor and
  desktop `Icon=openi2pd`; MkDocs light sidebar logo/contrast; TUI text roles,
  no bitmap; FreeDOS ASCII-only.
- Accessibility: localized accessible names all four locales using exact
  `OpenI2Pd` for the product display name; SVG accessible titles use
  `OpenI2Pd`; decorative icons marked decorative; 3:1 meaningful icon/focus
  contrast; no color-only state; large text/font scaling; RTL/long
  translations. Technical icon filenames/IDs remain unchanged; supplied
  vector wordmark artwork and `logo-original.png` remain unchanged.
- Status icons pair with text/shape cues: connected/success, disconnected/
  error, warning/degraded, tunnel/network, download/upload, verified/
  encrypted/unverified, focus/selection, disabled.
- Optional mail/IRC badges: additive, shared palette, no unpublished release
  claim, executable names remain `i2pd-mail`/`i2pd-irc`; distinct Windows ICOs
  remain pending.

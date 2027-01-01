<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: iconography.

Icon families, geometry, sizing, tinting and platform mappings.
-->

# OpenI2Pd iconography

This document defines the icon families and placement rules that accompany
the [brand guidelines](BRAND-GUIDELINES.md) and
[design system](DESIGN-SYSTEM.md). Canonical icons live under
`assets/branding/` and are mirrored to `docs/assets/branding/`. The design
system does not use external icon fonts, sprite services, downloaded icon
packs or runtime icon dependencies.

## Icon families

| Family | Canonical assets | Purpose |
|---|---|---|
| Brand symbol | `symbol.svg`, `symbol-light.svg`, `symbol-dark.svg`, `symbol-monochrome.svg`, `symbol-monochrome-light.svg`, `symbol-high-contrast.svg` | Primary OpenI2Pd mark for launchers, headers, splash and compact identity placements. |
| Brand lockups | `logo-vertical.svg`, `logo-horizontal*.svg`, `logo-monochrome*.svg`, `wordmark.svg`, `wordmark-light.svg`, `wordmark-monochrome.svg`, `logo-high-contrast.svg`, `logo-horizontal-high-contrast.svg` | Full identity, not action icons. Use as specified in the brand guidelines. |
| Small and distribution marks | `icon-small.svg` (64×64 compact symbol), `icon-distribution.svg` (512×512 square distribution source) | Small-size UI identity and package/installer/store generation inputs. |
| Application icons | `icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` | 64×64 application icons with the canonical navy plate, canonical symbol geometry and a distinct additive badge; usable at 24, 32, 48, 64, 128, 256 and 512 px derivative sizes. |
| Scalable UI icons | `icons/scalable/*.svg` | Action, navigation, status and toolbar icons on a shared design grid. |
| Monochrome UI/status icons | `icons/monochrome/*.svg` | Tintable single-ink icons for selected states, Android notification/tile icons, high contrast and monochrome outputs. |
| Platform derivatives | `Win32/openi2pd.ico`, `contrib/artwork/openi2pd-256.png`, Android vector drawables, `docs/img/favicon.ico` | Derived from canonical vector masters for a specific platform; do not hand-edit binaries. |

Do not mix an unrelated icon library into a brand surface. When a needed
action icon is absent, add a reviewed vector file to the canonical family and
the asset inventory rather than embedding an ad-hoc inline character or
downloading a third-party glyph. The scalable and monochrome families cover
the router and clients, including `dashboard`, `more`, `search`, `reload`,
`battery`, `check`, `info`, `graceful`, `logs-empty`, `contacts` and
`transfers` used by the native UI.

## Geometry and drawing rules

- **Action and UI icons:** use a 24×24 `viewBox` with a 24-unit grid and a
  nominal 2-unit optical margin. Keep geometry on integer or half-unit
  coordinates where possible so 16, 20, 24, 32 and 48 px renders stay crisp.
- **Application icons:** use a 64×64 `viewBox` with the canonical navy plate,
  the canonical symbol geometry scaled into the upper-left safe area
  (`symbol.svg` light-on-dark fills), and one distinct additive 20 px badge
  in the lower-right corner. The badge never replaces or obscures the core
  mark and stays inside the plate's safe area.
- **Stroke/fill:** the canonical token metadata uses 2-unit strokes with round
  caps and joins for stroke-based scalable/monochrome icons; filled icons use
  closed paths. Be consistent within one icon family. Do not mix a stroked
  glyph and a solid glyph for the same role in one surface.
- **Brand symbol:** use the existing curved node/tunnel geometry from the
  canonical masters. Do not redraw the chevrons, move nodes or add outlines.
- **Optical balance:** align icons to the text baseline or Material icon slot;
  preserve consistent visual weight. Small-size glyphs may use simplified
  geometry only when a canonical asset exists for that size.
- **SVG hygiene:** real `<path>` geometry and a `viewBox`; no embedded raster
  images, `data:` URIs, `<text>`, font families, scripts, remote references or
  event attributes. Keep titles/descriptions only where they do not create
  conflicting visible text; accessibility labels belong to the consuming
  control.
- **Colors:** brand icon fills must use canonical palette values or an
  platform tint strategy. Canonical SVG files under `assets/branding/` must
  use explicit palette hex values; `currentColor` is reserved for inline
  documentation markup or platform consumers that tint imported vectors. Do not invent non-palette
  fills. Monochrome icons are single-ink or alpha-shaped and are tinted by the
  platform theme.

## Sizes and rendering

| Context | Size | Notes |
|---|---|---|
| Inline docs/desktop action | 16, 20, 24, 32 or 48 px | Align to text; do not scale a 24 px glyph below 16 px. |
| Toolbar / list leading icon | 24 px | Keep touch/click target at least 48 dp on Android and 24 CSS px on pointer surfaces. |
| Empty/illustration state | 48–96 px | Use the brand symbol or scalable family, not a stretched 24 px glyph. |
| Android status/notification/tile | 24 dp glyph with transparent padding | Monochrome silhouette; never a full-color launcher bitmap. |
| Android launcher | Adaptive icon layers on 108 dp canvas | Keep the foreground inside the 72 dp safe zone; provide monochrome layer for themed icons. |
| Windows icon | Multi-resolution ICO 16, 24, 32, 48, 64, 128, 256 px | Generated from `symbol.svg` into `Win32/openi2pd.ico`. |
| Linux hicolor icon | 256 px PNG and SVG | Installed as `openi2pd`; desktop entry references `Icon=openi2pd`. |
| Documentation favicon | 16, 32, 48, 64 px ICO | Generated from `symbol.svg`. |
| Small brand mark | `icon-small.svg` or symbol variant | Do not use the wordmark below 72 px wide. |

When rasterizing for a target size, render from the canonical SVG in
authorized build tooling and check optical sharpness. A file-resolution check
does not prove visual quality, contrast or legibility.

## Tinting and state

Use platform tinting for theme-aware icons:

- **Android:** vector drawables and image buttons use theme attributes or
  `android:tint`/`ColorStateList` backed by the semantic roles
  (`on-surface`, `on-surface-variant`, `primary`, `on-primary-container`,
  `focus`, `error`, `disabled`). Do not hardcode a different brand hex in a
  layout or drawable.
- **ncurses/TUI:** icons are not rendered as bitmap glyphs. Use semantic theme
  roles, ASCII/Unicode text cues and the documented fallback attributes;
  monochrome and contrast themes rely on labels, bold, underline and reverse
  video.
- **Documentation/desktop:** use CSS `currentColor` (inline markup only) or the static `--oi-*`
  semantic variables where an inline UI icon is needed; brand assets with
  fixed fills use the canonical palette only.
- **Windows:** the shell/executable icon is the multi-resolution ICO; the
  notification-area icon uses the same identity and must remain readable on
  light and dark taskbars.

State icons mirror the design-system state model:

| State family | Suggested scalable/monochrome family | Non-color cue |
|---|---|---|
| Connected/success | Check/connected status icon | Text label; not color alone |
| Disconnected/error | Error/warning/blocked icon | Text label; underline in monochrome |
| Warning/degraded | Warning triangle/status icon | Text label and emphasis |
| Tunnel/network activity | Tunnel/node/route icon | Numeric/text state in dashboard |
| Download/upload | Directional arrow/tray icons | Direction and text label; chart line style in charts |
| Verified/encrypted/unverified | Shield/lock/status icons | Text status token; shape must differ |
| Focus/selection | Platform focus ring/row indicator | 2 px outline or bold/selected surface |
| Disabled | Muted icon | Reduced emphasis plus explanatory text |

Do not rely on a color change alone to signal a state. Where an icon is
decorative or duplicates an adjacent text label, mark it as decorative for
assistive technology; where it conveys the only meaning, give it a localized
accessible name.

## Optional application badges

Optional `i2pd-mail` and `i2pd-irc` clients are available through 4.3.1
opt-in build profiles, not in the default packages or older 4.2.0/4.3.0
packages.
The canonical icons under
`assets/branding/icons/app/openi2pd-*.svg` all share the canonical symbol
geometry and palette with an additive router, TUI, CLI, torrents, mail or IRC
badge inside the app-icon safe area. Badges must not replace the core mark,
alter chevron geometry, introduce a separate palette or imply
ReactOS/FreeDOS/Windows support that has not been validated. Visible labels
and accessible names use the localized application name plus `OpenI2Pd`
(for example `OpenI2Pd Mail` and `OpenI2Pd IRC`); technical executable names
remain `i2pd-mail` and `i2pd-irc`.

## Platform mapping

| Platform/surface | Asset source | Rules |
|---|---|---|
| Android launcher | `assets/branding/symbol.svg` (derived adaptive layers); `icons/app/openi2pd-*.svg` are distribution/app-family masters | Adaptive foreground/background, API 33+ monochrome/themed layer, canonical launcher plate, no legacy PNG fallback. |
| Android notifications and Quick Settings tile | `assets/branding/icons/monochrome/*.svg` / symbol monochrome derivative | Single tintable silhouette with transparent padding; status bar/tile tint applied by the platform. |
| Android shortcuts and About | Existing theme-tinted Material-style destination vectors for shortcuts; `symbol-light.svg`/`symbol-dark.svg` or themed monochrome mark for About/toolbar | Translated labels, 48 dp targets, readable at large font scale; action drawables are not claimed as direct canonical-family exports. |
| Android toolbar | `symbol-light.svg`/`symbol-dark.svg` or theme-tinted monochrome variant | Choose by surface and theme; do not put a dark wordmark on a dark toolbar. |
| Windows executable/installer/shell | `Win32/openi2pd.ico` from `symbol.svg`; per-app `Win32/openi2pd-{tui,mail,irc}.ico` pending generation | 16–256 px entries; PE VERSIONINFO resources exist per executable with `OpenI2Pd` product/company/description text; installer uses `i2pd.exe` fallback until distinct ICOs exist; Start menu labels use `OpenI2Pd` display names while targets and executable names remain frozen technical identifiers. |
| Linux desktop/packages | `assets/branding/symbol.svg` (installed as `openi2pd.svg`), `contrib/artwork/openi2pd-256.png`; `contrib/artwork/open-i2pd-icon.svg` is a legacy byte-identical alias only | Desktop entry keeps `Icon=openi2pd` and `Exec=i2pd-tui`; visible labels use `OpenI2Pd`; package metadata follows the packaging guides. |
| Documentation favicon/header | `docs/img/favicon.ico`, light-on-dark logo or `assets/branding/symbol-light.svg` | MkDocs logo on navy sidebar uses the light variant or a white plate; no normal dark logo on navy. |
| GitHub/README | `assets/branding/github/banner.svg`, `assets/branding/logo-horizontal*.svg` | Alt text uses `OpenI2Pd`; no remote icon fonts or tracking badges. |
| TUI/terminal | Semantic theme roles and live text labels; optional `assets/branding/terminal/*.txt` | No bitmap logo; visible text marks use `OpenI2Pd`; preserve ASCII/Unicode and color-depth fallbacks. |
| ReactOS | No release icon or mockup | Experimental Win32 source boundary; do not claim a validated desktop icon. |
| FreeDOS | ASCII text only (`OpenI2Pd` / `terminal/compact-ascii.txt` optional) | No Unicode, color, bitmap or mouse icon requirement; no validated adaptation. |

## Accessibility labels and contrast

- Provide a localized accessible name for every meaningful icon control in
  English, Spanish, Russian and Simplified Chinese (`zh-Hans`; Android
  resource directories `values`, `values-es`, `values-ru`, `values-zh-rCN`).
  Do not use the untranslated product name as a substitute for a descriptive
  action label.
- Mark purely decorative icons as decorative (`contentDescription`/empty or
  equivalent) so screen readers do not announce redundant noise.
- Keep icon-to-background contrast at 3:1 or better for meaningful graphics
  and controls. Focus indicators must remain visible at 3:1 against adjacent
  colors. The scalable icon family uses `primary`/`secondary`/navy accents
  (for example `#007C7A`, 5.04:1 on white) rather than the low-contrast
  logo teal `#00B2B4` (2.62:1 on white); app icons keep the brand palette.
- Canonical icon SVG titles are English source metadata for standalone/
  `<img>` fallback and use `OpenI2Pd` product/application names (for example
  `OpenI2Pd Mail` and `OpenI2Pd terminal UI`). Do not change icon path
  geometry when updating accessible metadata. Inline SVG IDs must be unique
  per document or omitted; consuming applications must supply a localized
  accessible name in English, Spanish, Russian and Simplified Chinese instead
  of announcing a fixed English `<title id="title">`.
- Do not encode status only in icon color, shape or animation. Pair icons
  with text labels or another discriminating shape and support reduced
  motion.
- Android touch targets are at least 48 dp; desktop/docs pointer targets meet
  the 24 CSS px minimum and keyboard focus remains visible and unobscured.

## Asset generation and validation

- Keep SVG masters in `assets/branding/icons/{app,scalable,monochrome}/` as
  text vector sources. Generate platform PNG/ICO/vector resources only in
  authorized tooling and record source-to-derivative mapping in
  `docs/branding/assets.md`.
- Mirror the canonical assets to `docs/assets/branding/` with
  `tools/scripts/sync-branding-assets.sh` in an authorized change environment.
  Do not run the helper, rasterizers or generators in a static-only session.
- Static validators check the explicit asset inventory, SVG path/viewBox and
  forbidden-content rules, binary dimensions, pinned digests, palette/theme
  token exports and literals, visible launcher label expectations and mirror
  equality according to their current source. They do not render icons or
  verify platform launchers, notification rendering, tinting, TalkBack labels
  or high-contrast behavior. Those remain manual visual and device validation
  items.
- Update this document, `docs/branding/assets.md`, iconography-related
  platform docs and checks together when adding an icon family.

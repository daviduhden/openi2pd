<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: brand guidelines.

Official visual identity manual for OpenI2Pd.
-->

# OpenI2Pd brand guidelines

This manual defines the official visual identity for **OpenI2Pd**. It covers
the canonical assets under `assets/branding/`, their documentation mirror under
`docs/assets/branding/`, and the rules for Android, the terminal interface,
desktop packaging, documentation, GitHub and experimental platforms.

Canonical sources remain in `assets/branding/`. The MkDocs publication mirror
under `docs/assets/branding/` is a byte-identical copy used so relative links
work without a runtime plugin. Never edit a mirror as an independent original.
See [design system](DESIGN-SYSTEM.md), [iconography](ICONOGRAPHY.md) and
`docs/branding/README.md` for companion guidance.

## Philosophy

OpenI2Pd is a native C++23 I2P router for people who want private,
verifiable networking without a browser administration console or a JVM. The
identity should feel calm, technical, trustworthy and accessible. It is a
project identity, not a promotional campaign: clarity and restraint take
precedence over decoration.

The geometric emblem uses three interlaced chevrons representing the layers of
an I2P network path, white nodes marking participating routers and a central
arch representing an encrypted tunnel endpoint. The mark is abstract. It does
not depict a particular transport, protocol, cryptographic algorithm or
device. The supplied vector wordmark artwork draws lowercase `openi2pd`
letterforms and keeps the technical heritage of the `i2pd` ecosystem legible
without claiming to be the upstream PurpleI2P project. Human-readable product
naming uses `OpenI2Pd`; the supplied artwork geometry remains unchanged in this
maintenance release.

## Official name, casing and naming

The official product display name is **`OpenI2Pd`** (`O-p-e-n-I-2-P-d`):
capital `O`, lowercase `pen`, capital `I`, digit `2`, capital `P`, lowercase
`d`; no space, no hyphen and no alternate casing. The name is not translated
in any locale. Use exact `OpenI2Pd` in current human-readable prose,
documentation, UI labels, desktop/Windows/Store metadata, installer labels and
live terminal text.

| Context | Official form | Notes |
|---|---|---|
| Product, project, UI, docs and live terminal text | `OpenI2Pd` | Official display name; never `OpenI2pd`, `Openi2pd`, `OpenI2PD`, `Open i2pd` or lowercase `openi2pd` in visible identity. |
| Canonical wordmark artwork | Supplied vector paths (lowercase letterforms) | Graphic artwork, not live text. Do not retype, re-typeset, re-case, redesign or modify the supplied vector paths or `logo-original.png` in this maintenance release. |
| Router executable | `i2pd` | Frozen technical identifier; keep for compatibility. |
| Terminal client executable | `i2pd-tui` | Frozen technical identifier; visible label is `OpenI2Pd TUI`. |
| Optional native clients | `i2pd-mail`, `i2pd-irc` | Frozen executable names; visible labels are `OpenI2Pd Mail` and `OpenI2Pd IRC`. |
| Package, service and state names | `i2pd`, `i2pd.service`, `i2pd.conf`, `/etc/i2pd`, `/var/lib/i2pd` | Preserved technical and migration-sensitive identifiers. Distribution package, artifact, URL and filename IDs such as `openi2pd`, `openi2pd.desktop`, `openi2pd.svg`, `openi2pd.ico` and repository URLs remain lowercase technical identifiers; Arch `openi2pd` is documented separately in packaging guides. |
| Existing technical style and CMake identifiers | `OpenI2Pd` (for example `PROJECT_NAME`, `OpenI2PdAndroid`, `TextAppearance.OpenI2Pd.*`, `ThemeOverlay.OpenI2Pd.*`, `Widget.OpenI2Pd.*`) | Preserve existing technical and CMake identifier spelling; do not rename targets, resources or style identifiers for display casing. |
| Android application label | `OpenI2Pd` | Displayed label; application ID remains `dev.uhden.i2pd`. |
| Man pages, CLI, TUI and About live text | `OpenI2Pd` | Live text uses `OpenI2Pd`; executable names such as `i2pd`, `i2pd-tui` and `i2pdctl` remain technical identifiers. |
| Protocol and crypto names | `I2P`, `NTCP2`, `SSU2`, `I2NP`, `netDb`, `LeaseSet`, `SAM`, `I2CP` | Never rebranded. |
| Historical records | Original spelling | Preserve historical release notes, changelogs, prior tags/artifacts and audit/provenance records as written; do not rewrite history. |

The spelling `open-i2pd` is a frozen technical token, not a product name. It
appears only in technical identifiers such as the syslog identity, the Android
app-specific data directory and log tag, the retained Windows installer
directory and setup artifact naming, and the legacy packaging artwork
filename. Lowercase `openi2pd` likewise remains a frozen technical identifier
for filenames, paths, package/artifact/URL IDs, token keys and existing
technical identifiers, not a visible product name. See `docs/REBRANDING.md`
for the complete boundary. Renaming any frozen identifier requires a separate
migration plan.

The supplied canonical wordmark/logo artwork is a vector graphic, not live
text. Its path data currently draws lowercase letterforms; do not retype,
re-typeset, re-case, redesign or modify that geometry in this maintenance
release. SVG accessible `<title>` metadata uses `OpenI2Pd` without changing
the artwork geometry, and `logo-original.png` remains byte-unchanged.

## Brand personality

- **Private by default.** The identity does not imply surveillance, analytics
  or hosted accounts. Never pair it with tracking pixels, third-party counters
  or remote telemetry badges.
- **Technical and precise.** Prefer direct labels, measured contrast and
  consistent geometry over marketing superlatives.
- **Calm and readable.** Use clear surfaces, restrained color and generous
  clear space. Avoid glow, noise, heavy gradients and decorative animation.
- **Open and attributable.** Preserve upstream i2pd provenance, licenses and
  technical names while identifying this fork as OpenI2Pd.
- **Accessible.** Every use must remain legible with high contrast, large text,
  monochrome output and reduced motion. Color is never the only cue.

## Primary identity and asset evolution

The supplied reference bitmap `assets/branding/logo-original.png` is kept
unchanged for provenance. Its SHA-256 is recorded in
`docs/branding/assets.md` and checked by the branding validator. The reference
contains C2PA and generative-origin metadata; do not strip, rewrite or replace
it. The vector masters under `assets/branding/` were normalized and
reconstructed from the supplied artwork as cubic Bézier paths. Do not claim
exclusive human authorship of the supplied reference or remove its provenance
record.

The retained root assets keep existing links and downstream consumers working:

- `assets/branding/logo.svg` and `symbol.svg`: retained canonical vector
  masters used by current code and derived platform assets.
- `assets/branding/logo.png`, `symbol.png`: raster derivatives generated from
  the vector masters; do not hand-edit.
- `assets/branding/logo-horizontal.svg`, `logo-monochrome.svg`,
  `logo-light.svg` and `logo-dark.svg`: retained orientation and contrast
  variants.

The expanded canonical identity pack lives beside them under
`assets/branding/`:

- `wordmark.svg`, `wordmark-light.svg`, `wordmark-monochrome.svg`,
  `logo-vertical.svg`;
- `logo-horizontal-light.svg`, `logo-horizontal-dark.svg`,
  `logo-horizontal-monochrome.svg`, `logo-horizontal-monochrome-light.svg`,
  `logo-horizontal-high-contrast.svg`;
- `symbol-light.svg`, `symbol-dark.svg`, `symbol-monochrome.svg`,
  `symbol-monochrome-light.svg`, `symbol-high-contrast.svg`;
- `logo-monochrome-light.svg`, `logo-high-contrast.svg`;
- `icon-small.svg`, `icon-distribution.svg`;
- `icons/app/openi2pd-*.svg`, `icons/scalable/*.svg`,
  `icons/monochrome/*.svg`;
- `colors/palette.json`, `colors/palette.css`, `design-tokens.json`;
- `github/social-preview.svg`, `github/banner.svg`;
- `terminal/ascii-logo.txt`, `terminal/unicode-logo.txt`,
  `terminal/compact-ascii.txt`, `terminal/compact-unicode.txt`.

`logo-vertical.svg` is the documented byte-identical alias of `logo.svg`, and
`symbol-dark.svg` is the documented byte-identical alias of `symbol.svg`; the
branding validator enforces those aliases as well as the recursive canonical/
mirror equality. The asset inventory and validation state are recorded in
`docs/branding/assets.md`. File names in the expanded pack are the canonical
paths; do not create ad-hoc renamed copies for new surfaces.

## Authorized variants and placement

| Variant | Asset family | Background and use |
|---|---|---|
| Vertical lockup | `logo-vertical.svg`, `logo.svg` | Transparent full symbol-over-wordmark lockup for splash pages, identity pages and square or tall spaces. |
| Horizontal lockup | `logo-horizontal.svg`, `logo-horizontal-light.svg`, `logo-horizontal-dark.svg` | Wide headers, README and documentation banners, desktop and packaging about surfaces. Use the light variant on navy/dark surfaces and the dark variant on light surfaces. |
| Monochrome horizontal | `logo-horizontal-monochrome.svg`, `logo-horizontal-monochrome-light.svg`, `logo-monochrome.svg`, `logo-monochrome-light.svg` | Single-ink print, engraving, stamps or constrained surfaces. The light monochrome variants are for dark stock. The canonical static SVG masters use flat opaque ink fills (navy with white node openings for light backgrounds, white for dark backgrounds); true transparent knockouts are produced by platform vector resources such as Android monochrome layers, not by assuming transparent SVG cutouts. |
| High contrast | `logo-high-contrast.svg`, `logo-horizontal-high-contrast.svg`, `symbol-high-contrast.svg` | High-contrast documentation, print or accessibility contexts where the normal accents are insufficient. The assets share the navy/white monochrome geometry and add no separate palette. |
| Standalone symbol | `symbol.svg`, `symbol-light.svg`, `symbol-dark.svg`, `symbol-monochrome.svg`, `symbol-monochrome-light.svg`, `symbol-high-contrast.svg` | Compact headers, favicons, launcher art, notification and tile icons and other places where the wordmark would be illegible. |
| Wordmark only | `wordmark.svg`, `wordmark-light.svg`, `wordmark-monochrome.svg` | Text-forward surfaces with a separate symbol placement. Use `wordmark-light.svg` on navy/dark surfaces and `wordmark-monochrome.svg` for single-ink light backgrounds. Do not substitute the wordmark for the full mark in primary identity placements. |
| Small icon | `icon-small.svg`, `icons/scalable/*.svg` | 16–32 px application, toolbar and docs UI contexts. |
| Distribution icon | `icon-distribution.svg`, `icons/app/openi2pd-*.svg` | Installer, store, package and application-icon generation inputs. |
| GitHub art | `github/banner.svg`, `github/social-preview.svg` | README banner and repository social preview source. |
| Terminal art | `terminal/*.txt` | Optional text identity for terminal and documentation surfaces; ASCII and Unicode variants have explicit fallbacks. |

Use the retained root variants when a consumer already references them. Use
the explicitly named light/dark/monochrome/high-contrast variants for new
placements rather than applying CSS filters, opacity or background hacks to a
normal lockup.

## Clear space and minimum sizes

Keep at least the diameter of a node, approximately 13% of the symbol height,
clear on every side of the lockup or symbol. Do not place the mark directly on
a busy photograph or low-contrast texture; use a solid neutral plate when a
background cannot be controlled.

| Element | Minimum width | Guidance |
|---|---|---|
| Vertical lockup | 96 px / 24 mm | Below this size use the standalone symbol. |
| Horizontal lockup | 160 px / 40 mm | Keep the whole lockup legible; do not crop the wordmark. |
| Standalone symbol | 16 px / 5 mm | Use `icon-small.svg` or the symbol variants at very small sizes. |
| Wordmark | 72 px / 18 mm | Do not render smaller; switch to the symbol. |
| Document and UI icons | 16 px minimum | Use 24×24 design geometry and snap to integer pixels where possible. |

Raster and platform derivatives may add safe padding for launcher masks or
small-size optical sizing. They must not alter the mark's proportions.

## Color palette and contrast

The canonical numeric palette and full light, dark, high-contrast and OLED
semantic tables live in `assets/branding/colors.md`, with machine-readable
exports in `assets/branding/colors/palette.json`,
`assets/branding/colors/palette.css` and
`assets/branding/design-tokens.json`. Platform files must reference semantic
tokens rather than inventing hex values. See
[design system](DESIGN-SYSTEM.md#color-tokens) for role mapping.

Core logo colors:

| Token | Value | Role |
|---|---|---|
| `openi2pd-teal` | `#00B2B4` | Network/tunnel accent and identity mark |
| `openi2pd-blue` | `#078DE4` | Interactive/action accent |
| `openi2pd-navy` | `#162737` | Primary text and dark surfaces |
| `openi2pd-white` | `#FFFFFF` | Node highlights and light surfaces |

The normalized teal and blue are graphic accents. They do not meet 4.5:1
contrast on white for normal text. Use the derived semantic `primary` and
`secondary` roles for text and controls. Target WCAG 2.2 AA contrast:

- 4.5:1 for normal text;
- 3:1 for large text, UI components, focus indicators and graphical objects
  such as charts and meaningful icons;
- never convey state by color alone; pair color with text, shape, weight,
  underline or another non-color cue.

Check actual foreground/background pairs before shipping. Do not place light
or monochrome marks on mid-tone or tinted surfaces without a neutral plate.
The contrast table in `assets/branding/colors.md` records verified light/dark
pairs; new pairs require their own calculation.

## Typography and fallbacks

OpenI2Pd does not bundle or download a webfont and does not depend on a
runtime font for the logo or icons. All wordmarks and brand glyphs are vector
paths; the supplied wordmark artwork keeps its existing lowercase path
geometry and is never retyped to change display casing.

- **Documentation and desktop prose:** use the platform system UI stack, for
  example `system-ui, -apple-system, "Segoe UI", Roboto, "Noto Sans", sans-serif`.
- **Code, configuration and terminal examples:** use the platform monospace
  stack, for example `ui-monospace, SFMono-Regular, Menlo, Consolas, "Liberation Mono", monospace`.
- **Android:** use the platform Material typography and system fonts; do not
  ship a custom font to imitate the wordmark. Honor system font scale.
- **Terminal:** use the user's configured terminal font. Do not assume a
  particular glyph width, color depth or Unicode coverage.
- **SVG:** convert any display text to paths before committing a brand SVG.
  Do not add `<text>`, `font-family`, `@font-face` or remote font references.

No external font CDN, icon webfont, CSS import or JavaScript runtime is
permitted for brand presentation in documentation or applications.

## Iconography

Use the families documented in [iconography](ICONOGRAPHY.md): brand symbols,
application icons, scalable action icons, monochrome status icons and legacy
platform derivatives. Keep the 24×24 design grid, consistent stroke/fill
rules, accessible labels and platform tinting. Never mix an unrelated icon set
into a primary brand surface. No runtime icon-font dependency is allowed.

## Themes and color modes

- **Light and dark:** use the semantic light or dark token set; do not
  automatically invert logo colors, which would break the teal/blue/navy
  relationships.
- **OLED black:** use the canonical `oled` token set. It keeps raised
  containers, outlines and accents distinct while background, surface and the
  lowest container are pure black. Do not put a dark wordmark directly on a
  black surface.
- **High contrast:** use the canonical `high-contrast` token set (TUI
  `contrast`, Android `HighContrast` overlay) and the single-ink
  `logo-high-contrast.svg` / `logo-horizontal-high-contrast.svg` /
  `symbol-high-contrast.svg` assets, which share the navy/white monochrome
  geometry rather than introducing a separate palette. High contrast takes
  precedence over optional dynamic color.
- **Dynamic color (Android):** optional dynamic palette use must retain the
  brand accent identity where supported and must not weaken contrast. High
  contrast overrides dynamic color.
- **Monochrome:** use single-ink variants; static SVG masters use flat opaque
  ink fills with background-coloured node openings, while platform resources
  such as Android monochrome layers provide transparent knockouts. Provide
  text or shape cues when color is unavailable.
- **Documentation:** use `docs/stylesheets/brand.css` derived `--oi-*`
  variables with `prefers-color-scheme` support and a self-contained
  stylesheet.

## Terminal and TUI rules

The terminal identity uses live text `OpenI2Pd`; the bitmap or vector symbol
is not rendered as a terminal image. The optional text assets
`terminal/ascii-logo.txt`, `terminal/unicode-logo.txt`,
`terminal/compact-ascii.txt` and `terminal/compact-unicode.txt` are canonical
text marks for startup/about or documentation contexts and use `OpenI2Pd` in
their visible text. They must never displace functional status text or rely on
Unicode box-drawing support where the terminal cannot render it.

- Respect the user's color capability: truecolor (24-bit), 256-color, 16-color,
  8-color and monochrome fallback strategies are required. Do not emit raw
  escape sequences outside the approved terminal adapter.
- A non-empty `NO_COLOR` environment variable disables color. Monochrome and
  contrast themes add bold, underline, reverse-video and text-label cues.
- Use semantic roles from `assets/branding/design-tokens.json` and the TUI
  theme table; do not hardcode brand hex values in terminal views.
- The TUI supports `auto`, `dark`, `light`, `contrast`, `mono`, `terminal` and
  `compact` choices. `COLORFGBG` is a heuristic, not a guarantee; bars and
  selected rows need explicit readable pairs.
- Optional `OpenI2Pd Mail` (`i2pd-mail`) and `OpenI2Pd IRC` (`i2pd-irc`)
  clients follow the same terminal
  accessibility rules and never ship a bitmap logo. `i2pd-irc` uses the
  `Theme` abstraction; `i2pd-mail` uses direct terminal attributes and
  monochrome-safe marks. They do not require a separate visual identity.
- Documentation and tests must not claim pixel or glyph equivalence across
  terminals.

See `docs/user-guide/tui/themes.md` and
`docs/tui-ipc.md` for the terminal themes and capability table.

## Android Material 3 Expressive rules

Android uses Java 25 and Material 3 Expressive Views (no Kotlin/Compose
migration). Brand assets are input sources for Android vector resources; do
not fetch assets or fonts at runtime.

- **Adaptive icon:** use the standalone symbol inside the adaptive-icon safe
  zone with the canonical `ic-launcher-background` plate and no legacy PNG
  mipmap fallback. Keep foreground and background layers distinct.
- **Monochrome/themed icon:** provide the monochrome layer for Android 13+
  themed icons; it must remain legible as a single tintable shape.
- **Toolbar and About:** use the symbol or horizontal lockup at documented
  sizes, with the app name `OpenI2Pd` and no stretched or recolored mark.
  The About screen preserves license and attribution text.
- **Notifications and Quick Settings tile:** use a monochrome notification or
  tile icon derived from the symbol with the required transparent padding;
  do not use a full-color launcher bitmap.
- **Shortcuts:** static launcher shortcuts use theme-tinted destination vectors
  with translated short/long labels in all four languages; `MainActivity`
  consumes the `OPEN_*` actions with setup-safe routing. No home-screen app
  widget is implemented.
- **Splash:** use the platform splash attributes on API 31+ and the canonical
  launcher plate on earlier supported APIs; respect reduced motion.
- **Appearance:** support system, light, dark, OLED black and high contrast;
  dynamic color is optional and must retain the brand accent where used.
  Motion requires animator capability and the app motion preference.
- **Accessibility:** TalkBack labels, 48 dp touch targets, 3:1 non-text
  contrast, font scaling and all four languages are required. Do not encode
  status in an icon color alone.

The exact resource paths and pending device checks are in
`docs/android-modernization.md`.

## Optional application family

Native mail (`i2pd-mail`) and IRC (`i2pd-irc`) clients are optional
applications available through 4.3.1 opt-in build profiles, not part of the
default packages or older 4.2.0/4.3.0 packages. Visible prose and labels use
`OpenI2Pd Mail` and `OpenI2Pd IRC`, while executables and protocol offer
strings keep their technical names.

The canonical application icon family under
`assets/branding/icons/app/openi2pd-*.svg` covers router, TUI, CLI, torrents,
mail and IRC using the shared navy plate, symbol/palette and consistent
identifiers. Do not invent a second mark or reuse the core symbol for an
unrelated application. Optional apps follow the same terminal, privacy, label
and screenshot hygiene rules as the router. They do not claim ReactOS, FreeDOS
or Windows release support unless validated separately.

## Desktop, Windows and packaging

- The Linux desktop entry keeps `Icon=openi2pd`; its translated `Name` and
  `Comment` labels use `OpenI2Pd`. Packages install the
  canonical symbol as the `openi2pd` hicolor icon and may install raster
  derivatives for sizes that need them.
- `contrib/artwork/open-i2pd-icon.svg` is a byte-identical legacy-filename
  copy of `assets/branding/symbol.svg`; `contrib/artwork/openi2pd-256.png` is
  the 256×256 hicolor derivative. Android's application label, man/CLI/TUI
  live text and About screens use `OpenI2Pd` where text is live.
- The Windows executable and installer icon is `Win32/openi2pd.ico` with
  16, 24, 32, 48, 64, 128 and 256 px entries derived from the symbol.
  Per-executable VERSIONINFO resources exist for `i2pd`, `i2pd-tui`,
  `i2pd-mail` and `i2pd-irc`; distinct `openi2pd-{tui,mail,irc}.ico` binaries
  remain pending generation from the canonical application SVGs, so the
  installer uses a documented fallback to `i2pd.exe` until those files exist.
- Windows PE `ProductName`, `CompanyName` and `FileDescription` resources use
  `OpenI2Pd`. The installer application name, publisher and group label use
  `OpenI2Pd` (publisher: `OpenI2Pd contributors`), and its localized hints
  and Start menu labels use `OpenI2Pd`, `OpenI2Pd TUI`, `OpenI2Pd Mail`,
  `OpenI2Pd IRC`, `OpenI2Pd Manual` and `Readme`; optional Mail/IRC shortcuts
  are created only when their executables exist. The installer directory
  `Open I2Pd`, AppID and `setup_open-i2pd_v...` artifact prefix are frozen
  technical identifiers; do not rename them without an install/upgrade
  migration.
- Preserve `i2pd.service`, `i2pd.conf`, `/etc/i2pd`, `i2pd` binary names and
  package state paths. Distribution package names and conflicts are documented
  in the packaging guides.
- Package and release artwork must be generated from the canonical masters in
  authorized build tooling; do not hand-edit binaries or generate raster icons
  in a static-only documentation session.

## Documentation and GitHub

- The README uses the wide banner `assets/branding/github/banner.svg` (or the
  horizontal lockup when a banner is unavailable) with descriptive alt text.
  Keep the first screen concise and link to installation, platform,
  documentation and design pages.
- MkDocs uses a light-on-dark logo asset on the navy sidebar so the normal
  dark-text lockup never sinks into the background. The favicon and social
  source stay canonical assets.
- The repository social preview source is the canonical vector
  `assets/branding/github/social-preview.svg` at 1280×640. Follow
  `docs/design/SOCIAL-PREVIEW.md` for safe areas, manual upload and
  validation. Authorized manual CI may render that SVG into a downloadable
  `github-social-preview` artifact; never rasterize it locally in a
  static-only session.
- Avoid badge bloat. Prefer text links and local static assets. Never embed
  third-party tracking pixels, counters, remote shields, external fonts or
  animated decorations in docs, README or package metadata.
- Documentation figures and screenshots must use current OpenI2Pd branding
  where replaced, must not expose private identities, paths, keys, tokens or
  personal data, and must not present stale upstream PurpleI2P screenshots as
  current OpenI2Pd UI. Inherited upstream tutorial media is listed in the
  `docs/REBRANDING.md`.

## Experimental ReactOS and FreeDOS constraints

ReactOS and FreeDOS are non-validated experimental boundaries with no release
artwork, package or runtime claim. Do not add platform branding, desktop
icons, color requirements or UI mockups that imply support.

For a future FreeDOS remote client, the only permitted identity adaptation is
plain ASCII text: the `OpenI2Pd` name and, where space allows, the
compact ASCII mark from `terminal/compact-ascii.txt`. Do not require Unicode
box drawing, ANSI color, truecolor, bitmap logos, proportional fonts or
mouse/icon assets. Preserve ASCII degradation without changing stored UTF-8
data on the gateway. No validated FreeDOS visual adaptation exists.

## Misuse

Do not:

- stretch, squash, skew or rotate the mark or lockup;
- recolor individual chevrons or nodes, add gradients, bevels, glows, inner
  shadows, outlines, drop shadows or background textures;
- remove, duplicate or rearrange nodes, chevrons or the central arch;
- place the wordmark over the symbol or put the mark inside another logo;
- substitute `i2pd`, `PurpleI2P`, `open-i2pd`, lowercase `openi2pd` or another
  casing such as `OpenI2pd`, `OpenI2PD` or `Open i2pd` for the product display
  name in visible identity (technical identifiers and supplied artwork are
  separate);
- place a normal dark-wordmark lockup on a navy or black surface, or a light
  lockup on a white surface, without a contrast plate;
- use a screenshot, app icon or badge as the primary logo;
- use the identity to imply endorsement by upstream i2pd, I2P or another
  project;
- add remote assets, tracking, executable SVG content or embedded fonts.

## Accessibility reference

Target WCAG 2.2 Level AA for documentation, desktop/web-adjacent surfaces and
platform accessibility behavior, including:

- 1.4.1 Use of Color and 1.4.11 Non-text Contrast;
- 1.4.3 Contrast (Minimum), with 4.5:1 normal text and 3:1 large text/UI;
- 2.4.7 Focus Visible and 2.4.11 Focus Not Obscured;
- 2.3.3 Animation from Interactions and respect for reduced motion;
- 2.5.8 Target Size (Minimum) and platform touch-target guidance;
- 1.4.4/1.4.10 resizing and text reflow up to 200% where the platform
  supports it;
- accessible names, roles and states for icons and controls, and no
  color-only status.

These are design targets, not a certification claim. Verify with real
assistive technology, contrast measurement and device checks in manual CI.

## Provenance and licensing

- `assets/branding/logo-original.png` is the supplied reference artwork for
  the OpenI2Pd identity. Keep it byte-unchanged; its C2PA/generative-origin
  metadata and pinned SHA-256 are part of the provenance record.
- Vector masters in `assets/branding/` are normalized Bézier reconstructions
  derived from that artwork. They are distributed with the project under the
  same BSD-3-Clause terms as project code unless a separate written license is
  provided; they are not upstream i2pd assets.
- Preserve `LICENSE`, `NOTICE`, `docs/LICENSE`, third-party licenses and
  upstream i2pd attribution. Do not relicense or claim exclusive authorship of
  material whose provenance is recorded differently.
- Derived platform icons and rasters must record their source asset and
  generation method in the asset inventory. Binaries and supplied reference
  images keep their file-header exceptions in `docs/file-headers.md`.

## Governance and validation

1. Canonical assets live under `assets/branding/`; mirror them to
   `docs/assets/branding/` with `tools/scripts/sync-branding-assets.sh` in an
   authorized change environment. Do not run the sync helper or any generator
   from a static-only agent session.
2. `assets/branding/colors.md` is the numeric palette source.
   `colors/palette.json`, `colors/palette.css` and `design-tokens.json` are
   machine-readable exports and must agree with it for the `light`, `dark`,
   `high-contrast` and `oled` theme sets. Platform code and platform resources
   consume semantic tokens, never independent brand hex values.
3. Keep SVG masters as real vector geometry: paths and a `viewBox`, with no
   embedded raster image, data URI, font, text, script or remote reference.
   Do not autotrace pixels into thousands of polygons. SVG accessible
   `<title>` metadata uses `OpenI2Pd`; never alter the supplied wordmark or
   logo path geometry to change casing.
4. Update `docs/branding/assets.md`, the asset inventory and derived-resource
   maps when assets change. Add static checks where practical and record
   visual or device validation separately as pending until it runs in manual
   CI or on a device.
5. The branding validator is a static, read-only check. It validates the
   expanded canonical inventory and recursive mirror equality, SVG vector/
   security constraints and palette fills, aliases and pinned digests,
   palette/design-token JSON/CSS exports, platform palette literals and
   localized desktop/Windows launcher strings (including exact `OpenI2Pd`
   visible labels and frozen technical identifiers) per its source; it does
   not render SVG, inspect raster pixels or prove Android, TUI, desktop,
   MkDocs, store or social-preview rendering.
6. New variants require review against this manual, palette contrast checks,
   asset provenance and the platform owner skills. No agent may self-approve
   visual validation or publish store/social media without the coordinator's
   explicit authorization.

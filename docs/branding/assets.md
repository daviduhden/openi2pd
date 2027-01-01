<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: assets.

Documents project documentation.

-->

# Asset inventory

Canonical assets live at `assets/branding/`. The documentation tree at
`docs/assets/branding/` is a byte-identical site mirror; links in this section
use the mirror. Update canonical files first and mirror them with
`tools/scripts/sync-branding-assets.sh` in an authorized change environment.
Never edit a mirror copy as an independent original.

## Canonical identity assets

| File or directory | Type | Notes |
|---|---|---|
| `logo.svg` | SVG, transparent | Retained vertical lockup, 1254×1254 viewBox |
| `logo-vertical.svg` | SVG, transparent | Documented byte-identical alias of `logo.svg` |
| `wordmark.svg` | SVG, transparent | Standalone supplied wordmark artwork (lowercase path letterforms; not retyped or redesigned) |
| `wordmark-light.svg` | SVG, transparent | Wordmark with light-on-dark fills for navy/dark surfaces |
| `wordmark-monochrome.svg` | SVG, transparent | Single-ink navy wordmark for light backgrounds |
| `logo-horizontal.svg` | SVG, transparent | Retained horizontal lockup, 1280×480 viewBox |
| `logo-horizontal-light.svg` | SVG, transparent | Light-on-dark horizontal lockup for navy/dark surfaces |
| `logo-horizontal-dark.svg` | SVG, transparent | Dark-on-light horizontal lockup for light surfaces |
| `logo-horizontal-monochrome.svg` | SVG, transparent | Single-ink horizontal lockup |
| `logo-horizontal-monochrome-light.svg` | SVG, transparent | Single-ink white horizontal lockup for dark backgrounds |
| `logo-horizontal-high-contrast.svg` | SVG, transparent | High-contrast horizontal lockup on the navy/white monochrome geometry |
| `logo-light.svg` | SVG, transparent | Retained variant for dark backgrounds |
| `logo-dark.svg` | SVG, transparent | Retained variant for light backgrounds |
| `logo-monochrome.svg` | SVG, transparent | Retained single-ink lockup; white node openings |
| `logo-monochrome-light.svg` | SVG, transparent | Monochrome lockup with light-on-dark treatment |
| `logo-high-contrast.svg` | SVG, transparent | High-contrast lockup |
| `symbol.svg` | SVG, transparent | Square 1024×1024 standalone mark |
| `symbol-light.svg`, `symbol-dark.svg` | SVG, transparent | Contrast-specific standalone symbols; `symbol-dark.svg` is the documented byte-identical alias of `symbol.svg` |
| `symbol-monochrome.svg`, `symbol-monochrome-light.svg` | SVG, transparent | Single-ink standalone symbols |
| `symbol-high-contrast.svg` | SVG, transparent | High-contrast standalone symbol on the navy/white monochrome geometry |
| `icon-small.svg` | SVG, 64×64 output, 1024 canonical viewBox | Canonical-symbol export for small UI/launcher use |
| `icon-distribution.svg` | SVG, 512×512 output, 1024 canonical viewBox | Canonical-symbol export for distribution/store/installer generation |
| `icons/app/openi2pd-*.svg` | SVG, 64×64 viewBox | Router, TUI, CLI, torrents, mail and IRC application icons sharing the canonical symbol geometry and navy plate, each with a distinct additive badge |
| `icons/scalable/*.svg` | SVG, 24×24 viewBox | 48 semantic UI/action icons (the existing router/client/status actions plus `dashboard`, `more`, `search`, `reload`, `battery`, `check`, `info`, `graceful`, `logs-empty`, `contacts` and `transfers`) |
| `icons/monochrome/*.svg` | SVG, monochrome | 48-icon tintable UI/status family matching the scalable set for high contrast, themed Android icons and monochrome surfaces |
| `logo.png` | PNG, transparent | Rasterized from `logo.svg` at 1254×1254 |
| `symbol.png` | PNG, transparent | Rasterized from `symbol.svg` at 1024×1024 |
| `logo-original.png` | PNG, RGBA | Supplied original reference, 1254×1254, unchanged with C2PA/generative-origin metadata |
| `colors.md` | Markdown | Canonical color tokens, light/dark/high-contrast/OLED semantic roles and contrast checks |
| `colors/palette.json` | JSON | Machine-readable palette export with `light`, `dark`, `high-contrast` and `oled` theme sets matching `colors.md` |
| `colors/palette.css` | CSS | Palette custom-property export for the four theme sets matching `colors.md` |
| `design-tokens.json` | JSON | Machine-readable design tokens, four color theme sets, role maps and scales |
| `github/banner.svg` | SVG, 1280×360 | README/documentation wide banner source |
| `github/social-preview.svg` | SVG, 1280×640 | Repository social-preview canonical source; authorized manual CI renders `github-social-preview` artifact for manual upload, no local rasterizer |
| `terminal/ascii-logo.txt`, `terminal/unicode-logo.txt` | Text | Optional full text marks with ASCII and Unicode variants |
| `terminal/compact-ascii.txt`, `terminal/compact-unicode.txt` | Text | Optional compact text marks for constrained terminals |
| `guidelines/BRAND-GUIDELINES.md`, `DESIGN-SYSTEM.md`, `ICONOGRAPHY.md` | Markdown | Canonical copies of the guideline pages in `docs/design/` |

SVG masters must contain only vector geometry (paths/shapes, groups, titles
and metadata) and a `viewBox`. Accessible `<title>` strings use exact
`OpenI2Pd` product/application wording (for example `OpenI2Pd logo`,
`OpenI2Pd wordmark`, `OpenI2Pd terminal UI`, `OpenI2Pd Mail`); updating titles
does not authorize changing path geometry, including the supplied lowercase
wordmark letterforms. They must not embed raster images, data URIs,
fonts, live text, scripts, event handlers or remote references. Canonical
brand SVG fills/strokes use explicit palette hex values; `currentColor` is
reserved for inline documentation markup or platform consumers that tint
imported vectors. Do not invent hex values or auto-trace bitmaps into
thousands of polygons.

## Derived distribution assets

| File | Source | Notes |
|---|---|---|
| `docs/img/logo.png` | `assets/branding/logo.svg` | Retained 512×512 documentation header raster; active MkDocs sidebar logo is `assets/branding/logo-horizontal-light.svg` |
| `docs/img/favicon.ico` | `assets/branding/symbol.svg` | 16, 32, 48 and 64 px favicon |
| `contrib/artwork/openi2pd-256.png` | `assets/branding/symbol.svg` | 256×256 hicolor packaging icon |
| `contrib/artwork/open-i2pd-icon.svg` | `assets/branding/symbol.svg` | Legacy packaging filename; byte-identical vector copy. CMake installs the canonical `symbol.svg` as `openi2pd.svg` |
| `Win32/openi2pd.ico` | `assets/branding/symbol.svg` | 16–256 px Windows executable/installer icon (16, 24, 32, 48, 64, 128, 256) |
| `Win32/Resource.rc`, `Win32/Resource.rc2` | `Win32/openi2pd.ico` | Windows router icon/version resources; `Resource.rc` includes `Resource.rc2` |
| `Win32/ResourceTui.rc2`, `Win32/ResourceMail.rc2`, `Win32/ResourceIrc.rc2` | `assets/branding/icons/app/openi2pd-{tui,mail,irc}.svg` / `Win32/openi2pd.ico` fallback | Per-application Windows VERSIONINFO and conditional icon resources for `i2pd-tui`, `i2pd-mail` and `i2pd-irc`; distinct `openi2pd-{tui,mail,irc}.ico` files remain pending generation and embed the interim `openi2pd.ico` when absent |
| Android `mipmap-anydpi/ic_launcher.xml`, `mipmap-anydpi-v33/ic_launcher.xml` | `assets/branding/symbol.svg` / icon sources | Adaptive and Android 13+ themed icon (minSdk 29; no legacy PNG mipmaps) |
| Android `drawable/ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml` | `assets/branding/symbol.svg` / icon sources | Adaptive and themed icon layers |
| Android `drawable/ic_logo*.xml` | `assets/branding/symbol.svg` / icon sources | In-app, toolbar, notification and tile marks |
| `docs/assets/branding/**` | `assets/branding/**` | Byte-identical MkDocs publication mirror, including `guidelines/` |

The [desktop entry](../../contrib/openi2pd.desktop) starts `i2pd-tui`
in a terminal. Its translated labels use `OpenI2Pd` and refer to the
OpenI2Pd router; the `Icon=openi2pd` icon name stays a technical identifier.
The [Windows installer](../packaging/WINDOWS.md#start-menu-and-desktop-languages)
uses consistent shortcut filenames across languages: `OpenI2Pd`,
`OpenI2Pd TUI`, `OpenI2Pd Mail`, `OpenI2Pd IRC`, `OpenI2Pd Manual` and
`Readme`; PE `ProductName`, `CompanyName` and `FileDescription` resources,
the installer application name, publisher (`OpenI2Pd contributors`) and group
use `OpenI2Pd`. Optional-application shortcuts use `createonlyiffileexists`,
`IconFilename` macros `{#I2Pd_TuiIcon}`, `{#I2Pd_MailIcon}` and
`{#I2Pd_IrcIcon}`, and `#ifexist` fallback to `{app}\i2pd.exe` when the
pending distinct `openi2pd-{tui,mail,irc}.ico` files are not generated.
Localized shortcut comments use the `RouterHint`, `ConsoleHint`,
`MailHint`, `IrcHint`, `ManualHint` and `ReadmeHint` messages in English,
Spanish, Russian and Simplified Chinese. Preserve the installer ID,
existing data paths, single-instance window class, `i2pdService` identifier
and technical executable names `i2pd-mail`/`i2pd-irc` when revising visible
text. The frozen installer directory `Open I2Pd` and
`setup_open-i2pd_v...` artifact prefix remain unchanged.

## Mirror workflow

The MkDocs tree carries an exact copy of the canonical branding tree at
`docs/assets/branding/`, including the expanded icon, color, GitHub,
terminal and guideline directories. In an authorized change environment run:

```sh
tools/scripts/sync-branding-assets.sh
```

The helper copies the canonical tree to the mirror and must leave
`logo-original.png` untouched. Do not run it, or any rasterizer/generator, from
a static-only agent session. Review the resulting mirror, the palette/design
token files and the asset inventory together; keep the mirror byte-identical
to `assets/branding/`.

## Regeneration

`logo.png` and `symbol.png` are generated from the SVG masters with
`rsvg-convert` (or an equivalent approved renderer) in authorized tooling. Do
not hand-edit PNGs. Platform icons and rasters are generated from canonical
vector sources and recorded here with their source. Social preview PNGs for
manual GitHub upload are not committed or generated locally by a static
change; the authorized manual-CI `visual-assets` job renders the canonical
`assets/branding/github/social-preview.svg` to
`branding-renders/social-preview.png` and uploads it as the
`github-social-preview` artifact for manual download/upload. The supplied
`logo-original.png` is never overwritten.

## Provenance

The source reference is `logo-original.png` (SHA-256
`9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f`). It is a
supplied raster artwork whose embedded C2PA/generative-origin metadata remains
intact; do not strip metadata, rewrite pixels or alter the pinned digest.
That provenance must be disclosed honestly: no exclusive human-authorship
claim is made for the supplied reference, and the vector masters are
normalized/reconstructed from it as cubic Bézier paths and simplified; they do
not embed the PNG or any font. The artwork was supplied for the OpenI2Pd
project identity. Copyright/license notices for the project code remain in
`LICENSE`; the supplied artwork is distributed with the project under the same
BSD-3-Clause license as the source unless a separate written license is
provided; it is not represented as an upstream i2pd asset. `NOTICE` records
the attribution summary, and [the rebranding audit](../REBRANDING.md) records
the identity lineage and inherited upstream media.

## Static validation

The project branding check can be run in authorized manual CI; a static-only
agent session must not execute it locally:

```sh
perl tools/scripts/validate-branding.pl
```

Current static coverage, as implemented by the script source:

- checks the required expanded asset inventory (retained root masters, new
  logo/symbol/wordmark variants, icon-small/distribution, app and
  scalable/monochrome icon sets, palette/design-token exports, GitHub art,
  terminal text marks, Windows resource scripts and the three guideline
  files) plus the docs mirror, rejecting missing required files and missing,
  different or extra mirror files while preserving the pinned original;
- requires the SVG documents to be standalone vector geometry with `<svg>`,
  `<path>`/shapes and `viewBox` and rejects embedded raster/data URIs, fonts,
  style blocks, gradients, scripts, remote references, `foreignObject` and
  plain text; fills/strokes must use canonical palette values;
- verifies pinned PNG/ICO dimensions, the pinned `logo-original.png` digest,
  and the documented byte-identical aliases (`logo-vertical.svg` to
  `logo.svg`, `symbol-dark.svg` to `symbol.svg`, and the legacy packaging SVG
  copy to `symbol.svg`);
- parses `colors/palette.json`, `colors/palette.css` and `design-tokens.json`
  for the required light, dark, high-contrast and OLED semantic roles, token
  groups, malformed JSON and canonical hex literals, and validates CSS color
  literals in `docs/stylesheets/brand.css` and `palette.css`;
- checks palette literals in Android XML, `tui/Theme.h`,
  `docs/stylesheets/brand.css` and `libi2pd_client/HTTPProxy.cpp` against
  `assets/branding/colors.md`, and checks brand SVG/Android vector fills; and
- validates the localized desktop and Windows shortcut/installer launcher
  strings with exact `OpenI2Pd` visible labels while preserving technical
  identifiers (`Exec`, `Icon`, `AppID`, `DefaultDirName`, setup prefix,
  filenames and paths), Windows resource identity scripts (ProductName,
  CompanyName, FileDescription and installer publisher), conditional
  optional-client icon installation and fallback selection.

The validator is still static only. It does not render SVGs, inspect raster
pixels or validate Android launcher/themed-icon behavior, TUI monochrome/
limited-color rendering, desktop/Windows installer behavior, MkDocs light/
dark themes, store publication or social-preview crops. The manual-CI
`visual-assets` job is the authorized place that renders tracked branding SVGs
and produces the downloadable `github-social-preview` artifact. Remaining
visual/device checks are recorded as pending until executed. Confirm current
coverage from the script source when changing it.

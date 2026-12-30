<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: assets.

Documents project documentation.

-->

# Asset inventory

| File | Type | Notes |
|---|---|---|
| `logo.svg` | SVG, transparent | Full symbol + wordmark, 1254×1254 viewBox |
| `logo.png` | PNG, transparent | Rasterized from `logo.svg` at 1254 px |
| `symbol.svg` | SVG, transparent | Square 1024×1024 standalone mark |
| `symbol.png` | PNG, transparent | Rasterized from `symbol.svg` at 1024 px |
| `logo-horizontal.svg` | SVG, transparent | Symbol + wordmark, 1280×480 viewBox |
| `logo-monochrome.svg` | SVG, transparent | Single navy ink; white node openings |
| `logo-light.svg` | SVG, transparent | For dark backgrounds |
| `logo-dark.svg` | SVG, transparent | Normal lockup for light backgrounds |
| `logo-original.png` | PNG, RGBA | Supplied original reference, unchanged |
| `colors.md` | Markdown | Canonical color tokens and contrast checks |

Derived distribution assets:

| File | Source | Notes |
|---|---|---|
| `docs/img/logo.png` | `assets/branding/logo.svg` | 512×512 documentation header |
| `docs/img/favicon.ico` | `assets/branding/symbol.svg` | 16, 32, 48 and 64 px favicon |
| `contrib/artwork/openi2pd-256.png` | `assets/branding/symbol.svg` | 256×256 hicolor packaging icon |
| `contrib/artwork/open-i2pd-icon.svg` | `assets/branding/symbol.svg` | Legacy packaging filename; byte-identical vector copy. CMake installs the canonical `symbol.svg` as `openi2pd.svg` |
| `Win32/openi2pd.ico` | `assets/branding/symbol.svg` | 16–256 px Windows executable/installer icon |
| Android `mipmap-anydpi/ic_launcher.xml`, `mipmap-anydpi-v33/ic_launcher.xml` | `assets/branding/symbol.svg` | Adaptive and Android 13 themed icon (minSdk 29; no legacy PNG mipmaps) |
| Android `drawable/ic_launcher_foreground.xml`, `ic_launcher_monochrome.xml` | `assets/branding/symbol.svg` | Adaptive/themed icon layers |
| Android `drawable/ic_logo*.xml` | `assets/branding/symbol.svg` | In-app/notification marks |

The SVGs contain only vector paths, groups, titles and metadata. They must
not embed raster images, fonts, text, scripts or remote references.

The [desktop entry](../../contrib/openi2pd.desktop) starts `i2pd-tui`
in a terminal. Its translated labels refer to the openi2pd router and
the icon name stays `openi2pd`. The [Windows installer](../packaging/WINDOWS.md#start-menu-and-desktop-languages)
uses consistent shortcut filenames across languages. Preserve the
installer ID, existing data paths, single-instance window class and
`i2pdService` identifier when revising visible text.

## Regeneration

`logo.png` and `symbol.png` are generated from the SVG masters with
`rsvg-convert` (or an equivalent renderer). Do not hand-edit PNGs. The original
reference is never overwritten.

The MkDocs tree carries an exact copy of the canonical branding tree at
`docs/assets/branding/` (SVGs, PNGs and `colors.md`). Update all mirrored files
together; the branding validator compares every file and rejects drift.

## Provenance

The original supplied reference is `logo-original.png` (SHA-256
`9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f`).
The SVG masters were reconstructed from that artwork as cubic Bézier paths and
simplified; they do not embed the PNG or any font. The artwork was supplied for
the openi2pd project identity. Copyright/license notices for the project code
remain in `LICENSE`; the supplied artwork is distributed with the project under the same
BSD-3-Clause license as the source unless a separate written license is
provided; it is not represented as an upstream i2pd asset.

## Static validation

```sh
perl tools/scripts/validate-branding.pl
```

This checks the required files and MkDocs mirror; requires every SVG to have
`<svg>`, `<path>` and `viewBox` geometry and rejects `<image>`, `data:image`,
`<text>`, `@font-face`, `font-family`, `<script>` and remote `xlink:href`
references; verifies master, packaging, documentation and Windows PNG/ICO
dimensions and the pinned `logo-original.png` digest; requires the packaging
SVG copy and MkDocs branding tree to be byte-identical to their canonical
masters; checks brand SVG and Android vector fills; and rejects Android theme,
TUI, documentation CSS and HTTP proxy colours absent from the canonical
palette. It does not validate raster pixels or Android, TUI and MkDocs
rendering, and does not replace visual or device checks.

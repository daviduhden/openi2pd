<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd branding asset and validation map.
-->
# Brand asset and validation map

Use with `SKILL.md`. Canonical assets are under `assets/branding/`; the
documentation mirror is `docs/assets/branding/`.

## Asset families

| Family | Paths | Consumers |
|---|---|---|
| Retained root masters | `logo.svg`, `logo.png`, `symbol.svg`, `symbol.png`, `logo-horizontal.svg`, `logo-light.svg`, `logo-dark.svg`, `logo-monochrome.svg` | Existing docs, Android launcher/logo vectors, packaging and Windows ICO generation |
| Wordmark variants | `wordmark.svg`, `wordmark-light.svg` (light-on-dark fills), `wordmark-monochrome.svg` (single-ink navy) | Text-forward surfaces, nav/README placement, high-contrast print |
| Expanded lockups | `logo-vertical.svg`, `logo-horizontal-{light,dark,monochrome}.svg`, `logo-horizontal-monochrome-light.svg`, `logo-horizontal-high-contrast.svg`, `logo-monochrome-light.svg`, `logo-high-contrast.svg` | README/docs, print/high contrast, theme-aware surfaces |
| Symbol variants | `symbol-{light,dark,monochrome,monochrome-light}.svg`, `symbol-high-contrast.svg`, `icon-small.svg`, `icon-distribution.svg` | Compact headers, favicons, launcher/package generation |
| Icon families | `icons/app/openi2pd-{router,tui,cli,torrents,mail,irc}.svg` (64×64 navy plate, canonical symbol geometry, additive badge), `icons/scalable/*.svg` (48 semantic icons), `icons/monochrome/*.svg` (48 matching tintable icons) | Desktop/docs actions, status/notification/tile icons, platform adaptation sources; Android action/shortcut drawables may be Material-style adaptations rather than direct exports; app badges are additive |
| Tokens | `colors.md`, `colors/palette.json`, `colors/palette.css`, `design-tokens.json` | Four theme sets (`light`, `dark`, `high-contrast`, `oled`), platform palettes, docs `--oi-*` color and `--oi-font-*` typography CSS, design tooling |
| GitHub art | `github/banner.svg`, `github/social-preview.svg` | README banner and social-preview source; raster generation only in authorized CI, explicit authorization for upload |
| Terminal text | `terminal/{ascii-logo,unicode-logo,compact-ascii,compact-unicode}.txt` | Optional TUI/docs text identity with ASCII fallback; `tui/Branding.h` mirrors the lines without the final newline |
| Guidelines | `guidelines/{BRAND-GUIDELINES,DESIGN-SYSTEM,ICONOGRAPHY}.md` | Byte-identical canonical copies of `docs/design/` pages |
| Supplied reference | `logo-original.png` | Untouched provenance reference with C2PA/generative-origin metadata and pinned SHA-256 |

The eleven added semantic icons in both `scalable/` and `monochrome/` are
`battery`, `check`, `contacts`, `dashboard`, `graceful`, `info`, `logs-empty`,
`more`, `reload`, `search` and `transfers`.

## Mirror and generated assets

- Synchronize `docs/assets/branding/` with `tools/scripts/sync-branding-assets.sh`
  only in an authorized environment; static-only agents inspect only.
- Derived platform files: `docs/img/logo.png`, `docs/img/favicon.ico`,
  `contrib/artwork/open-i2pd-icon.svg` (byte-identical legacy filename copy of
  `symbol.svg`), `contrib/artwork/openi2pd-256.png`, `Win32/openi2pd.ico` and
  Android resources. Android launcher/splash/toolbar/notification/tile vectors
  (`ic_launcher_foreground`, `ic_launcher_monochrome`, `ic_logo`,
  `ic_logo_monochrome`, `bg_logo_plate`) derive from `symbol.svg`; Android
  `ic_*.xml` action and shortcut drawables are Material-style theme-tinted
  vectors and are not all canonical family exports.
- Windows resource scripts `Win32/Resource.rc2` (router) and
  `Win32/Resource{Tui,Mail,Irc}.rc2` add per-executable `VERSIONINFO` from
  `libi2pd/version.h` when CMake finds an RC compiler; all currently select
  `Win32/openi2pd.ico` as the interim icon. Distinct
  `Win32/openi2pd-{tui,mail,irc}.ico` binaries are pending
  generation from `assets/branding/icons/app/openi2pd-{tui,mail,irc}.svg` in
  authorized tooling; when present, `I2PD_APP_ICON_{TUI,MAIL,IRC}` selects them
  and `build/win_installer.iss` installs and prefers them, otherwise installer
  shortcuts fall back to the `i2pd.exe` icon. The installer identity and
  artifact names stay unchanged.
- Do not hand-edit PNG/ICO resources; generate from vector masters in
  authorized tooling and record dimensions/source.
- `contrib/openi2pd.metainfo.xml` AppStream metadata carries localized
  summary/description text in English, Spanish, Russian and Simplified Chinese;
  validate it with the packaging/manual CI `appstreamcli` lane, not locally.
- `debian/copyright` attributes `assets/branding/*` and
  `docs/assets/branding/*` to David Uhden Collado and OpenI2Pd project
  contributors under BSD-3-Clause, noting the artwork is OpenI2Pd-provided and
  not upstream i2pd assets.
- Display-name policy: current human-readable text, localized metadata and
  accessible labels use exact `OpenI2Pd`; technical identifiers, filenames,
  package names and existing `OpenI2Pd` identifiers keep their spelling and
  are never global-replaced; historical records retain original spelling.
  Keep the supplied canonical vector wordmark/logo artwork and
  `logo-original.png` unchanged (no redesign or wordmark retyping in this
  release); terminal live-text marks and SVG accessible titles use
  `OpenI2Pd`. Social-preview raster generation occurs only in authorized CI.

## Validation ownership

- `tools/scripts/validate-branding.pl`: static expanded inventory and
  recursive mirror equality, SVG vector/security constraints and canonical
  fills, aliases/pinned digests, required `light`/`dark`/`high-contrast`/`oled`
  semantic roles and token groups in palette JSON/CSS and design-tokens JSON,
  CSS color literals, platform palette literals, generic Android action icons
  intentionally skipped from fill checks, localized desktop/Windows launcher
  strings; current coverage is defined by its source, not by this summary.
  It does not check typography CSS parity, PE resources, AppStream metadata or
  rendering.
- `tools/scripts/check-doc-links.pl` and `tools/scripts/check-doc-nav.pl`:
  Markdown links/anchors, MkDocs nav targets and allowlist.
- Manual pending checks: actual SVG/PNG rendering, contrast measurement,
  MkDocs light/dark pages and typography, GitHub light/dark README and social
  crop, Windows PE resources/shortcut icon fallbacks/installer, Linux desktop
  icons, AppStream validation and Android device/launcher/themes/shortcuts.

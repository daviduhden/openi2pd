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
| Retained root masters | `logo.svg`, `logo.png`, `symbol.svg`, `symbol.png`, `logo-horizontal.svg`, `logo-light.svg`, `logo-dark.svg`, `logo-monochrome.svg` | Existing docs, Android vectors, packaging and Windows ICO generation |
| Expanded lockups | `wordmark.svg`, `logo-vertical.svg`, `logo-horizontal-{light,dark,monochrome}.svg`, `logo-monochrome-light.svg`, `logo-high-contrast.svg` | README/docs, print/high contrast, theme-aware surfaces |
| Symbol variants | `symbol-{light,dark,monochrome,monochrome-light}.svg`, `icon-small.svg`, `icon-distribution.svg` | Compact headers, favicons, launcher/package generation |
| Icon families | `icons/app/openi2pd-*.svg`, `icons/scalable/*.svg`, `icons/monochrome/*.svg` | Android, desktop/docs actions, status/notification/tile icons |
| Tokens | `colors.md`, `colors/palette.json`, `colors/palette.css`, `design-tokens.json` | Platform palettes, docs CSS, design tooling |
| GitHub art | `github/banner.svg`, `github/social-preview.svg` | README banner and manual social preview upload source |
| Terminal text | `terminal/{ascii,unicode,compact-ascii,compact-unicode}.txt` | Optional TUI/docs text identity with ASCII fallback |
| Guidelines | `guidelines/{BRAND-GUIDELINES,DESIGN-SYSTEM,ICONOGRAPHY}.md` | Byte-identical canonical copies of `docs/design/` pages |
| Supplied reference | `logo-original.png` | Untouched provenance reference with C2PA/generative-origin metadata and pinned SHA-256 |

## Mirror and generated assets

- Synchronize `docs/assets/branding/` with `tools/scripts/sync-branding-assets.sh`
  only in an authorized environment; static-only agents inspect only.
- Derived platform files: `docs/img/logo.png`, `docs/img/favicon.ico`,
  `contrib/artwork/open-i2pd-icon.svg` (byte-identical legacy filename copy of
  `symbol.svg`), `contrib/artwork/openi2pd-256.png`, `Win32/openi2pd.ico` and
  Android vector/mipmap resources.
- Do not hand-edit PNG/ICO resources; generate from vector masters in
  authorized tooling and record dimensions/source.

## Validation ownership

- `tools/scripts/validate-branding.pl`: static expanded inventory and
  recursive mirror equality, SVG vector/security constraints and fills,
  aliases/pinned digests, palette/design-token JSON and CSS literals, platform
  palette literals and localized launcher strings; current coverage is defined
  by its source, not by this summary.
- `tools/scripts/check-doc-links.pl` and `tools/scripts/check-doc-nav.pl`:
  Markdown links/anchors, MkDocs nav targets and allowlist.
- Manual pending checks: actual SVG/PNG rendering, contrast measurement,
  MkDocs light/dark pages, GitHub light/dark README and social crop, Windows
  shortcuts/installer, Linux desktop icons and Android device/launcher themes.

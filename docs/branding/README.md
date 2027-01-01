<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents project documentation.

-->

# OpenI2Pd visual identity

OpenI2Pd uses a geometric node/tunnel emblem and the supplied lowercase
wordmark artwork. The supplied vector wordmark paths retain their existing
lowercase letterforms; do not retype, re-case or redesign them. `OpenI2Pd`
(`O-p-e-n-I-2-P-d`) is the official product display name in human-readable
prose, UI and metadata; lowercase `openi2pd` technical identifiers, filenames,
package/artifact/URL IDs and token keys remain unchanged, and historical
records keep their original spelling. The
three interlaced chevrons represent the three layers of the I2P network path;
the white nodes mark participating routers and the central arch represents an
encrypted tunnel endpoint. The mark is abstract: it does not depict a
particular transport or protocol.

The complete visual identity manual is in
[brand guidelines](../design/BRAND-GUIDELINES.md), with the
[design system](../design/DESIGN-SYSTEM.md),
[iconography](../design/ICONOGRAPHY.md) and
[social preview guide](../design/SOCIAL-PREVIEW.md).

## Canonical sources and the documentation mirror

Canonical assets live in the repository at `assets/branding/`. The published
documentation tree carries a byte-identical mirror at `docs/assets/branding/`
so relative documentation links work without a runtime plugin. The links in
this documentation section point to the mirrored copies; always edit the
canonical source and synchronize the mirror with
`tools/scripts/sync-branding-assets.sh` in an authorized change environment.

The identity manual copies are mirrored as
`assets/branding/guidelines/{BRAND-GUIDELINES.md,DESIGN-SYSTEM.md,ICONOGRAPHY.md}`
and `docs/assets/branding/guidelines/`. Do not edit the mirror as an
independent original.

## Canonical assets

| Purpose | Asset |
|---|---|
| Primary vertical lockup | [`assets/branding/logo-vertical.svg`](../assets/branding/logo-vertical.svg) (byte-identical alias of `logo.svg`) |
| Retained vertical lockup | [`assets/branding/logo.svg`](../assets/branding/logo.svg) |
| Wordmark | [`assets/branding/wordmark.svg`](../assets/branding/wordmark.svg) |
| Wordmark for dark backgrounds | [`assets/branding/wordmark-light.svg`](../assets/branding/wordmark-light.svg) |
| Monochrome wordmark | [`assets/branding/wordmark-monochrome.svg`](../assets/branding/wordmark-monochrome.svg) |
| Horizontal lockup (transparent) | [`assets/branding/logo-horizontal.svg`](../assets/branding/logo-horizontal.svg) |
| Horizontal lockup for light backgrounds | [`assets/branding/logo-horizontal-dark.svg`](../assets/branding/logo-horizontal-dark.svg) |
| Horizontal lockup for dark backgrounds | [`assets/branding/logo-horizontal-light.svg`](../assets/branding/logo-horizontal-light.svg) |
| Horizontal monochrome lockup | [`assets/branding/logo-horizontal-monochrome.svg`](../assets/branding/logo-horizontal-monochrome.svg) |
| Horizontal monochrome lockup for dark backgrounds | [`assets/branding/logo-horizontal-monochrome-light.svg`](../assets/branding/logo-horizontal-monochrome-light.svg) |
| High-contrast horizontal lockup | [`assets/branding/logo-horizontal-high-contrast.svg`](../assets/branding/logo-horizontal-high-contrast.svg) |
| Standalone symbol | [`assets/branding/symbol.svg`](../assets/branding/symbol.svg) |
| Symbol for light backgrounds | [`assets/branding/symbol-dark.svg`](../assets/branding/symbol-dark.svg) (byte-identical alias of `symbol.svg`) |
| Symbol for dark backgrounds | [`assets/branding/symbol-light.svg`](../assets/branding/symbol-light.svg) |
| Monochrome symbol | [`assets/branding/symbol-monochrome.svg`](../assets/branding/symbol-monochrome.svg) |
| Monochrome symbol for dark backgrounds | [`assets/branding/symbol-monochrome-light.svg`](../assets/branding/symbol-monochrome-light.svg) |
| Monochrome lockup for dark backgrounds | [`assets/branding/logo-monochrome-light.svg`](../assets/branding/logo-monochrome-light.svg) |
| High-contrast lockup | [`assets/branding/logo-high-contrast.svg`](../assets/branding/logo-high-contrast.svg) |
| High-contrast symbol | [`assets/branding/symbol-high-contrast.svg`](../assets/branding/symbol-high-contrast.svg) |
| Compact small-size symbol | [`assets/branding/icon-small.svg`](../assets/branding/icon-small.svg) |
| Distribution icon source | [`assets/branding/icon-distribution.svg`](../assets/branding/icon-distribution.svg) |
| Application icon family | [`assets/branding/icons/app/`](../assets/branding/icons/app/) |
| Scalable UI icons | [`assets/branding/icons/scalable/`](../assets/branding/icons/scalable/) |
| Monochrome UI/status icons | [`assets/branding/icons/monochrome/`](../assets/branding/icons/monochrome/) |
| Palette exports | [`assets/branding/colors/palette.json`](../assets/branding/colors/palette.json), [`palette.css`](../assets/branding/colors/palette.css), [`design-tokens.json`](../assets/branding/design-tokens.json) |
| GitHub banner and social preview | [`assets/branding/github/banner.svg`](../assets/branding/github/banner.svg), [`social-preview.svg`](../assets/branding/github/social-preview.svg) |
| Terminal text marks | [`assets/branding/terminal/`](../assets/branding/terminal/) |
| Rasterized lockup | [`assets/branding/logo.png`](../assets/branding/logo.png) |
| Small raster symbol | [`assets/branding/symbol.png`](../assets/branding/symbol.png) |
| Original supplied raster reference | [`assets/branding/logo-original.png`](../assets/branding/logo-original.png) |
| Color source of truth | [`assets/branding/colors.md`](../assets/branding/colors.md) |

All SVG masters contain real `path`/shape geometry and a `viewBox`. Their
accessible `<title>` metadata uses `OpenI2Pd` product/application names
without altering path geometry. They do not embed a PNG, live text, a font,
script or remote reference and do not require a font at render time.
`logo.png` and `symbol.png` are derived from the SVG masters;
`logo-original.png` is the supplied reference and must remain byte-unchanged.
Legacy root names are retained for existing consumers; use the explicit
light/dark/monochrome/high-contrast variants for new placements.

See [colors](colors.md), [logo usage](logo-usage.md),
[asset inventory and validation](assets.md), the
[rebranding audit](../REBRANDING.md) and the
[brand guidelines](../design/BRAND-GUIDELINES.md) for provenance, placement
and validation state.

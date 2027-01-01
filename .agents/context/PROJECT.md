<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Project identity

OpenI2Pd is a native fork of PurpleI2P/i2pd. The router executable and
service retain `i2pd`. Check distribution names separately, including
`openi2pd` on Arch. Preserve data paths, the open-i2pd
journal identifier and dev.uhden.i2pd application ID. A branding edit
cannot authorize a migration.

Use the official assets under `assets/branding/`. Keep the
`docs/assets/branding/` mirror (including `guidelines/`) byte-identical via the
authorized sync workflow; never edit the mirror or `logo-original.png`
independently. The visual manual is in `docs/design/` and mirrored under
`assets/branding/guidelines/`. `assets/branding/colors.md` is the numeric
palette source; platform files consume semantic tokens. Preserve LICENSE,
NOTICE, C2PA/generative-origin provenance and third-party terms. For
contributor-facing material use the [public index](../../docs/index.md).
Write technical prose and comments in US English. Keep protocol tokens and
technical identifiers unchanged across the English, Spanish, Russian and
Simplified Chinese UI; the official product display name is exact `OpenI2Pd`
in current human-readable documentation, interfaces, localized strings and
store metadata, never translated or recased. Never global-replace lowercase
`openi2pd`: executable/package/path/CMake/IPC/environment (`OPENI2PD_*`)/
repository/artifact/workflow/ID identifiers, `dev.uhden.i2pd`/namespace/
actions/style identifiers, the frozen `open-i2pd` token,
`Openi2pd`/`Openi2pd::` namespaces and existing `OpenI2Pd` technical
identifiers keep their spelling. Historical prose, release notes,
changelog entries, audit/provenance records, prior tags and artifacts retain
their original spelling. Keep the supplied canonical vector wordmark/logo
artwork and `logo-original.png` unchanged (no vector-wordmark redesign or
retyping in this release); terminal live-text marks and SVG accessible titles
use `OpenI2Pd`. Generate social-preview raster artifacts only in authorized
CI; static-only sessions never rasterize, render or upload them.

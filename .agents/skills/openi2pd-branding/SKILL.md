---
name: openi2pd-branding
description: Use when changing the OpenI2Pd visual identity, logo or wordmark variants, palette sources, branding assets or mirror, README banners, social preview, or provenance records, excluding Android screen implementation and terminal theme mechanics.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd branding

Canonical identity files live under `assets/branding/`; `docs/assets/branding/`
is a byte-identical documentation mirror. The human manual is
`docs/design/BRAND-GUIDELINES.md` with mirrored copies under
`assets/branding/guidelines/` and `docs/assets/branding/guidelines/`. Never
redesign the supplied mark, alter `logo-original.png`, or claim exclusive
human authorship of the supplied reference artwork (it retains C2PA and
generative-origin metadata).

## Activate when

Use this skill for `assets/branding/**`, `docs/design/BRAND-GUIDELINES.md`,
`docs/branding/**`, README banner/social-preview guidance, packaging artwork
sources and branding validation/docs mirror work. Use
`openi2pd-design-system` for token/role mapping, `openi2pd-iconography` for
icon families and `openi2pd-documentation` for general docs/licensing
coherence.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The permanent
autonomous policy is in
[`AGENTS.md#permanent-autonomous-development-policy`](../../../AGENTS.md#permanent-autonomous-development-policy);
run several read-only specialists before editing and remember that the local
compiler `-fsyntax-only` and project script/validator/generator restrictions
apply.

## Inspect first

- `assets/branding/` inventory: root legacy assets, `wordmark.svg`,
  `wordmark-light.svg`, `wordmark-monochrome.svg`, `logo-vertical.svg`,
  horizontal/symbol light-dark-monochrome variants, the explicit
  `logo-horizontal-monochrome-light.svg`,
  `logo-horizontal-high-contrast.svg`, `symbol-high-contrast.svg`,
  `logo-high-contrast.svg`, `icon-small.svg`, `icon-distribution.svg`,
  `icons/{app,scalable,monochrome}/` (six app icons on the shared
  symbol-plus-badge design; 48 scalable and 48 monochrome semantic icons),
  `colors/`, `design-tokens.json`, `github/`, `terminal/` and `guidelines/`.
- `assets/branding/colors.md` (numeric palette source) and the
  `assets/branding/colors/palette.json`, `palette.css` and
  `design-tokens.json` exports with the `light`, `dark`, `high-contrast` and
  `oled` theme sets.
- `docs/design/BRAND-GUIDELINES.md`, `docs/design/DESIGN-SYSTEM.md`,
  `docs/design/ICONOGRAPHY.md`, `docs/design/SOCIAL-PREVIEW.md`,
  `docs/branding/*`, `docs/REBRANDING.md`, `docs/assets/README.md`,
  `docs/stylesheets/brand.css`, `docs/mkdocs.yml`,
  `contrib/openi2pd.metainfo.xml` (localized AppStream metadata), `NOTICE` and
  `debian/copyright`.
- Generated platform assets: `contrib/artwork/`, `contrib/openi2pd.desktop`,
  `Win32/openi2pd.ico`, `Win32/Resource.rc2`,
  `Win32/Resource{Tui,Mail,Irc}.rc2` (per-executable `VERSIONINFO` and
  interim icon selection), `docs/img/logo.png`, `docs/img/favicon.ico` and
  Android launcher/vector resources. Distinct
  `Win32/openi2pd-{tui,mail,irc}.ico` binaries are pending generation from
  the canonical application SVGs; the resource scripts and installer use the
  documented `i2pd.exe` icon fallback until they exist.
- `tools/scripts/validate-branding.pl`, `tools/scripts/sync-branding-assets.sh`
  (inspect only; do not run) and the current tests/docs that describe their
  coverage.

## Reference sources

- [`references/brand-assets.md`](references/brand-assets.md) — asset family,
  mirror, provenance and validation map.
- [`../../../docs/design/BRAND-GUIDELINES.md`](../../../docs/design/BRAND-GUIDELINES.md)
  — official visual identity manual.
- [`../../../docs/branding/assets.md`](../../../docs/branding/assets.md) —
  inventory and current validator coverage.
- [`../../../docs/REBRANDING.md`](../../../docs/REBRANDING.md) — inherited
  identifiers/media and provenance decisions.

## Reconnaissance

Apply the preflight and several read-only specialist checks from
[`AGENTS.md`](../../../AGENTS.md#permanent-autonomous-development-policy).
Ask for:

1. every canonical path and its `docs/assets/branding/` mirror consumer;
2. palette/token consistency across `colors.md`, JSON/CSS exports and platform
   files;
3. SVG vector hygiene (paths, viewBox, no raster/text/font/script/remote URL);
4. provenance, license, SHA-256 and C2PA statements;
5. README/docs/packaging/social asset references and alt text;
6. manual visual checks that remain pending.

Do not let specialists run renderers, `validate-branding.pl`,
`sync-branding-assets.sh`, `rsvg-convert` or a compiler `-fsyntax-only`.

## Parallel implementation

- Split logo/palette, docs/navigation, packaging/Windows art and social/banner
  work by disjoint files; one writer owns `assets/branding/colors.md` and any
  shared base SVG.
- Canonical assets under `assets/branding/` are edited first; mirror copies are
  generated byte-identically, never authored independently. Do not let two
  writers update the same mirror tree or validator fixture.
- Coordinate Android icon resources with `openi2pd-android-material-expressive`,
  TUI text marks with `openi2pd-terminal-design`, packaging icons with
  `openi2pd-packaging` and docs/navigation with `openi2pd-documentation`.
- Report proposed tracking rows to the coordinator rather than editing shared
  tracking files.

## Conventions

- Official product display name is `OpenI2Pd` (capital O, lowercase pen,
  capital I, digit 2, capital P, lowercase d; no space/hyphen; never
  translated). Use exact `OpenI2Pd` in current human-readable interfaces and
  documentation: README/docs prose, TUI/CLI/Android/Windows/desktop/installer
  visible labels, dialogs/notifications/About/accessibility text, localized
  strings/store metadata, new release notes/changelog entries and man-page
  visible prose. Technical identifiers retain their existing spelling and are
  never recast by this rule: executable/tool names (`i2pd`, `i2pd-tui`,
  `i2pd-mail`, `i2pd-irc`, `tools/i2pdctl`), package names/revisions,
  configuration/data paths, service/unit/account names, CMake
  targets/options/namespaces, IPC/protocol identifiers, persisted formats,
  environment variables (`OPENI2PD_*`), repository/artifact/workflow names,
  icon/desktop/AppStream IDs, `dev.uhden.i2pd`/namespace/actions/style
  identifiers, Ruby `Openi2pd`/Perl `Openi2pd::` namespaces and existing
  `OpenI2Pd` technical identifiers (`OpenI2PdAndroid`,
  `ThemeOverlay.OpenI2Pd.*`, `Widget.OpenI2Pd.*`). `open-i2pd` is a frozen
  technical token only (syslog identity, Android data directory/log tag,
  retained Windows installer directory/artifact names and legacy packaging
  artwork filename). Never global-replace lowercase `openi2pd`. Historical
  prose, release notes, changelog entries, audit/provenance records, prior
  tags and artifacts retain their original spelling. Keep the supplied
  canonical vector wordmark/logo artwork and `logo-original.png` unchanged (no
  redesign or retyping of the vector wordmark in this release); terminal
  live-text marks and SVG accessible titles use `OpenI2Pd`.
- Numeric palette values live only in `assets/branding/colors.md`; exports
  and platform files must match. The palette and machine exports define four
  theme sets: `light`, `dark`, `high-contrast` and `oled` (OLED uses pure
  black background/surface/lowest container with distinct raised containers
  and outlines; high contrast shares the navy/white geometry and stronger
  roles). Use semantic roles for text/controls; teal and blue are graphic
  accents and do not meet 4.5:1 normal-text contrast on white. Target 4.5:1
  text and 3:1 UI/graphics (WCAG 2.2 AA). `docs/stylesheets/brand.css`
  consumes canonical `--oi-font-*` typography variables derived from
  `design-tokens.json` without importing any font.
- SVG masters must stay real vector geometry with a `viewBox`; no embedded
  raster, `data:image`, `<text>`, `font-family`, `@font-face`, `<script>` or
  remote `xlink:href`. Do not auto-trace pixels into huge polygon counts.
- Provide explicit light/dark/monochrome/high-contrast variants, including
  `wordmark-light.svg`, `wordmark-monochrome.svg`,
  `logo-horizontal-monochrome-light.svg`,
  `logo-horizontal-high-contrast.svg` and `symbol-high-contrast.svg`; do not
  rely on CSS filters or automatic inversion. Keep clear space (~13% symbol
  height) and minimum sizes (vertical 96 px, horizontal 160 px, symbol 16 px,
  wordmark 72 px).
- Application icons (`icons/app/openi2pd-*.svg`) use the shared 64×64 navy
  plate, canonical symbol geometry and one distinct additive badge inside the
  safe area; the badge never replaces or obscures the core mark. Optional
  mail/IRC badges do not imply published release support.
- README uses `assets/branding/github/banner.svg` (or horizontal lockup) with
  alt text; social preview source is 1280×640; raster generation occurs only
  in authorized CI, never locally or in static-only sessions, and upload
  requires explicit authorization. No external fonts, icon fonts, tracking
  pixels, counters, decorative animation or badge bloat.
- Preserve `LICENSE`, `NOTICE`, upstream provenance and technical identifiers.
  `logo-original.png` is byte-unchanged with pinned SHA-256
  `9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f`.
- Screenshot hygiene: no private keys/identities/paths/tokens; no stale purple
  i2pd web-console image presented as current OpenI2Pd UI. Inherited upstream
  media is listed in `docs/REBRANDING.md`.
- `docs/assets/README.md` documents the safe mirror workflow through
  `tools/scripts/sync-branding-assets.sh`; do not run it in a static-only
  session.

## Known issues and decisions

- The validator checks the expanded inventory and recursive mirror, SVG
  vector/security constraints and canonical fills, documented aliases and
  pinned digests, the `light`/`dark`/`high-contrast`/`oled` semantic roles and
  token groups in palette JSON/CSS and `design-tokens.json`, CSS color
  literals, platform palette literals, brand-vector fills, generic theme-tinted
  Android action icons deliberately skipped from fill checks, and localized
  desktop/Windows launcher strings according to its current source. It does
  not validate typography CSS parity, per-executable Windows PE resources,
  AppStream localization, rendering or device behavior; confirm the script
  before claiming coverage.
- `debian/copyright` attributes `assets/branding/*` and the
  `docs/assets/branding/*` mirror to the OpenI2Pd project (David Uhden Collado
  and project contributors) as OpenI2Pd-provided artwork under BSD-3-Clause,
  not upstream i2pd assets. Keep the C2PA/provenance comment and the no
  exclusive human-authorship statement for the supplied `logo-original.png`.
- On Windows builds with a resource compiler, `i2pd.exe`, `i2pd-tui.exe`,
  `i2pd-mail.exe` and `i2pd-irc.exe` embed `VERSIONINFO` resources derived
  from `version.h`; the three client executables currently embed the interim
  `Win32/openi2pd.ico`. Distinct `Win32/openi2pd-{tui,mail,irc}.ico` files are
  pending generation from the canonical application SVGs, and the installer
  falls back to the `i2pd.exe` icon until they exist.
- `contrib/openi2pd.metainfo.xml` carries Spanish, Russian and Simplified
  Chinese `<summary>`/description entries alongside English; AppStream schema
  validation belongs to the packaging/manual CI lane and is not run locally.
- `docs/mkdocs.yml` uses `assets/branding/logo-horizontal-light.svg` on the navy
  Read the Docs sidebar; the body lockup uses a canonical white contrast plate
  in `docs/stylesheets/brand.css` to remain readable in light and dark themes.
- The social preview/banner SVG sources are navy-background 1280×640/1280×360
  path documents; no raster generation is performed locally or in static-only
  sessions; social-preview raster generation occurs only in authorized CI.
- The three guideline files are byte-identical copies in `docs/design/`,
  `assets/branding/guidelines/` and `docs/assets/branding/guidelines/`; keep
  their cross-references working in all locations and keep documentation
  navigation/checker allowlist ownership aligned with the coordinator/validator
  owner.

## Do not

- Do not redesign, stretch, skew, rotate, recolor individual chevrons or add
  gradients/shadows/glows to the official mark.
- Do not modify `logo-original.png`, strip metadata, rewrite PNGs by hand or
  replace the supplied reference with a generated approximation.
- Do not edit validator scripts, tracking files, Android/TUI/i18n/platform
  code or canonical assets outside the assigned scope.
- Do not run compilers, CMake, tests, project scripts, renderers, validators
  or `-fsyntax-only` locally; do not perform Git writes, commits or pushes.
- Do not add remote assets, tracking, executable SVG content, bundled fonts or
  external icon fonts.

## Prepare for CI

- Prepare manual-CI runs of `perl tools/scripts/validate-branding.pl`,
  `perl tools/scripts/check-doc-links.pl docs` and
  `perl tools/scripts/check-doc-nav.pl` without executing them locally.
- Inspect `git diff --check`, relative links, anchor targets, palette/theme
  literals, SVG forbidden elements, PNG/ICO dimensions, Windows resource
  scripts/installer fallback and mirror byte equality by reading files.
- Record visual checks (GitHub light/dark README, social crop, MkDocs light/dark,
  Windows/Linux/Android icon rendering, Windows PE resources, AppStream
  metadata validation, store metadata) as pending manual validation, not as
  performed.

## Tracking

Use the `BRAND`/`LEGAL`/`DOCS` areas and report proposed rows to the
coordinator; subagents do not edit `.agents/tracking/` files. Record exact
source/validation distinction per [AGENTS.md](../../../AGENTS.md).

## References

- [Brand asset and validation map](references/brand-assets.md)
- [Brand guidelines](../../../docs/design/BRAND-GUIDELINES.md)
- [Branding inventory](../../../docs/branding/assets.md)
- [Global policy](../../../AGENTS.md)

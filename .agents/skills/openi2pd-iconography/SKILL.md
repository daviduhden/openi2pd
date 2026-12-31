---
name: openi2pd-iconography
description: Use when changing openi2pd icon families, 24x24 scalable or monochrome icons, application badges, platform icon mappings, tinting or icon accessibility, excluding logo lockup artwork and Android screen code.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd iconography

Icon families live under `assets/branding/icons/` plus `icon-small.svg` and
`icon-distribution.svg`; the human reference is
`docs/design/ICONOGRAPHY.md`. The icon system uses real vector SVG geometry
and platform tinting. No external icon fonts, downloaded packs or runtime
sprite services are allowed.

## Activate when

Use this skill for `assets/branding/icons/**`, icon geometry/stroke/fill
rules, icon sizes/tinting, state icon mapping, optional app badges, platform
icon derivative mappings and icon accessibility labels. Use
`openi2pd-branding` for the primary logo/lockup and provenance, and
`openi2pd-android-material-expressive` for Android UI integration.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first and follow
[`AGENTS.md#permanent-autonomous-development-policy`](../../../AGENTS.md#permanent-autonomous-development-policy).
Use several read-only specialists; local compiler `-fsyntax-only`, builds,
scripts, validators and generators remain forbidden.

## Inspect first

- `assets/branding/icons/app/openi2pd-*.svg` (router, TUI, CLI, torrents,
  mail, IRC), `assets/branding/icons/scalable/*.svg`,
  `assets/branding/icons/monochrome/*.svg`, `icon-small.svg`,
  `icon-distribution.svg` and the symbol/logo variants.
- `docs/design/ICONOGRAPHY.md`, `docs/design/BRAND-GUIDELINES.md`,
  `docs/design/DESIGN-SYSTEM.md` and their guideline mirrors.
- Android vector/mipmap resources, `Win32/openi2pd.ico`,
  `contrib/artwork/`, `docs/img/favicon.ico`, desktop entry, docs/README
  references and the asset inventory `docs/branding/assets.md`.
- `tools/scripts/validate-branding.pl` source for current static coverage
  (inspect only; do not run).

## Reference sources

- [`references/icon-map.md`](references/icon-map.md) — icon family, platform
  mapping and accessibility checklist.
- [`../../../docs/design/ICONOGRAPHY.md`](../../../docs/design/ICONOGRAPHY.md)
  — canonical iconography specification.
- [`../../../docs/design/DESIGN-SYSTEM.md`](../../../docs/design/DESIGN-SYSTEM.md)
  — state/tint/token roles.
- [`../../../docs/branding/assets.md`](../../../docs/branding/assets.md) —
  inventory and validation state.

## Reconnaissance

Apply the preflight with several read-only specialists and inspect:

1. exact family/files, viewBox/grid, stroke/fill, margins and canonical fills;
2. forbidden SVG content (raster, text, font, script, remote URL);
3. platform derivative source mapping (Android adaptive/monochrome/
   notification/tile/shortcuts, Windows ICO, Linux hicolor, docs favicon);
4. optional app badge naming and whether the client is published/validated;
5. accessibility labels/descriptions and 3:1 contrast/target sizes;
6. docs/asset mirror and pending visual/device checks.

Do not let specialists run renderers, `validate-branding.pl`, Gradle,
tests or compilers `-fsyntax-only`.

## Parallel implementation

- Split app icons, scalable action icons, monochrome status icons and
  platform derivative documentation by disjoint files; one writer owns shared
  symbol/icon geometry and the icon inventory.
- Coordinate Android vector resources with the Android owner, favicon/docs
  references with documentation, and packaging/Windows icons with the
  packaging/branding owners.
- Keep every family in the canonical `assets/branding/` tree; mirror only via
  the authorized sync workflow. Do not edit `docs/assets/branding/` directly as
  an original.
- Report tracking proposals to the coordinator.

## Conventions

- Scalable/action icons use a 24×24 `viewBox`, a 24-unit grid, nominal 2-unit
  optical margin, integer/half-unit geometry and consistent stroke (1.5–2
  units, round caps/joins) or filled path style. Monochrome icons are
  single-ink/tintable shapes; brand fills resolve to canonical palette values
  or approved `currentColor`/platform tint behavior.
- Do not mix unrelated icon libraries or inconsistent stroke/fill styles in a
  surface. Add missing icons as reviewed canonical SVGs and inventory entries
  rather than ad-hoc glyphs.
- Keep app icons (`icons/app/openi2pd-*.svg`) on the shared 64×64 plate and
  palette; optional mail/IRC badges are additive inside the safe area and do
  not alter the core mark. Do not imply unpublished or unvalidated support.
- Platform mapping: Android adaptive/foreground/background/API 33+ monochrome,
  monochrome notification and Quick Settings tile, scalable/monochrome
  shortcuts, toolbar/About awareness; Windows ICO 16/24/32/48/64/128/256 px;
  Linux hicolor `openi2pd`; docs favicon; TUI uses semantic roles/text, not
  bitmap icons; FreeDOS ASCII-only/no validated adaptation.
- Provide localized accessible names for meaningful icon controls in all four
  languages; mark decorative icons decorative; never encode state only in
  icon color/shape/animation. Keep 48 dp Android targets, 24 CSS px pointer
  target minimum and 3:1 non-text contrast.
- Screenshot/store/release metadata must not use icons as tracking or claim
  device rendering from static checks.

## Known issues and decisions

- The branding validator checks the expanded canonical/mirror inventory,
  every required scalable/monochrome/app SVG's vector/security constraints and
  canonical fills, and palette/token/literal consistency according to its
  current source; it still does not validate platform rendering, launcher
  masking, notification/tile legibility or TalkBack behavior. Read its source
  and `docs/branding/assets.md`.
- Optional mail/IRC app icons exist in the development tree
  (`openi2pd-mail.svg`, `openi2pd-irc.svg`), but those clients are not part of
  published 4.2.0 packages; avoid store/release claims.
- `icon-small.svg` is a 64×64 compact symbol for small-size identity, distinct
  from the 24×24 action-icon grid.
- ReactOS/FreeDOS have no release iconography or validated adaptation;
  FreeDOS may use only the lowercase `openi2pd` text or
  `terminal/compact-ascii.txt`.
- Static SVG checks do not prove optical alignment, launcher masking,
  notification legibility, themed-icon tinting or TalkBack behavior.

## Do not

- Do not use external icon fonts, remote icon packs, raster icon sprites,
  embedded images, `<text>`, fonts, scripts or remote SVG references.
- Do not recolor individual brand chevrons/nodes or invent non-palette fills.
- Do not create icons that imply validation for published releases, platforms
  or optional clients that lack evidence.
- Do not hand-edit generated PNG/ICO/vector resources or edit the mirror
  independently.
- Do not run compilers, Gradle, renderers, scripts, validators or
  `-fsyntax-only` locally; no Git writes/commits/push.

## Prepare for CI

- Prepare manual-CI view of the branding/link/nav validators and relevant
  Android/TUI/packaging checks without running them locally.
- Inspect SVG geometry and forbidden tags, viewBoxes, palette fills,
  dimensions of generated resources, references, labels and mirror equality
  statically.
- List visual/device icon checks (adaptive/monochrome/themes, notification/
  tile/shortcuts, Windows ICO sizes, Linux icons, docs favicon) as pending.

## Tracking

Use the `BRAND`/Android/packaging/docs areas and report proposed rows to the
coordinator; do not edit tracking files directly. Separate static review from
manual visual/device validation.

## References

- [Icon family and mapping checklist](references/icon-map.md)
- [Iconography](../../../docs/design/ICONOGRAPHY.md)
- [Brand guidelines](../../../docs/design/BRAND-GUIDELINES.md)
- [Global policy](../../../AGENTS.md)

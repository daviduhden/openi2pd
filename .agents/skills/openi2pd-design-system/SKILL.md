---
name: openi2pd-design-system
description: Use when changing openi2pd design tokens, semantic color roles, typography, spacing, shape, elevation, motion or state mappings across docs CSS, Android, TUI or packaging, excluding logo artwork production and icon drawing.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd design system

The design system lives in `docs/design/DESIGN-SYSTEM.md` with canonical
machine-readable tokens in `assets/branding/design-tokens.json` and palette
exports under `assets/branding/colors/`. `assets/branding/colors.md` is the
numeric source; platform files consume semantic roles and keep the palette
centralized.

## Activate when

Use this skill for token/color-role changes, `docs/stylesheets/brand.css`,
design-system documentation, theme/state mapping, spacing/shape/motion
specifications, and cross-platform role mapping. Use `openi2pd-branding` for
logo/provenance changes, `openi2pd-android-material-expressive` for Android
screen implementation, `openi2pd-terminal-design` for terminal theme handling
and `openi2pd-iconography` for icon geometry/families.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first and follow
[`AGENTS.md#permanent-autonomous-development-policy`](../../../AGENTS.md#permanent-autonomous-development-policy).
Run several read-only specialists and keep the static-only ban on local
compiler `-fsyntax-only`, builds, scripts, validators and generators.

## Inspect first

- `assets/branding/colors.md`, `assets/branding/colors/palette.json`,
  `assets/branding/colors/palette.css`, `assets/branding/design-tokens.json`.
- `docs/design/DESIGN-SYSTEM.md`,
  `assets/branding/guidelines/DESIGN-SYSTEM.md` and
  `docs/assets/branding/guidelines/DESIGN-SYSTEM.md` (byte-identical copies);
  `docs/stylesheets/brand.css`, `docs/mkdocs.yml`.
- `docs/user-guide/tui/themes.md`, `docs/tui-ipc.md` (`tui/Theme.h` contract),
  `android/app/src/main/res/values*/colors.xml` and styles,
  `libi2pd_client/HTTPProxy.cpp`, packaging/Windows defaults.
- `docs/testing.md`, `docs/branding/colors.md`, `docs/branding/assets.md` and
  current validation notes.

## Reference sources

- [`references/design-tokens.md`](references/design-tokens.md) — token,
  contrast, state and platform mapping checklist.
- [`../../../docs/design/DESIGN-SYSTEM.md`](../../../docs/design/DESIGN-SYSTEM.md)
  — normative design-system specification.
- [`../../../docs/design/BRAND-GUIDELINES.md`](../../../docs/design/BRAND-GUIDELINES.md)
  — visual identity constraints.
- [`../../../docs/branding/colors.md`](../../../docs/branding/colors.md) —
  documentation palette summary and canonical pointer.

## Reconnaissance

Apply the preflight with several read-only specialists and check:

1. canonical palette rows versus every platform literal/export;
2. light/dark/OLED/high-contrast/dynamic role completeness;
3. contrast pairs (4.5:1 text, 3:1 UI/graphics/focus) and non-color cues;
4. docs CSS self-containment (no external fonts/scripts/rgba literals);
5. TUI fallback roles and Android Material attribute mapping;
6. documentation anchors, mirror copies and pending visual checks.

Ask for exact files and values; do not let specialists run validators,
renderers, Gradle, ncurses or compilers `-fsyntax-only`.

## Parallel implementation

- Split palette/export changes, docs CSS, TUI theme and Android theme
  mapping into separate files; one writer owns `colors.md` and
  `design-tokens.json`.
- Keep the three design-system guideline copies byte-identical; update
  `docs/design/DESIGN-SYSTEM.md` first then copy in authorized editing.
- Android resource changes belong to the Android owner after the role contract
  is fixed; TUI role behavior belongs to the TUI owner.
- Report tracking proposals to the coordinator; do not edit shared tracking.

## Conventions

- Never introduce a hex color not present in `assets/branding/colors.md`.
  Platform code uses semantic `--oi-*`, Android theme attributes, `ThemeRole`
  or equivalent role names. Approximate ANSI/8/16-color values are documented
  approximations, not brand tokens.
- Keep light and dark role sets complete. Maintain doc CSS using variables
  derived from canonical palette values, including contrast plates via a
  canonical token; use `color-mix`/variables rather than raw `rgba`/hex
  literals. No external font/script imports.
- Use the platform system UI/monospace stacks and platform Windows fonts; never
  bundle a webfont or icon font. Display text in brand SVGs is converted to
  paths.
- Spacing/shape/motion/elevation use the reference scales in the design-system
  doc and token export; motion is functional, optional and disabled by reduced
  motion. Never add decorative animation to docs or brand art.
- States require paired foreground/background roles and non-color cues; focus
  rings are visible (2 px outline, offset) and at least 3:1 against adjacent
  colors. Disabled content has explanatory text where needed.
- Android mapping: `colorPrimary`/`onPrimary` -> `primary`/`on-primary`, etc.;
  high contrast overrides optional dynamic color; dynamic color preserves
  brand accent contrast. OLED keeps raised surfaces distinct from black.
- TUI mapping uses `on-surface`, `surface-variant`, `selected`,
  `primary-container`, `focus`/`on-secondary`, errors/warnings/success and
  text cues; respect `NO_COLOR` and monochrome/8/16/256/truecolor fallbacks.
- Keep `docs/design/DESIGN-SYSTEM.md` and its guideline mirrors identical; keep
  cross-references valid from both `docs/design/` and the mirrored locations
  (the guideline files use sibling links and code paths for external docs).

## Known issues and decisions

- `docs/stylesheets/brand.css` defines canonical `--oi-*` variables for light
  and dark, derives input/plate/focus tokens, and avoids `#FFFFFF`/`rgba`
  literals outside the canonical variable declarations. The Read the Docs
  sidebar uses the navy token and a light-on-dark logo asset; the content
  lockup uses a canonical white plate class.
- The branding validator's regex checks `--oi-*` hex declarations against
  `colors.md`; keep every value canonical even when adding new derived tokens.
- The design-token JSON/CSS exports, guideline mirrors and expanded palette
  files are validated statically by the branding checker according to its
  current source (roles, token groups, JSON/CSS parsing, canonical literals and
  mirror equality); rendering and device appearance remain manual checks.
- Contrast ratios recorded in `colors.md` are reference pairs; any new pair
  needs its own WCAG calculation and manual rendering check.
- ReactOS/FreeDOS require no design tokens beyond plain ASCII text; do not
  create color, theme or icon requirements for them.

## Do not

- Do not bypass `colors.md` with independent brand hex values, external
  palettes, CSS imports or runtime theme downloads.
- Do not use teal/blue graphic accents as normal-size text on white, or rely
  on color alone for state.
- Do not change protocol/binary/config identifiers or redesign brand artwork
  in a design-system task.
- Do not claim Android/TUI/docs/rendering validation without device/manual
  evidence.
- Do not run compilers, Gradle, ncurses, project scripts, validators,
  renderers or `-fsyntax-only` locally; do not perform Git writes/commits/push.

## Prepare for CI

- Prepare manual-CI runs of `perl tools/scripts/validate-branding.pl`,
  `perl tools/scripts/check-doc-links.pl docs`,
  `perl tools/scripts/check-doc-nav.pl` and the relevant Android/TUI manual
  lanes without executing them locally.
- Inspect CSS/token syntax, test expectations, contrast references, docs
  anchors and mirror equality by static review.
- Record visual/theme/device checks as pending manual validation.

## Tracking

Report `BRAND`/`DOCS`/Android/TUI tracking proposals to the coordinator; do not
edit tracking files directly. Distinguish source review from dynamic evidence.

## References

- [Design token and mapping checklist](references/design-tokens.md)
- [Design system](../../../docs/design/DESIGN-SYSTEM.md)
- [Brand guidelines](../../../docs/design/BRAND-GUIDELINES.md)
- [Global policy](../../../AGENTS.md)

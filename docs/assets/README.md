<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents project documentation.

-->

# Documentation asset mirror

`docs/assets/branding/` is a site-build mirror of the canonical
`assets/branding/` tree. It exists so MkDocs can publish relative links without
a runtime plugin or Python hook.

## Safe mirror workflow

In an authorized change environment, synchronize the mirror from the canonical
tree with:

```sh
tools/scripts/sync-branding-assets.sh
```

Do not run the helper from a static-only agent session. It copies canonical
assets into the documentation mirror; it must preserve the supplied
`logo-original.png` and byte-identical copies. Review the script and the
resulting diff before committing. Do not hand-edit mirror files as independent
originals.

The mirror includes the expanded asset families:

- root logo, symbol, wordmark and high-contrast SVGs plus the retained PNG
  derivatives;
- `colors/` palette exports (`palette.json`, `palette.css`) and
  `design-tokens.json`;
- `icons/app/`, `icons/scalable/` and `icons/monochrome/`;
- `github/` banner and social-preview SVG sources;
- `terminal/` ASCII and Unicode text marks;
- `guidelines/` copies of `BRAND-GUIDELINES.md`, `DESIGN-SYSTEM.md` and
  `ICONOGRAPHY.md` (byte-identical to `docs/design/` and
  `assets/branding/guidelines/`).

The canonical copies and the supplied `logo-original.png` remain at
`assets/branding/`. See the [branding asset inventory](../branding/assets.md)
for provenance, validation scope and pending visual checks, and the
[brand guidelines](../design/BRAND-GUIDELINES.md) for naming and application
rules.

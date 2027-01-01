<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: social preview and README banner.

Source artwork, safe areas, manual upload and validation checklist.
-->

# Social preview and README banner

The GitHub visual sources are canonical vector files under
`assets/branding/github/` and mirrored byte-identically to
`docs/assets/branding/github/` for documentation links:

| Source | Size | Intended surface |
|---|---|---|
| `assets/branding/github/social-preview.svg` | 1280×640 | GitHub repository social preview source (manual upload rasters) |
| `assets/branding/github/banner.svg` | 1280×360 | README and documentation wide banner |
| `assets/branding/logo-horizontal-light.svg` | Vector lockup | Dark/navy banner surfaces |
| `assets/branding/logo-horizontal-dark.svg` | Vector lockup | Light/white banner surfaces |

These files are canonical vector sources, not locally generated PNGs. Do not
run image rasterizers, renderers or project generators in a static-only agent
session. The committed canonical SVG source remains the reviewable master;
authorized manual CI renders
`assets/branding/github/social-preview.svg` at 1280×640 to
`branding-renders/social-preview.png` and uploads it as the
`github-social-preview` workflow artifact for manual download and repository
upload. No local rasterizer is permitted.

## Source composition

Use a calm, high-contrast composition derived from the
[brand guidelines](BRAND-GUIDELINES.md):

- **Background:** canonical navy (`#162737`) or the light surface with the
  dark-wordmark horizontal lockup. Do not use gradients, glows, photographs,
  noise textures or animated elements.
- **Mark:** horizontal lockup with the symbol, teal/blue accents and the
  supplied `OpenI2Pd` wordmark artwork. The canonical vector wordmark paths
  retain their existing lowercase letterforms; do not retype, re-case or
  redesign them. Keep the mark undistorted and inside the safe area. Do not
  recolor chevrons or place the wordmark over the symbol.
- **Supporting text:** keep the copy factual and short, for example a native
  C++23 I2P router line. Convert any display text to vector paths before
  committing the SVG. Brand SVGs must contain real `<path>` geometry and a
  `viewBox`, with no `<text>`, `font-family`, `@font-face`, `<image>`,
  `data:image`, `<script>`, remote `xlink:href` or external fonts.
- **Palette:** use only canonical palette values from
  `assets/branding/colors.md`. Teal and blue are accents, not normal-size text
  colors on a light surface. Text must meet 4.5:1 contrast; meaningful
  graphics and controls meet 3:1.
- **No third-party artwork:** do not use upstream i2pd/PurpleI2P marks,
  third-party icons, stock art or tracking pixels. Preserve OpenI2Pd
  provenance and license terms.

## Safe areas and legibility

- Keep all essential identity and text inside a central safe area with at
  least 64 px margin on the 1280×640 social source and at least 48 px on the
  1280×360 banner. GitHub may crop or display previews at small sizes; nothing
  important should sit near an edge.
- Keep the wordmark and key text large enough to remain readable in a small
  preview thumbnail. Do not shrink the symbol below its documented minimum
  clear-space and size rules.
- Design the banner to stand on its own in both GitHub light and dark themes:
  a solid canonical background plate behind the lockup avoids theme-dependent
  contrast. The README may instead render the horizontal lockup on a white
  contrast plate.
- Provide descriptive alt text. Do not rely on an image to convey essential
  installation or security instructions.

## README banner usage

The repository [README](../../README.md) may reference
`assets/branding/github/banner.svg` (preferred) or the horizontal lockup as
the opening image:

```markdown
![OpenI2Pd — native C++23 I2P router](assets/branding/github/banner.svg)
```

Keep the opening concise: product name, one-sentence description and links to
documentation, installation, platforms and design pages. Avoid badge bloat,
decorative animations, external counters or telemetry images. A badge is
acceptable only when it is local/static or GitHub-native, adds a genuinely
useful fact and contains no remote tracking fetch. Plain Markdown links are
preferred.

## GitHub profile and social preview guidance

- Upload the social preview manually in the repository settings after
  downloading the `github-social-preview` CI artifact rendered from the
  canonical SVG. Source artwork belongs in the repository; do not add upload
  credentials, tokens or generated binaries to a static-only patch.
- Keep the profile/project description consistent with the official display
  name and casing: `OpenI2Pd` (`O-p-e-n-I-2-P-d`). Lowercase `openi2pd`
  technical identifiers, filenames, package/artifact/URL IDs and token keys,
  as well as `i2pd`, `i2pd-tui` and protocol names, remain unchanged; the
  supplied canonical wordmark artwork keeps its existing lowercase path
  geometry and is not retyped or redesigned.
- Do not use remote badge services, pixel counters, "visitor" counters,
  external fonts or third-party tracking images in the README, docs site,
  package metadata or store listings. Do not imply endorsement by upstream
  i2pd or I2P.
- Profile links should point to maintained repository/docs locations. Do not
  invent a live documentation site URL if the project has not published one;
  link to the repository docs tree or local guides.
- Store metadata and screenshots follow the same hygiene: use the canonical
  app name `OpenI2Pd`, current OpenI2Pd imagery, localized store text, and no
  private identities, tokens, personal paths or old purple i2pd web-console
  imagery.

## Manual upload and validation checklist

Static/source review before upload:

- [ ] `assets/branding/github/social-preview.svg` has a 1280×640 `viewBox`
      and `banner.svg` has 1280×360; both use self-contained vector path and
      shape geometry only.
- [ ] `assets/branding/colors.md` palette values are the only fills; contrast
      is 4.5:1 for normal text and 3:1 for meaningful graphics.
- [ ] `assets/branding/` and `docs/assets/branding/` copies are byte-identical
      (use `tools/scripts/sync-branding-assets.sh` only in an authorized
      environment).
- [ ] No legacy i2pd/PurpleI2P mark, embedded raster, font, script, remote
      reference, gradient, glow, shadow or animation is present.
- [ ] README image link resolves, alt text describes the subject, and the
      composition is legible on light and dark GitHub themes.
- [ ] No remote tracking images, counters, badge bloat or invented live site
      URL is introduced.
- [ ] Any raster export is generated in authorized tooling (the manual-CI
      `github-social-preview` artifact from the canonical SVG), inspected for
      the required pixel dimensions and file-size limit, and recorded as
      separate evidence; no raster is generated locally by a static-only
      agent.

Manual visual/upload checks (pending until performed):

- [ ] Download the validated `github-social-preview` CI artifact (rendered
      from `assets/branding/github/social-preview.svg`), verify its 1280×640
      dimensions and inspect it; do not rasterize locally.
- [ ] Inspect the social preview crop and thumbnail in GitHub repository
      settings and confirm safe-area margins and legibility.
- [ ] Inspect the README rendered on GitHub in light and dark themes.
- [ ] Confirm the uploaded preview belongs to the exact validated revision
      and does not expose personal data, local paths or credentials.
- [ ] Record the upload and any platform validation in the coordinator-owned
      tracking/validation registers; a source inspection is not an upload or
      rendering test.

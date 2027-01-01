<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd documentation and tracking checklist.
-->
# Documentation, licensing and tracking

Use with `SKILL.md`. This is a writing and review checklist, not a doc build.

## Claim hygiene

| Claim | Required evidence |
|---|---|
| Implemented | code + tests prepared; state `Implemented / static` |
| Compiles | manual CI compilation job passed for that revision |
| Tests pass | manual CI test job passed; name the lane |
| Secure/audited | findings recorded, fixes and sanitizer/fuzz evidence |
| Full privilege separation | workers + supervisor + negative capability tests exist |
| Package/service works | package build + service lifecycle run in manual GitHub Actions CI |
| Java-compatible | controlled Java/C++ run, not only source comparison |

Do not convert “source exists” into “validated”.

## Link and structure review

- Relative link resolves from the current document directory.
- Anchor matches the current heading text.
- `docs/mkdocs.yml` navigation includes new pages. Security policy links from
  `.github/SECURITY.md` or issue configuration use explicit repository URLs
  because the docs link checker only scans `docs/`.
- Security reporting changes preserve `.github/SECURITY.md`,
  `.github/ISSUE_TEMPLATE/config.yml`, `docs/security/vulnerability-management.md`
  and `docs/security/github-security.md` together; do not invent contacts,
  deadlines, bounties, or release commitments.
- No duplicate normative paragraph that will drift; link to the canonical doc.
- No stale “pending” statement contradicted by a later verified result.
- Man pages and `--help` output stay consistent.
- Commands use the real binary/path and do not require a public I2P network.

## License review

- First-party header uses the short LICENSE reference.
- First-party documentation uses BSD-3-Clause; its SPDX identifier, when
  present, must match that license.
- Third-party file retains its original notice; do not relicense.
- Imported code/assets have provenance and license text where required.
- Binary assets cannot carry a text header; list/exception is documented.
- `LICENSE`, `NOTICE`-equivalent attribution and `docs/attribution-audit.md`
  remain coherent.

## Branding review

- `assets/branding/colors.md` is the numeric color source; `colors/palette.json`,
  `colors/palette.css` and `design-tokens.json` are machine-readable exports;
  use semantic tokens and `docs/design/DESIGN-SYSTEM.md` role mapping.
- Canonical assets live under `assets/branding/` with a byte-identical
  `docs/assets/branding/` mirror; sync via
  `tools/scripts/sync-branding-assets.sh` in authorized environments only.
- Official marks include the retained root masters and expanded
  wordmark/vertical/horizontal/symbol light-dark-monochrome/high-contrast/
  small/distribution variants; guideline copies in
  `assets/branding/guidelines/` and `docs/assets/branding/guidelines/` stay
  byte-identical to `docs/design/`.
- Do not modify `assets/branding/logo-original.png` (C2PA/generative-origin
  metadata, pinned SHA-256, no exclusive human-authorship claim).
- SVG is vector geometry; no embedded raster, text, font, script or remote
  reference and no automatic pixel tracing.
- Android adaptive/monochrome/themed icons, TUI semantic text roles, docs
  light-on-dark sidebar logo/contrast plate and packaging/Windows icons use the
  same identity; no external fonts/icon fonts/tracking.
- No old i2pd/PurpleI2P artwork, stale purple web-console screenshots or
  personal endorsement links; inherited upstream tutorial media is recorded in
  `docs/REBRANDING.md` and must not be presented as current OpenI2Pd UI.
- Display-name review: current human-readable documentation, visible labels,
  localized strings and store metadata use exact `OpenI2Pd` (never translated
  or recased); technical identifiers, paths, package names, `OPENI2PD_*`
  variables, `dev.uhden.i2pd`, the frozen `open-i2pd` token, Ruby
  `Openi2pd`/Perl `Openi2pd::` namespaces and existing `OpenI2Pd` identifiers
  keep their existing spelling. Never global-replace lowercase `openi2pd`.
  Historical prose, release notes, changelog entries, audit/provenance
  records, prior tags and artifacts retain original spelling. Keep the
  supplied canonical vector wordmark/logo artwork and `logo-original.png`
  unchanged; terminal live-text marks and SVG accessible titles use
  `OpenI2Pd`.
- Social preview source is 1280×640; raster generation occurs only in
  authorized CI, never locally or in static-only sessions, and upload requires
  explicit authorization; manual upload/validation remains pending. Static
  validators do not prove visual quality or device/store rendering.

## Tracking update

`.agents/tracking/TODO.md` row:

```text
- [ ] **[AREA-NNN]** Short task.
  - Priority P?; Status <vocabulary>; files and decision.
  - Files: ...
  - Validation: prepared checks, exact CI lane, what is still pending.
```

`ROADMAP.md`: update the owning workstream or add a concise dated section with
scope, exit criteria and remaining blockers.

`.agents/tracking/PROGRESS.md`: append a dated entry with scope, files, decisions, tests
prepared and validations *not* run. Never rewrite earlier chronology to make
the current state look better.

## Static checks prepared for CI

- `perl-doc-links`: `tools/scripts/check-doc-links.pl docs`
- `docs-nav-static`: `tools/scripts/check-doc-nav.pl`
- `android-locale-policy`, branding validator and palette/docs copy checks
- `agent-skills-static` when `.agents/skills/` is touched
- Markdown/XML/YAML inspection where applicable
- compile-free checkers, scripts and generators are prepared for manual
  GitHub Actions CI; local execution is limited to source inspection and
  read-only Git checks such as `git diff --check`

## Source-comment pass

1. Read `AGENTS.md` `## Source documentation policy` and
   `docs/source-documentation.md`.
2. Document contracts, ownership, locking, bounds, failure paths and trust
   boundaries; do not narrate trivial statements.
3. Use Doxygen (`///`, `@brief`, `@param`, `@return`, `@pre`, `@post`,
   `@warning`), Javadoc, POD or POSIX comments according to the file language.
4. Confirm every `@param` exists in the next declaration and never put a
   literal `*/` inside prose.
5. Keep the diff comment-only unless a separately reviewed bounded defect fix
   is included; report other findings to the coordinator for a tracking row.
6. Inspect the source and use read-only `git diff --check`; prepare the owning
   compile-free checker for manual CI. Do not run Doxygen, Javadoc,
   `podchecker`, project scripts/validators, compiler `-fsyntax-only` or any
   test locally; the manual `source_docs` lane is the generator of record.

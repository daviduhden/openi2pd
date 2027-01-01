---
name: openi2pd-documentation
description: Use when changing openi2pd documentation, source comments/Doxygen/Javadoc/POD/shell comments, licensing and attribution, branding metadata, manual pages or navigation, excluding subsystem design claims and coordinator-owned tracking edits unless assigned.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd documentation and tracking

## Activate when

Use this skill for `docs/`, `README.md`, manuals, licensing/provenance,
branding metadata, in-source documentation conventions (C++ Doxygen, Android
Javadoc, Perl POD, POSIX shell), or a coordinated update of `.agents/tracking/TODO.md`,
`ROADMAP.md` and `.agents/tracking/PROGRESS.md`. Use the technical owner skill for design claims; this skill
owns coherence, attribution and tracking format.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. It remains the source of
permanent policy; do not copy it wholesale into docs or skills.

For coordinated multi-step or parallel work, follow the
[sequential prompt execution and subagent coordination policy](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
and the [openi2pd-agent-coordination](../openi2pd-agent-coordination/SKILL.md) skill.

## Inspect first

- The changed document and every inbound/outbound link in the relevant section.
- `docs/source-documentation.md`, `docs/Doxyfile.source` and the manual
  `source_docs` lane when source comments or generated API docs change.
- `docs/file-headers.md`, `docs/attribution-audit.md`,
  `.agents/audits/files-changed.md`, `docs/REBRANDING.md`, `docs/branding/*`.
- `assets/branding/colors.md` and the SVG masters; do not redesign the mark.
- `docs/mkdocs.yml`, `man/*.1`, `README.md`, `AGENTS.md`. Documentation owns man-page
  *content*; `openi2pd-packaging` owns install manifests and service files.
- `.github/SECURITY.md`, `.github/ISSUE_TEMPLATE/config.yml`,
  `docs/security/vulnerability-management.md` and
  `docs/security/github-security.md` for reporting or disclosure changes.
- The current status vocabulary and task IDs in `.agents/tracking/TODO.md`; the historical
  chronology in `.agents/tracking/PROGRESS.md`; the workstreams in `ROADMAP.md`.

## Reference sources

- [`../../../docs/source-documentation.md`](../../../docs/source-documentation.md)
  — Doxygen/Javadoc/POD/shell comment conventions, contracts and the manual
  generation lane.
- [`../../../docs/file-headers.md`](../../../docs/file-headers.md) — short
  license-header rule and binary/no-header exceptions.
- [`../../../docs/attribution-audit.md`](../../../docs/attribution-audit.md) —
  copyright, provenance and third-party attribution.
- [`../../../docs/REBRANDING.md`](../../../docs/REBRANDING.md) and
  [`../../../docs/branding/assets.md`](../../../docs/branding/assets.md) —
  identity and asset sources.
- [`../../../docs/design/BRAND-GUIDELINES.md`](../../../docs/design/BRAND-GUIDELINES.md),
  [`DESIGN-SYSTEM.md`](../../../docs/design/DESIGN-SYSTEM.md),
  [`ICONOGRAPHY.md`](../../../docs/design/ICONOGRAPHY.md) and
  [`SOCIAL-PREVIEW.md`](../../../docs/design/SOCIAL-PREVIEW.md) — brand,
  design-system, iconography and social-preview guidance owned with
  [`openi2pd-branding`](../openi2pd-branding/SKILL.md),
  [`openi2pd-design-system`](../openi2pd-design-system/SKILL.md),
  [`openi2pd-iconography`](../openi2pd-iconography/SKILL.md) and
  [`openi2pd-android-material-expressive`](../openi2pd-android-material-expressive/SKILL.md).
- [`../../../docs/testing.md`](../../../docs/testing.md) — `perl-doc-links`,
  `docs-nav-static`, `android-locale-policy` and branding static checks.
- [`references/docs-tracking.md`](references/docs-tracking.md) — writing,
  licensing and tracking checklist.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. authoritative code/docs for every factual claim;
2. inbound links, anchors and duplicated instructions;
3. license/provenance headers and third-party notices;
4. branding/color references and forbidden legacy artwork;
5. tracking rows and status words that need a coordinated update.

Ask for exact paths and contradictions. Do not let them run link checkers,
branding validators or a build.

## Parallel implementation

- Split independent docs/sections; do not let two agents edit the same file or
  tracking section.
- Technical owners supply facts; documentation owns wording, links and
  attribution. `openi2pd-tooling` owns the Perl check scripts
  (`check-doc-links.pl`, `validate-branding.pl`); documentation consumes their
  results and updates the docs, not the checker implementation, unless
  explicitly assigned. Do not invent a status or validation result.
- `AGENTS.md` is shared policy: coordinator review required. Keep it concise;
  link to skills rather than duplicating procedures.
- Tracking-file edits are coordinator-owned. Subagents report proposed rows and
  a dated progress entry; they do not edit `.agents/tracking/TODO.md`/`ROADMAP.md`/
  `.agents/tracking/PROGRESS.md` concurrently.

## Conventions

- Coordinate source comments and optional API documentation with the owning
  subsystem under the [source documentation policy](../../../AGENTS.md#source-documentation-policy).
- Trace the caller and enforcing owner before documenting an API. Check
  encoded alphabet and case folding separately from accepted spelling.
  Distinguish an export or capability probe from actual enforcement, and
  a borrowed handle from a generation-independent ownership transfer.
- Inspect the implementation before writing source comments. Prefer concise
  technical US English and ASCII; keep comment lines within 72 columns unless
  the source format or documentation tool requires otherwise. Repository
  documentation, comments and agent instructions remain US English; the
  coordinator's final user-facing report is Spanish. Review existing comments
  for correctness as well as additions.

- Use the short project license reference for first-party source/config/script
  headers:
  `See the LICENSE file at the top of the project tree for copyright and
  license details.` Do not reintroduce duplicated SPDX/copyright boilerplate.
- Project documentation uses BSD-3-Clause, including
  `docs/file-headers.md` and `docs/torrent/snark-compatibility.md`.
  Third-party text/assets retain their own notices; never relicense Apache-2.0,
  BSL-1.0, Windows SDK, OpenBSD ports or imported components.
- Preserve `LICENSE`, NOTICE-equivalent attribution, upstream provenance and
  technical identifiers.
- Keep branding semantic: `assets/branding/colors.md` is the single color
  source. Do not redesign the official geometric mark, replace it with old
  i2pd/PurpleI2P artwork or modify `logo-original.png`.
- Display-name policy: use exact `OpenI2Pd` in current README/docs prose,
  man-page visible prose, dialogs/notifications/About/accessibility text,
  localized strings/store metadata and new release notes/changelog entries.
  Technical identifiers keep their existing spelling (executables, package
  names/revisions, paths, services/accounts, CMake/IPC/protocol identifiers,
  persisted formats, `OPENI2PD_*`, repository/artifact/workflow names,
  icon/desktop/AppStream IDs, `dev.uhden.i2pd`, `open-i2pd`, Ruby
  `Openi2pd`/Perl `Openi2pd::` namespaces and existing `OpenI2Pd`
  identifiers); never global-replace lowercase `openi2pd`. Historical prose,
  release notes, changelog entries, audit/provenance records, prior tags and
  artifacts retain original spelling. Keep the supplied canonical vector
  wordmark/logo artwork and `logo-original.png` unchanged; terminal live-text
  marks and SVG accessible titles use `OpenI2Pd`. Generate social-preview
  raster artifacts only in authorized CI, never locally or in static-only
  sessions.
- Keep SVG masters real vector geometry; no embedded PNG, runtime font
  dependency or automatic pixel tracing.
- Use relative links that resolve from the document's directory. Update anchors
  when a heading changes. `.github/SECURITY.md` and issue/configuration files
  outside `docs/` are not visited by `check-doc-links.pl`; use explicit
  repository URLs there and keep the docs pages in `docs/mkdocs.yml`.
- The security policy lives at `.github/SECURITY.md` and uses GitHub Private
  Vulnerability Reporting as the only reporting channel. Do not invent an
  email address, response deadline, bounty, support window, or maintained
  version that the repository does not state. Keep supported versions tied to
  `libi2pd/version.h`/`ChangeLog` and update them with a release decision.
  Maintainer advisory/CVE steps and secret handling live in
  `docs/security/vulnerability-management.md`; remote-only GitHub settings
  and their read-only verification live in `docs/security/github-security.md`.
  Do not promise remote validation from a local configuration file.
- Distinguish implemented-by-static-analysis, pending CI compilation, pending
  CI tests and validated-by-CI. Never claim dynamic evidence that does not
  exist.
- Keep historical entries append-only; correct current-state statements rather
  than rewriting history without cause.

## Platform compatibility vocabulary

Use the closed component-capability vocabulary from
`docs/platforms/compatibility.md` (`NOT_EVALUATED` through
`NOT_APPLICABLE`) for Windows/ReactOS/FreeDOS claims. Keep it synchronized
with `applications/PlatformCapabilities.*`; ReactOS and FreeDOS are not
validated platforms even when a source gate or experimental option exists.
See `openi2pd-portability`.

## Known issues and decisions

- Brand/docs/assets (2026-12-31, static): the canonical identity tree
  `assets/branding/` has a byte-identical `docs/assets/branding/` mirror; use
  `tools/scripts/sync-branding-assets.sh` only in authorized environments and
  never edit the mirror or the untouched supplied `logo-original.png`
  (C2PA/generative-origin metadata, pinned SHA-256). `assets/branding/colors.md`
  remains the numeric palette source, with `colors/palette.json`,
  `colors/palette.css` and `design-tokens.json` exports. The design pages live
  in `docs/design/` and mirrored `guidelines/`; the MkDocs sidebar uses the
  light-on-dark logo while `docs/stylesheets/brand.css` uses canonical
  `--oi-*` tokens and a contrast plate. Keep MkDocs navigation, markdown
  links, screenshot hygiene (no private data or stale purple i2pd web-console
  imagery; inherited upstream tutorial media is recorded in `REBRANDING.md`),
  authorized-CI social-preview generation and explicit-authorization upload
  guidance, `OpenI2Pd` display usage, store metadata and release/package
  documentation coherent. `validate-branding.pl` is static and does not render
  art or prove device/docs/store acceptance; its coverage is whatever the
  script source currently implements. The three guideline files under
  `docs/design/`, `assets/branding/guidelines/` and
  `docs/assets/branding/guidelines/` must stay byte-identical; docs-nav/checker
  allowlist ownership for the new mirror Markdown remains with the
  coordinator/validator owner.

In the canonical mdoc pages, place FILES when present before EXIT STATUS,
then EXAMPLES. Windows HTML Help stops on mandoc warnings before archive
verification. Check all four pages when changing shared section order.

Before moving policy text, distinguish file-specific required phrases in
`.agent-knowledge-validator.toml` from the combined policy inputs read by
`tests/check-agent-skills.cmake`. Satisfy both scopes.

- Keep user procedures, developer contracts and release evidence in
  docs/. Put task IDs, proposal tables and operational handoffs under
  .agents/ as indexed in .agents/README.md. Rebase relative links from
  the new owner. Inspect installed links separately from repository links,
  including docs/mkdocs.yml, CMake filters and manual packaging checks.
  Update the three localized quick starts when user commands change.
Keep .agents/audits/build-regressions/BUILD-REGRESSIONS.md focused on portable diagnostics. Preserve
historical filenames and link to jobs for the revision that emitted
each diagnostic. Identify later path migrations separately.
Separate per-proposal implementation evidence from the results of
overlapping CI runs. A shared workflow name and branch do not identify
the revision. Check the SHA and reruns of privilege-dependent tests
before counting a platform as covered.


Follow [Stable releases on main](../../../AGENTS.md#stable-releases-on-main)
and the [release procedure](../openi2pd-release/SKILL.md). Releases are
immutable `vX.Y.Z` tags on validated `main`; never create version branches.
Keep the current CHANGELOG.md section separate from historical ChangeLog,
mark only validated release claims as current, and reconcile frozen
"at approval" tables with the current PROGRESS rows instead of leaving
contradictory status paragraphs. Update RELEASE.md, SECURITY.md, the
MkDocs readiness page and its navigation together. Preserve the previous
main SHA as baseline evidence until a complete candidate matrix is
available.

- When reporting Java exchange results, name the provider version and
  the JUnit cases for each matrix job. A successful stream comparison
  can coexist with a documented Java array-writer divergence. Record the
  actual operation and keep live transport and worker claims separate.

- Start each sentence of mdoc prose on a new source line. Windows
  compiles the same pages with fatal mandoc warnings. Check the
  source topic in the manual evidence before diagnosing CHM output.
  Keep roff macros and ellipses distinct from prose punctuation.

- For partial proposal validation, link the run and job, name the
  adapter or fixture exercised, and record later changes excluded
  from that revision. Distinguish split authentication from a full
  session established over a transport.

- When a parity batch spans multiple revisions, link the exact commits
  for file scope and list the subset included in each dispatch. Record
  corrections against the failing job before citing a later passing run.

- The PROP register in .agents/audits/feature-parity/FEATURE-PARITY.md owns the ID inventory.
  Count rows instead of expanding a continuous range. The bootstrap
  review was merged into PROP-013 before approval. Cross-link status
  changes to the exact code revision and manual run in .agents/tracking/PROGRESS.md.

- Windows Help is generated from the canonical manual sources under
  `man/`. When editing a manual or its aliases, review the generated
  topic links and index in the manual Windows CI job. Keep references
  to unbundled system manuals readable as text. An unresolved project
  reference is a generation error.

- Android Lint locations identify ordinary blocks carrying Javadoc links
  or block tags, including single-line comments on the reported line.
  Verify opener-only diffs and guard non-private declarations against
  demotion. Code/literal-only prose, legal headers and private comments
  remain outside that narrower Lint boundary; native coverage is separate.

- Changing a documentation opener from /** to /* preserves executable
  semantics but removes Doxygen/Javadoc recognition. A parameter checker
  that only harvests documentation blocks may then pass vacuously. Record
  that coverage gap separately from generator warnings and compiler results;
  do not attribute an earlier revision's source-documentation evidence to it.

- When a library capability fallback changes, reconcile the dependency guide,
  language feature matrix and changed-file inventory together. Historical
  removal of a Boost fallback does not prove unconditional availability of
  the standard-library replacement on every supported libc++ target.

- When expanding a contract, trace both admission and completion paths.
  Record which entry point performs validation and whether cancellation
  revokes work or merely suppresses its UI result. For service and package
  comments, inspect the invoked driver before claiming worker isolation,
  readiness, ownership changes or file-permission guarantees. Keep verified
  limitations beside the corresponding contract rather than generalizing
  a helper's checks to every caller.

- For comment reflow, capture the current working files before editing so
  unrelated local implementation changes remain the comparison baseline.
  Compare non-comment source against that snapshot, inspect paragraph breaks
  and count indentation plus comment prefixes in the 72-character limit.
  Use blank comment lines between ideas and Javadoc `<p>` for rendered
  paragraphs; keep inline tags and literal examples intact. Review fixture
  strings separately: apparent comment lines inside a heredoc are test data.

- When documenting a new boundary check in an older helper's header,
  inspect its existing definition block before adding parameter tags.
  Keep the API contract in one declaration and the implementation's
  security rationale in an ordinary comment. Run the compile-free
  Doxygen parameter checker across the whole tree, because moving the
  contract can create a duplicate without changing the old definition.
- In Doxygen prose, mark standard-library identifiers that are not intended
  as links with `\c` (for example `\c std::bind`). An unresolved explicit
  link is fatal under `WARN_AS_ERROR`; do not turn off reference checking.
- Doxygen merges a member's declaration and definition documentation.
  Put `@param` on the declaration only; a repeat in the `.cpp` is fatal
  under `WARN_AS_ERROR`. The static checker rejects both in-block repeats
  and header/definition duplicates (scope + name + arity).
- Doxygen `WARN_IF_DOC_ERROR` fails a function that names some `@param`s
  and omits others, for both `/** */` and `///` blocks. `WARN_NO_PARAMDOC` is
  off, so a block with no `@param` is accepted; do not over-correct. Run
  `tools/scripts/check-doxygen-params.pl` (`doxygen-static`) over the
  `Doxyfile.source` roots and split `@param user/pass` into two entries.

- Javadoc parses `<tunnel>` as HTML and rejects JDK-internal tags such as
  `@implNote`. Put protocol shapes in `{@code ...}` and use plain paragraphs
  for implementation notes; `android/tools/check-android-javadoc.pl`
  (`android-javadoc-static`) enforces it with negative fixtures.

- Reflowing a one-line Doxygen block can remove its closing delimiter if the
  wrapper treats `/** ... */` as ordinary prose. Preserve one opener, `*`
  continuation lines and one closer; scan changed C/C++ sources for repeated
  block openers before review.

- Claims must distinguish static implementation, pending CI compilation,
  pending CI tests and validated-by-CI. Historical local-run rows in
  `docs/testing.md` are not current evidence.
- Write technical references in US English and preserve each license.
  Keep user entry points in `docs/es`, `docs/ru` and `docs/zh-Hans` aligned
  with the English guide. Preserve command spellings and distinguish
  guide translations from UI catalogs. Use Markdown without runtime web assets.
- `check-doc-links.pl`, `check-doc-nav.pl`, `agent-skills-static`,
  `language-modernization-static` and `security-integration-static` are the
  relevant compile-free checks; the latter two pin exact phrases and can break
  on cosmetic rewording. `security-integration-static` also requires the CI
  docs and CI skill reference to mention the manual `security.yml` lane.
- Link/nav/branding and CI validation remain pending manual Linux runs.

- Licensing is unified for project-authored docs: project code and documentation are
  BSD-3-Clause (`LICENSE`, `android/LICENSE`, `docs/LICENSE`);
  `docs/file-headers.md` and `docs/torrent/snark-compatibility.md` declare
  BSD-3-Clause; `tools/LICENSE` is the upstream BSD text. `NOTICE` is the
  inventory and is installed by CMake, Debian and both RPM specs. There is no
  standalone CC-BY-SA notice file or CC-licensed project documentation.
  `tests/check-legal-metadata.cmake` pins holders, SPDX, NOTICE and the Windows
  `LegalCopyright`; do not relicense or drop the upstream holders.
- `docs/i18n.md` is the single four-language policy: native
  `en/es/ru/zh-Hans`, Android `en/es/ru/zh-CN`, English fallback, `zh-TW`/
  `zh-Hant` fallback, plural arity and the translated/identifier boundary.
  README, the docs index and the configuration table must link it.
- `.agents/audits/feature-parity/FEATURE-PARITY.md` compares behavior, not UI architecture. Pin every
  Java source claim to the official revision and pair wire claims with the
  normative spec. Reconcile current-state rows when later native work closes
  an older gap; preserve dated history as historical evidence. Source review
  is not a Java/native differential result.
- Documentation stays Markdown/MkDocs-compatible with English as the source. The
  `assets/branding/` tree is mirrored at `docs/assets/branding/`; update both
  and let `validate-branding.pl` compare them. Do not replace the official
  mark, palette or `OpenI2Pd` display name; keep lowercase technical/package
  identifiers and the frozen `open-i2pd` token unchanged, and never global-
  replace lowercase `openi2pd`.
- Upstream pins live in `contrib/upstream/sync.sh`, `docs/upstream-sync.md`,
  `docs/tools/provenance.md`, `tests/interop/check-reference.sh` and
  `FIXTURES.md`; `tests/check-upstream-pins.cmake` keeps them equal.

- Doxygen runs with `WARN_AS_ERROR`; a `@param` name that does not exist, a
  `@param` on an unnamed parameter or a reference to a removed symbol fails
  the manual lane. Match the declaration and only document verified behavior.
- A literal `*/` inside `//`/`/* */` prose closes the block early. Write
  `X-Forwarded-* and *-IP`; a malformed block can turn the remaining prose
  into code (`libi2pd_client/HTTPProxy.cpp` had this defect).
- Source comments are English, contracts and "why", not a narration of the
  next statement. Track unfinished guarantees in `.agents/tracking/TODO.md`; never describe a
  planned protection as implemented.
- Code-oriented checkers also scan comments. A prose word such as "until " in a
  Shepherd file can trip a forbidden-wait-loop rule; reword the comment,
  never weaken the checker. Prepare the owning compile-free checker for manual
  CI after a comment pass; do not execute it locally.
- For a broad comment pass, prepare any token-stripping helper and
  `perl tools/scripts/check-doxygen-params.pl --root .` for manual CI rather
  than executing local scripts; inspect source text and diffs directly. A new
  documentation block that names only some parameters (for example one new
  `@param`) fails the manual Doxygen lane even when the rest of the file is
  unchanged. Keep `@param` on the declaration, never its `.cpp` definition,
  and add the missing parameter rather than deleting the tag.

- Security policy and vulnerability management (2026-12-19, static): the
  public policy is `.github/SECURITY.md` using GitHub Private Vulnerability
  Reporting; maintainer advisory/CVE and secret-handling procedures are in
  `docs/security/vulnerability-management.md`, and the dated GitHub feature
  audit plus admin-only actions are in `docs/security/github-security.md`.
  `.github` links are not covered by `check-doc-links.pl`, so use explicit
  repository URLs there. Do not invent contact addresses, deadlines, bounties,
  or supported versions beyond `libi2pd/version.h`/`ChangeLog`. The compile-free
  `security-integration-static` contract checks the linked files and docs
  navigation; remote GitHub settings remain pending administrator validation.

- Historical CI inventories (`.agents/audits/ci/*.md`, `.agents/audits/build-regressions/BUILD-REGRESSIONS.md`,
  `.agents/audits/testing.md`, parity TSV) must separate static corrections from
  validated runs, scan successful jobs for warnings/skips, never turn a
  malformed input or test fixture failure into a compiler diagnosis, and keep
  `CW-DEC24-*`/`TF-DEC24-*` exact run evidence with pending CI status. Service
  status tokens pinned by `check-services.cmake` are source contracts; preserve
  them when updating validation prose. The legal metadata checker now enforces
  short LICENSE headers from `docs/file-headers.md` and rejects duplicated
  project copyright/SPDX boilerplate.

- When reconciling parity tracking, verify stale claims against current
  source before copying them forward. `Signer::Sign` is now `bool` with
  `SignVerified` and LeaseSet2/encrypted LeaseSet self-verification (CRY-236);
  `I2P-016` client MetaLeaseSet resolution is Dropped as not a Java 2.14.1
  gap (Java client send paths reject MetaLeaseSet with
  `STATUS_SEND_FAILURE_META_LEASESET` without following entries); wire
  version is `0.9.71` alongside Java `PUBLISHED_VERSION` while
  the product version follows `libi2pd/version.h`. The 4.1.0 artifacts
  retain wire version 0.9.70. See the [4.2.0 record](../../../docs/releases/4.2.0.md).
  Keep historical entries dated and append a source-correction note rather
  than silently rewriting chronology.
- Moving a fixture directory requires matching `docs/file-headers.md` and
  test-doc updates: `i2np-header-bad-checksum` lives under
  `tests/interop/vectors/valid/` as an accepted typed parse with
  `checksum_valid:false`, not under `malformed/`. Update the TSV register
  and derived Markdown counts together (`inventory.md`, `proposals.md`,
  `coverage.md`, `CONTINUATION.md`) after every row append. Never present
  source-contract or harness preparation as manual CI validation.

- Native Identicon/RandomArt code in `libi2pd/Identicon.{h,cpp}` is
  derived from third-party MIT (DocuVerse Don Park) and OpenSSH/BSD
  (Markus Friedl, Alexander von Gernler) code. Preserve the full upstream
  notices in the derived source preambles, list the provenance in
  `NOTICE`, and keep the two files in the documented
  `docs/file-headers.md` exception table because their third-party
  `Copyright (c)` notice is intentional. Do not use that exception table
  for ordinary first-party files or strip the upstream notices.

## Do not

- Do not compile, configure, build, run CTest, `mkdocs`, Doxygen or
  Javadoc generation, man-page formatters, project scripts, validators or
  compiler `-fsyntax-only` locally. Prepare compile-free source/link/branding
  checks for manual-only CI and use only static source inspection and read-only
  Git locally.
- Do not claim CI, package, device, interoperability or sanitizer validation
  from documentation/source inspection.
- Do not change protocol names, binary names, config/data paths or persisted
  formats in docs without a migration.
- Do not add personal credits, donation links or outdated upstream install
  instructions.
- Build/test/package workflows remain manual-only (`workflow_dispatch`,
  with `workflow_call` only in dedicated reusable workflows called manually); the
  compile-free agent-maintenance gate is also manual-only.
  See `openi2pd-ci` for workflow policy.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Keep `perl tools/scripts/check-doc-links.pl docs` and the branding validator
  in the Linux CI job. Prepare them for manual-only CI; do not execute project
  scripts or validators locally under the static-only policy. Generated docs
  (`mkdocs`, Doxygen/Javadoc, man-page formatters) remain manual CI only.
- Check Markdown anchors, relative paths and `docs/mkdocs.yml` navigation by
  inspection.
- Keep `docs/file-headers.md` exceptions current for new binary/generated
  files.
- Propose the `.agents/tracking/TODO.md` (stable ID/status/files/validation), `ROADMAP.md`
  (workstream/exit criteria) and `.agents/tracking/PROGRESS.md` (dated, append-only) rows to the
  coordinator; write them only when explicitly assigned.
- Keep `agent-skills-static` coherent and record the exact [CI policy](../../workflows/CI-POLICY.md#tracking-states) tracking
  state; documentation/link checks remain pending until the manual Linux job
  runs.
- Doxygen warnings are errors in the source API lane. Every documented public
  parameter must have a matching `@param`, even when the surrounding prose
  describes the same bound; check added signatures against each tag.
- When reflowing source comments, inspect token delimiters in the full
  translation unit: C/C++ block comments do not nest, and an extra opener can
  either create warnings or comment out executable code. Keep comment-integrity
  fixtures in the compile-free CI check when a reflow defect is found.

## Tracking

Use `DOCS`/G, `BRAND`/`LEGAL`/J/K or the owning area. Record the document,
claim/source, links, license/branding impact and pending checks. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Documentation, licensing and tracking checklist](references/docs-tracking.md)
- [File headers](../../../docs/file-headers.md)
- [Attribution audit](../../../docs/attribution-audit.md)
- [Global policy](../../../AGENTS.md)

When an audit reuses a proposal ID, compare the approved delta and
acceptance criteria against the new source baseline. Preserve the earlier
scope and results in their original register.

- In Streaming diagnostic examples describe echo correlation and
  authenticated identity separately. Document the caller deadline,
  including lookup, independently from the per-probe maximum. Keep
  address note and command payloads out of example transcripts.

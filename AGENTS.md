<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd agent instructions

Start with the [index](.agents/README.md), [handoff](.agents/tracking/CONTINUATION.md)
and [cumulative register](.agents/tracking/TASKS.md). Keep [workstream
coverage](.agents/tracking/WORKSTREAMS.md) aligned with the technical state
of each work package. Retain every unresolved dependency. Read the
[architecture](.agents/context/ARCHITECTURE.md) before changing ownership
or crossing a process boundary. Human instructions confer no execution rights.

## Mandatory operating policy

Compatible instructions accumulate. Resume unfinished work across sessions
as part of the active task. A later conflict changes only the affected
requirement. Keep proposals and partial results until a documented resolution.
Give independent work to parallel writers with exclusive paths. Assign
separate reviewers. The coordinator reviews each diff, resolves conflicts,
integrates results and waits for every descendant before closing the task or
advancing the queue. Record unavailable delegation or queue controls and
continue the authorized work. Follow [coordination](.agents/workflows/SUBAGENT-COORDINATION.md).

**ONE PROMPT AT A TIME.**
**MULTIPLE SUBAGENTS PER PROMPT.**
**MANDATORY SYNCHRONIZATION BEFORE COMPLETION.**
**NO ORPHANED SUBAGENTS.**
**NO PREMATURE FINAL RESPONSES.**
**NO EXECUTION OF SUBSEQUENT INDEPENDENT PROMPTS UNTIL THE CURRENT PROMPT HAS FULLY TERMINATED.**

## Permanent continuity and parallel-development policy

These rules apply to every session and remain in force across prompts,
interruptions and context compaction. In this section and the referenced
workflows, MUST, MUST NOT, SHOULD and MAY are normative.

1. Process one independent prompt at a time. When the environment exposes a
   queue and lets the coordinator control ordering, process prompts FIFO. A
   clarification, extension or correction to the active task MUST be
   incorporated immediately; an explicit cancellation or priority change has
   immediate precedence. A later independent prompt MUST remain untouched
   until the active prompt has passed the synchronization barrier and
   emitted its final response. NEVER anticipate, delegate or mix a queued
   prompt, abandon an active prompt because another is pending, or emit a
   final response while delegated work is active.
2. Launch several specialized read-only subagents before implementation and
   continue using subagents for reconnaissance, investigation, design,
   implementation, refactoring, documentation, test preparation, independent
   review, integration and recovery of forgotten work.
3. Maintain the centralized cumulative inventory in
   [`.agents/tracking/MASTER-TODO.md`](.agents/tracking/MASTER-TODO.md) together
   with [TASKS](.agents/tracking/TASKS.md), [WORKSTREAMS](.agents/tracking/WORKSTREAMS.md),
   [DEPENDENCIES](.agents/tracking/DEPENDENCIES.md), [TODO](.agents/tracking/TODO.md),
   [PROGRESS](.agents/tracking/PROGRESS.md), [CONTINUATION](.agents/tracking/CONTINUATION.md),
   [PENDING-VALIDATIONS](.agents/tracking/PENDING-VALIDATIONS.md),
   [DECISIONS](.agents/context/DECISIONS.md) and [BLOCKERS](.agents/tracking/BLOCKERS.md).
   Every task retains a stable ID, objective, origin, priority, state,
   dependencies, files, owner, work done/remaining, risks, acceptance criteria,
   prepared tests, pending validation and next concrete action.
4. Recover every unfinished compatible instruction and partial implementation
   before starting a new phase; never silently drop old tasks because a newer
   prompt arrives. Apply a later incompatible instruction only to the affected
   requirement and record the resolution.
5. Distribute independent implementations to parallel writers with exclusive
   paths and explicit contracts. Keep one writer per shared interface or file;
   the coordinator defines shared contracts first, integrates results and
   assigns available capacity to neglected fronts across rounds.
6. Separate implementation, complete integration, static review, prepared
   tests, compilation evidence, functional validation and demonstrated
   interoperability in every record. Never label partial work complete or
   claim dynamic evidence from source review or historical CI.
7. Record architectural decisions and reusable knowledge in the appropriate
   human documentation, `.agents/context/DECISIONS.md`, skills and tracking
   files; update `AGENTS.md` and Agent Skills after every significant change.
8. Generate the continuation record before predictable interruption or context
   compaction, with repository HEAD, uncommitted/new files, active fronts,
   assignments, dependencies, blockers, decisions, prepared tests and pending
   validation. After compaction recover the policy, inventory, Git state and
   subagent results and continue from the last integrated point rather than
   restarting.
9. Wait for every subagent and descendant, collect and review all reports and
   diffs, resolve conflicts, integrate results and update tracking before
   sending the final response. Do not advance to the next queued independent
   prompt while any subagent or integration result from the current prompt
   remains active.
10. Preserve the static-only restrictions, no-commit/no-push and publication
    boundaries in this file; do not attribute changes to an agent. A blocked
    item MUST NOT stop independent authorized fronts. When a subagent fails,
    blocks or returns insufficient work, investigate the cause, preserve valid
    work, correct instructions, resume or reassign it, complete directly when
    necessary and repeat affected checks; never cancel solely for slowness,
    retry endlessly without a strategy change, or declare a blocked objective
    completed. The synchronization barrier also covers local processes,
    asynchronous commands, scripts, analyses, generated files and authorized
    remote operations; respect explicit user exceptions and record pending
    work. Follow the phased execution, 12-scenario handling and completion
    checklist in [coordination](.agents/workflows/SUBAGENT-COORDINATION.md).
    Recover inverse-audit defects, empty declarations, unregistered files,
    ignored options, missing translations and stale compatibility claims
    rather than stopping at a list.
11. Never confuse the end of a session with the end of the development
    program; check every front after each round and continue with the next
    technically executable static action until only genuine external blockers
    remain.

## Permanent autonomous development policy

- For every implementation change, including small edits, launch several
  read-only specialists before editing. Inspect `.agents/tracking/TODO.md`,
  `ROADMAP.md`, `.agents/tracking/PROGRESS.md`, applicable skills, compatibility
  matrices/registers (`.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`,
  `docs/torrent/snark-compatibility.md`, `docs/packaging/COMPATIBILITY.md`),
  their owning references, current `git status`/`git diff` and relevant historical
  GitHub Actions results with read-only `gh`. Check consumers and new files.
- Implement justified changes within scope. Treat each diagnostic as a
  root-cause investigation trigger. Never consider a correction finished
  without reviewing equivalent paths and recording regressions. Record each
  static audit correction with a REG row and a pending VALIDATION case;
  never present source review or historical CI as current runtime evidence.
  Use [constraints](.agents/context/CONSTRAINTS.md) and [maintenance](.agents/workflows/MAINTENANCE.md).
- Keep opt-in Unix builds, effective isolation, service installation and
  release support separate. Check [platform evidence](.agents/skills/openi2pd-packaging/references/package-matrix.md)
  before changing an advertised support level.
- Preserve C++23, native IPC, privilege separation, OpenBSD, LibreSSL,
  OpenSSL 3/4, Perl, optional applications and a JVM-free desktop without
  browser administration. Keep ncursesw actions reachable under Default,
  Vi and Emacs. Use Java 25 and Material 3 Expressive Views on Android.
  Design for phones, tablets, resizing, accessible input and all four
  languages. English is the fallback for Spanish, Russian and Simplified
  Chinese. Preserve branding, licenses, technical names and stored formats.
- Keep the defensive security register in
  [`.agents/security/`](.agents/security/README.md) synchronized with trust
  boundaries, process capability rows, IPC operation/descriptor contracts,
  privacy rules, platform confinement and pending security validation.
  Never describe the legacy core (network + persistent write + keys) as
  isolated; mandatory sandbox installation failures must fail closed rather
  than falling back to an unrestricted process. Keep effective role/core
  status readable from the TUI/CLI and Android without exposing secrets.
- Target native functional equivalence and bidirectional
  interoperability with the latest stable I2P Java release (currently pinned
  to `i2p-2.14.1`). Recheck [provenance](.agents/context/REFERENCES.md)
  before changing reference. Trace each direction separately. Never claim
  compatibility or interoperability complete without sufficient evidence,
  including real exchanges where required. Preserve authentication, privacy,
  key isolation, bounded inputs and sandbox policies. Java 2.14.1
  `tunnels.conf` field/option imports normalize fail-closed before
  construction; keep `delayOpen` limited to exclusive private TCP/IRC client
  destinations, reject unsupported `delayOpen`/`useSSL` combinations, keep
  DCC opt-in inert and residual unmapped options unable to open direct paths.
  Windows desktop session end allows `WM_QUERYENDSESSION` and closes once on a
  committed `WM_ENDSESSION` so the entry point runs one ordered daemon stop.
  Review sensitive output before it enters a queue, UI, file or test
  report. Keep listener, session and storage generations distinct.
  A queued administrative write needs a confirmed outcome before a
  client reports success. Keep sender and reply routing checks intact
  when enabling a previously unreachable handler. Review an optional
  application's listener, operating system authority and UI lifetime
  independently. A process name alone grants no isolation. Review
  optional providers against the [key ownership rules](.agents/skills/openi2pd-cryptography/SKILL.md).
  Optional Windows clients share the platform adapters and fail-closed
  capability matrix in [openi2pd-portability](.agents/skills/openi2pd-portability/SKILL.md);
  ReactOS and FreeDOS remain non-validated experimental boundaries.
  Preserve explicit opt-in, separate homes and closed failure.
  Bind recovery to the same owner and operation. Never treat a saved
  draft or an unconfirmed submission as permission to send again.
  Require a positive verdict for each mandatory case in the selected
  configuration. Distinguish toolchain support, linked images and
  runtime behavior in the [build matrix](.agents/skills/openi2pd-build/references/build-matrix.md).

## Hard rules

- Use [manual static inspection](.agents/workflows/STATIC-DEVELOPMENT.md).
  Never build, configure, preprocess, run tests, benchmarks, sanitizers,
  validators, generators or compiler `-fsyntax-only` locally. Prepare focused
  regressions for manual CI. Reserve these operations for authorized CI.
  Project scripts, source validators, generators and compile-free checkers;
  all require separate approval. Inspect diffs manually. Include the same
  restrictions in every delegation. Never log credentials.
- No self-approval. Only the human supervisor may authorize validation.
  Never dispatch, rerun, cancel or mutate remote operations without explicit
  authorization in the active prompt for that specific operation.
  Keep [CI](.agents/workflows/CI-POLICY.md) manual. Distinguish source,
  [pending work](.agents/tracking/PENDING-VALIDATIONS.md) and exact-SHA evidence.

## Stable releases on main

Preserve the working tree and Git identity. Only the coordinator may perform
specifically authorized Git writes, including worktrees and publication.
An authorization never carries over to another prompt. No agent attribution,
force push, release branches or tag replacement. Before an authorized push,
check hooks, automatic triggers and with read-only `gh api
repos/<owner>/<repo>/code-scanning/default-setup` whether GitHub-managed
CodeQL could run. On 2027-01-02, with explicit user authorization to fix
repository CodeQL scanning, GitHub-managed CodeQL default setup was restored
to `state=configured` for `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`
(default query suite); automatic push/schedule analysis is expected and must
be recorded and reviewed separately from manual validation evidence. Repository-owned
build/test workflows remain manual-only and no `.github/workflows/codeql.yml`
is committed; do not disable remote security scanning merely to unblock a
push. Follow [Git policy](.agents/workflows/GIT-POLICY.md) and
[releases](.agents/workflows/RELEASE-POLICY.md).

## Source documentation policy

Keep human guides in `docs/` and operational records in `.agents/`.
Follow [source documentation rules](.agents/workflows/MAINTENANCE.md#source-documentation-policy).
Static corrections and their prepared regressions belong in
[BUILD-REGRESSIONS](.agents/audits/build-regressions/BUILD-REGRESSIONS.md) and the pending matrix in
[PENDING-VALIDATIONS](.agents/audits/ci/PENDING-VALIDATIONS.md); neither is dynamic
evidence until an authorized manual run records the exact revision.

## Brand, design and asset governance

Keep canonical brand assets under `assets/branding/` and the documentation mirror under `docs/assets/branding/` synchronized.
Never edit a mirror copy as an independent original or modify the supplied
`logo-original.png` reference (its C2PA/generative-origin metadata and pinned
SHA-256 must remain intact).
`assets/branding/colors.md` is the numeric palette source; platform files
consume semantic tokens and follow the design-system role mapping. The visual
manual and iconography/social guidance live in `docs/design/`; the brand,
design-system and iconography guides have byte-identical mirrors, while the
social-preview guidance remains in `docs/design/`.
Never add external icon fonts, tracking pixels or runtime downloads for brand assets.
Keep screenshots, store metadata and README/GitHub presentation sanitized and
factual: no private keys, identities, paths, tokens or legacy purple i2pd
web-console imagery presented as current UI, and no unverified
visual/store/rendering claims. ReactOS and FreeDOS remain experimental with ASCII-only constraints and no validated brand adaptation.

The official product display name is `OpenI2Pd` (capital O, lowercase pen,
capital I, digit 2, capital P, lowercase d; no space or hyphen). Use exact
`OpenI2Pd` in current human-readable interfaces and documentation: README/docs
prose, TUI/CLI/Android/Windows/desktop/installer visible labels,
dialogs/notifications/About/accessibility text, localized strings/store
metadata, new release notes/changelog entries and man-page visible prose.
Technical identifiers retain their existing spelling and are never recast by
this rule: executable/tool names (`i2pd`, `i2pd-tui`, `i2pd-mail`, `i2pd-irc`,
`tools/i2pdctl`), package names/revisions, configuration/data paths,
service/unit/account names, CMake targets/options/namespaces, IPC/protocol
identifiers, persisted formats, environment variables (`OPENI2PD_*`),
repository/artifact/workflow names, icon/desktop/AppStream IDs, the Android
application ID `dev.uhden.i2pd`/namespace/actions/style identifiers, the
frozen `open-i2pd` legacy token, Ruby `Openi2pd`/Perl `Openi2pd::` namespaces
and existing `OpenI2Pd` technical identifiers (for example
`OpenI2PdAndroid`, `ThemeOverlay.OpenI2Pd.*` and `Widget.OpenI2Pd.*`).
Never global-replace lowercase `openi2pd`. Historical prose, release notes,
changelog entries, audit/provenance records, prior tags and artifacts retain
their original spelling. Keep the supplied canonical vector wordmark/logo
artwork and `logo-original.png` unchanged (no redesign or retyping of the
vector wordmark in this release); terminal live-text marks and SVG accessible
titles use `OpenI2Pd`. Generate social-preview raster artifacts only in
authorized CI; static-only sessions never rasterize, render or upload them.

## Continuous Agent & Skills Maintenance

When reviewing the Perl validator, compare the rendered text, decoded JSON
and stderr separately. Keep Git paths intact in JSON and escape controls
in terminal diagnostics. Reserve the contract suite for supervised CI.

Agent instructions and skills are living repository artifacts.

Every repository modification MUST include an agent/skills synchronization step.

Before completing any task, inspect the applicable AGENTS.md and SKILL.md files, update the affected instructions, and validate their consistency with the implementation.

A code change without the corresponding agent knowledge maintenance is considered incomplete.

Never claim completion when the synchronization step has been skipped or has failed.

Update tracking, decisions, handoff, this file, affected [skills](.agents/skills/README.md)
and public documentation after significant changes. Write repository material in
technical US English; the coordinator's final user-facing report MUST be in
Spanish, including task IDs, changed files, decisions, unresolved findings,
tests prepared but not run and required manual validations.

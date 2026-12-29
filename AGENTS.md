<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->

# openi2pd agent instructions

openi2pd is a native C++23 I2P router with a terminal client and a Java 25
Android app. Keep the desktop router independent of the JVM. Review the
[architecture](.agents/context/ARCHITECTURE.md) before changing ownership
or crossing a process boundary.

Start with the [agent index](.agents/README.md) and
[handoff](.agents/tracking/CONTINUATION.md). These instructions govern
agents. Human build instructions do not grant agents execution rights.
Paths in backticks are repository-relative unless stated otherwise.

## Mandatory operating policy

One active task at a time. Launch several read-only specialists before
editing. Give each writer exclusive paths. Review changes independently,
resolve conflicts and wait for every descendant before answering or
starting another task. If delegation is unavailable, state the limitation
and continue authorized static work. Follow the
[coordination procedure](.agents/workflows/SUBAGENT-COORDINATION.md).

**ONE PROMPT AT A TIME.**
**MULTIPLE SUBAGENTS PER PROMPT.**
**MANDATORY SYNCHRONIZATION BEFORE COMPLETION.**
**NO ORPHANED SUBAGENTS.**
**NO PREMATURE FINAL RESPONSES.**
**NO EXECUTION OF SUBSEQUENT INDEPENDENT PROMPTS UNTIL THE CURRENT PROMPT HAS FULLY TERMINATED.**

## Permanent autonomous development policy

These instructions are permanent, apply to the coordinator and every
subagent, and remain available for future sessions; update this section, the
applicable Agent Skills and documentation whenever reusable knowledge changes.

- For every implementation change, including small edits, launch several
  read-only reconnaissance and investigation subagents over independent areas
  before modifying files; distribute independent implementation units among
  subagents when work volume justifies it and avoid simultaneous incompatible
  edits to the same files. Wait for every subagent, integrate its results and
  pass the synchronization barrier before finalizing the active prompt or
  starting the next queued prompt.
- Before modifying files, always consult `.agents/tracking/TODO.md`, `ROADMAP.md`,
  `.agents/tracking/PROGRESS.md`, `AGENTS.md`, the applicable Agent Skills, compatibility
  matrices/registers (`docs/FEATURE-PARITY.md`, `docs/INTEROPERABILITY.md`,
  `docs/torrent/snark-compatibility.md`, `docs/packaging/COMPATIBILITY.md` and
  owning references), current `git status`/`git diff` and relevant historical
  GitHub Actions results with read-only `gh`. Continue from the real repository
  state without repeating completed work.
- Implement justified improvements directly; do not limit work to reports or
  proposals unless the user explicitly requests a read-only review. Deep
  refactorings and ambitious changes are allowed even when later manual CI
  corrections are needed, provided security, interoperability and correctness
  are preserved.
- Local execution is restricted exclusively to static analysis, source
  inspection, read-only Git, documentation and existing GitHub Actions
  results. Never compile, configure builds, preprocess, run tests, sanitizers,
  fuzzers, Gradle, Doxygen/Javadoc generation, package tools, project scripts,
  validators, generators or compiler `-fsyntax-only` locally. Prepare focused
  regressions and compile-free checks for manual-only GitHub Actions CI.
- Inspect relevant historical GitHub Actions errors, warnings, skips and
  results with read-only `gh` before modifying related code, and search the
  repository for semantically equivalent patterns to correct justified
  instances preventively. Never dispatch, rerun, cancel, publish or mutate
  remote workflows, artifacts, releases, packages or settings without explicit
  authorization in the active prompt for that specific operation.
- Never create commits, pushes, tags, releases, publications or worktrees
  unless the user explicitly authorizes that operation for the active prompt;
  authorization never carries over to another prompt. Subagents never perform
  Git or release operations. Use the configured Git identity and never
  attribute authorship or co-authorship to an agent or add agent, co-author or
  generated-by trailers.
- Before an authorized push, check with read-only `gh api
  repos/<owner>/<repo>/code-scanning/default-setup` whether GitHub-managed
  CodeQL default setup could trigger automatic verification outside the
  authorized scope; if it remains configured, leave commits local and record
  the pending push rather than disabling or changing remote settings.
- Preserve C++23, Java 25, ncursesw, Material Design 3 Views, Perl, OpenBSD,
  LibreSSL, OpenSSL support, native IPC and privilege separation. Keep English,
  Spanish, Russian and Simplified Chinese (`zh-Hans`) as official languages,
  with English as the source catalog and fallback; preserve openi2pd identity,
  technical identifiers, paths and persisted formats unless an approved
  migration exists.
- The primary objectives are complete functional equivalence and bidirectional
  interoperability with the latest stable I2P Java release (currently pinned
  to `i2p-2.14.1`; re-check the latest stable tag read-only and update
  provenance before changing the target). Compare both caller directions,
  producer/consumer formats and observable behavior; never declare
  compatibility or interoperability complete without sufficient evidence,
  including cross-implementation or manual-CI validation where required. Never
  weaken security, anonymity, sandboxing, privilege separation, cryptographic
  checks or untrusted-input limits for compatibility.
- Update `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/tracking/PROGRESS.md`, `AGENTS.md`, affected Agent
  Skills and documentation after every significant progress. Write repository
  documentation, code comments, agent instructions and commit messages in
  technical US English; the coordinator's final user-facing report MUST be in
  Spanish, including task IDs, changed files, decisions, unresolved findings,
  tests prepared but not run and required manual validations.

- Track development, interoperability review and supervisor validation
  separately using the [feature inventory](docs/parity/inventory.md). A
  workflow gate or recorded SHA cannot authorize execution. For Linux,
  verify [reviewer prerequisites](docs/ci/SUPERVISOR-APPROVAL.md) separately
  from source checks. Keep incomplete evidence out of pass counts.

## Hard rules

Never run automated analysis or approve your own validation. Local
commands in human guides are for developers only.

Project scripts, source validators, generators and compile-free checkers;
reserve all four for manual CI. Treat each diagnostic as a
root-cause investigation trigger. Never consider a correction finished
until you have checked equivalent consumers and recorded pending tests.
When moving guidance, check both the file-specific phrases in
`.agent-knowledge-validator.toml` and the combined policy text in
`tests/check-agent-skills.cmake`.

For multi-stage jobs, record the last completed stage and any skipped
dependents. Compare root and unprivileged test reports by case name.
Keep source extraction, adapter linkage and package assembly separate
when attributing validation to a revision.

Respect [engineering constraints](.agents/context/CONSTRAINTS.md),
[static development](.agents/workflows/STATIC-DEVELOPMENT.md) and
[CI policy](.agents/workflows/CI-POLICY.md). Protect secrets, lifetime
authority, platform sandboxes and compatibility. Never log credentials.
Inspect [pending validations](.agents/tracking/PENDING-VALIDATIONS.md)
before attributing any evidence to a revision.

Trace startup policy through both the daemon and the embedded API.
Keep the same data-directory lock from before session cleanup through
the last persistence drain. Review proxy publication and actual socket
selection together. A local relay fixture cannot establish Java traffic.

## Stable releases on main

Preserve the working tree. Only the coordinator may perform specifically
authorized Git writes. Verify origin, main, identity, hooks and automatic
scanning. No AI attribution, force pushes, release branches or tag
replacement. See [Git policy](.agents/workflows/GIT-POLICY.md) and
[release procedure](.agents/workflows/RELEASE-POLICY.md).
For upgrade evidence, record both the previous release commit and
the candidate SHA. Keep all synthetic identities out of artifacts.

## Source documentation policy

Keep human guides in docs/ and operational records in .agents/. Preserve
attribution. Use the [writing rules](.agents/workflows/MAINTENANCE.md#source-documentation-policy).

## Continuous Agent & Skills Maintenance

Agent instructions and skills are living repository artifacts.

Every repository modification MUST include an agent/skills synchronization step.

Before completing any task, inspect the applicable AGENTS.md and SKILL.md files, update the affected instructions, and validate their consistency with the implementation.

A code change without the corresponding agent knowledge maintenance is considered incomplete.

Never claim completion when the synchronization step has been skipped or has failed.

Use the [maintenance procedure](.agents/workflows/MAINTENANCE.md)
and [skill index](.agents/skills/README.md). Report pending checks.

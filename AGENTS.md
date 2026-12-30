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

## Permanent autonomous development policy

- For every implementation change, including small edits, launch several
  read-only specialists before editing. Inspect `.agents/tracking/TODO.md`,
  `ROADMAP.md`, `.agents/tracking/PROGRESS.md`, applicable skills, compatibility
  matrices/registers (`docs/FEATURE-PARITY.md`, `docs/INTEROPERABILITY.md`,
  `docs/torrent/snark-compatibility.md`, `docs/packaging/COMPATIBILITY.md`),
  their owning references, current `git status`/`git diff` and relevant historical
  GitHub Actions results with read-only `gh`. Check consumers and new files.
- Implement justified changes within scope. Treat each diagnostic as a
  root-cause investigation trigger. Never consider a correction finished
  without reviewing equivalent paths and recording regressions. Use
  [constraints](.agents/context/CONSTRAINTS.md) and [maintenance](.agents/workflows/MAINTENANCE.md).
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
- Target native functional equivalence and bidirectional
  interoperability with the latest stable I2P Java release (currently pinned
  to `i2p-2.14.1`). Recheck [provenance](.agents/context/REFERENCES.md)
  before changing reference. Trace each direction separately. Never claim
  compatibility or interoperability complete without sufficient evidence,
  including real exchanges where required. Preserve authentication, privacy,
  key isolation, bounded inputs and sandbox policies.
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
CodeQL could run. Keep the push pending if automatic checks remain enabled.
Follow [Git policy](.agents/workflows/GIT-POLICY.md) and [releases](.agents/workflows/RELEASE-POLICY.md).

## Source documentation policy

Keep human guides in `docs/` and operational records in `.agents/`.
Follow [source documentation rules](.agents/workflows/MAINTENANCE.md#source-documentation-policy).
Static corrections and their prepared regressions belong in
[BUILD-REGRESSIONS](docs/BUILD-REGRESSIONS.md) and the pending matrix in
[PENDING-VALIDATIONS](docs/ci/PENDING-VALIDATIONS.md); neither is dynamic
evidence until an authorized manual run records the exact revision.

## Continuous Agent & Skills Maintenance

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
